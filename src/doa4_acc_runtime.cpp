#include "doa4_acc_runtime.h"

#include <algorithm>
#include <exception>
#include <fstream>
#include <list>
#include <map>
#include <mutex>
#include <span>
#include <system_error>
#include <unordered_map>

#include "doa4_acc_manifest.h"
#include "doa4_acc_splice.h"
#include "doa4_accconv.h"
#include "doa4_accconv_job.h"
#include "doa4_suitconv_num.h"
#include "doa4_suitconv_recipe.h"
#include "doa4_suits_extra.h"

namespace doa4::acc {
namespace {

namespace fs = std::filesystem;
namespace sc = doa4::suitconv;

struct ChunkKey {
  uint8_t category = 0;
  uint8_t local_id = 0;
  bool operator==(const ChunkKey&) const = default;
};

struct ChunkKeyHash {
  size_t operator()(const ChunkKey& k) const noexcept {
    return (static_cast<size_t>(k.category) << 8) | k.local_id;
  }
};

struct CacheKey {
  uint8_t character = 0;
  uint16_t base_tpr = 0;
  uint16_t base_cat = 0;
  uint8_t head = 0;
  uint8_t eyes = 0;
  uint8_t feet = 0;
  bool operator==(const CacheKey&) const = default;
};

struct CacheKeyHash {
  size_t operator()(const CacheKey& k) const noexcept {
    uint64_t v = k.character;
    v = (v << 16) | k.base_tpr;
    v = (v << 16) | k.base_cat;
    v = (v << 8) | k.head;
    v = (v << 8) | k.eyes;
    v = (v * 1315423911ull) ^ k.feet;
    return static_cast<size_t>(v);
  }
};

struct CacheEntry {
  CacheKey key{};
  std::shared_ptr<const std::vector<uint8_t>> tpr;
  std::shared_ptr<const std::vector<uint8_t>> cat;
};

struct SlotState {
  uint8_t character = 0;
  uint16_t base_tpr = 0;
  uint16_t base_cat = 0;
  AccessorySelection sel{};
  bool has_selection = false;
};

struct OutputSlotState {
  bool last_active_was_dynamic = false;
  CacheKey last_swapped_key{};
  uint64_t generation = 0;
};

struct MatchLoadBinding {
  bool bound = false;
  int fighter_hint = -1;
  uint8_t character = 0xFFu;
  MatchFallbackMode fallback = MatchFallbackMode::kNone;
};

struct RuntimeState {
  std::mutex mu;
  bool active = false;
  std::string checksum;
  std::unordered_map<ChunkKey, std::shared_ptr<const AccChunkData>, ChunkKeyHash> chunks;
  std::array<SlotState, kDynamicSlotCount> slots{};
  std::array<OutputSlotState, kDynamicSlotCount> out_slots{};
  std::array<MatchLoadBinding, kMatchSlotCount> match_bindings{};
  std::list<CacheEntry> lru_list;
  std::unordered_map<CacheKey, std::list<CacheEntry>::iterator, CacheKeyHash> lru_map;
  std::array<std::shared_ptr<afs::DynamicMemorySource>, kDynamicSlotCount * 2> dyn_sources{};
  BaseFileResolver base_resolver;
  std::shared_ptr<const afs::Overlay> chrone_overlay;
  uint16_t dyn_first_file = static_cast<uint16_t>(suits::extra::kDynamicDefaultFirst);
  uint32_t dyn_first_entry = suits::extra::kRetailEntries + suits::extra::kFiles;
  uint8_t chrone_ptid = suits::extra::kArchiveId;
  RuntimeStats stats{};
};

RuntimeState& State() {
  static RuntimeState s;
  return s;
}

void EnsureDynamicSourcesLocked(RuntimeState& s) {
  for (auto& ptr : s.dyn_sources) {
    if (!ptr) {
      ptr = std::make_shared<afs::DynamicMemorySource>(std::vector<uint8_t>(16, 0x77u));
    }
  }
}

void ResetDynamicSourcesLocked(RuntimeState& s) {
  EnsureDynamicSourcesLocked(s);
  auto placeholder = std::make_shared<const std::vector<uint8_t>>(16, 0x77u);
  for (auto& ptr : s.dyn_sources) {
    ptr->SwapShared(placeholder);
  }
}

bool ReadFileBytes(const fs::path& p, std::vector<uint8_t>* out) {
  std::ifstream f(p, std::ios::binary | std::ios::ate);
  if (!f) return false;
  const std::streamoff sz = f.tellg();
  if (sz < 0) return false;
  out->assign(static_cast<size_t>(sz), 0u);
  f.seekg(0);
  if (sz > 0 && !f.read(reinterpret_cast<char*>(out->data()), sz)) return false;
  return true;
}

const sc::GirlRecipe* FindGirlByChar(uint8_t character) {
  for (const sc::GirlRecipe& g : sc::Girls()) {
    if (g.character == character) return &g;
  }
  return nullptr;
}

void SetSlotSelection(size_t idx, uint8_t character, uint16_t base_tpr, uint16_t base_cat,
                      AccessorySelection sel) {
  RuntimeState& s = State();
  std::lock_guard<std::mutex> lock(s.mu);
  SlotState& st = s.slots[idx];
  const bool changed = !st.has_selection || st.character != character || st.base_tpr != base_tpr ||
                       st.base_cat != base_cat || st.sel != sel;
  st.character = character;
  st.base_tpr = base_tpr;
  st.base_cat = base_cat;
  st.sel = sel;
  st.has_selection = true;
  if (!changed || !sel.Empty()) return;

  if (idx < kPreviewSlotCount) {
    OutputSlotState& out = s.out_slots[idx];
    if (out.last_active_was_dynamic) {
      out.last_active_was_dynamic = false;
      ++out.generation;
    }
    return;
  }

  const int fighter_slot = static_cast<int>(idx - kPreviewSlotCount);
  for (size_t ls = 0; ls < kMatchSlotCount; ++ls) {
    OutputSlotState& out = s.out_slots[kPreviewSlotCount + ls];
    if (!out.last_active_was_dynamic) continue;
    const MatchLoadBinding& bind = s.match_bindings[ls];
    const bool points_here = !bind.bound
        ? (static_cast<int>(ls) == fighter_slot)
        : (bind.fighter_hint >= 0 ? (bind.fighter_hint == fighter_slot)
                                  : (out.last_swapped_key.character == character));
    if (points_here) {
      out.last_active_was_dynamic = false;
      ++out.generation;
    }
  }
}

const SlotState* SelectSlotLocked(const RuntimeState& s, int slot, bool is_preview,
                                  uint16_t base_tpr, uint16_t base_cat) {
  auto suit_matches = [&](const SlotState& cand) -> bool {
    if (!cand.has_selection) return false;
    return cand.base_tpr == 0u || (cand.base_tpr == base_tpr && cand.base_cat == base_cat);
  };
  if (is_preview) {
    const SlotState& st = s.slots[static_cast<size_t>(slot)];
    return suit_matches(st) ? &st : nullptr;
  }
  const size_t ls = static_cast<size_t>(slot);
  const MatchLoadBinding& bind = s.match_bindings[ls];
  if (!bind.bound) {
    const SlotState& st = s.slots[kPreviewSlotCount + ls];
    return suit_matches(st) ? &st : nullptr;
  }
  auto full_matches = [&](size_t fighter_slot) -> const SlotState* {
    const SlotState& cand = s.slots[kPreviewSlotCount + fighter_slot];
    if (!suit_matches(cand)) return nullptr;
    if (cand.character != bind.character) return nullptr;
    return &cand;
  };
  if (bind.fighter_hint >= 0) {
    return full_matches(static_cast<size_t>(bind.fighter_hint));
  }
  if (bind.fallback == MatchFallbackMode::kTeamParity) {
    if (const SlotState* exact = full_matches(ls)) return exact;
    if (const SlotState* twin = full_matches(ls ^ 2u)) return twin;
  } else if (bind.fallback == MatchFallbackMode::kAnyFreeSlot) {
    if (const SlotState* exact = full_matches(ls)) return exact;
  }
  return nullptr;
}

}  // namespace

bool InitializeRuntime(const fs::path& user_data_root, std::string* note) {
  auto set_note = [&](const std::string& msg) {
    if (note) *note = msg;
  };
  auto reset_inactive = [&]() {
    RuntimeState& s = State();
    std::lock_guard<std::mutex> lock(s.mu);
    s.active = false;
    s.checksum.clear();
    s.chunks.clear();
    s.lru_map.clear();
    s.lru_list.clear();
    s.slots = {};
    s.out_slots = {};
    s.match_bindings = {};
    s.stats = {};
    ResetDynamicSourcesLocked(s);
  };

  const fs::path folder = user_data_root / "doax2_accessories";
  std::error_code ec;
  if (!fs::exists(folder, ec)) {
    reset_inactive();
    set_note("doax2_accessories folder not found; accessory runtime inactive");
    return true;
  }

  const std::string verify_err =
      VerifyAccImportFolder(folder, sc::kConverterWord, AllAccessories());
  if (!verify_err.empty()) {
    reset_inactive();
    set_note("doax2_accessories verification failed: " + verify_err);
    return false;
  }

  std::vector<uint8_t> manifest_bytes;
  if (!ReadFileBytes(folder / "manifest.txt", &manifest_bytes)) {
    reset_inactive();
    set_note("cannot read doax2_accessories/manifest.txt");
    return false;
  }
  const AccParseResult parsed = ParseAccManifest(
      std::string_view(reinterpret_cast<const char*>(manifest_bytes.data()), manifest_bytes.size()));
  if (!parsed.manifest) {
    reset_inactive();
    set_note("invalid doax2_accessories/manifest.txt: " + parsed.error);
    return false;
  }

  std::unordered_map<ChunkKey, std::shared_ptr<const AccChunkData>, ChunkKeyHash> loaded_chunks;
  loaded_chunks.reserve(parsed.manifest->items.size());
  std::vector<uint8_t> raw;
  for (const AccManifestEntry& item : parsed.manifest->items) {
    if (!ReadFileBytes(folder / item.chunk_file, &raw)) {
      reset_inactive();
      set_note("cannot read accessory chunk " + item.chunk_file);
      return false;
    }
    try {
      AccChunkData data = ParseAccChunk(raw);
      loaded_chunks.emplace(ChunkKey{static_cast<uint8_t>(item.category), item.local_id},
                            std::make_shared<const AccChunkData>(std::move(data)));
    } catch (const std::exception& e) {
      reset_inactive();
      set_note("invalid accessory chunk " + item.chunk_file + ": " + e.what());
      return false;
    }
  }

  const std::string sum = AccessoriesChecksum(*parsed.manifest);
  {
    RuntimeState& s = State();
    std::lock_guard<std::mutex> lock(s.mu);
    s.active = true;
    s.checksum = sum;
    s.chunks = std::move(loaded_chunks);
    s.lru_map.clear();
    s.lru_list.clear();
    s.slots = {};
    s.out_slots = {};
    s.match_bindings = {};
    s.stats = {};
    ResetDynamicSourcesLocked(s);
  }
  set_note("loaded " + std::to_string(parsed.manifest->items.size()) + " accessories (checksum " +
           sum.substr(0, std::min<size_t>(12, sum.size())) + ")");
  return true;
}

bool RuntimeActive() {
  RuntimeState& s = State();
  std::lock_guard<std::mutex> lock(s.mu);
  return s.active;
}

std::string RuntimeChecksum() {
  RuntimeState& s = State();
  std::lock_guard<std::mutex> lock(s.mu);
  return s.active ? s.checksum : std::string{};
}

void SetPreviewSelection(int select_slot, uint8_t character, uint16_t base_tpr, uint16_t base_cat,
                         AccessorySelection sel) {
  if (select_slot < 0 || select_slot >= static_cast<int>(kPreviewSlotCount)) return;
  SetSlotSelection(static_cast<size_t>(select_slot), character, base_tpr, base_cat, sel);
}

void SetMatchSelection(int fighter_slot, uint8_t character, uint16_t base_tpr, uint16_t base_cat,
                       AccessorySelection sel) {
  if (fighter_slot < 0 || fighter_slot >= static_cast<int>(kMatchSlotCount)) return;
  SetSlotSelection(kPreviewSlotCount + static_cast<size_t>(fighter_slot), character, base_tpr,
                   base_cat, sel);
}

uint8_t DetectChosenLoadSlot(uint32_t req_slot,
                             const std::array<LoadSlotSnap, kMatchSlotCount>& pre,
                             const std::array<LoadSlotSnap, kMatchSlotCount>& post) {
  if (req_slot < kMatchSlotCount) {
    return static_cast<uint8_t>(req_slot);
  }
  for (uint8_t s = 0; s < static_cast<uint8_t>(kMatchSlotCount); ++s) {
    const bool started =
        post[s].status == 0u &&
        (pre[s].status != 0u || pre[s].character != post[s].character ||
         pre[s].model != post[s].model || (pre[s].used == 0u && post[s].used != 0u));
    if (started) return s;
  }
  // Exact loc_823FE8A4 selection rule on pre-call kLoadSlots if post matched pre.
  for (uint8_t s = 0; s < static_cast<uint8_t>(kMatchSlotCount); ++s) {
    if ((pre[s].status == 0xFFu && pre[s].character == 0xFFu && pre[s].model == 0xFFu) ||
        pre[s].used == 0u) {
      return s;
    }
  }
  return 0u;
}

void BindMatchLoadSlot(int load_slot, int fighter_hint, uint8_t character,
                       MatchFallbackMode fallback) {
  if (load_slot < 0 || load_slot >= static_cast<int>(kMatchSlotCount)) return;
  RuntimeState& s = State();
  std::lock_guard<std::mutex> lock(s.mu);
  MatchLoadBinding& b = s.match_bindings[static_cast<size_t>(load_slot)];
  b.bound = true;
  b.fighter_hint = (fighter_hint >= 0 && fighter_hint < static_cast<int>(kMatchSlotCount))
                       ? fighter_hint
                       : -1;
  b.character = character;
  b.fallback = fallback;
}

std::optional<std::pair<uint16_t, uint16_t>> ResolveDynamicPair(int slot, bool is_preview,
                                                                uint16_t base_tpr,
                                                                uint16_t base_cat) {
  if (slot < 0 || slot >= 4) return std::nullopt;
  if (base_tpr == 0xFFFFu || base_cat == 0xFFFFu) return std::nullopt;

  RuntimeState& s = State();
  std::unique_lock<std::mutex> lock(s.mu);
  if (!s.active) return std::nullopt;
  EnsureDynamicSourcesLocked(s);

  const size_t out_idx = (is_preview ? 0u : kPreviewSlotCount) + static_cast<size_t>(slot);
  auto passthrough = [&](bool count_stat) -> std::optional<std::pair<uint16_t, uint16_t>> {
    OutputSlotState& out_slot = s.out_slots[out_idx];
    if (count_stat) ++s.stats.passthrough_calls;
    if (out_slot.last_active_was_dynamic) {
      out_slot.last_active_was_dynamic = false;
      ++out_slot.generation;
    }
    return std::nullopt;
  };

  const SlotState* selected = SelectSlotLocked(s, slot, is_preview, base_tpr, base_cat);
  if (!selected) {
    return passthrough(false);
  }
  if (selected->sel.Empty()) {
    return passthrough(true);
  }

  const SlotState st = *selected;
  const sc::GirlRecipe* girl = FindGirlByChar(st.character);
  if (!girl) return std::nullopt;

  const CacheKey key{st.character, base_tpr, base_cat, st.sel.head, st.sel.eyes, st.sel.feet};
  const auto dyn_pair = std::pair<uint16_t, uint16_t>{
      static_cast<uint16_t>(s.dyn_first_file + 2u * out_idx),
      static_cast<uint16_t>(s.dyn_first_file + 2u * out_idx + 1u),
  };

  auto swap_and_record = [&](const std::shared_ptr<const std::vector<uint8_t>>& tpr_ptr,
                             const std::shared_ptr<const std::vector<uint8_t>>& cat_ptr) {
    s.dyn_sources[2u * out_idx]->SwapShared(tpr_ptr);
    s.dyn_sources[2u * out_idx + 1u]->SwapShared(cat_ptr);
    OutputSlotState& dst = s.out_slots[out_idx];
    if (!dst.last_active_was_dynamic || !(dst.last_swapped_key == key)) {
      dst.last_active_was_dynamic = true;
      dst.last_swapped_key = key;
      ++dst.generation;
    }
  };

  if (const auto hit = s.lru_map.find(key); hit != s.lru_map.end()) {
    s.lru_list.splice(s.lru_list.begin(), s.lru_list, hit->second);
    ++s.stats.cache_hits;
    swap_and_record(hit->second->tpr, hit->second->cat);
    return dyn_pair;
  }

  // Gather chunk snapshots and fits before unlocking for base file I/O + splicing.
  std::array<std::shared_ptr<const AccChunkData>, 3> chunk_ptrs{};
  std::array<FitTransform, 3> fits{};
  const std::array<uint8_t, 3> ids{st.sel.head, st.sel.eyes, st.sel.feet};
  const std::array<Category, 3> cats{Category::kHead, Category::kEyes, Category::kFeet};
  for (size_t k = 0; k < 3; ++k) {
    if (ids[k] == 0) continue;
    const AccessoryRecipe* rec = FindAccessory(cats[k], ids[k]);
    if (!rec) return std::nullopt;
    const auto it = s.chunks.find(ChunkKey{static_cast<uint8_t>(cats[k]), ids[k]});
    if (it == s.chunks.end()) return std::nullopt;
    chunk_ptrs[k] = it->second;
    fits[k] = FitFor(st.character, cats[k], rec->design_id);
  }

  const BaseFileResolver resolver = s.base_resolver;
  if (!resolver) return std::nullopt;
  const uint8_t target_char = st.character;
  const uint64_t budget_tpr = std::min<uint64_t>(girl->budget_tpr, kDynamicSlotMaxTpr);
  const uint64_t budget_cat = std::min<uint64_t>(girl->budget_cat, kDynamicSlotMaxCat);
  lock.unlock();

  std::vector<uint8_t> in_tpr;
  std::vector<uint8_t> in_cat;
  if (!resolver(base_tpr, base_cat, &in_tpr, &in_cat) || in_tpr.empty() || in_cat.empty()) {
    return std::nullopt;
  }

  SpliceOutput out;
  try {
    const SpliceInput sin{
        target_char,
        in_tpr,
        in_cat,
        budget_tpr,
        budget_cat,
        {chunk_ptrs[0].get(), chunk_ptrs[1].get(), chunk_ptrs[2].get()},
        fits,
    };
    out = SpliceCostume(sin);
  } catch (const sc::ConvertError&) {
    return std::nullopt;
  }
  if (out.tpr.empty() || out.cat.empty() || out.tpr.size() > kDynamicSlotMaxTpr ||
      out.cat.size() > kDynamicSlotMaxCat) {
    return std::nullopt;
  }

  auto tpr_sp = std::make_shared<const std::vector<uint8_t>>(std::move(out.tpr));
  auto cat_sp = std::make_shared<const std::vector<uint8_t>>(std::move(out.cat));

  lock.lock();
  if (!s.active) return std::nullopt;
  EnsureDynamicSourcesLocked(s);

  std::shared_ptr<const std::vector<uint8_t>> final_tpr = tpr_sp;
  std::shared_ptr<const std::vector<uint8_t>> final_cat = cat_sp;
  if (const auto race = s.lru_map.find(key); race != s.lru_map.end()) {
    s.lru_list.splice(s.lru_list.begin(), s.lru_list, race->second);
    ++s.stats.cache_hits;
    final_tpr = race->second->tpr;
    final_cat = race->second->cat;
  } else {
    ++s.stats.cache_misses;
    ++s.stats.splice_runs;
    s.lru_list.push_front(CacheEntry{key, tpr_sp, cat_sp});
    s.lru_map.emplace(key, s.lru_list.begin());
    while (s.lru_list.size() > kLruCacheCapacity) {
      const CacheKey evict_key = s.lru_list.back().key;
      s.lru_map.erase(evict_key);
      s.lru_list.pop_back();
    }
  }

  const SlotState* live = SelectSlotLocked(s, slot, is_preview, base_tpr, base_cat);
  if (!live) {
    return passthrough(false);
  }
  if (live->sel.Empty()) {
    return passthrough(true);
  }
  const CacheKey live_key{live->character, base_tpr, base_cat, live->sel.head, live->sel.eyes, live->sel.feet};
  if (!(live_key == key)) {
    return passthrough(false);
  }

  const std::pair<uint16_t, uint16_t> live_pair{
      static_cast<uint16_t>(s.dyn_first_file + 2u * out_idx),
      static_cast<uint16_t>(s.dyn_first_file + 2u * out_idx + 1u),
  };
  swap_and_record(final_tpr, final_cat);
  return live_pair;
}

void SetBaseFileResolver(BaseFileResolver resolver) {
  RuntimeState& s = State();
  std::lock_guard<std::mutex> lock(s.mu);
  s.base_resolver = std::move(resolver);
  s.lru_map.clear();
  s.lru_list.clear();
}

void ConfigureDynamicBase(uint16_t first_file, uint32_t first_entry, uint8_t chrone_ptid) {
  RuntimeState& s = State();
  std::lock_guard<std::mutex> lock(s.mu);
  s.dyn_first_file = first_file;
  s.dyn_first_entry = first_entry;
  s.chrone_ptid = chrone_ptid;
}

std::array<std::shared_ptr<afs::DynamicMemorySource>, kDynamicSlotCount * 2> DynamicSources() {
  RuntimeState& s = State();
  std::lock_guard<std::mutex> lock(s.mu);
  EnsureDynamicSourcesLocked(s);
  return s.dyn_sources;
}

void SetChroneOverlay(std::shared_ptr<const afs::Overlay> overlay) {
  RuntimeState& s = State();
  std::lock_guard<std::mutex> lock(s.mu);
  s.chrone_overlay = std::move(overlay);
}

bool TryGetDynamicEntryInfo(uint8_t ptid, uint32_t entry_id, uint64_t* out_offset,
                            uint64_t* out_size) {
  std::shared_ptr<const afs::Overlay> ov;
  {
    RuntimeState& s = State();
    std::lock_guard<std::mutex> lock(s.mu);
    if (!s.active || ptid != s.chrone_ptid || !s.chrone_overlay) return false;
    if (entry_id < s.dyn_first_entry || entry_id >= s.dyn_first_entry + kDynamicSlotCount * 2u) {
      return false;
    }
    ov = s.chrone_overlay;
  }
  return ov->DynamicEntryInfo(entry_id, out_offset, out_size);
}

uint64_t SlotGeneration(int slot, bool is_preview) {
  if (slot < 0 || slot >= 4) return 0;
  RuntimeState& s = State();
  std::lock_guard<std::mutex> lock(s.mu);
  const size_t out_idx = (is_preview ? 0u : kPreviewSlotCount) + static_cast<size_t>(slot);
  return s.out_slots[out_idx].generation;
}

std::optional<std::pair<uint16_t, uint16_t>> DynamicPairForSlot(int slot, bool is_preview) {
  if (slot < 0 || slot >= 4) return std::nullopt;
  RuntimeState& s = State();
  std::lock_guard<std::mutex> lock(s.mu);
  const size_t idx = (is_preview ? 0u : kPreviewSlotCount) + static_cast<size_t>(slot);
  return std::pair<uint16_t, uint16_t>{
      static_cast<uint16_t>(s.dyn_first_file + 2u * idx),
      static_cast<uint16_t>(s.dyn_first_file + 2u * idx + 1u),
  };
}

RuntimeStats GetRuntimeStats() {
  RuntimeState& s = State();
  std::lock_guard<std::mutex> lock(s.mu);
  return s.stats;
}

void ClearAllSelections() {
  RuntimeState& s = State();
  std::lock_guard<std::mutex> lock(s.mu);
  s.slots = {};
  for (OutputSlotState& out : s.out_slots) {
    if (out.last_active_was_dynamic) {
      out.last_active_was_dynamic = false;
      ++out.generation;
    }
  }
  s.match_bindings = {};
}

void ClearRuntime() {
  RuntimeState& s = State();
  std::lock_guard<std::mutex> lock(s.mu);
  s.active = false;
  s.checksum.clear();
  s.chunks.clear();
  s.slots = {};
  s.out_slots = {};
  s.match_bindings = {};
  s.lru_map.clear();
  s.lru_list.clear();
  s.base_resolver = {};
  s.chrone_overlay.reset();
  s.dyn_first_file = static_cast<uint16_t>(suits::extra::kDynamicDefaultFirst);
  s.dyn_first_entry = suits::extra::kRetailEntries + suits::extra::kFiles;
  s.chrone_ptid = suits::extra::kArchiveId;
  s.stats = {};
  ResetDynamicSourcesLocked(s);
}

}  // namespace doa4::acc
