// Guest hook drawing DOA4's compact native rules card on the lobby ready-up screen.
//
// Hook:
// - sub_8239D4C8 (ui_RoomDrawModeStatusCounts, generated/default/dead_or_alive_4_recomp.161.cpp:1881):
//   Called exclusively from sub_8238C9C0 (page record 0x82C7A034, recomp.2.cpp:2123) while UI scale
//   0x82C68CEC/F0 is set to 1.0f. Runs __imp__sub_8239D4C8 first, then — only when ShouldDrawLobbyRules
//   is true and page fade alpha > 0.01f — reads the 38-byte UiRoomMatchSettings block at 0x833FBF6C,
//   decodes it via rpo_lobby_rules::DecodeRoomRules, and renders a compact native panel (sub_8239F0E8),
//   localized labels (sub_82388170 / 0x82F575D8..0x82F57618 + sub_823BB568), and sheet-0x0B icons/pips
//   (sub_823BB340) using a 16-byte-aligned zeroed temporary guest stack frame below ctx.r1.u32.
//
// Every guest call preserves and restores the full PPCContext and host FPSCR CSR.
// Only temporary scratch bytes below caller ctx.r1.u32 are written (announced via DOA4_RB_ANNOUNCE).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>

#include <rex/kernel/heap.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>

#include "../doa4_sdk.h"
#include "../rollback/rb_announce.h"
#include "generated/default/dead_or_alive_4_funcs.h"
#include "rpo_live.h"
#include "rpo_lobby_rules.h"
#include "rpo_max_ping.h"

extern "C" {
REX_EXTERN(__imp__sub_82399CB0);
REX_EXTERN(__imp__sub_8239D4C8);
REX_EXTERN(__imp__sub_8239DE70);
}

