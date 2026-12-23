// Idle waits instead of spin loops (issue #4, CPU heat; notes/specs/2026-11-11-doa4-cpu-spin-fix-design.md). The two guest
// loops that held a host core each:
// - the loader thread (sub_823FC5A0): a pass that finds no queued job now sleeps until the enqueue (sub_823FC650) wakes it
//   or kLoaderSleepLimit passes;
// - the main thread's D3D fence wait (sub_8275A0B8, one sub_82761AB8 call per poll pass): after kFenceSpinPasses passes a
//   pass sleeps until the GPU side writes guest memory (CommandProcessor::WaitForGuestWriteProgress) or kFenceSleepLimit.
// The guest code still makes every check it made; only the host time between checks changes.
// This header holds the policy and the counters (header-only, free of the SDK, for tests/host/idle_wait_host_test.cpp).

#pragma once

#include <bit>
#include <chrono>
#include <cstdint>
#include <initializer_list>

namespace doa4::idle_wait {

inline constexpr uint32_t kFenceSpinPasses = 2000;                 // ~25-40 us of polling before the first sleep
inline constexpr std::chrono::microseconds kFenceSleepLimit{1000};  // a missed wake-up costs at most this
inline constexpr std::chrono::milliseconds kLoaderSleepLimit{5};    // likewise for the loader
inline constexpr uint32_t kFenceLogEvery = 600;                     // fence waits per counters line

// Low-latency 1-slot GPU sync auto-standdown policy (doa4_low_latency_sync).
// Serializing CPU + GPU inside one 16.67 ms budget saves ~15 ms on fast/mid PCs, but a slow GPU or high resolution
// scale can push CPU + GPU past 16.67 ms (or push 120 FPS's +8.33 ms predicted slot past the next vblank). This guard
// stands down to 2-slot sync automatically under sustained GPU load or missed 60 Hz frames.
inline constexpr double kLlsGpuStanddown60Ms = 11.5;   // >= 11.5 ms GPU busy/thread time at 60 fps -> stand down
inline constexpr double kLlsGpuRearm60Ms = 9.0;        // <= 9.0 ms -> safe to re-arm
inline constexpr double kLlsGpuStanddown120Ms = 5.5;   // >= 5.5 ms at 120 fps threatens +8.33 ms predicted slot
inline constexpr double kLlsGpuRearm120Ms = 4.0;       // <= 4.0 ms -> safe to re-arm at 120 fps
inline constexpr uint32_t kLlsGpuMinFrames = 10;       // ignore tiny/boot timing windows
inline constexpr uint32_t kLlsGpuHotWindows = 2;       // consecutive hot stats windows before GPU stand-down
inline constexpr uint32_t kLlsGpuRearmWindows = 2;     // consecutive cool stats windows before GPU re-arm
inline constexpr uint32_t kLlsStatsPollSwaps = 30;     // poll GetGpuTimingStats every ~0.5 s at 60 fps
inline constexpr int64_t kLlsOverrunMinUs = 18500;     // > 18.5 ms misses 60 Hz 16.67 ms cadence
inline constexpr int64_t kLlsOverrunMaxUs = 42000;     // <= 42 ms excludes 50 ms KO slow-mo and loading/alt-tab stalls
inline constexpr int64_t kLlsOverrunMinWaitUs = 4000;  // >= 4 ms fence wait excludes pure CPU/network stalls
inline constexpr uint32_t kLlsOverrunWindow = 60;      // 1 s sliding swap window
inline constexpr uint32_t kLlsOverrunLimit = 12;       // >= 12 overruns in 60 swaps -> stand down
inline constexpr int64_t kLlsNominalSwapUs = 16667;    // one guest frame at 60 Hz (the guest runs at 60 at every host rate)
inline constexpr int64_t kLlsSlowMeanUs = 17000;       // a block averaging more is too slow (58.8 fps; a 59 Hz display is 16949)
inline constexpr uint32_t kLlsSlowBlockSwaps = 300;    // 5 s; the slowest healthy block recorded averaged 16758 us
inline constexpr uint32_t kLlsSlowBlocks = 2;          // consecutive slow blocks before stand-down (one hitch is one block)
inline constexpr uint32_t kLlsOverrunCooldownSwaps = 3600;  // 60 s before one retry after overrun stand-down
inline constexpr uint32_t kLlsMaxOverrunTrips = 2;     // latch off for session after 2 overrun trips (no oscillation)

// One fence wait (one call of sub_8275A0B8) on one thread.
class FenceWait {
 public:
  // Called once per poll pass (the guest's check failed). True when this pass should sleep.
  bool PassShouldSleep() { return ++passes_ > kFenceSpinPasses; }
  // True once pass kFenceSpinPasses completes (right before the guest's check preceding the first sleep) and on every
  // sleeping pass after: skips redundant cross-core guest_write_progress() reads on spin passes 1..kFenceSpinPasses-1.
  bool ShouldCaptureProgress() const { return passes_ >= kFenceSpinPasses; }
  // A sleep ended: `moved` = the GPU side wrote guest memory (false: the time limit passed).
  void Slept(bool moved) {
    ++sleeps_;
    last_timed_out_ = !moved;
    if (!moved) ++timeouts_;
  }
  uint32_t sleeps() const { return sleeps_; }
  uint32_t timeouts() const { return timeouts_; }
  // The fence passed right after a sleep that ended by the time limit: the write that passed it woke nobody (a write
  // site without NoteGuestWrite, or a writer the SDK does not know).
  bool EndedAfterTimeout() const { return sleeps_ > 0 && last_timed_out_; }

