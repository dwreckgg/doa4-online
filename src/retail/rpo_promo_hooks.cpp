// Guest hooks for DOA ONLINE server promos, online Zack Cash scaling, Nikki Winter Wonderland / free fallback
// lobby pick, and daily Zack Shop reroll persistence.
//
// Online promo hooks are guarded by doa4::rpo::live::Online() so offline play is untouched, except
// sub_824C0D18's costume sold-out sync (which applies both offline and online for imported costumes).
//
// Verified game-memory recon (read-only inspection of re/decomp, generated/default, and xex/DOA4/avt.afs[9]):
//
// 1. Winter Wonderland lobby bit index (DAT_830f5228 + 0x2CA0, bits 1..10):
//    Parsed avt.afs[9] (off=0x187000, sz=0x35670 -> DAT_830364ec) using Function_8249A248's section-4 table
//    (sec4_off=0x35338, count=11):
//      0: Zack Shop, 1: Flower Garden, 2: Under the Sea, 3: Candyland, 4: Jungle, 5: Japanese House,
//      6: Fancy Palace, 7: Outer Space, 8: Winter Wonderland, 9: Halloween, 10: Above the Clouds.
//    Verified: Winter Wonderland is lobby_id = 8 (bit mask 1u << 8 = 0x100u in *(u32*)(DAT_830f5228 + 0x2CA0)).
//    Cross-checked against item_ApplyRewardByKind (sub_824C3AF8 case 3) and item_InitShopScreenState (sub_824C0548).
//
// 2. Profile save-dirty mechanism:
//    DAT_830f5228 = DAT_83035cc8 + 0x40B0 (the online/shop sub-struct inside the active user's 0x108F8-byte save
//    profile buffer at &DAT_831a90d8 + DAT_831a4f30 * 0x10900).
//    sub_8230E930(user_slot = *(u32*)0x831A4F30) updates playtime, deduplicates and enqueues (user_slot | 0x10)
//    into the 8-slot async save ring buffer 0x8320C6E0 (FUN_8230dc70), and sets DAT_82fe04fc = 1 so
//    save_UpdateUserSlots (sub_8230DCD8) flushes the profile to disk asynchronously on the next tick.
//    It is non-blocking, idempotent, and safe if no profile is loaded (checks (&DAT_831b99d4)[slot * 0x10900]).
//
// 3. Daily Zack Shop reroll persistence (sub_824C0D18):
//    Zack Shop exit (sub_824BFB60 case 6) unconditionally calls sub_8230E930(DAT_831a4f30) on clean exit even
//    without a purchase, but sub_824C0D18 itself does not enqueue a save on reroll. Hooking sub_824C0D18 to
//    snapshot profile + 0x4D08..0x4D0E (year/month/day shorts) and call sub_8230E930(DAT_831a4f30) when changed
//    ensures immediate persistence even if the player exits abnormally while inside the shop.
//
// 4. Nikki's dialogue (DAT_8341f790) & DAT_830fe3d0 == 1 flow:
//    - sub_824EF888 (called from sub_824E9858 inside sub_824C0548) initializes Nikki's dialogue block at 0x8341F758:
//      +0x00 (0x8341F758) = copy of DAT_830fe3d0 (written by sub_824E9858!),
//      +0x34 (0x8341F78C) = message ID (0x3D3 initial greeting),
//      +0x38 (0x8341F790) = UTF-16BE string buffer, 0x200 bytes (256 UTF-16 code units -> max 255 chars + NUL),
//      +0x238 (0x8341F990) = text color (0xFF000000 black),
//      +0x23C (0x8341F994) = reveal timer (0x16).
//    - For kFreeFallbackPick: setting DAT_830fe3d0 = 1 and DAT_8341f758 = 1 (when DAT_830fe3d0 == 0) routes
//      sub_824E9ED0 directly to Tab 3 (Lobbies), sub_824EC208 skips cash deduction and unlocks the chosen lobby,
//      and sub_824E9BC0 exits cleanly via State 2 -> sub_824BFB60 case 6 (which saves).
//    - In sub_824EA010, DAT_830fe3d0 == 1 normally cycles 3 "first-time" tutorial lines (0x3DC/0x3DD/0x3DE);
//      during our active kFreeFallbackPick, once the player presses a button on our custom greeting (step 1 -> 2),
//      we skip straight to the lobby picker (return 2) while preserving our custom Nikki text in DAT_8341f790.
//    - Normal first-time starter lobby pick (owned_mask == 0) gets kDeferStarter, leaving all shop hooks untouched.
//
// 5. Safe guest UTF-16BE buffer for sub_823B2578:
//    Verified in generated/default/dead_or_alive_4_recomp.132.cpp:2438: sub_823B2578 immediately copies r6
//    (message) via wcscpy_2 (sub_82A00AB0) into static 0x831A5998 (0x200 bytes -> max 255 chars + NUL) and r7
//    (button prompt) into static 0x831A5C98 (0x100 bytes). Carving a temporary 16-byte-aligned 1024-byte frame
//    off the guest stack (ctx.r1.u32), formatting the native localized A-only prompt via sub_823B2D58(btn, 'A',
//    0x12D), and calling sub_823B2578(1, 10, -1, msg, btn, 0) mirrors sub_824A6BC8's own stack-frame pattern.

