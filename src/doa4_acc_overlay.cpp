// ImGui overlay and thread-safe snapshot state for Level 3 accessory plates.
// See doa4_acc_overlay.h.

#include "doa4_acc_overlay.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>

#ifndef DOA4_ACC_OVERLAY_HOST_TEST
#include <imgui.h>

#include "doa4_costume_filter_overlay.h"
#include "doa4_hitboxes.h"
#endif

namespace doa4::acc_overlay {
namespace {

std::mutex g_mu;
std::array<PlayerPanel, kPlayers> g_panels{};
std::function<void(bool)> g_visibility_cb;
bool g_any_visible = false;

void NotifyVisibilityLocked(std::function<void(bool)>& cb_out, bool& want_out, bool& should_call) {
  bool any = false;
  for (const PlayerPanel& p : g_panels) {
    if (p.visible) {
      any = true;
      break;
    }
  }
  if (any != g_any_visible) {
    g_any_visible = any;
    cb_out = g_visibility_cb;
    want_out = any;
    should_call = static_cast<bool>(cb_out);
  }
}

void CopyLabel(char (&dst)[24], const std::string& text) {
  const size_t n = std::min(text.size(), sizeof(dst) - 1u);
  if (n > 0) std::memcpy(dst, text.data(), n);
  dst[n] = '\0';
}

#ifndef DOA4_ACC_OVERLAY_HOST_TEST
int64_t NowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
#endif

}  // namespace

void PublishPanel(int player, const PlayerPanel& panel) {
  if (player < 0 || player >= kPlayers) return;
  std::function<void(bool)> cb;
  bool want = false;
  bool should_call = false;
  {
    std::lock_guard<std::mutex> lk(g_mu);
    g_panels[size_t(player)] = panel;
    NotifyVisibilityLocked(cb, want, should_call);
  }
  if (should_call) cb(want);
}

void ClearPanel(int player) {
  if (player < 0 || player >= kPlayers) return;
  std::function<void(bool)> cb;
  bool want = false;
  bool should_call = false;
  {
    std::lock_guard<std::mutex> lk(g_mu);
    if (!g_panels[size_t(player)].visible) return;
    g_panels[size_t(player)] = PlayerPanel{};
    NotifyVisibilityLocked(cb, want, should_call);
  }
  if (should_call) cb(want);
}

void ClearAllPanels() {
  std::function<void(bool)> cb;
  bool want = false;
  bool should_call = false;
  {
    std::lock_guard<std::mutex> lk(g_mu);
    bool changed = false;
    for (PlayerPanel& p : g_panels) {
      if (p.visible) {
        p = PlayerPanel{};
        changed = true;
      }
    }
    if (!changed) return;
    NotifyVisibilityLocked(cb, want, should_call);
  }
  if (should_call) cb(want);
}

bool AnyPanelVisible() {
  std::lock_guard<std::mutex> lk(g_mu);
  for (const PlayerPanel& p : g_panels) {
    if (p.visible) return true;
  }
  return false;
}

std::array<PlayerPanel, kPlayers> SnapshotPanels(int64_t now_ms) {
  std::array<PlayerPanel, kPlayers> out{};
  std::function<void(bool)> cb;
  bool want = false;
  bool should_call = false;
  {
    std::lock_guard<std::mutex> lk(g_mu);
    bool expired_any = false;
    for (PlayerPanel& p : g_panels) {
      if (p.visible && (now_ms - p.timestamp_ms) > kStalePanelMs) {
        p = PlayerPanel{};
        expired_any = true;
      }
    }
    if (expired_any) {
      NotifyVisibilityLocked(cb, want, should_call);
    }
    out = g_panels;
  }
  if (should_call) cb(want);
  return out;
}

void SetOverlayVisibilityCallback(std::function<void(bool)> callback) {
  std::lock_guard<std::mutex> lk(g_mu);
  g_visibility_cb = std::move(callback);
  g_any_visible = false;
  for (const PlayerPanel& p : g_panels) {
    if (p.visible) {
      g_any_visible = true;
      break;
    }
  }
}

float BlinkAlpha(int64_t now_ms) {
  constexpr double kTwoPi = 6.28318530717958647692;
  int64_t phase_ms = now_ms % kBlinkPeriodMs;
  if (phase_ms < 0) phase_ms += kBlinkPeriodMs;
  const double theta = (double(phase_ms) / double(kBlinkPeriodMs)) * kTwoPi;
  const float wave = 0.5f + 0.5f * float(std::cos(theta));
  return std::clamp(0.25f + 0.75f * wave, 0.25f, 1.0f);
}

PlayerPanel BuildPlayerPanel(const acc_select::AccPlayerState& st, float x, int64_t timestamp_ms,
                             float fade_alpha, float pos_sx, float pos_sy, float uw_scale) {
  PlayerPanel panel;
  if (!st.open) return panel;
  panel.visible = true;
  panel.timestamp_ms = timestamp_ms;
  panel.fade_alpha = std::clamp(fade_alpha, 0.0f, 1.0f);
  panel.pos_sx = pos_sx > 0.0f ? pos_sx : 1.0f;
  panel.pos_sy = pos_sy > 0.0f ? pos_sy : 1.0f;
  panel.uw_scale = uw_scale > 0.0f ? uw_scale : 1.0f;

  static constexpr std::array<acc::Category, 3> kCategories = {
      acc::Category::kHead,
      acc::Category::kEyes,
      acc::Category::kFeet,
  };
  const uint8_t active_idx = st.active_row < 3u ? st.active_row : 0u;
  for (size_t i = 0; i < 3u; ++i) {
    const bool is_active = (uint8_t(i) == active_idx);
    RowAnchor& row = panel.rows[i];
    row.x = x;
    row.y = kFirstRowY + kRowStepY * float(i);
    row.scale = is_active ? kActiveScale : kInactiveScale;
    row.alpha = is_active ? kActiveAlpha : kInactiveAlpha;
    row.active = is_active;
    CopyLabel(row.label, acc_select::FormatRowLabel(kCategories[i], st.rows[i]));
  }
  return panel;
}

PlateRect ComputeRowPlateRect(const PlayerPanel& panel, int row, float vp_x, float vp_y, float vp_w, float vp_h) {
  PlateRect out{};
  if (!panel.visible || row < 0 || row >= 3 || vp_w <= 0.0f || vp_h <= 0.0f ||
      panel.uw_scale <= 0.0f || panel.pos_sx <= 0.0f || panel.pos_sy <= 0.0f) {
    return out;
  }

  const RowAnchor& anchor = panel.rows[size_t(row)];
  const float row_scale = anchor.scale > 0.0f ? anchor.scale : kInactiveScale;
  const float scale_fb_x = vp_w / 1280.0f;
  const float scale_fb_y = vp_h / 720.0f;
  const float ui_sx = scale_fb_x * panel.uw_scale;
  const float ui_sy = scale_fb_y;
  const float row_sx = ui_sx * panel.pos_sx * row_scale;
  const float row_sy = ui_sy * panel.pos_sy * row_scale;

  // Match NarrowMatrix in doa4_ultrawide_copies.cpp: center 1280x720 2D space around x = 640.
  const float vx_1280 = anchor.x * panel.uw_scale + 640.0f * (1.0f - panel.uw_scale);
  const float anchor_sx = vp_x + vx_1280 * scale_fb_x;
  const float anchor_sy = vp_y + anchor.y * scale_fb_y;

  // Match COS. 1..7 button geometry (3px left margin, ~96px body width, 22px visible plate height
  // centered at y - 3.25f above the bottom shadow, as in doa4_select_window.h).
  out.box_w = 96.0f * row_sx;
  out.box_h = 22.0f * row_sy;
  out.box_x = anchor_sx + 3.0f * row_sx;
  out.box_y = (anchor_sy - 3.25f * row_sy) - out.box_h * 0.5f;
  out.arrow_size = std::max(4.0f, 6.5f * std::min(row_sx, row_sy));
  out.arrow_gap = std::max(3.0f, 4.5f * row_sx);
  out.font_size = std::clamp(14.0f * row_sy, 8.0f, 44.0f);
  out.ui_scale_x = row_sx;
  out.ui_scale_y = row_sy;
  out.draw_arrows = anchor.active;
  out.valid = true;
  return out;
}

#ifndef DOA4_ACC_OVERLAY_HOST_TEST
AccOverlayDialog::AccOverlayDialog(rex::ui::IUISystem* ui) : doa4::ui::ImGuiDialog(ui) {}

void AccOverlayDialog::OnDraw(ImGuiIO& io) {
  if (io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f) return;

  const int64_t now_ms = NowMs();
  const auto panels = SnapshotPanels(now_ms);

  const hitboxes::Viewport vp = hitboxes::ComputePresentViewport(
      io.DisplaySize.x, io.DisplaySize.y, 16.0f / 9.0f,
      rex::cvar::Query<bool>("present_letterbox"));
  if (vp.width <= 0.0f || vp.height <= 0.0f) return;

  const float blink_alpha = BlinkAlpha(now_ms);
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  draw->PushClipRect(ImVec2(vp.x, vp.y), ImVec2(vp.x + vp.width, vp.y + vp.height), true);

  for (int p = 0; p < kPlayers; ++p) {
    const PlayerPanel& panel = panels[size_t(p)];
    if (!panel.visible) continue;
    const float fade = std::clamp(panel.fade_alpha, 0.0f, 1.0f);
    if (fade <= 0.01f) continue;

    for (int r = 0; r < 3; ++r) {
      const PlateRect rect = ComputeRowPlateRect(panel, r, vp.x, vp.y, vp.width, vp.height);
      if (!rect.valid) continue;

      const RowAnchor& anchor = panel.rows[size_t(r)];
      const float row_alpha = float(anchor.alpha) / 255.0f;
      // Match DrawRandomText contrast compensation so unfocused translucent plates keep crisp dark ink.
      const float text_row_alpha = anchor.alpha < 255u ? (196.0f / 255.0f) : 1.0f;

      MetallicPlateStyle style;
      style.box_x = rect.box_x;
      style.box_y = rect.box_y;
      style.box_w = rect.box_w;
      style.box_h = rect.box_h;
      style.arrow_size = rect.arrow_size;
      style.arrow_gap = rect.arrow_gap;
      style.font_size = rect.font_size;
      style.ui_scale_x = rect.ui_scale_x;
      style.ui_scale_y = rect.ui_scale_y;
      style.draw_arrows = rect.draw_arrows;
      style.plate_alpha = fade * row_alpha;
      style.text_alpha = fade * text_row_alpha;
      style.arrow_alpha = fade * row_alpha * blink_alpha;
      DrawMetallicPlate(draw, style, anchor.label);
    }
  }

  draw->PopClipRect();
}
#endif

}  // namespace doa4::acc_overlay
