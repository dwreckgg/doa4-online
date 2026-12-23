// Repeated inputs in DOA ONLINE room matches (match-wait plan Task 2): each input datagram the game sends also carries
// copies of the last few, packed into one datagram, so one lost datagram costs no wait. Task 3 adds the pure parts of
// the match wait (a short wait at the top of the game frame when the other fighter's input for the next lockstep tick
// has not arrived): the arrival table, the wait policy, the give-up counter and the meter line. This file is pure code
// (no socket, no game memory, no SDK, no thread, no clock) with one exception: the published match box (PublishBox /
// PublishedBox, match-box plan Task 1, at the end) holds one mutex-guarded value that the frame step writes and any
// thread copies. The room carrier and the frame hook call it (later tasks); the host test
// tests/host/rpo_match_host_test.cpp pins every rule below.
//
// A plain type-9 input, as the game builds it (all big-endian):
//   +0  u16 = 28*count + 23        +2  u8 = 9 (type)             +3  u64 match id
//   +11 u16 voice length = 0       +13 u64 sender                +21 u32 frame (top bit set: a control code)
//   +25 count*28 input bytes       total size = BE16(+0) + 2, so 53, 81, 109 or 137 bytes for count 1..4.
// Source: the game's builder sub_8242F368, generated/default/dead_or_alive_4_recomp.11.cpp:18279-18385, read by a desk
// agent (MW-10). The plan's Task 8 pair run M1 ran on this layout (2026-12-02): it was the first check against the real
// game. A game datagram's first u16 is at most 1208 (MW-10), so kBundleMagic can never begin one.
//
// The bundle (all big-endian): u16 kBundleMagic, u8 kBundleVersion, u8 n (1..5), then n pieces, each u16 length and
// that many bytes. Piece 0 is the primary (the input being sent now); pieces 1..n-1 are repeats, oldest first.
//
// Task 7 adds the guard against type-9 inputs the game must not see (GameMayTake, RecvGuarded; the caller is
// LivePort::Recv, rpo_live.cpp). The game's dispatch sends a datagram whose byte +2 is 9 to sub_8242FA90 with no length
// check (loc_8242BEC0, same generated file :10589-10598); that looks the sender up in the match table (loc_8243002C,
// :19924-19964), keeps index -1 when it finds none, and still copies sender-chosen bytes to guest memory before the
// table (loc_82430290, :20249-20273). So the guard refuses a plain input from outside the table, a malformed one, and a
// type-9 too short to hold its frame; a control passes unless it is an illegal start, and any other datagram passes
// unless it is an illegal ready message (Task 7b, below). A refused non-member input has no other effect the game would
// have made: on the ended-match path (id equal to +16, :19147-19176) a non-control returns
// (loc_8242FB5C, :19259-19264, `beq -> 0x824302f0`); on the current-match path a plain input only copies bytes and, in
// state 1, calls sub_8242F680 (:18587-18636), which does nothing for a sender outside the table (the step to state 3
// after it needs the +14600 mask already empty). A refused malformed input from a member would have set its bit, filled
// its slot and, in state 1, cleared its mask bit; no build of the game sends one.
//
// Task 7b: once the guard is on (SetMatchBlock), GameMayTake also refuses a start control (type 9, frame word
// 0xFFFFFFFF) and a ready message (type 8, byte +21 == 1) whose values are outside the legal range. The joiner's
// handler (sub_824302F8, called from :19594-19613; makers: the lead path :20437-20604 and the state-1 repeat
// :18746-18863) stores the start's copy count c and delay d unchecked: c >= 5 writes past the 112-byte slot, d >= 33
// past the 32 bytes at +14548. The ready word (dispatch
// :48404-48419, sub_824308A0 :21102-21217) reaches the lead's max without a bound on Auto with no marked word; our lead
// hook bounds it only when it writes a number (a Manual, a marker, or, under the delay rule, a known A). The other
// controls (0xFFFFFFFE, 0xFFFFFFFD, 0xFFFFFFFC, the resend request) pass unchanged.
//
// Task 8b: the rules of the lead's repeated end notice (control -3), and of the test switch that loses end
// acknowledgements (control -4); both at the end of this file.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace doa4::rpo::match {

using Bytes = std::vector<uint8_t>;

inline constexpr uint16_t kBundleMagic = 0xFFB1;  // MW-10: a game datagram's first u16 is at most 1208
inline constexpr uint8_t kBundleVersion = 1;
inline constexpr size_t kMaxRepeats = 4, kMaxBundle = 1210, kMaxInput = 137;
static_assert(4 + (kMaxRepeats + 1) * (2 + kMaxInput) <= kMaxBundle);  // 699: a full bundle always fits

struct InputInfo {  // from a type-9 input
  uint64_t match_id, sender;
  uint32_t frame;
};

// nullopt: not a plain type-9 input. Accepts only: size >= 53; byte +2 == 9; BE16(+11) == 0; BE16(+0) == 28*count + 23
// with count in 1..4; size == BE16(+0) + 2; the frame's top bit clear. Safe on any size, 0 bytes included.
std::optional<InputInfo> ParseInput(std::span<const uint8_t> d);

// The sender id a type-9 datagram claims (BE64 at +13): inputs, resend requests and the control codes alike. nullopt: not
// a type-9, or too short to name one. The game always writes its own id there (sub_8242F368, sub_8242FA90, sub_824302F8).
std::optional<uint64_t> InputSender(std::span<const uint8_t> d);

// The first u16 (big-endian) is kBundleMagic. False for fewer than 2 bytes.
bool IsBundle(std::span<const uint8_t> d);

// The caller's precondition: at most kMaxRepeats repeats, and the primary and every repeat pass ParseInput. With no
// repeat it returns the primary unchanged (no header).
Bytes PackBundle(std::span<const uint8_t> primary, std::span<const Bytes> repeats_oldest_first);

struct Unpacked {
  Bytes primary;
  std::vector<Bytes> repeats;  // oldest first
};

// nullopt = refuse the whole datagram. Refuses: fewer than 4 bytes; a first u16 other than kBundleMagic (so a plain
// input is refused); a version other than 1; n == 0 or n > 5; a piece's length field or its bytes running past the end;
// bytes left over after piece n; a primary or a repeat that fails ParseInput (so no piece is itself a bundle); a repeat
// whose sender or match id differs from the primary's. A bundle of one piece (n = 1) is accepted.
std::optional<Unpacked> UnpackBundle(std::span<const uint8_t> d);

// ---- Task 3: arrival table, wait policy, give-up counter, meter line ----

