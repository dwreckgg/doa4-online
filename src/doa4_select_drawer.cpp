// The costume list drawer sub_82528190, copied so that a lobby draws the list as a 13-row window (costume limit plan
// Task 13; the window rule and the row layout: doa4_select_window.h).
//
// CopyOf_sub_82528190 below is the generated body (generated/default/dead_or_alive_4_recomp.19.cpp, DEFINE_REX_FUNC of
// the same name) copied verbatim, tabs and PowerPC comments included, with three lines changed, each ending with the
// marker comment window:
//  - the loop's start (`mr r31,r10`, i = 0) becomes the window's first costume (Begin: select_window::First of the
//    cursor at the select struct's +44, the count in r25 and the first drawn last frame for this player);
//  - the loop's end (`cmpw cr6,r31,r25`) compares with the window's end (select_window::End) instead of the count;
//  - the draw (`bl 0x823bb470`) becomes DrawRow, which draws the row's sprites through sub_823BB470, so through the app
//    hook on it, as the generated body does.
// Everything else runs as the game wrote it: the count from the count copy, the x per layout, y = 131 + 25 per drawn
// row (r26 starts at 131 for the first drawn row), the highlight (alpha 255 and scale 1.0 when the costume is the
// cursor's, struct +44, else 127 and 0.8), the stores into the draw struct and the position block. tests/tools/
// test_code_copies.py compares the copy with the generated body; after a regeneration that changes the body, copy it
// again and re-apply the three lines.
//
// DrawRow, per drawn row (ruling C112): with the lobby table (kButtonDigits, kBlankCell) it draws the row's sprites
// (select_window::PlaceRow: the button record 204 alone without the digit art; with it, Task 14 fix 1, the parts that
// tile the label showing costume + 1, up to 11) at the row's anchor and scale, one call
// each, writing the position block's x and y and the draw struct's id before each and putting x, y and the id back
// after; the scale and alpha the copy stored stay. Without it (kGameIds) it draws the id the copy stored (0x6007B +
// costume) while that record is inside sheet 6's own table (select_window::GameId), else nothing for that row.
//
// previous_first is kept per player in g_previous[player byte] (the select struct's +8, the count copy's row); a byte
// outside 0..kCountCopyPlayers-1 uses 0 and stores nothing. The drawer runs as a draw callback of the game's frame (one
// call per player per frame, the four players one after another); each element is one relaxed atomic, read once and
// written once per call: a stale value can only give another valid window (First pulls any previous_first back inside
// the count), so no lock and no ordering are needed (task report, C115).
//
// The DOA2U second list (DOA2U phase 2 plan Task 8, rulings Q8.1 / Q8.5): while the player of this select struct has a
// list open (doa2u_select::LivePlayers()[PlayerIndex(struct)].open, the cursor costume an outfit of R > 1 rows), Begin
// takes the list's rows 0 .. R - 1 (select_window::ListWindow), so the loop's index is the list's row and each row is
// drawn as costume r is (route 2: "COS. r+1", or the game's id r under kGameIds). The list keeps its own previous_first
// (g_list_previous, same atomics rule), and g_previous is neither read nor written while it is open, so after B the
// costume rows are where they were. The copy's highlight compares with the costume cursor (struct +44), so for list rows
// DrawRow writes the scale (+24 / +28: 1.0 / 0.8, the floats at 0x8204FE70 / 0x82050424) and the alpha byte (+32: 255 /
// 127) of the draw struct itself from ListWindow's highlight row, before any sub_823BB470 call. The copy's lines stay
// as they were. Player is read here on the drawer's thread, which C115 argues is the guest main thread, the hooks'
// ("main thread only", doa4_doa2u_select.h). Not covered by a host test (no runner builds this file): ListWindow and
// RowSprites are (tests/host/select_window_host_test.cpp).

#include <xmmintrin.h>

#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string_view>

#include <rex/ppc/hook.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>

#include "doa4_acc_overlay.h"
#include "doa4_acc_select.h"
#include "doa4_costume_filter.h"
#include "doa4_costumes.h"
#include "doa4_doa2u_select.h"
#include "doa4_guest.h"
#include "doa4_random_costume_slot.h"
#include "doa4_select_window.h"
#include "doa4_suits_hooks.h"
#include "doa4_suits_labels.h"
#include "doa4_ultrawide.h"
#include "net/np_session.h"
#include "generated/default/dead_or_alive_4_funcs.h"

extern "C" bool doa4_costume_filter_slot_allowed(const uint8_t* base, int player);
extern "C" bool doa4_costume_filter_random_blocked(PPCContext& ctx, uint8_t* base, uint32_t select_struct, int player,
                                                   int character);
extern "C" uint32_t doa4_taken_mirror_rows(const uint8_t* base, uint32_t select_struct, int character, int costume,
                                           int underwear, int rows);

