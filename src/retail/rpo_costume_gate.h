// Real online, milestone 1, Task 21: retail costumes only inside DOA ONLINE rooms (plan Phase 4, design 7.11 narrowed
// by D24; rulings R252-R257). Custom costumes online are deferred; offline play is untouched.
//
// The gate's rule. RetailOnly() is true from the moment the game's room create or join completes with success
// (rpo_live.cpp FinishCreate / FinishJoin returning 0 call OnRoomEntered) until the game leaves or deletes that room
// (rpo_live.cpp Report of a delete, or of a leave that is not a host's report of a member leaving, for the current room:
// OnRoomLeft; Task 26 I1, P6-R28/R32: the same for the room that turned it on when a create or join of another sid has
// moved the current room since, a leave counting only when that room was joined, not hosted), or until rpo_live's
// UndeliveredCreate undoes that success (fix round 1, R259: the game was never told,
// so it never was in that room). Nothing else touches it: a MEMBERS message whatever its verdict, a re-create after ACK
// status 3, a re-join, a ROOM_GONE, a lost server link and the take-over of a silent host change nothing. Outside rooms
// it is false.
//
// It is read at three places (src/doa4_suits_hooks.cpp; its commit line is called from src/doa4_doa2u_hooks.cpp):
// (a) where the choice is made: the hooks on the select screen's two count-copy writers sub_82525E80 and sub_82523C18
//     call ApplyRow (under RetailOnly: no RaiseRow, each entry cut to the image's own maximum of that character; else
//     RaiseRow as before and nothing else), and the RANDOM hook on sub_825211D0 under RetailOnly draws the costume from
//     RandomPool, replaces the dealt fighter card with the fair fighter (B2) and takes both rolls' draws from the host
//     generator HostDraw31.
// (b) where the costume is resolved and loaded: the hook on the lookup sub_82526B78 calls RetailLookup (fix round 1,
//     R258), so both PCs want the retail model; the hook on sub_823FE870 calls RedirectLoad under RetailOnly before
//     costumes::DecideLoad, the backstop.
// (c) where the select screens' state is built (unlock parity plan Task 2; only with both captures below): the same two
//     count-copy hooks, after (a), and the hooks on sub_82523A38 and sub_82521478 write the fixed set over the grids,
//     the rows, the stage flags and the sent snapshot; sub_82537458 opens the Tag window; sub_82524490, sub_82524540
//     and sub_82537350 answer the stage rules; sub_82523638 takes FixedRandomPick; sub_82521478 and sub_82539538 keep
//     the 24th cell's switch at SwitchByte (outside a room 1 again, only with Alpha-152 applied at load).
//
// The retail maximum per character is the image's own kMax byte (costume_lists::kMax), captured by the app under
// DOA4_RP=online only, in OnPostLoadXexImage before SetUpExtras() (the Extras boxes raise kMax there; Apply raises it
// later in SetUpSuits), with kCharCount bytes (R252), and with it the fixed set's source (RetailSelect; without that
// one there is no maximum either). Without the capture the mode cannot honour RetailOnly: rpo_live's
// AtPostSetup then makes an offline start with kNoTablesText, and starts no client and no carrier (R256).
//
// Threads: SetRetailMax, SetRetailSelect and SetLoadFacts run once each before any guest code and are never changed
// afterwards (the stored value is published through an atomic pointer). OnRoomEntered runs on the frame step
// (FinishCreate / FinishJoin); OnRoomLeft on the guest thread that reports the delete or leave; RetailOnly is read by
// hooks on any guest thread: a std::atomic<bool> (R257). TakeOverlay is called by one thread only (the app's UI tick);
// it is an atomic exchange, so it needs no lock against OnRoomEntered. HostDraw31 may be called from any guest thread: a
// mutex.
// Portable: standard library only; no OS call except through it: HostDraw31's first call reads std::random_device and
// steady_clock.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include "../doa4_costumes.h"
#include "rpo_catalog.h"

