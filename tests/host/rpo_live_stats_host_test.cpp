// Host test for the stats decisions of the DOA ONLINE mode (src/retail/rpo_live.h "Stats through the server"; real
// online plan Task 16a, brief items 5, 6, 9, 10, R124-R130), against the fake server of rpo_fake_server.h on
// 127.0.0.1:0. Built and run by run_rpo_live_stats_test.bat. rp_live.cpp gets only wiring (R98): every decision it
// makes about a stats write or read is one of these calls.
//
// The fake's STATS_WRITE answer here is a hypothesis about the Go server's store.go ApplyWrite (:356-388): a write_id it
// applied before answers 1; a write naming another xuid than the signed-in player's answers 2 (store.go:363-365); any
// other write answers 0. It does not check the props (Go refuses bad types, wrap-around, more than 64 props: 2) and
// keeps no values.
//
// Temp folders live under %TEMP%\doa4_rpo_live_stats_test_<pid>\ and are removed at the end.

#include "rpo_fake_server.h"

#include "../../src/retail/rp_switch.h"
#include "../../src/retail/rpo_costume_gate.h"  // Task 21 (R256): a made-up captured table before the starts
#include "../../src/retail/rpo_economy.h"
#include "../../src/retail/rpo_live.h"
#include "../../src/retail/rpo_stats.h"
#include "../../src/retail/rpo_unsent.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <thread>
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
namespace rs = doa4::rpo::stats;
using doa4::rp::Switch;
using doa4::rpo::Client;
using doa4::rpo::Unsent;
using doa4::rpo::fake::FakeServer;
using doa4::rpo::fake::Received;
using doa4::rpo::fake::Reply;
using Record = doa4::rp::meet::Record;
using Env = std::map<std::string, std::string>;
using Clock = std::chrono::steady_clock;
using Bytes = std::vector<uint8_t>;

namespace {

constexpr uint32_t kNumber = 0x010203;  // the fake's default WELCOME number
constexpr uint64_t kOwn = 0x0009000000000000ull + kNumber;
constexpr uint64_t kOther = kOwn + 1;

Switch Parsed(const Env& env) {
  return doa4::rp::Parse([&env](const char* name) -> std::string {
    const auto it = env.find(name);
    return it == env.end() ? std::string() : it->second;
  });
}

std::string Hex(const doa4::rpo::crypto::Key32& k) {
  static const char kHex[] = "0123456789abcdef";
  std::string s;
  for (uint8_t b : k) {
    s += kHex[b >> 4];
    s += kHex[b & 15];
  }
  return s;
}

Env OnlineEnv(uint16_t port, const doa4::rpo::crypto::Key32& key) {
  return {{"DOA4_RP", "online"}, {"DOA4_RPO_SERVER", "127.0.0.1:" + std::to_string(port)}, {"DOA4_RPO_KEY", Hex(key)}};
}

Bytes ReadAll(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return Bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

uintmax_t SizeOf(const fs::path& p) {
  std::error_code ec;
  const uintmax_t n = fs::file_size(p, ec);
  return ec ? uintmax_t(-1) : n;
}

bool WaitUntil(const std::function<bool()>& cond, int bound_ms) {
  const Clock::time_point end = Clock::now() + std::chrono::milliseconds(bound_ms);
  while (Clock::now() < end) {
    if (cond()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return cond();
}

struct Lines {
  std::mutex mu;
  std::vector<std::string> lines;
  doa4::rpo::Log Sink() {
    return [this](const std::string& l) {
      std::lock_guard<std::mutex> lock(mu);
      lines.push_back(l);
    };
  }
  bool Holds(const std::string& part) {
    std::lock_guard<std::mutex> lock(mu);
    for (const auto& l : lines)
      if (l.find(part) != std::string::npos) return true;
    return false;
  }
  size_t Count(const std::string& part) {
    std::lock_guard<std::mutex> lock(mu);
    size_t n = 0;
    for (const auto& l : lines) n += l.find(part) != std::string::npos;
    return n;
  }
  size_t Size() {  // M1 B3 Task 3: every line, for "no line added"
    std::lock_guard<std::mutex> lock(mu);
    return lines.size();
  }
};

FakeServer::Options Opts() {
  FakeServer::Options o;
  for (int i = 0; i < 32; ++i) o.server_seed[i] = uint8_t(0xA0 + i);
  wire::View v;  // view 0x0F, Grade Points p20000018 = 9600 (calls.md 6b), as the server would hold it
  v.view_id = 0x0F;
  wire::Prop p;
  p.prop_id = 0x2018;
  p.type = 2;
  p.raw = {0x80, 0x25, 0, 0, 0, 0, 0, 0};
  v.props.push_back(p);
  o.views.push_back(v);
  return o;
}

// The Go store's decided answers to STATS_WRITE (see the header); every other request as the fake's default.
// close_first: the first write is applied and then the connection is closed before its ACK leaves.
struct GoLikeStats {
  std::mutex mu;
  std::set<std::array<uint8_t, 16>> applied;
  bool close_first = false;
  int closes = 0;
  FakeServer::Handler Handler() {
    return [this](const Received& r) -> std::vector<Reply> {
      if (r.type != wire::kTypeStatsWrite) return FakeServer::DefaultReply(r);
      const std::optional<wire::StatsWrite> w = wire::DecodeStatsWrite(r.body);
      if (!w) return {{0, {}}};  // Go closes on a malformed body
      std::lock_guard<std::mutex> l(mu);
      if (w->xuid != kOwn) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
      if (applied.count(w->write_id)) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 1})}};
      applied.insert(w->write_id);
      if (close_first && closes == 0) {
        ++closes;
        return {{0, {}}};  // applied, then the connection is gone before the ACK
      }
      return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 0})}};
    };
  }
};

std::vector<wire::StatsWrite> WritesSeen(const FakeServer& f) {
  std::vector<wire::StatsWrite> out;
  for (const Received& r : f.received_of(wire::kTypeStatsWrite)) {
    if (auto w = wire::DecodeStatsWrite(r.body)) out.push_back(*w);
  }
  return out;
}

const wire::Prop* PropOf(const wire::StatsWrite& w, uint32_t view, uint16_t id) {
  for (const wire::View& v : w.views) {
    if (v.view_id != view) continue;
    for (const wire::Prop& p : v.props)
      if (p.prop_id == id) return &p;
  }
  return nullptr;
}

std::string Get(const std::optional<Record>& r, const std::string& key) {
  if (!r) return "<no row>";
  const auto it = r->find(key);
  return it == r->end() ? "<no key>" : it->second;
}

// ---- Task 16b: the boards ----
// The fake's BOARD_READ answer here is a hypothesis about the Go server's store.go Board (:453-492) and stats.go
// SortBoard / PageStart (:329-373): a fixed board per view, rating descending (no ties here); total = the board's size;
// mode 0 starts at start_rank (0 read as 1), mode 1 at the page of `rows` rows holding the xuid's rank (pages 1, 1+rows,
// ...); a player not on the board, a start past the end or another mode: no row; the page echoes the asked view and
// rating prop; each row carries the player's rating prop (Go: the player's WHOLE view) and the stored name (Go: names
// pass names.Check at sign-in; the fake's "ab-c" is one Go would refuse, to show the client sanitises). DIFFERENT from
// Go: the boards are fixed (Go: from the store's stats), no rate limit (ack7_next scripts ACK 7 for the next BOARD_READ,
// as Go's dispatch answers ANY request over the rate), stats_next answers a STATS instead (a reply of another type).
constexpr uint64_t kThird = kOwn + 7;
// M1 B3 (R314, G5): the sign-in prefetch's views, the brief's literals (every board view the two board screens use)
constexpr std::array<uint32_t, 29> kBoardViewsLit = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A,
                                                     0x0C, 0x0D, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x1B,
                                                     0x1C, 0x1D, 0x20, 0x21, 0x22, 0x30, 0x31, 0x32, 0x33};
struct Entry16 {
  uint64_t xuid;
  const char* name;
  int64_t rating;
};
struct GoLikeBoards {
  std::mutex mu;
  bool ack7_next = false, stats_next = false;
  uint32_t delay_ms = 0;
  std::vector<wire::BoardRead> reads;
  std::vector<wire::BoardRead> Reads() {
    std::lock_guard<std::mutex> l(mu);
    return reads;
  }
  static std::vector<Entry16> BoardOf(uint32_t view) {
    if (view == 0x0F) return {{kOther, "ab-c", 9700}, {kOwn, "me", 9600}, {kThird, "x", 100}};
    if (view == 0x04) return {{kOwn, "me", 50}};
    return {};
  }
  static wire::BoardPage PageFor(const wire::BoardRead& q) {
    const std::vector<Entry16> es = BoardOf(q.view_id);
    wire::BoardPage p;
    p.view_id = q.view_id;
    p.rating_prop = q.rating_prop;
    p.total = uint32_t(es.size());
    uint32_t start = 0;
    if (q.mode == 0) {
      start = q.start_rank == 0 ? 1 : q.start_rank;
    } else if (q.mode == 1) {
      for (size_t i = 0; i < es.size(); ++i)
        if (es[i].xuid == q.xuid) start = uint32_t(i) / q.rows * q.rows + 1;
    }
    if (start == 0 || start > p.total) return p;
    for (uint32_t rank = start; rank <= p.total && p.rows.size() < q.rows; ++rank) {
      const Entry16& e = es[rank - 1];
      wire::BoardRow row;
      row.rank = rank;
      row.xuid = e.xuid;
      row.name = e.name;
      wire::Prop r;
      r.prop_id = q.rating_prop;
      r.type = 2;
      for (int i = 0; i < 8; ++i) r.raw[size_t(i)] = uint8_t(uint64_t(e.rating) >> (8 * i));
      row.props.push_back(r);
      p.rows.push_back(row);
    }
    return p;
  }
  FakeServer::Handler Handler() {
    return [this](const Received& r) -> std::vector<Reply> {
      if (r.type != wire::kTypeBoardRead) return FakeServer::DefaultReply(r);
      const std::optional<wire::BoardRead> q = wire::DecodeBoardRead(r.body);
      if (!q) return {{0, {}}};  // Go closes on a malformed body
      std::lock_guard<std::mutex> l(mu);
      reads.push_back(*q);
      if (ack7_next) {
        ack7_next = false;
        return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 7})}};
      }
      if (stats_next) {
        stats_next = false;
        return {{wire::kTypeStats, wire::Encode(wire::Stats{r.seq, {}})}};
      }
      return {{wire::kTypeBoard, wire::Encode(wire::Board{r.seq, PageFor(*q)}), delay_ms}};
    };
  }
};