namespace {
namespace sw = doa4::select_window;
namespace sel = doa4::doa2u_select;
namespace cf = doa4::costume_filter;
namespace acc_sel = doa4::acc_select;
namespace acc_ov = doa4::acc_overlay;

constexpr uint32_t kPosition = 0x8309A2A8;  // the position block: +0 x, +4 y, +24 / +28 its scale (r30 of the body)
constexpr uint32_t kScaleOn = 0x8204FE70;   // 1.0: the highlighted row's scale (f31 of the body)
constexpr uint32_t kScaleOff = 0x82050424;  // 0.8: every other row's (f30 of the body)

std::array<std::atomic<uint32_t>, doa4::costumes::kCountCopyPlayers> g_previous{};
std::array<std::atomic<uint32_t>, doa4::costumes::kCountCopyPlayers> g_list_previous{};
std::array<std::atomic<uint32_t>, doa4::costumes::kCountCopyPlayers> g_filter_previous{};

struct Window {
  sw::Mode mode = sw::Mode::kGameIds;
  const doa4::labels::DigitInk* ink = nullptr;
  uint32_t first = 0, end = 0;
  uint32_t count = 0;      // full costume list count (r25) for IsRandomRow
  bool random_slot = false;
  bool random_blocked = false;      // 1-costume list whose sole costume is already confirmed by opponent
  bool list = false;                // the rows are the DOA2U second list's
  bool override_highlight = false;  // filtered costume list: highlight uses window.highlight
  uint32_t highlight = 0;           // with `list` or `override_highlight`: the row drawn at alpha 255 / scale 1.0
  uint32_t taken_rows = 0;          // with `list`: bit r set when row r is already committed (mirror_variants)
  bool acc_open = false;            // Level 3 DOAX2 accessory picker is active for this slot
  int acc_player = -1;
  uint32_t acc_seen_mask = 0;
  acc_ov::PlayerPanel acc_panel{};
};

// The rows of the open DOA2U list of select struct `select` (R > 1), or 0 when none is open.
uint32_t OpenListRows(uint8_t* base, uint32_t select, uint32_t& cursor, uint32_t& taken_rows) {
  taken_rows = 0;
  const int index = sel::PlayerIndex(select);
  if (index < 0) return 0;
  const sel::Player& p = sel::LivePlayers()[size_t(index)];
  if (!p.open) return 0;
  const uint32_t character = rex::memory::load<uint8_t>(base + select + sel::kCharacterOffset);
  const doa4::GuestBytes guest{[base](uint32_t address) { return base[address]; }, {}};
  const std::optional<sel::Dims> dims = sel::DimsForPlayer(guest, index, int(character), p.costume);
  if (!dims || dims->rows <= 1) return 0;
  if (dims->mirror_variants) {
    taken_rows = doa4_taken_mirror_rows(base, select, int(character), p.costume, dims->underwear, dims->rows);
  }
  cursor = uint32_t(p.cursor);
  return uint32_t(dims->rows);
}

float LoadFloat(uint8_t* base, uint32_t address) {
  const uint32_t bits = rex::memory::load_and_swap<uint32_t>(base + address);
  float value;
  std::memcpy(&value, &bits, sizeof value);
  return value;
}

void StoreFloat(uint8_t* base, uint32_t address, float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, sizeof bits);
  rex::memory::store_and_swap<uint32_t>(base + address, bits);
}

void PublishLiveBadge(PPCContext& __restrict ctx, uint8_t* base, uint32_t select, int player_idx, bool visible,
                      cf::Category cat) {
  if (player_idx < 0 || player_idx >= cf::kPlayers) return;
  if (!visible) {
    cf::HideOverlayBadge(player_idx);
    return;
  }
  const PPCContext saved = ctx;
  const unsigned csr = _mm_getcsr();
  ctx.r3.u64 = select;
  sub_825261B8(ctx, base);
  const uint32_t panel = ctx.r3.u32;
  ctx = saved;
  _mm_setcsr(csr);
  if (panel >= 4u) {
    cf::HideOverlayBadge(player_idx);
    return;
  }

  constexpr uint32_t kPanelRectsBase = 0x82E762CCu;  // 0x82E762B0 + 28, stride 36
  constexpr uint32_t kPanelStride = 36u;
  const uint32_t rect_addr = kPanelRectsBase + panel * kPanelStride;
  float rx = LoadFloat(base, rect_addr + 0u);
  const float ry = LoadFloat(base, rect_addr + 4u);
  float rw = LoadFloat(base, rect_addr + 8u);
  const float rh = LoadFloat(base, rect_addr + 12u);

  float uw_scale = 1.0f;
  if (doa4::ultrawide::Active()) {
    const doa4::ultrawide::Constants& uw = doa4::ultrawide::Values();
    uw_scale = std::bit_cast<float>(uw.scale);
    const float one_minus = std::bit_cast<float>(uw.one_minus);
    const float half_x = LoadFloat(base, 0x8357C188u);
    rx = rx * uw_scale + half_x * one_minus;
    rw = rw * uw_scale;
  }

  // Exact D3DVIEWPORT9 framebuffer transform from sub_8252AD08.
  const float a = LoadFloat(base, 0x82172830u);
  const float b = LoadFloat(base, 0x821B7318u);
  const float c = LoadFloat(base, 0x8205045Cu);
  const float vx = (rx * a + b) * c;
  const float vy = (ry * a + b) * c;
  const float vw = (rw * a + b) * c;
  const float vh = (rh * a + b) * c;

  const uint32_t raw_fb_w = rex::memory::load_and_swap<uint32_t>(base + 0x8357D0D0u);
  const uint32_t raw_fb_h = rex::memory::load_and_swap<uint32_t>(base + 0x8357D0D4u);
  const float fb_w = raw_fb_w > 0u ? float(raw_fb_w) : 1280.0f;
  const float fb_h = raw_fb_h > 0u ? float(raw_fb_h) : 720.0f;

  const float raw_fade = LoadFloat(base, ctx.r31.u32 + 16u);
  const float fade_alpha = raw_fade > 0.0f ? (raw_fade < 1.0f ? raw_fade : 1.0f) : 0.0f;

  using namespace std::chrono;
  cf::OverlayBadge badge{};
  badge.visible = true;
  badge.category = cat;
  badge.vx = vx;
  badge.vy = vy;
  badge.vw = vw;
  badge.vh = vh;
  badge.fb_w = fb_w;
  badge.fb_h = fb_h;
  badge.uw_scale = uw_scale;
  badge.fade_alpha = fade_alpha;
  badge.updated_ms = duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
  cf::PublishOverlayBadge(player_idx, badge);
}

