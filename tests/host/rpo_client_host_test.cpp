// Host test for the real-online server client (src/retail/rpo_client.h, rpo_client.cpp; plan Task 10) against the
// fake server of tests/host/rpo_fake_server.h on 127.0.0.1 port 0. Built and run by run_rpo_client_test.bat (links
// rpo_wire, rpo_crypto over Monocypher, ws2_32, bcrypt). Writes no file.
//
// Oracle: the plan's Task 10 block, WIRE.md W1/W4 and the controller's rulings in the task brief (items 1-14).
// Timing: every wait is a WaitFor(condition, bound) that returns as soon as the condition holds; the ONE wall-clock
// bound on the code's own time is the 4000 ms no-answer test, with the default signin_wait_ms (not before 3900, at
// most 100 ms late). Every other timed rule runs with shortened ClientConfig seams (ruling PR-G5); the defaults are
// pinned by literal in DefaultsAreThePlans. "No new connection within 10 s" is "within 3x the shortened reconnect
// delay" (ruling PR-G5).
//
// Wrong implementations each group excludes are named at the group.

#include "rpo_fake_server.h"

#include "../../src/retail/rpo_client.h"
#include "../../src/retail/rpo_config.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <future>
#include <mutex>
#include <string>
#include <thread>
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

using namespace doa4::rpo;
using doa4::rpo::fake::FakeServer;
using doa4::rpo::fake::Received;
using doa4::rpo::fake::Reply;
using Clock = std::chrono::steady_clock;

namespace {

long long MsSince(Clock::time_point t0) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
}

bool WaitFor(const std::function<bool()>& cond, int bound_ms) {
  auto end = Clock::now() + std::chrono::milliseconds(bound_ms);
  while (Clock::now() < end) {
    if (cond()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return cond();
}

void Sleep(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

struct Lines {
  std::mutex mu;
  std::vector<std::string> v;
  Log sink() {
    return [this](const std::string& s) {
      std::lock_guard<std::mutex> l(mu);
      v.push_back(s);
    };
  }
  bool Has(const std::string& needle) {
    std::lock_guard<std::mutex> l(mu);
    for (const auto& s : v)
      if (s.find(needle) != std::string::npos) return true;
    return false;
  }
};

Identity TestId() {
  Identity id;
  for (int i = 0; i < 32; ++i) id.seed[i] = uint8_t(i + 1);
  id.name = "KASUMI";
  id.number = 5;  // a cached number unlike the fake's: the FIRST sign-in adopts the server's
  return id;
}

FakeServer::Options FakeOpts() {
  FakeServer::Options o;
  for (int i = 0; i < 32; ++i) o.server_seed[i] = uint8_t(0xA0 + i);
  for (int i = 0; i < 16; ++i) o.udp_ticket[i] = uint8_t(0x30 + i);
  wire::View v;
  v.view_id = 7;
  wire::Prop p;
  p.prop_id = 0x11;
  p.type = 1;
  p.raw[0] = 42;
  v.props.push_back(p);
  o.views.push_back(v);
  return o;
}

ClientConfig Cfg(const FakeServer& f) {
  ClientConfig c;
  c.host = "127.0.0.1";
  c.port = f.port();
  c.server_key = f.server_public();
  c.build_id = "m1-test";
  c.reconnect_ms = {150, 150, 150, 150};  // shortened (PR-G5)
  return c;
}

std::vector<uint8_t> SearchBody() { return wire::Encode(wire::RoomSearch{5}); }

wire::Sid SidOf(uint8_t b) {
  wire::Sid s{};
  s[0] = b;
  return s;
}

// The last frame of `type` the fake received, or an empty Received.
Received LastOf(const FakeServer& f, uint8_t type) {
  Received out;
  for (const auto& r : f.received())
    if (r.type == type) out = r;
  return out;
}

std::vector<Reply> Never(const Received&) { return {}; }

// A started fake and a client signed in to it (checks the sign-in as a precondition).
struct Pair {  // members in this order: the client (and its thread) ends before the log it writes to and the fake
  FakeServer fake;
  Lines log;
  Client client;
  ClientConfig cfg;
  SignIn first;
  explicit Pair(FakeServer::Options o = FakeOpts()) : fake(std::move(o)) {}
  bool Up(std::function<void(ClientConfig*)> tweak = nullptr) {
    if (!fake.Start()) return false;
    cfg = Cfg(fake);
    if (tweak) tweak(&cfg);
    first = client.Start(cfg, TestId(), log.sink());
    return first.result == SignIn::Result::kOk;
  }
};

// ---- defaults and constants ----
// Wrong versions: a seam whose default is not the plan's value (a test that always sets it would not see it).
void DefaultsAreThePlans() {
  ClientConfig d;
  CHECK(d.signin_wait_ms == 4000);
  CHECK(d.request_limit_ms == 8000);
  CHECK(d.keepalive_ms == 20000);
  CHECK(d.reconnect_ms[0] == 1000 && d.reconnect_ms[1] == 2000 && d.reconnect_ms[2] == 4000 &&
        d.reconnect_ms[3] == 8000);
  CHECK(d.recv_idle_ms == 60000);  // WIRE.md W4: TCP idle 60 s
  CHECK(kBuildId == "m1-dev5");
  CHECK(kBuildId.size() <= 32);  // WIRE.md W1: str32
  CHECK(kServerHost.empty());
  CHECK(kServerKey == crypto::Key32{});
  CHECK(kServerPort == 7400);
  CHECK(wire::kProto == 3);  // WIRE.md W1 HELLO: proto = 3
  CHECK(Client::kMaxTickets == 64);
  CHECK(Client::kMaxPushes == 16);
  CHECK(Client::kMaxCatalogPushes == 64);
}

// Wrong versions: no cut, a cut at 119/121, a range check that drops 0x20 or 0x7E, or keeps 0x7F / high bytes.
void RefuseTextSanitised() {
  CHECK(SanitiseRefuseText(std::string("ab\x07" "c")) == "ab?c");
  CHECK(SanitiseRefuseText(std::string("\x1f\x20\x7e\x7f\x80\xff", 6)) == "? ~???");
  std::string t121(121, 'A');
  t121[119] = 'B';
  t121[120] = 'C';
  std::string out = SanitiseRefuseText(t121);
  CHECK(out.size() == 120);
  CHECK(out.size() == 120 && out[119] == 'B');
  CHECK(SanitiseRefuseText(std::string(120, 'x')).size() == 120);
  CHECK(SanitiseRefuseText("").empty());
}

// ---- sign-in ----
// R60: an empty host is "no built-in server". Wrong versions: a connection attempt anyway, a thread left running,
// a wait of signin_wait_ms.
void EmptyHostNoConnection() {
  FakeServer fake(FakeOpts());
  CHECK(fake.Start());
  ClientConfig cfg = Cfg(fake);
  cfg.host = "";
  Lines log;
  Client c;
  auto t0 = Clock::now();
  SignIn r = c.Start(cfg, TestId(), log.sink());
  long long ms = MsSince(t0);
  CHECK(r.result == SignIn::Result::kNoAnswer);
  CHECK(ms < 200);
  CHECK(log.Has("no built-in server"));
  CHECK(!c.ThreadRunning());
  CHECK(c.link() == Client::Link::kDown);
  Sleep(300);
  CHECK(fake.connections() == 0);
  uint8_t ty = 0;
  std::vector<uint8_t> body;
  uint32_t t = c.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(c.Take(t, &ty, &body) == Client::Poll::kFailed);
}

// Wrong versions: has_fp 1 or a non-zero fp (D24), proto left at the struct's 0 (the server answers REFUSE 5),
// the identity's cached number kept instead of the server's, another name or key sent.
void GoodSignIn() {
  Pair p;
  auto t0 = Clock::now();
  CHECK(p.Up());
  CHECK(MsSince(t0) < 2000);
  CHECK(p.first.number == 0x010203u);
  CHECK(p.first.xuid == 0x0009000000010203ull);
  CHECK(p.first.udp_port == 7400);
  CHECK(p.first.udp_ticket[0] == 0x30 && p.first.udp_ticket[15] == 1);
  CHECK(p.first.views.size() == 1 && p.first.views[0].view_id == 7 && p.first.views[0].props.size() == 1 &&
        p.first.views[0].props[0].prop_id == 0x11 && p.first.views[0].props[0].raw[0] == 42);
  CHECK(p.client.signins() == 1);
  CHECK(p.client.link() == Client::Link::kUp);
  CHECK(p.client.udp_ticket() == p.first.udp_ticket);
  CHECK(p.client.ThreadRunning());
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypePromoList) == 1 && p.fake.count_type(wire::kTypeEconomyGet) == 1; },
                1500));
  auto got = p.fake.received();
  CHECK(got.size() == 4);
  if (got.size() >= 4) {
    CHECK(got[0].type == wire::kTypeHello && got[0].seq == 1);
    auto h = wire::DecodeHello(got[0].body);
    CHECK(h.has_value() && h->proto == 3 && h->build_id == "m1-test");
    CHECK(got[1].type == wire::kTypeSignin && got[1].seq == 2);
    auto s = wire::DecodeSignin(got[1].body);
    CHECK(s.has_value() && s->has_fp == 0);
    CHECK((s.has_value() && s->fp == std::array<uint8_t, 32>{}));
    CHECK(s.has_value() && s->name == "KASUMI");
    CHECK(s.has_value() && s->pubkey == crypto::Ed25519Public(TestId().seed));
    CHECK(got[2].type == wire::kTypePromoList && got[2].seq == 3 && got[2].body.empty());
    CHECK(got[3].type == wire::kTypeEconomyGet && got[3].seq == 4 && got[3].body.empty());
  }
  p.client.Stop();
}

// Task 13 (R89): the server's address of the connection, for the room carrier. Wrong versions: true before any
// connect; the address in host order; another port than the connection's; set by a start that never connected.
void ServerAddress() {
  std::array<uint8_t, 4> ip{9, 9, 9, 9};
  uint16_t port = 9;
  {
    Client c;
    CHECK(!c.server_address(&ip, &port));
    ClientConfig cfg;  // empty host: no connection attempt
    cfg.build_id = "m1-test";
    c.Start(cfg, TestId(), nullptr);
    CHECK(!c.server_address(&ip, &port));
  }
  Pair p;
  CHECK(p.Up());
  CHECK(p.client.server_address(&ip, &port));
  CHECK((ip == std::array<uint8_t, 4>{127, 0, 0, 1}) && port == p.fake.port() && port != 0);
  p.client.Stop();
}

// R54e: a name is resolved to IPv4 (the fake listens on 127.0.0.1 only).
void NameResolvesToIpv4() {
  Pair p;
  CHECK(p.Up([](ClientConfig* c) { c->host = "localhost"; }));
  CHECK(p.first.number == 0x010203u);
}

// Wrong versions: the signature not checked, or the client goes on to SIGNIN / retries after a bad CHALLENGE.
void BadChallengeKey() {
  FakeServer::Options o = FakeOpts();
  o.challenge_other_key = true;
  Pair p(o);
  CHECK(!p.Up());
  CHECK(p.first.result == SignIn::Result::kBadServer);
  Sleep(3 * 150 + 100);
  auto got = p.fake.received();
  CHECK(got.size() == 1 && got[0].type == wire::kTypeHello);  // nothing after HELLO
  CHECK(p.fake.connections() == 1);
  CHECK(!p.client.ThreadRunning());
  CHECK(p.client.link() == Client::Link::kDown);
}

// Review C1: an all-zero server key is "no server" (as an empty host): offline at once, no connection, no thread.
// The fake signs CHALLENGE with the forgery {01, 0 x 63}, which Monocypher verifies against the zero key. Wrong
// versions: the zero key used as a pinned key (the client signs in to the forger), a connection attempt anyway.
void ZeroKeyNoConnection() {
  FakeServer::Options o = FakeOpts();
  o.challenge_zero_sig = true;
  FakeServer fake(o);
  CHECK(fake.Start());
  ClientConfig cfg = Cfg(fake);
  cfg.server_key = crypto::Key32{};
  Lines log;
  Client c;
  auto t0 = Clock::now();
  SignIn r = c.Start(cfg, TestId(), log.sink());
  CHECK(r.result == SignIn::Result::kNoAnswer);
  CHECK(MsSince(t0) < 200);
  CHECK(log.Has("no server key"));
  CHECK(!c.ThreadRunning() && c.link() == Client::Link::kDown && c.signins() == 0);
  Sleep(300);
  CHECK(fake.connections() == 0 && fake.welcomes() == 0);
  // the control: the same forgery against a real key is refused by the signature check (kBadServer), so the row above
  // is decided by the zero key, not by the forgery failing to verify
  Pair p(o);
  CHECK(!p.Up());
  CHECK(p.first.result == SignIn::Result::kBadServer && p.fake.welcomes() == 0);
}

// Review C2: WELCOME's number must be a ValidNumber and its xuid XuidOf(number) (WIRE.md W3), else kBadServer and
// nothing adopted. Wrong versions: no check (the number adopted), the number checked but not the xuid, a bound off by
// one (0xFFFFFE refused, 0x1000001 accepted), a low-byte rule that refuses 254.
void WelcomeNumberChecked() {
  struct Row {
    uint32_t number;
    uint64_t xuid;  // 0: the fake's 0x0009000000000000 + number
  };
  for (const Row& w : {Row{0x100, 0}, Row{0x1FF, 0}, Row{0x1000001, 0}, Row{0, 0x0009000000000000ull},
                       Row{0x010203, 0x0009000000010204ull}, Row{0x010203, 0x0008000000010203ull}}) {
    FakeServer::Options o = FakeOpts();
    o.number = w.number;
    o.welcome_xuid = w.xuid;
    Pair p(o);
    const bool up = p.Up();
    if (up) std::printf("  adopted: number 0x%X xuid 0x%llX\n", w.number, (unsigned long long)p.first.xuid);
    CHECK(!up);
    CHECK(p.first.result == SignIn::Result::kBadServer && p.first.number == 0 && p.first.xuid == 0);
    CHECK(p.fake.welcomes() == 1);  // the WELCOME arrived: it is the check that refused it
    CHECK(!p.client.ThreadRunning() && p.client.link() == Client::Link::kDown && p.client.signins() == 0);
  }
  for (const uint32_t n : {0x000001u, 0xFFFFFEu, 0x0101FEu}) {  // the bounds and a low byte of 254: signed in
    FakeServer::Options o = FakeOpts();
    o.number = n;
    Pair p(o);
    CHECK(p.Up() && p.first.number == n && p.first.xuid == 0x0009000000000000ull + n);
    p.client.Stop();
  }
}

// The one wall-clock test: kNoAnswer at the default 4000 ms, not before 3900, at most 100 ms late.
void SilentServerNoAnswer() {
  FakeServer::Options o = FakeOpts();
  o.silent_after_hello = true;
  FakeServer fake(o);
  CHECK(fake.Start());
  ClientConfig cfg = Cfg(fake);
  cfg.signin_wait_ms = ClientConfig{}.signin_wait_ms;
  CHECK(cfg.signin_wait_ms == 4000);
  Client c;
  auto t0 = Clock::now();
  SignIn r = c.Start(cfg, TestId(), nullptr);
  long long ms = MsSince(t0);
  std::printf("note: silent server: Start returned after %lld ms\n", ms);
  CHECK(r.result == SignIn::Result::kNoAnswer);
  CHECK(ms >= 3900);
  CHECK(ms <= 4100);
  CHECK(fake.count_type(wire::kTypeHello) == 1);
  auto t1 = Clock::now();
  c.Stop();
  CHECK(MsSince(t1) < 1000);
  CHECK(!c.ThreadRunning());
  Sleep(300);
  CHECK(fake.connections() == 1);  // the start is offline: no retry
}

// R11/R12: REFUSE carries the zero mac and the next seq of its direction. Wrong versions: REFUSE unframed with the
// session key (kBadServer), the text shown unsanitised, the code lost.
void RefusedSignIn() {
  {
    FakeServer::Options o = FakeOpts();
    o.refuse_signin_code = 2;
    o.refuse_text = std::string("Pick another\x07name\x7f");
    Pair p(o);
    CHECK(!p.Up());
    CHECK(p.first.result == SignIn::Result::kRefused);
    CHECK(p.first.refuse_code == 2);
    CHECK(p.first.refuse_text == "Pick another?name?");
    CHECK(p.first.number == 0);
    CHECK(p.client.last_refuse().code == 2 && p.client.last_refuse().text == "Pick another?name?");
    Sleep(3 * 150 + 100);
    CHECK(p.fake.connections() == 1);
    CHECK(!p.client.ThreadRunning());
  }
  {
    FakeServer::Options o = FakeOpts();
    o.refuse_hello_code = 1;
    o.refuse_text = "This version is not served here.";
    Pair p(o);
    CHECK(!p.Up());
    CHECK(p.first.result == SignIn::Result::kRefused);
    CHECK(p.first.refuse_code == 1);
    CHECK(p.first.refuse_text == "This version is not served here.");
    CHECK(p.fake.count_type(wire::kTypeSignin) == 0);
  }
}

