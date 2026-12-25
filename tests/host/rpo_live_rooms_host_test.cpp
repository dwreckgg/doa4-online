// Host test for the DOA ONLINE rooms through the server (src/retail/rpo_live.h "Rooms", rpo_live.cpp; real online plan
// Task 14), against the fake server (rpo_fake_server.h, 127.0.0.1 port 0 only; its Task 14 room scripting), with the
// real client and the real carrier of an online start (rpo_live AtPostSetup; the carrier on port 0 through
// SetCarrierPortForTest, the client's reconnects at 50 ms through SetReconnectForTest) and an injected millisecond
// clock (SetClockForTest; every OnFrame passes the same value). Built and run by run_rpo_live_rooms_test.bat.
//
// The held requests are driven through the real request queue (rp_async.h Queue::TakeDue with rpo::live::Ready, R83
// (c)), so "due at +5000 and not at +4999, whatever the frame" is the queue's rule over this module's limit. Every
// wall-clock wait is bounded at 500 ms or less (WaitUntil); a fixed sleep is 150 ms or less (QuietMs).
//
// Part 1, the process's values BEFORE any start (#0850). Part 2 the pure pieces. Part 3 the scenarios, each its own
// fake and online start, reset at its end. Expected bytes are written out from WIRE.md (W1 bodies through rpo::wire's
// decoders of what the fake received; W3 addresses literally), never through rpo_live.
//
// Temp folders live under %TEMP%\doa4_rpo_live_rooms_test_<pid>\ and are removed at the end (only what this test made).

#include "rpo_fake_server.h"

#include "../../src/retail/rp_async.h"
#include "../../src/retail/rp_rules.h"
#include "../../src/retail/rp_session.h"
#include "../../src/retail/rpo_addr.h"
#include "../../src/retail/rpo_carrier.h"  // match-wait Task 8a: the carrier's counters
#include "../../src/retail/rpo_conn_type.h"
#include "../../src/retail/rpo_costume_gate.h"  // Task 21: the gate the rooms feed (and R256's made-up table)
#include "../../src/retail/rpo_desync.h"
#include "../../src/retail/rpo_live.h"
#include "../../src/retail/rpo_max_ping.h"
#include "../../src/retail/rpo_net.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <process.h>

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

namespace fs = std::filesystem;
namespace live = doa4::rpo::live;
namespace wire = doa4::rpo::wire;
namespace net = doa4::rpo::net;
namespace async = doa4::rp::async;
namespace session = doa4::rp::session;
using doa4::rp::Switch;
using doa4::rpo::fake::FakeServer;
using Env = std::map<std::string, std::string>;
using Clock = std::chrono::steady_clock;
using Bytes = std::vector<uint8_t>;

static Switch Parsed(const Env& env) {
  return doa4::rp::Parse([&env](const char* name) -> std::string {
    const auto it = env.find(name);
    return it == env.end() ? std::string() : it->second;
  });
}
static std::string Hex(const doa4::rpo::crypto::Key32& k) {
  static const char kHex[] = "0123456789abcdef";
  std::string s;
  for (uint8_t b : k) {
    s += kHex[b >> 4];
    s += kHex[b & 15];
  }
  return s;
}
static Env OnlineEnv(uint16_t port, const doa4::rpo::crypto::Key32& key) {
  return {{"DOA4_RP", "online"}, {"DOA4_RPO_SERVER", "127.0.0.1:" + std::to_string(port)}, {"DOA4_RPO_KEY", Hex(key)}};
}

struct Lines {
  std::mutex mu;
  std::vector<std::string> lines;
  // Task 21 fix round 2 (review F3): called with each line after it is kept, outside mu (a test reaches into the
  // moment rpo_live says its lines, after the rooms mutex is released)
  std::function<void(const std::string&)> hook;
  doa4::rpo::Log Sink() {
    return [this](const std::string& l) {
      std::function<void(const std::string&)> h;
      {
        std::lock_guard<std::mutex> lock(mu);
        lines.push_back(l);
        h = hook;
      }
      if (h) h(l);
    };
  }
  void SetHook(std::function<void(const std::string&)> h) {
    std::lock_guard<std::mutex> lock(mu);
    hook = std::move(h);
  }
  std::vector<std::string> Take() {
    std::lock_guard<std::mutex> lock(mu);
    std::vector<std::string> out;
    out.swap(lines);
    return out;
  }
  bool Holds(const std::string& part) {
    std::lock_guard<std::mutex> lock(mu);
    for (const auto& l : lines) {
      if (l.find(part) != std::string::npos) return true;
    }
    return false;
  }
};
static bool Has(const std::vector<std::string>& lines, const std::string& line) {
  for (const auto& l : lines) {
    if (l == line) return true;
  }
  return false;
}
static bool AnyHolds(const std::vector<std::string>& lines, const std::string& part) {
  for (const auto& l : lines) {
    if (l.find(part) != std::string::npos) return true;
  }
  return false;
}

static bool WaitUntil(const std::function<bool()>& cond, int bound_ms) {
  if (bound_ms > 500) bound_ms = 500;  // the brief's bound on every wall-clock wait
  const Clock::time_point end = Clock::now() + std::chrono::milliseconds(bound_ms);
  while (Clock::now() < end) {
    if (cond()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
  }
  return cond();
}
static void QuietMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms > 150 ? 150 : ms)); }

// The injected clock: every OnFrame passes the value the rooms read.
static std::atomic<uint32_t> g_now{0};
static void At(uint32_t t) { g_now = t; }
static void Frame(uint32_t t) {
  g_now = t;
  live::OnFrame(t);
}

static Lines g_log;
static fs::path g_ud;

namespace gate = doa4::rpo::gate;

// Task 21 (R256): AtPostSetup refuses an online start without a captured costume table: a made-up one (6 each, never
// game bytes). GateFresh also puts the gate's room flag and overlay back to their start (the test seam; the scenarios
// that read the gate call it before their start).
static void SetMadeUpRetailMax() {
  std::array<uint8_t, 25> table{};
  table.fill(6);
  gate::SetRetailMax(gate::CaptureRetailMax(table));
}
static void GateFresh() {
  gate::ResetForTest();
  SetMadeUpRetailMax();
}
// Task 21 fix round 2 (review F4): the gate's log lines name the sid as 16 hex digits.
static std::string SidHex(uint64_t sid) {
  char t[24];
  std::snprintf(t, sizeof t, "%016llx", static_cast<unsigned long long>(sid));
  return t;
}

static bool StartOnline(FakeServer& fake, const Env& extra = {}) {
  live::ResetForTest();
  g_log.Take();
  Env env = OnlineEnv(fake.port(), fake.server_public());
  env.insert(extra.begin(), extra.end());
  const live::StartReport r = live::AtPostSetup(Parsed(env), g_ud, g_log.Sink());
  return r.start == live::Start::kOnline && live::CarrierRunning();
}

static session::CreateRequest HostCreate() {
  session::CreateRequest c;
  c.flags = 0x1;  // host
  c.public_slots = 2;
  c.private_slots = 1;
  return c;
}
static session::CreateRequest JoinCreate() {
  session::CreateRequest c;
  c.flags = 0x0;
  c.public_slots = 2;
  return c;
}
static session::Settings SomeSettings() {
  session::Settings s;
  s.contexts[3] = 2;
  s.properties[0x10000001] = {0, 1, 2, 3};
  return s;
}

static wire::Token Tok77() {
  wire::Token t{};
  t[0] = 0x77;  // the fake's ROOM_CREATED / ROOM_JOINED token
  return t;
}
static wire::Member M(uint32_t n, const std::string& name, uint8_t flags) {
  wire::Member m;
  m.number = n;
  m.xuid = 0x0009000000000000ull + n;
  m.name = name;
  m.flags = flags;
  return m;
}

static constexpr uint64_t kRoomSid = 0x8011223344556677ull;  // a host's room for the joiner scenarios
static constexpr uint32_t kHostNumber = 0x0A0B0C;
// WIRE.md W3 for player 0x0A0B0C, written out
static const uint8_t kHostXn[36] = {0x0A, 0x0A, 0x0B, 0x0C, 0x0A, 0x0A, 0x0B, 0x0C, 0x03, 0xE8, 0x02, 0x44,
                                    0x34, 0x0A, 0x0B, 0x0C, 0x00, 0x0A, 0x0B, 0x0C, 0,    0,    0,    0,
                                    0,    0,    0,    0,    0,    0,    0,    0,    0x01, 0,    0,    0};

// A held game request through the real queue: added, taken by TakeDue(frame, now, Ready).
struct Q {
  async::Queue q;
  async::Request Add(uint32_t ticket, uint32_t overlapped) {
    async::Request r;
    r.overlapped = overlapped;
    r.app = 0xFB;
    r.message = 0x000B0010;
    r.held = ticket;
    r.held_until_ms = live::HeldUntil(ticket);
    std::optional<async::Request> dropped;
    q.Add(r, &dropped);
    return r;
  }
  std::vector<async::Request> Due(uint32_t frame, uint32_t now) {
    return q.TakeDue(frame, now, [](uint32_t t) { return live::Ready(t); });
  }
};

// ---- part 1: before any start ----
static void InitialValues() {
  CHECK(live::CurrentSid() == 0 && !live::Hosting() && !live::CurrentMembers().has_value());
  CHECK(!live::CreateAlpha152() && !live::CurrentRoomAlpha152() && !live::RoomHasAlpha152(kRoomSid));
  const live::RoomCounters c = live::Counters();
  CHECK(c.late_deleted == 0 && c.expired == 0 && c.heartbeats == 0 && c.set_tickets == 0 && c.rtt_reports == 0);
  CHECK(!live::Ready(1) && live::BeginSearch() == 0 && live::HeldUntil(1) == 0);
  CHECK(live::FinishCreate(1) == live::kRefusedResult && live::FinishJoin(1) == live::kRefusedResult);
  live::OnFrame(5);  // no start: nothing happens, nothing throws
  CHECK(live::Counters().heartbeats == 0);
  CHECK(!gate::RetailOnly() && !gate::RetailMaxCaptured());  // Task 21: the gate's own initial values (no reset yet)
  // match-wait Task 8b: the test switch is off: an end ack (25 bytes, type 9, frame word -4) is refused as any datagram
  // without a carrier, not lost with a true
  Bytes ack(25, 0);
  ack[2] = 9;
  ack[21] = ack[22] = ack[23] = 0xFF;
  ack[24] = 0xFC;
  CHECK(!live::GamePort().Send(kHostNumber, ack));
}

// ---- part 2: the pure pieces ----
static void Pure() {
  CHECK(live::kRefusedResult == async::kRefused && live::kRefusedResult == 0x80004005u);
  CHECK(live::kHoldMs == 5000 && live::kExpireMs == 8000 && live::kHeartbeatMs == 5000 && live::kRejoinMs == 5000);
  CHECK(live::kMaxRooms == 25);
  {  // the sid on the wire: the XNKID big-endian
    const wire::Sid b = live::SidBytes(0x8011223344556677ull);
    CHECK(b[0] == 0x80 && b[1] == 0x11 && b[7] == 0x77 && live::SidValue(b) == 0x8011223344556677ull);
  }
  {  // the reported messages
    CHECK(live::ReportTypeFor(0x000B0011) == std::optional<uint8_t>(wire::kTypeRoomDelete));
    CHECK(live::ReportTypeFor(0x000B0013) == std::optional<uint8_t>(wire::kTypeRoomLeave));
    CHECK(live::ReportTypeFor(0x000B0014) == std::optional<uint8_t>(wire::kTypeRoomStart));
    CHECK(live::ReportTypeFor(0x000B0015) == std::optional<uint8_t>(wire::kTypeRoomEnd));
    for (uint32_t m : {0x000B0010u, 0x000B0012u, 0x000B0016u, 0x000B0018u}) CHECK(!live::ReportTypeFor(m).has_value());
  }
  {  // rp_meet's record rules
    CHECK(live::RecordFollowsMeetRules({{"host", "3"}, {"a_1", ""}}));
    CHECK(!live::RecordFollowsMeetRules({{"_session", "1"}}));
    CHECK(!live::RecordFollowsMeetRules({{"Host", "3"}}));
    CHECK(!live::RecordFollowsMeetRules({{"host", std::string("3\n")}}));
    CHECK(!live::RecordFollowsMeetRules({{"host", std::string(1, char(0x7F))}}));
    CHECK(!live::RecordFollowsMeetRules({{std::string(33, 'a'), "1"}}));
    CHECK(live::RecordFollowsMeetRules({{std::string(32, 'a'), std::string(8192, 'x')}}));
    CHECK(!live::RecordFollowsMeetRules({{"k", std::string(8193, 'x')}}));
    doa4::rp::meet::Record many;
    for (int i = 0; i < 64; ++i) many["k" + std::to_string(i)] = "v";
    CHECK(live::RecordFollowsMeetRules(many));
    many["k64"] = "v";
    CHECK(!live::RecordFollowsMeetRules(many));
  }
  {  // R81 / R83 (b): a held request never asks again; an unheld one while the message asks and below 3 retries
    async::Request r;
    CHECK(live::MayAskAgain(r, true) && !live::MayAskAgain(r, false));
    r.retries = async::kMaxRetries - 1;
    CHECK(live::MayAskAgain(r, true));
    r.retries = async::kMaxRetries;
    CHECK(!live::MayAskAgain(r, true));
    r.retries = 0;
    r.held = 7;
    CHECK(!live::MayAskAgain(r, true));
  }
}

// ---- part 3: the scenarios ----

// The create is completed with success only after ROOM_CREATED; the queue does not hand it over before (R83 (c)).
static void CreateAnsweredLater() {
  FakeServer fake({});
  CHECK(fake.Start());
  fake.HoldReplies(wire::kTypeRoomCreated);
  CHECK(StartOnline(fake));
  At(1000);
  const session::Settings settings = SomeSettings();
  const live::CreateCall call = live::BeginGameCreate(HostCreate(), std::nullopt, settings, 0x0123456789ABCDEFull,
                                                       0x1122334455667788ull);
  CHECK(call.ticket != 0 && call.host && call.sid == 0x8023456789ABCDEFull && call.nonce == 0x1122334455667788ull);
  CHECK(live::HeldUntil(call.ticket) == 6000);
  CHECK(live::CurrentSid() == call.sid && !live::Hosting());
  const auto gc = live::GameCreate(call.ticket);
  CHECK(gc && gc->host && gc->sid == call.sid && gc->nonce == call.nonce);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomCreate).size() == 1; }, 500));
  {  // the ROOM_CREATE the fake saw: the sid big-endian, the slots, no token, the proof's record with the player number
    const auto got = fake.received_of(wire::kTypeRoomCreate);
    const auto m = got.empty() ? std::nullopt : wire::DecodeRoomCreate(got[0].body);
    CHECK(m && m->sid == live::SidBytes(call.sid) && m->public_slots == 2 && m->private_slots == 1 &&
          m->has_token == 0 && m->token == wire::Token{} && m->qos.empty());
    const auto rec = m ? wire::DecodeRecord(m->record) : std::nullopt;
    CHECK(rec && *rec == session::SessionRecord(0x010203, HostCreate(), 0x1122334455667788ull, settings));
    CHECK(rec && rec->at("host") == "66051");
  }
  Q q;
  const async::Request req = q.Add(call.ticket, 0x82E6DB20);
  Frame(1100);
  CHECK(q.Due(1, 1100).empty());
  CHECK(q.Due(100000, 1100).empty());  // a later frame does not make it due: only the reply or the clock
  CHECK(fake.held_count(wire::kTypeRoomCreated) == 1 && !live::Ready(call.ticket));
  fake.ReleaseReplies(wire::kTypeRoomCreated);
  CHECK(WaitUntil([&] { return live::Ready(call.ticket); }, 500));
  Frame(1300);
  const auto due = q.Due(2, 1300);
  CHECK(due.size() == 1 && due[0] == req);
  CHECK(live::FinishGameCreate(call.ticket) == 0);
  CHECK(!due.empty() && q.q.Finish(due[0]) == async::Finished::kComplete);
  CHECK(live::Hosting() && live::CurrentSid() == call.sid);
  CHECK(!live::GameCreate(call.ticket).has_value());
  CHECK(g_log.Holds("rooms: held create 300 max gap 200"));
  live::ResetForTest();
}

// A fake that never answers: refused (0x80004005) at +5000 and not at +4999; then the late reply.
// late_at: the clock of the OnFrame that takes the late reply; expire_first: an OnFrame at that clock BEFORE the reply.
static void CreateNeverAnswered(uint32_t base, uint32_t late_at, bool expect_delete) {
  FakeServer fake({});
  CHECK(fake.Start());
  fake.HoldReplies(wire::kTypeRoomCreated);
  GateFresh();
  CHECK(StartOnline(fake));
  At(base);
  const live::CreateCall call =
      live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x00AA00BB00CC00DDull, 0x55);
  CHECK(call.ticket != 0);
  Q q;
  q.Add(call.ticket, 0x82E6DB20);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomCreate).size() == 1; }, 500));
  Frame(base + 4999);
  CHECK(q.Due(7, base + 4999).empty());
  Frame(base + 5000);
  const auto due = q.Due(7, base + 5000);
  CHECK(due.size() == 1);
  CHECK(live::FinishGameCreate(call.ticket) == 0x80004005u);
  CHECK(!due.empty() && q.q.Finish(due[0]) == async::Finished::kComplete);
  CHECK(!live::Hosting() && live::CurrentSid() == 0);
  CHECK(!gate::RetailOnly());  // Task 21: a refused create leaves the gate off
  CHECK(g_log.Holds("rooms: held create 5000 max gap 4999"));
  // the reply is still held by the fake: the clock moves to late_at first (the expiry is decided there)
  Frame(late_at);
  fake.ReleaseReplies(wire::kTypeRoomCreated);
  CHECK(WaitUntil([&] { return live::Ready(call.ticket); }, 500));
  Frame(late_at);
  const live::RoomCounters c = live::Counters();
  if (expect_delete) {
    CHECK(c.late_deleted == 1 && c.expired == 0 && c.late_dropped == 0);
    CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomDelete).size() == 1; }, 500));
    const auto got = fake.received_of(wire::kTypeRoomDelete);
    const auto d = got.empty() ? std::nullopt : wire::DecodeRoomDelete(got[0].body);
    CHECK(d && d->sid == live::SidBytes(call.sid));
  } else {
    CHECK(c.expired == 1 && c.late_deleted == 0 && c.late_dropped == 0);
    QuietMs(150);
    CHECK(fake.received_of(wire::kTypeRoomDelete).empty());
  }
  Frame(late_at + 1);  // taken once: nothing more
  CHECK(live::Counters().late_deleted + live::Counters().expired == 1);
  CHECK(!gate::RetailOnly());  // Task 21: a late success (or an expired one) does not turn it on
  live::ResetForTest();
}

// A late reply that is not a successful ROOM_CREATED is dropped and counted; an Abandon keeps the ticket the same way.
static void LateOther() {
  FakeServer fake({});
  CHECK(fake.Start());
  fake.HoldReplies(wire::kTypeRoomCreated);
  CHECK(StartOnline(fake));
  At(100);
  fake.AnswerNext(wire::kTypeRoomCreate, 5);  // Go rooms.go:201 (already in a room)
  const live::CreateCall a = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 1, 2);
  CHECK(a.ticket != 0);
  Frame(5100);
  CHECK(live::FinishGameCreate(a.ticket) == 0x80004005u);
  fake.ReleaseReplies(wire::kTypeRoomCreated);
  CHECK(WaitUntil([&] { return live::Ready(a.ticket); }, 500));
  Frame(5200);
  CHECK(live::Counters().late_dropped == 1 && live::Counters().late_deleted == 0);
  // Abandon (a cancel): the held line, the sid cleared, and its late success answered with a delete
  fake.HoldReplies(wire::kTypeRoomCreated);
  const live::CreateCall b = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 3, 4);
  CHECK(b.ticket != 0 && live::CurrentSid() == b.sid);
  Frame(5300);
  live::Abandon(b.ticket);
  CHECK(live::CurrentSid() == 0 && !live::GameCreate(b.ticket).has_value());
  CHECK(g_log.Holds("rooms: held create 100 max gap 100 (abandoned)"));
  fake.ReleaseReplies(wire::kTypeRoomCreated);
  CHECK(WaitUntil([&] { return live::Ready(b.ticket); }, 500));
  Frame(5400);
  CHECK(live::Counters().late_deleted == 1);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomDelete).size() == 1; }, 500));
  live::ResetForTest();
}

// R104: a late ROOM_JOINED with status 0 is answered with a ROOM_LEAVE for that sid (no ghost member); status 4: nothing.
static void LateJoin() {
  FakeServer fake({});
  CHECK(fake.Start());
  fake.HoldReplies(wire::kTypeRoomJoined);
  CHECK(StartOnline(fake));
  At(1000);
  const uint32_t a = live::BeginJoin(kRoomSid);
  CHECK(a != 0);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomJoin).size() == 1; }, 500));
  Frame(6000);
  CHECK(live::FinishJoin(a) == 0x80004005u && live::CurrentSid() == 0);
  fake.ReleaseReplies(wire::kTypeRoomJoined);
  CHECK(WaitUntil([&] { return live::Ready(a); }, 500));
  Frame(6100);
  CHECK(live::Counters().late_left == 1 && live::Counters().late_dropped == 0 && live::Counters().late_deleted == 0);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomLeave).size() == 1; }, 500));
  {
    const auto got = fake.received_of(wire::kTypeRoomLeave);
    const auto m = got.empty() ? std::nullopt : wire::DecodeRoomLeave(got[0].body);
    CHECK(m && m->sid == live::SidBytes(kRoomSid));
  }
  CHECK(g_log.Holds("rooms: late join answered with a leave"));
  // a late ROOM_JOINED with status 4 (full, Go rooms.go:307): dropped and counted, nothing sent
  fake.HoldReplies(wire::kTypeRoomJoined);
  fake.AnswerNext(wire::kTypeRoomJoin, 4);
  const uint32_t b = live::BeginJoin(0x80AABBCCDDEEFF01ull);
  CHECK(b != 0);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomJoin).size() == 2; }, 500));
  Frame(11100);
  CHECK(live::FinishJoin(b) == 0x80004005u);
  fake.ReleaseReplies(wire::kTypeRoomJoined);
  CHECK(WaitUntil([&] { return live::Ready(b); }, 500));
  Frame(11200);
  CHECK(live::Counters().late_dropped == 1 && live::Counters().late_left == 1);
  QuietMs(150);
  CHECK(fake.received_of(wire::kTypeRoomLeave).size() == 1);
  live::ResetForTest();
}

// ---- fix round 1 ----

// A host's game, its room made and its joiner listed (MEMBERS of 2). Returns the sid.
static uint64_t HostWithJoiner(FakeServer& fake, uint32_t at, uint32_t* ticket = nullptr) {
  At(at);
  const live::CreateCall call = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x5151, 0x77);
  CHECK(call.ticket != 0);
  CHECK(WaitUntil([&] { return live::Ready(call.ticket); }, 500));
  CHECK(live::FinishGameCreate(call.ticket) == 0 && live::Hosting());
  if (ticket) *ticket = call.ticket;
  wire::Members ms;
  ms.sid = live::SidBytes(call.sid);
  ms.token = Tok77();
  ms.members = {M(0x010203, "ME", 1), M(kHostNumber, "JOINER", 0)};
  fake.PushMembers(ms);
  CHECK(WaitUntil([&] { Frame(at + 1); return live::CurrentMembers().has_value(); }, 500));
  return call.sid;
}

// R105: the host's leave (a member left) changes nothing locally; the room goes on.
static void HostLeave() {
  FakeServer fake({});
  CHECK(fake.Start());
  CHECK(StartOnline(fake));
  const uint64_t sid = HostWithJoiner(fake, 1000);
  live::Report(*live::ReportTypeFor(0x000B0013), live::CurrentSid());
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomLeave).size() == 1; }, 500));
  {
    const auto got = fake.received_of(wire::kTypeRoomLeave);
    const auto m = got.empty() ? std::nullopt : wire::DecodeRoomLeave(got[0].body);
    CHECK(m && m->sid == live::SidBytes(sid));
  }
  CHECK(live::Hosting() && live::CurrentSid() == sid && live::CurrentMembers().has_value());
  // the next heartbeat still goes, same sid, at +5000 from the create's finish
  Frame(5999);
  CHECK(live::Counters().heartbeats == 0);
  Frame(6000);
  CHECK(live::Counters().heartbeats == 1);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomHeartbeat).size() == 1; }, 500));
  {
    const auto got = fake.received_of(wire::kTypeRoomHeartbeat);
    const auto h = got.empty() ? std::nullopt : wire::DecodeRoomHeartbeat(got[0].body);
    CHECK(h && h->sid == live::SidBytes(sid));
  }
  // the server's next MEMBERS (the joiner gone) still reaches the room
  wire::Members alone;
  alone.sid = live::SidBytes(sid);
  alone.token = Tok77();
  alone.members = {M(0x010203, "ME", 1)};
  fake.PushMembers(alone);
  CHECK(WaitUntil([&] {
    Frame(6001);
    const auto m = live::CurrentMembers();
    return m && m->members.size() == 1;
  }, 500));
  CHECK(!live::GamePort().IsMember(kHostNumber) && live::Counters().members_dropped == 0);
  // R106: a host's leave is not posted again after a sign-in
  fake.CloseConn();
  CHECK(WaitUntil([&] { return live::ProcessClient()->signins() == 2; }, 500));
  Frame(6100);
  CHECK(live::Counters().reposts == 0);
  QuietMs(100);
  CHECK(fake.received_of(wire::kTypeRoomLeave).size() == 1);
  // the later delete: ROOM_DELETE for the sid, and the room ends
  live::Report(*live::ReportTypeFor(0x000B0011), live::CurrentSid());
  CHECK(!live::Hosting() && live::CurrentSid() == 0);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomDelete).size() == 1; }, 500));
  {
    const auto got = fake.received_of(wire::kTypeRoomDelete);
    const auto m = got.empty() ? std::nullopt : wire::DecodeRoomDelete(got[0].body);
    CHECK(m && m->sid == live::SidBytes(sid));
  }
  live::ResetForTest();
}

// R105: a NON-host's leave (not seen in the proof) ends the local room as before.
static void NonHostLeave() {
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  At(1000);
  const uint32_t t = live::BeginJoin(kRoomSid);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(!gate::RetailOnly());  // Task 21: ready, not yet finished
  CHECK(live::FinishJoin(t) == 0 && live::CurrentSid() == kRoomSid);
  CHECK(gate::RetailOnly());  // Task 21: a join that succeeds turns it on
  live::Report(*live::ReportTypeFor(0x000B0011), 0x80AABBCCDDEEFF09ull);  // a delete of another sid: still on
  CHECK(gate::RetailOnly() && live::CurrentSid() == kRoomSid);
  live::Report(*live::ReportTypeFor(0x000B0013), kRoomSid);
  CHECK(!gate::RetailOnly());  // Task 21: the game's leave turns it off
  CHECK(g_log.Holds("gate: retail only on (join ok, room 8011223344556677)"));    // fix round 2 (F4)
  CHECK(g_log.Holds("gate: retail only off (leave, room 8011223344556677)"));
  CHECK(live::CurrentSid() == 0 && !live::Hosting());
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomLeave).size() == 1; }, 500));
  live::ResetForTest();
}

// M1 session identity round (R298, design D3; plan Task 3 Step 2): the server refuses a ROOM_CREATE from a player still
// in a room (rooms.go:216-220, status 5 in_room; the fake's opt-in in-room rule). So when the game begins a host create
// while it is a joiner in another room, rp_live.cpp (OnlineBegin) posts that room's ROOM_LEAVE first, then calls
// BeginGameCreate at once; the server sees the leave first because Client::Post and Client::Submit append to one FIFO
// under one mutex (rpo_client.cpp:452, :466). CONTROL first: the same create with no leave is refused. The join is then
// made again, so the second half starts as the real flow does (this room current, the joiner a member).
static void LeaveBeforeHostCreate() {
  FakeServer fake({});
  CHECK(fake.Start());
  fake.set_in_room_rule(true);
  GateFresh();
  CHECK(StartOnline(fake));
  At(1000);
  uint32_t t = live::BeginJoin(kRoomSid);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(live::FinishJoin(t) == 0 && live::CurrentSid() == kRoomSid);
  // CONTROL: a host create with no leave first: the reply comes (Ready) and refuses it
  const live::CreateCall refused =
      live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x0011223344556601ull, 0x51);
  CHECK(refused.ticket != 0);
  CHECK(WaitUntil([&] { return live::Ready(refused.ticket); }, 500));
  CHECK(live::FinishGameCreate(refused.ticket) == live::kRefusedResult);
  // the join again (the refused create's Begin moved the current room to its own sid)
  t = live::BeginJoin(kRoomSid);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(live::FinishJoin(t) == 0 && live::CurrentSid() == kRoomSid);
  // the fix's order: the joined room's leave, and at once the host create
  live::Report(wire::kTypeRoomLeave, kRoomSid);
  CHECK(live::CurrentSid() == 0);  // the joiner's own leave ends the current room (R105 applies to a host only)
  const live::CreateCall call =
      live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x0011223344556602ull, 0x52);
  CHECK(call.ticket != 0 && call.host && call.sid == 0x8011223344556602ull);
  CHECK(WaitUntil([&] { return live::Ready(call.ticket); }, 500));
  CHECK(live::FinishGameCreate(call.ticket) == 0);
  CHECK(live::CurrentSid() == call.sid && live::Hosting());
  {  // what the fake received, room requests only, in receive order: join, create (refused), join, LEAVE, create
    std::vector<uint8_t> rooms;
    for (uint8_t type : fake.received_types()) {
      if (type == wire::kTypeRoomCreate || type == wire::kTypeRoomJoin || type == wire::kTypeRoomLeave ||
          type == wire::kTypeRoomDelete) {
        rooms.push_back(type);
      }
    }
    CHECK(rooms == (std::vector<uint8_t>{wire::kTypeRoomJoin, wire::kTypeRoomCreate, wire::kTypeRoomJoin,
                                         wire::kTypeRoomLeave, wire::kTypeRoomCreate}));
    const auto leaves = fake.received_of(wire::kTypeRoomLeave);
    const auto leave = leaves.size() == 1 ? wire::DecodeRoomLeave(leaves[0].body) : std::nullopt;
    CHECK(leave && leave->sid == live::SidBytes(kRoomSid));
    const auto creates = fake.received_of(wire::kTypeRoomCreate);
    const auto create = creates.size() == 2 ? wire::DecodeRoomCreate(creates[1].body) : std::nullopt;
    CHECK(create && create->sid == live::SidBytes(call.sid));
  }
  live::ResetForTest();
}

// R106: an end-of-room report posted while the link was down is posted once more after the re-sign-in; one older than
// 30000 ms is not; once per report.
static void Repost() {
  FakeServer fake({});
  CHECK(fake.Start());
  CHECK(StartOnline(fake));
  At(1000);
  uint32_t t = live::BeginJoin(kRoomSid);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(live::FinishJoin(t) == 0);
  Frame(1001);
  fake.CloseConn();
  CHECK(WaitUntil([&] { return live::ProcessClient()->link() != doa4::rpo::Client::Link::kUp; }, 500));
  At(1500);
  live::Report(*live::ReportTypeFor(0x000B0011), kRoomSid);  // the joiner's delete, while the link is down
  CHECK(live::CurrentSid() == 0);
  CHECK(WaitUntil([&] { return live::ProcessClient()->signins() == 2; }, 500));
  QuietMs(60);
  CHECK(fake.received_of(wire::kTypeRoomDelete).empty());  // the first Post was dropped
  Frame(31499);  // 29999 ms after the report: posted again
  CHECK(live::Counters().reposts == 1);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomDelete).size() == 1; }, 500));
  {
    const auto got = fake.received_of(wire::kTypeRoomDelete);
    const auto m = got.empty() ? std::nullopt : wire::DecodeRoomDelete(got[0].body);
    CHECK(m && m->sid == live::SidBytes(kRoomSid) && !got.empty() && got[0].conn == 2);
  }
  CHECK(g_log.Holds("rooms: delete posted again after a sign-in"));
  // once per report: another sign-in posts nothing more
  fake.CloseConn();
  CHECK(WaitUntil([&] { return live::ProcessClient()->signins() == 3; }, 500));
  Frame(31600);
  CHECK(live::Counters().reposts == 1);
  // a report 30000 ms old at the sign-in: not posted again
  At(40000);
  t = live::BeginJoin(0x80AABBCCDDEEFF02ull);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(live::FinishJoin(t) == 0);
  live::Report(wire::kTypeRoomDelete, 0x80AABBCCDDEEFF02ull);  // link up: the fake gets it
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomDelete).size() == 2; }, 500));
  fake.CloseConn();
  CHECK(WaitUntil([&] { return live::ProcessClient()->signins() == 4; }, 500));
  Frame(70000);
  CHECK(live::Counters().reposts == 1);
  QuietMs(100);
  CHECK(fake.received_of(wire::kTypeRoomDelete).size() == 2);
  live::ResetForTest();
}

// ---- fix round 2 ----

