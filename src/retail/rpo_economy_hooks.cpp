// Guest hooks for DOA ONLINE server-authoritative GP grades, Zack Cash, Zack Shop purchases,
// playtime milestone gifts, authoritative profile hydration/migration, and equip sync.
//
// Single-hook-owner rule:
// - rpo_promo_hooks.cpp keeps ownership of sub_823EA018, sub_824A6BC8, sub_824C0548, sub_824EC208
//   (calling shared helpers in doa4::rpo::economy_hooks).
// - This file owns:
//     sub_823E95E0 (match start attestation),
//     sub_823E98D8 (match result attestation),
//     sub_824B0298 (room bonus claim: Tournament / Team Battle / Survival 100),
//     sub_824ECDF0 (Zack Shop playtime milestone gift validation/rollback),
//     sub_824A7E50 (ui_OnlineMenuCommonUpdate: online menu / lobby / shop lifecycle & settlement drain),
//     sub_824BFB60 (Zack Shop main loop/exit: modal blocking & equip sync on clean exit),
//     sub_82481630 (customization screen loop/exit: equip sync on clean exit),
//     sub_824ABF68 (profile/title avatar commit: equip sync),
//     sub_824AD8C0 (lobby customization commit: equip sync),
//     sub_824D3290 (audio/voice/subtitle config commit: equip sync).
//
// All hooks guard on doa4::rpo::live::Online() so offline play is 100% untouched.
//
// Verified game-memory & decomp recon (re/decomp + generated/default):
//
// 1. Profile save block & costume unlock tables:
//    - DAT_830f5228 (0x830F5228): u32 BE ptr = DAT_83035cc8 + 0x40B0, size 0x4EE0 (economy::kProfileBlockSize):
//        +0x0000..+0x0C7F (0x0C80 B): equip (+0x0000 u16 active avatar, +0x0002..+0x0003 lobby audio/voice opts,
//                                    +0x0004.. avatar slots, +0x0BF8/+0x0C04/+0x0C05 lobby theme/BGM/flags, +0x0C08.. slots)
//        +0x0C80..+0x2CC3 (0x2044 B): owned bitsets (+0x2CA0 BE u32 owned lobby mask bits 1..10)
//        +0x2CC4..+0x4D07 (0x2044 B): "NEW!" badge bitsets (preserved on hydrate unless force_clear_new_badges)
//        +0x4D08..+0x4EC7 (0x01C0 B): daily Zack Shop rotation (always preserved)
//        +0x4E4A..+0x4E60 (0x0017 B): shop/milestone costume unlock flags (Function_824C3238)
//        +0x4EC8          (u64 BE)  : Zack Cash (0..999,999,999)
//        +0x4ED0          (u64 BE)  : cumulative online playtime (seconds)
//        +0x4ED8          (u64 BE)  : last claimed playtime milestone (seconds)
//    - DAT_83035cc8 (0x83035CC8): u32 BE active save slot ptr; +0x3FC2 (snapshot 0x20 B) holds per-character
//      costume unlock counts incremented by Function_824C3238 (called by item_ApplyRewardByKind case 5 and
//      item_GrantPendingReward case 10 without setting bits in +0x0C80..+0x2CC3).
//    - DAT_831a4f30 (0x831A4F30): u32 BE active user slot passed to sub_8230E930 (save_AccumulatePlayTime).
//
// 2. Online GP tracks & post-match cash UI (re/decomp/fight2/823E95E0.c, 823E98D8.c, fight3/823EA018.c,
//    r8/8239FC38.c):
//    - DAT_833fdc08 (0x833FDC08 = DAT_833fdb40 + 0xC8): s64/u64 BE Single-track GP (gp_0e).
//    - DAT_833fdc28 (0x833FDC28 = DAT_833fdb40 + 0xE8): s64/u64 BE Tag-track GP (gp_0f).
//    - DAT_830ad1d0 (0x830AD1D0): s64/u64 BE pre-match snapshot of DAT_833fdc28 (sub_823E8418).
//    - DAT_8303db44 (0x8303DB44): s32 BE Zack Cash earned shown on result screen (Function_8239FC38).
//    - DAT_831a5fa0 (0x831A5FA0): u32 BE pending post-match cash calculation flag (cleared by sub_823EA018).
//
// 3. Match attestation globals (re/decomp/fight2/823E95E0.c, 823E98D8.c, fight3/823EA0F0.c, fight2/823EA090.c):
//    - PTR_DAT_82e6ec10 (0x82E6EC10): net manager ptr; +0x1DC u32 BE track (0=Single, !=0 => 1=Tag);
//      +0x111C u32 BE primary pad index.
//    - DAT_833fbf6c (0x833FBF6C): u8 mode (0=Single, 1=Tournament, 2=Team, 3=Survival, 4=Tag, 5=WinnerStays).
//    - DAT_833fbf6e (0x833FBF6E): u8 rounds byte; effective rounds = clamp((val & 0x7F) + 1, 1, 5).
//    - DAT_833fbf9d (0x833FBF9D): u8 side0 (0 or 1: team assigned to roster entry 0).
//    - 0x833FBFA2..0x833FBFA5: u32 BE roster_count (CONCAT22(DAT_833fbfa2, DAT_833fbfa4)).
//    - DAT_833fbfa6 (0x833FBFA6): entry array, stride 0x0C, +0x00 u64 BE XUID.
//      FUN_823ea0f0 maps slot (0..3, bit0=team, bit1=tag partner) -> roster idx using DAT_8303683a (tag != 0)
//      and DAT_830318f0[0..1] (2 human partners on side).
//    - DAT_830b8c80 (0x830B8C80): u8[4]; first slot != 0xFF gives local_team = slot & 1 (Function_823EA090).
//    - DAT_830ad344 (0x830AD344): s32 BE cached local leader state at match start (-1 if spectating).
//    - DAT_831a5fa4 (0x831A5FA4): u32 BE active-match guard set at end of sub_823E95E0, cleared in sub_823E98D8.
//    - DAT_830c1b70 (0x830C1B70): u32 BE flags; bit 0 (& 1) = peer/participant dropped during match.
//    - DAT_831a5f98 (0x831A5F98): u32 BE != 0 = remote abort / disconnect detected (823EC9F0/823EDEE8/823EF188).
//    - DAT_830366a5 (0x830366A5): u8 winner side (0 = Team 0, 1 = Team 1, 2 = draw).
//      (Note: DAT_830335e8 is the active online HUD/match guard set in FUN_823eae20 while a match runs and
//      cleared in FUN_823eb2c0 after Function_823E98D8 returns, so it must NOT be treated as self-quit.)
//
// 4. Room bonus (re/decomp/fight/824B0298.c, r8/82443CE8.c):
//    - sub_82443CE8(0x833FDB40) returns non-zero pending bonus points when eligible in Mode 1/2/3.
//
// 5. Zack Shop, Milestones & Customization Exit (re/decomp/r9/824EC208.c, r9/824ECDF0.c, r9/824C4248.c,
//    r5/824BFB60.c, r5/82481630.c, net/824ABF68.c, net/824AD8C0.c, focus/824D3290.c, net/824A7E50.c):
//    - DAT_830fe3d0 (0x830FE3D0): u32 BE shop mode (0=normal, 1=free starter/fallback lobby, 2=milestone gift).
//    - DAT_8341f75c (0x8341F75C) kind (0..5), DAT_8341f760 (0x8341F760) slot; sub_824C4248(kind, slot) -> u32 price.
//    - DAT_8341f748 (0x8341F748) & DAT_8341f74c (0x8341F74C): HUD Zack Cash counter & interpolation countdown.
//    - DAT_830fbf30 (0x830FBF30): u8 Zack Shop state (4=interactive, 6=saving, 7=exited; sub_824BFB60 returns r3==1 on 7).
//    - DAT_830c99d8 (0x830C99D8): u8 customization state (7=saving, 8=exited; sub_82481630 returns r3==1 on 8).

