// Host test for src/doa4_suitconv_sheet.{h,cpp} (shared retail kind-2 sheet core, deterministic Gao-Han Nelder-Mead,
// and Xenos tiled DXT1 decoder). Built and run by run_suitconv_sheet_test.bat under the converter's FP flags.
//
// Zero DOA4/DOAX2 game bytes or game-derived tables are stored here. Optional read-only real-file checks run when
// DOA4_SUITCONV_GAME_DIR, DOA4_SUITCONV_ORACLE041_DIR, and/or DOA4_SUITCONV_ORACLE042_DIR are set.

#include "../../src/doa4_suitconv_sheet.h"

#include "../../src/doa4_suitconv_be.h"
#include "../../src/doa4_suitconv_core.h"
#include "../../src/doa4_suitconv_inputs.h"
#include "../../src/doa4_suitconv_num.h"
#include "../../src/doa4_suitconv_recipe.h"
#include "../../src/doa4_suitconv_tpr.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace sc = doa4::suitconv;
namespace be = doa4::suitconv::be;
namespace core = doa4::suitconv::core;
namespace num = doa4::suitconv::num;
namespace sheet = doa4::suitconv::sheet;
namespace tpr = doa4::suitconv::tpr;

namespace {

int g_checks = 0;
int g_failures = 0;
int g_skipped = 0;

void Check(bool ok, const char* expr, int line) {
  ++g_checks;
  if (!ok) {
    ++g_failures;
    std::printf("FAIL line %d: %s\n", line, expr);
  }
}

void CheckF(bool ok, int line, const char* fmt, ...) {
  ++g_checks;
  if (!ok) {
    ++g_failures;
    std::printf("FAIL line %d: ", line);
    va_list ap;
    va_start(ap, fmt);
    std::vprintf(fmt, ap);
    va_end(ap);
    std::printf("\n");
  }
}

#define CK(cond) Check((cond), #cond, __LINE__)
#define CKF(cond, ...) CheckF((cond), __LINE__, __VA_ARGS__)

template <class Fn>
void ExpectConvertError(Fn&& fn, const char* label, int line) {
  ++g_checks;
  try {
    fn();
    ++g_failures;
    std::printf("FAIL line %d: expected ConvertError for %s, but succeeded\n", line, label);
  } catch (const sc::ConvertError&) {
  } catch (const std::exception& e) {
    ++g_failures;
    std::printf("FAIL line %d: expected ConvertError for %s, got %s\n", line, label, e.what());
  }
}

#define EXPECT_ERR(expr, label) ExpectConvertError([&]() { expr; }, (label), __LINE__)

bool BitEq(double a, double b) {
  return std::bit_cast<uint64_t>(a) == std::bit_cast<uint64_t>(b);
}

std::string GetEnvStr(const char* name) {
#ifdef _WIN32
  char* buf = nullptr;
  size_t len = 0;
  if (_dupenv_s(&buf, &len, name) != 0 || !buf) return std::string();
  std::string s(buf);
  std::free(buf);
  return s;
#else
  const char* v = std::getenv(name);
  return (v && *v) ? std::string(v) : std::string();
#endif
}

std::optional<core::Bytes> ReadFileBytes(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return std::nullopt;
  f.seekg(0, std::ios::end);
  const auto sz = f.tellg();
  if (sz < 0) return std::nullopt;
  f.seekg(0, std::ios::beg);
  core::Bytes out(static_cast<size_t>(sz));
  if (sz > 0) f.read(reinterpret_cast<char*>(out.data()), sz);
  return f ? std::optional<core::Bytes>(std::move(out)) : std::nullopt;
}

// Wraps an encoded kind-2 sheet (with base=0x10) into a minimal valid .cat with +8 = 0x20.
core::Bytes WrapSheetCat(const core::Bytes& encoded, const std::array<uint8_t, 8>& end_entry = {0xFF, 0, 0, 0, 0, 0, 0, 0}) {
  be::Writer w;
  w.Zeros(0x20);
  // Directory at 0x20: kind-2 entry at +0x10, followed by 8-byte terminator
  w.U8(2);
  w.U8(0);
  w.U8(0);
  w.U8(0);
  w.U32(0x10);
  w.Bytes(end_entry);
  w.Bytes(encoded);
  const size_t pad = (16 - (w.size() % 16)) % 16;
  w.Zeros(pad);
  core::Bytes cat = w.Take();
  be::PackIntoU32(cat, 8, 0x20);
  return cat;
}

// Builds a minimal synthetic .cat with old +8 == 0 and a minimal MULTI_CLOTH chunk at +0x14 (count = 1).
core::Bytes MakeSyntheticCatWithMultiCloth(uint32_t old_sec8, uint32_t mc_count) {
  be::Writer w;
  w.Zeros(0x30);  // header
  // MULTI_CLOTH at 0x30
  const uint32_t mc = 0x30;
  const char magic[12] = {'M', 'U', 'L', 'T', 'I', '_', 'C', 'L', 'O', 'T', 'H', '\0'};
  w.Bytes(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(magic), 12));
  w.U32(0);        // +0x0C
  w.U32(0);        // +0x10
  w.U32(0);        // +0x14
  w.U32(mc_count); // +0x18 count
  w.U32(0x24);     // +0x1C table offset
  w.U32(0xDEAD);   // +0x20 spare offset (must be kept)
  w.U32(0x40);     // +0x24 table entry 0
  w.Zeros(0x10);
  core::Bytes cat = w.Take();
  be::PackIntoU32(cat, 8, old_sec8);
  be::PackIntoU32(cat, 0x14, mc);
  return cat;
}

sheet::Kind2Sheet MakeSyntheticSheet() {
  sheet::Kind2Sheet s;
  s.ring = 0;
  s.axis = 1;
  s.bone = 2;
  s.b3 = 0;
  s.obj = 7;
  s.cols = 3;
  s.segs = 2;
  s.split = 255;
  s.raw9_11 = {0, 0, 0};
  s.flags = 0x180;
  s.coeff = {0.05, 0.015, 0.0, 0.25, 0.02, 0.01, 0.8, 0.3, 0.0, 0.0};
  s.lateral = {0.09, 0.10};
  s.segment = {99.0, 0.045, 0.05};
  s.angle = {-1, 8192, -1};
  s.anchor = {
      sheet::Vec3{0.0, 0.05, 0.10},
      sheet::Vec3{0.0866025, 0.05, -0.05},
      sheet::Vec3{-0.0866025, 0.05, -0.05},
  };
  // 3 * 2 = 6 column-major groups; row 0 has 1 member, row 1 (spare) is empty
  s.offsets.resize(6);
  s.offsets[0] = {sheet::Vec3{0.0, 0.0, 0.0}, sheet::Vec3{0.001, -0.002, 0.003}};
  s.offsets[1] = {};
  s.offsets[2] = {sheet::Vec3{0.0, 0.0, 0.0}};
  s.offsets[3] = {};
  s.offsets[4] = {sheet::Vec3{0.0, 0.0, 0.0}};
  s.offsets[5] = {};
  // 4 members total -> 4 runs (first member has 2 words via more-bit = 1)
  s.map_words = {
      (1u << 24) | 0u | 1u,
      (1u << 24) | 60u,
      (1u << 24) | 120u,
      (1u << 24) | 180u,
      (1u << 24) | 240u,
  };
  s.shapes = {
      sheet::Shape{2, 4, {0.0, -0.05, -0.08, 0.12, 0.09, 0.07}},
      sheet::Shape{6, 2, {1.0, 0.08, -0.01, 0.09, -0.35, 0.02}},
      sheet::Shape{0x82, 7, {0.01, -0.02, 0.08, 0.06, -0.03, 0.35}},
  };
  s.end_entry_8b = {0xFF, 0, 0, 0, 0, 0, 0, 0};
  return s;
}

