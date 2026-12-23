// The in-match desync check of a DOA ONLINE fight. Each fighter's copy sends the other fighters a short digest of the
// fight's state every kEveryTicks ticks (the state the fight hash rp_hash.h covers: both side records and the gameplay
// random numbers, of confirmed ticks only), and compares what it gets with its own digest of the same tick. Two copies
// that differ no longer play the same fight: the winner can differ on each side.
//
// A finding is a log line and a notice on the screen (rpo_live.cpp). It never ends a match and is never sent anywhere.
//
// The packet (chan 0, never enters the game's inbound ring, rpo_carrier.cpp DeliverGameLocked), 20 bytes, one shorter
// than the game's own packet header, big-endian:
//   +0 0xFF 0xB4   +2 'D'   +3 version 1   +4 u32 match (MatchKey)   +8 u32 tick   +12 u64 state (PackState)
//
// Pure: no SDK, no clock, no lock. Watch is NOT thread-safe: the caller locks.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace doa4::rpo::desync {

inline constexpr uint32_t kEveryTicks = 30;  // twice a second
inline constexpr size_t kPacketBytes = 20;
inline constexpr uint8_t kMagic0 = 0xFF, kMagic1 = 0xB4, kTag = 0x44, kVersion = 1;

// The digests kept per copy: the ones of the last 8 seconds (a copy can be that far ahead of a late packet, never more).
inline constexpr size_t kKept = 16;
// Senders kept at most (a room has 16 members).
inline constexpr size_t kMaxSenders = 16;
// A finding needs this many differing ticks in a row from one fighter: copies that differ stay different, so the second
// one costs half a second, and a single pair that does not belong together never makes a notice.
inline constexpr int kInARow = 2;

struct Check {
  uint32_t match = 0;  // MatchKey of the netmatch id
  uint32_t tick = 0;
  uint64_t state = 0;
  bool operator==(const Check&) const = default;
};

// The netmatch id (a u64) as the packet carries it.
uint32_t MatchKey(uint64_t match_id);
// The three hashes of the fight hash (side 0, side 1, the random numbers) in one u64: 21, 21 and 22 bits of them, so a
// difference also says which of the three differs.
uint64_t PackState(uint64_t side0, uint64_t side1, uint64_t random);
// Which parts differ: "side 0", "side 1", "random numbers", joined by ", "; "" when the states are equal.
std::string PartsText(uint64_t a, uint64_t b);
// Whether this tick is one of those that are compared.
bool Due(uint32_t tick);

std::array<uint8_t, kPacketBytes> Pack(const Check& c);
// The 0xFFB4 pair alone: the carrier keeps every such datagram from the game, a bad one included.
bool IsDesyncPacket(std::span<const uint8_t> d);
std::optional<Check> Parse(std::span<const uint8_t> d);

class Watch {
 public:
  struct Found {
    uint32_t from = 0;  // the other fighter's number
    uint32_t match = 0;
    uint32_t tick = 0;  // the second differing tick
    uint64_t ours = 0, theirs = 0;
  };
  // Our own confirmed digest, and the numbers of the other fighters of this match (a spectator's digests are kept out).
  // A tick that does not come after the last one, or another match, starts over.
  std::vector<Found> NoteOurs(const Check& c, std::vector<uint32_t> fighters);
  // A digest from room member `from`.
  std::optional<Found> NoteTheirs(uint32_t from, const Check& c);
  void Reset();
  // Digests compared since the last Reset or new match (all fighters together).
  uint32_t compared() const { return compared_; }
  // No digest compared since then differed.
  bool clean() const { return clean_; }
  // The number for a "no difference" line when one is due, else 0: at a match's first comparison and then every
  // kLineEvery, as long as nothing differed.
  uint32_t TakeClean();

 private:
  struct Sender {
    std::optional<Check> last;  // the newest one that came
    std::deque<Check> kept;     // not compared yet
    int differing = 0;          // in a row
    bool found = false;         // told once per match
  };
  std::optional<Found> Compare(uint32_t from, Sender& s, const Check& theirs);

  std::deque<Check> ours_;
  std::vector<uint32_t> fighters_;
  std::map<uint32_t, Sender> senders_;
  uint32_t compared_ = 0;
  uint32_t said_ = 0;  // compared_ at the last TakeClean that gave a number
  bool clean_ = true;
};

// The log line of a match in which the copies agree, said at the first comparison and once a minute (kLineEvery).
inline constexpr uint32_t kLineEvery = 120;
std::string CleanLine(uint32_t match, uint32_t compared);
// The log line and the notice of a finding.
std::string FoundLine(const Watch::Found& f, const std::string& name);
std::string FoundNotice(const std::string& name);

}  // namespace doa4::rpo::desync
