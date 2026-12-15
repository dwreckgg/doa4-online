// The DOA2U runtime's game hooks (DOA2U phase 2 plan, Task 1b). The DOA2U import patch (third-party code used in DOA4
// Online with its authors' permission; see THIRD_PARTY_NOTICES.md) edited 14 guest functions in generated/. generated/
// is never edited here: each of them is one REX_HOOK_RAW wrapper below.
// - Seven where the patch only acted at the body's entry (a scope object whose destructor acts at the exit, or a call
//   or early return before the body): the wrapper does the same around __imp__, the generated body. The prologue the
//   patch put its scope after (REX_FUNC_PROLOGUE) only states an alignment or opens a profiling zone, and a scope's
//   destructor runs after __imp__ returns, as it ran after the body, reading ctx then.
// - Seven where the patch edited lines inside the body: the wrapper calls the CopyOf_ copy (doa4_doa2u_copies.cpp).
//
// Inert without packages: the first statement of every wrapper (the two neck wrappers of DOA2U fix 4 included) runs the
// generated body alone and returns unless doa2u::Active() (InstallPackages loaded at least one package). Active, the bridge hook pointers and the runtime's
// package state are all written by InstallPackages, once, in OnPostSetup before any guest code runs (doa2u::InstallAtStartUp,
// called by the app's InstallLobbyCostumes in a lobby process (and in a DOA4_DOA2U_TEST_NP record/replay process: test
// builds only)); the hooks only read them.
//
// tests/tools/test_doa2u_copies.py pins the statements of the patch's 14 wrappers only; tests/host/doa2u_runtime_host_test.cpp
// drives them (cases hooks_inert_without_packages and hooks_route_to_runtime_with_package).
//
// Nine more REX_HOOK_RAW wrappers are not the patch's: the eye writer's exit (sub_8241D7F0, DOA2U phase 2 Task 9, after
// the entry/exit wrappers, gated on doa2u::Active like them; tests/host/doa2u_runtime_host_test.cpp drives it), the two
// neck draw-window wrappers right after it (sub_82354DB0 APPLY, sub_824F4878 RESTORE; DOA2U fix 4, gated on
// doa2u::Active like the eye writer's; the host test's neck_* cases drive them), the select box draw sub_8252B020 right
// after those (DOA2U fix 5's portrait camera move, gated on doa2u::Active; the host test's portrait_* cases), the
// per-model swap lock around sub_823391D0 (fix 2b flicker, gated on doa2u::Active; doa4_doa2u_swap_lock.h; the host
// test's swap_lock_* cases drive it), and (Tasks 7 and 8) the select screen's decode for library format 2 outfits
// (sub_82525200, sub_82525848) and the second list's resets (sub_825249A0, sub_82524D78), gated on
// doa2u_select::AnyOutfits. The costume lookup sub_82526B78 is not hooked here: its DOA2U half is the helper
// doa4_doa2u_preview_lookup_args below, called by the one hook in doa4_suits_hooks.cpp. The fix 2b swap lock is also
// held around the copy in sub_82338668's wrapper.

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <optional>

#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>

#include "doa2u_bridge.h"
#include "doa2u_runtime.h"
#include "doa4_acc_overlay.h"
#include "doa4_acc_runtime.h"
#include "doa4_acc_select.h"
#include "doa4_costume_filter.h"
#include "doa4_doa2u_copies.h"
#include "doa4_doa2u_select.h"
#include "doa4_doa2u_swap_lock.h"
#include "doa4_random_costume_slot.h"
#include "generated/default/dead_or_alive_4_funcs.h"
#include "rollback/rb_announce.h"

// doa4_suits_hooks.cpp (real online): the commit's parity line and shared-select remote variant preservation; outside
// a DOA ONLINE room both do nothing.
extern "C" void doa4_rpo_commit_line(uint8_t* base, int player);
extern "C" bool doa4_rpo_remote_commit_slot(PPCContext& ctx, uint8_t* base, uint32_t select_struct, int player,
                                            uint8_t* out_team, uint8_t* out_idx);
extern "C" void doa4_rpo_preserve_remote_variant(uint8_t* base, int player, int character, int costume, uint8_t team,
                                                 uint8_t idx, int variant);
extern "C" bool doa4_rpo_acc_blocked();
extern "C" bool doa4_random_costume_is_cursor(const uint8_t* base, uint32_t select_struct, int character, int costume);
extern "C" bool doa4_random_costume_prepare_commit(PPCContext& ctx, uint8_t* base, uint32_t select_struct, int player,
                                                   int character, int costume, uint32_t lr, int r5, uint8_t* out_team,
                                                   uint8_t* out_idx, uint8_t* out_button, uint8_t* out_list_count,
                                                   bool* out_is_mode3);
extern "C" void doa4_random_costume_finish_commit(uint8_t* base, uint32_t select_struct, int character, uint8_t team,
                                                  uint8_t idx, uint8_t button, uint8_t list_count, bool is_mode3);
extern "C" bool doa4_costume_filter_slot_allowed(const uint8_t* base, int player);
extern "C" uint32_t doa4_costume_filter_list_count(const uint8_t* base, uint32_t select_struct, int character);
extern "C" bool doa4_costume_filter_random_enabled();
extern "C" uint32_t doa4_taken_mirror_rows(const uint8_t* base, uint32_t select_struct, int character, int costume,
                                           int underwear, int rows);

namespace swap_lock = doa4::doa2u_swap_lock;

// ---- entry/exit wrappers ----------------------------------------------------------------------------------------

// Accessory, kind 0, stage 1: the descriptor in r3.
REX_HOOK_RAW(sub_8233F708) {
  if (!doa4::doa2u::Active()) return __imp__sub_8233F708(ctx, base);
  doa4::SourceAccessoryScope doa2u_accessory{ctx, base, ctx.r3.u32, 0, 1};
  __imp__sub_8233F708(ctx, base);
}

// Accessory, kind 0, stage 0: the descriptor in r5.
REX_HOOK_RAW(sub_8233F8C8) {
  if (!doa4::doa2u::Active()) return __imp__sub_8233F8C8(ctx, base);
  doa4::SourceAccessoryScope doa2u_accessory{ctx, base, ctx.r5.u32, 0};
  __imp__sub_8233F8C8(ctx, base);
}

// Wing frames, kind 7: the descriptor in r4.
REX_HOOK_RAW(sub_823415D8) {
  if (!doa4::doa2u::Active()) return __imp__sub_823415D8(ctx, base);
  doa4::SourceAccessoryScope source_wing_frames{ctx, base, ctx.r4.u32, 7};
  __imp__sub_823415D8(ctx, base);
}

// Effect 9: the runtime draws it itself (and the body is skipped) when it answers true.
REX_HOOK_RAW(sub_82342668) {
  if (!doa4::doa2u::Active()) return __imp__sub_82342668(ctx, base);
  if (doa4::source_effect_hook && doa4::source_effect_hook(ctx, base, ctx.r4.u32, 9)) return;
  __imp__sub_82342668(ctx, base);
}

// Surface binding: the model object in r3, its resource in r4; the model hash is matched here.
REX_HOOK_RAW(sub_8277E158) {
  if (!doa4::doa2u::Active()) return __imp__sub_8277E158(ctx, base);
  doa4::SurfaceBindingScope surface_binding(ctx, base, ctx.r3.u32, ctx.r4.u32);
  __imp__sub_8277E158(ctx, base);
}

