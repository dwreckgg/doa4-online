// Host unit tests for doa4::acc_select (Task 6: Level 3 HEAD/EYES/FEET select state machine).

#include "../../src/doa4_acc_select.h"

#include <cstdio>
#include <string>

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

namespace acc = doa4::acc;
namespace acc_sel = doa4::acc_select;

namespace {

void Group(const char* name) {
  std::printf("group %s\n", name);
  std::fflush(stdout);
}

void TestShouldOpenAccessories() {
  Group("ShouldOpenAccessories");
  // Review Focus #5: both multi-color and 1-color DOAX2 suits open Level 3 when runtime active.
  CHECK(acc_sel::ShouldOpenAccessories(true, true) == true);
  // Non-DOAX2 costumes (retail DOA4, DOA2U, DOA3, colour-generator) bypass Level 3.
  CHECK(acc_sel::ShouldOpenAccessories(false, true) == false);
  // DOAX2 suit with no accessory pack loaded bypasses Level 3.
  CHECK(acc_sel::ShouldOpenAccessories(true, false) == false);
  CHECK(acc_sel::ShouldOpenAccessories(false, false) == false);
  // Inside a DOA ONLINE room, Phase 1 Level 3 is gated off even for valid DOAX2 suits.
  CHECK(acc_sel::ShouldOpenAccessories(true, true, /*online_room=*/true) == false);
  CHECK(acc_sel::ShouldOpenAccessories(true, true, /*online_room=*/false) == true);
}

void TestOnlineRoomClearAndOneByUPreview() {
  Group("OnlineRoomClearAndOneByUPreview");
  std::array<acc_sel::AccPlayerState, 4> players{};
  acc_sel::OpenLevel3(players[0], false);
  acc_sel::OpenLevel3(players[2], true);
  acc_sel::StepLevel3(players[0], 0, 1, 0, 100);
  CHECK(players[0].open && players[2].open);
  acc_sel::ClearAllPlayers(players);
  for (const auto& p : players) {
    CHECK(!p.open && !p.from_color_list && p.rows[0].design == 0);
  }

  // Finding 4: 1 x U (from_color_list == false) live Level 3 preview supplies pending.variant when active.
  CHECK(acc_sel::PendingLevel3PreviewVariant(false, true, false, 10, 3, 2, 10, 3) == std::optional<int>(2));
  // Mismatched char/costume, from_color_list == true, inactive, or inside online room must return nullopt.
  CHECK(!acc_sel::PendingLevel3PreviewVariant(false, true, false, 10, 3, 2, 11, 3).has_value());
  CHECK(!acc_sel::PendingLevel3PreviewVariant(false, true, false, 10, 3, 2, 10, 4).has_value());
  CHECK(!acc_sel::PendingLevel3PreviewVariant(false, true, true, 10, 3, 2, 10, 3).has_value());
  CHECK(!acc_sel::PendingLevel3PreviewVariant(false, false, false, 10, 3, 2, 10, 3).has_value());
  CHECK(!acc_sel::PendingLevel3PreviewVariant(true, true, false, 10, 3, 2, 10, 3).has_value());
}

void TestFormatRowLabel() {
  Group("FormatRowLabel");
  CHECK(acc_sel::FormatRowLabel(acc::Category::kHead, acc_sel::RowState{0, 1}) == "HEAD");
  CHECK(acc_sel::FormatRowLabel(acc::Category::kEyes, acc_sel::RowState{0, 1}) == "EYES");
  CHECK(acc_sel::FormatRowLabel(acc::Category::kFeet, acc_sel::RowState{0, 1}) == "FEET");

  // 1-color design 9 (crown) in kHead omits "-color".
  CHECK(acc_sel::FormatRowLabel(acc::Category::kHead, acc_sel::RowState{9, 1}) == "HEAD 09");
  // 1-color design 5 in kEyes and selectable FEET 03 (sneakers, real design 9) omit "-color".
  CHECK(acc_sel::FormatRowLabel(acc::Category::kEyes, acc_sel::RowState{5, 1}) == "EYES 05");
  CHECK(acc_sel::FormatRowLabel(acc::Category::kFeet, acc_sel::RowState{3, 1}) == "FEET 03");

  // Multi-color designs include "-<color>".
  CHECK(acc_sel::FormatRowLabel(acc::Category::kHead, acc_sel::RowState{1, 1}) == "HEAD 01-1");
  CHECK(acc_sel::FormatRowLabel(acc::Category::kHead, acc_sel::RowState{1, 5}) == "HEAD 01-5");
  CHECK(acc_sel::FormatRowLabel(acc::Category::kHead, acc_sel::RowState{8, 2}) == "HEAD 08-2");
  CHECK(acc_sel::FormatRowLabel(acc::Category::kEyes, acc_sel::RowState{1, 3}) == "EYES 01-3");
  CHECK(acc_sel::FormatRowLabel(acc::Category::kFeet, acc_sel::RowState{1, 3}) == "FEET 01-3");
  CHECK(acc_sel::FormatRowLabel(acc::Category::kFeet, acc_sel::RowState{2, 2}) == "FEET 02-2");
  CHECK(acc_sel::FormatRowLabel(acc::Category::kFeet, acc_sel::RowState{4, 2}) == "FEET 04-2");
  CHECK(acc_sel::FormatRowLabel(acc::Category::kFeet, acc_sel::RowState{5, 3}) == "FEET 05-3");
}

void TestHeldFeetDesignsHidden() {
  Group("HeldFeetDesignsHidden");
  // Catalogue retains all 18 FEET items (11 designs) so on-disk manifests stay valid,
  // while the picker exposes only the 5 flat-foot designs (real designs 1, 8, 9, 10, 11).
  CHECK(acc::DesignCount(acc::Category::kFeet) == 11);
  CHECK(acc::SelectableDesignCount(acc::Category::kFeet) == 5);
  CHECK(acc::SelectableDesignId(acc::Category::kFeet, 1) == 1);
  CHECK(acc::SelectableDesignId(acc::Category::kFeet, 2) == 8);
  CHECK(acc::SelectableDesignId(acc::Category::kFeet, 3) == 9);
  CHECK(acc::SelectableDesignId(acc::Category::kFeet, 4) == 10);
  CHECK(acc::SelectableDesignId(acc::Category::kFeet, 5) == 11);
  CHECK(acc::SelectableDesignId(acc::Category::kFeet, 6) == 0);

  acc_sel::AccPlayerState st;
  acc_sel::OpenLevel3(st, /*from_color_list=*/true);
  // Move to FEET row (row 2).
  acc_sel::StepLevel3(st, -1, 0, 0, 100);
  CHECK(st.active_row == 2);

  // Step through all 5 selectable designs and every color; verify exact local_ids and that held 4..9 never appear.
  const uint8_t expected_first_ids[5] = {1, 10, 13, 14, 16};
  const uint8_t expected_color_counts[5] = {3, 3, 1, 2, 3};
  for (int i = 0; i < 5; ++i) {
    acc_sel::StepResult r = acc_sel::StepLevel3(st, 0, 1, 0, 200 + i * 10);
    CHECK(st.rows[2].design == uint8_t(i + 1));
    CHECK(r.selection.feet == expected_first_ids[i]);
    CHECK(r.selection.feet < 4 || r.selection.feet > 9);
    for (int c = 1; c < expected_color_counts[i]; ++c) {
      r = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadRB, 200 + i * 10 + c);
      CHECK(r.selection.feet == uint8_t(expected_first_ids[i] + c));
      CHECK(r.selection.feet < 4 || r.selection.feet > 9);
    }
  }
  // One more Right wraps back to 0 (None).
  acc_sel::StepResult wrap = acc_sel::StepLevel3(st, 0, 1, 0, 300);
  CHECK(st.rows[2].design == 0 && wrap.selection.feet == 0);
}

