// Host test for the in-match desync check (src/retail/rpo_desync.h/.cpp). Standard C++20 only (no SDK, no Windows).
// Prints "PASSED: N checks, 0 failures".
#include "../../src/retail/rpo_desync.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

using namespace doa4::rpo::desync;
using Found = Watch::Found;

int g_checks = 0;
int g_failures = 0;

void CheckThat(bool cond, const char* expr, int line) {
  ++g_checks;
  if (!cond) {
    ++g_failures;
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
  }
}
#define CHECK(x) CheckThat(static_cast<bool>(x), #x, __LINE__)

constexpr uint32_t kM = 0x11223344, kM2 = 0x55667788;
constexpr uint32_t kPeer = 77, kOther = 88;

Check At(uint32_t tick, uint64_t state, uint32_t match = kM) { return Check{match, tick, state}; }

// The bytes are written out here, not taken from Pack: another copy of the game reads them.
void TestWire() {
  const std::array<uint8_t, 20> want = {0xFF, 0xB4, 0x44, 0x01, 0x11, 0x22, 0x33, 0x44, 0x00, 0x00,
                                        0x01, 0x2C, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8};
  const Check c = At(300, 0xA1A2A3A4A5A6A7A8ull);
  CHECK(Pack(c) == want);
  const std::optional<Check> back = Parse(want);
  CHECK(back.has_value() && *back == c);
  CHECK(want.size() < 21);  // shorter than the game's own packet header

  CHECK(IsDesyncPacket(want));
  const std::array<uint8_t, 2> two = {0xFF, 0xB4};
  CHECK(IsDesyncPacket(two) && !Parse(two));  // a bad one is still kept from the game
  const std::array<uint8_t, 2> cap = {0xFF, 0xB3};
  CHECK(!IsDesyncPacket(cap));
  CHECK(!IsDesyncPacket(std::span<const uint8_t>(two.data(), 1)));
  for (size_t at : {size_t(0), size_t(1), size_t(2), size_t(3)}) {
    auto bad = want;
    bad[at] ^= 0x01;
    CHECK(!Parse(bad));
  }
  CHECK(!Parse(std::span<const uint8_t>(want.data(), 19)));
  std::vector<uint8_t> longer(want.begin(), want.end());
  longer.push_back(0);
  CHECK(!Parse(longer));
  auto odd_tick = want;
  odd_tick[11] = 0x2D;  // 301: not a tick that is compared
  CHECK(!Parse(odd_tick));
}

void TestStateAndParts() {
  const uint64_t s0 = 0x0123456789ABCDEFull, s1 = 0xFEDCBA9876543210ull, rn = 0x5555AAAA3333CCCCull;
  constexpr uint64_t kTop = uint64_t(1) << 63;  // the packet carries the high bits of each hash
  const uint64_t base = PackState(s0, s1, rn);
  CHECK(PackState(s0, s1, rn) == base);
  const uint64_t d0 = PackState(s0 ^ kTop, s1, rn), d1 = PackState(s0, s1 ^ kTop, rn),
                 dr = PackState(s0, s1, rn ^ kTop);
  CHECK(PartsText(base, base) == "");
  CHECK(PartsText(base, d0) == "side 0");
  CHECK(PartsText(base, d1) == "side 1");
  CHECK(PartsText(base, dr) == "random numbers");
  CHECK(PartsText(d0, d1) == "side 0, side 1");
  CHECK(PartsText(d0, PackState(s0, s1 ^ kTop, rn ^ kTop)) == "side 0, side 1, random numbers");
  // every bit of a part's share belongs to that part alone: 21, 21, 22
  for (int i = 0; i < 64; ++i) {
    const std::string part = PartsText(base, base ^ (uint64_t(1) << i));
    CHECK(part == (i >= 43 ? "side 0" : i >= 22 ? "side 1" : "random numbers"));
  }
  // both halves of the netmatch id count
  CHECK(MatchKey(0x0000000100000002ull) != MatchKey(0x0000000200000002ull));
  CHECK(MatchKey(0x0000000100000002ull) != MatchKey(0x0000000100000003ull));
  CHECK(Due(0) && Due(30) && Due(60) && !Due(1) && !Due(29) && !Due(31));
}

// Both copies agree, whichever digest is first: compared, nothing found.
void TestEqual() {
  Watch w;
  CHECK(w.NoteOurs(At(30, 5), {kPeer}).empty());
  CHECK(!w.NoteTheirs(kPeer, At(30, 5)));
  CHECK(w.compared() == 1 && w.clean());
  CHECK(!w.NoteTheirs(kPeer, At(60, 6)));  // theirs first
  CHECK(w.compared() == 1);
  CHECK(w.NoteOurs(At(60, 6), {kPeer}).empty());
  CHECK(w.compared() == 2);
}

