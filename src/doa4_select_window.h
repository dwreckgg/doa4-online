// doa4_select_window.h
// The costume-select list as a window of rows (costume limit plan Task 13; design section 7).
//
// The game's list drawer sub_82528190 draws costume i (0 .. count-1) at y = 131 + 25 * i as sprite 0x6007B + i, so past
// 17 rows it runs off the screen and past 74 costumes it asks for records past sheet 6's table. A lobby draws the list
// with our copy of that drawer (doa4_select_drawer.cpp) instead: kRows rows, costumes first .. first + kRows - 1 at row
// positions 0 .. kRows - 1, each row the blank "COS." button with the digits of costume + 1 (records 204-253,
// doa4_suits_labels.h; Task 14 fix 1: the row's label tiled by parts, RowParts below). This file holds the pure parts:
// which costume comes first, which sprites a row is made of and where they go. No rex includes, so host tests build it.
//
// Where a sprite lands (sub_823BB470 and what it calls, answer Q1 of the task report): the drawer writes the row's x and
// y into the position block 0x8309A2A8 (+0, +4) and the sprite id, scale and alpha into its draw struct. With the
// list's draw flags (byte 21 = 0x10) the sprite's LEFT edge is at x and its vertical CENTRE at y, and its width and
// height are the record's times the scale (the draw struct's scale times the position block's +24 / +28). A sprite
// whose top-left sits (dx, dy) texels inside the button at scale 1 therefore has its own anchor at
//   x + sx * dx,   y + sy * (dy + its height / 2 - the button's height / 2)
// which is the scale-1 row scaled about the button's anchor (x, y).

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include "doa4_suits_labels.h"

