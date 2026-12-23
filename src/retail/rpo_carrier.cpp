// Real online, milestone 1: the room carrier (rpo_carrier.h).
#include "rpo_carrier.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include <utility>

#include "../net/np_transport.h"
#include "rpo_crypto.h"
#include "rpo_match.h"
#include "rpo_ping.h"

// The arrival signal (match-wait plan Task 4, D7): an auto-reset event and a high-resolution waitable timer on Windows
// (the pattern of np_session.cpp CreateLive and its wait_packet), an eventfd and ppoll on POSIX.
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#else
#include <poll.h>
#include <time.h>

#include "../net/np_posix.h"
#endif

namespace doa4::rpo {
namespace {

using Endpoint = np::rules::Endpoint;
using Bytes = std::vector<uint8_t>;

void PutLe32(Bytes* b, uint32_t v) {
  for (int i = 0; i < 4; ++i) b->push_back(uint8_t(v >> (8 * i)));
}

uint32_t GetLe32(std::span<const uint8_t> b, size_t at) {
  return uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16 | uint32_t(b[at + 3]) << 24;
}

uint32_t SteadyMs() {
  return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now().time_since_epoch())
                      .count());
}

std::string MsText(const std::optional<uint32_t>& v) { return v ? std::to_string(*v) : std::string("none"); }

}  // namespace

uint32_t HeldAgeMs(uint32_t now, uint32_t at) {
  const int32_t d = int32_t(now - at);  // F2: a stamp newer than `now` (d < 0) is age 0, never a wrapped huge age
  return d < 0 ? 0u : uint32_t(d);
}

std::array<uint8_t, 16> Hello1Mac(const std::array<uint8_t, 16>& udp_ticket, uint32_t number,
                                  const std::array<uint8_t, 16>& cookie, uint32_t counter) {
  Bytes m{'u', 'd', 'p', '-', 'h', 'e', 'l', 'l', 'o'};
  PutLe32(&m, number);
  m.insert(m.end(), cookie.begin(), cookie.end());
  PutLe32(&m, counter);
  return crypto::Mac16(udp_ticket, m);
}

std::array<uint8_t, 16> UdpPingMac(const std::array<uint8_t, 16>& udp_ticket, uint32_t number, uint32_t t_ms) {
  Bytes m{'u', 'd', 'p', '-', 'p', 'i', 'n', 'g'};
  PutLe32(&m, number);
  PutLe32(&m, t_ms);
  return crypto::Mac16(udp_ticket, m);
}

struct Carrier::Impl {
  // ---- set by Start, then read-only ----
  CarrierConfig cfg;
  Log log;
  np::net::Transport transport;
  bool started = false;
  std::atomic<bool> running{false};

  // The carrier clock. Task 24b rule 3b: every `now` handed to PathState, a SendCap or a probe's send time is read with
  // mu held, in the critical section that uses it (each caller below reads it right after taking mu).
  uint32_t Now() const { return cfg.now_ms ? cfg.now_ms() : SteadyMs(); }

  // One room member (Task 24b, F9), under mu.
  struct Member {
    Endpoint server_ep{};  // its MEMBERS endpoint from the server (never formatted)
    Endpoint ep{};         // active direct endpoint: server_ep, or a learned peer port on server_ep.ip (never formatted)
    PathState path;
    SendCap cap{kDirectCapPerMember, kDirectCapWindowMs};
    std::deque<std::pair<uint32_t, uint32_t>> probe_ids;  // (id, send time) of the last kDirectProbeIds direct probes
    RttWindow relay_rtt, direct_rtt;
    bool now_ever = false;  // rule 3b: the last now passed to this member's PathState / cap
    uint32_t last_now = 0;
    bool blocked_logged = false;       // "path <n> relay (blocked)" written in this room
    bool port_learned_logged = false;  // "path <n> direct port learned" written for the current server_ep
    bool diff_ip_logged = false;       // "path <n> direct probe from different ip" written for the current server_ep
    uint32_t probes = 0, answers = 0, sent = 0, received = 0;  // for the room-end line
    uint32_t last_rx_ms = 0;       // carrier clock when last authenticated datagram arrived from this member
    bool rx_ever = false;
    uint32_t last_game_rx_ms = 0;  // carrier clock when last kChanGame datagram arrived from this member
    bool game_rx_ever = false;
  };

  // ---- the carrier mutex ----
  mutable std::mutex mu;
  std::array<uint8_t, 16> ticket{};
  enum class Hello { kHello0Due, kWaitCookie, kWaitOk, kOk } hello = Hello::kHello0Due;
  std::array<uint8_t, 16> cookie{};
  uint32_t counter = 0;      // the last HELLO1's counter under this ticket (0: none yet)
  // F3: the first HELLO1 counter of the current epoch (since the last SetTicket and the last COOKIE); a HELLO_OK counts
  // when its counter lies in [epoch_first, counter]
  uint32_t epoch_first = 1;
  uint32_t hello_at = 0;     // when the last HELLO0 / HELLO1 left
  // F10 / G2: when the last COOKIE-triggered HELLO1 left (resends and keep-alives do not move it; SetTicket clears it):
  // the next COOKIE-triggered HELLO1 waits until kRetryMs after it
  uint32_t cookie_hello1_at = 0;
  bool cookie_hello1_ever = false;
  bool cookie_hello_due = false;  // F10: a COOKIE arrived inside the window: its HELLO1 leaves when the window ends
  // G1: a HELLO_OK of the current epoch arrived (cleared by each COOKIE and SetTicket). While it has not, the HELLO1 is
  // resent every kRetryMs, also in kOk (PING runs on); after it, the 10 s keep-alive
  bool epoch_ok = false;
  uint32_t ping_at = 0;      // when the last PING left
  bool ping_ever = false;
  uint32_t last_server_rx_ms = 0;  // carrier clock when last COOKIE / HELLO_OK / PONG arrived from server
  bool server_rx_ever = false;
  RttWindow server_rtt;
  bool room = false;
  wire::Token token{};
  std::map<uint32_t, Member> members;  // without our own number
  SendCap total_cap{kDirectCapTotal, kDirectCapWindowMs};  // every direct probe to every member (F2)
  bool total_now_ever = false;  // rule 3b for the carrier-wide cap
  uint32_t total_last_now = 0;
  uint32_t probe_at = 0;
  bool probe_ever = false;
  uint32_t probe_id = 0;
  uint32_t walk_from = 0;  // P6-R23: the member number each wake's walk starts at (the next present one, wrapping)
  uint32_t ping_line_at = 0;  // the room's last "ping <n> ..." lines (or its start)
  struct HeldRelay {
    uint32_t at;
    wire::Relay relay;
  };
  std::deque<HeldRelay> held;
  CarrierCounters c;
  std::vector<std::string> pending_lines;  // lines from game-thread calls, logged by the next tick
  uint32_t full_logged_at = 0;
  bool full_ever_logged = false;
  uint32_t in_full_logged = 0, out_full_logged = 0;
  // Match-wait Task 4 (D4, D6): per destination member, the last kMaxRepeats inputs sent to it (oldest first, frames
  // rising: an input not above the newest is sent but not kept, Task 8a m1) with their one match id and one sender id
  // (review F1). Emptied by ClearRoom, Stop and a SetRoom that is not `same`; K == 0 empties that member's.
  struct SendHistory {
    uint64_t match_id = 0;
    uint64_t sender = 0;
    std::vector<Bytes> inputs;
  };
  std::map<uint32_t, SendHistory> histories;
  // Spectator smoothness: staggered plain 0x29D resends (25 ms after primary, wire-compatible with 0.4.23/0.4.24).
  static constexpr uint32_t kSpectatorResendDelayMs = 25u;
  static constexpr size_t kMaxSpectatorResends = 64u;
  static constexpr size_t kSpectatorDedupeWindow = 8u;
  struct PendingSpectatorResend {
    uint32_t due_ms = 0;
    uint32_t to_number = 0;
    Bytes payload;
  };
  struct SpectatorDedupe {
    std::deque<std::pair<uint32_t, uint32_t>> recent;  // (stream_key, block_seq)
    bool NoteIfNew(uint32_t stream_key, uint32_t block_seq) {
      const std::pair<uint32_t, uint32_t> key{stream_key, block_seq};
      for (const auto& entry : recent) {
        if (entry == key) return false;
      }
      recent.push_back(key);
      if (recent.size() > kSpectatorDedupeWindow) recent.pop_front();
      return true;
    }
  };
  std::deque<PendingSpectatorResend> spec_resends;
  std::map<uint32_t, SpectatorDedupe> spec_dedupe;
  // Room-keepalive resilience: staggered plain 0x15 (type-5) resends (+150 ms, +350 ms) so 20% UDP loss cannot drop
  // 5 consecutive 4-second keepalives and trigger retail's 20s sub_8242DFE8 eviction.
  static constexpr uint32_t kKeepaliveResend1Ms = 150u;
  static constexpr uint32_t kKeepaliveResend2Ms = 350u;
  static constexpr size_t kMaxKeepaliveResends = 128u;
  struct PendingKeepaliveResend {
    uint32_t due_ms = 0;
    uint32_t to_number = 0;
    Bytes payload;
    bool join = false;
  };
  std::deque<PendingKeepaliveResend> keepalive_resends;
  // The join request and accept (rpo_match.h IsJoinPacket) leave again after these times, by the same queue; the receiving
  // carrier hands the game the first copy only. All within the joiner's 10 s, and before its player would try again.
  static constexpr std::array<uint32_t, 4> kJoinResendMs = {200u, 500u, 1000u, 2000u};
  static constexpr size_t kJoinSeenMax = 32u;
  std::deque<std::pair<uint32_t, Bytes>> join_seen;  // (from, bytes) of the last ones the game got; under mu
  uint32_t bad_logged_at = 0;  // D14: when the last "bundle refused from <n>" line was queued
  bool bad_ever_logged = false;
  uint32_t forged_logged_at = 0;  // the same for "input refused: member <n> named another player"
  bool forged_ever_logged = false;

