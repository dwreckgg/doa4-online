// The DOA ONLINE mode's start (rpo_live.h). No SDK: the host test builds this file with the switch, the client, the
// identity and the wire.
#include "rpo_live.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <set>
#include <system_error>
#include <utility>

#include <algorithm>

#ifdef _WIN32
#include <share.h>  // _SH_DENYWR (OpenSharedLog)
#endif

#include "rp_rules.h"  // Task 14: rp::Xuid (OwnXuid)
#include "rpo_addr.h"
#include "rpo_carrier.h"
#include "rpo_config.h"
#include "rpo_desync.h"        // the in-match desync check
#include "rpo_costume_gate.h"  // Task 21: the capture's check at the start, the rooms feed the gate
#include "rpo_match.h"   // match-wait Task 7: LivePort::Recv's guard and LivePort::Send's end notice
#include "rpo_ping.h"    // Task 14: RttReportDue
#include "rpo_stats.h"   // Task 16a: the player's own rows
#include "rpo_unsent.h"  // Task 16a: the unsent stats writes

namespace doa4::rpo::live {

struct StashedPreflight {
  uint64_t sid = 0;
  wire::Token probe_token{};
  uint16_t measured_rtt_ms = 0xFFFF;
  uint8_t path = 0;
  uint16_t max_ping_ms = 0;
  uint32_t expires_at_ms = 0;
};
void ResetRoomsForTest();  // Task 14 (below): ResetForTest's part for the rooms
void ResetBoardsForTest();               // Task 16b (below): ResetForTest's part for the boards
void ResetFriendsForTest();              // Friends, presence & invites: full reset for host tests
void ResetFriendsAtPostSetup();          // Friends, presence & invites: per-start reset (preserves notice prefs)
void UpdateLocalPresence(bool only_if_already_posted = false);
void OnRoomJoinedClearInvite(uint64_t sid);
std::optional<StashedPreflight> TakeStashedPreflight(uint64_t sid, uint32_t now_ms);
void BoardsFrame(Client& c, uint32_t now);  // Task 16b (below): OnFrame step 9
void WireFriendsCallbacks(ClientConfig& config);

namespace {

std::string Utf8(const std::filesystem::path& p) {
  const std::u8string u = p.u8string();
  return std::string(u.begin(), u.end());
}

// The process's start. Written by AtPostSetup (before guest code) and ResetForTest only; `start` is the flag the other
// threads read (release / acquire), every other member is written before it and not changed after it.
struct Process {
  std::atomic<int> start{-1};  // -1 = no start yet, else int(Start)
  StartReport report;
  bool online = false;
  uint32_t number = 0;
  uint64_t xuid = kNeverSignedInXuid;
  std::string name;
  Client* client = nullptr;  // made by AtPostSetup; never destroyed in the game (a guest thread may read it at exit)
  // Task 13: the room carrier, made by an ONLINE start only (an offline or refused start makes none); never destroyed
  // in the game, like `client`. Task 14 drives it from OnFrame (SetTicket, SetRoom, ClearRoom, SendFromGame...).
  Carrier* carrier = nullptr;
  std::optional<uint16_t> carrier_port_for_test;  // SetCarrierPortForTest; never set in the game
  bool carrier_fail_for_test = false;             // SetCarrierFailForTest; never set in the game
  bool carrier_loopback = false;                  // server IP is 127.x: never ask the router to map a loopback test port
  uint32_t carrier_signins = 0;                   // Client::signins() read before the carrier's ticket (F4)
  Log log;  // Task 14: the start's log sink (rpo.log), kept for the rooms' lines; written before `start`
  std::optional<std::array<uint32_t, 4>> reconnect_for_test;  // SetReconnectForTest; never set in the game
  std::atomic<uint32_t> notices_asked{0};
  std::atomic<uint32_t> notices_taken{0};
  // Task 16a: the unsent stats writes (made by AtPostSetup when the identity loaded; never destroyed in the game, the
  // client's thread uses it), the player's own rows (seeded by an online start before `start` is stored) and the
  // stats decisions' counters (stats_mu, a leaf).
  Unsent* unsent = nullptr;
  stats::Views views;
  std::mutex stats_mu;
  StatsCounters stats_count;
  // Task 16b: the ranking boards' pages and wants (rpo_stats.h Boards, its own leaf mutex): read and wanted by BoardFor
  // (a guest thread), filled by OnFrame step 9 (the frame step)
  stats::Boards boards;
  // Task 16b fix round 1 (F1): the client's outbox, `unsent` wrapped so that each ACK ends its write's pending views
  StatsOutbox* watched = nullptr;
  // Task 17 (R169): this start's identity file, written by AtPostSetup before `start` for EVERY start (a refused one
  // included) and not changed after it; SetPendingName reads and saves it. pending_name: the name the next start uses,
  // the start's name for an online or offline start ("" for a refused one), then each saved name; guarded by name_mu
  // (a leaf: nothing else is locked while it is held), which also serialises SetPendingName's read and save.
  std::filesystem::path identity_file;
  std::mutex name_mu;
  std::string pending_name;
  // Custom costumes: local catalog index + encoded bytes for AtPostSetup and live updates (leaf mutex).
  std::mutex catalog_mu;
  std::shared_ptr<const catalog::LocalIndex> local_catalog_index;
  std::vector<uint8_t> local_catalog_bytes;
  // Server promos: active cash multiplier and one-time promos from PROMOS replies (leaf mutex).
  std::mutex promos_mu;
  promos::PromoState promos;
  // Server-authoritative economy state from ECONOMY_STATE replies/pushes (leaf mutex).
  std::mutex economy_mu;
  std::condition_variable economy_cv;
  std::optional<economy::State> economy;
  uint64_t economy_revision = 0;
  uint64_t hydrated_revision = 0;
  uint32_t hydrated_epoch = 0;
  bool migration_in_flight = false;
  // Pending MATCH_SETTLED pushes (leaf mutex; bounded at Client::kMaxPushes).
  std::mutex match_settled_mu;
  std::deque<wire::MatchSettled> match_settled;
  std::atomic<uint8_t> local_conn_type{wire::kConnUnknown};
};

std::mutex& ConnDetectSeamMu() {
  static std::mutex* m = new std::mutex;
  return *m;
}
std::function<ConnType(uint32_t, uint16_t)>& ConnDetectSeamFn() {
  static std::function<ConnType(uint32_t, uint16_t)>* f = new std::function<ConnType(uint32_t, uint16_t)>;
  return *f;
}
std::atomic<uint16_t> g_create_max_ping{0};
std::atomic<bool> g_create_alpha152{false};
std::atomic<bool> g_suppress_stats_write{false};

void ResetEconomyAndMatchState(Process& p) {
  {
    std::lock_guard<std::mutex> l(p.promos_mu);
    p.promos.Reset();
  }
  {
    std::lock_guard<std::mutex> l(p.economy_mu);
    p.economy.reset();
    p.economy_revision = 0;
    p.hydrated_revision = 0;
    p.hydrated_epoch = 0;
    p.migration_in_flight = false;
  }
  {
    std::lock_guard<std::mutex> l(p.match_settled_mu);
    p.match_settled.clear();
  }
}

// Fix round 1 (R158, F1), fix round 2 (R163, N1/N2): the unsent file as the client's outbox, keeping Boards' pending
// counts equal to the records in it. The rule: every record in the outbox is pending exactly once, from the moment it is
// in the outbox until it leaves it (its ACK 0, 1 or 2, or a removal without one). A body handed to the client was
// counted at the hand-over (StatsWrite's WriteQueued); the records an earlier run left in the file at Load were counted
// at the start (AtPostSetup). Every other change is seen by comparing the file's records (inner All()) before and after
// each call: on Append, the records that appeared other than this body (an earlier run's records adopted, rpo_unsent.h
// Adopt) are WriteQueued, the records that left (an adoption that drops this run's newest when full) are WriteAcked,
// and the body itself, when it did not land (full, a bad length, dropped at once), is WriteAcked; on Acked, the records
// that left (the acked one, and any an adoption dropped) are WriteAcked and the ones that appeared are WriteQueued. So a
// record never counted (adopted and acked in one call) is never WriteAcked. A record that does not decode counts nothing
// either way. Called on the client thread only (rpo_client.h), with the client's mutex free; Boards' leaf mutex only.
std::optional<uint32_t> AggregateViewForSource(uint32_t view) {
  switch (view) {
    case 0x18u: return 0x12u;
    case 0x16u: return 0x13u;
    case 0x17u: return 0x14u;
    case 0x19u: return 0x15u;
    default: return std::nullopt;
  }
}

class WatchedOutbox : public StatsOutbox {
 public:
  WatchedOutbox(StatsOutbox* inner, stats::Boards* boards) : inner_(inner), boards_(boards) {}
  bool Append(std::span<const uint8_t> body) override {
    const Records before = Count(inner_->All());
    const bool ok = inner_->Append(body);
    Records after = Count(inner_->All());
    const std::vector<uint8_t> mine(body.begin(), body.end());
    const auto landed = after.find(mine);
    const auto had = before.find(mine);
    const int grew = (landed == after.end() ? 0 : landed->second) - (had == before.end() ? 0 : had->second);
    if (grew > 0) {
      after[mine] -= 1;  // this body: counted at its hand-over
    } else {
      Ended(mine);  // did not land: its hand-over's count ends here
    }
    Diff(before, after);
    return ok;
  }
  void Acked(std::span<const uint8_t, 16> write_id) override {
    const Records before = Count(inner_->All());
    inner_->Acked(write_id);
    Diff(before, Count(inner_->All()));
  }
  std::vector<std::vector<uint8_t>> All() const override { return inner_->All(); }

 private:
  using Records = std::map<std::vector<uint8_t>, int>;
  static Records Count(const std::vector<std::vector<uint8_t>>& all) {
    Records r;
    for (const std::vector<uint8_t>& rec : all) ++r[rec];
    return r;
  }
  void Views(const std::vector<uint8_t>& rec, bool queued) {
    const std::optional<wire::StatsWrite> w = wire::DecodeStatsWrite(rec);
    if (!w) return;
    for (const wire::View& v : w->views) {
      if (queued) {
        boards_->WriteQueued(v.view_id);
      } else {
        boards_->WriteAcked(v.view_id);
        if (const std::optional<uint32_t> agg = AggregateViewForSource(v.view_id)) {
          boards_->MarkStale(*agg);
        }
      }
    }
  }
  void Ended(const std::vector<uint8_t>& rec) { Views(rec, false); }
  // records that left -> WriteAcked; records that appeared -> WriteQueued (each copy once)
  void Diff(const Records& before, const Records& after) {
    for (const auto& [rec, n] : before) {
      const auto a = after.find(rec);
      for (int i = a == after.end() ? 0 : a->second; i < n; ++i) Ended(rec);
    }
    for (const auto& [rec, n] : after) {
      const auto b = before.find(rec);
      for (int i = b == before.end() ? 0 : b->second; i < n; ++i) Views(rec, true);
    }
  }
  StatsOutbox* inner_;
  stats::Boards* boards_;
};

Process& P() {
  static Process* p = new Process;  // never destroyed: a hook may read it while the process exits
  return *p;
}

// Match-wait Task 5 (D6): K, the repeats packed with each input, as SetMatchRepeats last stored it (the cvar
// rpo_match_repeats, passed by rpo_match_hooks.cpp every frame); 4 until then (the carrier's own default)
std::atomic<int> g_match_repeats{4};
std::mutex g_ready_sink_mu;
std::function<void(uint32_t, std::span<const uint8_t>)> g_ready_sink;
std::atomic<uint8_t> g_local_rb_window{0};
std::mutex g_peer_rb_mu;
std::unordered_map<uint32_t, uint8_t> g_peer_rb_windows;
// The in-match desync check (rpo_live.h OnFightRow). g_desync_mu is a leaf: the carrier's thread only leaves a digest in
// g_desync_in (it holds the carrier's lock, so it may take neither the rooms' nor the friends' one), and the guest thread
// does everything else at its next row. The bound: 16 members, two digests a second each, for the 8 seconds Watch keeps.
std::mutex g_desync_mu;
std::deque<std::pair<uint32_t, desync::Check>> g_desync_in;
constexpr size_t kDesyncInMax = 256;
desync::Watch g_desync_watch;

// Lobby datagrams and rollback (rpo_live.h LobbyReplayHead). A leaf lock: nothing else is taken under it.
std::mutex g_replay_mu;
match::LobbyReplay g_replay;

void ClearDesync() {
  std::lock_guard<std::mutex> l(g_desync_mu);
  g_desync_in.clear();
  g_desync_watch.Reset();
}

void ClearReplay() {
  std::lock_guard<std::mutex> l(g_replay_mu);
  g_replay.Clear();
}

// Match-wait Task 7 (rpo_live.h): the netmatch block SetMatchBlock gave, the refused total, and whether Recv has judged
// a datagram against the block yet
std::atomic<const uint8_t*> g_match_block{nullptr};
std::atomic<uint32_t> g_nonmember_inputs{0};
std::atomic<bool> g_match_guard_on{false};

// Match-wait Task 8b: the test switch DOA4_RPO_SIM_DROP_END_ACKS (rp_switch.h) as an online start stored it, its
// dropper, and the kept end notice (Part 2), the last two under their own mutex: a leaf, taken by LivePort::Send (any
// guest thread), ResendEnd and ClearEnd with no other lock held, and nothing but the dropper and the keep is called
// under it
std::atomic<bool> g_sim_drop_end_acks{false};
std::mutex g_end_ack_mu;
match::EndAckDropper g_end_ack_dropper;
match::EndKeep g_end_keep;

// Match-wait Task 8a (rpo_live.h InputsOnly): the match id of this thread's outermost InputsOnly, or none
thread_local std::optional<uint64_t> t_inputs_only;

}  // namespace

// ---- pure ----

std::filesystem::path IdentityFile(const std::filesystem::path& user_data) { return user_data / "online" / "identity"; }

std::filesystem::path LogFile(const std::filesystem::path& user_data) { return user_data / "online" / "rpo.log"; }

FILE* OpenSharedLog(const std::filesystem::path& path, bool append) {
#ifdef _WIN32
  return _wfsopen(path.c_str(), append ? L"ab" : L"wb", _SH_DENYWR);
#else
  return std::fopen(path.c_str(), append ? "ab" : "wb");
#endif
}

StartReport ReportFor(const SignIn& signin) {
  switch (signin.result) {
    case SignIn::Result::kOk:
      return {Start::kOnline, ""};
    case SignIn::Result::kRefused:
      return {Start::kOffline, kRefusedPrefix + signin.refuse_text};
    case SignIn::Result::kBadServer:
      return {Start::kOffline, kBadServerText};  // review L4
    case SignIn::Result::kNoAnswer:
      break;
  }
  return {Start::kOffline, kNoAnswerText};
}

std::optional<StartReport> IdentityRefusal(IdentityError error, const std::filesystem::path& file) {
  const std::string head = "DOA ONLINE cannot start: the identity file " + Utf8(file);
  switch (error) {
    case IdentityError::kNone:
      return std::nullopt;
    case IdentityError::kCannotCreate:
      return StartReport{Start::kRefusedToStart, head + " cannot be created."};
    case IdentityError::kUnreadable:
    case IdentityError::kMalformed:
      break;
  }
  return StartReport{Start::kRefusedToStart, head + " cannot be read. It was not changed."};
}

ClientConfig ConfigFor(const rp::Switch& sw) {
  ClientConfig c;
  c.host = sw.rpo_host;
  c.port = sw.rpo_port;
  c.server_key = sw.rpo_key;
  c.build_id = std::string(kBuildId);
  return c;
}

bool RunsAtPostSetup(rp::Mode mode, bool session_process, bool log_open) {
  return mode == rp::Mode::kOnline && !session_process && log_open;
}

bool Answers(std::optional<Start> start) {
  return start == Start::kOnline || start == Start::kOffline;
}

bool LiftedFor(rp::Mode mode, bool log_open, std::optional<Start> start) {
  if (mode == rp::Mode::kOnline) return log_open && Answers(start);
  return log_open;
}

bool BindRemappedFor(bool rp_on, bool rp_online, std::optional<Start> start) {
  if (!rp_on) return false;
  return rp_online ? Answers(start) : true;
}

bool BlocksLobby(std::optional<Start>) { return false; }  // release plan Task 3 (DV3): rpo_live.h says why

std::optional<uint32_t> SigninStateFor(uint32_t user, std::optional<Start> start) {
  if (user != 0 || !Answers(start)) return std::nullopt;
  return start == Start::kOnline ? 2u : 1u;
}

std::optional<uint64_t> XuidFor(uint32_t user, std::optional<Start> start, uint64_t xuid) {
  if (user != 0 || !Answers(start)) return std::nullopt;
  return xuid;
}

std::optional<std::string> NameFor(uint32_t user, std::optional<Start> start, const std::string& name) {
  if (user != 0 || !Answers(start)) return std::nullopt;
  return name;
}

std::string TabLineFor(const TabIn& in) {
  if (!in.start) return {};
  if (RestartOfferShown(in)) return kRoomNowText;  // server limits Task 12 (design 5.4b)
  if (*in.start == Start::kOffline && PermanentRefuseCode(in.last_refuse.code)) return kRefusedPrefix + in.last_refuse.text;
  if (*in.start != Start::kOnline) return in.report_text;
  if (in.link == Client::Link::kUp) {
    return "DOA ONLINE: signed in as " + in.name;  // REL-U5: the user's words (in.number is not drawn)
  }
  if (in.link == Client::Link::kDown && in.last_refuse.code != 0) return kRefusedPrefix + in.last_refuse.text;
  if (in.link == Client::Link::kReplaced) return kReplacedText;  // review L4
  return kNoAnswerText;
}

bool RestartOfferShown(const TabIn& in) {
  return in.start == Start::kOffline && in.room_now;
}

void TimedText::Show(std::string text, uint64_t now_ms, uint32_t for_ms) {
  text_ = std::move(text);
  until_ms_ = now_ms + for_ms;
}

const std::string& TimedText::Text(uint64_t now_ms) const {
  static const std::string kNone;
  return now_ms < until_ms_ ? text_ : kNone;
}

bool NameFieldShown(std::optional<Start> started) { return Answers(started); }

std::string NameSetText(NameSet result) {
  switch (result) {
    case NameSet::kSaved:
      return "Name saved.";
    case NameSet::kInvalid:
      return "Use 1 to 15 letters, numbers and single spaces, starting with a letter.";
    case NameSet::kCannotSave:
      break;
  }
  return "The name could not be saved: the identity file cannot be written.";
}

bool CutLog(const std::filesystem::path& file, uintmax_t keep, std::string* why) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::file_status st = fs::status(file, ec);
  if (st.type() == fs::file_type::not_found) return true;
  if (ec || st.type() != fs::file_type::regular) {
    if (why) *why = "not a file";
    return false;
  }
  const uintmax_t size = fs::file_size(file, ec);
  if (ec) {
    if (why) *why = "its size cannot be read";
    return false;
  }
  if (size <= keep) return true;
  std::string tail;
  {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
      if (why) *why = "cannot be opened";
      return false;
    }
    // the byte before the kept span tells whether the span starts a line
    const uintmax_t from = size - keep - 1;
    in.seekg(std::streamoff(from));
    tail.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (in.bad() || tail.size() != keep + 1) {
      if (why) *why = "cannot be read";
      return false;
    }
  }
  // tail[0] is the byte before the span: the first line start in the span is right after the first LF from there
  const size_t lf = tail.find('\n');
  const std::string kept = lf == std::string::npos ? std::string() : tail.substr(lf + 1);
  const fs::path tmp = file.parent_path() / (file.filename().native() + fs::path(".cut.tmp").native());
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out.write(kept.data(), std::streamsize(kept.size()));
    out.flush();
    if (!out) {
      out.close();
      fs::remove(tmp, ec);
      if (why) *why = "the cut copy cannot be written";
      return false;
    }
  }
  fs::rename(tmp, file, ec);
  if (ec) {
    std::error_code ec2;
    fs::remove(tmp, ec2);
    if (why) *why = "the cut copy cannot replace it";
    return false;
  }
  return true;
}

// ---- the process's start ----

