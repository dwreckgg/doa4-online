// Button prompts: see doa4_button_prompts.h.

#include "doa4_button_prompts.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <iterator>
#include <map>
#include <optional>
#include <tuple>
#include <utility>

namespace doa4::prompts {

namespace {

// ---- the XPR2 file: textures by index (the same reading as doa4_title_word.cpp) ----

uint32_t Be32(const std::vector<uint8_t>& b, size_t at) {
  return uint32_t(b[at]) << 24 | uint32_t(b[at + 1]) << 16 | uint32_t(b[at + 2]) << 8 | b[at + 3];
}

// Xenos 2D tiling (the XDK's XGAddress2DTiledOffset), as doa4_title_word.cpp has it. log_bpp: 0 for k_8, 2 for 8888.
uint32_t TiledOffset(uint32_t x, uint32_t y, uint32_t width, uint32_t log_bpp) {
  const uint32_t aligned = (width + 31) & ~31u;
  const uint32_t macro = ((x >> 5) + (y >> 5) * (aligned >> 5)) << (log_bpp + 7);
  const uint32_t micro = ((x & 7) + ((y & 6) << 2)) << log_bpp;
  const uint32_t offset = macro + ((micro & ~15u) << 1) + (micro & 15) + ((y & 8) << (3 + log_bpp)) + ((y & 1) << 4);
  const uint32_t element = (((offset & ~511u) << 3) + ((offset & 448) << 2) + (offset & 63) + ((y & 16) << 7) +
                            (((((y & 8) >> 2) + (x >> 3)) & 3) << 6)) >>
                           log_bpp;
  return element << log_bpp;
}

constexpr uint32_t kFormat8 = 2, kFormat8888 = 6;

struct Texture {
  size_t texels = 0;  // file offset of texel (0,0)'s tile
  uint32_t width = 0, height = 0, log_bpp = 0;
};

// The index-th TX2D (palettes count), checked to be the format and size measured: tiled, no stored mips, inside the file.
std::optional<Texture> FindTexture(const std::vector<uint8_t>& b, uint32_t index, uint32_t format, uint32_t swap,
                                   uint32_t width, uint32_t height, std::string* why) {
  const uint32_t log_bpp = format == kFormat8 ? 0 : 2;
  const uint64_t header = Be32(b, 4), data = Be32(b, 8), count = Be32(b, 12), header_end = 12 + header;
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
        for (uint32_t x = 0; x < width; ++x) extent = std::max<uint64_t>(extent, TiledOffset(x, y, width, log_bpp));
      }
      extent += uint64_t(1) << log_bpp;
      if (uint64_t(fc[1] & 0xFFFFF000u) + extent > data) {
        *why = name + "'s texels run past the data section";
      } else {
        return Texture{size_t(header_end + (fc[1] & 0xFFFFF000u)), width, height, log_bpp};
      }
    }
    return std::nullopt;
  }
  *why = "it has no texture " + std::to_string(index);
  return std::nullopt;
}

std::string CheckXpr(const std::vector<uint8_t>& b) {
  if (b.size() < 16 || std::memcmp(b.data(), "XPR2", 4) != 0) return "not an XPR2 file";
  if (12 + uint64_t(Be32(b, 4)) + Be32(b, 8) != b.size()) return "its header and data sizes do not add up to the file's size";
  return {};
}

// ---- pictures ----

struct Rgba {
  uint8_t r = 0, g = 0, b = 0, a = 0;
  bool operator==(const Rgba&) const = default;
};

// A picture being drawn: straight (not premultiplied) alpha, 0..1.
struct Px {
  float r = 0, g = 0, b = 0, a = 0;
};
struct Canvas {
  int w = 0, h = 0;
  std::vector<Px> p;
  Px& at(int x, int y) { return p[size_t(y) * w + x]; }
  const Px& at(int x, int y) const { return p[size_t(y) * w + x]; }
};

Px ToPx(const Rgba& c) { return Px{c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f}; }
uint8_t ToByte(float v) { return uint8_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); }
Rgba ToRgba(const Px& c) { return Rgba{ToByte(c.r), ToByte(c.g), ToByte(c.b), ToByte(c.a)}; }

// `src` with opacity `cover` over `dst`.
void Over(Px* dst, const Px& src, float cover) {
  const float sa = src.a * cover;
  if (sa <= 0) return;
  const float out = sa + dst->a * (1 - sa);
  const auto mix = [&](float s, float d) { return (s * sa + d * dst->a * (1 - sa)) / out; };
  *dst = Px{mix(src.r, dst->r), mix(src.g, dst->g), mix(src.b, dst->b), out};
}

