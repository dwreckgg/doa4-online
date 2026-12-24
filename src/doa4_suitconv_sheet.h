// Suit converter (X042 Stage 2): shared DOA4 native kind-2 retail cloth sheet core, deterministic Gao-Han Nelder-Mead
// optimizer, geometric standoff/raycast helpers, G1 cloth reader, and Xenos tiled DXT1 decoder.
// Port of oracle_042/scripts_snapshot/retail_sheet.py, ayane_sheet.py (_cloth_faces), and lei10/.../s3_tex_c1.py.
// Pure C++ (no SDK, no game bytes).

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <span>
#include <utility>
#include <vector>

#include "doa4_suitconv_core.h"

namespace doa4::suitconv::sheet {

using Vec3 = std::array<double, 3>;

struct Shape {
  uint8_t bone = 0;
  uint8_t kind = 0;
  std::array<double, 6> params{};
};

struct Kind2Sheet {
  uint8_t ring = 0, axis = 0, bone = 0, b3 = 0;
  uint16_t obj = 0;
  uint8_t cols = 0, segs = 0, split = 0;
  std::array<uint8_t, 3> raw9_11{};
  uint32_t flags = 0;
  std::array<double, 10> coeff{};
  std::vector<double> lateral;               // size segs (empty if absent)
  std::vector<double> segment;               // size cols (empty if absent)
  std::vector<int32_t> angle;                // size cols (empty if absent)
  std::vector<Vec3> anchor;                  // size cols (empty if absent)
  std::vector<std::vector<Vec3>> offsets;    // cols * segs column-major groups of member offsets, without TERM
  std::vector<uint32_t> map_words;           // packed (decl << 24) | byte_off | more_bit
  std::vector<Shape> shapes;
  std::array<uint8_t, 8> end_entry_8b{0xFF, 0, 0, 0, 0, 0, 0, 0};  // exact 8-byte 0xFF directory terminator
};

// Bounds-checked kind-2 sheet decode; throws ConvertError on truncated/corrupt input, OOB pointers, or unsupported lists.
Kind2Sheet DecodeSheetAt(std::span<const uint8_t> cat, uint32_t base, size_t entry_index = 0);
Kind2Sheet DecodeSheet(std::span<const uint8_t> cat, size_t entry_index = 0);

// Encodes record + 16-aligned lists at section offset `base` (must be 4-byte aligned).
core::Bytes EncodeSheet(const Kind2Sheet& s, uint32_t base = 0x10);

// Atomically appends 16-aligned +8 kind-2 section [dir_entry + end_entry_8b + EncodeSheet(s, 0x10) + pad16],
// sets u32(cat, 8) = sec_at (refusing non-zero old +8), and zeroes MULTI_CLOTH count and entry 0 (asserting old count == 1).
void PatchCatWithSheet(core::Bytes* cat, const Kind2Sheet& s);

// Bone frame in sheet bone's coordinates: local_pt = (p - origin) @ rot (rot columns are bone axes in sheet frame).
struct BoneFrame {
  Vec3 origin{};
  std::array<Vec3, 3> rot{};
};

std::map<int, BoneFrame> SheetFrames(const core::Model& m, int sheet_bone, bool add_virtual_thighs);

std::vector<Vec3> DeclPositions(const core::Model& m, int obj_id, int decl_id, const Vec3& H,
                                uint32_t* out_stride = nullptr);

std::vector<std::vector<Vec3>> SheetMeshRows(const core::Model& m, const Kind2Sheet& s, const Vec3& H);

// DOA4 simulated bind positions, shape [segs + 1][cols] (row 0 = anchors), closed rings only.
std::vector<std::vector<Vec3>> SheetBindPoints(const core::Model& m, const Kind2Sheet& s);

struct DerivedGeometry {
  std::vector<double> lateral;
  std::vector<double> segment;
  std::vector<Vec3> anchor;
};

DerivedGeometry DeriveClosed(const std::vector<std::vector<Vec3>>& rows);
DerivedGeometry DeriveOpen(const std::vector<std::vector<Vec3>>& rows);

// 9-sample linspace(0, 1, 9) on ring + column edges (dropping any sample with NaN).
std::vector<Vec3> EdgePoints(const std::vector<std::vector<Vec3>>& rows, const std::vector<Vec3>& anchor);

// Signed distance (m, positive outside) to kind 2 (capsule-out), 4 (ellipsoid), or 7 (tapered-z-capsule).
double ShapeSd(uint8_t kind, const std::array<double, 6>& params, const Vec3& local_pt);

// Minimum signed distance over shapes in sheet frame.
double PointStandoff(std::span<const Shape> shapes, const std::map<int, BoneFrame>& frames, const Vec3& p);

// 8 azimuth sectors in degrees matching retail_sheet.SECTORS (-1 if outside / NaN).
int SectorIndex(double az_deg);

// Per-row, per-sector median node standoff to nearest shape (NaN where empty).
std::vector<std::array<double, 8>> StandoffTable(std::span<const Shape> shapes,
                                                 const std::vector<std::vector<Vec3>>& rows,
                                                 const std::map<int, BoneFrame>& frames);

double MirrorMargin(const Shape& a, const Shape& b);

// Minimum radial clearance (v[3] - radial) for local_pts inside [v[4], v[5]] (NaN if no point in span).
double CapsuleClearance(const std::array<double, 6>& params, std::span<const Vec3> local_pts);

// Per-point radial clearances for local_pts inside [v[4], v[5]] (for callers that check span count >= 50).
std::vector<double> CapsuleClearanceAll(const std::array<double, 6>& params, std::span<const Vec3> local_pts);

// Horizontal ray (x/r, 0, z/r) from (0, y, 0), Moller-Trumbore: NaN on miss, max(t) on hit.
std::vector<double> RayHits(std::span<const Vec3> pts, std::span<const std::array<Vec3, 3>> tris);

struct NmResult {
  std::vector<double> x;
  double fval = 0.0;
  int evals = 0;
};

// Deterministic adaptive Nelder-Mead (Gao-Han coefficients) matching retail_sheet.nelder_mead.
NmResult NelderMead(const std::function<double(std::span<const double>)>& fn, std::span<const double> x0,
                    std::span<const double> step, int max_iters = 3000, double ftol = 1e-14);

struct RgbImage {
  int w = 0;
  int h = 0;
  std::vector<uint8_t> rgb;  // w * h * 3 bytes, row-major [y][x][c]
};

RgbImage DecodeXenosDxt1(std::span<const uint8_t> tpr_bytes, int tex_index);
// The colour of the tex_index-th TX2D of x: Xenos DXT1, DXT2/3 and DXT4/5 (alpha ignored) and tiled 8_8_8_8. Throws
// ConvertError for any other format.
RgbImage DecodeXenosRgb(const tpr::Xpr& x, int tex_index);
// Rewrites every opaque tiled 8_8_8_8 texture of 1024 x 1024 texels or more (4 MiB and up) as DXT1 of the same size, an
// eighth of the bytes; the others stay as they are. Whole-number arithmetic only, so every build writes the same bytes.
// Throws ConvertError when such a texture has see-through texels, mip levels or another layout than the suits use.
void PackLargeRgba(std::vector<core::TexSpan>& textures);
std::array<uint8_t, 3> SampleNearestTexel(const RgbImage& img, double u, double v);

// Reflection (group 0x02) and shadow (group 0x04) copy object IDs from .cat type-2 channel map.
std::set<int64_t> CopyObjects(std::span<const uint8_t> cat);

struct G1ClothData {
  std::vector<Vec3> nodes;
  std::vector<std::vector<std::pair<int, int>>> writes;
  int obj_id = -1;
  std::vector<std::array<int, 3>> faces;
};

G1ClothData ReadG1Cloth(std::span<const uint8_t> cat);

}  // namespace doa4::suitconv::sheet
