#include "doa4_suitconv_fp.h"

#include "doa4_accconv.h"
#include "doa4_suitconv_be.h"
#include "doa4_suitconv_num.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace doa4::acc {
namespace {

namespace sc = doa4::suitconv;
namespace tp = doa4::suitconv::tpr;
namespace be = doa4::suitconv::be;

inline constexpr uint8_t kChunkMagic[4] = {'D', '4', 'A', 'C'};
inline constexpr uint32_t kChunkVersion = 1u;

inline constexpr uint8_t kDoa4TxHead[16] = {
    0, 3, 0, 1, 0, 0, 0, 0, 0xff, 0xff, 0, 0, 0xff, 0xff, 0, 0};
inline constexpr uint8_t kDoax2TxHead[28] = {
    0, 0, 0, 3, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0xff, 0xff, 0, 0, 0xff, 0xff, 0, 0};
inline constexpr uint8_t kDoa4VbHead[12] = {0, 1, 0, 1, 0, 0, 0, 0, 0xff, 0xff, 0, 0};
inline constexpr uint8_t kDoa4IbHead[12] = {0, 2, 0, 1, 0, 0, 0, 0, 0xff, 0xff, 0, 0};

inline constexpr uint32_t kMaxDim = 8192u;
inline constexpr uint32_t kMaxChunkObjects = 4096u;
inline constexpr uint32_t kMaxChunkResources = 4096u;
inline constexpr uint32_t kMaxGirlAttaches = 4096u;

[[noreturn]] void Fail(const char* msg) { throw sc::ConvertError(msg); }

void Require(bool cond, const char* msg) {
  if (!cond) Fail(msg);
}

struct FormatSpec {
  uint32_t fmt = 0;
  bool is_block = false;
  uint32_t log_bpp = 0;
  uint32_t elem_bytes = 0;
  uint32_t default_endian = 0;
};

FormatSpec GetFormatSpec(uint32_t gpu_format) {
  switch (gpu_format) {
    case 6u:
      return {6u, false, 2u, 4u, 2u};
    case 18u:
      return {18u, true, 3u, 8u, 1u};
    case 19u:
      return {19u, true, 4u, 16u, 1u};
    case 20u:
      return {20u, true, 4u, 16u, 1u};
    default:
      Fail("unsupported Xbox 360 texture GPU format");
  }
}

std::pair<uint32_t, uint32_t> ElemDims(uint32_t width, uint32_t height, const FormatSpec& spec) {
  if (spec.is_block) {
    return {std::max<uint32_t>(1u, (width + 3u) / 4u),
            std::max<uint32_t>(1u, (height + 3u) / 4u)};
  }
  return {width, height};
}

size_t TiledByteSize(uint32_t width, uint32_t height, const FormatSpec& spec) {
  const auto [ew, eh] = ElemDims(width, height, spec);
  const uint64_t aw = (uint64_t(ew) + 31ull) & ~31ull;
  const uint64_t ah = (uint64_t(eh) + 31ull) & ~31ull;
  return static_cast<size_t>(aw * ah * uint64_t(spec.elem_bytes));
}

uint32_t AlignedPitch(uint32_t width, const FormatSpec& spec) {
  const uint32_t aligned_w = spec.is_block ? ((width + 127u) & ~127u) : ((width + 31u) & ~31u);
  return aligned_w / 32u;
}

uint32_t TiledElemIdx(uint32_t x, uint32_t y, uint32_t w_elems, uint32_t log_bpp) {
  const uint64_t x64 = x;
  const uint64_t y64 = y;
  const uint64_t aw = (uint64_t(w_elems) + 31ull) & ~31ull;
  const uint64_t macro = ((x64 >> 5) + (y64 >> 5) * (aw >> 5)) << (log_bpp + 7);
  const uint64_t micro = ((x64 & 7ull) + ((y64 & 6ull) << 2)) << log_bpp;
  const uint64_t off = macro + ((micro & ~15ull) << 1) + (micro & 15ull) +
                       ((y64 & 8ull) << (3 + log_bpp)) + ((y64 & 1ull) << 4);
  const uint64_t elem = (((off & ~511ull) << 3) + ((off & 448ull) << 2) + (off & 63ull) +
                         ((y64 & 16ull) << 7) +
                         (((((y64 & 8ull) >> 2) + (x64 >> 3)) & 3ull) << 6)) >>
                        log_bpp;
  return static_cast<uint32_t>(elem);
}

void SwapBytesForEndian(uint8_t* dst, const uint8_t* src, size_t nbytes, uint32_t endian) {
  if (endian == 0u) {
    std::memcpy(dst, src, nbytes);
  } else if (endian == 1u) {
    for (size_t i = 0; i < nbytes; i += 2) {
      dst[i] = src[i + 1];
      dst[i + 1] = src[i];
    }
  } else if (endian == 2u) {
    for (size_t i = 0; i < nbytes; i += 4) {
      dst[i] = src[i + 3];
      dst[i + 1] = src[i + 2];
      dst[i + 2] = src[i + 1];
      dst[i + 3] = src[i];
    }
  } else if (endian == 3u) {
    for (size_t i = 0; i < nbytes; i += 4) {
      dst[i] = src[i + 2];
      dst[i + 1] = src[i + 3];
      dst[i + 2] = src[i];
      dst[i + 3] = src[i + 1];
    }
  } else {
    Fail("unsupported texture endian mode");
  }
}

uint16_t Pack565(int r, int g, int b) {
  const uint32_t r5 = static_cast<uint32_t>(std::clamp((r * 31 + 127) / 255, 0, 31));
  const uint32_t g6 = static_cast<uint32_t>(std::clamp((g * 63 + 127) / 255, 0, 63));
  const uint32_t b5 = static_cast<uint32_t>(std::clamp((b * 31 + 127) / 255, 0, 31));
  return static_cast<uint16_t>((r5 << 11) | (g6 << 5) | b5);
}

void Expand565(uint16_t c, int out[3]) {
  out[0] = static_cast<int>((c >> 11) & 31u) * 255 / 31;
  out[1] = static_cast<int>((c >> 5) & 63u) * 255 / 63;
  out[2] = static_cast<int>(c & 31u) * 255 / 31;
}

void DecodeColorBlockPalette(uint16_t c0, uint16_t c1, bool allow_punchout, int pal[4][4]) {
  Expand565(c0, pal[0]);
  Expand565(c1, pal[1]);
  pal[0][3] = 255;
  pal[1][3] = 255;
  pal[2][3] = 255;
  const bool four_color = !allow_punchout || (c0 > c1);
  if (four_color) {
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
}

void DecodeDxt1Block(const uint8_t* le, bool allow_punchout, uint8_t out_rgba[64]) {
  const uint16_t c0 = static_cast<uint16_t>(le[0] | (uint16_t(le[1]) << 8));
  const uint16_t c1 = static_cast<uint16_t>(le[2] | (uint16_t(le[3]) << 8));
  const uint32_t bits = uint32_t(le[4]) | (uint32_t(le[5]) << 8) |
                        (uint32_t(le[6]) << 16) | (uint32_t(le[7]) << 24);
  int pal[4][4]{};
  DecodeColorBlockPalette(c0, c1, allow_punchout, pal);
  for (int k = 0; k < 16; ++k) {
    const uint32_t idx = (bits >> (2 * k)) & 3u;
    out_rgba[size_t(k) * 4 + 0] = static_cast<uint8_t>(pal[idx][0]);
    out_rgba[size_t(k) * 4 + 1] = static_cast<uint8_t>(pal[idx][1]);
    out_rgba[size_t(k) * 4 + 2] = static_cast<uint8_t>(pal[idx][2]);
    out_rgba[size_t(k) * 4 + 3] = static_cast<uint8_t>(pal[idx][3]);
  }
}

void DecodeDxt3Block(const uint8_t* le, uint8_t out_rgba[64]) {
  DecodeDxt1Block(le + 8, false, out_rgba);
  for (int k = 0; k < 16; ++k) {
    const uint8_t byte = le[k / 2];
    const uint8_t nib = (k & 1) ? static_cast<uint8_t>(byte >> 4) : static_cast<uint8_t>(byte & 0xFu);
    out_rgba[size_t(k) * 4 + 3] = static_cast<uint8_t>(nib * 17u);
  }
}

void DecodeDxt5Block(const uint8_t* le, uint8_t out_rgba[64]) {
  DecodeDxt1Block(le + 8, false, out_rgba);
  const int a0 = le[0];
  const int a1 = le[1];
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
  for (int k = 0; k < 16; ++k) {
    const uint32_t ai = static_cast<uint32_t>((abits >> (3 * k)) & 7ull);
    out_rgba[size_t(k) * 4 + 3] = static_cast<uint8_t>(apal[ai]);
  }
}

void UntileDxtToRgba(std::span<const uint8_t> tiled, uint32_t width, uint32_t height,
                     const FormatSpec& spec, uint32_t endian, std::vector<uint8_t>& out_rgba,
                     bool* out_has_alpha_cutout) {
  const auto [bw, bh] = ElemDims(width, height, spec);
  out_rgba.assign(size_t(width) * height * 4u, 0);
  uint8_t swapped[16]{};
  uint8_t block_px[64]{};
  bool any_cutout = false;

  for (uint32_t by = 0; by < bh; ++by) {
    for (uint32_t bx = 0; bx < bw; ++bx) {
      const size_t off = static_cast<size_t>(TiledElemIdx(bx, by, bw, spec.log_bpp)) * spec.elem_bytes;
      SwapBytesForEndian(swapped, tiled.data() + off, spec.elem_bytes, endian);
      if (spec.fmt == 18u) {
        DecodeDxt1Block(swapped, true, block_px);
      } else if (spec.fmt == 19u) {
        DecodeDxt3Block(swapped, block_px);
      } else {
        DecodeDxt5Block(swapped, block_px);
      }

      for (uint32_t dy = 0; dy < 4u; ++dy) {
        const uint32_t py = by * 4u + dy;
        if (py >= height) break;
        for (uint32_t dx = 0; dx < 4u; ++dx) {
          const uint32_t px = bx * 4u + dx;
          if (px >= width) break;
          const size_t sidx = (size_t(dy) * 4u + dx) * 4u;
          const size_t didx = (size_t(py) * width + px) * 4u;
          out_rgba[didx + 0] = block_px[sidx + 0];
          out_rgba[didx + 1] = block_px[sidx + 1];
          out_rgba[didx + 2] = block_px[sidx + 2];
          out_rgba[didx + 3] = block_px[sidx + 3];
          if (block_px[sidx + 3] < 128u) any_cutout = true;
        }
      }
    }
  }
  if (out_has_alpha_cutout) *out_has_alpha_cutout = any_cutout;
}

uint8_t SwizzleChannel(const uint8_t chan[4], uint32_t swizzle) {
  if (swizzle <= 3u) return chan[swizzle];
  if (swizzle == 4u) return 0u;
  if (swizzle == 5u) return 255u;
  Fail("unsupported TX2D swizzle selector");
}

void Untile8888ToRgba(std::span<const uint8_t> tiled, uint32_t width, uint32_t height,
                      uint32_t endian, uint32_t swizzle_w3, std::vector<uint8_t>& out_rgba) {
  const uint32_t sx = (swizzle_w3 >> 1) & 7u;
  const uint32_t sy = (swizzle_w3 >> 4) & 7u;
  const uint32_t sz = (swizzle_w3 >> 7) & 7u;
  const uint32_t sw = (swizzle_w3 >> 10) & 7u;

  out_rgba.resize(size_t(width) * height * 4u);
  uint8_t chan[4]{};
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) {
      const size_t off = static_cast<size_t>(TiledElemIdx(x, y, width, 2u)) * 4u;
      SwapBytesForEndian(chan, tiled.data() + off, 4u, endian);
      const size_t didx = (size_t(y) * width + x) * 4u;
      out_rgba[didx + 0] = SwizzleChannel(chan, sx);
      out_rgba[didx + 1] = SwizzleChannel(chan, sy);
      out_rgba[didx + 2] = SwizzleChannel(chan, sz);
      out_rgba[didx + 3] = SwizzleChannel(chan, sw);
    }
  }
}

