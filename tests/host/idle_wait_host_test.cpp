// Host test for src/doa4_idle_wait.h (the idle-wait policy and counters). Built and run by run_idle_wait_test.bat.

#include "../../src/doa4_idle_wait.h"

#include <cstdio>

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

using namespace doa4::idle_wait;

// The first kFenceSpinPasses passes poll (a short GPU wait never sleeps); every later pass sleeps.
static void TestSpinBudget() {
  CHECK(kFenceSpinPasses == 2000);
  FenceWait w;
  bool any_early_sleep = false;
  for (uint32_t i = 0; i < kFenceSpinPasses; ++i) any_early_sleep |= w.PassShouldSleep();
  CHECK(!any_early_sleep);
  CHECK(w.PassShouldSleep());  // pass 2001
  CHECK(w.PassShouldSleep());  // and every one after
}

// Sleep counting, and "ended after a timeout" follows the LAST sleep only.
static void TestSleepsAndTimeouts() {
  FenceWait w;
  CHECK(!w.EndedAfterTimeout());  // no sleep at all
  w.Slept(false);
  CHECK(w.sleeps() == 1);
  CHECK(w.timeouts() == 1);
  CHECK(w.EndedAfterTimeout());
  w.Slept(true);  // a later sleep woken by a write: the fence passed after a wake, not a timeout
  CHECK(w.sleeps() == 2);
  CHECK(w.timeouts() == 1);
  CHECK(!w.EndedAfterTimeout());
  w.Slept(false);
  CHECK(w.EndedAfterTimeout());
}

// Totals: a line every kFenceLogEvery waits, with the sums of what the waits counted.
static void TestTotals() {
  FenceTotals t;
  bool due_early = false;
  for (uint32_t i = 0; i + 1 < kFenceLogEvery; ++i) {
    FenceWait w;
    if (i % 2 == 0) {
      w.Slept(true);
      w.Slept(false);
    }
    due_early |= t.Add(w);
  }
  CHECK(!due_early);
  CHECK(t.waits == kFenceLogEvery - 1);
  CHECK(t.waits_slept == kFenceLogEvery / 2);  // i = 0, 2, ..., 598: 300 waits
  CHECK(t.sleeps == kFenceLogEvery);           // 2 each
  CHECK(t.timeouts == kFenceLogEvery / 2);
  CHECK(t.ended_after_timeout == kFenceLogEvery / 2);
  FenceWait last;
  CHECK(t.Add(last));  // the 600th
  t.Reset();
  CHECK(t.waits == 0 && t.sleeps == 0 && t.ended_after_timeout == 0);
}

// The loader: a job found right after a sleep that timed out is a missed wake-up; after a notified sleep, or with no
// sleep, it is not; an idle pass after a timeout is not either (nothing was missed).
static void TestLoaderWake() {
  LoaderWake l;
  CHECK(!l.Pass(true));  // a job with no sleep before it
  l.Slept(true);
  CHECK(!l.Pass(true));  // woken by the enqueue
  l.Slept(false);
  CHECK(!l.Pass(false));  // timed out, and still nothing queued: fine
  l.Slept(false);
  CHECK(l.Pass(true));  // timed out, and a job was waiting: missed
  CHECK(l.missed() == 1);
  CHECK(!l.Pass(true));  // the next job right after (no sleep between) is not counted again
  CHECK(l.missed() == 1);
}

// Low-latency sync guard: rate gating (60 and 120 only; 0/unlocked, 180, 240 off) and rollback GPU discard gating.
static void TestLowLatencyRatesAndDiscard() {
  LowLatencySyncGuard g;
  CHECK(g.Allowed(60, false));
  CHECK(g.Allowed(120, false));
  CHECK(!g.Allowed(0, false));    // 0 = unlocked/unlimited (240 Hz slots)
  CHECK(!g.Allowed(180, false));
  CHECK(!g.Allowed(240, false));
  CHECK(!g.Allowed(60, true));    // rollback resim GPU discard active
  CHECK(!g.Allowed(120, true));
}