void TestRowNavigationWrap() {
  Group("RowNavigationWrap");
  acc_sel::AccPlayerState st;
  acc_sel::OpenLevel3(st, /*from_color_list=*/true);
  CHECK(st.open);
  CHECK(st.from_color_list);
  CHECK(st.active_row == 0);
  CHECK(st.committed.Empty());

  // Up wraps 0 -> 2 -> 1 -> 0.
  acc_sel::StepResult r = acc_sel::StepLevel3(st, -1, 0, 0, 100);
  CHECK(r.action == acc_sel::Action::kMoved);
  CHECK(r.play_move && !r.play_confirm && !r.play_close);
  CHECK(!r.trigger_preview_now);
  CHECK(st.active_row == 2);

  r = acc_sel::StepLevel3(st, -1, 0, 0, 200);
  CHECK(r.action == acc_sel::Action::kMoved && r.play_move);
  CHECK(st.active_row == 1);

  r = acc_sel::StepLevel3(st, -1, 0, 0, 300);
  CHECK(r.action == acc_sel::Action::kMoved && r.play_move);
  CHECK(st.active_row == 0);

  // Down wraps 0 -> 1 -> 2 -> 0.
  r = acc_sel::StepLevel3(st, 1, 0, 0, 400);
  CHECK(r.action == acc_sel::Action::kMoved && st.active_row == 1);
  r = acc_sel::StepLevel3(st, 1, 0, 0, 500);
  CHECK(r.action == acc_sel::Action::kMoved && st.active_row == 2);
  r = acc_sel::StepLevel3(st, 1, 0, 0, 600);
  CHECK(r.action == acc_sel::Action::kMoved && st.active_row == 0);
}