#include "rpo_promo_hooks.h"

#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>

#include "generated/default/dead_or_alive_4_funcs.h"
#include "../doa4_ta_tag_all.h"
#include "../doa4_unlocks.h"
#include "../rollback/rb_announce.h"
#include "rpo_costume_gate.h"
#include "rpo_economy_hooks.h"
#include "rpo_live.h"
#include "rpo_promos.h"

extern "C" {
REX_EXTERN(__imp__sub_823EA018);
REX_EXTERN(__imp__sub_824A6BC8);
REX_EXTERN(__imp__sub_824C0548);
REX_EXTERN(__imp__sub_824C0D18);
REX_EXTERN(__imp__sub_824C4F60);
REX_EXTERN(__imp__sub_824E9ED0);
REX_EXTERN(__imp__sub_824EA010);
REX_EXTERN(__imp__sub_824EC100);
REX_EXTERN(__imp__sub_824EC208);
REX_EXTERN(__imp__sub_824EC540);
}

namespace {

// Guest addresses verified against re/decomp and generated/default.
constexpr uint32_t kProfilePtrAddr = 0x830F5228u;        // DAT_830f5228
constexpr uint32_t kProfileLobbiesOff = 0x2CA0u;         // u32 owned lobby bitmask (bits 1..10)
constexpr uint32_t kProfileDailyDateOff = 0x4D08u;       // 3x u16 (year, month, day) = 6 bytes

// Online Zack Cash earn (sub_823EA018).
constexpr uint32_t kCashPendingFlagAddr = 0x831A5FA0u;   // DAT_831a5fa0
constexpr uint32_t kOnlinePointsNewAddr = 0x833FDC28u;   // DAT_833fdc28 (NEVER modified)
constexpr uint32_t kOnlinePointsOldAddr = 0x830AD1D0u;   // DAT_830ad1d0
constexpr uint32_t kCashEarnedDisplayAddr = 0x8303DB44u; // DAT_8303db44

// DOA Online entry pop-up (sub_824A6BC8).
constexpr uint32_t kOnlinePhaseAddr = 0x833FDB40u;       // DAT_833fdb40
constexpr uint32_t kSaveNeededAddr = 0x833FE288u;        // DAT_833fe288
constexpr uint32_t kSaveAvailAddr = 0x830ADB04u;         // DAT_830adb04

// Zack Shop state & Nikki dialogue (sub_824C0548 / sub_824C4F60 / sub_824E9ED0 / sub_824EA010 / sub_824EC100 /
// sub_824EC208 / sub_824EC540).
constexpr uint32_t kShopModeAddr = 0x830FE3D0u;          // DAT_830fe3d0 (0=normal, 1=free lobby pick, 2=present)
constexpr uint32_t kShopModeCopyAddr = 0x8341F758u;      // DAT_8341f758 (copy written by sub_824E9858)
constexpr uint32_t kNikkiMsgIdAddr = 0x8341F78Cu;        // DAT_8341f78c
constexpr uint32_t kNikkiIntroTimerAddr = 0x8341F9A0u;   // DAT_8341f9a0
constexpr uint32_t kNikkiIntroFlagAddr = 0x8341F9A4u;    // DAT_8341f9a4

// Zack Shop present reward screen globals (item_BuildRewardChoiceSet / sub_824C4F60).
constexpr uint32_t kRewardReadyAddr = 0x830FBF34u;       // u32 BE: 1 = open present screen, 0 = none
constexpr uint32_t kRewardHoursAddr = 0x830FBF38u;       // u32 BE: milestone hours (0 for promo present)
constexpr uint32_t kRewardKindsAddr = 0x830FBF3Cu;       // u8[3]: chosen 3 reward kinds
constexpr uint32_t kRewardIdsAddr = 0x830FBF40u;         // u16 BE[3]: chosen 3 reward ids
constexpr uint32_t kRewardNamesAddr = 0x830FBF48u;       // u16 BE[3][0x40] (stride 0x80) display names
constexpr uint32_t kShopScratchPtrAddr = 0x830FC148u;    // u32 BE: shop bump-allocator scratch pointer

struct ActivePopup {
  bool open = false;
  std::string promo_id;
  std::vector<std::string> pages;
  size_t page_index = 0;
};

struct ShopPromoHookState {
  std::string nikki_greeting;
  std::string nikki_page2;
  std::string fallback_promo_id;
  bool grant_prompt_active = false;
  std::string present_promo_id;
  std::string present_nikki_text;
};

void PlayShopCue(PPCContext& ctx, uint8_t* base, uint32_t cue_id) {
  const uint32_t host_csr = ctx.fpscr.GetCSR();
  PPCContext saved = ctx;
  ctx.r3.u64 = cue_id;
  ctx.f1.f64 = 1.0;
  ctx.lr = 0;
  sub_82543010(ctx, base);
  ctx = saved;
  ctx.fpscr.SetCSR(host_csr);
}

std::pair<std::string, std::string> SplitNikkiPages(std::string_view text) {
  const size_t sep = text.find("\n\n");
  if (sep == std::string_view::npos) {
    return {std::string(text), {}};
  }
  return {std::string(text.substr(0, sep)), std::string(text.substr(sep + 2))};
}

std::mutex g_mu;
ActivePopup g_popup;
ShopPromoHookState g_shop;

using doa4::rpo::economy_hooks::CloseNativeModal;
using doa4::rpo::economy_hooks::LoadU8;
using doa4::rpo::economy_hooks::LoadU16;
using doa4::rpo::economy_hooks::LoadU32;
using doa4::rpo::economy_hooks::LoadU64;
using doa4::rpo::economy_hooks::PollButtonA;
using doa4::rpo::economy_hooks::ShowNativeModal;
using doa4::rpo::economy_hooks::StoreU32;
using doa4::rpo::economy_hooks::TriggerProfileSave;
using doa4::rpo::economy_hooks::WriteNikkiText;

}  // namespace