uint32_t g_now = 1000;  // the boards' clock (SetClockForTest) and the OnFrame argument
// Runs OnFrame(g_now) every 5 ms until `cond` holds or `bound_ms` passes.
bool Frames(const std::function<bool()>& cond, int bound_ms) {
  const Clock::time_point end = Clock::now() + std::chrono::milliseconds(bound_ms);
  while (Clock::now() < end) {
    live::OnFrame(g_now);
    if (cond()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return cond();
}
std::vector<doa4::rp::stats::View> Spec(uint32_t view) { return {doa4::rp::stats::View{view, {1, 2}}}; }
bool ReadIs(const wire::BoardRead& q, uint32_t view, uint16_t rating, uint8_t mode, uint32_t start, uint64_t xuid,
            uint8_t rows) {
  const bool ok = q.view_id == view && q.rating_prop == rating && q.mode == mode && q.start_rank == start &&
                  q.xuid == xuid && q.rows == rows;
  if (!ok) {
    std::printf("  read: view 0x%X rating 0x%X mode %u start %u xuid %016llx rows %u\n", q.view_id, q.rating_prop,
                q.mode, q.start_rank, static_cast<unsigned long long>(q.xuid), q.rows);
  }
  return ok;
}

int g_stops = 0;
// T1.7: outside the one block that expects a stop, a stop is a counted failure, never the code's debug assert.
int g_unexpected_stops = 0;
void DefaultStops() {
  rs::detail::SetStopHookForTest([](const std::string& what) {
    ++g_unexpected_stops;
    std::printf("FAIL unexpected stop: %s\n", what.c_str());
    std::fflush(stdout);
  });
}

// ---- groups ----

// Before any start: no row for anything, nothing counted (the production initialisers, #0850).
void BeforeStart() {
  CHECK(!live::StatsRead(kOwn, 0x0F).has_value());
  const live::StatsCounters c = live::StatsCount();
  CHECK(c.queued == 0 && c.other_xuid == 0 && c.offline_not_sent == 0 && c.client_ended == 0 && c.other_reads == 0);
  CHECK(live::UnsentFile(fs::path("ud")) == fs::path("ud") / "online" / "unsent_stats.bin");
  // Task 16b: no board before a start (the own row), nothing wanted, nothing counted
  CHECK(!live::BoardFor(0, kOwn, 10, Spec(0x0F)).has_value());
  const live::BoardCounters b = live::BoardCount();
  CHECK(b.sent == 0 && b.pages == 0 && b.dropped == 0 && b.prefetches == 0);
  CHECK(live::BoardsCacheCount().wants_refused == 0 && live::BoardsCacheCount().puts == 0);
}

// Design 7.4 / 7.7, items 5, 9, 10: an online start answers own reads from the WELCOME's views (seeded before
// AtPostSetup returns), another player's read is "no row" with one line naming the asked xuid; an own write goes to
// the server (one STATS_WRITE per game write, own xuid, op from the table) and the file is empty after its ACK.
// Wrong versions: views not seeded (or seeded after the start returned), a read of any xuid answered from own rows, the
// write sent under another xuid, the in-memory row not updated, a record left in the file after ACK 0.
void OnlineReadsAndWrites(const fs::path& root) {
  const fs::path ud = root / "online1";
  FakeServer fake(Opts());
  GoLikeStats go;
  fake.set_handler(go.Handler());
  CHECK(fake.Start());
  Lines log;
  const live::StartReport rep = live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink());
  CHECK(rep.start == live::Start::kOnline);
  CHECK(live::Xuid() == kOwn);
  CHECK(Get(live::StatsRead(kOwn, 0x0F), "p20000018") == "0000000000002580");
  CHECK(!live::StatsRead(kOwn, 0x0D).has_value());
  CHECK(!live::StatsRead(kOther, 0x0F).has_value());
  CHECK(log.Holds("stats: read of another player (xuid 0009000000010204): no row"));
  CHECK(live::StatsCount().other_reads == 1);

  const live::WriteOutcome a = live::StatsWrite(
      kOwn, {{0x0F, {{"p20000018", "00000000000026ac"}, {"p00000005", "00000003"}}},
             {0x0D, {{"p20000015", "0000000000000001"}}}});
  CHECK(a.fate == live::WriteFate::kQueued);
  CHECK(a.reason.empty());
  CHECK(Get(live::StatsRead(kOwn, 0x0F), "p20000018") == "00000000000026ac");
  CHECK(Get(live::StatsRead(kOwn, 0x0D), "p20000015") == "0000000000000001");
  CHECK(WaitUntil([&] { return WritesSeen(fake).size() == 1; }, 3000));
  const std::vector<wire::StatsWrite> seen = WritesSeen(fake);
  CHECK(seen.size() == 1);
  if (seen.size() == 1) {
    CHECK(seen[0].xuid == kOwn);
    CHECK(seen[0].views.size() == 2);
    CHECK(PropOf(seen[0], 0x0F, 0x2018) == nullptr);  // Task 7: 0x2018 stripped from STATS_WRITE on 0x0E/0x0F
    const wire::Prop* w05 = PropOf(seen[0], 0x0F, 0x0005);
    CHECK(w05 && w05->op == 0 && w05->type == 1);
    const wire::Prop* bp = PropOf(seen[0], 0x0D, 0x2015);  // 0x0D 0x20000015 sum (rp_stats.h:235)
    CHECK(bp && bp->op == 1);
  }
  CHECK(WaitUntil([&] { return SizeOf(live::UnsentFile(ud)) == 0; }, 3000));
  CHECK(live::StatsCount().queued == 1);
  CHECK(log.Count("stats: write queued") == 1);
  CHECK(!log.Holds("stored"));  // R127: no line says stored

  // a second sum: a new write_id, the row summed in memory
  CHECK(live::StatsWrite(kOwn, {{0x0D, {{"p20000015", "0000000000000001"}}}}).fate == live::WriteFate::kQueued);
  CHECK(Get(live::StatsRead(kOwn, 0x0D), "p20000015") == "0000000000000002");
  CHECK(WaitUntil([&] { return WritesSeen(fake).size() == 2; }, 3000));
  const std::vector<wire::StatsWrite> two = WritesSeen(fake);
  CHECK(two.size() == 2 && two[0].write_id != two[1].write_id);

  // settled item 6: another xuid is a stop (debug) and dropped, counted and logged (release); nothing changes
  g_stops = 0;
  rs::detail::SetStopHookForTest([](const std::string&) { ++g_stops; });
  const live::WriteOutcome o = live::StatsWrite(kOther, {{0x0D, {{"p20000015", "0000000000000005"}}}});
  DefaultStops();
  CHECK(o.fate == live::WriteFate::kOtherXuid);
  CHECK(!o.reason.empty());
  CHECK(g_stops == 1);
  CHECK(live::StatsCount().other_xuid == 1);
  CHECK(log.Holds("stats: write dropped: it names another player (xuid 0009000000010204)"));
  CHECK(Get(live::StatsRead(kOwn, 0x0D), "p20000015") == "0000000000000002");
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  CHECK(WritesSeen(fake).size() == 2);
  live::ResetForTest();
}

// Plan Step 1 "Resend": the fake applies a write and the connection dies before its ACK leaves; after the reconnect the
// same write_id arrives again, the fake answers 1 and the file is then empty. Wrong versions: a new write_id on the
// resend (the server would apply it twice), the record dropped at the loss, the record kept after ACK 1.
void ResendAfterLoss(const fs::path& root) {
  const fs::path ud = root / "resend";
  FakeServer fake(Opts());
  GoLikeStats go;
  go.close_first = true;
  fake.set_handler(go.Handler());
  CHECK(fake.Start());
  Lines log;
  live::SetReconnectForTest(std::array<uint32_t, 4>{100, 100, 100, 100});
  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink()).start ==
        live::Start::kOnline);
  CHECK(live::StatsWrite(kOwn, {{0x0D, {{"p20000012", "0000000000000001"}}}}).fate == live::WriteFate::kQueued);
  CHECK(WaitUntil([&] { return WritesSeen(fake).size() >= 2; }, 5000));
  const std::vector<Received> got = fake.received_of(wire::kTypeStatsWrite);
  CHECK(got.size() == 2);
  if (got.size() == 2) {
    CHECK(got[0].conn == 1 && got[1].conn == 2);
    CHECK(got[0].body == got[1].body);  // the same write_id and the same props
  }
  CHECK(WaitUntil([&] { return SizeOf(live::UnsentFile(ud)) == 0; }, 3000));
  const Client* c = live::ProcessClient();
  // the client empties the file first and counts the ACK after it (Client::StatsAck): wait for the count
  CHECK(c && WaitUntil([&] { return c->counters().stats_acked == 1; }, 3000));
  CHECK(c && c->counters().stats_resent == 1);
  live::ResetForTest();
  live::SetReconnectForTest(std::nullopt);
}

// Design 7.7 "retries until acked, across restarts": a previous run's record goes first at the first sign-in, before the
// game's own new write. Wrong versions: Load after Start (the record would be missed or raced), the new write first.
void PreviousRunFirst(const fs::path& root) {
  const fs::path ud = root / "previous";
  wire::StatsWrite old;
  old.write_id.fill(0x5A);
  old.xuid = kOwn;
  wire::View v;
  v.view_id = 0x0D;
  wire::Prop p;
  p.prop_id = 0x2012;
  p.op = 1;
  p.type = 2;
  p.raw[0] = 1;
  v.props.push_back(p);
  old.views.push_back(v);
  const Bytes old_body = wire::Encode(old);
  {
    std::error_code ec;
    fs::create_directories(ud / "online", ec);
    Unsent u(live::UnsentFile(ud));
    u.Load();
    CHECK(u.Append(old_body));
  }
  FakeServer fake(Opts());
  GoLikeStats go;
  fake.set_handler(go.Handler());
  CHECK(fake.Start());
  Lines log;
  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink()).start ==
        live::Start::kOnline);
  CHECK(live::StatsWrite(kOwn, {{0x0D, {{"p20000012", "0000000000000001"}}}}).fate == live::WriteFate::kQueued);
  CHECK(WaitUntil([&] { return WritesSeen(fake).size() >= 2; }, 3000));
  const std::vector<Received> got = fake.received_of(wire::kTypeStatsWrite);
  CHECK(got.size() == 2);
  if (got.size() == 2) {
    CHECK(got[0].body == old_body);
    CHECK(got[1].body != old_body);
  }
  CHECK(WaitUntil([&] { return SizeOf(live::UnsentFile(ud)) == 0; }, 3000));
  CHECK(log.Holds("stats: 1 unsent write(s) from an earlier run"));
  // fix round 1 (F1): the earlier run's record counts as a pending write of 0x0D from the start, and both ACKs end theirs
  CHECK(WaitUntil([] { return live::BoardsCacheCount().writes_acked == 2; }, 3000));
  CHECK(live::BoardsCacheCount().writes_queued == 2 && live::BoardsPendingWrites(0x0D) == 0);
  live::ResetForTest();
}