std::vector<Rgba> ReadArgb(const std::vector<uint8_t>& b, const Texture& t) {
  std::vector<Rgba> out(size_t(t.width) * t.height);
  for (uint32_t y = 0; y < t.height; ++y) {
    for (uint32_t x = 0; x < t.width; ++x) {
      const size_t at = t.texels + TiledOffset(x, y, t.width, 2);
      out[size_t(y) * t.width + x] = Rgba{b[at + 1], b[at + 2], b[at + 3], b[at]};  // ARGB in the file
    }
  }
  return out;
}

void WriteArgb(std::vector<uint8_t>* b, const Texture& t, const std::vector<Rgba>& px) {
  for (uint32_t y = 0; y < t.height; ++y) {
    for (uint32_t x = 0; x < t.width; ++x) {
      const size_t at = t.texels + TiledOffset(x, y, t.width, 2);
      const Rgba& c = px[size_t(y) * t.width + x];
      (*b)[at] = c.a;
      (*b)[at + 1] = c.r;
      (*b)[at + 2] = c.g;
      (*b)[at + 3] = c.b;
    }
  }
}

using Palette = std::array<Rgba, 256>;

struct Indexed {
  Texture tex, pal;
  std::vector<uint8_t> index;  // row by row
  Palette palette;
};

std::optional<Indexed> ReadIndexed(const std::vector<uint8_t>& b, uint32_t texture, uint32_t width, uint32_t height,
                                   std::string* why) {
  const auto tex = FindTexture(b, texture, kFormat8, 0, width, height, why);
  if (!tex) return std::nullopt;
  const auto pal = FindTexture(b, texture + 1, kFormat8888, 2, 256, 1, why);
  if (!pal) return std::nullopt;
  Indexed out{*tex, *pal, std::vector<uint8_t>(size_t(width) * height), {}};
  const std::vector<Rgba> entries = ReadArgb(b, *pal);
  std::copy(entries.begin(), entries.end(), out.palette.begin());
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; ++x) out.index[size_t(y) * width + x] = b[tex->texels + TiledOffset(x, y, width, 0)];
  }
  return out;
}

void WriteIndexed(std::vector<uint8_t>* b, const Indexed& img) {
  for (uint32_t y = 0; y < img.tex.height; ++y) {
    for (uint32_t x = 0; x < img.tex.width; ++x) {
      (*b)[img.tex.texels + TiledOffset(x, y, img.tex.width, 0)] = img.index[size_t(y) * img.tex.width + x];
    }
  }
  WriteArgb(b, img.pal, std::vector<Rgba>(img.palette.begin(), img.palette.end()));
}

Canvas Decode(const Indexed& img) {
  Canvas c{int(img.tex.width), int(img.tex.height), std::vector<Px>(img.index.size())};
  for (size_t i = 0; i < img.index.size(); ++i) c.p[i] = ToPx(img.palette[img.index[i]]);
  return c;
}

Canvas FromRgba(const std::vector<Rgba>& px, uint32_t w, uint32_t h) {
  Canvas c{int(w), int(h), std::vector<Px>(px.size())};
  for (size_t i = 0; i < px.size(); ++i) c.p[i] = ToPx(px[i]);
  return c;
}

std::vector<Rgba> ToRgbaAll(const Canvas& c) {
  std::vector<Rgba> out(c.p.size());
  for (size_t i = 0; i < c.p.size(); ++i) out[i] = ToRgba(c.p[i]);
  return out;
}

// ---- colour ----

struct Hsv {
  float h = 0, s = 0, v = 0;  // h in degrees
};
Hsv ToHsv(const Rgba& c) {
  const float r = c.r / 255.0f, g = c.g / 255.0f, b = c.b / 255.0f;
  const float mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
  Hsv o{0, mx > 0 ? d / mx : 0, mx};
  if (d > 0) {
    if (mx == r) o.h = 60 * std::fmod((g - b) / d + 6, 6.0f);
    else if (mx == g) o.h = 60 * ((b - r) / d + 2);
    else o.h = 60 * ((r - g) / d + 4);
  }
  return o;
}
Rgba FromHsv(Hsv c, uint8_t a) {
  const float h = std::fmod(c.h + 360, 360.0f) / 60, f = h - std::floor(h);
  const float p = c.v * (1 - c.s), q = c.v * (1 - c.s * f), t = c.v * (1 - c.s * (1 - f));
  float r, g, b;
  switch (int(h)) {
    case 0: r = c.v, g = t, b = p; break;
    case 1: r = q, g = c.v, b = p; break;
    case 2: r = p, g = c.v, b = t; break;
    case 3: r = p, g = q, b = c.v; break;
    case 4: r = t, g = p, b = c.v; break;
    default: r = c.v, g = p, b = q; break;
  }
  return Rgba{ToByte(r), ToByte(g), ToByte(b), a};
}