  // Pre-join ping probe (Feature 3): joiner active probe + creator responder rate-limit / hole-punch table.
  // Never touches `members`, `room`, `token`, `in`, or `table`.
  static constexpr uint32_t kPreProbeReplyLimit = 30u;
  static constexpr uint32_t kPreProbeWindowMs = 1000u;
  static constexpr uint32_t kPreProbePunchMaxPerToken = 2u;
  // A punch's probe id: no probe has it, so the joiner takes it for no answer. With the probe's own id it counted as that
  // probe's direct answer, timed over the server on the way out and direct on the way back.
  static constexpr uint32_t kPreProbePunchId = 0xFFFFFFFFu;
  static constexpr uint32_t kPreProbePunchTtlMs = 10000u;
  static constexpr size_t kPreProbePunchTableMax = 64u;
  static constexpr size_t kPreProbeTableMax = 4u;
  struct PreProbeState {
    bool active = false;
    bool has_result = false;
    PreJoinProbeResult result{};
    uint32_t host_number = 0;
    Endpoint host_ep{};
    bool host_usable = false;
    wire::Token token{};
    uint64_t seq = 0;
    PreJoinProbePlanner planner;
  };
  struct HolePunchEntry {  // a probe token the server relayed to us
    wire::Token token{};
    uint32_t sent = 0;  // punches
    uint32_t last_ms = 0;
  };
  std::vector<PreProbeState> pre_probes;
  uint64_t pre_probe_seq = 0;
  // One cap each, so that probes nobody was granted cannot use up the answers of the joiners.
  SendCap pre_probe_relay_cap{kPreProbeReplyLimit, kPreProbeWindowMs};     // relayed by the server
  SendCap pre_probe_direct_cap{kPreProbeReplyLimit, kPreProbeWindowMs};    // direct, with a token the server relayed
  SendCap pre_probe_stranger_cap{kPreProbeReplyLimit, kPreProbeWindowMs};  // direct, before its relayed probe or junk
  std::deque<HolePunchEntry> pre_probe_punches;

  // ---- the rings ----
  std::mutex in_mu;
  std::deque<std::pair<uint32_t, Bytes>> in;  // (from, payload)
  // Match-wait Task 4, under in_mu (D1, D5): which input frames entered the ring, and the carrier's own arrival
  // sequence number (+1 per Note that returned true; never reset; WaitInput compares it).
  match::ArrivalTable table;
  uint32_t arrival_seq = 0;
  // ---- the arrival signal (D7) ----
  uint32_t last_seen = 0;  // WaitInput's last returned sequence number: the main thread only
#if defined(_WIN32)
  HANDLE arrived = nullptr;     // auto-reset: set every time arrival_seq rises, after in_mu is released
  HANDLE wait_timer = nullptr;  // high-resolution when the system has it
#else
  int arrived = -1;  // eventfd, auto-reset by posix::Consume after a wait
#endif

  ~Impl() {
#if defined(_WIN32)
    if (arrived) CloseHandle(arrived);
    if (wait_timer) CloseHandle(wait_timer);
#else
    if (arrived >= 0) close(arrived);
#endif
  }

  void SignalArrival() {  // any thread, in_mu released (mu may be held: setting an event does not block)
#if defined(_WIN32)
    if (arrived) SetEvent(arrived);
#else
    if (arrived >= 0) np::posix::Signal(arrived);
#endif
  }

  // The main thread, no carrier lock held: until the event is set or `left` has passed (a stale event ends it early;
  // WaitInput then waits again for the remainder).
  void WaitArrival(std::chrono::microseconds left) {
    const int64_t us = left.count();
#if defined(_WIN32)
    const DWORD guard_ms = DWORD(us / 1000 + 100);  // the timer ends the wait; this bound only guards it
    if (wait_timer) {
      LARGE_INTEGER due;
      due.QuadPart = -us * 10;  // relative, 100 ns units
      if (SetWaitableTimer(wait_timer, &due, 0, nullptr, nullptr, FALSE)) {
        HANDLE hs[2] = {arrived, wait_timer};
        if (arrived) {
          WaitForMultipleObjects(2, hs, FALSE, guard_ms);
        } else {
          WaitForSingleObject(wait_timer, guard_ms);
        }
        CancelWaitableTimer(wait_timer);
        return;
      }
      // The timer was not set (Task 8a m5): the wait below, as without a timer.
    }
    if (arrived) {
      WaitForSingleObject(arrived, DWORD((us + 999) / 1000));
    } else {
      Sleep(DWORD((us + 999) / 1000));
    }
#else
    // Linux poll timeouts and sleeps run on high-resolution timers, so no timer object is needed (np_session.cpp)
    const timespec t{time_t(us / 1000000), long(us % 1000000) * 1000};
    if (arrived >= 0) {
      pollfd w{arrived, POLLIN, 0};
      if (ppoll(&w, 1, &t, nullptr) > 0) np::posix::Consume(arrived);  // auto-reset, as the Windows wait
    } else {
      clock_nanosleep(CLOCK_MONOTONIC, 0, &t, nullptr);
    }
#endif
  }

  // Under mu: true when `from` may not speak for `sender` (CarrierConfig::owns_sender): counted, at most one line a second.
  bool RefuseSenderLocked(uint32_t from, uint64_t sender, uint32_t now) {
    if (!cfg.owns_sender || cfg.owns_sender(from, sender)) return false;
    ++c.input_forged;
    if (!forged_ever_logged || uint32_t(now - forged_logged_at) >= 1000) {
      pending_lines.push_back("input refused: member " + std::to_string(from) + " named another player");
      forged_logged_at = now;
      forged_ever_logged = true;
    }
    return true;
  }