// Design 7.4 + item 10(a): an offline start answers the start-up reads "no row"; its writes are applied to the rows
// only, never queued; a previous run's records stay in the file for a later online start. Wrong versions: an offline
// write queued (it would be sent at the next start with the offline rows' sums), the file emptied.
void OfflineStart(const fs::path& root) {
  const fs::path ud = root / "offline";
  Bytes old_body;
  {
    wire::StatsWrite old;
    old.write_id.fill(0x6B);
    old.xuid = kOwn;
    old_body = wire::Encode(old);
    std::error_code ec;
    fs::create_directories(ud / "online", ec);
    Unsent u(live::UnsentFile(ud));
    u.Load();
    CHECK(u.Append(old_body));
  }
  const Bytes before = ReadAll(live::UnsentFile(ud));
  Lines log;
  const live::StartReport rep = live::AtPostSetup(Parsed({{"DOA4_RP", "online"}}), ud, log.Sink());  // no host
  CHECK(rep.start == live::Start::kOffline);
  const uint64_t own = live::Xuid();
  CHECK(!live::StatsRead(own, 0x0F).has_value());
  CHECK(!live::StatsRead(own, 0x0D).has_value());
  const live::WriteOutcome w = live::StatsWrite(own, {{0x0D, {{"p20000012", "0000000000000001"}}}});
  CHECK(w.fate == live::WriteFate::kOfflineStart);
  CHECK(w.reason == "offline start");
  CHECK(Get(live::StatsRead(own, 0x0D), "p20000012") == "0000000000000001");
  CHECK(live::StatsCount().offline_not_sent == 1);
  CHECK(live::StatsCount().queued == 0);
  CHECK(log.Holds("stats: write not sent (offline start)"));
  CHECK(ReadAll(live::UnsentFile(ud)) == before);
  live::ResetForTest();
  CHECK(ReadAll(live::UnsentFile(ud)) == before);
}

// Item 10(a): QueueStatsWrite false (the client thread ended: REPLACED) -> applied, counted, "not kept (client ended)".
void ClientEnded(const fs::path& root) {
  const fs::path ud = root / "ended";
  FakeServer fake(Opts());
  CHECK(fake.Start());
  Lines log;
  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink()).start ==
        live::Start::kOnline);
  fake.Replace();
  const Client* c = live::ProcessClient();
  CHECK(c != nullptr);
  CHECK(WaitUntil([&] { return c && !c->ThreadRunning(); }, 3000));
  const live::WriteOutcome w = live::StatsWrite(kOwn, {{0x0D, {{"p20000012", "0000000000000003"}}}});
  CHECK(w.fate == live::WriteFate::kClientEnded);
  CHECK(w.reason == "client ended");
  CHECK(Get(live::StatsRead(kOwn, 0x0D), "p20000012") == "0000000000000003");
  CHECK(live::StatsCount().client_ended == 1);
  CHECK(log.Holds("stats: write not kept (client ended)"));
  CHECK(fake.count_type(wire::kTypeStatsWrite) == 0);
  // fix round 1 (F1, test 3): the refused hand-over leaves no write pending (queued, then ended at once)
  CHECK(live::BoardsPendingWrites(0x0D) == 0);
  CHECK(live::BoardsCacheCount().writes_queued == 1 && live::BoardsCacheCount().writes_acked == 1);
  live::ResetForTest();
}

// Task 16b (items 3-6, R147-R149, design 7.3 / section 9): the create answers from the cache only (the own row and a
// want when missing or stale), OnFrame fetches (at most 2 in flight, every ticket Taken, ACK 7 / another type dropped
// and not resent), the sign-in prefetch (the 21 board views since M1 B3, own, mode 1, rows 10) at the first sign-in and at a
// re-sign-in, an own write making its view's pages stale, a fresh page of no row answered as the own row and not
// fetched again. Wrong versions are named at each step.
void BoardsOnline(const fs::path& root) {
  const fs::path ud = root / "boards";
  FakeServer fake(Opts());
  GoLikeBoards go;
  fake.set_handler(go.Handler());
  CHECK(fake.Start());
  Lines log;
  g_now = 1000;
  live::SetClockForTest([] { return g_now; });
  live::SetReconnectForTest(std::array<uint32_t, 4>{50, 50, 50, 50});
  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink()).start ==
        live::Start::kOnline);
  const std::string head0F = "boards: create view 0x0000000F type 0 rows 10 -> ";

  // 1. a create before any frame: the own row (missing) and a want; NOTHING sent from the create (design 7.3)
  CHECK(!live::BoardFor(0, kOwn, 10, Spec(0x0F)).has_value());
  CHECK(log.Count(head0F + "own row (missing)") == 1);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  CHECK(fake.count_type(wire::kTypeBoardRead) == 0);

  // 2. the first frame: the sign-in prefetch of the 21 board views (M1 B3, R314, G5; kBoardViewsLit, the brief's
  // literals); the create's key (the same as 0x0F's prefetch) is not wanted twice; 21 reads in want order: the create's
  // 0x0F first, then the list's order without 0x0F. Wrong: no prefetch, the prefetch of other views/modes/rows, the old
  // two views only, the create's want sent twice
  CHECK(live::kPrefetchViews == kBoardViewsLit);
  CHECK(Frames([&] { return go.Reads().size() >= 29; }, 3000));
  std::vector<wire::BoardRead> reads = go.Reads();
  CHECK(reads.size() == 29);
  if (reads.size() == 29) {
    CHECK(ReadIs(reads[0], 0x0F, 0x2018, 1, 0, kOwn, 10));
    size_t i = 1;
    for (const uint32_t v : kBoardViewsLit) {
      if (v == 0x0F) continue;
      // the rating prop by RatingPropOf (pinned by rpo_stats_host_test.cpp AskMap); 0x04's as a literal
      CHECK(ReadIs(reads[i], v, doa4::rpo::stats::RatingPropOf(v).value_or(0), 1, 0, kOwn, 10));
      ++i;
    }
    CHECK(ReadIs(reads[4], 0x04, 0x2007, 1, 0, kOwn, 10));
  }
  CHECK(live::BoardCount().prefetches == 1);
  CHECK(live::BoardsCacheCount().wants_refused == 1);  // the prefetch's 0x0F: wanted already

  // 3. the replies are Put (the boards the fake holds empty are pages of no row); the next create gets the page
  // (names sanitised: "ab-c" -> "abc"; "me" stays "me")
  CHECK(Frames([&] { return live::BoardCount().pages == 29; }, 3000));
  std::optional<wire::BoardPage> page = live::BoardFor(0, kOwn, 10, Spec(0x0F));
  CHECK(page && page->total == 3 && page->rows.size() == 3);
  if (page && page->rows.size() == 3) {
    CHECK(page->rows[0].name == "abc" && page->rows[0].xuid == kOther && page->rows[0].rank == 1);
    CHECK(page->rows[1].name == "me" && page->rows[1].xuid == kOwn && page->rows[1].rank == 2);
  }
  CHECK(log.Count(head0F + "page (3 rows, total 3)") == 1);
  CHECK(live::BoardCount().sent == 29);

  // 4. freshness (D17): fresh at +59,999, stale at +60,000: the own row, one more read at the next frame, then the page.
  // Wrong: a timer refetch, a stale page answered
  g_now = 1000 + 59999;
  CHECK(live::BoardFor(0, kOwn, 10, Spec(0x0F)).has_value());
  g_now = 1000 + 60000;
  CHECK(!live::BoardFor(0, kOwn, 10, Spec(0x0F)).has_value());
  CHECK(log.Count(head0F + "own row (stale)") == 1);
  CHECK(Frames([&] { return go.Reads().size() >= 30; }, 3000));
  CHECK(Frames([&] { return live::BoardCount().pages == 30; }, 3000));
  reads = go.Reads();
  CHECK(reads.size() == 30 && ReadIs(reads[29], 0x0F, 0x2018, 1, 0, kOwn, 10));
  CHECK(live::BoardFor(0, kOwn, 10, Spec(0x0F)).has_value());

  // 5. a by-rank create (type 1, pivot 1; the WORLD RANKING form on a player board): mode 0 from rank 1, xuid 0
  const auto spec04 = std::vector<doa4::rp::stats::View>{doa4::rp::stats::View{0x04, {1, 2, 3}}};
  CHECK(!live::BoardFor(1, 1, 10, spec04).has_value());
  CHECK(Frames([&] { return live::BoardCount().pages == 31; }, 3000));
  reads = go.Reads();
  CHECK(reads.size() == 31 && ReadIs(reads[30], 0x04, 0x2007, 0, 1, 0, 10));
  page = live::BoardFor(1, 1, 10, spec04);
  CHECK(page && page->rows.size() == 1 && page->rows[0].xuid == kOwn && page->rows[0].rank == 1);

  // 6. an own write naming 0x0F makes 0x0F's pages stale (R149); 0x04's stay fresh. Wrong: no mark, every view marked
  CHECK(live::StatsWrite(kOwn, {{0x0F, {{"p00000005", "00000003"}}}}).fate == live::WriteFate::kQueued);
  CHECK(!live::BoardFor(0, kOwn, 10, Spec(0x0F)).has_value());
  CHECK(log.Count(head0F + "own row (stale)") == 2);
  CHECK(live::BoardFor(1, 1, 10, spec04).has_value());
  // fix round 1 (F1): the refetch counts only once the write's ACK is in (no frame runs until then, so the want goes
  // out after it); a page fetched before the ACK would be stored stale (BoardsOwnWriteOrder)
  CHECK(WaitUntil([] { return live::BoardsPendingWrites(0x0F) == 0; }, 3000));
  CHECK(Frames([&] { return live::BoardCount().pages == 32; }, 3000));
  CHECK(live::BoardFor(0, kOwn, 10, Spec(0x0F)).has_value());

  // 7. no fetch, each with its reason (R147): by rating, specs not 1, no rating column
  const size_t before = go.Reads().size();
  CHECK(!live::BoardFor(3, kOwn, 10, Spec(0x0F)).has_value());
  CHECK(log.Holds("boards: create view 0x0000000F type 3 rows 10 -> own row (by rating)"));
  CHECK(!live::BoardFor(1, 1, 10, {doa4::rp::stats::View{0x0F, {1}}, doa4::rp::stats::View{0x04, {1}}}).has_value());
  CHECK(log.Holds("boards: create view 0x0000000F type 1 rows 10 -> own row (specs not 1)"));
  CHECK(!live::BoardFor(1, 1, 10, Spec(0x23)).has_value());
  CHECK(log.Holds("boards: create view 0x00000023 type 1 rows 10 -> own row (no rating column)"));
  CHECK(!live::BoardFor(1, 1, 10, {}).has_value());
  CHECK(log.Holds("boards: create view 0x00000000 type 1 rows 10 -> own row (specs not 1)"));
  Frames([] { return false; }, 150);
  CHECK(go.Reads().size() == before);

  // 8. a fresh page of no row (view 0x0E: the fake's board is empty) is the own row (missing), not fetched again until
  // stale (R156). Wrong: 0 rows answered, a refetch every create
  const auto spec0E = Spec(0x0E);
  CHECK(!live::BoardFor(0, kOwn, 10, spec0E).has_value());
  CHECK(Frames([&] { return live::BoardCount().pages == 33; }, 3000));
  CHECK(!live::BoardFor(0, kOwn, 10, spec0E).has_value());
  CHECK(log.Count("boards: create view 0x0000000E type 0 rows 10 -> own row (missing)") == 2);
  Frames([] { return false; }, 150);
  CHECK(go.Reads().size() == before + 1);

  // 9. ACK 7: the want dropped (counted, one line), not resent by itself; the next create wants it again (CARRY)
  {
    std::lock_guard<std::mutex> l(go.mu);
    go.ack7_next = true;
  }
  const uint32_t dropped0 = live::BoardCount().dropped;
  CHECK(!live::BoardFor(0, kOther, 10, Spec(0x0F)).has_value());
  CHECK(Frames([&] { return live::BoardCount().dropped == dropped0 + 1; }, 3000));
  CHECK(log.Count("boards: fetch of view 0x0000000F dropped (ack 7)") == 1);
  Frames([] { return false; }, 150);
  CHECK(go.Reads().size() == before + 2);  // not resent
  CHECK(!live::BoardFor(0, kOther, 10, Spec(0x0F)).has_value());
  CHECK(Frames([&] { return live::BoardCount().pages == 34; }, 3000));
  page = live::BoardFor(0, kOther, 10, Spec(0x0F));
  CHECK(page && page->rows.size() == 3);

  // 10. a reply of another type: dropped (STATS, type 32: rpo_wire.h:73)
  {
    std::lock_guard<std::mutex> l(go.mu);
    go.stats_next = true;
  }
  CHECK(!live::BoardFor(0, kThird, 10, Spec(0x0F)).has_value());
  CHECK(Frames([&] { return live::BoardCount().dropped == dropped0 + 2; }, 3000));
  CHECK(log.Count("boards: fetch of view 0x0000000F dropped (type 32)") == 1);

  // 11. at most 2 in flight: three wants, replies delayed 600 ms; 2 reads while they are held, the third after.
  // Wrong: 3 (or 1) at once
  {
    std::lock_guard<std::mutex> l(go.mu);
    go.delay_ms = 600;
  }
  const size_t r11 = go.Reads().size();
  const uint32_t pages11 = live::BoardCount().pages;
  for (uint64_t start : {2ull, 3ull, 4ull}) CHECK(!live::BoardFor(1, start, 10, Spec(0x0F)).has_value());
  CHECK(Frames([&] { return go.Reads().size() >= r11 + 2; }, 3000));
  Frames([] { return false; }, 250);
  CHECK(go.Reads().size() == r11 + 2);
  CHECK(Frames([&] { return live::BoardCount().pages == pages11 + 3; }, 4000));
  CHECK(go.Reads().size() == r11 + 3);
  {
    std::lock_guard<std::mutex> l(go.mu);
    go.delay_ms = 0;
  }

  // 12. a re-sign-in (the connection closed; the client signs in again): the prefetch again, on the new connection
  const uint32_t pre = live::BoardCount().prefetches;
  fake.CloseConn();
  CHECK(Frames([&] { return live::BoardCount().prefetches == pre + 1; }, 4000));
  CHECK(Frames([&] {
    size_t n = 0;
    for (const Received& r : fake.received_of(wire::kTypeBoardRead)) n += r.conn == 2;
    return n >= 29;
  }, 3000));
  size_t on2 = 0;
  for (const Received& r : fake.received_of(wire::kTypeBoardRead)) {
    if (r.conn != 2) continue;
    const std::optional<wire::BoardRead> q = wire::DecodeBoardRead(r.body);
    CHECK(q && q->mode == 1 && q->xuid == kOwn && q->rows == 10 &&
          std::find(kBoardViewsLit.begin(), kBoardViewsLit.end(), q->view_id) != kBoardViewsLit.end());
    ++on2;
  }
  CHECK(on2 == 29);
  live::ResetForTest();
  live::SetClockForTest({});
  live::SetReconnectForTest(std::nullopt);
  CHECK(live::BoardCount().pages == 0 && live::BoardsCacheCount().puts == 0);  // the reset clears the boards
}