#include "rpo_economy_hooks.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>

#include "generated/default/dead_or_alive_4_funcs.h"
#include "rollback/rb_announce.h"
#include "rpo_economy.h"
#include "rpo_live.h"
#include "rpo_max_ping_hooks.h"
#include "rpo_promo_hooks.h"
#include "rpo_promos.h"

REX_EXTERN(__imp__sub_823E95E0);
REX_EXTERN(__imp__sub_823E98D8);
REX_EXTERN(__imp__sub_824B0298);
REX_EXTERN(__imp__sub_824ECDF0);
REX_EXTERN(__imp__sub_824A7E50);
REX_EXTERN(__imp__sub_824BFB60);
REX_EXTERN(__imp__sub_82481630);
REX_EXTERN(__imp__sub_824ABF68);
REX_EXTERN(__imp__sub_824AD8C0);
REX_EXTERN(__imp__sub_824D3290);

namespace doa4::rpo::economy_hooks {
namespace {

constexpr uint32_t kProfilePtrAddr = 0x830F5228u;
constexpr uint32_t kSaveSlotPtrAddr = 0x83035CC8u;
constexpr uint32_t kSaveCostumeUnlocksOff = 0x3FC2u;
constexpr uint32_t kProfileCostumeUnlocksOff = 0x4E4Au;
constexpr uint32_t kActiveUserSlotAddr = 0x831A4F30u;
constexpr uint32_t kSaveSlotLoadedBaseAddr = 0x831B99D4u;  // u8[slot * 0x10900] != 0 when profile loaded
constexpr uint32_t kSaveSlotStride = 0x10900u;
constexpr uint32_t kSaveStateAddr = 0x82FE0500u;           // u32 DAT_82fe0500 == 0 when save state machine idle
constexpr uint32_t kSaveLoadingAddr = 0x82FE0508u;         // u32 DAT_82fe0508 != 0 while 0x20 profile load in flight
constexpr uint32_t kOnlineMenuTransitionAddr = 0x830CA810u; // u32 DAT_830ca810 == 0 when online menu is settled

constexpr uint32_t kOnlinePhaseAddr = 0x833FDB40u;
constexpr uint32_t kLocalStatsBlockAddr = 0x833FDBA8u;
constexpr size_t kLocalStatsBlockSize = 0x158u;  // 0x833FDBA8..0x833FDCFF (counts, streaks, GP Single/Tag)
constexpr uint32_t kStatsRingIdxAddr = 0x833FE720u;
constexpr uint32_t kStatsRingBufAddr = 0x833FE728u;
constexpr size_t kStatsRingBufSize = 0x20u * 24u;  // 0x300 bytes
constexpr uint32_t kGpSingleAddr = 0x833FDC08u;
constexpr uint32_t kGpTagAddr = 0x833FDC28u;
constexpr uint32_t kCashEarnedDisplayAddr = 0x8303DB44u;

constexpr uint32_t kMgrPtrAddr = 0x82E6EC10u;
constexpr uint32_t kMgrTrackOff = 0x01DCu;
constexpr uint32_t kMgrPadOff = 0x111Cu;

constexpr uint32_t kMatchModeAddr = 0x833FBF6Cu;
constexpr uint32_t kMatchRoundsRawAddr = 0x833FBF6Eu;
constexpr uint32_t kRosterSide0Addr = 0x833FBF9Du;
constexpr uint32_t kRosterCountAddr = 0x833FBFA2u;
constexpr uint32_t kRosterBaseAddr = 0x833FBFA6u;
constexpr uint32_t kMatchTagFlagAddr = 0x8303683Au;
constexpr uint32_t kTeamHumanTagPartnerAddr = 0x830318F0u;
constexpr uint32_t kSlotToPadAddr = 0x830B8C80u;
constexpr uint32_t kLocalLeaderStateAddr = 0x830AD344u;
constexpr uint32_t kMatchActiveFlagAddr = 0x831A5FA4u;
constexpr uint32_t kMatchParticipantDropMaskAddr = 0x830C1B70u;
constexpr uint32_t kMatchRemoteAbortAddr = 0x831A5F98u;
constexpr uint32_t kMatchWinnerSideAddr = 0x830366A5u;

constexpr uint32_t kShopModeAddr = 0x830FE3D0u;
constexpr uint32_t kShopBuyKindAddr = 0x8341F75Cu;
constexpr uint32_t kShopBuySlotAddr = 0x8341F760u;
constexpr uint32_t kShopHudCashAddr = 0x8341F748u;
constexpr uint32_t kShopHudCashTimerAddr = 0x8341F74Cu;
constexpr uint32_t kShopMainStateAddr = 0x830FBF30u;

constexpr uint32_t kNikkiTextAddr = 0x8341F790u;
constexpr uint32_t kNikkiColorAddr = 0x8341F990u;
constexpr uint32_t kNikkiTimerAddr = 0x8341F994u;
constexpr size_t kMaxNikkiChars = 255u;

constexpr uint32_t kBtnDescA = 0x821B7458u;
constexpr uint32_t kGlyphButtonA = 0x41u;
constexpr uint32_t kLabelIdOk = 0x12Du;
constexpr size_t kMaxPopupChars = 255u;

struct ActiveMatchInfo {
  bool valid = false;
  std::array<uint8_t, 8> sid{};
  uint32_t match_seq = 0;
  uint8_t local_team = 0;
  bool unranked_alpha = false;
};

struct LocalOnlineStatsSnapshot {
  std::array<uint8_t, kLocalStatsBlockSize> stats_block{};
  uint32_t ring_idx = 0;
  std::array<uint8_t, kStatsRingBufSize> ring_buf{};
  uint64_t gp_single = 0;
  uint64_t gp_tag = 0;
};

std::mutex g_mu;
ActiveMatchInfo g_active_match;
bool g_last_match_unranked_alpha = false;
std::array<uint8_t, 8> g_last_match_unranked_sid{};
uint32_t g_next_match_seq = 0;
bool g_has_last_equip = false;
std::array<uint8_t, economy::kEquipSize> g_last_equip{};
std::atomic<bool> g_shop_modal_open{false};
std::atomic<bool> g_rehydrate_after_entry{false};
std::atomic<bool> g_pending_profile_save{false};

LocalOnlineStatsSnapshot SnapshotLocalOnlineStats(uint8_t* base) {
  LocalOnlineStatsSnapshot snap;
  std::memcpy(snap.stats_block.data(), base + kLocalStatsBlockAddr, kLocalStatsBlockSize);
  snap.ring_idx = LoadU32(base, kStatsRingIdxAddr);
  std::memcpy(snap.ring_buf.data(), base + kStatsRingBufAddr, kStatsRingBufSize);
  snap.gp_single = LoadU64(base, kGpSingleAddr);
  snap.gp_tag = LoadU64(base, kGpTagAddr);
  return snap;
}

void RestoreLocalOnlineStats(uint8_t* base, const LocalOnlineStatsSnapshot& snap) {
  DOA4_RB_ANNOUNCE(base + kLocalStatsBlockAddr, kLocalStatsBlockSize);
  std::memcpy(base + kLocalStatsBlockAddr, snap.stats_block.data(), kLocalStatsBlockSize);
  DOA4_RB_ANNOUNCE(base + kStatsRingIdxAddr, 4);
  StoreU32(base, kStatsRingIdxAddr, snap.ring_idx);
  DOA4_RB_ANNOUNCE(base + kStatsRingBufAddr, kStatsRingBufSize);
  std::memcpy(base + kStatsRingBufAddr, snap.ring_buf.data(), kStatsRingBufSize);
  DOA4_RB_ANNOUNCE(base + kGpSingleAddr, 8);
  StoreU64(base, kGpSingleAddr, snap.gp_single);
  DOA4_RB_ANNOUNCE(base + kGpTagAddr, 8);
  StoreU64(base, kGpTagAddr, snap.gp_tag);
}

bool IsProfileLoaded(uint8_t* base) {
  const uint32_t user_slot = LoadU32(base, kActiveUserSlotAddr);
  if (user_slot >= 4u) {
    return false;
  }
  return LoadU8(base, kSaveSlotLoadedBaseAddr + user_slot * kSaveSlotStride) != 0u;
}

bool IsProfileSaveIdle(uint8_t* base) {
  return IsProfileLoaded(base) && LoadU32(base, kSaveLoadingAddr) == 0u && LoadU32(base, kSaveStateAddr) == 0u;
}

std::span<uint8_t, economy::kProfileBlockSize> ProfileSpan(uint8_t* base, uint32_t profile) {
  return std::span<uint8_t, economy::kProfileBlockSize>(base + profile, economy::kProfileBlockSize);
}

void UpdateCachedEquip(uint8_t* base, uint32_t profile) {
  std::lock_guard<std::mutex> lock(g_mu);
  std::memcpy(g_last_equip.data(), base + profile + economy::kEquipOff, economy::kEquipSize);
  g_has_last_equip = true;
}

void SyncShopHudCashIfActive(uint8_t* base, uint64_t zack_cash) {
  if (LoadU8(base, kShopMainStateAddr) == 4u) {
    const uint32_t clamped = static_cast<uint32_t>(std::min<uint64_t>(zack_cash, economy::kMaxZackCash));
    StoreU32(base, kShopHudCashAddr, clamped);
    StoreU32(base, kShopHudCashTimerAddr, 0u);
  }
}

void ApplyAuthoritativeStateToGuest(uint8_t* base, uint32_t profile, const economy::State& st) {
  if (economy::HydrateProfileBlock(ProfileSpan(base, profile), st)) {
    StoreU64(base, kGpSingleAddr, static_cast<uint64_t>(st.gp_0e));
    StoreU64(base, kGpTagAddr, static_cast<uint64_t>(st.gp_0f));
    UpdateCachedEquip(base, profile);
    SyncShopHudCashIfActive(base, st.zack_cash);
  }
}

void OpenShopErrorModal(PPCContext& ctx, uint8_t* base, std::string_view modal_msg, std::string_view nikki_msg) {
  ShowNativeModal(ctx, base, modal_msg);
  g_shop_modal_open.store(true);
  if (!nikki_msg.empty()) {
    WriteNikkiText(base, nikki_msg);
  }
}

uint32_t CallGuestItemCost(PPCContext& ctx, uint8_t* base, uint32_t kind, uint32_t slot) {
  const uint32_t host_csr = ctx.fpscr.GetCSR();
  PPCContext saved = ctx;
  ctx.r3.u64 = kind;
  ctx.r4.u64 = slot;
  ctx.lr = 0;
  sub_824C4248(ctx, base);
  const uint32_t cost = ctx.r3.u32;
  ctx = saved;
  ctx.fpscr.SetCSR(host_csr);
  return cost;
}

int32_t CallPendingRoomPoints(PPCContext& ctx, uint8_t* base) {
  const uint32_t host_csr = ctx.fpscr.GetCSR();
  PPCContext saved = ctx;
  ctx.r3.u64 = kOnlinePhaseAddr;
  ctx.lr = 0;
  sub_82443CE8(ctx, base);
  const int32_t pending = static_cast<int32_t>(ctx.r3.u32);
  ctx = saved;
  ctx.fpscr.SetCSR(host_csr);
  return pending;
}

void CallPostMatchCashDisplay(PPCContext& ctx, uint8_t* base) {
  const uint32_t host_csr = ctx.fpscr.GetCSR();
  PPCContext saved = ctx;
  ctx.lr = 0;
  sub_823EA018(ctx, base);
  ctx = saved;
  ctx.fpscr.SetCSR(host_csr);
}

uint64_t RosterXuidForSlot(uint8_t* base, uint8_t slot, uint8_t side0, bool tag, uint8_t side0_human_tag,
                           uint32_t roster_count) {
  uint32_t idx = 0u;
  if ((slot & 1u) != side0) {
    idx = (tag && side0_human_tag != 0u) ? 2u : 1u;
  }
  if ((slot & 2u) != 0u) {
    ++idx;
  }
  if (idx >= roster_count) {
    return 0ull;
  }
  return LoadU64(base, kRosterBaseAddr + idx * 12u);
}

void AppendTeamSlotXuid(std::vector<uint64_t>& team, uint64_t xuid) {
  if (xuid == 0ull) {
    return;
  }
  if (std::find(team.begin(), team.end(), xuid) == team.end()) {
    team.push_back(xuid);
  }
}

bool TeamsAreDisjoint(const std::vector<uint64_t>& a, const std::vector<uint64_t>& b) {
  if (a.empty() || b.empty() || a.size() > wire::kMaxTeamPlayers || b.size() > wire::kMaxTeamPlayers) {
    return false;
  }
  for (uint64_t x : a) {
    if (std::find(b.begin(), b.end(), x) != b.end()) {
      return false;
    }
  }
  return true;
}

void SyncEquipIfChanged(uint8_t* base) {
  if (!live::Online() || live::IsEconomyMigrationPending()) {
    return;
  }
  const uint32_t profile = LoadU32(base, kProfilePtrAddr);
  if (profile == 0u) {
    return;
  }
  std::array<uint8_t, economy::kEquipSize> cur_equip{};
  std::memcpy(cur_equip.data(), base + profile + economy::kEquipOff, economy::kEquipSize);

  {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_has_last_equip) {
      return;
    }
    if (std::memcmp(cur_equip.data(), g_last_equip.data(), economy::kEquipSize) == 0) {
      return;
    }
  }