// Which input frames have arrived, per carrier member. NOT thread-safe by design: the carrier holds its own lock around
// every call.
//
// At most kArrivalRows rows, one per from_member (any uint32 value). A Note from a member with no row while every row
// is in use takes over the row whose last accepted note is OLDEST (the smallest remembered counter value) and goes on;
// a member owns only its own row, so one member cannot flush the table, only take over the single stalest row. A row
// holds the sender and the current match id of its last accepted input, the ONE match
// id it replaced (with its own has-flag: no field uses 0 as "none", so id 0 and sender 0 are ordinary values), and a
// window of the last kArrivalWindow frames ending at the highest frame noted. A cleared window also forgets the highest
// frame: the next frame is accepted whatever its number. Window arithmetic is done on differences (highest - frame,
// frame - highest), so frames near 0 and near 0xFFFFFFFF behave.
//
// Note(from, in):
//   1. no row for `from`: make one with this match id and sender (a full table gives up its stalest row, see above).
//   2. in.match_id is the row's REPLACED id: ignored (false, nothing changes). Only one replaced id is remembered: after
//      A, B, C a late A is taken as a new match by rule 3: A becomes current and C the replaced id, so every later C
//      input from that member is ignored here until a fourth id arrives. For the rest of match C that member's repeats
//      are unused and Has(C, ...) is false, so every frame that waits for that member's input runs to its cap (up to
//      rpo_match_wait_ms) without a take. The give-up needs kGiveUpAfter capped waits in a row, and a frame whose input
//      the game already holds resets that count, so with an input delay the copy can keep paying the cap on late
//      frames; a further stale A datagram re-arms a give-up (it is accepted into A's window and raises LastNoteSeq).
//      Pacing only: no wrong input reaches the game. Accepted: no honest route sends a datagram two matches old (a match
//      id lasts a whole scene; the game's old-match reply carries the id one back), so only a hostile member can, and
//      only against its own row on the copy that receives it.
//   3. in.match_id differs from the row's current id: the current id becomes the replaced id, the window is cleared,
//      the new id becomes current.
//   4. in.sender differs from the row's sender (same match id): the sender becomes the new one and the window is
//      cleared (one member is one sender per match; a change is a fresh start, never merged).
//   Then: a frame above the highest shifts the window (a jump of kArrivalWindow or more clears it) and returns true; a
//   frame inside the window returns true if it was not seen yet (and marks it), false if seen; a frame below the window
//   returns false and changes nothing.
// Has(match_id, sender, frame): some row has that CURRENT match id and that sender and the frame marked in its window.
// LastNoteSeq(sender): a table-wide counter rises by 1 on every Note that returned true; each row remembers the value of
//   its last such Note; this returns the largest remembered value among rows whose sender is `sender`, 0 if none. It
//   rises only when that sender delivers something new.
// "Arrived", "noted" and "delivered" mean INTO the carrier's ring, not taken by the game: the game has an input only
//   after its own receive took it from the ring (the pass's socket read, or the take before the match step, Task 8a).
// Clear(): empties every row and does NOT reset the counter (a value handed out before never repeats).
inline constexpr size_t kArrivalRows = 8;
inline constexpr uint32_t kArrivalWindow = 64;  // frames; the window is one uint64_t, so at most 64
// Every shift of the window is by a difference already checked to be below kArrivalWindow, so 0..63: no shift by 64
// or more can happen (a shift by the word's width is undefined behaviour).
static_assert(kArrivalWindow >= 1 && kArrivalWindow <= 64);

class ArrivalTable {
 public:
  bool Note(uint32_t from_member, const InputInfo& in);
  bool Has(uint64_t match_id, uint64_t sender, uint32_t frame) const;
  uint32_t LastNoteSeq(uint64_t sender) const;
  void Clear();

 private:
  struct Row {
    uint32_t from_member = 0;
    uint64_t sender = 0, match_id = 0;
    bool has_replaced = false;
    uint64_t replaced_id = 0;
    bool has_frames = false;  // false: the window is empty and `highest` means nothing
    uint32_t highest = 0;
    uint64_t seen = 0;  // bit k: frame highest - k was noted
    uint32_t last_seq = 0;
  };
  Row rows_[kArrivalRows];
  size_t n_rows_ = 0;
  // uint32: wraps after 2^32 accepted notes. After a wrap the values start again below the one a GiveUp remembered, so a
  // given-up state stays given up (the safe direction: no waiting) until a Reset; the eviction order is also briefly
  // wrong then.
  uint32_t seq_ = 0;
};

// Read by the frame hook on the main thread, every frame.
// Every field defaults to false or 0, so a default-constructed WaitInputs does not wait.
struct WaitInputs {
  bool online_room = false, in_scope = false;  // in_scope: see Task 5 (the step ran LAST frame from an allowed caller)
  uint32_t state = 0, members = 0, end_armed = 0;  // netmatch +0, +4, +14528
  bool local_is_member = false, others_ready = false;  // others_ready: every other member's bit or table entry for T
  int cap_ms = 0;                                      // cvar rpo_match_wait_ms
};

// All of: online_room, in_scope, state == 3, 2 <= members <= 4, end_armed == 0, local_is_member, !others_ready, cap_ms > 0.
bool ShouldWait(const WaitInputs& w);

// kGiveUpAfter capped waits with no in-time arrival between them -> no waiting until the other fighter delivers
// something new. The count is reset ONLY by evidence that inputs arrive in time: a wait that ended early because the
// input came (OnWaitEnd(false)) or a frame where the input was already there (OnFrameWithoutWait(true)). A frame that
// did not wait for any other reason (out of scope, wrong state, not armed, cap 0) leaves the count alone, so a silent
// peer that makes ShouldWait flicker still costs at most kGiveUpAfter capped waits. Nothing but Armed and Reset clears a
// give-up.
//
// For the caller (Task 5): the sequence number given to Armed and OnWaitEnd is ArrivalTable::LastNoteSeq of the OTHER
// member's sender id, read once per frame, the same value to both. Armed is called only on a frame where ShouldWait is
// true; a frame where ShouldWait is false or Armed is false calls OnFrameWithoutWait with the others_ready the caller
// computed for this frame.
//
// INTENDED: ANY new frame from the other fighter re-arms the wait (a late frame, a repeat that was news), not only the
// tick the wait needs; that is the design's "until an input from that fighter arrives again". After a re-arm a silent
// peer costs up to kGiveUpAfter more capped frames.
inline constexpr int kGiveUpAfter = 8;

class GiveUp {
 public:
  // Not given up: true. Given up and last_note_seq greater than the one seen at the give-up: clears the give-up, true.
  // Otherwise false. Does not touch a pending JustGaveUp.
  bool Armed(uint32_t last_note_seq);
  // hit_cap: count += 1; at kGiveUpAfter: given up, last_note_seq remembered, count = 0, JustGaveUp pending.
  // !hit_cap: count = 0.
  void OnWaitEnd(bool hit_cap, uint32_t last_note_seq);
  // A frame that did not wait: others_ready (the input was there in time) sets count = 0; otherwise the count is left
  // alone. Neither clears a give-up nor a pending JustGaveUp.
  void OnFrameWithoutWait(bool others_ready);
  void Reset();               // new match id: count = 0, not given up, no pending JustGaveUp
  bool JustGaveUp();          // true once after each give-up (for the log line), then false until the next

 private:
  int count_ = 0;
  bool given_up_ = false;
  uint32_t seq_at_give_up_ = 0;
  bool pending_ = false;
};

struct MeterSecond {  // every field defaults to 0
  uint32_t ticks = 0, frames = 0, stalls = 0, waits = 0, wait_us_total = 0, wait_us_max = 0, capped = 0, late = 0,
           rep_used = 0, bundles_bad = 0, gave_up = 0;
  // Task 8a: datagrams the take handed to the game; steps that advanced (t) and that stalled (s), by the pass's
  // StepClass (0 bit, 1 table only, 2 neither; a step of class kNone counts in neither array)
  uint32_t taken = 0, t[3] = {}, s[3] = {};
};
enum class Scope { kFight, kSelect };  // printed as "fight" / "select"

