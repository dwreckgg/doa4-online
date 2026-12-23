// Host test for the room carrier (src/retail/rpo_carrier.h, rpo_carrier.cpp; real online plan Task 13, rulings
// R88-R92, PR-13a..g) and the transport's carrier path (src/net/np_transport.h on_carrier / PushCarrier; the
// `transport` group, ruling R90: tests/host/np_transport_host_test.cpp is not edited). Built and run by
// run_rpo_carrier_test.bat. Every socket binds 127.0.0.1 port 0; no file is written.
//
// The fake server here is a UDP socket on 127.0.0.1:0 speaking WIRE.md W2 through rpo::wire, driven step by step by the
// test thread (it answers only what a check sends). It is a hypothesis about server/internal/udpside (Go): it sends
// COOKIE / HELLO_OK / PONG / RELAY when told to; it does not check cookies, counters or rates, and a "restart" is a new
// COOKIE from the same endpoint (the Go server keeps its port across a restart).
//
// Timing (R92(c)): the carrier's clock is the test's (CarrierConfig::now_ms, an atomic the test sets); the carrier's
// timers run on the transport's 5 ms tick. Every wall-clock wait is bounded: W() at 500 ms, Quiet() at 60 ms. The waits
// are counted at the end ("note: ... waits") so a stub run's sum can be checked against the ~120 s limit.
//
// Wrong implementations each group excludes are named at the group. Task 24b (the direct path): see "The direct path".

#include "../../src/net/np_transport.h"
#include "../../src/net/np_wire.h"
#include "../../src/retail/rpo_carrier.h"
#include "../../src/retail/rpo_crypto.h"
#include "../../src/retail/rpo_wire.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <regex>
#include <string>
#include <thread>
#include <vector>

// Below the Windows headers: posix_manifest.txt names winsock2.h at line 29 of this file (tests/tools pins it)
#include "../../src/retail/rpo_match.h"
#include "../../src/retail/rpo_max_ping.h"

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

struct MessageVector {
  const char* name;
  const char* side;
  int type;
  const char* hex;
  const char* fields;
  const char* extra;
};
struct FrameVector {
  const char* name;
  int dir;
  unsigned seq;
  int type;
  const char* key;
  const char* body;
  const char* frame;
};
#include "rpo_wire_vectors.inc"

using namespace doa4::rpo;
namespace npn = doa4::np::net;
namespace npw = doa4::np::wire;
using Endpoint = doa4::np::rules::Endpoint;
using Bytes = std::vector<uint8_t>;
using Clock = std::chrono::steady_clock;

namespace {

int g_waits = 0, g_wait_bound_ms = 0;

bool W(const std::function<bool()>& cond, int bound_ms = 500) {
  ++g_waits;
  g_wait_bound_ms += bound_ms;
  auto end = Clock::now() + std::chrono::milliseconds(bound_ms);
  while (Clock::now() < end) {
    if (cond()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return cond();
}
void Quiet(int ms = 60) {
  ++g_waits;
  g_wait_bound_ms += ms;
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

Bytes FromHex(const std::string& h) {
  Bytes b;
  for (size_t i = 0; i + 1 < h.size(); i += 2) b.push_back(uint8_t(std::stoi(h.substr(i, 2), nullptr, 16)));
  return b;
}

const MessageVector* Vec(const char* name) {
  for (const auto& v : kMessageVectors)
    if (std::string(v.name) == name) return &v;
  return nullptr;
}

std::array<uint8_t, 16> ExtraTicket(const MessageVector& v) {
  std::array<uint8_t, 16> t{};
  const std::string e = v.extra, key = "\"udp_ticket\":\"";
  const size_t at = e.find(key);
  if (at == std::string::npos) return t;
  const Bytes b = FromHex(e.substr(at + key.size(), 32));
  for (size_t i = 0; i < 16 && i < b.size(); ++i) t[i] = b[i];
  return t;
}

struct Lines {
  std::mutex mu;
  std::vector<std::string> v;
  Carrier::Log Sink() {
    return [this](const std::string& s) {
      std::lock_guard<std::mutex> l(mu);
      v.push_back(s);
    };
  }
  std::vector<std::string> All() {
    std::lock_guard<std::mutex> l(mu);
    return v;
  }
};
Lines g_log;  // every carrier of the run logs here (the address grep reads it at the end)

// A UDP socket on 127.0.0.1:0.
struct Udp {
  SOCKET s = INVALID_SOCKET;
  uint16_t port = 0;
  bool Open() {
    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return false;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) return false;
    int len = sizeof a;
    getsockname(s, reinterpret_cast<sockaddr*>(&a), &len);
    port = ntohs(a.sin_port);
    int big = 1 << 20;
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&big), sizeof big);
    return true;
  }
  ~Udp() {
    if (s != INVALID_SOCKET) closesocket(s);
  }
  void Send(uint16_t to, const Bytes& b) const {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(to);
    sendto(s, reinterpret_cast<const char*>(b.data()), int(b.size()), 0, reinterpret_cast<sockaddr*>(&a), sizeof a);
  }
  // One datagram within bound_ms, or nullopt.
  std::optional<Bytes> Recv(int bound_ms, uint16_t* from = nullptr) const {
    fd_set r;
    FD_ZERO(&r);
    FD_SET(s, &r);
    timeval tv{bound_ms / 1000, (bound_ms % 1000) * 1000};
    if (select(0, &r, nullptr, nullptr, &tv) != 1) return std::nullopt;
    char buf[2048];
    sockaddr_in a{};
    int len = sizeof a;
    int n = recvfrom(s, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&a), &len);
    if (n < 0) return std::nullopt;
    if (from) *from = ntohs(a.sin_port);
    return Bytes(buf, buf + n);
  }
  Endpoint Ep() const { return Endpoint{{127, 0, 0, 1}, port}; }
};

// The fake server: a Udp that keeps what it received, so a check can take the first datagram of a kind it wants.
struct Fake {
  Udp u;
  std::vector<Bytes> got;
  std::vector<bool> taken;
  void Pump(int ms) {
    auto end = Clock::now() + std::chrono::milliseconds(ms);
    while (true) {
      int left = int(std::chrono::duration_cast<std::chrono::milliseconds>(end - Clock::now()).count());
      if (left < 0) left = 0;
      auto d = u.Recv(left);
      if (!d) break;
      got.push_back(*d);
      taken.push_back(false);
      if (left == 0) break;
    }
  }
  static bool Is(const Bytes& b, uint8_t kind) { return b.size() >= 6 && b[5] == kind; }
  std::optional<Bytes> Take(uint8_t kind, const std::function<bool(const Bytes&)>& pred = {}, int bound_ms = 500) {
    ++g_waits;
    g_wait_bound_ms += bound_ms;
    auto end = Clock::now() + std::chrono::milliseconds(bound_ms);
    while (true) {
      for (size_t i = 0; i < got.size(); ++i)
        if (!taken[i] && Is(got[i], kind) && (!pred || pred(got[i]))) {
          taken[i] = true;
          return got[i];
        }
      int left = int(std::chrono::duration_cast<std::chrono::milliseconds>(end - Clock::now()).count());
      if (left <= 0) return std::nullopt;
      auto d = u.Recv(left);
      if (d) {
        got.push_back(*d);
        taken.push_back(false);
      }
    }
  }
  // Untaken datagrams of a kind after `ms` of listening (marks them taken).
  size_t Drain(uint8_t kind, int ms = 60, const std::function<bool(const Bytes&)>& pred = {}) {
    ++g_waits;
    g_wait_bound_ms += ms;
    Pump(ms);
    size_t n = 0;
    for (size_t i = 0; i < got.size(); ++i)
      if (!taken[i] && Is(got[i], kind) && (!pred || pred(got[i]))) {
        taken[i] = true;
        ++n;
      }
    return n;
  }
};

// A STUN binding success answering `req` (its transaction id at bytes 8-19) with `e` as XOR-MAPPED-ADDRESS (RFC 5389;
// the same bytes as np_transport_host_test.cpp's StunSuccess).
Bytes StunSuccess(const Bytes& req, const Endpoint& e) {
  Bytes r = {0x01, 0x01, 0x00, 0x0C, 0x21, 0x12, 0xA4, 0x42};
  r.insert(r.end(), req.begin() + 8, req.begin() + 20);
  const uint16_t xp = uint16_t(e.port ^ 0x2112);
  const uint8_t ck[4] = {0x21, 0x12, 0xA4, 0x42};
  Bytes attr = {0x00, 0x20, 0x00, 0x08, 0x00, 0x01, uint8_t(xp >> 8), uint8_t(xp)};
  for (int i = 0; i < 4; ++i) attr.push_back(uint8_t(e.ip[size_t(i)] ^ ck[i]));
  r.insert(r.end(), attr.begin(), attr.end());
  return r;
}

bool Chan(const Bytes& b, uint8_t chan) {
  auto r = wire::DecodeRelay(b);
  return r && r->chan == chan;
}

constexpr uint32_t kMe = 0x001001;  // our number (low byte not 0 or 255, WIRE.md W3)
std::array<uint8_t, 16> Ticket(uint8_t seed) {
  std::array<uint8_t, 16> t{};
  for (int i = 0; i < 16; ++i) t[i] = uint8_t(seed + i);
  return t;
}
wire::Token Tok(uint8_t b) {
  wire::Token t{};
  t.fill(b);
  return t;
}
// The Task 13 tests' room: every member's endpoint has port 0, which is never usable (rpo_paths EndpointUsable), so these
// tests stay relay-only and keep their meaning under Phase 6 (Task 24b, F11: 198.51.100.n:40000 would be usable and
// draw direct probes to TEST-NET-2 addresses). The direct tests use RoomEp with loopback peers.
wire::Members Room(const wire::Token& tok, std::vector<uint32_t> numbers) {
  wire::Members m;
  m.token = tok;
  for (uint32_t n : numbers) {
    wire::Member mb;
    mb.number = n;
    mb.ip = {198, 51, 100, uint8_t(n)};  // a member's endpoint: port 0, unusable, never logged
    mb.port = 0;
    m.members.push_back(mb);
  }
  return m;
}
wire::Members RoomEp(const wire::Token& tok, const std::vector<std::pair<uint32_t, Endpoint>>& ms) {
  wire::Members m;
  m.token = tok;
  for (const auto& [n, ep] : ms) {
    wire::Member mb;
    mb.number = n;
    mb.ip = ep.ip;
    mb.port = ep.port;
    m.members.push_back(mb);
  }
  return m;
}
Bytes DirectB(const wire::Token& tok, uint32_t from, uint32_t to, uint8_t chan, Bytes payload) {
  wire::Direct x;
  x.token = tok;
  x.from = from;
  x.to = to;
  x.chan = chan;
  x.payload = std::move(payload);
  return wire::Encode(x);
}
bool DChan(const Bytes& b, uint8_t chan) {
  auto x = wire::DecodeDirect(b);
  return x && x->chan == chan;
}
uint32_t Le32(const Bytes& p, size_t at) {
  return uint32_t(p[at]) | uint32_t(p[at + 1]) << 8 | uint32_t(p[at + 2]) << 16 | uint32_t(p[at + 3]) << 24;
}
Bytes RelayB(const wire::Token& tok, uint32_t from, uint32_t to, uint8_t chan, Bytes payload) {
  wire::Relay r;
  r.token = tok;
  r.from = from;
  r.to = to;
  r.chan = chan;
  r.payload = std::move(payload);
  return wire::Encode(r);
}

// A fake server and a carrier pointed at it, the carrier's clock in the test's hand.
struct Rig {
  Fake fake;
  std::atomic<uint32_t> clock{100000};
  std::atomic<uint32_t> reads{0};  // the carrier's reads of `clock` (Set waits for them)
  Carrier car;
  std::array<uint8_t, 16> ticket = Ticket(0x40);
  std::array<uint8_t, 16> cookie{};
  // Match-wait Task 4: set before Up (empty = the carrier's defaults: K 4, no simulator)
  std::function<int()> repeats;
  std::function<void(uint32_t, std::span<const uint8_t>)> on_rb_cap;
  std::function<bool(uint32_t, uint64_t)> owns_sender;
  std::string sim;
  // Task 24b: the direct tests pass allow_private (loopback members usable), block_direct, their own number and a log
  // of their own (each carrier's log is grepped on its own: a carrier's start line names its own port, which is another
  // carrier's member endpoint)
  bool Up(bool allow_private = false, bool block_direct = false, Lines* own_log = nullptr, uint32_t number = kMe) {
    if (!fake.u.Open()) return false;
    CarrierConfig c;
    c.first_port = 0;
    c.server = fake.u.Ep();
    c.number = number;
    c.udp_ticket = ticket;
    c.allow_private = allow_private;
    c.block_direct = block_direct;
    c.repeats = repeats;
    c.on_rb_cap = on_rb_cap;
    c.owns_sender = owns_sender;
    c.sim = sim;
    c.now_ms = [this] {
      ++reads;
      return clock.load();
    };
    return car.Start(c, own_log ? own_log->Sink() : g_log.Sink());
  }
  Endpoint Ep() const { return Endpoint{{127, 0, 0, 1}, car.port()}; }
  void To(const Bytes& b) { fake.u.Send(car.port(), b); }
  // HELLO0 -> COOKIE -> HELLO1 -> HELLO_OK; true when the carrier counted the HELLO_OK.
  bool Hello(uint8_t cookie_seed = 0x90) {
    auto h0 = fake.Take(wire::kKindHello0);
    if (!h0) return false;
    for (int i = 0; i < 16; ++i) cookie[i] = uint8_t(cookie_seed + i);
    To(wire::Encode(wire::Cookie{cookie}));
    auto h1 = fake.Take(wire::kKindHello1);
    if (!h1) return false;
    auto m = wire::DecodeHello1(*h1);
    if (!m) return false;
    const uint32_t oks = car.counters().hello_oks;
    To(wire::Encode(wire::HelloOk{m->counter, {198, 51, 100, 7}, 54321}));
    return W([&] { return car.counters().hello_oks == oks + 1; });
  }
  // The clock moves to t; returns once the carrier read t at least three times (Task 24b: a 15 ms sleep alone can pass
  // with no tick on a loaded PC, so a step of the fake clock was never seen by any wake and a schedule test read the
  // next step's sends; every read of the clock after the store sees t)
  void Set(uint32_t t) {
    clock = t;
    const uint32_t r0 = reads.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    W([&] { return reads.load() - r0 >= 3; });
  }
};
// Both carriers' clocks to t; returns once each read t at least three times (as Rig::Set).
void SetBoth(Rig& a, Rig& b, uint32_t t) {
  a.clock = t;
  b.clock = t;
  const uint32_t ra = a.reads.load(), rb = b.reads.load();
  std::this_thread::sleep_for(std::chrono::milliseconds(15));
  W([&] { return a.reads.load() - ra >= 3 && b.reads.load() - rb >= 3; });
}

// ---------------------------------------------------------------------------------------------------------------
// transport group (R90, PR-13a). Wrong versions: the carrier test after wire::Decode (the D4RM datagram counted
// kMagic); on_carrier reached by a 5-byte D4RM; on_packet starved; the carrier queue drained only with a gekko peer;
// a queue of 511 or 513; an over-long datagram queued.
void TransportGroup() {
  Udp src, sink;
  CHECK(src.Open() && sink.Open());
  {  // on_carrier set
    npn::Transport t;
    std::mutex mu;
    std::vector<Bytes> carrier;
    int packets = 0;
    t.on_carrier = [&](const Endpoint& from, std::span<const uint8_t> d) {
      std::lock_guard<std::mutex> l(mu);
      if (from.port == src.port) carrier.emplace_back(d.begin(), d.end());
    };
    t.on_packet = [&](const Endpoint&, const npw::Packet&) {
      std::lock_guard<std::mutex> l(mu);
      ++packets;
    };
    npn::Config c;
    c.port = 0;
    c.loopback = true;
    c.stun = false;
    std::string err;
    CHECK(t.Start(c, nullptr, &err));
    const Bytes rm = {0x44, 0x34, 0x52, 0x4D, 0x01, 0x07, 0xAA, 0xBB, 0xCC, 0xDD};
    src.Send(t.port(), rm);
    CHECK(W([&] {
      std::lock_guard<std::mutex> l(mu);
      return carrier.size() == 1;
    }));
    {
      std::lock_guard<std::mutex> l(mu);
      CHECK(carrier.size() == 1 && carrier[0] == rm && packets == 0);
    }
    uint32_t drops = 0;
    for (uint32_t d : t.stats().dropped) drops += d;
    CHECK(drops == 0);
    // a released-netplay datagram still reaches on_packet
    const Bytes ping = npw::Encode(npw::Type::kPing, 0x1234, {});
    CHECK(!ping.empty());
    src.Send(t.port(), ping);
    CHECK(W([&] {
      std::lock_guard<std::mutex> l(mu);
      return packets == 1;
    }));
    // a 5-byte datagram starting 44 34 52 4D goes the old way: wire::Decode refuses it (kShort), on_carrier not called
    src.Send(t.port(), Bytes{0x44, 0x34, 0x52, 0x4D, 0x01});
    CHECK(W([&] { return t.stats().dropped[size_t(npw::Drop::kShort)] == 1; }));
    {
      std::lock_guard<std::mutex> l(mu);
      CHECK(carrier.size() == 1 && packets == 1);
    }
    // PushCarrier from a second thread arrives at a loopback socket, bytes unchanged
    const Bytes out = {0x44, 0x34, 0x52, 0x4D, 0x01, 0x05, 1, 2, 3};
    bool pushed = false;
    std::thread([&] { pushed = t.PushCarrier(sink.Ep(), out); }).join();
    CHECK(pushed);
    uint16_t from = 0;
    auto got = sink.Recv(500, &from);
    CHECK(got && *got == out && from == t.port());
    // over 1400 bytes: refused and counted; 1400 is queued; empty is refused
    CHECK(!t.PushCarrier(sink.Ep(), Bytes(1401, 7)) && t.stats().carrier_refused == 1);
    CHECK(t.PushCarrier(sink.Ep(), Bytes(1400, 7)));
    auto big = sink.Recv(500);
    CHECK(big && big->size() == 1400);
    CHECK(!t.PushCarrier(sink.Ep(), Bytes()) && t.stats().carrier_refused == 2);
    t.Stop();
  }
  // F1 (R93): the STUN line with log_mapped false names the NAT class and no mapped address or port; with the default
  // it names them as before. A fake STUN server on loopback answers the transport's request with 203.0.113.9:40123.
  const auto stun_line = [&](bool set_false) -> std::string {
    Udp stun;
    if (!stun.Open()) return "";
    npn::Transport t;
    std::mutex mu;
    std::string line;
    npn::Config c;
    c.port = 0;
    c.loopback = true;
    c.stun = true;
    c.stun_servers = {"127.0.0.1:" + std::to_string(stun.port)};
    if (set_false) c.log_mapped = false;
    std::string err;
    if (!t.Start(c, [&](const std::string& l) {
          std::lock_guard<std::mutex> g(mu);
          if (l.find("STUN:") != std::string::npos) line = l;
        }, &err))
      return "";
    uint16_t from = 0;
    auto req = stun.Recv(500, &from);
    if (req && req->size() == 20) stun.Send(from, StunSuccess(*req, Endpoint{{203, 0, 113, 9}, 40123}));
    W([&] {
      std::lock_guard<std::mutex> g(mu);
      return !line.empty();
    });
    t.Stop();
    std::lock_guard<std::mutex> g(mu);
    return line;
  };
  {
    const std::string off = stun_line(true), on = stun_line(false);
    std::printf("  STUN line, log_mapped false: %s\n  STUN line, default: %s\n", off.c_str(), on.c_str());
    CHECK(off.find("NAT one answer") != std::string::npos && off.find("mapped address not logged") != std::string::npos);
    CHECK(!std::regex_search(off, std::regex(R"([0-9]+\.[0-9]+\.[0-9]+\.[0-9]+)")) &&
          off.find("40123") == std::string::npos);
    CHECK(on.find("NAT one answer, mapped 203.0.113.9:40123") != std::string::npos);
    CHECK(npn::Config{}.log_mapped);
  }
  {  // on_carrier unset: a D4RM datagram goes the old way (kMagic), exactly as before
    npn::Transport t;
    int packets = 0;
    t.on_packet = [&](const Endpoint&, const npw::Packet&) { ++packets; };
    npn::Config c;
    c.port = 0;
    c.loopback = true;
    c.stun = false;
    std::string err;
    CHECK(t.Start(c, nullptr, &err));
    src.Send(t.port(), Bytes{0x44, 0x34, 0x52, 0x4D, 0x01, 0x07, 0, 0, 0, 0, 0, 0});
    CHECK(W([&] { return t.stats().dropped[size_t(npw::Drop::kMagic)] == 1; }));
    CHECK(packets == 0);
    t.Stop();
  }
  {  // 512 pushes before Start (no I/O thread: nothing drains) are queued, the 513th is refused; Start (no gekko peer
     // set) drains all 512 to the socket
    npn::Transport t;
    int ok = 0;
    for (int i = 0; i < 512; ++i) {
      Bytes d = {0x44, 0x34, 0x52, 0x4D, 0x01, 0x05, uint8_t(i), uint8_t(i >> 8)};
      ok += t.PushCarrier(sink.Ep(), d) ? 1 : 0;
    }
    CHECK(ok == 512);
    CHECK(!t.PushCarrier(sink.Ep(), Bytes{0x44, 0x34, 0x52, 0x4D, 0x01, 0x05}));
    CHECK(t.stats().carrier_refused == 1);
    npn::Config c;
    c.port = 0;
    c.loopback = true;
    c.stun = false;
    std::string err;
    CHECK(t.Start(c, nullptr, &err));
    int n = 0;
    bool in_order = true;
    while (auto d = sink.Recv(n < 512 ? 500 : 60)) {
      if (d->size() == 8 && (uint32_t((*d)[6]) | uint32_t((*d)[7]) << 8) != uint32_t(n)) in_order = false;
      ++n;
    }
    CHECK(n == 512 && in_order);
    t.Stop();
  }
}

// ---------------------------------------------------------------------------------------------------------------
// The macs against the wire vectors (R66 M3). Wrong versions: another label, field order or width; the cookie left
// out; the ticket as the message.
void MacVectors() {
  const MessageVector* h = Vec("udp_hello1");
  const MessageVector* p = Vec("udp_ping");
  CHECK(h && p);
  if (!h || !p) return;
  const Bytes hb = FromHex(h->hex), pb = FromHex(p->hex);
  auto hm = wire::DecodeHello1(hb);
  auto pm = wire::DecodeUdpPing(pb);
  CHECK(hm && pm);
  if (!hm || !pm) return;
  wire::Hello1 h1 = *hm;
  h1.mac = Hello1Mac(ExtraTicket(*h), h1.number, h1.cookie, h1.counter);
  CHECK(wire::Encode(h1) == hb);
  wire::UdpPing p1 = *pm;
  p1.mac = UdpPingMac(ExtraTicket(*p), p1.number, p1.t_ms);
  CHECK(wire::Encode(p1) == pb);
  CHECK(Hello1Mac(ExtraTicket(*h), h1.number, h1.cookie, h1.counter + 1) != hm->mac);  // the counter is in the mac
}

// ---------------------------------------------------------------------------------------------------------------
// Hello and PING. Wrong versions: no HELLO1 after a COOKIE, or one with the old cookie; a counter starting at 0 or not
// rising; the keep-alive at 9 999 ms or never; PING before HELLO_OK (R92(a)) or after SetTicket before the next
// HELLO_OK; a HELLO1 after SetTicket without HELLO0, or with the old ticket's mac or counter; ServerRttMs a mean, or a
// value before any PONG.
void HelloAndPing() {
  Rig r;
  CHECK(r.Up());
  auto h0 = r.fake.Take(wire::kKindHello0);
  CHECK(h0 && h0->size() == 64);
  CHECK(h0 && wire::DecodeHello0(*h0) && wire::DecodeHello0(*h0)->number == kMe);
  // unanswered: HELLO0 again after 1 s of the carrier's clock, not before (deviation: retry while unanswered)
  r.Set(100999);
  CHECK(r.fake.Drain(wire::kKindHello0) == 0);
  r.Set(101000);
  CHECK(r.fake.Take(wire::kKindHello0).has_value());
  // no PING before HELLO_OK, however long
  r.Set(101500);
  for (int i = 0; i < 16; ++i) r.cookie[i] = uint8_t(0x90 + i);
  r.To(wire::Encode(wire::Cookie{r.cookie}));
  auto h1 = r.fake.Take(wire::kKindHello1);
  auto m1 = h1 ? wire::DecodeHello1(*h1) : std::nullopt;
  CHECK(m1 && m1->number == kMe && m1->cookie == r.cookie && m1->counter == 1);
  CHECK(m1 && m1->mac == Hello1Mac(r.ticket, kMe, r.cookie, 1));
  r.Set(104000);  // HELLO1 unanswered for 2.5 s: repeated once (the clock jumped: counter 2), still no PING
  CHECK(r.fake.Drain(wire::kKindPing) == 0);
  CHECK(r.car.ServerRttMs() == std::nullopt);
  auto h1b = r.fake.Take(wire::kKindHello1);
  auto m1b = h1b ? wire::DecodeHello1(*h1b) : std::nullopt;
  CHECK(m1b && m1b->counter == 2);
  // HELLO_OK for a counter above the last sent: nothing changes
  r.To(wire::Encode(wire::HelloOk{3, {198, 51, 100, 7}, 54321}));
  Quiet();
  CHECK(r.car.counters().hello_oks == 0);
  // F3: the answer to HELLO1 1, slower than the 1 s resend (HELLO1 2 is out): it counts, kOk, PING starts
  r.To(wire::Encode(wire::HelloOk{1, {198, 51, 100, 7}, 54321}));
  CHECK(W([&] { return r.car.counters().hello_oks == 1; }));
  // PING at once after HELLO_OK, with its mac and the carrier's clock
  auto pg = r.fake.Take(wire::kKindPing);
  auto pm = pg ? wire::DecodeUdpPing(*pg) : std::nullopt;
  CHECK(pm && pm->number == kMe && pm->t_ms == 104000 && pm->mac == UdpPingMac(r.ticket, kMe, 104000));
  // PONG 30 ms later: ServerRttMs 30
  r.Set(104030);
  if (pm) r.To(wire::Encode(wire::UdpPong{pm->t_ms}));
  CHECK(W([&] { return r.car.ServerRttMs() == std::optional<uint32_t>(30); }));
  // PING once a second: not at 104999, at 105000
  r.Set(104999);
  CHECK(r.fake.Drain(wire::kKindPing) == 0);
  r.Set(105000);
  auto pg2 = r.fake.Take(wire::kKindPing);
  auto pm2 = pg2 ? wire::DecodeUdpPing(*pg2) : std::nullopt;
  CHECK(pm2 && pm2->t_ms == 105000);
  r.Set(105090);
  if (pm2) r.To(wire::Encode(wire::UdpPong{pm2->t_ms}));
  CHECK(W([&] { return r.car.counters().pongs == 2; }));
  CHECK(r.car.ServerRttMs() == std::optional<uint32_t>(30));  // 30, 90: the lower middle, not the mean 60
  {  // F7(b): a PONG at the round-trip limit counts, one past it does not
    const CarrierCounters b = r.car.counters();
    r.To(wire::Encode(wire::UdpPong{105090 - Carrier::kMaxRttMs}));
    CHECK(W([&] { return r.car.counters().pongs == b.pongs + 1; }));
    r.To(wire::Encode(wire::UdpPong{105090 - Carrier::kMaxRttMs - 1}));
    CHECK(W([&] { return r.car.counters().drop_kind == b.drop_kind + 1; }) && r.car.counters().pongs == b.pongs + 1);
  }
  // the keep-alive: HELLO1 10 s after the last one (104000), not before
  r.Set(113999);
  CHECK(r.fake.Drain(wire::kKindHello1) == 0);
  r.Set(114000);
  auto k = r.fake.Take(wire::kKindHello1);
  auto km = k ? wire::DecodeHello1(*k) : std::nullopt;
  CHECK(km && km->counter == 3 && km->cookie == r.cookie);
  if (km) r.To(wire::Encode(wire::HelloOk{km->counter, {198, 51, 100, 7}, 54321}));
  CHECK(W([&] { return r.car.counters().hello_oks == 2; }));
  // a fresh COOKIE mid-session (Review Focus 3, client half), 1 s after the last HELLO1: HELLO1 with it at once, the
  // counter rising; PING goes on across it (F10(b))
  r.Set(115000);
  r.fake.Drain(wire::kKindPing);
  std::array<uint8_t, 16> fresh{};
  fresh.fill(0xC5);
  r.To(wire::Encode(wire::Cookie{fresh}));
  auto c2 = r.fake.Take(wire::kKindHello1, [&](const Bytes& b) {
    auto m = wire::DecodeHello1(b);
    return m && m->cookie == fresh;
  });
  auto c2m = c2 ? wire::DecodeHello1(*c2) : std::nullopt;
  CHECK(c2m && c2m->counter == 4 && c2m->mac == Hello1Mac(r.ticket, kMe, fresh, 4));
  // F3: a HELLO_OK of the epoch before the COOKIE (counter 3) does not count; this epoch's (4) does (answered before
  // the G1 1 s resend, so the counters below stay as they were; CookieResend covers the unanswered case)
  r.To(wire::Encode(wire::HelloOk{3, {198, 51, 100, 7}, 54321}));
  Quiet();
  CHECK(r.car.counters().hello_oks == 2);
  if (c2m) r.To(wire::Encode(wire::HelloOk{c2m->counter, {198, 51, 100, 7}, 54321}));
  CHECK(W([&] { return r.car.counters().hello_oks == 3; }));
  r.Set(116000);
  CHECK(r.fake.Drain(wire::kKindPing) >= 1);  // F10(b): PING goes on after the COOKIE
  CHECK(r.fake.Drain(wire::kKindHello1) == 0);  // G1: this epoch's HELLO_OK came: no 1 s resend
  {  // F10(a): 20 COOKIEs within 100 ms: one HELLO1 at the first; the window holds the rest; at its end one HELLO1
     // carrying the LAST cookie
    r.Set(117000);
    r.fake.Drain(wire::kKindHello1);
    const uint32_t cookies0 = r.car.counters().cookies;
    std::array<uint8_t, 16> ck{};
    for (int i = 0; i < 20; ++i) {
      ck.fill(uint8_t(0xD0 + i));
      r.clock = 117000 + uint32_t(5 * i);
      r.To(wire::Encode(wire::Cookie{ck}));
      W([&] { return r.car.counters().cookies == cookies0 + uint32_t(i) + 1; });
    }
    CHECK(r.car.counters().cookies == cookies0 + 20);
    size_t first_window = 0;
    bool first_is_first = false;
    r.fake.Pump(60);
    for (size_t i = 0; i < r.fake.got.size(); ++i)
      if (!r.fake.taken[i] && Fake::Is(r.fake.got[i], wire::kKindHello1)) {
        r.fake.taken[i] = true;
        ++first_window;
        auto m = wire::DecodeHello1(r.fake.got[i]);
        first_is_first = m && m->cookie[0] == 0xD0 && m->counter == 5;
      }
    CHECK(first_window == 1 && first_is_first);
    r.Set(117999);
    CHECK(r.fake.Drain(wire::kKindHello1) == 0);
    r.Set(118000);
    auto last = r.fake.Take(wire::kKindHello1);
    auto lm = last ? wire::DecodeHello1(*last) : std::nullopt;
    CHECK(lm && lm->cookie == ck && lm->counter == 6 && lm->mac == Hello1Mac(r.ticket, kMe, ck, 6));
    CHECK(r.fake.Drain(wire::kKindHello1) == 0);
    if (lm) r.To(wire::Encode(wire::HelloOk{6, {198, 51, 100, 7}, 54321}));
    CHECK(W([&] { return r.car.counters().hello_oks == 4; }));
  }
  // F4: SetTicket with the ticket in use changes nothing (no HELLO0, the counter not restarted)
  r.car.SetTicket(r.ticket);
  CHECK(r.fake.Drain(wire::kKindHello0) == 0);
  // SetTicket: HELLO0 again, PING stops until the next HELLO_OK, the counter restarts at 1 under the new ticket
  r.fake.Drain(wire::kKindPing);
  const auto t2 = Ticket(0x60);
  r.car.SetTicket(t2);
  CHECK(r.fake.Take(wire::kKindHello0).has_value());
  const uint32_t oks_before = r.car.counters().hello_oks;
  r.To(wire::Encode(wire::HelloOk{6, {198, 51, 100, 7}, 54321}));  // the old ticket's: refused
  Quiet();
  CHECK(r.car.counters().hello_oks == oks_before);
  r.Set(121000);
  CHECK(r.fake.Drain(wire::kKindPing) == 0);
  r.To(wire::Encode(wire::Cookie{r.cookie}));
  auto n1 = r.fake.Take(wire::kKindHello1, [](const Bytes& b) {
    auto m = wire::DecodeHello1(b);
    return m && m->counter == 1;
  });
  auto n1m = n1 ? wire::DecodeHello1(*n1) : std::nullopt;
  CHECK(n1m && n1m->mac == Hello1Mac(t2, kMe, r.cookie, 1));
  if (n1m) r.To(wire::Encode(wire::HelloOk{1, {198, 51, 100, 7}, 54321}));
  auto pg3 = r.fake.Take(wire::kKindPing);
  auto pm3 = pg3 ? wire::DecodeUdpPing(*pg3) : std::nullopt;
  CHECK(pm3 && pm3->mac == UdpPingMac(t2, kMe, pm3->t_ms));
  r.car.Stop();
}

