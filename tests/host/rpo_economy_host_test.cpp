// Host test for the pure economy module & bounded miniz zlib codec (src/retail/rpo_economy.h, rpo_economy.cpp).
// Built and run by run_rpo_economy_test.bat. Pure: no file, no socket, no thread, no SDK headers.

#include "../../src/retail/rpo_economy.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <span>
#include <vector>

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      std::fflush(stdout);                                        \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

namespace ec = doa4::rpo::economy;
namespace wire = doa4::rpo::wire;

namespace {

uint16_t ReadBe16(std::span<const uint8_t> b, size_t off) {
  return static_cast<uint16_t>((static_cast<uint16_t>(b[off]) << 8) | static_cast<uint16_t>(b[off + 1]));
}

uint32_t ReadBe32(std::span<const uint8_t> b, size_t off) {
  return (static_cast<uint32_t>(b[off]) << 24) | (static_cast<uint32_t>(b[off + 1]) << 16) |
         (static_cast<uint32_t>(b[off + 2]) << 8) | static_cast<uint32_t>(b[off + 3]);
}

uint64_t ReadBe64(std::span<const uint8_t> b, size_t off) {
  uint64_t v = 0;
  for (size_t i = 0; i < 8; ++i) {
    v = (v << 8) | static_cast<uint64_t>(b[off + i]);
  }
  return v;
}

void WriteBe32(std::span<uint8_t> b, size_t off, uint32_t v) {
  b[off] = static_cast<uint8_t>(v >> 24);
  b[off + 1] = static_cast<uint8_t>(v >> 16);
  b[off + 2] = static_cast<uint8_t>(v >> 8);
  b[off + 3] = static_cast<uint8_t>(v);
}

void WriteBe64(std::span<uint8_t> b, size_t off, uint64_t v) {
  for (size_t i = 0; i < 8; ++i) {
    b[off + i] = static_cast<uint8_t>(v >> (8 * (7 - i)));
  }
}

std::vector<uint8_t> PseudoRandomBytes(size_t n) {
  std::vector<uint8_t> out(n);
  uint32_t x = 0x12345678u;
  for (size_t i = 0; i < n; ++i) {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    out[i] = static_cast<uint8_t>(x);
  }
  return out;
}

// Pre-compressed 1 MiB (1,048,576 bytes) of 0x00 produced by standard RFC 1950 zlib.
std::vector<uint8_t> Precompressed1MiBZeroBomb() {
  std::vector<uint8_t> z = {
      0x78, 0x9C, 0xED, 0xC1, 0x31, 0x01, 0x00, 0x00, 0x00, 0xC2, 0xA0, 0xF5, 0x4F, 0x6D, 0x08, 0x5F, 0xA0,
  };
  z.resize(1033, 0x00);
  z.push_back(0x3E);
  z.push_back(0x03);
  z.push_back(0x00);
  z.push_back(0xF0);
  z.push_back(0x00);
  z.push_back(0x01);
  return z;
}

}  // namespace

static void Constants() {
  CHECK(ec::kEquipOff == 0x0000u);
  CHECK(ec::kEquipSize == 0x0C80u);
  CHECK(ec::kOwnedOff == 0x0C80u);
  CHECK(ec::kOwnedSize == 0x2044u);
  CHECK(ec::kNewBadgesOff == 0x2CC4u);
  CHECK(ec::kCashOff == 0x4EC8u);
  CHECK(ec::kPlaytimeOff == 0x4ED0u);
  CHECK(ec::kMilestoneOff == 0x4ED8u);
  CHECK(ec::kProfileBlockSize == 0x4EE0u);
  CHECK(ec::kLobbyMaskOffInOwned == 0x2020u);
  CHECK(ec::kAllLobbiesMask == 0x7FEu);
  CHECK(ec::kMinLobbyId == 1u);
  CHECK(ec::kMaxLobbyId == 10u);
  CHECK(ec::kMaxZackCash == 999999999ull);
  CHECK(ec::kDefaultNewCash == 10000ull);
}

