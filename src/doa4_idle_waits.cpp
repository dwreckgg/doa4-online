// Idle waits instead of spin loops (issue #4, CPU heat): the hooks. Policy and counters: doa4_idle_wait.h. Design:
// notes/specs/2026-11-11-doa4-cpu-spin-fix-design.md. The switch doa4_idle_waits (doa4_cvars.cpp) is read once, when the
// app attaches the GPU command processor (OnPostSetup, before the guest's first thread runs); off = both spin loops as before.
//
// The D3D fence wait sub_8275A0B8 (measured on the main thread; the hook applies on any thread that calls it): its poll
// loop (loc_8275A150) calls sub_82761AB8 once per pass and stops when that returns 0 or the GPU-written value passes the
// target. sub_82761AB8's own 2000 check reads a KTHREAD word the SDK never writes (review: not a clock and not a pass
// count), so fewer passes change nothing guest-visible. Scope (review M4): while the thread is inside a fence wait, a
// nested sub_82761AB8 poll (the ring-space wait sub_827598B0, reached through sub_82759FC0) sleeps the same way; it polls
// a word the GPU side writes back too, and anything not covered costs the limit per sleep. After kFenceSpinPasses passes,
// each pass sleeps in
// CommandProcessor::WaitForGuestWriteProgress until the GPU side writes guest memory or kFenceSleepLimit. The progress value
// a sleep compares with is read at the end of the previous pass (or at the wait's start), before the guest's next check, so
// a write between that check and the sleep ends the sleep at once.
//
// Loader thread: doa4_app_hooks.cpp runs the guest loop verbatim and calls doa4_loader_idle_wait on its idle branch; the
// enqueue sub_823FC650 wakes it.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

#include <rex/gpu/unlocked/scene.h>
#include <rex/gpu/xenos_title_control.h>
#include <rex/logging/log_category.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>

#include "doa4_idle_wait.h"
#include "doa4_sdk.h"
#include "retail/rpo_rollback_runtime.h"
#include "rollback/rb_wait.h"

REX_EXTERN(__imp__sub_8275A0B8);
REX_EXTERN(__imp__sub_827598B0);
REX_EXTERN(__imp__sub_82759408);
REX_EXTERN(__imp__sub_8275B650);
REX_EXTERN(__imp__sub_82761AB8);
REX_EXTERN(__imp__sub_823FC650);

REXCVAR_DECLARE(bool, doa4_low_latency_sync);

namespace {
namespace iw = doa4::idle_wait;

std::atomic<bool> g_on{false};
std::atomic<rex::gpu::IXenosTitleControl*> g_cp{nullptr};

// ---- fence wait ----
thread_local iw::FenceWait* t_fence = nullptr;
thread_local uint32_t t_seen = 0;
thread_local iw::LowLatencySyncGuard t_lls_guard;
thread_local std::chrono::steady_clock::time_point t_lls_prev_return{};
thread_local uint32_t t_lls_swaps = 0;
std::mutex g_fence_totals_mu;
uint32_t g_fence_lines = 0;
std::atomic<uint64_t> g_limit_sleep_us_sum{0}, g_limit_sleep_us_max{0};  // limit sleeps since the last counters line

// ---- loader ----
constexpr uint32_t kLoaderIndex = 0x830ADB08;  // the ring's next index (u32); the ring's 16 entries follow, 12 bytes each
constexpr uint32_t kLoaderRing = 0x830ADB0C;   // state byte at +0: 0 free, 1 queued, 2 running, 3 done
std::mutex g_loader_mu;
std::condition_variable g_loader_cv;
uint64_t g_loader_kicks = 0;  // enqueues seen (under g_loader_mu)
iw::LoaderWake g_loader_wake;  // loader thread only

bool QueuedAtIndex(const uint8_t* base) {
  const uint32_t idx = rex::memory::load_and_swap<uint32_t>(base + kLoaderIndex);
  return idx < 16 && base[kLoaderRing + 12 * idx] == 1;
}
}  // namespace

