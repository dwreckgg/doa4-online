// Host test for the F1 input delay rules (src/retail/rpo_delay.h; F1 plan Task 1: manual input delay in DOA ONLINE
// rooms). Built and run by run_rpo_delay_test.bat. Pure: no file, no socket, no thread.
//
// The groups are the plan's Step 1 list, each row a CHECK, with fixtures on which the likeliest wrong version differs:
// - MarkRoundTrip / UnmarkRefuses: a marker is kMarkTag | N for N in 2-8 (Task 5c: the user's 2-8, 2026-11-30); a
//   received kMarkTag | 1 (an older F1 build, ruling R5c-5) unmarks as 2; every game wish (0-10), another tag, the tag
//   with low half 0, 9 or 0xFFFF and a value with only the low bits of the tag are refused (the other-tag and no-tag rows
//   carry a low half of 2, inside the range, so the tag is their one reason);
// - ManualFramesClamps (Review Focus 2): a hand-edited netplay_delay of 1, 0, -5, 9 or 99 is clamped to 2-8 (a saved 1
//   plays as 2); 2 and 8 stand;
// - ReadyWishOnlyHostManualOnline: all 8 combinations; online + room host + manual writes Mark, online + non-host +
//   manual the fighter's marker (the delay rule), the rest nothing;
// - WordCountClamps (Review Focus 3): min(count-1, 3), 0 for 0 or 1, 0xFFFFFFFF does not wrap;
// - PlanLeadRules: rows (a)-(h) of the plan, plus (i) a non-host's own setting is ignored and (j) the own marker comes
//   before a marked word (the branch order, which rows (a)-(h) leave open); (h) puts the mark in the LAST word of each
//   length, so a loop that stops one word early is seen; (l) a word kMarkTag | 1 plays as 2 (R5c-5);
// - NeverZero, Constants, Alert, RestoreAfterKeepsNewerValue (Review Focus 4), Texts, Lines (controller ruling R-P1's
//   ten strings, byte-equal), LastMatchStore (read before any note: the production initial value).
// The delay rule (release design item 7, delay-rule plan Task 1):
// - FighterMarkRoundTrip / FighterMarkRefuses / DecodeWordRows: the fighter's marker kFighterTag | wish << 8 | frames
//   (frames 2-8, the wish clamped to 1-10), pinned by literals as well as by the round trip, both edges of each range;
// - ReadyWishFighter: a non-host on Manual sends FighterMark of the wish it replaces, nothing for a wish of 0;
// - LargestPingRows: the ping A is picked for, from the netmatch ids (every exit of the hook's AutoPick, fix round 1);
// - PlanLeadDelayRule: the decision order (F1 first, then the fighters' Manual numbers below A, then A, then the
//   game's own max when A is unknown and a fighter marker would reach it), each row asserting the source.

#include "../../src/retail/rpo_delay.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      std::fflush(stdout);                                        \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

namespace dl = doa4::rpo::delay;
using dl::Source;

// Every ReadyWish value and every PlanLead.frames produced by the groups below (NeverZero reads them).
static std::vector<uint32_t> g_wishes;
static std::vector<std::optional<int>> g_plan_frames;

static std::optional<uint32_t> Wish(bool online, bool room_host, std::optional<int> manual, uint32_t wish = 4) {
  std::optional<uint32_t> v = dl::ReadyWish(online, room_host, manual, wish);
  if (v) g_wishes.push_back(*v);
  return v;
}

// The lead's inputs; auto_pick (A) no value unless given.
static dl::LeadIn In(bool online, bool room_host_me, std::optional<int> manual, uint32_t own,
                     std::span<const uint32_t> words, std::optional<int> auto_pick = std::nullopt) {
  dl::LeadIn in;
  in.online = online;
  in.room_host_me = room_host_me;
  in.manual = manual;
  in.own = own;
  in.words = words;
  in.auto_pick = auto_pick;
  return in;
}

static dl::LeadPlan Plan(const dl::LeadIn& in) {
  dl::LeadPlan p = dl::PlanLead(in);
  g_plan_frames.push_back(p.frames);
  return p;
}
static dl::LeadPlan Plan(bool online, bool room_host, std::optional<int> manual, uint32_t own,
                         std::span<const uint32_t> words, std::optional<int> auto_pick = std::nullopt) {
  return Plan(In(online, room_host, manual, own, words, auto_pick));
}

// ---- LastMatchStore: first, so the production initial value is read (no note has run) ----
static void LastMatchStore() {
  CHECK(!dl::LastMatchDelay().has_value());
  dl::NoteMatchDelay(0);
  CHECK(dl::LastMatchDelay() == std::optional<uint32_t>(0));
  dl::NoteMatchDelay(5);
  CHECK(dl::LastMatchDelay() == std::optional<uint32_t>(5));
  dl::NoteMatchDelay(2);
  CHECK(dl::LastMatchDelay() == std::optional<uint32_t>(2));
}

static void MarkRoundTrip() {
  for (int n = 1; n <= 8; ++n) {
    CHECK(dl::Unmark(dl::Mark(n)) == std::optional<int>(n));
    CHECK(dl::Mark(n) != 0);
    CHECK(dl::Mark(n) > 10);
  }
}

