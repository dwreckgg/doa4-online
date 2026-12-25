// Pure logic and 1280x720 virtual layout for DOA4's native lobby ready-up rules card.
#include "rpo_lobby_rules.h"

#include <algorithm>

namespace doa4::rpo::lobby_rules {

namespace {

constexpr uint8_t kMaxGameMode = 5u;
constexpr uint8_t kMaxBattleType = 1u;
constexpr uint8_t kMaxRoundsIdx = 2u;
constexpr uint8_t kMaxLifeGauge = 4u;
constexpr uint8_t kMaxTimeLimit = 5u;

constexpr float kPanelCx = kCrownCenterX;  // 348.0f (0x15C), aligned dead-center under crown holder nameplate (84..607)
constexpr float kPanelCyDefault = 270.0f;  // y = 194..346 (56px below crown nameplate bottom 138; clears Tag P2 173)
constexpr float kPanelCyBelowStreak = 370.0f;  // y = 294..446 (clear below native win-streak text at y = 242..276)
constexpr float kPanelCyLoserStays = 236.0f;   // y = 160..312 (Loser-Stays nameplate is at bottom y = 598)
constexpr float kPanelW = 416.0f;
constexpr float kPanelH = 152.0f;
constexpr float kAlphaExtraH = 28.0f;  // extra card height when "Alpha-152: ON" row is appended at the bottom
constexpr float kAlphaRowStepY = 28.0f;
constexpr float kAlphaTextMaxW = 240.0f;

// Row Y offsets relative to panel_cy (matching original 456/490/522/554 around 502).
constexpr float kRow0OffsetY = -46.0f;
constexpr float kRow1OffsetY = -12.0f;
constexpr float kRow2OffsetY = 20.0f;
constexpr float kRow3OffsetY = 52.0f;

constexpr float kLabelX = 162.0f;
constexpr float kLabelMaxW = 180.0f;
constexpr float kLabelScale = 0.68f;

constexpr float kPipScale = 0.68f;
constexpr float kPipStepX = 28.0f;
constexpr float kLastPipCx = 514.0f;  // 5 life pips: 402..514 (right edge ~526 inside panel right 556)

constexpr float kModeIconCx = 178.0f;
constexpr float kModeIconScale = 0.26f;  // 114x114 -> ~29.6x29.6
constexpr float kModeTextX = 200.0f;
constexpr float kModeTextMaxW = 152.0f;
constexpr float kModeTextScale = 0.70f;

constexpr float kBattleIconCx = 372.0f;
constexpr float kBattleIconScale = 0.30f;  // 90x90 -> 27x27
constexpr float kBattleTextX = 392.0f;
constexpr float kBattleTextMaxW = 144.0f;
constexpr float kBattleTextScale = 0.65f;

constexpr float kTimerIconCx = 502.0f;  // 60x32 * 0.78 = 46.8x25 -> right edge ~525.4
constexpr float kTimerIconScale = 0.78f;

// Shifted lobby countdown timer Y anchors passed to sub_823934A0 at x = 348.
// (Native y = 384 renders "TIME 59" at y = 366..429, i.e. top = y - 18, bottom = y + 45.)
constexpr int16_t kShiftedTimerYDefault = 420;      // renders 402..465 (56px below default card bottom 346)
constexpr int16_t kShiftedTimerYBelowStreak = 508;  // renders 490..553 (44px below streak-shifted card bottom 446)
constexpr int16_t kShiftedTimerYLoserStays = 374;   // renders 356..419 (between Loser-Stays card 312 and Losses 459)

}  // namespace

Rules DecodeRoomRules(std::span<const uint8_t> settings_block_38) {
  auto byte_at = [&](size_t idx) -> uint8_t {
    return idx < settings_block_38.size() ? settings_block_38[idx] : uint8_t{0};
  };

  Rules out;
  out.game_mode = std::min<uint8_t>(byte_at(0), kMaxGameMode);
  const bool force_single_rounds_zero = (out.game_mode == 2u || out.game_mode == 3u);

  const uint8_t raw_battle = force_single_rounds_zero ? uint8_t{0} : byte_at(1);
  const uint8_t raw_rounds = force_single_rounds_zero ? uint8_t{0} : static_cast<uint8_t>(byte_at(2) & 0x7Fu);

  out.battle_type = std::min<uint8_t>(raw_battle, kMaxBattleType);
  out.rounds_max = (!force_single_rounds_zero && out.battle_type == 1u) ? uint8_t{2} : uint8_t{3};

  const uint8_t rounds_idx = std::min<uint8_t>(raw_rounds, kMaxRoundsIdx);
  // sub_824D2810 looks up rounds_table[rounds_idx].count (1..3) and loops 0..rounds_max-1.
  out.rounds_filled = std::min<uint8_t>(static_cast<uint8_t>(rounds_idx + 1u), out.rounds_max);

  out.life_gauge = std::min<uint8_t>(byte_at(3), kMaxLifeGauge);
  out.time_limit = std::min<uint8_t>(byte_at(4), kMaxTimeLimit);
  return out;
}

bool ShouldDrawLobbyRules(bool online, bool in_room, bool lobby_active, bool dialog_open, bool room_menu_open,
                          bool settings_panel_open) {
  return online && in_room && lobby_active && !dialog_open && !room_menu_open && !settings_panel_open;
}

uint32_t ClampLanguageIndex(bool profile_loaded, uint8_t lang_byte) {
  if (!profile_loaded) return 0u;
  return lang_byte < kLangCount ? uint32_t{lang_byte} : kLangEnglish;
}

bool IsWinStreakTextVisible(uint8_t game_mode, int16_t win_streak) {
  // Matches sub_8239D4C8 switch on g_ui_RoomMatchPanelMode:
  // mode 0 (Winner-Stays): draws "N Wins" at y=258 only when win_streak > 0.
  // mode 3 (Survival):     always draws "N Wins" at y=258.
  // mode 5 (Kumite):       always draws "N Wins / M Losses" at y=258.
  if (game_mode == 3u || game_mode == 5u) return true;
  if (game_mode == 0u && win_streak > 0) return true;
  return false;
}

std::optional<int16_t> ComputeShiftedLobbyTimerY(uint8_t game_mode, bool streak_text_visible) {
  if (game_mode == 1u || game_mode == 2u) return std::nullopt;
  if (game_mode == 4u) return kShiftedTimerYLoserStays;
  return streak_text_visible ? kShiftedTimerYBelowStreak : kShiftedTimerYDefault;
}

RulesCardLayout ComputeRulesCardLayout(const Rules& rules, bool streak_text_visible, bool alpha152) {
  const uint8_t mode = std::min<uint8_t>(rules.game_mode, kMaxGameMode);
  const bool force_single = (mode == 2u || mode == 3u);
  const uint8_t battle = force_single ? uint8_t{0} : std::min<uint8_t>(rules.battle_type, kMaxBattleType);
  const uint8_t rounds_max = (!force_single && battle == 1u) ? uint8_t{2} : uint8_t{3};
  const uint8_t rounds_filled = std::clamp<uint8_t>(rules.rounds_filled, uint8_t{1}, rounds_max);
  const uint8_t life = std::min<uint8_t>(rules.life_gauge, kMaxLifeGauge);
  const uint8_t life_filled = static_cast<uint8_t>(life + 1u);
  const uint8_t time_idx = std::min<uint8_t>(rules.time_limit, kMaxTimeLimit);
  const bool show_alpha = alpha152 || rules.alpha152;

  float base_cy = kPanelCyDefault;
  if (mode == 4u) {
    base_cy = kPanelCyLoserStays;
  } else if (streak_text_visible && (mode == 0u || mode == 3u || mode == 5u)) {
    base_cy = kPanelCyBelowStreak;
  }

  const float row0_y = base_cy + kRow0OffsetY;
  const float row1_y = base_cy + kRow1OffsetY;
  const float row2_y = base_cy + kRow2OffsetY;
  const float row3_y = base_cy + kRow3OffsetY;
  const float extra_h = show_alpha ? kAlphaExtraH : 0.0f;
  const float panel_h = kPanelH + extra_h;
  const float panel_cy = base_cy + extra_h * 0.5f;

  RulesCardLayout lay;
  lay.panel_cx = kPanelCx;
  lay.panel_cy = panel_cy;
  lay.panel_w = kPanelW;
  lay.panel_h = panel_h;
  lay.left = kPanelCx - kPanelW * 0.5f;
  lay.right = kPanelCx + kPanelW * 0.5f;
  lay.top = panel_cy - panel_h * 0.5f;
  lay.bottom = panel_cy + panel_h * 0.5f;

  lay.mode_icon = {kModeSpriteIds[mode], kModeIconCx, row0_y, kModeIconScale};
  lay.mode_text = {kModeTextX, row0_y, kModeTextMaxW, kModeTextScale, 0x10u};
  lay.mode_string_id = kModeStringIds[mode];

  lay.battle_icon = {kBattleSpriteIds[battle], kBattleIconCx, row0_y, kBattleIconScale};
  lay.battle_text = {kBattleTextX, row0_y, kBattleTextMaxW, kBattleTextScale, 0x10u};
  lay.battle_string_id = kBattleStringIds[battle];

  lay.rounds_label = {kLabelX, row1_y, kLabelMaxW, kLabelScale, 0x10u};
  lay.round_pip_count = rounds_max;
  const float round_start_cx = kLastPipCx - static_cast<float>(rounds_max - 1u) * kPipStepX;
  for (size_t i = 0; i < rounds_max; ++i) {
    const uint32_t sid = (i < rounds_filled) ? kRoundPipFilledSprite : kRoundPipEmptySprite;
    lay.round_pips[i] = {sid, round_start_cx + static_cast<float>(i) * kPipStepX, row1_y, kPipScale};
  }

  lay.life_label = {kLabelX, row2_y, kLabelMaxW, kLabelScale, 0x10u};
  const float life_start_cx = kLastPipCx - 4.0f * kPipStepX;
  for (size_t i = 0; i < lay.life_pips.size(); ++i) {
    const uint32_t sid = (i < life_filled) ? kLifePipFilledSprite : kLifePipEmptySprite;
    lay.life_pips[i] = {sid, life_start_cx + static_cast<float>(i) * kPipStepX, row2_y, kPipScale};
  }

  lay.time_label = {kLabelX, row3_y, kLabelMaxW, kLabelScale, 0x10u};
  lay.timer_icon = {kTimerSpriteIds[time_idx], kTimerIconCx, row3_y, kTimerIconScale};

  if (show_alpha) {
    lay.show_alpha152 = true;
    lay.alpha152_text = {kLabelX, row3_y + kAlphaRowStepY, kAlphaTextMaxW, kLabelScale, 0x10u};
  }

  return lay;
}

}  // namespace doa4::rpo::lobby_rules
