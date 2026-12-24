// Runtime DOAX2 accessory manager, LRU splicer cache, and dynamic AFS slot bindings.
// Pure C++ (no Windows or SDK headers), portable across host tests and Linux/Windows builds.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "doa4_acc_recipe.h"
#include "doa4_afs_overlay.h"

namespace doa4::acc {

inline constexpr size_t kPreviewSlotCount = 4;
inline constexpr size_t kMatchSlotCount = 4;
inline constexpr size_t kDynamicSlotCount = kPreviewSlotCount + kMatchSlotCount;  // 8 pairs (16 entries)
inline constexpr size_t kLruCacheCapacity = 16;

// Per-slot runtime buffer ceilings (+0x400000 / 4 MiB above retail 0x1400000 whole .tpr budget,
// guaranteeing >= +0x280000 headroom over stock DOA4 and covering every girl up to Tina 0x1600000).
inline constexpr uint64_t kDynamicSlotMaxTpr = 0x1800000ull;
inline constexpr uint64_t kDynamicSlotMaxCat = 0x400000ull;

using BaseFileResolver = std::function<bool(uint16_t tpr_file, uint16_t cat_file,
                                            std::vector<uint8_t>* out_tpr, std::vector<uint8_t>* out_cat)>;

struct RuntimeStats {
  uint64_t splice_runs = 0;
  uint64_t cache_hits = 0;
  uint64_t cache_misses = 0;
  uint64_t passthrough_calls = 0;
};

// Initializes runtime state from <user_data_root>/doax2_accessories/.
// Missing folder leaves RuntimeActive() == false and returns true (zero errors).
// Present-but-corrupt folder leaves RuntimeActive() == false and returns false with *note set.
bool InitializeRuntime(const std::filesystem::path& user_data_root, std::string* note);

// True when the accessory folder is imported and loaded (independent of the user's Extras toggle).
bool RuntimeLoaded();
// Live user toggle from Esc -> Extras (doa4_doax2_accessories, default true).
// When false, Level 3 picker and accessory splicing are suppressed locally and online while DOAX2 swimsuits stay usable.
bool AccessoriesEnabled();
void SetAccessoriesEnabled(bool enabled);
// True when accessories are both loaded and enabled by the user toggle.
bool RuntimeActive();

// What the loader's tick (the hook on sub_823FE150) does with a load slot's dynamic file pair, by the slot's status before
// the tick: a load starts at 0, runs through 1..10 and is finished above that. The pair is chosen at the start and kept
// until the load is finished, whatever the player switches in between.
enum class PairStep { kDecide, kKeep, kDrop };
constexpr PairStep PairStepFor(uint8_t status) {
  return status == 0u ? PairStep::kDecide : status <= 10u ? PairStep::kKeep : PairStep::kDrop;
}
std::string RuntimeChecksum();

void SetPreviewSelection(int select_slot, uint8_t character, uint16_t base_tpr, uint16_t base_cat,
                         AccessorySelection sel);
void SetMatchSelection(int fighter_slot, uint8_t character, uint16_t base_tpr, uint16_t base_cat,
                       AccessorySelection sel);

// Snapshot of a guest kLoadSlots[0..3] row (+0 status, +2 used, +3 character, +4 model).
struct LoadSlotSnap {
  uint8_t status = 0xFFu;
  uint8_t used = 0u;
  uint8_t character = 0xFFu;
  uint8_t model = 0xFFu;
};

enum class MatchFallbackMode : uint8_t {
  kNone = 0,          // Strict: exact fighter_hint (or load_slot when unbound).
  kTeamParity = 1,    // Tag/Survival preload (sub_823EEA34, r5 ^ 2): try load_slot, then load_slot ^ 2.
  kAnyFreeSlot = 2,   // Legacy free-slot fallback: restricted to exact load_slot (never borrows other fighters/teams).
};

// Predicts which kLoadSlots index [0..3] sub_823FE870 will pick given pre-call snapshots.
uint8_t PredictChosenLoadSlot(uint32_t req_slot, const std::array<LoadSlotSnap, kMatchSlotCount>& pre);

// Identifies which kLoadSlots index [0..3] sub_823FE870 selected across pre -> post snapshots.
// When req_slot < kMatchSlotCount, returns req_slot; when req_slot == 255, finds the slot that
// entered loading state 0, falling back to loc_823FE8A4's free-slot search on pre.
uint8_t DetectChosenLoadSlot(uint32_t req_slot, const std::array<LoadSlotSnap, kMatchSlotCount>& pre,
                             const std::array<LoadSlotSnap, kMatchSlotCount>& post);

// Records how match `load_slot` [0..3] maps to a fighter's SetMatchSelection (`fighter_hint` in 0..3,
// or -1 when unknown as in Tag r5^2 / free-slot callers). Output dynamic buffers remain keyed by load_slot.
void BindMatchLoadSlot(int load_slot, int fighter_hint, uint8_t character, MatchFallbackMode fallback);

// Returns true when guest RAM slot `load_slot` [0..3] currently holds a different AccessorySelection
// than what the caller wants for (is_preview, fighter_hint, character, fallback, base_tpr, base_cat).
// Used by sub_823FE870 (bypass (char, model) early-return) and sub_823FE9D0 (reject stale slot reuse).
bool SlotNeedsReloadFor(int load_slot, bool is_preview, int fighter_hint, uint8_t character,
                        MatchFallbackMode fallback, uint16_t base_tpr, uint16_t base_cat);

// Returns true when guest RAM slot `load_slot` [0..3] currently holds (or is loading) non-empty accessories.
bool GuestSlotHasAccessories(int load_slot);

// Records what AccessorySelection guest RAM slot `load_slot` [0..3] is now loading (called after sub_823FE870
// starts a load, so concurrent/subsequent sub_823FE9D0 and sub_823FE870 checks see the in-flight target).
void RecordGuestSlotPending(int load_slot, bool is_preview, int fighter_hint, uint8_t character,
                            MatchFallbackMode fallback, uint16_t base_tpr, uint16_t base_cat,
                            bool force_bare = false);

// Records that guest RAM slot `load_slot` [0..3] is loading/loaded bare (no accessories).
void RecordGuestSlotBare(int load_slot, uint8_t character, uint16_t base_tpr, uint16_t base_cat);

// Clears the tracked guest RAM state for `load_slot` [0..3].
void InvalidateGuestLoadedSlot(int load_slot);

// Returns std::nullopt when inactive or AccessorySelection is (0, 0, 0) for zero-overhead passthrough.
// Otherwise ensures the dynamic slot's DynamicMemorySources contain the spliced costume (hitting
// the LRU cache when available) and returns its dedicated (tpr_file, cat_file) pair.
std::optional<std::pair<uint16_t, uint16_t>> ResolveDynamicPair(int slot, bool is_preview, uint16_t base_tpr,
                                                                uint16_t base_cat);

// Last error note from ResolveDynamicPair (empty when the last call succeeded or passed through cleanly).
std::string LastResolveError();

// Host/app wiring & diagnostics:
void SetBaseFileResolver(BaseFileResolver resolver);
void ConfigureDynamicBase(uint16_t first_file, uint32_t first_entry, uint8_t chrone_ptid);
std::array<std::shared_ptr<afs::DynamicMemorySource>, kDynamicSlotCount * 2> DynamicSources();
void SetChroneOverlay(std::shared_ptr<const afs::Overlay> overlay);
bool TryGetDynamicEntryInfo(uint8_t ptid, uint32_t entry_id, uint64_t* out_offset, uint64_t* out_size);
uint64_t SlotGeneration(int slot, bool is_preview);
std::optional<std::pair<uint16_t, uint16_t>> DynamicPairForSlot(int slot, bool is_preview);
RuntimeStats GetRuntimeStats();
void ClearAllSelections();
void ClearRuntime();

}  // namespace doa4::acc
