// doa4_suits_hooks.cpp
//
// sub_823FE870(slot r3, character r4, model r5): the load request. The decision is
// costumes::DecideLoad (host-tested); this file only applies it and logs. A request is changed in
// two cases, both for a model that an old replay or a peer with a different import can ask for:
//  - the model is past the character's records: the loader (sub_823FE150) reads records[model]
//    unchecked, so it would load another character's files;
//  - the model is an empty costume slot: its body .tpr or .cat is a 16-byte placeholder in the
//    archives as the game reads them (a suit that is not imported here, so no overlay fills it),
//    and the loader would read the placeholder as a model.
// Either way the request gets her first listed costume instead. Model 255 is left alone: it
// means "none" to the loader, which then loads nothing. The costume lookup sub_82526B78 already
// clamps its own inputs.
//
// sub_82455E08(entry r3): one shell-pass ("fur") setup call; it reads entry+308, which only a
// body .cat's type-6 block sets (stage 1c: missing -> null read -> crash on the first fur draw).
// When it is null the setup call is skipped. That is all that is skipped: each caller's 8-pass
// loop (generated/default/dead_or_alive_4_recomp.12.cpp:34620-34640 and 35120-35140) still calls
// the draw routine sub_82783700 on every pass, with whatever state the previous pass left. What
// then shows on screen is not decided here; Task 10 (R2) judges it by photo. Both callers
// overwrite r3 after the call. DOA4_SUITS_NO_FUR_GUARD=1 turns the guard off (the positive
// control).
//
// The select screen's per-player count copy (doa4_costumes.h kCountCopy, u8[25] per player): the cursor, the list drawer
// and the random costume read it, so the suits are made selectable where it is WRITTEN, never at a reader. Two guest
// functions write it, both at the select screen (the log line names the thread):
// - sub_82525E80(r3 = select object, r4 = the player's struct, r6 = the player's row): from sub_82521478, the screen's
//   start-up (the only caller); after it fills the struct it copies the loaded profile's counts (P + 0x3FC2) into r6;
// - sub_82523C18(r3 = snapshot): from sub_82523E20 and sub_82524130, refills every row from the screen's snapshot of
//   the save (sub_82523A38).
// After each, the rows of the girls with suits are raised to what the list offers (costumes::VisibleCount). Only the
// copy changes, never the save. Not in a session (np_session's frame step writes the table's maximum, suits included, into the
// session's own save copy, so the count is already high; the same stand-in as
// SyncCostumeCounts: DOA4_EXTRAS_REQUEST marks a record run standing in for an offline game). One line, the first time a process
// fills the copy, says which it is.
// Test switch DOA4_SUITS_COUNT_TRACE=1, read once: logs every call of both writers with its thread, and at the list
// drawer checks that no girl with suits shows a copy below what the writers leave (a third writer would show there).
//
// sub_82537350 (the Tatami stage's rule) reads the table's maximum, which includes the suits: without a hook a save
// that earned Tatami would find it locked. With suits in the tables the rule is answered by unlocks::TatamiOpen, which
// leaves the suits out of the maximum; with none it is the game's own function. Test switch DOA4_SUITS_TATAMI_TRACE=1
// logs the game's answer beside ours.
//
// The fixed set of a DOA ONLINE room (real online, unlock parity plan Task 2; rpo_costume_gate.h (c)). Every copy in a room
// shows the same select screens, built from the image's own tables, whatever its save and its Extras boxes say; the save
// is never written. Each of these acts only under rpo::gate::RetailOnly() with both captures there (FixedIf), decided
// once at the hook's entry; otherwise a hook below is what it was, and a new one is the original call alone:
// - sub_82525E80, sub_82523C18 (above): after the count-copy rule, the fixed grid and row of the slot(s) filled, and in
//   the second the two stage flags;
// - sub_82521478(r3 = select object), the screen's start-up, which waits inside for its loads: before it the 24th cell's
//   switch, and with the online word set all four slots and their grid pointers (it calls the stage list before it fills
//   anything); after it the stage flags again;
// - sub_82523A38, which builds the snapshot this copy sends: the fixed snapshot over it;
// - sub_82537458, the stage list: the 17 "allowed in Tag" bytes read 1 for the length of the call;
// - sub_82524490, sub_82524540, sub_82537350, the stage rules: Nassau Station, Biolab Core and Tatami are open;
// - sub_82523638(r3 = mode, r4, r5, r6 = where the character, costume and model go), the stand-in pick for a missing
//   character: rpo::gate::FixedRandomPick with the game's own draws instead of the save's locks;
// - sub_82539538, the other picker's cursor step: the switch, as at sub_82521478; sub_8253A8D8, that picker's entry: one
//   log line.
// Outside a room one thing is left to do: with Alpha-152 applied at load the switch goes back to 1 (SyncSelectSwitch).
// The lines "[doa4][RPO] select parity" (at most 32 a kind) carry digests that both copies of a room must share. At
// sub_82521478, route=kept = the arrays as found at this start-up (before=); a local build in the same call logs its own
// route=local line. Test switch DOA4_ULP_PROBE=1, read once: outside rooms sub_82521478's hook logs the switch, the Tag
// bytes and cell 16.
//
// sub_82408398(r3 = charId) returns r3 = "her costume count >= her maximum" (a leaf; direct callers sub_824082F0 Story-clear
// unlock, sub_824C3238 award, sub_8249A710, sub_82408F60, sub_824C1E48, sub_824C5BD0). The maximum is the table's, which
// includes the suits, so with suits imported a girl at her own maximum is "not complete" and a Story clear or award would
// count++ her saved P+0x3FC2 up to the raised maximum. Offline with suits it answers by unlocks::CostumesComplete (her own
// maximum); in a session the original runs. Test switch DOA4_SUITS_COMPLETE_TRACE=1 logs the game's answer beside ours.
//
// Test switch DOA4_SUITS_SCENE=<entry>=<char>:#<costume>[,...] (ported from the stage-0 probe's
// DOA4_FORCE_SCENE): each attract scene's fighter entry gets that character in that costume, the
// costume resolved by the game's own lookup over the (patched) tables. Through np::TestSwitch, like the other switches that
// change guest state: in a session they count only with DOA4_NP_TEST_DIR set, so a player's environment cannot fork one peer.
//
// Costume-select labels past COS. 10 (doa4_suits_labels.h). The extended sheet-6 table (records
// 197..203 = COS. 11..17) is installed once at start-up by SetUpLabels; these hooks only steer ids:
// - sub_82528190(r3, select struct r4): the costume list drawer, one call per player per frame on
//   the select screen. With a table installed (InstallLabelTable) the original runs inside a
//   labels::ListingScope ("this thread is drawing the costume list"); no lock, no swap. Before that,
//   one 4-byte read checks that sheet 6's pointer word still names the installed table; if anything
//   ever changed it, a WARN is logged once and the drawer runs untouched (no rewrite: ids 197+ would
//   index past the original table). Everything the drawer reaches (16 functions down to
//   sub_823BF210 and sub_823B9C28) has no indirect call, no import and no wait, so the flag cannot
//   leak onto other work on this thread.
//   In a LOBBY process (InstallSelectWindow, costume limit plan Task 13) the hook never runs the original: our copy
//   (doa4_select_drawer.cpp) draws a 13-row window of the list, each row the "COS." button and its digits (records
//   204-253, Task 14 fix 1: the row tiled by parts) or, without the lobby table, the game's own label ids up to COS. 74; the same pointer check, WARN and
//   ListingScope apply. A match process keeps the path above unchanged.
// - sub_823BF210(r3, draw struct r4, r5): the sprite resolver. It reads the id at r4 + 4 at entry
//   (.7.cpp:52498/52508) and stores that same word into the queued 2D command (:52940/52942). While
//   the flag is set, ids 133..139 of sheet 6 are rewritten to 197..203 in the draw struct (a copy on
//   sub_823BB470's stack, r1 + 80) before the original runs, so the command carries the new id and
//   the frame flush resolves it through the extended table as well.
// Test switch DOA4_SUITS_LABEL_TRACE=1, read once at start: counts the rewrites and, in hooks on the
// flush's two sprite cases sub_823C1280 / sub_823C15E8 (command in r5, id at +32), the lookups of
// sheet-6 ids 197..203, with the threads seen; one INFO line once the list has been drawn 120 times
// (about a second of the select screen). Off, each trace hook is one branch on that flag.

#include "doa4_suits_hooks.h"

#include <xmmintrin.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <rex/logging/log_category.h>
#include <rex/memory.h>
#include <rex/platform/thread.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>

#include "doa4_acc_runtime.h"
#include "doa4_costume_filter.h"
#include "doa4_doa2u_select.h"
#include "doa4_quick_picker.h"
#include "doa4_random_costume.h"
#include "doa4_random_costume_slot.h"
#include "doa4_sdk.h"
#include "doa4_stage_tiers.h"
#include "doa4_suitconv_recipe.h"
#include "doa4_suits_bust.h"
#include "doa4_suits_labels.h"
#include "doa4_unlocks.h"
#include "generated/default/dead_or_alive_4_funcs.h"
#include "net/np_session.h"
#include "retail/rpo_addr.h"
#include "retail/rpo_catalog.h"
#include "retail/rpo_costume_gate.h"
#include "retail/rpo_live.h"
#include "rollback/rb_announce.h"

namespace doa4::ultrawide {  // doa4_ultrawide_copies.cpp: the original, or its ultrawide copy when a wide ratio runs
void Call_sub_823C1280(PPCContext& __restrict ctx, uint8_t* base);
void Call_sub_823C15E8(PPCContext& __restrict ctx, uint8_t* base);
}  // namespace doa4::ultrawide

REXCVAR_DECLARE(int32_t, doa4_bust_age);
REXCVAR_DECLARE(bool, doa4_bust_age_on);

extern "C" {
REX_EXTERN(__imp__sub_82373E50);
REX_EXTERN(__imp__sub_823701F0);
REX_EXTERN(__imp__sub_823FE870);
REX_EXTERN(__imp__sub_823FE9D0);
REX_EXTERN(__imp__sub_823FE150);
REX_EXTERN(__imp__sub_82401FE0);
REX_EXTERN(__imp__sub_82404E20);
REX_EXTERN(__imp__sub_82791B50);
REX_EXTERN(__imp__sub_829BB5D0);
REX_EXTERN(__imp__sub_82455E08);
REX_EXTERN(__imp__sub_823841D0);
REX_EXTERN(__imp__sub_82528190);
REX_EXTERN(__imp__sub_82525E80);
REX_EXTERN(__imp__sub_82523C18);
REX_EXTERN(__imp__sub_82537350);
REX_EXTERN(__imp__sub_82408398);
REX_EXTERN(__imp__sub_823BF210);
REX_EXTERN(__imp__sub_823C1280);
REX_EXTERN(__imp__sub_823C15E8);
REX_EXTERN(__imp__sub_825211D0);
REX_EXTERN(__imp__sub_82526B78);
REX_EXTERN(__imp__sub_82521478);
REX_EXTERN(__imp__sub_82522F88);
REX_EXTERN(__imp__sub_82523120);
REX_EXTERN(__imp__sub_82523638);
REX_EXTERN(__imp__sub_825237A8);
REX_EXTERN(__imp__sub_82523A38);
REX_EXTERN(__imp__sub_82524490);
REX_EXTERN(__imp__sub_82524540);
REX_EXTERN(__imp__sub_825267D0);
REX_EXTERN(__imp__sub_82526AF8);
REX_EXTERN(__imp__sub_823E8AF8);
REX_EXTERN(__imp__sub_823ED878);
REX_EXTERN(__imp__sub_82537458);
REX_EXTERN(__imp__sub_82527210);
REX_EXTERN(__imp__sub_82539538);
REX_EXTERN(__imp__sub_825399A8);
REX_EXTERN(__imp__sub_82539DF0);
REX_EXTERN(__imp__sub_8253A160);
REX_EXTERN(__imp__sub_8253A590);
REX_EXTERN(__imp__sub_8253A6C0);
REX_EXTERN(__imp__sub_8253A8D8);
REX_EXTERN(__imp__sub_8253E440);
// doa4_doa2u_hooks.cpp: the DOA2U half of the costume lookup's one hook (sub_82526B78 below); it may set ctx.r5.
// C linkage (this block), defined extern "C" there.
void doa4_doa2u_preview_lookup_args(PPCContext& ctx, uint8_t* base);
}

namespace doa4::select_drawer {
// doa4_select_drawer.cpp: our copy of sub_82528190, drawing the costume list as a 13-row window (Task 13).
void Draw(PPCContext& ctx, uint8_t* base, select_window::Mode mode, const labels::DigitInk* ink);
}  // namespace doa4::select_drawer

