// F1: manual input delay in DOA ONLINE rooms (real online M1, F1 plan Task 2): the three game hooks. The rules are
// rpo_delay.h's (host-tested); this file only reads and writes the game's words and logs.
//
// Every write is off unless rpo::live::Online() (the DOA ONLINE online start): offline, the proof modes and DOA4
// Online sessions call the game's functions untouched. The game's code each hook point rests on (recon facts of the F1
// plan, numbered as in rpo_delay.h; <file>:<line> are lines of generated/default/dead_or_alive_4_recomp.<file>.cpp):
//
// - sub_82430730, the ready message's send (facts 1, 2, 4, 5). Fact 1: it reads this copy's wish netmatch+14616 (lwz)
//   and the message carries the whole 32-bit word, so a marker (the room host's MARK(N) = kMarkTag | N, or a fighter's
//   FighterMark of N and the wish it replaced, the delay rule) reaches the lead intact. Fact 2:
//   the ready loop calls it before the loop and once per frame in it, and each re-send re-reads +14616, so the marker
//   must be in place at the entry of EVERY call (V2), not once. Fact 4: +14616 carries over into the next match (the
//   match-end clearers do not zero it), so after each call the hook puts the game's value back with RestoreAfter (which
//   keeps a newer value the game wrote during the call). Fact 5: +14616 is read only by this function and the lead's max.
// - sub_824302F8, the match start (facts 3, 4, 5). Fact 3: with r4 == 0 it is the lead's max over its own wish and
//   (netmatch+4) - 1 words from +14584 (unsigned, no clamp) into +14612, skipped when the mode bit 0x830C1B70 &
//   0x80000001 is set; with r4 != 0 it is the joiner's start-message handler, which sets +14612 from the message. The
//   max runs after the ready loop, once per start: three times per match (character select, stage select, fight), the
//   last run's number being the match's; a setting or ping change takes effect at the next run. V3: the hook acts only
//   when r4 == 0 and the mode bit is clear (ModeBitLine otherwise); it works out A (AutoPick below: RoomAutoDelay of
//   its largest ping to the other participants, none when one is missing), PlanLead picks N, and the hook writes N
//   into its own wish and those words, so the game's own max stores N; for kGame (A unknown, a fighter marker in
//   reach of the max) it writes each marker's decoded wish instead. It restores its own wish after the call
//   (fact 4). The words keep what was written until the game clears them (between the starts, and at the match end);
//   their only later reader is the lead's zero test (fact 5). V4: right after the call returns, on
//   both paths, the hook reads +14612 for the log and the menu's "Last match" row (NoteMatchDelay), and logs an ALERT
//   when it is outside the game's 1-10 (V10: a ready message landing between our writes and the max's read).
// - sub_824308A0, the ready message's receive (fact 1; V10): log only, one line per ready phase with its host thread,
//   so pair (a) can show it runs on the ready loop's thread (fact 3a). It never writes.
//
// Never 0: a wish of 0 is never written, except when RestoreAfter puts back the value the game itself held; N is 2-8
// (ManualFrames clamps, RoomAutoDelay is 2-8), a decoded wish 1-10, and a fighter on a wish of 0 sends nothing. Never
// +14612 / +14604: the game's max and its start message write the match delay; these hooks only read +14612.
//
// The build gate (design item 6b): a copy of another build that does not know the markers would see MARK(N) or a
// FighterMark as a huge wish (its max is unsigned, no clamp: fact 3) and play at that delay, and a match-wait build
// without the delay rule drops a FighterMark at its guard (rpo_match.h LegalReady), so the match never starts. The room
// search hides rooms of other builds, so two copies in one DOA ONLINE room run the same build.
//
// Logs: "[doa4][F1] ..." lines through REXLOG_INFO into game.log (V8), each ending " thread=<id>" (the C++ runtime's
// thread id, the OS id on Windows), at most 64 per process (a 3-match pair writes about 12); ALERT lines are outside
// that cap. Threads: guest threads; the flags and counters are atomics.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>

#include "../doa4_costume_moves_hooks.h"
#include "../doa4_sdk.h"
#include "../doa4_unlocked_fps.h"