// R109 (G1): a report stamped 1 ms AFTER the rise's `now` (Report read the clock later than OnFrame's caller) is still
// re-posted: its age is 0, not a wrapped 4.29e9.
static void RepostFutureStamp() {
  FakeServer fake({});
  CHECK(fake.Start());
  CHECK(StartOnline(fake));
  At(1000);
  const uint32_t t = live::BeginJoin(kRoomSid);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(live::FinishJoin(t) == 0);
  Frame(1001);
  At(5001);
  live::Report(wire::kTypeRoomDelete, kRoomSid);  // stamped 5001, link up: the fake gets it once
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomDelete).size() == 1; }, 500));
  fake.CloseConn();
  CHECK(WaitUntil([&] { return live::ProcessClient()->signins() == 2; }, 500));
  Frame(5000);  // the rise's now is 1 ms BEFORE the stamp
  CHECK(live::Counters().reposts == 1);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomDelete).size() == 2; }, 500));
  live::ResetForTest();
}

// R106 (G2): a joiner that deleted S while the link was down and has entered S again before the rise: nothing is
// re-posted for S (the game is in that room now).
static void RepostGuard() {
  FakeServer fake({});
  CHECK(fake.Start());
  CHECK(StartOnline(fake));
  At(1000);
  uint32_t t = live::BeginJoin(kRoomSid);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(live::FinishJoin(t) == 0);
  Frame(1001);
  fake.CloseConn();
  CHECK(WaitUntil([&] { return live::ProcessClient()->link() != doa4::rpo::Client::Link::kUp; }, 500));
  At(1500);
  live::Report(wire::kTypeRoomDelete, kRoomSid);  // dropped by the client: the link is down
  CHECK(live::CurrentSid() == 0);
  t = live::BeginJoin(kRoomSid);  // the game enters S again (held; its ticket fails while the link is down)
  CHECK(t != 0 && live::CurrentSid() == kRoomSid);
  CHECK(WaitUntil([&] { return live::ProcessClient()->signins() == 2; }, 500));
  Frame(1600);
  CHECK(live::Counters().reposts == 0);
  QuietMs(100);
  CHECK(fake.received_of(wire::kTypeRoomDelete).empty());
  live::ResetForTest();
}

// R105/R106 (G3): a host's leave never becomes the re-posted report. The room is then ended by a path that sets no
// report itself (UndeliveredCreate), so the "not in that room now" guard cannot hide a wrongly kept leave.
static void HostLeaveNoRepost() {
  FakeServer fake({});
  CHECK(fake.Start());
  CHECK(StartOnline(fake));
  uint32_t ticket = 0;
  HostWithJoiner(fake, 1000, &ticket);
  live::Report(*live::ReportTypeFor(0x000B0013), live::CurrentSid());
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomLeave).size() == 1; }, 500));
  live::UndeliveredCreate(ticket);  // ends the room (ROOM_DELETE), sets no end-of-room report
  CHECK(live::CurrentSid() == 0 && !live::Hosting());
  fake.CloseConn();
  CHECK(WaitUntil([&] { return live::ProcessClient()->signins() == 2; }, 500));
  Frame(1100);
  CHECK(live::Counters().reposts == 0);
  QuietMs(100);
  CHECK(fake.received_of(wire::kTypeRoomLeave).size() == 1);
  live::ResetForTest();
}

// R107: a held create or join whose success was not delivered to the game leaves its room.
static void Undelivered() {
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  uint32_t ticket = 0;
  const uint64_t sid = HostWithJoiner(fake, 1000, &ticket);
  live::UndeliveredCreate(ticket + 1000);  // another ticket: nothing
  CHECK(live::Hosting() && live::Counters().undelivered == 0);
  CHECK(gate::RetailOnly());  // Task 21: the success turned it on
  live::UndeliveredCreate(ticket);
  // Task 21 fix round 1 (R259): an undelivered create never put the game in a room: the gate is off again
  CHECK(!gate::RetailOnly());
  CHECK(g_log.Holds("gate: retail only off (undelivered create, room " + SidHex(sid) + ")"));  // fix round 2 (F4)
  CHECK(!live::Hosting() && live::CurrentSid() == 0 && !live::CurrentMembers().has_value());
  CHECK(live::Counters().undelivered == 1);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomDelete).size() == 1; }, 500));
  {
    const auto got = fake.received_of(wire::kTypeRoomDelete);
    const auto m = got.empty() ? std::nullopt : wire::DecodeRoomDelete(got[0].body);
    CHECK(m && m->sid == live::SidBytes(sid));
  }
  Frame(6000);  // +5000: no heartbeat for a room the game was never told about
  CHECK(live::Counters().heartbeats == 0);
  live::UndeliveredCreate(ticket);  // once
  CHECK(live::Counters().undelivered == 1);
  // a join: ROOM_LEAVE
  At(7000);
  const live::CreateCall j = live::BeginGameCreate(JoinCreate(), kRoomSid, SomeSettings(), 0, 0);
  CHECK(WaitUntil([&] { return live::Ready(j.ticket); }, 500));
  CHECK(live::FinishGameCreate(j.ticket) == 0 && live::CurrentSid() == kRoomSid);
  CHECK(gate::RetailOnly());  // R259: the join's success turned it on
  live::UndeliveredCreate(j.ticket);
  CHECK(!gate::RetailOnly());  // R259: an undelivered join: off again
  CHECK(g_log.Holds("gate: retail only off (undelivered join, room 8011223344556677)"));  // F4
  CHECK(live::CurrentSid() == 0 && live::Counters().undelivered == 2);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomLeave).size() == 1; }, 500));
  // a refused create: nothing to leave
  fake.AnswerNext(wire::kTypeRoomCreate, 2);
  const live::CreateCall c = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 3, 3);
  CHECK(WaitUntil([&] { return live::Ready(c.ticket); }, 500));
  CHECK(live::FinishGameCreate(c.ticket) == 0x80004005u);
  live::UndeliveredCreate(c.ticket);
  CHECK(live::Counters().undelivered == 2);
  QuietMs(100);
  CHECK(fake.received_of(wire::kTypeRoomDelete).size() == 1);
  live::ResetForTest();
}

static Bytes RecordFor(uint32_t host) {
  session::CreateRequest c = HostCreate();
  doa4::rp::meet::Record r = session::SessionRecord(int(host), c, 9, SomeSettings());
  return wire::EncodeRecord(r);
}
static wire::RoomEntry Entry(uint64_t sid, uint32_t host, Bytes record) {
  wire::RoomEntry e;
  e.sid = live::SidBytes(sid);
  e.host_number = host;
  e.filled = 1;
  e.total = 2;
  e.host_rtt_ms = uint16_t(40 + (sid & 0xF));
  e.record = std::move(record);
  e.qos = {uint8_t(sid & 0xFF)};
  return e;
}

// Search: the bounds and the drops (design section 8 row 4, R66 M2); the held search completes once (R83 (b)).
static void Search() {
  FakeServer fake({});
  CHECK(fake.Start());
  std::vector<wire::RoomEntry> rooms;
  std::mutex rooms_mu;
  fake.set_handler([&](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
    if (r.type != wire::kTypeRoomSearch) return FakeServer::DefaultReply(r);
    std::lock_guard<std::mutex> l(rooms_mu);
    return {{wire::kTypeRoomList, wire::Encode(wire::RoomList{r.seq, rooms})}};
  });
  CHECK(StartOnline(fake));
  auto search = [&](const std::vector<wire::RoomEntry>& list, uint32_t* code) {
    {
      std::lock_guard<std::mutex> l(rooms_mu);
      rooms = list;
    }
    At(g_now + 10);
    const uint32_t t = live::BeginSearch();
    CHECK(t != 0);
    CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
    return live::FinishSearch(t, code);
  };
  uint32_t code = 99;
  {  // one good record and one malformed (not a record at all): one entry, one drop
    const auto got = search({Entry(0x8000000000000001ull, kHostNumber, RecordFor(kHostNumber)),
                             Entry(0x8000000000000002ull, 0x0A0B0D, Bytes{0xFF, 0xFF, 0x01})},
                            &code);
    CHECK(code == 0 && got.size() == 1 && got[0].id == 0x8000000000000001ull);
    CHECK(live::Counters().rooms_dropped == 1 && live::Counters().rooms_cut == 0);
    CHECK(!got.empty() && got[0].record.at("host") == std::to_string(kHostNumber));
    CHECK(got[0].record.at("filled_public") == "1" && got[0].record.at("open_public") == "1" &&
          got[0].record.at("filled_private") == "0" && got[0].record.at("open_private") == "1");
    const auto listed = live::LastRoomList();
    CHECK(listed.size() == 1 && listed.count(0x8000000000000001ull) == 1 &&
          listed.at(0x8000000000000001ull).host_number == kHostNumber &&
          listed.at(0x8000000000000001ull).host_rtt_ms == 41 &&
          listed.at(0x8000000000000001ull).qos == Bytes{0x01});
    CHECK(g_log.Holds("rooms: search kept 1 dropped 1 cut 0"));
    const auto sent = fake.received_of(wire::kTypeRoomSearch);
    const auto s = sent.empty() ? std::nullopt : wire::DecodeRoomSearch(sent[0].body);
    CHECK(s && s->max == 25);
  }
  {  // live slot counts from ROOM_LIST: fills public first, spills into private, clamps above capacity
    wire::RoomEntry full = Entry(0x8000000000000007ull, kHostNumber, RecordFor(kHostNumber));
    full.filled = 3;
    wire::RoomEntry over = Entry(0x8000000000000008ull, kHostNumber, RecordFor(kHostNumber));
    over.filled = 5;
    const auto got = search({full, over}, &code);
    CHECK(code == 0 && got.size() == 2);
    CHECK(got[0].record.at("filled_public") == "2" && got[0].record.at("open_public") == "0" &&
          got[0].record.at("filled_private") == "1" && got[0].record.at("open_private") == "0");
    CHECK(got[1].record.at("filled_public") == "2" && got[1].record.at("open_public") == "0" &&
          got[1].record.at("filled_private") == "1" && got[1].record.at("open_private") == "0");
  }
  {  // each other malformed shape alone: a store key (meet rules), a host that is not a player number, a host that is
     // not the entry's host_number; each dropped whole and counted
    doa4::rp::meet::Record store_key = session::SessionRecord(int(kHostNumber), HostCreate(), 9, SomeSettings());
    store_key["_session"] = "1";
    const auto got = search({Entry(0x8000000000000003ull, kHostNumber, wire::EncodeRecord(store_key)),
                             Entry(0x8000000000000004ull, 0x0A0BFF, RecordFor(0x0A0BFF)),
                             Entry(0x8000000000000005ull, 0x0A0B0D, RecordFor(kHostNumber)),
                             Entry(0x8000000000000006ull, 0x0A0B0D, RecordFor(0x0A0B0D))},
                            &code);
    CHECK(code == 0 && got.size() == 1 && !got.empty() && got[0].id == 0x8000000000000006ull);
    CHECK(live::Counters().rooms_dropped == 4);
    CHECK(live::LastRoomList().size() == 1);  // the latest list only
  }
  {  // 26 entries are cut to the first 25; 25 are all kept
    std::vector<wire::RoomEntry> many;
    for (uint64_t i = 1; i <= 26; ++i) many.push_back(Entry(0x8100000000000000ull + i, uint32_t(0x0A0000 + i),
                                                            RecordFor(uint32_t(0x0A0000 + i))));
    auto got = search(many, &code);
    CHECK(code == 0 && got.size() == 25 && live::Counters().rooms_cut == 1);
    CHECK(got.size() == 25 && got.front().id == 0x8100000000000001ull && got.back().id == 0x8100000000000019ull);
    many.pop_back();
    got = search(many, &code);
    CHECK(code == 0 && got.size() == 25 && live::Counters().rooms_cut == 1);
  }
  {  // R83 (b): a held SEARCH whose answer would ask again (the store-miss shape) completes exactly once
    {
      std::lock_guard<std::mutex> l(rooms_mu);
      rooms = {};
    }
    At(70000);
    const uint32_t t = live::BeginSearch();
    Q q;
    async::Request r = q.Add(t, 0x82E6DB20);
    CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
    const auto due = q.Due(3, 70001);
    CHECK(due.size() == 1);
    // the answer asks again, but a held request may not (Complete's gate): the frame step goes to Finish, once
    CHECK(!due.empty() && !live::MayAskAgain(due[0], true));
    CHECK(!due.empty() && q.q.Retry(due[0], 4) == async::Retried::kSuperseded);  // and Retry would refuse it
    uint32_t c2 = 99;
    CHECK(live::FinishSearch(t, &c2).empty() && c2 == 0);
    CHECK(!due.empty() && q.q.Finish(due[0]) == async::Finished::kComplete);
    CHECK(q.Due(5, 80000).empty() && q.q.Size() == 0);
    CHECK(!due.empty() && q.q.Finish(due[0]) == async::Finished::kSuperseded);  // a second finish completes nothing
    (void)r;
  }
  {  // a search with no reply at its limit: refused, empty
    fake.set_handler([](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
      if (r.type == wire::kTypeRoomSearch) return {};
      return FakeServer::DefaultReply(r);
    });
    At(90000);
    const uint32_t t = live::BeginSearch();
    Frame(95000);
    uint32_t c3 = 0;
    CHECK(live::FinishSearch(t, &c3).empty() && c3 == 0x80004005u);
    CHECK(g_log.Holds("rooms: held search 5000"));
  }
  live::ResetForTest();
}

// Search with an ACK 7 (rate): refused as soon as it is ready, not at the limit (R102).
static void SearchRate() {
  FakeServer fake({});
  CHECK(fake.Start());
  CHECK(StartOnline(fake));
  fake.AckNext(wire::kTypeRoomSearch, 7);
  At(500);
  const uint32_t t = live::BeginSearch();
  Q q;
  q.Add(t, 0x82E6DB20);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  Frame(510);
  CHECK(q.Due(1, 510).size() == 1);
  uint32_t code = 0;
  CHECK(live::FinishSearch(t, &code).empty() && code == 0x80004005u);
  // the same for a create answered with an ACK of any status, and a join answered ROOM_JOINED status 4
  fake.AckNext(wire::kTypeRoomCreate, 0);
  const live::CreateCall c = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 5, 6);
  CHECK(WaitUntil([&] { return live::Ready(c.ticket); }, 500));
  CHECK(live::FinishGameCreate(c.ticket) == 0x80004005u && live::CurrentSid() == 0 && !live::Hosting());
  fake.AnswerNext(wire::kTypeRoomJoin, 4);  // Go rooms.go:307
  const live::CreateCall j = live::BeginGameCreate(JoinCreate(), kRoomSid, SomeSettings(), 0, 0);
  CHECK(j.ticket != 0 && !j.host && j.sid == kRoomSid);
  CHECK(WaitUntil([&] { return live::Ready(j.ticket); }, 500));
  CHECK(live::FinishGameCreate(j.ticket) == 0x80004005u && live::CurrentSid() == 0);
  live::ResetForTest();
}

static std::optional<uint32_t> InToXn(uint32_t in_addr, Bytes& mem) {
  net::ThreadState t;
  return net::Answer("NetDll_XNetInAddrToXnAddr", std::vector<uint32_t>{0, in_addr, 0x100, 0},
                     net::GuestMemory{mem.data(), uint32_t(mem.size())}, live::GamePort(), t);
}

// Join, MEMBERS, ROOM_GONE, leave: the address answers follow the MEMBERS cache of the current sid.
static void JoinAndMembers() {
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  At(2000);
  const live::CreateCall j = live::BeginGameCreate(JoinCreate(), kRoomSid, SomeSettings(), 0, 0);
  CHECK(j.ticket != 0);
  CHECK(WaitUntil([&] { return live::Ready(j.ticket); }, 500));
  CHECK(!gate::RetailOnly());
  CHECK(live::FinishGameCreate(j.ticket) == 0 && live::CurrentSid() == kRoomSid && !live::Hosting());
  CHECK(gate::RetailOnly());  // Task 21: the game's join (through its create) completed with success
  {
    const auto got = fake.received_of(wire::kTypeRoomJoin);
    const auto m = got.empty() ? std::nullopt : wire::DecodeRoomJoin(got[0].body);
    CHECK(m && m->sid == live::SidBytes(kRoomSid));
  }
  Bytes mem(0x400, 0xEE);
  CHECK(InToXn(0x0A0A0B0C, mem) == std::optional<uint32_t>(1));  // no MEMBERS yet: not a member
  CHECK(Bytes(mem.begin() + 0x100, mem.begin() + 0x100 + 36) == Bytes(36, 0xEE));
  wire::Members ms;
  ms.sid = live::SidBytes(kRoomSid);
  ms.token = Tok77();
  ms.verdict = 2;
  ms.members = {M(kHostNumber, "Kas  umi!", 1), M(0x010203, "me", 0)};
  fake.PushMembers(ms);
  CHECK(WaitUntil([&] { Frame(2100); return live::CurrentMembers().has_value(); }, 500));
  CHECK(gate::RetailOnly());  // Task 21: a MEMBERS with verdict 2 changes nothing
  CHECK(InToXn(0x0A0A0B0C, mem) == std::optional<uint32_t>(0));
  CHECK(Bytes(mem.begin() + 0x100, mem.begin() + 0x100 + 36) == Bytes(kHostXn, kHostXn + 36));
  const auto cached = live::CurrentMembers();
  CHECK(cached && cached->members.size() == 2 && cached->members[0].name == "Kas umi" && cached->members[1].name == "me");
  CHECK(g_log.Holds("rooms: members 2 (players 658188,66051)") && !g_log.Holds("Kas"));
  CHECK(live::GamePort().IsMember(kHostNumber) && !live::GamePort().IsMember(0x010203) && live::GamePort().Self() == 0x010203);
  // a MEMBERS of another sid: dropped and counted, the cache unchanged
  wire::Members other = ms;
  other.sid = live::SidBytes(0x80FFFFFFFFFFFF01ull);
  other.members = {M(0x0A0B0E, "OTHER", 1)};
  fake.PushMembers(other);
  CHECK(WaitUntil([&] { Frame(2200); return live::Counters().members_dropped == 1; }, 500));
  CHECK(!live::GamePort().IsMember(0x0A0B0E) && live::GamePort().IsMember(kHostNumber));
  // ROOM_GONE (review L1): a line and a counter; the room and its cache are kept (D20). Reason 2 (the host deleted
  // it) starts nothing; reason 1 (expired: the host may re-create it, Review Focus 4) starts the member's re-join at
  // the next Frame. Wrong versions: no re-join for reason 1 (the code before L1), a re-join for reason 2 too, a
  // re-join for another sid's ROOM_GONE.
  CHECK(fake.received_of(wire::kTypeRoomJoin).size() == 1);  // the join above only
  fake.PushRoomGone(live::SidBytes(kRoomSid), 2);
  CHECK(WaitUntil([&] { Frame(2300); return live::Counters().rooms_gone == 1; }, 500));
  CHECK(g_log.Holds("rooms: room gone 44556677 reason 2"));
  fake.PushRoomGone(live::SidBytes(0x80FFFFFFFFFFFF01ull), 1);  // another sid's expiry: nothing either
  CHECK(WaitUntil([&] { Frame(2310); return live::Counters().rooms_gone == 2; }, 500));
  for (uint32_t t = 2320; t <= 2400; t += 10) Frame(t);
  QuietMs(150);
  CHECK(fake.received_of(wire::kTypeRoomJoin).size() == 1 && fake.received_of(wire::kTypeRoomRejoin).empty() &&
        live::Counters().rejoins == 0);
  CHECK(live::CurrentSid() == kRoomSid && live::GamePort().IsMember(kHostNumber));
  fake.PushRoomGone(live::SidBytes(kRoomSid), 1);
  CHECK(WaitUntil([&] { Frame(2500); return live::Counters().rooms_gone == 3; }, 500));
  CHECK(g_log.Holds("rooms: room gone 44556677 reason 1"));
  CHECK(live::Counters().rejoins == 1);  // the re-join went out in the same Frame as the drain (OnFrame step 6)
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomRejoin).size() == 1; }, 500));
  {
    const auto got = fake.received_of(wire::kTypeRoomRejoin);
    const auto m = got.empty() ? std::nullopt : wire::DecodeRoomRejoin(got[0].body);
    CHECK(m && m->sid == live::SidBytes(kRoomSid) && m->token == Tok77());
  }
  // the fake answers ROOM_JOINED status 0: the re-join stops; later Frames send no more
  CHECK(WaitUntil([&] { Frame(2600); return g_log.Holds("rooms: re-join answered 0: stopped"); }, 500));
  for (uint32_t t = 2700; t <= 2700 + 2 * live::kRejoinMs; t += 500) Frame(t);
  QuietMs(150);
  CHECK(fake.received_of(wire::kTypeRoomRejoin).size() == 1 && live::Counters().rejoins == 1);
  CHECK(live::CurrentSid() == kRoomSid && live::GamePort().IsMember(kHostNumber));
  CHECK(gate::RetailOnly());  // Task 21: two ROOM_GONEs and a re-join change nothing
  // the joiner's end of the room is its DELETE (0x000B0011; the recorded shape, task-7-g2-evidence.md:100-112):
  // ROOM_DELETE for the sid, the room ends here
  live::Report(*live::ReportTypeFor(0x000B0011), live::CurrentSid());
  CHECK(!gate::RetailOnly());  // Task 21: the game's delete turns it off
  CHECK(live::CurrentSid() == 0 && !live::CurrentMembers().has_value() && !live::GamePort().IsMember(kHostNumber));
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomDelete).size() == 1; }, 500));
  {
    const auto got = fake.received_of(wire::kTypeRoomDelete);
    const auto m = got.empty() ? std::nullopt : wire::DecodeRoomDelete(got[0].body);
    CHECK(m && m->sid == live::SidBytes(kRoomSid));
  }
  live::Report(wire::kTypeRoomStart, 0);  // no sid: nothing sent
  live::Report(wire::kTypeRoomEnd, kRoomSid);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomEnd).size() == 1; }, 500));
  CHECK(fake.received_of(wire::kTypeRoomStart).empty());
  live::ResetForTest();
}

// PR-14b: MEMBERS sent before ROOM_JOINED (as Go) reach the cache before FinishJoin answers success.
static void JoinMembersFirst() {
  FakeServer fake({});
  CHECK(fake.Start());
  fake.set_handler([](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
    if (r.type != wire::kTypeRoomJoin) return FakeServer::DefaultReply(r);
    wire::Members ms;
    ms.sid = live::SidBytes(kRoomSid);
    ms.token = Tok77();
    ms.members = {M(kHostNumber, "HOST", 1), M(0x010203, "ME", 0)};
    return {{wire::kTypeMembers, wire::Encode(ms)}, {wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, 0, Tok77()})}};
  });
  CHECK(StartOnline(fake));
  At(3000);
  const uint32_t t = live::BeginJoin(kRoomSid);
  CHECK(t != 0);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(!live::GamePort().IsMember(kHostNumber));  // no OnFrame has run
  CHECK(live::FinishJoin(t) == 0);
  CHECK(live::GamePort().IsMember(kHostNumber));  // FinishJoin drained the MEMBERS first
  live::ResetForTest();
}

// The heartbeat while hosting, its filled count, and the re-create after ACK 3 (Review Focus 4).
static void Heartbeat() {
  FakeServer fake({});
  CHECK(fake.Start());
  CHECK(StartOnline(fake));
  At(10000);
  const live::CreateCall call = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x77, 0x88);
  CHECK(WaitUntil([&] { return live::Ready(call.ticket); }, 500));
  At(10500);
  CHECK(live::FinishGameCreate(call.ticket) == 0 && live::Hosting());
  const Bytes first_record = [&] {
    const auto got = fake.received_of(wire::kTypeRoomCreate);
    const auto m = got.empty() ? std::nullopt : wire::DecodeRoomCreate(got[0].body);
    return m ? m->record : Bytes{};
  }();
  CHECK(!first_record.empty());
  for (uint32_t t = 10600; t < 15500; t += 700) Frame(t);  // many OnFrames before +5000
  Frame(15499);
  QuietMs(120);
  CHECK(fake.received_of(wire::kTypeRoomHeartbeat).empty() && live::Counters().heartbeats == 0);
  Frame(15500);  // +5000 from the create's finish
  CHECK(live::Counters().heartbeats == 1);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomHeartbeat).size() == 1; }, 500));
  {
    const auto got = fake.received_of(wire::kTypeRoomHeartbeat);
    const auto h = got.empty() ? std::nullopt : wire::DecodeRoomHeartbeat(got[0].body);
    CHECK(h && h->sid == live::SidBytes(call.sid) && h->filled == 1 && h->qos.empty());
  }
  // a joiner arrives: MEMBERS of 2 (the host included): the next heartbeat says 2 (PR-14c)
  wire::Members ms;
  ms.sid = live::SidBytes(call.sid);
  ms.token = Tok77();
  ms.members = {M(0x010203, "ME", 1), M(kHostNumber, "JOINER", 0)};
  fake.PushMembers(ms);
  CHECK(WaitUntil([&] { Frame(15600); return live::CurrentMembers().has_value(); }, 500));
  Frame(20499);
  CHECK(live::Counters().heartbeats == 1);
  Frame(20500);
  CHECK(live::Counters().heartbeats == 2);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomHeartbeat).size() == 2; }, 500));
  {
    const auto got = fake.received_of(wire::kTypeRoomHeartbeat);
    const auto h = got.size() < 2 ? std::nullopt : wire::DecodeRoomHeartbeat(got[1].body);
    CHECK(h && h->filled == 2);
  }
  // ACK 7 on a heartbeat: nothing but the next heartbeat
  fake.AckNext(wire::kTypeRoomHeartbeat, 7);
  Frame(25500);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomHeartbeat).size() == 3; }, 500));
  QuietMs(60);
  Frame(25501);
  Frame(25502);
  QuietMs(60);
  CHECK(fake.received_of(wire::kTypeRoomCreate).size() == 1 && live::Counters().recreates == 0);
  // ACK 3: the room is gone: ROOM_CREATE again, same sid, slots and record, has_token 1 and the room's token
  fake.AckNext(wire::kTypeRoomHeartbeat, 3);
  Frame(30500);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomHeartbeat).size() == 4; }, 500));
  CHECK(WaitUntil([&] { Frame(30501); return live::Counters().recreates == 1; }, 500));
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomCreate).size() == 2; }, 500));
  {
    const auto got = fake.received_of(wire::kTypeRoomCreate);
    const auto m = got.size() < 2 ? std::nullopt : wire::DecodeRoomCreate(got[1].body);
    CHECK(m && m->sid == live::SidBytes(call.sid) && m->has_token == 1 && m->token == Tok77() &&
          m->public_slots == 2 && m->private_slots == 1 && m->record == first_record);
  }
  CHECK(live::Hosting() && live::CurrentSid() == call.sid);
  // the delete (0x000B0011) ends the hosting: no more heartbeats
  live::Report(*live::ReportTypeFor(0x000B0011), live::CurrentSid());
  CHECK(!live::Hosting() && live::CurrentSid() == 0);
  Frame(40000);
  Frame(50000);
  CHECK(live::Counters().heartbeats == 4);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomDelete).size() == 1; }, 500));
  live::ResetForTest();
}

// Task 21 fix round 2 (review F2): a join the fake never answers, mirroring CreateNeverAnswered: refused at +5000 (not
// at +4999), then its late success (answered with a ROOM_LEAVE) or its expiry; the gate is off throughout. Then a
// stale join (a success for a sid the game left while it was held): refused, gate off.
static void JoinNeverAnswered(uint32_t base, uint32_t late_at, bool expect_leave) {
  FakeServer fake({});
  CHECK(fake.Start());
  fake.HoldReplies(wire::kTypeRoomJoined);
  GateFresh();
  CHECK(StartOnline(fake));
  At(base);
  const live::CreateCall call = live::BeginGameCreate(JoinCreate(), kRoomSid, SomeSettings(), 0, 0);
  CHECK(call.ticket != 0 && !call.host);
  Q q;
  q.Add(call.ticket, 0x82E6DB20);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomJoin).size() == 1; }, 500));
  Frame(base + 4999);
  CHECK(q.Due(7, base + 4999).empty());
  Frame(base + 5000);
  const auto due = q.Due(7, base + 5000);
  CHECK(due.size() == 1);
  CHECK(live::FinishGameCreate(call.ticket) == 0x80004005u);
  CHECK(live::CurrentSid() == 0);
  CHECK(!gate::RetailOnly());  // a refused join leaves the gate off
  Frame(late_at);
  fake.ReleaseReplies(wire::kTypeRoomJoined);
  CHECK(WaitUntil([&] { return live::Ready(call.ticket); }, 500));
  Frame(late_at);
  const live::RoomCounters c = live::Counters();
  if (expect_leave) {
    CHECK(c.late_left == 1 && c.expired == 0);
    CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomLeave).size() == 1; }, 500));
  } else {
    CHECK(c.expired == 1 && c.late_left == 0);
  }
  CHECK(!gate::RetailOnly());  // a late (or expired) success does not turn it on
  // a stale join: the game leaves the sid while its join is held; the success that follows is refused
  fake.HoldReplies(wire::kTypeRoomJoined);
  At(late_at + 100);
  const uint32_t t = live::BeginJoin(kRoomSid);
  CHECK(t != 0 && live::CurrentSid() == kRoomSid);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomJoin).size() == 2; }, 500));
  live::Report(*live::ReportTypeFor(0x000B0013), kRoomSid);
  CHECK(live::CurrentSid() == 0);
  fake.ReleaseReplies(wire::kTypeRoomJoined);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(live::FinishJoin(t) == 0x80004005u);
  CHECK(!gate::RetailOnly());
  CHECK(g_log.Holds("gate: retail only off (leave, room 8011223344556677; it was off)"));  // F4: no change
  CHECK(!g_log.Holds("gate: retail only on"));
  live::ResetForTest();
}

// Task 21 fix round 2 (review F3): the game's delete (a leave for a join) arrives in the moment after a create's (a
// join's) success is decided and before rpo_live has said its lines: driven through the log sink, which rpo_live calls
// after the rooms mutex is released. The gate ends off and the room ends; with the gate stored after the lines (the
// code before the fix) it ended on with no room. Also the F4 lines.
static void GateWindow() {
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  At(1000);
  const live::CreateCall call = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x6161, 0x62);
  CHECK(call.ticket != 0);
  CHECK(WaitUntil([&] { return live::Ready(call.ticket); }, 500));
  bool fired = false;
  g_log.SetHook([&](const std::string& l) {
    if (fired || l.rfind("rooms: held create", 0) != 0) return;
    fired = true;
    live::Report(*live::ReportTypeFor(0x000B0011), call.sid);
  });
  CHECK(live::FinishGameCreate(call.ticket) == 0);
  g_log.SetHook({});
  CHECK(fired);
  CHECK(!gate::RetailOnly() && live::CurrentSid() == 0 && !live::Hosting());
  CHECK(g_log.Holds("gate: retail only on (create ok, room " + SidHex(call.sid) + ")"));
  CHECK(g_log.Holds("gate: retail only off (delete, room " + SidHex(call.sid) + ")"));
  // the same for a join and the game's leave
  At(2000);
  const uint64_t sid = 0x80AABBCCDDEEFF03ull;
  const uint32_t t = live::BeginJoin(sid);
  CHECK(t != 0);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  fired = false;
  g_log.SetHook([&](const std::string& l) {
    if (fired || l.rfind("rooms: held join", 0) != 0) return;
    fired = true;
    live::Report(*live::ReportTypeFor(0x000B0013), sid);
  });
  CHECK(live::FinishJoin(t) == 0);
  g_log.SetHook({});
  CHECK(fired);
  CHECK(!gate::RetailOnly() && live::CurrentSid() == 0);
  CHECK(g_log.Holds("gate: retail only on (join ok, room " + SidHex(sid) + ")"));
  CHECK(g_log.Holds("gate: retail only off (leave, room " + SidHex(sid) + ")"));
  live::ResetForTest();
}

