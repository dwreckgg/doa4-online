// Host unit test for DOAX2 accessory converter & 2x texture downscaler (doa4_accconv).
// Tests synthetic DXT1 (opaque + 1-bit alpha), DXT5, 8_8_8_8, <=64x64 passthrough,
// stored mip-1 promotion, non-identity Hie + CAT type-11 preservation, D4AC round-trip,
// malformed/truncated input handling, and (when DOA4_SUITCONV_DISC is set) all 134
// real accessories in itm.afs.

#include "doa4_acc_recipe.h"
#include "doa4_accconv.h"
#include "doa4_suitconv_be.h"
#include "doa4_suitconv_inputs.h"
#include "doa4_suitconv_num.h"
#include "doa4_suitconv_recipe.h"
#include "doa4_suitconv_tpr.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace {

namespace acc = doa4::acc;
namespace sc = doa4::suitconv;
namespace tp = doa4::suitconv::tpr;
namespace be = doa4::suitconv::be;
namespace fs = std::filesystem;

int g_checks = 0;
int g_failures = 0;
int g_skipped = 0;
int g_printed = 0;
constexpr int kPrintCap = 30;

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

bool ThrowsConvertError(const std::function<void()>& fn) {
  try {
    fn();
  } catch (const sc::ConvertError&) {
    return true;
  } catch (...) {
    return false;
  }
  return false;
}

uint32_t TiledElemIdx(uint32_t x, uint32_t y, uint32_t w_elems, uint32_t log_bpp) {
  const uint64_t x64 = x;
  const uint64_t y64 = y;
  const uint64_t aw = (uint64_t(w_elems) + 31ull) & ~31ull;
  const uint64_t macro = ((x64 >> 5) + (y64 >> 5) * (aw >> 5)) << (log_bpp + 7);
  const uint64_t micro = ((x64 & 7ull) + ((y64 & 6ull) << 2)) << log_bpp;
  const uint64_t off = macro + ((micro & ~15ull) << 1) + (micro & 15ull) + ((y64 & 8ull) << (3 + log_bpp)) +
                       ((y64 & 1ull) << 4);
  const uint64_t elem = (((off & ~511ull) << 3) + ((off & 448ull) << 2) + (off & 63ull) + ((y64 & 16ull) << 7) +
                         (((((y64 & 8ull) >> 2) + (x64 >> 3)) & 3ull) << 6)) >>
                        log_bpp;
  return static_cast<uint32_t>(elem);
}

uint16_t Pack565(int r, int g, int b) {
  return static_cast<uint16_t>(((r * 31 / 255) << 11) | ((g * 63 / 255) << 5) | (b * 31 / 255));
}

void Expand565(uint16_t c, int out[3]) {
  out[0] = static_cast<int>((c >> 11) & 31) * 255 / 31;
  out[1] = static_cast<int>((c >> 5) & 63) * 255 / 63;
  out[2] = static_cast<int>(c & 31) * 255 / 31;
}

void Swap16(uint8_t* dst, const uint8_t* src, size_t nbytes) {
  for (size_t i = 0; i < nbytes; i += 2) {
    dst[i] = src[i + 1];
    dst[i + 1] = src[i];
  }
}

void DecodeTiledDxt1BlockAt(std::span<const uint8_t> tiled, uint32_t bx, uint32_t by, uint32_t bw,
                            std::array<uint8_t, 64>& out_rgba) {
  const size_t off = static_cast<size_t>(TiledElemIdx(bx, by, bw, 3)) * 8u;
  uint8_t le[8];
  Swap16(le, tiled.data() + off, 8);
  const uint16_t c0 = static_cast<uint16_t>(le[0] | (le[1] << 8));
  const uint16_t c1 = static_cast<uint16_t>(le[2] | (le[3] << 8));
  const uint32_t bits = uint32_t(le[4]) | (uint32_t(le[5]) << 8) | (uint32_t(le[6]) << 16) | (uint32_t(le[7]) << 24);
  int pal[4][4]{};
  Expand565(c0, pal[0]);
  Expand565(c1, pal[1]);
  pal[0][3] = pal[1][3] = pal[2][3] = 255;
  if (c0 > c1) {
    for (int c = 0; c < 3; ++c) {
      pal[2][c] = (2 * pal[0][c] + pal[1][c]) / 3;
      pal[3][c] = (pal[0][c] + 2 * pal[1][c]) / 3;
    }
    pal[3][3] = 255;
  } else {
    for (int c = 0; c < 3; ++c) {
      pal[2][c] = (pal[0][c] + pal[1][c]) / 2;
      pal[3][c] = 0;
    }
    pal[3][3] = 0;
  }
  for (int k = 0; k < 16; ++k) {
    const uint32_t idx = (bits >> (2 * k)) & 3u;
    for (int c = 0; c < 4; ++c) out_rgba[size_t(k) * 4 + c] = static_cast<uint8_t>(pal[idx][c]);
  }
}

void DecodeTiledDxt5BlockAt(std::span<const uint8_t> tiled, uint32_t bx, uint32_t by, uint32_t bw,
                            std::array<uint8_t, 64>& out_rgba) {
  const size_t off = static_cast<size_t>(TiledElemIdx(bx, by, bw, 4)) * 16u;
  uint8_t le[16];
  Swap16(le, tiled.data() + off, 16);
  const int a0 = le[0], a1 = le[1];
  int apal[8]{a0, a1};
  if (a0 > a1) {
    for (int i = 0; i < 6; ++i) apal[2 + i] = ((6 - i) * a0 + (1 + i) * a1) / 7;
  } else {
    for (int i = 0; i < 4; ++i) apal[2 + i] = ((4 - i) * a0 + (1 + i) * a1) / 5;
    apal[6] = 0;
    apal[7] = 255;
  }
  uint64_t abits = 0;
  for (int i = 0; i < 6; ++i) abits |= uint64_t(le[2 + i]) << (8 * i);

  const uint16_t c0 = static_cast<uint16_t>(le[8] | (le[9] << 8));
  const uint16_t c1 = static_cast<uint16_t>(le[10] | (le[11] << 8));
  const uint32_t cbits =
      uint32_t(le[12]) | (uint32_t(le[13]) << 8) | (uint32_t(le[14]) << 16) | (uint32_t(le[15]) << 24);
  int pal[4][3]{};
  Expand565(c0, pal[0]);
  Expand565(c1, pal[1]);
  for (int c = 0; c < 3; ++c) {
    pal[2][c] = (2 * pal[0][c] + pal[1][c]) / 3;
    pal[3][c] = (pal[0][c] + 2 * pal[1][c]) / 3;
  }
  for (int k = 0; k < 16; ++k) {
    const uint32_t ci = (cbits >> (2 * k)) & 3u;
    const uint32_t ai = static_cast<uint32_t>((abits >> (3 * k)) & 7ull);
    for (int c = 0; c < 3; ++c) out_rgba[size_t(k) * 4 + c] = static_cast<uint8_t>(pal[ci][c]);
    out_rgba[size_t(k) * 4 + 3] = static_cast<uint8_t>(apal[ai]);
  }
}

