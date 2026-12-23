// The retail online proof's switch (rp_switch.h). No SDK: the host test builds this file and rp_answers.cpp alone.
#include "rp_switch.h"

#include "rpo_config.h"  // Task 12: the built-in server (header only: no rpo_*.cpp is needed to link this file)

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <process.h>
#define RP_GETPID _getpid
#else
#include <unistd.h>
#define RP_GETPID getpid
#endif

namespace doa4::rp {
namespace {

bool AllDigits(std::string_view v) {
  if (v.empty()) return false;
  for (char c : v) {
    if (c < '0' || c > '9') return false;
  }
  return true;
}

// Canonical decimal: digits only, no leading zero (the single digit 0 is zero), at most 9 of them (no overflow).
std::optional<uint32_t> Number(std::string_view v) {
  if (!AllDigits(v) || v.size() > 9) return std::nullopt;
  if (v.size() > 1 && v[0] == '0') return std::nullopt;
  uint32_t n = 0;
  for (char c : v) n = n * 10 + uint32_t(c - '0');
  return n;
}

bool ValidName(std::string_view v) {
  if (v.empty() || v.size() > 15) return false;
  for (char c : v) {
    const bool upper = c >= 'A' && c <= 'Z';
    const bool digit = c >= '0' && c <= '9';
    if (!upper && !digit) return false;
  }
  return true;
}

// The folder exists, is a folder, and this process can create (and remove) a file in it. Empty when it is usable.
std::string FolderProblem(const std::string& dir) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const std::string shown = "DOA4_RP_DIR=" + Printable(dir);
  fs::path path;
  try {
    path = fs::path(std::u8string(dir.begin(), dir.end()));  // the value is UTF-8; other bytes throw here
  } catch (const std::exception&) {
    return shown + " is not a path";
  }
  if (!fs::exists(path, ec)) return shown + " does not exist";
  if (!fs::is_directory(path, ec)) return shown + " is not a folder";
  const fs::path probe = path / (".rp_write_probe_" + std::to_string(RP_GETPID()));
  FILE* f = nullptr;
#ifdef _WIN32
  if (_wfopen_s(&f, probe.c_str(), L"wb") != 0) f = nullptr;
#else
  f = std::fopen(probe.c_str(), "wb");
#endif
  if (!f) return shown + " takes no new file";
  std::fclose(f);
  fs::remove(probe, ec);
  return {};
}

// ---- Task 12: DOA4_RP=online's settings (rp_switch.h) ----

// An IPv4 address as text: four canonical decimal numbers 0 to 255 joined by three dots.
bool Ipv4Text(std::string_view v) {
  int parts = 0;
  size_t start = 0;
  while (true) {
    const size_t dot = v.find('.', start);
    const std::string_view part = v.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start);
    const std::optional<uint32_t> n = Number(part);
    if (!n || *n > 255) return false;
    ++parts;
    if (dot == std::string_view::npos) break;
    start = dot + 1;
  }
  return parts == 4;
}

// A host name: letters, digits, '-' and '.', labels of 1 to 63 bytes, none starting or ending with '-', at most 253.
bool NameText(std::string_view v) {
  if (v.empty() || v.size() > 253) return false;
  size_t start = 0;
  while (true) {
    const size_t dot = v.find('.', start);
    const std::string_view label = v.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start);
    if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-') return false;
    for (char c : label) {
      const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-';
      if (!ok) return false;
    }
    if (dot == std::string_view::npos) return true;
    start = dot + 1;
  }
}

// host:port as DOA4_RPO_SERVER takes it. A host of digits and dots only is read as an IPv4 address.
bool ServerText(std::string_view v, std::string* host, uint16_t* port) {
  const size_t colon = v.find(':');
  if (colon == std::string_view::npos || v.find(':', colon + 1) != std::string_view::npos) return false;
  const std::string_view h = v.substr(0, colon);
  const std::optional<uint32_t> p = Number(v.substr(colon + 1));
  if (!p || *p < 1 || *p > 65535) return false;
  const bool digits_and_dots = !h.empty() && h.find_first_not_of("0123456789.") == std::string_view::npos;
  if (digits_and_dots ? !Ipv4Text(h) : !NameText(h)) return false;
  *host = std::string(h);
  *port = uint16_t(*p);
  return true;
}

int HexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool KeyText(std::string_view v, std::array<uint8_t, 32>* key) {
  if (v.size() != 64) return false;
  std::array<uint8_t, 32> k{};
  for (size_t i = 0; i < 32; ++i) {
    const int hi = HexDigit(v[2 * i]);
    const int lo = HexDigit(v[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    k[i] = uint8_t(hi * 16 + lo);
  }
  *key = k;
  return true;
}

// The proof's own variables, which `online` ignores (rp_switch.h), in the order Switch::ignored lists them.
constexpr const char* kProofVariables[] = {"DOA4_RP_INDEX", "DOA4_RP_NAME",  "DOA4_RP_DIR",     "DOA4_RP_PING",
                                           "DOA4_RP_POKE",  "DOA4_RP_STATS", "DOA4_RP_ANSWERS", "DOA4_RP_DIAG"};

// Task 5: DOA4_RPO_SIM's shape, the rule of np_transport.cpp's sim::Parse (three unsigned decimal fields of 1 to 5
// digits joined by commas; delay and jitter at most 10000, loss at most 100), written here because this file is linked
// without np_transport.cpp (run_rp_switch_test.bat, run_rp_hash_test.bat).
bool SimText(std::string_view text) {
  uint32_t v[3] = {0, 0, 0};
  size_t field = 0, digits = 0;
  for (size_t i = 0; i <= text.size(); ++i) {
    if (i == text.size() || text[i] == ',') {
      if (digits == 0 || field >= 3) return false;
      ++field;
      digits = 0;
      continue;
    }
    const char c = text[i];
    if (c < '0' || c > '9' || field >= 3 || ++digits > 5) return false;
    v[field] = v[field] * 10 + uint32_t(c - '0');
  }
  return field == 3 && v[0] <= 10000 && v[1] <= 10000 && v[2] <= 100;
}

}  // namespace

// Moved out of the anonymous namespace (Task 5, F2: declared in rp_switch.h for the host test); its helpers above stay
// in the anonymous namespace.
void ParseOnline(const std::function<std::string(const char*)>& env, Switch& s, std::vector<std::string>& problems,
                 bool allow_sim) {
  // Task 5 (MW-13): the network simulator's test switches (Task 8b: the third one); with allow_sim false (the release
  // build) none of these variables is asked for, so none is listed or refused
  if (allow_sim) {
    if (const std::string v = env("DOA4_RPO_SIM"); !v.empty()) {
      if (SimText(v)) {
        s.rpo_sim = v;
      } else {
        problems.push_back("DOA4_RPO_SIM=" + Printable(v) +
                           " is not delay_ms,jitter_ms,loss_pct (delay and jitter 0-10000, loss 0-100)");
      }
    }
    if (const std::string v = env("DOA4_RPO_SIM_SEED"); !v.empty()) {
      if (const std::optional<uint32_t> n = Number(v)) {
        s.rpo_sim_seed = *n;
      } else {
        problems.push_back("DOA4_RPO_SIM_SEED=" + Printable(v) + " is not a number (0-999999999)");
      }
    }
    if (const std::string v = env("DOA4_RPO_SIM_DROP_END_ACKS"); !v.empty()) {  // match-wait Task 8b
      if (v == "1") {
        s.rpo_sim_drop_end_acks = true;
      } else {
        problems.push_back("DOA4_RPO_SIM_DROP_END_ACKS=" + Printable(v) + " is not 1");
      }
    }
    if (const std::string v = env("DOA4_RPO_SIM_REFUSE_LOADS"); !v.empty()) {
      const size_t comma = v.find(',');
      const std::optional<uint32_t> every = Number(v.substr(0, comma));
      const std::optional<uint32_t> tries = comma == std::string::npos ? std::nullopt : Number(v.substr(comma + 1));
      if (every && tries && *every >= 1 && *every <= 999 && *tries <= 999) {
        s.rpo_sim_refuse_every = *every;
        s.rpo_sim_refuse_tries = *tries;
      } else {
        problems.push_back("DOA4_RPO_SIM_REFUSE_LOADS=" + Printable(v) + " is not every,tries (1-999,0-999)");
      }
    }
    if (const std::string v = env("DOA4_RPO_SIM_DESYNC"); !v.empty()) {
      if (const std::optional<uint32_t> n = Number(v); n && *n >= 1) {
        s.rpo_sim_desync = *n;
      } else {
        problems.push_back("DOA4_RPO_SIM_DESYNC=" + Printable(v) + " is not a tick (1-999999999)");
      }
    }
  }
  for (const char* name : kProofVariables) {
    if (!env(name).empty()) s.ignored.push_back(name);
  }
  s.rpo_host = std::string(rpo::kServerHost);
  s.rpo_port = rpo::kServerPort;
  s.rpo_key = rpo::kServerKey;
  if (const std::string v = env("DOA4_RPO_SERVER"); !v.empty()) {
    std::string host;
    uint16_t port = 0;
    if (ServerText(v, &host, &port)) {
      s.rpo_host = std::move(host);
      s.rpo_port = port;
      s.rpo_server_given = true;
    } else {
      problems.push_back("DOA4_RPO_SERVER=" + Printable(v) +
                         " is not host:port (an IPv4 address or a name, port 1 to 65535)");
    }
  }
  bool key_refused = false;
  if (const std::string v = env("DOA4_RPO_KEY"); !v.empty()) {
    if (KeyText(v, &s.rpo_key)) {
      s.rpo_key_given = true;
    } else {
      problems.push_back("DOA4_RPO_KEY=" + Printable(v) + " is not 64 hex digits");
      key_refused = true;
    }
  }
  // Review C1: a server with the all-zero key is "no server" (the zero key means "no key given", and Ed25519 accepts a
  // forged signature against it): refused as a bad value. rpo_config.h asserts the built-ins never pair that way.
  if (!s.rpo_host.empty() && s.rpo_key == std::array<uint8_t, 32>{} && !key_refused) {
    problems.push_back("DOA4_RPO_KEY is missing or all zero: DOA4_RPO_SERVER=" + Printable(s.rpo_host + ":" +
                       std::to_string(s.rpo_port)) + " needs the server's key");
  }
  if (const std::string v = env("DOA4_RPO_UDP_PORT"); !v.empty()) {
    const std::optional<uint32_t> n = Number(v);
    if (n && *n >= 1024 && *n <= 65535) {
      s.rpo_udp_port = uint16_t(*n);
    } else {
      problems.push_back("DOA4_RPO_UDP_PORT=" + Printable(v) + " is not 1024 to 65535");
    }
  }
  for (const auto& [name, flag] : {std::pair<const char*, bool*>{"DOA4_RPO_ALLOW_PRIVATE", &s.rpo_allow_private},
                                   std::pair<const char*, bool*>{"DOA4_RPO_BLOCK_DIRECT", &s.rpo_block_direct}}) {
    const std::string v = env(name);
    if (v == "1") {
      *flag = true;
    } else if (!v.empty()) {
      problems.push_back(std::string(name) + "=" + Printable(v) + " is not 1");
    }
  }
}

namespace {

// The answers file's bytes, or std::nullopt when it cannot be read (not a path, missing, a folder, a read error).
std::optional<std::string> ReadFile(const std::string& file) {
  namespace fs = std::filesystem;
  std::error_code ec;
  fs::path path;
  try {
    path = fs::path(std::u8string(file.begin(), file.end()));
  } catch (const std::exception&) {
    return std::nullopt;
  }
  if (!fs::is_regular_file(path, ec)) return std::nullopt;
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::nullopt;
  std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (in.bad()) return std::nullopt;
  return bytes;
}

}  // namespace

std::string Printable(std::string_view value) {
  static const char kHex[] = "0123456789ABCDEF";
  std::string out;
  for (char c : value) {
    const unsigned char b = static_cast<unsigned char>(c);
    if (b >= 0x20 && b <= 0x7E) {
      out += c;
    } else {
      out += "\\x";
      out += kHex[b >> 4];
      out += kHex[b & 0xF];
    }
  }
  return out;
}

Switch Parse(const std::function<std::string(const char*)>& env) {
  std::vector<std::string> problems;
  Switch s;

  const std::string hash = env("DOA4_RP_HASH_SESSION");
  if (hash == "1") {
    s.hash_session = true;
  } else if (!hash.empty()) {
    problems.push_back("DOA4_RP_HASH_SESSION=" + Printable(hash) + " is not 1");
  }

  const std::string mode = env("DOA4_RP");
  if (mode == "log") {
    s.mode = Mode::kLog;
  } else if (mode == "on") {
    s.mode = Mode::kOn;
  } else if (mode == "online") {
    s.mode = Mode::kOnline;
  } else if (mode == "off") {
    s.mode = Mode::kOff;  // Task 12: kOff in every build (the test and release builds' unset is `online`)
  } else if (!mode.empty()) {
    problems.push_back("DOA4_RP=" + Printable(mode) + " is not off, log, on or online");
  } else {
#if defined(DOA4_RPO_TEST_BUILD) || defined(DOA4_RPO_RELEASE)
    s.mode = Mode::kOnline;  // D22, release plan Task 1: test and release builds start online unless DOA4_RP says not
#endif
  }

  // Task 5 (MW-13): the network simulator's test switch is never read in the release build
#ifdef DOA4_RPO_RELEASE
  constexpr bool kAllowSim = false;
#else
  constexpr bool kAllowSim = true;
#endif
  if (s.mode == Mode::kOnline) ParseOnline(env, s, problems, kAllowSim);  // the proof's variables below are not read

  if (s.mode == Mode::kLog || s.mode == Mode::kOn) {
    const std::string diag = env("DOA4_RP_DIAG");
    if (diag == "1") {
      s.diag = true;
    } else if (!diag.empty()) {
      problems.push_back("DOA4_RP_DIAG=" + Printable(diag) + " is not 1");
    }
  }

  if (s.mode == Mode::kOn) {
    const std::string index = env("DOA4_RP_INDEX");
    if (index == "1" || index == "2") {
      s.index = index[0] - '0';
    } else {
      problems.push_back(index.empty() ? "DOA4_RP_INDEX is missing (1 or 2)"
                                       : "DOA4_RP_INDEX=" + Printable(index) + " is not 1 or 2");
    }

    const std::string name = env("DOA4_RP_NAME");
    if (ValidName(name)) {
      s.name = name;
    } else {
      problems.push_back(name.empty() ? "DOA4_RP_NAME is missing (A-Z, 0-9, 1 to 15 characters)"
                                      : "DOA4_RP_NAME=" + Printable(name) + " is not A-Z, 0-9, 1 to 15 characters");
    }

    const std::string dir = env("DOA4_RP_DIR");
    if (dir.empty()) {
      problems.push_back("DOA4_RP_DIR is missing (a folder)");
    } else if (std::string why = FolderProblem(dir); !why.empty()) {
      problems.push_back(why);
    } else {
      s.dir = dir;
    }

    if (const std::string ping = env("DOA4_RP_PING"); !ping.empty()) {
      const std::optional<uint32_t> n = Number(ping);
      if (n && *n >= 1 && *n <= 999) {
        s.ping_ms = int(*n);
      } else {
        problems.push_back("DOA4_RP_PING=" + Printable(ping) + " is not 1 to 999");
      }
    }

    if (const std::string poke = env("DOA4_RP_POKE"); !poke.empty()) {
      if (const std::optional<uint32_t> n = Number(poke)) {
        s.poke_frame = *n;
      } else {
        problems.push_back("DOA4_RP_POKE=" + Printable(poke) + " is not a frame number");
      }
    }

    if (const std::string stats = env("DOA4_RP_STATS"); stats == "empty") {
      s.stats_empty = true;
    } else if (!stats.empty() && stats != "keep") {
      problems.push_back("DOA4_RP_STATS=" + Printable(stats) + " is not keep or empty");
    }

    if (const std::string file = env("DOA4_RP_ANSWERS"); !file.empty()) {
      const std::string shown = "DOA4_RP_ANSWERS=" + Printable(file);
      if (const std::optional<std::string> bytes = ReadFile(file); !bytes) {
        problems.push_back(shown + " cannot be read");
      } else if (Answers a = ParseAnswers(*bytes); !a.problem.empty()) {
        problems.push_back(shown + " " + a.problem);
      } else {
        s.answers_file = file;
        s.answers = std::move(a);
      }
    }
  }

  if (problems.empty()) return s;
  // Refused: the base build, as if DOA4_RP were unset. The hash-session control is read whatever DOA4_RP is, so a valid
  // DOA4_RP_HASH_SESSION=1 stays (s.hash_session is false when that variable itself was refused).
  Switch refused;
  refused.hash_session = s.hash_session;
  for (const std::string& p : problems) {
    if (!refused.problem.empty()) refused.problem += ", ";
    refused.problem += p;
  }
  return refused;
}

const Switch& Get() {
  static const Switch s = Parse([](const char* name) -> std::string {
#ifdef _WIN32
    char* v = nullptr;
    size_t size = 0;
    if (_dupenv_s(&v, &size, name) != 0 || !v) return std::string();
    std::string value(v);
    std::free(v);
    return value;
#else
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
#endif
  });
  return s;
}

}  // namespace doa4::rp