// The window's first costume, at the loop's start: the select struct is r24, the count r25 (both set by then).
uint32_t Begin(PPCContext& __restrict ctx, uint8_t* base, Window& window) {
  const uint32_t select = ctx.r24.u32;
  const uint32_t player = rex::memory::load<uint8_t>(base + select + 8);
  const uint32_t cursor = rex::memory::load_and_swap<uint32_t>(base + select + 44);
  const uint32_t count = ctx.r25.u32;
  const bool known = player < g_previous.size();
  const bool random_slot = doa4::suits::SelectWindowRandomSlot();
  uint32_t list_cursor = 0;
  uint32_t taken_rows = 0;
  const uint32_t rows = OpenListRows(base, select, list_cursor, taken_rows);
  const bool open = rows > 0;

  const int player_idx = sel::PlayerIndex(select);
  if (player_idx >= 0) {
    const acc_sel::AccPlayerState& acc_st = acc_sel::LivePlayers()[size_t(player_idx)];
    const bool in_state2 = rex::memory::load_and_swap<uint32_t>(base + select + 0u) == 2u;
    if (acc_st.open && in_state2) {
      cf::HideOverlayBadge(player_idx);
      const float raw_fade = LoadFloat(base, ctx.r31.u32 + 16u);
      const float fade_alpha = raw_fade > 0.0f ? (raw_fade < 1.0f ? raw_fade : 1.0f) : 0.0f;
      const float uw_scale = doa4::ultrawide::Active()
                                 ? std::bit_cast<float>(doa4::ultrawide::Values().scale)
                                 : 1.0f;
      const float pos_sx = LoadFloat(base, kPosition + 24);
      const float pos_sy = LoadFloat(base, kPosition + 28);
      const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch())
                                 .count();
      window.first = 0u;
      window.end = 3u;
      window.count = count;
      window.random_slot = false;
      window.list = false;
      window.override_highlight = false;
      window.highlight = 0u;
      window.taken_rows = 0u;
      window.acc_open = true;
      window.acc_player = player_idx;
      window.acc_seen_mask = 0u;
      window.acc_panel = acc_ov::BuildPlayerPanel(
          acc_st, /*x=*/0.0f, now_ms, fade_alpha,
          pos_sx > 0.0f ? pos_sx : 1.0f,
          pos_sy > 0.0f ? pos_sy : 1.0f,
          uw_scale);
      return window.first;
    }
    acc_ov::ClearPanel(player_idx);
  }
  window.acc_open = false;
  window.acc_player = -1;
  window.acc_seen_mask = 0u;
  const uint32_t character = rex::memory::load<uint8_t>(base + select + sel::kCharacterOffset);
  const uint32_t actual_count =
      random_slot ? doa4::random_costume_slot::ActualCountFromList(count) : count;
  const bool can_filter = player_idx >= 0 && !open && cf::AnyFilteredCharacters() &&
                          character < doa4::costumes::kCharCount &&
                          doa4_costume_filter_slot_allowed(base, player_idx) &&
                          cf::LiveCatalog().HasMultipleCategories(int(character), actual_count);
  const bool random_blocked = random_slot && !open && player_idx >= 0 && character < doa4::costumes::kCharCount &&
                              doa4_costume_filter_random_blocked(ctx, base, select, player_idx, int(character));
  if (can_filter) {
    cf::SyncCharacter(cf::LivePlayers(), player_idx, int(character));
    const cf::Category cat = cf::LivePlayers()[size_t(player_idx)].category;
    const bool in_state2 = rex::memory::load_and_swap<uint32_t>(base + select + 0u) == 2u;
    PublishLiveBadge(ctx, base, select, player_idx, in_state2, cat);
    if (cat != cf::Category::kAll) {
      const uint32_t filtered_count =
          cf::LiveCatalog().FilteredListCount(int(character), actual_count, cat, random_slot);
      const uint32_t filtered_cursor =
          cf::LiveCatalog().RealToFilteredRow(int(character), actual_count, count, cat, random_slot, cursor);
      const uint32_t prev_f = known ? g_filter_previous[player].load(std::memory_order_relaxed) : 0u;
      const sw::ListView view = sw::ListWindow(false, 0, 0, 0, filtered_cursor, filtered_count, prev_f);
      window.first = view.first;
      window.end = view.end;
      window.count = filtered_count;
      window.random_slot = random_slot;
      window.random_blocked = random_blocked;
      window.list = false;
      window.override_highlight = true;
      window.highlight = view.highlight;
      if (known) g_filter_previous[player].store(view.costume_previous, std::memory_order_relaxed);
      return window.first;
    }
  } else if (player_idx >= 0) {
    cf::HideOverlayBadge(player_idx);
  }

  // Only the previous_first of the rows drawn is read and stored (ListWindow keeps the other one as it was).
  const uint32_t previous = (known && !open) ? g_previous[player].load(std::memory_order_relaxed) : 0;
  const uint32_t list_previous = (known && open) ? g_list_previous[player].load(std::memory_order_relaxed) : 0;
  const sw::ListView view = sw::ListWindow(open, list_cursor, rows, list_previous, cursor, count, previous);
  window.first = view.first;
  window.end = view.end;
  window.count = count;
  window.random_slot = random_slot;
  window.random_blocked = random_blocked;
  window.list = view.row_is_list;
  window.override_highlight = false;
  window.highlight = view.highlight;
  window.taken_rows = open ? taken_rows : 0u;
  if (known && open) g_list_previous[player].store(view.list_previous, std::memory_order_relaxed);
  if (known && !open) g_previous[player].store(view.costume_previous, std::memory_order_relaxed);
  return window.first;
}