// ---------------------------------------------------------------------------------------------------------------
// G1 (R96(a)): in kOk a COOKIE whose HELLO_OK never comes: the HELLO1 is resent every 1 s (not at 999 ms) with the new
// cookie and a rising counter, PING goes on throughout; after this epoch's HELLO_OK, nothing until the 10 s keep-alive.
// G2 (R96(b)): a COOKIE 200 ms after an ordinary 1 s resend gets its HELLO1 at once (the window counts from the last
// COOKIE-triggered HELLO1 only). Wrong versions: the resend only at the keep-alive; the resend at 999 ms; a COOKIE
// that does not reopen the resend; the window counted from any HELLO1.
void CookieResend() {
  {
    Rig r;
    CHECK(r.Up() && r.Hello());  // kOk; its COOKIE-triggered HELLO1 at 100000
    r.Set(103000);
    r.fake.Drain(wire::kKindPing);
    r.fake.Drain(wire::kKindHello1);
    std::array<uint8_t, 16> nc{};
    nc.fill(0x3C);
    r.To(wire::Encode(wire::Cookie{nc}));
    auto a = r.fake.Take(wire::kKindHello1);
    auto am = a ? wire::DecodeHello1(*a) : std::nullopt;
    CHECK(am && am->cookie == nc && am->counter == 2);
    r.Set(103999);
    CHECK(r.fake.Drain(wire::kKindHello1) == 0);
    r.Set(104000);
    auto b = r.fake.Take(wire::kKindHello1);
    auto bm = b ? wire::DecodeHello1(*b) : std::nullopt;
    CHECK(bm && bm->cookie == nc && bm->counter == 3 && bm->mac == Hello1Mac(r.ticket, kMe, nc, 3));
    CHECK(r.fake.Drain(wire::kKindPing) >= 1);  // PING throughout (F10(b))
    r.Set(105000);
    auto c = r.fake.Take(wire::kKindHello1);  // still unanswered: again 1 s later
    auto cm = c ? wire::DecodeHello1(*c) : std::nullopt;
    CHECK(cm && cm->counter == 4 && cm->cookie == nc);
    CHECK(r.fake.Drain(wire::kKindPing) >= 1);
    const uint32_t oks = r.car.counters().hello_oks;
    r.To(wire::Encode(wire::HelloOk{3, {198, 51, 100, 7}, 54321}));  // an answer of this epoch
    CHECK(W([&] { return r.car.counters().hello_oks == oks + 1; }));
    r.Set(114999);
    CHECK(r.fake.Drain(wire::kKindHello1) == 0);  // no 1 s resend after it, no keep-alive before 10 s
    r.Set(115000);
    auto k = r.fake.Take(wire::kKindHello1);
    auto km = k ? wire::DecodeHello1(*k) : std::nullopt;
    CHECK(km && km->counter == 5);
    r.car.Stop();
  }
  {
    Rig r;
    CHECK(r.Up());
    CHECK(r.fake.Take(wire::kKindHello0).has_value());
    std::array<uint8_t, 16> c1{}, c2{};
    c1.fill(0x11);
    c2.fill(0x22);
    r.To(wire::Encode(wire::Cookie{c1}));  // COOKIE-triggered HELLO1 1 at 100000
    CHECK(r.fake.Take(wire::kKindHello1).has_value());
    r.Set(101000);  // unanswered: the ordinary resend, HELLO1 2
    auto rs = r.fake.Take(wire::kKindHello1);
    auto rsm = rs ? wire::DecodeHello1(*rs) : std::nullopt;
    CHECK(rsm && rsm->counter == 2);
    r.Set(101200);
    r.To(wire::Encode(wire::Cookie{c2}));  // 200 ms after the resend, 1200 ms after the last COOKIE-triggered HELLO1
    auto now = r.fake.Take(wire::kKindHello1, {}, 200);
    auto nm = now ? wire::DecodeHello1(*now) : std::nullopt;
    CHECK(nm && nm->cookie == c2 && nm->counter == 3);
    r.car.Stop();
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Sending, and the receive rule's drops. Wrong versions: a RELAY to a non-member; our number or the member's in the
// wrong field; another token; each drop guard removed (the datagram then reaches RecvForGame) or counted under
// another reason.
void SendAndReceiveRule() {
  Rig r;
  CHECK(r.Up() && r.Hello());
  const wire::Token tok = Tok(0x21);
  r.car.SetRoom(Room(tok, {kMe, 2}));
  const Bytes game = {9, 8, 7, 6, 5};
  CHECK(r.car.SendFromGame(2, game));
  auto rl = r.fake.Take(wire::kKindRelay, [](const Bytes& b) { return Chan(b, 0); });
  auto rm = rl ? wire::DecodeRelay(*rl) : std::nullopt;
  CHECK(rm && rm->from == kMe && rm->to == 2 && rm->token == tok && rm->chan == 0 && rm->payload == game);
  CHECK(!r.car.SendFromGame(5, game));  // not a member
  CHECK(r.fake.Drain(wire::kKindRelay, 60, [](const Bytes& b) { return Chan(b, 0); }) == 0);
  // a good RELAY from the member: delivered (the positive control of every drop below)
  r.To(RelayB(tok, 2, kMe, 0, {1, 2, 3}));
  Bytes d;
  uint32_t from = 0;
  CHECK(W([&] { return r.car.RecvForGame(&d, &from); }) && from == 2 && d == (Bytes{1, 2, 3}));
  const auto one = [&](const char* what, const std::function<void()>& send, uint32_t CarrierCounters::*field) {
    const CarrierCounters before = r.car.counters();
    send();
    const bool counted = W([&] { return r.car.counters().*field == before.*field + 1; });
    const CarrierCounters after = r.car.counters();
    const bool only = after.DroppedTotal() + after.held == before.DroppedTotal() + before.held + 1;
    const bool none = !r.car.RecvForGame(&d, &from);
    if (!(counted && only && none)) std::printf("  drop row %s: counted %d only %d none %d\n", what, counted, only, none);
    CHECK(counted && only && none);
  };
  one("token", [&] { r.To(RelayB(Tok(0x22), 2, kMe, 0, {1})); }, &CarrierCounters::drop_token);
  one("to", [&] { r.To(RelayB(tok, 2, 77, 0, {1})); }, &CarrierCounters::drop_to);
  {  // a 1211-byte payload cannot be encoded by rpo::wire: built by hand
    Bytes b = RelayB(tok, 2, kMe, 0, Bytes(1210, 1));
    b.push_back(1);
    one("payload 1211 (hand-built)", [&] { r.To(b); }, &CarrierCounters::drop_payload);
  }
  one("chan 1 of 7 bytes", [&] { r.To(RelayB(tok, 2, kMe, 1, Bytes(7, 1))); }, &CarrierCounters::drop_payload);
  one("source", [&] {
    Udp rogue;
    rogue.Open();
    rogue.Send(r.car.port(), RelayB(tok, 2, kMe, 0, {1}));
  }, &CarrierCounters::drop_source);
  one("from us", [&] { r.To(RelayB(tok, kMe, kMe, 0, {1})); }, &CarrierCounters::drop_from);
  // (Task 24b, F11: the Task 13 row "a DIRECT is drop_kind" is replaced by DirectDrops and the other direct groups)
  one("malformed", [&] { r.To(Bytes{0x44, 0x34, 0x52, 0x4D, 0x01, wire::kKindRelay, 1, 2}); },
      &CarrierCounters::drop_malformed);
  // an unknown `from`: held (D21), then dropped when the hold ends
  const uint32_t t0 = r.clock.load();
  one("unknown from (held)", [&] { r.To(RelayB(tok, 7, kMe, 0, {1})); }, &CarrierCounters::held);
  r.Set(t0 + 2000);
  CHECK(W([&] { return r.car.counters().held_expired == 1 && r.car.counters().held == 0; }));
  CHECK(!r.car.RecvForGame(&d, &from));
  // F7(a): the largest game payload, 1210 bytes, from a member is delivered whole
  {
    Bytes big(wire::kMaxGamePayload, 0x5A);
    big.back() = 0x01;
    r.To(RelayB(tok, 2, kMe, 0, big));
    CHECK(W([&] { return r.car.RecvForGame(&d, &from); }) && from == 2 && d == big);
  }
  // F7(c): after ClearRoom a RELAY with the old token is dropped as no_room
  r.car.ClearRoom();
  one("after ClearRoom", [&] { r.To(RelayB(tok, 2, kMe, 0, {1})); }, &CarrierCounters::drop_no_room);
  r.car.Stop();
}

// ---------------------------------------------------------------------------------------------------------------
// The inbound ring. Wrong versions: 255 or 257 slots; the oldest dropped instead of the newest; a block.
void InboundRing() {
  Rig r;
  CHECK(r.Up() && r.Hello());
  const wire::Token tok = Tok(0x31);
  r.car.SetRoom(Room(tok, {kMe, 2}));
  for (int i = 0; i < 257; ++i) {
    r.To(RelayB(tok, 2, kMe, 0, {uint8_t(i), uint8_t(i >> 8)}));
    if (i % 64 == 63) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  CHECK(W([&] {
    auto c = r.car.counters();
    return c.delivered + c.in_full == 257;
  }));
  const auto c = r.car.counters();
  CHECK(c.delivered == 256 && c.in_full == 1);
  int n = 0;
  bool order = true;
  Bytes d;
  uint32_t from = 0;
  while (r.car.RecvForGame(&d, &from)) {
    if (d.size() != 2 || (uint32_t(d[0]) | uint32_t(d[1]) << 8) != uint32_t(n)) order = false;
    ++n;
  }
  CHECK(n == 256 && order);
  // F7(e), the once-a-second "queue full" line (inbound: the same rule as outbound): one line at the first overflow,
  // none for a second overflow within 1 s of the carrier's clock, the next once the second has passed
  const auto full_lines = [] {
    int k = 0;
    for (const auto& l : g_log.All()) k += l.find("carrier: queue full:") != std::string::npos ? 1 : 0;
    return k;
  };
  CHECK(W([&] { return full_lines() == 1; }));
  const auto overflow = [&] {
    const uint32_t f = r.car.counters().in_full;
    for (int i = 0; i < 257; ++i) r.To(RelayB(tok, 2, kMe, 0, {1}));
    W([&] { return r.car.counters().in_full == f + 1; });
    while (r.car.RecvForGame(&d, &from)) {
    }
  };
  overflow();
  Quiet();
  CHECK(full_lines() == 1);
  r.Set(r.clock.load() + 1000);
  CHECK(W([&] { return full_lines() == 2; }));
  // F7(e), the outbound ring: with the transport stopped (nothing drains its 512-entry queue) the 768 game datagrams
  // after the first 512 wait in the ring until it holds 256; the next is dropped and counted out_full
  r.car.Stop();
  const Bytes g = {7};
  for (int i = 0; i < 512 + 256; ++i) r.car.SendFromGame(2, g);
  CHECK(r.car.counters().out_full == 0 && r.car.counters().relays_queued == 768);
  CHECK(r.car.SendFromGame(2, g));
  CHECK(r.car.counters().out_full == 1 && r.car.counters().relays_queued == 768);
}

// ---------------------------------------------------------------------------------------------------------------
// Probes. Wrong versions: PingMs from 1 or 2 answers; a mean; a probe period other than 250 ms; a probe not answered,
// or answered with chan 1 or another payload; SetRoom with the same token clearing the ping entries, or a new token
// keeping them (PR-13g).
void Probes() {
  Rig r;
  CHECK(r.Up() && r.Hello());
  const wire::Token tok = Tok(0x41);
  const uint32_t c0 = 200000;
  r.Set(c0);
  r.fake.Drain(wire::kKindPing);
  r.car.SetRoom(Room(tok, {kMe, 2}));
  const auto probe = [&](uint32_t want_t) -> std::optional<Bytes> {
    auto p = r.fake.Take(wire::kKindRelay, [](const Bytes& b) { return Chan(b, 1); });
    auto m = p ? wire::DecodeRelay(*p) : std::nullopt;
    if (!m || m->to != 2 || m->from != kMe || m->token != tok || m->payload.size() != 8) return std::nullopt;
    const uint32_t t = uint32_t(m->payload[4]) | uint32_t(m->payload[5]) << 8 | uint32_t(m->payload[6]) << 16 |
                       uint32_t(m->payload[7]) << 24;
    if (t != want_t) return std::nullopt;
    return m->payload;
  };
  const auto answer = [&](const Bytes& payload, uint32_t n_before) {
    r.To(RelayB(tok, 2, kMe, 2, payload));
    return W([&] { return r.car.counters().probe_answers == n_before + 1; });
  };
  auto p1 = probe(c0);
  CHECK(p1.has_value());
  r.Set(c0 + 40);
  CHECK(p1 && answer(*p1, 0));
  r.Set(c0 + 249);
  CHECK(r.fake.Drain(wire::kKindRelay, 60, [](const Bytes& b) { return Chan(b, 1); }) == 0);
  r.Set(c0 + 250);
  auto p2 = probe(c0 + 250);
  CHECK(p2.has_value());
  r.Set(c0 + 310);
  CHECK(p2 && answer(*p2, 1));
  CHECK(r.car.PingMs(2) == std::nullopt && r.car.DelayRttMs(2) == std::nullopt);  // two answers
  r.Set(c0 + 500);
  auto p3 = probe(c0 + 500);
  CHECK(p3.has_value());
  r.Set(c0 + 550);
  CHECK(p3 && answer(*p3, 2));
  CHECK(r.car.PingMs(2) == std::optional<uint32_t>(50) && r.car.DelayRttMs(2) == std::optional<uint32_t>(50));  // 40, 60, 50
  // a member's probe is answered with chan 2, its payload echoed
  const Bytes theirs = {1, 2, 3, 4, 5, 6, 7, 8};
  r.To(RelayB(tok, 2, kMe, 1, theirs));
  auto ans = r.fake.Take(wire::kKindRelay, [](const Bytes& b) { return Chan(b, 2); });
  auto am = ans ? wire::DecodeRelay(*ans) : std::nullopt;
  CHECK(am && am->from == kMe && am->to == 2 && am->token == tok && am->payload == theirs);
  {  // F7(b): an answer at the round-trip limit counts, one past it does not (40 50 60 60000: the median stays 50)
    const auto ans_at = [&](uint32_t t) {
      Bytes p;
      for (int i = 0; i < 4; ++i) p.push_back(uint8_t(99 >> (8 * i)));
      for (int i = 0; i < 4; ++i) p.push_back(uint8_t(t >> (8 * i)));
      r.To(RelayB(tok, 2, kMe, 2, p));
    };
    const uint32_t a0 = r.car.counters().probe_answers;
    ans_at(c0 + 550 - Carrier::kMaxRttMs);
    CHECK(W([&] { return r.car.counters().probe_answers == a0 + 1; }));
    ans_at(c0 + 550 - Carrier::kMaxRttMs - 1);
    r.To(RelayB(tok, 2, kMe, 0, {0x77}));  // a marker behind it: once it is delivered the answer was handled
    Bytes md;
    uint32_t mf = 0;
    CHECK(W([&] { return r.car.RecvForGame(&md, &mf); }) && md == Bytes{0x77});
    CHECK(r.car.counters().probe_answers == a0 + 1);
    CHECK(r.car.PingMs(2) == std::optional<uint32_t>(50));
  }
  // MEMBERS again with the same token: the entry stays; without the member: it goes; a new token clears it
  r.car.SetRoom(Room(tok, {kMe, 2}));
  CHECK(r.car.PingMs(2) == std::optional<uint32_t>(50));
  r.car.SetRoom(Room(tok, {kMe, 2, 3}));
  CHECK(r.car.PingMs(2) == std::optional<uint32_t>(50));
  r.car.SetRoom(Room(Tok(0x42), {kMe, 2, 3}));
  CHECK(r.car.PingMs(2) == std::nullopt);
  r.car.Stop();
  Rig q;  // the same token without the member forgets it
  CHECK(q.Up() && q.Hello());
  q.Set(300000);
  q.car.SetRoom(Room(tok, {kMe, 2}));
  for (uint32_t i = 0; i < 3; ++i) {
    q.Set(300000 + 250 * i);
    auto p = q.fake.Take(wire::kKindRelay, [](const Bytes& b) { return Chan(b, 1); });
    auto m = p ? wire::DecodeRelay(*p) : std::nullopt;
    q.Set(300000 + 250 * i + 20);
    if (m) q.To(RelayB(tok, 2, kMe, 2, m->payload));
    W([&] { return q.car.counters().probe_answers == i + 1; });
  }
  CHECK(q.car.PingMs(2) == std::optional<uint32_t>(20) && q.car.DelayRttMs(2) == std::optional<uint32_t>(20));
  // Jittery sequence: 7 x 100 ms + 3 x 240 ms (< kProbeEveryMs so answers do not emit extra probes);
  // total 13 samples (3x20, 7x100, 3x240) -> median of newest 9 stays 100, p90 (index 11) catches 240
  for (uint32_t i = 3; i < 13; ++i) {
    const uint32_t rtt = (i >= 10) ? 240u : 100u;
    const uint32_t t = 301000 + 500 * (i - 3);
    q.Set(t);
    auto p = q.fake.Take(wire::kKindRelay, [](const Bytes& b) { return Chan(b, 1); });
    auto m = p ? wire::DecodeRelay(*p) : std::nullopt;
    q.Set(t + rtt);
    if (m) q.To(RelayB(tok, 2, kMe, 2, m->payload));
    W([&] { return q.car.counters().probe_answers == i + 1; });
  }
  CHECK(q.car.PingMs(2) == std::optional<uint32_t>(100) && q.car.DelayRttMs(2) == std::optional<uint32_t>(240));
  q.car.SetRoom(Room(tok, {kMe, 3}));
  CHECK(q.car.PingMs(2) == std::nullopt && q.car.DelayRttMs(2) == std::nullopt);
  q.car.Stop();
}

// ---------------------------------------------------------------------------------------------------------------
// Held datagrams (D21). Wrong versions: no hold (dropped at once); delivered out of order; a hold of 1999 or 2001 ms
// (the 1999 ms check and the 2000 ms check); 31 or 33 places; a hold without a room; held datagrams kept across a
// new token.
void Held() {
  const wire::Token tok = Tok(0x51);
  Bytes d;
  uint32_t from = 0;
  {  // MEMBERS naming 2 at 1500 ms: the three, in order
    Rig r;
    CHECK(r.Up() && r.Hello());
    r.Set(400000);
    r.car.SetRoom(Room(tok, {kMe, 1}));
    for (uint8_t i = 0; i < 3; ++i) r.To(RelayB(tok, 2, kMe, 0, {uint8_t(0xA0 + i)}));
    CHECK(W([&] { return r.car.counters().held == 3; }));
    CHECK(!r.car.RecvForGame(&d, &from));
    r.Set(401500);
    r.car.SetRoom(Room(tok, {kMe, 1, 2}));
    std::vector<uint8_t> seen;
    while (r.car.RecvForGame(&d, &from)) seen.push_back(from == 2 && d.size() == 1 ? d[0] : 0);
    CHECK(seen == (std::vector<uint8_t>{0xA0, 0xA1, 0xA2}));
    CHECK(r.car.counters().held == 0 && r.car.counters().held_expired == 0);
    r.car.Stop();
  }
  {  // F6(a): 2 and 7 held, interleaved; a MEMBERS naming only 2: 2's three in arrival order, 7's two stay held and
     // are dropped at 2000 ms (held_expired 2)
    Rig r;
    CHECK(r.Up() && r.Hello());
    r.Set(400000);
    r.car.SetRoom(Room(tok, {kMe, 1}));
    const std::vector<std::pair<uint32_t, uint8_t>> sent = {{2, 0xB0}, {7, 0x70}, {2, 0xB1}, {7, 0x71}, {2, 0xB2}};
    for (const auto& [f, b] : sent) r.To(RelayB(tok, f, kMe, 0, {b}));
    CHECK(W([&] { return r.car.counters().held == 5; }));
    r.Set(400500);
    r.car.SetRoom(Room(tok, {kMe, 1, 2}));
    std::vector<uint8_t> seen;
    while (r.car.RecvForGame(&d, &from)) seen.push_back(from == 2 && d.size() == 1 ? d[0] : 0);
    CHECK(seen == (std::vector<uint8_t>{0xB0, 0xB1, 0xB2}));
    CHECK(r.car.counters().held == 2 && r.car.counters().held_released == 3);
    r.Set(401999);
    Quiet();
    CHECK(r.car.counters().held == 2 && r.car.counters().held_expired == 0);
    r.Set(402000);
    CHECK(W([&] { return r.car.counters().held_expired == 2 && r.car.counters().held == 0; }));
    CHECK(!r.car.RecvForGame(&d, &from));
    r.car.Stop();
  }
  {  // F2: the held age (a stamp newer than `now` is age 0, never a wrapped huge age that drops it at once)
    CHECK(HeldAgeMs(1000, 1001) == 0);
    CHECK(HeldAgeMs(1000, 1000 + 0x7FFFFFFFu) == 0);
    CHECK(HeldAgeMs(5000, 3000) == 2000 && HeldAgeMs(5000, 3000) >= Carrier::kHoldMs);
    CHECK(HeldAgeMs(5000, 3001) == 1999 && HeldAgeMs(5000, 3001) < Carrier::kHoldMs);
    CHECK(HeldAgeMs(5, 0xFFFFFFFFu) == 6);  // across the clock's wrap
  }
  {  // no MEMBERS: still held at 1999 ms, dropped at 2000 ms
    Rig r;
    CHECK(r.Up() && r.Hello());
    r.Set(400000);
    r.car.SetRoom(Room(tok, {kMe, 1}));
    for (uint8_t i = 0; i < 3; ++i) r.To(RelayB(tok, 2, kMe, 0, {i}));
    CHECK(W([&] { return r.car.counters().held == 3; }));
    r.Set(401999);
    Quiet();
    CHECK(r.car.counters().held == 3 && r.car.counters().held_expired == 0);
    r.Set(402000);
    CHECK(W([&] { return r.car.counters().held_expired == 3; }));
    r.car.SetRoom(Room(tok, {kMe, 1, 2}));
    CHECK(!r.car.RecvForGame(&d, &from) && r.car.counters().held == 0);
    r.car.Stop();
  }
  {  // MEMBERS at 1999 ms still delivers
    Rig r;
    CHECK(r.Up() && r.Hello());
    r.Set(400000);
    r.car.SetRoom(Room(tok, {kMe, 1}));
    r.To(RelayB(tok, 2, kMe, 0, {0x55}));
    CHECK(W([&] { return r.car.counters().held == 1; }));
    r.clock = 401999;  // no tick in between matters: SetRoom reads the clock itself
    r.car.SetRoom(Room(tok, {kMe, 1, 2}));
    CHECK(r.car.RecvForGame(&d, &from) && from == 2 && d == Bytes{0x55});
    r.car.Stop();
  }
  {  // 33: 32 held, 1 dropped
    Rig r;
    CHECK(r.Up() && r.Hello());
    r.car.SetRoom(Room(tok, {kMe, 1}));
    for (int i = 0; i < 33; ++i) r.To(RelayB(tok, 2, kMe, 0, {uint8_t(i)}));
    CHECK(W([&] { return r.car.counters().held + r.car.counters().held_overflow == 33; }));
    CHECK(r.car.counters().held == 32 && r.car.counters().held_overflow == 1);
    // a new token clears what is held
    r.car.SetRoom(Room(Tok(0x52), {kMe, 1, 2}));
    CHECK(!r.car.RecvForGame(&d, &from) && r.car.counters().held == 0 && r.car.counters().held_cleared == 32);
    r.car.Stop();
  }
  {  // no room: dropped at once, nothing held
    Rig r;
    CHECK(r.Up() && r.Hello());
    r.To(RelayB(tok, 2, kMe, 0, {1}));
    CHECK(W([&] { return r.car.counters().drop_no_room == 1; }));
    CHECK(r.car.counters().held == 0);
    r.car.SetRoom(Room(tok, {kMe, 2}));
    CHECK(!r.car.RecvForGame(&d, &from));
    r.car.Stop();
  }
}

// ---------------------------------------------------------------------------------------------------------------
// The room is kept (D20). Wrong versions: SetTicket or a COOKIE clearing the room or its token; a new MEMBERS not
// replacing both.
void RoomKept() {
  Rig r;
  CHECK(r.Up() && r.Hello());
  const wire::Token t1 = Tok(0x61), t2 = Tok(0x62);
  r.car.SetRoom(Room(t1, {kMe, 2}));
  r.car.SetTicket(Ticket(0x70));
  r.ticket = Ticket(0x70);
  CHECK(r.Hello(0xA0));  // the re-hello under the new ticket (G2: SetTicket cleared the COOKIE window; no clock advance)
  std::array<uint8_t, 16> restart{};
  restart.fill(0xEE);
  r.Set(r.clock.load() + 1000);  // past the 1 s COOKIE window of the re-hello's COOKIE-triggered HELLO1 (F10; G2 keeps it)
  r.To(wire::Encode(wire::Cookie{restart}));  // the server restarted: a new COOKIE
  CHECK(r.fake.Take(wire::kKindHello1, [&](const Bytes& b) {
    auto m = wire::DecodeHello1(b);
    return m && m->cookie == restart;
  }).has_value());
  const Bytes g = {4, 4};
  CHECK(r.car.SendFromGame(2, g));
  auto rl = r.fake.Take(wire::kKindRelay, [](const Bytes& b) { return Chan(b, 0); });
  auto rm = rl ? wire::DecodeRelay(*rl) : std::nullopt;
  CHECK(rm && rm->token == t1 && rm->to == 2 && rm->payload == g);
  r.To(RelayB(t1, 2, kMe, 0, {6}));
  Bytes d;
  uint32_t from = 0;
  CHECK(W([&] { return r.car.RecvForGame(&d, &from); }) && from == 2 && d == Bytes{6});
  r.car.SetRoom(Room(t2, {kMe, 3}));
  CHECK(!r.car.SendFromGame(2, g));
  CHECK(r.car.SendFromGame(3, g));
  auto r3 = r.fake.Take(wire::kKindRelay, [](const Bytes& b) {
    auto m = wire::DecodeRelay(b);
    return m && m->chan == 0 && m->to == 3;
  });
  auto r3m = r3 ? wire::DecodeRelay(*r3) : std::nullopt;
  CHECK(r3m && r3m->token == t2);
  const uint32_t tk = r.car.counters().drop_token;
  r.To(RelayB(t1, 2, kMe, 0, {6}));
  CHECK(W([&] { return r.car.counters().drop_token == tk + 1; }));
  r.car.ClearRoom();
  CHECK(!r.car.SendFromGame(3, g));
  r.car.Stop();
}

// ---------------------------------------------------------------------------------------------------------------
// Locks (R92(b), #0802): SetRoom 10 000 times alternating {us, 2} / {us, 3} under ONE token while RELAYs from 2, 3 and
// 9 arrive. Pass: no crash; every delivered `from` is 2 or 3; at the end delivered + dropped + held = fed (read once,
// after both threads ended and the carrier went quiet).
void Locks() {
  Rig r;
  CHECK(r.Up() && r.Hello());
  const wire::Token tok = Tok(0x71);
  r.car.SetRoom(Room(tok, {kMe, 2}));
  std::atomic<bool> feeding{true};
  std::atomic<int> fed{0};
  // F6(b): the carrier's clock moves on during the run (kHoldMs per 32 datagrams fed), so held datagrams expire and
  // the 32 places do not stay full of 9's; both threads pace themselves so they overlap past the first 100 ms
  std::atomic<bool> setting{true};
  std::thread setter([&] {
    for (int i = 0; i < 10000; ++i) {
      r.car.SetRoom(Room(tok, {kMe, i % 2 == 0 ? 3u : 2u}));
      if (i % 100 == 99) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    setting = false;
  });
  std::thread feeder([&] {
    const uint32_t froms[3] = {2, 3, 9};
    for (int i = 0; i < 6000; ++i) {
      r.To(RelayB(tok, froms[i % 3], kMe, 0, {uint8_t(i)}));
      ++fed;
      if (i % 32 == 31) {
        r.clock += Carrier::kHoldMs;  // what this batch left held expires at the next tick
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
    }
    feeding = false;
  });
  int delivered = 0;
  bool only_members = true;
  Bytes d;
  uint32_t from = 0;
  const auto t_run = Clock::now();
  std::optional<uint32_t> released_at_100;
  while (feeding.load() || setting.load()) {
    while (r.car.RecvForGame(&d, &from)) {
      ++delivered;
      if (from != 2 && from != 3) only_members = false;
    }
    if (!released_at_100 && Clock::now() - t_run >= std::chrono::milliseconds(100))
      released_at_100 = r.car.counters().held_released;
    std::this_thread::yield();
  }
  const bool setter_outlived_100 = released_at_100.has_value();
  setter.join();
  feeder.join();
  bool balanced = W([&] {
    while (r.car.RecvForGame(&d, &from)) {
      ++delivered;
      if (from != 2 && from != 3) only_members = false;
    }
    const auto c = r.car.counters();
    return uint32_t(delivered) + c.DroppedTotal() + c.held == uint32_t(fed.load());
  });
  const auto c = r.car.counters();
  const uint32_t late = released_at_100 ? c.held_released - *released_at_100 : 0;
  std::printf("  locks: fed %d delivered %d dropped %u (in_full %u overflow %u expired %u) held at end %u; released by "
              "SetRoom %u, of them after the first 100 ms %u; run %lld ms\n",
              fed.load(), delivered, c.DroppedTotal(), c.in_full, c.held_overflow, c.held_expired, c.held,
              c.held_released, late,
              (long long)std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t_run).count());
  CHECK(only_members);
  CHECK(balanced);
  CHECK(delivered > 0);
  CHECK(setter_outlived_100 && late > 0);  // SetRoom delivered held datagrams throughout, not only at the start
  CHECK(c.held_expired > 0);               // the clock moved: held datagrams expired during the run
  r.car.Stop();
}

// ---------------------------------------------------------------------------------------------------------------
// The direct path (Phase 6, Task 24b; rulings F4-F14, F18). The Task 13 groups above keep port 0 member endpoints
// (unusable: relay-only, their meaning unchanged). The carrier under test has allow_private (loopback members usable)
// and a log of its own (grepped per carrier by DirectLogs); each member is a loopback socket (a Fake: it keeps what it received) whose port is its
// MEMBERS endpoint, or a second real carrier. The clock is the test's. Timing from the named constants (rpo_paths.h):
// a usable introduction at t anchors probe slots at t + 250k (kFastEveryMs) for 10 s; 3 direct answers with
// third - first < 2000 (kSwitchWithinMs) switch; on DIRECT, now - L >= 1500 (kSilenceMs) falls back (L = the switch or
// the last answer) and re-anchors at that now; the caps allow a send while fewer than 4 (per member) / 32 (in total)
// recorded sends s have now - s < 1000. The carrier's 250 ms path probe timer (kProbeEveryMs) fires at the first wake
// with a room and then whenever now - its last firing >= 250.

constexpr uint32_t kB = 0x002002;  // the second carrier's number (8194)

std::deque<Lines> g_own_logs;
struct LogCheck {
  Lines* lines;
  std::vector<uint16_t> ports;  // the ports that must not appear: fakes, 54321, every OTHER member endpoint's port
  std::string label;
};
std::vector<LogCheck> g_log_checks;
Lines* OwnLog() {
  g_own_logs.emplace_back();
  return &g_own_logs.back();
}
int Count(Lines* l, const std::string& line) {
  int n = 0;
  for (const auto& s : l->All()) n += s == line ? 1 : 0;
  return n;
}
int CountPrefix(Lines* l, const std::string& prefix) {
  int n = 0;
  for (const auto& s : l->All()) n += s.rfind(prefix, 0) == 0 ? 1 : 0;
  return n;
}

// The carrier's next DIRECT chan 1 probe at `peer` to member n, sent at want_t (its t_ms); its payload, or nullopt.
std::optional<Bytes> TakeProbe(Fake& peer, const wire::Token& tok, uint32_t n, uint32_t want_t, uint32_t me = kMe) {
  auto p = peer.Take(wire::kKindDirect, [&](const Bytes& b) {
    auto x = wire::DecodeDirect(b);
    return x && x->chan == 1 && x->from == me && x->to == n && x->token == tok && x->payload.size() == 8 &&
           Le32(x->payload, 4) == want_t;
  });
  if (!p) return std::nullopt;
  return wire::DecodeDirect(*p)->payload;
}
// The peer n answers a direct probe as DIRECT chan 2 (the payload echoed; with t_shift the echoed t_ms is moved back by
// it, so a round trip read from the echo would be t_shift longer than one read from the stored send time).
bool Answer(Rig& r, Fake& peer, const wire::Token& tok, uint32_t n, Bytes payload, uint32_t t_shift = 0) {
  const uint32_t t = Le32(payload, 4) - t_shift;
  for (int i = 0; i < 4; ++i) payload[size_t(4 + i)] = uint8_t(t >> (8 * i));
  const uint32_t before = r.car.counters().direct_answers;
  peer.u.Send(r.car.port(), DirectB(tok, n, kMe, 2, payload));
  return W([&] { return r.car.counters().direct_answers == before + 1; });
}
// Introduced at t0 (the slots t0, t0 + 250, t0 + 500): the peer answers the three slot probes at once; the third
// answer (span 500 < 2000) switches the member to DIRECT.
bool ToDirect(Rig& r, Fake& peer, const wire::Token& tok, uint32_t n, uint32_t t0, uint32_t t_shift = 0) {
  const uint32_t sw = r.car.counters().switches;
  for (uint32_t k = 0; k < 3; ++k) {
    if (k > 0) r.Set(t0 + 250 * k);
    auto p = TakeProbe(peer, tok, n, t0 + 250 * k);
    if (!p || !Answer(r, peer, tok, n, *p, t_shift)) return false;
  }
  return r.car.counters().switches == sw + 1;
}

// Test 1 (plan Task 24 Step 1): on RELAY a game datagram leaves as kind 7 to the server and nothing goes to the member;
// on DIRECT as kind 8 to the member's MEMBERS endpoint and nothing goes to the server. Wrong versions: both paths
// (F12 "never both"); the DIRECT sent to the server (the out ring without destinations); DIRECT before the switch.
void DirectSend() {
  Lines* log = OwnLog();
  Rig r;
  Fake peer;
  CHECK(peer.u.Open() && r.Up(true, false, log));
  const wire::Token tok = Tok(0x91);
  const uint32_t t0 = 500000;
  r.Set(t0);
  r.car.SetRoom(RoomEp(tok, {{kMe, r.Ep()}, {2, peer.u.Ep()}}));
  const Bytes g1 = {1, 2, 3};
  CHECK(r.car.SendFromGame(2, g1));
  auto rl = r.fake.Take(wire::kKindRelay, [&](const Bytes& b) {
    auto m = wire::DecodeRelay(b);
    return m && m->chan == 0 && m->payload == g1;
  });
  CHECK(rl.has_value());
  CHECK(peer.Drain(wire::kKindDirect, 60, [](const Bytes& b) { return DChan(b, 0); }) == 0);
  CHECK(r.car.counters().relays_queued == 1 && r.car.counters().direct_sent == 0);
  CHECK(ToDirect(r, peer, tok, 2, t0));
  CHECK(W([&] { return Count(log, "carrier: path 2 direct (3 answers)") == 1; }));
  const Bytes g2 = {4, 5, 6, 7};
  CHECK(r.car.SendFromGame(2, g2));
  auto dg = peer.Take(wire::kKindDirect, [](const Bytes& b) { return DChan(b, 0); });
  auto dm = dg ? wire::DecodeDirect(*dg) : std::nullopt;
  CHECK(dm && dm->from == kMe && dm->to == 2 && dm->token == tok && dm->payload == g2);
  CHECK(r.fake.Drain(wire::kKindRelay, 60, [](const Bytes& b) { return Chan(b, 0); }) == 0);
  CHECK(r.car.counters().direct_sent == 1 && r.car.counters().relays_queued == 1);
  r.car.Stop();
  g_log_checks.push_back({log, {54321, r.fake.u.port, peer.u.port}, "direct send"});
}

// Test 2: the DIRECT receive rule. Positive control first (a DIRECT chan 0 from member 2 while our own path to 2 is
// RELAY: delivered, F8); then each drop raises its own counter by exactly 1 and delivers nothing. Wrong versions: each
// guard removed (the datagram reaches the game) or counted under another reason; the source test skipped; the self-echo
// taken (own number given a path state: the "self" socket is our own MEMBERS endpoint); a DIRECT held (D21 is RELAY
// only); chan 0 delivered only on our DIRECT.
void DirectDrops() {
  Lines* log = OwnLog();
  Rig r;
  Fake peer, self, rogue, seven;
  CHECK(peer.u.Open() && self.u.Open() && rogue.u.Open() && seven.u.Open() && r.Up(true, false, log));
  const wire::Token tok = Tok(0x92);
  r.Set(510000);
  r.car.SetRoom(RoomEp(tok, {{kMe, self.u.Ep()}, {2, peer.u.Ep()}, {4, Endpoint{{127, 0, 0, 1}, 0}}}));
  Bytes d;
  uint32_t from = 0;
  peer.u.Send(r.car.port(), DirectB(tok, 2, kMe, 0, {1, 2, 3}));
  CHECK(W([&] { return r.car.RecvForGame(&d, &from); }) && from == 2 && d == (Bytes{1, 2, 3}));
  CHECK(r.car.counters().direct_received == 1 && r.car.counters().delivered == 1 && r.car.counters().switches == 0);
  const auto one = [&](const char* what, const std::function<void()>& send, uint32_t CarrierCounters::*field) {
    const CarrierCounters before = r.car.counters();
    send();
    const bool counted = W([&] { return r.car.counters().*field == before.*field + 1; });
    const CarrierCounters after = r.car.counters();
    const bool only = after.DroppedTotal() + after.held == before.DroppedTotal() + before.held + 1;
    const bool none = !r.car.RecvForGame(&d, &from);
    if (!(counted && only && none)) std::printf("  direct drop row %s: counted %d only %d none %d\n", what, counted, only, none);
    CHECK(counted && only && none);
  };
  one("token", [&] { peer.u.Send(r.car.port(), DirectB(Tok(0x93), 2, kMe, 0, {1})); }, &CarrierCounters::drop_token);
  one("from a non-member", [&] { seven.u.Send(r.car.port(), DirectB(tok, 7, kMe, 0, {1})); },
      &CarrierCounters::drop_from);
  one("from our own number (self-echo)", [&] { self.u.Send(r.car.port(), DirectB(tok, kMe, kMe, 0, {1})); },
      &CarrierCounters::drop_from);
  one("to another number", [&] { peer.u.Send(r.car.port(), DirectB(tok, 2, 77, 0, {1})); }, &CarrierCounters::drop_to);
  one("from another source", [&] { rogue.u.Send(r.car.port(), DirectB(tok, 2, kMe, 0, {1})); },
      &CarrierCounters::direct_drop_source);
  one("from the server's endpoint", [&] { r.To(DirectB(tok, 2, kMe, 0, {1})); }, &CarrierCounters::direct_drop_source);
  one("member with an unusable endpoint", [&] { peer.u.Send(r.car.port(), DirectB(tok, 4, kMe, 0, {1})); },
      &CarrierCounters::direct_drop_unusable);
  one("chan 1 of 7 bytes", [&] { peer.u.Send(r.car.port(), DirectB(tok, 2, kMe, 1, Bytes(7, 1))); },
      &CarrierCounters::drop_payload);
  {  // a 1211-byte payload cannot be encoded by rpo::wire: built by hand
    Bytes b = DirectB(tok, 2, kMe, 0, Bytes(1210, 1));
    b.push_back(1);
    one("payload 1211 (hand-built)", [&] { peer.u.Send(r.car.port(), b); }, &CarrierCounters::drop_payload);
  }
  one("malformed", [&] { peer.u.Send(r.car.port(), Bytes{0x44, 0x34, 0x52, 0x4D, 0x01, wire::kKindDirect, 1, 2}); },
      &CarrierCounters::drop_malformed);
  // never held: 7 becomes a member (its own endpoint) after its DIRECT was dropped: nothing is delivered
  r.car.SetRoom(RoomEp(tok, {{kMe, self.u.Ep()}, {2, peer.u.Ep()}, {4, Endpoint{{127, 0, 0, 1}, 0}}, {7, seven.u.Ep()}}));
  Quiet();
  CHECK(!r.car.RecvForGame(&d, &from) && r.car.counters().held == 0);
  // the largest game payload as DIRECT is delivered whole
  {
    Bytes big(wire::kMaxGamePayload, 0x5B);
    big.back() = 0x02;
    peer.u.Send(r.car.port(), DirectB(tok, 2, kMe, 0, big));
    CHECK(W([&] { return r.car.RecvForGame(&d, &from); }) && from == 2 && d == big);
  }
  r.car.ClearRoom();
  one("after ClearRoom", [&] { peer.u.Send(r.car.port(), DirectB(tok, 2, kMe, 0, {1})); },
      &CarrierCounters::drop_no_room);
  CHECK(r.car.counters().direct_received == 2);
  r.car.Stop();
  g_log_checks.push_back({log, {54321, r.fake.u.port, peer.u.port, self.u.port, rogue.u.port, seven.u.port}, "direct drops"});
}

// Tests 3 and 4: two real carriers introduced to each other (A = kMe, B = kB; each its own fake server, so the relay
// does not join them and every answer is direct). Slots t0, t0 + 250, t0 + 500 at both; each answers the other's probe
// at once: both switch at t0 + 500 (span 500 < 2000), game datagrams cross both ways as kind 8. Then B stops; L = t0 +
// 500 (A's last answer). At t0 + 1900 the path probe goes (timer: 1400 since t0 + 500), no fall-back (1400 < 1500); at
// t0 + 1999 none (1499); at t0 + 2000 (1500 since L; the timer last fired at t0 + 1900, 100 < 250: not a timer wake)
// A falls back and its next game datagram is a RELAY. Wrong versions: chan 1 answered as RELAY (no direct answer: no
// switch); OnTick only on timer wakes (no fall-back at t0 + 2000); the fall-back at 1499.
void TwoCarriers() {
  Lines* la = OwnLog();
  Lines* lb = OwnLog();
  Rig a, b;
  CHECK(a.Up(true, false, la, kMe) && b.Up(true, false, lb, kB));
  const uint16_t a_port = a.car.port(), b_port = b.car.port();
  const wire::Token tok = Tok(0x94);
  const uint32_t t0 = 600000;
  const auto both = [&](uint32_t t) { SetBoth(a, b, t); };
  both(t0);
  const wire::Members m = RoomEp(tok, {{kMe, a.Ep()}, {kB, b.Ep()}});
  a.car.SetRoom(m);
  b.car.SetRoom(m);
  for (uint32_t k = 0; k < 3; ++k) {
    both(t0 + 250 * k);
    CHECK(W([&] { return a.car.counters().direct_answers == k + 1 && b.car.counters().direct_answers == k + 1; }));
  }
  CHECK(a.car.counters().switches == 1 && b.car.counters().switches == 1);
  CHECK(W([&] {
    return Count(la, "carrier: path 8194 direct (3 answers)") == 1 && Count(lb, "carrier: path 4097 direct (3 answers)") == 1;
  }));
  Bytes d;
  uint32_t from = 0;
  CHECK(a.car.SendFromGame(kB, Bytes{0xAB}));
  CHECK(W([&] { return b.car.RecvForGame(&d, &from); }) && from == kMe && d == Bytes{0xAB});
  CHECK(b.car.SendFromGame(kMe, Bytes{0xBA}));
  CHECK(W([&] { return a.car.RecvForGame(&d, &from); }) && from == kB && d == Bytes{0xBA});
  const CarrierCounters ca = a.car.counters(), cb = b.car.counters();
  CHECK(ca.direct_sent == 1 && ca.direct_received == 1 && cb.direct_sent == 1 && cb.direct_received == 1);
  CHECK(a.fake.Drain(wire::kKindRelay, 60, [](const Bytes& x) { return Chan(x, 0); }) == 0 &&
        b.fake.Drain(wire::kKindRelay, 60, [](const Bytes& x) { return Chan(x, 0); }) == 0);
  // test 4: silence
  b.car.Stop();
  a.Set(t0 + 1900);
  CHECK(a.car.counters().fall_backs == 0);
  a.Set(t0 + 1999);
  Quiet();
  CHECK(a.car.counters().fall_backs == 0 && Count(la, "carrier: path 8194 relay (no direct answer for 1500 ms)") == 0);
  a.Set(t0 + 2000);
  CHECK(W([&] {
    return a.car.counters().fall_backs == 1 && Count(la, "carrier: path 8194 relay (no direct answer for 1500 ms)") == 1;
  }));
  CHECK(a.car.SendFromGame(kB, Bytes{0xCD}));
  auto rl = a.fake.Take(wire::kKindRelay, [](const Bytes& x) {
    auto r = wire::DecodeRelay(x);
    return r && r->chan == 0 && r->to == kB && r->payload == Bytes{0xCD};
  });
  CHECK(rl.has_value());
  // direct probes A sent: slots t0, +250, +500; the path probe at t0 + 1900; the re-anchored slot at t0 + 2000 = 5
  CHECK(a.car.counters().direct_probes_sent == 5 && a.car.counters().direct_sent == 1);
  a.car.ClearRoom();
  CHECK(W([&] {
    return Count(la, "carrier: direct 8194: switches 1 fall-backs 1 probes 5 answers 3 sent 1 received 1") == 1;
  }));
  a.car.Stop();
  g_log_checks.push_back({la, {54321, a.fake.u.port, b.fake.u.port, b_port}, "two carriers A"});
  g_log_checks.push_back({lb, {54321, a.fake.u.port, b.fake.u.port, a_port}, "two carriers B"});
}

// Test 5 (F4, check 6): A blocks DIRECT, B is open; 30 s of the fake clock in 250 ms steps. A's probes reach B and B
// answers them (DIRECT), A drops the answers; B's probes are dropped by A: neither switches. Wrong versions:
// block_direct ignored (A switches); a peer's probe counted as an answer (B switches); the blocked line every time.
void Blocked() {
  Lines* la = OwnLog();
  Lines* lb = OwnLog();
  Rig a, b;
  CHECK(a.Up(true, true, la, kMe) && b.Up(true, false, lb, kB));
  const wire::Token tok = Tok(0x95);
  const uint32_t t0 = 700000;
  a.clock = t0;
  b.clock = t0;
  const wire::Members m = RoomEp(tok, {{kMe, a.Ep()}, {kB, b.Ep()}});
  a.car.SetRoom(m);
  b.car.SetRoom(m);
  for (uint32_t k = 0; k <= 120; ++k) SetBoth(a, b, t0 + 250 * k);
  Quiet();
  const CarrierCounters ca = a.car.counters(), cb = b.car.counters();
  std::printf("  blocked: A direct_blocked %u probes %u switches %u; B answers sent %u probes %u switches %u\n",
              ca.direct_blocked, ca.direct_probes_sent, ca.switches, cb.probe_answers_sent, cb.direct_probes_sent,
              cb.switches);
  CHECK(ca.switches == 0 && cb.switches == 0);
  CHECK(ca.direct_blocked > 0 && ca.direct_answers == 0 && cb.direct_answers == 0);
  CHECK(cb.probe_answers_sent > 0 && ca.direct_probes_sent > 0 && cb.direct_probes_sent > 0);  // F4's path was driven
  CHECK(W([&] { return Count(la, "carrier: path 8194 relay (blocked)") == 1; }));
  CHECK(CountPrefix(lb, "carrier: path ") == 0);
  const uint16_t ap = a.car.port(), bp = b.car.port();
  a.car.Stop();
  b.car.Stop();
  g_log_checks.push_back({la, {54321, a.fake.u.port, b.fake.u.port, bp}, "blocked A"});
  g_log_checks.push_back({lb, {54321, a.fake.u.port, b.fake.u.port, ap}, "blocked B"});
}

// Test 6: answers that do not count. An unknown id (once, then twice more within 2 s: a mutant taking any id would
// switch at the third), an answer to a real probe sent twice (an id counts once), and three RELAY chan 2 answers (they
// fill the relay window and never touch the path state).
void Unsolicited() {
  Lines* log = OwnLog();
  Rig r;
  Fake peer;
  CHECK(peer.u.Open() && r.Up(true, false, log));
  const wire::Token tok = Tok(0x96);
  const uint32_t t0 = 800000;
  r.Set(t0);
  r.car.SetRoom(RoomEp(tok, {{kMe, r.Ep()}, {2, peer.u.Ep()}}));
  const auto bogus = [&](uint32_t id) {
    Bytes p;
    for (int i = 0; i < 4; ++i) p.push_back(uint8_t(id >> (8 * i)));
    for (int i = 0; i < 4; ++i) p.push_back(uint8_t(t0 >> (8 * i)));
    peer.u.Send(r.car.port(), DirectB(tok, 2, kMe, 2, p));
  };
  bogus(0xDEADBEEF);
  CHECK(W([&] { return r.car.counters().direct_drop_unsolicited == 1; }));
  CHECK(r.car.counters().direct_answers == 0 && r.car.counters().switches == 0);
  bogus(0xDEADBEF0);
  bogus(0xDEADBEF1);
  CHECK(W([&] { return r.car.counters().direct_drop_unsolicited == 3; }));
  CHECK(r.car.counters().direct_answers == 0 && r.car.counters().switches == 0);
  auto p = TakeProbe(peer, tok, 2, t0);
  CHECK(p && Answer(r, peer, tok, 2, *p));
  if (p) peer.u.Send(r.car.port(), DirectB(tok, 2, kMe, 2, *p));
  CHECK(W([&] { return r.car.counters().direct_drop_unsolicited == 4; }) && r.car.counters().direct_answers == 1);
  // RELAY answers to the relay probes at t0, t0 + 250, t0 + 500
  for (uint32_t k = 0; k < 3; ++k) {
    if (k > 0) r.Set(t0 + 250 * k);
    auto rp = r.fake.Take(wire::kKindRelay, [&](const Bytes& b) {
      auto m = wire::DecodeRelay(b);
      return m && m->chan == 1 && m->to == 2 && Le32(m->payload, 4) == t0 + 250 * k;
    });
    auto rm = rp ? wire::DecodeRelay(*rp) : std::nullopt;
    if (rm) r.To(RelayB(tok, 2, kMe, 2, rm->payload));
    CHECK(rm && W([&] { return r.car.counters().probe_answers == k + 1; }));
  }
  CHECK(r.car.counters().switches == 0 && r.car.PingMs(2, Path::kRelay) == std::optional<uint32_t>(0));
  r.car.Stop();
  g_log_checks.push_back({log, {54321, r.fake.u.port, peer.u.port}, "unsolicited"});
}

// Test 7 (F18): per-path ping. Slots t0, +250, +500: the peer answers each direct probe at once but echoes t_ms moved
// back by 500 (the right round trip, now - the stored send time, is 0; an echo-based one 500); each relay probe (same
// moments, the timer) is answered by the fake server 60 ms later. After the third: relay 60, direct 0, PingMs = direct
// (DIRECT). Silence: L = t0 + 500; at t0 + 2000 the fall-back; PingMs = relay 60 (the relay window kept), the direct
// window none (Task 26 A1, P6-R29: forgotten at the fall-back; until then this test pinned it kept at 0). At t0 + 10000
// (10000 since the room began) the ping line; at ClearRoom the room-end line. Wrong versions: RTT from the echo; one
// window for both paths; the relay window cleared at a fall-back; PingMs always the relay's.
void PingPerPath() {
  Lines* log = OwnLog();
  Rig r;
  Fake peer;
  CHECK(peer.u.Open() && r.Up(true, false, log));
  const wire::Token tok = Tok(0x97);
  const uint32_t t0 = 900000;
  r.Set(t0);
  r.car.SetRoom(RoomEp(tok, {{kMe, r.Ep()}, {2, peer.u.Ep()}}));
  for (uint32_t k = 0; k < 3; ++k) {
    const uint32_t t = t0 + 250 * k;
    if (k > 0) r.Set(t);
    auto p = TakeProbe(peer, tok, 2, t);
    CHECK(p && Answer(r, peer, tok, 2, *p, 500));
    r.Set(t + 60);
    auto rp = r.fake.Take(wire::kKindRelay, [&](const Bytes& b) {
      auto m = wire::DecodeRelay(b);
      return m && m->chan == 1 && m->to == 2 && Le32(m->payload, 4) == t;
    });
    auto rm = rp ? wire::DecodeRelay(*rp) : std::nullopt;
    if (rm) r.To(RelayB(tok, 2, kMe, 2, rm->payload));
    CHECK(rm && W([&] { return r.car.counters().probe_answers == k + 1; }));
    if (k == 1) CHECK(r.car.PingMs(2) == std::nullopt);  // two answers in each window
  }
  CHECK(r.car.counters().switches == 1);
  CHECK(r.car.PingMs(2, Path::kRelay) == std::optional<uint32_t>(60));
  CHECK(r.car.PingMs(2, Path::kDirect) == std::optional<uint32_t>(0));
  CHECK(r.car.PingMs(2) == std::optional<uint32_t>(0));
  r.Set(t0 + 2000);
  CHECK(W([&] { return r.car.counters().fall_backs == 1; }));
  CHECK(r.car.PingMs(2) == std::optional<uint32_t>(60));
  CHECK(r.car.PingMs(2, Path::kDirect) == std::nullopt);  // Task 26 A1 (P6-R29); was 0 (the window kept)
  CHECK(Count(log, "carrier: ping 2 relay 60 direct none using relay") == 0);
  r.Set(t0 + 10000);
  CHECK(W([&] { return Count(log, "carrier: ping 2 relay 60 direct none using relay") == 1; }));
  const uint32_t probes = r.car.counters().direct_probes_sent;
  // Task 26 (P6-R24, P6-R33): right after the ping line, the room-end counters so far on a line of their own. Direct
  // probes to 2: the slots t0, +250, +500 (3), the re-anchored slot at the fall-back t0 + 2000 (1), the slot due at the
  // t0 + 10000 wake (8000 into the re-anchored 10 s of 250 ms slots: 1) = 5; answers 3; no game datagrams.
  {
    const std::string totals = "carrier: totals 2: switches 1 fall-backs 1 probes 5 answers 3 sent 0 received 0";
    CHECK(probes == 5 && W([&] { return Count(log, totals) == 1; }));
    const std::vector<std::string> all = log->All();
    size_t ping_at = all.size();
    for (size_t i = 0; i < all.size(); ++i)
      if (all[i] == "carrier: ping 2 relay 60 direct none using relay") ping_at = i;
    CHECK(ping_at + 1 < all.size() && all[ping_at + 1] == totals);
  }
  r.car.ClearRoom();
  r.Set(t0 + 10010);
  CHECK(Count(log, "carrier: direct 2: switches 1 fall-backs 1 probes " + std::to_string(probes) +
                       " answers 3 sent 0 received 0") == 1);
  r.car.Stop();
  g_log_checks.push_back({log, {54321, r.fake.u.port, peer.u.port}, "ping per path"});
}

// Test 7b (Task 26 fix wave 1, A1, ruling P6-R29): a silence fall-back forgets the member's outstanding direct probe ids
// and its direct window. Slots t0, +250, +500 answered at once: DIRECT at t0 + 500 (L), direct window {0, 0, 0}. On
// DIRECT the path probe goes DIRECT every 250 ms: t0 + 750, +1000, +1250 (taken, never answered; the per-member cap
// allows each: at most 3 recorded sends in the 1000 ms before each), +1500, +1750. At t0 + 2000 (1500 since L) the
// fall-back, re-anchored there: the direct window is none at once. Then the three old ids are answered at t0 + 2000
// (round trips 1250, 1000, 750; span 0 < 2000): with the ids kept they would switch back at once and fill the window.
// Each is unsolicited: no switch, direct_answers unchanged, the direct median none. CONTROL: the probes sent after the
// fall-back (the re-anchored slots t0 + 2000, +2250, +2500) answered at once still switch (second switch, median 0).
// Wrong versions: either clear left out (each alone: the ids kept switch and count; the window kept reads 0 at once).
void FallBackForgetsProbes() {
  Lines* log = OwnLog();
  Rig r;
  Fake peer;
  CHECK(peer.u.Open() && r.Up(true, false, log));
  const wire::Token tok = Tok(0x9B);
  const uint32_t t0 = 950000;
  r.Set(t0);
  r.car.SetRoom(RoomEp(tok, {{kMe, r.Ep()}, {2, peer.u.Ep()}}));
  CHECK(ToDirect(r, peer, tok, 2, t0));
  CHECK(r.car.PingMs(2, Path::kDirect) == std::optional<uint32_t>(0));
  std::vector<Bytes> old;
  for (uint32_t t : {t0 + 750, t0 + 1000, t0 + 1250}) {
    r.Set(t);
    auto p = TakeProbe(peer, tok, 2, t);
    CHECK(p.has_value());
    if (p) old.push_back(*p);
  }
  r.Set(t0 + 1500);
  r.Set(t0 + 1750);
  CHECK(r.car.counters().fall_backs == 0 && r.car.counters().switches == 1);
  r.Set(t0 + 2000);
  CHECK(W([&] { return r.car.counters().fall_backs == 1; }));
  CHECK(r.car.PingMs(2, Path::kDirect) == std::nullopt && r.car.DelayRttMs(2) == std::nullopt);  // A1: forgotten at fall-back
  const CarrierCounters before = r.car.counters();
  for (const Bytes& p : old) peer.u.Send(r.car.port(), DirectB(tok, 2, kMe, 2, p));
  CHECK(old.size() == 3 &&
        W([&] { return r.car.counters().direct_drop_unsolicited == before.direct_drop_unsolicited + 3; }));
  Quiet();
  CHECK(r.car.counters().direct_answers == before.direct_answers);  // A1: the old ids are not answers
  CHECK(r.car.counters().switches == 1);                             // A1: no switch back
  CHECK(r.car.PingMs(2, Path::kDirect) == std::nullopt && r.car.PingMs(2) == r.car.PingMs(2, Path::kRelay));
  // CONTROL: the probes sent after the fall-back, answered at once, switch
  for (uint32_t k = 0; k < 3; ++k) {
    if (k > 0) r.Set(t0 + 2000 + 250 * k);
    auto p = TakeProbe(peer, tok, 2, t0 + 2000 + 250 * k);
    CHECK(p && Answer(r, peer, tok, 2, *p));
    if (k < 2) CHECK(r.car.PingMs(2, Path::kDirect) == std::nullopt);  // none until fresh answers fill it
  }
  CHECK(r.car.counters().switches == 2 && r.car.counters().direct_answers == before.direct_answers + 3);
  CHECK(r.car.PingMs(2, Path::kDirect) == std::optional<uint32_t>(0) && r.car.PingMs(2) == std::optional<uint32_t>(0));
  CHECK(W([&] { return Count(log, "carrier: path 2 direct (3 answers)") == 2; }));
  // Task 26 (P6-R24, P6-R33), a fixture where every counter differs: 3 game datagrams out (DIRECT) and 4 in, then each
  // 250 ms path probe on DIRECT (t0 + 2750 .. t0 + 9750, 29) answered at once (no second fall-back: L stays within
  // 250 of now). At t0 + 10000 (10000 since SetRoom) the probe of that wake (30th) goes before the ping lines. Totals:
  // switches 2, fall-backs 1, probes 3 + 5 (t0 + 750 .. +1750) + 3 (t0 + 2000 .. +2500) + 30 = 41, answers 3 + 3 + 29 =
  // 35, sent 3, received 4.
  for (uint8_t k = 0; k < 3; ++k) CHECK(r.car.SendFromGame(2, Bytes{0x60, k}));
  for (uint8_t k = 0; k < 4; ++k) peer.u.Send(r.car.port(), DirectB(tok, 2, kMe, 0, Bytes{0x70, k}));
  CHECK(W([&] { return r.car.counters().direct_received == before.direct_received + 4; }));
  {
    Bytes d;
    uint32_t from = 0;
    while (r.car.RecvForGame(&d, &from)) {
    }
  }
  for (uint32_t t = t0 + 2750; t <= t0 + 9750; t += 250) {
    r.Set(t);
    auto p = TakeProbe(peer, tok, 2, t);
    CHECK(p && Answer(r, peer, tok, 2, *p));
  }
  CHECK(Count(log, "carrier: totals 2: switches 2 fall-backs 1 probes 40 answers 35 sent 3 received 4") == 0);
  r.Set(t0 + 10000);
  const std::string totals = "carrier: totals 2: switches 2 fall-backs 1 probes 41 answers 35 sent 3 received 4";
  CHECK(W([&] { return Count(log, totals) == 1; }));
  {
    const std::vector<std::string> all = log->All();
    size_t ping_at = all.size();
    for (size_t i = 0; i < all.size(); ++i)
      if (all[i].rfind("carrier: ping 2 relay ", 0) == 0) ping_at = i;
    CHECK(ping_at + 1 < all.size() && all[ping_at + 1] == totals);
    CHECK(CountPrefix(log, "carrier: ping 2 ") == 1 && CountPrefix(log, "carrier: totals ") == 1);
  }
  CHECK(r.car.counters().fall_backs == 1 && r.car.counters().direct_probes_sent == 41 &&
        r.car.counters().direct_answers == 35);
  r.car.Stop();
  g_log_checks.push_back({log, {54321, r.fake.u.port, peer.u.port}, "fall-back forgets probes"});
}

// Test 8 (F2, F3): the caps. (a) Nine members on RELAY, no answers: member 10 introduced alone at c - 100, members 2-9
// at c; wakes at c - 100 + 250k (the timer fires) and c + 250k up to c + 1000. Model (np_runs/ro/t24b/cap_model_rot.py,
// the 24a rules and P6-R23's walk: the fires at c-100 .. c+650 refuse nobody, so the walk start moves one further each
// time: 10, 2, 3, 4): sends per wake c-100: {10}, c: {2..9}, c+150: {10}, c+250: {2..9}, c+400: {10}, c+500: {2..9},
// c+650: {10}, c+750 (walk from 4): {4,5,6,7} (the total cap: 4 + 24 + 4 = 32 in (c-250, c+750]), c+900 (a fire, walk
// from 4): {8} (c-100 left the window: the refused slot of 8 is still due and goes out inside its slot; 9 is the first
// refused, so the next walk starts at 9), c+1000: {9,10,2,3,4,5,6,7}; never more than 32 in total or 4 per member in
// any (t-1000, t]; without the total cap 36. (b) The per-member cap on DIRECT: member 2 introduced at c with the path probe
// timer firing at c - 100 + 250k (member 3, port 0, set the timer going); slots c, +250, +500 answered (DIRECT at
// c + 500); the path probe at c + 650 goes (c, 250, 500 in (c-350, c+650]: 3), at c + 900 it is refused (c, 250, 500,
// 650 in (c-100, c+900]: 4), at c + 1150 it goes (250, 500, 650: 3). Wrong versions: either cap removed; a refused
// slot marked sent.
void Caps() {
  using Sends = std::vector<std::pair<uint32_t, uint32_t>>;  // (member, t)
  const auto max_window = [](const std::vector<uint32_t>& ts) {
    size_t most = 0;
    for (uint32_t t : ts) {
      size_t n = 0;
      for (uint32_t s : ts) n += (s <= t && t - s < 1000) ? 1 : 0;
      most = std::max(most, n);
    }
    return most;
  };
  {
    Lines* log = OwnLog();
    Rig r;
    std::vector<std::unique_ptr<Fake>> peers;
    bool open = true;
    for (int i = 0; i < 9; ++i) {
      peers.push_back(std::make_unique<Fake>());
      open = peers.back()->u.Open() && open;
    }
    CHECK(open && r.Up(true, false, log));
    const wire::Token tok = Tok(0x98);
    const uint32_t c = 1000000;
    std::vector<std::pair<uint32_t, Endpoint>> all = {{kMe, r.Ep()}};
    for (uint32_t n = 2; n <= 10; ++n) all.push_back({n, peers[n - 2]->u.Ep()});
    r.clock = c - 100;
    r.car.SetRoom(RoomEp(tok, {{kMe, r.Ep()}, {10, peers[8]->u.Ep()}}));
    r.Set(c - 100);
    r.clock = c;
    r.car.SetRoom(RoomEp(tok, all));
    r.Set(c);
    for (uint32_t x : {150u, 250u, 400u, 500u, 650u, 750u, 900u, 1000u}) r.Set(c + x);
    Quiet();
    Sends got;
    std::vector<uint32_t> total;
    size_t per_member_most = 0;
    for (uint32_t n = 2; n <= 10; ++n) {
      Fake& p = *peers[n - 2];
      p.Pump(60);
      std::vector<uint32_t> mine;
      for (const Bytes& b : p.got) {
        auto x = wire::DecodeDirect(b);
        if (x && x->chan == 1 && x->to == n && x->payload.size() == 8) {
          got.push_back({n, Le32(x->payload, 4) - c + 100});  // as an offset from c - 100
          mine.push_back(Le32(x->payload, 4));
          total.push_back(Le32(x->payload, 4));
        }
      }
      per_member_most = std::max(per_member_most, max_window(mine));
    }
    std::sort(got.begin(), got.end());
    Sends want;
    const auto add = [&](std::initializer_list<uint32_t> ns, int at) {  // at: ms from c
      for (uint32_t n : ns) want.push_back({n, uint32_t(at + 100)});
    };
    add({10}, -100);
    add({2, 3, 4, 5, 6, 7, 8, 9}, 0);
    add({10}, 150);
    add({2, 3, 4, 5, 6, 7, 8, 9}, 250);
    add({10}, 400);
    add({2, 3, 4, 5, 6, 7, 8, 9}, 500);
    add({10}, 650);
    add({4, 5, 6, 7}, 750);
    add({8}, 900);
    add({9, 10, 2, 3, 4, 5, 6, 7}, 1000);
    std::sort(want.begin(), want.end());
    const size_t total_most = max_window(total);
    std::printf("  caps (a): %zu direct probes, most in a window %zu in total and %zu per member; refused wakes %u\n",
                got.size(), total_most, per_member_most, r.car.counters().direct_cap_refused);
    if (got != want) {
      std::printf("  caps (a) got (member, ms from c - 100):");
      for (const auto& [n, at] : got) std::printf(" %u@%u", n, at);
      std::printf("\n");
    }
    CHECK(got == want);
    CHECK(total_most == 32 && per_member_most <= 4);
    CHECK(r.car.counters().direct_cap_refused > 0 && r.car.counters().direct_probes_sent == want.size());
    r.car.Stop();
    std::vector<uint16_t> ports = {54321, r.fake.u.port};
    for (auto& p : peers) ports.push_back(p->u.port);
    g_log_checks.push_back({log, ports, "caps nine"});
  }
  {
    Lines* log = OwnLog();
    Rig r;
    Fake peer;
    CHECK(peer.u.Open() && r.Up(true, false, log));
    const wire::Token tok = Tok(0x99);
    const uint32_t c = 1100000;
    const Endpoint none{{127, 0, 0, 1}, 0};
    r.clock = c - 100;
    r.car.SetRoom(RoomEp(tok, {{kMe, r.Ep()}, {3, none}}));
    r.Set(c - 100);  // the timer fires: c - 100, then c + 150, c + 400, ...
    r.clock = c;
    r.car.SetRoom(RoomEp(tok, {{kMe, r.Ep()}, {2, peer.u.Ep()}, {3, none}}));
    std::vector<uint32_t> sent;
    for (uint32_t x : {0u, 250u, 500u}) {
      if (x > 0) {
        r.Set(c + x - 100);  // a timer wake: relay probes only
        r.Set(c + x);
      }
      auto p = TakeProbe(peer, tok, 2, c + x);
      CHECK(p && Answer(r, peer, tok, 2, *p));
      sent.push_back(c + x);
    }
    CHECK(r.car.counters().switches == 1);
    r.Set(c + 650);
    auto p650 = TakeProbe(peer, tok, 2, c + 650);
    CHECK(p650 && Answer(r, peer, tok, 2, *p650));
    r.Set(c + 900);
    Quiet();
    CHECK(r.car.counters().direct_cap_refused == 1);
    r.Set(c + 1150);
    auto p1150 = TakeProbe(peer, tok, 2, c + 1150);
    CHECK(p1150.has_value());
    peer.Pump(60);
    std::vector<uint32_t> all;
    for (const Bytes& b : peer.got) {
      auto x = wire::DecodeDirect(b);
      if (x && x->chan == 1) all.push_back(Le32(x->payload, 4));
    }
    std::printf("  caps (b): direct probes to member 2 at");
    for (uint32_t t : all) std::printf(" c+%u", t - c);
    std::printf("; most in a window %zu\n", max_window(all));
    CHECK(all == (std::vector<uint32_t>{c, c + 250, c + 500, c + 650, c + 1150}));
    CHECK(max_window(all) == 4 && r.car.counters().switches == 1 && r.car.counters().fall_backs == 0);
    r.car.Stop();
    g_log_checks.push_back({log, {54321, r.fake.u.port, peer.u.port}, "caps per member"});
  }
}

// Test 9 (F9): MEMBERS again with the same endpoints while DIRECT: still DIRECT (no fall-back, no new line); with
// member 2's endpoint changed: back to RELAY with "path 2 relay (new endpoint)", the direct window forgotten, the next
// game datagram a RELAY. Wrong versions: every MEMBERS re-introducing (a fall-back per MEMBERS); the change not noticed.
void RepeatedMembers() {
  Lines* log = OwnLog();
  Rig r;
  Fake peer, moved;
  CHECK(peer.u.Open() && moved.u.Open() && r.Up(true, false, log));
  const wire::Token tok = Tok(0x9A);
  const uint32_t t0 = 1200000;
  r.Set(t0);
  r.car.SetRoom(RoomEp(tok, {{kMe, r.Ep()}, {2, peer.u.Ep()}}));
  CHECK(ToDirect(r, peer, tok, 2, t0));
  CHECK(r.car.PingMs(2, Path::kDirect).has_value());
  r.car.SetRoom(RoomEp(tok, {{kMe, r.Ep()}, {2, peer.u.Ep()}}));
  r.Set(t0 + 510);
  CHECK(r.car.counters().fall_backs == 0 && r.car.counters().switches == 1);
  CHECK(r.car.SendFromGame(2, Bytes{0x11}));
  CHECK(peer.Take(wire::kKindDirect, [](const Bytes& b) { return DChan(b, 0); }).has_value());
  r.car.SetRoom(RoomEp(tok, {{kMe, r.Ep()}, {2, moved.u.Ep()}}));
  r.Set(t0 + 520);
  CHECK(W([&] { return Count(log, "carrier: path 2 relay (new endpoint)") == 1; }));
  CHECK(r.car.counters().fall_backs == 1 && r.car.PingMs(2, Path::kDirect) == std::nullopt);
  CHECK(r.car.SendFromGame(2, Bytes{0x22}));
  CHECK(r.fake.Take(wire::kKindRelay, [](const Bytes& b) {
    auto m = wire::DecodeRelay(b);
    return m && m->chan == 0 && m->payload == Bytes{0x22};
  }).has_value());
  CHECK(moved.Drain(wire::kKindDirect, 60, [](const Bytes& b) { return DChan(b, 0); }) == 0);
  r.car.Stop();
  g_log_checks.push_back({log, {54321, r.fake.u.port, peer.u.port, moved.u.port}, "repeated members"});
}

// Test 10 (#0802): SetRoom 10 000 times alternating {us, 2} / {us, 3} under ONE token while DIRECT chan 0 datagrams
// arrive from 2, 3 and 9 (each from its own MEMBERS endpoint). Invariants, each about ONE observation: every delivered
// `from` is 2 or 3; after both threads ended and the carrier went quiet, one counters() read balances delivered +
// dropped against what was fed (a DIRECT is never held).
void DirectLocks() {
  Lines* log = OwnLog();
  Rig r;
  Fake p2, p3, p9;
  CHECK(p2.u.Open() && p3.u.Open() && p9.u.Open() && r.Up(true, false, log));
  const wire::Token tok = Tok(0x9B);
  r.Set(1300000);
  const wire::Members s2 = RoomEp(tok, {{kMe, r.Ep()}, {2, p2.u.Ep()}});
  const wire::Members s3 = RoomEp(tok, {{kMe, r.Ep()}, {3, p3.u.Ep()}});
  r.car.SetRoom(s2);
  std::atomic<bool> feeding{true}, setting{true};
  std::atomic<int> fed{0};
  std::thread setter([&] {
    for (int i = 0; i < 10000; ++i) {
      r.car.SetRoom(i % 2 == 0 ? s3 : s2);
      if (i % 100 == 99) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    setting = false;
  });
  std::thread feeder([&] {
    Fake* srcs[3] = {&p2, &p3, &p9};
    const uint32_t froms[3] = {2, 3, 9};
    for (int i = 0; i < 6000; ++i) {
      srcs[i % 3]->u.Send(r.car.port(), DirectB(tok, froms[i % 3], kMe, 0, {uint8_t(i)}));
      ++fed;
      if (i % 32 == 31) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    feeding = false;
  });
  int delivered = 0;
  bool only_members = true;
  Bytes d;
  uint32_t from = 0;
  while (feeding.load() || setting.load()) {
    while (r.car.RecvForGame(&d, &from)) {
      ++delivered;
      if (from != 2 && from != 3) only_members = false;
    }
    std::this_thread::yield();
  }
  setter.join();
  feeder.join();
  const bool balanced = W([&] {
    while (r.car.RecvForGame(&d, &from)) {
      ++delivered;
      if (from != 2 && from != 3) only_members = false;
    }
    const auto c = r.car.counters();
    return uint32_t(delivered) + c.DroppedTotal() == uint32_t(fed.load());
  });
  const auto c = r.car.counters();
  std::printf("  direct locks: fed %d delivered %d dropped %u (from %u source %u in_full %u) direct_received %u\n",
              fed.load(), delivered, c.DroppedTotal(), c.drop_from, c.direct_drop_source, c.in_full, c.direct_received);
  CHECK(only_members);
  CHECK(balanced);
  CHECK(delivered > 0 && c.drop_from > 0);
  r.car.Stop();
  g_log_checks.push_back({log, {54321, r.fake.u.port, p2.u.port, p3.u.port, p9.u.port}, "direct locks"});
}

// Fix round 1 (review1 I1, I2; ruling P6-R23): the total cap with members on DIRECT. Eight members (`first`) are
// introduced at c and answer every direct probe at the clock value it was sent at, so all eight switch at c + 500;
// from c + 750 their 250 ms path probes alone fill the total cap (8 per fire, 4 fires in any (t-1000, t]: 32). The
// joiners are introduced at c + 2100 (a wake that is not a timer fire; the window then holds the fires c+1250..c+2000:
// 32, so their slot 0 is refused and stays due). The clock then steps by 250 ms (every step a timer fire) to c + 12000.
// Model of exactly this drive: np_runs/ro/t24b/rot_test_model.py (rotation per P6-R23: each fire's walk starts at the
// first member the total cap refused at the previous fire, else one further). Asserted: (a) no (t-1000, t] holds more
// than 32 direct probes, and the cap did refuse (direct_cap_refused > 0); (b) from c + 4000 to c + 12000 every member
// has a direct probe in every 1000 ms window, and nothing fell back; (c) every joiner switched (its line, and the
// switch count). Wrong versions: the fixed ascending order (S1, S3: the high-numbered joiners are visited last and
// refused at every fire, never DIRECT; S2: joiner 2 is visited first and member 27, last, is refused at every fire and
// falls back at c + 3500); the total cap skipped at the DIRECT site (36 or more in a window).
void CapRotation() {
  const auto scenario = [](const char* label, const std::vector<uint32_t>& first, const std::vector<uint32_t>& joiners,
                           uint8_t tok_byte) {
    Lines* log = OwnLog();
    Rig r;
    std::map<uint32_t, std::unique_ptr<Fake>> peers;
    bool open = true;
    for (uint32_t n : first) open = (peers[n] = std::make_unique<Fake>())->u.Open() && open;
    for (uint32_t n : joiners) open = (peers[n] = std::make_unique<Fake>())->u.Open() && open;
    CHECK(open && r.Up(true, false, log));
    const wire::Token tok = Tok(tok_byte);
    const uint32_t c = 1400000, end = c + 12000;
    std::vector<std::pair<uint32_t, Endpoint>> ms = {{kMe, r.Ep()}};
    for (uint32_t n : first) ms.push_back({n, peers[n]->u.Ep()});
    std::vector<std::pair<uint32_t, uint32_t>> sends;  // (member, t)
    uint32_t answered = 0;
    // every direct probe that reached a peer is answered (the clock has not moved since it was sent)
    const auto answer_all = [&] {
      for (int quiet = 0; quiet < 2;) {
        bool any = false;
        for (auto& [n, p] : peers)
          while (auto d = p->u.Recv(0)) {
            auto x = wire::DecodeDirect(*d);
            if (!x || x->chan != 1 || x->to != n || x->from != kMe || x->payload.size() != 8) continue;
            sends.push_back({n, Le32(x->payload, 4)});
            p->u.Send(r.car.port(), DirectB(tok, n, kMe, 2, x->payload));
            ++answered;
            any = true;
          }
        quiet = any ? 0 : quiet + 1;
        if (!any) std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
      W([&] { return r.car.counters().direct_answers == answered; });
    };
    r.clock = c;
    r.car.SetRoom(RoomEp(tok, ms));
    for (uint32_t t = c; t <= end; t += 250) {
      if (t == c + 2250) {  // the joiners, at c + 2100
        for (uint32_t n : joiners) ms.push_back({n, peers[n]->u.Ep()});
        r.clock = c + 2100;
        r.car.SetRoom(RoomEp(tok, ms));
        r.Set(c + 2100);
        answer_all();
      }
      r.Set(t);
      answer_all();
    }
    const CarrierCounters k = r.car.counters();
    std::vector<uint32_t> all;
    for (const auto& s : sends) all.push_back(s.second);
    size_t most = 0;
    for (uint32_t t : all) {
      size_t n = 0;
      for (uint32_t s : all) n += (s <= t && t - s < 1000) ? 1 : 0;
      most = std::max(most, n);
    }
    std::vector<uint32_t> holes;
    for (const auto& [n, p] : peers) {
      std::vector<uint32_t> pts = {c + 4000};
      for (const auto& s : sends)
        if (s.first == n && s.second >= c + 4000) pts.push_back(s.second);
      std::sort(pts.begin(), pts.end());
      pts.push_back(end);
      for (size_t i = 1; i < pts.size(); ++i)
        if (pts[i] - pts[i - 1] >= 1000) {
          holes.push_back(n);
          break;
        }
    }
    int joiner_lines = 0;
    for (uint32_t n : joiners) joiner_lines += Count(log, "carrier: path " + std::to_string(n) + " direct (3 answers)");
    std::printf("  cap rotation %s: %zu direct probes, most in a window %zu, refused wakes %u, switches %u, fall-backs "
                "%u, members with a 1000 ms hole:", label, all.size(), most, k.direct_cap_refused, k.switches,
                k.fall_backs);
    for (uint32_t n : holes) std::printf(" %u", n);
    std::printf("\n");
    CHECK(most <= 32);                                                                  // (a)
    CHECK(k.direct_cap_refused > 0);                                                    // (a) the cap was exercised
    CHECK(holes.empty());                                                               // (b)
    CHECK(k.fall_backs == 0);                                                           // (b)
    CHECK(k.switches == first.size() + joiners.size());                                 // (c)
    CHECK(joiner_lines == int(joiners.size()));                                         // (c)
    r.car.Stop();
    std::vector<uint16_t> ports = {54321, r.fake.u.port};
    for (auto& [n, p] : peers) ports.push_back(p->u.port);
    g_log_checks.push_back({log, ports, label});
  };
  scenario("S1 8 + joiner 11", {2, 3, 4, 5, 6, 7, 8, 9}, {11}, 0x9C);
  scenario("S2 8 (20-27) + joiner 2", {20, 21, 22, 23, 24, 25, 26, 27}, {2}, 0x9D);
  scenario("S3 8 + 7 joiners", {2, 3, 4, 5, 6, 7, 8, 9}, {10, 11, 12, 13, 14, 15, 16}, 0x9E);
}

// Test 11 (F13): every direct test carrier's own log, grepped on its own: no dotted address, and none of the ports of
// its fake server, of HELLO_OK (54321) or of any OTHER member's endpoint (its own start line names its own port).
void DirectLogs() {
  const std::regex dotted(R"((^|[^0-9])[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}([^0-9]|$))");
  for (const LogCheck& lc : g_log_checks) {
    const auto lines = lc.lines->All();
    int addr = 0, port = 0;
    for (const auto& l : lines) {
      if (std::regex_search(l, dotted)) {
        ++addr;
        std::printf("  %s: address in a log line: %s\n", lc.label.c_str(), l.c_str());
      }
      for (uint16_t p : lc.ports)
        if (std::regex_search(l, std::regex("(^|[^0-9])" + std::to_string(p) + "([^0-9]|$)"))) {
          ++port;
          std::printf("  %s: port %u in a log line: %s\n", lc.label.c_str(), unsigned(p), l.c_str());
        }
    }
    const bool started = CountPrefix(lc.lines, "carrier: started (player ") == 1;
    if (!(started && addr == 0 && port == 0))
      std::printf("  %s: %zu lines, started %d\n", lc.label.c_str(), lines.size(), started);
    CHECK(started && addr == 0 && port == 0);
  }
  CHECK(g_log_checks.size() == 16);  // Task 26 A1: FallBackForgetsProbes's log is the 16th
}

// ---------------------------------------------------------------------------------------------------------------
// Start, ports, Stop. Wrong versions: a start without a server or number; two starts; a second copy that fails
// instead of taking another port (R88).
void StartAndPorts() {
  Udp srv;
  CHECK(srv.Open());
  {
    Carrier c;
    CarrierConfig cfg;
    cfg.first_port = 0;
    cfg.number = kMe;
    CHECK(!c.Start(cfg, g_log.Sink()) && !c.Running());  // no server
  }
  {
    Carrier c;
    CarrierConfig cfg;
    cfg.first_port = 0;
    cfg.server = srv.Ep();
    CHECK(!c.Start(cfg, g_log.Sink()) && !c.Running());  // no number
  }
  Carrier a, b;
  CarrierConfig cfg;
  cfg.first_port = 0;
  cfg.server = srv.Ep();
  cfg.number = kMe;
  CHECK(a.Start(cfg, g_log.Sink()) && a.Running() && a.port() != 0);
  CHECK(!a.Start(cfg, g_log.Sink()));  // starts once
  cfg.first_port = a.port();           // taken: the walk goes on to any free port
  CHECK(b.Start(cfg, g_log.Sink()) && b.port() != 0 && b.port() != a.port());
  auto h = srv.Recv(500);
  CHECK(h && wire::DecodeHello0(*h).has_value());
  a.Stop();
  b.Stop();
  CHECK(!a.Running());
  a.Stop();  // idempotent
}

// ---------------------------------------------------------------------------------------------------------------
// Match-wait plan Task 4: repeated inputs in a bundle, the arrival table and its signal, the simulator pass-through.
// Inputs are built by hand from the layout in rpo_match.h:8-11, and bundles are read and built by hand from
// rpo_match.h:17-18 (never through rpo::match's codec), so a wire check does not share the code's reading. Fixture rule
// (dispatch E12): in every test the receiving member number (kMe 4097 unless a test says otherwise), the sending member
// number (2 or 3), the sender id, the match id and the frames (701 on) are different non-zero values, so two swapped
// fields show. These groups run after DirectLogs (it counts the own logs pushed before it) and push no LogCheck.
constexpr uint32_t kMwFrom = 2;                          // the member whose inputs kMe receives
constexpr uint32_t kMwThird = 3;                         // a second member
constexpr uint64_t kMwSender = 0x0000C0FFEE000033ull;    // member 2's sender id in its inputs
constexpr uint64_t kMwSender3 = 0x0000BEEF00000055ull;   // member 3's sender id
constexpr uint64_t kMwMatch = 0x00000A11CE000077ull;     // the match id
constexpr uint64_t kMwMatch2 = 0x00000B0B0B000099ull;    // a second match id
constexpr uint32_t kMwF = 700;                           // frames kMwF + 1, + 2, ...

void PutBe(Bytes* b, uint64_t v, int n) {
  for (int i = n - 1; i >= 0; --i) b->push_back(uint8_t(v >> (8 * i)));
}
uint64_t GetBe(const Bytes& b, size_t at, int n) {
  uint64_t v = 0;
  for (int i = 0; i < n; ++i) v = v << 8 | b[at + size_t(i)];
  return v;
}
// A plain type-9 input (rpo_match.h:8-11, all big-endian): +0 u16 28*count+23, +2 u8 9, +3 u64 match id, +11 u16 0
// (voice length), +13 u64 sender, +21 u32 frame, then count*28 input bytes.
Bytes Input(uint64_t match_id, uint64_t sender, uint32_t frame, int count = 1) {
  Bytes b;
  PutBe(&b, uint64_t(28 * count + 23), 2);
  b.push_back(9);
  PutBe(&b, match_id, 8);
  PutBe(&b, 0, 2);
  PutBe(&b, sender, 8);
  PutBe(&b, frame, 4);
  for (int i = 0; i < 28 * count; ++i) b.push_back(uint8_t(frame * 7 + uint32_t(i)));
  return b;
}
Bytes In(uint32_t k, uint64_t match_id = kMwMatch, uint64_t sender = kMwSender) {
  return Input(match_id, sender, kMwF + k);
}
uint32_t FrameOf(const Bytes& in) { return in.size() >= 25 ? uint32_t(GetBe(in, 21, 4)) : 0; }
// The bundle (rpo_match.h:17-18): u16 0xFFB1, u8 version 1, u8 n, then n pieces (u16 length, bytes); piece 0 is the
// primary, then the repeats oldest first. nullopt: not that layout.
std::optional<std::vector<Bytes>> Pieces(const Bytes& b) {
  if (b.size() < 4 || GetBe(b, 0, 2) != 0xFFB1 || b[2] != 1) return std::nullopt;
  std::vector<Bytes> out;
  size_t at = 4;
  for (size_t i = 0; i < b[3]; ++i) {
    if (at + 2 > b.size()) return std::nullopt;
    const size_t len = size_t(GetBe(b, at, 2));
    at += 2;
    if (at + len > b.size()) return std::nullopt;
    out.emplace_back(b.begin() + ptrdiff_t(at), b.begin() + ptrdiff_t(at + len));
    at += len;
  }
  if (at != b.size()) return std::nullopt;
  return out;
}
Bytes Bundle(const Bytes& primary, const std::vector<Bytes>& repeats, uint8_t version = 1) {
  Bytes b = {0xFF, 0xB1, version, uint8_t(1 + repeats.size())};
  const auto put = [&b](const Bytes& p) {
    PutBe(&b, p.size(), 2);
    b.insert(b.end(), p.begin(), p.end());
  };
  put(primary);
  for (const Bytes& r : repeats) put(r);
  return b;
}
// A payload on the wire as frames: a bundle's repeats oldest first, then its primary; a plain payload its own frame.
std::vector<uint32_t> WireFrames(const Bytes& p) {
  const auto pc = Pieces(p);
  if (!pc) return {FrameOf(p)};
  std::vector<uint32_t> f;
  for (size_t i = 1; i < pc->size(); ++i) f.push_back(FrameOf((*pc)[i]));
  if (!pc->empty()) f.push_back(FrameOf((*pc)[0]));
  return f;
}
std::vector<uint32_t> Frames(std::initializer_list<uint32_t> ks) {
  std::vector<uint32_t> f;
  for (uint32_t k : ks) f.push_back(kMwF + k);
  return f;
}
std::vector<uint32_t> FramesOf(const std::vector<Bytes>& v) {
  std::vector<uint32_t> f;
  for (const Bytes& b : v) f.push_back(FrameOf(b));
  return f;
}
// Exactly the pieces given: primary, then repeats oldest first.
bool IsBundleOf(const Bytes& wire_payload, const Bytes& primary, const std::vector<Bytes>& repeats) {
  const auto pc = Pieces(wire_payload);
  if (!pc || pc->size() != repeats.size() + 1 || (*pc)[0] != primary) return false;
  for (size_t i = 0; i < repeats.size(); ++i)
    if ((*pc)[1 + i] != repeats[i]) return false;
  return true;
}
int64_t WallUs() {
  return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count();
}

// A rig in the room `tok` with these members (Room: unusable endpoints, so relay only); RELAY needs no hello.
bool MwUp(Rig& r, const wire::Token& tok, const std::vector<uint32_t>& members = {kMe, kMwFrom}) {
  if (!r.Up()) return false;
  r.car.SetRoom(Room(tok, members));
  return true;
}
// The payload of the next chan 0 RELAY to `to` the fake server got from r's carrier, or nullopt.
std::optional<Bytes> SentTo(Rig& r, uint32_t to) {
  auto rl = r.fake.Take(wire::kKindRelay, [to](const Bytes& b) {
    auto m = wire::DecodeRelay(b);
    return m && m->chan == 0 && m->to == to;
  });
  if (!rl) return std::nullopt;
  return wire::DecodeRelay(*rl)->payload;
}
// SendFromGame(to, d), then what went on the wire for it (empty when nothing did).
Bytes SendWire(Rig& r, uint32_t to, const Bytes& d) {
  if (!r.car.SendFromGame(to, d)) return {};
  auto p = SentTo(r, to);
  return p ? *p : Bytes{};
}
// Every game datagram the carrier takes off the wire moves exactly one of these.
uint32_t Taken(const CarrierCounters& c) { return c.delivered + c.in_full + c.bundles_bad + c.input_forged; }
// The fake server relays `payload` from member `from` to r's carrier (number `to`); true once the carrier took it.
bool Feed(Rig& r, const wire::Token& tok, uint32_t from, const Bytes& payload, uint32_t to = kMe) {
  const uint32_t t0 = Taken(r.car.counters());
  r.To(RelayB(tok, from, to, 0, payload));
  return W([&] { return Taken(r.car.counters()) == t0 + 1; });
}
// r's fake server forwards a RELAY taken from another carrier's fake, unchanged; true once r's carrier took it.
bool Forward(Rig& r, const std::optional<Bytes>& relay) {
  if (!relay) return false;
  const uint32_t t0 = Taken(r.car.counters());
  r.To(*relay);
  return W([&] { return Taken(r.car.counters()) == t0 + 1; });
}
std::optional<Bytes> TakeRelayTo(Rig& r, uint32_t to) {
  return r.fake.Take(wire::kKindRelay, [to](const Bytes& b) {
    auto m = wire::DecodeRelay(b);
    return m && m->chan == 0 && m->to == to;
  });
}
// Every datagram the game would get, in order; with `from`, each entry's sending member number too (review F2).
std::vector<Bytes> GameDrain(Rig& r, std::vector<uint32_t>* from = nullptr) {
  std::vector<Bytes> v;
  Bytes d;
  uint32_t f = 0;
  while (r.car.RecvForGame(&d, &f)) {
    v.push_back(d);
    if (from) from->push_back(f);
  }
  return v;
}
bool SameNewCounters(const CarrierCounters& a, const CarrierCounters& b) {
  return a.bundles_sent == b.bundles_sent && a.repeats_sent == b.repeats_sent && a.repeats_used == b.repeats_used &&
         a.repeats_dup == b.repeats_dup && a.bundles_bad == b.bundles_bad;
}

// Brief: 6 inputs sent; the 6th datagram on the wire carries frames 2..5 and then 6. Wrong versions: no repeats;
// repeats newest first; the primary last; more than 4 repeats; the first input bundled with nothing.
void InputSendCarriesLastFourRepeats() {
  Rig r;
  const wire::Token tok = Tok(0xA1);
  CHECK(MwUp(r, tok));
  std::vector<Bytes> in, on_wire;
  for (uint32_t k = 1; k <= 6; ++k) {
    in.push_back(In(k));
    on_wire.push_back(SendWire(r, kMwFrom, in.back()));
  }
  CHECK(on_wire[0] == in[0]);  // the first input of a match is plain
  for (size_t k = 1; k < 6; ++k) {
    const size_t reps = std::min<size_t>(k, 4);
    const std::vector<Bytes> want(in.begin() + ptrdiff_t(k - reps), in.begin() + ptrdiff_t(k));
    const bool ok = IsBundleOf(on_wire[k], in[k], want);
    if (!ok) std::printf("  bundle %zu: %zu bytes on the wire\n", k + 1, on_wire[k].size());
    CHECK(ok);
  }
  CHECK(WireFrames(on_wire[5]) == Frames({2, 3, 4, 5, 6}));
  const auto c = r.car.counters();
  CHECK(c.bundles_sent == 5 && c.repeats_sent == 1 + 2 + 3 + 4 + 4 && c.relays_queued == 6);
  r.car.Stop();
}

// A datagram that fails ParseInput (a control code: the frame's top bit set; a short one) leaves byte-identical and
// never enters the history. Wrong versions: every chan 0 datagram bundled; a control code kept as a repeat.
void ControlDatagramSentAlone() {
  Rig r;
  const wire::Token tok = Tok(0xA2);
  CHECK(MwUp(r, tok));
  const Bytes a = In(1), ctl = Input(kMwMatch, kMwSender, 0x80000000u | (kMwF + 2)), shortd = {9, 8, 7}, b = In(3);
  CHECK(SendWire(r, kMwFrom, a) == a);
  CHECK(SendWire(r, kMwFrom, ctl) == ctl);
  CHECK(SendWire(r, kMwFrom, shortd) == shortd);
  CHECK(IsBundleOf(SendWire(r, kMwFrom, b), b, {a}));  // the control code is no repeat
  const auto c = r.car.counters();
  CHECK(c.bundles_sent == 1 && c.repeats_sent == 1 && c.relays_queued == 4);
  r.car.Stop();
}

// K 0, and K -1 (clamped to 0, never "all"), send plain; then K 2 and K 9 (clamped to 4) bundle. Wrong versions: K
// ignored; a negative K taken as a large count.
void RepeatsZeroSendsPlain() {
  Rig r;
  std::atomic<int> k{0};
  r.repeats = [&k] { return k.load(); };
  const wire::Token tok = Tok(0xA3);
  CHECK(MwUp(r, tok));
  for (uint32_t i = 1; i <= 3; ++i) CHECK(SendWire(r, kMwFrom, In(i)) == In(i));
  k = -1;
  for (uint32_t i = 4; i <= 5; ++i) CHECK(SendWire(r, kMwFrom, In(i)) == In(i));
  CHECK(r.car.counters().bundles_sent == 0 && r.car.counters().repeats_sent == 0);
  k = 2;  // the positive side: the same carrier bundles once K allows it
  CHECK(SendWire(r, kMwFrom, In(6)) == In(6));  // K <= 0 left the history empty (E10)
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(7)), In(7), {In(6)}));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(8)), In(8), {In(6), In(7)}));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(9)), In(9), {In(7), In(8)}));  // the last K = 2 only
  k = 9;  // clamped to 4
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(10)), In(10), {In(6), In(7), In(8), In(9)}));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(11)), In(11), {In(7), In(8), In(9), In(10)}));
  r.car.Stop();
}