// The app attaches the Xenos title control once, after the runtime is ready and before the guest runs.
extern "C" void doa4_idle_waits_attach(rex::gpu::IXenosTitleControl* cp) {
  const bool on = cp && rex::cvar::Query<bool>("doa4_idle_waits");
  g_cp.store(cp);
  g_on.store(on);
  REXLOG_INFO("[doa4][CPU] idle waits: {}", on ? "on (loader and GPU fence waits sleep)" : "off (the game's spin loops)");
}

extern "C" bool doa4_idle_waits_on() { return g_on.load(std::memory_order_relaxed); }

REX_HOOK_RAW(sub_8275A0B8) {
  const uint32_t lr = uint32_t(ctx.lr);
  const uint32_t dev = ctx.r3.u32;
  const bool is_swap_sync = (lr == 0x82765E6Cu && ctx.r4.u32 != 0);
  const bool lls_cvar = is_swap_sync && REXCVAR_GET(doa4_low_latency_sync);
  const int32_t active_rate = lls_cvar ? rex::gpu::unlocked::ActiveRate() : 60;
  bool used_lls = false;
  // 1-slot low-latency GPU sync in D3DDevice_Swap (60/120 fps, skipped during rollback GPU discard and auto-stood down
  // under heavy GPU/CPU load): wait on Frame K's fence directly instead of Frame K-1's without mutating the 2-slot ring
  // 0x8357A960..6B (preserving exact guest memory for lockstep/rollback digests).
  if (lls_cvar && t_lls_guard.Allowed(active_rate, doa4::rpo::rollback::GpuDiscardActive())) {
    const uint32_t idx = rex::memory::load_and_swap<uint32_t>(base + 0x8357A968u) & 1u;
    const uint32_t fk = rex::memory::load_and_swap<uint32_t>(base + 0x8357A960u + ((idx ^ 1u) * 4u));
    if (fk != 0) {
      rex::memory::store_and_swap<uint32_t>(base + ctx.r4.u32, fk);
      used_lls = true;
    }
  }
  const auto lls_enter = lls_cvar ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
  rex::gpu::IXenosTitleControl* cp = g_on.load(std::memory_order_relaxed) ? g_cp.load(std::memory_order_relaxed) : nullptr;
  auto record_lls_after_wait = [&]() {
    if (!lls_cvar || !iw::LowLatencySyncGuard::RateSupported(active_rate)) return;
    const auto now = std::chrono::steady_clock::now();
    const int64_t wait_us = std::chrono::duration_cast<std::chrono::microseconds>(now - lls_enter).count();
    const int64_t dt_us = t_lls_prev_return.time_since_epoch().count() != 0
                              ? std::chrono::duration_cast<std::chrono::microseconds>(now - t_lls_prev_return).count()
                              : 0;
    t_lls_prev_return = now;
    const auto tr = t_lls_guard.RecordSwap(active_rate, used_lls, dt_us, wait_us);
    if (tr == iw::LowLatencySyncGuard::Transition::kStoodDownOverrun) {
      REXLOG_INFO("[doa4][SYNC] low-latency sync stood down to 2-slot (sustained frame overruns at {} fps; trip {}/{})",
                  active_rate, t_lls_guard.overrun_trips(), iw::kLlsMaxOverrunTrips);
    } else if (tr == iw::LowLatencySyncGuard::Transition::kRearmed) {
      REXLOG_INFO("[doa4][SYNC] low-latency sync re-armed after cooldown ({} fps)", active_rate);
    }
    if (++t_lls_swaps >= iw::kLlsStatsPollSwaps) {
      t_lls_swaps = 0;
      rex::gpu::IXenosTitleControl* const stats_cp = g_cp.load(std::memory_order_relaxed);
      rex::pace_stats::GpuTimingStats stats{};
      if (stats_cp && stats_cp->GetGpuTimingStats(&stats)) {
        const auto gtr = t_lls_guard.RecordGpuStats(active_rate, stats.gpu_timestamps_valid, stats.guest_swap_count,
                                                    stats.window_frames, stats.gpu_frame_ms, stats.gpu_thread_cpu_ms);
        if (gtr == iw::LowLatencySyncGuard::Transition::kStoodDownGpu) {
          REXLOG_INFO(
              "[doa4][SYNC] low-latency sync stood down to 2-slot (gpu={:.2f} ms, gpu_thread={:.2f} ms at {} fps)",
              stats.gpu_frame_ms, stats.gpu_thread_cpu_ms, active_rate);
        } else if (gtr == iw::LowLatencySyncGuard::Transition::kRearmed) {
          REXLOG_INFO("[doa4][SYNC] low-latency sync re-armed (gpu={:.2f} ms, gpu_thread={:.2f} ms at {} fps)",
                      stats.gpu_frame_ms, stats.gpu_thread_cpu_ms, active_rate);
        }
      }
    }
  };
  if (!cp) {
    __imp__sub_8275A0B8(ctx, base);
    record_lls_after_wait();
    return;
  }
  iw::FenceWait wait;
  iw::FenceWait* const outer = t_fence;
  const uint32_t outer_seen = t_seen;
  t_fence = &wait;
  __imp__sub_8275A0B8(ctx, base);
  t_fence = outer;
  t_seen = outer_seen;
  record_lls_after_wait();
  // sub_8275A3D8 follows sub_8275A0B8 with a bare spin `while (dev[0xa3f] != 0) {}`; sleep on GPU progress here so
  // that spin exits immediately on iteration 0 instead of burning 100% CPU.
  if (lr == 0x8275A43Cu && dev != 0) {
    uint32_t spins = 0;
    while (rex::memory::load_and_swap<uint32_t>(base + dev + 10492u) != 0) {
      if (++spins > iw::kFenceSpinPasses) {
        const uint32_t seen = cp->GuestWriteProgress();
        if (rex::memory::load_and_swap<uint32_t>(base + dev + 10492u) == 0) break;
        cp->WaitForGuestWriteProgress(seen, static_cast<uint32_t>(iw::kFenceSleepLimit.count()));
      }
    }
  }
  thread_local iw::FenceTotals t_totals;
  if (t_totals.Add(wait)) {
    std::lock_guard lk(g_fence_totals_mu);
    const iw::FenceTotals& t = t_totals;
    // The first line and every 100th: the counters; a fence passed right after a time-limit wake means a GPU-side write
    // woke nobody (a missing NoteGuestWrite site). Lines are every 600 waits (~5 s at 120 waits/s).
    const uint64_t limit_sum = g_limit_sleep_us_sum.exchange(0, std::memory_order_relaxed);
    const uint64_t limit_max = g_limit_sleep_us_max.exchange(0, std::memory_order_relaxed);
    if (g_fence_lines++ % 100 == 0 || t.ended_after_timeout) {
      REXLOG_INFO("[doa4][CPU] fence waits: {}, {} slept ({} sleeps, {} ended by the {} us limit: avg {} us, max {} us), "
                  "{} passed right after a limit wake",
                  t.waits, t.waits_slept, t.sleeps, t.timeouts, iw::kFenceSleepLimit.count(),
                  t.timeouts ? limit_sum / t.timeouts : 0, limit_max, t.ended_after_timeout);
    }
    t_totals.Reset();
  }
}