// The four Xbox button colours as they appear in the game's art, by hue; -1 for anything else (greys, whites, black).
enum Button { kA = 0, kB = 1, kX = 2, kY = 3 };
int ButtonOfHue(const Rgba& c) {
  const Hsv h = ToHsv(c);
  if (h.s < 0.3f || h.v < 0.12f) return -1;
  if (h.h >= 70 && h.h < 170) return kA;    // green
  if (h.h < 20 || h.h >= 330) return kB;    // red
  if (h.h >= 190 && h.h < 270) return kX;   // blue
  if (h.h >= 35 && h.h < 70) return kY;     // yellow
  return -1;
}

// The colours of the coloured PlayStation icons (cross, circle, square, triangle; the cross recoloured blue by the tool), by the Xbox button in the same
// place: the Command List's dots take them.
constexpr Rgba kPsColour[4] = {{92, 152, 236, 255}, {255, 102, 102, 255}, {255, 105, 248, 255}, {64, 226, 160, 255}};

// A dot's palette entry given the hue of `to`, keeping its own lightness (and at most `to`'s saturation).
Rgba Rehue(const Rgba& c, const Rgba& to) {
  const Hsv from = ToHsv(c), target = ToHsv(to);
  return FromHsv(Hsv{target.h, std::min(from.s, target.s), from.v}, c.a);
}

// ---- the icons (Kenney "Input Prompts", CC0: assets/button_prompts) ----

struct IconData {
  const char* name;
  uint16_t width, height;
  const uint8_t* palette;  // RGBA
  uint16_t colours;
  const uint8_t* runs;     // (length, entry) pairs, row by row
  uint32_t run_bytes;
};
#include "doa4_button_prompt_icons.inc"

// kIconData's order (tools/make_button_prompt_icons.py's ICONS).
enum IconId {
  kPsCross, kPsCircle, kPsSquare, kPsTriangle,
  kPsColourCross, kPsColourCircle, kPsColourSquare, kPsColourTriangle,
  kPsL1, kPsR1, kPsL2, kPsR2,
  kSwitchA, kSwitchB, kSwitchX, kSwitchY, kSwitchL, kSwitchR, kSwitchZl, kSwitchZr,
  kSteamA, kSteamB, kSteamX, kSteamY, kSteamL1, kSteamR1, kSteamL2, kSteamR2,
  kIconCount
};
static_assert(std::size(kIconData) == kIconCount, "the .inc and IconId disagree: run tools/make_button_prompt_icons.py");

struct Icon {
  int w = 0, h = 0;
  std::vector<Rgba> px;
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // the box of the visible pixels (x1, y1 past the end)
};

// An icon unpacked, or why not (a broken .inc fails here, not as stray pixels).
std::optional<Icon> Unpack(IconId id, std::string* why) {
  const IconData& d = kIconData[id];
  Icon icon{d.width, d.height, {}, d.width, d.height, 0, 0};
  icon.px.reserve(size_t(d.width) * d.height);
  for (uint32_t i = 0; i + 1 < d.run_bytes; i += 2) {
    const uint8_t n = d.runs[i], e = d.runs[i + 1];
    if (e >= d.colours || icon.px.size() + n > size_t(d.width) * d.height) break;
    const uint8_t* c = d.palette + 4 * size_t(e);
    icon.px.insert(icon.px.end(), n, Rgba{c[0], c[1], c[2], c[3]});
  }
  if (icon.px.size() != size_t(d.width) * d.height) {
    *why = std::string("the built-in icon ") + d.name + " is damaged";
    return std::nullopt;
  }
  for (int y = 0; y < icon.h; ++y) {
    for (int x = 0; x < icon.w; ++x) {
      if (icon.px[size_t(y) * icon.w + x].a == 0) continue;
      icon.x0 = std::min(icon.x0, x), icon.y0 = std::min(icon.y0, y);
      icon.x1 = std::max(icon.x1, x + 1), icon.y1 = std::max(icon.y1, y + 1);
    }
  }
  if (icon.x1 <= icon.x0) {
    *why = std::string("the built-in icon ") + d.name + " is empty";
    return std::nullopt;
  }
  return icon;
}