namespace doa4::rpo::promos {

void ResetHookState() {
  {
    std::lock_guard<std::mutex> lock(g_mu);
    g_popup = {};
    g_shop = {};
  }
  doa4::rpo::economy_hooks::ResetHookState();
}

std::string ActivePresentPromoId() {
  std::lock_guard<std::mutex> lock(g_mu);
  return g_shop.present_promo_id;
}

void ClearActivePresentPromo() {
  std::lock_guard<std::mutex> lock(g_mu);
  g_shop.present_promo_id.clear();
  g_shop.present_nikki_text.clear();
}

}  // namespace doa4::rpo::promos

// 1. Online Zack Cash scaling (sub_823EA018).
// Shows predicted boosted cash delta on KO frame while letting authoritative MATCH_SETTLED commit cash & GP.
REX_HOOK_RAW(sub_823EA018) {
  if (!doa4::rpo::live::Online()) {
    __imp__sub_823EA018(ctx, base);
    return;
  }
  if (LoadU32(base, kCashPendingFlagAddr) == 0u) {
    return;
  }
  const uint64_t new_pts = LoadU64(base, kOnlinePointsNewAddr);
  const uint64_t old_pts = LoadU64(base, kOnlinePointsOldAddr);
  const int32_t base_delta = static_cast<int32_t>(static_cast<uint32_t>(new_pts - old_pts));
  StoreU32(base, kCashPendingFlagAddr, 0u);

  const uint16_t pct = doa4::rpo::live::ZackCashPct();
  const uint32_t boosted = doa4::rpo::promos::ScaleOnlineCash(base_delta, pct);
  const int32_t display_delta = (base_delta > 0) ? static_cast<int32_t>(boosted) : base_delta;
  StoreU32(base, kCashEarnedDisplayAddr, static_cast<uint32_t>(display_delta));
}

