// ImGui overlay rendering DOA4-styled metallic HEAD / EYES / FEET plates with blinking < > arrows
// at the COS. 1 / 2 / 3 row positions while a player has Level 3 accessory select open.
//
// Owned by DeadOrAlive4App: attached only while at least one player panel is visible so matches
// and non-Level-3 screens run with zero overlay overhead.
#pragma once

#include <array>
#include <cstdint>
#include <functional>

#include "doa4_acc_select.h"

#ifndef DOA4_ACC_OVERLAY_HOST_TEST
#include "doa4_sdk.h"
#endif

namespace doa4::acc_overlay {

inline constexpr int kPlayers = 4;
inline constexpr int64_t kStalePanelMs = 150;
inline constexpr int64_t kBlinkPeriodMs = 700;
inline constexpr float kFirstRowY = 131.0f;
inline constexpr float kRowStepY = 25.0f;
inline constexpr float kActiveScale = 1.0f;
inline constexpr float kInactiveScale = 0.8f;
inline constexpr uint8_t kActiveAlpha = 255u;
inline constexpr uint8_t kInactiveAlpha = 127u;

struct RowAnchor {
  float x = 0.0f;
  float y = 0.0f;
  float scale = 1.0f;
  uint8_t alpha = 255u;
  bool active = false;
  char label[24] = {};
};

struct PlayerPanel {
  bool visible = false;
  std::array<RowAnchor, 3> rows{};
  int64_t timestamp_ms = 0;
  float fade_alpha = 1.0f;
  float pos_sx = 1.0f;
  float pos_sy = 1.0f;
  float uw_scale = 1.0f;
};

struct PlateRect {
  float box_x = 0.0f;
  float box_y = 0.0f;
  float box_w = 0.0f;
  float box_h = 0.0f;
  float arrow_size = 0.0f;
  float arrow_gap = 0.0f;
  float font_size = 0.0f;
  float ui_scale_x = 1.0f;
  float ui_scale_y = 1.0f;
  bool draw_arrows = false;
  bool valid = false;
};

/// Publishes (or hides, if !panel.visible) the Level 3 panel for player slot 0..3.
void PublishPanel(int player, const PlayerPanel& panel);

/// Clears the Level 3 panel for player slot 0..3.
void ClearPanel(int player);

/// Clears all 4 Level 3 player panels.
void ClearAllPanels();

/// Returns true if any player slot currently has a visible panel.
bool AnyPanelVisible();

/// Expires any panel older than kStalePanelMs (150 ms) relative to now_ms and returns the 4-slot snapshot.
std::array<PlayerPanel, kPlayers> SnapshotPanels(int64_t now_ms);

/// Registers a callback invoked (outside lock) whenever overall visibility transitions between false <-> true.
void SetOverlayVisibilityCallback(std::function<void(bool)> callback);

/// Smooth periodic pulse in [0.25f, 1.0f] with period 700 ms matching DOA4 cursor blink cadence.
float BlinkAlpha(int64_t now_ms);

/// Constructs a 3-row PlayerPanel from AccPlayerState at layout anchor x (y = 131, 156, 181).
PlayerPanel BuildPlayerPanel(const acc_select::AccPlayerState& st, float x, int64_t timestamp_ms,
                             float fade_alpha = 1.0f, float pos_sx = 1.0f, float pos_sy = 1.0f,
                             float uw_scale = 1.0f);

/// Maps row `row` (0..2) from 1280x720 virtual UI space into the presented ImGui viewport.
PlateRect ComputeRowPlateRect(const PlayerPanel& panel, int row, float vp_x, float vp_y, float vp_w, float vp_h);

#ifndef DOA4_ACC_OVERLAY_HOST_TEST
class AccOverlayDialog : public doa4::ui::ImGuiDialog {
 public:
  explicit AccOverlayDialog(rex::ui::IUISystem* ui);
  ~AccOverlayDialog() override = default;

  bool NeedsContinuousPaint() const override { return false; }

 protected:
  void OnDraw(ImGuiIO& io) override;
};
#endif

}  // namespace doa4::acc_overlay