// The second differing tick in a row is the finding, once a match; both arrival orders.
void TestFound() {
  for (const bool ours_first : {true, false}) {
    Watch w;
    auto both = [&](uint32_t tick, uint64_t ours, uint64_t theirs) {
      std::vector<Found> out;
      if (ours_first) {
        for (const Found& f : w.NoteOurs(At(tick, ours), {kPeer})) out.push_back(f);
        if (const auto f = w.NoteTheirs(kPeer, At(tick, theirs))) out.push_back(*f);
      } else {
        if (const auto f = w.NoteTheirs(kPeer, At(tick, theirs))) out.push_back(*f);
        for (const Found& f : w.NoteOurs(At(tick, ours), {kPeer})) out.push_back(f);
      }
      return out;
    };
    CHECK(both(30, 1, 1).empty());
    CHECK(w.clean() && both(60, 2, 3).empty());  // one alone: no finding
    CHECK(both(90, 4, 4).empty() && !w.clean());  // and an equal one starts the count over
    CHECK(both(120, 5, 6).empty());
    const std::vector<Found> f = both(150, 7, 8);
    CHECK(f.size() == 1);
    if (f.size() == 1) {
      CHECK(f[0].from == kPeer && f[0].match == kM && f[0].tick == 150 && f[0].ours == 7 && f[0].theirs == 8);
    }
    CHECK(both(180, 9, 10).empty() && both(210, 11, 12).empty());  // told once a match
    CHECK(w.compared() == 7);
    CHECK(w.NoteOurs(At(30, 1, kM2), {kPeer}).empty() && w.clean() && w.compared() == 0);
  }
}

// A lost packet leaves a gap: the next digests still belong together, and a gap between two differing ticks does not
// save the match from being found.
void TestLostPackets() {
  Watch w;
  for (uint32_t t = 30; t <= 300; t += 30) CHECK(w.NoteOurs(At(t, t), {kPeer}).empty());
  CHECK(!w.NoteTheirs(kPeer, At(60, 60)));
  CHECK(!w.NoteTheirs(kPeer, At(150, 1)));
  const auto f = w.NoteTheirs(kPeer, At(270, 2));
  CHECK(f && f->tick == 270 && f->ours == 270 && f->theirs == 2);
}

// A digest that came twice (relay and direct path) counts once.
void TestDuplicate() {
  Watch w;
  CHECK(w.NoteOurs(At(30, 1), {kPeer}).empty());
  CHECK(w.NoteOurs(At(60, 2), {kPeer}).empty());
  CHECK(!w.NoteTheirs(kPeer, At(30, 9)));
  CHECK(!w.NoteTheirs(kPeer, At(30, 9)));
  CHECK(w.compared() == 1);
  CHECK(w.NoteTheirs(kPeer, At(60, 9)));  // our own digests were not thrown away by the second copy
}

// The same at the start of the next match, when theirs came before ours: its second copy, later, counts no second time.
void TestDuplicateOverTheNextMatch() {
  Watch w;
  CHECK(w.NoteOurs(At(30, 1), {kPeer}).empty() && !w.NoteTheirs(kPeer, At(30, 1)));
  CHECK(!w.NoteTheirs(kPeer, At(30, 9, kM2)));
  CHECK(w.NoteOurs(At(30, 1, kM2), {kPeer}).empty());  // differs, one alone
  CHECK(!w.NoteTheirs(kPeer, At(30, 9, kM2)));         // the second copy of it
  CHECK(w.compared() == 1);
  CHECK(w.NoteOurs(At(60, 1, kM2), {kPeer}).empty() && !w.NoteTheirs(kPeer, At(60, 1, kM2)));
  CHECK(w.compared() == 2);
}

// The same id again, with ticks far below where the last match ended: compared from the first one on.
void TestShorterMatchUnderTheSameId() {
  Watch w;
  for (uint32_t t = 30; t <= 300; t += 30) {
    CHECK(w.NoteOurs(At(t, t), {kPeer}).empty() && !w.NoteTheirs(kPeer, At(t, t)));
  }
  CHECK(w.NoteOurs(At(30, 1), {kPeer}).empty() && !w.NoteTheirs(kPeer, At(30, 1)));
  CHECK(w.compared() == 1);
}