// Model destroyed: the runtime forgets the object in r3.
REX_HOOK_RAW(sub_8277E408) {
  if (!doa4::doa2u::Active()) return __imp__sub_8277E408(ctx, base);
  if (doa4::surface_destroy_hook) doa4::surface_destroy_hook(ctx.r3.u32);
  __imp__sub_8277E408(ctx, base);
}

// Material: the submesh in r3.
REX_HOOK_RAW(sub_82783218) {
  if (!doa4::doa2u::Active()) return __imp__sub_82783218(ctx, base);
  doa4::SourceMaterialScope doa2u_material{ctx, base, ctx.r3.u32};
  __imp__sub_82783218(ctx, base);
}

// DOA4 Online's own (DOA2U phase 2 Task 9, ruling Q9.3; not the patch's): the eye writer sub_8241D7F0(r3 = player,
// r4 = mode, r5 = slot) writes eye bones 17 and 21 on every call; at its exit the runtime moves a DOA2U costume's eye
// matrices onto DOA2U's pivots (doa4_doa2u_eyes.h). p and s are read at entry; no register is touched after the body.
REX_HOOK_RAW(sub_8241D7F0) {
  if (!doa4::doa2u::Active()) return __imp__sub_8241D7F0(ctx, base);
  const uint32_t player = ctx.r3.u32, slot = ctx.r5.u32;
  __imp__sub_8241D7F0(ctx, base);
  if (doa4::source_eyes_hook) doa4::source_eyes_hook(ctx, base, player, slot);
}

// DOA4 Online's own (DOA2U/DOA3 eye morph fix): model_InitFighterModelFromLoadedSlot(r3 = slot) finishes binding
// MPV channels (including eye channel 2) after APA[1] was bound by sub_82355340. At exit, sanitize any legacy
// DOA2U/DOA3 APA[1] entry with req >= 100 that maps to a blink/wink pose back to neutral pose 0.
REX_HOOK_RAW(sub_823550C8) {
  if (!doa4::doa2u::Active()) return __imp__sub_823550C8(ctx, base);
  const uint32_t slot = ctx.r3.u32;
  __imp__sub_823550C8(ctx, base);
  if (doa4::source_model_init_hook) doa4::source_model_init_hook(ctx, base, slot);
}

// DOA4 Online's own (DOA2U fix 4, plan P4 shape B; not the patch's): the neck draw window. APPLY runs before the
// generated body of sub_82354DB0 (the frame renderer's call after the fight task, before each owner's bone copy and the
// main draws; sub_82566430 runs before APPLY and its indirect calls are not traced), so the main draws see a
// DOA2U-costumed player's head rows moved to DOA2U's height (doa4_doa2u_neck.h).
// After a move APPLY calls the game's fill sub_823538E0 again (fix 4b A3) and leaves every register as it was; RESTORE's
// wrapper reads and writes none.
REX_HOOK_RAW(sub_82354DB0) {
  if (!doa4::doa2u::Active()) return __imp__sub_82354DB0(ctx, base);
  if (doa4::source_neck_apply_hook) doa4::source_neck_apply_hook(ctx, base);
  __imp__sub_82354DB0(ctx, base);
}

// RESTORE runs after the generated body of sub_824F4878 (the frame: after the draws, the effect pass and the worker
// join, before the next loop pass's np frame hook), putting the saved head rows back (plan P4 shape B).
REX_HOOK_RAW(sub_824F4878) {
  if (!doa4::doa2u::Active()) return __imp__sub_824F4878(ctx, base);
  __imp__sub_824F4878(ctx, base);
  if (doa4::source_neck_restore_hook) doa4::source_neck_restore_hook(ctx, base);
}

// DOA4 Online's own (DOA2U fix 5, select-box portraits; ruling P9; not the patch's): the select box draw sub_8252B020
// (called inside sub_824F4878, after APPLY and before RESTORE). BEFORE lowers the box camera of each panel whose DOA2U
// face APPLY decided to raise this frame. The put-back and the re-copy of the last drawn panel's camera (sub_8231D750,
// sub_8231DCD8) run inside the body, at the end of its panel loop (ruling P15): the bridge source_portrait_loop_end_hook,
// called first by the ONE hook on sub_82733A90, which lives in src/doa4_alpha_select_hooks.cpp (Alpha-152's; coupling
// named there too). AFTER, run by a scope guard when the wrapper exits normally, is the fallback: words still moved are
// put back without the re-copy (`late_restore`). A throw out of the extern "C" body may skip the guard under /EHsc
// (review N-2); the next BEFORE then puts the words back (`late_restore`). Every register is left as the body left it;
// no lock is held across it.
REX_HOOK_RAW(sub_8252B020) {
  if (!doa4::doa2u::Active()) return __imp__sub_8252B020(ctx, base);
  if (doa4::source_portrait_before_hook) doa4::source_portrait_before_hook(ctx, base);
  doa4::SourcePortraitScope portrait_after{ctx, base};
  __imp__sub_8252B020(ctx, base);
}

// DOA4 Online (DOA2U/DOA3 shadows & reflections): planar/glass reflection vertex shader (sub_82474818).
// Imported DOA2U/DOA3 submeshes carry shader type 2; native sub_82474818 accepts only 1, 12, 32 and otherwise binds
// NULL VS. For a registered DOA2U/DOA3 submesh of type 2, source_reflect_shader_hook builds a 64-byte stack proxy with
// +48 = 1 so __imp__sub_82474818 binds reflection VS 0x821C9C60 (*(0x831A62B4)) without mutating .tpr memory.
REX_HOOK_RAW(sub_82474818) {
  if (!doa4::doa2u::Active()) return __imp__sub_82474818(ctx, base);
  const uint32_t saved_r1 = ctx.r1.u32;
  const uint32_t proxy =
      doa4::source_reflect_shader_hook ? doa4::source_reflect_shader_hook(ctx, base, ctx.r3.u32) : 0;
  if (proxy) {
    ctx.r3.u64 = proxy;
    __imp__sub_82474818(ctx, base);
    ctx.r1.u64 = saved_r1;
    return;
  }
  __imp__sub_82474818(ctx, base);
}

// DOA4 Online (DOA2U/DOA3 shadows & reflections): fighter pass command stream dispatcher (sub_82354160).
// Redirects missing Set 2 (glass) / Set 3 (water) streams on DOA2U/DOA3 models, and guards Set 4 (shadow) against
// missing Section 4 (bas01/kas10/hel09/tin11) or legacy DOA3 buf[4] extruded stencil-volume prisms.
REX_HOOK_RAW(sub_82354160) {
  if (!doa4::doa2u::Active()) return __imp__sub_82354160(ctx, base);
  doa4::SourcePassStreamScope pass_stream{ctx, base, ctx.r4.u32, ctx.r5.u32};
  __imp__sub_82354160(ctx, base);
}

// ---- the mid-body copies ----------------------------------------------------------------------------------------

// Effect 12 (in its loop).
REX_HOOK_RAW(sub_82337CB0) {
  if (!doa4::doa2u::Active()) return __imp__sub_82337CB0(ctx, base);
  doa4::doa2u_copy::CopyOf_sub_82337CB0(ctx, base);
}