// ---- requests ----
// Wrong versions: a reply handed twice, matched to another ticket, or the PONG/req mix-up.
void SubmitAndTake() {
  Pair p;
  CHECK(p.Up());
  uint32_t t = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(t != 0);
  CHECK(WaitFor([&] { return p.client.Ready(t); }, 1500));
  uint8_t ty = 0;
  std::vector<uint8_t> body;
  CHECK(p.client.Take(t, &ty, &body) == Client::Poll::kReply);
  CHECK(ty == wire::kTypeRoomList);
  Received req = LastOf(p.fake, wire::kTypeRoomSearch);
  auto list = wire::DecodeRoomList(body);
  CHECK(list.has_value() && req.seq == 5 && list->req == req.seq);
  CHECK(p.client.Take(t, &ty, &body) == Client::Poll::kFailed);
  CHECK(p.client.Ready(t));  // a taken ticket is unknown: Take would give kFailed
  CHECK(p.client.Take(987654u, &ty, &body) == Client::Poll::kFailed);
  CHECK(p.client.Ready(987654u));
  // F5: the server answers ANY request over its rate with ACK 7; Take hands that ACK over as the reply
  p.fake.AckRateNext();
  uint32_t tr = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(WaitFor([&] { return p.client.Ready(tr); }, 1500));
  CHECK(p.client.Take(tr, &ty, &body) == Client::Poll::kReply);
  CHECK(ty == wire::kTypeAck);
  auto ack = wire::DecodeAck(body);
  CHECK(ack.has_value() && ack->status == 7 && ack->req == LastOf(p.fake, wire::kTypeRoomSearch).seq);
  // two requests in flight, replies in reverse order: each lands on its own ticket
  p.fake.set_handler([](const Received& r) {
    auto v = FakeServer::DefaultReply(r);
    for (auto& x : v) x.delay_ms = r.type == wire::kTypeRoomJoin ? 300 : 0;
    return v;
  });
  uint32_t tj = p.client.Submit(wire::kTypeRoomJoin, wire::Encode(wire::RoomJoin{SidOf(9)}));
  uint32_t ts = p.client.Submit(wire::kTypeStatsRead, wire::Encode(wire::StatsRead{0x0009000000010203ull, {7}}));
  CHECK(tj != 0 && ts != 0 && tj != ts);
  CHECK(WaitFor([&] { return p.client.Ready(ts); }, 1500));
  CHECK(!p.client.Ready(tj));
  CHECK(p.client.Take(ts, &ty, &body) == Client::Poll::kReply && ty == wire::kTypeStats);
  CHECK(WaitFor([&] { return p.client.Ready(tj); }, 1500));
  CHECK(p.client.Take(tj, &ty, &body) == Client::Poll::kReply && ty == wire::kTypeRoomJoined);
}

// request_limit_ms (8000 by default; here 600). Wrong versions: never failing, failing early, a reply after the
// limit handed over.
void RequestLimit() {
  Pair p;
  CHECK(p.Up([](ClientConfig* c) { c->request_limit_ms = 600; }));
  p.fake.set_handler(Never);
  auto t0 = Clock::now();
  uint32_t t = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(t != 0);
  Sleep(300);
  uint8_t ty = 0;
  std::vector<uint8_t> body;
  CHECK(!p.client.Ready(t));
  CHECK(p.client.Take(t, &ty, &body) == Client::Poll::kWaiting);
  CHECK(WaitFor([&] { return p.client.Ready(t); }, 1500));
  long long ms = MsSince(t0);
  CHECK(ms >= 590 && ms <= 900);
  CHECK(p.client.Take(t, &ty, &body) == Client::Poll::kFailed);
  // a reply after the limit is dropped and counted; the link stays up
  p.fake.set_handler([](const Received& r) {
    auto v = FakeServer::DefaultReply(r);
    for (auto& x : v) x.delay_ms = 900;
    return v;
  });
  // the reply arrives at 900 ms, after the 600 ms limit but BEFORE the game takes the ticket: still kFailed
  uint32_t t2 = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(WaitFor([&] { return p.client.counters().late_replies == 1; }, 2000));
  CHECK(p.client.Ready(t2));
  CHECK(p.client.Take(t2, &ty, &body) == Client::Poll::kFailed);
  CHECK(p.client.link() == Client::Link::kUp);
}

// A reply at 6000 of 8000 ms (here 600 of 800): handed over. Ready never consumes.
void LateReplyInTime() {
  Pair p;
  CHECK(p.Up([](ClientConfig* c) { c->request_limit_ms = 800; }));
  p.fake.set_handler([](const Received& r) {
    auto v = FakeServer::DefaultReply(r);
    for (auto& x : v) x.delay_ms = 600;
    return v;
  });
  auto t0 = Clock::now();
  uint32_t t = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  Sleep(400);
  CHECK(!p.client.Ready(t));
  CHECK(WaitFor([&] { return p.client.Ready(t); }, 1500));
  CHECK(MsSince(t0) < 800);
  CHECK(p.client.Ready(t));
  CHECK(p.client.Ready(t));
  Sleep(300);  // past the limit: a reply already in is still handed over
  uint8_t ty = 0;
  std::vector<uint8_t> body;
  CHECK(p.client.Take(t, &ty, &body) == Client::Poll::kReply);
  CHECK(ty == wire::kTypeRoomList);
}

// Review Focus 1. Wrong versions: a waiting ticket left waiting at the loss (fails only at the limit), no
// reconnect, a reconnect that does not sign in, signins() not rising.
void CloseMidRequest() {
  Pair p;
  CHECK(p.Up([](ClientConfig* c) { c->request_limit_ms = 5000; }));
  p.fake.set_handler(Never);
  uint32_t t = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeRoomSearch) == 1; }, 1500));
  CHECK(p.client.signins() == 1);
  auto t0 = Clock::now();
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.Ready(t); }, 1500));
  CHECK(MsSince(t0) < 1000);  // the loss failed it, not the 5000 ms limit
  uint8_t ty = 0;
  std::vector<uint8_t> body;
  CHECK(p.client.Take(t, &ty, &body) == Client::Poll::kFailed);
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
  CHECK(p.fake.connections() == 2);
  CHECK(p.fake.welcomes() == 2);
  CHECK(p.client.link() == Client::Link::kUp);
  CHECK(p.client.counters().losses == 1);
  CHECK(p.client.udp_ticket()[15] == 2);  // the latest WELCOME's
  // the re-sign-in is a full HELLO/SIGNIN on the new connection, has_fp 0 again
  int hellos = 0, signins_c2 = 0;
  for (const auto& r : p.fake.received()) {
    if (r.conn == 2 && r.type == wire::kTypeHello) ++hellos;
    if (r.conn == 2 && r.type == wire::kTypeSignin) {
      ++signins_c2;
      auto s = wire::DecodeSignin(r.body);
      CHECK(s.has_value() && s->has_fp == 0 && s->pubkey == crypto::Ed25519Public(TestId().seed));
    }
  }
  CHECK(hellos == 1 && signins_c2 == 1);
  p.fake.set_handler(nullptr);
  uint32_t t2 = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(WaitFor([&] { return p.client.Ready(t2); }, 1500));
  CHECK(p.client.Take(t2, &ty, &body) == Client::Poll::kReply);
}

// Review Focus 2. Wrong version: REPLACED handled as a plain loss (a reconnect follows).
void ReplacedStops() {
  Pair p;
  CHECK(p.Up());
  p.fake.set_handler(Never);
  uint32_t t = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeRoomSearch) == 1; }, 1500));
  p.fake.Replace();
  CHECK(WaitFor([&] { return p.client.link() == Client::Link::kReplaced; }, 1500));
  uint8_t ty = 0;
  std::vector<uint8_t> body;
  CHECK(WaitFor([&] { return p.client.Ready(t); }, 1000));
  CHECK(p.client.Take(t, &ty, &body) == Client::Poll::kFailed);
  Sleep(3 * 150 + 100);
  CHECK(p.fake.connections() == 1);
  CHECK(p.client.link() == Client::Link::kReplaced);
  CHECK(WaitFor([&] { return !p.client.ThreadRunning(); }, 1000));
  p.client.Stop();
  CHECK(p.client.link() == Client::Link::kReplaced);
}

void CloseWithoutReplacedReconnects() {
  Pair p;
  CHECK(p.Up());
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.fake.connections() == 2 && p.client.signins() == 2; }, 2000));
  CHECK(p.client.link() == Client::Link::kUp);
  CHECK(p.client.counters().losses == 1);
}

// Design section 8. Wrong version: the new number adopted (signins 2, link up), or retried again.
void NumberChangeRefused() {
  Pair p;
  CHECK(p.Up());
  auto ticket1 = p.client.udp_ticket();
  p.fake.set_number_later(0x010204);
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.fake.welcomes() == 2; }, 2000));
  CHECK(WaitFor([&] { return p.client.counters().errors == 1; }, 1000));
  CHECK(p.client.link() == Client::Link::kDown);
  CHECK(p.client.signins() == 1);
  CHECK(p.client.udp_ticket() == ticket1);
  CHECK(p.log.Has("the server gave another player number on a re-sign-in"));
  Sleep(3 * 150 + 100);
  CHECK(p.fake.connections() == 2);
  CHECK(p.client.counters().errors == 1);
  CHECK(WaitFor([&] { return !p.client.ThreadRunning(); }, 1000));
  uint8_t ty = 0;
  std::vector<uint8_t> body;
  uint32_t t = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(p.client.Take(t, &ty, &body) == Client::Poll::kFailed);
}

// W4 keep-alive (20 s by default; here 400 ms). Wrong versions: no PING, a PING before the limit, a PING per loop
// pass, the PONG handed to the game as a reply.
void KeepAlivePing() {
  Pair p;
  CHECK(p.Up([](ClientConfig* c) { c->keepalive_ms = 400; }));
  auto t0 = Clock::now();
  Sleep(250);
  CHECK(p.fake.count_type(wire::kTypePing) == 0);
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypePing) >= 1; }, 1500));
  long long ms = MsSince(t0);
  CHECK(ms >= 300 && ms <= 650);
  Sleep(150);
  CHECK(p.fake.count_type(wire::kTypePing) == 1);
  Received ping = LastOf(p.fake, wire::kTypePing);
  CHECK(ping.seq == 5 && ping.body.empty());
  CHECK(WaitFor([&] { return p.client.counters().pongs_received == 1; }, 1000));
  CHECK(p.client.counters().pings_sent >= 1);
  CHECK(p.client.counters().late_replies == 0);
  CHECK(p.client.link() == Client::Link::kUp);
}

// PR-10b. Wrong versions: no answer, an answer with another req.
void ServerPingAnswered() {
  Pair p;
  CHECK(p.Up());
  CHECK(WaitFor([&] { return p.fake.last_seq_sent() >= 4; }, 1500));  // PROMOS + ECONOMY_STATE replies
  p.fake.SendFrame(wire::kTypePing, {});
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypePong) == 1; }, 1500));
  Received pong = LastOf(p.fake, wire::kTypePong);
  auto d = wire::DecodePong(pong.body);
  CHECK(d.has_value() && d->req == 5);  // server frame 5 (WELCOME=2, PROMOS=3, ECONOMY_STATE=4)
  CHECK(p.client.counters().pongs_sent == 1);
  CHECK(p.client.link() == Client::Link::kUp);
}

// Pushes: oldest first, at most 16 kept. Wrong versions: the newest dropped, no bound, a 17-slot bound.
void PushesKeptAndBounded() {
  Pair p;
  CHECK(p.Up());
  wire::Members m;
  m.sid = SidOf(1);
  m.verdict = 2;
  wire::Member a;
  a.number = 0x010203;
  a.name = "KASUMI";
  m.members.push_back(a);
  p.fake.SendFrame(wire::kTypeMembers, wire::Encode(m));
  wire::Members got;
  CHECK(WaitFor([&] { return p.client.TakeMembers(&got); }, 1500));
  CHECK(got.sid == SidOf(1) && got.members.size() == 1 && got.members[0].number == 0x010203u);
  CHECK(!p.client.TakeMembers(&got));
  const int kPushes = 17;
  CHECK(kPushes > int(Client::kMaxPushes));
  for (int i = 1; i <= kPushes; ++i) {
    m.sid = SidOf(uint8_t(i + 1));
    p.fake.SendFrame(wire::kTypeMembers, wire::Encode(m));
  }
  CHECK(WaitFor([&] { return p.client.counters().push_drops == 1; }, 1500));
  int n = 0;
  uint8_t first = 0, last = 0;
  while (p.client.TakeMembers(&got)) {
    if (n == 0) first = got.sid[0];
    last = got.sid[0];
    ++n;
  }
  CHECK(n == 16);
  CHECK(first == 3);   // the first of the 17 (sid 2) was dropped
  CHECK(last == 18);
  p.fake.SendFrame(wire::kTypeRoomGone, wire::Encode(wire::RoomGone{SidOf(4), 2}));
  wire::RoomGone g;
  CHECK(WaitFor([&] { return p.client.TakeRoomGone(&g); }, 1500));
  CHECK(g.sid == SidOf(4) && g.reason == 2);
  CHECK(!p.client.TakeRoomGone(&g));
  for (int i = 1; i <= kPushes; ++i) p.fake.SendFrame(wire::kTypeRoomGone, wire::Encode(wire::RoomGone{SidOf(uint8_t(i)), 1}));
  CHECK(WaitFor([&] { return p.client.counters().push_drops == 2; }, 1500));
  n = 0;
  while (p.client.TakeRoomGone(&g)) {
    if (n == 0) first = g.sid[0];
    last = g.sid[0];
    ++n;
  }
  CHECK(n == 16 && first == 2 && last == 17);
}

// Item 13 / T2.3: both edges of the frame len bound. The largest frame (len 65535: a 65514-byte ROOM_LIST body) is
// taken whole; 65536 and 20 close the connection (BadLenIsALoss); the smallest (21, an empty body) is
// ServerPingAnswered's PING.
void LargestFrameAccepted() {
  Pair p;
  CHECK(p.Up());
  p.fake.set_handler([](const Received& r) -> std::vector<Reply> {
    wire::RoomList l;
    l.req = r.seq;
    for (int i = 0; i < 5; ++i) {
      wire::RoomEntry e;
      e.sid = SidOf(uint8_t(i + 1));
      e.record.assign(wire::kMaxRecord, uint8_t(i));
      e.qos.assign(wire::kMaxQos, 0x51);
      l.rooms.push_back(e);
    }
    wire::RoomEntry e;
    e.sid = SidOf(6);
    e.record.assign(3943, 0x61);  // 5 + 5 x (21 + 8192 + 4096) + (21 + 3943) = 65514
    l.rooms.push_back(e);
    return {{wire::kTypeRoomList, wire::Encode(l)}};
  });
  uint32_t t = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(WaitFor([&] { return p.client.Ready(t); }, 2000));
  uint8_t ty = 0;
  std::vector<uint8_t> body;
  CHECK(p.client.Take(t, &ty, &body) == Client::Poll::kReply);
  CHECK(body.size() == wire::kMaxFrameBody && body.size() == 65514);
  auto l = wire::DecodeRoomList(body);
  CHECK(l.has_value() && l->rooms.size() == 6);
  CHECK(p.client.counters().losses == 0);
}

// The reconnect schedule (1, 2, 4, then every 8 s; here 100, 200, 400, 800): every re-sign-in is refused, so each
// attempt waits the next delay. Wrong versions: always the first or the last delay, the index one ahead, no repeat.
void ReconnectSchedule() {
  FakeServer::Options o = FakeOpts();
  o.refuse_later_code = 3;
  Pair p(o);
  CHECK(p.Up([](ClientConfig* c) { c->reconnect_ms = {100, 200, 400, 800}; }));
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.fake.connections() >= 6; }, 4000));
  // gap i = from the fake's close of connection i (the loss, then each REFUSE) to the next accept: the delay waited,
  // without the handshake's own time (the client closes on the REFUSE within one 10 ms slice)
  auto at = p.fake.accept_times();
  auto end = p.fake.end_times();
  CHECK(at.size() >= 6 && end.size() >= 5);
  if (at.size() >= 6 && end.size() >= 5) {
    auto gap = [&](size_t i) { return std::chrono::duration_cast<std::chrono::milliseconds>(at[i + 1] - end[i]).count(); };
    std::printf("note: reconnect gaps %lld %lld %lld %lld %lld ms\n", gap(0), gap(1), gap(2), gap(3), gap(4));
    CHECK(gap(0) >= 90 && gap(0) <= 350);    // after the loss: 100 (upper band +250: a loaded PC)
    CHECK(gap(1) >= 190 && gap(1) <= 450);   // 200
    CHECK(gap(2) >= 390 && gap(2) <= 650);   // 400
    CHECK(gap(3) >= 790 && gap(3) <= 1050);   // 800
    CHECK(gap(4) >= 790 && gap(4) <= 1050);   // 800 again
  }
  CHECK(p.client.signins() == 1);
  CHECK(p.client.link() == Client::Link::kDown);
  CHECK(p.client.counters().signin_attempts >= 5);
  CHECK(p.client.ThreadRunning());  // REFUSE 3 (server full) on a re-sign-in is a failed attempt: retried
  CHECK(p.client.last_refuse().code == 3);
  CHECK(p.client.counters().errors == 0);
}

// F2 (ruling R71): a permanent REFUSE on a re-sign-in (here 2, name refused) stops the retrying. Wrong versions: every
// REFUSE retried (a new connection follows), the code or text lost, no counted error.
void ReSigninRefusedStops() {
  FakeServer::Options o = FakeOpts();
  o.refuse_later_code = 2;
  o.refuse_text = std::string("Pick\x07" "another\x1b");
  Pair p(o);
  CHECK(p.Up());
  CHECK(p.client.last_refuse().code == 0);  // none yet
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.counters().errors == 1; }, 2000));
  CHECK(p.client.link() == Client::Link::kDown);
  Refusal r = p.client.last_refuse();
  CHECK(r.code == 2 && r.text == "Pick?another?");
  CHECK(p.log.Has("re-sign-in refused with code 2"));
  Sleep(3 * 150 + 100);
  CHECK(p.fake.connections() == 2);
  CHECK(p.client.signins() == 1);
  CHECK(WaitFor([&] { return !p.client.ThreadRunning(); }, 1000));
}

// F3: no frame from the server for recv_idle_ms (60 s by default; here 600) is a loss. The fake stays connected and
// answers nothing (not even the keep-alive PING). Wrong versions: no idle bound (the link stays up for good), an
// idle clock fed by our own sends instead of the server's frames (then the PONG case below would also be lost).
void RecvIdleIsALoss() {
  {
    Pair p;
    CHECK(p.Up([](ClientConfig* c) { c->keepalive_ms = 150; c->recv_idle_ms = 600; }));
    p.fake.set_handler(Never);
    auto t0 = Clock::now();
    Sleep(400);
    CHECK(p.client.link() == Client::Link::kUp);
    CHECK(p.client.counters().losses == 0);
    CHECK(p.fake.count_type(wire::kTypePing) >= 1);  // the client was sending: only the server was silent
    CHECK(WaitFor([&] { return p.client.counters().idle_losses == 1; }, 1500));
    long long ms = MsSince(t0);
    CHECK(ms >= 560 && ms <= 1000);
    // Serve counts idle_losses before Run, after closing the socket, counts the loss: wait for it (round 2 RED run
    // saw losses == 0 here once)
    CHECK(WaitFor([&] { return p.client.counters().losses == 1; }, 500));
    // the client, not the fake, ended the connection (was "fake connected or reconnected", true only when read in the
    // instant after idle_losses rose)
    CHECK(WaitFor([&] { return p.fake.peer_closes() == 1; }, 500));
    CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));  // the reconnect schedule ran
  }
  {
    Pair p;  // a server that answers the keep-alive PING keeps the link
    CHECK(p.Up([](ClientConfig* c) { c->keepalive_ms = 150; c->recv_idle_ms = 600; }));
    Sleep(1500);
    CHECK(p.client.counters().pongs_received >= 3);
    CHECK(p.client.counters().idle_losses == 0);
    CHECK(p.client.counters().losses == 0);
    CHECK(p.client.link() == Client::Link::kUp);
  }
}

