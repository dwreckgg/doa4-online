// Pure logic, constants, and 1280x720 virtual layout for DOA4's native lobby ready-up rules card.
// Standard library only so tests/host/rpo_lobby_rules_host_test.cpp builds without the SDK.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace doa4::rpo::lobby_rules {

// Verified guest addresses (generated/default/dead_or_alive_4_recomp.{159,161,163}.cpp, doa4.bin).
inline constexpr uint32_t kSettingsBlockAddr = 0x833FBF6Cu;      // UiRoomMatchSettings (0x26 bytes, room+4)
inline constexpr size_t kSettingsBlockSize = 38u;
inline constexpr uint32_t kLobbyActiveFlagAddr = 0x82E6F6ACu;    // u8: 1 while on lobby pages (checked by sub_82399CB0)
inline constexpr uint32_t kDialogFlagAddr = 0x830CA810u;         // u32: online dialog / transition busy flag
inline constexpr uint32_t kLobbyScreenStateAddr = 0x830CAC01u;   // u8: 0=browse, 1=room menu, 2..6=popups/dialogs
inline constexpr uint32_t kRoomMenuStateAddr = 0x830CAC05u;      // u8: 0=closed, 1=browsing, 2=running menu item
inline constexpr uint32_t kSysKeyboardOpenAddr = 0x830CAC0Du;    // u8: system keyboard open flag
inline constexpr uint32_t kSettingsPanelOpenAddr = 0x82E754A8u;  // u8: UiRoomSettingsPanel (0x82E753E0) + 200
inline constexpr uint32_t kSettingsViewFadeAddr = 0x82E754ACu;   // sub_824D2810 viewer fade: (1 - +12) * +0 > 0
inline constexpr uint32_t kSaveSlotPtrAddr = 0x83035CC8u;        // u32: non-zero when user profile is loaded
inline constexpr uint32_t kLangByteAddr = 0x82FCC7AFu;           // u8: active language index (0..7)
inline constexpr uint32_t kCanvasVirtWAddr = 0x82C68CC4u;        // u32: active 2D virtual canvas width (sub_823BF868)
inline constexpr uint32_t kCanvasVirtHAddr = 0x82C68CC8u;        // u32: active 2D virtual canvas height (sub_823BF868)
inline constexpr uint32_t kUiScaleXAddr = 0x82C68CECu;           // f32: active 2D UI scale X (sub_82399CB0)
inline constexpr uint32_t kUiScaleYAddr = 0x82C68CF0u;           // f32: active 2D UI scale Y (sub_82399CB0)
inline constexpr uint32_t kLobbyTimerObjAddr = 0x82E6F690u;      // object passed in r3 to sub_824A68D0 (+28 = kLobbyActiveFlagAddr)
inline constexpr uint32_t kWinStreakAddr = 0x833F45B4u;          // s16: crown-holder win streak drawn by sub_8239D4C8 at y=258

// Localized section label pointer tables (8 x u32 UTF-16BE ptr, lang 0..7; r20 = 0x82F53BB8).
inline constexpr uint32_t kLabelRoundsTableAddr = 0x82F575D8u;   // r20 + 14880 ("Match Point")
inline constexpr uint32_t kLabelLifeTableAddr = 0x82F575F8u;     // r20 + 14912 ("Life Gauge")
inline constexpr uint32_t kLabelTimeTableAddr = 0x82F57618u;     // r20 + 14944 ("Round Time")
inline constexpr uint32_t kLangCount = 8u;
inline constexpr uint32_t kLangEnglish = 1u;

// Verified mode / battle / life string IDs (sub_82388170) and sheet-0x0B sprites (r28 = 0x821B6C54).
inline constexpr std::array<uint32_t, 6> kModeStringIds = {468u, 469u, 470u, 471u, 472u, 473u};
inline constexpr std::array<uint32_t, 6> kModeSpriteIds = {
    0x000B0088u,  // Winner-Stays (114x114)
    0x000B0089u,  // Tournament   (114x114)
    0x000B008Au,  // Team Battle  (114x114)
    0x000B008Bu,  // Survival     (114x114)
    0x000B008Cu,  // Loser-Stays  (114x114)
    0x000B008Du,  // Kumite       (114x114)
};
inline constexpr std::array<uint32_t, 2> kBattleStringIds = {474u, 475u};
inline constexpr std::array<uint32_t, 2> kBattleSpriteIds = {
    0x000B0085u,  // Single Battle (90x90)
    0x000B0086u,  // Tag Battle    (90x90)
};
inline constexpr std::array<uint32_t, 5> kLifeStringIds = {476u, 477u, 478u, 479u, 480u};
inline constexpr std::array<uint32_t, 6> kTimerSpriteIds = {
    0x000B0090u,  // 30s      (60x32)
    0x000B0091u,  // 40s      (60x32)
    0x000B0092u,  // 50s      (60x32)
    0x000B0093u,  // 60s      (60x32)
    0x000B0094u,  // 99s      (60x32)
    0x000B0095u,  // No Limit (60x32)
};
inline constexpr uint32_t kRoundPipFilledSprite = 0x000B0081u;  // 36x26
inline constexpr uint32_t kRoundPipEmptySprite = 0x000B0082u;   // 36x26
inline constexpr uint32_t kLifePipFilledSprite = 0x000B0083u;   // 36x26
inline constexpr uint32_t kLifePipEmptySprite = 0x000B0084u;    // 36x26