  std::vector<uint8_t> equip_z = economy::CompressBlob(cur_equip);
  if (equip_z.empty()) {
    return;
  }
  wire::EconomyEquip msg{};
  msg.equip_z = std::move(equip_z);
  if (live::SendEconomyEquip(msg)) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_last_equip = cur_equip;
  }
}

void HandleMilestoneAfterRun(PPCContext& ctx, uint8_t* base, const ShopPurchaseSnapshot& snap) {
  if (!snap.valid) {
    return;
  }
  const uint32_t profile = snap.profile;
  const bool owned_changed =
      std::memcmp(base + profile + economy::kOwnedOff, snap.purchase.owned.data(), economy::kOwnedSize) != 0;
  const bool costume_profile_changed =
      std::memcmp(base + profile + kProfileCostumeUnlocksOff, snap.costume_profile.data(),
                  kProfileCostumeUnlocksSize) != 0;
  const bool costume_save_changed =
      snap.has_costume_save &&
      std::memcmp(base + snap.save_slot + kSaveCostumeUnlocksOff, snap.costume_save.data(),
                  kSaveCostumeUnlocksSize) != 0;

  if (!owned_changed && !costume_profile_changed && !costume_save_changed) {
    StoreU64(base, profile + economy::kMilestoneOff, snap.milestone_sec);
    return;
  }

  wire::EconomyMilestone msg{};
  msg.owned_z = economy::CompressBlob(std::span<const uint8_t>(base + profile + economy::kOwnedOff, economy::kOwnedSize));
  if (msg.owned_z.empty()) {
    RestoreShopSnapshot(base, snap);
    OpenShopErrorModal(ctx, base, "Milestone gift could not be verified by the server.\nPlease try again later.",
                       "The server could not confirm that gift right now.");
    return;
  }

  const auto ack_state = live::SyncEconomyMilestone(msg);
  if (!ack_state) {
    RestoreShopSnapshot(base, snap);
    OpenShopErrorModal(ctx, base, "Milestone gift could not be verified by the server.\nPlease try again later.",
                       "The server could not confirm that gift right now.");
    return;
  }

  ApplyAuthoritativeStateToGuest(base, profile, *ack_state);
  TriggerProfileSave(ctx, base);
}