namespace {

doa4::costumes::GuardState g_state_storage;  // written before guest code, read after
std::atomic<const doa4::costumes::GuardState*> g_state{nullptr};
std::atomic<int> g_model_logs{0};
// DOA4_LIBRARY_TEST_FORCE (InstallLibraryForce): written once before guest code, read after; off unless installed.
std::array<uint8_t, doa4::costumes::kCharCount> g_force_storage{};
std::atomic<bool> g_force_on{false};
std::atomic<int> g_force_logs{0};
std::atomic<uint64_t> g_fur_skips{0};

uint32_t Be32(uint8_t* base, uint32_t a) { return rex::memory::load_and_swap<uint32_t>(base + a); }
uint16_t Be16(uint8_t* base, uint32_t a) { return rex::memory::load_and_swap<uint16_t>(base + a); }
void PutBe16(uint8_t* base, uint32_t a, uint16_t v) {
  DOA4_RB_ANNOUNCE(base + a, 2);
  rex::memory::store_and_swap<uint16_t>(base + a, v);
}
void PutBe32(uint8_t* base, uint32_t a, uint32_t v) {
  DOA4_RB_ANNOUNCE(base + a, 4);
  rex::memory::store_and_swap<uint32_t>(base + a, v);
}

std::array<std::atomic<bool>, doa4::costumes::kLoadSlotCount> g_slot_is_preview{};
std::array<uint64_t, doa4::costumes::kLoadSlotCount> g_slot_loaded_acc_gen{};
std::array<bool, doa4::costumes::kLoadSlotCount> g_slot_was_dyn{};
std::array<std::optional<std::pair<uint16_t, uint16_t>>, doa4::costumes::kLoadSlotCount> g_slot_active_dyn{};

bool FurGuardOn() {
  static const bool on = [] {
    const char* env = doa4::np::TestSwitch("DOA4_SUITS_NO_FUR_GUARD");  // changes guest state: not a player's to set online
    const bool off = env && env[0] == '1';
    if (off) REXLOG_WARN("[doa4][SUITS] test: fur guard OFF (DOA4_SUITS_NO_FUR_GUARD=1)");
    return !off;
  }();
  return on;
}

struct SceneForce {
  uint32_t entry, character, costume;
};

uint32_t ParseNum(std::string_view s) {
  uint32_t v = 0;
  const bool hex = s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
  for (char c : hex ? s.substr(2) : s) {
    const int d = (c >= '0' && c <= '9') ? c - '0'
                  : (hex && c >= 'a' && c <= 'f') ? c - 'a' + 10
                  : (hex && c >= 'A' && c <= 'F') ? c - 'A' + 10
                                                  : -1;
    if (d < 0) break;
    v = v * (hex ? 16 : 10) + uint32_t(d);
  }
  return v;
}

const std::vector<SceneForce>& Forces() {
  static const std::vector<SceneForce> forces = [] {
    std::vector<SceneForce> out;
    const char* env = doa4::np::TestSwitch("DOA4_SUITS_SCENE");  // changes guest state: not a player's to set online
    if (!env) return out;
    std::string_view rest(env);
    while (!rest.empty()) {
      const size_t comma = rest.find(',');
      const std::string_view item = rest.substr(0, comma);
      const size_t eq = item.find('='), colon = item.find(":#");
      if (eq != std::string_view::npos && colon != std::string_view::npos && colon > eq) {
        out.push_back({ParseNum(item.substr(0, eq)), ParseNum(item.substr(eq + 1, colon - eq - 1)),
                       ParseNum(item.substr(colon + 2))});
        REXLOG_INFO("[doa4][SUITS] test: scene entry {} -> charId {:#x} costume #{}", out.back().entry,
                    out.back().character, out.back().costume);
      }
      if (comma == std::string_view::npos) break;
      rest.remove_prefix(comma + 1);
    }
    return out;
  }();
  return forces;
}

doa4::costumes::SuitCounts g_suit_counts;  // written before guest code, read after
std::atomic<bool> g_suit_counts_on{false};
std::atomic<int> g_count_logs{0};

const bool g_count_trace = [] {
  const char* env = std::getenv("DOA4_SUITS_COUNT_TRACE");
  return env && env[0] == '1';
}();

// Not in a session: np_session's frame step writes the table's maximum there (CostumeMax::kTable; a record run with DOA4_EXTRAS_REQUEST stands in for offline; through
// TestSwitch, so a player's environment cannot make one peer of a session raise its copy alone).
bool CountCopyStandIn() {
  static const bool stand_in = doa4::np::TestSwitch("DOA4_EXTRAS_REQUEST") != nullptr;
  return stand_in;
}
bool CountCopyOffline() { return CountCopyStandIn() || !doa4::np::Active(); }

const char* GirlName(uint32_t character) {
  switch (character) {
    case 1: return "Tina";
    case 5: return "Kasumi";
    case 7: return "Helena";
    case 10: return "Kokoro";
    case 12: return "Leifang";
    case 13: return "Ayane";
    case 15: return "Lisa";
    case 20: return "Christie";
    case 21: return "Hitomi";
    default: return nullptr;
  }
}

void RaiseRow(uint8_t* base, uint32_t row, const char* writer, uint32_t player) {
  if (!g_suit_counts_on.load(std::memory_order_acquire) || !CountCopyOffline()) return;
  const doa4::GuestBytes guest{[base](uint32_t address) { return base[address]; },
                               [base](uint32_t address, uint8_t value) { DOA4_RB_ANNOUNCE(base + address, 1); base[address] = value; }};
  const std::vector<doa4::costumes::Raised> raised = doa4::costumes::RaiseCountRow(guest, row, g_suit_counts);
  if (g_count_trace && g_count_logs.fetch_add(1, std::memory_order_relaxed) < 60) {
    REXLOG_INFO("[doa4][SUITS] count copy: {} wrote player {} row {:#x} on thread {}; {} girl(s) raised", writer, player,
                row, rex::platform::GetCallerSystemThreadID(), raised.size());
  }
  static std::mutex seen_mutex;
  static std::set<uint32_t> seen;  // (character, save, shows): one line per distinct raise, not one per frame
  for (const doa4::costumes::Raised& r : raised) {
    {
      std::lock_guard<std::mutex> lock(seen_mutex);
      if (!seen.insert((uint32_t(r.character) << 16) | (uint32_t(r.save) << 8) | r.shows).second) continue;
    }
    const char* name = GirlName(r.character);
    if (name) {
      REXLOG_INFO("[doa4][SUITS] suits: {} shows {} of {} (save {}) [{}, player {}, thread {}]", name, r.shows, r.of,
                  r.save, writer, player, rex::platform::GetCallerSystemThreadID());
    } else {
      REXLOG_INFO("[doa4][SUITS] suits: charId {:#x} shows {} of {} (save {}) [{}, player {}, thread {}]", r.character,
                  r.shows, r.of, r.save, writer, player, rex::platform::GetCallerSystemThreadID());
    }
  }
}

// Real online Task 21 (rpo_costume_gate.h): the table the rule clamps by. Empty before (or without) the capture; only a
// DOA ONLINE room makes the rule read it (RetailOnly is false outside rooms, and an online start needs the capture).
const doa4::rpo::gate::RetailMax& RetailMaxOrNone() {
  static const doa4::rpo::gate::RetailMax kNone{};
  const doa4::rpo::gate::RetailMax* m = doa4::rpo::gate::CapturedRetailMax();
  return m ? *m : kNone;
}

// The windowed list (Task 13): switched on once before guest code runs; `g_random_slot` gates the appended RANDOM row
// independently so Direct-IP match/record/replay processes can use the 13-row window + second-list colour picker while
// keeping RANDOM off even when np::Online() is false.
std::atomic<bool> g_select_window{false};
std::atomic<bool> g_random_slot{false};

// Per-character RANDOM costume slot: enabled only when the 13-row select window was installed with random_slot == true
// and not in a legacy direct-netplay online session.
bool RandomCostumeSlotEnabled() {
  return !doa4::np::Online() && g_select_window.load(std::memory_order_acquire) &&
         g_random_slot.load(std::memory_order_acquire);
}

void AppendRandomRowToCountRow(std::span<uint8_t> row) {
  if (!RandomCostumeSlotEnabled()) return;
  for (uint8_t& c : row) {
    if (c > 0) c = uint8_t(doa4::random_costume_slot::ListCountWithRandom(c));
  }
}

void AppendRoomRandomRow(std::span<uint8_t> row, const doa4::rpo::gate::RetailSelect& select, bool room_alpha) {
  if (!RandomCostumeSlotEnabled()) return;
  for (size_t i = 0; i < row.size(); ++i) {
    if (i < doa4::costumes::kCharCount && doa4::rpo::gate::FixedOpen(uint8_t(i), select, room_alpha) && row[i] > 0) {
      row[i] = uint8_t(doa4::random_costume_slot::ListCountWithRandom(row[i]));
    }
  }
}

// One count-copy row after its writer, by the gate's rule (ApplyRow): outside a DOA ONLINE room RaiseRow as before and
// nothing else; in one, no raise and every entry cut to the image's own maximum of that character, so both PCs offer the
// same retail costumes whatever each has installed. In a room, the first 32 rows written log one line each.
void WriteCountRow(uint8_t* base, uint32_t row, const char* writer, uint32_t player) {
  const bool retail_only = doa4::rpo::gate::RetailOnly();
  std::array<uint8_t, doa4::costumes::kCountCopyRow> before{};
  if (retail_only) std::copy_n(base + row, before.size(), before.begin());
  DOA4_RB_ANNOUNCE(base + row, doa4::costumes::kCountCopyRow);
  const std::span<uint8_t> row_span(base + row, doa4::costumes::kCountCopyRow);
  doa4::rpo::gate::ApplyRow(row_span, RetailMaxOrNone(), retail_only,
                            [&](std::span<uint8_t>) { RaiseRow(base, row, writer, player); });
  if (retail_only) {
    static std::atomic<int> logs{0};
    if (logs.fetch_add(1, std::memory_order_relaxed) < 32) {
      uint32_t lowered = 0;
      for (uint32_t c = 0; c < doa4::costumes::kCountCopyRow; ++c) lowered += base[row + c] != before[c] ? 1 : 0;
      REXLOG_INFO("[doa4][RPO] count copy: room parity: {} wrote player {} row {:#x}; {} entries lowered to the retail maximum (thread {})",
                  writer, player, row, lowered, rex::platform::GetCallerSystemThreadID());
    }
  }
  AppendRandomRowToCountRow(row_span);
}

// ---- the fixed set of a DOA ONLINE room (unlock parity plan Task 2; the header comment above)
namespace gate = doa4::rpo::gate;

constexpr uint32_t kSelectSlots = doa4::costumes::kCountCopyPlayers;  // 0..3, watchers too
constexpr uint32_t kSelectGrids = 0x83102100;     // 24 cells of 40 bytes per slot; the rows (kCountCopy) follow at once
constexpr uint32_t kBiolabFlags = 0x831030DC;     // u8[4]: Biolab Core open
constexpr uint32_t kGridPairs = 0x83103188;       // per slot be32 grid address, be32 cell count
constexpr uint32_t kTatamiFlags = 0x83103214;     // u8[4]: Tatami open
constexpr uint32_t kSelectSnapshot = 0x831035B0;  // 36 bytes: what this copy sends of its unlocks
constexpr uint32_t kOnlineWord = 0x8310B784;      // 0: the game takes the select screen for an offline one
constexpr uint32_t kTagAllowed = 0x82C32AF9;      // 17 bytes, 16 apart: the stage may be picked in Tag
constexpr uint32_t kTagStages = 17, kTagStride = 16;
constexpr int kParityLines = 32;

// Verified DOA ONLINE room & shared-select guest addresses (Task 5 recon):
constexpr uint32_t kRoomBase = 0x833FBF68;           // room struct global
constexpr uint32_t kRoomModeOffset = 4;              // u8: 2 = Mode 3 (private select), 3 = single, else tag
constexpr uint32_t kRoomSwapOffset = 53;             // u8 bit 0: host/joiner side swap
constexpr uint32_t kRoomMemberCountOffset = 58;      // be32 (read as hi u16 +58, lo u16 +60)
constexpr uint32_t kRoomMembersOffset = 62;          // 16 x 12 bytes: +0..7 be64 xuid, +8 charId, +9 model
constexpr uint32_t kRoomMemberStride = 12;
constexpr uint32_t kRoomRosterTeamCounts = 283;      // unaligned be32[2] at room+283, room+287 (Mode 3 roster)
constexpr uint32_t kRoomRosterTeamRemaining = 291;   // unaligned be32[2] at room+291, room+295 (Team Battle remaining)
constexpr uint32_t kRoomRosterEntries = 299;         // 2 teams x 15 slots x 13 bytes (+0..7 xuid, +11 char, +12 model)
constexpr uint32_t kRoomRosterTeamStride = 195;
constexpr uint32_t kRoomRosterSlotStride = 13;
constexpr uint32_t kRoomActiveFightersOffset = 254;  // 4 x {u8 charId, u8 model} at room+254..261 (Packet 23)
constexpr uint32_t kGameModeByte = 0x82FCC93B;       // u8: -14021(0x82FD0000); 8 = Team Battle (recomp.20.cpp:18643)
constexpr uint32_t kIsTagByte = 0x8303683A;          // u8: non-zero in Tag
constexpr uint32_t kTeam2pBytes = 0x830318F0;        // u8[2]: bit 0 = 2 human players on team 0 / team 1
constexpr uint32_t kTeamBattleTable = 0x83033A18;    // 2 x 46 bytes: +0 count, +1..15 chars, +16..30 models
constexpr uint32_t kTeamBattleActiveTable = 0x830AD108;  // 2 x 77 bytes: +0..74 = 15 x 5 {char, model, ...}, +75 idx
constexpr uint32_t kTeamBattleState = 0x830ACF84;    // +2 = sub_823EE9B8 state (0..3)
constexpr uint32_t kSavedOnlineCostume = 0x83101F12; // u8: last-picked online costume written by sub_82522F88
constexpr uint32_t kCommittedTeamCounts = 0x83103064; // u8[2]: committed slot counts for team 0 / team 1
constexpr uint32_t kCommittedCharacters = 0x83103074; // u8[2][15]: committed character IDs
constexpr uint32_t kCommittedCostumes = 0x831030BC;   // u8[2][15]: committed costumes (0xFE = RANDOM sentinel)
constexpr uint32_t kCommittedVariants = 0x8310321C;  // u8[2][15]: committed variant (or confirm button for 0xFE)

uint32_t Be32Bytes(const uint8_t* base, uint32_t a) {
  return (uint32_t(base[a]) << 24) | (uint32_t(base[a + 1]) << 16) | (uint32_t(base[a + 2]) << 8) |
         uint32_t(base[a + 3]);
}

uint64_t Be64Bytes(const uint8_t* base, uint32_t a) {
  uint64_t v = 0;
  for (uint32_t i = 0; i < 8; ++i) v = (v << 8) | uint64_t(base[a + i]);
  return v;
}

uint32_t GuestBe32(const doa4::GuestBytes& g, uint32_t a) {
  return (uint32_t(g.Read(a)) << 24) | (uint32_t(g.Read(a + 1)) << 16) | (uint32_t(g.Read(a + 2)) << 8) |
         uint32_t(g.Read(a + 3));
}

uint64_t GuestBe64(const doa4::GuestBytes& g, uint32_t a) {
  uint64_t v = 0;
  for (uint32_t i = 0; i < 8; ++i) v = (v << 8) | uint64_t(g.Read(a + i));
  return v;
}

bool InSharedRoomSelect(const uint8_t* base) {
  return gate::InRoom() && Be32Bytes(base, kOnlineWord) != 0 && base[kRoomBase + kRoomModeOffset] != 2;
}

bool InSharedRoomSelectGuest(const doa4::GuestBytes& g) {
  return gate::InRoom() && GuestBe32(g, kOnlineWord) != 0 && g.Read(kRoomBase + kRoomModeOffset) != 2;
}

struct SlotOwner {
  bool known = false;
  bool is_local = false;
  uint64_t xuid = 0;
  uint32_t peer_number = 0;  // non-zero when known && !is_local and XUID decodes to a valid RPO player number
};

SlotOwner SharedSelectSlotOwnerFrom(bool is_tag, bool swap, bool team0_2p, bool team1_2p, uint32_t member_count,
                                    const std::function<uint64_t(uint32_t)>& read_xuid, int slot) {
  const int member = gate::MemberForSelectSlot(slot, is_tag, swap, team0_2p, team1_2p);
  if (member < 0 || uint32_t(member) >= member_count || uint32_t(member) >= 16u) return {};
  const uint64_t xuid = read_xuid(uint32_t(member));
  if (xuid == 0) return {};
  const uint64_t own_xuid = doa4::rpo::live::Xuid();
  if (own_xuid != 0 && xuid == own_xuid) return {true, true, xuid, 0};
  const std::optional<uint32_t> num = doa4::rpo::NumberOfXuid(xuid);
  return {true, false, xuid, num.value_or(0)};
}

SlotOwner SharedSelectSlotOwner(const uint8_t* base, int slot) {
  if (slot < 0 || slot >= 4 || !InSharedRoomSelect(base)) return {};
  return SharedSelectSlotOwnerFrom(
      base[kIsTagByte] != 0, (base[kRoomBase + kRoomSwapOffset] & 1u) != 0, (base[kTeam2pBytes] & 1u) != 0,
      (base[kTeam2pBytes + 1] & 1u) != 0, Be32Bytes(base, kRoomBase + kRoomMemberCountOffset),
      [base](uint32_t m) { return Be64Bytes(base, kRoomBase + kRoomMembersOffset + m * kRoomMemberStride); }, slot);
}

SlotOwner SharedSelectSlotOwnerGuest(const doa4::GuestBytes& g, int slot) {
  if (slot < 0 || slot >= 4 || !InSharedRoomSelectGuest(g)) return {};
  return SharedSelectSlotOwnerFrom(
      g.Read(kIsTagByte) != 0, (g.Read(kRoomBase + kRoomSwapOffset) & 1u) != 0, (g.Read(kTeam2pBytes) & 1u) != 0,
      (g.Read(kTeam2pBytes + 1) & 1u) != 0, GuestBe32(g, kRoomBase + kRoomMemberCountOffset),
      [&g](uint32_t m) { return GuestBe64(g, kRoomBase + kRoomMembersOffset + m * kRoomMemberStride); }, slot);
}

std::optional<doa4::rpo::catalog::Catalog> LocalCatalogCopy() {
  const auto idx = doa4::rpo::live::LocalCatalogIndex();
  if (!idx) return std::nullopt;
  return idx->catalog;
}

// Returns the catalog governing select slot `slot` in a DOA ONLINE room (peer catalog for a remote shared-select
// slot, local catalog for local slots and Mode 3 private select).
std::optional<doa4::rpo::catalog::Catalog> CatalogForRoomSlot(const uint8_t* base, int slot) {
  if (InSharedRoomSelect(base)) {
    const SlotOwner owner = SharedSelectSlotOwner(base, slot);
    if (owner.known && !owner.is_local) {
      return owner.peer_number ? doa4::rpo::live::MemberCatalogCopy(owner.peer_number) : std::nullopt;
    }
    if (owner.known && owner.is_local) return LocalCatalogCopy();
    return std::nullopt;
  }
  return LocalCatalogCopy();
}

// Thread-local collector active while sub_82523120 resolves shared-select fighters so sub_82526B78 can report every
// active fighter's ResolvedPick for MatchNeedsCustomSync.
thread_local std::vector<doa4::rpo::catalog::ResolvedPick>* tls_shared_match_picks = nullptr;
thread_local std::array<uint8_t, 4>* tls_shared_owner_models = nullptr;

bool IsRoomHost(PPCContext& ctx, uint8_t* base) {
  const PPCContext saved = ctx;
  const unsigned csr = _mm_getcsr();
  sub_8243C3B0(ctx, base);
  const bool is_host = ctx.r3.s32 == 1;
  ctx = saved;
  _mm_setcsr(csr);
  return is_host;
}

// Both captures, or neither (a hook then does what it does outside a room).
struct Fixed {
  const gate::RetailSelect* select = nullptr;
  const gate::RetailMax* max = nullptr;
  explicit operator bool() const { return select != nullptr && max != nullptr; }
};
Fixed FixedIf(bool retail_only) {
  if (!retail_only) return {};
  const Fixed f{gate::CapturedRetailSelect(), gate::CapturedRetailMax()};
  return f ? f : Fixed{};
}

constexpr uint32_t GridOf(uint32_t slot) { return kSelectGrids + slot * uint32_t(gate::kGridBytes); }
constexpr uint32_t RowOf(uint32_t slot) { return doa4::costumes::kCountCopy + slot * doa4::costumes::kCountCopyRow; }

uint32_t SelectStructListCount(const uint8_t* base, uint32_t select_struct, uint32_t character) {
  if (character >= doa4::costumes::kCharCount) return 0;
  const uint32_t count_row = base[select_struct + 8u];
  if (count_row >= doa4::costumes::kCountCopyPlayers) return 0;
  return base[doa4::costumes::kCountCopy + count_row * doa4::costumes::kCountCopyRow + character];
}

uint8_t RetailMaxForCharacter(const uint8_t* base, uint8_t character) {
  if (character >= doa4::costumes::kCharCount) return 0;
  const uint8_t captured = doa4::random_costume_slot::RetailMaxOf(character);
  if (captured > 0) return captured;
  const gate::RetailMax& rm = RetailMaxOrNone();
  if (character < rm.count && rm.by_character[character] > 0) return rm.by_character[character];
  return base[doa4::costumes::kMaxTable + character];
}

uint8_t LiveRetailVarCount(const uint8_t* base, uint8_t character, uint8_t costume) {
  if (character >= doa4::costumes::kCharCount) return 1;
  const uint8_t cur_max = base[doa4::costumes::kMaxTable + character];
  if (costume >= cur_max) return 1;
  const uint32_t var_ptr = Be32Bytes(base, doa4::costumes::kVarTable + 4u * uint32_t(character));
  if (var_ptr == 0) return 1;
  const uint8_t v = base[var_ptr + costume];
  return v >= 1 ? v : uint8_t(1);
}

void WriteFixedGridRow(uint8_t* base, uint32_t grid, uint32_t row, const Fixed& f,
                       const doa4::rpo::catalog::Catalog* cat = nullptr) {
  const bool room_alpha = gate::RoomAlpha152();
  DOA4_RB_ANNOUNCE(base + grid, gate::kGridBytes);
  gate::WriteFixedGrid(std::span<uint8_t>(base + grid, gate::kGridBytes), *f.select, room_alpha);
  DOA4_RB_ANNOUNCE(base + row, doa4::costumes::kCountCopyRow);
  const std::span<uint8_t> row_span(base + row, doa4::costumes::kCountCopyRow);
  gate::WriteRoomRow(row_span, *f.select, *f.max, cat, room_alpha);
  AppendRoomRandomRow(row_span, *f.select, room_alpha);
}

void OpenStageFlags(uint8_t* base, uint32_t slot) {
  DOA4_RB_ANNOUNCE(base + kTatamiFlags + slot, 1);
  base[kTatamiFlags + slot] = 1;
  DOA4_RB_ANNOUNCE(base + kBiolabFlags + slot, 1);
  base[kBiolabFlags + slot] = 1;
}

void WriteFixedSlot(uint8_t* base, uint32_t slot, const Fixed& f, const doa4::rpo::catalog::Catalog* cat = nullptr) {
  WriteFixedGridRow(base, GridOf(slot), RowOf(slot), f, cat);
  OpenStageFlags(base, slot);
}

uint64_t GridRowDigest(const uint8_t* base, uint32_t grid, uint32_t row) {
  std::array<uint8_t, gate::kGridBytes + doa4::costumes::kCountCopyRow> bytes;
  std::copy_n(base + row, doa4::costumes::kCountCopyRow, std::copy_n(base + grid, gate::kGridBytes, bytes.begin()));
  return gate::ParityDigest(bytes);
}

// The four grids, the four rows, the four Tatami flags, the four Biolab flags, in that order.
uint64_t AllSlotsDigest(const uint8_t* base) {
  constexpr size_t kGridsBytes = kSelectSlots * gate::kGridBytes;
  constexpr size_t kRowsBytes = kSelectSlots * doa4::costumes::kCountCopyRow;
  std::array<uint8_t, kGridsBytes + kRowsBytes + 2 * kSelectSlots> bytes;
  auto at = std::copy_n(base + kSelectGrids, kGridsBytes, bytes.begin());
  at = std::copy_n(base + doa4::costumes::kCountCopy, kRowsBytes, at);
  at = std::copy_n(base + kTatamiFlags, kSelectSlots, at);
  std::copy_n(base + kBiolabFlags, kSelectSlots, at);
  return gate::ParityDigest(bytes);
}

bool TakeParityLine(std::atomic<int>& taken) { return taken.fetch_add(1, std::memory_order_relaxed) < kParityLines; }

// The online word, this copy's slot and the select mode as the game reads them. Two guest calls: every register and the
// hardware's float control word as they were (np_det_middleware.cpp CriPass).
struct RoomReads {
  uint32_t word = 0;
  int32_t slot = 0, mode = 0;
};
RoomReads ReadRoom(PPCContext& ctx, uint8_t* base) {
  const PPCContext saved = ctx;
  const unsigned csr = _mm_getcsr();
  RoomReads r;
  r.word = Be32(base, kOnlineWord);
  sub_8243C3B0(ctx, base);
  r.slot = ctx.r3.s32;
  sub_8253E3C8(ctx, base);
  r.mode = ctx.r3.s32;
  ctx = saved;
  _mm_setcsr(csr);
  return r;
}

uint32_t Cell16State(uint8_t* base) { return Be32(base, GridOf(0) + 16 * uint32_t(gate::kCellBytes) + 36); }

void LogParity(uint8_t* base, const char* function, const char* route, const RoomReads& room, uint64_t before) {
  REXLOG_INFO("[doa4][RPO] select parity: {} route={} word={} slot={} mode={} before={:016x} after={:016x} c16={} c22={} "
              "sw={} thread={}",
              function, route, room.word, room.slot, room.mode, before, AllSlotsDigest(base), Cell16State(base),
              uint32_t(base[GridOf(0) + 22 * uint32_t(gate::kCellBytes)]),
              uint32_t(base[doa4::suits::kSelectSwitch]), rex::platform::GetCallerSystemThreadID());
}

// A room whose online word is 0: the game's own tests then read this save inline (F11's Biolab branch). Once a function.
void WarnWordZero(std::atomic<bool>& warned, const char* function) {
  if (warned.exchange(true)) return;
  REXLOG_WARN("[doa4][RPO] select parity: {} in a DOA ONLINE room with the online word 0: it reads this save's stage "
              "unlocks thread={}",
              function, rex::platform::GetCallerSystemThreadID());
}

std::function<bool(uint8_t)> g_switch_writer_storage;  // written before guest code, called after
std::atomic<bool> g_switch_writer_on{false};
std::atomic<bool> g_offline_alpha152{true};

// The 24th cell's switch: follows room Alpha-152 inside a room and offline Alpha-152 outside.
void SyncSelectSwitch(uint8_t* base, bool retail_only) {
  if (!g_switch_writer_on.load(std::memory_order_acquire)) return;
  const bool room_alpha = retail_only && gate::RoomAlpha152();
  const uint8_t want = gate::SwitchByte(retail_only, room_alpha, g_offline_alpha152.load(std::memory_order_acquire));
  if (base[doa4::suits::kSelectSwitch] == want) return;
  g_switch_writer_storage(want);
}

bool UlpProbeOn() {
  static const bool on = [] {
    const char* env = std::getenv("DOA4_ULP_PROBE");
    return env && env[0] == '1';
  }();
  return on;
}

// Trace only: at the list drawer, a girl with suits whose copy is set (non-zero) but below what the writers leave.
void CheckRowsAtDrawer(uint8_t* base) {
  static std::atomic<int> reports{0};
  for (uint32_t p = 0; p < doa4::costumes::kCountCopyPlayers; ++p) {
    const uint32_t row = doa4::costumes::kCountCopy + p * doa4::costumes::kCountCopyRow;
    for (uint32_t c = 0; c < doa4::costumes::kCharCount; ++c) {
      if (g_suit_counts[c] == 0 || base[row + c] == 0) continue;
      const uint8_t of = base[doa4::costumes::kMaxTable + c];
      const uint32_t expected =
          RandomCostumeSlotEnabled() ? doa4::random_costume_slot::ListCountWithRandom(of) : uint32_t(of);
      if (base[row + c] < expected && reports.fetch_add(1, std::memory_order_relaxed) < 8) {
        REXLOG_WARN("[doa4][SUITS] count copy: at the list drawer player {} charId {:#x} shows {} of {} (expected {}): a writer was missed",
                    p, c, base[row + c], of, expected);
      }
    }
  }
}

std::atomic<uint32_t> g_label_table{0};
std::atomic<bool> g_label_table_lost{false};  // the pointer word stopped naming the table (WARN once)
std::atomic<uint32_t> g_label_records{0};      // records in the installed table (Task 14 fix 1: 254 in a lobby)
// The windowed list (Task 13): ink copied before g_select_window is switched on.
doa4::labels::DigitInk g_window_ink_storage{};
std::atomic<const doa4::labels::DigitInk*> g_window_ink{nullptr};

// DOA4_SUITS_LABEL_TRACE=1. Read during static initialisation, before any guest code; the trace
// hooks only branch on it.
const bool g_label_trace = [] {
  const char* env = std::getenv("DOA4_SUITS_LABEL_TRACE");
  return env && env[0] == '1';
}();

constexpr uint64_t kTraceReportAfter = 120;  // list draws before the INFO line

struct LabelTrace {
  std::mutex mutex;  // trace runs only
  uint64_t lists = 0;
  uint64_t rewrites = 0;            // resolver calls whose id was rewritten 133..139 -> 197..203
  uint64_t flush[2] = {0, 0};       // flush lookups of sheet-6 ids 197..203: sub_823C1280, sub_823C15E8
  std::set<uint32_t> list_threads;  // threads that drew the costume list (first 8)
  std::set<uint32_t> flush_threads;  // threads that flushed a new id (first 8)
};
LabelTrace g_trace;

std::string Threads(const std::set<uint32_t>& threads) {
  std::string out;
  for (uint32_t t : threads) out += (out.empty() ? "" : ", ") + std::to_string(t);
  return out.empty() ? std::string("none") : out;
}

void TraceRewrite() {
  std::lock_guard<std::mutex> lock(g_trace.mutex);
  ++g_trace.rewrites;
}

void TraceFlush(int which, uint32_t id) {
  const uint32_t first = (doa4::labels::kSheet << 16) | doa4::labels::kFirstNewLabel;
  if (id < first || id >= first + doa4::labels::kNewLabels) return;
  const uint32_t me = rex::platform::GetCallerSystemThreadID();
  std::lock_guard<std::mutex> lock(g_trace.mutex);
  ++g_trace.flush[which];
  if (g_trace.flush_threads.size() < 8) g_trace.flush_threads.insert(me);
}

void TraceListEnd() {
  const uint32_t me = rex::platform::GetCallerSystemThreadID();
  std::lock_guard<std::mutex> lock(g_trace.mutex);
  if (g_trace.list_threads.size() < 8) g_trace.list_threads.insert(me);
  if (++g_trace.lists != kTraceReportAfter) return;
  REXLOG_INFO("[doa4][SUITS] label trace: costume list drawn {} times on thread(s) {}; {} ids rewritten 133-139 -> "
              "197-203; flush lookups of ids 197-203: {} in sub_823C1280, {} in sub_823C15E8, on thread(s) {}",
              g_trace.lists, Threads(g_trace.list_threads), g_trace.rewrites, g_trace.flush[0], g_trace.flush[1],
              Threads(g_trace.flush_threads));
}

}  // namespace

void doa4::suits::InstallGuards(const costumes::GuardState& state) {
  g_state_storage = state;
  g_state.store(&g_state_storage, std::memory_order_release);
}

void doa4::suits::InstallSuitCounts(const costumes::SuitCounts& counts) {
  g_suit_counts = counts;
  bool any = false;
  for (uint8_t n : counts) any = any || n != 0;
  g_suit_counts_on.store(any, std::memory_order_release);
}

doa4::costumes::SuitCounts doa4::suits::InstalledSuitCounts() { return g_suit_counts; }

void doa4::suits::InstallSelectSwitchWriter(std::function<bool(uint8_t)> writer, bool offline_alpha152) {
  g_offline_alpha152.store(offline_alpha152, std::memory_order_release);
  g_switch_writer_storage = std::move(writer);
  g_switch_writer_on.store(true, std::memory_order_release);
}

bool doa4::suits::WriteSelectSwitch(uint8_t value) {
  if (!g_switch_writer_on.load(std::memory_order_acquire)) return false;
  return g_switch_writer_storage(value);
}

void doa4::suits::InstallRpoRemoteDimsProvider(const doa4::GuestBytes& guest) {
  namespace sel = doa4::doa2u_select;
  namespace cat = doa4::rpo::catalog;
  sel::SetRemoteDimsProvider(
      [guest](int player, int character, int costume) -> sel::DimsQuery {
        if (!InSharedRoomSelectGuest(guest)) return {false, std::nullopt};
        const SlotOwner owner = SharedSelectSlotOwnerGuest(guest, player);
        if (!owner.known || owner.is_local) return {false, std::nullopt, /*by_number=*/true};
        // Remote slot in DOA ONLINE shared select: never fall back to local g_outfits.
        if (owner.peer_number != 0 && character >= 0 && character < int(cat::kCharCount) && costume >= 0 &&
            costume < 255) {
          const std::optional<cat::Catalog> peer_cat = doa4::rpo::live::MemberCatalogCopy(owner.peer_number);
          if (peer_cat) {
            const cat::CatalogEntry* entry = cat::FindByCostume(*peer_cat, uint8_t(character), uint8_t(costume));
            if (entry && (entry->underwear > 1 || entry->rows > 1)) {
              return {true, sel::Dims{int(entry->underwear), int(entry->rows), int(entry->default_row)},
                      /*by_number=*/true};
            }
          }
        }
        return {true, std::nullopt};
      },
      []() { return gate::InRoom() && doa4::rpo::live::AnyRemoteOutfits(); });
}

void doa4::suits::InstallLibraryForce(const std::array<uint8_t, costumes::kCharCount>& models) {
  g_force_storage = models;
  g_force_on.store(true, std::memory_order_release);
}

uint32_t doa4::suits::InstalledEmptySlots() {
  const doa4::costumes::GuardState* state = g_state.load(std::memory_order_acquire);
  uint32_t marked = 0;
  if (state) {
    for (const doa4::costumes::ModelSet& set : state->empty_slot) marked += set.size();
  }
  return marked;
}

const doa4::costumes::GuardState* doa4::suits::InstalledGuardState() {
  return g_state.load(std::memory_order_acquire);
}

uint64_t doa4::suits::FurPassesSkipped() { return g_fur_skips.load(std::memory_order_relaxed); }

void doa4::suits::InstallLabelTable(uint32_t table, uint32_t records) {
  g_label_records.store(records, std::memory_order_release);
  g_label_table.store(table, std::memory_order_release);
  if (table && g_label_trace) REXLOG_WARN("[doa4][SUITS] test: label trace ON (DOA4_SUITS_LABEL_TRACE=1)");
}

uint32_t doa4::suits::InstalledLabelTable() { return g_label_table.load(std::memory_order_acquire); }

void doa4::suits::InstallSelectWindow(const doa4::labels::DigitInk* ink, bool random_slot) {
  if (ink) {
    g_window_ink_storage = *ink;
    g_window_ink.store(&g_window_ink_storage, std::memory_order_release);
  }
  g_random_slot.store(random_slot, std::memory_order_release);
  g_select_window.store(true, std::memory_order_release);
}

bool doa4::suits::SelectWindowRandomSlot() { return RandomCostumeSlotEnabled(); }

doa4::select_window::Mode doa4::suits::WindowMode(uint32_t pointer_word) {
  const uint32_t table = g_label_table.load(std::memory_order_acquire);
  if (table == 0 || pointer_word != table || g_label_records.load(std::memory_order_acquire) < doa4::labels::kLobbyRecords) {
    return doa4::select_window::Mode::kGameIds;
  }
  return g_window_ink.load(std::memory_order_acquire) ? doa4::select_window::Mode::kButtonDigits
                                                      : doa4::select_window::Mode::kBlankCell;
}

REX_HOOK_RAW(sub_82525E80) {
  const uint32_t row = ctx.r6.u32;  // the original uses r6 as a scratch, so read it first
  const uint32_t select = ctx.r3.u32, grid = ctx.r4.u32;
  const Fixed fixed = FixedIf(gate::InRoom());
  static std::atomic<int> lines{0};
  const bool line = fixed && TakeParityLine(lines);
  __imp__sub_82525E80(ctx, base);
  const uint64_t before = line ? GridRowDigest(base, grid, row) : 0;
  // What the rule below reads, the first time this fires in a process: in a launched session np::Start ran in
  // OnPostLoadXexImage, before the game's first thread, so both peers say active (and neither raises its copy).
  static std::atomic<bool> first_fill{true};
  if (first_fill.exchange(false)) {
    const bool in_room = doa4::rpo::gate::InRoom();
    REXLOG_INFO("[doa4][SUITS] count copy: first fill, np::Active {}, stand-in {}, suits in the tables {}, in room {}: {}",
                doa4::np::Active(), CountCopyStandIn(), g_suit_counts_on.load(std::memory_order_acquire), in_room,
                in_room ? "writes the room's parity + catalog counts"
                : g_suit_counts_on.load(std::memory_order_acquire) && CountCopyOffline() ? "raises the copy"
                                                                                        : "leaves the copy");
  }
  const uint32_t slot = (row - doa4::costumes::kCountCopy) / doa4::costumes::kCountCopyRow;
  if (!fixed) {
    WriteCountRow(base, row, "sub_82525E80", slot);
    return;
  }
  const uint32_t cells = Be32(base, select + 4);  // the original stored its cell count there
  if (gate::FixedGridFits(cells)) {
    const std::optional<doa4::rpo::catalog::Catalog> cat =
        slot < kSelectSlots ? CatalogForRoomSlot(base, int(slot)) : LocalCatalogCopy();
    WriteFixedGridRow(base, grid, row, fixed, cat ? &*cat : nullptr);
  } else {
    static std::atomic<bool> warned{false};
    if (!warned.exchange(true)) {
      REXLOG_WARN("[doa4][RPO] select parity: sub_82525E80 filled a grid of {} cells, not 24, in a DOA ONLINE room; left "
                  "alone thread={}",
                  cells, rex::platform::GetCallerSystemThreadID());
    }
  }
  if (line) LogParity(base, "sub_82525E80", "local", ReadRoom(ctx, base), before);
}

