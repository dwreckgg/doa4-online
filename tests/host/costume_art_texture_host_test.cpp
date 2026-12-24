// Host test for src/doa4_costume_art_texture.h/.cpp: the whole-number texture step of the costumes made on the player's
// PC. The pins and rows in costume_art_pins.h come from a second program, written in Python from the same rules by
// another hand; every input is made by a formula. No SDK, no game data; reads two source files (source_words).
#include "../../src/doa4_costume_art_texture.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "../../src/doa4_colourgen.h"
#include "../../src/doa4_gamefiles.h"
#include "costume_art_pins.h"

namespace {

using namespace costume_art_pins;
using namespace doa4::costume_art;
using Bytes = std::vector<uint8_t>;

int g_checks = 0;
int g_fails = 0;
const char* g_group = "";

void Check(bool ok, const std::string& what, int line) {
  ++g_checks;
  if (!ok) {
    ++g_fails;
    std::printf("FAIL %s:%d [%s] : %s\n", __FILE__, line, g_group, what.c_str());
    std::fflush(stdout);
  }
}

#define CHECK(expr) Check(static_cast<bool>(expr), #expr, __LINE__)

std::string Hex(const Bytes& bytes) {
  std::string out;
  for (const uint8_t b : bytes) {
    char two[4];
    std::snprintf(two, sizeof two, "%02x", b);
    out += (out.empty() ? "" : " ") + std::string(two);
  }
  return out;
}

void CheckPin(const std::string& name, const Bytes& made, const char* sha1, int line) {
  const std::string got = doa4::gamefiles::Sha1Hex(made.data(), made.size());
  Check(got == sha1, name + ": SHA-1 " + got + ", the pin is " + sha1, line);
}

template <size_t N>
void CheckRow(const std::string& name, const Bytes& got, int line, const uint8_t (&want)[N]) {
  const Bytes expected(want, want + N);
  Check(got == expected, name + ": " + Hex(got) + ", the row is " + Hex(expected), line);
}

#define CHECK_PIN(name, made, sha1) CheckPin(name, made, sha1, __LINE__)
#define CHECK_ROW(name, got, ...) CheckRow(name, got, __LINE__, __VA_ARGS__)

// The inputs of the pins: the first n bytes of the run with seed s.
Bytes P(uint32_t s, size_t n) {
  Bytes out(n);
  for (uint32_t i = 0; i < n; ++i) {
    out[i] = static_cast<uint8_t>((i + s) * (i + s) * 31 + i * 17 + (i >> 7) + s * 59);
  }
  return out;
}

// Block (bx, by) of a picture w texels wide with `channels` numbers per texel.
Bytes BlockOf(const Bytes& picture, size_t w, size_t channels, size_t bx, size_t by) {
  Bytes out;
  for (size_t k = 0; k < 16; ++k) {
    const size_t texel = (by * 4 + k / 4) * w + bx * 4 + k % 4;
    for (size_t c = 0; c < channels; ++c) out.push_back(picture[texel * channels + c]);
  }
  return out;
}

Bytes EncodedColour(const uint8_t* rgb, const uint16_t* w) {
  Bytes block(8);
  EncodeColour(rgb, w, block.data());
  return block;
}

Bytes EncodedAlpha(const uint8_t* a) {
  Bytes block(8);
  EncodeAlpha(a, block.data());
  return block;
}

constexpr uint16_t kOnes[16] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};

void inputs() {
  g_group = "inputs";
  CHECK(P(0, 5) == (Bytes{0, 48, 158, 74, 52}));
  CHECK(P(1, 5) == (Bytes{90, 200, 116, 94, 134}));
}

void tiled_index16() {
  g_group = "tiled_index16";
  for (size_t i = 0; i < std::size(kTiledPin); ++i) {
    const TiledPin& pin = kTiledPin[i];
    Bytes words;
    for (uint32_t by = 0; by < pin.bh; ++by) {
      for (uint32_t bx = 0; bx < pin.bw; ++bx) {
        const uint32_t index = TiledIndex16(bx, by, pin.bw);
        for (int shift = 0; shift < 32; shift += 8) words.push_back(static_cast<uint8_t>(index >> shift));
      }
    }
    CHECK_PIN(std::to_string(pin.bw) + " x " + std::to_string(pin.bh), words, pin.sha1);
    for (const TiledRow& row : kTiledRow[i]) CHECK(TiledIndex16(row.bx, row.by, row.bw) == row.index);
  }
  // Four squares of 32 x 32 blocks a row, and the first block of the second row.
  CHECK(TiledIndex16(0, 32, 128) == 4096);
}