void TestSyntheticDecodeEncodeAndGuards() {
  std::printf("[synthetic_decode_encode_guards]\n");
  const sheet::Kind2Sheet orig = MakeSyntheticSheet();
  const core::Bytes enc = sheet::EncodeSheet(orig, 0x10);
  CK(enc.size() > 0x60);

  const core::Bytes wrapped = WrapSheetCat(enc, orig.end_entry_8b);
  const sheet::Kind2Sheet dec = sheet::DecodeSheet(wrapped, 0);
  CK(dec.ring == orig.ring);
  CK(dec.axis == orig.axis);
  CK(dec.bone == orig.bone);
  CK(dec.b3 == orig.b3);
  CK(dec.obj == orig.obj);
  CK(dec.cols == orig.cols);
  CK(dec.segs == orig.segs);
  CK(dec.split == orig.split);
  CK(dec.raw9_11 == orig.raw9_11);
  CK(dec.flags == orig.flags);
  CK(dec.lateral.size() == orig.lateral.size());
  CK(dec.segment.size() == orig.segment.size());
  CK(dec.angle == orig.angle);
  CK(dec.anchor.size() == orig.anchor.size());
  CK(dec.offsets.size() == orig.offsets.size());
  CK(dec.map_words == orig.map_words);
  CK(dec.shapes.size() == orig.shapes.size());
  CK(dec.end_entry_8b == orig.end_entry_8b);

  const core::Bytes enc2 = sheet::EncodeSheet(dec, 0x10);
  CK(enc2 == enc);

  // Guard: truncated .cat
  EXPECT_ERR(sheet::DecodeSheet(std::span<const uint8_t>{}, 0), "empty cat");
  core::Bytes trunc8(8, 0);
  EXPECT_ERR(sheet::DecodeSheet(trunc8, 0), "8-byte cat");

  // Guard: base == 0 (no +8 section)
  core::Bytes no_sec(0x40, 0);
  EXPECT_ERR(sheet::DecodeSheet(no_sec, 0), "base == 0");

  // Guard: OOB section pointer
  core::Bytes oob_sec(0x40, 0);
  be::PackIntoU32(oob_sec, 8, 0x400);
  EXPECT_ERR(sheet::DecodeSheet(oob_sec, 0), "OOB section pointer");

  // Guard: truncated directory (missing 0xFF terminator)
  core::Bytes no_term(0x30, 0);
  be::PackIntoU32(no_term, 8, 0x20);
  EXPECT_ERR(sheet::DecodeSheet(no_term, 0), "directory without 0xFF");

  // Guard: OOB entry_index
  EXPECT_ERR(sheet::DecodeSheet(wrapped, 1), "OOB entry_index");

  // Guard: OOB record offset
  core::Bytes oob_rec = wrapped;
  be::PackIntoU32(oob_rec, 0x24, 0xFFFFFF00u);
  EXPECT_ERR(sheet::DecodeSheet(oob_rec, 0), "OOB record offset");

  // Guard: non-zero vanchor (ptr[7] at rec + 0x38 + 28 = 0x54; rec starts at 0x30)
  core::Bytes bad_vanc = wrapped;
  be::PackIntoU32(bad_vanc, 0x30 + 0x54, 0x10);
  EXPECT_ERR(sheet::DecodeSheet(bad_vanc, 0), "non-zero vanchor");

  // Guard: non-zero angular (ptr[8] at rec + 0x58)
  core::Bytes bad_ang = wrapped;
  be::PackIntoU32(bad_ang, 0x30 + 0x58, 0x10);
  EXPECT_ERR(sheet::DecodeSheet(bad_ang, 0), "non-zero angular");

  // Guard: missing vertex map (ptr[4] == 0 at rec + 0x48)
  core::Bytes no_map = wrapped;
  be::PackIntoU32(no_map, 0x30 + 0x48, 0);
  EXPECT_ERR(sheet::DecodeSheet(no_map, 0), "missing vertex map");

  // Guard: OOB lateral pointer (ptr[0] at rec + 0x38)
  core::Bytes oob_lat = wrapped;
  be::PackIntoU32(oob_lat, 0x30 + 0x38, 0x100000);
  EXPECT_ERR(sheet::DecodeSheet(oob_lat, 0), "OOB lateral pointer");

  // Guard: anchor with non-zero w (and -0.0 w)
  {
    core::Bytes bad_w = wrapped;
    const uint32_t anc_ptr = be::Reader(bad_w).U32(0x30 + 0x38 + 12);
    be::PackIntoU32(bad_w, 0x20 + anc_ptr + 12, 0x80000000u);  // -0.0
    EXPECT_ERR(sheet::DecodeSheet(bad_w, 0), "anchor w == -0.0");
  }

  // Guard: PatchCatWithSheet success & atomicity/rejection
  {
    core::Bytes cat = MakeSyntheticCatWithMultiCloth(0, 1);
    const size_t old_sz = cat.size();
    sheet::PatchCatWithSheet(&cat, dec);
    const uint32_t expected_sec = static_cast<uint32_t>((old_sz + 15) / 16 * 16);
    be::Reader rd(cat);
    CK(rd.U32(8) == expected_sec);
    CK(cat.size() % 16 == 0);
    CK(rd.U32(0x30 + 0x18) == 0);  // MULTI_CLOTH count disabled
    CK(rd.U32(0x30 + 0x24) == 0);  // MULTI_CLOTH entry 0 disabled
    CK(rd.U32(0x30 + 0x20) == 0xDEAD);  // spare offset preserved
    const sheet::Kind2Sheet dec_patched = sheet::DecodeSheet(cat, 0);
    CK(sheet::EncodeSheet(dec_patched, 0x10) == enc);
  }
  {
    core::Bytes cat = MakeSyntheticCatWithMultiCloth(0x40, 1);
    const core::Bytes snap = cat;
    EXPECT_ERR(sheet::PatchCatWithSheet(&cat, dec), "PatchCatWithSheet non-zero old +8");
    CK(cat == snap);
  }
  {
    core::Bytes cat = MakeSyntheticCatWithMultiCloth(0, 0);
    const core::Bytes snap = cat;
    EXPECT_ERR(sheet::PatchCatWithSheet(&cat, dec), "PatchCatWithSheet count != 1");
    CK(cat == snap);
  }
  EXPECT_ERR(sheet::PatchCatWithSheet(nullptr, dec), "PatchCatWithSheet null cat");
}