REX_HOOK_RAW(sub_82523C18) {
  const Fixed fixed = FixedIf(gate::InRoom());
  static std::atomic<int> lines{0};
  const bool line = fixed && TakeParityLine(lines);
  __imp__sub_82523C18(ctx, base);
  const uint64_t before = line ? AllSlotsDigest(base) : 0;
  if (!fixed) {
    for (uint32_t p = 0; p < doa4::costumes::kCountCopyPlayers; ++p) {
      WriteCountRow(base, doa4::costumes::kCountCopy + p * doa4::costumes::kCountCopyRow, "sub_82523C18", p);
    }
    return;
  }
  const bool shared = InSharedRoomSelect(base);
  const bool room_alpha = gate::RoomAlpha152();
  const auto local_cat = LocalCatalogCopy();
  for (uint32_t p = 0; p < kSelectSlots; ++p) {
    DOA4_RB_ANNOUNCE(base + GridOf(p), gate::kGridBytes);
    gate::WriteFixedGrid(std::span<uint8_t>(base + GridOf(p), gate::kGridBytes), *fixed.select, room_alpha);
    OpenStageFlags(base, p);
    const std::span<uint8_t> row_span(base + RowOf(p), doa4::costumes::kCountCopyRow);
    if (shared) {
      const SlotOwner owner = SharedSelectSlotOwner(base, int(p));
      if (owner.known && owner.is_local) {
        DOA4_RB_ANNOUNCE(base + RowOf(p), doa4::costumes::kCountCopyRow);
        gate::WriteRoomRow(row_span, *fixed.select, *fixed.max, local_cat ? &*local_cat : nullptr, room_alpha);
      } else if (owner.known && !owner.is_local) {
        const std::optional<doa4::rpo::catalog::Catalog> peer_cat =
            owner.peer_number ? doa4::rpo::live::MemberCatalogCopy(owner.peer_number) : std::nullopt;
        DOA4_RB_ANNOUNCE(base + RowOf(p), doa4::costumes::kCountCopyRow);
        gate::WriteSharedRoomRow(row_span, *fixed.select, *fixed.max, peer_cat ? &*peer_cat : nullptr, room_alpha);
      } else {
        DOA4_RB_ANNOUNCE(base + RowOf(p), doa4::costumes::kCountCopyRow);
        gate::WriteSharedRoomRow(row_span, *fixed.select, *fixed.max, nullptr, room_alpha);
      }
    } else {
      DOA4_RB_ANNOUNCE(base + RowOf(p), doa4::costumes::kCountCopyRow);
      gate::WriteRoomRow(row_span, *fixed.select, *fixed.max, local_cat ? &*local_cat : nullptr, room_alpha);
    }
    AppendRoomRandomRow(row_span, *fixed.select, room_alpha);
  }
  if (line) LogParity(base, "sub_82523C18", "sync", ReadRoom(ctx, base), before);
}

// The select screen's start-up (r3 = select object). It waits inside for its loads, so every decision is taken at entry
// and the writes after it use the entry's values. Its stage list call comes before it fills any slot, hence the writes
// before it; it fills the Biolab flag from the save inline, hence the flags again after it.
REX_HOOK_RAW(sub_82521478) {
  const bool in_room = gate::InRoom();
  const Fixed fixed = FixedIf(in_room);
  SyncSelectSwitch(base, bool(fixed));
  const uint32_t word = Be32(base, kOnlineWord);
  const bool write = fixed && word != 0;
  static std::atomic<int> lines{0};
  const bool line = fixed && TakeParityLine(lines);
  const uint64_t before = line ? AllSlotsDigest(base) : 0;
  const RoomReads room = line ? ReadRoom(ctx, base) : RoomReads{};
  if (fixed && word == 0) {
    static std::atomic<bool> warned{false};
    WarnWordZero(warned, "sub_82521478");
  }
  if (write) {
    for (uint32_t p = 0; p < kSelectSlots; ++p) {
      const std::optional<doa4::rpo::catalog::Catalog> cat = CatalogForRoomSlot(base, int(p));
      WriteFixedSlot(base, p, fixed, cat ? &*cat : nullptr);
      rex::memory::store_and_swap<uint32_t>(base + kGridPairs + 8 * p, GridOf(p));
      rex::memory::store_and_swap<uint32_t>(base + kGridPairs + 8 * p + 4, uint32_t(gate::kGridCells));
    }
  }
  __imp__sub_82521478(ctx, base);
  if (write) {
    for (uint32_t p = 0; p < kSelectSlots; ++p) OpenStageFlags(base, p);
  }
  if (line) LogParity(base, "sub_82521478", "kept", room, before);
  if (!in_room && UlpProbeOn()) {
    uint32_t tag = 0;
    for (uint32_t k = 0; k < kTagStages; ++k) tag += base[kTagAllowed + kTagStride * k] == 1 ? 1 : 0;
    REXLOG_INFO("[doa4][RPO] ulp probe: sw={} tag={} c16={} thread={}", uint32_t(base[doa4::suits::kSelectSwitch]), tag,
                Cell16State(base), rex::platform::GetCallerSystemThreadID());
  }
}

// The snapshot of its unlocks that this copy sends (built at kSelectSnapshot). Digests over bytes 2..26 only: the 23
// counts and the two stage flags; the others are this copy's slot and cursor words. `own` is what the original built: the
// counts and Biolab (byte 26) are this save's, but Tatami (byte 25) is always 1, because the original asks the hooked
// sub_82537350.
REX_HOOK_RAW(sub_82523A38) {
  const Fixed fixed = FixedIf(gate::InRoom());
  static std::atomic<int> lines{0};
  const bool line = fixed && TakeParityLine(lines);
  __imp__sub_82523A38(ctx, base);
  if (!fixed) return;
  const std::span<uint8_t> snapshot(base + kSelectSnapshot, gate::kSnapshotBytes);
  const std::span<const uint8_t> unlocks = snapshot.subspan(2, 25);
  const uint64_t own = line ? gate::ParityDigest(unlocks) : 0;
  const auto local_cat = LocalCatalogCopy();
  DOA4_RB_ANNOUNCE(base + kSelectSnapshot, gate::kSnapshotBytes);
  gate::WriteRoomSnapshot(snapshot, *fixed.select, *fixed.max, local_cat ? &*local_cat : nullptr, gate::RoomAlpha152());
  if (line) {
    REXLOG_INFO("[doa4][RPO] select parity: snapshot own={:016x} room={:016x} thread={}", own,
                gate::ParityDigest(unlocks), rex::platform::GetCallerSystemThreadID());
  }
}

// The stage list: in a room every stage may be picked in Tag (DV5). The 17 bytes are opened for the call and only those
// opened here are put back, so the Extras option "All stages in Tag battle" and its box are never changed. No lock is
// held across the call. Accepted race: the Esc menu toggling that option inside this call (the next toggle or start puts
// it right).
REX_HOOK_RAW(sub_82537458) {
  if (!doa4::np::Online()) {
    ctx.r3.u64 = doa4::stage_tiers::NormalizeForStageList(ctx.r3.u32);
  }
  const Fixed fixed = FixedIf(gate::RetailOnly());
  if (!fixed) {
    __imp__sub_82537458(ctx, base);
    return;
  }
  if (Be32(base, kOnlineWord) == 0) {
    static std::atomic<bool> warned{false};
    WarnWordZero(warned, "sub_82537458");
  }
  const auto gather = [base] {
    std::array<uint8_t, kTagStages> allowed;
    for (uint32_t k = 0; k < kTagStages; ++k) allowed[k] = base[kTagAllowed + kTagStride * k];
    return allowed;
  };
  const auto scatter = [base](const std::array<uint8_t, kTagStages>& from, const std::array<uint8_t, kTagStages>& to) {
    for (uint32_t k = 0; k < kTagStages; ++k) {
      if (from[k] != to[k]) {
        DOA4_RB_ANNOUNCE(base + kTagAllowed + kTagStride * k, 1);
        base[kTagAllowed + kTagStride * k] = to[k];
      }
    }
  };
  std::array<uint8_t, kTagStages> allowed = gather();
  const std::array<uint8_t, kTagStages> closed = allowed;
  const uint32_t opened = gate::OpenTagWindow(allowed);
  scatter(closed, allowed);
  __imp__sub_82537458(ctx, base);
  allowed = gather();
  const std::array<uint8_t, kTagStages> found = allowed;
  gate::CloseTagWindow(allowed, opened);
  scatter(found, allowed);
  static std::atomic<int> logs{0};
  if (logs.fetch_add(1, std::memory_order_relaxed) < 8) {
    REXLOG_INFO("[doa4][RPO] stage list: all stages in Tag ({} were closed) thread={}", std::popcount(opened),
                rex::platform::GetCallerSystemThreadID());
  }
}

// The stage rules (r3 = 1 open, 0 not). sub_82524490: Nassau Station. sub_82524540(r3 = stage id): 12 Biolab Core and 23
// Tatami, any other id is the original's. sub_82537350, below, is Tatami's rule by the save.
REX_HOOK_RAW(sub_82524490) {
  if (FixedIf(gate::RetailOnly())) {
    ctx.r3.u64 = 1;
    return;
  }
  __imp__sub_82524490(ctx, base);
}

REX_HOOK_RAW(sub_82524540) {
  const uint32_t stage = ctx.r3.u32;
  if ((stage == 12 || stage == 23) && FixedIf(gate::RetailOnly())) {
    ctx.r3.u64 = 1;
    return;
  }
  __imp__sub_82524540(ctx, base);
}

// The pick that stands in for a missing character (r3 = mode: whose locks count; r4, r5, r6 = where the be32 character,
// costume and model go). In a room the mode is ignored (its two values read this save and this copy's cells) and the
// original does not run. Mode 3 main select RANDOM (lr == 0x82525914) draws from the OS-seeded host generator
// gate::HostDraw31 (matching Mode 4 and the Quick Picker, avoiding the boot-timebase-seeded scene MT sub_8276B770);
// missing-fighter stand-in (lr == 0x825238A0) keeps the game's own sub_8276B770. Neither caller reads r3
// (recomp.19.cpp:32043, 36750); it is left as the model, as the original leaves it.
REX_HOOK_RAW(sub_82523638) {
  const Fixed fixed = FixedIf(gate::RetailOnly());
  if (!fixed) {
    __imp__sub_82523638(ctx, base);
    return;
  }
  const uint32_t character_at = ctx.r4.u32, costume_at = ctx.r5.u32, model_at = ctx.r6.u32;
  const uint64_t lr = ctx.lr;
  const auto guest_draw = [&] {
    sub_8276B770(ctx, base);
    ctx.lr = lr;
    return ctx.r3.u32;
  };
  const auto local_cat = (uint32_t(lr) == gate::kMode3RandomReturn) ? LocalCatalogCopy() : std::nullopt;
  const gate::FixedPick pick = gate::SelectStandInOrRandomPick(
      uint32_t(lr), *fixed.select, *fixed.max, local_cat ? &*local_cat : nullptr, gate::HostDraw31, guest_draw);
  uint8_t variant = 0;
  if (uint32_t(lr) == gate::kMode3RandomReturn) {
    const doa4::GuestBytes guest{[base](uint32_t a) { return base[a]; }, {}};
    std::optional<doa4::random_costume_slot::PartsPolicy> policy;
    if (const std::optional<int> first_model =
            doa4::doa2u_select::Variant0Model(guest, int(pick.character), int(pick.costume))) {
      policy = doa4::random_costume_slot::LocalPolicyOf(int(pick.character), *first_model);
    }
    variant = doa4::random_costume_slot::RollRandomCharacterVariant(policy, gate::HostDraw31);
    static std::atomic<int> s_mode3_logged{0};
    if (s_mode3_logged.fetch_add(1) < 32) {
      REXLOG_INFO("[doa4][RANDOM] mode3 fighter: charId 0x{:x} costume #{} (DOA ONLINE: host roll, thread {})",
                  uint32_t(pick.character), pick.costume, rex::platform::GetCallerSystemThreadID());
    }
  }
  rex::memory::store_and_swap<uint32_t>(base + character_at, uint32_t(pick.character));
  rex::memory::store_and_swap<uint32_t>(base + costume_at, pick.costume);
  ctx.r3.u64 = pick.character;
  ctx.r4.u64 = pick.costume & 0xFF;
  ctx.r5.u64 = variant;
  sub_82526B78(ctx, base);
  ctx.lr = lr;
  rex::memory::store_and_swap<uint32_t>(base + model_at, ctx.r3.u32);
}

// In-room quick "Change Character" picker (Task 6; doa4_quick_picker.h/.cpp).
// Runs strictly on the guest main thread inside sub_8253A8D8's modal loop, and acts only when FixedIf(gate::InRoom()).
namespace {
doa4::quick_picker::State g_qp_state{};

struct QuickPickerEnterContext {
  uint32_t picker = 0;
  Fixed fixed{};
  uint32_t prev_saved_char = 0;
  uint32_t prev_saved_cos = 0;
  bool applied = false;
};
thread_local QuickPickerEnterContext* tls_qp_enter = nullptr;

float LoadGuestFloat(const uint8_t* base, uint32_t addr) { return std::bit_cast<float>(Be32Bytes(base, addr)); }

void StoreGuestFloat(uint8_t* base, uint32_t addr, float v) {
  rex::memory::store_and_swap<uint32_t>(base + addr, std::bit_cast<uint32_t>(v));
}

bool IsQuickPickerDuplicateCostume(PPCContext& ctx, uint8_t* base, uint32_t picker, uint32_t costume) {
  namespace qp = doa4::quick_picker;
  rex::memory::store_and_swap<uint32_t>(base + picker + qp::kCostumeOffset, costume);
  const PPCContext saved = ctx;
  const unsigned csr = _mm_getcsr();
  ctx.r3.u64 = picker;
  ctx.r4.u64 = picker;
  ctx.r5.u64 = picker + qp::kCostumeOffset;
  ctx.r6.u64 = 0;
  sub_8253A6C0(ctx, base);
  const bool dup = (ctx.r3.u32 & 0xFFu) != 0;
  ctx = saved;
  _mm_setcsr(csr);
  return dup;
}

void FinalizeEnterCostumeStep(PPCContext& ctx, uint8_t* base, QuickPickerEnterContext& enter) {
  namespace qp = doa4::quick_picker;
  namespace rcs = doa4::random_costume_slot;
  enter.applied = true;
  qp::Reset(g_qp_state);
  const uint32_t new_char = Be32Bytes(base, enter.picker + qp::kCharOffset);
  if (new_char >= doa4::rpo::catalog::kCharCount) return;
  const auto local_cat = LocalCatalogCopy();
  const uint32_t raw_actual =
      qp::CostumeCountFor(uint8_t(new_char), *enter.fixed.select, *enter.fixed.max, local_cat ? &*local_cat : nullptr);
  const uint32_t list_count = qp::PickerCountWithRandom(raw_actual);
  const uint32_t actual_count = rcs::ActualCountFromList(list_count);
  rex::memory::store_and_swap<uint32_t>(base + enter.picker + qp::kCountOffset, list_count);
  const uint32_t cos = qp::InitialCostume(
      new_char, enter.prev_saved_char, enter.prev_saved_cos, actual_count,
      [&](uint32_t candidate) { return IsQuickPickerDuplicateCostume(ctx, base, enter.picker, candidate); });
  rex::memory::store_and_swap<uint32_t>(base + enter.picker + qp::kCostumeOffset, cos);
}

void PlayQuickPickerSound(PPCContext& ctx, uint8_t* base, uint32_t sound_id) {
  const PPCContext saved = ctx;
  const unsigned csr = _mm_getcsr();
  ctx.r3.u64 = sound_id;
  ctx.f1.f64 = double(LoadGuestFloat(base, doa4::doa2u_select::kSoundGain));
  sub_82544640(ctx, base);
  ctx = saved;
  _mm_setcsr(csr);
}

// Draws a centered UTF-16BE label between the quick picker's left/right arrows using sub_823BB568 (exact draw struct
// layout verified from sub_8253A028 at recomp.20.cpp:8655-8754).
void DrawQuickPickerText(PPCContext& ctx, uint8_t* base, std::string_view text) {
  namespace qp = doa4::quick_picker;
  const PPCContext saved = ctx;
  const unsigned csr = _mm_getcsr();
  const uint32_t sp = (ctx.r1.u32 - 128u) & ~15u;
  ctx.r1.u32 = sp;
  const uint32_t draw = sp + 16u;
  const uint32_t str = sp + 64u;
  const size_t len = std::min<size_t>(text.size(), 31u);
  for (size_t i = 0; i < len; ++i) {
    rex::memory::store_and_swap<uint16_t>(base + str + uint32_t(i) * 2u, uint16_t(uint8_t(text[i])));
  }
  rex::memory::store_and_swap<uint16_t>(base + str + uint32_t(len) * 2u, 0u);

  const float x_left = LoadGuestFloat(base, qp::kLeftArrowXAddr);
  const float x_right = LoadGuestFloat(base, qp::kRightArrowXAddr);
  const float x_center = (x_left + x_right) * 0.5f;
  const float y_label = LoadGuestFloat(base, qp::kLabelYAddr);
  const float scale = LoadGuestFloat(base, qp::kTextScaleAddr);
  // Labels longer than "COS. 18" (7 chars), such as "STYLE 3/4" (9 chars) or "STYLE 10/10" (11 chars), are scaled
  // horizontally to keep crisp breathing room inside the fixed left/right arrows while preserving vertical height.
  const float scale_x = len > 7u ? scale * (7.0f / float(len)) : scale;

  rex::memory::store_and_swap<uint16_t>(base + draw + 0u, 36u);
  rex::memory::store_and_swap<uint16_t>(base + draw + 2u, 264u);
  rex::memory::store_and_swap<uint32_t>(base + draw + 4u, str);
  StoreGuestFloat(base, draw + 8u, x_center);
  StoreGuestFloat(base, draw + 12u, y_label);
  rex::memory::store_and_swap<uint32_t>(base + draw + 16u, 0xFFFFFFFFu);
  DOA4_RB_ANNOUNCE(base + draw + 20u, 1);
  base[draw + 20u] = 64u;    // 0x40: horizontally centered
  DOA4_RB_ANNOUNCE(base + draw + 21u, 1);
  base[draw + 21u] = 3u;     // layer 3 (matching sub_8253A028 and sub_8253A160)
  DOA4_RB_ANNOUNCE(base + draw + 22u, 1);
  base[draw + 22u] = 0x21u;  // font 0 / flags (matching sub_8253A028)
  DOA4_RB_ANNOUNCE(base + draw + 23u, 1);
  base[draw + 23u] = 0x30u;  // visible flags (matching sub_8253A028)
  StoreGuestFloat(base, draw + 24u, 0.0f);
  StoreGuestFloat(base, draw + 28u, scale_x);
  StoreGuestFloat(base, draw + 32u, scale);

  ctx.r3.u64 = draw;
  ctx.r4.u64 = 0u;
  sub_823BB568(ctx, base);
  ctx = saved;
  _mm_setcsr(csr);
}
}  // namespace

// Quick picker grid init (sub_82527210, recomp.19.cpp:40384): copies 0x82F5EF30 into 0x83102100 (kSelectGrids) and
// marks unlocked characters from the save. Inside a DOA ONLINE room, overwrite with WriteFixedGrid for full 23-char
// unlock parity (Alpha-152 stays locked).
REX_HOOK_RAW(sub_82527210) {
  const Fixed fixed = FixedIf(gate::InRoom());
  if (!fixed) {
    __imp__sub_82527210(ctx, base);
    return;
  }
  SyncSelectSwitch(base, true);
  __imp__sub_82527210(ctx, base);
  DOA4_RB_ANNOUNCE(base + kSelectGrids, gate::kGridBytes);
  gate::WriteFixedGrid(std::span<uint8_t>(base + kSelectGrids, gate::kGridBytes), *fixed.select, gate::RoomAlpha152());
}

// In-room quick picker modal loop entry (sub_8253A8D8, recomp.20.cpp:9856): resets DOA2U/window state on entry & exit.
REX_HOOK_RAW(sub_8253A8D8) {
  const Fixed fixed = FixedIf(gate::InRoom());
  if (fixed) {
    doa4::quick_picker::Reset(g_qp_state);
    static std::atomic<int> logs{0};
    if (logs.fetch_add(1, std::memory_order_relaxed) < 8) {
      REXLOG_INFO("[doa4][RPO] in-room picker ran thread={}", rex::platform::GetCallerSystemThreadID());
    }
  }
  __imp__sub_8253A8D8(ctx, base);
  if (fixed) doa4::quick_picker::Reset(g_qp_state);
}

// In-room quick picker character grid step (sub_82539538, recomp.20.cpp:7019): syncs 24th-cell switch, resets DOA2U
// state on character change or state transition, and replaces raw P+0x3FC2 costume count with CostumeCountFor on entry
// to costume select (state 3).
REX_HOOK_RAW(sub_82539538) {
  namespace qp = doa4::quick_picker;
  const Fixed fixed = FixedIf(gate::InRoom());
  SyncSelectSwitch(base, bool(fixed));
  if (!fixed) {
    __imp__sub_82539538(ctx, base);
    return;
  }
  const uint32_t picker = ctx.r3.u32;
  const uint32_t prev_char = Be32Bytes(base, picker + qp::kCharOffset);
  QuickPickerEnterContext enter{
      picker,
      fixed,
      Be32Bytes(base, picker + qp::kPrevCharOffset),
      Be32Bytes(base, picker + qp::kPrevCostumeOffset),
      false,
  };
  auto* prev_enter = tls_qp_enter;
  tls_qp_enter = &enter;
  __imp__sub_82539538(ctx, base);
  tls_qp_enter = prev_enter;
  const uint32_t new_char = Be32Bytes(base, picker + qp::kCharOffset);
  const uint32_t new_state = Be32Bytes(base, picker + qp::kStateOffset);
  if (!enter.applied && new_state == 3u) {
    FinalizeEnterCostumeStep(ctx, base, enter);
  } else if (new_char != prev_char || new_state != 2u) {
    qp::Reset(g_qp_state);
  }
}

// Returns a bitmask of variant rows of (character, costume) currently committed by any player/slot across both teams
// for a mirror-variant DOAX2 swimsuit (bit r = row r taken, 0 <= r < rows). Uncommitted slots hold 0xFF and RANDOM
// holds 0xFE, so matching costume (< 254) matches only actively locked-in fighters across VS, Sparring, Tag, Team
// Battle, and Online shared select; backing out with B clears kCommittedCostumes to 0xFF immediately.
extern "C" uint32_t doa4_taken_mirror_rows(const uint8_t* base, uint32_t select_struct, int character, int costume,
                                           int underwear, int rows) {
  namespace sel = doa4::doa2u_select;
  if (sel::PlayerIndex(select_struct) < 0 || character < 0 || character >= int(doa4::costumes::kCharCount) ||
      costume < 0 || costume >= 254 || rows <= 1) {
    return 0u;
  }
  const int u = underwear > 1 ? underwear : 1;
  uint32_t mask = 0u;
  for (uint32_t off = 0u; off < 30u; ++off) {
    if (base[kCommittedCharacters + off] == uint8_t(character) &&
        base[kCommittedCostumes + off] == uint8_t(costume)) {
      const int var = int(base[kCommittedVariants + off]);
      const int row = var / u;
      if (row >= 0 && row < rows && row < 32) mask |= (1u << uint32_t(row));
    }
  }
  return mask;
}