static void DefaultBlobsMatch824BB948() {
  std::vector<uint8_t> owned = ec::BuildDefaultOwned();
  CHECK(owned.size() == ec::kOwnedSize);
  CHECK(ReadBe32(owned, 0x0000u) == 0x04000001u);
  CHECK(ReadBe32(owned, 0x0040u) == 0x00000080u);
  CHECK(owned[0x2040u] == 1u);
  CHECK(ec::OwnedLobbiesMask(owned) == 0u);

  for (size_t i = 0; i < owned.size(); ++i) {
    const bool known = (i < 4u) || (i >= 0x0040u && i < 0x0044u) || (i == 0x2040u);
    if (!known) {
      CHECK(owned[i] == 0u);
    }
  }

  owned[0x2000u] = 0xAAu;
  CHECK(ec::BuildDefaultOwned()[0x2000u] == 0u);

  std::vector<uint8_t> equip = ec::BuildDefaultEquip();
  CHECK(equip.size() == ec::kEquipSize);
  CHECK(ReadBe16(equip, 0x0000u) == 0x001Au);
  CHECK(equip[0x0002u] == 0u && equip[0x0003u] == 0u);

  for (size_t i = 0; i < 255u; ++i) {
    const size_t off = 0x0004u + i * 12u;
    CHECK(equip[off] == static_cast<uint8_t>(i));
    for (size_t j = 1u; j < 12u; ++j) {
      CHECK(equip[off + j] == 0u);
    }
  }
  for (size_t off = 0x0BF8u; off < 0x0C04u; ++off) {
    CHECK(equip[off] == 0u);
  }
  CHECK(equip[0x0C04u] == 9u);
  for (size_t off = 0x0C05u; off < 0x0C08u; ++off) {
    CHECK(equip[off] == 0u);
  }
  for (size_t k = 0; k < 30u; ++k) {
    const size_t off = 0x0C08u + k * 4u;
    CHECK(ReadBe16(equip, off) == 0xFFFFu);
    CHECK(equip[off + 2u] == 0u && equip[off + 3u] == 0u);
  }

  equip[0] = 0u;
  CHECK(ReadBe16(ec::BuildDefaultEquip(), 0x0000u) == 0x001Au);
}