// F1 (ruling R70): a ticket replied or failed and not taken within 2 x request_limit_ms is dropped, so the 64 slots
// free. Wrong versions: no expiry (Submit returns 0 for good), expiry from Submit instead of from the failure, a
// ticket taken in time dropped.
void TicketsExpire() {
  {
    Pair p;
    CHECK(p.Up([](ClientConfig* c) { c->request_limit_ms = 500; c->reconnect_ms = {5000, 5000, 5000, 5000}; }));
    p.fake.set_handler(Never);
    auto ts0 = Clock::now();
    std::vector<uint32_t> ts;
    for (int i = 0; i < 64; ++i) ts.push_back(p.client.Submit(wire::kTypeRoomSearch, SearchBody()));
    CHECK(std::count(ts.begin(), ts.end(), 0u) == 0);
    CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeRoomSearch) == 64; }, 1500));
    Sleep(250);  // the failure comes well after the Submit, so an expiry counted from the Submit shows (~250 ms early)
    p.fake.CloseConn();
    CHECK(WaitFor([&] { return p.client.link() == Client::Link::kDown; }, 1500));
    auto t0 = Clock::now();
    CHECK(MsSince(ts0) < 400);  // precondition: the loss, not the 500 ms limit, failed them
    int ready = 0;
    for (uint32_t t : ts) ready += p.client.Ready(t) ? 1 : 0;
    CHECK(ready == 64);
    CHECK(p.client.Submit(wire::kTypeRoomSearch, SearchBody()) == 0u);  // all 64 held, none taken
    CHECK(p.client.counters().tickets_expired == 0);
    uint32_t again = 0;
    CHECK(WaitFor([&] { return (again = p.client.Submit(wire::kTypeRoomSearch, SearchBody())) != 0; }, 2500));
    long long ms = MsSince(t0);
    std::printf("note: slots freed %lld ms after the loss\n", ms);
    CHECK(ms >= 900 && ms <= 1300);  // 2 x 500 ms after they failed (not after their Submit: that is ~400 ms sooner)
    CHECK(p.client.counters().tickets_expired == 64);
    uint8_t ty = 0;
    std::vector<uint8_t> body;
    CHECK(p.client.Take(ts[0], &ty, &body) == Client::Poll::kFailed);  // dropped: unknown
  }
  {
    Pair p;
    CHECK(p.Up([](ClientConfig* c) { c->request_limit_ms = 300; }));
    uint32_t t = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
    CHECK(WaitFor([&] { return p.client.Ready(t); }, 1500));
    Sleep(450);  // 1.5 x the limit after the reply: still inside 2 x
    p.client.Post(wire::kTypeRoomLeave, wire::Encode(wire::RoomLeave{SidOf(1)}));  // runs the expiry sweep
    uint8_t ty = 0;
    std::vector<uint8_t> body;
    CHECK(p.client.Take(t, &ty, &body) == Client::Poll::kReply);
    CHECK(ty == wire::kTypeRoomList);
    CHECK(p.client.counters().tickets_expired == 0);
  }
}

// Wrong version: a bad mac ignored (the frame skipped or acted on) instead of closing.
void BadMacIsALoss() {
  Pair p;
  CHECK(p.Up());
  p.fake.SendBadMac(wire::kTypePing, {});
  CHECK(WaitFor([&] { return p.client.counters().losses == 1; }, 1500));
  CHECK(WaitFor([&] { return p.fake.peer_closes() >= 1 || p.fake.connections() >= 2; }, 1500));
  CHECK(p.client.counters().pongs_sent == 0);
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
}

// Item 13: len bounded before the rest is read (as Go's ReadFrame: 21..65535).
void BadLenIsALoss() {
  Pair p;
  CHECK(p.Up());
  std::vector<uint8_t> raw;
  FakeServer::PutLe32(&raw, 65536);
  raw.resize(raw.size() + 64, 0);
  p.fake.SendRaw(raw);
  CHECK(WaitFor([&] { return p.client.counters().losses == 1; }, 1500));
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
  raw.clear();
  FakeServer::PutLe32(&raw, 20);
  raw.resize(raw.size() + 20, 0);
  p.fake.SendRaw(raw);
  CHECK(WaitFor([&] { return p.client.counters().losses == 2; }, 1500));
  CHECK(WaitFor([&] { return p.client.signins() == 3; }, 2000));
}

// PR-10a. Wrong versions: Post replies occupying ticket slots or reaching Take; a status 0 counted.
void PostsNeverReachTake() {
  Pair p;
  CHECK(p.Up());
  p.fake.set_handler([](const Received& r) -> std::vector<Reply> {
    if (r.type != wire::kTypeRoomLeave) return {};
    return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, uint8_t(r.seq % 2 ? 3 : 0)})}};
  });
  for (int i = 0; i < 100; ++i) p.client.Post(wire::kTypeRoomLeave, wire::Encode(wire::RoomLeave{SidOf(1)}));
  CHECK(WaitFor([&] { return p.client.counters().post_replies == 100; }, 3000));
  CHECK(p.fake.count_type(wire::kTypeRoomLeave) == 100);
  CHECK(p.client.counters().post_nonzero == 50);  // seqs 3..102: the 50 odd ones got status 3
  std::vector<uint32_t> ts;
  for (int i = 0; i < 64; ++i) ts.push_back(p.client.Submit(wire::kTypeRoomSearch, SearchBody()));
  CHECK(std::count(ts.begin(), ts.end(), 0u) == 0);
  CHECK(p.client.Submit(wire::kTypeRoomSearch, SearchBody()) == 0u);  // 64 held
  Sleep(200);
  int ready = 0;
  for (uint32_t t : ts) ready += p.client.Ready(t) ? 1 : 0;
  CHECK(ready == 0);
  CHECK(p.client.counters().late_replies == 0);
  uint8_t ty = 0;
  std::vector<uint8_t> body;
  CHECK(p.client.Take(ts[0], &ty, &body) == Client::Poll::kWaiting);
  // RTT_REPORT (no reply) as a Post
  p.client.Post(wire::kTypeRttReport, wire::Encode(wire::RttReport{33}));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeRttReport) == 1; }, 1500));
}

// Item 13. Wrong versions: an empty or undecodable body framed and sent (the server closes: a loss).
void BadBodiesNeverSent() {
  Pair p;
  CHECK(p.Up());
  uint8_t ty = 0;
  std::vector<uint8_t> body;
  CHECK(wire::Encode(wire::RoomSearch{0}).empty());  // max 0 is past ROOM_SEARCH's bound
  uint32_t a = p.client.Submit(wire::kTypeStatsWrite, {});
  uint32_t b = p.client.Submit(wire::kTypeRoomSearch, wire::Encode(wire::RoomSearch{0}));
  uint32_t c = p.client.Submit(wire::kTypeRoomSearch, {0});      // decodes to nothing (max 0)
  uint32_t d = p.client.Submit(wire::kTypePing, {});              // not a request with a reply
  CHECK(a != 0 && b != 0 && c != 0 && d != 0);
  CHECK(p.client.Ready(a) && p.client.Ready(b) && p.client.Ready(c) && p.client.Ready(d));
  CHECK(p.client.Take(a, &ty, &body) == Client::Poll::kFailed);
  CHECK(p.client.Take(b, &ty, &body) == Client::Poll::kFailed);
  CHECK(p.client.Take(c, &ty, &body) == Client::Poll::kFailed);
  CHECK(p.client.Take(d, &ty, &body) == Client::Poll::kFailed);
  p.client.Post(wire::kTypeRoomLeave, {});
  CHECK(p.client.counters().encode_failures == 5);
  uint32_t e = p.client.Submit(wire::kTypeRttReport, wire::Encode(wire::RttReport{20}));  // no reply: a Post only
  CHECK(e != 0 && p.client.Ready(e) && p.client.Take(e, &ty, &body) == Client::Poll::kFailed);
  CHECK(p.client.counters().encode_failures == 6);
  Sleep(200);
  CHECK(p.fake.received().size() == 4);  // HELLO, SIGNIN, auto PROMO_LIST, and auto ECONOMY_GET only
  CHECK(p.client.link() == Client::Link::kUp);
  CHECK(p.client.counters().losses == 0);
  uint32_t ok = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(WaitFor([&] { return p.client.Ready(ok); }, 1500));
  CHECK(p.client.Take(ok, &ty, &body) == Client::Poll::kReply);
}

// Wrong version: a Submit while the link is down left waiting (it would only fail at the limit).
void SubmitWhileDownFails() {
  Pair p;
  CHECK(p.Up([](ClientConfig* c) { c->reconnect_ms = {3000, 3000, 3000, 3000}; }));
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.link() == Client::Link::kDown; }, 1500));
  uint32_t t = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(t != 0);
  CHECK(p.client.Ready(t));
  uint8_t ty = 0;
  std::vector<uint8_t> body;
  CHECK(p.client.Take(t, &ty, &body) == Client::Poll::kFailed);
  // R16/item 8: Stop during the reconnect wait returns within 1000 ms
  auto t0 = Clock::now();
  p.client.Stop();
  CHECK(MsSince(t0) < 1000);
  CHECK(!p.client.ThreadRunning());
  Client never;
  uint32_t t2 = never.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(never.Take(t2, &ty, &body) == Client::Poll::kFailed);
}

// Item 8: Stop during a blocked read (signed in, nothing to do) returns within 1000 ms.
void StopWhileIdle() {
  Pair p;
  CHECK(p.Up());
  p.fake.set_handler(Never);
  uint32_t t = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeRoomSearch) == 1; }, 1500));
  auto t0 = Clock::now();
  p.client.Stop();
  CHECK(MsSince(t0) < 1000);
  CHECK(!p.client.ThreadRunning());
  CHECK(p.client.link() == Client::Link::kDown);
  uint8_t ty = 0;
  std::vector<uint8_t> body;
  CHECK(p.client.Take(t, &ty, &body) == Client::Poll::kFailed);
  CHECK(WaitFor([&] { return p.fake.peer_closes() == 1; }, 1500));
}

// ---- fix round 2 (ruling R74) ----
ClientConfig* Quick(ClientConfig* c) {  // keepalive 150, idle 600, no reconnect inside the test's window
  c->keepalive_ms = 150;
  c->recv_idle_ms = 600;
  c->reconnect_ms = {5000, 5000, 5000, 5000};
  return c;
}

int CountOn(const FakeServer& f, int conn, uint8_t type) {
  int n = 0;
  for (const auto& r : f.received()) n += r.conn == conn && r.type == type;
  return n;
}

// G1: the game Posts RTT_REPORT (no reply) more often than keepalive_ms, so the send-silence PING never fires, and Go
// PINGs only after 20 s with nothing RECEIVED (serve.go idleCheck), so it never PINGs either. The client also PINGs
// after keepalive_ms with nothing received, once per silence, so a live server's PONG keeps recv_idle_ms from firing.
// Wrong versions: the send-silence PING only (the idle bound fires in a quiet lobby), a PING every pass once the
// receive side is quiet (more than one per silence).
void RttOnlyLobbyKeepsLink() {
  {
    Pair p;  // the fake answers PING with PONG and never PINGs on its own
    CHECK(p.Up([](ClientConfig* c) { Quick(c); }));
    auto t0 = Clock::now();
    while (MsSince(t0) < 3000) {  // 5 x the idle bound
      p.client.Post(wire::kTypeRttReport, wire::Encode(wire::RttReport{40}));
      Sleep(100);
    }
    auto c = p.client.counters();
    std::printf("note: rtt-only lobby: pings %u pongs %u idle_losses %u\n", c.pings_sent, c.pongs_received,
                c.idle_losses);
    CHECK(CountOn(p.fake, 1, wire::kTypeRttReport) >= 3);  // precondition: the send side was never quiet
    CHECK(c.idle_losses == 0);
    CHECK(c.losses == 0);
    CHECK(c.pings_sent > 0);
    CHECK(c.pongs_received > 0);
    CHECK(p.client.link() == Client::Link::kUp);
    CHECK(p.fake.connections() == 1);
  }
  {
    Pair p;  // a fake that answers nothing: one receive-silence PING, then the idle bound still fires
    CHECK(p.Up([](ClientConfig* c) { Quick(c); }));
    p.fake.set_handler(Never);
    auto t0 = Clock::now();
    while (p.client.counters().idle_losses == 0 && MsSince(t0) < 1500) {
      p.client.Post(wire::kTypeRttReport, wire::Encode(wire::RttReport{40}));
      Sleep(50);
    }
    long long ms = MsSince(t0);
    CHECK(p.client.counters().idle_losses == 1);
    CHECK(ms >= 560 && ms <= 1000);
    CHECK(CountOn(p.fake, 1, wire::kTypeRttReport) >= 3);  // precondition: the send side was never quiet
    CHECK(CountOn(p.fake, 1, wire::kTypePing) == 1);
  }
}

// G5: Go takes a rate token for PING and answers a PING over the rate with ACK 7 (serve.go dispatch). The client counts
// that ACK as a late reply (no ticket has its seq) and keeps the link. Wrong versions: the ACK closing the connection
// or reaching a ticket.
void PingOverRateIsLate() {
  Pair p;
  CHECK(p.Up([](ClientConfig* c) { c->keepalive_ms = 150; }));
  CHECK(WaitFor([&] {
    return p.fake.count_type(wire::kTypePromoList) == 1 && p.fake.count_type(wire::kTypeEconomyGet) == 1;
  }, 1500));
  p.fake.AckRateNext();
  CHECK(WaitFor([&] { return p.client.counters().late_replies == 1; }, 1500));
  CHECK(p.fake.count_type(wire::kTypePing) >= 1);
  CHECK(WaitFor([&] { return p.client.counters().pongs_received >= 1; }, 1500));  // the next PING is answered
  CHECK(p.client.counters().late_replies == 1);
  CHECK(p.client.counters().losses == 0);
  CHECK(p.client.link() == Client::Link::kUp);
}

// G2: seqs restart per connection. A ticket from an earlier connection (replied, never taken) must not take a live
// ticket's seq mapping on the new connection with it, when the R70 sweep drops it or when it is taken. Wrong version:
// seq_to_ticket_ erased by seq alone (the live ticket's reply is counted late and the ticket fails).
void OldTicketKeepsNewSeq() {
  for (int via_take = 0; via_take < 2; ++via_take) {
    Pair p;
    CHECK(p.Up([](ClientConfig* c) { c->request_limit_ms = 1000; c->reconnect_ms = {100, 100, 100, 100}; }));
    uint32_t t1 = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
    CHECK(WaitFor([&] { return p.client.Ready(t1); }, 1500));  // replied, not taken
    auto tr = Clock::now();
    CHECK(LastOf(p.fake, wire::kTypeRoomSearch).seq == 5);
    p.fake.set_handler(Never);
    p.fake.CloseConn();
    CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
    if (!via_take)
      while (MsSince(tr) < 1500) Sleep(2);  // t1 is dropped 2 x 1000 ms after its reply
    uint32_t t2 = p.client.Submit(wire::kTypeRoomSearch, SearchBody());  // the new connection's first request
    CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeRoomSearch) == 2; }, 1000));
    Received q = LastOf(p.fake, wire::kTypeRoomSearch);
    CHECK(q.conn == 2 && q.seq == 5);  // precondition: the same seq as t1's
    uint8_t ty = 0;
    std::vector<uint8_t> body;
    if (via_take) {
      CHECK(p.client.Take(t1, &ty, &body) == Client::Poll::kReply);  // an old reply in hand is still handed over
    } else {
      while (MsSince(tr) < 2100) Sleep(2);
      p.client.Post(wire::kTypeRttReport, wire::Encode(wire::RttReport{40}));  // the sweep: t1 is dropped now
      CHECK(p.client.counters().tickets_expired == 1);
    }
    p.fake.SendFrame(wire::kTypeRoomList, wire::Encode(wire::RoomList{5, {}}));
    CHECK(WaitFor([&] { return p.client.Ready(t2); }, 1500));
    CHECK(p.client.Take(t2, &ty, &body) == Client::Poll::kReply);
    CHECK(p.client.counters().late_replies == 0);
  }
}

// G3 (ruling R74): only REFUSE codes 1, 2, 4, 5 stop the client; any other code (0, 3, 6-255) on a re-sign-in is a
// failed attempt and the schedule goes on. Wrong version: every code but 3 permanent (a forged zero-mac REFUSE with an
// unknown code would stop the client).
void UnknownRefuseCodesRetried() {
  for (int code : {0, 9}) {
    FakeServer::Options o = FakeOpts();
    o.refuse_later_exact = code;
    Pair p(o);
    CHECK(p.Up([](ClientConfig* c) { c->reconnect_ms = {100, 100, 100, 100}; }));
    p.fake.CloseConn();
    CHECK(WaitFor([&] { return p.fake.connections() >= 4; }, 2000));
    CHECK(p.client.last_refuse().text == "refused");  // precondition: the REFUSE was received
    CHECK(p.client.last_refuse().code == code);
    CHECK(p.client.ThreadRunning());
    CHECK(p.client.counters().errors == 0);
    CHECK(!p.log.Has("the client stops"));
    CHECK(p.client.signins() == 1);
    CHECK(p.client.link() == Client::Link::kDown);
  }
}

// G4 (ruling R74): last_refuse() is cleared at each accepted WELCOME, so a refusal shows only while it is current.
// Wrong version: a REFUSE 3 kept after the client signed in again.
void RefusalClearedAtWelcome() {
  FakeServer::Options o = FakeOpts();
  o.refuse_later_code = 3;
  Pair p(o);
  CHECK(p.Up());
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.last_refuse().code == 3; }, 2000));
  p.fake.set_refuse_later_code(0);
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
  Refusal r = p.client.last_refuse();
  CHECK(r.code == 0);
  CHECK(r.text.empty());
  CHECK(p.client.link() == Client::Link::kUp);
}

