#include "doa4_suitconv_fp.h"

#include "doa4_acc_splice.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "doa4_suitconv_be.h"
#include "doa4_suitconv_recipe.h"
#include "doa4_suitconv_tpr.h"

namespace doa4::acc {
namespace {

namespace sc = doa4::suitconv;
namespace tp = doa4::suitconv::tpr;
namespace be = doa4::suitconv::be;

[[noreturn]] void Fail(const std::string& msg) { throw sc::ConvertError(msg); }

void Require(bool cond, const std::string& msg) {
  if (!cond) Fail(msg);
}

bool IsFiniteF(float v) {
  const uint32_t bits = std::bit_cast<uint32_t>(v);
  return (bits & 0x7F800000u) != 0x7F800000u;
}

bool IsFiniteD(double v) {
  const uint64_t bits = std::bit_cast<uint64_t>(v);
  return (bits & 0x7FF0000000000000ull) != 0x7FF0000000000000ull;
}

// IEEE-754 double square root without <cmath> or libm calls (6 Newton steps
// from halved-exponent estimate give full 53-bit precision across all scales).
double SafeSqrtD(double x) {
  if (!IsFiniteD(x) || !(x > 0.0)) return 0.0;
  const uint64_t xb = std::bit_cast<uint64_t>(x);
  const uint64_t guess_bits = (xb >> 1) + (0x3FFull << 51);
  double r = std::bit_cast<double>(guess_bits);
  if (!(r > 0.0)) r = 1.0;
  for (int i = 0; i < 6; ++i) {
    r = 0.5 * (r + x / r);
  }
  return r;
}

uint32_t AlUp(uint32_t v, uint32_t align) {
  const uint32_t rem = v % align;
  return rem == 0 ? v : (v + (align - rem));
}

void PadZeros(std::vector<uint8_t>& buf, uint32_t align) {
  const uint32_t rem = static_cast<uint32_t>(buf.size() % align);
  if (rem != 0) buf.resize(buf.size() + (align - rem), 0);
}

uint8_t GirlSlotForCharacter(uint8_t character) {
  // Explicit DOAX2 itm.afs type-11 girl_slot order (slots 0..8; slot 9 is Zack).
  // DOA4's GirlRecipe::body_index orders Leifang (8) before Ayane (10), whereas DOAX2
  // itm.afs orders Ayane as slot 4 and Leifang as slot 5.
  switch (character) {
    case 1u:  return 0u;  // Tina
    case 5u:  return 1u;  // Kasumi
    case 7u:  return 2u;  // Helena
    case 10u: return 3u;  // Kokoro
    case 13u: return 4u;  // Ayane
    case 12u: return 5u;  // Leifang
    case 15u: return 6u;  // Lisa
    case 20u: return 7u;  // Christie
    case 21u: return 8u;  // Hitomi
    default:
      Fail("SpliceCostume: unknown character ID " + std::to_string(character));
  }
}

void ValidateCatHeader(std::span<const uint8_t> cat) {
  Require(cat.size() >= 24u, "SpliceCostume: base_cat shorter than 24-byte header");
  Require(cat[0] == 'C' && cat[1] == 'A' && cat[2] == 'T' && cat[3] == 0,
          "SpliceCostume: base_cat bad CAT magic");
  const be::Reader rd(cat);
  const uint32_t d4 = rd.U32(4);
  Require(d4 >= 24u && d4 <= cat.size(), "SpliceCostume: base_cat directory offset out of range");
}

void PatchBufSpanBase(std::vector<uint8_t>& desc, uint32_t new_base) {
  Require(desc.size() >= 8u, "SpliceCostume: buffer descriptor shorter than 8 bytes");
  const be::Reader rd(desc);
  const size_t base_off = desc.size() - 8u;
  const uint32_t orig_w = rd.U32(static_cast<int64_t>(base_off));
  Require((new_base & 3u) == 0u, "SpliceCostume: relocated buffer base misaligned");
  be::PackIntoU32(desc, base_off, new_base | (orig_w & 3u));
}

std::vector<uint8_t> RemapTexDesc(std::span<const uint8_t> blob, uint32_t tex_base, uint64_t tex_data_size) {
  Require(blob.size() >= 24u, "SpliceCostume: TX2D descriptor shorter than 24 bytes");
  const auto [rel_base, rel_mip] = tp::TexAddrs(blob);
  Require(rel_base <= tex_data_size, "SpliceCostume: TX2D base offset out of tex_data bounds");
  const uint64_t new_base = uint64_t(rel_base) + tex_base;
  uint64_t new_mip = 0;
  if (rel_mip != 0u) {
    Require(rel_mip <= tex_data_size, "SpliceCostume: TX2D mip offset out of tex_data bounds");
    new_mip = uint64_t(rel_mip) + tex_base;
  }
  return tp::TexSet(blob, static_cast<int64_t>(new_base), static_cast<int64_t>(new_mip));
}

struct Attachment {
  uint32_t obj_index = 0;
  uint32_t bone_id = 0;
  std::array<float, 16> matrix{};
};

std::vector<Attachment> CollectAttachments(const AccChunkData& chunk, uint8_t girl_slot, size_t slot_idx) {
  std::vector<Attachment> out;
  if (!chunk.girl_attaches.empty()) {
    for (const AccGirlAttach& ga : chunk.girl_attaches) {
      if (ga.girl_slot != girl_slot) continue;
      Require(ga.obj_index < chunk.geos.size(), "SpliceCostume: girl_attaches obj_index out of range");
      out.push_back({ga.obj_index, ga.bone_id, ga.matrix});
    }
    Require(!out.empty(),
            "SpliceCostume: AccChunkData has no girl_attaches record for girl_slot " + std::to_string(girl_slot));
    return out;
  }

  static constexpr std::array<float, 16> kIdent = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  const uint32_t fallback_bone = (slot_idx == 2u) ? 3u : 1u;
  for (uint32_t oi = 0; oi < chunk.geos.size(); ++oi) {
    uint32_t bone = fallback_bone;
    if (!chunk.attach_bones.empty()) {
      Require(oi < chunk.attach_bones.size(), "SpliceCostume: attach_bones shorter than geos");
      if (chunk.attach_bones[oi] == 0xFFFFFFFFu) continue;
      bone = chunk.attach_bones[oi];
    }
    out.push_back({oi, bone, kIdent});
  }
  Require(!out.empty(), "SpliceCostume: AccChunkData has no attached objects");
  return out;
}

struct Type0Spec {
  uint8_t bone = 1;
  uint8_t thr = 40;
  std::array<float, 6> params{};
  std::array<float, 3> pivot{};
  uint16_t oid = 0;
};

struct RigidSpec {
  uint16_t channel = 0;
  uint8_t oid = 0;
};

void WriteBoundsBlock(std::vector<uint8_t>& out, const std::array<float, 3>& center, float radius,
                      const std::array<float, 3>& half) {
  out.resize(48u, 0);
  be::PackIntoU32(out, 0u, std::bit_cast<uint32_t>(center[0]));
  be::PackIntoU32(out, 4u, std::bit_cast<uint32_t>(center[1]));
  be::PackIntoU32(out, 8u, std::bit_cast<uint32_t>(center[2]));
  be::PackIntoU32(out, 12u, std::bit_cast<uint32_t>(radius));
  be::PackIntoU32(out, 16u, std::bit_cast<uint32_t>(center[0]));
  be::PackIntoU32(out, 20u, std::bit_cast<uint32_t>(center[1]));
  be::PackIntoU32(out, 24u, std::bit_cast<uint32_t>(center[2]));
  be::PackIntoU32(out, 28u, std::bit_cast<uint32_t>(1.0f));
  be::PackIntoU32(out, 32u, std::bit_cast<uint32_t>(half[0]));
  be::PackIntoU32(out, 36u, std::bit_cast<uint32_t>(half[1]));
  be::PackIntoU32(out, 40u, std::bit_cast<uint32_t>(half[2]));
  be::PackIntoU32(out, 44u, 0u);
}

void PatchObjInfoBounds(tp::ObjInfo& info, const std::array<float, 3>& center, float radius,
                        const std::array<float, 3>& half) {
  WriteBoundsBlock(info.bounds, center, radius, half);
  std::vector<uint8_t> sub_bounds;
  WriteBoundsBlock(sub_bounds, center, radius, half);
  for (tp::Bytes& sub : info.infos) {
    if (sub.size() >= 0x50u) {
      std::copy(sub_bounds.begin(), sub_bounds.end(), sub.begin() + 0x20);
    }
  }
}

void ValidateChunkBasics(const AccChunkData& chunk) {
  Require(!chunk.geos.empty(), "SpliceCostume: AccChunkData has empty geos");
  Require(chunk.geos.size() == chunk.infos.size(), "SpliceCostume: AccChunkData geos/infos size mismatch");
  for (const tp::Res& r : chunk.textures) {
    Require(r.blob.size() >= 24u, "SpliceCostume: AccChunkData TX2D descriptor too short");
  }
  for (const tp::Res& r : chunk.vbufs) {
    Require(r.blob.size() >= 8u, "SpliceCostume: AccChunkData VBUF descriptor too short");
  }
  for (const tp::Res& r : chunk.ibufs) {
    Require(r.blob.size() >= 8u, "SpliceCostume: AccChunkData IBUF descriptor too short");
  }
}

// Clones or reuses VBUF storage so two distinct transforms on the same VBUF never alias.
uint32_t TransformObjectVertices(const tp::ObjGeo& og, const AccChunkData& chunk, const Attachment& att,
                                 const FitTransform& fit, bool center_at_pivot, std::vector<uint8_t>& work_geo,
                                 std::vector<tp::Res>& chunk_vbufs,
                                 std::unordered_map<uint64_t, uint64_t>& vtx_owner, uint64_t owner_tag,
                                 tp::ObjGeo& out_geo, std::array<float, 3>& out_pivot,
                                 std::array<float, 3>& out_bounds_center, std::array<float, 3>& out_half,
                                 float& out_radius) {
  Require(IsFiniteF(fit.tx) && IsFiniteF(fit.ty) && IsFiniteF(fit.tz) && IsFiniteF(fit.scale),
          "SpliceCostume: non-finite FitTransform");
  for (float mv : att.matrix) Require(IsFiniteF(mv), "SpliceCostume: non-finite attach matrix");

  struct VtxPos {
    uint64_t at = 0;
    std::array<float, 3> p{};
  };

  // Detect whether any referenced VBUF is already owned by a different attachment; if so, clone
  // cleanly from immutable chunk.geo_data (never from mutated work_geo or self-overlapping iterators).
  std::unordered_map<uint32_t, uint32_t> cloned_vb;
  auto resolve_vb = [&](uint32_t vb_idx) -> uint32_t {
    Require(vb_idx < chunk.vbufs.size() && vb_idx < chunk_vbufs.size(),
            "SpliceCostume: Decl VBUF index out of range");
    auto it = cloned_vb.find(vb_idx);
    if (it != cloned_vb.end()) return it->second;

    const auto [orig_base, orig_sz] = tp::BufSpan(chunk.vbufs[vb_idx].blob);
    Require(uint64_t(orig_base) + orig_sz <= chunk.geo_data.size(),
            "SpliceCostume: VBUF span out of geo_data bounds");
    bool conflict = false;
    for (const auto& [off, tag] : vtx_owner) {
      if (off >= orig_base && off < uint64_t(orig_base) + orig_sz && tag != owner_tag) {
        conflict = true;
        break;
      }
    }
    if (!conflict) {
      cloned_vb[vb_idx] = vb_idx;
      return vb_idx;
    }
    PadZeros(work_geo, 0x1000u);
    const uint32_t new_base = static_cast<uint32_t>(work_geo.size());
    work_geo.insert(work_geo.end(), chunk.geo_data.begin() + orig_base,
                    chunk.geo_data.begin() + orig_base + orig_sz);
    tp::Res nb = chunk.vbufs[vb_idx];
    PatchBufSpanBase(nb.blob, new_base);
    const uint32_t new_idx = static_cast<uint32_t>(chunk_vbufs.size());
    chunk_vbufs.push_back(std::move(nb));
    cloned_vb[vb_idx] = new_idx;
    return new_idx;
  };

  std::vector<VtxPos> pts;
  std::unordered_map<uint64_t, size_t> seen_offsets;
  const std::array<float, 16>& m = att.matrix;

  out_geo = og;
  for (tp::Decl& dc : out_geo.decls) {
    const uint32_t nverts = dc.head[5];
    if (dc.head[3] > 0 || nverts > 0) {
      Require(dc.head[2] < chunk.ibufs.size(), "SpliceCostume: Decl IBUF index out of range");
      const auto [ib_base, ib_sz] = tp::BufSpan(chunk.ibufs[dc.head[2]].blob);
      Require(uint64_t(ib_base) + ib_sz <= chunk.geo_data.size(), "SpliceCostume: IBUF span out of geo_data bounds");
    }
    if (nverts == 0) continue;

    const uint32_t orig_vb = dc.Vb();
    const uint32_t use_vb = resolve_vb(orig_vb);
    if (use_vb != orig_vb && !dc.tails.empty() && dc.tails[0].size() >= 4u) {
      be::PackIntoU32(dc.tails[0], 0u, use_vb);
    }
    const tp::DeclElem* pe = nullptr;
    for (size_t i = 0; i + 1 < dc.elems.size(); ++i) {
      if (dc.elems[i].a == 0 && dc.elems[i].e == 0 && dc.elems[i].f == 0) {
        pe = &dc.elems[i];
        break;
      }
    }
    if (!pe) continue;
    Require(pe->c == 0x2A23B9u, "SpliceCostume: unsupported non-FLOAT3 vertex position format");

    const auto [vb_base, vb_sz] = tp::BufSpan(chunk_vbufs[use_vb].blob);
    const uint32_t stride = dc.Stride();
    Require(stride >= uint32_t(pe->b) + 12u, "SpliceCostume: Decl stride smaller than position element");
    const uint64_t needed = uint64_t(nverts - 1u) * stride + pe->b + 12u;
    Require(needed <= vb_sz && uint64_t(vb_base) + needed <= work_geo.size(),
            "SpliceCostume: vertex attributes extend past VBUF span");

    const be::Reader grd(work_geo);
    for (uint32_t j = 0; j < nverts; ++j) {
      const uint64_t at = uint64_t(vb_base) + uint64_t(j) * stride + pe->b;
      if (seen_offsets.contains(at)) continue;
      const float x = grd.F32(static_cast<int64_t>(at));
      const float y = grd.F32(static_cast<int64_t>(at) + 4);
      const float z = grd.F32(static_cast<int64_t>(at) + 8);
      const double mx = double(x) * m[0] + double(y) * m[4] + double(z) * m[8] + m[12];
      const double my = double(x) * m[1] + double(y) * m[5] + double(z) * m[9] + m[13];
      const double mz = double(x) * m[2] + double(y) * m[6] + double(z) * m[10] + m[14];
      const float px = static_cast<float>(mx * fit.scale + fit.tx);
      const float py = static_cast<float>(my * fit.scale + fit.ty);
      const float pz = static_cast<float>(mz * fit.scale + fit.tz);
      Require(IsFiniteF(px) && IsFiniteF(py) && IsFiniteF(pz), "SpliceCostume: transformed vertex is non-finite");
      seen_offsets.emplace(at, pts.size());
      pts.push_back({at, {px, py, pz}});
      vtx_owner[at] = owner_tag;
    }
  }

  if (pts.empty()) {
    out_pivot = {static_cast<float>(double(m[12]) * fit.scale + fit.tx),
                 static_cast<float>(double(m[13]) * fit.scale + fit.ty),
                 static_cast<float>(double(m[14]) * fit.scale + fit.tz)};
    out_bounds_center = {0.0f, 0.0f, 0.0f};
    out_half = {0.0f, 0.0f, 0.0f};
    out_radius = 0.0f;
    return static_cast<uint32_t>(pts.size());
  }

  std::array<float, 3> pmin = pts[0].p;
  std::array<float, 3> pmax = pts[0].p;
  for (const VtxPos& vp : pts) {
    for (int c = 0; c < 3; ++c) {
      if (vp.p[c] < pmin[c]) pmin[c] = vp.p[c];
      if (vp.p[c] > pmax[c]) pmax[c] = vp.p[c];
    }
  }
  const std::array<float, 3> center = {0.5f * (pmin[0] + pmax[0]), 0.5f * (pmin[1] + pmax[1]),
                                       0.5f * (pmin[2] + pmax[2])};
  out_half = {0.5f * (pmax[0] - pmin[0]), 0.5f * (pmax[1] - pmin[1]), 0.5f * (pmax[2] - pmin[2])};
  const double r2 = double(out_half[0]) * out_half[0] + double(out_half[1]) * out_half[1] +
                    double(out_half[2]) * out_half[2];
  out_radius = static_cast<float>(SafeSqrtD(r2));

  if (center_at_pivot) {
    out_pivot = center;
    out_bounds_center = {0.0f, 0.0f, 0.0f};
  } else {
    out_pivot = {0.0f, 0.0f, 0.0f};
    out_bounds_center = center;
  }

  for (const VtxPos& vp : pts) {
    const float wx = center_at_pivot ? (vp.p[0] - center[0]) : vp.p[0];
    const float wy = center_at_pivot ? (vp.p[1] - center[1]) : vp.p[1];
    const float wz = center_at_pivot ? (vp.p[2] - center[2]) : vp.p[2];
    be::PackIntoU32(work_geo, vp.at, std::bit_cast<uint32_t>(wx));
    be::PackIntoU32(work_geo, vp.at + 4u, std::bit_cast<uint32_t>(wy));
    be::PackIntoU32(work_geo, vp.at + 8u, std::bit_cast<uint32_t>(wz));
  }
  return static_cast<uint32_t>(pts.size());
}

std::vector<uint8_t> BuildType0Record(const Type0Spec& t) {
  be::Writer w;
  w.U8(1u);      // mode = 1 (standard 56-byte detachable hat/glasses descriptor)
  w.U8(t.bone);  // DOA4 skeleton bone index (1 = head)
  w.U8(0u);      // b2
  w.U8(t.thr);   // knock-off hit threshold
  for (float p : t.params) w.F32(p);
  for (float p : t.pivot) w.F32(p);
  w.U32(0u);
  w.U16(0u);
  w.U16(0u);
  w.U16(0u);
  w.U16(t.oid);
  w.U32(0u);  // pad to 56 (0x38) bytes
  return w.Take();
}

std::vector<uint8_t> BuildMergedCat(std::span<const uint8_t> base_cat, std::span<const RigidSpec> rigids,
                                    std::span<const Type0Spec> type0s) {
  const be::Reader rd(base_cat);
  const uint32_t old_d4 = rd.U32(4);
  const uint32_t old_d8 = rd.U32(8);
  const uint32_t old_dc = rd.U32(12);
  const uint32_t old_d10 = rd.U32(16);
  const uint32_t old_d14 = rd.U32(20);

  const auto dir = tp::CatDir(base_cat);
  std::optional<uint32_t> t2_off;
  for (const auto& [ty, val] : dir) {
    if (ty == 2u) {
      t2_off = val;
      break;
    }
  }
  Require(t2_off.has_value(), "SpliceCostume: base_cat missing CatDir type-2 bone map");
  Require(*t2_off >= 24u && *t2_off < base_cat.size(), "SpliceCostume: base_cat type-2 map offset out of range");

  // Raw CatDir table spans [old_d4 .. old_d4_end), padded to 16 bytes for following sections.
  uint32_t old_dir_scan = old_d4;
  while (old_dir_scan + 8u <= base_cat.size() && rd.U32(old_dir_scan) != 0u) {
    const uint8_t ty = base_cat[old_dir_scan + 2];
    const uint32_t val = rd.U32(static_cast<int64_t>(old_dir_scan) + 4);
    if (ty == 2u || (ty >= 4u && ty <= 7u)) {
      Require(val >= 24u && val < old_d4, "SpliceCostume: base_cat CatDir offset not before CatDir table");
    }
    old_dir_scan += 8u;
  }
  Require(old_dir_scan + 8u <= base_cat.size() && rd.U32(old_dir_scan) == 0u,
          "SpliceCostume: base_cat CatDir directory unterminated");
  const uint32_t old_d4_end = AlUp(old_dir_scan + 8u, 16u);
  Require(old_d4_end <= base_cat.size(), "SpliceCostume: base_cat CatDir padding exceeds file size");

  // Validate all non-zero post-CatDir section offsets and keep MPV (+0xC) + MULTI_CLOTH (+0x14)
  // on the same side of +8 so MPP pin-row deltas (cloth_at - mpp_at) stay invariant.
  for (uint32_t sec : {old_d8, old_dc, old_d10, old_d14}) {
    if (sec != 0u) {
      Require(sec >= old_d4_end && sec <= base_cat.size(),
              "SpliceCostume: base_cat section offset out of bounds");
    }
  }
  if (old_d8 != 0u) {
    for (uint32_t sec : {old_dc, old_d10, old_d14}) {
      Require(sec != old_d8, "SpliceCostume: base_cat +8 aliases tail section");
    }
    if (old_dc != 0u && old_d14 != 0u) {
      Require((old_dc < old_d8) == (old_d14 < old_d8),
              "SpliceCostume: base_cat +8 splits MPV and MULTI_CLOTH");
    }
  }

  uint32_t old_d8_end = 0u;
  if (old_d8 != 0u) {
    old_d8_end = static_cast<uint32_t>(base_cat.size());
    for (uint32_t sec : {old_dc, old_d10, old_d14}) {
      if (sec > old_d8 && sec < old_d8_end) old_d8_end = sec;
    }
  }
  const uint32_t old_pre_start = old_d4_end;
  const uint32_t old_pre_end = (old_d8 != 0u) ? old_d8 : static_cast<uint32_t>(base_cat.size());
  const uint32_t old_post_start = (old_d8 != 0u) ? old_d8_end : static_cast<uint32_t>(base_cat.size());

  be::Writer cw;
  cw.Bytes(std::array<uint8_t, 4>{'C', 'A', 'T', 0});
  cw.Zeros(20u);  // header words patched at end

  uint32_t new_d4 = old_d4;
  if (rigids.empty()) {
    // No rigid T2 additions: keep [0x18 .. old_d4_end) intact so nothing before +8/tails shifts.
    cw.Bytes(base_cat.subspan(24u, old_d4_end - 24u));
  } else {
    auto [groups, t2_end] = tp::ParseT2(base_cat, *t2_off);
    (void)t2_end;
    if (groups.empty() || groups[0].kind != tp::T2Group::Kind::kMain) {
      groups.insert(groups.begin(), tp::T2Group{tp::T2Group::Kind::kMain, 0, {}});
    }
    for (const RigidSpec& rg : rigids) {
      groups[0].items.emplace_back(rg.channel, rg.oid);
    }
    tp::Bytes new_t2;
    for (const auto& g : groups) {
      const tp::Bytes gb = tp::T2Bytes(g);
      new_t2.insert(new_t2.end(), gb.begin(), gb.end());
    }
    new_t2.push_back(0u);

    // Leave existing CatDir blobs [0x18 .. old_d4) in place so 0x01000500 ("apa") file-absolute
    // string offsets remain valid, and write updated T2 at old_d4 followed by the relocated table.
    cw.Bytes(base_cat.subspan(24u, old_d4 - 24u));
    const uint32_t new_t2_off = static_cast<uint32_t>(cw.size());
    cw.Bytes(new_t2);
    if (cw.size() % 16u != 0u) cw.Zeros(16u - (cw.size() % 16u));
    new_d4 = static_cast<uint32_t>(cw.size());
    for (uint32_t q = old_d4; q < old_dir_scan; q += 8u) {
      const uint32_t tag = rd.U32(q);
      const uint32_t val = rd.U32(static_cast<int64_t>(q) + 4);
      cw.U32(tag);
      cw.U32((base_cat[q + 2] == 2u) ? new_t2_off : val);
    }
    cw.Zeros(8u);  // CatDir terminator
    if (cw.size() % 16u != 0u) cw.Zeros(16u - (cw.size() % 16u));
  }
  if (cw.size() % 16u != 0u) cw.Zeros(16u - (cw.size() % 16u));

  // Pre-+8 span: any sections placed before +8 (e.g. MPV/MULTI_CLOTH in PatchCatWithSheet suits
  // where +8 sits at the end, or all tails when old_d8 == 0).
  const uint32_t new_pre_start = static_cast<uint32_t>(cw.size());
  if (old_pre_end > old_pre_start) {
    cw.Bytes(base_cat.subspan(old_pre_start, old_pre_end - old_pre_start));
  }
  const int64_t delta_pre = static_cast<int64_t>(new_pre_start) - static_cast<int64_t>(old_pre_start);
  if ((old_d8 != 0u || !type0s.empty()) && (cw.size() % 16u != 0u)) {
    cw.Zeros(16u - (cw.size() % 16u));
  }

  uint32_t new_d8 = 0u;
  if (old_d8 == 0u && type0s.empty()) {
    new_d8 = 0u;
  } else if (type0s.empty()) {
    new_d8 = static_cast<uint32_t>(cw.size());
    cw.Bytes(base_cat.subspan(old_d8, old_d8_end - old_d8));
    if (old_post_start < base_cat.size() && (cw.size() % 16u != 0u)) {
      cw.Zeros(16u - (cw.size() % 16u));
    }
  } else {
    new_d8 = static_cast<uint32_t>(cw.size());
    struct OldPhysEnt {
      uint8_t kind = 0;
      uint8_t b1 = 0, b2 = 0, b3 = 0;
      uint32_t rel = 0;
    };
    std::vector<OldPhysEnt> old_ents;
    uint32_t old_body_off = 0;
    std::vector<uint8_t> phys_body;
    uint32_t min_ref = 0u;
    if (old_d8 != 0u) {
      const auto old_phys = base_cat.subspan(old_d8, old_d8_end - old_d8);
      const be::Reader prd(old_phys);
      uint32_t p = 0;
      while (p + 8u <= old_phys.size() && old_phys[p] != 0xFFu) {
        old_ents.push_back(
            {old_phys[p], old_phys[p + 1], old_phys[p + 2], old_phys[p + 3], prd.U32(static_cast<int64_t>(p) + 4)});
        p += 8u;
      }
      Require(p + 8u <= old_phys.size() && old_phys[p] == 0xFFu,
              "SpliceCostume: base_cat +8 directory missing 0xFF terminator");
      old_body_off = p + 8u;
      min_ref = static_cast<uint32_t>(old_phys.size());
      for (const OldPhysEnt& e : old_ents) {
        Require(e.rel >= old_body_off && e.rel < old_phys.size(),
                "SpliceCostume: base_cat +8 entry offset outside body");
        min_ref = std::min(min_ref, e.rel);
        const uint32_t f_start = (e.kind == 1u) ? 0x48u : (e.kind == 2u ? 0x38u : 0u);
        const uint32_t f_end = (e.kind == 1u) ? 0x5Cu : (e.kind == 2u ? 0x60u : 0u);
        if (f_end > 0u) {
          Require(e.rel + f_end <= old_phys.size(), "SpliceCostume: base_cat +8 record truncated");
          for (uint32_t f = f_start; f < f_end; f += 4u) {
            const uint32_t ptr = prd.U32(static_cast<int64_t>(e.rel) + f);
            if (ptr != 0u) min_ref = std::min(min_ref, ptr);
          }
          if (e.kind == 1u && e.rel + 0x70u <= old_phys.size()) {
            const uint32_t p6c = prd.U32(static_cast<int64_t>(e.rel) + 0x6Cu);
            if (p6c >= old_body_off && p6c < old_phys.size()) {
              min_ref = std::min(min_ref, p6c);
            }
          }
        }
      }
    }

    const uint32_t total_ents = static_cast<uint32_t>(old_ents.size() + type0s.size());
    const uint32_t new_dir_end = AlUp((total_ents + 1u) * 8u, 16u);
    uint32_t shift = 0u;
    if (old_d8 != 0u) {
      const auto old_phys = base_cat.subspan(old_d8, old_d8_end - old_d8);
      if (!old_ents.empty() && new_dir_end <= min_ref && new_dir_end <= old_phys.size()) {
        // Grow directory into existing zero slack (e.g. Tina PrepHeadPhysics) with shift == 0
        // so all internal +8-relative offsets (including kind=1 +0x6C) stay byte-identical.
        old_body_off = new_dir_end;
        shift = 0u;
      } else {
        const uint32_t aligned_dir_end = AlUp(old_body_off, 16u);
        if (!old_ents.empty() && min_ref >= aligned_dir_end && aligned_dir_end <= old_phys.size()) {
          old_body_off = aligned_dir_end;
        }
        shift = old_ents.empty() ? 0u : (new_dir_end - old_body_off);
      }
      phys_body.assign(old_phys.begin() + old_body_off, old_phys.end());
    }

    // Relocate internal +8-relative offsets in preserved kind=1 and kind=2 physics records.
    if (shift != 0u) {
      const be::Reader brd(phys_body);
      for (const OldPhysEnt& e : old_ents) {
        const uint32_t local = e.rel - old_body_off;
        const uint32_t f_start = (e.kind == 1u) ? 0x48u : (e.kind == 2u ? 0x38u : 0u);
        const uint32_t f_end = (e.kind == 1u) ? 0x5Cu : (e.kind == 2u ? 0x60u : 0u);
        for (uint32_t f = f_start; f < f_end; f += 4u) {
          const uint32_t ptr = brd.U32(static_cast<int64_t>(local) + f);
          if (ptr != 0u) be::PackIntoU32(phys_body, local + f, ptr + shift);
        }
        if (e.kind == 1u && local + 0x70u <= phys_body.size()) {
          const uint32_t p6c = brd.U32(static_cast<int64_t>(local) + 0x6Cu);
          if (p6c >= old_body_off && p6c < old_body_off + phys_body.size()) {
            be::PackIntoU32(phys_body, local + 0x6Cu, p6c + shift);
          }
        }
      }
    }
    PadZeros(phys_body, 16u);

    std::vector<uint32_t> type0_rels;
    type0_rels.reserve(type0s.size());
    for (const Type0Spec& t : type0s) {
      type0_rels.push_back(new_dir_end + static_cast<uint32_t>(phys_body.size()));
      const auto rec = BuildType0Record(t);
      phys_body.insert(phys_body.end(), rec.begin(), rec.end());
      PadZeros(phys_body, 16u);
    }

    for (const OldPhysEnt& e : old_ents) {
      cw.U8(e.kind);
      cw.U8(e.b1);
      cw.U8(e.b2);
      cw.U8(e.b3);
      cw.U32(e.rel + shift);
    }
    for (uint32_t rel : type0_rels) {
      cw.U8(0u);
      cw.U8(0u);
      cw.U8(0u);
      cw.U8(0u);
      cw.U32(rel);
    }
    cw.U8(0xFFu);
    cw.Zeros(7u);
    while (cw.size() < new_d8 + new_dir_end) cw.U8(0u);
    cw.Bytes(phys_body);
    if (cw.size() % 16u != 0u) cw.Zeros(16u - (cw.size() % 16u));
  }

  // Post-+8 span: sections placed after +8 (empty for PatchCatWithSheet suits where +8 was at EOF).
  const uint32_t new_post_start = static_cast<uint32_t>(cw.size());
  if (old_post_start < base_cat.size()) {
    cw.Bytes(base_cat.subspan(old_post_start));
  }
  const int64_t delta_post = static_cast<int64_t>(new_post_start) - static_cast<int64_t>(old_post_start);

  auto shift_sec = [&](uint32_t sec) -> uint32_t {
    if (sec == 0u) return 0u;
    const int64_t d = (old_d8 == 0u || sec < old_d8) ? delta_pre : delta_post;
    return static_cast<uint32_t>(static_cast<int64_t>(sec) + d);
  };

  std::vector<uint8_t> out_cat = cw.Take();
  be::PackIntoU32(out_cat, 4u, new_d4);
  be::PackIntoU32(out_cat, 8u, new_d8);
  be::PackIntoU32(out_cat, 12u, shift_sec(old_dc));
  be::PackIntoU32(out_cat, 16u, shift_sec(old_d10));
  be::PackIntoU32(out_cat, 20u, shift_sec(old_d14));
  return out_cat;
}

}  // namespace

SpliceOutput SpliceCostume(const SpliceInput& in) {
  const uint8_t girl_slot = GirlSlotForCharacter(in.character);
  ValidateCatHeader(in.base_cat);
  tp::Xpr xpr = tp::Xpr::Parse(in.base_tpr);

  const bool all_null = (in.chunks[0] == nullptr && in.chunks[1] == nullptr && in.chunks[2] == nullptr);
  if (all_null) {
    Require(in.base_tpr.size() <= in.budget_tpr,
            "SpliceCostume: TPR budget exceeded (" + std::to_string(in.base_tpr.size()) + " > " +
                std::to_string(in.budget_tpr) + ")");
    Require(in.base_cat.size() <= in.budget_cat,
            "SpliceCostume: CAT budget exceeded (" + std::to_string(in.base_cat.size()) + " > " +
                std::to_string(in.budget_cat) + ")");
    return {
        std::vector<uint8_t>(in.base_tpr.begin(), in.base_tpr.end()),
        std::vector<uint8_t>(in.base_cat.begin(), in.base_cat.end()),
        0u,
    };
  }

  // Locate MdlGeo, MdlInfo, Hie, and optional USER[0] count header in base_tpr.
  const auto user_idxs = xpr.OfType(tp::MakeFourcc("USER"));
  std::optional<size_t> u0_idx, geo_idx, info_idx, hie_idx;
  for (size_t idx : user_idxs) {
    const auto& blob = xpr.res[idx].blob;
    if (blob.size() >= 8u && std::memcmp(blob.data(), "MdlGeo\0\0", 8) == 0) {
      geo_idx = idx;
    } else if (blob.size() >= 8u && std::memcmp(blob.data(), "MdlInfo\0", 8) == 0) {
      info_idx = idx;
    } else if (blob.size() >= 8u && std::memcmp(blob.data(), "Hie\0\0\0\0\0", 8) == 0) {
      hie_idx = idx;
    } else if (!u0_idx && blob.size() == 48u && be::Reader(blob).U32(0) == 7u) {
      u0_idx = idx;
    }
  }
  Require(geo_idx && info_idx && hie_idx, "SpliceCostume: base_tpr missing MdlGeo, MdlInfo, or Hie");

  std::vector<tp::ObjGeo> all_geos = tp::ParseMdlGeo(xpr.res[*geo_idx].blob);
  std::vector<tp::ObjInfo> all_infos = tp::ParseMdlInfo(xpr.res[*info_idx].blob);
  std::vector<tp::Node> all_hie = tp::ParseHie(xpr.res[*hie_idx].blob);
  Require(all_geos.size() == all_infos.size(), "SpliceCostume: base_tpr MdlGeo/MdlInfo object count mismatch");

  const tp::Fourcc kTexTag = tp::MakeFourcc("TX2D");
  const tp::Fourcc kVbTag = tp::MakeFourcc("VBUF");
  const tp::Fourcc kIbTag = tp::MakeFourcc("IBUF");
  const tp::Fourcc kUserTag = tp::MakeFourcc("USER");

  std::vector<tp::Res> all_tx, all_vb, all_ib;
  for (size_t i : xpr.OfType(kTexTag)) all_tx.push_back(xpr.res[i]);
  for (size_t i : xpr.OfType(kVbTag)) all_vb.push_back(xpr.res[i]);
  for (size_t i : xpr.OfType(kIbTag)) all_ib.push_back(xpr.res[i]);

  std::vector<Type0Spec> type0_specs;
  std::vector<RigidSpec> rigid_specs;
  const std::vector<double> kIdentMat = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

  // Map existing CAT T2 bone channels -> Hie node index so rigid (ko=0) accessories never
  // create duplicate T2 channel entries (matching retail DOA4, where secondary objects on
  // 0x9001/0x9003/0x9009 are identity-matrix Hie children of the T2-bound bone node).
  std::unordered_map<uint16_t, int32_t> chan_to_hie_idx;
  {
    std::unordered_map<uint32_t, int32_t> oid_to_hie_idx;
    for (size_t hi = 0; hi < all_hie.size(); ++hi) {
      if (all_hie[hi].id >= 0) oid_to_hie_idx[static_cast<uint32_t>(all_hie[hi].id)] = static_cast<int32_t>(hi);
    }
    for (const auto& [ty, val] : tp::CatDir(in.base_cat)) {
      if (ty == 2u) {
        Require(val >= 24u && val < in.base_cat.size(), "SpliceCostume: base_cat type-2 map offset out of range");
        const auto [groups, t2_end] = tp::ParseT2(in.base_cat, val);
        (void)t2_end;
        if (!groups.empty() && groups[0].kind == tp::T2Group::Kind::kMain) {
          for (const auto& [ch, oid] : groups[0].items) {
            const auto hit = oid_to_hie_idx.find(static_cast<uint32_t>(oid));
            if (hit != oid_to_hie_idx.end()) {
              chan_to_hie_idx.emplace(static_cast<uint16_t>(ch), hit->second);
            }
          }
        }
        break;
      }
    }
  }

  for (size_t ci = 0; ci < 3u; ++ci) {
    const AccChunkData* chunk = in.chunks[ci];
    if (!chunk) continue;
    ValidateChunkBasics(*chunk);
    const std::vector<Attachment> atts = CollectAttachments(*chunk, girl_slot, ci);

    const uint32_t base_tex_cnt = static_cast<uint32_t>(all_tx.size());
    const uint32_t base_ib_cnt = static_cast<uint32_t>(all_ib.size());

    // Append and relocate textures.
    if (!chunk->tex_data.empty()) PadZeros(xpr.data, 0x1000u);
    const uint32_t tex_base = static_cast<uint32_t>(xpr.data.size());
    xpr.data.insert(xpr.data.end(), chunk->tex_data.begin(), chunk->tex_data.end());
    for (const tp::Res& tx : chunk->textures) {
      all_tx.push_back({kTexTag, RemapTexDesc(tx.blob, tex_base, chunk->tex_data.size())});
    }

    // Prepare mutable geo_data and VBUF list for vertex transforms (supports shared VBUF splitting).
    std::vector<uint8_t> work_geo = chunk->geo_data;
    std::vector<tp::Res> chunk_vbs = chunk->vbufs;
    std::unordered_map<uint64_t, uint64_t> vtx_owner;

    std::vector<tp::ObjGeo> new_chunk_geos;
    std::vector<tp::ObjInfo> new_chunk_infos;
    for (size_t ai = 0; ai < atts.size(); ++ai) {
      const Attachment& att = atts[ai];
      const uint32_t new_oid = static_cast<uint32_t>(all_geos.size() + new_chunk_geos.size());
      Require(new_oid < 0x800u, "SpliceCostume: object ID exceeds DOA4 11-bit object limit");

      tp::ObjGeo og;
      std::array<float, 3> pivot{}, bounds_center{}, half{};
      float radius = 0.0f;
      const uint64_t owner_tag = (uint64_t(ci) << 32) | uint64_t(ai);
      TransformObjectVertices(chunk->geos[att.obj_index], *chunk, att, in.fits[ci], chunk->knockoff_eligible,
                              work_geo, chunk_vbs, vtx_owner, owner_tag, og, pivot, bounds_center, half, radius);

      Require(og.pre.size() >= 8u, "SpliceCostume: ObjGeo pre header too short");
      be::PackIntoU32(og.pre, 4u, new_oid);
      for (tp::Bytes& m : og.meshes) {
        m = tp::MeshPatch(m, std::nullopt, std::nullopt, std::nullopt, std::nullopt, [&](uint32_t t) -> uint64_t {
          Require(t < chunk->textures.size(), "SpliceCostume: Mesh texture stage index out of range");
          return uint64_t(t) + base_tex_cnt;
        });
      }
      // IBUF indices shift right away; VBUF indices shift below after cloning resolves chunk_vbs count.
      for (tp::Decl& dc : og.decls) {
        if (dc.head[3] > 0 || dc.head[5] > 0) dc.head[2] += base_ib_cnt;
      }

      tp::ObjInfo oi = chunk->infos[att.obj_index];
      Require(oi.words.size() >= 4u, "SpliceCostume: ObjInfo header too short");
      oi.words[1] = new_oid;
      oi.palette.clear();
      PatchObjInfoBounds(oi, bounds_center, radius, half);

      const int32_t new_hie_idx = static_cast<int32_t>(all_hie.size());

      if (chunk->knockoff_eligible) {
        all_hie.push_back(tp::Node::FromFloats(kIdentMat, static_cast<int32_t>(new_oid), -1, {}));
        Require(type0_specs.size() < 255u, "SpliceCostume: too many knock-off type-0 blocks");
        const float p4 = std::max(0.07f, std::max(half[0], half[2]));
        const float p5 = std::max(0.025f, half[1]);
        const uint8_t thr = (chunk->category == Category::kEyes) ? 30u : 40u;
        type0_specs.push_back({static_cast<uint8_t>(att.bone_id & 0xFFu), thr,
                               {1.0f, 0.3f, 0.0023f, 0.35f, p4, p5}, pivot, static_cast<uint16_t>(new_oid)});
      } else {
        const uint16_t chan =
            (att.bone_id >= 0x9000u) ? static_cast<uint16_t>(att.bone_id)
                                     : static_cast<uint16_t>(0x9000u | (att.bone_id & 0xFFu));
        const auto parent_it = chan_to_hie_idx.find(chan);
        if (parent_it != chan_to_hie_idx.end()) {
          const int32_t parent_hi = parent_it->second;
          all_hie.push_back(tp::Node::FromFloats(kIdentMat, static_cast<int32_t>(new_oid), parent_hi, {}));
          all_hie[static_cast<size_t>(parent_hi)].children.push_back(new_hie_idx);
        } else {
          Require(new_oid <= 255u, "SpliceCostume: rigid object ID exceeds DOA4 CAT type-2 uint8 limit");
          all_hie.push_back(tp::Node::FromFloats(kIdentMat, static_cast<int32_t>(new_oid), -1, {}));
          rigid_specs.push_back({chan, static_cast<uint8_t>(new_oid)});
          chan_to_hie_idx.emplace(chan, new_hie_idx);
        }
      }

      new_chunk_geos.push_back(std::move(og));
      new_chunk_infos.push_back(std::move(oi));
    }

    const uint32_t base_vb_cnt = static_cast<uint32_t>(all_vb.size());
    for (tp::ObjGeo& og : new_chunk_geos) {
      for (tp::Decl& dc : og.decls) {
        if (dc.head[5] > 0 && !dc.tails.empty() && dc.tails[0].size() >= 4u) {
          be::PackIntoU32(dc.tails[0], 0u, dc.Vb() + base_vb_cnt);
        }
      }
      all_geos.push_back(std::move(og));
    }
    for (tp::ObjInfo& oi : new_chunk_infos) all_infos.push_back(std::move(oi));

    if (!work_geo.empty()) PadZeros(xpr.data, 0x1000u);
    const uint32_t geo_base = static_cast<uint32_t>(xpr.data.size());
    xpr.data.insert(xpr.data.end(), work_geo.begin(), work_geo.end());

    for (tp::Res vb : chunk_vbs) {
      const auto [rb, rsz] = tp::BufSpan(vb.blob);
      Require(uint64_t(rb) + rsz <= work_geo.size(), "SpliceCostume: VBUF offset exceeds work_geo bounds");
      Require(uint64_t(geo_base) + rb <= 0xFFFFFFFFu, "SpliceCostume: relocated VBUF base overflows uint32");
      PatchBufSpanBase(vb.blob, rb + geo_base);
      all_vb.push_back(std::move(vb));
    }
    for (tp::Res ib : chunk->ibufs) {
      const auto [rb, rsz] = tp::BufSpan(ib.blob);
      Require(uint64_t(rb) + rsz <= chunk->geo_data.size(), "SpliceCostume: IBUF offset exceeds geo_data bounds");
      Require(uint64_t(geo_base) + rb <= 0xFFFFFFFFu, "SpliceCostume: relocated IBUF base overflows uint32");
      PatchBufSpanBase(ib.blob, rb + geo_base);
      all_ib.push_back(std::move(ib));
    }
  }

  xpr.res[*geo_idx].blob = tp::BuildMdlGeo(all_geos);
  xpr.res[*info_idx].blob = tp::BuildMdlInfo(all_infos);
  xpr.res[*hie_idx].blob = tp::BuildHie(all_hie);

  std::vector<tp::Res> next_res;
  next_res.reserve(user_idxs.size() + all_tx.size() + all_vb.size() + all_ib.size());
  for (size_t ui : user_idxs) next_res.push_back(std::move(xpr.res[ui]));
  const uint32_t n_user = static_cast<uint32_t>(user_idxs.size());
  if (u0_idx) {
    // Reorder USER[0] counts (w2=ntx, w4=nvb, w5=nuser+ntx, w6=nib, w7=nuser+ntx+nvb).
    for (size_t i = 0; i < user_idxs.size(); ++i) {
      if (user_idxs[i] == *u0_idx) {
        tp::Bytes& u0 = next_res[i].blob;
        be::PackIntoU32(u0, 8u, static_cast<uint32_t>(all_tx.size()));
        be::PackIntoU32(u0, 16u, static_cast<uint32_t>(all_vb.size()));
        be::PackIntoU32(u0, 20u, n_user + static_cast<uint32_t>(all_tx.size()));
        be::PackIntoU32(u0, 24u, static_cast<uint32_t>(all_ib.size()));
        be::PackIntoU32(u0, 28u, n_user + static_cast<uint32_t>(all_tx.size() + all_vb.size()));
        break;
      }
    }
  }
  for (tp::Res& r : all_tx) {
    r.type = kTexTag;
    next_res.push_back(std::move(r));
  }
  for (tp::Res& r : all_vb) {
    r.type = kVbTag;
    next_res.push_back(std::move(r));
  }
  for (tp::Res& r : all_ib) {
    r.type = kIbTag;
    next_res.push_back(std::move(r));
  }
  (void)kUserTag;
  xpr.res = std::move(next_res);
  xpr.hs.reset();
  xpr.orig_offs.clear();

  SpliceOutput out;
  out.tpr = xpr.Build(1);
  Require(out.tpr.size() <= in.budget_tpr,
          "SpliceCostume: TPR budget exceeded (" + std::to_string(out.tpr.size()) + " > " +
              std::to_string(in.budget_tpr) + ")");

  out.cat = BuildMergedCat(in.base_cat, rigid_specs, type0_specs);
  Require(out.cat.size() <= in.budget_cat,
          "SpliceCostume: CAT budget exceeded (" + std::to_string(out.cat.size()) + " > " +
              std::to_string(in.budget_cat) + ")");
  out.knockoff_blocks_emitted = static_cast<uint8_t>(type0_specs.size());
  return out;
}

}  // namespace doa4::acc