// Brief: datagram 3 is lost on the wire (the fake server takes it and does not forward it); datagram 4's repeat
// fills it: the receiver's ring yields frame 3, then 4. Two real carriers, A (kMe) sends to B (kB); B receives from
// member 4097 (E12: 8194, 4097, the sender, the match, 701..704). Wrong versions: repeats ignored; a repeat put after
// its primary; the seen repeats 1 and 2 delivered again.
void LostPrimaryFilledByRepeat() {
  Rig a, b;
  const wire::Token tok = Tok(0xA4);
  CHECK(a.Up() && b.Up(false, false, nullptr, kB));
  a.car.SetRoom(Room(tok, {kMe, kB}));
  b.car.SetRoom(Room(tok, {kMe, kB}));
  std::vector<std::optional<Bytes>> relays;
  for (uint32_t k = 1; k <= 4; ++k) {
    CHECK(a.car.SendFromGame(kB, In(k)));
    relays.push_back(TakeRelayTo(a, kB));
  }
  CHECK(Forward(b, relays[0]) && Forward(b, relays[1]));
  CHECK(FramesOf(GameDrain(b)) == Frames({1, 2}));
  CHECK(Forward(b, relays[3]));  // relays[2] is lost
  std::vector<uint32_t> from;
  const auto got = GameDrain(b, &from);
  CHECK(got.size() == 2 && got[0] == In(3) && got[1] == In(4));
  // review F2: the repeat (frame 3) and the bundled primary (frame 4) are both from member 4097
  CHECK(from.size() == 2 && from[0] == kMe && from[1] == kMe);
  const auto c = b.car.counters();
  // dups: datagram 2's repeat (frame 1) and datagram 4's repeats of frames 1 and 2; used: datagram 4's frame 3
  CHECK(c.repeats_used == 1 && c.repeats_dup == 1 + 2 && c.delivered == 3);
  CHECK(b.car.InputArrived(kMwMatch, kMwSender, kMwF + 3));
  a.car.Stop();
  b.car.Stop();
}

