// Real online plan Task 13 Step 5 / Task 9 Step 2: real C++ client/carrier/economy/stats interop against a real
// d4ro-server binary over localhost TCP/UDP. NOT in run_host_tests.py (its runner, run_rpo_interop.bat, is outside
// run_<name>_test.bat).
//
// Two modes:
//   1. External server:
//        rpo_interop.exe <server IPv4> <port> <server public key, 64 hex digits>
//      Connects A and B to an already-running server on a fresh store, verifies sign-in, ECONOMY_GET, UDP carrier
//      HELLO_OK & chan 0 relay, 2 matches (MATCH_START + MATCH_RESULT -> MATCH_SETTLED on view 0x0F), SyncEconomyBuy,
//      SendEconomyEquip, STATS_WRITE idempotency, forged STATS_WRITE on view 0x0F prop 0x2018 rejection, and BOARD_READ.
//   2. Self-test (invoked when run_rpo_interop.bat is run with no arguments):
//        rpo_interop.exe --self-test <d4ro-server.exe> <scratch dir>
//      Spawns real d4ro-server.exe processes on 127.0.0.1:0 (never touching port 7400 or 7200) and verifies all 4
//      Task 9 Step 2 scenarios end-to-end:
//        (1) 2 matches -> MATCH_SETTLED updates players.json view 0x0F prop 0x2018 & economy.zack_cash.
//        (2) Forged STATS_WRITE on view 0x0F prop 0x2018 is ignored (BOARD_READ, STATS_READ, ECONOMY_GET, players.json).
//        (3) Option A migration on a pre-seeded legacy player record (cash clamped by MigrationCashCap, playtime
//            clamped to 180,000s) vs a brand-new player record (migrated=true, 10,000 cash, migration_eligible=false).
//        (4) Live `d4ro-server -admin <sock> reset-player -number <n> -gp 10000 -cash 0 -wipe-shop` while a second
//            client stays connected in an active room uninterrupted; wiped client reconnects and receives
//            ECONOMY_STATE with gp_0f=10000, zack_cash=0, lobbies=0, force_clear_new_badges=true, and active promo
//            blocked.
//
// Last line is "interop PASSED" (exit 0) or "interop FAILED: <step>" (exit 1). No address is printed.

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "../../src/retail/rp_enum.h"  // fix round 1 (R3): BuildPageResults (header-only)
#include "../../src/retail/rpo_carrier.h"
#include "../../src/retail/rpo_client.h"
#include "../../src/retail/rpo_config.h"
#include "../../src/retail/rpo_crypto.h"
#include "../../src/retail/rpo_economy.h"
#include "../../src/retail/rpo_identity.h"
#include "../../src/retail/rpo_stats.h"
#include "../../src/retail/rpo_wire.h"

#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace doa4::rpo;
using Clock = std::chrono::steady_clock;

namespace {

std::mutex g_mu;
Log Prefixed(const std::string& who) {
  return [who](const std::string& line) {
    std::lock_guard<std::mutex> l(g_mu);
    std::printf("  %s: %s\n", who.c_str(), line.c_str());
    std::fflush(stdout);
  };
}

bool Wait(const std::function<bool()>& cond, int bound_ms) {
  const auto end = Clock::now() + std::chrono::milliseconds(bound_ms);
  while (Clock::now() < end) {
    if (cond()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return cond();
}

int Fail(const std::string& step) {
  std::printf("interop FAILED: %s\n", step.c_str());
  return 1;
}

bool HexKey(const std::string& h, crypto::Key32* out) {
  if (h.size() != 64) return false;
  const auto nib = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  for (size_t i = 0; i < 32; ++i) {
    const int hi = nib(h[2 * i]), lo = nib(h[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    (*out)[i] = uint8_t(hi << 4 | lo);
  }
  return true;
}

// One request with a reply, within 5 s.
bool Ask(Client& c, uint8_t type, std::vector<uint8_t> body, uint8_t* reply_type, std::vector<uint8_t>* reply) {
  const uint32_t t = c.Submit(type, std::move(body));
  if (t == 0) return false;
  bool ok = false;
  Wait([&] {
    const Client::Poll p = c.Take(t, reply_type, reply);
    if (p == Client::Poll::kWaiting) return false;
    ok = p == Client::Poll::kReply;
    return true;
  }, 5000);
  return ok;
}

struct Player {
  ~Player() {
    carrier.Stop();
    client.Stop();
  }

  std::string who;
  Identity id;
  SignIn signin;
  std::mutex mu;
  std::vector<wire::EconomyState> econ;
  std::vector<wire::MatchSettled> settled;
  std::vector<wire::Promos> promos;
  Client client;
  Carrier carrier;
};

std::string Hex64(int64_t v) {
  char buf[17];
  std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(v));
  return buf;
}

std::string LeHex64(uint64_t v) {
  char buf[17];
  for (int i = 0; i < 8; ++i) {
    std::snprintf(buf + i * 2, 3, "%02x", static_cast<unsigned>((v >> (i * 8)) & 0xFFu));
  }
  return buf;
}

std::string HexBytes(std::span<const uint8_t> b) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(b.size() * 2);
  for (uint8_t byte : b) {
    out.push_back(kHex[(byte >> 4) & 0x0Fu]);
    out.push_back(kHex[byte & 0x0Fu]);
  }
  return out;
}

std::string JsonEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (char c : s) {
    if (c == '\\') {
      out += "\\\\";
    } else if (c == '"') {
      out += "\\\"";
    } else if (c == '\n') {
      out += "\\n";
    } else if (c == '\r') {
      out += "\\r";
    } else if (c == '\t') {
      out += "\\t";
    } else {
      out.push_back(c);
    }
  }
  return out;
}

bool ReadFileStr(const std::string& path, std::string* out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  *out = ss.str();
  return true;
}

bool WriteFileStr(const std::string& path, const std::string& body) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) return false;
  f.write(body.data(), static_cast<std::streamsize>(body.size()));
  return f.good();
}

void RemoveDirRecursive(const std::string& dir) {
  WIN32_FIND_DATAA fd{};
  HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      if (std::strcmp(fd.cFileName, ".") == 0 || std::strcmp(fd.cFileName, "..") == 0) continue;
      const std::string p = dir + "\\" + fd.cFileName;
      if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        RemoveDirRecursive(p);
      } else {
        DeleteFileA(p.c_str());
      }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
  }
  RemoveDirectoryA(dir.c_str());
}

// Minimal strict JSON parser for validating players.json and -admin JSON output.
struct JsonVal {
  enum class Kind { kNull, kBool, kNum, kStr, kArr, kObj };
  Kind kind = Kind::kNull;
  bool bval = false;
  int64_t ival = 0;
  uint64_t uval = 0;
  std::string sval;
  std::vector<JsonVal> arr;
  std::map<std::string, JsonVal> obj;

  const JsonVal* Get(const std::string& k) const {
    if (kind != Kind::kObj) return nullptr;
    auto it = obj.find(k);
    return it == obj.end() ? nullptr : &it->second;
  }
  bool GetBool(const std::string& k, bool def = false) const {
    const JsonVal* v = Get(k);
    return (v && v->kind == Kind::kBool) ? v->bval : def;
  }
  std::optional<int64_t> GetI64(const std::string& k) const {
    const JsonVal* v = Get(k);
    if (!v || v->kind != Kind::kNum) return std::nullopt;
    return v->ival;
  }
  std::optional<uint64_t> GetU64(const std::string& k) const {
    const JsonVal* v = Get(k);
    if (!v || v->kind != Kind::kNum) return std::nullopt;
    return v->uval;
  }
};

struct JsonParser {
  const std::string& s;
  size_t pos = 0;

  void SkipWs() {
    while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos;
  }