void HandlePromoPresentAfterRun(PPCContext& ctx, uint8_t* base, const ShopPurchaseSnapshot& snap,
                                std::string_view present_id) {
  struct ClearActivePresentGuard {
    ~ClearActivePresentGuard() { promos::ClearActivePresentPromo(); }
  } clear_present_guard;

  if (!snap.valid) {
    return;
  }
  const uint32_t profile = snap.profile;
  // Immediately restore rewardedPlayTime so promo presents never consume normal playtime milestones.
  StoreU64(base, profile + economy::kMilestoneOff, snap.milestone_sec);

  std::vector<uint8_t> owned_z =
      economy::CompressBlob(std::span<const uint8_t>(base + profile + economy::kOwnedOff, economy::kOwnedSize));
  if (owned_z.empty()) {
    RestoreShopSnapshot(base, snap);
    OpenShopErrorModal(ctx, base, "Present could not be verified by the server.\nPlease try again later.",
                       "The server could not confirm that gift right now.");
    return;
  }

  const auto ack_state = live::SyncCompletePromoPresent(present_id, std::move(owned_z));
  if (!ack_state) {
    RestoreShopSnapshot(base, snap);
    OpenShopErrorModal(ctx, base, "Present could not be verified by the server.\nPlease try again later.",
                       "The server could not confirm that gift right now.");
    return;
  }

  ApplyAuthoritativeStateToGuest(base, profile, *ack_state);
  TriggerProfileSave(ctx, base);
}

}  // namespace

uint8_t LoadU8(uint8_t* base, uint32_t addr) {
  return rex::memory::load<uint8_t>(base + addr);
}

uint16_t LoadU16(uint8_t* base, uint32_t addr) {
  return rex::memory::load_and_swap<uint16_t>(base + addr);
}

uint32_t LoadU32(uint8_t* base, uint32_t addr) {
  return rex::memory::load_and_swap<uint32_t>(base + addr);
}

uint64_t LoadU64(uint8_t* base, uint32_t addr) {
  return rex::memory::load_and_swap<uint64_t>(base + addr);
}

void StoreU32(uint8_t* base, uint32_t addr, uint32_t val) {
  rex::memory::store_and_swap<uint32_t>(base + addr, val);
}

void StoreU64(uint8_t* base, uint32_t addr, uint64_t val) {
  rex::memory::store_and_swap<uint64_t>(base + addr, val);
}

void TriggerProfileSave(PPCContext& ctx, uint8_t* base) {
  if (!IsProfileLoaded(base) || LoadU32(base, kSaveLoadingAddr) != 0u) {
    g_pending_profile_save.store(true);
    return;
  }
  g_pending_profile_save.store(false);
  const uint32_t user_slot = LoadU32(base, kActiveUserSlotAddr);
  const uint32_t host_csr = ctx.fpscr.GetCSR();
  PPCContext saved = ctx;
  ctx.r3.u64 = user_slot;
  ctx.lr = 0;
  sub_8230E930(ctx, base);
  ctx = saved;
  ctx.fpscr.SetCSR(host_csr);
}

void WriteNikkiText(uint8_t* base, std::string_view text) {
  const auto u16 = promos::Utf8ToUtf16Be(text, kMaxNikkiChars);
  std::memcpy(base + kNikkiTextAddr, u16.data(), u16.size() * sizeof(uint16_t));
  StoreU32(base, kNikkiTimerAddr, 0x16u);
  StoreU32(base, kNikkiColorAddr, 0xFF000000u);
}