// A repeat the table has seen is not delivered again. Wrong version: every repeat put in the ring.
void RepeatNotDeliveredTwice() {
  Rig r;
  const wire::Token tok = Tok(0xA5);
  CHECK(MwUp(r, tok));
  CHECK(Feed(r, tok, kMwFrom, In(1)) && Feed(r, tok, kMwFrom, In(2)));
  CHECK(Feed(r, tok, kMwFrom, Bundle(In(3), {In(1), In(2)})));
  auto got = GameDrain(r);
  CHECK(got.size() == 3 && got[0] == In(1) && got[1] == In(2) && got[2] == In(3));
  auto c = r.car.counters();
  CHECK(c.repeats_dup == 2 && c.repeats_used == 0 && c.delivered == 3);
  CHECK(Feed(r, tok, kMwFrom, Bundle(In(4), {In(2), In(3)})));
  got = GameDrain(r);
  CHECK(got.size() == 1 && got[0] == In(4));
  c = r.car.counters();
  CHECK(c.repeats_dup == 4 && c.repeats_used == 0 && c.delivered == 4);
  r.car.Stop();
}

// The primary always enters the ring, even when the table has seen its frame (the game's own resend), plain or in a
// bundle. Wrong version: the primary filtered by the table.
void PrimaryDeliveredEvenIfSeen() {
  Rig r;
  const wire::Token tok = Tok(0xA6);
  CHECK(MwUp(r, tok));
  CHECK(Feed(r, tok, kMwFrom, In(1)) && Feed(r, tok, kMwFrom, In(1)));
  auto got = GameDrain(r);
  CHECK(got.size() == 2 && got[0] == In(1) && got[1] == In(1));
  CHECK(Feed(r, tok, kMwFrom, In(2)) && Feed(r, tok, kMwFrom, Bundle(In(2), {In(1)})));
  got = GameDrain(r);
  CHECK(got.size() == 2 && got[0] == In(2) && got[1] == In(2));
  const auto c = r.car.counters();
  CHECK(c.delivered == 4 && c.repeats_dup == 1 && c.repeats_used == 0);
  r.car.Stop();
}