// R70's other arms: a ticket sent and past its limit with the link up (never replied) is dropped 2 x the limit after
// its DEADLINE; a ticket already past its limit at a loss counts from its deadline, not from the loss. Wrong versions:
// counted from the Submit (dropped 300 ms early), the past-deadline arm missing (never dropped), the loss's time used.
void ExpiryArms() {
  {
    Pair p;
    CHECK(p.Up([](ClientConfig* c) { c->request_limit_ms = 300; }));
    p.fake.set_handler(Never);
    auto t0 = Clock::now();
    p.client.Submit(wire::kTypeRoomSearch, SearchBody());
    CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeRoomSearch) == 1; }, 1000));
    while (MsSince(t0) < 750) Sleep(2);
    p.client.Post(wire::kTypeRttReport, wire::Encode(wire::RttReport{40}));  // runs the sweep
    CHECK(p.client.counters().tickets_expired == 0);  // 750 < 300 + 2 x 300
    while (MsSince(t0) < 1000) Sleep(2);
    p.client.Post(wire::kTypeRttReport, wire::Encode(wire::RttReport{40}));
    CHECK(p.client.counters().tickets_expired == 1);
    CHECK(p.client.link() == Client::Link::kUp);
  }
  {
    Pair p;
    CHECK(p.Up([](ClientConfig* c) { c->request_limit_ms = 300; c->reconnect_ms = {5000, 5000, 5000, 5000}; }));
    p.fake.set_handler(Never);
    auto t0 = Clock::now();
    p.client.Submit(wire::kTypeRoomSearch, SearchBody());
    CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeRoomSearch) == 1; }, 1000));
    while (MsSince(t0) < 600) Sleep(2);  // past its limit, still held by the client
    p.fake.CloseConn();
    CHECK(WaitFor([&] { return p.client.link() == Client::Link::kDown; }, 1000));
    long long lost = MsSince(t0);
    CHECK(lost >= 590 && lost <= 850);  // precondition: the loss came after the deadline
    while (MsSince(t0) < 1000) Sleep(2);
    p.client.Post(wire::kTypeRttReport, wire::Encode(wire::RttReport{40}));  // dropped (link down); the sweep runs
    CHECK(p.client.counters().tickets_expired == 1);  // from the deadline (900), not from the loss (>= 1190)
  }
}

// ---- Task 16a: stats writes through the client (ruling R125, PR-16a) ----

using Bytes = std::vector<uint8_t>;

// An in-memory outbox with rpo_unsent.h Unsent's contract (Append at the end, false at 256 records; Acked removes the
// oldest record whose body starts with the write_id; All oldest first). A hypothesis about Unsent: its file and its
// body-size refusal are not modelled. It records the threads that call it and, with `probe` set, whether the client's
// mutex was free during each call (a getter of the client answered from another thread within 200 ms).
struct MemOutbox : StatsOutbox {
  mutable std::mutex mu;
  std::vector<Bytes> recs;
  std::vector<std::array<uint8_t, 16>> acked;
  mutable std::vector<std::thread::id> callers;
  const Client* probe = nullptr;
  mutable bool lock_free = true;
  mutable std::vector<std::future<void>> waits;

  void Probe() const {
    if (!probe) return;
    auto f = std::async(std::launch::async, [c = probe] { (void)c->counters(); });
    if (f.wait_for(std::chrono::milliseconds(200)) != std::future_status::ready) lock_free = false;
    waits.push_back(std::move(f));  // a held mutex frees once this call returns; the future then completes
  }
  bool Append(std::span<const uint8_t> body) override {
    Probe();
    std::lock_guard<std::mutex> l(mu);
    callers.push_back(std::this_thread::get_id());
    if (recs.size() >= 256) return false;
    recs.emplace_back(body.begin(), body.end());
    return true;
  }
  void Acked(std::span<const uint8_t, 16> id) override {
    Probe();
    std::lock_guard<std::mutex> l(mu);
    callers.push_back(std::this_thread::get_id());
    std::array<uint8_t, 16> a{};
    std::copy(id.begin(), id.end(), a.begin());
    acked.push_back(a);
    for (auto it = recs.begin(); it != recs.end(); ++it) {
      if (it->size() >= 16 && std::equal(id.begin(), id.end(), it->begin())) {
        recs.erase(it);
        return;
      }
    }
  }
  std::vector<Bytes> All() const override {
    Probe();
    std::lock_guard<std::mutex> l(mu);
    callers.push_back(std::this_thread::get_id());
    return recs;
  }
  size_t Size() const {
    std::lock_guard<std::mutex> l(mu);
    return recs.size();
  }
  void Put(Bytes b) {  // a record from "an earlier run", before Start
    std::lock_guard<std::mutex> l(mu);
    recs.push_back(std::move(b));
  }
};

// A STATS_WRITE body whose write_id is 16 x `tag`.
Bytes StatsBody(uint8_t tag) {
  wire::StatsWrite w;
  w.write_id.fill(tag);
  w.xuid = 0x0009000000010203ull;
  wire::View v;
  v.view_id = 0x0D;
  wire::Prop p;
  p.prop_id = 0x2012;
  p.op = 1;
  p.type = 2;
  p.raw[0] = tag;
  v.props.push_back(p);
  w.views.push_back(v);
  return wire::Encode(w);
}

std::vector<Bytes> StatsSeen(const FakeServer& f) {
  std::vector<Bytes> out;
  for (const Received& r : f.received_of(wire::kTypeStatsWrite)) out.push_back(r.body);
  return out;
}

size_t CountOf(const std::vector<Bytes>& v, const Bytes& b) { return size_t(std::count(v.begin(), v.end(), b)); }

// PR-G5: one check pins each new default. Wrong versions: another retry wait, an outbox by default.
void StatsDefaults() {
  ClientConfig d;
  CHECK(d.stats_retry_ms == 1000);
  CHECK(d.outbox == nullptr);
}

// QueueStatsWrite's refusals. Wrong versions: true with no outbox, true before the thread started, a body that does
// not decode handed over (it would sit at the front of the file for ever).
void StatsQueueRefusals() {
  {
    MemOutbox box;
    Client c;
    CHECK(!c.QueueStatsWrite(StatsBody(1)));  // never started
  }
  {
    Pair p;
    CHECK(p.Up());  // no outbox
    CHECK(!p.client.QueueStatsWrite(StatsBody(1)));
  }
  {
    MemOutbox box;
    Pair p;
    CHECK(p.Up([&](ClientConfig* c) { c->outbox = &box; }));
    const uint32_t before = p.client.counters().encode_failures;
    CHECK(!p.client.QueueStatsWrite(Bytes{1, 2, 3}));
    CHECK(p.client.counters().encode_failures == before + 1);
    Sleep(100);
    CHECK(box.Size() == 0);
    CHECK(p.fake.count_type(wire::kTypeStatsWrite) == 0);
  }
}

// An earlier run's records go first, in order, at the first sign-in; a new write after them; each ACK 0 is Acked; the
// outbox is called on the client's thread only and never under the client's mutex (R125). Wrong versions: the new write
// first, Acked not called (resent at the next start), the outbox called from the game's thread or under mu_.
void StatsSendAndAck() {
  MemOutbox box;
  const Bytes a = StatsBody(0xA1), b = StatsBody(0xB2), c = StatsBody(0xC3);
  box.Put(a);
  box.Put(b);
  Pair p;
  box.probe = &p.client;
  CHECK(p.Up([&](ClientConfig* cfg) { cfg->outbox = &box; }));
  CHECK(WaitFor([&] { return box.Size() == 0; }, 2000));
  CHECK(p.client.QueueStatsWrite(c));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeStatsWrite) == 3 && box.Size() == 0; }, 2000));
  const std::vector<Bytes> seen = StatsSeen(p.fake);
  CHECK((seen == std::vector<Bytes>{a, b, c}));
  const ClientCounters k = p.client.counters();
  CHECK(k.stats_sent == 3 && k.stats_acked == 3 && k.stats_resent == 0 && k.stats_refused == 0);
  p.client.Stop();
  const std::thread::id main_id = std::this_thread::get_id();
  bool off_main = true;
  {
    std::lock_guard<std::mutex> l(box.mu);
    for (const auto& t : box.callers) off_main = off_main && t != main_id;
    CHECK(box.acked.size() == 3);
  }
  CHECK(off_main);
  CHECK(box.lock_free);
  box.probe = nullptr;
}

// One write in flight: the next only after the previous got its ACK (#0883). Wrong version: every record sent at once.
void StatsOneInFlight() {
  MemOutbox box;
  const Bytes a = StatsBody(0x11), b = StatsBody(0x22);
  box.Put(a);
  box.Put(b);
  Pair p;
  p.fake.HoldReplies(wire::kTypeAck);
  CHECK(p.Up([&](ClientConfig* cfg) { cfg->outbox = &box; }));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeStatsWrite) == 1; }, 2000));
  Sleep(300);
  CHECK(p.fake.count_type(wire::kTypeStatsWrite) == 1);
  CHECK(box.Size() == 2);
  p.fake.ReleaseReplies(wire::kTypeAck);
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeStatsWrite) == 2; }, 2000));
  CHECK((StatsSeen(p.fake) == std::vector<Bytes>{a, b}));
}

// ACK 2 (and a status WIRE.md does not give a STATS_WRITE, here 3): Acked, counted, one line, never resent (D18), the
// next goes. Wrong versions: a refused write kept and resent, the next one held behind it, 3 retried for ever.
void StatsRefused() {
  for (const uint8_t status : {uint8_t(2), uint8_t(3)}) {
    MemOutbox box;
    const Bytes a = StatsBody(0x31), b = StatsBody(0x32);
    box.Put(a);
    box.Put(b);
    Pair p;
    p.fake.AnswerNext(wire::kTypeStatsWrite, status);
    CHECK(p.Up([&](ClientConfig* cfg) { cfg->outbox = &box; cfg->stats_retry_ms = 100; cfg->request_limit_ms = 300; }));
    CHECK(WaitFor([&] { return box.Size() == 0; }, 2000));
    Sleep(500);  // past every retry wait
    const std::vector<Bytes> seen = StatsSeen(p.fake);
    CHECK(CountOf(seen, a) == 1);
    CHECK(CountOf(seen, b) == 1);
    CHECK(p.client.counters().stats_refused == 1);
    CHECK(p.client.counters().stats_acked == 1);
    CHECK(p.log.Has("stats write refused"));
  }
}

// ACK 7: the same write again after stats_retry_ms, not before; the next one waits behind it. Wrong versions: dropped
// at 7, resent at once (a busy loop against the rate limit), the next sent first.
void StatsRateLimited() {
  MemOutbox box;
  const Bytes a = StatsBody(0x41), b = StatsBody(0x42);
  box.Put(a);
  box.Put(b);
  Pair p;
  p.fake.AckNext(wire::kTypeStatsWrite, 7);
  CHECK(p.Up([&](ClientConfig* cfg) { cfg->outbox = &box; cfg->stats_retry_ms = 400; }));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeStatsWrite) == 1; }, 2000));
  const auto t1 = Clock::now();
  // >= 2: the next write follows the resend's ACK within milliseconds, so "exactly 2" can be missed between polls
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeStatsWrite) >= 2; }, 3000));
  const long long gap = MsSince(t1);
  CHECK(gap >= 330 && gap <= 1500);
  CHECK(WaitFor([&] { return box.Size() == 0; }, 2000));
  CHECK((StatsSeen(p.fake) == std::vector<Bytes>{a, a, b}));
  const ClientCounters k = p.client.counters();
  CHECK(k.stats_rate == 1 && k.stats_resent == 1 && k.stats_sent == 3 && k.stats_acked == 2);
}

// No ACK within request_limit_ms while the link is up: the same write again (the server answers a repeat 1). Wrong
// versions: waiting for ever, a new write sent past the silent one.
void StatsNoAckResent() {
  MemOutbox box;
  const Bytes a = StatsBody(0x51), b = StatsBody(0x52);
  box.Put(a);
  box.Put(b);
  Pair p;
  std::atomic<int> writes{0};
  p.fake.set_handler([&](const Received& r) -> std::vector<Reply> {
    if (r.type == wire::kTypeStatsWrite && writes++ == 0) return {};  // the first one is never answered
    return FakeServer::DefaultReply(r);
  });
  CHECK(p.Up([&](ClientConfig* cfg) { cfg->outbox = &box; cfg->request_limit_ms = 400; }));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeStatsWrite) == 1; }, 2000));
  const auto t1 = Clock::now();
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeStatsWrite) >= 2; }, 3000));  // >= 2: as above
  CHECK(MsSince(t1) >= 330);
  CHECK(WaitFor([&] { return box.Size() == 0; }, 2000));
  CHECK((StatsSeen(p.fake) == std::vector<Bytes>{a, a, b}));
  CHECK(p.fake.connections() == 1);
  CHECK(p.client.counters().stats_resent == 1);
}

// A loss with a write in flight: after the next sign-in the same write goes again, from the oldest. Wrong versions: the
// write dropped at the loss, the next record sent first after the reconnect.
void StatsResentAfterLoss() {
  MemOutbox box;
  const Bytes a = StatsBody(0x61), b = StatsBody(0x62);
  box.Put(a);
  box.Put(b);
  Pair p;
  std::atomic<int> writes{0};
  p.fake.set_handler([&](const Received& r) -> std::vector<Reply> {
    if (r.type == wire::kTypeStatsWrite && writes++ == 0) return {{0, {}}};  // close before the ACK
    return FakeServer::DefaultReply(r);
  });
  CHECK(p.Up([&](ClientConfig* cfg) { cfg->outbox = &box; }));
  CHECK(WaitFor([&] { return box.Size() == 0; }, 3000));
  const std::vector<Received> got = p.fake.received_of(wire::kTypeStatsWrite);
  CHECK(got.size() == 3);
  if (got.size() == 3) {
    CHECK(got[0].conn == 1 && got[0].body == a);
    CHECK(got[1].conn == 2 && got[1].body == a);
    CHECK(got[2].conn == 2 && got[2].body == b);
  }
  CHECK(p.client.counters().stats_resent == 1);
}

// A hand-over while the link is down is filed at once (it wakes the reconnect wait) and the reconnect still waits its
// full time; the write goes after the sign-in. Wrong versions: the body kept only in memory until the link is up (lost
// if the game ends first), the hand-over cutting the reconnect wait short.
void StatsHandOverWhileDown() {
  MemOutbox box;
  Pair p;
  CHECK(p.Up([&](ClientConfig* cfg) { cfg->outbox = &box; cfg->reconnect_ms = {1500, 1500, 1500, 1500}; }));
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.link() == Client::Link::kDown; }, 2000));
  const auto t0 = Clock::now();
  const Bytes c = StatsBody(0x71);
  CHECK(p.client.QueueStatsWrite(c));
  CHECK(WaitFor([&] { return box.Size() == 1; }, 300));
  while (MsSince(t0) < 1000) Sleep(5);
  CHECK(p.fake.connections() == 1);
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeStatsWrite) == 1 && box.Size() == 0; }, 3000));
  CHECK(p.fake.connections() == 2);
}

// QueueStatsWrite is false once the client thread has ended (REPLACED). Wrong version: accepted and never filed.
void StatsAfterEnd() {
  MemOutbox box;
  Pair p;
  CHECK(p.Up([&](ClientConfig* cfg) { cfg->outbox = &box; }));
  p.fake.Replace();
  CHECK(WaitFor([&] { return !p.client.ThreadRunning(); }, 2000));
  CHECK(!p.client.QueueStatsWrite(StatsBody(0x81)));
  CHECK(box.Size() == 0);
}

// A front record that does not decode (a file from another version) is dropped by its first 16 bytes, counted and
// logged; the next one goes. Wrong versions: the client stuck on it for ever, the junk sent.
void StatsBadFront() {
  MemOutbox box;
  Bytes junk(30, 0x99);
  const Bytes a = StatsBody(0x91);
  box.Put(junk);
  box.Put(a);
  Pair p;
  CHECK(p.Up([&](ClientConfig* cfg) { cfg->outbox = &box; }));
  CHECK(WaitFor([&] { return box.Size() == 0; }, 2000));
  CHECK((StatsSeen(p.fake) == std::vector<Bytes>{a}));
  CHECK(p.client.counters().encode_failures == 1);
  CHECK(p.log.Has("not a stats write"));
}

// Fix round 1, F2 (R135): a hand-over made while the thread is inside a re-sign-in handshake (the fake read HELLO and
// stays silent) is filed within about 100 ms, not at the handshake's end (signin_wait_ms, 3000 here). Wrong version:
// the hand-over waits for the handshake (a process exit then loses it).
void StatsHandOverDuringSignin() {
  MemOutbox box;
  Pair p;
  CHECK(p.Up([&](ClientConfig* cfg) {
    cfg->outbox = &box;
    cfg->reconnect_ms = {100, 100, 100, 100};
    cfg->signin_wait_ms = 3000;
  }));
  p.fake.set_silent_after_hello(true);
  p.fake.CloseConn();
  // precondition: the second connection's HELLO arrived, so the client is inside that handshake's wait
  CHECK(WaitFor([&] { return p.fake.connections() == 2 && p.fake.count_type(wire::kTypeHello) == 2; }, 2000));
  CHECK(p.client.link() == Client::Link::kDown);
  const auto t0 = Clock::now();
  CHECK(p.client.QueueStatsWrite(StatsBody(0xA7)));
  const bool filed = WaitFor([&] { return box.Size() == 1; }, 150);
  CHECK(filed);
  const long long ms = MsSince(t0);
  std::printf(filed ? "note: hand-over during a re-sign-in filed after %lld ms\n"
                    : "note: hand-over during a re-sign-in not filed within %lld ms\n",
              ms);
  CHECK(p.fake.connections() == 2);  // still the same handshake (no new attempt in between)
  p.fake.set_silent_after_hello(false);
}

