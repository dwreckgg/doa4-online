// Suit converter (X040 Task 7a): rule T1, the suit's own kind-1 swing chains carried to the converted .cat +8 (--port-chains,
// --chain-rest-pull), a port of the frozen snapshot's chain_port.py (read_doax2, prep, build, port_shapes, merge; snapshot
// physics_spike/scripts/chain_port.py). Three hooks in ConvertSuit at Level::kX040 on a fix-table chain suit, in
// convert.main's order (convert.py:1779-1784, 2017-2030):
//   1. Prep right after W2 and before encode_objects: finds each chain's converted part (rule A1's part), moves a part that
//      sits in a skinned object to the rigid object of the chain's bone, places it rigidly (local origin at the A1 map's
//      image of the pivot), makes it writable, and moves the seam partners of other parts onto it;
//   2. Build after build_cat: the physics section for .cat +8 (records, shape lists, B / C / D / E blocks);
//   3. MergeHead before attach, only when rule H1 carried a head physics section (Tina): the chains join its directory.
// X040 Task 7b adds rule H2 (--head-fit, convert.py:1672-1704) below: on vks_cs_a and vcr_cs_g the suit's head pieces take
// the DOAX2 -> DOA4 head translation instead of the torso map (ApplyHeadFit, after rule A1 and before build_objects), and
// each moved part carries it as Part::head_T, which Prep uses as the chain anchor (piv0 + head_T, chain_port.py:135-136).
// --chain-head-on-neck (vks_cs_a, the Kasumi COS. 9 ears) is Prep's head_ok condition (:103-105), the per-decl D words of
// a skinned object and the carried one-entry shape list: the same code as every chain. H2's report text (worst, moved_h,
// report.append, np.linalg.norm in worst) is not ported; its one assert ("rule H2: the two heads differ in shape") fails
// the suit at stage "head_fit".
//
// Not ported (report text only, as neck.h): _profile, _inside, depth / near / desc, the skin2 / skin4 gather
// (convert.py:2021-2025), reach and max(reaches), every report.append, _translation's mean (it feeds the report only).
// Dropped with its reason (ledger X040-R18): _rigid_fit (np.linalg.svd / det) and its assert (chain_port.py:144-148). It
// only checks that DOAX2's object origin is the chain pivot; it changes no byte, and a port without SVD cannot run it.
// Every other assert stays and fails the suit at stage "chains" with the rule's text: :40, :52, :67, :95, :101, :112,
// :156, :247, :325, :362, :365, :380, :382, :476, :477, and _translation's raise (:221-228, without the lstsq text).
//
// Numerics (census CENSUS.md rows 1-3, 5, 12, 13, 16-21): the anchor `sum(wt * maps[bb](piv0))` is plain sequential from
// +0.0 (Python's sum starts at the int 0); `np.round(u / norm, 3)` = num::NpRoundDecimals; the no-axis norm =
// sqrt(num::NpDotFused); norm(J, axis=0) = sqrt of NpSumAxis0 of the squares; r4.mean() = NpMean1D; `.sum(2)` of the
// seam distances = NpSumLastAxis; np.argmin = num::NpArgmin (first tied index); np.hypot (an assert input only) =
// sqrt(x*x + y*y); _jac adds `p[j] + e * eye[i][j]` to every coordinate (a -0.0 becomes +0.0 on the + side). The C blocks
// are copied as their 16 raw bytes (Python unpacks and repacks float32 values: the same bits, -0.0 included, for every
// value but a signalling NaN, which the Python would quiet). Pure C++.

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "doa4_suitconv_core.h"
#include "doa4_suitconv_sheet.h"
#include "doa4_suitconv_tpr.h"

