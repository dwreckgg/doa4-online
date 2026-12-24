// Host test for src/doa4_select_window.cpp (costume limit plan Task 13): the costume-select list as a 13-row window
// (First, End), the game-id fallback, the start-up line's mode texts, and where a row's button and digit sprites go
// (DigitColumns, PlaceRow) at scale 1.0 and 0.8; Task 14 fix 1: the row's parts tile its label (RowParts), checked on
// synthetic art through the real ComposeDigits / DigitRecords / PartRecords. Built and run by run_select_window_test.bat.
// No game files. With DOA4_SELECT_WINDOW_TABLE=<file outside the repository> it also writes the records and sprite
// table the offline compositor reads (np_runs/cl/fix1/compositor.py), so it shows this code's placement. Ends with
// "PASSED: N checks, 0 failures" or "FAILED: N checks, M failures".

#define _CRT_SECURE_NO_WARNINGS  // getenv and fopen without the MSVC deprecation notes

#include "../../src/doa4_select_window.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace sw = doa4::select_window;
namespace lb = doa4::labels;

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                \
  do {                                                             \
    ++g_checks;                                                    \
    if (!(cond)) {                                                 \
      ++g_failures;                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
      std::fflush(stdout);                                         \
    }                                                              \
  } while (0)

// The ink ComposeDigits measures on the game's art at the threshold 16 (Task 14 fix 1: C121's list, re-measured on
// spr.afs entries 8 and 9 by np_runs/cl/fix1/q3q4_census.py; the real-file test of suits_labels pins it too).
static const lb::DigitInk kInk = {{{2, 10}, {4, 8}, {2, 10}, {2, 10}, {2, 10}, {2, 10}, {2, 10}, {2, 9}, {2, 10}, {2, 10}}};
// Task 12's measure of the same art (every texel off the plate counted): wider glyphs, kept as the fixture that drives
// the "move left" rule of DigitColumns (the real ink never reaches column 92).
static const lb::DigitInk kWideInk = {{{0, 11}, {3, 9}, {1, 11}, {2, 10}, {2, 11}, {1, 10}, {1, 11}, {1, 10}, {2, 10}, {1, 11}}};

static bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

// ---- The window rule (Review Focus 5, ruling C111).

// One step of the cursor sub_825265E0: (costume + count + delta) % count.
static uint32_t Step(uint32_t cursor, int delta, uint32_t count) { return (cursor + count + uint32_t(delta)) % count; }

struct WalkResult {
  std::vector<uint32_t> firsts;
  int window = 0, end = 0, step = 0, wrap = 0, small = 0, still = 0, wraps_seen = 0, moves = 0;
};

// The plan's walk: from cursor 0, count + 2 steps down, then count + 2 steps up; every invariant counted per step.
static WalkResult Walk(uint32_t count) {
  WalkResult r;
  uint32_t cursor = 0, prev = 0;
  std::vector<int> steps(count + 2, +1);
  steps.insert(steps.end(), count + 2, -1);
  for (int s : steps) {
    const uint32_t old = cursor;
    cursor = Step(cursor, s, count);
    const bool wrapped = count > 1 && ((s > 0 && old == count - 1) || (s < 0 && old == 0));
    const uint32_t f = sw::First(cursor, count, prev);
    r.firsts.push_back(f);
    r.window += f <= cursor && cursor < f + sw::kRows;
    r.end += f + sw::kRows <= count || f == 0;
    if (wrapped) {
      ++r.wraps_seen;
      const uint32_t want = s > 0 ? 0 : (count > sw::kRows ? count - sw::kRows : 0);
      r.wrap += f == want;
    } else {
      r.step += (f > prev ? f - prev : prev - f) <= 1;
    }
    r.small += count > sw::kRows || f == 0;
    const bool prev_valid = prev + sw::kRows <= count || prev == 0;
    r.still += !(prev_valid && prev <= cursor && cursor < prev + sw::kRows) || f == prev;
    r.moves += f != prev;
    prev = f;
  }
  return r;
}

static void TestWalks() {
  for (uint32_t count : {1u, 13u, 14u, 15u, 255u}) {
    const WalkResult r = Walk(count);
    const int n = int(2 * (count + 2));
    CHECK(int(r.firsts.size()) == n);
    CHECK(r.window == n);  // first <= cursor < first + kRows
    CHECK(r.end == n);     // first + kRows <= count, or first == 0
    CHECK(r.step == n - r.wraps_seen);  // |first - previous| <= 1 off the wrap steps
    CHECK(r.wrap == r.wraps_seen);      // on them: 0 (wrapped to the top) or count - kRows (to the bottom)
    CHECK(r.small == n);   // count <= kRows: 0 throughout
    CHECK(r.still == n);   // the cursor inside the previous window: first == previous_first
    CHECK(r.wraps_seen == (count > 1 ? 2 : 0));
    // The list scrolls only past kRows (13): a count of 14 moves by one row each way; 255 scrolls the whole way.
    if (count <= sw::kRows) CHECK(r.moves == 0);
    if (count == 14) CHECK(r.moves == 4);
    if (count == 255) CHECK(r.moves == 2 * (255 - sw::kRows) + 2);
  }
  // Count 15, derived by hand: down from 0 (cursor 1..14, 0, 1, 2), then up (1, 0, 14, 13 .. 0).
  const std::vector<uint32_t> want15 = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 0, 0, 0,
                                        0, 0, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 0};
  CHECK(Walk(15).firsts == want15);
}