// The box (x0, y0, x1, y1; x1, y1 past the end) of the art in a cell: its pixels at least a little opaque. Empty
// (x1 <= x0) when the cell is blank.
std::array<int, 4> ArtBox(const Canvas& c, int cx0, int cy0, int w, int h) {
  std::array<int, 4> box{cx0 + w, cy0 + h, cx0, cy0};
  for (int y = cy0; y < cy0 + h; ++y) {
    for (int x = cx0; x < cx0 + w; ++x) {
      if (c.at(x, y).a < 0.1f) continue;
      box[0] = std::min(box[0], x), box[1] = std::min(box[1], y);
      box[2] = std::max(box[2], x + 1), box[3] = std::max(box[3], y + 1);
    }
  }
  return box;
}

void ClearBox(Canvas* c, int x0, int y0, int w, int h) {
  for (int y = y0; y < y0 + h; ++y) {
    for (int x = x0; x < x0 + w; ++x) c->at(x, y) = Px{};
  }
}

// The icon's visible part scaled (keeping its shape) to fit the box `fit` and centred in it, over the canvas, clipped to
// `clip`. Each canvas pixel takes the area-weighted average (premultiplied) of the icon pixels under it.
void Place(Canvas* c, const Icon& icon, const std::array<float, 4>& fit, const std::array<int, 4>& clip) {
  const float bw = float(icon.x1 - icon.x0), bh = float(icon.y1 - icon.y0);
  const float scale = std::min((fit[2] - fit[0]) / bw, (fit[3] - fit[1]) / bh);
  const float tw = bw * scale, th = bh * scale;
  const float tx = (fit[0] + fit[2] - tw) / 2, ty = (fit[1] + fit[3] - th) / 2;
  const int ix0 = std::max(clip[0], int(std::floor(tx))), iy0 = std::max(clip[1], int(std::floor(ty)));
  const int ix1 = std::min(clip[2], int(std::ceil(tx + tw))), iy1 = std::min(clip[3], int(std::ceil(ty + th)));
  for (int y = iy0; y < iy1; ++y) {
    // This pixel's footprint in icon pixels.
    const float v0 = std::max(0.0f, (y - ty) / scale), v1 = std::min(bh, (y + 1 - ty) / scale);
    for (int x = ix0; x < ix1; ++x) {
      const float u0 = std::max(0.0f, (x - tx) / scale), u1 = std::min(bw, (x + 1 - tx) / scale);
      if (u1 <= u0 || v1 <= v0) continue;
      float r = 0, g = 0, b = 0, a = 0;
      for (int sy = int(v0); sy < int(std::ceil(v1)); ++sy) {
        const float wy = std::min(v1, float(sy + 1)) - std::max(v0, float(sy));
        for (int sx = int(u0); sx < int(std::ceil(u1)); ++sx) {
          const float wx = std::min(u1, float(sx + 1)) - std::max(u0, float(sx));
          const Px s = ToPx(icon.px[size_t(icon.y0 + sy) * icon.w + icon.x0 + sx]);
          const float k = wx * wy * s.a;
          r += s.r * k, g += s.g * k, b += s.b * k, a += k;
        }
      }
      const float area = 1.0f / scale / scale;  // a whole pixel's footprint; the icon's edge pixels cover less
      const float cover = std::min(1.0f, a / area);
      if (cover <= 0) continue;
      Over(&c->at(x, y), Px{r / a, g / a, b / a, 1}, cover);
    }
  }
}

// The icon of the Xbox button `button` (A, B, X, Y) in `style`: PlayStation by place (A cross, B circle, X square,
// Y triangle), Switch by place too (A's place has the Switch B, and so on); Steam's letters are the Xbox ones.
IconId ButtonIcon(Style style, int button) {
  if (style == Style::kSteam) return IconId(kSteamA + button);
  if (style == Style::kSwitch) {
    constexpr IconId kSwitch[4] = {kSwitchB, kSwitchA, kSwitchY, kSwitchX};
    return kSwitch[button];
  }
  return IconId((style == Style::kPlayStation ? kPsColourCross : kPsCross) + button);
}

// The icon of a shoulder plate (0 LB, 1 RB, 2 LT, 3 RT) in `style`.
IconId PlateIcon(Style style, int plate) {
  constexpr IconId kPs[4] = {kPsL1, kPsR1, kPsL2, kPsR2};
  constexpr IconId kSwitch[4] = {kSwitchL, kSwitchR, kSwitchZl, kSwitchZr};
  constexpr IconId kSteam[4] = {kSteamL1, kSteamR1, kSteamL2, kSteamR2};
  if (style == Style::kSteam) return kSteam[plate];
  return style == Style::kSwitch ? kSwitch[plate] : kPs[plate];
}