namespace doa4::suitconv::chains {

// --chain-rest-pull 0 0.10 -0.02 (flags.tsv, vco_cs_i; argparse type=float of each word): the fix table's chain_rest_pull.
inline constexpr core::Vec3 kRestPull{0.0, 0.10, -0.02};

// _jac(f, p, e=0.01) (chain_port.py:235-237; hair_port.py:62-64 is the same central difference, X040 Task 8, census row
// 18): column i = (f(p + e*eye[i]) - f(p - e*eye[i])) / (2*e); the +/- reaches every coordinate (p[j] + 0.0 turns a -0.0
// into +0.0, p[j] - 0.0 keeps it). J[row][col]. One definition for both rules (a template so rule H3's tests can pass a
// synthetic map); f is any callable Vec3 -> Vec3 (core::RetargetMap in production). Instantiated in converter sources only,
// which include doa4_suitconv_fp.h first.
template <class F>
std::array<core::Vec3, 3> Jac(const F& f, const core::Vec3& p) {
  const double e = 0.01;
  std::array<core::Vec3, 3> J{};
  for (int i = 0; i < 3; ++i) {
    core::Vec3 a, b;
    for (int j = 0; j < 3; ++j) {
      const double ej = e * (i == j ? 1.0 : 0.0);
      a[j] = p[j] + ej;
      b[j] = p[j] - ej;
    }
    const core::Vec3 fa = f(a), fb = f(b);
    for (int r = 0; r < 3; ++r) J[r][i] = (fa[r] - fb[r]) / (2 * e);
  }
  return J;
}

// One kind-1 chain of the DOAX2 .cat (read_doax2's dict), plus what prep adds to it.
struct Chain {
  std::vector<uint8_t> rec;                                // the 0x68 record bytes
  int64_t record = 0;                                      // its offset from the table base
  int joints = 0, bone = 0;                                // +0, +1
  int64_t obj = 0;                                         // B target word & 0x0FFF
  std::vector<std::vector<std::array<uint8_t, 16>>> blocks;  // C: per joint its vec4 words, verbatim (no terminator)
  std::vector<std::vector<uint32_t>> words;                // D: per vertex its word and seam duplicates, bit 0 cleared
  int64_t shape_list = 0;                                  // A - base
  std::vector<std::vector<uint8_t>> shapes;                // A: the 0x1C-byte entries before the 0xFF one
  // prep: k_src -> (k, part), ascending k_src (Python's kmap in sorted k_src order); the frame object; head_ok
  std::vector<std::pair<int64_t, std::pair<int64_t, core::Part*>>> kmap;
  int64_t frame = 0;
  bool head_ok = false;
  // Vertex-anchored kind-1 chain (rec[0x44] bit 31 set): runtime sub_82338668 copies (x, y, z) from object rec[2],
  // decl ((w44 >> 24) & 0x7F), byte offset (w44 & 0xFFFFFF) into the chain's pivot each frame.
  struct Anchor {
    int64_t oid = -1;
    uint64_t vi = 0;
    const core::Part* part = nullptr;
  };
  std::optional<Anchor> anchor;
  // A one-joint chain without vertex lists whose target word names a whole object in its high half (the game turns the
  // object about its node). Prep writes the lists that move the same vertices the same way.
  bool node_target = false;
};
struct PlanEntry {
  Chain c;
  int64_t oid = 0, k = 0;
  core::Part* p = nullptr;
};
using Plan = std::vector<PlanEntry>;

// One kind-2 cloth sheet of a DOAX2 suit .cat (tdpack table at .cat +8), plus what PrepSheets adds to it.
struct SheetEntry {
  sheet::Kind2Sheet s;
  int64_t oid = 0;
  int64_t frame = 0;
  std::vector<std::pair<int64_t, core::Part*>> kmap;  // k_src -> converted part, ascending k_src
};
using SheetPlan = std::vector<SheetEntry>;

// read_doax2(cat): the kind-1 chains of a DOAX2 suit .cat (tdpack table at .cat +8). When keep is supplied on a
// multi-copy suit whose tdpack holds one sub-pack per body copy, selects the sub-pack matching keep via sec2 0x01000200.
std::vector<Chain> ReadDoax2(std::span<const uint8_t> cat,
                             const std::optional<std::set<int64_t>>& keep = std::nullopt);

// All kind-2 cloth sheets of a DOAX2 suit .cat (tdpack table at .cat +8).
std::vector<sheet::Kind2Sheet> ReadDoax2Sheets(std::span<const uint8_t> cat,
                                               const std::optional<std::set<int64_t>>& keep = std::nullopt);

// prep(suit, objects, report, only, maps, chan2id, body, head_on_neck). `only` is the fix table's port_chains: "" = the
// bare flag (every chain), else a comma list of DOAX2 object ids (empty items skipped). nullopt = Python's None (no .cat,
// no tdpack offset, or no kind-1 chain).
std::optional<Plan> Prep(const core::Model& suit, std::vector<std::optional<core::Object>>& objects, const char* only,
                         const core::Maps& maps, const core::PyDict<int64_t, int64_t>& chan2id, const core::Model& body,
                         bool head_on_neck, const std::optional<std::set<int64_t>>& keep = std::nullopt);

// Prep DOAX2 kind-2 cloth sheets: locate each sheet's converted parts, move skinned accessory sheet parts onto the rigid
// object of the sheet's bone (re-mapping misplaced accessories through the sheet bone's retarget map when body/maps
// are supplied), mark them writable, and clear any bust motion on them.
std::optional<SheetPlan> PrepSheets(const core::Model& suit, std::vector<std::optional<core::Object>>& objects,
                                    const core::PyDict<int64_t, int64_t>& chan2id,
                                    const core::Model* body = nullptr, const core::Maps* maps = nullptr,
                                    const core::PyDict<int64_t, core::Vec3>* bind4 = nullptr,
                                    const std::optional<std::set<int64_t>>& keep = std::nullopt);

// True when the prepared sheet plan includes an open bone-0 collar flap (e.g., sailor uniform back collar).
bool HasCollarSheet(const SheetPlan& plan);

// Cull strictly interior shoulder-skin triangles hidden under short sleeves (channels 0x9108/0x910E),
// keeping the exposed neck/collarbone (|x| < 0.085) and the outer arm cuff overlap + arm-skin seam untouched so the
// underlying body shoulder mesh can never poke through the sleeve/armpit under fighting arm poses.
void CullCoveredSleeveSkin(std::vector<std::optional<core::Object>>& objects,
                           const core::PyDict<int64_t, int64_t>& chan2id, const core::Model& body,
                           const core::Model& suit);

// build(plan, objects, geos, bind4, chan2id, body, maps, ..., rest_pull): the .cat +8 section (offsets from its start).
// rest_pull writes kRestPull at +0x24 of every record.
std::vector<uint8_t> Build(const Plan& plan, const std::vector<std::optional<core::Object>>& objects,
                           const std::vector<tpr::ObjGeo>& geos, const core::PyDict<int64_t, core::Vec3>& bind4,
                           const core::PyDict<int64_t, int64_t>& chan2id, const core::Model& body, const core::Maps& maps,
                           bool rest_pull);

// How BuildSection adapts a kind-2 sheet. The defaults are kX044's; kX046 sets authored.
struct SheetTuning {
  // Closed skirt rings keep DOAX2's own cinch (the lateral chord limit as a share of the rest chord) and its flare, inertia
  // and step coefficients. Off: the ring opens to at least 98 % of the rest chord and coefficients 2, 4 and 9 are raised to
  // 0.55, 0.020 and 0.012, which made fitted skirts stand off the body.
  bool authored = false;
  bool thigh_margin = true;  // the extra 8 mm on the main thigh colliders
};

// Build a .cat +8 physics section from optional kind-1 chains and/or optional kind-2 sheets. When sheets is null/empty,
// matches Build(*chains, ...) byte-for-byte.
std::vector<uint8_t> BuildSection(const Plan* chains, const SheetPlan* sheets,
                                  const std::vector<std::optional<core::Object>>& objects,
                                  const std::vector<tpr::ObjGeo>& geos, const core::PyDict<int64_t, core::Vec3>& bind4,
                                  const core::PyDict<int64_t, int64_t>& chan2id, const core::Model& body,
                                  const core::Maps& maps, bool rest_pull, const SheetTuning& tuning = {});

// merge(head_section, chain_section, ref_cat) (Tina: rule H1's head physics plus the chains): one section.
std::vector<uint8_t> MergeHead(std::span<const uint8_t> head, std::span<const uint8_t> chain,
                               std::span<const uint8_t> ref_cat);

// ---------------------------------------------------------------- TEST ONLY seams (task-7a-s5-audit.md item 3)
// The shape-list key's side: np.round(unit, 3) per component (NpRoundDecimals); keys compare by value (-0.0 == 0.0).
core::Vec3 GroupKeyOf(const core::Vec3& unit);
// sum(wt * np.array(maps[bb](piv0)) for bb, wt in blend): sequential from +0.0, one add per term (census row 16).
core::Vec3 AnchorSum(const core::Blend& blend, const core::Maps& maps, const core::Vec3& piv0);
// The record header build() writes: the pivot at +0x14 and, with rest_pull, kRestPull at +0x24 (float32 each).
void WriteRecordHeader(std::vector<uint8_t>& rec, const core::Vec3& piv, bool rest_pull);

// ---------------------------------------------------------------- X040 Task 7b: rule H2 (--head-fit, convert.py:1672-1704)
// head_box(m, origin, obj_index): every decl of object `obj_index` (default 0; 2 for vcoAA.tpr whose geo[0..1] are eyes),
// each decl's position element (stream 0, usage 0, usage index 0) over its head[5] vertices, '>3f' widened to double, plus
// origin; returns (P.min(0), P.max(0)).
std::pair<core::Vec3, core::Vec3> HeadBox(const core::Model& m, const core::Vec3& origin, size_t obj_index = 0);
// HeadBox's last two lines on given points (test seam): P = np.array(P) + np.array(origin); P.min(0), P.max(0).
std::pair<core::Vec3, core::Vec3> BoxOf(std::span<const core::Vec3> P, const core::Vec3& origin);
// The shape assert (`np.abs((hi4 - lo4) - (hi2 - lo2)).max() < 0.001`, else "rule H2: the two heads differ in shape";
// a NaN fails it) and T_head = (lo4 + hi4) / 2 - (lo2 + hi2) / 2. h2 = the DOAX2 head's (lo, hi), h4 = the DOA4 head's.
core::Vec3 HeadTranslation(const std::pair<core::Vec3, core::Vec3>& h2, const std::pair<core::Vec3, core::Vec3>& h4);
// H2's part loop: a part of `suit` (p.model is suit), not native, with a non-empty srcv, whose every srcv vertex has all of
// its weights > 1e-4 on HEAD_IDS {1, 8, 27} (a vertex with no weight above 1e-4 passes), moves: pos = srcv pos + T (w4 and
// raws kept) and head_T = T.
void ApplyHeadFit(std::vector<core::Part*>& parts, const core::Model& suit, const core::Vec3& T);

// ---------------------------------------------------------------- TEST ONLY: a DOA4-layout chain section read back
// The section Build writes (the table at the section start; offsets from its start). Per kind-1 record: joints and bone
// (+0, +1), the pivot (+0x14, float32 widened), the B target word, the shape-list entries (0x1C bytes each, up to the
// one whose byte 1 is 0xFF), per joint its C vec4 words (16 raw bytes, the 999 terminator not included) and the D words as
// written (bit 0 kept, up to 0xFFFFFFFF).
struct ChainRecord {
  int joints = 0, bone = 0;
  core::Vec3 pivot{};
  uint32_t target = 0;
  std::vector<std::vector<uint8_t>> shapes;
  std::vector<std::vector<std::array<uint8_t, 16>>> blocks;
  std::vector<uint32_t> words;
};
std::vector<ChainRecord> ReadDoa4Chains(std::span<const uint8_t> section);

}  // namespace doa4::suitconv::chains