  bool ParseStr(std::string* out) {
    if (pos >= s.size() || s[pos] != '"') return false;
    ++pos;
    out->clear();
    while (pos < s.size()) {
      char c = s[pos++];
      if (c == '"') return true;
      if (c == '\\') {
        if (pos >= s.size()) return false;
        char e = s[pos++];
        switch (e) {
          case '"': out->push_back('"'); break;
          case '\\': out->push_back('\\'); break;
          case '/': out->push_back('/'); break;
          case 'b': out->push_back('\b'); break;
          case 'f': out->push_back('\f'); break;
          case 'n': out->push_back('\n'); break;
          case 'r': out->push_back('\r'); break;
          case 't': out->push_back('\t'); break;
          case 'u':
            if (pos + 4 > s.size()) return false;
            pos += 4;
            out->push_back('?');
            break;
          default: return false;
        }
      } else {
        out->push_back(c);
      }
    }
    return false;
  }

  bool ParseVal(JsonVal* out) {
    SkipWs();
    if (pos >= s.size()) return false;
    char c = s[pos];
    if (c == '"') {
      out->kind = JsonVal::Kind::kStr;
      return ParseStr(&out->sval);
    }
    if (c == '{') {
      out->kind = JsonVal::Kind::kObj;
      out->obj.clear();
      ++pos;
      SkipWs();
      if (pos < s.size() && s[pos] == '}') {
        ++pos;
        return true;
      }
      while (pos < s.size()) {
        SkipWs();
        std::string key;
        if (!ParseStr(&key)) return false;
        SkipWs();
        if (pos >= s.size() || s[pos] != ':') return false;
        ++pos;
        JsonVal v;
        if (!ParseVal(&v)) return false;
        out->obj.emplace(std::move(key), std::move(v));
        SkipWs();
        if (pos < s.size() && s[pos] == ',') {
          ++pos;
          continue;
        }
        if (pos < s.size() && s[pos] == '}') {
          ++pos;
          return true;
        }
        return false;
      }
      return false;
    }
    if (c == '[') {
      out->kind = JsonVal::Kind::kArr;
      out->arr.clear();
      ++pos;
      SkipWs();
      if (pos < s.size() && s[pos] == ']') {
        ++pos;
        return true;
      }
      while (pos < s.size()) {
        JsonVal v;
        if (!ParseVal(&v)) return false;
        out->arr.push_back(std::move(v));
        SkipWs();
        if (pos < s.size() && s[pos] == ',') {
          ++pos;
          continue;
        }
        if (pos < s.size() && s[pos] == ']') {
          ++pos;
          return true;
        }
        return false;
      }
      return false;
    }
    if (s.compare(pos, 4, "true") == 0) {
      pos += 4;
      out->kind = JsonVal::Kind::kBool;
      out->bval = true;
      return true;
    }
    if (s.compare(pos, 5, "false") == 0) {
      pos += 5;
      out->kind = JsonVal::Kind::kBool;
      out->bval = false;
      return true;
    }
    if (s.compare(pos, 4, "null") == 0) {
      pos += 4;
      out->kind = JsonVal::Kind::kNull;
      return true;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
      size_t start = pos;
      if (s[pos] == '-') ++pos;
      while (pos < s.size() && (std::isdigit(static_cast<unsigned char>(s[pos])) || s[pos] == '.' || s[pos] == 'e' ||
                                s[pos] == 'E' || s[pos] == '+' || s[pos] == '-')) {
        ++pos;
      }
      const std::string num = s.substr(start, pos - start);
      out->kind = JsonVal::Kind::kNum;
      out->ival = std::strtoll(num.c_str(), nullptr, 10);
      out->uval = std::strtoull(num.c_str(), nullptr, 10);
      return true;
    }
    return false;
  }
};

std::optional<JsonVal> ParseJson(const std::string& text) {
  JsonParser p{text, 0};
  JsonVal v;
  if (!p.ParseVal(&v)) return std::nullopt;
  p.SkipWs();
  if (p.pos != text.size()) return std::nullopt;
  return v;
}