// A bundle whose repeat names another sender (or another match) is refused whole: nothing in the ring, nothing noted,
// bundles_bad += 1; the same bundle with the repeat repaired is delivered (E13). Wrong versions: the primary delivered
// anyway; the good pieces delivered; the refusal not counted.
void HostileBundleDeliversNothing() {
  Rig r;
  const wire::Token tok = Tok(0xA7);
  CHECK(MwUp(r, tok));
  const CarrierCounters c0 = r.car.counters();
  CHECK(Feed(r, tok, kMwFrom, Bundle(In(2), {Input(kMwMatch, kMwSender3, kMwF + 1)})));
  CHECK(Feed(r, tok, kMwFrom, Bundle(In(2), {In(1, kMwMatch2)})));
  CHECK(GameDrain(r).empty());
  const CarrierCounters c1 = r.car.counters();
  CHECK(c1.bundles_bad == c0.bundles_bad + 2 && c1.delivered == c0.delivered && c1.DroppedTotal() == c0.DroppedTotal() + 2);
  CHECK(!r.car.InputArrived(kMwMatch, kMwSender, kMwF + 2) && r.car.LastInputSeq(kMwSender) == 0);
  CHECK(Feed(r, tok, kMwFrom, Bundle(In(2), {In(1)})));
  const auto got = GameDrain(r);
  CHECK(got.size() == 2 && got[0] == In(1) && got[1] == In(2));
  const CarrierCounters c2 = r.car.counters();
  CHECK(c2.repeats_used == c0.repeats_used + 1 && c2.delivered == c0.delivered + 1 && c2.bundles_bad == c1.bundles_bad);
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 2) && r.car.InputArrived(kMwMatch, kMwSender, kMwF + 1));
  r.car.Stop();
}

// Member 3 (a spectator) names member 2 in a type-9: dropped whole and counted, plain, bundled, as a resend request and as
// a control code, before the ring, the arrival table and the game see it, so member 2's own input for the same frame still
// arrives. What names its real sender, and every datagram that is no type-9, passes as before. Wrong versions: only plain
// inputs checked; only bundles; a control code let through; every datagram of another type refused; the frame noted.
void ForgedInputSenderIsDropped() {
  Lines* log = OwnLog();
  Rig r;
  r.owns_sender = [](uint32_t from, uint64_t sender) {
    return (from == kMwFrom && sender == kMwSender) || (from == kMwThird && sender == kMwSender3);
  };
  const wire::Token tok = Tok(0xAE);
  CHECK(r.Up(false, false, log));
  r.car.SetRoom(Room(tok, {kMe, kMwFrom, kMwThird}));
  const CarrierCounters c0 = r.car.counters();
  Bytes request = In(5), ended = In(5);
  request[21] = 0x80;                                        // a resend request for the same frame
  for (size_t i = 21; i < 25; ++i) ended[i] = 0xFF;          // a control code
  CHECK(Feed(r, tok, kMwThird, In(5)));
  CHECK(Feed(r, tok, kMwThird, Bundle(In(6), {In(5)})));
  CHECK(Feed(r, tok, kMwThird, request));
  CHECK(Feed(r, tok, kMwThird, ended));
  CHECK(GameDrain(r).empty());
  const CarrierCounters c1 = r.car.counters();
  CHECK(c1.input_forged == c0.input_forged + 4 && c1.delivered == c0.delivered && c1.bundles_bad == c0.bundles_bad);
  CHECK(c1.DroppedTotal() == c0.DroppedTotal() + 4);
  CHECK(!r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5) && r.car.LastInputSeq(kMwSender) == 0);
  // the real ones, in any form
  const Bytes own3 = In(5, kMwMatch, kMwSender3);
  Bytes chat = In(5);
  chat[2] = 4;  // another type of the game's, naming whoever it likes
  Bytes small = {0, 3, 9, 1, 2};  // too short to name a sender: the game's own size check has it
  CHECK(Feed(r, tok, kMwFrom, Bundle(In(6), {In(5)})));
  CHECK(Feed(r, tok, kMwFrom, request));
  CHECK(Feed(r, tok, kMwThird, own3));
  CHECK(Feed(r, tok, kMwThird, chat));
  CHECK(Feed(r, tok, kMwThird, small));
  const auto got = GameDrain(r);
  CHECK(got == (std::vector<Bytes>{In(5), In(6), request, own3, chat, small}));
  CHECK(r.car.counters().input_forged == c1.input_forged);
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5) && r.car.InputArrived(kMwMatch, kMwSender, kMwF + 6));
  r.car.Stop();
  CHECK(Count(log, "carrier: input refused: member 3 named another player") == 1);  // four in one second: one line
}

// The same three datagrams through each inbound point (a plain input; a bundle with one seen and one new repeat; a
// refused bundle): the same ring and the same counter moves, DIRECT also moving direct_received once per wire
// datagram. Wrong versions: the rule in AcceptLocked only (the DIRECT half gets the bundle's bytes); in DirectLocked
// only (the RELAY half does).
void BundleAppliesOnDirectAndRelay() {
  Lines* log = OwnLog();
  Rig r;
  Fake peer;
  CHECK(peer.u.Open() && r.Up(true, false, log));
  const wire::Token tok = Tok(0xA8);
  r.car.SetRoom(RoomEp(tok, {{kMe, r.Ep()}, {kMwFrom, peer.u.Ep()}}));
  const auto run = [&](const char* what, uint64_t match, const std::function<void(const Bytes&)>& send, bool direct) {
    const CarrierCounters c0 = r.car.counters();
    const auto feed = [&](const Bytes& p) {
      const uint32_t t0 = Taken(r.car.counters());
      send(p);
      return W([&] { return Taken(r.car.counters()) == t0 + 1; });
    };
    const Bytes i1 = In(1, match), i2 = In(2, match), i3 = In(3, match);
    bool ok = feed(i1) && feed(Bundle(i3, {i1, i2})) && feed(Bundle(i3, {Input(match, kMwSender3, kMwF + 2)}));
    std::vector<uint32_t> from;
    const auto got = GameDrain(r, &from);
    const CarrierCounters c = r.car.counters();
    ok = ok && got.size() == 3 && got[0] == i1 && got[1] == i2 && got[2] == i3;
    // review F2: the plain input, the repeat (i2) and the bundled primary (i3) are all from member 2
    ok = ok && from.size() == 3 && from[0] == kMwFrom && from[1] == kMwFrom && from[2] == kMwFrom;
    ok = ok && c.repeats_used == c0.repeats_used + 1 && c.repeats_dup == c0.repeats_dup + 1 &&
         c.bundles_bad == c0.bundles_bad + 1 && c.delivered == c0.delivered + 2 &&
         c.direct_received == c0.direct_received + (direct ? 2u : 0u);
    if (!ok) std::printf("  bundle through %s: %zu in the ring\n", what, got.size());
    CHECK(ok);
  };
  run("relay", kMwMatch, [&](const Bytes& p) { r.To(RelayB(tok, kMwFrom, kMe, 0, p)); }, false);
  run("direct", kMwMatch2, [&](const Bytes& p) { peer.u.Send(r.car.port(), DirectB(tok, kMwFrom, kMe, 0, p)); }, true);
  r.car.Stop();
}

// A new match id empties the history first: its first input is plain, its second carries only it. Wrong version: the
// old match's inputs repeated into the new one.
void HistoryClearedOnNewMatch() {
  Rig r;
  const wire::Token tok = Tok(0xA9);
  CHECK(MwUp(r, tok));
  CHECK(SendWire(r, kMwFrom, In(1)) == In(1));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(2)), In(2), {In(1)}));
  CHECK(SendWire(r, kMwFrom, In(3, kMwMatch2)) == In(3, kMwMatch2));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(4, kMwMatch2)), In(4, kMwMatch2), {In(3, kMwMatch2)}));
  r.car.Stop();
}

// Brief: WaitInput(500 ms) returns true soon after an input arrives (asserted under 250 ms of wall time, slack for a
// busy PC), and false after about the timeout with none (at least 80 %). InputArrived names the frame.
void InputArrivedAndWaitInputWake() {
  Rig r;
  const wire::Token tok = Tok(0xAA);
  CHECK(MwUp(r, tok));
  CHECK(!r.car.WaitInput(std::chrono::microseconds(0)));
  CHECK(!r.car.InputArrived(kMwMatch, kMwSender, kMwF + 1));
  std::atomic<int64_t> sent_us{0};
  std::thread inject([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    sent_us = WallUs();
    r.To(RelayB(tok, kMwFrom, kMe, 0, In(1)));
  });
  const int64_t t0 = WallUs();
  const bool woke = r.car.WaitInput(std::chrono::milliseconds(500));
  const int64_t t1 = WallUs();
  inject.join();
  std::printf("  WaitInput: %d after %lld ms, %lld ms after the input was sent\n", int(woke), (long long)((t1 - t0) / 1000),
              (long long)((t1 - sent_us.load()) / 1000));
  CHECK(woke && sent_us.load() != 0 && t1 >= sent_us.load() && t1 - sent_us.load() < 250000);
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 1));
  const int64_t t2 = WallUs();
  const bool none = r.car.WaitInput(std::chrono::milliseconds(500));
  const int64_t ms = (WallUs() - t2) / 1000;
  std::printf("  WaitInput with none: %d after %lld ms\n", int(none), (long long)ms);
  CHECK(!none && ms >= 400);
  r.car.Stop();
}

// A full ring notes nothing: an input that did not enter the ring is not in the table, plain or bundled; after the
// game drains, the same frame as a repeat IS used (E13). Wrong version: the note before the ring-full test.
void RingFullNotesNothing() {
  Rig r;
  const wire::Token tok = Tok(0xAB);
  CHECK(MwUp(r, tok));
  for (int i = 0; i < 256; ++i) {
    r.To(RelayB(tok, kMwFrom, kMe, 0, {1}));
    if (i % 64 == 63) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  CHECK(W([&] { return r.car.counters().delivered == 256; }));
  const CarrierCounters c0 = r.car.counters();
  CHECK(Feed(r, tok, kMwFrom, In(1)));
  CHECK(Feed(r, tok, kMwFrom, Bundle(In(2), {In(1)})));
  const CarrierCounters c1 = r.car.counters();
  CHECK(c1.in_full == c0.in_full + 2 && c1.delivered == c0.delivered && c1.repeats_used == 0 && c1.repeats_dup == 0);
  CHECK(!r.car.InputArrived(kMwMatch, kMwSender, kMwF + 1) && !r.car.InputArrived(kMwMatch, kMwSender, kMwF + 2));
  CHECK(r.car.LastInputSeq(kMwSender) == 0 && !r.car.WaitInput(std::chrono::microseconds(0)));
  const auto old = GameDrain(r);
  CHECK(old.size() == 256 && std::all_of(old.begin(), old.end(), [](const Bytes& b) { return b == Bytes{1}; }));
  CHECK(Feed(r, tok, kMwFrom, Bundle(In(2), {In(1)})));
  const auto got = GameDrain(r);
  CHECK(got.size() == 2 && got[0] == In(1) && got[1] == In(2));
  CHECK(r.car.counters().repeats_used == 1 && r.car.InputArrived(kMwMatch, kMwSender, kMwF + 1));
  CHECK(r.car.WaitInput(std::chrono::microseconds(0)));
  r.car.Stop();
}

// A SetRoom with the same token (a member list change; even one that drops member 2, then takes it back) clears
// neither the table nor member 2's send history. Wrong version: either cleared by every SetRoom.
void SameTokenSetRoomKeepsTable() {
  Rig r;
  const wire::Token tok = Tok(0xAC);
  CHECK(MwUp(r, tok, {kMe, kMwFrom, kMwThird}));
  CHECK(SendWire(r, kMwFrom, In(1)) == In(1));
  CHECK(Feed(r, tok, kMwFrom, In(5)));
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5));
  r.car.SetRoom(Room(tok, {kMe, kMwFrom}));
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5));
  r.car.SetRoom(Room(tok, {kMe, kMwThird}));  // member 2 dropped
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5));
  r.car.SetRoom(Room(tok, {kMe, kMwFrom, kMwThird}));  // and back
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(2)), In(2), {In(1)}));
  CHECK(Feed(r, tok, kMwFrom, Bundle(In(6), {In(5)})));
  const auto c = r.car.counters();
  CHECK(c.repeats_dup == 1 && c.repeats_used == 0);
  r.car.Stop();
}

// A SetRoom with another token clears the table: the frame is unknown, LastInputSeq 0, and the same frame as a repeat
// under the new token is used, not a duplicate. Wrong version: the table kept across rooms.
void NewTokenSetRoomClearsTable() {
  Rig r;
  const wire::Token tok = Tok(0xAD), tok2 = Tok(0xAE);
  CHECK(MwUp(r, tok));
  CHECK(Feed(r, tok, kMwFrom, In(5)));
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5) && r.car.LastInputSeq(kMwSender) > 0);
  r.car.SetRoom(Room(tok2, {kMe, kMwFrom}));
  CHECK(!r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5) && r.car.LastInputSeq(kMwSender) == 0);
  CHECK(Feed(r, tok2, kMwFrom, Bundle(In(6), {In(5)})));
  const auto got = GameDrain(r);
  CHECK(got.size() == 3 && got[1] == In(5) && got[2] == In(6));
  CHECK(r.car.counters().repeats_used == 1 && r.car.counters().repeats_dup == 0);
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5));
  r.car.Stop();
}