  // D5: a chan 0 payload from member `from` (RELAY or DIRECT) into the inbound ring. Under mu. The invariant (review
  // F5): `in` has one producer path set, this function, and every caller of it holds mu, so no other writer can add to
  // the ring between the pieces of one datagram: there the ring can only shrink (RecvForGame, RecvInputForGame), never
  // grow, and a slot the two-free test saw for the primary stays free. in_mu is taken once per datagram (E8) for cost,
  // not for safety. A plain payload enters as today and, when it is an input, is noted. A refused
  // bundle: nothing enters, bundles_bad += 1. A good bundle: each repeat, oldest first, only while the ring has two
  // free slots (a repeat never takes the primary's slot) and only when Note says it is news; then the primary, always
  // (ring full: in_full, nothing noted). A frame is noted only once its bytes are in the ring, and the ring gets plain
  // input bytes only (never a bundle header). True when the primary entered the ring: the caller then counts its
  // per-datagram counters; delivered counts here, once per datagram.
  bool DeliverGameLocked(uint32_t from, std::span<const uint8_t> payload, uint32_t now) {
    // Post-match ready-up peer signal (0xFFB2, rpo_ready.h): never enters DOA4's inbound ring.
    if (payload.size() >= 2 && payload[0] == 0xFFu && payload[1] == 0xB2u) {
      if (cfg.on_ready) cfg.on_ready(from, payload);
      return false;
    }
    // Lobby rollback capability peer signal (0xFFB3, rpo_rollback.h): never enters DOA4's inbound ring.
    if (payload.size() >= 2 && payload[0] == 0xFFu && payload[1] == 0xB3u) {
      if (cfg.on_rb_cap) cfg.on_rb_cap(from, payload);
      return false;
    }
    // The in-match desync check's digest (0xFFB4, rpo_desync.h): never enters DOA4's inbound ring.
    if (payload.size() >= 2 && payload[0] == 0xFFu && payload[1] == 0xB4u) {
      if (cfg.on_desync) cfg.on_desync(from, payload);
      return false;
    }
    bool primary_in = false, raised = false;
    if (!match::IsBundle(payload)) {
      if (const auto sender = match::InputSender(payload); sender && RefuseSenderLocked(from, *sender, now)) return false;
      const bool join = match::IsJoinPacket(payload);
      if (join && std::any_of(join_seen.begin(), join_seen.end(), [&](const auto& seen) {
            return seen.first == from && std::equal(seen.second.begin(), seen.second.end(), payload.begin(), payload.end());
          })) {
        ++c.join_dups;
        return false;
      }
      std::lock_guard<std::mutex> l(in_mu);
      if (in.size() >= kRing) {
        ++c.in_full;
        return false;
      }
      in.emplace_back(from, Bytes(payload.begin(), payload.end()));
      if (join) {
        if (join_seen.size() >= kJoinSeenMax) join_seen.pop_front();
        join_seen.emplace_back(in.back());
      }
      ++c.delivered;
      primary_in = true;
      const auto info = match::ParseInput(payload);
      if (info && table.Note(from, *info)) {
        ++arrival_seq;
        raised = true;
      }
    } else {
      auto u = match::UnpackBundle(payload);
      if (!u) {
        ++c.bundles_bad;
        if (!bad_ever_logged || uint32_t(now - bad_logged_at) >= 1000) {  // D14: at most one line a second
          pending_lines.push_back("bundle refused from " + std::to_string(from));
          bad_logged_at = now;
          bad_ever_logged = true;
        }
        return false;
      }
      // UnpackBundle refused a bundle whose pieces name two senders: the primary's is every piece's.
      if (const auto sender = match::InputSender(u->primary); sender && RefuseSenderLocked(from, *sender, now)) return false;
      std::lock_guard<std::mutex> l(in_mu);
      for (Bytes& rep : u->repeats) {
        if (in.size() + 2 > kRing) break;  // fewer than two free slots: this and every later repeat are skipped
        const auto info = match::ParseInput(rep);  // UnpackBundle checked every piece
        if (info && table.Note(from, *info)) {
          in.emplace_back(from, std::move(rep));
          ++c.repeats_used;
          ++arrival_seq;
          raised = true;
        } else {
          ++c.repeats_dup;
        }
      }
      if (in.size() >= kRing) {
        ++c.in_full;
      } else {
        const auto info = match::ParseInput(u->primary);
        in.emplace_back(from, std::move(u->primary));
        ++c.delivered;
        primary_in = true;
        if (info && table.Note(from, *info)) {
          ++arrival_seq;
          raised = true;
        }
      }
    }
    if (raised) SignalArrival();
    return primary_in;
  }
  // out_mu (ruling R95(a), F5): held across Transport::PushCarrier in DrainOut, so the game's datagrams keep their
  // order when the game thread and the I/O thread drain at once. PushCarrier makes no socket call (it queues under the
  // transport's carrier_mu and sets an event). Lock order: out_mu -> mu -> in_mu (SendFromGame's out_full count takes
  // mu under out_mu; DeliverGameLocked, ClearRoom and SetRoom take in_mu under mu; Stop, RecvForGame, RecvInputForGame,
  // InputArrived, LastInputSeq and WaitInput take in_mu alone); no path takes them in reverse. Rule: no code may call
  // into the carrier while holding the transport's carrier_mu (the transport never does: it drains its queue into a local copy
  // and sends after releasing it). Cost if wrong: the game thread waits while up to kRing pushes go out.
  struct Out {
    Endpoint to;  // the server (RELAY and the server's kinds) or a member's MEMBERS endpoint (DIRECT), F12
    Bytes bytes;
  };
  std::mutex out_mu;
  std::deque<Out> out;  // whole RELAY / DIRECT game datagrams with their destinations

  void Say(const std::string& line) const {
    if (log) log("carrier: " + line);
  }

  // Under mu: datagrams to send once mu is released (I/O thread: SendTo; game thread: PushCarrier).
  using Sends = std::vector<Out>;

  Bytes RelayBytes(uint32_t to, uint8_t chan, Bytes payload) const {  // under mu
    wire::Relay r;
    r.token = token;
    r.from = cfg.number;
    r.to = to;
    r.chan = chan;
    r.payload = std::move(payload);
    return wire::Encode(r);
  }

  Bytes DirectBytes(uint32_t to, uint8_t chan, Bytes payload) const {  // under mu; the same body as RELAY
    wire::Direct d;
    d.token = token;
    d.from = cfg.number;
    d.to = to;
    d.chan = chan;
    d.payload = std::move(payload);
    return wire::Encode(d);
  }

  void ToServer(Sends* s, Bytes b) const { s->push_back({cfg.server, std::move(b)}); }

  // Rule 3b: `now` was read under mu in this critical section; the clock is monotonic, so it is never older than the
  // last one handed to this member (an unsigned difference below 2^31). Under mu.
  static void MemberNow(Member& m, uint32_t now) {
    assert(!m.now_ever || uint32_t(now - m.last_now) < 0x80000000u);
    m.now_ever = true;
    m.last_now = now;
  }
  void TotalNow(uint32_t now) {
    assert(!total_now_ever || uint32_t(now - total_last_now) < 0x80000000u);
    total_now_ever = true;
    total_last_now = now;
  }

  // The room-end line of one member (rule 8). Under mu; into `lines`.
  static void EndLine(uint32_t n, const Member& m, std::vector<std::string>* lines) {
    lines->push_back("direct " + std::to_string(n) + ": switches " + std::to_string(m.path.Switches()) +
                     " fall-backs " + std::to_string(m.path.FallBacks()) + " probes " + std::to_string(m.probes) +
                     " answers " + std::to_string(m.answers) + " sent " + std::to_string(m.sent) + " received " +
                     std::to_string(m.received));
  }

  // A chan 1 DIRECT probe to member n (the caps allowed it). Under mu, `now` read under it.
  void SendDirectProbe(uint32_t n, Member& m, uint32_t now, Sends* s) {
    Bytes payload;
    const uint32_t id = ++probe_id;
    PutLe32(&payload, id);
    PutLe32(&payload, now);
    s->push_back({m.ep, DirectBytes(n, kChanProbe, std::move(payload))});
    m.cap.Record(now);
    total_cap.Record(now);
    m.probe_ids.emplace_back(id, now);
    while (m.probe_ids.size() > kDirectProbeIds) m.probe_ids.pop_front();
    ++m.probes;
    ++c.direct_probes_sent;
  }

  void SendHello0Locked(uint32_t now, Sends* s) {
    ToServer(s, wire::Encode(wire::Hello0{cfg.number}));
    ++c.hello0_sent;
    hello = Hello::kWaitCookie;
    hello_at = now;
  }

  void SendHello1Locked(uint32_t now, Sends* s) {
    wire::Hello1 h;
    h.number = cfg.number;
    h.cookie = cookie;
    h.counter = ++counter;
    h.mac = Hello1Mac(ticket, cfg.number, cookie, h.counter);
    ToServer(s, wire::Encode(h));
    ++c.hello1_sent;
    if (hello != Hello::kOk) hello = Hello::kWaitOk;
    hello_at = now;
    cookie_hello_due = false;  // this HELLO1 carries the latest cookie
  }

  // Held datagrams older than kHoldMs are dropped (HeldAgeMs: a stamp newer than `now` is age 0). Under mu.
  void ExpireLocked(uint32_t now) {
    while (!held.empty() && HeldAgeMs(now, held.front().at) >= kHoldMs) {
      held.pop_front();
      ++c.held_expired;
    }
    c.held = uint32_t(held.size());
  }

  // A RELAY from a member, to us, with the room's token and a fitting payload. Under mu.
  void AcceptLocked(const wire::Relay& r, uint32_t now, Sends* s) {
    auto note_rx = [&] {
      auto it = members.find(r.from);
      if (it != members.end()) {
        it->second.last_rx_ms = now;
        it->second.rx_ever = true;
      }
    };
    switch (r.chan) {
      case kChanGame:  // D5 (a held RELAY released by SetRoom comes here too)
        note_rx();
        if (auto it = members.find(r.from); it != members.end()) {
          it->second.last_game_rx_ms = now;
          it->second.game_rx_ever = true;
        }
        DeliverGameLocked(r.from, r.payload, now);
        return;
      case kChanProbe:  // answered on the path it arrived on (F5): RELAY
        note_rx();
        ToServer(s, RelayBytes(r.from, kChanAnswer, r.payload));
        ++c.probe_answers_sent;
        return;
      case kChanAnswer: {  // the relay window only; never the path state (F4)
        const uint32_t rtt = now - GetLe32(r.payload, 4);
        if (rtt > kMaxRttMs) return;
        auto it = members.find(r.from);
        if (it == members.end()) return;
        it->second.last_rx_ms = now;
        it->second.rx_ever = true;
        it->second.relay_rtt.Add(rtt);
        ++c.probe_answers;
        return;
      }
      default:
        return;  // PayloadFits refused every other channel before this
    }
  }