// Draws a text-less 103x32 button plate for the RANDOM row without touching "COS." pixels or overlapping sprites at
// alpha 127: under kButtonDigits, tiles kTopRecord (rows 0..4), buffered width-33 plate filler (rows 5..19, columns
// 59..91), and kBottomRecord (rows 20..31) stretched horizontally across the 90px body (cols 3..92) + kRightRecord (10px shadow).
void DrawRandomPlate(PPCContext& __restrict ctx, uint8_t* base, uint32_t draw, float x, float y, float pos_sx,
                     float pos_sy, float row_scale, sw::Mode mode) {
  if (mode == sw::Mode::kGameIds) return;
  const uint32_t id = rex::memory::load_and_swap<uint32_t>(base + draw + 4);
  const float saved_dx = LoadFloat(base, draw + 24);
  const float saved_dy = LoadFloat(base, draw + 28);
  const uint64_t lr = ctx.lr;
  constexpr uint32_t kSheet = doa4::labels::kSheet << 16;
  const float sx = row_scale * pos_sx;
  const float sy = row_scale * pos_sy;

  if (mode == sw::Mode::kBlankCell) {
    const sw::Row row = sw::PlaceRow(0, x, y, sx, sy, nullptr);
    for (uint32_t k = 0; k < row.count; ++k) {
      StoreFloat(base, kPosition + 0, row.sprites[k].x);
      StoreFloat(base, kPosition + 4, row.sprites[k].y);
      rex::memory::store_and_swap<uint32_t>(base + draw + 4, row.sprites[k].id);
      ctx.r3.u64 = draw;
      ctx.lr = lr;
      sub_823BB470(ctx, base);
    }
  } else {
    constexpr float kLeftMargin = 3.0f;                               // cols 0..2 are transparent left margin on COS. 1..7
    constexpr float kRightCol = float(doa4::labels::kBandLast + 1);   // col 93: start of 10px right bevel + shadow
    constexpr float kBodyWidth = kRightCol - kLeftMargin;             // 90px (cols 3..92, aligned flush with COS. 1..7)
    constexpr float kTopBotWidth = float(doa4::labels::kBandWidth);   // 35px (cols 58..92)
    constexpr int kMidFillerWidth = doa4::labels::kBandWidth - 2;     // 33px (cols 59..91, buffered from '.' & shadow)
    constexpr uint32_t kMidFillerRecord = doa4::labels::kFirstFillerRecord + uint32_t(kMidFillerWidth - 1);
    constexpr float kHalfH = float(doa4::labels::kLabelHeight) * 0.5f;  // 16.0f
    const float body_x = x + sx * kLeftMargin;
    struct PlatePart {
      uint32_t record;
      float px;
      float py;
      float scale_x;
    };
    const std::array<PlatePart, 4> parts = {{
        {doa4::labels::kTopRecord, body_x, y + sy * (0.0f + float(doa4::labels::kDigitY) * 0.5f - kHalfH),
         row_scale * (kBodyWidth / kTopBotWidth)},
        {kMidFillerRecord, body_x,
         y + sy * (float(doa4::labels::kDigitY) + float(doa4::labels::kBottomRow - doa4::labels::kDigitY) * 0.5f -
                   kHalfH),
         row_scale * (kBodyWidth / float(kMidFillerWidth))},
        {doa4::labels::kBottomRecord, body_x,
         y + sy * (float(doa4::labels::kBottomRow) +
                   float(doa4::labels::kLabelHeight - doa4::labels::kBottomRow) * 0.5f - kHalfH),
         row_scale * (kBodyWidth / kTopBotWidth)},
        {doa4::labels::kRightRecord, x + sx * kRightCol, y, row_scale},
    }};
    for (const PlatePart& p : parts) {
      StoreFloat(base, kPosition + 0, p.px);
      StoreFloat(base, kPosition + 4, p.py);
      StoreFloat(base, draw + 24, p.scale_x);
      StoreFloat(base, draw + 28, row_scale);
      rex::memory::store_and_swap<uint32_t>(base + draw + 4, kSheet | p.record);
      ctx.r3.u64 = draw;
      ctx.lr = lr;
      sub_823BB470(ctx, base);
    }
  }
  StoreFloat(base, kPosition + 0, x);
  StoreFloat(base, kPosition + 4, y);
  StoreFloat(base, draw + 24, saved_dx);
  StoreFloat(base, draw + 28, saved_dy);
  rex::memory::store_and_swap<uint32_t>(base + draw + 4, id);
}

// Draws centered UTF-16BE "RANDOM" text on top of the RANDOM row plate via sub_823BB568 on the same layer as
// sub_82528190 (strict FIFO within the layer puts the text cleanly in front of the plate just enqueued above).
void DrawRandomText(PPCContext& __restrict ctx, uint8_t* base, uint32_t draw, const sw::RandomTextAnchor& anchor,
                    float max_width) {
  constexpr std::string_view kText = "RANDOM";
  const auto clamp01 = [](float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; };
  const float fade_a = clamp01(LoadFloat(base, kPosition + 20));
  const float tint = clamp01(LoadFloat(base, kPosition + 16));
  // COS. 1..7 ink is dark charcoal (~RGB 36,36,36) on the bright white/translucent plate. When unfocused (alpha 127),
  // boost text alpha slightly so compositing over the translucent plate matches the baked-in contrast of COS. 2..7.
  // Blocked/dimmed rows (alpha < 100) keep their low alpha so both plate and text look clearly disabled.
  const float text_a = anchor.alpha == 0u
                           ? 0.0f
                           : (anchor.alpha < 100u ? float(anchor.alpha)
                                                  : (anchor.alpha < 255u ? 196.0f : float(anchor.alpha)));
  const uint8_t eff_alpha = uint8_t(text_a * fade_a);
  if (eff_alpha == 0u) return;
  const uint8_t rgb = uint8_t(36.0f * tint);
  const uint32_t color = (uint32_t(eff_alpha) << 24) | (uint32_t(rgb) << 16) | (uint32_t(rgb) << 8) | uint32_t(rgb);

  const uint8_t pos_layer = base[kPosition + 34] != 0u ? uint8_t(0) : base[kPosition + 33];
  const uint8_t layer = uint8_t(pos_layer + base[draw + 20]);
  const PPCContext saved = ctx;
  const unsigned csr = _mm_getcsr();
  const uint32_t sp = (ctx.r1.u32 - 128u) & ~15u;
  ctx.r1.u32 = sp;
  const uint32_t text_draw = sp + 16u;
  const uint32_t str = sp + 64u;
  for (size_t i = 0; i < kText.size(); ++i) {
    rex::memory::store_and_swap<uint16_t>(base + str + uint32_t(i) * 2u, uint16_t(uint8_t(kText[i])));
  }
  rex::memory::store_and_swap<uint16_t>(base + str + uint32_t(kText.size()) * 2u, 0u);

  rex::memory::store_and_swap<uint16_t>(base + text_draw + 0u, 36u);
  rex::memory::store_and_swap<uint16_t>(base + text_draw + 2u, 264u);
  rex::memory::store_and_swap<uint32_t>(base + text_draw + 4u, str);
  StoreFloat(base, text_draw + 8u, anchor.cx);
  StoreFloat(base, text_draw + 12u, anchor.cy);
  rex::memory::store_and_swap<uint32_t>(base + text_draw + 16u, color);
  base[text_draw + 20u] = 0x50u;  // 0x40 horiz center | 0x10 vert center (verified in sub_823C1A48)
  base[text_draw + 21u] = layer;  // matches sub_82528190's layer (2) -> FIFO draws on top of the plate
  base[text_draw + 22u] = 0x21u;  // font 0 / standard flags (matching sub_8253A028)
  base[text_draw + 23u] = 0x10u;  // visible; horizontal-only fit to max_width if needed
  StoreFloat(base, text_draw + 24u, max_width);
  StoreFloat(base, text_draw + 28u, anchor.scale);
  StoreFloat(base, text_draw + 32u, anchor.scale);

  ctx.r3.u64 = text_draw;
  ctx.r4.u64 = 0u;
  sub_823BB568(ctx, base);
  ctx = saved;
  _mm_setcsr(csr);
}