static void ZlibCodecAndBoundedInflate() {
  // Round-trip defaults.
  {
    const auto owned = ec::BuildDefaultOwned();
    const auto oz = ec::CompressBlob(owned);
    CHECK(!oz.empty());
    CHECK(oz.size() <= wire::kMaxEconomyBlob);
    const auto decoded = ec::DecompressBlobExact(oz, ec::kOwnedSize);
    CHECK(decoded.has_value() && *decoded == owned);
  }
  {
    const auto equip = ec::BuildDefaultEquip();
    const auto ez = ec::CompressBlob(equip);
    CHECK(!ez.empty());
    CHECK(ez.size() <= wire::kMaxEconomyBlob);
    const auto decoded = ec::DecompressBlobExact(ez, ec::kEquipSize);
    CHECK(decoded.has_value() && *decoded == equip);
  }
  // Round-trip empty input -> 0 bytes.
  {
    const auto z = ec::CompressBlob({});
    CHECK(!z.empty());
    const auto decoded = ec::DecompressBlobExact(z, 0u);
    CHECK(decoded.has_value() && decoded->empty());
  }
  // Worst-case incompressible owned/equip payloads stay under kMaxEconomyBlob.
  {
    const auto rand_owned = PseudoRandomBytes(ec::kOwnedSize);
    const auto rz = ec::CompressBlob(rand_owned);
    CHECK(!rz.empty() && rz.size() <= wire::kMaxEconomyBlob);
    const auto decoded = ec::DecompressBlobExact(rz, ec::kOwnedSize);
    CHECK(decoded.has_value() && *decoded == rand_owned);
  }
  // Incompressible payload exceeding kMaxEconomyBlob returns empty vector.
  {
    const auto huge_rand = PseudoRandomBytes(32768u);
    CHECK(ec::CompressBlob(huge_rand).empty());
  }

  // Pre-compressed DefaultOwned / DefaultEquip from an external RFC 1950 zlib encoder (Go/Python interop).
  {
    const std::vector<uint8_t> ext_oz = {
        0x78, 0x9C, 0xED, 0xDA, 0xB1, 0x0D, 0x00, 0x30, 0x0C, 0xC3, 0x30, 0x17, 0xE8, 0xE1, 0x39, 0x3D,
        0xE8, 0x0D, 0x1E, 0xBA, 0x90, 0xBB, 0x3E, 0xD0, 0x4D, 0x4E, 0x3A, 0x53, 0xF6, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x40, 0xFE, 0x7A, 0xF3, 0xC0, 0x02, 0xC3, 0x09, 0x00, 0x87,
    };
    const auto decoded = ec::DecompressBlobExact(ext_oz, ec::kOwnedSize);
    CHECK(decoded.has_value() && *decoded == ec::BuildDefaultOwned());
  }

  // Review Focus #1: pre-compressed 1 MiB zero bomb rejected cleanly.
  {
    const auto pre_bomb = Precompressed1MiBZeroBomb();
    CHECK(pre_bomb.size() == 1039u);
    CHECK(!ec::DecompressBlobExact(pre_bomb, ec::kOwnedSize).has_value());
    CHECK(!ec::DecompressBlobExact(pre_bomb, ec::kEquipSize).has_value());
    CHECK(!ec::DecompressBlobExact(pre_bomb, 0u).has_value());

    const std::vector<uint8_t> one_mib_zeros(1u << 20, 0u);
    const auto miniz_bomb = ec::CompressBlob(one_mib_zeros);
    CHECK(!miniz_bomb.empty());
    CHECK(!ec::DecompressBlobExact(miniz_bomb, ec::kOwnedSize).has_value());
  }

  // Wrong decompressed sizes (off by +/- 1).
  {
    const std::vector<uint8_t> short_raw(ec::kOwnedSize - 1u, 0x3Cu);
    const std::vector<uint8_t> long_raw(ec::kOwnedSize + 1u, 0x3Cu);
    const auto short_z = ec::CompressBlob(short_raw);
    const auto long_z = ec::CompressBlob(long_raw);
    CHECK(!short_z.empty() && !long_z.empty());
    CHECK(!ec::DecompressBlobExact(short_z, ec::kOwnedSize).has_value());
    CHECK(!ec::DecompressBlobExact(long_z, ec::kOwnedSize).has_value());
  }

  // Corrupted Adler-32, bad header, truncated stream, trailing bytes, empty input, raw deflate.
  {
    const auto valid_z = ec::CompressBlob(ec::BuildDefaultOwned());
    CHECK(valid_z.size() > 6u);

    auto bad_adler = valid_z;
    bad_adler.back() ^= 0xFFu;
    CHECK(!ec::DecompressBlobExact(bad_adler, ec::kOwnedSize).has_value());

    auto bad_hdr = valid_z;
    bad_hdr[0] ^= 0x0Fu;
    CHECK(!ec::DecompressBlobExact(bad_hdr, ec::kOwnedSize).has_value());

    const std::vector<uint8_t> truncated(valid_z.begin(), valid_z.end() - 2);
    CHECK(!ec::DecompressBlobExact(truncated, ec::kOwnedSize).has_value());

    auto trailing = valid_z;
    trailing.push_back(0x00u);
    CHECK(!ec::DecompressBlobExact(trailing, ec::kOwnedSize).has_value());

    CHECK(!ec::DecompressBlobExact({}, ec::kOwnedSize).has_value());
    CHECK(!ec::DecompressBlobExact({}, 0u).has_value());

    // Raw deflate (strip 2-byte zlib header and 4-byte Adler-32 trailer).
    const std::vector<uint8_t> raw_deflate(valid_z.begin() + 2, valid_z.end() - 4);
    CHECK(!ec::DecompressBlobExact(raw_deflate, ec::kOwnedSize).has_value());
  }
}

