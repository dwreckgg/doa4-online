// Repeated inputs in DOA ONLINE room matches: the bundle codec (see rpo_match.h for the layouts and the rules).

#include "rpo_match.h"

#include <algorithm>
#include <bit>
#include <mutex>

#include "rpo_delay.h"  // constexprs only: nothing here links rpo_delay.cpp

namespace doa4::rpo::match {

namespace {

uint64_t ReadBE(std::span<const uint8_t> d, size_t at, int width) {
  uint64_t v = 0;
  for (int i = 0; i < width; ++i) v = (v << 8) | d[at + i];
  return v;
}

void PutBE16(Bytes& b, size_t v) {
  b.push_back(static_cast<uint8_t>(v >> 8));
  b.push_back(static_cast<uint8_t>(v));
}

}  // namespace

std::optional<InputInfo> ParseInput(std::span<const uint8_t> d) {
  if (d.size() < 53) return std::nullopt;
  if (d[2] != 9) return std::nullopt;
  if (ReadBE(d, 11, 2) != 0) return std::nullopt;
  const uint64_t len = ReadBE(d, 0, 2);
  if (len < 23 || (len - 23) % 28 != 0) return std::nullopt;
  const uint64_t count = (len - 23) / 28;
  // `count < 1` (and `len < 23` above) are redundant: count 0 means +0 = 23 and exactly 25 bytes, which the 53-byte
  // floor at the top already refuses. Kept as the stated rule; ParseInputRefusesCount0 documents it.
  if (count < 1 || count > 4) return std::nullopt;
  if (d.size() != len + 2) return std::nullopt;
  InputInfo info;
  info.match_id = ReadBE(d, 3, 8);
  info.sender = ReadBE(d, 13, 8);
  info.frame = static_cast<uint32_t>(ReadBE(d, 21, 4));
  if (info.frame & 0x80000000u) return std::nullopt;
  return info;
}

std::optional<uint64_t> InputSender(std::span<const uint8_t> d) {
  if (d.size() < 21 || d[2] != 9) return std::nullopt;
  return ReadBE(d, 13, 8);
}

bool IsBundle(std::span<const uint8_t> d) { return d.size() >= 2 && ReadBE(d, 0, 2) == kBundleMagic; }

Bytes PackBundle(std::span<const uint8_t> primary, std::span<const Bytes> repeats_oldest_first) {
  if (repeats_oldest_first.empty()) return Bytes(primary.begin(), primary.end());
  Bytes b;
  PutBE16(b, kBundleMagic);
  b.push_back(kBundleVersion);
  b.push_back(static_cast<uint8_t>(1 + repeats_oldest_first.size()));
  PutBE16(b, primary.size());
  b.insert(b.end(), primary.begin(), primary.end());
  for (const Bytes& r : repeats_oldest_first) {
    PutBE16(b, r.size());
    b.insert(b.end(), r.begin(), r.end());
  }
  return b;
}

std::optional<Unpacked> UnpackBundle(std::span<const uint8_t> d) {
  if (d.size() < 4) return std::nullopt;
  if (ReadBE(d, 0, 2) != kBundleMagic) return std::nullopt;
  if (d[2] != kBundleVersion) return std::nullopt;
  const size_t n = d[3];
  if (n == 0) return std::nullopt;
  if (n > kMaxRepeats + 1) return std::nullopt;
  std::vector<std::span<const uint8_t>> pieces;
  size_t pos = 4;
  // The two overrun guards below (like the size checks above and in ParseInput and IsBundle) are memory-safety guards:
  // the host test pins them only through the hardened build (/D_MSVC_STL_HARDENING=1 in run_rpo_match_test.bat), which
  // traps on the out-of-range read a removed guard allows. Without that flag, removing one changes no test result (the
  // leftover-bytes check refuses the same fixtures), so dropping the flag silently unpins them.
  for (size_t i = 0; i < n; ++i) {
    if (d.size() - pos < 2) return std::nullopt;
    const size_t len = static_cast<size_t>(ReadBE(d, pos, 2));
    pos += 2;
    if (d.size() - pos < len) return std::nullopt;
    pieces.push_back(d.subspan(pos, len));
    pos += len;
  }
  if (pos != d.size()) return std::nullopt;
  const std::optional<InputInfo> primary = ParseInput(pieces[0]);
  if (!primary) return std::nullopt;
  Unpacked out;
  out.primary.assign(pieces[0].begin(), pieces[0].end());
  for (size_t i = 1; i < n; ++i) {
    const std::optional<InputInfo> rep = ParseInput(pieces[i]);
    if (!rep) return std::nullopt;
    if (rep->sender != primary->sender) return std::nullopt;
    if (rep->match_id != primary->match_id) return std::nullopt;
    out.repeats.emplace_back(pieces[i].begin(), pieces[i].end());
  }
  return out;
}

// ---- Task 3 (see rpo_match.h for the rules) ----

bool ArrivalTable::Note(uint32_t from_member, const InputInfo& in) {
  Row* row = nullptr;
  for (size_t i = 0; i < n_rows_; ++i) {
    if (rows_[i].from_member == from_member) row = &rows_[i];
  }
  if (row == nullptr) {
    if (n_rows_ < kArrivalRows) {
      row = &rows_[n_rows_++];
    } else {
      // Full: take over the row whose last accepted note is oldest. Every row has one (a row is made only by a Note
      // that is accepted), so last_seq orders them.
      row = &rows_[0];
      for (size_t i = 1; i < n_rows_; ++i) {
        if (rows_[i].last_seq < row->last_seq) row = &rows_[i];
      }
    }
    *row = Row{};
    row->from_member = from_member;
    row->sender = in.sender;
    row->match_id = in.match_id;
  }
  if (row->has_replaced && in.match_id == row->replaced_id) return false;
  if (in.match_id != row->match_id) {
    row->replaced_id = row->match_id;
    row->has_replaced = true;
    row->has_frames = false;
    row->match_id = in.match_id;
  }
  if (in.sender != row->sender) {
    row->sender = in.sender;
    row->has_frames = false;
  }
  if (!row->has_frames) {
    row->has_frames = true;
    row->highest = in.frame;
    row->seen = 1;
  } else if (in.frame > row->highest) {
    const uint32_t ahead = in.frame - row->highest;
    row->seen = ahead >= kArrivalWindow ? 0 : row->seen << ahead;
    row->seen |= 1;
    row->highest = in.frame;
  } else {
    const uint32_t behind = row->highest - in.frame;
    if (behind >= kArrivalWindow) return false;  // so the shift below is by 0..63 (kArrivalWindow <= 64)
    const uint64_t bit = uint64_t{1} << behind;
    if (row->seen & bit) return false;
    row->seen |= bit;
  }
  row->last_seq = ++seq_;
  return true;
}

bool ArrivalTable::Has(uint64_t match_id, uint64_t sender, uint32_t frame) const {
  for (size_t i = 0; i < n_rows_; ++i) {
    const Row& r = rows_[i];
    if (r.match_id != match_id) continue;
    if (r.sender != sender) continue;
    if (!r.has_frames || frame > r.highest) continue;
    const uint32_t behind = r.highest - frame;
    if (behind >= kArrivalWindow) continue;
    if (r.seen & (uint64_t{1} << behind)) return true;
  }
  return false;
}

uint32_t ArrivalTable::LastNoteSeq(uint64_t sender) const {
  uint32_t best = 0;
  for (size_t i = 0; i < n_rows_; ++i) {
    if (rows_[i].sender == sender && rows_[i].last_seq > best) best = rows_[i].last_seq;
  }
  return best;
}

void ArrivalTable::Clear() { n_rows_ = 0; }

bool ShouldWait(const WaitInputs& w) {
  return w.online_room && w.in_scope && w.state == 3 && w.members >= 2 && w.members <= kNmMaxIds &&
         w.end_armed == 0 && w.local_is_member && !w.others_ready && w.cap_ms > 0;
}

bool GiveUp::Armed(uint32_t last_note_seq) {
  if (!given_up_) return true;
  if (last_note_seq > seq_at_give_up_) {
    given_up_ = false;
    return true;
  }
  return false;
}

void GiveUp::OnWaitEnd(bool hit_cap, uint32_t last_note_seq) {
  if (!hit_cap) {
    count_ = 0;
    return;
  }
  if (++count_ >= kGiveUpAfter) {
    given_up_ = true;
    seq_at_give_up_ = last_note_seq;
    count_ = 0;
    pending_ = true;
  }
}

void GiveUp::OnFrameWithoutWait(bool others_ready) {
  if (others_ready) count_ = 0;
}

void GiveUp::Reset() {
  count_ = 0;
  given_up_ = false;
  pending_ = false;
}

bool GiveUp::JustGaveUp() {
  const bool was = pending_;
  pending_ = false;
  return was;
}

std::string MeterLine(const MeterSecond& m, int delay, Scope scope) {
  std::string s = "match-meter scope=";
  s += scope == Scope::kFight ? "fight" : "select";
  s += " delay=" + std::to_string(delay);
  s += " ticks=" + std::to_string(m.ticks);
  s += " frames=" + std::to_string(m.frames);
  s += " stalls=" + std::to_string(m.stalls);
  s += " waits=" + std::to_string(m.waits);
  s += " wait_us=" + std::to_string(m.wait_us_total);
  s += " wait_max_us=" + std::to_string(m.wait_us_max);
  s += " capped=" + std::to_string(m.capped);
  s += " late=" + std::to_string(m.late);
  s += " rep_used=" + std::to_string(m.rep_used);
  s += " bundles_bad=" + std::to_string(m.bundles_bad);
  s += " gave_up=" + std::to_string(m.gave_up);
  s += " taken=" + std::to_string(m.taken);
  for (int i = 0; i < 3; ++i) s += " t" + std::to_string(i) + "=" + std::to_string(m.t[i]);
  for (int i = 0; i < 3; ++i) s += " s" + std::to_string(i) + "=" + std::to_string(m.s[i]);
  return s;
}

// ---- Task 5 (see rpo_match.h for the rules) ----

namespace {

uint32_t At32(const uint8_t* p, uint32_t at) {
  return (uint32_t(p[at]) << 24) | (uint32_t(p[at + 1]) << 16) | (uint32_t(p[at + 2]) << 8) | uint32_t(p[at + 3]);
}

uint64_t At64(const uint8_t* p, uint32_t at) { return (uint64_t(At32(p, at)) << 32) | At32(p, at + 4); }

uint32_t IdsRead(uint32_t members) { return members < kNmMaxIds ? members : kNmMaxIds; }

}  // namespace

NetmatchView ReadNetmatch(const uint8_t* netmatch) {
  NetmatchView v;
  v.state = At32(netmatch, kNmState);
  v.members = At32(netmatch, kNmMembers);
  v.match_id = At64(netmatch, kNmMatchId);
  const uint32_t n = IdsRead(v.members);
  for (uint32_t i = 0; i < n; ++i) v.ids[i] = At64(netmatch, kNmIds + 8 * i);
  v.tick = At32(netmatch, kNmTick);
  for (uint32_t k = 0; k < 32; ++k) v.bits[k] = netmatch[kNmBits + k];
  v.stall = At32(netmatch, kNmStall);
  v.end_armed = At32(netmatch, kNmEndArmed);
  v.delay = At32(netmatch, kNmDelay);
  return v;
}

LocalMember FindLocal(const NetmatchView& v, uint64_t local_id) {
  if (local_id == 0) return {};
  const uint32_t n = IdsRead(v.members);
  for (uint32_t i = 0; i < n; ++i) {
    if (v.ids[i] == local_id) return {true, i};
  }
  return {};
}

std::optional<uint32_t> LocalIdAt(uint32_t p) {
  if (p == 0 || p > 0xFFFFFFFFu - 4343) return std::nullopt;  // the 8 bytes at p + 4336 end at or below 2^32
  return p + kLocalIdOffset;
}

WaitInputs ReadWaitInputs(const NetmatchView& v, uint64_t local_id, bool online_room, bool in_scope, int cap_ms,
                          const std::function<bool(uint64_t sender, uint32_t frame)>& has_input) {
  WaitInputs w;
  w.online_room = online_room;
  w.in_scope = in_scope;
  w.state = v.state;
  w.members = v.members;
  w.end_armed = v.end_armed;
  w.cap_ms = cap_ms;
  const LocalMember me = FindLocal(v, local_id);
  w.local_is_member = me.is_member;
  if (!me.is_member) return w;  // others_ready stays false
  const uint32_t t = v.tick + 1;  // the next lockstep tick (wraps)
  const uint8_t bits = v.bits[t & 31];
  const uint32_t n = IdsRead(v.members);
  bool ready = true;
  for (uint32_t i = 0; i < n && ready; ++i) {
    if (i == me.index) continue;
    if (bits & (1u << i)) continue;  // the game already holds member i's input for T
    ready = has_input(v.ids[i], t);
  }
  w.others_ready = ready;
  return w;
}

WaitResult WaitForOthers(int cap_ms, const std::function<int64_t()>& now_us, const std::function<bool()>& others_ready,
                         const std::function<bool(int64_t remaining_us)>& wait) {
  WaitResult r;
  if (cap_ms <= 0) return r;
  const int64_t entry = now_us();
  const int64_t deadline = entry + int64_t(cap_ms) * 1000;  // once: a wait that returns early never moves it
  while (true) {
    if (others_ready()) break;  // checked first: ready at the deadline is not a capped wait
    const int64_t remaining = deadline - now_us();
    if (remaining <= 0) {
      r.hit_cap = true;
      break;
    }
    wait(remaining);  // its result is only a hint (ruling P4-3): the loop re-checks either way
  }
  const int64_t waited = now_us() - entry;
  r.waited_us = waited <= 0 ? 0 : waited >= int64_t(UINT32_MAX) ? UINT32_MAX : uint32_t(waited);
  return r;
}

void ScopeLatch::OnStep(bool fight) {
  ran_ = true;
  if (fight) fight_ = true;
}

bool ScopeLatch::TakeForFrame(int scope_cvar) {
  const bool in = ran_ && (scope_cvar >= 1 || fight_);
  last_fight_ = fight_;
  ran_ = false;
  fight_ = false;
  return in;
}

bool ScopeLatch::LastTakeWasFight() const { return last_fight_; }

std::string RoleLine(LocalMember me, uint32_t members, bool xuid_match) {
  std::string s = "match-wait role ";
  s += me.is_member ? "member=" + std::to_string(me.index) + " of " : std::string("watcher of ");
  s += std::to_string(members);
  s += xuid_match ? " xuid_match=1" : " xuid_match=0";
  return s;
}

std::string GaveUpLine(uint32_t tick) {
  return "match-wait gave up after " + std::to_string(kGiveUpAfter) + " capped, tick " + std::to_string(tick);
}

uint32_t StepTickDelta(uint64_t id_before, uint64_t id_after, uint32_t tick_before, uint32_t tick_after) {
  if (id_before != id_after || tick_after < tick_before) return 0;
  return tick_after - tick_before;
}

int ClampMatchWaitMs(int v) { return v < 0 ? 0 : v > 16 ? 16 : v; }
int ClampMatchRepeats(int v) { return v < 0 ? 0 : v > 4 ? 4 : v; }
int ClampMatchScope(int v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

bool MatchIdWatch::Changed(uint64_t id) {
  if (has_ && id == last_) return false;
  has_ = true;
  last_ = id;
  return true;
}

bool RoleOnce::Due(uint64_t match_id, uint32_t state) {
  if (has_ && match_id == done_) return false;
  if (state != 3) return false;
  has_ = true;
  done_ = match_id;
  return true;
}

void MeterWindow::Start(int64_t now_us) { start_ = now_us; }

bool MeterWindow::Due(int64_t now_us) {
  if (now_us - start_ < kMeterPeriodUs) return false;
  start_ = now_us;
  return true;
}

FrameWaitOut FrameWait(const WaitInputs& w, const NetmatchView& v, const LocalMember& me, GiveUp& giveup,
                       const std::function<uint32_t(uint64_t sender)>& last_input_seq,
                       const std::function<WaitResult()>& run_wait) {
  // Sum of every remote member's LastInputSeq (for 2 members: identical to last_input_seq(other); for 3-4 members:
  // rises whenever any remote fighter delivers a new input).
  uint32_t seq = 0;
  if (v.members >= 2 && v.members <= kNmMaxIds && me.is_member && me.index < v.members) {
    for (uint32_t i = 0; i < v.members; ++i) {
      if (i != me.index) seq += last_input_seq(v.ids[i]);
    }
  }
  FrameWaitOut out;
  if (ShouldWait(w) && giveup.Armed(seq)) {  // ShouldWait first: Armed only on a frame that waits
    const WaitResult r = run_wait();
    giveup.OnWaitEnd(r.hit_cap, seq);  // hit_cap false = the input arrived (D14)
    out.waited = true;
    out.hit_cap = r.hit_cap;
    out.waited_us = r.waited_us;
    out.gave_up = giveup.JustGaveUp();  // read right after OnWaitEnd, on the frame of the give-up
  } else {
    giveup.OnFrameWithoutWait(w.others_ready);
  }
  return out;
}

bool PreSendTracker::ShouldPreSend(uint64_t match_id, uint32_t next_tick) {
  if (active_ && match_id_ == match_id && next_tick_ == next_tick) return false;
  active_ = true;
  match_id_ = match_id;
  next_tick_ = next_tick;
  return true;
}

bool PreSendTracker::WasPreSent(uint64_t match_id, uint32_t next_tick) const {
  return active_ && match_id_ == match_id && next_tick_ == next_tick;
}

void PreSendTracker::OnAdvanced(uint64_t match_id, uint32_t tick_after) {
  if (!active_) return;
  if (match_id != match_id_ || static_cast<int32_t>(tick_after - next_tick_) >= 0) {
    active_ = false;
  }
}

void PreSendTracker::Reset() { active_ = false; }

// ---- Task 8a (see rpo_match.h for the rules) ----

StepClass ClassifyStep(const NetmatchView& v, uint64_t local_id, bool online_room,
                       const std::function<bool(uint64_t sender, uint32_t frame)>& has_input) {
  const LocalMember me = FindLocal(v, local_id);
  if (!online_room || v.state != 3 || v.members < 2 || v.members > kNmMaxIds || !me.is_member) return StepClass::kNone;
  const uint32_t t = v.tick + 1;  // the next lockstep tick (wraps)
  const uint8_t bits = v.bits[t & 31];
  bool any_table = false;
  for (uint32_t i = 0; i < v.members; ++i) {
    if (i == me.index) continue;
    if (bits & (1u << i)) continue;
    if (!has_input(v.ids[i], t)) return StepClass::kNeither;
    any_table = true;
  }
  return any_table ? StepClass::kTable : StepClass::kBit;
}

bool ShouldTake(StepClass cls, const NetmatchView& v, bool in_scope, int cap_ms) {
  return cls == StepClass::kTable && in_scope && v.end_armed == 0 && cap_ms > 0;
}

int TakeInputs(int max, const std::function<int()>& recv_one, const std::function<void(int)>& dispatch) {
  int dispatched = 0;
  for (int i = 0; i < max; ++i) {
    const int n = recv_one();
    if (n <= 0) break;
    if (n < 21) continue;  // the game's own rule
    dispatch(n);
    ++dispatched;
  }
  return dispatched;
}

// ---- Task 7 (see rpo_match.h for the rules) ----

// A wider Manual range would send delays this guard refuses: every match made with one would stall at its start.
static_assert(delay::kMinFrames >= kStartDelayMin && delay::kMaxFrames <= kStartDelayMax);
static_assert(kReadyWishMax == static_cast<uint32_t>(kStartDelayMax));
// The fighter marker's wish range is the game's wish range (a decoded wish is one the game itself could have made).
static_assert(delay::kGameWishMax == kReadyWishMax);

bool LegalStart(std::span<const uint8_t> d) {
  if (d.size() < 45) return false;
  if (ReadBE(d, 37, 4) != 0x3F800000u) return false;  // the copy count, 1.0f
  const uint32_t bits = static_cast<uint32_t>(ReadBE(d, 41, 4));
  for (int n = kStartDelayMin; n <= kStartDelayMax; ++n) {
    if (bits == std::bit_cast<uint32_t>(static_cast<float>(n))) return true;
  }
  return false;
}

bool LegalReady(std::span<const uint8_t> d) {
  if (d.size() < 26 || d[21] != 1) return true;
  const uint32_t word = static_cast<uint32_t>(ReadBE(d, 22, 4));
  if (word <= kReadyWishMax) return true;
  if (delay::UnmarkFighter(word)) return true;  // the delay rule's fighter marker (rpo_delay.h, constexpr)
  const uint32_t low = word & ~delay::kMarkTagMask;
  return (word & delay::kMarkTagMask) == delay::kMarkTag && low >= static_cast<uint32_t>(delay::kMarkLowest) &&
         low <= static_cast<uint32_t>(delay::kMaxFrames);
}

bool GameMayTake(std::span<const uint8_t> d, const NetmatchView& v) {
  if (d.size() < 3) return true;
  if (d[2] == 8) return LegalReady(d);
  if (d[2] != 9) return true;
  if (d.size() < 25) return false;
  const uint32_t frame = static_cast<uint32_t>(ReadBE(d, 21, 4));
  if (frame == 0xFFFFFFFFu) return LegalStart(d);  // the start control
  if (frame & 0x80000000u) return true;            // any other control
  const std::optional<InputInfo> in = ParseInput(d);
  if (!in) return false;
  const uint32_t n = IdsRead(v.members);
  for (uint32_t i = 0; i < n; ++i) {
    if (v.ids[i] == in->sender) return true;
  }
  return false;
}

bool RecvGuarded(const std::function<bool(Bytes*, uint32_t*)>& next,
                 const std::function<std::optional<NetmatchView>()>& view, Bytes* d, uint32_t* from,
                 uint32_t* refused) {
  std::optional<NetmatchView> v;
  bool asked = false;
  while (next(d, from)) {
    if (!asked) v = view();
    asked = true;
    if (!v || GameMayTake(*d, *v)) return true;
    ++*refused;
  }
  return false;
}

std::optional<std::string> GuardLine::Due(uint32_t total, int64_t now_us) {
  if (total == last_total_) return std::nullopt;
  if (has_line_ && now_us - last_line_us_ < kMeterPeriodUs) return std::nullopt;
  has_line_ = true;
  last_total_ = total;
  last_line_us_ = now_us;
  return "match-guard nonmember_inputs=" + std::to_string(total);
}

// ---- Task 8b, Part 1 (see rpo_match.h for the rules) ----

bool IsEndAck(std::span<const uint8_t> d) { return d.size() >= 25 && d[2] == 9 && ReadBE(d, 21, 4) == 0xFFFFFFFCu; }

bool EndAckDropper::Drop(std::span<const uint8_t> d, uint32_t now_ms) {
  if (!IsEndAck(d)) return false;
  const bool drop = !last_ms_ || uint32_t(now_ms - *last_ms_) >= 1000;
  last_ms_ = now_ms;  // dropped or not
  return drop;
}

// ---- Task 8b, Part 2 (see rpo_match.h for the rules) ----

bool IsEndNotice(std::span<const uint8_t> d) {
  return d.size() >= 25 && d[2] == 9 && ReadBE(d, 21, 4) == 0xFFFFFFFDu;
}

bool IsCurrentEndNotice(std::span<const uint8_t> d, const NetmatchView& v) {
  return v.state == 2 && ReadBE(d, 3, 8) == v.match_id;
}

void EndKeep::Note(uint64_t id, std::span<const uint8_t> d, uint32_t to) {
  if (!has_ || id_ != id) to_.clear();
  has_ = true;
  id_ = id;
  d_.assign(d.begin(), d.end());
  if (to_.size() < kEndKeepMax && std::find(to_.begin(), to_.end(), to) == to_.end()) to_.push_back(to);
}

bool EndKeep::For(uint64_t id, Bytes* d, std::vector<uint32_t>* to) const {
  if (!has_ || id_ != id) return false;
  *d = d_;
  *to = to_;
  return true;
}

void EndKeep::Clear() { *this = {}; }

EndResend::Act EndResend::OnFrame(uint32_t state, uint64_t match_id) {
  const bool same_id = has_id_ && id_ == match_id;
  has_id_ = true;
  id_ = match_id;
  if (state != 2 || !same_id) {
    const bool left = count_ > 0 && sent_ > 0;  // sent_ alone may be the last count's
    count_ = 0;
    return left ? Act::kLeft : Act::kNone;
  }
  if (count_ == 0) {  // a new count
    sent_ = 0;
    gave_up_ = false;
  }
  if (gave_up_) return Act::kNone;
  if (++count_ % kEndResendEvery != 0) return Act::kNone;
  if (sent_ < kEndResendMax) {
    ++sent_;
    return Act::kSend;
  }
  gave_up_ = true;
  return Act::kGaveUp;
}

void EndResend::Reset() { *this = {}; }

std::string EndResendLine(int to, uint64_t match_id) {
  std::string s = "match-end resend to=" + std::to_string(to) + " id=";
  for (int shift = 60; shift >= 0; shift -= 4) s += "0123456789abcdef"[(match_id >> shift) & 15];
  return s;
}

std::string EndLeftLine(uint32_t sent) {
  return "match-end left state 2 after " + std::to_string(sent) + " resends";
}

std::string EndGaveUpLine() { return "match-end resend gave up after " + std::to_string(kEndResendMax); }

// ---- Match-box plan Task 1 ----

std::optional<BoxMatch> BoxMatchOf(const NetmatchView& v, uint64_t local_id) {
  if (v.state != 3) return std::nullopt;
  const LocalMember me = FindLocal(v, local_id);
  if (!me.is_member) return std::nullopt;
  const uint32_t n = IdsRead(v.members);
  if (n < 2) return std::nullopt;
  if (v.delay < 1 || v.delay > 10) return std::nullopt;
  BoxMatch m;
  m.delay = v.delay;
  for (uint32_t i = 0; i < n; ++i) {
    if (i != me.index) m.others[m.others_count++] = v.ids[i];
  }
  return m;
}

namespace {
std::mutex g_box_mu;
std::optional<BoxMatch> g_box;  // guarded by g_box_mu
}  // namespace

void PublishBox(const std::optional<BoxMatch>& m) {
  std::lock_guard<std::mutex> l(g_box_mu);
  g_box = m;
}

std::optional<BoxMatch> PublishedBox() {
  std::lock_guard<std::mutex> l(g_box_mu);
  return g_box;
}

std::optional<uint32_t> BoxPing(const BoxMatch& m,
                                const std::function<std::optional<uint32_t>(uint64_t id)>& ping_of) {
  if (m.others_count == 0) return std::nullopt;  // ruling MB-T1b
  const uint32_t n = std::min<uint32_t>(m.others_count, kNmMaxIds);
  uint32_t worst = 0;
  for (uint32_t i = 0; i < n; ++i) {
    const std::optional<uint32_t> p = ping_of(m.others[i]);
    if (!p) return std::nullopt;
    worst = std::max(worst, *p);
  }
  return worst;
}

// ---- Custom costumes Task 7: deterministic scene RNG resync ----

bool ShouldResyncSceneGenerator(bool in_room, bool custom_sync) { return in_room && custom_sync; }

std::optional<SceneGenSummary> SceneGenTracker::OnFightStep(uint64_t match_id, bool custom_sync, bool resynced,
                                                            bool locked) {
  std::optional<SceneGenSummary> finished;
  if (active_ && match_id_ != match_id) {
    finished = summary_;
    active_ = false;
    summary_ = {};
  }
  if (!active_) {
    active_ = true;
    match_id_ = match_id;
    summary_ = {};
    summary_.custom_sync = custom_sync;
  } else if (custom_sync) {
    summary_.custom_sync = true;
  }
  if (resynced) ++summary_.gen_sync_frames;
  if (locked) ++summary_.gen_sync_locked;
  return finished;
}

std::optional<SceneGenSummary> SceneGenTracker::FinishIfEnded(uint32_t netmatch_state, uint64_t current_match_id) {
  if (!active_) return std::nullopt;
  if (netmatch_state != 0 && current_match_id == match_id_) return std::nullopt;
  return FinishAndReset();
}

std::optional<SceneGenSummary> SceneGenTracker::FinishAndReset() {
  if (!active_) return std::nullopt;
  const SceneGenSummary out = summary_;
  active_ = false;
  match_id_ = 0;
  summary_ = {};
  return out;
}

std::string SceneGenSyncLine(const SceneGenSummary& s) {
  return "scene-gen sync: custom_sync=" + std::string(s.custom_sync ? "1" : "0") +
         " gen_sync_frames=" + std::to_string(s.gen_sync_frames) +
         " gen_sync_locked=" + std::to_string(s.gen_sync_locked);
}

std::optional<SpectatorBlockInfo> ParseSpectatorBlock(std::span<const uint8_t> d) {
  if (d.size() != kSpectatorBlockSize) return std::nullopt;
  if (d[2] != 0x10u) return std::nullopt;
  const uint64_t body_len = ReadBE(d, 0, 2);
  const uint64_t voice_len = ReadBE(d, 0x0B, 2);
  if (body_len + voice_len + 2u != kSpectatorBlockSize) return std::nullopt;
  const uint32_t kind = static_cast<uint32_t>(ReadBE(d, 0x1D, 4)) & 0x7FFFFFFFu;
  if (kind != 4u && kind != 5u) return std::nullopt;
  SpectatorBlockInfo info;
  info.sender_id = ReadBE(d, 0x0D, 8);
  info.stream_key = static_cast<uint32_t>(ReadBE(d, 0x15, 4));
  info.kind = kind;
  info.block_seq = static_cast<uint32_t>(ReadBE(d, 0x21, 4));
  info.group_head = ReadBE(d, 0x27D, 8);
  return info;
}

bool RecoverSpectatorRing(SpectatorRingView* ring) {
  if (!ring) return false;
  if (ring->state != 5u) return false;
  if (ring->slot_state[ring->cur_chunk & 3u] != 0u) return false;
  if (ring->stall_frames < kSpectatorSkipGraceFrames) return false;
  for (uint32_t k = 1u; k <= 3u; ++k) {
    const uint32_t next_chunk = ring->cur_chunk + k;
    const uint32_t slot = next_chunk & 3u;
    if (ring->slot_state[slot] == 1u) {
      ring->cur_chunk = next_chunk;
      ring->sub_frame = 0u;
      ring->record_idx = slot * 6u;
      ring->stall_frames = 0u;
      ring->slot_state[slot] = 2u;
      return true;
    }
  }
  return false;
}

void SpectatorPlayTracker::Reset() {
  active_ = false;
  has_played_ = false;
  stream_key_ = 0;
  max_played_ = 0;
}

void SpectatorPlayTracker::ObserveStep(uint32_t state, uint32_t stream_key, uint32_t cur_chunk,
                                       uint32_t cur_slot_state) {
  if (state != 5u) {
    Reset();
    return;
  }
  if (!active_ || stream_key_ != stream_key) {
    active_ = true;
    has_played_ = false;
    stream_key_ = stream_key;
    max_played_ = 0;
  }
  if (cur_slot_state == 2u) {
    if (!has_played_ || static_cast<int32_t>(cur_chunk - max_played_) > 0) {
      max_played_ = cur_chunk;
      has_played_ = true;
    }
  }
}

bool SpectatorPlayTracker::ShouldDropLateRewind(uint32_t state, uint32_t stream_key, uint32_t cur_chunk,
                                                uint32_t cur_slot_state, uint32_t pkt_kind, uint32_t pkt_key,
                                                uint32_t pkt_seq) const {
  if (state != 5u) return false;
  const uint32_t k = pkt_kind & 0x7FFFFFFFu;
  if (k != 4u && k != 5u) return false;
  if (pkt_key != stream_key) return false;
  if (cur_slot_state == 2u) return false;
  const uint32_t behind = cur_chunk - pkt_seq;
  if (behind == 0u || behind >= 3u) return false;
  if (!active_ || !has_played_ || stream_key_ != stream_key) return false;
  return static_cast<int32_t>(pkt_seq - max_played_) <= 0;
}

bool ShouldUpdateMigratedHostAddr(std::span<const uint8_t> pkt, uint32_t from_in_addr, uint64_t current_sid_be,
                                  uint32_t is_host, uint32_t in_session, uint32_t substate, uint32_t session_state) {
  if (from_in_addr == 0u || pkt.size() < 58u) return false;
  if (pkt[2] != 12u) return false;
  const uint64_t hdr_len = ReadBE(pkt, 0, 2) + ReadBE(pkt, 11, 2) + 2u;
  if (hdr_len != pkt.size()) return false;
  const size_t expected_len = static_cast<size_t>(pkt[53]) * 62u + 58u;
  if (expected_len != pkt.size()) return false;
  if (is_host != 0u || in_session == 0u || substate != 0u) return false;
  if (session_state != 2u && session_state != 139u) return false;
  return ReadBE(pkt, 29, 8) == current_sid_be;
}

void MemberDepartureTracker::Reset() {
  active_ = false;
  token_.fill(0);
  seen_xuids_.clear();
  pending_.clear();
}

DepartureReconcile MemberDepartureTracker::Tick(uint64_t now_ms, const std::array<uint8_t, 16>& token,
                                                std::span<const uint64_t> server_member_xuids, uint64_t local_xuid,
                                                bool is_host, std::span<const uint64_t> roster_xuids,
                                                std::span<const uint64_t> waitlist_xuids) {
  DepartureReconcile out;
  if (server_member_xuids.empty()) {
    Reset();
    return out;
  }
  if (!active_ || token_ != token) {
    Reset();
    active_ = true;
    token_ = token;
  }

  const auto contains = [](std::span<const uint64_t> s, uint64_t x) {
    return std::find(s.begin(), s.end(), x) != s.end();
  };

  for (const uint64_t x : server_member_xuids) {
    if (x == 0u) continue;
    if (std::find(seen_xuids_.begin(), seen_xuids_.end(), x) == seen_xuids_.end()) {
      seen_xuids_.push_back(x);
    }
  }

  // Drop pending entries that returned to server MEMBERS or are no longer in DOA4's roster/wait-list.
  pending_.erase(
      std::remove_if(pending_.begin(), pending_.end(),
                     [&](const Pending& p) {
                       return contains(server_member_xuids, p.xuid) ||
                              (!contains(roster_xuids, p.xuid) && !contains(waitlist_xuids, p.xuid));
                     }),
      pending_.end());

  const uint64_t slot0_xuid = roster_xuids.empty() ? 0u : roster_xuids[0];

  const auto check_absent = [&](uint64_t xuid) -> bool {
    if (xuid == 0u || xuid == local_xuid) return false;
    if (contains(server_member_xuids, xuid)) return false;
    auto it = std::find_if(pending_.begin(), pending_.end(), [xuid](const Pending& p) { return p.xuid == xuid; });
    if (it == pending_.end()) {
      const bool seen = std::find(seen_xuids_.begin(), seen_xuids_.end(), xuid) != seen_xuids_.end();
      pending_.push_back(Pending{xuid, now_ms, seen});
      return false;
    }
    const uint64_t grace =
        !it->was_seen ? kDepartUnseenGraceMs
                      : ((is_host || xuid == slot0_xuid) ? kDepartSeenHostGraceMs : kDepartSeenGuestGraceMs);
    return now_ms >= it->first_absent_ms && (now_ms - it->first_absent_ms) >= grace;
  };

  for (const uint64_t x : roster_xuids) {
    if (check_absent(x)) {
      if (std::find(out.evict_roster.begin(), out.evict_roster.end(), x) == out.evict_roster.end()) {
        out.evict_roster.push_back(x);
      }
    }
  }

  for (const uint64_t x : waitlist_xuids) {
    if (x == 0u || x == local_xuid) continue;
    // Any wait-list entry already absent from DOA4's roster can never reply 0x0D: prune immediately.
    const bool prune = !contains(roster_xuids, x) || check_absent(x);
    if (prune && std::find(out.prune_waitlist.begin(), out.prune_waitlist.end(), x) == out.prune_waitlist.end()) {
      out.prune_waitlist.push_back(x);
    }
  }

  return out;
}

bool ShouldEvictSilentPeer(bool is_host, bool is_slot0, bool is_match_opponent, uint32_t doa4_silence_frames,
                           std::optional<uint32_t> carrier_silence_ms, std::optional<uint32_t> server_silence_ms) {
  if (!server_silence_ms || *server_silence_ms >= kSilentServerFreshMs) return false;
  if (!carrier_silence_ms) return false;
  if (is_host || is_slot0) {
    return doa4_silence_frames >= kSilentHostFrames && *carrier_silence_ms >= kSilentHostCarrierMs;
  }
  if (is_match_opponent) {
    return doa4_silence_frames >= kSilentGuestOppFrames && *carrier_silence_ms >= kSilentGuestOppCarrierMs;
  }
  return false;
}

bool IsRoomKeepalivePacket(std::span<const uint8_t> d) {
  return d.size() == 21u && d[2] == 5u && ReadBE(d, 0, 2) == 19u && ReadBE(d, 11, 2) == 0u;
}

bool IsJoinPacket(std::span<const uint8_t> d) {
  if (d.size() < 21 || ReadBE(d, 0, 2) + 2 != d.size() || ReadBE(d, 11, 2) != 0) return false;
  if (d[2] == 0) return d.size() == 43;
  return d[2] == 1 && d.size() > 0xDA && d.size() == 0xDA + size_t(0x3E) * d[0xD5];
}

bool ReplaysAfterRollback(std::span<const uint8_t> d) {
  if (d.size() < 21) return false;  // the game's header
  switch (d[2]) {
    case 4:   // probe
    case 5:   // room keepalive
    case 7:   // voice
    case 9:   // fight input
    case 12:  // search probe
    case 13:  // its answer
    case 22:  // chat
      return false;
    default:
      return true;
  }
}

void LobbyReplay::Head(uint32_t tick) {
  on_ = true;
  tick_ = tick;
  while (!taken_.empty() && taken_.front().tick + kKeepTicks < tick) taken_.pop_front();
}

std::vector<uint8_t> LobbyReplay::Rewind(uint32_t cut_tick) {
  std::vector<uint8_t> types;
  if (!on_) return types;
  while (!taken_.empty() && taken_.back().tick >= cut_tick) {  // the newest first, each in front of the one after it
    types.insert(types.begin(), taken_.back().g.d[2]);
    owed_.push_front(std::move(taken_.back().g));
    taken_.pop_back();
  }
  tick_ = cut_tick;
  return types;
}

void LobbyReplay::Off() {
  on_ = false;
  taken_.clear();
}

void LobbyReplay::Took(uint32_t from, std::span<const uint8_t> d) {
  if (!on_ || !ReplaysAfterRollback(d)) return;
  taken_.push_back({tick_, {from, Bytes(d.begin(), d.end())}});
  if (taken_.size() > kMaxNoted) taken_.pop_front();
}

std::optional<LobbyReplay::Datagram> LobbyReplay::Next() {
  if (owed_.empty()) return std::nullopt;
  Datagram g = std::move(owed_.front());
  owed_.pop_front();
  return g;
}

void LobbyReplay::Clear() {
  Off();
  owed_.clear();
}

bool ShouldRefreshKeepaliveSilence(uint32_t doa4_silence_frames, std::optional<uint32_t> game_silence_ms) {
  return game_silence_ms.has_value() && doa4_silence_frames >= kKeepaliveRefreshFrames &&
         *game_silence_ms < kKeepaliveGameFreshMs;
}

bool ShouldStepInScope(int scope_cvar, bool fight, uint32_t delay) {
  return (scope_cvar >= 1) || fight || (delay >= 1u && delay <= 2u);
}

bool ShouldTakeArrived(StepClass cls, const NetmatchView& v, int cap_ms) {
  return cls == StepClass::kTable && v.end_armed == 0 && cap_ms > 0;
}

}  // namespace doa4::rpo::match