 private:
  uint32_t passes_ = 0, sleeps_ = 0, timeouts_ = 0;
  bool last_timed_out_ = false;
};

// Totals over many fence waits, for one counters line every kFenceLogEvery waits.
struct FenceTotals {
  uint32_t waits = 0, waits_slept = 0, sleeps = 0, timeouts = 0, ended_after_timeout = 0;
  // Adds a finished wait; true when a line is due (then the caller logs and calls Reset).
  bool Add(const FenceWait& w) {
    ++waits;
    if (w.sleeps()) ++waits_slept;
    sleeps += w.sleeps();
    timeouts += w.timeouts();
    if (w.EndedAfterTimeout()) ++ended_after_timeout;
    return waits >= kFenceLogEvery;
  }
  void Reset() { *this = FenceTotals{}; }
};

// The loader's idle sleeps: a job found right after a sleep that ended by the time limit means the enqueue that queued
// it woke nobody (another writer of the ring than sub_823FC650).
class LoaderWake {
 public:
  // A sleep ended: `woken` = notified or the slot was seen queued (false: the time limit passed).
  void Slept(bool woken) { last_timed_out_ = !woken; }
  // A pass ran (`ran_job`). True when that job had waited for the time limit (a missed wake-up).
  bool Pass(bool ran_job) {
    const bool missed = ran_job && last_timed_out_;
    last_timed_out_ = false;  // one pass per sleep: the next pass is judged by its own sleep
    if (missed) ++missed_;
    return missed;
  }
  uint32_t missed() const { return missed_; }

 private:
  bool last_timed_out_ = false;
  uint32_t missed_ = 0;
};

// Auto-standdown guard for 1-slot low-latency GPU sync (D3DDevice_Swap).
// Owned by the guest main thread inside sub_8275A0B8 (lr == 0x82765E6C). Pure policy, unit-tested standalone.
class LowLatencySyncGuard {
 public:
  enum class StanddownReason : uint8_t { kNone = 0, kGpuLoad = 1, kFrameOverrun = 2 };
  enum class Transition : uint8_t { kNone = 0, kStoodDownGpu = 1, kStoodDownOverrun = 2, kRearmed = 3 };

