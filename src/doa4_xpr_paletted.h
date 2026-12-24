// Paletted (k_8) XPR2 images as the game's sprite files hold them: find a texture, read it with its palette, pick the
// nearest palette entry for a colour and write an index back (tiled). Shared by the art of MODE SELECT
// (doa4_mode_select.cpp) and of OPTIONS' PC SETTINGS row (doa4_pc_settings.cpp). Header only, pure C++.

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace doa4::xpr {


inline uint32_t Be32(const std::vector<uint8_t>& b, size_t at) {
  return uint32_t(b[at]) << 24 | uint32_t(b[at + 1]) << 16 | uint32_t(b[at + 2]) << 8 | b[at + 3];
}

// Xenos 2D tiling (as title_word::TiledOffset). log_bpp: 0 for k_8 texels, 2 for 8888 palette entries.
inline uint32_t Tiled(uint32_t x, uint32_t y, uint32_t width, uint32_t log_bpp) {
  const uint32_t aligned = (width + 31) & ~31u;
  const uint32_t macro = ((x >> 5) + (y >> 5) * (aligned >> 5)) << (log_bpp + 7);
  const uint32_t micro = ((x & 7) + ((y & 6) << 2)) << log_bpp;
  const uint32_t offset = macro + ((micro & ~15u) << 1) + (micro & 15) + ((y & 8) << (3 + log_bpp)) + ((y & 1) << 4);
  const uint32_t element = (((offset & ~511u) << 3) + ((offset & 448) << 2) + (offset & 63) + ((y & 16) << 7) +
                            (((((y & 8) >> 2) + (x >> 3)) & 3) << 6)) >>
                           log_bpp;
  return element << log_bpp;
}

inline constexpr uint32_t kFormatK8 = 2, kFormat8888 = 6;

// The file offset of the index-th TX2D's texels, checked to be the format and size measured.
// swap: the fetch constant's endian field (0 for the k_8 images, 2 = 8-in-32 for their palettes, whose bytes then read
// A R G B in the file as the title word's do).
inline std::optional<size_t> FindTexture(const std::vector<uint8_t>& b, uint32_t index, uint32_t format, uint32_t swap,
                                  uint32_t width, uint32_t height, std::string* why) {
  if (b.size() < 16 || std::memcmp(b.data(), "XPR2", 4) != 0) {
    *why = "not an XPR2 file";
    return std::nullopt;
  }
  const uint64_t header = Be32(b, 4), data = Be32(b, 8), count = Be32(b, 12), header_end = 12 + header;
  if (header_end + data != b.size()) {
    *why = "its header and data sizes do not add up to the file's size";
    return std::nullopt;
  }
  const uint32_t log_bpp = format == kFormat8888 ? 2 : 0;
  uint32_t seen = 0;
  for (uint64_t i = 0; i < count && 16 + 16 * i + 16 <= header_end; ++i) {
    const size_t entry = size_t(16 + 16 * i);
    if (std::memcmp(b.data() + entry, "TX2D", 4) != 0) continue;
    if (seen++ != index) continue;
    const uint64_t at = 12 + uint64_t(Be32(b, entry + 4)), size = Be32(b, entry + 8);
    const std::string name = "texture " + std::to_string(index);
    if (size < 24 || at + size > header_end) {
      *why = name + "'s descriptor runs past the header";
      return std::nullopt;
    }
    uint32_t fc[6];
    for (int w = 0; w < 6; ++w) fc[w] = Be32(b, size_t(at + size - 24 + 4 * w));
    const uint32_t tex_w = (fc[2] & 0x1FFF) + 1, tex_h = ((fc[2] >> 13) & 0x1FFF) + 1;
    if ((fc[1] & 0x3F) != format) {
      *why = name + " is format " + std::to_string(fc[1] & 0x3F) + ", not " + std::to_string(format);
    } else if (((fc[1] >> 6) & 3) != swap) {
      *why = name + " has byte swap " + std::to_string((fc[1] >> 6) & 3) + ", not " + std::to_string(swap);
    } else if (tex_w != width || tex_h != height) {
      *why = name + " is " + std::to_string(tex_w) + "x" + std::to_string(tex_h) + ", not " + std::to_string(width) +
             "x" + std::to_string(height);
    } else if ((fc[0] >> 31) == 0) {
      *why = name + " is not tiled";
    } else if ((fc[5] & 0xFFFFF000u) != 0) {
      *why = name + " has mip levels stored";
    } else {
      uint64_t extent = 0;
      for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) extent = std::max<uint64_t>(extent, Tiled(x, y, width, log_bpp));
      }
      extent += uint64_t(1) << log_bpp;
      if (uint64_t(fc[1] & 0xFFFFF000u) + extent > data) {
        *why = name + "'s texels run past the data section";
      } else {
        return size_t(header_end + (fc[1] & 0xFFFFF000u));
      }
    }
    return std::nullopt;
  }
  *why = "it has no texture " + std::to_string(index);
  return std::nullopt;
}

