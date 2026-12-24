// ImGui overlay rendering the sleek metallic DOA4-style Costume Set Filter badge
// (ALL / DOA4 / DOA2U / DOA3 / DOAX2 / CUSTOM) with blinking left/right arrows in the top-right
// corner of each active player's character portrait box during costume select.
//
// Owned by DeadOrAlive4App: attached only while at least one player's badge is visible
// so matches and menus run with zero overlay overhead.

#pragma once

#include "doa4_sdk.h"

struct ImDrawList;
struct ImFontAtlas;

namespace doa4 {

// Registers a crisp bold sans-serif font (Arial Bold / Segoe UI Bold / Liberation Sans Bold)
// in the shared ImGui font atlas so the Costume Set Filter badge matches DOA4's PLAYER 1 plate.
void AddCostumeBadgeFont(ImFontAtlas* atlas);

struct MetallicPlateStyle {
  float box_x = 0.0f;
  float box_y = 0.0f;
  float box_w = 0.0f;
  float box_h = 0.0f;
  float arrow_size = 0.0f;
  float arrow_gap = 0.0f;
  float font_size = 0.0f;
  float ui_scale_x = 1.0f;
  float ui_scale_y = 1.0f;
  bool draw_arrows = true;
  float plate_alpha = 1.0f;
  float text_alpha = 1.0f;
  float arrow_alpha = 1.0f;
};

// Shared DOA4 metallic silver plate renderer (gradient plate, bevel border, tracked uppercase
// bold charcoal-to-steel text, and optional left/right chevron arrows).
void DrawMetallicPlate(ImDrawList* draw, const MetallicPlateStyle& style, const char* label);

class CostumeFilterOverlayDialog : public doa4::ui::ImGuiDialog {
 public:
  explicit CostumeFilterOverlayDialog(rex::ui::IUISystem* ui);
  ~CostumeFilterOverlayDialog() override = default;

  bool NeedsContinuousPaint() const override { return false; }

 protected:
  void OnDraw(ImGuiIO& io) override;
};

}  // namespace doa4