// Fix round 1, F1 (R158): the Survival end's order. An own write of view 0x0F, then the board create; the fake answers
// the board read at once and the STATS_WRITE's ACK only 700 ms later (Go applies the write when it ACKs it; the read
// can overtake it on the wire). The page answered before the ACK is never served; after the ACK, a fetch sent then is.
// Wrong versions: Put clears the write's mark (the 04df364 code: the pre-write page served fresh for 60 s), the
// outbox's ACK not seen (pages of 0x0F never fresh again).
void BoardsOwnWriteOrder(const fs::path& root) {
  const fs::path ud = root / "boards_order";
  FakeServer fake(Opts());
  GoLikeBoards go;
  const FakeServer::Handler boards = go.Handler();
  fake.set_handler([&boards](const Received& r) -> std::vector<Reply> {
    if (r.type == wire::kTypeStatsWrite) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 0}), 700}};
    return boards(r);
  });
  CHECK(fake.Start());
  Lines log;
  g_now = 5000;
  live::SetClockForTest([] { return g_now; });
  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink()).start ==
        live::Start::kOnline);
  CHECK(Frames([&] { return live::BoardCount().pages == 29; }, 3000));  // the prefetch
  CHECK(live::BoardFor(0, kOwn, 10, Spec(0x0F)).has_value());
  // a fetch IN FLIGHT when the write is handed over (the page around kOther: sent by one frame, Put by a later one)
  CHECK(!live::BoardFor(0, kOther, 10, Spec(0x0F)).has_value());
  const size_t sent0 = go.Reads().size();
  live::OnFrame(g_now);
  CHECK(WaitUntil([&] { return go.Reads().size() == sent0 + 1; }, 2000));
  // the write, then the own create at once: the own row (stale), one pending write
  CHECK(live::StatsWrite(kOwn, {{0x0F, {{"p00000005", "00000003"}}}}).fate == live::WriteFate::kQueued);
  CHECK(live::BoardsPendingWrites(0x0F) == 1);
  CHECK(!live::BoardFor(0, kOwn, 10, Spec(0x0F)).has_value());
  // the in-flight read is answered before the ACK (700 ms): Put, but stored stale (F1's generation)
  CHECK(Frames([&] { return live::BoardCount().pages == 30; }, 3000));
  CHECK(live::BoardsPendingWrites(0x0F) == 1);  // the precondition: the page arrived before the ACK
  CHECK(live::BoardsCacheCount().stale_puts == 1);
  CHECK(!live::BoardFor(0, kOther, 10, Spec(0x0F)).has_value());
  // fix round 2 (D1, R164): the own key's want is HELD while the write is pending: no BOARD_READ for 300 ms of frames
  Frames([] { return false; }, 300);
  CHECK(live::BoardsPendingWrites(0x0F) == 1);  // the precondition: still before the ACK
  CHECK(go.Reads().size() == sent0 + 1);
  CHECK(!live::BoardFor(0, kOwn, 10, Spec(0x0F)).has_value());
  // three stale creates of view 0x0F so far: kOwn after the write, kOther after its stale Put, kOwn now
  CHECK(log.Count("boards: create view 0x0000000F type 0 rows 10 -> own row (stale)") == 3);
  // the ACK reaches the outbox: nothing pending; the next frames send the held keys, and their pages are fresh
  CHECK(WaitUntil([] { return live::BoardsPendingWrites(0x0F) == 0; }, 3000));
  CHECK(live::BoardsCacheCount().writes_acked == 1);
  CHECK(Frames([&] { return live::BoardCount().pages == 32; }, 3000));
  CHECK(go.Reads().size() == sent0 + 3);
  CHECK(live::BoardFor(0, kOwn, 10, Spec(0x0F)).has_value());
  CHECK(live::BoardFor(0, kOther, 10, Spec(0x0F)).has_value());
  live::ResetForTest();
  live::SetClockForTest({});
}

// Fix round 2 (D1, R164): the Survival end's timing. The game asks the Survival board twice after a run, 13 frames apart
// (rp13b_sv1 f=4295, f=4308; recon Q2c). With the STATS_WRITE's ACK and the page each answered at once, the first create
// answers the own row and the second gets the real page. Wrong versions: the want sent before the ACK (its page is then
// stored stale and nothing asks again before the second create: the 5f93c68 code), a held want never released.
void BoardsSurvivalTiming(const fs::path& root) {
  const fs::path ud = root / "boards_survival";
  FakeServer fake(Opts());
  GoLikeBoards go;
  fake.set_handler(go.Handler());  // STATS_WRITE: the default ACK 0, at once
  CHECK(fake.Start());
  Lines log;
  g_now = 9000;
  live::SetClockForTest([] { return g_now; });
  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink()).start ==
        live::Start::kOnline);
  CHECK(Frames([&] { return live::BoardCount().pages == 29; }, 3000));  // the prefetch (the 29 board views)
  // the run's end: the write of view 0x04 (its rating p20000007), the first create at once
  CHECK(live::StatsWrite(kOwn, {{0x04, {{"p20000007", "0000000000000064"}}}}).fate == live::WriteFate::kQueued);
  CHECK(!live::BoardFor(0, kOwn, 10, Spec(0x04)).has_value());
  CHECK(log.Holds("boards: create view 0x00000004 type 0 rows 10 -> own row (stale)"));
  // 13 game frames (16 ms each), then the second create: the real page
  for (int i = 0; i < 13; ++i) {
    g_now += 16;
    live::OnFrame(g_now);
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
  }
  const std::optional<wire::BoardPage> page = live::BoardFor(0, kOwn, 10, Spec(0x04));
  CHECK(page && page->rows.size() == 1 && page->rows[0].xuid == kOwn);
  live::ResetForTest();
  live::SetClockForTest({});
}

