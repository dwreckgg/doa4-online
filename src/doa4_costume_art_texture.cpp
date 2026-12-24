// The whole-number texture step. A Python program written from the same rules makes the pins of the host test: a change
// of any number here changes the made files, and with them the SHA-1s they are checked against.
//
// Where a sum can pass 32 bits it is made in 64. A right shift of a negative number rounds down; a division of one
// would not, so there is none: RoundToByte makes a negative number 0 first.
#include "doa4_costume_art_texture.h"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <utility>

namespace doa4::costume_art {

namespace {

// n / d to the nearest whole number, halves up, held to 0..255; d > 0.
uint8_t RoundToByte(int64_t n, int64_t d) {
  return static_cast<uint8_t>(std::min<int64_t>((2 * std::max<int64_t>(n, 0) + d) / (2 * d), 255));
}

// a * b with 255 as one, to the nearest.
uint32_t MulByte(uint32_t a, uint32_t b) { return (a * b + 127) / 255; }

// The picture `under`, as far as t lets it through, with c added.
uint8_t Over(uint32_t under, uint8_t t, uint8_t c) {
  return static_cast<uint8_t>(std::min<uint32_t>(MulByte(under, t) + c, 255));
}

int BitLength(int64_t not_negative) { return static_cast<int>(std::bit_width(static_cast<uint64_t>(not_negative))); }

void PutLittleEndian(uint64_t bits, int bytes, uint8_t* out) {
  for (int i = 0; i < bytes; ++i) out[i] = static_cast<uint8_t>(bits >> (8 * i));
}

// ---- the palettes of a block ----
//
// The colours are DecodeDxt1's (doa4_colourgen_dxt.cpp), which cannot be asked for them: it keeps its palette to itself
// and has three colours where c0 <= c1. The host test compares the two for every 565 colour.

constexpr int kSteps[3] = {31, 63, 31};
constexpr int kShift[3] = {11, 5, 0};

// Three times the four colours, so that they stay whole numbers. The decoder's are these divided by 3, rounded down.
using Palette3 = std::array<std::array<int, 3>, 4>;
Palette3 ColourPalette3(uint32_t c0, uint32_t c1) {
  Palette3 p;
  for (int c = 0; c < 3; ++c) {
    const int p0 = static_cast<int>(c0 >> kShift[c] & static_cast<uint32_t>(kSteps[c])) * 255 / kSteps[c];
    const int p1 = static_cast<int>(c1 >> kShift[c] & static_cast<uint32_t>(kSteps[c])) * 255 / kSteps[c];
    p[0][c] = 3 * p0;
    p[1][c] = 3 * p1;
    p[2][c] = 2 * p0 + p1;
    p[3][c] = p0 + 2 * p1;
  }
  return p;
}

std::array<int, 8> AlphaPalette(int a0, int a1) {
  std::array<int, 8> p{a0, a1};
  if (a0 > a1) {
    for (int i = 1; i <= 6; ++i) p[1 + i] = ((7 - i) * a0 + i * a1) / 7;
  } else {
    for (int i = 1; i <= 4; ++i) p[1 + i] = ((5 - i) * a0 + i * a1) / 5;
    p[6] = 0;
    p[7] = 255;
  }
  return p;
}

// ---- the colour encoder ----

using Vec = std::array<int64_t, 3>;

struct Texels {
  int64_t x[16][3];
  int64_t w[16];
  int64_t weight = 0;  // sum of w
  Vec sum{};           // sum of w * x
};

struct Ends {
  uint8_t e[2][3];
};

struct ColourBlock {
  uint32_t c0, c1;
  uint8_t index[16];
};

// The direction in which the colours spread most: eight rounds of power iteration on their covariance. d: weight times
// the distance from the mean.
Vec Axis(const Texels& in, const int64_t (&d)[16][3]) {
  int64_t cov[3][3] = {};
  int64_t largest = 0;
  for (int a = 0; a < 3; ++a) {
    for (int b = 0; b < 3; ++b) {
      for (int k = 0; k < 16; ++k) cov[a][b] += in.w[k] * d[k][a] * d[k][b];
      largest = std::max(largest, std::abs(cov[a][b]));
    }
  }
  const int down = std::max(0, BitLength(largest) - 30);
  for (auto& row : cov) {
    for (int64_t& v : row) v >>= down;
  }

  Vec axis{1024, 1024, 1024};
  for (int round = 0; round < 8; ++round) {
    Vec v{};
    int64_t m = 0;
    for (int a = 0; a < 3; ++a) {
      for (int b = 0; b < 3; ++b) v[a] += cov[a][b] * axis[b];
      m = std::max(m, std::abs(v[a]));
    }
    if (m == 0) break;
    const int shift = std::max(0, BitLength(m) - 11);
    for (int a = 0; a < 3; ++a) axis[a] = v[a] >> shift;
  }
  return axis;
}

// The two colours on the axis through the mean at which the texels end. A texel of weight 5 or less (nearly
// transparent) is no end, unless all are.
Ends FirstEnds(const Texels& in) {
  int64_t d[16][3];
  for (int k = 0; k < 16; ++k) {
    for (int c = 0; c < 3; ++c) d[k][c] = in.x[k][c] * in.weight - in.sum[c];
  }
  const Vec axis = Axis(in, d);
  const bool some_heavy = std::any_of(in.w, in.w + 16, [](int64_t w) { return w > 5; });
  int64_t lo = INT64_MAX, hi = INT64_MIN;
  for (int k = 0; k < 16; ++k) {
    if (some_heavy && !(in.w[k] > 5)) continue;
    const int64_t t = axis[0] * d[k][0] + axis[1] * d[k][1] + axis[2] * d[k][2];
    lo = std::min(lo, t);
    hi = std::max(hi, t);
  }
  const int64_t n = axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
  Ends ends;
  for (int c = 0; c < 3; ++c) {
    ends.e[0][c] = RoundToByte(in.sum[c] * n + axis[c] * hi, in.weight * n);
    ends.e[1][c] = RoundToByte(in.sum[c] * n + axis[c] * lo, in.weight * n);
  }
  return ends;
}

uint32_t To565(const uint8_t (&e)[3]) {
  uint32_t out = 0;
  for (int c = 0; c < 3; ++c) out |= static_cast<uint32_t>((2 * e[c] * kSteps[c] + 255) / 510) << kShift[c];
  return out;
}

// The ends rounded to 565, and for each texel the first of the nearest palette colours.
ColourBlock Nearest(const Texels& in, const Ends& ends) {
  ColourBlock out{To565(ends.e[0]), To565(ends.e[1]), {}};
  const Palette3 palette = ColourPalette3(out.c0, out.c1);
  for (int k = 0; k < 16; ++k) {
    int64_t least = INT64_MAX;
    for (int i = 0; i < 4; ++i) {
      int64_t distance = 0;
      for (int c = 0; c < 3; ++c) {
        const int64_t apart = 3 * in.x[k][c] - palette[i][c];
        distance += apart * apart;
      }
      if (distance < least) {
        least = distance;
        out.index[k] = static_cast<uint8_t>(i);
      }
    }
  }
  return out;
}

// The ends that fit the texels best (least squares) if each keeps its index; `ends` where the indices fix no two ends.
Ends Refit(const Texels& in, const uint8_t (&index)[16], const Ends& ends) {
  constexpr int64_t kThirds[4] = {3, 0, 2, 1};  // of the first end in palette colour i
  int64_t a2 = 0, b2 = 0, ab = 0;
  Vec x0{}, x1{};
  for (int k = 0; k < 16; ++k) {
    const int64_t a = kThirds[index[k]], b = 3 - a;
    a2 += in.w[k] * a * a;
    b2 += in.w[k] * b * b;
    ab += in.w[k] * a * b;
    for (int c = 0; c < 3; ++c) {
      x0[c] += in.w[k] * a * in.x[k][c];
      x1[c] += in.w[k] * b * in.x[k][c];
    }
  }
  const int64_t det = a2 * b2 - ab * ab;
  if (det <= 0) return ends;
  Ends out;
  for (int c = 0; c < 3; ++c) {
    out.e[0][c] = RoundToByte(3 * (x0[c] * b2 - x1[c] * ab), det);
    out.e[1][c] = RoundToByte(3 * (x1[c] * a2 - x0[c] * ab), det);
  }
  return out;
}

}  // namespace

uint32_t TiledIndex16(uint32_t bx, uint32_t by, uint32_t bw) {
  const uint64_t x = bx, y = by;
  const uint64_t aligned = (uint64_t{bw} + 31) & ~uint64_t{31};
  const uint64_t macro = ((x >> 5) + (y >> 5) * (aligned >> 5)) << 11;
  const uint64_t micro = ((x & 7) + ((y & 6) << 2)) << 4;
  const uint64_t off = macro + (micro << 1) + ((y & 8) << 7) + ((y & 1) << 4);
  const uint64_t address = ((off & ~uint64_t{511}) << 3) + ((off & 448) << 2) + (off & 63) + ((y & 16) << 7) +
                           (((((y & 8) >> 2) + (x >> 3)) & 3) << 6);
  return static_cast<uint32_t>(address >> 4);
}

void DecodeDxt5(const uint8_t* blocks_le, uint32_t bw, uint32_t bh, uint8_t* rgba) {
  const auto little_endian = [](const uint8_t* p, int bytes) {
    uint64_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= uint64_t{p[i]} << (8 * i);
    return v;
  };
  const size_t width = size_t{bw} * 4;
  for (size_t by = 0; by < bh; ++by) {
    for (size_t bx = 0; bx < bw; ++bx) {
      const uint8_t* block = blocks_le + (by * bw + bx) * 16;
      const auto alpha = AlphaPalette(block[0], block[1]);
      const uint64_t alpha_bits = little_endian(block + 2, 6);
      const auto colour = ColourPalette3(static_cast<uint32_t>(little_endian(block + 8, 2)),
                                         static_cast<uint32_t>(little_endian(block + 10, 2)));
      const uint64_t colour_bits = little_endian(block + 12, 4);
      for (size_t k = 0; k < 16; ++k) {
        uint8_t* out = rgba + ((by * 4 + k / 4) * width + bx * 4 + k % 4) * 4;
        for (size_t c = 0; c < 3; ++c) out[c] = static_cast<uint8_t>(colour[colour_bits >> (2 * k) & 3][c] / 3);
        out[3] = static_cast<uint8_t>(alpha[alpha_bits >> (3 * k) & 7]);
      }
    }
  }
}

void EncodeColour(const uint8_t* rgb16x3, const uint16_t* w16, uint8_t* block8_le) {
  Texels in;
  for (int k = 0; k < 16; ++k) {
    in.w[k] = std::clamp<int64_t>(w16[k], 1, 256);
    in.weight += in.w[k];
    for (int c = 0; c < 3; ++c) {
      in.x[k][c] = rgb16x3[3 * k + c];
      in.sum[c] += in.w[k] * in.x[k][c];
    }
  }

  Ends ends = FirstEnds(in);
  ColourBlock block = Nearest(in, ends);
  for (int pass = 1; pass < 3; ++pass) {
    ends = Refit(in, block.index, ends);
    block = Nearest(in, ends);
  }

  // c0 < c1 would mean three colours in a DXT1 block. With the ends swapped, index 0 is 1 and 2 is 3. c0 == c1 needs no
  // care: the four colours are one, and the first of them is index 0.
  const uint32_t swap = block.c0 < block.c1 ? 1 : 0;
  if (swap) std::swap(block.c0, block.c1);
  uint32_t bits = 0;
  for (int k = 0; k < 16; ++k) bits |= (block.index[k] ^ swap) << (2 * k);
  PutLittleEndian(block.c0, 2, block8_le);
  PutLittleEndian(block.c1, 2, block8_le + 2);
  PutLittleEndian(bits, 4, block8_le + 4);
}

void EncodeAlpha(const uint8_t* a16, uint8_t* block8_le) {
  const auto [lo, hi] = std::minmax_element(a16, a16 + 16);
  const auto palette = AlphaPalette(*hi, *lo);
  uint64_t bits = 0;
  for (int k = 0; k < 16; ++k) {
    const auto nearest = std::min_element(palette.begin(), palette.end(), [&](int p, int q) {
      return std::abs(a16[k] - p) < std::abs(a16[k] - q);
    });
    bits |= static_cast<uint64_t>(nearest - palette.begin()) << (3 * k);
  }
  block8_le[0] = *hi;
  block8_le[1] = *lo;
  PutLittleEndian(bits, 6, block8_le + 2);
}

void Paint(const PaintTables& t, const uint8_t* base_rgb, const uint8_t* colour_rgb, const uint8_t* wear,
           const uint8_t* soft, uint8_t* out_rgb, size_t pixels) {
  const auto mul = [](uint64_t a, uint64_t b) { return (a * b + 32767) / 65535; };
  for (size_t i = 0; i < pixels; ++i) {
    const uint8_t* old = base_rgb + 3 * i;
    const uint8_t v = std::max({old[0], old[1], old[2]});
    const uint64_t worn = std::min<uint64_t>((uint64_t{t.hi[v]} * wear[i] + 50) / 100, 65535);
    const uint64_t dark = t.dark[soft[i]][v];
    for (size_t c = 3 * i; c < 3 * i + 3; ++c) {
      // At most 65535: mul never gives more than either factor.
      out_rgb[c] = t.srgb[mul(mul(t.lin[colour_rgb[c]], dark), 65535 - worn) + worn];
    }
  }
}

void Smoke(const uint8_t* old_rgba, const uint8_t set_colour[3], const SmokeLayer& layer, uint8_t* out_rgba) {
  constexpr int kSide = 128;
  constexpr int kTexels = kSide * kSide;
  const auto at = [](int x, int y) { return size_t(y & (kSide - 1)) * kSide + size_t(x & (kSide - 1)); };  // wraps

  // The cloud's alpha: the median of nine texels two apart, blurred along y and x, at 0.85.
  std::vector<uint64_t> median(kTexels), along_y(kTexels), blurred(kTexels);
  for (int y = 0; y < kSide; ++y) {
    for (int x = 0; x < kSide; ++x) {
      std::array<uint8_t, 9> nine;
      for (int i = 0; i < 9; ++i) nine[i] = old_rgba[4 * at(x + 2 * (i % 3) - 2, y + 2 * (i / 3) - 2) + 3];
      std::nth_element(nine.begin(), nine.begin() + 4, nine.end());
      median[at(x, y)] = nine[4];
    }
  }
  constexpr uint64_t kWeights[7] = {18, 221, 991, 1636, 991, 221, 18};  // of 4096
  for (int y = 0; y < kSide; ++y) {
    for (int x = 0; x < kSide; ++x) {
      for (int i = 0; i < 7; ++i) along_y[at(x, y)] += kWeights[i] * median[at(x, y + i - 3)];
    }
  }
  for (int y = 0; y < kSide; ++y) {
    for (int x = 0; x < kSide; ++x) {
      for (int i = 0; i < 7; ++i) blurred[at(x, y)] += kWeights[i] * along_y[at(x + i - 3, y)];
    }
  }

  // The cloud's brightness: three 3-wide box sums along y and three along x, each of which repeats the edge of what it
  // is given.
  std::vector<uint32_t> light(kTexels);
  for (size_t i = 0; i < kTexels; ++i) {
    light[i] = std::max({old_rgba[4 * i], old_rgba[4 * i + 1], old_rgba[4 * i + 2]});
  }
  const auto box_sum = [](uint32_t* line, size_t step) {
    uint32_t before = line[0];
    for (size_t i = 0; i < kSide; ++i) {
      const uint32_t here = line[i * step];
      line[i * step] = before + here + line[std::min<size_t>(i + 1, kSide - 1) * step];
      before = here;
    }
  };
  for (int pass = 0; pass < 3; ++pass) {
    for (size_t x = 0; x < kSide; ++x) box_sum(&light[x], kSide);
  }
  for (int pass = 0; pass < 3; ++pass) {
    for (size_t y = 0; y < kSide; ++y) box_sum(&light[y * kSide], 1);
  }

  for (size_t i = 0; i < kTexels; ++i) {
    const uint32_t mean = (light[i] + 364) / 729;
    for (size_t c = 0; c < 3; ++c) {
      const uint32_t tint = (set_colour[c] * (18360 + 28 * mean) + 12750) / 25500;
      out_rgba[4 * i + c] = Over(tint, layer.t[i], layer.c_rgb[3 * i + c]);
    }
    const auto cloud = static_cast<uint8_t>((blurred[i] * 870 + (uint64_t{1} << 33)) >> 34);
    out_rgba[4 * i + 3] = std::max(cloud, layer.m[i]);
  }
}

void Trail(const uint8_t* old_rgba, const TrailLayer& layer, uint8_t* out_rgba) {
  constexpr size_t kTexels = 256 * 256;
  for (size_t i = 0; i < kTexels; ++i) {
    const uint8_t* old = old_rgba + 4 * i;
    const size_t light = std::max({old[0], old[1], old[2]});
    const uint32_t pick = layer.pick[i];
    for (size_t c = 0; c < 3; ++c) {
      uint32_t glow = (layer.lut0[3 * light + c] * (255 - pick) + layer.lut1[3 * light + c] * pick + 127) / 255;
      if (layer.times_alpha) glow = MulByte(glow, old[3]);
      out_rgba[4 * i + c] = Over(glow, layer.t[i], layer.c_rgb[3 * i + c]);
    }
    out_rgba[4 * i + 3] = std::max(static_cast<uint8_t>(MulByte(old[3], layer.p[i])), layer.m[i]);
  }
}

}  // namespace doa4::costume_art