// DecodeXenosRgb: the four formats the suits' specular maps use, on textures small enough to place every block by hand
// (tiled: an 8-byte block's (x, y) is at 8x + 16y, a 16-byte block's at 32x + 16y, a 4-byte texel's at 4x + 16(y & 1) +
// 256(y >> 1) for x < 4).
void TestDecodeXenosRgb() {
  std::printf("[decode_xenos_rgb]\n");
  auto xpr = [](uint32_t fc0, uint32_t fc1, uint32_t w, uint32_t h, uint32_t fc3, core::Bytes data) {
    core::Bytes d(24, 0);
    be::PackIntoU32(d, 0, fc0);
    be::PackIntoU32(d, 4, fc1);
    be::PackIntoU32(d, 8, (w - 1) | ((h - 1) << 13));
    be::PackIntoU32(d, 12, fc3);
    tpr::Xpr x;
    x.res.push_back(tpr::Res{tpr::MakeFourcc("TX2D"), d});
    x.data = std::move(data);
    return x;
  };
  auto at = [](const sheet::RgbImage& i, int x, int y) {
    const size_t o = (size_t(y) * size_t(i.w) + size_t(x)) * 3;
    return std::array<int, 3>{i.rgb[o], i.rgb[o + 1], i.rgb[o + 2]};
  };
  using Rgb = std::array<int, 3>;
  // Colour block: c0, c1 (big-endian 5:6:5), then 2 index bits a texel, the same for all 16.
  auto block = [](core::Bytes& b, size_t o, uint32_t c0, uint32_t c1, uint8_t idx) {
    be::PackIntoU32(b, o, (c0 << 16) | c1);
    for (size_t i = 0; i < 4; ++i) b[o + 4 + i] = uint8_t(idx * 0x55);
  };
  // 8 x 8 texels, blocks (0,0) red, (1,0) green, (0,1) blue, (1,1) index 2 of black to white (c0 <= c1).
  for (const uint32_t fmt : {18u, 19u, 20u}) {
    const bool dxt1 = fmt == 18u;
    const size_t bs = dxt1 ? 8 : 16, dx = dxt1 ? 8 : 32, dy = 16;
    core::Bytes data(64, 0x00);
    if (!dxt1) std::fill(data.begin(), data.end(), uint8_t(0xA5));  // the alpha halves: must not be read as colour
    block(data, 0 * dx + 0 * dy + bs - 8, 0xF800, 0x0000, 0);
    block(data, 1 * dx + 0 * dy + bs - 8, 0x07E0, 0x0000, 0);
    block(data, 0 * dx + 1 * dy + bs - 8, 0x001F, 0x0000, 0);
    block(data, 1 * dx + 1 * dy + bs - 8, 0x0000, 0xFFFF, 2);
    const sheet::RgbImage img = sheet::DecodeXenosRgb(xpr(0x80000000u, fmt | (1u << 6), 8, 8, 0, data), 0);
    CK(img.w == 8 && img.h == 8 && img.rgb.size() == 8u * 8u * 3u);
    if (img.rgb.size() != 8u * 8u * 3u) continue;
    CK((at(img, 0, 0) == Rgb{255, 0, 0} && at(img, 3, 3) == Rgb{255, 0, 0}));
    CK((at(img, 4, 0) == Rgb{0, 255, 0} && at(img, 7, 3) == Rgb{0, 255, 0}));
    CK((at(img, 0, 4) == Rgb{0, 0, 255} && at(img, 3, 7) == Rgb{0, 0, 255}));
    // DXT1 with c0 <= c1 has three colours (index 2 is the middle); DXT3 and DXT5 always have four (index 2 is a third).
    const int v = dxt1 ? 127 : 85;
    CKF((at(img, 5, 5) == Rgb{v, v, v}), "format %u index 2: %d, want %d", fmt, at(img, 5, 5)[0], v);
  }
  {
    core::Bytes data(512, 0);
    auto texel = [&](size_t o, uint8_t r, uint8_t g, uint8_t b) { data[o] = 9, data[o + 1] = r, data[o + 2] = g, data[o + 3] = b; };
    texel(0, 1, 2, 3);
    texel(12, 4, 5, 6);         // (3, 0)
    texel(16, 7, 8, 9);         // (0, 1)
    texel(256 + 4, 10, 11, 12);  // (1, 2)
    texel(256 + 16, 13, 14, 15);  // (0, 3)
    constexpr uint32_t kArgb = (2u << 1) | (1u << 4) | (0u << 7), kAbgr = (0u << 1) | (1u << 4) | (2u << 7);
    const sheet::RgbImage img = sheet::DecodeXenosRgb(xpr(0x80000000u, 6u | (2u << 6), 4, 4, kArgb, data), 0);
    CK((at(img, 0, 0) == Rgb{1, 2, 3} && at(img, 3, 0) == Rgb{4, 5, 6} && at(img, 0, 1) == Rgb{7, 8, 9}));
    CK((at(img, 1, 2) == Rgb{10, 11, 12} && at(img, 0, 3) == Rgb{13, 14, 15}));
    CK((at(sheet::DecodeXenosRgb(xpr(0x80000000u, 6u | (2u << 6), 4, 4, kAbgr, data), 0), 3, 0) == Rgb{6, 5, 4}));
    EXPECT_ERR(sheet::DecodeXenosRgb(xpr(0u, 6u | (2u << 6), 4, 4, kArgb, data), 0), "linear 8_8_8_8");
    EXPECT_ERR(sheet::DecodeXenosRgb(xpr(0x80000000u, 6u | (1u << 6), 4, 4, kArgb, data), 0), "8_8_8_8 in 8-in-16");
    EXPECT_ERR(sheet::DecodeXenosRgb(xpr(0x80000000u, 6u | (2u << 6), 4, 4, kArgb, core::Bytes(256, 0)), 0), "short data");
    EXPECT_ERR(sheet::DecodeXenosRgb(xpr(0x80000000u, 4u | (2u << 6), 4, 4, kArgb, data), 0), "5_6_5");
    EXPECT_ERR(sheet::DecodeXenosRgb(xpr(0x80000000u, 6u | (2u << 6), 4, 4, kArgb, data), 1), "texture 1 of 1");
  }
}