// One drawn row, in place of the body's `bl 0x823bb470`: r31 is the costume, r3 the draw struct (r1 + 96), and the
// body has stored the row's x / y, the id 0x6007B + costume, the scale and the alpha.
void DrawRow(PPCContext& __restrict ctx, uint8_t* base, Window& window) {
  const uint32_t costume = ctx.r31.u32;
  const uint32_t draw = ctx.r3.u32;
  if (window.acc_open) {
    if (costume < 3u) {
      const float x = LoadFloat(base, kPosition + 0);
      const float y = LoadFloat(base, kPosition + 4);
      window.acc_panel.rows[size_t(costume)].x = x;
      window.acc_panel.rows[size_t(costume)].y = y;
      window.acc_seen_mask |= (1u << costume);
      if (window.acc_seen_mask == 0x7u) {
        const float raw_fade = LoadFloat(base, kPosition + 20);
        const float fade_alpha = raw_fade > 0.0f ? (raw_fade < 1.0f ? raw_fade : 1.0f) : 0.0f;
        const float pos_sx = LoadFloat(base, kPosition + 24);
        const float pos_sy = LoadFloat(base, kPosition + 28);
        window.acc_panel.fade_alpha = fade_alpha;
        window.acc_panel.pos_sx = pos_sx > 0.0f ? pos_sx : 1.0f;
        window.acc_panel.pos_sy = pos_sy > 0.0f ? pos_sy : 1.0f;
        window.acc_panel.timestamp_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                            std::chrono::steady_clock::now().time_since_epoch())
                                            .count();
        acc_ov::PublishPanel(window.acc_player, window.acc_panel);
      }
    }
    return;  // Suppress sheet-6 COS. draws while Level 3 accessory plates are active.
  }
  if (window.list || window.override_highlight) {  // the list's or filtered view's highlight in place of struct +44
    const bool taken = window.list && costume < 32u && (window.taken_rows & (1u << costume)) != 0u;
    const bool on = !taken && costume == window.highlight;
    const float scale = LoadFloat(base, on ? kScaleOn : kScaleOff);
    StoreFloat(base, draw + 24, scale);
    StoreFloat(base, draw + 28, scale);
    rex::memory::store<uint8_t>(base + draw + 32, on ? 255 : (taken ? 48 : 127));
  }
  if (window.random_blocked && !window.list) {
    const bool on = costume == window.highlight;
    const float scale = LoadFloat(base, on ? kScaleOn : kScaleOff);
    StoreFloat(base, draw + 24, scale);
    StoreFloat(base, draw + 28, scale);
    rex::memory::store<uint8_t>(base + draw + 32, on ? 96 : 64);
  }
  if (sw::IsRandomRow(window.random_slot, window.list, costume, window.count)) {
    const float x = LoadFloat(base, kPosition + 0), y = LoadFloat(base, kPosition + 4);
    const float pos_sx = LoadFloat(base, kPosition + 24), pos_sy = LoadFloat(base, kPosition + 28);
    const float row_scale = LoadFloat(base, draw + 24);
    const uint8_t alpha = rex::memory::load<uint8_t>(base + draw + 32);
    DrawRandomPlate(ctx, base, draw, x, y, pos_sx, pos_sy, row_scale, window.mode);
    const sw::RandomTextAnchor anchor = sw::PlaceRandomText(x, y, pos_sx, pos_sy, row_scale, alpha);
    const float max_width = 82.0f * pos_sx * row_scale;
    DrawRandomText(ctx, base, draw, anchor, max_width);
    return;
  }
  if (window.mode == sw::Mode::kGameIds) {
    if (sw::GameId(costume)) sub_823BB470(ctx, base);
    return;
  }
  const float x = LoadFloat(base, kPosition + 0), y = LoadFloat(base, kPosition + 4);
  const float sx = LoadFloat(base, draw + 24) * LoadFloat(base, kPosition + 24);
  const float sy = LoadFloat(base, draw + 28) * LoadFloat(base, kPosition + 28);
  const uint32_t id = rex::memory::load_and_swap<uint32_t>(base + draw + 4);
  const sw::Row row = sw::RowSprites(costume, window.mode, x, y, sx, sy, window.ink);
  const uint64_t lr = ctx.lr;
  for (uint32_t k = 0; k < row.count; ++k) {
    StoreFloat(base, kPosition + 0, row.sprites[k].x);
    StoreFloat(base, kPosition + 4, row.sprites[k].y);
    rex::memory::store_and_swap<uint32_t>(base + draw + 4, row.sprites[k].id);
    ctx.r3.u64 = draw;
    ctx.lr = lr;
    sub_823BB470(ctx, base);
  }
  StoreFloat(base, kPosition + 0, x);
  StoreFloat(base, kPosition + 4, y);
  rex::memory::store_and_swap<uint32_t>(base + draw + 4, id);
}