// The cell (x0, y0, w, h) of `c` made `icon`: the game's picture there is measured (its box), cleared, and the icon is
// fitted into that box, so the new button sits where and as large as the old one.
std::string Replace(Canvas* c, int x0, int y0, int w, int h, IconId id, std::string_view what) {
  const std::array<int, 4> box = ArtBox(*c, x0, y0, w, h);
  if (box[2] - box[0] < 8 || box[3] - box[1] < 8) return std::string(what) + " is not where it was measured";
  std::string why;
  const std::optional<Icon> icon = Unpack(id, &why);
  if (!icon) return why;
  ClearBox(c, x0, y0, w, h);
  Place(c, *icon, {float(box[0]), float(box[1]), float(box[2]), float(box[3])}, {x0, y0, x0 + w, y0 + h});
  return {};
}

constexpr const char* kButtonName[4] = {"the A ball", "the B ball", "the X ball", "the Y ball"};
constexpr const char* kPlateName[4] = {"the LB plate", "the RB plate", "the LT plate", "the RT plate"};

// ---- back to 256 colours ----

using Key = std::tuple<uint8_t, uint8_t, uint8_t, uint8_t>;
int64_t ColourDistance(const Rgba& p, const Rgba& q) {
  const int64_t dr = int(p.r) - q.r, dg = int(p.g) - q.g, db = int(p.b) - q.b, da = int(p.a) - q.a;
  return (dr * dr + dg * dg + db * db) * (int64_t(std::max(p.a, q.a)) + 1) + da * da * 512;
}

// Median cut of weighted colours into at most `boxes_wanted` averages.
std::vector<Rgba> MedianCut(const std::map<Key, uint64_t>& colours, size_t boxes_wanted) {
  struct Entry {
    std::array<int, 4> c;
    uint64_t n;
  };
  std::vector<std::vector<Entry>> boxes(1);
  for (const auto& [k, n] : colours) boxes[0].push_back(Entry{{std::get<0>(k), std::get<1>(k), std::get<2>(k), std::get<3>(k)}, n});
  if (boxes[0].empty() || boxes_wanted == 0) return {};
  const auto widest = [](const std::vector<Entry>& box, int* channel) {
    int best = -1;
    for (int ch = 0; ch < 4; ++ch) {
      int lo = 255, hi = 0;
      for (const Entry& e : box) lo = std::min(lo, e.c[ch]), hi = std::max(hi, e.c[ch]);
      if (hi - lo > best) best = hi - lo, *channel = ch;
    }
    return best;
  };
  while (boxes.size() < boxes_wanted) {
    size_t pick = boxes.size();
    uint64_t pick_score = 0;
    for (size_t i = 0; i < boxes.size(); ++i) {
      if (boxes[i].size() < 2) continue;
      int channel;
      const uint64_t range = uint64_t(widest(boxes[i], &channel));
      uint64_t pixels = 0;
      for (const Entry& e : boxes[i]) pixels += e.n;
      if (range * range * pixels > pick_score) pick_score = range * range * pixels, pick = i;
    }
    if (pick == boxes.size()) break;
    int channel = 0;
    widest(boxes[pick], &channel);
    std::stable_sort(boxes[pick].begin(), boxes[pick].end(),
                     [channel](const Entry& a, const Entry& b) { return a.c[channel] < b.c[channel]; });
    uint64_t total = 0, run = 0;
    for (const Entry& e : boxes[pick]) total += e.n;
    size_t cut = 1;
    for (size_t i = 0; i + 1 < boxes[pick].size(); ++i) {
      run += boxes[pick][i].n;
      cut = i + 1;
      if (run * 2 >= total) break;
    }
    std::vector<Entry> tail(boxes[pick].begin() + long(cut), boxes[pick].end());
    boxes[pick].resize(cut);
    boxes.push_back(std::move(tail));
  }
  std::vector<Rgba> out;
  for (const auto& box : boxes) {
    uint64_t n = 0, sum[4] = {};
    for (const Entry& e : box) {
      n += e.n;
      for (int ch = 0; ch < 4; ++ch) sum[ch] += uint64_t(e.c[ch]) * e.n;
    }
    out.push_back(Rgba{uint8_t((sum[0] + n / 2) / n), uint8_t((sum[1] + n / 2) / n), uint8_t((sum[2] + n / 2) / n),
                       uint8_t((sum[3] + n / 2) / n)});
  }
  return out;
}