struct Rgba {
  uint8_t r = 0, g = 0, b = 0, a = 0;
};

// A k_8 image with its palette, read from a file (linear indices, row by row).
struct Paletted {
  uint32_t width = 0, height = 0;
  size_t texels = 0;  // file offset (tiled)
  std::vector<uint8_t> index;
  std::array<Rgba, 256> palette{};
};

inline std::optional<Paletted> ReadPaletted(const std::vector<uint8_t>& b, uint32_t image_texture, uint32_t width,
                                     uint32_t height, std::string* why) {
  const std::optional<size_t> texels = FindTexture(b, image_texture, kFormatK8, 0, width, height, why);
  if (!texels) return std::nullopt;
  const std::optional<size_t> pal = FindTexture(b, image_texture + 1, kFormat8888, 2, 256, 1, why);
  if (!pal) return std::nullopt;
  Paletted p;
  p.width = width;
  p.height = height;
  p.texels = *texels;
  p.index.resize(size_t(width) * height);
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) p.index[size_t(y) * width + x] = b[*texels + Tiled(x, y, width, 0)];
  }
  for (uint32_t i = 0; i < 256; ++i) {
    const size_t at = *pal + Tiled(i, 0, 256, 2);
    p.palette[i] = Rgba{b[at + 1], b[at + 2], b[at + 3], b[at]};  // ARGB in the file
  }
  return p;
}

inline bool Clear(const Paletted& p, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h) {
  for (uint32_t y = y0; y < y0 + h; ++y) {
    for (uint32_t x = x0; x < x0 + w; ++x) {
      if (p.palette[p.index[size_t(y) * p.width + x]].a != 0) return false;
    }
  }
  return true;
}

// The nearest palette entry to a premultiplied colour (r, g, b already times a / 255), alpha weighted like a channel.
class Nearest {
 public:
  explicit Nearest(const std::array<Rgba, 256>& palette) : palette_(palette) {
    for (uint32_t i = 0; i < 256 && clear_ < 0; ++i) {
      if (palette[i].a == 0) clear_ = int(i);
    }
  }
  int clear() const { return clear_; }
  uint8_t Pick(int r, int g, int b, int a) {
    if (a == 0) return uint8_t(clear_);
    const uint32_t key = uint32_t(r) << 24 | uint32_t(g) << 16 | uint32_t(b) << 8 | uint32_t(a);
    auto it = cache_.find(key);
    if (it != cache_.end()) return it->second;
    int64_t best = std::numeric_limits<int64_t>::max();
    uint8_t pick = uint8_t(clear_);
    for (uint32_t k = 0; k < 256; ++k) {
      const Rgba& q = palette_[k];
      if (q.a == 0) continue;
      const int qr = q.r * q.a / 255, qg = q.g * q.a / 255, qb = q.b * q.a / 255;
      const int64_t dr = r - qr, dg = g - qg, db = b - qb, da = a - q.a;
      const int64_t score = dr * dr + dg * dg + db * db + 2 * da * da;
      if (score < best) {
        best = score;
        pick = uint8_t(k);
      }
    }
    cache_.emplace(key, pick);
    return pick;
  }

 private:
  const std::array<Rgba, 256>& palette_;
  int clear_ = -1;
  std::map<uint32_t, uint8_t> cache_;
};

inline void WriteIndex(std::vector<uint8_t>* xpr, const Paletted& p, uint32_t x, uint32_t y, uint8_t v) {
  (*xpr)[p.texels + Tiled(x, y, p.width, 0)] = v;
}

}  // namespace doa4::xpr