// 2. DOA Online entry pop-up (sub_824A6BC8).
REX_HOOK_RAW(sub_824A6BC8) {
  doa4::ta_tag_all::OnOnlineEntry();
  if (!doa4::rpo::live::Online()) {
    {
      std::lock_guard<std::mutex> lock(g_mu);
      g_popup = {};
    }
    __imp__sub_824A6BC8(ctx, base);
    return;
  }

  const uint32_t phase = LoadU32(base, kOnlinePhaseAddr);
  const uint32_t save_needed = LoadU32(base, kSaveNeededAddr);
  const uint32_t save_avail = LoadU32(base, kSaveAvailAddr);
  if (phase != 4u || save_needed > save_avail) {
    {
      std::lock_guard<std::mutex> lock(g_mu);
      g_popup = {};
    }
    __imp__sub_824A6BC8(ctx, base);
    return;
  }

  // Submit read-only migration (if eligible) before showing promos. Do NOT hydrate or trigger a
  // profile save here: Function_824A8250 runs immediately after sub_824A6BC8 and invokes
  // Function_8230C910, which reloads ups.dat and aborts any in-flight save.
  doa4::rpo::economy_hooks::MaybeSubmitEconomyMigrationOnEntry(base);

  bool is_open = false;
  {
    std::lock_guard<std::mutex> lock(g_mu);
    is_open = g_popup.open;
  }

  if (!is_open) {
    if (LoadU32(base, kProfilePtrAddr) == 0u || doa4::rpo::live::IsEconomyMigrationPending()) {
      __imp__sub_824A6BC8(ctx, base);
      return;
    }
    const auto promo = doa4::rpo::live::NextPendingPromoPopup();
    if (!promo) {
      __imp__sub_824A6BC8(ctx, base);
      return;
    }
    auto pages = doa4::rpo::promos::SplitPopupPages(promo->popup_text);
    if (pages.empty()) {
      doa4::rpo::live::CompletePromoPopup(promo->id);
      return;
    }
    ShowNativeModal(ctx, base, pages[0]);
    {
      std::lock_guard<std::mutex> lock(g_mu);
      g_popup.open = true;
      g_popup.promo_id = promo->id;
      g_popup.pages = std::move(pages);
      g_popup.page_index = 0;
    }
    return;
  }

  if (PollButtonA(ctx, base)) {
    std::string next_page;
    std::string claimed_id;
    {
      std::lock_guard<std::mutex> lock(g_mu);
      ++g_popup.page_index;
      if (g_popup.page_index < g_popup.pages.size()) {
        next_page = g_popup.pages[g_popup.page_index];
      } else {
        claimed_id = std::move(g_popup.promo_id);
        g_popup = {};
      }
    }
    if (!next_page.empty()) {
      ShowNativeModal(ctx, base, next_page);
    } else {
      CloseNativeModal(ctx, base);
      if (!claimed_id.empty()) {
        // Server confirms PROMO_CLAIM and pushes authoritative ECONOMY_STATE{req:0} with granted Zack Cash.
        doa4::rpo::live::CompletePromoPopup(claimed_id);
      }
    }
  }
}