static void FromWireValidation() {
  const auto def_owned = ec::BuildDefaultOwned();
  const auto def_equip = ec::BuildDefaultEquip();
  const auto def_owned_z = ec::CompressBlob(def_owned);
  const auto def_equip_z = ec::CompressBlob(def_equip);

  // Normal migrated + force_clear_new_badges.
  {
    wire::EconomyState msg;
    msg.req = 9u;
    msg.flags = wire::kEconomyFlagMigrated | wire::kEconomyFlagForceClearNewBadges;
    msg.reset_epoch = 4u;
    msg.gp_0e = 9800;
    msg.gp_0f = 15250;
    msg.zack_cash = 42000ull;
    msg.playtime_sec = 7200ull;
    msg.milestone_sec = 3600ull;
    msg.owned_z = def_owned_z;
    msg.equip_z = def_equip_z;

    const auto st = ec::FromWire(msg);
    CHECK(st.has_value());
    if (st) {
      CHECK(st->loaded);
      CHECK(!st->hydrated_once);
      CHECK(st->migrated);
      CHECK(!st->migration_eligible);
      CHECK(st->force_clear_new_badges);
      CHECK(st->reset_epoch == 4u);
      CHECK(st->gp_0e == 9800);
      CHECK(st->gp_0f == 15250);
      CHECK(st->zack_cash == 42000ull);
      CHECK(st->playtime_sec == 7200ull);
      CHECK(st->milestone_sec == 3600ull);
      CHECK(st->owned == def_owned);
      CHECK(st->equip == def_equip);
    }
  }

  // MaxZackCash boundary accepted; +1 rejected.
  {
    wire::EconomyState msg;
    msg.flags = wire::kEconomyFlagMigrated;
    msg.zack_cash = ec::kMaxZackCash;
    msg.owned_z = def_owned_z;
    msg.equip_z = def_equip_z;
    CHECK(ec::FromWire(msg).has_value());

    msg.zack_cash = ec::kMaxZackCash + 1ull;
    CHECK(!ec::FromWire(msg).has_value());
  }

  // Unknown flag bits rejected.
  {
    wire::EconomyState msg;
    msg.flags = 0x08u;
    msg.owned_z = def_owned_z;
    msg.equip_z = def_equip_z;
    CHECK(!ec::FromWire(msg).has_value());
  }

  // Pre-rollout migration_eligible with empty blobs (matches store.GetEconomy when r.Economy == nil).
  {
    wire::EconomyState msg;
    msg.flags = wire::kEconomyFlagMigrationEligible;
    msg.gp_0e = 10000;
    msg.gp_0f = 14000;
    const auto st = ec::FromWire(msg);
    CHECK(st.has_value());
    if (st) {
      CHECK(st->loaded);
      CHECK(!st->hydrated_once);
      CHECK(!st->migrated);
      CHECK(st->migration_eligible);
      CHECK(!st->force_clear_new_badges);
      CHECK(st->gp_0e == 10000);
      CHECK(st->gp_0f == 14000);
      CHECK(st->owned.empty());
      CHECK(st->equip.empty());
    }
  }

  // migration_eligible with non-empty blobs still validates them strictly.
  {
    wire::EconomyState msg;
    msg.flags = wire::kEconomyFlagMigrationEligible;
    msg.owned_z = def_owned_z;
    msg.equip_z = def_equip_z;
    const auto st = ec::FromWire(msg);
    CHECK(st.has_value());
    if (st) {
      CHECK(st->owned == def_owned);
      CHECK(st->equip == def_equip);
    }

    msg.owned_z = Precompressed1MiBZeroBomb();
    CHECK(!ec::FromWire(msg).has_value());
  }

  // Non-migration_eligible with missing/swapped/bomb/oversized blobs rejected.
  {
    wire::EconomyState missing_owned;
    missing_owned.flags = wire::kEconomyFlagMigrated;
    missing_owned.equip_z = def_equip_z;
    CHECK(!ec::FromWire(missing_owned).has_value());

    wire::EconomyState missing_equip;
    missing_equip.flags = wire::kEconomyFlagMigrated;
    missing_equip.owned_z = def_owned_z;
    CHECK(!ec::FromWire(missing_equip).has_value());

    wire::EconomyState swapped;
    swapped.flags = wire::kEconomyFlagMigrated;
    swapped.owned_z = def_equip_z;
    swapped.equip_z = def_owned_z;
    CHECK(!ec::FromWire(swapped).has_value());

    wire::EconomyState bomb;
    bomb.flags = wire::kEconomyFlagMigrated;
    bomb.owned_z = Precompressed1MiBZeroBomb();
    bomb.equip_z = def_equip_z;
    CHECK(!ec::FromWire(bomb).has_value());

    wire::EconomyState over_bound;
    over_bound.flags = wire::kEconomyFlagMigrated;
    over_bound.owned_z.assign(wire::kMaxEconomyBlob + 1u, 0u);
    over_bound.equip_z = def_equip_z;
    CHECK(!ec::FromWire(over_bound).has_value());
  }
}