uint32_t QuickPickerTakenMirrorRows(const uint8_t* base, uint32_t character, uint32_t costume,
                                    const doa4::doa2u_select::Dims* dims) {
  if (!dims || !dims->mirror_variants || dims->rows <= 1 || character >= doa4::costumes::kCharCount ||
      costume >= 254u) {
    return 0u;
  }
  const uint32_t opp_slot = base[kRoomBase + kRoomSwapOffset] != 0u ? 1u : 0u;
  const uint8_t opp_char = base[kRoomBase + kRoomActiveFightersOffset + 2u * opp_slot];
  const uint8_t opp_model = base[kRoomBase + kRoomActiveFightersOffset + 2u * opp_slot + 1u];
  if (opp_char != uint8_t(character) || opp_model == 0xFFu) return 0u;
  const doa4::GuestBytes guest{[base](uint32_t a) { return base[a]; }, {}};
  const doa4::costume_lists::Tables t = doa4::costume_lists::Read(guest, character);
  if (costume >= t.maximum || t.list == 0u || t.variants == 0u) return 0u;
  uint32_t idx = 0u;
  for (uint32_t c = 0u; c < costume; ++c) idx += guest.Read(t.variants + c);
  const uint32_t vcount = guest.Read(t.variants + costume);
  const int u = dims->underwear > 1 ? dims->underwear : 1;
  uint32_t mask = 0u;
  for (uint32_t v = 0u; v < vcount && idx + v < t.length; ++v) {
    if (guest.Read(t.list + idx + v) == opp_model) {
      const int row = int(v) / u;
      if (row >= 0 && row < dims->rows && row < 32) mask |= (1u << uint32_t(row));
    }
  }
  return mask;
}

// In-room quick picker duplicate check (sub_8253A6C0, recomp.20.cpp:9556): while browsing costumes in state 3,
// 1) never treat the appended RANDOM cursor as a duplicate of the opponent's active costume (even if the opponent's
//    resolved costume index numerically equals list_count - 1);
// 2) for DOAX2 swimsuits with multiple colour variants (mirror_variants), allow selecting the same costume slot as
//    long as at least one colour variant remains untaken by the opponent.
REX_HOOK_RAW(sub_8253A6C0) {
  namespace qp = doa4::quick_picker;
  namespace rcs = doa4::random_costume_slot;
  namespace sel = doa4::doa2u_select;
  if (FixedIf(gate::InRoom())) {
    const uint32_t picker = ctx.r3.u32;
    const uint32_t cos_ptr = ctx.r5.u32;
    if (picker != 0u && cos_ptr == picker + qp::kCostumeOffset && Be32Bytes(base, picker + qp::kStateOffset) == 3u) {
      const uint32_t list_count = Be32Bytes(base, picker + qp::kCountOffset);
      const uint32_t cand = Be32Bytes(base, cos_ptr);
      if (rcs::IsRandomCursor(cand, list_count)) {
        ctx.r3.u64 = 0;
        return;
      }
      const uint32_t ch = Be32Bytes(base, picker + qp::kCharOffset);
      if (ch < doa4::costumes::kCharCount) {
        const doa4::GuestBytes guest{[base](uint32_t a) { return base[a]; }, {}};
        const sel::Dims* dims = sel::DimsAt(guest, int(ch), int(cand));
        if (dims && dims->mirror_variants && dims->rows > 1) {
          const uint32_t taken = QuickPickerTakenMirrorRows(base, ch, cand, dims);
          ctx.r3.u64 = sel::AllRowsTaken(dims->rows, taken) ? 1u : 0u;
          return;
        }
      }
    }
  }
  __imp__sub_8253A6C0(ctx, base);
}

// In-room quick picker costume step (sub_825399A8, recomp.20.cpp:7655): drives DOA2U second list (R > 1) via
// doa4::quick_picker::HandleCostumeInput / HandleOpenListInput while preserving sub_825399A8's inline UI draw calls.
// When cursor is on the appended RANDOM row, suppresses DOA2U second-list opening and captures the pressed confirm
// button (A/X/Y/Start) so sub_82539DF0 carries the underwear preference into rolled DOA2U outfits.
REX_HOOK_RAW(sub_825399A8) {
  namespace qp = doa4::quick_picker;
  namespace rcs = doa4::random_costume_slot;
  namespace sel = doa4::doa2u_select;
  const Fixed fixed = FixedIf(gate::InRoom());
  if (!fixed) {
    __imp__sub_825399A8(ctx, base);
    return;
  }
  const uint32_t picker = ctx.r3.u32;
  const uint32_t pad = Be32Bytes(base, picker + qp::kPadIndexOffset);
  if (pad >= 4u) {
    __imp__sub_825399A8(ctx, base);
    return;
  }
  const uint32_t pad_rec = qp::kPadRecords + qp::kPadStride * pad;
  const uint32_t held = Be32Bytes(base, pad_rec + qp::kPadHeldOffset);
  const uint32_t pressed = Be32Bytes(base, pad_rec + qp::kPadPressedOffset);
  const uint32_t dir_repeat = Be32Bytes(base, pad_rec + qp::kPadDirRepeatOffset);
  const uint32_t character = Be32Bytes(base, picker + qp::kCharOffset);
  const uint32_t costume = Be32Bytes(base, picker + qp::kCostumeOffset);
  const uint32_t list_count = Be32Bytes(base, picker + qp::kCountOffset);
  const bool on_random = rcs::IsRandomCursor(costume, list_count);
  const doa4::GuestBytes guest{[base](uint32_t a) { return base[a]; }, {}};
  const sel::Dims* cursor_dims =
      (!on_random && character < doa4::rpo::catalog::kCharCount) ? sel::DimsAt(guest, int(character), int(costume))
                                                                 : nullptr;
  if (!g_qp_state.doa2u.open && sel::ConfirmButton(pressed).has_value()) {
    g_qp_state.confirm_button = qp::ConfirmButtonFromPressed(pressed);
  }

  auto run_draw_only = [&] {
    rex::memory::store_and_swap<uint32_t>(base + pad_rec + qp::kPadPressedOffset, 0u);
    rex::memory::store_and_swap<uint32_t>(base + pad_rec + qp::kPadDirRepeatOffset, 0u);
    __imp__sub_825399A8(ctx, base);
    rex::memory::store_and_swap<uint32_t>(base + pad_rec + qp::kPadPressedOffset, pressed);
    rex::memory::store_and_swap<uint32_t>(base + pad_rec + qp::kPadDirRepeatOffset, dir_repeat);
  };

  const uint32_t cursor_taken = QuickPickerTakenMirrorRows(base, character, costume, cursor_dims);
  const sel::SelectStep step = qp::HandleCostumeInput(
      g_qp_state, int(character), int(costume), cursor_dims, pressed,
      [&] { return qp::CostumeDirectionStep(held, dir_repeat) != 0; },
      [&] { __imp__sub_825399A8(ctx, base); },
      [&] { PlayQuickPickerSound(ctx, base, sel::kConfirmSound); }, cursor_taken);

  if (step == sel::SelectStep::kOpened) {
    run_draw_only();
    return;
  }
  if (step == sel::SelectStep::kConsumed) {
    const sel::Dims* open_dims =
        character < doa4::rpo::catalog::kCharCount ? sel::DimsAt(guest, int(character), g_qp_state.doa2u.costume)
                                                   : nullptr;
    const uint32_t open_taken =
        QuickPickerTakenMirrorRows(base, character, uint32_t(g_qp_state.doa2u.costume), open_dims);
    const int list_step = qp::ListDirectionStep(held, dir_repeat);
    qp::HandleOpenListInput(
        g_qp_state, list_step, pressed, open_dims,
        [&](uint32_t sound_id) { PlayQuickPickerSound(ctx, base, sound_id); },
        [] {},
        [&](int folded_variant) {
          rex::memory::store_and_swap<uint32_t>(base + picker + qp::kVariantOffset, uint32_t(folded_variant));
          rex::memory::store_and_swap<uint32_t>(base + picker + qp::kPrevCostumeOffset, costume);
          rex::memory::store_and_swap<uint32_t>(base + picker + qp::kStateOffset, 4u);
        },
        open_taken);
    run_draw_only();
    return;
  }
}

// In-room quick picker commit (sub_82539DF0, recomp.20.cpp:8263): resolves per-character RANDOM costume rolls or
// DOA2U underwear/folded variant into r31+8 / r31+20 before sub_82539DF0 calls sub_82526B78 -> sub_82437F48
// (Mode 3 room-roster pipeline).
REX_HOOK_RAW(sub_82539DF0) {
  namespace qp = doa4::quick_picker;
  namespace rcs = doa4::random_costume_slot;
  namespace sel = doa4::doa2u_select;
  const Fixed fixed = FixedIf(gate::InRoom());
  if (!fixed) {
    __imp__sub_82539DF0(ctx, base);
    return;
  }
  const uint32_t picker = ctx.r3.u32;
  const uint32_t character = Be32Bytes(base, picker + qp::kCharOffset);
  const uint32_t costume = Be32Bytes(base, picker + qp::kCostumeOffset);
  const uint32_t list_count = Be32Bytes(base, picker + qp::kCountOffset);
  const int game_variant = int(Be32Bytes(base, picker + qp::kVariantOffset));
  const bool is_random = base[picker + qp::kRandomFlagOffset] != 0;
  const doa4::GuestBytes guest{[base](uint32_t a) { return base[a]; }, {}};
  if (!is_random && character < doa4::rpo::catalog::kCharCount && rcs::IsRandomCursor(costume, list_count)) {
    const uint8_t ch = uint8_t(character);
    const uint32_t actual_count = rcs::ActualCountFromList(list_count);
    const uint8_t rmax = RetailMaxForCharacter(base, ch);
    const auto lookup_meta = [&](uint8_t cos) -> rcs::CostumeMeta {
      if (const std::optional<int> first_model = sel::Variant0Model(guest, int(ch), int(cos))) {
        if (const std::optional<rcs::PartsPolicy> pol = rcs::LocalPolicyOf(int(ch), *first_model)) {
          return {pol, 1};
        }
      }
      return {std::nullopt, cos < rmax ? LiveRetailVarCount(base, ch, cos) : uint8_t(1)};
    };
    rcs::RollInput in;
    in.character = ch;
    in.actual_count = actual_count;
    in.retail_max = rmax;
    in.underwear_button = g_qp_state.confirm_button;
    rcs::RollResult rolled = rcs::RollRandomCostumeAndVariant(in, lookup_meta, gate::HostDraw31);
    if (actual_count > 1u && IsQuickPickerDuplicateCostume(ctx, base, picker, rolled.costume)) {
      const uint8_t dup_cos = rolled.costume;
      in.avoid_costume = dup_cos;
      bool first_draw = true;
      rolled = rcs::RollRandomCostumeAndVariant(in, lookup_meta, [&]() -> uint32_t {
        if (first_draw) {
          first_draw = false;
          return dup_cos;
        }
        return gate::HostDraw31();
      });
    }
    rex::memory::store_and_swap<uint32_t>(base + picker + qp::kCostumeOffset, uint32_t(rolled.costume));
    rex::memory::store_and_swap<uint32_t>(base + picker + qp::kVariantOffset, uint32_t(rolled.variant));
    g_qp_state.doa2u.open = false;
    g_qp_state.from_open_list = false;
    g_qp_state.confirm_button = 0;
    __imp__sub_82539DF0(ctx, base);
    return;
  }
  const sel::Dims* dims = (!is_random && character < doa4::rpo::catalog::kCharCount)
                              ? sel::DimsAt(guest, int(character), int(costume))
                              : nullptr;
  const int resolved = qp::ResolveCommitVariant(g_qp_state, game_variant, dims, g_qp_state.from_open_list);
  if (resolved != game_variant) {
    rex::memory::store_and_swap<uint32_t>(base + picker + qp::kVariantOffset, uint32_t(resolved));
  }
  __imp__sub_82539DF0(ctx, base);
}

// In-room quick picker RANDOM roll (sub_8253A590, recomp.20.cpp:9387): picks uniformly from all 23 open retail
// characters and rolls uniformly across 0..CostumeCountFor(c)-1 (including local custom costumes) using HostDraw31.
REX_HOOK_RAW(sub_8253A590) {
  namespace qp = doa4::quick_picker;
  const Fixed fixed = FixedIf(gate::InRoom());
  if (!fixed) {
    __imp__sub_8253A590(ctx, base);
    return;
  }
  const uint32_t picker = ctx.r3.u32;
  const auto local_cat = LocalCatalogCopy();
  const gate::FixedPick pick =
      qp::RollRandomPick(*fixed.select, *fixed.max, local_cat ? &*local_cat : nullptr, gate::HostDraw31);
  const uint32_t count =
      qp::CostumeCountFor(pick.character, *fixed.select, *fixed.max, local_cat ? &*local_cat : nullptr);
  uint32_t cell = 0;
  {
    const PPCContext saved = ctx;
    const unsigned csr = _mm_getcsr();
    ctx.r3.u64 = pick.character;
    sub_825273C8(ctx, base);
    cell = ctx.r3.u32;
    ctx = saved;
    _mm_setcsr(csr);
  }
  rex::memory::store_and_swap<uint32_t>(base + picker + qp::kCellOffset, cell);
  rex::memory::store_and_swap<uint32_t>(base + picker + qp::kCharOffset, uint32_t(pick.character));
  rex::memory::store_and_swap<uint32_t>(base + picker + qp::kCountOffset, count);
  uint32_t costume = pick.costume;
  if (count > 1u && IsQuickPickerDuplicateCostume(ctx, base, picker, costume)) {
    costume = (costume + 1u) % count;
  }
  rex::memory::store_and_swap<uint32_t>(base + picker + qp::kCostumeOffset, costume);
  uint8_t variant = 0;
  {
    const doa4::GuestBytes guest{[base](uint32_t a) { return base[a]; }, {}};
    std::optional<doa4::random_costume_slot::PartsPolicy> policy;
    if (const std::optional<int> first_model =
            doa4::doa2u_select::Variant0Model(guest, int(pick.character), int(costume))) {
      policy = doa4::random_costume_slot::LocalPolicyOf(int(pick.character), *first_model);
    }
    variant = doa4::random_costume_slot::RollRandomCharacterVariant(policy, gate::HostDraw31);
  }
  rex::memory::store_and_swap<uint32_t>(base + picker + qp::kVariantOffset, uint32_t(variant));
  DOA4_RB_ANNOUNCE(base + picker + qp::kRandomFlagOffset, 1);
  base[picker + qp::kRandomFlagOffset] = 1u;
}

// In-room quick picker costume label drawer (sub_8253A160, recomp.20.cpp:8765): renders centered UTF-16 text via
// sub_823BB568 between the left/right arrows for costumes >= 10 (COS. 11..255) and while a DOA2U second list is open
// (STYLE k/R). Costumes 0..9 when closed use the game's native sheet-13 sprites untouched.
REX_HOOK_RAW(sub_8253A160) {
  namespace qp = doa4::quick_picker;
  namespace sel = doa4::doa2u_select;
  const Fixed fixed = FixedIf(gate::InRoom());
  if (!fixed) {
    __imp__sub_8253A160(ctx, base);
    return;
  }
  const uint32_t picker = ctx.r3.u32;
  if (Be32Bytes(base, picker + qp::kStateOffset) != 3u) {
    __imp__sub_8253A160(ctx, base);
    return;
  }
  // sub_82539538 calls sub_8253A160 inline on the state 2 -> 3 transition frame (recomp.20.cpp:7418): finalize the
  // room costume count and duplicate-checked initial costume before drawing so even that first frame is exact.
  if (tls_qp_enter && !tls_qp_enter->applied && tls_qp_enter->picker == picker) {
    FinalizeEnterCostumeStep(ctx, base, *tls_qp_enter);
  }
  const uint32_t character = Be32Bytes(base, picker + qp::kCharOffset);
  const uint32_t costume = Be32Bytes(base, picker + qp::kCostumeOffset);
  const uint32_t list_count = Be32Bytes(base, picker + qp::kCountOffset);
  const doa4::GuestBytes guest{[base](uint32_t a) { return base[a]; }, {}};
  const sel::Dims* open_dims = (g_qp_state.doa2u.open && character < doa4::rpo::catalog::kCharCount)
                                   ? sel::DimsAt(guest, int(character), g_qp_state.doa2u.costume)
                                   : nullptr;
  if (!qp::NeedsCustomLabel(costume, g_qp_state, open_dims, list_count)) {
    __imp__sub_8253A160(ctx, base);
    return;
  }
  if (costume < qp::kNativeSpriteLimit) {
    // Suppress the native COS. 1..10 sprite while keeping the left/right arrows.
    rex::memory::store_and_swap<uint32_t>(base + picker + qp::kCostumeOffset, qp::kNativeSpriteLimit);
  }
  __imp__sub_8253A160(ctx, base);
  if (costume < qp::kNativeSpriteLimit) {
    rex::memory::store_and_swap<uint32_t>(base + picker + qp::kCostumeOffset, costume);
  }
  DrawQuickPickerText(ctx, base, qp::LabelText(costume, g_qp_state, open_dims, list_count));
}

// The commit's line (doa4_doa2u_hooks.cpp, the hook on sub_82525848, first thing on every path): what every slot holds
// when a pick is committed. `player`: the select struct's index, -1 when it has none.
extern "C" bool doa4_rpo_acc_blocked() {
  return doa4::rpo::gate::InRoom() || doa4::rpo::gate::RetailOnly();
}

extern "C" void doa4_rpo_commit_line(uint8_t* base, int player) {
  if (!FixedIf(gate::InRoom())) return;
  static std::atomic<int> lines{0};
  if (!TakeParityLine(lines)) return;
  REXLOG_INFO("[doa4][RPO] select parity: commit slot={} digest={:016x} thread={}", player, AllSlotsDigest(base),
              rex::platform::GetCallerSystemThreadID());
}

// Shared-select remote commit variant preservation (Task 5 recon of sub_82525848 at recomp.19.cpp:36818-36868):
// sub_82525848 clamps `variant` against THIS PC's local var[char][costume] before writing 0x8310321C[team*15+idx].
// For a remote player slot in DOA ONLINE shared select, capture (team, idx) before __imp__sub_82525848 increments
// the slot index, then restore the remote peer's unclamped variant (bounded by peer's U * R) immediately after.
extern "C" bool doa4_rpo_remote_commit_slot(PPCContext& ctx, uint8_t* base, uint32_t select_struct, int player,
                                            uint8_t* out_team, uint8_t* out_idx) {
  if (!InSharedRoomSelect(base)) return false;
  const SlotOwner owner = SharedSelectSlotOwner(base, player);
  if (!owner.known || owner.is_local) return false;
  const PPCContext saved = ctx;
  const unsigned csr = _mm_getcsr();
  ctx.r3.u64 = select_struct;
  sub_825261B8(ctx, base);
  const uint8_t team = uint8_t(ctx.r3.u32 & 1u);
  ctx.r3.u64 = select_struct;
  sub_82526430(ctx, base);
  const uint8_t idx = uint8_t(ctx.r3.u32 & 0xFFu);
  ctx = saved;
  _mm_setcsr(csr);
  if (team >= 2 || idx >= 15) return false;
  *out_team = team;
  *out_idx = idx;
  return true;
}

extern "C" void doa4_rpo_preserve_remote_variant(uint8_t* base, int player, int character, int costume, uint8_t team,
                                                 uint8_t idx, int variant) {
  namespace cat = doa4::rpo::catalog;
  if (team >= 2 || idx >= 15 || character < 0 || character >= int(cat::kCharCount) || costume < 0 || costume >= 255) {
    return;
  }
  const SlotOwner owner = SharedSelectSlotOwner(base, player);
  if (!owner.known || owner.is_local) return;
  const std::optional<cat::Catalog> peer_cat =
      owner.peer_number ? doa4::rpo::live::MemberCatalogCopy(owner.peer_number) : std::nullopt;
  const uint32_t variant_addr = kCommittedVariants + uint32_t(team) * 15u + uint32_t(idx);
  const uint8_t local_max = base[doa4::costume_lists::kMax + uint32_t(character)];
  const std::optional<uint8_t> fix = gate::RemoteCommitVariant(
      peer_cat ? &*peer_cat : nullptr, RetailMaxOrNone(), local_max, uint8_t(character), uint8_t(costume), variant,
      base[variant_addr]);
  if (fix) {
    DOA4_RB_ANNOUNCE(base + variant_addr, 1);
    base[variant_addr] = *fix;
  }
}

// Costume Set Filter bridge helpers for src/doa4_doa2u_hooks.cpp and src/doa4_select_drawer.cpp.
// Disabled for ALL slots (local and remote) in DOA ONLINE shared room select so Left/Right never
// diverges a player's local cursor from the peer/Host's lockstep simulation of raw inputs.
extern "C" bool doa4_costume_filter_slot_allowed(const uint8_t* base, int player) {
  return doa4::costume_filter::SlotFilterAllowed(player, InSharedRoomSelect(base));
}

extern "C" uint32_t doa4_costume_filter_list_count(const uint8_t* base, uint32_t select_struct, int character) {
  if (character < 0 || character >= int(doa4::costumes::kCharCount)) return 0;
  return SelectStructListCount(base, select_struct, uint32_t(character));
}

extern "C" bool doa4_costume_filter_random_enabled() { return RandomCostumeSlotEnabled(); }

static std::vector<doa4::costume_filter::Catalog::CommittedEntry> CollectOpponentCommitted(
    PPCContext& ctx, uint8_t* base, uint32_t select_struct, int character, uint32_t local_actual_count) {
  namespace cf = doa4::costume_filter;
  namespace rcs = doa4::random_costume_slot;
  namespace sel = doa4::doa2u_select;
  std::vector<cf::Catalog::CommittedEntry> out;
  if (character < 0 || character >= int(doa4::costumes::kCharCount)) return out;
  // Disable opponent-committed blocking in DOA ONLINE rooms (Mode 3 private select has no visible opponent picks,
  // and shared room select does not replicate each peer's costume set category so blocking could diverge across peers).
  if (gate::InRoom() && Be32Bytes(base, kOnlineWord) != 0) return out;

  const PPCContext saved = ctx;
  const unsigned csr = _mm_getcsr();
  ctx.r3.u64 = select_struct;
  sub_825261B8(ctx, base);
  const uint8_t my_team = uint8_t(ctx.r3.u32 & 1u);
  ctx = saved;
  _mm_setcsr(csr);

  const uint8_t opp_team = uint8_t(1u - my_team);
  const uint32_t opp_struct = sel::kStructBase + uint32_t(opp_team) * sel::kStructStride;
  const uint32_t opp_lc = SelectStructListCount(base, opp_struct, uint32_t(character));
  uint32_t opp_actual = RandomCostumeSlotEnabled() ? rcs::ActualCountFromList(opp_lc) : opp_lc;
  if (opp_actual == 0u) opp_actual = local_actual_count;

  out.reserve(cf::kTeamMaxSlots);
  for (uint8_t i = 0; i < uint8_t(cf::kTeamMaxSlots); ++i) {
    const uint32_t off = uint32_t(opp_team) * uint32_t(cf::kTeamMaxSlots) + uint32_t(i);
    const uint8_t ch = base[kCommittedCharacters + off];
    const uint8_t cos = base[kCommittedCostumes + off];
    if (int(ch) != character || cos == 0xFFu) continue;
    cf::Catalog::CommittedEntry entry;
    entry.character = ch;
    entry.costume = cos;
    entry.random_category = (cos == rcs::kRandomCostumeSentinel) ? cf::CommittedRandomCategory(opp_team, i)
                                                                 : cf::Category::kAll;
    entry.owner_actual_count = opp_actual;
    out.push_back(entry);
  }
  return out;
}

extern "C" bool doa4_costume_filter_random_blocked(PPCContext& ctx, uint8_t* base, uint32_t select_struct, int player,
                                                   int character) {
  namespace cf = doa4::costume_filter;
  namespace rcs = doa4::random_costume_slot;
  if (!RandomCostumeSlotEnabled() || player < 0 || player >= cf::kPlayers || character < 0 ||
      character >= int(doa4::costumes::kCharCount)) {
    return false;
  }
  const uint32_t list_count = SelectStructListCount(base, select_struct, uint32_t(character));
  const uint32_t actual_count = rcs::ActualCountFromList(list_count);
  if (actual_count == 0u) return false;
  cf::Category cat = cf::Category::kAll;
  if (cf::AnyFilteredCharacters() && doa4_costume_filter_slot_allowed(base, player) &&
      cf::LiveCatalog().HasMultipleCategories(character, actual_count)) {
    cf::SyncCharacter(cf::LivePlayers(), player, character);
    cat = cf::LivePlayers()[size_t(player)].category;
  }
  const auto opp = CollectOpponentCommitted(ctx, base, select_struct, character, actual_count);
  return cf::LiveCatalog().IsRandomSlotBlocked(character, actual_count, cat, opp);
}

extern "C" bool doa4_costume_filter_costume_confirmed_by_opponent(PPCContext& ctx, uint8_t* base,
                                                                  uint32_t select_struct, int player, int character,
                                                                  uint8_t costume) {
  namespace cf = doa4::costume_filter;
  namespace rcs = doa4::random_costume_slot;
  namespace sel = doa4::doa2u_select;
  if (player < 0 || player >= cf::kPlayers || character < 0 || character >= int(doa4::costumes::kCharCount)) {
    return false;
  }
  // A swimsuit judged by its colours is only blocked once every colour is taken, as in sub_825267D0.
  if (sel::AnyOutfitsOrRemote()) {
    const doa4::GuestBytes guest{[base](uint32_t a) { return base[a]; }, {}};
    const std::optional<sel::Dims> dims = sel::DimsForPlayer(guest, player, character, int(costume));
    if (sel::JudgedByColour(dims)) {
      return sel::AllRowsTaken(dims->rows, doa4_taken_mirror_rows(base, select_struct, character, int(costume),
                                                                  dims->underwear, dims->rows));
    }
  }
  const uint32_t list_count = SelectStructListCount(base, select_struct, uint32_t(character));
  const uint32_t actual_count = RandomCostumeSlotEnabled() ? rcs::ActualCountFromList(list_count) : list_count;
  const auto opp = CollectOpponentCommitted(ctx, base, select_struct, character, actual_count);
  return cf::LiveCatalog().IsCostumeClaimedByCommitted(character, costume, opp);
}