void UntileRaw4ToLinear(std::span<const uint8_t> tiled, uint32_t width, uint32_t height,
                        std::vector<uint8_t>& out_raw) {
  out_raw.resize(size_t(width) * height * 4u);
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) {
      const size_t off = static_cast<size_t>(TiledElemIdx(x, y, width, 2u)) * 4u;
      const size_t didx = (size_t(y) * width + x) * 4u;
      std::memcpy(out_raw.data() + didx, tiled.data() + off, 4u);
    }
  }
}

void BoxFilter2x(std::span<const uint8_t> src, uint32_t src_w, uint32_t src_h,
                 bool dxt1_alpha_weighted, uint32_t* out_w, uint32_t* out_h,
                 std::vector<uint8_t>& dst) {
  const uint32_t dw = std::max<uint32_t>(1u, src_w / 2u);
  const uint32_t dh = std::max<uint32_t>(1u, src_h / 2u);
  dst.resize(size_t(dw) * dh * 4u);

  for (uint32_t y = 0; y < dh; ++y) {
    const uint32_t y0 = std::min(y * 2u, src_h - 1u);
    const uint32_t y1 = std::min(y * 2u + 1u, src_h - 1u);
    for (uint32_t x = 0; x < dw; ++x) {
      const uint32_t x0 = std::min(x * 2u, src_w - 1u);
      const uint32_t x1 = std::min(x * 2u + 1u, src_w - 1u);
      const uint8_t* p[4] = {
          src.data() + (size_t(y0) * src_w + x0) * 4u,
          src.data() + (size_t(y0) * src_w + x1) * 4u,
          src.data() + (size_t(y1) * src_w + x0) * 4u,
          src.data() + (size_t(y1) * src_w + x1) * 4u,
      };
      const size_t didx = (size_t(y) * dw + x) * 4u;
      if (dxt1_alpha_weighted) {
        int opaque_cnt = 0;
        int sr = 0, sg = 0, sb = 0;
        for (int i = 0; i < 4; ++i) {
          if (p[i][3] >= 128u) {
            ++opaque_cnt;
            sr += p[i][0];
            sg += p[i][1];
            sb += p[i][2];
          }
        }
        if (opaque_cnt == 0) {
          dst[didx + 0] = 0;
          dst[didx + 1] = 0;
          dst[didx + 2] = 0;
          dst[didx + 3] = 0;
        } else {
          const int half = opaque_cnt / 2;
          dst[didx + 0] = static_cast<uint8_t>((sr + half) / opaque_cnt);
          dst[didx + 1] = static_cast<uint8_t>((sg + half) / opaque_cnt);
          dst[didx + 2] = static_cast<uint8_t>((sb + half) / opaque_cnt);
          dst[didx + 3] = static_cast<uint8_t>(opaque_cnt >= 2 ? 255 : 0);
        }
      } else {
        for (int c = 0; c < 4; ++c) {
          const uint32_t sum = uint32_t(p[0][c]) + p[1][c] + p[2][c] + p[3][c] + 2u;
          dst[didx + size_t(c)] = static_cast<uint8_t>(sum / 4u);
        }
      }
    }
  }
  *out_w = dw;
  *out_h = dh;
}

struct ColorCandidate {
  uint16_t c0 = 0;
  uint16_t c1 = 0;
  uint32_t bits = 0;
  int64_t err = std::numeric_limits<int64_t>::max();
  uint8_t idx[16]{};
};

void EvalColorCandidate(const int px[16][3], const bool opaque[16], bool four_color,
                        uint16_t q0, uint16_t q1, ColorCandidate& cand) {
  uint16_t c0 = q0;
  uint16_t c1 = q1;
  if (four_color) {
    if (c0 < c1) std::swap(c0, c1);
    // Keep c0 > c1 if c0 == c1? In 4-color DXT1, if c0 == c1 only index 0 uses pal[0];
    // For DXT5/3 or opaque DXT1 with c0 > c1, standard 4-color interpolation applies.
  } else {
    if (c0 > c1) std::swap(c0, c1);
  }

  int pal[4][4]{};
  DecodeColorBlockPalette(c0, c1, !four_color, pal);

  const int num_entries = (four_color ? (c0 > c1 ? 4 : 1) : (c0 < c1 ? 3 : 1));
  int64_t total_err = 0;
  uint32_t bits = 0;
  for (int k = 0; k < 16; ++k) {
    if (!four_color && !opaque[k]) {
      cand.idx[k] = 3u;
      bits |= 3u << (2 * k);
      continue;
    }
    int64_t best_d = std::numeric_limits<int64_t>::max();
    uint8_t best_i = 0u;
    for (int e = 0; e < num_entries; ++e) {
      const int64_t dr = px[k][0] - pal[e][0];
      const int64_t dg = px[k][1] - pal[e][1];
      const int64_t db = px[k][2] - pal[e][2];
      const int64_t d = dr * dr + dg * dg + db * db;
      if (d < best_d) {
        best_d = d;
        best_i = static_cast<uint8_t>(e);
      }
    }
    total_err += best_d;
    cand.idx[k] = best_i;
    bits |= uint32_t(best_i) << (2 * k);
  }

  // If four_color and c0 == c1 in DXT1, force c0 > c1 when c0 > 0 would only matter if
  // index != 0 (never happens when num_entries == 1, and pal[0] == Expand565(c0) either way).
  cand.c0 = c0;
  cand.c1 = c1;
  cand.bits = bits;
  cand.err = total_err;
}

int64_t DivRoundSigned(int64_t num, int64_t den) {
  if (num >= 0) return (num + den / 2) / den;
  return -((-num + den / 2) / den);
}