// Fix round 1, G2: an Append the outbox refuses (full) is counted by the client. Wrong version: dropped silently.
void StatsFullCounted() {
  MemOutbox box;
  for (int i = 0; i < 256; ++i) {
    Bytes b = StatsBody(uint8_t(i));
    b[1] = 0xEE;  // distinct from the write below
    box.Put(b);
  }
  Pair p;
  p.fake.HoldReplies(wire::kTypeAck);  // nothing is acked: the list stays full
  CHECK(p.Up([&](ClientConfig* cfg) { cfg->outbox = &box; }));
  CHECK(p.client.QueueStatsWrite(StatsBody(0xF1)));
  CHECK(WaitFor([&] { return p.client.counters().stats_full == 1; }, 1000));
  CHECK(box.Size() == 256);
}

// ---- Server limits Task 11 (design 5.4b): a first sign-in refused with code 3 keeps retrying ----
// Oracle: the Task 11 brief's Interfaces and rulings SL-T11a..k. The start stays offline: Start returns the refusal at
// once, the thread retries on the reconnect schedule until a WELCOME (room_now(), on_room_now once, the thread ends,
// nothing adopted), a permanent code (1, 2, 4, 5) or Stop. Every wait has a bound; a check of a deferred effect waits
// for it (the WELCOME's effects come in steps: room_now_, the log line, the callback, the thread's end).

// What on_room_now saw. Declared BEFORE the Pair: the client's thread may call it until Pair's destructor joins.
struct RoomNowCalls {
  std::mutex mu;
  std::vector<uint32_t> numbers;
  bool lock_free = false;     // (a) a getter of the client answered from another thread within 200 ms, during the call
  bool closed_first = false;  // (b) the fake saw the client close the room-now connection before the call
  std::future<Client::Link> probe;  // kept here: a held mutex frees after the call; the future then completes

  std::function<void(uint32_t)> Sink() {
    return [this](uint32_t n) {
      std::lock_guard<std::mutex> l(mu);
      numbers.push_back(n);
    };
  }
  // On the client's thread: records the number and probes (a) and (b).
  std::function<void(uint32_t)> Probing(const Client* c, const FakeServer* f) {
    return [this, c, f](uint32_t n) {
      auto fut = std::async(std::launch::async, [c] { return c->link(); });
      const bool was_free = fut.wait_for(std::chrono::milliseconds(1500)) == std::future_status::ready;
      const bool closed = WaitFor([f] { return f->peer_closes() >= 1; }, 1500);
      std::lock_guard<std::mutex> l(mu);
      numbers.push_back(n);
      lock_free = was_free;
      closed_first = closed;
      probe = std::move(fut);
    };
  }
  std::vector<uint32_t> Numbers() {
    std::lock_guard<std::mutex> l(mu);
    return numbers;
  }
  bool LockFree() {
    std::lock_guard<std::mutex> l(mu);
    return lock_free;
  }
  bool ClosedFirst() {
    std::lock_guard<std::mutex> l(mu);
    return closed_first;
  }
  void WaitProbe() {  // bounded: the probe's getter returns once the client's mutex is free
    std::lock_guard<std::mutex> l(mu);
    if (probe.valid()) probe.wait_for(std::chrono::milliseconds(2000));
  }
};

// Every frame the fake recorded (on connection `conn`, or on any with 0) is a HELLO or a SIGNIN.
bool OnlyHelloSignin(const FakeServer& f, int conn = 0) {
  for (const auto& r : f.received())
    if ((conn == 0 || r.conn == conn) && r.type != wire::kTypeHello && r.type != wire::kTypeSignin) return false;
  return true;
}

// Unchanged path: a first sign-in refused with code 2 ends the thread, Start joins it. Wrong version: the retry for
// every refusal.
void FirstRefused2Stops() {
  FakeServer::Options o = FakeOpts();
  o.refuse_signin_code = 2;
  Pair p(o);
  p.Up();
  CHECK(p.first.result == SignIn::Result::kRefused && p.first.refuse_code == 2);
  CHECK(!p.client.ThreadRunning());
  CHECK(p.fake.count_type(wire::kTypeHello) == 1);
  CHECK(!p.client.room_now());
  // Fix round 1 (review M3): the other side of the rule, codes that are neither 3 nor permanent (0, 9) and 2 again
  // through set_refuse_first, end the thread too. Wrong version: the retry for every non-permanent first refusal.
  for (int code : {2, 0, 9}) {
    Pair q;
    q.fake.set_refuse_first(1, uint8_t(code));
    q.Up();
    CHECK(q.first.result == SignIn::Result::kRefused && q.first.refuse_code == code);
    CHECK(!q.client.ThreadRunning());
    CHECK(q.fake.count_type(wire::kTypeHello) == 1);
    CHECK(!q.client.room_now());
  }
}

// Refused 3 twice, then a WELCOME: Start returns the refusal at once; the retry gets the WELCOME, closes the
// connection, reports the number once (after the close, with the client's mutex free) and adopts nothing. Wrong
// versions: Start waits for the retry, the WELCOME adopted (link up, signins, udp ticket), the connection kept open,
// the callback under the lock or before the close, the refusal kept, requests sent on the room-now connection.
void FirstRefused3Retries() {
  RoomNowCalls calls;
  Pair p;
  p.fake.set_refuse_first(2, 3);
  p.Up([&](ClientConfig* c) {
    c->reconnect_ms = {1000, 10, 10, 10};  // first wait 1 s: "1 HELLO at Start's return" (SL-T11g (2))
    c->on_room_now = calls.Probing(&p.client, &p.fake);
  });
  CHECK(p.first.result == SignIn::Result::kRefused && p.first.refuse_code == 3);
  CHECK(p.fake.count_type(wire::kTypeHello) == 1);
  CHECK(p.client.ThreadRunning());
  CHECK(!p.client.room_now());
  CHECK(WaitFor([&] { return !p.client.ThreadRunning(); }, 6000));  // the thread's end comes after the callback
  CHECK(p.client.room_now() == std::optional<uint32_t>(0x010203));
  CHECK(calls.Numbers() == std::vector<uint32_t>{0x010203});
  CHECK(calls.LockFree());
  CHECK(calls.ClosedFirst());
  CHECK(p.client.link() == Client::Link::kDown);
  CHECK(p.client.signins() == 0);
  CHECK(p.client.udp_ticket() == (std::array<uint8_t, 16>{}));
  CHECK(p.client.last_refuse().code == 0 && p.client.last_refuse().text.empty());
  CHECK(p.client.counters().signin_attempts == 2);
  CHECK(p.fake.connections() == 3);
  CHECK(WaitFor([&] { return p.fake.welcomes() == 1; }, 1000));
  CHECK(OnlyHelloSignin(p.fake, 3));
  CHECK(p.log.Has("room for you now (player 66051)"));
  calls.WaitProbe();
}

// Refused 3, then a permanent code: the retry ends with that refusal counted, no WELCOME, no further connection.
// Wrong versions: a permanent code retried, the error not counted, the re-sign-in loop's text.
void RoomNowRetryStopsOnPermanent() {
  for (uint8_t code : {uint8_t(1), uint8_t(2), uint8_t(4), uint8_t(5)}) {
    RoomNowCalls calls;
    Pair p;
    p.fake.set_refuse_first(1, 3);
    p.fake.set_refuse_later_code(code);
    p.Up([&](ClientConfig* c) {
      c->reconnect_ms = {10, 10, 10, 10};
      c->on_room_now = calls.Sink();
    });
    CHECK(p.first.result == SignIn::Result::kRefused && p.first.refuse_code == 3);  // precondition (review M6)
    CHECK(WaitFor([&] { return !p.client.ThreadRunning(); }, 2000));
    CHECK(p.client.last_refuse().code == code);
    CHECK(!p.client.room_now());
    CHECK(calls.Numbers().empty());
    CHECK(p.client.counters().errors == 1);
    Sleep(100);
    CHECK(p.fake.connections() == 2);
    CHECK(p.log.Has("error: sign-in refused with code " + std::to_string(code)));
    CHECK(!p.log.Has("re-sign-in"));
  }
}

// Refused 3, then codes that are neither 3 nor permanent (0, 9): the schedule goes on. Wrong version: every code but 3
// permanent.
void RoomNowRetryOtherCodesGoOn() {
  for (int code : {0, 9}) {
    FakeServer::Options o = FakeOpts();
    o.refuse_later_exact = code;
    RoomNowCalls calls;
    Pair p(o);
    p.fake.set_refuse_first(1, 3);
    p.Up([&](ClientConfig* c) {
      c->reconnect_ms = {10, 10, 10, 10};
      c->on_room_now = calls.Sink();
    });
    CHECK(p.first.result == SignIn::Result::kRefused && p.first.refuse_code == 3);  // precondition (review M6)
    CHECK(WaitFor([&] { return p.fake.connections() >= 4; }, 2000));
    CHECK(p.client.ThreadRunning());
    const Refusal lr = p.client.last_refuse();
    CHECK(lr.code == code && lr.text == "refused");
    CHECK(p.client.counters().errors == 0);
    CHECK(!p.client.room_now());
    p.client.Stop();
  }
}

// Refused 3, then WELCOMEs whose number is not ValidNumber (kBadServer): the schedule goes on to a good WELCOME.
// Wrong versions: a bad number reported or adopted, kBadServer ending the retry.
void RoomNowBadNumber() {
  RoomNowCalls calls;
  Pair p;
  p.fake.set_refuse_first(1, 3);
  p.fake.set_number_later(0x1000001);  // not ValidNumber (WelcomeNumberChecked)
  p.Up([&](ClientConfig* c) {
    c->reconnect_ms = {10, 10, 10, 10};
    c->on_room_now = calls.Sink();
  });
  CHECK(p.first.result == SignIn::Result::kRefused && p.first.refuse_code == 3);  // precondition (review M6)
  CHECK(WaitFor([&] { return p.fake.welcomes() >= 2; }, 2000));  // two bad WELCOMEs sent
  CHECK(p.client.ThreadRunning());
  CHECK(!p.client.room_now());
  CHECK(calls.Numbers().empty());
  CHECK(p.client.link() == Client::Link::kDown);
  p.fake.set_number_later(0x010204);
  CHECK(WaitFor([&] { return !p.client.ThreadRunning(); }, 2000));
  CHECK(p.client.room_now() == std::optional<uint32_t>(0x010204));
  CHECK(calls.Numbers() == std::vector<uint32_t>{0x010204});
}

// The real server's full / address / signing-in refusals are code 3 in place of CHALLENGE: the retry keys on the
// result, not on the stage.
void HelloStageRefused3Retries() {
  FakeServer::Options o = FakeOpts();
  o.refuse_hello_code = 3;
  RoomNowCalls calls;
  Pair p(o);
  p.Up([&](ClientConfig* c) {
    c->reconnect_ms = {10, 10, 10, 10};
    c->on_room_now = calls.Sink();
  });
  CHECK(p.first.result == SignIn::Result::kRefused && p.first.refuse_code == 3);
  CHECK(WaitFor([&] { return p.fake.connections() >= 3; }, 2000));
  CHECK(p.client.ThreadRunning());
  CHECK(p.fake.count_type(wire::kTypeSignin) == 0);
  CHECK(p.client.last_refuse().code == 3);
  CHECK(!p.client.room_now());
  p.client.Stop();
}

// While the room-now retry runs the start is offline: no stats sent or filed, tickets fail, Posts dropped, nothing but
// HELLO and SIGNIN on the wire. Wrong versions: QueueStatsWrite accepting during the retry, the link up.
void RoomNowRetryNoStatsNoTickets() {
  MemOutbox outbox;
  FakeServer::Options o = FakeOpts();
  o.refuse_signin_code = 3;
  Pair p(o);
  p.Up([&](ClientConfig* c) {
    c->outbox = &outbox;
    c->reconnect_ms = {10, 10, 10, 10};
  });
  CHECK(p.first.result == SignIn::Result::kRefused && p.first.refuse_code == 3);  // precondition (review M6)
  CHECK(WaitFor([&] { return p.fake.connections() >= 3; }, 2000));
  CHECK(p.client.ThreadRunning());
  CHECK(!p.client.QueueStatsWrite(StatsBody(1)));
  const uint32_t t = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(WaitFor([&] { return p.client.Ready(t); }, 1000));
  CHECK(p.client.Take(t, nullptr, nullptr) == Client::Poll::kFailed);
  p.client.Post(wire::kTypeRoomSearch, SearchBody());
  CHECK(WaitFor([&] { return p.fake.connections() >= 5; }, 2000));
  CHECK(outbox.All().empty());
  CHECK(p.client.counters().stats_sent == 0);
  CHECK(p.client.signins() == 0);
  CHECK(p.client.link() == Client::Link::kDown);
  CHECK(OnlyHelloSignin(p.fake));
}

// Stop ends the retry within 1 s even inside an 8 s wait. Wrong version: the wait not woken by Stop.
void RoomNowRetryStopIsQuick() {
  FakeServer::Options o = FakeOpts();
  o.refuse_signin_code = 3;
  Pair p(o);
  p.Up([&](ClientConfig* c) { c->reconnect_ms = {8000, 8000, 8000, 8000}; });
  CHECK(p.first.result == SignIn::Result::kRefused && p.first.refuse_code == 3);  // precondition (review M6)
  CHECK(p.client.ThreadRunning());
  Sleep(100);
  const auto t0 = Clock::now();
  p.client.Stop();
  const long long ms = MsSince(t0);
  CHECK(ms < 1000);
  CHECK(!p.client.ThreadRunning());
}

// Fix round 1 (review M2): a room-now WELCOME with NO on_room_now set (production's setting at this commit: "empty =
// none"): room_now() and the log line, the thread ends. Wrong version: the callback called unguarded (bad_function_call
// on the client's thread).
void RoomNowWithoutCallback() {
  std::printf("note: room-now without a callback\n");  // a run marker: a crash past it is this test's
  std::fflush(stdout);
  Pair p;
  p.fake.set_refuse_first(1, 3);
  p.Up([&](ClientConfig* c) { c->reconnect_ms = {10, 10, 10, 10}; });
  CHECK(p.first.result == SignIn::Result::kRefused && p.first.refuse_code == 3);  // precondition
  CHECK(WaitFor([&] { return !p.client.ThreadRunning(); }, 2000));
  CHECK(p.client.room_now() == std::optional<uint32_t>(0x010203));
  CHECK(p.log.Has("room for you now (player 66051)"));
}

// Custom costumes Task 4: initial_catalog is uploaded via CATALOG_SET right after WELCOME on initial sign-in AND
// again on every reconnect, strictly ahead of any subsequent room request.
void CatalogInitialAndReconnect() {
  const std::vector<uint8_t> cat = {0x01, 0x01, 0x00, 0x01, 0x00, 0x08, 0x08, 0x01, 0x01, 0x08};
  Pair p;
  CHECK(p.Up([&](ClientConfig* c) { c->initial_catalog = cat; }));
  // Submit a room search immediately after Start returns: CATALOG_SET must still precede it on the wire.
  uint32_t t = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(WaitFor([&] { return p.client.Ready(t); }, 1500));
  uint8_t ty = 0;
  std::vector<uint8_t> body;
  CHECK(p.client.Take(t, &ty, &body) == Client::Poll::kReply && ty == wire::kTypeRoomList);
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeCatalogSet) == 1; }, 1500));
  {
    const auto got = p.fake.received();
    CHECK(got.size() >= 6);
    if (got.size() >= 6) {
      CHECK(got[0].type == wire::kTypeHello && got[1].type == wire::kTypeSignin);
      CHECK(got[2].type == wire::kTypeCatalogSet && got[2].seq == 3 && got[2].conn == 1);
      auto decoded = wire::DecodeCatalogSet(got[2].body);
      CHECK(decoded.has_value() && decoded->catalog == cat);
      CHECK(got[3].type == wire::kTypePromoList && got[3].seq == 4);
      CHECK(got[4].type == wire::kTypeEconomyGet && got[4].seq == 5);
      CHECK(got[5].type == wire::kTypeRoomSearch && got[5].seq == 6);
    }
  }
  CHECK(WaitFor([&] { return p.client.counters().post_replies >= 1; }, 1500));
  CHECK(p.client.counters().late_replies == 0 && p.client.counters().post_nonzero == 0);
  // Lose connection and reconnect: CATALOG_SET is uploaded again right after the new WELCOME.
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeCatalogSet) == 2; }, 1500));
  {
    const auto sets = p.fake.received_of(wire::kTypeCatalogSet);
    CHECK(sets.size() == 2);
    if (sets.size() == 2) {
      CHECK(sets[1].conn == 2 && sets[1].seq == 3);
      auto decoded = wire::DecodeCatalogSet(sets[1].body);
      CHECK(decoded.has_value() && decoded->catalog == cat);
    }
  }
  p.client.Stop();
}

// Custom costumes Task 4: SetLocalCatalog sends a live CATALOG_SET while up, rejects > wire::kMaxCatalog without
// overwriting the stored catalog (counting encode_failures), supports clearing to empty, and sends the latest valid
// catalog on reconnect. Post(kTypeCatalogSet, ...) is also accepted by RequestDecodes.
void CatalogSetLocalLiveAndBounds() {
  const std::vector<uint8_t> cat1 = {0x01, 0x00};
  const std::vector<uint8_t> cat2 = {0x01, 0x01, 0x07, 0x01, 0x00, 0x09, 0x09, 0x01, 0x01, 0x09};
  Pair p;
  CHECK(p.Up());
  CHECK(p.fake.count_type(wire::kTypeCatalogSet) == 0);
  // Live update while connected
  p.client.SetLocalCatalog(cat1);
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeCatalogSet) == 1; }, 1500));
  {
    const auto sets = p.fake.received_of(wire::kTypeCatalogSet);
    auto d = sets.empty() ? std::nullopt : wire::DecodeCatalogSet(sets[0].body);
    CHECK(d.has_value() && d->catalog == cat1);
  }
  // Oversized catalog rejected: encode_failures increments, nothing sent, stored catalog stays cat1.
  const uint32_t ef_before = p.client.counters().encode_failures;
  std::vector<uint8_t> too_big(wire::kMaxCatalog + 1, 0xAB);
  p.client.SetLocalCatalog(too_big);
  CHECK(p.client.counters().encode_failures == ef_before + 1);
  Sleep(100);
  CHECK(p.fake.count_type(wire::kTypeCatalogSet) == 1);
  // Reconnect sends cat1 (proving too_big did not overwrite it).
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeCatalogSet) == 2; }, 1500));
  {
    const auto sets = p.fake.received_of(wire::kTypeCatalogSet);
    auto d = sets.size() >= 2 ? wire::DecodeCatalogSet(sets[1].body) : std::nullopt;
    CHECK(d.has_value() && d->catalog == cat1 && sets[1].conn == 2);
  }
  // Second live update to cat2, then clear to empty: both send live and reconnect sends empty.
  p.client.SetLocalCatalog(cat2);
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeCatalogSet) == 3; }, 1500));
  p.client.SetLocalCatalog({});
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeCatalogSet) == 4; }, 1500));
  {
    const auto sets = p.fake.received_of(wire::kTypeCatalogSet);
    auto d2 = sets.size() >= 3 ? wire::DecodeCatalogSet(sets[2].body) : std::nullopt;
    auto d3 = sets.size() >= 4 ? wire::DecodeCatalogSet(sets[3].body) : std::nullopt;
    CHECK(d2.has_value() && d2->catalog == cat2);
    CHECK(d3.has_value() && d3->catalog.empty());
  }
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.signins() == 3; }, 2000));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeCatalogSet) == 5; }, 1500));
  {
    const auto sets = p.fake.received_of(wire::kTypeCatalogSet);
    auto d4 = sets.size() >= 5 ? wire::DecodeCatalogSet(sets[4].body) : std::nullopt;
    CHECK(d4.has_value() && d4->catalog.empty() && sets[4].conn == 3);
  }
  // Direct Post(kTypeCatalogSet, ...) is valid too.
  p.client.Post(wire::kTypeCatalogSet, wire::Encode(wire::CatalogSet{cat2}));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeCatalogSet) == 6; }, 1500));
  CHECK(p.client.counters().encode_failures == ef_before + 1);
  p.client.Stop();
}

