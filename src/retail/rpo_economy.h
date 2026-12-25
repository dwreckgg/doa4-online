// Pure host-testable economy state, bounded RFC 1950 zlib codec (miniz), Function_824BB948 default blobs,
// DAT_830f5228 profile hydration/migration/rollback helpers, and match-outcome mapping. Zero SDK dependencies.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include "rpo_wire.h"

namespace doa4::rpo::economy {

// Layout of DAT_830f5228 (DAT_83035cc8 + 0x40B0), matching Function_824BB948 and server/internal/economy.
inline constexpr size_t kEquipOff = 0x0000;
inline constexpr size_t kEquipSize = 0x0C80;     // 3,200 B: avatar/part/lobby equip (+0x0000..+0x0C7F)
inline constexpr size_t kOwnedOff = 0x0C80;      // 8,260 B: owned bitsets (+0x0C80..+0x2CC3)
inline constexpr size_t kOwnedSize = 0x2044;
inline constexpr size_t kNewBadgesOff = 0x2CC4;  // 8,260 B: "NEW!" unseen-badge bitsets (+0x2CC4..+0x4D07)
inline constexpr size_t kCashOff = 0x4EC8;       // u64 BE Zack Cash balance
inline constexpr size_t kPlaytimeOff = 0x4ED0;   // u64 BE cumulative online playtime (seconds)
inline constexpr size_t kMilestoneOff = 0x4ED8;  // u64 BE last claimed playtime milestone (seconds)
inline constexpr size_t kProfileBlockSize = 0x4EE0;

inline constexpr size_t kLobbyMaskOffInOwned = 0x2020;  // BE u32 inside owned (DAT_830f5228 + 0x2CA0)
inline constexpr uint32_t kAllLobbiesMask = 0x7FEu;     // bits 1..10
inline constexpr uint8_t kMinLobbyId = 1;
inline constexpr uint8_t kMaxLobbyId = wire::kMaxLobbyId;

inline constexpr uint64_t kMaxZackCash = 999999999ull;
inline constexpr uint64_t kDefaultNewCash = 10000ull;

struct State {
  bool migrated = false;
  bool migration_eligible = false;
  bool force_clear_new_badges = false;
  uint32_t reset_epoch = 0;
  int64_t gp_0e = 0;
  int64_t gp_0f = 0;
  uint64_t zack_cash = 0;
  uint64_t playtime_sec = 0;
  uint64_t milestone_sec = 0;
  std::vector<uint8_t> owned;
  std::vector<uint8_t> equip;
  bool loaded = false;
  bool hydrated_once = false;

  bool operator==(const State&) const = default;
};

struct PurchaseSnapshot {
  std::array<uint8_t, kOwnedSize> owned{};
  std::array<uint8_t, kOwnedSize> new_badges{};
  uint64_t zack_cash = 0;
  bool valid = false;

  bool operator==(const PurchaseSnapshot&) const = default;
};

// Compresses raw bytes into an RFC 1950 zlib stream compatible with Go compress/zlib.
// Returns an empty vector on compression failure or if compressed output exceeds wire::kMaxEconomyBlob.
std::vector<uint8_t> CompressBlob(std::span<const uint8_t> raw);

// Decompresses an RFC 1950 zlib stream using streaming mz_inflate into a fixed (want_len + 1) buffer.
// Rejects empty input, header/deflate corruption, Adler-32 mismatch, trailing bytes, wrong output length,
// and decompression bombs (> want_len bytes) by returning std::nullopt.
std::optional<std::vector<uint8_t>> DecompressBlobExact(std::span<const uint8_t> z, size_t want_len);

// Validates and decodes wire::EconomyState into an economy::State (loaded = true, hydrated_once = false).
// When migration_eligible is unset (or owned_z / equip_z is non-empty), strictly decompresses owned_z to
// kOwnedSize and equip_z to kEquipSize via DecompressBlobExact.
std::optional<State> FromWire(const wire::EconomyState& msg);

// Returns fresh copies of Function_824BB948's default owned and equip blobs (matching Go economy.Default*).
std::vector<uint8_t> BuildDefaultOwned();
std::vector<uint8_t> BuildDefaultEquip();

// Reads big-endian Zack Cash, playtime, milestone, and compresses owned/equip from DAT_830f5228 for migration.
wire::EconomyMigrate SnapshotForMigration(std::span<const uint8_t, kProfileBlockSize> shop_block);

// Hydrates DAT_830f5228 from an authoritative State. Zeros the 0x2044-byte NEW badge mirror at +0x2CC4
// ONLY when st.force_clear_new_badges is true; preserves daily shop stock (+0x4D08..+0x4EC7).
// Returns false without modifying shop_block if st is not loaded, blob sizes mismatch, or cash > kMaxZackCash.
bool HydrateProfileBlock(std::span<uint8_t, kProfileBlockSize> shop_block, const State& st);

// Captures and restores owned (+0x0C80), NEW badges (+0x2CC4), and BE u64 Zack Cash (+0x4EC8) byte-for-byte.
PurchaseSnapshot SnapshotPurchase(std::span<const uint8_t, kProfileBlockSize> shop_block);
void RestorePurchase(std::span<uint8_t, kProfileBlockSize> shop_block, const PurchaseSnapshot& snap);

// Returns the owned lobby bitmask (bits 1..10) from BE u32 at owned + 0x2020, or 0 if size != kOwnedSize.
uint32_t OwnedLobbiesMask(std::span<const uint8_t> owned);

// Diffs BE u32 lobby masks at +0x2020 between old_owned and new_owned; returns lobby id 1..10 if
// no lobby bit was cleared and exactly 1 new lobby bit (1..10) was set, else 0.
uint8_t ExtractPickedLobbyId(std::span<const uint8_t> old_owned, std::span<const uint8_t> new_owned);

// Maps match outcome booleans to wire::kMatchOutcome* constants (0 if local_team > 1).
uint8_t BuildMatchOutcome(uint8_t local_team, bool local_won, bool draw, bool forfeit_by_other, bool forfeit_by_self);

// Active bout Alpha-152 detection addresses (re/decomp/fight2/823E98D8.c & fight3/823E6158.c).
inline constexpr uint8_t kAlpha152CharId = 16u;
inline constexpr uint32_t kSingleFighterTableAddr = 0x83033B40u;
inline constexpr uint32_t kSingleFighterStride = 0x9Cu;
inline constexpr uint32_t kSingleFighterCharOff = 1u;
inline constexpr uint32_t kTagFighterTableAddr = 0x830AD108u;
inline constexpr uint32_t kTagFighterTeamStride = 0x4Du;
inline constexpr uint32_t kTagFighterSlotStride = 5u;

// Pure host-testable Alpha-152 bout detector (checks Single fighter slots, and in Tag checks all 4 tag slots plus
// Single fighter slots as a safety fallback).
bool IsAlpha152InBout(const std::function<uint8_t(uint32_t)>& read_u8, bool is_tag);
bool IsAlpha152InBout(const uint8_t* base, bool is_tag);

}  // namespace doa4::rpo::economy