  static constexpr bool RateSupported(int32_t active_rate) { return active_rate == 60 || active_rate == 120; }

  bool Allowed(int32_t active_rate, bool gpu_discard) const {
    return !gpu_discard && RateSupported(active_rate) && !stood_down_;
  }

  bool stood_down() const { return stood_down_; }
  StanddownReason reason() const { return reason_; }
  uint32_t overruns() const { return overruns_; }
  uint32_t overrun_trips() const { return overrun_trips_; }

  // Called once after each D3DDevice_Swap fence wait (lr == 0x82765E6C) returns.
  // dt_return_us: wall time since the previous D3DDevice_Swap fence wait returned (<= 0 on the first frame).
  // wait_us: wall time spent inside this sub_8275A0B8 call.
  Transition RecordSwap(int32_t active_rate, bool used_low_latency, int64_t dt_return_us, int64_t wait_us) {
    if (!RateSupported(active_rate)) return Transition::kNone;
    if (stood_down_) {
      if (reason_ == StanddownReason::kFrameOverrun && overrun_trips_ < kLlsMaxOverrunTrips) {
        if (++cooldown_swaps_ >= kLlsOverrunCooldownSwaps) {
          stood_down_ = false;
          reason_ = StanddownReason::kNone;
          cooldown_swaps_ = 0;
          ResetOverrunWindow();
          return Transition::kRearmed;
        }
      }
      return Transition::kNone;
    }
    if (!used_low_latency || dt_return_us <= 0) return Transition::kNone;

    const uint8_t is_overrun = (dt_return_us > kLlsOverrunMinUs && dt_return_us <= kLlsOverrunMaxUs &&
                                wait_us >= kLlsOverrunMinWaitUs)
                                   ? 1u
                                   : 0u;
    overruns_ -= win_[win_pos_];
    win_[win_pos_] = is_overrun;
    overruns_ += is_overrun;
    win_pos_ = (win_pos_ + 1u) % kLlsOverrunWindow;
    const bool too_slow = RecordRate(dt_return_us, wait_us);

    if (overruns_ >= kLlsOverrunLimit || too_slow) {
      stood_down_ = true;
      reason_ = StanddownReason::kFrameOverrun;
      ++overrun_trips_;
      cooldown_swaps_ = 0;
      ResetOverrunWindow();
      return Transition::kStoodDownOverrun;
    }
    return Transition::kNone;
  }

  // Called periodically with what IXenosTitleControl::GetGpuTimingStats answered (rex::pace_stats::GpuTimingStats; a
  // template because this header has no SDK include). Its running totals (guest_swap_count, command_submissions) are
  // live and move on every read, so the window is told apart by its own measurements. The Vulkan backend never sets
  // gpu_timestamps_valid: there RecordSwap is the only rule.
  template <class Stats>
  Transition RecordGpuStats(int32_t active_rate, const Stats& s) {
    uint64_t window_id = s.window_submissions;
    for (const double measured : {s.window_seconds, s.gpu_frame_ms, s.gpu_thread_cpu_ms}) {
      window_id = window_id * 0x100000001B3u ^ std::bit_cast<uint64_t>(measured);
    }
    return RecordGpuStats(active_rate, s.gpu_timestamps_valid, window_id, s.window_frames, s.gpu_frame_ms,
                          s.gpu_thread_cpu_ms);
  }