// Custom costumes Task 4: TakeMemberCatalog queues up to kMaxCatalogPushes (64) pushes (separate from kMaxPushes = 16),
// handles a 15-push full-room burst ahead of MEMBERS with 0 drops, drops oldest on the 65th (counting push_drops),
// and treats a malformed wire MEMBER_CATALOG frame as a protocol loss.
void CatalogPushesBounded64() {
  Pair p;
  CHECK(p.Up());
  // Burst of 15 MEMBER_CATALOG pushes + 1 MEMBERS push (full 16-player room join): zero drops.
  wire::Members ms;
  ms.sid = SidOf(0x80);
  ms.verdict = 1;
  wire::Member self;
  self.number = 0x010203;
  self.name = "KASUMI";
  ms.members.push_back(self);
  for (uint32_t i = 1; i <= 15; ++i) {
    wire::MemberCatalog mc;
    mc.sid = SidOf(0x80);
    mc.number = 100 + i;
    mc.catalog = {0x01, 0x00};
    p.fake.PushMemberCatalog(mc);
    wire::Member m;
    m.number = 100 + i;
    m.name = "P" + std::to_string(i);
    ms.members.push_back(m);
  }
  p.fake.PushMembers(ms);
  wire::Members got_m;
  CHECK(WaitFor([&] { return p.client.TakeMembers(&got_m); }, 1500));
  CHECK(got_m.members.size() == 16);
  std::vector<uint32_t> numbers;
  wire::MemberCatalog got_mc;
  while (p.client.TakeMemberCatalog(&got_mc)) numbers.push_back(got_mc.number);
  CHECK(numbers.size() == 15);
  CHECK(numbers.front() == 101 && numbers.back() == 115);
  CHECK(p.client.counters().push_drops == 0);
  // 65 MEMBER_CATALOG pushes: oldest (1) dropped, 2..65 kept (64 total), push_drops == 1.
  for (uint32_t i = 1; i <= 65; ++i) {
    wire::MemberCatalog mc;
    mc.sid = SidOf(0x81);
    mc.number = i;
    mc.catalog = {uint8_t(i)};
    p.fake.PushMemberCatalog(mc);
  }
  CHECK(WaitFor([&] { return p.client.counters().push_drops == 1; }, 1500));
  uint32_t n = 0, first = 0, last = 0;
  while (p.client.TakeMemberCatalog(&got_mc)) {
    if (n == 0) first = got_mc.number;
    last = got_mc.number;
    ++n;
  }
  CHECK(n == 64 && first == 2 && last == 65);
  // Malformed MEMBER_CATALOG wire frame (too short: 3 bytes) closes connection as a loss and reconnects.
  p.fake.SendFrame(wire::kTypeMemberCatalog, {0x01, 0x02, 0x03});
  CHECK(WaitFor([&] { return p.client.counters().losses == 1; }, 1500));
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
  p.client.Stop();
}

// Final review polish: oversize ClientConfig::initial_catalog (> wire::kMaxCatalog) increments encode_failures,
// logs the refusal, clears cleanly (sends no CATALOG_SET on initial sign-in or reconnect), and still allows a valid
// SetLocalCatalog afterwards.
void CatalogInitialOversizeCleared() {
  Pair p;
  const Bytes oversize(wire::kMaxCatalog + 1, 0x5A);
  CHECK(p.Up([&](ClientConfig* cfg) { cfg->initial_catalog = oversize; }));
  CHECK(p.client.counters().encode_failures == 1);
  CHECK(p.log.Has("initial catalog over limit"));
  // Wait for a round-trip request to prove no CATALOG_SET was sent on initial sign-in.
  const uint32_t t1 = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(t1 != 0);
  uint8_t ty = 0;
  Bytes rbody;
  CHECK(WaitFor([&] { return p.client.Ready(t1); }, 1500));
  CHECK(p.client.Take(t1, &ty, &rbody) == Client::Poll::kReply && ty == wire::kTypeRoomList);
  CHECK(p.fake.count_type(wire::kTypeCatalogSet) == 0);
  // Reconnect also sends no CATALOG_SET because initial_catalog was cleared.
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
  const uint32_t t2 = p.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(t2 != 0);
  CHECK(WaitFor([&] { return p.client.Ready(t2); }, 1500));
  CHECK(p.client.Take(t2, &ty, &rbody) == Client::Poll::kReply && ty == wire::kTypeRoomList);
  CHECK(p.fake.count_type(wire::kTypeCatalogSet) == 0);
  // Subsequent valid SetLocalCatalog works normally.
  const Bytes valid = {0x01, 0x01, 0x02, 0x01, 0x00, 0x05, 0x05, 0x01, 0x01, 0x05};
  p.client.SetLocalCatalog(valid);
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypeCatalogSet) == 1; }, 1500));
  {
    const auto sets = p.fake.received_of(wire::kTypeCatalogSet);
    auto d = sets.empty() ? std::nullopt : wire::DecodeCatalogSet(sets[0].body);
    CHECK(d.has_value() && d->catalog == valid);
  }
  CHECK(p.client.counters().encode_failures == 1);
  p.client.Stop();
}

// Server promos: after WELCOME (and reconnect), Client automatically sends PROMO_LIST and invokes on_promos with
// the decoded reply; ClaimPromo sends PROMO_CLAIM and ignores invalid inputs; malformed PROMOS closes as a loss.
void PromosAutoFetchAndClaim() {
  FakeServer::Options o = FakeOpts();
  o.promos.zack_cash_pct = 150;
  wire::PromoItem item;
  item.id = "holiday-2026";
  item.flags = wire::kPromoFlagPopupPending | wire::kPromoFlagLobbyPending;
  item.zack_cash = 50000;
  item.lobby_id = 3;
  item.popup_text = "Happy Holidays!";
  item.nikki_grant_text = "Free lobby!";
  o.promos.items.push_back(item);

  Pair p(o);
  std::mutex promos_mu;
  std::vector<wire::Promos> received_promos;
  CHECK(p.Up([&](ClientConfig* cfg) {
    cfg->on_promos = [&](const wire::Promos& msg) {
      std::lock_guard<std::mutex> l(promos_mu);
      received_promos.push_back(msg);
    };
  }));
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(promos_mu);
    return received_promos.size() == 1;
  }, 1500));
  CHECK(p.fake.count_type(wire::kTypePromoList) == 1);
  {
    std::lock_guard<std::mutex> l(promos_mu);
    CHECK(received_promos.size() == 1);
    if (!received_promos.empty()) {
      CHECK(received_promos[0].zack_cash_pct == 150);
      CHECK(received_promos[0].items.size() == 1);
      if (!received_promos[0].items.empty()) {
        CHECK(received_promos[0].items[0].id == "holiday-2026");
        CHECK(received_promos[0].items[0].zack_cash == 50000);
        CHECK(received_promos[0].items[0].lobby_id == 3);
      }
    }
  }

  // ClaimPromo delivers PromoClaim{"holiday-2026", kPromoStagePopup (1)} to the fake server.
  p.client.ClaimPromo("holiday-2026", wire::kPromoStagePopup);
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypePromoClaim) == 1; }, 1500));
  {
    const auto claims = p.fake.promo_claims();
    CHECK(claims.size() == 1);
    if (!claims.empty()) {
      CHECK(claims[0].id == "holiday-2026");
      CHECK(claims[0].stage == wire::kPromoStagePopup);
    }
  }
  // Invalid ClaimPromo (empty id, invalid stage) does nothing.
  p.client.ClaimPromo("", wire::kPromoStagePopup);
  p.client.ClaimPromo("holiday-2026", 0);
  Sleep(50);
  CHECK(p.fake.count_type(wire::kTypePromoClaim) == 1);

  // Reconnect also sends PROMO_LIST and fires on_promos again.
  wire::Promos updated;
  updated.zack_cash_pct = 200;
  p.fake.set_promos(updated);
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(promos_mu);
    return received_promos.size() == 2;
  }, 1500));
  CHECK(p.fake.count_type(wire::kTypePromoList) == 2);
  {
    std::lock_guard<std::mutex> l(promos_mu);
    CHECK(received_promos.size() == 2 && received_promos[1].zack_cash_pct == 200 &&
          received_promos[1].items.empty());
  }

  // Malformed PROMOS body closes the connection as a loss and reconnects.
  p.fake.SendFrame(wire::kTypePromos, {0x01});  // truncated u16 zack_cash_pct
  CHECK(WaitFor([&] { return p.client.signins() == 3; }, 2000));
  p.client.Stop();
}

// Durable PROMO_CLAIM: claims queued while disconnected or un-ACKed across a drop are delivered on reconnect before
// PROMO_LIST, deduplicated by (id, stage), and cleared once ACKed (StatusOk or StatusInvalid).
void PromosClaimDurableAcrossDisconnect() {
  Pair p;
  CHECK(p.Up([](ClientConfig* cfg) {
    cfg->signin_wait_ms = 500;
    cfg->reconnect_ms = {100, 100, 100, 100};
  }));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypePromoList) == 1; }, 1500));

  // Case 1: ClaimPromo called while disconnected (and duplicated) is delivered once on reconnect before PROMO_LIST.
  p.fake.set_silent_after_hello(true);
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.link() == Client::Link::kDown; }, 1500));
  p.client.ClaimPromo("holiday-2026", wire::kPromoStagePopup);
  p.client.ClaimPromo("holiday-2026", wire::kPromoStagePopup);  // duplicate ignored
  p.fake.set_silent_after_hello(false);
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 3000));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypePromoList) == 2; }, 1500));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypePromoClaim) == 1; }, 1500));
  {
    const auto all = p.fake.received();
    uint32_t claim_seq = 0, list_seq = 0;
    for (const auto& r : all) {
      if (r.conn == 2 && r.type == wire::kTypePromoClaim) claim_seq = r.seq;
      if (r.conn == 2 && r.type == wire::kTypePromoList) list_seq = r.seq;
    }
    CHECK(claim_seq != 0 && list_seq != 0 && claim_seq < list_seq);
    const auto claims = p.fake.promo_claims();
    CHECK(claims.size() == 1 && claims[0].id == "holiday-2026" && claims[0].stage == wire::kPromoStagePopup);
  }
  CHECK(WaitFor([&] { return p.client.counters().post_replies >= 1; }, 1500));

  // Case 2: ClaimPromo sent while connected, but TCP drops before ACK arrives -> resent on reconnect before PROMO_LIST.
  p.fake.set_handler([](const Received& r) -> std::vector<Reply> {
    if (r.type == wire::kTypePromoClaim && r.conn == 2) return {};
    return FakeServer::DefaultReply(r);
  });
  p.client.ClaimPromo("holiday-2026", wire::kPromoStageLobby);
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypePromoClaim) == 2; }, 1500));
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.signins() == 3; }, 3000));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypePromoList) == 3; }, 1500));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypePromoClaim) == 3; }, 1500));
  {
    const auto all = p.fake.received();
    uint32_t claim_seq = 0, list_seq = 0;
    for (const auto& r : all) {
      if (r.conn == 3 && r.type == wire::kTypePromoClaim) claim_seq = r.seq;
      if (r.conn == 3 && r.type == wire::kTypePromoList) list_seq = r.seq;
    }
    CHECK(claim_seq != 0 && list_seq != 0 && claim_seq < list_seq);
  }

  // Case 3: After ACK, a further reconnect does NOT resend already-ACKed claims.
  CHECK(WaitFor([&] { return p.client.counters().post_replies >= 2; }, 1500));
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.signins() == 4; }, 3000));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypePromoList) == 4; }, 1500));
  CHECK(p.fake.count_type(wire::kTypePromoClaim) == 3);
  p.client.Stop();
}

// Task 7: sign-in and reconnect auto-fetch ECONOMY_GET and invoke on_economy_state; unsolicited req == 0 pushes update
// state without counting late_replies; malformed ECONOMY_STATE closes connection as a loss.
void EconomyAutoFetchAndPush() {
  FakeServer::Options o = FakeOpts();
  o.economy_state.zack_cash = 77777;
  o.economy_state.gp_0e = 1200;
  o.economy_state.gp_0f = 3400;
  o.economy_state.reset_epoch = 4;

  Pair p(o);
  std::mutex emu;
  std::vector<wire::EconomyState> seen;
  CHECK(p.Up([&](ClientConfig* cfg) {
    cfg->reconnect_ms = {100, 100, 100, 100};
    cfg->on_economy_state = [&](const wire::EconomyState& st) {
      std::lock_guard<std::mutex> l(emu);
      seen.push_back(st);
    };
  }));
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(emu);
    return seen.size() == 1;
  }, 1500));
  CHECK(p.fake.count_type(wire::kTypeEconomyGet) == 1);
  {
    std::lock_guard<std::mutex> l(emu);
    CHECK(seen[0].req == 4 && seen[0].zack_cash == 77777 && seen[0].gp_0e == 1200 && seen[0].gp_0f == 3400 &&
          seen[0].reset_epoch == 4);
  }
  CHECK(WaitFor([&] { return p.client.counters().post_replies >= 1; }, 1500));
  CHECK(p.client.counters().late_replies == 0 && p.client.counters().post_nonzero == 0);

  // Unsolicited ECONOMY_STATE push (req == 0).
  wire::EconomyState push = FakeServer::DefaultEconomyState();
  push.req = 0;
  push.zack_cash = 99999;
  p.fake.PushEconomyState(push);
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(emu);
    return seen.size() == 2;
  }, 1500));
  {
    std::lock_guard<std::mutex> l(emu);
    CHECK(seen[1].req == 0 && seen[1].zack_cash == 99999);
  }
  CHECK(p.client.counters().late_replies == 0 && p.client.counters().losses == 0);

  // Reconnect also sends ECONOMY_GET.
  wire::EconomyState next = FakeServer::DefaultEconomyState();
  next.zack_cash = 55555;
  p.fake.set_economy_state(next);
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(emu);
    return seen.size() == 3;
  }, 1500));
  CHECK(p.fake.count_type(wire::kTypeEconomyGet) == 2);
  {
    std::lock_guard<std::mutex> l(emu);
    CHECK(seen[2].zack_cash == 55555);
  }

  // Malformed ECONOMY_STATE closes as a loss.
  p.fake.SendFrame(wire::kTypeEconomyState, {0x01, 0x02});
  CHECK(WaitFor([&] { return p.client.signins() == 3; }, 2000));
  CHECK(p.client.counters().losses >= 1);
  p.client.Stop();
}