bool RefineColorEndpoints(const int px[16][3], const bool opaque[16], bool four_color,
                          const uint8_t idx[16], uint16_t* out_q0, uint16_t* out_q1) {
  static constexpr int64_t kW4[4] = {3, 0, 2, 1};
  static constexpr int64_t kW3[4] = {2, 0, 1, 0};
  const int64_t scale = four_color ? 3 : 2;
  const int64_t* w0_tab = four_color ? kW4 : kW3;

  int64_t a = 0, b = 0, c = 0;
  int64_t x[3]{}, y[3]{};
  for (int k = 0; k < 16; ++k) {
    if (!four_color && !opaque[k]) continue;
    const uint8_t e = idx[k];
    if (!four_color && e == 3u) continue;
    const int64_t u = w0_tab[e];
    const int64_t v = scale - u;
    a += u * u;
    b += u * v;
    c += v * v;
    for (int ch = 0; ch < 3; ++ch) {
      x[ch] += scale * u * px[k][ch];
      y[ch] += scale * v * px[k][ch];
    }
  }
  const int64_t det = a * c - b * b;
  if (det <= 0) return false;
  int e0[3]{}, e1[3]{};
  for (int ch = 0; ch < 3; ++ch) {
    e0[ch] = std::clamp(static_cast<int>(DivRoundSigned(c * x[ch] - b * y[ch], det)), 0, 255);
    e1[ch] = std::clamp(static_cast<int>(DivRoundSigned(a * y[ch] - b * x[ch], det)), 0, 255);
  }
  *out_q0 = Pack565(e0[0], e0[1], e0[2]);
  *out_q1 = Pack565(e1[0], e1[1], e1[2]);
  return true;
}

void EncodeColorBlock(const uint8_t block_rgba[64], bool allow_punchout, uint8_t out_le[8]) {
  int px[16][3]{};
  bool opaque[16]{};
  int active_cnt = 0;
  int min_c[3]{255, 255, 255};
  int max_c[3]{0, 0, 0};
  int sum_c[3]{0, 0, 0};
  int first_active = -1;

  for (int k = 0; k < 16; ++k) {
    const uint8_t* p = block_rgba + size_t(k) * 4u;
    px[k][0] = p[0];
    px[k][1] = p[1];
    px[k][2] = p[2];
    opaque[k] = !allow_punchout || (p[3] >= 128u);
    if (opaque[k]) {
      if (first_active < 0) first_active = k;
      ++active_cnt;
      for (int ch = 0; ch < 3; ++ch) {
        min_c[ch] = std::min(min_c[ch], px[k][ch]);
        max_c[ch] = std::max(max_c[ch], px[k][ch]);
        sum_c[ch] += px[k][ch];
      }
    }
  }

  if (active_cnt == 0) {
    // Fully transparent punch-out alpha block: c0 = c1 = 0 (<=), all indices 3.
    std::memset(out_le, 0, 4);
    std::memset(out_le + 4, 0xFF, 4);
    return;
  }

  const bool has_alpha_cutout = allow_punchout && (active_cnt < 16);
  const bool four_color = !has_alpha_cutout;

  const uint16_t q_bbox_min = Pack565(min_c[0], min_c[1], min_c[2]);
  const uint16_t q_bbox_max = Pack565(max_c[0], max_c[1], max_c[2]);
  if (q_bbox_min == q_bbox_max) {
    uint16_t c0 = q_bbox_max;
    uint16_t c1 = q_bbox_min;
    uint32_t bits = 0;
    if (!four_color) {
      for (int k = 0; k < 16; ++k) {
        if (!opaque[k]) bits |= 3u << (2 * k);
      }
    } else if (c0 > 0) {
      c1 = 0;
    }
    out_le[0] = static_cast<uint8_t>(c0 & 0xFFu);
    out_le[1] = static_cast<uint8_t>(c0 >> 8);
    out_le[2] = static_cast<uint8_t>(c1 & 0xFFu);
    out_le[3] = static_cast<uint8_t>(c1 >> 8);
    out_le[4] = static_cast<uint8_t>(bits & 0xFFu);
    out_le[5] = static_cast<uint8_t>((bits >> 8) & 0xFFu);
    out_le[6] = static_cast<uint8_t>((bits >> 16) & 0xFFu);
    out_le[7] = static_cast<uint8_t>((bits >> 24) & 0xFFu);
    return;
  }

  // Integer principal axis via 6 steps of covariance power iteration.
  int64_t cov[3][3]{};
  int64_t axis[3] = {max_c[0] - min_c[0], max_c[1] - min_c[1], max_c[2] - min_c[2]};
  for (int k = 0; k < 16; ++k) {
    if (!opaque[k]) continue;
    const int64_t d[3] = {
        int64_t(active_cnt) * px[k][0] - sum_c[0],
        int64_t(active_cnt) * px[k][1] - sum_c[1],
        int64_t(active_cnt) * px[k][2] - sum_c[2],
    };
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) cov[i][j] += d[i] * d[j];
  }
  for (int round = 0; round < 6; ++round) {
    int64_t nv[3]{};
    for (int i = 0; i < 3; ++i)
      nv[i] = cov[i][0] * axis[0] + cov[i][1] * axis[1] + cov[i][2] * axis[2];
    const int64_t m = std::max({std::abs(nv[0]), std::abs(nv[1]), std::abs(nv[2])});
    if (m == 0) break;
    for (int i = 0; i < 3; ++i) axis[i] = (nv[i] * 1024) / m;
  }

  int p_lo = first_active;
  int p_hi = first_active;
  int64_t dot_lo = std::numeric_limits<int64_t>::max();
  int64_t dot_hi = std::numeric_limits<int64_t>::min();
  for (int k = 0; k < 16; ++k) {
    if (!opaque[k]) continue;
    const int64_t dot = int64_t(px[k][0]) * axis[0] + int64_t(px[k][1]) * axis[1] +
                        int64_t(px[k][2]) * axis[2];
    if (dot < dot_lo) {
      dot_lo = dot;
      p_lo = k;
    }
    if (dot > dot_hi) {
      dot_hi = dot;
      p_hi = k;
    }
  }

  const uint16_t q_proj_lo = Pack565(px[p_lo][0], px[p_lo][1], px[p_lo][2]);
  const uint16_t q_proj_hi = Pack565(px[p_hi][0], px[p_hi][1], px[p_hi][2]);
  const int inset_r = (max_c[0] - min_c[0]) / 16;
  const int inset_g = (max_c[1] - min_c[1]) / 16;
  const int inset_b = (max_c[2] - min_c[2]) / 16;
  const uint16_t q_in_lo = Pack565(min_c[0] + inset_r, min_c[1] + inset_g, min_c[2] + inset_b);
  const uint16_t q_in_hi = Pack565(max_c[0] - inset_r, max_c[1] - inset_g, max_c[2] - inset_b);

  const std::pair<uint16_t, uint16_t> starts[3] = {
      {q_proj_hi, q_proj_lo},
      {q_bbox_max, q_bbox_min},
      {q_in_hi, q_in_lo},
  };

  ColorCandidate best;
  for (const auto& [sq0, sq1] : starts) {
    ColorCandidate cur;
    EvalColorCandidate(px, opaque, four_color, sq0, sq1, cur);
    if (cur.err < best.err) best = cur;
    for (int refine = 0; refine < 4; ++refine) {
      uint16_t rq0 = 0, rq1 = 0;
      if (!RefineColorEndpoints(px, opaque, four_color, cur.idx, &rq0, &rq1)) break;
      ColorCandidate next;
      EvalColorCandidate(px, opaque, four_color, rq0, rq1, next);
      if (next.err < best.err) best = next;
      if (next.bits == cur.bits && next.c0 == cur.c0 && next.c1 == cur.c1) break;
      cur = next;
    }
  }

  if (four_color && best.c0 == best.c1) {
    best.bits = 0;
    if (best.c0 > 0) best.c1 = 0;
  }

  out_le[0] = static_cast<uint8_t>(best.c0 & 0xFFu);
  out_le[1] = static_cast<uint8_t>(best.c0 >> 8);
  out_le[2] = static_cast<uint8_t>(best.c1 & 0xFFu);
  out_le[3] = static_cast<uint8_t>(best.c1 >> 8);
  out_le[4] = static_cast<uint8_t>(best.bits & 0xFFu);
  out_le[5] = static_cast<uint8_t>((best.bits >> 8) & 0xFFu);
  out_le[6] = static_cast<uint8_t>((best.bits >> 16) & 0xFFu);
  out_le[7] = static_cast<uint8_t>((best.bits >> 24) & 0xFFu);
}

struct AlphaCandidate {
  uint8_t a0 = 0;
  uint8_t a1 = 0;
  uint64_t bits = 0;
  int64_t err = std::numeric_limits<int64_t>::max();
};

