#include "rpo_desync.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace doa4::rpo::desync {
namespace {

// PackState's shares, from the top: side 0 the high 21 bits, side 1 the next 21, the random numbers the low 22.
constexpr int kSide0Shift = 43, kSide1Shift = 22;
constexpr uint64_t kSideMask = (uint64_t(1) << 21) - 1;
constexpr uint64_t kRandomMask = (uint64_t(1) << 22) - 1;

template <typename T>
void PutBe(uint8_t* p, T v) {
  for (size_t i = 0; i < sizeof v; ++i) p[i] = uint8_t(v >> (8 * (sizeof v - 1 - i)));
}
template <typename T>
T GetBe(const uint8_t* p) {
  T v = 0;
  for (size_t i = 0; i < sizeof v; ++i) v = T(v << 8) | p[i];
  return v;
}

}  // namespace

uint32_t MatchKey(uint64_t match_id) { return uint32_t(match_id) ^ uint32_t(match_id >> 32) * 0x9E3779B1u; }

uint64_t PackState(uint64_t side0, uint64_t side1, uint64_t random) {
  return (side0 >> 43) << kSide0Shift | (side1 >> 43) << kSide1Shift | random >> 42;
}

std::string PartsText(uint64_t a, uint64_t b) {
  const uint64_t d = a ^ b;
  std::string s;
  auto add = [&](bool differs, const char* name) {
    if (differs) s += (s.empty() ? "" : ", ") + std::string(name);
  };
  add((d >> kSide0Shift & kSideMask) != 0, "side 0");
  add((d >> kSide1Shift & kSideMask) != 0, "side 1");
  add((d & kRandomMask) != 0, "random numbers");
  return s;
}

bool Due(uint32_t tick) { return tick % kEveryTicks == 0; }

std::array<uint8_t, kPacketBytes> Pack(const Check& c) {
  std::array<uint8_t, kPacketBytes> d = {kMagic0, kMagic1, kTag, kVersion};
  PutBe(d.data() + 4, c.match);
  PutBe(d.data() + 8, c.tick);
  PutBe(d.data() + 12, c.state);
  return d;
}

bool IsDesyncPacket(std::span<const uint8_t> d) { return d.size() >= 2 && d[0] == kMagic0 && d[1] == kMagic1; }

std::optional<Check> Parse(std::span<const uint8_t> d) {
  if (d.size() != kPacketBytes || !IsDesyncPacket(d) || d[2] != kTag || d[3] != kVersion) return std::nullopt;
  Check c;
  c.match = GetBe<uint32_t>(d.data() + 4);
  c.tick = GetBe<uint32_t>(d.data() + 8);
  c.state = GetBe<uint64_t>(d.data() + 12);
  if (!Due(c.tick)) return std::nullopt;
  return c;
}

std::optional<Watch::Found> Watch::Compare(uint32_t from, Sender& s, const Check& theirs) {
  const auto ours = std::find_if(ours_.begin(), ours_.end(), [&](const Check& c) {
    return c.match == theirs.match && c.tick == theirs.tick;
  });
  if (ours == ours_.end()) return std::nullopt;
  ++compared_;
  if (ours->state == theirs.state) {
    s.differing = 0;
    return std::nullopt;
  }
  clean_ = false;
  if (++s.differing < kInARow || s.found) return std::nullopt;
  s.found = true;
  return Found{from, theirs.match, theirs.tick, ours->state, theirs.state};
}