// Dispatch E14: the simulator delays every datagram the transport sends. With the hello and the room's first probe
// gone and the test clock frozen (no HELLO0 resend, no probe until it moves) nothing but the 3 inputs is sent, so
// sim_delayed rises by exactly 3; none has reached the fake server 20 ms of wall time after the send, all 3 within
// 500 ms. Control: sim "" rises by 0. Wrong version: Start not passing config.sim to the transport.
void SimStringReachesTransport() {
  const auto run = [](const std::string& sim, uint32_t* rise, size_t* at20, int64_t* all_ms) {
    Rig r;
    r.sim = sim;
    const wire::Token tok = Tok(0xC0);
    if (!r.Up() || !r.fake.Take(wire::kKindHello0, {}, 1000)) return false;
    r.car.SetRoom(Room(tok, {kMe, kMwFrom}));
    if (!r.fake.Take(wire::kKindRelay, [](const Bytes& b) { return Chan(b, 1); }, 1000)) return false;
    Quiet(100);
    const uint32_t s0 = r.car.SimDelayedForTest();
    const int64_t t0 = WallUs();
    for (uint32_t k = 1; k <= 3; ++k) r.car.SendFromGame(kMwFrom, In(k));
    const int64_t left = 20 - (WallUs() - t0) / 1000;
    if (left > 0) r.fake.Pump(int(left));
    *at20 = 0;
    for (size_t i = 0; i < r.fake.got.size(); ++i)
      if (!r.fake.taken[i] && Fake::Is(r.fake.got[i], wire::kKindRelay) && Chan(r.fake.got[i], 0)) ++*at20;
    bool all = true;
    for (int k = 0; k < 3; ++k) all = all && TakeRelayTo(r, kMwFrom).has_value();
    *all_ms = all ? (WallUs() - t0) / 1000 : -1;
    W([&] { return r.car.SimDelayedForTest() - s0 >= 3; });
    Quiet(60);
    *rise = r.car.SimDelayedForTest() - s0;
    r.car.Stop();
    return true;
  };
  uint32_t rise = 0;
  size_t at20 = 0;
  int64_t all_ms = 0;
  CHECK(run("40,0,0", &rise, &at20, &all_ms));
  std::printf("  sim 40,0,0: sim_delayed rose by %u; %zu of 3 inputs at the server after 20 ms; all 3 after %lld ms\n", rise,
              at20, (long long)all_ms);
  CHECK(rise == 3 && at20 == 0 && all_ms >= 0 && all_ms < 500);
  uint32_t rise0 = 99;
  CHECK(run("", &rise0, &at20, &all_ms));
  std::printf("  sim off: sim_delayed rose by %u; all 3 after %lld ms\n", rise0, (long long)all_ms);
  CHECK(rise0 == 0 && all_ms >= 0);
}

// After bundled receives every datagram the game gets is a plain input (ParseInput true, IsBundle false), at least 6
// of them (E13). Wrong version: a bundle handed to the game.
void BundleNeverReachesTheGame() {
  Rig r;
  const wire::Token tok = Tok(0xB2);
  CHECK(MwUp(r, tok));
  CHECK(Feed(r, tok, kMwFrom, In(1)));
  CHECK(Feed(r, tok, kMwFrom, Bundle(In(2), {In(1)})));
  CHECK(Feed(r, tok, kMwFrom, Bundle(In(4), {In(2), In(3)})));
  CHECK(Feed(r, tok, kMwFrom, Bundle(In(7), {In(4), In(5), In(6)})));
  const auto got = GameDrain(r);
  bool plain = true;
  for (const Bytes& b : got) plain = plain && match::ParseInput(b).has_value() && !match::IsBundle(b);
  CHECK(got.size() >= 6 && plain);
  CHECK(FramesOf(got) == Frames({1, 2, 3, 4, 5, 6, 7}));
  r.car.Stop();
}

// Dispatch E7: 255 of 256 slots held; a bundle of primary + 4 new repeats: the primary takes slot 256, no repeat
// enters (a repeat needs two free slots). Two RecvForGame (2 free) and the same bundle again: exactly one repeat, the
// OLDEST, then the primary in the last slot, so the skipped repeats were not noted the first time. Wrong versions: a
// repeat may take the last slot (the primary is lost); skipped repeats noted.
void RepeatsLeaveRoomForPrimary() {
  Rig r;
  const wire::Token tok = Tok(0xB3);
  CHECK(MwUp(r, tok));
  for (int i = 0; i < 255; ++i) {
    r.To(RelayB(tok, kMwFrom, kMe, 0, {1}));
    if (i % 64 == 63) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  CHECK(W([&] { return r.car.counters().delivered == 255; }));
  const CarrierCounters c0 = r.car.counters();
  const Bytes bundle = Bundle(In(5), {In(1), In(2), In(3), In(4)});
  CHECK(Feed(r, tok, kMwFrom, bundle));
  const CarrierCounters c1 = r.car.counters();
  CHECK(c1.delivered == c0.delivered + 1 && c1.repeats_used == c0.repeats_used && c1.in_full == c0.in_full);
  Bytes d;
  uint32_t from = 0;
  CHECK(r.car.RecvForGame(&d, &from) && r.car.RecvForGame(&d, &from));
  CHECK(Feed(r, tok, kMwFrom, bundle));
  const CarrierCounters c2 = r.car.counters();
  CHECK(c2.repeats_used == c0.repeats_used + 1 && c2.in_full == c0.in_full && c2.delivered == c0.delivered + 2);
  const auto got = GameDrain(r);
  const bool ones = got.size() == 256 && std::all_of(got.begin(), got.begin() + 253, [](const Bytes& b) { return b == Bytes{1}; });
  CHECK(ones && got[253] == In(5) && got[254] == In(1) && got[255] == In(5));
  r.car.Stop();
}

// Two real carriers, 6 inputs at K 4 sent and forwarded: the wire counters count datagrams, not pieces. Wrong
// version: delivered or relays_queued counted per piece.
void WireCountersCountDatagramsNotPieces() {
  Rig a, b;
  const wire::Token tok = Tok(0xB4);
  CHECK(a.Up() && b.Up(false, false, nullptr, kB));
  a.car.SetRoom(Room(tok, {kMe, kB}));
  b.car.SetRoom(Room(tok, {kMe, kB}));
  for (uint32_t k = 1; k <= 6; ++k) {
    CHECK(a.car.SendFromGame(kB, In(k)));
    CHECK(Forward(b, TakeRelayTo(a, kB)));
  }
  const CarrierCounters ca = a.car.counters(), cb = b.car.counters();
  CHECK(cb.delivered == 6 && ca.relays_queued == 6 && ca.bundles_sent == 5 && ca.repeats_sent == 1 + 2 + 3 + 4 + 4);
  CHECK(cb.repeats_dup == 1 + 2 + 3 + 4 + 4 && cb.repeats_used == 0 && GameDrain(b).size() == 6);
  a.car.Stop();
  b.car.Stop();
}

// Each refused bundle (version 2, no pieces, a truncated piece, a primary that is not an input) moves bundles_bad and
// DroppedTotal by exactly 1 and delivers nothing; a good bundle after them moves neither. Wrong version: bundles_bad
// left out of DroppedTotal.
void RefusedBundleCountsInDroppedTotal() {
  Rig r;
  const wire::Token tok = Tok(0xB5);
  CHECK(MwUp(r, tok));
  Bytes truncated = Bundle(In(2), {In(1)});
  truncated.pop_back();
  const std::vector<std::pair<const char*, Bytes>> bad = {{"version 2", Bundle(In(2), {In(1)}, 2)},
                                                          {"no pieces", Bytes{0xFF, 0xB1, 1, 0}},
                                                          {"truncated", truncated},
                                                          {"primary not an input", Bundle(Bytes{1, 2, 3}, {})}};
  for (const auto& [what, b] : bad) {
    const CarrierCounters c0 = r.car.counters();
    const bool fed = Feed(r, tok, kMwFrom, b);
    const CarrierCounters c1 = r.car.counters();
    const bool ok = fed && c1.bundles_bad == c0.bundles_bad + 1 && c1.DroppedTotal() == c0.DroppedTotal() + 1 &&
                    c1.delivered == c0.delivered && GameDrain(r).empty();
    if (!ok) std::printf("  refused bundle %s: bad %u -> %u\n", what, c0.bundles_bad, c1.bundles_bad);
    CHECK(ok);
  }
  const CarrierCounters c0 = r.car.counters();
  CHECK(Feed(r, tok, kMwFrom, Bundle(In(2), {In(1)})));
  const CarrierCounters c1 = r.car.counters();
  CHECK(c1.delivered == c0.delivered + 1 && c1.DroppedTotal() == c0.DroppedTotal() && GameDrain(r).size() == 2);
  r.car.Stop();
}

// Inputs sent to member 2 are never repeated to member 3, and the reverse. Wrong version: one history for the carrier.
void HistoryIsPerDestination() {
  Rig r;
  const wire::Token tok = Tok(0xB6);
  CHECK(MwUp(r, tok, {kMe, kMwFrom, kMwThird}));
  CHECK(SendWire(r, kMwFrom, In(1)) == In(1));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(2)), In(2), {In(1)}));
  CHECK(SendWire(r, kMwThird, In(3)) == In(3));
  CHECK(IsBundleOf(SendWire(r, kMwThird, In(4)), In(4), {In(3)}));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(5)), In(5), {In(1), In(2)}));
  r.car.Stop();
}

// A payload that fails ParseInput ({1}; a 53-byte block whose byte +2 is 8) crosses both ways byte-identical and moves
// none of the five new counters; then one bundled input does move bundles_sent and repeats_used (E13).
void PlainNonInputUntouched() {
  Rig r;
  const wire::Token tok = Tok(0xB7);
  CHECK(MwUp(r, tok));
  Bytes eight = In(1);
  eight[2] = 8;
  const Bytes one = {1};
  const CarrierCounters c0 = r.car.counters();
  CHECK(Feed(r, tok, kMwFrom, one) && Feed(r, tok, kMwFrom, eight));
  const auto got = GameDrain(r);
  CHECK(got.size() == 2 && got[0] == one && got[1] == eight);
  CHECK(SendWire(r, kMwFrom, one) == one && SendWire(r, kMwFrom, eight) == eight);
  CHECK(SameNewCounters(r.car.counters(), c0));
  CHECK(SendWire(r, kMwFrom, In(2)) == In(2) && IsBundleOf(SendWire(r, kMwFrom, In(3)), In(3), {In(2)}));
  CHECK(Feed(r, tok, kMwFrom, Bundle(In(3), {In(2)})));
  const CarrierCounters c1 = r.car.counters();
  CHECK(c1.bundles_sent == c0.bundles_sent + 1 && c1.repeats_used == c0.repeats_used + 1);
  r.car.Stop();
}

// WaitInput(0) takes the new sequence and leaves the event set; the next WaitInput(100 ms) with no new input wakes on
// that stale event, finds the sequence unchanged and waits on: false after at least 80 ms. Wrong version: true (or an
// early false) on the stale event.
void WaitInputStaleEventDoesNotEndEarly() {
  Rig r;
  const wire::Token tok = Tok(0xB8);
  CHECK(MwUp(r, tok));
  CHECK(Feed(r, tok, kMwFrom, In(1)));
  CHECK(r.car.WaitInput(std::chrono::microseconds(0)));
  const int64_t t0 = WallUs();
  const bool again = r.car.WaitInput(std::chrono::milliseconds(100));
  const int64_t ms = (WallUs() - t0) / 1000;
  std::printf("  WaitInput after a stale event: %d after %lld ms\n", int(again), (long long)ms);
  CHECK(!again && ms >= 80);
  r.car.Stop();
}

// LastInputSeq rises only when that sender delivers something new, per sender. Wrong versions: one value for every
// sender; a rise on a duplicate.
void LastInputSeqRisesPerSender() {
  Rig r;
  const wire::Token tok = Tok(0xB9);
  CHECK(MwUp(r, tok, {kMe, kMwFrom, kMwThird}));
  CHECK(r.car.LastInputSeq(kMwSender) == 0 && r.car.LastInputSeq(kMwSender3) == 0);
  CHECK(Feed(r, tok, kMwFrom, In(1)));
  const uint32_t a = r.car.LastInputSeq(kMwSender);
  CHECK(a > 0 && r.car.LastInputSeq(kMwSender3) == 0);
  CHECK(Feed(r, tok, kMwThird, Input(kMwMatch, kMwSender3, kMwF + 11)));
  const uint32_t b = r.car.LastInputSeq(kMwSender3);
  CHECK(b > a && r.car.LastInputSeq(kMwSender) == a);
  CHECK(Feed(r, tok, kMwFrom, In(1)));  // a duplicate
  CHECK(r.car.LastInputSeq(kMwSender) == a);
  CHECK(Feed(r, tok, kMwFrom, In(2)));
  CHECK(r.car.LastInputSeq(kMwSender) > b && r.car.LastInputSeq(kMwSender3) == b);
  r.car.Stop();
}

// InputArrived needs the match id, the sender and the frame (swapped fields: false).
void InputArrivedNeedsMatchIdAndSender() {
  Rig r;
  const wire::Token tok = Tok(0xBA);
  CHECK(MwUp(r, tok));
  CHECK(Feed(r, tok, kMwFrom, In(4)));
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 4));
  CHECK(!r.car.InputArrived(kMwMatch2, kMwSender, kMwF + 4));
  CHECK(!r.car.InputArrived(kMwMatch, kMwSender3, kMwF + 4));
  CHECK(!r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5));
  CHECK(!r.car.InputArrived(kMwSender, kMwMatch, kMwF + 4));
  r.car.Stop();
}

// ClearRoom empties the table (InputArrived false, LastInputSeq 0) and the send history (the next input to that member
// after the room is back is plain). The history half is also emptied by the SetRoom that follows (no room: !same).
void ClearRoomClearsTableAndHistory() {
  Rig r;
  const wire::Token tok = Tok(0xBB);
  CHECK(MwUp(r, tok));
  CHECK(SendWire(r, kMwFrom, In(1)) == In(1));
  CHECK(Feed(r, tok, kMwFrom, In(5)));
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5));
  r.car.ClearRoom();
  CHECK(!r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5) && r.car.LastInputSeq(kMwSender) == 0);
  r.car.SetRoom(Room(tok, {kMe, kMwFrom}));
  CHECK(SendWire(r, kMwFrom, In(2)) == In(2));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(3)), In(3), {In(2)}));
  r.car.Stop();
}

// Stop empties the table and the histories (after the I/O thread is joined). The carrier still queues after Stop
// (nothing drains: InboundRing), so the history half is read from the counters: the next input is plain, the one
// after it carries one repeat.
void StopClearsTableAndHistory() {
  Rig r;
  const wire::Token tok = Tok(0xBC);
  CHECK(MwUp(r, tok));
  CHECK(SendWire(r, kMwFrom, In(1)) == In(1));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(2)), In(2), {In(1)}));
  CHECK(Feed(r, tok, kMwFrom, In(5)));
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5));
  r.car.Stop();
  CHECK(!r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5) && r.car.LastInputSeq(kMwSender) == 0);
  const CarrierCounters c0 = r.car.counters();
  CHECK(r.car.SendFromGame(kMwFrom, In(3)));
  const CarrierCounters c1 = r.car.counters();
  CHECK(c1.relays_queued == c0.relays_queued + 1 && c1.bundles_sent == c0.bundles_sent);
  CHECK(r.car.SendFromGame(kMwFrom, In(4)));
  const CarrierCounters c2 = r.car.counters();
  CHECK(c2.bundles_sent == c0.bundles_sent + 1 && c2.repeats_sent == c0.repeats_sent + 1);
}

// E9: before Start and after Stop WaitInput is false at once, even with an arrival not yet taken; while running it
// takes that arrival (the positive side).
void WaitInputOffWhenNotRunning() {
  {
    Carrier idle;
    const int64_t t0 = WallUs();
    CHECK(!idle.WaitInput(std::chrono::milliseconds(50)) && WallUs() - t0 < 25000);
  }
  Rig r;
  const wire::Token tok = Tok(0xBD);
  CHECK(MwUp(r, tok));
  CHECK(Feed(r, tok, kMwFrom, In(1)));
  CHECK(r.car.WaitInput(std::chrono::microseconds(0)));
  CHECK(Feed(r, tok, kMwFrom, In(2)));  // not taken by a WaitInput
  r.car.Stop();
  const int64_t t0 = WallUs();
  CHECK(!r.car.WaitInput(std::chrono::milliseconds(50)) && WallUs() - t0 < 25000);
}

// E10: K 4 for 3 inputs, K 0 for one (sent plain, the history emptied), then K 4: plain, and the next carries exactly
// one repeat. Wrong version: K 0 leaving the history as it was.
void RepeatsZeroThenFourStartsFresh() {
  Rig r;
  std::atomic<int> k{4};
  r.repeats = [&k] { return k.load(); };
  const wire::Token tok = Tok(0xBE);
  CHECK(MwUp(r, tok));
  CHECK(SendWire(r, kMwFrom, In(1)) == In(1));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(2)), In(2), {In(1)}));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(3)), In(3), {In(1), In(2)}));
  k = 0;
  CHECK(SendWire(r, kMwFrom, In(4)) == In(4));
  k = 4;
  CHECK(SendWire(r, kMwFrom, In(5)) == In(5));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(6)), In(6), {In(5)}));
  r.car.Stop();
}

// E11: an input lost to a full outbound ring still enters the history (like one lost on the wire). The ring is filled
// as InboundRing does (transport stopped: 512 in its queue, 256 in the ring); bundles are counted when built, so the
// second dropped input shows the first in its repeat. Wrong version: the history appended only when the ring took it.
void SendRingFullStillFillsHistory() {
  Rig r;
  const wire::Token tok = Tok(0xBF);
  CHECK(MwUp(r, tok));
  r.car.Stop();
  for (int i = 0; i < 512 + 256; ++i) r.car.SendFromGame(kMwFrom, Bytes{7});
  const CarrierCounters c0 = r.car.counters();
  CHECK(c0.out_full == 0 && c0.relays_queued == 768);
  CHECK(r.car.SendFromGame(kMwFrom, In(1)) && r.car.SendFromGame(kMwFrom, In(2)));
  const CarrierCounters c1 = r.car.counters();
  CHECK(c1.out_full == 2 && c1.relays_queued == 768 && c1.bundles_sent == 1 && c1.repeats_sent == 1);
}

// E11: a SetRoom with another token empties the send histories: the next input is plain, the one after it carries
// only it. Wrong version: the histories kept across rooms.
void SetRoomNewTokenClearsHistory() {
  Rig r;
  const wire::Token tok = Tok(0xC1), tok2 = Tok(0xC2);
  CHECK(MwUp(r, tok));
  CHECK(SendWire(r, kMwFrom, In(1)) == In(1));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(2)), In(2), {In(1)}));
  r.car.SetRoom(Room(tok2, {kMe, kMwFrom}));
  CHECK(SendWire(r, kMwFrom, In(3)) == In(3));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(4)), In(4), {In(3)}));
  r.car.Stop();
}

// E11 / D14: "bundle refused from <n>" at most once a second of the carrier's clock: 3 refusals inside one second,
// one line; one more after the clock moved 1000 ms, a second line. Wrong version: a line per refusal.
void BundleRefusedLogOncePerSecond() {
  Lines* log = OwnLog();
  Rig r;
  CHECK(r.Up(false, false, log));
  const wire::Token tok = Tok(0xC3);
  r.car.SetRoom(Room(tok, {kMe, kMwFrom}));
  const Bytes bad = Bundle(In(2), {In(1)}, 2);
  const std::string line = "carrier: bundle refused from 2";
  for (int i = 0; i < 3; ++i) CHECK(Feed(r, tok, kMwFrom, bad));
  CHECK(W([&] { return Count(log, line) == 1; }));
  Quiet();
  CHECK(Count(log, line) == 1 && r.car.counters().bundles_bad == 3);
  r.Set(r.clock.load() + 1000);
  CHECK(Feed(r, tok, kMwFrom, bad));
  CHECK(W([&] { return Count(log, line) == 2; }));
  r.car.Stop();
}

// E11: members 2 and 3 send with different senders: each frame is known only with its own sender.
void TwoSendersTwoMembers() {
  Rig r;
  const wire::Token tok = Tok(0xC4);
  CHECK(MwUp(r, tok, {kMe, kMwFrom, kMwThird}));
  CHECK(Feed(r, tok, kMwFrom, Input(kMwMatch, kMwSender, kMwF + 21)));
  CHECK(Feed(r, tok, kMwThird, Input(kMwMatch, kMwSender3, kMwF + 31)));
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 21) && r.car.InputArrived(kMwMatch, kMwSender3, kMwF + 31));
  CHECK(!r.car.InputArrived(kMwMatch, kMwSender3, kMwF + 21) && !r.car.InputArrived(kMwMatch, kMwSender, kMwF + 31));
  r.car.Stop();
}

// ---- review fix round 1 (rulings P4-13..P4-16) ----

// Two real carriers (A = kMe sends to B = kB, relay; B's fake forwards every datagram): A sends the given inputs to
// B; returns what B's game gets, with B's counters.
std::vector<Bytes> SendThroughPair(const wire::Token& tok, const std::vector<Bytes>& inputs, CarrierCounters* ca,
                                   CarrierCounters* cb, std::vector<Bytes>* on_wire) {
  Rig a, b;
  if (!a.Up() || !b.Up(false, false, nullptr, kB)) return {};
  a.car.SetRoom(Room(tok, {kMe, kB}));
  b.car.SetRoom(Room(tok, {kMe, kB}));
  for (const Bytes& in : inputs) {
    CHECK(a.car.SendFromGame(kB, in));
    const auto rl = TakeRelayTo(a, kB);
    const auto m = rl ? wire::DecodeRelay(*rl) : std::nullopt;
    on_wire->push_back(m ? m->payload : Bytes{});
    CHECK(Forward(b, rl));
  }
  *ca = a.car.counters();
  *cb = b.car.counters();
  const auto got = GameDrain(b);
  a.car.Stop();
  b.car.Stop();
  return got;
}

// Review F1 (P4-13): inputs of two senders interleaved to one member in one match. A bundle never mixes senders (the
// receiver refuses such a bundle whole: rpo_match.h:59-62), so every primary is delivered. Wrong version: the history
// keyed by destination and match id only (delivered 1 of 6, bundles_bad 5 in the review's demonstration).
void MixedSendersEveryPrimaryDelivered() {
  std::vector<Bytes> in;
  for (uint32_t k = 1; k <= 6; ++k) in.push_back(In(k, kMwMatch, k % 2 ? kMwSender : kMwSender3));
  CarrierCounters ca, cb;
  std::vector<Bytes> on_wire;
  const auto got = SendThroughPair(Tok(0xC5), in, &ca, &cb, &on_wire);
  std::printf("  mixed senders: %zu of 6 delivered, bundles_bad %u, bundles_sent %u\n", got.size(), cb.bundles_bad,
              ca.bundles_sent);
  CHECK(got == in && cb.delivered == 6 && cb.bundles_bad == 0);
  CHECK(ca.bundles_sent == 0);  // every input's sender differs from the one before: each history holds one sender
}

// Review F1: A,A,A,B,B,B,B,B: all 8 primaries delivered, and the first B leaves plain (the switch empties the
// history); the B after it carries only that B.
void SenderSwitchEveryPrimaryDelivered() {
  std::vector<Bytes> in;
  for (uint32_t k = 1; k <= 8; ++k) in.push_back(In(k, kMwMatch, k <= 3 ? kMwSender : kMwSender3));
  CarrierCounters ca, cb;
  std::vector<Bytes> on_wire;
  const auto got = SendThroughPair(Tok(0xC6), in, &ca, &cb, &on_wire);
  std::printf("  sender switch: %zu of 8 delivered, bundles_bad %u\n", got.size(), cb.bundles_bad);
  CHECK(got == in && cb.delivered == 8 && cb.bundles_bad == 0);
  CHECK(on_wire.size() == 8 && on_wire[3] == in[3] && IsBundleOf(on_wire[4], in[4], {in[3]}));
  CHECK(on_wire.size() == 8 && IsBundleOf(on_wire[2], in[2], {in[0], in[1]}));
}

// Review F4 (P4-15), D13: repeats() is called once per SendFromGame with no carrier lock held: the lambda takes both
// carrier locks itself, mu through counters() and in_mu through LastInputSeq() (P4-20), so a read of K under either
// one deadlocks or aborts here. (out_mu has no public accessor; a read of K under it is not pinned by this test.)
void RepeatsCalledWithoutCarrierLock() {
  Rig r;
  std::atomic<int> calls{0};
  r.repeats = [&r, &calls] {
    (void)r.car.counters();
    (void)r.car.LastInputSeq(kMwSender);
    ++calls;
    return 4;
  };
  const wire::Token tok = Tok(0xC7);
  CHECK(MwUp(r, tok));
  CHECK(SendWire(r, kMwFrom, In(1)) == In(1));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(2)), In(2), {In(1)}));
  CHECK(SendWire(r, kMwFrom, Bytes{1}) == Bytes{1});
  CHECK(calls.load() == 3);
  r.car.Stop();
}

// Review F4: a DIRECT send bundles like a RELAY one. The TwoCarriers fixture (both switch to DIRECT); A sends two
// inputs to B as DIRECT; B's counters show the second carried the first as a repeat (a duplicate there), and B's
// game gets both, from 4097. Wrong version: DIRECT sends the input unbundled.
void DirectSendIsBundled() {
  Lines* la = OwnLog();
  Lines* lb = OwnLog();
  Rig a, b;
  CHECK(a.Up(true, false, la, kMe) && b.Up(true, false, lb, kB));
  const wire::Token tok = Tok(0xC8);
  const uint32_t t0 = 700000;
  SetBoth(a, b, t0);
  const wire::Members m = RoomEp(tok, {{kMe, a.Ep()}, {kB, b.Ep()}});
  a.car.SetRoom(m);
  b.car.SetRoom(m);
  for (uint32_t k = 0; k < 3; ++k) {
    SetBoth(a, b, t0 + 250 * k);
    CHECK(W([&] { return a.car.counters().direct_answers == k + 1 && b.car.counters().direct_answers == k + 1; }));
  }
  CHECK(a.car.counters().switches == 1 && b.car.counters().switches == 1);
  CHECK(a.car.SendFromGame(kB, In(1)) && a.car.SendFromGame(kB, In(2)));
  CHECK(W([&] { return b.car.counters().direct_received == 2; }));
  const CarrierCounters ca = a.car.counters(), cb = b.car.counters();
  std::vector<uint32_t> from;
  const auto got = GameDrain(b, &from);
  CHECK(ca.direct_sent == 2 && ca.relays_queued == 0 && ca.bundles_sent == 1 && ca.repeats_sent == 1);
  CHECK(cb.repeats_dup == 1 && cb.repeats_used == 0 && cb.bundles_bad == 0);
  CHECK(got.size() == 2 && got[0] == In(1) && got[1] == In(2) && from.size() == 2 && from[0] == kMe && from[1] == kMe);
  a.car.Stop();
  b.car.Stop();
}

// Review F4: WaitInput(100 ms) with no input sleeps: the calling thread's CPU time over the call is under 50 ms (a
// busy PC adds wall time, not this thread's CPU time). Wrong version: a timer due at once, so the wait spins.
void WaitInputDoesNotSpin() {
  Rig r;
  const wire::Token tok = Tok(0xC9);
  CHECK(MwUp(r, tok));
  const auto cpu_us = [] {
    FILETIME c, e, k, u;
    GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u);
    const auto v = [](const FILETIME& f) { return (uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime) / 10; };
    return v(k) + v(u);
  };
  // GetThreadTimes counts in clock ticks (15.6 ms by default), so it sees a spin but not a fast poll. The thread's cycle
  // count is exact: a timer due "at once" (due time 0) fires about every 0.5 ms (measured: logs/t4f1_due0.log), about
  // 200 wakes in 100 ms, millions of cycles; one sleeping wait costs tens of thousands.
  ULONG64 k0 = 0, k1 = 0;
  QueryThreadCycleTime(GetCurrentThread(), &k0);
  const uint64_t c0 = cpu_us();
  const int64_t t0 = WallUs();
  const bool woke = r.car.WaitInput(std::chrono::milliseconds(100));
  const int64_t wall_ms = (WallUs() - t0) / 1000;
  const uint64_t cpu_ms = (cpu_us() - c0) / 1000;
  QueryThreadCycleTime(GetCurrentThread(), &k1);
  std::printf("  WaitInput(100 ms): %d after %lld ms wall, %llu ms of this thread's CPU, %llu cycles\n", int(woke),
              (long long)wall_ms, (unsigned long long)cpu_ms, (unsigned long long)(k1 - k0));
  CHECK(!woke && wall_ms >= 80 && cpu_ms < 50);
  CHECK(k1 - k0 < 2000000);
  r.car.Stop();
}

// Review F4: "a 2 ms wait is 2 ms": of 20 WaitInput(2 ms) with no input, the 5th smallest is under 10 ms, and the
// median is at least 1.5 ms (a wait that ends early). Wrong version: the timer made without the high-resolution flag.
// Why the 5th smallest and not the median (P4-21): load only adds time to a call, and a busy PC can delay the wake of
// most calls by a scheduling quantum, so a median ceiling can fail the right build; with a default-resolution timer
// every call after the first starts just after a clock tick and waits about one 15.6 ms tick, so only the first call
// can land early and us[4] still catches it, while the right build may have 15 late calls of 20 and pass.
// PC-dependent (P4-22): that catch holds only while the system timer is at its default; another process that raises
// the system-wide timer resolution shortens the wrong version's waits (about 6 ms seen) and it then passes.
void WaitInputShortWaitIsShort() {
  Rig r;
  const wire::Token tok = Tok(0xCA);
  CHECK(MwUp(r, tok));
  std::vector<int64_t> us;
  bool any = false;
  for (int i = 0; i < 20; ++i) {
    const int64_t t0 = WallUs();
    any = r.car.WaitInput(std::chrono::milliseconds(2)) || any;
    us.push_back(WallUs() - t0);
  }
  std::sort(us.begin(), us.end());
  const int64_t median = (us[9] + us[10]) / 2;
  std::printf("  WaitInput(2 ms) x20: median %lld us, 5th smallest %lld us, min %lld us, max %lld us\n",
              (long long)median, (long long)us[4], (long long)us[0], (long long)us[19]);
  CHECK(!any && median >= 1500);
  CHECK(us[4] < 10000);
  r.car.Stop();
}

// ---- match-wait Task 8a: RecvInputForGame, and the history after a resend (m1) ----
// Expected values from the brief: only a plain input of the asked match leaves the ring, the rest keeps its order.

