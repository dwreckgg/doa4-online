// Pure C++ Level 3 accessory picker state machine (HEAD, EYES, FEET) for DOAX2 swimsuits.
// Zero SDK/Windows headers; consumed by doa4_doa2u_hooks.cpp, Task 7 overlays, and host tests.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include "doa4_acc_recipe.h"

namespace doa4::acc_select {

inline constexpr int64_t kPreviewDebounceMs = 80;

// DOA4 pad bitmasks in kPadRecords (0x830366E0 + 44 * pad + 8, pressed word).
// Verified against generated/default/dead_or_alive_4_recomp.*.cpp:
//   - kPadA/X/Y/Start/Back in sub_82525200 (0x10/0x40/0x80/0x100/0x220)
//   - kPadLB (0x4000 -> -1) and kPadRB (0x8000 -> +1) in sub_8251C8D0, sub_82530898, sub_8253B550
inline constexpr uint32_t kPadA = 0x10u;
inline constexpr uint32_t kPadB = 0x20u;
inline constexpr uint32_t kPadX = 0x40u;
inline constexpr uint32_t kPadY = 0x80u;
inline constexpr uint32_t kPadStart = 0x100u;
inline constexpr uint32_t kPadBackBit = 0x200u;
inline constexpr uint32_t kPadBack = kPadB | kPadBackBit;
inline constexpr uint32_t kPadLB = 0x4000u;
inline constexpr uint32_t kPadRB = 0x8000u;

struct RowState {
  uint8_t design = 0;  // 0 == None
  uint8_t color = 1;   // 1..ColorCount(category, design)
};

struct AccPlayerState {
  bool open = false;
  bool from_color_list = false;
  uint8_t active_row = 0;  // 0 = HEAD, 1 = EYES, 2 = FEET
  std::array<RowState, 3> rows{};
  bool preview_dirty = false;
  int64_t preview_due_ms = 0;
  acc::AccessorySelection committed{};
};

enum class Action { kNone, kMoved, kConfirm, kBackToColor, kBackToCostume };

struct StepResult {
  Action action = Action::kNone;
  bool play_move = false;
  bool play_confirm = false;
  bool play_close = false;
  bool trigger_preview_now = false;
  acc::AccessorySelection selection{};
};

/// Returns true iff Level 3 accessory picker should open after costume/color confirm.
bool ShouldOpenAccessories(bool is_doax2_suit, bool runtime_active, bool online_room = false);

/// Opens Level 3 for one player slot with all 3 rows reset to None (design = 0).
void OpenLevel3(AccPlayerState& st, bool from_color_list);

/// Resets one player slot's Level 3 state cleanly (open = false, rows/committed cleared).
void ResetPlayer(std::array<AccPlayerState, 4>& players, int player);

/// Resets all 4 player slots' Level 3 state cleanly.
void ClearAllPlayers(std::array<AccPlayerState, 4>& players);

/// Returns the underwear variant to substitute during Level 3 preview lookup when DOA2U Level 2 preview
/// substitution returned std::nullopt (covers 1 x U outfits entered directly from Level 1).
std::optional<int> PendingLevel3PreviewVariant(bool online_room, bool pending_active, bool from_color_list,
                                               int pending_character, int pending_costume, int pending_variant,
                                               int lookup_character, int lookup_costume);

/// Advances Level 3 state for one frame of controller input (pressed bits + repeat directions).
StepResult StepLevel3(AccPlayerState& st, int vert_step, int horiz_step, uint32_t pressed, int64_t now_ms);

/// Flushes a debounced Left/Right preview selection once now_ms >= preview_due_ms.
bool PollPreviewDue(AccPlayerState& st, int64_t now_ms, acc::AccessorySelection* out);

/// Formats a row plate string: "HEAD" / "HEAD 04" / "HEAD 04-2" (or EYES / FEET).
std::string FormatRowLabel(acc::Category cat, RowState row);

/// Resolves the 1-based local accessory IDs for all 3 rows (0 = None).
acc::AccessorySelection CurrentSelection(const AccPlayerState& st);

/// Live per-player Level 3 state array shared between input hooks and Task 7 HUD overlays.
std::array<AccPlayerState, 4>& LivePlayers();

/// Resolves the physical load slot (0..3) from DOA4's 4x8 preview table at 0x831035D4 for full panel 0..3.
int ResolvePreviewSlotFromTable(const uint8_t* preview_table_4x8, uint32_t panel);

/// Resolves the committed match fighter slot (0..3) from select panel (0..3) and team fighter index (0..1).
int ResolveMatchFighterSlot(uint32_t panel, uint32_t idx);

}  // namespace doa4::acc_select
