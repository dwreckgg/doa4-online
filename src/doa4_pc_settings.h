// PC SETTINGS as a row of the game's own OPTIONS screen (after the DOA2U recompilation's PC Settings page,
// github.com/NoRain211/doa2u-re, recomp-runtime/pc_settings.h: an Options page drawn by the game's own option pages). The
// category list on the left gets an eighth row, PC SETTINGS, between WARNING and EXIT; its page is this port's settings,
// in the game's own rows, values, arrows, help line and sounds.
//
// What the game does (generated/default/dead_or_alive_4_recomp.19.cpp and .6.cpp, default.xex Rev1):
// - OPTIONS is scene 6 (scene table 0x821B4DB0: init sub_8251E5F0, update sub_8251EBC0). Its page is the word kPage
//   (0x831A64A0), its depth the half kDepth (0x831A649C), the cursor of each depth a half at kCursors + 2 * depth. Depth 0
//   is the category list: 7 rows (GAME SETTINGS, AUDIO, LANGUAGE, CONTROLLER, VIDEO, WARNING, EXIT). The update's depth-0
//   part moves its cursor with sub_8251C2D0(&cursor, 7), leaves OPTIONS on sub_8251CA28(cursor, 7) (B, or A on the last
//   row: EXIT), and on A opens page cursor + 1 at depth 1 (rows 3, 4 and 5 open pages 15, 14 and 6 at their own
//   depths), so row 6 would open page 7, which has no handler and no drawers: the game never reaches it, as EXIT is row 6. Depth >
//   0 runs the page's handler from a jump table over pages 1-13.
// - A handler moves the cursor with sub_8251C2D0(&cursor, rows) (up / down, wraps, sound 9), changes a value with
//   sub_8251C4F0(&value16, choices, 1, 0) (left / right, wraps, sound), and sub_8251CA28(cursor, rows) is B (sound 5; on
//   page 0 also A on its last row). sub_8251CF68(1) is A. All four do nothing while a message window is up. B on a page
//   (page 6's handler) writes page 0 and depth - 1: the category list again, its cursor where it was.
// - The draw (sub_823A33A0) draws 7 row bars, then the category labels: sprites of sheet 14 (spr.afs entry 34, image 4
//   for English and 5-8 for the other languages, image 9-13 their glowing copies; records 46 rows high), the glowing one
//   of the cursor's row, base + cursor at y 129 + 39 * cursor, then base + row for the 7 rows (y 129, step 39, up to
//   402). Then the page's drawers from kDrawers (0x82C7A650, 5 words a page: enter, leave, three states); page 7's are 0.
//   Page 8's (sub_823A2E18 resets a counter; sub_823A2E30 draws) are three calls: sub_823A1388(ctx, widget, cursor,
//   active) the row bars, sub_823A1738(page, cursor, -, values16, active, 3) the values of the rows in
//   sub_82520E68(page)'s mask (kind sub_82520EC8(page, index, page - 3), text sub_825208D8(value, kind - 1); index
//   counts the masked rows), sub_823A1548(page, cursor, active) the labels (sub_825208D8(row, page - 1)). Both of the last
//   two read the page's widget through sub_823A10D8(page), which has none for page 7. sub_82520DA8(page) is the row count.
//   Then sub_823A1DE0(page, cursor) writes the help line: the legend and the row's help into the message window (type 0).
//
// What this does, with page 7 as PC SETTINGS' page:
// - spr.afs entry 34 (BuildArt): "PC SETTINGS" in the empty 8th cell (y 322-367) of images 4 and 9, cut from the game's
//   own letters (P of the French PARAMETRES, C of CONTROLLER, SETTINGS with its space from GAME SETTINGS; the glowing
//   copy from the glowing images), fitted to each image's palette. Sheet 14 gets an extended copy of its record table
//   with two records (kPcLabel, kPcGlow), in every language.
// - copies of the update and the draw (doa4_pc_settings_copies.cpp, generated): 8 rows at depth 0, row 6 = PC SETTINGS
//   (its own sprites), row 7 = EXIT (the game's row 6 sprites); A on row 6 then opens page 7 the game's own way. The
//   hook on sub_823A1DE0 gives row 6 its help and row 7 EXIT's.
// - page 7's drawers become page 8's; the hooks on sub_823A2E18 / sub_823A2E30 draw page 7 with its own widget (page 8's
//   copied, page word 7, also answered by sub_823A10D8), values and the three calls above, whenever page 7 is the page
//   shown (kPage or the drawn page kDrawnPage), else run page 8's;
// - the hooks on sub_82520DA8, sub_82520E68, sub_82520EC8 and sub_825208D8 answer page 7's rows, mask, kind (kKind) and
//   texts (UTF-16BE in guest memory: one string per text, made at Install);
// - while page 7 is open the update runs page 7's handler (Step); its lists are the pages of settings (a second level
//   kept here: kDepth stays 1), B on the first goes back to the category list as the game's pages do.
// The page's texts are English in every language (the game's eight-language tables hold none of them); the row's help
// is in all eight.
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

