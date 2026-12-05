// Host test for src/doa4_button_prompts.cpp. Built and run by run_button_prompts_test.bat. No game art: spBase.xpr and
// spCmdlst.xpr are made here in the game's XPR2 layout (tiled textures, k_8 images with their 256x1 palettes), with plain
// discs, plates, letters, chevrons and dots where the real files have them. The icons are the repository's own (Kenney,
// CC0, compiled in from src/doa4_button_prompt_icons.inc).
// Optional check on the real files: DOA4_BUTTON_PROMPTS_REAL=<game folder> builds every style from its spr.afs.

#include "../../src/doa4_button_prompts.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

using namespace doa4::prompts;

namespace {

void PutBe32(std::vector<uint8_t>* b, size_t at, uint32_t v) {
  (*b)[at] = uint8_t(v >> 24);
  (*b)[at + 1] = uint8_t(v >> 16);
  (*b)[at + 2] = uint8_t(v >> 8);
  (*b)[at + 3] = uint8_t(v);
}
void PutLe32(std::vector<uint8_t>* b, size_t at, uint32_t v) {
  for (int i = 0; i < 4; ++i) (*b)[at + i] = uint8_t(v >> (8 * i));
}

// Xenos 2D tiling, as src/doa4_button_prompts.cpp has it.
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

struct Rgba {
  uint8_t r = 0, g = 0, b = 0, a = 0;
  bool operator==(const Rgba&) const = default;
};

struct Tex {
  uint32_t format, swap, w, h;
};
constexpr uint32_t k8 = 2, k8888 = 6;

// An XPR2 file of `texs` (TX2D resources of 40 bytes, 4096-aligned texel bases), all zero texels; *bases gets each
// texture's file offset.
std::vector<uint8_t> MakeXpr(const std::vector<Tex>& texs, std::vector<size_t>* bases) {
  const uint32_t count = uint32_t(texs.size());
  const size_t descriptors = 16 + 16 * size_t(count);
  const size_t header_end = (descriptors + 40 * count + 4095) / 4096 * 4096;
  std::vector<uint32_t> rel;
  uint32_t cursor = 0;
  for (const Tex& t : texs) {
    rel.push_back(cursor);
    const uint32_t log_bpp = t.format == k8 ? 0 : 2;
    uint32_t bytes = 4096;
    for (uint32_t y = 0; y < t.h; ++y) {
      for (uint32_t x = 0; x < t.w; ++x) bytes = std::max(bytes, TiledOffset(x, y, t.w, log_bpp) + (1u << log_bpp));
    }
    cursor += (bytes + 4095) / 4096 * 4096;
  }
  std::vector<uint8_t> f(header_end + cursor, 0);
  std::memcpy(f.data(), "XPR2", 4);
  PutBe32(&f, 4, uint32_t(header_end - 12));
  PutBe32(&f, 8, cursor);
  PutBe32(&f, 12, count);
  bases->clear();
  for (uint32_t i = 0; i < count; ++i) {
    const size_t e = 16 + 16 * size_t(i), d = descriptors + 40 * size_t(i);
    std::memcpy(f.data() + e, "TX2D", 4);
    PutBe32(&f, e + 4, uint32_t(d - 12));
    PutBe32(&f, e + 8, 40);
    const size_t fc = d + 40 - 24;
    PutBe32(&f, fc, 0x80000000u);
    PutBe32(&f, fc + 4, rel[i] | texs[i].swap << 6 | texs[i].format);
    PutBe32(&f, fc + 8, (texs[i].w - 1) | (texs[i].h - 1) << 13);
    bases->push_back(header_end + rel[i]);
  }
  return f;
}

// A picture as a function of (x, y), written into an 8888 texture (ARGB bytes).
void FillArgb(std::vector<uint8_t>* f, size_t base, uint32_t w, uint32_t h, const std::function<Rgba(int, int)>& px) {
  for (uint32_t y = 0; y < h; ++y) {
    for (uint32_t x = 0; x < w; ++x) {
      const Rgba c = px(int(x), int(y));
      const size_t at = base + TiledOffset(x, y, w, 2);
      (*f)[at] = c.a, (*f)[at + 1] = c.r, (*f)[at + 2] = c.g, (*f)[at + 3] = c.b;
    }
  }
}
Rgba ReadArgb(const std::vector<uint8_t>& f, size_t base, uint32_t w, int x, int y) {
  const size_t at = base + TiledOffset(uint32_t(x), uint32_t(y), w, 2);
  return Rgba{f[at + 1], f[at + 2], f[at + 3], f[at]};
}

// A k_8 texture and its palette: index by (x, y).
void FillIndexed(std::vector<uint8_t>* f, size_t base, size_t pal, uint32_t w, uint32_t h,
                 const std::array<Rgba, 256>& palette, const std::function<uint8_t(int, int)>& index) {
  for (uint32_t y = 0; y < h; ++y) {
    for (uint32_t x = 0; x < w; ++x) (*f)[base + TiledOffset(x, y, w, 0)] = index(int(x), int(y));
  }
  FillArgb(f, pal, 256, 1, [&](int x, int) { return palette[size_t(x)]; });
}
Rgba ReadIndexed(const std::vector<uint8_t>& f, size_t base, size_t pal, uint32_t w, int x, int y) {
  return ReadArgb(f, pal, 256, f[base + TiledOffset(uint32_t(x), uint32_t(y), w, 0)], 0);
}

bool InDisc(int x, int y, float cx, float cy, float r) {
  const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
  return dx * dx + dy * dy <= r * r;
}

constexpr Rgba kGreen{40, 200, 40, 255}, kRed{220, 30, 30, 255}, kBlue{30, 80, 230, 255}, kYellow{230, 210, 30, 255};
constexpr Rgba kXboxColour[4] = {kGreen, kRed, kBlue, kYellow};
constexpr Rgba kGrey{200, 200, 200, 255}, kBlack{10, 10, 10, 255}, kWhite{255, 255, 255, 255};

// The icons each style should show, by place: the balls A, B, X, Y and the plates LB, RB, LT, RT (the file stems of
// assets/button_prompts, written out here so a swapped mapping in the module fails).
struct Expected {
  const char* balls[4];
  const char* plates[4];
};
Expected ExpectedIcons(Style style) {
  switch (style) {
    case Style::kPlayStation:
      return {{"playstation_button_color_cross", "playstation_button_color_circle", "playstation_button_color_square",
               "playstation_button_color_triangle"},
              {"playstation_trigger_l1_alternative", "playstation_trigger_r1_alternative",
               "playstation_trigger_l2_alternative", "playstation_trigger_r2_alternative"}};
    case Style::kPlayStationWhite:
      return {{"playstation_button_cross", "playstation_button_circle", "playstation_button_square",
               "playstation_button_triangle"},
              {"playstation_trigger_l1_alternative", "playstation_trigger_r1_alternative",
               "playstation_trigger_l2_alternative", "playstation_trigger_r2_alternative"}};
    case Style::kSteam:  // Steam Controller: the Xbox letters in the Xbox places
      return {{"steamdeck_button_a", "steamdeck_button_b", "steamdeck_button_x", "steamdeck_button_y"},
              {"steamdeck_button_l1", "steamdeck_button_r1", "steamdeck_button_l2", "steamdeck_button_r2"}};
    default:  // Switch: the button in the same place on a Switch pad
      return {{"switch_button_b", "switch_button_a", "switch_button_y", "switch_button_x"},
              {"switch_button_l", "switch_button_r", "switch_button_zl", "switch_button_zr"}};
  }
}

// A cell of a picture as RGBA bytes, through `read(x, y)`.
template <typename Read>
std::vector<uint8_t> CellOf(int x0, int y0, int w, int h, Read&& read) {
  std::vector<uint8_t> out;
  for (int y = y0; y < y0 + h; ++y) {
    for (int x = x0; x < x0 + w; ++x) {
      const Rgba c = read(x, y);
      out.insert(out.end(), {c.r, c.g, c.b, c.a});
    }
  }
  return out;
}

// Which of `names` the restyled cell `now` shows: the one whose own drawing into the original cell `was` is nearest
// (squared distance), or -1 when one cannot be drawn.
int NearestIcon(const char* const (&names)[4], const std::vector<uint8_t>& was, const std::vector<uint8_t>& now, int w,
                int h) {
  int best = -1;
  uint64_t best_d = UINT64_MAX;
  for (int k = 0; k < 4; ++k) {
    const std::vector<uint8_t> drawn = DrawIconInCell(names[k], was, w, h);
    if (drawn.size() != now.size()) return -1;
    uint64_t d = 0;
    for (size_t i = 0; i < drawn.size(); ++i) d += uint64_t((int(drawn[i]) - now[i]) * (int(drawn[i]) - now[i]));
    if (d < best_d) best_d = d, best = k;
  }
  return best;
}

// spBase.xpr: 14 textures, 12 the balls (256x64), 13 the plates (256x128), the rest small fillers.
struct Base {
  std::vector<uint8_t> file;
  std::vector<size_t> at;
};
Base MakeBase(uint32_t balls_width = 256) {
  std::vector<Tex> texs(12, Tex{k8888, 2, 32, 32});
  texs.push_back(Tex{k8888, 2, balls_width, 64});
  texs.push_back(Tex{k8888, 2, 256, 128});
  Base b;
  b.file = MakeXpr(texs, &b.at);
  FillArgb(&b.file, b.at[12], balls_width, 64, [](int x, int y) {
    const int cell = x / 46;
    if (cell < 4 && InDisc(x, y, 46 * cell + 23.0f, 23, 21)) return kXboxColour[cell];
    if (cell == 4 && InDisc(x, y, 207, 23, 20)) return kBlack;  // the black circle: left alone
    return Rgba{};
  });
  FillArgb(&b.file, b.at[13], 256, 128, [](int x, int y) {
    constexpr int kPlate[4][2] = {{0, 0}, {80, 0}, {160, 0}, {0, 51}};
    for (const auto& p : kPlate) {
      if (x >= p[0] + 18 && x < p[0] + 62 && y >= p[1] + 14 && y < p[1] + 36) return kGrey;
    }
    if (x >= 90 && x < 150 && y >= 60 && y < 90) return kBlack;  // the black pill: left alone
    return Rgba{};
  });
  return b;
}

// spCmdlst.xpr: 28 textures; 4 the balls and plates, 6/8/10 the letters (each with its palette after it), 24/26 the dots.
struct Cmd {
  std::vector<uint8_t> file;
  std::vector<size_t> at;
};
constexpr int kCellW = 42, kCellH = 34;
constexpr int kLetterCell[4][2] = {{0, 0}, {1, 0}, {2, 0}, {1, 1}};
Cmd MakeCmdlst() {
  std::vector<Tex> texs;
  for (uint32_t i = 0; i < 28; ++i) {
    const bool image = i == 4 || i == 6 || i == 8 || i == 10 || i == 24 || i == 26;
    const bool palette = i == 5 || i == 7 || i == 9 || i == 11 || i == 25 || i == 27;
    const uint32_t size = i >= 24 ? 64 : 128;
    texs.push_back(image ? Tex{k8, 0, size, size} : palette ? Tex{k8888, 2, 256, 1} : Tex{k8888, 2, 32, 32});
  }
  Cmd c;
  c.file = MakeXpr(texs, &c.at);
  // A full palette, as the game's: entries 0 clear, 1-4 the Xbox colours, 5 grey, 6 white, 7 black, the rest greys.
  std::array<Rgba, 256> pal{};
  pal[1] = kGreen, pal[2] = kRed, pal[3] = kBlue, pal[4] = kYellow, pal[5] = kGrey, pal[6] = kWhite, pal[7] = kBlack;
  for (int i = 8; i < 256; ++i) pal[size_t(i)] = Rgba{uint8_t(i), uint8_t(i), uint8_t(i / 2), 255};
  FillIndexed(&c.file, c.at[4], c.at[5], 128, 128, pal, [](int x, int y) -> uint8_t {
    constexpr int kBall[4][2] = {{0, 0}, {42, 0}, {84, 0}, {0, 34}};
    constexpr int kPlate[4][2] = {{84, 34}, {42, 34}, {42, 68}, {0, 68}};
    for (int k = 0; k < 4; ++k) {
      if (InDisc(x, y, kBall[k][0] + 21.0f, kBall[k][1] + 17.0f, 15)) return uint8_t(1 + k);
      if (x >= kPlate[k][0] + 4 && x < kPlate[k][0] + 38 && y >= kPlate[k][1] + 8 && y < kPlate[k][1] + 26) return 5;
    }
    if (InDisc(x, y, 105, 85, 14)) return 7;  // the stick: left alone
    return 0;
  });
  // Letters: a white bar in each letter cell, other cells (F, P, K...) a white block; chevrons (black) at the cells' tops
  // in 8 and 10, and the bare chevrons of texture 10 at (42,68) and (84,68).
  for (int k = 0; k < 3; ++k) {
    FillIndexed(&c.file, c.at[6 + 2 * size_t(k)], c.at[7 + 2 * size_t(k)], 128, 128, pal, [k](int x, int y) -> uint8_t {
      const int col = x / kCellW, row = y / kCellH, cx = x % kCellW, cy = y % kCellH;
      if (col > 2 || row > 3) return 0;
      const bool letter_cell = (row == 0) || (row == 1 && col == 1);
      const bool chevron_cell = row == 2 && col >= 1;
      if (k > 0 && cy < 4 * k && cx >= 10 && cx < 32 && (letter_cell || chevron_cell || row < 3)) return 7;
      if (chevron_cell) return 0;
      if (cx >= 14 && cx < 28 && cy >= 10 && cy < 28) return letter_cell ? 6 : 8;
      return 0;
    });
  }
  for (int k = 0; k < 2; ++k) {
    FillIndexed(&c.file, c.at[24 + 2 * size_t(k)], c.at[25 + 2 * size_t(k)], 64, 64, pal, [k](int x, int) -> uint8_t {
      return uint8_t(x < 20 ? (k ? 3 : 7) : x < 40 ? (k ? 4 : 1) : (k ? 6 : 2));
    });
  }
  return c;
}

std::vector<uint8_t> Afs(const std::vector<std::vector<uint8_t>>& entries) {
  const auto align = [](uint64_t v) { return (v + 2047) / 2048 * 2048; };
  const uint32_t n = uint32_t(entries.size());
  std::vector<uint64_t> pos;
  uint64_t p = 0x800;
  for (const auto& e : entries) pos.push_back(p), p = align(p + e.size());
  const uint64_t names = p;
  std::vector<uint8_t> a(size_t(align(names + 48 * n)), 0);
  std::memcpy(a.data(), "AFS\0", 4);
  PutLe32(&a, 4, n);
  for (uint32_t i = 0; i < n; ++i) {
    PutLe32(&a, 8 + 8 * size_t(i), uint32_t(pos[i]));
    PutLe32(&a, 12 + 8 * size_t(i), uint32_t(entries[i].size()));
    std::memcpy(a.data() + pos[i], entries[i].data(), entries[i].size());
  }
  PutLe32(&a, 8 + 8 * size_t(n), uint32_t(names));
  PutLe32(&a, 12 + 8 * size_t(n), 48 * n);
  return a;
}

float Hue(const Rgba& c) {
  const float r = c.r / 255.0f, g = c.g / 255.0f, b = c.b / 255.0f;
  const float mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
  if (d <= 0) return -1;
  if (mx == r) return 60 * std::fmod((g - b) / d + 6, 6.0f);
  if (mx == g) return 60 * ((b - r) / d + 2);
  return 60 * ((r - g) / d + 4);
}
bool Near(const Rgba& a, const Rgba& b, int tol) {
  return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol && std::abs(a.b - b.b) <= tol;
}

// The disc colours (cross, circle, square, triangle): Kenney's, the cross made blue when packed.
constexpr Rgba kKenney[4] = {{92, 152, 236, 255}, {255, 102, 102, 255}, {255, 105, 248, 255}, {64, 226, 160, 255}};

void TestSettings() {
  CHECK(FromSetting("xbox") == Style::kXbox);
  CHECK(FromSetting("playstation") == Style::kPlayStation);
  CHECK(FromSetting("playstation_white") == Style::kPlayStationWhite);
  CHECK(FromSetting("switch") == Style::kSwitch);
  CHECK(FromSetting("steam") == Style::kSteam);
  CHECK(FromSetting("") == Style::kXbox);
  CHECK(FromSetting("PlayStation") == Style::kXbox);
  for (const Choice& c : kChoices) CHECK(&ChoiceOf(c.style) == &c);
  CHECK(Running() == Style::kXbox);
  SetRunning(Style::kSwitch);
  CHECK(Running() == Style::kSwitch);
  SetRunning(Style::kXbox);
}

void TestBase() {
  const Base orig = MakeBase();
  {
    std::vector<uint8_t> f = orig.file;
    CHECK(RestyleBase(&f, Style::kXbox).empty());
    CHECK(f == orig.file);
  }
  for (const Style style : {Style::kPlayStation, Style::kPlayStationWhite, Style::kSwitch, Style::kSteam}) {
    std::vector<uint8_t> f = orig.file;
    const std::string why = RestyleBase(&f, style);
    CHECK(why.empty());
    if (!why.empty()) std::printf("  %s\n", why.c_str());
    CHECK(f.size() == orig.file.size());
    CHECK(std::equal(f.begin(), f.begin() + long(orig.at[0]), orig.file.begin()));  // the header is the game's
    // The balls: inside the old disc's box only; near the top of each disc, its colour.
    int outside = 0, opaque = 0;
    for (int y = 0; y < 64; ++y) {
      for (int x = 0; x < 184; ++x) {
        const Rgba p = ReadArgb(f, orig.at[12], 256, x, y);
        const int cx = x % 46;
        if (p.a && (cx < 2 || cx >= 44 || y < 2 || y >= 44)) ++outside;
        if (p.a == 255) ++opaque;
      }
    }
    CHECK(outside == 0);
    CHECK(opaque > 4 * 1000);
    for (int button = 0; button < 4; ++button) {
      const Rgba top = ReadArgb(f, orig.at[12], 256, 46 * button + 23, 23 - 16);
      CHECK(top.a == 255);
      if (style == Style::kPlayStation) {
        CHECK(Near(top, kKenney[button], 3));
      } else {
        CHECK(Near(top, kWhite, 3));
      }
    }
    // The black circle, the black pill and the fillers stay.
    for (int y = 0; y < 64; ++y) {
      for (int x = 184; x < 256; ++x) CHECK(ReadArgb(f, orig.at[12], 256, x, y) == ReadArgb(orig.file, orig.at[12], 256, x, y));
    }
    for (int y = 60; y < 90; ++y) {
      for (int x = 90; x < 150; ++x) CHECK(ReadArgb(f, orig.at[13], 256, x, y) == kBlack);
    }
    // The plates: new white art inside each old plate's box, nothing outside it.
    constexpr int kPlate[4][2] = {{0, 0}, {80, 0}, {160, 0}, {0, 51}};
    for (const auto& p : kPlate) {
      int in = 0, out = 0, white = 0;
      for (int y = p[1]; y < p[1] + 51; ++y) {
        for (int x = p[0]; x < p[0] + 80; ++x) {
          const Rgba c = ReadArgb(f, orig.at[13], 256, x, y);
          const bool inside = x >= p[0] + 18 && x < p[0] + 62 && y >= p[1] + 14 && y < p[1] + 36;
          if (!c.a) continue;
          if (inside) ++in;
          else ++out;
          if (c.a == 255 && Near(c, kWhite, 3)) ++white;
        }
      }
      CHECK(out == 0);
      CHECK(in > 300);
      CHECK(white > 200);  // the icon's white face
    }
    // Each ball and plate shows its own icon (not another place's).
    const Expected want = ExpectedIcons(style);
    for (int k = 0; k < 4; ++k) {
      const auto read12 = [&](const std::vector<uint8_t>& file) {
        return CellOf(46 * k, 0, 46, 46, [&](int x, int y) { return ReadArgb(file, orig.at[12], 256, x, y); });
      };
      CHECK(NearestIcon(want.balls, read12(orig.file), read12(f), 46, 46) == k);
      const auto read13 = [&](const std::vector<uint8_t>& file) {
        return CellOf(kPlate[k][0], kPlate[k][1], 80, 51, [&](int x, int y) { return ReadArgb(file, orig.at[13], 256, x, y); });
      };
      CHECK(NearestIcon(want.plates, read13(orig.file), read13(f), 80, 51) == k);
    }
  }
  // The PlayStation styles differ only in colour; Switch and Steam differ from both and from each other.
  std::vector<uint8_t> ps = orig.file, white = orig.file, sw = orig.file, steam = orig.file;
  RestyleBase(&ps, Style::kPlayStation), RestyleBase(&white, Style::kPlayStationWhite), RestyleBase(&sw, Style::kSwitch);
  RestyleBase(&steam, Style::kSteam);
  CHECK(ps != white && ps != sw && white != sw && steam != ps && steam != white && steam != sw);

  // A texture not as measured: the file stays as it was, and the reason names it.
  {
    Base odd = MakeBase(128);
    std::vector<uint8_t> f = odd.file;
    const std::string why = RestyleBase(&f, Style::kPlayStation);
    CHECK(why.find("texture 12") != std::string::npos);
    CHECK(f == odd.file);
  }
  // A blank ball cell: refused, untouched.
  {
    Base blank = MakeBase();
    const std::vector<uint8_t> was = blank.file;
    FillArgb(&blank.file, blank.at[12], 256, 64, [&](int x, int y) {
      return x >= 46 && x < 92 ? Rgba{} : ReadArgb(was, blank.at[12], 256, x, y);
    });
    std::vector<uint8_t> f = blank.file;
    const std::string why = RestyleBase(&f, Style::kSwitch);
    CHECK(why.find("the B ball") != std::string::npos);
    CHECK(f == blank.file);
  }
  {
    std::vector<uint8_t> f(100, 0);
    CHECK(!RestyleBase(&f, Style::kSwitch).empty());
    CHECK(f == std::vector<uint8_t>(100, 0));
  }
}

void TestCmdlst() {
  const Cmd orig = MakeCmdlst();
  {
    std::vector<uint8_t> f = orig.file;
    CHECK(RestyleCmdlst(&f, Style::kXbox).empty());
    CHECK(f == orig.file);
  }
  for (const Style style : {Style::kPlayStation, Style::kPlayStationWhite, Style::kSwitch, Style::kSteam}) {
    std::vector<uint8_t> f = orig.file;
    const std::string why = RestyleCmdlst(&f, style);
    CHECK(why.empty());
    if (!why.empty()) std::printf("  %s\n", why.c_str());
    CHECK(f.size() == orig.file.size());
    // Texture 4: each ball's top in its new colour; the stick as it was.
    constexpr int kBall[4][2] = {{0, 0}, {42, 0}, {84, 0}, {0, 34}};
    for (int button = 0; button < 4; ++button) {
      const Rgba top = ReadIndexed(f, orig.at[4], orig.at[5], 128, kBall[button][0] + 21, kBall[button][1] + 5);
      CHECK(top.a == 255);
      CHECK(Near(top, style == Style::kPlayStation ? kKenney[button] : kWhite, 12));
    }
    CHECK(ReadIndexed(f, orig.at[4], orig.at[5], 128, 105, 85) == kBlack);
    // Each ball and shoulder plate of texture 4 shows its own icon (after the palette is rebuilt: the nearest drawing).
    {
      constexpr int kPlate[4][2] = {{84, 34}, {42, 34}, {42, 68}, {0, 68}};  // LB, RB, LT, RT
      const Expected want = ExpectedIcons(style);
      const auto cell = [&](const std::vector<uint8_t>& file, const int (&at)[2]) {
        return CellOf(at[0], at[1], kCellW, kCellH, [&](int x, int y) { return ReadIndexed(file, orig.at[4], orig.at[5], 128, x, y); });
      };
      for (int k = 0; k < 4; ++k) {
        CHECK(NearestIcon(want.balls, cell(orig.file, kBall[k]), cell(f, kBall[k]), kCellW, kCellH) == k);
        CHECK(NearestIcon(want.plates, cell(orig.file, kPlate[k]), cell(f, kPlate[k]), kCellW, kCellH) == k);
        // nothing drawn outside the old plate's box
        for (int y = kPlate[k][1]; y < kPlate[k][1] + kCellH; ++y) {
          for (int x = kPlate[k][0]; x < kPlate[k][0] + kCellW; ++x) {
            const bool inside = x >= kPlate[k][0] + 4 && x < kPlate[k][0] + 38 && y >= kPlate[k][1] + 8 && y < kPlate[k][1] + 26;
            if (!inside) CHECK(ReadIndexed(f, orig.at[4], orig.at[5], 128, x, y).a == 0);
          }
        }
      }
    }
    // Nothing drawn outside the old art's boxes in texture 4's ball cells.
    for (const auto& b : kBall) {
      for (int y = b[1]; y < b[1] + kCellH; ++y) {
        for (int x = b[0]; x < b[0] + kCellW; ++x) {
          if (!InDisc(x, y, b[0] + 21.0f, b[1] + 17.0f, 15 * 1.5f)) {
            CHECK(ReadIndexed(f, orig.at[4], orig.at[5], 128, x, y).a == 0);
          }
        }
      }
    }
    // Textures 6, 8, 10: the letter cells hold no white; 8 and 10 keep their chevrons (texture 10's bare ones); the
    // other cells (F, P, K...) are as they were.
    for (int k = 0; k < 3; ++k) {
      const size_t t = orig.at[6 + 2 * size_t(k)], p = orig.at[7 + 2 * size_t(k)];
      for (int button = 0; button < 4; ++button) {
        const int ox = kLetterCell[button][0] * kCellW, oy = kLetterCell[button][1] * kCellH;
        int white = 0, chevron = 0;
        for (int y = oy; y < oy + kCellH; ++y) {
          for (int x = ox; x < ox + kCellW; ++x) {
            const Rgba c = ReadIndexed(f, t, p, 128, x, y);
            if (c.a && Near(c, kWhite, 8)) ++white;
            if (c.a && Near(c, kBlack, 8)) ++chevron;
            const Rgba want = k == 0 ? Rgba{} : ReadIndexed(orig.file, orig.at[10], orig.at[11], 128, k * kCellW + x - ox, 2 * kCellH + y - oy);
            CHECK(c == want);
          }
        }
        CHECK(white == 0);
        CHECK((chevron > 0) == (k > 0));
      }
      // F (column 0, row 1) untouched.
      for (int y = kCellH; y < 2 * kCellH; ++y) {
        for (int x = 0; x < kCellW; ++x) CHECK(ReadIndexed(f, t, p, 128, x, y) == ReadIndexed(orig.file, t, p, 128, x, y));
      }
    }
    // Dots: the coloured ones take the new colours (hue), white and black stay.
    const Rgba green_dot = ReadIndexed(f, orig.at[24], orig.at[25], 64, 30, 5);
    const Rgba red_dot = ReadIndexed(f, orig.at[24], orig.at[25], 64, 50, 5);
    const Rgba blue_dot = ReadIndexed(f, orig.at[26], orig.at[27], 64, 5, 5);
    const Rgba black_dot = ReadIndexed(f, orig.at[24], orig.at[25], 64, 5, 5);
    const Rgba white_dot = ReadIndexed(f, orig.at[26], orig.at[27], 64, 50, 5);
    CHECK(black_dot == kBlack);
    CHECK(white_dot == kWhite);
    if (style != Style::kPlayStation) {
      for (const Rgba& d : {green_dot, red_dot, blue_dot}) CHECK(d.r == d.g && d.g == d.b && d.r > 150);  // white-grey
    } else {
      CHECK(std::abs(Hue(green_dot) - Hue(kKenney[0])) < 6);
      CHECK(Hue(red_dot) < 6 || Hue(red_dot) > 354);
      CHECK(std::abs(Hue(blue_dot) - Hue(kKenney[2])) < 6);
    }
  }
}

void TestOverlay() {
  const Base base = MakeBase();
  const Cmd cmd = MakeCmdlst();
  std::vector<std::vector<uint8_t>> entries(50);
  for (size_t i = 0; i < entries.size(); ++i) entries[i].assign(100 + i, uint8_t(i));
  entries[kSprBase] = base.file;
  entries[kSprCmdlst] = cmd.file;
  const auto spr = std::make_shared<doa4::afs::MemorySource>(Afs(entries));
  {
    std::vector<std::string> notes;
    std::string error;
    CHECK(BuildOverlayFrom(spr, Style::kXbox, &notes, &error) == nullptr);
    CHECK(error.empty());
  }
  for (const Style style : {Style::kPlayStation, Style::kPlayStationWhite, Style::kSwitch, Style::kSteam}) {
    std::vector<std::string> notes;
    std::string error;
    const auto over = BuildOverlayFrom(spr, style, &notes, &error);
    CHECK(over != nullptr);
    CHECK(error.empty());
    CHECK(notes.empty());
    if (!over) continue;
    CHECK(over->entry_count() == 50);
    std::vector<uint8_t> want = base.file;
    RestyleBase(&want, style);
    std::vector<uint8_t> got(size_t(over->entry_size(kSprBase)));
    CHECK(over->Read(over->entry_offset(kSprBase), got.data(), got.size()));
    CHECK(got == want);
    want = cmd.file;
    RestyleCmdlst(&want, style);
    got.assign(size_t(over->entry_size(kSprCmdlst)), 0);
    CHECK(over->Read(over->entry_offset(kSprCmdlst), got.data(), got.size()));
    CHECK(got == want);
    got.assign(size_t(over->entry_size(7)), 0);
    CHECK(over->Read(over->entry_offset(7), got.data(), got.size()));
    CHECK(got == entries[7]);
  }
  // One file broken: the other is still served, and the note names the broken one.
  {
    entries[kSprCmdlst] = std::vector<uint8_t>(300, 1);
    std::vector<std::string> notes;
    std::string error;
    const auto over = BuildOverlayFrom(std::make_shared<doa4::afs::MemorySource>(Afs(entries)), Style::kSwitch, &notes, &error);
    CHECK(over != nullptr);
    CHECK(notes.size() == 1 && notes[0].find("spCmdlst.xpr") != std::string::npos);
    entries[kSprBase] = std::vector<uint8_t>(300, 1);
    notes.clear();
    CHECK(BuildOverlayFrom(std::make_shared<doa4::afs::MemorySource>(Afs(entries)), Style::kSwitch, &notes, &error) ==
          nullptr);
    CHECK(error.empty());
    CHECK(notes.size() == 2);
  }
  // Not an archive; too few entries; no archive.
  {
    std::vector<std::string> notes;
    std::string error;
    CHECK(BuildOverlayFrom(std::make_shared<doa4::afs::MemorySource>(std::vector<uint8_t>(4096, 0)), Style::kSwitch,
                           &notes, &error) == nullptr);
    CHECK(!error.empty());
    error.clear();
    entries.resize(10);
    CHECK(BuildOverlayFrom(std::make_shared<doa4::afs::MemorySource>(Afs(entries)), Style::kSwitch, &notes, &error) ==
          nullptr);
    CHECK(error.find("entries") != std::string::npos);
    error.clear();
    CHECK(BuildOverlayFrom(nullptr, Style::kSwitch, &notes, &error) == nullptr);
    CHECK(!error.empty());
  }
}

void TestReal() {
  const char* dir = std::getenv("DOA4_BUTTON_PROMPTS_REAL");
  if (!dir || !*dir) {
    std::printf("real files: SKIPPED (DOA4_BUTTON_PROMPTS_REAL unset)\n");
    return;
  }
  for (const Style style : {Style::kPlayStation, Style::kPlayStationWhite, Style::kSwitch, Style::kSteam}) {
    std::vector<std::string> notes;
    std::string error;
    const auto over = BuildOverlay(std::filesystem::path(dir), nullptr, style, &notes, &error);
    CHECK(over != nullptr);
    CHECK(notes.empty());
    for (const std::string& n : notes) std::printf("  %s: %s\n", ChoiceOf(style).value, n.c_str());
    if (!error.empty()) std::printf("  %s: %s\n", ChoiceOf(style).value, error.c_str());
  }
}

}  // namespace

int main() {
  TestSettings();
  TestBase();
  TestCmdlst();
  TestOverlay();
  TestReal();
  std::printf("%s: %d checks, %d failures\n", g_failures ? "FAILED" : "PASSED", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