// Per-character RANDOM costume slot bridge for src/doa4_doa2u_hooks.cpp (sub_82525200 / sub_82525848).
extern "C" bool doa4_random_costume_is_cursor(const uint8_t* base, uint32_t select_struct, int character, int costume) {
  if (!RandomCostumeSlotEnabled() || character < 0 || character >= int(doa4::costumes::kCharCount) || costume < 0) {
    return false;
  }
  const uint32_t list_count = SelectStructListCount(base, select_struct, uint32_t(character));
  return doa4::random_costume_slot::IsRandomCursor(uint32_t(costume), list_count);
}

extern "C" bool doa4_random_costume_prepare_commit(PPCContext& ctx, uint8_t* base, uint32_t select_struct, int player,
                                                   int character, int costume, uint32_t lr, int r5, uint8_t* out_team,
                                                   uint8_t* out_idx, uint8_t* out_button, uint8_t* out_list_count,
                                                   bool* out_is_mode3) {
  namespace rcs = doa4::random_costume_slot;
  namespace sel = doa4::doa2u_select;
  if (!RandomCostumeSlotEnabled() || player < 0 || character < 0 || character >= int(doa4::costumes::kCharCount) ||
      costume < 0) {
    return false;
  }
  const uint32_t list_count = SelectStructListCount(base, select_struct, uint32_t(character));
  if (!rcs::IsRandomCursor(uint32_t(costume), list_count)) return false;

  const uint8_t button = rcs::UnderwearButtonFromConfirm(lr, r5);
  const bool is_mode3 =
      gate::InRoom() && Be32Bytes(base, kOnlineWord) != 0 && base[kRoomBase + kRoomModeOffset] == 2u;
  *out_button = button;
  *out_list_count = uint8_t(list_count);
  *out_is_mode3 = is_mode3;

  if (is_mode3) {
    const uint8_t ch = uint8_t(character);
    const uint32_t actual_count = rcs::ActualCountFromList(list_count);
    const uint8_t rmax = RetailMaxForCharacter(base, ch);
    const doa4::GuestBytes guest{[base](uint32_t a) { return base[a]; }, {}};
    rcs::RollInput in;
    in.character = ch;
    in.actual_count = actual_count;
    in.retail_max = rmax;
    in.underwear_button = button;
    if (doa4::costume_filter::AnyFilteredCharacters() && doa4_costume_filter_slot_allowed(base, player)) {
      const doa4::costume_filter::Category cat = doa4::costume_filter::LivePlayers()[size_t(player)].category;
      if (cat != doa4::costume_filter::Category::kAll) {
        in.allowed_costumes = doa4::costume_filter::LiveCatalog().FilteredCostumes(character, actual_count, cat);
      }
    }
    const rcs::RollResult rolled = rcs::RollRandomCostumeAndVariant(
        in,
        [&](uint8_t cos) -> rcs::CostumeMeta {
          if (const std::optional<int> first_model = sel::Variant0Model(guest, int(ch), int(cos))) {
            if (const std::optional<rcs::PartsPolicy> pol = rcs::LocalPolicyOf(int(ch), *first_model)) {
              return {pol, 1};
            }
          }
          return {std::nullopt, cos < rmax ? LiveRetailVarCount(base, ch, cos) : uint8_t(1)};
        },
        gate::HostDraw31);
    *out_team = 0xFF;
    *out_idx = 0xFF;
    base[select_struct + sel::kCursorCostumeOffset + uint32_t(character)] = rolled.costume;
    ctx.r5.u64 = rolled.variant;
    return true;
  }

  // Standard offline modes + DOA ONLINE shared select (Winner Stays / Tag): snapshot (team, idx) before
  // __imp__sub_82525848 increments slot_idx, and pass COS. 1 (0, 0) so sub_82525848 never reads OOB var[c][actual]
  // and renders a spoiler-free COS. 1 post-confirm box.
  const PPCContext saved = ctx;
  const unsigned csr = _mm_getcsr();
  ctx.r3.u64 = select_struct;
  sub_825261B8(ctx, base);
  const uint8_t team = uint8_t(ctx.r3.u32 & 1u);
  ctx.r3.u64 = select_struct;
  sub_82526430(ctx, base);
  const uint8_t idx = uint8_t(ctx.r3.u32 & 0xFFu);
  ctx = saved;
  _mm_setcsr(csr);
  *out_team = team;
  *out_idx = idx;
  base[select_struct + sel::kCursorCostumeOffset + uint32_t(character)] = 0;
  ctx.r5.u64 = 0;
  return true;
}

extern "C" void doa4_random_costume_finish_commit(uint8_t* base, uint32_t select_struct, int character, uint8_t team,
                                                  uint8_t idx, uint8_t button, uint8_t list_count, bool is_mode3) {
  namespace rcs = doa4::random_costume_slot;
  namespace sel = doa4::doa2u_select;
  if (character >= 0 && character < int(doa4::costumes::kCharCount) && list_count >= 2u) {
    base[select_struct + sel::kCursorCostumeOffset + uint32_t(character)] = uint8_t(list_count - 1u);
  }
  if (!is_mode3 && team < 2u && idx < 15u) {
    const uint32_t off = uint32_t(team) * 15u + uint32_t(idx);
    base[kCommittedCostumes + off] = rcs::kRandomCostumeSentinel;
    base[kCommittedVariants + off] = button;
    const int player = sel::PlayerIndex(select_struct);
    doa4::costume_filter::Category cat = doa4::costume_filter::Category::kAll;
    if (player >= 0 && doa4::costume_filter::AnyFilteredCharacters() &&
        doa4_costume_filter_slot_allowed(base, player)) {
      cat = doa4::costume_filter::LivePlayers()[size_t(player)].category;
    }
    doa4::costume_filter::RecordCommittedRandomCategory(team, idx, cat);
  }
}

// Reads Packet 19's pristine Mode 3 / Team Battle roster from room+283..688 and resolves every fighter onto this PC's
// local model + active-bout MatchCustomSync identically on Host, Joiner, and Spectator.
static gate::TeamBattleResolution ReadAndResolveTeamRoster(const uint8_t* base, gate::TeamBattleRoster* out_roster) {
  namespace cat = doa4::rpo::catalog;
  gate::TeamBattleRoster roster{};
  roster.team_counts[0] =
      std::min<uint32_t>(Be32Bytes(base, kRoomBase + kRoomRosterTeamCounts), uint32_t(gate::kTeamBattleMaxSlots));
  roster.team_counts[1] = std::min<uint32_t>(Be32Bytes(base, kRoomBase + kRoomRosterTeamCounts + 4u),
                                             uint32_t(gate::kTeamBattleMaxSlots));
  roster.team_remaining[0] = Be32Bytes(base, kRoomBase + kRoomRosterTeamRemaining);
  roster.team_remaining[1] = Be32Bytes(base, kRoomBase + kRoomRosterTeamRemaining + 4u);
  for (uint32_t t = 0; t < 2; ++t) {
    for (uint32_t i = 0; i < roster.team_counts[t]; ++i) {
      const uint32_t entry = kRoomBase + kRoomRosterEntries + t * kRoomRosterTeamStride + i * kRoomRosterSlotStride;
      roster.slots[t][i].owner_xuid = Be64Bytes(base, entry);
      roster.slots[t][i].character = base[entry + 11u];
      roster.slots[t][i].owner_model = base[entry + 12u];
    }
  }
  if (out_roster) *out_roster = roster;
  const auto local_idx = doa4::rpo::live::LocalCatalogIndex();
  const uint64_t own_xuid = doa4::rpo::live::Xuid();
  return gate::ResolveTeamBattleRoster(
      roster, own_xuid, local_idx ? &*local_idx : nullptr,
      [](uint64_t xuid) -> std::optional<cat::Catalog> {
        const std::optional<uint32_t> num = doa4::rpo::NumberOfXuid(xuid);
        return num ? doa4::rpo::live::MemberCatalogCopy(*num) : std::nullopt;
      });
}

// Mode 3 private select roster resolution (sub_825237A8, recomp.19.cpp:31910): temporarily translates remote peers'
// sender_model bytes in room+271 (room+299 + t*195 + i*13 + 12) into valid local models via ResolveTeamBattleRoster so
// the reverse costume walk succeeds, restores the pristine wire bytes immediately after, and updates MatchCustomSync.
REX_HOOK_RAW(sub_825237A8) {
  if (!gate::InRoom()) {
    __imp__sub_825237A8(ctx, base);
    return;
  }
  gate::TeamBattleRoster roster{};
  const gate::TeamBattleResolution res = ReadAndResolveTeamRoster(base, &roster);
  for (uint32_t t = 0; t < 2; ++t) {
    for (uint32_t i = 0; i < roster.team_counts[t]; ++i) {
      const uint32_t entry = kRoomBase + kRoomRosterEntries + t * kRoomRosterTeamStride + i * kRoomRosterSlotStride;
      DOA4_RB_ANNOUNCE(base + entry + 12u, 1);
      base[entry + 12u] = res.local_models[t][i];
    }
  }
  __imp__sub_825237A8(ctx, base);
  for (uint32_t t = 0; t < 2; ++t) {
    for (uint32_t i = 0; i < roster.team_counts[t]; ++i) {
      const uint32_t entry = kRoomBase + kRoomRosterEntries + t * kRoomRosterTeamStride + i * kRoomRosterSlotStride;
      DOA4_RB_ANNOUNCE(base + entry + 12u, 1);
      base[entry + 12u] = roster.slots[t][i].owner_model;
    }
  }
  gate::SetMatchCustomSync(res.needs_custom_sync);
}

// Team Battle roster copier (sub_823EE790, recomp.9.cpp:17051, called by sub_823ED940 on Host, Joiner, AND Spectator):
// copies room+299 into 0x83033A18 (which sub_823ED940 then copies into 0x830AD108). Temporarily translates every team
// fighter's sender_model onto this PC's local model across the call, restores pristine wire bytes in room+299
// afterwards, and sets MatchCustomSync symmetrically on Host, Joiner, and Spectator.
REX_HOOK_RAW(sub_823EE790) {
  if (!gate::InRoom()) {
    __imp__sub_823EE790(ctx, base);
    return;
  }
  gate::TeamBattleRoster roster{};
  const gate::TeamBattleResolution res = ReadAndResolveTeamRoster(base, &roster);
  for (uint32_t t = 0; t < 2; ++t) {
    for (uint32_t i = 0; i < roster.team_counts[t]; ++i) {
      const uint32_t entry = kRoomBase + kRoomRosterEntries + t * kRoomRosterTeamStride + i * kRoomRosterSlotStride;
      DOA4_RB_ANNOUNCE(base + entry + 12u, 1);
      base[entry + 12u] = res.local_models[t][i];
    }
  }
  __imp__sub_823EE790(ctx, base);
  for (uint32_t t = 0; t < 2; ++t) {
    for (uint32_t i = 0; i < roster.team_counts[t]; ++i) {
      const uint32_t entry = kRoomBase + kRoomRosterEntries + t * kRoomRosterTeamStride + i * kRoomRosterSlotStride;
      DOA4_RB_ANNOUNCE(base + entry + 12u, 1);
      base[entry + 12u] = roster.slots[t][i].owner_model;
    }
  }
  gate::SetMatchCustomSync(res.needs_custom_sync);
}

// Team Battle bout initializer (sub_823EDAE8, recomp.9.cpp:15222, called on Host, Joiner, AND Spectator): refreshes
// active indices from room+283..298 and loads the active pair from 0x830AD108 via sub_823E4480. Refreshes 0x830AD108
// models from pristine room+299 (never double-translating) and updates MatchCustomSync symmetrically across all peers.
REX_HOOK_RAW(sub_823EDAE8) {
  if (!gate::InRoom()) {
    __imp__sub_823EDAE8(ctx, base);
    return;
  }
  gate::TeamBattleRoster roster{};
  const gate::TeamBattleResolution res = ReadAndResolveTeamRoster(base, &roster);
  for (uint32_t t = 0; t < 2; ++t) {
    const uint32_t team_base = kTeamBattleActiveTable + t * 77u;
    for (uint32_t i = 0; i < roster.team_counts[t]; ++i) {
      if (roster.slots[t][i].character < doa4::rpo::catalog::kCharCount &&
          base[team_base + i * 5u] == roster.slots[t][i].character) {
        DOA4_RB_ANNOUNCE(base + team_base + i * 5u + 1u, 1);
        base[team_base + i * 5u + 1u] = res.local_models[t][i];
      }
    }
  }
  __imp__sub_823EDAE8(ctx, base);
  gate::SetMatchCustomSync(res.needs_custom_sync);
}

// Team Battle between-bout fighter advance (sub_823EE9B8, recomp.9.cpp:17354, called on Host, Joiner, AND Spectator):
// Case 0 preloads next fighter (cur_idx + 1) from 0x83033A18 via sub_823FE870; Case 2 calls sub_823EE870 to advance
// active indices from updated room+283..298. Refreshes 0x83033A18 models on Case 0 and updates MatchCustomSync whenever
// Case 2 executes (including 0->1->2 and 1->2 fallthroughs).
REX_HOOK_RAW(sub_823EE9B8) {
  if (!gate::InRoom()) {
    __imp__sub_823EE9B8(ctx, base);
    return;
  }
  const uint8_t prev_state = base[kTeamBattleState + 2u];
  if (prev_state == 0u) {
    gate::TeamBattleRoster roster{};
    const gate::TeamBattleResolution res = ReadAndResolveTeamRoster(base, &roster);
    for (uint32_t t = 0; t < 2; ++t) {
      const uint32_t team_base = kTeamBattleTable + t * 46u;
      for (uint32_t i = 0; i < roster.team_counts[t]; ++i) {
        if (roster.slots[t][i].character < doa4::rpo::catalog::kCharCount &&
            base[team_base + 1u + i] == roster.slots[t][i].character) {
          DOA4_RB_ANNOUNCE(base + team_base + 16u + i, 1);
          base[team_base + 16u + i] = res.local_models[t][i];
        }
      }
    }
  }
  __imp__sub_823EE9B8(ctx, base);
  if (prev_state <= 2u && base[kTeamBattleState + 2u] != 1u) {
    const gate::TeamBattleResolution res = ReadAndResolveTeamRoster(base, nullptr);
    gate::SetMatchCustomSync(res.needs_custom_sync);
  }
}

// Select-screen exit handler (sub_82522F88, recomp.19.cpp:30755): in DOA ONLINE it copies 0x831030BC[slot] into
// 0x83101F12 (remembered online costume). Because sub_82523120 restores 0xFE in 0x831030BC before returning, guard
// 0x83101F12 so 0xFE never leaks into the next select screen's cursor init (sub_82521478:28239).
REX_HOOK_RAW(sub_82522F88) {
  __imp__sub_82522F88(ctx, base);
  if (RandomCostumeSlotEnabled() && base[kSavedOnlineCostume] == doa4::random_costume_slot::kRandomCostumeSentinel) {
    base[kSavedOnlineCostume] = 0;
  }
}

// Costume duplicate check during character select (sub_825267D0, recomp.19.cpp:38864, called by sub_825265E0):
// 1) For DOAX2 swimsuits with multiple colour variants (dims->mirror_variants && rows > 1), allow opposing teams to
//    select the same COS. slot as long as at least one colour variant remains untaken; return 1 only when all R
//    colour variants are already committed by the opposing team. Retail costumes and DOA2U outfits stay unchanged.
// 2) A candidate on the RANDOM row is never a duplicate (allows mirror-match RANDOM vs RANDOM, and prevents infinite
//    skipping on a 1-costume character when the opponent already picked COS. 1).
// 3) An opposing player hovering or confirmed on RANDOM holds (other_list_count - 1) in other_s[112 + other_ch], which
//    in mixed-catalog DOA ONLINE shared select can numerically equal a peer's real costume index: mask opposing RANDOM
//    cursors to 0xFF across __imp__sub_825267D0 and restore unconditionally afterward.
REX_HOOK_RAW(sub_825267D0) {
  namespace rcs = doa4::random_costume_slot;
  namespace sel = doa4::doa2u_select;
  const uint32_t s = ctx.r3.u32;
  const uint32_t cand = ctx.r4.u32 & 0xFFu;
  const int player = sel::PlayerIndex(s);
  uint8_t ch = base[s + sel::kCharacterOffset];
  const uint32_t grid = Be32Bytes(base, s + 68u);
  const uint8_t cell = base[s + 28u];
  if (grid != 0u && cell < 24u && Be32Bytes(base, grid + uint32_t(cell) * 40u + 36u) == 3u) {
    ch = base[grid + uint32_t(cell) * 40u];
  }
  const bool random_on = RandomCostumeSlotEnabled();
  const bool cand_is_random =
      random_on && ch < doa4::costumes::kCharCount && rcs::IsRandomCursor(cand, SelectStructListCount(base, s, ch));
  if (cand_is_random) {
    ctx.r3.u64 = 0;
    return;
  }
  if (player >= 0 && ch < doa4::costumes::kCharCount && sel::AnyOutfitsOrRemote()) {
    const doa4::GuestBytes guest{[base](uint32_t a) { return base[a]; }, {}};
    const std::optional<sel::Dims> dims = sel::DimsForPlayer(guest, player, int(ch), int(cand));
    if (sel::JudgedByColour(dims)) {
      const uint32_t taken = doa4_taken_mirror_rows(base, s, int(ch), int(cand), dims->underwear, dims->rows);
      ctx.r3.u64 = sel::AllRowsTaken(dims->rows, taken) ? 1u : 0u;
      return;
    }
  }
  if (ch < doa4::costumes::kCharCount) {
    const uint32_t local_actual = rcs::ActualCountFromList(SelectStructListCount(base, s, ch));
    const auto opp = CollectOpponentCommitted(ctx, base, s, int(ch), local_actual);
    if (doa4::costume_filter::LiveCatalog().IsCostumeClaimedByCommitted(int(ch), uint8_t(cand), opp)) {
      ctx.r3.u64 = 1;
      return;
    }
  }
  if (!random_on) {
    __imp__sub_825267D0(ctx, base);
    return;
  }
  struct SavedCursor {
    uint32_t addr = 0;
    uint8_t value = 0;
  };
  std::array<SavedCursor, sel::kPlayers> saved{};
  size_t saved_count = 0;
  for (int p = 0; p < sel::kPlayers; ++p) {
    const uint32_t other_s = sel::kStructBase + uint32_t(p) * sel::kStructStride;
    if (other_s == s) continue;
    const uint8_t other_ch = base[other_s + sel::kCharacterOffset];
    if (other_ch >= doa4::costumes::kCharCount) continue;
    const uint32_t addr = other_s + sel::kCursorCostumeOffset + other_ch;
    const uint8_t cur = base[addr];
    if (rcs::IsRandomCursor(cur, SelectStructListCount(base, other_s, other_ch))) {
      saved[saved_count++] = {addr, cur};
      base[addr] = 0xFFu;
    }
  }
  __imp__sub_825267D0(ctx, base);
  for (size_t i = 0; i < saved_count; ++i) {
    base[saved[i].addr] = saved[i].value;
  }
}

// Same-team committed costume lookup (sub_82526AF8, recomp.19.cpp:39332): called by sub_82526960 during select
// (e.g. mode 8 Team Battle) to copy a same-team teammate's committed costume into *r5 -> select_struct[112 + char].
// Clamp 0xFE sentinel to 0 so select_struct[112 + char] never receives out-of-bounds 254.
REX_HOOK_RAW(sub_82526AF8) {
  const uint32_t out_ptr = ctx.r5.u32;
  __imp__sub_82526AF8(ctx, base);
  if (RandomCostumeSlotEnabled() && ctx.r3.u32 != 0 && out_ptr != 0 &&
      base[out_ptr] == doa4::random_costume_slot::kRandomCostumeSentinel) {
    base[out_ptr] = 0;
  }
}

// Match-start & Fight Again rematch resolution (sub_82523120, recomp.19.cpp:30988):
// 1) Whenever RandomCostumeSlotEnabled() (both offline initial/Fight Again AND DOA ONLINE Host shared select),
//    transiently resolves every committed 0xFE slot in 0x831030BC/0x8310321C via ResolveCommittedRandomSlots, runs
//    __imp__sub_82523120 on genuine rolled picks, and restores 0xFE + saved_button immediately after so offline
//    Versus Fight Again (Single & Tag) re-rolls fresh costumes on every rematch.
// 2) In DOA ONLINE rooms (online_room), also collects active fighters' ResolvedPicks from sub_82526B78
//    (lr 0x825231DC committed, 0x82523604 RANDOM) and updates MatchCustomSync.
REX_HOOK_RAW(sub_82523120) {
  namespace cat = doa4::rpo::catalog;
  namespace rcs = doa4::random_costume_slot;
  namespace sel = doa4::doa2u_select;
  const bool online_room = gate::InRoom() && Be32Bytes(base, kOnlineWord) != 0;
  const bool is_tag = ctx.r4.u32 != 0;

  std::vector<rcs::ResolvedRandomSlot> resolved_random;
  if (RandomCostumeSlotEnabled()) {
    const uint8_t team_counts[2] = {
        std::min<uint8_t>(base[kCommittedTeamCounts], 15u),
        std::min<uint8_t>(base[kCommittedTeamCounts + 1u], 15u),
    };
    std::vector<rcs::CommittedSlot> slots;
    slots.reserve(size_t(team_counts[0]) + size_t(team_counts[1]));
    bool any_random = false;
    for (uint8_t t = 0; t < 2u; ++t) {
      for (uint8_t i = 0; i < team_counts[t]; ++i) {
        const uint32_t off = uint32_t(t) * 15u + uint32_t(i);
        const uint8_t ch = base[kCommittedCharacters + off];
        const uint8_t cos = base[kCommittedCostumes + off];
        const uint8_t var = base[kCommittedVariants + off];
        slots.push_back({t, i, ch, cos, var});
        if (ch < doa4::costumes::kCharCount && cos == rcs::kRandomCostumeSentinel) any_random = true;
      }
    }
    if (any_random) {
      const bool use_guest_mt = !online_room && doa4::np::Active();
      const auto draw31 = [&]() -> uint32_t {
        if (!use_guest_mt) return gate::HostDraw31();
        const PPCContext saved = ctx;
        const unsigned csr = _mm_getcsr();
        sub_824061A0(ctx, base);
        const uint32_t v = ctx.r3.u32 & 0x7FFFFFFFu;
        ctx = saved;
        _mm_setcsr(csr);
        return v;
      };
      const auto owner_for = [&](const rcs::CommittedSlot& s) -> rcs::SlotOwnerInfo {
        const uint8_t c = s.character;
        const uint8_t rmax = RetailMaxForCharacter(base, c);
        if (online_room) {
          const int select_slot = (is_tag && s.idx >= 1u) ? int(s.team + 2u) : int(s.team);
          const SlotOwner owner = SharedSelectSlotOwner(base, select_slot);
          std::optional<cat::Catalog> owner_cat;
          if (owner.known && !owner.is_local) {
            if (owner.peer_number != 0) owner_cat = doa4::rpo::live::MemberCatalogCopy(owner.peer_number);
          } else if (owner.known && owner.is_local) {
            owner_cat = LocalCatalogCopy();
          }
          const uint32_t actual = std::min<uint32_t>(
              cat::TotalCountFor(owner_cat ? &*owner_cat : nullptr, c, rmax), rcs::kMaxRealCostumes);
          std::vector<uint8_t> allowed;
          if (owner.known && owner.is_local && doa4_costume_filter_slot_allowed(base, select_slot) &&
              doa4::costume_filter::AnyFilteredCharacters()) {
            const doa4::costume_filter::Category fcat = doa4::costume_filter::CommittedRandomCategory(s.team, s.idx);
            if (fcat != doa4::costume_filter::Category::kAll) {
              allowed = doa4::costume_filter::LiveCatalog().FilteredCostumes(int(c), actual, fcat);
            }
          }
          return {actual, rmax, [base, c, rmax, owner_cat = std::move(owner_cat)](uint8_t cos) -> rcs::CostumeMeta {
                    if (owner_cat) {
                      if (const cat::CatalogEntry* entry = cat::FindByCostume(*owner_cat, c, cos)) {
                        if (entry->rows > 1 || entry->underwear > 1) {
                          return {rcs::PolicyFromRemoteCatalogEntry(c, entry->underwear, entry->rows, entry->default_row),
                                  1};
                        }
                        return {std::nullopt, 1};
                      }
                    }
                    return {std::nullopt, cos < rmax ? LiveRetailVarCount(base, c, cos) : uint8_t(1)};
                  },
                  std::move(allowed)};
        }
        // Offline play: read list_count from kCountCopy (stripping +1 RANDOM row) and local DOA2U policies.
        const uint32_t select_slot = (is_tag && s.idx >= 1u) ? uint32_t(s.team + 2u) : uint32_t(s.team);
        uint32_t lc = SelectStructListCount(base, sel::kStructBase + select_slot * sel::kStructStride, c);
        if (lc == 0u && select_slot >= 2u) {
          lc = SelectStructListCount(base, sel::kStructBase + uint32_t(s.team) * sel::kStructStride, c);
        }
        if (lc == 0u && s.team < doa4::costumes::kCountCopyPlayers) {
          lc = base[doa4::costumes::kCountCopy + uint32_t(s.team) * doa4::costumes::kCountCopyRow + c];
        }
        if (lc == 0u) {
          lc = rcs::ListCountWithRandom(base[doa4::costumes::kMaxTable + c]);
        }
        const uint32_t actual = rcs::ActualCountFromList(lc);
        std::vector<uint8_t> allowed;
        if (doa4::costume_filter::AnyFilteredCharacters()) {
          const doa4::costume_filter::Category fcat = doa4::costume_filter::CommittedRandomCategory(s.team, s.idx);
          if (fcat != doa4::costume_filter::Category::kAll) {
            allowed = doa4::costume_filter::LiveCatalog().FilteredCostumes(int(c), actual, fcat);
          }
        }
        return {actual, rmax, [base, c, rmax](uint8_t cos) -> rcs::CostumeMeta {
                  const doa4::GuestBytes guest{[base](uint32_t a) { return base[a]; }, {}};
                  if (const std::optional<int> first_model = sel::Variant0Model(guest, int(c), int(cos))) {
                    if (const std::optional<rcs::PartsPolicy> pol = rcs::LocalPolicyOf(int(c), *first_model)) {
                      return {pol, 1};
                    }
                  }
                  return {std::nullopt, cos < rmax ? LiveRetailVarCount(base, c, cos) : uint8_t(1)};
                },
                std::move(allowed)};
      };
      resolved_random = rcs::ResolveCommittedRandomSlots(slots, owner_for, draw31);
      for (const rcs::ResolvedRandomSlot& r : resolved_random) {
        const uint32_t off = uint32_t(r.team) * 15u + uint32_t(r.idx);
        base[kCommittedCostumes + off] = r.rolled_costume;
        base[kCommittedVariants + off] = r.rolled_variant;
        REXLOG_INFO("[doa4][RANDOM] costume slot: team {} idx {} charId {:#x} -> costume #{} variant {} (button {})",
                    r.team, r.idx, base[kCommittedCharacters + off], r.rolled_costume + 1u, r.rolled_variant,
                    r.saved_button);
      }
    }
  }

  std::vector<cat::ResolvedPick> picks;
  auto* prev = tls_shared_match_picks;
  if (online_room) tls_shared_match_picks = &picks;
  __imp__sub_82523120(ctx, base);
  if (online_room) tls_shared_match_picks = prev;

  for (const rcs::ResolvedRandomSlot& r : resolved_random) {
    const uint32_t off = uint32_t(r.team) * 15u + uint32_t(r.idx);
    base[kCommittedCostumes + off] = rcs::kRandomCostumeSentinel;
    base[kCommittedVariants + off] = r.saved_button;
  }
  if (online_room) gate::SetMatchCustomSync(cat::MatchNeedsCustomSync(picks));
}