// A type-9 control (the frame's top bit set) of match A, and a 21-byte type-9 that names match A: both carry the asked
// match id at +3, so only ParseInput keeps them in the ring.
void RecvInputSkipsOthers() {
  Rig r;
  const wire::Token tok = Tok(0xB1);
  CHECK(MwUp(r, tok, {kMe, kMwFrom, kMwThird}));
  const Bytes ctl = Input(kMwMatch, kMwSender, 0x80000000u | (kMwF + 5)), a5 = In(5);
  Bytes short21 = In(9);
  short21.resize(21);
  const Bytes a6 = In(6, kMwMatch, kMwSender3), b7 = In(7, kMwMatch2);
  CHECK(Feed(r, tok, kMwFrom, ctl) && Feed(r, tok, kMwFrom, a5) && Feed(r, tok, kMwThird, short21) &&
        Feed(r, tok, kMwThird, a6) && Feed(r, tok, kMwFrom, b7));
  const auto before = r.car.counters();
  Bytes d;
  uint32_t from = 0;
  CHECK(r.car.RecvInputForGame(kMwMatch, &d, &from) && d == a5 && from == kMwFrom);
  CHECK(r.car.RecvInputForGame(kMwMatch, &d, &from) && d == a6 && from == kMwThird);
  CHECK(!r.car.RecvInputForGame(kMwMatch, &d, &from));
  const auto after = r.car.counters();
  CHECK(SameNewCounters(before, after) && before.delivered == after.delivered && before.in_full == after.in_full &&
        before.DroppedTotal() == after.DroppedTotal());
  std::vector<uint32_t> froms;
  const std::vector<Bytes> rest = GameDrain(r, &froms);
  CHECK((rest == std::vector<Bytes>{ctl, short21, b7}));
  CHECK((froms == std::vector<uint32_t>{kMwFrom, kMwThird, kMwFrom}));
  r.car.Stop();
}

void RecvInputEmpty() {
  Rig r;
  const wire::Token tok = Tok(0xB2);
  Bytes d = {1, 2, 3};
  uint32_t from = 77;
  CHECK(!r.car.RecvInputForGame(kMwMatch, &d, &from));  // before Start
  CHECK(MwUp(r, tok));
  CHECK(!r.car.RecvInputForGame(kMwMatch, &d, &from));  // an empty ring
  const Bytes b7 = In(7, kMwMatch2);
  CHECK(Feed(r, tok, kMwFrom, b7));
  CHECK(!r.car.RecvInputForGame(kMwMatch, &d, &from));  // only another match's input
  CHECK((GameDrain(r) == std::vector<Bytes>{b7}));
  CHECK(Feed(r, tok, kMwFrom, In(8)));
  CHECK(r.car.RecvInputForGame(kMwMatch, nullptr, nullptr));  // null targets, as RecvForGame
  CHECK(GameDrain(r).empty());
  r.car.Stop();
}

// Taking an input leaves the arrival table as it was (PLAN CHECK A1: a ring of match A only).
void RecvInputKeepsTable() {
  Rig r;
  const wire::Token tok = Tok(0xB3);
  CHECK(MwUp(r, tok));
  CHECK(Feed(r, tok, kMwFrom, In(5)) && Feed(r, tok, kMwFrom, In(6)));
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5));
  const uint32_t seq = r.car.LastInputSeq(kMwSender);
  Bytes d;
  uint32_t from = 0;
  CHECK(r.car.RecvInputForGame(kMwMatch, &d, &from) && d == In(5));
  CHECK(r.car.InputArrived(kMwMatch, kMwSender, kMwF + 5) && r.car.InputArrived(kMwMatch, kMwSender, kMwF + 6));
  CHECK(r.car.LastInputSeq(kMwSender) == seq);
  r.car.Stop();
}

// m1 (PLAN CHECK A5): the game's resend of an OLD input is sent packed as today, and does not displace the newest ones
// from the history; nor does a resend of the newest (not above it).
void HistoryKeepsNewestAfterResend() {
  Rig r;
  const wire::Token tok = Tok(0xB4);
  CHECK(MwUp(r, tok));
  for (uint32_t k = 1; k <= 6; ++k) CHECK(!SendWire(r, kMwFrom, In(k)).empty());
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(3)), In(3), {In(3), In(4), In(5), In(6)}));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(7)), In(7), {In(3), In(4), In(5), In(6)}));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(7)), In(7), {In(4), In(5), In(6), In(7)}));
  CHECK(IsBundleOf(SendWire(r, kMwFrom, In(8)), In(8), {In(4), In(5), In(6), In(7)}));
  r.car.Stop();
}

// Spectator smoothness: plain 669-byte (0x29D) type-0x10 kind 4/5 blocks get one staggered plain resend after
// kSpectatorResendDelayMs (25 ms), deduped per (member, stream_key, block_seq), gated on repeats > 0, and
// cancelled on ClearRoom.
Bytes MakeSpecBlock(uint32_t stream_key, uint32_t block_seq, uint32_t kind = 4u) {
  Bytes b(match::kSpectatorBlockSize, 0);
  auto put = [&](size_t at, uint64_t v, int w) {
    for (int i = 0; i < w; ++i) b[at + i] = uint8_t(v >> (8 * (w - 1 - i)));
  };
  put(0, match::kSpectatorBlockSize - 2u, 2);
  b[2] = 0x10u;
  put(0x0Du, kMwSender, 8);
  put(0x15u, stream_key, 4);
  put(0x1Du, kind, 4);
  put(0x21u, block_seq, 4);
  b[0x25u] = uint8_t(block_seq & 0xFFu);
  return b;
}

void SpectatorStaggeredResend() {
  Rig r;
  std::atomic<int> k{4};
  r.repeats = [&k] { return k.load(); };
  const wire::Token tok = Tok(0xB5);
  CHECK(MwUp(r, tok, {kMe, kMwFrom, kMwThird}));

  // 1. Primary leaves immediately; no resend at +20 ms; plain duplicate leaves at +25 ms.
  const Bytes blk10 = MakeSpecBlock(0x100u, 10u);
  CHECK(SendWire(r, kMwFrom, blk10) == blk10);
  const uint32_t t0 = r.clock.load();
  r.Set(t0 + 20);
  Quiet();
  CHECK(!TakeRelayTo(r, kMwFrom).has_value());
  CHECK(r.car.counters().spectator_resends == 0);
  r.Set(t0 + 25);
  std::optional<Bytes> dup;
  CHECK(W([&] {
    dup = TakeRelayTo(r, kMwFrom);
    return dup.has_value();
  }));
  const auto dec = wire::DecodeRelay(*dup);
  CHECK(dec && dec->payload == blk10);
  CHECK(r.car.counters().spectator_resends == 1);

  // 2. Duplicate SendFromGame of the same (stream_key, block_seq) to the same peer does NOT queue another resend
  //    (prevents group-head relay amplification).
  CHECK(SendWire(r, kMwFrom, blk10) == blk10);
  r.Set(r.clock.load() + 40);
  Quiet();
  CHECK(!TakeRelayTo(r, kMwFrom).has_value());
  CHECK(r.car.counters().spectator_resends == 1);

  // 3. Same block sent to a different member (kMwThird) DOES get its own staggered resend.
  CHECK(SendWire(r, kMwThird, blk10) == blk10);
  r.Set(r.clock.load() + 25);
  std::optional<Bytes> dup3;
  CHECK(W([&] {
    dup3 = TakeRelayTo(r, kMwThird);
    return dup3.has_value();
  }));
  const auto dec3 = wire::DecodeRelay(*dup3);
  CHECK(dec3 && dec3->payload == blk10);
  CHECK(r.car.counters().spectator_resends == 2);

  // 4. repeats == 0 disables staggered spectator resends.
  k.store(0);
  const Bytes blk11 = MakeSpecBlock(0x100u, 11u);
  CHECK(SendWire(r, kMwFrom, blk11) == blk11);
  r.Set(r.clock.load() + 40);
  Quiet();
  CHECK(!TakeRelayTo(r, kMwFrom).has_value());
  CHECK(r.car.counters().spectator_resends == 2);

  // 5. Non-spectator type-0x10 kind 10 (0x22 bytes stream close) is NOT resent.
  k.store(4);
  Bytes close_pkt(0x22u, 0);
  close_pkt[1] = 0x20u;
  close_pkt[2] = 0x10u;
  close_pkt[0x20u] = 10u;
  CHECK(SendWire(r, kMwFrom, close_pkt) == close_pkt);
  r.Set(r.clock.load() + 40);
  Quiet();
  CHECK(!TakeRelayTo(r, kMwFrom).has_value());
  CHECK(r.car.counters().spectator_resends == 2);

  // 6. ClearRoom cancels any pending resend before its due time.
  const Bytes blk12 = MakeSpecBlock(0x100u, 12u);
  CHECK(SendWire(r, kMwFrom, blk12) == blk12);
  r.car.ClearRoom();
  r.Set(r.clock.load() + 50);
  Quiet();
  CHECK(!TakeRelayTo(r, kMwFrom).has_value());
  CHECK(r.car.counters().spectator_resends == 2);

  r.car.Stop();
}

// ---------------------------------------------------------------------------------------------------------------
// Symmetric-NAT peer port learning:
// (1) Peer B's MEMBERS entry on A has B's IP with a different port (decoy), simulating B behind symmetric NAT whose
//     port toward the server differs from its port toward A. B's direct probes from b.Ep() teach A B's actual peer
//     port, both switch to DIRECT, and game datagrams cross directly both ways.
// (2) A repeated SetRoom keeping B's same MEMBERS entry (e.g. another player joins) preserves the learned port and
//     kDirect; a genuinely changed MEMBERS entry still falls back to kRelay.
// (3) Non-probes / bad-payload probes while on kRelay, and any probe from another port while already kDirect, are
//     dropped as direct_drop_source without disturbing the active endpoint.
void SymmetricNatPeerPortLearned() {
  Lines la, lb;
  {
    Rig a, b;
    Fake decoy, other, moved;
    CHECK(decoy.u.Open() && other.u.Open() && moved.u.Open() && a.Up(true, false, &la, kMe) && b.Up(true, false, &lb, kB));
    const uint16_t a_port = a.car.port(), b_port = b.car.port();
    const wire::Token tok = Tok(0xA7);
    const uint32_t t0 = 1800000;
    const auto both = [&](uint32_t t) { SetBoth(a, b, t); };
    both(t0);
    // A sees B at decoy's port (server-observed port); B sees A at A's real port.
    a.car.SetRoom(RoomEp(tok, {{kMe, a.Ep()}, {kB, decoy.u.Ep()}}));
    b.car.SetRoom(RoomEp(tok, {{kMe, a.Ep()}, {kB, b.Ep()}}));
    for (uint32_t k = 0; k < 3; ++k) {
      both(t0 + 250 * k);
      CHECK(W([&] { return a.car.counters().direct_answers >= k + 1 && b.car.counters().direct_answers >= k + 1; }));
    }
    CHECK(a.car.counters().switches == 1 && b.car.counters().switches == 1);
    CHECK(a.car.counters().direct_drop_source == 0);
    CHECK(W([&] {
      return Count(&la, "carrier: path 8194 direct port learned") == 1 &&
             Count(&la, "carrier: path 8194 direct (3 answers)") == 1 &&
             Count(&lb, "carrier: path 4097 direct (3 answers)") == 1;
    }));
    // Direct game datagrams flow both ways on the learned port, never to decoy.
    Bytes d;
    uint32_t from = 0;
    CHECK(a.car.SendFromGame(kB, Bytes{0x5A, 0xA5}));
    CHECK(W([&] { return b.car.RecvForGame(&d, &from); }) && from == kMe && d == (Bytes{0x5A, 0xA5}));
    CHECK(b.car.SendFromGame(kMe, Bytes{0xC3, 0x3C}));
    CHECK(W([&] { return a.car.RecvForGame(&d, &from); }) && from == kB && d == (Bytes{0xC3, 0x3C}));
    CHECK(decoy.Drain(wire::kKindDirect, 40, [](const Bytes& x) { return DChan(x, 0); }) == 0);
    // Repeated SetRoom with the same MEMBERS endpoint for B (player 99 joins) keeps kDirect and the learned port.
    a.car.SetRoom(RoomEp(tok, {{kMe, a.Ep()}, {kB, decoy.u.Ep()}, {99, other.u.Ep()}}));
    both(t0 + 600);
    CHECK(a.car.counters().fall_backs == 0 && a.car.counters().switches == 1);
    CHECK(a.car.SendFromGame(kB, Bytes{0x77}));
    CHECK(W([&] { return b.car.RecvForGame(&d, &from); }) && from == kMe && d == (Bytes{0x77}));
    CHECK(decoy.Drain(wire::kKindDirect, 40, [](const Bytes& x) { return DChan(x, 0); }) == 0);
    // A genuinely new MEMBERS endpoint for B still falls back to kRelay.
    a.car.SetRoom(RoomEp(tok, {{kMe, a.Ep()}, {kB, moved.u.Ep()}}));
    a.Set(t0 + 650);
    CHECK(W([&] { return Count(&la, "carrier: path 8194 relay (new endpoint)") == 1; }));
    CHECK(a.car.counters().fall_backs == 1);
    CHECK(a.car.SendFromGame(kB, Bytes{0x88}));
    CHECK(a.fake.Take(wire::kKindRelay, [](const Bytes& x) {
      auto m = wire::DecodeRelay(x);
      return m && m->chan == 0 && m->to == kB && m->payload == Bytes{0x88};
    }).has_value());
    a.car.Stop();
    b.car.Stop();
    // Privacy check: no address or peer/decoy/server port ever appears in la.
    const std::regex dotted(R"((^|[^0-9])[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}([^0-9]|$))");
    const std::vector<uint16_t> forbidden = {b_port, decoy.u.port, other.u.port, moved.u.port, a.fake.u.port};
    for (const auto& l : la.All()) {
      CHECK(!std::regex_search(l, dotted));
      for (uint16_t p : forbidden) CHECK(!std::regex_search(l, std::regex("(^|[^0-9])" + std::to_string(p) + "([^0-9]|$)")));
    }
    (void)a_port;
  }
  {
    // Non-probes and bad-payload probes on kRelay, and probes from another port while kDirect, are dropped.
    Rig r;
    Fake peer, rogue;
    CHECK(peer.u.Open() && rogue.u.Open() && r.Up(true, false));
    const wire::Token tok = Tok(0xA8);
    const uint32_t t0 = 1900000;
    r.Set(t0);
    r.car.SetRoom(RoomEp(tok, {{kMe, r.Ep()}, {2, peer.u.Ep()}}));
    const auto expect_drop_source = [&](const Bytes& pkt) {
      const uint32_t before = r.car.counters().direct_drop_source;
      rogue.u.Send(r.car.port(), pkt);
      CHECK(W([&] { return r.car.counters().direct_drop_source == before + 1; }));
    };
    expect_drop_source(DirectB(tok, 2, kMe, 0, {1, 2}));            // kChanGame from other port
    expect_drop_source(DirectB(tok, 2, kMe, 2, Bytes(8, 0x01)));    // kChanAnswer from other port
    expect_drop_source(DirectB(tok, 2, kMe, 1, Bytes(7, 0x01)));    // malformed kChanProbe (7 bytes)
    // Bring peer to kDirect; a valid 8-byte kChanProbe from rogue must NOT hijack the direct endpoint.
    CHECK(ToDirect(r, peer, tok, 2, t0));
    expect_drop_source(DirectB(tok, 2, kMe, 1, Bytes(8, 0x02)));
    CHECK(rogue.Drain(wire::kKindDirect, 40, [](const Bytes& x) { return DChan(x, 2); }) == 0);
    CHECK(r.car.counters().fall_backs == 0 && r.car.counters().switches == 1);
    CHECK(r.car.SendFromGame(2, Bytes{0x99}));
    CHECK(peer.Take(wire::kKindDirect, [](const Bytes& x) { return DChan(x, 0); }).has_value());
    r.car.Stop();
  }
  {
    // A valid direct probe on kRelay from a different IP than server_ep.ip is dropped as direct_drop_source and logs
    // "path <n> direct probe from different ip" once (privacy: no IP or port in the log).
    Lines lr;
    Rig r;
    Fake rogue;
    CHECK(rogue.u.Open() && r.Up(true, false, &lr, kMe));
    const wire::Token tok = Tok(0xA9);
    const uint32_t t0 = 1950000;
    r.Set(t0);
    const Endpoint other_ip{{127, 0, 0, 2}, rogue.u.port};
    r.car.SetRoom(RoomEp(tok, {{kMe, r.Ep()}, {2, other_ip}}));
    const Bytes probe = DirectB(tok, 2, kMe, 1, Bytes(8, 0x05));
    rogue.u.Send(r.car.port(), probe);
    rogue.u.Send(r.car.port(), probe);
    CHECK(W([&] { return r.car.counters().direct_drop_source == 2; }));
    CHECK(W([&] { return Count(&lr, "carrier: path 2 direct probe from different ip") == 1; }));
    CHECK(rogue.Drain(wire::kKindDirect, 40, [](const Bytes& x) { return DChan(x, 2); }) == 0);
    const std::regex dotted(R"((^|[^0-9])[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}([^0-9]|$))");
    for (const auto& l : lr.All()) CHECK(!std::regex_search(l, dotted));
    r.car.Stop();
  }
}

// ---------------------------------------------------------------------------------------------------------------
// The log names no address and no port (item 7, design rule): a dot-separated address and the fake's ports never
// appear in any carrier line of the whole run. The needles are first shown to match a line that has them (T4.2).
void LogHasNoAddress(const std::vector<uint16_t>& ports) {
  const std::regex dotted(R"((^|[^0-9])[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}([^0-9]|$))");
  CHECK(std::regex_search(std::string("x 127.0.0.1:5 y"), dotted));
  CHECK(std::regex_search(std::string("198.51.100.7"), dotted));
  std::vector<std::regex> port_res;
  for (uint16_t p : ports) port_res.emplace_back("(^|[^0-9])" + std::to_string(p) + "([^0-9]|$)");
  const std::regex probe_re("(^|[^0-9])54321([^0-9]|$)");
  CHECK(std::regex_search(std::string("port 54321."), probe_re) &&
        !std::regex_search(std::string("port 543210"), probe_re));
  const auto lines = g_log.All();
  bool registered = false;
  int addr = 0, port = 0;
  for (const auto& l : lines) {
    if (l.find("registered with the server") != std::string::npos) registered = true;
    if (std::regex_search(l, dotted)) {
      ++addr;
      std::printf("  address in a log line: %s\n", l.c_str());
    }
    for (size_t i = 0; i < port_res.size(); ++i)
      if (std::regex_search(l, port_res[i])) {
        ++port;
        std::printf("  port %u in a log line: %s\n", unsigned(ports[i]), l.c_str());
      }
  }
  std::printf("  log: %zu lines\n", lines.size());
  CHECK(registered && lines.size() > 10);
  CHECK(addr == 0);
  CHECK(port == 0);
}

void MemberAndServerSilenceMs() {
  Rig r;
  const uint32_t t0 = 2000000;
  r.clock = t0;
  CHECK(r.Up(true));
  // Before any server response, ServerSilenceMs is nullopt.
  CHECK(!r.car.ServerSilenceMs().has_value());
  CHECK(r.Hello());
  const wire::Token tok = Tok(0xAB);
  // After HELLO_OK at t0, server silence is 0 and rises with clock.
  CHECK(r.car.ServerSilenceMs().has_value() && *r.car.ServerSilenceMs() == 0);
  // Trigger a fresh PONG at t0 + 1000.
  r.fake.Drain(wire::kKindPing);
  r.Set(t0 + 1000);
  const auto ping = r.fake.Take(wire::kKindPing);
  const auto pm = ping ? wire::DecodeUdpPing(*ping) : std::nullopt;
  CHECK(pm.has_value());
  if (pm) r.To(wire::Encode(wire::UdpPong{pm->t_ms}));
  CHECK(W([&] { return r.car.counters().pongs >= 1; }));
  CHECK(r.car.ServerSilenceMs().has_value() && *r.car.ServerSilenceMs() == 0);
  r.Set(t0 + 4500);
  CHECK(r.car.ServerSilenceMs().has_value() && *r.car.ServerSilenceMs() == 3500);

  // Member 2 introduced: never heard from yet -> nullopt (prevents evicting fresh joiners).
  r.car.SetRoom(Room(tok, {kMe, 2}));
  CHECK(!r.car.MemberSilenceMs(2).has_value());

  // Authenticated RELAY game packet from member 2 stamps last_rx_ms = t0 + 4500.
  r.To(RelayB(tok, 2, kMe, 0, {1, 2, 3}));
  CHECK(W([&] { return r.car.counters().delivered == 1; }));
  CHECK(r.car.MemberSilenceMs(2).has_value() && *r.car.MemberSilenceMs(2) == 0);

  // Advance 6200 ms with no further traffic from 2 -> MemberSilenceMs(2) == 6200.
  r.Set(t0 + 10700);
  CHECK(r.car.MemberSilenceMs(2).has_value() && *r.car.MemberSilenceMs(2) == 6200);

  // Authenticated RELAY probe from member 2 resets silence to 0.
  r.To(RelayB(tok, 2, kMe, 1, Bytes(8, 0x07)));
  CHECK(W([&] { return r.car.counters().probe_answers_sent >= 1; }));
  CHECK(r.car.MemberSilenceMs(2).has_value() && *r.car.MemberSilenceMs(2) == 0);

  // ClearRoom clears member silence.
  r.car.ClearRoom();
  CHECK(!r.car.MemberSilenceMs(2).has_value());
  r.car.Stop();
}