void ShowNativeModal(PPCContext& ctx, uint8_t* base, std::string_view text) {
  const auto u16 = promos::Utf8ToUtf16Be(text, kMaxPopupChars);
  const uint32_t host_csr = ctx.fpscr.GetCSR();
  PPCContext saved = ctx;

  // Carve a 16-byte-aligned temporary frame off the guest stack. sub_823B2578 immediately
  // copies both strings via wcscpy_2 into static buffers 0x831A5998 and 0x831A5C98.
  const uint32_t frame = (ctx.r1.u32 - 1024u) & ~15u;
  StoreU32(base, frame, ctx.r1.u32);
  ctx.r1.u32 = frame;

  const uint32_t msg_addr = frame + 128u;
  const uint32_t btn_addr = frame + 640u;
  std::memcpy(base + msg_addr, u16.data(), u16.size() * sizeof(uint16_t));
  std::memset(base + btn_addr, 0, 256u);

  ctx.r3.u64 = btn_addr;
  ctx.r4.u64 = kGlyphButtonA;
  ctx.r5.u64 = kLabelIdOk;
  ctx.lr = 0;
  sub_823B2D58(ctx, base);

  ctx.r3.u64 = 1u;
  ctx.r4.u64 = 10u;
  ctx.r5.s64 = -1;
  ctx.r6.u64 = msg_addr;
  ctx.r7.u64 = btn_addr;
  ctx.r8.u64 = 0u;
  ctx.lr = 0;
  sub_823B2578(ctx, base);

  ctx = saved;
  ctx.fpscr.SetCSR(host_csr);
}

void CloseNativeModal(PPCContext& ctx, uint8_t* base) {
  const uint32_t host_csr = ctx.fpscr.GetCSR();
  PPCContext saved = ctx;
  ctx.r3.u64 = 0u;
  ctx.lr = 0;
  sub_823B29B8(ctx, base);
  ctx = saved;
  ctx.fpscr.SetCSR(host_csr);
}

bool PollButtonA(PPCContext& ctx, uint8_t* base) {
  const uint32_t mgr = LoadU32(base, kMgrPtrAddr);
  const uint32_t pad_idx = (mgr != 0u) ? LoadU32(base, mgr + kMgrPadOff) : 0u;
  const uint32_t host_csr = ctx.fpscr.GetCSR();
  PPCContext saved = ctx;
  ctx.r3.u64 = kBtnDescA;
  ctx.r4.u64 = pad_idx;
  ctx.lr = 0;
  sub_824A6388(ctx, base);
  const bool pressed = (ctx.r3.u32 & 0xFFu) != 0u;
  ctx = saved;
  ctx.fpscr.SetCSR(host_csr);
  return pressed;
}

void ResetHookState() {
  std::lock_guard<std::mutex> lock(g_mu);
  g_active_match = {};
  g_last_match_unranked_alpha = false;
  g_last_match_unranked_sid.fill(0);
  g_next_match_seq = 0;
  g_has_last_equip = false;
  g_last_equip.fill(0);
  g_shop_modal_open.store(false);
  g_rehydrate_after_entry.store(false);
  g_pending_profile_save.store(false);
}

void MaybeSubmitEconomyMigrationOnEntry(uint8_t* base) {
  if (!live::Online()) {
    return;
  }
  // Function_824A8250 runs immediately after sub_824A6BC8 and invokes Function_8230C910, which
  // reloads ups.dat and aborts any in-flight save. Ensure we re-hydrate once the menu settles.
  g_rehydrate_after_entry.store(true);

  const uint32_t profile = LoadU32(base, kProfilePtrAddr);
  if (profile == 0u || !IsProfileLoaded(base) || LoadU32(base, kSaveLoadingAddr) != 0u) {
    return;
  }
  if (live::NeedsEconomyMigration()) {
    const wire::EconomyMigrate migrate_msg = economy::SnapshotForMigration(ProfileSpan(base, profile));
    live::SubmitEconomyMigration(migrate_msg);
  }
}

void MaybeSyncEconomyLifecycle(PPCContext& ctx, uint8_t* base) {
  if (!live::Online()) {
    return;
  }
  const uint32_t profile = LoadU32(base, kProfilePtrAddr);
  if (profile == 0u || !IsProfileLoaded(base) || LoadU32(base, kSaveLoadingAddr) != 0u) {
    return;
  }

  // 1. Submit one-time local->server migration first so pre-migration profiles are never overwritten.
  if (live::NeedsEconomyMigration()) {
    const wire::EconomyMigrate migrate_msg = economy::SnapshotForMigration(ProfileSpan(base, profile));
    live::SubmitEconomyMigration(migrate_msg);
  }

  // 2. Hydrate authoritative economy state (owned, equip, Zack Cash, playtime, milestone, GP).
  bool profile_bytes_changed = false;
  const bool force_rehydrate = g_rehydrate_after_entry.load();
  for (int attempt = 0; attempt < 4 && (live::NeedsEconomyHydration() || force_rehydrate); ++attempt) {
    const auto snap = live::CurrentEconomySnapshot();
    if (!snap || !snap->state.loaded) {
      break;
    }
    if (snap->state.migration_eligible && !snap->state.migrated) {
      break;
    }
    std::array<uint8_t, economy::kProfileBlockSize> before{};
    std::memcpy(before.data(), base + profile, economy::kProfileBlockSize);
    if (!economy::HydrateProfileBlock(ProfileSpan(base, profile), snap->state)) {
      break;
    }
    const bool bytes_changed = std::memcmp(before.data(), base + profile, economy::kProfileBlockSize) != 0;
    StoreU64(base, kGpSingleAddr, static_cast<uint64_t>(snap->state.gp_0e));
    StoreU64(base, kGpTagAddr, static_cast<uint64_t>(snap->state.gp_0f));
    UpdateCachedEquip(base, profile);
    SyncShopHudCashIfActive(base, snap->state.zack_cash);
    if (live::MarkEconomyHydratedRevision(snap->state.reset_epoch, snap->revision)) {
      g_rehydrate_after_entry.store(false);
      if (bytes_changed) {
        profile_bytes_changed = true;
      }
      break;
    }
  }

  // 3. Drain authoritative match/room-bonus settlements and write confirmed GP & Zack Cash.
  while (const auto settled = live::TakePendingMatchSettled()) {
    const uint64_t clamped_cash = std::min<uint64_t>(settled->new_cash, economy::kMaxZackCash);
    if (settled->track == 0u) {
      StoreU64(base, kGpSingleAddr, static_cast<uint64_t>(settled->new_gp));
    } else if (settled->track == 1u) {
      StoreU64(base, kGpTagAddr, static_cast<uint64_t>(settled->new_gp));
    }
    if (LoadU64(base, profile + economy::kCashOff) != clamped_cash) {
      StoreU64(base, profile + economy::kCashOff, clamped_cash);
      profile_bytes_changed = true;
    }
    if (settled->match_seq != 0u || settled->cash_delta > 0u) {
      const uint32_t display_delta =
          static_cast<uint32_t>(std::min<uint64_t>(settled->cash_delta, static_cast<uint64_t>(std::numeric_limits<int32_t>::max())));
      StoreU32(base, kCashEarnedDisplayAddr, display_delta);
    }
    SyncShopHudCashIfActive(base, clamped_cash);
  }

  if (profile_bytes_changed) {
    g_pending_profile_save.store(true);
  }
  if (g_pending_profile_save.load() && IsProfileSaveIdle(base)) {
    TriggerProfileSave(ctx, base);
  }
}