// Task 7: SyncEconomyBuy and SyncEconomyMilestone match strictly by req == seq, ignore unrelated req == 0 pushes,
// return std::nullopt on ACK refusal/rate, return std::nullopt on timeout, and fail immediately on disconnect / Stop.
void SyncEconomyBuyAndMilestone() {
  FakeServer::Options o = FakeOpts();
  o.economy_state.zack_cash = 50000;
  Pair p(o);
  std::mutex emu;
  std::vector<wire::EconomyState> callbacks;
  CHECK(p.Up([&](ClientConfig* cfg) {
    cfg->reconnect_ms = {100, 100, 100, 100};
    cfg->on_economy_state = [&](const wire::EconomyState& st) {
      std::lock_guard<std::mutex> l(emu);
      callbacks.push_back(st);
    };
  }));
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(emu);
    return callbacks.size() == 1;
  }, 1500));

  // Unrelated req == 0 push arrives while ECONOMY_STATE reply is held: must NOT satisfy SyncEconomyBuy!
  p.fake.HoldReplies(wire::kTypeEconomyState);
  std::optional<wire::EconomyState> buy_out;
  std::thread th([&] {
    wire::EconomyBuy req;
    req.cost = 1500;
    req.is_free_starter = 0;
    req.owned_z = {0x78, 0x9c, 0x03, 0x00, 0x00, 0x00, 0x00, 0x01};
    buy_out = p.client.SyncEconomyBuy(req);
  });
  CHECK(WaitFor([&] { return p.fake.held_count(wire::kTypeEconomyState) == 1; }, 1500));
  wire::EconomyState bogus_push = FakeServer::DefaultEconomyState();
  bogus_push.req = 0;
  bogus_push.zack_cash = 123;
  p.fake.PushEconomyState(bogus_push);
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(emu);
    return callbacks.size() == 2;
  }, 1500));
  Sleep(50);
  p.fake.ReleaseReplies(wire::kTypeEconomyState);
  th.join();
  CHECK(buy_out.has_value() && buy_out->zack_cash == 48500 && buy_out->req != 0);

  // Refused (ACK status 2) and rate-limited (ACK status 7) return std::nullopt.
  p.fake.AckNext(wire::kTypeEconomyBuy, 2);
  auto refused = p.client.SyncEconomyBuy(wire::EconomyBuy{100, 0, {1, 2, 3}}, std::chrono::milliseconds(1500));
  CHECK(!refused.has_value());
  p.fake.AckNext(wire::kTypeEconomyBuy, 7);
  auto rated = p.client.SyncEconomyBuy(wire::EconomyBuy{100, 0, {1, 2, 3}}, std::chrono::milliseconds(1500));
  CHECK(!rated.has_value());

  // Timeout bounds wait cleanly and releases slot.
  p.fake.HoldReplies(wire::kTypeEconomyState);
  auto t0 = Clock::now();
  auto timed_out = p.client.SyncEconomyBuy(wire::EconomyBuy{10, 0, {1, 2}}, std::chrono::milliseconds(120));
  long long elapsed = MsSince(t0);
  CHECK(!timed_out.has_value());
  CHECK(elapsed >= 100 && elapsed < 1000);
  p.fake.ReleaseReplies(wire::kTypeEconomyState);

  // SyncEconomyMilestone success and ACK refusal.
  wire::EconomyMilestone ms;
  ms.owned_z = {0xAA, 0xBB, 0xCC};
  auto ms_ok = p.client.SyncEconomyMilestone(ms);
  CHECK(ms_ok.has_value() && ms_ok->owned_z == ms.owned_z);
  p.fake.AckNext(wire::kTypeEconomyMilestone, 2);
  CHECK(!p.client.SyncEconomyMilestone(ms, std::chrono::milliseconds(1500)).has_value());

  // Invalid oversize blob returns std::nullopt and bumps encode_failures.
  wire::EconomyBuy too_big;
  too_big.owned_z.resize(wire::kMaxEconomyBlob + 1u, 0x11);
  const uint32_t ef0 = p.client.counters().encode_failures;
  CHECK(!p.client.SyncEconomyBuy(too_big, std::chrono::milliseconds(500)).has_value());
  CHECK(p.client.counters().encode_failures == ef0 + 1);

  // TCP disconnect wakes and fails SyncEconomyBuy immediately without waiting for timeout.
  p.fake.HoldReplies(wire::kTypeEconomyState);
  std::optional<wire::EconomyState> drop_out;
  auto td0 = Clock::now();
  std::thread th_drop([&] {
    drop_out = p.client.SyncEconomyBuy(wire::EconomyBuy{10, 0, {1}}, std::chrono::milliseconds(3000));
  });
  CHECK(WaitFor([&] { return p.fake.held_count(wire::kTypeEconomyState) == 1; }, 1500));
  size_t cb_before_reconnect = 0;
  {
    std::lock_guard<std::mutex> l(emu);
    cb_before_reconnect = callbacks.size();
  }
  p.fake.CloseConn();
  th_drop.join();
  CHECK(!drop_out.has_value() && MsSince(td0) < 1500);
  p.fake.ReleaseReplies(wire::kTypeEconomyState);

  // Reconnect works cleanly, then Stop() mid-wait wakes waiter without deadlock.
  // Wait for the reconnect's auto ECONOMY_GET reply to complete before holding ECONOMY_STATE,
  // otherwise HoldReplies can catch both the auto-get reply and SyncEconomyMilestone (held_count == 2).
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(emu);
    return callbacks.size() > cb_before_reconnect;
  }, 1500));
  p.fake.HoldReplies(wire::kTypeEconomyState);
  std::optional<wire::EconomyState> stop_out;
  auto ts0 = Clock::now();
  std::thread th_stop([&] {
    stop_out = p.client.SyncEconomyMilestone(wire::EconomyMilestone{{1, 2}}, std::chrono::milliseconds(3000));
  });
  CHECK(WaitFor([&] { return p.fake.held_count(wire::kTypeEconomyState) == 1; }, 1500));
  p.client.Stop();
  th_stop.join();
  CHECK(!stop_out.has_value() && MsSince(ts0) < 1500);
}

// Task 7: SendMatchStart, SendMatchResult, SendRoomBonusClaim, SendEconomyMigrate, SendEconomyEquip, and bounded
// MATCH_SETTLED delivery (queue AND callback).
void MatchAttestationAndSettled() {
  {
    Pair p;
    CHECK(p.Up());
    wire::MatchStart ms;
    ms.sid = SidOf(9);
    ms.match_seq = 7;
    ms.track = 1;
    ms.mode = 2;
    ms.rounds = 3;
    ms.team_a = {0x0009000000010203ull};
    ms.team_b = {0x0009000000010204ull};
    CHECK(p.client.SendMatchStart(ms));
    wire::MatchStartEx msx;
    msx.sid = SidOf(9);
    msx.match_seq = 8;
    msx.track = 0;
    msx.mode = 0;
    msx.rounds = 2;
    msx.team_a = {0x0009000000010203ull};
    msx.team_b = {0x0009000000010204ull};
    msx.flags = wire::kMatchStartFlagUnrankedAlpha;
    CHECK(p.client.SendMatchStartEx(msx));
    CHECK(p.client.SendMatchResult(wire::MatchResult{SidOf(9), 7, wire::kMatchOutcomeTeamAWin}));
    CHECK(p.client.SendRoomBonusClaim(wire::RoomBonusClaim{SidOf(9), 0, 1, 2}));
    wire::EconomyMigrate mig;
    mig.zack_cash = 25000;
    mig.playtime_sec = 3600;
    mig.milestone_sec = 1800;
    mig.owned_z = {1, 2, 3};
    mig.equip_z = {4, 5, 6};
    CHECK(p.client.SendEconomyMigrate(mig));
    CHECK(p.client.SendEconomyEquip(wire::EconomyEquip{{7, 8, 9}}));

    CHECK(WaitFor([&] {
      return p.fake.count_type(wire::kTypeMatchStart) == 1 && p.fake.count_type(wire::kTypeMatchStartEx) == 1 &&
             p.fake.count_type(wire::kTypeMatchResult) == 1 && p.fake.count_type(wire::kTypeRoomBonusClaim) == 1 &&
             p.fake.count_type(wire::kTypeEconomyMigrate) == 1 && p.fake.count_type(wire::kTypeEconomyEquip) == 1;
    }, 1500));

    auto dms = wire::DecodeMatchStart(LastOf(p.fake, wire::kTypeMatchStart).body);
    CHECK(dms && dms->sid == SidOf(9) && dms->match_seq == 7 && dms->team_a == ms.team_a && dms->team_b == ms.team_b);
    auto dmsx = wire::DecodeMatchStartEx(LastOf(p.fake, wire::kTypeMatchStartEx).body);
    CHECK(dmsx && dmsx->sid == SidOf(9) && dmsx->match_seq == 8 && dmsx->flags == wire::kMatchStartFlagUnrankedAlpha &&
          dmsx->team_a == msx.team_a && dmsx->team_b == msx.team_b);
    auto dmr = wire::DecodeMatchResult(LastOf(p.fake, wire::kTypeMatchResult).body);
    CHECK(dmr && dmr->sid == SidOf(9) && dmr->match_seq == 7 && dmr->outcome == wire::kMatchOutcomeTeamAWin);
    auto drb = wire::DecodeRoomBonusClaim(LastOf(p.fake, wire::kTypeRoomBonusClaim).body);
    CHECK(drb && drb->sid == SidOf(9) && drb->mode == 1 && drb->rounds == 2);
    auto deq = wire::DecodeEconomyEquip(LastOf(p.fake, wire::kTypeEconomyEquip).body);
    CHECK(deq && deq->equip_z == (std::vector<uint8_t>{7, 8, 9}));

    // Unsolicited MATCH_SETTLED pushes queue cleanly and stay bounded at kMaxPushes.
    for (uint32_t i = 1; i <= Client::kMaxPushes + 2; ++i) {
      wire::MatchSettled s;
      s.sid = SidOf(9);
      s.match_seq = i;
      s.track = 1;
      s.status = wire::kMatchStatusSettled;
      s.new_gp = 10000 + int64_t(i);
      s.gp_delta = 10;
      s.new_cash = 20000 + i;
      s.cash_delta = 500;
      p.fake.PushMatchSettled(s);
    }
    CHECK(WaitFor([&] { return p.client.counters().push_drops == 2; }, 1500));
    wire::MatchSettled popped;
    std::vector<uint32_t> seqs;
    while (p.client.TakeMatchSettled(&popped)) seqs.push_back(popped.match_seq);
    CHECK(seqs.size() == Client::kMaxPushes && seqs.front() == 3 && seqs.back() == Client::kMaxPushes + 2);
    p.client.Stop();
  }

  // Callback path + malformed MATCH_SETTLED closes as a loss.
  Pair p;
  std::mutex mmu;
  std::vector<wire::MatchSettled> via_cb;
  CHECK(p.Up([&](ClientConfig* cfg) {
    cfg->reconnect_ms = {100, 100, 100, 100};
    cfg->on_match_settled = [&](const wire::MatchSettled& s) {
      std::lock_guard<std::mutex> l(mmu);
      via_cb.push_back(s);
    };
  }));
  wire::MatchSettled settled;
  settled.sid = SidOf(5);
  settled.match_seq = 12;
  settled.new_gp = 9876;
  settled.gp_delta = -24;
  settled.new_cash = 1500;
  settled.cash_delta = 250;
  p.fake.PushMatchSettled(settled);
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(mmu);
    return via_cb.size() == 1;
  }, 1500));
  {
    std::lock_guard<std::mutex> l(mmu);
    CHECK(via_cb[0].match_seq == 12 && via_cb[0].new_gp == 9876 && via_cb[0].gp_delta == -24);
  }
  CHECK(p.client.counters().push_drops == 0);
  p.fake.SendFrame(wire::kTypeMatchSettled, {0x01, 0x02});
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
  p.client.Stop();
}

// Task 7: SendPromoClaim(id, stage, lobby_id) carries lobby_id; SyncPromoClaim returns true on ACK 0 (and receives
// follow-up ECONOMY_STATE push), false on ACK 2 or disconnect/timeout.
void PromoClaimLobbyAndSync() {
  FakeServer::Options o = FakeOpts();
  o.promo_claim_pushes_economy = true;
  o.economy_state.zack_cash = 33333;
  Pair p(o);
  std::mutex emu;
  std::vector<wire::EconomyState> seen;
  CHECK(p.Up([&](ClientConfig* cfg) {
    cfg->reconnect_ms = {100, 100, 100, 100};
    cfg->on_economy_state = [&](const wire::EconomyState& st) {
      std::lock_guard<std::mutex> l(emu);
      seen.push_back(st);
    };
  }));
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(emu);
    return seen.size() == 1;
  }, 1500));

  p.client.SendPromoClaim("async-promo", wire::kPromoStageLobby, 5);
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypePromoClaim) == 1; }, 1500));
  const auto claims = p.fake.promo_claims();
  CHECK(claims.size() == 1 && claims[0].id == "async-promo" && claims[0].stage == wire::kPromoStageLobby &&
        claims[0].lobby_id == 5);
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(emu);
    return seen.size() == 2;
  }, 1500));

  // SyncPromoClaim success + follow-up push.
  CHECK(p.client.SyncPromoClaim("sync-promo", wire::kPromoStageLobby, 7));
  CHECK(WaitFor([&] { return p.fake.promo_claims().size() == 2; }, 1500));
  CHECK(p.fake.promo_claims()[1].lobby_id == 7);
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(emu);
    return seen.size() == 3;
  }, 1500));

  // SyncPromoClaim returns false on ACK 2.
  p.fake.AckNext(wire::kTypePromoClaim, 2);
  CHECK(!p.client.SyncPromoClaim("bad-promo", wire::kPromoStageLobby, 2, std::chrono::milliseconds(1500)));

  // SyncPromoClaim wakes immediately on disconnect.
  p.fake.HoldReplies(wire::kTypeAck);
  bool res = true;
  auto t0 = Clock::now();
  std::thread th([&] {
    res = p.client.SyncPromoClaim("drop-promo", wire::kPromoStageLobby, 3, std::chrono::milliseconds(3000));
  });
  CHECK(WaitFor([&] { return p.fake.held_count(wire::kTypeAck) == 1; }, 1500));
  p.fake.CloseConn();
  th.join();
  CHECK(!res && MsSince(t0) < 1500);
  p.fake.ReleaseReplies(wire::kTypeAck);
  p.client.Stop();
}

// Task 5: SendPromoPresentClaim round-trips against FakeServer (ACK 0 + pushed ECONOMY_STATE, silent empty owned_z,
// ACK 2 refusal, invalid body rejection, and immediate wake on TCP disconnect).
void PromoPresentClaimRoundTrip() {
  FakeServer::Options o = FakeOpts();
  o.economy_state.zack_cash = 42000;
  Pair p(o);
  std::mutex emu;
  std::vector<wire::EconomyState> seen;
  CHECK(p.Up([&](ClientConfig* cfg) {
    cfg->reconnect_ms = {100, 100, 100, 100};
    cfg->on_economy_state = [&](const wire::EconomyState& st) {
      std::lock_guard<std::mutex> l(emu);
      seen.push_back(st);
    };
  }));
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(emu);
    return seen.size() == 1;
  }, 1500));

  // 1. ACK 0 + pushed ECONOMY_STATE with updated owned_z.
  wire::PromoPresentClaim req;
  req.id = "holiday-gift-2026";
  req.owned_z = {0x78, 0x9c, 0x03, 0x00, 0x00, 0x00, 0x00, 0x01};
  CHECK(p.client.SendPromoPresentClaim(req));
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(emu);
    return seen.size() == 2;
  }, 1500));
  {
    const auto claims = p.fake.promo_present_claims();
    CHECK(claims.size() == 1 && claims[0].id == "holiday-gift-2026" && claims[0].owned_z == req.owned_z);
    std::lock_guard<std::mutex> l(emu);
    CHECK(seen[1].req == 0 && seen[1].owned_z == req.owned_z);
  }

  // 2. Silent claim (empty owned_z) also succeeds and receives pushed ECONOMY_STATE.
  CHECK(p.client.SendPromoPresentClaim(wire::PromoPresentClaim{"holiday-gift-2026", {}}));
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(emu);
    return seen.size() == 3;
  }, 1500));
  {
    const auto claims = p.fake.promo_present_claims();
    CHECK(claims.size() == 2 && claims[1].id == "holiday-gift-2026" && claims[1].owned_z.empty());
  }

  // 3. Refusal (ACK 2) returns false and does NOT push ECONOMY_STATE.
  p.fake.AckNext(wire::kTypePromoPresentClaim, 2);
  CHECK(!p.client.SendPromoPresentClaim(req, std::chrono::milliseconds(1500)));
  Sleep(50);
  {
    std::lock_guard<std::mutex> l(emu);
    CHECK(seen.size() == 3);
  }

  // 4. Invalid empty id is rejected locally and bumps encode_failures.
  const uint32_t ef0 = p.client.counters().encode_failures;
  CHECK(!p.client.SendPromoPresentClaim(wire::PromoPresentClaim{"", {}}, std::chrono::milliseconds(500)));
  CHECK(p.client.counters().encode_failures == ef0 + 1);

  // 5. TCP disconnect wakes and fails SendPromoPresentClaim immediately.
  p.fake.HoldReplies(wire::kTypeAck);
  bool drop_res = true;
  auto t0 = Clock::now();
  std::thread th([&] {
    drop_res = p.client.SendPromoPresentClaim(req, std::chrono::milliseconds(3000));
  });
  CHECK(WaitFor([&] { return p.fake.held_count(wire::kTypeAck) == 1; }, 1500));
  p.fake.CloseConn();
  th.join();
  CHECK(!drop_res && MsSince(t0) < 1500);
  p.fake.ReleaseReplies(wire::kTypeAck);
  p.client.Stop();
}

void RoomClaimSubmitAndBadBody() {
  Pair p;
  CHECK(p.Up());
  p.fake.set_handler([](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
    if (r.type == wire::kTypeRoomClaim && wire::DecodeRoomClaim(r.body).has_value()) {
      wire::RoomCreated rc;
      rc.req = r.seq;
      rc.status = 0;
      rc.token.fill(0x5A);
      return {{wire::kTypeRoomCreated, wire::Encode(rc)}};
    }
    return {};
  });
  wire::RoomClaim claim;
  claim.sid = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
  claim.public_slots = 4;
  claim.private_slots = 0;
  const uint32_t t = p.client.Submit(wire::kTypeRoomClaim, wire::Encode(claim));
  CHECK(t != 0);
  CHECK(WaitFor([&] { return p.client.Ready(t); }, 1500));
  uint8_t ty = 0;
  std::vector<uint8_t> resp;
  CHECK(p.client.Take(t, &ty, &resp) == Client::Poll::kReply);
  CHECK(ty == wire::kTypeRoomCreated);
  const auto rc = wire::DecodeRoomCreated(resp);
  CHECK(rc && rc->status == 0 && rc->token[0] == 0x5A);
  // Empty body for ROOM_CLAIM must be rejected by RequestDecodes.
  const uint32_t bad = p.client.Submit(wire::kTypeRoomClaim, {});
  CHECK(bad != 0 && p.client.Ready(bad));
  CHECK(p.client.Take(bad, &ty, &resp) == Client::Poll::kFailed);
  CHECK(p.client.counters().encode_failures >= 1);
  p.client.Stop();
}

