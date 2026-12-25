// Match-wait plan Task 5: the game-facing half of the frame-top wait in DOA ONLINE room matches, and (Task 8a) of the
// take of arrived inputs before the match step. The rules are rpo_match.h's (pure, host-tested by
// tests/host/rpo_match_host_test.cpp); this file only reads the game's words, the cvars and the carrier, runs the game's
// receive for the take, and logs. It is compiled by the game build only (no host runner).
//
// - REX_HOOK_RAW(sub_8242F6E0), the game's match step: counts lockstep ticks and stalls and marks the frame's scope
//   (which caller ran the step: ctx.lr == kMwFightCaller is the fight handler's call, MW-12; any other is a select scene).
//   Beside them, by the pass's StepClass: the ticks it advanced (t0..t2) and the stalls (s0..s2). This hook writes
//   nothing to guest memory and calls the original exactly once. Outside a room it only calls the original.
// - OnFrameTop (rpo_match_hooks.h), every frame on the frame step's thread: when the other fighter's input for the next
//   tick T = tick + 1 has not arrived, waits for it up to rpo_match_wait_ms (rpo_match.h WaitForOthers). The wait
//   changes only WHEN the frame runs, and alone it does not help this frame's step: in one pass the step runs BEFORE the game's
//   socket read (the slots, generated/default/dead_or_alive_4_recomp.17.cpp:71831; the read sub_82449EA8, :72029), so an
//   input that came during the wait is still only in the carrier's ring when the step looks.
//   In a room it also repeats the lead's end notice while a match end waits for its end acks (Task 8b, ruling MW-26;
//   rpo_match.h EndResend, live::ResendEnd): its own sends, no guest memory written.
// - REX_HOOK_RAW(sub_824F31E8), the scheduler that runs the slots, one call a pass (Task 8a; rulings MW-24, MW-25): in a
//   room, reads the match table once, classes the pass (ClassifyStep) and, when only the arrival table has the other's
//   input for T (ShouldTake), hands the game the inputs of the current match that are in the ring, through the game's
//   own recvfrom thunk and datagram handler (MwTake). Then it calls the original exactly once, with ctx as on entry.
//   Its guest writes: its own stack frame below r1 and whatever the game's receive writes; after the take it re-reads
//   nothing. It does not depend on the give-up state (that bounds waiting) and never takes with rpo_match_wait_ms 0.
//
// Threads (D11): which host thread runs the step is not established (guest fibers share host threads), so no
// thread_local here; what the hooks write and read, and OnFrameTop reads or writes, is an atomic, or the scope latch
// under g_latch_mu (held only around the latch's own calls, never across a call into the game, the carrier, rpo_live or
// a log). The step hook never calls rpo_live or the carrier; the scheduler hook does (MatchCarrier, the carrier's
// InputArrived, and through the game's receive GamePort().Recv under a live::InputsOnly). It runs on the thread of the
// frame step, in the same loop body, so the game's normal read is on that thread too. Both hooks read g_in_room, which
// OnFrameTop stores every frame before the scheduler of the same pass runs (the frame loop calls sub_824F4498, whose
// hook runs rp_live.cpp OnFrame, then sub_824F4878, which calls sub_824F31E8), so the first step after a join is
// counted; only a step in the pass in which the join itself happens is not: accepted. OnFrameTop also stores the
// published match box (match-box plan Task 1) through PublishBox: a value under its own mutex (rpo_match.cpp, held for
// the copy only) that any thread copies (the app's UI thread, PublishedBox, match-box plan Task 2).
//
// Logs (MW-14): "[doa4][RPO] " lines through REXLOG_INFO into game.log only (never rpo.log): the role line once per
// match id when state first reads 3, the give-up line, and the meter line once a second while state 3 was read. The
// guard lines (Task 7; in or out of a room): "match-guard on" once per process, when Recv first judged a datagram
// against the match table, and "match-guard nonmember_inputs=<total>" at most once a second, when the total rose (the
// total also counts the illegal start controls and ready words Recv refused, Task 7b; no line tells them apart). The
// match-end lines (Task 8b; in a room, whatever the state): the first resend of an id, state 2 left after a resend (not
// proof of an ack), the give-up. The counts in them are the sends that were due, not proof that any went out; `to=`
// is logged for an id's first resend only.
// The meter at a match-id change (review F2, ruling P5-12): the old match's unfinished second is DROPPED with no line;
// the step hook's pending ticks/stalls (by class too) and the takes' count (the old match's) are discarded; the carrier
// snapshot and the meter's window restart at the change frame, whose `frames` / `late` count in the new match's first
// second. So the first line after a change covers the new match only. A room exit likewise drops the unfinished second.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <vector>

#include "../doa4_freecam_runtime.h"
#include <mutex>
#include <optional>
#include <string>

#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>

#include "../doa4_sdk.h"

#include "../net/np_digest.h"
#include "rp_hash.h"
#include "rpo_addr.h"
#include "rpo_carrier.h"
#include "rpo_costume_gate.h"
#include "rpo_live.h"
#include "rpo_match.h"
#include "rpo_rollback_runtime.h"
#include "rpo_match_hooks.h"
#include "rollback/rb_announce.h"

// The game's recvfrom thunk and its datagram handler, by their public names, so a hook on either still runs (none is
// hooked today). Called by MwTake as the game's own receive loop calls them (sub_82449EA8, generated/default/
// dead_or_alive_4_recomp.12.cpp:4216-4275).
REX_EXTERN(sub_829635B8);
REX_EXTERN(sub_8242BD10);
REX_EXTERN(__imp__sub_8242BD10);
REX_EXTERN(sub_824060A8);
REX_EXTERN(sub_8242D1B0);
REX_EXTERN(__imp__sub_8242D1B0);
REX_EXTERN(sub_8242EF30);
REX_EXTERN(__imp__sub_8242CCD0);
REX_EXTERN(__imp__sub_82447020);
REX_EXTERN(sub_82449BC8);
REX_EXTERN(sub_8244B248);
REX_EXTERN(__imp__sub_8242F558);
REX_EXTERN(__imp__sub_82434D48);
REX_EXTERN(__imp__sub_824F59B0);
REX_EXTERN(__imp__sub_824F5F48);
REX_EXTERN(__imp__sub_824F60B8);
REX_EXTERN(__imp__sub_824395E0);
REX_EXTERN(__imp__sub_8243ADF8);
REX_EXTERN(sub_823EB618);
REX_EXTERN(sub_823EB758);
REX_EXTERN(__imp__sub_82965258);

// The scheduler that runs the slots, the match step among them; one caller (dead_or_alive_4_recomp.17.cpp:71829).
REX_EXTERN(__imp__sub_824F31E8);
// The match step (recomp.11.cpp:18640-19145). The block is the global kNetmatch; the step computes it itself
// (`lis r11,-31988; addi r31,r11,7344` = 0x830C1CB0): r3 is not the block.
REX_EXTERN(__imp__sub_8242F6E0);
// Local pad ring-writer, type-9 input sender, and type-9 datagram receiver (recomp.11.cpp:18006, 18154, 19147).
REX_EXTERN(__imp__sub_8242F270);
REX_EXTERN(__imp__sub_8242F368);
REX_EXTERN(__imp__sub_8242FA90);

REXCVAR_DECLARE(int32_t, rpo_match_repeats);
REXCVAR_DECLARE(int32_t, rpo_match_scope);
REXCVAR_DECLARE(int32_t, rpo_match_wait_ms);