AlphaCandidate EvalDxt5Alpha(const int alphas[16], uint8_t a0, uint8_t a1) {
  int apal[8]{a0, a1};
  if (a0 > a1) {
    for (int i = 0; i < 6; ++i) apal[2 + i] = ((6 - i) * int(a0) + (1 + i) * int(a1)) / 7;
  } else {
    for (int i = 0; i < 4; ++i) apal[2 + i] = ((4 - i) * int(a0) + (1 + i) * int(a1)) / 5;
    apal[6] = 0;
    apal[7] = 255;
  }
  AlphaCandidate c;
  c.a0 = a0;
  c.a1 = a1;
  c.err = 0;
  for (int k = 0; k < 16; ++k) {
    int best_d = std::numeric_limits<int>::max();
    uint64_t best_i = 0;
    for (int e = 0; e < 8; ++e) {
      const int d = alphas[k] - apal[e];
      const int sq = d * d;
      if (sq < best_d) {
        best_d = sq;
        best_i = static_cast<uint64_t>(e);
      }
    }
    c.err += best_d;
    c.bits |= best_i << (3 * k);
  }
  return c;
}

void EncodeDxt5Block(const uint8_t block_rgba[64], uint8_t out_le[16]) {
  int alphas[16]{};
  int min_a = 255;
  int max_a = 0;
  int min_int = 255;
  int max_int = 0;
  bool any_int = false;
  for (int k = 0; k < 16; ++k) {
    const int a = block_rgba[size_t(k) * 4u + 3];
    alphas[k] = a;
    min_a = std::min(min_a, a);
    max_a = std::max(max_a, a);
    if (a > 0 && a < 255) {
      any_int = true;
      min_int = std::min(min_int, a);
      max_int = std::max(max_int, a);
    }
  }

  AlphaCandidate best;
  if (min_a == max_a) {
    best.a0 = static_cast<uint8_t>(min_a);
    best.a1 = static_cast<uint8_t>(min_a);
    best.bits = 0;
  } else {
    best = EvalDxt5Alpha(alphas, static_cast<uint8_t>(max_a), static_cast<uint8_t>(min_a));
    if (any_int && (min_a == 0 || max_a == 255)) {
      const AlphaCandidate c6 =
          EvalDxt5Alpha(alphas, static_cast<uint8_t>(min_int), static_cast<uint8_t>(max_int));
      if (c6.err < best.err) best = c6;
    }
  }

  out_le[0] = best.a0;
  out_le[1] = best.a1;
  for (int i = 0; i < 6; ++i) {
    out_le[2 + i] = static_cast<uint8_t>((best.bits >> (8 * i)) & 0xFFull);
  }
  EncodeColorBlock(block_rgba, false, out_le + 8);
}

void EncodeDxt3Block(const uint8_t block_rgba[64], uint8_t out_le[16]) {
  for (int k = 0; k < 16; k += 2) {
    const uint8_t a0 = static_cast<uint8_t>((int(block_rgba[size_t(k) * 4u + 3]) * 15 + 127) / 255);
    const uint8_t a1 =
        static_cast<uint8_t>((int(block_rgba[size_t(k + 1) * 4u + 3]) * 15 + 127) / 255);
    out_le[k / 2] = static_cast<uint8_t>((a0 & 0xFu) | ((a1 & 0xFu) << 4));
  }
  EncodeColorBlock(block_rgba, false, out_le + 8);
}

std::vector<uint8_t> EncodeRgbaToTiledDxt(std::span<const uint8_t> rgba, uint32_t width,
                                          uint32_t height, const FormatSpec& spec,
                                          uint32_t endian) {
  Require(spec.is_block, "EncodeRgbaToTiledDxt requires a block format");
  const auto [bw, bh] = ElemDims(width, height, spec);
  std::vector<uint8_t> out(TiledByteSize(width, height, spec), 0);
  uint8_t block_px[64]{};
  uint8_t le[16]{};

  for (uint32_t by = 0; by < bh; ++by) {
    for (uint32_t bx = 0; bx < bw; ++bx) {
      for (uint32_t dy = 0; dy < 4u; ++dy) {
        const uint32_t py = std::min(by * 4u + dy, height - 1u);
        for (uint32_t dx = 0; dx < 4u; ++dx) {
          const uint32_t px = std::min(bx * 4u + dx, width - 1u);
          const size_t sidx = (size_t(py) * width + px) * 4u;
          const size_t didx = (size_t(dy) * 4u + dx) * 4u;
          std::memcpy(block_px + didx, rgba.data() + sidx, 4u);
        }
      }
      if (spec.fmt == 18u) {
        EncodeColorBlock(block_px, true, le);
      } else if (spec.fmt == 19u) {
        EncodeDxt3Block(block_px, le);
      } else {
        EncodeDxt5Block(block_px, le);
      }
      const size_t off =
          static_cast<size_t>(TiledElemIdx(bx, by, bw, spec.log_bpp)) * spec.elem_bytes;
      SwapBytesForEndian(out.data() + off, le, spec.elem_bytes, endian);
    }
  }
  return out;
}

std::vector<uint8_t> TileLinear4Byte(std::span<const uint8_t> linear, uint32_t width,
                                     uint32_t height) {
  const FormatSpec spec = GetFormatSpec(6u);
  std::vector<uint8_t> out(TiledByteSize(width, height, spec), 0);
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) {
      const size_t off = static_cast<size_t>(TiledElemIdx(x, y, width, 2u)) * 4u;
      const size_t sidx = (size_t(y) * width + x) * 4u;
      std::memcpy(out.data() + off, linear.data() + sidx, 4u);
    }
  }
  return out;
}

std::array<uint32_t, 6> ParseTx2dHeaderAndFc(std::span<const uint8_t> blob) {
  if (blob.size() == 0x34u) {
    Require(std::memcmp(blob.data(), kDoax2TxHead, 28) == 0, "unexpected DOAX2 TX2D header");
  } else if (blob.size() == 0x28u) {
    Require(std::memcmp(blob.data(), kDoa4TxHead, 16) == 0, "unexpected DOA4 TX2D header");
  } else {
    Fail("unsupported TX2D descriptor size");
  }
  return tp::TexFc(blob);
}

tp::Bytes BuildDoa4TxDesc(const std::array<uint32_t, 6>& fc) {
  be::Writer wr;
  wr.Bytes(kDoa4TxHead);
  for (uint32_t w : fc) wr.U32(w);
  return wr.Take();
}

tp::Bytes BuildDoa4BufDesc(bool is_vb, uint32_t off, uint32_t sz) {
  be::Writer wr;
  wr.Bytes(is_vb ? std::span<const uint8_t>(kDoa4VbHead) : std::span<const uint8_t>(kDoa4IbHead));
  wr.U32(be::CheckU32(uint64_t(off) | (is_vb ? 3ull : 0ull)));
  wr.U32(be::CheckU32(uint64_t(sz) | (is_vb ? 2ull : 0ull)));
  return wr.Take();
}

struct ParsedCat11 {
  std::vector<AccGirlAttach> girl_attaches;
  std::vector<uint32_t> bone_by_orig_oid;
};

ParsedCat11 ParseDoax2Cat11(std::span<const uint8_t> cat, size_t num_orig_objs) {
  Require(cat.size() >= 24u && std::memcmp(cat.data(), "CAT\0", 4) == 0, "invalid DOAX2 .cat header");
  const be::Reader r(cat);
  const uint32_t dir_off = r.U32(4);
  Require(uint64_t(dir_off) + 8ull <= cat.size(), ".cat directory offset out of range");
  const auto dir = tp::CatDir(cat);

  std::optional<uint32_t> t11_off;
  for (const auto& [typ, val] : dir) {
    if (typ == 11u) {
      t11_off = val;
      break;
    }
  }
  Require(t11_off.has_value(), ".cat missing type 11 accessory attach table");
  const auto slots = r.U32s(static_cast<int64_t>(*t11_off), 10u);

  ParsedCat11 out;
  out.bone_by_orig_oid.assign(num_orig_objs, UINT32_MAX);

  for (uint8_t si = 0; si < 9u; ++si) {
    uint64_t p = slots[si];
    size_t slot_records = 0;
    for (;;) {
      const uint32_t oid = r.U32(static_cast<int64_t>(p));
      if (oid == 0xFFFFFFFFu) {
        Require(slot_records > 0, ".cat girl slot has zero attachment records");
        break;
      }
      Require(++slot_records <= 256u, ".cat girl slot record count exceeds limit");
      Require(oid < num_orig_objs, ".cat type 11 object index out of range");
      const uint32_t bone = r.U32(static_cast<int64_t>(p + 4ull));
      if (out.bone_by_orig_oid[oid] == UINT32_MAX) {
        out.bone_by_orig_oid[oid] = bone;
      } else {
        Require(out.bone_by_orig_oid[oid] == bone, ".cat type 11 bone conflict for girl object");
      }

      AccGirlAttach rec;
      rec.girl_slot = si;
      rec.obj_index = oid;
      rec.bone_id = bone;
      for (int k = 0; k < 16; ++k) {
        rec.matrix[size_t(k)] = std::bit_cast<float>(r.U32(static_cast<int64_t>(p + 8ull + 4ull * k)));
      }
      out.girl_attaches.push_back(rec);
      p += 72ull;
    }
  }
  Require(!out.girl_attaches.empty(), ".cat has no girl attachment records");
  return out;
}

}  // namespace

