// Host test for DOA ONLINE lobby ready-up native rules display logic.
// Standard library only; no SDK headers, no files written, no sockets opened.
#include "../../src/retail/rpo_lobby_rules.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <span>

namespace lr = doa4::rpo::lobby_rules;

namespace {

int g_checks = 0;
int g_failures = 0;

void Check(bool cond, const char* msg) {
  ++g_checks;
  if (!cond) {
    ++g_failures;
    std::cerr << "FAIL: " << msg << "\n";
  }
}

std::array<uint8_t, lr::kSettingsBlockSize> MakeBlock(uint8_t mode, uint8_t battle, uint8_t rounds,
                                                      uint8_t life, uint8_t time_limit) {
  std::array<uint8_t, lr::kSettingsBlockSize> b{};
  b[0] = mode;
  b[1] = battle;
  b[2] = rounds;
  b[3] = life;
  b[4] = time_limit;
  return b;
}

void CheckLayoutBounds(const lr::RulesCardLayout& lay, const char* label) {
  Check(lay.panel_w > 0.0f && lay.panel_h > 0.0f, label);
  Check(std::abs(lay.left - (lay.panel_cx - lay.panel_w * 0.5f)) < 0.01f, "left matches cx - w/2");
  Check(std::abs(lay.right - (lay.panel_cx + lay.panel_w * 0.5f)) < 0.01f, "right matches cx + w/2");
  Check(std::abs(lay.top - (lay.panel_cy - lay.panel_h * 0.5f)) < 0.01f, "top matches cy - h/2");
  Check(std::abs(lay.bottom - (lay.panel_cy + lay.panel_h * 0.5f)) < 0.01f, "bottom matches cy + h/2");
  Check(lay.left >= 0.0f && lay.right <= lr::kVirtualWidth, "card horizontal bounds inside 1280");
  Check(lay.top >= 150.0f && lay.bottom < lr::kMaxBottomY,
        "card sits cleanly below crown holder nameplate (138) and above NetOverlay bar (590)");
  Check(std::abs(lay.panel_cx - lr::kCrownCenterX) < 0.01f,
        "card is centered directly under crown holder nameplate (x = 348)");
  Check(lay.right < 620.0f, "card stays strictly on the left half clear of VS center (640)");

  auto inside_card_x = [&](float x) { return x >= lay.left && x <= lay.right; };
  auto inside_card_y = [&](float y) { return y >= lay.top && y <= lay.bottom; };

  Check(inside_card_x(lay.mode_icon.cx) && inside_card_y(lay.mode_icon.cy), "mode icon inside card");
  Check(inside_card_x(lay.mode_text.x) && inside_card_x(lay.mode_text.x + lay.mode_text.max_width),
        "mode text fits horizontally inside card");
  Check(inside_card_x(lay.battle_icon.cx) && inside_card_y(lay.battle_icon.cy), "battle icon inside card");
  Check(inside_card_x(lay.battle_text.x) && inside_card_x(lay.battle_text.x + lay.battle_text.max_width),
        "battle text fits horizontally inside card");
  Check(inside_card_x(lay.rounds_label.x) && inside_card_x(lay.rounds_label.x + lay.rounds_label.max_width),
        "rounds label fits inside card");
  Check(inside_card_x(lay.life_label.x) && inside_card_x(lay.life_label.x + lay.life_label.max_width),
        "life label fits inside card");
  Check(inside_card_x(lay.time_label.x) && inside_card_x(lay.time_label.x + lay.time_label.max_width),
        "time label fits inside card");
  Check(inside_card_x(lay.timer_icon.cx) && inside_card_y(lay.timer_icon.cy), "timer icon inside card");
  Check(lay.round_pip_count == 2u || lay.round_pip_count == 3u, "round pip count is 2 or 3");
  for (size_t i = 0; i < lay.round_pip_count; ++i) {
    Check(inside_card_x(lay.round_pips[i].cx) && inside_card_y(lay.round_pips[i].cy), "round pip inside card");
  }
  for (size_t i = 0; i < lay.life_pips.size(); ++i) {
    Check(inside_card_x(lay.life_pips[i].cx) && inside_card_y(lay.life_pips[i].cy), "life pip inside card");
  }
}

void TestDecodeRoomRules() {
  // Winner-Stays (0), Single (0), 3-round (raw byte 2), Normal life (2), 60s timer (3).
  {
    const auto blk = MakeBlock(0, 0, 2, 2, 3);
    const lr::Rules r = lr::DecodeRoomRules(blk);
    Check(r.game_mode == 0, "winner-stays mode");
    Check(r.battle_type == 0, "single battle type");
    Check(r.rounds_filled == 3, "3 filled rounds");
    Check(r.rounds_max == 3, "single rounds_max == 3");
    Check(r.life_gauge == 2, "normal life gauge index");
    Check(r.time_limit == 3, "60s timer index");
  }

  // Winner-Stays (0), Tag (1), 2-round (raw byte 1 | 0x80 high bit ignored), Large life (3), 99s (4).
  {
    const auto blk = MakeBlock(0, 1, 0x81, 3, 4);
    const lr::Rules r = lr::DecodeRoomRules(blk);
    Check(r.game_mode == 0, "tag winner-stays mode");
    Check(r.battle_type == 1, "tag battle type");
    Check(r.rounds_filled == 2, "2 filled rounds with high bit masked");
    Check(r.rounds_max == 2, "tag rounds_max == 2");
    Check(r.life_gauge == 3, "large life gauge index");
    Check(r.time_limit == 4, "99s timer index");
  }

  // Tag with raw rounds == 2 clamps filled down to rounds_max == 2.
  {
    const auto blk = MakeBlock(4, 1, 2, 4, 5);
    const lr::Rules r = lr::DecodeRoomRules(blk);
    Check(r.game_mode == 4, "loser-stays mode");
    Check(r.battle_type == 1, "tag battle type on loser-stays");
    Check(r.rounds_max == 2, "loser-stays tag rounds_max == 2");
    Check(r.rounds_filled == 2, "rounds_filled clamped to rounds_max");
    Check(r.life_gauge == 4, "largest life gauge");
    Check(r.time_limit == 5, "no-limit timer");
  }

  // Team Battle (mode == 2): zeroes battle_type & raw rounds (rounds_table[0].count == 1), rounds_max == 3.
  {
    const auto blk = MakeBlock(2, 1, 2, 1, 2);
    const lr::Rules r = lr::DecodeRoomRules(blk);
    Check(r.game_mode == 2, "team battle mode");
    Check(r.battle_type == 0, "team battle forces battle_type == 0");
    Check(r.rounds_filled == 1, "team battle zeroes rounds index -> 1 pip (matches sub_824D2810)");
    Check(r.rounds_max == 3, "team battle rounds_max == 3");
    Check(r.life_gauge == 1, "team battle preserves life_gauge");
    Check(r.time_limit == 2, "team battle preserves time_limit");
  }

  // Survival (mode == 3): zeroes battle_type & raw rounds (rounds_table[0].count == 1), rounds_max == 3.
  {
    const auto blk = MakeBlock(3, 1, 2, 0, 0);
    const lr::Rules r = lr::DecodeRoomRules(blk);
    Check(r.game_mode == 3, "survival mode");
    Check(r.battle_type == 0, "survival forces battle_type == 0");
    Check(r.rounds_filled == 1, "survival zeroes rounds index -> 1 pip (matches sub_824D2810)");
    Check(r.rounds_max == 3, "survival rounds_max == 3");
    Check(r.life_gauge == 0, "survival preserves life_gauge");
    Check(r.time_limit == 0, "survival preserves time_limit");
  }

  // Out-of-range byte clamping.
  {
    const auto blk = MakeBlock(99, 7, 0xFF, 42, 200);
    const lr::Rules r = lr::DecodeRoomRules(blk);
    Check(r.game_mode == 5, "game_mode clamped to 5 (Kumite)");
    Check(r.battle_type == 1, "battle_type clamped to 1 (Tag)");
    Check(r.rounds_max == 2, "clamped Tag battle has rounds_max == 2");
    Check(r.rounds_filled == 2, "rounds_filled clamped to rounds_max");
    Check(r.life_gauge == 4, "life_gauge clamped to 4 (Largest)");
    Check(r.time_limit == 5, "time_limit clamped to 5 (No Limit)");
  }

  // Short / empty span safety.
  {
    const lr::Rules empty = lr::DecodeRoomRules({});
    Check(empty.game_mode == 0 && empty.battle_type == 0 && empty.rounds_filled == 1 && empty.rounds_max == 3 &&
              empty.life_gauge == 0 && empty.time_limit == 0,
          "empty span yields safe default rules");
    const std::array<uint8_t, 2> short_blk = {1, 1};
    const lr::Rules sr = lr::DecodeRoomRules(short_blk);
    Check(sr.game_mode == 1 && sr.battle_type == 1 && sr.rounds_filled == 1 && sr.rounds_max == 2 &&
              sr.life_gauge == 0 && sr.time_limit == 0,
          "short span decodes present bytes and defaults missing ones");
  }
}

void TestShouldDrawLobbyRules() {
  Check(lr::ShouldDrawLobbyRules(true, true, true, false, false, false), "draws when online in active clear lobby");
  Check(!lr::ShouldDrawLobbyRules(false, true, true, false, false, false), "hidden offline");
  Check(!lr::ShouldDrawLobbyRules(true, false, true, false, false, false), "hidden when not in room");
  Check(!lr::ShouldDrawLobbyRules(true, true, false, false, false, false), "hidden when lobby inactive");
  Check(!lr::ShouldDrawLobbyRules(true, true, true, true, false, false), "hidden when dialog open");
  Check(!lr::ShouldDrawLobbyRules(true, true, true, false, true, false), "hidden when room menu open");
  Check(!lr::ShouldDrawLobbyRules(true, true, true, false, false, true), "hidden when settings panel open");
}

void TestClampLanguageIndex() {
  Check(lr::ClampLanguageIndex(false, 5) == 0u, "no profile defaults to lang 0");
  Check(lr::ClampLanguageIndex(true, 0) == 0u, "lang 0 kept");
  Check(lr::ClampLanguageIndex(true, 1) == 1u, "lang 1 kept");
  Check(lr::ClampLanguageIndex(true, 7) == 7u, "lang 7 kept");
  Check(lr::ClampLanguageIndex(true, 8) == 1u, "out-of-range lang 8 falls back to English (1)");
  Check(lr::ClampLanguageIndex(true, 255) == 1u, "out-of-range lang 255 falls back to English (1)");
}

void TestComputeRulesCardLayout() {
  // Single 3-round Normal 60s Winner-Stays
  {
    const lr::Rules r = lr::DecodeRoomRules(MakeBlock(0, 0, 2, 2, 3));
    const lr::RulesCardLayout lay = lr::ComputeRulesCardLayout(r);
    CheckLayoutBounds(lay, "single 3-round layout");
    Check(lay.mode_string_id == 468u, "winner-stays string id");
    Check(lay.mode_icon.sprite_id == 0x000B0088u, "winner-stays icon");
    Check(lay.battle_string_id == 474u, "single string id");
    Check(lay.battle_icon.sprite_id == 0x000B0085u, "single icon");
    Check(lay.round_pip_count == 3u, "3 round pips");
    Check(lay.round_pips[0].sprite_id == 0x000B0081u, "round pip 0 filled");
    Check(lay.round_pips[1].sprite_id == 0x000B0081u, "round pip 1 filled");
    Check(lay.round_pips[2].sprite_id == 0x000B0081u, "round pip 2 filled");
    Check(lay.life_pips[0].sprite_id == 0x000B0083u, "life pip 0 filled");
    Check(lay.life_pips[2].sprite_id == 0x000B0083u, "life pip 2 filled");
    Check(lay.life_pips[3].sprite_id == 0x000B0084u, "life pip 3 empty");
    Check(lay.life_pips[4].sprite_id == 0x000B0084u, "life pip 4 empty");
    Check(lay.timer_icon.sprite_id == 0x000B0093u, "60s timer sprite");
  }

  // Tag 1-of-2 rounds Largest No-Limit Tournament
  {
    const lr::Rules r = lr::DecodeRoomRules(MakeBlock(1, 1, 0, 4, 5));
    const lr::RulesCardLayout lay = lr::ComputeRulesCardLayout(r);
    CheckLayoutBounds(lay, "tag 2-max layout");
    Check(lay.mode_string_id == 469u, "tournament string id");
    Check(lay.mode_icon.sprite_id == 0x000B0089u, "tournament icon");
    Check(lay.battle_string_id == 475u, "tag string id");
    Check(lay.battle_icon.sprite_id == 0x000B0086u, "tag icon");
    Check(lay.round_pip_count == 2u, "2 round pips for tag");
    Check(lay.round_pips[0].sprite_id == 0x000B0081u, "tag round pip 0 filled");
    Check(lay.round_pips[1].sprite_id == 0x000B0082u, "tag round pip 1 empty");
    for (size_t i = 0; i < 5u; ++i) {
      Check(lay.life_pips[i].sprite_id == 0x000B0083u, "largest life fills all 5 pips");
    }
    Check(lay.timer_icon.sprite_id == 0x000B0095u, "no-limit timer sprite");
  }

  // Out-of-range Rules struct directly passed to ComputeRulesCardLayout still clamps safely.
  {
    lr::Rules bad{};
    bad.game_mode = 99;
    bad.battle_type = 99;
    bad.rounds_filled = 99;
    bad.rounds_max = 99;
    bad.life_gauge = 99;
    bad.time_limit = 99;
    const lr::RulesCardLayout lay = lr::ComputeRulesCardLayout(bad);
    CheckLayoutBounds(lay, "clamped direct Rules layout");
    Check(lay.mode_string_id == 473u, "clamped mode string id");
    Check(lay.mode_icon.sprite_id == 0x000B008Du, "clamped mode sprite");
    Check(lay.battle_string_id == 475u, "clamped battle string id");
    Check(lay.battle_icon.sprite_id == 0x000B0086u, "clamped battle sprite");
    Check(lay.timer_icon.sprite_id == 0x000B0095u, "clamped timer sprite");
  }

  // Right-edge alignment consistency across 2-pip Tag and 3-pip Single.
  {
    const auto single_lay = lr::ComputeRulesCardLayout(lr::DecodeRoomRules(MakeBlock(0, 0, 2, 2, 3)));
    const auto tag_lay = lr::ComputeRulesCardLayout(lr::DecodeRoomRules(MakeBlock(0, 1, 1, 2, 3)));
    Check(std::abs(single_lay.round_pips[2].cx - tag_lay.round_pips[1].cx) < 0.01f,
          "last round pip right-aligns with life pips");
    Check(std::abs(single_lay.round_pips[2].cx - single_lay.life_pips[4].cx) < 0.01f,
          "round pips right-align with 5th life pip");
  }

  // Left-side streak & timer shifting clearance across modes.
  {
    Check(!lr::IsWinStreakTextVisible(0, 0), "winner-stays 0 wins hides streak text");
    Check(lr::IsWinStreakTextVisible(0, 1), "winner-stays 1+ wins shows streak text");
    Check(lr::IsWinStreakTextVisible(3, 0), "survival always shows streak text");
    Check(lr::IsWinStreakTextVisible(5, 0), "kumite always shows streak text");
    Check(!lr::IsWinStreakTextVisible(4, 3), "loser-stays streak is at bottom y=459, not y=258");

    const auto ws_default = lr::ComputeRulesCardLayout(lr::DecodeRoomRules(MakeBlock(0, 0, 2, 2, 4)), false);
    const auto ws_timer = lr::ComputeShiftedLobbyTimerY(0, false);
    Check(ws_timer.has_value(), "winner-stays shifts timer below left rules card");
    Check(ws_default.top >= 180.0f && (*ws_timer - 18) > static_cast<int>(ws_default.bottom),
          "winner-stays default card clears crown/tag nameplate above and timer below");

    const auto ws_streak = lr::ComputeRulesCardLayout(lr::DecodeRoomRules(MakeBlock(0, 0, 2, 2, 4)), true);
    const auto ws_streak_timer = lr::ComputeShiftedLobbyTimerY(0, true);
    Check(ws_streak_timer.has_value(), "winner-stays with streak shifts timer further down");
    Check(ws_streak.top >= 285.0f, "streak-shifted card clears native win-streak text (y=242..276)");
    Check((*ws_streak_timer - 18) > static_cast<int>(ws_streak.bottom) && (*ws_streak_timer + 45) < 590,
          "streak-shifted timer clears card above and NetOverlay below");

    const auto ls_card = lr::ComputeRulesCardLayout(lr::DecodeRoomRules(MakeBlock(4, 0, 2, 2, 4)), false);
    const auto ls_timer = lr::ComputeShiftedLobbyTimerY(4, false);
    Check(ls_timer.has_value(), "loser-stays shifts timer below card");
    Check((*ls_timer - 18) > static_cast<int>(ls_card.bottom) && (*ls_timer + 45) < 445,
          "loser-stays timer clears card above and bottom Losses text (y=459) below");

    Check(!lr::ComputeShiftedLobbyTimerY(1, false).has_value(), "tournament leaves native timer untouched");
    Check(!lr::ComputeShiftedLobbyTimerY(2, false).has_value(), "team battle leaves native timer untouched");
  }

  // Alpha-152 indicator expands the card cleanly while respecting kMaxBottomY and timer clearance.
  {
    Check(std::string(lr::kAlpha152IndicatorText) == "Alpha-152: ON", "alpha152 indicator copy");
    const lr::Rules base = lr::DecodeRoomRules(MakeBlock(0, 0, 2, 2, 4));
    Check(!base.alpha152, "DecodeRoomRules leaves alpha152 false by default");
    const auto lay_off = lr::ComputeRulesCardLayout(base, false, false);
    Check(!lay_off.show_alpha152, "alpha152 hidden when disabled");

    const auto lay_on = lr::ComputeRulesCardLayout(base, false, true);
    CheckLayoutBounds(lay_on, "winner-stays default with alpha152");
    Check(lay_on.show_alpha152, "alpha152 shown when enabled via parameter");
    Check(lay_on.panel_h > lay_off.panel_h, "alpha152 expands card height");
    Check(std::abs(lay_on.top - lay_off.top) < 0.01f, "alpha152 keeps card top anchored");
    Check(lay_on.alpha152_text.y > lay_on.time_label.y && lay_on.alpha152_text.y < lay_on.bottom,
          "alpha152 text sits below Round Time inside card");
    Check(lay_on.alpha152_text.x >= lay_on.left &&
              lay_on.alpha152_text.x + lay_on.alpha152_text.max_width <= lay_on.right,
          "alpha152 text fits horizontally inside card");
    const auto ws_timer = lr::ComputeShiftedLobbyTimerY(0, false);
    Check(ws_timer.has_value() && (*ws_timer - 18) > static_cast<int>(lay_on.bottom),
          "default alpha152 card clears shifted timer below");

    // Streak-shifted card with Alpha-152 still clears win-streak above, shifted timer below, and kMaxBottomY.
    lr::Rules streak_rules = base;
    streak_rules.alpha152 = true;
    const auto lay_streak = lr::ComputeRulesCardLayout(streak_rules, true);
    CheckLayoutBounds(lay_streak, "winner-stays streak-shifted with rules.alpha152");
    Check(lay_streak.show_alpha152, "rules.alpha152 enables indicator");
    Check(lay_streak.top >= 285.0f, "streak-shifted alpha152 card clears win-streak text");
    Check(lay_streak.bottom <= lr::kMaxBottomY, "streak-shifted alpha152 card respects kMaxBottomY");
    const auto ws_streak_timer = lr::ComputeShiftedLobbyTimerY(0, true);
    Check(ws_streak_timer.has_value() && (*ws_streak_timer - 18) > static_cast<int>(lay_streak.bottom) &&
              (*ws_streak_timer + 45) < 590,
          "streak-shifted alpha152 card clears timer and NetOverlay");

    // Loser-Stays with Alpha-152 still clears shifted timer below.
    const auto lay_ls = lr::ComputeRulesCardLayout(lr::DecodeRoomRules(MakeBlock(4, 0, 2, 2, 4)), false, true);
    CheckLayoutBounds(lay_ls, "loser-stays with alpha152");
    Check(lay_ls.show_alpha152, "loser-stays shows alpha152");
    const auto ls_timer = lr::ComputeShiftedLobbyTimerY(4, false);
    Check(ls_timer.has_value() && (*ls_timer - 18) > static_cast<int>(lay_ls.bottom),
          "loser-stays alpha152 card clears shifted timer below");
  }
}

}  // namespace

int main() {
  TestDecodeRoomRules();
  TestShouldDrawLobbyRules();
  TestClampLanguageIndex();
  TestComputeRulesCardLayout();
  std::printf("%s: %d checks, %d failures\n", g_failures ? "FAILED" : "PASSED", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