// One line, single spaces, no trailing space or newline, fixed field order (wait_us prints wait_us_total, wait_max_us
// prints wait_us_max):
// "match-meter scope=fight delay=4 ticks=60 frames=60 stalls=0 waits=2 wait_us=3100 wait_max_us=2000 capped=0 late=0
//  rep_used=1 bundles_bad=0 gave_up=0 taken=0 t0=0 t1=0 t2=0 s0=0 s1=0 s2=0"
std::string MeterLine(const MeterSecond& m, int delay, Scope scope);

// ---- Task 5: the pure parts of the frame-top wait (rpo_match_hooks.cpp wires them to the game) ----
//
// The netmatch block (guest 0x830C1CB0, rp_hash.h kNetmatch) as the game's match step sub_8242F6E0 uses it (checked
// against its generated code, generated/default/dead_or_alive_4_recomp.11.cpp:18640-19145: `stw r11,14524(r31)`,
// `lwz r11,14528(r31)`, `lwz r10,14612(r31)`, `addi r8,r31,14548`). Offsets from the block's start; every field is
// big-endian, u32 unless noted.
inline constexpr uint32_t kNmState = 0;         // 3 = the match runs
inline constexpr uint32_t kNmMembers = 4;       // raw: the game's own count, not clamped
inline constexpr uint32_t kNmMatchId = 8;       // u64
inline constexpr uint32_t kNmIds = 24;          // u64 per member: ids[i] at +24 + 8*i
inline constexpr uint32_t kNmTick = 64;         // the lockstep tick counter
inline constexpr uint32_t kNmStall = 14524;     // 1 = the step stalled this call (the other input was missing)
inline constexpr uint32_t kNmEndArmed = 14528;  // non-zero: the match end is armed
inline constexpr uint32_t kNmBits = 14548;      // 32 bytes: bits[T & 31] bit (1 << i) = member i's input for T is in
inline constexpr uint32_t kNmDelay = 14612;     // the match's input delay
inline constexpr size_t kNetmatchReadSize = 14616;  // the highest byte read is +14615
inline constexpr uint32_t kNmMaxIds = 4;            // ids read: at most 4 (ruling P5-2), whatever `members` says

struct NetmatchView {  // a plain copy of the fields above, big-endian decoded
  uint32_t state = 0, members = 0;
  uint64_t match_id = 0, ids[kNmMaxIds] = {};  // ids beyond min(members, 4) stay 0
  uint32_t tick = 0;
  uint8_t bits[32] = {};
  uint32_t stall = 0, end_armed = 0, delay = 0;
};
// `netmatch` points at the block's first byte and holds at least kNetmatchReadSize bytes.
NetmatchView ReadNetmatch(const uint8_t* netmatch);

// The local fighter's place in the view: the first i < min(members, 4) with ids[i] == local_id. A local_id of 0 is never
// a member (0 = "no local id").
struct LocalMember {
  bool is_member = false;
  uint32_t index = 0;
};
LocalMember FindLocal(const NetmatchView& v, uint64_t local_id);

// The local id, ruling MW-21: as the game's getter sub_8244B318 reads it: p = the BE u32 at guest kLocalIdPointer;
// p == 0: no local id; else the BE u64 at guest p + kLocalIdOffset. LocalIdAt(p) is that u64's guest address, or nullopt
// when p == 0 or the 8 bytes would end past 2^32 (p > 0xFFFFFFFF - 4343).
inline constexpr uint32_t kLocalIdPointer = 0x82E6EC10;
inline constexpr uint32_t kLocalIdOffset = 4336;
std::optional<uint32_t> LocalIdAt(uint32_t p);

// T = v.tick + 1 (u32, wraps). Copies state, members (raw), end_armed; online_room, in_scope and cap_ms come from the
// arguments. local_is_member = FindLocal. others_ready: false when not a member; else true when for EVERY i <
// min(members, 4) other than the local index, bit (1 << i) of v.bits[T & 31] is set OR has_input(v.ids[i], T); true
// with no other member. has_input is asked only for members whose bit is clear (never for the local id).
WaitInputs ReadWaitInputs(const NetmatchView& v, uint64_t local_id, bool online_room, bool in_scope, int cap_ms,
                          const std::function<bool(uint64_t sender, uint32_t frame)>& has_input);

// The wait loop (ruling P5-7). The deadline = now_us() at entry + cap_ms * 1000, computed ONCE. Loop: others_ready() ->
// end, hit_cap false; else remaining = deadline - now_us(); remaining <= 0 -> end, hit_cap true; else wait(remaining)
// and loop (its return value is only a hint: it never ends the loop). waited_us = now_us() at the end - entry, at least
// 0. cap_ms <= 0: no wait, no call, hit_cap false, waited 0.
struct WaitResult {
  bool hit_cap = false;
  uint32_t waited_us = 0;
};
WaitResult WaitForOthers(int cap_ms, const std::function<int64_t()>& now_us, const std::function<bool()>& others_ready,
                         const std::function<bool(int64_t remaining_us)>& wait);

// Whether this frame is in scope: the step ran since the last take and its caller is allowed. OnStep marks "ran" and,
// when fight, "fight seen"; several steps in one frame OR together. TakeForFrame returns ran && (scope_cvar >= 1 ||
// fight seen), remembers fight seen for LastTakeWasFight, then clears both. NOT thread-safe: the caller locks.
class ScopeLatch {
 public:
  void OnStep(bool fight);
  bool TakeForFrame(int scope_cvar);
  bool LastTakeWasFight() const;

 private:
  bool ran_ = false, fight_ = false, last_fight_ = false;
};

// The log texts (rpo_match_hooks.cpp prefixes "[doa4][RPO] "):
// "match-wait role member=<i> of <n> xuid_match=<0|1>" or "match-wait role watcher of <n> xuid_match=<0|1>".
std::string RoleLine(LocalMember me, uint32_t members, bool xuid_match);
// "match-wait gave up after 8 capped, tick <tick>" (the caller passes T = tick + 1).
std::string GaveUpLine(uint32_t tick);

// One step call's tick advance: 0 when the match id changed across the call or the tick went down, else the difference.
uint32_t StepTickDelta(uint64_t id_before, uint64_t id_after, uint32_t tick_before, uint32_t tick_after);

// The three cvars, clamped again where they are read (a range is not a promise about a value set before it existed).
int ClampMatchWaitMs(int v);   // 0..16
int ClampMatchRepeats(int v);  // 0..4
int ClampMatchScope(int v);    // 0..1

// True on the first call and whenever the id differs from the previous call's (0 is an ordinary id).
class MatchIdWatch {
 public:
  bool Changed(uint64_t id);

 private:
  bool has_ = false;
  uint64_t last_ = 0;
};

// True once per match id: on the first call with state == 3 for an id other than the one it was last true for (id 0 is
// an ordinary id; the first such call ever is true).
class RoleOnce {
 public:
  bool Due(uint64_t match_id, uint32_t state);

 private:
  bool has_ = false;
  uint64_t done_ = 0;
};

// The meter's second: Due is true once each time kMeterPeriodUs have passed since Start or the last true, and then
// restarts from now_us (a long gap gives one true, not one per second missed).
inline constexpr int64_t kMeterPeriodUs = 1000000;
class MeterWindow {
 public:
  void Start(int64_t now_us);
  bool Due(int64_t now_us);

 private:
  int64_t start_ = 0;
};