std::vector<uint8_t> DownscaleTiledDxt2x(std::span<const uint8_t> tiled_bytes,
                                         uint32_t width,
                                         uint32_t height,
                                         uint32_t gpu_format,
                                         uint32_t* out_width,
                                         uint32_t* out_height) {
  Require(width > 0u && height > 0u && width <= kMaxDim && height <= kMaxDim,
          "DownscaleTiledDxt2x: invalid dimensions");
  const FormatSpec spec = GetFormatSpec(gpu_format);
  const size_t need = TiledByteSize(width, height, spec);
  Require(tiled_bytes.size() >= need, "DownscaleTiledDxt2x: truncated tiled buffer");

  if (width <= 64u && height <= 64u) {
    if (out_width) *out_width = width;
    if (out_height) *out_height = height;
    return std::vector<uint8_t>(tiled_bytes.begin(),
                                tiled_bytes.begin() + static_cast<std::ptrdiff_t>(need));
  }

  uint32_t ow = 0;
  uint32_t oh = 0;
  std::vector<uint8_t> out;
  if (spec.fmt == 6u) {
    std::vector<uint8_t> linear;
    std::vector<uint8_t> down;
    UntileRaw4ToLinear(tiled_bytes.subspan(0, need), width, height, linear);
    BoxFilter2x(linear, width, height, false, &ow, &oh, down);
    out = TileLinear4Byte(down, ow, oh);
  } else {
    std::vector<uint8_t> rgba;
    std::vector<uint8_t> down;
    bool has_cutout = false;
    UntileDxtToRgba(tiled_bytes.subspan(0, need), width, height, spec, spec.default_endian, rgba,
                    &has_cutout);
    BoxFilter2x(rgba, width, height, (spec.fmt == 18u && has_cutout), &ow, &oh, down);
    out = EncodeRgbaToTiledDxt(down, ow, oh, spec, spec.default_endian);
  }

  if (out_width) *out_width = ow;
  if (out_height) *out_height = oh;
  return out;
}