// fix 2b flicker: per-model swap lock, progress.md R12. DOA4 Online's own (not the patch's). sub_823391D0(r3 = first
// chain, r4 = count as s32, stride 112) saves each chain's +80..96, copies its alternate record (*(chain+100)) over them
// around a writer call and restores them; two passes for one model run on different pool threads. The wrapper holds
// the stripes of the chains' owners (+104) for the body, the count of the chains left on their alternate (the stuck
// check) and the host test's after-check probe (a timed-out guard stands down: the body runs unlocked), then releases
// them and Records (R13: no log I/O under the stripes). r3/r4 are read before the body; no register is written.
REX_HOOK_RAW(sub_823391D0) {
  const uint32_t first = ctx.r3.u32;
  const int32_t count = ctx.r4.s32;
  if (first < 0x10000u || count <= 0 || count > 256) return __imp__sub_823391D0(ctx, base);
  const bool enabled = swap_lock::Enabled();
  std::optional<swap_lock::Guard> guard;
  if (enabled) {
    uint16_t mask = 0;
    for (int32_t i = 0; i < count; ++i) {
      mask |= uint16_t(1u << swap_lock::StripeOf(REX_LOAD_U32(first + 112 * uint32_t(i) + 104)));
    }
    guard.emplace(swap_lock::StripeMask{mask}, swap_lock::kTimeout);
  }
  __imp__sub_823391D0(ctx, base);
  uint64_t stuck = 0, checked = 0;
  for (int32_t i = 0; i < count; ++i) {
    const uint32_t chain = first + 112 * uint32_t(i);
    const uint32_t alt = REX_LOAD_U32(chain + 100);
    if (alt == 0) continue;
    ++checked;
    stuck += swap_lock::StuckOnAlternate(alt, REX_LOAD_U32(chain + 80), REX_LOAD_U32(alt + 0)) ? 1 : 0;
  }
  swap_lock::RunAfterCheckProbe(stuck, checked);  // host test only (null in the game), still under the guard
  // The guard is released here, after the stuck check and the probe, before Record.
  const bool contended = enabled && guard->contended();
  const bool timed_out = enabled && !guard->locked();
  guard.reset();
  swap_lock::Record(contended, timed_out, stuck, checked);
}

// Source chain step, reset.
// fix 2b flicker: per-model swap lock, progress.md R12 (R13). The chain (r3)'s owner (+104) is read before the copy,
// which runs under the owner's stripe (the copy swaps the alternate record as sub_823391D0 does). The stripe is released
// after the copy, then RecordReset counts the call (also with the switch off). No stuck check, no Record.
REX_HOOK_RAW(sub_82338668) {
  if (ctx.r3.u32 < 0x10000u) {
    return doa4::doa2u::Active() ? doa4::doa2u_copy::CopyOf_sub_82338668(ctx, base) : __imp__sub_82338668(ctx, base);
  }
  const uint32_t owner = REX_LOAD_U32(ctx.r3.u32 + 104);
  const bool enabled = swap_lock::Enabled();
  std::optional<swap_lock::Guard> guard;
  if (enabled) guard.emplace(swap_lock::StripeMask{uint16_t(1u << swap_lock::StripeOf(owner))}, swap_lock::kTimeout);
  if (doa4::doa2u::Active()) {
    doa4::doa2u_copy::CopyOf_sub_82338668(ctx, base);
  } else {
    __imp__sub_82338668(ctx, base);
  }
  const bool contended = enabled && guard->contended();
  const bool timed_out = enabled && !guard->locked();
  guard.reset();
  swap_lock::RecordReset(contended, timed_out);
}

// Source chain step.
REX_HOOK_RAW(sub_82338C30) {
  if (!doa4::doa2u::Active()) return __imp__sub_82338C30(ctx, base);
  doa4::doa2u_copy::CopyOf_sub_82338C30(ctx, base);
}

// Grid terminals.
REX_HOOK_RAW(sub_8233B8B8) {
  if (!doa4::doa2u::Active()) return __imp__sub_8233B8B8(ctx, base);
  doa4::doa2u_copy::CopyOf_sub_8233B8B8(ctx, base);
}

// Accessory draws, kind 8, stages 0-2.
REX_HOOK_RAW(sub_82342408) {
  if (!doa4::doa2u::Active()) return __imp__sub_82342408(ctx, base);
  doa4::doa2u_copy::CopyOf_sub_82342408(ctx, base);
}

// Surface draw, after sub_8277EA38.
REX_HOOK_RAW(sub_82350598) {
  if (!doa4::doa2u::Active()) return __imp__sub_82350598(ctx, base);
  doa4::doa2u_copy::CopyOf_sub_82350598(ctx, base);
}

// Submit (captures only).
REX_HOOK_RAW(sub_82783700) {
  if (!doa4::doa2u::Active()) return __imp__sub_82783700(ctx, base);
  doa4::doa2u_copy::CopyOf_sub_82783700(ctx, base);
}

// ---- The select screen for DOA2U outfits (DOA2U phase 2 plan, Tasks 7 and 8; doa4_doa2u_select.h) ---------------------
// Five thin shells over doa4_doa2u_select's decisions. Inert without format 2 outfits of U > 1 or R > 1 in the tables
// (doa2u_select::AnyOutfits false: the registry is empty in a match process (except a DOA4_DOA2U_TEST_NP record/replay
// process, test builds only) and in a lobby without such outfits): the
// first statement runs the generated body alone. Not covered by a host test beyond linking (the runtime runner's
// stand-ins); the decisions are (tests/host/doa2u_select_host_test.cpp).

