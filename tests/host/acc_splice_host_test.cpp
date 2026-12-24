// Host unit test for DOAX2 accessory TPR/CAT splicer & native DOA4 type-0
// knock-off descriptor emitter (doa4_acc_splice).

#include "doa4_acc_recipe.h"
#include "doa4_acc_splice.h"
#include "doa4_accconv.h"
#include "doa4_gamefiles.h"
#include "doa4_suitconv_be.h"
#include "doa4_suitconv_inputs.h"
#include "doa4_suitconv_num.h"
#include "doa4_suitconv_recipe.h"
#include "doa4_suitconv_tpr.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace acc = doa4::acc;
namespace gf = doa4::gamefiles;
namespace sc = doa4::suitconv;
namespace tp = doa4::suitconv::tpr;
namespace be = doa4::suitconv::be;
namespace fs = std::filesystem;

int g_checks = 0;
int g_failures = 0;
int g_skipped = 0;
int g_printed = 0;
constexpr int kPrintCap = 40;

void Check(bool cond, const char* file, int line, const char* msg) {
  ++g_checks;
  if (!cond) {
    ++g_failures;
    if (g_printed++ < kPrintCap) {
      std::fprintf(stderr, "FAIL %s:%d: %s\n", file, line, msg);
    }
  }
}

#define CK(cond) Check(static_cast<bool>(cond), __FILE__, __LINE__, #cond)

bool ThrowsConvertError(const std::function<void()>& fn, std::string* what_out = nullptr) {
  try {
    fn();
  } catch (const sc::ConvertError& e) {
    if (what_out) *what_out = e.what();
    return true;
  } catch (...) {
    return false;
  }
  return false;
}

std::vector<uint8_t> ReadFileBytes(const fs::path& p) {
  std::ifstream f(p, std::ios::binary | std::ios::ate);
  if (!f) return {};
  const auto sz = f.tellg();
  if (sz < 0) return {};
  std::vector<uint8_t> out(static_cast<size_t>(sz));
  f.seekg(0);
  if (sz > 0 && !f.read(reinterpret_cast<char*>(out.data()), sz)) return {};
  return out;
}

std::vector<uint8_t> MakeDoa4TexDesc(uint32_t w, uint32_t h, uint32_t fmt, uint32_t base, uint32_t mip) {
  be::Writer wr;
  wr.Zeros(16);
  wr.U32(0x80000002u | (((((w + 127u) & ~127u) / 32u) & 0x1FFu) << 22));
  wr.U32((base & 0xFFFFF000u) | (1u << 6) | (fmt & 0x3Fu));
  wr.U32(((h - 1u) << 13) | (w - 1u));
  wr.U32(0x00000D10u);
  wr.U32(mip ? (1u << 6) : 0u);
  wr.U32((mip & 0xFFFFF000u) | 0x200u);
  return wr.Take();
}

std::vector<uint8_t> MakeBufDesc(bool is_vb, uint32_t off, uint32_t sz) {
  be::Writer w;
  w.U32(is_vb ? 0x00000001u : 0x20000002u);
  w.U32(0x00000001u);
  w.U32(0);
  w.U32(0);
  w.U32(0);
  return [&] {
    be::Writer b;
    b.U32(is_vb ? 0x00000001u : 0x20000002u);
    b.U32(0x00000001u);
    b.U32(0);
    b.U32(off | (is_vb ? 3u : 0u));
    b.U32(sz | (is_vb ? 2u : 0u));
    return b.Take();
  }();
}

tp::Decl MakeDecl(uint32_t vb_idx, uint32_t ib_idx, uint32_t nverts, uint32_t icount) {
  tp::Decl d;
  d.head = {0, 1, ib_idx, icount, 3, nverts, 1, 0, 0, 0, 0, 0};
  d.elems = {{0, 0, 0x2A23B9u, 0, 0, 0, 0},
             {0, 12, 0x2A2190u, 0, 3, 0, 0},
             {0xFF, 0, 0xFFFFFFFFu, 0, 0, 0, 0}};
  be::Writer tw;
  tw.U32(vb_idx);
  tw.U32(16u);
  tw.U32(0);
  tw.U32(0);
  d.tails = {tw.Take()};
  return d;
}

tp::Bytes MakeMesh(uint32_t t0, uint32_t t1) {
  be::Writer mw;
  mw.U32(0);
  mw.U32(0);
  mw.U32(0);
  mw.U32(0);
  mw.U32(0);
  mw.U32(3);
  mw.U32(2);
  mw.U32(0);
  const uint32_t txs[2] = {t0, t1};
  for (uint32_t s = 0; s < 2; ++s) {
    mw.U32(s);
    mw.U32(1u);
    mw.U32(txs[s]);
    mw.Zeros(0x34);
  }
  return mw.Take();
}

tp::ObjGeo MakeObjGeo(uint32_t oid, uint32_t vb_idx, uint32_t ib_idx, uint32_t nverts, uint32_t icount,
                      uint32_t t0, uint32_t t1) {
  tp::ObjGeo og;
  be::Writer pw;
  pw.U32(0x00020000u);
  pw.U32(oid);
  pw.U32(0);
  pw.U32(0);
  og.pre = pw.Take();
  og.decls = {MakeDecl(vb_idx, ib_idx, nverts, icount)};
  og.meshes = {MakeMesh(t0, t1)};
  return og;
}

tp::ObjInfo MakeObjInfo(uint32_t oid) {
  tp::ObjInfo oi;
  oi.words = {0x00010001u, oid, 0, 0, 1, 0, 0, 2, 0, 0, 0, 0};
  oi.bounds.assign(48, 0);
  be::Writer rw;
  rw.U32(0);
  rw.U32(1);
  rw.U32(2);
  rw.Zeros(20);
  rw.Zeros(48);
  oi.infos = {rw.Take()};
  return oi;
}

struct SynthBase {
  std::vector<uint8_t> tpr;
  std::vector<uint8_t> cat;
};

enum class BasePhysKind { kNone, kKind2Sheet, kKind1Chain, kKind2SheetAfterTail };

