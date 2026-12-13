// DOA ONLINE custom costumes (Task 6): pure decision and state logic for the in-room quick "Change Character" picker
// (sub_8253A8D8 / sub_82527210 / sub_82539538 / sub_825399A8 / sub_82539DF0 / sub_8253A590 / sub_8253A160 in
// generated/default/dead_or_alive_4_recomp.20.cpp and .19.cpp).
//
// Recon summary (verified in dead_or_alive_4_recomp.20.cpp:6578-10650 and .19.cpp:40384-40621):
// - Modal picker struct at 0x82E76388 (r31): +0 be32 charId (254 locked, 255 RANDOM), +4 prev char, +8 costume,
//   +12 prev costume, +16 costume count, +20 variant, +28 state (0=init, 1=fadein, 2=char, 3=costume, 4=commit,
//   5=fadeout, 6=end, 7=done), +32 cell index (0..23), +36 pad index, +48 committed flag, +49 active, +50 RANDOM.
// - Character grid init sub_82527210 copies 0x82F5EF30 -> 0x83102100 (kSelectGrids) and sets cell states from the save
//   profile; hooking it with gate::WriteFixedGrid grants 23-character unlock parity (Alpha-152 stays locked).
// - Costume selector sub_825399A8 reads pad record 0x831011E0 + 44 * pad (+0 held, +8 pressed, +16 dir_repeat) using
//   Left/Right arrows, and draws the entire modal UI inline (including sub_8253A160).
// - Costume label drawer sub_8253A160 draws ONE single costume label sprite on sheet 13 ((13 << 16) | (27 + cos)) ONLY
//   when costume < 10, between left/right arrows ((13 << 16) | 61); there is no 3D fighter preview in the quick picker.
//   For costume >= 10 and while a DOA2U second list is open, sub_8253A160's hook renders centered UTF-16BE text via
//   sub_823BB568 (already called every frame by sub_8253A028 in the same modal) between the two arrows.
// - Portable: standard library only (no rex/OS headers), host-tested by tests/host/quick_picker_host_test.cpp.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "doa4_doa2u_select.h"
#include "doa4_select_window.h"
#include "retail/rpo_catalog.h"
#include "retail/rpo_costume_gate.h"

