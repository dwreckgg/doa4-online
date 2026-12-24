// Pure per-character Costume Set Filter module (no Windows or SDK/rex headers).
//
// Lets players press Left/Right on character costume select (state 2) to filter a character's
// costume list by source set: ALL -> DOA2U -> DOA3 -> DOA4 -> DOAX2 -> CUSTOM -> ALL (only showing sets
// that actually have costumes for that character, and hiding the filter entirely when a character
// has only one set). While filtered, Up/Down and the appended RANDOM costume slot operate strictly
// within the active set while guest memory (struct[112 + charId] and struct+44) always holds the
// real underlying guest costume index (or real RANDOM cursor index).

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include "doa4_costumes.h"
#include "doa4_library_layout.h"

namespace doa4::costume_filter {

inline constexpr int kCharCount = int(costumes::kCharCount);  // 25
inline constexpr int kPlayers = 4;
inline constexpr size_t kTeamCount = 2;
inline constexpr size_t kTeamMaxSlots = 15;

// True when the Costume Set Filter (Left/Right set cycling, filtered Up/Down, badge, and scoped RANDOM)
// may run for `player`. Disabled for ALL slots during DOA ONLINE shared room select (Winner Stays / Tag /
// Survival): shared select replicates raw controller inputs in lockstep without replicating per-player
// filter categories, so filtering only the local slot diverges local and Host cursors and causes Host's
// Packet 23 to load a different costume than the Joiner picked. Offline play and DOA ONLINE Mode 3
// private select (where each peer sends its chosen model directly in Packet 19) remain enabled.
inline bool SlotFilterAllowed(int player, bool in_shared_room_select) {
  return player >= 0 && player < kPlayers && !in_shared_room_select;
}

enum class Category : uint8_t {
  kAll = 0,
  kDoa4 = 1,
  kDoa2u = 2,
  kDoa3 = 3,
  kDoax2 = 4,
  kCustom = 5,
};

inline constexpr size_t kCategoryCount = 6;

const char* CategoryLabel(Category category);

// Classifies an installed library entry into its costume set category by its source, compared byte for byte:
// doa2u -> DOA2U; doa3 -> DOA3; doax2_suits (library::IsDoax2SuitsSource) -> DOAX2; everything else -> CUSTOM: the colour
// slots (empty source: costumes we made, none of them the game's own) and a player's own pack folder.
Category CategoryForEntry(const library::Entry& entry);

// Whether the accessory picker may open on this entry: yes for the imported swimsuits and for a costume from a player's
// own pack folder; no for the colour slots (empty source), DOA2U and DOA3. The set cannot say it: an own pack and a
// colour slot are both CUSTOM.
bool TakesAccessoriesForEntry(const library::Entry& entry);

// Per-character ownership table mapping each real costume index to its source Category.
// Costumes below retail_max (or out of range) default to Category::kDoa4, except the one a colour slot takes over
// (costumes::Applied::replaced, Alpha-152's red in COS. 2): that list entry is the slot's, so it is CUSTOM.
struct Catalog {
  std::array<std::vector<Category>, kCharCount> owners{};
  // Beside `owners`, index for index: TakesAccessoriesForEntry of the costume's entry, false for the game's own.
  std::array<std::vector<bool>, kCharCount> accessories{};
  bool any_multi_category = false;

  // Returns the category owning real costume index `costume` for `character`.
  Category OwnerOf(int character, uint32_t costume) const;

  // True when real costume index `costume` of `character` takes accessories; false for one out of range.
  bool TakesAccessories(int character, uint32_t costume) const;

  // True when `character` has at least two distinct non-ALL categories within `[0, actual_count)`.
  bool HasMultipleCategories(int character, uint32_t actual_count) const;

  // Ordered cycle of categories for `character` within `[0, actual_count)`:
  // [kAll, kDoa2u?, kDoa3?, kDoa4?, kDoax2?, kCustom?] when HasMultipleCategories is true, else [kAll].
  std::vector<Category> AvailableCategories(int character, uint32_t actual_count) const;

  // Sorted real costume indices in `[0, actual_count)` belonging to `category` (or all of
  // `0 .. actual_count - 1` for kAll).
  std::vector<uint8_t> FilteredCostumes(int character, uint32_t actual_count, Category category) const;