// Host select-exit table writer (sub_8253E440, recomp.20.cpp:18597): writes local fight tables AND copies the 4
// active fighters into room+254..261 right before Host broadcasts Packet 23 (sub_82437440, recomp.20.cpp:20182).
// Preserves each active fighter's OWNER-CANONICAL model in room+254..261 so Host never erases a remote peer's custom
// costume on the wire with Host's own local/fill-in model.
REX_HOOK_RAW(sub_8253E440) {
  namespace cat = doa4::rpo::catalog;
  if (!gate::InRoom() || Be32Bytes(base, kOnlineWord) == 0) {
    __imp__sub_8253E440(ctx, base);
    return;
  }
  const bool is_mode3 = base[kRoomBase + kRoomModeOffset] == 2;
  uint8_t mode3_char[4]{255, 255, 255, 255};
  uint8_t mode3_model[4]{255, 255, 255, 255};
  bool mode3_valid[4]{};
  if (is_mode3) {
    const uint32_t tc[2] = {
        std::min<uint32_t>(Be32Bytes(base, kRoomBase + kRoomRosterTeamCounts), 15u),
        std::min<uint32_t>(Be32Bytes(base, kRoomBase + kRoomRosterTeamCounts + 4), 15u),
    };
    for (uint32_t team = 0; team < 2; ++team) {
      for (uint32_t idx = 0; idx < 2; ++idx) {
        if (idx >= tc[team]) continue;
        const uint32_t entry =
            kRoomBase + kRoomRosterEntries + team * kRoomRosterTeamStride + idx * kRoomRosterSlotStride;
        const uint8_t c = base[entry + 11];
        const uint8_t m = base[entry + 12];
        if (c < cat::kCharCount && m != 255u) {
          const uint32_t ws = ((idx & 1u) << 1) | (team & 1u);
          mode3_char[ws] = c;
          mode3_model[ws] = m;
          mode3_valid[ws] = true;
        }
      }
    }
  }
  std::array<uint8_t, 4> shared_owner_models{255, 255, 255, 255};
  auto* prev_owner = tls_shared_owner_models;
  tls_shared_owner_models = is_mode3 ? nullptr : &shared_owner_models;
  __imp__sub_8253E440(ctx, base);
  tls_shared_owner_models = prev_owner;
  if (base[kGameModeByte] != 8 && IsRoomHost(ctx, base)) {
    for (uint32_t ws = 0; ws < 4; ++ws) {
      const uint32_t pair = kRoomBase + kRoomActiveFightersOffset + ws * 2u;
      if (is_mode3) {
        if (mode3_valid[ws] && base[pair] == mode3_char[ws]) {
          DOA4_RB_ANNOUNCE(base + pair + 1, 1);
          base[pair + 1] = mode3_model[ws];
        }
      } else {
        if (shared_owner_models[ws] != 255u && base[pair] < cat::kCharCount) {
          DOA4_RB_ANNOUNCE(base + pair + 1, 1);
          base[pair + 1] = shared_owner_models[ws];
        }
      }
    }
  }
}

// Common online match-fighter consumer (sub_823E8AF8, recomp.9.cpp:3753, called on Host, Joiner, AND Spectator from
// sub_823EC650 / sub_823EC7A8 / sub_823EEF30): reads room+254..261 (Packet 23 owner-canonical models), populates
// 0x83036844 and calls sub_823E4480 -> 0x830BD108 / 0x830BD08C. Translates each active fighter onto THIS PC's local
// model across the call, restores pristine owner-canonical bytes in room+254..261 afterwards, and sets MatchCustomSync
// identically on Host, Joiner, and Spectator.
REX_HOOK_RAW(sub_823E8AF8) {
  namespace cat = doa4::rpo::catalog;
  if (!gate::InRoom()) {
    __imp__sub_823E8AF8(ctx, base);
    return;
  }
  const bool is_tag = base[kIsTagByte] != 0;
  const uint32_t num_slots = is_tag ? 4u : 2u;
  const bool swap = (base[kRoomBase + kRoomSwapOffset] & 1u) != 0;
  const bool team0_2p = (base[kTeam2pBytes] & 1u) != 0;
  const bool team1_2p = (base[kTeam2pBytes + 1] & 1u) != 0;
  const uint32_t member_count = Be32Bytes(base, kRoomBase + kRoomMemberCountOffset);

  gate::MatchFighterSlot slots[4]{};
  for (uint32_t s = 0; s < num_slots; ++s) {
    const uint32_t pair = kRoomBase + kRoomActiveFightersOffset + s * 2u;
    slots[s].character = base[pair];
    slots[s].owner_model = base[pair + 1];
    const int member = gate::MemberForSelectSlot(int(s), is_tag, swap, team0_2p, team1_2p);
    if (member >= 0 && uint32_t(member) < member_count && uint32_t(member) < 16u) {
      slots[s].owner_xuid = Be64Bytes(base, kRoomBase + kRoomMembersOffset + uint32_t(member) * kRoomMemberStride);
    }
  }

  const auto local_idx = doa4::rpo::live::LocalCatalogIndex();
  const uint64_t own_xuid = doa4::rpo::live::Xuid();
  const gate::MatchResolution res = gate::ResolveMatchFighters(
      std::span<const gate::MatchFighterSlot>(slots, num_slots), own_xuid, local_idx ? &*local_idx : nullptr,
      [](uint64_t xuid) -> std::optional<cat::Catalog> {
        const std::optional<uint32_t> num = doa4::rpo::NumberOfXuid(xuid);
        return num ? doa4::rpo::live::MemberCatalogCopy(*num) : std::nullopt;
      });

  for (uint32_t s = 0; s < num_slots; ++s) {
    DOA4_RB_ANNOUNCE(base + kRoomBase + kRoomActiveFightersOffset + s * 2u + 1u, 1);
    base[kRoomBase + kRoomActiveFightersOffset + s * 2u + 1u] = res.local_models[s];
  }
  __imp__sub_823E8AF8(ctx, base);
  for (uint32_t s = 0; s < num_slots; ++s) {
    DOA4_RB_ANNOUNCE(base + kRoomBase + kRoomActiveFightersOffset + s * 2u + 1u, 1);
    base[kRoomBase + kRoomActiveFightersOffset + s * 2u + 1u] = slots[s].owner_model;
  }
  gate::SetMatchCustomSync(res.needs_custom_sync);
}

// Survival next-challenger preloader (sub_823ED878, recomp.9.cpp:14882): reads queue slot 2 at room+86
// ({be64 xuid, u8 charId at +94, u8 sender_model at +95}) when queue count (be32 at room+58) > 2, and passes
// (charId, model) to sub_823FEF10 -> sub_823FE870. Translates remote peer's sender_model onto THIS PC's local
// model via ResolveRemoteModel across the call, restoring the pristine wire byte in room+95 afterwards.
REX_HOOK_RAW(sub_823ED878) {
  namespace cat = doa4::rpo::catalog;
  if (!gate::InRoom()) {
    __imp__sub_823ED878(ctx, base);
    return;
  }
  const uint32_t queue_count = Be32Bytes(base, kRoomBase + kRoomMemberCountOffset);
  bool modified = false;
  uint8_t saved_model = 255u;
  constexpr uint32_t kSlot2Offset = kRoomMembersOffset + 2u * kRoomMemberStride;  // room+86 (+8 charId=94, +9 model=95)
  if (queue_count > 2u) {
    const uint32_t slot2 = kRoomBase + kSlot2Offset;
    const uint64_t slot_xuid = Be64Bytes(base, slot2);
    const uint8_t char_id = base[slot2 + 8u];
    const uint8_t sender_model = base[slot2 + 9u];
    const uint64_t own_xuid = doa4::rpo::live::Xuid();
    if (slot_xuid != 0 && (own_xuid == 0 || slot_xuid != own_xuid) && char_id < cat::kCharCount &&
        sender_model != 255u) {
      const auto local_idx = doa4::rpo::live::LocalCatalogIndex();
      if (local_idx) {
        const std::optional<uint32_t> num = doa4::rpo::NumberOfXuid(slot_xuid);
        const std::optional<cat::Catalog> peer_cat =
            num ? doa4::rpo::live::MemberCatalogCopy(*num) : std::nullopt;
        const cat::ResolvedPick resolved =
            cat::ResolveRemoteModel(*local_idx, peer_cat ? &*peer_cat : nullptr, char_id, sender_model);
        if (resolved.model != sender_model) {
          saved_model = sender_model;
          DOA4_RB_ANNOUNCE(base + slot2 + 9u, 1);
          base[slot2 + 9u] = resolved.model;
          modified = true;
        }
      }
    }
  }
  __imp__sub_823ED878(ctx, base);
  if (modified) {
    DOA4_RB_ANNOUNCE(base + kRoomBase + kSlot2Offset + 9u, 1);
    base[kRoomBase + kSlot2Offset + 9u] = saved_model;
  }
}

// The Tatami stage's rule (r3 returned, no argument): see the header comment. The original is a pure function of the
// profile (lwz 23752(0x8303xxxx) = unlocks::kProfilePointer), so ours answers from the same bytes. In a DOA ONLINE room
// the answer is 1 (the fixed set's stage rules).
REX_HOOK_RAW(sub_82537350) {
  if (FixedIf(gate::RetailOnly())) {
    ctx.r3.u64 = 1;
    return;
  }
  static const bool trace = std::getenv("DOA4_SUITS_TATAMI_TRACE") != nullptr;
  if (!g_suit_counts_on.load(std::memory_order_acquire) || !CountCopyOffline()) {  // a session keeps the game's rule
    __imp__sub_82537350(ctx, base);
    return;
  }
  const doa4::GuestBytes guest{[base](uint32_t address) { return base[address]; }, {}};
  const uint32_t profile = guest.ReadBe32(doa4::unlocks::kProfilePointer);
  const uint32_t mine = doa4::unlocks::TatamiOpen(guest, profile) ? 1u : 0u;
  if (trace) {
    const uint64_t r3 = ctx.r3.u64, r4 = ctx.r4.u64, r5 = ctx.r5.u64, r6 = ctx.r6.u64, r7 = ctx.r7.u64, r8 = ctx.r8.u64,
                   r9 = ctx.r9.u64, r10 = ctx.r10.u64, r11 = ctx.r11.u64;
    __imp__sub_82537350(ctx, base);
    static std::atomic<int> logs{0};
    if (logs.fetch_add(1, std::memory_order_relaxed) < 40) {
      REXLOG_INFO("[doa4][SUITS] tatami rule: the game says {}, ours says {} (profile {:#x}, thread {})", ctx.r3.u32, mine,
                  profile, rex::platform::GetCallerSystemThreadID());
    }
    ctx.r4.u64 = r4; ctx.r5.u64 = r5; ctx.r6.u64 = r6; ctx.r7.u64 = r7; ctx.r8.u64 = r8; ctx.r9.u64 = r9;
    ctx.r10.u64 = r10; ctx.r11.u64 = r11; (void)r3;
  }
  ctx.r3.u64 = mine;
}

REX_HOOK_RAW(sub_82408398) {
  static const bool trace = std::getenv("DOA4_SUITS_COMPLETE_TRACE") != nullptr;
  if (!g_suit_counts_on.load(std::memory_order_acquire) || !CountCopyOffline()) {  // a session keeps the game's rule
    __imp__sub_82408398(ctx, base);
    return;
  }
  const doa4::GuestBytes guest{[base](uint32_t address) { return base[address]; }, {}};
  const uint32_t profile = guest.ReadBe32(doa4::unlocks::kProfilePointer);
  const uint8_t character = uint8_t(ctx.r3.u32);
  const uint32_t mine = doa4::unlocks::CostumesComplete(guest, profile, character, true) ? 1u : 0u;
  if (trace) {
    __imp__sub_82408398(ctx, base);
    static std::atomic<int> logs{0};
    if (logs.fetch_add(1, std::memory_order_relaxed) < 40) {
      REXLOG_INFO("[doa4][SUITS] complete rule: charId {:#x} the game says {}, ours says {} (thread {}, lr {:#x})",
                  character, ctx.r3.u32, mine, rex::platform::GetCallerSystemThreadID(), uint32_t(ctx.lr));
    }
  }
  ctx.r3.u64 = mine;
}

// The character select's RANDOM picks (doa4_random_costume.h): sub_825211D0(r3 = a shuffle bag) deals the bag's next card.
// The hook acts at two sites of the resolver sub_82523120 (random_costume::SiteOf: return address AND bag); the bag
// always still deals (its state moves as before), and every other deal is left alone.
// - The costume draw (return kDrawReturn, r3 = the costume bag): the card is replaced by a costume drawn evenly from the
//   pool. There the caller keeps the player's struct in r29 (its count copy row at +8), the character in r30 and the count
//   it read in r31 (all callee-saved, so as they were before the call); after the call it takes r3 % r31, and
//   r3 + 1 % r31 when the other player has the same character and costume. A pool below the count (both players of a
//   mixed session: no swimsuits) is written to r31 as well, so that step stays inside it.
// - The fighter deal (B2; return kCharacterDrawReturn, r3 = the 24-card character deck): the caller has counted the
//   pickable roster rows in r31 (zeroed at 0x82523418, counted at 0x82523434-0x82523450, callee-saved) and takes
//   r3 % r31, which is uneven. In a DOA ONLINE room the card is replaced by an even index in [0, r31); elsewhere it is
//   kept.
// Where the draws come from (random_costume::ActionFor): outside DOA ONLINE rooms (offline, DOA4 Online's own netplay, a
// recording and its replay) the costume takes the game's own draws, the gameplay generator sub_824061A0, which are the
// same on both PCs of our netplay and in a recording and its replay; the fighter deal is the game's own. In a DOA ONLINE
// room (rpo::gate::RetailOnly) only the resolving PC runs the resolver and the pick reaches the other PC (pairs b2_pc,
// b2_pe, the user's log, ledger L22ft), so both the fair fighter and the costume take their draws from the host
// generator rpo::gate::HostDraw31.
REX_HOOK_RAW(sub_825211D0) {
  using doa4::random_costume::DealAction;
  using doa4::random_costume::DealSite;
  const uint32_t lr = uint32_t(ctx.lr);
  const uint32_t bag = ctx.r3.u32;
  __imp__sub_825211D0(ctx, base);
  const DealSite site = doa4::random_costume::SiteOf(lr, bag);
  if (site == DealSite::kNone) return;
  const bool retail_only = doa4::rpo::gate::RetailOnly();  // read once: both branches use this value
  const DealAction action = doa4::random_costume::ActionFor(site, retail_only);
  if (action == DealAction::kKeep) return;
  if (action == DealAction::kFairCharacter) {
    const uint32_t pickable = ctx.r31.u32;
    const uint32_t card = ctx.r3.u32;
    const uint32_t index = doa4::random_costume::FairCharacterIndex(pickable, doa4::rpo::gate::HostDraw31);
    ctx.r3.u64 = index;
    static std::atomic<int> s_fair_logged{0};
    if (s_fair_logged.fetch_add(1) < 32)
      REXLOG_INFO("[doa4][RANDOM] fair fighter: player row {} (loop player {}) deck card {} -> pickable index {} of {}, "
                  "card % pickable would be {} (DOA ONLINE: host roll, thread {})",
                  uint32_t(base[ctx.r29.u32 + 8]), ctx.r28.u32, card, index, pickable,
                  pickable != 0 ? card % pickable : 0u, rex::platform::GetCallerSystemThreadID());
    return;
  }
  const bool host_draws = action == DealAction::kCostumeHostDraws;
  const uint32_t raw_count = ctx.r31.u32;
  const uint32_t count =
      RandomCostumeSlotEnabled() ? doa4::random_costume_slot::ActualCountFromList(raw_count) : raw_count;
  const uint32_t character = ctx.r30.u32 & 0xFF;
  const uint32_t row = base[ctx.r29.u32 + 8];
  const std::optional<uint8_t> holders = doa4::np::SessionMixedSuitHolders();
  const bool suits_off = doa4::random_costume::SuitsOff(holders.has_value(), row);  // a mixed session: no suit on RANDOM
  uint8_t table_max = 0, suits = 0;
  if (character < doa4::costumes::kCharCount) {
    table_max = base[doa4::costumes::kMaxTable + character];
    if (g_suit_counts_on.load(std::memory_order_acquire)) suits = g_suit_counts[character];
  }
  // Task 5: in a DOA ONLINE room, each player's RANDOM pool uses their own (or peer's) room catalog so importers
  // include custom costumes while non-importers stay at RetailMax. Outside rooms, unchanged.
  uint32_t pool = 1;
  if (retail_only) {
    const int slot = doa4::doa2u_select::PlayerIndex(ctx.r29.u32);
    const std::optional<doa4::rpo::catalog::Catalog> slot_cat =
        slot >= 0 ? CatalogForRoomSlot(base, slot) : LocalCatalogCopy();
    pool = doa4::rpo::gate::RandomPoolForRoom(uint8_t(character), count, RetailMaxOrNone(),
                                              slot_cat ? &*slot_cat : nullptr);
  } else {
    pool = doa4::random_costume::Pool(count, table_max, suits, suits_off);
  }
  uint32_t costume = 0;
  if (host_draws) {
    // B2: a DOA ONLINE room: the host generator (only this PC resolves the pick)
    costume = doa4::random_costume::UniformBelow(pool, doa4::rpo::gate::HostDraw31);
  } else {
    const uint64_t saved_lr = ctx.lr;
    costume = doa4::random_costume::UniformBelow(pool, [&] {
      sub_824061A0(ctx, base);  // the gameplay Mersenne Twister 0x833F7600: 31 bits in r3
      return ctx.r3.u32;
    });
    ctx.lr = saved_lr;
  }
  if (pool != raw_count) ctx.r31.u64 = pool;
  ctx.r3.u64 = costume;
  static std::atomic<int> s_logged{0};
  if (s_logged.fetch_add(1) < 32)
    REXLOG_INFO("[doa4][RANDOM] player row {} (loop player {}) charId {:#x}: costume #{} of a pool of {} (count {}, holders {}{}{})",
                row, ctx.r28.u32, character, costume + 1, pool, count,
                holders ? std::to_string(*holders) : std::string("-"), suits_off ? ", mixed session: no swimsuits" : "",
                host_draws ? ", DOA ONLINE: host roll" : "");
}

// A lobby's costume list (Task 13, ruling C112): our copy of the drawer draws a 13-row window, every frame, whatever the
// table's state; the mode only picks what a row is made of. With the lobby table still named by the pointer word the copy
// runs inside a ListingScope, as the original does below (no id of the window is one the resolver rewrites; the scope
// keeps the steering of ids 133-139 exactly as it is for the original). The pointer check and its WARN are the original
// branch's.
static void DrawWindow(PPCContext& ctx, uint8_t* base) {
  const uint32_t table = g_label_table.load(std::memory_order_acquire);
  const uint32_t word = Be32(base, doa4::labels::kSheetPointer);
  if (table != 0 && word != table && !g_label_table_lost.exchange(true)) {
    REXLOG_WARN("[doa4][SUITS] costume labels: the sheet-6 sprite table pointer is {:#x}, no longer the extended "
                "table {:#x}; labels past COS. 10 are left to the game",
                word, table);
  }
  const doa4::select_window::Mode mode = doa4::suits::WindowMode(word);
  const doa4::labels::DigitInk* ink = g_window_ink.load(std::memory_order_acquire);
  if (table != 0 && word == table) {
    const doa4::labels::ListingScope listing;
    doa4::select_drawer::Draw(ctx, base, mode, ink);
    if (g_label_trace) TraceListEnd();
  } else {
    doa4::select_drawer::Draw(ctx, base, mode, ink);
  }
}

REX_HOOK_RAW(sub_82528190) {
  if (g_count_trace && g_suit_counts_on.load(std::memory_order_acquire) && CountCopyOffline()) CheckRowsAtDrawer(base);
  if (g_select_window.load(std::memory_order_acquire)) {  // a lobby (Task 13); a match process never sets it
    DrawWindow(ctx, base);
    return;
  }
  const uint32_t table = g_label_table.load(std::memory_order_acquire);
  if (table == 0) {
    __imp__sub_82528190(ctx, base);
    return;
  }
  // The measured invariant (no game code writes the pointer array: Task 9b fix 1 census), checked at
  // run time: rewriting to 197+ is only safe while the word still names the extended table.
  if (Be32(base, doa4::labels::kSheetPointer) != table) {
    if (!g_label_table_lost.exchange(true)) {
      REXLOG_WARN("[doa4][SUITS] costume labels: the sheet-6 sprite table pointer is {:#x}, no longer the extended "
                  "table {:#x}; labels past COS. 10 are left to the game",
                  Be32(base, doa4::labels::kSheetPointer), table);
    }
    __imp__sub_82528190(ctx, base);
    return;
  }
  const doa4::labels::ListingScope listing;
  __imp__sub_82528190(ctx, base);
  if (g_label_trace) TraceListEnd();
}

REX_HOOK_RAW(sub_823BF210) {
  if (doa4::labels::Listing()) {
    const doa4::GuestBytes guest{[base](uint32_t address) { return base[address]; },
                                 [base](uint32_t address, uint8_t value) { DOA4_RB_ANNOUNCE(base + address, 1); base[address] = value; }};
    const bool rewritten = doa4::labels::RewriteDrawStruct(guest, ctx.r4.u32);
    if (rewritten && g_label_trace) TraceRewrite();
  }
  __imp__sub_823BF210(ctx, base);
}

// The frame flush's two sprite cases (command in r5, sprite id at +32): trace only.
REX_HOOK_RAW(sub_823C1280) {
  if (g_label_trace) TraceFlush(0, Be32(base, ctx.r5.u32 + 32));
  doa4::ultrawide::Call_sub_823C1280(ctx, base);  // __imp__, or its ultrawide copy (doa4_ultrawide_copies.cpp)
}

REX_HOOK_RAW(sub_823C15E8) {
  if (g_label_trace) TraceFlush(1, Be32(base, ctx.r5.u32 + 32));
  doa4::ultrawide::Call_sub_823C15E8(ctx, base);  // __imp__, or its ultrawide copy (doa4_ultrawide_copies.cpp)
}