  // window_id: the same for every read of one harvested GPU timing window, so each window counts once.
  Transition RecordGpuStats(int32_t active_rate, bool timestamps_valid, uint64_t window_id, uint64_t window_frames,
                            double gpu_frame_ms, double gpu_thread_cpu_ms) {
    if (!timestamps_valid || window_frames < kLlsGpuMinFrames || !RateSupported(active_rate)) {
      return Transition::kNone;
    }
    if (window_id == last_window_id_) return Transition::kNone;
    last_window_id_ = window_id;

    // At 120 fps, gpu_thread_cpu_ms includes post-present MakePredicted and high-res SlotTarget waits (~5-7 ms on fast
    // PCs) that run after the real frame is already on screen; gate 120 fps tightly on hardware gpu_frame_ms (5.5/4.0 ms)
    // and keep the 60 Hz ceiling (11.5/9.0 ms) for gpu_thread_cpu_ms.
    const double gpu_standdown_ms = active_rate == 120 ? kLlsGpuStanddown120Ms : kLlsGpuStanddown60Ms;
    const double gpu_rearm_ms = active_rate == 120 ? kLlsGpuRearm120Ms : kLlsGpuRearm60Ms;
    const bool is_hot = (gpu_frame_ms >= gpu_standdown_ms) || (gpu_thread_cpu_ms >= kLlsGpuStanddown60Ms);
    const bool is_cool = (gpu_frame_ms <= gpu_rearm_ms) && (gpu_thread_cpu_ms <= kLlsGpuRearm60Ms);

    if (!stood_down_) {
      if (is_hot) {
        if (++hot_windows_ >= kLlsGpuHotWindows) {
          stood_down_ = true;
          reason_ = StanddownReason::kGpuLoad;
          hot_windows_ = 0;
          cool_windows_ = 0;
          ResetOverrunWindow();
          return Transition::kStoodDownGpu;
        }
      } else {
        hot_windows_ = 0;
      }
      return Transition::kNone;
    }

    if (reason_ == StanddownReason::kGpuLoad) {
      if (is_cool) {
        if (++cool_windows_ >= kLlsGpuRearmWindows) {
          stood_down_ = false;
          reason_ = StanddownReason::kNone;
          cool_windows_ = 0;
          hot_windows_ = 0;
          ResetOverrunWindow();
          return Transition::kRearmed;
        }
      } else {
        cool_windows_ = 0;
      }
    }
    return Transition::kNone;
  }

 private:
  void ResetOverrunWindow() {
    for (uint8_t& slot : win_) slot = 0;
    win_pos_ = 0;
    overruns_ = 0;
    block_us_ = 0;
    block_swaps_ = 0;
    slow_blocks_ = 0;
  }

  // The average swap interval, in blocks: a PC held at 55 or 58 fps misses every frame by less than kLlsOverrunMinUs.
  // Every swap counts, so a late frame and its catch-up frame cancel out; a swap held up outside the fence wait (a peer,
  // the online pacer) counts as on time, and slow motion and loads (> kLlsOverrunMaxUs) do not count at all. True when
  // the last kLlsSlowBlocks blocks were all too slow.
  bool RecordRate(int64_t dt_return_us, int64_t wait_us) {
    if (dt_return_us > kLlsOverrunMaxUs) return false;
    const bool held_elsewhere = dt_return_us > kLlsNominalSwapUs && wait_us < kLlsOverrunMinWaitUs;
    block_us_ += held_elsewhere ? kLlsNominalSwapUs : dt_return_us;
    if (++block_swaps_ < kLlsSlowBlockSwaps) return false;
    slow_blocks_ = block_us_ > kLlsSlowMeanUs * kLlsSlowBlockSwaps ? slow_blocks_ + 1 : 0;
    block_us_ = 0;
    block_swaps_ = 0;
    return slow_blocks_ >= kLlsSlowBlocks;
  }

  bool stood_down_ = false;
  StanddownReason reason_ = StanddownReason::kNone;
  uint8_t win_[kLlsOverrunWindow] = {};
  uint32_t win_pos_ = 0;
  uint32_t overruns_ = 0;
  uint32_t overrun_trips_ = 0;
  uint32_t cooldown_swaps_ = 0;
  uint32_t hot_windows_ = 0;
  uint32_t cool_windows_ = 0;
  uint64_t last_window_id_ = 0;
  int64_t block_us_ = 0;
  uint32_t block_swaps_ = 0;
  uint32_t slow_blocks_ = 0;
};

}  // namespace doa4::idle_wait
