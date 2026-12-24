// Host test for QUIT GAME on MODE SELECT (src/doa4_mode_select.h). Built and run by
// run_mode_select_test.bat (and the POSIX runner).
//
// The contract, over a synthetic guest (the game's item table, the two sheet pointers and the records the labels are cut
// from, as default.xex Rev1 holds them):
// - CheckGuest accepts that guest and refuses any item, pointer or record that differs (nothing written);
// - Install extends sheets 4 and 5 (the game's records byte for byte, then ours) and rewrites the two pointer words last;
// - every UseTable writes 15 items, the game's 14 as they are now with QUIT GAME after USER PROFILES, with the SETTINGS
//   item's scene bytes, and points kMenu+20 / kMenu+24 at them;
// - mode 15 asks for its action, any other mode for none, and nothing before Install;
// - the help id gives UTF-16BE strings in guest memory in the game's language (255 = the byte the game reads);
// - the picture is the same bytes every time, clear outside its badge;
// - the quit prompt answers nothing on its first frame, then Yes for A and No for B on any pad, and closes on an answer
//   and on UseTable.
// With DOA4_MODE_SELECT_REAL=<spr.afs>, the art is composed from that file too (the label's width, the three files
// replaced, the line two players compare); DOA4_MODE_SELECT_DUMP=<folder> also writes the composed cells as PAM files.

#include "../../src/doa4_mode_select.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <unordered_map>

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

namespace ms = doa4::mode_select;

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
  void PutRecord(uint32_t table, uint32_t index, const ms::Record& r) {
    const uint16_t w[6] = {r.x0, r.y0, r.x1, r.y1, r.sheet, r.image};
    for (int i = 0; i < 6; ++i) {
      bytes[table + 12 * index + 2 * i] = uint8_t(w[i] >> 8);
      bytes[table + 12 * index + 2 * i + 1] = uint8_t(w[i]);
    }
  }
  ms::Record GetRecord(uint32_t table, uint32_t index) {
    uint16_t w[6];
    for (int i = 0; i < 6; ++i) {
      w[i] = uint16_t(bytes[table + 12 * index + 2 * i] << 8 | bytes[table + 12 * index + 2 * i + 1]);
    }
    return ms::Record{w[0], w[1], w[2], w[3], w[4], w[5]};
  }
};

struct GameItem {
  uint32_t mode, scene, caption, picture, help;
};
// default.xex Rev1, 0x82C33428 (the +4 words as the image holds them).
constexpr GameItem kGame[14] = {
    {0, 0x03030000, 0x40002, 0x50000, 0x6f}, {1, 0x04040000, 0x40005, 0x50001, 0x70},
    {2, 0x06060000, 0x40006, 0x50002, 0x71}, {3, 0x08080000, 0x40009, 0x50003, 0x72},
    {4, 0x05050000, 0x4000a, 0x50004, 0x73}, {5, 0x09090000, 0x4000e, 0x50005, 0x74},
    {8, 0x12120000, 0x40003, 0x50007, 0x7d}, {6, 0x0b0b0000, 0x4000c, 0x5000b, 0x75},
    {13, 0x02020000, 0x40013, 0x50008, 0x86}, {9, 0x02020000, 0x4000f, 0x50006, 0x7c},
    {12, 0x16160000, 0x40011, 0x5000d, 0x7b}, {11, 0x02020000, 0x40004, 0x5000c, 0x7a},
    {7, 0x0f0f0000, 0x4000b, 0x5000a, 0x76}, {10, 0x15150000, 0x4000d, 0x50009, 0x77},
};