static void HydrateProfileBlockRows() {
  ec::State st;
  st.loaded = true;
  st.migrated = true;
  st.force_clear_new_badges = false;
  st.zack_cash = 543210ull;
  st.playtime_sec = 7205ull;
  st.milestone_sec = 3600ull;
  st.owned = ec::BuildDefaultOwned();
  st.owned[0x0100u] = 0x5Au;
  WriteBe32(st.owned, ec::kLobbyMaskOffInOwned, 1u << 8);
  st.equip = ec::BuildDefaultEquip();
  st.equip[0x0010u] = 0x33u;

  std::array<uint8_t, ec::kProfileBlockSize> block{};
  block.fill(0x77u);
  // Pre-existing NEW badges (+0x2CC4..+0x4D07) and daily shop stock (+0x4D08..+0x4EC7).
  std::fill(block.begin() + ec::kNewBadgesOff, block.begin() + ec::kNewBadgesOff + ec::kOwnedSize, 0xAAu);
  std::fill(block.begin() + ec::kNewBadgesOff + ec::kOwnedSize, block.begin() + ec::kCashOff, 0x55u);

  // Case 1: force_clear_new_badges == false preserves NEW badges and daily shop stock.
  CHECK(ec::HydrateProfileBlock(block, st));
  CHECK(std::equal(st.equip.begin(), st.equip.end(), block.begin() + ec::kEquipOff));
  CHECK(std::equal(st.owned.begin(), st.owned.end(), block.begin() + ec::kOwnedOff));
  CHECK(ReadBe64(block, ec::kCashOff) == 543210ull);
  CHECK(ReadBe64(block, ec::kPlaytimeOff) == 7205ull);
  CHECK(ReadBe64(block, ec::kMilestoneOff) == 3600ull);
  for (size_t i = ec::kNewBadgesOff; i < ec::kNewBadgesOff + ec::kOwnedSize; ++i) {
    CHECK(block[i] == 0xAAu);
  }
  for (size_t i = ec::kNewBadgesOff + ec::kOwnedSize; i < ec::kCashOff; ++i) {
    CHECK(block[i] == 0x55u);
  }

  // Case 2 (Review Focus #4): deferred hydration with force_clear_new_badges == true zeros +0x2CC4..+0x4D07.
  st.force_clear_new_badges = true;
  st.zack_cash = 0ull;
  st.playtime_sec = 0ull;
  st.milestone_sec = 0ull;
  st.owned = ec::BuildDefaultOwned();
  st.equip = ec::BuildDefaultEquip();
  CHECK(ec::HydrateProfileBlock(block, st));
  CHECK(std::equal(st.equip.begin(), st.equip.end(), block.begin() + ec::kEquipOff));
  CHECK(std::equal(st.owned.begin(), st.owned.end(), block.begin() + ec::kOwnedOff));
  CHECK(ReadBe64(block, ec::kCashOff) == 0ull);
  CHECK(ReadBe64(block, ec::kPlaytimeOff) == 0ull);
  CHECK(ReadBe64(block, ec::kMilestoneOff) == 0ull);
  for (size_t i = ec::kNewBadgesOff; i < ec::kNewBadgesOff + ec::kOwnedSize; ++i) {
    CHECK(block[i] == 0x00u);
  }
  for (size_t i = ec::kNewBadgesOff + ec::kOwnedSize; i < ec::kCashOff; ++i) {
    CHECK(block[i] == 0x55u);
  }

  // Case 3: invalid states rejected without modifying block.
  const auto snapshot = block;
  {
    ec::State unloaded = st;
    unloaded.loaded = false;
    CHECK(!ec::HydrateProfileBlock(block, unloaded));
    CHECK(block == snapshot);
  }
  {
    ec::State empty_owned = st;
    empty_owned.owned.clear();
    CHECK(!ec::HydrateProfileBlock(block, empty_owned));
    CHECK(block == snapshot);
  }
  {
    ec::State bad_cash = st;
    bad_cash.zack_cash = ec::kMaxZackCash + 1ull;
    CHECK(!ec::HydrateProfileBlock(block, bad_cash));
    CHECK(block == snapshot);
  }
}

static void SnapshotForMigrationRows() {
  std::array<uint8_t, ec::kProfileBlockSize> block{};
  const auto owned = ec::BuildDefaultOwned();
  auto equip = ec::BuildDefaultEquip();
  equip[0x0100u] = 0x7Eu;
  std::copy(equip.begin(), equip.end(), block.begin() + ec::kEquipOff);
  std::copy(owned.begin(), owned.end(), block.begin() + ec::kOwnedOff);
  WriteBe64(block, ec::kCashOff, 123456789ull);
  WriteBe64(block, ec::kPlaytimeOff, 190000ull);
  WriteBe64(block, ec::kMilestoneOff, 7200ull);

  const wire::EconomyMigrate mig = ec::SnapshotForMigration(block);
  CHECK(mig.zack_cash == 123456789ull);
  CHECK(mig.playtime_sec == 190000ull);
  CHECK(mig.milestone_sec == 7200ull);
  const auto got_owned = ec::DecompressBlobExact(mig.owned_z, ec::kOwnedSize);
  const auto got_equip = ec::DecompressBlobExact(mig.equip_z, ec::kEquipSize);
  CHECK(got_owned.has_value() && *got_owned == owned);
  CHECK(got_equip.has_value() && *got_equip == equip);
}