AccChunk ConvertAccessory(std::span<const uint8_t> doax2_tpr,
                          std::span<const uint8_t> doax2_cat,
                          const AccessoryRecipe& recipe) {
  Require(static_cast<uint8_t>(recipe.category) <= 2u, "invalid accessory category");
  const tp::Xpr x = tp::Xpr::Parse(doax2_tpr);
  const auto user_idxs = x.OfType(tp::MakeFourcc("USER"));
  Require(user_idxs.size() >= 4u, "DOAX2 accessory .tpr missing USER metadata chunks");

  const auto orig_geos = tp::ParseMdlGeo(x.res[user_idxs[1]].blob);
  const auto orig_infos = tp::ParseMdlInfo(x.res[user_idxs[2]].blob);
  const auto orig_nodes = tp::ParseHie(x.res[user_idxs[3]].blob);
  Require(!orig_geos.empty(), "accessory .tpr has zero ObjGeo entries");
  Require(orig_geos.size() == orig_infos.size(), "MdlGeo / MdlInfo object count mismatch");
  Require(orig_geos.size() == orig_nodes.size(), "MdlGeo / Hie node count mismatch");
  for (size_t i = 0; i < orig_geos.size(); ++i) {
    Require(orig_geos[i].NodeIndex() == i && orig_infos[i].words[1] == i &&
                orig_nodes[i].id == static_cast<int64_t>(i),
            "unexpected ObjGeo/ObjInfo/Hie index mapping in DOAX2 .tpr");
  }

  const auto tx_idxs = x.OfType(tp::MakeFourcc("TX2D"));
  const auto vb_idxs = x.OfType(tp::MakeFourcc("VBUF"));
  const auto ib_idxs = x.OfType(tp::MakeFourcc("IBUF"));
  Require(!tx_idxs.empty() && !vb_idxs.empty() && !ib_idxs.empty(),
          "accessory .tpr missing TX2D/VBUF/IBUF resources");

  const ParsedCat11 cat11 = ParseDoax2Cat11(doax2_cat, orig_geos.size());

  // Identify kept (girl-used) objects vs Zack-only (slot 9) objects.
  std::vector<uint32_t> kept_orig_oids;
  std::vector<uint32_t> old_to_new_oid(orig_geos.size(), UINT32_MAX);
  for (uint32_t oi = 0; oi < orig_geos.size(); ++oi) {
    if (cat11.bone_by_orig_oid[oi] != UINT32_MAX) {
      old_to_new_oid[oi] = static_cast<uint32_t>(kept_orig_oids.size());
      kept_orig_oids.push_back(oi);
    }
  }
  Require(!kept_orig_oids.empty(), "accessory has no girl-attached objects");

  // Normalize kept DOAX2 meshes for DOA4 compatibility BEFORE collecting kept textures so
  // textures referenced only by dropped DOAX2-only stage-3 (kind=7) slots are cleanly pruned:
  //   - DOAX2 4-stage shader 0x3B (stage 3 kind=7, tanline/wetness) -> DOA4 3-stage 0x34.
  //   - DOAX2 3-stage shader 0x33 (absent from DOA4 retail) -> DOA4 3-stage 0x34.
  std::vector<std::vector<tp::Bytes>> normalized_meshes(kept_orig_oids.size());
  for (size_t new_oi = 0; new_oi < kept_orig_oids.size(); ++new_oi) {
    const tp::ObjGeo& g = orig_geos[kept_orig_oids[new_oi]];
    auto& dst_meshes = normalized_meshes[new_oi];
    dst_meshes.reserve(g.meshes.size());
    for (const tp::Bytes& m : g.meshes) {
      tp::Bytes mm = m;
      const auto [stage_base, nst] = tp::MeshStageBase(mm);
      if (stage_base >= 0x34) {
        const be::Reader mrd(mm);
        const uint32_t shader_id = mrd.U32(0x30);
        if (nst == 4u) {
          const auto stages = tp::MeshTextures(mm);
          Require(stages.size() == 4u && stages[3].kind == 7u,
                  "ConvertAccessory: unexpected 4-stage mesh (stage 3 kind != 7)");
          Require(shader_id == 0x3Bu, "ConvertAccessory: unexpected 4-stage mesh shader ID");
          Require(mm.size() >= 0x40u, "ConvertAccessory: 4-stage mesh shorter than one stage");
          mm.resize(mm.size() - 0x40u);
          be::PackIntoU32(mm, 0x18u, 3u);
          be::PackIntoU32(mm, 0x30u, 0x34u);
        } else if (shader_id == 0x33u) {
          // DOAX2 shader 0x33 ignores SpeqObjCol and ships with specular (1,1,1) / power 0.0
          // plus stage 0/1 usage 0 (feet_013 sneakers, head_022..025 Morning Glory). On DOA4
          // 0x34, power 0 blows out to pure flat white; zero specular and set power 50 + usage 1.
          be::PackIntoU32(mm, 0x30u, 0x34u);
          const uint32_t mat_off = mrd.U32(0x20);
          if (mat_off != 0u && uint64_t(mat_off) + 0x34u <= mm.size()) {
            be::PackIntoU32(mm, static_cast<size_t>(mat_off) + 0x20u, 0u);
            be::PackIntoU32(mm, static_cast<size_t>(mat_off) + 0x24u, 0u);
            be::PackIntoU32(mm, static_cast<size_t>(mat_off) + 0x28u, 0u);
            be::PackIntoU32(mm, static_cast<size_t>(mat_off) + 0x30u, std::bit_cast<uint32_t>(50.0f));
          }
          for (uint32_t k = 0; k < 2u && k < nst; ++k) {
            const size_t usage_at = static_cast<size_t>(stage_base) + size_t(k) * 0x40u + 4u;
            if (usage_at + 4u <= mm.size() && be::Reader(mm).U32(static_cast<int64_t>(usage_at)) == 0u) {
              be::PackIntoU32(mm, usage_at, 1u);
            }
          }
        }
      }
      dst_meshes.push_back(std::move(mm));
    }
  }

  // Collect referenced IBUF and TX2D indices across kept ObjGeos (VBUFs are rebuilt expanded per Decl).
  std::vector<bool> keep_ib(ib_idxs.size(), false);
  std::vector<bool> keep_tx(tx_idxs.size(), false);
  for (size_t new_oi = 0; new_oi < kept_orig_oids.size(); ++new_oi) {
    const tp::ObjGeo& g = orig_geos[kept_orig_oids[new_oi]];
    for (const tp::Decl& d : g.decls) {
      Require(!d.tails.empty(), "GeoDecl has empty tails");
      for (const tp::Bytes& tail : d.tails) {
        Require(tail.size() >= 16u, "GeoDecl tail too short");
        const uint32_t vbi = be::Reader(tail).U32(0);
        Require(vbi < vb_idxs.size(), "ObjGeo VBUF index out of range");
      }
      const uint32_t ibi = d.head[2];
      Require(ibi < ib_idxs.size(), "ObjGeo IBUF index out of range");
      keep_ib[ibi] = true;
    }
    for (const tp::Bytes& m : normalized_meshes[new_oi]) {
      for (const tp::MeshTexture& mt : tp::MeshTextures(m)) {
        if (mt.texture != 0xFFFFFFFFu) {
          Require(mt.texture < tx_idxs.size(), "ObjGeo mesh TX2D index out of range");
          keep_tx[mt.texture] = true;
        }
      }
    }
  }

  std::vector<uint32_t> ib_map(ib_idxs.size(), UINT32_MAX);
  std::vector<uint32_t> kept_ibs;
  for (size_t i = 0; i < ib_idxs.size(); ++i) {
    if (keep_ib[i]) {
      ib_map[i] = static_cast<uint32_t>(kept_ibs.size());
      kept_ibs.push_back(static_cast<uint32_t>(i));
    }
  }
  std::vector<uint32_t> tx_map(tx_idxs.size(), UINT32_MAX);
  std::vector<uint32_t> kept_txs;
  for (size_t i = 0; i < tx_idxs.size(); ++i) {
    if (keep_tx[i]) {
      tx_map[i] = static_cast<uint32_t>(kept_txs.size());
      kept_txs.push_back(static_cast<uint32_t>(i));
    }
  }
  Require(!kept_ibs.empty() && !kept_txs.empty(),
          "kept girl objects reference empty IBUF/TX2D set");

  // Remap kept ObjGeo, ObjInfo, Hie nodes, attach_bones, and girl_attaches.
  bool any_parented = false;
  for (uint32_t old_oi : kept_orig_oids) {
    Require(orig_infos[old_oi].palette.empty(),
            "ConvertAccessory: skinned ObjInfo::palette is not supported");
    Require(orig_nodes[old_oi].parent >= -1, "ConvertAccessory: invalid negative Hie parent");
    if (orig_nodes[old_oi].parent >= 0) any_parented = true;
  }
  std::vector<std::vector<double>> world_mats;
  if (any_parented) {
    struct WorldCtx {
      const std::vector<tp::Node>* nodes;
      std::vector<std::vector<double>>* out;
    } ctx{&orig_nodes, &world_mats};
    sc::num::RunUnderConvertEnv(
        [](void* raw) {
          auto* c = static_cast<WorldCtx*>(raw);
          *c->out = tp::WorldMats(*c->nodes);
        },
        &ctx);
  }

  AccChunkData out_data;
  out_data.category = recipe.category;
  out_data.knockoff_eligible = recipe.knockoff_eligible;

  // Build expanded DOA4-native VBUFs (expanding HEND3N->F3 and H2->F2 and stripping TEXCOORD3,
  // matching doa4_suitconv ctx.expand=true so DOA4 uses only retail uncompressed vertex formats).
  constexpr uint32_t kDtF3 = 0x2A23B9u;
  constexpr uint32_t kDtF2 = 0x2C23A5u;
  constexpr uint32_t kDtHend3n = 0x2A2190u;
  constexpr uint32_t kDtH2 = 0x2C235Fu;
  const be::Reader xdata_rd(x.data);

  for (uint32_t new_oi = 0; new_oi < kept_orig_oids.size(); ++new_oi) {
    const uint32_t old_oi = kept_orig_oids[new_oi];
    tp::ObjGeo g = orig_geos[old_oi];
    be::PackIntoU32(g.pre, 4, new_oi);
    for (tp::Decl& d : g.decls) {
      d.head[2] = ib_map[d.head[2]];
      Require(d.tails.size() == 1u, "ConvertAccessory: multi-stream GeoDecl is not supported");
      const uint32_t old_vb = be::Reader(d.tails[0]).U32(0);
      const uint32_t old_stride = be::Reader(d.tails[0]).U32(4);
      const uint32_t nverts = d.head[5];
      const auto [orig_off, orig_sz] = tp::BufSpan(x.res[vb_idxs[old_vb]].blob);
      Require(orig_sz > 0u && uint64_t(orig_off) + orig_sz <= x.data.size(), "VBUF span out of range");

      struct ElemCopy {
        uint16_t src_off = 0;
        uint32_t src_type = 0;
        uint32_t src_size = 0;
      };
      std::vector<ElemCopy> plan;
      std::vector<tp::DeclElem> new_elems;
      uint32_t new_stride = 0;
      for (size_t ei = 0; ei + 1 < d.elems.size(); ++ei) {
        const tp::DeclElem& el = d.elems[ei];
        // Drop DOAX2 TEXCOORD3+ (used only by dropped stage-3 kind=7 shader 0x3B).
        if (el.e == 5u && el.f >= 3u) continue;
        const tp::DtEntry* dt = tp::DtFind(el.c);
        Require(dt != nullptr, "ConvertAccessory: unknown vertex element type");
        Require(uint32_t(el.b) + uint32_t(dt->size) <= old_stride,
                "ConvertAccessory: vertex element extends past source stride");
        plan.push_back({el.b, el.c, static_cast<uint32_t>(dt->size)});
        tp::DeclElem ne = el;
        ne.b = static_cast<uint16_t>(new_stride);
        if (el.c == kDtHend3n) {
          ne.c = kDtF3;
          new_stride += 12u;
        } else if (el.c == kDtH2) {
          ne.c = kDtF2;
          new_stride += 8u;
        } else {
          new_stride += static_cast<uint32_t>(dt->size);
        }
        new_elems.push_back(ne);
      }
      new_elems.push_back(d.elems.back());  // 0xFF terminator
      Require(new_stride > 0u, "ConvertAccessory: empty expanded vertex stride");
      Require(uint64_t(nverts) * old_stride <= orig_sz, "ConvertAccessory: VBUF shorter than nverts * stride");

      const uint32_t new_off = static_cast<uint32_t>(tp::Al(out_data.geo_data.size(), 16u));
      out_data.geo_data.resize(new_off, 0u);
      const size_t raw_vb_bytes = size_t(nverts) * new_stride;
      out_data.geo_data.reserve(size_t(new_off) + tp::Al(raw_vb_bytes, 16u));

      auto put_f32 = [&](double v) {
        const uint32_t bits = std::bit_cast<uint32_t>(sc::num::PackF32(v));
        out_data.geo_data.push_back(static_cast<uint8_t>(bits >> 24));
        out_data.geo_data.push_back(static_cast<uint8_t>(bits >> 16));
        out_data.geo_data.push_back(static_cast<uint8_t>(bits >> 8));
        out_data.geo_data.push_back(static_cast<uint8_t>(bits));
      };

      for (uint32_t v = 0; v < nverts; ++v) {
        const uint64_t vbase = uint64_t(orig_off) + uint64_t(v) * old_stride;
        for (const ElemCopy& ec : plan) {
          const int64_t sat = static_cast<int64_t>(vbase + ec.src_off);
          if (ec.src_type == kDtHend3n) {
            const auto nrm = tp::DecHend3n(xdata_rd.U32(sat));
            put_f32(nrm[0]);
            put_f32(nrm[1]);
            put_f32(nrm[2]);
          } else if (ec.src_type == kDtH2) {
            put_f32(tp::Half(xdata_rd.U16(sat)));
            put_f32(tp::Half(xdata_rd.U16(sat + 2)));
          } else {
            out_data.geo_data.insert(out_data.geo_data.end(), x.data.data() + sat,
                                     x.data.data() + sat + ec.src_size);
          }
        }
      }
      const uint32_t padded_sz = static_cast<uint32_t>(tp::Al(std::max<size_t>(raw_vb_bytes, 16u), 16u));
      out_data.geo_data.resize(size_t(new_off) + padded_sz, 0u);

      const uint32_t new_vb_idx = static_cast<uint32_t>(out_data.vbufs.size());
      out_data.vbufs.push_back(
          tp::Res{tp::MakeFourcc("VBUF"), BuildDoa4BufDesc(true, new_off, padded_sz)});
      d.elems = std::move(new_elems);
      d.head[4] = static_cast<uint32_t>(d.elems.size());
      be::PackIntoU32(d.tails[0], 0u, new_vb_idx);
      be::PackIntoU32(d.tails[0], 4u, new_stride);
    }

    g.meshes = std::move(normalized_meshes[new_oi]);
    for (tp::Bytes& m : g.meshes) {
      m = tp::MeshPatch(m, std::nullopt, std::nullopt, std::nullopt, std::nullopt,
                        [&](uint32_t old_t) -> uint64_t { return tx_map[old_t]; });
    }
    out_data.geos.push_back(std::move(g));

    tp::ObjInfo oi = orig_infos[old_oi];
    oi.words[1] = new_oi;
    out_data.infos.push_back(std::move(oi));

    tp::Node nd;
    if (orig_nodes[old_oi].parent >= 0) {
      nd = tp::Node::FromFloats(world_mats[old_oi], static_cast<int64_t>(new_oi), -1, {});
    } else {
      nd = orig_nodes[old_oi];
      nd.id = static_cast<int64_t>(new_oi);
      nd.parent = -1;
      nd.children.clear();
    }
    out_data.hie_nodes.push_back(std::move(nd));

    out_data.attach_bones.push_back(cat11.bone_by_orig_oid[old_oi]);
  }
  Require(!out_data.vbufs.empty(), "kept girl objects reference empty VBUF set");

  out_data.girl_attaches.reserve(cat11.girl_attaches.size());
  for (AccGirlAttach ga : cat11.girl_attaches) {
    const uint32_t new_oi = old_to_new_oid[ga.obj_index];
    Require(new_oi != UINT32_MAX, "girl attachment points to pruned object");
    ga.obj_index = new_oi;
    out_data.girl_attaches.push_back(ga);
  }

  // Build sorted resource offset table across original x.data to bound stored mip spans.
  std::vector<uint32_t> data_offs;
  data_offs.push_back(static_cast<uint32_t>(x.data.size()));
  for (size_t idx : tx_idxs) {
    const auto fc = ParseTx2dHeaderAndFc(x.res[idx].blob);
    data_offs.push_back(fc[1] & 0xFFFFF000u);
    if (fc[5] & 0xFFFFF000u) data_offs.push_back(fc[5] & 0xFFFFF000u);
  }
  for (size_t idx : vb_idxs) data_offs.push_back(tp::BufSpan(x.res[idx].blob).first);
  for (size_t idx : ib_idxs) data_offs.push_back(tp::BufSpan(x.res[idx].blob).first);
  std::sort(data_offs.begin(), data_offs.end());
  data_offs.erase(std::unique(data_offs.begin(), data_offs.end()), data_offs.end());
  auto SpanEndAfter = [&](uint32_t off) -> uint32_t {
    const auto it = std::upper_bound(data_offs.begin(), data_offs.end(), off);
    return (it == data_offs.end()) ? static_cast<uint32_t>(x.data.size()) : *it;
  };

  // Convert/downscale kept TX2D resources and pack 0x1000-aligned tex_data.
  for (uint32_t orig_ti : kept_txs) {
    const tp::Bytes& orig_blob = x.res[tx_idxs[orig_ti]].blob;
    std::array<uint32_t, 6> fc = ParseTx2dHeaderAndFc(orig_blob);
    const uint32_t fmt = fc[1] & 0x3Fu;
    const uint32_t endian = (fc[1] >> 6) & 3u;
    const uint32_t w = (fc[2] & 0x1FFFu) + 1u;
    const uint32_t h = ((fc[2] >> 13) & 0x1FFFu) + 1u;
    Require(w > 0u && h > 0u && w <= kMaxDim && h <= kMaxDim, "TX2D dimensions out of range");
    const uint32_t base = fc[1] & 0xFFFFF000u;
    const uint32_t mip = fc[5] & 0xFFFFF000u;
    const FormatSpec src_spec = GetFormatSpec(fmt);

    const uint32_t new_base = static_cast<uint32_t>(tp::Al(out_data.tex_data.size(), 0x1000u));
    out_data.tex_data.resize(new_base, 0u);

    uint32_t out_w = w;
    uint32_t out_h = h;
    FormatSpec dst_spec = src_spec;
    bool clear_packed_mips = false;

    if (src_spec.fmt == 6u) {
      // 8_8_8_8 -> decode swizzle, 2x box filter if >64, encode to tiled DXT5 (fmt=20).
      const size_t src_need = TiledByteSize(w, h, src_spec);
      Require(uint64_t(base) + src_need <= x.data.size(), "TX2D 8_8_8_8 base buffer out of range");
      std::vector<uint8_t> rgba;
      Untile8888ToRgba(std::span<const uint8_t>(x.data).subspan(base, src_need), w, h, endian, fc[3],
                       rgba);
      if (w > 64u || h > 64u) {
        std::vector<uint8_t> down;
        BoxFilter2x(rgba, w, h, false, &out_w, &out_h, down);
        rgba = std::move(down);
      }
      dst_spec = GetFormatSpec(20u);
      const auto tiled_dxt5 =
          EncodeRgbaToTiledDxt(rgba, out_w, out_h, dst_spec, dst_spec.default_endian);
      out_data.tex_data.insert(out_data.tex_data.end(), tiled_dxt5.begin(), tiled_dxt5.end());

      fc[1] = (new_base & 0xFFFFF000u) | (fc[1] & 0xF00u) | (dst_spec.default_endian << 6) | 20u;
      fc[3] = 0x00000D10u;
      clear_packed_mips = true;
    } else {
      Require(endian == src_spec.default_endian, "unexpected TX2D DXT endian mode");
      const uint32_t mip_min_level = (fc[4] >> 2u) & 0xFu;
      const uint32_t mip_max_level = (fc[4] >> 6u) & 0xFu;
      const bool packed_mips = (fc[5] & 0x800u) != 0u;
      const bool is_pot_w = (w & (w - 1u)) == 0u;
      const bool is_pot_h = (h & (h - 1u)) == 0u;
      const uint32_t mw = std::max<uint32_t>(1u, w / 2u);
      const uint32_t mh = std::max<uint32_t>(1u, h / 2u);
      const size_t mip_need = TiledByteSize(mw, mh, src_spec);
      const bool can_promote_mip1 = (w > 64u || h > 64u) && is_pot_w && is_pot_h &&
                                    (mip_max_level >= 1u) && (mip_min_level <= 1u) &&
                                    (!packed_mips || (mw > 16u && mh > 16u)) &&
                                    (mip != 0u) && (mip > base) && (mip < x.data.size()) &&
                                    (uint64_t(mip) + mip_need <= SpanEndAfter(mip));
      if (can_promote_mip1) {
        out_w = mw;
        out_h = mh;
        out_data.tex_data.insert(out_data.tex_data.end(), x.data.data() + mip,
                                 x.data.data() + mip + mip_need);
        clear_packed_mips = true;
      } else {
        const size_t src_need = TiledByteSize(w, h, src_spec);
        Require(uint64_t(base) + src_need <= x.data.size(), "TX2D DXT base buffer out of range");
        if (w > 64u || h > 64u) {
          const auto down = DownscaleTiledDxt2x(
              std::span<const uint8_t>(x.data).subspan(base, src_need), w, h, fmt, &out_w, &out_h);
          out_data.tex_data.insert(out_data.tex_data.end(), down.begin(), down.end());
          clear_packed_mips = true;
        } else {
          out_data.tex_data.insert(out_data.tex_data.end(), x.data.data() + base,
                                   x.data.data() + base + src_need);
        }
      }
      fc[1] = (new_base & 0xFFFFF000u) | (fc[1] & 0xFFFu);
    }

    const uint32_t pitch = AlignedPitch(out_w, dst_spec);
    fc[0] = (fc[0] & ~(0x1FFu << 22)) | ((pitch & 0x1FFu) << 22);
    fc[2] = (fc[2] & ~0x03FFFFFFu) | (((out_h - 1u) & 0x1FFFu) << 13) | ((out_w - 1u) & 0x1FFFu);
    fc[4] = fc[4] & ~0x3FCu;
    fc[5] = fc[5] & (clear_packed_mips ? 0x7FFu : 0xFFFu);
    out_data.textures.push_back(tp::Res{tp::MakeFourcc("TX2D"), BuildDoa4TxDesc(fc)});
  }
  out_data.tex_data.resize(static_cast<size_t>(tp::Al(out_data.tex_data.size(), 0x1000u)), 0u);

  // Pack kept IBUF buffers into 16-byte-aligned geo_data (expanded VBUFs were already packed above).
  for (uint32_t orig_ii : kept_ibs) {
    const auto [off, sz] = tp::BufSpan(x.res[ib_idxs[orig_ii]].blob);
    Require(sz > 0u && uint64_t(off) + sz <= x.data.size(), "IBUF span out of range");
    const uint32_t new_off = static_cast<uint32_t>(tp::Al(out_data.geo_data.size(), 16u));
    out_data.geo_data.resize(new_off, 0u);
    out_data.geo_data.insert(out_data.geo_data.end(), x.data.data() + off, x.data.data() + off + sz);
    const uint32_t padded_sz = static_cast<uint32_t>(tp::Al(sz, 16u));
    out_data.geo_data.resize(size_t(new_off) + padded_sz, 0u);
    out_data.ibufs.push_back(
        tp::Res{tp::MakeFourcc("IBUF"), BuildDoa4BufDesc(false, new_off, padded_sz)});
  }

  // Serialize deterministically into "D4AC" version 1 format.
  const tp::Bytes mdlgeo_blob = tp::BuildMdlGeo(out_data.geos);
  const tp::Bytes mdlinfo_blob = tp::BuildMdlInfo(out_data.infos);
  const tp::Bytes hie_blob = tp::BuildHie(out_data.hie_nodes);

  be::Writer wr;
  wr.Bytes(kChunkMagic);
  wr.U32(kChunkVersion);
  wr.U8(static_cast<uint8_t>(out_data.category));
  wr.U8(out_data.knockoff_eligible ? 1u : 0u);
  wr.U16(0u);
  wr.U32(out_data.geos.size());
  wr.U32(out_data.textures.size());
  wr.U32(out_data.vbufs.size());
  wr.U32(out_data.ibufs.size());
  wr.U32(out_data.girl_attaches.size());
  wr.U32(out_data.tex_data.size());
  wr.U32(out_data.geo_data.size());

  for (uint32_t bone : out_data.attach_bones) wr.U32(bone);
  for (const AccGirlAttach& ga : out_data.girl_attaches) {
    wr.U8(ga.girl_slot);
    wr.U8(0u);
    wr.U16(0u);
    wr.U32(ga.obj_index);
    wr.U32(ga.bone_id);
    for (float f : ga.matrix) wr.U32(std::bit_cast<uint32_t>(f));
  }
  wr.U32(mdlgeo_blob.size());
  wr.Bytes(mdlgeo_blob);
  wr.U32(mdlinfo_blob.size());
  wr.Bytes(mdlinfo_blob);
  wr.U32(hie_blob.size());
  wr.Bytes(hie_blob);

  auto WriteResVec = [&](const std::vector<tp::Res>& vec) {
    for (const tp::Res& res : vec) {
      wr.U32(res.blob.size());
      wr.Bytes(res.blob);
    }
  };
  WriteResVec(out_data.textures);
  WriteResVec(out_data.vbufs);
  WriteResVec(out_data.ibufs);
  wr.Bytes(out_data.tex_data);
  wr.Bytes(out_data.geo_data);

  return AccChunk{wr.Take()};
}