// Task 21: the gate across a hosted room's life. Off before a create and while it is held; on once the create completes
// with success; still on after a MEMBERS with verdict 1 and one with verdict 2, after an ACK 3 and the re-create, after
// the host's report of a member leaving (R105), after a lost server link and its re-sign-in, and after a ROOM_GONE; off
// after the game's delete. A second room turns it on again without a second overlay.
static void GateHost() {
  FakeServer fake({});
  CHECK(fake.Start());
  fake.HoldReplies(wire::kTypeRoomCreated);
  GateFresh();
  CHECK(StartOnline(fake));
  CHECK(!gate::RetailOnly());
  At(10000);
  const live::CreateCall call = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x4242, 0x43);
  CHECK(call.ticket != 0);
  CHECK(WaitUntil([&] { return fake.held_count(wire::kTypeRoomCreated) == 1; }, 500));
  Frame(10100);
  CHECK(!gate::RetailOnly());  // held: not yet
  fake.ReleaseReplies(wire::kTypeRoomCreated);
  CHECK(WaitUntil([&] { return live::Ready(call.ticket); }, 500));
  At(10500);
  CHECK(!gate::RetailOnly());  // ready, not yet finished
  CHECK(live::FinishGameCreate(call.ticket) == 0 && live::Hosting());
  CHECK(gate::RetailOnly());
  wire::Members ms;
  ms.sid = live::SidBytes(call.sid);
  ms.token = Tok77();
  ms.verdict = 1;
  ms.members = {M(0x010203, "ME", 1)};
  fake.PushMembers(ms);
  CHECK(WaitUntil([&] { Frame(10600); return live::CurrentMembers().has_value(); }, 500));
  CHECK(gate::RetailOnly());  // verdict 1
  ms.verdict = 2;
  ms.members = {M(0x010203, "ME", 1), M(kHostNumber, "JOINER", 0)};
  fake.PushMembers(ms);
  CHECK(WaitUntil([&] {
    Frame(10700);
    const auto m = live::CurrentMembers();
    return m && m->members.size() == 2;
  }, 500));
  CHECK(gate::RetailOnly());  // verdict 2
  fake.AckNext(wire::kTypeRoomHeartbeat, 3);
  Frame(15500);  // +5000 from the create's finish: the heartbeat, answered ACK 3
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomHeartbeat).size() == 1; }, 500));
  CHECK(WaitUntil([&] { Frame(15501); return live::Counters().recreates == 1; }, 500));
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomCreate).size() == 2; }, 500));
  CHECK(gate::RetailOnly());  // the re-create
  live::Report(*live::ReportTypeFor(0x000B0013), call.sid);  // R105: the host's report that a member left
  CHECK(gate::RetailOnly() && live::Hosting());
  fake.CloseConn();
  CHECK(WaitUntil([&] { return live::ProcessClient()->signins() == 2; }, 500));
  Frame(15600);
  CHECK(gate::RetailOnly());  // a lost link and the re-sign-in
  fake.PushRoomGone(live::SidBytes(call.sid), 1);
  CHECK(WaitUntil([&] { Frame(15700); return live::Counters().rooms_gone == 1; }, 500));
  CHECK(gate::RetailOnly());  // a ROOM_GONE
  live::Report(*live::ReportTypeFor(0x000B0011), call.sid);
  CHECK(!gate::RetailOnly() && !live::Hosting());  // the game's delete
  CHECK(g_log.Holds("gate: retail only on (create ok, room " + SidHex(call.sid) + ")"));  // fix round 2 (F4)
  CHECK(g_log.Holds("gate: retail only off (delete, room " + SidHex(call.sid) + ")"));
  CHECK(!g_log.Holds("gate: retail only off (leave"));  // R105's host leave above: no gate event
  // a second room: on again, no second overlay; its delete: off
  At(20000);
  const live::CreateCall again = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x4244, 0x45);
  CHECK(again.ticket != 0 && again.sid != call.sid);
  CHECK(WaitUntil([&] { return live::Ready(again.ticket); }, 500));
  CHECK(live::FinishGameCreate(again.ticket) == 0);
  CHECK(gate::RetailOnly());
  live::Report(*live::ReportTypeFor(0x000B0011), again.sid);
  CHECK(!gate::RetailOnly());
  live::ResetForTest();
}

// Task 26 fix wave 1, I1 (rulings P6-R28, P6-R32): the gate ends with the room that turned it on, even after a create or
// join of another sid moved the current sid away and that request failed (r.sid = 0). The gate remembers the sid and the
// kind (host at "create ok", member at "join ok"); a leave or delete of that sid turns it off, except a leave while the
// remembered kind is host (R105: a member of the host's room left). Rows (a)-(e) are the brief's; at BASE (a), (b) and
// (e)'s last step are red, (c), (d) and (e)'s first step are guards (their RED is a mutant's, see the fix report).
static uint64_t GateHostOk(FakeServer& fake, uint64_t random_id, uint32_t at) {
  At(at);
  const live::CreateCall call = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), random_id, 0x71);
  CHECK(call.ticket != 0);
  CHECK(WaitUntil([&] { return live::Ready(call.ticket); }, 500));
  CHECK(live::FinishGameCreate(call.ticket) == 0 && live::Hosting() && live::CurrentSid() == call.sid);
  return call.sid;
}
static void GateCreateFails(FakeServer& fake, uint64_t random_id, uint32_t at) {
  fake.AnswerNext(wire::kTypeRoomCreate, 2);  // Go rooms.go:205
  At(at);
  const live::CreateCall b = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), random_id, 0x72);
  CHECK(b.ticket != 0 && live::CurrentSid() == b.sid);  // the Begin moved the current sid to B
  CHECK(WaitUntil([&] { return live::Ready(b.ticket); }, 500));
  CHECK(live::FinishGameCreate(b.ticket) == live::kRefusedResult);
  CHECK(live::CurrentSid() == 0 && !live::Hosting());  // B ended; the game is still in A as far as it knows
}
static size_t GateLines(const std::vector<std::string>& lines, const std::string& part) {
  size_t n = 0;
  for (const auto& l : lines) n += l.find(part) != std::string::npos;
  return n;
}
static void GateEndsWithItsRoom() {
  const uint64_t kOther = 0x80AABBCCDDEEFF0Cull;  // a sid the game never was in
  {  // (a) host A ok, create B fails at the server, the game's delete of A: off
    FakeServer fake({});
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));
    const uint64_t a = GateHostOk(fake, 0x5101, 1000);
    CHECK(gate::RetailOnly());
    GateCreateFails(fake, 0x5102, 2000);
    CHECK(gate::RetailOnly());  // the game still hosts A
    live::Report(wire::kTypeRoomDelete, a);
    CHECK(!gate::RetailOnly());  // I1 (a)
    CHECK(g_log.Holds("gate: retail only off (delete, room " + SidHex(a) + ")"));
    CHECK(live::CurrentSid() == 0 && !live::Hosting());
    live::ResetForTest();
  }
  {  // (b) join A ok, join B refused; (c) a delete of an unrelated sid keeps it on; the game's leave of A: off
    FakeServer fake({});
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));
    At(3000);
    uint32_t t = live::BeginJoin(kRoomSid);
    CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
    CHECK(live::FinishJoin(t) == 0 && gate::RetailOnly());
    live::Report(wire::kTypeRoomDelete, kOther);  // (c) before B: on
    CHECK(gate::RetailOnly() && live::CurrentSid() == kRoomSid);
    fake.AnswerNext(wire::kTypeRoomJoin, 4);  // Go rooms.go:307
    const uint64_t b = 0x80AABBCCDDEEFF0Bull;
    t = live::BeginJoin(b);
    CHECK(t != 0 && live::CurrentSid() == b);
    CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
    CHECK(live::FinishJoin(t) == live::kRefusedResult && live::CurrentSid() == 0);
    CHECK(gate::RetailOnly());
    live::Report(wire::kTypeRoomDelete, kOther);  // (c) after B: still on
    live::Report(wire::kTypeRoomLeave, kOther);
    CHECK(gate::RetailOnly());
    live::Report(wire::kTypeRoomLeave, kRoomSid);
    CHECK(!gate::RetailOnly());  // I1 (b): a member's leave of A (the member kind has no R105 exception)
    CHECK(g_log.Holds("gate: retail only off (leave, room " + SidHex(kRoomSid) + ")"));
    CHECK(!g_log.Holds("room " + SidHex(kOther)));  // (c): no gate event for the unrelated sid
    live::ResetForTest();
  }
  {  // (d) host A ok, create B succeeds (on for B), the game's delete of A: on (B is the room the game is in)
    FakeServer fake({});
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));
    const uint64_t a = GateHostOk(fake, 0x5103, 4000);
    const uint64_t b = GateHostOk(fake, 0x5104, 5000);
    CHECK(a != b && gate::RetailOnly());
    live::Report(wire::kTypeRoomDelete, a);
    CHECK(gate::RetailOnly() && live::Hosting() && live::CurrentSid() == b);  // I1 (d)
    live::Report(wire::kTypeRoomDelete, b);
    CHECK(!gate::RetailOnly() && !live::Hosting());
    // the delete of B cleared the remembered sid: a repeat of it is no gate event (nothing to turn off)
    live::Report(wire::kTypeRoomDelete, b);
    const std::vector<std::string> lines = g_log.Take();
    CHECK(GateLines(lines, "gate: retail only off (") == 1);
    CHECK(GateLines(lines, "gate: retail only off (delete, room " + SidHex(b) + ")") == 1);
    CHECK(GateLines(lines, "room " + SidHex(a) + ")") == 1);  // A's create ok only
    live::ResetForTest();
  }
  {  // (e) host A ok, create B fails; a leave of A (a member of A left, R105): on; the game's delete of A: off
    FakeServer fake({});
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));
    const uint64_t a = GateHostOk(fake, 0x5105, 6000);
    GateCreateFails(fake, 0x5106, 7000);
    live::Report(wire::kTypeRoomLeave, a);
    CHECK(gate::RetailOnly());  // I1 (e), R105 for the remembered host kind
    CHECK(!g_log.Holds("gate: retail only off (leave"));
    live::Report(wire::kTypeRoomDelete, a);
    CHECK(!gate::RetailOnly());  // I1 (e)
    CHECK(g_log.Holds("gate: retail only off (delete, room " + SidHex(a) + ")"));
    live::ResetForTest();
  }
}

// A re-sign-in: the carrier's new ticket (F4), and the member's re-join (D20, PR-14a); a host does not re-join.
static void ReSignIn(uint8_t stop_status) {
  FakeServer fake({});
  CHECK(fake.Start());
  CHECK(StartOnline(fake));
  At(1000);
  const uint32_t t = live::BeginJoin(kRoomSid);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(live::FinishJoin(t) == 0);
  Frame(1001);
  CHECK(live::Counters().set_tickets == 0 && live::Counters().rejoins == 0);
  fake.AnswerNext(wire::kTypeRoomRejoin, 3);  // the server lost the room (Go rooms.go:299)
  fake.AnswerNext(wire::kTypeRoomRejoin, stop_status);
  fake.CloseConn();
  CHECK(WaitUntil([&] { return live::ProcessClient()->signins() == 2; }, 500));
  Frame(2000);
  CHECK(live::Counters().set_tickets == 1 && live::Counters().rejoins == 1);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomRejoin).size() == 1; }, 500));
  {
    const auto got = fake.received_of(wire::kTypeRoomRejoin);
    const auto m = got.empty() ? std::nullopt : wire::DecodeRoomRejoin(got[0].body);
    CHECK(m && m->sid == live::SidBytes(kRoomSid) && m->token == Tok77() && got[0].conn == 2);
  }
  QuietMs(100);
  Frame(2001);  // the status 3 taken: still re-joining
  Frame(6999);
  CHECK(live::Counters().rejoins == 1);
  Frame(7000);  // 5000 after the last
  CHECK(live::Counters().rejoins == 2);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRoomRejoin).size() == 2; }, 500));
  CHECK(WaitUntil([&] { Frame(7001); return g_log.Holds("rooms: re-join answered " + std::to_string(stop_status) + ": stopped"); }, 500));
  Frame(12000);
  Frame(17000);
  Frame(30000);
  CHECK(live::Counters().rejoins == 2);
  QuietMs(60);
  CHECK(fake.received_of(wire::kTypeRoomRejoin).size() == 2);
  live::ResetForTest();
}

static void HostNoRejoin() {
  FakeServer fake({});
  CHECK(fake.Start());
  CHECK(StartOnline(fake));
  At(1000);
  const live::CreateCall call = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 9, 9);
  CHECK(WaitUntil([&] { return live::Ready(call.ticket); }, 500));
  CHECK(live::FinishGameCreate(call.ticket) == 0);
  fake.CloseConn();
  CHECK(WaitUntil([&] { return live::ProcessClient()->signins() == 2; }, 500));
  Frame(1100);
  Frame(5000);
  CHECK(live::Counters().set_tickets == 1 && live::Counters().rejoins == 0);
  QuietMs(60);
  CHECK(fake.received_of(wire::kTypeRoomJoin).empty());
  live::ResetForTest();
}

// F4: a re-sign-in BEFORE the first OnFrame still shows as a rise over CarrierSigninsAtStart (the value read before the
// carrier's ticket), and the carrier starts its hello again with the new ticket (a HELLO0 more at the fake).
static void TicketRiseBeforeFirstFrame() {
  FakeServer fake({});
  CHECK(fake.Start());
  CHECK(StartOnline(fake));
  CHECK(live::CarrierSigninsAtStart() == 1);
  CHECK(WaitUntil([&] { return fake.udp_count(wire::kKindHello0) >= 1; }, 500));
  const size_t hello0 = fake.udp_count(wire::kKindHello0);
  fake.CloseConn();
  CHECK(WaitUntil([&] { return live::ProcessClient()->signins() == 2; }, 500));
  Frame(10);
  CHECK(live::Counters().set_tickets == 1);
  CHECK(WaitUntil([&] { return fake.udp_count(wire::kKindHello0) > hello0; }, 500));
  Frame(20);
  CHECK(live::Counters().set_tickets == 1);  // once per rise
  live::ResetForTest();
}

// PR-13b: RTT_REPORT through Post once the carrier has a server round trip; nothing while it has none.
static void RttReport() {
  {  // no carrier (its start made to fail): no value, no report
    FakeServer fake({});
    CHECK(fake.Start());
    live::ResetForTest();
    live::SetCarrierFailForTest(true);
    live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), g_ud, g_log.Sink());
    live::SetCarrierFailForTest(false);
    CHECK(live::Online() && !live::CarrierRunning());
    for (uint32_t t = 100; t < 30000; t += 3000) Frame(t);
    QuietMs(100);
    CHECK(fake.received_of(wire::kTypeRttReport).empty() && live::Counters().rtt_reports == 0);
    // R91: no carrier, no create and no join; the search needs none
    CHECK(live::BeginCreate(0x8000000000000009ull, {{"host", "3"}}, {}, 2, 0) == 0);
    CHECK(live::BeginJoin(kRoomSid) == 0);
    CHECK(live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 1, 1).ticket == 0);
    CHECK(live::BeginSearch() != 0);
    live::ResetForTest();
  }
  FakeServer fake({});
  CHECK(fake.Start());
  CHECK(StartOnline(fake));
  uint32_t t = 100;
  CHECK(WaitUntil([&] { Frame(t += 1); return live::Counters().rtt_reports == 1; }, 500));
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeRttReport).size() == 1; }, 500));
  const auto got = fake.received_of(wire::kTypeRttReport);
  CHECK(!got.empty() && wire::DecodeRttReport(got[0].body).has_value());
  Frame(t + 1);  // the same value, 1 ms later: not due
  CHECK(live::Counters().rtt_reports == 1);
  Frame(t + 10000);  // 10 s later: due again
  CHECK(live::Counters().rtt_reports == 2);
  live::ResetForTest();
}

// An offline start: no client to ask, every Begin refuses at once (R87).
static void Offline() {
  live::ResetForTest();
  live::AtPostSetup(Parsed({{"DOA4_RP", "online"}}), g_ud, g_log.Sink());
  CHECK(live::Started() == std::optional<live::Start>(live::Start::kOffline));
  CHECK(live::BeginSearch() == 0 && live::BeginJoin(kRoomSid) == 0);
  CHECK(live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 1, 1).ticket == 0);
  live::Report(wire::kTypeRoomDelete, kRoomSid);  // nothing to send it with: nothing happens
  live::OnFrame(100);
  live::ResetForTest();
}

// R84: the two xuid readers' decision.
static void OwnXuid() {
  FakeServer fake({});
  CHECK(fake.Start());
  CHECK(StartOnline(fake));
  CHECK(live::Xuid() == 0x0009000000010203ull);
  CHECK(live::OwnXuid(true, 1) == 0x0009000000010203ull);
  CHECK(live::OwnXuid(false, 1) == doa4::rp::Xuid(1) && live::OwnXuid(false, 2) == doa4::rp::Xuid(2));
  CHECK(live::IsOwnUser(0, 0x0009000000010203ull, true, 1));
  CHECK(!live::IsOwnUser(0, doa4::rp::Xuid(1), true, 1));  // the proof's copy-1 xuid is not this player under online
  CHECK(live::IsOwnUser(0, doa4::rp::Xuid(1), false, 1));
  CHECK(live::IsOwnUser(0, 0, true, 1) && !live::IsOwnUser(1, 0, true, 1));
  live::ResetForTest();
}

// Release plan Task 3 (DV4; rulings T3-R1, S2, S5; RoomStartedHookOnce): SetRoomStartedHook's hook runs once per move of
// the current sid from 0 to non-zero, at BeginJoin and at BeginCreate (through BeginGameCreate), a pending room
// included, on the thread that called Begin*, after the rooms mutex is released. The hook reads CurrentSid() on a helper
// thread (std::async) and waits at most 2 s: a hook run under r.mu cannot get the answer, and the timeout is a failed
// CHECK instead of a hung run. The future of a timed-out read is kept (its destructor would wait for the read), so the
// hook returns and the mutex is let go. Not for a Begin while another non-zero sid is current, nor for a second Begin of
// the current sid; again after the room ended; never once cleared.
static std::atomic<int> g_hook_runs{0};
static std::atomic<int> g_hook_timeouts{0};
static std::atomic<uint64_t> g_hook_sid{0};      // what CurrentSid() said inside the last run
static std::atomic<bool> g_hook_off_thread{false};  // a run on a thread other than the Begin* caller's
static std::thread::id g_hook_caller;
static std::mutex g_hook_kept_mu;
static std::vector<std::future<uint64_t>> g_hook_kept;

static void CountingHook() {
  ++g_hook_runs;
  if (std::this_thread::get_id() != g_hook_caller) g_hook_off_thread = true;
  std::future<uint64_t> read = std::async(std::launch::async, [] { return live::CurrentSid(); });
  if (read.wait_for(std::chrono::seconds(2)) == std::future_status::ready) {
    g_hook_sid = read.get();
  } else {
    ++g_hook_timeouts;
    g_hook_sid = 0;
    std::lock_guard<std::mutex> l(g_hook_kept_mu);
    g_hook_kept.push_back(std::move(read));
  }
}

static void RoomStartedHookOnce() {
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  g_hook_caller = std::this_thread::get_id();
  live::SetRoomStartedHook(CountingHook);
  At(1000);
  // 1. a join from no room: once, at the Begin, and the hook already sees the new sid
  uint32_t t = live::BeginJoin(kRoomSid);
  CHECK(t != 0);
  CHECK(g_hook_runs == 1);
  {
    const bool hook_ran_under_r_mu = g_hook_timeouts > 0;
    CHECK(!hook_ran_under_r_mu);
  }
  CHECK(g_hook_sid == kRoomSid);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(live::FinishJoin(t) == 0 && live::CurrentSid() == kRoomSid);
  // 2. the same sid again while it is current: no second run
  t = live::BeginJoin(kRoomSid);
  CHECK(t != 0 && g_hook_runs == 1);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(live::FinishJoin(t) == 0 && live::CurrentSid() == kRoomSid);
  // 2b. a join of ANOTHER room while this one is current: the sid does not move from 0, no run (probe E7's row)
  const uint64_t other = 0x80AABBCCDDEEFF21ull;
  t = live::BeginJoin(other);
  CHECK(t != 0 && live::CurrentSid() == other);
  CHECK(g_hook_runs == 1);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(live::FinishJoin(t) == 0 && live::CurrentSid() == other);
  // 3. a host create while another non-zero sid is current (R298's order without the leave): no run
  const live::CreateCall c1 =
      live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x0011223344556611ull, 0x61);
  CHECK(c1.ticket != 0 && c1.host && c1.sid != kRoomSid && live::CurrentSid() == c1.sid);
  CHECK(g_hook_runs == 1);
  CHECK(WaitUntil([&] { return live::Ready(c1.ticket); }, 500));
  CHECK(live::FinishGameCreate(c1.ticket) == 0 && live::CurrentSid() == c1.sid);
  // 4. the room ends (the host's delete), then a create again: runs again
  live::Report(*live::ReportTypeFor(0x000B0011), c1.sid);
  CHECK(live::CurrentSid() == 0);
  const live::CreateCall c2 =
      live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x0011223344556612ull, 0x62);
  CHECK(c2.ticket != 0 && c2.host && c2.sid != c1.sid);
  CHECK(g_hook_runs == 2 && g_hook_sid == c2.sid);
  CHECK(WaitUntil([&] { return live::Ready(c2.ticket); }, 500));
  CHECK(live::FinishGameCreate(c2.ticket) == 0);
  live::Report(*live::ReportTypeFor(0x000B0011), c2.sid);
  CHECK(live::CurrentSid() == 0);
  // 5. T3-R1: a join that then fails: the hook ran at its Begin (a pending room counts), once; the sid is 0 again
  fake.AnswerNext(wire::kTypeRoomJoin, 4);  // Go rooms.go:307 (full)
  t = live::BeginJoin(kRoomSid);
  CHECK(t != 0 && g_hook_runs == 3 && g_hook_sid == kRoomSid);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(live::FinishJoin(t) == 0x80004005u && live::CurrentSid() == 0);
  CHECK(g_hook_runs == 3);
  // 6. cleared: no call, no crash, and the room still starts
  live::SetRoomStartedHook({});
  t = live::BeginJoin(kRoomSid);
  CHECK(t != 0 && live::CurrentSid() == kRoomSid && g_hook_runs == 3);
  CHECK(WaitUntil([&] { return live::Ready(t); }, 500));
  CHECK(live::FinishJoin(t) == 0);
  {
    const bool hook_ran_under_r_mu = g_hook_timeouts > 0;
    CHECK(!hook_ran_under_r_mu);
  }
  CHECK(!g_hook_off_thread);
  live::ResetForTest();
  std::lock_guard<std::mutex> l(g_hook_kept_mu);
  g_hook_kept.clear();  // a timed-out read finishes once the mutex is free
}

// ---- match-wait Task 8a: InputsOnly, and what ResetForTest resets (m6) ----
// The datagrams reach the process carrier's ring as RELAYs from the fake server (SendUdp). The netmatch block is a local
// buffer given to SetMatchBlock, its offsets literals (+0 state, +4 members, +8 match id, +24 the ids, big-endian;
// rpo_match.h's table, the game's step sub_8242F6E0). Inputs are built by hand from rpo_match.h's layout.
static constexpr uint64_t kMwMatchA = 0x00000A11CE000077ull, kMwMatchB = 0x00000B0B0B000099ull;
// The host is the other fighter; the stranger is the room's third member, in no match table. Their ids are their numbers'
// own (rpo_addr.h XuidOf, by hand): the live carrier drops a type-9 that names anyone but its sender.
static constexpr uint32_t kMwStrangerNumber = 0x0D0E0F;
static constexpr uint64_t kMwMe = 0x00000C0C0C000011ull, kMwOther = 0x00090000000A0B0Cull;
static constexpr uint64_t kMwStranger = 0x00090000000D0E0Full;
static uint8_t g_mw_block[14616];  // match::kNetmatchReadSize; static: a block must outlive every Recv

static void MwPut(uint8_t* p, uint64_t v, int n) {
  for (int i = 0; i < n; ++i) p[i] = uint8_t(v >> (8 * (n - 1 - i)));
}
static Bytes MwInput(uint64_t match_id, uint64_t sender, uint32_t frame) {  // 53 bytes: one count
  Bytes b(53, uint8_t(frame));
  MwPut(b.data(), 51, 2);
  b[2] = 9;
  MwPut(b.data() + 3, match_id, 8);
  MwPut(b.data() + 11, 0, 2);
  MwPut(b.data() + 13, sender, 8);
  MwPut(b.data() + 21, frame, 4);
  return b;
}
// An online start that is in the room kRoomSid with the host as its other member (and the stranger as a third when
// asked for); true once the carrier has the room.
static bool MwJoin(FakeServer& fake, const Env& extra = {}, bool with_stranger = false) {
  if (!fake.Start() || !StartOnline(fake, extra)) return false;
  At(2000);
  const uint32_t t = live::BeginJoin(kRoomSid);
  if (t == 0 || !WaitUntil([&] { return live::Ready(t); }, 500) || live::FinishJoin(t) != 0) return false;
  wire::Members ms;
  ms.sid = live::SidBytes(kRoomSid);
  ms.token = Tok77();
  ms.members = {M(kHostNumber, "HOST", 1), M(0x010203, "ME", 0)};
  if (with_stranger) ms.members.push_back(M(kMwStrangerNumber, "THIRD", 0));
  fake.PushMembers(ms);
  return WaitUntil([&] { Frame(2100); return live::CurrentMembers().has_value(); }, 500) &&
         WaitUntil([&] { return fake.udp_count(wire::kKindHello0) >= 1; }, 500) && live::MatchCarrier() != nullptr;
}
// Member `from`'s `payload` into the carrier's ring; true once the carrier delivered it.
static bool MwFeed(FakeServer& fake, const Bytes& payload, uint32_t from = kHostNumber) {
  doa4::rpo::Carrier* k = live::MatchCarrier();
  if (k == nullptr) return false;
  const uint32_t d0 = k->counters().delivered;
  wire::Relay r;
  r.token = Tok77();
  r.from = from;
  r.to = 0x010203;
  r.chan = 0;
  r.payload = payload;
  return fake.SendUdp(wire::Encode(r)) && WaitUntil([&] { return k->counters().delivered == d0 + 1; }, 500);
}
static bool MwRecvIs(const Bytes& want, uint32_t want_from = kHostNumber) {
  Bytes d;
  uint32_t from = 0;
  return live::GamePort().Recv(&d, &from) && d == want && from == want_from;
}
static bool MwRecvNone() {
  Bytes d;
  uint32_t from = 0;
  return !live::GamePort().Recv(&d, &from);
}

static void InputsOnlyRecv() {
  const Bytes ctl = MwInput(kMwMatchA, kMwOther, 0x80000005u), a5 = MwInput(kMwMatchA, kMwOther, 5);
  const Bytes strange = MwInput(kMwMatchA, kMwStranger, 6), a6 = MwInput(kMwMatchA, kMwOther, 6);
  const Bytes b7 = MwInput(kMwMatchB, kMwOther, 7);
  Bytes short21 = MwInput(kMwMatchA, kMwOther, 8);
  short21.resize(21);
  short21[2] = 4;  // not a type-9 (the guard refuses a short one): a steady small datagram of the game
  {
    FakeServer fake({});
    CHECK(MwJoin(fake, {}, true));
    MwPut(g_mw_block + 0, 3, 4);
    MwPut(g_mw_block + 4, 2, 4);
    MwPut(g_mw_block + 8, kMwMatchA, 8);
    MwPut(g_mw_block + 24, kMwMe, 8);
    MwPut(g_mw_block + 32, kMwOther, 8);
    CHECK(!live::MatchGuardOn() && live::NonmemberInputs() == 0);
    live::SetMatchBlock(g_mw_block);
    CHECK(MwFeed(fake, ctl) && MwFeed(fake, a5) && MwFeed(fake, strange, kMwStrangerNumber));
    for (const Bytes& b : {a6, short21, b7}) CHECK(MwFeed(fake, b));
    {
      live::InputsOnly only(kMwMatchA);
      CHECK(MwRecvIs(a5));
      CHECK(live::MatchGuardOn() && live::NonmemberInputs() == 0);
      {
        live::InputsOnly inner(kMwMatchB);  // D2: changes nothing
        CHECK(MwRecvIs(a6));                // the stranger's input of match A before it was taken and refused
        CHECK(live::NonmemberInputs() == 1);
      }
      CHECK(MwRecvNone());  // the inner one's end did not end the outer one
      bool other_thread = false;
      std::thread([&] { other_thread = MwRecvIs(ctl); }).join();  // another thread takes as always: the ring's front
      CHECK(other_thread);
    }
    CHECK(MwRecvIs(short21));
    CHECK(MwRecvIs(b7));
    CHECK(MwRecvNone());
    CHECK(live::NonmemberInputs() == 1);
    live::SetMatchRepeats(0);
    live::ResetForTest();
    CHECK(!live::MatchGuardOn() && live::NonmemberInputs() == 0);  // PLAN CHECK A4
  }
  {  // m6: after the reset no block is set (a stranger's input passes, the guard stays off) and K is 4 again
    FakeServer fake({});
    CHECK(MwJoin(fake, {}, true));
    CHECK(MwFeed(fake, strange, kMwStrangerNumber));
    CHECK(MwRecvIs(strange, kMwStrangerNumber));
    CHECK(!live::MatchGuardOn() && live::NonmemberInputs() == 0);
    {  // the wiring of owns_sender: the third member plays the host's input; the host's own one after it arrives
      const uint32_t f0 = live::MatchCarrier()->counters().input_forged;
      wire::Relay forged;
      forged.token = Tok77();
      forged.from = kMwStrangerNumber;
      forged.to = 0x010203;
      forged.chan = 0;
      forged.payload = a6;
      CHECK(fake.SendUdp(wire::Encode(forged)));
      CHECK(MwFeed(fake, a5));
      CHECK(live::MatchCarrier()->counters().input_forged == f0 + 1);
      CHECK(MwRecvIs(a5) && MwRecvNone());
    }
    const Bytes s1 = MwInput(kMwMatchA, kMwMe, 1), s2 = MwInput(kMwMatchA, kMwMe, 2);
    CHECK(live::GamePort().Send(kHostNumber, s1) && live::GamePort().Send(kHostNumber, s2));
    std::vector<Bytes> sent;
    CHECK(WaitUntil(
        [&] {
          sent.clear();
          for (const auto& d : fake.udp_received()) {
            const auto m = wire::DecodeRelay(d);
            if (m && m->chan == 0 && m->to == kHostNumber) sent.push_back(m->payload);
          }
          return sent.size() == 2;
        },
        500));
    CHECK(sent.size() == 2 && sent[0] == s1);
    // rpo_match.h's bundle: u16 0xFFB1, u8 version 1, u8 n = 2 pieces
    CHECK(sent.size() == 2 && sent[1].size() > 4 && sent[1][0] == 0xFF && sent[1][1] == 0xB1 && sent[1][3] == 2);
    live::ResetForTest();
  }
}

// ---- the in-match desync check: OnFightRow, the packets of the other fighter, the line and the notice ----
// The rule itself is rpo_desync_host_test.cpp's; here: who sends to whom, what reaches the rule, and what a finding does.
static constexpr uint64_t kMwOwn = 0x0009000000010203ull;  // the id of our own number, 0x010203
static Bytes MwDigest(uint64_t match, uint32_t tick, uint64_t s0, uint64_t s1, uint64_t rn) {
  namespace ds = doa4::rpo::desync;
  const auto d = ds::Pack({ds::MatchKey(match), tick, ds::PackState(s0, s1, rn)});
  return Bytes(d.begin(), d.end());
}
// A digest from `from`, then a plain game datagram behind it on the same socket: once the game has that one, the digest
// was handled too, and it did not reach the game.
static bool MwDigestIn(FakeServer& fake, const Bytes& digest, uint32_t from = kHostNumber) {
  static uint32_t frame = 1000;
  wire::Relay r;
  r.token = Tok77();
  r.from = from;
  r.to = 0x010203;
  r.chan = 0;
  r.payload = digest;
  const Bytes after = MwInput(kMwMatchA, kMwOther, ++frame);
  return fake.SendUdp(wire::Encode(r)) && MwFeed(fake, after) && MwRecvIs(after) && MwRecvNone();
}
static bool MwSentIs(FakeServer& fake, const std::vector<Bytes>& want);  // below
static size_t MwCountTo(FakeServer& fake, uint32_t to) {
  size_t n = 0;
  for (const auto& d : fake.udp_received()) {
    const auto m = wire::DecodeRelay(d);
    n += m && m->chan == 0 && m->to == to;
  }
  return n;
}
static void MwFight(uint64_t match, std::initializer_list<uint64_t> ids) {
  std::memset(g_mw_block, 0, 64);
  MwPut(g_mw_block + 0, 3, 4);
  MwPut(g_mw_block + 4, ids.size(), 4);
  MwPut(g_mw_block + 8, match, 8);
  int i = 0;
  for (const uint64_t id : ids) MwPut(g_mw_block + 24 + 8 * i++, id, 8);
  live::SetMatchBlock(g_mw_block);
}

