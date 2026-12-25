// The DOA ONLINE costume gate (rpo_costume_gate.h). Standard library only.
#include "rpo_costume_gate.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <random>
#include <utility>

namespace doa4::rpo::gate {

namespace {

// Written once before guest code (SetRetailMax / SetRetailSelect / SetLoadFacts) and published through the pointers;
// read by the hooks.
RetailMax g_max_storage;
std::atomic<const RetailMax*> g_max{nullptr};
RetailSelect g_select_storage;
std::atomic<const RetailSelect*> g_select{nullptr};
LoadFacts g_facts_storage;
std::atomic<const LoadFacts*> g_facts{nullptr};

std::atomic<bool> g_in_room{false};          // R257: written by OnRoomEntered / OnRoomLeft, read by hooks on any thread
std::atomic<bool> g_room_alpha152{false};    // true while inside an Alpha-152-enabled online room
std::atomic<void (*)()> g_room_enter_cb{nullptr};
std::mutex g_room_alpha_cb_mu;
std::function<void(bool in_room, bool alpha152)> g_room_alpha_cb;
std::atomic<bool> g_match_custom_sync{false};  // Task 5: true while active match uses any non-retail costume

// Alpha-152 cell 22 and Random cell 23 records (state 3 big-endian at bytes 36..39) for Alpha-152 rooms.
constexpr std::array<uint8_t, kCellBytes> kAlpha152CellRecord = {
    0x10, 0x01, 0x01, 0x01, 0x00, 0x06, 0x00, 0x18, 0x00, 0x06, 0x00, 0x18, 0x00, 0x06,
    0x00, 0x32, 0x00, 0x06, 0x00, 0x32, 0x00, 0x06, 0x00, 0xB9, 0x00, 0x06, 0x00, 0xB9,
    0x00, 0x06, 0x00, 0x61, 0x00, 0x06, 0x00, 0x49, 0x00, 0x00, 0x00, 0x03,
};
constexpr std::array<uint8_t, kCellBytes> kAlpha152RandomCellRecord = {
    0xFF, 0x01, 0x01, 0x01, 0x00, 0x06, 0x00, 0x11, 0x00, 0x06, 0x00, 0x11, 0x00, 0x06,
    0x00, 0x11, 0x00, 0x06, 0x00, 0x11, 0x00, 0x06, 0x00, 0xB8, 0x00, 0x06, 0x00, 0xB8,
    0x00, 0x06, 0x00, 0x3E, 0x00, 0x06, 0x00, 0x6E, 0x00, 0x00, 0x00, 0x03,
};

void FireRoomAlphaCallback(bool in_room, bool alpha152) {
  std::function<void(bool, bool)> cb;
  {
    std::lock_guard<std::mutex> lock(g_room_alpha_cb_mu);
    cb = g_room_alpha_cb;
  }
  if (cb) cb(in_room, alpha152);
}

// B2: the host generator (HostDraw31). Both fields only under g_host_mutex; ResetForTest never touches them.
std::mutex g_host_mutex;
std::mt19937 g_host_engine;
bool g_host_seeded = false;

// The first-use seed: std::random_device mixed with the steady clock; the clock value alone if random_device throws.
void SeedHostFromOsLocked() {
  const uint64_t clock = uint64_t(std::chrono::steady_clock::now().time_since_epoch().count());
  const uint32_t clock_lo = uint32_t(clock);
  const uint32_t clock_hi = uint32_t(clock >> 32);
  try {
    std::random_device device;
    std::seed_seq seq{device(), device(), clock_lo, clock_hi};
    g_host_engine.seed(seq);
  } catch (...) {
    std::seed_seq seq{clock_lo, clock_hi};
    g_host_engine.seed(seq);
  }
  g_host_seeded = true;
}

}  // namespace

uint32_t HostDraw31() {
  const std::lock_guard<std::mutex> lock(g_host_mutex);
  if (!g_host_seeded) SeedHostFromOsLocked();
  return uint32_t(g_host_engine()) & 0x7FFFFFFFu;
}

void SeedHostDrawForTest(uint32_t seed) {
  const std::lock_guard<std::mutex> lock(g_host_mutex);
  g_host_engine.seed(seed);
  g_host_seeded = true;
}

std::optional<RetailMax> CaptureRetailMax(std::span<const uint8_t> kmax_bytes) {
  if (kmax_bytes.empty() || kmax_bytes.size() > kMaxCharacters) return std::nullopt;
  RetailMax m;
  std::copy(kmax_bytes.begin(), kmax_bytes.end(), m.by_character.begin());
  m.count = uint8_t(kmax_bytes.size());
  return m;
}

void SetRetailMax(std::optional<RetailMax> max) {
  if (!max) {
    g_max.store(nullptr, std::memory_order_release);
    return;
  }
  g_max_storage = *max;
  g_max.store(&g_max_storage, std::memory_order_release);
}

bool RetailMaxCaptured() { return g_max.load(std::memory_order_acquire) != nullptr; }

const RetailMax* CapturedRetailMax() { return g_max.load(std::memory_order_acquire); }

void OnRoomEntered(bool alpha152) {
  g_in_room.store(true, std::memory_order_release);
  g_room_alpha152.store(alpha152, std::memory_order_release);
  if (void (*cb)() = g_room_enter_cb.load(std::memory_order_acquire)) cb();
  FireRoomAlphaCallback(true, alpha152);
}

void SetRoomEnterCallback(void (*callback)()) {
  g_room_enter_cb.store(callback, std::memory_order_release);
}

void SetRoomAlphaCallback(std::function<void(bool in_room, bool alpha152)> cb) {
  std::lock_guard<std::mutex> lock(g_room_alpha_cb_mu);
  g_room_alpha_cb = std::move(cb);
}

void OnRoomLeft() {
  g_in_room.store(false, std::memory_order_release);
  g_room_alpha152.store(false, std::memory_order_release);
  g_match_custom_sync.store(false, std::memory_order_release);
  FireRoomAlphaCallback(false, false);
}

bool RoomAlpha152() {
  return g_in_room.load(std::memory_order_acquire) && g_room_alpha152.load(std::memory_order_acquire);
}

bool InRoom() { return g_in_room.load(std::memory_order_acquire); }

bool RetailOnly() { return InRoom(); }

void SetMatchCustomSync(bool on) { g_match_custom_sync.store(on, std::memory_order_release); }

bool MatchCustomSync() { return g_match_custom_sync.load(std::memory_order_acquire); }

uint8_t ClampCount(uint8_t character, uint8_t count, const RetailMax& max) {
  if (character >= max.count || character >= kMaxCharacters) return 0;
  return std::min(count, max.by_character[character]);
}

void ApplyRow(std::span<uint8_t> row, const RetailMax& max, bool retail_only,
              const std::function<void(std::span<uint8_t>)>& raise) {
  if (!retail_only) {
    if (raise) raise(row);
    return;
  }
  for (size_t i = 0; i < row.size(); ++i) {
    row[i] = i < 256 ? ClampCount(uint8_t(i), row[i], max) : uint8_t(0);
  }
}

uint32_t RandomPool(uint8_t character, uint32_t count, const RetailMax& max) {
  const uint8_t c = uint8_t(std::min<uint32_t>(count, 255));
  return std::max<uint32_t>(ClampCount(character, c, max), 1);
}

void SetLoadFacts(std::optional<LoadFacts> facts) {
  if (!facts) {
    g_facts.store(nullptr, std::memory_order_release);
    return;
  }
  g_facts_storage = std::move(*facts);
  g_facts.store(&g_facts_storage, std::memory_order_release);
}

const LoadFacts* CapturedLoadFacts() { return g_facts.load(std::memory_order_acquire); }

bool IsCustomModel(uint8_t character, uint32_t model, const LoadFacts& facts) {
  if (character >= kMaxCharacters || model == 255) return false;
  const uint32_t records = facts.image_records[character];
  return records != 0 && model >= records;
}

namespace {

// The `before` of this character's replacing record for `model`, or -1.
int32_t BeforeOf(uint8_t character, uint32_t model, const LoadFacts& facts) {
  for (const costumes::Applied& a : facts.applied) {
    if (a.character == character && a.model == model && a.before >= 0) return a.before;
  }
  return -1;
}

}  // namespace

uint32_t RedirectLoad(uint8_t character, uint32_t requested_model, const LoadFacts& facts,
                      const std::function<uint32_t()>& first_listed) {
  if (!IsCustomModel(character, requested_model, facts)) return requested_model;
  if (const int32_t before = BeforeOf(character, requested_model, facts); before >= 0) return uint32_t(before);
  const uint32_t first = first_listed ? first_listed() : requested_model;
  if (IsCustomModel(character, first, facts)) {
    if (const int32_t before = BeforeOf(character, first, facts); before >= 0) return uint32_t(before);
  }
  return first;
}

uint32_t RetailLookup(uint8_t character, uint32_t model, bool retail_only, const LoadFacts& facts) {
  if (!retail_only || !IsCustomModel(character, model, facts)) return model;
  const int32_t before = BeforeOf(character, model, facts);
  return before >= 0 ? uint32_t(before) : model;
}

std::optional<RetailSelect> CaptureRetailSelect(std::span<const uint8_t> cells23, std::span<const uint8_t> stand_in,
                                                std::span<const uint8_t> profile_char) {
  constexpr size_t kImageBytes = kGridBytes - kCellBytes;  // the image's 23 cells
  if (cells23.size() != kImageBytes || stand_in.size() != kCellBytes || profile_char.size() != kProfileChars) {
    return std::nullopt;
  }
  RetailSelect s;
  std::copy(cells23.begin(), cells23.end(), s.cells.begin());
  std::copy(stand_in.begin(), stand_in.end(), s.cells.begin() + kImageBytes);
  std::copy(profile_char.begin(), profile_char.end(), s.profile_char.begin());
  return s;
}

void SetRetailSelect(std::optional<RetailSelect> select) {
  if (!select) {
    g_select.store(nullptr, std::memory_order_release);
    return;
  }
  g_select_storage = *select;
  g_select.store(&g_select_storage, std::memory_order_release);
}

const RetailSelect* CapturedRetailSelect() { return g_select.load(std::memory_order_acquire); }

bool FixedOpen(uint8_t character, const RetailSelect& s, bool include_alpha152) {
  if (character >= 25) return false;
  if (character == kAlpha152Char) return include_alpha152;
  for (size_t i = 0; i < kGridCells; ++i) {
    if (s.cells[i * kCellBytes] == character) return true;
  }
  return false;
}

uint8_t FixedCount(uint8_t character, const RetailSelect& s, const RetailMax& max, bool include_alpha152) {
  if (character >= max.count || character >= kMaxCharacters) return 0;
  const uint8_t own = max.by_character[character];
  return FixedOpen(character, s, include_alpha152) ? own : std::min<uint8_t>(own, 1);
}

bool WriteFixedGrid(std::span<uint8_t> grid, const RetailSelect& s, bool include_alpha152) {
  if (grid.size() != kGridBytes) return false;
  constexpr size_t kStateAt = 36;
  const size_t copy_cells = include_alpha152 ? 22u : kGridCells;
  for (size_t i = 0; i < copy_cells; ++i) {
    const auto cell = grid.subspan(i * kCellBytes, kCellBytes);
    std::copy_n(s.cells.begin() + i * kCellBytes, kStateAt, cell.begin());
    const uint8_t id = s.cells[i * kCellBytes];
    cell[kStateAt] = cell[kStateAt + 1] = cell[kStateAt + 2] = 0;  // big-endian
    cell[kStateAt + 3] = FixedOpen(id, s, include_alpha152) || id == kRandomCellId ? 3 : 1;
  }
  if (include_alpha152) {
    std::copy_n(kAlpha152CellRecord.begin(), kCellBytes, grid.begin() + 22u * kCellBytes);
    std::copy_n(kAlpha152RandomCellRecord.begin(), kCellBytes, grid.begin() + 23u * kCellBytes);
  }
  return true;
}

void WriteFixedRow(std::span<uint8_t> row, const RetailSelect& s, const RetailMax& max) {
  for (size_t i = 0; i < row.size(); ++i) {
    row[i] = i < 256 ? FixedCount(uint8_t(i), s, max) : uint8_t(0);
  }
}

bool WriteFixedSnapshot(std::span<uint8_t> snap, const RetailSelect& s, const RetailMax& max) {
  if (snap.size() != kSnapshotBytes) return false;
  for (size_t i = 0; i < kProfileChars; ++i) {
    const uint8_t c = s.profile_char[i];
    snap[2 + i] = FixedOpen(c, s) ? FixedCount(c, s, max) : uint8_t(0);
  }
  snap[25] = 1;
  snap[26] = 1;
  return true;
}

void WriteRoomRow(std::span<uint8_t> row, const RetailSelect& s, const RetailMax& max, const catalog::Catalog* cat,
                  bool include_alpha152) {
  for (size_t i = 0; i < row.size(); ++i) {
    if (i >= 256) {
      row[i] = 0;
      continue;
    }
    const uint8_t c = uint8_t(i);
    if (c >= max.count || c >= kMaxCharacters) {
      row[i] = 0;
      continue;
    }
    if (c == kAlpha152Char) {
      row[i] = include_alpha152 ? max.by_character[c] : std::min<uint8_t>(max.by_character[c], 1);
    } else if (FixedOpen(c, s, false)) {
      row[i] = catalog::TotalCountFor(cat, c, max.by_character[c]);
    } else {
      row[i] = std::min<uint8_t>(max.by_character[c], 1);
    }
  }
}

void WriteSharedRoomRow(std::span<uint8_t> row, const RetailSelect& s, const RetailMax& max,
                        const catalog::Catalog* cat, bool include_alpha152) {
  for (size_t i = 0; i < row.size(); ++i) {
    if (i >= 256) {
      row[i] = 0;
      continue;
    }
    const uint8_t c = uint8_t(i);
    if (c >= max.count || c >= kMaxCharacters) {
      row[i] = 0;
      continue;
    }
    if (c == kAlpha152Char) {
      row[i] = include_alpha152 ? max.by_character[c] : std::min<uint8_t>(max.by_character[c], 1);
    } else if (FixedOpen(c, s, false)) {
      row[i] = cat ? catalog::TotalCountFor(cat, c, max.by_character[c])
                   : std::max<uint8_t>(row[i], max.by_character[c]);
    } else {
      row[i] = std::min<uint8_t>(max.by_character[c], 1);
    }
  }
}

bool WriteRoomSnapshot(std::span<uint8_t> snap, const RetailSelect& s, const RetailMax& max,
                       const catalog::Catalog* own_cat, bool include_alpha152) {
  if (snap.size() != kSnapshotBytes) return false;
  for (size_t i = 0; i < kProfileChars; ++i) {
    const uint8_t c = s.profile_char[i];
    if (c == kAlpha152Char) {
      snap[2 + i] = (include_alpha152 && c < max.count && c < kMaxCharacters) ? max.by_character[c] : uint8_t(0);
    } else if (FixedOpen(c, s, false) && c < max.count && c < kMaxCharacters) {
      snap[2 + i] = catalog::TotalCountFor(own_cat, c, max.by_character[c]);
    } else {
      snap[2 + i] = 0;
    }
  }
  snap[25] = 1;
  snap[26] = 1;
  return true;
}

uint32_t RandomPoolForRoom(uint8_t character, uint32_t count, const RetailMax& max, const catalog::Catalog* cat) {
  if (character >= max.count || character >= kMaxCharacters) return 1;
  const uint8_t limit = catalog::TotalCountFor(cat, character, max.by_character[character]);
  const uint8_t c = uint8_t(std::min<uint32_t>(count, 255u));
  return std::max<uint32_t>(std::min<uint8_t>(c, limit), 1u);
}

int SelectSlotForMember(int member, int active_members, bool swap, bool team1_two_players) {
  if (member < 0 || member >= active_members) return -1;
  if (active_members == 4) {
    static constexpr int kMap4[2][4] = {{0, 2, 1, 3}, {1, 3, 0, 2}};
    return kMap4[swap ? 1 : 0][member];
  }
  if (active_members == 3) {
    static constexpr int kMap3[4][3] = {
        {0, 2, 1},  // swap=0, team1_2p=0
        {0, 1, 3},  // swap=0, team1_2p=1
        {1, 0, 2},  // swap=1, team1_2p=0
        {1, 3, 0},  // swap=1, team1_2p=1
    };
    const int row = (swap ? 2 : 0) | (team1_two_players ? 1 : 0);
    return kMap3[row][member];
  }
  if (active_members == 2) {
    static constexpr int kMap2[2][2] = {{0, 1}, {1, 0}};
    return kMap2[swap ? 1 : 0][member];
  }
  return -1;
}

int MemberForSelectSlot(int slot, bool is_tag, bool swap, bool team0_two_players, bool team1_two_players) {
  if (slot < 0 || slot >= 4) return -1;
  if (!is_tag && slot >= 2) return -1;
  const int active = is_tag ? std::min(4, 2 + (team0_two_players ? 1 : 0) + (team1_two_players ? 1 : 0)) : 2;
  for (int m = 0; m < active; ++m) {
    if (SelectSlotForMember(m, active, swap, team1_two_players) == slot) return m;
  }
  // Tag partner slot (2 or 3) on a 1-player team belongs to the same member as its lead slot (slot - 2).
  if (is_tag && slot >= 2) {
    const int lead = slot - 2;
    for (int m = 0; m < active; ++m) {
      if (SelectSlotForMember(m, active, swap, team1_two_players) == lead) return m;
    }
  }
  return -1;
}

catalog::Catalog BuildLocalCatalog(const RetailMax& retail_max, const LocalExtrasFlags& extras,
                                   std::span<const LocalAppliedItem> applied) {
  catalog::Catalog out;
  const uint8_t limit = std::min<uint8_t>(retail_max.count, catalog::kCharCount);
  for (uint8_t c = 0; c < limit; ++c) {
    if (c == kAlpha152Char) continue;

    // 1. Replacing custom entries keep their original retail slot index.
    for (const LocalAppliedItem& item : applied) {
      if (item.character != c || !item.replaced) continue;
      if (item.costume >= 255u || item.model >= 255u) continue;
      catalog::CatalogEntry e;
      e.character = c;
      e.kind = catalog::EntryKind::kCustomReplaced;
      e.costume_index = uint8_t(item.costume);
      e.first_model = uint8_t(item.model);
      e.underwear = 1;
      e.rows = 1;
      e.identity = item.identity;
      out.entries.push_back(e);
    }

    uint32_t next_costume = retail_max.by_character[c];

    // 2. Enabled Extras retail additions sit immediately after retail costumes.
    const auto add_retail_extra = [&](uint8_t retail_model) {
      if (next_costume >= 255u || retail_model >= 255u) return;
      catalog::CatalogEntry e;
      e.character = c;
      e.kind = catalog::EntryKind::kRetailAddition;
      e.costume_index = uint8_t(next_costume++);
      e.first_model = retail_model;
      e.underwear = 1;
      e.rows = 1;
      e.retail_model = retail_model;
      out.entries.push_back(e);
    };
    if (c == catalog::kHelenaChar && extras.helena_opera) {
      add_retail_extra(3);
    } else if (c == catalog::kKokoroChar && extras.kokoro_kimonos) {
      add_retail_extra(8);
      add_retail_extra(3);
    } else if (c == catalog::kChristieChar && extras.christie_costume) {
      add_retail_extra(5);
    }

    // 3. Appended custom costumes sit after any enabled Extras additions (shifted by TweakPatcher::CarrySuits).
    for (const LocalAppliedItem& item : applied) {
      if (item.character != c || item.replaced) continue;
      if (next_costume >= 255u || item.model >= 255u) continue;
      const uint8_t u = std::clamp<uint8_t>(item.underwear, 1, 4);
      const uint8_t r = std::clamp<uint8_t>(item.rows, 1, 16);
      if (item.model + uint32_t(u) * uint32_t(r) > 255u) continue;
      catalog::CatalogEntry e;
      e.character = c;
      e.kind = catalog::EntryKind::kCustomAppended;
      e.costume_index = uint8_t(next_costume++);
      e.first_model = uint8_t(item.model);
      e.underwear = u;
      e.rows = r;
      e.default_row = item.default_row < r ? item.default_row : uint8_t(0);
      e.identity = item.identity;
      out.entries.push_back(e);
    }
  }
  return out;
}

FixedPick FixedRandomPick(const RetailSelect& s, const RetailMax& max, const std::function<uint32_t()>& draw) {
  for (int k = 0; k < 10000; ++k) {
    const uint32_t cell = (draw() & 0x7FFFFFFFu) % kGridCells;
    const uint8_t c = s.cells[cell * kCellBytes];
    if (!FixedOpen(c, s)) continue;
    const uint8_t count = FixedCount(c, s, max);
    if (count == 0) continue;
    return {c, (draw() & 0x7FFFFFFFu) % count};
  }
  return {5, 0};
}

FixedPick RoomRandomPick(const RetailSelect& s, const RetailMax& max, const catalog::Catalog* cat,
                         const std::function<uint32_t()>& draw) {
  for (int k = 0; k < 10000; ++k) {
    const uint32_t cell = (draw() & 0x7FFFFFFFu) % kGridCells;
    const uint8_t c = s.cells[cell * kCellBytes];
    if (!FixedOpen(c, s)) continue;
    if (c >= max.count || c >= kMaxCharacters) continue;
    const uint8_t count = catalog::TotalCountFor(cat, c, max.by_character[c]);
    if (count == 0) continue;
    return {c, (draw() & 0x7FFFFFFFu) % count};
  }
  return {5, 0};
}

FixedPick SelectStandInOrRandomPick(uint32_t lr, const RetailSelect& s, const RetailMax& max,
                                    const catalog::Catalog* cat, const std::function<uint32_t()>& host_draw,
                                    const std::function<uint32_t()>& guest_draw) {
  if (lr == kMode3RandomReturn) {
    return RoomRandomPick(s, max, cat, host_draw);
  }
  return FixedRandomPick(s, max, guest_draw);
}

std::optional<uint8_t> RemoteCommitVariant(const catalog::Catalog* peer_cat, const RetailMax& retail_max,
                                           uint8_t local_max, uint8_t character, uint8_t costume, int variant,
                                           uint8_t written_byte) {
  if (character >= catalog::kCharCount || costume >= 255u) return std::nullopt;
  if (peer_cat) {
    if (const catalog::CatalogEntry* entry = catalog::FindByCostume(*peer_cat, character, costume)) {
      const int max_var = std::max(1, int(entry->underwear) * int(entry->rows));
      return uint8_t(std::clamp(variant, 0, max_var - 1));
    }
  }
  const uint8_t rmax = character < retail_max.count ? retail_max.by_character[character] : uint8_t(0);
  if (written_byte == 0xFFu || costume >= rmax || costume >= local_max) return uint8_t(0);
  return std::nullopt;
}

uint8_t OwnerCanonicalModelForCostume(const catalog::Catalog* peer_cat, const RetailMax& retail_max, uint8_t character,
                                      uint8_t costume, uint8_t variant, uint8_t fallback_model) {
  (void)retail_max;
  if (character >= catalog::kCharCount || costume >= 255u) return fallback_model;
  if (peer_cat) {
    if (const catalog::CatalogEntry* entry = catalog::FindByCostume(*peer_cat, character, costume)) {
      if (entry->kind == catalog::EntryKind::kRetailAddition) return entry->retail_model;
      const int max_var = std::max(1, int(entry->underwear) * int(entry->rows));
      const int clamped = std::min<int>(variant, max_var - 1);
      return uint8_t(entry->first_model + clamped);
    }
  }
  return fallback_model;
}

MatchResolution ResolveMatchFighters(
    std::span<const MatchFighterSlot> slots, uint64_t own_xuid, const catalog::LocalIndex* local_idx,
    const std::function<std::optional<catalog::Catalog>(uint64_t owner_xuid)>& peer_catalog_for) {
  MatchResolution out;
  const size_t n = std::min<size_t>(slots.size(), out.local_models.size());
  std::vector<catalog::ResolvedPick> active;
  active.reserve(n);
  for (size_t i = 0; i < n; ++i) {
    const MatchFighterSlot& s = slots[i];
    out.local_models[i] = s.owner_model;
    if (s.character >= catalog::kCharCount || s.owner_model == 255u) continue;
    if (own_xuid != 0 && s.owner_xuid == own_xuid) {
      const bool is_custom =
          local_idx != nullptr && catalog::FindByModel(local_idx->catalog, s.character, s.owner_model).entry != nullptr;
      active.push_back({s.owner_model, is_custom, false});
    } else if (s.owner_xuid != 0 && local_idx != nullptr) {
      const std::optional<catalog::Catalog> peer_cat =
          peer_catalog_for ? peer_catalog_for(s.owner_xuid) : std::nullopt;
      const catalog::ResolvedPick resolved =
          catalog::ResolveRemoteModel(*local_idx, peer_cat ? &*peer_cat : nullptr, s.character, s.owner_model);
      out.local_models[i] = resolved.model;
      active.push_back(resolved);
    }
  }
  out.needs_custom_sync = catalog::MatchNeedsCustomSync(active);
  return out;
}

TeamBattleResolution ResolveTeamBattleRoster(
    const TeamBattleRoster& roster, uint64_t own_xuid, const catalog::LocalIndex* local_idx,
    const std::function<std::optional<catalog::Catalog>(uint64_t owner_xuid)>& peer_catalog_for) {
  TeamBattleResolution out;
  const uint32_t tc[2] = {
      std::min<uint32_t>(roster.team_counts[0], uint32_t(kTeamBattleMaxSlots)),
      std::min<uint32_t>(roster.team_counts[1], uint32_t(kTeamBattleMaxSlots)),
  };
  const bool both_rem_zero = roster.team_remaining[0] == 0u && roster.team_remaining[1] == 0u;
  for (size_t t = 0; t < 2; ++t) {
    if (tc[t] == 0u) {
      out.active_index[t] = 255u;
    } else if (both_rem_zero) {
      out.active_index[t] = 0u;
    } else if (roster.team_remaining[t] == 0u) {
      out.active_index[t] = 255u;
    } else if (roster.team_remaining[t] >= tc[t]) {
      out.active_index[t] = 0u;
    } else {
      out.active_index[t] = uint8_t(tc[t] - roster.team_remaining[t]);
    }
  }

  std::vector<catalog::ResolvedPick> active_picks;
  active_picks.reserve(2);
  for (size_t t = 0; t < 2; ++t) {
    for (uint32_t i = 0; i < tc[t]; ++i) {
      const MatchFighterSlot& s = roster.slots[t][i];
      out.local_models[t][i] = s.owner_model;
      if (s.character >= catalog::kCharCount || s.owner_model == 255u) continue;
      catalog::ResolvedPick pick{s.owner_model, false, false};
      if (own_xuid != 0 && s.owner_xuid == own_xuid) {
        pick.is_non_retail =
            local_idx != nullptr && catalog::FindByModel(local_idx->catalog, s.character, s.owner_model).entry != nullptr;
      } else if (s.owner_xuid != 0 && local_idx != nullptr) {
        const std::optional<catalog::Catalog> peer_cat =
            peer_catalog_for ? peer_catalog_for(s.owner_xuid) : std::nullopt;
        pick = catalog::ResolveRemoteModel(*local_idx, peer_cat ? &*peer_cat : nullptr, s.character, s.owner_model);
        out.local_models[t][i] = pick.model;
      }
      if (i == uint32_t(out.active_index[t])) {
        active_picks.push_back(pick);
      }
    }
  }
  out.needs_custom_sync = catalog::MatchNeedsCustomSync(active_picks);
  return out;
}

uint64_t ParityDigest(std::span<const uint8_t> bytes) {
  uint64_t h = 0xcbf29ce484222325ull;
  for (const uint8_t b : bytes) h = (h ^ b) * 0x100000001b3ull;
  return h;
}

bool FixedGridFits(uint32_t cell_count) { return cell_count == kGridCells; }

uint8_t SwitchByte(bool retail_only, bool room_alpha152, bool offline_alpha152) {
  if (retail_only) return room_alpha152 ? 1u : 0u;
  return offline_alpha152 ? 1u : 0u;
}

namespace {
constexpr size_t kTagEntries = 17;
}  // namespace

uint32_t OpenTagWindow(std::span<uint8_t> allowed17) {
  if (allowed17.size() != kTagEntries) return 0;
  uint32_t opened = 0;
  for (size_t k = 0; k < kTagEntries; ++k) {
    if (allowed17[k] != 0) continue;
    allowed17[k] = 1;
    opened |= 1u << k;
  }
  return opened;
}

void CloseTagWindow(std::span<uint8_t> allowed17, uint32_t opened) {
  if (allowed17.size() != kTagEntries) return;
  for (size_t k = 0; k < kTagEntries; ++k) {
    if (((opened >> k) & 1u) != 0 && allowed17[k] == 1) allowed17[k] = 0;
  }
}

void ResetForTest() {
  g_room_enter_cb.store(nullptr, std::memory_order_release);
  {
    std::lock_guard<std::mutex> lock(g_room_alpha_cb_mu);
    g_room_alpha_cb = nullptr;
  }
  g_max.store(nullptr, std::memory_order_release);
  g_max_storage = RetailMax{};
  g_select.store(nullptr, std::memory_order_release);
  g_select_storage = RetailSelect{};
  g_facts.store(nullptr, std::memory_order_release);
  g_facts_storage = LoadFacts{};
  g_in_room.store(false, std::memory_order_release);
  g_room_alpha152.store(false, std::memory_order_release);
  g_match_custom_sync.store(false, std::memory_order_release);
}

}  // namespace doa4::rpo::gate