// The next match: another id, or the same id with the ticks starting again. Digests of the old one never meet it.
void TestNextMatch() {
  for (const uint32_t next : {kM2, kM}) {
    {  // their copy is in the next match first: its first digests do not meet our old ones of the same ticks
      Watch w;
      for (uint32_t t = 30; t <= 90; t += 30) {
        CHECK(w.NoteOurs(At(t, t), {kPeer}).empty() && !w.NoteTheirs(kPeer, At(t, t)));
      }
      CHECK(!w.NoteTheirs(kPeer, At(30, 1000, next)));
      CHECK(!w.NoteTheirs(kPeer, At(60, 2000, next)));
      CHECK(!w.NoteTheirs(kPeer, At(90, 3000, next)));
      CHECK(w.NoteOurs(At(30, 1000, next), {kPeer}).empty());
      CHECK(w.NoteOurs(At(60, 2000, next), {kPeer}).empty());
      CHECK(w.NoteOurs(At(90, 3000, next), {kPeer}).empty());
      CHECK(w.NoteOurs(At(120, 1, next), {kPeer}).empty() && !w.NoteTheirs(kPeer, At(120, 1, next)));
      CHECK(w.compared() >= 1);
    }
    {  // our copy is first: their late digests of the old match do not meet our new ones
      Watch w;
      for (uint32_t t = 30; t <= 90; t += 30) CHECK(w.NoteOurs(At(t, t), {kPeer}).empty());
      CHECK(!w.NoteTheirs(kPeer, At(30, 30)));
      CHECK(w.NoteOurs(At(30, 1000, next), {kPeer}).empty());
      CHECK(w.compared() == 0);
    }
    {  // a match that was out of sync: the next one is looked at afresh, and told again
      Watch w;
      for (uint32_t t : {30u, 60u}) CHECK(w.NoteOurs(At(t, 1), {kPeer}).empty());
      CHECK(!w.NoteTheirs(kPeer, At(30, 2)) && w.NoteTheirs(kPeer, At(60, 2)));
      CHECK(w.NoteOurs(At(30, 1, next), {kPeer}).empty());
      CHECK(!w.NoteTheirs(kPeer, At(30, 2, next)));  // the old match's count does not carry over
      const bool again = !w.NoteOurs(At(60, 1, next), {kPeer}).empty() || w.NoteTheirs(kPeer, At(60, 2, next)) ||
                         !w.NoteOurs(At(90, 1, next), {kPeer}).empty() || w.NoteTheirs(kPeer, At(90, 2, next)) ||
                         !w.NoteOurs(At(120, 1, next), {kPeer}).empty() || w.NoteTheirs(kPeer, At(120, 2, next));
      CHECK(again);
    }
  }
}

// Another match id: their digests that came early are kept and compared once ours are there.
void TestEarlyDigestsOfTheNextMatch() {
  Watch w;
  CHECK(w.NoteOurs(At(30, 1), {kPeer}).empty() && !w.NoteTheirs(kPeer, At(30, 1)));
  CHECK(!w.NoteTheirs(kPeer, At(30, 7, kM2)) && !w.NoteTheirs(kPeer, At(60, 8, kM2)));
  CHECK(w.NoteOurs(At(30, 5, kM2), {kPeer}).empty());
  CHECK(w.compared() == 1);
  const auto f = w.NoteOurs(At(60, 5, kM2), {kPeer});
  CHECK(f.size() == 1 && f[0].tick == 60 && f[0].match == kM2);
}

// Only the other fighters count: a spectator's digests never make a finding, and each fighter has a count of its own.
void TestWhoCounts() {
  {
    Watch w;
    for (uint32_t t = 30; t <= 120; t += 30) {
      CHECK(w.NoteOurs(At(t, 1), {kPeer}).empty());
      CHECK(!w.NoteTheirs(kOther, At(t, 2)));
      CHECK(!w.NoteTheirs(kPeer, At(t, 1)));
    }
    CHECK(w.compared() == 4);
  }
  {
    Watch w;
    CHECK(w.NoteOurs(At(30, 1), {kPeer, kOther}).empty());
    CHECK(!w.NoteTheirs(kPeer, At(30, 2)) && !w.NoteTheirs(kOther, At(30, 2)));  // two, but of two fighters
    CHECK(!w.NoteTheirs(kPeer, At(60, 1)) && !w.NoteTheirs(kOther, At(60, 2)));
    const auto f = w.NoteOurs(At(60, 1), {kPeer, kOther});
    CHECK(f.size() == 1 && f[0].from == kOther);
  }
}

// Nothing grows without a bound: a peer that sends and sends, and members without end.
void TestBounds() {
  Watch w;
  for (uint32_t t = 30; t <= 30 * 1000; t += 30) CHECK(!w.NoteTheirs(kPeer, At(t, 1)));
  // the newest kKept are there: ours meets them, the older ones are gone
  CHECK(w.NoteOurs(At(30 * 984, 1), {kPeer}).empty() && w.compared() == 0);
  CHECK(w.NoteOurs(At(30 * 985, 1), {kPeer}).empty() && w.compared() == 1);
  Watch many;
  for (uint32_t n = 1; n <= kMaxSenders; ++n) CHECK(!many.NoteTheirs(n, At(30, 1)));
  CHECK(!many.NoteTheirs(500, At(30, 1)));
  CHECK(many.NoteOurs(At(30, 1), {500, 1}).empty() && many.compared() == 1);
}