static void TestFirstEdges() {
  CHECK(sw::First(12, 14, 0) == 0);    // the last row of the window: no move
  CHECK(sw::First(13, 14, 0) == 1);    // one past it: down by one
  CHECK(sw::First(17, 40, 5) == 5);    // cursor = first + 12
  CHECK(sw::First(18, 40, 5) == 6);    // cursor = first + 13
  CHECK(sw::First(5, 40, 5) == 5);     // cursor = first: no move
  CHECK(sw::First(4, 40, 5) == 4);     // one above: up by one
  CHECK(sw::First(0, 255, 240) == 0);  // wrapped to the top: a jump
  CHECK(sw::First(254, 255, 0) == 242);  // wrapped to the bottom
  CHECK(sw::First(7, 13, 3) == 0);     // count 13: always 0
  CHECK(sw::First(14, 15, 2) == 2);    // the bottom window of 15
  // previous_first past the end (the count shrank): pulled back to count - 13 before the rule.
  CHECK(sw::First(13, 14, 200) == 1);
  CHECK(sw::First(3, 20, 240) == 3);
  CHECK(sw::First(10, 20, 240) == 7);
  CHECK(sw::First(14, 15, 3) == 2);    // previous one past the end of 15 (2 is the last valid)
  // A cursor past the count is taken as the last costume.
  CHECK(sw::First(254, 14, 0) == 1);
  CHECK(sw::First(200, 40, 0) == 27);
  CHECK(sw::First(200, 40, 30) == 27);
  // The count shrank below a window (the player picked a character with fewer costumes): 0, not the old first.
  CHECK(sw::First(5, 10, 20) == 0);
  // Count 0: no rows.
  CHECK(sw::First(0, 0, 0) == 0);
  CHECK(sw::First(5, 0, 7) == 0);
  // The shrink sweep of the controller's model: both bounds hold for every previous_first and cursor.
  int held = 0, tried = 0;
  for (uint32_t count : {14u, 15u, 40u}) {
    for (uint32_t prev : {count - 12, count - 13, 200u, 240u, 0xFFFFFFFFu}) {
      for (uint32_t cursor : {0u, count - 1, count, 200u, 254u, 0xFFFFFFFFu}) {
        const uint32_t f = sw::First(cursor, count, prev);
        const uint32_t c = cursor < count ? cursor : count - 1;
        ++tried;
        held += f + sw::kRows <= count && f <= c && c < f + sw::kRows;
      }
    }
  }
  CHECK(tried == 90 && held == tried);
}

static void TestEnd() {
  CHECK(sw::End(0, 0) == 0);
  CHECK(sw::End(0, 1) == 1);
  CHECK(sw::End(0, 13) == 13);
  CHECK(sw::End(0, 14) == 13);
  CHECK(sw::End(1, 14) == 14);
  CHECK(sw::End(3, 40) == 16);
  CHECK(sw::End(242, 255) == 255);
  CHECK(sw::End(240, 255) == 253);
}

static void TestGameId() {
  CHECK(sw::GameId(0) == std::optional<uint32_t>(0x6007B));   // COS. 1
  CHECK(sw::GameId(10) == std::optional<uint32_t>(0x60085));  // the id the label steering turns into 197
  CHECK(sw::GameId(73) == std::optional<uint32_t>(0x600C4));  // record 196, the table's last
  CHECK(!sw::GameId(74).has_value());                          // record 197 is past sheet 6's own table
  CHECK(!sw::GameId(254).has_value());
  CHECK(!sw::GameId(0xFFFFFFFFu).has_value());                 // 123 + costume must not wrap into the table
  CHECK(!sw::GameId(0xFFFFFF86u).has_value());                 // 123 + this = 1 after a wrap
}

static void TestModeText() {
  CHECK(sw::ModeText(sw::Mode::kButtonDigits) == "a 13-row window, rows = the button + digits");
  CHECK(sw::ModeText(sw::Mode::kBlankCell) == "a 13-row window, rows = the blank cell");
  CHECK(sw::ModeText(sw::Mode::kGameIds) == "a 13-row window, rows = the game's labels up to COS. 74");
}

// ---- The row layout (ruling C113).

struct Want {
  uint32_t number;
  std::vector<int> digits, x;
};

static bool Is(const sw::Columns& c, const Want& w) {
  if (c.count != w.digits.size()) return false;
  for (uint32_t k = 0; k < c.count; ++k) {
    if (c.digit[k] != w.digits[k] || c.x[k] != w.x[k]) return false;
  }
  return true;
}

