// doa4_select_window.cpp: see doa4_select_window.h.

#include "doa4_select_window.h"

#include <algorithm>

namespace doa4::select_window {

namespace {
constexpr uint32_t kSpriteSheet = labels::kSheet << 16;
constexpr uint32_t kGameIdBase = kSpriteSheet | labels::kFirstOldLabel;  // 0x6007B: COS. 1
constexpr uint32_t kGameIds = labels::kRecords - labels::kFirstOldLabel;  // 74: records 123..196
}  // namespace

uint32_t First(uint32_t cursor, uint32_t count, uint32_t previous_first) {
  if (count <= kRows) return 0;
  const uint32_t c = std::min(cursor, count - 1);
  const uint32_t f = std::min(previous_first, count - kRows);
  if (c < f) return c;                  // above the window: the cursor's row becomes the top one
  if (c >= f + kRows) return c - (kRows - 1);  // below it: the cursor's row becomes the bottom one
  return f;
}

uint32_t End(uint32_t first, uint32_t count) { return std::min(first + kRows, count); }

std::string ModeText(Mode mode) {
  switch (mode) {
    case Mode::kButtonDigits:
      return "a 15-row window, rows = the button + digits";
    case Mode::kBlankCell:
      return "a 15-row window, rows = the blank cell";
    case Mode::kGameIds:
      break;
  }
  return "a 15-row window, rows = the game's labels up to COS. 74";
}

// The ids come from a table, not from kGameIdBase + costume: clang 18 at -O1 and above merges the range check and that
// sum into one 64-bit add over the whole optional, so a costume near 0xFFFFFFFF carried into the has-value byte and came
// back "set" (select_window host test, GameId(0xFFFFFFFF)). A table read cannot be done before the check.
constexpr std::array<uint32_t, kGameIds> kGameIdTable = [] {
  std::array<uint32_t, kGameIds> ids{};
  for (uint32_t i = 0; i < kGameIds; ++i) ids[i] = kGameIdBase + i;
  return ids;
}();

std::optional<uint32_t> GameId(uint32_t costume) {
  if (costume >= kGameIdTable.size()) return std::nullopt;
  return kGameIdTable[costume];
}

Columns DigitColumns(uint32_t number, const labels::DigitInk& ink) {
  Columns out;
  const std::array<int, 3> places = labels::DigitsOf(number);
  std::array<labels::Glyph, 3> glyphs{};
  for (int place : places) {
    if (place < 0) continue;
    out.digit[out.count] = place;
    glyphs[out.count] = labels::GlyphOf(ink, uint32_t(place));
    ++out.count;
  }
  if (out.count == 0) return out;
  int x = kPenX + glyphs[0].first;
  for (uint32_t k = 0; k < out.count; ++k) {
    out.x[k] = x;
    x += glyphs[k].last - glyphs[k].first + 1 + kGap;
  }
  const int last = x - 1 - kGap;  // the last ink column
  const int shift = std::min(std::max(last - kPlainLast, 0), std::max(out.x[0] - kPlainFirst, 0));
  for (uint32_t k = 0; k < out.count; ++k) out.x[k] -= shift;
  return out;
}

Parts RowParts(uint32_t number, const labels::DigitInk& ink) {
  Parts out;
  const auto add = [&](const labels::Part& p) { out.part[out.count++] = p; };
  const auto fixed = [](uint32_t record) { return *labels::PartOf(record); };
  const int band_rows = labels::kBottomRow - labels::kDigitY;
  // A plate filler over band columns [from, to): one record of that width, placed at `from`.
  const auto filler = [&](int from, int to) {
    if (to > from) add({labels::kFirstFillerRecord + uint32_t(to - from - 1), from, labels::kDigitY, to - from, band_rows});
  };
  add(fixed(labels::kLeftRecord));
  add(fixed(labels::kTopRecord));
  add(fixed(labels::kBottomRecord));
  const Columns columns = DigitColumns(number, ink);
  int pen = kPlainFirst;  // the first band column not yet covered
  for (uint32_t k = 0; k < columns.count; ++k) {
    const labels::Glyph g = labels::GlyphOf(ink, uint32_t(columns.digit[k]));
    filler(pen, columns.x[k]);
    const int width = g.last - g.first + 1;
    add({labels::kFirstDigitRecord + uint32_t(columns.digit[k]), columns.x[k], labels::kDigitY, width, band_rows});
    pen = columns.x[k] + width;
  }
  filler(pen, kPlainLast + 1);
  add(fixed(labels::kRightRecord));
  return out;
}

Row PlaceRow(uint32_t costume, float x, float y, float sx, float sy, const labels::DigitInk* ink) {
  Row row;
  if (!ink) {
    row.sprites[0] = {kSpriteSheet | labels::kButtonRecord, x, y};
    row.count = 1;
    return row;
  }
  // Each part from the label's own column and rows: its left edge at x + sx * column, its vertical centre (the draw's
  // anchor, Task 13 Q1) at y + sy * (row + height / 2 - the button's height / 2).
  const Parts parts = RowParts(costume + 1, *ink);
  for (uint32_t k = 0; k < parts.count; ++k) {
    const labels::Part& p = parts.part[k];
    const float dy = float(p.row) + float(p.height) / 2.0f - float(kButtonHeight) / 2.0f;
    row.sprites[row.count++] = {kSpriteSheet | p.record, x + sx * float(p.column), y + sy * dy};
  }
  return row;
}

Row RowSprites(uint32_t row, Mode mode, float x, float y, float sx, float sy, const labels::DigitInk* ink) {
  switch (mode) {
    case Mode::kButtonDigits:
      return PlaceRow(row, x, y, sx, sy, ink);
    case Mode::kBlankCell:
      return PlaceRow(row, x, y, sx, sy, nullptr);
    case Mode::kGameIds:
      break;
  }
  Row out;
  if (const std::optional<uint32_t> id = GameId(row)) {
    out.sprites[0] = {*id, x, y};
    out.count = 1;
  }
  return out;
}

ListView ListWindow(bool open, uint32_t list_cursor, uint32_t R, uint32_t list_previous, uint32_t costume_cursor,
                    uint32_t count, uint32_t costume_previous) {
  ListView v;
  if (open && R > 0) {
    v.first = First(list_cursor, R, list_previous);
    v.end = End(v.first, R);
    v.highlight = list_cursor;
    v.row_is_list = true;
    v.costume_previous = costume_previous;
    v.list_previous = v.first;
    return v;
  }
  v.first = First(costume_cursor, count, costume_previous);
  v.end = End(v.first, count);
  v.highlight = costume_cursor;
  v.costume_previous = v.first;
  v.list_previous = list_previous;
  return v;
}

}  // namespace doa4::select_window