// Fix round 2 (N1, N2; R163): every record in the outbox is pending exactly once, from the moment it is in the outbox
// until its ACK or its removal without one. Helpers: an earlier run's file of `n` records of `view`.
Bytes OldWrite(uint32_t view, uint16_t prop_id, uint32_t i) {
  wire::StatsWrite old;
  old.write_id.fill(0x5B);
  old.write_id[0] = uint8_t(i), old.write_id[1] = uint8_t(i >> 8), old.write_id[2] = uint8_t(view);
  old.xuid = kOwn;
  wire::View v;
  v.view_id = view;
  wire::Prop p;
  p.prop_id = prop_id;
  p.op = 1;
  p.type = 2;
  p.raw[0] = 1;
  v.props.push_back(p);
  old.views.push_back(v);
  return wire::Encode(old);
}
void FileOf(const fs::path& ud, uint32_t view, uint16_t prop_id, uint32_t n) {
  std::error_code ec;
  fs::create_directories(ud / "online", ec);
  Unsent u(live::UnsentFile(ud));
  u.Load();
  uint32_t kept = 0;
  for (uint32_t i = 0; i < n; ++i) kept += u.Append(OldWrite(view, prop_id, i)) ? 1 : 0;
  CHECK(kept == n && u.All().size() == n);
}
// No share at all: Load (and every Adopt while held) cannot read the file (R134's case).
HANDLE HoldFile(const fs::path& f) {
  return CreateFileW(f.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
}

// N1, the re-reviewer's P1 (np_runs/ro/t16b/rereview1 p1b.log): an earlier run's record of view 0x0F that Load could
// not read is adopted at this run's first Append and sent FIRST; its ACK must not end this run's pending write W of
// 0x0F (W's ACK 1500 ms late). Wrong versions: WriteAcked for a record never counted (the 5f93c68 code: "pending 0
// acked 1" and the page served fresh before W's ACK), the adopted record not counted.
void BoardsAdoptedRecord(const fs::path& root) {
  const fs::path ud = root / "adopt";
  FileOf(ud, 0x0F, 0x2018, 1);
  const Bytes old_body = OldWrite(0x0F, 0x2018, 0);
  FakeServer fake(Opts());
  GoLikeBoards go;
  const FakeServer::Handler boards = go.Handler();
  fake.set_handler([&boards, old_body](const Received& r) -> std::vector<Reply> {
    if (r.type == wire::kTypeStatsWrite)
      return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 0}), r.body == old_body ? 0u : 1500u}};
    return boards(r);
  });
  CHECK(fake.Start());
  Lines log;
  g_now = 5000;
  live::SetClockForTest([] { return g_now; });
  HANDLE h = HoldFile(live::UnsentFile(ud));
  CHECK(h != INVALID_HANDLE_VALUE);
  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink()).start ==
        live::Start::kOnline);
  CHECK(log.Holds("stats: 0 unsent write(s) from an earlier run"));  // the precondition: Load could not read it
  if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  CHECK(Frames([&] { return live::BoardCount().pages == 29; }, 3000));  // the prefetch
  CHECK(live::StatsWrite(kOwn, {{0x0F, {{"p00000005", "00000003"}}}}).fate == live::WriteFate::kQueued);
  // the old record is adopted at W's Append (counted), sent first and acked at once: W stays pending
  CHECK(WaitUntil([&] { return live::BoardsCacheCount().writes_acked >= 1; }, 3000));
  const std::vector<Received> got = fake.received_of(wire::kTypeStatsWrite);
  CHECK(!got.empty() && got[0].body == old_body);  // the precondition: the adopted record went first
  CHECK(live::BoardsPendingWrites(0x0F) == 1);
  CHECK(live::BoardsCacheCount().writes_queued == 2);  // W at its hand-over, the old record at its adoption
  bool served = false;
  Frames([&] {
    served = served || live::BoardFor(0, kOwn, 10, Spec(0x0F)).has_value();
    return live::BoardsCacheCount().writes_acked >= 2;  // until W's ACK
  }, 3000);
  CHECK(!served);  // F1's property: no page of 0x0F served fresh before W's ACK
  CHECK(WaitUntil([] { return live::BoardsPendingWrites(0x0F) == 0; }, 3000));
  CHECK(Frames([&] { return live::BoardFor(0, kOwn, 10, Spec(0x0F)).has_value(); }, 3000));  // after it: fresh
  live::ResetForTest();
  live::SetClockForTest({});
}

// N2: a body that does not land (the outbox full: 256 records of an earlier run, which the fake never ACKs) ends its
// pending write when its Append is refused. Wrong version: pending for the rest of the run (the 5f93c68 code).
void BoardsOutboxFull(const fs::path& root) {
  const fs::path ud = root / "full";
  FileOf(ud, 0x0D, 0x2012, 256);
  FakeServer fake(Opts());
  GoLikeBoards go;
  const FakeServer::Handler boards = go.Handler();
  fake.set_handler([&boards](const Received& r) -> std::vector<Reply> {
    if (r.type == wire::kTypeStatsWrite) return {};  // never answered: the file stays full
    return boards(r);
  });
  CHECK(fake.Start());
  Lines log;
  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink()).start ==
        live::Start::kOnline);
  CHECK(live::BoardsPendingWrites(0x0D) == 256);
  CHECK(live::StatsWrite(kOwn, {{0x0F, {{"p00000005", "00000003"}}}}).fate == live::WriteFate::kQueued);
  const Client* c = live::ProcessClient();
  CHECK(c && WaitUntil([&] { return c->counters().stats_full == 1; }, 3000));  // the precondition: refused, full
  CHECK(WaitUntil([] { return live::BoardsPendingWrites(0x0F) == 0; }, 1000));
  CHECK(live::BoardsPendingWrites(0x0D) == 256);
  live::ResetForTest();
}

// N1/N2: an adoption that drops this run's newest when full. The earlier file (256 records of 0x0D) cannot be read at
// the start nor at W's filing (held), so W (0x0F) is kept in memory; once the file can be read, the next write W2
// (0x04) adopts it: 256 old records first, W dropped (full), W2 refused (full). Pending after: 0x0D 256 (adopted),
// 0x0F 0, 0x04 0. Wrong versions: adopted records not counted (0x0D 0), W's drop or W2's refusal never ending theirs.
void BoardsAdoptionDrops(const fs::path& root) {
  const fs::path ud = root / "adopt_full";
  FileOf(ud, 0x0D, 0x2012, 256);
  FakeServer fake(Opts());
  GoLikeBoards go;
  const FakeServer::Handler boards = go.Handler();
  fake.set_handler([&boards](const Received& r) -> std::vector<Reply> {
    if (r.type == wire::kTypeStatsWrite) return {};
    return boards(r);
  });
  CHECK(fake.Start());
  Lines log;
  HANDLE h = HoldFile(live::UnsentFile(ud));
  CHECK(h != INVALID_HANDLE_VALUE);
  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink()).start ==
        live::Start::kOnline);
  CHECK(live::StatsWrite(kOwn, {{0x0F, {{"p00000005", "00000003"}}}}).fate == live::WriteFate::kQueued);
  // W filed while the file is held (kept in memory only) and sent: the precondition
  CHECK(WaitUntil([&] { return fake.count_type(wire::kTypeStatsWrite) >= 1; }, 3000));
  CHECK(live::BoardsPendingWrites(0x0F) == 1);
  if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  CHECK(live::StatsWrite(kOwn, {{0x04, {{"p20000007", "0000000000000064"}}}}).fate == live::WriteFate::kQueued);
  const Client* c = live::ProcessClient();
  CHECK(c && WaitUntil([&] { return c->counters().stats_full >= 1; }, 3000));
  CHECK(WaitUntil([] { return live::BoardsPendingWrites(0x04) == 0 && live::BoardsPendingWrites(0x0F) == 0; }, 1000));
  CHECK(live::BoardsPendingWrites(0x0D) == 256);
  CHECK(log.Holds("of this run's newest writes are not kept and never sent"));
  live::ResetForTest();
}

// Task 16b: an offline start: the own row (offline), nothing wanted.
void BoardsOffline(const fs::path& root) {
  Lines log;
  CHECK(live::AtPostSetup(Parsed({{"DOA4_RP", "online"}}), root / "boards_off", log.Sink()).start ==
        live::Start::kOffline);
  CHECK(!live::BoardFor(0, live::Xuid(), 10, Spec(0x0F)).has_value());
  CHECK(log.Holds("boards: create view 0x0000000F type 0 rows 10 -> own row (offline)"));
  live::OnFrame(1000);
  CHECK(live::BoardCount().sent == 0 && live::BoardCount().prefetches == 0);
  live::ResetForTest();
}

// ---- M1 B3 Task 3: what the board holds read (BoardWait, BoardWantFirst, BoardNow) and the test switch (R328) ----
// Behaviour 6 (the 21 kPrefetchViews keys wanted at a sign-in, at the back): pinned by BoardsOnline step 2 above (21
// reads in want order, the create's earlier 0x0F want first, then kBoardViewsLit's order), so no duplicate here.

rs::BoardKey KeyOf(uint32_t type, uint64_t pivot, uint32_t view) {
  const std::optional<rs::BoardKey> k = rs::AskFor(type, pivot, 10, Spec(view)).key;
  CHECK(k.has_value());
  return k.value_or(rs::BoardKey{});
}