#include "../net/np_rules.h"  // RoomAutoDelay / RollbackDelayFromPing (the delay rule's A)
#include "rp_hash.h"
#include "rp_net.h"
#include "rpo_addr.h"   // NumberOfXuid
#include "rpo_delay.h"
#include "rpo_live.h"
#include "rpo_match.h"  // kNmIds, kNmMaxIds: the netmatch ids

REX_EXTERN(__imp__sub_82430730);  // the ready message's send (recomp.11.cpp:20899), r3 = its object
REX_EXTERN(__imp__sub_824302F8);  // the lead's max (r4 == 0) / the joiner's start handler (r4 != 0) (recomp.11.cpp:20307)
REX_EXTERN(__imp__sub_824308A0);  // the ready message's receive (recomp.11.cpp:21102)

namespace {
namespace delay = doa4::rpo::delay;
namespace net = doa4::rp::net;

constexpr uint32_t kNetmatch = doa4::rp::hash::kNetmatch;
constexpr int kLineCap = 64;

std::atomic<int> g_lines{0};             // F1 lines logged under the cap
std::atomic<bool> g_ready_logged{false};  // a ReadyLine was logged in this ready phase
std::atomic<int> g_ready_key{-1};         // (host, manual) of the last ReadyLine
std::atomic<bool> g_receive_logged{false};  // the receive line was logged in this ready phase

uint32_t Load(uint8_t* base, uint32_t address) { return rex::memory::load_and_swap<uint32_t>(base + address); }
void Store(uint8_t* base, uint32_t address, uint32_t value) {
  rex::memory::store_and_swap<uint32_t>(base + address, value);
}

// This thread's id as the C++ runtime prints it (rp_hash.cpp ThreadNumber).
const std::string& ThreadText() {
  thread_local const std::string text = [] {
    std::ostringstream out;
    out << std::this_thread::get_id();
    return out.str();
  }();
  return text;
}

void Log(const std::string& line) {
  if (g_lines.fetch_add(1, std::memory_order_relaxed) >= kLineCap) return;
  REXLOG_INFO("{}", line + " thread=" + ThreadText());
}
// ALERT lines: every time, outside the cap.
void LogAlways(const std::string& line) { REXLOG_INFO("{}", line + " thread=" + ThreadText()); }

// The setting, read at every call (no latch: Review Focus 1).
std::optional<int> Manual() {
  return delay::ManualFrames(rex::cvar::Query<bool>("netplay_delay_auto"), rex::cvar::Query<int32_t>("netplay_delay"));
}

// This copy is the room's host: the member count is 1-16 and entry 0's id is this process's XUID.
bool RoomHostIsMe(uint8_t* base) {
  const uint32_t count = Load(base, net::kMemberCountAt);
  if (count < 1 || count > net::kMaxMembers) return false;
  const uint64_t id = rex::memory::load_and_swap<uint64_t>(base + net::kMemberTable + net::kIdAt);
  return id == doa4::rpo::live::Xuid();
}

// A, the Auto pick of the delay rule (rulings DR-T1e, DR-T1l): RoomAutoDelay of delay::LargestPing over the four
// netmatch id slots (ids[i] at +24 + 8*i; ids[0] is the lead, this copy: recon R1), which bounds them by the participant
// count and gives no value for an id of 0 (the reset zeroes the ids but not the count), an id that is no player's xuid,
// or a player with no ping in RoomPings (none until 3 answers, and again for about 3 s after a path change). RoomPings
// is fetched lazily on ping_of's first call, so at most once per call and not at all when the ids give no A; it takes
// the rooms mutex, then the seam's, then the carrier's, each released before the next, and nothing on the lead path
// holds one of them (recon R5).
std::optional<int> AutoPick(uint8_t* base, uint32_t participants) {
  uint64_t ids[doa4::rpo::match::kNmMaxIds] = {};
  for (uint32_t i = 0; i < doa4::rpo::match::kNmMaxIds; ++i)
    ids[i] = rex::memory::load_and_swap<uint64_t>(base + kNetmatch + doa4::rpo::match::kNmIds + 8 * i);
  std::optional<std::vector<doa4::rpo::live::RoomPing>> pings;
  const auto ping_of = [&pings](uint32_t number) -> std::optional<uint32_t> {
    if (!pings) pings = doa4::rpo::live::RoomPings();
    const auto it = std::find_if(pings->begin(), pings->end(),
                                 [number](const doa4::rpo::live::RoomPing& p) { return p.number == number; });
    if (it == pings->end()) return std::nullopt;
    return it->delay_ms ? it->delay_ms : it->ms;
  };
  const auto median_ping_of = [&pings](uint32_t number) -> std::optional<uint32_t> {
    if (!pings) pings = doa4::rpo::live::RoomPings();
    const auto it = std::find_if(pings->begin(), pings->end(),
                                 [number](const doa4::rpo::live::RoomPing& p) { return p.number == number; });
    if (it == pings->end()) return std::nullopt;
    return it->ms ? it->ms : it->delay_ms;
  };
  const std::optional<uint32_t> largest =
      delay::LargestPing(participants, std::span<const uint64_t>(ids), doa4::rpo::NumberOfXuid, ping_of);
  if (!largest) return std::nullopt;
  const std::optional<uint32_t> largest_median =
      delay::LargestPing(participants, std::span<const uint64_t>(ids), doa4::rpo::NumberOfXuid, median_ping_of);
  const bool fight_scene = base[doa4::unlocked_fps::kSceneStateAddr] == doa4::unlocked_fps::kSceneFight;
  bool all_rollback = doa4::rpo::live::LocalRollbackWindow() > 0u;
  if (all_rollback && fight_scene) {
    const uint32_t n = std::min<uint32_t>(participants, doa4::rpo::match::kNmMaxIds);
    for (uint32_t i = 1; i < n; ++i) {
      const std::optional<uint32_t> num = doa4::rpo::NumberOfXuid(ids[i]);
      if (!num || doa4::rpo::live::PeerRollbackWindow(*num) == 0u) {
        all_rollback = false;
        break;
      }
    }
  }
  const int room_auto = doa4::np::rules::RoomAutoDelay(static_cast<int>(*largest));
  const int rb_auto = doa4::np::rules::RollbackDelayFromPing(static_cast<int>(largest_median.value_or(*largest)),
                                                             static_cast<int>(*largest));
  return delay::PickAutoDelay(fight_scene, all_rollback, room_auto, rb_auto);
}

// A new ready phase starts after each sub_824302F8 return.
void EndReadyPhase() {
  g_ready_logged.store(false, std::memory_order_relaxed);
  g_receive_logged.store(false, std::memory_order_relaxed);
}
}  // namespace