static void PurchaseSnapshotAndRestoreRows() {
  std::array<uint8_t, ec::kProfileBlockSize> block{};
  for (size_t i = 0; i < block.size(); ++i) {
    block[i] = static_cast<uint8_t>((i * 37u + 11u) & 0xFFu);
  }
  WriteBe64(block, ec::kCashOff, 98765ull);
  const auto original = block;

  const ec::PurchaseSnapshot snap = ec::SnapshotPurchase(block);
  CHECK(snap.valid);
  CHECK(snap.zack_cash == 98765ull);

  // Simulate local purchase mutation of owned, NEW badges, and Zack Cash.
  block[ec::kOwnedOff + 0x0100u] ^= 0xFFu;
  block[ec::kOwnedOff + ec::kOwnedSize - 1u] ^= 0x01u;
  block[ec::kNewBadgesOff + 0x0100u] ^= 0xFFu;
  block[ec::kNewBadgesOff + ec::kOwnedSize - 1u] ^= 0x01u;
  WriteBe64(block, ec::kCashOff, 0ull);
  CHECK(block != original);

  ec::RestorePurchase(block, snap);
  CHECK(block == original);

  // Invalid default snapshot must be a no-op.
  block[ec::kOwnedOff] = 0x11u;
  const auto mutated = block;
  ec::RestorePurchase(block, ec::PurchaseSnapshot{});
  CHECK(block == mutated);
}

static void LobbyHelpers() {
  auto base = ec::BuildDefaultOwned();
  CHECK(ec::OwnedLobbiesMask(base) == 0u);
  CHECK(ec::OwnedLobbiesMask(std::vector<uint8_t>(ec::kOwnedSize - 1u, 0u)) == 0u);

  // Non-lobby bits (bit 0 and bit 11) are masked out.
  auto with_non_lobby = base;
  WriteBe32(with_non_lobby, ec::kLobbyMaskOffInOwned, (1u << 0) | (1u << 11));
  CHECK(ec::OwnedLobbiesMask(with_non_lobby) == 0u);

  auto lobby8 = base;
  WriteBe32(lobby8, ec::kLobbyMaskOffInOwned, 1u << 8);
  CHECK(ec::OwnedLobbiesMask(lobby8) == (1u << 8));
  CHECK(ec::ExtractPickedLobbyId(base, lobby8) == 8u);

  auto lobby1 = base;
  WriteBe32(lobby1, ec::kLobbyMaskOffInOwned, 1u << 1);
  CHECK(ec::ExtractPickedLobbyId(base, lobby1) == 1u);

  auto lobby10 = base;
  WriteBe32(lobby10, ec::kLobbyMaskOffInOwned, 1u << 10);
  CHECK(ec::ExtractPickedLobbyId(base, lobby10) == 10u);

  auto lobby1_and_8 = base;
  WriteBe32(lobby1_and_8, ec::kLobbyMaskOffInOwned, (1u << 1) | (1u << 8));
  CHECK(ec::ExtractPickedLobbyId(lobby1, lobby1_and_8) == 8u);
  CHECK(ec::ExtractPickedLobbyId(base, lobby1_and_8) == 0u);          // 2 bits added
  CHECK(ec::ExtractPickedLobbyId(lobby1_and_8, lobby1) == 0u);        // 1 bit cleared
  CHECK(ec::ExtractPickedLobbyId(lobby1, lobby1) == 0u);              // 0 bits changed
  CHECK(ec::ExtractPickedLobbyId(base, with_non_lobby) == 0u);      // non-lobby bits only
  CHECK(ec::ExtractPickedLobbyId(lobby1, std::vector<uint8_t>{}) == 0u);
}