static void TestColumns() {
  // Derived by hand from kInk (Task 14 fix 1): the first digit's block at column 60 (its sprite at 60 + glyph first),
  // each next one kGap = 1 column after the previous last ink column; the real ink ends by column 90.
  const Want wants[] = {
      {0, {0}, {62}},                   // 0: ink 2-10
      {1, {1}, {64}},                   // 1: ink 4-8
      {7, {7}, {62}},
      {9, {9}, {62}},
      {10, {1, 0}, {64, 70}},           // "1" 64-68, one plate column (69), "0" from 70
      {11, {1, 1}, {64, 70}},
      {17, {1, 7}, {64, 70}},
      {18, {1, 8}, {64, 70}},
      {20, {2, 0}, {62, 72}},           // "2" 62-70 (Task 13 put the "0" two plate columns after it)
      {99, {9, 9}, {62, 72}},
      {100, {1, 0, 0}, {64, 70, 80}},   // ends at 88
      {101, {1, 0, 1}, {64, 70, 80}},
      {111, {1, 1, 1}, {64, 70, 76}},
      {188, {1, 8, 8}, {64, 70, 80}},
      {200, {2, 0, 0}, {62, 72, 82}},   // ends at 90: no move
      {255, {2, 5, 5}, {62, 72, 82}},
      {999, {9, 9, 9}, {62, 72, 82}},
      {1000, {}, {}},                   // above 999: no digits
  };
  for (const Want& w : wants) {
    const bool ok = Is(sw::DigitColumns(w.number, kInk), w);
    CHECK(ok);
    if (!ok) std::printf("  number %u\n", w.number);
  }
  // The move-left rule, on the wider Task 12 ink (glyph = ink for every digit now, 0 included).
  const Want wide[] = {
      {888, {8, 8, 8}, {62, 72, 82}},   // ends at 90
      {255, {2, 5, 5}, {60, 72, 83}},   // 61, 73, 84 would end at 93: one column left
      {200, {2, 0, 0}, {58, 70, 83}},   // 61, 73, 86 would end at 97: left by 3, to the plain area's first column
      {999, {9, 9, 9}, {58, 70, 82}},   // 61, 73, 85 would end at 95: three left
      {100, {1, 0, 0}, {60, 68, 81}},   // 63, 71, 84 would end at 95: three left
  };
  for (const Want& w : wide) {
    const bool ok = Is(sw::DigitColumns(w.number, kWideInk), w);
    CHECK(ok);
    if (!ok) std::printf("  wide number %u\n", w.number);
  }
  // P1 and P4 over every number a row can show: glyph spans in order, kGap apart (none covers another's ink), all
  // inside the button's plain background columns 58..92.
  int ordered = 0, inside = 0;
  for (uint32_t n = 0; n <= 999; ++n) {
    const sw::Columns c = sw::DigitColumns(n, kInk);
    bool o = c.count == (n >= 100 ? 3u : n >= 10 ? 2u : 1u), in = true;
    for (uint32_t k = 0; k < c.count; ++k) {
      const lb::Glyph g = lb::GlyphOf(kInk, uint32_t(c.digit[k]));
      const int last = c.x[k] + g.last - g.first;
      in = in && c.x[k] >= sw::kPlainFirst && last <= sw::kPlainLast;
      if (k + 1 < c.count) o = o && c.x[k + 1] == last + 1 + sw::kGap;
    }
    ordered += o;
    inside += in;
  }
  CHECK(ordered == 1000);
  CHECK(inside == 1000);
}

static void TestPlaceRow() {
  // Costume 9 = COS. 10 at the 2-player P1 x (75), row 0 (y 131), scale 1.0, derived by hand from kInk (Task 14 fix 1):
  // "1" ink 64-68, "0" ink 70-78. LEFT at the anchor; TOP (rows 0-4) centred 16 - 2.5 = 13.5 above it; BOTTOM (rows
  // 20-31) 20 + 6 - 16 = 10 below; the band (rows 5-19) 3.5 above: filler 58-63 (width 6 = record 224), "1" (206),
  // filler 69 (width 1 = 219), "0" (205), filler 79-92 (width 14 = 232); RIGHT (columns 93-102) at 93.
  sw::Row r = sw::PlaceRow(9, 75.0f, 131.0f, 1.0f, 1.0f, &kInk);
  const std::vector<sw::Sprite> want10 = {
      {0x600D7, 75.0f, 131.0f},   {0x600D9, 133.0f, 117.5f}, {0x600DA, 133.0f, 141.0f},
      {0x600E0, 133.0f, 127.5f},  {0x600CE, 139.0f, 127.5f}, {0x600DB, 144.0f, 127.5f},
      {0x600CD, 145.0f, 127.5f},  {0x600E8, 154.0f, 127.5f}, {0x600D8, 168.0f, 131.0f},
  };
  bool same = r.count == want10.size();
  for (uint32_t k = 0; same && k < r.count; ++k) same = r.sprites[k] == want10[k];
  CHECK(same);
  // Scale 0.8 (not the cursor's row): about the same anchor, from the label's own columns and rows.
  r = sw::PlaceRow(9, 75.0f, 131.0f, 0.8f, 0.8f, &kInk);
  CHECK(r.count == 9 && r.sprites[0] == (sw::Sprite{0x600D7, 75.0f, 131.0f}));
  CHECK(r.sprites[4].id == 0x600CE && Near(r.sprites[4].x, 126.2f) && Near(r.sprites[4].y, 128.2f));
  CHECK(r.sprites[6].id == 0x600CD && Near(r.sprites[6].x, 131.0f) && Near(r.sprites[6].y, 128.2f));
  CHECK(r.sprites[1].id == 0x600D9 && Near(r.sprites[1].y, 131.0f - 0.8f * 13.5f));
  // x scales with sx, y with sy.
  r = sw::PlaceRow(9, 0.0f, 0.0f, 0.5f, 2.0f, &kInk);
  CHECK(Near(r.sprites[4].x, 32.0f) && Near(r.sprites[4].y, -7.0f));
  // Costume 254 = 255: "2" 62-70, "5" 72-80, "5" 82-90; costume 998 = 999; 999 = 1000: the bare button, one filler.
  r = sw::PlaceRow(254, 0.0f, 0.0f, 1.0f, 1.0f, &kInk);
  CHECK(r.count == 11 && r.sprites[4].id == 0x600CF && r.sprites[6].id == 0x600D2 && r.sprites[8].id == 0x600D2);
  CHECK(r.sprites[4].x == 62.0f && r.sprites[6].x == 72.0f && r.sprites[8].x == 82.0f);
  CHECK(sw::PlaceRow(998, 0.0f, 0.0f, 1.0f, 1.0f, &kInk).count == 11);
  r = sw::PlaceRow(999, 10.0f, 20.0f, 1.0f, 1.0f, &kInk);
  CHECK(r.count == 5 && r.sprites[3] == (sw::Sprite{0x600FD, 68.0f, 16.5f}));  // the width-35 filler (record 253)
  // Without the digit art: the button alone (it shows the blank cell).
  r = sw::PlaceRow(9, 75.0f, 131.0f, 1.0f, 1.0f, nullptr);
  CHECK(r.count == 1 && r.sprites[0] == (sw::Sprite{0x600CC, 75.0f, 131.0f}));
  // P5: every row at 0.8 is its 1.0 row scaled about the anchor.
  int scaled = 0;
  for (uint32_t c = 0; c < 999; ++c) {
    const sw::Row one = sw::PlaceRow(c, 650.0f, 456.0f, 1.0f, 1.0f, &kInk);
    const sw::Row s = sw::PlaceRow(c, 650.0f, 456.0f, 0.8f, 0.8f, &kInk);
    bool ok = one.count == s.count && one.count >= 7;
    for (uint32_t k = 0; ok && k < s.count; ++k) {
      ok = s.sprites[k].id == one.sprites[k].id && Near(s.sprites[k].x, 650.0f + 0.8f * (one.sprites[k].x - 650.0f)) &&
           Near(s.sprites[k].y, 456.0f + 0.8f * (one.sprites[k].y - 456.0f));
    }
    scaled += ok;
  }
  CHECK(scaled == 999);
}