void decode_dxt5() {
  g_group = "decode_dxt5";
  const Bytes blocks = P(0, 64 * 64 * 16);
  Bytes rgba(256 * 256 * 4);
  DecodeDxt5(blocks.data(), 64, 64, rgba.data());
  CHECK_PIN("64 x 64 blocks", rgba, kDecodeDxt5Pin);
  for (const DecodeRow& row : kDecodeRow) {
    Bytes texels(64);
    DecodeDxt5(row.block, 1, 1, texels.data());
    CHECK_ROW(row.what, texels, row.rgba);
  }
}

// The new code has its own 565 expansion and palette, because DecodeDxt1 keeps its own to itself. Each 565 colour above
// 0 stands here as c0 once, with some smaller c1 (so that DecodeDxt1 has four colours too), and every index is used.
void palette_as_dxt1() {
  g_group = "palette_as_dxt1";
  constexpr uint32_t kW = 255, kH = 257;  // 65535 blocks
  Bytes dxt1, dxt5;
  for (uint32_t c0 = 1; c0 <= kW * kH; ++c0) {
    const uint32_t c1 = (c0 * 40503u >> 8) % c0;
    const uint8_t colour[8] = {static_cast<uint8_t>(c0), static_cast<uint8_t>(c0 >> 8), static_cast<uint8_t>(c1),
                               static_cast<uint8_t>(c1 >> 8), 0xE4, 0xE4, 0xE4, 0xE4};
    const uint8_t opaque[8] = {255, 255, 0, 0, 0, 0, 0, 0};
    dxt1.insert(dxt1.end(), colour, colour + 8);
    dxt5.insert(dxt5.end(), opaque, opaque + 8);
    dxt5.insert(dxt5.end(), colour, colour + 8);
  }
  Bytes want(size_t{kW} * kH * 64), got(want.size());
  doa4::colourgen::DecodeDxt1(dxt1.data(), kW, kH, want.data());
  DecodeDxt5(dxt5.data(), kW, kH, got.data());
  CHECK(got == want);
}

// The tables of pins_spec: whole-number formulas, not the pack's tables.
PaintTables SyntheticTables() {
  PaintTables t{};
  t.srgb.resize(65536);
  for (uint32_t j = 0; j < 65536; ++j) t.srgb[j] = static_cast<uint8_t>(7 * j + (j >> 8));
  for (uint32_t i = 0; i < 256; ++i) {
    t.lin[i] = static_cast<uint16_t>((uint64_t{65535} * i * i + 32512) / 65025);
    t.hi[i] = static_cast<uint16_t>(i <= 105 ? 0 : (i - 105) * (i - 105) * 52428 / 22500);
  }
  for (uint32_t s = 0; s < 256; ++s) {
    for (uint32_t i = 0; i < 256; ++i) {
      t.dark[s].push_back(static_cast<uint16_t>(std::min<uint32_t>(65535, i * (300 + 4 * s) + s)));
    }
  }
  return t;
}

void paint() {
  g_group = "paint";
  const PaintTables t = SyntheticTables();
  CHECK(t.lin[0] == 0 && t.lin[255] == 65535 && t.hi[105] == 0 && t.hi[255] == 52428);
  constexpr size_t kPixels = 256 * 256;
  const Bytes base = P(0, kPixels * 3), colour = P(1, kPixels * 3);
  for (size_t i = 0; i < std::size(kPaintPin); ++i) {
    const PaintPin& pin = kPaintPin[i];
    const std::string name = "soft " + std::to_string(pin.soft) + ", wear " + std::to_string(pin.wear);
    const Bytes wear(kPixels, pin.wear), soft(kPixels, pin.soft);
    Bytes out(kPixels * 3);
    Paint(t, base.data(), colour.data(), wear.data(), soft.data(), out.data(), kPixels);
    CHECK_PIN(name, out, pin.sha1);
    for (const PaintRow& row : kPaintRow[i]) {
      Bytes texel(3);
      Paint(t, row.base, row.colour, &pin.wear, &pin.soft, texel.data(), 1);
      CHECK_ROW(name, texel, row.out);
    }
  }
}