void TestDesignWrapAndColorCycle() {
  Group("DesignWrapAndColorCycle");
  acc_sel::AccPlayerState st;
  acc_sel::OpenLevel3(st, /*from_color_list=*/false);

  const uint8_t head_designs = acc::DesignCount(acc::Category::kHead);
  CHECK(head_designs == 11);

  // Left from 0 wraps to DesignCount(kHead).
  acc_sel::StepResult r = acc_sel::StepLevel3(st, 0, -1, 0, 100);
  CHECK(r.action == acc_sel::Action::kMoved && r.play_move);
  CHECK(st.rows[0].design == head_designs && st.rows[0].color == 1);
  CHECK(st.preview_dirty && st.preview_due_ms == 180);

  // Right from DesignCount wraps back to 0 (None).
  r = acc_sel::StepLevel3(st, 0, 1, 0, 110);
  CHECK(r.action == acc_sel::Action::kMoved && r.play_move);
  CHECK(st.rows[0].design == 0 && st.rows[0].color == 1);
  CHECK(st.preview_dirty && st.preview_due_ms == 190);

  // LB/RB/X on design 0 is a no-op.
  r = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadX, 120);
  CHECK(r.action == acc_sel::Action::kNone && !r.play_move);
  r = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadLB, 120);
  CHECK(r.action == acc_sel::Action::kNone && !r.play_move);
  r = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadRB, 120);
  CHECK(r.action == acc_sel::Action::kNone && !r.play_move);

  // Step Right -> design 1 (5 colors): X and RB cycle forward, LB cycles backward, wraps 1..5.
  r = acc_sel::StepLevel3(st, 0, 1, 0, 200);
  CHECK(st.rows[0].design == 1 && st.rows[0].color == 1);
  CHECK(acc::ColorCount(acc::Category::kHead, 1) == 5);

  r = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadX, 230);
  CHECK(r.action == acc_sel::Action::kMoved && r.play_move && r.trigger_preview_now);
  CHECK(st.rows[0].color == 2);
  CHECK(!st.preview_dirty);

  r = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadRB, 240);
  CHECK(r.action == acc_sel::Action::kMoved && r.trigger_preview_now);
  CHECK(st.rows[0].color == 3);

  r = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadRB, 250);
  CHECK(st.rows[0].color == 4);
  r = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadRB, 260);
  CHECK(st.rows[0].color == 5);
  r = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadX, 270);
  CHECK(st.rows[0].color == 1);

  r = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadLB, 280);
  CHECK(r.action == acc_sel::Action::kMoved && r.trigger_preview_now);
  CHECK(st.rows[0].color == 5);

  // Changing design via Left/Right resets color back to 1; stepping to 1-color design 11 (Left wrap from 0)
  // makes RB a no-op.
  r = acc_sel::StepLevel3(st, 0, 1, 0, 290);
  CHECK(st.rows[0].design == 2 && st.rows[0].color == 1);
  CHECK(acc::ColorCount(acc::Category::kHead, 2) == 4);
  // Jump to 1-color crown (design 9) via Y -> Left (11) to verify RB no-op on 1-color head design.
  acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadY, 291);
  acc_sel::StepLevel3(st, 0, -1, 0, 292);
  CHECK(st.rows[0].design == 11 && st.rows[0].color == 1);
  CHECK(acc::ColorCount(acc::Category::kHead, 11) == 1);
  r = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadRB, 295);
  CHECK(r.action == acc_sel::Action::kNone && !r.play_move);

  // Y resets active row to design = 0, leaving other rows untouched.
  acc_sel::StepLevel3(st, 1, 0, 0, 300);  // active_row = 1 (EYES)
  acc_sel::StepLevel3(st, 0, 1, 0, 310);  // EYES design 1
  acc_sel::StepLevel3(st, -1, 0, 0, 320); // back to HEAD (design 3)
  r = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadY, 330);
  CHECK(r.action == acc_sel::Action::kMoved && r.play_move && r.trigger_preview_now);
  CHECK(st.rows[0].design == 0 && st.rows[0].color == 1);
  CHECK(st.rows[1].design == 1);
  CHECK(r.selection.head == 0 && r.selection.eyes == 1 && r.selection.feet == 0);

  // Y on already-None row is a no-op.
  r = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadY, 340);
  CHECK(r.action == acc_sel::Action::kNone);
}