static void UnmarkRefuses() {
  for (uint32_t v = 0; v <= 10; ++v) CHECK(!dl::Unmark(v).has_value());  // every game wish, the reset's 3, the game's 0
  CHECK(!dl::Unmark(0xFFFFFFFFu).has_value());
  CHECK(!dl::Unmark(dl::kMarkTag).has_value());            // low half 0
  CHECK(dl::Unmark(dl::kMarkTag | 1u) == std::optional<int>(1));  // delay 1 is legal (1-8)
  CHECK(!dl::Unmark(dl::kMarkTag | 9u).has_value());       // low half 9
  CHECK(!dl::Unmark(dl::kMarkTag | 0xFFFFu).has_value());  // low half 0xFFFF
  CHECK(!dl::Unmark(0x46320002u).has_value());             // another tag (low half 2: in range)
  CHECK(!dl::Unmark(0x00010002u).has_value());             // no tag (low half 2: in range)
}

static void ManualFramesClamps() {
  CHECK(!dl::ManualFrames(true, 4).has_value());
  CHECK(dl::ManualFrames(false, 4) == std::optional<int>(4));
  CHECK(dl::ManualFrames(false, 1) == std::optional<int>(1));  // delay 1 is now legal (1-8)
  CHECK(dl::ManualFrames(false, 2) == std::optional<int>(2));
  CHECK(dl::ManualFrames(false, 8) == std::optional<int>(8));
  CHECK(dl::ManualFrames(false, 0) == std::optional<int>(1));
  CHECK(dl::ManualFrames(false, -5) == std::optional<int>(1));
  CHECK(dl::ManualFrames(false, 9) == std::optional<int>(8));
  CHECK(dl::ManualFrames(false, 99) == std::optional<int>(8));
}

static void ReadyWishOnlyHostManualOnline() {
  for (int online = 0; online <= 1; ++online) {
    for (int host = 0; host <= 1; ++host) {
      for (int manual = 0; manual <= 1; ++manual) {
        std::optional<int> m = manual ? std::optional<int>(3) : std::nullopt;
        std::optional<uint32_t> v = Wish(online != 0, host != 0, m, 4);
        if (online && host && manual) {
          CHECK(v == std::optional<uint32_t>(dl::Mark(3)));
        } else if (online && manual) {  // a non-host on Manual (delay rule): the fighter's marker of its wish 4
          CHECK(v == std::optional<uint32_t>(0x46320403u));
        } else {
          CHECK(!v.has_value());
        }
      }
    }
  }
}

// The delay rule's ReadyWish rows: the wish it replaces rides in the fighter's marker; a wish of 0 ("not ready") is left
// alone; the room host's Mark ignores the wish (0 included).
static void ReadyWishFighter() {
  CHECK(Wish(true, false, 3, 4) == std::optional<uint32_t>(dl::FighterMark(3, 4)));
  CHECK(Wish(true, false, 3, 4) == std::optional<uint32_t>(0x46320403u));
  CHECK(Wish(true, false, 8, 10) == std::optional<uint32_t>(0x46320A08u));
  CHECK(Wish(true, false, 2, 1) == std::optional<uint32_t>(0x46320102u));
  CHECK(!Wish(true, false, 3, 0).has_value());
  CHECK(Wish(true, true, 3, 4) == std::optional<uint32_t>(dl::Mark(3)));
  CHECK(Wish(true, true, 3, 0) == std::optional<uint32_t>(dl::Mark(3)));
  CHECK(!Wish(true, false, std::nullopt, 4).has_value());
  CHECK(!Wish(true, true, std::nullopt, 4).has_value());
  CHECK(!Wish(false, false, 3, 4).has_value());
  CHECK(!Wish(false, true, 3, 4).has_value());
}

static void FighterMarkRoundTrip() {
  for (int frames = 2; frames <= 8; ++frames) {
    for (uint32_t wish = 1; wish <= 10; ++wish) {
      const uint32_t m = dl::FighterMark(frames, wish);
      CHECK(m == (0x46320000u | (wish << 8) | static_cast<uint32_t>(frames)));
      CHECK(dl::UnmarkFighter(m) == std::optional<dl::FighterMarked>(dl::FighterMarked{frames, wish}));
      CHECK(m != 0);
      CHECK(!dl::Unmark(m).has_value());  // never an F1 marker
      CHECK(dl::IsFighterTagged(m));
    }
  }
  CHECK(dl::kFighterTag == 0x46320000u);  // "F2" in the high half
  CHECK(dl::FighterMark(3, 4) == 0x46320403u);
  // the wish clamped to 1-10, both edges
  CHECK(dl::UnmarkFighter(dl::FighterMark(4, 0)) == std::optional<dl::FighterMarked>(dl::FighterMarked{4, 1}));
  CHECK(dl::UnmarkFighter(dl::FighterMark(4, 1)) == std::optional<dl::FighterMarked>(dl::FighterMarked{4, 1}));
  CHECK(dl::UnmarkFighter(dl::FighterMark(4, 10)) == std::optional<dl::FighterMarked>(dl::FighterMarked{4, 10}));
  CHECK(dl::UnmarkFighter(dl::FighterMark(4, 11)) == std::optional<dl::FighterMarked>(dl::FighterMarked{4, 10}));
  CHECK(dl::UnmarkFighter(dl::FighterMark(4, 99)) == std::optional<dl::FighterMarked>(dl::FighterMarked{4, 10}));
  CHECK(dl::FighterMark(4, 0) == 0x46320104u);
  CHECK(dl::FighterMark(4, 99) == 0x46320A04u);
  CHECK(dl::FighterMark(4, 0xFFFFFFFFu) == 0x46320A04u);
}