// 3a. Zack Shop entry (sub_824C0548).
REX_HOOK_RAW(sub_824C0548) {
  {
    std::lock_guard<std::mutex> lock(g_mu);
    g_shop = {};
  }
  if (doa4::rpo::live::Online()) {
    doa4::rpo::economy_hooks::MaybeSyncEconomyLifecycle(ctx, base);
  }
  __imp__sub_824C0548(ctx, base);

  if (!doa4::rpo::live::Online() || doa4::rpo::live::IsEconomyMigrationPending()) {
    return;
  }
  const uint32_t profile = LoadU32(base, kProfilePtrAddr);
  if (profile == 0u) {
    return;
  }
  const uint32_t owned_mask = LoadU32(base, profile + kProfileLobbiesOff);
  const auto dec = doa4::rpo::live::DecideShopPromo(owned_mask);

  using doa4::rpo::promos::ShopAction;
  switch (dec.action) {
    case ShopAction::kGrantLobby: {
      // Only claim and show Nikki's greeting if the shop is in normal mode (0); defer if a milestone
      // gift (2) or starter pick (1) is already active on this visit. The server's ECONOMY_STATE push
      // unlocks the lobby bit authoritatively and triggers a profile save.
      if (LoadU32(base, kShopModeAddr) == 0u) {
        // Play the same entrance voice/fanfare cue (0xD8) that Function_824C0548 plays for first-time
        // starter lobby pick (mode 1) and playtime milestone gifts (mode 2).
        PlayShopCue(ctx, base, 0xD8u);
        if (!dec.nikki_text.empty()) {
          // Temporarily enter mode 3 during State 0 so FUN_824ea5f8 renders the native "(A) Next"
          // prompt and sub_824EA010 holds Nikki's gift message until the player presses A (then our
          // sub_824EA010 hook restores mode 0 for normal shop browsing).
          StoreU32(base, kShopModeAddr, 3u);
          StoreU32(base, kShopModeCopyAddr, 3u);
          {
            std::lock_guard<std::mutex> lock(g_mu);
            g_shop.nikki_greeting = dec.nikki_text;
            g_shop.grant_prompt_active = true;
          }
          WriteNikkiText(base, dec.nikki_text);
        }
        doa4::rpo::live::CompletePromoLobby(dec.promo_id);
      }
      break;
    }
    case ShopAction::kFreeFallbackPick: {
      // Only enter free-pick mode if the shop is in normal mode (0); defer if a milestone gift (2) or
      // starter pick (1) is already active on this visit.
      if (LoadU32(base, kShopModeAddr) == 0u) {
        PlayShopCue(ctx, base, 0xD8u);
        StoreU32(base, kShopModeAddr, 1u);
        StoreU32(base, kShopModeCopyAddr, 1u);
        auto [page1, page2] = SplitNikkiPages(dec.nikki_text);
        {
          std::lock_guard<std::mutex> lock(g_mu);
          g_shop.fallback_promo_id = dec.promo_id;
          g_shop.nikki_greeting = page1;
          g_shop.nikki_page2 = page2;
        }
        if (!page1.empty()) {
          WriteNikkiText(base, page1);
        }
      }
      break;
    }
    case ShopAction::kSilentClaimAllOwned: {
      doa4::rpo::live::CompletePromoLobby(dec.promo_id);
      break;
    }
    case ShopAction::kAvatarPresent:
    case ShopAction::kDeferStarter:
    case ShopAction::kNone:
      break;
  }
}