// One frame's give-up wiring (ruling P5-11; rpo_match_hooks.cpp OnFrameTop is the caller, the GiveUp contract above is
// the rule). seq = last_input_seq(v.ids[1 - me.index]) (the OTHER member's sender) when v.members == 2 and
// me.is_member (and me.index < 2, which FindLocal guarantees there: no read past ids), else 0; last_input_seq is called
// at most once per call, before anything else. ShouldWait(w) is evaluated BEFORE giveup.Armed(seq), so Armed is never
// called on a frame that does not wait. Both true: r = run_wait(), giveup.OnWaitEnd(r.hit_cap, seq), gave_up =
// giveup.JustGaveUp(), waited = true, hit_cap and waited_us from r. Otherwise giveup.OnFrameWithoutWait(w.others_ready)
// and the result is all false / 0 (run_wait is not called).
struct FrameWaitOut {
  bool waited = false, hit_cap = false, gave_up = false;
  uint32_t waited_us = 0;
};
FrameWaitOut FrameWait(const WaitInputs& w, const NetmatchView& v, const LocalMember& me, GiveUp& giveup,
                       const std::function<uint32_t(uint64_t sender)>& last_input_seq,
                       const std::function<WaitResult()>& run_wait);

// ---- Task 8a: the take before the match step (rpo_match_hooks.cpp's scheduler hook; rulings MW-24, MW-25) ----
//
// In one pass of the game's main loop the match step runs before the game's socket read, so an input that arrives after
// the last read (during the frame-top wait too) is not in the game's bits when this pass's step looks. Just before the
// scheduler that runs the step, the hook hands the game the inputs of the current match that are in the carrier's ring,
// through the game's own receive calls. Everything else stays in the ring, in order, for the pass's normal read.
//
// Tracks whether local input for (match_id, next_tick) was already pre-sent before waiting/stalling inside
// sub_8242F6E0 (send-before-wait), so a stalled frame neither re-sends nor overwrites its transmitted pad bytes.
// NOT thread-safe: used on the match step's thread (or under the caller's mutex).
class PreSendTracker {
 public:
  // True when (match_id, next_tick) has not been pre-sent yet; marks it sent and remembers (match_id, next_tick).
  bool ShouldPreSend(uint64_t match_id, uint32_t next_tick);
  // True when (match_id, next_tick) was already pre-sent (so __imp__sub_8242F6E0 must skip duplicate store/send).
  bool WasPreSent(uint64_t match_id, uint32_t next_tick) const;
  // Clear once the match changes match_id or advances to/past next_tick.
  void OnAdvanced(uint64_t match_id, uint32_t tick_after);
  void Reset();

 private:
  bool active_ = false;
  uint64_t match_id_ = 0;
  uint32_t next_tick_ = 0;
};

// The match step hook's decision for one pass. T = v.tick + 1 (u32, wraps). kNone unless online_room, state == 3,
// 2 <= members <= 4 and the local id is a member (FindLocal). Else, across every other member i != local: if any has
// neither its bit for T set nor has_input(ids[i], T) -> kNeither; else if every other member has its bit set -> kBit;
// else (all ready, at least one only in the carrier's arrival table) -> kTable. has_input is asked only when the bit
// is clear, with that member's id and T.
enum class StepClass : uint8_t { kNone = 0xFF, kBit = 0, kTable = 1, kNeither = 2 };
StepClass ClassifyStep(const NetmatchView& v, uint64_t local_id, bool online_room,
                       const std::function<bool(uint64_t sender, uint32_t frame)>& has_input);

// True when cls == kTable and in_scope, v.end_armed == 0, cap_ms > 0 (the same terms as ShouldWait, without
// !others_ready; state, members and local_is_member are in cls). The give-up state is not read: GiveUp bounds waiting,
// not taking.
bool ShouldTake(StepClass cls, const NetmatchView& v, bool in_scope, int cap_ms);

// Runs the game's receive loop: recv_one() hands the next datagram to the guest buffer and returns its length (negative
// = none); dispatch(n) gives it to the game. Stops at the first negative or zero length, or after max calls of recv_one;
// a length below 21 is not dispatched and the loop goes on (the game's own rule, generated/default/
// dead_or_alive_4_recomp.12.cpp:4262). The game's own loop goes on at a zero length, this one stops: harmless, the rest
// stays in the ring for the pass's normal read. Returns the number dispatched.
inline constexpr int kTakeMax = 64;  // recv_one calls in one take; the ring holds 256
int TakeInputs(int max, const std::function<int()>& recv_one, const std::function<void(int)>& dispatch);

// ---- Task 7: the guard against inputs from outside the match table (the file comment says why) ----
//
// Whether the game may be handed datagram d while its match table reads v. In this order:
//   1. fewer than 3 bytes: true.
//   2. byte +2 == 8: LegalReady(d), whoever sent it (Task 7b).
//   3. byte +2 != 9: true.
//   4. fewer than 25 bytes: false, whoever sent it (ruling P7-2: the game would read the sender and the frame past the
//      datagram's end, where stale receive-buffer bytes are; it sends no type-9 under 25 bytes itself).
//   5. the frame word (BE u32 at +21) is 0xFFFFFFFF (the start control): LegalStart(d), whoever sent it (Task 7b).
//   6. the frame word has its top bit set (any other control): true, whoever sent it.
//   7. ParseInput refuses it: false, whoever sent it.
//   8. the sender is one of ids[0 .. min(members, 4) - 1]: true; else false.
// The view is read only by rule 8, and of it only members and ids: state, match id and tick are not read (ruling P7-1),
// so rules 2 and 5 hold in every state. An id at or past `members` never counts, so members == 0 refuses every input;
// sender 0 is an ordinary value.
bool GameMayTake(std::span<const uint8_t> d, const NetmatchView& v);

// Task 7b (rulings MW-22, MW-23). The start's legal values. kStartDelayMin..kStartDelayMax is the game's own range, the
// one delay::DelayInRange (rpo_delay.h) reports in; kReadyWishMax is the game's highest wish.
inline constexpr int kStartDelayMin = 0;
inline constexpr int kStartDelayMax = 10;
inline constexpr uint32_t kReadyWishMax = 10;

// Precondition: a type-9 datagram with frame word 0xFFFFFFFF. True iff it holds 45 bytes or more, the BE u32 at +37 is
// exactly 0x3F800000 (the float 1.0: the copy count) and the BE u32 at +41 (the delay) equals the exact IEEE-754 bits
// of one of +0.0f .. 10.0f (rejecting -0.0f). Reads nothing else. Longer ones pass by the same rule (the game makes 53 bytes).
bool LegalStart(std::span<const uint8_t> d);

// Precondition: a type-8 datagram (byte +2 == 8). With 26 bytes or more and byte +21 == 1 (the ready message): true iff
// the BE u32 word at +22 is 0..kReadyWishMax, an F1 marker (the high half is delay::kMarkTag's, the low half
// delay::kMarkLowest..delay::kMaxFrames, 1..8; delay::Unmark reads the same range), or a legal fighter marker of the
// delay rule (delay::UnmarkFighter, constexpr: the high half delay::kFighterTag's, the wish 1..10 in bits 8-15, the
// frames 2..8 in bits 0-7). Any other type-8: true.
bool LegalReady(std::span<const uint8_t> d);

// Takes datagrams from `next` until one may be handed to the game. `next` false: false (then *d and *from mean
// nothing). `view` is asked once per call, after the first datagram was taken, and not at all when there is none; no
// view: the first datagram is handed on, true. A datagram GameMayTake refuses adds 1 to *refused and the next one is
// taken.
bool RecvGuarded(const std::function<bool(Bytes*, uint32_t*)>& next,
                 const std::function<std::optional<NetmatchView>()>& view, Bytes* d, uint32_t* from, uint32_t* refused);