  void DirectLocked(const Endpoint& from, std::span<const uint8_t> d, uint32_t now, Sends* s,
                    std::vector<std::string>* lines);
  void PreProbeLocked(const Endpoint& from, std::span<const uint8_t> d, uint32_t now, Sends* s);
  void PrePongLocked(const Endpoint& from, std::span<const uint8_t> d, uint32_t now);
  std::vector<PreProbeState>::iterator FindPreProbeLocked(wire::Token tok);
  void EmitDuePreProbeLocked(PreProbeState& st, uint32_t now, Sends* s);
  void ErasePreProbeLocked(wire::Token tok);
  void OnDatagram(const Endpoint& from, std::span<const uint8_t> d);
  void OnTick();
  void Flush(const Sends& s) {  // I/O thread, mu released
    for (const Out& o : s)
      if (!o.bytes.empty()) transport.SendTo(o.to, o.bytes);
  }
  void Push(const Sends& s) {  // any thread, mu released
    for (const Out& o : s)
      if (!o.bytes.empty()) transport.PushCarrier(o.to, o.bytes);
  }
  void DrainOut() {  // any thread: the outbound ring into the transport's queue, in order, until it refuses
    std::lock_guard<std::mutex> l(out_mu);
    while (!out.empty()) {
      if (!transport.PushCarrier(out.front().to, out.front().bytes)) break;
      out.pop_front();
    }
  }
};

// ---- the I/O thread ----

// A DIRECT (kind 8), examined before the server-source test (Task 24b rule 5, F7). Under mu.
void Carrier::Impl::DirectLocked(const Endpoint& from, std::span<const uint8_t> d, uint32_t now, Sends* s,
                                 std::vector<std::string>* lines) {
  if (cfg.block_direct) {  // DOA4_RPO_BLOCK_DIRECT: dropped, answered by nothing, never counted as an answer
    ++c.direct_blocked;
    const auto x = wire::DecodeDirect(d);
    if (x && room && x->token == token) {
      auto it = members.find(x->from);
      if (it != members.end() && !it->second.blocked_logged) {
        it->second.blocked_logged = true;
        lines->push_back("path " + std::to_string(x->from) + " relay (blocked)");
      }
    }
    return;
  }
  if (d[4] != wire::kUdpVersion) {
    ++c.drop_malformed;
    return;
  }
  if (d.size() > wire::kRelayHeader + wire::kMaxGamePayload) {
    ++c.drop_payload;
    return;
  }
  const auto x = wire::DecodeDirect(d);
  if (!x) {
    ++c.drop_malformed;
    return;
  }
  if (!room) {
    ++c.drop_no_room;
    return;
  }
  if (x->token != token) {
    ++c.drop_token;
    return;
  }
  if (x->to != cfg.number) {
    ++c.drop_to;
    return;
  }
  if (x->from == cfg.number) {  // a self-echo (hairpin, loopback)
    ++c.drop_from;
    return;
  }
  auto it = members.find(x->from);
  if (it == members.end()) {  // never held: D21 holds RELAY only
    ++c.drop_from;
    return;
  }
  Member& m = it->second;
  if (!m.path.EndpointUsable()) {
    ++c.direct_drop_unusable;
    return;
  }
  if (!(from == m.ep)) {
    // Symmetric-NAT peer port learning: while on kRelay, an authenticated direct probe from another non-zero port on
    // the member's server-reported IP updates the active direct endpoint so our answer and probes hit their NAT
    // pinhole. Never runs while already kDirect, for non-probes, for invalid payloads, or for a different IP.
    const bool can_learn_port = m.path.Current() == Path::kRelay && x->chan == kChanProbe && x->PayloadFits() &&
                                from.ip == m.server_ep.ip && from.port != 0;
    if (!can_learn_port) {
      if (m.path.Current() == Path::kRelay && x->chan == kChanProbe && x->PayloadFits() &&
          from.ip != m.server_ep.ip && !m.diff_ip_logged) {
        m.diff_ip_logged = true;
        lines->push_back("path " + std::to_string(x->from) + " direct probe from different ip");
      }
      ++c.direct_drop_source;
      return;
    }
    MemberNow(m, now);
    m.direct_rtt = RttWindow{};
    m.probe_ids.clear();
    m.path.OnIntroduced(from, true, now);
    m.ep = from;
    if (!m.port_learned_logged) {
      m.port_learned_logged = true;
      lines->push_back("path " + std::to_string(x->from) + " direct port learned");
    }
  }
  if (!x->PayloadFits()) {
    ++c.drop_payload;
    return;
  }
  switch (x->chan) {
    case kChanGame:  // F8: whatever our own path to that member is; D5: the DIRECT counters once, for the primary
      m.last_rx_ms = now;
      m.rx_ever = true;
      m.last_game_rx_ms = now;
      m.game_rx_ever = true;
      if (DeliverGameLocked(x->from, x->payload, now)) {
        ++c.direct_received;
        ++m.received;
        m.path.OnDirectTraffic(now);
      }
      return;
    case kChanProbe:  // answered on the path it arrived on (F5): DIRECT to its MEMBERS endpoint, not capped (F14)
      m.last_rx_ms = now;
      m.rx_ever = true;
      s->push_back({m.ep, DirectBytes(x->from, kChanAnswer, x->payload)});
      ++c.probe_answers_sent;
      return;
    case kChanAnswer: {  // only an answer to an unanswered direct probe of ours counts (F4)
      const uint32_t id = GetLe32(x->payload, 0);
      auto p = std::find_if(m.probe_ids.begin(), m.probe_ids.end(), [id](const auto& e) { return e.first == id; });
      if (p == m.probe_ids.end()) {
        ++c.direct_drop_unsolicited;
        return;
      }
      const uint32_t sent_at = p->second;
      m.probe_ids.erase(p);  // an id counts once
      m.last_rx_ms = now;
      m.rx_ever = true;
      m.direct_rtt.Add(now - sent_at);  // the stored send time, not the echoed t_ms
      ++c.direct_answers;
      ++m.answers;
      MemberNow(m, now);
      const uint32_t switches = m.path.Switches();
      m.path.OnDirectAnswer(now);
      if (m.path.Switches() != switches) {
        ++c.switches;
        lines->push_back("path " + std::to_string(x->from) + " direct (3 answers)");
      }
      return;
    }
    default:
      return;  // PayloadFits refused every other channel before this
  }
}

std::vector<Carrier::Impl::PreProbeState>::iterator Carrier::Impl::FindPreProbeLocked(wire::Token tok) {
  return std::find_if(pre_probes.begin(), pre_probes.end(), [&](const PreProbeState& st) { return st.token == tok; });
}

void Carrier::Impl::ErasePreProbeLocked(wire::Token tok) {
  const auto it = FindPreProbeLocked(tok);
  if (it != pre_probes.end()) pre_probes.erase(it);
}

void Carrier::Impl::EmitDuePreProbeLocked(PreProbeState& st, uint32_t now, Sends* s) {
  if (!st.active) return;
  if (const auto id = st.planner.TakeDueProbe(now)) {
    wire::PreProbe pp;
    pp.probe_token = st.token;
    pp.from = cfg.number;
    pp.to = st.host_number;
    pp.id = *id;
    pp.t_ms = now;
    // peer_ip = 0, peer_port = 0 so udpside stamps our registered endpoint on relay.
    const Bytes bytes = wire::Encode(pp);
    ToServer(s, bytes);
    if (st.host_usable) s->push_back({st.host_ep, bytes});
  }
  const PreJoinProbeResult res = st.planner.Tick(now);
  if (res.done) {
    st.result = res;
    st.has_result = true;
    st.active = false;
  }
}

void Carrier::Impl::PreProbeLocked(const Endpoint& from, std::span<const uint8_t> d, uint32_t now, Sends* s) {
  if (d[4] != wire::kUdpVersion || d.size() != 44) {
    ++c.drop_malformed;
    return;
  }
  const auto p = wire::DecodePreProbe(d);
  if (!p) {
    ++c.drop_malformed;
    return;
  }
  if (p->to != cfg.number || p->from == 0 || p->from == cfg.number || p->probe_token == wire::Token{}) {
    ++c.pre_probes_dropped;
    return;
  }
  std::erase_if(pre_probe_punches,
                [&](const HolePunchEntry& e) { return HeldAgeMs(now, e.last_ms) >= kPreProbePunchTtlMs; });
  auto known = std::find_if(pre_probe_punches.begin(), pre_probe_punches.end(),
                            [&](const HolePunchEntry& e) { return e.token == p->probe_token; });
  const bool relayed = from == cfg.server;
  SendCap& cap = relayed                              ? pre_probe_relay_cap
                 : known != pre_probe_punches.end() ? pre_probe_direct_cap
                                                      : pre_probe_stranger_cap;
  if (!cap.Allow(now)) {
    ++c.pre_probes_dropped;
    return;
  }
  cap.Record(now);
  const Bytes pong = wire::Encode(wire::PrePong{p->probe_token, cfg.number, p->from, p->id, p->t_ms});
  if (pong.empty()) {
    ++c.pre_probes_dropped;
    return;
  }
  s->push_back({from, pong});
  if (relayed) {
    if (known == pre_probe_punches.end()) {
      if (pre_probe_punches.size() >= kPreProbePunchTableMax) pre_probe_punches.pop_front();
      known = pre_probe_punches.insert(pre_probe_punches.end(), HolePunchEntry{p->probe_token, 0u, now});
    }
    known->last_ms = now;
    // Two-way NAT hole punch: on server-relayed probes carrying a usable peer endpoint, send up to 2 direct
    // KindPrePong packets per probe_token so our NAT opens a pinhole for the joiner's direct probes.
    const Endpoint peer_ep{p->peer_ip, p->peer_port};
    if (known->sent < kPreProbePunchMaxPerToken && EndpointUsable(peer_ep, cfg.allow_private)) {
      ++known->sent;
      s->push_back({peer_ep, wire::Encode(wire::PrePong{p->probe_token, cfg.number, p->from, kPreProbePunchId, p->t_ms})});
    }
  }
  ++c.pre_probes_answered;
}