// GPU load stand-down and hysteresis re-arm (60 fps and 120 fps), with snapshot deduplication.
static void TestLowLatencyGpuStanddown() {
  LowLatencySyncGuard g;
  // Duplicate snapshot swap count does not count twice.
  CHECK(g.RecordGpuStats(60, true, 60, 60, 13.0, 2.0) == LowLatencySyncGuard::Transition::kNone);
  CHECK(g.RecordGpuStats(60, true, 60, 60, 13.0, 2.0) == LowLatencySyncGuard::Transition::kNone);
  CHECK(g.Allowed(60, false));
  // Second distinct hot window trips GPU stand-down.
  CHECK(g.RecordGpuStats(60, true, 120, 60, 12.0, 2.0) == LowLatencySyncGuard::Transition::kStoodDownGpu);
  CHECK(!g.Allowed(60, false));
  CHECK(g.reason() == LowLatencySyncGuard::StanddownReason::kGpuLoad);
  // Hysteresis band (9.0 < gpu_ms < 11.5) stays stood down (no flapping).
  CHECK(g.RecordGpuStats(60, true, 180, 60, 10.0, 2.0) == LowLatencySyncGuard::Transition::kNone);
  CHECK(g.RecordGpuStats(60, true, 240, 60, 10.0, 2.0) == LowLatencySyncGuard::Transition::kNone);
  CHECK(!g.Allowed(60, false));
  // Two distinct cool windows (<= 9.0 ms) re-arm.
  CHECK(g.RecordGpuStats(60, true, 300, 60, 8.5, 2.0) == LowLatencySyncGuard::Transition::kNone);
  CHECK(g.RecordGpuStats(60, true, 360, 60, 8.0, 2.0) == LowLatencySyncGuard::Transition::kRearmed);
  CHECK(g.Allowed(60, false));

  // 120 fps ignores normal ~6-7 ms gpu_thread_cpu_ms (MakePredicted + SlotTarget wait after real present),
  // but stands down on hardware gpu_frame_ms >= 5.5 ms (rearm <= 4.0 ms) or gpu_thread_cpu_ms >= 11.5 ms.
  CHECK(g.RecordGpuStats(120, true, 400, 60, 1.5, 6.8) == LowLatencySyncGuard::Transition::kNone);
  CHECK(g.RecordGpuStats(120, true, 410, 60, 1.5, 7.2) == LowLatencySyncGuard::Transition::kNone);
  CHECK(g.Allowed(120, false));
  CHECK(g.RecordGpuStats(120, true, 420, 60, 5.8, 6.5) == LowLatencySyncGuard::Transition::kNone);
  CHECK(g.RecordGpuStats(120, true, 480, 60, 5.6, 6.5) == LowLatencySyncGuard::Transition::kStoodDownGpu);
  CHECK(!g.Allowed(120, false));
  CHECK(g.RecordGpuStats(120, true, 540, 60, 4.5, 6.0) == LowLatencySyncGuard::Transition::kNone);  // still > 4.0
  CHECK(g.RecordGpuStats(120, true, 600, 60, 3.5, 6.0) == LowLatencySyncGuard::Transition::kNone);
  CHECK(g.RecordGpuStats(120, true, 660, 60, 3.5, 6.0) == LowLatencySyncGuard::Transition::kRearmed);
  CHECK(g.Allowed(120, false));
}

// Frame-time overrun stand-down: ignores KO slow-mo (50 ms), loading stalls, and pure CPU/network waits (< 4 ms fence
// wait); trips on sustained 18.5..42 ms GPU-bound overruns and latches off after 2 trips.
static void TestLowLatencyOverrunStanddown() {
  LowLatencySyncGuard g;
  // 20 frames of 50 ms KO slow-motion must NEVER trip stand-down.
  for (int i = 0; i < 20; ++i) {
    CHECK(g.RecordSwap(60, true, 50000, 47000) == LowLatencySyncGuard::Transition::kNone);
  }
  // 20 frames of network stall (25 ms dt, but only 1.5 ms GPU fence wait) must NEVER trip stand-down.
  for (int i = 0; i < 20; ++i) {
    CHECK(g.RecordSwap(60, true, 25000, 1500) == LowLatencySyncGuard::Transition::kNone);
  }
  CHECK(g.Allowed(60, false));
  // 11 overruns is still below the 12-of-60 threshold.
  for (uint32_t i = 0; i + 1 < kLlsOverrunLimit; ++i) {
    CHECK(g.RecordSwap(60, true, 21000, 15000) == LowLatencySyncGuard::Transition::kNone);
  }
  CHECK(g.Allowed(60, false));
  // 12th overrun trips stand-down (trip 1).
  CHECK(g.RecordSwap(60, true, 21000, 15000) == LowLatencySyncGuard::Transition::kStoodDownOverrun);
  CHECK(!g.Allowed(60, false));
  CHECK(g.overrun_trips() == 1);
  // Cooldown re-arms once after kLlsOverrunCooldownSwaps.
  for (uint32_t i = 0; i + 1 < kLlsOverrunCooldownSwaps; ++i) {
    CHECK(g.RecordSwap(60, false, 16667, 14000) == LowLatencySyncGuard::Transition::kNone);
  }
  CHECK(g.RecordSwap(60, false, 16667, 14000) == LowLatencySyncGuard::Transition::kRearmed);
  CHECK(g.Allowed(60, false));
  // Second trip latches off permanently for the session (never oscillates).
  for (uint32_t i = 0; i + 1 < kLlsOverrunLimit; ++i) {
    CHECK(g.RecordSwap(60, true, 21000, 15000) == LowLatencySyncGuard::Transition::kNone);
  }
  CHECK(g.RecordSwap(60, true, 21000, 15000) == LowLatencySyncGuard::Transition::kStoodDownOverrun);
  CHECK(g.overrun_trips() == kLlsMaxOverrunTrips);
  for (uint32_t i = 0; i < kLlsOverrunCooldownSwaps * 2; ++i) {
    CHECK(g.RecordSwap(60, false, 16667, 14000) == LowLatencySyncGuard::Transition::kNone);
  }
  CHECK(!g.Allowed(60, false));
}

int main() {
  TestSpinBudget();
  TestSleepsAndTimeouts();
  TestTotals();
  TestLoaderWake();
  TestLowLatencyRatesAndDiscard();
  TestLowLatencyGpuStanddown();
  TestLowLatencyOverrunStanddown();
  if (g_failures) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  return 0;
}