// A digest that comes late, behind a newer one, says nothing: it starts no new match and no second notice.
void TestLateDigest() {
  Watch w;
  for (uint32_t t = 30; t <= 120; t += 30) CHECK(w.NoteOurs(At(t, 1), {kPeer}).empty());
  CHECK(!w.NoteTheirs(kPeer, At(60, 2)) && w.NoteTheirs(kPeer, At(90, 2)));
  CHECK(!w.NoteTheirs(kPeer, At(30, 2)));  // late
  CHECK(w.compared() == 2);
  CHECK(!w.NoteTheirs(kPeer, At(120, 2)));
  CHECK(w.compared() == 3);
  CHECK(w.NoteOurs(At(150, 1), {kPeer}).empty() && !w.NoteTheirs(kPeer, At(150, 2)));
  CHECK(w.NoteOurs(At(180, 1), {kPeer}).empty() && !w.NoteTheirs(kPeer, At(180, 2)));
}

// A long evening in one room: every new opponent is checked, however many there were.
void TestManyOpponents() {
  Watch w;
  for (uint32_t n = 1; n <= 3 * kMaxSenders; ++n) {
    const uint32_t match = 1000 + n;
    CHECK(!w.NoteTheirs(n, At(30, 2, match)));  // theirs may come first
    CHECK(w.NoteOurs(At(30, 1, match), {n}).empty());
    CHECK(w.compared() == 1);
    CHECK(w.NoteOurs(At(60, 1, match), {n}).empty());
    CHECK(w.NoteTheirs(n, At(60, 2, match)).has_value());
  }
}

// When the "no difference" line is due: once at the first comparison of every match, then every kLineEvery.
void TestTakeClean() {
  Watch w;
  CHECK(w.TakeClean() == 0);
  for (const uint32_t match : {kM, kM2, 5u}) {
    const bool brief = match != kM2;  // a match with one line, a long one, and a brief one again
    std::vector<uint32_t> said;
    for (uint32_t i = 1; i <= (brief ? 5 : 2 * kLineEvery + 1); ++i) {
      CHECK(!w.NoteTheirs(kPeer, At(30 * i, i, match)));  // theirs first
      if (i == 1) CHECK(w.TakeClean() == 0);
      CHECK(w.NoteOurs(At(30 * i, i, match), {kPeer}).empty());
      if (const uint32_t n = w.TakeClean()) said.push_back(n);
      CHECK(w.TakeClean() == 0);
    }
    CHECK((said == (brief ? std::vector<uint32_t>{1} : std::vector<uint32_t>{1, kLineEvery, 2 * kLineEvery})));
  }
  CHECK(w.NoteOurs(At(30, 1, 77), {kPeer}).empty() && !w.NoteTheirs(kPeer, At(30, 2, 77)));
  CHECK(w.TakeClean() == 0);  // it differed
}

void TestReset() {
  Watch w;
  CHECK(w.NoteOurs(At(30, 1), {kPeer}).empty() && !w.NoteTheirs(kPeer, At(30, 2)));
  w.Reset();
  CHECK(w.compared() == 0 && w.clean());
  CHECK(w.NoteOurs(At(60, 1), {kPeer}).empty() && !w.NoteTheirs(kPeer, At(60, 2)));
  CHECK(w.NoteOurs(At(90, 1), {kPeer}).empty() && w.NoteTheirs(kPeer, At(90, 2)));
}

void TestTexts() {
  Found f;
  f.from = 77;
  f.match = 0x1122;
  f.tick = 150;
  f.ours = PackState(1ull << 63, 0, 0);
  f.theirs = 0;
  CHECK(FoundLine(f, "Ayane") ==
        "out of sync with Ayane (number 77): match 00001122 tick 150, side 0 differs (ours 8000000000000000, theirs "
        "0000000000000000)");
  CHECK(CleanLine(0x1122, 120) == "match 00001122: checked 120 times, no difference");
  CHECK(FoundNotice("Ayane") ==
        "This match is out of sync: your game and Ayane's no longer agree. If the results differ, it won't count.");
  CHECK(FoundNotice("") ==
        "This match is out of sync: your game and the other player's no longer agree. If the results differ, it won't "
        "count.");
}

}  // namespace

int main() {
  TestWire();
  TestStateAndParts();
  TestEqual();
  TestFound();
  TestLostPackets();
  TestDuplicate();
  TestNextMatch();
  TestEarlyDigestsOfTheNextMatch();
  TestWhoCounts();
  TestBounds();
  TestDuplicateOverTheNextMatch();
  TestShorterMatchUnderTheSameId();
  TestLateDigest();
  TestManyOpponents();
  TestTakeClean();
  TestReset();
  TestTexts();
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