// An online start against GoLikeBoards at g_now = now, its sign-in prefetch's 21 pages Put.
bool StartBoards(const fs::path& ud, FakeServer& fake, GoLikeBoards& go, Lines& log, uint32_t now) {
  fake.set_handler(go.Handler());
  if (!fake.Start()) return false;
  g_now = now;
  live::SetClockForTest([] { return g_now; });
  if (live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink()).start !=
      live::Start::kOnline) {
    return false;
  }
  return Frames([] { return live::BoardCount().pages == 29; }, 3000);
}
void EndBoards() {
  live::ResetForTest();
  live::SetClockForTest({});
}

// A fresh page with no row is kept AS IS in BoardState.fresh (rows empty, total as the server sent it), unlike BoardFor,
// which answers it as the own row (missing). The page: around a player not on 0x0F's board (3 players). Wrong: BoardWait
// dropping an empty page as BoardFor does (fresh empty: Decide would then wait for nothing until "max wait").
void BoardWaitKeepsEmpty(const fs::path& root) {
  FakeServer fake(Opts());
  GoLikeBoards go;
  Lines log;
  CHECK(StartBoards(root / "bw_empty", fake, go, log, 20000));
  const uint64_t stranger = kOwn + 100;
  const rs::BoardKey key = KeyOf(0, stranger, 0x0F);
  CHECK(key.mode == rs::kModeAround && key.xuid == stranger);  // the precondition: an around-me key
  CHECK(live::BoardWantFirst(key) == rs::WantResult::kQueued);
  const uint32_t pages = live::BoardCount().pages;
  CHECK(Frames([&] { return live::BoardCount().pages == pages + 1; }, 3000));
  const doa4::rpo::board_hold::BoardState s = live::BoardWait(key);
  CHECK(s.fresh.has_value());
  CHECK(s.fresh && s.fresh->rows.empty() && s.fresh->total == 3 && s.fresh->view_id == 0x0F);
  CHECK(s.fate == rs::FetchFate::kNone && s.client_up);
  CHECK(s.sent_ms.has_value() && s.sent_ms.value_or(0) == 20000);  // SentAt after its Done
  CHECK(!live::BoardFor(0, stranger, 10, Spec(0x0F)).has_value());  // the contrast: BoardFor drops it
  CHECK(log.Count("boards: create view 0x0000000F type 0 rows 10 -> own row (missing)") == 1);
  EndBoards();
}

// A dropped fetch (a fake ACK 7 to the board read) reads kFailed, its send time kept; a key never wanted reads kNone,
// no page, no send time. Wrong: the drop read as kNone (the hold would want again for ever), a missing key read as failed.
void BoardWaitDropIsFailed(const fs::path& root) {
  FakeServer fake(Opts());
  GoLikeBoards go;
  Lines log;
  CHECK(StartBoards(root / "bw_drop", fake, go, log, 30000));
  {
    std::lock_guard<std::mutex> l(go.mu);
    go.ack7_next = true;
  }
  const rs::BoardKey key = KeyOf(1, 2, 0x0F);
  const uint32_t dropped0 = live::BoardCount().dropped;
  CHECK(live::BoardWantFirst(key) == rs::WantResult::kQueued);
  CHECK(Frames([&] { return live::BoardCount().dropped == dropped0 + 1; }, 3000));
  CHECK(log.Count("boards: fetch of view 0x0000000F dropped (ack 7)") == 1);
  const doa4::rpo::board_hold::BoardState s = live::BoardWait(key);
  CHECK(s.fate == rs::FetchFate::kFailed);
  CHECK(!s.fresh.has_value() && s.sent_ms.has_value() && s.client_up);
  const doa4::rpo::board_hold::BoardState m = live::BoardWait(KeyOf(1, 7, 0x0F));
  CHECK(m.fate == rs::FetchFate::kNone);
  CHECK(!m.fresh.has_value() && !m.sent_ms.has_value() && m.client_up);
  EndBoards();
}

// BoardWait writes no rpo.log line and wants nothing; BoardNow is the rooms' clock (SetClockForTest). The before
// snapshot (#0946): the log's size, the reads the fake saw, the counters. Wrong: BoardWait calling Want (the key then
// reads kWanted and is sent), a line per call, BoardNow reading another clock.
void BoardWaitNoLog(const fs::path& root) {
  FakeServer fake(Opts());
  GoLikeBoards go;
  Lines log;
  CHECK(StartBoards(root / "bw_nolog", fake, go, log, 50000));
  CHECK(live::BoardNow() == 50000);
  g_now = 50007;
  CHECK(live::BoardNow() == 50007);
  const size_t lines0 = log.Size(), reads0 = go.Reads().size(), boards0 = log.Count("boards:");
  const live::BoardCounters b0 = live::BoardCount();
  const rs::BoardsCounters c0 = live::BoardsCacheCount();
  const rs::BoardKey missing = KeyOf(1, 5, 0x0F);
  const doa4::rpo::board_hold::BoardState first = live::BoardWait(missing);
  const doa4::rpo::board_hold::BoardState own = live::BoardWait(KeyOf(0, kOwn, 0x0F));  // the prefetched page
  CHECK(own.fresh && own.fresh->rows.size() == 3);  // the precondition: it reads the cache
  const doa4::rpo::board_hold::BoardState again = live::BoardWait(missing);
  CHECK(first.fate == rs::FetchFate::kNone && again.fate == rs::FetchFate::kNone);
  CHECK(log.Size() == lines0);
  Frames([] { return false; }, 200);
  CHECK(go.Reads().size() == reads0);
  const live::BoardCounters b1 = live::BoardCount();
  const rs::BoardsCounters c1 = live::BoardsCacheCount();
  CHECK(b1.sent == b0.sent && b1.pages == b0.pages && b1.dropped == b0.dropped);
  CHECK(c1.wants_refused == c0.wants_refused && c1.puts == c0.puts);
  CHECK(log.Count("boards:") == boards0);  // after the frames: other threads may log, boards lines are the step's
  EndBoards();
}

// M1 B3 fix 1 (R333, review F3): client_up is BoardFor's "a client" test (P().client) and nothing more. Read BEFORE any
// start and before any ResetForTest (#0850: the production initialiser's state, not the seam's): no client -> false,
// so a hold Decide reads then fails "no client". The online start's true is pinned by BoardWaitKeepsEmpty and the two
// tests after it. Wrong: client_up written as true (the review's surviving mutant). Not pinned: after the client's
// thread ends (ClientEnded's fake.Replace) P().client stays made (never destroyed in the game), so under this rule
// client_up stays true then; fix round 1's report raises that with the controller.
void BoardWaitClientUpBeforeStart() {
  const doa4::rpo::board_hold::BoardState s = live::BoardWait(KeyOf(0, kOwn, 0x0F));
  CHECK(!s.client_up);
  CHECK(!s.fresh.has_value() && s.fate == rs::FetchFate::kNone && !s.sent_ms.has_value());
}

// BoardWantFirst puts a key ahead of earlier wants: two creates want A and B at the back (before any frame), then
// WantFirst(C): the first frame sends C, then A. No line. A second WantFirst while C flies: kInFlight. Wrong: WantFirst
// as a plain Want (A first), a line per call.
void BoardWantFirstFront(const fs::path& root) {
  FakeServer fake(Opts());
  GoLikeBoards go;
  fake.set_handler(go.Handler());
  CHECK(fake.Start());
  Lines log;
  g_now = 60000;
  live::SetClockForTest([] { return g_now; });
  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), root / "bw_first", log.Sink()).start ==
        live::Start::kOnline);
  CHECK(!live::BoardFor(1, 2, 10, Spec(0x0F)).has_value());  // A, wanted at the back
  CHECK(!live::BoardFor(1, 3, 10, Spec(0x0F)).has_value());  // B
  const size_t lines0 = log.Size();
  const rs::BoardKey c = KeyOf(1, 4, 0x0F);
  CHECK(live::BoardWantFirst(c) == rs::WantResult::kQueued);
  CHECK(log.Size() == lines0);
  {
    std::lock_guard<std::mutex> l(go.mu);
    go.delay_ms = 800;  // C stays in flight while it is wanted first again
  }
  CHECK(Frames([&] { return go.Reads().size() >= 2; }, 3000));
  const std::vector<wire::BoardRead> reads = go.Reads();
  CHECK(reads.size() >= 2);
  if (reads.size() >= 2) {
    CHECK(ReadIs(reads[0], 0x0F, 0x2018, 0, 4, 0, 10));  // C
    CHECK(ReadIs(reads[1], 0x0F, 0x2018, 0, 2, 0, 10));  // A
  }
  CHECK(live::BoardWantFirst(c) == rs::WantResult::kInFlight);
  {
    std::lock_guard<std::mutex> l(go.mu);
    go.delay_ms = 0;
  }
  EndBoards();
}

// The test switch unset (no SetBoardTest since the reset): a page is Put at the step that takes it. Wrong: pages held.
void TestSwitchUnset(const fs::path& root) {
  FakeServer fake(Opts());
  GoLikeBoards go;
  Lines log;
  CHECK(StartBoards(root / "ts_unset", fake, go, log, 70000));
  const rs::BoardKey key = KeyOf(1, 2, 0x0F);
  const uint32_t pages0 = live::BoardCount().pages;
  CHECK(live::BoardWantFirst(key) == rs::WantResult::kQueued);
  CHECK(Frames([&] { return live::BoardCount().pages == pages0 + 1; }, 3000));  // g_now unchanged: Put at arrival
  CHECK(live::BoardWait(key).fresh.has_value());
  CHECK(live::BoardCount().test_delayed == 0);
  CHECK(log.Count("boards: test switch") == 0);
  EndBoards();
}

// delay:3000 (R328): the page that arrives at T is kept, not fresh at T + 2999, Put (fresh, Done) at the first step at
// or after T + 3000. The arrival is seen by test_delayed with g_now held at T. Wrong: `>` for `>=` (not fresh at
// T + 3000), the lower edge (fresh at T + 2999), Done at the arrival (kNone while the page is held).
void TestSwitchDelay(const fs::path& root) {
  FakeServer fake(Opts());
  GoLikeBoards go;
  Lines log;
  const uint32_t t = 80000;
  CHECK(StartBoards(root / "ts_delay", fake, go, log, t));
  live::SetBoardTest("delay:3000");
  CHECK(log.Count("boards: test switch delay 3000 ms") == 1);
  const rs::BoardKey key = KeyOf(1, 2, 0x0F);
  const uint32_t pages0 = live::BoardCount().pages;
  CHECK(live::BoardWantFirst(key) == rs::WantResult::kQueued);
  CHECK(Frames([] { return live::BoardCount().test_delayed == 1; }, 3000));
  CHECK(!live::BoardWait(key).fresh.has_value());
  CHECK(live::BoardWait(key).fate == rs::FetchFate::kInFlight);  // its Done moves with the Put
  CHECK(live::BoardCount().pages == pages0);
  g_now = t + 2999;
  live::OnFrame(g_now);
  CHECK(!live::BoardWait(key).fresh.has_value());
  CHECK(live::BoardCount().pages == pages0);
  g_now = t + 3000;
  live::OnFrame(g_now);
  const doa4::rpo::board_hold::BoardState s = live::BoardWait(key);
  CHECK(s.fresh.has_value() && s.fresh->rows.size() == 2);
  CHECK(s.fate == rs::FetchFate::kNone);
  CHECK(live::BoardCount().pages == pages0 + 1);
  EndBoards();
}