static void FightDesync() {
  const uint64_t h = 1ull << 60;  // the digest carries the high bits
  const std::string notice =
      "This match is out of sync: your game and HOST's no longer agree. If the results differ, it won't count.";
  auto said = [&](const std::string& part) {  // how many lines of the log hold `part`
    std::lock_guard<std::mutex> lock(g_log.mu);
    int lines_with = 0;
    for (const auto& l : g_log.lines) lines_with += l.find(part) != std::string::npos;
    return lines_with;
  };
  {
    FakeServer fake({});
    CHECK(MwJoin(fake, {}, true));
    live::SetMatchRepeats(0);
    MwFight(kMwMatchA, {kMwOwn, kMwOther});
    for (uint32_t t = 1; t <= 60; ++t) live::OnFightRow(kMwMatchA, t, t * h, 0, 0);
    // one digest every 30 ticks, to the other fighter only
    CHECK(MwSentIs(fake, {MwDigest(kMwMatchA, 30, 30 * h, 0, 0), MwDigest(kMwMatchA, 60, 60 * h, 0, 0)}));
    CHECK(MwCountTo(fake, kMwStrangerNumber) == 0);
    // the same digest back: in sync; a third member's digests are not looked at
    CHECK(MwDigestIn(fake, MwDigest(kMwMatchA, 60, 60 * h, 0, 0)));
    CHECK(MwDigestIn(fake, MwDigest(kMwMatchA, 60, 1 * h, 0, 0), kMwStrangerNumber));
    CHECK(MwDigestIn(fake, MwDigest(kMwMatchA, 90, 1 * h, 0, 0), kMwStrangerNumber));
    CHECK(MwDigestIn(fake, Bytes{0xFF, 0xB4, 1}));  // a bad one is kept from the game too
    live::OnFightRow(kMwMatchA, 90, 2 * h, 0, 0);
    CHECK(MwDigestIn(fake, MwDigest(kMwMatchA, 90, 2 * h, 1 * h, 0)));  // the first tick that differs
    live::OnFightRow(kMwMatchA, 91, 0, 0, 0);
    CHECK(said("desync: match ") == 1 && said(": checked 1 times, no difference") == 1);
    CHECK(said("out of sync") == 0 && live::CurrentFriendToast().empty());
    CHECK(MwDigestIn(fake, MwDigest(kMwMatchA, 120, 2 * h, 1 * h, 0)));
    live::OnFightRow(kMwMatchA, 120, 2 * h, 0, 0);  // the second one
    CHECK(said("desync: out of sync with HOST (number 658188): match ") == 1);
    CHECK(said(" tick 120, side 1 differs (ours ") == 1);
    CHECK(live::CurrentFriendToast() == notice);
    CHECK(MwDigestIn(fake, MwDigest(kMwMatchA, 150, 2 * h, 1 * h, 0)));
    live::OnFightRow(kMwMatchA, 150, 2 * h, 0, 0);
    CHECK(said("out of sync") == 1);  // told once
    // the next match, and this time their digest is there first: its line is said too
    CHECK(MwDigestIn(fake, MwDigest(kMwMatchB, 30, 5 * h, 0, 0)));
    MwFight(kMwMatchB, {kMwOwn, kMwOther});
    live::OnFightRow(kMwMatchB, 30, 5 * h, 0, 0);
    CHECK(said(": checked 1 times, no difference") == 2);
    live::ResetForTest();
  }
  {  // a copy that only watches: nothing sent, nothing found; the same with a match table of another match, or none
    FakeServer fake({});
    CHECK(MwJoin(fake, {}, true));
    live::SetMatchRepeats(0);
    auto differ = [&](uint32_t from_tick) {
      for (uint32_t t = from_tick; t < from_tick + 120; t += 30) {
        live::OnFightRow(kMwMatchA, t, h, 0, 0);
        CHECK(MwDigestIn(fake, MwDigest(kMwMatchA, t, 2 * h, 0, 0)));
      }
      live::OnFightRow(kMwMatchA, from_tick + 121, h, 0, 0);
    };
    live::OnFightRow(kMwMatchA, 30, h, 0, 0);  // no table yet
    MwFight(kMwMatchA, {kMwOther, kMwStranger});
    differ(60);
    MwFight(kMwMatchB, {kMwOwn, kMwOther});
    differ(210);
    CHECK(MwCountTo(fake, kHostNumber) == 0 && MwCountTo(fake, kMwStrangerNumber) == 0);
    CHECK(said("out of sync") == 0 && live::CurrentFriendToast().empty());
    MwFight(kMwMatchA, {kMwOwn, kMwOther});  // and as a fighter it is all looked at
    differ(360);
    CHECK(said("out of sync") == 1);
    live::ResetForTest();
  }
  live::SetMatchBlock(nullptr);
  live::OnFightRow(kMwMatchA, 30, h, 0, 0);  // offline: nothing to do, no crash
}

// ---- lobby datagrams and rollback: what GamePort().Recv gives after a load (the rule is rpo_match_host_test.cpp's) ----
static void LobbyReplayRecv() {
  const auto lobby = [](uint8_t type, uint8_t mark) {
    Bytes b(43, mark);
    MwPut(b.data(), 41, 2);
    b[2] = type;
    MwPut(b.data() + 11, 0, 2);
    return b;
  };
  const Bytes join = lobby(0, 1), list = lobby(10, 2), later = lobby(6, 3), beat = lobby(8, 4);
  const Bytes a5 = MwInput(kMwMatchA, kMwOther, 5);
  FakeServer fake({});
  CHECK(MwJoin(fake, {}, true));
  CHECK(MwFeed(fake, beat) && MwRecvIs(beat));  // no fight yet: not noted
  live::LobbyReplayHead(20);
  CHECK(MwFeed(fake, join, kMwStrangerNumber) && MwRecvIs(join, kMwStrangerNumber));
  live::LobbyReplayHead(21);
  CHECK(MwFeed(fake, list) && MwRecvIs(list));
  CHECK(MwRecvNone());
  CHECK(MwFeed(fake, later) && MwFeed(fake, a5));  // came, not taken yet
  CHECK(live::LobbyReplayRewind(20).size() == 2);
  {
    live::InputsOnly only(kMwMatchA);  // the fight's own wait for inputs gets none of them
    CHECK(MwRecvIs(a5));
  }
  CHECK(MwRecvIs(join, kMwStrangerNumber));  // the undone ones first, then what is new
  CHECK(MwRecvIs(list));
  CHECK(MwRecvIs(later));
  CHECK(MwRecvNone());
  CHECK(live::LobbyReplayRewind(20).size() == 3);  // a second load undoes them all
  live::LobbyReplayOff();                   // the fight ends: they are still given
  CHECK(MwRecvIs(join, kMwStrangerNumber) && MwRecvIs(list) && MwRecvIs(later) && MwRecvNone());
  live::LobbyReplayHead(5);
  CHECK(MwFeed(fake, join) && MwRecvIs(join));
  CHECK(live::LobbyReplayRewind(5).size() == 1);
  live::ResetForTest();  // out of the room: nothing is owed to the next one
  FakeServer next({});
  CHECK(MwJoin(next));
  CHECK(MwRecvNone());
  live::ResetForTest();
}

// ---- match-wait Task 8b, Part 1: the test switch DOA4_RPO_SIM_DROP_END_ACKS, from the start to GamePort().Send ----
// The rule itself is rpo_match_host_test.cpp's (EndAckDropper); here: the switch's route, the clock (SetClockForTest),
// what reaches the wire, the line, and what ResetForTest clears. The end acks are the shortest (25 bytes), told apart by
// their sender.
static Bytes MwEndAck(uint64_t sender) {
  Bytes b = MwInput(kMwMatchA, sender, 0xFFFFFFFCu);
  b.resize(25);
  MwPut(b.data(), 23, 2);
  return b;
}
static std::vector<Bytes> MwSent(FakeServer& fake) {  // what the server was sent for the host, in order
  std::vector<Bytes> sent;
  for (const auto& d : fake.udp_received()) {
    const auto m = wire::DecodeRelay(d);
    if (m && m->chan == 0 && m->to == kHostNumber) sent.push_back(m->payload);
  }
  return sent;
}
static bool MwSentIs(FakeServer& fake, const std::vector<Bytes>& want) {
  return WaitUntil([&] { return MwSent(fake).size() >= want.size(); }, 500) && MwSent(fake) == want;
}
static int MwDropLines() {
  std::lock_guard<std::mutex> lock(g_log.mu);
  int n = 0;
  for (const auto& l : g_log.lines) n += l == "test: end ack dropped";
  return n;
}

static void DropEndAcks() {
  const Env on = {{"DOA4_RPO_SIM_DROP_END_ACKS", "1"}};
  const Bytes a1 = MwEndAck(kMwMe), a2 = MwEndAck(kMwOther), a3 = MwEndAck(kMwStranger);
  const Bytes notice = MwInput(kMwMatchA, kMwMe, 0xFFFFFFFDu);
  {
    FakeServer fake({});
    CHECK(MwJoin(fake, on));
    At(5000);
    CHECK(live::GamePort().Send(kHostNumber, a1));  // dropped: true all the same
    QuietMs(100);
    CHECK(MwSent(fake).empty());
    CHECK(MwDropLines() == 1);
    CHECK(live::GamePort().Send(kHostNumber, a2));  // at once
    CHECK(MwSentIs(fake, {a2}));
    At(5999);
    CHECK(live::GamePort().Send(kHostNumber, a3));
    CHECK(MwSentIs(fake, {a2, a3}));
    CHECK(MwDropLines() == 1);
    At(6999);  // 1000 ms after the one that passed
    CHECK(live::GamePort().Send(kHostNumber, a1));
    CHECK(live::GamePort().Send(kHostNumber, notice));  // not an end ack
    CHECK(MwSentIs(fake, {a2, a3, notice}));
    CHECK(MwDropLines() == 2);
    live::ResetForTest();  // the flag too: no carrier, no drop
    CHECK(!live::GamePort().Send(kHostNumber, a1));
  }
  {  // a new start after the reset: its first end ack is a first one again, at the same clock value
    FakeServer fake({});
    CHECK(MwJoin(fake, on));
    At(6999);
    CHECK(live::GamePort().Send(kHostNumber, a1));
    CHECK(live::GamePort().Send(kHostNumber, a2));
    CHECK(MwSentIs(fake, {a2}));
    CHECK(MwDropLines() == 1);
  }
  {  // off, the default (a start after one with the switch on): all reach the wire, no line
    FakeServer fake({});
    CHECK(MwJoin(fake));
    At(9000);
    CHECK(live::GamePort().Send(kHostNumber, a1));
    At(20000);
    CHECK(live::GamePort().Send(kHostNumber, a2) && live::GamePort().Send(kHostNumber, notice));
    CHECK(MwSentIs(fake, {a1, a2, notice}));
    CHECK(MwDropLines() == 0);
    live::ResetForTest();
  }
}

// ---- match-wait Task 8b, Part 2: GamePort().Send keeps the lead's end notice; ResendEnd, ClearEnd ----
// The block and the datagrams are the stand-ins above (a notice: 53 bytes, type 9, frame word -3). What is read is the
// wire: every chan 0 RELAY the server got, with its destination. The pure rules are rpo_match_host_test.cpp's.
static constexpr uint32_t kThirdNumber = 0x0A0B0E;
using MwTo = std::pair<uint32_t, Bytes>;
static std::vector<MwTo> MwWire(FakeServer& fake) {
  std::vector<MwTo> out;
  for (const auto& d : fake.udp_received()) {
    const auto m = wire::DecodeRelay(d);
    if (m && m->chan == 0) out.push_back({m->to, m->payload});
  }
  return out;
}
static bool MwWireIs(FakeServer& fake, const std::vector<MwTo>& want) {
  return WaitUntil([&] { return MwWire(fake).size() >= want.size(); }, 500) && MwWire(fake) == want;
}
static void MwState(uint32_t state, uint64_t match_id) {
  MwPut(g_mw_block + 0, state, 4);
  MwPut(g_mw_block + 8, match_id, 8);
}
static bool MwThirdJoins(FakeServer& fake) {
  wire::Members ms;
  ms.sid = live::SidBytes(kRoomSid);
  ms.token = Tok77();
  ms.members = {M(kHostNumber, "HOST", 1), M(0x010203, "ME", 0), M(kThirdNumber, "THIRD", 0)};
  fake.PushMembers(ms);
  return WaitUntil([&] {
    Frame(2200);
    const auto m = live::CurrentMembers();
    return m && m->members.size() == 3;
  }, 500);
}

static void EndNoticeKeptAndResent() {
  const Bytes n = MwInput(kMwMatchA, kMwMe, 0xFFFFFFFDu);
  Bytes n2 = n;  // the same notice, newer bytes
  n2[40] = 0x5A;
  const MwTo h{kHostNumber, n}, h2{kHostNumber, n2}, t2{kThirdNumber, n2};
  std::vector<MwTo> want;
  {
    FakeServer fake({});
    CHECK(MwJoin(fake));
    live::SetMatchBlock(g_mw_block);
    CHECK(live::ResendEnd(kMwMatchA) == 0 && live::ResendEnd(0) == 0);  // nothing kept
    MwState(2, kMwMatchA);
    CHECK(live::GamePort().Send(kHostNumber, n));
    CHECK(live::ResendEnd(kMwMatchA) == 1);
    CHECK(live::ResendEnd(kMwMatchA) == 1);
    want = {h, h, h};
    CHECK(MwWireIs(fake, want));
    CHECK(live::ResendEnd(kMwMatchB) == 0 && live::ResendEnd(0) == 0);
    // a destination the carrier refuses (no member yet) is kept all the same
    CHECK(!live::GamePort().Send(kThirdNumber, n2));
    CHECK(live::ResendEnd(kMwMatchA) == 1);
    want.push_back(h2);
    CHECK(MwWireIs(fake, want));
    live::ClearEnd();  // again with the refused one first: it does not end the resend
    CHECK(!live::GamePort().Send(kThirdNumber, n2));
    CHECK(live::GamePort().Send(kHostNumber, n2));
    CHECK(live::ResendEnd(kMwMatchA) == 1);
    want.push_back(h2);
    want.push_back(h2);
    CHECK(MwWireIs(fake, want));
    CHECK(MwThirdJoins(fake));
    CHECK(live::ResendEnd(kMwMatchA) == 2);  // each once, the newest bytes
    want.push_back(t2);
    want.push_back(h2);
    CHECK(MwWireIs(fake, want));
    // ResendEnd reads no state: OnFrameTop asks in state 2 only
    live::ClearEnd();
    CHECK(live::ResendEnd(kMwMatchA) == 0);
    CHECK(live::GamePort().Send(kThirdNumber, n2));  // kept anew, with this destination only
    CHECK(live::ResendEnd(kMwMatchA) == 1);
    want.push_back(t2);
    want.push_back(t2);
    CHECK(MwWireIs(fake, want));
    QuietMs(100);
    CHECK(MwWireIs(fake, want));  // nothing else came
    live::ResetForTest();
    CHECK(live::ResendEnd(kMwMatchA) == 0);
    live::SetMatchBlock(g_mw_block);  // kept, and no carrier
    CHECK(!live::GamePort().Send(kHostNumber, n));
    CHECK(live::ResendEnd(kMwMatchA) == 0);
  }
  {  // a new start: ResetForTest cleared what was kept
    FakeServer fake({});
    CHECK(MwJoin(fake));
    CHECK(MwThirdJoins(fake));
    live::SetMatchBlock(g_mw_block);
    CHECK(live::ResendEnd(kMwMatchA) == 0);
    live::ResetForTest();
  }
}

// What is kept: an end notice, with a block set, state 2 and the block's id; the rest is handed on and not kept, and it
// does not touch what is kept.
static void EndNoticeKeptOnlyWhenCurrent() {
  const Bytes n = MwInput(kMwMatchA, kMwMe, 0xFFFFFFFDu);
  Bytes other = n;
  other[40] = 0x5A;
  FakeServer fake({});
  CHECK(MwJoin(fake));
  std::vector<MwTo> want;
  CHECK(live::GamePort().Send(kHostNumber, n));  // no block
  MwState(2, kMwMatchA);
  live::SetMatchBlock(g_mw_block);
  CHECK(live::ResendEnd(kMwMatchA) == 0);
  want.push_back({kHostNumber, n});
  const std::pair<uint32_t, uint64_t> not_now[] = {
      {0, kMwMatchA}, {1, kMwMatchA}, {3, kMwMatchA}, {2, kMwMatchB}, {2, 0}, {2, kMwMatchA ^ 1}, {2, kMwMatchA ^ (1ull << 63)}};
  for (const auto& [state, id] : not_now) {
    MwState(state, id);
    CHECK(live::GamePort().Send(kHostNumber, n));
    CHECK(live::ResendEnd(kMwMatchA) == 0 && live::ResendEnd(id) == 0);
    want.push_back({kHostNumber, n});
  }
  CHECK(MwWireIs(fake, want));
  MwState(2, kMwMatchA);
  for (uint32_t word : {0xFFFFFFFCu, 0xFFFFFFFEu, 0xFFFFFFFFu, 0x80000005u, 5u}) {
    const Bytes c = MwInput(kMwMatchA, kMwMe, word);
    CHECK(live::GamePort().Send(kHostNumber, c));
    CHECK(live::ResendEnd(kMwMatchA) == 0);
    want.push_back({kHostNumber, c});
  }
  CHECK(MwWireIs(fake, want));
  CHECK(live::GamePort().Send(kHostNumber, n));  // kept
  want.push_back({kHostNumber, n});
  const std::pair<uint32_t, uint64_t> after[] = {{0, kMwMatchA}, {3, kMwMatchA}, {2, kMwMatchB}};
  for (const auto& [state, id] : after) {
    MwState(state, id);
    CHECK(live::GamePort().Send(kHostNumber, other));
    CHECK(live::ResendEnd(kMwMatchA) == 1);  // the kept one, its own bytes
    want.push_back({kHostNumber, other});
    want.push_back({kHostNumber, n});
  }
  live::SetMatchBlock(nullptr);  // and with no block
  MwState(2, kMwMatchA);
  CHECK(live::GamePort().Send(kHostNumber, other));
  CHECK(live::ResendEnd(kMwMatchA) == 1);
  want.push_back({kHostNumber, other});
  want.push_back({kHostNumber, n});
  // a notice of the next match replaces it
  Bytes b = MwInput(kMwMatchB, kMwMe, 0xFFFFFFFDu);
  live::SetMatchBlock(g_mw_block);
  MwState(2, kMwMatchB);
  CHECK(live::GamePort().Send(kHostNumber, b));
  CHECK(live::ResendEnd(kMwMatchA) == 0 && live::ResendEnd(kMwMatchB) == 1);
  want.push_back({kHostNumber, b});
  want.push_back({kHostNumber, b});
  CHECK(MwWireIs(fake, want));
  live::ResetForTest();
}

// With the drop switch on: the notice and its resends go out (the switch drops end acks only), and a dropped end ack is
// still dropped. A guard: the switch's rule never takes a notice.
static void EndNoticeWithDropSwitch() {
  const Bytes n = MwInput(kMwMatchA, kMwMe, 0xFFFFFFFDu), ack = MwEndAck(kMwMe);
  FakeServer fake({});
  CHECK(MwJoin(fake, {{"DOA4_RPO_SIM_DROP_END_ACKS", "1"}}));
  live::SetMatchBlock(g_mw_block);
  MwState(2, kMwMatchA);
  At(5000);
  CHECK(live::GamePort().Send(kHostNumber, n));
  CHECK(live::GamePort().Send(kHostNumber, ack));  // dropped
  CHECK(live::ResendEnd(kMwMatchA) == 1);
  CHECK(MwWireIs(fake, {{kHostNumber, n}, {kHostNumber, n}}));
  CHECK(MwDropLines() == 1);
  live::ResetForTest();
}

// Release plan 3, item 6 (RoomPings): this copy's ping to each OTHER member of the current room, in MEMBERS order. The
// carrier's values come through SetPingsForTest. Each row names the wrong version it excludes.
static void RoomPingsRows() {
  using Got = std::vector<live::RoomPing>;
  FakeServer fake({});
  CHECK(fake.Start());
  std::map<uint32_t, uint32_t> value;
  std::mutex value_mu;
  const auto seam = [&](std::map<uint32_t, uint32_t> v, std::optional<uint32_t> server) {
    std::lock_guard<std::mutex> l(value_mu);
    value = std::move(v);
    live::SetPingsForTest(
        [&](uint32_t n) -> std::optional<uint32_t> {
          std::lock_guard<std::mutex> l2(value_mu);
          const auto it = value.find(n);
          return it == value.end() ? std::nullopt : std::optional<uint32_t>(it->second);
        },
        [server]() { return server; });
  };
  CHECK(live::RoomPings().empty());  // (d) before any start
  CHECK(StartOnline(fake));
  seam({{kHostNumber, 92}}, 40);
  // (d) a create whose MEMBERS have not arrived: a sid, no members
  At(1000);
  const live::CreateCall pending =
      live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x5151, 0x77);
  CHECK(pending.ticket != 0 && live::CurrentSid() != 0);
  CHECK(live::RoomPings().empty());
  CHECK(WaitUntil([&] { return live::Ready(pending.ticket); }, 500));
  CHECK(live::FinishGameCreate(pending.ticket) == 0 && live::Hosting());
  const uint64_t sid = pending.sid;
  const auto push = [&](std::vector<wire::Member> members, size_t want) {
    wire::Members ms;
    ms.sid = live::SidBytes(sid);
    ms.token = Tok77();
    ms.members = std::move(members);
    fake.PushMembers(ms);
    CHECK(WaitUntil([&] {
      Frame(1001);
      const auto m = live::CurrentMembers();
      return m && m->members.size() == want;
    }, 500));
  };
  push({M(0x010203, "ME", 1), M(kHostNumber, "JOINER", 0)}, 2);
  // (a) the other member, our own number left out, with the carrier's median and delay_ms
  CHECK(live::RoomPings() == (Got{{kHostNumber, "JOINER", 92u, 92u}}));
  {  // (g) no log line per call: 20 calls give fewer than 20 lines (other threads may log a line or two meanwhile)
    g_log.Take();
    for (int n = 0; n < 20; ++n) live::RoomPings();
    CHECK(g_log.Take().size() < 20);
  }
  // (b) a member with no value yet: no number
  seam({}, 40);
  CHECK(live::RoomPings() == (Got{{kHostNumber, "JOINER", std::nullopt, std::nullopt}}));
  // (f) the seam holds only the server's round trip: no sum (PingFor's kServerSum), and no read of the carrier either
  live::SetPingsForTest({}, [] { return std::optional<uint32_t>(40); });
  CHECK(live::RoomPings() == (Got{{kHostNumber, "JOINER", std::nullopt, std::nullopt}}));
  // (e) the cap
  seam({{kHostNumber, 100000}}, std::nullopt);
  CHECK(live::RoomPings() == (Got{{kHostNumber, "JOINER", live::kMaxPingMs, live::kMaxPingMs}}));
  // (c) our own number in the MIDDLE, B above A: the MEMBERS order, never a sort, never "skip the first"
  seam({{0x0A0B0E, 50}, {0x0A0B0D, 60}}, std::nullopt);
  push({M(0x0A0B0E, "BEE", 0), M(0x010203, "ME", 1), M(0x0A0B0D, "AYE", 0)}, 3);
  CHECK(live::RoomPings() == (Got{{0x0A0B0E, "BEE", 50u, 50u}, {0x0A0B0D, "AYE", 60u, 60u}}));
  push({M(0x010203, "ME", 1), M(0x0A0B0D, "AYE", 0)}, 2);  // B left: its entry is gone
  CHECK(live::RoomPings() == (Got{{0x0A0B0D, "AYE", 60u, 60u}}));
  // (d) the room ended (the host's delete): nothing, whatever the seam says
  live::Report(*live::ReportTypeFor(0x000B0011), sid);
  CHECK(live::CurrentSid() == 0 && live::RoomPings().empty());
  live::SetPingsForTest({}, {});
  live::ResetForTest();
}

// Review I1 (final review): the real carrier, no seam. The fake server echoes the relay probes like the member would: no
// ping until 3 answers came back, then the median (a number, never 0 for "none").
static void RoomPingsCarrier() {
  live::SetPingsForTest({}, {});
  FakeServer::Options o;
  o.echo_relay_probes = true;
  FakeServer fake(o);
  CHECK(fake.Start());
  CHECK(StartOnline(fake));
  HostWithJoiner(fake, 1000);
  {
    const std::vector<live::RoomPing> first = live::RoomPings();
    CHECK(first.size() == 1 && first[0].number == kHostNumber && !first[0].ms.has_value() &&
          !first[0].delay_ms.has_value());
  }
  std::vector<live::RoomPing> got;
  bool have = false;
  for (int i = 0; i < 20 && !have; ++i) {
    have = WaitUntil([&] {
      Frame(1002);
      got = live::RoomPings();
      return got.size() == 1 && got[0].ms.has_value();
    }, 250);
  }
  CHECK(have);
  CHECK(have && got[0].name == "JOINER" && *got[0].ms < 1000 && got[0].delay_ms.has_value() &&
        *got[0].delay_ms >= *got[0].ms && *got[0].delay_ms < 1000);
  // with a seam set (only the server's value) the carrier is not read, though it holds a median here
  live::SetPingsForTest({}, [] { return std::optional<uint32_t>(40); });
  {
    const std::vector<live::RoomPing> seamed = live::RoomPings();
    CHECK(seamed.size() == 1 && !seamed[0].ms.has_value() && !seamed[0].delay_ms.has_value());
  }
  live::SetPingsForTest({}, {});
  live::ResetForTest();
}

// Custom costumes Task 4 helpers
static doa4::rpo::catalog::Catalog MakeSimpleCatalog(uint8_t ch, uint8_t cos_idx, uint8_t first_model,
                                                     uint8_t underwear, uint8_t rows, uint8_t id_seed) {
  doa4::rpo::catalog::Catalog cat;
  doa4::rpo::catalog::CatalogEntry e;
  e.character = ch;
  e.kind = doa4::rpo::catalog::EntryKind::kCustomAppended;
  e.costume_index = cos_idx;
  e.first_model = first_model;
  e.underwear = underwear;
  e.rows = rows;
  e.identity.fill(id_seed);
  cat.entries.push_back(e);
  return cat;
}

// Task 4: OnFrame and FinishJoin drain MEMBER_CATALOG strictly before MEMBERS, cache valid catalogs for the current
// sid, ignore wrong sid (catalogs_dropped) and own number, and reflect them immediately in MemberCatalogCopy and
// AnyRemoteOutfits.
static void CatalogOnFrameAndMemberOrder() {
  namespace cat = doa4::rpo::catalog;
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  CHECK(!live::AnyRemoteOutfits());
  CHECK(!live::MemberCatalogCopy(kHostNumber).has_value());
  // Join room: push MEMBER_CATALOG + MEMBERS before releasing ROOM_JOINED so FinishJoin drains both in order.
  fake.HoldReplies(wire::kTypeRoomJoined);
  At(1000);
  const uint32_t jt = live::BeginJoin(kRoomSid);
  CHECK(jt != 0);
  CHECK(WaitUntil([&] { return fake.held_count(wire::kTypeRoomJoined) == 1; }, 500));
  const cat::Catalog host_cat = MakeSimpleCatalog(0, 8, 8, 2, 3, 0xAA);  // DOA2U multi-variant outfit
  const cat::Catalog other_cat = MakeSimpleCatalog(1, 6, 6, 1, 1, 0xBB);  // single-variant custom costume
  // Wrong sid catalog -> dropped & counted.
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(0x8099999999999999ull), kHostNumber, cat::Encode(host_cat)});
  // Own number catalog -> ignored.
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(kRoomSid), 0x010203, cat::Encode(host_cat)});
  // Valid peer catalogs ahead of MEMBERS.
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(kRoomSid), kHostNumber, cat::Encode(host_cat)});
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(kRoomSid), 0x0A0B0D, cat::Encode(other_cat)});
  wire::Members ms;
  ms.sid = live::SidBytes(kRoomSid);
  ms.token = Tok77();
  ms.members = {M(kHostNumber, "HOST", 1), M(0x010203, "ME", 0), M(0x0A0B0D, "PEER", 0)};
  fake.PushMembers(ms);
  fake.ReleaseReplies(wire::kTypeRoomJoined);
  CHECK(WaitUntil([&] { return live::Ready(jt); }, 500));
  CHECK(live::FinishJoin(jt) == 0);
  // Immediately after FinishJoin (before even calling OnFrame), both peer catalogs are cached and ready!
  CHECK(live::Counters().catalogs_dropped == 1);
  CHECK(!live::MemberCatalogCopy(0x010203).has_value());
  const auto got_host = live::MemberCatalogCopy(kHostNumber);
  const auto got_other = live::MemberCatalogCopy(0x0A0B0D);
  CHECK(got_host.has_value() && *got_host == host_cat);
  CHECK(got_other.has_value() && *got_other == other_cat);
  CHECK(live::AnyRemoteOutfits());
  live::ResetForTest();
}

// Task 4 (Review Focus 3): Mid-room MEMBER_CATALOG overwrites an existing peer's catalog in place, and an empty
// catalog (empty bytes OR empty v1 catalog {1, 0}) clears it.
static void CatalogLiveOverwriteAndClear() {
  namespace cat = doa4::rpo::catalog;
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  const uint64_t sid = HostWithJoiner(fake, 1000);
  const cat::Catalog single_cat = MakeSimpleCatalog(2, 7, 7, 1, 1, 0x11);
  const cat::Catalog outfit_cat = MakeSimpleCatalog(2, 7, 7, 1, 4, 0x22);
  // First push: single-variant custom costume (AnyRemoteOutfits stays false).
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(sid), kHostNumber, cat::Encode(single_cat)});
  CHECK(WaitUntil([&] {
    Frame(1002);
    return live::MemberCatalogCopy(kHostNumber).has_value();
  }, 500));
  CHECK(*live::MemberCatalogCopy(kHostNumber) == single_cat);
  CHECK(!live::AnyRemoteOutfits());
  // Overwrite in place with DOA2U outfit catalog: AnyRemoteOutfits becomes true.
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(sid), kHostNumber, cat::Encode(outfit_cat)});
  CHECK(WaitUntil([&] {
    Frame(1003);
    const auto c = live::MemberCatalogCopy(kHostNumber);
    return c.has_value() && *c == outfit_cat;
  }, 500));
  CHECK(live::AnyRemoteOutfits());
  // Empty byte payload clears the peer's catalog.
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(sid), kHostNumber, {}});
  CHECK(WaitUntil([&] {
    Frame(1004);
    return !live::MemberCatalogCopy(kHostNumber).has_value();
  }, 500));
  CHECK(!live::AnyRemoteOutfits());
  // Restore, then clear with valid empty v1 catalog ({1, 0}).
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(sid), kHostNumber, cat::Encode(outfit_cat)});
  CHECK(WaitUntil([&] {
    Frame(1005);
    return live::AnyRemoteOutfits();
  }, 500));
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(sid), kHostNumber, cat::Encode(cat::Catalog{})});
  CHECK(WaitUntil([&] {
    Frame(1006);
    return !live::MemberCatalogCopy(kHostNumber).has_value();
  }, 500));
  CHECK(!live::AnyRemoteOutfits());
  live::ResetForTest();
}

// Task 4 (Review Focus 1): Malformed MEMBER_CATALOG bytes are logged once per peer, increment catalogs_bad, never
// crash, and erase any prior catalog for that peer so retail fill-in applies.
static void CatalogCorruptRejectedAndLogged() {
  namespace cat = doa4::rpo::catalog;
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  const uint64_t sid = HostWithJoiner(fake, 1000);
  const cat::Catalog good_cat = MakeSimpleCatalog(0, 8, 8, 2, 2, 0x33);
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(sid), kHostNumber, cat::Encode(good_cat)});
  CHECK(WaitUntil([&] {
    Frame(1002);
    return live::AnyRemoteOutfits();
  }, 500));
  g_log.Take();
  // Send corrupt bytes (wrong version 99 + truncated garbage) for kHostNumber.
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(sid), kHostNumber, {99, 1, 0xFF}});
  CHECK(WaitUntil([&] {
    Frame(1003);
    return live::Counters().catalogs_bad == 1;
  }, 500));
  CHECK(!live::MemberCatalogCopy(kHostNumber).has_value());
  CHECK(!live::AnyRemoteOutfits());
  const auto lines1 = g_log.Take();
  CHECK(Has(lines1, "rooms: bad catalog from player " + std::to_string(kHostNumber)));
  // A second corrupt catalog from the same peer increments catalogs_bad without logging a duplicate line.
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(sid), kHostNumber, {0x01, 0x05}});
  CHECK(WaitUntil([&] {
    Frame(1004);
    return live::Counters().catalogs_bad == 2;
  }, 500));
  const auto lines2 = g_log.Take();
  CHECK(!AnyHolds(lines2, "bad catalog from player"));
  live::ResetForTest();
}