// PackLargeRgba: a 1024 x 1024 tiled 8_8_8_8 texture whose 4 x 4 blocks each hold two colours DXT1 can store exactly, other
// ones in every block, comes back through DecodeXenosRgb texel for texel (within 1: the decoder widens 5 and 6 bits by *255/31
// and *255/63, the GPU and the encoder by repeating the top bits) (so the block order, the byte order and the index
// bits are right); a smooth one comes back close; what is no such texture stays or is refused.
void TestPackLargeRgba() {
  std::printf("[pack_large_rgba]\n");
  constexpr uint32_t kSide = 1024;
  constexpr uint32_t kArgb = 0xC14u;
  auto desc = [](uint32_t fc0, uint32_t fc1, uint32_t w, uint32_t h, uint32_t fc3) {
    core::Bytes d(24, 0);
    be::PackIntoU32(d, 0, fc0);
    be::PackIntoU32(d, 4, fc1);
    be::PackIntoU32(d, 8, (w - 1) | ((h - 1) << 13));
    be::PackIntoU32(d, 12, fc3);
    return d;
  };
  auto decode = [](const core::TexSpan& t) {
    tpr::Xpr x;
    x.res.push_back(tpr::Res{tpr::MakeFourcc("TX2D"), t.desc});
    x.data = t.span;
    return sheet::DecodeXenosRgb(x, 0);
  };
  // Where each texel lies in the tiled data, asked of the decoder: every texel holds its own number.
  core::TexSpan where;
  where.desc = desc(0x80000000u, 0x086u, kSide, kSide, kArgb);
  where.span.assign(size_t(kSide) * kSide * 4, 0xFF);
  for (uint32_t i = 0; i < kSide * kSide; ++i) {
    for (int ch = 0; ch < 3; ++ch) where.span[size_t(i) * 4 + 1 + ch] = uint8_t(i >> (16 - 8 * ch));
  }
  const sheet::RgbImage at = decode(where);
  CK(at.w == int(kSide) && at.h == int(kSide));
  auto make = [&](auto&& colour) {
    core::TexSpan t = where;
    for (uint32_t y = 0; y < kSide; ++y) {
      for (uint32_t x = 0; x < kSide; ++x) {
        const size_t p = (size_t(y) * kSide + x) * 3;
        const size_t i = (size_t(at.rgb[p]) << 16) | (size_t(at.rgb[p + 1]) << 8) | at.rgb[p + 2];
        const std::array<uint8_t, 3> c = colour(x, y);
        for (size_t ch = 0; ch < 3; ++ch) t.span[i * 4 + 1 + ch] = c[ch];
      }
    }
    return t;
  };
  auto wide = [](uint32_t r5, uint32_t g6, uint32_t b5) {
    return std::array<uint8_t, 3>{uint8_t((r5 << 3) | (r5 >> 2)), uint8_t((g6 << 2) | (g6 >> 4)), uint8_t((b5 << 3) | (b5 >> 2))};
  };
  const core::TexSpan exact = make([&](uint32_t x, uint32_t y) {
    const uint32_t bx = x / 4, by = y / 4;
    const bool second = ((x & 3) * 3 + (y & 3) * 5 + bx) % 7 < 3;  // no symmetry inside a block
    return second ? wide(by % 32, (bx * 3 + by) % 64, (bx / 32) % 32) : wide(bx % 32, by % 64, (by / 8) % 32);
  });
  // A small texture and a large one that is DXT1 already go through as they are.
  core::TexSpan small, dxt1;
  small.desc = desc(0x80000000u, 0x086u, 512, 1024, kArgb);
  small.span.assign(512u * 1024u * 4u, 0x40);
  dxt1.desc = desc(0x80000000u, 0x052u, kSide, kSide, 0xD10u);
  dxt1.span.assign(size_t(kSide) * kSide / 2, 0x33);
  std::vector<core::TexSpan> v{small, exact, dxt1};
  v[1].desc.insert(v[1].desc.begin(), 28, 0x5A);  // the files' descriptors have 28 bytes before the fetch constant
  v[1].base = 0x1234;
  sheet::PackLargeRgba(v);
  CK(v.size() == 3 && v[0].span == small.span && v[0].desc == small.desc && v[2].span == dxt1.span && v[2].desc == dxt1.desc);
  CK(v[1].span.size() == size_t(kSide) * kSide / 2);  // an eighth of 4 MiB
  CK(v[1].base == 0x1234 && v[1].desc.size() == 52 && std::count(v[1].desc.begin(), v[1].desc.begin() + 28, 0x5A) == 28);
  core::TexSpan packed = v[1];
  packed.desc.erase(packed.desc.begin(), packed.desc.begin() + 28);
  const sheet::RgbImage want = decode(exact), got = decode(packed);
  CK(got.w == want.w && got.h == want.h && got.rgb.size() == want.rgb.size());
  size_t wrong = 0;
  for (size_t i = 0; i < want.rgb.size() && i < got.rgb.size(); ++i) wrong += std::abs(int(want.rgb[i]) - int(got.rgb[i])) > 1;
  CKF(wrong == 0, "%zu of %zu colour bytes differ by more than 1", wrong, want.rgb.size());
  {  // a smooth ramp: within a few steps of 8 bits everywhere
    const core::TexSpan ramp = make([](uint32_t x, uint32_t y) {
      return std::array<uint8_t, 3>{uint8_t(x / 4), uint8_t(y / 4), uint8_t((x + y) / 8)};
    });
    std::vector<core::TexSpan> r{ramp};
    sheet::PackLargeRgba(r);
    const sheet::RgbImage a = decode(ramp), b = decode(r[0]);
    int worst = 0;
    for (size_t i = 0; i < a.rgb.size() && i < b.rgb.size(); ++i) worst = std::max(worst, std::abs(int(a.rgb[i]) - int(b.rgb[i])));
    CKF(worst > 0 && worst <= 8, "the ramp's worst byte is %d off", worst);
  }
  // Refused, not written wrong: one see-through texel, mip levels, another byte order, linear data, short data.
  auto refuse = [&](auto&& change, const char* what) {
    std::vector<core::TexSpan> r{exact};
    change(r[0]);
    EXPECT_ERR(sheet::PackLargeRgba(r), what);
  };
  refuse([](core::TexSpan& t) { t.span[4 * 777] = 254; }, "a see-through texel");
  refuse([](core::TexSpan& t) { t.mip = 0x1000; }, "mip levels");
  refuse([](core::TexSpan& t) { be::PackIntoU32(t.desc, 12, 0xD10u); }, "another channel order");
  refuse([](core::TexSpan& t) { be::PackIntoU32(t.desc, 0, 0u); }, "linear data");
  refuse([](core::TexSpan& t) { t.span.pop_back(); }, "short data");
}

