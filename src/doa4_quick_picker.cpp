#include "doa4_quick_picker.h"

#include <algorithm>
#include <array>
#include <vector>

#include "doa4_random_costume.h"
#include "doa4_random_costume_slot.h"

namespace doa4::quick_picker {

void Reset(State& s) {
  s.doa2u = doa2u_select::Player{};
  s.costume_prev = 0;
  s.list_prev = 0;
  s.from_open_list = false;
  s.confirm_button = 0;
}

uint32_t CostumeCountFor(uint8_t character, const rpo::gate::RetailSelect& s, const rpo::gate::RetailMax& max,
                         const rpo::catalog::Catalog* own_cat) {
  if (rpo::gate::FixedOpen(character, s)) {
    const uint8_t retail = character < max.count ? max.by_character[character] : uint8_t(0);
    const uint8_t total = rpo::catalog::TotalCountFor(own_cat, character, retail);
    return std::clamp<uint32_t>(total, 1u, 255u);
  }
  const uint8_t fixed = rpo::gate::FixedCount(character, s, max);
  return std::max<uint32_t>(1u, fixed);
}

uint32_t PickerCountWithRandom(uint32_t actual_count) {
  return random_costume_slot::ListCountWithRandom(actual_count);
}

uint8_t ConfirmButtonFromPressed(uint32_t pressed) {
  const std::optional<int> button = doa2u_select::ConfirmButton(pressed);
  return (button && *button >= 0 && *button <= 3) ? uint8_t(*button) : uint8_t(0);
}

rpo::gate::FixedPick RollRandomPick(const rpo::gate::RetailSelect& s, const rpo::gate::RetailMax& max,
                                    const rpo::catalog::Catalog* own_cat, const std::function<uint32_t()>& draw31) {
  std::vector<uint8_t> open;
  open.reserve(rpo::gate::kGridCells);
  std::array<bool, rpo::catalog::kCharCount> seen{};
  for (size_t i = 0; i < rpo::gate::kGridCells; ++i) {
    const uint8_t c = s.cells[i * rpo::gate::kCellBytes];
    if (c < rpo::catalog::kCharCount && !seen[c] && rpo::gate::FixedOpen(c, s)) {
      seen[c] = true;
      open.push_back(c);
    }
  }
  if (open.empty()) return {5, 0};
  const uint32_t char_idx = random_costume::UniformBelow(uint32_t(open.size()), draw31);
  const uint8_t character = open[char_idx];
  const uint32_t count = CostumeCountFor(character, s, max, own_cat);
  const uint32_t costume = random_costume::UniformBelow(count, draw31);
  return {character, costume};
}

doa2u_select::SelectStep HandleCostumeInput(State& s, int character, int costume, const doa2u_select::Dims* dims,
                                            uint32_t pressed, const std::function<bool()>& direction_step,
                                            const std::function<void()>& original,
                                            const std::function<void()>& opened, uint32_t taken_rows) {
  doa2u_select::Players players{};
  players[0] = s.doa2u;
  const doa2u_select::Dims* effective_dims =
      (character >= 0 && character < int(rpo::catalog::kCharCount)) ? dims : nullptr;
  const doa2u_select::SelectFrame frame{0, costume, pressed, effective_dims, taken_rows};
  const doa2u_select::SelectStep step = doa2u_select::OnSelect(players, frame, direction_step, original, opened);
  s.doa2u = players[0];
  if (step == doa2u_select::SelectStep::kOpened) s.from_open_list = false;
  return step;
}

doa2u_select::ListStep HandleOpenListInput(State& s, int step, uint32_t pressed, const doa2u_select::Dims* dims,
                                           const std::function<void(uint32_t)>& sound,
                                           const std::function<void()>& preview,
                                           const std::function<void(int)>& commit, uint32_t taken_rows) {
  const doa2u_select::ListStep result = doa2u_select::OnOpenList(
      s.doa2u, step, pressed, dims, sound, preview,
      [&](int folded) {
        s.from_open_list = true;
        if (commit) commit(folded);
      },
      taken_rows);
  if (result == doa2u_select::ListStep::kClosed || result == doa2u_select::ListStep::kDropped) {
    s.from_open_list = false;
  }
  return result;
}

int ResolveCommitVariant(State& s, int game_variant, const doa2u_select::Dims* dims, bool from_open_list) {
  s.doa2u.open = false;
  s.from_open_list = false;
  s.confirm_button = 0;
  if (from_open_list) return game_variant;
  if (dims != nullptr && dims->rows == 1 && dims->underwear > 1) {
    int button = -1;
    if (game_variant >= 0 && game_variant <= 3) {
      button = game_variant;
    } else if (game_variant >= 4 && game_variant <= 9) {
      // Lei Fang Y + shoulder/trigger held variants map to the Y button (matching doa2u_select::ConfirmVariant).
      button = 2;
    }
    if (button < 0) return 0;
    return doa2u_select::Underwear(doa2u_select::kButtonBit[size_t(button)], dims->underwear);
  }
  return game_variant;
}

select_window::ListView DrawerWindow(State& s, uint32_t costume_cursor, uint32_t costume_count,
                                     const doa2u_select::Dims* open_dims) {
  const bool open = s.doa2u.open && open_dims != nullptr && open_dims->rows > 1;
  const uint32_t rows = open ? uint32_t(open_dims->rows) : 0u;
  const uint32_t list_cursor = (open && s.doa2u.cursor >= 0) ? uint32_t(s.doa2u.cursor) : 0u;
  const select_window::ListView view =
      select_window::ListWindow(open, list_cursor, rows, s.list_prev, costume_cursor, costume_count, s.costume_prev);
  s.costume_prev = view.costume_previous;
  s.list_prev = view.list_previous;
  return view;
}

int CostumeDirectionStep(uint32_t held, uint32_t dir_repeat) {
  const bool stick = (held & 0xF0000u) != 0;
  const bool left = (dir_repeat & (stick ? 0x40000u : 0x4u)) != 0;
  const bool right = (dir_repeat & (stick ? 0x80000u : 0x8u)) != 0;
  if (left) return -1;
  if (right) return +1;
  return 0;
}

int ListDirectionStep(uint32_t held, uint32_t dir_repeat) {
  const bool stick = (held & 0xF0000u) != 0;
  const bool left = (dir_repeat & (stick ? 0x40000u : 0x4u)) != 0;
  const bool right = (dir_repeat & (stick ? 0x80000u : 0x8u)) != 0;
  const bool up = (dir_repeat & (stick ? 0x10000u : 0x1u)) != 0;
  const bool down = (dir_repeat & (stick ? 0x20000u : 0x2u)) != 0;
  if (left || up) return -1;
  if (right || down) return +1;
  return 0;
}

bool NeedsCustomLabel(uint32_t costume, const State& s, const doa2u_select::Dims* open_dims, uint32_t list_count) {
  if (s.doa2u.open && open_dims != nullptr && open_dims->rows > 1) return true;
  if (random_costume_slot::IsRandomCursor(costume, list_count)) return true;
  return costume >= kNativeSpriteLimit;
}

std::string LabelText(uint32_t costume, const State& s, const doa2u_select::Dims* open_dims, uint32_t list_count) {
  if (s.doa2u.open && open_dims != nullptr && open_dims->rows > 1) {
    const int cur = std::clamp(s.doa2u.cursor, 0, open_dims->rows - 1);
    return "STYLE " + std::to_string(cur + 1) + "/" + std::to_string(open_dims->rows);
  }
  if (random_costume_slot::IsRandomCursor(costume, list_count)) return "RANDOM";
  return "COS. " + std::to_string(costume + 1u);
}

uint32_t InitialCostume(uint32_t character, uint32_t prev_saved_char, uint32_t prev_saved_cos, uint32_t count,
                        const std::function<bool(uint32_t)>& is_duplicate) {
  const uint32_t safe_count = std::max<uint32_t>(1u, count);
  uint32_t cos = (prev_saved_char == character && prev_saved_cos < safe_count) ? prev_saved_cos : 0u;
  if (safe_count > 1u && is_duplicate && is_duplicate(cos)) {
    cos = (cos + 1u) % safe_count;
  }
  return cos;
}

}  // namespace doa4::quick_picker
