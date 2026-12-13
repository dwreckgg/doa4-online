// Pure per-character RANDOM costume slot & variant policy module (no SDK / rex headers).
//
// Governs:
// - Mapping between real costume counts (capped at kMaxRealCostumes = 254) and select-list counts (+1 for RANDOM).
// - Confirm-button underwear decode (A/X/Y/Start + Lei Fang's Y+held confirm sites).
// - DOA2U format 2 outfit parts policy: hairstyles roll uniformly; Leon (charId 8) accessories never roll randomly and
//   keep original retail DOA2U glasses on leo03 (g1) / leo04 (g2) / leo06 (g3) and none elsewhere.
// - Retail DOA4 hairstyle variant table (verified against retail default.xex costume tables): only genuine hairstyle
//   variants (Kasumi cos 0..6, Lei Fang cos 0..6 incl. Y+held) are rolled; masks/glasses/body swaps (Lisa, Hitomi cos 8)
//   stay at variant 0.
// - Unified RollRandomCostumeAndVariant used by main select (sub_82523120 / Mode 3) and the in-room quick picker.

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "doa4_library.h"

namespace doa4::random_costume_slot {

// Real costumes are bounded to 0..253 (at most 254), reserving index actual_count (<= 254) for the live RANDOM cursor,
// 0xFE (254) for the committed sentinel in 0x831030BC, and 0xFF (255) untouched as DOA4's empty/OOB marker.
inline constexpr uint32_t kMaxRealCostumes = 254;
inline constexpr uint8_t kRandomCostumeSentinel = 0xFE;

// Appends the RANDOM row when a character has at least one real costume (0 -> 0, else min(actual, 254) + 1 <= 255).
uint32_t ListCountWithRandom(uint32_t actual_count);

// Strips the appended RANDOM row back to the real costume count (0 -> 0, 1 -> 1, >= 2 -> list_count - 1).
uint32_t ActualCountFromList(uint32_t list_count);

// True when `costume` points at the appended RANDOM row (`list_count >= 2 && costume == list_count - 1`).
bool IsRandomCursor(uint32_t costume, uint32_t list_count);

// Underwear button index (0=A, 1=X, 2=Y, 3=Start) from a sub_82525848 confirm call's (lr, r5).
// Lei Fang's Y+held confirm sites pass r5 in 4..9 and map to Y (2); out-of-range values fall back to 0.
uint8_t UnderwearButtonFromConfirm(uint32_t lr, int r5);

enum class PartsKind : uint8_t { kNone = 0, kHairstyle = 1, kAccessory = 2 };

struct PartsPolicy {
  PartsKind kind = PartsKind::kNone;
  uint8_t rows = 1;
  uint8_t underwear = 1;
  uint8_t default_row = 0;
  bool operator==(const PartsPolicy&) const = default;
};

// Derives a format 2 outfit's parts policy from its parsed manifest record.
PartsPolicy PolicyFromOutfit(const library::Outfit& outfit);

// Derives a remote peer's format 2 outfit policy from its client catalog entry.
PartsPolicy PolicyFromRemoteCatalogEntry(uint8_t character, uint8_t underwear, uint8_t rows, uint8_t default_row);

// Startup registry of local format 2 outfit policies keyed by (character, first_model).
// Threading contract: written once on the startup thread before any guest code runs (InstallLobbyCostumes) and
// read-only afterwards from any guest thread.
void SetLocalPolicies(int character, std::vector<std::pair<int, PartsPolicy>> by_first_model);
void ClearLocalPolicies();
std::optional<PartsPolicy> LocalPolicyOf(int character, int first_model);

// Startup registry of unmodified retail XEX costume maxima (costume_lists::kMax, 25 bytes), captured unconditionally
// in OnPostLoadXexImage before SetUpExtras / SetUpSuits so both offline play and DOA ONLINE rooms know exact
// retail_max[c]. Threading contract: single-thread startup-write, read-only afterwards.
void SetRetailMax(std::span<const uint8_t> kmax_bytes);
uint8_t RetailMaxOf(uint8_t character);

struct RetailHairstyles {
  std::array<uint8_t, 12> variants{};
  uint8_t count = 0;
};

// Verified retail DOA4 hairstyle variant indices for (character, costume) bounded by `< var_count`.
// Returns { {0}, 1 } for single-variant costumes and for retail accessory/mask/glasses/body-swap variants.
RetailHairstyles RetailHairstyleVariants(uint8_t character, uint8_t costume, uint8_t var_count);

struct RollInput {
  uint8_t character = 0;
  uint32_t actual_count = 0;
  uint8_t retail_max = 0;
  uint8_t underwear_button = 0;
  std::optional<uint8_t> avoid_costume;
  // Optional subset of real costume indices (used when a Costume Set Filter category other than ALL is active).
  // Empty = roll uniformly from [0, min(actual_count, kMaxRealCostumes)).
  std::vector<uint8_t> allowed_costumes;
};

struct CostumeMeta {
  std::optional<PartsPolicy> doa2u;
  uint8_t retail_var_count = 1;
};

struct RollResult {
  uint8_t costume = 0;
  uint8_t variant = 0;
  bool operator==(const RollResult&) const = default;
};

// Uniformly rolls a real costume in [0, min(actual_count, kMaxRealCostumes)) and its variant according to the DOA2U
// parts policy or retail hairstyle table. Avoids `avoid_costume` deterministically (+1 mod pool) when pool > 1.
RollResult RollRandomCostumeAndVariant(const RollInput& in, const std::function<CostumeMeta(uint8_t)>& lookup_meta,
                                       const std::function<uint32_t()>& draw31);

// Rolls a variant for Random Character (?) picks on multi-row hairstyle / colour-variant outfits: returns
// UniformBelow(policy->rows, draw31) * max(policy->underwear, 1) when policy && policy->rows > 1 &&
// policy->kind == PartsKind::kHairstyle (i.e. 0..rows-1 for underwear==1 colour-grouped swimsuits), else 0 with 0 draws.
uint8_t RollRandomCharacterVariant(const std::optional<PartsPolicy>& policy, const std::function<uint32_t()>& draw31);

// True exclusively for sub_82523120's Pass 2 Random Character (?) lookup call site (0x82523604); false for fixed /
// pre-resolved 0xFE slots (0x825231DC) and all other callers.
bool IsRandomCharacterLookupSite(uint32_t lr);

struct CommittedSlot {
  uint8_t team = 0;
  uint8_t idx = 0;
  uint8_t character = 0;
  uint8_t costume = 0;
  uint8_t variant = 0;
};

struct ResolvedRandomSlot {
  uint8_t team = 0;
  uint8_t idx = 0;
  uint8_t saved_button = 0;
  uint8_t rolled_costume = 0;
  uint8_t rolled_variant = 0;
};

struct SlotOwnerInfo {
  uint32_t actual_count = 0;
  uint8_t retail_max = 0;
  std::function<CostumeMeta(uint8_t)> lookup_meta;
  std::vector<uint8_t> allowed_costumes;
};

// Pure committed-slot resolver for sub_82523120 (initial match start + offline Versus Fight Again rematches +
// DOA ONLINE Host shared select). First pass records all fixed non-0xFE committed (character, costume) pairs;
// second pass resolves every 0xFE slot (with character < 25) in order with mirror-match avoidance (preferring an
// opposing team's slot, else any prior slot of the same character) and returns the replacements + saved confirm
// buttons so the hook can transiently write rolled picks and restore 0xFE afterward.
std::vector<ResolvedRandomSlot> ResolveCommittedRandomSlots(
    std::span<const CommittedSlot> slots, const std::function<SlotOwnerInfo(const CommittedSlot&)>& owner_for,
    const std::function<uint32_t()>& draw31);

}  // namespace doa4::random_costume_slot