ShopPurchaseSnapshot BeginShopSnapshot(PPCContext& ctx, uint8_t* base, bool query_item_cost) {
  ShopPurchaseSnapshot snap;
  const uint32_t profile = LoadU32(base, kProfilePtrAddr);
  if (profile == 0u) {
    return snap;
  }
  snap.valid = true;
  snap.profile = profile;
  snap.purchase = economy::SnapshotPurchase(ProfileSpan(base, profile));
  std::memcpy(snap.costume_profile.data(), base + profile + kProfileCostumeUnlocksOff, kProfileCostumeUnlocksSize);

  const uint32_t save_slot = LoadU32(base, kSaveSlotPtrAddr);
  if (save_slot != 0u) {
    snap.has_costume_save = true;
    snap.save_slot = save_slot;
    std::memcpy(snap.costume_save.data(), base + save_slot + kSaveCostumeUnlocksOff, kSaveCostumeUnlocksSize);
  }

  snap.milestone_sec = LoadU64(base, profile + economy::kMilestoneOff);
  snap.hud_cash = LoadU32(base, kShopHudCashAddr);
  snap.hud_timer = LoadU32(base, kShopHudCashTimerAddr);
  snap.is_free_starter = (LoadU32(base, kShopModeAddr) == 1u);

  if (query_item_cost && !snap.is_free_starter) {
    const uint32_t kind = LoadU32(base, kShopBuyKindAddr);
    const uint32_t slot = LoadU32(base, kShopBuySlotAddr);
    if (kind <= 5u) {
      snap.cost = CallGuestItemCost(ctx, base, kind, slot);
    }
  }
  return snap;
}

void RestoreShopSnapshot(uint8_t* base, const ShopPurchaseSnapshot& snap) {
  if (!snap.valid) {
    return;
  }
  economy::RestorePurchase(ProfileSpan(base, snap.profile), snap.purchase);
  std::memcpy(base + snap.profile + kProfileCostumeUnlocksOff, snap.costume_profile.data(), kProfileCostumeUnlocksSize);
  if (snap.has_costume_save) {
    std::memcpy(base + snap.save_slot + kSaveCostumeUnlocksOff, snap.costume_save.data(), kSaveCostumeUnlocksSize);
  }
  StoreU64(base, snap.profile + economy::kMilestoneOff, snap.milestone_sec);
  StoreU32(base, kShopHudCashAddr, static_cast<uint32_t>(std::min<uint64_t>(snap.purchase.zack_cash, economy::kMaxZackCash)));
  StoreU32(base, kShopHudCashTimerAddr, 0u);
}

bool FinishFallbackLobbyPick(PPCContext& ctx, uint8_t* base, const ShopPurchaseSnapshot& snap,
                             std::string_view promo_id) {
  if (!snap.valid) {
    return false;
  }
  const std::span<const uint8_t> new_owned(base + snap.profile + economy::kOwnedOff, economy::kOwnedSize);
  const uint8_t picked_lobby = economy::ExtractPickedLobbyId(snap.purchase.owned, new_owned);
  if (picked_lobby == 0u || !live::SyncCompletePromoLobby(promo_id, picked_lobby)) {
    RestoreShopSnapshot(base, snap);
    OpenShopErrorModal(ctx, base,
                       "The free lobby claim could not be confirmed by the server.\nNo items were unlocked.",
                       "The server could not confirm that claim right now.");
    return false;
  }
  MaybeSyncEconomyLifecycle(ctx, base);
  TriggerProfileSave(ctx, base);
  return true;
}

void FinishShopBuy(PPCContext& ctx, uint8_t* base, const ShopPurchaseSnapshot& snap) {
  if (!snap.valid) {
    return;
  }
  const uint32_t profile = snap.profile;
  const std::span<const uint8_t> new_owned(base + profile + economy::kOwnedOff, economy::kOwnedSize);
  const bool owned_changed = std::memcmp(new_owned.data(), snap.purchase.owned.data(), economy::kOwnedSize) != 0;
  const bool costume_profile_changed =
      std::memcmp(base + profile + kProfileCostumeUnlocksOff, snap.costume_profile.data(),
                  kProfileCostumeUnlocksSize) != 0;
  const bool costume_save_changed =
      snap.has_costume_save &&
      std::memcmp(base + snap.save_slot + kSaveCostumeUnlocksOff, snap.costume_save.data(),
                  kSaveCostumeUnlocksSize) != 0;
  const uint64_t new_cash = LoadU64(base, profile + economy::kCashOff);

  if (!owned_changed && !costume_profile_changed && !costume_save_changed && new_cash == snap.purchase.zack_cash) {
    return;
  }
  if (!snap.is_free_starter && (snap.cost == 0ull || (!owned_changed && !costume_profile_changed && !costume_save_changed))) {
    RestoreShopSnapshot(base, snap);
    return;
  }
  if (snap.is_free_starter && !owned_changed) {
    RestoreShopSnapshot(base, snap);
    return;
  }

  wire::EconomyBuy msg{};
  msg.cost = snap.cost;
  msg.is_free_starter = snap.is_free_starter ? 1u : 0u;
  msg.owned_z = economy::CompressBlob(new_owned);
  if (msg.owned_z.empty()) {
    RestoreShopSnapshot(base, snap);
    OpenShopErrorModal(ctx, base,
                       "Purchase could not be confirmed by the server.\nYour Zack Cash and unlocks were restored.",
                       "The server could not confirm that purchase.");
    return;
  }

  const auto ack_state = live::SyncEconomyBuy(msg);
  if (!ack_state) {
    RestoreShopSnapshot(base, snap);
    OpenShopErrorModal(ctx, base,
                       "Purchase could not be confirmed by the server.\nYour Zack Cash and unlocks were restored.",
                       "The server could not confirm that purchase.");
    return;
  }

  ApplyAuthoritativeStateToGuest(base, profile, *ack_state);
  TriggerProfileSave(ctx, base);
}

}  // namespace doa4::rpo::economy_hooks

