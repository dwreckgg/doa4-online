// Suit converter (Plan 2): the suit's own authored cloth, a port of physics_port.py's find_cloth, prep_cloth,
// band_motion, _vertex_mapper, _mapper, build_cloth, _port_cloth, _move_bust_colliders, pin_rows, weld_chest_cloth,
// _shapes, _inside, fit_leg_colliders, sink_hamstrings, _push_out, unstick_nodes, back_margin and fit_cloth_chunk
// (the Python recipe's physics_port.py lines 178-463 and 985-1306, SHA-1 b8b69003c5ae388868ed8e5fff5f50a91263f98a).
// Python's name -> C++ name: snake_case -> CamelCase. The report text (`report.append`) is not ported; values computed only
// for it are not computed, except where the Python's computation can raise (then the raise is kept).
//
// The DOAX2 suit's MULTI_CLOTH (one per body type) is copied, its grid nodes and pinned rest points retargeted onto the
// DOA4 body, its springs rescaled, its writes renumbered to the converted object, its bone-23 colliders moved onto the
// chest, and (with the options) its leg colliders fitted to the legs, its free nodes started outside every collider and
// its thigh shapes moved back. weld_chest_cloth, band_motion and sink_hamstrings move part vertices before encoding.
//
// Numeric sites: each np.linalg.norm, `@`, math.dist and `** 0.5` is computed the way a census against the recipe's
// interpreter showed numpy 1.26.3 / CPython 3.12.1 compute it on the oracle PC (the comment at each site names its path).
// Pure C++.

#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <vector>

#include "doa4_suitconv_bust.h"
#include "doa4_suitconv_core.h"

