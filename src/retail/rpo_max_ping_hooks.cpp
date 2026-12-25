// Guest hooks adding the native 17th row ("Max Ping") to Create Lobby (UiRoomSettingsPage,
// 0x82E6FDE4) and coordinating the ping-refusal dialog swap chained from rp_board_ui_hooks.cpp.
//
// Verified against doa4.bin, re/decomp, and generated/default/:
// - 0x82E6FDE4 (UiRoomSettingsPage, vtables 0x82299338 / 0x8229952C): Create Lobby form ONLY.
//   (Search Filter is a separate object 0x82E6FDA4; in-room settings panel is 0x82E753E0.)
//   +0x10 (u8)  active main-form flag (0 while editing text or inside a picker popup)
//   +0x18 (u32) focused item pointer (row 0 Create = 0x83404DBC, row 15 Flag = 0x82E6FB00)
//   +0x2C (u8)  focused row index (0..15)
//   +0x30 (u32) pad-repeat timer (cleared to 0 at end of sub_824AC578)
// - sub_824AC270 (called only from sub_824ADA18, vtable+0 of 0x82E6FDE4): page enter. Resets and
//   loads CreateLobbyMaxPingMenuState from online_create_max_ping and syncs rpo::live::SetCreateMaxPing.
// - sub_824AC578 (vtable+0xC of 0x82E6FDE4): step/input. Intercepts 15+Down / 0+Up -> row 16,
//   row 16 Up -> 15 / Down -> 0 / Left,Right,A -> cycle value with SFX 0xBC / B -> cancel.
//   Native help bar is updated via sub_824A43D8(0, 1, help_ptr, btnA, btnB) using 0x82E6FB4C/50.
// - sub_8238BB00 (page record 0x82C79FC0): draws the 0x8303ED50 option picker grid (16 rows,
//   width 533, height 150, viewport top 115..bottom 580, scroll_y +0x30, top_idx +0x26, bot_idx +0x28).
//   Draws rows 0..14 natively (clamping count to 15), then places row 15 ("Flag") in the left
//   column (x = 350) and row 16 ("Max Ping") in the right column (x = 930) side-by-side on the
//   bottom row (y = 494 when scroll_y = -785) using a scratch copy of DAT_8303ED88[15] +
//   sub_82391248, persistent guest UTF-16BE strings + sub_823BB568, and native arrows via sub_8238B800.
// - sub_824AD8C0 (already hooked in rpo_economy_hooks.cpp): chains OnCreateLobbyConfirmBegin(base)
//   before __imp__sub_824AD8C0 and OnCreateLobbyConfirmEnd(accepted) after.
// - sub_823B2578 (already hooked in rp_board_ui_hooks.cpp): chains MaybeSwapJoinRefusalDialog(ctx, base).
//   Dialog message r6 is copied immediately by sub_823B2578 into 0x831A5998 (0x200 bytes max);
//   we still store UTF-16BE text in a persistent SystemHeapAlloc(512) buffer for safe lifetime.
//
// Virtual canvas save/restore uses active canvas globals 0x82C68CC4 / 0x82C68CC8 via sub_823BF868.
// Every guest call preserves full PPCContext + host FPSCR CSR; every guest write uses DOA4_RB_ANNOUNCE.

#include "rpo_max_ping_hooks.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

#include <rex/kernel/heap.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>

#include "../doa4_sdk.h"
#include "../rollback/rb_announce.h"
#include "generated/default/dead_or_alive_4_funcs.h"
#include "rpo_economy_hooks.h"
#include "rpo_live.h"
#include "rpo_max_ping.h"

REXCVAR_DECLARE(int32_t, online_create_max_ping);
REXCVAR_DECLARE(bool, online_alpha152_notice_seen);

extern "C" {
REX_EXTERN(__imp__sub_824AAE80);
REX_EXTERN(__imp__sub_824AC270);
REX_EXTERN(__imp__sub_824AC578);
REX_EXTERN(__imp__sub_8238BB00);
}

