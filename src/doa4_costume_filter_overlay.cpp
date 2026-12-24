// ImGui overlay rendering the DOA4-style metallic Costume Set Filter badge.
// See doa4_costume_filter_overlay.h.

#include "doa4_costume_filter_overlay.h"

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <system_error>

#include "doa4_costume_filter.h"
#include "doa4_hitboxes.h"
#include "doa4_sdk.h"

namespace doa4 {

namespace {

constexpr int64_t kStaleBadgeMs = 150;
ImFont* g_badge_font = nullptr;  // Set once at startup via AddCostumeBadgeFont.

int64_t NowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

ImU32 ColWithAlpha(uint8_t r, uint8_t g, uint8_t b, float a) {
  const int ai = std::clamp(int(std::lround(a * 255.0f)), 0, 255);
  return IM_COL32(r, g, b, ai);
}

ImU32 LerpColWithAlpha(uint8_t r0, uint8_t g0, uint8_t b0, uint8_t r1, uint8_t g1, uint8_t b1, float t, float a) {
  const float u = std::clamp(t, 0.0f, 1.0f);
  const auto lerp_u8 = [u](uint8_t c0, uint8_t c1) -> uint8_t {
    return uint8_t(std::clamp(int(std::lround(float(c0) + (float(c1) - float(c0)) * u)), 0, 255));
  };
  return ColWithAlpha(lerp_u8(r0, r1), lerp_u8(g0, g1), lerp_u8(b0, b1), a);
}

float MeasureTrackedTextWidth(ImFont* font, float font_size, const char* text, float tracking) {
  const size_t len = std::strlen(text);
  if (len == 0) return 0.0f;
  float width = 0.0f;
  for (size_t i = 0; i < len; ++i) {
    char ch[2] = {text[i], '\0'};
    width += font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, ch, ch + 1).x;
    if (i + 1 < len) width += tracking;
  }
  return width;
}

void DrawTrackedText(ImDrawList* draw, ImFont* font, float font_size, float x, float y, float tracking, ImU32 col,
                     const char* text) {
  const size_t len = std::strlen(text);
  float cx = x;
  for (size_t i = 0; i < len; ++i) {
    char ch[2] = {text[i], '\0'};
    draw->AddText(font, font_size, ImVec2(cx, y), col, ch, ch + 1);
    cx += font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, ch, ch + 1).x + tracking;
  }
}

void DrawMetallicBadge(ImDrawList* draw, const costume_filter::BadgeRect& rect, const char* label,
                       float fade_alpha, float blink_alpha) {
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
  style.draw_arrows = true;
  style.plate_alpha = fade_alpha;
  style.text_alpha = fade_alpha;
  style.arrow_alpha = fade_alpha * blink_alpha;
  DrawMetallicPlate(draw, style, label);
}

}  // namespace