static void CopyOf_sub_82528190(PPCContext& __restrict ctx, uint8_t* base, Window& window) {
	REX_FUNC_PROLOGUE();
	PPCRegister temp{};
	u32 ea{};
	// mflr r12
	ctx.r12.u64 = ctx.lr;
	// bl 0x82a02de0
	ctx.lr = 0x82528198;
	__savegprlr_22(ctx, base);
	// stfd f30,-104(r1)
	ctx.fpscr.DisableFlushMode();
	REX_STACK_STORE_U64(ctx.r1.u32 + -104, ctx.f30.u64);
	// stfd f31,-96(r1)
	REX_STACK_STORE_U64(ctx.r1.u32 + -96, ctx.f31.u64);
	// stwu r1,-240(r1)
	ea = -240 + ctx.r1.u32;
	REX_STACK_STORE_U32(ea, ctx.r1.u32);
	ctx.r1.u32 = ea;
	// mr r31,r3
	ctx.r31.u64 = ctx.r3.u64;
	// mr r24,r4
	ctx.r24.u64 = ctx.r4.u64;
	// li r4,720
	ctx.r4.s64 = 720;
	// li r3,1280
	ctx.r3.s64 = 1280;
	// bl 0x823bf868
	ctx.lr = 0x825281B8;
	sub_823BF868(ctx, base);
	// lbz r11,29(r24)
	ctx.r11.u64 = REX_LOAD_U8(ctx.r24.u32 + 29);
	// lwz r28,40(r24)
	ctx.r28.u64 = REX_LOAD_U32(ctx.r24.u32 + 40);
	// cmplwi cr6,r11,24
	ctx.cr6.Compare<u32>(ctx.r11.u32, 24, ctx.xer);
	// bgt cr6,0x825281e4
	if (ctx.cr6.gt) goto loc_825281E4;
	// lbz r9,8(r24)
	ctx.r9.u64 = REX_LOAD_U8(ctx.r24.u32 + 8);
	// lis r10,-31984
	ctx.r10.s64 = -2096103424;
	// mulli r9,r9,25
	ctx.r9.s64 = static_cast<i64>(ctx.r9.u64 * static_cast<u64>(25));
	// addi r10,r10,12288
	ctx.r10.s64 = ctx.r10.s64 + 12288;
	// add r8,r9,r11
	ctx.r8.u64 = ctx.r9.u64 + ctx.r11.u64;
	// lbzx r25,r8,r10
	ctx.r25.u64 = REX_LOAD_U8(ctx.r8.u32 + ctx.r10.u32);
	// b 0x825281e8
	goto loc_825281E8;
loc_825281E4:
	// li r25,1
	ctx.r25.s64 = 1;
loc_825281E8:
	// bl 0x82388268
	ctx.lr = 0x825281EC;
	sub_82388268(ctx, base);
	// li r10,0
	ctx.r10.s64 = 0;
	// lis r11,-31990
	ctx.r11.s64 = -2096496640;
	// lfs f0,16(r31)
	ctx.fpscr.DisableFlushMode();
	temp.u32 = REX_LOAD_U32(ctx.r31.u32 + 16);
	ctx.f0.f64 = f64(temp.f32);
	// lis r8,6
	ctx.r8.s64 = 393216;
	// addi r30,r11,-23896
	ctx.r30.s64 = ctx.r11.s64 + -23896;
	// lis r11,-32232
	ctx.r11.s64 = -2112356352;
	// stw r10,116(r1)
	REX_STACK_STORE_U32(ctx.r1.u32 + 116, ctx.r10.u32);
	// li r3,36
	ctx.r3.s64 = 36;
	// lbz r5,117(r1)
	ctx.r5.u64 = REX_STACK_LOAD_U8(ctx.r1.u32 + 117);
	// li r9,257
	ctx.r9.s64 = 257;
	// lbz r6,119(r1)
	ctx.r6.u64 = REX_STACK_LOAD_U8(ctx.r1.u32 + 119);
	// ori r27,r8,123
	ctx.r27.u64 = ctx.r8.u64 | 123;
	// stfs f0,20(r30)
	temp.f32 = f32(ctx.f0.f64);
	REX_STORE_U32(ctx.r30.u32 + 20, temp.u32);
	// stb r10,116(r1)
	REX_STACK_STORE_U8(ctx.r1.u32 + 116, ctx.r10.u8);
	// lfs f0,-11580(r11)
	temp.u32 = REX_LOAD_U32(ctx.r11.u32 + -11580);
	ctx.f0.f64 = f64(temp.f32);
	// li r11,2
	ctx.r11.s64 = 2;
	// ori r7,r6,12
	ctx.r7.u64 = ctx.r6.u64 | 12;
	// stfs f0,108(r1)
	temp.f32 = f32(ctx.f0.f64);
	REX_STACK_STORE_U32(ctx.r1.u32 + 108, temp.u32);
	// li r6,-1
	ctx.r6.s64 = -1;
	// stfs f0,112(r1)
	temp.f32 = f32(ctx.f0.f64);
	REX_STACK_STORE_U32(ctx.r1.u32 + 112, temp.u32);
	// sth r3,96(r1)
	REX_STACK_STORE_U16(ctx.r1.u32 + 96, ctx.r3.u16);
	// mr r31,r10
	ctx.r31.u64 = Begin(ctx, base, window);  // window
	// sth r9,98(r1)
	REX_STACK_STORE_U16(ctx.r1.u32 + 98, ctx.r9.u16);
	// cmpwi cr6,r25,0
	ctx.cr6.Compare<i32>(ctx.r25.s32, 0, ctx.xer);
	// stb r11,33(r30)
	REX_STORE_U8(ctx.r30.u32 + 33, ctx.r11.u8);
	// lis r11,-32251
	ctx.r11.s64 = -2113601536;
	// stw r27,100(r1)
	REX_STACK_STORE_U32(ctx.r1.u32 + 100, ctx.r27.u32);
	// addi r11,r11,-400
	ctx.r11.s64 = ctx.r11.s64 + -400;
	// stb r7,119(r1)
	REX_STACK_STORE_U8(ctx.r1.u32 + 119, ctx.r7.u8);
	// stw r6,128(r1)
	REX_STACK_STORE_U32(ctx.r1.u32 + 128, ctx.r6.u32);
	// lfs f31,0(r11)
	temp.u32 = REX_LOAD_U32(ctx.r11.u32 + 0);
	ctx.f31.f64 = f64(temp.f32);
	// stfs f31,120(r1)
	temp.f32 = f32(ctx.f31.f64);
	REX_STACK_STORE_U32(ctx.r1.u32 + 120, temp.u32);
	// andi. r4,r5,207
	ctx.r4.u64 = ctx.r5.u64 & 207;
	ctx.cr0.Compare<i32>(ctx.r4.s32, 0, ctx.xer);
	// stfs f31,124(r1)
	temp.f32 = f32(ctx.f31.f64);
	REX_STACK_STORE_U32(ctx.r1.u32 + 124, temp.u32);
	// ori r5,r4,16
	ctx.r5.u64 = ctx.r4.u64 | 16;
	// stb r5,117(r1)
	REX_STACK_STORE_U8(ctx.r1.u32 + 117, ctx.r5.u8);
	// ble cr6,0x825283b8
	if (!ctx.cr6.gt) goto loc_825283B8;
	// lis r10,-32229
	ctx.r10.s64 = -2112159744;
	// lfs f30,1460(r11)
	temp.u32 = REX_LOAD_U32(ctx.r11.u32 + 1460);
	ctx.f30.f64 = f64(temp.f32);
	// li r26,131
	ctx.r26.s64 = 131;
	// addi r29,r10,21020
	ctx.r29.s64 = ctx.r10.s64 + 21020;
	// li r22,255
	ctx.r22.s64 = 255;
	// li r23,127
	ctx.r23.s64 = 127;
loc_82528298:
	// bl 0x82521328
	ctx.lr = 0x8252829C;
	sub_82521328(ctx, base);
	// cmpwi cr6,r3,1
	ctx.cr6.Compare<i32>(ctx.r3.s32, 1, ctx.xer);
	// beq cr6,0x825282f4
	if (ctx.cr6.eq) goto loc_825282F4;
	// cmpwi cr6,r3,2
	ctx.cr6.Compare<i32>(ctx.r3.s32, 2, ctx.xer);
	// beq cr6,0x825282d0
	if (ctx.cr6.eq) goto loc_825282D0;
	// srawi r3,r28,1
	ctx.xer.ca = (ctx.r28.s32 < 0) & ((ctx.r28.u32 & 0x1) != 0);
	ctx.r3.s64 = ctx.r28.s32 >> 1;
	// addi r4,r29,-8
	ctx.r4.s64 = ctx.r29.s64 + -8;
	// addze r11,r3
	temp.s64 = ctx.r3.s64 + ctx.xer.ca;
	ctx.xer.ca = temp.u32 < ctx.r3.u32;
	ctx.r11.s64 = temp.s64;
	// rlwinm r10,r11,1,0,30
	ctx.r10.u64 = __builtin_rotateleft64(ctx.r11.u32 | (ctx.r11.u64 << 32), 1) & 0xFFFFFFFE;
	// subf r9,r10,r28
	ctx.r9.u64 = ctx.r28.u64 - ctx.r10.u64;
	// rlwinm r8,r9,1,0,30
	ctx.r8.u64 = __builtin_rotateleft64(ctx.r9.u32 | (ctx.r9.u64 << 32), 1) & 0xFFFFFFFE;
	// lhzx r7,r8,r4
	ctx.r7.u64 = REX_LOAD_U16(ctx.r8.u32 + ctx.r4.u32);
	// extsh r11,r7
	ctx.r11.s64 = ctx.r7.s16;
	// b 0x82528340
	goto loc_82528340;
loc_825282D0:
	// srawi r5,r28,2
	ctx.xer.ca = (ctx.r28.s32 < 0) & ((ctx.r28.u32 & 0x3) != 0);
	ctx.r5.s64 = ctx.r28.s32 >> 2;
	// addi r6,r29,-8
	ctx.r6.s64 = ctx.r29.s64 + -8;
	// addze r4,r5
	temp.s64 = ctx.r5.s64 + ctx.xer.ca;
	ctx.xer.ca = temp.u32 < ctx.r5.u32;
	ctx.r4.s64 = temp.s64;
	// rlwinm r3,r4,2,0,29
	ctx.r3.u64 = __builtin_rotateleft64(ctx.r4.u32 | (ctx.r4.u64 << 32), 2) & 0xFFFFFFFC;
	// subf r11,r3,r28
	ctx.r11.u64 = ctx.r28.u64 - ctx.r3.u64;
	// rlwinm r10,r11,1,0,30
	ctx.r10.u64 = __builtin_rotateleft64(ctx.r11.u32 | (ctx.r11.u64 << 32), 1) & 0xFFFFFFFE;
	// lhzx r9,r10,r6
	ctx.r9.u64 = REX_LOAD_U16(ctx.r10.u32 + ctx.r6.u32);
	// extsh r11,r9
	ctx.r11.s64 = ctx.r9.s16;
	// b 0x82528340
	goto loc_82528340;
loc_825282F4:
	// bl 0x8253ed18
	ctx.lr = 0x825282F8;
	sub_8253ED18(ctx, base);
	// cmpwi cr6,r3,0
	ctx.cr6.Compare<i32>(ctx.r3.s32, 0, ctx.xer);
	// beq cr6,0x82528324
	if (ctx.cr6.eq) goto loc_82528324;
	// srawi r7,r28,1
	ctx.xer.ca = (ctx.r28.s32 < 0) & ((ctx.r28.u32 & 0x1) != 0);
	ctx.r7.s64 = ctx.r28.s32 >> 1;
	// addi r8,r29,4
	ctx.r8.s64 = ctx.r29.s64 + 4;
	// addze r6,r7
	temp.s64 = ctx.r7.s64 + ctx.xer.ca;
	ctx.xer.ca = temp.u32 < ctx.r7.u32;
	ctx.r6.s64 = temp.s64;
	// rlwinm r5,r6,1,0,30
	ctx.r5.u64 = __builtin_rotateleft64(ctx.r6.u32 | (ctx.r6.u64 << 32), 1) & 0xFFFFFFFE;
	// subf r4,r5,r28
	ctx.r4.u64 = ctx.r28.u64 - ctx.r5.u64;
	// rlwinm r3,r4,1,0,30
	ctx.r3.u64 = __builtin_rotateleft64(ctx.r4.u32 | (ctx.r4.u64 << 32), 1) & 0xFFFFFFFE;
	// lhzx r11,r3,r8
	ctx.r11.u64 = REX_LOAD_U16(ctx.r3.u32 + ctx.r8.u32);
	// extsh r11,r11
	ctx.r11.s64 = ctx.r11.s16;
	// b 0x82528340
	goto loc_82528340;
loc_82528324:
	// srawi r10,r28,1
	ctx.xer.ca = (ctx.r28.s32 < 0) & ((ctx.r28.u32 & 0x1) != 0);
	ctx.r10.s64 = ctx.r28.s32 >> 1;
	// addze r9,r10
	temp.s64 = ctx.r10.s64 + ctx.xer.ca;
	ctx.xer.ca = temp.u32 < ctx.r10.u32;
	ctx.r9.s64 = temp.s64;
	// rlwinm r8,r9,1,0,30
	ctx.r8.u64 = __builtin_rotateleft64(ctx.r9.u32 | (ctx.r9.u64 << 32), 1) & 0xFFFFFFFE;
	// subf r7,r8,r28
	ctx.r7.u64 = ctx.r28.u64 - ctx.r8.u64;
	// rlwinm r6,r7,1,0,30
	ctx.r6.u64 = __builtin_rotateleft64(ctx.r7.u32 | (ctx.r7.u64 << 32), 1) & 0xFFFFFFFE;
	// lhzx r5,r6,r29
	ctx.r5.u64 = REX_LOAD_U16(ctx.r6.u32 + ctx.r29.u32);
	// extsh r11,r5
	ctx.r11.s64 = ctx.r5.s16;
loc_82528340:
	// extsw r4,r11
	ctx.r4.s64 = ctx.r11.s32;
	// extsw r3,r26
	ctx.r3.s64 = ctx.r26.s32;
	// add r11,r31,r27
	ctx.r11.u64 = ctx.r31.u64 + ctx.r27.u64;
	// std r4,80(r1)
	REX_STACK_STORE_U64(ctx.r1.u32 + 80, ctx.r4.u64);
	// std r3,88(r1)
	REX_STACK_STORE_U64(ctx.r1.u32 + 88, ctx.r3.u64);
	// stw r11,100(r1)
	REX_STACK_STORE_U32(ctx.r1.u32 + 100, ctx.r11.u32);
	// lfd f0,80(r1)
	ctx.fpscr.DisableFlushMode();
	ctx.f0.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + 80);
	// lfd f13,88(r1)
	ctx.f13.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + 88);
	// fcfid f12,f0
	ctx.f12.f64 = f64(ctx.f0.s64);
	// fcfid f11,f13
	ctx.f11.f64 = f64(ctx.f13.s64);
	// frsp f0,f12
	ctx.f0.f64 = f64(f32(ctx.f12.f64));
	// stfs f0,0(r30)
	temp.f32 = f32(ctx.f0.f64);
	REX_STORE_U32(ctx.r30.u32 + 0, temp.u32);
	// frsp f0,f11
	ctx.f0.f64 = f64(f32(ctx.f11.f64));
	// stfs f0,4(r30)
	temp.f32 = f32(ctx.f0.f64);
	REX_STORE_U32(ctx.r30.u32 + 4, temp.u32);
	// lwz r10,44(r24)
	ctx.r10.u64 = REX_LOAD_U32(ctx.r24.u32 + 44);
	// cmpw cr6,r31,r10
	ctx.cr6.Compare<i32>(ctx.r31.s32, ctx.r10.s32, ctx.xer);
	// bne cr6,0x82528390
	if (!ctx.cr6.eq) goto loc_82528390;
	// fmr f0,f31
	ctx.f0.f64 = ctx.f31.f64;
	// stb r22,128(r1)
	REX_STACK_STORE_U8(ctx.r1.u32 + 128, ctx.r22.u8);
	// b 0x82528398
	goto loc_82528398;