void Carrier::Impl::PrePongLocked(const Endpoint& from, std::span<const uint8_t> d, uint32_t now) {
  if (d[4] != wire::kUdpVersion || d.size() != 38) {
    ++c.drop_malformed;
    return;
  }
  const auto p = wire::DecodePrePong(d);
  if (!p) {
    ++c.drop_malformed;
    return;
  }
  const auto it = FindPreProbeLocked(p->probe_token);
  if (it == pre_probes.end() || !it->active) return;
  if (p->from != it->host_number || p->to != cfg.number) return;
  PreJoinProbeResult res{};
  if (from == cfg.server) {
    res = it->planner.OnRelayReply(p->id, now);
  } else if (it->host_usable && from.ip == it->host_ep.ip && from.port != 0) {
    // The token (128 random bits, known to the server and the two of us) names the sender. The port may differ from the one
    // the server saw: the host's NAT gave us another. From here on the direct probes go where the host's packets come from.
    it->host_ep.port = from.port;
    res = it->planner.OnDirectReply(p->id, now);
  } else {
    return;
  }
  if (res.done) {
    it->result = res;
    it->has_result = true;
    it->active = false;
  }
}

void Carrier::Impl::OnDatagram(const Endpoint& from, std::span<const uint8_t> d) {
  Sends s;
  std::vector<std::string> lines;
  {
    std::lock_guard<std::mutex> l(mu);
    const uint32_t now = Now();  // rule 3b: under mu
    if (d[5] == wire::kKindDirect) {  // F7: before the server-source test
      DirectLocked(from, d, now, &s, &lines);
    } else if (d[5] == wire::kKindPreProbe) {
      PreProbeLocked(from, d, now, &s);
    } else if (d[5] == wire::kKindPrePong) {
      PrePongLocked(from, d, now);
    } else if (!(from == cfg.server)) {
      ++c.drop_source;
      return;
    } else if (d[4] != wire::kUdpVersion) {
      ++c.drop_malformed;
      return;
    } else {
      switch (d[5]) {
        case wire::kKindCookie: {
          const auto m = wire::DecodeCookie(d);
          if (!m) {
            ++c.drop_malformed;
            return;
          }
          ++c.cookies;
          last_server_rx_ms = now;
          server_rx_ever = true;
          cookie = m->cookie;
          epoch_first = counter + 1;  // F3: a new epoch; the next HELLO1 is its first
          epoch_ok = false;           // G1: its HELLO1 is resent every kRetryMs until its HELLO_OK
          // the first cookie of a ticket moves the hello on; a later one (kOk) leaves PING running (F10(b), R95(b))
          if (hello == Hello::kHello0Due || hello == Hello::kWaitCookie) hello = Hello::kWaitOk;
          // F10(a): at most one COOKIE-triggered HELLO1 per kRetryMs; inside the window the HELLO1 waits for its end
          if (!cookie_hello1_ever || uint32_t(now - cookie_hello1_at) >= kRetryMs) {
            SendHello1Locked(now, &s);
            cookie_hello1_at = now;
            cookie_hello1_ever = true;
          } else {
            cookie_hello_due = true;
          }
          break;
        }
        case wire::kKindHelloOk: {
          const auto m = wire::DecodeHelloOk(d);  // ip/port: this player as the server sees it; never logged
          if (!m) {
            ++c.drop_malformed;
            return;
          }
          // F3: any HELLO1 of the current epoch counts (an answer slower than the 1 s resend is still an answer); a
          // counter from an earlier epoch (before the last SetTicket or COOKIE) or above the last sent does not
          if (counter == 0 || m->counter < epoch_first || m->counter > counter || hello == Hello::kHello0Due ||
              hello == Hello::kWaitCookie) {
            ++c.drop_kind;  // not an answer to a HELLO1 of this epoch: not ours to act on
            return;
          }
          ++c.hello_oks;
          last_server_rx_ms = now;
          server_rx_ever = true;
          if (hello != Hello::kOk) lines.push_back("registered with the server (hello " + std::to_string(counter) + ")");
          hello = Hello::kOk;
          epoch_ok = true;  // G1: the 10 s keep-alive from here
          break;
        }
        case wire::kKindPong: {
          const auto m = wire::DecodeUdpPong(d);
          if (!m) {
            ++c.drop_malformed;
            return;
          }
          const uint32_t rtt = now - m->t_ms;
          if (!ping_ever || rtt > kMaxRttMs) {
            ++c.drop_kind;
            return;
          }
          ++c.pongs;
          last_server_rx_ms = now;
          server_rx_ever = true;
          server_rtt.Add(rtt);
          break;
        }
        case wire::kKindRelay: {
          if (d.size() > wire::kRelayHeader + wire::kMaxGamePayload) {
            ++c.drop_payload;
            return;
          }
          const auto r = wire::DecodeRelay(d);
          if (!r) {
            ++c.drop_malformed;
            return;
          }
          if (!r->PayloadFits()) {
            ++c.drop_payload;
            return;
          }
          if (!room) {
            ++c.drop_no_room;
            return;
          }
          if (r->token != token) {
            ++c.drop_token;
            return;
          }
          if (r->to != cfg.number) {
            ++c.drop_to;
            return;
          }
          if (r->from == cfg.number) {
            ++c.drop_from;
            return;
          }
          if (members.count(r->from) == 0) {  // D21: not yet a member; held for a MEMBERS that names it
            ExpireLocked(now);
            if (held.size() >= kMaxHeld) {
              ++c.held_overflow;
              return;
            }
            held.push_back({now, *r});
            c.held = uint32_t(held.size());
            return;
          }
          AcceptLocked(*r, now, &s);
          break;
        }
        default:
          ++c.drop_kind;  // HELLO0, HELLO1, PING (client kinds), unknown kinds
          return;
      }
    }
  }
  for (const auto& line : lines) Say(line);
  Flush(s);
}