// Task 4: Departed members in updated MEMBERS are pruned from member_catalogs_; leaving/deleting/undelivered/switching
// room sid clears all remote catalogs and resets AnyRemoteOutfits().
static void CatalogPrunedAndRoomScoped() {
  namespace cat = doa4::rpo::catalog;
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  const uint64_t sid = HostWithJoiner(fake, 1000);
  const cat::Catalog outfit_cat = MakeSimpleCatalog(0, 8, 8, 2, 2, 0x44);
  const cat::Catalog plain_cat = MakeSimpleCatalog(1, 6, 6, 1, 1, 0x55);
  // Two remote members in room: kHostNumber (DOA2U outfit) and 0x0A0B0D (plain custom).
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(sid), kHostNumber, cat::Encode(outfit_cat)});
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(sid), 0x0A0B0D, cat::Encode(plain_cat)});
  wire::Members both;
  both.sid = live::SidBytes(sid);
  both.token = Tok77();
  both.members = {M(0x010203, "ME", 1), M(kHostNumber, "P1", 0), M(0x0A0B0D, "P2", 0)};
  fake.PushMembers(both);
  CHECK(WaitUntil([&] {
    Frame(1002);
    const auto m = live::CurrentMembers();
    return m && m->members.size() == 3;
  }, 500));
  CHECK(live::MemberCatalogCopy(kHostNumber).has_value() && live::MemberCatalogCopy(0x0A0B0D).has_value());
  CHECK(live::AnyRemoteOutfits());
  // kHostNumber departs -> pruned by updated MEMBERS; 0x0A0B0D remains, AnyRemoteOutfits drops to false.
  wire::Members one_left;
  one_left.sid = live::SidBytes(sid);
  one_left.token = Tok77();
  one_left.members = {M(0x010203, "ME", 1), M(0x0A0B0D, "P2", 0)};
  fake.PushMembers(one_left);
  CHECK(WaitUntil([&] {
    Frame(1003);
    const auto m = live::CurrentMembers();
    return m && m->members.size() == 2;
  }, 500));
  CHECK(!live::MemberCatalogCopy(kHostNumber).has_value());
  CHECK(live::MemberCatalogCopy(0x0A0B0D).has_value());
  CHECK(!live::AnyRemoteOutfits());
  // Host deletes room -> all remote catalogs cleared.
  live::Report(wire::kTypeRoomDelete, sid);
  CHECK(live::CurrentSid() == 0);
  CHECK(!live::MemberCatalogCopy(0x0A0B0D).has_value());
  CHECK(!live::AnyRemoteOutfits());
  // Join room, receive catalog, then switch to a new sid via BeginJoin -> old sid's catalog cleared.
  At(2000);
  const uint32_t jt1 = live::BeginJoin(kRoomSid);
  CHECK(WaitUntil([&] { return live::Ready(jt1); }, 500));
  CHECK(live::FinishJoin(jt1) == 0);
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(kRoomSid), kHostNumber, cat::Encode(outfit_cat)});
  CHECK(WaitUntil([&] {
    Frame(2001);
    return live::AnyRemoteOutfits();
  }, 500));
  const uint64_t sid2 = 0x8022334455667788ull;
  const uint32_t jt2 = live::BeginJoin(sid2);
  CHECK(jt2 != 0 && live::CurrentSid() == sid2);
  CHECK(!live::MemberCatalogCopy(kHostNumber).has_value());
  CHECK(!live::AnyRemoteOutfits());
  CHECK(WaitUntil([&] { return live::Ready(jt2); }, 500));
  CHECK(live::FinishJoin(jt2) == 0);
  // Receive catalog in sid2, then UndeliveredCreate -> cleared.
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(sid2), kHostNumber, cat::Encode(outfit_cat)});
  CHECK(WaitUntil([&] {
    Frame(2002);
    return live::AnyRemoteOutfits();
  }, 500));
  live::UndeliveredCreate(jt2);
  CHECK(live::CurrentSid() == 0);
  CHECK(!live::MemberCatalogCopy(kHostNumber).has_value());
  CHECK(!live::AnyRemoteOutfits());
  live::ResetForTest();
}

// Task 4: SetLocalCatalogIndex stores LocalIndex safely (shared_ptr stays valid across updates), passes initial
// encoded bytes through AtPostSetup -> ClientConfig::initial_catalog, and pushes live updates when online.
static void CatalogLocalIndexStartupAndLive() {
  namespace cat = doa4::rpo::catalog;
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  live::ResetForTest();
  CHECK(live::LocalCatalogIndex() == nullptr);
  cat::LocalStartupFacts facts{};
  facts.retail_max.fill(6);
  const cat::Catalog cat1 = MakeSimpleCatalog(0, 6, 6, 1, 2, 0x77);
  const Bytes enc1 = cat::Encode(cat1);
  live::SetLocalCatalogIndex(cat::BuildLocalIndex(cat1, facts), enc1);
  const auto snap1 = live::LocalCatalogIndex();
  CHECK(snap1 != nullptr && snap1->catalog == cat1);
  // AtPostSetup (without ResetForTest, which clears local_catalog_index_) uploads enc1 right after WELCOME.
  g_log.Take();
  const live::StartReport r =
      live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), g_ud, g_log.Sink());
  CHECK(r.start == live::Start::kOnline);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeCatalogSet).size() == 1; }, 500));
  {
    const auto sets = fake.received_of(wire::kTypeCatalogSet);
    const auto d = sets.empty() ? std::nullopt : wire::DecodeCatalogSet(sets[0].body);
    CHECK(d && d->catalog == enc1);
  }
  // Live update while online: old shared_ptr snap1 stays intact, new LocalCatalogIndex reflects cat2, server gets cat2.
  const cat::Catalog cat2 = MakeSimpleCatalog(3, 6, 6, 2, 2, 0x88);
  const Bytes enc2 = cat::Encode(cat2);
  live::SetLocalCatalogIndex(cat::BuildLocalIndex(cat2, facts), enc2);
  const auto snap2 = live::LocalCatalogIndex();
  CHECK(snap1->catalog == cat1);
  CHECK(snap2 != nullptr && snap2->catalog == cat2);
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeCatalogSet).size() == 2; }, 500));
  {
    const auto sets = fake.received_of(wire::kTypeCatalogSet);
    const auto d = sets.size() >= 2 ? wire::DecodeCatalogSet(sets[1].body) : std::nullopt;
    CHECK(d && d->catalog == enc2);
  }
  live::ResetForTest();
  CHECK(live::LocalCatalogIndex() == nullptr);
}

// Task 4 Fix Round 1 regression: when TCP splits between MEMBER_CATALOG(peer) and its following MEMBERS({ME, peer})
// while an older MEMBERS({ME}) is still queued, DrainPushesLocked processes MEMBER_CATALOG(peer) in Step 3a and
// MEMBERS({ME}) in Step 3b of the same OnFrame. Because `peer` has not yet been seen in MEMBERS (it is arriving, not
// departing), the older MEMBERS({ME}) must NOT prune `peer`'s catalog; once MEMBERS({ME, peer}) arrives on a later
// frame, MemberCatalogCopy(peer) is intact (and a later departure MEMBERS({ME}) still prunes it).
static void CatalogSurvivesTcpSplitBehindOlderMembers() {
  namespace cat = doa4::rpo::catalog;
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  At(1000);
  const live::CreateCall call = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x6262, 0x88);
  CHECK(call.ticket != 0);
  CHECK(WaitUntil([&] { return live::Ready(call.ticket); }, 500));
  CHECK(live::FinishGameCreate(call.ticket) == 0 && live::Hosting());
  const uint64_t sid = call.sid;
  const uint32_t peer = kHostNumber;
  const cat::Catalog peer_cat = MakeSimpleCatalog(0, 8, 8, 2, 3, 0xCC);
  // Wire order before TCP split: [MEMBERS({ME})] [MEMBER_CATALOG(peer)]
  wire::Members solo;
  solo.sid = live::SidBytes(sid);
  solo.token = Tok77();
  solo.members = {M(0x010203, "ME", 1)};
  fake.PushMembers(solo);
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(sid), peer, cat::Encode(peer_cat)});
  // Fence on TCP FIFO so both pushes are guaranteed queued in Client before calling OnFrame.
  const uint32_t fence = live::BeginSearch();
  CHECK(fence != 0 && WaitUntil([&] { return live::Ready(fence); }, 500));
  live::FinishSearch(fence);
  // Frame N: drains MEMBER_CATALOG(peer) then older MEMBERS({ME}); peer's catalog must survive!
  Frame(1001);
  CHECK(live::CurrentMembers().has_value() && live::CurrentMembers()->members.size() == 1);
  CHECK(live::MemberCatalogCopy(peer).has_value() && *live::MemberCatalogCopy(peer) == peer_cat);
  CHECK(live::AnyRemoteOutfits());
  // Frame N+1: MEMBERS({ME, peer}) arrives after the TCP split -> peer's catalog is still intact.
  wire::Members joined;
  joined.sid = live::SidBytes(sid);
  joined.token = Tok77();
  joined.members = {M(0x010203, "ME", 1), M(peer, "JOINER", 0)};
  fake.PushMembers(joined);
  CHECK(WaitUntil([&] {
    Frame(1002);
    const auto m = live::CurrentMembers();
    return m && m->members.size() == 2;
  }, 500));
  CHECK(live::MemberCatalogCopy(peer).has_value() && *live::MemberCatalogCopy(peer) == peer_cat);
  CHECK(live::AnyRemoteOutfits());
  // Frame N+2: peer later actually leaves -> now seen in MEMBERS, so MEMBERS({ME}) prunes peer's catalog.
  fake.PushMembers(solo);
  CHECK(WaitUntil([&] {
    Frame(1003);
    const auto m = live::CurrentMembers();
    return m && m->members.size() == 1;
  }, 500));
  CHECK(!live::MemberCatalogCopy(peer).has_value());
  CHECK(!live::AnyRemoteOutfits());
  live::ResetForTest();
}

// Final review polish: Host vs Non-Host Report(kTypeRoomLeave) catalog retention:
// - Host calling Report(kTypeRoomLeave, sid) reports a member leaving (R105) -> keeps room, InRoom(), and remote
//   catalogs intact.
// - Non-host calling Report(kTypeRoomLeave, sid) leaves the room -> clears CurrentSid(), InRoom(), member_catalogs,
//   and AnyRemoteOutfits().
static void CatalogHostVsNonHostLeaveReport() {
  namespace cat = doa4::rpo::catalog;
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  const cat::Catalog outfit_cat = MakeSimpleCatalog(0, 8, 8, 2, 3, 0xDD);

  // 1. Host: create room, receive peer's catalog, then Report(kTypeRoomLeave, sid) -> room & catalog retained (R105).
  At(1000);
  const live::CreateCall call = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x6262, 0x88);
  CHECK(call.ticket != 0 && WaitUntil([&] { return live::Ready(call.ticket); }, 500));
  CHECK(live::FinishGameCreate(call.ticket) == 0 && live::Hosting());
  const uint64_t host_sid = call.sid;
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(host_sid), kHostNumber, cat::Encode(outfit_cat)});
  CHECK(WaitUntil([&] {
    Frame(1001);
    return live::AnyRemoteOutfits();
  }, 500));
  CHECK(live::MemberCatalogCopy(kHostNumber).has_value() && *live::MemberCatalogCopy(kHostNumber) == outfit_cat);
  live::Report(wire::kTypeRoomLeave, host_sid);
  CHECK(live::CurrentSid() == host_sid && live::Hosting() && gate::InRoom());
  CHECK(live::MemberCatalogCopy(kHostNumber).has_value() && *live::MemberCatalogCopy(kHostNumber) == outfit_cat);
  CHECK(live::AnyRemoteOutfits());
  live::Report(wire::kTypeRoomDelete, host_sid);
  CHECK(live::CurrentSid() == 0 && !gate::InRoom() && !live::MemberCatalogCopy(kHostNumber).has_value());

  // 2. Non-host: join room, receive host's catalog, then Report(kTypeRoomLeave, sid) -> room & catalogs cleared.
  At(2000);
  const uint32_t jt = live::BeginJoin(kRoomSid);
  CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
  CHECK(live::FinishJoin(jt) == 0 && !live::Hosting() && gate::InRoom());
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(kRoomSid), kHostNumber, cat::Encode(outfit_cat)});
  CHECK(WaitUntil([&] {
    Frame(2001);
    return live::AnyRemoteOutfits();
  }, 500));
  CHECK(live::MemberCatalogCopy(kHostNumber).has_value() && *live::MemberCatalogCopy(kHostNumber) == outfit_cat);
  live::Report(wire::kTypeRoomLeave, kRoomSid);
  CHECK(live::CurrentSid() == 0 && !gate::InRoom());
  CHECK(!live::MemberCatalogCopy(kHostNumber).has_value());
  CHECK(!live::AnyRemoteOutfits());
  live::ResetForTest();
}

// Host migration (Task 5): happy-path ROOM_CLAIM keeps room, token, carrier, and peer catalog intact,
// promotes Hosting()=true, updates gate_host=true (R105), and sends QoS heartbeats.
static void ClaimHappyPathAndCatalogSurvival() {
  namespace cat = doa4::rpo::catalog;
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  const uint32_t peer_c = kHostNumber + 1;
  const cat::Catalog peer_cat = MakeSimpleCatalog(0, 8, 8, 2, 3, 0xEE);

  // Join kRoomSid with host kHostNumber and peer peer_c.
  At(1000);
  const uint32_t jt = live::BeginJoin(kRoomSid);
  CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
  CHECK(live::FinishJoin(jt) == 0 && !live::Hosting() && live::CurrentSid() == kRoomSid && gate::InRoom());

  wire::Members initial;
  initial.sid = live::SidBytes(kRoomSid);
  initial.token = Tok77();
  initial.members = {M(kHostNumber, "HOST", 1), M(0x010203, "ME", 0), M(peer_c, "PEER", 0)};
  fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(kRoomSid), peer_c, cat::Encode(peer_cat)});
  fake.PushMembers(initial);
  CHECK(WaitUntil([&] {
    Frame(1005);
    const auto m = live::CurrentMembers();
    return m && m->members.size() == 3 && live::AnyRemoteOutfits();
  }, 500));

  // Host leaves cleanly -> hostless MEMBERS arrives (kHostNumber removed, peer_c remains with flags=0).
  wire::Members absent;
  absent.sid = live::SidBytes(kRoomSid);
  absent.token = Tok77();
  absent.members = {M(0x010203, "ME", 0), M(peer_c, "PEER", 0)};
  fake.PushMembers(absent);
  CHECK(WaitUntil([&] {
    Frame(1010);
    const auto m = live::CurrentMembers();
    return m && m->members.size() == 2 && m->members[0].flags == 0;
  }, 500));
  CHECK(live::MemberCatalogCopy(peer_c).has_value() && *live::MemberCatalogCopy(peer_c) == peer_cat);

  // Script server to answer ROOM_CLAIM with MEMBERS(self host=1) + ROOM_CREATED(0, same token).
  std::atomic<int> claim_seen{0};
  fake.set_handler([&](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
    if (r.type == wire::kTypeRoomClaim) {
      const auto cl = wire::DecodeRoomClaim(r.body);
      if (cl && live::SidValue(cl->sid) == kRoomSid) {
        ++claim_seen;
        wire::Members promoted;
        promoted.sid = live::SidBytes(kRoomSid);
        promoted.token = Tok77();
        promoted.members = {M(0x010203, "ME", 1), M(peer_c, "PEER", 0)};
        wire::RoomCreated rc;
        rc.req = r.seq;
        rc.status = 0;
        rc.token = Tok77();
        return {{wire::kTypeMembers, wire::Encode(promoted)}, {wire::kTypeRoomCreated, wire::Encode(rc)}};
      }
    }
    if (r.type == wire::kTypeRoomHeartbeat) {
      return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 0})}};
    }
    return {};
  });

  At(1020);
  const live::CreateCall call =
      live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x7777, 0x8888, kRoomSid);
  CHECK(call.ticket != 0 && call.host && call.sid == kRoomSid && call.claim_orig_sid == kRoomSid && !call.left_previous);
  CHECK(live::CurrentSid() == kRoomSid && !live::Hosting());  // still a member while claim is in flight
  CHECK(live::MemberCatalogCopy(peer_c).has_value());         // catalog NOT cleared

  CHECK(WaitUntil([&] {
    Frame(1030);
    return live::Ready(call.ticket);
  }, 500));
  CHECK(claim_seen.load() == 1);
  const auto gc = live::GameCreate(call.ticket);
  CHECK(gc && gc->sid == kRoomSid && !gc->left_previous && gc->claim_orig_sid == kRoomSid);
  CHECK(live::FinishGameCreate(call.ticket) == 0);
  CHECK(live::Hosting() && live::CurrentSid() == kRoomSid && gate::InRoom());
  CHECK(live::Counters().claims == 1 && live::Counters().claim_fallbacks == 0);
  CHECK(live::MemberCatalogCopy(peer_c).has_value() && *live::MemberCatalogCopy(peer_c) == peer_cat);
  const auto cur_m = live::CurrentMembers();
  CHECK(cur_m && cur_m->members.size() == 2 && cur_m->members[0].flags == 1);

  // R105: remote leave while hosting keeps room & gate ON.
  live::Report(wire::kTypeRoomLeave, kRoomSid);
  CHECK(live::Hosting() && live::CurrentSid() == kRoomSid && gate::InRoom());

  // KeepHostedQos triggers immediate heartbeat carrying new QoS.
  const Bytes qos = {0xAA, 0xBB, 0xCC};
  CHECK(live::KeepHostedQos(kRoomSid, qos));
  const uint32_t hb_before = live::Counters().heartbeats;
  Frame(1040);
  CHECK(live::Counters().heartbeats == hb_before + 1);
  CHECK(WaitUntil([&] { return fake.count_type(wire::kTypeRoomHeartbeat) >= 1; }, 500));
  live::ResetForTest();
}

// Host migration race (0x0B beats ROOM_DELETE): StatusRefused(2) + ACK 7 retry on new hostless MEMBERS
// or kClaimRetryMs, and MaxPerAddr does NOT tight-loop when members_gen did not advance (Review Focus #2).
static void ClaimRaceRetryAndNoTightLoop() {
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));

  At(1000);
  const uint32_t jt = live::BeginJoin(kRoomSid);
  CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
  CHECK(live::FinishJoin(jt) == 0);

  // First push: host still present.
  wire::Members with_host;
  with_host.sid = live::SidBytes(kRoomSid);
  with_host.token = Tok77();
  with_host.members = {M(kHostNumber, "HOST", 1), M(0x010203, "ME", 0)};
  fake.PushMembers(with_host);
  CHECK(WaitUntil([&] {
    Frame(1005);
    const auto m = live::CurrentMembers();
    return m && m->members.size() == 2 && m->members[0].flags == 1;
  }, 500));

  // Attempt 1 -> StatusRefused(2), Attempt 2 -> ACK 7 (rate limited), Attempt 3 -> success.
  std::atomic<int> attempt{0};
  fake.set_handler([&](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
    if (r.type == wire::kTypeRoomClaim) {
      const int n = ++attempt;
      if (n == 1) {
        return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 2, {}})}};
      }
      if (n == 2) {
        return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 7})}};
      }
      return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 0, Tok77()})}};
    }
    return {};
  });

  At(1020);
  const live::CreateCall call =
      live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x1111, 0x2222, kRoomSid);
  CHECK(call.ticket != 0);
  // Wait for attempt 1 reply to be processed -> enters kWaitRetry (NOT Ready yet).
  CHECK(WaitUntil([&] {
    Frame(1030);
    return attempt.load() == 1 && !live::Ready(call.ticket);
  }, 500));
  // Push hostless MEMBERS (advances members_gen) -> immediate retry #2 without waiting 150ms!
  wire::Members absent;
  absent.sid = live::SidBytes(kRoomSid);
  absent.token = Tok77();
  absent.members = {M(0x010203, "ME", 0)};
  fake.PushMembers(absent);
  CHECK(WaitUntil([&] {
    Frame(1040);
    return attempt.load() == 2;
  }, 500));
  // Attempt 2 got ACK 7 while hostless MEMBERS is ALREADY present (members_gen unchanged):
  // stepping 10 frames within < 150ms MUST NOT tight-loop (Review Focus #2)!
  CHECK(WaitUntil([&] {
    Frame(1050);
    return !live::Ready(call.ticket);
  }, 500));
  QuietMs(40);
  for (uint32_t t = 1060; t < 1180; t += 16) Frame(t);
  QuietMs(40);
  CHECK(attempt.load() == 2);
  // Once kClaimRetryMs (150ms) elapses, retry #3 fires and succeeds!
  CHECK(WaitUntil([&] {
    Frame(1220);
    return live::Ready(call.ticket);
  }, 500));
  CHECK(attempt.load() == 3);
  CHECK(live::Counters().claim_retries == 2);
  CHECK(live::FinishGameCreate(call.ticket) == 0 && live::Hosting() && live::CurrentSid() == kRoomSid);
  live::ResetForTest();
}

// Fallback paths: StatusNoRoom(3) falls back immediately without ROOM_LEAVE; repeated StatusRefused(2)
// past kClaimRetryWindowMs posts ROOM_LEAVE and falls back to ROOM_CREATE(fallback_sid).
static void ClaimFallbackOnNoRoomAndTimeout() {
  // 1. StatusNoRoom(3) -> immediate fallback to fresh ROOM_CREATE without ROOM_LEAVE.
  {
    FakeServer fake({});
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));

    At(1000);
    const uint32_t jt = live::BeginJoin(kRoomSid);
    CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
    CHECK(live::FinishJoin(jt) == 0);

    std::atomic<int> creates{0};
    fake.set_handler([&](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
      if (r.type == wire::kTypeRoomClaim) {
        return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 3, {}})}};
      }
      if (r.type == wire::kTypeRoomCreate) {
        ++creates;
        return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 0, Tok77()})}};
      }
      return {};
    });

    At(1020);
    const uint64_t want_fb = session::SessionId(0x9999);
    const live::CreateCall call =
        live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x9999, 0x1234, kRoomSid);
    CHECK(call.ticket != 0);
    CHECK(WaitUntil([&] {
      Frame(1030);
      return live::Ready(call.ticket);
    }, 500));
    CHECK(creates.load() == 1);
    CHECK(fake.count_type(wire::kTypeRoomLeave) == 0);
    const auto gc = live::GameCreate(call.ticket);
    CHECK(gc && gc->sid == want_fb && gc->left_previous && gc->claim_orig_sid == kRoomSid);
    CHECK(live::FinishGameCreate(call.ticket) == 0 && live::Hosting() && live::CurrentSid() == want_fb);
    CHECK(live::Counters().claim_fallbacks == 1);
    live::ResetForTest();
  }
  // 2. Repeated StatusRefused(2) past kClaimRetryWindowMs (1500ms) -> posts ROOM_LEAVE and falls back.
  {
    FakeServer fake({});
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));

    At(2000);
    const uint32_t jt = live::BeginJoin(kRoomSid);
    CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
    CHECK(live::FinishJoin(jt) == 0);

    fake.set_handler([](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
      if (r.type == wire::kTypeRoomClaim) {
        return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 2, {}})}};
      }
      if (r.type == wire::kTypeRoomCreate) {
        return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 0, Tok77()})}};
      }
      if (r.type == wire::kTypeRoomLeave) {
        return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 0})}};
      }
      return {};
    });

    At(2020);
    const uint64_t want_fb = session::SessionId(0x8888);
    const live::CreateCall call =
        live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x8888, 0x5678, kRoomSid);
    CHECK(call.ticket != 0);
    // Let first refusal arrive, then jump past kClaimRetryWindowMs (2020 + 1500 = 3520).
    CHECK(WaitUntil([&] {
      Frame(2030);
      return fake.count_type(wire::kTypeRoomClaim) >= 1;
    }, 500));
    QuietMs(30);
    Frame(2040);
    CHECK(WaitUntil([&] {
      Frame(3600);
      return live::Ready(call.ticket);
    }, 500));
    CHECK(fake.count_type(wire::kTypeRoomLeave) == 1);
    CHECK(live::FinishGameCreate(call.ticket) == 0 && live::Hosting() && live::CurrentSid() == want_fb);
    live::ResetForTest();
  }
}

// Review Focus #4: if another BeginJoin moves r.sid while ROOM_CLAIM is in kWaitRetry,
// fallback MUST abort cleanly without submitting ROOM_CREATE or clobbering r.sid.
static void ClaimFallbackAbortsIfSidMoved() {
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));

  At(1000);
  const uint32_t jt = live::BeginJoin(kRoomSid);
  CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
  CHECK(live::FinishJoin(jt) == 0);

  fake.set_handler([](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
    if (r.type == wire::kTypeRoomClaim) {
      return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 2, {}})}};
    }
    if (r.type == wire::kTypeRoomJoin) {
      return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, 0, Tok77()})}};
    }
    return {};
  });

  At(1020);
  const live::CreateCall call =
      live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x4444, 0x5555, kRoomSid);
  CHECK(call.ticket != 0);
  CHECK(WaitUntil([&] {
    Frame(1030);
    return fake.count_type(wire::kTypeRoomClaim) == 1;
  }, 500));
  QuietMs(30);
  Frame(1040);  // enters kWaitRetry

  // Another room join moves r.sid to kOtherSid.
  const uint64_t kOtherSid = 0x8000000000000099ull;
  const uint32_t jt2 = live::BeginJoin(kOtherSid);
  CHECK(jt2 != 0 && live::CurrentSid() == kOtherSid);
  Frame(1050);
  CHECK(live::Ready(call.ticket));
  CHECK(live::FinishGameCreate(call.ticket) == live::kRefusedResult);
  CHECK(live::CurrentSid() == kOtherSid);
  CHECK(fake.count_type(wire::kTypeRoomCreate) == 0);
  live::Abandon(jt2);
  live::ResetForTest();

  // 2. Overlapping ROOM_CLAIM on the same sid: claim #1 succeeds and promotes r.hosting = true
  //    (r.member = false); claim #2 falling back must NOT clobber the live hosted room or
  //    submit a fresh ROOM_CREATE. Also BeginClaim rejects fallback_sid == 0.
  {
    FakeServer fake2({});
    CHECK(fake2.Start());
    GateFresh();
    CHECK(StartOnline(fake2));
    CHECK(live::BeginClaim(kRoomSid, 0, doa4::rp::meet::Record{{"host", "3"}}, {}, 4, 0) == 0);

    At(1000);
    const uint32_t jt_ov = live::BeginJoin(kRoomSid);
    CHECK(jt_ov != 0 && WaitUntil([&] { return live::Ready(jt_ov); }, 500));
    CHECK(live::FinishJoin(jt_ov) == 0);

    std::atomic<int> claim_n{0};
    fake2.set_handler([&](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
      if (r.type == wire::kTypeRoomClaim) {
        if (++claim_n == 1) {
          return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 0, Tok77()})}};
        }
        return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 2, {}})}};
      }
      return {};
    });

    At(1020);
    const live::CreateCall c1 =
        live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x6001, 0x7001, kRoomSid);
    const live::CreateCall c2 =
        live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x6002, 0x7002, kRoomSid);
    CHECK(c1.ticket != 0 && c2.ticket != 0);
    CHECK(WaitUntil([&] {
      Frame(1030);
      return live::Ready(c1.ticket) && claim_n.load() == 2;
    }, 500));
    CHECK(live::FinishGameCreate(c1.ticket) == 0);
    CHECK(live::CurrentSid() == kRoomSid && live::Hosting());

    // Advance so c2 (now in kWaitRetry or handling its refusal) attempts transition_to_fallback.
    CHECK(WaitUntil([&] {
      Frame(1040);
      return live::Ready(c2.ticket);
    }, 500));
    CHECK(live::FinishGameCreate(c2.ticket) == live::kRefusedResult);
    CHECK(live::CurrentSid() == kRoomSid && live::Hosting());
    CHECK(fake2.count_type(wire::kTypeRoomCreate) == 0);
    CHECK(fake2.count_type(wire::kTypeRoomLeave) == 0);
    CHECK(live::Counters().claim_fallbacks == 0);
    live::ResetForTest();
  }
}

// Review Focus #3 + Step 7 + UndeliveredCreate + EvictedHost ACK 6:
static void ClaimAbandonUndeliveredAndEvictedAck6() {
  // 1. Abandon AFTER OnFrame consumed ROOM_CREATED(0) -> immediate ROOM_DELETE + gate OFF.
  {
    FakeServer fake({});
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));

    At(1000);
    const uint32_t jt = live::BeginJoin(kRoomSid);
    CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
    CHECK(live::FinishJoin(jt) == 0 && gate::InRoom());

    fake.set_handler([](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
      if (r.type == wire::kTypeRoomClaim) {
        return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 0, Tok77()})}};
      }
      return {};
    });

    At(1020);
    const live::CreateCall call =
        live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x1010, 0x2020, kRoomSid);
    CHECK(WaitUntil([&] {
      Frame(1030);
      return live::Ready(call.ticket);
    }, 500));
    live::Abandon(call.ticket);
    CHECK(WaitUntil([&] { return fake.count_type(wire::kTypeRoomDelete) == 1; }, 500));
    CHECK(live::Counters().late_deleted == 1);
    CHECK(live::CurrentSid() == 0 && !gate::InRoom());
    live::ResetForTest();
  }
  // 2. Abandon in-flight retried claim -> late ROOM_CREATED(0) in Step 7 (past call_ms+kExpireMs
  //    but within sub_call_ms+kExpireMs) posts ROOM_DELETE and turns gate OFF.
  {
    FakeServer fake({});
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));

    At(1000);
    const uint32_t jt = live::BeginJoin(kRoomSid);
    CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
    CHECK(live::FinishJoin(jt) == 0 && gate::InRoom());

    std::atomic<int> claim_n{0};
    std::atomic<uint32_t> seq2{0};
    fake.set_handler([&](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
      if (r.type == wire::kTypeRoomClaim) {
        if (++claim_n == 1) {
          return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 2, {}})}};
        }
        seq2.store(r.seq);
        return {};  // hold attempt #2
      }
      return {};
    });

    At(1020);
    const live::CreateCall call =
        live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x3030, 0x4040, kRoomSid);
    CHECK(WaitUntil([&] {
      Frame(1030);
      return claim_n.load() == 1;
    }, 500));
    QuietMs(30);
    Frame(1040);  // enters kWaitRetry
    // Trigger retry #2 at t = 1500 (sub_call_ms = 1500, call_ms = 1020); handler holds its reply.
    CHECK(WaitUntil([&] {
      Frame(1500);
      return claim_n.load() == 2 && seq2.load() != 0;
    }, 500));
    // Abandon while attempt #2 is waiting: stays in kRoomSid until late reply arrives.
    live::Abandon(call.ticket);
    CHECK(live::CurrentSid() == kRoomSid && gate::InRoom());
    // Send attempt #2's late reply at t = 9200 (> call_ms+8000 = 9020, but < sub_call_ms+8000 = 9500!).
    fake.SendFrame(wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{seq2.load(), 0, Tok77()}));
    CHECK(WaitUntil([&] {
      Frame(9200);
      return fake.count_type(wire::kTypeRoomDelete) == 1;
    }, 500));
    CHECK(live::Counters().late_deleted == 1 && live::CurrentSid() == 0 && !gate::InRoom());
    live::ResetForTest();
  }
  // 3. UndeliveredCreate after claim success posts ROOM_DELETE and turns gate OFF;
  //    evicted host receiving heartbeat ACK 6 does NOT recreate (unlike ACK 3).
  {
    FakeServer fake({});
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));

    At(1000);
    const uint32_t jt = live::BeginJoin(kRoomSid);
    CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
    CHECK(live::FinishJoin(jt) == 0);
    fake.set_handler([](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
      if (r.type == wire::kTypeRoomClaim) {
        return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 0, Tok77()})}};
      }
      if (r.type == wire::kTypeRoomHeartbeat) {
        return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 6})}};  // StatusNotHost
      }
      return {};
    });
    At(1020);
    const live::CreateCall call =
        live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x5050, 0x6060, kRoomSid);
    CHECK(WaitUntil([&] {
      Frame(1030);
      return live::Ready(call.ticket);
    }, 500));
    CHECK(live::FinishGameCreate(call.ticket) == 0 && live::Hosting());
    // Heartbeat at +5000 gets ACK 6 (StatusNotHost): must NOT recreate!
    Frame(6040);
    CHECK(WaitUntil([&] { return fake.count_type(wire::kTypeRoomHeartbeat) == 1; }, 500));
    QuietMs(40);
    Frame(6050);
    CHECK(live::Counters().recreates == 0 && fake.count_type(wire::kTypeRoomCreate) == 0);
    // UndeliveredCreate cleans up claimed room.
    live::UndeliveredCreate(call.ticket);
    CHECK(WaitUntil([&] { return fake.count_type(wire::kTypeRoomDelete) == 1; }, 500));
    CHECK(live::CurrentSid() == 0 && !gate::InRoom());
    live::ResetForTest();
  }
}