void TestGeometryPrimitives() {
  std::printf("[geometry_primitives]\n");
  // ShapeSd exact pins vs Python retail_sheet.shape_sd
  struct SdCase {
    uint8_t kind;
    std::array<double, 6> params;
    sheet::Vec3 pt;
    double expect;
  };
  const SdCase cases[] = {
      {4, {0.0, -0.05, -0.08, 0.12, 0.09, 0.07}, {0.04, -0.02, -0.01}, 0x1.fd33f0d0cf226p-8},
      {4, {0.0, -0.05, -0.08, 0.12, 0.09, 0.07}, {0.15, 0.05, 0.02}, 0x1.9f359a978279cp-4},
      {2, {1.0, 0.08, -0.01, 0.09, -0.35, 0.02}, {0.18, -0.10, -0.01}, 0x1.47ae147ae1478p-7},
      {2, {1.0, 0.08, -0.01, 0.09, -0.35, 0.02}, {0.08, 0.10, -0.01}, -0x1.47ae147ae1478p-7},
      {2, {0.0, -0.01, 0.02, 0.05, -0.10, 0.10}, {0.15, 0.02, 0.02}, 0x1.10494c108647cp-7},
      {2, {2.0, 0.03, -0.04, 0.06, -0.20, 0.20}, {0.03, -0.04, -0.30}, 0x1.47ae147ae1478p-5},
      {7, {0.01, -0.02, 0.08, 0.06, -0.03, 0.35}, {0.10, -0.02, 0.16}, 0x1.47ae147ae147cp-6},
      {7, {0.01, -0.02, 0.08, 0.06, -0.03, 0.35}, {0.01, -0.02, -0.10}, -0x1.47ae147ae1478p-7},
      {7, {0.01, -0.02, 0.08, 0.06, -0.03, 0.35}, {0.01, -0.02, 0.45}, 0x1.47ae147ae1480p-5},
  };
  for (size_t i = 0; i < std::size(cases); ++i) {
    const double got = sheet::ShapeSd(cases[i].kind, cases[i].params, cases[i].pt);
    CKF(std::fabs(got - cases[i].expect) <= 1e-15, "ShapeSd[%zu] kind=%u got=%.17g expect=%.17g", i, cases[i].kind,
        got, cases[i].expect);
  }
  EXPECT_ERR(sheet::ShapeSd(3, {}, {0, 0, 0}), "ShapeSd unsupported kind 3");

  // SectorIndex: all 8 sectors + wrap + NaN
  CK(sheet::SectorIndex(0.0) == 0);
  CK(sheet::SectorIndex(-25.0) == 0);
  CK(sheet::SectorIndex(24.999) == 0);
  CK(sheet::SectorIndex(25.0) == 1);
  CK(sheet::SectorIndex(65.0) == 2);
  CK(sheet::SectorIndex(115.0) == 3);
  CK(sheet::SectorIndex(155.0) == 4);
  CK(sheet::SectorIndex(180.0) == 4);
  CK(sheet::SectorIndex(-180.0) == 4);
  CK(sheet::SectorIndex(-155.1) == 4);
  CK(sheet::SectorIndex(-155.0) == 5);
  CK(sheet::SectorIndex(-115.0) == 6);
  CK(sheet::SectorIndex(-65.0) == 7);
  CK(sheet::SectorIndex(std::numeric_limits<double>::quiet_NaN()) == -1);

  // MirrorMargin
  const sheet::Shape thigh_l{6, 2, {1.0, 0.08, -0.01, 0.09, -0.35, 0.02}};
  const sheet::Shape thigh_r{12, 2, {1.0, -0.08, -0.01, 0.09, -0.35, 0.02}};
  CK(std::fabs(sheet::MirrorMargin(thigh_l, thigh_r) - 0.002) <= 1e-15);
  sheet::Shape thigh_r_bad = thigh_r;
  thigh_r_bad.params[3] = 0.095;  // |r3 - r4| = 0.005 -> margin = -0.003
  CK(std::fabs(sheet::MirrorMargin(thigh_l, thigh_r_bad) - (-0.003)) <= 1e-15);
  sheet::Shape thigh_r_x = thigh_r;
  thigh_r_x.params[1] = -0.075;  // |v1_a + v1_b| = 0.005 -> margin = -0.002
  CK(std::fabs(sheet::MirrorMargin(thigh_l, thigh_r_x) - (-0.002)) <= 1e-15);

  // CapsuleClearance
  const std::array<double, 6> cap_p = {1.0, 0.08, -0.01, 0.09, -0.35, 0.02};
  const std::vector<sheet::Vec3> skin = {
      {0.08, 0.10, -0.01},   // outside span y > 0.02
      {0.15, -0.10, -0.01},  // inside span: radial = 0.07 -> clearance = 0.02
      {0.16, -0.20, -0.01},  // inside span: radial = 0.08 -> clearance = 0.01 (min)
      {0.08, -0.50, -0.01},  // outside span y < -0.35
  };
  CK(std::fabs(sheet::CapsuleClearance(cap_p, skin) - 0.01) <= 1e-15);
  const std::vector<sheet::Vec3> no_span = {{0.08, 0.10, -0.01}};
  CK(std::isnan(sheet::CapsuleClearance(cap_p, no_span)));

  // RayHits: hit, multi-layer max t, oblique hit, miss, zero-radius
  const std::vector<std::array<sheet::Vec3, 3>> tris = {
      {sheet::Vec3{0.20, -0.1, 0.10}, sheet::Vec3{-0.20, -0.1, 0.10}, sheet::Vec3{0.00, 0.2, 0.10}},
      {sheet::Vec3{0.20, -0.1, 0.15}, sheet::Vec3{-0.20, -0.1, 0.15}, sheet::Vec3{0.00, 0.2, 0.15}},
  };
  const std::vector<sheet::Vec3> rpts = {
      {0.0, 0.0, 0.05},
      {0.02, 0.05, 0.08},
      {0.0, 0.5, 0.05},
      {0.0, 0.0, 0.0},
  };
  const auto rh = sheet::RayHits(rpts, tris);
  CK(rh.size() == 4);
  CKF(BitEq(rh[0], 0x1.3333333333333p-3), "RayHits[0] got=%.17g", rh[0]);
  CKF(std::fabs(rh[1] - 0x1.3ca78e19fe93cp-3) <= 1e-15, "RayHits[1] got=%.17g", rh[1]);
  CK(std::isnan(rh[2]));
  CK(std::isnan(rh[3]));

  // DeriveClosed + EdgePoints + StandoffTable
  const std::vector<std::vector<sheet::Vec3>> rows = {
      {{0.0, 0.0, 0.10}, {0.10, 0.0, 0.0}, {0.0, 0.0, -0.10}, {-0.10, 0.0, 0.0}},
      {{0.0, -0.05, 0.10}, {0.10, -0.05, 0.0}, {0.0, -0.05, -0.10}, {-0.10, -0.05, 0.0}},
  };
  const auto drv = sheet::DeriveClosed(rows);
  CK(drv.segment.size() == 4 && drv.lateral.size() == 2 && drv.anchor.size() == 4);
  for (int c = 0; c < 4; ++c) {
    CK(std::fabs(drv.segment[c] - 0.05) <= 1e-15);
    CK(std::fabs(drv.anchor[c][1] - 0.05) <= 1e-15);
  }
  const auto ep = sheet::EdgePoints(rows, drv.anchor);
  // 2*4 ring edges + 4*2 column edges = 16 edges * 9 samples = 144
  CK(ep.size() == 144);

  std::map<int, sheet::BoneFrame> frames;
  frames[2] = sheet::BoneFrame{{0, 0, 0}, {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}};
  const std::vector<sheet::Shape> one_sphere = {sheet::Shape{2, 4, {0, 0, 0, 0.05, 0.05, 0.05}}};
  const auto tbl = sheet::StandoffTable(one_sphere, rows, frames);
  CK(tbl.size() == 2);
  CK(std::fabs(tbl[0][0] - 0.05) <= 1e-15);  // front (0,0,0.10) is 0.05 outside r=0.05 sphere
  CK(std::fabs(tbl[0][2] - 0.05) <= 1e-15);  // side +x
  CK(std::fabs(tbl[0][4] - 0.05) <= 1e-15);  // back
  CK(std::fabs(tbl[0][6] - 0.05) <= 1e-15);  // side -x
  CK(std::isnan(tbl[0][1]));                 // empty sector -> NaN
}