std::vector<uint8_t> MakeTiledSolidDxt1(uint32_t w, uint32_t h, uint16_t c0, uint16_t c1, uint32_t idx_word) {
  const uint32_t bw = w / 4, bh = h / 4;
  const uint32_t aw = (bw + 31u) & ~31u, ah = (bh + 31u) & ~31u;
  std::vector<uint8_t> out(size_t(aw) * ah * 8u, 0);
  uint8_t le[8] = {
      static_cast<uint8_t>(c0 & 0xFF),
      static_cast<uint8_t>(c0 >> 8),
      static_cast<uint8_t>(c1 & 0xFF),
      static_cast<uint8_t>(c1 >> 8),
      static_cast<uint8_t>(idx_word & 0xFF),
      static_cast<uint8_t>((idx_word >> 8) & 0xFF),
      static_cast<uint8_t>((idx_word >> 16) & 0xFF),
      static_cast<uint8_t>((idx_word >> 24) & 0xFF),
  };
  for (uint32_t by = 0; by < bh; ++by) {
    for (uint32_t bx = 0; bx < bw; ++bx) {
      const size_t off = static_cast<size_t>(TiledElemIdx(bx, by, bw, 3)) * 8u;
      Swap16(out.data() + off, le, 8);
    }
  }
  return out;
}

std::vector<uint8_t> MakeTiledDxt5(uint32_t w, uint32_t h, uint8_t a0, uint8_t a1, uint64_t abits, uint16_t c0,
                                   uint16_t c1, uint32_t cbits) {
  const uint32_t bw = w / 4, bh = h / 4;
  const uint32_t aw = (bw + 31u) & ~31u, ah = (bh + 31u) & ~31u;
  std::vector<uint8_t> out(size_t(aw) * ah * 16u, 0);
  uint8_t le[16] = {
      a0,
      a1,
      static_cast<uint8_t>(abits & 0xFF),
      static_cast<uint8_t>((abits >> 8) & 0xFF),
      static_cast<uint8_t>((abits >> 16) & 0xFF),
      static_cast<uint8_t>((abits >> 24) & 0xFF),
      static_cast<uint8_t>((abits >> 32) & 0xFF),
      static_cast<uint8_t>((abits >> 40) & 0xFF),
      static_cast<uint8_t>(c0 & 0xFF),
      static_cast<uint8_t>(c0 >> 8),
      static_cast<uint8_t>(c1 & 0xFF),
      static_cast<uint8_t>(c1 >> 8),
      static_cast<uint8_t>(cbits & 0xFF),
      static_cast<uint8_t>((cbits >> 8) & 0xFF),
      static_cast<uint8_t>((cbits >> 16) & 0xFF),
      static_cast<uint8_t>((cbits >> 24) & 0xFF),
  };
  for (uint32_t by = 0; by < bh; ++by) {
    for (uint32_t bx = 0; bx < bw; ++bx) {
      const size_t off = static_cast<size_t>(TiledElemIdx(bx, by, bw, 4)) * 16u;
      Swap16(out.data() + off, le, 16);
    }
  }
  return out;
}

std::vector<uint8_t> MakeTiled8888(uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
  const uint32_t aw = (w + 31u) & ~31u, ah = (h + 31u) & ~31u;
  std::vector<uint8_t> out(size_t(aw) * ah * 4u, 0);
  for (uint32_t y = 0; y < h; ++y) {
    for (uint32_t x = 0; x < w; ++x) {
      const size_t off = static_cast<size_t>(TiledElemIdx(x, y, w, 2)) * 4u;
      out[off + 0] = a;
      out[off + 1] = r;
      out[off + 2] = g;
      out[off + 3] = b;
    }
  }
  return out;
}

std::vector<uint8_t> MakeDoax2TexDescEx(uint32_t w, uint32_t h, uint32_t fmt, uint32_t base, uint32_t mip,
                                        uint32_t w4, bool packed_mips) {
  static constexpr uint8_t kHead[28] = {0, 0, 0, 3, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0,
                                        0, 0, 0, 0, 0, 0, 0xff, 0xff, 0, 0, 0xff, 0xff, 0, 0};
  const uint32_t aligned_w = (fmt == 6u) ? ((w + 31u) & ~31u) : ((w + 127u) & ~127u);
  const uint32_t pitch = aligned_w / 32u;
  const uint32_t endian = (fmt == 6u) ? 2u : 1u;
  const uint32_t w0 = 0x80000002u | ((pitch & 0x1FFu) << 22);
  const uint32_t w1 = (base & 0xFFFFF000u) | (endian << 6) | (fmt & 0x3Fu);
  const uint32_t w2 = ((h - 1u) << 13) | (w - 1u);
  const uint32_t w3 = (fmt == 6u) ? 0x00000C14u : 0x00000D10u;
  const uint32_t w5 = (mip & 0xFFFFF000u) | 0x200u | (packed_mips ? 0x800u : 0u);
  be::Writer wr;
  wr.Bytes(kHead);
  wr.U32(w0);
  wr.U32(w1);
  wr.U32(w2);
  wr.U32(w3);
  wr.U32(w4);
  wr.U32(w5);
  return wr.Take();
}

std::vector<uint8_t> MakeDoax2TexDesc(uint32_t w, uint32_t h, uint32_t fmt, uint32_t base, uint32_t mip) {
  return MakeDoax2TexDescEx(w, h, fmt, base, mip, mip ? (1u << 6) : 0u, false);
}

std::vector<uint8_t> MakeBufDesc(bool is_vb, uint32_t off, uint32_t sz) {
  be::Writer w;
  w.U32(is_vb ? 0x00000001u : 0x20000002u);
  w.U32(0x00000001u);
  w.U32(0);
  w.U32(0);
  w.U32(0);
  w.U32(0xFFFF0000u);
  w.U32(off | (is_vb ? 3u : 0u));
  w.U32(sz | (is_vb ? 2u : 0u));
  return w.Take();
}