// The costume lookup sub_82526B78(character r3, costume r4, variant r5) -> model r3 (a leaf: list[c][sum(var[c][0..
// costume)) + variant], 0 when outside her list).
// 1) doa4_doa2u_preview_lookup_args (at preview lr 0x82526D90) sets r5 for DOA2U second-list preview/commit.
// 2) In DOA ONLINE shared select (Task 5), for any remote slot call site (verified in recomp.19.cpp: 0x82521F14,
//    0x82523604 -> r29; 0x825267AC -> r31; 0x82526D90, 0x82526FE4 -> r30; 0x825231DC -> r25/r6-r24/sp+268),
//    ResolveRemoteCostume maps remote non-retail picks onto this PC's local model (or COS 1 fill-in).
// 3) Pure retail picks, local player picks (including local custom costumes), and offline play run __imp__sub_82526B78.
REX_HOOK_RAW(sub_82526B78) {
  namespace cat = doa4::rpo::catalog;
  namespace sel = doa4::doa2u_select;
  namespace rcs = doa4::random_costume_slot;
  const uint32_t lr = uint32_t(ctx.lr);
  if (RandomCostumeSlotEnabled()) {
    const uint32_t c_in = ctx.r3.u32 & 0xFFu;
    const uint32_t cos_in = ctx.r4.u32 & 0xFFu;
    uint32_t preview_struct = 0;
    if (lr == sel::kPreviewLookup || lr == 0x82526FE4u) {
      preview_struct = ctx.r30.u32;
    } else if (lr == 0x82521F14u) {
      preview_struct = ctx.r29.u32;
    } else if (lr == 0x825267ACu) {
      preview_struct = ctx.r31.u32;
    }
    const int preview_player = preview_struct != 0 ? sel::PlayerIndex(preview_struct) : -1;
    const uint32_t list_count = preview_player >= 0 ? SelectStructListCount(base, preview_struct, c_in) : 0u;
    const bool on_random_row = preview_player >= 0 && rcs::IsRandomCursor(cos_in, list_count);
    if (on_random_row || cos_in == rcs::kRandomCostumeSentinel) {
      uint32_t preview_cos = 0u;
      if (preview_player >= 0 && doa4::costume_filter::AnyFilteredCharacters() &&
          doa4_costume_filter_slot_allowed(base, preview_player)) {
        const auto active_cat = doa4::costume_filter::LivePlayers()[size_t(preview_player)].category;
        if (active_cat != doa4::costume_filter::Category::kAll) {
          const uint32_t actual = rcs::ActualCountFromList(list_count);
          const auto filtered = doa4::costume_filter::LiveCatalog().FilteredCostumes(int(c_in), actual, active_cat);
          if (!filtered.empty()) preview_cos = filtered[0];
        }
      }
      ctx.r4.u64 = preview_cos;
      ctx.r5.u64 = 0;
    }
  }
  doa4_doa2u_preview_lookup_args(ctx, base);
  const uint8_t character = uint8_t(ctx.r3.u32 & 0xFFu);
  // sub_82523120 loads costume (r4) and variant (r5) via extsb (recomp.19.cpp:31075, 31083): mask to 8 bits so
  // costumes 128..254 are never sign-extended past 255 and OOB 0xFF stays cleanly identifiable.
  const uint32_t costume = ctx.r4.u32 & 0xFFu;
  uint32_t variant = ctx.r5.u32 & 0xFFu;
  const auto roll_rng = [&]() -> uint32_t {
    if (gate::RetailOnly()) return gate::HostDraw31();
    const PPCContext saved = ctx;
    const unsigned csr = _mm_getcsr();
    sub_824061A0(ctx, base);
    const uint32_t v = ctx.r3.u32 & 0x7FFFFFFFu;
    ctx = saved;
    _mm_setcsr(csr);
    return v;
  };
  int slot = -1;
  int wire_slot = -1;
  bool is_remote = false;
  if (InSharedRoomSelect(base)) {
    if (lr == 0x82521F14u) {
      slot = sel::PlayerIndex(ctx.r29.u32);
    } else if (lr == 0x82523604u) {
      slot = sel::PlayerIndex(ctx.r29.u32);
      const uint32_t team = ctx.r28.u32, idx = ctx.r26.u32;
      if (team < 2u && idx < 2u) wire_slot = int(((idx & 1u) << 1) | (team & 1u));
    } else if (lr == 0x825267ACu) {
      slot = sel::PlayerIndex(ctx.r31.u32);
    } else if (lr == 0x82526D90u || lr == 0x82526FE4u) {
      slot = sel::PlayerIndex(ctx.r30.u32);
    } else if (lr == 0x825231DCu) {
      const uint32_t team = ctx.r25.u32;
      const uint32_t idx = ctx.r6.u32 - ctx.r24.u32;
      const bool is_tag = Be32Bytes(base, ctx.r1.u32 + 268u) != 0;
      if (team < 2u && idx < 15u) slot = (is_tag && idx >= 1u) ? int(team + 2u) : int(team);
      if (team < 2u && idx < 2u) wire_slot = int(((idx & 1u) << 1) | (team & 1u));
    }
    if (slot >= 0) {
      const SlotOwner owner = SharedSelectSlotOwner(base, slot);
      if (owner.known && !owner.is_local) {
        is_remote = true;
        const auto local_idx = doa4::rpo::live::LocalCatalogIndex();
        const std::optional<cat::Catalog> peer_cat =
            owner.peer_number ? doa4::rpo::live::MemberCatalogCopy(owner.peer_number) : std::nullopt;
        if (rcs::IsRandomCharacterLookupSite(lr) && character < doa4::costumes::kCharCount && costume < 255u) {
          std::optional<rcs::PartsPolicy> policy;
          if (peer_cat) {
            if (const cat::CatalogEntry* entry = cat::FindByCostume(*peer_cat, character, uint8_t(costume))) {
              if (entry->rows > 1 || entry->underwear > 1) {
                policy = rcs::PolicyFromRemoteCatalogEntry(character, entry->underwear, entry->rows, entry->default_row);
              }
            }
          }
          const uint8_t rolled_var = rcs::RollRandomCharacterVariant(policy, roll_rng);
          variant = rolled_var;
          ctx.r5.u64 = rolled_var;
        }
        if (local_idx && costume < 255u) {
          const uint8_t safe_variant = variant < 255u ? uint8_t(variant) : uint8_t(0);
          const std::optional<cat::ResolvedPick> resolved = cat::ResolveRemoteCostume(
              *local_idx, peer_cat ? &*peer_cat : nullptr, character, uint8_t(costume), safe_variant);
          if (resolved) {
            ctx.r3.u64 = resolved->model;
            if (tls_shared_owner_models && wire_slot >= 0 && wire_slot < 4) {
              (*tls_shared_owner_models)[size_t(wire_slot)] = gate::OwnerCanonicalModelForCostume(
                  peer_cat ? &*peer_cat : nullptr, RetailMaxOrNone(), character, uint8_t(costume), safe_variant,
                  resolved->model);
            }
            if (tls_shared_match_picks && (lr == 0x825231DCu || lr == 0x82523604u)) {
              tls_shared_match_picks->push_back(*resolved);
            }
            return;
          }
        }
      }
    }
  }
  if (!is_remote && rcs::IsRandomCharacterLookupSite(lr) && character < doa4::costumes::kCharCount && costume < 255u) {
    const doa4::GuestBytes guest{[base](uint32_t a) { return base[a]; }, {}};
    std::optional<rcs::PartsPolicy> policy;
    if (const std::optional<int> first_model = sel::Variant0Model(guest, int(character), int(costume))) {
      policy = rcs::LocalPolicyOf(int(character), *first_model);
    }
    const uint8_t rolled_var = rcs::RollRandomCharacterVariant(policy, roll_rng);
    variant = rolled_var;
    ctx.r5.u64 = rolled_var;
  }
  if (lr == 0x825231DCu) {
    ctx.r4.u64 = costume;
    ctx.r5.u64 = variant;
  }
  __imp__sub_82526B78(ctx, base);
  const uint8_t model = uint8_t(ctx.r3.u32 & 0xFFu);
  if (tls_shared_owner_models && wire_slot >= 0 && wire_slot < 4) {
    (*tls_shared_owner_models)[size_t(wire_slot)] = model;
  }
  if (tls_shared_match_picks && (lr == 0x825231DCu || lr == 0x82523604u)) {
    if (is_remote) {
      tls_shared_match_picks->push_back({model, false, false});
    } else {
      const auto local_idx = doa4::rpo::live::LocalCatalogIndex();
      const bool is_custom =
          local_idx && character < cat::kCharCount && cat::FindByModel(local_idx->catalog, character, model).entry != nullptr;
      tls_shared_match_picks->push_back({model, is_custom, false});
    }
  }
}

// Bump the 4-slot .tpr arena allocated by sub_82404E20 from 4 x 0x1400000 (80 MiB) to
// 4 x 0x1800000 (96 MiB) when the accessory runtime is active, giving every slot >= +0x280000 headroom.
REX_HOOK_RAW(sub_82791B50) {
  if (doa4::acc::RuntimeLoaded() && ctx.lr == 0x82404E5Cu && ctx.r3.u32 == 0x05000000u) {
    ctx.r3.u64 = 4ull * doa4::acc::kDynamicSlotMaxTpr;
  }
  __imp__sub_82791B50(ctx, base);
}

REX_HOOK_RAW(sub_82404E20) {
  __imp__sub_82404E20(ctx, base);
  if (doa4::acc::RuntimeLoaded()) {
    constexpr uint32_t kArenaTableBase = 0x83035D50u;
    const uint32_t slot0_ptr = Be32(base, kArenaTableBase + 20u);
    if (slot0_ptr != 0u) {
      const uint32_t stride = static_cast<uint32_t>(doa4::acc::kDynamicSlotMaxTpr);
      for (uint32_t i = 0; i < doa4::costumes::kLoadSlotCount; ++i) {
        PutBe32(base, kArenaTableBase + 20u + 56u * i, slot0_ptr + i * stride);
      }
    }
  }
}

REX_HOOK_RAW(sub_82401FE0) {
  // sub_823FE150 (loc_823FE580, lr == 0x823FE5A0) computes the head-part .tpr read cap as
  // hardcoded 0x1400000 - split_tpr. When the accessory runtime enlarges each slot to
  // kDynamicSlotMaxTpr (0x1800000), add the extra +0x400000 slot room so split-head girls
  // with enlarged body budgets still have full room for their retail head .tpr parts.
  if (doa4::acc::RuntimeLoaded() && ctx.lr == 0x823FE5A0u) {
    ctx.r6.u64 += (doa4::acc::kDynamicSlotMaxTpr - 0x1400000u);
  }
  __imp__sub_82401FE0(ctx, base);
}

// Keep CRI AFS lookup outputs synchronized with live DynamicMemorySource byte lengths and fixed
// overlay offsets so dynamically spliced .tpr/.cat swaps never read truncated or shifted data.
REX_HOOK_RAW(sub_829BB5D0) {
  const uint32_t ptid = ctx.r3.u32;
  const uint32_t entry = ctx.r4.u32;
  const uint32_t out_off_ea = ctx.r7.u32;
  const uint32_t out_sec_ea = ctx.r8.u32;
  const uint32_t out_sz_ea = ctx.r9.u32;
  __imp__sub_829BB5D0(ctx, base);
  uint64_t dyn_off = 0;
  uint64_t dyn_sz = 0;
  // Not gated on the Extras toggle or a DOA ONLINE room: only a load that began with a dynamic pair asks for these
  // entries, and it must see their true sizes to its end even when accessories are switched off half-way.
  if (ctx.r3.s32 >= 0 && ptid <= 0xFFu &&
      doa4::acc::TryGetDynamicEntryInfo(static_cast<uint8_t>(ptid), entry, &dyn_off, &dyn_sz)) {
    const uint32_t ptinfo_ea = Be32(base, 0x835974A0u + 4u * ptid);
    const uint32_t base_sector = ptinfo_ea != 0u ? Be32(base, ptinfo_ea + 276u) : 0u;
    const uint32_t sz32 = static_cast<uint32_t>(dyn_sz);
    const uint32_t sectors = (sz32 + 2047u) / 2048u;
    const uint32_t off_sectors = base_sector + static_cast<uint32_t>(dyn_off / 2048ull);
    if (out_off_ea != 0u) PutBe32(base, out_off_ea, off_sectors);
    if (out_sec_ea != 0u) PutBe32(base, out_sec_ea, sectors);
    if (out_sz_ea != 0u) PutBe32(base, out_sz_ea, sz32);
  }
}

REX_HOOK_RAW(sub_823FE9D0) {
  const uint32_t slot = ctx.r3.u32 & 0xFFu;
  const uint8_t req_char = static_cast<uint8_t>(ctx.r4.u32 & 0xFFu);
  const uint8_t req_model = static_cast<uint8_t>(ctx.r5.u32 & 0xFFu);
  const uint32_t lr = static_cast<uint32_t>(ctx.lr);
  const uint32_t r31_val = ctx.r31.u32;
  const uint32_t r28_val = ctx.r28.u32;
  __imp__sub_823FE9D0(ctx, base);
  if (ctx.r3.u32 == 0u || slot >= doa4::costumes::kLoadSlotCount || !doa4::acc::RuntimeLoaded()) {
    return;
  }
  const bool room_blocked = doa4_rpo_acc_blocked() || !doa4::acc::AccessoriesEnabled();
  if (lr == 0x823E47B4u) {
    // sub_823E4748 Pass 1: trying to reuse load slot `slot` for fight-plan fighter `fighter_idx`.
    int fighter_idx = -1;
    constexpr uint32_t kFightPlanRowBase = 0x830AD08Cu + 3u;
    if (r31_val >= kFightPlanRowBase) {
      const uint32_t delta = r31_val - kFightPlanRowBase;
      if ((delta % 12u) == 0u && (delta / 12u) < doa4::costumes::kLoadSlotCount) {
        fighter_idx = static_cast<int>(delta / 12u);
      }
    }
    if (fighter_idx < 0) {
      const uint32_t rem = r28_val & 0xFFu;
      if (rem >= 1u && rem <= doa4::costumes::kLoadSlotCount) {
        fighter_idx = static_cast<int>(doa4::costumes::kLoadSlotCount - rem);
      }
    }
    uint16_t base_tpr = 0u, base_cat = 0u;
    if (req_char < doa4::costumes::kCharCount && req_model != 0xFFu) {
      const uint32_t ptr = Be32(base, doa4::costumes::kModelTable + 8u * req_char + 4u);
      if (ptr != 0u) {
        base_tpr = Be16(base, ptr + 8u * req_model);
        base_cat = Be16(base, ptr + 8u * req_model + 2u);
      }
    }
    const bool reject = room_blocked
        ? doa4::acc::GuestSlotHasAccessories(int(slot))
        : (req_model != 0xFFu &&
           doa4::acc::SlotNeedsReloadFor(int(slot), /*is_preview=*/false, fighter_idx, req_char,
                                         doa4::acc::MatchFallbackMode::kNone, base_tpr, base_cat));
    if (reject) {
      REXLOG_INFO("[doa4][ACC] sub_823FE9D0 rejecting stale slot {} for fighter {} char={:#x} model={}",
                  slot, fighter_idx, req_char, req_model);
      ctx.r3.u64 = 0u;
    }
  } else if (lr == 0x823FEF3Cu) {
    // sub_823FEF10 generic free-slot reuse (CPU / unowned): never reuse an accessorized slot.
    if (doa4::acc::GuestSlotHasAccessories(int(slot))) {
      REXLOG_INFO("[doa4][ACC] sub_823FE9D0 rejecting accessorized slot {} for generic loader char={:#x}",
                  slot, req_char);
      ctx.r3.u64 = 0u;
    }
  }
}

REX_HOOK_RAW(sub_823FE870) {
  const uint32_t req_slot = ctx.r3.u32 & 0xFFu;
  const uint32_t lr = static_cast<uint32_t>(ctx.lr);
  // 0x8252B408 (sub_8252B408) is the character-select preview caller; all others are match loads.
  const bool is_preview = (lr == 0x8252B408u);
  int fighter_hint = -1;
  doa4::acc::MatchFallbackMode fallback_mode = doa4::acc::MatchFallbackMode::kNone;
  if (!is_preview) {
    if (lr == 0x823EFA94u) {
      if (ctx.r31.u32 < doa4::costumes::kLoadSlotCount) {
        fighter_hint = static_cast<int>(ctx.r31.u32);
      } else {
        fallback_mode = doa4::acc::MatchFallbackMode::kNone;
      }
    } else if (lr == 0x823E485Cu) {
      constexpr uint32_t kFightPlanRowBase = 0x830AD08Cu + 3u;
      const uint32_t ptr30 = ctx.r30.u32;
      if (ptr30 >= kFightPlanRowBase) {
        const uint32_t delta = ptr30 - kFightPlanRowBase;
        if ((delta % 12u) == 0u && (delta / 12u) < doa4::costumes::kLoadSlotCount) {
          fighter_hint = static_cast<int>(delta / 12u);
        }
      }
      if (fighter_hint < 0) {
        const uint32_t rem = ctx.r29.u32 & 0xFFu;
        if (rem >= 1u && rem <= doa4::costumes::kLoadSlotCount) {
          fighter_hint = static_cast<int>(doa4::costumes::kLoadSlotCount - rem);
        } else {
          fallback_mode = doa4::acc::MatchFallbackMode::kNone;
        }
      }
    } else if (lr == 0x823EEAD0u) {
      fallback_mode = doa4::acc::MatchFallbackMode::kTeamParity;
    } else {
      // Covers 0x823FEFD0 (sub_823FEF10 generic free-slot loader) and any other unmapped caller.
      // Never borrow another fighter/team's AccessorySelection for unowned or CPU slots.
      fallback_mode = doa4::acc::MatchFallbackMode::kNone;
    }
  }
  const auto read_slot_snaps = [&]() {
    std::array<doa4::acc::LoadSlotSnap, doa4::costumes::kLoadSlotCount> snaps{};
    for (uint32_t s = 0; s < doa4::costumes::kLoadSlotCount; ++s) {
      const uint32_t row = doa4::costumes::kLoadSlots + s * doa4::costumes::kLoadSlotBytes;
      snaps[s] = doa4::acc::LoadSlotSnap{base[row + 0u], base[row + 2u], base[row + 3u],
                                         base[row + 4u]};
    }
    return snaps;
  };
  const auto pre_snaps = read_slot_snaps();
  if (req_slot < doa4::costumes::kLoadSlotCount) {
    g_slot_is_preview[req_slot].store(is_preview, std::memory_order_release);
  }
  if (g_force_on.load(std::memory_order_acquire)) {  // DOA4_LIBRARY_TEST_FORCE, a lobby process only
    const uint32_t character = ctx.r4.u32 & 0xFF, asked = ctx.r5.u32 & 0xFF;
    const uint32_t to = character < doa4::costumes::kCharCount ? g_force_storage[character] : 255u;
    if (asked != 255 && to != 255 && to != asked) {
      ctx.r5.u64 = to;
      if (g_force_logs.fetch_add(1, std::memory_order_relaxed) < 32) {
        REXLOG_INFO("[doa4][LIBRARY] test: load request charId {:#x} model {} -> model {} (her first library costume)",
                    character, asked, to);
      }
    }
  }
  const doa4::costumes::GuardState* state = g_state.load(std::memory_order_acquire);
  const doa4::GuestBytes guest{[base](uint32_t address) { return base[address]; }, {}};
  // Task 5: DOA ONLINE rooms allow local and translated custom models; costumes::DecideLoad remains the out-of-bounds
  // and empty-slot backstop. For characters whose retail block is the last in the image (charId 24 Bayman, where
  // ReadGuardState leaves records[24] == 0), also enforce RecordCountBounded inside a DOA ONLINE room so an
  // untranslated remote custom model can never index past retail records.
  const doa4::costumes::LoadDecision d = doa4::costumes::DecideLoad(state, guest, ctx.r4.u32, ctx.r5.u32);
  if (d.use != d.asked) {
    ctx.r5.u64 = doa4::costumes::RequestModel(d, doa4::np::SessionSuitsMixed());
    if (g_model_logs.fetch_add(1, std::memory_order_relaxed) < 8) {
      if (d.rule == doa4::costumes::GuardRule::kEmptySlot) {
        REXLOG_WARN(
            "[doa4][SUITS] load request: charId {:#x} model {} is an empty costume slot (no suit imported for it); "
            "model {} instead",
            d.character, d.asked, d.use);
      } else {
        REXLOG_WARN("[doa4][SUITS] load request: charId {:#x} model {} is past her {} records; model {} instead",
                    d.character, d.asked, state->records[d.character], d.use);
      }
    }
  } else if (d.character < doa4::costumes::kCharCount && d.asked != 255u &&
             (!state || state->records[d.character] == 0u)) {
    const uint32_t bounded = doa4::costumes::RecordCountBounded(guest, d.character);
    if (bounded != 0u && d.asked >= bounded) {
      const uint32_t list = guest.ReadBe32(doa4::costumes::kListTable + 4u * d.character);
      const uint32_t fallback = list != 0u ? guest.Read(list) : 0u;
      ctx.r5.u64 = fallback;
      if (g_model_logs.fetch_add(1, std::memory_order_relaxed) < 8) {
        REXLOG_WARN("[doa4][SUITS] load request: charId {:#x} model {} is past her {} bounded records; model {} instead",
                    d.character, d.asked, bounded, fallback);
      }
    }
  }
  const uint8_t req_char = static_cast<uint8_t>(ctx.r4.u32 & 0xFFu);
  const uint8_t req_model = static_cast<uint8_t>(ctx.r5.u32 & 0xFFu);
  const bool room_blocked = doa4_rpo_acc_blocked() || !doa4::acc::AccessoriesEnabled();
  if (room_blocked && doa4::acc::RuntimeLoaded()) {
    doa4::acc::ClearAllSelections();
  }
  uint16_t req_base_tpr = 0u, req_base_cat = 0u;
  if (req_char < doa4::costumes::kCharCount && req_model != 0xFFu) {
    const uint32_t ptr = Be32(base, doa4::costumes::kModelTable + 8u * req_char + 4u);
    if (ptr != 0u) {
      req_base_tpr = Be16(base, ptr + 8u * req_model);
      req_base_cat = Be16(base, ptr + 8u * req_model + 2u);
    }
  }
  const uint8_t pred_slot = doa4::acc::PredictChosenLoadSlot(req_slot, pre_snaps);
  if (pred_slot < doa4::costumes::kLoadSlotCount && doa4::acc::RuntimeLoaded() &&
      req_char < doa4::costumes::kCharCount && req_model != 0xFFu) {
    const uint32_t pred_row = doa4::costumes::kLoadSlots + pred_slot * doa4::costumes::kLoadSlotBytes;
    const bool same_char_model = (base[pred_row + 3u] == req_char && base[pred_row + 4u] == req_model);
    const bool need_reload = room_blocked
        ? doa4::acc::GuestSlotHasAccessories(int(pred_slot))
        : doa4::acc::SlotNeedsReloadFor(int(pred_slot), is_preview, fighter_hint, req_char,
                                        fallback_mode, req_base_tpr, req_base_cat);
    if (same_char_model && need_reload) {
      // Bypass sub_823FE870's (row[3]==char && row[4]==model) early-return so sub_823FE150 reloads
      // the newly spliced (or cleared) costume into this load slot.
      DOA4_RB_ANNOUNCE(base + pred_row + 3u, 2);
      base[pred_row + 3u] = 0xFFu;
      base[pred_row + 4u] = 0xFFu;
      doa4::acc::InvalidateGuestLoadedSlot(int(pred_slot));
      REXLOG_INFO("[doa4][ACC] sub_823FE870 forcing reload on slot {} ({}) char={:#x} model={} base=({},{})",
                  pred_slot, is_preview ? "preview" : "match", req_char, req_model, req_base_tpr, req_base_cat);
    }
  }
  __imp__sub_823FE870(ctx, base);
  const auto post_snaps = read_slot_snaps();
  const uint8_t chosen_slot =
      (req_slot < doa4::costumes::kLoadSlotCount)
          ? static_cast<uint8_t>(req_slot)
          : doa4::acc::DetectChosenLoadSlot(req_slot, pre_snaps, post_snaps);
  if (chosen_slot < doa4::costumes::kLoadSlotCount) {
    g_slot_is_preview[chosen_slot].store(is_preview, std::memory_order_release);
    if (!is_preview && !room_blocked && doa4::acc::RuntimeLoaded()) {
      doa4::acc::BindMatchLoadSlot(static_cast<int>(chosen_slot), fighter_hint, req_char,
                                   fallback_mode);
    }
    if (doa4::acc::RuntimeLoaded() && post_snaps[chosen_slot].status == 0u &&
        req_char < doa4::costumes::kCharCount && req_model != 0xFFu) {
      doa4::acc::RecordGuestSlotPending(int(chosen_slot), is_preview, fighter_hint, req_char,
                                        fallback_mode, req_base_tpr, req_base_cat, room_blocked);
    }
  }
}