void TestDebounceAndReviewFocus4() {
  Group("DebounceAndReviewFocus4");
  acc_sel::AccPlayerState st;
  acc_sel::OpenLevel3(st, /*from_color_list=*/true);

  // Debounce polls at 80 ms.
  acc_sel::StepLevel3(st, 0, 1, 0, 1000);  // HEAD design 1 (local_id 1), due 1080
  acc::AccessorySelection polled{};
  CHECK(!acc_sel::PollPreviewDue(st, 1079, &polled));
  CHECK(st.preview_dirty);

  // Held Right continues scrolling before 1080 -> resets due to 1130.
  acc_sel::StepLevel3(st, 0, 1, 0, 1050);  // HEAD design 2 color 1 (local_id 2), due 1130
  CHECK(!acc_sel::PollPreviewDue(st, 1080, &polled));
  CHECK(acc_sel::PollPreviewDue(st, 1130, &polled));
  CHECK(!st.preview_dirty);
  const acc::AccessoryRecipe* rec2 = acc::FindByDesignColor(acc::Category::kHead, 2, 1);
  CHECK(rec2 != nullptr && polled.head == rec2->id);
  CHECK(!acc_sel::PollPreviewDue(st, 1200, &polled));

  // Review Focus #4 (A confirm): rapid Left/Right steps while preview_dirty == true,
  // then immediate A before 80 ms debounce commits final scrolled design and clears preview_dirty.
  acc_sel::StepLevel3(st, 0, 1, 0, 2000);  // HEAD design 3
  acc_sel::StepLevel3(st, 0, 1, 0, 2015);  // HEAD design 4 (due 2095)
  acc_sel::StepLevel3(st, 0, 1, 0, 2030);  // HEAD design 5 (due 2110)
  CHECK(st.preview_dirty);
  const acc::AccessoryRecipe* rec5 = acc::FindByDesignColor(acc::Category::kHead, 5, 1);
  CHECK(rec5 != nullptr);

  acc_sel::StepResult confirm = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadA, 2040);
  CHECK(confirm.action == acc_sel::Action::kConfirm);
  CHECK(confirm.play_confirm && confirm.trigger_preview_now);
  CHECK(!st.preview_dirty && !st.open);
  CHECK(confirm.selection.head == rec5->id);
  CHECK(st.committed == confirm.selection);
  CHECK(!acc_sel::PollPreviewDue(st, 3000, &polled));

  // Review Focus #4 (B back from multi-color suit): discards pending state and returns kBackToColor.
  acc_sel::OpenLevel3(st, /*from_color_list=*/true);
  acc_sel::StepLevel3(st, 0, 1, 0, 4000);
  acc_sel::StepLevel3(st, 1, 1, 0, 4020);
  CHECK(st.preview_dirty);
  acc_sel::StepResult back_color = acc_sel::StepLevel3(st, 0, 0, acc_sel::kPadBack, 4030);
  CHECK(back_color.action == acc_sel::Action::kBackToColor);
  CHECK(back_color.play_close);
  CHECK(!st.open && !st.preview_dirty);
  CHECK(st.rows[0].design == 0 && st.rows[1].design == 0 && st.committed.Empty());

  // Review Focus #4 (B back from 1-color suit): discards pending state and returns kBackToCostume.
  acc_sel::OpenLevel3(st, /*from_color_list=*/false);
  acc_sel::StepLevel3(st, 0, 1, 0, 5000);
  CHECK(st.preview_dirty);
  acc_sel::StepResult back_costume = acc_sel::StepLevel3(st, 0, 0, 0x20u, 5010);  // raw B bit
  CHECK(back_costume.action == acc_sel::Action::kBackToCostume);
  CHECK(back_costume.play_close);
  CHECK(!st.open && !st.preview_dirty);
  CHECK(st.rows[0].design == 0 && st.committed.Empty());
}

