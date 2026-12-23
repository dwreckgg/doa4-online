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

// The SDK's GetGpuTimingStats as D3D12CommandProcessor answers it (sdk command_processor_gpu_timing.cpp, "Always refresh
// live monotonic counters"): the last harvested window, with the running totals overwritten by live ones on every read.
struct FakeGpuTiming {
  struct Stats {
    double gpu_frame_ms = 0.0, gpu_thread_cpu_ms = 0.0, window_seconds = 0.0;
    uint64_t window_frames = 0, command_submissions = 0, window_submissions = 0, guest_swap_count = 0;
    bool gpu_timestamps_valid = false;
  };
  Stats snapshot;
  uint64_t live_swaps = 0;

  void Harvest(double gpu_ms, double seconds) {
    snapshot.gpu_frame_ms = gpu_ms;
    snapshot.gpu_thread_cpu_ms = 2.0;
    snapshot.window_seconds = seconds;
    snapshot.window_frames = 60;
    snapshot.window_submissions = 120;
    snapshot.guest_swap_count = live_swaps;
    snapshot.gpu_timestamps_valid = true;
  }
  // The guard's next poll: kLlsStatsPollSwaps swaps after the last one.
  Stats Read() {
    live_swaps += kLlsStatsPollSwaps;
    Stats out = snapshot;
    out.guest_swap_count = live_swaps;
    out.command_submissions = live_swaps * 2;
    return out;
  }
};

// A one-second window is polled about twice; both reads are one window, for stand-down and for re-arm.
static void TestLowLatencyRepeatedReadsAreOneWindow() {
  using T = LowLatencySyncGuard::Transition;
  LowLatencySyncGuard g;
  FakeGpuTiming gpu;
  gpu.Harvest(13.0, 1.001);
  CHECK(gpu.Read().guest_swap_count != gpu.Read().guest_swap_count);  // the totals do move between reads of one window
  for (int i = 0; i < 4; ++i) CHECK(g.RecordGpuStats(60, gpu.Read()) == T::kNone);
  CHECK(g.Allowed(60, false));
  // The next window, just as hot (only its length differs), is a second one.
  gpu.Harvest(13.0, 1.002);
  CHECK(g.RecordGpuStats(60, gpu.Read()) == T::kStoodDownGpu);
  CHECK(!g.Allowed(60, false));
  gpu.Harvest(8.0, 1.003);
  for (int i = 0; i < 4; ++i) CHECK(g.RecordGpuStats(60, gpu.Read()) == T::kNone);
  CHECK(!g.Allowed(60, false));
  gpu.Harvest(8.0, 1.004);
  CHECK(g.RecordGpuStats(60, gpu.Read()) == T::kRearmed);
  CHECK(g.Allowed(60, false));
}

struct SwapSample {
  int64_t dt_us, wait_us;
};

// Feeds `pattern` over and over; the 1-based swap at which the guard stands down, or 0 if it never does in `swaps`.
template <size_t N>
static uint32_t StandsDownAt(LowLatencySyncGuard& g, const SwapSample (&pattern)[N], uint32_t swaps, int32_t rate = 60) {
  for (uint32_t i = 0; i < swaps; ++i) {
    const SwapSample& s = pattern[i % N];
    if (g.RecordSwap(rate, true, s.dt_us, s.wait_us) == LowLatencySyncGuard::Transition::kStoodDownOverrun) return i + 1;
  }
  return 0;
}

// `slow` swaps of dt_us in every 60, the rest on time.
static uint32_t DroppedFramesStandDownAt(uint32_t slow, int64_t dt_us, uint32_t swaps) {
  LowLatencySyncGuard g;
  SwapSample second[60];
  for (uint32_t i = 0; i < 60; ++i) second[i] = i < slow ? SwapSample{dt_us, 13000} : SwapSample{16667, 13000};
  return StandsDownAt(g, second, swaps);
}

// A PC held just under 60 fps misses every frame by less than the overrun limit, or drops too few for 12 in 60.
static void TestLowLatencySustainedSlowRate() {
  constexpr uint32_t kTrip = kLlsSlowBlockSwaps * kLlsSlowBlocks;
  CHECK(kTrip == 600);
  for (const int32_t rate : {60, 120}) {
    LowLatencySyncGuard a, b, c;
    const SwapSample fps58[] = {{17200, 13000}}, fps55[] = {{18200, 13000}};
    CHECK(18200 < kLlsOverrunMinUs);  // below the per-frame limit: only the average shows it
    CHECK(StandsDownAt(a, fps58, 5000, rate) == kTrip);
    CHECK(!a.Allowed(rate, false));
    CHECK(a.reason() == LowLatencySyncGuard::StanddownReason::kFrameOverrun);
    CHECK(a.overrun_trips() == 1);
    CHECK(StandsDownAt(b, fps55, 5000, rate) == kTrip);
    // The limit itself is still accepted; one microsecond more is not.
    const SwapSample at_limit[] = {{kLlsSlowMeanUs, 13000}}, past_limit[] = {{kLlsSlowMeanUs + 1, 13000}};
    CHECK(StandsDownAt(c, at_limit, 5000, rate) == 0);
    LowLatencySyncGuard d;
    CHECK(StandsDownAt(d, past_limit, 5000, rate) == kTrip);
  }
  // Dropped (doubled) frames: one a second is 59 fps and stays; two, and eleven (one short of 12 in 60), do not.
  CHECK(DroppedFramesStandDownAt(1, 33334, 20000) == 0);
  CHECK(DroppedFramesStandDownAt(2, 33334, 20000) == kTrip);
  CHECK(DroppedFramesStandDownAt(kLlsOverrunLimit - 1, 33334, 20000) == kTrip);
  // A hitch too long to count (a load, a slow-motion frame) in every block does not start the count over.
  SwapSample hitches[kLlsSlowBlockSwaps];
  for (SwapSample& s : hitches) s = {18200, 13000};
  hitches[kLlsSlowBlockSwaps - 1] = {50000, 47000};
  LowLatencySyncGuard h;
  CHECK(StandsDownAt(h, hitches, 5000) == kTrip + 2);  // the two hitches before it are not counted
}