namespace {

namespace lr = doa4::rpo::lobby_rules;

constexpr uint32_t kHookLr = 0x8239D4C8u;
constexpr uint32_t kTimerHookLr = 0x82399CB0u;
constexpr uint32_t kTimerLabelSprite = 0x00040055u;
constexpr uint32_t kTimerDigitZeroSprite = 0x0004004Bu;
constexpr int16_t kTimerCenterX = 348;  // 0x15C: exact horizontal center under crown holder nameplate
constexpr uint32_t kScratchBytes = 256u;
constexpr uint32_t kMinSafeSp = kScratchBytes + 0x1000u;
// 16-byte rect [cx, cy, w, h] passed in r4 to sub_8239F0E8 (ui_DrawStyledTextObjectMode1).
constexpr uint32_t kPanelRectOffset = 80u;
constexpr uint32_t kDrawStructOffset = 128u;
constexpr uint32_t kDrawStructBytes = 36u;
// Sleek dark frosted-glass fill matching DOA4's menu/dialog panels (Create Match / VS bar).
constexpr uint32_t kPanelFillArgb = 0x90182230u;
constexpr uint32_t kAlphaIndicatorRgb = 0x00FFD866u;

uint32_t AllocPersistentUtf16Be(std::string_view text) {
  rex::kernel::GuestAddressSpace* mem = doa4::sdk::GuestSpace();
  if (!mem) return 0u;
  const std::vector<uint8_t> bytes = doa4::rpo::EncodeUtf16BeNullTerminated(text, 64u);
  const uint32_t guest_addr = mem->SystemHeapAlloc(static_cast<uint32_t>(bytes.size()));
  if (guest_addr == 0u) return 0u;
  uint8_t* host = mem->TranslateVirtual<uint8_t*>(guest_addr);
  if (!host) return 0u;
  DOA4_RB_ANNOUNCE(host, bytes.size());
  std::memcpy(host, bytes.data(), bytes.size());
  return guest_addr;
}

uint32_t Alpha152IndicatorGuestPtr() {
  static uint32_t addr = 0u;
  if (addr == 0u) addr = AllocPersistentUtf16Be(lr::kAlpha152IndicatorText);
  return addr;
}

int16_t LoadS16(const uint8_t* base, uint32_t addr) {
  return static_cast<int16_t>(rex::memory::load_and_swap<uint16_t>(base + addr));
}

uint32_t LoadU32(const uint8_t* base, uint32_t addr) {
  return rex::memory::load_and_swap<uint32_t>(base + addr);
}

float LoadFloat(const uint8_t* base, uint32_t addr) {
  return rex::memory::load_and_swap<float>(base + addr);
}

void ZeroGuest(uint8_t* base, uint32_t addr, size_t size) {
  DOA4_RB_ANNOUNCE(base + addr, size);
  std::memset(base + addr, 0, size);
}

void StoreU8(uint8_t* base, uint32_t addr, uint8_t value) {
  DOA4_RB_ANNOUNCE(base + addr, 1);
  base[addr] = value;
}

void StoreU16(uint8_t* base, uint32_t addr, uint16_t value) {
  DOA4_RB_ANNOUNCE(base + addr, 2);
  rex::memory::store_and_swap<uint16_t>(base + addr, value);
}

void StoreU32(uint8_t* base, uint32_t addr, uint32_t value) {
  DOA4_RB_ANNOUNCE(base + addr, 4);
  rex::memory::store_and_swap<uint32_t>(base + addr, value);
}

void StoreFloat(uint8_t* base, uint32_t addr, float value) {
  DOA4_RB_ANNOUNCE(base + addr, 4);
  rex::memory::store_and_swap<float>(base + addr, value);
}

bool SettingsPanelOpen(const uint8_t* base) {
  if (base[lr::kSettingsPanelOpenAddr] != 0u) return true;
  const float fade_in = LoadFloat(base, lr::kSettingsViewFadeAddr + 0u);
  const float fade_out = LoadFloat(base, lr::kSettingsViewFadeAddr + 12u);
  const float view_alpha = (1.0f - fade_out) * fade_in;
  return std::isfinite(view_alpha) && view_alpha > 0.0f;
}

void SetVirtualCanvas(PPCContext& ctx, uint8_t* base, uint32_t sp, uint32_t w, uint32_t h) {
  ctx.r1.u32 = sp;
  ctx.r3.u64 = w;
  ctx.r4.u64 = h;
  ctx.lr = kHookLr;
  sub_823BF868(ctx, base);
}

uint32_t LookupLocalizedString(PPCContext& ctx, uint8_t* base, uint32_t sp, uint32_t string_id, uint32_t lang) {
  ctx.r1.u32 = sp;
  ctx.r3.u64 = string_id;
  ctx.r4.u64 = lang;
  ctx.lr = kHookLr;
  sub_82388170(ctx, base);
  return ctx.r3.u32;
}

void DrawPanel(PPCContext& ctx, uint8_t* base, uint32_t sp, const lr::RulesCardLayout& lay, float fade) {
  // Use DOA4's native frosted-glass bordered box (sub_8239F0E8 / ui_DrawStyledTextObjectMode1),
  // matching Create Match boxes and the WINNER STAYS player bar, on layer 1 behind layer-0 content.
  const uint32_t rect = sp + kPanelRectOffset;
  StoreFloat(base, rect + 0u, lay.panel_cx);
  StoreFloat(base, rect + 4u, lay.panel_cy);
  StoreFloat(base, rect + 8u, lay.panel_w);
  StoreFloat(base, rect + 12u, lay.panel_h);
  ctx.r1.u32 = sp;
  ctx.r3.u64 = 0u;
  ctx.r4.u64 = rect;
  ctx.r5.u64 = 1u;  // layer 1 (behind layer 0 text & sprites)
  ctx.r6.u64 = kPanelFillArgb;
  ctx.f1.f64 = static_cast<double>(fade);
  ctx.f2.f64 = 1.0;  // crisp white border alpha
  ctx.f3.f64 = 1.0;  // 1x scale
  ctx.lr = kHookLr;
  sub_8239F0E8(ctx, base);
}

void DrawSprite(PPCContext& ctx, uint8_t* base, uint32_t sp, const lr::SpritePlacement& s, uint32_t color) {
  const uint32_t draw = sp + kDrawStructOffset;
  ZeroGuest(base, draw, kDrawStructBytes);
  StoreU16(base, draw + 0u, 36u);
  StoreU16(base, draw + 2u, 257u);
  StoreU32(base, draw + 4u, s.sprite_id);
  StoreFloat(base, draw + 12u, s.cx);
  StoreFloat(base, draw + 16u, s.cy);
  StoreU8(base, draw + 20u, 0u);     // layer 0 (in front of sub_8239F0E8 layer 1)
  StoreU8(base, draw + 21u, 0x50u);  // horiz center | vert center (sub_823B9180)
  StoreU8(base, draw + 22u, 0u);
  StoreU8(base, draw + 23u, 0x0Cu);  // flags matching sub_824D2810
  StoreFloat(base, draw + 24u, s.scale);
  StoreFloat(base, draw + 28u, s.scale);
  StoreU32(base, draw + 32u, color);

  ctx.r1.u32 = sp;
  ctx.r3.u64 = draw;
  ctx.lr = kHookLr;
  sub_823BB340(ctx, base);
}

void DrawText(PPCContext& ctx, uint8_t* base, uint32_t sp, uint32_t str_ptr, const lr::TextPlacement& t,
              uint32_t color) {
  if (str_ptr == 0u) return;
  const uint32_t draw = sp + kDrawStructOffset;
  ZeroGuest(base, draw, kDrawStructBytes);
  StoreU16(base, draw + 0u, 36u);
  StoreU16(base, draw + 2u, 264u);
  StoreU32(base, draw + 4u, str_ptr);
  StoreFloat(base, draw + 8u, t.x);
  StoreFloat(base, draw + 12u, t.y);
  StoreU32(base, draw + 16u, color);
  StoreU8(base, draw + 20u, t.align);
  StoreU8(base, draw + 21u, 0u);     // layer 0 (in front of sub_8239F0E8 layer 1)
  StoreU8(base, draw + 22u, 0x21u);  // font 0 / standard flags matching sub_824D2810
  StoreU8(base, draw + 23u, 0x18u);  // visible | fit max_width matching sub_824D2810
  StoreFloat(base, draw + 24u, t.max_width);
  StoreFloat(base, draw + 28u, t.scale);
  StoreFloat(base, draw + 32u, t.scale);

  ctx.r1.u32 = sp;
  ctx.r3.u64 = draw;
  ctx.r4.u64 = 0u;
  ctx.lr = kHookLr;
  sub_823BB568(ctx, base);
}

bool CanDrawLobbyRulesNow(const uint8_t* base) {
  const bool online = doa4::rpo::live::Online();
  const bool in_room = online && doa4::rpo::live::InRoom();
  const bool lobby_active = base[lr::kLobbyActiveFlagAddr] != 0u;
  const bool dialog_open = LoadU32(base, lr::kDialogFlagAddr) != 0u || base[lr::kSysKeyboardOpenAddr] != 0u;
  // sub_8239D4C8 / sub_8239DE70 only run on the dedicated match ready-up panel pages (0x82C7A034 / 0x82C7A05C),
  // not in the 3D avatar room scene (0x824B2150); stale 0x830CAC01/0x830CAC05 bytes from opening "Start Game"
  // in the 3D room menu must not suppress the rules card here.
  const bool room_menu_open = false;
  const bool settings_panel_open = SettingsPanelOpen(base);
  return lr::ShouldDrawLobbyRules(online, in_room, lobby_active, dialog_open, room_menu_open, settings_panel_open);
}

void DrawTimerSprite(PPCContext& ctx, uint8_t* base, uint32_t sp, uint32_t sprite_id, int16_t x, int16_t y,
                     uint32_t r9_flag, double alpha) {
  ctx.r1.u32 = sp;
  ctx.r3.u64 = sprite_id;
  ctx.r4.s64 = x;
  ctx.r5.s64 = y;
  ctx.r6.u64 = 1u;  // layer 1 (matches sub_82399CB0 modes != 1)
  ctx.r9.u64 = r9_flag;
  ctx.f1.f64 = alpha;
  ctx.f2.f64 = 1.0;
  ctx.lr = kTimerHookLr;
  sub_823934A0(ctx, base);
}

void MaybeDrawLobbyRulesCard(PPCContext& ctx, uint8_t* base, float raw_alpha) {
  if (!CanDrawLobbyRulesNow(base)) {
    return;
  }

  const float fade = std::isfinite(raw_alpha) ? std::clamp(raw_alpha, 0.0f, 1.0f) : 0.0f;
  const uint8_t alpha_byte = static_cast<uint8_t>(std::lround(fade * 255.0f));
  if (fade <= 0.01f || alpha_byte == 0u) return;

  const uint32_t caller_sp = ctx.r1.u32;
  if (caller_sp < kMinSafeSp) return;

  const auto settings = std::span<const uint8_t>(base + lr::kSettingsBlockAddr, lr::kSettingsBlockSize);
  const lr::Rules rules = lr::DecodeRoomRules(settings);
  const int16_t win_streak = LoadS16(base, lr::kWinStreakAddr);
  const bool streak_visible = lr::IsWinStreakTextVisible(rules.game_mode, win_streak);
  const bool alpha152 = doa4::rpo::live::CurrentRoomAlpha152();
  const lr::RulesCardLayout lay = lr::ComputeRulesCardLayout(rules, streak_visible, alpha152);
  const uint32_t color = (static_cast<uint32_t>(alpha_byte) << 24) | 0x00FFFFFFu;

  const uint32_t orig_w = LoadU32(base, lr::kCanvasVirtWAddr);
  const uint32_t orig_h = LoadU32(base, lr::kCanvasVirtHAddr);
  const bool profile_loaded = LoadU32(base, lr::kSaveSlotPtrAddr) != 0u;
  const uint32_t lang = lr::ClampLanguageIndex(profile_loaded, base[lr::kLangByteAddr]);

  const uint32_t host_csr = ctx.fpscr.GetCSR();
  const PPCContext saved = ctx;
  const uint32_t sp = (caller_sp - kScratchBytes) & ~15u;
  ZeroGuest(base, sp, kScratchBytes);

  SetVirtualCanvas(ctx, base, sp, static_cast<uint32_t>(lr::kVirtualWidth),
                   static_cast<uint32_t>(lr::kVirtualHeight));

  DrawPanel(ctx, base, sp, lay, fade);

  const uint32_t mode_str = LookupLocalizedString(ctx, base, sp, lay.mode_string_id, lang);
  const uint32_t battle_str = LookupLocalizedString(ctx, base, sp, lay.battle_string_id, lang);
  const uint32_t rounds_label_str = LoadU32(base, lr::kLabelRoundsTableAddr + lang * 4u);
  const uint32_t life_label_str = LoadU32(base, lr::kLabelLifeTableAddr + lang * 4u);
  const uint32_t time_label_str = LoadU32(base, lr::kLabelTimeTableAddr + lang * 4u);

  DrawSprite(ctx, base, sp, lay.mode_icon, color);
  DrawText(ctx, base, sp, mode_str, lay.mode_text, color);
  DrawSprite(ctx, base, sp, lay.battle_icon, color);
  DrawText(ctx, base, sp, battle_str, lay.battle_text, color);

  DrawText(ctx, base, sp, rounds_label_str, lay.rounds_label, color);
  for (size_t i = 0; i < lay.round_pip_count; ++i) {
    // Always draw the silver border ring first (0x000B0082), then overlay the blue light
    // (0x000B0081) for active rounds — matching DOA4's native sub_824D2810 layering.
    lr::SpritePlacement ring = lay.round_pips[i];
    ring.sprite_id = lr::kRoundPipEmptySprite;
    DrawSprite(ctx, base, sp, ring, color);
    if (lay.round_pips[i].sprite_id == lr::kRoundPipFilledSprite) {
      DrawSprite(ctx, base, sp, lay.round_pips[i], color);
    }
  }

  DrawText(ctx, base, sp, life_label_str, lay.life_label, color);
  for (const lr::SpritePlacement& pip : lay.life_pips) {
    lr::SpritePlacement frame = pip;
    frame.sprite_id = lr::kLifePipEmptySprite;
    DrawSprite(ctx, base, sp, frame, color);
    if (pip.sprite_id == lr::kLifePipFilledSprite) {
      DrawSprite(ctx, base, sp, pip, color);
    }
  }

  DrawText(ctx, base, sp, time_label_str, lay.time_label, color);
  DrawSprite(ctx, base, sp, lay.timer_icon, color);

  if (lay.show_alpha152) {
    const uint32_t alpha_color = (static_cast<uint32_t>(alpha_byte) << 24) | kAlphaIndicatorRgb;
    DrawText(ctx, base, sp, Alpha152IndicatorGuestPtr(), lay.alpha152_text, alpha_color);
  }

  if (orig_w != 0u && orig_h != 0u) {
    SetVirtualCanvas(ctx, base, sp, orig_w, orig_h);
  }

  ctx = saved;
  ctx.fpscr.SetCSR(host_csr);
}

}  // namespace