void Carrier::Impl::OnTick() {
  Sends s;
  std::vector<std::string> lines;
  {
    std::lock_guard<std::mutex> l(mu);
    const uint32_t now = Now();  // rule 3b: under mu, used only in this critical section
    lines.swap(pending_lines);
    // F10(a): the HELLO1 of a COOKIE that came inside the window, once the window ended (it carries the latest cookie)
    if (cookie_hello_due && uint32_t(now - cookie_hello1_at) >= kRetryMs) {
      SendHello1Locked(now, &s);
      cookie_hello1_at = now;
    }
    switch (hello) {
      case Hello::kHello0Due:
        SendHello0Locked(now, &s);
        break;
      case Hello::kWaitCookie:
        if (uint32_t(now - hello_at) >= kRetryMs) SendHello0Locked(now, &s);
        break;
      case Hello::kWaitOk:
        if (uint32_t(now - hello_at) >= kRetryMs) SendHello1Locked(now, &s);
        break;
      case Hello::kOk:
        // G1: until this epoch's HELLO_OK the HELLO1 is resent every kRetryMs (the server refreshes a registration only
        // on an accepted HELLO1, never on PING); then the 10 s keep-alive
        if (uint32_t(now - hello_at) >= (epoch_ok ? kHelloEveryMs : kRetryMs)) SendHello1Locked(now, &s);
        break;
    }
    if (hello == Hello::kOk && (!ping_ever || uint32_t(now - ping_at) >= kPingEveryMs)) {
      wire::UdpPing p;
      p.number = cfg.number;
      p.t_ms = now;
      p.mac = UdpPingMac(ticket, cfg.number, now);
      ToServer(&s, wire::Encode(p));
      ++c.pings_sent;
      ping_at = now;
      ping_ever = true;
    }
    for (PreProbeState& st : pre_probes) EmitDuePreProbeLocked(st, now, &s);
    if (room && !members.empty()) {
      // Task 24b rule 4, per member on every wake: OnTick first (the fall-back); the 250 ms path probe (RELAY to the
      // server on kRelay, uncounted; DIRECT on kDirect, counted, a refusal skips it); on kRelay a due direct probe when
      // both caps allow it (a refusal leaves the slot due)
      const bool path_probe = !probe_ever || uint32_t(now - probe_at) >= kProbeEveryMs;
      TotalNow(now);
      // Fix round 1 (ruling P6-R23): the walk starts at member walk_from (or the next number after it, wrapping) so the
      // total cap's refusals do not always land on the same members. On a path-probe fire, the next walk starts at the
      // first member the total cap refused, else one further than this walk's start.
      auto first = members.lower_bound(walk_from);
      if (first == members.end()) first = members.begin();
      bool refused_any = false;
      uint32_t refused_first = 0;
      auto it = first;
      for (size_t visit = 0; visit < members.size(); ++visit, it = (std::next(it) == members.end() ? members.begin()
                                                                                                   : std::next(it))) {
        const uint32_t n = it->first;
        Member& m = it->second;
        const auto note_total_refusal = [&] {
          if (path_probe && !refused_any && !total_cap.Allow(now)) {
            refused_any = true;
            refused_first = n;
          }
        };
        MemberNow(m, now);
        const uint32_t fall_backs = m.path.FallBacks();
        m.path.OnTick(now);
        if (m.path.FallBacks() != fall_backs) {
          // Task 26 A1 (ruling P6-R29): the probes sent while DIRECT and their round trips are forgotten with the path,
          // so late answers to them neither switch back at once nor inflate PingMs(DIRECT) and the QoS answer
          m.probe_ids.clear();
          m.direct_rtt = RttWindow{};
          ++c.fall_backs;
          lines.push_back("path " + std::to_string(n) + " relay (no direct answer for 1500 ms)");
        }
        if (path_probe) {
          if (m.path.Current() == Path::kDirect) {
            if (m.cap.Allow(now) && total_cap.Allow(now)) {
              SendDirectProbe(n, m, now, &s);
            } else {
              ++c.direct_cap_refused;
              note_total_refusal();
            }
          } else {
            Bytes payload;
            PutLe32(&payload, ++probe_id);
            PutLe32(&payload, now);
            ToServer(&s, RelayBytes(n, kChanProbe, std::move(payload)));
            ++c.probes_sent;
          }
        }
        if (m.path.Current() == Path::kRelay && m.path.ShouldProbeDirect(now)) {
          if (m.cap.Allow(now) && total_cap.Allow(now)) {
            SendDirectProbe(n, m, now, &s);
            m.path.OnDirectProbeSent(now);
          } else {
            ++c.direct_cap_refused;
            note_total_refusal();
          }
        }
      }
      if (path_probe) {
        probe_at = now;
        probe_ever = true;
        auto after = std::next(first);
        walk_from = refused_any ? refused_first : (after == members.end() ? members.begin() : after)->first;
      }
      while (!spec_resends.empty() && static_cast<int32_t>(now - spec_resends.front().due_ms) >= 0) {
        PendingSpectatorResend r = std::move(spec_resends.front());
        spec_resends.pop_front();
        auto it = members.find(r.to_number);
        if (it == members.end()) continue;
        const bool direct = it->second.path.Current() == Path::kDirect;
        Bytes wire_bytes = direct ? DirectBytes(r.to_number, kChanGame, std::move(r.payload))
                                  : RelayBytes(r.to_number, kChanGame, std::move(r.payload));
        if (wire_bytes.empty()) continue;
        s.push_back({direct ? it->second.ep : cfg.server, std::move(wire_bytes)});
        if (direct) {
          ++c.direct_sent;
          ++it->second.sent;
        } else {
          ++c.relays_queued;
        }
        ++c.spectator_resends;
      }
      for (auto kr = keepalive_resends.begin(); kr != keepalive_resends.end();) {
        if (static_cast<int32_t>(now - kr->due_ms) < 0) {
          ++kr;
          continue;
        }
        PendingKeepaliveResend r = std::move(*kr);
        kr = keepalive_resends.erase(kr);
        auto mit = members.find(r.to_number);
        if (mit == members.end()) continue;
        const bool direct = mit->second.path.Current() == Path::kDirect;
        Bytes wire_bytes = direct ? DirectBytes(r.to_number, kChanGame, std::move(r.payload))
                                  : RelayBytes(r.to_number, kChanGame, std::move(r.payload));
        if (wire_bytes.empty()) continue;
        s.push_back({direct ? mit->second.ep : cfg.server, std::move(wire_bytes)});
        if (direct) {
          ++c.direct_sent;
          ++mit->second.sent;
        } else {
          ++c.relays_queued;
        }
        ++(r.join ? c.join_resends : c.keepalive_resends);
      }
    }
    if (room && uint32_t(now - ping_line_at) >= kPingLineEveryMs) {  // F13: both medians per member every 10 s
      for (const auto& [n, m] : members) {
        lines.push_back("ping " + std::to_string(n) + " relay " + MsText(m.relay_rtt.Median(PingTable::kMinAnswers)) +
                        " direct " + MsText(m.direct_rtt.Median(PingTable::kMinAnswers)) + " using " +
                        (m.path.Current() == Path::kDirect ? "direct" : "relay"));
        // Task 26 (P6-R24, rulings P6-R30 and P6-R33): the room-end line's counters so far, on a line of their own (a
        // game closed inside a room writes no room-end line; the ping line's readers are unchanged)
        lines.push_back("totals " + std::to_string(n) + ": switches " + std::to_string(m.path.Switches()) +
                        " fall-backs " + std::to_string(m.path.FallBacks()) + " probes " + std::to_string(m.probes) +
                        " answers " + std::to_string(m.answers) + " sent " + std::to_string(m.sent) + " received " +
                        std::to_string(m.received));
      }
      ping_line_at = now;
    }
    ExpireLocked(now);
    const uint32_t in_full_now = c.in_full, out_full_now = c.out_full;
    if ((in_full_now != in_full_logged || out_full_now != out_full_logged) &&
        (!full_ever_logged || uint32_t(now - full_logged_at) >= 1000)) {
      lines.push_back("queue full: " + std::to_string(in_full_now) + " incoming and " + std::to_string(out_full_now) +
                      " outgoing game datagrams dropped so far");
      in_full_logged = in_full_now;
      out_full_logged = out_full_now;
      full_logged_at = now;
      full_ever_logged = true;
    }
  }
  for (const auto& line : lines) Say(line);
  Flush(s);
  DrainOut();  // what the transport's queue refused earlier
}

// ---- Carrier ----

Carrier::Carrier() : impl_(std::make_unique<Impl>()) {}

Carrier::~Carrier() { Stop(); }

bool Carrier::Start(const CarrierConfig& config, Log log) {
  Impl& m = *impl_;
  if (m.started) return false;
  m.started = true;
  m.cfg = config;
  m.log = std::move(log);
  if (config.server.port == 0 || config.number == 0) {
    m.Say("not started: no server address or no player number");
    return false;
  }
  {
    std::lock_guard<std::mutex> l(m.mu);
    m.ticket = config.udp_ticket;
  }
  np::net::Config tc;
  tc.port = config.first_port;
  tc.exact_port = false;  // R88: the walk is the transport's own (from 7240: 7240, then any free port)
  tc.loopback = config.server.ip[0] == 127;
  tc.stun = !tc.loopback;
  tc.lan_broadcast = false;
  tc.upnp = false;
  tc.wifi_streaming = true;  // avoid Windows background Wi-Fi BSSID scan freezes (200-2000 ms) mid-match
  tc.log_mapped = false;  // R93 (F1): the STUN line names the NAT class, never this player's public address
  tc.sim = config.sim;    // match-wait Task 4 (D3): the transport's test simulator; "" = off
  tc.sim_seed = config.sim_seed;
  // D7: the arrival signal, made once, before the I/O thread can note anything; closed by ~Impl
#if defined(_WIN32)
  m.arrived = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  m.wait_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
  if (!m.wait_timer) {
    m.Say("high-resolution waitable timer unavailable (Windows error " + std::to_string(GetLastError()) +
          "); a plain waitable timer is used");
    m.wait_timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
  }
#else
  m.arrived = np::posix::CreateEvent();
#endif
  m.transport.on_carrier = [&m](const Endpoint& from, std::span<const uint8_t> d) { m.OnDatagram(from, d); };
  m.transport.on_tick = [&m](uint32_t) { m.OnTick(); };
  std::string error;
  Impl* self = &m;
  if (!m.transport.Start(tc, [self](const std::string& line) { self->Say(line); }, &error)) {
    m.Say("not started: the UDP socket could not be opened");  // the transport's error names ports: not logged
    return false;
  }
  m.running = true;
  m.Say("started (player " + std::to_string(config.number) + ")");
  return true;
}

void Carrier::Stop() {
  Impl& m = *impl_;
  if (!m.running.exchange(false)) return;
  m.transport.Stop();
  // D6, E8: the I/O thread is joined, nothing notes again; mu for the histories, then in_mu for the table, not nested
  {
    std::lock_guard<std::mutex> l(m.mu);
    m.histories.clear();
    m.spec_resends.clear();
    m.spec_dedupe.clear();
    m.keepalive_resends.clear();
    m.pre_probes.clear();
    m.pre_probe_punches.clear();
  }
  {
    std::lock_guard<std::mutex> l(m.in_mu);
    m.table.Clear();
  }
}

bool Carrier::Running() const { return impl_->running.load(); }

uint16_t Carrier::port() const { return impl_->transport.port(); }

void Carrier::SetTicket(const std::array<uint8_t, 16>& ticket) {
  Impl& m = *impl_;
  std::lock_guard<std::mutex> l(m.mu);
  // F4: the ticket in use again changes nothing (a redundant call must not restart the counter at 1: the server keeps
  // the last counter it accepted for a ticket and would refuse every HELLO1 up to it)
  if (ticket == m.ticket) return;
  m.ticket = ticket;
  m.counter = 0;
  m.epoch_first = 1;
  m.cookie = {};
  m.cookie_hello_due = false;
  m.cookie_hello1_ever = false;  // G2: the first COOKIE of the new ticket gets its HELLO1 at once
  m.epoch_ok = false;
  m.hello = Impl::Hello::kHello0Due;  // the next tick sends HELLO0; PING stops until the next HELLO_OK
  m.pending_lines.push_back("new ticket: hello again");
}