static void BuildMatchOutcomeRows() {
  CHECK(ec::BuildMatchOutcome(0u, true, false, false, false) == wire::kMatchOutcomeTeamAWin);
  CHECK(ec::BuildMatchOutcome(0u, false, false, false, false) == wire::kMatchOutcomeTeamBWin);
  CHECK(ec::BuildMatchOutcome(1u, true, false, false, false) == wire::kMatchOutcomeTeamBWin);
  CHECK(ec::BuildMatchOutcome(1u, false, false, false, false) == wire::kMatchOutcomeTeamAWin);
  CHECK(ec::BuildMatchOutcome(0u, false, true, false, false) == wire::kMatchOutcomeDraw);
  CHECK(ec::BuildMatchOutcome(1u, true, true, false, false) == wire::kMatchOutcomeDraw);
  CHECK(ec::BuildMatchOutcome(0u, false, false, true, false) == wire::kMatchOutcomeForfeitByOther);
  CHECK(ec::BuildMatchOutcome(1u, true, false, true, false) == wire::kMatchOutcomeForfeitByOther);
  CHECK(ec::BuildMatchOutcome(0u, false, false, false, true) == wire::kMatchOutcomeForfeitBySelf);
  CHECK(ec::BuildMatchOutcome(1u, true, true, true, true) == wire::kMatchOutcomeForfeitBySelf);
  CHECK(ec::BuildMatchOutcome(2u, true, false, false, false) == 0u);
  CHECK(ec::BuildMatchOutcome(255u, false, true, false, false) == 0u);
}

static void IsAlpha152InBoutRows() {
  auto make_reader = [](std::vector<std::pair<uint32_t, uint8_t>> entries) {
    return [entries = std::move(entries)](uint32_t addr) -> uint8_t {
      for (const auto& [k, v] : entries) {
        if (k == addr) return v;
      }
      return 0u;
    };
  };

  // Single bout: checks 0x83033B40 + (0,1)*0x9C + 1 == 16.
  CHECK(!ec::IsAlpha152InBout(make_reader({{0x83033B41u, 5u}, {0x83033B41u + 0x9Cu, 13u}}), false));
  CHECK(ec::IsAlpha152InBout(make_reader({{0x83033B41u, 16u}, {0x83033B41u + 0x9Cu, 13u}}), false));
  CHECK(ec::IsAlpha152InBout(make_reader({{0x83033B41u, 5u}, {0x83033B41u + 0x9Cu, 16u}}), false));
  // Tag table entries ignored when is_tag == false.
  CHECK(!ec::IsAlpha152InBout(make_reader({{0x830AD108u, 16u}}), false));

  // Tag bout: checks 0x830AD108 + (slot & 1)*0x4D + (slot >> 1)*5 == 16 for slot in 0..3.
  CHECK(!ec::IsAlpha152InBout(make_reader({{0x830AD108u, 5u},
                                           {0x830AD108u + 0x4Du, 7u},
                                           {0x830AD108u + 5u, 10u},
                                           {0x830AD108u + 0x4Du + 5u, 13u}}),
                              true));
  CHECK(ec::IsAlpha152InBout(make_reader({{0x830AD108u, 16u}}), true));
  CHECK(ec::IsAlpha152InBout(make_reader({{0x830AD108u + 0x4Du, 16u}}), true));
  CHECK(ec::IsAlpha152InBout(make_reader({{0x830AD108u + 5u, 16u}}), true));
  CHECK(ec::IsAlpha152InBout(make_reader({{0x830AD108u + 0x4Du + 5u, 16u}}), true));
  // Safety fallback to Single table during Tag.
  CHECK(ec::IsAlpha152InBout(make_reader({{0x83033B41u + 0x9Cu, 16u}}), true));
  // Null base pointer returns false safely.
  CHECK(!ec::IsAlpha152InBout(static_cast<const uint8_t*>(nullptr), false));
  CHECK(!ec::IsAlpha152InBout(static_cast<const uint8_t*>(nullptr), true));
}

int main() {
  Constants();
  DefaultBlobsMatch824BB948();
  ZlibCodecAndBoundedInflate();
  FromWireValidation();
  HydrateProfileBlockRows();
  SnapshotForMigrationRows();
  PurchaseSnapshotAndRestoreRows();
  LobbyHelpers();
  BuildMatchOutcomeRows();
  IsAlpha152InBoutRows();
  std::printf("%s: %d checks, %d failures\n", g_failures ? "FAILED" : "PASSED", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