StartReport AtPostSetup(const rp::Switch& sw, const std::filesystem::path& user_data, Log log) {
  Process& p = P();
  ResetEconomyAndMatchState(p);
  ResetFriendsAtPostSetup();
  p.log = log;  // Task 14: the rooms' lines (read only after `start` is stored below)
  const auto say = [&log](const std::string& line) {
    if (log) log(line);
  };
  const std::filesystem::path file = IdentityFile(user_data);
  p.identity_file = file;  // Task 17 (R169): every start, a refused one included
  // Task 21 (R256): without the image's costume maxima (rpo_costume_gate.h, captured in OnPostLoadXexImage) the rooms
  // cannot be held to retail costumes: an offline start with its text, before the identity is read; no client, no
  // carrier, no unsent file. Number() 0 and the never-signed-in xuid, as a refused start.
  if (!gate::RetailMaxCaptured()) {
    p.report = StartReport{Start::kOffline, gate::kNoTablesText};
    p.online = false;
    p.number = 0;
    p.xuid = kNeverSignedInXuid;
    p.name.clear();
    {
      std::lock_guard<std::mutex> l(p.name_mu);
      p.pending_name.clear();
    }
    say("start: offline: " + p.report.text);
    p.start.store(int(Start::kOffline), std::memory_order_release);
    return p.report;
  }
  IdentityError error = IdentityError::kNone;
  Identity id = LoadOrCreateIdentity(file, &error);
  if (const std::optional<StartReport> refused = IdentityRefusal(error, file)) {
    p.report = *refused;
    p.online = false;
    p.number = 0;
    p.xuid = kNeverSignedInXuid;
    p.name.clear();
    {
      std::lock_guard<std::mutex> l(p.name_mu);
      p.pending_name.clear();  // Task 17 (R170): no name field after a refused start
    }
    say("start: refused: " + refused->text);
    p.start.store(int(Start::kRefusedToStart), std::memory_order_release);
    return p.report;
  }
  if (!p.client) p.client = new Client;
  ClientConfig config = ConfigFor(sw);
  if (p.reconnect_for_test) config.reconnect_ms = *p.reconnect_for_test;  // Task 14 test seam; never in the game
  {
    std::lock_guard<std::mutex> l(p.catalog_mu);
    config.initial_catalog = p.local_catalog_bytes;
  }
  config.on_promos = [](const wire::Promos& msg) {
    Process& proc = P();
    std::lock_guard<std::mutex> l(proc.promos_mu);
    proc.promos.ApplyServerPromos(msg);
  };
  config.on_economy_state = [log](const wire::EconomyState& wire_st) {
    std::optional<economy::State> parsed = economy::FromWire(wire_st);
    if (!parsed) {
      if (log) log("economy: invalid ECONOMY_STATE ignored");
      return;
    }
    Process& proc = P();
    {
      std::lock_guard<std::mutex> l(proc.economy_mu);
      proc.economy = std::move(*parsed);
      ++proc.economy_revision;
      proc.migration_in_flight = false;
    }
    proc.economy_cv.notify_all();
  };
  config.on_match_settled = [](const wire::MatchSettled& ms) {
    Process& proc = P();
    {
      std::lock_guard<std::mutex> l(proc.economy_mu);
      if (proc.economy && proc.economy->loaded) {
        if (ms.track == 0u) {
          proc.economy->gp_0e = ms.new_gp;
        } else if (ms.track == 1u) {
          proc.economy->gp_0f = ms.new_gp;
        }
        proc.economy->zack_cash = std::min<uint64_t>(ms.new_cash, economy::kMaxZackCash);
      }
    }
    std::lock_guard<std::mutex> l(proc.match_settled_mu);
    proc.match_settled.push_back(ms);
    if (proc.match_settled.size() > Client::kMaxPushes) proc.match_settled.pop_front();
  };
  WireFriendsCallbacks(config);
  p.local_conn_type.store(wire::kConnUnknown, std::memory_order_relaxed);
  config.detect_conn_type = [](uint32_t ipv4_host_order, uint16_t port) -> uint8_t {
    std::function<ConnType(uint32_t, uint16_t)> fn;
    {
      std::lock_guard<std::mutex> l(ConnDetectSeamMu());
      fn = ConnDetectSeamFn();
    }
    const ConnType t = fn ? fn(ipv4_host_order, port) : DetectConnTypeForServer(ipv4_host_order, port);
    const uint8_t v = static_cast<uint8_t>(t);
    const uint8_t clean = (v <= wire::kConnWifi) ? v : wire::kConnUnknown;
    P().local_conn_type.store(clean, std::memory_order_relaxed);
    return clean;
  };
  // Task 16a (R126): the unsent stats writes, loaded BEFORE the client's thread exists; the client sends them first
  if (!p.unsent) p.unsent = new Unsent(UnsentFile(user_data), log);
  const size_t kept = p.unsent->Load();
  say("stats: " + std::to_string(kept) + " unsent write(s) from an earlier run");
  // fix round 1 (F1): an earlier run's records are pending writes of their views until their ACKs
  for (const std::vector<uint8_t>& rec : p.unsent->All()) {
    if (const std::optional<wire::StatsWrite> w = wire::DecodeStatsWrite(rec)) {
      for (const wire::View& v : w->views) p.boards.WriteQueued(v.view_id);
    }
  }
  if (!p.watched) p.watched = new WatchedOutbox(p.unsent, &p.boards);
  config.outbox = p.watched;
  // Server limits Task 12 (design 5.4b, ruling SL-T12c): a first sign-in refused with code 3 leaves the client
  // retrying; its room-now WELCOME's number goes into the identity file, on the client's thread. The file is READ again
  // under name_mu (SetPendingName's leaf mutex, so a name saved meanwhile is kept) and a missing one is never created;
  // the line is built under the lock and logged after it. Nothing else of the process changes: the start, the hooks
  // and Report() stay offline for this run.
  config.on_room_now = [file, log](uint32_t number) {
    std::string line;
    {
      std::lock_guard<std::mutex> l(P().name_mu);
      std::optional<Identity> id = ReadIdentity(file, nullptr);  // never creates a missing file
      if (!id) {
        line = "identity: the number " + std::to_string(number) + " was not saved";
      } else if (id->number == number) {
        // the file already holds it: nothing written, no line
      } else {
        id->number = number;
        const bool saved = SaveIdentity(file, *id);
        line = "identity: the number " + std::to_string(number) + (saved ? " was saved" : " was not saved");
      }
    }
    if (!line.empty() && log) log(line);
  };
  const SignIn s = p.client->Start(config, id, log);
  p.report = ReportFor(s);
  p.name = id.name;
  {
    std::lock_guard<std::mutex> l(p.name_mu);
    p.pending_name = id.name;  // Task 17 (R170): the start's name until a save
  }
  if (p.report.start == Start::kOnline) {
    p.online = true;
    p.number = s.number;
    p.xuid = s.xuid;
    p.views.Seed(s.views);  // Task 16a (design 7.4, R124): the start-up reads are answered from the WELCOME's views
    if (id.number != s.number) {
      Identity saved = id;
      saved.number = s.number;
      if (!SaveIdentity(file, saved)) say("identity: the number " + std::to_string(s.number) + " was not saved");
    }
    say("start: online as " + p.name + " (player " + std::to_string(p.number) + ")");
    // Task 13 (R91), the kOnline branch only: the room carrier, to the server's room side at the address and port of
    // the TCP connection (R89). A carrier that does not start is its own one log line and the start stays kOnline (the
    // sign-in still serves stats and boards; Task 14 refuses room create/join without a running carrier).
    std::array<uint8_t, 4> ip{};
    uint16_t port = 0;
    if (!p.client->server_address(&ip, &port)) {
      say("carrier: not started: no server address");
    } else {
      CarrierConfig c;
      c.first_port = p.carrier_port_for_test ? *p.carrier_port_for_test : sw.rpo_udp_port;
      c.server = np::rules::Endpoint{ip, p.carrier_fail_for_test ? uint16_t(0) : port};
      c.number = s.number;
      // F4: the sign-in count BEFORE the ticket, so a re-sign-in between the two reads shows to Task 14 as a rise (at
      // worst one SetTicket with the ticket already in use, which the carrier ignores)
      p.carrier_signins = p.client->signins();
      c.udp_ticket = p.client->udp_ticket();
      c.allow_private = sw.rpo_allow_private;
      c.block_direct = sw.rpo_block_direct;  // Phase 6, Task 24b (F10): DOA4_RPO_BLOCK_DIRECT drops every DIRECT
      // Match-wait Task 5 (P5-1, D6): the network simulator's test switch (empty in the release build: rp_switch never
      // reads it there), and K read through SetMatchRepeats' atomic at every send
      c.sim = sw.rpo_sim;
      c.sim_seed = sw.rpo_sim_seed;
      g_sim_drop_end_acks.store(sw.rpo_sim_drop_end_acks, std::memory_order_relaxed);  // Task 8b, as the two above
      c.repeats = [] { return g_match_repeats.load(std::memory_order_relaxed); };
      c.on_ready = [](uint32_t from, std::span<const uint8_t> payload) {
        std::function<void(uint32_t, std::span<const uint8_t>)> sink;
        {
          std::lock_guard<std::mutex> l(g_ready_sink_mu);
          sink = g_ready_sink;
        }
        if (sink) sink(from, payload);
      };
      c.on_rb_cap = [](uint32_t from, std::span<const uint8_t> payload) {
        if (payload.size() >= 8 && payload.size() < 21 && payload[0] == 0xFFu && payload[1] == 0xB3u &&
            payload[2] == 0x52u && payload[3] == 1u && payload[4] <= 8u) {
          std::lock_guard<std::mutex> l(g_peer_rb_mu);
          g_peer_rb_windows[from] = payload[4];
        }
      };
      c.on_desync = [](uint32_t from, std::span<const uint8_t> payload) {
        const std::optional<desync::Check> check = desync::Parse(payload);
        if (!check) return;
        std::lock_guard<std::mutex> l(g_desync_mu);
        g_desync_in.emplace_back(from, *check);
        if (g_desync_in.size() > kDesyncInMax) g_desync_in.pop_front();
      };
      c.owns_sender = XuidIsOf;  // a member speaks for itself only
      p.carrier_loopback = ip[0] == 127;
      if (!p.carrier) p.carrier = new Carrier;
      p.carrier->Start(c, log);
    }
  } else {
    p.online = false;
    p.number = id.number;
    p.xuid = id.number != 0 ? XuidOf(id.number) : kNeverSignedInXuid;
    say("start: offline: " + p.report.text);
  }
  p.start.store(int(p.report.start), std::memory_order_release);
  return p.report;
}

std::optional<Start> Started() {
  const int s = P().start.load(std::memory_order_acquire);
  if (s < 0) return std::nullopt;
  return Start(s);
}

const StartReport& Report() { return P().report; }

bool Online() { return Started() == Start::kOnline && P().online; }

uint32_t Number() { return Started() ? P().number : 0; }

uint64_t Xuid() { return Started() ? P().xuid : kNeverSignedInXuid; }

const std::string& Name() {
  static const std::string kNone;
  return Started() ? P().name : kNone;
}

const Client* ProcessClient() { return Started() ? P().client : nullptr; }

namespace {

// The process's TabIn (TabLine, RestartOffer; the UI thread, every frame). `start` is read first and nothing else
// before a start: the other members are written by AtPostSetup before `start` is stored (release / acquire).
TabIn ProcessTabIn() {
  TabIn in;
  in.start = Started();
  if (!in.start) return in;
  const Process& p = P();
  in.report_text = p.report.text;
  in.name = p.name;
  in.number = p.number;
  if (p.client) {
    in.link = p.client->link();
    in.last_refuse = p.client->last_refuse();
  }
  in.room_now = p.client && p.client->room_now().has_value();  // server limits Task 12
  return in;
}

}  // namespace

std::string TabLine() { return TabLineFor(ProcessTabIn()); }

bool RestartOffer() {
  return RestartOfferShown(ProcessTabIn());
}

// Task 17 (R169, R170): the player name field. identity_file is read only after Started() has a value (it was written
// before `start` was stored, release / acquire).
std::string PendingName() {
  Process& p = P();
  std::lock_guard<std::mutex> l(p.name_mu);
  return p.pending_name;
}

NameSet SetPendingName(std::string_view typed) {
  if (!TypedName(typed)) return NameSet::kInvalid;  // (1) case kept, no SanitiseName: saved byte for byte or refused
  if (!Answers(Started())) return NameSet::kCannotSave;  // (2) no start, or a refused one: the file is never touched
  Process& p = P();
  std::lock_guard<std::mutex> l(p.name_mu);
  std::optional<Identity> id = ReadIdentity(p.identity_file, nullptr);  // (3) never creates a missing file
  if (!id) return NameSet::kCannotSave;
  id->name = std::string(typed);  // (4) seed and number as the file holds them
  if (!SaveIdentity(p.identity_file, *id)) return NameSet::kCannotSave;
  p.pending_name = std::string(typed);
  return NameSet::kSaved;
}

void NoteSigninUi() {
  if (Started() != Start::kOffline) return;
  P().notices_asked.fetch_add(1, std::memory_order_acq_rel);
}

bool TakeNotice(std::string* text) {
  Process& p = P();
  const uint32_t asked = p.notices_asked.load(std::memory_order_acquire);
  if (p.notices_taken.load(std::memory_order_relaxed) == asked) return false;
  p.notices_taken.store(asked, std::memory_order_relaxed);  // calls made before this tick: one notice
  if (text) *text = p.report.text;
  return true;
}

void SetCarrierPortForTest(uint16_t first_port) { P().carrier_port_for_test = first_port; }

void SetCarrierFailForTest(bool fail) { P().carrier_fail_for_test = fail; }

bool CarrierRunning() { return Started() && P().carrier && P().carrier->Running(); }

uint16_t CarrierPublicPort() {
  if (!CarrierRunning() || P().carrier_loopback) return 0;
  return P().carrier->port();
}

uint32_t CarrierSigninsAtStart() { return Started() ? P().carrier_signins : 0; }

void ResetForTest() {
  Process& p = P();
  if (p.carrier) {  // before the client: the carrier's log may share the test's sink
    p.carrier->Stop();
    delete p.carrier;
    p.carrier = nullptr;
  }
  if (p.client) {
    p.client->Stop();
    delete p.client;
    p.client = nullptr;
  }
  delete p.watched;  // fix round 1 (F1): the wrapper of `unsent`, after the client's thread ended
  p.watched = nullptr;
  delete p.unsent;  // Task 16a: after the client's thread ended (it is the file's only user)
  p.unsent = nullptr;
  p.views.Clear();
  {
    std::lock_guard<std::mutex> l(p.stats_mu);
    p.stats_count = {};
  }
  p.start.store(-1, std::memory_order_release);
  p.carrier_loopback = false;
  p.carrier_signins = 0;
  p.report = {};
  p.online = false;
  p.number = 0;
  p.xuid = kNeverSignedInXuid;
  p.name.clear();
  p.identity_file.clear();  // Task 17
  {
    std::lock_guard<std::mutex> l(p.name_mu);
    p.pending_name.clear();
  }
  {
    std::lock_guard<std::mutex> l(p.catalog_mu);
    p.local_catalog_index.reset();
    p.local_catalog_bytes.clear();
  }
  ResetEconomyAndMatchState(p);
  p.local_conn_type.store(wire::kConnUnknown, std::memory_order_relaxed);
  g_create_max_ping.store(0, std::memory_order_relaxed);
  g_create_alpha152.store(false, std::memory_order_relaxed);
  g_suppress_stats_write.store(false, std::memory_order_release);
  p.log = nullptr;
  p.notices_asked.store(0);
  p.notices_taken.store(0);
  g_match_repeats.store(4);  // match-wait Task 8a m6: the four values' start
  g_match_block.store(nullptr);
  g_nonmember_inputs.store(0);
  g_match_guard_on.store(false);
  g_sim_drop_end_acks.store(false);  // Task 8b
  {
    std::lock_guard<std::mutex> l(g_ready_sink_mu);
    g_ready_sink = {};
  }
  {
    std::lock_guard<std::mutex> l(g_peer_rb_mu);
    g_peer_rb_windows.clear();
  }
  g_local_rb_window.store(0, std::memory_order_relaxed);
  ClearDesync();
  ClearReplay();
  {
    std::lock_guard<std::mutex> l(g_end_ack_mu);
    g_end_ack_dropper = {};
    g_end_keep.Clear();
  }
  ResetRoomsForTest();
  ResetBoardsForTest();
  ResetFriendsForTest();
}

// ======== Rooms through the server (Task 14; rpo_live.h) ========

namespace {

const char* TypeName(uint8_t type) {
  switch (type) {
    case wire::kTypeRoomCreate: return "create";
    case wire::kTypeRoomClaim: return "claim";
    case wire::kTypeRoomSearch: return "search";
    case wire::kTypeRoomJoin: return "join";
    default: return "?";
  }
}

std::string Hex32(uint32_t v) {
  static const char kHex[] = "0123456789abcdef";
  std::string s(8, '0');
  for (int i = 7; i >= 0; --i, v >>= 4) s[size_t(i)] = kHex[v & 0xF];
  return s;
}

// a reached b: the signed 32-bit difference, so the clock may wrap
bool Reached(uint32_t now, uint32_t at) { return int32_t(now - at) >= 0; }
uint32_t Since(uint32_t now, uint32_t then) { return int32_t(now - then) > 0 ? now - then : 0; }

}  // namespace

wire::Sid SidBytes(uint64_t sid) {
  wire::Sid b{};
  for (int i = 0; i < 8; ++i) b[size_t(i)] = uint8_t(sid >> (56 - 8 * i));
  return b;
}

uint64_t SidValue(const wire::Sid& sid) {
  uint64_t v = 0;
  for (uint8_t b : sid) v = v << 8 | b;
  return v;
}