namespace {
namespace mt = doa4::rpo::match;
namespace live = doa4::rpo::live;

constexpr uint32_t kMwNetmatch = doa4::rp::hash::kNetmatch;  // 0x830C1CB0
constexpr uint32_t kSpectatorStream = 0x833F9F00u;           // spectator 4-slot stream ring & state
constexpr uint32_t kMwFightCaller = 0x82403E8C;              // MW-12: the fight handler's call of the step
constexpr int64_t kMwLateUs = 25000;                         // a frame gap above this counts `late`

// Written by OnFrameTop every frame, read by both hooks.
std::atomic<bool> g_in_room{false};
// Written by the step hook (any guest thread); OnFrameTop folds them into its second.
std::atomic<uint32_t> g_ticks{0};
std::atomic<uint32_t> g_stalls{0};
std::atomic<uint32_t> g_step_ticks[3] = {};   // Task 8a: the step hook's ticks and stalls by StepClass (0..2)
std::atomic<uint32_t> g_step_stalls[3] = {};
// Task 8a: datagrams the takes dispatched. Written by the match step hook; OnFrameTop folds it as the ones above.
std::atomic<uint32_t> g_taken{0};
// Send-before-wait metrics recorded inside sub_8242F6E0 and folded by OnFrameTop for MeterLine.
std::atomic<uint32_t> g_waits{0};
std::atomic<uint32_t> g_wait_us_total{0};
std::atomic<uint32_t> g_wait_us_max{0};
std::atomic<uint32_t> g_capped{0};
std::atomic<uint32_t> g_gave_up{0};
std::mutex g_latch_mu;  // guards g_latch only
mt::ScopeLatch g_latch;

// Custom costumes Task 7: per-match scene-generator resync tracker (guarded by g_scene_gen_mu; never held across logs).
std::mutex g_scene_gen_mu;
mt::SceneGenTracker g_scene_gen;

// Spectator smoothness: per-stream playback high-water tracker (guarded by g_spec_mu; never held across guest calls).
std::mutex g_spec_mu;
mt::SpectatorPlayTracker g_spec_tracker;

// Online lobby departure reconciliation (guarded by g_depart_mu; never held across guest calls).
std::mutex g_depart_mu;
mt::MemberDepartureTracker g_depart_tracker;

// Send-before-wait state used inside sub_8242F6E0 (guarded by g_step_mu for pure state reads/writes only, never held
// across WaitForOthers or guest calls).
std::mutex g_step_mu;
mt::MatchIdWatch g_step_match_watch;
mt::GiveUp g_step_giveup;
mt::PreSendTracker g_pre_send;

// RAII-armed around __imp__sub_8242F6E0 when local input for T + delay was already pre-sent before waiting.
thread_local bool t_skip_pre_sent_store = false;
thread_local bool t_skip_pre_sent_send = false;

// This frame's scope cvar and cap, stored by OnFrameTop for the match step hook.
std::atomic<int> g_scope{0};
std::atomic<int> g_cap_ms{0};

// The step hook's pending counts and the take/wait counters, dropped (a room exit, a match-id change).
void MwDropStepCounts() {
  g_ticks.store(0, std::memory_order_relaxed);
  g_stalls.store(0, std::memory_order_relaxed);
  for (std::atomic<uint32_t>& t : g_step_ticks) t.store(0, std::memory_order_relaxed);
  for (std::atomic<uint32_t>& s : g_step_stalls) s.store(0, std::memory_order_relaxed);
  g_taken.store(0, std::memory_order_relaxed);
  g_waits.store(0, std::memory_order_relaxed);
  g_wait_us_total.store(0, std::memory_order_relaxed);
  g_wait_us_max.store(0, std::memory_order_relaxed);
  g_capped.store(0, std::memory_order_relaxed);
  g_gave_up.store(0, std::memory_order_relaxed);
}

// OnFrameTop's own state: the frame step's thread only.
struct MwFrame {
  bool have_last = false;  // the frame clock: false after a reset (no `late` on the first frame)
  int64_t last_us = 0;
  bool window_started = false;
  mt::MeterWindow window;
  mt::MeterSecond second;
  bool state3_seen = false;  // state == 3 was read in this second
  bool fight_seen = false;   // a frame of this second had LastTakeWasFight
  doa4::rpo::CarrierCounters snapshot;  // the carrier's counters at the last boundary (or the window's start)
  mt::MatchIdWatch match_watch;
  mt::RoleOnce role;
  bool guard_on_logged = false;  // Task 7, for the process
  mt::GuardLine guard_line;
  mt::EndResend end_resend;         // Task 8b
  mt::MatchIdWatch end_line_watch;  // Task 8b: the id of the last resend (the line, once per id)
};
MwFrame& MwState() {
  static MwFrame* f = new MwFrame;  // never destroyed: the frame step may run while the process exits
  return *f;
}

int64_t MwNowUs() {
  return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

uint32_t MwLoad32(const uint8_t* base, uint32_t address) {
  return rex::memory::load_and_swap<uint32_t>(base + address);
}
uint64_t MwLoad64(const uint8_t* base, uint32_t address) {
  return rex::memory::load_and_swap<uint64_t>(base + address);
}
void MwStore32(uint8_t* base, uint32_t address, uint32_t value) {
  DOA4_RB_ANNOUNCE(base + address, 4);
  rex::memory::store_and_swap<uint32_t>(base + address, value);
}

// The local id, ruling MW-21: as the game's getter sub_8244B318 reads it (rpo_match.h LocalIdAt); 0 = none.
uint64_t MwLocalId(const uint8_t* base) {
  const std::optional<uint32_t> at = mt::LocalIdAt(MwLoad32(base, mt::kLocalIdPointer));
  return at ? MwLoad64(base, *at) : 0;
}

void MwLog(const std::string& text) { REXLOG_INFO("[doa4][RPO] {}", text); }

// Task 8a. The game's receive loop (sub_82449EA8, dead_or_alive_4_recomp.12.cpp:4162-4275) over the inputs of
// `match_id` only: at most kTakeMax datagrams, each received by the game's recvfrom thunk into a stack frame laid out as
// the game's own (1376 bytes: +84 fromlen, +96 from, +112 the buffer) and handed to the game's datagram handler. Skipped
// when the socket object or its socket is absent, as the game does (:4208-4215). Returns the number dispatched. ctx and
// the host's float control are as on entry when it returns.
// What it does not copy: the loop's start (sub_82445300 and the four indirect calls: no input needs them) and the error
// path: a negative length ends the take at once, with no WSAGetLastError (sub_829635F8), because the game's path
// dispatches a stale buffer when the error is 0 or less (:4236-4258). A zero length ends it too (TakeInputs' comment).
int MwTake(PPCContext& ctx, uint8_t* base, uint64_t match_id) {
  const uint32_t object = MwLoad32(base, mt::kLocalIdPointer);
  if (object == 0) return 0;
  const uint32_t socket = MwLoad32(base, object);
  if (socket == 0xFFFFFFFFu) return 0;
  struct Restore {  // before the caller calls the scheduler: fibers switch inside it and share ctx
    PPCContext& ctx;
    PPCContext saved;
    uint32_t host;
    ~Restore() {
      ctx = saved;
      ctx.fpscr.SetCSR(host);
    }
  } restore{ctx, ctx, ctx.fpscr.GetCSR()};
  const uint32_t sp = ctx.r1.u32 - 1376;
  MwStore32(base, sp, ctx.r1.u32);  // the back chain
  ctx.r1.u64 = sp;
  const live::InputsOnly only(match_id);
  return mt::TakeInputs(
      mt::kTakeMax,
      [&ctx, base, sp, socket] {
        MwStore32(base, sp + 84, 16);
        ctx.r3.u64 = socket;
        ctx.r4.u64 = sp + 112;
        ctx.r5.u64 = 1210;
        ctx.r6.u64 = 0;
        ctx.r7.u64 = sp + 96;
        ctx.r8.u64 = sp + 84;
        sub_829635B8(ctx, base);
        return int(ctx.r3.s32);
      },
      [&ctx, base, sp](int n) {
        ctx.r3.u64 = sp + 112;
        ctx.r4.u64 = sp + 96;
        ctx.r5.u64 = uint32_t(n);
        sub_8242BD10(ctx, base);
      });
}
}  // namespace

// Skip duplicate store/send inside __imp__sub_8242F6E0 when send-before-wait already transmitted T + delay.
REX_HOOK_RAW(sub_8242F270) {
  if (t_skip_pre_sent_store) {
    t_skip_pre_sent_store = false;
    return;
  }
  __imp__sub_8242F270(ctx, base);
  if (g_in_room.load(std::memory_order_relaxed)) {
    const mt::NetmatchView v = mt::ReadNetmatch(base + kMwNetmatch);
    if (const auto at = mt::FirstTickInputAt(v, MwLocalId(base), MwLoad32(base, kMwNetmatch + mt::kNmStoreSub))) {
      for (uint32_t i = 0; i < mt::kInputSubBytes; i += 4) MwStore32(base, *at + i, 0);
    }
    if (v.state == 3) doa4::rpo::rollback::OnLocalInputStored(base, v.match_id, v.tick + v.delay);
  }
}

REX_HOOK_RAW(sub_8242F368) {
  if (t_skip_pre_sent_send) {
    t_skip_pre_sent_send = false;
    return;
  }
  __imp__sub_8242F368(ctx, base);
}

// Type-9 input datagram handler (recomp.11.cpp:19147):
// 1. Normal input frames ((frame & 0x80000000) == 0): widen accept window to at least 2*12 = 24 slots (< 32) so
//    send-before-wait frames from a peer up to `delay` ticks ahead land cleanly in the ring.
// 2. Resend requests ((frame & 0x80000000) != 0): lift the guest's off-by-one upper bound (req > tick + delay - 1)
//    when the requested frame is already in the 32-slot ring (<= last_sent), fixing delay == 1 resend deadlocks.
REX_HOOK_RAW(sub_8242FA90) {
  const uint32_t pkt = ctx.r4.u32;
  if (g_in_room.load(std::memory_order_relaxed) && pkt != 0) {
    if (doa4::rpo::rollback::OnType9Receive(base, pkt, ctx.r5.u32)) {
      return;
    }
    const uint32_t raw_frame = MwLoad32(base, pkt + 21);
    const uint32_t orig_delay = MwLoad32(base, kMwNetmatch + mt::kNmDelay);
    if ((raw_frame & 0x80000000u) == 0) {
      if (orig_delay < 12) {
        MwStore32(base, kMwNetmatch + mt::kNmDelay, 12);
        __imp__sub_8242FA90(ctx, base);
        MwStore32(base, kMwNetmatch + mt::kNmDelay, orig_delay);
        return;
      }
    } else {
      const uint32_t tick = MwLoad32(base, kMwNetmatch + mt::kNmTick);
      const uint32_t last_sent = MwLoad32(base, mt::kLastSentFrameAt);
      const uint32_t override_delay = mt::ResendDelayOverride(raw_frame, tick, orig_delay, last_sent);
      if (override_delay != 0) {
        MwStore32(base, kMwNetmatch + mt::kNmDelay, override_delay);
        __imp__sub_8242FA90(ctx, base);
        MwStore32(base, kMwNetmatch + mt::kNmDelay, orig_delay);
        return;
      }
    }
  }
  __imp__sub_8242FA90(ctx, base);
}

// Retail DOA ONLINE -1 frame input bubble fix: sub_8242F558 latches the current lockstep tick's virtual-pad inputs
// into 0x831011E0 AFTER slot-0 input polling already copied the previous frame into 0x830366E0. Re-running the
// idempotent pad-record copy sub_824060A8 immediately in active fight scenes (base[0x830AD1B2] == 4) removes the
// hidden 1-frame retail latency bubble with zero edge/hold side effects.
REX_HOOK_RAW(sub_8242F558) {
  __imp__sub_8242F558(ctx, base);
  if (g_in_room.load(std::memory_order_relaxed) && base[0x830AD1B2u] == 4u) {
    const PPCContext saved = ctx;
    const uint32_t host_csr = ctx.fpscr.GetCSR();
    sub_824060A8(ctx, base);
    ctx = saved;
    ctx.fpscr.SetCSR(host_csr);
  }
}

// Guard sub_82434D48 (room_HostOnClientRequest) case 0x0F mode-3 OOB write when sender XUID is absent from the roster.
REX_HOOK_RAW(sub_82434D48) {
  const uint32_t pkt = ctx.r4.u32;
  if (g_in_room.load(std::memory_order_relaxed) && pkt != 0) {
    const uint8_t sub_kind = base[pkt + 0x15u];
    const uint8_t room_mode = base[0x833FBF6Cu];
    const uint32_t room_seq = MwLoad32(base, 0x833FBF68u);
    const uint32_t pkt_seq = MwLoad32(base, pkt + 0x1Au);
    const uint32_t count = MwLoad32(base, 0x833FBFA2u);
    const uint32_t n = count < 16u ? count : 16u;
    uint64_t roster[16] = {};
    for (uint32_t i = 0; i < n; ++i) roster[i] = MwLoad64(base, 0x833FBFA6u + i * 0x0Cu);
    const uint64_t sender = MwLoad64(base, pkt + 0x0Du);
    if (!mt::Mode3ChoiceHasMember(sub_kind, room_mode, room_seq, pkt_seq, count, roster, sender)) {
      static std::atomic<uint32_t> oob_logs{0};
      if (oob_logs.fetch_add(1, std::memory_order_relaxed) < 16) {
        REXLOG_WARN("[doa4][RPO] dropped mode-3 case 0x0F choice from non-roster sender {:#018x} (count {})", sender,
                    count);
      }
      return;
    }
  }
  __imp__sub_82434D48(ctx, base);
}

// Handle packet 0x0B (sent by a departing host after 0x0A, dropped by guest sub_8242BD10): if 0x0A was lost and the
// sender is still slot 0, remove the departed host from the roster and update session counts.
REX_HOOK_RAW(sub_8242BD10) {
  const uint32_t pkt = ctx.r3.u32;
  const uint32_t len = ctx.r5.u32;
  if (live::Online() && pkt != 0) {
    const uint32_t mgr = MwLoad32(base, 0x82E6EC10u);
    if (mgr != 0 && MwLoad32(base, mgr + 0x10u) != 0x10u) {
      const uint32_t member_count = MwLoad32(base, 0x833F9A90u);
      const uint64_t host_xuid = member_count != 0 ? MwLoad64(base, 0x833F81E2u) : 0;
      const uint64_t local_xuid = MwLocalId(base);
      if (mt::IsHostDepartPacket0B(base + pkt, len, member_count, host_xuid, local_xuid)) {
        const uint64_t sender = MwLoad64(base, pkt + 0x0Du);
        REXLOG_INFO("[doa4][RPO] packet 0x0B from departing host {:#018x}: removing host from room roster", sender);
        const PPCContext saved = ctx;
        const uint32_t host_csr = ctx.fpscr.GetCSR();
        ctx.r3.u64 = 0x833F81D0u;
        ctx.r4.u64 = sender;
        sub_8242D1B0(ctx, base);
        ctx.r3.u64 = mgr + 0x18u;
        sub_82449BC8(ctx, base);
        ctx = saved;
        ctx.fpscr.SetCSR(host_csr);
        return;
      }
    }
  }
  __imp__sub_8242BD10(ctx, base);
}

// Same-SID ROOM_CLAIM host migration fix (sub_8242CCD0, recomp.137.cpp:4358):
// When a surviving guest receives 0x0C with new_sid == old_sid, retail replies 0x0D and returns early without calling
// sub_824480D8 -> sub_824486C8, leaving *(mgr + 104) (session_obj + 80, cached host in_addr) pointed at the departed
// old host. Update *(mgr + 104), XSESSION_INFO.hostAddress (mgr + 40..75), and reset heartbeat counters so future
// 0x06 clean-leave packets and 0x08 roster ACKs reach the new host.
REX_HOOK_RAW(sub_8242CCD0) {
  const uint32_t pkt = ctx.r3.u32;
  const uint32_t from_in_addr = ctx.r4.u32;
  const uint32_t len = ctx.r5.u32;
  bool update_host_addr = false;
  uint32_t mgr = 0;
  uint32_t host_num = 0;
  if (live::Online() && pkt != 0 && len >= 58u && len <= 1210u) {
    mgr = MwLoad32(base, 0x82E6EC10u);
    if (mgr != 0) {
      if (const auto num = doa4::rpo::NumberOfGameAddress(from_in_addr)) {
        if (mt::ShouldUpdateMigratedHostAddr(std::span<const uint8_t>(base + pkt, len), from_in_addr,
                                             MwLoad64(base, mgr + 32u), MwLoad32(base, mgr + 468u),
                                             MwLoad32(base, mgr + 472u), MwLoad32(base, mgr + 100u),
                                             MwLoad32(base, mgr + 96u))) {
          update_host_addr = true;
          host_num = *num;
        }
      }
    }
  }
  __imp__sub_8242CCD0(ctx, base);
  if (update_host_addr) {
    const uint32_t old_addr = MwLoad32(base, mgr + 104u);
    MwStore32(base, mgr + 104u, from_in_addr);
    const std::array<uint8_t, 36> xn = doa4::rpo::XnAddrOf(host_num);
    std::memcpy(base + mgr + 40u, xn.data(), xn.size());
    // Match sub_824486C8 (recomp.157.cpp:4199-4215): reset member heartbeat silence/error counters on host handoff.
    const uint32_t count = std::min<uint32_t>(MwLoad32(base, 0x833F9A90u), 16u);
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t entry = 0x833F81D0u + i * 396u;
      MwStore32(base, entry + 384u, 0u);
      MwStore32(base, entry + 388u, 0u);
      MwStore32(base, entry + 392u, 0u);
    }
    if (old_addr != from_in_addr) {
      REXLOG_INFO("[doa4][RPO] same-SID 0x0C migration: updated guest host in_addr {:#010x} -> {:#010x} (player {})",
                  old_addr, from_in_addr, host_num);
    }
  }
}