// The guard's log line, at most one a second: "match-guard nonmember_inputs=<total>" when total differs from the total
// of the last line (0 before the first line) and either no line was given yet or kMeterPeriodUs have passed since it.
// A rise inside the second is reported by the first call at or past it. `total` includes malformed ones from members
// (GameMayTake's rules 4 and 7) and, from anyone, illegal starts and ready words (rules 5 and 2).
class GuardLine {
 public:
  std::optional<std::string> Due(uint32_t total, int64_t now_us);

 private:
  bool has_line_ = false;
  uint32_t last_total_ = 0;
  int64_t last_line_us_ = 0;
};

// ---- Task 8b, Part 1: the test switch that loses the first end acknowledgement of each match end ----
//
// At the end of each match scene the game's joiner answers the lead's end notice (control -3) with one end
// acknowledgement (control -4) and never repeats it unasked (it answers each repeated notice, Part 2). True iff d is one: 25 bytes or more, byte +2 == 9 and the frame
// word (BE u32 at +21) 0xFFFFFFFC. Reads nothing else; safe on any size.
bool IsEndAck(std::span<const uint8_t> d);

// DOA4_RPO_SIM_DROP_END_ACKS (rp_switch.h): whether LivePort::Send (rpo_live.cpp) drops d at now_ms. Anything but an end
// ack: false, and nothing changes. An end ack: true when it is the first one, or the last one this object saw, dropped
// or not, was 1000 ms or more before (the unsigned 32-bit difference, so the clock may wrap). So of the end acks of one
// match end (the first, then its repeats within a second of each other) only the first is dropped. No clock of its own.
class EndAckDropper {
 public:
  bool Drop(std::span<const uint8_t> d, uint32_t now_ms);

 private:
  std::optional<uint32_t> last_ms_;  // when the last end ack was seen
};

// ---- Task 8b, Part 2: the lead repeats its end notice (ruling MW-26) ----
//
// At a match end the game's lead (match index 0) sets netmatch state 2, sends one end notice (control -3) to each
// member and waits for each one's end ack (-4), which is sent once: a lost one leaves both copies waiting. The game's
// joiner answers a repeated notice of the match it ended with another end ack (its old-match path, generated/default/
// dead_or_alive_4_recomp.11.cpp:19215-19223, 19462-19483) and does nothing else with it. So our copy keeps the notice
// the game sent (LivePort::Send, rpo_live.cpp) and sends it again while the state stays 2 (rpo_match_hooks.cpp
// OnFrameTop, live::ResendEnd). Not guarded: a late end ack of this end in the NEXT match's state 2 (the game reads no
// id there); the next state 2 is a whole scene later.

// True iff d is an end notice: 25 bytes or more, byte +2 == 9 and the frame word (BE u32 at +21) 0xFFFFFFFD. Reads
// nothing else; safe on any size.
bool IsEndNotice(std::span<const uint8_t> d);

// Precondition: IsEndNotice(d). Whether d is the notice of the match that is ending now: v.state == 2 and the BE u64 at
// d+3 equals v.match_id. (Two other game paths answer an old match's datagram with a -3 of the OLD id, :19225-19253 and
// :19391-19454: those must not replace the kept one.)
bool IsCurrentEndNotice(std::span<const uint8_t> d, const NetmatchView& v);

// The kept end notice: its bytes and where it went. NOT thread-safe: the caller locks.
// Note: the kept id again: the bytes become the newest ones and `to` is added unless it is there or kEndKeepMax are
// (a fifth destination is ignored). Another id, or nothing kept: everything is replaced. Id 0 is an ordinary value.
// For: false, outputs untouched, when nothing is kept or the kept id is another one; else true, with copies.
inline constexpr size_t kEndKeepMax = 4;

class EndKeep {
 public:
  void Note(uint64_t id, std::span<const uint8_t> d, uint32_t to);
  bool For(uint64_t id, Bytes* d, std::vector<uint32_t>* to) const;
  void Clear();

 private:
  bool has_ = false;
  uint64_t id_ = 0;
  Bytes d_;
  std::vector<uint32_t> to_;
};

// When to send the kept notice again. OnFrame is called once a frame in a room with the match table's state and id (id 0
// included); Reset out of a room (silent: nothing remembered, sent() 0).
//   A frame counts when state == 2 and the frame before had the same id (its state may have been 3). A first frame ever
//   has no id before it and does not count. On every kEndResendEvery-th counted frame: kSend, at most kEndResendMax
//   times; on the next such frame after the last send: kGaveUp, once; then nothing while state stays 2 with this id.
//   A frame with state != 2 or with another id ends the count, with kLeft when a kSend was given in it (after kGaveUp
//   too), else kNone. Another id with state 2 at once: that frame does not count, the next one does.
// kLeft says only that state 2 was left, not that the end was acknowledged.
// sent(): the kSends of the running count, or of the last one until the next count starts.
inline constexpr uint32_t kEndResendEvery = 8;
inline constexpr uint32_t kEndResendMax = 75;  // 600 frames, about 10 s at 60 a second

class EndResend {
 public:
  enum class Act { kNone, kSend, kGaveUp, kLeft };
  Act OnFrame(uint32_t state, uint64_t match_id);
  uint32_t sent() const { return sent_; }
  void Reset();

 private:
  bool has_id_ = false;
  uint64_t id_ = 0;     // the frame before's
  uint32_t count_ = 0;  // counted frames; 0 = no count runs. Stops at the give-up.
  uint32_t sent_ = 0;
  bool gave_up_ = false;
};

// The log texts: "match-end resend to=<to> id=<16 hex digits, lower case>" (to: how many destinations took it),
// "match-end left state 2 after <sent> resends", "match-end resend gave up after 75".
std::string EndResendLine(int to, uint64_t match_id);
std::string EndLeftLine(uint32_t sent);
std::string EndGaveUpLine();

// ---- Match-box plan Task 1: the numbers of the box that shows, during a DOA ONLINE match this copy fights in, the
// ping of the other fighters and the match's input delay (Task 2 draws it; a copy that only watches shows nothing) ----
struct BoxMatch {                   // the DOA ONLINE match this copy fights in
  uint32_t delay = 0;               // +14612 (kNmDelay)
  uint32_t others_count = 0;        // 1..3
  uint64_t others[kNmMaxIds] = {};  // the other fighters' ids, table order, first others_count; the rest 0
  bool operator==(const BoxMatch&) const = default;
};
// v.state == 3, FindLocal(v, local_id) a member, min(v.members, 4) >= 2, v.delay 1..10; else none. An other id of 0 is
// kept.
std::optional<BoxMatch> BoxMatchOf(const NetmatchView& v, uint64_t local_id);
// The frame step stores, any thread copies (one mutex, held for the copy only). None until the first PublishBox.
void PublishBox(const std::optional<BoxMatch>& m);
std::optional<BoxMatch> PublishedBox();
// The largest ping_of(id) over the others; none when any has none. None when others_count == 0 (ruling MB-T1b: no
// other fighter, no ping; BoxMatchOf never makes one).
std::optional<uint32_t> BoxPing(const BoxMatch& m,
                                const std::function<std::optional<uint32_t>(uint64_t id)>& ping_of);

// ---- Custom costumes Task 7: deterministic scene RNG resync (0x8357B5C0) in mixed DOA ONLINE matches ----
// True iff in_room && custom_sync. Retail-only matches (custom_sync == false) and offline play return false so zero
// writes touch kSceneMt.
bool ShouldResyncSceneGenerator(bool in_room, bool custom_sync);

