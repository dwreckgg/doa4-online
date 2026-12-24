#include "doa4_acc_select.h"

#include <array>
#include <cstdint>
#include <string>

namespace doa4::acc_select {
namespace {

std::array<AccPlayerState, 4> g_players{};

constexpr acc::Category CategoryForRow(uint8_t row) {
  switch (row) {
    case 0: return acc::Category::kHead;
    case 1: return acc::Category::kEyes;
    default: return acc::Category::kFeet;
  }
}

constexpr const char* PrefixForCategory(acc::Category cat) {
  switch (cat) {
    case acc::Category::kHead: return "HEAD";
    case acc::Category::kEyes: return "EYES";
    case acc::Category::kFeet: return "FEET";
  }
  return "HEAD";
}

int WrapIndex(int cur, int delta, int count) {
  if (count <= 0) return 0;
  return ((cur + delta) % count + count) % count;
}

uint8_t ResolveRowId(acc::Category cat, RowState row) {
  if (row.design == 0) return 0;
  const uint8_t real_design = acc::SelectableDesignId(cat, row.design);
  if (real_design == 0) return 0;
  const acc::AccessoryRecipe* rec = acc::FindByDesignColor(cat, real_design, row.color);
  if (rec) return rec->id;
  rec = acc::FindByDesignColor(cat, real_design, 1);
  return rec ? rec->id : 0;
}

void ClearPendingPreview(AccPlayerState& st) {
  st.preview_dirty = false;
  st.preview_due_ms = 0;
}

}  // namespace

bool ShouldOpenAccessories(bool is_doax2_suit, bool runtime_active, bool online_room) {
  return !online_room && is_doax2_suit && runtime_active;
}

void OpenLevel3(AccPlayerState& st, bool from_color_list) {
  st.open = true;
  st.from_color_list = from_color_list;
  st.active_row = 0;
  st.rows = {};
  ClearPendingPreview(st);
  st.committed = {};
}

void ResetPlayer(std::array<AccPlayerState, 4>& players, int player) {
  if (player < 0 || player >= int(players.size())) return;
  players[size_t(player)] = AccPlayerState{};
}

void ClearAllPlayers(std::array<AccPlayerState, 4>& players) {
  for (int p = 0; p < int(players.size()); ++p) {
    ResetPlayer(players, p);
  }
}

std::optional<int> PendingLevel3PreviewVariant(bool online_room, bool pending_active, bool from_color_list,
                                               int pending_character, int pending_costume, int pending_variant,
                                               int lookup_character, int lookup_costume) {
  if (online_room || !pending_active || from_color_list) return std::nullopt;
  if (pending_character != lookup_character || pending_costume != lookup_costume) return std::nullopt;
  return pending_variant;
}

acc::AccessorySelection CurrentSelection(const AccPlayerState& st) {
  return {
      ResolveRowId(acc::Category::kHead, st.rows[0]),
      ResolveRowId(acc::Category::kEyes, st.rows[1]),
      ResolveRowId(acc::Category::kFeet, st.rows[2]),
  };
}

StepResult StepLevel3(AccPlayerState& st, int vert_step, int horiz_step, uint32_t pressed, int64_t now_ms) {
  StepResult res;
  if (!st.open) return res;

  if ((pressed & kPadBack) != 0u) {
    const bool back_to_color = st.from_color_list;
    st = AccPlayerState{};
    res.action = back_to_color ? Action::kBackToColor : Action::kBackToCostume;
    res.play_close = true;
    res.trigger_preview_now = true;
    res.selection = {};
    return res;
  }

  if ((pressed & kPadA) != 0u) {
    const acc::AccessorySelection final_sel = CurrentSelection(st);
    st.committed = final_sel;
    ClearPendingPreview(st);
    st.open = false;
    res.action = Action::kConfirm;
    res.play_confirm = true;
    res.trigger_preview_now = true;
    res.selection = final_sel;
    return res;
  }

  if (vert_step != 0) {
    const int dir = vert_step < 0 ? -1 : 1;
    st.active_row = uint8_t(WrapIndex(int(st.active_row), dir, 3));
    res.action = Action::kMoved;
    res.play_move = true;
    res.selection = CurrentSelection(st);
    return res;
  }

  if (st.active_row >= 3u) st.active_row = 0;
  RowState& row = st.rows[st.active_row];
  const acc::Category cat = CategoryForRow(st.active_row);

  if (horiz_step != 0) {
    const int total = int(acc::SelectableDesignCount(cat)) + 1;  // 0 = None, 1..SelectableDesignCount
    const int dir = horiz_step < 0 ? -1 : 1;
    const uint8_t next_design = uint8_t(WrapIndex(int(row.design), dir, total));
    if (next_design != row.design) {
      row.design = next_design;
      row.color = 1;
      st.preview_dirty = true;
      st.preview_due_ms = now_ms + kPreviewDebounceMs;
      res.action = Action::kMoved;
      res.play_move = true;
      res.selection = CurrentSelection(st);
    }
    return res;
  }

  const int fwd = (pressed & (kPadRB | kPadX)) != 0u ? 1 : 0;
  const int back = (pressed & kPadLB) != 0u ? 1 : 0;
  const int color_delta = fwd - back;
  if (color_delta != 0) {
    if (row.design == 0) return res;
    const uint8_t real_design = acc::SelectableDesignId(cat, row.design);
    const uint8_t cc = real_design ? acc::ColorCount(cat, real_design) : 0;
    if (cc <= 1) return res;
    const int cur = int(row.color > 0 ? row.color : 1) - 1;
    row.color = uint8_t(WrapIndex(cur, color_delta, int(cc)) + 1);
    ClearPendingPreview(st);
    res.action = Action::kMoved;
    res.play_move = true;
    res.trigger_preview_now = true;
    res.selection = CurrentSelection(st);
    return res;
  }

  if ((pressed & kPadY) != 0u) {
    if (row.design == 0) return res;
    row.design = 0;
    row.color = 1;
    ClearPendingPreview(st);
    res.action = Action::kMoved;
    res.play_move = true;
    res.trigger_preview_now = true;
    res.selection = CurrentSelection(st);
    return res;
  }

  return res;
}

bool PollPreviewDue(AccPlayerState& st, int64_t now_ms, acc::AccessorySelection* out) {
  if (!st.open || !st.preview_dirty || now_ms < st.preview_due_ms) return false;
  ClearPendingPreview(st);
  if (out) *out = CurrentSelection(st);
  return true;
}

std::string FormatRowLabel(acc::Category cat, RowState row) {
  std::string out = PrefixForCategory(cat);
  if (row.design == 0) return out;
  out.push_back(' ');
  const uint8_t d = row.design;
  if (d < 100) {
    out.push_back(char('0' + (d / 10)));
    out.push_back(char('0' + (d % 10)));
  } else {
    out += std::to_string(int(d));
  }
  const uint8_t real_design = acc::SelectableDesignId(cat, d);
  const uint8_t cc = real_design ? acc::ColorCount(cat, real_design) : 0;
  if (cc > 1) {
    out.push_back('-');
    out += std::to_string(int(row.color > 0 ? row.color : 1));
  }
  return out;
}

std::array<AccPlayerState, 4>& LivePlayers() { return g_players; }

int ResolvePreviewSlotFromTable(const uint8_t* preview_table_4x8, uint32_t panel) {
  if (preview_table_4x8 == nullptr || panel >= 4u) return -1;
  const uint8_t slot = preview_table_4x8[panel * 8u];
  return slot < 4u ? int(slot) : -1;
}

int ResolveMatchFighterSlot(uint32_t panel, uint32_t idx) {
  const uint32_t team = panel & 1u;
  return (team < 2u && idx < 2u) ? int(idx * 2u + team) : -1;
}

}  // namespace doa4::acc_select