// Keep host-migration 0x0C/0x0D wait-list in sync when a member is removed from 0x833F81D0 (sub_8242D1B0):
// Retail never removes departed peers from session_obj + 4104, forcing sub_82446588 to stall the lobby for 10s.
REX_HOOK_RAW(sub_8242D1B0) {
  const uint64_t removed_xuid = ctx.r4.u64;
  __imp__sub_8242D1B0(ctx, base);
  if (live::Online() && removed_xuid != 0u) {
    const uint32_t mgr = MwLoad32(base, 0x82E6EC10u);
    if (mgr != 0 && MwLoad32(base, mgr + 4264u) == 6u) {
      const PPCContext saved = ctx;
      const uint32_t host_csr = ctx.fpscr.GetCSR();
      ctx.r3.u64 = removed_xuid;
      sub_8244B248(ctx, base);
      ctx = saved;
      ctx.fpscr.SetCSR(host_csr);
    }
  }
}

// Reconcile authoritative server MEMBERS departures into DOA4's roster (0x833F81D0) and migration wait-list before
// sub_82447020 ticks the lobby (sub_8243C2C8) and host-migration probe state (sub_82446588).
REX_HOOK_RAW(sub_82447020) {
  const uint32_t session_obj = ctx.r3.u32;
  if (!live::InRoom()) {
    std::lock_guard<std::mutex> lk(g_depart_mu);
    g_depart_tracker.Reset();
    __imp__sub_82447020(ctx, base);
    return;
  }
  if (session_obj != 0) {
    const uint32_t mgr = MwLoad32(base, 0x82E6EC10u);
    if (mgr != 0 && session_obj == mgr + 24u && MwLoad32(base, session_obj + 448u) != 0 &&
        MwLoad32(base, mgr + 16u) != 16u) {
      const std::optional<doa4::rpo::wire::Members> members = live::CurrentMembers();
      if (!members || members->members.empty()) {
        std::lock_guard<std::mutex> lk(g_depart_mu);
        g_depart_tracker.Reset();
      } else {
        const uint64_t local_xuid = MwLocalId(base);
        if (local_xuid != 0u) {
          std::vector<uint64_t> server_xuids;
          server_xuids.reserve(members->members.size());
          for (const auto& m : members->members) {
            if (doa4::rpo::ValidNumber(m.number)) server_xuids.push_back(doa4::rpo::XuidOf(m.number));
          }
          const uint32_t rcount = std::min<uint32_t>(MwLoad32(base, 0x833F9A90u), 16u);
          std::vector<uint64_t> roster_xuids;
          roster_xuids.reserve(rcount);
          for (uint32_t i = 0; i < rcount; ++i) {
            roster_xuids.push_back(MwLoad64(base, 0x833F81D0u + i * 396u + 18u));
          }
          const uint32_t mig_state = MwLoad32(base, session_obj + 4240u);
          std::vector<uint64_t> waitlist_xuids;
          if (mig_state == 6u) {
            const uint32_t wcount = std::min<uint32_t>(MwLoad32(base, session_obj + 4224u), 15u);
            waitlist_xuids.reserve(wcount);
            for (uint32_t i = 0; i < wcount; ++i) {
              waitlist_xuids.push_back(MwLoad64(base, session_obj + 4104u + i * 8u));
            }
          }
          const bool is_host =
              MwLoad32(base, session_obj + 444u) != 0 && !roster_xuids.empty() && roster_xuids[0] == local_xuid;
          const uint64_t now_ms = static_cast<uint64_t>(MwNowUs() / 1000);
          mt::DepartureReconcile res;
          {
            std::lock_guard<std::mutex> lk(g_depart_mu);
            res = g_depart_tracker.Tick(now_ms, members->token, server_xuids, local_xuid, is_host, roster_xuids,
                                        waitlist_xuids);
          }
          if (!res.evict_roster.empty() || !res.prune_waitlist.empty()) {
            const PPCContext saved = ctx;
            const uint32_t host_csr = ctx.fpscr.GetCSR();
            for (const uint64_t xuid : res.evict_roster) {
              REXLOG_INFO("[doa4][RPO] member {:#018x} absent from server MEMBERS: evicting from DOA4 roster (host={})",
                          xuid, is_host ? 1 : 0);
              ctx.r3.u64 = 0x833F81D0u;
              ctx.r4.u64 = xuid;
              sub_8242D1B0(ctx, base);
            }
            if (!res.evict_roster.empty()) {
              if (is_host) {
                ctx.r3.u64 = 0x833F81D0u;
                sub_8242EF30(ctx, base);
              } else {
                ctx.r3.u64 = session_obj;
                sub_82449BC8(ctx, base);
              }
            }
            for (const uint64_t xuid : res.prune_waitlist) {
              if (std::find(res.evict_roster.begin(), res.evict_roster.end(), xuid) != res.evict_roster.end()) {
                continue;
              }
              REXLOG_INFO("[doa4][RPO] pruning departed member {:#018x} from host-migration wait-list", xuid);
              ctx.r3.u64 = xuid;
              sub_8244B248(ctx, base);
            }
            ctx = saved;
            ctx.fpscr.SetCSR(host_csr);
          }

          // Room-keepalive resilience + dual-silence fast eviction:
          // 1. Refresh DOA4's keepalive silence_frames (+384) when active kChanGame traffic from that peer proves
          //    their game loop is alive despite lost 0x15 keepalives (prevents false 20s sub_8242DFE8 evictions).
          // 2. Dual-silence fast eviction catches rage-quits / hard disconnects / hung peers before retail's 20s
          //    sub_8242DFE8 timeout even when server MEMBERS has not dropped the peer yet.
          if (doa4::rpo::Carrier* const carrier = live::MatchCarrier()) {
            const uint32_t live_rcount = std::min<uint32_t>(MwLoad32(base, 0x833F9A90u), 16u);
            for (uint32_t i = 0; i < live_rcount; ++i) {
              const uint32_t entry = 0x833F81D0u + i * 396u;
              const uint64_t xuid = MwLoad64(base, entry + 18u);
              if (xuid == 0u || xuid == local_xuid) continue;
              const uint32_t frames = MwLoad32(base, entry + 384u);
              if (frames < mt::kKeepaliveRefreshFrames) continue;
              const std::optional<uint32_t> num = doa4::rpo::NumberOfXuid(xuid);
              if (!num) continue;
              if (mt::ShouldRefreshKeepaliveSilence(frames, carrier->MemberGameSilenceMs(*num))) {
                MwStore32(base, entry + 384u, 0u);
              }
            }
            const std::optional<uint32_t> server_silence_ms = carrier->ServerSilenceMs();
            if (server_silence_ms && *server_silence_ms < mt::kSilentServerFreshMs) {
              const bool live_is_host =
                  MwLoad32(base, session_obj + 444u) != 0 && live_rcount > 0 &&
                  MwLoad64(base, 0x833F81D0u + 18u) == local_xuid;
              const mt::NetmatchView nm = mt::ReadNetmatch(base + kMwNetmatch);
              const bool local_in_match = (nm.state == 3u) && mt::FindLocal(nm, local_xuid).is_member;
              const uint32_t nm_count = local_in_match ? std::min<uint32_t>(nm.members, 4u) : 0u;
              struct SilentEvict {
                uint64_t xuid = 0;
                uint32_t frames = 0;
                uint32_t carrier_ms = 0;
                bool is_opp = false;
              };
              std::vector<SilentEvict> evict_silent;
              for (uint32_t i = 0; i < live_rcount; ++i) {
                const uint32_t entry = 0x833F81D0u + i * 396u;
                const uint64_t xuid = MwLoad64(base, entry + 18u);
                if (xuid == 0u || xuid == local_xuid) continue;
                const uint32_t frames = MwLoad32(base, entry + 384u);
                if (frames < mt::kSilentHostFrames) continue;
                const std::optional<uint32_t> num = doa4::rpo::NumberOfXuid(xuid);
                if (!num) continue;
                const std::optional<uint32_t> carrier_ms = carrier->MemberSilenceMs(*num);
                bool is_opp = false;
                for (uint32_t m = 0; m < nm_count; ++m) {
                  if (nm.ids[m] == xuid) {
                    is_opp = true;
                    break;
                  }
                }
                if (mt::ShouldEvictSilentPeer(live_is_host, i == 0u, is_opp, frames, carrier_ms, server_silence_ms)) {
                  evict_silent.push_back(SilentEvict{xuid, frames, *carrier_ms, is_opp});
                }
              }
              if (!evict_silent.empty()) {
                const PPCContext saved = ctx;
                const uint32_t host_csr = ctx.fpscr.GetCSR();
                for (const auto& ev : evict_silent) {
                  REXLOG_INFO(
                      "[doa4][RPO] peer {:#018x} silent (doa4={}f, carrier={}ms): evicting from DOA4 roster (host={} "
                      "opp={})",
                      ev.xuid, ev.frames, ev.carrier_ms, live_is_host ? 1 : 0, ev.is_opp ? 1 : 0);
                  ctx.r3.u64 = 0x833F81D0u;
                  ctx.r4.u64 = ev.xuid;
                  sub_8242D1B0(ctx, base);
                }
                if (live_is_host) {
                  ctx.r3.u64 = 0x833F81D0u;
                  sub_8242EF30(ctx, base);
                } else {
                  ctx.r3.u64 = session_obj;
                  sub_82449BC8(ctx, base);
                }
                ctx = saved;
                ctx.fpscr.SetCSR(host_csr);
              }
            }
          }
        }
      }
    }
  }
  __imp__sub_82447020(ctx, base);
}