SynthBase BuildSyntheticBaseSuit(bool include_head_bone_9001, BasePhysKind phys_kind, bool include_mpv_mc) {
  // 2 base objects (oid 0, oid 1), 1 TX2D, 1 VBUF, 1 IBUF.
  std::vector<uint8_t> data;
  data.resize(0x3000u, 0x11u);

  be::Writer u0;
  for (uint32_t v : {7u, 4u, 1u, 4u, 1u, 5u, 1u, 6u, 1u, 2u, 3u, 16u}) u0.U32(v);

  std::vector<tp::ObjGeo> geos{
      MakeObjGeo(0, 0, 0, 3, 3, 0, 0xFFFFFFFFu),
      MakeObjGeo(1, 0, 0, 3, 3, 0, 0xFFFFFFFFu),
  };
  std::vector<tp::ObjInfo> infos{MakeObjInfo(0), MakeObjInfo(1)};
  std::vector<double> ident{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  std::vector<tp::Node> nodes{
      tp::Node::FromFloats(ident, 0, -1, {1}),
      tp::Node::FromFloats(ident, 1, 0, {}),
  };

  tp::Xpr x;
  x.res.push_back({tp::MakeFourcc("USER"), u0.Take()});
  x.res.push_back({tp::MakeFourcc("USER"), tp::BuildMdlGeo(geos)});
  x.res.push_back({tp::MakeFourcc("USER"), tp::BuildMdlInfo(infos)});
  x.res.push_back({tp::MakeFourcc("USER"), tp::BuildHie(nodes)});
  x.res.push_back({tp::MakeFourcc("TX2D"), MakeDoa4TexDesc(64, 64, 20, 0x0000u, 0)});
  x.res.push_back({tp::MakeFourcc("VBUF"), MakeBufDesc(true, 0x1000u, 48u)});
  x.res.push_back({tp::MakeFourcc("IBUF"), MakeBufDesc(false, 0x2000u, 6u)});
  x.data = std::move(data);

  // Build base DOA4 .cat with T2, T4, T6, and T5 ("apa" with absolute string pointer!)
  tp::T2Group g0;
  g0.kind = tp::T2Group::Kind::kMain;
  g0.items.push_back({0x9000u, 0});
  if (include_head_bone_9001) g0.items.push_back({0x9001u, 1});
  g0.items.push_back({0x9002u, 1});
  tp::Bytes t2 = tp::T2Bytes(g0);
  t2.push_back(0u);

  be::Writer cw;
  cw.Bytes(std::array<uint8_t, 4>{'C', 'A', 'T', 0});
  cw.Zeros(20);  // patched d4, d8, dc, d10, d14

  const uint32_t t2_off = static_cast<uint32_t>(cw.size());
  cw.Bytes(t2);
  while (cw.size() % 16 != 0) cw.U8(0);

  const uint32_t t4_off = static_cast<uint32_t>(cw.size());
  cw.U32(0x00030003u);
  cw.Zeros(60);

  const uint32_t t6_off = static_cast<uint32_t>(cw.size());
  cw.U32(0);
  cw.U32(10);
  cw.U32(0x3CD4FDF4u);
  cw.Zeros(12);

  // T5 ("apa"): string precedes the apa header, referenced by absolute file offset!
  const uint32_t str_off = static_cast<uint32_t>(cw.size());
  cw.Bytes(std::array<uint8_t, 8>{'s', 'p', 'l', 'i', 'c', 'e', 0, 0});
  const uint32_t t5_off = static_cast<uint32_t>(cw.size());
  cw.U32(0x00617061u);  // "\0apa"
  cw.U32(1u);
  cw.U32(str_off);
  while (cw.size() % 16 != 0) cw.U8(0);

  const uint32_t d4_off = static_cast<uint32_t>(cw.size());
  cw.U8(1); cw.U8(0); cw.U8(2); cw.U8(0); cw.U32(t2_off);
  cw.U8(1); cw.U8(0); cw.U8(4); cw.U8(0); cw.U32(t4_off);
  cw.U8(1); cw.U8(0); cw.U8(6); cw.U8(0); cw.U32(t6_off);
  cw.U8(1); cw.U8(0); cw.U8(5); cw.U8(0); cw.U32(t5_off);
  cw.Zeros(8);
  while (cw.size() % 16 != 0) cw.U8(0);

  uint32_t d8_off = 0;
  auto write_kind2_sheet = [&]() {
    d8_off = static_cast<uint32_t>(cw.size());
    cw.U8(2); cw.U8(0); cw.U8(0); cw.U8(0); cw.U32(0x10u);
    cw.U8(0xFF); cw.Zeros(7);
    // Minimal kind-2 record at +0x10 with pointers at +0x38, +0x3C, +0x48
    cw.Zeros(0x38);
    cw.U32(0x80u);   // ptr[0]
    cw.U32(0x90u);   // ptr[1]
    cw.U32(0);
    cw.U32(0);
    cw.U32(0xA0u);   // ptr[4]
    cw.Zeros(0x24);  // pads to +0x80 (d8_off + 0x10 dir + 0x4C rec + 0x24 = 0x80)
    cw.U32(0xCAFEBABEu);
    cw.Zeros(12);
    cw.U32(0xDEAD1111u);
    cw.Zeros(12);
    cw.U32(0xBEEF2222u);
    cw.Zeros(12);
  };
  if (phys_kind == BasePhysKind::kKind2Sheet) {
    write_kind2_sheet();
  } else if (phys_kind == BasePhysKind::kKind1Chain) {
    d8_off = static_cast<uint32_t>(cw.size());
    cw.U8(1); cw.U8(0); cw.U8(0); cw.U8(0); cw.U32(0x10u);
    cw.U8(0xFF); cw.Zeros(7);
    // Minimal kind-1 record at +0x10 with 5 pointers at +0x48..+0x58
    cw.Zeros(0x48);
    cw.U32(0x80u);
    cw.U32(0x90u);
    cw.U32(0xA0u);
    cw.U32(0xB0u);
    cw.U32(0xC0u);
    cw.Zeros(0x14);  // pads to +0x80 (d8_off + 0x10 dir + 0x5C rec + 0x14 = 0x80)
    for (uint32_t marker : {0x11110001u, 0x22220002u, 0x33330003u, 0x44440004u, 0x55550005u}) {
      cw.U32(marker);
      cw.Zeros(12);
    }
  }

  uint32_t dc_off = 0;
  uint32_t d14_off = 0;
  if (include_mpv_mc) {
    while (cw.size() % 16 != 0) cw.U8(0);
    dc_off = static_cast<uint32_t>(cw.size());
    cw.Bytes(std::array<uint8_t, 4>{'M', 'P', 'V', 0});
    cw.Zeros(12);
    d14_off = static_cast<uint32_t>(cw.size());
    cw.Bytes(std::array<uint8_t, 12>{'M', 'U', 'L', 'T', 'I', '_', 'C', 'L', 'O', 'T', 'H', 0});
    cw.Zeros(20);
  }
  if (phys_kind == BasePhysKind::kKind2SheetAfterTail) {
    while (cw.size() % 16 != 0) cw.U8(0);
    write_kind2_sheet();
  }

  auto cat = cw.Take();
  be::PackIntoU32(cat, 4, d4_off);
  be::PackIntoU32(cat, 8, d8_off);
  be::PackIntoU32(cat, 12, dc_off);
  be::PackIntoU32(cat, 20, d14_off);
  return {x.Build(1), std::move(cat)};
}

acc::AccChunkData MakeSyntheticAccChunk(acc::Category cat, bool knockoff,
                                        const std::vector<std::array<float, 3>>& box_verts_obj0,
                                        bool two_objs_for_anklet, bool use_girl_attaches = true) {
  acc::AccChunkData d;
  d.category = cat;
  d.knockoff_eligible = knockoff;

  // 1 texture (0x1000 bytes in tex_data)
  d.tex_data.assign(0x1000u, 0x77u);
  d.textures.push_back({tp::MakeFourcc("TX2D"), MakeDoa4TexDesc(64, 64, 18, 0u, 0)});

  auto append_verts_buf = [&](const std::vector<std::array<float, 3>>& pts) {
    const uint32_t vb_off = static_cast<uint32_t>(d.geo_data.size());
    be::Writer vw;
    for (const auto& p : pts) {
      vw.F32(p[0]);
      vw.F32(p[1]);
      vw.F32(p[2]);
      vw.U32(0u);  // packed normal
    }
    const auto bytes = vw.Take();
    d.geo_data.insert(d.geo_data.end(), bytes.begin(), bytes.end());
    while (d.geo_data.size() % 0x1000u != 0) d.geo_data.push_back(0);
    d.vbufs.push_back({tp::MakeFourcc("VBUF"), MakeBufDesc(true, vb_off, static_cast<uint32_t>(bytes.size()))});

    const uint32_t ib_off = static_cast<uint32_t>(d.geo_data.size());
    be::Writer iw;
    for (uint32_t i = 0; i < pts.size(); ++i) iw.U16(static_cast<uint16_t>(i));
    const auto ib = iw.Take();
    d.geo_data.insert(d.geo_data.end(), ib.begin(), ib.end());
    while (d.geo_data.size() % 0x1000u != 0) d.geo_data.push_back(0);
    d.ibufs.push_back({tp::MakeFourcc("IBUF"), MakeBufDesc(false, ib_off, static_cast<uint32_t>(ib.size()))});
  };

  append_verts_buf(box_verts_obj0);
  d.geos.push_back(MakeObjGeo(0, 0, 0, static_cast<uint32_t>(box_verts_obj0.size()),
                              static_cast<uint32_t>(box_verts_obj0.size()), 0u, 0xFFFFFFFFu));
  d.infos.push_back(MakeObjInfo(0));

  std::vector<double> ident{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  d.hie_nodes.push_back(tp::Node::FromFloats(ident, 0, -1, {}));

  const uint32_t bone0 = (cat == acc::Category::kFeet) ? 3u : 1u;
  d.attach_bones.push_back(bone0);

  if (two_objs_for_anklet) {
    std::vector<std::array<float, 3>> pts1;
    for (const auto& p : box_verts_obj0) pts1.push_back({-p[0], p[1], p[2]});
    append_verts_buf(pts1);
    d.geos.push_back(MakeObjGeo(1, 1, 1, static_cast<uint32_t>(pts1.size()),
                                static_cast<uint32_t>(pts1.size()), 0u, 0xFFFFFFFFu));
    d.infos.push_back(MakeObjInfo(1));
    d.hie_nodes.push_back(tp::Node::FromFloats(ident, 1, -1, {}));
    d.attach_bones.push_back(9u);
  }

  if (use_girl_attaches) {
    for (uint8_t gs = 0; gs < 9; ++gs) {
      // Give Kokoro (gs == 8) and Tina (gs == 0) distinct non-identity translations to verify slot selection!
      std::array<float, 16> m0{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
      if (cat == acc::Category::kHead) {
        m0[13] = (gs == 8) ? 0.16f : 0.14f;
        m0[14] = (gs == 8) ? 0.02f : 0.03f;
      } else if (cat == acc::Category::kEyes) {
        m0[13] = (gs == 8) ? 0.05f : 0.04f;
        m0[14] = 0.08f;
      } else {
        m0[12] = -0.078f;
        m0[13] = 0.82f;
      }
      d.girl_attaches.push_back({gs, 0u, bone0, m0});
      if (two_objs_for_anklet) {
        std::array<float, 16> m1{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.078f, 0.82f, 0, 1};
        d.girl_attaches.push_back({gs, 1u, 9u, m1});
      }
    }
  }
  return d;
}

struct Type0Entry {
  uint8_t mode = 0;
  uint8_t bone = 0;
  uint8_t b2 = 0;
  uint8_t thr = 0;
  std::array<float, 6> params{};
  std::array<float, 3> pivot{};
  std::array<uint16_t, 3> rot{};
  uint16_t oid = 0;
};

struct ParsedPhys {
  uint32_t d8 = 0;
  std::vector<std::pair<uint8_t, uint32_t>> raw_entries;
  std::vector<Type0Entry> type0;
};

ParsedPhys ParseCatPhys(std::span<const uint8_t> cat) {
  ParsedPhys out;
  const be::Reader rd(cat);
  out.d8 = rd.U32(8);
  if (out.d8 == 0) return out;
  uint32_t p = out.d8;
  while (p + 8u <= cat.size()) {
    const uint8_t k = cat[p];
    const uint32_t rel = rd.U32(static_cast<int64_t>(p) + 4);
    if (k == 0xFFu) break;
    out.raw_entries.emplace_back(k, rel);
    if (k == 0u) {
      const uint32_t off = out.d8 + rel;
      CK(off + 0x38u <= cat.size());
      Type0Entry t;
      t.mode = cat[off];
      t.bone = cat[off + 1];
      t.b2 = cat[off + 2];
      t.thr = cat[off + 3];
      for (size_t i = 0; i < 6; ++i) t.params[i] = rd.F32(static_cast<int64_t>(off + 4u + 4u * i));
      for (size_t i = 0; i < 3; ++i) t.pivot[i] = rd.F32(static_cast<int64_t>(off + 0x1Cu + 4u * i));
      for (size_t i = 0; i < 3; ++i) t.rot[i] = rd.U16(static_cast<int64_t>(off + 0x2Cu + 2u * i));
      t.oid = rd.U16(static_cast<int64_t>(off + 0x32u));
      out.type0.push_back(t);
    }
    p += 8u;
  }
  return out;
}

bool Near(float a, float b, float tol = 1e-4f) { return std::fabs(a - b) <= tol; }

std::vector<std::array<float, 3>> ReadObjVerts(const tp::Xpr& xpr, const tp::ObjGeo& og) {
  std::vector<std::array<float, 3>> pts;
  const auto vb_idxs = xpr.OfType(tp::MakeFourcc("VBUF"));
  const be::Reader drd(xpr.data);
  for (const tp::Decl& dc : og.decls) {
    if (dc.head[5] == 0) continue;
    const tp::DeclElem* pe = nullptr;
    for (size_t i = 0; i + 1 < dc.elems.size(); ++i) {
      if (dc.elems[i].a == 0 && dc.elems[i].e == 0 && dc.elems[i].f == 0) {
        pe = &dc.elems[i];
        break;
      }
    }
    if (!pe) continue;
    const auto [vb_base, vb_sz] = tp::BufSpan(xpr.res[vb_idxs[dc.Vb()]].blob);
    (void)vb_sz;
    for (uint32_t j = 0; j < dc.head[5]; ++j) {
      const int64_t at = int64_t(vb_base) + int64_t(j) * dc.Stride() + pe->b;
      pts.push_back({static_cast<float>(drd.F32(at)), static_cast<float>(drd.F32(at + 4)),
                     static_cast<float>(drd.F32(at + 8))});
    }
  }
  return pts;
}

void VerifyMergedCatCommon(std::span<const uint8_t> cat, uint32_t expected_dc_magic, bool check_apa,
                           bool expect_multi_cloth) {
  const auto dir = tp::CatDir(cat);
  CK(!dir.empty());
  uint32_t t2_off = 0, t5_off = 0;
  for (const auto& [ty, off] : dir) {
    if (ty == 2u) t2_off = off;
    if (ty == 5u) t5_off = off;
  }
  CK(t2_off > 0);
  if (check_apa && t5_off > 0) {
    const be::Reader crd(cat);
    CK(crd.U32(t5_off) == 0x00617061u);
    const uint32_t s_off = crd.U32(static_cast<int64_t>(t5_off) + 8);
    CK(s_off + 6 <= cat.size() && std::memcmp(cat.data() + s_off, "splice", 6) == 0);
  }
  const be::Reader crd(cat);
  const uint32_t dc = crd.U32(12);
  const uint32_t d10 = crd.U32(16);
  const uint32_t d14 = crd.U32(20);
  if (expected_dc_magic) {
    CK(dc > 0 && dc + 4 <= cat.size() && crd.U32(dc) == expected_dc_magic);
  }
  if (expect_multi_cloth) {
    CK(d14 > dc && d14 + 12 <= cat.size() && std::memcmp(cat.data() + d14, "MULTI_CLOTH", 12) == 0);
  } else if (expected_dc_magic) {
    CK(d14 == 0);
  }

  // Verify +8 physics directory and all internal offsets remain strictly in bounds.
  const uint32_t d8 = crd.U32(8);
  if (d8 != 0) {
    uint32_t tail_end = static_cast<uint32_t>(cat.size());
    for (uint32_t h : {dc, d10, d14}) {
      if (h > d8 && h < tail_end) tail_end = h;
    }
    CK(d8 < tail_end);
    uint32_t p = d8;
    std::vector<std::pair<uint8_t, uint32_t>> ents;
    while (p + 8u <= tail_end && cat[p] != 0xFFu) {
      ents.emplace_back(cat[p], crd.U32(static_cast<int64_t>(p) + 4));
      p += 8u;
    }
    CK(p + 8u <= tail_end && cat[p] == 0xFFu);
    const uint32_t body_min = (p + 8u) - d8;
    const uint32_t body_max = tail_end - d8;
    for (const auto& [k, rel] : ents) {
      CK(rel >= body_min && rel < body_max);
      const uint32_t abs_rec = d8 + rel;
      if (k == 0u) {
        CK(abs_rec + 0x40u <= tail_end);
      } else if (k == 1u) {
        CK(abs_rec + 0x5Cu <= tail_end);
        for (uint32_t f = 0x48u; f < 0x5Cu; f += 4u) {
          const uint32_t ptr = crd.U32(static_cast<int64_t>(abs_rec) + f);
          CK(ptr == 0u || (ptr >= body_min && ptr < body_max));
        }
      } else if (k == 2u) {
        CK(abs_rec + 0x60u <= tail_end);
        for (uint32_t f = 0x38u; f < 0x60u; f += 4u) {
          const uint32_t ptr = crd.U32(static_cast<int64_t>(abs_rec) + f);
          CK(ptr == 0u || (ptr >= body_min && ptr < body_max));
        }
      }
    }
  }
}

void TestNoOpAllNull() {
  const auto base = BuildSyntheticBaseSuit(false, BasePhysKind::kKind2Sheet, true);
  acc::SpliceInput in{
      10,
      base.tpr,
      base.cat,
      base.tpr.size() + 4096u,
      base.cat.size() + 4096u,
      {nullptr, nullptr, nullptr},
      {},
  };
  const acc::SpliceOutput out = acc::SpliceCostume(in);
  CK(out.tpr == base.tpr);
  CK(out.cat == base.cat);
  CK(out.knockoff_blocks_emitted == 0);
}

void TestKnockoffDualAndRigidAnklet() {
  // Hat (knockable) + glasses (knockable) + anklet (non-knockable)
  const auto hat = MakeSyntheticAccChunk(acc::Category::kHead, true,
                                         {{-0.1f, -0.05f, -0.1f}, {0.1f, 0.05f, 0.1f}, {0.0f, 0.0f, 0.0f}},
                                         false);
  const auto eyes = MakeSyntheticAccChunk(acc::Category::kEyes, true,
                                          {{-0.07f, -0.01f, -0.05f}, {0.07f, 0.01f, 0.05f}, {0.0f, 0.0f, 0.0f}},
                                          false);
  const auto anklet = MakeSyntheticAccChunk(acc::Category::kFeet, false,
                                            {{0.06f, -0.87f, 0.0f}, {0.09f, -0.83f, 0.02f}, {0.075f, -0.85f, 0.01f}},
                                            true);

  for (const auto& [char_id, phys_kind, has_9001] :
       std::array<std::tuple<uint8_t, BasePhysKind, bool>, 3>{
           std::tuple<uint8_t, BasePhysKind, bool>{10, BasePhysKind::kKind2Sheet, false},  // Kokoro
           std::tuple<uint8_t, BasePhysKind, bool>{1, BasePhysKind::kKind1Chain, true},    // Tina
           std::tuple<uint8_t, BasePhysKind, bool>{5, BasePhysKind::kNone, false},         // Kasumi
       }) {
    const auto base = BuildSyntheticBaseSuit(has_9001, phys_kind, true);
    acc::SpliceInput in{
        char_id,
        base.tpr,
        base.cat,
        0xEB0000u,
        0x200000u,
        {&hat, &eyes, &anklet},
        {},
    };
    const acc::SpliceOutput out = acc::SpliceCostume(in);
    const acc::SpliceOutput again = acc::SpliceCostume(in);
    CK(out.tpr == again.tpr);
    CK(out.cat == again.cat);
    CK(gf::Sha1Hex(out.tpr.data(), out.tpr.size()) == gf::Sha1Hex(again.tpr.data(), again.tpr.size()));
    CK(gf::Sha1Hex(out.cat.data(), out.cat.size()) == gf::Sha1Hex(again.cat.data(), again.cat.size()));
    CK(out.knockoff_blocks_emitted == 2);

    const tp::Xpr xo = tp::Xpr::Parse(out.tpr);
    const auto user_idxs = xo.OfType(tp::MakeFourcc("USER"));
    CK(user_idxs.size() == 4);
    const auto tx_idxs = xo.OfType(tp::MakeFourcc("TX2D"));
    const auto vb_idxs = xo.OfType(tp::MakeFourcc("VBUF"));
    const auto ib_idxs = xo.OfType(tp::MakeFourcc("IBUF"));
    CK(tx_idxs.size() == 4);  // 1 base + 3 acc
    CK(vb_idxs.size() == 5);  // 1 base + 1 + 1 + 2
    CK(ib_idxs.size() == 5);

    const be::Reader u0r(xo.res[user_idxs[0]].blob);
    CK(u0r.U32(8) == 4 && u0r.U32(16) == 5 && u0r.U32(20) == 8 && u0r.U32(24) == 5 && u0r.U32(28) == 13);

    const auto geos = tp::ParseMdlGeo(xo.res[user_idxs[1]].blob);
    const auto infos = tp::ParseMdlInfo(xo.res[user_idxs[2]].blob);
    const auto hie = tp::ParseHie(xo.res[user_idxs[3]].blob);
    CK(geos.size() == 6 && infos.size() == 6 && hie.size() == 6);  // 2 base + 1 hat + 1 eyes + 2 anklet
    for (uint32_t i = 0; i < 6; ++i) {
      CK(geos[i].NodeIndex() == i);
      CK(infos[i].words[1] == i);
      CK(hie[i].id == static_cast<int32_t>(i));
    }
    // Remapped mesh textures preserve 0xFFFFFFFF sentinel and shift valid tex IDs
    const auto mt_hat = tp::MeshTextures(geos[2].meshes[0]);
    CK(mt_hat.size() == 2 && mt_hat[0].texture == 1u && mt_hat[1].texture == 0xFFFFFFFFu);
    const auto mt_ank1 = tp::MeshTextures(geos[5].meshes[0]);
    CK(mt_ank1.size() == 2 && mt_ank1[0].texture == 3u && mt_ank1[1].texture == 0xFFFFFFFFu);

    // Check CAT T2 + +8 physics
    VerifyMergedCatCommon(out.cat, 0x4D505600u, true, true);
    uint32_t t2_off = 0;
    for (const auto& [ty, off] : tp::CatDir(out.cat)) {
      if (ty == 2u) t2_off = off;
    }
    const auto [groups, _] = tp::ParseT2(out.cat, t2_off);
    CK(!groups.empty() && groups[0].kind == tp::T2Group::Kind::kMain);
    auto has_t2 = [&](uint32_t chan, uint8_t oid) {
      for (const auto& it : groups[0].items) {
        if (it.first == chan && it.second == oid) return true;
      }
      return false;
    };
    CK(has_t2(0x9003u, 4));
    CK(has_t2(0x9009u, 5));
    CK(!has_t2(0x9001u, 2));  // Knockable hat must NOT be in T2
    CK(!has_t2(0x9001u, 3));  // Knockable eyes must NOT be in T2

    const auto phys = ParseCatPhys(out.cat);
    // Each knock-off accessory emits paired main (+50 = oid) and reflection (+50 = 0x1000 | oid) type0 records.
    CK(phys.type0.size() == 4);
    if (phys.type0.size() == 4) {
      CK(phys.type0[0].mode == 1 && phys.type0[0].bone == 1 && phys.type0[0].thr > 0 && phys.type0[0].oid == 2);
      CK(phys.type0[1].mode == 1 && phys.type0[1].bone == 1 && phys.type0[1].thr == phys.type0[0].thr &&
         phys.type0[1].oid == (0x1000u | 2u));
      CK(phys.type0[2].mode == 1 && phys.type0[2].bone == 1 && phys.type0[2].thr > 0 && phys.type0[2].oid == 3);
      CK(phys.type0[3].mode == 1 && phys.type0[3].bone == 1 && phys.type0[3].thr == phys.type0[2].thr &&
         phys.type0[3].oid == (0x1000u | 3u));
      // Kokoro (10) had girl_slot 8 hat pivot y = +0.16, Tina (1) had girl_slot 0 hat pivot y = +0.14
      CK(Near(phys.type0[0].pivot[1], (char_id == 10) ? 0.16f : 0.14f));
      CK(Near(phys.type0[1].pivot[1], phys.type0[0].pivot[1]));
    }

    // Check preserved base physics entries and relocated internal pointers!
    const be::Reader crd(out.cat);
    if (phys_kind == BasePhysKind::kKind2Sheet) {
      CK(phys.raw_entries.size() == 5 && phys.raw_entries[0].first == 2);
      const uint32_t rec_at = phys.d8 + phys.raw_entries[0].second;
      const uint32_t p0 = phys.d8 + crd.U32(static_cast<int64_t>(rec_at) + 0x38);
      const uint32_t p1 = phys.d8 + crd.U32(static_cast<int64_t>(rec_at) + 0x3C);
      const uint32_t p4 = phys.d8 + crd.U32(static_cast<int64_t>(rec_at) + 0x48);
      CK(crd.U32(p0) == 0xCAFEBABEu && crd.U32(p1) == 0xDEAD1111u && crd.U32(p4) == 0xBEEF2222u);
    } else if (phys_kind == BasePhysKind::kKind1Chain) {
      CK(phys.raw_entries.size() == 5 && phys.raw_entries[0].first == 1);
      const uint32_t rec_at = phys.d8 + phys.raw_entries[0].second;
      const uint32_t p0 = phys.d8 + crd.U32(static_cast<int64_t>(rec_at) + 0x48);
      const uint32_t p4 = phys.d8 + crd.U32(static_cast<int64_t>(rec_at) + 0x58);
      CK(crd.U32(p0) == 0x11110001u && crd.U32(p4) == 0x55550005u);
    } else {
      CK(phys.raw_entries.size() == 4);
    }
  }
}

void TestNonKnockableHairAndAnklet() {
  const auto hair = MakeSyntheticAccChunk(acc::Category::kHead, false,
                                          {{-0.02f, 0.0f, -0.02f}, {0.02f, 0.04f, 0.02f}, {0.0f, 0.02f, 0.0f}},
                                          false);
  // Also test fallback attach_bones (empty girl_attaches!) on anklet
  const auto anklet = MakeSyntheticAccChunk(acc::Category::kFeet, false,
                                            {{0.06f, -0.02f, 0.0f}, {0.08f, 0.02f, 0.02f}, {0.07f, 0.0f, 0.01f}},
                                            true, false);

  const auto base = BuildSyntheticBaseSuit(false, BasePhysKind::kNone, false);
  acc::SpliceInput in{
      10,  // Kokoro (base T2 had no 0x9001 and d8 == 0)
      base.tpr,
      base.cat,
      0xEB0000u,
      0x200000u,
      {&hair, nullptr, &anklet},
      {},
  };
  const acc::SpliceOutput out = acc::SpliceCostume(in);
  CK(out.knockoff_blocks_emitted == 0);
  const auto phys = ParseCatPhys(out.cat);
  CK(phys.d8 == 0 && phys.type0.empty());

  uint32_t t2_off = 0;
  for (const auto& [ty, off] : tp::CatDir(out.cat)) {
    if (ty == 2u) t2_off = off;
  }
  const auto [groups, _] = tp::ParseT2(out.cat, t2_off);
  CK(!groups.empty());
  auto has_t2 = [&](uint32_t chan, uint8_t oid) {
    for (const auto& it : groups[0].items) {
      if (it.first == chan && it.second == oid) return true;
    }
    return false;
  };
  CK(has_t2(0x9001u, 2));  // rigid hair ornament
  CK(has_t2(0x9003u, 3));  // anklet R
  CK(has_t2(0x9009u, 4));  // anklet L
}

void TestFitTransformAndBounds() {
  const auto hat = MakeSyntheticAccChunk(acc::Category::kHead, true,
                                         {{-0.1f, -0.05f, -0.1f}, {0.1f, 0.05f, 0.1f}, {0.0f, 0.0f, 0.0f}},
                                         false);
  const auto anklet = MakeSyntheticAccChunk(acc::Category::kFeet, false,
                                            {{0.06f, -0.87f, 0.0f}, {0.08f, -0.83f, 0.02f}, {0.07f, -0.85f, 0.01f}},
                                            true);
  const auto base = BuildSyntheticBaseSuit(false, BasePhysKind::kNone, false);

  acc::FitTransform hat_fit{0.02f, -0.03f, 0.04f, 1.5f};
  acc::FitTransform ank_fit{0.01f, 0.02f, -0.03f, 2.0f};
  acc::SpliceInput in{
      10,
      base.tpr,
      base.cat,
      0xEB0000u,
      0x200000u,
      {&hat, nullptr, &anklet},
      {hat_fit, {}, ank_fit},
  };
  const acc::SpliceOutput out = acc::SpliceCostume(in);
  const auto phys = ParseCatPhys(out.cat);
  CK(phys.type0.size() == 2);
  if (phys.type0.size() == 2) {
    // Hat girl_attach (slot 8): ty=0.16, tz=0.02. Scaled by 1.5 + fit (0.02, -0.03, 0.04) -> (0.02, 0.21, 0.07).
    CK(Near(phys.type0[0].pivot[0], 0.02f));
    CK(Near(phys.type0[0].pivot[1], 0.21f));
    CK(Near(phys.type0[0].pivot[2], 0.07f));
    CK(phys.type0[1].oid == (0x1000u | phys.type0[0].oid));
    CK(Near(phys.type0[1].pivot[1], 0.21f));
  }

  const tp::Xpr xo = tp::Xpr::Parse(out.tpr);
  const auto user_idxs = xo.OfType(tp::MakeFourcc("USER"));
  const auto geos = tp::ParseMdlGeo(xo.res[user_idxs[1]].blob);
  const auto infos = tp::ParseMdlInfo(xo.res[user_idxs[2]].blob);

  // Knockable hat (oid 2): vertices scaled by 1.5 around local origin, bounds updated
  const auto hat_pts = ReadObjVerts(xo, geos[2]);
  CK(hat_pts.size() == 3);
  if (hat_pts.size() == 3) {
    CK(Near(hat_pts[0][0], -0.15f) && Near(hat_pts[0][1], -0.075f) && Near(hat_pts[0][2], -0.15f));
    CK(Near(hat_pts[1][0], 0.15f) && Near(hat_pts[1][1], 0.075f) && Near(hat_pts[1][2], 0.15f));
  }
  {
    const be::Reader br(infos[2].bounds);
    CK(Near(br.F32(0), 0.0f) && Near(br.F32(4), 0.0f) && Near(br.F32(8), 0.0f));
    const float expected_r = std::sqrt(0.15f * 0.15f + 0.075f * 0.075f + 0.15f * 0.15f);
    CK(Near(br.F32(12), expected_r));
    CK(Near(br.F32(32), 0.15f) && Near(br.F32(36), 0.075f) && Near(br.F32(40), 0.15f));
  }

  // Rigid anklet obj 0 (oid 3): raw (0.06, -0.87, 0) + attach (-0.078, 0.82, 0) = (-0.018, -0.05, 0), * 2 + (0.01, 0.02, -0.03)
  // raw vert 1 (0.08, -0.83, 0.02) + attach = (0.002, -0.01, 0.02), * 2 + fit = (0.014, 0.0, 0.01)
  const auto ank_pts = ReadObjVerts(xo, geos[3]);
  CK(ank_pts.size() == 3);
  if (ank_pts.size() == 3) {
    CK(Near(ank_pts[0][0], -0.026f) && Near(ank_pts[0][1], -0.08f) && Near(ank_pts[0][2], -0.03f));
    CK(Near(ank_pts[1][0], 0.014f) && Near(ank_pts[1][1], 0.0f) && Near(ank_pts[1][2], 0.01f));
  }
  {
    const be::Reader br(infos[3].bounds);
    CK(Near(br.F32(0), -0.006f) && Near(br.F32(4), -0.04f) && Near(br.F32(8), -0.01f));
    CK(Near(br.F32(32), 0.02f) && Near(br.F32(36), 0.04f) && Near(br.F32(40), 0.02f));
  }
}

void TestErrorsAndBudgets() {
  const auto base = BuildSyntheticBaseSuit(false, BasePhysKind::kNone, false);
  const auto hat = MakeSyntheticAccChunk(acc::Category::kHead, true, {{-0.1f, 0.0f, -0.1f}, {0.1f, 0.1f, 0.1f}}, false);
  const auto ok = acc::SpliceCostume({10, base.tpr, base.cat, 0xEB0000u, 0x200000u, {&hat, nullptr, nullptr}, {}});

  // Exact budget boundary passes
  CK(acc::SpliceCostume({10, base.tpr, base.cat, ok.tpr.size(), ok.cat.size(), {&hat, nullptr, nullptr}, {}}).tpr ==
     ok.tpr);

  // Budget overflows throw ConvertError naming budget
  std::string msg;
  CK(ThrowsConvertError(
      [&] { acc::SpliceCostume({10, base.tpr, base.cat, ok.tpr.size() - 1, ok.cat.size(), {&hat, nullptr, nullptr}, {}}); },
      &msg));
  CK(msg.find("budget") != std::string::npos || msg.find("TPR") != std::string::npos);

  msg.clear();
  CK(ThrowsConvertError(
      [&] { acc::SpliceCostume({10, base.tpr, base.cat, ok.tpr.size(), ok.cat.size() - 1, {&hat, nullptr, nullptr}, {}}); },
      &msg));
  CK(msg.find("budget") != std::string::npos || msg.find("CAT") != std::string::npos);

  // Unknown character
  CK(ThrowsConvertError([&] { acc::SpliceCostume({99, base.tpr, base.cat, 0xEB0000u, 0x200000u, {}, {}}); }));
  // Malformed TPR / CAT
  CK(ThrowsConvertError([&] { acc::SpliceCostume({10, {}, base.cat, 0xEB0000u, 0x200000u, {}, {}}); }));
  CK(ThrowsConvertError([&] { acc::SpliceCostume({10, base.tpr, {}, 0xEB0000u, 0x200000u, {}, {}}); }));
  auto bad_cat = base.cat;
  bad_cat[0] = 'X';
  CK(ThrowsConvertError([&] { acc::SpliceCostume({10, base.tpr, bad_cat, 0xEB0000u, 0x200000u, {}, {}}); }));

  // Malformed AccChunkData
  acc::AccChunkData bad_chunk = hat;
  bad_chunk.geos.clear();
  CK(ThrowsConvertError(
      [&] { acc::SpliceCostume({10, base.tpr, base.cat, 0xEB0000u, 0x200000u, {&bad_chunk, nullptr, nullptr}, {}}); }));

  acc::AccChunkData bad_vb = hat;
  bad_vb.vbufs.clear();
  CK(ThrowsConvertError(
      [&] { acc::SpliceCostume({10, base.tpr, base.cat, 0xEB0000u, 0x200000u, {&bad_vb, nullptr, nullptr}, {}}); }));

  // Out-of-bounds post-CatDir section offset in base_cat throws ConvertError
  {
    auto bad_tail = BuildSyntheticBaseSuit(false, BasePhysKind::kKind2Sheet, true);
    be::PackIntoU32(bad_tail.cat, 16u, static_cast<uint32_t>(bad_tail.cat.size()) + 16u);
    CK(ThrowsConvertError(
        [&] { acc::SpliceCostume({10, bad_tail.tpr, bad_tail.cat, 0xEB0000u, 0x200000u, {&hat, nullptr, nullptr}, {}}); }));
  }

  // Non-2 offset-bearing CatDir entry pointing >= old_d4 throws ConvertError
  {
    auto bad_dir = BuildSyntheticBaseSuit(false, BasePhysKind::kKind2Sheet, true);
    const uint32_t d4 = be::Reader(bad_dir.cat).U32(4);
    be::PackIntoU32(bad_dir.cat, d4 + 8u + 4u, d4 + 0x20u);  // corrupt type-4 CatDir entry offset
    CK(ThrowsConvertError(
        [&] { acc::SpliceCostume({10, bad_dir.tpr, bad_dir.cat, 0xEB0000u, 0x200000u, {&hat, nullptr, nullptr}, {}}); }));
  }

  // uint32 overflow on VBUF/IBUF span throws ConvertError (both referenced and unreferenced IBUF)
  {
    acc::AccChunkData ovf = MakeSyntheticAccChunk(acc::Category::kFeet, false,
                                                  {{0.0f, 0.0f, 0.0f}, {0.1f, 0.1f, 0.1f}}, false);
    ovf.ibufs[0].blob = MakeBufDesc(false, 0xFFFFFFF0u, 0x20u);
    CK(ThrowsConvertError(
        [&] { acc::SpliceCostume({10, base.tpr, base.cat, 0xEB0000u, 0x200000u, {nullptr, nullptr, &ovf}, {}}); }));

    acc::AccChunkData ovf_reloc = MakeSyntheticAccChunk(acc::Category::kFeet, false,
                                                        {{0.0f, 0.0f, 0.0f}, {0.1f, 0.1f, 0.1f}}, false);
    ovf_reloc.ibufs.push_back({tp::MakeFourcc("IBUF"), MakeBufDesc(false, 0xFFFFFFF0u, 0x20u)});
    CK(ThrowsConvertError(
        [&] { acc::SpliceCostume({10, base.tpr, base.cat, 0xEB0000u, 0x200000u, {nullptr, nullptr, &ovf_reloc}, {}}); }));
  }
}

void TestPatchCatWithSheetPostTailAndMppDelta() {
  const auto base = BuildSyntheticBaseSuit(false, BasePhysKind::kKind2SheetAfterTail, true);
  const be::Reader brd(base.cat);
  const uint32_t base_dc = brd.U32(12);
  const uint32_t base_d14 = brd.U32(20);
  const uint32_t base_d8 = brd.U32(8);
  CK(base_d8 > base_d14 && base_d14 > base_dc);

  const auto hat = MakeSyntheticAccChunk(acc::Category::kHead, true,
                                         {{-0.1f, -0.05f, -0.1f}, {0.1f, 0.05f, 0.1f}}, false);
  const auto anklet = MakeSyntheticAccChunk(acc::Category::kFeet, false,
                                            {{0.06f, -0.87f, 0.0f}, {0.09f, -0.83f, 0.02f}}, true);

  // 1) Both rigids (shifts d4 before pre-d8 MPV/MULTI_CLOTH) and knockable type0 (grows +8 at EOF)
  {
    const acc::SpliceOutput out =
        acc::SpliceCostume({12, base.tpr, base.cat, 0x1000000u, 0x200000u, {&hat, nullptr, &anklet}, {}});
    VerifyMergedCatCommon(out.cat, 0x4D505600u, true, true);
    const be::Reader crd(out.cat);
    const uint32_t out_dc = crd.U32(12);
    const uint32_t out_d14 = crd.U32(20);
    const uint32_t out_d8 = crd.U32(8);
    CK(out_d8 > out_d14 && out_d14 > out_dc);
    CK((out_d14 - out_dc) == (base_d14 - base_dc));

    const auto phys = ParseCatPhys(out.cat);
    CK(phys.raw_entries.size() == 3 && phys.raw_entries[0].first == 2 && phys.type0.size() == 2);
    const uint32_t rec_at = phys.d8 + phys.raw_entries[0].second;
    const uint32_t p0 = phys.d8 + crd.U32(static_cast<int64_t>(rec_at) + 0x38);
    const uint32_t p1 = phys.d8 + crd.U32(static_cast<int64_t>(rec_at) + 0x3C);
    const uint32_t p4 = phys.d8 + crd.U32(static_cast<int64_t>(rec_at) + 0x48);
    CK(crd.U32(p0) == 0xCAFEBABEu && crd.U32(p1) == 0xDEAD1111u && crd.U32(p4) == 0xBEEF2222u);
  }

  // 2) Type0-only (rigids empty): pre-d8 MPV/MULTI_CLOTH stay at exact base offsets, +8 grows cleanly at EOF
  {
    const acc::SpliceOutput out =
        acc::SpliceCostume({12, base.tpr, base.cat, 0x1000000u, 0x200000u, {&hat, nullptr, nullptr}, {}});
    VerifyMergedCatCommon(out.cat, 0x4D505600u, true, true);
    const be::Reader crd(out.cat);
    CK(crd.U32(12) == base_dc && crd.U32(20) == base_d14 && crd.U32(8) == base_d8);
    CK(ParseCatPhys(out.cat).type0.size() == 2);
  }

  // 3) Rigids-only (type0 empty): d4 grows, shifting pre-d8 MPV/MULTI_CLOTH + preserved +8 uniformly
  {
    const acc::SpliceOutput out =
        acc::SpliceCostume({12, base.tpr, base.cat, 0x1000000u, 0x200000u, {nullptr, nullptr, &anklet}, {}});
    VerifyMergedCatCommon(out.cat, 0x4D505600u, true, true);
    const be::Reader crd(out.cat);
    const uint32_t out_dc = crd.U32(12);
    const uint32_t out_d14 = crd.U32(20);
    const uint32_t out_d8 = crd.U32(8);
    CK(out_d8 > out_d14 && out_d14 > out_dc);
    CK((out_d14 - out_dc) == (base_d14 - base_dc));
    const auto phys = ParseCatPhys(out.cat);
    CK(phys.raw_entries.size() == 1 && phys.raw_entries[0].first == 2 && phys.type0.empty());
    const uint32_t rec_at = phys.d8 + phys.raw_entries[0].second;
    const uint32_t p0 = phys.d8 + crd.U32(static_cast<int64_t>(rec_at) + 0x38);
    CK(crd.U32(p0) == 0xCAFEBABEu);
  }
}

void TestSharedVbufCopyOnWrite() {
  const auto base = BuildSyntheticBaseSuit(false, BasePhysKind::kNone, false);

  auto make_shared_vbuf_chunk = [](bool knockoff) {
    acc::AccChunkData d = MakeSyntheticAccChunk(
        knockoff ? acc::Category::kHead : acc::Category::kFeet, knockoff,
        {{0.01f, 0.02f, 0.03f}, {0.05f, 0.06f, 0.07f}, {0.03f, 0.04f, 0.05f}}, false, false);
    // Add a second object whose Decl points to the SAME VBUF[0] and IBUF[0]
    d.geos.push_back(MakeObjGeo(1, 0, 0, 3, 3, 0u, 0xFFFFFFFFu));
    d.infos.push_back(MakeObjInfo(1));
    d.attach_bones.push_back(knockoff ? 1u : 9u);

    std::array<float, 16> m0{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.10f, 0.20f, 0.00f, 1};
    std::array<float, 16> m1{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -0.30f, 0.50f, 0.10f, 1};
    d.girl_attaches.push_back({8u, 0u, knockoff ? 1u : 3u, m0});
    d.girl_attaches.push_back({8u, 1u, knockoff ? 1u : 9u, m1});
    return d;
  };

  const acc::FitTransform fit{0.05f, -0.02f, 0.01f, 2.0f};

  // Rigid dual-attachment sharing VBUF[0]: neither object is double-transformed
  {
    const auto rigid_shared = make_shared_vbuf_chunk(false);
    const auto out = acc::SpliceCostume(
        {10, base.tpr, base.cat, 0xEB0000u, 0x200000u, {nullptr, nullptr, &rigid_shared},
         {acc::FitTransform{}, acc::FitTransform{}, fit}});
    const tp::Xpr xo = tp::Xpr::Parse(out.tpr);
    const auto user_idxs = xo.OfType(tp::MakeFourcc("USER"));
    const auto geos = tp::ParseMdlGeo(xo.res[user_idxs[1]].blob);
    CK(geos.size() == 4);
    CK(geos[2].decls[0].Vb() != geos[3].decls[0].Vb());

    const auto pts0 = ReadObjVerts(xo, geos[2]);
    const auto pts1 = ReadObjVerts(xo, geos[3]);
    CK(pts0.size() == 3 && pts1.size() == 3);
    if (pts0.size() == 3 && pts1.size() == 3) {
      // Raw v0=(0.01,0.02,0.03): obj0=(0.11,0.22,0.03)*2+(0.05,-0.02,0.01)=(0.27,0.42,0.07)
      //                          obj1=(-0.29,0.52,0.13)*2+(0.05,-0.02,0.01)=(-0.53,1.02,0.27)
      CK(Near(pts0[0][0], 0.27f) && Near(pts0[0][1], 0.42f) && Near(pts0[0][2], 0.07f));
      CK(Near(pts1[0][0], -0.53f) && Near(pts1[0][1], 1.02f) && Near(pts1[0][2], 0.27f));
      // Raw v1=(0.05,0.06,0.07): obj0=(0.35,0.50,0.15), obj1=(-0.45,1.10,0.35)
      CK(Near(pts0[1][0], 0.35f) && Near(pts0[1][1], 0.50f) && Near(pts0[1][2], 0.15f));
      CK(Near(pts1[1][0], -0.45f) && Near(pts1[1][1], 1.10f) && Near(pts1[1][2], 0.35f));
    }
  }

  // Knockable dual-attachment sharing VBUF[0]: pivots come from unmutated original verts + own m0/m1
  {
    const auto ko_shared = make_shared_vbuf_chunk(true);
    const auto out = acc::SpliceCostume(
        {10, base.tpr, base.cat, 0xEB0000u, 0x200000u, {&ko_shared, nullptr, nullptr},
         {fit, acc::FitTransform{}, acc::FitTransform{}}});
    CK(out.knockoff_blocks_emitted == 2);
    const auto phys = ParseCatPhys(out.cat);
    CK(phys.type0.size() == 4);
    if (phys.type0.size() == 4) {
      // Raw center=(0.03,0.04,0.05): pivot0=(0.13,0.24,0.05)*2+(0.05,-0.02,0.01)=(0.31,0.46,0.11)
      //                              pivot1=(-0.27,0.54,0.15)*2+(0.05,-0.02,0.01)=(-0.49,1.06,0.31)
      CK(Near(phys.type0[0].pivot[0], 0.31f) && Near(phys.type0[0].pivot[1], 0.46f) && Near(phys.type0[0].pivot[2], 0.11f));
      CK(phys.type0[1].oid == (0x1000u | phys.type0[0].oid));
      CK(Near(phys.type0[2].pivot[0], -0.49f) && Near(phys.type0[2].pivot[1], 1.06f) && Near(phys.type0[2].pivot[2], 0.31f));
      CK(phys.type0[3].oid == (0x1000u | phys.type0[2].oid));
    }
    const tp::Xpr xo = tp::Xpr::Parse(out.tpr);
    const auto user_idxs = xo.OfType(tp::MakeFourcc("USER"));
    const auto geos = tp::ParseMdlGeo(xo.res[user_idxs[1]].blob);
    CK(geos.size() == 4 && geos[2].decls[0].Vb() != geos[3].decls[0].Vb());
    const auto pts0 = ReadObjVerts(xo, geos[2]);
    const auto pts1 = ReadObjVerts(xo, geos[3]);
    if (pts0.size() == 3 && pts1.size() == 3) {
      // Both centered boxes have identical un-double-transformed half-extents (-0.04,+0.04)
      CK(Near(pts0[0][0], -0.04f) && Near(pts0[1][0], 0.04f));
      CK(Near(pts1[0][0], -0.04f) && Near(pts1[1][0], 0.04f));
    }
  }
}

const sc::GirlRecipe* FindGirl(const char* prefix) {
  for (const auto& g : sc::Girls()) {
    if (std::strcmp(g.girl, prefix) == 0) return &g;
  }
  return nullptr;
}

// Her heaviest suit file: named for her ("vay_..."), or a shared costume, whose file name ends in her code ("..._vay.tpr")
// and starts with the other girl's.
fs::path FindHeaviestSuit(const fs::path& dir, const char* girl, const char* sub_match = nullptr) {
  fs::path best;
  uint64_t best_sz = 0;
  std::error_code ec;
  for (const auto& ent : fs::directory_iterator(dir, ec)) {
    if (!ent.is_regular_file()) continue;
    const std::string nm = ent.path().filename().string();
    if (nm.size() < 8 || nm.rfind(".tpr") != nm.size() - 4) continue;
    const std::string tag = "_" + std::string(girl) + ".tpr";
    const bool shared = nm.size() > tag.size() && nm.compare(nm.size() - tag.size(), tag.size(), tag) == 0;
    const bool wearer_named = std::count(nm.begin(), nm.end(), '_') == 4;  // <design: 3 parts>_<colour>_<wearer>
    if (!shared && (wearer_named || nm.compare(0, std::strlen(girl), girl) != 0)) continue;
    if (sub_match && nm.find(sub_match) == std::string::npos) continue;
    const uint64_t sz = ent.file_size(ec);
    if (!ec && sz > best_sz) {
      best_sz = sz;
      best = ent.path();
    }
  }
  return best;
}

void TestGirlSlotAyaneLeifangAndRigidT2AndTinaSlack() {
  // 1. Verify all 9 DOAX2 itm.afs type-11 girl slots (0x82BE4B58 / 0x8249017C):
  //    Tina=0, Kasumi=1, Helena=2, Leifang=3, Ayane=4, Hitomi=5, Lisa=6, Christie=7, Kokoro=8.
  {
    auto hat = MakeSyntheticAccChunk(acc::Category::kHead, true,
                                     {{-0.05f, -0.05f, -0.05f}, {0.05f, 0.05f, 0.05f}, {0.0f, 0.0f, 0.0f}}, false);
    for (auto& ga : hat.girl_attaches) {
      ga.matrix = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0.10f * float(ga.girl_slot + 1), 0, 1};
    }
    const auto base = BuildSyntheticBaseSuit(false, BasePhysKind::kNone, false);
    constexpr std::array<std::pair<uint8_t, uint8_t>, 9> kExpectedSlots{{
        {1u, 0u},   // Tina
        {5u, 1u},   // Kasumi
        {7u, 2u},   // Helena
        {12u, 3u},  // Leifang
        {13u, 4u},  // Ayane
        {21u, 5u},  // Hitomi
        {15u, 6u},  // Lisa
        {20u, 7u},  // Christie
        {10u, 8u},  // Kokoro
    }};
    for (const auto& [char_id, slot] : kExpectedSlots) {
      const auto out = acc::SpliceCostume({char_id, base.tpr, base.cat, 0x1200000u, 0x200000u, {&hat, nullptr, nullptr}, {}});
      const auto phys = ParseCatPhys(out.cat);
      CK(phys.type0.size() == 2 && Near(phys.type0[0].pivot[1], 0.10f * float(slot + 1)) &&
         phys.type0[1].oid == (0x1000u | phys.type0[0].oid));
    }
  }

  // 1b. Normal & tangent transforms: NORMAL uses inv_transpose(mat3(m)), TANGENT uses mat3(m),
  //     preserving orthogonality (n' . t' == 0) under rotation + non-uniform scale.
  {
    acc::AccChunkData chunk;
    chunk.category = acc::Category::kHead;
    chunk.knockoff_eligible = false;
    chunk.tex_data.assign(0x1000u, 0x77u);
    chunk.textures.push_back({tp::MakeFourcc("TX2D"), MakeDoa4TexDesc(64, 64, 18, 0u, 0)});

    // Single vertex with POS (0..11), NORMAL (12..23), TANGENT (24..35), stride 36.
    // Input n = normalize(1, 1, 0), t = normalize(1, -1, 0) so n . t = 0.
    const float inv_s2 = 0.70710678f;
    be::Writer vw;
    vw.F32(0.0f); vw.F32(0.0f); vw.F32(0.0f);         // POS
    vw.F32(inv_s2); vw.F32(inv_s2); vw.F32(0.0f);     // NORMAL
    vw.F32(inv_s2); vw.F32(-inv_s2); vw.F32(0.0f);    // TANGENT
    const auto vbytes = vw.Take();
    chunk.geo_data.insert(chunk.geo_data.end(), vbytes.begin(), vbytes.end());
    while (chunk.geo_data.size() % 0x1000u != 0) chunk.geo_data.push_back(0);
    chunk.vbufs.push_back({tp::MakeFourcc("VBUF"), MakeBufDesc(true, 0u, static_cast<uint32_t>(vbytes.size()))});

    const uint32_t ib_off = static_cast<uint32_t>(chunk.geo_data.size());
    be::Writer iw;
    iw.U16(0u);
    const auto ib = iw.Take();
    chunk.geo_data.insert(chunk.geo_data.end(), ib.begin(), ib.end());
    while (chunk.geo_data.size() % 0x1000u != 0) chunk.geo_data.push_back(0);
    chunk.ibufs.push_back({tp::MakeFourcc("IBUF"), MakeBufDesc(false, ib_off, static_cast<uint32_t>(ib.size()))});

    tp::ObjGeo og = MakeObjGeo(0, 0, 0, 1, 1, 0u, 0xFFFFFFFFu);
    og.decls[0].elems = {
        {0, 0, 0x2A23B9u, 0, 0, 0, 0},   // POS F3
        {0, 12, 0x2A23B9u, 0, 3, 0, 0},  // NORMAL F3
        {0, 24, 0x2A23B9u, 0, 6, 0, 0},  // TANGENT F3
        {0xFF, 0, 0xFFFFFFFFu, 0, 0, 0, 0},
    };
    og.decls[0].head[4] = 4u;
    be::PackIntoU32(og.decls[0].tails[0], 4u, 36u);
    chunk.geos.push_back(std::move(og));
    chunk.infos.push_back(MakeObjInfo(0));
    chunk.hie_nodes.push_back(tp::Node::FromFloats(std::vector<double>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, 0, -1, {}));
    chunk.attach_bones.push_back(1u);

    // 90-deg rotation around Z followed by non-uniform scale (sx=2, sy=0.5, sz=1):
    // row0 = (0, 0.5, 0), row1 = (-2, 0, 0), row2 = (0, 0, 1).
    // For p=(x,y,z), p*A = (-2y, 0.5x, z).
    // For t=(1,-1,0)/s2: t*A = (2, 0.5, 0)/s2 -> norm = (4, 1, 0)/sqrt(17).
    // For n=(1,1,0)/s2: n*inv_T(A) = (-0.5, 2, 0)/s2 -> norm = (-1, 4, 0)/sqrt(17).
    // Note n' . t' = (-4 + 4)/17 = 0!
    std::array<float, 16> rot_scale{
        0.0f, 0.5f, 0.0f, 0.0f,
        -2.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };
    for (uint8_t gs = 0; gs < 9; ++gs) {
      chunk.girl_attaches.push_back({gs, 0u, 1u, rot_scale});
    }

    const auto base = BuildSyntheticBaseSuit(false, BasePhysKind::kNone, false);
    const auto out = acc::SpliceCostume({5u, base.tpr, base.cat, 0x1200000u, 0x200000u, {&chunk, nullptr, nullptr}, {}});
    const tp::Xpr xo = tp::Xpr::Parse(out.tpr);
    const auto user_idxs = xo.OfType(tp::MakeFourcc("USER"));
    const auto vb_idxs = xo.OfType(tp::MakeFourcc("VBUF"));
    const auto geos = tp::ParseMdlGeo(xo.res[user_idxs[1]].blob);
    const auto [vb_base, vb_sz] = tp::BufSpan(xo.res[vb_idxs[geos[2].decls[0].Vb()]].blob);
    (void)vb_sz;
    const be::Reader drd(xo.data);
    const float nx = static_cast<float>(drd.F32(int64_t(vb_base) + 12));
    const float ny = static_cast<float>(drd.F32(int64_t(vb_base) + 16));
    const float nz = static_cast<float>(drd.F32(int64_t(vb_base) + 20));
    const float tx = static_cast<float>(drd.F32(int64_t(vb_base) + 24));
    const float ty = static_cast<float>(drd.F32(int64_t(vb_base) + 28));
    const float tz = static_cast<float>(drd.F32(int64_t(vb_base) + 32));
    const float inv_s17 = 1.0f / std::sqrt(17.0f);
    CK(Near(nx, -1.0f * inv_s17) && Near(ny, 4.0f * inv_s17) && Near(nz, 0.0f));
    CK(Near(tx, 4.0f * inv_s17) && Near(ty, 1.0f * inv_s17) && Near(tz, 0.0f));
    CK(Near(nx * tx + ny * ty + nz * tz, 0.0f));
  }

  // 2. Rigid (ko=0) item emits CAT T2 entry even when channel already exists in base_cat
  //    (DOA4 binds/renders rigid objects exclusively via T2, supporting shared bone channels).
  {
    const auto hair = MakeSyntheticAccChunk(acc::Category::kHead, false,
                                            {{-0.02f, 0.0f, -0.02f}, {0.02f, 0.04f, 0.02f}, {0.0f, 0.02f, 0.0f}}, false);
    const auto base = BuildSyntheticBaseSuit(true, BasePhysKind::kNone, false);
    const auto out = acc::SpliceCostume({1, base.tpr, base.cat, 0x1600000u, 0x400000u, {&hair, nullptr, nullptr}, {}});
    uint32_t t2_off = 0;
    for (const auto& [ty, off] : tp::CatDir(out.cat)) {
      if (ty == 2u) t2_off = off;
    }
    const auto [groups, _] = tp::ParseT2(out.cat, t2_off);
    bool has_base_head = false, has_hair = false;
    for (const auto& [ch, oid] : groups[0].items) {
      if (ch == 0x9001u && oid == 1u) has_base_head = true;
      if (ch == 0x9001u && oid == 2u) has_hair = true;
    }
    CK(has_base_head && has_hair);
  }

  // 3. Tina-style +8 PrepHeadPhysics with zero slack and kind=1 +0x6C pointer:
  //    directory grows into slack with shift == 0 and preserves +0x6C verbatim.
  {
    auto base = BuildSyntheticBaseSuit(true, BasePhysKind::kNone, false);
    while (base.cat.size() % 16 != 0) base.cat.push_back(0);
    const uint32_t d8_off = static_cast<uint32_t>(base.cat.size());
    be::Writer pw;
    pw.U8(1); pw.U8(0); pw.U8(0); pw.U8(0); pw.U32(0x80u);
    pw.U8(0xFF); pw.Zeros(7);
    pw.Zeros(0x70);  // zero slack [0x10..0x80)
    // kind=1 record at +0x80 (size 0x80 -> ends at 0x100)
    pw.Zeros(0x48);
    pw.U32(0x100u); pw.U32(0x110u); pw.U32(0x120u); pw.U32(0x130u); pw.U32(0x140u);  // +0x48..+0x58
    pw.Zeros(0x10);  // +0x5C..+0x6B
    pw.U32(0x150u);  // +0x6C pointer!
    pw.Zeros(0x10);  // pad to +0x100
    for (uint32_t m : {0xA001u, 0xA002u, 0xA003u, 0xA004u, 0xA005u, 0x6C6C6C6Cu}) {
      pw.U32(m);
      pw.Zeros(12);
    }
    const auto pbytes = pw.Take();
    base.cat.insert(base.cat.end(), pbytes.begin(), pbytes.end());
    be::PackIntoU32(base.cat, 8u, d8_off);

    const auto hat = MakeSyntheticAccChunk(acc::Category::kHead, true,
                                           {{-0.1f, -0.05f, -0.1f}, {0.1f, 0.05f, 0.1f}, {0.0f, 0.0f, 0.0f}}, false);
    const auto out = acc::SpliceCostume({1, base.tpr, base.cat, 0x1600000u, 0x400000u, {&hat, nullptr, nullptr}, {}});
    const auto phys = ParseCatPhys(out.cat);
    CK(phys.raw_entries.size() == 3u);
    if (phys.raw_entries.size() == 3u) {
      CK(phys.raw_entries[0].first == 1u && phys.raw_entries[0].second == 0x80u);  // shift == 0!
      CK(phys.type0.size() == 2u && phys.type0[1].oid == (0x1000u | phys.type0[0].oid));
      const be::Reader crd(out.cat);
      const uint32_t rec_at = phys.d8 + 0x80u;
      const uint32_t p6c = crd.U32(rec_at + 0x6Cu);
      CK(p6c == 0x150u);
      CK(crd.U32(phys.d8 + p6c) == 0x6C6C6C6Cu);
    }
  }
}

bool ReflectionShaderOk(const tp::Bytes& m);

void TestRealAssetsReviewFocus3() {
  const char* disc = std::getenv("DOA4_SUITCONV_DISC");
  const char* suits_env = std::getenv("DOA4_SUITCONV_X346_DIR");
  if (!disc || !disc[0] || !suits_env || !suits_env[0]) {
    ++g_skipped;
    std::printf("real_assets_review_focus3: SKIPPED (DOA4_SUITCONV_DISC or DOA4_SUITCONV_X346_DIR unset)\n");
    return;
  }
  const fs::path suits_dir(suits_env);
  if (!fs::exists(suits_dir)) {
    ++g_skipped;
    std::printf("real_assets_review_focus3: SKIPPED (suits dir not found)\n");
    return;
  }

  // Pick largest knockable hat, largest converted knockable glasses (id=7, 477 KB; also fallback raw max),
  // largest non-knockable anklet, plus rigid hair ornament.
  const auto all = acc::AllAccessories();
  const acc::AccessoryRecipe* best_hat = nullptr;
  const acc::AccessoryRecipe* best_eyes = acc::FindAccessory(acc::Category::kEyes, 7);
  const acc::AccessoryRecipe* best_feet = nullptr;
  const acc::AccessoryRecipe* rigid_hair = nullptr;
  for (const auto& r : all) {
    if (r.category == acc::Category::kHead && r.knockoff_eligible &&
        (!best_hat || r.tpr.size > best_hat->tpr.size)) {
      best_hat = &r;
    }
    if (r.category == acc::Category::kHead && !r.knockoff_eligible &&
        (!rigid_hair || r.tpr.size > rigid_hair->tpr.size)) {
      rigid_hair = &r;
    }
    if (!best_eyes && r.category == acc::Category::kEyes && r.knockoff_eligible &&
        (!best_eyes || r.tpr.size > best_eyes->tpr.size)) {
      best_eyes = &r;
    }
    if (r.category == acc::Category::kFeet && !r.knockoff_eligible &&
        (!best_feet || r.tpr.size > best_feet->tpr.size)) {
      best_feet = &r;
    }
  }
  CK(best_hat && best_eyes && best_feet && rigid_hair);
  if (!best_hat || !best_eyes || !best_feet || !rigid_hair) return;

  std::vector<sc::EntryRef> refs{best_hat->tpr, best_hat->cat, best_eyes->tpr,   best_eyes->cat,
                                 best_feet->tpr, best_feet->cat, rigid_hair->tpr, rigid_hair->cat};
  std::string err;
  auto inputs = sc::InputSet::Open(fs::path(disc), fs::path(), refs, {}, &err);
  CK(inputs != nullptr);
  if (!inputs) {
    std::fprintf(stderr, "InputSet::Open failed: %s\n", err.c_str());
    return;
  }

  const acc::AccChunkData hat_chunk = acc::ParseAccChunk(
      acc::ConvertAccessory(*inputs->Read(best_hat->tpr), *inputs->Read(best_hat->cat), *best_hat).bytes);
  const acc::AccChunkData eyes_chunk = acc::ParseAccChunk(
      acc::ConvertAccessory(*inputs->Read(best_eyes->tpr), *inputs->Read(best_eyes->cat), *best_eyes).bytes);
  const acc::AccChunkData feet_chunk = acc::ParseAccChunk(
      acc::ConvertAccessory(*inputs->Read(best_feet->tpr), *inputs->Read(best_feet->cat), *best_feet).bytes);
  const acc::AccChunkData hair_chunk = acc::ParseAccChunk(
      acc::ConvertAccessory(*inputs->Read(rigid_hair->tpr), *inputs->Read(rigid_hair->cat), *rigid_hair).bytes);

  struct SuiteCase {
    const char* girl;
    const char* sub;
  };
  const std::vector<SuiteCase> cases{
      {"vco", "vco_sk_c"},  // Kokoro named suit in brief
      {"vco", "vco_ch_f"},  // Heaviest Kokoro suit where max 3-slot fits under 0xEB0000
      {"vco", nullptr},     // Kokoro absolute heaviest suit (vco_cs_j_1, 12.62 MB)
      {"vks", nullptr},     // Kasumi separate-head, empty +8
      {"vay", nullptr},     // Ayane (Kasumi's Chinese dress, 0xD7B000)
      {"vht", nullptr},     // Hitomi (Lei Fang's Chinese dress, 0xD55000)
      {"vay", "vks_sk_f"},  // the sailor uniforms: simulated skirt and collar
      {"vco", "vht_sk_k"},
      {"vls", "vhe_sk_i"},
      {"vle", "vht_sk_k"},
      {"vco", "vle_on_i"},  // Kokoro's and Lisa's Chinese dresses
      {"vls", "vhe_on_r"},
      {"vhe", nullptr},     // Helena
      {"vls", nullptr},     // Lisa
      {"vcr", nullptr},     // Christie
      {"vle", nullptr},     // Leifang
      {"vle", "vle_sk_h"},  // Leifang PatchCatWithSheet (+8 after MPV/MULTI_CLOTH)
      {"vay", "vay_sk_d_0"},// Ayane sailor: +8 straight after +12, no sheet of her own
      {"vtn", nullptr},     // Tina carry-head with 20 kind=1 chains
  };

  for (const auto& scase : cases) {
    const sc::GirlRecipe* girl = FindGirl(scase.girl);
    CK(girl != nullptr);
    const fs::path tpr_path = FindHeaviestSuit(suits_dir, scase.girl, scase.sub);
    if (!girl || tpr_path.empty()) {
      CK(!tpr_path.empty());
      continue;
    }
    fs::path cat_path = tpr_path;
    cat_path.replace_extension(".cat");
    const auto base_tpr = ReadFileBytes(tpr_path);
    const auto base_cat = ReadFileBytes(cat_path);
    CK(!base_tpr.empty() && !base_cat.empty());

    acc::SpliceInput sin{
        girl->character,
        base_tpr,
        base_cat,
        girl->budget_tpr,
        girl->budget_cat,
        {&hat_chunk, &eyes_chunk, &feet_chunk},
        {acc::FitFor(girl->character, acc::Category::kHead, best_hat->design_id),
         acc::FitFor(girl->character, acc::Category::kEyes, best_eyes->design_id),
         acc::FitFor(girl->character, acc::Category::kFeet, best_feet->design_id)},
    };

    const bool is_vco_heaviest = (std::strcmp(scase.girl, "vco") == 0 && scase.sub == nullptr);
    if (is_vco_heaviest) {
      // Kokoro's vco_cs_j_1.tpr (0xCA0000) splices past 0xF80000 with expanded VBUF max 3-slot
      // (requiring budget_tpr == 0x1100000): verify strict rejection at a tighter 0xF80000 cap,
      // 2-slot & rigid hair+feet fit under 0xF80000, and valid 3-slot splice under 0x1100000.
      CK(girl->budget_tpr == 0x1100000u);
      acc::SpliceInput tight_in = sin;
      tight_in.budget_tpr = 0xF80000u;
      std::string bmsg;
      CK(ThrowsConvertError([&] { acc::SpliceCostume(tight_in); }, &bmsg));
      CK(bmsg.find("TPR budget exceeded") != std::string::npos);

      acc::SpliceInput two_slot = tight_in;
      two_slot.chunks[2] = nullptr;
      const auto two_out = acc::SpliceCostume(two_slot);
      CK(two_out.tpr.size() <= tight_in.budget_tpr);
      CK(two_out.knockoff_blocks_emitted == 2);

      acc::SpliceInput rigid_in = tight_in;
      rigid_in.chunks = {&hair_chunk, nullptr, &feet_chunk};
      const auto rigid_out = acc::SpliceCostume(rigid_in);
      CK(rigid_out.knockoff_blocks_emitted == 0);
      CK(rigid_out.tpr.size() <= tight_in.budget_tpr);
      CK(ParseCatPhys(rigid_out.cat).type0.empty());
    }

    const acc::SpliceOutput out = acc::SpliceCostume(sin);
    const acc::SpliceOutput again = acc::SpliceCostume(sin);
    CK(out.tpr == again.tpr);
    CK(out.cat == again.cat);
    CK(out.tpr.size() <= sin.budget_tpr);
    CK(out.cat.size() <= girl->budget_cat);
    CK(out.knockoff_blocks_emitted == 2);

    const tp::Xpr xo = tp::Xpr::Parse(out.tpr);
    const auto user_idxs = xo.OfType(tp::MakeFourcc("USER"));
    CK(user_idxs.size() == 4);
    const auto geos = tp::ParseMdlGeo(xo.res[user_idxs[1]].blob);
    const auto infos = tp::ParseMdlInfo(xo.res[user_idxs[2]].blob);
    const auto hie = tp::ParseHie(xo.res[user_idxs[3]].blob);
    CK(geos.size() == infos.size() && infos.size() == hie.size());

    const auto phys = ParseCatPhys(out.cat);
    // Hat and glasses always hang on the head; their reflection records only where the size budget has
    // room for all three stand-ins (0x500000 covers the largest accessories with them).
    std::vector<uint32_t> hang, refl;
    for (const auto& t : phys.type0) {
      CK(t.bone == 1 && (t.oid & 0x7FFu) < geos.size());
      ((t.oid & 0x1000u) ? refl : hang).push_back(t.oid & 0x7FFu);
    }
    CK(hang.size() == 2 && refl.size() <= 2);
    if (base_tpr.size() + 0x500000u <= sin.budget_tpr) CK(refl.size() == 2);
    for (const uint32_t oid : refl) {
      if (oid >= geos.size()) continue;
      for (const auto& me : geos[oid].meshes) CK(ReflectionShaderOk(me));
    }
    // Verify rigid foot accessories are bound in CAT T2 on 0x9003 and 0x9009 so DOA4 renders them.
    {
      uint32_t t2_off = 0;
      for (const auto& [ty, off] : tp::CatDir(out.cat)) {
        if (ty == 2u) t2_off = off;
      }
      const auto [groups, _] = tp::ParseT2(out.cat, t2_off);
      CK(!groups.empty());
      bool has_foot_l = false, has_foot_r = false;
      const uint32_t foot_oid0 = hang.size() == 2 ? hang[1] + 1u : 0u;  // hat, eyes, feet
      const uint32_t foot_oid1 = foot_oid0 + 1u;
      for (const auto& [ch, oid] : groups[0].items) {
        if (ch == 0x9003u && (oid == foot_oid0 || oid == foot_oid1)) has_foot_l = true;
        if (ch == 0x9009u && (oid == foot_oid0 || oid == foot_oid1)) has_foot_r = true;
      }
      CK(has_foot_l && has_foot_r);
    }
    // Verify Tina's +8 PrepHeadPhysics uses existing slack (shift == 0) and rigid hair emits T2 0x9001.
    if (std::strcmp(scase.girl, "vtn") == 0) {
      const auto base_phys = ParseCatPhys(base_cat);
      CK(!base_phys.raw_entries.empty() && phys.raw_entries.size() == base_phys.raw_entries.size() + phys.type0.size());
      if (!base_phys.raw_entries.empty() && !phys.raw_entries.empty()) {
        CK(phys.raw_entries[0].second == base_phys.raw_entries[0].second);  // shift == 0!
      }
      acc::SpliceInput tina_rigid = sin;
      tina_rigid.chunks = {&hair_chunk, nullptr, &feet_chunk};
      const auto tina_rigid_out = acc::SpliceCostume(tina_rigid);
      uint32_t t2_off = 0;
      for (const auto& [ty, off] : tp::CatDir(tina_rigid_out.cat)) {
        if (ty == 2u) t2_off = off;
      }
      const auto [groups, _] = tp::ParseT2(tina_rigid_out.cat, t2_off);
      int c9001 = 0, c9003 = 0, c9009 = 0;
      for (const auto& [ch, oid] : groups[0].items) {
        if (ch == 0x9001u) ++c9001;
        if (ch == 0x9003u) ++c9003;
        if (ch == 0x9009u) ++c9009;
      }
      CK(c9001 >= 2 && c9003 >= 2 && c9009 >= 2);
    }
    VerifyMergedCatCommon(out.cat, 0x4D505600u, false, be::Reader(base_cat).U32(20) != 0);
    if (scase.sub && std::strcmp(scase.sub, "vle_sk_h") == 0) {
      const be::Reader brd_base(base_cat);
      const be::Reader brd_out(out.cat);
      const uint32_t b_d8 = brd_base.U32(8), b_dc = brd_base.U32(12), b_d14 = brd_base.U32(20);
      const uint32_t o_d8 = brd_out.U32(8), o_dc = brd_out.U32(12), o_d14 = brd_out.U32(20);
      CK(b_d8 > b_d14 && b_d14 > b_dc);
      CK(o_d8 > o_d14 && o_d14 > o_dc);
      CK((o_d14 - o_dc) == (b_d14 - b_dc));
    }

    std::printf(
        "real_splice [%s %s]: base_tpr=%zu -> out_tpr=%zu (0x%zx <= 0x%llx), cat=%zu -> %zu, type0=%u, sha1=%s\n",
        scase.girl, tpr_path.filename().string().c_str(), base_tpr.size(), out.tpr.size(), out.tpr.size(),
        static_cast<unsigned long long>(sin.budget_tpr), base_cat.size(), out.cat.size(),
        unsigned(out.knockoff_blocks_emitted), gf::Sha1Hex(out.tpr.data(), out.tpr.size()).c_str());
  }
}

void TestMaterialOverrideSentinel() {
  // Real DOA4/DOAX2 mesh layout: 0x80-byte mesh header (stage_off=0xC0 at +0x1C, mat_off=0x80 at +0x20),
  // 0x40-byte material block at +0x80 (c0, c1, c2=(1,1,1,0), spec=50.0, key=0 at +0x34), 1 stage at +0xC0.
  auto make_mat_mesh = [](uint32_t tx, uint32_t init_key) {
    be::Writer mw;
    mw.U32(0u);
    mw.U32(0u);
    mw.U32(0u);
    mw.U32(0u);
    mw.U32(0u);
    mw.U32(3u);      // +0x14 index_count
    mw.U32(1u);      // +0x18 stage_count
    mw.U32(0xC0u);   // +0x1C stage_off
    mw.U32(0x80u);   // +0x20 mat_off
    mw.Zeros(0x0Cu); // +0x24..+0x2F
    mw.U32(0x20u);   // +0x30 shader (drawable by the game's reflection passes)
    mw.Zeros(0x4Cu); // +0x34..+0x7F
    // Material block at +0x80 (0x40 bytes):
    mw.F32(1.0f); mw.F32(1.0f); mw.F32(1.0f); mw.F32(0.0f);  // c0
    mw.F32(0.5f); mw.F32(0.5f); mw.F32(0.5f); mw.F32(0.0f);  // c1
    mw.F32(1.0f); mw.F32(1.0f); mw.F32(1.0f); mw.F32(0.0f);  // c2 (collides with 0x00FFFFFF if key==0)
    mw.F32(50.0f);                                           // +0x30 spec_power
    mw.U32(init_key);                                        // +0x34 material override key
    mw.U32(0u); mw.U32(0u);
    // Stage 0 at +0xC0 (0x40 bytes):
    mw.U32(0u); mw.U32(0u); mw.U32(tx); mw.Zeros(0x34u);
    return mw.Take();
  };

  auto base = BuildSyntheticBaseSuit(true, BasePhysKind::kNone, false);
  // Replace base obj 0 mesh with a material-block mesh (key=0) so we verify base is NOT modified.
  {
    tp::Xpr bx = tp::Xpr::Parse(base.tpr);
    const size_t gi = bx.OfType(tp::MakeFourcc("USER"))[1];
    auto geos = tp::ParseMdlGeo(bx.res[gi].blob);
    geos[0].meshes[0] = make_mat_mesh(0u, 0u);
    bx.res[gi].blob = tp::BuildMdlGeo(geos);
    base.tpr = bx.Build(1);
  }
  auto acc = MakeSyntheticAccChunk(acc::Category::kHead, false, {{0.0f, 0.0f, 0.0f}, {0.01f, 0.0f, 0.0f}, {0.0f, 0.01f, 0.0f}},
                                   false);
  acc.geos[0].meshes[0] = make_mat_mesh(0u, 0u);

  acc::SpliceInput in;
  in.base_tpr = base.tpr;
  in.base_cat = base.cat;
  in.character = 0x5;  // Kasumi
  in.budget_tpr = 0x1000000u;
  in.budget_cat = 0x1000000u;
  in.chunks = {&acc, nullptr, nullptr};
  const auto out = acc::SpliceCostume(in);

  const tp::Xpr ox = tp::Xpr::Parse(out.tpr);
  const auto ogeos = tp::ParseMdlGeo(ox.res[ox.OfType(tp::MakeFourcc("USER"))[1]].blob);
  CK(ogeos.size() == 3u);
  // Base obj 0 mesh untouched (mat+0x34 remains 0).
  {
    const be::Reader mr(ogeos[0].meshes[0]);
    const uint32_t moff = mr.U32(0x20);
    CK(moff == 0x80u);
    CK(mr.U32(static_cast<int64_t>(moff) + 0x34) == 0u);
  }
  // Spliced accessory obj 2 mesh stamped with 0xFFACC001u sentinel, c2 and spec preserved.
  {
    const be::Reader mr(ogeos[2].meshes[0]);
    const uint32_t moff = mr.U32(0x20);
    CK(moff == 0x80u);
    CK(mr.U32(static_cast<int64_t>(moff) + 0x34) == 0xFFACC001u);
    CK(Near(mr.F32(static_cast<int64_t>(moff) + 0x20), 1.0f));
    CK(Near(mr.F32(static_cast<int64_t>(moff) + 0x30), 50.0f));
  }

  // Verify T2 marker(2) reflection mirroring (and that marker(4) shadows stay untouched).
  {
    // Inject marker(2) and marker(4) groups into base.cat's T2 and re-splice.
    uint32_t base_t2_off = 0;
    for (const auto& [ty, off] : tp::CatDir(base.cat)) {
      if (ty == 2u) base_t2_off = off;
    }
    auto [bg, _end] = tp::ParseT2(base.cat, base_t2_off);
    bg.push_back(tp::T2Group{tp::T2Group::Kind::kMarker, 4u, {{0x9000u, 0u}}});
    bg.push_back(tp::T2Group{tp::T2Group::Kind::kMarker, 2u, {{0x9000u, 0u}}});
    tp::Bytes nt2;
    for (const auto& g : bg) {
      const auto gb = tp::T2Bytes(g);
      nt2.insert(nt2.end(), gb.begin(), gb.end());
    }
    nt2.push_back(0u);
    const be::Reader brd(base.cat);
    const uint32_t old_d4 = brd.U32(4);
    be::Writer cw;
    cw.Bytes(std::array<uint8_t, 4>{'C', 'A', 'T', 0});
    cw.Zeros(20u);
    cw.Bytes(std::span<const uint8_t>(base.cat).subspan(24u, old_d4 - 24u));
    const uint32_t nt2_off = static_cast<uint32_t>(cw.size());
    cw.Bytes(nt2);
    while (cw.size() % 16u != 0u) cw.U8(0u);
    const uint32_t nd4 = static_cast<uint32_t>(cw.size());
    uint32_t scan = old_d4;
    while (scan + 8u <= base.cat.size() && brd.U32(scan) != 0u) {
      cw.U32(brd.U32(scan));
      cw.U32((base.cat[scan + 2] == 2u) ? nt2_off : brd.U32(static_cast<int64_t>(scan) + 4));
      scan += 8u;
    }
    cw.Zeros(8u);
    while (cw.size() % 16u != 0u) cw.U8(0u);
    auto mcat = cw.Take();
    be::PackIntoU32(mcat, 4, nd4);

    acc::SpliceInput in2 = in;
    in2.base_cat = mcat;
    const auto out2 = acc::SpliceCostume(in2);
    uint32_t o2_t2 = 0;
    for (const auto& [ty, off] : tp::CatDir(out2.cat)) {
      if (ty == 2u) o2_t2 = off;
    }
    const auto [og2, _end2] = tp::ParseT2(out2.cat, o2_t2);
    bool saw_m2_acc = false, saw_m4_acc = false;
    for (const auto& g : og2) {
      if (g.kind == tp::T2Group::Kind::kMarker && g.value == 2u) {
        for (const auto& [ch, oid] : g.items) {
          if (ch == 0x9001u && oid == 2u) saw_m2_acc = true;
        }
      }
      if (g.kind == tp::T2Group::Kind::kMarker && g.value == 4u) {
        for (const auto& [ch, oid] : g.items) {
          if (oid == 2u) saw_m4_acc = true;
        }
      }
    }
    CK(saw_m2_acc);
    CK(!saw_m4_acc);
  }
}

acc::AccChunkData MakeRealLayoutChunk(acc::Category cat, bool knockoff, uint32_t first, uint32_t nobj);

void TestZeroPowerShader34Guard() {
  const auto base = BuildSyntheticBaseSuit(true, BasePhysKind::kNone, false);
  auto make_sh34_mesh = [](float spec_rgb, float spec_power, uint32_t st0_kind, uint32_t st1_kind) {
    be::Writer mw;
    mw.U32(0); mw.U32(0); mw.U32(0); mw.U32(0); mw.U32(0); mw.U32(3);
    mw.U32(3u);      // w6 = nst
    mw.U32(0xD0u);   // w7
    mw.U32(0x80u);   // w8 = mat_off
    mw.U32(0xC0u);   // w9
    mw.U32(0); mw.U32(0);
    mw.U32(0x34u);   // w12 = shader 0x34
    mw.U32(1);
    mw.Zeros(0x48);  // pad to 0x80
    mw.F32(1.0f); mw.F32(1.0f); mw.F32(1.0f); mw.F32(0.0f);
    mw.F32(0.5f); mw.F32(0.5f); mw.F32(0.5f); mw.F32(0.0f);
    mw.F32(spec_rgb); mw.F32(spec_rgb); mw.F32(spec_rgb); mw.F32(0.0f);
    mw.F32(spec_power); mw.U32(0u); mw.U32(0u); mw.U32(0u);
    mw.Zeros(0x10);  // pad to 0xD0
    mw.U32(0); mw.U32(st0_kind); mw.U32(0); mw.Zeros(0x34);
    mw.U32(1); mw.U32(st1_kind); mw.U32(0); mw.Zeros(0x34);
    mw.U32(2); mw.U32(6u); mw.U32(0); mw.Zeros(0x34);
    return mw.Take();
  };

  auto shoe = MakeRealLayoutChunk(acc::Category::kFeet, false, 0x34u, 1u);
  shoe.geos[0].meshes = {
      make_sh34_mesh(1.0f, 0.0f, 0u, 0u),   // bad power 0 -> must be sanitized
      make_sh34_mesh(0.8f, 30.0f, 1u, 1u),  // valid power 30 -> must be preserved
  };
  const auto out = acc::SpliceCostume({5, base.tpr, base.cat, 0x1600000u, 0x400000u, {nullptr, nullptr, &shoe}, {}});
  const auto x = tp::Xpr::Parse(out.tpr);
  const auto geos = tp::ParseMdlGeo(x.res[x.OfType(tp::MakeFourcc("USER"))[1]].blob);
  CK(geos.size() == 4u && geos[2].meshes.size() == 2u);  // 2 base + shoe + its reflection object
  if (geos.size() == 4u && geos[2].meshes.size() == 2u) {
    const auto& m0 = geos[2].meshes[0];
    const be::Reader r0(m0);
    CK(r0.F32(0x80 + 0x20) == 0.0f && r0.F32(0x80 + 0x24) == 0.0f && r0.F32(0x80 + 0x28) == 0.0f);
    CK(r0.F32(0x80 + 0x30) == 50.0f);
    CK(r0.U32(0x80 + 0x34) == 0xFFACC001u);
    const auto st0 = tp::MeshTextures(m0);
    CK(st0.size() == 3u && st0[0].kind == 1u && st0[1].kind == 1u && st0[2].kind == 6u);

    const auto& m1 = geos[2].meshes[1];
    const be::Reader r1(m1);
    CK(Near(r1.F32(0x80 + 0x20), 0.8f) && Near(r1.F32(0x80 + 0x30), 30.0f));
    CK(r1.U32(0x80 + 0x34) == 0xFFACC001u);
  }
}

void TestEyesBlendedLensZWriteOffFlag() {
  const auto base = BuildSyntheticBaseSuit(false, BasePhysKind::kNone, false);

  auto make_mesh_info = [](uint32_t pass_mask, uint32_t prepass_flag) {
    be::Writer w;
    w.U32(0u);            // +0x00
    w.U32(0u);            // +0x04
    w.U32(pass_mask);     // +0x08 (8 = blended list, 0 = opaque)
    w.U32(0u);            // +0x0C
    w.U32(prepass_flag);  // +0x10 (1 = also draw in Z-write-off pre-pass)
    w.Zeros(0x0C);
    return w.Take();
  };

  auto eyes = MakeSyntheticAccChunk(acc::Category::kEyes, true,
                                    {{-0.06f, -0.02f, -0.04f}, {0.06f, 0.02f, 0.04f}, {0.0f, 0.0f, 0.0f}}, false);
  eyes.infos[0].words[8] = 0u;
  eyes.infos[0].infos = {
      make_mesh_info(0u, 0u),  // opaque frame -> must stay 0
      make_mesh_info(8u, 0u),  // flagless blended lens -> must become 1
  };

  auto feet = MakeSyntheticAccChunk(acc::Category::kFeet, false,
                                    {{-0.05f, -0.05f, -0.05f}, {0.05f, 0.05f, 0.05f}, {0.0f, 0.0f, 0.0f}}, false);
  feet.infos[0].words[8] = 0u;
  feet.infos[0].infos = {make_mesh_info(8u, 0u)};  // non-EYES blended mesh -> must stay 0

  const auto out = acc::SpliceCostume({12, base.tpr, base.cat, 0x1600000u, 0x400000u, {nullptr, &eyes, &feet}, {}});
  const auto x = tp::Xpr::Parse(out.tpr);
  const auto infos = tp::ParseMdlInfo(x.res[x.OfType(tp::MakeFourcc("USER"))[2]].blob);
  CK(infos.size() == 4u);
  if (infos.size() == 4u) {
    // Object 2 = EYES: word 8 set to 1, opaque mesh[0] stays 0, blended lens mesh[1] set to 1.
    const auto& ei = infos[2];
    CK(ei.words.size() > 8u && ei.words[8] == 1u);
    CK(ei.infos.size() == 2u);
    if (ei.infos.size() == 2u) {
      CK(be::Reader(ei.infos[0]).U32(0x10) == 0u);
      CK(be::Reader(ei.infos[1]).U32(0x10) == 1u);
    }
    // Object 3 = FEET: untouched (word 8 == 0, mesh[0] +0x10 == 0).
    const auto& fi = infos[3];
    CK(fi.words.size() > 8u && fi.words[8] == 0u);
    CK(fi.infos.size() == 1u && be::Reader(fi.infos[0]).U32(0x10) == 0u);
  }
}

// The game's glass/water passes have a vertex shader for mesh shaders 1, 0xC and 0x20 only
// (sub_82474818, choosing by mesh +0x30); any other shader draws with none and blackens the
// whole reflection picture around the fighter.
bool ReflectionShaderOk(const tp::Bytes& m) {
  const uint32_t sh = be::Reader(m).U32(0x30);
  return sh == 0x1u || sh == 0xCu || sh == 0x20u;
}

struct T2Oids {
  std::vector<std::pair<uint32_t, uint32_t>> main, glass, shadow;  // (channel, oid)
};

T2Oids ReadT2Oids(std::span<const uint8_t> cat) {
  T2Oids out;
  for (const auto& [ty, off] : tp::CatDir(cat)) {
    if (ty != 2u) continue;
    const auto [groups, _] = tp::ParseT2(cat, off);
    for (const auto& g : groups) {
      auto& dst = g.kind == tp::T2Group::Kind::kMain ? out.main : g.value == 2u ? out.glass : out.shadow;
      for (const auto& [ch, oid] : g.items) dst.emplace_back(ch, oid);
    }
  }
  return out;
}

// Adds marker(4) (ground shadow) and marker(2) (glass/water) T2 groups to a synthetic base .cat.
std::vector<uint8_t> WithReflectionGroups(const std::vector<uint8_t>& cat) {
  uint32_t t2_off = 0;
  for (const auto& [ty, off] : tp::CatDir(cat)) {
    if (ty == 2u) t2_off = off;
  }
  auto [groups, _] = tp::ParseT2(cat, t2_off);
  groups.push_back(tp::T2Group{tp::T2Group::Kind::kMarker, 4u, {{0x9000u, 0u}}});
  groups.push_back(tp::T2Group{tp::T2Group::Kind::kMarker, 2u, {{0x9000u, 0u}}});
  const be::Reader rd(cat);
  const uint32_t d4 = rd.U32(4);
  be::Writer cw;
  cw.Bytes(std::span<const uint8_t>(cat).subspan(0u, d4));
  const uint32_t nt2 = static_cast<uint32_t>(cw.size());
  for (const auto& g : groups) cw.Bytes(tp::T2Bytes(g));
  cw.U8(0u);
  while (cw.size() % 16u != 0u) cw.U8(0u);
  const uint32_t nd4 = static_cast<uint32_t>(cw.size());
  for (uint32_t p = d4; p + 8u <= cat.size() && rd.U32(p) != 0u; p += 8u) {
    cw.U32(rd.U32(p));
    cw.U32(cat[p + 2u] == 2u ? nt2 : rd.U32(static_cast<int64_t>(p) + 4));
  }
  cw.Zeros(8u);
  while (cw.size() % 16u != 0u) cw.U8(0u);
  auto out = cw.Take();
  be::PackIntoU32(out, 4u, nd4);
  return out;
}

// Real-layout mesh: 0x80 header, 0x40 material block, (0x34 only) 0x10 extra block, stages.
tp::Bytes MakeRealMesh(uint32_t shader, uint32_t index, uint32_t decl, uint32_t istart, uint32_t icount) {
  const bool sh34 = shader == 0x34u;
  const uint32_t nst = sh34 ? 3u : 2u;
  be::Writer mw;
  for (uint32_t w : {index, 0u, decl, 0u, istart, icount, nst, sh34 ? 0xD0u : 0xC0u, 0x80u, sh34 ? 0xC0u : 0u, 0u, 0u,
                     shader, 1u, 0u, 0xFFFFFFFFu}) {
    mw.U32(w);
  }
  // +0x40: render states (alpha blend, blend factors, alpha test with ref 0xC0, z write, cull mode).
  for (uint32_t w : {0u, 0u, 0u, 0u, 1u, 6u, 7u, 0u, 1u, 0xC0u, 1u, 0u, 2u, 0u, 0u, 0u}) mw.U32(w);
  for (float f : {1.0f, 1.0f, 1.0f, 0.0f, 0.5f, 0.5f, 0.5f, 0.0f, 0.25f, 0.25f, 0.25f, 0.0f, 200.0f}) mw.F32(f);
  mw.Zeros(12u);
  if (sh34) {
    mw.U32(0u);
    mw.F32(1.0f);
    mw.Zeros(8u);
  }
  auto stage = [&](uint32_t k, uint32_t usage, uint32_t tex) {
    mw.U32(k);
    mw.U32(usage);
    mw.U32(tex);
    mw.Zeros(0x18u);
    mw.F32(-1.5f);  // +0x24 mip bias
    mw.Zeros(0x18u);
  };
  if (sh34) {
    stage(0u, 1u, 1u);  // colour
    stage(1u, 1u, 0u);  // specular
    stage(2u, 6u, 0u);  // normal map
  } else {
    stage(0u, 0u, 0u);
    stage(1u, 1u, 0xFFFFFFFFu);
  }
  return mw.Take();
}

// `nobj` objects, each with a stride-60 mesh (shader `first`) and a stride-32 0x20 mesh, 2 textures.
acc::AccChunkData MakeRealLayoutChunk(acc::Category cat, bool knockoff, uint32_t first, uint32_t nobj) {
  acc::AccChunkData d;
  d.category = cat;
  d.knockoff_eligible = knockoff;
  d.tex_data.assign(0x2000u, 0x77u);
  d.textures.push_back({tp::MakeFourcc("TX2D"), MakeDoa4TexDesc(64, 64, 18, 0u, 0)});
  d.textures.push_back({tp::MakeFourcc("TX2D"), MakeDoa4TexDesc(64, 64, 18, 0x1000u, 0)});
  auto add_buf = [&](bool vb, const tp::Bytes& bytes) {
    const uint32_t off = static_cast<uint32_t>(d.geo_data.size());
    d.geo_data.insert(d.geo_data.end(), bytes.begin(), bytes.end());
    while (d.geo_data.size() % 0x1000u != 0u) d.geo_data.push_back(0u);
    (vb ? d.vbufs : d.ibufs)
        .push_back({tp::MakeFourcc(vb ? "VBUF" : "IBUF"), MakeBufDesc(vb, off, static_cast<uint32_t>(bytes.size()))});
  };
  const std::vector<double> ident{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  for (uint32_t o = 0; o < nobj; ++o) {
    tp::ObjGeo og;
    be::Writer pw;
    for (uint32_t w : {0x00020000u, o, 0u, 0u}) pw.U32(w);
    og.pre = pw.Take();
    for (uint32_t k = 0; k < 2u; ++k) {
      const uint32_t stride = k == 0u ? 60u : 32u;
      const uint32_t nverts = 4u + k + 2u * o;
      be::Writer vw, iw;
      for (uint32_t v = 0; v < nverts; ++v) {
        vw.F32(0.01f * float(v) + 0.1f * float(o));
        vw.F32(0.02f * float(v * v));
        vw.F32(k == 0u ? 0.03f : -0.03f);
        for (float f : {0.0f, 1.0f, 0.0f}) vw.F32(f);
        vw.F32(0.125f * float(v));
        vw.F32(0.5f);
        if (k == 0u) {
          vw.Zeros(16u);
          for (float f : {1.0f, 0.0f, 0.0f}) vw.F32(f);
        }
        iw.U16(static_cast<uint16_t>(v));
      }
      add_buf(true, vw.Take());
      add_buf(false, iw.Take());
      tp::Decl dc;
      dc.head = {0, 1, 2u * o + k, nverts, 0, nverts, k == 0u ? 3u : 1u, 0, 0, 0, 0, 0};
      dc.elems = {{0, 0, 0x2A23B9u, 0, 0, 0, 0}, {0, 12, 0x2A23B9u, 0, 3, 0, 0}, {0, 24, 0x2C23A5u, 0, 5, 0, 0}};
      if (k == 0u) {
        dc.elems.push_back({0, 32, 0x2C23A5u, 0, 5, 1, 0});
        dc.elems.push_back({0, 40, 0x2C23A5u, 0, 5, 2, 0});
        dc.elems.push_back({0, 48, 0x2A23B9u, 0, 6, 0, 0});
      }
      dc.elems.push_back({0xFF, 0, 0xFFFFFFFFu, 0, 0, 0, 0});
      be::Writer tw;
      for (uint32_t w : {2u * o + k, stride, 0u, 0u}) tw.U32(w);
      dc.tails = {tw.Take()};
      og.decls.push_back(std::move(dc));
      og.meshes.push_back(MakeRealMesh(k == 0u ? first : 0x20u, k, k, k, nverts - k));
    }
    d.geos.push_back(std::move(og));
    tp::ObjInfo oi = MakeObjInfo(o);
    oi.infos.push_back(oi.infos[0]);
    d.infos.push_back(std::move(oi));
    d.hie_nodes.push_back(tp::Node::FromFloats(ident, static_cast<int32_t>(o), -1, {}));
    d.attach_bones.push_back(cat != acc::Category::kFeet ? 1u : o == 0u ? 3u : 9u);
  }
  return d;
}

struct SplicedModel {
  tp::Xpr xpr;
  std::vector<tp::ObjGeo> geos;
  std::vector<tp::ObjInfo> infos;
  std::vector<tp::Node> hie;
};

SplicedModel ParseSpliced(std::span<const uint8_t> tpr) {
  SplicedModel m{tp::Xpr::Parse(tpr), {}, {}, {}};
  const auto u = m.xpr.OfType(tp::MakeFourcc("USER"));
  m.geos = tp::ParseMdlGeo(m.xpr.res[u[1]].blob);
  m.infos = tp::ParseMdlInfo(m.xpr.res[u[2]].blob);
  m.hie = tp::ParseHie(m.xpr.res[u[3]].blob);
  return m;
}

// `refl` is the reflection object of `main`: same shape on screen, only drawable shaders.
void CheckReflectionObject(const SplicedModel& m, uint32_t main, uint32_t refl) {
  CK(main < m.geos.size() && refl < m.geos.size() && main != refl);
  if (main >= m.geos.size() || refl >= m.geos.size()) return;
  const tp::ObjGeo& a = m.geos[main];
  const tp::ObjGeo& b = m.geos[refl];
  CK(b.NodeIndex() == refl && m.infos[refl].words[1] == refl);
  CK(m.infos[refl].bounds == m.infos[main].bounds);
  CK(m.infos[refl].infos.size() == b.meshes.size());
  CK(b.meshes.size() == a.meshes.size() && b.decls.size() == a.decls.size());
  if (b.meshes.size() != a.meshes.size()) return;
  CK(ReadObjVerts(m.xpr, a) == ReadObjVerts(m.xpr, b));

  const auto vbs = m.xpr.OfType(tp::MakeFourcc("VBUF"));
  const auto ibs = m.xpr.OfType(tp::MakeFourcc("IBUF"));
  for (size_t i = 0; i < a.meshes.size(); ++i) {
    const auto wa = tp::MeshWords(a.meshes[i]);
    const auto wb = tp::MeshWords(b.meshes[i]);
    CK(ReflectionShaderOk(b.meshes[i]));
    CK(wb[0] == wa[0] && wb[4] == wa[4] && wb[5] == wa[5]);  // mesh index, index start and count
    for (size_t w = 13; w < 32; ++w) CK(wb[w] == wa[w]);      // render states (blend, alpha test, cull)
    CK(wa[8] == 0x80u && wb[8] == 0x80u);
    for (size_t w = 0x20; w < 0x30; ++w) CK(wb[w] == wa[w]);  // material block
    CK(wb[2] < b.decls.size() && wa[2] < a.decls.size());
    if (wb[2] >= b.decls.size() || wa[2] >= a.decls.size()) return;
    const tp::Decl& da = a.decls[wa[2]];
    const tp::Decl& db = b.decls[wb[2]];
    CK(db.head[5] == da.head[5] && db.head[3] == da.head[3]);
    // A buffer record of its own: no shipped model binds one to two declarations.
    CK(db.Vb() != da.Vb() && db.head[2] != da.head[2]);
    const auto [va, va_sz] = tp::BufSpan(m.xpr.res[vbs[da.Vb()]].blob);
    const auto [vb, vb_sz] = tp::BufSpan(m.xpr.res[vbs[db.Vb()]].blob);
    if (da.Stride() == db.Stride()) {
      CK(va == vb && va_sz == vb_sz);
    } else {
      // The reflection shaders read fixed-size vertices: 32 bytes for 0x20, whatever the declaration
      // says. A 60-byte buffer there shows the accessory as a blob metres wide.
      CK(vb_sz == db.head[5] * 32u && uint64_t(vb) + vb_sz <= m.xpr.data.size());
      CK(va + va_sz <= vb || vb + vb_sz <= va);
      if (uint64_t(vb) + vb_sz > m.xpr.data.size()) return;
      bool same = true;  // position, normal and first texture coordinates lead both layouts
      for (uint32_t v = 0; v < db.head[5]; ++v) {
        same = same && std::memcmp(m.xpr.data.data() + va + size_t(v) * da.Stride(),
                                   m.xpr.data.data() + vb + size_t(v) * 32u, 32u) == 0;
      }
      CK(same);
    }
    CK(db.Stride() == (be::Reader(b.meshes[i]).U32(0x30) == 0xCu ? 40u : 32u));
    CK(tp::BufSpan(m.xpr.res[ibs[db.head[2]]].blob) == tp::BufSpan(m.xpr.res[ibs[da.head[2]]].blob));

    const auto ta = tp::MeshTextures(a.meshes[i]);
    const auto tb = tp::MeshTextures(b.meshes[i]);
    if (ReflectionShaderOk(a.meshes[i])) {
      CK(b.meshes[i] == a.meshes[i]);
      continue;
    }
    // The layout every retail reflection mesh has: shader 0x20, colour in stage 0, empty stage 1,
    // POS / NRM / TEX0 with one texture coordinate set (+0x18 picks the shader's constants).
    CK(wb[12] == 0x20u && b.meshes[i].size() == 0x140u && wb[7] == 0xC0u && wb[9] == 0u);
    CK(tb.size() == 2u && tb[0].stage == 0u && tb[0].kind == 0u && tb[0].texture == ta[0].texture);
    CK(tb.size() == 2u && tb[1].stage == 1u && tb[1].kind == 1u && tb[1].texture == 0xFFFFFFFFu);
    CK(db.head[6] == 1u && db.elems.size() == 4u);
    if (db.elems.size() == 4u) {
      CK(db.elems[0].e == 0u && db.elems[0].b == 0u);
      CK(db.elems[1].e == 3u && db.elems[1].b == 12u);
      CK(db.elems[2].e == 5u && db.elems[2].f == 0u && db.elems[2].b == 24u);
      CK(db.elems[3].a == 0xFFu);
    }
  }
}

void TestReflectionObjectForUndrawableShaders() {
  const auto base = BuildSyntheticBaseSuit(true, BasePhysKind::kNone, false);
  const auto cat = WithReflectionGroups(base.cat);
  auto splice = [&](const acc::AccChunkData* head, const acc::AccChunkData* eyes, const acc::AccChunkData* feet) {
    return acc::SpliceCostume({10u, base.tpr, cat, 0x1600000u, 0x400000u, {head, eyes, feet}, {}});
  };
  using Items = std::vector<std::pair<uint32_t, uint32_t>>;

  // 1. Rigid head flower with a 0x34 mesh (the pink rose): main list keeps the full object, glass and
  //    water get the converted one, the ground shadow list gets neither.
  for (uint32_t shader : {0x34u, 0x2u}) {
    const auto rose = MakeRealLayoutChunk(acc::Category::kHead, false, shader, 1u);
    const auto out = splice(&rose, nullptr, nullptr);
    const auto m = ParseSpliced(out.tpr);
    CK(m.geos.size() == 4u && m.infos.size() == 4u && m.hie.size() == 4u);
    const auto t2 = ReadT2Oids(out.cat);
    CK((t2.glass == Items{{0x9000u, 0u}, {0x9001u, 3u}}));
    CK((t2.shadow == Items{{0x9000u, 0u}}));
    CK(!t2.main.empty() && t2.main.back() == std::make_pair(0x9001u, 2u));
    if (m.geos.size() == 4u) {
      CK(be::Reader(m.geos[2].meshes[0]).U32(0x30) == shader);
      CheckReflectionObject(m, 2u, 3u);
    }
  }

  // 2. Every mesh already drawable: one object serves both, nothing is added.
  for (uint32_t shader : {0x20u, 0xCu, 0x1u}) {
    const auto fly = MakeRealLayoutChunk(acc::Category::kHead, false, shader, 1u);
    const auto out = splice(&fly, nullptr, nullptr);
    CK(ParseSpliced(out.tpr).geos.size() == 3u);
    CK((ReadT2Oids(out.cat).glass == Items{{0x9000u, 0u}, {0x9001u, 2u}}));
  }

  // 3. All three slots at once: knock-off glasses use the pair of type-0 records, each foot keeps its
  //    own bone and its own buffers. Main objects keep their numbers; reflection objects follow.
  {
    const auto rose = MakeRealLayoutChunk(acc::Category::kHead, false, 0x34u, 1u);
    const auto eyes = MakeRealLayoutChunk(acc::Category::kEyes, true, 0x34u, 1u);
    const auto feet = MakeRealLayoutChunk(acc::Category::kFeet, false, 0x34u, 2u);
    const auto out = splice(&rose, &eyes, &feet);
    const auto m = ParseSpliced(out.tpr);
    CK(m.geos.size() == 10u && m.infos.size() == 10u && m.hie.size() == 10u);
    const auto t2 = ReadT2Oids(out.cat);
    CK((t2.glass == Items{{0x9000u, 0u}, {0x9001u, 6u}, {0x9003u, 8u}, {0x9009u, 9u}}));
    const auto phys = ParseCatPhys(out.cat);
    CK(phys.type0.size() == 2u);
    if (phys.type0.size() == 2u) {
      CK(phys.type0[0].oid == 3u && phys.type0[1].oid == (0x1000u | 7u));
      CK(phys.type0[0].pivot == phys.type0[1].pivot && phys.type0[0].bone == phys.type0[1].bone);
    }
    if (m.geos.size() == 10u) {
      for (uint32_t i = 0; i < 4u; ++i) CheckReflectionObject(m, 2u + i, 6u + i);
      const auto vb = m.xpr.OfType(tp::MakeFourcc("VBUF")).size();
      const auto ib = m.xpr.OfType(tp::MakeFourcc("IBUF")).size();
      const be::Reader u0(m.xpr.res[m.xpr.OfType(tp::MakeFourcc("USER"))[0]].blob);
      CK(u0.U32(16) == vb && u0.U32(24) == ib);
    }
  }

  // 4. A stand-in that does not fit the character's size budget is left out: the accessories stay on the
  //    fighter, a smaller one still reflects, and a pair of shoes is left out as a pair.
  {
    auto grow = [](acc::AccChunkData c) {  // 0x4000 vertices per object: 0x80000 bytes each as 32-byte ones
      for (auto& g : c.geos) {
        tp::Decl& dc = g.decls[0];
        dc.head[5] = 0x4000u;
        const uint32_t off = static_cast<uint32_t>(c.geo_data.size());
        c.geo_data.resize(c.geo_data.size() + 0x4000u * 60u + 0x1000u, 0u);
        c.vbufs[dc.Vb()].blob = MakeBufDesc(true, off, 0x4000u * 60u);
      }
      return c;
    };
    const auto rose = MakeRealLayoutChunk(acc::Category::kHead, false, 0x34u, 1u);
    const auto eyes = grow(MakeRealLayoutChunk(acc::Category::kEyes, true, 0x34u, 1u));
    const auto feet = grow(MakeRealLayoutChunk(acc::Category::kFeet, false, 0x34u, 2u));
    const auto full = splice(&rose, &eyes, &feet);
    CK(ParseCatPhys(full.cat).type0.size() == 2u && ReadT2Oids(full.cat).glass.size() == 4u);
    // Room for the glasses' 0x80000 and one shoe's, not for both shoes'.
    const uint64_t budget = full.tpr.size() - 0x40000u;
    const auto out = acc::SpliceCostume({10u, base.tpr, cat, budget, 0x400000u, {&rose, &eyes, &feet}, {}});
    CK(out.tpr.size() <= budget);
    const auto t2 = ReadT2Oids(out.cat);
    CK((t2.glass == Items{{0x9000u, 0u}, {0x9001u, 6u}}));
    CK(t2.main.size() == ReadT2Oids(full.cat).main.size());
    CK(ParseCatPhys(out.cat).type0.size() == 2u);
    // No room for the glasses either: only their main record remains.
    const uint64_t tight = full.tpr.size() - 0x140000u;
    const auto out2 = acc::SpliceCostume({10u, base.tpr, cat, tight, 0x400000u, {&rose, &eyes, &feet}, {}});
    CK(out2.tpr.size() <= tight && out2.knockoff_blocks_emitted == 1u);
    const auto phys = ParseCatPhys(out2.cat);
    CK(phys.type0.size() == 1u && phys.type0[0].oid == 3u);
    CK((ReadT2Oids(out2.cat).glass == Items{{0x9000u, 0u}, {0x9001u, 6u}}));
    CK(ParseSpliced(out2.tpr).geos.size() == 7u);
  }

  // 5. A costume of 255 objects: the flower is object 255, the last number a list can hold, and its stand-in would be 256.
  //    The flower stays on her, without a reflection.
  {
    tp::Xpr x = tp::Xpr::Parse(base.tpr);
    const auto u = x.OfType(tp::MakeFourcc("USER"));
    auto geos = tp::ParseMdlGeo(x.res[u[1]].blob);
    auto infos = tp::ParseMdlInfo(x.res[u[2]].blob);
    auto hie = tp::ParseHie(x.res[u[3]].blob);
    const std::vector<double> ident{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    while (geos.size() < 255u) {
      const uint32_t oid = static_cast<uint32_t>(geos.size());
      geos.push_back(MakeObjGeo(oid, 0, 0, 3, 3, 0, 0xFFFFFFFFu));
      infos.push_back(MakeObjInfo(oid));
      hie.push_back(tp::Node::FromFloats(ident, static_cast<int32_t>(oid), 0, {}));
    }
    x.res[u[1]].blob = tp::BuildMdlGeo(geos);
    x.res[u[2]].blob = tp::BuildMdlInfo(infos);
    x.res[u[3]].blob = tp::BuildHie(hie);
    const auto big = x.Build(1);
    const auto rose = MakeRealLayoutChunk(acc::Category::kHead, false, 0x34u, 1u);
    acc::SpliceOutput out;
    std::string why;
    CK(!ThrowsConvertError(
        [&] { out = acc::SpliceCostume({10u, big, cat, 0x1600000u, 0x400000u, {&rose, nullptr, nullptr}, {}}); }, &why));
    if (!out.tpr.empty()) {
      CK(ParseSpliced(out.tpr).geos.size() == 256u);
      const auto t2 = ReadT2Oids(out.cat);
      CK(t2.main.back() == std::make_pair(0x9001u, 255u));
      CK((t2.glass == Items{{0x9000u, 0u}}));
    }
  }
}

// Every converted accessory, for every girl slot: whatever glass and water draw must be drawable.
void TestRealAccessoriesReflectionShaders() {
  const char* dir = std::getenv("DOA4_ACC_CHUNKS_DIR");
  if (!dir || !dir[0]) {
    ++g_skipped;
    std::printf("real_accessories_reflection: SKIPPED (DOA4_ACC_CHUNKS_DIR unset)\n");
    return;
  }
  const auto base = BuildSyntheticBaseSuit(true, BasePhysKind::kNone, false);
  const auto cat = WithReflectionGroups(base.cat);
  uint32_t chunks = 0, converted = 0;
  for (const auto& ent : fs::directory_iterator(fs::path(dir))) {
    if (ent.path().extension() != ".bin") continue;
    const auto chunk = acc::ParseAccChunk(ReadFileBytes(ent.path()));
    ++chunks;
    bool counted = false;
    for (const uint32_t cid : {1u, 5u, 7u, 10u, 12u, 13u, 15u, 20u, 21u}) {
      const uint8_t ch = static_cast<uint8_t>(cid);
      std::array<const acc::AccChunkData*, 3> slots{};
      slots[static_cast<size_t>(chunk.category)] = &chunk;
      const auto out = acc::SpliceCostume({ch, base.tpr, cat, 0x1600000u, 0x400000u, slots, {}});
      const auto m = ParseSpliced(out.tpr);
      std::vector<uint32_t> refl, mains;
      const auto t2 = ReadT2Oids(out.cat);
      for (size_t i = 1; i < t2.glass.size(); ++i) refl.push_back(t2.glass[i].second);
      for (size_t i = t2.main.size() - refl.size(); i < t2.main.size(); ++i) mains.push_back(t2.main[i].second);
      const auto phys = ParseCatPhys(out.cat);
      for (const auto& t : phys.type0) ((t.oid & 0x1000u) ? refl : mains).push_back(t.oid & 0x7FFu);
      CK(!refl.empty() && refl.size() == mains.size());
      for (size_t i = 0; i < refl.size() && i < mains.size(); ++i) {
        CK(refl[i] < m.geos.size());
        if (refl[i] >= m.geos.size()) continue;
        for (const auto& me : m.geos[refl[i]].meshes) CK(ReflectionShaderOk(me));
        if (refl[i] != mains[i]) {
          CheckReflectionObject(m, mains[i], refl[i]);
          if (!counted) ++converted;
          counted = true;
        }
      }
    }
  }
  std::printf("real_accessories_reflection: %u accessories, %u with a converted reflection object\n", chunks, converted);
  CK(chunks == 94u);
}

}  // namespace

int main() {
  sc::num::FpEnvGuard fp;
  auto run_named = [](const char* name, auto fn) {
    try {
      fn();
    } catch (const std::exception& e) {
      ++g_failures;
      std::fprintf(stderr, "UNCAUGHT EXCEPTION in %s: %s\n", name, e.what());
    }
    std::fflush(stdout);
  };
  run_named("TestNoOpAllNull", TestNoOpAllNull);
  run_named("TestKnockoffDualAndRigidAnklet", TestKnockoffDualAndRigidAnklet);
  run_named("TestNonKnockableHairAndAnklet", TestNonKnockableHairAndAnklet);
  run_named("TestFitTransformAndBounds", TestFitTransformAndBounds);
  run_named("TestErrorsAndBudgets", TestErrorsAndBudgets);
  run_named("TestPatchCatWithSheetPostTailAndMppDelta", TestPatchCatWithSheetPostTailAndMppDelta);
  run_named("TestSharedVbufCopyOnWrite", TestSharedVbufCopyOnWrite);
  run_named("TestGirlSlotAyaneLeifangAndRigidT2AndTinaSlack", TestGirlSlotAyaneLeifangAndRigidT2AndTinaSlack);
  run_named("TestMaterialOverrideSentinel", TestMaterialOverrideSentinel);
  run_named("TestZeroPowerShader34Guard", TestZeroPowerShader34Guard);
  run_named("TestEyesBlendedLensZWriteOffFlag", TestEyesBlendedLensZWriteOffFlag);
  run_named("TestReflectionObjectForUndrawableShaders", TestReflectionObjectForUndrawableShaders);
  run_named("TestRealAccessoriesReflectionShaders", TestRealAccessoriesReflectionShaders);
  run_named("TestRealAssetsReviewFocus3", TestRealAssetsReviewFocus3);

  std::printf("skipped sections: %d\n", g_skipped);
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