// ---- Task 14 fix 1 (rulings C121, C122, C127, C128): the row tiles its label. Synthetic art only (this file's own
// texels, no game data): COS. 1..10 cells with a per-row plate, a "COS." area, a shadow, ten glyphs with faint texels
// (2-3 levels off the plate) at their edges and four threshold pins (15 / 16 levels, lighter and darker), composed by
// the real ComposeDigits, cut by the real DigitRecords / PartRecords, placed by the real RowParts / PlaceRow.
namespace syn {

int P(int row) { return 40 + 6 * row; }  // the plate at a label row: distinct per row, never 0
struct GlyphDef {
  int first, last;  // block columns holding the glyph (block rows 3..11)
};
constexpr GlyphDef kGlyph[10] = {{2, 10}, {4, 8}, {2, 10}, {1, 9}, {3, 10}, {2, 9}, {3, 11}, {2, 9}, {1, 11}, {2, 10}};
// The ink at threshold 16, from the fixture's definition: the glyph columns, plus digit 4's column 2 (a texel 16 above
// the plate) and digit 5's column 10 (16 below); not digit 3's column 10 (15 above) nor digit 6's column 2 (15 below);
// never the faint 2-3 columns.
const lb::DigitInk kWantInk = {{{2, 10}, {4, 8}, {2, 10}, {1, 9}, {2, 10}, {2, 10}, {3, 11}, {2, 9}, {1, 11}, {2, 10}}};
// The old rule (any texel off the plate is ink) on this fixture: the faint columns counted too.
const lb::DigitInk kEqualInk = {{{0, 11}, {3, 9}, {1, 11}, {0, 10}, {2, 11}, {1, 10}, {2, 12}, {1, 10}, {0, 12}, {1, 11}}};

uint8_t& At(std::vector<uint8_t>& a, int x, int y) { return a[size_t(y) * 512 + size_t(x)]; }

// Digit d's glyph into the 13x15 block whose top-left is (bx, by) (the block's row 0 = label row 5).
void Glyph(std::vector<uint8_t>& a, int bx, int by, int d) {
  const GlyphDef g = kGlyph[d];
  for (int r = 3; r <= 11; ++r) {
    for (int c = g.first; c <= g.last; ++c) At(a, bx + c, by + r) = uint8_t(250 - d);
  }
  const auto put = [&](int c, int r, int v) {
    if (c >= 0 && c < 13) At(a, bx + c, by + r) = uint8_t(v);
  };
  put(g.first - 1, 6, P(5 + 6) + 2);  // faint, as the game's art: no ink
  put(g.last + 1, 7, P(5 + 7) + 3);
  if (d == 3) put(g.last + 1, 9, P(5 + 9) + 15);   // 15 above: no ink
  if (d == 4) put(g.first - 1, 9, P(5 + 9) + 16);  // 16 above: ink
  if (d == 5) put(g.last + 1, 9, P(5 + 9) - 16);   // 16 below: ink
  if (d == 6) put(g.first - 1, 9, P(5 + 9) - 15);  // 15 below: no ink
}

std::vector<uint8_t> Atlas() {
  std::vector<uint8_t> a(512 * 256, 0);
  for (uint32_t k = 0; k < 10; ++k) {
    const lb::Record& cell = lb::kOldLabelRecords[k];
    for (int y = 0; y < 32; ++y) {
      for (int x = 0; x < 105; ++x) {
        int v = P(y);
        if (x >= 10 && x <= 57 && y >= 7 && y <= 17) v = 0x10 + x % 7;  // "COS."
        if (x >= 93) v = P(y) - 20 - (x - 93);                          // the shadow
        At(a, cell.x0 + x, cell.y0 + y) = uint8_t(v);
      }
    }
    if (k < 9) Glyph(a, cell.x0 + 62, cell.y0 + 5, int(k) + 1);
  }
  const lb::Record& ten = lb::kOldLabelRecords[9];
  for (int y = 8; y <= 16; ++y) {
    for (int x = 62; x <= 68; ++x) At(a, ten.x0 + x, ten.y0 + y) = 249;  // COS. 10's "1"
  }
  Glyph(a, ten.x0 + 69, ten.y0 + 5, 0);
  At(a, ten.x0 + 69, ten.y0 + 8) = uint8_t(P(8) + 2);  // the "1"'s anti-alias in the "0" block's columns 0-1
  At(a, ten.x0 + 70, ten.y0 + 8) = uint8_t(P(8) + 2);
  return a;
}

// image 0 of an XPR2 file: one TX2D resource, 512x256 k_8, tiled, texels at data offset 0.
std::vector<uint8_t> Xpr(const std::vector<uint8_t>& linear) {
  const uint32_t hs = 0x1000 - 12, data = 0x20000;
  std::vector<uint8_t> x(12 + hs + data, 0);
  const auto be32 = [&](size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) x[at + i] = uint8_t(v >> (24 - 8 * i));
  };
  std::memcpy(x.data(), "XPR2", 4);
  be32(4, hs);
  be32(8, data);
  be32(12, 1);
  std::memcpy(&x[16], "TX2D", 4);
  be32(20, 36);
  be32(24, 40);
  const uint32_t fc[6] = {0x84000002u, 2u, (255u << 13) | 511u, 0x1400u, 0u, 0x200u};
  for (int w = 0; w < 6; ++w) be32(12 + 36 + 16 + 4 * w, fc[w]);
  const std::vector<uint8_t> tiled = lb::Retile8(linear, 512, 256);
  std::copy(tiled.begin(), tiled.end(), x.begin() + 0x1000);
  return x;
}