void TestNelderMeadPins() {
  std::printf("[nelder_mead_pins]\n");
  // 1. 2-D Rosenbrock pinned bit-for-bit vs Python retail_sheet.nelder_mead
  {
    auto rosen = [](std::span<const double> x) -> double {
      const double a = 1.0 - x[0];
      const double b = x[1] - x[0] * x[0];
      return a * a + 100.0 * (b * b);
    };
    const double x0[2] = {-1.2, 1.0};
    const double step[2] = {0.2, 0.2};
    const auto r = sheet::NelderMead(rosen, x0, step, 3000, 1e-14);
    CKF(r.evals == 211, "Rosenbrock evals=%d want=211", r.evals);
    CKF(r.x.size() == 2 && BitEq(r.x[0], 0x1.fffffea7e9446p-1), "Rosenbrock x[0]=%a want=%a",
        r.x.empty() ? 0.0 : r.x[0], 0x1.fffffea7e9446p-1);
    CKF(r.x.size() == 2 && BitEq(r.x[1], 0x1.fffffd49d9d41p-1), "Rosenbrock x[1]=%a want=%a",
        r.x.size() < 2 ? 0.0 : r.x[1], 0x1.fffffd49d9d41p-1);
    CKF(BitEq(r.fval, 0x1.dc6b021951f14p-50), "Rosenbrock fval=%a want=%a", r.fval, 0x1.dc6b021951f14p-50);
  }

  // 2. 5-D ellipsoid objective pinned bit-for-bit vs Python retail_sheet.nelder_mead
  {
    const std::array<sheet::Vec3, 6> pts = {{
        {0.00, 0.01, -0.10},
        {0.05, 0.02, -0.09},
        {-0.05, 0.02, -0.09},
        {0.08, -0.02, -0.06},
        {-0.08, -0.02, -0.06},
        {0.00, -0.05, -0.11},
    }};
    const std::array<sheet::Vec3, 5> edges = {{
        {0.00, 0.01, -0.16},
        {0.14, 0.00, -0.10},
        {-0.14, 0.00, -0.10},
        {0.00, 0.08, -0.12},
        {0.00, -0.12, -0.12},
    }};
    auto ellip_obj = [&](std::span<const double> x) -> double {
      const std::array<double, 6> v = {0.0, x[0], x[1], std::fabs(x[2]), std::fabs(x[3]), std::fabs(x[4])};
      double sd_t_max = -std::numeric_limits<double>::infinity();
      for (const auto& p : pts) sd_t_max = std::max(sd_t_max, sheet::ShapeSd(4, v, p));
      double sd_e_min = std::numeric_limits<double>::infinity();
      for (const auto& p : edges) sd_e_min = std::min(sd_e_min, sheet::ShapeSd(4, v, p));
      const double pen_t = std::max(sd_t_max + 0.005, 0.0);
      const double pen_e = std::max(0.002 - sd_e_min, 0.0);
      const double vol = std::fabs(x[2]) + std::fabs(x[3]) + std::fabs(x[4]);
      return vol + 50.0 * pen_t + 50.0 * pen_e;
    };
    const double x0[5] = {0.015, -0.11, 0.10, 0.03, 0.03};
    const double step[5] = {0.01, 0.01, 0.02, 0.01, 0.01};
    const auto r = sheet::NelderMead(ellip_obj, x0, step, 3000, 1e-14);
    const double want_x[5] = {
        -0x1.1e8d5274d826ep-6,
        -0x1.48dce855ef667p-4,
        0x1.9094c962bc5d6p-4,
        0x1.a5b0bd2fbc5ecp-5,
        0x1.7d9cc1e023a9fp-5,
    };
    CKF(r.evals == 5032, "Ellip5 evals=%d want=5032", r.evals);
    CK(r.x.size() == 5);
    for (int i = 0; i < 5; ++i) {
      CKF(BitEq(r.x[i], want_x[i]), "Ellip5 x[%d]=%a want=%a", i, r.x[i], want_x[i]);
    }
    CKF(BitEq(r.fval, 0x1.911dc4755630ep-3), "Ellip5 fval=%a want=%a", r.fval, 0x1.911dc4755630ep-3);
  }

  // 3. Guards + NaN-safe sort
  const double x0[2] = {1.0, 2.0};
  const double step1[1] = {0.1};
  EXPECT_ERR(sheet::NelderMead([](std::span<const double>) { return 0.0; }, {}, {}), "empty x0");
  EXPECT_ERR(sheet::NelderMead([](std::span<const double>) { return 0.0; }, x0, step1), "mismatched step");
  auto nan_fn = [](std::span<const double> x) -> double {
    if (x[0] > 0.5) return std::numeric_limits<double>::quiet_NaN();
    return x[0] * x[0] + x[1] * x[1];
  };
  const double step2[2] = {0.1, 0.1};
  const auto rnan = sheet::NelderMead(nan_fn, x0, step2, 20, 1e-14);
  CK(rnan.x.size() == 2);
}

void TestSyntheticBindPoints() {
  std::printf("[synthetic_bind_points]\n");
  // Minimal core::Model with bone 2 in channel_map so SheetBindPoints validates bone 2.
  // Build a minimal valid .cat with type-2 map containing (0x9002 -> obj 0) and a minimal .tpr with 1 Hie node (id 0).
  be::Writer catw;
  catw.Zeros(0x20);
  // Directory at 0x20: active=1, pad=0, type=2, pad=0, off=0x30; then terminator active=0
  catw.U8(1);
  catw.U8(0);
  catw.U8(2);
  catw.U8(0);
  catw.U32(0x30);
  catw.Zeros(8);
  // Type-2 map at 0x30: 0x9002 -> node 0, end 0x00
  catw.U8(0x90);
  catw.U8(0x02);
  catw.U8(0x00);
  catw.U8(0x00);
  catw.Zeros(12);
  core::Bytes cat_bytes = catw.Take();
  be::PackIntoU32(cat_bytes, 4, 0x20);

  // Minimal USER blobs in XPR2 order: [0] dummy, [1] MdlGeo, [2] MdlInfo, [3] Hie
  std::vector<double> eye(16, 0.0);
  eye[0] = eye[5] = eye[10] = eye[15] = 1.0;
  std::vector<tpr::Node> nodes = {tpr::Node::FromFloats(eye, 0, -1, {})};
  tpr::Xpr x;
  x.res.push_back({tpr::MakeFourcc("USER"), core::Bytes(16, 0)});
  x.res.push_back({tpr::MakeFourcc("USER"), tpr::BuildMdlGeo({})});
  x.res.push_back({tpr::MakeFourcc("USER"), tpr::BuildMdlInfo({})});
  x.res.push_back({tpr::MakeFourcc("USER"), tpr::BuildHie(nodes)});
  const core::Bytes tpr_bytes = x.Build(1);

  const core::Model m = core::LoadModel("synth.tpr", tpr_bytes, std::make_shared<core::Bytes>(cat_bytes));

  sheet::Kind2Sheet s;
  s.ring = 0;
  s.axis = 1;
  s.bone = 2;
  s.obj = 0;
  s.cols = 6;
  s.segs = 3;
  s.split = 255;
  s.flags = 0x180;
  s.coeff = {0.05, 0.015, 0.0, 0.25, 0.02, 0.01, 0.8, 0.3, 0.0, 0.0};
  s.lateral = {0.09, 0.10, 0.11};
  s.segment = {99.0, 0.045, 0.05, 0.055, 99.0, 0.048};
  s.angle = {-1, 8192, -1, 24576, -1, 0};
  const double kTwoPi = 6.283185307179586;
  for (int c = 0; c < 6; ++c) {
    const double ang = kTwoPi * c / 6.0;
    s.anchor.push_back({0.10 * num::Sin(ang), 0.05, 0.10 * num::Cos(ang)});
  }

  const auto bp = sheet::SheetBindPoints(m, s);
  CK(bp.size() == 4);
  for (const auto& row : bp) CK(row.size() == 6);
  // Check against exact Python reference values at row 1, row 2, row 3
  const sheet::Vec3 want_r1c0 = {-0.004364923980533368, 0.01769945138072259, 0.135098599923504};
  const sheet::Vec3 want_r3c0 = {-0.0067665738346327905, -0.06123396386765651, 0.16538037312768894};
  const sheet::Vec3 want_r3c3 = {-0.04525443237954796, -0.07707558573204161, -0.10991487669821068};
  for (int k = 0; k < 3; ++k) {
    CKF(std::fabs(bp[1][0][k] - want_r1c0[k]) < 1e-13, "bp[1][0][%d] diff=%.3e", k, bp[1][0][k] - want_r1c0[k]);
    CKF(std::fabs(bp[3][0][k] - want_r3c0[k]) < 1e-13, "bp[3][0][%d] diff=%.3e", k, bp[3][0][k] - want_r3c0[k]);
    CKF(std::fabs(bp[3][3][k] - want_r3c3[k]) < 1e-13, "bp[3][3][%d] diff=%.3e", k, bp[3][3][k] - want_r3c3[k]);
  }
}