// 1. Online match start attestation (sub_823E95E0).
REX_HOOK_RAW(sub_823E95E0) {
  if (!doa4::rpo::live::Online()) {
    __imp__sub_823E95E0(ctx, base);
    return;
  }

  using namespace doa4::rpo::economy_hooks;
  const bool tag_pre = (LoadU8(base, kMatchTagFlagAddr) != 0u);
  const bool unranked_alpha =
      doa4::rpo::live::CurrentRoomAlpha152() && doa4::rpo::economy::IsAlpha152InBout(base, tag_pre);
  LocalOnlineStatsSnapshot pre_stats{};
  if (unranked_alpha) {
    pre_stats = SnapshotLocalOnlineStats(base);
  }

  __imp__sub_823E95E0(ctx, base);

  if (unranked_alpha) {
    RestoreLocalOnlineStats(base, pre_stats);
  }

  const int32_t leader_state = static_cast<int32_t>(LoadU32(base, kLocalLeaderStateAddr));
  const auto sid = doa4::rpo::live::CurrentRoomSid();
  const uint32_t mgr = LoadU32(base, kMgrPtrAddr);
  if (leader_state == -1 || !sid || mgr == 0u) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_active_match = {};
    return;
  }

  uint8_t local_team = 0xffu;
  for (uint8_t s = 0; s < 4u; ++s) {
    if (LoadU8(base, kSlotToPadAddr + s) != 0xFFu) {
      local_team = s & 1u;
      break;
    }
  }
  if (local_team > 1u) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_active_match = {};
    return;
  }

  const uint8_t side0 = LoadU8(base, kRosterSide0Addr) & 1u;
  const uint32_t roster_count = LoadU32(base, kRosterCountAddr);
  const bool tag = (LoadU8(base, kMatchTagFlagAddr) != 0u);
  const uint8_t team0_tag = LoadU8(base, kTeamHumanTagPartnerAddr);
  const uint8_t team1_tag = LoadU8(base, kTeamHumanTagPartnerAddr + 1u);
  const uint8_t side0_human_tag = (side0 == 0u) ? team0_tag : team1_tag;

  std::vector<uint64_t> team_a;
  std::vector<uint64_t> team_b;
  AppendTeamSlotXuid(team_a, RosterXuidForSlot(base, 0u, side0, tag, side0_human_tag, roster_count));
  if (tag && team0_tag != 0u) {
    AppendTeamSlotXuid(team_a, RosterXuidForSlot(base, 2u, side0, tag, side0_human_tag, roster_count));
  }
  AppendTeamSlotXuid(team_b, RosterXuidForSlot(base, 1u, side0, tag, side0_human_tag, roster_count));
  if (tag && team1_tag != 0u) {
    AppendTeamSlotXuid(team_b, RosterXuidForSlot(base, 3u, side0, tag, side0_human_tag, roster_count));
  }

  if (!TeamsAreDisjoint(team_a, team_b)) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_active_match = {};
    return;
  }

  const uint8_t track = (LoadU32(base, mgr + kMgrTrackOff) != 0u) ? 1u : 0u;
  const uint8_t mode = LoadU8(base, kMatchModeAddr);
  const uint8_t rounds =
      std::clamp<uint8_t>(static_cast<uint8_t>((LoadU8(base, kMatchRoundsRawAddr) & 0x7Fu) + 1u), 1u, 5u);

  uint32_t seq = 0u;
  {
    std::lock_guard<std::mutex> lock(g_mu);
    ++g_next_match_seq;
    if (g_next_match_seq == 0u) {
      g_next_match_seq = 1u;
    }
    seq = g_next_match_seq;
    g_active_match = {true, *sid, seq, local_team, unranked_alpha};
    if (!unranked_alpha) {
      g_last_match_unranked_alpha = false;
      g_last_match_unranked_sid.fill(0);
    }
  }

  if (unranked_alpha) {
    doa4::rpo::wire::MatchStartEx msg{};
    msg.sid = *sid;
    msg.match_seq = seq;
    msg.track = track;
    msg.mode = mode;
    msg.rounds = rounds;
    msg.team_a = std::move(team_a);
    msg.team_b = std::move(team_b);
    msg.flags = doa4::rpo::wire::kMatchStartFlagUnrankedAlpha;
    doa4::rpo::live::SendMatchStartEx(msg);
  } else {
    doa4::rpo::wire::MatchStart msg{};
    msg.sid = *sid;
    msg.match_seq = seq;
    msg.track = track;
    msg.mode = mode;
    msg.rounds = rounds;
    msg.team_a = std::move(team_a);
    msg.team_b = std::move(team_b);
    doa4::rpo::live::SendMatchStart(msg);
  }
}

// 2. Online match result attestation (sub_823E98D8).
REX_HOOK_RAW(sub_823E98D8) {
  if (!doa4::rpo::live::Online()) {
    __imp__sub_823E98D8(ctx, base);
    return;
  }

  using namespace doa4::rpo::economy_hooks;
  // Snapshot match flags BEFORE __imp__sub_823E98D8 clears DAT_831a5fa4.
  const uint32_t active_flag = LoadU32(base, kMatchActiveFlagAddr);
  const int32_t leader_state = static_cast<int32_t>(LoadU32(base, kLocalLeaderStateAddr));
  const uint32_t drop_mask = LoadU32(base, kMatchParticipantDropMaskAddr);
  const uint32_t remote_abort = LoadU32(base, kMatchRemoteAbortAddr);
  const uint8_t winner_side = LoadU8(base, kMatchWinnerSideAddr);
  const bool tag = (LoadU8(base, kMatchTagFlagAddr) != 0u);

  ActiveMatchInfo match_info;
  if (active_flag != 0u) {
    std::lock_guard<std::mutex> lock(g_mu);
    match_info = g_active_match;
    g_active_match = {};
  }

  const bool unranked_alpha =
      (active_flag != 0u) &&
      (match_info.unranked_alpha ||
       (doa4::rpo::live::CurrentRoomAlpha152() && doa4::rpo::economy::IsAlpha152InBout(base, tag)));

  LocalOnlineStatsSnapshot pre_stats{};
  if (unranked_alpha) {
    pre_stats = SnapshotLocalOnlineStats(base);
    doa4::rpo::live::SetSuppressStatsWrite(true);
  }

  __imp__sub_823E98D8(ctx, base);

  if (unranked_alpha) {
    doa4::rpo::live::SetSuppressStatsWrite(false);
    // On normal match endings (*(u8*)0x830ACFBE == 0), DOA4 calls sub_823EA018 immediately after
    // sub_823E98D8 returns. Run it before restoring local GP so the winner's predicted Zack Cash
    // delta is computed from the pre-restore delta (with active cash multipliers) and
    // kCashPendingFlagAddr is cleared, making the game's subsequent call a clean no-op.
    CallPostMatchCashDisplay(ctx, base);
    RestoreLocalOnlineStats(base, pre_stats);
    const auto cur_sid = doa4::rpo::live::CurrentRoomSid();
    std::lock_guard<std::mutex> lock(g_mu);
    g_last_match_unranked_alpha = true;
    g_last_match_unranked_sid = match_info.valid ? match_info.sid : cur_sid.value_or(std::array<uint8_t, 8>{});
  } else if (active_flag != 0u) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_last_match_unranked_alpha = false;
    g_last_match_unranked_sid.fill(0);
  }

  if (active_flag != 0u && leader_state != -1 && match_info.valid) {
    const bool forfeit_by_other = ((drop_mask & 1u) != 0u) || (remote_abort != 0u);
    const bool draw = !forfeit_by_other && (winner_side >= 2u);
    const bool local_won = !forfeit_by_other && !draw && (winner_side == match_info.local_team);

    const uint8_t outcome =
        doa4::rpo::economy::BuildMatchOutcome(match_info.local_team, local_won, draw, forfeit_by_other, false);
    if (outcome != 0u) {
      doa4::rpo::wire::MatchResult msg{};
      msg.sid = match_info.sid;
      msg.match_seq = match_info.match_seq;
      msg.outcome = outcome;
      doa4::rpo::live::SendMatchResult(msg);
    }
  }

  MaybeSyncEconomyLifecycle(ctx, base);
}