// The ready message's send (V2): a copy on Manual puts its marker in its wish for the call (the room host MARK(N), a
// fighter FighterMark(N, the game's wish); a wish of 0 is left alone), then restores it.
REX_HOOK_RAW(sub_82430730) {
  if (!doa4::rpo::live::Online()) {
    __imp__sub_82430730(ctx, base);
    return;
  }
  const std::optional<int> manual = Manual();
  const bool host = RoomHostIsMe(base);
  const uint32_t saved = Load(base, kNetmatch + delay::kWishAt);
  const std::optional<uint32_t> sent = delay::ReadyWish(true, host, manual, saved);
  if (sent) Store(base, kNetmatch + delay::kWishAt, *sent);
  const int key = (host ? 16 : 0) + manual.value_or(0);
  const bool first = !g_ready_logged.exchange(true, std::memory_order_relaxed);
  if (g_ready_key.exchange(key, std::memory_order_relaxed) != key || first)
    Log(delay::ReadyLine(host, manual, saved, sent));
  __imp__sub_82430730(ctx, base);
  const uint32_t resend = Load(base, delay::kReadyResendAt);
  const uint32_t clamped = delay::ClampReadyResend(resend);
  if (clamped != resend) Store(base, delay::kReadyResendAt, clamped);
  if (sent) {
    const uint32_t now = Load(base, kNetmatch + delay::kWishAt);
    Store(base, kNetmatch + delay::kWishAt, delay::RestoreAfter(saved, *sent, now));
  }
}