void TestRealGameSheets(bool dump_bind) {
  const std::string gdir = GetEnvStr("DOA4_SUITCONV_GAME_DIR");
  if (gdir.empty()) {
    ++g_skipped;
    std::printf("[real_game_sheets] SKIPPED (DOA4_SUITCONV_GAME_DIR not set)\n");
    return;
  }
  std::printf("[real_game_sheets]\n");
  std::string err;
  const std::array<sc::EntryRef, 4> want = {sc::LeiRefTpr(), sc::LeiRefCat(), sc::AyaRefTpr(), sc::AyaRefCat()};
  auto set = sc::InputSet::Open(fs::path(), fs::path(gdir), {}, want, &err);
  CKF(set != nullptr, "InputSet::Open failed: %s", err.c_str());
  if (!set) return;

  const auto lei_tpr = set->Read(sc::LeiRefTpr());
  const auto lei_cat = set->Read(sc::LeiRefCat());
  const auto aya_tpr = set->Read(sc::AyaRefTpr());
  const auto aya_cat = set->Read(sc::AyaRefCat());
  CK(lei_tpr && lei_cat && aya_tpr && aya_cat);
  if (!lei_tpr || !lei_cat || !aya_tpr || !aya_cat) return;

  // 1. lei02.cat (#95): DecodeSheet -> EncodeSheet round-trip for entry 0 and entry 1
  for (size_t ei = 0; ei < 2; ++ei) {
    const auto s = sheet::DecodeSheet(*lei_cat, ei);
    const auto enc = sheet::EncodeSheet(s, 0x10);
    const auto wrapped = WrapSheetCat(enc, s.end_entry_8b);
    const auto s2 = sheet::DecodeSheet(wrapped, 0);
    const auto enc2 = sheet::EncodeSheet(s2, 0x10);
    CKF(enc2 == enc, "lei02 entry %zu round-trip exact (%zu B)", ei, enc.size());
  }
  const auto lei_s0 = sheet::DecodeSheet(*lei_cat, 0);
  CK(lei_s0.ring == 0 && lei_s0.cols == 24 && lei_s0.segs == 13 && lei_s0.shapes.size() == 5);
  {
    const auto m_lei = core::LoadModel("lei02.tpr", *lei_tpr, lei_cat);
    const auto frames = sheet::SheetFrames(m_lei, lei_s0.bone, true);
    CK(frames.count(0) && frames.count(2) && frames.count(6) && frames.count(12));
    CK(frames.count(0x82) && frames.count(0x86));
    const auto cm = core::ChannelMapOf(m_lei);
    const auto H = m_lei.joint.At(cm.out.At(0x9000 + lei_s0.bone));
    const auto rows = sheet::SheetMeshRows(m_lei, lei_s0, H);
    CK(rows.size() == 13 && rows[0].size() == 24);
    const auto drv = sheet::DeriveClosed(rows);
    CK(drv.segment.size() == 24 && drv.lateral.size() == 13 && drv.anchor.size() == 24);
    const auto tbl = sheet::StandoffTable(lei_s0.shapes, rows, frames);
    CK(tbl.size() == 13);
    CK(!sheet::CopyObjects(*lei_cat).empty());
  }

  // 2. aya03.cat (#123): DecodeSheet -> EncodeSheet round-trip + SheetBindPoints
  const auto aya_s0 = sheet::DecodeSheet(*aya_cat, 0);
  CK(aya_s0.ring == 0 && aya_s0.cols == 22 && aya_s0.segs == 5 && aya_s0.shapes.size() == 4);
  {
    const auto enc = sheet::EncodeSheet(aya_s0, 0x10);
    const auto wrapped = WrapSheetCat(enc, aya_s0.end_entry_8b);
    const auto s2 = sheet::DecodeSheet(wrapped, 0);
    const auto enc2 = sheet::EncodeSheet(s2, 0x10);
    CKF(enc2 == enc, "aya03 entry 0 round-trip exact (%zu B)", enc.size());
  }
  {
    const auto m_aya = core::LoadModel("aya03.tpr", *aya_tpr, aya_cat);
    const auto bp = sheet::SheetBindPoints(m_aya, aya_s0);
    CK(bp.size() == 6 && bp[0].size() == 22);
    for (int c = 0; c < 22; ++c) {
      for (int k = 0; k < 3; ++k) CK(BitEq(bp[0][c][k], aya_s0.anchor[c][k]));
    }
    bool all_finite = true;
    for (const auto& row : bp)
      for (const auto& p : row)
        for (int k = 0; k < 3; ++k) all_finite = all_finite && std::isfinite(p[k]);
    CK(all_finite);
    if (dump_bind) {
      for (size_t r = 0; r < bp.size(); ++r)
        for (size_t c = 0; c < bp[r].size(); ++c)
          std::printf("BIND aya03 %zu %zu %.17g %.17g %.17g\n", r, c, bp[r][c][0], bp[r][c][1], bp[r][c][2]);
    }
  }
}