void TestLivePlayersAndInactiveGuard() {
  Group("LivePlayersAndInactiveGuard");
  auto& players = acc_sel::LivePlayers();
  CHECK(players.size() == 4);
  players = {};
  acc_sel::StepResult closed = acc_sel::StepLevel3(players[0], 1, 1, acc_sel::kPadA, 100);
  CHECK(closed.action == acc_sel::Action::kNone);
  acc_sel::OpenLevel3(players[2], true);
  CHECK(players[2].open && !players[0].open);
}

void TestTagPanelsAndNonConfirmReset() {
  Group("TagPanelsAndNonConfirmReset");
  uint8_t preview_table[4 * 8]{};
  preview_table[0 * 8] = 3;
  preview_table[1 * 8] = 1;
  preview_table[2 * 8] = 2;
  preview_table[3 * 8] = 0;
  CHECK(acc_sel::ResolvePreviewSlotFromTable(preview_table, 0u) == 3);
  CHECK(acc_sel::ResolvePreviewSlotFromTable(preview_table, 1u) == 1);
  CHECK(acc_sel::ResolvePreviewSlotFromTable(preview_table, 2u) == 2);
  CHECK(acc_sel::ResolvePreviewSlotFromTable(preview_table, 3u) == 0);
  CHECK(acc_sel::ResolvePreviewSlotFromTable(preview_table, 4u) == -1);
  CHECK(acc_sel::ResolvePreviewSlotFromTable(nullptr, 0u) == -1);
  preview_table[2 * 8] = 4;
  CHECK(acc_sel::ResolvePreviewSlotFromTable(preview_table, 2u) == -1);

  CHECK(acc_sel::ResolveMatchFighterSlot(0u, 0u) == 0);
  CHECK(acc_sel::ResolveMatchFighterSlot(1u, 0u) == 1);
  CHECK(acc_sel::ResolveMatchFighterSlot(2u, 1u) == 2);
  CHECK(acc_sel::ResolveMatchFighterSlot(3u, 1u) == 3);
  CHECK(acc_sel::ResolveMatchFighterSlot(0u, 2u) == -1);

  auto& players = acc_sel::LivePlayers();
  players = {};
  acc_sel::OpenLevel3(players[0], false);
  acc_sel::StepLevel3(players[0], 0, 1, 0, 100);
  acc_sel::OpenLevel3(players[2], /*from_color_list=*/true);
  acc_sel::StepLevel3(players[2], 0, 1, 0, 200);
  CHECK(players[2].open && players[2].from_color_list && players[2].preview_dirty && players[2].rows[0].design == 1);
  acc_sel::ResetPlayer(players, 2);
  CHECK(!players[2].open && !players[2].from_color_list && !players[2].preview_dirty);
  CHECK(players[2].rows[0].design == 0 && players[2].committed.Empty());
  CHECK(players[0].open && players[0].rows[0].design == 1);
  players = {};
}

}  // namespace

int main() {
  TestShouldOpenAccessories();
  TestFormatRowLabel();
  TestHeldFeetDesignsHidden();
  TestRowNavigationWrap();
  TestDesignWrapAndColorCycle();
  TestDebounceAndReviewFocus4();
  TestLivePlayersAndInactiveGuard();
  TestTagPanelsAndNonConfirmReset();
  TestOnlineRoomClearAndOneByUPreview();

  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