struct SceneGenSummary {
  bool custom_sync = false;
  uint32_t gen_sync_frames = 0;
  uint32_t gen_sync_locked = 0;
  bool operator==(const SceneGenSummary&) const = default;
};

// Tracks per-match scene-generator resync counts across fight-site re-seeds (kFightSite = 0x82403F4C) and emits a
// single summary when the match ends (netmatch state 0, match_id change, or room exit). NOT thread-safe: caller locks.
class SceneGenTracker {
 public:
  std::optional<SceneGenSummary> OnFightStep(uint64_t match_id, bool custom_sync, bool resynced, bool locked);
  std::optional<SceneGenSummary> FinishIfEnded(uint32_t netmatch_state, uint64_t current_match_id);
  std::optional<SceneGenSummary> FinishAndReset();

 private:
  bool active_ = false;
  uint64_t match_id_ = 0;
  SceneGenSummary summary_{};
};

// "scene-gen sync: custom_sync=<0|1> gen_sync_frames=<n> gen_sync_locked=<n>"
std::string SceneGenSyncLine(const SceneGenSummary& s);

// Wave 2 retail DOA ONLINE bugfix rules (pure, host-tested in rpo_match_host_test.cpp):
//
// 1. sub_8242FA90 resend upper-bound off-by-one: guest rejects resend requests with req > tick + delay - 1
//    (recomp.59.cpp:5416-5423), which deadlocks delay == 1 on burst loss (req == tick + 1 > tick) and drops
//    in-flight frames already stored in the 32-slot ring (last_sent at 0x830C1CA8). Returns the temporary
//    delay value to install around __imp__sub_8242FA90, or 0 if no override is needed.
inline constexpr uint32_t kLastSentFrameAt = 0x830C1CA8u;
inline constexpr uint32_t ResendDelayOverride(uint32_t raw_frame, uint32_t tick, uint32_t delay,
                                              uint32_t last_sent) {
  if ((raw_frame & 0x80000000u) == 0 || raw_frame >= 0xFFFFFFFCu) return 0;
  const uint32_t req = raw_frame & 0x7FFFFFFFu;
  if (req < tick || req > last_sent || (last_sent - req) >= 31u) return 0;
  const uint32_t guest_max = delay > 0 ? (tick + delay - 1u) : 0u;
  if (delay > 0 && req <= guest_max) return 0;
  return req - tick + 1u;
}

// 1b. The first tick at an input delay of 0 (0-frame auto delay in rollback fights). Tick 0 has no input from anyone: the
//    receiver drops a frame below tick + 1, so no player ever sees another's frame 0 and both must take it as neutral.
//    With a delay of 1 or more nothing is stored for frame 0. At 0 the game's own store (sub_8242F270) writes this
//    player's pad there, and the joiner, whose latch reads the sub-slot just written, would run tick 0 with a pad the
//    host never got. Returns the guest address of the 28 bytes to clear after that store, or nothing for any other
//    frame, state, player or sub-slot. store_sub = the block's word at kNmStoreSub.
inline constexpr uint32_t kNmStoreSub = 60;             // the sub-slot (0..3) sub_8242F270 writes
inline constexpr uint32_t kInputRingAt = 0x830C1CFCu;   // per member 32 slots of 4 sub-slots of 28 bytes
inline constexpr uint32_t kInputSubBytes = 28;
inline std::optional<uint32_t> FirstTickInputAt(const NetmatchView& v, uint64_t local_id, uint32_t store_sub) {
  if (v.state != 3 || v.tick != 0 || v.delay != 0 || store_sub >= 4) return std::nullopt;
  const LocalMember local = FindLocal(v, local_id);
  if (!local.is_member) return std::nullopt;
  return kInputRingAt + local.index * (32u * 4u * kInputSubBytes) + store_sub * kInputSubBytes;
}

// 2. sub_82434D48 (room_HostOnClientRequest) case 0x0F mode 3 OOB write: scans the roster at 0x833FBFA6
//    (count at 0x833FBFA2) with no uVar8 < 16 check afterward, corrupting 0x833FC06E..6F if the sender XUID
//    is missing. Returns false only when the packet would trigger that OOB write.
inline bool Mode3ChoiceHasMember(uint8_t sub_kind, uint8_t room_mode, uint32_t room_seq, uint32_t pkt_seq,
                                 uint32_t roster_count, const uint64_t* roster_xuids, uint64_t sender_xuid) {
  if (sub_kind != 0x0Fu || room_mode != 3u || room_seq != pkt_seq) return true;
  const uint32_t n = roster_count < 16u ? roster_count : 16u;
  for (uint32_t i = 0; i < n; ++i) {
    if (roster_xuids[i] == sender_xuid) return true;
  }
  return false;
}

// 3. Packet 0x0B (sent by a departing host to the next member in 82449A48, dropped by 8242BD10): returns true
//    when a valid 0x15-byte type-0x0B packet arrives from the member still listed at slot 0 (current host),
//    indicating the host's type-0x0A migration packet was lost.
inline bool IsHostDepartPacket0B(const uint8_t* pkt, uint32_t len, uint32_t member_count, uint64_t host_xuid,
                                 uint64_t local_xuid) {
  if (!pkt || len != 0x15u || pkt[2] != 0x0Bu) return false;
  const uint32_t body_len = (uint32_t(pkt[0]) << 8) | uint32_t(pkt[1]);
  const uint32_t voice_len = (uint32_t(pkt[0x0B]) << 8) | uint32_t(pkt[0x0C]);
  if (body_len + voice_len + 2u != 0x15u) return false;
  if (member_count < 2u || host_xuid == 0 || host_xuid == local_xuid) return false;
  uint64_t sender = 0;
  for (int i = 0; i < 8; ++i) sender = (sender << 8) | uint64_t(pkt[0x0D + i]);
  return sender == host_xuid;
}

// 4. Spectator idle XZ drift convergence (sub_824F59B0): the guest skips updating fighter X/Z when idle
//    whenever hypot(dx, dz) <= 1.0f, leaving persistent sub-meter spacing errors on spectators. When finite
//    and 0.02f < dist <= 1.0f (and cur != pkt), converge 25% toward pkt per tick.
inline bool ConvergeSpectatorXZ(float cur_x, float cur_z, float pkt_x, float pkt_z, float* out_x, float* out_z) {
  const float dx = pkt_x - cur_x;
  const float dz = pkt_z - cur_z;
  const float d2 = dx * dx + dz * dz;
  if (!(d2 > 0.0004f && d2 <= 1.0f)) return false;  // rejects NaN/Inf, <= 0.02f, and > 1.0f
  if (out_x) *out_x = cur_x + dx * 0.25f;
  if (out_z) *out_z = cur_z + dz * 0.25f;
  return true;
}