// `img` made to show `want` (one colour a texel): texels whose colour did not change keep theirs, through the palette
// entries they use; when the palette has no room for the new colours, the closest pairs of those entries are merged
// first (by how much the merge moves their texels), up to 64 entries. The new colours are median-cut into the free
// entries and every changed texel takes the nearest entry.
void Requantize(Indexed* img, const std::vector<Rgba>& want) {
  std::array<uint64_t, 256> count{};
  std::map<Key, uint64_t> fresh;
  std::vector<bool> changed(want.size());
  for (size_t i = 0; i < want.size(); ++i) {
    changed[i] = !(want[i] == img->palette[img->index[i]]);
    if (changed[i]) ++fresh[Key{want[i].r, want[i].g, want[i].b, want[i].a}];
    else ++count[img->index[i]];
  }
  if (fresh.empty()) return;
  const size_t room = std::min<size_t>(64, fresh.size());
  std::array<int, 256> to{};
  for (int i = 0; i < 256; ++i) to[i] = i;
  std::vector<int> used;
  for (int i = 0; i < 256; ++i) {
    if (count[i]) used.push_back(i);
  }
  while (used.size() + room > 256) {
    size_t bi = 0, bj = 1;
    double best = 1e300;
    for (size_t i = 0; i < used.size(); ++i) {
      for (size_t j = i + 1; j < used.size(); ++j) {
        const double ni = double(count[used[i]]), nj = double(count[used[j]]);
        const double cost = double(ColourDistance(img->palette[used[i]], img->palette[used[j]])) * ni * nj / (ni + nj);
        if (cost < best) best = cost, bi = i, bj = j;
      }
    }
    const int keep = used[bi], gone = used[bj];
    const uint64_t nk = count[keep], ng = count[gone], n = nk + ng;
    const Rgba a = img->palette[keep], b = img->palette[gone];
    const auto avg = [&](uint8_t x, uint8_t y) { return uint8_t((uint64_t(x) * nk + uint64_t(y) * ng + n / 2) / n); };
    img->palette[keep] = Rgba{avg(a.r, b.r), avg(a.g, b.g), avg(a.b, b.b), avg(a.a, b.a)};
    count[keep] = n;
    count[gone] = 0;
    for (int& t : to) {
      if (t == gone) t = keep;
    }
    used.erase(used.begin() + long(bj));
  }
  std::vector<int> free_entries;
  for (int i = 0; i < 256; ++i) {
    if (!count[i]) free_entries.push_back(i);
  }
  const std::vector<Rgba> added = MedianCut(fresh, std::min(room, free_entries.size()));
  for (size_t k = 0; k < added.size(); ++k) img->palette[free_entries[k]] = added[k];
  std::vector<int> choices = used;
  for (size_t k = 0; k < added.size(); ++k) choices.push_back(free_entries[k]);
  std::map<Key, uint8_t> nearest;
  for (size_t i = 0; i < want.size(); ++i) {
    if (!changed[i]) {
      img->index[i] = uint8_t(to[img->index[i]]);
      continue;
    }
    const Key key{want[i].r, want[i].g, want[i].b, want[i].a};
    auto it = nearest.find(key);
    if (it == nearest.end()) {
      int64_t best = INT64_MAX;
      int pick = choices.front();
      for (const int k : choices) {
        const int64_t d = ColourDistance(want[i], img->palette[k]);
        if (d < best) best = d, pick = k;
      }
      it = nearest.emplace(key, uint8_t(pick)).first;
    }
    img->index[i] = it->second;
  }
}

// ---- the Command List's letters ----

constexpr int kCellW = 42, kCellH = 34;
// The cells of A, B, X and Y in textures 6, 8 and 10 (column, row).
constexpr int kLetterCell[4][2] = {{0, 0}, {1, 0}, {2, 0}, {1, 1}};

void ClearCell(Canvas* c, int col, int row) { ClearBox(c, col * kCellW, row * kCellH, kCellW, kCellH); }

// An overlay as the original of another overlay; keeps it alive (as doa4_suits_labels.cpp has it).
class OverlayAsSource final : public afs::Source {
 public:
  explicit OverlayAsSource(std::shared_ptr<const afs::Overlay> overlay) : overlay_(std::move(overlay)) {}
  uint64_t size() const override { return overlay_->size(); }
  bool Read(uint64_t offset, void* dst, size_t n) const override { return overlay_->Read(offset, dst, n); }

 private:
  std::shared_ptr<const afs::Overlay> overlay_;
};

std::atomic<uint8_t> g_running{uint8_t(Style::kXbox)};

}  // namespace

Style FromSetting(std::string_view value) {
  for (const Choice& c : kChoices) {
    if (value == c.value) return c.style;
  }
  return Style::kXbox;
}