loc_82528390:
	// fmr f0,f30
	ctx.f0.f64 = ctx.f30.f64;
	// stb r23,128(r1)
	REX_STACK_STORE_U8(ctx.r1.u32 + 128, ctx.r23.u8);
loc_82528398:
	// addi r3,r1,96
	ctx.r3.s64 = ctx.r1.s64 + 96;
	// stfs f0,120(r1)
	temp.f32 = f32(ctx.f0.f64);
	REX_STACK_STORE_U32(ctx.r1.u32 + 120, temp.u32);
	// stfs f0,124(r1)
	temp.f32 = f32(ctx.f0.f64);
	REX_STACK_STORE_U32(ctx.r1.u32 + 124, temp.u32);
	// bl 0x823bb470
	ctx.lr = 0x825283A8;
	DrawRow(ctx, base, window);  // window
	// addi r31,r31,1
	ctx.r31.s64 = ctx.r31.s64 + 1;
	// addi r26,r26,25
	ctx.r26.s64 = ctx.r26.s64 + 25;
	// cmpw cr6,r31,r25
	ctx.cr6.Compare<i32>(ctx.r31.s32, int32_t(window.end), ctx.xer);  // window
	// blt cr6,0x82528298
	if (ctx.cr6.lt) goto loc_82528298;