// 5. Tag spectator stage/camera sync trailer (sub_824F5F48 / sub_824F60B8):
//    Retail DOA4 forbade multi-tier and special stages in Tag, so sub_823EACB8 / sub_823EAF18 reused the
//    12-byte stage-sync slot (record+76..87) for Tag partner data and skipped stage sync entirely.
//    With doa4_tag_all_stages, Tag matches on tiered/special stages leave spectators stuck on tier 0 /
//    sub-stage 0 with wrong floor heights and camera framing. Bytes +88..+98 of the 99-byte relay record
//    (buf+12..22 relative to sub_824F5F48/sub_824F60B8's r3) are unused and zeroed by the game; we carry
//    a magic-tagged stage trailer there (backwards-compatible with older hosts that leave buf+12 == 0).
inline constexpr uint32_t kTagStageTrailerOffset = 12u;
inline constexpr uint32_t kTagStageTrailerBytes = 11u;
inline constexpr uint8_t kTagStageMagicTier = 0xA5u;    // +13..15: 3 bytes from sub_823EB618
inline constexpr uint8_t kTagStageMagicStage6 = 0xA6u;  // +13..22: 10 bytes from 0x830AD3E4..ED
inline constexpr uint8_t kTagStageMagicStage8 = 0xA8u;  // +13..14: 2 bytes for DAT_8320E034 (Stage 6 & 8)

enum class TagStageKind : uint8_t { kTiered = 0, kStage6 = 1, kStage8 = 2 };

inline TagStageKind ClassifyRelayStage(uint8_t stage_id, uint8_t sub_stage) {
  if (stage_id == 6u || (stage_id == 21u && sub_stage == 4u)) return TagStageKind::kStage6;
  if (stage_id == 8u || (stage_id == 21u && sub_stage == 3u)) return TagStageKind::kStage8;
  return TagStageKind::kTiered;
}

// Selects which trailer magic a Tag host emits for this relay packet. Stage 6 needs both the 10-byte traffic
// block (0xA6) and the 2-byte ambient timer (0xA8) in an 11-byte trailer, so it sends 0xA8 every 4th packet
// and 0xA6 on the other 3 packets.
inline uint8_t SelectTagStageMagic(TagStageKind kind, uint32_t seq) {
  switch (kind) {
    case TagStageKind::kStage6: return (seq & 3u) == 0u ? kTagStageMagicStage8 : kTagStageMagicStage6;
    case TagStageKind::kStage8: return kTagStageMagicStage8;
    case TagStageKind::kTiered: return kTagStageMagicTier;
  }
  return 0u;
}

// Validates that an incoming trailer magic byte matches the spectator's locally loaded stage.
inline bool AcceptTagStageMagic(uint8_t magic, TagStageKind local_kind) {
  switch (local_kind) {
    case TagStageKind::kTiered: return magic == kTagStageMagicTier;
    case TagStageKind::kStage6: return magic == kTagStageMagicStage6 || magic == kTagStageMagicStage8;
    case TagStageKind::kStage8: return magic == kTagStageMagicStage8;
  }
  return false;
}

// 6. Spectator smoothness under packet loss (sub_8243ADF8, sub_824395E0, and rpo_carrier staggered resend):
//    Retail DOA4 sends one 669-byte (0x29D) type-0x10 kind 4/5 spectator block every 6 frames (100 ms) into a
//    4-slot ring (0x833F9F00). Under packet loss:
//      - sub_8243ADF8 stalls for 24 frames (400 ms) on any missing slot even when future slots are already filled,
//        which also lets subsequent packets collide and trigger a 500 ms full-ring wipe in sub_824395E0.
//      - sub_824395E0 (loc_82439720) rewinds cur_chunk backward onto an already-played chunk if a late duplicate
//        arrives while cur_chunk is not playing, jerking playback backward and overwriting a future slot.
inline constexpr size_t kSpectatorBlockSize = 0x29Du;       // 669 bytes
inline constexpr uint32_t kSpectatorSkipGraceFrames = 4u;   // ~83 ms grace (frame 0..4) before skipping missing chunk

struct SpectatorBlockInfo {
  uint64_t sender_id = 0;   // +0x0D u64 BE
  uint32_t stream_key = 0;  // +0x15 u32 BE
  uint32_t kind = 0;        // +0x1D u32 BE & 0x7FFFFFFF (4 or 5)
  uint32_t block_seq = 0;   // +0x21 u32 BE
  uint64_t group_head = 0;  // +0x27D u64 BE
};

// Parses a plain retail DOA4 type-0x10 kind 4/5 spectator frame block (669 bytes). Returns nullopt for any
// non-spectator packet, stream-close (kind 10), viewer-group table (kind 11), or malformed header length.
std::optional<SpectatorBlockInfo> ParseSpectatorBlock(std::span<const uint8_t> datagram);

struct SpectatorRingView {
  uint32_t state = 0;          // 0x833F9F00 (5 = spectating)
  uint32_t cur_chunk = 0;      // 0x833F9F04
  uint32_t sub_frame = 0;      // 0x833F9F08
  uint32_t record_idx = 0;     // 0x833F9F0C
  uint32_t stream_key = 0;     // 0x833FA888
  uint32_t stall_frames = 0;   // 0x833FA8A0
  uint32_t slot_state[4] = {}; // 0x833FA874..80 (0 = empty, 1 = filled, 2 = playing)
};

// Called after sub_8243ADF8: when spectating (state == 5), stalled on an empty current slot for at least
// kSpectatorSkipGraceFrames, and a future slot (cur_chunk + 1..3) is already filled (state == 1), skips
// cur_chunk forward to the earliest filled slot and begins playing it immediately. Leaves the ring untouched
// when no future slot is filled (preserving retail's stall_frames > 60 end-of-stream timeout).
bool RecoverSpectatorRing(SpectatorRingView* ring);

// Tracks the highest chunk sequence that has actively played for the current spectator stream so sub_824395E0
// cannot rewind playback backward onto an already-played or skipped chunk when a late duplicate arrives.
class SpectatorPlayTracker {
 public:
  void Reset();
  void ObserveStep(uint32_t state, uint32_t stream_key, uint32_t cur_chunk, uint32_t cur_slot_state);
  bool ShouldDropLateRewind(uint32_t state, uint32_t stream_key, uint32_t cur_chunk, uint32_t cur_slot_state,
                            uint32_t pkt_kind, uint32_t pkt_key, uint32_t pkt_seq) const;

 private:
  bool active_ = false;
  bool has_played_ = false;
  uint32_t stream_key_ = 0;
  uint32_t max_played_ = 0;
};

// 7. Online lobby leave / host-migration stall fixes (sub_8242CCD0, sub_8242D1B0, sub_82447020):
//    - Same-SID ROOM_CLAIM host migration: sub_8242CCD0 compares pkt+29 (new_sid) with *(mgr+32) (old_sid); when equal
//      it replies 0x0D and returns early without calling sub_824480D8 -> sub_824486C8, leaving *(mgr+104) (session_obj+80,
//      cached host in_addr) pointing at the departed old host. Future 0x06 leaves and 0x08 roster ACKs are then sent to
//      the dead old host and silently dropped.
//    - UDP/TCP clean-leave race & unclean disconnects: when 0x06/0x0A/0x0B is lost, server MEMBERS already removed the
//      departed player from the room while DOA4's roster (0x833F81D0) and host-migration wait-list (session_obj+4104)
//      still hold them, blocking reliable lobby-state ACKs (sub_824373B8) for up to 20s and stalling sub_82446588 for 10s.
inline constexpr uint64_t kDepartSeenHostGraceMs = 500u;     // host (or guest observing slot 0 leave) after MEMBERS drop
inline constexpr uint64_t kDepartSeenGuestGraceMs = 1500u;   // guest observing non-host leave (lets host 0x0A arrive first)
inline constexpr uint64_t kDepartUnseenGraceMs = 2000u;      // peer never seen in MEMBERS (lets joiner TCP MEMBERS catch up)