// ---------------------------------------------------------------------------------------------------------------
// Pre-join hole-punch probing (Task 6).
void PreJoinProbeGroup() {
  // 1. Creator responder: server-relayed KindPreProbe echoes KindPrePong to server AND sends up to 2 direct hole-punch
  //    KindPrePong packets per probe_token to peer_ip:peer_port without touching members_ or inbound game ring.
  {
    Lines* log = OwnLog();
    Rig creator;
    Fake peer;
    CHECK(peer.u.Open() && creator.Up(true, false, log, kB));
    const wire::Token tok = Tok(0xE1);
    creator.Set(100000);

    // Wrong `to` is ignored.
    wire::PreProbe wrong_to{tok, kMe, 9999u, 1u, 100000u, {127, 0, 0, 1}, peer.u.port};
    creator.To(wire::Encode(wrong_to));
    Quiet(40);
    CHECK(creator.fake.Drain(wire::kKindPrePong, 20) == 0);
    CHECK(peer.Drain(wire::kKindPrePong, 20) == 0);

    // Relayed probes 0, 1, 2 with same token: server gets all 3 echoes, peer gets at most 2 direct hole punches.
    for (uint32_t id = 0; id < 3; ++id) {
      wire::PreProbe pp{tok, kMe, kB, id, 100000u + id, {127, 0, 0, 1}, peer.u.port};
      creator.To(wire::Encode(pp));
      auto srv_pong = creator.fake.Take(wire::kKindPrePong, [id](const Bytes& b) {
        auto m = wire::DecodePrePong(b);
        return m && m->id == id;
      });
      auto dm = srv_pong ? wire::DecodePrePong(*srv_pong) : std::nullopt;
      CHECK(dm && dm->probe_token == tok && dm->from == kB && dm->to == kMe && dm->t_ms == 100000u + id);
    }
    peer.Pump(60);
    size_t direct_punches = 0, as_answers = 0;
    for (const auto& b : peer.got) {
      auto m = wire::DecodePrePong(b);
      if (m && m->probe_token == tok && m->from == kB && m->to == kMe) {
        ++direct_punches;
        if (m->id < 5) ++as_answers;  // the planner's probes are 0..4
      }
    }
    CHECK(direct_punches == 2);
    // A punch opens the NAT and answers nothing: with a probe's own id the joiner took it as that probe's direct answer
    // and measured the way out over the server plus the way back direct (145 ms shown for a true 20).
    CHECK(as_answers == 0);

    // Direct KindPreProbe from peer echoes back to peer only (not server).
    wire::PreProbe direct_req{tok, kMe, kB, 42u, 100050u, {}, 0};
    peer.u.Send(creator.car.port(), wire::Encode(direct_req));
    auto direct_pong = peer.Take(wire::kKindPrePong, [](const Bytes& b) {
      auto m = wire::DecodePrePong(b);
      return m && m->id == 42u;
    });
    CHECK(direct_pong.has_value());
    CHECK(creator.fake.Drain(wire::kKindPrePong, 40) == 0);

    // Must not touch inbound game ring or held datagrams.
    Bytes d;
    uint32_t from = 0;
    CHECK(!creator.car.RecvForGame(&d, &from));
    CHECK(creator.car.counters().delivered == 0 && creator.car.counters().held == 0);
    CHECK(creator.car.counters().pre_probes_answered == 4);

    const uint16_t peer_port = peer.u.port;
    const uint16_t fake_port = creator.fake.u.port;
    creator.car.Stop();
    g_log_checks.push_back({log, {54321, fake_port, peer_port}, "pre-join creator"});
  }

  // 2. Joiner: BeginPreJoinProbe completes early on 3 direct replies with direct lower-middle median;
  //    duplicate direct replies for the same probe_id do not inflate direct_count; CancelPreJoinProbe resets.
  {
    Lines* log = OwnLog();
    Rig joiner;
    Fake host;
    CHECK(host.u.Open() && joiner.Up(true, false, log, kMe));
    const wire::Token tok = Tok(0xE2);
    const uint32_t t0 = 200000;
    joiner.Set(t0);
    joiner.car.BeginPreJoinProbe(kB, host.u.Ep(), tok);

    // Probe 0 leaves to server (peer_ip=0, peer_port=0) and directly to host.
    auto sp0 = joiner.fake.Take(wire::kKindPreProbe);
    auto hp0 = host.Take(wire::kKindPreProbe);
    auto sp0m = sp0 ? wire::DecodePreProbe(*sp0) : std::nullopt;
    auto hp0m = hp0 ? wire::DecodePreProbe(*hp0) : std::nullopt;
    CHECK(sp0m && sp0m->probe_token == tok && sp0m->from == kMe && sp0m->to == kB && sp0m->id == 0 &&
          sp0m->peer_ip == (std::array<uint8_t, 4>{0, 0, 0, 0}) && sp0m->peer_port == 0);
    CHECK(hp0m && hp0m->probe_token == tok && hp0m->from == kMe && hp0m->to == kB && hp0m->id == 0);

    // Direct reply 0 at +25 ms, plus duplicate direct reply 0 and relay reply 0.
    joiner.Set(t0 + 25);
    host.u.Send(joiner.car.port(), wire::Encode(wire::PrePong{tok, kB, kMe, 0u, t0}));
    host.u.Send(joiner.car.port(), wire::Encode(wire::PrePong{tok, kB, kMe, 0u, t0}));
    joiner.To(wire::Encode(wire::PrePong{tok, kB, kMe, 0u, t0}));
    Quiet(30);
    CHECK(!joiner.car.PollPreJoinProbe(tok).done);

    // Probe 1 at +120 ms, direct reply at +30 ms.
    joiner.Set(t0 + 120);
    CHECK(host.Take(wire::kKindPreProbe, [](const Bytes& b) {
      auto m = wire::DecodePreProbe(b);
      return m && m->id == 1u;
    }).has_value());
    joiner.Set(t0 + 150);
    host.u.Send(joiner.car.port(), wire::Encode(wire::PrePong{tok, kB, kMe, 1u, t0 + 120}));
    Quiet(30);
    CHECK(!joiner.car.PollPreJoinProbe(tok).done);

    // Probe 2 at +240 ms, direct reply at +10 ms -> 3 direct replies {10, 25, 30}, median 25.
    joiner.Set(t0 + 240);
    CHECK(host.Take(wire::kKindPreProbe, [](const Bytes& b) {
      auto m = wire::DecodePreProbe(b);
      return m && m->id == 2u;
    }).has_value());
    joiner.Set(t0 + 250);
    host.u.Send(joiner.car.port(), wire::Encode(wire::PrePong{tok, kB, kMe, 2u, t0 + 240}));
    PreJoinProbeResult res;
    CHECK(W([&] {
      res = joiner.car.PollPreJoinProbe(tok);
      return res.done;
    }));
    CHECK(res.path == PreJoinProbePlanner::kPathDirect && res.rtt_ms == 25u);
    Bytes d;
    uint32_t from = 0;
    CHECK(!joiner.car.RecvForGame(&d, &from));

    // Cancel resets state cleanly (polling a cancelled/unknown token fails fast) and suppresses further probes.
    joiner.Set(t0 + 2000);
    joiner.car.BeginPreJoinProbe(kB, host.u.Ep(), Tok(0xE3));
    CHECK(host.Take(wire::kKindPreProbe, [](const Bytes& b) {
      auto m = wire::DecodePreProbe(b);
      return m && m->probe_token == Tok(0xE3) && m->id == 0u;
    }).has_value());
    joiner.car.CancelPreJoinProbe(Tok(0xE3));
    const auto cancelled = joiner.car.PollPreJoinProbe(Tok(0xE3));
    CHECK(cancelled.done && cancelled.rtt_ms == PreJoinProbePlanner::kInvalidRttMs &&
          cancelled.path == PreJoinProbePlanner::kPathNone);
    joiner.Set(t0 + 2500);
    CHECK(host.Drain(wire::kKindPreProbe, 40, [](const Bytes& b) {
      auto m = wire::DecodePreProbe(b);
      return m && m->probe_token == Tok(0xE3);
    }) == 0);

    // Hard timeout (1000 ms) with no replies -> {true, 0xFFFF, 0}.
    joiner.Set(t0 + 4000);
    joiner.car.BeginPreJoinProbe(kB, host.u.Ep(), Tok(0xE4));
    joiner.Set(t0 + 5000);
    CHECK(W([&] {
      res = joiner.car.PollPreJoinProbe(Tok(0xE4));
      return res.done;
    }));
    CHECK(res.rtt_ms == PreJoinProbePlanner::kInvalidRttMs && res.path == PreJoinProbePlanner::kPathNone);

    const uint16_t host_port = host.u.port;
    const uint16_t fake_port = joiner.fake.u.port;
    joiner.car.Stop();
    g_log_checks.push_back({log, {54321, fake_port, host_port}, "pre-join joiner"});
  }

  // 3. Creator rate limit caps pre-probe replies at 30/s across a 1 s window.
  {
    Rig creator;
    CHECK(creator.Up(true, false, nullptr, kB));
    const wire::Token tok = Tok(0xE5);
    creator.Set(300000);
    for (uint32_t i = 0; i < 40; ++i) {
      wire::PreProbe pp{tok, kMe, kB, i, 300000u, {}, 0};
      creator.To(wire::Encode(pp));
    }
    CHECK(W([&] {
      const auto c = creator.car.counters();
      return c.pre_probes_answered + c.pre_probes_dropped == 40;
    }));
    CHECK(creator.car.counters().pre_probes_answered == 30);
    CHECK(creator.car.counters().pre_probes_dropped == 10);
    CHECK(creator.fake.Drain(wire::kKindPrePong, 60) == 30);

    // After 1 s window expires, replies resume.
    creator.Set(301000);
    creator.To(wire::Encode(wire::PreProbe{tok, kMe, kB, 99u, 301000u, {}, 0}));
    CHECK(W([&] { return creator.car.counters().pre_probes_answered == 31; }));
    creator.car.Stop();
  }

  // 3b. Junk direct probes cannot starve the joiners: 60 with tokens nobody was granted, then a probe the server relayed
  //     and that joiner's direct one, all within the same second, are both answered. Each kind has its own cap of 30.
  //     Wrong versions: one shared cap; the direct probes of a relayed token under the strangers' cap.
  {
    Rig creator;
    Fake stranger, peer;
    CHECK(stranger.u.Open() && peer.u.Open() && creator.Up(true, false, nullptr, kB));
    creator.Set(310000);
    for (uint32_t i = 0; i < 60; ++i) {
      wire::Token junk = Tok(uint8_t(i + 1));
      junk[0] = 0x77;
      stranger.u.Send(creator.car.port(), wire::Encode(wire::PreProbe{junk, kMe, kB, i, 310000u, {}, 0}));
    }
    CHECK(W([&] {
      const auto c = creator.car.counters();
      return c.pre_probes_answered + c.pre_probes_dropped == 60;
    }));
    CHECK(creator.car.counters().pre_probes_answered == 30 && stranger.Drain(wire::kKindPrePong, 60) == 30);
    const wire::Token tok = Tok(0xE9);
    creator.To(wire::Encode(wire::PreProbe{tok, kMe, kB, 0u, 310000u, {127, 0, 0, 1}, peer.u.port}));
    CHECK(creator.fake.Take(wire::kKindPrePong).has_value());
    peer.u.Send(creator.car.port(), wire::Encode(wire::PreProbe{tok, kMe, kB, 1u, 310000u, {}, 0}));
    CHECK(peer.Take(wire::kKindPrePong, [](const Bytes& b) {
      auto m = wire::DecodePrePong(b);
      return m && m->id == 1u;
    }).has_value());
    // a granted joiner's direct probes have a cap too
    for (uint32_t i = 0; i < 40; ++i)
      peer.u.Send(creator.car.port(), wire::Encode(wire::PreProbe{tok, kMe, kB, 100u + i, 310000u, {}, 0}));
    CHECK(W([&] {
      const auto c = creator.car.counters();
      return c.pre_probes_answered + c.pre_probes_dropped == 102;
    }));
    CHECK(creator.car.counters().pre_probes_answered == 30 + 1 + 30);
    creator.car.Stop();
  }

  // 3c. The creator's NAT gives us another port than the server saw (symmetric NAT): its punch arrives from the same IP and
  //     another port with our token, and from then on our direct probes go there and its answers count. Another IP never
  //     counts. Wrong versions: only the granted endpoint accepted (relay ping measured); any IP accepted.
  {
    Rig joiner;
    Fake granted, real;
    CHECK(granted.u.Open() && real.u.Open() && joiner.Up(true, false, nullptr, kMe));
    const wire::Token tok = Tok(0xEC);
    const uint32_t t0 = 320000;
    const auto probe = [&](Fake& at, uint32_t id) {
      return at.Take(wire::kKindPreProbe, [&](const Bytes& b) {
        auto m = wire::DecodePreProbe(b);
        return m && m->probe_token == tok && m->id == id;
      }).has_value();
    };
    joiner.Set(t0);
    joiner.car.BeginPreJoinProbe(kB, granted.u.Ep(), tok);
    CHECK(probe(granted, 0));
    joiner.Set(t0 + 60);
    real.u.Send(joiner.car.port(), wire::Encode(wire::PrePong{tok, kB, kMe, 0xFFFFFFFFu, t0}));  // the punch
    Quiet(30);
    CHECK(!joiner.car.PollPreJoinProbe(tok).done);
    const uint32_t rtt[3] = {20, 24, 28};
    for (uint32_t id = 1; id <= 3; ++id) {
      joiner.Set(t0 + 120 * id);
      CHECK(probe(real, id));
      joiner.Set(t0 + 120 * id + rtt[id - 1]);
      real.u.Send(joiner.car.port(), wire::Encode(wire::PrePong{tok, kB, kMe, id, t0}));
      Quiet(30);
    }
    const PreJoinProbeResult res = joiner.car.PollPreJoinProbe(tok);
    CHECK(res.done && res.path == PreJoinProbePlanner::kPathDirect && res.rtt_ms == 24u);
    // the granted IP is another machine: this one's answers do not count, whatever token they carry
    const wire::Token other = Tok(0xED);
    joiner.Set(t0 + 2000);
    joiner.car.BeginPreJoinProbe(kB, doa4::np::rules::Endpoint{{127, 0, 0, 2}, real.u.port}, other);
    for (uint32_t id = 0; id < 5; ++id) {
      joiner.Set(t0 + 2000 + 120 * id);
      real.u.Send(joiner.car.port(), wire::Encode(wire::PrePong{other, kB, kMe, id, t0}));
      Quiet(15);
    }
    joiner.Set(t0 + 3000);
    PreJoinProbeResult none;
    CHECK(W([&] {
      none = joiner.car.PollPreJoinProbe(other);
      return none.done;
    }));
    CHECK(none.path == PreJoinProbePlanner::kPathNone);
    joiner.car.Stop();
  }

  // 4. Review fix coverage: relay fallback when direct blocked, zero/unusable host_ep, invalid KindPreProbe drops,
  //    spoofed KindPrePong rejection, and two concurrent keyed pre-join probes completing independently.
  {
    Rig joiner;
    Fake host, impostor;
    CHECK(host.u.Open() && impostor.u.Open() && joiner.Up(true, false, nullptr, kMe));
    const uint32_t t0 = 400000;
    joiner.Set(t0);

    // (a) kPathRelay fallback when direct replies never arrive (only relay replies arrive).
    const wire::Token tok_relay = Tok(0xE6);
    joiner.car.BeginPreJoinProbe(kB, host.u.Ep(), tok_relay);
    CHECK(joiner.fake.Take(wire::kKindPreProbe, [&](const Bytes& b) {
      auto m = wire::DecodePreProbe(b);
      return m && m->probe_token == tok_relay && m->id == 0u;
    }).has_value());
    joiner.Set(t0 + 40);
    joiner.To(wire::Encode(wire::PrePong{tok_relay, kB, kMe, 0u, t0}));
    // (d) Spoofed KindPrePong: wrong token, wrong from, wrong to -> all ignored (another machine's IP: 3c).
    joiner.To(wire::Encode(wire::PrePong{Tok(0xEE), kB, kMe, 0u, t0}));
    joiner.To(wire::Encode(wire::PrePong{tok_relay, 0x9999u, kMe, 0u, t0}));
    joiner.To(wire::Encode(wire::PrePong{tok_relay, kB, 0x9999u, 0u, t0}));
    Quiet(30);
    joiner.Set(t0 + 120);
    CHECK(joiner.fake.Take(wire::kKindPreProbe, [&](const Bytes& b) {
      auto m = wire::DecodePreProbe(b);
      return m && m->probe_token == tok_relay && m->id == 1u;
    }).has_value());
    joiner.Set(t0 + 170);
    joiner.To(wire::Encode(wire::PrePong{tok_relay, kB, kMe, 1u, t0 + 120}));
    Quiet(30);
    joiner.Set(t0 + 240);
    CHECK(joiner.fake.Take(wire::kKindPreProbe, [&](const Bytes& b) {
      auto m = wire::DecodePreProbe(b);
      return m && m->probe_token == tok_relay && m->id == 2u;
    }).has_value());
    joiner.Set(t0 + 270);
    joiner.To(wire::Encode(wire::PrePong{tok_relay, kB, kMe, 2u, t0 + 240}));
    Quiet(30);
    // Wait until hard deadline (1000 ms) so planner falls back to kPathRelay with median {30, 40, 50} = 40.
    joiner.Set(t0 + 1000);
    PreJoinProbeResult r_relay;
    CHECK(W([&] {
      r_relay = joiner.car.PollPreJoinProbe(tok_relay);
      return r_relay.done;
    }));
    CHECK(r_relay.path == PreJoinProbePlanner::kPathRelay && r_relay.rtt_ms == 40u);
    joiner.car.CancelPreJoinProbe(tok_relay);

    // (b) Unusable / zero host_ep sends relay-only (no direct packet to host).
    const wire::Token tok_zero = Tok(0xE7);
    joiner.Set(t0 + 2000);
    joiner.car.BeginPreJoinProbe(kB, doa4::np::rules::Endpoint{}, tok_zero);
    CHECK(joiner.fake.Take(wire::kKindPreProbe, [&](const Bytes& b) {
      auto m = wire::DecodePreProbe(b);
      return m && m->probe_token == tok_zero && m->id == 0u;
    }).has_value());
    CHECK(host.Drain(wire::kKindPreProbe, 30, [&](const Bytes& b) {
      auto m = wire::DecodePreProbe(b);
      return m && m->probe_token == tok_zero;
    }) == 0);
    joiner.car.CancelPreJoinProbe(tok_zero);

    // (c) Invalid KindPreProbe datagrams (from == 0, from == self, zero token) are dropped.
    const uint32_t before_drop = joiner.car.counters().pre_probes_dropped;
    joiner.To(wire::Encode(wire::PreProbe{Tok(0xE8), 0u, kMe, 0u, t0, {}, 0}));
    joiner.To(wire::Encode(wire::PreProbe{Tok(0xE8), kMe, kMe, 1u, t0, {}, 0}));
    joiner.To(wire::Encode(wire::PreProbe{wire::Token{}, kB, kMe, 2u, t0, {}, 0}));
    CHECK(W([&] { return joiner.car.counters().pre_probes_dropped == before_drop + 3; }));
    CHECK(joiner.fake.Drain(wire::kKindPrePong, 20) == 0);

    // (e) Two concurrent pre-join probes with distinct tokens complete independently; cancelling one leaves the other.
    const wire::Token tok_a = Tok(0xEA);
    const wire::Token tok_b = Tok(0xEB);
    constexpr uint32_t kHost2 = kB + 1u;
    const uint32_t tc = t0 + 4000;
    joiner.Set(tc);
    joiner.car.BeginPreJoinProbe(kB, host.u.Ep(), tok_a);
    joiner.car.BeginPreJoinProbe(kHost2, impostor.u.Ep(), tok_b);
    CHECK(host.Take(wire::kKindPreProbe, [&](const Bytes& b) {
      auto m = wire::DecodePreProbe(b);
      return m && m->probe_token == tok_a && m->id == 0u;
    }).has_value());
    CHECK(impostor.Take(wire::kKindPreProbe, [&](const Bytes& b) {
      auto m = wire::DecodePreProbe(b);
      return m && m->probe_token == tok_b && m->id == 0u;
    }).has_value());
    // Cancel tok_a is NOT done yet; completing tok_b with {10, 20, 30} must not be disrupted by cancelling tok_a.
    joiner.Set(tc + 10);
    impostor.u.Send(joiner.car.port(), wire::Encode(wire::PrePong{tok_b, kHost2, kMe, 0u, tc}));
    Quiet(30);
    joiner.car.CancelPreJoinProbe(tok_a);
    CHECK(!joiner.car.PollPreJoinProbe(tok_b).done);
    joiner.Set(tc + 120);
    CHECK(impostor.Take(wire::kKindPreProbe, [&](const Bytes& b) {
      auto m = wire::DecodePreProbe(b);
      return m && m->probe_token == tok_b && m->id == 1u;
    }).has_value());
    joiner.Set(tc + 140);
    impostor.u.Send(joiner.car.port(), wire::Encode(wire::PrePong{tok_b, kHost2, kMe, 1u, tc + 120}));
    Quiet(30);
    joiner.Set(tc + 240);
    CHECK(impostor.Take(wire::kKindPreProbe, [&](const Bytes& b) {
      auto m = wire::DecodePreProbe(b);
      return m && m->probe_token == tok_b && m->id == 2u;
    }).has_value());
    joiner.Set(tc + 270);
    impostor.u.Send(joiner.car.port(), wire::Encode(wire::PrePong{tok_b, kHost2, kMe, 2u, tc + 240}));
    PreJoinProbeResult r_b;
    CHECK(W([&] {
      r_b = joiner.car.PollPreJoinProbe(tok_b);
      return r_b.done;
    }));
    CHECK(r_b.path == PreJoinProbePlanner::kPathDirect && r_b.rtt_ms == 20u);

    // Table bound (4 entries): starting a 5th probe evicts the oldest completed entry (tok_b) and keeps newer actives.
    const wire::Token tok_1 = Tok(0xF1), tok_2 = Tok(0xF2), tok_3 = Tok(0xF3), tok_4 = Tok(0xF4);
    joiner.Set(tc + 1000);
    joiner.car.BeginPreJoinProbe(kB, host.u.Ep(), tok_1);
    joiner.car.BeginPreJoinProbe(kB, host.u.Ep(), tok_2);
    joiner.car.BeginPreJoinProbe(kB, host.u.Ep(), tok_3);
    joiner.car.BeginPreJoinProbe(kB, host.u.Ep(), tok_4);
    const auto evicted = joiner.car.PollPreJoinProbe(tok_b);
    CHECK(evicted.done && evicted.rtt_ms == PreJoinProbePlanner::kInvalidRttMs &&
          evicted.path == PreJoinProbePlanner::kPathNone);
    CHECK(!joiner.car.PollPreJoinProbe(tok_1).done);
    CHECK(!joiner.car.PollPreJoinProbe(tok_4).done);

    // Non-existent token returns {true, 0xFFFF, 0}.
    const auto missing = joiner.car.PollPreJoinProbe(Tok(0xF9));
    CHECK(missing.done && missing.rtt_ms == PreJoinProbePlanner::kInvalidRttMs &&
          missing.path == PreJoinProbePlanner::kPathNone);
    joiner.car.Stop();
  }
}

}  // namespace

int main() {
  WSADATA w;
  WSAStartup(MAKEWORD(2, 2), &w);
  const auto t0 = Clock::now();
  TransportGroup();
  MacVectors();
  HelloAndPing();
  CookieResend();
  SendAndReceiveRule();
  InboundRing();
  Probes();
  Held();
  RoomKept();
  Locks();
  StartAndPorts();
  // Phase 6, Task 24b: the direct path
  DirectSend();
  DirectDrops();
  TwoCarriers();
  Blocked();
  Unsolicited();
  PingPerPath();
  FallBackForgetsProbes();  // Task 26 A1
  Caps();
  RepeatedMembers();
  DirectLocks();
  CapRotation();
  DirectLogs();
  // Match-wait plan Task 4 (after DirectLogs: it counts the own logs pushed before it)
  InputSendCarriesLastFourRepeats();
  ControlDatagramSentAlone();
  RepeatsZeroSendsPlain();
  LostPrimaryFilledByRepeat();
  RepeatNotDeliveredTwice();
  PrimaryDeliveredEvenIfSeen();
  HostileBundleDeliversNothing();
  ForgedInputSenderIsDropped();
  BundleAppliesOnDirectAndRelay();
  HistoryClearedOnNewMatch();
  InputArrivedAndWaitInputWake();
  RingFullNotesNothing();
  SameTokenSetRoomKeepsTable();
  NewTokenSetRoomClearsTable();
  SimStringReachesTransport();
  BundleNeverReachesTheGame();
  RepeatsLeaveRoomForPrimary();
  WireCountersCountDatagramsNotPieces();
  RefusedBundleCountsInDroppedTotal();
  HistoryIsPerDestination();
  PlainNonInputUntouched();
  WaitInputStaleEventDoesNotEndEarly();
  LastInputSeqRisesPerSender();
  InputArrivedNeedsMatchIdAndSender();
  ClearRoomClearsTableAndHistory();
  StopClearsTableAndHistory();
  WaitInputOffWhenNotRunning();
  RepeatsZeroThenFourStartsFresh();
  SendRingFullStillFillsHistory();
  SetRoomNewTokenClearsHistory();
  BundleRefusedLogOncePerSecond();
  TwoSendersTwoMembers();
  // review fix round 1
  MixedSendersEveryPrimaryDelivered();
  SenderSwitchEveryPrimaryDelivered();
  RepeatsCalledWithoutCarrierLock();
  DirectSendIsBundled();
  WaitInputDoesNotSpin();
  WaitInputShortWaitIsShort();
  // Task 8a
  RecvInputSkipsOthers();
  RecvInputEmpty();
  RecvInputKeepsTable();
  HistoryKeepsNewestAfterResend();
  MemberAndServerSilenceMs();
  SpectatorStaggeredResend();
  SymmetricNatPeerPortLearned();
  {  // Room 0x15 keepalive staggered resends (+150ms, +350ms) and MemberGameSilenceMs (kChanGame only)
    Rig r;
    std::atomic<int> k{4};
    r.repeats = [&k] { return k.load(); };
    const wire::Token tok = Tok(0xB9);
    CHECK(MwUp(r, tok, {kMe, kMwFrom}));

    // Build exact 21-byte retail type-5 keepalive (0x15 bytes).
    Bytes ka(21, 0);
    ka[0] = 0x00;
    ka[1] = 0x13;
    ka[2] = 0x05;
    ka[14] = 0x09;
    ka[20] = 0x54;

    // Primary leaves immediately; first resend at +150ms, second at +350ms.
    CHECK(SendWire(r, kMwFrom, ka) == ka);
    const uint32_t t0 = r.clock.load();
    r.Set(t0 + 140);
    Quiet();
    CHECK(!TakeRelayTo(r, kMwFrom).has_value());
    CHECK(r.car.counters().keepalive_resends == 0);

    r.Set(t0 + 150);
    std::optional<Bytes> ka1;
    CHECK(W([&] {
      ka1 = TakeRelayTo(r, kMwFrom);
      return ka1.has_value();
    }));
    const auto d1 = wire::DecodeRelay(*ka1);
    CHECK(d1 && d1->payload == ka);
    CHECK(r.car.counters().keepalive_resends == 1);

    r.Set(t0 + 340);
    Quiet();
    CHECK(!TakeRelayTo(r, kMwFrom).has_value());
    r.Set(t0 + 350);
    std::optional<Bytes> ka2;
    CHECK(W([&] {
      ka2 = TakeRelayTo(r, kMwFrom);
      return ka2.has_value();
    }));
    const auto d2 = wire::DecodeRelay(*ka2);
    CHECK(d2 && d2->payload == ka);
    CHECK(r.car.counters().keepalive_resends == 2);

    // k == 0 disables staggered keepalive resends.
    k.store(0);
    CHECK(SendWire(r, kMwFrom, ka) == ka);
    r.Set(r.clock.load() + 500);
    Quiet();
    CHECK(!TakeRelayTo(r, kMwFrom).has_value());
    CHECK(r.car.counters().keepalive_resends == 2);

    // MemberGameSilenceMs tracks kChanGame traffic ONLY (not I/O-thread probes).
    CHECK(!r.car.MemberGameSilenceMs(kMwFrom).has_value());
    // Send a chan-1 probe from kMwFrom: MemberSilenceMs updates, MemberGameSilenceMs stays nullopt!
    const Bytes probe_body = {1, 0, 0, 0, 0, 0, 0, 0};
    r.To(RelayB(tok, kMwFrom, kMe, Carrier::kChanProbe, probe_body));
    CHECK(W([&] { return r.car.MemberSilenceMs(kMwFrom).has_value(); }));
    CHECK(!r.car.MemberGameSilenceMs(kMwFrom).has_value());

    // Send a chan-0 0xFFB3 RB_CAP packet from kMwFrom: MemberGameSilenceMs resets to 0!
    const Bytes cap_pkt = {0xFFu, 0xB3u, 0x52u, 1u, 8u, 0u, 0u, 0u};
    r.To(RelayB(tok, kMwFrom, kMe, Carrier::kChanGame, cap_pkt));
    CHECK(W([&] { return r.car.MemberGameSilenceMs(kMwFrom).has_value(); }));
    CHECK(*r.car.MemberGameSilenceMs(kMwFrom) == 0u);

    // Advance 5000ms and send another chan-1 probe: MemberSilenceMs resets to 0, MemberGameSilenceMs stays 5000ms!
    r.Set(r.clock.load() + 5000);
    r.To(RelayB(tok, kMwFrom, kMe, Carrier::kChanProbe, probe_body));
    CHECK(W([&] { return r.car.MemberSilenceMs(kMwFrom) && *r.car.MemberSilenceMs(kMwFrom) == 0u; }));
    CHECK(r.car.MemberGameSilenceMs(kMwFrom) && *r.car.MemberGameSilenceMs(kMwFrom) == 5000u);

    r.car.Stop();
  }
  {  // A join survives lost datagrams: the request and the accept leave again 200, 500, 1000 and 2000 ms later, the game on
     // the other side sees each once, whatever the carrier's K. Wrong versions: sent once; copies handed to the game (its
     // host removes and adds the player again, and an old accept would put back an old member list); any type repeated.
    const auto packet = [](uint8_t type, size_t size, uint8_t stamp) {
      Bytes d(size, 0);
      d[0] = uint8_t((size - 2) >> 8);
      d[1] = uint8_t(size - 2);
      d[2] = type;
      d[10] = stamp;
      return d;
    };
    const Bytes request = packet(0, 43, 1), later_request = packet(0, 43, 2);
    Bytes accept = packet(1, 0xDA + 0x3E * 2, 3);
    accept[0xD5] = 2;
    for (const int k : {4, 0}) {
      Rig r;
      r.repeats = [k] { return k; };
      const wire::Token tok = Tok(0xBA);
      constexpr uint32_t kThird = kMwFrom + 1u;
      CHECK(MwUp(r, tok, {kMe, kMwFrom, kThird}));
      const auto next_copy = [&](uint32_t at) {
        r.Set(at);
        std::optional<Bytes> got;
        CHECK(W([&] {
          got = TakeRelayTo(r, kMwFrom);
          return got.has_value();
        }));
        const auto relay = got ? wire::DecodeRelay(*got) : std::nullopt;
        return relay ? relay->payload : Bytes{};
      };
      for (const Bytes& d : {request, accept}) {
        const uint32_t t0 = r.clock.load();
        CHECK(SendWire(r, kMwFrom, d) == d);
        for (const uint32_t at : {200u, 500u, 1000u, 2000u}) {
          r.Set(t0 + at - 10);
          Quiet();
          CHECK(!TakeRelayTo(r, kMwFrom).has_value());
          CHECK(next_copy(t0 + at) == d);
        }
        r.Set(t0 + 6000);
        Quiet();
        CHECK(!TakeRelayTo(r, kMwFrom).has_value());
      }
      CHECK(r.car.counters().join_resends == 8);
      // the host's refusal and a member list are not repeated
      for (const Bytes& d : {packet(2, 0x16, 4), packet(10, 0x1A + 0x3E, 5)}) CHECK(SendWire(r, kMwFrom, d) == d);
      r.Set(r.clock.load() + 2500);
      Quiet();
      CHECK(!TakeRelayTo(r, kMwFrom).has_value());
      // received: each once and in order; a later join by the same player is news, and so is the same datagram from another
      const auto to_game = [&](uint32_t from, const Bytes& d) { r.To(RelayB(tok, from, kMe, Carrier::kChanGame, d)); };
      for (const Bytes& d : {request, request, accept, request, accept, later_request}) to_game(kMwFrom, d);
      to_game(kThird, request);
      CHECK(W([&] {
        const auto c = r.car.counters();
        return c.delivered + c.join_dups == 7;
      }));
      CHECK(r.car.counters().join_dups == 3 && r.car.counters().DroppedTotal() == 0);
      Bytes d;
      uint32_t from = 0;
      for (const Bytes* want : std::initializer_list<const Bytes*>{&request, &accept, &later_request}) CHECK(r.car.RecvForGame(&d, &from) && d == *want);
      CHECK(r.car.RecvForGame(&d, &from) && d == request && from == kThird);
      CHECK(!r.car.RecvForGame(&d, &from));
      // a copy the full ring refused was not seen: the next one is taken
      const Bytes third_request = packet(0, 43, 6);
      for (int i = 0; i < 256; ++i) to_game(kMwFrom, Bytes{1, 2, 3});
      to_game(kMwFrom, third_request);
      CHECK(W([&] { return r.car.counters().in_full == 1; }));
      while (r.car.RecvForGame(&d, &from)) {
      }
      to_game(kMwFrom, third_request);
      CHECK(W([&] { return r.car.RecvForGame(&d, &from); }) && d == third_request);
      // a newer accept to the same player takes the place of the older one's copies: an old one behind it would put back an
      // old member list. Another player's copies stay.
      const Bytes old_accept = [&] { Bytes a = accept; a[10] = 7; return a; }();
      const Bytes new_accept = [&] { Bytes a = accept; a[10] = 8; return a; }();
      const Bytes third_accept = [&] { Bytes a = accept; a[10] = 9; return a; }();
      const uint32_t t0 = r.clock.load();
      CHECK(SendWire(r, kThird, third_accept) == third_accept);
      CHECK(SendWire(r, kMwFrom, old_accept) == old_accept);
      CHECK(next_copy(t0 + 200) == old_accept);
      r.Set(t0 + 250);
      CHECK(SendWire(r, kMwFrom, new_accept) == new_accept);
      for (const uint32_t at : {200u, 500u, 1000u, 2000u}) {
        r.Set(t0 + 250 + at - 10);
        Quiet();
        CHECK(!TakeRelayTo(r, kMwFrom).has_value());
        CHECK(next_copy(t0 + 250 + at) == new_accept);
      }
      size_t to_third = 0;
      while (TakeRelayTo(r, kThird)) ++to_third;
      CHECK(to_third == 4);
      // a player who left the room asks no more, not in the next room either
      const uint32_t copies = r.car.counters().join_resends;
      CHECK(SendWire(r, kMwFrom, later_request) == later_request);
      r.car.ClearRoom();
      r.car.SetRoom(Room(Tok(0xBB), {kMe, kMwFrom}));
      r.Set(r.clock.load() + 2500);
      Quiet();
      CHECK(!TakeRelayTo(r, kMwFrom).has_value());
      CHECK(r.car.counters().join_resends == copies);
      r.car.Stop();
    }
  }
  {
    // 0xFFB3 RB_CAP packet intercepted via on_rb_cap and never delivered to DOA4's inbound game ring.
    Rig r;
    std::atomic<uint32_t> cap_from{0};
    std::atomic<uint8_t> cap_win{0};
    std::atomic<int> cap_calls{0};
    r.on_rb_cap = [&](uint32_t from, std::span<const uint8_t> payload) {
      cap_from.store(from);
      if (payload.size() >= 5) cap_win.store(payload[4]);
      cap_calls.fetch_add(1);
    };
    const wire::Token tok = Tok(0xB3);
    CHECK(MwUp(r, tok));
    const Bytes cap_pkt = {0xFFu, 0xB3u, 0x52u, 1u, 8u, 0u, 0u, 0u};
    r.To(RelayB(tok, kMwFrom, kMe, 0, cap_pkt));
    CHECK(W([&] { return cap_calls.load() == 1; }));
    CHECK(cap_from.load() == kMwFrom && cap_win.load() == 8u);
    Bytes d;
    uint32_t from = 0;
    CHECK(!r.car.RecvForGame(&d, &from));
    r.car.Stop();
  }
  PreJoinProbeGroup();
  // a session whose fake port is known, for the grep (the HELLO_OK port 54321 is in every Rig's answers)
  std::vector<uint16_t> ports = {54321};
  {
    Rig r;
    CHECK(r.Up() && r.Hello());
    ports.push_back(r.fake.u.port);
    r.car.SetRoom(Room(Tok(0x81), {kMe, 2}));
    r.car.SendFromGame(2, Bytes{1});
    r.Set(r.clock.load() + 1000);
    r.car.Stop();
  }
  LogHasNoAddress(ports);
  std::printf("note: %d waits, bounds summing to %d ms; run took %lld ms\n", g_waits, g_wait_bound_ms,
              (long long)std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count());
  WSACleanup();
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