static void FighterMarkRefuses() {
  CHECK(!dl::UnmarkFighter(0x46320000u).has_value());  // wish 0, frames 0
  CHECK(!dl::UnmarkFighter(0x46320002u).has_value());  // wish 0
  CHECK(!dl::UnmarkFighter(0x46320100u).has_value());  // frames 0
  CHECK(dl::UnmarkFighter(0x46320101u) == std::optional<dl::FighterMarked>(dl::FighterMarked{1, 1}));  // frames 1 legal
  CHECK(!dl::UnmarkFighter(0x46320109u).has_value());  // frames 9
  CHECK(!dl::UnmarkFighter(0x46320B02u).has_value());  // wish 11
  CHECK(!dl::UnmarkFighter(0x46330102u).has_value());  // another tag, both fields legal
  CHECK(!dl::UnmarkFighter(0x46310102u).has_value());  // the F1 tag, both fields legal
  CHECK(!dl::UnmarkFighter(0x4632FFFFu).has_value());
  CHECK(!dl::UnmarkFighter(dl::Mark(3)).has_value());
  for (uint32_t v = 0; v <= 10; ++v) CHECK(!dl::UnmarkFighter(v).has_value());  // every game wish
  CHECK(dl::UnmarkFighter(0x46320102u) == std::optional<dl::FighterMarked>(dl::FighterMarked{2, 1}));
  CHECK(dl::UnmarkFighter(0x46320A08u) == std::optional<dl::FighterMarked>(dl::FighterMarked{8, 10}));
  // IsFighterTagged: the high half alone, legal or not
  CHECK(dl::IsFighterTagged(0x46320000u));
  CHECK(dl::IsFighterTagged(0x46320109u));
  CHECK(dl::IsFighterTagged(0x4632FFFFu));
  CHECK(!dl::IsFighterTagged(0x46310102u));
  CHECK(!dl::IsFighterTagged(0x46330102u));
  CHECK(!dl::IsFighterTagged(4));
  CHECK(!dl::IsFighterTagged(0x00000102u));
}

static void DecodeWordRows() {
  CHECK(dl::DecodeWord(dl::FighterMark(3, 6)) == 6);
  CHECK(dl::DecodeWord(0x46320603u) == 6);
  CHECK(dl::DecodeWord(0x46320A08u) == 10);
  CHECK(dl::DecodeWord(0x46320109u) == 10);  // tagged, not legal: the game's highest wish
  CHECK(dl::DecodeWord(0x4632FFFFu) == 10);
  CHECK(dl::DecodeWord(4) == 4);
  CHECK(dl::DecodeWord(0) == 0);
  CHECK(dl::DecodeWord(dl::Mark(3)) == dl::Mark(3));  // an F1 marker passes unchanged (DR-T1d)
  CHECK(dl::DecodeWord(0x46330102u) == 0x46330102u);
}

// LargestPing (ruling DR-T1l): table fakes for NumberOfXuid and the RoomPings lookup, each counting its calls. A
// number missing from `pings` has no entry; an entry holding no value has no ms. Expected values from the ruling's rows.
struct PingFakes {
  std::map<uint64_t, uint32_t> numbers;
  std::map<uint32_t, std::optional<uint32_t>> pings;
  int number_calls = 0, ping_calls = 0;
  std::function<std::optional<uint32_t>(uint64_t)> NumberOf() {
    return [this](uint64_t id) -> std::optional<uint32_t> {
      ++number_calls;
      const auto it = numbers.find(id);
      if (it == numbers.end()) return std::nullopt;
      return it->second;
    };
  }
  std::function<std::optional<uint32_t>(uint32_t)> PingOf() {
    return [this](uint32_t number) -> std::optional<uint32_t> {
      ++ping_calls;
      const auto it = pings.find(number);
      if (it == pings.end()) return std::nullopt;
      return it->second;
    };
  }
  std::optional<uint32_t> Largest(uint32_t participants, std::span<const uint64_t> ids) {
    return dl::LargestPing(participants, ids, NumberOf(), PingOf());
  }
};