bool RunCmd(const std::string& exe, const std::string& args, std::string* output, DWORD* exit_code,
            const std::string& cwd = "") {
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE h_read = nullptr, h_write = nullptr;
  if (!CreatePipe(&h_read, &h_write, &sa, 0)) return false;
  SetHandleInformation(h_read, HANDLE_FLAG_INHERIT, 0);

  STARTUPINFOA si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdOutput = h_write;
  si.hStdError = h_write;
  si.hStdInput = INVALID_HANDLE_VALUE;

  std::string cmd = "\"" + exe + "\" " + args;
  PROCESS_INFORMATION pi{};
  const BOOL ok = CreateProcessA(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                 cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
  CloseHandle(h_write);
  if (!ok) {
    CloseHandle(h_read);
    return false;
  }

  output->clear();
  char buf[4096];
  DWORD got = 0;
  while (ReadFile(h_read, buf, sizeof(buf), &got, nullptr) && got > 0) {
    output->append(buf, got);
  }
  CloseHandle(h_read);

  if (WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0) {
    TerminateProcess(pi.hProcess, 1);
    WaitForSingleObject(pi.hProcess, 2000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return false;
  }
  DWORD ec = 1;
  GetExitCodeProcess(pi.hProcess, &ec);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  *exit_code = ec;
  return true;
}

struct ServerProc {
  HANDLE h_job = nullptr;
  HANDLE h_proc = nullptr;
  uint16_t port = 0;
  crypto::Key32 pub{};

  ~ServerProc() { Stop(); }
  ServerProc() = default;
  ServerProc(const ServerProc&) = delete;
  ServerProc& operator=(const ServerProc&) = delete;

  void Stop() {
    if (h_proc) {
      TerminateProcess(h_proc, 0);
      WaitForSingleObject(h_proc, 5000);
      CloseHandle(h_proc);
      h_proc = nullptr;
    }
    if (h_job) {
      CloseHandle(h_job);
      h_job = nullptr;
    }
  }

  bool Start(const std::string& server_exe, const std::string& run_dir, const std::string& cfg_path,
             const crypto::Key32& pub_key, std::string* err) {
    Stop();
    pub = pub_key;

    h_job = CreateJobObjectA(nullptr, nullptr);
    if (!h_job) {
      *err = "CreateJobObjectA failed";
      return false;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
    jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(h_job, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli))) {
      *err = "SetInformationJobObject failed";
      Stop();
      return false;
    }

    const std::string log_path = run_dir + "\\server.log";
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE h_log = CreateFileA(log_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h_log == INVALID_HANDLE_VALUE) {
      *err = "CreateFileA(server.log) failed";
      Stop();
      return false;
    }

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = h_log;
    si.hStdError = h_log;
    si.hStdInput = INVALID_HANDLE_VALUE;

    std::string cmd = "\"" + server_exe + "\" -config \"" + cfg_path + "\"";
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(server_exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                        CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, run_dir.c_str(), &si, &pi)) {
      CloseHandle(h_log);
      *err = "CreateProcessA(d4ro-server) failed";
      Stop();
      return false;
    }
    CloseHandle(h_log);

    if (!AssignProcessToJobObject(h_job, pi.hProcess)) {
      TerminateProcess(pi.hProcess, 1);
      CloseHandle(pi.hThread);
      CloseHandle(pi.hProcess);
      *err = "AssignProcessToJobObject failed";
      Stop();
      return false;
    }
    h_proc = pi.hProcess;
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    const auto deadline = Clock::now() + std::chrono::seconds(10);
    while (Clock::now() < deadline) {
      std::string text;
      if (ReadFileStr(log_path, &text)) {
        const size_t pos = text.find("listening tcp 127.0.0.1:");
        if (pos != std::string::npos) {
          const size_t start = pos + std::strlen("listening tcp 127.0.0.1:");
          const size_t end = text.find(' ', start);
          if (end != std::string::npos) {
            const int p = std::atoi(text.substr(start, end - start).c_str());
            if (p > 0 && p <= 65535) {
              port = static_cast<uint16_t>(p);
              return true;
            }
          }
        }
      }
      if (WaitForSingleObject(h_proc, 0) == WAIT_OBJECT_0) {
        std::string text2;
        ReadFileStr(log_path, &text2);
        *err = "d4ro-server exited early: " + text2;
        Stop();
        return false;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::string text3;
    ReadFileStr(log_path, &text3);
    *err = "d4ro-server listening timeout: " + text3;
    Stop();
    return false;
  }
};

void SetupPlayerCfg(Player* p, const std::string& host, uint16_t port, const crypto::Key32& key, ClientConfig* cfg) {
  cfg->host = host;
  cfg->port = port;
  cfg->server_key = key;
  cfg->build_id = std::string(kBuildId);
  cfg->on_economy_state = [p](const wire::EconomyState& st) {
    std::lock_guard<std::mutex> l(p->mu);
    p->econ.push_back(st);
  };
  cfg->on_match_settled = [p](const wire::MatchSettled& ms) {
    std::lock_guard<std::mutex> l(p->mu);
    p->settled.push_back(ms);
  };
  cfg->on_promos = [p](const wire::Promos& pr) {
    std::lock_guard<std::mutex> l(p->mu);
    p->promos.push_back(pr);
  };
}

bool CheckPlayersJsonMatchAndBuy(const std::string& players_json_path, int64_t a_gp, int64_t b_gp, uint64_t a_cash) {
  std::string text;
  if (!ReadFileStr(players_json_path, &text)) return false;
  const auto root = ParseJson(text);
  if (!root) return false;
  const JsonVal* players = root->Get("players");
  if (!players) return false;

  const JsonVal* pa = players->Get("1");
  const JsonVal* pb = players->Get("2");
  if (!pa || !pb) return false;

  const auto gp_raw_of = [](const JsonVal* p) -> std::string {
    const JsonVal* st = p->Get("stats");
    const JsonVal* v0f = st ? st->Get("15") : nullptr;
    const JsonVal* prop = v0f ? v0f->Get("8216") : nullptr;
    const JsonVal* raw = prop ? prop->Get("raw") : nullptr;
    return (raw && raw->kind == JsonVal::Kind::kStr) ? raw->sval : "";
  };
  if (gp_raw_of(pa) != LeHex64(static_cast<uint64_t>(a_gp))) return false;
  if (gp_raw_of(pb) != LeHex64(static_cast<uint64_t>(b_gp))) return false;

  const JsonVal* ec_a = pa->Get("economy");
  const JsonVal* cash_a = ec_a ? ec_a->Get("zack_cash") : nullptr;
  if (!cash_a || cash_a->kind != JsonVal::Kind::kNum || cash_a->uval != a_cash) return false;
  return true;
}

int RunLiveServerCore(const std::string& host, uint16_t port, const crypto::Key32& key,
                      const std::string& players_json_path, Player& a, Player& b, wire::Sid* out_sid) {
  a.who = "A";
  b.who = "B";
  a.id.name = "INTEROPA";
  b.id.name = "INTEROPB";
  if (!crypto::OsRandom(a.id.seed) || !crypto::OsRandom(b.id.seed)) return Fail("OsRandom");
  for (Player* p : {&a, &b}) {
    ClientConfig cfg;
    SetupPlayerCfg(p, host, port, key, &cfg);
    p->signin = p->client.Start(cfg, p->id, Prefixed(p->who));
    if (p->signin.result != SignIn::Result::kOk) return Fail("sign-in of " + p->who);
    std::printf("signed in: %s is player %u\n", p->who.c_str(), unsigned(p->signin.number));
    if (!Wait([&] {
          std::lock_guard<std::mutex> l(p->mu);
          return !p->econ.empty();
        }, 3000)) {
      return Fail("ECONOMY_GET auto-fetch for " + p->who);
    }
    {
      std::lock_guard<std::mutex> l(p->mu);
      const auto parsed = economy::FromWire(p->econ.front());
      if (!parsed || !parsed->migrated || parsed->migration_eligible || parsed->gp_0e != 10000 ||
          parsed->gp_0f != 10000 || parsed->zack_cash != 10000 ||
          economy::OwnedLobbiesMask(parsed->owned) != 0) {
        return Fail("initial ECONOMY_STATE mismatch for " + p->who);
      }
    }
    std::array<uint8_t, 4> ip{};
    uint16_t sport = 0;
    if (!p->client.server_address(&ip, &sport)) return Fail("server_address of " + p->who);
    const uint16_t udp_port = p->signin.udp_port ? p->signin.udp_port : sport;
    CarrierConfig cc;
    cc.first_port = 0;
    cc.server = doa4::np::rules::Endpoint{ip, udp_port};
    cc.number = p->signin.number;
    cc.udp_ticket = p->client.udp_ticket();
    if (!p->carrier.Start(cc, Prefixed(p->who))) return Fail("carrier start of " + p->who);
  }
  if (!Wait([&] { return a.carrier.counters().hello_oks >= 1 && b.carrier.counters().hello_oks >= 1; }, 5000))
    return Fail("HELLO_OK for both carriers");
  std::printf("both carriers registered (HELLO_OK)\n");

  // A creates, B joins by the sid
  wire::RoomCreate rc;
  if (!crypto::OsRandom(rc.sid)) return Fail("OsRandom");
  rc.public_slots = 2;
  rc.record = wire::EncodeRecord({});
  *out_sid = rc.sid;
  uint8_t type = 0;
  std::vector<uint8_t> body;
  if (!Ask(a.client, wire::kTypeRoomCreate, wire::Encode(rc), &type, &body)) return Fail("ROOM_CREATE: no reply");
  const auto created = wire::DecodeRoomCreated(body);
  if (type != wire::kTypeRoomCreated || !created || created->status != 0) return Fail("ROOM_CREATE refused");
  if (!Ask(b.client, wire::kTypeRoomJoin, wire::Encode(wire::RoomJoin{rc.sid}), &type, &body))
    return Fail("ROOM_JOIN: no reply");
  const auto joined = wire::DecodeRoomJoined(body);
  if (type != wire::kTypeRoomJoined || !joined || joined->status != 0) return Fail("ROOM_JOIN refused");
  if (joined->token != created->token) return Fail("the joiner's token is not the room's");
  std::printf("room created and joined\n");
  for (Player* p : {&a, &b}) {
    wire::Members m;
    bool got = false;
    Wait([&] {
      wire::Members x;
      while (p->client.TakeMembers(&x)) {
        m = x;
        got = true;
      }
      return got && m.members.size() == 2;
    }, 3000);
    if (!got || m.members.size() != 2) return Fail("MEMBERS with two players for " + p->who);
    p->carrier.SetRoom(m);
  }

  // chan 0 each way
  const std::vector<uint8_t> ab = {'A', 't', 'o', 'B', 1, 2, 3};
  const std::vector<uint8_t> ba = {'B', 't', 'o', 'A', 4, 5, 6, 7};
  const auto cross = [](Player& from, Player& to, const std::vector<uint8_t>& bytes) {
    std::vector<uint8_t> d;
    uint32_t who = 0;
    bool ok = false;
    for (int i = 0; i < 10 && !ok; ++i) {
      if (!from.carrier.SendFromGame(to.signin.number, bytes)) return false;
      ok = Wait([&] { return to.carrier.RecvForGame(&d, &who); }, 200);
    }
    return ok && who == from.signin.number && d == bytes;
  };
  if (!cross(a, b, ab)) return Fail("chan 0 A -> B");
  std::printf("chan 0 A -> B crossed\n");
  if (!cross(b, a, ba)) return Fail("chan 0 B -> A");
  std::printf("chan 0 B -> A crossed\n");
  const auto ca = a.carrier.counters(), cb = b.carrier.counters();
  std::printf("carrier A: relays %u delivered %u pongs %u; carrier B: relays %u delivered %u pongs %u\n",
              ca.relays_queued, ca.delivered, ca.pongs, cb.relays_queued, cb.delivered, cb.pongs);

  // Task 7 / Task 9 Step 2 (scenario 1): 2 matches on track 1 (view 0x0F), MATCH_START + MATCH_RESULT -> MATCH_SETTLED,
  // SyncEconomyBuy, SendEconomyEquip, ECONOMY_GET, and players.json confirmation.
  int64_t a_settled_gp = 0;
  int64_t b_settled_gp = 0;
  uint64_t a_cash_after_match = 0;
  {
    int64_t prev_a_gp = 10000;
    int64_t prev_b_gp = 10000;
    uint64_t prev_a_cash = 10000;
    for (uint32_t mseq = 1; mseq <= 2; ++mseq) {
      wire::MatchStart ms;
      ms.sid = rc.sid;
      ms.match_seq = mseq;
      ms.track = 1;  // view 0x0F (Tag)
      ms.mode = 0;   // Single
      ms.rounds = 3;
      ms.team_a = {a.signin.xuid};
      ms.team_b = {b.signin.xuid};
      const std::vector<uint8_t> ms_body = wire::Encode(ms);
      for (Player* p : {&a, &b}) {
        std::vector<uint8_t> rep;
        if (!Ask(p->client, wire::kTypeMatchStart, ms_body, &type, &rep)) return Fail("MATCH_START: no reply");
        const auto k = wire::DecodeAck(rep);
        if (type != wire::kTypeAck || !k || k->status != 0) return Fail("MATCH_START refused for " + p->who);
      }
      const wire::MatchResult mr{rc.sid, mseq, wire::kMatchOutcomeTeamAWin};
      if (!a.client.SendMatchResult(mr) || !b.client.SendMatchResult(mr)) return Fail("SendMatchResult");
      if (!Wait([&] {
            std::lock_guard<std::mutex> la(a.mu);
            std::lock_guard<std::mutex> lb(b.mu);
            return a.settled.size() == mseq && b.settled.size() == mseq;
          }, 3000)) {
        return Fail("MATCH_SETTLED timeout on match " + std::to_string(mseq));
      }
      std::lock_guard<std::mutex> la(a.mu);
      std::lock_guard<std::mutex> lb(b.mu);
      const wire::MatchSettled& sa = a.settled[mseq - 1];
      const wire::MatchSettled& sb = b.settled[mseq - 1];
      if (sa.status != wire::kMatchStatusSettled || sa.track != 1 || sa.match_seq != mseq ||
          sa.new_gp <= prev_a_gp || sa.gp_delta <= 0 || sa.cash_delta == 0 ||
          sa.new_cash != prev_a_cash + sa.cash_delta) {
        return Fail("MATCH_SETTLED A unexpected values on match " + std::to_string(mseq));
      }
      if (sb.status != wire::kMatchStatusSettled || sb.track != 1 || sb.match_seq != mseq ||
          sb.new_gp >= prev_b_gp || sb.gp_delta >= 0 || sb.cash_delta != 0) {
        return Fail("MATCH_SETTLED B unexpected values on match " + std::to_string(mseq));
      }
      prev_a_gp = sa.new_gp;
      prev_b_gp = sb.new_gp;
      prev_a_cash = sa.new_cash;
    }
    a_settled_gp = prev_a_gp;
    b_settled_gp = prev_b_gp;
    a_cash_after_match = prev_a_cash;
    std::printf("2 matches settled: A GP=%lld cash=%llu, B GP=%lld\n", static_cast<long long>(a_settled_gp),
                static_cast<unsigned long long>(a_cash_after_match), static_cast<long long>(b_settled_gp));

    // ECONOMY_BUY (SyncEconomyBuy) + refusal + ECONOMY_EQUIP + ECONOMY_GET check.
    auto owned = economy::BuildDefaultOwned();
    owned[0x2023] |= 0x02u;
    const auto bought = a.client.SyncEconomyBuy(wire::EconomyBuy{500, 0, economy::CompressBlob(owned)});
    if (!bought || bought->zack_cash != a_cash_after_match - 500) {
      return Fail("SyncEconomyBuy failed or cash mismatch");
    }
    const auto bought_state = economy::FromWire(*bought);
    if (!bought_state || bought_state->owned != owned) return Fail("SyncEconomyBuy owned mismatch");
    if (a.client.SyncEconomyBuy(wire::EconomyBuy{economy::kMaxZackCash, 0, bought->owned_z}).has_value()) {
      return Fail("over-budget SyncEconomyBuy was not refused");
    }
    auto equip = economy::BuildDefaultEquip();
    equip[4] = 0x05u;
    if (!a.client.SendEconomyEquip(wire::EconomyEquip{economy::CompressBlob(equip)})) return Fail("SendEconomyEquip");
    std::vector<uint8_t> get_rep;
    if (!Ask(a.client, wire::kTypeEconomyGet, {}, &type, &get_rep)) return Fail("ECONOMY_GET verify failed");
    const auto es = wire::DecodeEconomyState(get_rep);
    const auto es_parsed = es ? economy::FromWire(*es) : std::nullopt;
    if (type != wire::kTypeEconomyState || !es_parsed || es_parsed->zack_cash != a_cash_after_match - 500 ||
        es_parsed->equip != equip || es_parsed->gp_0f != a_settled_gp) {
      return Fail("ECONOMY_GET did not reflect settled GP, buy cash, and equip");
    }
    if (!players_json_path.empty() &&
        !CheckPlayersJsonMatchAndBuy(players_json_path, a_settled_gp, b_settled_gp, a_cash_after_match - 500)) {
      return Fail("players.json did not reflect 2-match GP and buy cash");
    }
    std::printf("economy: 2 matches, SyncEconomyBuy, SendEconomyEquip, and ECONOMY_GET verified\n");
  }

  // Task 16a (item 13): STATS_WRITE idempotency on view 0x0D and ACK 2 on another player's xuid.
  {
    namespace rs = doa4::rpo::stats;
    using Record = doa4::rp::meet::Record;
    const Record written = {{"p20000012", "0000000000000003"}, {"p10000014", "00000002"}, {"p00000005", "00000000"}};
    rs::Views mine;
    const std::vector<uint8_t> w = wire::Encode(mine.Apply(a.signin.xuid, {{0x0D, written}}));
    std::vector<uint8_t> reply;
    const auto ack = [&](const std::vector<uint8_t>& b, uint8_t* out) {
      if (!Ask(a.client, wire::kTypeStatsWrite, b, &type, &reply)) return false;
      const auto k = wire::DecodeAck(reply);
      if (type != wire::kTypeAck || !k) return false;
      *out = k->status;
      return true;
    };
    uint8_t status = 99;
    if (!ack(w, &status) || status != 0) return Fail("STATS_WRITE: ACK 0 (status " + std::to_string(status) + ")");
    if (!ack(w, &status) || status != 1) return Fail("STATS_WRITE again: ACK 1 (status " + std::to_string(status) + ")");
    if (!Ask(a.client, wire::kTypeStatsRead, wire::Encode(wire::StatsRead{a.signin.xuid, {0x0D}}), &type, &reply))
      return Fail("STATS_READ: no reply");
    const auto st = wire::DecodeStats(reply);
    if (type != wire::kTypeStats || !st) return Fail("STATS_READ: not a STATS");
    rs::Views back;
    back.Seed(st->views);
    const std::optional<Record> got = back.Read(0x0D);
    if (!got || *got != written) return Fail("STATS_READ: the sums were not applied exactly once");
    std::printf("stats: ACK 0 then 1 for one write_id; read back applied once\n");
    const std::vector<uint8_t> other = wire::Encode(mine.Apply(b.signin.xuid, {{0x0D, written}}));
    if (!ack(other, &status) || status != 2) return Fail("STATS_WRITE of another xuid: ACK 2");
    std::printf("stats: a write naming another player: ACK 2\n");
  }

  // Task 16b + Task 9 Step 2 (scenario 2): Forged STATS_WRITE on view 0x0F prop 0x2018 (A 9000, B 7000) is stripped
  // while non-GP columns (p00000005, p20000015) persist. Verified via BOARD_READ, STATS_READ, ECONOMY_GET, and
  // players.json.
  {
    namespace rs = doa4::rpo::stats;
    namespace ps = doa4::rp::stats;
    using Record = doa4::rp::meet::Record;
    const ps::TitleColumn* col1 = ps::FindTitleColumn(0x0F, 1);
    const ps::TitleColumn* col2 = ps::FindTitleColumn(0x0F, 2);
    if (!col1 || !col2 || col1->property != 0x00000005u || col2->property != 0x20000015u)
      return Fail("boards: view 0x0F's columns are not the table's");
    const auto write = [&](Player& p, const char* hex, const char* c1, const char* c2) {
      rs::Views mine;
      const Record rec{{"p20000018", hex}, {ps::PropertyKey(col1->property), c1}, {ps::PropertyKey(col2->property), c2}};
      const std::vector<uint8_t> w = wire::Encode(mine.Apply(p.signin.xuid, {{0x0F, rec}}));
      std::vector<uint8_t> reply;
      if (!Ask(p.client, wire::kTypeStatsWrite, w, &type, &reply)) return false;
      const auto k = wire::DecodeAck(reply);
      return type == wire::kTypeAck && k && k->status == 0;
    };
    if (!write(a, "0000000000002328", "00000003", "000000000000000b") ||
        !write(b, "0000000000001b58", "00000004", "0000000000000016"))
      return Fail("boards: the 0x0F writes");
    const auto read = [&](const rs::BoardAsk& ask, wire::BoardPage* out) {
      if (!ask.key) return false;
      wire::BoardRead q;
      q.view_id = ask.key->view;
      q.rating_prop = rs::RatingPropOf(ask.key->view).value_or(0);
      q.mode = ask.key->mode;
      q.start_rank = ask.key->start_rank;
      q.xuid = ask.key->xuid;
      q.rows = ask.key->rows;
      std::vector<uint8_t> reply;
      if (!Ask(a.client, wire::kTypeBoardRead, wire::Encode(q), &type, &reply)) return false;
      const auto bd = wire::DecodeBoard(reply);
      if (type != wire::kTypeBoard || !bd) return false;
      rs::Boards cache;
      if (!cache.Put(*ask.key, bd->page, 0)) return false;
      *out = bd->page;
      return true;
    };
    const std::vector<doa4::rp::stats::View> spec = {doa4::rp::stats::View{0x0F, {1, 2}}};
    const auto rating_of = [](const wire::BoardRow& r) {
      for (const wire::Prop& p : r.props) {
        if (const auto got = rs::FromWireProp(p); got && got->first == 0x20000018u) return got->second;
      }
      return std::string("<none>");
    };
    wire::BoardPage top;
    if (!read(rs::AskFor(1, 1, 10, spec), &top)) return Fail("boards: BOARD_READ mode 0");
    if (top.total != 2 || top.rows.size() != 2) return Fail("boards: mode 0 total " + std::to_string(top.total));
    if (top.rows[0].xuid != a.signin.xuid || top.rows[0].rank != 1 || top.rows[0].name != a.id.name ||
        rating_of(top.rows[0]) != Hex64(a_settled_gp))
      return Fail("boards: mode 0 row 1 is not A's settled GP");
    if (top.rows[1].xuid != b.signin.xuid || top.rows[1].rank != 2 || top.rows[1].name != b.id.name ||
        rating_of(top.rows[1]) != Hex64(b_settled_gp))
      return Fail("boards: mode 0 row 2 is not B's settled GP");
    std::printf("boards: mode 0 gives A then B, total 2, authoritative GP + names\n");
    {
      namespace se = doa4::rp::stats_enum;
      se::Request req;
      req.type = 1;
      req.pivot = 1;
      req.rows = 10;
      req.specs_count = 1;
      const std::vector<ps::View> asked = {ps::View{0x0F, {1, 2}}};
      const uint32_t at = 0x40005000, size = se::BufferSize(10, asked);
      uint32_t skipped = 0;
      const rs::GuestPage g = rs::GuestRows(top, &skipped);
      const ps::Reply res = se::BuildPageResults(req, asked, at, size, g.ids, top.total, g.rows);
      if (res.code != se::kSuccess || res.bytes.size() != size || skipped != 0)
        return Fail("boards: the guest block was not built (skipped " + std::to_string(skipped) + ")");
      const auto be32 = [&](size_t o) { return o + 4 <= res.bytes.size() ? se::detail::Be32(res.bytes, o) : 0u; };
      const auto be64 = [&](size_t o) { return (uint64_t(be32(o)) << 32) | be32(o + 4); };
      if (be32(8) != 0x0F || be32(12) != 2 || be32(16) != 2) return Fail("boards: the guest view (total, rows)");
      const size_t rows = be32(20) - at;
      const struct {
        uint64_t xuid;
        uint64_t c1, c2;
      } want[2] = {{a.signin.xuid, 3ull << 32, 11}, {b.signin.xuid, 4ull << 32, 22}};
      for (size_t i = 0; i < 2; ++i) {
        const size_t row = rows + 0x30 * i;
        if (be64(row) != want[i].xuid || be32(row + 8) != i + 1 || be32(row + 40) != 2)
          return Fail("boards: guest row " + std::to_string(i + 1));
        const size_t cols = be32(row + 44) - at;
        if ((be32(cols) >> 16) != 1 || res.bytes[cols + 8] != 1 || be64(cols + 16) != want[i].c1 ||
            (be32(cols + 0x18) >> 16) != 2 || res.bytes[cols + 0x18 + 8] != 2 || be64(cols + 0x18 + 16) != want[i].c2)
          return Fail("boards: guest row " + std::to_string(i + 1) + "'s columns");
      }
      std::printf("boards: the page's rows reach the guest block with their columns\n");
    }
    wire::BoardPage around;
    if (!read(rs::AskFor(0, b.signin.xuid, 10, spec), &around)) return Fail("boards: BOARD_READ mode 1");
    if (around.total != 2 || around.rows.empty() || around.rows[0].rank != 1 || around.rows.size() != 2 ||
        around.rows[1].xuid != b.signin.xuid)
      return Fail("boards: mode 1 around B does not start at rank 1");
    std::printf("boards: mode 1 around B starts at rank 1\n");

    // Explicit STATS_READ + ECONOMY_GET + players.json verification that forged 0x2018 did not touch GP.
    std::vector<uint8_t> reply;
    if (!Ask(a.client, wire::kTypeStatsRead, wire::Encode(wire::StatsRead{a.signin.xuid, {0x0F}}), &type, &reply))
      return Fail("forged-check STATS_READ failed");
    const auto st = wire::DecodeStats(reply);
    if (type != wire::kTypeStats || !st) return Fail("forged-check STATS_READ invalid reply");
    rs::Views back;
    back.Seed(st->views);
    const auto rec_a = back.Read(0x0F);
    const auto field_eq = [&](const char* k, const std::string& want) {
      if (!rec_a) return false;
      const auto it = rec_a->find(k);
      return it != rec_a->end() && it->second == want;
    };
    if (!field_eq("p20000018", Hex64(a_settled_gp)) || !field_eq("p00000005", "00000003") ||
        !field_eq("p20000015", "000000000000000b")) {
      return Fail("forged STATS_WRITE modified 0x2018 or failed to persist non-GP props");
    }
    if (!Ask(a.client, wire::kTypeEconomyGet, {}, &type, &reply)) return Fail("forged-check ECONOMY_GET failed");
    const auto es_chk = wire::DecodeEconomyState(reply);
    if (type != wire::kTypeEconomyState || !es_chk || es_chk->gp_0f != a_settled_gp) {
      return Fail("forged-check ECONOMY_GET gp_0f mismatch");
    }
    if (!players_json_path.empty() &&
        !CheckPlayersJsonMatchAndBuy(players_json_path, a_settled_gp, b_settled_gp, a_cash_after_match - 500)) {
      return Fail("forged STATS_WRITE mutated players.json 0x2018");
    }
    std::printf("forged STATS_WRITE on 0x0F/0x2018 ignored; non-GP props persisted\n");
  }
  return 0;
}

int RunSelfTest(const std::string& server_exe, const std::string& scratch_dir) {
  const std::string run1 = scratch_dir + "\\r1";
  const std::string run2 = scratch_dir + "\\r2";
  // Keep admin_socket relative inside run1 (both ServerProc and RunCmd set cwd = run1) so AF_UNIX sun_path stays
  // well under 104 bytes regardless of caller %TEMP% / scratch_dir length.
  const std::string sock_rel = "a.sock";
  const std::string sock_file = run1 + "\\" + sock_rel;
  RemoveDirRecursive(run1);
  RemoveDirRecursive(run2);

  const auto cleanup_all = [&] {
    DeleteFileA(sock_file.c_str());
    RemoveDirRecursive(run1);
    RemoveDirRecursive(run2);
  };

  // ---- Phase 1: Matches, forged 0x2018, and live -admin reset-player with uninterrupted peer ----
  CreateDirectoryA(run1.c_str(), nullptr);
  CreateDirectoryA((run1 + "\\data").c_str(), nullptr);
  std::string key_out;
  DWORD ec = 1;
  if (!RunCmd(server_exe, "keygen -out \"" + run1 + "\"", &key_out, &ec) || ec != 0) {
    cleanup_all();
    return Fail("keygen phase 1");
  }
  while (!key_out.empty() && (key_out.back() == '\n' || key_out.back() == '\r' || key_out.back() == ' ')) {
    key_out.pop_back();
  }
  crypto::Key32 pub1{};
  if (!HexKey(key_out, &pub1)) {
    cleanup_all();
    return Fail("keygen pub1 hex");
  }

  const std::string cfg1 = run1 + "\\d4ro.json";
  {
    std::ostringstream js;
    js << "{\n"
       << " \"listen_tcp\": \"127.0.0.1:0\",\n"
       << " \"listen_udp\": \"127.0.0.1:0\",\n"
       << " \"data_dir\": \"" << JsonEscape(run1 + "\\data") << "\",\n"
       << " \"key_file\": \"" << JsonEscape(run1 + "\\server.key") << "\",\n"
       << " \"admin_socket\": \"" << sock_rel << "\",\n"
       << " \"builds\": [{\"id\": \"" << kBuildId << "\", \"refuse_text\": \"\"}],\n"
       << " \"zack_cash_base_pct\": 200,\n"
       << " \"match_min_s\": 0,\n"
       << " \"promos\": [{\n"
       << "  \"id\": \"holiday-2026\",\n"
       << "  \"starts_at\": \"2020-01-01T00:00:00Z\",\n"
       << "  \"ends_at\": \"2035-01-01T00:00:00Z\",\n"
       << "  \"zack_cash\": 10000,\n"
       << "  \"lobby_id\": 8,\n"
       << "  \"lobby_fallback_pick\": true,\n"
       << "  \"popup_text\": \"Holiday gift!\",\n"
       << "  \"nikki_grant_text\": \"Winter Wonderland gift!\",\n"
       << "  \"nikki_pick_text\": \"Pick another lobby!\"\n"
       << " }]\n"
       << "}\n";
    if (!WriteFileStr(cfg1, js.str())) {
      cleanup_all();
      return Fail("write phase 1 d4ro.json");
    }
  }

  ServerProc srv1;
  std::string srv_err;
  if (!srv1.Start(server_exe, run1, cfg1, pub1, &srv_err)) {
    cleanup_all();
    return Fail("start phase 1 d4ro-server: " + srv_err);
  }
  std::printf("self-test phase 1 server started\n");

  {
    Player a, b;
    wire::Sid sid1{};
    const std::string pj1 = run1 + "\\data\\players.json";
    if (RunLiveServerCore("127.0.0.1", srv1.port, pub1, pj1, a, b, &sid1) != 0) {
      for (Player* p : {&a, &b}) {
        p->carrier.Stop();
        p->client.Stop();
      }
      srv1.Stop();
      cleanup_all();
      return 1;
    }

    // Verify A initially saw active holiday-2026 promo from sign-in auto-fetch.
    if (!Wait([&] {
          std::lock_guard<std::mutex> l(a.mu);
          return !a.promos.empty();
        }, 3000)) {
      srv1.Stop();
      cleanup_all();
      return Fail("initial PROMO_LIST auto-fetch for A");
    }
    {
      std::lock_guard<std::mutex> l(a.mu);
      const auto& pr = a.promos.back();
      if (pr.zack_cash_pct != 200 || pr.items.size() != 1 || pr.items[0].id != "holiday-2026") {
        srv1.Stop();
        cleanup_all();
        return Fail("initial PROMOS mismatch for A");
      }
    }

    // Move B and A into an active room hosted by B so B stays in an active room uninterrupted when A is kicked.
    uint8_t type = 0;
    std::vector<uint8_t> rep;
    if (!Ask(b.client, wire::kTypeRoomLeave, wire::Encode(wire::RoomLeave{sid1}), &type, &rep) ||
        type != wire::kTypeAck || !wire::DecodeAck(rep) || wire::DecodeAck(rep)->status != 0) {
      srv1.Stop();
      cleanup_all();
      return Fail("B ROOM_LEAVE sid1");
    }
    if (!Ask(a.client, wire::kTypeRoomDelete, wire::Encode(wire::RoomDelete{sid1}), &type, &rep) ||
        type != wire::kTypeAck || !wire::DecodeAck(rep) || wire::DecodeAck(rep)->status != 0) {
      srv1.Stop();
      cleanup_all();
      return Fail("A ROOM_DELETE sid1");
    }
    wire::RoomGone rg_drain{};
    while (b.client.TakeRoomGone(&rg_drain)) {}
    while (a.client.TakeRoomGone(&rg_drain)) {}

    wire::RoomCreate rc2;
    if (!crypto::OsRandom(rc2.sid)) {
      srv1.Stop();
      cleanup_all();
      return Fail("OsRandom sid2");
    }
    rc2.public_slots = 2;
    rc2.record = wire::EncodeRecord({});
    if (!Ask(b.client, wire::kTypeRoomCreate, wire::Encode(rc2), &type, &rep) ||
        type != wire::kTypeRoomCreated || !wire::DecodeRoomCreated(rep) || wire::DecodeRoomCreated(rep)->status != 0) {
      srv1.Stop();
      cleanup_all();
      return Fail("B ROOM_CREATE sid2");
    }
    if (!Ask(a.client, wire::kTypeRoomJoin, wire::Encode(wire::RoomJoin{rc2.sid}), &type, &rep) ||
        type != wire::kTypeRoomJoined || !wire::DecodeRoomJoined(rep) || wire::DecodeRoomJoined(rep)->status != 0) {
      srv1.Stop();
      cleanup_all();
      return Fail("A ROOM_JOIN sid2");
    }
    for (Player* p : {&a, &b}) {
      wire::Members m;
      bool got = false;
      Wait([&] {
        wire::Members x;
        while (p->client.TakeMembers(&x)) {
          m = x;
          got = true;
        }
        return got && m.members.size() == 2;
      }, 3000);
      if (!got || m.members.size() != 2) {
        srv1.Stop();
        cleanup_all();
        return Fail("MEMBERS sid2 for " + p->who);
      }
    }

    // Inspect A via live admin socket first.
    std::string adm_out;
    if (!RunCmd(server_exe, "-admin \"" + sock_rel + "\" inspect-player -number " + std::to_string(a.signin.number),
                &adm_out, &ec, run1) ||
        ec != 0) {
      srv1.Stop();
      cleanup_all();
      return Fail("admin inspect-player failed: " + adm_out);
    }
    const auto insp_j = ParseJson(adm_out);
    const JsonVal* insp_p = insp_j ? insp_j->Get("player") : nullptr;
    if (!insp_j || !insp_j->Get("ok") || !insp_j->Get("ok")->bval || !insp_p ||
        !insp_p->Get("gp_0f") || insp_p->Get("gp_0f")->ival != 10310 ||
        !insp_p->Get("owned_lobbies_mask") || insp_p->Get("owned_lobbies_mask")->uval != 2) {
      srv1.Stop();
      cleanup_all();
      return Fail("admin inspect-player JSON mismatch: " + adm_out);
    }

    const uint32_t a_losses_before = a.client.counters().losses;
    const uint32_t a_signins_before = a.client.signins();
    size_t a_econ_before = 0, a_promos_before = 0;
    {
      std::lock_guard<std::mutex> l(a.mu);
      a_econ_before = a.econ.size();
      a_promos_before = a.promos.size();
    }

    // Scenario 4: live -admin reset-player while B stays in active room sid2 uninterrupted.
    adm_out.clear();
    if (!RunCmd(server_exe,
                "-admin \"" + sock_rel + "\" reset-player -number " + std::to_string(a.signin.number) +
                    " -gp 10000 -cash 0 -wipe-shop",
                &adm_out, &ec, run1) ||
        ec != 0) {
      srv1.Stop();
      cleanup_all();
      return Fail("admin reset-player failed: " + adm_out);
    }
    const auto reset_j = ParseJson(adm_out);
    const JsonVal* reset_p = reset_j ? reset_j->Get("player") : nullptr;
    if (!reset_j || !reset_j->GetBool("ok") || !reset_j->GetBool("kicked") || !reset_p ||
        reset_p->GetI64("gp_0f") != 10000 || reset_p->GetU64("zack_cash") != 0 ||
        reset_p->GetU64("reset_epoch") != 1 || reset_p->GetU64("owned_lobbies_mask") != 0 ||
        !reset_p->GetBool("force_clear_new_badges")) {
      srv1.Stop();
      cleanup_all();
      return Fail("admin reset-player JSON mismatch: " + adm_out);
    }

    if (!Wait([&] { return a.client.counters().losses > a_losses_before; }, 3000)) {
      srv1.Stop();
      cleanup_all();
      return Fail("wiped client A was not kicked");
    }

    // B stays connected in active room sid2 uninterrupted.
    if (b.client.link() != Client::Link::kUp || b.client.counters().losses != 0 || b.client.TakeRoomGone(&rg_drain)) {
      srv1.Stop();
      cleanup_all();
      return Fail("peer B was disrupted by A's admin reset");
    }
    if (!Ask(b.client, wire::kTypeRoomHeartbeat, wire::Encode(wire::RoomHeartbeat{rc2.sid, 2, {}}), &type, &rep) ||
        type != wire::kTypeAck || !wire::DecodeAck(rep) || wire::DecodeAck(rep)->status != 0) {
      srv1.Stop();
      cleanup_all();
      return Fail("peer B ROOM_HEARTBEAT after A reset failed");
    }
    if (!Ask(b.client, wire::kTypeEconomyGet, {}, &type, &rep) || type != wire::kTypeEconomyState ||
        !wire::DecodeEconomyState(rep)) {
      srv1.Stop();
      cleanup_all();
      return Fail("peer B ECONOMY_GET after A reset failed");
    }

    // Wiped client A auto-reconnects and receives clean reset ECONOMY_STATE + empty PROMOS.
    if (!Wait([&] {
          return a.client.signins() > a_signins_before && a.client.link() == Client::Link::kUp;
        }, 5000)) {
      srv1.Stop();
      cleanup_all();
      return Fail("wiped client A did not reconnect");
    }
    if (!Wait([&] {
          std::lock_guard<std::mutex> l(a.mu);
          return a.econ.size() > a_econ_before && a.promos.size() > a_promos_before;
        }, 3000)) {
      srv1.Stop();
      cleanup_all();
      return Fail("reconnected A did not receive ECONOMY_STATE and PROMOS");
    }
    {
      std::lock_guard<std::mutex> l(a.mu);
      const auto es_reset = economy::FromWire(a.econ.back());
      if (!es_reset || !es_reset->migrated || es_reset->migration_eligible ||
          !es_reset->force_clear_new_badges || es_reset->reset_epoch != 1 || es_reset->gp_0f != 10000 ||
          es_reset->zack_cash != 0 || economy::OwnedLobbiesMask(es_reset->owned) != 0) {
        srv1.Stop();
        cleanup_all();
        return Fail("reconnected A ECONOMY_STATE did not reflect reset");
      }
      if (!a.promos.back().items.empty()) {
        srv1.Stop();
        cleanup_all();
        return Fail("reconnected A active promo was not blocked after -wipe-shop");
      }
    }
    // Even if a client sends PROMO_CLAIM directly, both stages were pre-marked claimed by -wipe-shop, so the server
    // returns ACK(0) idempotently with zero cash and zero lobby grants.
    if (!a.client.SyncPromoClaim("holiday-2026", wire::kPromoStagePopup, 0) ||
        !a.client.SyncPromoClaim("holiday-2026", wire::kPromoStageLobby, 0)) {
      srv1.Stop();
      cleanup_all();
      return Fail("idempotent SyncPromoClaim on blocked promo failed");
    }
    if (!Ask(a.client, wire::kTypeEconomyGet, {}, &type, &rep) || type != wire::kTypeEconomyState) {
      srv1.Stop();
      cleanup_all();
      return Fail("post-promo ECONOMY_GET failed");
    }
    {
      const auto es_after_promo = wire::DecodeEconomyState(rep);
      const auto st_after_promo = es_after_promo ? economy::FromWire(*es_after_promo) : std::nullopt;
      if (!st_after_promo || st_after_promo->zack_cash != 0 ||
          economy::OwnedLobbiesMask(st_after_promo->owned) != 0) {
        srv1.Stop();
        cleanup_all();
        return Fail("blocked promo granted cash or lobby after -wipe-shop");
      }
    }
    if (b.client.link() != Client::Link::kUp || b.client.counters().losses != 0 || b.client.TakeRoomGone(&rg_drain)) {
      srv1.Stop();
      cleanup_all();
      return Fail("peer B disrupted after A reconnect");
    }
    std::printf("admin reset: live -admin reset-player kicked A, kept B in active room, blocked promo\n");

    for (Player* p : {&a, &b}) {
      p->carrier.Stop();
      p->client.Stop();
    }
  }
  srv1.Stop();

  // ---- Phase 2: Option A migration on pre-seeded legacy player vs brand-new player ----
  CreateDirectoryA(run2.c_str(), nullptr);
  CreateDirectoryA((run2 + "\\data").c_str(), nullptr);
  key_out.clear();
  if (!RunCmd(server_exe, "keygen -out \"" + run2 + "\"", &key_out, &ec) || ec != 0) {
    cleanup_all();
    return Fail("keygen phase 2");
  }
  while (!key_out.empty() && (key_out.back() == '\n' || key_out.back() == '\r' || key_out.back() == ' ')) {
    key_out.pop_back();
  }
  crypto::Key32 pub2{};
  if (!HexKey(key_out, &pub2)) {
    cleanup_all();
    return Fail("keygen pub2 hex");
  }

  Player legacy, fresh;
  legacy.who = "LEGACY";
  fresh.who = "FRESH";
  legacy.id.name = "LEGACY";
  fresh.id.name = "FRESH";
  if (!crypto::OsRandom(legacy.id.seed) || !crypto::OsRandom(fresh.id.seed)) {
    cleanup_all();
    return Fail("OsRandom phase 2");
  }
  const crypto::Key32 legacy_pub = crypto::Ed25519Public(legacy.id.seed);
  const std::string legacy_pub_hex = HexBytes(legacy_pub);
  const std::string pj2 = run2 + "\\data\\players.json";
  {
    // Pre-seed player #1 with 10 wins (0x0C / 0x2009 = 10 -> MigrationCashCap = 45,000), 15,000 GP (0x0F / 0x2018),
    // and NO economy record.
    std::ostringstream seed_json;
    seed_json << "{\n"
              << " \"last_number\": 1,\n"
              << " \"keys\": {\n"
              << "  \"" << legacy_pub_hex << "\": 1\n"
              << " },\n"
              << " \"players\": {\n"
              << "  \"1\": {\n"
              << "   \"number\": 1,\n"
              << "   \"xuid\": 2533274790395905,\n"
              << "   \"name\": \"LEGACY\",\n"
              << "   \"created\": \"2026-11-24T12:00:00Z\",\n"
              << "   \"stats\": {\n"
              << "    \"12\": {\"8201\": {\"type\": 2, \"raw\": \"" << LeHex64(10) << "\"}},\n"
              << "    \"15\": {\"8216\": {\"type\": 2, \"raw\": \"" << LeHex64(15000) << "\"}}\n"
              << "   }\n"
              << "  }\n"
              << " }\n"
              << "}\n";
    if (!WriteFileStr(pj2, seed_json.str())) {
      cleanup_all();
      return Fail("write pre-seeded players.json");
    }
  }
  const std::string cfg2 = run2 + "\\d4ro.json";
  {
    std::ostringstream js;
    js << "{\n"
       << " \"listen_tcp\": \"127.0.0.1:0\",\n"
       << " \"listen_udp\": \"127.0.0.1:0\",\n"
       << " \"data_dir\": \"" << JsonEscape(run2 + "\\data") << "\",\n"
       << " \"key_file\": \"" << JsonEscape(run2 + "\\server.key") << "\",\n"
       << " \"builds\": [{\"id\": \"" << kBuildId << "\", \"refuse_text\": \"\"}]\n"
       << "}\n";
    if (!WriteFileStr(cfg2, js.str())) {
      cleanup_all();
      return Fail("write phase 2 d4ro.json");
    }
  }

  ServerProc srv2;
  if (!srv2.Start(server_exe, run2, cfg2, pub2, &srv_err)) {
    cleanup_all();
    return Fail("start phase 2 d4ro-server: " + srv_err);
  }

  {
    ClientConfig lcfg, fcfg;
    SetupPlayerCfg(&legacy, "127.0.0.1", srv2.port, pub2, &lcfg);
    SetupPlayerCfg(&fresh, "127.0.0.1", srv2.port, pub2, &fcfg);

    legacy.signin = legacy.client.Start(lcfg, legacy.id, Prefixed(legacy.who));
    if (legacy.signin.result != SignIn::Result::kOk || legacy.signin.number != 1) {
      srv2.Stop();
      cleanup_all();
      return Fail("LEGACY sign-in");
    }
    if (!Wait([&] {
          std::lock_guard<std::mutex> l(legacy.mu);
          return !legacy.econ.empty();
        }, 3000)) {
      srv2.Stop();
      cleanup_all();
      return Fail("LEGACY ECONOMY_GET");
    }
    {
      std::lock_guard<std::mutex> l(legacy.mu);
      const auto es0 = economy::FromWire(legacy.econ.front());
      if (!es0 || es0->migrated || !es0->migration_eligible || es0->gp_0f != 15000 || es0->gp_0e != 10000) {
        srv2.Stop();
        cleanup_all();
        return Fail("LEGACY initial ECONOMY_STATE was not migration_eligible");
      }
    }

    // Build a local profile block with 500,000 Zack Cash (> 45,000 cap) and 200,000s playtime (> 180,000 cap).
    std::array<uint8_t, economy::kProfileBlockSize> shop_block{};
    const auto def_owned = economy::BuildDefaultOwned();
    const auto def_equip = economy::BuildDefaultEquip();
    std::memcpy(shop_block.data() + economy::kOwnedOff, def_owned.data(), def_owned.size());
    std::memcpy(shop_block.data() + economy::kEquipOff, def_equip.data(), def_equip.size());
    shop_block[economy::kOwnedOff + 0x0100] = 0x55u;
    const auto write_be64 = [&](size_t off, uint64_t val) {
      for (int i = 0; i < 8; ++i) {
        shop_block[off + static_cast<size_t>(i)] = static_cast<uint8_t>((val >> ((7 - i) * 8)) & 0xFFu);
      }
    };
    write_be64(economy::kCashOff, 500000ull);
    write_be64(economy::kPlaytimeOff, 200000ull);
    write_be64(economy::kMilestoneOff, 3600ull);
    const wire::EconomyMigrate mig = economy::SnapshotForMigration(shop_block);

    uint8_t type = 0;
    std::vector<uint8_t> rep;
    if (!Ask(legacy.client, wire::kTypeEconomyMigrate, wire::Encode(mig), &type, &rep) ||
        type != wire::kTypeEconomyState) {
      srv2.Stop();
      cleanup_all();
      return Fail("LEGACY ECONOMY_MIGRATE failed");
    }
    const auto mig_wire = wire::DecodeEconomyState(rep);
    const auto mig_st = mig_wire ? economy::FromWire(*mig_wire) : std::nullopt;
    if (!mig_st || !mig_st->migrated || mig_st->migration_eligible || mig_st->zack_cash != 45000 ||
        mig_st->playtime_sec != 180000 || mig_st->milestone_sec != 3600 || mig_st->owned[0x0100] != 0x55u) {
      srv2.Stop();
      cleanup_all();
      return Fail("LEGACY migrated ECONOMY_STATE clamping mismatch");
    }
    // Duplicate ECONOMY_MIGRATE must be refused with ACK StatusAlready (1).
    if (!Ask(legacy.client, wire::kTypeEconomyMigrate, wire::Encode(mig), &type, &rep) ||
        type != wire::kTypeAck || !wire::DecodeAck(rep) || wire::DecodeAck(rep)->status != 1) {
      srv2.Stop();
      cleanup_all();
      return Fail("duplicate ECONOMY_MIGRATE did not return ACK 1");
    }

    // Brand-new player starts already migrated with 10,000 cash and migration_eligible=false.
    fresh.signin = fresh.client.Start(fcfg, fresh.id, Prefixed(fresh.who));
    if (fresh.signin.result != SignIn::Result::kOk || fresh.signin.number != 2) {
      srv2.Stop();
      cleanup_all();
      return Fail("FRESH sign-in");
    }
    if (!Wait([&] {
          std::lock_guard<std::mutex> l(fresh.mu);
          return !fresh.econ.empty();
        }, 3000)) {
      srv2.Stop();
      cleanup_all();
      return Fail("FRESH ECONOMY_GET");
    }
    {
      std::lock_guard<std::mutex> l(fresh.mu);
      const auto es_f = economy::FromWire(fresh.econ.front());
      if (!es_f || !es_f->migrated || es_f->migration_eligible || es_f->zack_cash != 10000 ||
          es_f->gp_0e != 10000 || es_f->gp_0f != 10000) {
        srv2.Stop();
        cleanup_all();
        return Fail("FRESH initial ECONOMY_STATE mismatch");
      }
    }

    std::string pj2_text;
    if (!ReadFileStr(pj2, &pj2_text)) {
      srv2.Stop();
      cleanup_all();
      return Fail("read phase 2 players.json");
    }
    const auto pj2_json = ParseJson(pj2_text);
    const JsonVal* p2_players = pj2_json ? pj2_json->Get("players") : nullptr;
    const JsonVal* p2_leg = p2_players ? p2_players->Get("1") : nullptr;
    const JsonVal* p2_fr = p2_players ? p2_players->Get("2") : nullptr;
    const JsonVal* p2_leg_ec = p2_leg ? p2_leg->Get("economy") : nullptr;
    const JsonVal* p2_fr_ec = p2_fr ? p2_fr->Get("economy") : nullptr;
    if (!p2_leg_ec || !p2_fr_ec || !p2_leg_ec->GetBool("migrated") ||
        p2_leg_ec->GetU64("zack_cash") != 45000 || p2_leg_ec->GetU64("playtime_sec") != 180000 ||
        !p2_fr_ec->GetBool("migrated") || p2_fr_ec->GetU64("zack_cash") != 10000) {
      srv2.Stop();
      cleanup_all();
      return Fail("phase 2 players.json migration mismatch");
    }
    std::printf("migration: Option A legacy (clamped to 45000) vs fresh (10000, migrated) verified\n");

    legacy.client.Stop();
    fresh.client.Stop();
  }
  srv2.Stop();
  cleanup_all();
  std::printf("interop PASSED\n");
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 4 && std::string(argv[1]) == "--self-test") {
    return RunSelfTest(argv[2], argv[3]);
  }
  if (argc != 4) {
    std::printf("usage: rpo_interop <server IPv4> <port> <server public key hex>\n");
    std::printf("   or: rpo_interop --self-test <d4ro-server.exe> <scratch dir>\n");
    return Fail("arguments");
  }
  crypto::Key32 key{};
  if (!HexKey(argv[3], &key)) return Fail("the public key is not 64 hex digits");
  const int port = std::atoi(argv[2]);
  if (port <= 0 || port > 65535) return Fail("the port");

  Player a, b;
  wire::Sid sid{};
  const int rc = RunLiveServerCore(argv[1], static_cast<uint16_t>(port), key, "", a, b, &sid);
  for (Player* p : {&a, &b}) {
    p->carrier.Stop();
    p->client.Stop();
  }
  if (rc != 0) return rc;
  std::printf("interop PASSED\n");
  return 0;
}