namespace {

namespace acc = doa4::acc;
namespace acc_ov = doa4::acc_overlay;
namespace acc_sel = doa4::acc_select;
namespace sel = doa4::doa2u_select;
namespace cf = doa4::costume_filter;

inline constexpr uint32_t kPreviewSlotBase = 0x831035D4u;
inline constexpr uint32_t kPreviewSlotStride = 8u;

struct PendingLevel3 {
  bool active = false;
  bool from_color_list = false;
  uint32_t context_r3 = 0;
  int variant = 0;
  int character = -1;
  int costume = -1;
  uint16_t base_tpr = 0;
  uint16_t base_cat = 0;
  int preview_slot = -1;
  acc::AccessorySelection last_preview_sel{};
};

std::array<PendingLevel3, sel::kPlayers> g_pending_l3{};
thread_local bool tls_force_acc_preview_reload = false;
thread_local bool tls_committing_acc_confirm = false;

struct ScopedBoolFlag {
  bool& target;
  bool prev;
  ScopedBoolFlag(bool& t, bool val) : target(t), prev(t) { target = val; }
  ~ScopedBoolFlag() { target = prev; }
};

uint16_t SelectBe16(const uint8_t* base, uint32_t address) {
  return uint16_t((uint32_t(base[address]) << 8) | uint32_t(base[address + 1]));
}

uint32_t SelectBe32(const uint8_t* base, uint32_t address) {
  return (uint32_t(base[address]) << 24) | (uint32_t(base[address + 1]) << 16) | (uint32_t(base[address + 2]) << 8) |
         uint32_t(base[address + 3]);
}

doa4::GuestBytes SelectGuest(uint8_t* base) {
  return doa4::GuestBytes{[base](uint32_t address) { return base[address]; }, {}};
}

int64_t NowSteadyMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

void QuerySelectPanelAndIdx(PPCContext& ctx, uint8_t* base, uint32_t s, uint8_t* out_panel, uint8_t* out_idx) {
  const PPCContext saved = ctx;
  ctx.r3.u64 = s;
  sub_825261B8(ctx, base);
  *out_panel = uint8_t(ctx.r3.u32 & 3u);
  if (out_idx != nullptr) {
    ctx.r3.u64 = s;
    sub_82526430(ctx, base);
    *out_idx = uint8_t(ctx.r3.u32 & 0xFFu);
  }
  ctx = saved;
}

int ResolvePreviewSlot(PPCContext& ctx, uint8_t* base, uint32_t s) {
  uint8_t panel = 0;
  QuerySelectPanelAndIdx(ctx, base, s, &panel, nullptr);
  return acc_sel::ResolvePreviewSlotFromTable(base + kPreviewSlotBase, panel);
}

int ResolveFighterSlot(PPCContext& ctx, uint8_t* base, uint32_t s) {
  uint8_t panel = 0;
  uint8_t idx = 0;
  QuerySelectPanelAndIdx(ctx, base, s, &panel, &idx);
  return acc_sel::ResolveMatchFighterSlot(panel, idx);
}

void ClearPlayerSlotsOnReset(PPCContext& ctx, uint8_t* base, uint32_t s, bool all_team_fighters) {
  uint8_t panel = 0;
  uint8_t idx = 0;
  QuerySelectPanelAndIdx(ctx, base, s, &panel, &idx);
  const uint32_t team = uint32_t(panel) & 1u;
  if (all_team_fighters) {
    for (const uint32_t team_panel : {team, 2u + team}) {
      const int preview_slot = acc_sel::ResolvePreviewSlotFromTable(base + kPreviewSlotBase, team_panel);
      if (preview_slot >= 0) {
        acc::SetPreviewSelection(preview_slot, 0, 0, 0, {});
      }
    }
    acc::SetMatchSelection(int(team), 0, 0, 0, {});
    acc::SetMatchSelection(int(2u + team), 0, 0, 0, {});
  } else {
    const int preview_slot = acc_sel::ResolvePreviewSlotFromTable(base + kPreviewSlotBase, panel);
    if (preview_slot >= 0) {
      acc::SetPreviewSelection(preview_slot, 0, 0, 0, {});
    }
    const int fighter_slot = acc_sel::ResolveMatchFighterSlot(panel, idx);
    if (fighter_slot >= 0) {
      acc::SetMatchSelection(fighter_slot, 0, 0, 0, {});
    }
  }
}

void PlaySelectSound(PPCContext& ctx, uint8_t* base, uint32_t id) {
  const PPCContext saved = ctx;
  const uint32_t gain_bits = SelectBe32(base, sel::kSoundGain);
  float gain = 0.0f;
  std::memcpy(&gain, &gain_bits, sizeof gain);
  ctx.r3.u64 = id;
  ctx.f1.f64 = double(gain);
  sub_82543010(ctx, base);
  ctx = saved;
}

void TriggerPreviewReload(PPCContext& ctx, uint8_t* base, uint32_t s, uint32_t pose_flag, bool force_reload) {
  const PPCContext saved = ctx;
  ScopedBoolFlag force_guard(tls_force_acc_preview_reload, force_reload);
  ctx.r3.u64 = s;
  ctx.r4.u64 = pose_flag;
  sub_82526CF0(ctx, base);
  ctx = saved;
}

int ReadPadRepeatDir(PPCContext& ctx, uint8_t* base, uint32_t s, bool horizontal) {
  const PPCContext saved = ctx;
  ctx.r3.u64 = SelectBe32(base, s + sel::kPadPointerOffset);
  if (horizontal) {
    sub_825372E0(ctx, base);
  } else {
    sub_82537270(ctx, base);
  }
  const int step = int(ctx.r3.s8);
  ctx = saved;
  return step;
}

bool IsLocalDoax2Suit(int character, int costume, const sel::Dims* dims) {
  if (character < 0 || character >= int(doa4::costumes::kCharCount) || costume < 0) return false;
  if (cf::LiveCatalog().OwnerOf(character, uint32_t(costume)) == cf::Category::kDoax2) return true;
  return dims != nullptr && dims->mirror_variants;
}

bool ResolveBaseTprCat(uint8_t* base, int character, int costume, int variant, uint16_t* out_tpr,
                       uint16_t* out_cat) {
  const std::optional<int> model = sel::ModelForVariant(SelectGuest(base), character, costume, variant);
  if (!model || *model < 0) return false;
  const uint32_t records = SelectBe32(base, doa4::costumes::kModelTable + 8u * uint32_t(character) + 4u);
  if (records == 0u) return false;
  const uint32_t rec_ea = records + 8u * uint32_t(*model);
  const uint16_t tpr = SelectBe16(base, rec_ea);
  const uint16_t cat = SelectBe16(base, rec_ea + 2u);
  if (tpr == 0u || cat == 0u) return false;
  *out_tpr = tpr;
  *out_cat = cat;
  return true;
}

void ResetAllOnlineRoomAccessoryState() {
  for (int p = 0; p < sel::kPlayers; ++p) {
    g_pending_l3[size_t(p)] = {};
  }
  acc_sel::ClearAllPlayers(acc_sel::LivePlayers());
  acc_ov::ClearAllPanels();
  acc::ClearAllSelections();
}

bool TryEnterLevel3(PPCContext& ctx, uint8_t* base, uint32_t s, int player, uint32_t context_r3, int character,
                    int costume, int variant, const sel::Dims* dims, bool from_color_list) {
  if (player < 0 || player >= sel::kPlayers) return false;
  const bool room_blocked = doa4_rpo_acc_blocked();
  if (room_blocked) {
    ResetAllOnlineRoomAccessoryState();
  }
  if (!acc_sel::ShouldOpenAccessories(IsLocalDoax2Suit(character, costume, dims), acc::RuntimeActive(),
                                      room_blocked)) {
    return false;
  }
  uint16_t base_tpr = 0;
  uint16_t base_cat = 0;
  if (!ResolveBaseTprCat(base, character, costume, variant, &base_tpr, &base_cat)) return false;

  const int preview_slot = ResolvePreviewSlot(ctx, base, s);
  PendingLevel3& pending = g_pending_l3[size_t(player)];
  pending = PendingLevel3{};
  pending.active = true;
  pending.from_color_list = from_color_list;
  pending.context_r3 = context_r3;
  pending.variant = variant;
  pending.character = character;
  pending.costume = costume;
  pending.base_tpr = base_tpr;
  pending.base_cat = base_cat;
  pending.preview_slot = preview_slot;
  pending.last_preview_sel = {};

  if (preview_slot >= 0) {
    acc::SetPreviewSelection(preview_slot, uint8_t(character), base_tpr, base_cat, {});
  }
  acc_sel::OpenLevel3(acc_sel::LivePlayers()[size_t(player)], from_color_list);
  return true;
}

void ApplyPreviewSelection(PendingLevel3& pending, PPCContext& ctx, uint8_t* base, uint32_t s,
                           const acc::AccessorySelection& next_sel) {
  if (pending.preview_slot < 0 || next_sel == pending.last_preview_sel) return;
  acc::SetPreviewSelection(pending.preview_slot, uint8_t(pending.character), pending.base_tpr, pending.base_cat,
                           next_sel);
  TriggerPreviewReload(ctx, base, s, 0u, /*force_reload=*/true);
  pending.last_preview_sel = next_sel;
}

void StepOpenLevel3(PPCContext& ctx, uint8_t* base, uint32_t s, int player) {
  if (player < 0 || player >= sel::kPlayers) return;
  if (!acc::RuntimeActive() || doa4_rpo_acc_blocked()) {
    acc_sel::ResetPlayer(acc_sel::LivePlayers(), player);
    acc_ov::ClearPanel(player);
    g_pending_l3[size_t(player)] = {};
    return;
  }

  const int vert = ReadPadRepeatDir(ctx, base, s, /*horizontal=*/false);
  const int horiz = ReadPadRepeatDir(ctx, base, s, /*horizontal=*/true);
  const uint32_t pad = base[SelectBe32(base, s + sel::kPadPointerOffset)];
  const uint32_t pressed = SelectBe32(base, sel::kPadRecords + sel::kPadStride * pad + sel::kPressedOffset);
  const int64_t now_ms = NowSteadyMs();

  acc_sel::AccPlayerState& acc_st = acc_sel::LivePlayers()[size_t(player)];
  PendingLevel3& pending = g_pending_l3[size_t(player)];
  const acc_sel::StepResult sr = acc_sel::StepLevel3(acc_st, vert, horiz, pressed, now_ms);

  if (sr.play_move) PlaySelectSound(ctx, base, sel::kMoveSound);
  if (sr.play_confirm) PlaySelectSound(ctx, base, sel::kConfirmSound);
  if (sr.play_close) PlaySelectSound(ctx, base, sel::kCloseSound);

  if (sr.action == acc_sel::Action::kBackToColor || sr.action == acc_sel::Action::kBackToCostume) {
    acc_ov::ClearPanel(player);
    ApplyPreviewSelection(pending, ctx, base, s, {});
    pending = {};
    return;
  }

  if (sr.action == acc_sel::Action::kConfirm) {
    acc_ov::ClearPanel(player);
    const uint32_t commit_ctx_r3 = pending.context_r3;
    const int commit_variant = pending.variant;
    const bool need_preview_reload = (sr.selection != pending.last_preview_sel);
    if (pending.preview_slot >= 0) {
      acc::SetPreviewSelection(pending.preview_slot, uint8_t(pending.character), pending.base_tpr, pending.base_cat,
                               sr.selection);
    }
    const int fighter_slot = ResolveFighterSlot(ctx, base, s);
    if (fighter_slot >= 0) {
      acc::SetMatchSelection(fighter_slot, uint8_t(pending.character), pending.base_tpr, pending.base_cat,
                             sr.selection);
    }
    pending = {};

    const uint64_t saved_lr = ctx.lr;
    ctx.r3.u64 = commit_ctx_r3;
    ctx.r4.u64 = s;
    ctx.r5.u64 = uint64_t(int64_t(commit_variant));
    {
      ScopedBoolFlag commit_guard(tls_committing_acc_confirm, true);
      ScopedBoolFlag reload_guard(tls_force_acc_preview_reload, need_preview_reload);
      sub_82525848(ctx, base);
    }
    ctx.lr = saved_lr;
    return;
  }

  if (sr.trigger_preview_now) {
    ApplyPreviewSelection(pending, ctx, base, s, sr.selection);
    return;
  }

  acc::AccessorySelection debounced{};
  if (acc_sel::PollPreviewDue(acc_st, now_ms, &debounced)) {
    ApplyPreviewSelection(pending, ctx, base, s, debounced);
  }
}

// The costume under select struct `s`'s cursor and its Dims (nullopt for a character outside 0..24: 254/255 = random).
struct Cursor {
  int costume = 0;
  std::optional<sel::Dims> dims;
  int character = -1;
};
Cursor CursorOf(uint8_t* base, uint32_t s, int player) {
  const uint32_t character = base[s + sel::kCharacterOffset];
  if (character >= doa4::costumes::kCharCount) return {};
  const int costume = base[s + sel::kCursorCostumeOffset + character];
  if (doa4_random_costume_is_cursor(base, s, int(character), costume)) {
    return {costume, std::nullopt, int(character)};
  }
  return {costume, sel::DimsForPlayer(SelectGuest(base), player, int(character), costume), int(character)};
}

}  // namespace