static void LargestPingRows() {
  static constexpr uint64_t kL = 0x0009000000000001ull, kX = 0x0009000000000007ull, kY = 0x0009000000000009ull,
                     kZ = 0x000900000000000Bull, kU = 0x0009000000000063ull;
  // id 0 is given a number and a ping here, so only the id-0 rule can refuse it
  const auto table = [] {
    PingFakes f;
    f.numbers = {{kL, 1}, {kX, 7}, {kY, 9}, {kZ, 11}, {0, 13}};
    f.pings = {{1, 5u}, {7, 116u}, {9, 300u}, {11, 250u}, {13, 400u}};
    return f;
  };
  {  // participants 0 and 1: no other participant
    std::array<uint64_t, 4> ids = {kL, kX, kY, kZ};
    PingFakes f0 = table();
    CHECK(!f0.Largest(0, ids).has_value() && f0.number_calls == 0 && f0.ping_calls == 0);
    PingFakes f1 = table();
    CHECK(!f1.Largest(1, ids).has_value() && f1.number_calls == 0 && f1.ping_calls == 0);
  }
  {  // participants 2: X only (NOT 300: Y and Z lie past the participants)
    std::array<uint64_t, 4> ids = {kL, kX, kY, kZ};
    PingFakes f = table();
    CHECK(f.Largest(2, ids) == std::optional<uint32_t>(116u) && f.number_calls == 1 && f.ping_calls == 1);
  }
  {  // participants 5 with four ids: ids[1..3] only, the lead's own id never looked up
    std::array<uint64_t, 4> ids = {kL, kX, kY, kZ};
    PingFakes f = table();
    CHECK(f.Largest(5, ids) == std::optional<uint32_t>(300u) && f.number_calls == 3 && f.ping_calls == 3);
  }
  {  // id 0 at the LAST index (participants 4): none, number_of never asked about 0, ping_of never called
    std::array<uint64_t, 4> ids = {kL, kX, kY, 0};
    PingFakes f = table();
    CHECK(!f.Largest(4, ids).has_value() && f.number_calls == 2 && f.ping_calls == 0);
  }
  {  // no number for one id: none, ping_of never called
    std::array<uint64_t, 4> ids = {kL, kX, kU, kZ};
    PingFakes f = table();
    CHECK(!f.Largest(4, ids).has_value() && f.ping_calls == 0);
  }
  {  // no ping entry for one number: none
    std::array<uint64_t, 4> ids = {kL, kX, kY, kZ};
    PingFakes f = table();
    f.pings.erase(9);
    CHECK(!f.Largest(4, ids).has_value());
  }
  {  // an entry with no ms: none
    std::array<uint64_t, 4> ids = {kL, kX, kY, kZ};
    PingFakes f = table();
    f.pings[11] = std::nullopt;
    CHECK(!f.Largest(4, ids).has_value());
  }
  {  // ms 0 for all: 0, a value
    std::array<uint64_t, 4> ids = {kL, kX, kY, kZ};
    PingFakes f = table();
    f.pings = {{7, 0u}, {9, 0u}, {11, 0u}};
    CHECK(f.Largest(4, ids) == std::optional<uint32_t>(0u));
  }
  {  // the largest in the middle: 40, 200, 90 -> 200 (NOT 40: the first; NOT 90: the last)
    std::array<uint64_t, 4> ids = {kL, kX, kY, kZ};
    PingFakes f = table();
    f.pings = {{7, 40u}, {9, 200u}, {11, 90u}};
    CHECK(f.Largest(4, ids) == std::optional<uint32_t>(200u));
  }
  {  // the largest last: 40, 90, 200 -> 200
    std::array<uint64_t, 4> ids = {kL, kX, kY, kZ};
    PingFakes f = table();
    f.pings = {{7, 40u}, {9, 90u}, {11, 200u}};
    CHECK(f.Largest(4, ids) == std::optional<uint32_t>(200u));
  }
}

static void WordCountClamps() {
  CHECK(dl::WordCount(0) == 0);
  CHECK(dl::WordCount(1) == 0);
  CHECK(dl::WordCount(2) == 1);
  CHECK(dl::WordCount(3) == 2);
  CHECK(dl::WordCount(4) == 3);
  CHECK(dl::WordCount(5) == 3);
  CHECK(dl::WordCount(0xFFFFFFFFu) == 3);
}

static void PlanLeadRules() {
  {  // (a) offline: nothing read, marked 0
    std::array<uint32_t, 1> w = {dl::Mark(5)};
    dl::LeadPlan p = Plan(false, false, std::nullopt, 4, w);
    CHECK(!p.frames.has_value() && p.source == Source::kNone && p.marked == 0);
  }
  {  // (b) host-self manual 2
    std::array<uint32_t, 1> w = {dl::Mark(5)};
    dl::LeadPlan p = Plan(true, true, 2, 4, w);
    CHECK(p.frames == std::optional<int>(2) && p.source == Source::kHostSelf && p.marked == 1);
  }
  {  // (c) non-host auto, mark in the middle word
    std::array<uint32_t, 3> w = {5, dl::Mark(3), 4};
    dl::LeadPlan p = Plan(true, false, std::nullopt, 4, w);
    CHECK(p.frames == std::optional<int>(3) && p.source == Source::kWord && p.word == 2 && p.marked == 1);
  }
  {  // (d) none marked
    std::array<uint32_t, 3> w = {4, 6, 2};
    dl::LeadPlan p = Plan(true, false, std::nullopt, 4, w);
    CHECK(!p.frames.has_value() && p.source == Source::kNone && p.marked == 0);
  }
  {  // (e) two marked: the first wins, both counted
    std::array<uint32_t, 2> w = {dl::Mark(3), dl::Mark(6)};
    dl::LeadPlan p = Plan(true, false, std::nullopt, 4, w);
    CHECK(p.frames == std::optional<int>(3) && p.source == Source::kWord && p.word == 1 && p.marked == 2);
  }
  {  // (f) non-host, own marker, no words
    dl::LeadPlan p = Plan(true, false, std::nullopt, dl::Mark(4), {});
    CHECK(p.frames == std::optional<int>(4) && p.source == Source::kOwnMarker && p.marked == 1);
  }
  {  // (g) host on Auto: a mark is honoured whoever sent it (Review Focus 5)
    std::array<uint32_t, 1> w = {dl::Mark(7)};
    dl::LeadPlan p = Plan(true, true, std::nullopt, 4, w);
    CHECK(p.frames == std::optional<int>(7) && p.source == Source::kWord && p.word == 1 && p.marked == 1);
  }
  {  // (h) words of length 0..3 all accepted; the mark in the LAST word of each length
    dl::LeadPlan p0 = Plan(true, false, std::nullopt, 4, {});
    CHECK(!p0.frames.has_value() && p0.source == Source::kNone && p0.marked == 0);
    std::array<uint32_t, 1> w1 = {dl::Mark(2)};
    dl::LeadPlan p1 = Plan(true, false, std::nullopt, 4, w1);
    CHECK(p1.frames == std::optional<int>(2) && p1.source == Source::kWord && p1.word == 1 && p1.marked == 1);
    std::array<uint32_t, 2> w2 = {4, dl::Mark(5)};
    dl::LeadPlan p2 = Plan(true, false, std::nullopt, 4, w2);
    CHECK(p2.frames == std::optional<int>(5) && p2.source == Source::kWord && p2.word == 2 && p2.marked == 1);
    std::array<uint32_t, 3> w3 = {4, 6, dl::Mark(8)};
    dl::LeadPlan p3 = Plan(true, false, std::nullopt, 4, w3);
    CHECK(p3.frames == std::optional<int>(8) && p3.source == Source::kWord && p3.word == 3 && p3.marked == 1);
  }
  {  // (i) a non-host's own manual setting is ignored (host-self needs room_host AND manual)
    std::array<uint32_t, 1> w = {dl::Mark(5)};
    dl::LeadPlan p = Plan(true, false, 2, 4, w);
    CHECK(p.frames == std::optional<int>(5) && p.source == Source::kWord && p.word == 1 && p.marked == 1);
  }
  {  // (j) the own marker comes before a marked word; both counted
    std::array<uint32_t, 1> w = {dl::Mark(6)};
    dl::LeadPlan p = Plan(true, false, std::nullopt, dl::Mark(4), w);
    CHECK(p.frames == std::optional<int>(4) && p.source == Source::kOwnMarker && p.marked == 2);
  }
  {  // (k) the room host's own Manual setting comes before a marker in its own wish (review round 1)
    dl::LeadPlan p = Plan(true, true, 2, dl::Mark(5), {});
    CHECK(p.frames == std::optional<int>(2) && p.source == Source::kHostSelf && p.marked == 1);
  }
  {  // (l) a word holding kMarkTag | 1 plays as 1 (manual range 1-8)
    std::array<uint32_t, 1> w = {dl::kMarkTag | 1u};
    dl::LeadPlan p = Plan(true, false, std::nullopt, 4, w);
    CHECK(p.frames == std::optional<int>(1) && p.source == Source::kWord && p.word == 1 && p.marked == 1);
  }
}