// Every row in one call, each texel with its own wear and soft.
void paint_mixed() {
  g_group = "paint_mixed";
  Bytes base, colour, wear, soft, want;
  for (size_t i = 0; i < std::size(kPaintPin); ++i) {
    for (const PaintRow& row : kPaintRow[i]) {
      base.insert(base.end(), row.base, row.base + 3);
      colour.insert(colour.end(), row.colour, row.colour + 3);
      want.insert(want.end(), row.out, row.out + 3);
      wear.push_back(kPaintPin[i].wear);
      soft.push_back(kPaintPin[i].soft);
    }
  }
  CHECK(wear.size() == 48);
  Bytes out(want.size());
  Paint(SyntheticTables(), base.data(), colour.data(), wear.data(), soft.data(), out.data(), wear.size());
  for (size_t k = 0; k < wear.size(); ++k) {
    const auto got = out.begin() + 3 * k, expected = want.begin() + 3 * k;
    Check(std::equal(got, got + 3, expected),
          "texel " + std::to_string(k) + ": " + Hex(Bytes(got, got + 3)) + ", the row is " +
              Hex(Bytes(expected, expected + 3)),
          __LINE__);
  }
}

void smoke() {
  g_group = "smoke";
  constexpr uint32_t kSide = 128;
  constexpr size_t kTexels = kSide * kSide;
  const Bytes old = P(0, kTexels * 4), c = P(1, kTexels * 3), t = P(2, kTexels), m = P(3, kTexels);
  const uint8_t set_colour[3] = {253, 197, 71};
  Bytes out(kTexels * 4);
  Smoke(old.data(), set_colour, {c.data(), t.data(), m.data()}, out.data());
  CHECK_PIN("128 x 128", out, kSmokePin);
  for (const SmokeRow& row : kSmokeRow) {
    Bytes frame, colour;
    for (uint32_t y = 0; y < kSide; ++y) {
      for (uint32_t x = 0; x < kSide; ++x) {
        const bool dot = row.has_dot && x == row.x && y == row.y;
        const uint8_t* texel = dot ? row.dot : (row.axis == 0 ? x : y) < kSide / 2 ? row.first : row.second;
        frame.insert(frame.end(), texel, texel + 4);
        colour.insert(colour.end(), row.c, row.c + 3);
      }
    }
    const Bytes through(kTexels, row.t), least(kTexels, row.m);
    Smoke(frame.data(), row.set_colour, {colour.data(), through.data(), least.data()}, out.data());
    const auto at = out.begin() + (row.y * kSide + row.x) * 4;
    CHECK_ROW(row.what, Bytes(at, at + 4), row.out);
  }
}

void trail() {
  g_group = "trail";
  constexpr size_t kTexels = 256 * 256;
  const Bytes old = P(0, kTexels * 4), lut0 = P(1, 768), lut1 = P(2, 768), pick = P(3, kTexels), c = P(4, kTexels * 3),
              t = P(5, kTexels), p = P(6, kTexels), m = P(7, kTexels);
  Bytes out(kTexels * 4);
  for (const bool times_alpha : {false, true}) {
    Trail(old.data(), {lut0.data(), lut1.data(), pick.data(), c.data(), t.data(), p.data(), m.data(), times_alpha},
          out.data());
    CHECK_PIN(times_alpha ? "times alpha" : "plain", out, kTrailPin[times_alpha]);
  }

  // Row k at texel (k, 0).
  Bytes row_old(kTexels * 4), row_lut0(768), row_lut1(768), row_pick(kTexels), row_c(kTexels * 3), row_t(kTexels),
      row_p(kTexels), row_m(kTexels);
  for (size_t k = 0; k < std::size(kTrailRow); ++k) {
    const TrailRow& row = kTrailRow[k];
    const size_t lum = std::max({row.old_rgba[0], row.old_rgba[1], row.old_rgba[2]});
    std::copy_n(row.old_rgba, 4, row_old.begin() + k * 4);
    std::copy_n(row.lut0, 3, row_lut0.begin() + lum * 3);
    std::copy_n(row.lut1, 3, row_lut1.begin() + lum * 3);
    std::copy_n(row.c, 3, row_c.begin() + k * 3);
    row_pick[k] = row.pick;
    row_t[k] = row.t;
    row_p[k] = row.p;
    row_m[k] = row.m;
  }
  for (const bool times_alpha : {false, true}) {
    Trail(row_old.data(), {row_lut0.data(), row_lut1.data(), row_pick.data(), row_c.data(), row_t.data(), row_p.data(),
                           row_m.data(), times_alpha}, out.data());
    for (size_t k = 0; k < std::size(kTrailRow); ++k) {
      const auto at = out.begin() + k * 4;
      CHECK_ROW("row " + std::to_string(k) + (times_alpha ? ", times alpha" : ", plain"), Bytes(at, at + 4),
                kTrailRow[k].out[times_alpha]);
    }
  }
}