// sub_8252BC40(r3 = pose_flag, r4 = panel, r5 = character, r6 = model): preview loader skip guard.
// Clears settled preview[5] == 2 when an accessory change requests a reload on the same (char, model).
REX_HOOK_RAW(sub_8252BC40) {
  if (tls_force_acc_preview_reload) {
    const uint32_t panel = ctx.r4.u32;
    if (panel < 4u) {
      const uint32_t preview_ea = kPreviewSlotBase + panel * kPreviewSlotStride;
      if (base[preview_ea + 6u] == 0u && base[preview_ea + 5u] == 2u) {
        DOA4_RB_ANNOUNCE(base + preview_ea + 5u, 1);
        base[preview_ea + 5u] = 0u;
      }
    }
  }
  __imp__sub_8252BC40(ctx, base);
}

// sub_82525200(r4 = context, r5 = select struct): the costume grid's input, state 2 of each of the four structs. While that
// player's second list is open the generated body is not called (OnOpenList drives the list); a confirm on an outfit with
// R > 1 (and no direction step in that frame, the original's order) opens the list, plays the confirm sound and redraws
// the preview instead of committing (sub_82526CF0(struct, 0) as the cursor branch, .19:35794-35800).
REX_HOOK_RAW(sub_82525200) {
  const bool doa2u_active = sel::AnyOutfitsOrRemote();
  const bool filter_active = cf::AnyFilteredCharacters();
  const bool room_blocked = doa4_rpo_acc_blocked();
  if (room_blocked) {
    ResetAllOnlineRoomAccessoryState();
  }
  const bool acc_active = !room_blocked && acc::RuntimeActive();
  if (!doa2u_active && !filter_active && !acc_active) return __imp__sub_82525200(ctx, base);
  const uint32_t s = ctx.r5.u32;
  const int player = sel::PlayerIndex(s);
  const uint64_t r3 = ctx.r3.u64, r4 = ctx.r4.u64, r5 = ctx.r5.u64;

  // Level 3 DOAX2 accessory picker owns all pad input for that player while open.
  if (player >= 0 && acc_sel::LivePlayers()[size_t(player)].open) {
    StepOpenLevel3(ctx, base, s, player);
    return;
  }

  // Costume Set Filter (Left/Right set switching + Up/Down filtered navigation) when the DOA2U 2nd list is closed.
  if (filter_active && player >= 0 && !sel::LivePlayers()[size_t(player)].open &&
      !acc_sel::LivePlayers()[size_t(player)].open && doa4_costume_filter_slot_allowed(base, player)) {
    const uint32_t character = base[s + sel::kCharacterOffset];
    if (character < doa4::costumes::kCharCount) {
      cf::SyncCharacter(cf::LivePlayers(), player, int(character));
      const uint32_t unfiltered_list_count = doa4_costume_filter_list_count(base, s, int(character));
      const bool random_enabled = doa4_costume_filter_random_enabled();
      const uint32_t actual_count =
          random_enabled ? doa4::random_costume_slot::ActualCountFromList(unfiltered_list_count)
                         : unfiltered_list_count;
      const cf::Catalog& catalog = cf::LiveCatalog();
      if (catalog.HasMultipleCategories(int(character), actual_count)) {
        const uint64_t saved_lr = ctx.lr;
        const uint64_t saved_r31 = ctx.r31.u64;
        const auto restore_regs = [&] {
          ctx.r3.u64 = r3;
          ctx.r4.u64 = r4;
          ctx.r5.u64 = r5;
          ctx.r31.u64 = saved_r31;
          ctx.lr = saved_lr;
        };
        const auto is_dup = [&](uint8_t candidate) -> bool {
          ctx.r3.u64 = s;
          ctx.r4.u64 = candidate;
          sub_825267D0(ctx, base);
          const bool dup = ctx.r3.u32 != 0;
          restore_regs();
          return dup;
        };
        const auto sync_team_preview_slot = [&](uint32_t new_real) {
          // Match sub_825265E0's tail: keep the team preview/roster table synced via sub_82521230.
          ctx.r3.u64 = s;
          sub_825261B8(ctx, base);
          const uint32_t team = ctx.r3.u32 & 1u;
          ctx.r3.u64 = s;
          sub_82526430(ctx, base);
          const uint32_t idx = ctx.r3.u32;
          ctx.r3.u64 = character;
          ctx.r4.u64 = new_real;
          ctx.r5.u64 = 0;
          ctx.r31.u64 = s;
          ctx.lr = 0x825267ACu;  // sub_825265E0's lookup call site (handles RANDOM preview & online remote gate)
          sub_82526B78(ctx, base);
          const uint32_t model = ctx.r3.u32;
          ctx.r3.u64 = team;
          ctx.r4.u64 = idx;
          ctx.r5.u64 = character;
          ctx.r6.u64 = model;
          sub_82521230(ctx, base);
          restore_regs();
        };
        const auto apply_costume_and_preview = [&](uint32_t new_real, bool play_sound) {
          cf::WriteSelectStructCostume(base + s, int(character), new_real, /*reset_timer=*/play_sound);
          sync_team_preview_slot(new_real);
          if (play_sound) {
            const uint32_t gain_bits = SelectBe32(base, sel::kSoundGain);
            float gain = 0.0f;
            std::memcpy(&gain, &gain_bits, sizeof gain);
            ctx.r3.u64 = sel::kMoveSound;
            ctx.f1.f64 = double(gain);
            sub_82543010(ctx, base);
          }
          ctx.r3.u64 = s;
          ctx.r4.u64 = 0;
          sub_82526CF0(ctx, base);
          restore_regs();
        };

        // 0) Invariant guard: while on a filtered set, ensure the guest cursor belongs to that set (or is RANDOM).
        //    Protects against out-of-band cursor mutations (e.g., sub_825265E0 duplicate-bumping across a set
        //    boundary in state 1) so the drawn filtered row and committed guest costume can never disagree.
        {
          cf::PlayerState& ps = cf::LivePlayers()[size_t(player)];
          if (ps.category != cf::Category::kAll) {
            const uint32_t cur_real = base[s + sel::kCursorCostumeOffset + character];
            if (!catalog.CursorBelongsToCategory(int(character), actual_count, unfiltered_list_count, ps.category,
                                                 random_enabled, cur_real)) {
              const uint32_t repaired = catalog.LandingCostumeForCategory(
                  int(character), actual_count, unfiltered_list_count, ps.category, random_enabled, cur_real, is_dup,
                  ps.saved_cursor[size_t(ps.category)]);
              ps.saved_cursor[size_t(ps.category)] = repaired;
              apply_costume_and_preview(repaired, /*play_sound=*/false);
            }
          }
        }

        // 1) Left / Right cycles costume sets (sub_825372E0: -1 Left, +1 Right, 0 none).
        ctx.r3.u64 = SelectBe32(base, s + sel::kPadPointerOffset);
        sub_825372E0(ctx, base);
        const int horiz = int(ctx.r3.s8);
        restore_regs();
        if (horiz != 0) {
          cf::PlayerState& ps = cf::LivePlayers()[size_t(player)];
          const cf::Category next_cat = catalog.StepCategory(int(character), actual_count, ps.category, horiz);
          if (next_cat != ps.category) {
            const uint32_t cur_real = base[s + sel::kCursorCostumeOffset + character];
            ps.saved_cursor[size_t(ps.category)] = cur_real;
            ps.category = next_cat;
            const uint32_t new_real = catalog.LandingCostumeForCategory(
                int(character), actual_count, unfiltered_list_count, next_cat, random_enabled, cur_real, is_dup,
                ps.saved_cursor[size_t(next_cat)]);
            ps.saved_cursor[size_t(next_cat)] = new_real;
            apply_costume_and_preview(new_real, /*play_sound=*/true);
            return;
          }
        }

        // 2) While on a filtered set (not ALL), Up / Down navigates strictly within that set + its RANDOM slot.
        cf::PlayerState& ps = cf::LivePlayers()[size_t(player)];
        const cf::Category active_cat = ps.category;
        if (active_cat != cf::Category::kAll) {
          ctx.r3.u64 = SelectBe32(base, s + sel::kPadPointerOffset);
          sub_82537270(ctx, base);
          const int vert = int(ctx.r3.s8);
          restore_regs();
          if (vert != 0) {
            const uint32_t cur_real = base[s + sel::kCursorCostumeOffset + character];
            const uint32_t new_real = catalog.StepFilteredCostume(
                int(character), actual_count, unfiltered_list_count, active_cat, random_enabled, cur_real, vert,
                is_dup);
            ps.saved_cursor[size_t(active_cat)] = new_real;
            apply_costume_and_preview(new_real, /*play_sound=*/true);
            return;
          }
        }
      } else {
        cf::LivePlayers()[size_t(player)].category = cf::Category::kAll;
      }
    } else {
      cf::ResetPlayer(cf::LivePlayers(), player);
    }
  }

  if (!doa2u_active) return __imp__sub_82525200(ctx, base);
  sel::SelectFrame frame;
  frame.player = player;
  std::optional<sel::Dims> cursor_dims;
  if (frame.player >= 0 && !sel::LivePlayers()[size_t(frame.player)].open) {
    const Cursor cursor = CursorOf(base, s, frame.player);
    frame.costume = cursor.costume;
    cursor_dims = cursor.dims;
    frame.dims = cursor_dims ? &*cursor_dims : nullptr;
    if (frame.dims != nullptr && frame.dims->rows > 1) {
      const uint32_t pad = base[SelectBe32(base, s + sel::kPadPointerOffset)];
      frame.pressed = SelectBe32(base, sel::kPadRecords + sel::kPadStride * pad + sel::kPressedOffset);
      if (frame.dims->mirror_variants) {
        frame.taken_rows = doa4_taken_mirror_rows(base, s, cursor.character, frame.costume, frame.dims->underwear,
                                                  frame.dims->rows);
      }
    }
  }
  const sel::SelectStep result = sel::OnSelect(
      sel::LivePlayers(), frame,
      [&] {  // sub_82537270(word at struct+24): non-zero = a direction step (writes only its own stack frame)
        const uint64_t saved_lr = ctx.lr;
        ctx.r3.u64 = SelectBe32(base, s + sel::kPadPointerOffset);
        sub_82537270(ctx, base);
        const bool step = ctx.r3.s8 != 0;
        ctx.r3.u64 = r3;
        ctx.r4.u64 = r4;
        ctx.r5.u64 = r5;
        ctx.lr = saved_lr;
        return step;
      },
      [&] { __imp__sub_82525200(ctx, base); },
      [&] {  // the confirm sound (sub_82543010(60, gain), .19:35863-35873) and the preview
        const uint64_t saved_lr = ctx.lr;
        const uint32_t gain_bits = SelectBe32(base, sel::kSoundGain);
        float gain = 0;
        std::memcpy(&gain, &gain_bits, sizeof gain);
        ctx.r3.u64 = sel::kConfirmSound;
        ctx.f1.f64 = double(gain);
        sub_82543010(ctx, base);
        ctx.r3.u64 = s;
        ctx.r4.u64 = 0;
        sub_82526CF0(ctx, base);
        ctx.lr = saved_lr;
      });
  if (result != sel::SelectStep::kConsumed) return;
  // The open list's frame (Task 8, OnOpenList): the pressed word, the Dims of the costume the list was opened on
  // (Player.costume, the field the drawer and the preview also read, so one field decides R in all three) and the
  // direction step, read first as the original reads it.
  const int opened_costume = sel::LivePlayers()[size_t(frame.player)].costume;
  const uint32_t character = base[s + sel::kCharacterOffset];
  const std::optional<sel::Dims> opened_dims =
      character < doa4::costumes::kCharCount
          ? sel::DimsForPlayer(SelectGuest(base), frame.player, int(character), opened_costume)
          : std::nullopt;
  const uint32_t pad = base[SelectBe32(base, s + sel::kPadPointerOffset)];
  const uint32_t pressed = SelectBe32(base, sel::kPadRecords + sel::kPadStride * pad + sel::kPressedOffset);
  const uint64_t saved_lr = ctx.lr;
  ctx.r3.u64 = SelectBe32(base, s + sel::kPadPointerOffset);
  sub_82537270(ctx, base);  // -1 up, +1 down, 0 none (recon item 1)
  const int step = ctx.r3.s32;
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
  ctx.lr = saved_lr;
  const uint32_t opened_taken =
      (opened_dims && opened_dims->mirror_variants && opened_dims->rows > 1 && character < doa4::costumes::kCharCount)
          ? doa4_taken_mirror_rows(base, s, int(character), opened_costume, opened_dims->underwear, opened_dims->rows)
          : 0u;
  sel::OnOpenList(
      sel::LivePlayers()[size_t(frame.player)], step, pressed, opened_dims ? &*opened_dims : nullptr,
      [&](uint32_t id) {  // sub_82543010(id, gain 1.0), as the original's sounds
        const uint32_t gain_bits = SelectBe32(base, sel::kSoundGain);
        float gain = 0;
        std::memcpy(&gain, &gain_bits, sizeof gain);
        ctx.r3.u64 = id;
        ctx.f1.f64 = double(gain);
        sub_82543010(ctx, base);
        ctx.lr = saved_lr;
      },
      [&] {  // sub_82526CF0(struct, 0): the preview (the lookup hook shows Fold(cursor, u, U) while open, else 0)
        ctx.r3.u64 = s;
        ctx.r4.u64 = 0;
        sub_82526CF0(ctx, base);
        ctx.lr = saved_lr;
      },
      [&](int variant) {  // sub_82525848(context at entry, struct, variant); lr left as the hook's entry lr (no site)
        if (!doa4_rpo_acc_blocked() && character < doa4::costumes::kCharCount &&
            doa4_costume_filter_slot_allowed(base, frame.player) &&
            TryEnterLevel3(ctx, base, s, frame.player, uint32_t(r4), int(character), opened_costume, variant,
                           opened_dims ? &*opened_dims : nullptr, /*from_color_list=*/true)) {
          return;
        }
        ctx.r3.u64 = r4;
        ctx.r4.u64 = s;
        ctx.r5.u64 = uint64_t(int64_t(variant));
        sub_82525848(ctx, base);
        ctx.lr = saved_lr;
      },
      opened_taken);
}