void Build(Guest* g) {
  g->bytes.clear();
  for (uint32_t i = 0; i < 14; ++i) {
    const uint32_t at = ms::kGameTable + 28 * i;
    g->Put32(at, kGame[i].mode);
    g->Put32(at + 4, kGame[i].scene);
    g->Put32(at + 8, kGame[i].caption);
    g->Put32(at + 12, kGame[i].picture);
    g->Put32(at + 16, kGame[i].picture);
    g->Put32(at + 20, kGame[i].help);
    g->Put32(at + 24, 3);
  }
  g->Put32(ms::kSheetPointers + 16, ms::kCaptionTable);
  g->Put32(ms::kSheetPointers + 20, ms::kPictureTable);
  // Every caption and picture record gets a recognisable filler, then the measured ones.
  for (uint32_t i = 0; i < ms::kCaptionRecords; ++i) g->PutRecord(ms::kCaptionTable, i, {uint16_t(i), 1, 2, 3, 4, 3});
  for (uint32_t i = 0; i < ms::kPictureRecords; ++i) g->PutRecord(ms::kPictureTable, i, {0, 0, 128, 128, 5, uint16_t(i)});
  g->PutRecord(ms::kCaptionTable, 0x03, {134, 0, 320, 32, 4, 3});
  g->PutRecord(ms::kCaptionTable, 0x05, {0, 32, 254, 64, 4, 3});
  g->PutRecord(ms::kCaptionTable, 0x08, {239, 96, 479, 128, 4, 3});
  g->PutRecord(ms::kCaptionTable, 0x1c, {0, 256, 256, 288, 4, 3});
  g->PutRecord(ms::kCaptionTable, 0x14, {0, 416, 298, 448, 4, 3});
  g->PutRecord(ms::kCaptionTable, 0x15, {0, 448, 292, 480, 4, 3});
}

std::u16string ReadUtf16(Guest* g, uint32_t at) {
  std::u16string s;
  for (;; at += 2) {
    const char16_t c = char16_t(g->bytes[at] << 8 | g->bytes[at + 1]);
    if (c == 0) return s;
    s += c;
  }
}

void WritePam(const std::string& path, const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h) {
  std::ofstream out(path, std::ios::binary);
  out << "P7\nWIDTH " << w << "\nHEIGHT " << h << "\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n";
  out.write(reinterpret_cast<const char*>(rgba.data()), std::streamsize(rgba.size()));
}

}  // namespace