void encode_colour() {
  g_group = "encode_colour";
  const Bytes picture = P(0, 256 * 256 * 3), alpha = P(1, 256 * 256);
  for (const bool weighted : {false, true}) {
    Bytes blocks;
    int out_of_order = 0;
    for (size_t by = 0; by < 64; ++by) {
      for (size_t bx = 0; bx < 64; ++bx) {
        const Bytes rgb = BlockOf(picture, 256, 3, bx, by), a = BlockOf(alpha, 256, 1, bx, by);
        uint16_t w[16];
        for (size_t k = 0; k < 16; ++k) w[k] = static_cast<uint16_t>(weighted ? a[k] + 1 : 1);
        const Bytes block = EncodedColour(rgb.data(), w);
        const int c0 = block[0] | block[1] << 8, c1 = block[2] | block[3] << 8;
        out_of_order += c0 < c1;
        blocks.insert(blocks.end(), block.begin(), block.end());
      }
    }
    CHECK_PIN(weighted ? "weight = alpha + 1" : "every weight 1", blocks, kEncodeColourPin[weighted]);
    CHECK(out_of_order == 0);
    for (const EncodeColourRow& row : kEncodeColourRow[weighted]) {
      CHECK_ROW(row.what, EncodedColour(row.rgb, row.w), row.block);
    }
  }
}

// Black and white are colours of 565 and the only two here, so the right block is known without any arithmetic: white
// (FFFF) as c0, black (0000) as c1, index 0 for white and 1 for black. With weights of 256 the sums are the largest
// there are.
void encode_colour_extremes() {
  g_group = "encode_colour_extremes";
  uint16_t w[16];
  std::fill_n(w, 16, uint16_t{256});
  uint8_t rgb[48] = {};
  std::fill_n(rgb + 24, 24, uint8_t{255});
  CHECK_ROW("half black, half white, weights 256", EncodedColour(rgb, w), {0xFF, 0xFF, 0, 0, 0x55, 0x55, 0, 0});
  std::fill_n(rgb + 24, 21, uint8_t{0});
  CHECK_ROW("a lone white texel, weights 256", EncodedColour(rgb, w), {0xFF, 0xFF, 0, 0, 0x55, 0x55, 0x55, 0x15});
  w[15] = 1;
  CHECK_ROW("a lone white texel of weight 1", EncodedColour(rgb, w), {0, 0, 0, 0, 0, 0, 0, 0});
  // Only a weight above 5 makes an end, when there is one: both ends are white then, and the black texels get it too.
  std::fill_n(rgb + 24, 24, uint8_t{255});
  std::fill_n(w, 8, uint16_t{5});
  std::fill_n(w + 8, 8, uint16_t{6});
  CHECK_ROW("half black of weight 5, half white of 6", EncodedColour(rgb, w), {0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0});
}

// Seven texels of 16, seven of 0 and two of 8, all grey: 16 and 0 are colours of 565 (1082 and 0000), and 8 is as far
// from the third colour of the palette (32 / 3) as from the fourth (16 / 3). The first of the two is the one next to
// c0, the end on the bright side of the axis. The refits keep the ends: they give 71568 / 4599, 16 to the nearest,
// and a number below 0.
void encode_colour_tie() {
  g_group = "encode_colour_tie";
  uint8_t rgb[48] = {};
  std::fill_n(rgb, 7 * 3, uint8_t{16});
  std::fill_n(rgb + 14 * 3, 2 * 3, uint8_t{8});
  CHECK_ROW("two texels half way", EncodedColour(rgb, kOnes), {0x82, 0x10, 0, 0, 0, 0x40, 0x55, 0xA5});
}

// A weight outside 1 to 256 counts as the nearest one inside.
void encode_colour_weights_outside() {
  g_group = "encode_colour_weights_outside";
  const Bytes picture = P(0, 256 * 256 * 3), alpha = P(1, 256 * 256);
  int unlike = 0, moved = 0;
  for (size_t by = 0; by < 64; ++by) {
    for (size_t bx = 0; bx < 64; ++bx) {
      const Bytes rgb = BlockOf(picture, 256, 3, bx, by), a = BlockOf(alpha, 256, 1, bx, by);
      uint16_t outside[16], inside[16];
      for (size_t k = 0; k < 16; ++k) {
        outside[k] = a[k] < 64 ? 0 : a[k] < 192 ? a[k] : a[k] % 2 ? 257 : 65535;
        inside[k] = a[k] < 64 ? 1 : a[k] < 192 ? a[k] : 256;
      }
      const Bytes block = EncodedColour(rgb.data(), outside);
      unlike += block != EncodedColour(rgb.data(), inside);
      moved += block != EncodedColour(rgb.data(), kOnes);
    }
  }
  CHECK(unlike == 0);
  CHECK(moved > 2048);  // the weights matter in this picture
  const uint16_t none[16] = {};
  CHECK(EncodedColour(picture.data(), none) == EncodedColour(picture.data(), kOnes));
}