void TestDownscaleSynthetic() {
  // 1. DXT1 256x256 opaque -> 128x128 (~1/4 byte size), deterministic
  {
    const uint16_t c_red = Pack565(255, 0, 0);
    const uint16_t c_blu = Pack565(0, 0, 255);
    const auto src = MakeTiledSolidDxt1(256, 256, c_red, c_blu, 0x00000000u);  // all index 0 -> pure red
    uint32_t ow = 0, oh = 0;
    const auto out1 = acc::DownscaleTiledDxt2x(src, 256, 256, 18, &ow, &oh);
    const auto out2 = acc::DownscaleTiledDxt2x(src, 256, 256, 18, &ow, &oh);
    CK(ow == 128 && oh == 128);
    CK(out1.size() == src.size() / 4);
    CK(out1 == out2);
    std::array<uint8_t, 64> px{};
    DecodeTiledDxt1BlockAt(out1, 0, 0, 32, px);
    CK(px[0] > 240 && px[1] < 10 && px[2] < 10 && px[3] == 255);
    DecodeTiledDxt1BlockAt(out1, 31, 31, 32, px);
    CK(px[60] > 240 && px[61] < 10 && px[62] < 10 && px[63] == 255);
  }

  // 2. DXT1 256x256 with 1-bit alpha (c0 <= c1, index 3 transparent) -> preserves alpha cutout
  {
    const uint16_t c_grn = Pack565(0, 255, 0);
    const auto src = MakeTiledSolidDxt1(256, 256, c_grn, c_grn, 0xFFFFFFFFu);  // all index 3 -> transparent
    uint32_t ow = 0, oh = 0;
    const auto out = acc::DownscaleTiledDxt2x(src, 256, 256, 18, &ow, &oh);
    CK(ow == 128 && oh == 128);
    std::array<uint8_t, 64> px{};
    DecodeTiledDxt1BlockAt(out, 0, 0, 32, px);
    CK(px[3] == 0 && px[63] == 0);
  }

  // 3. DXT5 256x256 -> 128x128 (~1/4 byte size), preserves RGB + alpha, deterministic
  {
    const uint16_t c0 = Pack565(200, 100, 50);
    const uint16_t c1 = Pack565(40, 20, 10);
    const auto src = MakeTiledDxt5(256, 256, 180, 180, 0, c0, c1, 0x00000000u);
    uint32_t ow = 0, oh = 0;
    const auto out1 = acc::DownscaleTiledDxt2x(src, 256, 256, 20, &ow, &oh);
    const auto out2 = acc::DownscaleTiledDxt2x(src, 256, 256, 20, &ow, &oh);
    CK(ow == 128 && oh == 128);
    CK(out1.size() == src.size() / 4);
    CK(out1 == out2);
    std::array<uint8_t, 64> px{};
    DecodeTiledDxt5BlockAt(out1, 15, 15, 32, px);
    CK(px[0] > 185 && px[1] > 85 && px[1] < 115 && px[2] > 35 && px[2] < 65);
    CK(px[3] >= 175 && px[3] <= 185);
  }

  // 4. 8_8_8_8 (fmt=6) 256x256 -> 128x128 (~1/4 byte size), deterministic
  {
    const auto src = MakeTiled8888(256, 256, 120, 200, 80, 160);
    uint32_t ow = 0, oh = 0;
    const auto out1 = acc::DownscaleTiledDxt2x(src, 256, 256, 6, &ow, &oh);
    const auto out2 = acc::DownscaleTiledDxt2x(src, 256, 256, 6, &ow, &oh);
    CK(ow == 128 && oh == 128);
    CK(out1.size() == src.size() / 4);
    CK(out1 == out2);
    const size_t at = static_cast<size_t>(TiledElemIdx(64, 64, 128, 2)) * 4u;
    CK(out1[at + 0] == 160 && out1[at + 1] == 120 && out1[at + 2] == 200 && out1[at + 3] == 80);
  }

  // 5. 64x64 textures left unchanged (DXT1 and DXT5)
  {
    const auto dxt1_64 = MakeTiledSolidDxt1(64, 64, Pack565(255, 255, 255), 0, 0x12345678u);
    uint32_t ow = 0, oh = 0;
    const auto out1 = acc::DownscaleTiledDxt2x(dxt1_64, 64, 64, 18, &ow, &oh);
    CK(ow == 64 && oh == 64);
    CK(out1 == dxt1_64);

    const auto dxt5_64 = MakeTiledDxt5(64, 64, 200, 100, 0x112233445566ull, Pack565(10, 20, 30), 0, 0);
    const auto out5 = acc::DownscaleTiledDxt2x(dxt5_64, 64, 64, 20, &ow, &oh);
    CK(ow == 64 && oh == 64);
    CK(out5 == dxt5_64);
  }

  // 6. Error handling in DownscaleTiledDxt2x
  {
    uint32_t ow = 0, oh = 0;
    const std::vector<uint8_t> tiny(16, 0);
    CK(ThrowsConvertError([&] { acc::DownscaleTiledDxt2x(tiny, 256, 256, 18, &ow, &oh); }));
    CK(ThrowsConvertError([&] { acc::DownscaleTiledDxt2x(tiny, 0, 64, 18, &ow, &oh); }));
    CK(ThrowsConvertError([&] { acc::DownscaleTiledDxt2x(tiny, 256, 256, 99, &ow, &oh); }));
  }
}

struct SyntheticAccPair {
  std::vector<uint8_t> tpr;
  std::vector<uint8_t> cat;
  acc::AccessoryRecipe recipe{};
  std::vector<uint8_t> mip1_sentinel;
  std::array<float, 16> hie0_mat{};
  std::array<float, 16> cat_slot3_mat{};
};