// True when `pkt` is a valid DOA4 0x0C migration probe accepted by retail guest sub_8242CCD0 that takes the
// memcmp(new_sid, old_sid) == 0 early-return path and therefore skips updating *(mgr + 104).
bool ShouldUpdateMigratedHostAddr(std::span<const uint8_t> pkt, uint32_t from_in_addr, uint64_t current_sid_be,
                                  uint32_t is_host, uint32_t in_session, uint32_t substate, uint32_t session_state);

struct DepartureReconcile {
  std::vector<uint64_t> evict_roster;
  std::vector<uint64_t> prune_waitlist;
};

// Reconciles DOA4's local roster (0x833F81D0) and migration 0x0C/0x0D wait-list against authoritative server MEMBERS.
// Pure and deterministic: callers pass steady-clock milliseconds and current snapshots each frame.
class MemberDepartureTracker {
 public:
  void Reset();
  DepartureReconcile Tick(uint64_t now_ms, const std::array<uint8_t, 16>& token,
                          std::span<const uint64_t> server_member_xuids, uint64_t local_xuid, bool is_host,
                          std::span<const uint64_t> roster_xuids, std::span<const uint64_t> waitlist_xuids);

 private:
  struct Pending {
    uint64_t xuid = 0;
    uint64_t first_absent_ms = 0;
    bool was_seen = false;
  };
  bool active_ = false;
  std::array<uint8_t, 16> token_{};
  std::vector<uint64_t> seen_xuids_;
  std::vector<Pending> pending_;
};

// 8. Dual-silence fast peer eviction (sub_82447020 / sub_8242DFE8):
//    Retail DOA4's peer silence timeout (sub_8242DFE8) waits 1200 frames (20s) before the host evicts a peer who
//    rage-quit or froze without a clean 0x06 leave. Requiring BOTH DOA4 game-thread silence (>= 360f / 6s, > 1.5
//    keepalive cycles) AND carrier I/O-thread silence (>= 6000ms with zero DIRECT/RELAY game/probe/answer datagrams)
//    while our own server link is fresh (ServerSilenceMs < 4000ms) evicts dead peers cleanly without false positives
//    on loading-screen hitches (carrier I/O thread keeps answering probes) or local Wi-Fi drops (server PONG stops).
inline constexpr uint32_t kSilentServerFreshMs = 4000u;
inline constexpr uint32_t kSilentHostFrames = 360u;         // 6.0s at 60 Hz (host, or guest observing slot 0)
inline constexpr uint32_t kSilentHostCarrierMs = 6000u;     // 6.0s (24 missed 250ms carrier probes)
inline constexpr uint32_t kSilentGuestOppFrames = 450u;     // 7.5s (guest observing active match opponent)
inline constexpr uint32_t kSilentGuestOppCarrierMs = 7500u;

bool ShouldEvictSilentPeer(bool is_host, bool is_slot0, bool is_match_opponent, uint32_t doa4_silence_frames,
                           std::optional<uint32_t> carrier_silence_ms, std::optional<uint32_t> server_silence_ms);

// 9. Lobby room-keepalive resilience (sub_8242DFE8 / sub_82447020):
//    Retail DOA4 sends its 21-byte type-5 keepalive (0x15) once every 240 frames (4s) with zero retries and evicts
//    a peer when silence_frames (+384) exceeds 1200 frames (20s = 5 lost keepalives). Under ~20% UDP loss, 5 in a
//    row drop even while active kChanGame traffic (0xFFB3, inputs, lobby packets) is flowing continuously.
inline constexpr uint32_t kKeepaliveRefreshFrames = 600u;  // 10.0s (2.5 keepalive intervals, well below 1200f)
inline constexpr uint32_t kKeepaliveGameFreshMs = 4000u;   // recent kChanGame packet proves peer's game loop is alive

bool IsRoomKeepalivePacket(std::span<const uint8_t> d);

// The two messages a join hangs on: the joiner's request (type 0, 43 bytes) and the host's accept (type 1: 0xDA bytes and
// 0x3E per member, the count at +0xD5). The game sends each once and the joiner gives up after 10 s ("Could not join game
// session"), so one lost datagram failed the join. Both carry the sender's system time in the match id field (sub_8242C418):
// two datagrams with equal bytes are copies of one, never two joins. The host's refusal (type 2) carries none and is not one.
bool IsJoinPacket(std::span<const uint8_t> d);
bool ShouldRefreshKeepaliveSilence(uint32_t doa4_silence_frames, std::optional<uint32_t> game_silence_ms);

// 10. Lobby datagrams and rollback. The game handles a lobby datagram (a join, a leave, a member list, room settings)
//     inside the fight tick it came in, and what it writes (the member table 0x833F81D0 with its list version, the room
//     state after it) lies in the memory a rollback rewinds. A rollback to before that tick undid the handling, and the
//     datagram was gone: a player who joined during a fight was missing from the host's list, and the next list went out
//     under a version the others already had. So what the game took in the undone ticks is given to it once more.
//
// Whether an undone datagram is given again. Not: a fight input (type 9: the rollback engine's own), a room keepalive (5)
// and chat (22), whose guest state is put back after the load (rpo_rollback_runtime.cpp), voice (7: played already), and
// the probes (4, 12, 13: a search's, which does nothing while a fight runs; a lost answer is asked for again).
bool ReplaysAfterRollback(std::span<const uint8_t> d);

// The datagrams the game took lately, each under the tick of the frame head before it, and the ones it is owed. The
// savestate of tick T is made at the first frame head of T, so everything taken under T or later is undone by a load of T.
// NOT thread-safe: the caller locks.
class LobbyReplay {
 public:
  struct Datagram {
    uint32_t from = 0;
    Bytes d;
  };
  // A frame head of a fight under rollback (a re-simulated one too): what the game takes from now on belongs to `tick`.
  void Head(uint32_t tick);
  // The savestate of `cut_tick` was loaded: everything taken under it or later is owed again, in the order it came and
  // before what is still owed. The packet types of those that became owed.
  std::vector<uint8_t> Rewind(uint32_t cut_tick);
  // No rollback any more (the fight's end, another match): nothing is noted; what is owed stays owed.
  void Off();
  // The game took this datagram (from the wire or from Next).
  void Took(uint32_t from, std::span<const uint8_t> d);
  // The next one owed.
  std::optional<Datagram> Next();
  void Clear();
  size_t noted() const { return taken_.size(); }

  // How far back a load can reach, with room to spare (the window is 8 ticks, the savestate at most a few before it).
  static constexpr uint32_t kKeepTicks = 128;
  static constexpr size_t kMaxNoted = 256;

 private:
  struct Taken {
    uint32_t tick = 0;
    Datagram g;
  };
  bool on_ = false;
  uint32_t tick_ = 0;
  std::deque<Taken> taken_;
  std::deque<Datagram> owed_;
};

// Whether send-before-wait / frame-top wait applies to this match step: fights always, scope=1 everywhere,
// and low-delay (1..2) select scenes so character/stage select runs at 60 Hz instead of stalling to ~40 Hz.
bool ShouldStepInScope(int scope_cvar, bool fight, uint32_t delay);

// Non-blocking drain of already-arrived inputs sitting in the carrier ring before the match step runs:
// safe in both fight and select scenes whenever cap_ms > 0 and end_armed == 0 (never blocks).
bool ShouldTakeArrived(StepClass cls, const NetmatchView& v, int cap_ms);

}  // namespace doa4::rpo::match
