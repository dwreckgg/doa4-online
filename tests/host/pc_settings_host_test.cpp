// Host test for PC SETTINGS as a category row of the game's OPTIONS screen (src/doa4_pc_settings.h). Built and run by
// run_pc_settings_test.bat (and the POSIX runner).
//
// The contract, over a synthetic guest (page 8's drawers and widget and sheet 14's table as default.xex Rev1 holds them):
// - CheckGuest accepts that guest and refuses drawers already on page 7, other page-8 drawers, another widget, another
//   sheet-14 table or another category record;
// - Install writes every text once (UTF-16BE), page 7's widget (page 8's with the page word 7) and drawers (page 8's),
//   and sheet 14's table copied with the label's two records after it (the pointer word moved to it);
// - the category rows' sprites: row 6 is the label (glowing or not), row 7 the game's row 6, the rest unchanged; the
//   row's help in each language (255: the game's, English before a profile);
// - the first list: the pages' names then the "more" row, no values; A enters a page (cursor 0), A on "more" runs it,
//   B goes back to OPTIONS' category list;
// - a page: its rows' labels, a value for each row with choices ((row << 8) | choice, its text), a change calls set once
//   and is shown at once; B goes back to the first list on that page's row;
// - DrawsPage7 follows the page word and the drawn page, never page 8.
// With DOA4_PC_SETTINGS_REAL=<the game's spr.afs>: BuildArtFrom composes entry 34 (the label in images 4 and 9, nothing
// else changed); DOA4_PC_SETTINGS_DUMP=<file> also writes the composed entry.

#include "../../src/doa4_pc_settings.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <unordered_map>

#include "../../src/doa4_xpr_paletted.h"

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

namespace ps = doa4::pc_settings;

namespace {

struct Guest {
  std::unordered_map<uint32_t, uint8_t> bytes;
  doa4::GuestBytes View() {
    return doa4::GuestBytes{[this](uint32_t a) {
                              auto it = bytes.find(a);
                              return it == bytes.end() ? uint8_t(0) : it->second;
                            },
                            [this](uint32_t a, uint8_t v) { bytes[a] = v; }};
  }
  void Put32(uint32_t a, uint32_t v) {
    for (int i = 0; i < 4; ++i) bytes[a + i] = uint8_t(v >> (24 - 8 * i));
  }
  uint32_t Get32(uint32_t a) {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v = v << 8 | bytes[a + i];
    return v;
  }
  uint32_t Get16(uint32_t a) { return uint32_t(bytes[a]) << 8 | bytes[a + 1]; }
  std::u16string Text(uint32_t a) {
    std::u16string s;
    for (uint32_t c; (c = Get16(a)) != 0; a += 2) s.push_back(char16_t(c));
    return s;
  }
};

void MakeGame(Guest* g) {
  const uint32_t d[5] = {ps::kPage8Enter, ps::kPage8Enter, ps::kPage8Draw, ps::kPage8Draw, ps::kPage8Draw};
  for (uint32_t k = 0; k < 5; ++k) g->Put32(ps::kDrawers + 20 * 8 + 4 * k, d[k]);
  g->Put32(ps::kPage8Widget, 8);
  g->Put32(ps::kPage8Widget + 4, 0);
  g->Put32(ps::kPage8Widget + 8, 0x0106005D);
  g->Put32(ps::kPage8Widget + 12, 0x001A0000);
  g->Put32(ps::kPage8Widget + 16, 5);
  g->Put32(ps::kSheetPointers + 4 * ps::kOptionsSheet, ps::kOptionsTable);
  // Sheet 14's records as default.xex holds them: the label rows (y 46 * k) of images 4-13, then others.
  for (uint32_t i = 0; i < ps::kOptionsRecords; ++i) {
    uint16_t r[6] = {uint16_t(i), 0, 0, 0, 14, 0};
    if (i >= 0x0f && i < 0x55) {
      const uint32_t k = (i - 0x0f) % 7, group = (i - 0x0f) / 7;
      const uint16_t images[10] = {4, 9, 8, 13, 7, 12, 6, 11, 5, 10};
      r[0] = 197;
      r[1] = uint16_t(46 * k);
      r[2] = 512;
      r[3] = uint16_t(46 * k + 46);
      r[5] = images[group];
    }
    for (int w = 0; w < 6; ++w) {
      g->bytes[ps::kOptionsTable + 12 * i + 2 * w] = uint8_t(r[w] >> 8);
      g->bytes[ps::kOptionsTable + 12 * i + 2 * w + 1] = uint8_t(r[w]);
    }
  }
}

uint32_t Record16(Guest& g, uint32_t table, uint32_t index, uint32_t word) { return g.Get16(table + 12 * index + 2 * word); }

}  // namespace