// fail (R328): each BOARD reply becomes a drop (Done(key, true): kFailed; the drop line with "test fail"); an ACK reply
// stays its own drop ("ack 7"). Wrong: fail applied to ACK replies only (the BOARD reply Put), or to nothing.
void TestSwitchFail(const fs::path& root) {
  FakeServer fake(Opts());
  GoLikeBoards go;
  Lines log;
  CHECK(StartBoards(root / "ts_fail", fake, go, log, 90000));
  live::SetBoardTest("fail");
  CHECK(log.Count("boards: test switch fail") == 1);
  const rs::BoardKey key = KeyOf(1, 2, 0x0F);
  const uint32_t dropped0 = live::BoardCount().dropped, pages0 = live::BoardCount().pages;
  CHECK(live::BoardWantFirst(key) == rs::WantResult::kQueued);
  CHECK(Frames([&] { return live::BoardCount().dropped == dropped0 + 1; }, 3000));
  CHECK(live::BoardWait(key).fate == rs::FetchFate::kFailed);
  CHECK(!live::BoardWait(key).fresh.has_value());
  CHECK(live::BoardCount().pages == pages0);
  CHECK(log.Count("boards: fetch of view 0x0000000F dropped (test fail)") == 1);
  {
    std::lock_guard<std::mutex> l(go.mu);
    go.ack7_next = true;
  }
  CHECK(live::BoardWantFirst(KeyOf(1, 3, 0x0F)) == rs::WantResult::kQueued);
  CHECK(Frames([&] { return live::BoardCount().dropped == dropped0 + 2; }, 3000));
  CHECK(log.Count("boards: fetch of view 0x0000000F dropped (ack 7)") == 1);
  CHECK(log.Count("boards: fetch of view 0x0000000F dropped (test fail)") == 1);
  EndBoards();
}

// The game's order (rp_live.cpp Install runs before AtPostSetup gives the log): SetBoardTest with no log keeps its line,
// and the first step 9 after the start writes it, once. Wrong: the line lost (said to no sink), said at every step.
void TestSwitchBeforeLog(const fs::path& root) {
  live::ResetForTest();  // no log
  live::SetBoardTest("delay:5");
  FakeServer fake(Opts());
  GoLikeBoards go;
  fake.set_handler(go.Handler());
  CHECK(fake.Start());
  Lines log;
  g_now = 110000;
  live::SetClockForTest([] { return g_now; });
  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), root / "ts_before", log.Sink()).start ==
        live::Start::kOnline);
  CHECK(log.Count("boards: test switch") == 0);
  CHECK(Frames([&] { return log.Count("boards: test switch delay 5 ms") == 1; }, 3000));
  Frames([] { return false; }, 100);
  CHECK(log.Count("boards: test switch") == 1);
  EndBoards();
}

// Values not understood (R328): each logs one line `boards: test switch "<value>" not understood (off)` and leaves the
// switch off (a page Put at arrival); the bounds 1 and 60000 are understood, 0 and 60001 are not; an empty value is
// off with no line. Wrong: delay:0 accepted, a partial number accepted, no line, the switch left on.
void TestSwitchJunk(const fs::path& root) {
  FakeServer fake(Opts());
  GoLikeBoards go;
  Lines log;
  CHECK(StartBoards(root / "ts_junk", fake, go, log, 100000));
  for (const char* v : {"delay:x", "on", "delay:0", "delay:60001", "delay:", "delay:-5", "delay:30x", "FAIL"}) {
    const size_t n = log.Count("boards: test switch");
    live::SetBoardTest(v);
    CHECK(log.Count(std::string("boards: test switch \"") + v + "\" not understood (off)") == 1);
    CHECK(log.Count("boards: test switch") == n + 1);
  }
  CHECK(log.Count("boards: test switch delay") == 0 && log.Count("boards: test switch fail") == 0);
  const uint32_t pages0 = live::BoardCount().pages;
  CHECK(live::BoardWantFirst(KeyOf(1, 2, 0x0F)) == rs::WantResult::kQueued);
  CHECK(Frames([&] { return live::BoardCount().pages == pages0 + 1; }, 3000));  // off: Put at arrival
  CHECK(live::BoardCount().test_delayed == 0);
  live::SetBoardTest("delay:1");
  CHECK(log.Count("boards: test switch delay 1 ms") == 1);
  live::SetBoardTest("delay:60000");
  CHECK(log.Count("boards: test switch delay 60000 ms") == 1);
  const size_t n = log.Count("boards: test switch");
  live::SetBoardTest("");
  CHECK(log.Count("boards: test switch") == n);  // empty: off, no line
  CHECK(live::BoardWantFirst(KeyOf(1, 3, 0x0F)) == rs::WantResult::kQueued);
  CHECK(Frames([&] { return live::BoardCount().pages == pages0 + 2; }, 3000));  // off again: Put at arrival
  CHECK(live::BoardCount().test_delayed == 0);
  EndBoards();
}

// Task 7: NeedsEconomyMigration -> SubmitEconomyMigration -> NeedsEconomyHydration + MarkEconomyHydrated +
// SyncEconomyBuy + SyncEconomyMilestone + SendEconomyEquip + SyncCompletePromoLobby + promo push re-hydration.
void EconomySyncAndMigration(const fs::path& root) {
  namespace ec = doa4::rpo::economy;
  const fs::path ud = root / "economy_mig";
  FakeServer::Options o = Opts();
  o.economy_state = wire::EconomyState{};
  o.economy_state.flags = wire::kEconomyFlagMigrationEligible;
  o.economy_state.reset_epoch = 1;
  o.economy_state.gp_0e = 2500;
  o.economy_state.gp_0f = 3000;
  wire::PromoItem lp;
  lp.id = "promo-lobby-1";
  lp.flags = wire::kPromoFlagLobbyPending | wire::kPromoFlagLobbyFallbackPick;
  lp.lobby_id = 4;
  lp.nikki_grant_text = "Lobby promo";
  lp.nikki_pick_text = "Pick free lobby";
  o.promos.items.push_back(lp);
  o.promo_claim_pushes_economy = true;

  FakeServer fake(o);
  CHECK(fake.Start());
  Lines log;
  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink()).start ==
        live::Start::kOnline);

  CHECK(WaitUntil([] { return live::CurrentEconomy().has_value(); }, 2000));
  CHECK(live::NeedsEconomyMigration());
  CHECK(!live::NeedsEconomyHydration());

  wire::EconomyMigrate mig;
  mig.zack_cash = 42000;
  mig.playtime_sec = 7200;
  mig.milestone_sec = 3600;
  mig.owned_z = ec::CompressBlob(ec::BuildDefaultOwned());
  mig.equip_z = ec::CompressBlob(ec::BuildDefaultEquip());
  CHECK(live::SubmitEconomyMigration(mig));
  CHECK(!live::NeedsEconomyMigration());  // migration_in_flight_ suppresses duplicate submits
  CHECK(WaitUntil([] {
    auto st = live::CurrentEconomy();
    return st && st->migrated && !st->migration_eligible;
  }, 2000));
  CHECK(!live::NeedsEconomyMigration());
  CHECK(live::NeedsEconomyHydration());
  {
    auto st = live::CurrentEconomy();
    CHECK(st && st->zack_cash == 42000 && st->gp_0e == 2500 && st->gp_0f == 3000 && st->playtime_sec == 7200);
    live::MarkEconomyHydrated(st->reset_epoch);
  }
  CHECK(!live::NeedsEconomyHydration());

  // SyncEconomyBuy updates CurrentEconomy and marks hydration needed again even on the same reset_epoch.
  auto new_owned = ec::BuildDefaultOwned();
  new_owned[0x2023] |= 0x04u;  // set an item/lobby bit
  wire::EconomyBuy buy;
  buy.cost = 2000;
  buy.is_free_starter = 0;
  buy.owned_z = ec::CompressBlob(new_owned);
  auto bought = live::SyncEconomyBuy(buy);
  CHECK(bought.has_value() && bought->zack_cash == 40000 && bought->owned == new_owned);
  CHECK(live::NeedsEconomyHydration());
  live::MarkEconomyHydrated(bought->reset_epoch);
  CHECK(!live::NeedsEconomyHydration());

  // Refused buy returns std::nullopt.
  fake.AckNext(wire::kTypeEconomyBuy, 2);
  CHECK(!live::SyncEconomyBuy(buy).has_value());

  // SyncEconomyMilestone updates owned and marks hydration needed.
  new_owned[0x10] = 0x5Au;
  auto ms = live::SyncEconomyMilestone(wire::EconomyMilestone{ec::CompressBlob(new_owned)});
  CHECK(ms.has_value() && ms->owned == new_owned);
  CHECK(live::NeedsEconomyHydration());
  live::MarkEconomyHydrated(ms->reset_epoch);

  // SendEconomyEquip sends ECONOMY_EQUIP.
  auto eq_blob = ec::BuildDefaultEquip();
  eq_blob[4] = 0x09u;
  CHECK(live::SendEconomyEquip(wire::EconomyEquip{ec::CompressBlob(eq_blob)}));
  CHECK(WaitUntil([&] { return fake.count_type(wire::kTypeEconomyEquip) == 1; }, 1500));

  // SyncCompletePromoLobby: refusal preserves promo claimability; success returns true and push re-flags hydration.
  CHECK(WaitUntil(
      [] { return live::DecideShopPromo(1u << 4).action == doa4::rpo::promos::ShopAction::kFreeFallbackPick; },
      1500));
  fake.AckNext(wire::kTypePromoClaim, 2);
  CHECK(!live::SyncCompletePromoLobby("promo-lobby-1", 5));
  CHECK(live::DecideShopPromo(1u << 4).action == doa4::rpo::promos::ShopAction::kFreeFallbackPick);

  CHECK(live::SyncCompletePromoLobby("promo-lobby-1", 5));
  CHECK(WaitUntil([] { return live::NeedsEconomyHydration(); }, 1500));
  live::MarkEconomyHydrated(live::CurrentEconomy()->reset_epoch);

  // Backward-compatible 1-arg CompletePromoLobby continues to compile and emit PROMO_CLAIM.
  live::CompletePromoLobby("compat-lobby-promo");
  CHECK(WaitUntil([&] { return fake.promo_claims().size() >= 3; }, 1500));
  live::ResetForTest();
}