namespace {
struct FenceWaitScope {
  iw::FenceWait wait;
  iw::FenceWait* outer = nullptr;
  uint32_t outer_seen = 0;
  bool armed = false;
  FenceWaitScope() {
    if (!t_fence && g_on.load(std::memory_order_relaxed) && g_cp.load(std::memory_order_relaxed)) {
      outer = t_fence;
      outer_seen = t_seen;
      t_fence = &wait;
      armed = true;
    }
  }
  ~FenceWaitScope() {
    if (armed) {
      t_fence = outer;
      t_seen = outer_seen;
    }
  }
};
}  // namespace

// Cover the other three D3D spin-wait callers of sub_82761AB8 (ring-space wait, chunk-ring wrap, EndTiling L2 unlock).
REX_HOOK_RAW(sub_827598B0) {
  FenceWaitScope scope;
  __imp__sub_827598B0(ctx, base);
}

REX_HOOK_RAW(sub_82759408) {
  FenceWaitScope scope;
  __imp__sub_82759408(ctx, base);
}

REX_HOOK_RAW(sub_8275B650) {
  FenceWaitScope scope;
  __imp__sub_8275B650(ctx, base);
}

REX_HOOK_RAW(sub_82761AB8) {
  __imp__sub_82761AB8(ctx, base);
  iw::FenceWait* const wait = t_fence;
  if (!wait) return;  // not inside a fence wait (another caller), or idle waits off
  rex::gpu::IXenosTitleControl* const cp = g_cp.load(std::memory_order_relaxed);
  if (!cp) return;
  if (ctx.r3.u32 != 0 && wait->PassShouldSleep()) {  // r3 == 0 ends the guest's loop: no sleep then
    const auto t0 = std::chrono::steady_clock::now();
    bool moved;
    {
      DOA4_RB_WAIT(4);  // rollback exe: a counted wait (T14 site 4), the sleep only
      moved = cp->WaitForGuestWriteProgress(t_seen, static_cast<uint32_t>(iw::kFenceSleepLimit.count()));
    }
    wait->Slept(moved);
    if (!moved) {  // the real length of a limit sleep: the limit is a timeout at the process's timer resolution (review M3)
      const uint64_t us = uint64_t(
          std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
      g_limit_sleep_us_sum.fetch_add(us, std::memory_order_relaxed);
      uint64_t prev = g_limit_sleep_us_max.load(std::memory_order_relaxed);
      while (us > prev && !g_limit_sleep_us_max.compare_exchange_weak(prev, us, std::memory_order_relaxed)) {
      }
    }
  }
  if (wait->ShouldCaptureProgress()) {
    t_seen = cp->GuestWriteProgress();  // before the guest's next check (only from pass kFenceSpinPasses onward)
  }
}

// The enqueue: under the loader's critical section it puts a job in a free slot with state 1 (r3 = the slot, or -1).
REX_HOOK_RAW(sub_823FC650) {
  __imp__sub_823FC650(ctx, base);
  if (!g_on.load(std::memory_order_relaxed)) return;
  {
    std::lock_guard lk(g_loader_mu);
    ++g_loader_kicks;
  }
  g_loader_cv.notify_one();
}

extern "C" void doa4_loader_idle_wait(uint8_t* base) {
  // Rollback exe: a counted wait (T14 site 6, ledger R182). The scope is declared before the lock, so its leave (where
  // a cut gate holds the thread, T14 fix 1, ledger R190) runs after lk's unlock and never with g_loader_mu held. Inside
  // it beyond the sleep: the lock, the `seen` read, the predicate (two guest loads, no store) and Slept (a loader-thread
  // host counter): host only, no guest store, no guest call.
  DOA4_RB_WAIT(6);
  std::unique_lock lk(g_loader_mu);
  const uint64_t seen = g_loader_kicks;
  // The slot peek closes the window between the guest's check (under its critical section) and this lock: an enqueue in
  // it is seen here even though its kick was counted before `seen` was read.
  const bool woken =
      g_loader_cv.wait_for(lk, iw::kLoaderSleepLimit, [&] { return g_loader_kicks != seen || QueuedAtIndex(base); });
  g_loader_wake.Slept(woken);
}

// The missed-wake count can include a job enqueued just as the limit fired (its kick not counted yet when the sleep ended):
// a diagnostic count, never a decision (review M5).
extern "C" void doa4_loader_ran_job() {
  if (g_loader_wake.Pass(true)) {
    const uint32_t n = g_loader_wake.missed();
    if (n == 1 || n % 100 == 0) {
      REXLOG_INFO("[doa4][CPU] loader: a job waited for the {} ms limit ({} so far): a writer of the ring other than the "
                  "enqueue sub_823FC650",
                  iw::kLoaderSleepLimit.count(), n);
    }
  }
}
