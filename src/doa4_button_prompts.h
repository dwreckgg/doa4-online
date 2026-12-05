// Button prompts: the game's Xbox button pictures replaced by PlayStation, Nintendo Switch or Steam Controller buttons
// (Esc menu > Controls > Button prompts; applies at the next start).
//
// What the game draws (measured 2026-12-05 on the retail files, sprite tables read from default.xex at 0x82C77D08):
// - spBase.xpr (spr.afs entry 1, sprite sheet 0): image 12 (256x64, 8888) holds A, B, X and Y as 46x46 balls at
//   x = 0, 46, 92, 138 (sprites 190-193); image 13 (256x128, 8888) holds the LB, RB, LT and RT plates as 80x51 cells at
//   (0,0), (80,0), (160,0), (0,51) (sprites 194-197 and 200-203). Every screen that puts a button in its text draws these.
// - spCmdlst.xpr (spr.afs entry 42, sprite sheet 20), the Command List: image 2 (texture 4, 128x128 k_8) holds letterless
//   green, red, blue and yellow balls and the RB, LB, RT, LT plates in 42x34 cells; images 3, 4 and 5 (textures 6, 8, 10)
//   hold the white letters drawn over the balls (A, B, X in the top row, Y in the middle of the second row), plain, with one
//   chevron and with two; the bare chevrons are texture 10's cells (42,68) and (84,68). Images 12 and 13 (textures 24 and
//   26, 64x64) are the small green/red and blue/yellow dots in three pressed states.
//
// What this does: the chosen style is composed once at start-up from the player's own copies of those two files and the
// PlayStation, Switch and Steam Deck icons of Kenney's "Input Prompts" (CC0, assets/button_prompts, packed into
// doa4_button_prompt_icons.inc by tools/make_button_prompt_icons.py), and spr.afs is served with entries 1 and 42
// replaced (afs::Overlay; nothing is written to disk). Each ball and plate is measured where the game has it, cleared and
// given the icon, fitted into the same box; sizes, formats and layout stay the game's, so every sprite record still
// points at the right picture:
// - PlayStation: cross (A), circle (B), square (X) and triangle (Y), on coloured discs (DualShock 4 colours) or white
//   ones (DualSense); L1, R1, L2, R2 for the plates.
// - Nintendo Switch: the button in the same place on a Switch pad (A shows B, B shows A, X shows Y, Y shows X); L, R,
//   ZL, ZR for the plates.
// - Steam Controller (the 2026 one, which has the Steam Deck's buttons): A, B, X, Y in the Xbox places, as white discs
//   (Kenney's Steam Deck icons); L1, R1, L2, R2 for the plates, as Valve names them on the Deck and this controller.
// The Command List's letters over the balls are cleared (its chevrons stay) and its dots are recoloured to match (the
// DualShock 4 icon colours, or white for DualSense, Switch and Steam). The controller pictures of the Button
// Config screen (spOptkey.xpr) stay the Xbox pad.
//
// Only pictures change: no sprite record, no table in .data, nothing the netplay check hashes (the textures sit in the
// game's own allocations, outside .data), so two players may use different prompts in one session.
// Pure C++ over byte buffers and afs::Source (no rex includes), so host tests build it.

#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "doa4_afs_overlay.h"

namespace doa4::prompts {

enum class Style : uint8_t { kXbox, kPlayStation, kPlayStationWhite, kSwitch, kSteam };

struct Choice {
  Style style;
  const char* value;  // the doa4_button_prompts setting
  const char* label;  // the Esc menu's dropdown
};
inline constexpr std::array<Choice, 5> kChoices{{
    {Style::kXbox, "xbox", "Xbox (the game's own)"},
    {Style::kPlayStation, "playstation", "PlayStation (DualShock 4 colours)"},
    {Style::kPlayStationWhite, "playstation_white", "PlayStation (DualSense white)"},
    {Style::kSwitch, "switch", "Nintendo Switch"},
    {Style::kSteam, "steam", "Steam Controller"},
}};

// The style a setting names; anything else (an empty or misspelt value) is the game's own Xbox prompts.
Style FromSetting(std::string_view value);
const Choice& ChoiceOf(Style style);

inline constexpr const char* kSprArchive = "spr.afs";
inline constexpr uint32_t kSprBase = 1;     // spBase.xpr
inline constexpr uint32_t kSprCmdlst = 42;  // spCmdlst.xpr

// spBase.xpr with `style`'s icons (images 12 and 13 only); "" or why not, and then the file is untouched. kXbox changes
// nothing.
std::string RestyleBase(std::vector<uint8_t>* xpr, Style style);
// spCmdlst.xpr with `style`'s icons (textures 4, 6, 8, 10, 24, 26 and their palettes only); "" or why not, and then the
// file is untouched. kXbox changes nothing.
std::string RestyleCmdlst(std::vector<uint8_t>* xpr, Style style);

// spr.afs with entries 1 and 42 redrawn, or null. `over`: the overlay spr.afs is already served through (the title
// word's), redrawn on top of; null: the game folder's own spr.afs. A file that cannot be redrawn keeps the game's own
// pictures and is named in *notes (the other one is still redrawn). Null with *error when the archive itself fails;
// null with an empty *error for kXbox or when neither file could be redrawn.
std::shared_ptr<const afs::Overlay> BuildOverlay(const std::filesystem::path& game_root,
                                                 std::shared_ptr<const afs::Overlay> over, Style style,
                                                 std::vector<std::string>* notes, std::string* error);
// The same over any archive source (host tests).
std::shared_ptr<const afs::Overlay> BuildOverlayFrom(std::shared_ptr<const afs::Source> spr, Style style,
                                                     std::vector<std::string>* notes, std::string* error);

// For host tests: a w x h cell (RGBA bytes, row by row) redrawn with the built-in icon `icon` (its file stem, such as
// "switch_button_b") as a restyle draws it there: the cell's art measured, cleared and the icon fitted into its box.
// Empty when no icon has that name, the cell is not w x h, or it holds no art.
std::vector<uint8_t> DrawIconInCell(std::string_view icon, const std::vector<uint8_t>& cell_rgba, int w, int h);

// The style this process started with: set once by the app at start-up, read by the Esc menu, which offers a restart
// while the saved setting differs. kXbox until set.
void SetRunning(Style style);
Style Running();

}  // namespace doa4::prompts
