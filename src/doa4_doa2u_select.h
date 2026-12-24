// The character select screen for DOA2U outfits (DOA2U phase 2 plan, Task 7): the confirm decode (underwear buttons, the
// variant fold), opening the second list for an outfit with more than one parts row, and the preview of the chosen
// variant. A library format 2 outfit is ONE costume of V = U x R variants in the game's tables (variant v = row * U +
// underwear, doa4_costumes.h Extra::records); every other costume (retail, Extras, colour slots, format 1, swimsuits, a
// 1 x 1 outfit) goes through the game's own select code unchanged, Lei Fang's Y + held looks included.
//
// The game (generated/default/dead_or_alive_4_recomp.19.cpp, recon np_runs/d2u2/t7/recon.md):
// - sub_82524660 runs the four select structs 0x83103240 + 140 i, calling table[struct+0] (0x82C34704) with r4 = the
//   context and r5 = the struct; state 2 is sub_82525200, the costume grid's input.
// - sub_82525200: a direction step (sub_82537270(word at struct+24) non-zero) takes the cursor branch and reads no confirm
//   bit; else the pressed word (pad record 0x830366E0 + 44 * pad, +8) is tested A 0x10, X 0x40, Y 0x80, Start 0x100,
//   then B/Back. Each confirm calls sub_82525848(r3 = context, r4 = struct, r5 = variant) from one of the nine sites of
//   kConfirmSites, then plays sound 60.
// - sub_82526CF0(struct, flag), the preview, looks the model up with sub_82526B78(char, costume, 0) at kPreviewLookup.
//
// The hooks (src/doa4_doa2u_hooks.cpp) are thin shells over the functions below; the host test
// tests/host/doa2u_select_host_test.cpp drives these.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "doa4_costumes.h"
#include "doa4_guest.h"
#include "doa4_library_layout.h"