void Carrier::SetRoom(const wire::Members& members) {
  Impl& m = *impl_;
  Impl::Sends s;
  {
    std::lock_guard<std::mutex> l(m.mu);
    const uint32_t now = m.Now();  // F2, rule 3b: under mu, so no held stamp and no member's last now is newer
    m.ExpireLocked(now);
    const bool same = m.room && m.token == members.token;
    std::map<uint32_t, Endpoint> next;  // our own number gets no path state and is never probed
    for (const auto& mb : members.members)
      if (mb.number != m.cfg.number) next[mb.number] = Endpoint{mb.ip, mb.port};
    if (!same) {
      m.histories.clear();  // D6: another token, or no room: the send histories and the arrival table start empty
      m.spec_resends.clear();
      m.spec_dedupe.clear();
      m.keepalive_resends.clear();
      {
        std::lock_guard<std::mutex> l2(m.in_mu);  // mu -> in_mu
        m.table.Clear();
      }
      m.c.held_cleared += uint32_t(m.held.size());
      m.held.clear();
      for (const auto& [n, mm] : m.members) Impl::EndLine(n, mm, &m.pending_lines);
      m.members.clear();
      m.ping_line_at = now;
    } else {
      for (auto it = m.members.begin(); it != m.members.end();) {
        if (next.count(it->first) == 0) {
          Impl::EndLine(it->first, it->second, &m.pending_lines);
          m.spec_dedupe.erase(it->first);
          it = m.members.erase(it);
        } else {
          ++it;
        }
      }
    }
    m.room = true;
    m.token = members.token;
    for (const auto& [n, ep] : next) {
      auto [it, fresh] = m.members.try_emplace(n);
      Impl::Member& mm = it->second;
      const bool usable = EndpointUsable(ep, m.cfg.allow_private);
      if (!fresh && ep == mm.server_ep && usable == mm.path.EndpointUsable()) {
        continue;  // same MEMBERS endpoint again: keep active path and any learned peer port
      }
      if (!fresh && ep == mm.ep && usable == mm.path.EndpointUsable()) {
        mm.server_ep = ep;  // server caught up to the learned peer port: keep active path and RTT
        continue;
      }
      if (!fresh) {
        mm.direct_rtt = RttWindow{};  // F9: a changed endpoint forgets the direct path's round trips and probes
        mm.probe_ids.clear();
      }
      const bool was_direct = mm.path.Current() == Path::kDirect;
      Impl::MemberNow(mm, now);
      mm.path.OnIntroduced(ep, usable, now);
      mm.server_ep = ep;
      mm.ep = ep;
      mm.port_learned_logged = false;
      mm.diff_ip_logged = false;
      if (was_direct && mm.path.Current() == Path::kRelay) {
        ++m.c.fall_backs;
        m.pending_lines.push_back("path " + std::to_string(n) + " relay (new endpoint)");
      }
    }
    // D21: held datagrams whose `from` is now a member, in arrival order
    std::deque<Impl::HeldRelay> keep;
    for (auto& h : m.held) {
      if (m.members.count(h.relay.from) != 0) {
        m.AcceptLocked(h.relay, now, &s);
        ++m.c.held_released;
      } else {
        keep.push_back(std::move(h));
      }
    }
    m.held.swap(keep);
    m.c.held = uint32_t(m.held.size());
    std::string names;
    for (const auto& [n, mm] : m.members) names += (names.empty() ? "" : ", ") + std::to_string(n);
    m.pending_lines.push_back(std::string(same ? "room members again: " : "room set: ") +
                              (names.empty() ? "nobody else" : "players " + names));
  }
  m.Push(s);
}

void Carrier::ClearRoom() {
  Impl& m = *impl_;
  std::lock_guard<std::mutex> l(m.mu);
  if (!m.room) return;
  m.room = false;
  m.token = {};
  m.histories.clear();  // D6
  m.spec_resends.clear();
  m.spec_dedupe.clear();
  m.keepalive_resends.clear();
  {
    std::lock_guard<std::mutex> l2(m.in_mu);  // mu -> in_mu
    m.table.Clear();
  }
  for (const auto& [n, mm] : m.members) Impl::EndLine(n, mm, &m.pending_lines);
  m.members.clear();
  m.c.held_cleared += uint32_t(m.held.size());
  m.held.clear();
  m.c.held = 0;
  m.pending_lines.push_back("room left");
}

void Carrier::BeginPreJoinProbe(uint32_t host_number, np::rules::Endpoint host_ep, wire::Token probe_token) {
  Impl& m = *impl_;
  Impl::Sends s;
  {
    std::lock_guard<std::mutex> l(m.mu);
    if (!m.running.load() || host_number == 0 || probe_token == wire::Token{}) {
      if (probe_token != wire::Token{}) m.ErasePreProbeLocked(probe_token);
      return;
    }
    const uint32_t now = m.Now();
    auto it = m.FindPreProbeLocked(probe_token);
    if (it == m.pre_probes.end()) {
      if (m.pre_probes.size() >= Impl::kPreProbeTableMax) {
        auto victim = m.pre_probes.end();
        // Prefer evicting the oldest completed entry; otherwise evict the oldest active entry.
        for (auto cur = m.pre_probes.begin(); cur != m.pre_probes.end(); ++cur) {
          if (victim == m.pre_probes.end() || (!cur->active && victim->active) ||
              (cur->active == victim->active && cur->seq < victim->seq)) {
            victim = cur;
          }
        }
        it = victim;
      } else {
        m.pre_probes.emplace_back();
        it = std::prev(m.pre_probes.end());
      }
    }
    it->active = true;
    it->has_result = false;
    it->result = {};
    it->host_number = host_number;
    it->host_ep = host_ep;
    it->host_usable = EndpointUsable(host_ep, m.cfg.allow_private);
    it->token = probe_token;
    it->seq = ++m.pre_probe_seq;
    it->planner.Start(now);
    m.EmitDuePreProbeLocked(*it, now, &s);
  }
  m.Push(s);
}

PreJoinProbeResult Carrier::PollPreJoinProbe(wire::Token probe_token) {
  Impl& m = *impl_;
  std::lock_guard<std::mutex> l(m.mu);
  const auto it = m.FindPreProbeLocked(probe_token);
  if (it == m.pre_probes.end()) {
    return PreJoinProbeResult{true, PreJoinProbePlanner::kInvalidRttMs, PreJoinProbePlanner::kPathNone};
  }
  if (it->active) {
    const uint32_t now = m.Now();
    const PreJoinProbeResult res = it->planner.Tick(now);
    if (res.done) {
      it->result = res;
      it->has_result = true;
      it->active = false;
    }
  }
  return it->has_result ? it->result : PreJoinProbeResult{};
}

void Carrier::CancelPreJoinProbe(wire::Token probe_token) {
  Impl& m = *impl_;
  std::lock_guard<std::mutex> l(m.mu);
  m.ErasePreProbeLocked(probe_token);
}