// 3a2. Zack Shop reward choice builder (sub_824C4F60 / item_BuildRewardChoiceSet):
// Normal playtime milestones (DAT_830FBF34 != 0 after __imp__sub_824C4F60) take strict priority.
// Otherwise, if a kAvatarPresent promo is pending, populates the 3 present cards exclusively from
// unowned avatars (sub_824C56D0 with price cap 0xFFFFFFFF -> kinds 0x0B + avatarType).
REX_HOOK_RAW(sub_824C4F60) {
  // A present screen left without a pick (the connection dropped) must not turn the next visit's milestone gift into
  // a promo claim.
  doa4::rpo::promos::ClearActivePresentPromo();
  __imp__sub_824C4F60(ctx, base);
  if (!doa4::rpo::live::Online() || doa4::rpo::live::IsEconomyMigrationPending()) {
    return;
  }
  if (LoadU32(base, kRewardReadyAddr) != 0u) {
    return;
  }
  const uint32_t profile = LoadU32(base, kProfilePtrAddr);
  if (profile == 0u) {
    return;
  }
  const uint32_t owned_mask = LoadU32(base, profile + kProfileLobbiesOff);
  const auto dec = doa4::rpo::live::DecideShopPromo(owned_mask);
  if (dec.action != doa4::rpo::promos::ShopAction::kAvatarPresent) {
    return;
  }

  const uint32_t scratch_ptr = LoadU32(base, kShopScratchPtrAddr);
  if (scratch_ptr == 0u) {
    return;
  }

  // Rebuild owned bit tables before scanning unowned avatar rows.
  {
    const uint32_t host_csr = ctx.fpscr.GetCSR();
    PPCContext saved = ctx;
    ctx.r3.u64 = 0u;
    ctx.r4.u64 = 0u;
    ctx.r5.u64 = 0u;
    ctx.lr = 0;
    sub_824C1F50(ctx, base);
    ctx = saved;
    ctx.fpscr.SetCSR(host_csr);
  }

  uint32_t count = 0u;
  {
    const uint32_t host_csr = ctx.fpscr.GetCSR();
    PPCContext saved = ctx;
    ctx.r3.u64 = scratch_ptr;
    ctx.r4.u64 = 0xFFFFFFFFu;
    ctx.lr = 0;
    sub_824C56D0(ctx, base);
    count = ctx.r3.u32;
    ctx = saved;
    ctx.fpscr.SetCSR(host_csr);
  }

  if (count == 0u) {
    doa4::rpo::live::CompletePromoPresentSilent(dec.promo_id);
    StoreU32(base, kRewardReadyAddr, 0u);
    ctx.r3.u64 = 0u;
    return;
  }

  auto read_entry = [base, scratch_ptr](uint32_t idx) -> std::pair<uint8_t, uint16_t> {
    const uint32_t addr = scratch_ptr + idx * 4u;
    return {LoadU8(base, addr), LoadU16(base, addr + 2u)};
  };
  auto write_entry = [base, scratch_ptr](uint32_t idx, uint8_t kind, uint16_t id) {
    const uint32_t addr = scratch_ptr + idx * 4u;
    rex::memory::store<uint8_t>(base + addr, kind);
    rex::memory::store_and_swap<uint16_t>(base + addr + 2u, id);
  };
  auto write_slot = [base](uint32_t slot, uint8_t kind, uint16_t id) {
    rex::memory::store<uint8_t>(base + kRewardKindsAddr + slot, kind);
    rex::memory::store_and_swap<uint16_t>(base + kRewardIdsAddr + slot * 2u, id);
  };

  if (count == 1u) {
    const auto [kind, id] = read_entry(0u);
    write_slot(0u, kind, id);
    write_slot(1u, kind, id);
    write_slot(2u, kind, id);
  } else if (count == 2u) {
    const uint32_t idx = doa4::rpo::gate::HostDraw31() & 1u;
    const auto [k0, id0] = read_entry(idx);
    const auto [k1, id1] = read_entry(1u - idx);
    write_slot(0u, k0, id0);
    write_slot(1u, k0, id0);
    write_slot(2u, k1, id1);
  } else {
    uint32_t remaining = count;
    for (uint32_t slot = 0u; slot < 3u; ++slot) {
      const uint32_t pick = doa4::rpo::gate::HostDraw31() % remaining;
      const auto [kind, id] = read_entry(pick);
      write_slot(slot, kind, id);
      const uint32_t last = remaining - 1u;
      if (pick != last) {
        const auto [lk, lid] = read_entry(last);
        write_entry(pick, lk, lid);
      }
      --remaining;
    }
  }

  for (uint32_t slot = 0u; slot < 3u; ++slot) {
    const uint8_t kind = LoadU8(base, kRewardKindsAddr + slot);
    const uint16_t id = LoadU16(base, kRewardIdsAddr + slot * 2u);
    const uint32_t dst_addr = kRewardNamesAddr + slot * 0x80u;
    const uint32_t host_csr = ctx.fpscr.GetCSR();
    PPCContext saved = ctx;
    ctx.r3.u64 = static_cast<uint16_t>(static_cast<uint32_t>(kind) - 0x0Bu);
    ctx.r4.u64 = static_cast<uint32_t>(id);
    ctx.r5.u64 = dst_addr;
    ctx.r6.u64 = 0x40u;
    ctx.lr = 0;
    sub_8249A5D0(ctx, base);
    ctx = saved;
    ctx.fpscr.SetCSR(host_csr);
  }

  StoreU32(base, kRewardHoursAddr, 0u);
  StoreU32(base, kRewardReadyAddr, 1u);
  {
    std::lock_guard<std::mutex> lock(g_mu);
    g_shop.present_promo_id = dec.promo_id;
    g_shop.present_nikki_text = dec.nikki_text;
  }
  ctx.r3.u64 = 1u;
}