// The lead's max (r4 == 0) and the joiner's start handler (r4 != 0) (V3, V4, V10).
REX_HOOK_RAW(sub_824302F8) {
  doa4::costume_moves::OnlineMatchStarts();
  if (!doa4::rpo::live::Online()) {
    __imp__sub_824302F8(ctx, base);
    return;
  }
  const bool lead = ctx.r4.u32 == 0;
  if (lead && (Load(base, delay::kModeWord) & delay::kModeMask) != 0) {
    // fact 3: the mode bit skips the lead's max; read on the lead path only
    Log(delay::ModeBitLine());
    __imp__sub_824302F8(ctx, base);
    EndReadyPhase();
    return;
  }
  if (lead) {
    const uint32_t participants = Load(base, kNetmatch + delay::kCountAt);
    // A first (ruling DR-T1m), then F1's order: manual, host, own, then the words. RoomPings' locks and Manual()'s
    // cvar registry lock are taken before own is read, so from that read to the writes below only loads and PlanLead
    // run: F1's window (a ready message landing in it is V10's case).
    const std::optional<int> auto_pick = AutoPick(base, participants);
    const uint32_t n = delay::WordCount(participants);
    delay::LeadIn in;
    in.online = true;
    in.manual = Manual();
    in.room_host_me = RoomHostIsMe(base);
    in.own = Load(base, kNetmatch + delay::kWishAt);
    uint32_t words[delay::kMaxWords] = {};
    for (uint32_t i = 0; i < n; ++i) words[i] = Load(base, kNetmatch + delay::kWordsAt + 4 * i);
    in.words = std::span<const uint32_t>(words, n);
    in.auto_pick = auto_pick;
    const delay::LeadPlan plan = delay::PlanLead(in);
    // What this hook puts in its own wish: N, or for kGame the decoded wish (equal to `own` when own holds no fighter
    // marker: then nothing is written and nothing restored).
    uint32_t written = in.own;
    if (plan.frames) {
      written = uint32_t(*plan.frames);
      Store(base, kNetmatch + delay::kWishAt, written);
      for (uint32_t i = 0; i < n; ++i) Store(base, kNetmatch + delay::kWordsAt + 4 * i, written);
    } else if (plan.source == delay::Source::kGame) {
      // A unknown and a fighter marker within the max's reach: the game's own max over the wishes the markers
      // replaced (DV3); a fighter marker never reaches the unsigned max.
      written = delay::DecodeWord(in.own);
      if (written != in.own) Store(base, kNetmatch + delay::kWishAt, written);
      for (uint32_t i = 0; i < n; ++i) {
        const uint32_t decoded = delay::DecodeWord(words[i]);
        if (decoded != words[i]) Store(base, kNetmatch + delay::kWordsAt + 4 * i, decoded);
      }
    }
    Log(delay::LeadLine(in, plan));
    __imp__sub_824302F8(ctx, base);
    if (written != in.own) {
      const uint32_t now = Load(base, kNetmatch + delay::kWishAt);
      Store(base, kNetmatch + delay::kWishAt, delay::RestoreAfter(in.own, written, now));
    }
  } else {
    __imp__sub_824302F8(ctx, base);
    // Original game bug in sub_824302F8 (recomp.11.cpp:20653): the joiner path resets consumed (+56 = 0) but leaves
    // written (+60) dirty from the previous match. On Match 2+ (stage select, fight), written increments 1 -> 2 != 1,
    // skipping the initial send for frame 0 + delay; at delay == 1 that deadlocks both peers at tick 0, and at
    // delay >= 2 it forces an avoidable startup resend stall.
    Store(base, kNetmatch + 60, 0);
  }
  const uint32_t match_delay = Load(base, kNetmatch + delay::kDelayAt);
  if (delay::DelayInRange(match_delay)) {
    delay::NoteMatchDelay(match_delay);
  } else {
    LogAlways(delay::AlertLine(match_delay));
  }
  Log(delay::StartLine(lead, match_delay));
  EndReadyPhase();
}

// The ready message's receive (V10): log only.
REX_HOOK_RAW(sub_824308A0) {
  if (doa4::rpo::live::Online() && !g_receive_logged.exchange(true, std::memory_order_relaxed))
    Log("[doa4][F1] receive:");
  __imp__sub_824308A0(ctx, base);
}
