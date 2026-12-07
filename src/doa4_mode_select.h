// QUIT GAME on MODE SELECT (the main menu), after the main-menu entries of the DOA2U recompilation
// (github.com/NoRain211/doa2u-re, recomp-runtime/menu_quit.c): one more item in the game's own carousel, with a label
// cut from the menu's own lettering, a picture of its own and help lines in the game's eight languages. It asks first,
// with the game's own Yes / No prompt, then closes the game. (PC SETTINGS is a row of OPTIONS: doa4_pc_settings.h.)
//
// What the game does (generated/default/dead_or_alive_4_recomp.19.cpp, default.xex Rev1):
// - MODE SELECT's state is at kMenu (0x831037A0). Its init sub_8252DAB8 points kMenu+20 at the item table kGameTable
//   (0x82C33428, in the image) and writes the count 14 to kMenu+24 on EVERY entry to the screen, then gives every item the
//   state 3 (listed, choosable; mode 9 gets 0 until it is unlocked), finds the item of the last mode (kMenu+12) and builds
//   the carousel from the count of items whose state is not 0. Items are 28 bytes:
//     +0 mode, +4 two scene bytes (read on leaving), +8 caption sprite, +12 picture, +16 wide-screen picture,
//     +20 help string id, +24 state (0 hidden, 1 locked: the buzzer, 3 choosable).
//   The draw sub_82530038, the input sub_8252F680, the help line sub_825403A0 and the item lookup sub_8252F628 all read
//   items through kMenu+20 and kMenu+24, so a longer table there is a longer menu. No code indexes the table directly
//   (a census of the addresses 0x82C33428 + 28 * k found only the init's).
// - A confirm (sub_8252F680 returns 2 for an item of state 3, after the confirm sound) stores the item's mode in kMenu+12
//   and asks sub_8252E058 for the next scene: modes above 13 return -1, and -1 changes nothing.
// - The help line takes the item's +20 id to sub_82388170 (id, language 255 = the game's): a pointer to a UTF-16BE string
//   from the table at 0x82F53BB8, 8 per id (ja en fr de it es zh-TW ko).
// - Sprites are looked up through the sheet pointer array 0x82C77D08 (doa4_suits_labels.h): sheet 4 = the captions
//   (spr.afs entry 5, 98 records; image 3, 512x512 k_8, holds the menu's words in 16 bands of 32 rows), sheet 5 = the
//   pictures (spr.afs entries 6 and 7, normal and wide; 23 records; images 0-15 the 128x128 item pictures).
//
// What this does:
// - At start-up (the overlay and Install, before any guest code runs): the captions file gets the label in an empty part
//   of image 3 (rows 416-447, right of RANKED MATCH), cut from the menu's own words: QUIT GAME = QUI of QUICK, the second
//   T of SETTINGS, the end of SETTINGS, GA of GALLERY, ME of TIME. Both picture files get the picture (a round badge like
//   the game's own, drawn here: a power symbol) in an empty corner of image 17. Sheets 4 and 5 get extended copies of
//   their tables with the new records, and a 15-item table is allocated.
// - Every entry to MODE SELECT (UseTable, called from a copy of the init right after it writes the table and the count):
//   the game's 14 items are copied into that table, QUIT GAME after USER PROFILES (so, from STORY, LEFT reaches DOA
//   ONLINE, then QUIT GAME), and kMenu+20 and kMenu+24 name it.
// - A confirm on mode kQuitMode (the hook on sub_8252E058) returns -1, as for any mode above 13, and opens the prompt
//   below. In an online session or a replay nothing is done: both games run the same confirm.
// - The quit prompt is the game's own: the Controller page of OPTIONS asks "discard changes?" the same way
//   (sub_8251DA10). sub_823B2CD0(buffer 0 = its own, 65, 301, 66, 302) writes the legend "(A) Yes (B) No", and
//   sub_823B26D8(3, 5, text, legend, 0) opens the message window with it (type 3: the help line's type 0 calls are ignored
//   while it is up). The text is the question of the game's string 0x23 (QuestionOf: "Are you sure you want to quit?",
//   in all eight languages). While it is open, the hook on MODE SELECT's input sub_8252F680 returns 0 (no input,
//   so the carousel stays) and, once a frame, reads the four pads' pressed words (0x830366E0 + 44 * pad + 8) as the
//   Controller page does (sub_8251CD48 / sub_8251CE58): A (0x10) = Yes, with sound 60; B (0x20) = No, with sound 5.
//   Either closes the window (sub_823B29B8(0)); Yes then asks the app to close the game.
// - The help id kQuitHelp is answered by the hook on sub_82388170 with strings in guest memory.
// If anything does not look as measured, nothing is installed: the game's own menu, with a line in the log.
//
// Pure C++ over GuestBytes and afs::Source (no rex includes), so host tests build it.

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "doa4_afs_overlay.h"
#include "doa4_guest.h"