// A block of one colour comes back as the nearest 565 colour: exactly, when it is one.
void encode_colour_flat() {
  g_group = "encode_colour_flat";
  int wrong_block = 0, wrong_decoded = 0;
  for (uint32_t v = 0; v < 65536; ++v) {
    const uint8_t pair[8] = {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v),
                             static_cast<uint8_t>(v >> 8), 0, 0, 0, 0};
    uint8_t texels[64], rgb[48];
    doa4::colourgen::DecodeDxt1(pair, 1, 1, texels);
    for (size_t k = 0; k < 16; ++k) std::copy_n(texels + k * 4, 3, rgb + k * 3);
    const Bytes block = EncodedColour(rgb, kOnes);
    wrong_block += !std::equal(block.begin(), block.end(), pair);

    uint8_t dxt5[16] = {255, 255}, decoded[64];
    std::copy(block.begin(), block.end(), dxt5 + 8);
    DecodeDxt5(dxt5, 1, 1, decoded);
    wrong_decoded += !std::equal(decoded, decoded + 64, texels);
  }
  CHECK(wrong_block == 0);
  CHECK(wrong_decoded == 0);

  // Every byte in every channel. The nearest step q of 31 or 63 has the least |e * steps - q * 255|; there are no ties.
  const auto nearest = [](int e, int steps) {
    int best = 0;
    for (int q = 1; q <= steps; ++q) {
      if (std::abs(e * steps - q * 255) < std::abs(e * steps - best * 255)) best = q;
    }
    return best;
  };
  int wrong_nearest = 0;
  for (int e = 0; e < 256; ++e) {
    const int r = e, g = 255 - e, b = (e * 7 + 3) & 255;
    uint8_t rgb[48];
    for (size_t k = 0; k < 48; ++k) rgb[k] = static_cast<uint8_t>(k % 3 == 0 ? r : k % 3 == 1 ? g : b);
    const Bytes block = EncodedColour(rgb, kOnes);
    const int want = nearest(r, 31) << 11 | nearest(g, 63) << 5 | nearest(b, 31);
    wrong_nearest += (block[0] | block[1] << 8) != want || (block[2] | block[3] << 8) != want;
  }
  CHECK(wrong_nearest == 0);
}

void encode_alpha() {
  g_group = "encode_alpha";
  const Bytes picture = P(0, 256 * 256);
  Bytes blocks;
  for (size_t by = 0; by < 64; ++by) {
    for (size_t bx = 0; bx < 64; ++bx) {
      const Bytes block = EncodedAlpha(BlockOf(picture, 256, 1, bx, by).data());
      blocks.insert(blocks.end(), block.begin(), block.end());
    }
  }
  CHECK_PIN("64 x 64 blocks", blocks, kEncodeAlphaPin);
  for (const EncodeAlphaRow& row : kEncodeAlphaRow) CHECK_ROW(row.what, EncodedAlpha(row.a), row.block);
}

// Works whether __FILE__ is absolute (Windows .bat) or relative to the repository (POSIX runner, in tests/host).
std::string Source(const char* name) {
  const std::filesystem::path file(__FILE__);
  const auto root = file.is_absolute() ? file.parent_path().parent_path().parent_path() : "../..";
  std::ifstream in(root / "src" / name, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Whole numbers only: neither word stands in the source, not even in a comment.
void source_words() {
  g_group = "source_words";
  const std::string ours = Source("doa4_costume_art_texture.cpp"), other = Source("doa4_colourgen_dxt.cpp");
  for (const char* word : {"float", "double"}) {
    CHECK(other.find(word) != std::string::npos);  // the search finds it where it is
    Check(ours.find("EncodeColour") != std::string::npos && ours.find(word) == std::string::npos,
          std::string("the source is read and has no ") + word, __LINE__);
  }
}

}  // namespace

int main() {
  inputs();
  tiled_index16();
  decode_dxt5();
  palette_as_dxt1();
  paint();
  paint_mixed();
  smoke();
  trail();
  encode_colour();
  encode_colour_extremes();
  encode_colour_tie();
  encode_colour_weights_outside();
  encode_colour_flat();
  encode_alpha();
  source_words();
  if (g_fails == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_fails);
  return 1;
}