bool RecordFollowsMeetRules(const rp::meet::Record& record) {
  if (record.size() > rp::meet::kMaxKeys) return false;
  for (const auto& [k, v] : record) {
    if (k.empty() || k.size() > rp::meet::kMaxKeyLength || k[0] == '_') return false;
    for (char c : k) {
      if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    if (v.size() > rp::meet::kMaxValueLength) return false;
    for (char c : v) {
      const unsigned char u = static_cast<unsigned char>(c);
      if (u < 0x20 || u > 0x7E) return false;
    }
  }
  return true;
}

bool MayAskAgain(const rp::async::Request& r, bool message_asks) {
  return message_asks && r.held == 0 && r.retries < rp::async::kMaxRetries;
}

uint64_t OwnXuid(bool online, int copy_index) { return online ? Xuid() : rp::Xuid(copy_index); }

bool IsOwnUser(uint32_t user_index, uint64_t xuid, bool online, int copy_index) {
  return xuid != 0 ? xuid == OwnXuid(online, copy_index) : user_index == 0;
}

std::optional<uint8_t> ReportTypeFor(uint32_t message) {
  switch (message) {
    case 0x000B0011: return wire::kTypeRoomDelete;
    case 0x000B0013: return wire::kTypeRoomLeave;
    case 0x000B0014: return wire::kTypeRoomStart;
    case 0x000B0015: return wire::kTypeRoomEnd;
    default: return std::nullopt;
  }
}

namespace {

struct Held {
  enum class ClaimStage { kNone, kClaiming, kWaitRetry, kFallback };
  enum class JoinStage { kNone, kPlainJoin, kProbeReq, kProbing, kJoinPing };
  uint8_t type = 0;  // the request's wire type
  uint32_t call_ms = 0;
  uint32_t hold_ms = kHoldMs;
  uint32_t sub_call_ms = 0;  // timestamp of the latest submitted wire ticket (used by Step 7 expiry)
  uint32_t max_gap = 0;
  uint64_t sid = 0;  // create, claim (updated to fallback_sid on fallback), join
  // a create/claim's room, kept for the heartbeat's re-create and fallback
  rp::meet::Record record;
  std::vector<uint8_t> qos;
  uint8_t pub = 0, priv = 0;
  // BeginGameCreate
  bool game_create = false, host = false;
  uint64_t nonce = 0;
  // ROOM_CLAIM state machine
  uint64_t claim_orig_sid = 0;
  uint64_t fallback_sid = 0;
  uint32_t sub_ticket = 0;  // non-zero iff currently live and untaken in Client
  uint32_t retry_at = 0;
  uint64_t last_attempt_members_gen = 0;
  ClaimStage claim_stage = ClaimStage::kNone;
  bool claim_done = false;
  bool left_previous = false;
  uint32_t claim_result = kRefusedResult;
  wire::Token claim_token{};
  // ROOM_JOIN pre-join probe state machine
  JoinStage join_stage = JoinStage::kNone;
  uint16_t max_ping_ms = 0;
  wire::Token probe_token{};
  uint16_t last_rtt_ms = PreJoinProbePlanner::kInvalidRttMs;
  uint8_t probe_retries = 0;
  bool join_done = false;
  bool invited = false;
  std::optional<JoinRefusal> refusal;
  uint32_t join_result = kRefusedResult;
  wire::Token join_token{};
  // abandoned: past kExpireMs from sub_call_ms (a reply then is expired)
  bool expired = false;
};

struct Background {  // a heartbeat's or a re-join's ticket, Taken at every OnFrame
  uint8_t type = 0;
  uint64_t sid = 0;
};

// Strict leaf mutex for multi-step ROOM_CLAIM readiness (R83(d): Ready() runs under State::mu and never takes
// Rooms::mu; lock order is State::mu -> claim_gate_mu and Rooms::mu -> claim_gate_mu; nothing is called under it).
struct ClaimGate {
  std::mutex mu;
  std::map<uint32_t, bool> ready;
};
ClaimGate& CG() {
  static ClaimGate* g = new ClaimGate;
  return *g;
}
void SetClaimReady(uint32_t ticket, bool val) {
  std::lock_guard<std::mutex> l(CG().mu);
  CG().ready[ticket] = val;
}
void EraseClaimReady(uint32_t ticket) {
  std::lock_guard<std::mutex> l(CG().mu);
  CG().ready.erase(ticket);
}
bool HasHost(const wire::Members& m) {
  for (const wire::Member& x : m.members) {
    if ((x.flags & 1u) != 0) return true;
  }
  return false;
}

struct Rooms {
  // guards everything below. Held across the client's and the carrier's short-locked calls (Submit, Post, Take,
  // TakeMembers, Carrier::SetRoom / ClearRoom / SetTicket, which queue data and set an event); none of those takes the
  // rooms mutex, State::mu or the request queue's lock, so the order rooms -> client / carrier is never reversed
  std::mutex mu;
  std::map<uint32_t, Held> held, abandoned;
  std::map<uint32_t, Background> background;
  uint64_t sid = 0;  // the game's current sid (0 = none)
  bool hosting = false, member = false;
  Held room;  // the hosted room's create (record, QoS data, slots)
  wire::Token token{};
  uint32_t last_heartbeat = 0;
  bool rejoin = false, rejoin_now = false;
  uint32_t rejoin_last = 0, rejoin_ticket = 0;
  std::optional<wire::Members> members;  // the current sid's latest MEMBERS, names sanitised
  uint64_t members_gen = 0;              // incremented on each accepted MEMBERS push for r.sid
  bool signins_known = false;
  uint32_t signins_seen = 0;
  std::optional<uint32_t> rtt_sent;
  uint32_t rtt_sent_ms = 0;
  struct RecentRtt {
    uint32_t ms = 0;
    uint32_t seen_ms = 0;
  };
  std::map<uint32_t, RecentRtt> recent_rtt;
  std::optional<uint32_t> last_frame;
  std::map<uint64_t, ListedRoom> listed;
  RoomCounters counters;
  // R106: the last end-of-room report posted (a delete, or a non-host's leave), re-posted once at the next sign-in rise
  // within kRepostMs (Client::Post drops a request while the link is down)
  struct EndReport {
    uint8_t type = 0;
    uint64_t sid = 0;
    uint32_t at = 0;
  };
  std::optional<EndReport> last_end;
  // R107: the latest held create or join that finished with success; nothing clears it on delivery (only
  // UndeliveredCreate for its ticket, and a newer success replaces it). Client tickets are unique per process, so a
  // stale entry never matches a later ticket
  struct Success {
    uint32_t ticket = 0;
    uint8_t type = 0;
    uint64_t sid = 0;
  };
  std::optional<Success> last_success;
  // Task 15: the QoS data the last heartbeat (or the create) carried; OnFrame step 5 sends a heartbeat at once when the
  // hosted room's kept data (room.qos) differs from it
  std::vector<uint8_t> qos_sent;
  // Task 15 (R110 (b)): the joined sid's entry of the latest ROOM_LIST, copied at FinishJoin's success; cleared when that
  // room ends (EndRoomLocked), so a later search does not drop it
  std::optional<std::pair<uint64_t, ListedRoom>> joined;
  // Task 26 I1 (rulings P6-R28, P6-R32): the sid that turned the costume gate on and how (host at "create ok", member at
  // "join ok"), set by GateOnLocked and cleared (0) by GateOffLocked. Report turns the gate off for a leave or delete of
  // this sid even after a create or join of another sid moved `sid` away, except a leave while gate_host (R105)
  uint64_t gate_sid = 0;
  bool gate_host = false;
  // Custom costumes: decoded remote peer catalogs scoped to current `sid`, plus once-per-peer bad-catalog log guard.
  std::map<uint32_t, catalog::Catalog> member_catalogs;
  std::set<uint32_t> bad_catalog_logged;
  // Friends/presence: current room capacity (pub+priv or listed total) and active-match flag (ROOM_START/ROOM_END).
  uint32_t room_cap = 0;
  bool in_match = false;
  // Alpha-152 room flag: true while hosting or a member of a room with rpo_alpha152="1".
  bool current_room_alpha152 = false;
  // Feature 1: xuid -> ConnType decoded from the current room's MEMBERS flags bits 1..2.
  std::map<uint64_t, ConnType> member_conn_types;
  // One-shot reason of a refused join (TakeJoinRefusal).
  std::optional<JoinRefusal> pending_join_refusal;
};

Rooms& RM() {
  static Rooms* r = new Rooms;  // never destroyed, like Process
  return *r;
}

std::mutex& ClockMu() {
  static std::mutex* m = new std::mutex;
  return *m;
}
std::function<uint32_t()>& ClockFn() {
  static std::function<uint32_t()>* f = new std::function<uint32_t()>;
  return *f;
}
uint32_t Now() {
  std::function<uint32_t()> f;
  {
    std::lock_guard<std::mutex> l(ClockMu());
    f = ClockFn();
  }
  return f ? f() : rp::async::NowMs();
}

// The client of an ONLINE start only: an offline start's client never signed in and is never asked (R87).
Client* TheClient() { return Online() ? P().client : nullptr; }
Carrier* TheCarrier() { return CarrierRunning() ? P().carrier : nullptr; }

void Say(const std::vector<std::string>& lines) {
  const Log& log = P().log;
  if (!log) return;
  for (const std::string& l : lines) log(l);
}

std::string HeldLine(const Held& h, uint32_t now) {
  return std::string("rooms: held ") + TypeName(h.type) + " " + std::to_string(Since(now, h.call_ms)) + " max gap " +
         std::to_string(h.max_gap);
}

// True when any held ROOM_CLAIM originated from `sid` (covers kClaiming, kWaitRetry, and kFallback). Under mu.
bool HasHeldClaimLocked(const Rooms& r, uint64_t sid) {
  if (sid == 0) return false;
  for (const auto& [t, h] : r.held) {
    if (h.type == wire::kTypeRoomClaim && h.claim_orig_sid == sid) return true;
  }
  return false;
}

// The current sid ends (a failed Finish, an Abandon, a leave or a delete). Under mu.
void EndRoomLocked(Rooms& r, uint64_t sid) {
  if (sid == 0 || r.sid != sid) return;
  r.sid = 0;
  r.hosting = r.member = false;
  r.rejoin = r.rejoin_now = false;
  r.members.reset();
  r.member_conn_types.clear();
  r.member_catalogs.clear();
  r.bad_catalog_logged.clear();
  r.joined.reset();  // Task 15
  r.room_cap = 0;
  r.in_match = false;
  r.current_room_alpha152 = false;
  {
    std::lock_guard<std::mutex> l(g_peer_rb_mu);
    g_peer_rb_windows.clear();
  }
  ClearDesync();
  ClearReplay();
}

// Task 21 (rpo_costume_gate.h): the gate's events, each under mu (fix round 2, review F3: so a leave or delete of the
// sid cannot land between a success and its store) and each with one line (F4), said by the caller after mu:
//   gate: retail only on (<create ok|join ok>, room <sid, 16 hex digits>)
//   gate: retail only off (<leave|delete|undelivered create|undelivered join>, room <sid>)
// with "; it was on" / "; it was off" before the ")" when the event did not change the flag.
std::string SidHex(uint64_t sid) { return Hex32(uint32_t(sid >> 32)) + Hex32(uint32_t(sid)); }
// Task 26 I1 (P6-R28, P6-R32): each also keeps Rooms::gate_sid / gate_host (on: the sid and kind; off: cleared).
void GateOnLocked(Rooms& r, const char* cause, uint64_t sid, bool host, std::vector<std::string>& lines) {
  const bool was = gate::RetailOnly();
  gate::OnRoomEntered(r.current_room_alpha152);
  r.gate_sid = sid;
  r.gate_host = host;
  lines.push_back(std::string("gate: retail only on (") + cause + ", room " + SidHex(sid) + (was ? "; it was on)" : ")"));
}
void GateOffLocked(Rooms& r, const char* cause, uint64_t sid, std::vector<std::string>& lines) {
  const bool was = gate::RetailOnly();
  gate::OnRoomLeft();
  r.gate_sid = 0;
  r.gate_host = false;
  lines.push_back(std::string("gate: retail only off (") + cause + ", room " + SidHex(sid) + (was ? ")" : "; it was off)"));
}

// The pushes (OnFrame steps 3 and 4, and FinishJoin, PR-14b). Under mu.
// Step 3a drains MEMBER_CATALOG strictly before Step 3b drains MEMBERS so newly arrived peer catalogs are cached
// before MEMBERS exposes those peers to the game/carrier.
void DrainPushesLocked(Rooms& r, Client& c, std::vector<std::string>& lines) {
  const uint32_t own = Number();
  wire::MemberCatalog mc;
  while (c.TakeMemberCatalog(&mc)) {
    if (r.sid == 0 || SidValue(mc.sid) != r.sid) {
      ++r.counters.catalogs_dropped;
      continue;
    }
    if (mc.number == 0 || mc.number == own) continue;
    if (mc.catalog.empty()) {
      r.member_catalogs.erase(mc.number);
      continue;
    }
    std::optional<catalog::Catalog> decoded = catalog::Decode(mc.catalog);
    if (!decoded) {
      r.member_catalogs.erase(mc.number);
      ++r.counters.catalogs_bad;
      if (r.bad_catalog_logged.size() < 64 && r.bad_catalog_logged.insert(mc.number).second) {
        lines.push_back("rooms: bad catalog from player " + std::to_string(mc.number));
      }
      continue;
    }
    if (decoded->entries.empty()) {
      r.member_catalogs.erase(mc.number);
    } else if (r.member_catalogs.contains(mc.number) || r.member_catalogs.size() < 64) {
      r.member_catalogs[mc.number] = std::move(*decoded);
    }
  }
  std::set<uint32_t> seen_members;
  if (r.members) {
    for (const wire::Member& x : r.members->members) seen_members.insert(x.number);
  }
  bool accepted_members = false;
  wire::Members m;
  while (c.TakeMembers(&m)) {
    for (wire::Member& x : m.members) x.name = SanitiseName(x.name);
    if (r.sid == 0 || SidValue(m.sid) != r.sid) {
      ++r.counters.members_dropped;
      continue;
    }
    r.token = m.token;
    r.members = m;
    r.member_conn_types.clear();
    for (const wire::Member& x : m.members) {
      if (x.xuid != 0) r.member_conn_types[x.xuid] = ConnTypeFromMemberFlags(x.flags);
    }
    ++r.members_gen;
    accepted_members = true;
    for (const wire::Member& x : m.members) seen_members.insert(x.number);
    if (Carrier* k = TheCarrier()) k->SetRoom(m);
    std::string numbers;
    for (const wire::Member& x : m.members) numbers += (numbers.empty() ? "" : ",") + std::to_string(x.number);
    lines.push_back("rooms: members " + std::to_string(m.members.size()) + " (players " + numbers + ")");
  }
  if (accepted_members && r.members) {
    for (auto it = r.member_catalogs.begin(); it != r.member_catalogs.end();) {
      // Only prune a member that was previously seen in MEMBERS (either before this drain or in an earlier snapshot
      // in this drain) and is now absent from the latest MEMBERS — never prune a newly arriving peer whose
      // MEMBER_CATALOG landed ahead of its first MEMBERS across a TCP split.
      if (!seen_members.contains(it->first)) {
        ++it;
        continue;
      }
      const bool present = std::any_of(r.members->members.begin(), r.members->members.end(),
                                       [num = it->first](const wire::Member& x) { return x.number == num; });
      if (!present) {
        it = r.member_catalogs.erase(it);
      } else {
        ++it;
      }
    }
  }
  wire::RoomGone g;
  while (c.TakeRoomGone(&g)) {
    ++r.counters.rooms_gone;
    const uint32_t low = uint32_t(g.sid[4]) << 24 | uint32_t(g.sid[5]) << 16 | uint32_t(g.sid[6]) << 8 | g.sid[7];
    lines.push_back("rooms: room gone " + Hex32(low) + " reason " + std::to_string(g.reason));
    // review L1: the room expired (reason 1; the host may re-create it, Review Focus 4) while the game is a member of
    // it: the re-join (OnFrame step 6) retries until the server answers status 0, 4 or 5. Reason 2 (the host deleted
    // it) starts nothing.
    if (g.reason == 1 && r.sid != 0 && SidValue(g.sid) == r.sid && r.member && !r.hosting) {
      r.rejoin = true;
      r.rejoin_now = true;
    } else if (g.reason != 1 && r.sid != 0 && SidValue(g.sid) == r.sid) {
      r.current_room_alpha152 = false;
    }
  }
}

// A held request taken from `held` with no reply yet: kept as abandoned. Under mu.
void AbandonLocked(Rooms& r, uint32_t ticket, Held h) {
  if (h.type != wire::kTypeRoomSearch) EndRoomLocked(r, h.sid);
  r.abandoned[ticket] = std::move(h);
}

// Takes `ticket`'s reply: kWaiting, kFailed or kReply with type and body. Client::Take takes the client's mutex only and
// calls nothing back, so it is called under the rooms mutex (rooms -> client is the only order between the two).
Client::Poll TakeReply(Client& c, uint32_t ticket, uint8_t* type, std::vector<uint8_t>* body) {
  return c.Take(ticket, type, body);
}

// Release plan Task 3 (S2): the room-started hook, behind its own mutex; nothing else is ever taken under it.
std::mutex& RoomHookMu() {
  static std::mutex m;
  return m;
}
std::function<void()>& RoomHook() {
  static std::function<void()> f;
  return f;
}
// Called by BeginCreate / BeginJoin after the rooms mutex is released: the hook is copied under its mutex and called
// with no lock held. So SetRoomStartedHook({}) stops new copies only: no new copy of the hook is taken after it
// returns; a copy already taken on a guest thread may still post once (final review M2).
void RunRoomStartedHook() {
  std::function<void()> hook;
  {
    std::lock_guard<std::mutex> l(RoomHookMu());
    hook = RoomHook();
  }
  if (hook) hook();
}

}  // namespace

void SetRoomStartedHook(std::function<void()> hook) {
  std::lock_guard<std::mutex> l(RoomHookMu());
  RoomHook() = std::move(hook);
}

void ResetRoomsForTest() {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  r.held.clear();
  r.abandoned.clear();
  r.background.clear();
  r.sid = 0;
  r.hosting = r.member = false;
  r.room = Held{};
  r.token = {};
  r.last_heartbeat = 0;
  r.rejoin = r.rejoin_now = false;
  r.rejoin_last = r.rejoin_ticket = 0;
  r.members.reset();
  r.member_conn_types.clear();
  r.pending_join_refusal.reset();
  r.members_gen = 0;
  r.signins_known = false;
  r.signins_seen = 0;
  r.rtt_sent.reset();
  r.rtt_sent_ms = 0;
  r.recent_rtt.clear();
  r.last_frame.reset();
  r.listed.clear();
  r.counters = {};
  r.last_end.reset();
  r.last_success.reset();
  r.qos_sent.clear();
  r.joined.reset();
  r.gate_sid = 0;  // Task 26 I1
  r.gate_host = false;
  r.member_catalogs.clear();
  r.bad_catalog_logged.clear();
  r.room_cap = 0;
  r.in_match = false;
  r.current_room_alpha152 = false;
  {
    std::lock_guard<std::mutex> gl(CG().mu);
    CG().ready.clear();
  }
}

void SetClockForTest(std::function<uint32_t()> now_ms) {
  std::lock_guard<std::mutex> l(ClockMu());
  ClockFn() = std::move(now_ms);
}

void SetReconnectForTest(std::optional<std::array<uint32_t, 4>> reconnect_ms) {
  P().reconnect_for_test = reconnect_ms;
}

// The Max Ping of a room we are or were just in, 0 for none. The caller holds r.mu.
static uint16_t RoomMaxPingLocked(const Rooms& r, uint64_t sid) {
  if (r.joined && r.joined->first == sid) return r.joined->second.room_max_ping_ms;
  if (r.hosting && r.sid == sid) return ReadRecordMaxPing(r.room.record);
  const auto it = r.listed.find(sid);
  return it != r.listed.end() ? it->second.room_max_ping_ms : uint16_t{0};
}

// Whether a room we are or were just in enables Alpha-152. The caller holds r.mu.
static bool RoomAlpha152Locked(const Rooms& r, uint64_t sid) {
  if (r.joined && r.joined->first == sid) return r.joined->second.alpha152;
  if (r.hosting && r.sid == sid) return ReadRecordAlpha152(r.room.record);
  if (r.sid == sid && r.current_room_alpha152) return true;
  const auto it = r.listed.find(sid);
  return it != r.listed.end() && it->second.alpha152;
}

uint32_t BeginCreate(uint64_t sid, const rp::meet::Record& record, std::span<const uint8_t> qos, uint8_t pub,
                     uint8_t priv) {
  Client* c = TheClient();
  if (!c || !CarrierRunning()) return 0;  // R91: no room without the carrier; R87: never success with no server
  rp::meet::Record rec = record;
  WriteRecordMaxPing(&rec, CreateMaxPing());
  WriteRecordAlpha152(&rec, CreateAlpha152());
  wire::RoomCreate m;
  m.sid = SidBytes(sid);
  m.public_slots = pub;
  m.private_slots = priv;
  m.record = wire::EncodeRecord(rec);
  m.qos.assign(qos.begin(), qos.end());
  if (m.record.empty()) return 0;
  const std::vector<uint8_t> body = wire::Encode(m);
  if (body.empty()) return 0;
  const uint32_t now = Now();
  const uint32_t t = c->Submit(wire::kTypeRoomCreate, body);
  if (t == 0) return 0;
  Rooms& r = RM();
  bool fire = false;  // release plan Task 3 (S2): the sid moves from 0 to non-zero; the hook runs after mu
  {
    std::lock_guard<std::mutex> l(r.mu);
    Held h;
    h.type = wire::kTypeRoomCreate;
    h.call_ms = now;
    h.sub_call_ms = now;
    h.sid = sid;
    h.record = std::move(rec);
    h.qos = m.qos;
    h.pub = pub;
    h.priv = priv;
    r.held[t] = std::move(h);
    if (r.sid != sid) {
      r.members.reset();
      r.member_conn_types.clear();
      r.member_catalogs.clear();
      r.bad_catalog_logged.clear();
    }
    fire = r.sid == 0 && sid != 0;
    r.sid = sid;
    r.hosting = r.member = false;
    r.rejoin = r.rejoin_now = false;
    r.current_room_alpha152 = false;
  }
  if (fire) RunRoomStartedHook();
  return t;
}

uint32_t BeginClaim(uint64_t sid, uint64_t fallback_sid, const rp::meet::Record& game_record,
                    std::span<const uint8_t> qos, uint8_t pub, uint8_t priv) {
  Client* c = TheClient();
  if (!c || !CarrierRunning() || sid == 0 || fallback_sid == 0) return 0;
  // The room keeps the Max Ping and Alpha-152 flag its first host gave it. The server does that for a claim it grants;
  // the fallback create and a re-create after a server restart carry only this record.
  rp::meet::Record record = game_record;
  {
    Rooms& r = RM();
    std::lock_guard<std::mutex> l(r.mu);
    WriteRecordMaxPing(&record, RoomMaxPingLocked(r, sid));
    WriteRecordAlpha152(&record, RoomAlpha152Locked(r, sid));
  }
  wire::RoomClaim m;
  m.sid = SidBytes(sid);
  m.public_slots = pub;
  m.private_slots = priv;
  m.record = wire::EncodeRecord(record);
  m.qos.assign(qos.begin(), qos.end());
  if (m.record.empty()) return 0;
  const std::vector<uint8_t> body = wire::Encode(m);
  if (body.empty()) return 0;
  const uint32_t now = Now();
  const uint32_t t = c->Submit(wire::kTypeRoomClaim, body);
  if (t == 0) return 0;
  Rooms& r = RM();
  {
    std::lock_guard<std::mutex> l(r.mu);
    Held h;
    h.type = wire::kTypeRoomClaim;
    h.call_ms = now;
    h.sub_call_ms = now;
    h.sid = sid;
    h.claim_orig_sid = sid;
    h.fallback_sid = fallback_sid;
    h.sub_ticket = t;
    h.last_attempt_members_gen = r.members_gen;
    h.claim_stage = Held::ClaimStage::kClaiming;
    h.record = record;
    h.qos = m.qos;
    h.pub = pub;
    h.priv = priv;
    r.held[t] = std::move(h);
    ++r.counters.claims;
    SetClaimReady(t, false);
  }
  return t;
}

uint32_t BeginSearch() {
  TakeJoinRefusal();  // one nobody read belongs to what the player did before
  Client* c = TheClient();
  if (!c) return 0;
  const std::vector<uint8_t> body = wire::Encode(wire::RoomSearch{uint8_t(kMaxRooms)});
  const uint32_t now = Now();
  const uint32_t t = c->Submit(wire::kTypeRoomSearch, body);
  if (t == 0) return 0;
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  Held h;
  h.type = wire::kTypeRoomSearch;
  h.call_ms = now;
  h.sub_call_ms = now;
  r.held[t] = std::move(h);
  return t;
}

uint32_t BeginJoin(uint64_t sid) {
  TakeJoinRefusal();
  Client* c = TheClient();
  if (!c || !CarrierRunning() || sid == 0) return 0;  // R91
  const uint32_t now = Now();
  // Consume any fresh Friends preflight result before locking RM().mu (never nest FR().mu and RM().mu).
  const std::optional<StashedPreflight> stashed = TakeStashedPreflight(sid, now);
  uint16_t cached_max_ping = 0;
  bool invited = InvitedTo(sid);
  if (!stashed) {
    Rooms& r = RM();
    std::lock_guard<std::mutex> l(r.mu);
    if (const auto it = r.listed.find(sid); it != r.listed.end()) {
      cached_max_ping = it->second.max_ping_ms;
      invited = invited || it->second.invited;
    }
  }
  uint32_t t = 0;
  Held::JoinStage stage = Held::JoinStage::kPlainJoin;
  uint32_t hold_ms = kHoldMs;
  if (stashed) {
    const std::vector<uint8_t> body =
        wire::Encode(wire::RoomJoinPing{SidBytes(sid), stashed->probe_token, stashed->measured_rtt_ms, stashed->path});
    if (body.empty()) return 0;
    t = c->Submit(wire::kTypeRoomJoinPing, body);
    stage = Held::JoinStage::kJoinPing;
    hold_ms = kHoldMs + kProbeHoldExtraMs;
  } else if (cached_max_ping > 0) {
    const std::vector<uint8_t> body = wire::Encode(wire::RoomProbeReq{SidBytes(sid)});
    if (body.empty()) return 0;
    t = c->Submit(wire::kTypeRoomProbeReq, body);
    stage = Held::JoinStage::kProbeReq;
    hold_ms = kHoldMs + kProbeHoldExtraMs;
  } else {
    const std::vector<uint8_t> body = wire::Encode(wire::RoomJoin{SidBytes(sid)});
    if (body.empty()) return 0;
    t = c->Submit(wire::kTypeRoomJoin, body);
    stage = Held::JoinStage::kPlainJoin;
    hold_ms = kHoldMs;
  }
  if (t == 0) return 0;
  Rooms& r = RM();
  bool fire = false;  // release plan Task 3 (S2): the sid moves from 0 to non-zero; the hook runs after mu
  {
    std::lock_guard<std::mutex> l(r.mu);
    Held h;
    h.type = wire::kTypeRoomJoin;
    h.call_ms = now;
    h.hold_ms = hold_ms;
    h.sub_call_ms = now;
    h.sid = sid;
    h.sub_ticket = t;
    h.join_stage = stage;
    h.invited = invited;
    if (stashed) {
      h.max_ping_ms = stashed->max_ping_ms;
      h.probe_token = stashed->probe_token;
      h.last_rtt_ms = stashed->measured_rtt_ms;
    } else {
      h.max_ping_ms = cached_max_ping;
    }
    r.held[t] = std::move(h);
    if (stage != Held::JoinStage::kPlainJoin) SetClaimReady(t, false);
    if (r.sid != sid) {
      r.members.reset();
      r.member_conn_types.clear();
      r.member_catalogs.clear();
      r.bad_catalog_logged.clear();
    }
    fire = r.sid == 0;  // sid != 0 (checked above)
    r.sid = sid;
    r.hosting = r.member = false;
    r.rejoin = r.rejoin_now = false;
    r.current_room_alpha152 = false;
  }
  if (fire) RunRoomStartedHook();
  return t;
}

uint32_t HeldUntil(uint32_t ticket) {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  const auto it = r.held.find(ticket);
  return it == r.held.end() ? 0 : it->second.call_ms + it->second.hold_ms;
}

bool Ready(uint32_t ticket) {
  uint32_t plain_join_sub = 0;
  {
    Rooms& r = RM();
    std::lock_guard<std::mutex> l(r.mu);
    {
      std::lock_guard<std::mutex> gl(CG().mu);
      if (const auto it = CG().ready.find(ticket); it != CG().ready.end()) return it->second;
    }
    if (const auto it = r.held.find(ticket);
        it != r.held.end() && it->second.type == wire::kTypeRoomJoin && !it->second.join_done &&
        it->second.join_stage == Held::JoinStage::kPlainJoin && it->second.probe_retries < 1) {
      plain_join_sub = it->second.sub_ticket;
    }
  }
  const Client* c = Online() ? P().client : nullptr;  // R83(d): State::mu -> RM().mu -> CG().mu; never nested with Client::mu_
  if (!c) return false;
  const uint32_t check_ticket = plain_join_sub != 0 ? plain_join_sub : ticket;
  if (!c->Ready(check_ticket)) return false;
  if (plain_join_sub != 0) {
    uint8_t rtype = 0;
    if (c->PeekReplyStatus(plain_join_sub, &rtype) == wire::kStatusProbeRequired && rtype == wire::kTypeRoomJoined) {
      return false;
    }
  }
  return true;
}

uint32_t FinishCreate(uint32_t ticket) {
  Client* c = TheClient();
  Rooms& r = RM();
  const uint32_t now = Now();
  std::vector<std::string> lines;
  uint32_t result = kRefusedResult;
  {
    std::lock_guard<std::mutex> l(r.mu);
    const auto it = r.held.find(ticket);
    if (it == r.held.end() || it->second.type != wire::kTypeRoomCreate || !c) return kRefusedResult;
    Held h = std::move(it->second);
    r.held.erase(it);
    lines.push_back(HeldLine(h, now));
    uint8_t type = 0;
    std::vector<uint8_t> body;
    const Client::Poll p = TakeReply(*c, ticket, &type, &body);
    if (p == Client::Poll::kWaiting) {
      AbandonLocked(r, ticket, std::move(h));
    } else {
      const std::optional<wire::RoomCreated> m =
          p == Client::Poll::kReply && type == wire::kTypeRoomCreated ? wire::DecodeRoomCreated(body) : std::nullopt;
      if (m && m->status == 0 && r.sid == h.sid) {
        r.hosting = true;
        r.member = false;
        r.token = m->token;
        r.last_heartbeat = now;
        r.last_success = Rooms::Success{ticket, wire::kTypeRoomCreate, h.sid};  // R107: the latest success
        r.room = std::move(h);
        r.qos_sent = r.room.qos;  // Task 15: what the create carried
        r.joined.reset();
        r.room_cap = uint32_t(r.room.pub) + uint32_t(r.room.priv);
        r.in_match = false;
        r.current_room_alpha152 = ReadRecordAlpha152(r.room.record);
        result = 0;
        GateOnLocked(r, "create ok", r.sid, true, lines);  // Task 21: the game hosts a DOA ONLINE room from here
      } else {
        // a room made for a sid the game has since left (a delete reported while it was held): deleted again
        if (m && m->status == 0) c->Post(wire::kTypeRoomDelete, wire::Encode(wire::RoomDelete{SidBytes(h.sid)}));
        EndRoomLocked(r, h.sid);
      }
    }
  }
  Say(lines);
  UpdateLocalPresence();
  return result;
}

uint32_t FinishClaim(uint32_t ticket) {
  Client* c = TheClient();
  Rooms& r = RM();
  const uint32_t now = Now();
  std::vector<std::string> lines;
  uint32_t result = kRefusedResult;
  {
    std::lock_guard<std::mutex> l(r.mu);
    const auto it = r.held.find(ticket);
    if (it == r.held.end() || it->second.type != wire::kTypeRoomClaim || !c) {
      EraseClaimReady(ticket);
      return kRefusedResult;
    }
    Held h = std::move(it->second);
    r.held.erase(it);
    EraseClaimReady(ticket);
    lines.push_back(HeldLine(h, now));
    // One final poll in case a reply arrived between the last OnFrame and FinishClaim.
    if (!h.claim_done && h.sub_ticket != 0) {
      uint8_t type = 0;
      std::vector<uint8_t> body;
      const Client::Poll p = TakeReply(*c, h.sub_ticket, &type, &body);
      if (p != Client::Poll::kWaiting) {
        h.sub_ticket = 0;
        const std::optional<wire::RoomCreated> m =
            p == Client::Poll::kReply && type == wire::kTypeRoomCreated ? wire::DecodeRoomCreated(body) : std::nullopt;
        if (m && m->status == 0) {
          h.claim_done = true;
          h.claim_result = 0;
          h.claim_token = m->token;
        } else {
          h.claim_done = true;
          h.claim_result = kRefusedResult;
        }
      }
    }
    if (!h.claim_done) {
      if (h.claim_stage == Held::ClaimStage::kFallback) EndRoomLocked(r, h.sid);
      if (h.sub_ticket != 0) r.abandoned[h.sub_ticket] = std::move(h);
    } else if (h.claim_result == 0 && r.sid == h.sid) {
      const bool fallback = h.claim_stage == Held::ClaimStage::kFallback;
      r.hosting = true;
      r.member = false;
      r.rejoin = r.rejoin_now = false;
      r.token = h.claim_token;
      r.last_heartbeat = now;
      r.last_success = Rooms::Success{ticket, fallback ? wire::kTypeRoomCreate : wire::kTypeRoomClaim, h.sid};
      r.room = std::move(h);
      r.qos_sent = r.room.qos;
      r.joined.reset();
      r.room_cap = uint32_t(r.room.pub) + uint32_t(r.room.priv);
      r.current_room_alpha152 = ReadRecordAlpha152(r.room.record);
      DrainPushesLocked(r, *c, lines);
      result = 0;
      GateOnLocked(r, fallback ? "create ok" : "claim ok", r.sid, true, lines);
    } else {
      if (h.claim_result == 0) {
        c->Post(wire::kTypeRoomDelete, wire::Encode(wire::RoomDelete{SidBytes(h.sid)}));
        if (r.gate_sid == h.sid) GateOffLocked(r, "stale claim", h.sid, lines);
      }
      if (h.claim_stage == Held::ClaimStage::kFallback) EndRoomLocked(r, h.sid);
    }
  }
  Say(lines);
  UpdateLocalPresence();
  return result;
}

std::vector<rp::meet::Entry> FinishSearch(uint32_t ticket, uint32_t* result) {
  Client* c = TheClient();
  Rooms& r = RM();
  const uint32_t now = Now();
  std::vector<std::string> lines;
  std::vector<rp::meet::Entry> out;
  uint32_t code = kRefusedResult;
  {
    std::lock_guard<std::mutex> l(r.mu);
    const auto it = r.held.find(ticket);
    if (it != r.held.end() && it->second.type == wire::kTypeRoomSearch && c) {
      Held h = std::move(it->second);
      r.held.erase(it);
      lines.push_back(HeldLine(h, now));
      uint8_t type = 0;
      std::vector<uint8_t> body;
      const Client::Poll p = TakeReply(*c, ticket, &type, &body);
      if (p == Client::Poll::kWaiting) {
        AbandonLocked(r, ticket, std::move(h));
      } else if (p == Client::Poll::kReply && type == wire::kTypeRoomList) {
        if (const std::optional<wire::RoomList> list = wire::DecodeRoomList(body)) {
          code = 0;
          r.listed.clear();
          const size_t n = std::min(list->rooms.size(), kMaxRooms);
          const uint32_t cut = uint32_t(list->rooms.size() - n);
          uint32_t dropped = 0;
          r.counters.rooms_cut += cut;
          for (size_t i = 0; i < n; ++i) {
            const wire::RoomEntry& e = list->rooms[i];
            const uint64_t sid = SidValue(e.sid);
            std::optional<rp::meet::Record> rec = wire::DecodeRecord(e.record);
            std::string why;
            std::optional<rp::session::Session> parsed;
            bool ok = rec && RecordFollowsMeetRules(*rec) &&
                      (parsed = rp::session::FromRecord(sid, *rec, why, rp::session::HostForm::kPlayer)).has_value();
            if (ok) {
              const auto host = rec->find("host");
              ok = host != rec->end() && host->second == std::to_string(e.host_number);
            }
            if (!ok) {
              ++dropped;
              continue;
            }
            // Preserve the server's authoritative live public/private slot breakdown when present; only fall back
            // to public-first fill from entry.filled for static/legacy records whose filled sum does not match.
            const uint32_t pub_cap = parsed->open_public + parsed->filled_public;
            const uint32_t priv_cap = parsed->open_private + parsed->filled_private;
            const bool has_live_slots =
                (uint64_t(pub_cap) + priv_cap) > 0 &&
                (uint64_t(parsed->filled_public) + parsed->filled_private) == uint64_t(e.filled);
            if (!has_live_slots) {
              const uint32_t filled_pub = std::min<uint32_t>(e.filled, pub_cap);
              const uint32_t filled_priv = std::min<uint32_t>(uint32_t(e.filled) - filled_pub, priv_cap);
              (*rec)["filled_public"] = std::to_string(filled_pub);
              (*rec)["open_public"] = std::to_string(pub_cap - filled_pub);
              (*rec)["filled_private"] = std::to_string(filled_priv);
              (*rec)["open_private"] = std::to_string(priv_cap - filled_priv);
            }
            out.push_back(rp::meet::Entry{sid, *rec});
            const uint8_t listed_total =
                e.total != 0 ? e.total : uint8_t(std::min<uint32_t>(pub_cap + priv_cap, 255u));
            const uint16_t max_ping = ReadRecordMaxPing(*rec);
            const bool alpha152 = ReadRecordAlpha152(*rec);
            r.listed[sid] = ListedRoom{e.host_number, e.host_rtt_ms, e.qos, listed_total, max_ping, max_ping, false,
                                       alpha152};
          }
          r.counters.rooms_dropped += dropped;
          lines.push_back("rooms: search kept " + std::to_string(out.size()) + " dropped " + std::to_string(dropped) +
                          " cut " + std::to_string(cut));
        }
      }
    }
  }
  Say(lines);
  if (result) *result = code;
  return out;
}

// The reason a refused join's player is told: only for a lobby with no slot free for them (4) and a ping too high (11).
static std::optional<JoinRefusal> RefusalOf(uint8_t status, const Held& h) {
  if (status == wire::kStatusFull) return JoinRefusal{.no_public_slot = !h.invited, .lobby_full = h.invited};
  if (status == wire::kStatusPingTooHigh) return JoinRefusal{h.last_rtt_ms, h.max_ping_ms};
  return std::nullopt;
}

uint32_t FinishJoin(uint32_t ticket) {
  Client* c = TheClient();
  Rooms& r = RM();
  const uint32_t now = Now();
  std::vector<std::string> lines;
  uint32_t result = kRefusedResult;
  uint64_t joined_sid = 0;
  {
    std::lock_guard<std::mutex> l(r.mu);
    const auto it = r.held.find(ticket);
    if (it == r.held.end() || it->second.type != wire::kTypeRoomJoin || !c) {
      EraseClaimReady(ticket);
      return kRefusedResult;
    }
    Held h = std::move(it->second);
    r.held.erase(it);
    EraseClaimReady(ticket);
    lines.push_back(HeldLine(h, now));
    if (h.join_stage == Held::JoinStage::kProbing) {
      if (Carrier* k = TheCarrier()) k->CancelPreJoinProbe(h.probe_token);
    }
    if (!h.join_done && h.sub_ticket != 0 &&
        (h.join_stage == Held::JoinStage::kPlainJoin || h.join_stage == Held::JoinStage::kJoinPing)) {
      uint8_t type = 0;
      std::vector<uint8_t> body;
      const Client::Poll p = TakeReply(*c, h.sub_ticket, &type, &body);
      if (p != Client::Poll::kWaiting) {
        h.sub_ticket = 0;
        const std::optional<wire::RoomJoined> m =
            p == Client::Poll::kReply && type == wire::kTypeRoomJoined ? wire::DecodeRoomJoined(body) : std::nullopt;
        if (m && m->status == 0) {
          h.join_done = true;
          h.join_result = 0;
          h.join_token = m->token;
        } else {
          h.join_done = true;
          h.join_result = kRefusedResult;
          if (m) h.refusal = RefusalOf(m->status, h);
        }
      }
    }
    if (!h.join_done) {
      const uint32_t ab_ticket = h.sub_ticket;
      EndRoomLocked(r, h.sid);
      if (ab_ticket != 0) r.abandoned[ab_ticket] = std::move(h);
    } else if (h.join_result == 0 && r.sid == h.sid) {
      // PR-14b: the MEMBERS the server sent before ROOM_JOINED reach the carrier before the game sees success
      DrainPushesLocked(r, *c, lines);
      r.member = true;
      r.hosting = false;
      r.token = h.join_token;
      r.last_success = Rooms::Success{ticket, wire::kTypeRoomJoin, h.sid};  // R107: the latest success
      // Task 15 (R110 (b)): the joined sid's listing as the latest ROOM_LIST had it, kept until the room ends
      if (const auto lit = r.listed.find(h.sid); lit != r.listed.end()) {
        r.joined = std::make_pair(h.sid, lit->second);
        if (h.max_ping_ms != 0) r.joined->second.room_max_ping_ms = h.max_ping_ms;  // the probe grant's is the newer one
        r.room_cap = lit->second.total;
        r.current_room_alpha152 = lit->second.alpha152;
      } else {
        r.joined.reset();
        r.room_cap = 0;
        r.current_room_alpha152 = false;
      }
      r.in_match = false;
      joined_sid = h.sid;
      result = 0;
      GateOnLocked(r, "join ok", h.sid, false, lines);  // Task 21: the game is a member of a DOA ONLINE room from here
    } else {
      // joined a room the game has since left (a leave or delete reported while it was held): left again
      if (h.join_result == 0) c->Post(wire::kTypeRoomLeave, wire::Encode(wire::RoomLeave{SidBytes(h.sid)}));
      if (h.refusal && r.sid == h.sid) r.pending_join_refusal = h.refusal;
      EndRoomLocked(r, h.sid);
    }
  }
  Say(lines);
  if (joined_sid != 0) OnRoomJoinedClearInvite(joined_sid);
  UpdateLocalPresence();
  return result;
}

void Abandon(uint32_t ticket) {
  Client* c = TheClient();
  Rooms& r = RM();
  const uint32_t now = Now();
  std::vector<std::string> lines;
  {
    std::lock_guard<std::mutex> l(r.mu);
    const auto it = r.held.find(ticket);
    if (it == r.held.end()) {
      EraseClaimReady(ticket);
      return;
    }
    Held h = std::move(it->second);
    r.held.erase(it);
    lines.push_back(HeldLine(h, now) + " (abandoned)");
    if (h.type == wire::kTypeRoomClaim) {
      EraseClaimReady(ticket);
      if (h.claim_done && h.claim_result == 0) {
        if (c) c->Post(wire::kTypeRoomDelete, wire::Encode(wire::RoomDelete{SidBytes(h.sid)}));
        ++r.counters.late_deleted;
        lines.push_back("rooms: abandoned claim answered with a delete");
        if (r.sid == h.sid) {
          EndRoomLocked(r, h.sid);
          GateOffLocked(r, "abandoned claim", h.sid, lines);
          if (Carrier* k = TheCarrier()) k->ClearRoom();
        } else if (r.gate_sid == h.sid) {
          GateOffLocked(r, "abandoned claim", h.sid, lines);
        }
      } else {
        if (h.claim_stage == Held::ClaimStage::kFallback) EndRoomLocked(r, h.sid);
        if (!h.claim_done && h.sub_ticket != 0) r.abandoned[h.sub_ticket] = std::move(h);
      }
    } else if (h.type == wire::kTypeRoomJoin) {
      EraseClaimReady(ticket);
      if (h.join_stage == Held::JoinStage::kProbing) {
        if (Carrier* k = TheCarrier()) k->CancelPreJoinProbe(h.probe_token);
      }
      if (h.join_done && h.join_result == 0) {
        if (c) c->Post(wire::kTypeRoomLeave, wire::Encode(wire::RoomLeave{SidBytes(h.sid)}));
        ++r.counters.late_left;
        lines.push_back("rooms: abandoned join answered with a leave");
        EndRoomLocked(r, h.sid);
      } else {
        const uint32_t ab_ticket = h.sub_ticket;
        EndRoomLocked(r, h.sid);
        if (!h.join_done && ab_ticket != 0) r.abandoned[ab_ticket] = std::move(h);
      }
    } else {
      AbandonLocked(r, ticket, std::move(h));
    }
  }
  Say(lines);
  UpdateLocalPresence();
}

CreateCall BeginGameCreate(const rp::session::CreateRequest& create, std::optional<uint64_t> joined,
                           const rp::session::Settings& settings, uint64_t random_id, uint64_t nonce,
                           std::optional<uint64_t> claim_sid) {
  TakeJoinRefusal();
  CreateCall call;
  if (rp::session::Hosts(create.flags)) {
    call.host = true;
    call.nonce = nonce;
    const uint64_t fresh_sid = rp::session::SessionId(random_id);
    const rp::meet::Record record = rp::session::SessionRecord(int(Number()), create, nonce, settings);
    const uint8_t pub = uint8_t(std::min<uint32_t>(create.public_slots, 255));
    const uint8_t priv = uint8_t(std::min<uint32_t>(create.private_slots, 255));
    if (claim_sid && *claim_sid != 0) {
      call.sid = *claim_sid;
      call.claim_orig_sid = *claim_sid;
      call.ticket = BeginClaim(*claim_sid, fresh_sid, record, {}, pub, priv);
    } else {
      call.sid = fresh_sid;
      call.ticket = BeginCreate(call.sid, record, {}, pub, priv);
    }
  } else {
    if (!joined || *joined == 0) return call;
    call.sid = *joined;
    call.ticket = BeginJoin(*joined);
  }
  if (call.ticket != 0) {
    Rooms& r = RM();
    std::lock_guard<std::mutex> l(r.mu);
    if (auto it = r.held.find(call.ticket); it != r.held.end()) {
      it->second.game_create = true;
      it->second.host = call.host;
      it->second.nonce = call.nonce;
    }
  }
  return call;
}

std::optional<CreateCall> GameCreate(uint32_t ticket) {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  const auto it = r.held.find(ticket);
  if (it == r.held.end() || !it->second.game_create) return std::nullopt;
  return CreateCall{ticket, it->second.host, it->second.sid, it->second.nonce,
                    it->second.claim_orig_sid, it->second.left_previous};
}

uint32_t FinishGameCreate(uint32_t ticket) {
  uint8_t type = 0;
  bool host = false;
  {
    Rooms& r = RM();
    std::lock_guard<std::mutex> l(r.mu);
    const auto it = r.held.find(ticket);
    if (it == r.held.end() || !it->second.game_create) return kRefusedResult;
    type = it->second.type;
    host = it->second.host;
  }
  if (type == wire::kTypeRoomClaim) return FinishClaim(ticket);
  return host ? FinishCreate(ticket) : FinishJoin(ticket);
}

void Report(uint8_t type, uint64_t sid) {
  Client* c = TheClient();
  if (!c || sid == 0) return;
  const wire::Sid b = SidBytes(sid);
  std::vector<uint8_t> body;
  switch (type) {
    case wire::kTypeRoomLeave: body = wire::Encode(wire::RoomLeave{b}); break;
    case wire::kTypeRoomDelete: body = wire::Encode(wire::RoomDelete{b}); break;
    case wire::kTypeRoomStart: body = wire::Encode(wire::RoomStart{b}); break;
    case wire::kTypeRoomEnd: body = wire::Encode(wire::RoomEnd{b}); break;
    default: return;
  }
  if (type != wire::kTypeRoomLeave && type != wire::kTypeRoomDelete) {
    {
      Rooms& r = RM();
      std::lock_guard<std::mutex> l(r.mu);
      if (r.sid == sid) {
        if (type == wire::kTypeRoomStart) r.in_match = true;
        else if (type == wire::kTypeRoomEnd) r.in_match = false;
      }
    }
    c->Post(type, std::move(body));
    UpdateLocalPresence();
    return;
  }
  const uint32_t now = Now();
  Rooms& r = RM();
  std::vector<std::string> lines;
  bool room_ended = false;
  {
    std::lock_guard<std::mutex> l(r.mu);
    // Host migration: DOA4 queues XSessionLeaveRemote(self) on the old joined handle in the same frame as
    // XSessionCreate(HOST). Ignore that leave while ROOM_CLAIM for `sid` is held so we neither post ROOM_LEAVE
    // nor tear down the room, carrier, or costume gate out from under our own claim.
    if (type == wire::kTypeRoomLeave && HasHeldClaimLocked(r, sid)) {
      lines.push_back("rooms: leave ignored while claiming " + SidHex(sid));
    } else {
      c->Post(type, std::move(body));
      // R105: the game's leave (0x000B0013) is the HOST's when a member leaves; the host goes on hosting: nothing
      // changes here (the server answers it 0 and changes nothing, R22a; its next MEMBERS updates the room), and it is
      // not re-posted (R106)
      if (type == wire::kTypeRoomLeave && r.hosting && r.sid == sid) return;
      r.last_end = Rooms::EndReport{type, sid, now};  // R106: re-posted once at the next sign-in rise
      if (r.sid == sid) {
        EndRoomLocked(r, sid);
        room_ended = true;
        // Task 21: the game left or deleted its room (a host's report of a member leaving returned above): retail-only
        // ends
        GateOffLocked(r, type == wire::kTypeRoomLeave ? "leave" : "delete", sid, lines);
        if (Carrier* k = TheCarrier()) k->ClearRoom();
      } else if (r.gate_sid == sid && !(type == wire::kTypeRoomLeave && r.gate_host)) {
        // Task 26 I1 (P6-R28, P6-R32): the room that turned the gate on ends although a create or join of another sid
        // has moved the current sid since (and failed, or is still held): retail-only ends with it. No room bookkeeping
        // (that sid is not the current one). A leave while the remembered kind is host is R105's member leaving: kept
        GateOffLocked(r, type == wire::kTypeRoomLeave ? "leave" : "delete", sid, lines);
      }
    }
  }
  Say(lines);
  if (room_ended) UpdateLocalPresence();
}

void UndeliveredCreate(uint32_t ticket) {
  Client* c = TheClient();
  Rooms& r = RM();
  std::vector<std::string> lines;
  bool room_ended = false;
  {
    std::lock_guard<std::mutex> l(r.mu);
    if (!c || !r.last_success || r.last_success->ticket != ticket) return;
    const Rooms::Success s = *r.last_success;
    r.last_success.reset();
    if (s.type == wire::kTypeRoomCreate || s.type == wire::kTypeRoomClaim) {
      c->Post(wire::kTypeRoomDelete, wire::Encode(wire::RoomDelete{SidBytes(s.sid)}));
      lines.push_back(s.type == wire::kTypeRoomClaim ? "rooms: claim not delivered to the game: deleted"
                                                     : "rooms: create not delivered to the game: deleted");
    } else {
      c->Post(wire::kTypeRoomLeave, wire::Encode(wire::RoomLeave{SidBytes(s.sid)}));
      lines.push_back("rooms: join not delivered to the game: left");
    }
    ++r.counters.undelivered;
    if (r.sid == s.sid) {
      EndRoomLocked(r, s.sid);
      room_ended = true;
      if (Carrier* k = TheCarrier()) k->ClearRoom();
    }
    // Task 21 fix round 1 (R259): the latest success, which turned the gate on, never put the game in a room
    const char* cause = s.type == wire::kTypeRoomClaim ? "undelivered claim"
                        : s.type == wire::kTypeRoomCreate ? "undelivered create"
                                                          : "undelivered join";
    GateOffLocked(r, cause, s.sid, lines);
  }
  Say(lines);
  if (room_ended) UpdateLocalPresence();
}

void OnFrame(uint32_t now) {
  Client* c = TheClient();
  if (!c) return;
  Rooms& r = RM();
  std::vector<std::string> lines;
  bool fire_room_started = false;
  bool reconnected = false;
  bool room_presence_check = false;
  {
    std::lock_guard<std::mutex> l(r.mu);
    const uint32_t gone_before = r.counters.rooms_gone;
    const uint64_t sid_before = r.sid;
    const bool in_before = r.hosting || r.member;
    // 1. the gaps of the held requests
    for (auto& [t, h] : r.held) {
      const uint32_t from = r.last_frame && int32_t(*r.last_frame - h.call_ms) > 0 ? *r.last_frame : h.call_ms;
      h.max_gap = std::max(h.max_gap, Since(now, from));
    }
    r.last_frame = now;
    // 2. a re-sign-in: the carrier's ticket (F4), and the re-join of a member
    if (!r.signins_known) {
      r.signins_seen = CarrierSigninsAtStart();
      r.signins_known = true;
    }
    const uint32_t signins = c->signins();
    if (signins != r.signins_seen || c->link() != Client::Link::kUp) r.pending_join_refusal.reset();
    if (int32_t(signins - r.signins_seen) > 0) {
      r.signins_seen = signins;
      reconnected = true;
      r.rtt_sent.reset();  // re-report host RTT promptly after reconnect / server restart
      if (Carrier* k = TheCarrier()) {
        k->SetTicket(c->udp_ticket());
        ++r.counters.set_tickets;
      }
      if (r.member && !r.hosting && r.sid != 0) {
        r.rejoin = true;
        r.rejoin_now = true;
      }
      // R106: the last end-of-room report once more (a Post made while the link was down was dropped), when it is
      // younger than kRepostMs and the game is not in that room now; once per report
      if (r.last_end) {
        const Rooms::EndReport e = *r.last_end;
        r.last_end.reset();
        // R109 (#0909): the age through Since(), so a stamp newer than `now` (Report and OnFrame read the clock before
        // the lock) is age 0 and still re-posted
        if (Since(now, e.at) < kRepostMs && r.sid != e.sid) {
          const wire::Sid b = SidBytes(e.sid);
          c->Post(e.type, e.type == wire::kTypeRoomDelete ? wire::Encode(wire::RoomDelete{b})
                                                          : wire::Encode(wire::RoomLeave{b}));
          ++r.counters.reposts;
          lines.push_back(std::string("rooms: ") + (e.type == wire::kTypeRoomDelete ? "delete" : "leave") +
                          " posted again after a sign-in");
        }
      }
    }
    // 3, 4. the pushes
    DrainPushesLocked(r, *c, lines);
    // 4.5. advance held ROOM_CLAIM state machines (retry on race / fallback to fresh create)
    const auto submit_claim = [&](Held& h) -> uint32_t {
      wire::RoomClaim cm;
      cm.sid = SidBytes(h.sid);
      cm.public_slots = h.pub;
      cm.private_slots = h.priv;
      cm.record = wire::EncodeRecord(h.record);
      cm.qos = h.qos;
      if (cm.record.empty()) return 0;
      const std::vector<uint8_t> body = wire::Encode(cm);
      if (body.empty()) return 0;
      return c->Submit(wire::kTypeRoomClaim, body);
    };
    const auto transition_to_fallback = [&](uint32_t outer_ticket, Held& h, bool post_leave) {
      if (r.sid != 0 && !(r.sid == h.sid && r.member)) {
        h.claim_result = kRefusedResult;
        h.claim_done = true;
        SetClaimReady(outer_ticket, true);
        return;
      }
      if (r.sid == h.sid && r.member) {
        if (post_leave) {
          c->Post(wire::kTypeRoomLeave, wire::Encode(wire::RoomLeave{SidBytes(h.sid)}));
          r.last_end = Rooms::EndReport{wire::kTypeRoomLeave, h.sid, now};
        }
        EndRoomLocked(r, h.sid);
        GateOffLocked(r, "claim fallback", h.sid, lines);
        if (Carrier* k = TheCarrier()) k->ClearRoom();
      }
      h.left_previous = true;
      h.sid = h.fallback_sid;
      h.claim_stage = Held::ClaimStage::kFallback;
      ++r.counters.claim_fallbacks;
      wire::RoomCreate rc;
      rc.sid = SidBytes(h.fallback_sid);
      rc.public_slots = h.pub;
      rc.private_slots = h.priv;
      rc.record = wire::EncodeRecord(h.record);
      rc.qos = h.qos;
      const std::vector<uint8_t> body = rc.record.empty() ? std::vector<uint8_t>{} : wire::Encode(rc);
      const uint32_t sub = body.empty() ? 0 : c->Submit(wire::kTypeRoomCreate, body);
      if (sub == 0) {
        h.claim_result = kRefusedResult;
        h.claim_done = true;
        SetClaimReady(outer_ticket, true);
        return;
      }
      h.sub_ticket = sub;
      h.sub_call_ms = now;
      fire_room_started = fire_room_started || (r.sid == 0 && h.fallback_sid != 0);
      r.sid = h.fallback_sid;
      r.hosting = r.member = false;
      r.rejoin = r.rejoin_now = false;
      lines.push_back("rooms: claim refused: falling back to fresh create");
    };
    bool claim_active_for_sid = false;
    for (auto& [outer_ticket, h] : r.held) {
      if (h.type != wire::kTypeRoomClaim) continue;
      if (!h.claim_done) {
        if (h.claim_stage == Held::ClaimStage::kClaiming) {
          if (h.sub_ticket != 0) {
            uint8_t type = 0;
            std::vector<uint8_t> body;
            const Client::Poll p = TakeReply(*c, h.sub_ticket, &type, &body);
            if (p != Client::Poll::kWaiting) {
              h.sub_ticket = 0;
              const std::optional<wire::RoomCreated> m =
                  p == Client::Poll::kReply && type == wire::kTypeRoomCreated ? wire::DecodeRoomCreated(body)
                                                                              : std::nullopt;
              const std::optional<wire::Ack> ak =
                  p == Client::Poll::kReply && type == wire::kTypeAck ? wire::DecodeAck(body) : std::nullopt;
              if (m && m->status == 0) {
                h.claim_token = m->token;
                h.claim_result = 0;
                h.claim_done = true;
                SetClaimReady(outer_ticket, true);
              } else {
                const bool retryable = (m && m->status == 2) || (ak && ak->status == 7) || p == Client::Poll::kFailed;
                if (retryable && Since(now, h.call_ms) < kClaimRetryWindowMs && r.sid == h.sid && r.member) {
                  const bool fresh_hostless =
                      r.members_gen != h.last_attempt_members_gen && r.members && !HasHost(*r.members);
                  if (fresh_hostless) {
                    const uint32_t next_sub = submit_claim(h);
                    if (next_sub != 0) {
                      h.sub_ticket = next_sub;
                      h.sub_call_ms = now;
                      h.last_attempt_members_gen = r.members_gen;
                      ++r.counters.claim_retries;
                    } else {
                      h.claim_stage = Held::ClaimStage::kWaitRetry;
                      h.retry_at = now + kClaimRetryMs;
                    }
                  } else {
                    h.claim_stage = Held::ClaimStage::kWaitRetry;
                    h.retry_at = now + kClaimRetryMs;
                  }
                } else {
                  transition_to_fallback(outer_ticket, h, !(m && m->status == 3));
                }
              }
            }
          }
        } else if (h.claim_stage == Held::ClaimStage::kWaitRetry) {
          if (r.sid != h.sid || !r.member) {
            transition_to_fallback(outer_ticket, h, false);
          } else if (Since(now, h.call_ms) >= kClaimRetryWindowMs) {
            transition_to_fallback(outer_ticket, h, true);
          } else if (Reached(now, h.retry_at) ||
                     (r.members_gen != h.last_attempt_members_gen && r.members && !HasHost(*r.members))) {
            const uint32_t next_sub = submit_claim(h);
            if (next_sub == 0) {
              h.retry_at = now + kClaimRetryMs;
            } else {
              h.sub_ticket = next_sub;
              h.sub_call_ms = now;
              h.last_attempt_members_gen = r.members_gen;
              h.claim_stage = Held::ClaimStage::kClaiming;
              ++r.counters.claim_retries;
            }
          }
        } else if (h.claim_stage == Held::ClaimStage::kFallback) {
          if (h.sub_ticket != 0) {
            uint8_t type = 0;
            std::vector<uint8_t> body;
            const Client::Poll p = TakeReply(*c, h.sub_ticket, &type, &body);
            if (p != Client::Poll::kWaiting) {
              h.sub_ticket = 0;
              const std::optional<wire::RoomCreated> m =
                  p == Client::Poll::kReply && type == wire::kTypeRoomCreated ? wire::DecodeRoomCreated(body)
                                                                              : std::nullopt;
              if (m && m->status == 0) {
                h.claim_token = m->token;
                h.claim_result = 0;
              } else {
                h.claim_result = kRefusedResult;
              }
              h.claim_done = true;
              SetClaimReady(outer_ticket, true);
            }
          }
        }
      }
      if ((!h.claim_done || h.claim_result == 0) && h.claim_stage != Held::ClaimStage::kFallback && h.sid == r.sid) {
        claim_active_for_sid = true;
      }
    }
    // 4.6. advance held ROOM_JOIN pre-join probe state machines and StatusProbeRequired (12) fallback
    for (auto& [outer_ticket, h] : r.held) {
      if (h.type != wire::kTypeRoomJoin || h.join_done) continue;
      auto fail_join = [&](uint8_t status = 0) {  // status: the server's refusal, when it gave one
        h.join_done = true;
        h.join_result = kRefusedResult;
        h.refusal = RefusalOf(status, h);
        SetClaimReady(outer_ticket, true);
      };
      auto start_probe_req = [&]() -> bool {
        const std::vector<uint8_t> body = wire::Encode(wire::RoomProbeReq{SidBytes(h.sid)});
        const uint32_t sub = body.empty() ? 0 : c->Submit(wire::kTypeRoomProbeReq, body);
        if (sub == 0) {
          fail_join();
          return false;
        }
        h.sub_ticket = sub;
        h.sub_call_ms = now;
        h.join_stage = Held::JoinStage::kProbeReq;
        h.hold_ms = std::max(h.hold_ms, Since(now, h.call_ms) + kProbeHoldExtraMs);
        SetClaimReady(outer_ticket, false);
        return true;
      };
      if (h.join_stage == Held::JoinStage::kPlainJoin) {
        if (h.sub_ticket == 0 || !c->Ready(h.sub_ticket)) continue;
        SetClaimReady(outer_ticket, false);
        uint8_t type = 0;
        std::vector<uint8_t> body;
        const Client::Poll p = TakeReply(*c, h.sub_ticket, &type, &body);
        h.sub_ticket = 0;
        const std::optional<wire::RoomJoined> m =
            p == Client::Poll::kReply && type == wire::kTypeRoomJoined ? wire::DecodeRoomJoined(body) : std::nullopt;
        if (m && m->status == wire::kStatusProbeRequired && h.probe_retries < 1) {
          ++h.probe_retries;
          start_probe_req();
        } else if (m && m->status == 0) {
          h.join_done = true;
          h.join_result = 0;
          h.join_token = m->token;
          SetClaimReady(outer_ticket, true);
        } else {
          fail_join(m ? m->status : 0);
        }
      } else if (h.join_stage == Held::JoinStage::kProbeReq) {
        if (h.sub_ticket == 0) {
          fail_join();
          continue;
        }
        uint8_t type = 0;
        std::vector<uint8_t> body;
        const Client::Poll p = TakeReply(*c, h.sub_ticket, &type, &body);
        if (p == Client::Poll::kWaiting) continue;
        h.sub_ticket = 0;
        const std::optional<wire::RoomProbeGrant> g =
            p == Client::Poll::kReply && type == wire::kTypeRoomProbeGrant ? wire::DecodeRoomProbeGrant(body)
                                                                           : std::nullopt;
        if (!g || g->status != 0) {
          fail_join(g ? g->status : 0);
        } else if (g->max_ping_ms == 0) {
          // Bypass (invite, hostAbsent, or cap removed): proceed directly with ROOM_JOIN.
          const std::vector<uint8_t> jbody = wire::Encode(wire::RoomJoin{SidBytes(h.sid)});
          const uint32_t sub = jbody.empty() ? 0 : c->Submit(wire::kTypeRoomJoin, jbody);
          if (sub == 0) {
            fail_join();
          } else {
            h.sub_ticket = sub;
            h.sub_call_ms = now;
            h.max_ping_ms = 0;
            h.join_stage = Held::JoinStage::kJoinPing;
          }
        } else if (Carrier* k = TheCarrier()) {
          h.max_ping_ms = g->max_ping_ms;
          h.probe_token = g->probe_token;
          h.join_stage = Held::JoinStage::kProbing;
          h.hold_ms = std::max(h.hold_ms, Since(now, h.call_ms) + kProbeHoldExtraMs);
          k->BeginPreJoinProbe(g->host_number, np::rules::Endpoint{g->host_ip, g->host_port}, g->probe_token);
        } else {
          fail_join();
        }
      } else if (h.join_stage == Held::JoinStage::kProbing) {
        Carrier* k = TheCarrier();
        if (!k) {
          fail_join();
          continue;
        }
        const PreJoinProbeResult res = k->PollPreJoinProbe(h.probe_token);
        if (!res.done) continue;
        k->CancelPreJoinProbe(h.probe_token);
        h.last_rtt_ms = res.rtt_ms;
        const std::vector<uint8_t> jp_body =
            wire::Encode(wire::RoomJoinPing{SidBytes(h.sid), h.probe_token, res.rtt_ms, res.path});
        const uint32_t sub = jp_body.empty() ? 0 : c->Submit(wire::kTypeRoomJoinPing, jp_body);
        if (sub == 0) {
          fail_join();
        } else {
          h.sub_ticket = sub;
          h.sub_call_ms = now;
          h.join_stage = Held::JoinStage::kJoinPing;
        }
      } else if (h.join_stage == Held::JoinStage::kJoinPing) {
        if (h.sub_ticket == 0) {
          fail_join();
          continue;
        }
        uint8_t type = 0;
        std::vector<uint8_t> body;
        const Client::Poll p = TakeReply(*c, h.sub_ticket, &type, &body);
        if (p == Client::Poll::kWaiting) continue;
        h.sub_ticket = 0;
        const std::optional<wire::RoomJoined> m =
            p == Client::Poll::kReply && type == wire::kTypeRoomJoined ? wire::DecodeRoomJoined(body) : std::nullopt;
        if (m && m->status == 0) {
          h.join_done = true;
          h.join_result = 0;
          h.join_token = m->token;
          SetClaimReady(outer_ticket, true);
        } else if (m && m->status == wire::kStatusProbeRequired && h.probe_retries < 1) {
          ++h.probe_retries;
          start_probe_req();
        } else {
          fail_join(m ? m->status : 0);
        }
      }
    }
    // 5. the heartbeat, with the hosted room's QoS data (Task 15: at once when the kept data changed since the last sent)
    if (r.hosting && r.sid != 0 && (Reached(now, r.last_heartbeat + kHeartbeatMs) || r.room.qos != r.qos_sent)) {
      wire::RoomHeartbeat hb;
      hb.sid = SidBytes(r.sid);
      hb.filled = r.members && !r.members->members.empty() ? uint8_t(r.members->members.size()) : uint8_t(1);
      hb.qos = r.room.qos;
      const uint32_t t = c->Submit(wire::kTypeRoomHeartbeat, wire::Encode(hb));
      if (t != 0) r.background[t] = Background{wire::kTypeRoomHeartbeat, r.sid};
      r.last_heartbeat = now;
      r.qos_sent = r.room.qos;  // a failed Submit is retried by the next cadence heartbeat, which carries it again
      ++r.counters.heartbeats;
    }
    // 6. the re-join (suppressed while claiming the current room; uses ROOM_REJOIN with saved token so ping-capped
    // rooms admit returning members without re-probing)
    if (!claim_active_for_sid && r.rejoin && r.rejoin_ticket == 0 && r.sid != 0 &&
        (r.rejoin_now || Reached(now, r.rejoin_last + kRejoinMs))) {
      const uint32_t t =
          c->Submit(wire::kTypeRoomRejoin, wire::Encode(wire::RoomRejoin{SidBytes(r.sid), r.token}));
      if (t != 0) {
        r.background[t] = Background{wire::kTypeRoomRejoin, r.sid};
        r.rejoin_ticket = t;
      }
      r.rejoin_last = now;
      r.rejoin_now = false;
      ++r.counters.rejoins;
    }
    // the heartbeats' and re-joins' replies (every non-zero ticket is Taken until it is done, L10e)
    for (auto it = r.background.begin(); it != r.background.end();) {
      uint8_t type = 0;
      std::vector<uint8_t> body;
      const Client::Poll p = TakeReply(*c, it->first, &type, &body);
      if (p == Client::Poll::kWaiting) {
        ++it;
        continue;
      }
      const Background b = it->second;
      if ((b.type == wire::kTypeRoomJoin || b.type == wire::kTypeRoomRejoin) && r.rejoin_ticket == it->first)
        r.rejoin_ticket = 0;
      it = r.background.erase(it);
      if (b.type == wire::kTypeRoomHeartbeat) {
        const std::optional<wire::Ack> ack =
            p == Client::Poll::kReply && type == wire::kTypeAck ? wire::DecodeAck(body) : std::nullopt;
        if (ack && ack->status == 3 && r.hosting && r.sid == b.sid) {
          // Review Focus 4: the room is gone; re-create it with its record and its token
          wire::RoomCreate m;
          m.sid = SidBytes(r.sid);
          m.public_slots = r.room.pub;
          m.private_slots = r.room.priv;
          m.has_token = 1;
          m.token = r.token;
          m.record = wire::EncodeRecord(r.room.record);
          m.qos = r.room.qos;
          c->Post(wire::kTypeRoomCreate, wire::Encode(m));
          ++r.counters.recreates;
          lines.push_back("rooms: heartbeat answered no room: created again");
        }
      } else if ((b.type == wire::kTypeRoomJoin || b.type == wire::kTypeRoomRejoin) && r.rejoin && r.sid == b.sid) {
        const std::optional<wire::RoomJoined> m =
            p == Client::Poll::kReply && type == wire::kTypeRoomJoined ? wire::DecodeRoomJoined(body) : std::nullopt;
        if (m && (m->status == 0 || m->status == 4 || m->status == 5)) {
          r.rejoin = false;
          if (m->status == 0) r.token = m->token;
          lines.push_back("rooms: re-join answered " + std::to_string(m->status) + ": stopped");
        }
      }
    }
    // 7. the abandoned tickets
    for (auto it = r.abandoned.begin(); it != r.abandoned.end();) {
      Held& h = it->second;
      if (Reached(now, h.sub_call_ms + kExpireMs)) h.expired = true;
      uint8_t type = 0;
      std::vector<uint8_t> body;
      const Client::Poll p = TakeReply(*c, it->first, &type, &body);
      if (p == Client::Poll::kWaiting) {
        ++it;
        continue;
      }
      if (p == Client::Poll::kReply) {
        if (h.expired) {
          ++r.counters.expired;
        } else {
          const std::optional<wire::RoomCreated> m =
              (h.type == wire::kTypeRoomCreate || h.type == wire::kTypeRoomClaim) && type == wire::kTypeRoomCreated
                  ? wire::DecodeRoomCreated(body)
                  : std::nullopt;
          // R104: a late successful ROOM_JOINED is answered with a ROOM_LEAVE, the mirror of the late create's delete
          // (else the server keeps a ghost member for the room's whole life, R25)
          const std::optional<wire::RoomJoined> j =
              h.type == wire::kTypeRoomJoin &&
                      (h.join_stage == Held::JoinStage::kPlainJoin || h.join_stage == Held::JoinStage::kJoinPing) &&
                      type == wire::kTypeRoomJoined
                  ? wire::DecodeRoomJoined(body)
                  : std::nullopt;
          if (m && m->status == 0) {
            c->Post(wire::kTypeRoomDelete, wire::Encode(wire::RoomDelete{SidBytes(h.sid)}));
            ++r.counters.late_deleted;
            lines.push_back(h.type == wire::kTypeRoomClaim ? "rooms: late claim answered with a delete"
                                                           : "rooms: late create answered with a delete");
            if (h.type == wire::kTypeRoomClaim) {
              if (r.sid == h.sid) {
                EndRoomLocked(r, h.sid);
                GateOffLocked(r, "late claim", h.sid, lines);
                if (Carrier* k = TheCarrier()) k->ClearRoom();
              } else if (r.gate_sid == h.sid) {
                GateOffLocked(r, "late claim", h.sid, lines);
              }
            }
          } else if (j && j->status == 0) {
            c->Post(wire::kTypeRoomLeave, wire::Encode(wire::RoomLeave{SidBytes(h.sid)}));
            ++r.counters.late_left;
            lines.push_back("rooms: late join answered with a leave");
          } else {
            ++r.counters.late_dropped;
          }
        }
      }
      it = r.abandoned.erase(it);
    }
    // 8. RTT_REPORT (PR-13b) — clamp sub-ms to >= 1 so searchers never classify 0 as "host-rtt-0" (150 ms),
    // and only advance rtt_sent when the link is up and SendRttReport actually enqueued.
    if (c->link() == Client::Link::kUp) {
      if (Carrier* k = TheCarrier()) {
        if (const std::optional<uint32_t> v = k->ServerRttMs()) {
          const uint32_t clamped = std::clamp<uint32_t>(*v, 1u, 65535u);
          if (RttReportDue(r.rtt_sent, r.rtt_sent_ms, clamped, now) &&
              c->SendRttReport(wire::RttReport{uint16_t(clamped)})) {
            r.rtt_sent = clamped;
            r.rtt_sent_ms = now;
            ++r.counters.rtt_reports;
          }
        }
      }
    }
    room_presence_check = (r.counters.rooms_gone != gone_before) || (r.sid != sid_before) ||
                          ((r.hosting || r.member) != in_before);
  }
  // 8.5. Remember measured RTTs of current room members for subsequent match searches (bounded cache).
  if (const std::optional<wire::Members> members = CurrentMembers()) {
    const uint32_t self = Number();
    std::vector<std::pair<uint32_t, uint32_t>> samples;
    for (const wire::Member& m : members->members) {
      if (m.number == 0u || m.number == self) continue;
      if (const std::optional<uint32_t> ms = LivePingFor(m.number)) {
        samples.emplace_back(m.number, *ms);
      }
    }
    if (!samples.empty()) {
      std::lock_guard<std::mutex> l(r.mu);
      for (const auto& [num, ms] : samples) {
        r.recent_rtt[num] = Rooms::RecentRtt{ms, now};
      }
      while (r.recent_rtt.size() > kRecentPeerRttCap) {
        auto oldest = r.recent_rtt.begin();
        uint32_t max_age = Since(now, oldest->second.seen_ms);
        for (auto it = std::next(oldest); it != r.recent_rtt.end(); ++it) {
          const uint32_t age = Since(now, it->second.seen_ms);
          if (age > max_age) {
            max_age = age;
            oldest = it;
          }
        }
        r.recent_rtt.erase(oldest);
      }
    }
  }
  if (fire_room_started) RunRoomStartedHook();
  Say(lines);
  BoardsFrame(*c, now);  // 9. Task 16b: the boards' fetch, outside the rooms mutex
  PollFriends();         // 10. Friends tickets (search, action, invite, room lookup)
  if (room_presence_check) {
    UpdateLocalPresence(false);
  } else if (reconnected) {
    UpdateLocalPresence(true);
  }
}

uint64_t CurrentSid() {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  return r.sid;
}

// Match-wait Task 5 (rpo_live.h)
Carrier* MatchCarrier() { return TheCarrier(); }

bool InRoom() { return Online() && CurrentSid() != 0 && MatchCarrier() != nullptr; }

void SetMatchRepeats(int k) {
  g_match_repeats.store(k < 0 ? 0 : k > 4 ? 4 : k, std::memory_order_relaxed);
}

// Match-wait Task 7 (rpo_live.h)
void SetMatchBlock(const uint8_t* netmatch) { g_match_block.store(netmatch, std::memory_order_relaxed); }
uint32_t NonmemberInputs() { return g_nonmember_inputs.load(std::memory_order_relaxed); }
bool MatchGuardOn() { return g_match_guard_on.load(std::memory_order_relaxed); }

bool Hosting() {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  return r.hosting;
}

bool ClaimingSid(uint64_t sid) {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  return HasHeldClaimLocked(r, sid);
}

std::optional<wire::Members> CurrentMembers() {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  return r.members;
}

std::map<uint64_t, ListedRoom> LastRoomList() {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  return r.listed;
}

// ---- QoS under online (Task 15; rpo_live.h) ----

namespace {
// R115: PingFor's two carrier values in a test (both empty: the process carrier). Copied out under its own mutex, called
// with no lock held.
struct PingSeam {
  std::function<std::optional<uint32_t>(uint32_t)> member_ping;
  std::function<std::optional<uint32_t>()> server_rtt;
};
std::mutex& PingSeamMu() {
  static std::mutex* m = new std::mutex;
  return *m;
}
PingSeam& ThePingSeam() {
  static PingSeam* s = new PingSeam;
  return *s;
}
}  // namespace

void SetPingsForTest(std::function<std::optional<uint32_t>(uint32_t)> member_ping,
                     std::function<std::optional<uint32_t>()> server_rtt) {
  std::lock_guard<std::mutex> l(PingSeamMu());
  ThePingSeam() = PingSeam{std::move(member_ping), std::move(server_rtt)};
}

std::vector<RoomPing> RoomPings() {
  std::vector<RoomPing> out;
  const std::optional<wire::Members> members = CurrentMembers();
  if (!members) return out;
  PingSeam seam;
  {
    std::lock_guard<std::mutex> l(PingSeamMu());
    seam = ThePingSeam();
  }
  const bool seamed = seam.member_ping || seam.server_rtt;
  Carrier* const k = seamed ? nullptr : TheCarrier();  // the carrier's own short-locked getter, no lock of ours held
  for (const wire::Member& m : members->members) {
    if (m.number == Number()) continue;
    RoomPing p;
    p.number = m.number;
    p.name = m.name;
    if (seam.member_ping) {
      p.ms = seam.member_ping(m.number);
      p.delay_ms = p.ms;
    } else if (k) {
      p.ms = k->PingMs(m.number);
      p.delay_ms = k->DelayRttMs(m.number);
    }
    if (p.ms) p.ms = std::min(*p.ms, kMaxPingMs);
    if (p.delay_ms) p.delay_ms = std::min(*p.delay_ms, kMaxPingMs);
    out.push_back(std::move(p));
  }
  return out;
}

const char* SourceText(PingAnswer::Source source) {
  switch (source) {
    case PingAnswer::Source::kMeasured: return "measured";
    case PingAnswer::Source::kRecent: return "recent";
    case PingAnswer::Source::kServerSum: return "sum";
    default: return "fixed";
  }
}

std::optional<uint32_t> LivePingFor(uint32_t number) {
  if (number == 0u || number == Number()) return std::nullopt;
  PingSeam seam;
  {
    std::lock_guard<std::mutex> l(PingSeamMu());
    seam = ThePingSeam();
  }
  std::optional<uint32_t> measured;
  if (seam.member_ping || seam.server_rtt) {
    if (seam.member_ping) measured = seam.member_ping(number);
  } else if (Carrier* k = TheCarrier()) {
    measured = k->PingMs(number);
  }
  if (!measured) return std::nullopt;
  return std::min(*measured, kMaxPingMs);
}

PingAnswer PingFor(std::span<const uint8_t, 36> xnaddr) {
  const std::optional<uint32_t> number = NumberOfXnAddr(xnaddr);
  PingAnswer a{kFixedPingMs, PingAnswer::Source::kFixed};
  // fix round 1 (R119, F4): why a fixed answer is fixed, in the order the checks are made
  const char* why = "unknown";
  if (number && *number == Number()) why = "self";
  if (number && *number != Number()) {
    // the first listing naming the number: the joined room's copy, then the latest ROOM_LIST (rooms mutex: a copy only)
    std::optional<uint16_t> host_rtt;
    std::optional<uint32_t> recent_measured;
    const uint32_t now = Now();
    {
      Rooms& r = RM();
      std::lock_guard<std::mutex> l(r.mu);
      if (r.member && r.joined && r.joined->first == r.sid && r.joined->second.host_number == *number) {
        host_rtt = r.joined->second.host_rtt_ms;
      } else {
        for (const auto& [sid, room] : r.listed) {
          if (room.host_number == *number) {
            host_rtt = room.host_rtt_ms;
            break;
          }
        }
      }
      if (const auto it = r.recent_rtt.find(*number); it != r.recent_rtt.end()) {
        if (Since(now, it->second.seen_ms) <= kRecentPeerRttTtlMs) {
          recent_measured = it->second.ms;
        }
      }
    }
    PingSeam seam;
    {
      std::lock_guard<std::mutex> l(PingSeamMu());
      seam = ThePingSeam();
    }
    std::optional<uint32_t> measured, own;
    if (seam.member_ping || seam.server_rtt) {
      if (seam.member_ping) measured = seam.member_ping(*number);
      if (seam.server_rtt) own = seam.server_rtt();
    } else if (Carrier* k = TheCarrier()) {  // the carrier's own short-locked getters, no lock of ours held
      measured = k->PingMs(*number);
      own = k->ServerRttMs();
    }
    if (measured) {
      a = PingAnswer{std::min(*measured, kMaxPingMs), PingAnswer::Source::kMeasured};
    } else if (recent_measured) {
      a = PingAnswer{std::min(*recent_measured, kMaxPingMs), PingAnswer::Source::kRecent};
    } else if (own && host_rtt && *host_rtt != 0) {  // R21: host_rtt_ms 0 = the host never reported: none
      a = PingAnswer{uint32_t(std::min<uint64_t>(uint64_t(*own) + *host_rtt, kMaxPingMs)),
                     PingAnswer::Source::kServerSum};
    } else if (!host_rtt) {
      why = "not-listed";
    } else if (*host_rtt == 0) {
      why = "host-rtt-0";
    } else {
      why = "no-own-rtt";
    }
  }
  std::string line = "qos: ping " + (number ? std::to_string(*number) : std::string("?")) + " " +
                     std::to_string(a.ms) + " " + SourceText(a.source);
  if (a.source == PingAnswer::Source::kFixed) line += std::string(" ") + why;
  Say({line});
  return a;
}

std::optional<std::vector<uint8_t>> QosDataFor(uint64_t sid) {
  std::vector<uint8_t> d;
  {
    Rooms& r = RM();
    std::lock_guard<std::mutex> l(r.mu);
    if (sid == r.sid && r.hosting) {
      d = r.room.qos;  // (a) our own listen's data (none while none was kept)
    } else if (sid == r.sid && r.member && r.joined && r.joined->first == sid) {
      d = r.joined->second.qos;  // (b) the copy made at the join
    } else if (const auto it = r.listed.find(sid); it != r.listed.end()) {
      d = it->second.qos;  // (c) the latest ROOM_LIST
    }
  }
  if (d.empty()) return std::nullopt;  // (d), and an empty data at any step
  return d;
}

std::optional<uint64_t> HostedSid() {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  if (!r.hosting) return std::nullopt;
  return r.sid;
}

bool KeepHostedQos(uint64_t sid, std::span<const uint8_t> data) {
  if (data.empty() || data.size() > wire::kMaxQos) return false;
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  if (!r.hosting || r.sid != sid) return false;
  r.room.qos.assign(data.begin(), data.end());  // OnFrame step 5 sends it (at once when it differs from qos_sent)
  return true;
}

RoomCounters Counters() {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  return r.counters;
}

void SetLocalCatalogIndex(catalog::LocalIndex index, std::vector<uint8_t> encoded) {
  auto sp = std::make_shared<const catalog::LocalIndex>(std::move(index));
  {
    Process& p = P();
    std::lock_guard<std::mutex> l(p.catalog_mu);
    p.local_catalog_index = std::move(sp);
    p.local_catalog_bytes = encoded;
  }
  if (Client* c = TheClient()) c->SetLocalCatalog(std::move(encoded));
}

std::shared_ptr<const catalog::LocalIndex> LocalCatalogIndex() {
  Process& p = P();
  std::lock_guard<std::mutex> l(p.catalog_mu);
  return p.local_catalog_index;
}

std::optional<catalog::Catalog> MemberCatalogCopy(uint32_t number) {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  if (r.sid == 0) return std::nullopt;
  const auto it = r.member_catalogs.find(number);
  if (it == r.member_catalogs.end() || it->second.entries.empty()) return std::nullopt;
  return it->second;
}

bool AnyRemoteOutfits() {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  if (r.sid == 0) return false;
  for (const auto& [num, cat] : r.member_catalogs) {
    if (catalog::HasAnyOutfits(cat)) return true;
  }
  return false;
}

namespace {
// Match-wait Task 8b, the test switch's drop: true = this datagram is lost (as if sent).
bool SimDropsEndAck(std::span<const uint8_t> d) {
  if (!g_sim_drop_end_acks.load(std::memory_order_relaxed)) return false;
  const uint32_t now = Now();  // before the lock: Now takes the clock's own
  {
    std::lock_guard<std::mutex> l(g_end_ack_mu);
    if (!g_end_ack_dropper.Drop(d, now)) return false;
  }
  Say({"test: end ack dropped"});
  return true;
}

// Match-wait Task 8b Part 2: the end notice d (IsEndNotice) the game sends to `to` is kept for ResendEnd when it is the
// one of the match that is ending now (the block is guest memory, read without a lock, on the thread of the game's own
// send). Whatever the carrier says to it: a destination it refuses may be a member when the notice is sent again.
void KeepEndNotice(uint32_t to, std::span<const uint8_t> d) {
  const uint8_t* block = g_match_block.load(std::memory_order_relaxed);
  if (block == nullptr) return;
  const match::NetmatchView v = match::ReadNetmatch(block);
  if (!match::IsCurrentEndNotice(d, v)) return;
  std::lock_guard<std::mutex> l(g_end_ack_mu);
  g_end_keep.Note(v.match_id, d, to);
}

class LivePort final : public net::CarrierPort {
 public:
  bool Send(uint32_t to, std::span<const uint8_t> d) override {
    if (SimDropsEndAck(d)) return true;
    if (match::IsEndNotice(d)) KeepEndNotice(to, d);
    Carrier* k = TheCarrier();
    return k != nullptr && k->SendFromGame(to, d);
  }
  bool Recv(std::vector<uint8_t>* d, uint32_t* from) override {
    if (!t_inputs_only) {  // what a rollback undid comes first (LobbyReplayHead)
      std::lock_guard<std::mutex> l(g_replay_mu);
      if (auto g = g_replay.Next()) {
        g_replay.Took(g->from, g->d);
        *from = g->from;
        *d = std::move(g->d);
        return true;
      }
    }
    Carrier* k = TheCarrier();
    uint32_t refused = 0;
    const bool got = match::RecvGuarded(
        [k](match::Bytes* out, uint32_t* out_from) {
          if (k == nullptr) return false;
          if (t_inputs_only) return k->RecvInputForGame(*t_inputs_only, out, out_from);  // Task 8a
          return k->RecvForGame(out, out_from);
        },
        // The block is guest memory, read without a lock. A torn read (an id half written) may refuse one input; the
        // game's own stall-and-resend path then asks for it again: the step sub_8242F6E0 counts its stalled frames
        // down from 4 (+68) and on the fifth sends the request (generated/default/dead_or_alive_4_recomp.11.cpp
        // :18722-18738, :18868-18929: a type-9 control with tick + 1 and the top bit). In state 1 (:18760-18770) that
        // frame repeats the start control instead.
        []() -> std::optional<match::NetmatchView> {
          const uint8_t* block = g_match_block.load(std::memory_order_relaxed);
          if (block == nullptr) return std::nullopt;
          g_match_guard_on.store(true, std::memory_order_relaxed);
          return match::ReadNetmatch(block);
        },
        d, from, &refused);
    if (refused != 0) g_nonmember_inputs.fetch_add(refused, std::memory_order_relaxed);
    if (got) {
      std::lock_guard<std::mutex> l(g_replay_mu);
      g_replay.Took(*from, *d);
    }
    return got;
  }
  bool IsMember(uint32_t n) const override {
    const uint32_t self = Number();
    Rooms& r = RM();
    std::lock_guard<std::mutex> l(r.mu);
    if (!r.members || n == 0 || n == self) return false;
    for (const wire::Member& m : r.members->members) {
      if (m.number == n) return true;
    }
    return false;
  }
  uint32_t Self() const override { return Number(); }
};
}  // namespace

InputsOnly::InputsOnly(uint64_t match_id) {
  if (t_inputs_only) return;  // an inner one changes nothing (nothing nests today)
  t_inputs_only = match_id;
  owner_ = true;
}
InputsOnly::~InputsOnly() {
  if (owner_) t_inputs_only.reset();
}

net::CarrierPort& GamePort() {
  static LivePort* port = new LivePort;
  return *port;
}

// Match-wait Task 8b Part 2 (rpo_live.h)
int ResendEnd(uint64_t match_id) {
  match::Bytes d;
  std::vector<uint32_t> to;
  {
    std::lock_guard<std::mutex> l(g_end_ack_mu);
    if (!g_end_keep.For(match_id, &d, &to)) return 0;
  }
  Carrier* k = TheCarrier();
  if (k == nullptr) return 0;
  int taken = 0;
  for (uint32_t n : to) taken += k->SendFromGame(n, d) ? 1 : 0;
  return taken;
}

void ClearEnd() {
  std::lock_guard<std::mutex> l(g_end_ack_mu);
  g_end_keep.Clear();
}

bool SendReadyPacket(uint64_t to_xuid, std::span<const uint8_t> bytes) {
  const std::optional<uint32_t> n = NumberOfXuid(to_xuid);
  if (!n) return false;
  Carrier* k = TheCarrier();
  return k != nullptr && k->SendFromGame(*n, bytes);
}

void SetReadyPacketSink(std::function<void(uint32_t from, std::span<const uint8_t> payload)> sink) {
  std::lock_guard<std::mutex> l(g_ready_sink_mu);
  g_ready_sink = std::move(sink);
}

void SetLocalRollbackWindow(uint8_t window) {
  g_local_rb_window.store(window > 8u ? 8u : window, std::memory_order_relaxed);
}

uint8_t LocalRollbackWindow() { return g_local_rb_window.load(std::memory_order_relaxed); }

uint8_t PeerRollbackWindow(uint32_t number) {
  std::lock_guard<std::mutex> l(g_peer_rb_mu);
  const auto it = g_peer_rb_windows.find(number);
  return it != g_peer_rb_windows.end() ? it->second : 0u;
}

void BroadcastRbCap(std::span<const uint8_t> bytes) {
  Carrier* k = TheCarrier();
  if (!k) return;
  const std::optional<wire::Members> m = CurrentMembers();
  if (!m) return;
  const uint32_t self = Number();
  for (const auto& mb : m->members) {
    if (mb.number != 0 && mb.number != self) {
      k->SendFromGame(mb.number, bytes);
    }
  }
}

void LobbyReplayHead(uint32_t tick) {
  std::lock_guard<std::mutex> l(g_replay_mu);
  g_replay.Head(tick);
}

std::vector<uint8_t> LobbyReplayRewind(uint32_t cut_tick) {
  std::lock_guard<std::mutex> l(g_replay_mu);
  return g_replay.Rewind(cut_tick);
}

void LobbyReplayOff() {
  std::lock_guard<std::mutex> l(g_replay_mu);
  g_replay.Off();
}

void OnFightRow(uint64_t match_id, uint32_t tick, uint64_t side0, uint64_t side1, uint64_t random) {
  Carrier* k = TheCarrier();
  const uint8_t* block = g_match_block.load(std::memory_order_relaxed);
  if (k == nullptr || block == nullptr) return;
  // The other fighters: the match table's ids. A row of a match that is over by now, or a copy that only watches: out.
  const match::NetmatchView v = match::ReadNetmatch(block);
  if (v.match_id != match_id) return;
  const uint32_t self = Number();
  std::vector<uint32_t> others;
  bool fighter = false;
  for (uint32_t i = 0; i < std::min(v.members, match::kNmMaxIds); ++i) {
    const std::optional<uint32_t> n = NumberOfXuid(v.ids[i]);
    if (!n) continue;
    if (*n == self) {
      fighter = true;
    } else {
      others.push_back(*n);
    }
  }
  if (!fighter || others.empty()) return;

  std::vector<desync::Watch::Found> found;
  const bool due = desync::Due(tick);
  const desync::Check ours{desync::MatchKey(match_id), tick, desync::PackState(side0, side1, random)};
  std::string clean;
  {
    std::lock_guard<std::mutex> l(g_desync_mu);
    if (due) found = g_desync_watch.NoteOurs(ours, others);
    for (; !g_desync_in.empty(); g_desync_in.pop_front()) {
      const auto& [from, theirs] = g_desync_in.front();
      if (const auto f = g_desync_watch.NoteTheirs(from, theirs)) found.push_back(*f);
    }
    if (const uint32_t n = g_desync_watch.TakeClean()) clean = desync::CleanLine(ours.match, n);
  }
  if (due) {
    const auto packet = desync::Pack(ours);
    for (const uint32_t n : others) k->SendFromGame(n, packet);
  }
  if (!clean.empty()) Say({"desync: " + clean});
  for (const auto& f : found) {
    std::string name;
    if (const std::optional<wire::Members> m = CurrentMembers()) {
      for (const auto& mb : m->members) {
        if (mb.number == f.from) name = mb.name;
      }
    }
    Say({"desync: " + desync::FoundLine(f, name)});
    ShowToast(desync::FoundNotice(name));
  }
}

// ======== Stats through the server (Task 16a; rpo_live.h) ========

std::filesystem::path UnsentFile(const std::filesystem::path& user_data) {
  return user_data / "online" / "unsent_stats.bin";
}

namespace {

std::string Hex64(uint64_t v) {
  char t[24];
  std::snprintf(t, sizeof t, "%016llx", static_cast<unsigned long long>(v));
  return t;
}

void StatsSay(const std::string& line) { Say(std::vector<std::string>{line}); }

void CountStats(uint32_t StatsCounters::*field) {
  Process& p = P();
  std::lock_guard<std::mutex> l(p.stats_mu);
  ++(p.stats_count.*field);
}

}  // namespace

WriteOutcome StatsWrite(uint64_t xuid, const std::vector<std::pair<uint32_t, rp::meet::Record>>& views) {
  Process& p = P();
  if (xuid != Xuid()) {  // settled item 6: the game only ever writes its own player (calls.md:408)
    stats::detail::Stop("stats: a write names another player");
    CountStats(&StatsCounters::other_xuid);
    StatsSay("stats: write dropped: it names another player (xuid " + Hex64(xuid) + ")");
    return {WriteFate::kOtherXuid, "another player"};
  }
  const uint32_t left_before = p.views.counters().left_out;
  wire::StatsWrite w = p.views.Apply(xuid, views);
  for (const auto& v : views) {
    p.boards.MarkStale(v.first);  // Task 16b (R149): an own write makes its views' pages stale
    if (const std::optional<uint32_t> agg = AggregateViewForSource(v.first)) {
      p.boards.MarkStale(*agg);
    }
  }
  const uint32_t left = p.views.counters().left_out - left_before;
  if (left != 0) {
    StatsSay("stats: " + std::to_string(left) + (left == 1 ? " property" : " properties") + " left out (no wire form)");
  }
  // Task 7: strip GP property 0x2018 on leaderboard views 0x0E/0x0F before queueing STATS_WRITE so unsent_stats.bin
  // never holds redundant GP writes that server/internal/store/store.go ignores.
  for (auto vit = w.views.begin(); vit != w.views.end();) {
    if (vit->view_id == 0x0Eu || vit->view_id == 0x0Fu) {
      vit->props.erase(
          std::remove_if(vit->props.begin(), vit->props.end(),
                         [](const wire::Prop& prop) { return prop.prop_id == 0x2018u; }),
          vit->props.end());
    }
    if (vit->props.empty()) {
      vit = w.views.erase(vit);
    } else {
      ++vit;
    }
  }
  if (!Online()) {
    CountStats(&StatsCounters::offline_not_sent);
    StatsSay("stats: write not sent (offline start)");
    return {WriteFate::kOfflineStart, "offline start"};
  }
  if (w.views.empty()) {
    return {};
  }
  // fix round 1 (F1): pending BEFORE the hand-over (its ACK may reach the outbox before QueueStatsWrite returns)
  for (const wire::View& v : w.views) p.boards.WriteQueued(v.view_id);
  if (!p.client || !p.client->QueueStatsWrite(wire::Encode(w))) {
    for (const wire::View& v : w.views) p.boards.WriteAcked(v.view_id);  // refused: never sent, never acked
    CountStats(&StatsCounters::client_ended);
    StatsSay("stats: write not kept (client ended)");
    return {WriteFate::kClientEnded, "client ended"};
  }
  CountStats(&StatsCounters::queued);
  StatsSay("stats: write queued (" + std::to_string(w.views.size()) + " view(s))");
  return {};
}

std::optional<rp::meet::Record> StatsRead(uint64_t id, uint32_t view) {
  if (!Started()) return std::nullopt;
  if (id != Xuid()) {  // R128: only the player's own rows are kept
    CountStats(&StatsCounters::other_reads);
    StatsSay("stats: read of another player (xuid " + Hex64(id) + "): no row");
    return std::nullopt;
  }
  return P().views.Read(view);
}

StatsCounters StatsCount() {
  Process& p = P();
  std::lock_guard<std::mutex> l(p.stats_mu);
  return p.stats_count;
}

// ======== Ranking boards through the server (Task 16b; rpo_live.h) ========

namespace {

// OnFrame step 9's state: the live board tickets and their keys, the sign-ins seen, the counters. `mu` is held across
// step 9 (the client's short-locked Submit/Take and Boards' leaf calls only; neither calls back) and by BoardCount.
// M1 B3 (R328): the test switch (SetBoardTest; rpo_live.h) and the pages its delay holds back, under Fetch::mu.
struct BoardTest {
  enum class Kind { kOff, kDelay, kFail } kind = Kind::kOff;
  uint32_t delay_ms = 0;
};
struct Delayed {
  stats::BoardKey key;
  wire::BoardPage page;
  uint32_t arrived = 0;  // step 9's now when (a) took it
};
struct Fetch {
  std::mutex mu;
  std::map<uint32_t, stats::BoardKey> tickets;
  uint32_t signins_seen = 0;
  BoardCounters counters;
  BoardTest test;                       // M1 B3 (R328)
  std::vector<Delayed> delayed;         // M1 B3 (R328): oldest first
  std::vector<std::string> test_lines;  // M1 B3: SetBoardTest's line made before the log existed, said by step 9
};
Fetch& FX() {
  static Fetch* f = new Fetch;  // never destroyed, like Process
  return *f;
}

// R328's values: "delay:<ms>" (decimal digits only, 1-60000), "fail"; no value for anything else.
std::optional<BoardTest> ParseBoardTest(std::string_view v) {
  BoardTest t;
  if (v == "fail") {
    t.kind = BoardTest::Kind::kFail;
    return t;
  }
  constexpr std::string_view kDelay = "delay:";
  if (!v.starts_with(kDelay)) return std::nullopt;
  const std::string_view digits = v.substr(kDelay.size());
  if (digits.empty() || digits.size() > 5) return std::nullopt;  // 60000 has 5 digits
  uint32_t ms = 0;
  for (const char c : digits) {
    if (c < '0' || c > '9') return std::nullopt;
    ms = ms * 10 + uint32_t(c - '0');
  }
  if (ms < 1 || ms > 60000) return std::nullopt;
  t.kind = BoardTest::Kind::kDelay;
  t.delay_ms = ms;
  return t;
}

}  // namespace

void ResetBoardsForTest() {
  P().boards.Clear();
  Fetch& f = FX();
  std::lock_guard<std::mutex> l(f.mu);
  f.tickets.clear();
  f.signins_seen = 0;
  f.counters = {};
  f.test = {};  // M1 B3: the test switch off, nothing held back, no line waiting
  f.delayed.clear();
  f.test_lines.clear();
}

void SetBoardTest(std::string_view value) {
  const std::optional<BoardTest> t = ParseBoardTest(value);
  std::string line;
  if (t && t->kind == BoardTest::Kind::kDelay) {
    line = "boards: test switch delay " + std::to_string(t->delay_ms) + " ms";
  } else if (t) {
    line = "boards: test switch fail";
  } else if (!value.empty()) {
    line = "boards: test switch \"" + std::string(value) + "\" not understood (off)";
  }
  const bool now = static_cast<bool>(P().log);  // Install calls this before AtPostSetup gives the log
  {
    Fetch& f = FX();
    std::lock_guard<std::mutex> l(f.mu);
    f.test = t.value_or(BoardTest{});
    if (!line.empty() && !now) f.test_lines.push_back(line);
  }
  if (!line.empty() && now) StatsSay(line);
}

// M1 B3 (R314): the board holds' reads (rpo_live.h). BoardWait's fresh is Get's answer as is: a fresh page of no row
// is NOT turned into "missing" as BoardFor does (:"never answered as 0 rows" below), since Decide's rows 5 and 6 read
// it (re-key to the top page, or the own row). client_up is BoardFor's "a client" test (P().client, its "own row (no
// client)"), nothing more. No line, no Want, no counter.
board_hold::BoardState BoardWait(const stats::BoardKey& key) {
  const stats::Boards& b = P().boards;
  board_hold::BoardState s;
  s.fresh = b.Get(key, Now());
  s.fate = b.Fate(key);
  s.sent_ms = b.SentAt(key);
  s.client_up = P().client != nullptr;
  return s;
}

stats::WantResult BoardWantFirst(const stats::BoardKey& key) { return P().boards.WantFirst(key); }

uint32_t BoardNow() { return Now(); }

std::optional<wire::BoardPage> BoardFor(uint32_t type, uint64_t pivot, uint32_t rows,
                                        const std::vector<rp::stats::View>& views) {
  const uint32_t now = Now();
  std::string outcome;
  std::optional<wire::BoardPage> page;
  if (!Online()) {
    outcome = "own row (offline)";
  } else if (!P().client) {
    outcome = "own row (no client)";
  } else if (const stats::BoardAsk ask = stats::AskFor(type, pivot, rows, views); !ask.key) {
    outcome = "own row (" + ask.reason + ")";
  } else {
    stats::Boards& b = P().boards;
    page = b.Get(*ask.key, now);
    if (!page) {
      outcome = b.Held(*ask.key) ? "own row (stale)" : "own row (missing)";
      b.Want(*ask.key);
    } else if (page->rows.empty()) {  // never answered as 0 rows (rows_ptr 0 crashes the game); fresh: not wanted
      page.reset();
      outcome = "own row (missing)";
    } else {
      outcome = "page (" + std::to_string(page->rows.size()) + " rows, total " + std::to_string(page->total) + ")";
    }
  }
  char t[96];
  std::snprintf(t, sizeof t, "boards: create view 0x%08X type %u rows %u -> ", views.empty() ? 0u : views[0].id, type,
                rows);
  StatsSay(t + outcome);
  return page;
}

void BoardsFrame(Client& c, uint32_t now) {
  Process& p = P();
  Fetch& f = FX();
  std::vector<std::string> lines;
  {
    std::lock_guard<std::mutex> l(f.mu);
    lines.swap(f.test_lines);  // M1 B3: SetBoardTest's line made before the log existed
    const auto drop = [&](const stats::BoardKey& key, const std::string& why) {
      p.boards.Done(key, true);  // M1 B3: a drop (kFailed for the board holds)
      ++f.counters.dropped;
      char t[64];
      std::snprintf(t, sizeof t, "boards: fetch of view 0x%08X dropped (", key.view);
      lines.push_back(t + why + ")");
    };
    const auto put = [&](const stats::BoardKey& key, wire::BoardPage page) {
      if (std::string why; !p.boards.Put(key, std::move(page), now, &why)) {
        drop(key, why);  // "mismatch" or "rank 0" (fix round 1)
      } else {
        p.boards.Done(key, false);  // M1 B3: Put (fresh or stored stale)
        ++f.counters.pages;
      }
    };
    // M1 B3 (R328): the pages the test switch's delay held back, each Put at the first step at or after its arrival +
    // delay (board_hold::AgeMs, R324: a negative age is 0); all of them once the switch is no longer a delay
    for (auto it = f.delayed.begin(); it != f.delayed.end();) {
      if (f.test.kind == BoardTest::Kind::kDelay && board_hold::AgeMs(now, it->arrived) < f.test.delay_ms) {
        ++it;
        continue;
      }
      put(it->key, std::move(it->page));
      it = f.delayed.erase(it);
    }
    // (a) every live ticket is Taken (any reply may be ACK 7)
    for (auto it = f.tickets.begin(); it != f.tickets.end();) {
      uint8_t type = 0;
      std::vector<uint8_t> body;
      const Client::Poll poll = c.Take(it->first, &type, &body);
      if (poll == Client::Poll::kWaiting) {
        ++it;
        continue;
      }
      const stats::BoardKey key = it->second;
      it = f.tickets.erase(it);
      if (poll == Client::Poll::kFailed) {
        drop(key, "failed");
      } else if (type == wire::kTypeAck) {
        const std::optional<wire::Ack> a = wire::DecodeAck(body);
        drop(key, a ? "ack " + std::to_string(a->status) : std::string("malformed"));
      } else if (type != wire::kTypeBoard) {
        drop(key, "type " + std::to_string(type));
      } else if (f.test.kind == BoardTest::Kind::kFail) {
        drop(key, "test fail");  // M1 B3 (R328): a BOARD reply made a drop
      } else if (std::optional<wire::Board> b = wire::DecodeBoard(body); !b) {
        drop(key, "malformed");
      } else if (f.test.kind == BoardTest::Kind::kDelay) {
        f.delayed.push_back(Delayed{key, std::move(b->page), now});  // M1 B3 (R328): Put by a later step
        ++f.counters.test_delayed;
      } else {
        put(key, std::move(b->page));
      }
    }
    // (b) a sign-in (the first one this step sees, then each re-sign-in): the own pages of kPrefetchViews (D11)
    const uint32_t signins = c.signins();
    if (int32_t(signins - f.signins_seen) > 0) {
      f.signins_seen = signins;
      ++f.counters.prefetches;
      for (const uint32_t view : kPrefetchViews) {
        if (const stats::BoardAsk a = stats::AskFor(0, Xuid(), 10, {rp::stats::View{view, {}}}); a.key) {
          p.boards.Want(*a.key);
        }
      }
    }
    // (c) the wants, while fewer than kMaxBoardFetches tickets are live
    while (f.tickets.size() < kMaxBoardFetches) {
      const std::optional<stats::BoardKey> key = p.boards.NextWant(Now());  // M1 B3: the send time (G3)
      if (!key) break;
      wire::BoardRead q;
      q.view_id = key->view;
      q.rating_prop = stats::RatingPropOf(key->view).value_or(0);  // a key from AskFor always has one
      q.mode = key->mode;
      q.start_rank = key->start_rank;
      q.xuid = key->xuid;
      q.rows = key->rows;
      const uint32_t t = c.Submit(wire::kTypeBoardRead, wire::Encode(q));
      if (t == 0) {
        drop(*key, "no ticket");
        continue;
      }
      f.tickets[t] = *key;
      ++f.counters.sent;
    }
  }
  Say(lines);
}

BoardCounters BoardCount() {
  Fetch& f = FX();
  std::lock_guard<std::mutex> l(f.mu);
  return f.counters;
}

stats::BoardsCounters BoardsCacheCount() { return P().boards.counters(); }

uint32_t BoardsPendingWrites(uint32_t view) { return P().boards.PendingWrites(view); }

uint16_t ZackCashPct() {
  if (!Online()) return wire::kMinZackCashPct;
  Process& p = P();
  std::lock_guard<std::mutex> l(p.promos_mu);
  return p.promos.zack_cash_pct();
}

std::optional<wire::PromoItem> NextPendingPromoPopup() {
  Process& p = P();
  std::lock_guard<std::mutex> l(p.promos_mu);
  return p.promos.NextPendingPopup();
}

void CompletePromoPopup(const std::string& id) {
  Process& p = P();
  {
    std::lock_guard<std::mutex> l(p.promos_mu);
    p.promos.MarkPopupClaimed(id);
  }
  Client* c = Started() ? p.client : nullptr;
  if (c) c->ClaimPromo(id, wire::kPromoStagePopup);
}

promos::ShopDecision DecideShopPromo(uint32_t owned_lobby_mask) {
  Process& p = P();
  std::lock_guard<std::mutex> l(p.promos_mu);
  return p.promos.DecideShopAction(owned_lobby_mask);
}

void CompletePromoLobby(std::string_view promo_id, uint8_t lobby_id) {
  Process& p = P();
  {
    std::lock_guard<std::mutex> l(p.promos_mu);
    p.promos.MarkLobbyClaimed(std::string(promo_id));
  }
  Client* c = Started() ? p.client : nullptr;
  if (c) c->ClaimPromo(promo_id, wire::kPromoStageLobby, lobby_id);
}

bool SyncCompletePromoLobby(std::string_view promo_id, uint8_t picked_lobby_id) {
  if (!Online()) return false;
  Process& p = P();
  Client* c = p.client;
  if (!c) return false;
  if (!c->SyncPromoClaim(promo_id, wire::kPromoStageLobby, picked_lobby_id)) return false;
  {
    std::lock_guard<std::mutex> l(p.promos_mu);
    p.promos.MarkLobbyClaimed(std::string(promo_id));
  }
  return true;
}

std::optional<economy::State> SyncCompletePromoPresent(std::string_view promo_id, std::vector<uint8_t> owned_z) {
  if (!Online()) return std::nullopt;
  Process& p = P();
  Client* c = p.client;
  if (!c) return std::nullopt;
  uint64_t rev_before = 0;
  {
    std::lock_guard<std::mutex> l(p.economy_mu);
    rev_before = p.economy_revision;
  }
  wire::PromoPresentClaim msg;
  msg.id = std::string(promo_id);
  msg.owned_z = owned_z;
  if (!c->SendPromoPresentClaim(msg)) return std::nullopt;
  {
    std::lock_guard<std::mutex> l(p.promos_mu);
    p.promos.MarkPresentClaimed(promo_id);
  }
  std::unique_lock<std::mutex> l(p.economy_mu);
  p.economy_cv.wait_for(l, std::chrono::milliseconds(1000),
                        [&] { return p.economy_revision != rev_before && p.economy.has_value(); });
  if (!p.economy) return std::nullopt;
  if (p.economy_revision == rev_before && !owned_z.empty()) {
    if (auto decoded = economy::DecompressBlobExact(owned_z, economy::kOwnedSize)) {
      p.economy->owned = std::move(*decoded);
    }
  }
  return p.economy;
}

void CompletePromoPresentSilent(std::string_view promo_id) {
  Process& p = P();
  {
    std::lock_guard<std::mutex> l(p.promos_mu);
    p.promos.MarkPresentClaimed(promo_id);
  }
  Client* c = Started() ? p.client : nullptr;
  if (c) {
    c->PostPromoPresentClaim(wire::PromoPresentClaim{std::string(promo_id), {}});
  }
}

std::optional<economy::State> CurrentEconomy() {
  Process& p = P();
  std::lock_guard<std::mutex> l(p.economy_mu);
  return p.economy;
}

std::optional<EconomySnapshot> CurrentEconomySnapshot() {
  Process& p = P();
  std::lock_guard<std::mutex> l(p.economy_mu);
  if (!p.economy) return std::nullopt;
  return EconomySnapshot{*p.economy, p.economy_revision};
}

bool NeedsEconomyHydration() {
  Process& p = P();
  std::lock_guard<std::mutex> l(p.economy_mu);
  if (!p.economy || !p.economy->loaded) return false;
  if (p.economy->migration_eligible && !p.economy->migrated) return false;
  return (p.hydrated_revision != p.economy_revision) || (p.hydrated_epoch != p.economy->reset_epoch) ||
         !p.economy->hydrated_once;
}

void MarkEconomyHydrated(uint32_t epoch) {
  Process& p = P();
  std::lock_guard<std::mutex> l(p.economy_mu);
  p.hydrated_revision = p.economy_revision;
  p.hydrated_epoch = epoch;
  if (p.economy) p.economy->hydrated_once = true;
}

bool MarkEconomyHydratedRevision(uint32_t epoch, uint64_t revision) {
  Process& p = P();
  std::lock_guard<std::mutex> l(p.economy_mu);
  if (!p.economy || p.economy_revision != revision) return false;
  p.hydrated_revision = revision;
  p.hydrated_epoch = epoch;
  p.economy->hydrated_once = true;
  return true;
}

bool NeedsEconomyMigration() {
  Process& p = P();
  std::lock_guard<std::mutex> l(p.economy_mu);
  return p.economy && p.economy->loaded && p.economy->migration_eligible && !p.economy->migrated &&
         !p.migration_in_flight;
}

bool IsEconomyMigrationPending() {
  Process& p = P();
  std::lock_guard<std::mutex> l(p.economy_mu);
  return p.economy && p.economy->loaded && p.economy->migration_eligible && !p.economy->migrated;
}

bool SubmitEconomyMigration(const wire::EconomyMigrate& msg) {
  if (!Online()) return false;
  Process& p = P();
  Client* c = p.client;
  if (!c) return false;
  {
    std::lock_guard<std::mutex> l(p.economy_mu);
    if (!p.economy || !p.economy->loaded || !p.economy->migration_eligible || p.economy->migrated ||
        p.migration_in_flight) {
      return false;
    }
    p.migration_in_flight = true;
  }
  if (!c->SendEconomyMigrate(msg)) {
    std::lock_guard<std::mutex> l(p.economy_mu);
    p.migration_in_flight = false;
    return false;
  }
  return true;
}

std::optional<economy::State> SyncEconomyBuy(const wire::EconomyBuy& msg) {
  if (!Online()) return std::nullopt;
  Process& p = P();
  Client* c = p.client;
  if (!c) return std::nullopt;
  const std::optional<wire::EconomyState> res = c->SyncEconomyBuy(msg);
  if (!res) return std::nullopt;
  return economy::FromWire(*res);
}

std::optional<economy::State> SyncEconomyMilestone(const wire::EconomyMilestone& msg) {
  if (!Online()) return std::nullopt;
  Process& p = P();
  Client* c = p.client;
  if (!c) return std::nullopt;
  const std::optional<wire::EconomyState> res = c->SyncEconomyMilestone(msg);
  if (!res) return std::nullopt;
  return economy::FromWire(*res);
}

bool SendEconomyEquip(const wire::EconomyEquip& msg) {
  if (!Online()) return false;
  Process& p = P();
  if (!p.client || !p.client->SendEconomyEquip(msg)) return false;
  if (auto decoded = economy::DecompressBlobExact(msg.equip_z, economy::kEquipSize)) {
    std::lock_guard<std::mutex> l(p.economy_mu);
    if (p.economy && p.economy->loaded) {
      p.economy->equip = std::move(*decoded);
    }
  }
  return true;
}

bool SendMatchStart(const wire::MatchStart& msg) {
  if (!Online()) return false;
  Process& p = P();
  return p.client && p.client->SendMatchStart(msg);
}

bool SendMatchStartEx(const wire::MatchStartEx& msg) {
  if (!Online()) return false;
  Process& p = P();
  return p.client && p.client->SendMatchStartEx(msg);
}

bool SendMatchResult(const wire::MatchResult& msg) {
  if (!Online()) return false;
  Process& p = P();
  return p.client && p.client->SendMatchResult(msg);
}

bool SendRoomBonusClaim(const wire::RoomBonusClaim& msg) {
  if (!Online()) return false;
  Process& p = P();
  return p.client && p.client->SendRoomBonusClaim(msg);
}

std::optional<wire::MatchSettled> TakePendingMatchSettled() {
  Process& p = P();
  std::lock_guard<std::mutex> l(p.match_settled_mu);
  if (p.match_settled.empty()) return std::nullopt;
  wire::MatchSettled out = p.match_settled.front();
  p.match_settled.pop_front();
  return out;
}

std::optional<std::array<uint8_t, 8>> CurrentRoomSid() {
  const uint64_t sid = CurrentSid();
  if (sid == 0) return std::nullopt;
  return SidBytes(sid);
}

// ======== Friends, Rich Presence & Invites (types 80..93; rpo_friends.h) ========

namespace {

struct FriendsRt {
  friends::Store store;  // leaf mutex inside Store
  std::atomic<bool> notices_on{true};
  std::atomic<bool> online_notices_on{true};
  std::atomic<bool> live_notify_ready{false};

  // Never nested with RM().mu or store's internal mutex; callbacks never invoked under mu.
  std::mutex mu;
  uint32_t search_ticket = 0;
  struct PendingAction {
    uint32_t ticket = 0;
    uint8_t op = 0;
    uint32_t target_number = 0;
    std::string target_name;
  };
  std::vector<PendingAction> action_tickets;
  struct PendingInvite {
    uint32_t ticket = 0;
    std::string target_name;
  };
  std::vector<PendingInvite> invite_tickets;
  struct PendingLookup {
    uint32_t ticket = 0;
    uint64_t sid = 0;
    uint64_t inviter_xuid = 0;
    std::function<void()> on_ready_close_menu;
  };
  std::optional<PendingLookup> lookup_ticket;
  struct PendingPreflight {
    enum class Stage { kProbeReq, kProbing } stage = Stage::kProbeReq;
    uint32_t ticket = 0;
    uint64_t sid = 0;
    uint64_t inviter_xuid = 0;
    wire::RoomEntry room;
    uint8_t effective_cap = 0;
    uint16_t max_ping_ms = 0;
    wire::Token probe_token{};
    std::function<void()> on_ready_close_menu;
  };
  std::optional<PendingPreflight> preflight;
  std::optional<StashedPreflight> stashed_preflight;

  // Pending invite-join handoff to XLive/XEX hooks (rp_live.cpp)
  bool invite_notify_pending = false;
  std::optional<std::array<uint8_t, friends::kXInviteInfoSize>> pending_invite_info;
  std::optional<std::pair<uint64_t, wire::RoomEntry>> pending_invite_room;

  // Local Rich Presence state
  uint32_t presence_ctx = 0;
  uint32_t mode_ctx = 0;
  bool p2p_active = false;
  std::optional<friends::Activity> last_posted_activity;
};

FriendsRt& FR() {
  static FriendsRt* f = new FriendsRt;  // never destroyed, like Process and Rooms
  return *f;
}

void ResetFriendsCommon(FriendsRt& fr) {
  fr.store.Reset();
  std::optional<wire::Token> cancel_probe_token;
  {
    std::lock_guard<std::mutex> l(fr.mu);
    if (fr.preflight && fr.preflight->stage == FriendsRt::PendingPreflight::Stage::kProbing) {
      cancel_probe_token = fr.preflight->probe_token;
    }
    fr.search_ticket = 0;
    fr.action_tickets.clear();
    fr.invite_tickets.clear();
    fr.lookup_ticket.reset();
    fr.preflight.reset();
    fr.stashed_preflight.reset();
    fr.invite_notify_pending = false;
    fr.pending_invite_info.reset();
    fr.pending_invite_room.reset();
    fr.presence_ctx = 0;
    fr.mode_ctx = 0;
    fr.p2p_active = false;
    fr.last_posted_activity.reset();
  }
  if (cancel_probe_token) {
    if (Carrier* k = TheCarrier()) k->CancelPreJoinProbe(*cancel_probe_token);
  }
}

std::string CheckFriendsJoinGuardsLocked(FriendsRt& fr, uint64_t sid, uint64_t cur_sid, bool in_rpo_room,
                                         bool r_in_match, bool carrier_up) {
  const bool in_online_match =
      in_rpo_room && (r_in_match || fr.presence_ctx == 8u || fr.presence_ctx == 9u || fr.presence_ctx == 10u);
  if (fr.p2p_active) return "Leave your current 1v1 session before joining a DOA ONLINE lobby.";
  if (!carrier_up) return "DOA ONLINE is offline.";
  if (cur_sid != 0 && cur_sid == sid) return "You are already in this lobby.";
  if (in_online_match) return "Finish or leave your current online match before joining another lobby.";
  if (!fr.live_notify_ready.load(std::memory_order_acquire)) {
    return "Wait until the game finishes loading to join a lobby.";
  }
  return {};
}

void ReadRoomJoinGuardState(uint64_t* cur_sid, bool* in_rpo_room, bool* r_in_match) {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  *cur_sid = r.sid;
  *in_rpo_room = (r.sid != 0 && (r.hosting || r.member));
  *r_in_match = r.in_match;
}

void FinishFriendsJoinSuccess(FriendsRt& fr, uint64_t sid, uint64_t inviter_xuid, const wire::RoomEntry& room,
                              bool invited, uint8_t effective_cap, uint16_t max_ping_ms,
                              std::optional<StashedPreflight> stashed,
                              std::function<void()> on_ready_close_menu, uint64_t now_ms) {
  uint64_t cur_sid = 0;
  bool in_rpo_room = false;
  bool r_in_match = false;
  ReadRoomJoinGuardState(&cur_sid, &in_rpo_room, &r_in_match);
  const bool carrier_up = CarrierRunning();
  const uint64_t inviter = inviter_xuid != 0 ? inviter_xuid : rpo::XuidOf(room.host_number);
  const std::array<uint8_t, friends::kXInviteInfoSize> info =
      friends::BuildXInviteInfo(Xuid(), inviter, sid, room.host_number);
  std::string guard_err;
  {
    std::lock_guard<std::mutex> l(fr.mu);
    guard_err = CheckFriendsJoinGuardsLocked(fr, sid, cur_sid, in_rpo_room, r_in_match, carrier_up);
    if (guard_err.empty()) {
      fr.stashed_preflight = std::move(stashed);
      fr.pending_invite_info = info;
      fr.pending_invite_room = std::make_pair(sid, room);
      fr.invite_notify_pending = true;
    } else {
      fr.stashed_preflight.reset();
    }
  }
  if (!guard_err.empty()) {
    fr.store.SetJoinBusy(false);
    fr.store.SetNotice(std::move(guard_err), true, now_ms);
    return;
  }
  {
    Rooms& r = RM();
    std::lock_guard<std::mutex> l(r.mu);
    const uint8_t cap = effective_cap != 0 ? effective_cap : room.total;
    const auto rec = wire::DecodeRecord(room.record);
    r.listed[sid] = ListedRoom{room.host_number, room.host_rtt_ms, room.qos, cap, max_ping_ms,
                               rec ? ReadRecordMaxPing(*rec) : uint16_t{0}, invited,
                               rec && ReadRecordAlpha152(*rec)};
  }
  fr.store.ClearInvitesForSid(SidBytes(sid));
  fr.store.SetJoinBusy(false);
  if (on_ready_close_menu) on_ready_close_menu();
}

}  // namespace

std::optional<StashedPreflight> TakeStashedPreflight(uint64_t sid, uint32_t now_ms) {
  FriendsRt& fr = FR();
  std::lock_guard<std::mutex> l(fr.mu);
  if (!fr.stashed_preflight || fr.stashed_preflight->sid != sid) return std::nullopt;
  StashedPreflight sp = *fr.stashed_preflight;
  fr.stashed_preflight.reset();
  if (Reached(now_ms, sp.expires_at_ms)) return std::nullopt;
  return sp;
}

void WireFriendsCallbacks(ClientConfig& config) {
  config.on_friends_state = [](const wire::FriendsState& st) {
    FR().store.ApplyState(st, uint64_t(Now()));
  };
  config.on_friend_presence = [](const wire::FriendPresencePush& push) {
    FriendsRt& fr = FR();
    fr.store.ApplyPresencePush(push, uint64_t(Now()), fr.notices_on.load(std::memory_order_relaxed),
                               fr.online_notices_on.load(std::memory_order_relaxed));
  };
  config.on_friend_event = [](const wire::FriendEventPush& ev) {
    FriendsRt& fr = FR();
    fr.store.ApplyEventPush(ev, uint64_t(Now()), fr.notices_on.load(std::memory_order_relaxed));
  };
  config.on_friend_invite = [](const wire::FriendInvitePush& inv) {
    FriendsRt& fr = FR();
    fr.store.ApplyInvitePush(inv, uint64_t(Now()), fr.notices_on.load(std::memory_order_relaxed));
  };
}

void ResetFriendsAtPostSetup() {
  ResetFriendsCommon(FR());
}

void ResetFriendsForTest() {
  FriendsRt& fr = FR();
  ResetFriendsCommon(fr);
  fr.notices_on.store(true, std::memory_order_relaxed);
  fr.online_notices_on.store(true, std::memory_order_relaxed);
  fr.live_notify_ready.store(false, std::memory_order_release);
}

void OnRoomJoinedClearInvite(uint64_t sid) {
  if (sid == 0) return;
  FriendsRt& fr = FR();
  fr.store.ClearInvitesForSid(SidBytes(sid));
  std::lock_guard<std::mutex> l(fr.mu);
  if (fr.pending_invite_room && fr.pending_invite_room->first == sid) {
    fr.pending_invite_room.reset();
  }
}

void UpdateLocalPresence(bool only_if_already_posted) {
  Client* c = TheClient();
  if (!c) return;
  bool in_rpo_room = false;
  bool in_rpo_match = false;
  {
    Rooms& r = RM();
    std::lock_guard<std::mutex> l(r.mu);
    in_rpo_room = (r.sid != 0 && (r.hosting || r.member));
    in_rpo_match = in_rpo_room && r.in_match;
  }
  std::optional<friends::Activity> to_post;
  {
    FriendsRt& fr = FR();
    std::lock_guard<std::mutex> l(fr.mu);
    const friends::Activity act =
        friends::ActivityFromContext(fr.presence_ctx, fr.mode_ctx, in_rpo_room, in_rpo_match, fr.p2p_active);
    if (only_if_already_posted) {
      if (fr.last_posted_activity.has_value()) {
        fr.last_posted_activity = act;
        to_post = act;
      }
    } else if (!fr.last_posted_activity || *fr.last_posted_activity != act) {
      fr.last_posted_activity = act;
      to_post = act;
    }
  }
  if (to_post) {
    wire::PresenceSet ps;
    ps.activity = static_cast<uint8_t>(*to_post);
    ps.privacy_flags = 0;  // without kPrivacyPersistOptions so server preserves persisted privacy prefs
    const std::vector<uint8_t> body = wire::Encode(ps);
    if (!body.empty()) c->Post(wire::kTypePresenceSet, body);
  }
}

friends::Snapshot FriendsSnapshot() {
  return FR().store.ReadSnapshot(uint64_t(Now()));
}

std::vector<RoomMemberQuickAdd> CurrentRoomNonFriends() {
  std::vector<RoomMemberQuickAdd> out;
  const std::optional<wire::Members> members = CurrentMembers();
  if (!members) return out;
  const friends::Snapshot snap = FR().store.ReadSnapshot(uint64_t(Now()));
  const uint32_t self = Number();
  for (const wire::Member& m : members->members) {
    if (m.number == 0 || m.number == self) continue;
    const bool is_friend = std::any_of(snap.friends.begin(), snap.friends.end(),
                                       [num = m.number](const wire::FriendEntry& f) { return f.number == num; });
    if (is_friend) continue;
    uint8_t relation = wire::kFriendRelationNone;
    if (std::any_of(snap.outgoing.begin(), snap.outgoing.end(),
                    [num = m.number](const wire::FriendReqEntry& req) { return req.number == num; })) {
      relation = wire::kFriendRelationOutgoing;
    } else if (std::any_of(snap.incoming.begin(), snap.incoming.end(),
                           [num = m.number](const wire::FriendReqEntry& req) { return req.number == num; })) {
      relation = wire::kFriendRelationIncoming;
    }
    out.push_back(RoomMemberQuickAdd{m.number, m.xuid, m.name, relation});
  }
  return out;
}

bool CurrentRoomHasOpenSlot() {
  if (!Online()) return false;
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  if (r.sid == 0 || (!r.hosting && !r.member)) return false;
  const uint32_t filled =
      (r.members && !r.members->members.empty()) ? uint32_t(r.members->members.size()) : 1u;
  const uint32_t effective_cap = r.room_cap != 0 ? r.room_cap : uint32_t(wire::kMaxMembers);
  return filled < effective_cap;
}

bool InOnlineMatch() {
  bool in_rpo_room = false;
  bool r_in_match = false;
  {
    Rooms& r = RM();
    std::lock_guard<std::mutex> l(r.mu);
    in_rpo_room = (r.sid != 0 && (r.hosting || r.member));
    r_in_match = r.in_match;
  }
  if (!in_rpo_room) return false;
  if (r_in_match) return true;
  uint32_t presence_ctx = 0;
  {
    FriendsRt& fr = FR();
    std::lock_guard<std::mutex> l(fr.mu);
    presence_ctx = fr.presence_ctx;
  }
  return presence_ctx == 8u || presence_ctx == 9u || presence_ctx == 10u;
}

bool IsFriendXuid(uint64_t xuid) {
  return FR().store.IsFriendXuid(xuid);
}

bool InvitedTo(uint64_t sid) {
  const std::vector<wire::FriendInviteEntry> held = FriendsSnapshot().invites;
  return std::any_of(held.begin(), held.end(), [sid](const auto& i) { return SidValue(i.sid) == sid; });
}

void SetFriendNoticePrefs(bool notices_on, bool online_notices_on) {
  FriendsRt& fr = FR();
  fr.notices_on.store(notices_on, std::memory_order_relaxed);
  fr.online_notices_on.store(online_notices_on, std::memory_order_relaxed);
}

std::string CurrentFriendToast() {
  return FR().store.CurrentToast(uint64_t(Now()));
}

void ShowToast(std::string text) { FR().store.PushToast(std::move(text), uint64_t(Now())); }

static constexpr const char* kNoPublicSlotNotice = "No public slots are available in that lobby.";

void PollFriends() {
  Client* c = TheClient();
  if (!c) return;
  FriendsRt& fr = FR();
  const uint64_t now_ms = uint64_t(Now());

  // 1. FriendSearch ticket
  std::optional<wire::FriendSearchResult> search_res;
  bool search_failed = false;
  {
    std::lock_guard<std::mutex> l(fr.mu);
    if (fr.search_ticket != 0) {
      uint8_t type = 0;
      std::vector<uint8_t> body;
      const Client::Poll p = c->Take(fr.search_ticket, &type, &body);
      if (p != Client::Poll::kWaiting) {
        fr.search_ticket = 0;
        if (p == Client::Poll::kReply && type == wire::kTypeFriendSearchResult) {
          if (auto decoded = wire::DecodeFriendSearchResult(body)) {
            search_res = std::move(*decoded);
          } else {
            search_failed = true;
          }
        } else {
          search_failed = true;
        }
      }
    }
  }
  if (search_res) {
    fr.store.ApplySearchResult(*search_res);
  } else if (search_failed) {
    fr.store.ApplySearchResult(wire::FriendSearchResult{});
    fr.store.SetNotice("Player search failed", true, now_ms);
  }

  // 2. FriendAction tickets
  struct ActionDone {
    uint8_t op = 0;
    std::optional<wire::FriendActionResult> res;
  };
  std::vector<ActionDone> actions_done;
  {
    std::lock_guard<std::mutex> l(fr.mu);
    for (auto it = fr.action_tickets.begin(); it != fr.action_tickets.end();) {
      uint8_t type = 0;
      std::vector<uint8_t> body;
      const Client::Poll p = c->Take(it->ticket, &type, &body);
      if (p == Client::Poll::kWaiting) {
        ++it;
        continue;
      }
      ActionDone done;
      done.op = it->op;
      if (p == Client::Poll::kReply && type == wire::kTypeFriendActionResult) {
        if (auto decoded = wire::DecodeFriendActionResult(body)) {
          if (decoded->target_number == 0) decoded->target_number = it->target_number;
          if (decoded->target_name.empty()) decoded->target_name = it->target_name;
          done.res = std::move(*decoded);
        }
      }
      actions_done.push_back(std::move(done));
      it = fr.action_tickets.erase(it);
    }
  }
  for (const ActionDone& d : actions_done) {
    if (d.res) {
      fr.store.ApplyActionResult(d.op, *d.res, now_ms);
    } else {
      fr.store.SetNotice("Friend action failed", true, now_ms);
    }
  }

  // 3. FriendInvite tickets
  struct InviteDone {
    std::string target_name;
    std::optional<wire::FriendInviteResult> res;
  };
  std::vector<InviteDone> invites_done;
  {
    std::lock_guard<std::mutex> l(fr.mu);
    for (auto it = fr.invite_tickets.begin(); it != fr.invite_tickets.end();) {
      uint8_t type = 0;
      std::vector<uint8_t> body;
      const Client::Poll p = c->Take(it->ticket, &type, &body);
      if (p == Client::Poll::kWaiting) {
        ++it;
        continue;
      }
      InviteDone done;
      done.target_name = std::move(it->target_name);
      if (p == Client::Poll::kReply && type == wire::kTypeFriendInviteResult) {
        if (auto decoded = wire::DecodeFriendInviteResult(body)) {
          done.res = std::move(*decoded);
        }
      }
      invites_done.push_back(std::move(done));
      it = fr.invite_tickets.erase(it);
    }
  }
  for (const InviteDone& d : invites_done) {
    if (d.res) {
      fr.store.ApplyInviteResult(*d.res, d.target_name, now_ms);
    } else {
      fr.store.SetNotice("Could not send lobby invite", true, now_ms);
    }
  }

  // 4. RoomLookup ticket (invite-join preflight)
  std::optional<FriendsRt::PendingLookup> lookup_done;
  std::optional<wire::RoomLookupResult> lookup_res;
  {
    std::lock_guard<std::mutex> l(fr.mu);
    if (fr.lookup_ticket) {
      uint8_t type = 0;
      std::vector<uint8_t> body;
      const Client::Poll p = c->Take(fr.lookup_ticket->ticket, &type, &body);
      if (p != Client::Poll::kWaiting) {
        lookup_done = std::move(*fr.lookup_ticket);
        fr.lookup_ticket.reset();
        if (p == Client::Poll::kReply && type == wire::kTypeRoomLookupResult) {
          lookup_res = wire::DecodeRoomLookupResult(body);
        }
      }
    }
  }
  if (lookup_done) {
    const bool valid_ok = lookup_res && lookup_res->status == wire::kRoomLookupStatusOk &&
                          (lookup_res->flags & wire::kLookupFlagHasRoom) != 0 && lookup_res->room.has_value() &&
                          SidValue(lookup_res->room->sid) == lookup_done->sid &&
                          rpo::ValidNumber(lookup_res->room->host_number);
    if (valid_ok) {
      const wire::RoomEntry& room = *lookup_res->room;
      const auto rec = wire::DecodeRecord(room.record);
      const uint16_t max_ping_ms = rec ? ReadRecordMaxPing(*rec) : uint16_t{0};
      const bool has_invite = (lookup_res->flags & wire::kLookupFlagHasInvite) != 0;
      if (max_ping_ms > 0 && !has_invite) {
        // Re-check T0-4 join guards before issuing a preflight probe.
        uint64_t cur_sid = 0;
        bool in_rpo_room = false;
        bool r_in_match = false;
        ReadRoomJoinGuardState(&cur_sid, &in_rpo_room, &r_in_match);
        const bool carrier_up = CarrierRunning();
        std::string guard_err;
        {
          std::lock_guard<std::mutex> l(fr.mu);
          guard_err = CheckFriendsJoinGuardsLocked(fr, lookup_done->sid, cur_sid, in_rpo_room, r_in_match, carrier_up);
        }
        if (!guard_err.empty()) {
          fr.store.SetJoinBusy(false);
          fr.store.SetNotice(std::move(guard_err), true, now_ms);
        } else {
          const std::vector<uint8_t> body = wire::Encode(wire::RoomProbeReq{SidBytes(lookup_done->sid)});
          const uint32_t pt = body.empty() ? 0 : c->Submit(wire::kTypeRoomProbeReq, body);
          if (pt == 0) {
            fr.store.SetJoinBusy(false);
            fr.store.SetNotice("Could not check ping to that lobby.", true, now_ms);
          } else {
            std::lock_guard<std::mutex> l(fr.mu);
            fr.preflight = FriendsRt::PendingPreflight{
                FriendsRt::PendingPreflight::Stage::kProbeReq,
                pt,
                lookup_done->sid,
                lookup_done->inviter_xuid,
                room,
                lookup_res->effective_cap,
                max_ping_ms,
                {},
                std::move(lookup_done->on_ready_close_menu),
            };
          }
        }
      } else {
        FinishFriendsJoinSuccess(fr, lookup_done->sid, lookup_done->inviter_xuid, room, has_invite,
                                 lookup_res->effective_cap, has_invite ? uint16_t{0} : max_ping_ms, std::nullopt,
                                 std::move(lookup_done->on_ready_close_menu), now_ms);
      }
    } else {
      fr.store.SetJoinBusy(false);
      std::string err = "Could not join that lobby.";
      if (lookup_res) {
        switch (lookup_res->status) {
          case wire::kRoomLookupStatusNoRoom:
            err = "That lobby is no longer open.";
            fr.store.DismissInvite(SidBytes(lookup_done->sid));
            break;
          case wire::kRoomLookupStatusFull: {
            const uint32_t total_filled = uint32_t(lookup_res->filled_pub) + uint32_t(lookup_res->filled_priv);
            const bool invited = (lookup_res->flags & wire::kLookupFlagHasInvite) != 0;
            const bool private_only = !invited && total_filled < uint32_t(lookup_res->effective_cap) &&
                                      lookup_res->filled_priv < lookup_res->priv_slots;
            err = !invited && lookup_res->pub_slots > 0 ? kNoPublicSlotNotice
                  : private_only                        ? "That lobby has private slots only."
                                                        : "That lobby is full.";
            break;
          }
          case wire::kRoomLookupStatusInviteOnly:
            err = "That lobby is invite-only.";
            break;
          case wire::kRoomLookupStatusWrongBuild:
            err = "That lobby is on a different game version.";
            break;
          default:
            break;
        }
      }
      fr.store.SetNotice(std::move(err), true, now_ms);
    }
  }

  // 5. Friends preflight pre-join ping probe (uninvited ping-capped rooms)
  std::optional<FriendsRt::PendingPreflight> pf_probe_done;
  std::optional<wire::RoomProbeGrant> pf_grant;
  bool pf_grant_failed = false;
  std::optional<wire::Token> pf_probe_token;
  {
    std::lock_guard<std::mutex> l(fr.mu);
    if (fr.preflight) {
      if (fr.preflight->stage == FriendsRt::PendingPreflight::Stage::kProbeReq) {
        uint8_t type = 0;
        std::vector<uint8_t> body;
        const Client::Poll p = c->Take(fr.preflight->ticket, &type, &body);
        if (p != Client::Poll::kWaiting) {
          pf_probe_done = std::move(*fr.preflight);
          fr.preflight.reset();
          if (p == Client::Poll::kReply && type == wire::kTypeRoomProbeGrant) {
            pf_grant = wire::DecodeRoomProbeGrant(body);
          }
          if (!pf_grant || pf_grant->status != 0) pf_grant_failed = true;
        }
      } else {
        pf_probe_token = fr.preflight->probe_token;
      }
    }
  }
  if (pf_probe_done) {
    if (pf_grant_failed) {
      fr.store.SetJoinBusy(false);
      const bool full = pf_grant && pf_grant->status == wire::kStatusFull;  // it filled up since the lookup
      fr.store.SetNotice(full ? kNoPublicSlotNotice : "Could not join that lobby.", true, now_ms);
    } else if (pf_grant->max_ping_ms == 0) {
      FinishFriendsJoinSuccess(fr, pf_probe_done->sid, pf_probe_done->inviter_xuid, pf_probe_done->room, false,
                               pf_probe_done->effective_cap, 0, std::nullopt,
                               std::move(pf_probe_done->on_ready_close_menu), now_ms);
    } else if (Carrier* k = TheCarrier()) {
      pf_probe_done->max_ping_ms = pf_grant->max_ping_ms;
      pf_probe_done->probe_token = pf_grant->probe_token;
      pf_probe_done->stage = FriendsRt::PendingPreflight::Stage::kProbing;
      k->BeginPreJoinProbe(pf_grant->host_number, np::rules::Endpoint{pf_grant->host_ip, pf_grant->host_port},
                           pf_grant->probe_token);
      std::lock_guard<std::mutex> l(fr.mu);
      fr.preflight = std::move(pf_probe_done);
    } else {
      fr.store.SetJoinBusy(false);
      fr.store.SetNotice("DOA ONLINE is offline.", true, now_ms);
    }
  } else if (pf_probe_token) {
    Carrier* k = TheCarrier();
    if (!k) {
      {
        std::lock_guard<std::mutex> l(fr.mu);
        fr.preflight.reset();
      }
      fr.store.SetJoinBusy(false);
      fr.store.SetNotice("DOA ONLINE is offline.", true, now_ms);
      return;
    }
    const PreJoinProbeResult res = k->PollPreJoinProbe(*pf_probe_token);
    if (!res.done) return;
    // Two threads poll (the overlay's tick and the session's frame). The one that takes the preflight owns the result, and
    // only then is the probe cancelled: a cancelled probe reads as "no answer", which the other thread would have reported.
    std::optional<FriendsRt::PendingPreflight> done_pf;
    {
      std::lock_guard<std::mutex> l(fr.mu);
      if (fr.preflight && fr.preflight->stage == FriendsRt::PendingPreflight::Stage::kProbing &&
          fr.preflight->probe_token == *pf_probe_token) {
        done_pf = std::move(*fr.preflight);
        fr.preflight.reset();
      }
    }
    if (!done_pf) return;
    k->CancelPreJoinProbe(*pf_probe_token);
    if (res.path == PreJoinProbePlanner::kPathNone || res.rtt_ms == PreJoinProbePlanner::kInvalidRttMs ||
        res.rtt_ms > done_pf->max_ping_ms) {
      fr.store.SetJoinBusy(false);
      fr.store.SetNotice(FormatPingRefusalMessage(res.rtt_ms, done_pf->max_ping_ms), true, now_ms, 10000);
    } else {
      StashedPreflight stashed;
      stashed.sid = done_pf->sid;
      stashed.probe_token = done_pf->probe_token;
      stashed.measured_rtt_ms = res.rtt_ms;
      stashed.path = res.path;
      stashed.max_ping_ms = done_pf->max_ping_ms;
      stashed.expires_at_ms = uint32_t(now_ms) + 9000u;
      FinishFriendsJoinSuccess(fr, done_pf->sid, done_pf->inviter_xuid, done_pf->room, false, done_pf->effective_cap,
                               done_pf->max_ping_ms, stashed, std::move(done_pf->on_ready_close_menu), now_ms);
    }
  }
}

void FriendsSearch(std::string_view prefix) {
  FriendsRt& fr = FR();
  const uint64_t now_ms = uint64_t(Now());
  Client* c = TheClient();
  if (!c) {
    fr.store.SetNotice("DOA ONLINE is offline", true, now_ms);
    return;
  }
  const std::vector<uint8_t> body = wire::Encode(wire::FriendSearch{std::string(prefix)});
  if (body.empty()) {
    fr.store.SetNotice("Invalid search query", true, now_ms);
    return;
  }
  const uint32_t t = c->Submit(wire::kTypeFriendSearch, body);
  if (t == 0) {
    fr.store.SetNotice("Could not search players right now", true, now_ms);
    return;
  }
  fr.store.SetSearchBusy(std::string(prefix));
  std::lock_guard<std::mutex> l(fr.mu);
  fr.search_ticket = t;
}

void FriendsAction(uint8_t op, uint32_t target_number, std::string_view target_name) {
  FriendsRt& fr = FR();
  const uint64_t now_ms = uint64_t(Now());
  Client* c = TheClient();
  if (!c) {
    fr.store.SetNotice("DOA ONLINE is offline", true, now_ms);
    return;
  }
  wire::FriendAction req;
  req.op = op;
  req.target_number = target_number;
  req.target_name = std::string(target_name);
  const std::vector<uint8_t> body = wire::Encode(req);
  if (body.empty()) {
    fr.store.SetNotice("Invalid friend request", true, now_ms);
    return;
  }
  const uint32_t t = c->Submit(wire::kTypeFriendAction, body);
  if (t == 0) {
    fr.store.SetNotice("Friend action failed", true, now_ms);
    return;
  }
  std::lock_guard<std::mutex> l(fr.mu);
  fr.action_tickets.push_back(FriendsRt::PendingAction{t, op, target_number, std::string(target_name)});
}

void FriendsInvite(uint32_t target_number, std::string_view target_name) {
  FriendsRt& fr = FR();
  const uint64_t now_ms = uint64_t(Now());
  Client* c = TheClient();
  if (!c) {
    fr.store.SetNotice("DOA ONLINE is offline", true, now_ms);
    return;
  }
  const uint64_t sid = CurrentSid();
  if (sid == 0) {
    fr.store.SetNotice("You are not in a DOA ONLINE lobby", true, now_ms);
    return;
  }
  const std::vector<uint8_t> body = wire::Encode(wire::FriendInvite{SidBytes(sid), target_number});
  if (body.empty()) {
    fr.store.SetNotice("Could not send lobby invite", true, now_ms);
    return;
  }
  const uint32_t t = c->Submit(wire::kTypeFriendInvite, body);
  if (t == 0) {
    fr.store.SetNotice("Could not send lobby invite", true, now_ms);
    return;
  }
  std::lock_guard<std::mutex> l(fr.mu);
  fr.invite_tickets.push_back(FriendsRt::PendingInvite{t, std::string(target_name)});
}

void FriendsDismissInvite(uint64_t sid) {
  FR().store.DismissInvite(SidBytes(sid));
}

void FriendsSetPrivacy(bool appear_offline, bool invite_only_rooms) {
  FriendsRt& fr = FR();
  fr.store.SetPrivacyLocal(appear_offline, invite_only_rooms);
  Client* c = TheClient();
  if (!c) return;
  bool in_rpo_room = false;
  bool in_rpo_match = false;
  {
    Rooms& r = RM();
    std::lock_guard<std::mutex> l(r.mu);
    in_rpo_room = (r.sid != 0 && (r.hosting || r.member));
    in_rpo_match = in_rpo_room && r.in_match;
  }
  friends::Activity act = friends::Activity::kMenus;
  {
    std::lock_guard<std::mutex> l(fr.mu);
    act = friends::ActivityFromContext(fr.presence_ctx, fr.mode_ctx, in_rpo_room, in_rpo_match, fr.p2p_active);
    fr.last_posted_activity = act;
  }
  wire::PresenceSet ps;
  ps.activity = static_cast<uint8_t>(act);
  ps.privacy_flags = wire::kPrivacyPersistOptions |
                     (appear_offline ? wire::kPrivacyAppearOffline : uint8_t(0)) |
                     (invite_only_rooms ? wire::kPrivacyInviteOnlyRooms : uint8_t(0));
  const std::vector<uint8_t> body = wire::Encode(ps);
  if (!body.empty()) c->Post(wire::kTypePresenceSet, body);
}

void FriendsBeginJoin(uint64_t sid, uint64_t inviter_xuid, bool in_p2p_session,
                      std::function<void()> on_ready_close_menu) {
  FriendsRt& fr = FR();
  const uint64_t now_ms = uint64_t(Now());

  // Read room state first (RM().mu alone)
  uint64_t cur_sid = 0;
  bool in_rpo_room = false;
  bool r_in_match = false;
  {
    Rooms& r = RM();
    std::lock_guard<std::mutex> l(r.mu);
    cur_sid = r.sid;
    in_rpo_room = (r.sid != 0 && (r.hosting || r.member));
    r_in_match = r.in_match;
  }

  // Read local presence/p2p state (FR().mu alone)
  bool p2p_active = false;
  uint32_t presence_ctx = 0;
  bool already_busy = false;
  {
    std::lock_guard<std::mutex> l(fr.mu);
    p2p_active = fr.p2p_active;
    presence_ctx = fr.presence_ctx;
    already_busy = fr.lookup_ticket.has_value() || fr.preflight.has_value();
  }

  if (in_p2p_session || p2p_active) {
    fr.store.SetNotice("Leave your current 1v1 session before joining a DOA ONLINE lobby.", true, now_ms);
    return;
  }
  Client* c = TheClient();
  if (!c || !CarrierRunning()) {
    fr.store.SetNotice("DOA ONLINE is offline.", true, now_ms);
    return;
  }
  if (sid == 0) {
    fr.store.SetNotice("Invalid lobby.", true, now_ms);
    return;
  }
  if (cur_sid != 0 && cur_sid == sid) {
    fr.store.SetNotice("You are already in this lobby.", true, now_ms);
    return;
  }
  const bool in_online_match =
      in_rpo_room && (r_in_match || presence_ctx == 8u || presence_ctx == 9u || presence_ctx == 10u);
  if (in_online_match) {
    fr.store.SetNotice("Finish or leave your current online match before joining another lobby.", true, now_ms);
    return;
  }
  if (!fr.live_notify_ready.load(std::memory_order_acquire)) {
    fr.store.SetNotice("Wait until the game finishes loading to join a lobby.", true, now_ms);
    return;
  }
  if (already_busy) return;

  const std::vector<uint8_t> body = wire::Encode(wire::RoomLookup{SidBytes(sid)});
  if (body.empty()) {
    fr.store.SetNotice("Could not check lobby right now.", true, now_ms);
    return;
  }
  const uint32_t t = c->Submit(wire::kTypeRoomLookup, body);
  if (t == 0) {
    fr.store.SetNotice("Could not check lobby right now.", true, now_ms);
    return;
  }
  fr.store.SetJoinBusy(true);
  std::lock_guard<std::mutex> l(fr.mu);
  fr.lookup_ticket = FriendsRt::PendingLookup{t, sid, inviter_xuid, std::move(on_ready_close_menu)};
}

void SetLocalPresenceContext(uint32_t context_id, uint32_t value) {
  if (context_id != 0x00008001u && context_id != 0x00000002u) return;
  {
    FriendsRt& fr = FR();
    std::lock_guard<std::mutex> l(fr.mu);
    if (context_id == 0x00008001u) {
      fr.presence_ctx = value;
    } else {
      fr.mode_ctx = value;
    }
  }
  UpdateLocalPresence();
}

void SetP2pSessionActive(bool active) {
  {
    FriendsRt& fr = FR();
    std::lock_guard<std::mutex> l(fr.mu);
    fr.p2p_active = active;
  }
  UpdateLocalPresence();
}

void SetLiveNotifyReady(bool ready) {
  FR().live_notify_ready.store(ready, std::memory_order_release);
}

bool TakeInviteAcceptedNotify() {
  FriendsRt& fr = FR();
  std::lock_guard<std::mutex> l(fr.mu);
  if (!fr.invite_notify_pending) return false;
  fr.invite_notify_pending = false;
  return true;
}

bool TakePendingInviteInfo(std::array<uint8_t, friends::kXInviteInfoSize>* out) {
  FriendsRt& fr = FR();
  std::lock_guard<std::mutex> l(fr.mu);
  if (!fr.pending_invite_info) return false;
  if (out) *out = *fr.pending_invite_info;
  fr.pending_invite_info.reset();
  return true;
}

bool PeekPendingInviteRoom(uint64_t sid, wire::RoomEntry* out) {
  FriendsRt& fr = FR();
  std::lock_guard<std::mutex> l(fr.mu);
  if (!fr.pending_invite_room || fr.pending_invite_room->first != sid) return false;
  if (out) *out = fr.pending_invite_room->second;
  return true;
}

ConnType ConnTypeOfXuid(uint64_t xuid) {
  if (xuid == 0) return ConnType::kUnknown;
  {
    Rooms& r = RM();
    std::lock_guard<std::mutex> l(r.mu);
    if (const auto it = r.member_conn_types.find(xuid); it != r.member_conn_types.end()) {
      return it->second;
    }
  }
  if (Online() && xuid == Xuid()) {
    return static_cast<ConnType>(P().local_conn_type.load(std::memory_order_relaxed));
  }
  return ConnType::kUnknown;
}

void SetCreateMaxPing(uint16_t ms) {
  g_create_max_ping.store(SanitizeMaxPing(int32_t(ms)), std::memory_order_relaxed);
}

uint16_t CreateMaxPing() { return g_create_max_ping.load(std::memory_order_relaxed); }

void SetCreateAlpha152(bool enabled) { g_create_alpha152.store(enabled, std::memory_order_relaxed); }

bool CreateAlpha152() { return g_create_alpha152.load(std::memory_order_relaxed); }

bool CurrentRoomAlpha152() {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  return r.sid != 0 && (r.hosting || r.member) && r.current_room_alpha152;
}

bool RoomHasAlpha152(uint64_t sid_be) {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  const auto it = r.listed.find(sid_be);
  return it != r.listed.end() && it->second.alpha152;
}

void SetSuppressStatsWrite(bool suppress) { g_suppress_stats_write.store(suppress, std::memory_order_release); }

bool SuppressStatsWrite() { return g_suppress_stats_write.load(std::memory_order_acquire); }

std::optional<JoinRefusal> TakeJoinRefusal() {
  Rooms& r = RM();
  std::lock_guard<std::mutex> l(r.mu);
  std::optional<JoinRefusal> out = r.pending_join_refusal;
  r.pending_join_refusal.reset();
  return out;
}

void SetConnTypeDetectorForTest(std::function<ConnType(uint32_t ipv4_host_order, uint16_t port)> fn) {
  std::lock_guard<std::mutex> l(ConnDetectSeamMu());
  ConnDetectSeamFn() = std::move(fn);
}

}  // namespace doa4::rpo::live
