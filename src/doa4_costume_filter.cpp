// Pure per-character Costume Set Filter module. See doa4_costume_filter.h.

#include "doa4_costume_filter.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

namespace doa4::costume_filter {

namespace {

Catalog g_catalog{};
Players g_players{};
std::array<std::array<std::atomic<uint8_t>, kTeamMaxSlots>, kTeamCount> g_committed_random_cat{};

std::mutex g_overlay_mu;
std::array<OverlayBadge, kPlayers> g_overlay_badges{};
std::function<void(bool)> g_overlay_visibility_cb;
bool g_overlay_any_visible = false;

bool IsRandomCursorLocal(uint32_t cursor, uint32_t unfiltered_list_count, bool random_slot_enabled) {
  return random_slot_enabled && unfiltered_list_count >= 2u && cursor == unfiltered_list_count - 1u;
}

void NotifyOverlayVisibilityLocked(std::function<void(bool)>& cb_out, bool& want_out, bool& should_call) {
  bool any = false;
  for (const OverlayBadge& b : g_overlay_badges) {
    if (b.visible) {
      any = true;
      break;
    }
  }
  if (any != g_overlay_any_visible) {
    g_overlay_any_visible = any;
    cb_out = g_overlay_visibility_cb;
    want_out = any;
    should_call = static_cast<bool>(cb_out);
  }
}

}  // namespace

const char* CategoryLabel(Category category) {
  switch (category) {
    case Category::kAll:
      return "ALL";
    case Category::kDoa4:
      return "DOA4";
    case Category::kDoa2u:
      return "DOA2U";
    case Category::kDoa3:
      return "DOA3";
    case Category::kDoax2:
      return "DOAX2";
    case Category::kCustom:
      return "CUSTOM";
  }
  return "ALL";
}

Category CategoryForEntry(const library::Entry& entry) {
  if (library::IsDoa2uSource(entry.costume.source)) return Category::kDoa2u;
  if (library::IsDoa3Source(entry.costume.source)) return Category::kDoa3;
  if (library::IsDoax2SuitsSource(entry.costume.source)) return Category::kDoax2;
  return Category::kCustom;
}

bool TakesAccessoriesForEntry(const library::Entry& entry) {
  const std::string& source = entry.costume.source;
  return !source.empty() && !library::IsDoa2uSource(source) && !library::IsDoa3Source(source);
}

bool Catalog::TakesAccessories(int character, uint32_t costume) const {
  if (character < 0 || character >= kCharCount) return false;
  const auto& vec = accessories[size_t(character)];
  return costume < vec.size() && vec[costume];
}

Category Catalog::OwnerOf(int character, uint32_t costume) const {
  if (character < 0 || character >= kCharCount) return Category::kDoa4;
  const auto& vec = owners[size_t(character)];
  if (costume >= vec.size()) return Category::kDoa4;
  return vec[costume];
}

bool Catalog::HasMultipleCategories(int character, uint32_t actual_count) const {
  if (character < 0 || character >= kCharCount || actual_count <= 1u) return false;
  std::array<bool, kCategoryCount> seen{};
  int distinct = 0;
  for (uint32_t i = 0; i < actual_count; ++i) {
    const Category c = OwnerOf(character, i);
    const size_t idx = size_t(c);
    if (idx > 0 && idx < kCategoryCount && !seen[idx]) {
      seen[idx] = true;
      ++distinct;
      if (distinct >= 2) return true;
    }
  }
  return false;
}

std::vector<Category> Catalog::AvailableCategories(int character, uint32_t actual_count) const {
  std::vector<Category> out;
  out.push_back(Category::kAll);
  if (character < 0 || character >= kCharCount || actual_count == 0u) return out;

  std::array<bool, kCategoryCount> seen{};
  int distinct = 0;
  for (uint32_t i = 0; i < actual_count; ++i) {
    const Category c = OwnerOf(character, i);
    const size_t idx = size_t(c);
    if (idx > 0 && idx < kCategoryCount && !seen[idx]) {
      seen[idx] = true;
      ++distinct;
    }
  }
  if (distinct < 2) return out;

  static constexpr std::array<Category, kCategoryCount - 1> kOrder = {
      Category::kDoa2u,
      Category::kDoa3,
      Category::kDoa4,
      Category::kDoax2,
      Category::kCustom,
  };
  for (Category c : kOrder) {
    if (seen[size_t(c)]) out.push_back(c);
  }
  return out;
}

std::vector<uint8_t> Catalog::FilteredCostumes(int character, uint32_t actual_count, Category category) const {
  std::vector<uint8_t> out;
  if (character < 0 || character >= kCharCount || actual_count == 0u) return out;
  const uint32_t limit = std::min<uint32_t>(actual_count, 254u);
  out.reserve(limit);
  for (uint32_t i = 0; i < limit; ++i) {
    if (category == Category::kAll || OwnerOf(character, i) == category) {
      out.push_back(static_cast<uint8_t>(i));
    }
  }
  return out;
}

uint32_t Catalog::FilteredListCount(int character, uint32_t actual_count, Category category,
                                    bool random_slot_enabled) const {
  const uint32_t count = uint32_t(FilteredCostumes(character, actual_count, category).size());
  if (count == 0u) return 0u;
  return random_slot_enabled ? (count + 1u) : count;
}

uint32_t Catalog::RealToFilteredRow(int character, uint32_t actual_count, uint32_t unfiltered_list_count,
                                    Category category, bool random_slot_enabled, uint32_t real_cursor) const {
  const std::vector<uint8_t> list = FilteredCostumes(character, actual_count, category);
  if (list.empty()) return 0u;
  if (IsRandomCursorLocal(real_cursor, unfiltered_list_count, random_slot_enabled)) {
    return uint32_t(list.size());
  }
  for (size_t i = 0; i < list.size(); ++i) {
    if (uint32_t(list[i]) == real_cursor) return uint32_t(i);
  }
  return 0u;
}

uint32_t Catalog::FilteredRowToReal(int character, uint32_t actual_count, uint32_t unfiltered_list_count,
                                    Category category, bool random_slot_enabled, uint32_t filtered_row) const {
  const std::vector<uint8_t> list = FilteredCostumes(character, actual_count, category);
  if (list.empty()) return 0u;
  if (random_slot_enabled && filtered_row == uint32_t(list.size()) && unfiltered_list_count >= 2u) {
    return unfiltered_list_count - 1u;
  }
  if (filtered_row < list.size()) return uint32_t(list[filtered_row]);
  return uint32_t(list[0]);
}

bool Catalog::CursorBelongsToCategory(int character, uint32_t actual_count, uint32_t unfiltered_list_count,
                                      Category category, bool random_slot_enabled, uint32_t real_cursor) const {
  if (character < 0 || character >= kCharCount || actual_count == 0u) return false;
  if (IsRandomCursorLocal(real_cursor, unfiltered_list_count, random_slot_enabled)) {
    return !FilteredCostumes(character, actual_count, category).empty();
  }
  const uint32_t limit = std::min<uint32_t>(actual_count, 254u);
  if (real_cursor >= limit) return false;
  return category == Category::kAll || OwnerOf(character, real_cursor) == category;
}

Category Catalog::StepCategory(int character, uint32_t actual_count, Category current, int delta) const {
  const std::vector<Category> avail = AvailableCategories(character, actual_count);
  if (avail.size() <= 1u) return Category::kAll;
  if (delta == 0) {
    const auto it = std::find(avail.begin(), avail.end(), current);
    return it != avail.end() ? current : Category::kAll;
  }
  int idx = 0;
  for (size_t i = 0; i < avail.size(); ++i) {
    if (avail[i] == current) {
      idx = int(i);
      break;
    }
  }
  const int n = int(avail.size());
  const int next = ((idx + delta) % n + n) % n;
  return avail[size_t(next)];
}

uint32_t Catalog::LandingCostumeForCategory(int character, uint32_t actual_count, uint32_t unfiltered_list_count,
                                            Category target, bool random_slot_enabled, uint32_t current_real,
                                            const std::function<bool(uint8_t)>& is_duplicate,
                                            std::optional<uint32_t> remembered_real) const {
  const std::vector<uint8_t> list = FilteredCostumes(character, actual_count, target);
  if (list.empty()) return 0u;

  if (remembered_real.has_value()) {
    const uint32_t rem = *remembered_real;
    if (IsRandomCursorLocal(rem, unfiltered_list_count, random_slot_enabled)) {
      return rem;
    }
    for (uint8_t cos : list) {
      if (uint32_t(cos) == rem) {
        if (!is_duplicate || !is_duplicate(cos)) return rem;
        break;
      }
    }
  }

  const bool on_random = IsRandomCursorLocal(current_real, unfiltered_list_count, random_slot_enabled);
  if (!on_random) {
    for (uint8_t cos : list) {
      if (uint32_t(cos) == current_real) return current_real;
    }
  }

  if (is_duplicate) {
    for (uint8_t cos : list) {
      if (!is_duplicate(cos)) return uint32_t(cos);
    }
  }
  return uint32_t(list[0]);
}

uint32_t Catalog::StepFilteredCostume(int character, uint32_t actual_count, uint32_t unfiltered_list_count,
                                      Category category, bool random_slot_enabled, uint32_t current_real, int step,
                                      const std::function<bool(uint8_t)>& is_duplicate) const {
  const std::vector<uint8_t> list = FilteredCostumes(character, actual_count, category);
  if (list.empty()) return 0u;

  const uint32_t real_count = uint32_t(list.size());
  const uint32_t total_rows = random_slot_enabled ? (real_count + 1u) : real_count;
  if (total_rows <= 1u || step == 0) {
    return FilteredRowToReal(character, actual_count, unfiltered_list_count, category, random_slot_enabled,
                             RealToFilteredRow(character, actual_count, unfiltered_list_count, category,
                                               random_slot_enabled, current_real));
  }

  const int dir = step < 0 ? -1 : 1;
  const int n = int(total_rows);
  int row = int(RealToFilteredRow(character, actual_count, unfiltered_list_count, category, random_slot_enabled,
                                  current_real));

  for (int tries = 0; tries < n; ++tries) {
    row = ((row + dir) % n + n) % n;
    if (random_slot_enabled && uint32_t(row) == real_count) {
      // RANDOM row is never skipped as a duplicate.
      return unfiltered_list_count >= 2u ? (unfiltered_list_count - 1u) : 0u;
    }
    const uint8_t candidate = list[size_t(row)];
    if (!is_duplicate || !is_duplicate(candidate)) {
      return uint32_t(candidate);
    }
  }

  // Fallback if every real costume was marked duplicate: step one row unconditionally.
  const int fallback_row = ((int(RealToFilteredRow(character, actual_count, unfiltered_list_count, category,
                                                   random_slot_enabled, current_real)) +
                             dir) %
                                n +
                            n) %
                           n;
  return FilteredRowToReal(character, actual_count, unfiltered_list_count, category, random_slot_enabled,
                           uint32_t(fallback_row));
}

std::optional<uint8_t> Catalog::CommittedRandomClaimedCostume(int character, uint32_t actual_count,
                                                              Category committed_cat) const {
  const std::vector<uint8_t> list = FilteredCostumes(character, actual_count, committed_cat);
  if (list.size() == 1u) return list[0];
  return std::nullopt;
}

bool Catalog::IsCostumeClaimedByCommitted(int character, uint8_t costume,
                                          std::span<const CommittedEntry> opponent_committed) const {
  if (character < 0 || character >= kCharCount) return false;
  constexpr uint8_t kRandomSentinel = 0xFEu;
  for (const CommittedEntry& e : opponent_committed) {
    if (int(e.character) != character || e.costume == 0xFFu) continue;
    if (e.costume == costume) return true;
    if (e.costume == kRandomSentinel) {
      const std::optional<uint8_t> claimed =
          CommittedRandomClaimedCostume(character, e.owner_actual_count, e.random_category);
      if (claimed && *claimed == costume) return true;
    }
  }
  return false;
}

bool Catalog::IsRandomSlotBlocked(int character, uint32_t actual_count, Category category,
                                  std::span<const CommittedEntry> opponent_committed) const {
  const std::vector<uint8_t> list = FilteredCostumes(character, actual_count, category);
  if (list.size() != 1u) return false;
  return IsCostumeClaimedByCommitted(character, list[0], opponent_committed);
}

Catalog BuildCatalogFromApply(const std::array<uint32_t, costumes::kCharCount>& max_before,
                              std::span<const costumes::Applied> applied,
                              std::span<const size_t> applied_rows,
                              std::span<const library::Entry> list) {
  Catalog out;
  for (int c = 0; c < kCharCount; ++c) {
    out.owners[size_t(c)].assign(max_before[size_t(c)], Category::kDoa4);
    out.accessories[size_t(c)].assign(max_before[size_t(c)], false);
  }
  const size_t n = std::min(applied.size(), applied_rows.size());
  for (size_t j = 0; j < n; ++j) {
    const costumes::Applied& a = applied[j];
    const size_t k = applied_rows[j];
    if (a.character >= costumes::kCharCount || k >= list.size()) continue;
    auto& vec = out.owners[size_t(a.character)];
    auto& accessories = out.accessories[size_t(a.character)];
    if (a.costume >= vec.size()) {
      vec.resize(size_t(a.costume) + 1u, Category::kDoa4);
      accessories.resize(size_t(a.costume) + 1u, false);
    }
    vec[size_t(a.costume)] = CategoryForEntry(list[k]);
    accessories[size_t(a.costume)] = TakesAccessoriesForEntry(list[k]);
  }
  out.any_multi_category = false;
  for (int c = 0; c < kCharCount; ++c) {
    if (out.HasMultipleCategories(c, uint32_t(out.owners[size_t(c)].size()))) {
      out.any_multi_category = true;
      break;
    }
  }
  return out;
}

void SetCatalog(Catalog catalog) { g_catalog = std::move(catalog); }

void ClearCatalog() {
  g_catalog = Catalog{};
  ResetAllPlayers(g_players);
  ClearCommittedRandomCategories();
  HideAllOverlayBadges();
}

const Catalog& LiveCatalog() { return g_catalog; }

bool AnyFilteredCharacters() { return g_catalog.any_multi_category; }

Players& LivePlayers() { return g_players; }

void ResetPlayer(Players& players, int player) {
  if (player >= 0 && player < kPlayers) players[size_t(player)] = PlayerState{};
}

void ResetAllPlayers(Players& players) {
  for (PlayerState& p : players) p = PlayerState{};
}

void SyncCharacter(Players& players, int player, int character) {
  if (player < 0 || player >= kPlayers) return;
  PlayerState& p = players[size_t(player)];
  if (p.character != character) {
    p.character = character;
    p.category = Category::kAll;
    p.saved_cursor.fill(std::nullopt);
  }
}

void WriteSelectStructCostume(uint8_t* select_struct, int character, uint32_t new_real, bool reset_timer) {
  if (!select_struct || character < 0 || character >= kCharCount) return;
  select_struct[kSelectCharCostumesOffset + uint32_t(character)] = static_cast<uint8_t>(new_real);
  const uint32_t raw_slot = (uint32_t(select_struct[kSelectSlotIndexOffset + 0u]) << 24) |
                            (uint32_t(select_struct[kSelectSlotIndexOffset + 1u]) << 16) |
                            (uint32_t(select_struct[kSelectSlotIndexOffset + 2u]) << 8) |
                            uint32_t(select_struct[kSelectSlotIndexOffset + 3u]);
  const uint32_t clamped_slot = raw_slot < kTeamMaxSlots ? raw_slot : uint32_t(kTeamMaxSlots - 1u);
  select_struct[kSelectSlotCostumesOffset + clamped_slot] = static_cast<uint8_t>(new_real);
  select_struct[kSelectCursorWordOffset + 0u] = static_cast<uint8_t>((new_real >> 24) & 0xFFu);
  select_struct[kSelectCursorWordOffset + 1u] = static_cast<uint8_t>((new_real >> 16) & 0xFFu);
  select_struct[kSelectCursorWordOffset + 2u] = static_cast<uint8_t>((new_real >> 8) & 0xFFu);
  select_struct[kSelectCursorWordOffset + 3u] = static_cast<uint8_t>(new_real & 0xFFu);
  if (reset_timer) {
    select_struct[kSelectTimerOffset + 0u] = 0u;
    select_struct[kSelectTimerOffset + 1u] = 0u;
    select_struct[kSelectTimerOffset + 2u] = 0u;
    select_struct[kSelectTimerOffset + 3u] = 0u;
  }
}

void RecordCommittedRandomCategory(uint8_t team, uint8_t idx, Category category) {
  if (team >= kTeamCount || idx >= kTeamMaxSlots) return;
  g_committed_random_cat[team][idx].store(uint8_t(category), std::memory_order_relaxed);
}

Category CommittedRandomCategory(uint8_t team, uint8_t idx) {
  if (team >= kTeamCount || idx >= kTeamMaxSlots) return Category::kAll;
  const uint8_t raw = g_committed_random_cat[team][idx].load(std::memory_order_relaxed);
  return raw < kCategoryCount ? Category(raw) : Category::kAll;
}

void ClearCommittedRandomCategories() {
  for (auto& row : g_committed_random_cat) {
    for (auto& cell : row) cell.store(uint8_t(Category::kAll), std::memory_order_relaxed);
  }
}

BadgeRect ComputeBadgeRect(const OverlayBadge& badge, float vp_x, float vp_y, float vp_w, float vp_h) {
  BadgeRect out{};
  if (!badge.visible || vp_w <= 0.0f || vp_h <= 0.0f || badge.fb_w <= 0.0f || badge.fb_h <= 0.0f ||
      badge.vw <= 0.0f || badge.vh <= 0.0f || badge.uw_scale <= 0.0f) {
    return out;
  }

  const float scale_fb_x = vp_w / badge.fb_w;
  const float scale_fb_y = vp_h / badge.fb_h;
  const float portrait_left = vp_x + badge.vx * scale_fb_x;
  const float portrait_top = vp_y + badge.vy * scale_fb_y;
  const float portrait_w = badge.vw * scale_fb_x;
  const float portrait_right = portrait_left + portrait_w;

  // In ultrawide, the 2D HUD / portrait boxes are narrowed by uw_scale horizontally before
  // stretching across the display, so the centered 16:9 UI horizontal scale is scale_fb_x * uw_scale.
  const float ui_sx = scale_fb_x * badge.uw_scale;
  const float ui_sy = scale_fb_y;

  const float margin_right = 20.0f * ui_sx;
  const float margin_top = 8.0f * ui_sy;
  const float arrow_size = std::max(4.0f, 6.5f * std::min(ui_sx, ui_sy));
  const float arrow_gap = std::max(3.0f, 4.5f * ui_sx);

  // Target width matches a sleek DOA4 PLAYER 1 bar pill (~96px at 720p), clamped so 4-panel Tag
  // boxes never collide with PLAYER 1 on the top-left.
  const float desired_w = 96.0f * ui_sx;
  const float max_w = std::max(48.0f * ui_sx, portrait_w * 0.42f - (arrow_size + arrow_gap) * 2.0f);
  const float box_w = std::min(desired_w, max_w);
  const float box_h = std::max(14.0f, 22.0f * ui_sy);

  // Right edge of the right blinking arrow sits inset from portrait_right by margin_right - arrow space.
  const float right_edge = portrait_right - margin_right;
  out.box_w = box_w;
  out.box_h = box_h;
  out.box_x = right_edge - box_w;
  out.box_y = portrait_top + margin_top;
  out.arrow_size = arrow_size;
  out.arrow_gap = arrow_gap;
  out.font_size = std::clamp(14.5f * ui_sy, 10.0f, 44.0f);
  out.ui_scale_x = ui_sx;
  out.ui_scale_y = ui_sy;
  out.valid = true;
  return out;
}

void PublishOverlayBadge(int player, const OverlayBadge& badge) {
  if (player < 0 || player >= kPlayers) return;
  std::function<void(bool)> cb;
  bool want = false;
  bool should_call = false;
  {
    std::lock_guard<std::mutex> lk(g_overlay_mu);
    g_overlay_badges[size_t(player)] = badge;
    NotifyOverlayVisibilityLocked(cb, want, should_call);
  }
  if (should_call) cb(want);
}

void HideOverlayBadge(int player) {
  if (player < 0 || player >= kPlayers) return;
  std::function<void(bool)> cb;
  bool want = false;
  bool should_call = false;
  {
    std::lock_guard<std::mutex> lk(g_overlay_mu);
    if (!g_overlay_badges[size_t(player)].visible) return;
    g_overlay_badges[size_t(player)].visible = false;
    NotifyOverlayVisibilityLocked(cb, want, should_call);
  }
  if (should_call) cb(want);
}

void HideAllOverlayBadges() {
  std::function<void(bool)> cb;
  bool want = false;
  bool should_call = false;
  {
    std::lock_guard<std::mutex> lk(g_overlay_mu);
    bool changed = false;
    for (OverlayBadge& b : g_overlay_badges) {
      if (b.visible) {
        b.visible = false;
        changed = true;
      }
    }
    if (!changed) return;
    NotifyOverlayVisibilityLocked(cb, want, should_call);
  }
  if (should_call) cb(want);
}

std::array<OverlayBadge, kPlayers> SnapshotOverlayBadges() {
  std::lock_guard<std::mutex> lk(g_overlay_mu);
  return g_overlay_badges;
}

void SetOverlayVisibilityCallback(std::function<void(bool)> callback) {
  std::lock_guard<std::mutex> lk(g_overlay_mu);
  g_overlay_visibility_cb = std::move(callback);
  g_overlay_any_visible = false;
  for (const OverlayBadge& b : g_overlay_badges) {
    if (b.visible) {
      g_overlay_any_visible = true;
      break;
    }
  }
}

}  // namespace doa4::costume_filter