namespace doa4::doa2u_select {

// ---- The game's numbers (recon.md items 1-5).
inline constexpr uint32_t kStructBase = 0x83103240;  // select struct 0
inline constexpr uint32_t kStructStride = 140;
inline constexpr int kPlayers = 4;
inline constexpr uint32_t kPadRecords = 0x830366E0;  // pad p's record: kPadRecords + kPadStride * p
inline constexpr uint32_t kPadStride = 44;
inline constexpr uint32_t kPressedOffset = 8;        // the pressed word (be32) in a pad record
inline constexpr uint32_t kPadPointerOffset = 24;    // struct+24: the address of the pad byte
inline constexpr uint32_t kCharacterOffset = 29;     // struct+29: charId
inline constexpr uint32_t kCursorCostumeOffset = 112;  // struct[112 + charId]: the costume under the cursor
inline constexpr uint32_t kA = 0x10, kX = 0x40, kY = 0x80, kStart = 0x100;
inline constexpr std::array<uint32_t, 4> kButtonBit{kA, kX, kY, kStart};  // underwear index 0..3
// The return addresses of sub_82525200's nine calls of sub_82525848 (A r5 0; X r5 1; Lei Y + held r5 8, 9, 4, 5, 6, 7;
// Y r5 2 or Start r5 3 at the shared last site).
inline constexpr std::array<uint32_t, 9> kConfirmSites{0x8252533C, 0x82525370, 0x825253D0, 0x82525410, 0x82525440,
                                                       0x82525474, 0x825254A8, 0x825254D8, 0x8252550C};
inline constexpr uint32_t kPreviewLookup = 0x82526D90;        // return address of sub_82526CF0's call of sub_82526B78 (r30 = struct)
inline constexpr uint32_t kPreviewCancelLookup = 0x82526FE4;  // back-out preview sync call of sub_82526B78 (r30 = struct)
inline constexpr uint32_t kPreviewTeamLookup = 0x825267AC;    // sub_825265E0's team preview call of sub_82526B78 (r31 = struct)
inline constexpr uint32_t kPreviewInitLookup = 0x82521F14;    // initial select preview call of sub_82526B78 (r29 = struct)
inline constexpr uint32_t kConfirmSound = 60;            // sub_82543010(r3 = 60, f1 = float at kSoundGain)
inline constexpr uint32_t kSoundGain = 0x8204FE70;
// Task 8: the second list's buttons and sounds. B / Back: the original's own test `andi. r10,r11,544` (.19:36169).
inline constexpr uint32_t kBack = 0x220;
inline constexpr uint32_t kB = 0x20, kBackBit = 0x200, kLB = 0x4000, kRB = 0x8000;  // verified from kPadRecords
inline constexpr uint32_t kMoveSound = 9;   // the cursor branch's sound (.19:35771-35801)
inline constexpr uint32_t kCloseSound = 5;  // B / Back's sound (.19:36161-36196)

// ---- The decode.
// The first confirm button pressed, in the original's test order A, X, Y, Start: its underwear index 0..3; nullopt when
// none is pressed.
std::optional<int> ConfirmButton(uint32_t pressed);
// The underwear a confirm picks: ConfirmButton's index, or 0 when that index is U or more (or no button is pressed).
int Underwear(uint32_t pressed, int U);
// The variant of parts row `row` with underwear `underwear`: row * U + underwear.
int Fold(int row, int underwear, int U);

// ---- Where the hooks learn U and R (ruling Q7.1, finding 6: keyed by the outfit's first model, which a costume box
// toggle keeps while it renumbers costumes).
struct Dims {
  int underwear = 1;             // U
  int rows = 1;                  // R
  int default_row = 0;           // initial 2nd-list cursor and default uncommitted preview row (0..rows-1)
  bool mirror_variants = false;  // true only for DOAX2 swimsuits (colour_rows && rows > 1)
};
// Clamped default row in 0..dims.rows-1 (0 when out of range).
int DefaultRow(const Dims& dims);
// Default 2nd-list row for a format 2 outfit (Leon DOA2U costumes that originally wore glasses default to their own
// glasses row: leo03 -> g1, leo04 -> g2, leo06 -> g3; all other outfits default to 0).
int DefaultRowForOutfit(const library::Outfit& outfit);
// Character c's outfits as (first model, Dims) pairs; replaces what c had. Written once at start-up (the app's
// InstallLobbyCostumes, before any hooked guest code runs) and only read afterwards.
void SetOutfits(int character, std::vector<std::pair<int, Dims>> by_first_model);
void ClearOutfits();
bool AnyOutfits();
// The Dims of character c's outfit whose first model is `first_model`; null for every other model.
const Dims* DimsOf(int character, int first_model);
// The model of costume `costume`'s variant 0 in the live tables (the game's sub_82526B78 with variant 0:
// list[c][sum(var[c][0..costume))]); nullopt for a character of 25 or more, a costume at or past her maximum, or an index
// past her list.
std::optional<int> Variant0Model(const GuestBytes& guest, int character, int costume);
// The model of costume `costume`'s `variant` (clamped to [0, var_count - 1], matching sub_82526B78).
std::optional<int> ModelForVariant(const GuestBytes& guest, int character, int costume, int variant);
// DimsOf(character, Variant0Model(...)), or null.
const Dims* DimsAt(const GuestBytes& guest, int character, int costume);

// Remote-peer DOA2U outfit dimensions for shared select inside DOA ONLINE rooms (Task 5):
// When `handled == true` (a remote player slot in a DOA ONLINE room), `dims` is returned directly without falling
// back to this PC's local `g_outfits`. When `handled == false` (local player or offline), `DimsForPlayer` falls back
// to `DimsAt(guest, character, costume)`.
// `by_number == true` (every slot of the shared select): DimsForPlayer turns `mirror_variants` off. All PCs in the room
// step all cursors there, and whether a costume is a DOAX2 swimsuit is only known to a PC that imported them, so
// judging a pick by its colour would let the PCs disagree. By costume number they all judge alike.
struct DimsQuery {
  bool handled = false;
  std::optional<Dims> dims;
  bool by_number = false;
};
using RemoteDimsFn = std::function<DimsQuery(int player, int character, int costume)>;
using RemoteAnyFn = std::function<bool()>;
void SetRemoteDimsProvider(RemoteDimsFn dims_fn, RemoteAnyFn any_fn);
void ClearRemoteDimsProvider();
bool AnyOutfitsOrRemote();
std::optional<Dims> DimsForPlayer(const GuestBytes& guest, int player, int character, int costume);

// The registry's fill (finding 7): from Apply's ACCEPTED rows (`applied`), each mapped to its list entry by
// `applied_rows` (cc::AppliedRows: applied[j] is the row of list[applied_rows[j]]), the (first model, Dims) pairs per
// character of every format 2 outfit with U > 1 or R > 1. A colour slot, a format 1 costume and a 1 x 1 outfit give
// none; an outfit Apply refused has no Applied row and gives none.
using DimsByCharacter = std::map<int, std::vector<std::pair<int, Dims>>>;
DimsByCharacter DimsFromApply(const std::vector<costumes::Applied>& applied, const std::vector<size_t>& applied_rows,
                              const std::vector<library::Entry>& list);

// ---- Per-player state (ruling Q7.5, finding 5): one per select struct.
struct Player {
  bool open = false;  // the second list is open
  int cursor = 0;     // its row
  int underwear = 0;  // u, from the confirm button
  int costume = 0;    // the outfit's costume number
  // The last commit of this player while its costume had Dims (CommitDecision): the character, the costume and the
  // variant sub_82525848 received. -1 = none. The box (PreviewSubstitute) shows it while the list is closed.
  int committed_character = -1;
  int committed_costume = -1;
  int committed_variant = -1;
};
using Players = std::array<Player, kPlayers>;
Players& LivePlayers();  // the hooks' state (main thread only)
// (select_struct - kStructBase) / kStructStride for one of the four structs, else -1.
int PlayerIndex(uint32_t select_struct);

// ---- The hooks' decisions.
// sub_82525848's r5 for a confirm at return address `lr` with the game's r5 (ruling Q7.4, finding 3): when lr is one of
// kConfirmSites and dims is non-null with rows == 1, Fold(0, Underwear(kButtonBit[r5 <= 3 ? r5 : 2], U), U) (r5 4-9
// occur only at Lei's sites and are Y); nullopt (pass through) otherwise.
bool IsConfirmSite(uint32_t lr);
std::optional<int> ConfirmVariant(uint32_t lr, int r5, const Dims* dims);
// The whole sub_82525848 hook decision: clears `open` of `player` (when 0..3) on every call, whatever the return address
// (finding 9), then ConfirmVariant. It also records the commit for the box (looks ruling LK9): with dims non-null,
// committed_character = character (struct+29) and committed_costume = costume (the cursor costume), and
// committed_variant = ConfirmVariant's value, or r5 when it passes through (every route's real variant); with dims
// null, none (-1, -1, -1).
std::optional<int> CommitDecision(Players& players, int player, uint32_t lr, int r5, const Dims* dims, int character,
                                  int costume);

// One sub_82525200 call (ruling Q7.5, findings 4 and 5). `dims` is the cursor costume's (DimsAt).
struct SelectFrame {
  int player = -1;          // PlayerIndex of the struct
  int costume = 0;          // the cursor costume
  uint32_t pressed = 0;
  const Dims* dims = nullptr;
  uint32_t taken_rows = 0;  // bit r set when row r is taken by opposing team (mirror_variants only)
};
// Bitmask helpers for mirror_variants (rows 0..R-1, at most 31).
bool AllRowsTaken(int rows, uint32_t taken_mask);
int FirstUntakenRow(int rows, uint32_t taken_mask, int start = 0);
int StepUntakenRow(int cursor, int step, int rows, uint32_t taken_mask);
// Whether a costume is judged by its colours (a DOAX2 swimsuit with more than one) instead of by its costume number.
bool JudgedByColour(const std::optional<Dims>& dims);
// Whether committing `variant` of a costume judged by colour repeats a colour in taken_mask; false for other costumes.
bool VariantColourTaken(const std::optional<Dims>& dims, int variant, uint32_t taken_mask);
enum class SelectStep { kOriginal, kOpened, kConsumed };
// player out of 0..3: original, kOriginal. Open: nothing is called, kConsumed (all of that player's input is the second
// list's, Task 8). Else when dims->rows > 1, a confirm button is pressed and direction_step() is false (the original's
// direction-first order): the player becomes {open, cursor DefaultRow(*dims), Underwear(pressed, U), costume}, opened()
// is called once (the confirm sound and the preview), and the original is not: kOpened. Otherwise original(), kOriginal.
// direction_step is called only on that last test.
SelectStep OnSelect(Players& players, const SelectFrame& frame, const std::function<bool()>& direction_step,
                    const std::function<void()>& original, const std::function<void()>& opened);

// ---- The second list (DOA2U phase 2 Task 8, rulings Q8.2 / Q8.3).
// One frame of an open list, called by the sub_82525200 hook when OnSelect returns kConsumed. `step` is
// sub_82537270(word at struct+24) of this frame (-1 up, +1 down, 0 none: the game's own 20/5 repeat), `pressed` the pad
// record's pressed word, `dims` the cursor costume's (it is Player.costume while the list is open). In the original's
// order, one action per frame:
// - dims null or dims->rows <= 1 (cannot happen while the registry is fixed): open = false, nothing called, kDropped;
// - a non-zero step: cursor = (cursor + step) mod R (wraps both ways), then sound(kMoveSound), then preview() (the
//   preview reads the new cursor through PreviewSubstitute): kMoved;
// - else A: commit(Fold(cursor, underwear, U)), then sound(kConfirmSound): kCommitted. `open` stays as it is: the commit
//   hook's CommitDecision clears it (the hook's call keeps the dispatcher's lr, no confirm site: r5 passes through);
// - else B / Back (kBack): open = false, then sound(kCloseSound), then preview() (variant 0 again): kClosed;
// - else (X, Y, Start or nothing): nothing, kNothing.
// Player.costume, underwear and the costume list's cursor are never changed here.
enum class ListStep { kNothing, kMoved, kCommitted, kClosed, kDropped };
ListStep OnOpenList(Player& p, int step, uint32_t pressed, const Dims* dims, const std::function<void(uint32_t)>& sound,
                    const std::function<void()>& preview, const std::function<void(int)>& commit,
                    uint32_t taken_rows = 0);
// Player `player` (0..3, else nothing) back to Player{} (closed, cursor 0, underwear 0). Called at the entry of
// sub_82524D78 (state 1, character select; the only writer of state 2, .19:35568, so this is the guarantee) and of
// sub_825249A0 (the screen's start: a second, partial reset, skipped on offline re-entries of other kinds) for its struct.
void ResetPlayer(Players& players, int player);

// The preview's variant (ruling Q7.6): Fold(cursor, underwear, U) while the list is open, else Fold(DefaultRow(dims), 0, U).
int PreviewVariant(const Player& player, const Dims& dims);
// The sub_82526B78 hook decision, when lr is one of the select-screen preview lookup sites, player is non-null and dims
// is non-null: open with costume == `costume`: PreviewVariant; closed with committed_character == `character` and
// committed_costume == `costume`: committed_variant (the box after a confirm, looks ruling LK9; the character too, since
// a tag partner's box is drawn by sub_82525848 before the state-1 reset, review fix 1 Minor 1); closed and uncommitted:
// for mirror_variants with taken_rows != 0, Fold(FirstUntakenRow, 0, U), so hovering a partially-taken DOAX2 swimsuit
// previews the first available colour; else with DefaultRow(*dims) > 0, Fold(DefaultRow(*dims), 0, U); else nullopt
// (pass through).
std::optional<int> PreviewSubstitute(uint32_t lr, const Player* player, int character, int costume, const Dims* dims,
                                     uint32_t taken_rows = 0u);

}  // namespace doa4::doa2u_select