REX_HOOK_RAW(sub_82399CB0) {
  const uint8_t mode = static_cast<uint8_t>(ctx.r4.u32 & 0xFFu);
  const int16_t win_streak = LoadS16(base, lr::kWinStreakAddr);
  const bool streak_visible = lr::IsWinStreakTextVisible(mode, win_streak);
  const std::optional<int16_t> shifted_y = lr::ComputeShiftedLobbyTimerY(mode, streak_visible);

  if (!shifted_y || !CanDrawLobbyRulesNow(base) || ctx.r1.u32 < kMinSafeSp) {
    __imp__sub_82399CB0(ctx, base);
    return;
  }

  const double alpha = ctx.f1.f64;
  const uint32_t orig_w = LoadU32(base, lr::kCanvasVirtWAddr);
  const uint32_t orig_h = LoadU32(base, lr::kCanvasVirtHAddr);
  const float orig_sx = LoadFloat(base, lr::kUiScaleXAddr);
  const float orig_sy = LoadFloat(base, lr::kUiScaleYAddr);

  const uint32_t host_csr = ctx.fpscr.GetCSR();
  const PPCContext saved = ctx;
  const uint32_t sp = (ctx.r1.u32 - kScratchBytes) & ~15u;
  ZeroGuest(base, sp, kScratchBytes);

  StoreFloat(base, lr::kUiScaleXAddr, 1.0f);
  StoreFloat(base, lr::kUiScaleYAddr, 1.0f);
  SetVirtualCanvas(ctx, base, sp, static_cast<uint32_t>(lr::kVirtualWidth),
                   static_cast<uint32_t>(lr::kVirtualHeight));

  if (base[lr::kLobbyActiveFlagAddr] != 0u) {
    ctx.r1.u32 = sp;
    ctx.r3.u64 = lr::kLobbyTimerObjAddr;
    ctx.lr = kTimerHookLr;
    sub_824A68D0(ctx, base);
    const int32_t secs = std::clamp<int32_t>(static_cast<int32_t>(ctx.r3.s16), 0, 99);
    const uint32_t tens_sprite = kTimerDigitZeroSprite + static_cast<uint32_t>(secs / 10);
    const uint32_t ones_sprite = kTimerDigitZeroSprite + static_cast<uint32_t>(secs % 10);

    DrawTimerSprite(ctx, base, sp, kTimerLabelSprite, kTimerCenterX, *shifted_y, 96u, alpha);
    DrawTimerSprite(ctx, base, sp, tens_sprite, kTimerCenterX, *shifted_y, 128u, alpha);
    DrawTimerSprite(ctx, base, sp, ones_sprite, kTimerCenterX, *shifted_y, 0u, alpha);
  }

  if (orig_w != 0u && orig_h != 0u) {
    SetVirtualCanvas(ctx, base, sp, orig_w, orig_h);
  }
  StoreFloat(base, lr::kUiScaleXAddr, orig_sx);
  StoreFloat(base, lr::kUiScaleYAddr, orig_sy);

  ctx = saved;
  ctx.fpscr.SetCSR(host_csr);
}

REX_HOOK_RAW(sub_8239D4C8) {
  const float raw_alpha = static_cast<float>(ctx.f1.f64);
  __imp__sub_8239D4C8(ctx, base);
  MaybeDrawLobbyRulesCard(ctx, base, raw_alpha);
}

REX_HOOK_RAW(sub_8239DE70) {
  const float raw_alpha = static_cast<float>(ctx.f1.f64);
  __imp__sub_8239DE70(ctx, base);
  MaybeDrawLobbyRulesCard(ctx, base, raw_alpha);
}