// 3. Room bonus claim (sub_824B0298: Tournament / Team Battle / Survival 100).
REX_HOOK_RAW(sub_824B0298) {
  if (!doa4::rpo::live::Online()) {
    __imp__sub_824B0298(ctx, base);
    return;
  }

  using namespace doa4::rpo::economy_hooks;
  const int32_t pending = CallPendingRoomPoints(ctx, base);
  const auto sid = doa4::rpo::live::CurrentRoomSid();
  const uint32_t mgr = LoadU32(base, kMgrPtrAddr);
  const uint8_t track = (mgr != 0u && LoadU32(base, mgr + kMgrTrackOff) != 0u) ? 1u : 0u;
  const uint8_t mode = LoadU8(base, kMatchModeAddr);
  const uint8_t rounds =
      std::clamp<uint8_t>(static_cast<uint8_t>((LoadU8(base, kMatchRoundsRawAddr) & 0x7Fu) + 1u), 1u, 5u);

  bool skip_bonus_for_unranked_alpha = false;
  {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!sid || g_last_match_unranked_sid != *sid) {
      g_last_match_unranked_alpha = false;
      g_last_match_unranked_sid.fill(0);
    }
    skip_bonus_for_unranked_alpha = g_last_match_unranked_alpha;
  }

  LocalOnlineStatsSnapshot pre_stats{};
  if (skip_bonus_for_unranked_alpha) {
    pre_stats = SnapshotLocalOnlineStats(base);
  }

  __imp__sub_824B0298(ctx, base);

  if (skip_bonus_for_unranked_alpha) {
    RestoreLocalOnlineStats(base, pre_stats);
  }

  // Always send the claim to the server even when skip_bonus_for_unranked_alpha is true:
  // ClaimRoomBonus refuses tainted Tournament/Team runs with StatusInvalid (zero GP) while
  // atomically resetting tourneyTainted / teamTainted so the next clean run in the same room
  // is not permanently poisoned, and refuses Survival-100 when survivalWins < 100.
  if (pending != 0 && sid) {
    doa4::rpo::wire::RoomBonusClaim msg{};
    msg.sid = *sid;
    msg.track = track;
    msg.mode = mode;
    msg.rounds = rounds;
    doa4::rpo::live::SendRoomBonusClaim(msg);
  }

  MaybeSyncEconomyLifecycle(ctx, base);
}

// 4. Zack Shop playtime milestone gift & promo avatar present (sub_824ECDF0).
REX_HOOK_RAW(sub_824ECDF0) {
  if (!doa4::rpo::live::Online()) {
    __imp__sub_824ECDF0(ctx, base);
    return;
  }

  using namespace doa4::rpo::economy_hooks;
  const std::string present_id = doa4::rpo::promos::ActivePresentPromoId();
  const ShopPurchaseSnapshot snap = BeginShopSnapshot(ctx, base, false);
  __imp__sub_824ECDF0(ctx, base);
  if (!present_id.empty()) {
    HandlePromoPresentAfterRun(ctx, base, snap, present_id);
    return;
  }
  HandleMilestoneAfterRun(ctx, base, snap);
}

// 5. Online menu / lobby / shop common frame update (sub_824A7E50):
//    hydrates late server ECONOMY_STATE pushes and reconciles incoming MATCH_SETTLED payouts.
REX_HOOK_RAW(sub_824A7E50) {
  if (doa4::rpo::live::Online() &&
      doa4::rpo::economy_hooks::LoadU32(base, 0x830CA810u) == 0u) {
    doa4::rpo::economy_hooks::MaybeSyncEconomyLifecycle(ctx, base);
  }
  __imp__sub_824A7E50(ctx, base);
}

// 6. Zack Shop main loop & exit (sub_824BFB60): modal error dismissal & equip sync on clean exit.
REX_HOOK_RAW(sub_824BFB60) {
  if (!doa4::rpo::live::Online()) {
    doa4::rpo::economy_hooks::g_shop_modal_open.store(false);
    __imp__sub_824BFB60(ctx, base);
    return;
  }

  using namespace doa4::rpo::economy_hooks;
  if (g_shop_modal_open.load()) {
    if (PollButtonA(ctx, base)) {
      CloseNativeModal(ctx, base);
      g_shop_modal_open.store(false);
    }
    ctx.r3.u64 = 0u;
    return;
  }

  __imp__sub_824BFB60(ctx, base);

  if (ctx.r3.u32 == 1u) {
    SyncEquipIfChanged(base);
  }
}

// 7. Avatar / lobby customization screen exit (sub_82481630).
REX_HOOK_RAW(sub_82481630) {
  __imp__sub_82481630(ctx, base);
  if (doa4::rpo::live::Online() && ctx.r3.u32 == 1u) {
    doa4::rpo::economy_hooks::SyncEquipIfChanged(base);
  }
}

// 8. Profile / title / avatar commit (sub_824ABF68).
REX_HOOK_RAW(sub_824ABF68) {
  __imp__sub_824ABF68(ctx, base);
  if (doa4::rpo::live::Online()) {
    doa4::rpo::economy_hooks::SyncEquipIfChanged(base);
  }
}

// 9. Lobby customization commit / Create Lobby confirm (sub_824AD8C0).
REX_HOOK_RAW(sub_824AD8C0) {
  const bool on_create_lobby = doa4::rpo::max_ping_hooks::OnCreateLobbyConfirmBegin(base);
  __imp__sub_824AD8C0(ctx, base);
  if (on_create_lobby) {
    doa4::rpo::max_ping_hooks::OnCreateLobbyConfirmEnd((ctx.r3.u32 & 0xFFu) != 0u);
  }
  if (doa4::rpo::live::Online()) {
    doa4::rpo::economy_hooks::SyncEquipIfChanged(base);
  }
}

// 10. System / voice / lobby option commit (sub_824D3290).
REX_HOOK_RAW(sub_824D3290) {
  __imp__sub_824D3290(ctx, base);
  if (doa4::rpo::live::Online()) {
    doa4::rpo::economy_hooks::SyncEquipIfChanged(base);
  }
}