namespace {

constexpr uint32_t kCurrentMenuPageAddr = 0x830CA808u;
constexpr uint32_t kMenuTransitionAddr = 0x830CA810u;
constexpr uint32_t kSystemUiOpenAddr = 0x830C1CACu;
constexpr uint32_t kMgrPtrAddr = 0x82E6EC10u;
constexpr uint32_t kMgrPadOff = 0x111Cu;
constexpr uint32_t kMgrSearchResultsOff = 0x1FCu;  // the search results (rpo_max_ping.h kSearchResultBytes each) ...
constexpr uint32_t kMgrSearchCountOff = 0xF44u;    // ... and their number, at most 25

constexpr uint32_t kPageActiveFlagOff = 0x10u;
constexpr uint32_t kPageFocusedPtrOff = 0x18u;
constexpr uint32_t kPageFocusedRowOff = 0x2Cu;
constexpr uint32_t kPagePadTimerOff = 0x30u;

constexpr uint32_t kCreateItemAddr = 0x83404DBCu;
constexpr uint32_t kFlagItemAddr = 0x82E6FB00u;
// sub_824A6090 loads widgetA (r6) from 0x82E6FB34+28 (0x82E6FB50) and widgetB (r7) from +24 (0x82E6FB4C).
constexpr uint32_t kHelpWidgetAAddr = 0x82E6FB50u;
constexpr uint32_t kHelpWidgetBAddr = 0x82E6FB4Cu;
constexpr uint32_t kCancelSfxId = 5u;  // cue field of kBtnDescB (0x821B7460)

// Option picker list widget (0x8303ED50) initialized by sub_82393A88.
constexpr uint32_t kPickerAddr = 0x8303ED50u;
constexpr uint32_t kPickerCountOff = 0x00u;       // s16 DAT_8303ED50 (native count = 16)
constexpr uint32_t kPickerPulseOff = 0x08u;       // f32 DAT_8303ED58 (border/arrow pulse alpha)
constexpr uint32_t kPickerFocusScaleOff = 0x18u;  // f32 DAT_8303ED68 (focused scale = 1.1f)
constexpr uint32_t kPickerRowHeightOff = 0x22u;   // s16 DAT_8303ED72 (row step = 150)
constexpr uint32_t kPickerShowArrowsOff = 0x24u;  // u8  DAT_8303ED74 (side arrows enabled)
constexpr uint32_t kPickerTopIdxOff = 0x26u;      // s16 DAT_8303ED76
constexpr uint32_t kPickerBotIdxOff = 0x28u;      // s16 DAT_8303ED78
constexpr uint32_t kPickerScrollSpeedOff = 0x2Cu; // f32 DAT_8303ED7C
constexpr uint32_t kPickerScrollYOff = 0x30u;     // s16 DAT_8303ED80
constexpr uint32_t kPickerScrollTargetOff = 0x32u;// s16 DAT_8303ED82
constexpr uint32_t kPickerWidgetsOff = 0x38u;     // u32[16] DAT_8303ED88
constexpr uint32_t kPickerWidgetBytes = 0x8Cu;
constexpr uint32_t kPickerWidgetScaleOff = 0x6Cu;
constexpr uint32_t kPickerWidgetStateOff = 0x84u;

constexpr int16_t kPickerTopScrollY = 115;       // row 0 at top slot (y = 194)
constexpr int16_t kPickerFlagScrollY = -785;     // rows 15 (Flag) & 16 (Max Ping) at bottom slot (y = 494)
constexpr int16_t kPickerAlphaScrollY = -935;    // row 17 (Alpha-152) at bottom slot (y = 494), Flag/Max Ping at 344
constexpr int16_t kPickerTopIdxBottom = 11;      // visible window rows 11..15 when parked at bottom pair
constexpr int16_t kPickerBotIdxBottom = 15;
constexpr int16_t kPickerWidth = 533;            // 0x215
constexpr int16_t kRowCenterX = 640;
constexpr int16_t kLeftColX = 350;               // 0x15E (left column: Grade, Flag)
constexpr int16_t kRightColX = 930;              // 0x3A2 (right column: Language, Max Ping)
constexpr int16_t kUpArrowY = 105;               // DAT_8303ED84 (115) - 10 (matches sub_823949E8)
constexpr int16_t kDownArrowY = 590;             // DAT_8303ED86 (580) + 10
constexpr int16_t kSideArrowOffsetX = 258;       // (533 / 2) - 8 = 258 (matches sub_82393188)

constexpr uint32_t kUiScaleXAddr = 0x82C68CECu;
constexpr uint32_t kUiScaleYAddr = 0x82C68CF0u;
constexpr uint32_t kCanvasVirtWAddr = 0x82C68CC4u;
constexpr uint32_t kCanvasVirtHAddr = 0x82C68CC8u;
constexpr uint32_t kVirtualWidth = 1280u;
constexpr uint32_t kVirtualHeight = 720u;

constexpr uint32_t kHookLr = 0x8238BB00u;
constexpr uint32_t kStepHookLr = 0x824AC578u;
constexpr uint32_t kScratchBytes = 512u;
constexpr uint32_t kMinSafeSp = kScratchBytes + 1024u + 0x1000u;
constexpr uint32_t kDrawStructOffset = 128u;
constexpr uint32_t kDrawStructBytes = 36u;
constexpr uint32_t kWidgetCopyOffset = 256u;

constexpr size_t kMaxDialogChars = 255u;
constexpr uint32_t kRefusalBufBytes = 512u;  // 256 UTF-16BE units matching 0x831A5998

std::mutex g_menu_mu;
doa4::rpo::CreateLobbyMaxPingMenuState g_menu;
std::atomic<int32_t> g_pending_save_ms{-1};
std::atomic<bool> g_pending_save_alpha_notice{false};
std::atomic<bool> g_alpha_notice_seen_local{false};
std::atomic<bool> g_alpha_notice_open{false};
std::mutex g_refusal_buf_mu;
uint32_t g_refusal_guest_addr = 0u;

bool AlphaNoticeAlreadySeen() {
  return g_alpha_notice_seen_local.load(std::memory_order_relaxed) || REXCVAR_GET(online_alpha152_notice_seen);
}

uint8_t LoadU8(const uint8_t* base, uint32_t addr) { return base[addr]; }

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

void CopyGuest(uint8_t* base, uint32_t dst, const void* src, size_t size) {
  DOA4_RB_ANNOUNCE(base + dst, size);
  std::memcpy(base + dst, src, size);
}

void StoreU8(uint8_t* base, uint32_t addr, uint8_t value) {
  DOA4_RB_ANNOUNCE(base + addr, 1);
  base[addr] = value;
}

void StoreU16(uint8_t* base, uint32_t addr, uint16_t value) {
  DOA4_RB_ANNOUNCE(base + addr, 2);
  rex::memory::store_and_swap<uint16_t>(base + addr, value);
}

void StoreS16(uint8_t* base, uint32_t addr, int16_t value) {
  StoreU16(base, addr, static_cast<uint16_t>(value));
}

void StoreU32(uint8_t* base, uint32_t addr, uint32_t value) {
  DOA4_RB_ANNOUNCE(base + addr, 4);
  rex::memory::store_and_swap<uint32_t>(base + addr, value);
}

void StoreFloat(uint8_t* base, uint32_t addr, float value) {
  DOA4_RB_ANNOUNCE(base + addr, 4);
  rex::memory::store_and_swap<float>(base + addr, value);
}

uint32_t AllocPersistentUtf16Be(std::string_view text) {
  rex::kernel::GuestAddressSpace* mem = doa4::sdk::GuestSpace();
  if (!mem) return 0u;
  const std::vector<uint8_t> bytes = doa4::rpo::EncodeUtf16BeNullTerminated(text, kMaxDialogChars);
  const uint32_t guest_addr = mem->SystemHeapAlloc(static_cast<uint32_t>(bytes.size()));
  if (guest_addr == 0u) return 0u;
  uint8_t* host = mem->TranslateVirtual<uint8_t*>(guest_addr);
  if (!host) return 0u;
  DOA4_RB_ANNOUNCE(host, bytes.size());
  std::memcpy(host, bytes.data(), bytes.size());
  return guest_addr;
}

uint32_t LabelGuestPtr() {
  static const uint32_t addr = AllocPersistentUtf16Be(doa4::rpo::kCreateMaxPingLabel);
  return addr;
}

uint32_t HelpGuestPtr() {
  static const uint32_t addr = AllocPersistentUtf16Be(doa4::rpo::kCreateMaxPingHelpText);
  return addr;
}

uint32_t ValueLabelGuestPtr(uint16_t ms) {
  static const std::array<uint32_t, 5> addrs = {
      AllocPersistentUtf16Be(doa4::rpo::FormatMaxPingLabel(doa4::rpo::kAllowedMaxPings[0])),
      AllocPersistentUtf16Be(doa4::rpo::FormatMaxPingLabel(doa4::rpo::kAllowedMaxPings[1])),
      AllocPersistentUtf16Be(doa4::rpo::FormatMaxPingLabel(doa4::rpo::kAllowedMaxPings[2])),
      AllocPersistentUtf16Be(doa4::rpo::FormatMaxPingLabel(doa4::rpo::kAllowedMaxPings[3])),
      AllocPersistentUtf16Be(doa4::rpo::FormatMaxPingLabel(doa4::rpo::kAllowedMaxPings[4])),
  };
  for (size_t i = 0; i < doa4::rpo::kAllowedMaxPings.size(); ++i) {
    if (doa4::rpo::kAllowedMaxPings[i] == ms) return addrs[i];
  }
  return addrs[0];
}

uint32_t AlphaLabelGuestPtr() {
  static const uint32_t addr = AllocPersistentUtf16Be(doa4::rpo::kCreateAlpha152Label);
  return addr;
}

uint32_t AlphaHelpGuestPtr() {
  static const uint32_t addr = AllocPersistentUtf16Be(doa4::rpo::kCreateAlpha152HelpText);
  return addr;
}

uint32_t AlphaValueLabelGuestPtr(bool enabled) {
  static const std::array<uint32_t, 2> addrs = {
      AllocPersistentUtf16Be(doa4::rpo::FormatAlpha152Label(false)),
      AllocPersistentUtf16Be(doa4::rpo::FormatAlpha152Label(true)),
  };
  return addrs[enabled ? 1u : 0u];
}

void OpenMenuFromCvar() {
  const uint16_t initial = doa4::rpo::SanitizeMaxPing(REXCVAR_GET(online_create_max_ping));
  {
    std::lock_guard<std::mutex> lock(g_menu_mu);
    g_menu.Open(static_cast<int32_t>(initial));
  }
  g_alpha_notice_open.store(false, std::memory_order_relaxed);
  doa4::rpo::live::SetCreateMaxPing(initial);
  doa4::rpo::live::SetCreateAlpha152(false);
}

uint32_t ReadActivePadIndex(const uint8_t* base) {
  const uint32_t mgr = LoadU32(base, kMgrPtrAddr);
  if (mgr == 0u || !doa4::sdk::IsGuestMapped(mgr + kMgrPadOff, 4u, false)) return 0u;
  return LoadU32(base, mgr + kMgrPadOff);
}

bool PollPad(PPCContext& ctx, uint8_t* base, uint32_t sp, uint32_t pad_idx,
             void (*fn)(PPCContext&, uint8_t*)) {
  ctx.r1.u32 = sp;
  ctx.r3.u64 = pad_idx;
  ctx.lr = kStepHookLr;
  fn(ctx, base);
  return (ctx.r3.u32 & 0xFFu) != 0u;
}

void PlaySfx(PPCContext& ctx, uint8_t* base, uint32_t sp, uint32_t sfx_id) {
  ctx.r1.u32 = sp;
  ctx.r3.u64 = sfx_id;
  ctx.f1.f64 = 1.0;
  ctx.lr = kStepHookLr;
  sub_82543010(ctx, base);
}

void ShowCustomHelpBar(PPCContext& ctx, uint8_t* base, uint32_t sp, uint32_t help_ptr) {
  if (help_ptr == 0u) return;
  ctx.r1.u32 = sp;
  ctx.r3.u64 = 0u;
  ctx.r4.u64 = 1u;
  ctx.r5.u64 = help_ptr;
  ctx.r6.u64 = LoadU32(base, kHelpWidgetAAddr);
  ctx.r7.u64 = LoadU32(base, kHelpWidgetBAddr);
  ctx.lr = kStepHookLr;
  sub_824A43D8(ctx, base);
}

void RestoreNativeItemHelpBar(PPCContext& ctx, uint8_t* base, uint32_t sp, uint32_t item_addr) {
  ctx.r1.u32 = sp;
  ctx.r3.u64 = item_addr;
  ctx.lr = kStepHookLr;
  sub_824A6078(ctx, base);
}

void SetPickerWindow(uint8_t* base, int16_t scroll_y, int16_t top_idx, int16_t bot_idx) {
  StoreS16(base, kPickerAddr + kPickerScrollYOff, scroll_y);
  StoreS16(base, kPickerAddr + kPickerScrollTargetOff, scroll_y);
  StoreFloat(base, kPickerAddr + kPickerScrollSpeedOff, 0.0f);
  StoreS16(base, kPickerAddr + kPickerTopIdxOff, top_idx);
  StoreS16(base, kPickerAddr + kPickerBotIdxOff, bot_idx);
}

void SetVirtualCanvas(PPCContext& ctx, uint8_t* base, uint32_t sp, uint32_t w, uint32_t h) {
  ctx.r1.u32 = sp;
  ctx.r3.u64 = w;
  ctx.r4.u64 = h;
  ctx.lr = kHookLr;
  sub_823BF868(ctx, base);
}

void DrawArrow(PPCContext& ctx, uint8_t* base, uint32_t sp, int16_t x, int16_t y, uint32_t layer, uint32_t size_arg,
               uint32_t glyph, float fade) {
  ctx.r1.u32 = sp;
  ctx.r3.s64 = x;
  ctx.r4.s64 = y;
  ctx.r5.u64 = layer;
  ctx.r6.u64 = size_arg;
  ctx.r7.u64 = glyph;
  ctx.f1.f64 = static_cast<double>(fade);
  ctx.lr = kHookLr;
  sub_8238B800(ctx, base);
}

void DrawText(PPCContext& ctx, uint8_t* base, uint32_t sp, uint32_t str_ptr, float x, float y, float max_width,
              float scale, uint32_t color, uint8_t layer) {
  if (str_ptr == 0u) return;
  const uint32_t draw = sp + kDrawStructOffset;
  ZeroGuest(base, draw, kDrawStructBytes);
  StoreU16(base, draw + 0u, 36u);
  StoreU16(base, draw + 2u, 264u);
  StoreU32(base, draw + 4u, str_ptr);
  StoreFloat(base, draw + 8u, x);
  StoreFloat(base, draw + 12u, y);
  StoreU32(base, draw + 16u, color);
  StoreU8(base, draw + 20u, 0x50u);  // center horizontal | center vertical
  StoreU8(base, draw + 21u, layer);  // layer 0 (focused) or 2 (dim, in front of layer-3 bg)
  StoreU8(base, draw + 22u, 0x21u);  // font 0 matching sub_823913A8 / sub_824D2810
  StoreU8(base, draw + 23u, 0x18u);  // visible | fit max_width
  StoreFloat(base, draw + 24u, max_width);
  StoreFloat(base, draw + 28u, scale);
  StoreFloat(base, draw + 32u, scale);

  ctx.r1.u32 = sp;
  ctx.r3.u64 = draw;
  ctx.r4.u64 = 0u;
  ctx.lr = kHookLr;
  sub_823BB568(ctx, base);
}

float QueryRowFade(PPCContext& ctx, uint8_t* base, uint32_t sp, int16_t row_y) {
  ctx.r1.u32 = sp;
  ctx.r3.u64 = kPickerAddr;
  ctx.r4.s64 = row_y;
  ctx.lr = kHookLr;
  sub_82394940(ctx, base);
  const float f = static_cast<float>(ctx.f1.f64);
  return std::isfinite(f) ? std::clamp(f, 0.0f, 1.0f) : 0.0f;
}

// Draws row 15 ("Flag") in the left column (x = 350, matching Grade above it) using DOA4's exact
// sub_823949E8 call sequence so Flag and Max Ping sit side-by-side on the bottom row.
void DrawFlagRowAtLeft(PPCContext& ctx, uint8_t* base, uint32_t sp, int16_t row_y, bool focused, float page_fade,
                       float row_fade, float pulse_alpha, float focus_scale, bool show_arrows) {
  const uint32_t flag_widget = LoadU32(base, kPickerAddr + kPickerWidgetsOff + 15u * 4u);
  if (flag_widget == 0u || !doa4::sdk::IsGuestMapped(flag_widget, kPickerWidgetBytes, false)) return;

  const uint32_t layer = focused ? 2u : 3u;
  const float scale = focused ? focus_scale : 1.0f;
  const float text_fade = row_fade * page_fade;
  const float item_fade = focused ? text_fade : (text_fade * 0.5f);
  const float bg_fade = focused ? (row_fade * pulse_alpha) : row_fade;

  StoreU32(base, flag_widget + kPickerWidgetStateOff, focused ? 0u : 1u);

  // 1. Row background box
  ctx.r1.u32 = sp;
  ctx.r3.u64 = flag_widget;
  ctx.r4.s64 = kLeftColX;
  ctx.r5.s64 = row_y;
  ctx.r6.u64 = layer;
  ctx.f1.f64 = static_cast<double>(bg_fade);
  ctx.f2.f64 = 1.0;
  ctx.f3.f64 = static_cast<double>(scale);
  ctx.lr = kHookLr;
  sub_82391248(ctx, base);

  // 2. "Flag" header text
  ctx.r1.u32 = sp;
  ctx.r3.u64 = flag_widget;
  ctx.r4.s64 = kLeftColX;
  ctx.r5.s64 = row_y;
  ctx.r6.u64 = layer;
  ctx.f1.f64 = static_cast<double>(text_fade);
  ctx.f2.f64 = static_cast<double>(scale);
  ctx.f3.f64 = static_cast<double>(scale);
  ctx.lr = kHookLr;
  sub_823913A8(ctx, base);

  // 3. Flag sprite carousel via sub_82394250 + sub_82392528
  ctx.r1.u32 = sp;
  ctx.r3.u64 = kPickerAddr;
  ctx.r4.s64 = 15;
  ctx.lr = kHookLr;
  sub_82394250(ctx, base);
  const int16_t flag_val = static_cast<int16_t>(ctx.r3.s16);

  ctx.r1.u32 = sp;
  ctx.r3.u64 = flag_widget;
  ctx.r4.s64 = flag_val;
  ctx.r5.s64 = kLeftColX;
  ctx.r6.s64 = row_y;
  ctx.r7.u64 = layer;
  ctx.r10.u64 = focused ? 1u : 0u;
  ctx.f1.f64 = static_cast<double>(item_fade);
  ctx.f2.f64 = static_cast<double>(scale);
  ctx.lr = kHookLr;
  sub_82392528(ctx, base);

  // 4. Country name description ("United States", etc.)
  ctx.r1.u32 = sp;
  ctx.r3.u64 = flag_widget;
  ctx.r4.s64 = flag_val;
  ctx.r5.s64 = kLeftColX;
  ctx.r6.s64 = row_y;
  ctx.r7.u64 = layer;
  ctx.f1.f64 = static_cast<double>(item_fade);
  ctx.f2.f64 = static_cast<double>(scale);
  ctx.lr = kHookLr;
  sub_823916A0(ctx, base);

  // 5. Left/Right side arrows when Flag is focused
  if (focused && show_arrows) {
    ctx.r1.u32 = sp;
    ctx.r3.u64 = flag_widget;
    ctx.r4.s64 = kLeftColX;
    ctx.r5.s64 = row_y;
    ctx.r6.u64 = 2u;
    ctx.r7.u64 = static_cast<uint64_t>(static_cast<uint16_t>(row_y));
    ctx.r8.u64 = 0u;
    ctx.f1.f64 = static_cast<double>(text_fade * pulse_alpha);
    ctx.lr = kHookLr;
    sub_82393188(ctx, base);
  }
}

// Draws row 16 ("Max Ping") in the right column (x = 930, matching Language above it) on the same
// row as Flag, either focused (bright + side arrows) or dim/unfocused.
void DrawRow16AtRight(PPCContext& ctx, uint8_t* base, uint32_t sp, int16_t row_y, bool focused, uint16_t value_ms,
                      float page_fade, float row_fade, float pulse_alpha, float focus_scale) {
  const uint32_t layer = focused ? 2u : 3u;
  const float scale = focused ? focus_scale : 1.0f;
  const float text_fade = row_fade * page_fade;
  const float item_fade = focused ? text_fade : (text_fade * 0.5f);
  const float bg_fade = focused ? (row_fade * pulse_alpha) : row_fade;

  const uint32_t template_widget = LoadU32(base, kPickerAddr + kPickerWidgetsOff + 15u * 4u);
  if (template_widget != 0u && doa4::sdk::IsGuestMapped(template_widget, kPickerWidgetBytes, false)) {
    const uint32_t copy_addr = sp + kWidgetCopyOffset;
    CopyGuest(base, copy_addr, base + template_widget, kPickerWidgetBytes);
    StoreFloat(base, copy_addr + kPickerWidgetScaleOff, 1.0f);
    StoreU32(base, copy_addr + kPickerWidgetStateOff, focused ? 0u : 1u);

    ctx.r1.u32 = sp;
    ctx.r3.u64 = copy_addr;
    ctx.r4.s64 = kRightColX;
    ctx.r5.s64 = row_y;
    ctx.r6.u64 = layer;
    ctx.f1.f64 = static_cast<double>(bg_fade);
    ctx.f2.f64 = 1.0;
    ctx.f3.f64 = static_cast<double>(scale);
    ctx.lr = kHookLr;
    sub_82391248(ctx, base);
  }

  const uint8_t label_alpha = static_cast<uint8_t>(std::lround(std::clamp(text_fade, 0.0f, 1.0f) * 255.0f));
  const uint8_t val_alpha = static_cast<uint8_t>(std::lround(std::clamp(item_fade, 0.0f, 1.0f) * 255.0f));
  const uint32_t label_color =
      (static_cast<uint32_t>(label_alpha) << 24) | (focused ? 0x00FFFFFFu : 0x00BBBBBBu);
  const uint32_t val_color = (static_cast<uint32_t>(val_alpha) << 24) | 0x00FFFFFFu;
  const uint8_t text_layer = focused ? 0u : 2u;

  DrawText(ctx, base, sp, LabelGuestPtr(), static_cast<float>(kRightColX), static_cast<float>(row_y - 26), 420.0f,
           focused ? 0.85f : 0.80f, label_color, text_layer);
  DrawText(ctx, base, sp, ValueLabelGuestPtr(value_ms), static_cast<float>(kRightColX), static_cast<float>(row_y + 14),
           360.0f, focused ? 1.0f : 0.92f, val_color, text_layer);

  if (focused) {
    const float arrow_fade = text_fade * pulse_alpha;
    DrawArrow(ctx, base, sp, static_cast<int16_t>(kRightColX - kSideArrowOffsetX), row_y, 1u,
              static_cast<uint32_t>(kPickerWidth), 3u, arrow_fade);
    DrawArrow(ctx, base, sp, static_cast<int16_t>(kRightColX + kSideArrowOffsetX), row_y, 1u,
              static_cast<uint32_t>(kPickerWidth), 2u, arrow_fade);
  }
}

// Draws row 17 ("Alpha-152") centered at x = 640 below the Flag / Max Ping pair.
void DrawRow17AtCenter(PPCContext& ctx, uint8_t* base, uint32_t sp, int16_t row_y, bool focused, bool alpha152_enabled,
                       float page_fade, float row_fade, float pulse_alpha, float focus_scale) {
  const uint32_t layer = focused ? 2u : 3u;
  const float scale = focused ? focus_scale : 1.0f;
  const float text_fade = row_fade * page_fade;
  const float item_fade = focused ? text_fade : (text_fade * 0.5f);
  const float bg_fade = focused ? (row_fade * pulse_alpha) : row_fade;

  const uint32_t template_widget = LoadU32(base, kPickerAddr + kPickerWidgetsOff + 15u * 4u);
  if (template_widget != 0u && doa4::sdk::IsGuestMapped(template_widget, kPickerWidgetBytes, false)) {
    const uint32_t copy_addr = sp + kWidgetCopyOffset;
    CopyGuest(base, copy_addr, base + template_widget, kPickerWidgetBytes);
    StoreFloat(base, copy_addr + kPickerWidgetScaleOff, 1.0f);
    StoreU32(base, copy_addr + kPickerWidgetStateOff, focused ? 0u : 1u);

    ctx.r1.u32 = sp;
    ctx.r3.u64 = copy_addr;
    ctx.r4.s64 = kRowCenterX;
    ctx.r5.s64 = row_y;
    ctx.r6.u64 = layer;
    ctx.f1.f64 = static_cast<double>(bg_fade);
    ctx.f2.f64 = 1.0;
    ctx.f3.f64 = static_cast<double>(scale);
    ctx.lr = kHookLr;
    sub_82391248(ctx, base);
  }

  const uint8_t label_alpha = static_cast<uint8_t>(std::lround(std::clamp(text_fade, 0.0f, 1.0f) * 255.0f));
  const uint8_t val_alpha = static_cast<uint8_t>(std::lround(std::clamp(item_fade, 0.0f, 1.0f) * 255.0f));
  const uint32_t label_color =
      (static_cast<uint32_t>(label_alpha) << 24) | (focused ? 0x00FFFFFFu : 0x00BBBBBBu);
  const uint32_t val_color = (static_cast<uint32_t>(val_alpha) << 24) | 0x00FFFFFFu;
  const uint8_t text_layer = focused ? 0u : 2u;

  DrawText(ctx, base, sp, AlphaLabelGuestPtr(), static_cast<float>(kRowCenterX), static_cast<float>(row_y - 26), 420.0f,
           focused ? 0.85f : 0.80f, label_color, text_layer);
  DrawText(ctx, base, sp, AlphaValueLabelGuestPtr(alpha152_enabled), static_cast<float>(kRowCenterX),
           static_cast<float>(row_y + 14), 360.0f, focused ? 1.0f : 0.92f, val_color, text_layer);

  if (focused) {
    const float arrow_fade = text_fade * pulse_alpha;
    DrawArrow(ctx, base, sp, static_cast<int16_t>(kRowCenterX - kSideArrowOffsetX), row_y, 1u,
              static_cast<uint32_t>(kPickerWidth), 3u, arrow_fade);
    DrawArrow(ctx, base, sp, static_cast<int16_t>(kRowCenterX + kSideArrowOffsetX), row_y, 1u,
              static_cast<uint32_t>(kPickerWidth), 2u, arrow_fade);
  }
}

}  // namespace