// 1280x720 virtual coordinate space used by sub_8239D4C8 and sub_824D2810.
inline constexpr float kVirtualWidth = 1280.0f;
inline constexpr float kVirtualHeight = 720.0f;
inline constexpr float kCrownCenterX = 348.0f;  // 0x15C: exact horizontal center of crown holder nameplate & timer
inline constexpr float kMaxBottomY = 590.0f;    // < 82% of 720p, clear of NetOverlay ready bar at 88% (633.6px)
inline constexpr const char* kAlpha152IndicatorText = "Alpha-152: ON";

struct Rules {
  uint8_t game_mode = 0;      // 0..5 (Winner-Stays..Kumite)
  uint8_t battle_type = 0;    // 0..1 (Single, Tag); forced 0 for Team (2) and Survival (3)
  uint8_t rounds_filled = 1;  // 1..rounds_max (matches rounds_table[idx].count; 1 when zeroed for Team/Survival)
  uint8_t rounds_max = 3;     // 2 when (mode != 2 && mode != 3 && battle_type == 1), else 3
  uint8_t life_gauge = 0;     // 0..4 (Smallest..Largest; fills life_gauge + 1 of 5 pips)
  uint8_t time_limit = 0;     // 0..5 (30, 40, 50, 60, 99, No Limit)
  bool alpha152 = false;      // true when room has rpo_alpha152="1"
  bool operator==(const Rules&) const = default;
};

struct SpritePlacement {
  uint32_t sprite_id = 0;
  float cx = 0.0f;
  float cy = 0.0f;
  float scale = 1.0f;
  bool operator==(const SpritePlacement&) const = default;
};

struct TextPlacement {
  float x = 0.0f;
  float y = 0.0f;
  float max_width = 0.0f;
  float scale = 1.0f;
  uint8_t align = 0x10u;  // 0x10 = left-aligned, vertically centered (sub_824D2810 convention)
  bool operator==(const TextPlacement&) const = default;
};

struct RulesCardLayout {
  float panel_cx = 0.0f;
  float panel_cy = 0.0f;
  float panel_w = 0.0f;
  float panel_h = 0.0f;
  float left = 0.0f;
  float top = 0.0f;
  float right = 0.0f;
  float bottom = 0.0f;
  SpritePlacement mode_icon{};
  TextPlacement mode_text{};
  uint32_t mode_string_id = 0;
  SpritePlacement battle_icon{};
  TextPlacement battle_text{};
  uint32_t battle_string_id = 0;
  TextPlacement rounds_label{};
  std::array<SpritePlacement, 3> round_pips{};
  size_t round_pip_count = 0;
  TextPlacement life_label{};
  std::array<SpritePlacement, 5> life_pips{};
  TextPlacement time_label{};
  SpritePlacement timer_icon{};
  bool show_alpha152 = false;
  TextPlacement alpha152_text{};
  bool operator==(const RulesCardLayout&) const = default;
};

// Replicates sub_824D2810 (recomp.159.cpp:5077-5092 & 5563-5586) with safe bounds clamping on short/out-of-range inputs.
Rules DecodeRoomRules(std::span<const uint8_t> settings_block_38);

// Returns true only when online, in a room, on an active lobby screen, with no dialog/menu/settings overlay open.
bool ShouldDrawLobbyRules(bool online, bool in_room, bool lobby_active, bool dialog_open, bool room_menu_open,
                          bool settings_panel_open);

// Returns a safe language table index in [0, 7] (0 when no profile is loaded; English=1 if byte >= 8).
uint32_t ClampLanguageIndex(bool profile_loaded, uint8_t lang_byte);

// Returns true when sub_8239D4C8 draws the native win/loss streak label at y = 258 (0x102) on the left side.
bool IsWinStreakTextVisible(uint8_t game_mode, int16_t win_streak);

// Computes compact native card coordinates in 1280x720 virtual space, centered under the crown holder on the left.
RulesCardLayout ComputeRulesCardLayout(const Rules& rules, bool streak_text_visible = false, bool alpha152 = false);

// Returns the shifted Y anchor (for sub_823934A0 at x = 348) for the lobby countdown timer when the left-side
// rules card is active, or std::nullopt when the mode's native timer position (Tournament / Team) stays untouched.
std::optional<int16_t> ComputeShiftedLobbyTimerY(uint8_t game_mode, bool streak_text_visible);

}  // namespace doa4::rpo::lobby_rules