// Fast-path 60 Hz XUserMuteListQuery (sub_82965258) in Retail DOA ONLINE: mute list is always empty, avoiding
// per-frame XAM marshaling and mutex locks for every room member.
REX_HOOK_RAW(sub_82965258) {
  if (live::Online() && ctx.r5.u32 != 0) {
    MwStore32(base, ctx.r5.u32, 0);
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_82965258(ctx, base);
}

// Spectator idle position drift fix (sub_824F59B0): when the guest skips updating idle fighter X/Z for
// sub-meter drift (<= 1.0f), smoothly converge X/Z toward the authoritative packet coordinates.
REX_HOOK_RAW(sub_824F59B0) {
  const uint32_t pf = ctx.r3.u32;
  const uint32_t idx = ctx.r4.u32 & 0xFFu;
  __imp__sub_824F59B0(ctx, base);
  if (g_in_room.load(std::memory_order_relaxed) && pf != 0 && idx < 4u) {
    const uint32_t x_addr = 0x83033B44u + idx * 0x9Cu;
    const uint32_t z_addr = 0x83033B4Cu + idx * 0x9Cu;
    const float pkt_x = rex::memory::load_and_swap<float>(base + pf + 0u);
    const float pkt_z = rex::memory::load_and_swap<float>(base + pf + 8u);
    const float cur_x = rex::memory::load_and_swap<float>(base + x_addr);
    const float cur_z = rex::memory::load_and_swap<float>(base + z_addr);
    float out_x = 0.0f, out_z = 0.0f;
    if (mt::ConvergeSpectatorXZ(cur_x, cur_z, pkt_x, pkt_z, &out_x, &out_z)) {
      DOA4_RB_ANNOUNCE(base + x_addr, 4);
      rex::memory::store_and_swap<float>(base + x_addr, out_x);
      DOA4_RB_ANNOUNCE(base + z_addr, 4);
      rex::memory::store_and_swap<float>(base + z_addr, out_z);
    }
  }
}

// Tag spectator stage/camera sync (Host packer, sub_824F5F48; single caller sub_823EACB8 with r3 = record+76):
// sub_823EAA68 already wrote Stage 6/8's 2-byte timer to buf+10..11 before sub_824F5F48 overwrites buf+0..11.
// Pack the skipped stage-sync data into the unused 11-byte trailer at buf+12..22 (record+88..98).
REX_HOOK_RAW(sub_824F5F48) {
  const uint32_t buf = ctx.r3.u32;
  const bool in_room = g_in_room.load(std::memory_order_relaxed) && buf != 0;
  uint8_t saved_s8[2] = {0, 0};
  if (in_room) {
    saved_s8[0] = base[buf + 10u];
    saved_s8[1] = base[buf + 11u];
  }
  __imp__sub_824F5F48(ctx, base);
  if (!in_room) return;

  static std::atomic<uint32_t> s_tag_stage_seq{0};
  const mt::TagStageKind kind = mt::ClassifyRelayStage(base[0x83035CC0u], base[0x83035CC6u]);
  const uint32_t seq = s_tag_stage_seq.fetch_add(1u, std::memory_order_relaxed);
  const uint8_t magic = mt::SelectTagStageMagic(kind, seq);

  std::memset(base + buf + mt::kTagStageTrailerOffset, 0, mt::kTagStageTrailerBytes);
  base[buf + mt::kTagStageTrailerOffset] = magic;
  if (magic == mt::kTagStageMagicTier) {
    const PPCContext saved_ctx = ctx;
    const uint32_t host_csr = ctx.fpscr.GetCSR();
    ctx.r3.u64 = buf + mt::kTagStageTrailerOffset + 1u;
    sub_823EB618(ctx, base);
    ctx = saved_ctx;
    ctx.fpscr.SetCSR(host_csr);
  } else if (magic == mt::kTagStageMagicStage8) {
    base[buf + mt::kTagStageTrailerOffset + 1u] = saved_s8[0];
    base[buf + mt::kTagStageTrailerOffset + 2u] = saved_s8[1];
  } else if (magic == mt::kTagStageMagicStage6) {
    std::memcpy(base + buf + mt::kTagStageTrailerOffset + 1u, base + 0x830AD3E4u, 10u);
  }
}

// Tag spectator stage/camera sync (Spectator unpacker, sub_824F60B8; single caller sub_823EAF18 with r3 = slot+76):
// Apply the stage trailer BEFORE __imp__sub_824F60B8 so tier/sub-stage collision & camera bounds (82550B00/B80)
// are already switched before sub_824F60B8 and sub_824F59B0 resolve fighter ground heights.
REX_HOOK_RAW(sub_824F60B8) {
  const uint32_t buf = ctx.r3.u32;
  if (g_in_room.load(std::memory_order_relaxed) && buf != 0) {
    const mt::TagStageKind kind = mt::ClassifyRelayStage(base[0x83035CC0u], base[0x83035CC6u]);
    const uint8_t magic = base[buf + mt::kTagStageTrailerOffset];
    if (mt::AcceptTagStageMagic(magic, kind)) {
      if (magic == mt::kTagStageMagicTier) {
        const PPCContext saved_ctx = ctx;
        const uint32_t host_csr = ctx.fpscr.GetCSR();
        ctx.r3.u64 = buf + mt::kTagStageTrailerOffset + 1u;
        sub_823EB758(ctx, base);
        ctx = saved_ctx;
        ctx.fpscr.SetCSR(host_csr);
      } else if (magic == mt::kTagStageMagicStage6) {
        std::memcpy(base + 0x830AD3E4u, base + buf + mt::kTagStageTrailerOffset + 1u, 10u);
      } else if (magic == mt::kTagStageMagicStage8) {
        const int32_t view = static_cast<int8_t>(base[0x8321AF6Eu]);
        if (static_cast<uint32_t>(view) <= 4u) {
          const uint32_t entry = 0x8320D110u + static_cast<uint32_t>(view) * 4336u;
          if (base[entry + 3836u] != 0) {
            base[entry + 3876u] = base[buf + mt::kTagStageTrailerOffset + 1u];
            base[entry + 3877u] = base[buf + mt::kTagStageTrailerOffset + 2u];
          }
        }
      }
    }
  }
  __imp__sub_824F60B8(ctx, base);
}

// Spectator smoothness (sub_8243ADF8): after retail steps the 4-slot spectator ring, skip past a missing chunk
// once the short grace window elapses if a newer chunk is already buffered, avoiding 400 ms freezes and 500 ms
// full-ring wipes. Also records active chunk playback for the late-duplicate rewind guard below.
REX_HOOK_RAW(sub_8243ADF8) {
  __imp__sub_8243ADF8(ctx, base);
  if (!g_in_room.load(std::memory_order_relaxed)) return;
  mt::SpectatorRingView r;
  r.state = MwLoad32(base, kSpectatorStream + 0u);
  r.cur_chunk = MwLoad32(base, kSpectatorStream + 4u);
  r.sub_frame = MwLoad32(base, kSpectatorStream + 8u);
  r.record_idx = MwLoad32(base, kSpectatorStream + 12u);
  r.stream_key = MwLoad32(base, kSpectatorStream + 2440u);
  r.stall_frames = MwLoad32(base, kSpectatorStream + 2464u);
  for (uint32_t i = 0; i < 4u; ++i) {
    r.slot_state[i] = MwLoad32(base, kSpectatorStream + 2420u + i * 4u);
  }
  if (mt::RecoverSpectatorRing(&r)) {
    MwStore32(base, kSpectatorStream + 4u, r.cur_chunk);
    MwStore32(base, kSpectatorStream + 8u, r.sub_frame);
    MwStore32(base, kSpectatorStream + 12u, r.record_idx);
    MwStore32(base, kSpectatorStream + 2464u, r.stall_frames);
    MwStore32(base, kSpectatorStream + 2420u + (r.cur_chunk & 3u) * 4u, r.slot_state[r.cur_chunk & 3u]);
  }
  std::lock_guard<std::mutex> lk(g_spec_mu);
  g_spec_tracker.ObserveStep(r.state, r.stream_key, r.cur_chunk, r.slot_state[r.cur_chunk & 3u]);
}

// Spectator smoothness (sub_824395E0): block retail's loc_82439720 backward rewind when a late duplicate of an
// already-played or skipped chunk arrives while cur_chunk is not playing, preventing backward jerks and
// preventing the stale packet from overwriting a buffered future slot sharing (pkt_seq & 3).
REX_HOOK_RAW(sub_824395E0) {
  const uint32_t pkt = ctx.r4.u32;
  if (g_in_room.load(std::memory_order_relaxed) && pkt != 0) {
    const uint32_t state = MwLoad32(base, kSpectatorStream + 0u);
    if (state == 5u) {
      const uint32_t pkt_kind = MwLoad32(base, pkt + 29u);
      const uint32_t kind_masked = pkt_kind & 0x7FFFFFFFu;
      if (kind_masked == 4u || kind_masked == 5u) {
        const uint32_t stream_key = MwLoad32(base, kSpectatorStream + 2440u);
        const uint32_t cur_chunk = MwLoad32(base, kSpectatorStream + 4u);
        const uint32_t cur_slot_state = MwLoad32(base, kSpectatorStream + 2420u + (cur_chunk & 3u) * 4u);
        const uint32_t pkt_key = MwLoad32(base, pkt + 21u);
        const uint32_t pkt_seq = MwLoad32(base, pkt + 33u);
        bool drop = false;
        {
          std::lock_guard<std::mutex> lk(g_spec_mu);
          drop = g_spec_tracker.ShouldDropLateRewind(state, stream_key, cur_chunk, cur_slot_state, pkt_kind, pkt_key,
                                                     pkt_seq);
        }
        if (drop) return;
      }
    }
  }
  __imp__sub_824395E0(ctx, base);
}

// The scheduler: take and wait now happen directly inside sub_8242F6E0 (after pre-sending local T + delay), so the
// scheduler no longer pays an extra 14.6 KB ReadNetmatch copy every frame.
REX_HOOK_RAW(sub_824F31E8) {
  const auto fiber_pass = doa4::freecam::runtime::BeginFiberSchedulerPass(base);
  __imp__sub_824F31E8(ctx, base);
  doa4::freecam::runtime::EndFiberSchedulerPass(base, fiber_pass);
  if (doa4::freecam::runtime::ShouldDoubleStep()) {
    static std::atomic<bool> s_in_double{false};
    if (!s_in_double.exchange(true, std::memory_order_acq_rel)) {
      const uint64_t saved_lr = ctx.lr;
      __imp__sub_824F31E8(ctx, base);
      ctx.lr = saved_lr;
      s_in_double.store(false, std::memory_order_release);
    }
  }
}

// The match step: send-before-wait (pre-sends local T + delay BEFORE blocking for remote T), early MwTake (2..4
// players), fast burst-loss resend countdown, and meter/scope tracking.
REX_HOOK_RAW(sub_8242F6E0) {
  if (!g_in_room.load(std::memory_order_relaxed)) {
    __imp__sub_8242F6E0(ctx, base);
    return;
  }
  const bool fight = uint32_t(ctx.lr) == kMwFightCaller;  // read before the call (F13: read, never written)
  const mt::NetmatchView v = mt::ReadNetmatch(base + kMwNetmatch);
  const uint64_t id_before = v.match_id;
  const uint32_t tick_before = v.tick;
  const uint32_t next_tick = tick_before + 1;
  const uint64_t local_id = MwLocalId(base);
  const int cap_ms = g_cap_ms.load(std::memory_order_relaxed);
  const int scope = g_scope.load(std::memory_order_relaxed);
  const bool step_in_scope = mt::ShouldStepInScope(scope, fight, v.delay);

  {
    std::lock_guard<std::mutex> lk(g_step_mu);
    if (g_step_match_watch.Changed(id_before)) {
      g_step_giveup.Reset();
      g_pre_send.Reset();
    }
  }

  mt::StepClass cls = mt::StepClass::kNone;
  const uint32_t consumed = MwLoad32(base, kMwNetmatch + 56);
  const uint32_t copy_count = MwLoad32(base, kMwNetmatch + 14604);
  const uint32_t mode_word = MwLoad32(base, 0x830C1B70u);
  const bool can_step_advance = (mode_word & 0x80000001u) == 0 && copy_count == 1 && consumed >= 1;

  bool rb_skip_store_send = false;
  bool rb_is_resim = false;
  const bool rb_handled = doa4::rpo::rollback::OnMatchStepPre(ctx, base, fight, ctx.r4.u32, ctx.r5.u32,
                                                              &rb_skip_store_send, &rb_is_resim);

  if (!rb_handled) {
    const mt::NetmatchView v_wait = mt::ReadNetmatch(base + kMwNetmatch);
    if (doa4::rpo::Carrier* const carrier = live::MatchCarrier()) {
      const auto has_input = [carrier, &v_wait](uint64_t sender, uint32_t frame) {
        return carrier->InputArrived(v_wait.match_id, sender, frame);
      };
      cls = mt::ClassifyStep(v_wait, local_id, true, has_input);

      if (cls == mt::StepClass::kTable) {
        if (mt::ShouldTakeArrived(cls, v_wait, cap_ms)) {
          g_taken.fetch_add(uint32_t(MwTake(ctx, base, v_wait.match_id)), std::memory_order_relaxed);
        }
      } else if (cls == mt::StepClass::kNeither && can_step_advance && v_wait.end_armed == 0 && step_in_scope &&
                 cap_ms > 0) {
        // Send-Before-Wait: transmit local input for next_tick + delay BEFORE waiting for remote next_tick, so our wait
        // never delays our peer's arrival (matching GekkoNet's (D+1)*16.67 - W_sim one-way budget, saving 1 full frame).
        bool do_pre_send = false;
        if (!rb_skip_store_send) {
          std::lock_guard<std::mutex> lk(g_step_mu);
          do_pre_send = g_pre_send.ShouldPreSend(id_before, next_tick);
        }
        if (do_pre_send) {
          struct Restore {
            PPCContext& ctx;
            PPCContext saved;
            uint32_t host;
            ~Restore() {
              ctx = saved;
              ctx.fpscr.SetCSR(host);
            }
          } restore{ctx, ctx, ctx.fpscr.GetCSR()};
          const uint32_t saved_tick = MwLoad32(base, kMwNetmatch + 64);
          const uint32_t saved_written = MwLoad32(base, kMwNetmatch + 60);
          const uint64_t pad_buttons = ctx.r4.u64;
          const uint64_t pad_floats = ctx.r5.u64;
          MwStore32(base, kMwNetmatch + 64, next_tick);
          MwStore32(base, kMwNetmatch + 60, 0);
          ctx.r3.u64 = kMwNetmatch;
          ctx.r4.u64 = pad_buttons;
          ctx.r5.u64 = pad_floats;
          __imp__sub_8242F270(ctx, base);
          if (v_wait.state == 3)
            doa4::rpo::rollback::OnLocalInputStored(base, v_wait.match_id, next_tick + v_wait.delay);
          ctx.r3.u64 = kMwNetmatch;
          ctx.r4.u64 = (next_tick + v_wait.delay) & 0x1Fu;
          __imp__sub_8242F368(ctx, base);
          MwStore32(base, kMwNetmatch + 64, saved_tick);
          MwStore32(base, kMwNetmatch + 60, saved_written);
        }

        // Now wait event-driven for remote next_tick while our local next_tick + delay is already in flight.
        const mt::LocalMember me = mt::FindLocal(v_wait, local_id);
        const mt::WaitInputs w = mt::ReadWaitInputs(v_wait, local_id, true, step_in_scope, cap_ms, has_input);
        mt::GiveUp giveup_copy;
        {
          std::lock_guard<std::mutex> lk(g_step_mu);
          giveup_copy = g_step_giveup;
        }
        const mt::FrameWaitOut fw = mt::FrameWait(
            w, v_wait, me, giveup_copy,
            [carrier](uint64_t sender) { return carrier->LastInputSeq(sender); },
            [&] {
              return mt::WaitForOthers(
                  cap_ms, MwNowUs,
                  [&] { return mt::ReadWaitInputs(v_wait, local_id, true, step_in_scope, cap_ms, has_input).others_ready; },
                  [carrier](int64_t remaining_us) {
                    return carrier->WaitInput(std::chrono::microseconds(remaining_us));
                  });
            });
        {
          std::lock_guard<std::mutex> lk(g_step_mu);
          g_step_giveup = giveup_copy;
        }
        if (fw.waited) {
          g_waits.fetch_add(1, std::memory_order_relaxed);
          g_wait_us_total.fetch_add(fw.waited_us, std::memory_order_relaxed);
          uint32_t prev = g_wait_us_max.load(std::memory_order_relaxed);
          while (fw.waited_us > prev &&
                 !g_wait_us_max.compare_exchange_weak(prev, fw.waited_us, std::memory_order_relaxed)) {
          }
          if (fw.hit_cap) g_capped.fetch_add(1, std::memory_order_relaxed);
          if (fw.gave_up) {
            g_gave_up.fetch_add(1, std::memory_order_relaxed);
            MwLog(mt::GaveUpLine(next_tick));
          }
        }
        // If remote next_tick arrived during the wait (or right as we pre-sent), drain it into the game's ring now.
        if (mt::ClassifyStep(v_wait, local_id, true, has_input) == mt::StepClass::kTable) {
          g_taken.fetch_add(uint32_t(MwTake(ctx, base, v_wait.match_id)), std::memory_order_relaxed);
        }
      } else if (cls == mt::StepClass::kBit) {
        // Already in time: reset give-up streak just as FrameWait would on an in-time frame.
        std::lock_guard<std::mutex> lk(g_step_mu);
        g_step_giveup.OnFrameWithoutWait(true);
      }
    }
  }

  bool skip_dup = rb_skip_store_send;
  if (!skip_dup && can_step_advance) {
    std::lock_guard<std::mutex> lk(g_step_mu);
    skip_dup = g_pre_send.WasPreSent(id_before, next_tick);
  }
  struct SkipGuard {
    bool armed;
    SkipGuard(bool on) : armed(on) {
      if (armed) {
        t_skip_pre_sent_store = true;
        t_skip_pre_sent_send = true;
      }
    }
    ~SkipGuard() {
      if (armed) {
        t_skip_pre_sent_store = false;
        t_skip_pre_sent_send = false;
      }
    }
  } skip_guard(skip_dup);

  __imp__sub_8242F6E0(ctx, base);
  doa4::rpo::rollback::OnMatchStepPost(base, rb_is_resim);

  if (rb_is_resim) return;

  const uint64_t id_after = MwLoad64(base, kMwNetmatch + mt::kNmMatchId);
  const uint32_t tick_after = MwLoad32(base, kMwNetmatch + mt::kNmTick);
  const uint32_t stall = MwLoad32(base, kMwNetmatch + mt::kNmStall);
  {
    std::lock_guard<std::mutex> lk(g_step_mu);
    g_pre_send.OnAdvanced(id_after, tick_after);
  }
  // Faster recovery on >4-packet burst loss: ask peer to resend after 2 stalled frames (33 ms) instead of 5 (83 ms).
  if (stall == 1 && cap_ms > 0 && v.state == 3 && id_after == id_before) {
    if (MwLoad32(base, kMwNetmatch + 68) > 1) MwStore32(base, kMwNetmatch + 68, 1);
  }

  const uint32_t delta = mt::StepTickDelta(id_before, id_after, tick_before, tick_after);
  g_ticks.fetch_add(delta, std::memory_order_relaxed);
  if (stall == 1) g_stalls.fetch_add(1, std::memory_order_relaxed);
  if (cls != mt::StepClass::kNone) {  // kNone counts in neither array
    g_step_ticks[size_t(cls)].fetch_add(delta, std::memory_order_relaxed);
    if (stall == 1) g_step_stalls[size_t(cls)].fetch_add(1, std::memory_order_relaxed);
  }
  std::lock_guard<std::mutex> l(g_latch_mu);
  g_latch.OnStep(fight);
}

namespace doa4::rpo::match {

void OnFightMainMtReseeded(uint8_t* base) {
  const bool in_room = doa4::rpo::gate::InRoom();
  if (!in_room) return;
  const bool custom_sync = doa4::rpo::gate::MatchCustomSync() || doa4::rpo::rollback::Active();
  const uint64_t match_id = MwLoad64(base, kMwNetmatch + kNmMatchId);
  bool resynced = false;
  bool locked = false;
  if (ShouldResyncSceneGenerator(in_room, custom_sync)) {
    const uint32_t netmatch_frame = MwLoad32(base, kMwNetmatch + kNmTick);
    DOA4_RB_ANNOUNCE(base + doa4::np::kSceneMt, doa4::np::kMtBytes);
    if (doa4::np::ResyncSceneGenerator(base + doa4::np::kMainMt, netmatch_frame, base + doa4::np::kSceneMt)) {
      resynced = true;
    } else {
      locked = true;
    }
  }
  std::optional<SceneGenSummary> finished;
  {
    std::lock_guard<std::mutex> lk(g_scene_gen_mu);
    finished = g_scene_gen.OnFightStep(match_id, custom_sync, resynced, locked);
  }
  if (finished) MwLog(SceneGenSyncLine(*finished));
}

void OnFrameTop(uint8_t* base, uint32_t /*now_ms: too coarse for the wait figures; this file's own clock is used*/) {
  // (1) K for the carrier, in or out of a room (a change reaches the carrier on the next send)
  live::SetMatchRepeats(ClampMatchRepeats(int(REXCVAR_GET(rpo_match_repeats))));
  // and the match table for Recv's guard (Task 7)
  live::SetMatchBlock(base + kMwNetmatch);
  // (2) the room gate the step hook reads
  const bool in_room = live::InRoom();
  g_in_room.store(in_room, std::memory_order_relaxed);
  MwFrame& f = MwState();
  // the guard's lines (Task 7), in or out of a room
  if (!f.guard_on_logged && live::MatchGuardOn()) {
    f.guard_on_logged = true;
    MwLog("match-guard on");
  }
  if (const std::optional<std::string> line = f.guard_line.Due(live::NonmemberInputs(), MwNowUs())) MwLog(*line);
  if (!in_room) {
    {
      std::lock_guard<std::mutex> l(g_latch_mu);
      g_latch.TakeForFrame(0);  // clears it
    }
    {
      std::lock_guard<std::mutex> lk(g_step_mu);
      g_step_giveup.Reset();
      g_pre_send.Reset();
    }
    {
      std::lock_guard<std::mutex> lk(g_spec_mu);
      g_spec_tracker.Reset();
    }
    std::optional<SceneGenSummary> finished_scene_gen;
    {
      std::lock_guard<std::mutex> lk(g_scene_gen_mu);
      finished_scene_gen = g_scene_gen.FinishAndReset();
    }
    if (finished_scene_gen) MwLog(SceneGenSyncLine(*finished_scene_gen));
    g_scope.store(0, std::memory_order_relaxed);
    g_cap_ms.store(0, std::memory_order_relaxed);
    MwDropStepCounts();
    f.have_last = false;
    f.window_started = false;
    f.second = MeterSecond{};
    f.state3_seen = false;
    f.fight_seen = false;
    f.end_resend.Reset();  // Task 8b
    live::ClearEnd();
    PublishBox(std::nullopt);  // match-box Task 1: no room, no box
    return;
  }
  Carrier* const carrier = live::MatchCarrier();  // nullptr only if the carrier stopped since InRoom: no wait then
  // (3) the view, the local id
  const int64_t now = MwNowUs();
  const NetmatchView v = ReadNetmatch(base + kMwNetmatch);
  {
    std::optional<SceneGenSummary> finished_scene_gen;
    {
      std::lock_guard<std::mutex> lk(g_scene_gen_mu);
      finished_scene_gen = g_scene_gen.FinishIfEnded(v.state, v.match_id);
    }
    if (finished_scene_gen) MwLog(SceneGenSyncLine(*finished_scene_gen));
  }
  const uint64_t local_id = MwLocalId(base);
  PublishBox(BoxMatchOf(v, local_id));  // match-box Task 1: none unless this copy fights this match
  if (!f.window_started) {
    f.window.Start(now);
    f.window_started = true;
    f.snapshot = carrier ? carrier->counters() : CarrierCounters{};
  }
  // (4) a new match id (0 included): a fresh give-up count and a fresh second (review F2: see the meter note at the
  // top). Before (5), so this frame's `frames` / `late` count in the new second. The old match's unfinished second is
  // dropped with no line.
  if (f.match_watch.Changed(v.match_id)) {
    // Frame N-1's steps (steps fold one frame late): the old match's last steps AND the step that started this match
    // (its stall, and with two steps a frame the second step's tick, are lost). So the first meter line after a
    // change has one frame fewer of steps than its `frames` (re-review M1; Task 8 reads that line with this in mind).
    MwDropStepCounts();
    f.second = MeterSecond{};
    f.state3_seen = false;
    f.fight_seen = false;
    f.snapshot = carrier ? carrier->counters() : CarrierCounters{};
    f.window.Start(now);
    f.window_started = true;
  }
  // (4b) Task 8b: a match end that waits for its end acks (rpo_match.h EndResend): the kept notice again. Every frame in
  // a room, whatever the scope and the wait's cvars (a select scene ends this way too); id 0 goes through it as well (the
  // game's end zeroes the state and the id together: the frame that gives kLeft), and only then is the notice forgotten.
  switch (f.end_resend.OnFrame(v.state, v.match_id)) {
    case EndResend::Act::kSend: {
      const int to = live::ResendEnd(v.match_id);
      if (f.end_line_watch.Changed(v.match_id)) MwLog(EndResendLine(to, v.match_id));
      break;
    }
    case EndResend::Act::kLeft:
      MwLog(EndLeftLine(f.end_resend.sent()));
      break;
    case EndResend::Act::kGaveUp:
      MwLog(EndGaveUpLine());
      break;
    case EndResend::Act::kNone:
      break;
  }
  if (v.match_id == 0) live::ClearEnd();
  // (5) frames, late
  ++f.second.frames;
  if (f.have_last && now - f.last_us > kMwLateUs) ++f.second.late;
  f.last_us = now;
  f.have_last = true;
  const LocalMember me = FindLocal(v, local_id);
  // (6) the role line
  if (f.role.Due(v.match_id, v.state)) {
    MwLog(RoleLine(me, v.members, local_id != 0 && local_id == live::Xuid()));
  }
  // (7) publish scope and cap for sub_8242F6E0 (send-before-wait runs inside sub_8242F6E0 rather than blocking before
  // local pad send at frame top).
  const int scope = ClampMatchScope(int(REXCVAR_GET(rpo_match_scope)));
  const int cap_ms = ClampMatchWaitMs(int(REXCVAR_GET(rpo_match_wait_ms)));
  bool fight = false;
  {
    std::lock_guard<std::mutex> l(g_latch_mu);
    (void)g_latch.TakeForFrame(scope);
    fight = g_latch.LastTakeWasFight();
  }
  g_scope.store(scope, std::memory_order_relaxed);
  g_cap_ms.store(cap_ms, std::memory_order_relaxed);
  // (8) fold wait metrics recorded inside sub_8242F6E0 since the last frame
  f.second.waits += g_waits.exchange(0, std::memory_order_relaxed);
  f.second.wait_us_total += g_wait_us_total.exchange(0, std::memory_order_relaxed);
  f.second.wait_us_max = std::max(f.second.wait_us_max, g_wait_us_max.exchange(0, std::memory_order_relaxed));
  f.second.capped += g_capped.exchange(0, std::memory_order_relaxed);
  f.second.gave_up += g_gave_up.exchange(0, std::memory_order_relaxed);
  // (9) the step hook's counts since the last frame
  f.second.ticks += g_ticks.exchange(0, std::memory_order_relaxed);
  f.second.stalls += g_stalls.exchange(0, std::memory_order_relaxed);
  f.second.taken += g_taken.exchange(0, std::memory_order_relaxed);
  for (size_t i = 0; i < 3; ++i) {
    f.second.t[i] += g_step_ticks[i].exchange(0, std::memory_order_relaxed);
    f.second.s[i] += g_step_stalls[i].exchange(0, std::memory_order_relaxed);
  }
  if (v.state == 3) f.state3_seen = true;
  if (fight) f.fight_seen = true;
  // (10) the meter's second
  if (f.window.Due(MwNowUs())) {
    const CarrierCounters now_counters = carrier ? carrier->counters() : CarrierCounters{};
    if (f.state3_seen) {
      f.second.rep_used = now_counters.repeats_used - f.snapshot.repeats_used;
      f.second.bundles_bad = now_counters.bundles_bad - f.snapshot.bundles_bad;
      MwLog(MeterLine(f.second, int(v.delay), f.fight_seen ? Scope::kFight : Scope::kSelect));
    }
    f.second = MeterSecond{};
    f.state3_seen = false;
    f.fight_seen = false;
    f.snapshot = now_counters;
  }
}

}  // namespace doa4::rpo::match