// Friends Task 5: when on_friends_state is configured, Client auto-sends FRIENDS_SYNC (empty body) right after
// WELCOME on initial sign-in and every reconnect, firing on_friends_state outside mu_. Ticketed Submit(FRIENDS_SYNC)
// resolves the ticket without firing on_friends_state; malformed FRIENDS_STATE closes the connection as a loss.
void FriendsSyncSentOnSigninAndReconnect() {
  FakeServer::Options o = FakeOpts();
  o.friends_state.privacy_flags = wire::kPrivacyInviteOnlyRooms;
  wire::FriendEntry fe;
  fe.number = 0x020304;
  fe.xuid = 0x0009000000020304ull;
  fe.name = "HAYABUSA";
  fe.flags = wire::kFriendFlagOnline | wire::kFriendFlagSameBuild;
  fe.activity = 1;
  o.friends_state.friends.push_back(fe);
  o.friends_state.incoming.push_back(wire::FriendReqEntry{0x030405, "AYANE"});
  o.friends_state.outgoing.push_back(wire::FriendReqEntry{0x040506, "RYU"});
  wire::FriendInviteEntry inv;
  inv.sid = SidOf(0x33);
  inv.inviter_number = 0x020304;
  inv.inviter_name = "HAYABUSA";
  inv.pub_slots = 2;
  inv.priv_slots = 2;
  inv.filled_pub = 1;
  inv.filled_priv = 0;
  inv.effective_cap = 4;
  inv.expires_s = 120;
  o.friends_state.invites.push_back(inv);

  Pair p(o);
  std::mutex fmu;
  std::vector<wire::FriendsState> seen;
  bool cb_saw_link_up = false;
  CHECK(p.Up([&](ClientConfig* cfg) {
    cfg->reconnect_ms = {100, 100, 100, 100};
    cfg->on_friends_state = [&](const wire::FriendsState& st) {
      // Calling link() inside the callback proves mu_ is not held.
      const bool up = p.client.link() == Client::Link::kUp;
      std::lock_guard<std::mutex> l(fmu);
      cb_saw_link_up = up;
      seen.push_back(st);
    };
  }));
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(fmu);
    return seen.size() == 1;
  }, 1500));
  CHECK(p.fake.count_type(wire::kTypeFriendsSync) == 1);
  CHECK(cb_saw_link_up);
  {
    const auto syncs = p.fake.received_of(wire::kTypeFriendsSync);
    CHECK(syncs.size() == 1 && syncs[0].conn == 1 && syncs[0].body.empty());
  }
  {
    std::lock_guard<std::mutex> l(fmu);
    CHECK(seen.size() == 1);
    if (!seen.empty()) {
      CHECK(seen[0].privacy_flags == wire::kPrivacyInviteOnlyRooms);
      CHECK(seen[0].friends.size() == 1 && seen[0].friends[0].number == 0x020304u &&
            seen[0].friends[0].name == "HAYABUSA");
      CHECK(seen[0].incoming.size() == 1 && seen[0].incoming[0].name == "AYANE");
      CHECK(seen[0].outgoing.size() == 1 && seen[0].outgoing[0].name == "RYU");
      CHECK(seen[0].invites.size() == 1 && seen[0].invites[0].sid == SidOf(0x33) &&
            seen[0].invites[0].expires_s == 120);
    }
  }
  CHECK(p.client.counters().late_replies == 0 && p.client.counters().post_nonzero == 0);

  // Ticketed Submit(FRIENDS_SYNC) resolves the ticket via Take() and does NOT trigger on_friends_state.
  const uint32_t t_sync = p.client.Submit(wire::kTypeFriendsSync, {});
  CHECK(t_sync != 0);
  CHECK(WaitFor([&] { return p.client.Ready(t_sync); }, 1500));
  uint8_t ty = 0;
  std::vector<uint8_t> resp;
  CHECK(p.client.Take(t_sync, &ty, &resp) == Client::Poll::kReply);
  CHECK(ty == wire::kTypeFriendsState);
  auto decoded_sync = wire::DecodeFriendsState(resp);
  CHECK(decoded_sync.has_value() && decoded_sync->friends.size() == 1 &&
        decoded_sync->friends[0].name == "HAYABUSA");
  {
    std::lock_guard<std::mutex> l(fmu);
    CHECK(seen.size() == 1);
  }

  // Reconnect also sends FRIENDS_SYNC and fires on_friends_state again with updated state.
  wire::FriendsState updated;
  updated.privacy_flags = wire::kPrivacyAppearOffline;
  p.fake.set_friends_state(updated);
  p.fake.CloseConn();
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(fmu);
    return seen.size() == 2;
  }, 1500));
  CHECK(p.fake.count_type(wire::kTypeFriendsSync) == 3);  // 1 initial + 1 ticketed + 1 reconnect
  {
    std::lock_guard<std::mutex> l(fmu);
    CHECK(seen.size() == 2 && seen[1].privacy_flags == wire::kPrivacyAppearOffline && seen[1].friends.empty());
  }

  // Malformed FRIENDS_STATE closes the connection as a loss and reconnects.
  p.fake.SendFrame(wire::kTypeFriendsState, {0x01, 0x02});
  CHECK(WaitFor([&] { return p.client.signins() == 3; }, 2000));
  CHECK(p.client.counters().losses >= 2);
  p.client.Stop();
}

// Friends Task 5: Submit+Take for FriendSearch, FriendAction, FriendInvite, RoomLookup; Post for PresenceSet;
// unsolicited pushes 91, 92, 93 dispatched in order outside mu_; silent drop when unset; malformed pushes close as loss.
void FriendsRequestsAndUnsolicitedPushes() {
  FakeServer::Options o = FakeOpts();
  o.friend_search_hits = {wire::FriendSearchHit{0x020304, "HAYABUSA", wire::kFriendRelationNone},
                          wire::FriendSearchHit{0x020305, "HAYATE", wire::kFriendRelationFriend}};
  o.friend_action_result.status = wire::kFriendActionStatusAutoAccepted;
  o.friend_action_result.target_number = 0x020304;
  o.friend_action_result.target_name = "HAYABUSA";
  o.friend_invite_result.status = wire::kFriendInviteStatusOk;
  o.friend_invite_result.sent_count = 1;
  o.room_lookup_result.status = wire::kRoomLookupStatusOk;
  o.room_lookup_result.flags = wire::kLookupFlagHasRoom | wire::kLookupFlagHasInvite;
  o.room_lookup_result.pub_slots = 4;
  o.room_lookup_result.priv_slots = 2;
  o.room_lookup_result.filled_pub = 2;
  o.room_lookup_result.filled_priv = 1;
  o.room_lookup_result.effective_cap = 6;
  wire::RoomEntry re;
  re.sid = SidOf(0x44);
  re.host_number = 0x020304;
  re.filled = 3;
  re.total = 6;
  re.host_rtt_ms = 28;
  re.verdict = 1;
  o.room_lookup_result.room = re;

  Pair p(o);
  std::mutex pmu;
  std::vector<int> order;
  std::vector<wire::FriendPresencePush> presences;
  std::vector<wire::FriendEventPush> events;
  std::vector<wire::FriendInvitePush> invites;
  CHECK(p.Up([&](ClientConfig* cfg) {
    cfg->reconnect_ms = {100, 100, 100, 100};
    cfg->on_friend_presence = [&](const wire::FriendPresencePush& push) {
      CHECK(p.client.link() == Client::Link::kUp);  // proves mu_ is not held
      std::lock_guard<std::mutex> l(pmu);
      order.push_back(91);
      presences.push_back(push);
    };
    cfg->on_friend_event = [&](const wire::FriendEventPush& push) {
      CHECK(p.client.link() == Client::Link::kUp);  // proves mu_ is not held
      std::lock_guard<std::mutex> l(pmu);
      order.push_back(92);
      events.push_back(push);
    };
    cfg->on_friend_invite = [&](const wire::FriendInvitePush& push) {
      CHECK(p.client.link() == Client::Link::kUp);  // proves mu_ is not held
      std::lock_guard<std::mutex> l(pmu);
      order.push_back(93);
      invites.push_back(push);
    };
  }));

  // 1. Submit + Take: FriendSearch, FriendAction, FriendInvite, RoomLookup.
  uint8_t ty = 0;
  std::vector<uint8_t> body;

  const uint32_t t_search = p.client.Submit(wire::kTypeFriendSearch, wire::Encode(wire::FriendSearch{"HAYA"}));
  CHECK(t_search != 0 && WaitFor([&] { return p.client.Ready(t_search); }, 1500));
  CHECK(p.client.Take(t_search, &ty, &body) == Client::Poll::kReply && ty == wire::kTypeFriendSearchResult);
  auto sr = wire::DecodeFriendSearchResult(body);
  CHECK(sr.has_value() && sr->hits.size() == 2 && sr->hits[0].name == "HAYABUSA" &&
        sr->hits[1].relation == wire::kFriendRelationFriend);

  const uint32_t t_action = p.client.Submit(
      wire::kTypeFriendAction,
      wire::Encode(wire::FriendAction{wire::kFriendActionReqByName, 0, "HAYABUSA"}));
  CHECK(t_action != 0 && WaitFor([&] { return p.client.Ready(t_action); }, 1500));
  CHECK(p.client.Take(t_action, &ty, &body) == Client::Poll::kReply && ty == wire::kTypeFriendActionResult);
  auto ar = wire::DecodeFriendActionResult(body);
  CHECK(ar.has_value() && ar->status == wire::kFriendActionStatusAutoAccepted && ar->target_number == 0x020304u &&
        ar->target_name == "HAYABUSA");

  const uint32_t t_invite = p.client.Submit(
      wire::kTypeFriendInvite, wire::Encode(wire::FriendInvite{SidOf(0x44), 0x020304}));
  CHECK(t_invite != 0 && WaitFor([&] { return p.client.Ready(t_invite); }, 1500));
  CHECK(p.client.Take(t_invite, &ty, &body) == Client::Poll::kReply && ty == wire::kTypeFriendInviteResult);
  auto ir = wire::DecodeFriendInviteResult(body);
  CHECK(ir.has_value() && ir->status == wire::kFriendInviteStatusOk && ir->sent_count == 1);

  const uint32_t t_lookup = p.client.Submit(wire::kTypeRoomLookup, wire::Encode(wire::RoomLookup{SidOf(0x44)}));
  CHECK(t_lookup != 0 && WaitFor([&] { return p.client.Ready(t_lookup); }, 1500));
  CHECK(p.client.Take(t_lookup, &ty, &body) == Client::Poll::kReply && ty == wire::kTypeRoomLookupResult);
  auto lr = wire::DecodeRoomLookupResult(body);
  CHECK(lr.has_value() && lr->status == wire::kRoomLookupStatusOk && lr->room.has_value() &&
        lr->room->sid == SidOf(0x44) && lr->effective_cap == 6);

  // Rate-limited friend request still receives ACK 7 via Take().
  p.fake.AckRateNext();
  const uint32_t t_rate = p.client.Submit(wire::kTypeFriendSearch, wire::Encode(wire::FriendSearch{"KA"}));
  CHECK(t_rate != 0 && WaitFor([&] { return p.client.Ready(t_rate); }, 1500));
  CHECK(p.client.Take(t_rate, &ty, &body) == Client::Poll::kReply && ty == wire::kTypeAck);
  auto ack = wire::DecodeAck(body);
  CHECK(ack.has_value() && ack->status == 7);

  // 2. Post: PresenceSet -> FakeServer receives it and replies ACK 0.
  const uint32_t post_before = p.client.counters().post_replies;
  p.client.Post(wire::kTypePresenceSet,
                wire::Encode(wire::PresenceSet{2, wire::kPrivacyAppearOffline | wire::kPrivacyPersistOptions}));
  CHECK(WaitFor([&] { return p.fake.count_type(wire::kTypePresenceSet) == 1; }, 1500));
  auto ps_req = wire::DecodePresenceSet(LastOf(p.fake, wire::kTypePresenceSet).body);
  CHECK(ps_req.has_value() && ps_req->activity == 2 &&
        ps_req->privacy_flags == (wire::kPrivacyAppearOffline | wire::kPrivacyPersistOptions));
  CHECK(WaitFor([&] { return p.client.counters().post_replies > post_before; }, 1500));
  CHECK(p.client.counters().late_replies == 0 && p.client.counters().post_nonzero == 0);

  // 3. Invalid request bodies are rejected before sending and counted in encode_failures.
  const uint32_t ef0 = p.client.counters().encode_failures;
  const uint32_t bad_sync = p.client.Submit(wire::kTypeFriendsSync, {0x01});
  const uint32_t bad_search = p.client.Submit(wire::kTypeFriendSearch, {});
  const uint32_t bad_action = p.client.Submit(wire::kTypeFriendAction, {0x01});
  const uint32_t bad_invite = p.client.Submit(wire::kTypeFriendInvite, {0x01, 0x02});
  const uint32_t bad_lookup = p.client.Submit(wire::kTypeRoomLookup, {0x01});
  p.client.Post(wire::kTypePresenceSet, {0x01});
  CHECK(p.client.Take(bad_sync, &ty, &body) == Client::Poll::kFailed);
  CHECK(p.client.Take(bad_search, &ty, &body) == Client::Poll::kFailed);
  CHECK(p.client.Take(bad_action, &ty, &body) == Client::Poll::kFailed);
  CHECK(p.client.Take(bad_invite, &ty, &body) == Client::Poll::kFailed);
  CHECK(p.client.Take(bad_lookup, &ty, &body) == Client::Poll::kFailed);
  CHECK(p.client.counters().encode_failures == ef0 + 6);

  // 4. Unsolicited pushes 91, 92, 93 fire in order with decoded payloads.
  wire::FriendPresencePush pp;
  pp.entry.number = 0x020304;
  pp.entry.xuid = 0x0009000000020304ull;
  pp.entry.name = "HAYABUSA";
  pp.entry.flags = wire::kFriendFlagOnline | wire::kFriendFlagInRoom;
  pp.entry.activity = 3;
  pp.entry.sid = SidOf(0x44);
  pp.entry.pub_slots = 4;
  pp.entry.effective_cap = 4;
  wire::FriendEventPush ep{wire::kFriendEventReqReceived, 0x030405, "AYANE"};
  wire::FriendInvitePush ip;
  ip.invite.sid = SidOf(0x44);
  ip.invite.inviter_number = 0x020304;
  ip.invite.inviter_name = "HAYABUSA";
  ip.invite.pub_slots = 4;
  ip.invite.priv_slots = 2;
  ip.invite.filled_pub = 1;
  ip.invite.effective_cap = 6;
  ip.invite.expires_s = 90;

  p.fake.PushFriendPresence(pp);
  p.fake.PushFriendEvent(ep);
  p.fake.PushFriendInvite(ip);

  CHECK(WaitFor([&] {
    std::lock_guard<std::mutex> l(pmu);
    return order.size() == 3;
  }, 1500));
  {
    std::lock_guard<std::mutex> l(pmu);
    CHECK((order == std::vector<int>{91, 92, 93}));
    CHECK(presences.size() == 1 && presences[0] == pp);
    CHECK(events.size() == 1 && events[0] == ep);
    CHECK(invites.size() == 1 && invites[0] == ip);
  }
  CHECK(p.client.counters().losses == 0 && p.client.counters().late_replies == 0);

  // 5. Malformed push frames (91, 92, 93) each close the connection as a loss and reconnect.
  p.fake.SendFrame(wire::kTypeFriendPresencePush, {0x01});
  CHECK(WaitFor([&] { return p.client.signins() == 2; }, 2000));
  p.fake.SendFrame(wire::kTypeFriendEventPush, {0x01});
  CHECK(WaitFor([&] { return p.client.signins() == 3; }, 2000));
  p.fake.SendFrame(wire::kTypeFriendInvitePush, {0x01});
  CHECK(WaitFor([&] { return p.client.signins() == 4; }, 2000));
  CHECK(p.client.counters().losses == 3);
  p.client.Stop();

  // 6. When callbacks are unset, valid pushes 91..93 are silently dropped without loss and no auto FRIENDS_SYNC is sent.
  Pair p_unset;
  CHECK(p_unset.Up());
  p_unset.fake.PushFriendPresence(pp);
  p_unset.fake.PushFriendEvent(ep);
  p_unset.fake.PushFriendInvite(ip);
  const uint32_t t_ok = p_unset.client.Submit(wire::kTypeRoomSearch, SearchBody());
  CHECK(t_ok != 0 && WaitFor([&] { return p_unset.client.Ready(t_ok); }, 1500));
  CHECK(p_unset.client.Take(t_ok, &ty, &body) == Client::Poll::kReply && ty == wire::kTypeRoomList);
  CHECK(p_unset.fake.count_type(wire::kTypeFriendsSync) == 0);
  CHECK(p_unset.client.counters().losses == 0 && p_unset.client.link() == Client::Link::kUp);
  p_unset.client.Stop();
}

}  // namespace

int main() {
  auto t0 = Clock::now();
  DefaultsAreThePlans();
  RefuseTextSanitised();
  EmptyHostNoConnection();
  GoodSignIn();
  ServerAddress();
  NameResolvesToIpv4();
  BadChallengeKey();
  ZeroKeyNoConnection();
  WelcomeNumberChecked();
  SilentServerNoAnswer();
  RefusedSignIn();
  SubmitAndTake();
  RequestLimit();
  LateReplyInTime();
  CloseMidRequest();
  ReplacedStops();
  CloseWithoutReplacedReconnects();
  NumberChangeRefused();
  KeepAlivePing();
  ServerPingAnswered();
  PushesKeptAndBounded();
  LargestFrameAccepted();
  ReconnectSchedule();
  ReSigninRefusedStops();
  RecvIdleIsALoss();
  TicketsExpire();
  BadMacIsALoss();
  BadLenIsALoss();
  PostsNeverReachTake();
  BadBodiesNeverSent();
  SubmitWhileDownFails();
  StopWhileIdle();
  RttOnlyLobbyKeepsLink();
  PingOverRateIsLate();
  OldTicketKeepsNewSeq();
  UnknownRefuseCodesRetried();
  RefusalClearedAtWelcome();
  ExpiryArms();
  StatsDefaults();
  StatsQueueRefusals();
  StatsSendAndAck();
  StatsOneInFlight();
  StatsRefused();
  StatsRateLimited();
  StatsNoAckResent();
  StatsResentAfterLoss();
  StatsHandOverWhileDown();
  StatsAfterEnd();
  StatsBadFront();
  StatsHandOverDuringSignin();
  StatsFullCounted();
  FirstRefused2Stops();
  FirstRefused3Retries();
  RoomNowRetryStopsOnPermanent();
  RoomNowRetryOtherCodesGoOn();
  RoomNowBadNumber();
  HelloStageRefused3Retries();
  RoomNowRetryNoStatsNoTickets();
  RoomNowRetryStopIsQuick();
  RoomNowWithoutCallback();
  CatalogInitialAndReconnect();
  CatalogSetLocalLiveAndBounds();
  CatalogPushesBounded64();
  CatalogInitialOversizeCleared();
  PromosAutoFetchAndClaim();
  PromosClaimDurableAcrossDisconnect();
  EconomyAutoFetchAndPush();
  SyncEconomyBuyAndMilestone();
  MatchAttestationAndSettled();
  PromoClaimLobbyAndSync();
  PromoPresentClaimRoundTrip();
  RoomClaimSubmitAndBadBody();
  FriendsSyncSentOnSigninAndReconnect();
  FriendsRequestsAndUnsolicitedPushes();
  std::printf("note: run took %lld ms\n", MsSince(t0));
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
