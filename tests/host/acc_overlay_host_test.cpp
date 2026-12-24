// Host unit tests for doa4::acc_overlay (Task 7: Level 3 metallic plate overlay state,
// blink cadence, row anchor layout, and ultrawide/viewport coordinate mapping).

#include "../../src/doa4_acc_overlay.h"
#include "../../src/doa4_acc_select.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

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

namespace acc = doa4::acc;
namespace acc_sel = doa4::acc_select;
namespace acc_ov = doa4::acc_overlay;

namespace {

void Group(const char* name) {
  std::printf("group %s\n", name);
  std::fflush(stdout);
}

void TestPublishClearAndStaleExpiration() {
  Group("PublishClearAndStaleExpiration");
  acc_ov::ClearAllPanels();
  int cb_calls = 0;
  bool last_want = false;
  acc_ov::SetOverlayVisibilityCallback([&](bool want) {
    ++cb_calls;
    last_want = want;
  });

  CHECK(!acc_ov::AnyPanelVisible());
  {
    const auto snap = acc_ov::SnapshotPanels(1000);
    for (const auto& p : snap) CHECK(!p.visible);
  }

  acc_ov::PlayerPanel p0{};
  p0.visible = true;
  p0.timestamp_ms = 1000;
  acc_ov::PublishPanel(0, p0);
  CHECK(cb_calls == 1 && last_want);
  CHECK(acc_ov::AnyPanelVisible());

  acc_ov::PlayerPanel p2{};
  p2.visible = true;
  p2.timestamp_ms = 1080;
  acc_ov::PublishPanel(2, p2);
  CHECK(cb_calls == 1);  // already visible; callback should not re-fire

  // Out-of-range player slots are ignored safely.
  acc_ov::PublishPanel(-1, p0);
  acc_ov::PublishPanel(4, p0);
  acc_ov::ClearPanel(-1);
  acc_ov::ClearPanel(4);

  // At t = 1150 (elapsed 150 ms for slot 0), neither panel is stale yet.
  {
    const auto snap = acc_ov::SnapshotPanels(1150);
    CHECK(snap[0].visible);
    CHECK(!snap[1].visible);
    CHECK(snap[2].visible);
    CHECK(!snap[3].visible);
  }
  CHECK(cb_calls == 1);

  // At t = 1151 (elapsed 151 ms > 150 ms for slot 0), slot 0 expires while slot 2 (elapsed 71 ms) remains.
  {
    const auto snap = acc_ov::SnapshotPanels(1151);
    CHECK(!snap[0].visible);
    CHECK(snap[2].visible);
    CHECK(acc_ov::AnyPanelVisible());
  }
  CHECK(cb_calls == 1);  // slot 2 still visible

  // Re-publish slot 0 and test explicit ClearPanel ordering across slots 0..3.
  p0.timestamp_ms = 1200;
  acc_ov::PublishPanel(0, p0);
  acc_ov::PlayerPanel p3 = p0;
  p3.timestamp_ms = 1210;
  acc_ov::PublishPanel(3, p3);

  acc_ov::ClearPanel(2);
  CHECK(acc_ov::AnyPanelVisible());
  CHECK(cb_calls == 1);

  acc_ov::ClearPanel(0);
  CHECK(acc_ov::AnyPanelVisible());
  CHECK(cb_calls == 1);

  // At t = 1361 (1361 - 1210 = 151 > 150), slot 3 expires and visibility drops to false.
  {
    const auto snap = acc_ov::SnapshotPanels(1361);
    CHECK(!snap[0].visible);
    CHECK(!snap[1].visible);
    CHECK(!snap[2].visible);
    CHECK(!snap[3].visible);
  }
  CHECK(!acc_ov::AnyPanelVisible());
  CHECK(cb_calls == 2 && !last_want);

  // Publishing a non-visible panel hides that slot cleanly.
  p0.timestamp_ms = 2000;
  acc_ov::PublishPanel(1, p0);
  CHECK(cb_calls == 3 && last_want);
  acc_ov::PlayerPanel hidden{};
  hidden.visible = false;
  acc_ov::PublishPanel(1, hidden);
  CHECK(!acc_ov::AnyPanelVisible());
  CHECK(cb_calls == 4 && !last_want);

  acc_ov::SetOverlayVisibilityCallback(nullptr);
  acc_ov::ClearAllPanels();
}

void TestBlinkAlphaCadence() {
  Group("BlinkAlphaCadence");
  float min_v = 2.0f;
  float max_v = -1.0f;
  for (int64_t t = -1000; t <= 3000; t += 5) {
    const float a = acc_ov::BlinkAlpha(t);
    CHECK(std::isfinite(a));
    CHECK(a >= 0.25f && a <= 1.0f);
    if (a < min_v) min_v = a;
    if (a > max_v) max_v = a;
  }
  CHECK(min_v <= 0.26f);
  CHECK(max_v >= 0.99f);

  // Large steady-clock-scale timestamps stay bounded and periodic with period 700 ms.
  const int64_t big_t = 12'345'678'900LL;
  CHECK(std::fabs(acc_ov::BlinkAlpha(big_t) - acc_ov::BlinkAlpha(big_t + 700)) < 1e-4f);
  CHECK(std::fabs(acc_ov::BlinkAlpha(0) - acc_ov::BlinkAlpha(700)) < 1e-4f);
  CHECK(std::fabs(acc_ov::BlinkAlpha(175) - acc_ov::BlinkAlpha(875)) < 1e-4f);

  // Smooth oscillation across one 700 ms cycle (no abrupt jumps).
  float prev = acc_ov::BlinkAlpha(0);
  for (int64_t t = 10; t <= 700; t += 10) {
    const float cur = acc_ov::BlinkAlpha(t);
    CHECK(std::fabs(cur - prev) < 0.05f);
    prev = cur;
  }
  // Peak vs trough difference confirms actual oscillation.
  CHECK(std::fabs(acc_ov::BlinkAlpha(0) - acc_ov::BlinkAlpha(350)) > 0.70f);
}

void TestRowAnchorsAndLabels() {
  Group("RowAnchorsAndLabels");

  acc_sel::AccPlayerState closed{};
  closed.open = false;
  const acc_ov::PlayerPanel p_closed = acc_ov::BuildPlayerPanel(closed, 42.0f, 5000);
  CHECK(!p_closed.visible);

  acc_sel::AccPlayerState st{};
  acc_sel::OpenLevel3(st, /*from_color_list=*/true);
  st.active_row = 0;  // HEAD active, EYES/FEET inactive

  // Row 0 = HEAD design 4 color 1 (1-color -> "HEAD 04"), wait: design 2 color 5 -> "HEAD 02-5"
  st.rows[0] = acc_sel::RowState{2, 5};
  st.rows[1] = acc_sel::RowState{0, 1};  // EYES None -> "EYES"
  st.rows[2] = acc_sel::RowState{3, 1};  // FEET 1-color selectable design 3 (real 9) -> "FEET 03"

  const acc_ov::PlayerPanel p = acc_ov::BuildPlayerPanel(st, 76.0f, 5000);
  CHECK(p.visible);
  CHECK(p.timestamp_ms == 5000);

  CHECK(p.rows[0].x == 76.0f && p.rows[0].y == 131.0f);
  CHECK(p.rows[1].x == 76.0f && p.rows[1].y == 156.0f);
  CHECK(p.rows[2].x == 76.0f && p.rows[2].y == 181.0f);

  CHECK(p.rows[0].active && p.rows[0].scale == 1.0f && p.rows[0].alpha == 255u);
  CHECK(!p.rows[1].active && p.rows[1].scale == 0.8f && p.rows[1].alpha == 127u);
  CHECK(!p.rows[2].active && p.rows[2].scale == 0.8f && p.rows[2].alpha == 127u);

  CHECK(std::string(p.rows[0].label) == "HEAD 02-5");
  CHECK(std::string(p.rows[1].label) == "EYES");
  CHECK(std::string(p.rows[2].label) == "FEET 03");

  // Highlighting row 1 (EYES) and row 2 (FEET) moves scale=1.0/alpha=255 accordingly.
  st.active_row = 1;
  st.rows[0] = acc_sel::RowState{0, 1};
  st.rows[1] = acc_sel::RowState{1, 3};  // "EYES 01-3"
  st.rows[2] = acc_sel::RowState{4, 2};  // selectable design 4 (real 10, 2 colors) -> "FEET 04-2"
  const acc_ov::PlayerPanel p_row1 = acc_ov::BuildPlayerPanel(st, 716.0f, 6000);
  CHECK(!p_row1.rows[0].active && p_row1.rows[0].scale == 0.8f && p_row1.rows[0].alpha == 127u);
  CHECK(p_row1.rows[1].active && p_row1.rows[1].scale == 1.0f && p_row1.rows[1].alpha == 255u);
  CHECK(!p_row1.rows[2].active && p_row1.rows[2].scale == 0.8f && p_row1.rows[2].alpha == 127u);
  CHECK(std::string(p_row1.rows[0].label) == "HEAD");
  CHECK(std::string(p_row1.rows[1].label) == "EYES 01-3");
  CHECK(std::string(p_row1.rows[2].label) == "FEET 04-2");

  st.active_row = 2;
  const acc_ov::PlayerPanel p_row2 = acc_ov::BuildPlayerPanel(st, 716.0f, 7000);
  CHECK(!p_row2.rows[0].active && p_row2.rows[0].scale == 0.8f && p_row2.rows[0].alpha == 127u);
  CHECK(!p_row2.rows[1].active && p_row2.rows[1].scale == 0.8f && p_row2.rows[1].alpha == 127u);
  CHECK(p_row2.rows[2].active && p_row2.rows[2].scale == 1.0f && p_row2.rows[2].alpha == 255u);
}

void TestPlateRectAndUltrawideMapping() {
  Group("PlateRectAndUltrawideMapping");
  acc_sel::AccPlayerState st{};
  acc_sel::OpenLevel3(st, false);
  st.active_row = 0;
  st.rows[0] = acc_sel::RowState{9, 2};

  // 16:9 1920x1080
  const acc_ov::PlayerPanel p16 = acc_ov::BuildPlayerPanel(st, 40.0f, 1000, 1.0f, 1.0f, 1.0f, 1.0f);
  const acc_ov::PlateRect r16_row0 = acc_ov::ComputeRowPlateRect(p16, 0, 0.0f, 0.0f, 1920.0f, 1080.0f);
  const acc_ov::PlateRect r16_row1 = acc_ov::ComputeRowPlateRect(p16, 1, 0.0f, 0.0f, 1920.0f, 1080.0f);
  CHECK(r16_row0.valid && r16_row1.valid);
  CHECK(r16_row0.draw_arrows);
  CHECK(!r16_row1.draw_arrows);
  CHECK(r16_row1.box_y > r16_row0.box_y + r16_row0.box_h);
  CHECK(std::fabs(r16_row1.box_w - r16_row0.box_w * 0.8f) < 0.1f);
  CHECK(std::fabs(r16_row1.box_h - r16_row0.box_h * 0.8f) < 0.1f);

  // 21:9 2560x1080 (uw_scale = 0.75): centered 1920x1080 strip shifted +320px right, identical box size.
  const acc_ov::PlayerPanel p21 = acc_ov::BuildPlayerPanel(st, 40.0f, 1000, 1.0f, 1.0f, 1.0f, 0.75f);
  const acc_ov::PlateRect r21 = acc_ov::ComputeRowPlateRect(p21, 0, 0.0f, 0.0f, 2560.0f, 1080.0f);
  CHECK(r21.valid);
  CHECK(std::fabs(r21.box_w - r16_row0.box_w) < 0.1f);
  CHECK(std::fabs(r21.box_h - r16_row0.box_h) < 0.1f);
  CHECK(std::fabs(r21.box_x - (r16_row0.box_x + 320.0f)) < 0.1f);
  CHECK(std::fabs(r21.box_y - r16_row0.box_y) < 0.1f);

  // 32:9 3840x1080 (uw_scale = 0.50): centered 1920x1080 strip shifted +960px right, identical box size.
  const acc_ov::PlayerPanel p32 = acc_ov::BuildPlayerPanel(st, 40.0f, 1000, 1.0f, 1.0f, 1.0f, 0.5f);
  const acc_ov::PlateRect r32 = acc_ov::ComputeRowPlateRect(p32, 0, 0.0f, 0.0f, 3840.0f, 1080.0f);
  CHECK(r32.valid);
  CHECK(std::fabs(r32.box_w - r16_row0.box_w) < 0.1f);
  CHECK(std::fabs(r32.box_x - (r16_row0.box_x + 960.0f)) < 0.1f);

  // Invalid inputs return invalid PlateRect.
  CHECK(!acc_ov::ComputeRowPlateRect(p16, -1, 0.0f, 0.0f, 1920.0f, 1080.0f).valid);
  CHECK(!acc_ov::ComputeRowPlateRect(p16, 3, 0.0f, 0.0f, 1920.0f, 1080.0f).valid);
  CHECK(!acc_ov::ComputeRowPlateRect(p16, 0, 0.0f, 0.0f, 0.0f, 1080.0f).valid);
}

void TestVisibilityAuthoritativeAcrossStaleExpireAndRepublish() {
  Group("VisibilityAuthoritativeAcrossStaleExpireAndRepublish");
  acc_ov::ClearAllPanels();
  std::vector<std::function<void()>> ui_queue;
  bool overlay_attached = false;
  bool inject_republish_on_false = false;
  bool inject_clear_on_true = false;

  auto drain_ui = [&]() {
    for (size_t i = 0; i < ui_queue.size(); ++i) {
      ui_queue[i]();
    }
    ui_queue.clear();
  };

  acc_ov::SetOverlayVisibilityCallback([&](bool want) {
    if (!want && inject_republish_on_false) {
      inject_republish_on_false = false;
      acc_ov::PlayerPanel p_fresh{};
      p_fresh.visible = true;
      p_fresh.timestamp_ms = 1155;
      acc_ov::PublishPanel(0, p_fresh);
    } else if (want && inject_clear_on_true) {
      inject_clear_on_true = false;
      acc_ov::ClearPanel(0);
    }
    ui_queue.push_back([&]() { overlay_attached = acc_ov::AnyPanelVisible(); });
  });

  // 1. Initial publish attaches the overlay.
  acc_ov::PlayerPanel p0{};
  p0.visible = true;
  p0.timestamp_ms = 1000;
  acc_ov::PublishPanel(0, p0);
  CHECK(ui_queue.size() == 1);
  drain_ui();
  CHECK(overlay_attached);
  CHECK(acc_ov::AnyPanelVisible());

  // 2. Simulate >150 ms frame hitch: SnapshotPanels expires slot 0, then guest re-publishes
  // before SnapshotPanels' PostToUI is queued (re-publish queues first, stale expire queues second).
  inject_republish_on_false = true;
  const auto snap = acc_ov::SnapshotPanels(1151);
  CHECK(!snap[0].visible);
  CHECK(acc_ov::AnyPanelVisible());
  CHECK(ui_queue.size() == 2);
  drain_ui();
  CHECK(overlay_attached);
  CHECK(acc_ov::AnyPanelVisible());

  // 3. Subsequent frames continue updating while overlay stays attached, until explicit clear.
  p0.timestamp_ms = 1170;
  acc_ov::PublishPanel(0, p0);
  CHECK(ui_queue.empty());
  CHECK(acc_ov::AnyPanelVisible());
  acc_ov::ClearPanel(0);
  CHECK(ui_queue.size() == 1);
  drain_ui();
  CHECK(!overlay_attached);
  CHECK(!acc_ov::AnyPanelVisible());

  // 4. Inverse race: PublishPanel interrupted before PostToUI by ClearPanel must end detached,
  // and subsequent PublishPanel must re-attach cleanly.
  inject_clear_on_true = true;
  p0.timestamp_ms = 2000;
  acc_ov::PublishPanel(0, p0);
  CHECK(!acc_ov::AnyPanelVisible());
  CHECK(ui_queue.size() == 2);
  drain_ui();
  CHECK(!overlay_attached);

  p0.timestamp_ms = 2020;
  acc_ov::PublishPanel(0, p0);
  CHECK(ui_queue.size() == 1);
  drain_ui();
  CHECK(overlay_attached);
  CHECK(acc_ov::AnyPanelVisible());

  acc_ov::SetOverlayVisibilityCallback(nullptr);
  acc_ov::ClearAllPanels();
}

}  // namespace

int main() {
  TestPublishClearAndStaleExpiration();
  TestBlinkAlphaCadence();
  TestRowAnchorsAndLabels();
  TestPlateRectAndUltrawideMapping();
  TestVisibilityAuthoritativeAcrossStaleExpireAndRepublish();

  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