const Choice& ChoiceOf(Style style) {
  for (const Choice& c : kChoices) {
    if (c.style == style) return c;
  }
  return kChoices[0];
}

std::string RestyleBase(std::vector<uint8_t>* xpr, Style style) {
  if (style == Style::kXbox) return {};
  if (std::string why = CheckXpr(*xpr); !why.empty()) return why;
  std::vector<uint8_t> b = *xpr;
  std::string why;
  const auto balls = FindTexture(b, 12, kFormat8888, 2, 256, 64, &why);
  if (!balls) return why;
  const auto plates = FindTexture(b, 13, kFormat8888, 2, 256, 128, &why);
  if (!plates) return why;

  Canvas c = FromRgba(ReadArgb(b, *balls), 256, 64);
  for (int button = 0; button < 4; ++button) {
    if (std::string w = Replace(&c, 46 * button, 0, 46, 46, ButtonIcon(style, button), kButtonName[button]);
        !w.empty()) {
      return "image 12: " + w;
    }
  }
  WriteArgb(&b, *balls, ToRgbaAll(c));

  Canvas p = FromRgba(ReadArgb(b, *plates), 256, 128);
  constexpr int kPlate[4][2] = {{0, 0}, {80, 0}, {160, 0}, {0, 51}};  // LB, RB, LT, RT
  for (int plate = 0; plate < 4; ++plate) {
    if (std::string w = Replace(&p, kPlate[plate][0], kPlate[plate][1], 80, 51, PlateIcon(style, plate),
                                kPlateName[plate]);
        !w.empty()) {
      return "image 13: " + w;
    }
  }
  WriteArgb(&b, *plates, ToRgbaAll(p));
  *xpr = std::move(b);
  return {};
}

std::string RestyleCmdlst(std::vector<uint8_t>* xpr, Style style) {
  if (style == Style::kXbox) return {};
  if (std::string why = CheckXpr(*xpr); !why.empty()) return why;
  std::vector<uint8_t> b = *xpr;
  std::string why;

  // Texture 4: the balls and the plates become the icons.
  auto art = ReadIndexed(b, 4, 128, 128, &why);
  if (!art) return why;
  {
    Canvas c = Decode(*art);
    constexpr int kBall[4][2] = {{0, 0}, {42, 0}, {84, 0}, {0, 34}};     // A, B, X, Y
    constexpr int kPlate[4][2] = {{84, 34}, {42, 34}, {42, 68}, {0, 68}};  // LB, RB, LT, RT
    for (int k = 0; k < 4; ++k) {
      if (std::string w = Replace(&c, kBall[k][0], kBall[k][1], kCellW, kCellH, ButtonIcon(style, k), kButtonName[k]);
          !w.empty()) {
        return "texture 4: " + w;
      }
      if (std::string w = Replace(&c, kPlate[k][0], kPlate[k][1], kCellW, kCellH, PlateIcon(style, k), kPlateName[k]);
          !w.empty()) {
        return "texture 4: " + w;
      }
    }
    Requantize(&*art, ToRgbaAll(c));
  }

  // Textures 6, 8 and 10: the letters the game draws over the balls go (the icons carry their own symbols); the
  // chevrons of 8 and 10 stay, taken from texture 10's bare chevron cells.
  std::optional<Indexed> letters[3];
  for (int k = 0; k < 3; ++k) {
    letters[k] = ReadIndexed(b, 6 + 2 * uint32_t(k), 128, 128, &why);
    if (!letters[k]) return why;
  }
  const Canvas chevrons = Decode(*letters[2]);  // one chevron at (42,68), two at (84,68)
  for (int k = 0; k < 3; ++k) {
    Canvas c = Decode(*letters[k]);
    for (int button = 0; button < 4; ++button) {
      const int col = kLetterCell[button][0], row = kLetterCell[button][1];
      if (ArtBox(c, col * kCellW, row * kCellH, kCellW, kCellH)[2] <= col * kCellW) {
        return "texture " + std::to_string(6 + 2 * k) + " has no letter where " + kButtonName[button] + "'s was measured";
      }
      ClearCell(&c, col, row);
      if (k == 0) continue;
      const int from_x = k * kCellW, from_y = 2 * kCellH;
      for (int y = 0; y < kCellH; ++y) {
        for (int x = 0; x < kCellW; ++x) {
          c.at(col * kCellW + x, row * kCellH + y) = chevrons.at(from_x + x, from_y + y);
        }
      }
    }
    Requantize(&*letters[k], ToRgbaAll(c));
  }

  // Textures 24 and 26: the dots, recoloured (palette only).
  std::optional<Indexed> dots[2];
  for (int k = 0; k < 2; ++k) {
    dots[k] = ReadIndexed(b, 24 + 2 * uint32_t(k), 64, 64, &why);
    if (!dots[k]) return why;
    for (Rgba& e : dots[k]->palette) {
      const int button = ButtonOfHue(e);
      if (button < 0) continue;
      // DualSense, Switch and Steam: white like their buttons (each dot's own lightness, no colour).
      e = Rehue(e, style == Style::kPlayStation ? kPsColour[button] : Rgba{255, 255, 255, 255});
    }
  }

  WriteIndexed(&b, *art);
  for (const auto& img : letters) WriteIndexed(&b, *img);
  for (const auto& img : dots) WriteIndexed(&b, *img);
  *xpr = std::move(b);
  return {};
}