// sub_825249A0(r4 = select struct): the select screen's start (Task 8, ruling Q8.3): that player's list state is reset.
// A second, partial reset only: sub_82521478 skips this loop on offline re-entries of other kinds (r15 = 0,
// .19:~27040-27060). The guarantee is sub_82524D78's reset below (state 1 is the only way into state 2).
REX_HOOK_RAW(sub_825249A0) {
  const bool room_blocked = doa4_rpo_acc_blocked();
  if (room_blocked) {
    ResetAllOnlineRoomAccessoryState();
  }
  const bool acc_active = !room_blocked && acc::RuntimeActive();
  if (!sel::AnyOutfitsOrRemote() && !cf::AnyFilteredCharacters() && !acc_active) return __imp__sub_825249A0(ctx, base);
  const uint32_t s = ctx.r4.u32;
  const int player = sel::PlayerIndex(s);
  sel::ResetPlayer(sel::LivePlayers(), player);
  cf::ResetPlayer(cf::LivePlayers(), player);
  cf::HideOverlayBadge(player);
  acc_sel::ResetPlayer(acc_sel::LivePlayers(), player);
  acc_ov::ClearPanel(player);
  if (player >= 0 && player < sel::kPlayers) g_pending_l3[size_t(player)] = {};
  __imp__sub_825249A0(ctx, base);
  if (acc_active && player >= 0) {
    ClearPlayerSlotsOnReset(ctx, base, s, /*all_team_fighters=*/true);
  }
}