  // Total rows in the filtered list (real costumes in `category`, plus 1 for RANDOM when enabled
  // and the category has at least 1 real costume).
  uint32_t FilteredListCount(int character, uint32_t actual_count, Category category,
                             bool random_slot_enabled) const;

  // Maps a real guest cursor (`struct+44`) into a filtered row index `[0, filtered_list_count)`.
  // When `cursor` is the real RANDOM cursor (`unfiltered_list_count - 1` with random_slot_enabled),
  // maps to the filtered RANDOM row (`filtered_costumes.size()`). Falls back to 0 if not found.
  uint32_t RealToFilteredRow(int character, uint32_t actual_count, uint32_t unfiltered_list_count,
                             Category category, bool random_slot_enabled, uint32_t real_cursor) const;

  // Maps a filtered row index `[0, filtered_list_count)` back to the real guest costume index
  // (or `unfiltered_list_count - 1` for the RANDOM row).
  uint32_t FilteredRowToReal(int character, uint32_t actual_count, uint32_t unfiltered_list_count,
                             Category category, bool random_slot_enabled, uint32_t filtered_row) const;

  // True when `real_cursor` is valid inside `category`: either `real_cursor` is the RANDOM cursor
  // (when `random_slot_enabled`), or `real_cursor < actual_count` and (`category == Category::kAll`
  // or `OwnerOf(character, real_cursor) == category`).
  bool CursorBelongsToCategory(int character, uint32_t actual_count, uint32_t unfiltered_list_count,
                               Category category, bool random_slot_enabled, uint32_t real_cursor) const;

  // Cycles `current` by `delta` (-1 Left, +1 Right) through AvailableCategories, wrapping both ways.
  Category StepCategory(int character, uint32_t actual_count, Category current, int delta) const;

  // Chooses the real guest costume index to highlight immediately after switching to `target`:
  // - If `remembered_real` is set (the player's last cursor in `target` on this character) and is
  //   still valid in `target` (either RANDOM, or a non-duplicate costume in `target`), restores it.
  // - Else if `current_real` is a real costume (not RANDOM) that already belongs to `target`, keeps it.
  // - Otherwise chooses the first costume in `target` (skipping duplicates if `is_duplicate` is
  //   provided and a non-duplicate exists).
  uint32_t LandingCostumeForCategory(int character, uint32_t actual_count, uint32_t unfiltered_list_count,
                                     Category target, bool random_slot_enabled, uint32_t current_real,
                                     const std::function<bool(uint8_t)>& is_duplicate = {},
                                     std::optional<uint32_t> remembered_real = std::nullopt) const;

  // Steps Up (-1) or Down (+1) inside a filtered category's list (+ RANDOM row when enabled),
  // wrapping both ways and skipping duplicate real costumes when `is_duplicate` is provided
  // (the RANDOM row is never treated as a duplicate). Returns the new real guest costume index.
  uint32_t StepFilteredCostume(int character, uint32_t actual_count, uint32_t unfiltered_list_count,
                               Category category, bool random_slot_enabled, uint32_t current_real, int step,
                               const std::function<bool(uint8_t)>& is_duplicate = {}) const;

  // Snapshot of one opposing team's committed slot for duplicate/exhaustion checks.
  struct CommittedEntry {
    uint8_t character = 0xFFu;
    uint8_t costume = 0xFFu;
    Category random_category = Category::kAll;
    uint32_t owner_actual_count = 0u;
  };

  // When a committed RANDOM (0xFE) slot is restricted to a category that has only 1 real costume,
  // returns that sole costume index (it is deterministically claimed); otherwise std::nullopt.
  std::optional<uint8_t> CommittedRandomClaimedCostume(int character, uint32_t actual_count,
                                                       Category committed_cat) const;

  // True when `costume` for `character` is already confirmed by any entry in `opponent_committed`
  // (either directly confirmed as `costume`, or deterministically claimed by a 1-costume RANDOM).
  bool IsCostumeClaimedByCommitted(int character, uint8_t costume,
                                   std::span<const CommittedEntry> opponent_committed) const;