// The label a row should show, from the fixture alone: the COS. 10 cell with its number area (62..81) the plate, then
// each digit's glyph columns (kWantInk) copied from its source block to the columns DigitColumns gives, rows 5..19.
std::vector<uint8_t> Expected(const std::vector<uint8_t>& a, uint32_t number, const lb::DigitInk& ink) {
  const lb::Record& ten = lb::kOldLabelRecords[9];
  std::vector<uint8_t> e(103 * 32);
  for (int y = 0; y < 32; ++y) {
    for (int x = 0; x < 103; ++x) {
      e[size_t(y) * 103 + size_t(x)] = (x >= 62 && x <= 81) ? uint8_t(P(y)) : a[size_t(ten.y0 + y) * 512 + size_t(ten.x0 + x)];
    }
  }
  const sw::Columns c = sw::DigitColumns(number, ink);
  for (uint32_t k = 0; k < c.count; ++k) {
    const int d = c.digit[k];
    const int bx = d == 0 ? ten.x0 + 69 : lb::kOldLabelRecords[uint32_t(d) - 1].x0 + 62;
    const int by = (d == 0 ? ten.y0 : lb::kOldLabelRecords[uint32_t(d) - 1].y0) + 5;
    for (int col = ink[uint32_t(d)].first; col <= ink[uint32_t(d)].last; ++col) {
      for (int r = 0; r < 15; ++r) {
        e[size_t(5 + r) * 103 + size_t(c.x[k] + col - ink[uint32_t(d)].first)] = a[size_t(by + r) * 512 + size_t(bx + col)];
      }
    }
  }
  return e;
}

}  // namespace syn

static void TestTiling() {
  const std::vector<uint8_t> atlas = syn::Atlas();
  std::vector<uint8_t> xpr = syn::Xpr(atlas);
  lb::DigitInk ink{};
  CHECK(lb::ComposeDigits(&xpr, &ink) == "");
  // (3) THRESHOLD: 16 levels off the plate is ink (digits 4 and 5, both signs), 15 is not (3 and 6), faint 2-3 never.
  CHECK(ink == syn::kWantInk);
  CHECK(!(ink == syn::kEqualInk));  // the old "differs at all" rule's answer on this fixture (its separating mutant)
  const std::vector<uint8_t> img = lb::Untile8(xpr.data() + 0x1000, 512, 256);
  // (4) the records: the count, every part inside the button cell at its own label rectangle, every glyph strip inside
  // its digit cell; the match table is not this one (204 records).
  CHECK(lb::kLobbyRecords == 254 && lb::kExtendedRecords == 204);
  std::vector<lb::Record> table(lb::kLobbyRecords);
  const std::array<lb::Record, lb::kDigitRecords> digits = lb::DigitRecords(&ink);
  const std::array<lb::Record, lb::kPartRecords> parts = lb::PartRecords(true);
  for (uint32_t k = 0; k < lb::kDigitRecords; ++k) table[lb::kButtonRecord + k] = digits[k];
  for (uint32_t k = 0; k < lb::kPartRecords; ++k) table[lb::kLeftRecord + k] = parts[k];
  int inside = 0, strips = 0;
  for (uint32_t rec = lb::kLeftRecord; rec < lb::kLobbyRecords; ++rec) {
    const std::optional<lb::Part> p = lb::PartOf(rec);
    const lb::Record& t = table[rec];
    inside += p && t.x0 == 1 + p->column && t.y0 == 208 + p->row && t.x1 - t.x0 == p->width && t.y1 - t.y0 == p->height &&
              t.x0 >= 1 && t.x1 <= 1 + 106 && t.y0 >= 208 && t.y1 <= 208 + 32 && t.sheet == 6 && t.image == 0;
  }
  CHECK(inside == 39);
  for (uint32_t d = 0; d < 10; ++d) {
    const lb::Record& t = table[lb::kFirstDigitRecord + d];
    strips += t.x0 == lb::kDigitCells[d][0] + ink[d].first && t.x1 == lb::kDigitCells[d][0] + ink[d].last + 1 &&
              t.y0 == 208 && t.y1 == 223;
  }
  CHECK(strips == 10);
  CHECK(!lb::PartOf(214) && !lb::PartOf(254) && lb::PartOf(215).value_or(lb::Part{}).width == 58 &&
        lb::PartOf(253).value_or(lb::Part{}).width == 35);
  // (1) COVERAGE, (2) PICTURE, (5) SPACING for every number a row can show (and 1000: the bare button).
  int covered = 0, pictured = 0, spaced = 0, numbers = 0;
  for (uint32_t n = 1; n <= 1000; ++n) {
    const sw::Parts row = sw::RowParts(n, ink);
    std::vector<int> count(103 * 32, 0);
    std::vector<uint8_t> pic(103 * 32, 0);
    bool sizes = row.count >= 5;
    for (uint32_t k = 0; k < row.count; ++k) {
      const lb::Part& p = row.part[k];
      if (p.record < lb::kFirstDigitRecord || p.record >= lb::kLobbyRecords) {
        sizes = false;
        continue;
      }
      const lb::Record& t = table[p.record];
      sizes = sizes && t.x1 - t.x0 == p.width && t.y1 - t.y0 == p.height;
      for (int y = 0; y < p.height; ++y) {
        for (int x = 0; x < p.width; ++x) {
          const int lx = p.column + x, ly = p.row + y;
          if (lx < 0 || lx >= 103 || ly < 0 || ly >= 32) continue;
          ++count[size_t(ly) * 103 + size_t(lx)];
          pic[size_t(ly) * 103 + size_t(lx)] = img[size_t(t.y0 + y) * 512 + size_t(t.x0 + x)];
        }
      }
    }
    bool once = sizes;
    for (int c : count) once = once && c == 1;
    covered += once;
    pictured += pic == syn::Expected(atlas, n, syn::kWantInk);
    // Spacing on the composed picture: ink columns (>= 16 off the plate at some band row) in runs, one run per digit,
    // exactly kGap plate columns between runs.
    std::vector<int> run_first, run_last;
    for (int x = 58; x <= 92; ++x) {
      bool on = false;
      for (int y = 5; y <= 19; ++y) on = on || std::abs(int(pic[size_t(y) * 103 + size_t(x)]) - syn::P(y)) >= 16;
      if (on && (run_last.empty() || run_last.back() != x - 1)) {
        run_first.push_back(x);
        run_last.push_back(x);
      } else if (on) {
        run_last.back() = x;
      }
    }
    const uint32_t want = n >= 1000 ? 0u : n >= 100 ? 3u : n >= 10 ? 2u : 1u;
    bool gaps = run_first.size() == want;
    for (size_t k = 1; gaps && k < run_first.size(); ++k) gaps = run_first[k] - run_last[k - 1] - 1 == sw::kGap;
    spaced += gaps;
    ++numbers;
  }
  CHECK(numbers == 1000);
  CHECK(covered == 1000);
  CHECK(pictured == 1000);
  CHECK(spaced == 1000);
  if (covered != 1000 || pictured != 1000 || spaced != 1000) {
    std::printf("  tiling: covered %d, pictured %d, spaced %d of 1000\n", covered, pictured, spaced);
  }
}