namespace doa4::suitconv::cloth {

// One entry of prep_cloth's `where` (decl index -> (oid, k, part)).
struct WhereEntry {
  int64_t oid = 0;
  int64_t k = 0;
  core::Part* part = nullptr;
};
using Where = core::PyDict<int64_t, WhereEntry>;

// One CLOTH_DATA sheet within a MULTI_CLOTH chunk: (offset in .cat, DOAX2 written object).
struct ClothEntry {
  int64_t off = 0;
  int64_t obj = 0;
};

// find_cloth's (chunk offset, [ClothEntry], unique written objects in insertion order).
struct Found {
  int64_t mc = 0;
  std::vector<ClothEntry> cloths;
  std::vector<int64_t> objs;
};
// find_cloth(suit, keep): every MULTI_CLOTH of the suit's .cat whose cloths write an object `keep` holds (all when
// keep is nullopt, Python's None).
std::vector<Found> FindCloth(const core::Model& suit, const std::optional<std::set<int64_t>>& keep);

// One CLOTH_DATA sheet prepared for porting: its .cat offset, DOAX2 object id, and per-object decl -> converted part map.
struct SheetSpec {
  int64_t off = 0;
  int64_t obj = 0;
  Where where;
};

// prep_cloth's spec (mc, sheets, owner). All sheets of one MULTI_CLOTH chunk land on the same unskinned DOA4 owner.
struct Spec {
  int64_t mc = 0;
  std::vector<SheetSpec> sheets;
  int64_t owner = 0;
};
std::vector<Spec> PrepCloth(const core::Model& suit, const std::optional<std::set<int64_t>>& keep,
                            std::vector<std::optional<core::Object>>& objects);

// weld_chest_cloth(objects, chest, suit, cloth_objs, report). When all_objects is true, also includes non-cloth,
// non-accessory suit parts on other objects (e.g., skinned shoulder shirt panels meeting the chest cloth on the back).
void WeldChestCloth(std::vector<std::optional<core::Object>>& objects, int64_t chest, const core::Model& suit,
                    const std::set<int64_t>& cloth_objs, bool all_objects = false);

// band_motion(spec, objects, chest, report, fade, sink). When lock_border is true, band vertices lying on a non-chest
// object seam (e.g., sailor chest cloth meeting a skinned shoulder sleeve directly) keep zero bust morph so the seam
// stays closed under bust jiggle.
void BandMotion(const Spec& spec, std::vector<std::optional<core::Object>>& objects, int64_t chest, double fade = 0.04,
                double sink = 0.006, bool lock_border = false);

// sink_hamstrings(objects, suit, report, amount)
void SinkHamstrings(std::vector<std::optional<core::Object>>& objects, const core::Model& suit, double amount);

// Tuck covered back-hip pelvis skin and non-cloth underlayer meshes (e.g., underwear under a qipao skirt) radially
// inward behind the side slit so they cannot peek through the outer cloth skirt under motion.
void TuckPelvisBack(std::vector<std::optional<core::Object>>& objects, int64_t pelvis_oid, const core::Model& suit,
                    const std::vector<Spec>& cloth_specs);

// One entry of build_cloth's pins_out: (offset of the FIX_GRID rest point in the chunk, the retargeted point).
struct Pin {
  int64_t at = 0;
  core::Vec3 nv{};
};
// build_cloth(suit, spec, geos, bind4, maps, report, pins_out, bust_peak): the retargeted MULTI_CLOTH chunk. peak is
// bust_peak's (y, z) or nullopt (None). When chest_joint_x2 is non-null, original bone-0 colliders are retargeted
// through maps.At(0) from DOAX2 chest space into DOA4 chest space before MoveBustColliders shifts bone-23 colliders.
// When extend_back_collider is true (sailor uniforms), extends any central bone-0 torso ellipsoid's back face (-Z only,
// leaving +Z front untouched) out to 2 mm inside the rest back cloth hem so forward-shifted DOA4 chest bones do not
// leave the lower-back skin poking past the collider. waist (kX046): DOA4 has no waist bone, so MoveBustColliders puts the
// bone-23 colliders on the chest bone. With waist each point is taken from DOAX2's waist joint through maps.At(40), so the
// collider sits at the converted body's waist; without it they go to a point just under the bust peak.
struct WaistOrigin {
  core::Vec3 waist_x2;  // DOAX2 joint 40
  core::Vec3 chest4;    // DOA4 chest bone (0x9000)
};
std::vector<uint8_t> BuildCloth(const core::Model& suit, const Spec& spec, const std::vector<tpr::ObjGeo>& geos,
                                const core::PyDict<int64_t, core::Vec3>& bind4, const core::Maps& maps,
                                std::vector<Pin>* pins_out, const std::optional<std::array<double, 2>>& peak,
                                const core::Vec3* chest_joint_x2 = nullptr, bool extend_back_collider = false,
                                const WaistOrigin* waist = nullptr);

// fit_cloth_chunk(chunk, bones, bind_own, legs, hips, report, unstick, fit, back). bones: bone n (0..14) -> its bind
// position, in ascending n; legs: bone 6 and 12 -> the limb's vertices; hips: the pelvis object's vertices.
// When fit_pelvis_back is true, extends bone-2 back pelvis repulsor and bounding ellipsoids in -Z to clear the
// converted back hip/bikini geometry before UnstickNodes runs.
// hip_skin (SuitFix::fit_hip_balls): moves the two hip balls of bone 2 down and back, whole millimetres and as few as
// possible, until every point of the back of the pelvis lies 3 mm inside bone 2's own shapes. A Chinese dress is one file for
// several girls: made for Lei Fang's or Kasumi's hips it leaves part of Hitomi's, Kokoro's and Ayane's uncovered as soon as a
// thigh, and its shape with it, swings forward, and the skin then shows through the skirt.
std::vector<uint8_t> FitClothChunk(const std::vector<uint8_t>& chunk, const core::PyDict<int64_t, core::Vec3>& bones,
                                   const core::Vec3& bind_own, const std::map<int64_t, std::vector<core::Vec3>>& legs,
                                   const std::vector<core::Vec3>& hips, bool unstick, bool fit, double back,
                                   bool fit_pelvis_back = false, const std::vector<core::Vec3>* hip_skin = nullptr);

// The pelvis object's vertices without the parts the cloth is drawn with: hip_skin of FitClothChunk.
std::vector<core::Vec3> PelvisSkin(const std::vector<std::optional<core::Object>>& objects, int64_t pelvis_oid,
                                   const core::Model& suit, const std::vector<Spec>& cloth_specs);

// pin_rows(pins, objects, chest, bind4, report, suit): one row per pin (rel = the pin's offset in the chunk).
std::vector<bust::PinRow> PinRows(const std::vector<Pin>& pins, const std::vector<std::optional<core::Object>>& objects,
                                  int64_t chest, const core::PyDict<int64_t, core::Vec3>& bind4, const core::Model& suit);

// math.dist(p, q) for 3-vectors (CPython v3.12.1 Modules/mathmodule.c math_dist_impl and vector_norm, lines 2462-2590):
// the scaled, compensated sum of squares with the differential correction of the square root. Exposed for the test.
double MathDist(const core::Vec3& p, const core::Vec3& q);

// (P - p0) @ uu for one row of a P with more than one row (numpy 1.26.3 matmul of a C-contiguous (N, 3) array by a
// 3-vector calls cblas_dgemv; OpenBLAS 0.3.23's x86_64 dgemv_t_4.c handles m = 3 in its remainder loop, compiled with
// contraction): 0 + fma(a2, u2, fma(a0, u0, a1 * u1)). Chosen by census (0 mismatches over 1.09 million real rows; the
// plain sum and every other fused order miss). Exposed for the test.
double Gemv3(const core::Vec3& a, const core::Vec3& u);

// The order CPython 3.12 iterates set(keys) in, for ints (keys in insertion order; duplicates allowed). A port of
// setobject.c's insertion, resize and iteration (catx::SmallSetOrder is its special case of at most four keys).
// Exposed for the test.
std::vector<int64_t> PySetOrder(const std::vector<int64_t>& keys);

}  // namespace doa4::suitconv::cloth