namespace doa4::rpo::max_ping_hooks {

bool OnCreateLobbyConfirmBegin(uint8_t* base) {
  if (!base || !live::Online()) return false;
  if (!doa4::sdk::IsGuestMapped(kCurrentMenuPageAddr, 4u, false)) return false;
  if (LoadU32(base, kCurrentMenuPageAddr) != kCreateLobbyPageAddr) return false;

  uint16_t ms = 0;
  bool alpha152 = false;
  {
    std::lock_guard<std::mutex> lock(g_menu_mu);
    if (g_menu.open()) {
      ms = g_menu.value_ms();
      alpha152 = g_menu.alpha152_enabled();
    } else {
      ms = SanitizeMaxPing(REXCVAR_GET(online_create_max_ping));
      alpha152 = false;
    }
  }
  live::SetCreateMaxPing(ms);
  live::SetCreateAlpha152(alpha152);
  return true;
}

void OnCreateLobbyConfirmEnd(bool accepted) {
  if (!accepted) return;
  uint16_t ms = 0;
  bool alpha152 = false;
  {
    std::lock_guard<std::mutex> lock(g_menu_mu);
    if (!g_menu.open()) {
      g_menu.Open(REXCVAR_GET(online_create_max_ping));
    }
    ms = g_menu.Confirm();
    alpha152 = g_menu.confirmed_alpha152();
  }
  live::SetCreateMaxPing(ms);
  live::SetCreateAlpha152(alpha152);
  g_alpha_notice_open.store(false, std::memory_order_relaxed);
  // Defer rex::cvar::SetFlagByName + SaveTomlKey to UiTick()'s SaveCreateMaxPingChoice() on the UI thread.
  g_pending_save_ms.store(static_cast<int32_t>(ms), std::memory_order_relaxed);
}

uint32_t MaybeSwapJoinRefusalDialog(PPCContext& ctx, uint8_t* base) {
  if (!base || !doa4::sdk::IsGuestMapped(kCurrentMenuPageAddr, 4u, false)) return 0u;
  const uint32_t cur_page = LoadU32(base, kCurrentMenuPageAddr);
  if (!ShouldSwapJoinRefusalDialog(live::Online(), static_cast<uint32_t>(ctx.lr), ctx.r3.u32, ctx.r4.u32, cur_page)) {
    return 0u;
  }
  const std::optional<JoinRefusal> refusal = live::TakeJoinRefusal();
  if (!refusal) return 0u;

  const std::vector<uint8_t> utf16 = FormatJoinRefusalUtf16Be(*refusal, kMaxDialogChars);
  if (utf16.empty() || utf16.size() > kRefusalBufBytes) return 0u;

  rex::kernel::GuestAddressSpace* mem = doa4::sdk::GuestSpace();
  if (!mem) return 0u;

  std::lock_guard<std::mutex> lock(g_refusal_buf_mu);
  if (g_refusal_guest_addr == 0u) {
    g_refusal_guest_addr = mem->SystemHeapAlloc(kRefusalBufBytes);
  }
  if (g_refusal_guest_addr == 0u) return 0u;

  uint8_t* host = mem->TranslateVirtual<uint8_t*>(g_refusal_guest_addr);
  if (!host) return 0u;
  DOA4_RB_ANNOUNCE(host, utf16.size());
  std::memcpy(host, utf16.data(), utf16.size());
  return g_refusal_guest_addr;
}

std::optional<uint16_t> TakePendingMaxPingSave() {
  const int32_t val = g_pending_save_ms.exchange(-1, std::memory_order_relaxed);
  if (val < 0) return std::nullopt;
  return SanitizeMaxPing(val);
}

bool TakePendingAlphaNoticeSave() {
  return g_pending_save_alpha_notice.exchange(false, std::memory_order_relaxed);
}

}  // namespace doa4::rpo::max_ping_hooks