// C127: a part's sprite sits at (x + s * column, y + s * (row + height / 2 - 16)), computed from its own column and row;
// at scale 1.0 the game's corners (left = x, right = left + width * scale; top = y - height * scale / 2, bottom = top +
// height * scale: Task 13 Q1, report Q1) of neighbouring parts meet at the same float. At 0.8 the gap between them is
// measured and bounded (report: the game's right edge is left + width, so a bit-identical meeting is not promised by
// positions computed from columns).
static void TestPartPositions() {
  int placed = 0, rows = 0, meet1 = 0, edges1 = 0, meet8 = 0, edges8 = 0;
  float worst8 = 0.0f;
  for (uint32_t n = 1; n <= 1000; ++n) {
    const sw::Parts parts = sw::RowParts(n, kInk);
    for (float x : {75.0f, 650.0f, 1123.0f}) {
      for (float y : {131.0f, 481.0f}) {
        for (float s : {1.0f, 0.8f}) {
          const sw::Row row = sw::PlaceRow(n - 1, x, y, s, s, &kInk);
          bool ok = row.count == parts.count && parts.count >= 5;
          struct Box {
            float l, r, t, b;
          };
          std::vector<Box> boxes;
          for (uint32_t k = 0; ok && k < row.count; ++k) {
            const lb::Part& p = parts.part[k];
            const float cx = x + s * float(p.column);
            const float cy = y + s * (float(p.row) + float(p.height) / 2.0f - 16.0f);
            ok = row.sprites[k] == (sw::Sprite{0x60000u | p.record, cx, cy});
            const float w = float(p.width) * s, h = float(p.height) * s;
            const float top = cy - 0.5f * h;
            boxes.push_back({cx, cx + w, top, top + h});
          }
          placed += ok;
          ++rows;
          // Neighbours: LEFT | band parts | RIGHT left to right (the band's parts in order), TOP / band / BOTTOM.
          for (uint32_t k = 0; ok && k + 1 < row.count; ++k) {
            const lb::Part& a = parts.part[k];
            for (uint32_t j = 0; j < row.count; ++j) {
              const lb::Part& b = parts.part[j];
              const bool right_of = b.column == a.column + a.width && b.row < a.row + a.height && a.row < b.row + b.height;
              const bool below = b.row == a.row + a.height && b.column < a.column + a.width && a.column < b.column + b.width;
              if (!right_of && !below) continue;
              const float gap = right_of ? boxes[j].l - boxes[k].r : boxes[j].t - boxes[k].b;
              if (s == 1.0f) {
                ++edges1;
                meet1 += gap == 0.0f;
              } else {
                ++edges8;
                meet8 += gap == 0.0f;
                worst8 = std::max(worst8, std::fabs(gap));
              }
            }
          }
        }
      }
    }
  }
  CHECK(placed == rows);
  CHECK(edges1 > 0 && meet1 == edges1);
  CHECK(edges8 == edges1 && worst8 < 1.0f / 1024.0f);
  std::printf("part positions: %d rows; scale 1.0: %d of %d neighbour edges meet exactly; scale 0.8: %d of %d, worst gap "
              "%.3g px\n",
              rows, meet1, edges1, meet8, edges8, double(worst8));
}