// 3a3. Zack Shop present screen Nikki greeting (sub_824EC540 / item_ShopEnterMessage3E0State):
// Replaces the milestone-hours greeting with the active promo present's Nikki text when present.
REX_HOOK_RAW(sub_824EC540) {
  __imp__sub_824EC540(ctx, base);
  if (!doa4::rpo::live::Online()) {
    return;
  }
  std::string nikki_text;
  {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_shop.present_promo_id.empty()) {
      nikki_text = g_shop.present_nikki_text;
    }
  }
  if (!nikki_text.empty()) {
    WriteNikkiText(base, nikki_text);
  }
}

// 3b. Zack Shop State 0 entry (sub_824E9ED0): inject custom Nikki greeting on shop open.
REX_HOOK_RAW(sub_824E9ED0) {
  __imp__sub_824E9ED0(ctx, base);
  if (!doa4::rpo::live::Online()) {
    return;
  }
  std::string greeting;
  bool is_fallback = false;
  {
    std::lock_guard<std::mutex> lock(g_mu);
    greeting = g_shop.nikki_greeting;
    is_fallback = !g_shop.fallback_promo_id.empty();
    if (!is_fallback) {
      g_shop.nikki_greeting.clear();
    }
  }
  if (!greeting.empty()) {
    WriteNikkiText(base, greeting);
    if (!is_fallback) {
      // Prevent sub_824EBB38 from immediately overwriting our greeting with default 0x3D4.
      StoreU32(base, kNikkiMsgIdAddr, 0x3D4u);
    }
  }
}

// 3c. Zack Shop State 0 update (sub_824EA010):
// - During active kGrantLobby (temp mode 3), restores mode 0 as soon as the player advances past "(A) Next"
//   so State 1 opens normal shop browsing instead of exiting.
// - During active kFreeFallbackPick (mode 1), skips the 3-page "first-time shop" tutorial (0x3DC/0x3DD/0x3DE)
//   after the player dismisses our custom greeting.
REX_HOOK_RAW(sub_824EA010) {
  if (!doa4::rpo::live::Online()) {
    __imp__sub_824EA010(ctx, base);
    return;
  }
  std::string page1;
  std::string page2;
  bool is_fallback = false;
  bool is_grant_prompt = false;
  {
    std::lock_guard<std::mutex> lock(g_mu);
    is_fallback = !g_shop.fallback_promo_id.empty();
    is_grant_prompt = g_shop.grant_prompt_active;
    if (is_fallback) {
      page1 = g_shop.nikki_greeting;
      page2 = g_shop.nikki_page2;
    }
  }
  if (is_grant_prompt && LoadU32(base, kShopModeAddr) == 3u) {
    __imp__sub_824EA010(ctx, base);
    if (ctx.r3.u32 == 2u) {
      StoreU32(base, kShopModeAddr, 0u);
      StoreU32(base, kShopModeCopyAddr, 0u);
      std::lock_guard<std::mutex> lock(g_mu);
      g_shop.grant_prompt_active = false;
    }
    return;
  }
  if (!is_fallback || LoadU32(base, kShopModeAddr) != 1u) {
    __imp__sub_824EA010(ctx, base);
    return;
  }

  const uint32_t obj = ctx.r3.u32;
  const uint32_t step_before = (obj != 0u) ? LoadU32(base, obj + 0x18u) : 0u;
  __imp__sub_824EA010(ctx, base);

  if (obj != 0u) {
    const uint32_t step_after = LoadU32(base, obj + 0x18u);
    if (step_before == 1u && step_after == 2u) {
      if (!page2.empty()) {
        // Two-page fallback greeting: show page 2 with the native (A) prompt before entering the picker.
        WriteNikkiText(base, page2);
        StoreU32(base, kNikkiMsgIdAddr, 0x3DCu);
      } else {
        if (!page1.empty()) {
          WriteNikkiText(base, page1);
        }
        StoreU32(base, kNikkiMsgIdAddr, 0x3DEu);
        StoreU32(base, kNikkiIntroTimerAddr, 0x1Eu);
        rex::memory::store<uint8_t>(base + kNikkiIntroFlagAddr, 0u);
        StoreU32(base, obj + 0x18u, 4u);
        ctx.r3.u64 = 2u;  // transition directly to State 1 (lobby picker)
      }
    } else if (step_before == 2u && step_after == 3u && !page2.empty()) {
      WriteNikkiText(base, page2);
      StoreU32(base, kNikkiMsgIdAddr, 0x3DEu);
      StoreU32(base, kNikkiIntroTimerAddr, 0x1Eu);
      rex::memory::store<uint8_t>(base + kNikkiIntroFlagAddr, 0u);
      StoreU32(base, obj + 0x18u, 4u);
      ctx.r3.u64 = 2u;  // transition directly to State 1 (lobby picker)
    }
  }
}