// Regression test for DOA4 host migration self-disconnect:
// During promotion, DOA4 queues XSessionLeaveRemote(self) on the old joined handle in the same frame as
// XSessionCreate(HOST). While ROOM_CLAIM for kRoomSid is held (in kClaiming or kWaitRetry), ClaimingSid(kRoomSid)
// must be true and live::Report(kTypeRoomLeave, kRoomSid) must NOT post ROOM_LEAVE, must NOT clear the room/gate/
// catalog/carrier, and must allow the in-flight/retrying ROOM_CLAIM to complete successfully.
// Explicit kTypeRoomDelete must still tear down the room, and after Abandon/Finish, ClaimingSid becomes false and
// normal leaves work again.
static void ClaimIgnoresLeaveWhileInFlight() {
  namespace cat = doa4::rpo::catalog;
  // 1. Leave during kClaiming and kWaitRetry is suppressed; claim completes cleanly.
  {
    FakeServer fake({});
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));

    const uint32_t peer_c = 0x0A0B0D;
    const cat::Catalog peer_cat = MakeSimpleCatalog(0, 8, 8, 2, 3, 0xCC);
    At(1000);
    const uint32_t jt = live::BeginJoin(kRoomSid);
    CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
    CHECK(live::FinishJoin(jt) == 0 && !live::Hosting() && live::CurrentSid() == kRoomSid && gate::InRoom());
    CHECK(!live::ClaimingSid(kRoomSid));
    CHECK(!live::ClaimingSid(0));

    wire::Members absent;
    absent.sid = live::SidBytes(kRoomSid);
    absent.token = Tok77();
    absent.members = {M(0x010203, "ME", 0), M(peer_c, "PEER", 0)};
    fake.PushMemberCatalog(wire::MemberCatalog{live::SidBytes(kRoomSid), peer_c, cat::Encode(peer_cat)});
    fake.PushMembers(absent);
    CHECK(WaitUntil([&] {
      Frame(1005);
      const auto m = live::CurrentMembers();
      return m && m->members.size() == 2 && live::MemberCatalogCopy(peer_c).has_value();
    }, 500));

    std::atomic<int> claim_n{0};
    std::atomic<uint32_t> held_seq{0};
    fake.set_handler([&](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
      if (r.type == wire::kTypeRoomClaim) {
        const int n = ++claim_n;
        if (n == 1) {
          held_seq.store(r.seq);
          return {};  // hold attempt #1 so leave arrives while in kClaiming
        }
        wire::Members promoted;
        promoted.sid = live::SidBytes(kRoomSid);
        promoted.token = Tok77();
        promoted.members = {M(0x010203, "ME", 1), M(peer_c, "PEER", 0)};
        return {{wire::kTypeMembers, wire::Encode(promoted)},
                {wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 0, Tok77()})}};
      }
      return {};
    });

    At(1020);
    const live::CreateCall call =
        live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x7171, 0x8181, kRoomSid);
    CHECK(call.ticket != 0);
    CHECK(WaitUntil([&] { return held_seq.load() != 0; }, 500));
    CHECK(live::ClaimingSid(kRoomSid));
    CHECK(!live::ClaimingSid(0x8099999999999999ull));

    // Leave arrives in the same frame while ROOM_CLAIM attempt #1 is in flight (kClaiming).
    g_log.Take();
    live::Report(wire::kTypeRoomLeave, kRoomSid);
    CHECK(live::CurrentSid() == kRoomSid && !live::Hosting() && gate::InRoom());
    CHECK(live::MemberCatalogCopy(peer_c).has_value() && *live::MemberCatalogCopy(peer_c) == peer_cat);
    const auto lines1 = g_log.Take();
    CHECK(AnyHolds(lines1, "rooms: leave ignored while claiming "));
    CHECK(!AnyHolds(lines1, "gate: retail only off"));

    // Reply attempt #1 with StatusRefused(2) -> transitions to kWaitRetry.
    fake.SendFrame(wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{held_seq.load(), 2, {}}));
    CHECK(WaitUntil([&] {
      Frame(1040);
      return !live::Ready(call.ticket);
    }, 500));
    QuietMs(30);
    Frame(1050);
    CHECK(live::ClaimingSid(kRoomSid));

    // Leave arriving during kWaitRetry is also suppressed.
    g_log.Take();
    live::Report(wire::kTypeRoomLeave, kRoomSid);
    CHECK(live::CurrentSid() == kRoomSid && gate::InRoom());
    CHECK(AnyHolds(g_log.Take(), "rooms: leave ignored while claiming "));

    // After kClaimRetryMs (150ms), attempt #2 fires and succeeds!
    CHECK(WaitUntil([&] {
      Frame(1250);
      return live::Ready(call.ticket);
    }, 500));
    CHECK(claim_n.load() == 2);
    CHECK(fake.count_type(wire::kTypeRoomLeave) == 0);
    CHECK(live::FinishGameCreate(call.ticket) == 0);
    CHECK(!live::ClaimingSid(kRoomSid));
    CHECK(live::Hosting() && live::CurrentSid() == kRoomSid && gate::InRoom());
    CHECK(live::MemberCatalogCopy(peer_c).has_value() && *live::MemberCatalogCopy(peer_c) == peer_cat);
    live::ResetForTest();
  }
  // 2. Explicit ROOM_DELETE is NOT suppressed during a held claim; after Abandon, normal ROOM_LEAVE works again.
  {
    FakeServer fake({});
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));

    At(1000);
    const uint32_t jt = live::BeginJoin(kRoomSid);
    CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
    CHECK(live::FinishJoin(jt) == 0 && gate::InRoom());

    fake.set_handler([](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
      if (r.type == wire::kTypeRoomClaim) return {};  // hold reply
      if (r.type == wire::kTypeRoomJoin) {
        return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, 0, Tok77()})}};
      }
      return {};
    });

    At(1020);
    const live::CreateCall c1 =
        live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x7272, 0x8282, kRoomSid);
    CHECK(c1.ticket != 0 && live::ClaimingSid(kRoomSid));
    // Abandon clears ClaimingSid -> subsequent leave proceeds normally.
    live::Abandon(c1.ticket);
    CHECK(!live::ClaimingSid(kRoomSid));
    live::Report(wire::kTypeRoomLeave, kRoomSid);
    CHECK(WaitUntil([&] { return fake.count_type(wire::kTypeRoomLeave) == 1; }, 500));
    CHECK(live::CurrentSid() == 0 && !gate::InRoom());

    // Re-join, start another held claim, and send explicit ROOM_DELETE -> must NOT be suppressed.
    At(1100);
    const uint32_t jt2 = live::BeginJoin(kRoomSid);
    CHECK(jt2 != 0 && WaitUntil([&] { return live::Ready(jt2); }, 500));
    CHECK(live::FinishJoin(jt2) == 0 && gate::InRoom());
    At(1120);
    const live::CreateCall c2 =
        live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x7373, 0x8383, kRoomSid);
    CHECK(c2.ticket != 0 && live::ClaimingSid(kRoomSid));
    live::Report(wire::kTypeRoomDelete, kRoomSid);
    CHECK(WaitUntil([&] { return fake.count_type(wire::kTypeRoomDelete) == 1; }, 500));
    CHECK(live::CurrentSid() == 0 && !gate::InRoom());
    live::Abandon(c2.ticket);
    live::ResetForTest();
  }
}

// ---- Friends, Presence & Invites (Task 7) ----

static void LookupFailureDoesNotQueueNotify() {
  struct Case {
    uint8_t status;
    uint8_t flags;
    uint8_t pub_slots;
    uint8_t priv_slots;
    uint8_t filled_pub;
    uint8_t filled_priv;
    uint8_t effective_cap;
    const char* want_notice;
  };
  const Case cases[] = {
      // Not invited: the public slots are taken, whether the private ones are too or not.
      {wire::kRoomLookupStatusFull, 0, 2, 2, 2, 2, 4, "No public slots are available in that lobby."},
      {wire::kRoomLookupStatusFull, 0, 2, 2, 2, 0, 4, "No public slots are available in that lobby."},
      // Not invited, a lobby made without a public slot.
      {wire::kRoomLookupStatusFull, 0, 0, 4, 0, 1, 4, "That lobby has private slots only."},
      {wire::kRoomLookupStatusFull, 0, 0, 4, 0, 4, 4, "That lobby is full."},
      // Invited: every slot is taken.
      {wire::kRoomLookupStatusFull, wire::kLookupFlagHasInvite, 2, 2, 2, 0, 4, "That lobby is full."},
      {wire::kRoomLookupStatusFull, wire::kLookupFlagHasInvite, 2, 2, 2, 2, 4, "That lobby is full."},
      {wire::kRoomLookupStatusFull, wire::kLookupFlagHasInvite, 0, 4, 0, 4, 4, "That lobby is full."},
      {wire::kRoomLookupStatusInviteOnly, wire::kLookupFlagInviteOnly, 2, 2, 1, 0, 4, "That lobby is invite-only."},
      {wire::kRoomLookupStatusNoRoom, 0, 0, 0, 0, 0, 0, "That lobby is no longer open."},
  };
  for (const Case& tc : cases) {
    FakeServer fake({});
    wire::RoomLookupResult fail_res;
    fail_res.status = tc.status;
    fail_res.flags = tc.flags;
    fail_res.pub_slots = tc.pub_slots;
    fail_res.priv_slots = tc.priv_slots;
    fail_res.filled_pub = tc.filled_pub;
    fail_res.filled_priv = tc.filled_priv;
    fail_res.effective_cap = tc.effective_cap;
    fake.set_room_lookup_result(fail_res);
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));
    live::SetLiveNotifyReady(true);

    At(1000);
    bool closed = false;
    live::FriendsBeginJoin(kRoomSid, doa4::rpo::XuidOf(kHostNumber), false, [&] { closed = true; });
    CHECK(WaitUntil([&] { return fake.count_type(wire::kTypeRoomLookup) == 1; }, 500));
    CHECK(WaitUntil([&] {
      live::PollFriends();
      return !live::FriendsSnapshot().join_busy;
    }, 500));

    CHECK(!closed);
    CHECK(!live::TakeInviteAcceptedNotify());
    std::array<uint8_t, doa4::rpo::friends::kXInviteInfoSize> info{};
    CHECK(!live::TakePendingInviteInfo(&info));
    wire::RoomEntry entry;
    CHECK(!live::PeekPendingInviteRoom(kRoomSid, &entry));
    const doa4::rpo::friends::Snapshot snap = live::FriendsSnapshot();
    CHECK(snap.notice_is_error && snap.notice_text == tc.want_notice);
    live::ResetForTest();
  }
}

// I-1: FinishSearch preserves the server's authoritative live public/private slot breakdown
// when filled_public + filled_private == entry.filled, and falls back to public-first fill
// when the record carries static/stale counts.
static void SearchPreservesLivePublicPrivateSlotBreakdown() {
  FakeServer fake({});
  CHECK(fake.Start());
  std::vector<wire::RoomEntry> rooms;
  std::mutex rooms_mu;
  fake.set_handler([&](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
    if (r.type != wire::kTypeRoomSearch) return FakeServer::DefaultReply(r);
    std::lock_guard<std::mutex> l(rooms_mu);
    return {{wire::kTypeRoomList, wire::Encode(wire::RoomList{r.seq, rooms})}};
  });
  CHECK(StartOnline(fake));

  session::CreateRequest mixed_req = HostCreate();
  mixed_req.public_slots = 2;
  mixed_req.private_slots = 2;

  // Live server record: pub=2, priv=2, filled_public=1, open_public=1, filled_private=1, open_private=1, entry.filled=2
  doa4::rp::meet::Record live_rec = session::SessionRecord(int(kHostNumber), mixed_req, 11, SomeSettings());
  live_rec["filled_public"] = "1";
  live_rec["open_public"] = "1";
  live_rec["filled_private"] = "1";
  live_rec["open_private"] = "1";
  wire::RoomEntry live_entry = Entry(0x80000000000000A1ull, kHostNumber, wire::EncodeRecord(live_rec));
  live_entry.filled = 2;
  live_entry.total = 4;

  // Static/legacy record: filled_public=0, open_public=2, filled_private=0, open_private=2, entry.filled=2
  doa4::rp::meet::Record static_rec = session::SessionRecord(int(kHostNumber), mixed_req, 12, SomeSettings());
  wire::RoomEntry static_entry = Entry(0x80000000000000A2ull, kHostNumber, wire::EncodeRecord(static_rec));
  static_entry.filled = 2;
  static_entry.total = 4;

  {
    std::lock_guard<std::mutex> l(rooms_mu);
    rooms = {live_entry, static_entry};
  }
  At(1000);
  const uint32_t t = live::BeginSearch();
  CHECK(t != 0 && WaitUntil([&] { return live::Ready(t); }, 500));
  uint32_t code = 99;
  const auto got = live::FinishSearch(t, &code);
  CHECK(code == 0 && got.size() == 2);
  if (got.size() == 2) {
    CHECK(got[0].id == 0x80000000000000A1ull);
    CHECK(got[0].record.at("filled_public") == "1" && got[0].record.at("open_public") == "1" &&
          got[0].record.at("filled_private") == "1" && got[0].record.at("open_private") == "1");
    CHECK(got[1].id == 0x80000000000000A2ull);
    CHECK(got[1].record.at("filled_public") == "2" && got[1].record.at("open_public") == "0" &&
          got[1].record.at("filled_private") == "0" && got[1].record.at("open_private") == "2");
  }
  live::ResetForTest();
}

// I-2: PollFriends re-checks T0-4 join guards right before arming XN_LIVE_INVITE_ACCEPTED
// and calling on_ready_close_menu().
static void PollFriendsRechecksJoinGuardsBeforeNotify() {
  const uint64_t inviter_xuid = doa4::rpo::XuidOf(kHostNumber);
  auto make_ok_lookup = [&](uint32_t seq, uint64_t sid) {
    wire::RoomEntry want_room;
    want_room.sid = live::SidBytes(sid);
    want_room.host_number = kHostNumber;
    want_room.filled = 2;
    want_room.total = 8;
    want_room.host_rtt_ms = 24;
    want_room.record =
        wire::EncodeRecord(session::SessionRecord(int(kHostNumber), HostCreate(), 0x1234, SomeSettings()));
    want_room.qos = {0x11, 0x22};
    wire::RoomLookupResult ok_res;
    ok_res.req = seq;
    ok_res.status = wire::kRoomLookupStatusOk;
    ok_res.flags = wire::kLookupFlagHasRoom;
    ok_res.pub_slots = 6;
    ok_res.priv_slots = 2;
    ok_res.filled_pub = 2;
    ok_res.filled_priv = 0;
    ok_res.effective_cap = 8;
    ok_res.room = want_room;
    return ok_res;
  };

  // Subcase A: SetP2pSessionActive(true) happens while ROOM_LOOKUP is in flight.
  {
    FakeServer fake({});
    std::atomic<uint32_t> held_seq{0};
    fake.set_handler([&](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
      if (r.type == wire::kTypeRoomLookup) {
        held_seq.store(r.seq);
        return {};
      }
      return FakeServer::DefaultReply(r);
    });
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));
    live::SetLiveNotifyReady(true);

    At(1000);
    bool closed = false;
    live::FriendsBeginJoin(kRoomSid, inviter_xuid, false, [&] { closed = true; });
    CHECK(WaitUntil([&] { return held_seq.load() != 0; }, 500));
    CHECK(live::FriendsSnapshot().join_busy);

    live::SetP2pSessionActive(true);
    fake.SendFrame(wire::kTypeRoomLookupResult, wire::Encode(make_ok_lookup(held_seq.load(), kRoomSid)));
    CHECK(WaitUntil([&] {
      live::PollFriends();
      return !live::FriendsSnapshot().join_busy;
    }, 500));

    CHECK(!closed);
    CHECK(!live::TakeInviteAcceptedNotify());
    std::array<uint8_t, doa4::rpo::friends::kXInviteInfoSize> info{};
    CHECK(!live::TakePendingInviteInfo(&info));
    wire::RoomEntry entry;
    CHECK(!live::PeekPendingInviteRoom(kRoomSid, &entry));
    const auto snap = live::FriendsSnapshot();
    CHECK(snap.notice_is_error &&
          snap.notice_text == "Leave your current 1v1 session before joining a DOA ONLINE lobby.");
    live::ResetForTest();
  }

  // Subcase B: Entering an online match happens while ROOM_LOOKUP is in flight.
  {
    FakeServer fake({});
    std::atomic<uint32_t> held_seq{0};
    fake.set_handler([&](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
      if (r.type == wire::kTypeRoomLookup) {
        held_seq.store(r.seq);
        return {};
      }
      return FakeServer::DefaultReply(r);
    });
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));
    live::SetLiveNotifyReady(true);

    At(1000);
    const uint32_t jt = live::BeginJoin(kRoomSid);
    CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
    CHECK(live::FinishJoin(jt) == 0);

    bool closed = false;
    const uint64_t target_sid = kRoomSid + 1;
    live::FriendsBeginJoin(target_sid, inviter_xuid, false, [&] { closed = true; });
    CHECK(WaitUntil([&] { return held_seq.load() != 0; }, 500));

    live::Report(wire::kTypeRoomStart, kRoomSid);
    fake.SendFrame(wire::kTypeRoomLookupResult, wire::Encode(make_ok_lookup(held_seq.load(), target_sid)));
    CHECK(WaitUntil([&] {
      live::PollFriends();
      return !live::FriendsSnapshot().join_busy;
    }, 500));

    CHECK(!closed);
    CHECK(!live::TakeInviteAcceptedNotify());
    const auto snap = live::FriendsSnapshot();
    CHECK(snap.notice_is_error &&
          snap.notice_text == "Finish or leave your current online match before joining another lobby.");
    live::ResetForTest();
  }

  // Subcase C: LiveNotifyReady becomes false while ROOM_LOOKUP is in flight.
  {
    FakeServer fake({});
    std::atomic<uint32_t> held_seq{0};
    fake.set_handler([&](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
      if (r.type == wire::kTypeRoomLookup) {
        held_seq.store(r.seq);
        return {};
      }
      return FakeServer::DefaultReply(r);
    });
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));
    live::SetLiveNotifyReady(true);

    At(1000);
    bool closed = false;
    live::FriendsBeginJoin(kRoomSid, inviter_xuid, false, [&] { closed = true; });
    CHECK(WaitUntil([&] { return held_seq.load() != 0; }, 500));

    live::SetLiveNotifyReady(false);
    fake.SendFrame(wire::kTypeRoomLookupResult, wire::Encode(make_ok_lookup(held_seq.load(), kRoomSid)));
    CHECK(WaitUntil([&] {
      live::PollFriends();
      return !live::FriendsSnapshot().join_busy;
    }, 500));

    CHECK(!closed);
    CHECK(!live::TakeInviteAcceptedNotify());
    const auto snap = live::FriendsSnapshot();
    CHECK(snap.notice_is_error &&
          snap.notice_text == "Wait until the game finishes loading to join a lobby.");
    live::ResetForTest();
  }
}

static void LookupSuccessCachesInviteAndClosesMenu() {
  FakeServer fake({});
  const uint64_t inviter_xuid = doa4::rpo::XuidOf(kHostNumber);
  wire::RoomEntry want_room;
  want_room.sid = live::SidBytes(kRoomSid);
  want_room.host_number = kHostNumber;
  want_room.filled = 2;
  want_room.total = 8;
  want_room.host_rtt_ms = 24;
  want_room.record = wire::EncodeRecord(session::SessionRecord(int(kHostNumber), HostCreate(), 0x1234, SomeSettings()));
  want_room.qos = {0x11, 0x22, 0x33, 0x44};

  wire::RoomLookupResult ok_res;
  ok_res.status = wire::kRoomLookupStatusOk;
  ok_res.flags = wire::kLookupFlagHasRoom;
  ok_res.pub_slots = 6;
  ok_res.priv_slots = 2;
  ok_res.filled_pub = 2;
  ok_res.filled_priv = 0;
  ok_res.effective_cap = 8;
  ok_res.room = want_room;
  fake.set_room_lookup_result(ok_res);

  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));

  // Ruling T0-4: block while Live notify listener is not ready yet
  At(1000);
  bool closed = false;
  live::FriendsBeginJoin(kRoomSid, inviter_xuid, false, [&] { closed = true; });
  CHECK(!closed && fake.count_type(wire::kTypeRoomLookup) == 0);
  CHECK(live::FriendsSnapshot().notice_text == "Wait until the game finishes loading to join a lobby.");

  // Ruling T0-4: block while in P2P session
  live::SetLiveNotifyReady(true);
  live::FriendsBeginJoin(kRoomSid, inviter_xuid, true, [&] { closed = true; });
  CHECK(!closed && fake.count_type(wire::kTypeRoomLookup) == 0);
  CHECK(live::FriendsSnapshot().notice_text == "Leave your current 1v1 session before joining a DOA ONLINE lobby.");

  // Now proceed cleanly
  live::FriendsBeginJoin(kRoomSid, inviter_xuid, false, [&] { closed = true; });
  CHECK(WaitUntil([&] { return fake.count_type(wire::kTypeRoomLookup) == 1; }, 500));
  CHECK(WaitUntil([&] {
    live::PollFriends();
    return closed;
  }, 500));

  CHECK(closed);
  CHECK(!live::FriendsSnapshot().join_busy);
  CHECK(live::TakeInviteAcceptedNotify());
  CHECK(!live::TakeInviteAcceptedNotify());  // consumed once

  std::array<uint8_t, doa4::rpo::friends::kXInviteInfoSize> got_info{};
  CHECK(live::TakePendingInviteInfo(&got_info));
  const auto want_info = doa4::rpo::friends::BuildXInviteInfo(live::Xuid(), inviter_xuid, kRoomSid, kHostNumber);
  CHECK(got_info == want_info);
  CHECK(!live::TakePendingInviteInfo(&got_info));  // consumed once

  wire::RoomEntry got_room;
  CHECK(live::PeekPendingInviteRoom(kRoomSid, &got_room));
  CHECK(got_room == want_room);
  CHECK(!live::PeekPendingInviteRoom(kRoomSid + 1, &got_room));
  // QoS data for the invited room is also cached for XNetQosLookup
  CHECK(live::QosDataFor(kRoomSid).has_value() && *live::QosDataFor(kRoomSid) == want_room.qos);

  // Joining that room -> CurrentRoomHasOpenSlot, block join to same sid, block join during active match
  At(1100);
  const uint32_t jt = live::BeginJoin(kRoomSid);
  CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
  CHECK(live::FinishJoin(jt) == 0);
  CHECK(live::CurrentRoomHasOpenSlot());

  closed = false;
  live::FriendsBeginJoin(kRoomSid, inviter_xuid, false, [&] { closed = true; });
  CHECK(!closed && fake.count_type(wire::kTypeRoomLookup) == 1);
  CHECK(live::FriendsSnapshot().notice_text == "You are already in this lobby.");

  // Active online match blocks joining another lobby
  live::Report(wire::kTypeRoomStart, kRoomSid);
  live::FriendsBeginJoin(kRoomSid + 1, inviter_xuid, false, [&] { closed = true; });
  CHECK(!closed && fake.count_type(wire::kTypeRoomLookup) == 1);
  CHECK(live::FriendsSnapshot().notice_text ==
        "Finish or leave your current online match before joining another lobby.");

  live::ResetForTest();
}

static void PresenceSetSentOnlyOnActivityChange() {
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  At(1000);

  // Two identical context updates send only 1 PRESENCE_SET (TimeAttack)
  live::SetLocalPresenceContext(0x00008001u, 3u);
  live::SetLocalPresenceContext(0x00008001u, 3u);
  CHECK(WaitUntil([&] { return fake.count_type(wire::kTypePresenceSet) == 1; }, 500));
  QuietMs(80);
  CHECK(fake.count_type(wire::kTypePresenceSet) == 1);
  {
    const auto got = fake.received_of(wire::kTypePresenceSet);
    const auto ps = wire::DecodePresenceSet(got[0].body);
    CHECK(ps && ps->activity == uint8_t(doa4::rpo::friends::Activity::kTimeAttack) && ps->privacy_flags == 0);
  }

  // Changing mode sends a 2nd PRESENCE_SET (Survival)
  live::SetLocalPresenceContext(0x00008001u, 4u);
  CHECK(WaitUntil([&] { return fake.count_type(wire::kTypePresenceSet) == 2; }, 500));
  {
    const auto got = fake.received_of(wire::kTypePresenceSet);
    const auto ps = wire::DecodePresenceSet(got[1].body);
    CHECK(ps && ps->activity == uint8_t(doa4::rpo::friends::Activity::kSurvival) && ps->privacy_flags == 0);
  }

  // Enter a DOA ONLINE room -> sends kOnlineLobby (3rd PRESENCE_SET)
  const uint32_t jt = live::BeginJoin(kRoomSid);
  CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
  CHECK(live::FinishJoin(jt) == 0);
  CHECK(WaitUntil([&] { return fake.count_type(wire::kTypePresenceSet) == 3; }, 500));
  {
    const auto got = fake.received_of(wire::kTypePresenceSet);
    const auto ps = wire::DecodePresenceSet(got[2].body);
    CHECK(ps && ps->activity == uint8_t(doa4::rpo::friends::Activity::kOnlineLobby) && ps->privacy_flags == 0);
  }

  // Brief 0x8001=0 flicker while in room does NOT send kMenus (count stays 3)
  live::SetLocalPresenceContext(0x00008001u, 0u);
  live::SetLocalPresenceContext(0x00000002u, 0u);
  QuietMs(80);
  CHECK(fake.count_type(wire::kTypePresenceSet) == 3);

  // Starting a match sends kOnlineMatch (4th PRESENCE_SET)
  live::Report(wire::kTypeRoomStart, kRoomSid);
  CHECK(WaitUntil([&] { return fake.count_type(wire::kTypePresenceSet) == 4; }, 500));
  {
    const auto got = fake.received_of(wire::kTypePresenceSet);
    const auto ps = wire::DecodePresenceSet(got[3].body);
    CHECK(ps && ps->activity == uint8_t(doa4::rpo::friends::Activity::kOnlineMatch) && ps->privacy_flags == 0);
  }

  // Ending match sends kOnlineLobby (5th PRESENCE_SET)
  live::Report(wire::kTypeRoomEnd, kRoomSid);
  CHECK(WaitUntil([&] { return fake.count_type(wire::kTypePresenceSet) == 5; }, 500));
  {
    const auto got = fake.received_of(wire::kTypePresenceSet);
    const auto ps = wire::DecodePresenceSet(got[4].body);
    CHECK(ps && ps->activity == uint8_t(doa4::rpo::friends::Activity::kOnlineLobby) && ps->privacy_flags == 0);
  }

  live::ResetForTest();
}

// I-3: InOnlineMatch() mirrors FriendsBeginJoin's rule: true iff in an active RPO room
// AND either ROOM_START is active or local presence context is 8, 9, or 10.
static void InOnlineMatchTracksRoomStartAndPresenceCtx() {
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  At(1000);

  CHECK(!live::InOnlineMatch());
  // Outside a room, presence_ctx 8/9/10 does NOT count as InOnlineMatch().
  live::SetLocalPresenceContext(0x00008001u, 8u);
  CHECK(!live::InOnlineMatch());
  live::SetLocalPresenceContext(0x00008001u, 0u);

  const uint32_t jt = live::BeginJoin(kRoomSid);
  CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
  CHECK(live::FinishJoin(jt) == 0);
  CHECK(!live::InOnlineMatch());

  // ROOM_START / ROOM_END toggles InOnlineMatch().
  live::Report(wire::kTypeRoomStart, kRoomSid);
  CHECK(live::InOnlineMatch());
  live::Report(wire::kTypeRoomEnd, kRoomSid);
  CHECK(!live::InOnlineMatch());

  // Presence contexts 8, 9, 10 while in room report InOnlineMatch() == true; 7 reports false.
  for (uint32_t ctx : {8u, 9u, 10u}) {
    live::SetLocalPresenceContext(0x00008001u, ctx);
    CHECK(live::InOnlineMatch());
  }
  live::SetLocalPresenceContext(0x00008001u, 7u);
  CHECK(!live::InOnlineMatch());

  // Leaving the room clears InOnlineMatch() even while presence_ctx is still 8.
  live::SetLocalPresenceContext(0x00008001u, 8u);
  CHECK(live::InOnlineMatch());
  live::Report(wire::kTypeRoomLeave, kRoomSid);
  CHECK(!live::InOnlineMatch());

  live::ResetForTest();
}

// Task 6: ConnType auto-posting on sign-in/reconnect, MEMBERS flag decoding, Max Ping join & probe flows,
// StatusProbeRequired fallback, TakeJoinRefusal, Step 6 TypeRoomRejoin, and Friends preflight probe.
struct ProbeResponder {
  SOCKET s = INVALID_SOCKET;
  uint16_t port = 0;
  bool wsa = false;
  std::atomic<bool> stop{false};
  std::atomic<bool> reply{true};
  std::atomic<int> delay_ms{0};
  std::atomic<int> received{0};
  std::thread th;

  bool Start(bool do_reply = true, int d_ms = 0) {
    WSADATA wd{};
    if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) return false;
    wsa = true;
    reply.store(do_reply);
    delay_ms.store(d_ms);
    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
      WSACleanup();
      wsa = false;
      return false;
    }
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
      closesocket(s);
      s = INVALID_SOCKET;
      WSACleanup();
      wsa = false;
      return false;
    }
    int len = sizeof a;
    getsockname(s, reinterpret_cast<sockaddr*>(&a), &len);
    port = ntohs(a.sin_port);
    th = std::thread([this] {
      while (!stop.load()) {
        fd_set r;
        FD_ZERO(&r);
        FD_SET(s, &r);
        timeval tv{0, 10000};
        if (select(0, &r, nullptr, nullptr, &tv) != 1) continue;
        char buf[256];
        sockaddr_in from{};
        int fl = sizeof from;
        int n = recvfrom(s, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &fl);
        if (n <= 0) continue;
        std::vector<uint8_t> d(buf, buf + n);
        auto pp = wire::DecodePreProbe(d);
        if (!pp) continue;
        ++received;
        if (!reply.load()) continue;
        const int dm = delay_ms.load();
        if (dm > 0) std::this_thread::sleep_for(std::chrono::milliseconds(dm));
        wire::PrePong pong{pp->probe_token, pp->to, pp->from, pp->id, pp->t_ms};
        auto out = wire::Encode(pong);
        sendto(s, reinterpret_cast<const char*>(out.data()), int(out.size()), 0,
               reinterpret_cast<const sockaddr*>(&from), sizeof from);
      }
    });
    return true;
  }
  void Stop() {
    stop.store(true);
    if (th.joinable()) th.join();
    if (s != INVALID_SOCKET) closesocket(s), s = INVALID_SOCKET;
    if (wsa) WSACleanup(), wsa = false;
  }
  ~ProbeResponder() { Stop(); }
};

static Bytes RecordForMaxPing(uint32_t host, uint16_t max_ping_ms) {
  session::CreateRequest c = HostCreate();
  doa4::rp::meet::Record r = session::SessionRecord(int(host), c, 9, SomeSettings());
  doa4::rpo::WriteRecordMaxPing(&r, max_ping_ms);
  return wire::EncodeRecord(r);
}

static void ConnTypeAutoPostAndMembersFlags() {
  using doa4::rpo::ConnType;
  FakeServer fake({});
  CHECK(fake.Start());
  GateFresh();
  std::atomic<int> detect_calls{0};
  live::SetConnTypeDetectorForTest([&](uint32_t, uint16_t) {
    return detect_calls.fetch_add(1) == 0 ? ConnType::kWired : ConnType::kWifi;
  });
  CHECK(StartOnline(fake));
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeConnTypeSet).size() == 1; }, 500));
  {
    const auto ct = wire::DecodeConnTypeSet(fake.received_of(wire::kTypeConnTypeSet)[0].body);
    CHECK(ct && ct->conn_type == wire::kConnWired);
  }
  CHECK(live::ConnTypeOfXuid(live::Xuid()) == ConnType::kWired);
  CHECK(live::ConnTypeOfXuid(doa4::rpo::XuidOf(kHostNumber)) == ConnType::kUnknown);

  // Reconnect re-runs detector and re-posts ConnTypeSet.
  fake.CloseConn();
  CHECK(WaitUntil([&] { return live::ProcessClient()->signins() == 2; }, 500));
  CHECK(WaitUntil([&] { return fake.received_of(wire::kTypeConnTypeSet).size() == 2; }, 500));
  {
    const auto ct = wire::DecodeConnTypeSet(fake.received_of(wire::kTypeConnTypeSet)[1].body);
    CHECK(ct && ct->conn_type == wire::kConnWifi);
  }
  CHECK(live::ConnTypeOfXuid(live::Xuid()) == ConnType::kWifi);

  // MEMBERS flags bits 1..2 populate ConnTypeOfXuid (while preserving host bit 0).
  At(1000);
  const uint32_t jt = live::BeginJoin(kRoomSid);
  CHECK(WaitUntil([&] { return live::Ready(jt); }, 500));
  CHECK(live::FinishJoin(jt) == 0);
  wire::Members ms;
  ms.sid = live::SidBytes(kRoomSid);
  ms.token = Tok77();
  ms.members = {
      M(kHostNumber, "HOST", doa4::rpo::EncodeConnTypeInFlags(wire::kMemberFlagHost, ConnType::kWired)),
      M(0x010203, "ME", doa4::rpo::EncodeConnTypeInFlags(0, ConnType::kWifi)),
      M(0x0A0B0D, "UNK", 0),
  };
  fake.PushMembers(ms);
  CHECK(WaitUntil([&] {
    Frame(1001);
    return live::CurrentMembers().has_value();
  }, 500));
  CHECK(live::ConnTypeOfXuid(doa4::rpo::XuidOf(kHostNumber)) == ConnType::kWired);
  CHECK(live::ConnTypeOfXuid(live::Xuid()) == ConnType::kWifi);
  CHECK(live::ConnTypeOfXuid(doa4::rpo::XuidOf(0x0A0B0D)) == ConnType::kUnknown);

  live::Report(wire::kTypeRoomLeave, kRoomSid);
  CHECK(live::ConnTypeOfXuid(doa4::rpo::XuidOf(kHostNumber)) == ConnType::kUnknown);
  live::SetConnTypeDetectorForTest({});
  live::ResetForTest();
}