int main() {
  int set_a = -1, set_b = -1, acted = 0, more = 0;
  int a_now = 1;
  std::vector<ps::Page> pages;
  {
    ps::Page p{"Display", "Display help.", {}};
    ps::Row a;
    a.label = "VSync";
    a.choices = {"Off", "On"};
    a.help = "Tearing.";
    a.get = [&] { return a_now; };
    a.set = [&](int v) { set_a = v; };
    p.rows.push_back(a);
    ps::Row action;
    action.label = "Reset";
    action.help = "Resets.";
    action.act = [&] { ++acted; };
    p.rows.push_back(action);
    ps::Row b;
    b.label = "Volume";
    b.choices = {"0%", "50%", "100%"};
    b.get = [] { return 7; };  // out of range: clamped
    b.set = [&](int v) { set_b = v; };
    p.rows.push_back(b);
    pages.push_back(p);
  }
  pages.push_back(ps::Page{"Audio", "Audio help.", {}});
  ps::SetPages(pages);
  ps::Row m;
  m.label = "More Settings";
  m.help = "Esc menu.";
  m.act = [&] { ++more; };
  ps::SetMoreRow(m);

  {  // CheckGuest
    Guest g;
    CHECK(!ps::CheckGuest(g.View()).empty());  // no page 8
    MakeGame(&g);
    CHECK(ps::CheckGuest(g.View()).empty());
    Guest h = g;
    h.Put32(ps::kDrawers + 20 * 7 + 8, 1);
    CHECK(!ps::CheckGuest(h.View()).empty());
    h = g;
    h.Put32(ps::kPage8Widget, 9);
    CHECK(!ps::CheckGuest(h.View()).empty());
    h = g;
    h.Put32(ps::kSheetPointers + 4 * ps::kOptionsSheet, 0x40000000);
    CHECK(!ps::CheckGuest(h.View()).empty());
    h = g;
    h.bytes[ps::kOptionsTable + 12 * 0x1d + 11] = 7;  // PARAMETRES in another image
    CHECK(!ps::CheckGuest(h.View()).empty());
  }

  {  // the category rows' sprites
    CHECK(ps::RowSprite(0xE000F, 0, false) == 0xE000F && ps::RowSprite(0xE000F, 5, false) == 0xE0014);
    CHECK(ps::RowSprite(0xE000F, 6, false) == ps::kPcLabel && ps::RowSprite(0xE0016, 6, true) == ps::kPcGlow);
    CHECK(ps::RowSprite(0xE000F, 7, false) == 0xE0015 && ps::RowSprite(0xE0024, 7, true) == 0xE002A);
    CHECK(ps::kLabelY + ps::kLabelStep * (ps::kRows - 1) < ps::kLabelY + ps::kLabelStep * ps::kRows);
    CHECK(ps::RowHelpText(1) == u"Display, graphics, audio and game settings for this PC." && ps::RowHelpText(9) == ps::RowHelpText(1));
  }

  Guest g;
  MakeGame(&g);
  uint32_t next = 0x40000000;
  const auto alloc = [&](uint32_t size) {
    const uint32_t at = next;
    next += (size + 15) & ~15u;
    return at;
  };
  CHECK(!ps::Installed() && ps::Values() == 0);
  CHECK(ps::Install(g.View(), alloc).empty());
  CHECK(ps::Installed());
  CHECK(!ps::Install(g.View(), alloc).empty());  // once only
  for (uint32_t k = 0; k < 5; ++k) CHECK(g.Get32(ps::kDrawers + 20 * 7 + 4 * k) == g.Get32(ps::kDrawers + 20 * 8 + 4 * k));
  CHECK(g.Get32(ps::Widget()) == 7 && g.Get32(ps::Widget() + 8) == 0x0106005D && g.Get32(ps::Widget() + 16) == 0);
  {  // sheet 14's table, the row's help
    const uint32_t table = g.Get32(ps::kSheetPointers + 4 * ps::kOptionsSheet);
    CHECK(table != ps::kOptionsTable);
    bool same = true;
    for (uint32_t i = 0; i < ps::kOptionsRecords * 12; ++i) same = same && g.bytes[table + i] == g.bytes[ps::kOptionsTable + i];
    CHECK(same);
    const uint32_t label[6] = {197, 322, 512, 368, 14, 4}, glow[6] = {197, 322, 512, 368, 14, 9};
    for (uint32_t w = 0; w < 6; ++w) {
      CHECK(Record16(g, table, ps::kPcLabel & 0xFFFF, w) == label[w]);
      CHECK(Record16(g, table, ps::kPcGlow & 0xFFFF, w) == glow[w]);
    }
    CHECK(g.Text(ps::RowHelpString(g.View(), 255)) == ps::RowHelpText(1));  // no profile yet: English
    g.Put32(0x83035CC8, 1);
    g.bytes[0x82FCC7AF] = 2;
    CHECK(g.Text(ps::RowHelpString(g.View(), 255)) == ps::RowHelpText(2));
    CHECK(g.Text(ps::RowHelpString(g.View(), 7)) == ps::RowHelpText(7));
  }

  {  // the category list
    CHECK(ps::Shown() == -1);
    CHECK(ps::RowCount() == 3);
    CHECK(ps::ValueMask() == 0);
    CHECK(g.Text(ps::LabelText(0)) == u"Display" && g.Text(ps::LabelText(1)) == u"Audio");
    CHECK(g.Text(ps::LabelText(2)) == u"More Settings" && ps::LabelText(3) == 0);
    CHECK(g.Text(ps::HelpText(0)) == u"Display help." && g.Text(ps::HelpText(2)) == u"Esc menu.");
    CHECK(ps::LabelText(0) != ps::LabelText(1));
    ps::Result r = ps::Step({2, false, true, std::nullopt});
    CHECK(r.outcome == ps::Outcome::kAction && more == 1 && ps::Shown() == -1);
    r = ps::Step({0, false, false, std::nullopt});
    CHECK(r.outcome == ps::Outcome::kStay);
  }

  {  // a page
    ps::Result r = ps::Step({0, false, true, std::nullopt});
    CHECK(r.outcome == ps::Outcome::kEnterPage && r.cursor == 0 && ps::Shown() == 0);
    CHECK(ps::RowCount() == 3);
    CHECK(ps::ValueMask() == 0b101);
    CHECK(g.Text(ps::LabelText(0)) == u"VSync" && g.Text(ps::LabelText(1)) == u"Reset");
    CHECK(ps::Choices(0) == 2 && ps::Choices(1) == 0 && ps::Choices(2) == 3);
    CHECK(ps::Current(0) == 1 && ps::Current(2) == 2);  // clamped
    ps::WriteValues(g.View());
    CHECK(g.Get16(ps::Values()) == (0u << 8 | 1u) && g.Get16(ps::Values() + 2) == (2u << 8 | 2u));
    CHECK(g.Get16(ps::Values() + 4) == 0);
    CHECK(g.Text(ps::ValueText(0u << 8 | 1u)) == u"On" && g.Text(ps::ValueText(2u << 8 | 0u)) == u"0%");
    CHECK(ps::ValueText(2u << 8 | 5u) == 0 && ps::ValueText(9u << 8) == 0);
    // a change: set once, shown at once
    r = ps::Step({0, false, false, 0u});
    CHECK(r.outcome == ps::Outcome::kStay && set_a == 0 && ps::Current(0) == 0);
    set_a = -1;
    ps::Step({0, false, false, 0u});  // the same value: no set
    CHECK(set_a == -1);
    ps::Step({2, false, false, 1u});
    CHECK(set_b == 1);
    ps::WriteValues(g.View());
    CHECK(g.Get16(ps::Values()) == 0 && g.Get16(ps::Values() + 2) == (2u << 8 | 1u));
    // an action row
    r = ps::Step({1, false, true, std::nullopt});
    CHECK(r.outcome == ps::Outcome::kAction && acted == 1);
    // B: back on the page's row
    r = ps::Step({2, true, false, std::nullopt});
    CHECK(r.outcome == ps::Outcome::kLeavePage && r.cursor == 0 && ps::Shown() == -1);
    // an empty page
    r = ps::Step({1, false, true, std::nullopt});
    CHECK(r.outcome == ps::Outcome::kEnterPage && ps::RowCount() == 0 && ps::LabelText(0) == 0);
    r = ps::Step({0, true, false, std::nullopt});
    CHECK(r.outcome == ps::Outcome::kLeavePage && r.cursor == 1);
    r = ps::Step({0, true, false, std::nullopt});
    CHECK(r.outcome == ps::Outcome::kLeaveToCategories && ps::Shown() == -1);
  }

  {  // whose drawing it is
    g.Put32(ps::kPage, 7);
    g.Put32(ps::kDrawnPage, 0);
    CHECK(ps::Open(g.View()) && ps::DrawsPage7(g.View()));
    g.Put32(ps::kPage, 0);
    g.Put32(ps::kDrawnPage, 7);  // leaving page 7
    CHECK(!ps::Open(g.View()) && ps::DrawsPage7(g.View()));
    g.Put32(ps::kPage, 8);
    CHECK(!ps::DrawsPage7(g.View()));
    g.Put32(ps::kPage, 1);
    g.Put32(ps::kDrawnPage, 8);
    CHECK(!ps::DrawsPage7(g.View()));
  }

  CHECK(ps::Utf16("A\xC3\xA9\xE3\x81\x82") == std::u16string(u"Aéあ"));

  ps::ResetForTest();
  CHECK(!ps::Installed() && !ps::DrawsPage7(g.View()));

  if (const char* real = std::getenv("DOA4_PC_SETTINGS_REAL"); real && real[0]) {
    std::string error;
    const auto spr = doa4::afs::FileSource::Open(real);
    CHECK(spr != nullptr);
    std::string why;
    const std::optional<doa4::afs::Toc> toc = doa4::afs::ReadToc(*spr, &why);
    CHECK(toc.has_value());
    const auto art = ps::BuildArtFrom(spr, &error);
    if (!error.empty()) std::printf("real: %s\n", error.c_str());
    CHECK(art != nullptr && error.empty());
    if (art && toc) {
      std::vector<uint8_t> before(toc->sizes[ps::kSprOptions]), after(size_t(art->entry_size(ps::kSprOptions)));
      CHECK(spr->Read(toc->offsets[ps::kSprOptions], before.data(), before.size()));
      CHECK(art->Read(art->entry_offset(ps::kSprOptions), after.data(), after.size()));
      CHECK(before.size() == after.size());
      namespace xp = doa4::xpr;
      for (const uint32_t image : {4u, 9u}) {
        const auto b = xp::ReadPaletted(before, 2 * image, 512, 512, &why), a = xp::ReadPaletted(after, 2 * image, 512, 512, &why);
        CHECK(b && a);
        if (!a || !b) continue;
        CHECK(xp::Clear(*b, ps::kCellX, ps::kCellY, ps::kCellWidth, ps::kCellHeight));
        CHECK(!xp::Clear(*a, ps::kCellX, ps::kCellY, ps::kCellWidth, ps::kCellHeight));
        size_t changed_outside = 0;
        for (uint32_t y = 0; y < 512; ++y) {
          for (uint32_t x = 0; x < 512; ++x) {
            const bool in_cell = y >= ps::kCellY && y < ps::kCellY + ps::kCellHeight && x >= ps::kCellX;
            if (!in_cell && a->index[y * 512 + x] != b->index[y * 512 + x]) ++changed_outside;
          }
        }
        CHECK(changed_outside == 0);
      }
      size_t differ = 0;
      for (size_t i = 0; i < before.size(); ++i) differ += before[i] != after[i];
      CHECK(differ > 0);
      std::printf("real: entry %u composed, %zu bytes changed\n", ps::kSprOptions, differ);
      if (const char* dump = std::getenv("DOA4_PC_SETTINGS_DUMP"); dump && dump[0]) {
        std::ofstream(dump, std::ios::binary).write(reinterpret_cast<const char*>(after.data()), std::streamsize(after.size()));
      }
    }
  }

  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