// The delay rule (release design item 7). Values from the brief's table, never from the code; FighterMark values are
// written as literals (kFighterTag | wish << 8 | frames) so a layout slip in FighterMark cannot move the fixture with it.
// Every row asserts the source as well as the frames.
static void PlanLeadDelayRule() {
  constexpr uint32_t fm3w4 = 0x46320403u, fm4w7 = 0x46320704u, fm3w7 = 0x46320703u, fm3w6 = 0x46320603u;
  {  // the room host (not me) on Auto sends a plain wish 4; me on Auto; A 5 -> A
    std::array<uint32_t, 1> w = {4};
    dl::LeadPlan p = Plan(true, false, std::nullopt, 4, w, 5);
    CHECK(p.frames == std::optional<int>(5) && p.source == Source::kAuto && p.word == 0 && p.marked == 0);
  }
  {  // a fighter on Manual 3, me on Auto: not every fighter Manual -> A
    std::array<uint32_t, 1> w = {fm3w4};
    dl::LeadPlan p = Plan(true, false, std::nullopt, 4, w, 5);
    CHECK(p.frames == std::optional<int>(5) && p.source == Source::kAuto && p.word == 0 && p.marked == 1);
  }
  {  // me on Manual 3, the other a plain word (Auto) -> A
    std::array<uint32_t, 1> w = {4};
    dl::LeadPlan p = Plan(true, false, 3, 4, w, 5);
    CHECK(p.frames == std::optional<int>(5) && p.source == Source::kAuto && p.marked == 0);
  }
  {  // me 3, the other Manual 4: both below A 5 -> the highest, 4 (in the word)
    std::array<uint32_t, 1> w = {fm4w7};
    dl::LeadPlan p = Plan(true, false, 3, 4, w, 5);
    CHECK(p.frames == std::optional<int>(4) && p.source == Source::kFighters && p.word == 0 && p.marked == 1);
  }
  {  // me 4, the other Manual 3: the highest is my own (NOT 3: own ignored)
    std::array<uint32_t, 1> w = {fm3w7};
    dl::LeadPlan p = Plan(true, false, 4, 4, w, 5);
    CHECK(p.frames == std::optional<int>(4) && p.source == Source::kFighters && p.marked == 1);
  }
  {  // me 5, the other 3, A 5: mine is not below A -> A (NOT kFighters: `<` is not `<=`)
    std::array<uint32_t, 1> w = {fm3w4};
    dl::LeadPlan p = Plan(true, false, 5, 4, w, 5);
    CHECK(p.frames == std::optional<int>(5) && p.source == Source::kAuto && p.marked == 1);
  }
  {  // me 3, the other Manual 5 = A 5: the word's number is not below A -> A (the same edge on the words' side)
    std::array<uint32_t, 1> w = {0x46320405u};
    dl::LeadPlan p = Plan(true, false, 3, 4, w, 5);
    CHECK(p.frames == std::optional<int>(5) && p.source == Source::kAuto && p.marked == 1);
  }
  {  // four fighters, 2 / (2,9) (4,8) (3,9), A 6: the highest is in the middle (NOT 2: the first; NOT 3: the last);
     // the wishes 9, 8, 9 are not below 6, so a rule that reads the wish as the frames gives kAuto
    std::array<uint32_t, 3> w = {0x46320902u, 0x46320804u, 0x46320903u};
    dl::LeadPlan p = Plan(true, false, 2, 4, w, 6);
    CHECK(p.frames == std::optional<int>(4) && p.source == Source::kFighters && p.word == 0 && p.marked == 3);
  }
  {  // the same with the highest last
    std::array<uint32_t, 3> w = {0x46320902u, 0x46320803u, 0x46320904u};
    dl::LeadPlan p = Plan(true, false, 2, 4, w, 6);
    CHECK(p.frames == std::optional<int>(4) && p.source == Source::kFighters && p.marked == 3);
  }
  {  // one plain word among three -> A
    std::array<uint32_t, 3> w = {0x46320902u, 4, 0x46320903u};
    dl::LeadPlan p = Plan(true, false, 2, 4, w, 6);
    CHECK(p.frames == std::optional<int>(6) && p.source == Source::kAuto && p.marked == 2);
  }
  {  // A unknown, every value plain, me on Auto -> nothing (the game's own max)
    std::array<uint32_t, 2> w = {4, 6};
    dl::LeadPlan p = Plan(true, false, std::nullopt, 4, w, std::nullopt);
    CHECK(!p.frames.has_value() && p.source == Source::kNone && p.marked == 0);
  }
  {  // A unknown, a fighter marker in a word -> kGame (the hook decodes it), no frames
    std::array<uint32_t, 1> w = {fm3w6};
    dl::LeadPlan p = Plan(true, false, std::nullopt, 4, w, std::nullopt);
    CHECK(!p.frames.has_value() && p.source == Source::kGame && p.word == 0 && p.marked == 1);
  }
  {  // A unknown, a fighter marker in my own wish -> kGame
    std::array<uint32_t, 1> w = {4};
    dl::LeadPlan p = Plan(true, false, 3, fm3w6, w, std::nullopt);
    CHECK(!p.frames.has_value() && p.source == Source::kGame && p.marked == 1);
  }
  {  // A unknown, me on Manual 3 (no marker anywhere) -> nothing
    std::array<uint32_t, 1> w = {4};
    dl::LeadPlan p = Plan(true, false, 3, 4, w, std::nullopt);
    CHECK(!p.frames.has_value() && p.source == Source::kNone && p.marked == 0);
  }
  {  // a malformed fighter marker (frames 9) is Auto: me 3, A 5 -> A (NOT kFighters), counted marked
    std::array<uint32_t, 1> w = {0x46320109u};
    dl::LeadPlan p = Plan(true, false, 3, 4, w, 5);
    CHECK(p.frames == std::optional<int>(5) && p.source == Source::kAuto && p.marked == 1);
  }
  {  // the same with A unknown -> kGame (the hook writes DecodeWord's 10)
    std::array<uint32_t, 1> w = {0x46320109u};
    dl::LeadPlan p = Plan(true, false, 3, 4, w, std::nullopt);
    CHECK(!p.frames.has_value() && p.source == Source::kGame && p.marked == 1);
  }
  {  // an F1 marker word beside a fighter marker word: F1 first (kWord 2), both counted
    std::array<uint32_t, 2> w = {fm3w4, dl::Mark(6)};
    dl::LeadPlan p = Plan(true, false, 3, 4, w, 5);
    CHECK(p.frames == std::optional<int>(6) && p.source == Source::kWord && p.word == 2 && p.marked == 2);
  }
  {  // Review Focus 4: me the room host on Auto, fighting; the other on Manual 3; A 5 -> A, the Manual does not win
    std::array<uint32_t, 1> w = {fm3w4};
    dl::LeadPlan p = Plan(true, true, std::nullopt, 4, w, 5);
    CHECK(p.frames == std::optional<int>(5) && p.source == Source::kAuto && p.marked == 1);
  }
  {  // the room host on Manual 6 with A 5 and a fighter's 3 below it: F1's host-self, unchanged
    std::array<uint32_t, 1> w = {fm3w4};
    dl::LeadPlan p = Plan(true, true, 6, 4, w, 5);
    CHECK(p.frames == std::optional<int>(6) && p.source == Source::kHostSelf && p.marked == 1);
  }
  {  // an F1 marker that is not legal (low half 9) is counted marked (DR-T1c: legal or not), and is not Manual
    std::array<uint32_t, 1> w = {0x46310009u};
    dl::LeadPlan p = Plan(true, false, std::nullopt, 4, w, std::nullopt);
    CHECK(!p.frames.has_value() && p.source == Source::kNone && p.marked == 1);
  }
  {  // offline: nothing, whatever A says
    std::array<uint32_t, 1> w = {fm4w7};
    dl::LeadPlan p = Plan(false, false, 3, 4, w, 5);
    CHECK(!p.frames.has_value() && p.source == Source::kNone && p.marked == 0);
  }
  {  // Auto 9 and 10 (retail room Auto cap > 8): Auto wins when any fighter is Auto; Manual <= 8 wins when all lower
    std::array<uint32_t, 1> w_auto = {9};
    dl::LeadPlan p9 = Plan(true, true, std::nullopt, 9, w_auto, 9);
    CHECK(p9.frames == std::optional<int>(9) && p9.source == Source::kAuto);
    dl::LeadPlan p10 = Plan(true, true, std::nullopt, 10, w_auto, 10);
    CHECK(p10.frames == std::optional<int>(10) && p10.source == Source::kAuto);
    std::array<uint32_t, 1> w_man = {dl::FighterMark(8, 10)};
    dl::LeadPlan pf = Plan(true, false, 7, 10, w_man, 9);
    CHECK(pf.frames == std::optional<int>(8) && pf.source == Source::kFighters);
  }
}