// sub_82524D78(r4 = context, r5 = select struct): state 1, character select (Task 8, ruling Q8.3): B, un-ready and the
// tag partner's pick come back here, so that player's open 2nd list is reset and the filter badge hides.
// Keep cf::LivePlayers() across state 1 so pressing B -> A on the same character restores the last costume set & cursor;
// sub_825249A0 resets on fresh select screen entry and SyncCharacter resets when picking a different character.
REX_HOOK_RAW(sub_82524D78) {
  const bool room_blocked = doa4_rpo_acc_blocked();
  if (room_blocked) {
    ResetAllOnlineRoomAccessoryState();
  }
  const bool acc_active = !room_blocked && acc::RuntimeActive();
  if (!sel::AnyOutfitsOrRemote() && !cf::AnyFilteredCharacters() && !acc_active) return __imp__sub_82524D78(ctx, base);
  const uint32_t s = ctx.r5.u32;
  const int player = sel::PlayerIndex(s);
  sel::ResetPlayer(sel::LivePlayers(), player);
  cf::HideOverlayBadge(player);
  acc_sel::ResetPlayer(acc_sel::LivePlayers(), player);
  acc_ov::ClearPanel(player);
  if (player >= 0 && player < sel::kPlayers) g_pending_l3[size_t(player)] = {};
  __imp__sub_82524D78(ctx, base);
  if (acc_active && player >= 0) {
    ClearPlayerSlotsOnReset(ctx, base, s, /*all_team_fighters=*/false);
  }
}