// The room's Max Ping survives a host change also where the server cannot re-add it: in the claim's own record, which the
// fallback create and a re-create after a server restart reuse. The new host's own setting for rooms it creates (200) is
// not it. Wrong versions: no cap in the claim; the new host's setting. Then an uncapped room: no cap is invented. Then two
// joins whose listing does not say the cap a claim needs: a stale list (the server's probe grant tells it) and an invited
// friend, who joins without a probe.
static void ClaimKeepsTheRoomsMaxPing() {
  using doa4::rpo::fake::Received;
  using doa4::rpo::fake::Reply;
  struct Case {
    uint16_t cap, listed_cap;
    bool invited;
  };
  for (const Case& cs : {Case{100, 100, false}, Case{0, 0, false}, Case{100, 0, false}, Case{100, 0, true}}) {
    const uint16_t cap = cs.cap;
    ProbeResponder host_udp;
    CHECK(host_udp.Start(true, 0));
    FakeServer fake({});
    fake.set_handler([&](const Received& r) -> std::vector<Reply> {
      if (r.type == wire::kTypeRoomSearch)
        return {{wire::kTypeRoomList,
                 wire::Encode(wire::RoomList{
                     r.seq, {Entry(kRoomSid, kHostNumber, RecordForMaxPing(kHostNumber, cs.listed_cap))}})}};
      if (r.type == wire::kTypeRoomLookup) {
        wire::RoomLookupResult res;
        res.req = r.seq;
        res.status = wire::kRoomLookupStatusOk;
        res.flags = uint8_t(wire::kLookupFlagHasRoom | wire::kLookupFlagHasInvite);
        res.pub_slots = 8;
        res.effective_cap = 8;
        res.room = Entry(kRoomSid, kHostNumber, RecordForMaxPing(kHostNumber, cap));
        return {{wire::kTypeRoomLookupResult, wire::Encode(res)}};
      }
      if (r.type == wire::kTypeRoomJoin && cap != 0 && !cs.invited)
        return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, wire::kStatusProbeRequired, {}})}};
      if (r.type == wire::kTypeRoomProbeReq)
        return {{wire::kTypeRoomProbeGrant, wire::Encode(wire::RoomProbeGrant{r.seq, 0, cap, kHostNumber, {127, 0, 0, 1},
                                                                              host_udp.port, Tok77()})}};
      if (r.type == wire::kTypeRoomJoinPing)
        return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, 0, Tok77()})}};
      if (r.type == wire::kTypeRoomClaim)  // refused for good: the client creates a fresh room
        return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 3, {}})}};
      return FakeServer::DefaultReply(r);
    });
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake, {{"DOA4_RPO_ALLOW_PRIVATE", "1"}}));
    live::SetCreateMaxPing(200);
    At(1000);
    uint32_t now = 1010;
    if (cs.invited) {
      live::SetLiveNotifyReady(true);
      std::atomic<bool> closed{false};
      live::FriendsBeginJoin(kRoomSid, doa4::rpo::XuidOf(kHostNumber), false, [&] { closed = true; });
      CHECK(WaitUntil([&] {
        Frame(now);
        now += 5;
        return closed.load();
      }, 500));
    } else {
      const uint32_t st = live::BeginSearch();
      CHECK(st != 0 && WaitUntil([&] { return live::Ready(st); }, 500));
      uint32_t scode = 99;
      live::FinishSearch(st, &scode);
      CHECK(scode == 0);
    }
    const uint32_t jt = live::BeginJoin(kRoomSid);
    CHECK(jt != 0 && WaitUntil([&] {
            Frame(now);
            now += 5;
            return live::Ready(jt);
          }, 1500));
    CHECK(live::FinishJoin(jt) == 0);
    const auto call = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x7777, 0x8888, kRoomSid);
    CHECK(call.ticket != 0 && WaitUntil([&] {
            Frame(now);
            now += 5;
            return live::Ready(call.ticket);
          }, 500));
    const auto cap_in = [](const std::optional<doa4::rp::meet::Record>& rec) {
      return rec ? int(doa4::rpo::ReadRecordMaxPing(*rec)) : -1;
    };
    const auto claims = fake.received_of(wire::kTypeRoomClaim), creates = fake.received_of(wire::kTypeRoomCreate);
    CHECK(claims.size() == 1 && creates.size() == 1);
    if (claims.size() == 1 && creates.size() == 1) {
      const auto cl = wire::DecodeRoomClaim(claims[0].body);
      const auto cr = wire::DecodeRoomCreate(creates[0].body);
      CHECK(cl && cap_in(wire::DecodeRecord(cl->record)) == cap);
      CHECK(cr && cap_in(wire::DecodeRecord(cr->record)) == cap);
    }
    CHECK(live::FinishGameCreate(call.ticket) == 0 && live::Hosting());
    live::SetCreateMaxPing(0);
    live::ResetForTest();
  }
}

// The Friends join's ping probe is polled by two threads (the overlay's tick and the session's frame): a good measurement
// joins, whichever of them sees it first. A guard for a race: it goes red reliably only with the window between the cancel
// and the taking of the preflight widened (wrong version: cancel first, so the other thread reads "no answer").
static void FriendsProbeWithTwoPollers() {
  using doa4::rpo::fake::Received;
  using doa4::rpo::fake::Reply;
  ProbeResponder host_udp;
  CHECK(host_udp.Start(true, 0));
  int joined = 0, refused = 0;
  constexpr int kRounds = 6;
  for (int round = 0; round < kRounds; ++round) {
    FakeServer fake({});
    fake.set_handler([&](const Received& r) -> std::vector<Reply> {
      if (r.type == wire::kTypeRoomLookup) {
        wire::RoomEntry room;
        room.sid = live::SidBytes(kRoomSid);
        room.host_number = kHostNumber;
        room.filled = 1;
        room.total = 8;
        room.record = RecordForMaxPing(kHostNumber, 100);
        wire::RoomLookupResult res;
        res.req = r.seq;
        res.status = wire::kRoomLookupStatusOk;
        res.flags = wire::kLookupFlagHasRoom;
        res.pub_slots = 8;
        res.effective_cap = 8;
        res.room = room;
        return {{wire::kTypeRoomLookupResult, wire::Encode(res)}};
      }
      if (r.type == wire::kTypeRoomProbeReq)
        return {{wire::kTypeRoomProbeGrant, wire::Encode(wire::RoomProbeGrant{r.seq, 0, 100, kHostNumber, {127, 0, 0, 1},
                                                                              host_udp.port, Tok77()})}};
      return FakeServer::DefaultReply(r);
    });
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake, {{"DOA4_RPO_ALLOW_PRIVATE", "1"}}));
    live::SetLiveNotifyReady(true);
    At(1000);
    std::atomic<bool> closed{false}, stop{false};
    live::FriendsBeginJoin(kRoomSid, doa4::rpo::XuidOf(kHostNumber), false, [&] { closed = true; });
    std::thread overlay([&] {
      while (!stop.load()) live::PollFriends();
    });
    uint32_t now = 1000;
    WaitUntil([&] {
      Frame(now);
      now += 5;
      return !live::FriendsSnapshot().join_busy;
    }, 1500);
    stop = true;
    overlay.join();
    const auto snap = live::FriendsSnapshot();
    joined += closed.load() && !snap.notice_is_error;
    refused += snap.notice_is_error;
    live::ResetForTest();
  }
  CHECK(joined == kRounds && refused == 0);
}

static void CreateMaxPingAndJoinPaths() {
  using doa4::rpo::fake::Received;
  using doa4::rpo::fake::Reply;
  ProbeResponder host_udp;
  CHECK(host_udp.Start(true, 0));

  constexpr uint64_t kSidOff = 0x8000000000000101ull;
  constexpr uint64_t kSidCap = 0x8000000000000102ull;
  constexpr uint64_t kSidStale = 0x8000000000000103ull;
  constexpr uint64_t kSidHigh = 0x8000000000000104ull;
  const wire::Token kProbeTok = Tok77();

  FakeServer fake({});
  fake.set_handler([&](const Received& r) -> std::vector<Reply> {
    if (r.type == wire::kTypeRoomSearch) {
      return {{wire::kTypeRoomList,
               wire::Encode(wire::RoomList{r.seq,
                                           {Entry(kSidOff, kHostNumber, RecordForMaxPing(kHostNumber, 0)),
                                            Entry(kSidCap, kHostNumber, RecordForMaxPing(kHostNumber, 100)),
                                            Entry(kSidStale, kHostNumber, RecordForMaxPing(kHostNumber, 0)),
                                            Entry(kSidHigh, kHostNumber, RecordForMaxPing(kHostNumber, 100))}})}};
    }
    if (r.type == wire::kTypeRoomJoin) {
      auto j = wire::DecodeRoomJoin(r.body);
      if (j && live::SidValue(j->sid) == kSidStale) {
        return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, wire::kStatusProbeRequired, {}})}};
      }
      return FakeServer::DefaultReply(r);
    }
    if (r.type == wire::kTypeRoomProbeReq) {
      return {{wire::kTypeRoomProbeGrant,
               wire::Encode(wire::RoomProbeGrant{r.seq, 0, 100, kHostNumber, {127, 0, 0, 1}, host_udp.port, kProbeTok})}};
    }
    if (r.type == wire::kTypeRoomJoinPing) {
      auto jp = wire::DecodeRoomJoinPing(r.body);
      if (jp && live::SidValue(jp->sid) == kSidHigh) {
        return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, wire::kStatusPingTooHigh, {}})}};
      }
      if (jp && jp->probe_token == kProbeTok && jp->path == doa4::rpo::PreJoinProbePlanner::kPathDirect) {
        return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, 0, Tok77()})}};
      }
      return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, wire::kStatusProbeRequired, {}})}};
    }
    return FakeServer::DefaultReply(r);
  });
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake, {{"DOA4_RPO_ALLOW_PRIVATE", "1"}}));

  // SetCreateMaxPing sanitizes invalid values and BeginCreate writes/omits "rpo_max_ping".
  live::SetCreateMaxPing(123);
  CHECK(live::CreateMaxPing() == 0);
  live::SetCreateMaxPing(150);
  CHECK(live::CreateMaxPing() == 150);
  At(1000);
  const auto c1 = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x7001, 1);
  CHECK(c1.ticket != 0 && WaitUntil([&] { return live::Ready(c1.ticket); }, 500));
  CHECK(live::FinishGameCreate(c1.ticket) == 0);
  {
    const auto rc = wire::DecodeRoomCreate(fake.received_of(wire::kTypeRoomCreate)[0].body);
    const auto rec = rc ? wire::DecodeRecord(rc->record) : std::nullopt;
    CHECK(rec && rec->count(doa4::rpo::kRecordKeyMaxPing) == 1 && rec->at(doa4::rpo::kRecordKeyMaxPing) == "150");
  }
  live::Report(wire::kTypeRoomDelete, c1.sid);

  live::SetCreateMaxPing(0);
  const auto c2 = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x7002, 2);
  CHECK(c2.ticket != 0 && WaitUntil([&] { return live::Ready(c2.ticket); }, 500));
  CHECK(live::FinishGameCreate(c2.ticket) == 0);
  {
    const auto rc = wire::DecodeRoomCreate(fake.received_of(wire::kTypeRoomCreate)[1].body);
    const auto rec = rc ? wire::DecodeRecord(rc->record) : std::nullopt;
    CHECK(rec && rec->count(doa4::rpo::kRecordKeyMaxPing) == 0);
  }
  live::Report(wire::kTypeRoomDelete, c2.sid);

  // Search populates max_ping_ms cache.
  const uint32_t st = live::BeginSearch();
  CHECK(st != 0 && WaitUntil([&] { return live::Ready(st); }, 500));
  uint32_t scode = 99;
  const auto list = live::FinishSearch(st, &scode);
  CHECK(scode == 0 && list.size() == 4);

  // 1. max_ping_ms == 0 skips probing completely.
  At(2000);
  const uint32_t j_off = live::BeginJoin(kSidOff);
  CHECK(j_off != 0 && WaitUntil([&] { return live::Ready(j_off); }, 500));
  CHECK(live::FinishJoin(j_off) == 0);
  CHECK(fake.received_of(wire::kTypeRoomProbeReq).empty());
  CHECK(fake.received_of(wire::kTypeRoomJoin).size() == 1);
  live::Report(wire::kTypeRoomLeave, kSidOff);

  // 2. max_ping_ms > 0 runs probe -> ROOM_JOIN_PING directly.
  auto drive_join = [&](uint32_t ticket, uint32_t start_ms) {
    uint32_t now = start_ms;
    return WaitUntil([&] {
      Frame(now);
      now += 15;
      return live::Ready(ticket);
    }, 500);
  };
  At(3000);
  const uint32_t j_cap = live::BeginJoin(kSidCap);
  CHECK(j_cap != 0);
  CHECK(live::HeldUntil(j_cap) > 3000u + live::kHoldMs);
  CHECK(drive_join(j_cap, 3000));
  CHECK(live::FinishJoin(j_cap) == 0);
  CHECK(fake.received_of(wire::kTypeRoomProbeReq).size() == 1);
  CHECK(fake.received_of(wire::kTypeRoomJoinPing).size() == 1);
  live::Report(wire::kTypeRoomLeave, kSidCap);

  // 3. Stale-list fallback: ROOM_JOIN returns StatusProbeRequired (12) -> transparently probes and joins!
  At(5000);
  const uint32_t j_stale = live::BeginJoin(kSidStale);
  CHECK(j_stale != 0);
  CHECK(drive_join(j_stale, 5000));
  CHECK(live::FinishJoin(j_stale) == 0);
  CHECK(fake.received_of(wire::kTypeRoomJoin).size() == 2);
  CHECK(fake.received_of(wire::kTypeRoomProbeReq).size() == 2);
  CHECK(fake.received_of(wire::kTypeRoomJoinPing).size() == 2);
  live::Report(wire::kTypeRoomLeave, kSidStale);

  // 4. StatusPingTooHigh (11) latches one-shot TakeJoinRefusal().
  At(7000);
  const uint32_t j_high = live::BeginJoin(kSidHigh);
  CHECK(j_high != 0);
  CHECK(drive_join(j_high, 7000));
  CHECK(live::FinishJoin(j_high) == live::kRefusedResult);
  const auto refusal = live::TakeJoinRefusal();
  CHECK(refusal.has_value() && refusal->max_ping_ms == 100 && refusal->measured_rtt_ms != 0xFFFF);
  CHECK(!live::TakeJoinRefusal().has_value());

  // 5. A ping refusal on a stale/superseded join (r.sid != h.sid) must not latch TakeJoinRefusal().
  At(9000);
  const uint32_t j_sup = live::BeginJoin(kSidHigh);
  CHECK(j_sup != 0);
  CHECK(drive_join(j_sup, 9000));
  const uint32_t j_new = live::BeginJoin(kSidOff);
  CHECK(j_new != 0 && WaitUntil([&] { return live::Ready(j_new); }, 500));
  CHECK(live::FinishJoin(j_new) == 0);
  CHECK(live::FinishJoin(j_sup) == live::kRefusedResult);
  CHECK(!live::TakeJoinRefusal().has_value());
  live::Report(wire::kTypeRoomLeave, kSidOff);

  host_udp.Stop();
  live::ResetForTest();
}

// A join refused because no public slot is free (status 4) keeps that reason for the game's notice, at whichever step of
// the join the server says it: the plain join, the ping permit, the join with the ping. No other refusal does.
static void FullLobbyJoinRefusal() {
  using doa4::rpo::JoinRefusal;
  using doa4::rpo::fake::Received;
  using doa4::rpo::fake::Reply;
  ProbeResponder host_udp;
  CHECK(host_udp.Start(true, 0));
  constexpr uint64_t kSid = 0x8000000000000111ull, kSidFree = 0x8000000000000112ull;
  struct Case {
    const char* what;
    uint16_t cap;           // the lobby's ping limit as the search listed it
    uint8_t join, grant, ping;  // the statuses of ROOM_JOINED, ROOM_PROBE_GRANT and ROOM_JOINED after the ping
    enum { kNothing, kNoSlot, kPing } want;
  };
  const Case cases[] = {
      {"plain join, full", 0, 4, 0, 0, Case::kNoSlot},
      {"permit, full", 100, 0, 4, 0, Case::kNoSlot},
      {"join with the ping, full", 100, 0, 0, 4, Case::kNoSlot},
      {"stale list, then the permit, full", 0, wire::kStatusProbeRequired, 4, 0, Case::kNoSlot},
      {"plain join, refused", 0, 2, 0, 0, Case::kNothing},
      {"plain join, no such room", 0, 3, 0, 0, Case::kNothing},
      {"plain join, in a room", 0, 5, 0, 0, Case::kNothing},
      {"permit, no such room", 100, 0, 3, 0, Case::kNothing},
      {"join with the ping, no such room", 100, 0, 0, 3, Case::kNothing},
      {"join with the ping, too high", 100, 0, 0, wire::kStatusPingTooHigh, Case::kPing},
  };
  std::mutex mu;
  Case cs = cases[0];
  bool invite = false;  // the search's answer comes with an invitation to kSid
  FakeServer fake({});
  fake.set_handler([&](const Received& r) -> std::vector<Reply> {
    std::lock_guard<std::mutex> l(mu);
    if (r.type == wire::kTypeRoomSearch) {
      wire::RoomEntry full = Entry(kSid, kHostNumber, RecordForMaxPing(kHostNumber, cs.cap));
      full.filled = full.total;
      std::vector<Reply> out;
      if (invite) {
        wire::FriendInvitePush push;
        push.invite.sid = live::SidBytes(kSid);
        push.invite.inviter_number = kHostNumber;
        push.invite.inviter_name = "HOST";
        push.invite.expires_s = 300;
        out.push_back({wire::kTypeFriendInvitePush, wire::Encode(push)});
      }
      out.push_back({wire::kTypeRoomList,
                     wire::Encode(wire::RoomList{
                         r.seq, {full, Entry(kSidFree, kHostNumber, RecordForMaxPing(kHostNumber, 0))}})});
      return out;
    }
    if (r.type == wire::kTypeRoomLookup) {  // the invited player's lookup, a moment before the last slot went
      wire::RoomLookupResult res;
      res.req = r.seq;
      res.status = wire::kRoomLookupStatusOk;
      res.flags = uint8_t(wire::kLookupFlagHasRoom | wire::kLookupFlagHasInvite);
      res.priv_slots = res.effective_cap = 6;
      res.room = Entry(kSid, kHostNumber, RecordForMaxPing(kHostNumber, 0));
      return {{wire::kTypeRoomLookupResult, wire::Encode(res)}};
    }
    if (r.type == wire::kTypeRoomJoin) {
      const auto j = wire::DecodeRoomJoin(r.body);
      if (!j || live::SidValue(j->sid) != kSid) return FakeServer::DefaultReply(r);
      return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, cs.join, {}})}};
    }
    if (r.type == wire::kTypeRoomProbeReq) {
      if (cs.grant != 0) return {{wire::kTypeRoomProbeGrant, wire::Encode(wire::RoomProbeGrant{r.seq, cs.grant})}};
      return {{wire::kTypeRoomProbeGrant, wire::Encode(wire::RoomProbeGrant{r.seq, 0, 100, kHostNumber, {127, 0, 0, 1},
                                                                            host_udp.port, Tok77()})}};
    }
    if (r.type == wire::kTypeRoomJoinPing)
      return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, cs.ping, {}})}};
    return FakeServer::DefaultReply(r);
  });
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake, {{"DOA4_RPO_ALLOW_PRIVATE", "1"}}));

  uint32_t now = 1000;
  // Searches and joins kSid under `c`; true when the refused join's answer is in. The frame after Ready takes the answer
  // on OnFrame's side; without it FinishJoin takes a plain join's answer itself.
  auto refused_join = [&](const Case& c, bool last_frame) -> uint32_t {
    {
      std::lock_guard<std::mutex> l(mu);
      cs = c;
    }
    now += 2000;
    At(now);
    const uint32_t s = live::BeginSearch();
    CHECK(s != 0 && WaitUntil([&] { return live::Ready(s); }, 500));
    const auto list = live::FinishSearch(s, nullptr);
    // A lobby with every slot taken stays in the list the game gets.
    CHECK(list.size() == 2 && list[0].id == kSid && list[0].record.at("open_public") == "0");
    const uint32_t j = live::BeginJoin(kSid);
    CHECK(j != 0);
    if (last_frame || c.cap != 0 || c.join == wire::kStatusProbeRequired) {
      CHECK(WaitUntil([&] {
        Frame(now += 15);
        return live::Ready(j);
      }, 500));
      Frame(now);
    }
    CHECK(WaitUntil([&] { return live::Ready(j); }, 500));
    return j;
  };
  const JoinRefusal no_slot{0xFFFF, 0, true};
  for (const Case& c : cases) {
    for (const bool last_frame : {true, false}) {
      const uint32_t j = refused_join(c, last_frame);
      CHECK(!live::TakeJoinRefusal());  // not before the game has the join's result
      CHECK(live::FinishJoin(j) == live::kRefusedResult);
      const std::optional<JoinRefusal> got = live::TakeJoinRefusal();
      const bool ok = c.want == Case::kNothing  ? !got
                      : c.want == Case::kNoSlot ? got == no_slot
                                                : got && !got->no_public_slot && got->max_ping_ms == 100;
      if (!ok) std::printf("full lobby join: %s (last frame %d)\n", c.what, int(last_frame));
      CHECK(ok);
      CHECK(!live::TakeJoinRefusal());  // one shot
    }
  }

  // One nobody read is gone with the next join, before that one has any answer.
  CHECK(live::FinishJoin(refused_join(cases[0], true)) == live::kRefusedResult);
  const uint32_t next = live::BeginJoin(kSidFree);
  CHECK(next != 0 && !live::TakeJoinRefusal());
  CHECK(WaitUntil([&] { return live::Ready(next); }, 500));
  CHECK(live::FinishJoin(next) == 0 && !live::TakeJoinRefusal());
  live::Report(wire::kTypeRoomLeave, kSidFree);

  // So it is with a join that cannot even start, a new search and a lobby of the player's own.
  CHECK(live::FinishJoin(refused_join(cases[0], true)) == live::kRefusedResult);
  CHECK(live::BeginJoin(0) == 0 && !live::TakeJoinRefusal());
  CHECK(live::FinishJoin(refused_join(cases[0], true)) == live::kRefusedResult);
  const uint32_t search = live::BeginSearch();
  CHECK(search != 0 && !live::TakeJoinRefusal());
  CHECK(WaitUntil([&] { return live::Ready(search); }, 500));
  live::FinishSearch(search);
  CHECK(live::FinishJoin(refused_join(cases[0], true)) == live::kRefusedResult);
  const auto own = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0x7301, 1);
  CHECK(own.ticket != 0 && !live::TakeJoinRefusal());
  CHECK(WaitUntil([&] { return live::Ready(own.ticket); }, 500));
  CHECK(live::FinishGameCreate(own.ticket) == 0);
  live::Report(wire::kTypeRoomDelete, own.sid);

  // The later refusal's reason replaces an unread one: a ping refusal, then a full lobby.
  CHECK(live::FinishJoin(refused_join(cases[9], true)) == live::kRefusedResult);
  CHECK(live::FinishJoin(refused_join(cases[0], true)) == live::kRefusedResult);
  CHECK(live::TakeJoinRefusal() == no_slot);

  // A join the player has already replaced by another leaves nothing behind.
  const uint32_t old = refused_join(cases[0], true);
  const uint32_t newer = live::BeginJoin(kSidFree);
  CHECK(newer != 0 && WaitUntil([&] { return live::Ready(newer); }, 500));
  CHECK(live::FinishJoin(newer) == 0);
  CHECK(live::FinishJoin(old) == live::kRefusedResult && !live::TakeJoinRefusal());
  live::Report(wire::kTypeRoomLeave, kSidFree);

  // An invitation opens the private slots too: who holds one is refused by a full lobby only, and reads that, whether he
  // picks the lobby in the search or takes the invitation in the Friends menu (which uses it up on this side).
  const JoinRefusal lobby_full{.lobby_full = true};
  {
    std::lock_guard<std::mutex> l(mu);
    invite = true;
  }
  for (size_t i = 0; i < 4; ++i) {
    CHECK(live::FinishJoin(refused_join(cases[i], true)) == live::kRefusedResult);
    CHECK(live::TakeJoinRefusal() == lobby_full);
  }
  {
    std::lock_guard<std::mutex> l(mu);
    invite = false;
    cs = cases[0];
  }
  bool closed = false;
  live::SetLiveNotifyReady(true);
  live::FriendsBeginJoin(kSid, doa4::rpo::XuidOf(kHostNumber), false, [&] { closed = true; });
  CHECK(WaitUntil([&] {
    Frame(now += 10);
    return closed;
  }, 500));
  CHECK(live::TakeInviteAcceptedNotify() && !live::InvitedTo(kSid));
  const uint32_t taken = live::BeginJoin(kSid);
  CHECK(taken != 0 && WaitUntil([&] { return live::Ready(taken); }, 500));
  CHECK(live::FinishJoin(taken) == live::kRefusedResult && live::TakeJoinRefusal() == lobby_full);
  // The next search lists the lobby for a player without an invitation again.
  CHECK(live::FinishJoin(refused_join(cases[0], true)) == live::kRefusedResult);
  CHECK(live::TakeJoinRefusal() == no_slot);

  // The online session ends (the server closes the connection): the reason goes with it. A frame before that keeps it.
  CHECK(live::FinishJoin(refused_join(cases[0], true)) == live::kRefusedResult);
  Frame(now += 15);
  CHECK(live::TakeJoinRefusal() == no_slot);
  CHECK(live::FinishJoin(refused_join(cases[0], true)) == live::kRefusedResult);
  fake.CloseConn();
  CHECK(WaitUntil([&] { return live::ProcessClient()->link() != doa4::rpo::Client::Link::kUp; }, 500));
  Frame(now += 15);
  CHECK(!live::TakeJoinRefusal());

  host_udp.Stop();
  live::ResetForTest();
}

// The invitation the server pushed is known by its lobby until it runs out or is dismissed.
static void InvitedToKnowsTheHeldInvitation() {
  FakeServer fake({});
  fake.set_handler([&](const doa4::rpo::fake::Received& r) -> std::vector<doa4::rpo::fake::Reply> {
    if (r.type != wire::kTypeRoomSearch) return FakeServer::DefaultReply(r);
    wire::FriendInvitePush push;
    push.invite.sid = live::SidBytes(kRoomSid);
    push.invite.inviter_number = kHostNumber;
    push.invite.inviter_name = "HOST";
    push.invite.expires_s = 300;
    return {{wire::kTypeFriendInvitePush, wire::Encode(push)},
            {wire::kTypeRoomList, wire::Encode(wire::RoomList{r.seq, {}})}};
  });
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));
  At(1000);
  CHECK(!live::InvitedTo(kRoomSid));
  const uint32_t t = live::BeginSearch();
  CHECK(t != 0 && WaitUntil([&] { return live::Ready(t); }, 500));
  live::FinishSearch(t);
  CHECK(live::InvitedTo(kRoomSid) && !live::InvitedTo(kRoomSid + 1));
  At(1000 + 299000);
  CHECK(live::InvitedTo(kRoomSid));
  At(1000 + 301000);
  CHECK(!live::InvitedTo(kRoomSid));
  live::ResetForTest();
}

static void FriendsPreflightProbeAndInviteBypass() {
  using doa4::rpo::fake::Received;
  using doa4::rpo::fake::Reply;
  ProbeResponder host_udp;
  CHECK(host_udp.Start(true, 0));

  const uint64_t inviter_xuid = doa4::rpo::XuidOf(kHostNumber);
  const wire::Token kProbeTok = Tok77();

  auto make_lookup = [&](uint32_t seq, uint64_t sid, uint16_t max_ping_ms, uint8_t flags) {
    wire::RoomEntry room;
    room.sid = live::SidBytes(sid);
    room.host_number = kHostNumber;
    room.filled = 1;
    room.total = 8;
    room.record = RecordForMaxPing(kHostNumber, max_ping_ms);
    wire::RoomLookupResult res;
    res.req = seq;
    res.status = wire::kRoomLookupStatusOk;
    res.flags = uint8_t(wire::kLookupFlagHasRoom | flags);
    res.pub_slots = 8;
    res.effective_cap = 8;
    res.room = room;
    return res;
  };

  // Subcase A: uninvited ping-capped room, probe fails (no UDP reply) -> aborts before on_ready_close_menu().
  {
    host_udp.reply.store(false);
    FakeServer fake({});
    fake.set_handler([&](const Received& r) -> std::vector<Reply> {
      if (r.type == wire::kTypeRoomLookup) {
        return {{wire::kTypeRoomLookupResult, wire::Encode(make_lookup(r.seq, kRoomSid, 50, 0))}};
      }
      if (r.type == wire::kTypeRoomProbeReq) {
        return {{wire::kTypeRoomProbeGrant,
                 wire::Encode(wire::RoomProbeGrant{r.seq, 0, 50, kHostNumber, {127, 0, 0, 1}, host_udp.port, kProbeTok})}};
      }
      return FakeServer::DefaultReply(r);
    });
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake, {{"DOA4_RPO_ALLOW_PRIVATE", "1"}}));
    live::SetLiveNotifyReady(true);

    At(1000);
    bool closed = false;
    live::FriendsBeginJoin(kRoomSid, inviter_xuid, false, [&] { closed = true; });
    uint32_t now = 1000;
    CHECK(WaitUntil([&] {
      Frame(now);
      now += 10;
      return fake.received_of(wire::kTypeRoomProbeReq).size() == 1;
    }, 500));
    // Carrier uses steady_clock for the 1000 ms pre-join probe timeout; poll PollFriends until it completes.
    for (int round = 0; round < 5 && live::FriendsSnapshot().join_busy; ++round) {
      WaitUntil([&] {
        Frame(now);
        now += 15;
        return !live::FriendsSnapshot().join_busy;
      }, 400);
    }
    CHECK(!closed);
    CHECK(!live::TakeInviteAcceptedNotify());
    const auto snap = live::FriendsSnapshot();
    CHECK(!snap.join_busy && snap.notice_is_error &&
          snap.notice_text == doa4::rpo::FormatPingRefusalMessage(0xFFFF, 50));
    live::ResetForTest();
  }

  // The lobby filled up between the lookup and the ping permit: the permit's refusal says so; another one stays general.
  for (const uint8_t status : {wire::kStatusFull, uint8_t(3)}) {
    FakeServer fake({});
    fake.set_handler([&](const Received& r) -> std::vector<Reply> {
      if (r.type == wire::kTypeRoomLookup)
        return {{wire::kTypeRoomLookupResult, wire::Encode(make_lookup(r.seq, kRoomSid, 50, 0))}};
      if (r.type == wire::kTypeRoomProbeReq)
        return {{wire::kTypeRoomProbeGrant, wire::Encode(wire::RoomProbeGrant{r.seq, status})}};
      return FakeServer::DefaultReply(r);
    });
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake));
    live::SetLiveNotifyReady(true);
    uint32_t now = 1000;
    At(now);
    bool closed = false;
    live::FriendsBeginJoin(kRoomSid, inviter_xuid, false, [&] { closed = true; });
    CHECK(WaitUntil([&] {
      Frame(now += 10);
      return !live::FriendsSnapshot().join_busy;
    }, 500));
    const auto snap = live::FriendsSnapshot();
    CHECK(!closed && !live::TakeInviteAcceptedNotify() && snap.notice_is_error);
    CHECK(snap.notice_text == (status == wire::kStatusFull ? "No public slots are available in that lobby."
                                                           : "Could not join that lobby."));
    live::ResetForTest();
  }

  // Subcase B: uninvited ping-capped room, probe passes -> closes menu and BeginJoin consumes stashed preflight.
  {
    host_udp.reply.store(true);
    FakeServer fake({});
    fake.set_handler([&](const Received& r) -> std::vector<Reply> {
      if (r.type == wire::kTypeRoomLookup) {
        return {{wire::kTypeRoomLookupResult, wire::Encode(make_lookup(r.seq, kRoomSid, 100, 0))}};
      }
      if (r.type == wire::kTypeRoomProbeReq) {
        return {{wire::kTypeRoomProbeGrant,
                 wire::Encode(wire::RoomProbeGrant{r.seq, 0, 100, kHostNumber, {127, 0, 0, 1}, host_udp.port, kProbeTok})}};
      }
      return FakeServer::DefaultReply(r);
    });
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake, {{"DOA4_RPO_ALLOW_PRIVATE", "1"}}));
    live::SetLiveNotifyReady(true);

    At(2000);
    bool closed = false;
    live::FriendsBeginJoin(kRoomSid, inviter_xuid, false, [&] { closed = true; });
    uint32_t now = 2000;
    CHECK(WaitUntil([&] {
      Frame(now);
      now += 15;
      return closed;
    }, 500));
    CHECK(live::TakeInviteAcceptedNotify());
    CHECK(fake.received_of(wire::kTypeRoomProbeReq).size() == 1);

    // Subsequent BeginJoin consumes stashed preflight and submits ROOM_JOIN_PING directly (no second PROBE_REQ).
    At(2500);
    const uint32_t jt = live::BeginJoin(kRoomSid);
    CHECK(jt != 0);
    CHECK(WaitUntil([&] {
      Frame(2510);
      return live::Ready(jt);
    }, 500));
    CHECK(live::FinishJoin(jt) == 0);
    CHECK(fake.received_of(wire::kTypeRoomProbeReq).size() == 1);
    CHECK(fake.received_of(wire::kTypeRoomJoinPing).size() == 1);
    live::ResetForTest();
  }

  // Subcase C: invited ping-capped room (kLookupFlagHasInvite) bypasses preflight probe completely.
  {
    FakeServer fake({});
    fake.set_handler([&](const Received& r) -> std::vector<Reply> {
      if (r.type == wire::kTypeRoomLookup) {
        return {{wire::kTypeRoomLookupResult,
                 wire::Encode(make_lookup(r.seq, kRoomSid, 50, wire::kLookupFlagHasInvite))}};
      }
      return FakeServer::DefaultReply(r);
    });
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake, {{"DOA4_RPO_ALLOW_PRIVATE", "1"}}));
    live::SetLiveNotifyReady(true);

    At(3000);
    bool closed = false;
    live::FriendsBeginJoin(kRoomSid, inviter_xuid, false, [&] { closed = true; });
    CHECK(WaitUntil([&] {
      Frame(3005);
      return closed;
    }, 500));
    CHECK(live::TakeInviteAcceptedNotify());
    CHECK(fake.received_of(wire::kTypeRoomProbeReq).empty());
    live::ResetForTest();
  }

  host_udp.Stop();
}