static void NeverZero() {
  CHECK(!g_wishes.empty());
  for (uint32_t v : g_wishes) {
    CHECK(v != 0);
    std::optional<int> n = dl::Unmark(v);
    std::optional<dl::FighterMarked> f = dl::UnmarkFighter(v);
    CHECK((n.has_value() && *n >= 1 && *n <= 8) || (f.has_value() && f->frames >= 1 && f->frames <= 8));
  }
  for (const std::optional<int>& f : g_plan_frames) {
    if (f) CHECK(dl::DelayInRange(static_cast<uint32_t>(*f)));
  }
}

static void Constants() {
  CHECK(dl::kWishAt == 14616);           // 11:21009 (lwz 14616 in sub_82430730), 11:20349 (the max starts from it)
  CHECK(dl::kWordsAt == 14584);          // 11:20357 (the max reads the words from +14584)
  CHECK(dl::kDelayAt == 14612);          // 11:20378 (the max stores +14612)
  CHECK(dl::kCountAt == 4);              // 11:20348 (participants at netmatch+4)
  CHECK(dl::kModeWord == 0x830C1B70u);   // lis -31988 + 7024, 11:20329-20334
  CHECK(dl::kModeMask == 0x80000001u);   // 11:20329-20338
  CHECK(dl::kMarkTag == 0x46310000u);    // "F1" in the high half
  CHECK(dl::kMarkTagMask == 0xFFFF0000u);
  CHECK(dl::kMinFrames == 1);
  CHECK(dl::kMaxFrames == 8);
  CHECK(dl::kMaxWords == 3);
}