  // True when `category` for `character` has only 1 real costume and that sole costume is already
  // confirmed/claimed by an opposing player (so confirming RANDOM cannot avoid a duplicate).
  bool IsRandomSlotBlocked(int character, uint32_t actual_count, Category category,
                           std::span<const CommittedEntry> opponent_committed) const;
};

// Builds a Catalog from startup Apply results (InstallLobbyCostumes).
// `max_before[c]` is the retail DOA4 costume count for character c before library rows were applied.
Catalog BuildCatalogFromApply(const std::array<uint32_t, costumes::kCharCount>& max_before,
                              std::span<const costumes::Applied> applied,
                              std::span<const size_t> applied_rows,
                              std::span<const library::Entry> list);

// Startup catalog registry (written once during InstallLobbyCostumes, read-only afterwards).
void SetCatalog(Catalog catalog);
void ClearCatalog();
const Catalog& LiveCatalog();
bool AnyFilteredCharacters();

// ---- Per-player active filter state (main/guest thread) ----
struct PlayerState {
  Category category = Category::kAll;
  int character = -1;
  std::array<std::optional<uint32_t>, kCategoryCount> saved_cursor{};
};
using Players = std::array<PlayerState, kPlayers>;

Players& LivePlayers();
void ResetPlayer(Players& players, int player);
void ResetAllPlayers(Players& players);

// Keeps `players[player]` aligned with `character`: if the player switched to a different
// character (or was unset), resets their active category to Category::kAll.
void SyncCharacter(Players& players, int player, int character);

// ---- Guest select struct cursor synchronization (mirrors sub_825265E0 / sub_82525200) ----
// DOA4 stores the cursor costume in three places on each 140-byte select struct:
//   +44  (be32): displayed cursor word
//   +52  (u8[15]): per-slot costume array read by sub_82525C70 when cancelling a selection with B
//   +112 (u8[25]): per-character last cursor costume
inline constexpr uint32_t kSelectTimerOffset = 20u;
inline constexpr uint32_t kSelectSlotIndexOffset = 32u;
inline constexpr uint32_t kSelectCursorWordOffset = 44u;
inline constexpr uint32_t kSelectSlotCostumesOffset = 52u;
inline constexpr uint32_t kSelectCharCostumesOffset = 112u;
inline constexpr uint32_t kSelectStructSize = 140u;

// Writes `new_real` into `select_struct[112 + character]`, `select_struct[52 + min(slot_idx, 14)]`,
// and `select_struct + 44` (be32), and zeroes `select_struct + 20` (be32) when `reset_timer` is true.
void WriteSelectStructCostume(uint8_t* select_struct, int character, uint32_t new_real,
                              bool reset_timer = true);

// ---- Committed RANDOM slot filter tracking (for sub_82523120 & Fight Again rematches) ----
void RecordCommittedRandomCategory(uint8_t team, uint8_t idx, Category category);
Category CommittedRandomCategory(uint8_t team, uint8_t idx);
void ClearCommittedRandomCategories();

// ---- Live overlay badge snapshot & pure coordinate mapping ----
struct OverlayBadge {
  bool visible = false;
  Category category = Category::kAll;
  // Exact portrait box in framebuffer pixels (already ultrawide-narrowed if active).
  float vx = 0.0f;
  float vy = 0.0f;
  float vw = 0.0f;
  float vh = 0.0f;
  float fb_w = 1280.0f;
  float fb_h = 720.0f;
  float uw_scale = 1.0f;  // 1.0 (16:9), 0.75 (21:9), 0.5 (32:9)
  float fade_alpha = 1.0f;
  int64_t updated_ms = 0;
};

struct BadgeRect {
  float box_x = 0.0f;
  float box_y = 0.0f;
  float box_w = 0.0f;
  float box_h = 0.0f;
  float arrow_size = 0.0f;
  float arrow_gap = 0.0f;
  float font_size = 0.0f;
  float ui_scale_x = 1.0f;
  float ui_scale_y = 1.0f;
  bool valid = false;
};

// Maps a portrait box from framebuffer pixels into the presented viewport and computes the
// top-right metallic badge rectangle (just inside the portrait frame, opposite PLAYER 1).
BadgeRect ComputeBadgeRect(const OverlayBadge& badge, float vp_x, float vp_y, float vp_w, float vp_h);

void PublishOverlayBadge(int player, const OverlayBadge& badge);
void HideOverlayBadge(int player);
void HideAllOverlayBadges();
std::array<OverlayBadge, kPlayers> SnapshotOverlayBadges();
void SetOverlayVisibilityCallback(std::function<void(bool)> callback);

}  // namespace doa4::costume_filter