// sub_823FE150(slot r3): the loader's tick, once per slot per frame, from sub_823FBE18 on the update thread. In a mixed session this is the one
// place that turns a slot's model into a record of files, so it alone sees the model this PC has (costumes::BeginLoaderTick). The session test is
// BeginLoaderTick's argument and the slot bound is inside it, so outside a mixed session the swap touches nothing and reads nothing.
// In every session, costumes::ForceFullReload then reads the row and may write its previous-record word (row + 32) before the tick.
REX_HOOK_RAW(sub_823FE150) {
  const uint32_t slot = ctx.r3.u32 & 0xFF;
  const doa4::GuestBytes guest{[base](uint32_t address) { return base[address]; },
                               [base](uint32_t address, uint8_t value) { DOA4_RB_ANNOUNCE(base + address, 1); base[address] = value; }};
  if (!doa4::costumes::LoaderSlotSafe(guest, slot)) {
    static std::atomic<uint32_t> unsafe_logs{0};
    if (unsafe_logs.fetch_add(1, std::memory_order_relaxed) < 16) {
      const uint32_t row = doa4::costumes::kLoadSlots + slot * doa4::costumes::kLoadSlotBytes;
      REXLOG_WARN("[doa4][SUITS] load slot {}: skipped unsafe loader tick (status {}, charId {})", slot,
                  slot < doa4::costumes::kLoadSlotCount ? uint32_t(base[row]) : 0xFFu,
                  slot < doa4::costumes::kLoadSlotCount ? uint32_t(base[row + 3]) : 0xFFu);
    }
    ctx.r3.u64 = 0;
    return;
  }
  const doa4::costumes::LoaderTick tick = doa4::costumes::BeginLoaderTick(g_state.load(std::memory_order_acquire), guest, slot, doa4::np::SessionSuitsMixed());
  if (tick.swapped) {
    // The measured invariant the swap rests on: nothing else runs beside this thread here.
    static std::atomic<bool> off_main{false};
    if (!doa4::sdk::IsMainGuestThread() && !off_main.exchange(true)) {
      REXLOG_WARN("[doa4][SUITS] load slot {}: the loader's tick ran off the main thread, so another thread can see its model swapped", slot);
    }
  }
  // After the swap, so it compares the record the tick will load: a part-only reload of a bound slot becomes a full one
  // (costumes::ForceFullReload; the DOA2U hair rows are the first thing to ask for one on a fighter on screen).
  if (doa4::costumes::ForceFullReload(guest, slot)) {
    static std::atomic<int> logged{0};
    if (logged.fetch_add(1) < 50) {
      REXLOG_INFO("[doa4][SUITS] load slot {}: part-only reload of a bound body made a full reload (character {}, model {})", slot,
                  base[doa4::costumes::kLoadSlots + slot * doa4::costumes::kLoadSlotBytes + 3],
                  base[doa4::costumes::kLoadSlots + slot * doa4::costumes::kLoadSlotBytes + 4]);
    }
  }
  const uint32_t row = doa4::costumes::kLoadSlots + slot * doa4::costumes::kLoadSlotBytes;
  const uint8_t status_before = base[row];
  const uint8_t ch = base[row + 3u];
  const uint8_t mdl = base[row + 4u];
  uint32_t patch_record_addr = 0u;
  uint16_t saved_tpr = 0u, saved_cat = 0u;
  const auto record_addr_for = [&](uint8_t c, uint8_t m) -> uint32_t {
    if (c >= doa4::costumes::kCharCount) return 0u;
    const uint32_t ptr = Be32(base, doa4::costumes::kModelTable + 8u * c + 4u);
    return ptr ? ptr + 8u * m : 0u;
  };
  // Whether accessories may be worn is decided once, when a load starts (status 0). A load that started with a dynamic
  // pair keeps it to its end: its states 5, 6 and 9 wait for the files the model record named when the reads were
  // queued, so taking the pair away half-way (accessories switched off, a DOA ONLINE room entered) would leave the load
  // waiting for ever.
  const bool room_blocked = doa4_rpo_acc_blocked() || !doa4::acc::AccessoriesEnabled();
  const doa4::acc::PairStep pair_step = doa4::acc::PairStepFor(status_before);
  if (pair_step == doa4::acc::PairStep::kDecide) {
    g_slot_active_dyn[slot].reset();
    if (room_blocked) {
      if (doa4::acc::RuntimeLoaded()) {
        doa4::acc::ClearAllSelections();
        const uint32_t rec_addr = record_addr_for(ch, mdl);
        const uint16_t base_tpr = rec_addr ? Be16(base, rec_addr) : 0u;
        const uint16_t base_cat = rec_addr ? Be16(base, rec_addr + 2u) : 0u;
        doa4::acc::RecordGuestSlotBare(int(slot), ch, base_tpr, base_cat);
      }
      if (g_slot_was_dyn[slot]) {
        PutBe32(base, row + doa4::costumes::kLoadSlotPrevious, 0u);
      }
      g_slot_loaded_acc_gen[slot] = 0u;
      g_slot_was_dyn[slot] = false;
    } else if (doa4::acc::RuntimeLoaded()) {
      const uint32_t rec_addr = record_addr_for(ch, mdl);
      const bool is_preview = g_slot_is_preview[slot].load(std::memory_order_acquire);
      if (rec_addr != 0u) {
        const uint16_t base_tpr = Be16(base, rec_addr);
        const uint16_t base_cat = Be16(base, rec_addr + 2u);
        g_slot_active_dyn[slot] = doa4::acc::ResolveDynamicPair(int(slot), is_preview, base_tpr, base_cat);
        if (g_slot_active_dyn[slot].has_value()) {
          REXLOG_INFO("[doa4][ACC] slot {} ({}) char={:#x} model={} base=({},{}) -> dyn=({},{})",
                      slot, is_preview ? "preview" : "match", ch, mdl, base_tpr, base_cat,
                      g_slot_active_dyn[slot]->first, g_slot_active_dyn[slot]->second);
        } else {
          const std::string err = doa4::acc::LastResolveError();
          if (!err.empty()) {
            REXLOG_WARN("[doa4][ACC] slot {} ({}) char={:#x} model={} base=({},{}) resolve failed: {}",
                        slot, is_preview ? "preview" : "match", ch, mdl, base_tpr, base_cat, err);
          }
        }
      } else {
        doa4::acc::RecordGuestSlotBare(int(slot), ch, 0u, 0u);
      }
      const uint64_t new_gen = doa4::acc::SlotGeneration(int(slot), is_preview);
      const bool is_dyn = g_slot_active_dyn[slot].has_value();
      if (new_gen != g_slot_loaded_acc_gen[slot] || is_dyn != g_slot_was_dyn[slot]) {
        PutBe32(base, row + doa4::costumes::kLoadSlotPrevious, 0u);
      }
      g_slot_loaded_acc_gen[slot] = new_gen;
      g_slot_was_dyn[slot] = is_dyn;
    }
  } else if (pair_step == doa4::acc::PairStep::kDrop) {
    g_slot_active_dyn[slot].reset();
  }
  if (g_slot_active_dyn[slot].has_value()) {
    patch_record_addr = record_addr_for(ch, mdl);
    if (patch_record_addr != 0u) {
      saved_tpr = Be16(base, patch_record_addr);
      saved_cat = Be16(base, patch_record_addr + 2u);
      PutBe16(base, patch_record_addr, g_slot_active_dyn[slot]->first);
      PutBe16(base, patch_record_addr + 2u, g_slot_active_dyn[slot]->second);
    }
  }
  __imp__sub_823FE150(ctx, base);
  if (patch_record_addr != 0u) {
    PutBe16(base, patch_record_addr, saved_tpr);
    PutBe16(base, patch_record_addr + 2u, saved_cat);
  }
  if (!room_blocked && status_before == 0u && base[row] == 1u && doa4::acc::RuntimeLoaded()) {
    const uint32_t split_tpr =
        (ch < doa4::costumes::kCharCount) ? Be32(base, doa4::costumes::kSplitTable + 8u * ch) : 0u;
    if (split_tpr != 0u) {
      // Split-head character: set body cap (and head load offset) to at least girl->budget_tpr
      // so expanded-VBUF spliced bodies never truncate or collide with the head part at
      // slot_ptr + row[8] (head read cap is bumped to 0x1800000 - row[8] in sub_82401FE0).
      uint32_t body_cap = split_tpr;
      for (const doa4::suitconv::GirlRecipe& g : doa4::suitconv::Girls()) {
        if (g.character == ch) {
          body_cap = std::max(
              body_cap, static_cast<uint32_t>(std::min<uint64_t>(g.budget_tpr, doa4::acc::kDynamicSlotMaxTpr)));
          break;
        }
      }
      PutBe32(base, row + 8u, body_cap);
    } else if ((base[row + 28u] & 2u) == 0u) {
      PutBe32(base, row + 8u, static_cast<uint32_t>(doa4::acc::kDynamicSlotMaxTpr));
    }
  }
  if (doa4::acc::PairStepFor(base[row]) == doa4::acc::PairStep::kDrop) {
    g_slot_active_dyn[slot].reset();
  }
  doa4::costumes::EndLoaderTick(tick, guest, slot);
}

// The morph dispatcher (r3 = a morph state, +0 = its bound MPP block) runs for every morph of every fighter each frame,
// before the appliers write the pose into the vertices. The Extras tab's "Age:" box (doa4_bust_age_on) and slider
// (doa4_bust_age, 1-99, 18 = the file's own strength) give the wanted age (doa4_suits_bust.h LineSetting, WantedAge;
// the old doa4_suits_full_bust is retired on this line and never read), applied here, so a change takes effect at once
// offline. In a session or a replay AgeWanted runs the host's (the recording's) box and age instead, from the hand-off
// text, read once and latched (np::SessionBust; np_handoff.cpp kPortSettings):
// - a converted suit's bust block (marked "DX2B" by the converter) is moved to the age's ratio, and its chest cloth's
//   pins follow;
// - a retail bust block on one of the four channel-4 morph states is tagged ("D4AG") the first time a frame wants an age
//   other than 18, then moved. At 18 nothing is written to an unmarked block: a default-age player never runs the
//   write path. Face and hand blocks (other states, or another shape) are never touched.
// Box off = age 18 for every block: an untagged block is never written, a block tagged earlier this session goes back
// to 18 and a converted suit to its file's strength. The reads stay (the decision table: marked, tagged and candidate
// blocks still ask AgeWanted every frame). Cost: each bust block the pre-filter passes takes two registry-lock cvar
// queries a frame offline (the age, then the box) and none in a session or a replay (the latched value). M2 (per-frame
// cvar lock) was decided in Part A ledger E26: kept as is, about 1 us a frame.
// A read-only pre-filter outside the lock (IsMarked || IsTagged || IsRetailBustCandidate, from memory, then the cvars
// only on a hit) only skips work; ApplyAge re-checks everything under g_bust_mutex before any write. The poses are
// written by this hook on the four morph worker threads (create sites generated/default/dead_or_alive_4_recomp.5.cpp:
// 17494, :17580, :17666, :17752, loop sub_82374990) and the direct caller at recomp.3.cpp:10080, serialised by
// g_bust_mutex; the game's appliers read the poses outside the lock, so a one-frame tear while the slider moves is
// accepted (as for marked suits before). Also accepted (ruling A6): a failed toml save when the slider is released
// leaves the live age changed while the toml keeps the old value, and a drag ended by closing the menu may not save.
// A failed save of the box changes nothing live.
// A retail block's strongest ratio (its age-99 ratio) is one value for every girl (route G3), 2.0; test switch
// DOA4_BUST_AGE_MAX=<float> overrides it, read once. Test switch DOA4_SUITS_BUST_FLIP_S=<seconds>: alternates ages 18
// and 99 on that period, read once, ahead of the session value and the cvars. Both switches change guest state, so both
// go through np::TestSwitch (in a session they count only with DOA4_NP_TEST_DIR set).
namespace {

struct GuestMem {
  uint8_t* base;
  uint32_t ReadU32(uint32_t a) const { return rex::memory::load_and_swap<uint32_t>(base + a); }
  void WriteU32(uint32_t a, uint32_t v) { rex::memory::store_and_swap<uint32_t>(base + a, v); }
};

std::mutex g_bust_mutex;
std::atomic<int> g_bust_logs{0};      // rescale lines, at most 40
std::atomic<int> g_tag_logs{0};       // tag lines, at most 40
std::atomic<int> g_wanted_logs{0};    // wanted-age changes, at most 40
std::atomic<int> g_last_wanted{-1};

// At most 8 addresses, lock-free: Add is true the first time an address is added, false when seen or full.
struct SeenOnce {
  std::atomic<uint32_t> slots[8] = {};
  bool Add(uint32_t a) {
    for (std::atomic<uint32_t>& s : slots) {
      uint32_t v = s.load(std::memory_order_relaxed);
      if (v == a) return false;
      if (v == 0) {
        if (s.compare_exchange_strong(v, a, std::memory_order_relaxed)) return true;
        if (v == a) return false;
      }
    }
    return false;
  }
};
SeenOnce g_seen_states;      // channel-4 morph states (4 exist)
SeenOnce g_seen_at_18;       // candidate blocks first seen at 18
SeenOnce g_seen_refused;     // refused candidates (one WARN each, 8 in total)

float RetailFull() {
  static const float full = [] {
    const char* env = doa4::np::TestSwitch("DOA4_BUST_AGE_MAX");  // changes guest state: not a player's to set online
    const doa4::suits::bust::StrongestTable t = doa4::suits::bust::ParseStrongest(
        env ? std::string_view(env) : std::string_view(), doa4::suits::bust::kRetailStrongest);
    if (t.dropped) {
      REXLOG_WARN("[doa4][SUITS] test: DOA4_BUST_AGE_MAX=\"{}\" is not a number of at least {}; strongest stays {}",
                  env, doa4::suits::bust::kMinStrongest, t.strongest);
    } else if (env && *env) {
      REXLOG_WARN("[doa4][SUITS] test: retail strongest ratio {} (DOA4_BUST_AGE_MAX)", t.strongest);
    }
    return t.strongest;
  }();
  return full;
}

int AgeWanted() {
  namespace bust = doa4::suits::bust;
  // 1. The flip switch (a TestSwitch: in a session only with DOA4_NP_TEST_DIR), read once; it decides alone.
  static const int flip = [] {
    const char* env = doa4::np::TestSwitch("DOA4_SUITS_BUST_FLIP_S");  // changes guest state: not a player's to set online
    return env ? std::atoi(env) : 0;
  }();
  bust::AgeSetting s{false, bust::kAgeRetail};
  bool from_session = false;
  if (flip > 0) {
    using namespace std::chrono;
    const bool high = (duration_cast<seconds>(steady_clock::now().time_since_epoch()).count() / flip) % 2 != 0;
    s = high ? bust::AgeSetting{true, bust::kAgeMax} : bust::AgeSetting{false, bust::kAgeRetail};
  } else {
    // 2. In a session or a replay: the host's (the recording's) box and age, read once and latched, never the cvars.
    // The SDK's F4 overlay writes the cvars on one PC at any moment (the Extras lock does not reach it), and a rescale
    // writes guest memory (np_handoff.h, GuestSettingNames). A function-local static: this runs on the morph worker
    // threads before g_bust_mutex is taken, and its first call initialises it once.
    static const std::optional<bust::AgeSetting> session = [] {
      const std::optional<bust::AgeSetting> value = doa4::np::SessionBust();
      if (value) REXLOG_INFO("[doa4][SUITS] session: bust age box {} age {}", value->on, value->age);
      return value;
    }();
    if (session) {
      s = *session;
      from_session = true;
    } else {
      // 3. Offline: the cvars, live, so the Extras box and slider act at once. Read order: the age, then the box (the
      // menu writes the box, then the age; Review Focus 1). Vanilla mode does not change this: in vanilla mode a lobby
      // leaves out the colour and swimsuit rows and refuses the import; tweaks and Age follow their own boxes
      // (doa4_vanilla.h).
      const int32_t raw = REXCVAR_GET(doa4_bust_age);
      const bool box = REXCVAR_GET(doa4_bust_age_on);
      s = bust::LineSetting(raw, box);
    }
  }
  const int age = bust::WantedAge(s);
  if (g_last_wanted.load(std::memory_order_relaxed) != age &&
      g_last_wanted.exchange(age, std::memory_order_relaxed) != age &&
      g_wanted_logs.fetch_add(1, std::memory_order_relaxed) < 40) {
    REXLOG_INFO("[doa4][SUITS] bust age: wanted {} (age {}, box {}, session {}, flip {})", age, s.age, s.on,
                from_session, flip);
  }
  return age;
}

}  // namespace

REX_HOOK_RAW(sub_82373E50) {
  const uint32_t state = ctx.r3.u32;
  const uint32_t mpp = state ? Be32(base, state) : 0;
  namespace bust = doa4::suits::bust;
  const bool bust_state = bust::IsBustState(state);
  if (bust_state && g_seen_states.Add(state)) REXLOG_INFO("[doa4][SUITS] bust age: ch4 state {:#x}", state);
  if (mpp >= 0x10000000 && mpp < 0xC0000000) {
    GuestMem mem{base};
    const bool marked = bust::IsMarked(mem, mpp);
    const bool tagged = !marked && bust::IsTagged(mem, mpp);
    if (marked || tagged || bust::IsRetailBustCandidate(mem, mpp, bust_state)) {
      const int age = AgeWanted();
      if (!marked && !tagged && age == bust::kAgeRetail) {
        if (g_seen_at_18.Add(mpp)) {
          REXLOG_INFO("[doa4][SUITS] bust age: candidate block {:#x} seen at 18, not tagged", mpp);
        }
      } else if (tagged && (mem.ReadU32(mpp + 0x2C) & 0xFFu) == uint32_t(age)) {
        // Already tagged and already at the wanted age: RescaleTagged is a no-op and tagged blocks never FollowPins.
      } else {
        const float retail_full = RetailFull();
        std::lock_guard<std::mutex> lock(g_bust_mutex);
        const bool was_tagged = bust::IsTagged(mem, mpp);
        const bust::AgeStep step = bust::ApplyAge(mem, mpp, bust_state, age, retail_full);
        if (!was_tagged && bust::IsTagged(mem, mpp) && g_tag_logs.fetch_add(1, std::memory_order_relaxed) < 40) {
          REXLOG_INFO("[doa4][SUITS] bust age: tagged block {:#x}, {} records, state {:#x}, strongest {}", mpp,
                      mem.ReadU32(mpp + 0x2C) >> 8, state, retail_full);
        }
        if (step.wrote && g_bust_logs.fetch_add(1, std::memory_order_relaxed) < 40) {
          REXLOG_INFO("[doa4][SUITS] bust age: block {:#x} now age {}", mpp, age);
        }
        if (step.refused != bust::Refusal::kNone && g_seen_refused.Add(mpp)) {
          REXLOG_WARN("[doa4][SUITS] bust age: candidate {:#x} refused ({})", mpp, bust::RefusalName(step.refused));
        }
        if (step.follow_pins) {
          const bust::Blend blend = bust::ReadBlend(mem, state);
          bust::FollowPins(mem, mpp, blend);
          static const bool trace = std::getenv("DOA4_SUITS_PIN_TRACE") != nullptr;
          static std::atomic<uint64_t> calls{0};
          if (trace) {
            const uint64_t n = calls.fetch_add(1, std::memory_order_relaxed);
            if (n % 600 == 0) {
              REXLOG_INFO("[doa4][SUITS] pins: block {:#x} count {} poses {} {} {} weights {} {} {} list {} -> down {} up {}", mpp, mem.ReadU32(mpp + 0x44), int32_t(mem.ReadU32(state + 12)), int32_t(mem.ReadU32(state + 16)), int32_t(mem.ReadU32(state + 20)),
                          std::bit_cast<float>(mem.ReadU32(state + 44)), std::bit_cast<float>(mem.ReadU32(state + 48)), std::bit_cast<float>(mem.ReadU32(state + 52)), mem.ReadU32(state + 76), blend.down, blend.up);
            }
          }
        }
      }
    }
  }
  __imp__sub_82373E50(ctx, base);
}

// sub_823701F0(slot r3, bits r4): sub_8234F030 calls it with bit 1 at its two budget sites (lr 0x8234F308, 0x8234F314) when 3 fighters run, or 2 with a
// cost sum over 37000; cloths with PROPERTY 0x200 then have no collision. A vanilla Kasumi mirror match goes over (74432). This port runs on PCs that have the time, so
// those two calls are skipped. The other callers go through (sub_8234F030's four bits-1-and-4 calls and sub_82644628 / sub_826F8298, bits 2). Online both sides
// must agree: DOA4_SUITS_NATIVE_CLOTH_BUDGET keeps the game's rule for A/B tests, and goes through TestSwitch, so in a session it counts only with DOA4_NP_TEST_DIR
// set (R22): a player's environment cannot make one peer run the other rule.
// Test switch DOA4_SUITS_CLOTH_TRACE=1, read once: logs calls; r29 still holds the caller's cost sum at this entry.
REX_HOOK_RAW(sub_823701F0) {
  static const bool trace = std::getenv("DOA4_SUITS_CLOTH_TRACE") != nullptr;
  static const bool native_budget = doa4::np::TestSwitch("DOA4_SUITS_NATIVE_CLOTH_BUDGET") != nullptr;
  const uint32_t lr = uint32_t(ctx.lr);
  const bool skip = !native_budget && (lr == 0x8234F308 || lr == 0x8234F314);
  if (trace) {
    static std::atomic<uint64_t> calls{0};
    const uint64_t n = calls.fetch_add(1, std::memory_order_relaxed);
    // The two budget sites also log whenever (fighters, cost sum) changes: a sampled line alone can miss the fight.
    static std::atomic<uint64_t> last_budget_key{~0ull};
    bool changed = false;
    if (lr == 0x8234F308 || lr == 0x8234F314) {
      const uint64_t key = (uint64_t(ctx.r27.u32 & 0xFF) << 32) | ctx.r29.u32;
      changed = last_budget_key.exchange(key, std::memory_order_relaxed) != key;
    }
    if (n < 8 || n % 1200 == 0 || changed) {
      REXLOG_INFO("[doa4][SUITS] cloth budget: call {} lr {:#x} slot {} bits {} cost sum {} fighters {} skipped {}", n, lr, ctx.r3.s32, ctx.r4.u32, ctx.r29.u32,
                  ctx.r27.s32, skip ? "yes" : "no");
    }
  }
  if (skip) return;
  __imp__sub_823701F0(ctx, base);
}

REX_HOOK_RAW(sub_82455E08) {
  const uint32_t entry = ctx.r3.u32;
  if (entry && FurGuardOn() && Be32(base, entry + 308) == 0) {
    if (g_fur_skips.fetch_add(1, std::memory_order_relaxed) == 0) {
      REXLOG_WARN("[doa4][SUITS] fur pass skipped: shell-pass entry {:#x} was never set up (a costume .cat "
                  "without a type-6 block)",
                  entry);
    }
    return;
  }
  __imp__sub_82455E08(ctx, base);
}

// Scene setup (r3 = scene, r4 = id, r5 = flag): four fighter entries of 6 bytes at scene + 4:
// {u8 character, u8 model, ...}; 0xFF = unused. The scene pointer is r3 on ENTRY, read BEFORE the
// original runs, as the stage-0 probe did. Why that is the scene: the callee itself never reads r3
// (its first use is `li r3,4`, recomp.5.cpp:54456; it writes the scene global 0x830369F4 through
// r30), and all six callers load that global into r3 right before the call (`lis -31997` +
// `addi 27124`, then `mr r3,rN`): recomp.5.cpp:52078, 54818, 54973 and recomp.9.cpp:23455, 25438,
// 26251. So r3 on entry is the scene (the S2 log prints it: 0x830369f4), while r3 after the call
// is the callee's scratch (recomp.5.cpp:54456, 54575, 54673) and is not.
REX_HOOK_RAW(sub_823841D0) {
  const uint32_t scene = ctx.r3.u32;
  __imp__sub_823841D0(ctx, base);
  if (Forces().empty()) return;
  for (const SceneForce& f : Forces()) {
    if (f.entry >= 4) continue;
    const uint32_t e = scene + 4 + 6 * f.entry;
    if (base[e] == 0xFF) continue;
    const uint64_t r3 = ctx.r3.u64, r4 = ctx.r4.u64, r5 = ctx.r5.u64, lr = ctx.lr;
    ctx.r3.u64 = f.character;
    ctx.r4.u64 = f.costume;
    ctx.r5.u64 = 0;
    sub_82526B78(ctx, base);
    const uint32_t model = ctx.r3.u32 & 0xFF;
    ctx.r3.u64 = r3;
    ctx.r4.u64 = r4;
    ctx.r5.u64 = r5;
    ctx.lr = lr;
    DOA4_RB_ANNOUNCE(base + e, 1);
    base[e] = uint8_t(f.character);
    DOA4_RB_ANNOUNCE(base + e + 1, 1);
    base[e + 1] = uint8_t(model);
    REXLOG_INFO("[doa4][SUITS] test: scene {:#x} entry {} = charId {:#x} costume #{} -> model {}", scene,
                f.entry, f.character, f.costume, model);
  }
}