int main() {
  Guest g;
  uint32_t next = 0x40000000;
  const ms::AllocFn alloc = [&next](uint32_t size) {
    const uint32_t at = next;
    next += (size + 15) & ~15u;
    return at;
  };

  {  // CheckGuest: the measured guest passes; any difference is refused with nothing written
    Build(&g);
    CHECK(ms::CheckGuest(g.View()).empty());
    const auto before = g.bytes;
    g.Put32(ms::kGameTable + 28 * 13, 99);  // DOA ONLINE's mode
    CHECK(!ms::CheckGuest(g.View()).empty());
    Build(&g);
    g.Put32(ms::kSheetPointers + 16, 0x40000000);  // sheet 4 already moved
    CHECK(!ms::CheckGuest(g.View()).empty());
    Build(&g);
    g.PutRecord(ms::kCaptionTable, 0x15, {0, 448, 293, 480, 4, 3});  // PLAYER MATCH one column wider
    CHECK(!ms::CheckGuest(g.View()).empty());
    Build(&g);
    g.PutRecord(ms::kPictureTable, 12, {0, 0, 128, 128, 5, 11});  // the computer is another picture
    CHECK(!ms::CheckGuest(g.View()).empty());
    Build(&g);
    CHECK(g.bytes == before);
  }

  {  // before Install: no table, no actions, no strings
    ms::ResetForTest();
    Build(&g);
    CHECK(!ms::Installed());
    CHECK(ms::UseTable(g.View()) == 0);
    CHECK(g.Get32(ms::kMenuTable) == 0);
    CHECK(ms::ActionFor(ms::kQuitMode) == ms::Action::kNone);
    CHECK(!ms::HelpString(g.View(), ms::kQuitHelp, 1).has_value());
  }

  {  // Install refuses a guest that is not as measured, and changes nothing the game reads
    ms::ResetForTest();
    Build(&g);
    g.Put32(ms::kGameTable + 8, 0x40003);  // STORY with SETTINGS' caption
    CHECK(!ms::Install(g.View(), alloc, 210).empty());
    CHECK(!ms::Installed());
    CHECK(g.Get32(ms::kSheetPointers + 16) == ms::kCaptionTable);
    ms::ResetForTest();
    Build(&g);
    CHECK(!ms::Install(g.View(), [](uint32_t) { return 0u; }, 210).empty());  // no memory
    CHECK(g.Get32(ms::kSheetPointers + 16) == ms::kCaptionTable && g.Get32(ms::kSheetPointers + 20) == ms::kPictureTable);
    CHECK(!ms::Installed());
  }

  ms::ResetForTest();
  Build(&g);
  CHECK(ms::Install(g.View(), alloc, 210).empty());
  CHECK(ms::Installed());
  CHECK(!ms::Install(g.View(), alloc, 210).empty());  // once only

  {  // the extended sprite tables
    const uint32_t captions = g.Get32(ms::kSheetPointers + 16), pictures = g.Get32(ms::kSheetPointers + 20);
    CHECK(captions != ms::kCaptionTable && pictures != ms::kPictureTable);
    bool same = true;
    for (uint32_t i = 0; i < ms::kCaptionRecords; ++i) same &= g.GetRecord(captions, i) == g.GetRecord(ms::kCaptionTable, i);
    for (uint32_t i = 0; i < ms::kPictureRecords; ++i) same &= g.GetRecord(pictures, i) == g.GetRecord(ms::kPictureTable, i);
    CHECK(same);
    CHECK((ms::kQuitCaption & 0xFFFF) == ms::kCaptionRecords && (ms::kQuitPicture & 0xFFFF) == ms::kPictureRecords);
    CHECK(g.GetRecord(captions, ms::kQuitCaption & 0xFFFF) == (ms::Record{300, 416, 510, 448, 4, 3}));
    CHECK(g.GetRecord(pictures, ms::kQuitPicture & 0xFFFF) == (ms::Record{380, 256, 508, 384, 5, 17}));
  }

  {  // UseTable, as the init calls it on every entry to the screen
    // The game's first-time remap (byte 5 from byte 4) and an earlier visit's states: copied as they are.
    g.bytes[ms::kGameTable + 28 * 0 + 5] = 0x22;
    g.Put32(ms::kGameTable + 28 * 9 + 24, 0);  // MOVIE THEATER hidden
    g.Put32(ms::kMenuTable, ms::kGameTable);
    g.Put32(ms::kMenuCount, 14);
    const uint32_t table = ms::UseTable(g.View());
    CHECK(table == ms::ItemTable() && table != 0);
    CHECK(g.Get32(ms::kMenuTable) == table);
    CHECK(g.Get32(ms::kMenuCount) == 15);
    const uint32_t order[15] = {0, 1, 2, 3, 4, 5, 8, 6, 13, 9, 12, 11, ms::kQuitMode, 7, 10};
    for (uint32_t i = 0; i < 15; ++i) CHECK(g.Get32(table + 28 * i) == order[i]);
    // the game's items byte for byte
    bool same = true;
    for (uint32_t i = 0; i < 14; ++i) {
      const uint32_t to = i < 12 ? i : i + 1;
      for (uint32_t k = 0; k < 28; ++k) same &= g.bytes[table + 28 * to + k] == g.bytes[ms::kGameTable + 28 * i + k];
    }
    CHECK(same);
    CHECK(g.bytes[table + 5] == 0x22);
    CHECK(g.Get32(table + 28 * 9 + 24) == 0);
    // ours: mode, SETTINGS' scene bytes, caption, both pictures, help; state 0 until the init's loop sets it
    const uint32_t quit = table + 28 * 12;
    CHECK(g.Get32(quit + 4) == 0x12120000);
    CHECK(g.Get32(quit + 8) == ms::kQuitCaption);
    CHECK(g.Get32(quit + 12) == ms::kQuitPicture && g.Get32(quit + 16) == ms::kQuitPicture);
    CHECK(g.Get32(quit + 20) == ms::kQuitHelp);
    CHECK(g.Get32(quit + 24) == 0);
    // the init's state loop then sets every listed item to 3; the next visit copies the game's items again
    g.Put32(quit + 24, 3);
    g.Put32(ms::kGameTable + 28 * 0 + 8, 0x40002);
    CHECK(ms::UseTable(g.View()) == table);
    CHECK(g.Get32(quit + 24) == 0);  // written afresh
  }

  {  // actions
    CHECK(ms::ActionFor(ms::kQuitMode) == ms::Action::kQuit);
    for (uint32_t mode = 0; mode < 15; ++mode) CHECK(ms::ActionFor(mode) == ms::Action::kNone);
    CHECK(ms::ActionFor(16) == ms::Action::kNone);
    int quit = 0, other = 0;
    ms::SetActionHandler([&](ms::Action a) { (a == ms::Action::kQuit ? quit : other)++; });
    ms::Run(ms::Action::kQuit);
    ms::Run(ms::Action::kNone);
    CHECK(quit == 1 && other == 0);
    ms::SetActionHandler(nullptr);
    ms::Run(ms::Action::kQuit);  // no handler: nothing
    CHECK(quit == 1);
  }

  {  // help strings
    for (uint32_t lang = 0; lang < 8; ++lang) {
      const auto quit = ms::HelpString(g.View(), ms::kQuitHelp, lang);
      CHECK(quit.has_value());
      if (quit) CHECK(ReadUtf16(&g, *quit) == ms::HelpText(ms::kQuitHelp, lang));
    }
    CHECK(ms::HelpText(ms::kQuitHelp, 1) == u"Quit the game and return to the desktop.");
    CHECK(ms::HelpText(ms::kQuitHelp, 9) == ms::HelpText(ms::kQuitHelp, 1));
    CHECK(!ms::HelpString(g.View(), 0x6f, 1).has_value());  // the game's own ids
    CHECK(!ms::HelpString(g.View(), 0x7F00, 1).has_value());
    CHECK(!ms::HelpString(g.View(), 0x7F02, 1).has_value());
    // 255: the game's language, the byte at 0x82FCC7AF once the pointer at 0x83035CC8 is set; English before
    CHECK(ms::HelpString(g.View(), ms::kQuitHelp, 255) == ms::HelpString(g.View(), ms::kQuitHelp, 1));
    g.Put32(0x83035CC8, 0x40001234);
    g.bytes[0x82FCC7AF] = 2;
    CHECK(ms::HelpString(g.View(), ms::kQuitHelp, 255) == ms::HelpString(g.View(), ms::kQuitHelp, 2));
    g.bytes[0x82FCC7AF] = 200;  // out of range: English
    CHECK(ms::HelpString(g.View(), ms::kQuitHelp, 255) == ms::HelpString(g.View(), ms::kQuitHelp, 1));
  }

  {  // the quit picture
    const std::vector<uint8_t> a = ms::QuitPictureRgba(), b = ms::QuitPictureRgba();
    CHECK(a == b);
    CHECK(a.size() == 128u * 128u * 4u);
    const auto px = [&](uint32_t x, uint32_t y) { return &a[(size_t(y) * 128 + x) * 4]; };
    CHECK(px(0, 0)[3] == 0 && px(127, 127)[3] == 0 && px(127, 0)[3] == 0);
    CHECK(px(64, 64)[3] == 255);
    CHECK(px(64, 40)[0] < 60);   // the bar
    CHECK(px(64, 60)[0] < 60);   // the bar's lower end
    CHECK(px(64, 92)[0] < 60);   // the ring, below
    CHECK(px(30, 30)[0] > 150);  // the disc, top left
    CHECK(px(64, 3)[0] > 100);   // the rim
  }

  {  // the quit prompt's question
    const auto put = [&](uint32_t at, const std::u16string& t) {
      for (size_t i = 0; i <= t.size(); ++i) {
        const char16_t c = i < t.size() ? t[i] : 0;
        g.bytes[at + 2 * i] = uint8_t(c >> 8);
        g.bytes[at + 2 * i + 1] = uint8_t(c);
      }
    };
    put(0x40100000, u"The current progress will be lost.\nAre you sure you want to quit?");
    CHECK(ReadUtf16(&g, ms::QuestionOf(g.View(), 0x40100000)) == u"Are you sure you want to quit?");
    put(0x40100200, u"\u73FE\u5728\u3001\u7D42\u4E86");
    CHECK(ReadUtf16(&g, ms::QuestionOf(g.View(), 0x40100200)) == u"\u7D42\u4E86");
    put(0x40100400, u"Quit?");
    CHECK(ms::QuestionOf(g.View(), 0x40100400) == 0x40100400);
  }

  {  // the quit prompt
    const uint32_t pad1 = ms::kPads + ms::kPadStride * 1 + ms::kPadPressed;
    CHECK(!ms::PromptOpen() && ms::Poll(g.View()) == ms::Answer::kNone);
    ms::OpenPrompt();
    g.Put32(pad1, ms::kPadA);
    CHECK(ms::Poll(g.View()) == ms::Answer::kNone && ms::PromptOpen());  // the press that chose QUIT GAME
    g.Put32(pad1, 0);
    CHECK(ms::Poll(g.View()) == ms::Answer::kNone && ms::PromptOpen());
    g.Put32(pad1, ms::kPadB);
    CHECK(ms::Poll(g.View()) == ms::Answer::kNo && !ms::PromptOpen());
    ms::OpenPrompt();
    ms::Poll(g.View());
    g.Put32(pad1, ms::kPadA | ms::kPadB);
    CHECK(ms::Poll(g.View()) == ms::Answer::kYes && !ms::PromptOpen());
    g.Put32(pad1, 0);
    ms::OpenPrompt();
    ms::UseTable(g.View());  // a new visit to the screen
    CHECK(!ms::PromptOpen());
  }

  ms::ResetForTest();

  if (const char* real = std::getenv("DOA4_MODE_SELECT_REAL"); real && real[0]) {
    std::string error;
    const ms::Art art = ms::BuildArtFrom(doa4::afs::FileSource::Open(real), &error);
    std::printf("real spr.afs: %s (QUIT GAME %u columns)\n", error.empty() ? "composed" : error.c_str(),
                art.quit_label_width);
    CHECK(error.empty() && art.overlay);
    CHECK(art.quit_label_width == 210);
    if (art.overlay) {
      const std::string line = ms::FilesLine(art.overlay.get());
      CHECK(line.size() == std::string("mode-select=").size() + 17 && line.rfind("mode-select=", 0) == 0);
      std::string again_error;
      const ms::Art again = ms::BuildArtFrom(doa4::afs::FileSource::Open(real), &again_error);
      CHECK(again.overlay && ms::FilesLine(again.overlay.get()) == line);  // the same bytes every time
      if (const char* dump = std::getenv("DOA4_MODE_SELECT_DUMP"); dump && dump[0]) {
        for (const uint32_t entry : {ms::kSprCaptions, ms::kSprPicturesN, ms::kSprPicturesW}) {
          std::vector<uint8_t> bytes(size_t(art.overlay->entry_size(entry)));
          art.overlay->Read(art.overlay->entry_offset(entry), bytes.data(), bytes.size());
          std::ofstream(std::string(dump) + "/entry" + std::to_string(entry) + ".xpr", std::ios::binary)
              .write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        }
        WritePam(std::string(dump) + "/quit_picture.pam", ms::QuitPictureRgba(), 128, 128);
      }
    }
  } else {
    std::printf("DOA4_MODE_SELECT_REAL not set: the real spr.afs is not composed\n");
  }

  CHECK(ms::FilesLine(nullptr) == "mode-select=none\n");

  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