static void ReviewFixJoinAndPreflightCases() {
  using doa4::rpo::fake::Received;
  using doa4::rpo::fake::Reply;

  auto make_tok = [](uint8_t b) {
    wire::Token t{};
    t[0] = b;
    return t;
  };

  // (a)-(d): Ready() race closure, Abandon() during kProbing, grant.max_ping_ms==0 bypass, kJoinPing StatusProbeRequired retry once.
  {
    ProbeResponder host_udp;
    CHECK(host_udp.Start(true, 0));
    constexpr uint64_t kSidStale = 0x8000000000000201ull;
    constexpr uint64_t kSidAbandon = 0x8000000000000202ull;
    constexpr uint64_t kSidBypass = 0x8000000000000203ull;
    constexpr uint64_t kSidMigOk = 0x8000000000000204ull;
    constexpr uint64_t kSidMigLoop = 0x8000000000000205ull;
    const wire::Token kTokRace = make_tok(0xA1);
    const wire::Token kTokAb = make_tok(0xA2);
    const wire::Token kTokMig1 = make_tok(0xA3);
    const wire::Token kTokMig2 = make_tok(0xA4);

    std::atomic<int> mig_ok_jp{0};
    std::atomic<int> mig_loop_jp{0};
    std::atomic<int> mig_ok_pr{0};
    std::atomic<int> mig_loop_pr{0};
    std::atomic<uint64_t> active_probe_sid{0};

    FakeServer fake({});
    fake.set_handler([&](const Received& r) -> std::vector<Reply> {
      if (r.type == wire::kTypeRoomSearch) {
        return {{wire::kTypeRoomList,
                 wire::Encode(wire::RoomList{r.seq,
                                             {Entry(kSidStale, kHostNumber, RecordForMaxPing(kHostNumber, 0)),
                                              Entry(kSidAbandon, kHostNumber, RecordForMaxPing(kHostNumber, 100)),
                                              Entry(kSidBypass, kHostNumber, RecordForMaxPing(kHostNumber, 100)),
                                              Entry(kSidMigOk, kHostNumber, RecordForMaxPing(kHostNumber, 100)),
                                              Entry(kSidMigLoop, kHostNumber, RecordForMaxPing(kHostNumber, 100))}})}};
      }
      if (r.type == wire::kTypeRoomJoin) {
        auto j = wire::DecodeRoomJoin(r.body);
        if (j && live::SidValue(j->sid) == kSidStale) {
          return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, wire::kStatusProbeRequired, {}})}};
        }
        return FakeServer::DefaultReply(r);
      }
      if (r.type == wire::kTypeRoomProbeReq) {
        auto pr = wire::DecodeRoomProbeReq(r.body);
        const uint64_t sid = pr ? live::SidValue(pr->sid) : 0;
        active_probe_sid.store(sid);
        if (sid == kSidBypass) {
          return {{wire::kTypeRoomProbeGrant,
                   wire::Encode(wire::RoomProbeGrant{r.seq, 0, 0, kHostNumber, {127, 0, 0, 1}, host_udp.port, {}})}};
        }
        if (sid == kSidAbandon) {
          return {{wire::kTypeRoomProbeGrant,
                   wire::Encode(wire::RoomProbeGrant{r.seq, 0, 100, kHostNumber, {127, 0, 0, 1}, host_udp.port, kTokAb})}};
        }
        if (sid == kSidMigOk) {
          const int n = ++mig_ok_pr;
          return {{wire::kTypeRoomProbeGrant,
                   wire::Encode(wire::RoomProbeGrant{r.seq, 0, 100, kHostNumber, {127, 0, 0, 1}, host_udp.port,
                                                     n == 1 ? kTokMig1 : kTokMig2})}};
        }
        if (sid == kSidMigLoop) {
          const int n = ++mig_loop_pr;
          return {{wire::kTypeRoomProbeGrant,
                   wire::Encode(wire::RoomProbeGrant{r.seq, 0, 100, kHostNumber, {127, 0, 0, 1}, host_udp.port,
                                                     n == 1 ? kTokMig1 : kTokMig2})}};
        }
        return {{wire::kTypeRoomProbeGrant,
                 wire::Encode(wire::RoomProbeGrant{r.seq, 0, 100, kHostNumber, {127, 0, 0, 1}, host_udp.port, kTokRace})}};
      }
      if (r.type == wire::kTypeRoomJoinPing) {
        auto jp = wire::DecodeRoomJoinPing(r.body);
        const uint64_t sid = jp ? live::SidValue(jp->sid) : 0;
        if (sid == kSidMigOk) {
          const int n = ++mig_ok_jp;
          if (n == 1) {
            return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, wire::kStatusProbeRequired, {}})}};
          }
          return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, 0, Tok77()})}};
        }
        if (sid == kSidMigLoop) {
          ++mig_loop_jp;
          return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, wire::kStatusProbeRequired, {}})}};
        }
        return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, 0, Tok77()})}};
      }
      return FakeServer::DefaultReply(r);
    });
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake, {{"DOA4_RPO_ALLOW_PRIVATE", "1"}}));

    const uint32_t st = live::BeginSearch();
    CHECK(st != 0 && WaitUntil([&] { return live::Ready(st); }, 500));
    uint32_t scode = 99;
    CHECK(live::FinishSearch(st, &scode).size() == 5 && scode == 0);

    auto drive_join = [&](uint32_t ticket, uint32_t start_ms) {
      uint32_t now = start_ms;
      for (int round = 0; round < 5; ++round) {
        if (WaitUntil([&] {
              Frame(now);
              now += 15;
              return live::Ready(ticket);
            }, 400)) {
          return true;
        }
      }
      return live::Ready(ticket);
    };

    // (a) Ready() returns false when kPlainJoin receives StatusProbeRequired (12) before Frame() runs;
    //     Frame() transitions to kProbeReq and extends HeldUntil().
    At(1000);
    const uint32_t j_race = live::BeginJoin(kSidStale);
    CHECK(j_race != 0);
    const uint32_t held_before = live::HeldUntil(j_race);
    CHECK(held_before == 1000u + live::kHoldMs);
    CHECK(WaitUntil([&] { return live::ProcessClient()->Ready(j_race); }, 500));
    CHECK(!live::Ready(j_race));  // race closed: TakeDue must not fire before OnFrame transitions to kProbeReq
    Frame(5500);
    CHECK(WaitUntil([&] {
      Frame(5500);
      return fake.received_of(wire::kTypeRoomProbeReq).size() == 1;
    }, 500));
    CHECK(live::HeldUntil(j_race) == 5500u + live::kProbeHoldExtraMs);
    CHECK(live::HeldUntil(j_race) > held_before);
    CHECK(drive_join(j_race, 5510));
    CHECK(live::FinishJoin(j_race) == 0);
    live::Report(wire::kTypeRoomLeave, kSidStale);

    // (b) Abandon() cancels an active kProbing join (no further KindPreProbe packets leave).
    host_udp.reply.store(false);
    host_udp.received.store(0);
    At(3000);
    const uint32_t j_ab = live::BeginJoin(kSidAbandon);
    CHECK(j_ab != 0);
    uint32_t ab_now = 3000;
    CHECK(WaitUntil([&] {
      Frame(ab_now);
      ab_now += 10;
      return host_udp.received.load() >= 1;
    }, 500));
    live::Abandon(j_ab);
    const int after_abandon = host_udp.received.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(host_udp.received.load() == after_abandon);
    CHECK(fake.received_of(wire::kTypeRoomJoinPing).size() == 1);  // only j_race above
    host_udp.reply.store(true);

    // (c) grant.max_ping_ms == 0 bypass path: skips UDP probe, submits ROOM_JOIN directly.
    const size_t before_jp = fake.received_of(wire::kTypeRoomJoinPing).size();
    const size_t before_join = fake.received_of(wire::kTypeRoomJoin).size();
    At(5000);
    const uint32_t j_bypass = live::BeginJoin(kSidBypass);
    CHECK(j_bypass != 0);
    CHECK(drive_join(j_bypass, 5000));
    CHECK(live::FinishJoin(j_bypass) == 0);
    CHECK(fake.received_of(wire::kTypeRoomJoin).size() == before_join + 1);
    CHECK(fake.received_of(wire::kTypeRoomJoinPing).size() == before_jp);
    live::Report(wire::kTypeRoomLeave, kSidBypass);

    // (d1) kJoinPing receiving StatusProbeRequired (12) retries once and succeeds.
    At(7000);
    const uint32_t j_mig_ok = live::BeginJoin(kSidMigOk);
    CHECK(j_mig_ok != 0);
    CHECK(drive_join(j_mig_ok, 7000));
    CHECK(live::FinishJoin(j_mig_ok) == 0);
    CHECK(mig_ok_pr.load() == 2 && mig_ok_jp.load() == 2);
    live::Report(wire::kTypeRoomLeave, kSidMigOk);

    // (d2) kJoinPing repeatedly receiving StatusProbeRequired (12) stops after 1 retry (no loop).
    At(10000);
    const uint32_t j_mig_loop = live::BeginJoin(kSidMigLoop);
    CHECK(j_mig_loop != 0);
    CHECK(drive_join(j_mig_loop, 10000));
    CHECK(live::FinishJoin(j_mig_loop) == live::kRefusedResult);
    CHECK(mig_loop_pr.load() == 2 && mig_loop_jp.load() == 2);

    host_udp.Stop();
    live::ResetForTest();
  }

  // (e) Concurrent FriendsBeginJoin preflight + BeginJoin probe complete independently without deadlock.
  {
    ProbeResponder host_a, host_b;
    CHECK(host_a.Start(false, 0) && host_b.Start(true, 0));
    constexpr uint64_t kSidA = 0x8000000000000301ull;
    constexpr uint64_t kSidB = 0x8000000000000302ull;
    const wire::Token kTokA = make_tok(0xB1);
    const wire::Token kTokB = make_tok(0xB2);
    const uint64_t inviter_xuid = doa4::rpo::XuidOf(kHostNumber);
    std::atomic<uint64_t> jp_sid{0};
    std::optional<wire::Token> jp_tok;
    std::mutex jp_mu;

    FakeServer fake({});
    fake.set_handler([&](const Received& r) -> std::vector<Reply> {
      if (r.type == wire::kTypeRoomSearch) {
        return {{wire::kTypeRoomList,
                 wire::Encode(wire::RoomList{r.seq, {Entry(kSidB, kHostNumber, RecordForMaxPing(kHostNumber, 200))}})}};
      }
      if (r.type == wire::kTypeRoomLookup) {
        wire::RoomEntry room;
        room.sid = live::SidBytes(kSidA);
        room.host_number = kHostNumber;
        room.filled = 1;
        room.total = 8;
        room.record = RecordForMaxPing(kHostNumber, 200);
        wire::RoomLookupResult res;
        res.req = r.seq;
        res.status = wire::kRoomLookupStatusOk;
        res.flags = wire::kLookupFlagHasRoom;
        res.pub_slots = 8;
        res.effective_cap = 8;
        res.room = room;
        return {{wire::kTypeRoomLookupResult, wire::Encode(res)}};
      }
      if (r.type == wire::kTypeRoomProbeReq) {
        auto pr = wire::DecodeRoomProbeReq(r.body);
        const uint64_t sid = pr ? live::SidValue(pr->sid) : 0;
        const bool is_a = (sid == kSidA);
        return {{wire::kTypeRoomProbeGrant,
                 wire::Encode(wire::RoomProbeGrant{r.seq, 0, 200, kHostNumber, {127, 0, 0, 1},
                                                   is_a ? host_a.port : host_b.port, is_a ? kTokA : kTokB})}};
      }
      if (r.type == wire::kTypeRoomJoinPing) {
        if (auto jp = wire::DecodeRoomJoinPing(r.body)) {
          jp_sid.store(live::SidValue(jp->sid));
          std::lock_guard<std::mutex> l(jp_mu);
          jp_tok = jp->probe_token;
        }
        return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, 0, Tok77()})}};
      }
      return FakeServer::DefaultReply(r);
    });
    CHECK(fake.Start());
    GateFresh();
    CHECK(StartOnline(fake, {{"DOA4_RPO_ALLOW_PRIVATE", "1"}}));
    live::SetLiveNotifyReady(true);

    const uint32_t st = live::BeginSearch();
    CHECK(st != 0 && WaitUntil([&] { return live::Ready(st); }, 500));
    uint32_t scode = 99;
    CHECK(live::FinishSearch(st, &scode).size() == 1 && scode == 0);

    At(1000);
    bool closed = false;
    live::FriendsBeginJoin(kSidA, inviter_xuid, false, [&] { closed = true; });
    uint32_t now = 1000;
    CHECK(WaitUntil([&] {
      Frame(now);
      now += 10;
      return host_a.received.load() >= 1;
    }, 500));

    // Repeated FriendsBeginJoin click while preflight is active is ignored (no duplicate lookup/probe).
    live::FriendsBeginJoin(kSidA, inviter_xuid, false, [&] {});
    CHECK(fake.received_of(wire::kTypeRoomLookup).size() == 1);
    CHECK(fake.received_of(wire::kTypeRoomProbeReq).size() == 1);

    // Start room-browser BeginJoin(kSidB) while Friends preflight (kSidA) is actively probing.
    const uint32_t jb = live::BeginJoin(kSidB);
    CHECK(jb != 0);
    CHECK(WaitUntil([&] {
      Frame(now);
      now += 15;
      return live::Ready(jb);
    }, 1000));
    CHECK(live::FinishJoin(jb) == 0);
    {
      std::lock_guard<std::mutex> l(jp_mu);
      CHECK(jp_sid.load() == kSidB && jp_tok.has_value() && *jp_tok == kTokB);
    }
    // Friends preflight for kSidA must still be alive (not cancelled/wiped by kSidB completing).
    CHECK(live::FriendsSnapshot().join_busy && !closed);
    // Re-enable host_a so probes 3 & 4 answer with direct replies (quorum >= 2 -> kPathDirect at 1000 ms).
    host_a.reply.store(true);
    for (int round = 0; round < 6 && live::FriendsSnapshot().join_busy; ++round) {
      WaitUntil([&] {
        Frame(now);
        now += 15;
        return !live::FriendsSnapshot().join_busy;
      }, 400);
    }
    CHECK(closed && !live::FriendsSnapshot().join_busy && !live::FriendsSnapshot().notice_is_error);

    host_a.Stop();
    host_b.Stop();
    live::ResetForTest();
  }

  // (f) Friends preflight measured RTT exceeding max_ping_ms + expired stashed preflight causing BeginJoin re-probe.
  {
    ProbeResponder host_udp;
    CHECK(host_udp.Start(true, 80));
    const uint64_t inviter_xuid = doa4::rpo::XuidOf(kHostNumber);
    const wire::Token kTok = make_tok(0xC1);

    auto make_lookup = [&](uint32_t seq, uint16_t max_ping_ms) {
      wire::RoomEntry room;
      room.sid = live::SidBytes(kRoomSid);
      room.host_number = kHostNumber;
      room.filled = 1;
      room.total = 8;
      room.record = RecordForMaxPing(kHostNumber, max_ping_ms);
      wire::RoomLookupResult res;
      res.req = seq;
      res.status = wire::kRoomLookupStatusOk;
      res.flags = wire::kLookupFlagHasRoom;
      res.pub_slots = 8;
      res.effective_cap = 8;
      res.room = room;
      return res;
    };

    // Measured RTT (~80 ms) > max_ping_ms (50 ms) -> aborts before closing menu with measured refusal copy.
    {
      FakeServer fake({});
      fake.set_handler([&](const Received& r) -> std::vector<Reply> {
        if (r.type == wire::kTypeRoomLookup) {
          return {{wire::kTypeRoomLookupResult, wire::Encode(make_lookup(r.seq, 50))}};
        }
        if (r.type == wire::kTypeRoomProbeReq) {
          return {{wire::kTypeRoomProbeGrant,
                   wire::Encode(wire::RoomProbeGrant{r.seq, 0, 50, kHostNumber, {127, 0, 0, 1}, host_udp.port, kTok})}};
        }
        return FakeServer::DefaultReply(r);
      });
      CHECK(fake.Start());
      GateFresh();
      CHECK(StartOnline(fake, {{"DOA4_RPO_ALLOW_PRIVATE", "1"}}));
      live::SetLiveNotifyReady(true);

      At(1000);
      bool closed = false;
      live::FriendsBeginJoin(kRoomSid, inviter_xuid, false, [&] { closed = true; });
      uint32_t now = 1000;
      for (int round = 0; round < 6 && live::FriendsSnapshot().join_busy; ++round) {
        WaitUntil([&] {
          Frame(now);
          now += 15;
          return !live::FriendsSnapshot().join_busy;
        }, 400);
      }
      const auto snap = live::FriendsSnapshot();
      CHECK(!closed && !snap.join_busy && snap.notice_is_error);
      const size_t ping_pos = snap.notice_text.find("(Your ping: ");
      const size_t sep_pos = snap.notice_text.find(" ms / Max: 50 ms)");
      CHECK(ping_pos != std::string::npos && sep_pos != std::string::npos && sep_pos > ping_pos + 12);
      if (ping_pos != std::string::npos && sep_pos != std::string::npos && sep_pos > ping_pos + 12) {
        const uint16_t measured = uint16_t(std::stoul(snap.notice_text.substr(ping_pos + 12, sep_pos - (ping_pos + 12))));
        CHECK(measured > 50 && measured != 0xFFFF);
        CHECK(snap.notice_text == doa4::rpo::FormatPingRefusalMessage(measured, 50));
      }
      live::ResetForTest();
    }

    // Expired stashed preflight (> 9 s TTL) causes BeginJoin to re-probe instead of reusing stale token.
    {
      host_udp.delay_ms.store(0);
      FakeServer fake({});
      fake.set_handler([&](const Received& r) -> std::vector<Reply> {
        if (r.type == wire::kTypeRoomLookup) {
          return {{wire::kTypeRoomLookupResult, wire::Encode(make_lookup(r.seq, 100))}};
        }
        if (r.type == wire::kTypeRoomProbeReq) {
          return {{wire::kTypeRoomProbeGrant,
                   wire::Encode(wire::RoomProbeGrant{r.seq, 0, 100, kHostNumber, {127, 0, 0, 1}, host_udp.port, kTok})}};
        }
        return FakeServer::DefaultReply(r);
      });
      CHECK(fake.Start());
      GateFresh();
      CHECK(StartOnline(fake, {{"DOA4_RPO_ALLOW_PRIVATE", "1"}}));
      live::SetLiveNotifyReady(true);

      At(2000);
      bool closed = false;
      live::FriendsBeginJoin(kRoomSid, inviter_xuid, false, [&] { closed = true; });
      uint32_t now = 2000;
      CHECK(WaitUntil([&] {
        Frame(now);
        now += 15;
        return closed;
      }, 1000));
      CHECK(fake.received_of(wire::kTypeRoomProbeReq).size() == 1);

      // Advance past the 9 s stash TTL before calling BeginJoin.
      At(12000);
      const uint32_t jt = live::BeginJoin(kRoomSid);
      CHECK(jt != 0);
      uint32_t jnow = 12000;
      CHECK(WaitUntil([&] {
        Frame(jnow);
        jnow += 15;
        return live::Ready(jt);
      }, 1500));
      CHECK(live::FinishJoin(jt) == 0);
      CHECK(fake.received_of(wire::kTypeRoomProbeReq).size() == 2);
      CHECK(fake.received_of(wire::kTypeRoomJoinPing).size() == 1);
      live::ResetForTest();
    }

    host_udp.Stop();
  }
}

static void CreateAlpha152SearchJoinClaimAndClear() {
  using doa4::rpo::fake::Received;
  using doa4::rpo::fake::Reply;
  constexpr uint64_t kSidAlpha = 0x8000000000000401ull;
  constexpr uint64_t kSidNormal = 0x8000000000000402ull;

  auto make_record = [](uint32_t host_num, bool alpha) {
    doa4::rp::meet::Record rec = session::SessionRecord(host_num, HostCreate(), 0x42, SomeSettings());
    doa4::rpo::WriteRecordAlpha152(&rec, alpha);
    return wire::EncodeRecord(rec);
  };

  FakeServer fake({});
  fake.set_handler([&](const Received& r) -> std::vector<Reply> {
    if (r.type == wire::kTypeRoomSearch) {
      return {{wire::kTypeRoomList,
               wire::Encode(wire::RoomList{r.seq,
                                           {Entry(kSidAlpha, kHostNumber, make_record(kHostNumber, true)),
                                            Entry(kSidNormal, kHostNumber, make_record(kHostNumber, false))}})}};
    }
    if (r.type == wire::kTypeRoomClaim) {
      // Force fallback ROOM_CREATE so we inspect both ROOM_CLAIM and fallback ROOM_CREATE records.
      return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 3, {}})}};
    }
    return FakeServer::DefaultReply(r);
  });
  CHECK(fake.Start());
  GateFresh();
  CHECK(StartOnline(fake));

  std::vector<std::pair<bool, bool>> alpha_events;
  doa4::rpo::gate::SetRoomAlphaCallback(
      [&](bool in_room, bool alpha152) { alpha_events.emplace_back(in_room, alpha152); });

  // 1. Hosting with CreateAlpha152(true) writes rpo_alpha152="1", sets CurrentRoomAlpha152() & gate::RoomAlpha152().
  live::SetCreateAlpha152(true);
  CHECK(live::CreateAlpha152());
  At(1000);
  const auto c_alpha = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0xA101, 0x11);
  CHECK(c_alpha.ticket != 0 && WaitUntil([&] { return live::Ready(c_alpha.ticket); }, 500));
  CHECK(!live::CurrentRoomAlpha152() && !doa4::rpo::gate::RoomAlpha152());  // not active until FinishCreate succeeds
  CHECK(live::FinishGameCreate(c_alpha.ticket) == 0);
  CHECK(live::Hosting() && live::CurrentRoomAlpha152() && doa4::rpo::gate::RoomAlpha152());
  CHECK(alpha_events.size() == 1 && alpha_events.back() == std::make_pair(true, true));
  {
    const auto creates = fake.received_of(wire::kTypeRoomCreate);
    CHECK(creates.size() == 1);
    if (creates.size() == 1) {
      const auto m = wire::DecodeRoomCreate(creates[0].body);
      const auto rec = m ? wire::DecodeRecord(m->record) : std::nullopt;
      CHECK(rec && doa4::rpo::ReadRecordAlpha152(*rec));
    }
  }
  live::Report(wire::kTypeRoomDelete, c_alpha.sid);
  CHECK(!live::CurrentRoomAlpha152() && !doa4::rpo::gate::RoomAlpha152());
  CHECK(alpha_events.size() == 2 && alpha_events.back() == std::make_pair(false, false));

  // 2. Hosting with CreateAlpha152(false) omits rpo_alpha152 and keeps CurrentRoomAlpha152() & gate::RoomAlpha152() false.
  live::SetCreateAlpha152(false);
  CHECK(!live::CreateAlpha152());
  At(2000);
  const auto c_norm = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0xA102, 0x12);
  CHECK(c_norm.ticket != 0 && WaitUntil([&] { return live::Ready(c_norm.ticket); }, 500));
  CHECK(live::FinishGameCreate(c_norm.ticket) == 0);
  CHECK(live::Hosting() && !live::CurrentRoomAlpha152() && !doa4::rpo::gate::RoomAlpha152());
  CHECK(alpha_events.size() == 3 && alpha_events.back() == std::make_pair(true, false));
  {
    const auto creates = fake.received_of(wire::kTypeRoomCreate);
    CHECK(creates.size() == 2);
    if (creates.size() == 2) {
      const auto m = wire::DecodeRoomCreate(creates[1].body);
      const auto rec = m ? wire::DecodeRecord(m->record) : std::nullopt;
      CHECK(rec && !doa4::rpo::ReadRecordAlpha152(*rec) && rec->find(doa4::rpo::kRecordKeyAlpha152) == rec->end());
    }
  }
  live::Report(wire::kTypeRoomDelete, c_norm.sid);
  CHECK(alpha_events.size() == 4 && alpha_events.back() == std::make_pair(false, false));

  // 3. Search populates RoomHasAlpha152(sid); joining an Alpha-152 room sets CurrentRoomAlpha152() & gate::RoomAlpha152().
  const uint32_t st = live::BeginSearch();
  CHECK(st != 0 && WaitUntil([&] { return live::Ready(st); }, 500));
  uint32_t scode = 99;
  CHECK(live::FinishSearch(st, &scode).size() == 2 && scode == 0);
  CHECK(live::RoomHasAlpha152(kSidAlpha));
  CHECK(!live::RoomHasAlpha152(kSidNormal));
  CHECK(!live::RoomHasAlpha152(0x80000000000004FFull));

  At(3000);
  const uint32_t jt = live::BeginJoin(kSidAlpha);
  CHECK(jt != 0 && WaitUntil([&] { return live::Ready(jt); }, 500));
  CHECK(live::FinishJoin(jt) == 0);
  CHECK(live::CurrentRoomAlpha152() && doa4::rpo::gate::RoomAlpha152());
  CHECK(alpha_events.size() == 5 && alpha_events.back() == std::make_pair(true, true));

  // 4. Host migration (ROOM_CLAIM + fallback ROOM_CREATE) preserves rpo_alpha152 even when CreateAlpha152() is false.
  uint32_t now = 3100;
  const auto claim = live::BeginGameCreate(HostCreate(), std::nullopt, SomeSettings(), 0xA103, 0x13, kSidAlpha);
  CHECK(claim.ticket != 0 && WaitUntil([&] {
          Frame(now);
          now += 10;
          return live::Ready(claim.ticket);
        }, 500));
  {
    const auto claims = fake.received_of(wire::kTypeRoomClaim);
    const auto creates = fake.received_of(wire::kTypeRoomCreate);
    CHECK(claims.size() == 1 && creates.size() == 3);
    if (claims.size() == 1 && creates.size() == 3) {
      const auto cl = wire::DecodeRoomClaim(claims[0].body);
      const auto cr = wire::DecodeRoomCreate(creates[2].body);
      const auto cl_rec = cl ? wire::DecodeRecord(cl->record) : std::nullopt;
      const auto cr_rec = cr ? wire::DecodeRecord(cr->record) : std::nullopt;
      CHECK(cl_rec && doa4::rpo::ReadRecordAlpha152(*cl_rec));
      CHECK(cr_rec && doa4::rpo::ReadRecordAlpha152(*cr_rec));
    }
  }
  CHECK(live::FinishGameCreate(claim.ticket) == 0 && live::Hosting() && live::CurrentRoomAlpha152() &&
        doa4::rpo::gate::RoomAlpha152());
  CHECK(alpha_events.back() == std::make_pair(true, true));

  // 5. ROOM_GONE (reason 2 = host deleted) clears CurrentRoomAlpha152(), and ResetForTest clears both flags.
  live::Report(wire::kTypeRoomDelete, live::CurrentSid());
  CHECK(!live::CurrentRoomAlpha152() && !doa4::rpo::gate::RoomAlpha152());
  const uint32_t jt2 = live::BeginJoin(kSidAlpha);
  CHECK(jt2 != 0 && WaitUntil([&] { return live::Ready(jt2); }, 500));
  CHECK(live::FinishJoin(jt2) == 0 && live::CurrentRoomAlpha152() && doa4::rpo::gate::RoomAlpha152());
  fake.PushRoomGone(live::SidBytes(kSidAlpha), 2);
  CHECK(WaitUntil([&] {
    Frame(now);
    now += 10;
    return live::Counters().rooms_gone >= 1;
  }, 500));
  CHECK(!live::CurrentRoomAlpha152());

  doa4::rpo::gate::SetRoomAlphaCallback({});
  live::SetCreateAlpha152(true);
  live::ResetForTest();
  CHECK(!live::CreateAlpha152() && !live::CurrentRoomAlpha152());
}

int main() {
  InitialValues();
  Pure();
  const fs::path root = fs::temp_directory_path() / ("doa4_rpo_live_rooms_test_" + std::to_string(_getpid()));
  std::error_code ec;
  fs::create_directories(root, ec);
  g_ud = root / "ud";
  live::SetCarrierPortForTest(0);
  live::SetReconnectForTest(std::array<uint32_t, 4>{50, 50, 50, 50});
  live::SetClockForTest([] { return g_now.load(); });
  SetMadeUpRetailMax();  // Task 21 (R256): before any start

  CreateAnsweredLater();
  CreateNeverAnswered(10000, 16000, true);   // late at +6000: a ROOM_DELETE
  CreateNeverAnswered(20000, 27999, true);   // +7999: still late
  CreateNeverAnswered(30000, 38000, false);  // +8000: expired, no ROOM_DELETE
  CreateNeverAnswered(40000, 48100, false);  // +8100 (the plan's): never reaches rpo::live
  LateOther();
  LateJoin();
  Search();
  SearchRate();
  JoinAndMembers();
  JoinMembersFirst();
  Heartbeat();
  GateHost();
  GateEndsWithItsRoom();  // Task 26 I1
  JoinNeverAnswered(50000, 56000, true);  // late at +6000: a ROOM_LEAVE
  JoinNeverAnswered(60000, 68000, false);  // +8000: expired
  GateWindow();
  ReSignIn(0);
  ReSignIn(4);
  ReSignIn(5);
  HostNoRejoin();
  HostLeave();
  NonHostLeave();
  LeaveBeforeHostCreate();
  Repost();
  RepostFutureStamp();
  RepostGuard();
  HostLeaveNoRepost();
  Undelivered();
  TicketRiseBeforeFirstFrame();
  RttReport();
  Offline();
  OwnXuid();
  RoomStartedHookOnce();  // release plan Task 3
  InputsOnlyRecv();       // match-wait Task 8a
  FightDesync();
  LobbyReplayRecv();
  DropEndAcks();          // match-wait Task 8b
  EndNoticeKeptAndResent();        // match-wait Task 8b Part 2
  EndNoticeKeptOnlyWhenCurrent();
  EndNoticeWithDropSwitch();
  RoomPingsRows();  // release plan 3, item 6
  RoomPingsCarrier();
  CatalogOnFrameAndMemberOrder();     // custom costumes Task 4
  CatalogLiveOverwriteAndClear();
  CatalogCorruptRejectedAndLogged();
  CatalogPrunedAndRoomScoped();
  CatalogLocalIndexStartupAndLive();
  CatalogSurvivesTcpSplitBehindOlderMembers();
  CatalogHostVsNonHostLeaveReport();
  ClaimHappyPathAndCatalogSurvival();
  ClaimRaceRetryAndNoTightLoop();
  ClaimFallbackOnNoRoomAndTimeout();
  ClaimFallbackAbortsIfSidMoved();
  ClaimAbandonUndeliveredAndEvictedAck6();
  ClaimIgnoresLeaveWhileInFlight();
  LookupFailureDoesNotQueueNotify();
  SearchPreservesLivePublicPrivateSlotBreakdown();
  PollFriendsRechecksJoinGuardsBeforeNotify();
  LookupSuccessCachesInviteAndClosesMenu();
  PresenceSetSentOnlyOnActivityChange();
  InOnlineMatchTracksRoomStartAndPresenceCtx();
  ConnTypeAutoPostAndMembersFlags();
  ClaimKeepsTheRoomsMaxPing();
  FriendsProbeWithTwoPollers();
  CreateMaxPingAndJoinPaths();
  FullLobbyJoinRefusal();
  InvitedToKnowsTheHeldInvitation();
  FriendsPreflightProbeAndInviteBypass();
  ReviewFixJoinAndPreflightCases();
  CreateAlpha152SearchJoinClaimAndClear();

  live::SetRoomStartedHook({});
  live::SetClockForTest({});
  live::ResetForTest();
  fs::remove_all(root, ec);
  std::printf("%s: %d checks, %d failures\n", g_failures ? "FAILED" : "PASSED", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