namespace doa4::rpo::gate {

// The text of an offline start when the capture did not happen (rpo_live.cpp AtPostSetup, R256).
inline constexpr const char* kNoTablesText = "DOA ONLINE is offline: costume tables could not be read.";
inline constexpr size_t kMaxCharacters = 64;

struct RetailMax {
  std::array<uint8_t, kMaxCharacters> by_character{};
  uint8_t count = 0;  // the number of characters in the image's kMax table (the app passes costumes::kCharCount, R252)
};

// Pure: copies the bytes. No value for an empty span or one longer than kMaxCharacters.
std::optional<RetailMax> CaptureRetailMax(std::span<const uint8_t> kmax_bytes);
// Called once from OnPostLoadXexImage under DOA4_RP=online, before any guest code; never changed afterwards.
void SetRetailMax(std::optional<RetailMax> max);
bool RetailMaxCaptured();
// The hooks' read of the captured table (an addition to the plan's interface): nullptr when none was captured.
const RetailMax* CapturedRetailMax();

void OnRoomEntered(bool alpha152 = false);
void OnRoomLeft();
bool RoomAlpha152();
// Optional callback invoked on room entry/leave with (in_room, alpha152) to synchronize dynamic per-room
// Alpha-152 runtime state (select switch, camera offsets, select model/aura hooks) without mutating offline cvars.
void SetRoomAlphaCallback(std::function<void(bool in_room, bool alpha152)> cb);
// Optional callback invoked when a DOA ONLINE room is entered (used by accessory state clearing without
// coupling rpo_costume_gate to accessory modules in host test links).
void SetRoomEnterCallback(void (*callback)());
// True while the game is inside a DOA ONLINE room (from FinishCreate/FinishJoin until leave/delete/UndeliveredCreate).
bool InRoom();
// Legacy alias for InRoom() kept for existing callers/tests.
bool RetailOnly();

// True when the active match has at least one fighter wearing a non-retail costume (set at match start in
// sub_825237A8 for Mode 3 and sub_82523120 for shared select; cleared on OnRoomLeft() and ResetForTest()).
void SetMatchCustomSync(bool on);
bool MatchCustomSync();

// min(count, by_character[character]); a locked 0 stays 0; a character at or past max.count gives 0 (the same on both
// PCs).
uint8_t ClampCount(uint8_t character, uint8_t count, const RetailMax& max);

// The count-copy rule, pure: retail_only false: raise(row) (today's RaiseRow) and nothing else; retail_only true: raise
// is never called and each entry i becomes ClampCount(i, row[i], max).
void ApplyRow(std::span<uint8_t> row, const RetailMax& max, bool retail_only,
              const std::function<void(std::span<uint8_t>)>& raise);

// R255 (an addition to the plan's interface): the RANDOM draw's pool under RetailOnly: ClampCount(character, count, max)
// with count above 255 read as 255 (the count copy is a byte), and at least 1.
uint32_t RandomPool(uint8_t character, uint32_t count, const RetailMax& max);

// What rule (b) reads, set once by the app in SetUpSuits under DOA4_RP=online, before any guest code:
// - image_records[c]: her model records in the image before Apply (costumes::ReadGuardState as SetUpSuits takes it
//   before Apply; the Extras boxes move lists, never records). 0 = unknown: nothing of hers counts as custom (Apply also
//   adds nothing to such a character: it cannot count her records).
// - applied: Apply's records (costumes::Applied, with `before` for a replacing extra, R253).
struct LoadFacts {
  std::array<uint32_t, kMaxCharacters> image_records{};
  std::vector<costumes::Applied> applied;
};
void SetLoadFacts(std::optional<LoadFacts> facts);
const LoadFacts* CapturedLoadFacts();  // nullptr when none was set

// A custom model (rule (b)): character c below kMaxCharacters, image_records[c] non-zero, model not 255 ("none" to the
// loader) and model at or past image_records[c], i.e. a record Apply appended on this PC. The image's records are the
// same on every PC, so a model the image's own list names is never custom on any PC.
bool IsCustomModel(uint8_t character, uint32_t model, const LoadFacts& facts);

// Rule (b): a model that is not custom is returned unchanged. A custom model with an Applied record of this character
// and model whose `before` is set (a replacing extra) gives `before`: the model that list entry held before Apply. Any
// other custom model (an appended costume's, or one with no record here) gives the character's first retail model:
// `first_listed()` (her list entry 0 as it stands: the boxes keep it) unless that is itself a replacing extra's model,
// which then gives its `before`. first_listed is called only on that branch (the hook reads guest memory in it).
uint32_t RedirectLoad(uint8_t character, uint32_t requested_model, const LoadFacts& facts,
                      const std::function<uint32_t()>& first_listed);

// Fix round 1 (R258): the costume lookup sub_82526B78(c, costume, variant) -> model, under RetailOnly. A model the
// lookup resolved that is a replacing extra's (IsCustomModel, and an Applied record of this character and model with
// `before` set) becomes `before`, the model that list entry held before Apply, so both PCs WANT the retail model and
// the load slot holds what the game wants. Any other model (retail, an appended costume's, 255) and every model with
// retail_only false are returned unchanged (outside rooms the hook is a pass-through). RedirectLoad stays the backstop.
uint32_t RetailLookup(uint8_t character, uint32_t model, bool retail_only, const LoadFacts& facts);

// ---- the fixed set (unlock parity plan Task 1): what every copy in a DOA ONLINE room offers on its select screens,
// from the image's own tables alone, never from a save or a received snapshot (the same bytes on both PCs). Pure, except
// the stored capture: SetRetailSelect (writes it) and CapturedRetailSelect (reads it). ----
inline constexpr size_t kGridCells = 24, kCellBytes = 40, kGridBytes = kGridCells * kCellBytes;  // 960
inline constexpr size_t kProfileChars = 23, kSnapshotBytes = 36;
inline constexpr uint8_t kAlpha152Char = 0x10, kRandomCellId = 0xFF;

struct RetailSelect {
  std::array<uint8_t, kGridBytes> cells{};            // the image's cells, 23 = the stand-in record
  std::array<uint8_t, kProfileChars> profile_char{};  // the image's profile index -> charId
};

// cells23: 23 * 40 bytes; stand_in: 40; profile_char: 23. Any other size: nullopt.
std::optional<RetailSelect> CaptureRetailSelect(std::span<const uint8_t> cells23, std::span<const uint8_t> stand_in,
                                                std::span<const uint8_t> profile_char);
// Once, before guest code; the same publication as SetRetailMax (nullopt clears).
void SetRetailSelect(std::optional<RetailSelect> select);
const RetailSelect* CapturedRetailSelect();  // nullptr when none

// True for a charId some cell holds (byte 0, below 25), except kAlpha152Char unless include_alpha152 is true.
bool FixedOpen(uint8_t character, const RetailSelect& s, bool include_alpha152 = false);
// Open: max.by_character[c]; not open: min(1, max); c >= max.count: 0.
uint8_t FixedCount(uint8_t character, const RetailSelect& s, const RetailMax& max, bool include_alpha152 = false);
// kGridBytes exactly, else untouched and false. Bytes 0..35 of each cell from s; state (be32 at +36): 3 for an open
// character or kRandomCellId, else 1. When include_alpha152 is true, cell 22 holds Alpha-152 (state 3) and cell 23
// holds Random (state 3).
bool WriteFixedGrid(std::span<uint8_t> grid, const RetailSelect& s, bool include_alpha152 = false);
// row[c] = FixedCount(c), any length; an entry past 255 is 0 (as ApplyRow).
void WriteFixedRow(std::span<uint8_t> row, const RetailSelect& s, const RetailMax& max);
// [2 + i] = FixedCount(profile_char[i]) when open, else 0; [25] = [26] = 1; every other byte untouched. False
// (untouched) unless kSnapshotBytes.
bool WriteFixedSnapshot(std::span<uint8_t> snap, const RetailSelect& s, const RetailMax& max);

// ---- Room select parity with per-player custom costume catalogs (Task 5) ----
// Open characters get catalog::TotalCountFor(cat, c, max.by_character[c]); Alpha-152 gets max.by_character[16]
// (retail costumes only, custom excluded) when include_alpha152 is true; non-open characters stay at FixedCount.
// Empty/null catalog produces retail unlock parity identically to WriteFixedRow.
void WriteRoomRow(std::span<uint8_t> row, const RetailSelect& s, const RetailMax& max, const catalog::Catalog* cat,
                  bool include_alpha152 = false);
// Shared-select remote count row (sub_82523C18): for open characters, uses catalog::TotalCountFor(cat, c, max[c]) when
// `cat` is available; otherwise preserves std::max(row[c], max[c]) so remote custom counts are never clamped down to
// retail while low saves are still raised to retail parity. Alpha-152 gets max[16] when include_alpha152 is true.
void WriteSharedRoomRow(std::span<uint8_t> row, const RetailSelect& s, const RetailMax& max,
                        const catalog::Catalog* cat, bool include_alpha152 = false);
// Outgoing room unlock snapshot (sub_82523A38): [2 + i] = catalog::TotalCountFor(own_cat, c, max[c]) when open
// (or max[16] for Alpha-152 when include_alpha152 is true), else 0; [25] = [26] = 1; other bytes untouched.
// Returns false unless snap.size() == kSnapshotBytes.
bool WriteRoomSnapshot(std::span<uint8_t> snap, const RetailSelect& s, const RetailMax& max,
                       const catalog::Catalog* own_cat, bool include_alpha152 = false);
// RANDOM costume pool inside a DOA ONLINE room: clamps `count` (capped at 255) to
// catalog::TotalCountFor(cat, character, max.by_character[character]), at least 1.
uint32_t RandomPoolForRoom(uint8_t character, uint32_t count, const RetailMax& max, const catalog::Catalog* cat);

// Shared-select slot (0..3) <-> room member index (0..N-1) mapping verified in dead_or_alive_4_recomp.20.cpp
// (sub_8253E7A8 / sub_8253E9B8) and .19.cpp (sub_82523B60). Returns -1 if out of range.
int SelectSlotForMember(int member, int active_members, bool swap, bool team1_two_players);
int MemberForSelectSlot(int slot, bool is_tag, bool swap, bool team0_two_players, bool team1_two_players);

// Pure local catalog builder from startup retail maxima, currently active Extras costume boxes, and startup applied
// custom costume items (colour slots, DOA2U outfits, DOAX2 swimsuits, format 1 library costumes). Excludes Alpha-152
// (kAlpha152Char) and computes shifted costume_index values whenever Extras boxes toggle.
struct LocalAppliedItem {
  uint8_t character = 0;
  uint32_t costume = 0;  // used directly for replaced entries; appended entries compute live index
  uint32_t model = 0;    // first_model
  bool replaced = false;
  uint8_t underwear = 1;
  uint8_t rows = 1;
  std::array<uint8_t, 20> identity{};
  uint8_t default_row = 0;
};
struct LocalExtrasFlags {
  bool helena_opera = false;
  bool kokoro_kimonos = false;
  bool christie_costume = false;
};
catalog::Catalog BuildLocalCatalog(const RetailMax& retail_max, const LocalExtrasFlags& extras,
                                   std::span<const LocalAppliedItem> applied);

struct FixedPick {
  uint8_t character;
  uint32_t costume;
};
// The game's loop (sub_82523638): up to 10000 tries, each one draw & 0x7FFFFFFF, % 24 -> cell; taken when its character
// is open AND its FixedCount is not 0 (never a division by 0); then ONE more draw & 0x7FFFFFFF, % FixedCount. Nothing
// taken: {5, 0} with no extra draw.
FixedPick FixedRandomPick(const RetailSelect& s, const RetailMax& max, const std::function<uint32_t()>& draw);
// Same loop as FixedRandomPick, but draws costumes from catalog::TotalCountFor(cat, c, max.by_character[c]) for open
// characters (Mode 3 main select RANDOM at lr == 0x82525914). Null/empty catalog matches FixedRandomPick identically.
FixedPick RoomRandomPick(const RetailSelect& s, const RetailMax& max, const catalog::Catalog* cat,
                         const std::function<uint32_t()>& draw);
// Return address of Mode 3 main select RANDOM inside sub_82525848 (dead_or_alive_4_recomp.39.cpp:7886).
inline constexpr uint32_t kMode3RandomReturn = 0x82525914u;
// Dispatches sub_82523638 inside a DOA ONLINE room:
// - lr == kMode3RandomReturn: Mode 3 main select RANDOM -> local room catalog + host_draw (HostDraw31, avoiding the
//   boot-timebase-seeded scene MT sub_8276B770).
// - any other lr (e.g. 0x825238A0 missing-fighter stand-in): retail-only FixedRandomPick + guest_draw.
FixedPick SelectStandInOrRandomPick(uint32_t lr, const RetailSelect& s, const RetailMax& max,
                                    const catalog::Catalog* cat, const std::function<uint32_t()>& host_draw,
                                    const std::function<uint32_t()>& guest_draw);

// Shared-select remote commit variant preservation (sub_82525848): decides the byte to write to
// kCommittedVariants[team*15+idx], or std::nullopt to keep what the game wrote.
// - If peer_cat has an entry for (character, costume), clamps `variant` to [0, max(1, U*R) - 1].
// - Otherwise, if costume >= retail_max[character] or costume >= local_max or written_byte == 0xFF, returns 0 to
//   clear any OOB var[char][costume] == 0 -> (0 - 1 = 0xFF) corruption.
// - Pure retail costumes within both maxima with a valid written_byte return std::nullopt.
std::optional<uint8_t> RemoteCommitVariant(const catalog::Catalog* peer_cat, const RetailMax& retail_max,
                                           uint8_t local_max, uint8_t character, uint8_t costume, int variant,
                                           uint8_t written_byte);

// Owner-canonical wire model for a remote peer's shared-select pick (character, costume, variant), as owned by that
// peer's XUID, so Host preserves the owner's model in room+254..261 for Packet 23 instead of broadcasting Host's own
// local/fill-in model. Pure retail or unknown entries return `fallback_model`.
uint8_t OwnerCanonicalModelForCostume(const catalog::Catalog* peer_cat, const RetailMax& retail_max, uint8_t character,
                                      uint8_t costume, uint8_t variant, uint8_t fallback_model);

// Common online match-fighter translation (sub_823E8AF8, runs identically on Host, Joiner, and Spectator):
// translates each active fighter's (owner_xuid, character, owner_model) from room+254..261 onto this PC's local model
// and computes MatchNeedsCustomSync consistently across all peers in the room.
struct MatchFighterSlot {
  uint64_t owner_xuid = 0;
  uint8_t character = 255;
  uint8_t owner_model = 255;
};
struct MatchResolution {
  std::array<uint8_t, 4> local_models{255, 255, 255, 255};
  bool needs_custom_sync = false;
};
MatchResolution ResolveMatchFighters(
    std::span<const MatchFighterSlot> slots, uint64_t own_xuid, const catalog::LocalIndex* local_idx,
    const std::function<std::optional<catalog::Catalog>(uint64_t owner_xuid)>& peer_catalog_for);

// Team Battle roster translation & active-bout MatchCustomSync (sub_825237A8, sub_823EE790, sub_823EDAE8, sub_823EE9B8;
// runs identically on Host, Joiner, and Spectator from Packet 19's pristine room+283..688 wire bytes):
// - Translates every valid slot (t in {0, 1}, i < min(team_counts[t], kTeamBattleMaxSlots)) onto this PC's local model.
// - Computes each team's active fighter index matching sub_823EE790 / sub_823EE870 (tc - rem, defaulting to 0 when both
//   team_remaining entries are 0 pre-match, or 255 when eliminated / empty).
// - Sets `needs_custom_sync` iff either currently active fighter wears a non-retail costume, ensuring symmetric
//   MatchCustomSync across Host, Joiner, and Spectator at match start and on every mid-match fighter transition.
inline constexpr size_t kTeamBattleMaxSlots = 15;
struct TeamBattleRoster {
  std::array<uint32_t, 2> team_counts{};
  std::array<uint32_t, 2> team_remaining{};
  std::array<std::array<MatchFighterSlot, kTeamBattleMaxSlots>, 2> slots{};
};
struct TeamBattleResolution {
  std::array<std::array<uint8_t, kTeamBattleMaxSlots>, 2> local_models = [] {
    std::array<std::array<uint8_t, kTeamBattleMaxSlots>, 2> a{};
    for (auto& row : a) row.fill(255u);
    return a;
  }();
  std::array<uint8_t, 2> active_index{255, 255};
  bool needs_custom_sync = false;
};
TeamBattleResolution ResolveTeamBattleRoster(
    const TeamBattleRoster& roster, uint64_t own_xuid, const catalog::LocalIndex* local_idx,
    const std::function<std::optional<catalog::Catalog>(uint64_t owner_xuid)>& peer_catalog_for);

uint64_t ParityDigest(std::span<const uint8_t> bytes);  // FNV-1a 64
bool FixedGridFits(uint32_t cell_count);                // == 24
uint8_t SwitchByte(bool retail_only, bool room_alpha152 = false, bool offline_alpha152 = true);

// Opens the Tag window: every 0 among the 17 bytes becomes 1; returns which (bit k = entry k was 0). Close puts 0 back
// ONLY at those that still read 1, so two overlapping windows never leave a byte open (the second changes none and
// restores none). A span that is not 17 long: nothing touched, 0 returned.
uint32_t OpenTagWindow(std::span<uint8_t> allowed17);
void CloseTagWindow(std::span<uint8_t> allowed17, uint32_t opened);

// B2: the host generator for the RANDOM rolls in a DOA ONLINE room (doa4_suits_hooks.cpp, the hook on sub_825211D0: the
// fair fighter and, under RetailOnly, the costume's draws). In a room only the resolving PC runs the resolver and the
// pick reaches the other PC, so the rolls need not match the other PC's and come from this process, not the game.
// 31 bits (top bit 0) from one per-process std::mt19937, behind a mutex (any guest thread may call it); the first call
// with the generator unseeded seeds it from std::random_device mixed with steady_clock::now().time_since_epoch()
// .count() (random_device throwing -> the clock value alone).
uint32_t HostDraw31();
// TEST SEAM (tests/host only; never called by game code): seeds the host generator under the same mutex and marks it
// seeded, so a later HostDraw31 never overwrites a test seed.
void SeedHostDrawForTest(uint32_t seed);

// TEST SEAM (tests/host only; never called by game code): every value of this file back to its initial state, except the
// host generator (HostDraw31), which it leaves alone: tests that need a sequence call SeedHostDrawForTest.
void ResetForTest();

}  // namespace doa4::rpo::gate
