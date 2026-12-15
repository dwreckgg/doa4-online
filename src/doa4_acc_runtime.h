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

bool RuntimeActive();
std::string RuntimeChecksum();

void SetPreviewSelection(int select_slot, uint8_t character, uint16_t base_tpr, uint16_t base_cat,
                         AccessorySelection sel);
void SetMatchSelection(int fighter_slot, uint8_t character, uint16_t base_tpr, uint16_t base_cat,
                       AccessorySelection sel);

// Returns std::nullopt when inactive or AccessorySelection is (0, 0, 0) for zero-overhead passthrough.
// Otherwise ensures the dynamic slot's DynamicMemorySources contain the spliced costume (hitting
// the LRU cache when available) and returns its dedicated (tpr_file, cat_file) pair.
std::optional<std::pair<uint16_t, uint16_t>> ResolveDynamicPair(int slot, bool is_preview, uint16_t base_tpr,
                                                                uint16_t base_cat);

// Host/app wiring & diagnostics:
void SetBaseFileResolver(BaseFileResolver resolver);
void ConfigureDynamicBase(uint16_t first_file, uint32_t first_entry, uint8_t chrone_ptid);
std::array<std::shared_ptr<afs::DynamicMemorySource>, kDynamicSlotCount * 2> DynamicSources();
void SetChroneOverlay(std::shared_ptr<const afs::Overlay> overlay);
bool TryGetDynamicEntryInfo(uint8_t ptid, uint32_t entry_id, uint64_t* out_offset, uint64_t* out_size);
uint64_t SlotGeneration(int slot, bool is_preview);
std::optional<std::pair<uint16_t, uint16_t>> DynamicPairForSlot(int slot, bool is_preview);
RuntimeStats GetRuntimeStats();
void ClearRuntime();

}  // namespace doa4::acc