void TestRealOracle041Dxt1AndG1() {
  const std::string o41 = GetEnvStr("DOA4_SUITCONV_ORACLE041_DIR");
  if (o41.empty()) {
    ++g_skipped;
    std::printf("[real_oracle041_dxt1_g1] SKIPPED (DOA4_SUITCONV_ORACLE041_DIR not set)\n");
    return;
  }
  std::printf("[real_oracle041_dxt1_g1]\n");
  const auto tpr_b = ReadFileBytes(fs::path(o41) / "vle_sk_h_0.tpr");
  const auto cat_b = ReadFileBytes(fs::path(o41) / "vle_sk_h_0.cat");
  CK(tpr_b.has_value() && cat_b.has_value());
  if (!tpr_b || !cat_b) return;

  const auto img18 = sheet::DecodeXenosDxt1(*tpr_b, 18);
  const auto img20 = sheet::DecodeXenosDxt1(*tpr_b, 20);
  CK(img18.w == 512 && img18.h == 256 && img18.rgb.size() == 512u * 256u * 3u);
  CK(img20.w == 512 && img20.h == 256 && img20.rgb.size() == 512u * 256u * 3u);

  // Count bikini print vertices on obj 7 decl 2 for tex 18 and tex 20 (matching s5_regions.py)
  const auto m = core::LoadModel("vle_sk_h_0.tpr", *tpr_b, std::make_shared<core::Bytes>(*cat_b));
  const auto& g = m.geo[7];
  const auto& dc = g.decls[2];
  const uint32_t nv = dc.head[5];
  const auto [vb_base, vb_sz] = tpr::BufSpan(m.vbs[dc.Vb()]);
  (void)vb_sz;
  const tpr::DeclElem* ue = nullptr;
  for (size_t i = 0; i + 1 < dc.elems.size(); ++i) {
    if (dc.elems[i].a == 0 && dc.elems[i].e == 5 && dc.elems[i].f == 0) {
      ue = &dc.elems[i];
      break;
    }
  }
  CK(ue != nullptr);
  if (ue) {
    const auto [ib_base, ib_sz] = tpr::BufSpan(m.ibs[dc.head[2]]);
    (void)ib_sz;
    const auto idx = be::Reader(m.x.data).U16s(ib_base, dc.head[3]);
    std::vector<int> tex_of_v(nv, -1);
    for (const auto& mm : g.meshes) {
      const auto mw = tpr::MeshWords(mm);
      if (mw[2] != 2) continue;
      const auto tx = static_cast<int>(tpr::MeshTextures(mm)[0].texture);
      const auto tris = core::StripTris(std::span<const uint16_t>(idx.data() + mw[4], mw[5]));
      for (const auto& t : tris) {
        tex_of_v[t[0]] = tx;
        tex_of_v[t[1]] = tx;
        tex_of_v[t[2]] = tx;
      }
    }
    int print18 = 0, print20 = 0;
    for (uint32_t j = 0; j < nv; ++j) {
      const int ti = tex_of_v[j];
      if (ti != 18 && ti != 20) continue;
      const auto uv = tpr::DecodeElem(m.x.data, int64_t(vb_base) + int64_t(j) * int64_t(dc.Stride()) + int64_t(ue->b), ue->c);
      const auto rgb = sheet::SampleNearestTexel(ti == 18 ? img18 : img20, uv.v[0], uv.v[1]);
      const int r = rgb[0], gr = rgb[1];
      const bool is_print = (r - gr > 90) || (gr > r + 10);
      if (is_print) {
        if (ti == 18) ++print18;
        else ++print20;
      }
    }
    CKF(print18 == 46, "vle_sk_h tex 18 print vertices=%d want=46", print18);
    CKF(print20 == 0, "vle_sk_h tex 20 print vertices=%d want=0", print20);
  }

  // ReadG1Cloth & CopyObjects on oracle_041 vle_sk_h_0.cat
  const auto g1 = sheet::ReadG1Cloth(*cat_b);
  CK(g1.obj_id == 7);
  CK(!g1.nodes.empty() && g1.writes.size() == g1.nodes.size() && !g1.faces.empty());
  const auto copies = sheet::CopyObjects(*cat_b);
  CK(!copies.empty());
}

void TestRealOracle042SheetsAndBindPoints(bool dump_bind) {
  const std::string o42 = GetEnvStr("DOA4_SUITCONV_ORACLE042_DIR");
  if (o42.empty()) {
    ++g_skipped;
    std::printf("[real_oracle042_sheets_bind] SKIPPED (DOA4_SUITCONV_ORACLE042_DIR not set)\n");
    return;
  }
  std::printf("[real_oracle042_sheets_bind]\n");

  for (const char* stem : {"vle_sk_h_0", "vay_sk_d_0"}) {
    const auto tpr_b = ReadFileBytes(fs::path(o42) / (std::string(stem) + ".tpr"));
    const auto cat_b = ReadFileBytes(fs::path(o42) / (std::string(stem) + ".cat"));
    CKF(tpr_b.has_value() && cat_b.has_value(), "Read %s", stem);
    if (!tpr_b || !cat_b) continue;
    const auto s = sheet::DecodeSheet(*cat_b, 0);
    const auto enc = sheet::EncodeSheet(s, 0x10);
    const uint32_t sec_at = be::Reader(*cat_b).U32(8);
    const bool in_bounds = sec_at <= cat_b->size() && 0x10u <= cat_b->size() - sec_at &&
                           enc.size() <= cat_b->size() - sec_at - 0x10u;
    CK(in_bounds);
    if (in_bounds) {
      const bool exact = std::equal(enc.begin(), enc.end(), cat_b->begin() + sec_at + 0x10);
      CKF(exact, "%s EncodeSheet byte-exact vs oracle_042 (%zu B)", stem, enc.size());
    }

    if (std::strcmp(stem, "vay_sk_d_0") == 0) {
      const auto m = core::LoadModel("vay_sk_d_0.tpr", *tpr_b, std::make_shared<core::Bytes>(*cat_b));
      const auto bp = sheet::SheetBindPoints(m, s);
      CK(bp.size() == 8 && bp[0].size() == 18);
      for (int c = 0; c < 18; ++c) {
        for (int k = 0; k < 3; ++k) CK(BitEq(bp[0][c][k], s.anchor[c][k]));
      }
      if (dump_bind) {
        for (size_t r = 0; r < bp.size(); ++r)
          for (size_t c = 0; c < bp[r].size(); ++c)
            std::printf("BIND vay_o42 %zu %zu %.17g %.17g %.17g\n", r, c, bp[r][c][0], bp[r][c][1], bp[r][c][2]);
      }
    }
  }
}

struct RunCtx {
  bool dump_bind = false;
};

template <class Fn>
void RunGroup(Fn&& fn, const char* name) {
  try {
    fn();
  } catch (const std::exception& e) {
    ++g_checks;
    ++g_failures;
    std::printf("FAIL %s threw: %s\n", name, e.what());
  }
}

void RunAll(void* raw) {
  const auto* ctx = static_cast<const RunCtx*>(raw);
  RunGroup(TestSyntheticDecodeEncodeAndGuards, "synthetic_decode_encode_guards");
  RunGroup(TestDecodeXenosRgb, "decode_xenos_rgb");
  RunGroup(TestPackLargeRgba, "pack_large_rgba");
  RunGroup(TestGeometryPrimitives, "geometry_primitives");
  RunGroup(TestNelderMeadPins, "nelder_mead_pins");
  RunGroup(TestSyntheticBindPoints, "synthetic_bind_points");
  RunGroup([&]() { TestRealGameSheets(ctx->dump_bind); }, "real_game_sheets");
  RunGroup(TestRealOracle041Dxt1AndG1, "real_oracle041_dxt1_g1");
  RunGroup([&]() { TestRealOracle042SheetsAndBindPoints(ctx->dump_bind); }, "real_oracle042_sheets_bind");
}

}  // namespace

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  RunCtx ctx;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--dump-bind") == 0) ctx.dump_bind = true;
  }
  num::RunUnderConvertEnv(RunAll, &ctx);
  std::printf("skipped sections: %d\n", g_skipped);
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