// Quick Match's search is done: sub_824AAE80 shows the first result on the room page, whose confirm joins it. It stands
// in the method table of Quick Match's notice page 0x82E6FD40 only (slot 13; the custom search's page 0x82E745BC has
// sub_824AACA0 there), and sub_82447020 has dropped the hosts without a ping and sorted the rest by then.
REX_HOOK_RAW(sub_824AAE80) {
  const uint32_t mgr = doa4::rpo::live::Online() ? LoadU32(base, kMgrPtrAddr) : 0u;
  if (mgr != 0u && doa4::sdk::IsGuestMapped(mgr, kMgrSearchCountOff + 4u, true)) {
    const size_t bytes = std::min(LoadU32(base, mgr + kMgrSearchCountOff), 25u) * doa4::rpo::kSearchResultBytes;
    if (bytes > 0u) {
      const std::vector<uint8_t> kept = doa4::rpo::QuickMatchResults(
          {base + mgr + kMgrSearchResultsOff, bytes}, doa4::rpo::live::InvitedTo, doa4::rpo::live::RoomHasAlpha152);
      if (kept.size() < bytes) {
        if (!kept.empty()) {
          CopyGuest(base, mgr + kMgrSearchResultsOff, kept.data(), kept.size());
        }
        StoreU32(base, mgr + kMgrSearchCountOff, static_cast<uint32_t>(kept.size() / doa4::rpo::kSearchResultBytes));
        if (kept.empty()) {
          // Every Quick Match result was excluded (e.g. Alpha-152 only). Mirror sub_824AA968's count == 0
          // branch: close the searching dialog and transition via slot 14 (sub_824AAF18).
          const uint32_t host_csr = ctx.fpscr.GetCSR();
          const PPCContext saved = ctx;
          ctx.r3.u64 = 0u;
          ctx.lr = 0x824AA9C4u;
          sub_823B22A8(ctx, base);
          ctx = saved;
          ctx.fpscr.SetCSR(host_csr);
          sub_824AAF18(ctx, base);
          return;
        }
      }
    }
  }
  __imp__sub_824AAE80(ctx, base);
}