bool Carrier::SendFromGame(uint32_t to_number, std::span<const uint8_t> datagram) {
  Impl& m = *impl_;
  // Match-wait Task 4 (D3, D13): K is read once, before any carrier lock is taken (a caller's function is never called
  // under one), clamped to 0..kMaxRepeats; an empty function means kMaxRepeats
  constexpr int kMaxK = int(match::kMaxRepeats);
  const int k = m.cfg.repeats ? std::clamp(m.cfg.repeats(), 0, kMaxK) : kMaxK;
  const auto info = match::ParseInput(datagram);
  const auto spec = info ? std::nullopt : match::ParseSpectatorBlock(datagram);
  Impl::Out o;
  bool direct = false;
  {
    std::lock_guard<std::mutex> l(m.mu);
    if (!m.room) return false;
    auto it = m.members.find(to_number);
    if (it == m.members.end()) return false;
    // F12: the path is chosen here, under mu: one DIRECT to the member's endpoint on kDirect, else one RELAY; never both
    direct = it->second.path.Current() == Path::kDirect;
    Bytes payload(datagram.begin(), datagram.end());
    // D4: a plain input is packed with the last K inputs sent to this member in this match (none: sent plain), then
    // joins that member's history, when its frame is above the newest there (m1), whether or not the outbound ring
    // takes it (a primary lost to out_full is covered by the next sends, like one lost on the wire). Anything else is
    // sent untouched and leaves the history alone.
    if (info) {
      if (k == 0) {
        auto h = m.histories.find(to_number);  // E10: K 0 empties it, so a later K > 0 starts fresh
        if (h != m.histories.end()) h->second.inputs.clear();
      } else {
        Impl::SendHistory& h = m.histories[to_number];
        // review F1 (P4-13): ONE match id and ONE sender per history: the receiver refuses a bundle whose repeat names
        // another sender or match (UnpackBundle), so either change empties it first
        if (h.match_id != info->match_id || h.sender != info->sender) {
          h.inputs.clear();
          h.match_id = info->match_id;
          h.sender = info->sender;
        }
        const size_t n = std::min(size_t(k), h.inputs.size());
        if (n > 0) {
          payload = match::PackBundle(datagram, std::span<const Bytes>(h.inputs).last(n));
          ++m.c.bundles_sent;  // counted when built (a bundle lost to out_full counts here and in out_full)
          m.c.repeats_sent += uint32_t(n);
        }
        // m1 (Task 8a): an input not above the newest one kept (the game's answer to a resend request) is not kept: the
        // last kMaxRepeats stay the newest ones. Every entry passed ParseInput.
        const auto newest = h.inputs.empty() ? std::nullopt : match::ParseInput(h.inputs.back());
        if (!newest || info->frame > newest->frame) {
          h.inputs.emplace_back(datagram.begin(), datagram.end());
          if (h.inputs.size() > match::kMaxRepeats) h.inputs.erase(h.inputs.begin());
        }
      }
    }
    o = direct ? Impl::Out{it->second.ep, m.DirectBytes(to_number, kChanGame, payload)}
               : Impl::Out{m.cfg.server, m.RelayBytes(to_number, kChanGame, payload)};
    if (o.bytes.empty()) return true;  // 0 or over 1210 bytes: not a game datagram of WIRE.md W2; nothing sent
    if (spec && k > 0 && m.spec_dedupe[to_number].NoteIfNew(spec->stream_key, spec->block_seq)) {
      if (m.spec_resends.size() >= Impl::kMaxSpectatorResends) m.spec_resends.pop_front();
      m.spec_resends.push_back(
          {m.Now() + Impl::kSpectatorResendDelayMs, to_number, Bytes(datagram.begin(), datagram.end())});
    } else if (!info && !spec && k > 0 && match::IsRoomKeepalivePacket(datagram)) {
      const uint32_t now_ka = m.Now();
      const uint32_t delays[2] = {Impl::kKeepaliveResend1Ms, Impl::kKeepaliveResend2Ms};
      for (uint32_t delay_ms : delays) {
        if (m.keepalive_resends.size() >= Impl::kMaxKeepaliveResends) m.keepalive_resends.pop_front();
        m.keepalive_resends.push_back({now_ka + delay_ms, to_number, Bytes(datagram.begin(), datagram.end())});
      }
    } else if (match::IsJoinPacket(datagram)) {
      const uint32_t now_join = m.Now();
      // A newer one takes the older one's place: a copy of an old accept behind it would put back an old member list.
      std::erase_if(m.keepalive_resends, [&](const auto& r) { return r.join && r.to_number == to_number; });
      for (const uint32_t delay_ms : Impl::kJoinResendMs) {
        if (m.keepalive_resends.size() >= Impl::kMaxKeepaliveResends) m.keepalive_resends.pop_front();
        m.keepalive_resends.push_back({now_join + delay_ms, to_number, Bytes(datagram.begin(), datagram.end()), true});
      }
    }
  }
  {
    std::lock_guard<std::mutex> l(m.out_mu);
    if (m.out.size() >= kRing) {
      std::lock_guard<std::mutex> l2(m.mu);
      ++m.c.out_full;
      return true;
    }
    m.out.push_back(std::move(o));
  }
  {
    std::lock_guard<std::mutex> l(m.mu);
    if (direct) {
      ++m.c.direct_sent;
      auto it = m.members.find(to_number);
      if (it != m.members.end()) ++it->second.sent;
    } else {
      ++m.c.relays_queued;
    }
  }
  m.DrainOut();
  return true;
}

bool Carrier::RecvForGame(std::vector<uint8_t>* datagram, uint32_t* from_number) {
  Impl& m = *impl_;
  std::lock_guard<std::mutex> l(m.in_mu);
  if (m.in.empty()) return false;
  if (from_number) *from_number = m.in.front().first;
  if (datagram) *datagram = std::move(m.in.front().second);
  m.in.pop_front();
  return true;
}

bool Carrier::RecvInputForGame(uint64_t match_id, std::vector<uint8_t>* datagram, uint32_t* from_number) {
  Impl& m = *impl_;
  std::lock_guard<std::mutex> l(m.in_mu);
  for (auto it = m.in.begin(); it != m.in.end(); ++it) {
    const auto info = match::ParseInput(it->second);
    if (!info || info->match_id != match_id) continue;
    if (from_number) *from_number = it->first;
    if (datagram) *datagram = std::move(it->second);
    m.in.erase(it);
    return true;
  }
  return false;
}

std::optional<uint32_t> Carrier::PingMs(uint32_t number) const {
  std::lock_guard<std::mutex> l(impl_->mu);
  auto it = impl_->members.find(number);
  if (it == impl_->members.end()) return std::nullopt;
  const Impl::Member& m = it->second;  // F18: the window of the path in use
  return (m.path.Current() == Path::kDirect ? m.direct_rtt : m.relay_rtt).Median(PingTable::kMinAnswers);
}

std::optional<uint32_t> Carrier::PingMs(uint32_t number, Path path) const {
  std::lock_guard<std::mutex> l(impl_->mu);
  auto it = impl_->members.find(number);
  if (it == impl_->members.end()) return std::nullopt;
  const Impl::Member& m = it->second;
  return (path == Path::kDirect ? m.direct_rtt : m.relay_rtt).Median(PingTable::kMinAnswers);
}

std::optional<uint32_t> Carrier::DelayRttMs(uint32_t number) const {
  std::lock_guard<std::mutex> l(impl_->mu);
  auto it = impl_->members.find(number);
  if (it == impl_->members.end()) return std::nullopt;
  const Impl::Member& m = it->second;
  return (m.path.Current() == Path::kDirect ? m.direct_rtt : m.relay_rtt).P90(PingTable::kMinAnswers);
}

std::optional<uint32_t> Carrier::ServerRttMs() const {
  std::lock_guard<std::mutex> l(impl_->mu);
  return impl_->server_rtt.Median(1);
}

std::optional<uint32_t> Carrier::MemberSilenceMs(uint32_t number) const {
  std::lock_guard<std::mutex> l(impl_->mu);
  if (!impl_->room) return std::nullopt;
  auto it = impl_->members.find(number);
  if (it == impl_->members.end() || !it->second.rx_ever) return std::nullopt;
  return HeldAgeMs(impl_->Now(), it->second.last_rx_ms);
}

std::optional<uint32_t> Carrier::MemberGameSilenceMs(uint32_t number) const {
  std::lock_guard<std::mutex> l(impl_->mu);
  if (!impl_->room) return std::nullopt;
  auto it = impl_->members.find(number);
  if (it == impl_->members.end() || !it->second.game_rx_ever) return std::nullopt;
  return HeldAgeMs(impl_->Now(), it->second.last_game_rx_ms);
}

std::optional<uint32_t> Carrier::ServerSilenceMs() const {
  std::lock_guard<std::mutex> l(impl_->mu);
  if (!impl_->server_rx_ever) return std::nullopt;
  return HeldAgeMs(impl_->Now(), impl_->last_server_rx_ms);
}

CarrierCounters Carrier::counters() const {
  std::lock_guard<std::mutex> l(impl_->mu);
  return impl_->c;
}

bool Carrier::InputArrived(uint64_t match_id, uint64_t sender, uint32_t frame) {
  std::lock_guard<std::mutex> l(impl_->in_mu);  // D13: in_mu only, never behind the I/O thread's mu
  return impl_->table.Has(match_id, sender, frame);
}

uint32_t Carrier::LastInputSeq(uint64_t sender) {
  std::lock_guard<std::mutex> l(impl_->in_mu);
  return impl_->table.LastNoteSeq(sender);
}

// D7: the sequence is read under in_mu and compared after it is released; the wait holds no carrier lock. The
// deadline is fixed on entry; a wake with the sequence unchanged (a stale event) waits again for the remainder.
bool Carrier::WaitInput(std::chrono::microseconds timeout) {
  Impl& m = *impl_;
  if (!m.running.load()) return false;  // E9: before Start or after Stop, at once, last_seen unchanged
  using std::chrono::microseconds;
  const auto deadline = std::chrono::steady_clock::now() + std::max(timeout, microseconds(0));
  const auto seq = [&m] {
    std::lock_guard<std::mutex> l(m.in_mu);
    return m.arrival_seq;
  };
  uint32_t s = seq();
  if (s != m.last_seen) {
    m.last_seen = s;
    return true;
  }
  if (timeout <= microseconds(0)) return false;
  while (true) {
    const auto left = std::chrono::duration_cast<microseconds>(deadline - std::chrono::steady_clock::now());
    if (left <= microseconds(0)) return false;
    m.WaitArrival(left);
    s = seq();
    if (s != m.last_seen) {
      m.last_seen = s;
      return true;
    }
  }
}

uint32_t Carrier::SimDelayedForTest() const { return impl_->transport.stats().sim_delayed; }

}  // namespace doa4::rpo