static void Alert() {
  CHECK(dl::DelayInRange(0));
  CHECK(!dl::DelayInRange(11));
  CHECK(!dl::DelayInRange(dl::Mark(2)));
  CHECK(dl::DelayInRange(1));
  CHECK(dl::DelayInRange(4));
  CHECK(dl::DelayInRange(10));
  CHECK(dl::AlertLine(dl::Mark(2)) == "[doa4][F1] ALERT: match delay 1177616386 is outside 0-10");
}

static void RestoreAfterKeepsNewerValue() {
  CHECK(dl::RestoreAfter(5, dl::Mark(4), dl::Mark(4)) == 5);
  CHECK(dl::RestoreAfter(5, dl::Mark(4), 6) == 6);
  CHECK(dl::RestoreAfter(0, dl::Mark(2), dl::Mark(2)) == 0);
}

static void Texts() {
  CHECK(std::string_view(dl::kNoteWatch) ==
        "In Retail DOA Online rooms of 3 or more players, a match the host watches is set to Auto unless both fighters "
        "in a 1v1 singles match, or all fighters in a tag match of 2+ players, have set a lower Manual delay.");
  CHECK(dl::LastMatchText(0) == "Last match: delay 0 frames");
  CHECK(dl::LastMatchText(4) == "Last match: delay 4 frames");
  CHECK(dl::LastMatchText(1) == "Last match: delay 1 frame");
  CHECK(dl::LastMatchText(10) == "Last match: delay 10 frames");
}

static void Lines() {
  // R-P1 strings 1-3: ReadyLine
  CHECK(dl::ReadyLine(true, 2, 4, dl::Mark(2)) == "[doa4][F1] ready: host=yes setting=manual 2 wish=4 sent=mark 2");
  CHECK(dl::ReadyLine(false, std::nullopt, 4, std::nullopt) == "[doa4][F1] ready: host=no setting=auto wish=4 sent=left");
  CHECK(dl::ReadyLine(false, std::nullopt, dl::Mark(3), std::nullopt) ==
        "[doa4][F1] ready: host=no setting=auto wish=mark 3 sent=left");
  // the delay rule: a fighter's marker in sent=; a tagged value that is not legal prints in decimal
  CHECK(dl::ReadyLine(false, 3, 4, dl::FighterMark(3, 4)) ==
        "[doa4][F1] ready: host=no setting=manual 3 wish=4 sent=fighter 3 (wish 4)");
  CHECK(dl::ReadyLine(false, 3, 0x46320109u, std::nullopt) ==
        "[doa4][F1] ready: host=no setting=manual 3 wish=1177682185 sent=left");
  // R-P1 strings 4-7: LeadLine, each with the PlanLead of the same inputs (auto= added by the delay rule)
  {
    std::array<uint32_t, 2> w = {dl::Mark(2), 4};
    const dl::LeadIn in = In(true, false, std::nullopt, 4, w);
    dl::LeadPlan p = Plan(in);
    CHECK(dl::LeadLine(in, p) ==
          "[doa4][F1] lead: host=no setting=auto own=4 words=mark 2,4 marked=1 auto=none source=word 1 -> 2");
  }
  {
    std::array<uint32_t, 3> w = {4, 6, 2};
    const dl::LeadIn in = In(true, false, std::nullopt, 4, w);
    dl::LeadPlan p = Plan(in);
    CHECK(dl::LeadLine(in, p) ==
          "[doa4][F1] lead: host=no setting=auto own=4 words=4,6,2 marked=0 auto=none source=none -> left");
  }
  {
    std::array<uint32_t, 1> w = {dl::Mark(5)};
    const dl::LeadIn in = In(true, true, 2, 4, w);
    dl::LeadPlan p = Plan(in);
    CHECK(dl::LeadLine(in, p) ==
          "[doa4][F1] lead: host=yes setting=manual 2 own=4 words=mark 5 marked=1 auto=none source=host -> 2");
  }
  {
    const dl::LeadIn in = In(true, false, std::nullopt, dl::Mark(4), {});
    dl::LeadPlan p = Plan(in);
    CHECK(dl::LeadLine(in, p) ==
          "[doa4][F1] lead: host=no setting=auto own=mark 4 words=- marked=1 auto=none source=own -> 4");
  }
  // the delay rule's sources: auto, fighters, game
  {
    std::array<uint32_t, 1> w = {dl::FighterMark(3, 4)};
    const dl::LeadIn in = In(true, true, std::nullopt, 4, w, 5);
    dl::LeadPlan p = Plan(in);
    CHECK(dl::LeadLine(in, p) ==
          "[doa4][F1] lead: host=yes setting=auto own=4 words=fighter 3 (wish 4) marked=1 auto=5 source=auto -> 5");
  }
  {
    std::array<uint32_t, 2> w = {dl::FighterMark(4, 7), 0x46320109u};
    const dl::LeadIn in = In(true, false, 3, 4, w, 6);
    dl::LeadPlan p = Plan(in);
    CHECK(dl::LeadLine(in, p) == "[doa4][F1] lead: host=no setting=manual 3 own=4 words=fighter 4 (wish 7),1177682185 "
                                 "marked=2 auto=6 source=auto -> 6");
  }
  {
    std::array<uint32_t, 2> w = {dl::FighterMark(4, 7), dl::FighterMark(2, 9)};
    const dl::LeadIn in = In(true, false, 3, 4, w, 6);
    dl::LeadPlan p = Plan(in);
    CHECK(dl::LeadLine(in, p) == "[doa4][F1] lead: host=no setting=manual 3 own=4 words=fighter 4 (wish 7),fighter 2 "
                                 "(wish 9) marked=2 auto=6 source=fighters -> 4");
  }
  {
    std::array<uint32_t, 1> w = {dl::FighterMark(3, 6)};
    const dl::LeadIn in = In(true, false, 3, 4, w);
    dl::LeadPlan p = Plan(in);
    CHECK(dl::LeadLine(in, p) ==
          "[doa4][F1] lead: host=no setting=manual 3 own=4 words=fighter 3 (wish 6) marked=1 auto=none source=game "
          "-> game");
  }
  // R-P1 strings 8-10
  CHECK(dl::ModeBitLine() == "[doa4][F1] lead: mode bit set, left");
  CHECK(dl::StartLine(true, 2) == "[doa4][F1] start: role=lead delay=2");
  CHECK(dl::StartLine(false, 4) == "[doa4][F1] start: role=joiner delay=4");
  // R-P2: delay= always decimal, a marker value included (review round 1)
  CHECK(dl::StartLine(true, dl::Mark(2)) == "[doa4][F1] start: role=lead delay=1177616386");
  CHECK(dl::AlertLine(dl::Mark(2)) == "[doa4][F1] ALERT: match delay 1177616386 is outside 0-10");
}