// 3d. Zack Shop prompt return timer (sub_824EC100): keep custom Nikki fallback text if player cancels
// a lobby confirmation and stays in the free lobby picker.
REX_HOOK_RAW(sub_824EC100) {
  __imp__sub_824EC100(ctx, base);
  if (!doa4::rpo::live::Online() || ctx.r3.u32 != 2u) {
    return;
  }
  std::string greeting;
  {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_shop.fallback_promo_id.empty()) {
      greeting = g_shop.nikki_page2.empty() ? g_shop.nikki_greeting : g_shop.nikki_page2;
    }
  }
  if (!greeting.empty()) {
    WriteNikkiText(base, greeting);
  }
}

// 3e. Zack Shop purchase execution (sub_824EC208): validates fallback lobby picks via SyncCompletePromoLobby
// and normal/free-starter shop purchases via SyncEconomyBuy, rolling back cleanly on refusal/timeout.
REX_HOOK_RAW(sub_824EC208) {
  if (!doa4::rpo::live::Online()) {
    __imp__sub_824EC208(ctx, base);
    return;
  }

  const auto snap = doa4::rpo::economy_hooks::BeginShopSnapshot(ctx, base, true);
  __imp__sub_824EC208(ctx, base);

  std::string fallback_id;
  {
    std::lock_guard<std::mutex> lock(g_mu);
    fallback_id = g_shop.fallback_promo_id;
  }
  if (!fallback_id.empty()) {
    if (doa4::rpo::economy_hooks::FinishFallbackLobbyPick(ctx, base, snap, fallback_id)) {
      std::lock_guard<std::mutex> lock(g_mu);
      if (g_shop.fallback_promo_id == fallback_id) {
        g_shop.fallback_promo_id.clear();
        g_shop.nikki_greeting.clear();
        g_shop.nikki_page2.clear();
      }
    }
    return;
  }

  doa4::rpo::economy_hooks::FinishShopBuy(ctx, base, snap);
}

// 4. Daily Zack Shop refresh (sub_824C0D18):
// - Both offline and online: sync daily costume sold-out flags against OwnMaxCostumes so characters
//   at their retail max (with imported suits inflating kMaxCostumes) appear sold out.
// - Online only: immediately enqueue a profile save when the daily selection date
//   (profile + 0x4D08..0x4D0E) changes so the reroll persists even on abnormal exit.
REX_HOOK_RAW(sub_824C0D18) {
  const bool online = doa4::rpo::live::Online();
  uint8_t date_before[6]{};
  if (online) {
    const uint32_t profile_before = LoadU32(base, kProfilePtrAddr);
    if (profile_before != 0u) {
      std::memcpy(date_before, base + profile_before + kProfileDailyDateOff, sizeof(date_before));
    }
  }

  __imp__sub_824C0D18(ctx, base);

  const uint32_t shop_profile = LoadU32(base, kProfilePtrAddr);
  const uint32_t save_slot = LoadU32(base, doa4::unlocks::kProfilePointer);
  if (shop_profile != 0u && save_slot != 0u) {
    const doa4::GuestBytes guest{
        [base](uint32_t address) { return rex::memory::load<uint8_t>(base + address); },
        [base](uint32_t address, uint8_t value) {
          DOA4_RB_ANNOUNCE(base + address, 1u);
          rex::memory::store<uint8_t>(base + address, value);
        }};
    doa4::unlocks::SyncShopCostumeSoldOut(guest, save_slot, shop_profile);
  }

  if (online && shop_profile != 0u &&
      std::memcmp(date_before, base + shop_profile + kProfileDailyDateOff, sizeof(date_before)) != 0) {
    TriggerProfileSave(ctx, base);
  }
}