// Create Lobby enter (called only from sub_824ADA18 on UiRoomSettingsPage 0x82E6FDE4).
REX_HOOK_RAW(sub_824AC270) {
  if (doa4::rpo::live::Online() && ctx.r3.u32 == doa4::rpo::kCreateLobbyPageAddr) {
    OpenMenuFromCvar();
  }
  __imp__sub_824AC270(ctx, base);
}

// Create Lobby step/input (strictly gated on ctx.r3 == 0x82E6FDE4).
REX_HOOK_RAW(sub_824AC578) {
  if (!doa4::rpo::live::Online() || ctx.r3.u32 != doa4::rpo::kCreateLobbyPageAddr) {
    if (!doa4::rpo::live::Online()) {
      g_alpha_notice_open.store(false, std::memory_order_relaxed);
    }
    __imp__sub_824AC578(ctx, base);
    return;
  }
  if (LoadU32(base, kCurrentMenuPageAddr) != doa4::rpo::kCreateLobbyPageAddr ||
      LoadU8(base, doa4::rpo::kCreateLobbyPageAddr + kPageActiveFlagOff) == 0u ||
      LoadU32(base, kMenuTransitionAddr) != 0u || LoadU8(base, kSystemUiOpenAddr) != 0u) {
    if (LoadU32(base, kCurrentMenuPageAddr) != doa4::rpo::kCreateLobbyPageAddr ||
        LoadU32(base, kMenuTransitionAddr) != 0u) {
      g_alpha_notice_open.store(false, std::memory_order_relaxed);
    }
    __imp__sub_824AC578(ctx, base);
    return;
  }

  const uint32_t caller_sp = ctx.r1.u32;
  if (caller_sp < kMinSafeSp) {
    __imp__sub_824AC578(ctx, base);
    return;
  }

  // First-time Alpha-152 unranked notice modal is currently open: keep background ticking and wait for A/B dismissal.
  if (g_alpha_notice_open.load(std::memory_order_relaxed)) {
    const uint32_t pad_idx = ReadActivePadIndex(base);
    const uint32_t host_csr = ctx.fpscr.GetCSR();
    const PPCContext saved = ctx;
    const uint32_t sp = (caller_sp - kScratchBytes) & ~15u;
    ZeroGuest(base, sp, kScratchBytes);

    StoreU8(base, doa4::rpo::kCreateLobbyPageAddr + kPageActiveFlagOff, 0u);
    ctx.r1.u32 = sp;
    ctx.r3.u64 = doa4::rpo::kCreateLobbyPageAddr;
    ctx.lr = kStepHookLr;
    sub_824A7E50(ctx, base);
    if (LoadU32(base, kMenuTransitionAddr) == 0u) {
      StoreU8(base, doa4::rpo::kCreateLobbyPageAddr + kPageActiveFlagOff, 1u);
    }

    ctx.r1.u32 = sp;
    ctx.r3.u64 = 0u;
    ctx.lr = kStepHookLr;
    sub_825370A8(ctx, base);

    if (LoadU32(base, kMenuTransitionAddr) != 0u) {
      g_alpha_notice_open.store(false, std::memory_order_relaxed);
    } else {
      ctx.r1.u32 = sp;
      if (doa4::rpo::economy_hooks::PollButtonA(ctx, base)) {
        doa4::rpo::economy_hooks::CloseNativeModal(ctx, base);
        g_alpha_notice_open.store(false, std::memory_order_relaxed);
        g_alpha_notice_seen_local.store(true, std::memory_order_relaxed);
        g_pending_save_alpha_notice.store(true, std::memory_order_relaxed);
      } else if (PollPad(ctx, base, sp, pad_idx, sub_824A4748)) {
        doa4::rpo::economy_hooks::CloseNativeModal(ctx, base);
        PlaySfx(ctx, base, sp, kCancelSfxId);
        g_alpha_notice_open.store(false, std::memory_order_relaxed);
      }
      StoreU32(base, doa4::rpo::kCreateLobbyPageAddr + kPagePadTimerOff, 0u);
    }

    ctx = saved;
    ctx.fpscr.SetCSR(host_csr);
    return;
  }

  bool row_16_focused = false;
  bool row_17_focused = false;
  bool alpha152_enabled = false;
  {
    std::lock_guard<std::mutex> lock(g_menu_mu);
    if (!g_menu.open()) {
      const uint16_t initial = doa4::rpo::SanitizeMaxPing(REXCVAR_GET(online_create_max_ping));
      g_menu.Open(static_cast<int32_t>(initial));
      doa4::rpo::live::SetCreateMaxPing(initial);
      doa4::rpo::live::SetCreateAlpha152(false);
    }
    row_16_focused = g_menu.row_16_focused();
    row_17_focused = g_menu.row_17_focused();
    alpha152_enabled = g_menu.alpha152_enabled();
  }

  const uint8_t focused_row = LoadU8(base, doa4::rpo::kCreateLobbyPageAddr + kPageFocusedRowOff);
  const bool custom_focused = row_16_focused || row_17_focused;
  const bool plain_row = !custom_focused && focused_row != doa4::rpo::kCreateFlagRowIndex &&
                         focused_row != doa4::rpo::kCreateConfirmRowIndex;
  const bool notice_due = !custom_focused && alpha152_enabled && !AlphaNoticeAlreadySeen();
  if (plain_row && !notice_due) {
    __imp__sub_824AC578(ctx, base);
    return;
  }

  const uint32_t pad_idx = ReadActivePadIndex(base);

  const uint32_t host_csr = ctx.fpscr.GetCSR();
  const PPCContext saved = ctx;
  const uint32_t sp = (caller_sp - kScratchBytes) & ~15u;
  ZeroGuest(base, sp, kScratchBytes);

  // Pure read-only pad checks (never call sub_824A6388 here or native cues double-fire).
  bool up = false;
  bool down = false;
  bool left = false;
  bool right = false;
  bool confirm_a = false;
  bool cancel_b = false;
  // X ("Create session") creates the room from every native row, so the first-time notice watches it too.
  const bool create_x = notice_due && PollPad(ctx, base, sp, pad_idx, sub_824A46B8);
  if (plain_row && !create_x) {
    ctx = saved;
    ctx.fpscr.SetCSR(host_csr);
    __imp__sub_824AC578(ctx, base);
    return;
  }
  if (custom_focused) {
    up = PollPad(ctx, base, sp, pad_idx, sub_824A4628);
    down = PollPad(ctx, base, sp, pad_idx, sub_824A4670);
    left = PollPad(ctx, base, sp, pad_idx, sub_824A4598);
    right = PollPad(ctx, base, sp, pad_idx, sub_824A45E0);
    confirm_a = PollPad(ctx, base, sp, pad_idx, sub_824A4718);
    cancel_b = PollPad(ctx, base, sp, pad_idx, sub_824A4748);
  } else if (focused_row == doa4::rpo::kCreateConfirmRowIndex) {
    up = PollPad(ctx, base, sp, pad_idx, sub_824A4628);
    if (!up && notice_due) {
      confirm_a = PollPad(ctx, base, sp, pad_idx, sub_824A4718);
    }
  } else {
    down = PollPad(ctx, base, sp, pad_idx, sub_824A4670);
  }

  // First-time Alpha-152 host notice: intercept A on Create, or X, before the native confirm runs.
  if (create_x || (notice_due && focused_row == doa4::rpo::kCreateConfirmRowIndex && !up && confirm_a)) {
    StoreU8(base, doa4::rpo::kCreateLobbyPageAddr + kPageActiveFlagOff, 0u);
    ctx.r1.u32 = sp;
    ctx.r3.u64 = doa4::rpo::kCreateLobbyPageAddr;
    ctx.lr = kStepHookLr;
    sub_824A7E50(ctx, base);
    if (LoadU32(base, kMenuTransitionAddr) == 0u) {
      StoreU8(base, doa4::rpo::kCreateLobbyPageAddr + kPageActiveFlagOff, 1u);
    }

    ctx.r1.u32 = sp;
    ctx.r3.u64 = 0u;
    ctx.lr = kStepHookLr;
    sub_825370A8(ctx, base);

    if (LoadU32(base, kMenuTransitionAddr) == 0u) {
      ctx.r1.u32 = sp;
      doa4::rpo::economy_hooks::ShowNativeModal(ctx, base, doa4::rpo::kCreateAlpha152FirstTimeNotice);
      g_alpha_notice_open.store(true, std::memory_order_relaxed);
      StoreU32(base, doa4::rpo::kCreateLobbyPageAddr + kPagePadTimerOff, 0u);
    }

    ctx = saved;
    ctx.fpscr.SetCSR(host_csr);
    return;
  }

  doa4::rpo::CreateLobbyMaxPingStepResult step;
  {
    std::lock_guard<std::mutex> lock(g_menu_mu);
    step = g_menu.HandleInput(focused_row, up, down, left, right, confirm_a, cancel_b);
  }

  if (!step.handled) {
    ctx = saved;
    ctx.fpscr.SetCSR(host_csr);
    __imp__sub_824AC578(ctx, base);
    return;
  }

  // Mirror sub_824AC578 preamble: run sub_824A7E50(page) + sub_825370A8(0), skip sub_824ACA18.
  // Temporarily clear inputEnabled (+0x10) so sub_824A7E50 does not run sub_824A6288 (which would
  // move focusedItem, overwrite the help bar, and double-play SFX 9).
  StoreU8(base, doa4::rpo::kCreateLobbyPageAddr + kPageActiveFlagOff, 0u);
  ctx.r1.u32 = sp;
  ctx.r3.u64 = doa4::rpo::kCreateLobbyPageAddr;
  ctx.lr = kStepHookLr;
  sub_824A7E50(ctx, base);
  if (LoadU32(base, kMenuTransitionAddr) == 0u) {
    StoreU8(base, doa4::rpo::kCreateLobbyPageAddr + kPageActiveFlagOff, 1u);
  }

  ctx.r1.u32 = sp;
  ctx.r3.u64 = 0u;
  ctx.lr = kStepHookLr;
  sub_825370A8(ctx, base);

  if (LoadU32(base, kMenuTransitionAddr) == 0u) {
    if (step.entered_row_16) {
      SetPickerWindow(base, kPickerFlagScrollY, kPickerTopIdxBottom, kPickerBotIdxBottom);
      ShowCustomHelpBar(ctx, base, sp, HelpGuestPtr());
    } else if (step.entered_row_17) {
      SetPickerWindow(base, kPickerAlphaScrollY, kPickerTopIdxBottom, kPickerBotIdxBottom);
      ShowCustomHelpBar(ctx, base, sp, AlphaHelpGuestPtr());
    } else if (step.exited_to_flag) {
      StoreU32(base, doa4::rpo::kCreateLobbyPageAddr + kPageFocusedPtrOff, kFlagItemAddr);
      StoreU8(base, doa4::rpo::kCreateLobbyPageAddr + kPageFocusedRowOff,
              static_cast<uint8_t>(doa4::rpo::kCreateFlagRowIndex));
      SetPickerWindow(base, kPickerFlagScrollY, kPickerTopIdxBottom, kPickerBotIdxBottom);
      RestoreNativeItemHelpBar(ctx, base, sp, kFlagItemAddr);
    } else if (step.exited_to_create) {
      StoreU32(base, doa4::rpo::kCreateLobbyPageAddr + kPageFocusedPtrOff, kCreateItemAddr);
      StoreU8(base, doa4::rpo::kCreateLobbyPageAddr + kPageFocusedRowOff,
              static_cast<uint8_t>(doa4::rpo::kCreateConfirmRowIndex));
      SetPickerWindow(base, kPickerTopScrollY, 0, 4);
      RestoreNativeItemHelpBar(ctx, base, sp, kCreateItemAddr);
    } else if (step.cancelled) {
      doa4::rpo::live::SetCreateAlpha152(false);
      PlaySfx(ctx, base, sp, kCancelSfxId);
      ctx.r1.u32 = sp;
      ctx.r3.u64 = doa4::rpo::kCreateLobbyPageAddr;
      ctx.lr = kStepHookLr;
      sub_824A6218(ctx, base);
    }

    if (step.alpha152_changed) {
      doa4::rpo::live::SetCreateAlpha152(step.alpha152_enabled);
    }

    if (step.sfx_id != 0u) {
      PlaySfx(ctx, base, sp, step.sfx_id);
    }
    StoreU32(base, doa4::rpo::kCreateLobbyPageAddr + kPagePadTimerOff, 0u);
  } else {
    std::lock_guard<std::mutex> lock(g_menu_mu);
    g_menu.Cancel();
    doa4::rpo::live::SetCreateAlpha152(false);
  }

  ctx = saved;
  ctx.fpscr.SetCSR(host_csr);
}