// The compositor's table (Task 14 fix 1, C129; Task 13's preview before it), anchor (0, 0), for kInk (the game's art):
// "R record x0 y0 x1 y1" for records 204..253 as DigitRecords / PartRecords make them, then "S number scale record x y"
// per sprite in draw order for numbers 1..255 and 999 at scales 1.0 and 0.8.
static void WriteTable(const char* path) {
  FILE* f = std::fopen(path, "w");
  if (!f) {
    std::printf("cannot write %s\n", path);
    ++g_failures;
    return;
  }
  const std::array<lb::Record, lb::kDigitRecords> digits = lb::DigitRecords(&kInk);
  const std::array<lb::Record, lb::kPartRecords> parts = lb::PartRecords(true);
  for (uint32_t k = 0; k < lb::kDigitRecords + lb::kPartRecords; ++k) {
    const lb::Record& r = k < lb::kDigitRecords ? digits[k] : parts[k - lb::kDigitRecords];
    std::fprintf(f, "R %u %d %d %d %d\n", lb::kButtonRecord + k, r.x0, r.y0, r.x1, r.y1);
  }
  std::vector<uint32_t> numbers;
  for (uint32_t n = 1; n <= 255; ++n) numbers.push_back(n);
  numbers.push_back(999);
  for (uint32_t number : numbers) {
    for (float s : {1.0f, 0.8f}) {
      const sw::Row r = sw::PlaceRow(number - 1, 0.0f, 0.0f, s, s, &kInk);
      for (uint32_t k = 0; k < r.count; ++k) {
        std::fprintf(f, "S %u %.1f %u %.9g %.9g\n", number, s, r.sprites[k].id & 0xFFFF, r.sprites[k].x, r.sprites[k].y);
      }
    }
  }
  std::fclose(f);
  std::printf("sprite table written to %s\n", path);
}

// ---- The DOA2U second list (DOA2U phase 2 plan Task 8, rulings Q8.1 / Q8.5): ListWindow and RowSprites.

static bool SameRow(const sw::Row& a, const sw::Row& b) {
  if (a.count != b.count) return false;
  for (uint32_t k = 0; k < a.count; ++k) {
    if (!(a.sprites[k] == b.sprites[k])) return false;
  }
  return true;
}

static void TestSecondList() {
  std::printf("group second_list_rows_count\n");  // open: R rows from 0, the highlight on the list's cursor
  {
    const sw::ListView v = sw::ListWindow(true, 2, 4, 0, 40, 60, 30);
    CHECK(v.row_is_list && v.first == 0 && v.end == 4 && v.highlight == 2);  // the costume window gives 30 .. 43, 40
    CHECK(v.costume_previous == 30 && v.list_previous == 0);
    const sw::ListView c = sw::ListWindow(false, 2, 4, 0, 40, 60, 30);  // closed: the costume window as before
    CHECK(!c.row_is_list && c.first == 30 && c.end == 43 && c.highlight == 40);
    CHECK(c.costume_previous == 30 && c.list_previous == 0);
    const sw::ListView r14 = sw::ListWindow(true, 0, 14, 0, 3, 5, 0);  // 14 rows: a window of 13 (kRows)
    CHECK(r14.row_is_list && r14.first == 0 && r14.end == 13 && r14.highlight == 0);
    const sw::ListView r16 = sw::ListWindow(true, 0, 16, 0, 3, 5, 0);  // 16 rows (kMaxRows): a window of 13
    CHECK(r16.row_is_list && r16.first == 0 && r16.end == 13 && r16.highlight == 0);
  }
  std::printf("group second_list_wraps_window\n");  // R 14: the window follows a wrap both ways
  {
    const sw::ListView a = sw::ListWindow(true, 13, 14, 0, 3, 5, 0);  // up from 0 to R - 1
    CHECK(a.first == 1 && a.end == 14 && a.highlight == 13 && a.list_previous == 1);
    const sw::ListView b = sw::ListWindow(true, 0, 14, a.list_previous, 3, 5, 0);  // down from R - 1 to 0
    CHECK(b.first == 0 && b.end == 13 && b.highlight == 0 && b.list_previous == 0);
  }
  std::printf("group b_returns_cursor_unchanged\n");  // S1: open, moves, B: the costume window where it was (30)
  {
    uint32_t cp = 30, lp = 0;
    const sw::ListView before = sw::ListWindow(false, 0, 14, lp, 40, 60, cp);
    CHECK(before.first == 30 && before.highlight == 40);
    cp = before.costume_previous;
    lp = before.list_previous;
    for (uint32_t cursor : {0u, 13u, 12u}) {  // the list's window moves to first 1
      const sw::ListView v = sw::ListWindow(true, cursor, 14, lp, 40, 60, cp);
      CHECK(v.row_is_list && v.costume_previous == 30);
      cp = v.costume_previous;
      lp = v.list_previous;
    }
    CHECK(lp == 1);
    const sw::ListView after = sw::ListWindow(false, 12, 14, lp, 40, 60, cp);  // B: a shared previous gives 28
    CHECK(!after.row_is_list && after.first == 30 && after.end == 43 && after.highlight == 40);
    CHECK(after.list_previous == 1);
  }
  std::printf("group second_list_row_is_place_row\n");  // Q8.1 route 2: row r is drawn as costume r (COS. r+1)
  {
    for (uint32_t r : {0u, 3u, 15u}) {
      for (float s : {1.0f, 0.8f}) {
        CHECK(SameRow(sw::RowSprites(r, sw::Mode::kButtonDigits, 75.0f, 156.0f, s, s, &kInk),
                      sw::PlaceRow(r, 75.0f, 156.0f, s, s, &kInk)));
        CHECK(SameRow(sw::RowSprites(r, sw::Mode::kBlankCell, 75.0f, 156.0f, s, s, &kInk),
                      sw::PlaceRow(r, 75.0f, 156.0f, s, s, nullptr)));
      }
      const sw::Row g = sw::RowSprites(r, sw::Mode::kGameIds, 650.0f, 181.0f, 1.0f, 1.0f, &kInk);
      CHECK(g.count == 1 && g.sprites[0] == (sw::Sprite{*sw::GameId(r), 650.0f, 181.0f}));
    }
    CHECK(sw::RowSprites(74, sw::Mode::kGameIds, 0.0f, 0.0f, 1.0f, 1.0f, nullptr).count == 0);  // past sheet 6's table
    CHECK(!SameRow(sw::PlaceRow(3, 75.0f, 156.0f, 1.0f, 1.0f, &kInk), sw::PlaceRow(4, 75.0f, 156.0f, 1.0f, 1.0f, &kInk)));
  }
}

