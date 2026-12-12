// Host test for DOA Online Avatar Lobby TV 60 fps single-frame capture (src/doa4_lobby_tv.h).
// Built and run by run_lobby_tv_test.bat.

#include "../../src/doa4_lobby_tv.h"

#include <cstdio>
#include <string>
#include <vector>

namespace tv = doa4::lobby_tv;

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

struct TraceCallbacks {
  std::vector<std::string> calls;
  int begin_tiling_count = 0;
  bool tiling_active = false;
  bool tiling_was_active_at_capture = false;
  bool tv_rt_bound = false;
  bool tv_rt_bound_at_stage_update = false;
  bool tv_rt_bound_at_capture = false;
  bool committed_after_vfunc18 = false;
  int32_t scheduled_idle_skip = -1;

  void setup_viewport() {
    calls.emplace_back("setup_viewport");
    tv_rt_bound = true;
  }
  void clear_target() { calls.emplace_back("clear_target"); }
  void stage_vfunc18() {
    calls.emplace_back("stage_vfunc18");
    // Mirrors stages whose pre-pass (shadow map / reflection) switches RTs and restores default.
    tv_rt_bound = false;
  }
  void commit_frame() {
    calls.emplace_back("commit_frame");
    tv_rt_bound = false;
    committed_after_vfunc18 = true;
  }
  void stage_update() {
    calls.emplace_back("stage_update");
    tv_rt_bound_at_stage_update = tv_rt_bound;
  }
  void draw_fighters() { calls.emplace_back("draw_fighters"); }
  void run_effects() { calls.emplace_back("run_effects"); }
  void flush_draw_lists() { calls.emplace_back("flush_draw_lists"); }
  void capture_frame() {
    calls.emplace_back("capture_frame");
    tiling_was_active_at_capture = tiling_active;
    tv_rt_bound_at_capture = tv_rt_bound;
    tv_rt_bound = false;
  }
  void render_split_banner() { calls.emplace_back("render_split_banner"); }
  void begin_frame_tiling() {
    calls.emplace_back("begin_frame_tiling");
    ++begin_tiling_count;
    tiling_active = true;
  }
  void schedule_idle_skip(int32_t n) {
    calls.emplace_back("schedule_idle_skip");
    scheduled_idle_skip = n;
  }
};

int main() {
  // 1. sub_823EAE20 enablement gate.
  CHECK(tv::ShouldEnableSingleFrameMode(2u, 2u, 3u));
  CHECK(!tv::ShouldEnableSingleFrameMode(0u, 2u, 3u));
  CHECK(!tv::ShouldEnableSingleFrameMode(1u, 2u, 3u));
  CHECK(!tv::ShouldEnableSingleFrameMode(2u, 0u, 3u));
  CHECK(!tv::ShouldEnableSingleFrameMode(2u, 1u, 3u));
  CHECK(!tv::ShouldEnableSingleFrameMode(2u, 2u, 1u));
  CHECK(!tv::ShouldEnableSingleFrameMode(2u, 2u, 4u));

  // 2. sub_824F4E90 single-frame pass gate (mirrors retail's state/tex/phase checks).
  CHECK(tv::ShouldRunFixedSingleFramePass(1u, 1u, 0x40001000u, 0x40002000u));
  CHECK(!tv::ShouldRunFixedSingleFramePass(0u, 1u, 0x40001000u, 0x40002000u));
  CHECK(!tv::ShouldRunFixedSingleFramePass(2u, 1u, 0x40001000u, 0x40002000u));
  CHECK(!tv::ShouldRunFixedSingleFramePass(3u, 1u, 0x40001000u, 0x40002000u));
  CHECK(!tv::ShouldRunFixedSingleFramePass(1u, 0u, 0x40001000u, 0x40002000u));
  CHECK(!tv::ShouldRunFixedSingleFramePass(1u, 3u, 0x40001000u, 0x40002000u));
  CHECK(!tv::ShouldRunFixedSingleFramePass(1u, 4u, 0x40001000u, 0x40002000u));
  CHECK(!tv::ShouldRunFixedSingleFramePass(1u, 1u, 0u, 0x40002000u));
  CHECK(!tv::ShouldRunFixedSingleFramePass(1u, 1u, 0x40001000u, 0u));

  // 3. Exact call order and tiling invariants for idle_skip == 0 (60 fps).
  {
    TraceCallbacks cb;
    tv::RunSingleFrameTvPass(cb, 0);

    const std::vector<std::string> expected = {
        "setup_viewport",
        "clear_target",
        "stage_vfunc18",
        "commit_frame",
        "setup_viewport",
        "clear_target",
        "stage_update",
        "draw_fighters",
        "run_effects",
        "flush_draw_lists",
        "capture_frame",
        "render_split_banner",
        "begin_frame_tiling",
    };
    CHECK(cb.calls == expected);
    CHECK(cb.begin_tiling_count == 1);
    CHECK(!cb.tiling_was_active_at_capture);
    CHECK(cb.committed_after_vfunc18);
    CHECK(cb.tv_rt_bound_at_stage_update);
    CHECK(cb.tv_rt_bound_at_capture);
    CHECK(cb.scheduled_idle_skip == -1);
  }

  // 4. Positive idle_skip schedules phase 0 countdown exactly as retail case 1 does.
  {
    TraceCallbacks cb;
    tv::RunSingleFrameTvPass(cb, 2);
    CHECK(cb.begin_tiling_count == 1);
    CHECK(!cb.tiling_was_active_at_capture);
    CHECK(cb.scheduled_idle_skip == 2);
    CHECK(!cb.calls.empty() && cb.calls.back() == "schedule_idle_skip");
  }

  // 5. Negative idle_skip does not schedule countdown (signed ble check in retail case 1).
  {
    TraceCallbacks cb;
    tv::RunSingleFrameTvPass(cb, -1);
    CHECK(cb.scheduled_idle_skip == -1);
  }

  if (g_failures) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  return 0;
}