void DrawMetallicPlate(ImDrawList* draw, const MetallicPlateStyle& style, const char* label) {
  if (!draw || !label || style.box_w <= 0.0f || style.box_h <= 0.0f) return;

  const float plate_a = std::clamp(style.plate_alpha, 0.0f, 1.0f);
  const float text_a = std::clamp(style.text_alpha, 0.0f, 1.0f);
  const float arrow_a = std::clamp(style.arrow_alpha, 0.0f, 1.0f);
  if (plate_a <= 0.01f && text_a <= 0.01f) return;

  const float x0 = std::floor(style.box_x);
  const float y0 = std::floor(style.box_y);
  const float x1 = std::ceil(style.box_x + style.box_w);
  const float y1 = std::ceil(style.box_y + style.box_h);
  const float ym = y0 + (y1 - y0) * 0.52f;
  const float min_scale = std::max(0.01f, std::min(style.ui_scale_x, style.ui_scale_y));
  const float border = std::max(1.0f, 1.4f * min_scale);
  const float shadow_off = std::max(1.0f, 1.5f * min_scale);

  // Subtle drop shadow matching DOA4 HUD plates.
  draw->AddRectFilled(ImVec2(x0 + shadow_off, y0 + shadow_off),
                      ImVec2(x1 + shadow_off, y1 + shadow_off),
                      ColWithAlpha(10, 12, 16, 0.48f * plate_a));

  // Two-stage vertical metallic silver-to-white gradient (matching DOA4's PLAYER 1 bar).
  const ImU32 c_top = ColWithAlpha(240, 244, 249, 0.96f * plate_a);
  const ImU32 c_mid = ColWithAlpha(255, 255, 255, 0.98f * plate_a);
  const ImU32 c_mid2 = ColWithAlpha(222, 228, 236, 0.97f * plate_a);
  const ImU32 c_bot = ColWithAlpha(176, 185, 198, 0.96f * plate_a);
  draw->AddRectFilledMultiColor(ImVec2(x0, y0), ImVec2(x1, ym), c_top, c_top, c_mid, c_mid);
  draw->AddRectFilledMultiColor(ImVec2(x0, ym), ImVec2(x1, y1), c_mid2, c_mid2, c_bot, c_bot);

  // Inner metallic bevel (bright top/left highlight, cool dark-silver bottom/right edge).
  const float inset = border;
  draw->AddLine(ImVec2(x0 + inset, y0 + inset), ImVec2(x1 - inset, y0 + inset),
                ColWithAlpha(255, 255, 255, 0.85f * plate_a), 1.0f);
  draw->AddLine(ImVec2(x0 + inset, y1 - inset), ImVec2(x1 - inset, y1 - inset),
                ColWithAlpha(112, 122, 136, 0.85f * plate_a), 1.0f);

  // Crisp dark outer bevel border.
  draw->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), ColWithAlpha(24, 28, 36, 0.96f * plate_a), 0.0f, 0,
                border);

  // Bold geometric sans-serif label centered inside the metallic plate, styled after DOA4's PLAYER 1 plate:
  // slightly expanded uppercase tracking and a top-to-bottom charcoal-to-steel metallic gradient.
  ImFont* font = g_badge_font ? g_badge_font : ImGui::GetFont();
  const bool has_bold_font = (g_badge_font != nullptr);
  float font_size = style.font_size * (has_bold_font ? 1.12f : 1.0f);
  float tracking = has_bold_font ? (font_size * 0.055f) : 0.0f;
  float text_w = MeasureTrackedTextWidth(font, font_size, label, tracking);
  const float max_text_w = std::max(1.0f, (x1 - x0) - 8.0f * style.ui_scale_x);
  if (text_w > max_text_w) {
    const float shrink = max_text_w / text_w;
    font_size *= shrink;
    tracking *= shrink;
    text_w = MeasureTrackedTextWidth(font, font_size, label, tracking);
  }
  const float text_h = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, label).y;
  const float tx = x0 + (x1 - x0 - text_w) * 0.5f;
  const float ty = y0 + (y1 - y0 - text_h) * 0.5f;

  // Subtle bright lower-edge emboss highlight against the silver-white plate.
  const ImU32 text_hi = ColWithAlpha(255, 255, 255, 0.55f * text_a);
  DrawTrackedText(draw, font, font_size, tx, ty + 1.0f, tracking, text_hi, label);

  // Main pass with per-vertex vertical metallic gradient (dark charcoal top -> lighter steel gray bottom).
  const int vtx_begin = draw->VtxBuffer.Size;
  const ImU32 base_col = ColWithAlpha(20, 22, 26, 0.98f * text_a);
  DrawTrackedText(draw, font, font_size, tx, ty, tracking, base_col, label);
  if (!has_bold_font) {
    DrawTrackedText(draw, font, font_size, tx + 0.65f, ty, tracking, base_col, label);
  }
  const int vtx_end = draw->VtxBuffer.Size;
  if (vtx_end > vtx_begin) {
    float min_y = draw->VtxBuffer[vtx_begin].pos.y;
    float max_y = min_y;
    for (int i = vtx_begin + 1; i < vtx_end; ++i) {
      min_y = std::min(min_y, draw->VtxBuffer[i].pos.y);
      max_y = std::max(max_y, draw->VtxBuffer[i].pos.y);
    }
    const float span_y = std::max(1.0f, max_y - min_y);
    for (int i = vtx_begin; i < vtx_end; ++i) {
      const float t = (draw->VtxBuffer[i].pos.y - min_y) / span_y;
      draw->VtxBuffer[i].col = LerpColWithAlpha(16, 16, 20, 92, 96, 102, t, 0.98f * text_a);
    }
  }

  // Small blinking left and right arrows (< / >) flanking the box.
  if (style.draw_arrows && arrow_a > 0.01f) {
    const float cy = (y0 + y1) * 0.5f;
    const float as = style.arrow_size;
    const float ag = style.arrow_gap;
    const float ah = as * 0.82f;
    const ImU32 arrow_fill = ColWithAlpha(244, 248, 255, 0.96f * arrow_a);
    const ImU32 arrow_edge = ColWithAlpha(18, 22, 28, 0.94f * arrow_a);
    const float arrow_stroke = std::max(1.0f, 1.25f * min_scale);

    // Left arrow
    const ImVec2 l0(x0 - ag - as, cy);
    const ImVec2 l1(x0 - ag, cy - ah);
    const ImVec2 l2(x0 - ag, cy + ah);
    draw->AddTriangleFilled(l0, l1, l2, arrow_fill);
    draw->AddTriangle(l0, l1, l2, arrow_edge, arrow_stroke);

    // Right arrow
    const ImVec2 r0(x1 + ag + as, cy);
    const ImVec2 r1(x1 + ag, cy - ah);
    const ImVec2 r2(x1 + ag, cy + ah);
    draw->AddTriangleFilled(r0, r1, r2, arrow_fill);
    draw->AddTriangle(r0, r1, r2, arrow_edge, arrow_stroke);
  }
}