static void TestRandomRow() {
  std::printf("group random_row\n");
  // Enabled & list closed: true only on the last row when count >= 2.
  CHECK(!sw::IsRandomRow(true, false, 0, 0));
  CHECK(!sw::IsRandomRow(true, false, 0, 1));
  CHECK(!sw::IsRandomRow(true, false, 0, 2));
  CHECK(sw::IsRandomRow(true, false, 1, 2));
  CHECK(!sw::IsRandomRow(true, false, 3, 5));
  CHECK(sw::IsRandomRow(true, false, 4, 5));
  CHECK(!sw::IsRandomRow(true, false, 23, 25));
  CHECK(sw::IsRandomRow(true, false, 24, 25));
  CHECK(sw::IsRandomRow(true, false, 254, 255));
  CHECK(!sw::IsRandomRow(true, false, 255, 255));

  // DOA2U second list open: NEVER true (last hairstyle row must stay COS. R).
  CHECK(!sw::IsRandomRow(true, true, 1, 2));
  CHECK(!sw::IsRandomRow(true, true, 3, 4));
  CHECK(!sw::IsRandomRow(true, true, 15, 16));

  // Feature disabled (legacy 0.3.8 sessions): NEVER true.
  CHECK(!sw::IsRandomRow(false, false, 1, 2));
  CHECK(!sw::IsRandomRow(false, false, 4, 5));
  CHECK(!sw::IsRandomRow(false, false, 24, 25));

  // Scrolling ListWindow to cursor = count - 1 puts RANDOM at the bottom of the 13-row window.
  {
    const uint32_t count = 25;
    const sw::ListView v = sw::ListWindow(false, count - 1, 0, 0, count - 1, count, 0);
    CHECK(!v.row_is_list);
    CHECK(v.first == 12 && v.end == 25 && v.highlight == 24);
    CHECK(!sw::IsRandomRow(true, v.row_is_list, v.first, count));
    CHECK(sw::IsRandomRow(true, v.row_is_list, v.end - 1, count));
    CHECK(sw::IsRandomRow(true, v.row_is_list, v.highlight, count));
  }

  // PlaceRandomText centers inside the visible button face (cols 3..93, above bottom drop shadow) and scales cleanly.
  {
    const sw::RandomTextAnchor on = sw::PlaceRandomText(75.0f, 131.0f, 1.0f, 1.0f, 1.0f, 255);
    const sw::RandomTextAnchor off = sw::PlaceRandomText(75.0f, 131.0f, 1.0f, 1.0f, 0.8f, 127);
    CHECK(Near(on.cx, 75.0f + sw::kRandomPlateCenterX));
    CHECK(Near(on.cy, 131.0f + sw::kRandomTextOffsetY));
    CHECK(on.scale > 0.0f);
    CHECK(on.alpha == 255);
    CHECK(Near(off.cx, 75.0f + sw::kRandomPlateCenterX * 0.8f));
    CHECK(Near(off.cy, 131.0f + sw::kRandomTextOffsetY * 0.8f));
    CHECK(Near(off.scale, on.scale * 0.8f));
    CHECK(off.alpha == 127);
    // Position-block scale sx / sy propagates cleanly.
    const sw::RandomTextAnchor scaled = sw::PlaceRandomText(100.0f, 200.0f, 0.5f, 2.0f, 1.0f, 255);
    CHECK(Near(scaled.cx, 100.0f + sw::kRandomPlateCenterX * 0.5f));
    CHECK(Near(scaled.cy, 200.0f + sw::kRandomTextOffsetY * 2.0f));
    CHECK(Near(scaled.scale, on.scale * 2.0f));
  }
}

static void TestSelectWindowRandomSlotFlag() {
  std::printf("group select_window_random_slot_flag\n");
  for (uint32_t count : {2u, 13u, 14u, 25u, 255u}) {
    // random_slot == false (Direct-IP match/record/replay): last row is NEVER treated as RANDOM.
    CHECK(!sw::IsRandomRow(false, false, count - 1u, count));
    CHECK(!sw::IsRandomRow(false, true, count - 1u, count));
    // random_slot == true (lobby/offline): last row IS RANDOM when second list is closed, never when open.
    CHECK(sw::IsRandomRow(true, false, count - 1u, count));
    CHECK(!sw::IsRandomRow(true, true, count - 1u, count));
  }
}

int main() {
  TestSecondList();
  TestRandomRow();
  TestSelectWindowRandomSlotFlag();
  TestWalks();
  TestFirstEdges();
  TestEnd();
  TestGameId();
  TestModeText();
  TestColumns();
  TestPlaceRow();
  TestTiling();
  TestPartPositions();
  if (const char* table = std::getenv("DOA4_SELECT_WINDOW_TABLE")) WriteTable(table);
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