// Create Lobby option picker draw (strictly gated on active page == 0x82E6FDE4).
// Renders rows 0..14 natively, places row 15 ("Flag") in the left column (x = 350) and
// row 16 ("Max Ping") in the right column (x = 930) side-by-side, and appends row 17 ("Alpha-152")
// centered below them at x = 640.
REX_HOOK_RAW(sub_8238BB00) {
  if (!doa4::rpo::live::Online() || LoadU32(base, kCurrentMenuPageAddr) != doa4::rpo::kCreateLobbyPageAddr) {
    __imp__sub_8238BB00(ctx, base);
    return;
  }

  const uint32_t caller_sp = ctx.r1.u32;
  if (caller_sp < kMinSafeSp) {
    __imp__sub_8238BB00(ctx, base);
    return;
  }

  bool row16_focused = false;
  bool row17_focused = false;
  uint16_t value_ms = 0;
  bool alpha152_enabled = false;
  {
    std::lock_guard<std::mutex> lock(g_menu_mu);
    row16_focused = g_menu.open() && g_menu.row_16_focused();
    row17_focused = g_menu.open() && g_menu.row_17_focused();
    value_ms = g_menu.value_ms();
    alpha152_enabled = g_menu.alpha152_enabled();
  }

  const uint32_t fade_obj = ctx.r3.u32;
  const float raw_fade = (fade_obj != 0u && doa4::sdk::IsGuestMapped(fade_obj + 16u, 4u, false))
                             ? LoadFloat(base, fade_obj + 16u)
                             : 1.0f;
  const float fade = std::isfinite(raw_fade) ? std::clamp(raw_fade, 0.0f, 1.0f) : 0.0f;
  const uint8_t native_row = LoadU8(base, doa4::rpo::kCreateLobbyPageAddr + kPageFocusedRowOff);
  const bool bottom_group_focused =
      row16_focused || row17_focused || (native_row == static_cast<uint8_t>(doa4::rpo::kCreateFlagRowIndex));

  const uint32_t orig_w = LoadU32(base, kCanvasVirtWAddr);
  const uint32_t orig_h = LoadU32(base, kCanvasVirtHAddr);
  const uint32_t host_csr = ctx.fpscr.GetCSR();
  const PPCContext saved = ctx;
  const uint32_t sp = (caller_sp - kScratchBytes) & ~15u;
  ZeroGuest(base, sp, kScratchBytes);

  // Step scroll easing and cursor pulse natively (using row 15 when row 16 or 17 is focused).
  const uint32_t step_row =
      (row16_focused || row17_focused) ? doa4::rpo::kCreateFlagRowIndex : static_cast<uint32_t>(native_row);
  ctx.r1.u32 = sp;
  ctx.r3.u64 = kPickerAddr;
  ctx.r4.u64 = step_row;
  ctx.lr = kHookLr;
  sub_82394808(ctx, base);

  // Keep row 17 scrolled into the bottom slot (y = 494) while focused.
  if (row17_focused) {
    SetPickerWindow(base, kPickerAlphaScrollY, kPickerTopIdxBottom, kPickerBotIdxBottom);
  }

  StoreFloat(base, kUiScaleXAddr, 1.0f);
  StoreFloat(base, kUiScaleYAddr, 1.0f);
  SetVirtualCanvas(ctx, base, sp, kVirtualWidth, kVirtualHeight);

  // Capture live picker parameters after sub_82394808 and before sub_823949E8 clears show_arrows.
  const int16_t orig_count = LoadS16(base, kPickerAddr + kPickerCountOff);
  const int16_t row_h = LoadS16(base, kPickerAddr + kPickerRowHeightOff);
  const int16_t scroll_y = LoadS16(base, kPickerAddr + kPickerScrollYOff);
  const int16_t top_idx = LoadS16(base, kPickerAddr + kPickerTopIdxOff);
  const int16_t bot_idx = LoadS16(base, kPickerAddr + kPickerBotIdxOff);
  const bool show_arrows = LoadU8(base, kPickerAddr + kPickerShowArrowsOff) != 0u;
  const float raw_pulse = LoadFloat(base, kPickerAddr + kPickerPulseOff);
  const float pulse_alpha = std::isfinite(raw_pulse) ? std::clamp(raw_pulse, 0.0f, 1.0f) : 1.0f;
  const float raw_focus_scale = LoadFloat(base, kPickerAddr + kPickerFocusScaleOff);
  const float focus_scale =
      (std::isfinite(raw_focus_scale) && raw_focus_scale > 0.5f && raw_focus_scale < 2.0f) ? raw_focus_scale : 1.1f;

  // Render rows 0..14 natively without drawing row 15 centered at x = 640.
  const int16_t clipped_count = (orig_count > 15) ? int16_t{15} : orig_count;
  StoreS16(base, kPickerAddr + kPickerCountOff, clipped_count);

  ctx.r1.u32 = sp;
  ctx.r3.u64 = kPickerAddr;
  ctx.r4.u64 = bottom_group_focused ? 0u : static_cast<uint64_t>(native_row);
  ctx.r5.u64 = fade_obj;
  ctx.lr = kHookLr;
  sub_823949E8(ctx, base);

  StoreS16(base, kPickerAddr + kPickerCountOff, orig_count);

  if (fade > 0.01f && orig_count >= 16) {
    const int16_t row15_y = static_cast<int16_t>((row_h / 2) + 8 * row_h + scroll_y + 4);
    const int16_t row17_y = static_cast<int16_t>(row15_y + row_h);
    const float row15_fade = QueryRowFade(ctx, base, sp, row15_y);
    const float row17_fade = QueryRowFade(ctx, base, sp, row17_y);

    if (row15_fade * fade > 0.01f) {
      const bool flag_focused =
          !row16_focused && !row17_focused && (native_row == static_cast<uint8_t>(doa4::rpo::kCreateFlagRowIndex));
      DrawFlagRowAtLeft(ctx, base, sp, row15_y, flag_focused, fade, row15_fade, pulse_alpha, focus_scale, show_arrows);
      DrawRow16AtRight(ctx, base, sp, row15_y, row16_focused, value_ms, fade, row15_fade, pulse_alpha, focus_scale);
    }

    if (row17_fade * fade > 0.01f) {
      DrawRow17AtCenter(ctx, base, sp, row17_y, row17_focused, alpha152_enabled, fade, row17_fade, pulse_alpha,
                        focus_scale);
    }

    // When any bottom-group item (Flag, Max Ping, or Alpha-152) is focused, sub_823949E8 received
    // param_2 = 0 (off-screen) so its Up scroll arrow had fade = 0; draw the Up arrow manually.
    if (bottom_group_focused && top_idx > 0) {
      const float up_fade = (row17_focused ? row17_fade : row15_fade) * fade;
      if (up_fade > 0.01f) {
        DrawArrow(ctx, base, sp, kRowCenterX, kUpArrowY, 2u, 16u, 0u, up_fade * pulse_alpha);
      }
    }
    // Draw Down scroll arrow whenever row 15/16 or row 17 still lies below the viewport bottom (580).
    if (bottom_group_focused && !row17_focused && row17_y > 580 && row15_fade * fade > 0.01f) {
      DrawArrow(ctx, base, sp, kRowCenterX, kDownArrowY, 2u, 16u, 1u, row15_fade * fade * pulse_alpha);
    }
    if (!bottom_group_focused && bot_idx >= 14 && (row15_y > 580 || row17_y > 580)) {
      DrawArrow(ctx, base, sp, kRowCenterX, kDownArrowY, 2u, 16u, 1u, fade * pulse_alpha);
    }
  }

  if (orig_w != 0u && orig_h != 0u) {
    SetVirtualCanvas(ctx, base, sp, orig_w, orig_h);
  }
  StoreFloat(base, kUiScaleXAddr, 0.5f);
  StoreFloat(base, kUiScaleYAddr, 0.5f);

  ctx = saved;
  ctx.r3.u64 = 1u;
  ctx.fpscr.SetCSR(host_csr);
}
