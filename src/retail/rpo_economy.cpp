#include "rpo_economy.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>

#include "miniz.h"

namespace doa4::rpo::economy {
namespace {

uint32_t LoadBe32(std::span<const uint8_t, 4> p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

uint64_t LoadBe64(std::span<const uint8_t, 8> p) {
  uint64_t v = 0;
  for (size_t i = 0; i < 8; ++i) {
    v = (v << 8) | static_cast<uint64_t>(p[i]);
  }
  return v;
}

void StoreBe64(std::span<uint8_t, 8> p, uint64_t v) {
  for (size_t i = 0; i < 8; ++i) {
    p[i] = static_cast<uint8_t>(v >> (8 * (7 - i)));
  }
}

struct InflateGuard {
  mz_stream* stream = nullptr;
  ~InflateGuard() {
    if (stream != nullptr) {
      mz_inflateEnd(stream);
    }
  }
};

}  // namespace

std::vector<uint8_t> CompressBlob(std::span<const uint8_t> raw) {
  if (raw.size() > std::numeric_limits<unsigned int>::max() ||
      raw.size() > std::numeric_limits<mz_ulong>::max()) {
    return {};
  }
  const mz_ulong bound = mz_compressBound(static_cast<mz_ulong>(raw.size()));
  if (bound == 0 || bound > std::numeric_limits<unsigned int>::max()) {
    return {};
  }

  std::vector<uint8_t> out(static_cast<size_t>(bound));
  mz_ulong out_len = bound;
  const unsigned char empty_sentinel = 0;
  const unsigned char* src = raw.empty() ? &empty_sentinel : raw.data();
  const int status = mz_compress2(out.data(), &out_len, src, static_cast<mz_ulong>(raw.size()), MZ_DEFAULT_COMPRESSION);
  if (status != MZ_OK || out_len > wire::kMaxEconomyBlob) {
    return {};
  }
  out.resize(static_cast<size_t>(out_len));
  return out;
}

std::optional<std::vector<uint8_t>> DecompressBlobExact(std::span<const uint8_t> z, size_t want_len) {
  if (z.empty() || z.size() > std::numeric_limits<unsigned int>::max() ||
      want_len >= std::numeric_limits<unsigned int>::max()) {
    return std::nullopt;
  }

  // Fixed want_len + 1 output buffer bounds memory and forces mz_inflate to fail on bombs without reallocating.
  std::vector<uint8_t> out(want_len + 1u);
  mz_stream stream{};
  stream.next_in = z.data();
  stream.avail_in = static_cast<unsigned int>(z.size());
  stream.next_out = out.data();
  stream.avail_out = static_cast<unsigned int>(out.size());

  if (mz_inflateInit(&stream) != MZ_OK) {
    return std::nullopt;
  }
  const InflateGuard guard{&stream};

  const int status = mz_inflate(&stream, MZ_FINISH);
  if (status != MZ_STREAM_END || stream.total_out != want_len || stream.avail_in != 0u) {
    return std::nullopt;
  }

  out.resize(want_len);
  return out;
}

std::optional<State> FromWire(const wire::EconomyState& msg) {
  constexpr uint8_t kValidFlags =
      wire::kEconomyFlagMigrated | wire::kEconomyFlagMigrationEligible | wire::kEconomyFlagForceClearNewBadges;
  if ((msg.flags & ~kValidFlags) != 0u) {
    return std::nullopt;
  }
  if (msg.zack_cash > kMaxZackCash) {
    return std::nullopt;
  }
  if (msg.owned_z.size() > wire::kMaxEconomyBlob || msg.equip_z.size() > wire::kMaxEconomyBlob) {
    return std::nullopt;
  }

  State st;
  st.migrated = (msg.flags & wire::kEconomyFlagMigrated) != 0u;
  st.migration_eligible = (msg.flags & wire::kEconomyFlagMigrationEligible) != 0u;
  st.force_clear_new_badges = (msg.flags & wire::kEconomyFlagForceClearNewBadges) != 0u;
  st.reset_epoch = msg.reset_epoch;
  st.gp_0e = msg.gp_0e;
  st.gp_0f = msg.gp_0f;
  st.zack_cash = msg.zack_cash;
  st.playtime_sec = msg.playtime_sec;
  st.milestone_sec = msg.milestone_sec;
  st.loaded = true;
  st.hydrated_once = false;

  if (!st.migration_eligible || !msg.owned_z.empty()) {
    auto owned = DecompressBlobExact(msg.owned_z, kOwnedSize);
    if (!owned) {
      return std::nullopt;
    }
    st.owned = std::move(*owned);
  }
  if (!st.migration_eligible || !msg.equip_z.empty()) {
    auto equip = DecompressBlobExact(msg.equip_z, kEquipSize);
    if (!equip) {
      return std::nullopt;
    }
    st.equip = std::move(*equip);
  }
  return st;
}

std::vector<uint8_t> BuildDefaultOwned() {
  std::vector<uint8_t> b(kOwnedSize, 0u);
  // Function_824BB948: BE u32 0x04000001 at +0x0000, BE u32 0x00000080 at +0x0040, 0x01 at +0x2040.
  b[0x0000] = 0x04u;
  b[0x0001] = 0x00u;
  b[0x0002] = 0x00u;
  b[0x0003] = 0x01u;
  b[0x0043] = 0x80u;
  b[0x2040] = 0x01u;
  return b;
}

std::vector<uint8_t> BuildDefaultEquip() {
  std::vector<uint8_t> b(kEquipSize, 0u);
  // Function_824BB948: BE u16 0x001A at +0x0000, 255 avatar slots (index byte at +0x0004 + i*12),
  // 0x09 at +0x0C04, and 30 lobby slots initialized to BE u16 0xFFFF at +0x0C08 + k*4.
  b[0x0000] = 0x00u;
  b[0x0001] = 0x1Au;
  for (size_t i = 0; i < 255u; ++i) {
    b[0x0004u + i * 12u] = static_cast<uint8_t>(i);
  }
  b[0x0C04] = 9u;
  for (size_t k = 0; k < 30u; ++k) {
    const size_t off = 0x0C08u + k * 4u;
    b[off] = 0xFFu;
    b[off + 1u] = 0xFFu;
  }
  return b;
}

wire::EconomyMigrate SnapshotForMigration(std::span<const uint8_t, kProfileBlockSize> shop_block) {
  wire::EconomyMigrate msg;
  msg.zack_cash = LoadBe64(shop_block.subspan<kCashOff, 8>());
  msg.playtime_sec = LoadBe64(shop_block.subspan<kPlaytimeOff, 8>());
  msg.milestone_sec = LoadBe64(shop_block.subspan<kMilestoneOff, 8>());
  msg.owned_z = CompressBlob(shop_block.subspan<kOwnedOff, kOwnedSize>());
  msg.equip_z = CompressBlob(shop_block.subspan<kEquipOff, kEquipSize>());
  return msg;
}

bool HydrateProfileBlock(std::span<uint8_t, kProfileBlockSize> shop_block, const State& st) {
  if (!st.loaded || st.owned.size() != kOwnedSize || st.equip.size() != kEquipSize || st.zack_cash > kMaxZackCash) {
    return false;
  }

  std::memcpy(shop_block.data() + kEquipOff, st.equip.data(), kEquipSize);
  std::memcpy(shop_block.data() + kOwnedOff, st.owned.data(), kOwnedSize);
  if (st.force_clear_new_badges) {
    std::memset(shop_block.data() + kNewBadgesOff, 0, kOwnedSize);
  }
  StoreBe64(shop_block.subspan<kCashOff, 8>(), st.zack_cash);
  StoreBe64(shop_block.subspan<kPlaytimeOff, 8>(), st.playtime_sec);
  StoreBe64(shop_block.subspan<kMilestoneOff, 8>(), st.milestone_sec);
  return true;
}

PurchaseSnapshot SnapshotPurchase(std::span<const uint8_t, kProfileBlockSize> shop_block) {
  PurchaseSnapshot snap;
  std::memcpy(snap.owned.data(), shop_block.data() + kOwnedOff, kOwnedSize);
  std::memcpy(snap.new_badges.data(), shop_block.data() + kNewBadgesOff, kOwnedSize);
  snap.zack_cash = LoadBe64(shop_block.subspan<kCashOff, 8>());
  snap.valid = true;
  return snap;
}

void RestorePurchase(std::span<uint8_t, kProfileBlockSize> shop_block, const PurchaseSnapshot& snap) {
  if (!snap.valid) {
    return;
  }
  std::memcpy(shop_block.data() + kOwnedOff, snap.owned.data(), kOwnedSize);
  std::memcpy(shop_block.data() + kNewBadgesOff, snap.new_badges.data(), kOwnedSize);
  StoreBe64(shop_block.subspan<kCashOff, 8>(), snap.zack_cash);
}

uint32_t OwnedLobbiesMask(std::span<const uint8_t> owned) {
  if (owned.size() != kOwnedSize) {
    return 0u;
  }
  return LoadBe32(owned.subspan<kLobbyMaskOffInOwned, 4>()) & kAllLobbiesMask;
}

uint8_t ExtractPickedLobbyId(std::span<const uint8_t> old_owned, std::span<const uint8_t> new_owned) {
  if (old_owned.size() != kOwnedSize || new_owned.size() != kOwnedSize) {
    return 0u;
  }
  const uint32_t old_mask = OwnedLobbiesMask(old_owned);
  const uint32_t new_mask = OwnedLobbiesMask(new_owned);
  if ((old_mask & ~new_mask) != 0u) {
    return 0u;
  }
  const uint32_t added = new_mask & ~old_mask;
  if (std::popcount(added) != 1) {
    return 0u;
  }
  const uint8_t id = static_cast<uint8_t>(std::countr_zero(added));
  return (id >= kMinLobbyId && id <= kMaxLobbyId) ? id : 0u;
}

uint8_t BuildMatchOutcome(uint8_t local_team, bool local_won, bool draw, bool forfeit_by_other, bool forfeit_by_self) {
  if (local_team > 1u) {
    return 0u;
  }
  if (forfeit_by_self) {
    return wire::kMatchOutcomeForfeitBySelf;
  }
  if (forfeit_by_other) {
    return wire::kMatchOutcomeForfeitByOther;
  }
  if (draw) {
    return wire::kMatchOutcomeDraw;
  }
  if (local_team == 0u) {
    return local_won ? wire::kMatchOutcomeTeamAWin : wire::kMatchOutcomeTeamBWin;
  }
  return local_won ? wire::kMatchOutcomeTeamBWin : wire::kMatchOutcomeTeamAWin;
}

bool IsAlpha152InBout(const std::function<uint8_t(uint32_t)>& read_u8, bool is_tag) {
  if (!read_u8) {
    return false;
  }
  if (is_tag) {
    for (uint32_t slot = 0; slot < 4u; ++slot) {
      const uint32_t addr =
          kTagFighterTableAddr + (slot & 1u) * kTagFighterTeamStride + (slot >> 1u) * kTagFighterSlotStride;
      if (read_u8(addr) == kAlpha152CharId) {
        return true;
      }
    }
  }
  for (uint32_t slot = 0; slot < 2u; ++slot) {
    const uint32_t addr = kSingleFighterTableAddr + slot * kSingleFighterStride + kSingleFighterCharOff;
    if (read_u8(addr) == kAlpha152CharId) {
      return true;
    }
  }
  return false;
}

bool IsAlpha152InBout(const uint8_t* base, bool is_tag) {
  if (!base) {
    return false;
  }
  return IsAlpha152InBout([base](uint32_t addr) -> uint8_t { return base[addr]; }, is_tag);
}

}  // namespace doa4::rpo::economy