std::shared_ptr<const afs::Overlay> BuildOverlayFrom(std::shared_ptr<const afs::Source> spr, Style style,
                                                     std::vector<std::string>* notes, std::string* error) {
  error->clear();  // the header's contract: empty unless the archive itself fails
  if (style == Style::kXbox) return nullptr;
  if (!spr) {
    *error = std::string("cannot open ") + kSprArchive + " in the game folder";
    return nullptr;
  }
  std::string why;
  const std::optional<afs::Toc> toc = afs::ReadToc(*spr, &why);
  if (!toc) {
    *error = std::string(kSprArchive) + ": " + why;
    return nullptr;
  }
  if (toc->count <= kSprCmdlst) {
    *error = std::string(kSprArchive) + " has only " + std::to_string(toc->count) + " entries";
    return nullptr;
  }
  std::vector<afs::Replacement> replacements;
  for (const uint32_t entry : {kSprBase, kSprCmdlst}) {
    const std::string name = std::string(kSprArchive) + " entry " + std::to_string(entry) +
                             (entry == kSprBase ? " (spBase.xpr)" : " (spCmdlst.xpr)");
    std::vector<uint8_t> bytes(toc->sizes[entry]);
    if (!spr->Read(toc->offsets[entry], bytes.data(), bytes.size())) {
      notes->push_back(name + ": cannot be read");
      continue;
    }
    why = entry == kSprBase ? RestyleBase(&bytes, style) : RestyleCmdlst(&bytes, style);
    if (!why.empty()) {
      notes->push_back(name + ": " + why + "; the game's own buttons there");
      continue;
    }
    replacements.push_back(afs::Replacement{entry, std::make_shared<afs::MemorySource>(std::move(bytes))});
  }
  if (replacements.empty()) return nullptr;
  return afs::Overlay::Build(std::move(spr), std::move(replacements), error);
}

std::shared_ptr<const afs::Overlay> BuildOverlay(const std::filesystem::path& game_root,
                                                 std::shared_ptr<const afs::Overlay> over, Style style,
                                                 std::vector<std::string>* notes, std::string* error) {
  error->clear();
  if (style == Style::kXbox) return nullptr;
  std::shared_ptr<const afs::Source> spr;
  if (over) {
    spr = std::make_shared<OverlayAsSource>(std::move(over));
  } else {
    spr = afs::FileSource::Open(game_root / kSprArchive);
  }
  return BuildOverlayFrom(std::move(spr), style, notes, error);
}

std::vector<uint8_t> DrawIconInCell(std::string_view icon, const std::vector<uint8_t>& cell_rgba, int w, int h) {
  if (w <= 0 || h <= 0 || cell_rgba.size() != size_t(w) * size_t(h) * 4) return {};
  int id = 0;
  while (id < kIconCount && icon != kIconData[id].name) ++id;
  if (id == kIconCount) return {};
  std::vector<Rgba> px(size_t(w) * size_t(h));
  for (size_t i = 0; i < px.size(); ++i) {
    px[i] = Rgba{cell_rgba[4 * i], cell_rgba[4 * i + 1], cell_rgba[4 * i + 2], cell_rgba[4 * i + 3]};
  }
  Canvas c = FromRgba(px, uint32_t(w), uint32_t(h));
  if (!Replace(&c, 0, 0, w, h, IconId(id), "the cell").empty()) return {};
  std::vector<uint8_t> out;
  out.reserve(cell_rgba.size());
  for (const Rgba& p : ToRgbaAll(c)) out.insert(out.end(), {p.r, p.g, p.b, p.a});
  return out;
}

void SetRunning(Style style) { g_running.store(uint8_t(style)); }
Style Running() { return Style(g_running.load()); }

}  // namespace doa4::prompts