std::vector<Watch::Found> Watch::NoteOurs(const Check& c, std::vector<uint32_t> fighters) {
  std::vector<Found> found;
  fighters_ = std::move(fighters);
  if (!ours_.empty()) {
    const Check& last = ours_.back();
    if (last.match == c.match && last.tick == c.tick) return found;
    if (last.match != c.match || c.tick < last.tick) {  // the next match
      const bool same_id = last.match == c.match;
      ours_.clear();
      compared_ = said_ = 0;
      clean_ = true;
      for (auto& [from, s] : senders_) {
        if (same_id || (s.last && s.last->match != c.match)) s.last.reset();  // the new match's own stays: it has copies
        s.differing = 0;
        s.found = false;
        // under another id, digests that came before ours are this match's; under the same id nothing tells them apart
        std::erase_if(s.kept, [&](const Check& k) { return same_id || k.match != c.match; });
      }
      // and the opponents of matches gone by make room for new ones
      std::erase_if(senders_, [&](const auto& e) {
        return e.second.kept.empty() && std::find(fighters_.begin(), fighters_.end(), e.first) == fighters_.end();
      });
    }
  }
  ours_.push_back(c);
  if (ours_.size() > kKept) ours_.pop_front();
  for (const uint32_t from : fighters_) {
    const auto it = senders_.find(from);
    if (it == senders_.end()) continue;
    Sender& s = it->second;
    const auto k = std::find_if(s.kept.begin(), s.kept.end(),
                                [&](const Check& t) { return t.match == c.match && t.tick == c.tick; });
    if (k == s.kept.end()) continue;
    const Check theirs = *k;
    s.kept.erase(s.kept.begin(), k + 1);  // an older one can no longer meet ours: ours only go up
    if (const auto f = Compare(from, s, theirs)) found.push_back(*f);
  }
  return found;
}

std::optional<Watch::Found> Watch::NoteTheirs(uint32_t from, const Check& c) {
  auto it = senders_.find(from);
  if (it == senders_.end()) {
    if (senders_.size() >= kMaxSenders) return std::nullopt;
    it = senders_.try_emplace(from).first;
  }
  Sender& s = it->second;
  if (s.last) {
    // the second copy of one packet, or one that comes late, behind a newer one
    if (s.last->match == c.match && c.tick <= s.last->tick) return std::nullopt;
  }
  s.last = c;
  const bool fighter = std::find(fighters_.begin(), fighters_.end(), from) != fighters_.end();
  const bool have_ours = std::any_of(ours_.begin(), ours_.end(),
                                     [&](const Check& o) { return o.match == c.match && o.tick == c.tick; });
  if (fighter && have_ours) return Compare(from, s, c);
  s.kept.push_back(c);
  if (s.kept.size() > kKept) s.kept.pop_front();
  return std::nullopt;
}

uint32_t Watch::TakeClean() {
  if (compared_ == 0 || !clean_) return 0;
  if (said_ != 0 && compared_ / kLineEvery == said_ / kLineEvery) return 0;
  said_ = compared_;
  return compared_;
}

void Watch::Reset() {
  ours_.clear();
  fighters_.clear();
  senders_.clear();
  compared_ = said_ = 0;
  clean_ = true;
}

std::string CleanLine(uint32_t match, uint32_t compared) {
  char m[16];
  std::snprintf(m, sizeof m, "%08x", match);
  return std::string("match ") + m + ": checked " + std::to_string(compared) + " times, no difference";
}

std::string FoundLine(const Watch::Found& f, const std::string& name) {
  char match[16], ours[24], theirs[24];
  std::snprintf(match, sizeof match, "%08x", f.match);
  std::snprintf(ours, sizeof ours, "%016llx", static_cast<unsigned long long>(f.ours));
  std::snprintf(theirs, sizeof theirs, "%016llx", static_cast<unsigned long long>(f.theirs));
  return "out of sync with " + name + " (number " + std::to_string(f.from) + "): match " + match + " tick " +
         std::to_string(f.tick) + ", " + PartsText(f.ours, f.theirs) + " differs (ours " + ours + ", theirs " + theirs +
         ")";
}

std::string FoundNotice(const std::string& name) {
  return "This match is out of sync: your game and " + (name.empty() ? std::string("the other player") : name) +
         "'s no longer agree. If the results differ, it won't count.";
}

}  // namespace doa4::rpo::desync