namespace doa4::select_window {

// 13 rows: y = 131 + 25 * row, row 0..12, the last row at 431. The design's 15 (last row at 481) drew rows 14 and 15
// below the character preview's frame onto the portrait strip; row 13's button still ends inside the frame.
inline constexpr uint32_t kRows = 13;
inline constexpr int kFirstY = 131;
inline constexpr int kRowStep = 25;

// The first costume drawn, given the cursor (the select struct's +44), the count and the first drawn last frame. The
// cursor's row stays inside the window; the list moves by one row when the cursor would leave it; a wrap jumps to the
// end it wrapped to (it is a move of more than one row). A count up to kRows gives 0; count 0 gives 0 (no rows). A
// previous_first past the end (the count shrank) is pulled back to count - kRows; a cursor past the count is taken
// as the last costume (ruling C111).
uint32_t First(uint32_t cursor, uint32_t count, uint32_t previous_first);
// One past the last costume drawn: min(first + kRows, count).
uint32_t End(uint32_t first, uint32_t count);

// What a row is made of in this process (ruling C112).
enum class Mode {
  kGameIds,       // no lobby table: the game's own label id 0x6007B + costume while 123 + costume < 197, else nothing
  kBlankCell,     // the lobby table without the digit art: the button record alone (it shows the blank cell)
  kButtonDigits,  // the lobby table with the digit art: the button and the digits of costume + 1
};
// The start-up line's text for a mode: "a 13-row window, rows = the button + digits" and the like.
std::string ModeText(Mode mode);

// The game's own sprite for `costume` (kGameIds): 0x6007B + costume while that record lies inside sheet 6's own table
// (123 + costume < 197, so up to costume 73 = COS. 74); nothing past it.
std::optional<uint32_t> GameId(uint32_t costume);

// ---- The row layout (ruling C113), in texel columns of the button (its record's column 0 = the row's x).
//
// Measured on the game's art (task report, Q5 and P4): COS. 10's "COS." text ends at column 57 (COS. 1-9's at 59), its
// "1" has its ink at columns 63-70 and its "0" at 71-80; columns 58-92 of the button are its plain background (every
// row equal to column 85). Single digits in COS. 1-9 sit in the block at column 62, three columns after their text:
// here the text ends two columns earlier, so the first digit's block is at kPenX = 60 (the "1" then has its ink at
// 63, as in COS. 10). Each further digit's sprite starts kGap columns after the previous one's last ink column (COS.
// 10's "1" ends at 69 and its "0" starts at 71). A row whose last ink column would pass kPlainLast moves left by the
// excess, never left of kPlainFirst.
inline constexpr int kPenX = 60;
inline constexpr int kGap = 1;
inline constexpr int kPlainFirst = labels::kBandFirst;  // 58
inline constexpr int kPlainLast = labels::kBandLast;    // 92
inline constexpr int kButtonHeight = labels::kLabelHeight;  // COS. 10's record height, the button's

struct Columns {
  std::array<int, 3> digit{};  // the digits shown, left to right
  std::array<int, 3> x{};      // each digit sprite's first column in the button (its record starts at its glyph)
  uint32_t count = 0;          // 0 for a number above 999
};
// Where the digits of `number` go, for digit glyphs labels::GlyphOf(ink, d).
Columns DigitColumns(uint32_t number, const labels::DigitInk& ink);

// ---- The row's tiling (Task 14 fix 1, rulings C122 / C127): with the digit art a row is drawn as parts that tile its
// 103x32 label, so no texel is drawn twice (at alpha 127 a plate texel drawn twice read lighter: the white box). The
// parts (labels::Part): LEFT, TOP, BOTTOM, then the middle band (columns 58..92, rows 5..19) left to right: a plate
// filler before each digit's glyph strip where there is room, the strips at DigitColumns, a filler after the last one
// up to column 92; then RIGHT. A number with no digits (above 999) has one filler of 35 for the whole band.
inline constexpr uint32_t kMaxParts = 11;  // 4 + at most 3 strips and 4 fillers
struct Parts {
  std::array<labels::Part, kMaxParts> part{};
  uint32_t count = 0;
};
// The parts of the label that shows `number`, for digit glyphs labels::GlyphOf(ink, d).
Parts RowParts(uint32_t number, const labels::DigitInk& ink);

struct Sprite {
  uint32_t id = 0;  // (6 << 16) | record
  float x = 0, y = 0;
  bool operator==(const Sprite&) const = default;
};
struct Row {
  std::array<Sprite, kMaxParts> sprites{};  // drawn in this order (RowParts' order with the digit art)
  uint32_t count = 0;
};
// The row of costume `costume` (it shows costume + 1) with its anchor at (x, y) and scale (sx, sy). With `ink` (the
// digit art composed): one sprite per part of RowParts(costume + 1, *ink), a part at label column c and rows r..r+h-1
// at (x + sx * c, y + sy * (r + h / 2 - 16)), each computed from the label's own column and row, never by adding
// widths. Without `ink` the button record 204 alone at (x, y) (it shows the blank cell).
Row PlaceRow(uint32_t costume, float x, float y, float sx, float sy, const labels::DigitInk* ink);

// ---- The DOA2U second list (DOA2U phase 2 plan Task 8, rulings Q8.1 / Q8.5): while a player's list of R parts rows is
// open, the drawer draws the list's R rows in the costume list's window instead of the costume rows.
//
// The row of index r as the drawer draws it in `mode` (the list's rows are numbered like costumes, route 2: row r reads
// "COS. r+1"): kButtonDigits: PlaceRow(r, ..., ink); kBlankCell: PlaceRow(r, ..., nullptr); kGameIds: GameId(r) alone at
// (x, y), or no sprite past it.
Row RowSprites(uint32_t row, Mode mode, float x, float y, float sx, float sy, const labels::DigitInk* ink);

// What one drawer call draws. Open (a list of R > 0 rows): the rows first .. end - 1 of the list, the highlight (alpha
// 255, scale 1.0) on list_cursor, the list's previous_first updated; the costume window's previous_first is neither read
// nor changed (so after B the costume list shows the window it showed before the open). Closed: the costume window as
// before Task 8 (First / End over count with costume_previous; highlight = costume_cursor) and the list's previous kept.
struct ListView {
  uint32_t first = 0, end = 0;
  uint32_t highlight = 0;          // the row index drawn at alpha 255 / scale 1.0
  bool row_is_list = false;        // the rows are the list's (the drawer then sets the highlight itself)
  uint32_t costume_previous = 0;   // the next call's costume previous_first
  uint32_t list_previous = 0;      // the next call's list previous_first
};
ListView ListWindow(bool open, uint32_t list_cursor, uint32_t R, uint32_t list_previous, uint32_t costume_cursor,
                    uint32_t count, uint32_t costume_previous);

}  // namespace doa4::select_window