// Task 7: CurrentRoomSid, SendMatchStart, SendMatchResult, SendRoomBonusClaim, and TakePendingMatchSettled FIFO.
void MatchAttestationAndSettledQueue(const fs::path& root) {
  const fs::path ud = root / "match_settled";
  FakeServer fake(Opts());
  CHECK(fake.Start());
  Lines log;
  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink()).start ==
        live::Start::kOnline);
  CHECK(!live::CurrentRoomSid().has_value());

  const uint64_t sid64 = 0x8000000000001234ull;
  const uint32_t t = live::BeginCreate(sid64, doa4::rp::meet::Record{}, {}, 2, 0);
  CHECK(t != 0);
  CHECK(WaitUntil([t] { return live::Ready(t); }, 1500));
  CHECK(live::FinishCreate(t) == 0);
  auto rsid = live::CurrentRoomSid();
  CHECK(rsid.has_value());
  CHECK(rsid && (*rsid)[0] == 0x80 && (*rsid)[7] == 0x34);

  wire::MatchStart ms;
  ms.sid = *rsid;
  ms.match_seq = 1;
  ms.track = 1;
  ms.mode = 2;
  ms.rounds = 3;
  ms.team_a = {kOwn};
  ms.team_b = {kOther};
  CHECK(live::SendMatchStart(ms));
  CHECK(live::SendMatchResult(wire::MatchResult{*rsid, 1, wire::kMatchOutcomeTeamAWin}));
  CHECK(live::SendRoomBonusClaim(wire::RoomBonusClaim{*rsid, 0, 1, 2}));
  CHECK(WaitUntil([&] {
    return fake.count_type(wire::kTypeMatchStart) == 1 && fake.count_type(wire::kTypeMatchResult) == 1 &&
           fake.count_type(wire::kTypeRoomBonusClaim) == 1;
  }, 1500));

  wire::MatchSettled s1;
  s1.sid = *rsid;
  s1.match_seq = 1;
  s1.track = 1;
  s1.status = wire::kMatchStatusSettled;
  s1.new_gp = 10050;
  s1.gp_delta = 50;
  s1.new_cash = 10500;
  s1.cash_delta = 500;
  wire::MatchSettled s2 = s1;
  s2.match_seq = 0;
  s2.cash_delta = 200;
  fake.PushMatchSettled(s1);
  fake.PushMatchSettled(s2);

  std::optional<wire::MatchSettled> p1;
  CHECK(WaitUntil([&] {
    p1 = live::TakePendingMatchSettled();
    return p1.has_value();
  }, 1500));
  CHECK(p1->match_seq == 1 && p1->gp_delta == 50 && p1->cash_delta == 500);

  std::optional<wire::MatchSettled> p2;
  CHECK(WaitUntil([&] {
    p2 = live::TakePendingMatchSettled();
    return p2.has_value();
  }, 1500));
  CHECK(p2->match_seq == 0 && p2->cash_delta == 200);
  CHECK(!live::TakePendingMatchSettled().has_value());
  live::ResetForTest();
}

// Task 7: StatsWrite strips prop 0x2018 on views 0x0E/0x0F (dropping empty views and skipping empty STATS_WRITE),
// while preserving non-0x2018 props on 0x0E/0x0F and 0x2018 on non-GP views.
void StatsWriteStrips0x2018(const fs::path& root) {
  const fs::path ud = root / "strip_2018";
  FakeServer fake(Opts());
  GoLikeStats go;
  fake.set_handler(go.Handler());
  CHECK(fake.Start());
  Lines log;
  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink()).start ==
        live::Start::kOnline);

  // Pure 0x2018 write on 0x0E and 0x0F: dropped completely from outbox / wire, returns kQueued.
  const live::WriteOutcome skipped = live::StatsWrite(
      kOwn, {{0x0E, {{"p20000018", "0000000000001111"}}}, {0x0F, {{"p20000018", "0000000000002222"}}}});
  CHECK(skipped.fate == live::WriteFate::kQueued);
  CHECK(live::BoardsPendingWrites(0x0E) == 0 && live::BoardsPendingWrites(0x0F) == 0);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));
  CHECK(fake.count_type(wire::kTypeStatsWrite) == 0);
  CHECK(!fs::exists(live::UnsentFile(ud)));

  // Mixed write: 0x0F becomes empty (dropped), 0x0E keeps p00000005 without p20000018, 0x0D stays intact.
  const live::WriteOutcome mixed = live::StatsWrite(
      kOwn, {{0x0E, {{"p20000018", "0000000000001111"}, {"p00000005", "00000002"}}},
             {0x0F, {{"p20000018", "0000000000002222"}}},
             {0x0D, {{"p20000015", "0000000000000001"}}}});
  CHECK(mixed.fate == live::WriteFate::kQueued);
  CHECK(live::BoardsPendingWrites(0x0F) == 0);
  CHECK(WaitUntil([&] { return WritesSeen(fake).size() == 1; }, 3000));
  const auto seen = WritesSeen(fake);
  CHECK(seen.size() == 1 && seen[0].views.size() == 2);
  if (seen.size() == 1) {
    CHECK(PropOf(seen[0], 0x0E, 0x2018) == nullptr);
    CHECK(PropOf(seen[0], 0x0E, 0x0005) != nullptr);
    CHECK(PropOf(seen[0], 0x0F, 0x2018) == nullptr);
    CHECK(PropOf(seen[0], 0x0D, 0x2015) != nullptr);
  }
  CHECK(WaitUntil([&] { return live::BoardsPendingWrites(0x0E) == 0 && live::BoardsPendingWrites(0x0D) == 0; }, 3000));
  live::ResetForTest();
}

// Task 7: SuppressStatsWrite toggle & SendMatchStartEx delivery with kMatchStartFlagUnrankedAlpha.
void SuppressStatsWriteAndMatchStartEx(const fs::path& root) {
  const fs::path ud = root / "alpha_unranked_match";
  FakeServer fake(Opts());
  CHECK(fake.Start());
  Lines log;
  CHECK(!live::SuppressStatsWrite());
  live::SetSuppressStatsWrite(true);
  CHECK(live::SuppressStatsWrite());
  live::SetSuppressStatsWrite(false);
  CHECK(!live::SuppressStatsWrite());

  CHECK(live::AtPostSetup(Parsed(OnlineEnv(fake.port(), fake.server_public())), ud, log.Sink()).start ==
        live::Start::kOnline);

  wire::MatchStartEx ms;
  ms.sid = {0x80, 0, 0, 0, 0, 0, 0, 0x42};
  ms.match_seq = 9;
  ms.track = 1;
  ms.mode = 4;
  ms.rounds = 3;
  ms.team_a = {kOwn};
  ms.team_b = {kOther};
  ms.flags = wire::kMatchStartFlagUnrankedAlpha;
  CHECK(live::SendMatchStartEx(ms));
  CHECK(WaitUntil([&] { return fake.count_type(wire::kTypeMatchStartEx) == 1; }, 2000));
  const auto got = fake.received_of(wire::kTypeMatchStartEx);
  CHECK(got.size() == 1);
  if (got.size() == 1) {
    const auto dec = wire::DecodeMatchStartEx(got[0].body);
    CHECK(dec.has_value());
    if (dec) {
      CHECK(dec->sid == ms.sid && dec->match_seq == 9 && dec->track == 1 && dec->mode == 4 && dec->rounds == 3);
      CHECK(dec->team_a == ms.team_a && dec->team_b == ms.team_b);
      CHECK(dec->flags == wire::kMatchStartFlagUnrankedAlpha);
    }
  }

  live::SetSuppressStatsWrite(true);
  CHECK(live::SuppressStatsWrite());
  live::ResetForTest();
  CHECK(!live::SuppressStatsWrite());
}

}  // namespace

int main() {
  DefaultStops();
  BeforeStart();  // first, before any reset (#0850)
  BoardWaitClientUpBeforeStart();  // M1 B3 fix 1 (R333): also before any start and any reset
  {  // Task 21 (R256): AtPostSetup refuses an online start without a captured costume table; a made-up one (6 each)
    std::array<uint8_t, 25> table{};
    table.fill(6);
    doa4::rpo::gate::SetRetailMax(doa4::rpo::gate::CaptureRetailMax(table));
  }
  live::SetCarrierPortForTest(0);  // online starts' carriers take any free port, never 7240
  std::error_code ec;
  const fs::path root = fs::temp_directory_path(ec) / ("doa4_rpo_live_stats_test_" + std::to_string(_getpid()));
  fs::remove_all(root, ec);
  fs::create_directories(root, ec);
  OnlineReadsAndWrites(root);
  ResendAfterLoss(root);
  PreviousRunFirst(root);
  OfflineStart(root);
  ClientEnded(root);
  BoardsOnline(root);
  BoardsOwnWriteOrder(root);
  BoardsSurvivalTiming(root);
  BoardsAdoptedRecord(root);
  BoardsOutboxFull(root);
  BoardsAdoptionDrops(root);
  BoardsOffline(root);
  BoardWaitKeepsEmpty(root);  // M1 B3 Task 3
  BoardWaitDropIsFailed(root);
  BoardWaitNoLog(root);
  BoardWantFirstFront(root);
  TestSwitchUnset(root);
  TestSwitchDelay(root);
  TestSwitchFail(root);
  TestSwitchBeforeLog(root);
  TestSwitchJunk(root);
  EconomySyncAndMigration(root);
  MatchAttestationAndSettledQueue(root);
  StatsWriteStrips0x2018(root);
  SuppressStatsWriteAndMatchStartEx(root);
  live::ResetForTest();
  CHECK(g_unexpected_stops == 0);
  fs::remove_all(root, ec);
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