namespace doa4::pc_settings {

// The game.
inline constexpr uint32_t kPcPage = 7;
inline constexpr uint32_t kSettingsPage8 = 8;       // the page whose drawers page 7 borrows
inline constexpr uint32_t kPage = 0x831A64A0;       // word
inline constexpr uint32_t kDepth = 0x831A649C;      // half
inline constexpr uint32_t kCursors = 0x83101F84;    // halves, one per depth
inline constexpr uint32_t kDrawnPage = 0x8303E5AC;  // word: the page whose drawers run
inline constexpr uint32_t kDrawState = 0x8303EDE4;  // word: 2 while a page's help may show (sub_823A1DE0's test)
inline constexpr uint32_t kInputLock = 0x831A5970;  // word: non-zero while OPTIONS takes no input (sub_823A1DE0's test)
inline constexpr uint32_t kLeaveArg = 0x831A4F30;   // word: sub_8230E930's argument when OPTIONS is left
inline constexpr uint32_t kDrawers = 0x82C7A650;    // 5 words a page
inline constexpr uint32_t kPage8Widget = 0x82C7A564;  // 20 bytes: page, style, x, y, spacing, counter at +16
inline constexpr uint32_t kWidgetSize = 20;
inline constexpr uint32_t kPage8Enter = 0x823A2E18, kPage8Draw = 0x823A2E30;
inline constexpr uint32_t kKind = 5;  // the value kind of page 7's rows: sub_825208D8's case 4 is the game's no-text case
inline constexpr uint32_t kMaxRows = 9;  // rows that fit beside the category list
inline constexpr uint32_t kSelectText = 0x12B, kBackText = 0x12C;  // "Select", "Back"

// The category list.
inline constexpr uint32_t kGameRows = 7, kRows = 8;
inline constexpr uint32_t kPcRow = 6;    // PC SETTINGS: A opens page kPcRow + 1 = kPcPage, as the game's default
inline constexpr uint32_t kExitRow = 7;  // EXIT, the game's row 6 (A on the last row leaves OPTIONS)
inline constexpr uint32_t kLabelY = 129, kLabelStep = 39;  // the draw's label rows: y of row 0, and the step

// The labels' sprites: sheet 14 (spr.afs entry 34).
inline constexpr const char* kSprArchive = "spr.afs";
inline constexpr uint32_t kSprOptions = 34;
inline constexpr uint32_t kSheetPointers = 0x82C77D08;
inline constexpr uint32_t kOptionsSheet = 14;
inline constexpr uint32_t kOptionsTable = 0x82C72DE8;  // what *(kSheetPointers + 56) holds in the image
inline constexpr uint32_t kOptionsRecords = 108;
inline constexpr uint32_t kRecordSize = 12;
inline constexpr uint32_t kPcLabel = 0xE006C;  // sheet 14 record 108: PC SETTINGS in image 4
inline constexpr uint32_t kPcGlow = 0xE006D;   // record 109: its glowing copy, image 9
inline constexpr uint32_t kCellY = 322, kCellHeight = 46, kCellX = 197, kCellWidth = 315;  // the 8th cell of images 4, 9

// The sprite the copied draw shows for category row `row` (0-7) whose sprite in the game's numbering would be
// base + row: row 6 is PC SETTINGS (kPcGlow when glow, else kPcLabel), row 7 is the game's row 6 (EXIT).
uint32_t RowSprite(uint32_t base, uint32_t row, bool glow);
// The category row's help when it is ours: row kPcRow's text in the language (0-7; past 7 English), else nothing.
std::u16string RowHelpText(uint32_t language);

// ---- The art (spr.afs) ----

// Writes "PC SETTINGS" into the 8th cell of images 4 and 9 of the OPTIONS sprite file (spr.afs entry 34). "" or why not
// (the file is then unchanged).
std::string ComposeLabel(std::vector<uint8_t>* xpr);
// spr.afs with entry 34 replaced, on top of `over` (the overlay spr.afs is already served through) or the game folder's
// own spr.afs; null with *error when it cannot be composed.
std::shared_ptr<const afs::Overlay> BuildArt(const std::filesystem::path& game_root, std::shared_ptr<const afs::Overlay> over,
                                             std::string* error);
std::shared_ptr<const afs::Overlay> BuildArtFrom(std::shared_ptr<const afs::Source> spr, std::string* error);

// One setting: its label, its choices (none for an action row), the help line, and the app's reading and change.
struct Row {
  std::string label;
  std::vector<std::string> choices;  // empty: an action (A runs act)
  std::string help;
  std::function<int()> get;            // the current choice (clamped)
  std::function<void(int)> set;        // a new choice, from the game thread: the app defers its work
  std::function<void()> act;           // an action row's A
};
struct Page {
  std::string name;  // its row in the category list
  std::string help;
  std::vector<Row> rows;
};

// The app's pages, once, before Install (rows past kMaxRows are dropped, with a line in the result of Install).
void SetPages(std::vector<Page> pages);
// The category list's last row: an action (the app opens its Esc menu). Empty label: no such row.
void SetMoreRow(Row row);

// Whether page 7's drawers, rows and texts can be installed: page 7's drawers are 0, page 8's are kPage8Enter /
// kPage8Draw, page 8's widget names page 8, and sheet 14's table and its category records are as measured. "" or why
// not. Nothing is written.
std::string CheckGuest(const GuestBytes& guest);
using AllocFn = std::function<uint32_t(uint32_t size)>;
// Writes the texts (the page's and the row's help), the widget, the values array and sheet 14's extended table, then the
// sheet pointer and page 7's drawers. "" or why not (nothing the game reads changed).
std::string Install(const GuestBytes& guest, const AllocFn& alloc);
bool Installed();
void ResetForTest();
uint32_t Widget();  // page 7's widget, 0 before Install
uint32_t Values();  // page 7's values array (halves), 0 before Install
uint32_t Scratch();  // a half for sub_8251C4F0, 0 before Install
// The row's help (UTF-16BE) for sub_82388170's language word (255: the game's language), 0 before Install.
uint32_t RowHelpString(const GuestBytes& guest, uint32_t language);

// ---- What page 7 shows (game thread) ----

// Whether page 7 is open now (the page word is 7).
bool Open(const GuestBytes& guest);
// Whether a draw call made from page 7's drawer slot or page 8's is page 7's: page 7 is the page or the drawn page.
bool DrawsPage7(const GuestBytes& guest);

uint32_t RowCount();     // rows of the list shown (the category list or a page)
uint32_t ValueMask();    // bit r: row r has choices
// The text of row r's label, of the value of the valued row whose encoded value is v, of row r's help; 0 if none.
uint32_t LabelText(uint32_t row);
uint32_t ValueText(uint32_t encoded);
uint32_t HelpText(uint32_t row);
// Fills the values array (one half per valued row, (row << 8) | choice) from the rows' get().
void WriteValues(const GuestBytes& guest);

// One frame of page 7's handler, after the game's helpers gave their answers for this frame:
struct Input {
  uint32_t cursor = 0;            // after sub_8251C2D0
  bool back = false;              // sub_8251CA28
  bool confirm = false;           // sub_8251CF68
  std::optional<uint32_t> value;  // sub_8251C4F0's new value for the cursor's row, when it changed
};
enum class Outcome { kStay, kEnterPage, kLeavePage, kLeaveToCategories, kAction };
// What happened: the list shown and the cursor to set. kLeaveToCategories: B on the first list, back to OPTIONS' own
// category list (the hook writes page 0 and depth 0, as the game's pages do; the category cursor stays on PC SETTINGS).
struct Result {
  Outcome outcome = Outcome::kStay;
  uint32_t cursor = 0;
};
Result Step(const Input& in);
// The choice count of the cursor's row (0: no choices) and its current choice, for sub_8251C4F0.
uint32_t Choices(uint32_t row);
uint32_t Current(uint32_t row);
// -1 on the category list, else the page shown.
int Shown();
// Back to the first list (the game opens page 7 from the category list; host tests).
void ResetNav();

// UTF-16 of a text as written to guest memory (exposed for the tests).
std::u16string Utf16(const std::string& text);

}  // namespace doa4::pc_settings