loc_825283B8:
	// lis r11,-31912
	ctx.r11.s64 = -2091384832;
	// addi r11,r11,-12080
	ctx.r11.s64 = ctx.r11.s64 + -12080;
	// lwz r4,4(r11)
	ctx.r4.u64 = REX_LOAD_U32(ctx.r11.u32 + 4);
	// lwz r3,0(r11)
	ctx.r3.u64 = REX_LOAD_U32(ctx.r11.u32 + 0);
	// bl 0x823bf868
	ctx.lr = 0x825283CC;
	sub_823BF868(ctx, base);
	// li r3,1
	ctx.r3.s64 = 1;
	// addi r1,r1,240
	ctx.r1.s64 = ctx.r1.s64 + 240;
	// lfd f30,-104(r1)
	ctx.fpscr.DisableFlushMode();
	ctx.f30.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -104);
	// lfd f31,-96(r1)
	ctx.f31.u64 = REX_STACK_LOAD_U64(ctx.r1.u32 + -96);
	// b 0x82a02e30
	__restgprlr_22(ctx, base);
	return;
}
}  // namespace

namespace doa4::select_drawer {

void Draw(PPCContext& ctx, uint8_t* base, select_window::Mode mode, const labels::DigitInk* ink) {
  Window window;
  window.mode = mode;
  window.ink = ink;
  CopyOf_sub_82528190(ctx, base, window);
}

}  // namespace doa4::select_drawer