SyntheticAccPair BuildSyntheticAccessory() {
  SyntheticAccPair p;
  p.recipe = {1, acc::Category::kHead, 1, 1, 1, true, {sc::ArcId::kItm, 10, 0, ""}, {sc::ArcId::kItm, 11, 0, ""}};

  // Textures:
  // TX0: 256x256 DXT1 without mip1 (box-filtered to 128x128)
  // TX1: 256x256 DXT5 WITH stored mip1 (mip1_sentinel at offset 0x10000 -> promoted verbatim)
  // TX2: 128x128 8_8_8_8 (fmt=6) -> downscaled + converted to 64x64 DXT5
  // TX3: 64x64 DXT5 (kept unchanged)
  // TX4: 128x128 DXT1 used ONLY by Obj 1 (Zack-only) -> pruned
  const auto tx0_data = MakeTiledSolidDxt1(256, 256, Pack565(255, 0, 0), Pack565(0, 0, 0), 0);
  const auto tx1_base = MakeTiledDxt5(256, 256, 255, 255, 0, Pack565(0, 0, 255), 0, 0);
  p.mip1_sentinel = MakeTiledDxt5(128, 128, 99, 99, 0, Pack565(0, 255, 0), Pack565(16, 32, 48), 0xAAAAAAAAu);
  const auto tx2_data = MakeTiled8888(128, 128, 64, 192, 128, 220);
  const auto tx3_data = MakeTiledDxt5(64, 64, 150, 150, 0, Pack565(200, 200, 0), 0, 0);
  const auto tx4_data = MakeTiledSolidDxt1(128, 128, Pack565(12, 34, 56), 0, 0);

  tp::Bytes data;
  auto append_4k = [&](std::span<const uint8_t> b) -> uint32_t {
    const uint32_t pos = static_cast<uint32_t>(tp::Al(data.size(), 0x1000));
    data.resize(pos, 0);
    data.insert(data.end(), b.begin(), b.end());
    return pos;
  };
  const uint32_t tx0_base = append_4k(tx0_data);
  const uint32_t tx1_b = append_4k(tx1_base);
  const uint32_t tx1_mip = append_4k(p.mip1_sentinel);
  const uint32_t tx2_base = append_4k(tx2_data);
  const uint32_t tx3_base = append_4k(tx3_data);
  const uint32_t tx4_base = append_4k(tx4_data);

  // Two VBs + two IBs (0 for Obj 0 kept, 1 for Obj 1 Zack pruned)
  be::Writer vb0_w;
  for (int v = 0; v < 3; ++v) {
    vb0_w.F32(0.1 * v);
    vb0_w.F32(0.5);
    vb0_w.F32(-0.02);
    vb0_w.U32(0x11223344u);
    vb0_w.U32(0x3C003C00u);
  }
  const tp::Bytes vb0 = vb0_w.Take();
  const tp::Bytes vb1(60, 0x55);
  be::Writer ib0_w;
  ib0_w.U16(0);
  ib0_w.U16(1);
  ib0_w.U16(2);
  const tp::Bytes ib0 = ib0_w.Take();
  const tp::Bytes ib1(6, 0);

  const uint32_t vb0_off = append_4k(vb0);
  const uint32_t vb1_off = append_4k(vb1);
  const uint32_t ib0_off = append_4k(ib0);
  const uint32_t ib1_off = append_4k(ib1);
  data.resize(static_cast<size_t>(tp::Al(data.size(), 0x1000)), 0);

  // Build Decl + ObjGeo 0 and 1
  auto make_decl = [](uint32_t vb_idx, uint32_t ib_idx) {
    tp::Decl d;
    d.head = {0, 1, ib_idx, 3, 4, 3, 1, 0, 0, 0, 0, 0};
    d.elems = {{0, 0, 0x2A23B9, 0, 0, 0, 0},
               {0, 12, 0x2A2190, 0, 3, 0, 0},
               {0, 16, 0x2C235F, 0, 5, 0, 0},
               {0xFF, 0, 0xFFFFFFFFu, 0, 0, 0, 0}};
    be::Writer tw;
    tw.U32(vb_idx);
    tw.U32(20);
    tw.U32(0);
    tw.U32(0);
    d.tails = {tw.Take()};
    return d;
  };
  auto make_mesh = [](uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3) {
    be::Writer mw;
    mw.U32(0);
    mw.U32(0);
    mw.U32(0);
    mw.U32(0);
    mw.U32(0);
    mw.U32(3);
    mw.U32(4);
    mw.U32(0);
    const uint32_t txs[4] = {t0, t1, t2, t3};
    for (uint32_t s = 0; s < 4; ++s) {
      mw.U32(s);
      mw.U32(s == 2 ? 6u : (s == 3 ? 7u : 1u));
      mw.U32(txs[s]);
      mw.Zeros(0x34);
    }
    return mw.Take();
  };

  tp::ObjGeo g0, g1;
  g0.pre = [&] {
    be::Writer w;
    w.U32(0x00020000);
    w.U32(0);
    w.U32(0);
    w.U32(0);
    return w.Take();
  }();
  g0.decls = {make_decl(0, 0)};
  g0.meshes = {make_mesh(0, 1, 2, 3)};

  g1.pre = [&] {
    be::Writer w;
    w.U32(0x00020000);
    w.U32(1);
    w.U32(0);
    w.U32(0);
    return w.Take();
  }();
  g1.decls = {make_decl(1, 1)};
  g1.meshes = {make_mesh(4, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu)};

  auto make_info = [](uint32_t oid) {
    tp::ObjInfo oi;
    oi.words = {0x00010001u, oid, 0, 0, 1, 0, 0, 2, 0, 0, 0, 0};
    oi.bounds.assign(48, 0);
    be::Writer rw;
    rw.U32(0);
    rw.U32(1);
    rw.U32(2);
    rw.U32(0);
    rw.U32(0);
    rw.U32(0);
    rw.U32(0);
    rw.U32(0);
    rw.Zeros(48);
    oi.infos = {rw.Take()};
    return oi;
  };

  // Non-identity Hie node 0!
  p.hie0_mat = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.15f, 0.0f, 0.0f, 0.59f, 0.02f, 1.0f};
  std::vector<double> m0(p.hie0_mat.begin(), p.hie0_mat.end());
  std::vector<double> m1{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  std::vector<tp::Node> nodes{tp::Node::FromFloats(m0, 0, -1, {}), tp::Node::FromFloats(m1, 1, -1, {})};

  be::Writer u0;
  for (uint32_t v : {7u, 4u, 5u, 4u, 2u, 9u, 2u, 11u, 1u, 2u, 3u, 16u}) u0.U32(v);

  tp::Xpr x;
  x.res.push_back({tp::MakeFourcc("USER"), u0.Take()});
  x.res.push_back({tp::MakeFourcc("USER"), tp::BuildMdlGeo({g0, g1})});
  x.res.push_back({tp::MakeFourcc("USER"), tp::BuildMdlInfo({make_info(0), make_info(1)})});
  x.res.push_back({tp::MakeFourcc("USER"), tp::BuildHie(nodes)});
  x.res.push_back({tp::MakeFourcc("TX2D"), MakeDoax2TexDesc(256, 256, 18, tx0_base, 0)});
  x.res.push_back({tp::MakeFourcc("TX2D"), MakeDoax2TexDesc(256, 256, 20, tx1_b, tx1_mip)});
  x.res.push_back({tp::MakeFourcc("TX2D"), MakeDoax2TexDesc(128, 128, 6, tx2_base, 0)});
  x.res.push_back({tp::MakeFourcc("TX2D"), MakeDoax2TexDesc(64, 64, 20, tx3_base, 0)});
  x.res.push_back({tp::MakeFourcc("TX2D"), MakeDoax2TexDesc(128, 128, 18, tx4_base, 0)});
  x.res.push_back({tp::MakeFourcc("VBUF"), MakeBufDesc(true, vb0_off, static_cast<uint32_t>(vb0.size()))});
  x.res.push_back({tp::MakeFourcc("VBUF"), MakeBufDesc(true, vb1_off, static_cast<uint32_t>(vb1.size()))});
  x.res.push_back({tp::MakeFourcc("IBUF"), MakeBufDesc(false, ib0_off, static_cast<uint32_t>(ib0.size()))});
  x.res.push_back({tp::MakeFourcc("IBUF"), MakeBufDesc(false, ib1_off, static_cast<uint32_t>(ib1.size()))});
  x.data = std::move(data);
  p.tpr = x.Build(4);

  // Build DOAX2 .cat with type 11 (slots 0..8 -> oid 0 bone 1; slot 9 Zack -> oid 1 bone 0)
  p.cat_slot3_mat = {0.9f, 0.0f, 0.0f, 0.0f, 0.0f, 0.9f, 0.0f, 0.0f, 0.0f, 0.0f, 0.9f, 0.0f, 0.0f, 0.05f, 0.01f, 1.0f};
  static constexpr std::array<float, 16> kIdentMat{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  be::Writer cw;
  cw.Bytes(std::array<uint8_t, 4>{'C', 'A', 'T', 0});
  cw.U32(0);  // patched dir_off
  cw.Zeros(16);
  std::array<uint32_t, 10> slot_offs{};
  for (size_t s = 0; s < 10; ++s) {
    slot_offs[s] = static_cast<uint32_t>(cw.size());
    cw.U32(s == 9 ? 1u : 0u);  // oid
    cw.U32(s == 9 ? 0u : 1u);  // bone
    const auto& mat = (s == 3) ? p.cat_slot3_mat : kIdentMat;
    for (size_t k = 0; k < 16; ++k) cw.U32(std::bit_cast<uint32_t>(mat[k]));
    cw.U32(0xFFFFFFFFu);
  }
  const uint32_t t11_off = static_cast<uint32_t>(cw.size());
  for (uint32_t so : slot_offs) cw.U32(so);
  const uint32_t t2_off = static_cast<uint32_t>(cw.size());
  cw.U8(0);
  while (cw.size() % 8 != 0) cw.U8(0);
  const uint32_t dir_off = static_cast<uint32_t>(cw.size());
  cw.U8(1); cw.U8(0); cw.U8(2); cw.U8(0); cw.U32(t2_off);
  cw.U8(1); cw.U8(0); cw.U8(11); cw.U8(0); cw.U32(t11_off);
  cw.Zeros(8);
  p.cat = cw.Take();
  be::PackIntoU32(p.cat, 4, dir_off);
  return p;
}

void TestConvertAndParseSynthetic() {
  const auto syn = BuildSyntheticAccessory();
  const acc::AccChunk c1 = acc::ConvertAccessory(syn.tpr, syn.cat, syn.recipe);
  const acc::AccChunk c2 = acc::ConvertAccessory(syn.tpr, syn.cat, syn.recipe);
  CK(c1.bytes.size() >= 24);
  CK(std::memcmp(c1.bytes.data(), "D4AC", 4) == 0);
  CK(c1.bytes == c2.bytes);

  const acc::AccChunkData d = acc::ParseAccChunk(c1.bytes);
  CK(d.category == acc::Category::kHead);
  CK(d.knockoff_eligible == true);
  CK(d.geos.size() == 1);
  CK(d.infos.size() == 1);
  CK(d.attach_bones == std::vector<uint32_t>({1u}));
  CK(d.girl_attaches.size() == 9);
  if (d.girl_attaches.size() == 9) {
    CK(d.girl_attaches[3].girl_slot == 3 && d.girl_attaches[3].obj_index == 0 && d.girl_attaches[3].bone_id == 1);
    CK(d.girl_attaches[3].matrix == syn.cat_slot3_mat);
  }
  CK(d.hie_nodes.size() == 1);
  if (!d.hie_nodes.empty()) {
    const auto mf = tp::MatFloats(d.hie_nodes[0]);
    CK(mf.size() == 16 && mf[10] == static_cast<double>(syn.hie0_mat[10]) &&
       mf[13] == static_cast<double>(syn.hie0_mat[13]));
  }
  // Zack's obj 1 and tx 4 were pruned; 4 textures remain
  CK(d.textures.size() == 4);
  CK(d.vbufs.size() == 1 && d.ibufs.size() == 1);
  if (d.textures.size() == 4) {
    const auto fc0 = tp::TexFc(d.textures[0].blob);
    CK((fc0[1] & 0x3Fu) == 18u && (fc0[2] & 0x1FFFu) + 1 == 128 && ((fc0[2] >> 13) & 0x1FFFu) + 1 == 128);
    const auto fc1 = tp::TexFc(d.textures[1].blob);
    CK((fc1[1] & 0x3Fu) == 20u && (fc1[2] & 0x1FFFu) + 1 == 128 && ((fc1[2] >> 13) & 0x1FFFu) + 1 == 128);
    CK((fc1[5] & 0xFFFFF000u) == 0u);  // promoted mip 1 -> single-level
    const auto [b1, m1] = tp::TexAddrs(d.textures[1].blob);
    CK(m1 == 0 && b1 + syn.mip1_sentinel.size() <= d.tex_data.size());
    if (b1 + syn.mip1_sentinel.size() <= d.tex_data.size()) {
      CK(std::memcmp(d.tex_data.data() + b1, syn.mip1_sentinel.data(), syn.mip1_sentinel.size()) == 0);
    }
    // TX2 was 128x128 fmt=6 -> downscaled and converted to 64x64 DXT5 (fmt=20)
    const auto fc2 = tp::TexFc(d.textures[2].blob);
    CK((fc2[1] & 0x3Fu) == 20u && (fc2[2] & 0x1FFFu) + 1 == 64 && ((fc2[2] >> 13) & 0x1FFFu) + 1 == 64);
    // TX3 was 64x64 DXT5 -> kept unchanged at 64x64
    const auto fc3 = tp::TexFc(d.textures[3].blob);
    CK((fc3[1] & 0x3Fu) == 20u && (fc3[2] & 0x1FFFu) + 1 == 64 && ((fc3[2] >> 13) & 0x1FFFu) + 1 == 64);
  }
  // HEND3N -> F3 and H2 -> F2 expansion check on synthetic VBUF[0] (stride 20 -> 32)
  if (!d.geos.empty() && !d.geos[0].decls.empty()) {
    const tp::Decl& dc = d.geos[0].decls[0];
    CK(dc.Stride() == 32u);
    CK(dc.elems.size() == 4u);
    CK(dc.elems[0].c == 0x2A23B9u && dc.elems[0].b == 0u);
    CK(dc.elems[1].c == 0x2A23B9u && dc.elems[1].b == 12u);
    CK(dc.elems[2].c == 0x2C23A5u && dc.elems[2].b == 24u);
    const auto [vb_off, vb_sz] = tp::BufSpan(d.vbufs[dc.Vb()].blob);
    CK(vb_sz == 3u * 32u && vb_off + vb_sz <= d.geo_data.size());
    if (vb_off + vb_sz <= d.geo_data.size()) {
      const be::Reader gr(d.geo_data);
      const auto [nx, ny, nz] = tp::DecHend3n(0x11223344u);
      CK(static_cast<float>(gr.F32(vb_off + 12)) == static_cast<float>(nx));
      CK(static_cast<float>(gr.F32(vb_off + 16)) == static_cast<float>(ny));
      CK(static_cast<float>(gr.F32(vb_off + 20)) == static_cast<float>(nz));
      CK(static_cast<float>(gr.F32(vb_off + 24)) == 1.0f && static_cast<float>(gr.F32(vb_off + 28)) == 1.0f);
    }
  }
}

void TestShaderAndVertexNormalization() {
  const auto syn = BuildSyntheticAccessory();
  const auto user_idxs = tp::Xpr::Parse(syn.tpr).OfType(tp::MakeFourcc("USER"));

  // Build full DOAX2-sized mesh header (stage_base = 0x50, 20 header words, 16-byte aligned) with shader in w[12].
  auto make_full_mesh = [](uint32_t shader, std::initializer_list<std::pair<uint32_t, uint32_t>> stages) {
    be::Writer mw;
    mw.U32(0);                                         // w0
    mw.U32(0);                                         // w1
    mw.U32(0);                                         // w2
    mw.U32(0);                                         // w3
    mw.U32(0);                                         // w4
    mw.U32(3);                                         // w5
    mw.U32(static_cast<uint32_t>(stages.size()));      // w6 = nst
    mw.U32(0xD0u);                                     // w7
    mw.U32(0x80u);                                     // w8
    mw.U32(0xC0u);                                     // w9
    mw.U32(0);                                         // w10
    mw.U32(0);                                         // w11
    mw.U32(shader);                                    // w12 = shader id
    mw.U32(1);                                         // w13
    mw.Zeros(0x18);                                    // w14..w19 -> header size 0x50 (16-byte aligned)
    uint32_t si = 0;
    for (const auto& [kind, tx] : stages) {
      mw.U32(si++);
      mw.U32(kind);
      mw.U32(tx);
      mw.Zeros(0x34);
    }
    return mw.Take();
  };

  // 1. Shader 0x3B (nst=4, stage[3].kind=7) + TEXCOORD3 -> downgraded to 0x34 (nst=3),
  //    TEXCOORD3 dropped, and stage-3-only texture tx3 pruned.
  {
    tp::Xpr x = tp::Xpr::Parse(syn.tpr);
    auto geos = tp::ParseMdlGeo(x.res[user_idxs[1]].blob);
    // Add a TEXCOORD3 element (H2 at offset 16) to decl 0 (sharing offset 16 for synthetic test).
    geos[0].decls[0].elems = {
        {0, 0, 0x2A23B9u, 0, 0, 0, 0},
        {0, 12, 0x2A2190u, 0, 3, 0, 0},
        {0, 16, 0x2C235Fu, 0, 5, 0, 0},
        {0, 16, 0x2C235Fu, 0, 5, 3, 0},  // TEXCOORD3 (must be stripped)
        {0xFF, 0, 0xFFFFFFFFu, 0, 0, 0, 0},
    };
    geos[0].decls[0].head[4] = 5u;
    geos[0].meshes = {make_full_mesh(0x3Bu, {{1u, 0u}, {1u, 1u}, {6u, 2u}, {7u, 3u}})};
    x.res[user_idxs[1]].blob = tp::BuildMdlGeo(geos);

    const auto d = acc::ParseAccChunk(acc::ConvertAccessory(x.Build(4), syn.cat, syn.recipe).bytes);
    CK(d.textures.size() == 3u);  // tx3 was referenced only by stripped stage 3 -> pruned!
    CK(!d.geos.empty() && d.geos[0].meshes.size() == 1u);
    if (!d.geos.empty() && !d.geos[0].meshes.empty()) {
      const auto w = tp::MeshWords(d.geos[0].meshes[0]);
      CK(w[6] == 3u && w.size() > 12u && w[12] == 0x34u);
      const tp::Decl& dc = d.geos[0].decls[0];
      CK(dc.elems.size() == 4u && dc.head[4] == 4u && dc.Stride() == 32u);
      for (size_t i = 0; i + 1 < dc.elems.size(); ++i) {
        CK(!(dc.elems[i].e == 5u && dc.elems[i].f >= 3u));
      }
    }
  }

  // 2. Shader 0x33 (nst=3, stage usages 0,0,6, white specular with power 0.0) -> patched to
  //    DOA4-native 0x34 with specular zeroed, power 50.0, and stage 0/1 usage normalized to 1.
  {
    be::Writer mw;
    mw.U32(0); mw.U32(0); mw.U32(0); mw.U32(0); mw.U32(0); mw.U32(3);
    mw.U32(3u);      // w6 = nst
    mw.U32(0xD0u);   // w7
    mw.U32(0x80u);   // w8 = mat_off
    mw.U32(0xC0u);   // w9
    mw.U32(0); mw.U32(0);
    mw.U32(0x33u);   // w12 = shader id
    mw.U32(1);
    mw.Zeros(0x48);  // pad to 0x80
    // Material block at 0x80 (0x40 bytes): diff=(1,1,1,0), amb=(0.5,0.5,0.5,0), spec=(1,1,1,0), power=0.0, key=0
    mw.F32(1.0f); mw.F32(1.0f); mw.F32(1.0f); mw.F32(0.0f);
    mw.F32(0.5f); mw.F32(0.5f); mw.F32(0.5f); mw.F32(0.0f);
    mw.F32(1.0f); mw.F32(1.0f); mw.F32(1.0f); mw.F32(0.0f);
    mw.F32(0.0f); mw.U32(0u); mw.U32(0u); mw.U32(0u);
    mw.Zeros(0x10);  // pad to 0xD0
    // 3 stages with DOAX2 0x33 usages (0, 0, 6)
    const std::pair<uint32_t, uint32_t> s33[] = {{0u, 0u}, {0u, 1u}, {6u, 2u}};
    for (uint32_t si = 0; si < 3u; ++si) {
      mw.U32(si); mw.U32(s33[si].first); mw.U32(s33[si].second); mw.Zeros(0x34);
    }

    tp::Xpr x = tp::Xpr::Parse(syn.tpr);
    auto geos = tp::ParseMdlGeo(x.res[user_idxs[1]].blob);
    geos[0].meshes = {mw.Take()};
    x.res[user_idxs[1]].blob = tp::BuildMdlGeo(geos);

    const auto d = acc::ParseAccChunk(acc::ConvertAccessory(x.Build(4), syn.cat, syn.recipe).bytes);
    CK(!d.geos.empty() && d.geos[0].meshes.size() == 1u);
    if (!d.geos.empty() && !d.geos[0].meshes.empty()) {
      const auto& om = d.geos[0].meshes[0];
      const auto w = tp::MeshWords(om);
      CK(w[6] == 3u && w.size() > 12u && w[12] == 0x34u);
      const be::Reader ord(om);
      CK(ord.F32(0x80 + 0x20) == 0.0f && ord.F32(0x80 + 0x24) == 0.0f && ord.F32(0x80 + 0x28) == 0.0f);
      CK(ord.F32(0x80 + 0x30) == 50.0f);
      const auto sts = tp::MeshTextures(om);
      CK(sts.size() == 3u && sts[0].kind == 1u && sts[1].kind == 1u && sts[2].kind == 6u);
    }
  }
}

void TestMalformedInputs() {
  const auto syn = BuildSyntheticAccessory();
  const acc::AccChunk valid_chunk = acc::ConvertAccessory(syn.tpr, syn.cat, syn.recipe);

  // Malformed .tpr
  CK(ThrowsConvertError([&] { acc::ConvertAccessory({}, syn.cat, syn.recipe); }));
  {
    std::vector<uint8_t> trunc_tpr(syn.tpr.begin(), syn.tpr.begin() + syn.tpr.size() / 2);
    CK(ThrowsConvertError([&] { acc::ConvertAccessory(trunc_tpr, syn.cat, syn.recipe); }));
  }
  {
    auto bad_magic = syn.tpr;
    bad_magic[0] = 'Z';
    CK(ThrowsConvertError([&] { acc::ConvertAccessory(bad_magic, syn.cat, syn.recipe); }));
  }
  {
    std::vector<uint8_t> tiny{'X', 'P', 'R', '2', 0, 0, 0, 16};
    CK(ThrowsConvertError([&] { acc::ConvertAccessory(tiny, syn.cat, syn.recipe); }));
  }

  // Malformed .cat
  CK(ThrowsConvertError([&] { acc::ConvertAccessory(syn.tpr, {}, syn.recipe); }));
  {
    auto bad_cat = syn.cat;
    bad_cat[0] = 'X';
    CK(ThrowsConvertError([&] { acc::ConvertAccessory(syn.tpr, bad_cat, syn.recipe); }));
  }
  {
    std::vector<uint8_t> trunc_cat(syn.cat.begin(), syn.cat.begin() + 20);
    CK(ThrowsConvertError([&] { acc::ConvertAccessory(syn.tpr, trunc_cat, syn.recipe); }));
  }
  {
    // Remove type-11 directory entry
    auto no_t11 = syn.cat;
    const uint32_t dir_off = be::Reader(no_t11).U32(4);
    no_t11[dir_off + 8] = 0;  // zero terminator before type 11
    CK(ThrowsConvertError([&] { acc::ConvertAccessory(syn.tpr, no_t11, syn.recipe); }));
  }
  {
    // OOB slot offset in type 11
    auto bad_slot = syn.cat;
    const uint32_t dir_off = be::Reader(bad_slot).U32(4);
    const uint32_t t11_off = be::Reader(bad_slot).U32(dir_off + 12);
    be::PackIntoU32(bad_slot, t11_off, 0x00FFFFFFu);
    CK(ThrowsConvertError([&] { acc::ConvertAccessory(syn.tpr, bad_slot, syn.recipe); }));
  }

  // Malformed AccChunk
  CK(ThrowsConvertError([&] { acc::ParseAccChunk({}); }));
  {
    auto bad_magic = valid_chunk.bytes;
    bad_magic[0] = 'X';
    CK(ThrowsConvertError([&] { acc::ParseAccChunk(bad_magic); }));
  }
  {
    auto bad_ver = valid_chunk.bytes;
    be::PackIntoU32(bad_ver, 4, 2);
    CK(ThrowsConvertError([&] { acc::ParseAccChunk(bad_ver); }));
  }
  {
    std::vector<uint8_t> trunc_chunk(valid_chunk.bytes.begin(), valid_chunk.bytes.end() - 1);
    CK(ThrowsConvertError([&] { acc::ParseAccChunk(trunc_chunk); }));
  }
  {
    auto extra_chunk = valid_chunk.bytes;
    extra_chunk.push_back(0);
    CK(ThrowsConvertError([&] { acc::ParseAccChunk(extra_chunk); }));
  }
}

void TestMipAndPackedMipsEdgeCases() {
  const auto syn = BuildSyntheticAccessory();

  auto make_with_tx0 = [&](uint32_t w, uint32_t h, uint32_t fmt, std::span<const uint8_t> base_bytes,
                           std::span<const uint8_t> mip_bytes, uint32_t w4, bool packed_mips) {
    tp::Xpr x = tp::Xpr::Parse(syn.tpr);
    auto append_4k = [&](std::span<const uint8_t> b) -> uint32_t {
      const uint32_t pos = static_cast<uint32_t>(tp::Al(x.data.size(), 0x1000));
      x.data.resize(pos, 0);
      x.data.insert(x.data.end(), b.begin(), b.end());
      return pos;
    };
    const uint32_t base_off = append_4k(base_bytes);
    const uint32_t mip_off = mip_bytes.empty() ? 0u : append_4k(mip_bytes);
    x.data.resize(static_cast<size_t>(tp::Al(x.data.size(), 0x1000)), 0);
    const auto tx_idxs = x.OfType(tp::MakeFourcc("TX2D"));
    x.res[tx_idxs[0]].blob = MakeDoax2TexDescEx(w, h, fmt, base_off, mip_off, w4, packed_mips);
    return x.Build(4);
  };

  // 1. 128x32 DXT5 with packed_mips=1 (0x800) & mip=0 -> downscaled to 64x16 with packed_mips CLEARED
  {
    const auto base = MakeTiledDxt5(128, 32, 255, 255, 0, Pack565(255, 0, 0), 0, 0);
    const auto tpr = make_with_tx0(128, 32, 20, base, {}, 0u, true);
    const auto d = acc::ParseAccChunk(acc::ConvertAccessory(tpr, syn.cat, syn.recipe).bytes);
    const auto fc0 = tp::TexFc(d.textures[0].blob);
    CK((fc0[1] & 0x3Fu) == 20u);
    CK((fc0[2] & 0x1FFFu) + 1 == 64u && ((fc0[2] >> 13) & 0x1FFFu) + 1 == 16u);
    CK((fc0[4] & 0x3FCu) == 0u);
    CK((fc0[5] & 0x800u) == 0u && (fc0[5] & 0xFFFFF000u) == 0u);
    std::array<uint8_t, 64> px{};
    const auto [b0, m0] = tp::TexAddrs(d.textures[0].blob);
    CK(m0 == 0u);
    DecodeTiledDxt5BlockAt(std::span<const uint8_t>(d.tex_data).subspan(b0), 0, 0, 16, px);
    CK(px[0] > 230 && px[1] < 20 && px[2] < 20);
  }

  // 2. 128x32 8_8_8_8 (fmt=6) with packed_mips=1 -> downscaled & re-encoded 64x16 DXT5 with packed_mips CLEARED
  {
    const auto base = MakeTiled8888(128, 32, 40, 220, 90, 240);
    const auto tpr = make_with_tx0(128, 32, 6, base, {}, 0u, true);
    const auto d = acc::ParseAccChunk(acc::ConvertAccessory(tpr, syn.cat, syn.recipe).bytes);
    const auto fc0 = tp::TexFc(d.textures[0].blob);
    CK((fc0[1] & 0x3Fu) == 20u);
    CK((fc0[2] & 0x1FFFu) + 1 == 64u && ((fc0[2] >> 13) & 0x1FFFu) + 1 == 16u);
    CK((fc0[5] & 0x800u) == 0u && (fc0[5] & 0xFFFFF000u) == 0u);
  }

  // 3. 128x64 POT DXT5 with packed_mips=1 and valid unpacked mip1 (mw=64 > 16, mh=32 > 16) -> promotes mip1 & clears 0x800
  {
    const auto base = MakeTiledDxt5(128, 64, 255, 255, 0, Pack565(0, 0, 255), 0, 0);
    const auto mip1 = MakeTiledDxt5(64, 32, 111, 111, 0, Pack565(0, 255, 0), Pack565(8, 16, 24), 0x55555555u);
    const auto tpr = make_with_tx0(128, 64, 20, base, mip1, (1u << 6), true);
    const auto d = acc::ParseAccChunk(acc::ConvertAccessory(tpr, syn.cat, syn.recipe).bytes);
    const auto fc0 = tp::TexFc(d.textures[0].blob);
    CK((fc0[2] & 0x1FFFu) + 1 == 64u && ((fc0[2] >> 13) & 0x1FFFu) + 1 == 32u);
    CK((fc0[5] & 0x800u) == 0u && (fc0[5] & 0xFFFFF000u) == 0u);
    const auto [b0, m0] = tp::TexAddrs(d.textures[0].blob);
    CK(m0 == 0u && std::memcmp(d.tex_data.data() + b0, mip1.data(), mip1.size()) == 0);
  }

  // 4. Mip-level guards: mip != 0 ignored when mip_max_level == 0 OR mip_min_level > 1 (falls back to blue base downscale)
  {
    const auto base = MakeTiledDxt5(256, 256, 255, 255, 0, Pack565(0, 0, 255), 0, 0);
    const auto green_mip1 = MakeTiledDxt5(128, 128, 255, 255, 0, Pack565(0, 255, 0), 0, 0);
    for (uint32_t bad_w4 : {0u, (2u << 2) | (2u << 6)}) {
      const auto tpr = make_with_tx0(256, 256, 20, base, green_mip1, bad_w4, false);
      const auto d = acc::ParseAccChunk(acc::ConvertAccessory(tpr, syn.cat, syn.recipe).bytes);
      const auto [b0, m0] = tp::TexAddrs(d.textures[0].blob);
      CK(m0 == 0u);
      std::array<uint8_t, 64> px{};
      DecodeTiledDxt5BlockAt(std::span<const uint8_t>(d.tex_data).subspan(b0), 0, 0, 32, px);
      CK(px[1] < 20 && px[2] > 230);  // downscaled blue base, NOT green mip1
    }
  }

  // 5. NPOT guard: 192x128 DXT5 with mip_max_level=1 must NOT promote mip1 directly (downscales blue base instead)
  {
    const auto base = MakeTiledDxt5(192, 128, 255, 255, 0, Pack565(0, 0, 255), 0, 0);
    const auto green_mip1 = MakeTiledDxt5(96, 64, 255, 255, 0, Pack565(0, 255, 0), 0, 0);
    const auto tpr = make_with_tx0(192, 128, 20, base, green_mip1, (1u << 6), false);
    const auto d = acc::ParseAccChunk(acc::ConvertAccessory(tpr, syn.cat, syn.recipe).bytes);
    const auto fc0 = tp::TexFc(d.textures[0].blob);
    CK((fc0[2] & 0x1FFFu) + 1 == 96u && ((fc0[2] >> 13) & 0x1FFFu) + 1 == 64u);
    const auto [b0, m0] = tp::TexAddrs(d.textures[0].blob);
    CK(m0 == 0u);
    std::array<uint8_t, 64> px{};
    DecodeTiledDxt5BlockAt(std::span<const uint8_t>(d.tex_data).subspan(b0), 0, 0, 24, px);
    CK(px[1] < 20 && px[2] > 230);  // downscaled blue base, NOT green mip1
  }

  // 6. Packed-tail guard: 128x32 (mw=64, mh=16) with packed_mips=1 & mip1 must NOT promote mip1 verbatim
  {
    const auto base = MakeTiledDxt5(128, 32, 255, 255, 0, Pack565(0, 0, 255), 0, 0);
    const auto green_mip1 = MakeTiledDxt5(64, 16, 255, 255, 0, Pack565(0, 255, 0), 0, 0);
    const auto tpr = make_with_tx0(128, 32, 20, base, green_mip1, (1u << 6), true);
    const auto d = acc::ParseAccChunk(acc::ConvertAccessory(tpr, syn.cat, syn.recipe).bytes);
    const auto fc0 = tp::TexFc(d.textures[0].blob);
    CK((fc0[2] & 0x1FFFu) + 1 == 64u && ((fc0[2] >> 13) & 0x1FFFu) + 1 == 16u);
    CK((fc0[5] & 0x800u) == 0u);
    const auto [b0, m0] = tp::TexAddrs(d.textures[0].blob);
    CK(m0 == 0u);
    std::array<uint8_t, 64> px{};
    DecodeTiledDxt5BlockAt(std::span<const uint8_t>(d.tex_data).subspan(b0), 0, 0, 16, px);
    CK(px[1] < 20 && px[2] > 230);  // downscaled blue base, NOT green mip1
  }
}

void TestHieParentAndPalette() {
  const auto syn = BuildSyntheticAccessory();
  const auto user_idxs = tp::Xpr::Parse(syn.tpr).OfType(tp::MakeFourcc("USER"));

  // 1. Parented kept Hie node composes parent transform instead of dropping it
  {
    tp::Xpr x = tp::Xpr::Parse(syn.tpr);
    std::vector<double> m0{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1.0, 0.0, 0.0, 1};
    std::vector<double> m1{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.0, 2.5, 0.0, 1};
    std::vector<tp::Node> nodes{tp::Node::FromFloats(m0, 0, 1, {}), tp::Node::FromFloats(m1, 1, -1, {0})};
    x.res[user_idxs[3]].blob = tp::BuildHie(nodes);
    const auto d = acc::ParseAccChunk(acc::ConvertAccessory(x.Build(4), syn.cat, syn.recipe).bytes);
    CK(d.hie_nodes.size() == 1);
    if (!d.hie_nodes.empty()) {
      CK(d.hie_nodes[0].parent == -1 && d.hie_nodes[0].children.empty());
      const auto mf = tp::MatFloats(d.hie_nodes[0]);
      CK(mf.size() == 16 && mf[12] == 1.0 && mf[13] == 2.5 && mf[14] == 0.0);
    }
  }

  // 2. Invalid negative Hie parent (< -1) rejected cleanly
  {
    tp::Xpr x = tp::Xpr::Parse(syn.tpr);
    auto nodes = tp::ParseHie(x.res[user_idxs[3]].blob);
    nodes[0].parent = -2;
    x.res[user_idxs[3]].blob = tp::BuildHie(nodes);
    const auto tpr = x.Build(4);
    CK(ThrowsConvertError([&] { acc::ConvertAccessory(tpr, syn.cat, syn.recipe); }));
  }

  // 3. Non-empty ObjInfo::palette rejected cleanly (prevents stale pre-prune node IDs)
  {
    tp::Xpr x = tp::Xpr::Parse(syn.tpr);
    auto infos = tp::ParseMdlInfo(x.res[user_idxs[2]].blob);
    infos[0].palette = {0u, 1u};
    x.res[user_idxs[2]].blob = tp::BuildMdlInfo(infos);
    const auto tpr = x.Build(4);
    CK(ThrowsConvertError([&] { acc::ConvertAccessory(tpr, syn.cat, syn.recipe); }));
  }
}

void TestRealDisc() {
  const char* disc = std::getenv("DOA4_SUITCONV_DISC");
  if (!disc || !disc[0]) {
    ++g_skipped;
    std::printf("real_itm_afs: SKIPPED (DOA4_SUITCONV_DISC unset)\n");
    return;
  }

  const auto all = acc::AllAccessories();
  std::vector<sc::EntryRef> refs;
  refs.reserve(all.size() * 2);
  for (const auto& r : all) {
    refs.push_back(r.tpr);
    refs.push_back(r.cat);
  }
  std::string err;
  auto inputs = sc::InputSet::Open(fs::path(disc), fs::path(), refs, {}, &err);
  CK(inputs != nullptr);
  if (!inputs) {
    std::fprintf(stderr, "InputSet::Open failed: %s\n", err.c_str());
    return;
  }

  const auto t0 = std::chrono::steady_clock::now();
  uint64_t total_bytes = 0;
  uint64_t cat_bytes[3] = {0, 0, 0};
  size_t cat_counts[3] = {0, 0, 0};
  uint64_t min_chunk = UINT64_MAX, max_chunk = 0;
  bool checked_sample[3] = {false, false, false};

  for (const auto& r : all) {
    const auto tpr_bytes = inputs->Read(r.tpr);
    const auto cat_bytes_in = inputs->Read(r.cat);
    const acc::AccChunk chunk = acc::ConvertAccessory(*tpr_bytes, *cat_bytes_in, r);
    const acc::AccChunkData parsed = acc::ParseAccChunk(chunk.bytes);

    CK(parsed.category == r.category);
    CK(parsed.knockoff_eligible == r.knockoff_eligible);
    CK(!parsed.geos.empty());
    CK(parsed.geos.size() == parsed.infos.size());
    CK(parsed.attach_bones.size() == parsed.geos.size());
    CK(!parsed.textures.empty());
    CK(!parsed.tex_data.empty());
    CK(!parsed.geo_data.empty());
    CK(!parsed.vbufs.empty() && !parsed.ibufs.empty());
    CK(parsed.girl_attaches.size() >= 9);

    for (const auto& tx : parsed.textures) {
      const auto fc = tp::TexFc(tx.blob);
      const uint32_t fmt = fc[1] & 0x3Fu;
      const uint32_t w = (fc[2] & 0x1FFFu) + 1u;
      const uint32_t h = ((fc[2] >> 13) & 0x1FFFu) + 1u;
      CK(w <= 512u && h <= 512u);
      CK(fmt == 18u || fmt == 20u);
    }

    // Verify every real accessory uses only DOA4-native shaders and uncompressed vertex formats.
    for (const auto& g : parsed.geos) {
      for (const auto& d : g.decls) {
        for (size_t ei = 0; ei + 1 < d.elems.size(); ++ei) {
          CK(d.elems[ei].c != 0x2A2190u);                  // no HEND3N
          CK(d.elems[ei].c != 0x2C235Fu);                  // no H2
          CK(!(d.elems[ei].e == 5u && d.elems[ei].f >= 3u));  // no TEXCOORD3+
        }
      }
      for (const auto& m : g.meshes) {
        const auto w = tp::MeshWords(m);
        CK(w[6] >= 1u && w[6] <= 3u);
        if (w.size() > 12u) {
          const uint32_t sh = w[12];
          CK(sh == 0x02u || sh == 0x0Cu || sh == 0x20u || sh == 0x34u);
        }
      }
    }

    const size_t ci = static_cast<size_t>(r.category);
    if (!checked_sample[ci]) {
      checked_sample[ci] = true;
      const acc::AccChunk again = acc::ConvertAccessory(*tpr_bytes, *cat_bytes_in, r);
      CK(again.bytes == chunk.bytes);
    }

    total_bytes += chunk.bytes.size();
    cat_bytes[ci] += chunk.bytes.size();
    ++cat_counts[ci];
    min_chunk = std::min<uint64_t>(min_chunk, chunk.bytes.size());
    max_chunk = std::max<uint64_t>(max_chunk, chunk.bytes.size());
  }

  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  const double avg_kb = static_cast<double>(total_bytes) / static_cast<double>(all.size()) / 1024.0;
  std::printf(
      "real_itm_afs: %zu/%zu converted in %.2f s | total=%llu bytes (%.2f MB) | avg=%.1f KB | min=%.1f KB | max=%.1f KB\n"
      "  head(%zu)=%.2f MB, eyes(%zu)=%.2f MB, feet(%zu)=%.2f MB\n",
      all.size(), all.size(), secs, static_cast<unsigned long long>(total_bytes),
      static_cast<double>(total_bytes) / 1048576.0, avg_kb, static_cast<double>(min_chunk) / 1024.0,
      static_cast<double>(max_chunk) / 1024.0, cat_counts[0], static_cast<double>(cat_bytes[0]) / 1048576.0,
      cat_counts[1], static_cast<double>(cat_bytes[1]) / 1048576.0, cat_counts[2],
      static_cast<double>(cat_bytes[2]) / 1048576.0);

  CK(avg_kb <= 700.0);
  CK(total_bytes <= 95ull * 1024ull * 1024ull);
}

}  // namespace

int main() {
  sc::num::FpEnvGuard fp;
  TestDownscaleSynthetic();
  TestConvertAndParseSynthetic();
  TestShaderAndVertexNormalization();
  TestMalformedInputs();
  TestMipAndPackedMipsEdgeCases();
  TestHieParentAndPalette();
  TestRealDisc();

  std::printf("skipped sections: %d\n", g_skipped);
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