void AddCostumeBadgeFont(ImFontAtlas* atlas) {
  if (!atlas) return;
  static constexpr ImWchar kBadgeRanges[] = {0x0020, 0x007E, 0};
  static constexpr const char* kCandidates[] = {
#if defined(_WIN32)
      "C:\\Windows\\Fonts\\arialbd.ttf",
      "C:\\Windows\\Fonts\\segoeuib.ttf",
      "C:\\Windows\\Fonts\\calibrib.ttf",
#else
      "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
      "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
      "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
#endif
  };
  std::error_code ec;
  for (const char* path : kCandidates) {
    if (!std::filesystem::exists(path, ec)) continue;
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;
    cfg.PixelSnapH = false;
    g_badge_font = atlas->AddFontFromFileTTF(path, 48.0f, &cfg, kBadgeRanges);
    if (g_badge_font) {
      REXLOG_INFO("[doa4][costume-filter] badge font: {}", path);
      return;
    }
  }
  REXLOG_INFO("[doa4][costume-filter] badge font: default fallback");
}

CostumeFilterOverlayDialog::CostumeFilterOverlayDialog(rex::ui::IUISystem* ui)
    : doa4::ui::ImGuiDialog(ui) {}

void CostumeFilterOverlayDialog::OnDraw(ImGuiIO& io) {
  if (io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f) return;

  const auto badges = costume_filter::SnapshotOverlayBadges();
  const int64_t now_ms = NowMs();

  const hitboxes::Viewport vp = hitboxes::ComputePresentViewport(
      io.DisplaySize.x, io.DisplaySize.y, 16.0f / 9.0f,
      rex::cvar::Query<bool>("present_letterbox"));
  if (vp.width <= 0.0f || vp.height <= 0.0f) return;

  const float time_sec = float(now_ms % 60000) * 0.001f;
  const float blink_alpha = 0.30f + 0.70f * (0.5f + 0.5f * std::sin(time_sec * 6.0f));

  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  draw->PushClipRect(ImVec2(vp.x, vp.y), ImVec2(vp.x + vp.width, vp.y + vp.height), true);

  for (int p = 0; p < costume_filter::kPlayers; ++p) {
    const costume_filter::OverlayBadge& b = badges[size_t(p)];
    if (!b.visible) continue;
    if (b.updated_ms > 0 && (now_ms - b.updated_ms) > kStaleBadgeMs) {
      costume_filter::HideOverlayBadge(p);
      continue;
    }
    const float fade = std::clamp(b.fade_alpha, 0.0f, 1.0f);
    if (fade <= 0.01f) continue;

    const costume_filter::BadgeRect rect =
        costume_filter::ComputeBadgeRect(b, vp.x, vp.y, vp.width, vp.height);
    if (!rect.valid) continue;

    DrawMetallicBadge(draw, rect, costume_filter::CategoryLabel(b.category), fade, blink_alpha);
  }

  draw->PopClipRect();
}

}  // namespace doa4