namespace doa4::quick_picker {

// Verified guest addresses and struct offsets (dead_or_alive_4_recomp.20.cpp / .19.cpp):
inline constexpr uint32_t kPickerStruct = 0x82E76388;     // modal quick picker struct (r31)
inline constexpr uint32_t kPadRecords = 0x831011E0;       // pad record base (stride 44)
inline constexpr uint32_t kPadStride = 44;
inline constexpr uint32_t kPadHeldOffset = 0;             // be32: held bits (0xF0000 = stick dir active)
inline constexpr uint32_t kPadPressedOffset = 8;          // be32: newly pressed buttons (A/B/X/Y/Start/Back)
inline constexpr uint32_t kPadDirRepeatOffset = 16;       // be32: directional repeat/edge bits
inline constexpr uint32_t kCharOffset = 0;                // be32: current charId
inline constexpr uint32_t kPrevCharOffset = 4;            // be32: previous/committed charId
inline constexpr uint32_t kCostumeOffset = 8;             // be32: current costume index
inline constexpr uint32_t kPrevCostumeOffset = 12;        // be32: previous/committed costume index
inline constexpr uint32_t kCountOffset = 16;              // be32: costume count
inline constexpr uint32_t kVariantOffset = 20;            // be32: variant / underwear / DOA2U folded variant
inline constexpr uint32_t kStateOffset = 28;              // be32: modal state (2=char, 3=costume, 4=commit)
inline constexpr uint32_t kCellOffset = 32;               // be32: 8x3 character grid cell index (0..23)
inline constexpr uint32_t kPadIndexOffset = 36;           // be32: local pad index (0..3)
inline constexpr uint32_t kRandomFlagOffset = 50;         // u8: 1 when pick came from RANDOM
inline constexpr uint32_t kLabelXAddr = 0x822BD408;       // f32: COS. 1..10 sprite X
inline constexpr uint32_t kLabelYAddr = 0x822BD404;       // f32: COS. 1..10 sprite Y
inline constexpr uint32_t kLeftArrowXAddr = 0x822BD400;   // f32: left arrow right-edge X
inline constexpr uint32_t kArrowYAddr = 0x822BD3FC;       // f32: arrow Y
inline constexpr uint32_t kRightArrowXAddr = 0x822BD3F8;  // f32: right arrow left-edge X
inline constexpr uint32_t kTextScaleAddr = 0x821B5C54;    // f32: quick picker text / arrow scale
inline constexpr uint32_t kNativeSpriteLimit = 10;        // sub_8253A160 only draws sprites for costume 0..9

struct State {
  doa2u_select::Player doa2u{};
  uint32_t costume_prev = 0;
  uint32_t list_prev = 0;
  bool from_open_list = false;
  uint8_t confirm_button = 0;
};

void Reset(State& s);

// Selectable costume count for `character` inside a DOA ONLINE room's quick picker:
// - Open characters (FixedOpen): catalog::TotalCountFor(own_cat, character, max.by_character[character]), clamped to
//   [1, 255].
// - Non-open characters (Alpha-152, unlisted, or out of range): min(1, max), at least 1 (custom entries ignored).
uint32_t CostumeCountFor(uint8_t character, const rpo::gate::RetailSelect& s, const rpo::gate::RetailMax& max,
                         const rpo::catalog::Catalog* own_cat);

// Selectable costume count including the appended RANDOM row (delegates to random_costume_slot::ListCountWithRandom).
uint32_t PickerCountWithRandom(uint32_t actual_count);

// Maps quick-picker pad pressed bits (A=0, X=1, Y=2, Start=3; fallback 0) via doa2u_select::ConfirmButton.
uint8_t ConfirmButtonFromPressed(uint32_t pressed);

// Uniformly rolls a character from the 23 open retail characters (never Alpha-152), then uniformly rolls a costume
// from 0..CostumeCountFor(character) - 1 (including local custom costumes). Falls back to {5, 0} if no open characters
// exist in `s`.
rpo::gate::FixedPick RollRandomPick(const rpo::gate::RetailSelect& s, const rpo::gate::RetailMax& max,
                                    const rpo::catalog::Catalog* own_cat, const std::function<uint32_t()>& draw31);

// Costume-step input decision (delegates to doa2u_select::OnSelect using `s.doa2u`).
doa2u_select::SelectStep HandleCostumeInput(State& s, int character, int costume, const doa2u_select::Dims* dims,
                                            uint32_t pressed, const std::function<bool()>& direction_step,
                                            const std::function<void()>& original,
                                            const std::function<void()>& opened, uint32_t taken_rows = 0);

// Open DOA2U second-list input decision (delegates to doa2u_select::OnOpenList). Marks `s.from_open_list` on commit
// and clears it on close/drop.
doa2u_select::ListStep HandleOpenListInput(State& s, int step, uint32_t pressed, const doa2u_select::Dims* dims,
                                           const std::function<void(uint32_t)>& sound,
                                           const std::function<void()>& preview,
                                           const std::function<void(int)>& commit, uint32_t taken_rows = 0);

// Commit variant resolution for sub_82539DF0: always clears `s.doa2u.open` and `s.from_open_list`.
// - If `from_open_list`: returns `game_variant` unchanged (already folded r * U + u).
// - Else if `dims && dims->rows == 1 && dims->underwear > 1`: maps A/X/Y/Start (0..3) and Lei Fang Y+held (4..9 -> Y)
//   via doa2u_select::Underwear -> 0..U-1 (out-of-range -> 0).
// - Else: returns `game_variant` unchanged.
int ResolveCommitVariant(State& s, int game_variant, const doa2u_select::Dims* dims, bool from_open_list);

// Multi-row window helper wrapping select_window::ListWindow and preserving `costume_prev` across DOA2U second-list
// open/close.
select_window::ListView DrawerWindow(State& s, uint32_t costume_cursor, uint32_t costume_count,
                                     const doa2u_select::Dims* open_dims);

// Direction step decoders for quick picker pad records (0x831011E0 + 44 * pad):
// - CostumeDirectionStep: Left (-1) / Right (+1), matching sub_825399A8's stick-vs-dpad selection.
// - ListDirectionStep: Left/Up (-1) / Right/Down (+1) for scrolling the open DOA2U second list.
int CostumeDirectionStep(uint32_t held, uint32_t dir_repeat);
int ListDirectionStep(uint32_t held, uint32_t dir_repeat);

// Single-slot label renderer helpers for sub_8253A160:
// NeedsCustomLabel is true when the DOA2U second list is open (rows > 1), when cursor is on the appended RANDOM row
// (`list_count >= 2 && costume == list_count - 1`), OR when costume >= kNativeSpriteLimit (10).
// LabelText formats "STYLE <cursor+1>/<rows>" while open, "RANDOM" on the RANDOM row, or "COS. <costume+1>" otherwise.
bool NeedsCustomLabel(uint32_t costume, const State& s, const doa2u_select::Dims* open_dims, uint32_t list_count = 0);
std::string LabelText(uint32_t costume, const State& s, const doa2u_select::Dims* open_dims, uint32_t list_count = 0);

// Computes the initial costume index when entering costume select (state 2 -> 3) for `character` with `count`
// selectable costumes: starts at `prev_saved_cos` when re-picking the same character and in range, else 0; if
// `count > 1` and `is_duplicate(candidate)` is true, bumps to `(candidate + 1) % count`.
uint32_t InitialCostume(uint32_t character, uint32_t prev_saved_char, uint32_t prev_saved_cos, uint32_t count,
                        const std::function<bool(uint32_t)>& is_duplicate);

}  // namespace doa4::quick_picker