// What must not stand it down by the average.
static void TestLowLatencySlowRateFalseAlarms() {
  {  // The slowest healthy 300 swaps recorded (0.4.46 lag runs, a room pair at 60 Hz): 16758 us on average, uneven.
    LowLatencySyncGuard g;
    const SwapSample uneven[] = {{18400, 9000}, {15116, 9000}};
    CHECK(StandsDownAt(g, uneven, 20000) == 0);
  }
  {  // A 59 Hz display.
    LowLatencySyncGuard g;
    const SwapSample hz59[] = {{16949, 13000}};
    CHECK(StandsDownAt(g, hz59, 20000) == 0);
  }
  {  // The late frame waits on the GPU, its catch-up frame hardly does: both count, so the rate reads as the 60 it is.
    LowLatencySyncGuard g;
    const SwapSample catch_up[] = {{18400, 9000}, {14934, 2000}};
    CHECK(StandsDownAt(g, catch_up, 20000) == 0);
  }
  {  // A slow peer or the online pacer holds the frame outside the fence wait: not this sync's doing.
    LowLatencySyncGuard g;
    const SwapSample held[] = {{20000, 1500}};
    CHECK(StandsDownAt(g, held, 20000) == 0);
    // The fence wait that tells the two apart, on both sides of its limit.
    const SwapSample short_wait[] = {{17200, kLlsOverrunMinWaitUs - 1}}, long_wait[] = {{17200, kLlsOverrunMinWaitUs}};
    CHECK(StandsDownAt(g, short_wait, 20000) == 0);
    LowLatencySyncGuard h;
    CHECK(StandsDownAt(h, long_wait, 20000) == kLlsSlowBlockSwaps * kLlsSlowBlocks);
  }
  {  // Knockout slow motion is not a slow PC, however long it lasts.
    LowLatencySyncGuard g;
    const SwapSample slow_motion[] = {{50000, 47000}};
    CHECK(StandsDownAt(g, slow_motion, 2000) == 0);
  }
  {  // A hitch makes one slow block (each time); only blocks in a row count.
    LowLatencySyncGuard g;
    for (int burst = 0; burst < 4; ++burst) {
      const SwapSample hitch[] = {{40000, 20000}}, fine[] = {{16667, 13000}};
      CHECK(StandsDownAt(g, hitch, 6) == 0);
      CHECK(StandsDownAt(g, fine, 2 * kLlsSlowBlockSwaps - 6) == 0);
    }
    CHECK(6 * 40000 + 294 * 16667 > int64_t{kLlsSlowBlockSwaps} * kLlsSlowMeanUs);  // the hitch's block is a slow one
  }
}

// The average shares the overrun rule's cooldown and its two-trip latch, and starts afresh after a re-arm.
static void TestLowLatencySlowRateLatch() {
  using T = LowLatencySyncGuard::Transition;
  constexpr uint32_t kTrip = kLlsSlowBlockSwaps * kLlsSlowBlocks;
  LowLatencySyncGuard g;
  const SwapSample slow[] = {{17200, 13000}};
  CHECK(StandsDownAt(g, slow, kTrip) == kTrip);
  for (uint32_t i = 0; i + 1 < kLlsOverrunCooldownSwaps; ++i) CHECK(g.RecordSwap(60, false, 17200, 13000) == T::kNone);
  CHECK(g.RecordSwap(60, false, 17200, 13000) == T::kRearmed);
  CHECK(g.Allowed(60, false));
  CHECK(StandsDownAt(g, slow, 5000) == kTrip);
  CHECK(g.overrun_trips() == kLlsMaxOverrunTrips);
  for (uint32_t i = 0; i < kLlsOverrunCooldownSwaps * 2; ++i) (void)g.RecordSwap(60, false, 16667, 13000);
  CHECK(!g.Allowed(60, false));

  // A stand-down by the overrun rule drops the block it interrupted too: after the re-arm the count starts at swap 1.
  LowLatencySyncGuard h;
  const SwapSample overruns[] = {{25000, 13000}};
  CHECK(StandsDownAt(h, overruns, kTrip) == kLlsOverrunLimit);
  for (uint32_t i = 0; i < kLlsOverrunCooldownSwaps; ++i) (void)h.RecordSwap(60, false, 16667, 13000);
  CHECK(h.Allowed(60, false));
  CHECK(StandsDownAt(h, slow, 5000) == kTrip);
}

int main() {
  TestSpinBudget();
  TestSleepsAndTimeouts();
  TestTotals();
  TestLoaderWake();
  TestLowLatencyRatesAndDiscard();
  TestLowLatencyGpuStanddown();
  TestLowLatencyOverrunStanddown();
  TestLowLatencyRepeatedReadsAreOneWindow();
  TestLowLatencySustainedSlowRate();
  TestLowLatencySlowRateFalseAlarms();
  TestLowLatencySlowRateLatch();
  if (g_failures) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  return 0;
}