// sub_82525848(r3 = context, r4 = select struct, r5 = variant): the commit. Clears that player's open list on every
// call; at the nine confirm sites of sub_82525200, an outfit with R = 1 gets Fold(0, u, U) for r5 (ConfirmVariant).
// It also records the cursor costume and the variant committed, which the box shows afterwards (looks ruling LK9: the
// body's own sub_82526CF0(struct, 1) call, the fight pose, comes after `open` is cleared). First of all, on every path,
// the DOA ONLINE rooms' log line (doa4_rpo_commit_line), which changes nothing.
REX_HOOK_RAW(sub_82525848) {
  const uint32_t s = ctx.r4.u32;
  const int player = sel::PlayerIndex(s);
  const uint32_t lr = uint32_t(ctx.lr);
  const int orig_r5 = int(ctx.r5.s32);
  const uint32_t context_r3 = ctx.r3.u32;
  const bool room_blocked = doa4_rpo_acc_blocked();
  if (room_blocked) {
    ResetAllOnlineRoomAccessoryState();
  }
  const bool acc_active = !room_blocked && acc::RuntimeActive();
  if (!tls_committing_acc_confirm && acc_active && player >= 0 && sel::IsConfirmSite(lr) &&
      !sel::LivePlayers()[size_t(player)].open && !acc_sel::LivePlayers()[size_t(player)].open &&
      doa4_costume_filter_slot_allowed(base, player)) {
    const uint32_t c = base[s + sel::kCharacterOffset];
    if (c < doa4::costumes::kCharCount) {
      const int costume = base[s + sel::kCursorCostumeOffset + c];
      if (!doa4_random_costume_is_cursor(base, s, int(c), costume)) {
        const std::optional<sel::Dims> dims = sel::DimsForPlayer(SelectGuest(base), player, int(c), costume);
        const int effective_variant = sel::ConfirmVariant(lr, orig_r5, dims ? &*dims : nullptr).value_or(orig_r5);
        if (TryEnterLevel3(ctx, base, s, player, context_r3, int(c), costume, effective_variant,
                           dims ? &*dims : nullptr, /*from_color_list=*/false)) {
          return;
        }
      }
    }
  }
  bool force_clear_preview = false;
  if (!tls_committing_acc_confirm && player >= 0 && player < sel::kPlayers) {
    const PendingLevel3& pending = g_pending_l3[size_t(player)];
    force_clear_preview = acc_active && pending.active && pending.last_preview_sel != acc::AccessorySelection{};
    acc_sel::ResetPlayer(acc_sel::LivePlayers(), player);
    g_pending_l3[size_t(player)] = {};
    if (acc_active) {
      ClearPlayerSlotsOnReset(ctx, base, s, /*all_team_fighters=*/false);
    }
  }
  doa4_rpo_commit_line(base, player);
  if (player >= 0) {
    cf::HideOverlayBadge(player);
    acc_ov::ClearPanel(player);
  }
  int character = -1, costume = -1;
  if (player >= 0) {
    if (sel::AnyOutfitsOrRemote()) {
      const Cursor cursor = CursorOf(base, s, player);
      character = cursor.character;
      costume = cursor.costume;
      const std::optional<int> variant =
          sel::CommitDecision(sel::LivePlayers(), player, lr, orig_r5,
                              cursor.dims ? &*cursor.dims : nullptr, cursor.character, cursor.costume);
      if (variant) ctx.r5.u64 = uint64_t(*variant);
    } else {
      const uint32_t c = base[s + sel::kCharacterOffset];
      if (c < doa4::costumes::kCharCount) {
        character = int(c);
        costume = int(base[s + sel::kCursorCostumeOffset + c]);
      }
    }
  }
  ScopedBoolFlag clear_reload_guard(tls_force_acc_preview_reload,
                                    tls_force_acc_preview_reload || force_clear_preview);
  uint8_t rand_team = 0xFF, rand_idx = 0xFF, rand_button = 0, rand_list_count = 0;
  bool rand_mode3 = false;
  if (player >= 0 && doa4_random_costume_prepare_commit(ctx, base, s, player, character, costume, lr, orig_r5,
                                                        &rand_team, &rand_idx, &rand_button, &rand_list_count,
                                                        &rand_mode3)) {
    __imp__sub_82525848(ctx, base);
    doa4_random_costume_finish_commit(base, s, character, rand_team, rand_idx, rand_button, rand_list_count,
                                      rand_mode3);
    return;
  }
  uint8_t team = 0, idx = 0;
  const int final_variant = int(ctx.r5.s32);
  const bool preserve = player >= 0 && doa4_rpo_remote_commit_slot(ctx, base, s, player, &team, &idx);
  __imp__sub_82525848(ctx, base);
  if (preserve) {
    doa4_rpo_preserve_remote_variant(base, player, character, costume, team, idx, final_variant);
  }
}

// sub_82526B78(r3 = charId, r4 = costume, r5 = variant): the costume lookup. Only at sub_82526CF0's call (lr
// kPreviewLookup; that function keeps the struct in r30): while that player's list is open the preview shows
// Fold(cursor, u, U); once closed after a commit of that costume, the committed variant (PreviewSubstitute). Every other
// caller passes through. This is the DOA2U half of the ONE hook on the lookup, which lives in doa4_suits_hooks.cpp
// (a guest function takes one hook; the real online costume gate's half acts on the answer there): it only sets the
// call's r5 before that hook runs the original, and never calls the original itself.
// C linkage: doa4_suits_hooks.cpp declares it inside its extern "C" block.
extern "C" void doa4_doa2u_preview_lookup_args(PPCContext& ctx, uint8_t* base) {
  if (!sel::AnyOutfitsOrRemote() || uint32_t(ctx.lr) != sel::kPreviewLookup) return;
  const uint32_t s = ctx.r30.u32;
  const int player = sel::PlayerIndex(s);
  if (player < 0) return;
  const int character = int(ctx.r3.u32 & 0xFF), costume = int(ctx.r4.u32 & 0xFF);
  const std::optional<sel::Dims> dims = sel::DimsForPlayer(SelectGuest(base), player, character, costume);
  const uint32_t taken =
      (dims && dims->mirror_variants && dims->rows > 1)
          ? doa4_taken_mirror_rows(base, s, character, costume, dims->underwear, dims->rows)
          : 0u;
  const std::optional<int> variant = sel::PreviewSubstitute(uint32_t(ctx.lr), &sel::LivePlayers()[size_t(player)],
                                                            character, costume, dims ? &*dims : nullptr, taken);
  if (variant) {
    ctx.r5.u64 = uint64_t(*variant);
  } else if (player >= 0 && player < sel::kPlayers) {
    const PendingLevel3& pending = g_pending_l3[size_t(player)];
    if (const std::optional<int> l3_var = acc_sel::PendingLevel3PreviewVariant(
            doa4_rpo_acc_blocked(), pending.active, pending.from_color_list, pending.character, pending.costume,
            pending.variant, character, costume)) {
      ctx.r5.u64 = uint64_t(*l3_var);
    }
  }
}