static void ReadyResendClamp() {
  CHECK(dl::kReadyResendAt == 0x830C55B4u);
  CHECK(dl::kReadyResendCap == 12u);
  CHECK(dl::ClampReadyResend(60) == 12u);  // guest sets 0x3C (1000 ms) -> 200 ms
  CHECK(dl::ClampReadyResend(13) == 12u);
  CHECK(dl::ClampReadyResend(12) == 12u);
  CHECK(dl::ClampReadyResend(5) == 5u);
  CHECK(dl::ClampReadyResend(0) == 0u);
}

static void RollbackAutoDelayPick() {
  // Fight scene + all fighters rollback-capable -> uses rollback auto delay (including 0 on low-ping links).
  CHECK(dl::PickAutoDelay(true, true, 4, 2) == 2);
  CHECK(dl::PickAutoDelay(true, true, 2, 0) == 0);
  // Select screen (not fight scene) -> stays on lockstep RoomAutoDelay even if all support rollback.
  CHECK(dl::PickAutoDelay(false, true, 4, 2) == 4);
  CHECK(dl::PickAutoDelay(false, true, 2, 0) == 2);
  // Mixed room (at least one fighter lacks rollback) -> stays on lockstep RoomAutoDelay even in fight scene.
  CHECK(dl::PickAutoDelay(true, false, 4, 2) == 4);
  CHECK(dl::PickAutoDelay(true, false, 2, 0) == 2);
  CHECK(dl::PickAutoDelay(false, false, 4, 2) == 4);
  // Auto 0 flows through PlanLead cleanly (Auto wins; host Manual still overrides).
  {
    std::array<uint32_t, 1> w = {2};
    dl::LeadPlan p = Plan(true, true, std::nullopt, 2, w, 0);
    CHECK(p.frames == std::optional<int>(0) && p.source == Source::kAuto);
  }
  {
    std::array<uint32_t, 1> w = {2};
    dl::LeadPlan p = Plan(true, true, 1, 2, w, 0);
    CHECK(p.frames == std::optional<int>(1) && p.source == Source::kHostSelf);
  }
}

int main() {
  LastMatchStore();  // first: before any note
  MarkRoundTrip();
  UnmarkRefuses();
  ManualFramesClamps();
  ReadyWishOnlyHostManualOnline();
  ReadyWishFighter();
  FighterMarkRoundTrip();
  FighterMarkRefuses();
  DecodeWordRows();
  LargestPingRows();
  WordCountClamps();
  PlanLeadRules();
  PlanLeadDelayRule();
  Lines();      // adds its PlanLead results before NeverZero reads them
  NeverZero();
  Constants();
  Alert();
  RestoreAfterKeepsNewerValue();
  Texts();
  ReadyResendClamp();
  RollbackAutoDelayPick();
  std::printf("%s: %d checks, %d failures\n", g_failures ? "FAILED" : "PASSED", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