namespace doa4::mode_select {

inline constexpr const char* kSprArchive = "spr.afs";
inline constexpr uint32_t kSprCaptions = 5;   // sheet 4
inline constexpr uint32_t kSprPicturesN = 6;  // sheet 5, normal
inline constexpr uint32_t kSprPicturesW = 7;  // sheet 5, wide

// MODE SELECT's state and the game's item table.
inline constexpr uint32_t kMenu = 0x831037A0;
inline constexpr uint32_t kMenuMode = kMenu + 12;   // the highlighted (then chosen) item's mode
inline constexpr uint32_t kMenuTable = kMenu + 20;  // the item table
inline constexpr uint32_t kMenuCount = kMenu + 24;  // its items
inline constexpr uint32_t kGameTable = 0x82C33428;
inline constexpr uint32_t kGameItems = 14;
inline constexpr uint32_t kItemSize = 28;
inline constexpr uint32_t kInsertAt = 12;  // ours goes before this game item (BATTLE VIEWER; USER PROFILES is 11)
inline constexpr uint32_t kItems = kGameItems + 1;

inline constexpr uint32_t kQuitMode = 15;
inline constexpr uint32_t kQuitCaption = 0x40062;  // sheet 4 record 98
inline constexpr uint32_t kQuitPicture = 0x50017;  // sheet 5 record 23
inline constexpr uint32_t kQuitHelp = 0x7F01;      // past the game's 1063 string ids
inline constexpr uint32_t kLanguages = 8;          // ja en fr de it es zh-TW ko

// The sprite sheets.
inline constexpr uint32_t kSheetPointers = 0x82C77D08;
inline constexpr uint32_t kCaptionSheet = 4, kPictureSheet = 5;
inline constexpr uint32_t kCaptionTable = 0x82C700E8;  // what *(kSheetPointers + 16) holds in the image
inline constexpr uint32_t kPictureTable = 0x82C70580;  // *(kSheetPointers + 20)
inline constexpr uint32_t kCaptionRecords = 98;
inline constexpr uint32_t kPictureRecords = 23;
inline constexpr uint32_t kRecordSize = 12;

// The label's cell in image 3 of the captions file, and the picture's in image 17 of both picture files.
inline constexpr uint32_t kQuitLabelX = 300, kQuitLabelY = 416;
inline constexpr uint32_t kLabelHeight = 32;
inline constexpr uint32_t kPictureX = 380, kPictureY = 256, kPictureSize = 128;

// The quit prompt (the game's message window and pads).
inline constexpr uint32_t kQuitPromptText = 0x23;  // "The current progress will be lost.\nAre you sure you want to quit?"; its question is shown
inline constexpr uint32_t kYesText = 301, kNoText = 302;
inline constexpr uint32_t kButtonA = 65, kButtonB = 66;  // the legend's button glyphs
inline constexpr uint32_t kPromptType = 3, kPromptPriority = 5;
inline constexpr uint32_t kPads = 0x830366E0, kPadStride = 44, kPadPressed = 8, kPadCount = 4;
inline constexpr uint32_t kPadA = 0x10, kPadB = 0x20;
inline constexpr uint32_t kYesSound = 60, kNoSound = 5;

// One 12-byte sprite record: corners in the sheet's image (x1, y1 exclusive), sheet, image.
struct Record {
  uint16_t x0 = 0, y0 = 0, x1 = 0, y1 = 0, sheet = 0, image = 0;
  bool operator==(const Record&) const = default;
};

// ---- The art (spr.afs) ----

struct Art {
  std::shared_ptr<const afs::Overlay> overlay;
  uint32_t quit_label_width = 0;  // columns of QUIT GAME in its cell
};

// Writes the label into the captions file (spr.afs entry 5). "" or why not (the file is then unchanged).
std::string ComposeLabels(std::vector<uint8_t>* xpr, uint32_t* quit_width);
// Writes the picture into a picture file (entry 6 or 7). "" or why not (the file is then unchanged).
std::string DrawPictures(std::vector<uint8_t>* xpr);
// The picture as RGBA (kPictureSize squared, row by row), before it is fitted to a file's palette.
std::vector<uint8_t> QuitPictureRgba();

// spr.afs with entries 5, 6 and 7 replaced, on top of `over` (the overlay spr.afs is already served through) or the game
// folder's own spr.afs; art.overlay is null with *error when any of the three cannot be redrawn.
Art BuildArt(const std::filesystem::path& game_root, std::shared_ptr<const afs::Overlay> over, std::string* error);
Art BuildArtFrom(std::shared_ptr<const afs::Source> spr, std::string* error);

// The line two players compare when one joins the other (as title_word::FilesLine): "mode-select=<16 hex digits>\n",
// a digest of the three files as served, or "mode-select=none\n" without the item. The item, its table and the art
// sit in guest memory, so one PC without them is a refused join that says so.
std::string FilesLine(const afs::Overlay* overlay);

// ---- The guest (before any guest code runs) ----

// "" if the game's item table, the two sheet pointers and the records the label is cut from are what was measured, or why
// not. Nothing is written.
std::string CheckGuest(const GuestBytes& guest);

using AllocFn = std::function<uint32_t(uint32_t size)>;

// After CheckGuest: the extended sheet tables (pointer words rewritten), the item table and the help strings. "" or why
// not; on failure nothing the game reads has changed (a pointer word is written only once its table is complete).
// The width is Art's.
std::string Install(const GuestBytes& guest, const AllocFn& alloc, uint32_t quit_label_width);

// Host tests only: forgets Install (the guest memory is the test's).
void ResetForTest();

// Whether Install ran (the hooks do nothing before).
bool Installed();
uint32_t ItemTable();

// The item as Install writes it (exposed for the tests).
std::vector<uint8_t> QuitItem();
// The records Install adds (sheet 4 record 98, sheet 5 record 23).
Record QuitCaptionRecord(uint32_t quit_label_width);
Record QuitPictureRecord();
// The help line for an id and a language (0-7), UTF-16 code units; empty for any other id. A language past 7 reads English.
std::u16string HelpText(uint32_t id, uint32_t language);

// ---- Each entry to MODE SELECT (the copy of sub_8252DAB8) ----

// Copies the game's 14 items (as the init left them) into the item table with ours, and points kMenu+20 / kMenu+24 at it.
// Returns the table's address (the init's next instruction reads its first item through r9), or 0 when not installed (the
// game's table stays).
uint32_t UseTable(const GuestBytes& guest);

// ---- The hooks ----

enum class Action { kNone, kQuit };
// The action a confirmed mode asks for.
Action ActionFor(uint32_t mode);
// What the app does for an action (UI work goes through its UI thread). Null: nothing.
void SetActionHandler(std::function<void(Action)> handler);
void Run(Action action);

// The quit prompt. OpenPrompt marks it open (the hook has opened the window); Poll, once a frame while it is open, gives
// the answer from the pads' pressed words: nothing on the first frame (the press that chose QUIT GAME), then Yes for A,
// No for B (A wins when both). A Yes or No closes it here; the hook closes the window. UseTable (each entry to MODE
// SELECT) closes it too.
// The question of the game's string 0x23 at `text` (UTF-16BE): what follows its first line break, or in Japanese and
// Chinese (one line) its first comma (U+3001, U+FF0C); the whole string when there is none. "The current progress will
// be lost.\nAre you sure you want to quit?" -> "Are you sure you want to quit?" (the game saves on the way to MODE
// SELECT, so nothing is lost there).
uint32_t QuestionOf(const GuestBytes& guest, uint32_t text);
enum class Answer { kNone, kYes, kNo };
void OpenPrompt();
bool PromptOpen();
Answer Poll(const GuestBytes& guest);
void ClosePrompt();

// The help string for sub_82388170's id and language word (r4): its guest address, or nothing for the game's own ids.
// language: 255 = the game's language (read from guest memory as the original does).
std::optional<uint32_t> HelpString(const GuestBytes& guest, uint32_t id, uint32_t language);


}  // namespace doa4::mode_select