AccChunkData ParseAccChunk(std::span<const uint8_t> chunk_bytes) {
  Require(chunk_bytes.size() >= 40u && std::memcmp(chunk_bytes.data(), kChunkMagic, 4) == 0,
          "ParseAccChunk: invalid D4AC magic");
  const be::Reader r(chunk_bytes);
  Require(r.U32(4) == kChunkVersion, "ParseAccChunk: unsupported version");
  const uint8_t cat_raw = r.U8(8);
  const uint8_t ko_raw = r.U8(9);
  Require(cat_raw <= 2u && ko_raw <= 1u && r.U16(10) == 0u, "ParseAccChunk: invalid header flags");

  const uint32_t num_objs = r.U32(12);
  const uint32_t num_tex = r.U32(16);
  const uint32_t num_vb = r.U32(20);
  const uint32_t num_ib = r.U32(24);
  const uint32_t num_att = r.U32(28);
  const uint32_t tex_data_size = r.U32(32);
  const uint32_t geo_data_size = r.U32(36);

  Require(num_objs > 0u && num_objs <= kMaxChunkObjects, "ParseAccChunk: invalid object count");
  Require(num_tex > 0u && num_tex <= kMaxChunkResources, "ParseAccChunk: invalid texture count");
  Require(num_vb > 0u && num_vb <= kMaxChunkResources, "ParseAccChunk: invalid vbuf count");
  Require(num_ib > 0u && num_ib <= kMaxChunkResources, "ParseAccChunk: invalid ibuf count");
  Require(num_att > 0u && num_att <= kMaxGirlAttaches, "ParseAccChunk: invalid attach count");

  AccChunkData out;
  out.category = static_cast<Category>(cat_raw);
  out.knockoff_eligible = (ko_raw != 0u);

  uint64_t pos = 40ull;
  out.attach_bones = r.U32s(static_cast<int64_t>(pos), num_objs);
  pos += uint64_t(num_objs) * 4ull;

  // Validate attach records fit before reserving.
  Require(uint64_t(num_att) * 76ull <= chunk_bytes.size() && pos <= chunk_bytes.size() - uint64_t(num_att) * 76ull,
          "ParseAccChunk: truncated girl_attaches");
  out.girl_attaches.reserve(num_att);
  for (uint32_t i = 0; i < num_att; ++i) {
    AccGirlAttach ga;
    ga.girl_slot = r.U8(static_cast<int64_t>(pos));
    Require(ga.girl_slot < 9u && r.U8(static_cast<int64_t>(pos + 1ull)) == 0u &&
                r.U16(static_cast<int64_t>(pos + 2ull)) == 0u,
            "ParseAccChunk: invalid girl_attach header");
    ga.obj_index = r.U32(static_cast<int64_t>(pos + 4ull));
    Require(ga.obj_index < num_objs, "ParseAccChunk: girl_attach obj_index out of range");
    ga.bone_id = r.U32(static_cast<int64_t>(pos + 8ull));
    for (int k = 0; k < 16; ++k) {
      ga.matrix[size_t(k)] = std::bit_cast<float>(r.U32(static_cast<int64_t>(pos + 12ull + 4ull * k)));
    }
    out.girl_attaches.push_back(ga);
    pos += 76ull;
  }

  auto ReadBlob = [&]() -> std::span<const uint8_t> {
    const uint32_t sz = r.U32(static_cast<int64_t>(pos));
    pos += 4ull;
    be::ResolveOffset(static_cast<int64_t>(pos), chunk_bytes.size(), sz);
    const auto span = chunk_bytes.subspan(static_cast<size_t>(pos), sz);
    pos += sz;
    return span;
  };

  out.geos = tp::ParseMdlGeo(ReadBlob());
  out.infos = tp::ParseMdlInfo(ReadBlob());
  out.hie_nodes = tp::ParseHie(ReadBlob());
  Require(out.geos.size() == num_objs && out.infos.size() == num_objs && out.hie_nodes.size() == num_objs,
          "ParseAccChunk: chunk counts disagree");
  for (uint32_t i = 0; i < num_objs; ++i) {
    Require(out.geos[i].NodeIndex() == i && out.infos[i].words[1] == i && out.infos[i].palette.empty() &&
                out.hie_nodes[i].id == static_cast<int64_t>(i) && out.hie_nodes[i].parent == -1 &&
                out.hie_nodes[i].children.empty(),
            "ParseAccChunk: inconsistent object/info/Hie node mapping");
  }

  auto ReadResVec = [&](uint32_t count, const tp::Fourcc& fourcc, std::vector<tp::Res>& dst) {
    dst.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
      const auto s = ReadBlob();
      dst.push_back(tp::Res{fourcc, tp::Bytes(s.begin(), s.end())});
    }
  };
  ReadResVec(num_tex, tp::MakeFourcc("TX2D"), out.textures);
  ReadResVec(num_vb, tp::MakeFourcc("VBUF"), out.vbufs);
  ReadResVec(num_ib, tp::MakeFourcc("IBUF"), out.ibufs);

  be::ResolveOffset(static_cast<int64_t>(pos), chunk_bytes.size(), tex_data_size);
  out.tex_data.assign(chunk_bytes.begin() + static_cast<std::ptrdiff_t>(pos),
                      chunk_bytes.begin() + static_cast<std::ptrdiff_t>(pos + tex_data_size));
  pos += tex_data_size;

  be::ResolveOffset(static_cast<int64_t>(pos), chunk_bytes.size(), geo_data_size);
  out.geo_data.assign(chunk_bytes.begin() + static_cast<std::ptrdiff_t>(pos),
                      chunk_bytes.begin() + static_cast<std::ptrdiff_t>(pos + geo_data_size));
  pos += geo_data_size;

  Require(pos == chunk_bytes.size(), "ParseAccChunk: unexpected trailing bytes");

  for (const tp::Res& tx : out.textures) {
    const auto fc = tp::TexFc(tx.blob);
    const auto [b, m] = tp::TexAddrs(tx.blob);
    Require((b & 0xFFFu) == 0u && b < out.tex_data.size(), "ParseAccChunk: TX2D base out of range");
    Require(m == 0u || m < out.tex_data.size(), "ParseAccChunk: TX2D mip out of range");
    (void)fc;
  }
  for (const tp::Res& vb : out.vbufs) {
    const auto [off, sz] = tp::BufSpan(vb.blob);
    Require(uint64_t(off) + sz <= out.geo_data.size(), "ParseAccChunk: VBUF span out of range");
  }
  for (const tp::Res& ib : out.ibufs) {
    const auto [off, sz] = tp::BufSpan(ib.blob);
    Require(uint64_t(off) + sz <= out.geo_data.size(), "ParseAccChunk: IBUF span out of range");
  }

  return out;
}

}  // namespace doa4::acc
