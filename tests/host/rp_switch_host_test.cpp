// Host test for the retail online proof's switch (src/retail/rp_switch.h, rp_switch.cpp): Parse over a fake
// environment. Built and run by run_rp_switch_test.bat.
//
// The contract (plan Task 2, Step 1; brief ruling R2):
// - DOA4_RP unset gives kOff, `log` gives kLog, `on` with every required value gives kOn, anything else is refused;
// - with `on`, DOA4_RP_INDEX (1 or 2), DOA4_RP_NAME (A-Z, 0-9, 1 to 15) and DOA4_RP_DIR (an existing, writable
//   folder) are required; DOA4_RP_PING is 1 to 999 (default 10), DOA4_RP_POKE a frame number (default none),
//   DOA4_RP_STATS keep or empty (default keep); those are read only with `on`;
// - DOA4_RP_HASH_SESSION is read whatever DOA4_RP is: exactly `1` is true, unset or empty false, anything else refused;
// - a refused switch is kOff with a `problem` naming the variable, and none of the other values carried over except
//   hash_session, which a valid DOA4_RP_HASH_SESSION=1 keeps (a refused DOA4_RP runs as if it were unset).
// Temp folders live under %TEMP%\doa4_rp_switch_test_<pid>\ and are removed at the end (only what this test made).

#include "../../src/retail/rp_switch.h"
#include "../../src/retail/rpo_config.h"  // release plan Task 1: kBuildId, kServerHost, kReleaseMarker per build

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <vector>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <system_error>

#ifdef _WIN32
#include <process.h>
#define RP_GETPID _getpid
#else
#include <unistd.h>
#define RP_GETPID getpid
#endif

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

using doa4::rp::Mode;
using doa4::rp::Parse;
using doa4::rp::Switch;
using Env = std::map<std::string, std::string>;

static Switch Run(const Env& env) {
  return Parse([&env](const char* name) -> std::string {
    const auto it = env.find(name);
    return it == env.end() ? std::string() : it->second;
  });
}

static bool Names(const Switch& s, const char* variable) { return s.problem.find(variable) != std::string::npos; }

// Parse, with an exception turned into a FAIL line instead of the end of the run (M1: no environment value may end the
// game at start). True when Parse threw.
static bool Threw(const std::map<std::string, std::string>& env, Switch* out) {
  try {
    *out = Run(env);
    return false;
  } catch (const std::exception& e) {
    std::printf("  Parse threw: %s\n", e.what());
    std::fflush(stdout);
    return true;
  }
}

using Key = std::array<uint8_t, 32>;

// 64 lower-case hex digits, byte 0 first.
static std::string Hex(const Key& k) {
  static const char kDigits[] = "0123456789abcdef";
  std::string s;
  for (uint8_t b : k) {
    s += kDigits[b >> 4];
    s += kDigits[b & 0xF];
  }
  return s;
}

// Task 12: the real-online settings at their defaults (nothing of a refused or another mode's value kept).
static bool RpoDefaults(const Switch& s) {
  return s.rpo_host.empty() && s.rpo_port == 0 && !s.rpo_server_given && s.rpo_key == Key{} &&
         !s.rpo_key_given && s.rpo_udp_port == 7240 && !s.rpo_allow_private && !s.rpo_block_direct &&
         s.ignored.empty() && s.rpo_sim.empty() && s.rpo_sim_seed == 1 &&  // Task 5 (F4): the sim switches too
         !s.rpo_sim_drop_end_acks;                                         // Task 8b
}

// A refusal: kOff, a problem naming `variable`, and nothing of the parsed values kept.
static bool Refused(const Switch& s, const char* variable) {
  return s.mode == Mode::kOff && Names(s, variable) && s.index == 0 && s.name.empty() && s.dir.empty() &&
         s.ping_ms == 10 && !s.poke_frame.has_value() && !s.stats_empty && !s.hash_session && !s.diag &&
         s.answers_file.empty() && RpoDefaults(s);
}

// What an unset DOA4_RP gives: `online` in a build with DOA4_RPO_TEST_BUILD (plan D22) or DOA4_RPO_RELEASE (release
// plan Task 1), else kOff. The runner compiles this file and rp_switch.cpp three ways (run_rp_switch_test.bat) and
// passes each exe its define's name (kVariantDefine), so a define that never reached a compile line is a FAIL.
#if defined(DOA4_RPO_TEST_BUILD)
constexpr Mode kUnset = Mode::kOnline;
constexpr const char* kVariant = "test build (DOA4_RPO_TEST_BUILD)";
constexpr std::string_view kVariantDefine = "DOA4_RPO_TEST_BUILD";
#elif defined(DOA4_RPO_RELEASE)
constexpr Mode kUnset = Mode::kOnline;
constexpr const char* kVariant = "release build (DOA4_RPO_RELEASE)";
constexpr std::string_view kVariantDefine = "DOA4_RPO_RELEASE";
#else
constexpr Mode kUnset = Mode::kOff;
constexpr const char* kVariant = "default build";
constexpr std::string_view kVariantDefine = "DOA4_RPO_DEFAULT_BUILD";
#endif

// Parse with a record of every variable name it asked for.
static Switch RunAsked(const Env& env, std::vector<std::string>* asked) {
  return Parse([&env, asked](const char* name) -> std::string {
    asked->push_back(name);
    const auto it = env.find(name);
    return it == env.end() ? std::string() : it->second;
  });
}

static bool AskedAnyRpo(const std::vector<std::string>& asked) {
  return std::any_of(asked.begin(), asked.end(), [](const std::string& n) { return n.rfind("DOA4_RPO_", 0) == 0; });
}

static bool Asked(const std::vector<std::string>& asked, const char* name) {
  return std::find(asked.begin(), asked.end(), name) != asked.end();
}

static Env Online(std::initializer_list<std::pair<const std::string, std::string>> more = {}) {
  Env e = {{"DOA4_RP", "online"}};
  for (const auto& kv : more) e[kv.first] = kv.second;
  return e;
}

// Task 12 (plan Step 1, rulings R77 and PR-12i): DOA4_RP=online and its settings.
static void OnlineChecks(const std::string& missing) {
  std::printf("variant: %s\n", kVariant);
  std::printf("kBuildId %.*s\n", static_cast<int>(doa4::rpo::kBuildId.size()), doa4::rpo::kBuildId.data());
  std::fflush(stdout);  // a crash below still shows which exe ran
  {  // release plan Task 1: rpo_config.h's build id and built-in server per build. The release build's id is
     // DOA4_RPO_BUILD_ID (CMake passes DOA4_NETPLAY_VERSION; the runner any string) and its host the droplet's DNS name
     // (the key is pinned below with the test build's); every other build has "m1-dev5", the default an empty host.
#ifdef DOA4_RPO_RELEASE
    CHECK(doa4::rpo::kBuildId == DOA4_RPO_BUILD_ID);
    CHECK(doa4::rpo::kServerHost == "doa4online.duckdns.org");
    CHECK(std::string_view(doa4::rpo::kReleaseMarker).size() > 32);
#else
    CHECK(doa4::rpo::kBuildId == "m1-dev5");
#endif
#if !defined(DOA4_RPO_TEST_BUILD) && !defined(DOA4_RPO_RELEASE)
    CHECK(doa4::rpo::kServerHost.empty());
#endif
  }
  {  // online with nothing else: the built-ins of rpo_config.h, DOA4_RPO_UDP_PORT's default 7240; needs neither
     // DOA4_RP_INDEX nor DOA4_RP_DIR. Ruling R283: the default build keeps kServerHost "" and kServerKey all zero (the
     // key pin there cannot tell "applied" from "left at the default"); the two-PC test build and the release build
     // have the droplet's DNS name (P6-R36) and key, so their pin can: the name is compared as a literal and the key
     // is hex-encoded and compared with the ledger's text (L22c), so a wrong byte in rpo_config.h is a FAIL.
    const Switch o = Run(Online());
    CHECK(o.mode == Mode::kOnline && o.problem.empty());
#if defined(DOA4_RPO_TEST_BUILD) || defined(DOA4_RPO_RELEASE)
    CHECK(o.rpo_host == "doa4online.duckdns.org" && o.rpo_port == 7400 && !o.rpo_server_given);
    CHECK(Hex(o.rpo_key) == "981820baf3521feb9f1711fbd8329836d2160248a704028d4cd58913b582fc81" && !o.rpo_key_given);
#else
    CHECK(o.rpo_host.empty() && o.rpo_port == 7400 && !o.rpo_server_given);
    CHECK(o.rpo_key == Key{} && !o.rpo_key_given);
#endif
    CHECK(o.rpo_udp_port == 7240 && !o.rpo_allow_private && !o.rpo_block_direct && o.ignored.empty());
    CHECK(o.index == 0 && o.name.empty() && o.dir.empty() && o.ping_ms == 10 && !o.diag && o.answers_file.empty());
  }
  {  // the proof's variables are ignored under online, bad values included, each named once in a fixed order
    const Env proof = Online({{"DOA4_RP_INDEX", "7"},   {"DOA4_RP_NAME", "bad name"}, {"DOA4_RP_DIR", missing},
                              {"DOA4_RP_PING", "0"},    {"DOA4_RP_POKE", "abc"},      {"DOA4_RP_STATS", "none"},
                              {"DOA4_RP_ANSWERS", missing}, {"DOA4_RP_DIAG", "yes"}});
    const Switch s = Run(proof);
    CHECK(s.mode == Mode::kOnline && s.problem.empty());
    CHECK(s.ignored == std::vector<std::string>({"DOA4_RP_INDEX", "DOA4_RP_NAME", "DOA4_RP_DIR", "DOA4_RP_PING",
                                                 "DOA4_RP_POKE", "DOA4_RP_STATS", "DOA4_RP_ANSWERS", "DOA4_RP_DIAG"}));
    CHECK(s.index == 0 && s.name.empty() && s.dir.empty() && s.ping_ms == 10 && !s.poke_frame && !s.stats_empty &&
          !s.diag && s.answers_file.empty());
    // good values change nothing either: DIAG=1 does not turn diagnostics on, PING=150 is not taken
    const Switch g = Run(Online({{"DOA4_RP_DIAG", "1"}, {"DOA4_RP_PING", "150"}}));
    CHECK(g.mode == Mode::kOnline && g.problem.empty() && !g.diag && g.ping_ms == 10);
    CHECK(g.ignored == std::vector<std::string>({"DOA4_RP_PING", "DOA4_RP_DIAG"}));
    // set but empty counts as unset (Parse's rule for every variable)
    CHECK(Run(Online({{"DOA4_RP_INDEX", ""}})).ignored.empty());
  }
  {  // DOA4_RP_HASH_SESSION keeps its meaning under online
    const Switch h = Run(Online({{"DOA4_RP_HASH_SESSION", "1"}}));
    CHECK(h.mode == Mode::kOnline && h.hash_session && h.problem.empty());
    CHECK(Refused(Run(Online({{"DOA4_RP_HASH_SESSION", "2"}})), "DOA4_RP_HASH_SESSION=2"));
  }
  {  // DOA4_RP=off: kOff in every build; exact words only
    const Switch off = Run({{"DOA4_RP", "off"}});
    CHECK(off.mode == Mode::kOff && off.problem.empty());
    CHECK(Refused(Run({{"DOA4_RP", "OFF"}}), "DOA4_RP=OFF"));
    CHECK(Refused(Run({{"DOA4_RP", "Online"}}), "DOA4_RP=Online"));
    CHECK(Refused(Run({{"DOA4_RP", "online "}}), "DOA4_RP=online "));
    CHECK(Refused(Run({{"DOA4_RP", "onl"}}), "DOA4_RP=onl"));
    // an unset DOA4_RP: this build's choice (D22)
    const Switch u = Run({});
    CHECK(u.mode == kUnset && u.problem.empty());
  }
  {  // the DOA4_RPO_* variables are read under online only (off, log, on: not asked, so a bad value is no problem)
    const Env bad = {{"DOA4_RPO_SERVER", "no port"}, {"DOA4_RPO_KEY", "x"}, {"DOA4_RPO_UDP_PORT", "1"},
                     {"DOA4_RPO_ALLOW_PRIVATE", "yes"}, {"DOA4_RPO_BLOCK_DIRECT", "yes"}};
    for (const char* mode : {"off", "log"}) {
      Env e = bad;
      e["DOA4_RP"] = mode;
      std::vector<std::string> asked;
      const Switch s = RunAsked(e, &asked);
      CHECK(s.problem.empty() && !AskedAnyRpo(asked) && RpoDefaults(s));
    }
    {
      Env e = bad;
      e["DOA4_RP"] = "on";
      std::vector<std::string> asked;
      const Switch s = RunAsked(e, &asked);  // `on` without its values: refused, but for its own variables only
      CHECK(!AskedAnyRpo(asked) && !Names(s, "DOA4_RPO_"));
    }
    {  // unset DOA4_RP: asked only in the test and release builds, where it is online (then the bad values refuse it)
      std::vector<std::string> asked;
      const Switch s = RunAsked(bad, &asked);
      CHECK(AskedAnyRpo(asked) == (kUnset == Mode::kOnline));
      CHECK(kUnset == Mode::kOnline ? Refused(s, "DOA4_RPO_SERVER=no port") : (s.mode == Mode::kOff && s.problem.empty()));
    }
    std::vector<std::string> asked;
    RunAsked(Online(), &asked);
    CHECK(Asked(asked, "DOA4_RPO_SERVER") && Asked(asked, "DOA4_RPO_KEY") && Asked(asked, "DOA4_RPO_UDP_PORT") &&
          Asked(asked, "DOA4_RPO_ALLOW_PRIVATE") && Asked(asked, "DOA4_RPO_BLOCK_DIRECT"));
  }
  // A valid DOA4_RPO_KEY (review C1: a server needs one): bytes 0x11 .. 0x30.
  std::string some_key;
  for (int i = 0; i < 32; ++i) {
    char b[3];
    std::snprintf(b, sizeof b, "%02x", 0x11 + i);
    some_key += b;
  }
  {  // review C1: a server with no key, or an all-zero key, is refused (the zero key is "no key"; Ed25519 accepts a
     // forged signature against it). Wrong versions: no check (the server applied with the zero key), the check
     // only for a missing key (64 zeros pass), the check also without a server (the built-in empty host).
    const std::string zeros(64, '0');
    const char* need = "DOA4_RPO_KEY is missing or all zero";
#if defined(DOA4_RPO_TEST_BUILD) || defined(DOA4_RPO_RELEASE)
    {  // R283: the test (and release) build's built-in key is real, so a server with no DOA4_RPO_KEY takes it
       // (rp_switch.h: "Unset: kServerKey"); no problem
      const Switch b = Run(Online({{"DOA4_RPO_SERVER", "127.0.0.1:7400"}}));
      CHECK(b.mode == Mode::kOnline && b.problem.empty() && b.rpo_server_given && b.rpo_host == "127.0.0.1" &&
            !b.rpo_key_given && Hex(b.rpo_key) == "981820baf3521feb9f1711fbd8329836d2160248a704028d4cd58913b582fc81");
    }
#else
    CHECK(Refused(Run(Online({{"DOA4_RPO_SERVER", "127.0.0.1:7400"}})), need));
#endif
    CHECK(Refused(Run(Online({{"DOA4_RPO_SERVER", "rpo.example.com:7400"}, {"DOA4_RPO_KEY", zeros}})), need));
    const Switch k = Run(Online({{"DOA4_RPO_SERVER", "127.0.0.1:7400"}, {"DOA4_RPO_KEY", some_key}}));
    CHECK(k.mode == Mode::kOnline && k.problem.empty() && k.rpo_server_given && k.rpo_key_given && k.rpo_key[0] == 0x11);
    const Switch z = Run(Online({{"DOA4_RPO_KEY", zeros}}));
#if defined(DOA4_RPO_TEST_BUILD) || defined(DOA4_RPO_RELEASE)
    CHECK(Refused(z, need));  // R283: the test and release builds' built-in host is a server: zero key refused (C1)
#else
    // no server (the default build's built-in host is empty): no problem
    CHECK(z.mode == Mode::kOnline && z.problem.empty() && z.rpo_host.empty() && z.rpo_key == Key{} && z.rpo_key_given);
#endif
    // a malformed key beside a server: the key's own problem only
    const Switch m = Run(Online({{"DOA4_RPO_SERVER", "127.0.0.1:7400"}, {"DOA4_RPO_KEY", "x"}}));
    CHECK(Refused(m, "DOA4_RPO_KEY=x is not 64 hex digits") && !Names(m, need));
  }
  {  // DOA4_RPO_SERVER: host:port; an IPv4 address or a name; port 1 to 65535 (each with a key: review C1)
    const auto server = [&some_key](const std::string& v) {
      return Run(Online({{"DOA4_RPO_SERVER", v}, {"DOA4_RPO_KEY", some_key}}));
    };
    const auto good = [&server](const std::string& v, const char* host, uint16_t port) {
      const Switch s = server(v);
      return s.mode == Mode::kOnline && s.problem.empty() && s.rpo_server_given && s.rpo_host == host &&
             s.rpo_port == port;
    };
    CHECK(good("127.0.0.1:7400", "127.0.0.1", 7400));
    CHECK(good("0.0.0.0:1", "0.0.0.0", 1));                          // port 1: the lowest accepted
    CHECK(good("255.255.255.255:65535", "255.255.255.255", 65535));  // 255 and 65535: the highest accepted
    CHECK(good("10.0.0.20:8000", "10.0.0.20", 8000));
    CHECK(good("localhost:7400", "localhost", 7400));
    CHECK(good("rpo.example.com:7400", "rpo.example.com", 7400));
    CHECK(good("my-server.EXAMPLE1:80", "my-server.EXAMPLE1", 80));
    CHECK(good("a:2", "a", 2));
    CHECK(good("1a.2.3.4:5", "1a.2.3.4", 5));  // not digits and dots only: a name
    const std::string label63(63, 'a');
    CHECK(good(label63 + ":9", label63.c_str(), 9));
    // 253 bytes: 3 labels of 63 + 1 of 61, joined by 3 dots
    const std::string name253 = label63 + "." + label63 + "." + label63 + "." + std::string(61, 'b');
    CHECK(name253.size() == 253 && good(name253 + ":9", name253.c_str(), 9));
    for (const std::string& v : {std::string("127.0.0.1"), std::string(":7400"), std::string("127.0.0.1:"),
                                 std::string("127.0.0.1:0"), std::string("127.0.0.1:65536"), std::string("127.0.0.1:07400"),
                                 std::string("127.0.0.1:74a0"), std::string("127.0.0.1:-1"), std::string("256.0.0.1:7400"),
                                 std::string("1.2.3:7400"), std::string("1.2.3.4.5:7400"), std::string("01.2.3.4:7400"),
                                 std::string("1..2.3:7400"), std::string("1.2.3.:7400"), std::string("-bad.example:7400"),
                                 std::string("bad-.example:7400"), std::string("a..b:7400"), std::string(".a:7400"),
                                 std::string("a.:7400"), std::string("a_b:7400"), std::string("a b:7400"),
                                 std::string("[::1]:7400"), std::string("1.2.3.4:7400:1"), std::string("http://x:7400"),
                                 std::string(64, 'a') + ":9", name253 + "c:9", std::string("caf") + char(0xE9) + ":9"}) {
      const Switch s = server(v);
      CHECK(Refused(s, ("DOA4_RPO_SERVER=" + doa4::rp::Printable(v) + " is not").c_str()));
    }
  }
  {  // DOA4_RPO_KEY: 64 hex digits, either case
    std::string lower;
    for (int i = 0; i < 32; ++i) {
      char b[3];
      std::snprintf(b, sizeof b, "%02x", (i * 37 + 5) & 0xFF);  // every byte differs from its neighbours
      lower += b;
    }
    const Switch k = Run(Online({{"DOA4_RPO_KEY", lower}}));
    bool bytes_ok = k.mode == Mode::kOnline && k.rpo_key_given && k.problem.empty();
    for (int i = 0; i < 32; ++i) bytes_ok = bytes_ok && k.rpo_key[i] == uint8_t((i * 37 + 5) & 0xFF);
    CHECK(bytes_ok);
    std::string upper = lower;
    for (char& c : upper) c = char(std::toupper(static_cast<unsigned char>(c)));
    const Switch ku = Run(Online({{"DOA4_RPO_KEY", upper}}));
    CHECK(ku.mode == Mode::kOnline && ku.rpo_key == k.rpo_key);
    for (const std::string& v : {lower.substr(1), lower + "0", lower.substr(0, 63) + "g", lower.substr(0, 63) + " ",
                                 "0x" + lower.substr(2), std::string()}) {
      if (v.empty()) continue;  // empty counts as unset
      CHECK(Refused(Run(Online({{"DOA4_RPO_KEY", v}})), "DOA4_RPO_KEY="));
    }
  }
  {  // DOA4_RPO_UDP_PORT: 1024 to 65535, default 7240
    const auto udp = [](const char* v) { return Run(Online({{"DOA4_RPO_UDP_PORT", v}})); };
    CHECK(udp("1024").mode == Mode::kOnline && udp("1024").rpo_udp_port == 1024);
    CHECK(udp("65535").rpo_udp_port == 65535 && udp("65535").problem.empty());
    CHECK(udp("7300").rpo_udp_port == 7300);
    for (const char* v : {"1023", "65536", "07240", "0", "72x0", "-1", "100000"}) {
      CHECK(Refused(udp(v), (std::string("DOA4_RPO_UDP_PORT=") + v + " is not 1024 to 65535").c_str()));
    }
  }
  {  // DOA4_RPO_ALLOW_PRIVATE, DOA4_RPO_BLOCK_DIRECT: unset or 1
    const Switch a = Run(Online({{"DOA4_RPO_ALLOW_PRIVATE", "1"}}));
    CHECK(a.mode == Mode::kOnline && a.rpo_allow_private && !a.rpo_block_direct);
    const Switch b = Run(Online({{"DOA4_RPO_BLOCK_DIRECT", "1"}}));
    CHECK(b.mode == Mode::kOnline && b.rpo_block_direct && !b.rpo_allow_private);
    for (const char* v : {"0", "yes", "1 ", "true"}) {
      CHECK(Refused(Run(Online({{"DOA4_RPO_ALLOW_PRIVATE", v}})), (std::string("DOA4_RPO_ALLOW_PRIVATE=") + v + " is not 1").c_str()));
      CHECK(Refused(Run(Online({{"DOA4_RPO_BLOCK_DIRECT", v}})), (std::string("DOA4_RPO_BLOCK_DIRECT=") + v + " is not 1").c_str()));
    }
  }
  {  // a refused online is the base build: kOff, every problem named, only a valid hash-session control kept
    const Switch r = Run(Online({{"DOA4_RPO_SERVER", "x"}, {"DOA4_RPO_UDP_PORT", "1"}, {"DOA4_RP_HASH_SESSION", "1"},
                                 {"DOA4_RP_INDEX", "1"}}));
    CHECK(r.mode == Mode::kOff && Names(r, "DOA4_RPO_SERVER=x") && Names(r, "DOA4_RPO_UDP_PORT=1") && r.hash_session);
    CHECK(RpoDefaults(r));
  }
}

// ---- Task 5 (rulings MW-13, P5-1): DOA4_RPO_SIM and DOA4_RPO_SIM_SEED, read by ParseOnline only when allow_sim ----
// These checks are the same in all three builds except ParsePassesAllowSimByBuild's expectation (#ifdef below).

// ParseOnline called directly, with a record of every variable name it asked for.
static Switch RunOnline(const Env& env, bool allow_sim, std::vector<std::string>* problems,
                        std::vector<std::string>* asked) {
  Switch s;
  doa4::rp::ParseOnline(
      [&env, asked](const char* name) -> std::string {
        asked->push_back(name);
        const auto it = env.find(name);
        return it == env.end() ? std::string() : it->second;
      },
      s, *problems, allow_sim);
  return s;
}

static void SimIgnoredWhenNotAllowed() {
  const Env env = {{"DOA4_RPO_SIM", "40,5,2"}, {"DOA4_RPO_SIM_SEED", "7"}};
  std::vector<std::string> problems, asked;
  const Switch s = RunOnline(env, false, &problems, &asked);
  CHECK(s.rpo_sim.empty() && s.rpo_sim_seed == 1 && problems.empty());
  CHECK(!Asked(asked, "DOA4_RPO_SIM") && !Asked(asked, "DOA4_RPO_SIM_SEED"));
  CHECK(!asked.empty() && Asked(asked, "DOA4_RPO_SERVER"));  // the recorder works: the other variables were asked
  const Env bad = {{"DOA4_RPO_SIM", "x"}, {"DOA4_RPO_SIM_SEED", "y"}};  // bad values: not read, so no problem
  std::vector<std::string> p2, a2;
  const Switch b = RunOnline(bad, false, &p2, &a2);
  CHECK(b.rpo_sim.empty() && b.rpo_sim_seed == 1 && p2.empty());
}

static std::string SimProblem(const std::string& v) {
  return "DOA4_RPO_SIM=" + v + " is not delay_ms,jitter_ms,loss_pct (delay and jitter 0-10000, loss 0-100)";
}
static std::string SeedProblem(const std::string& v) {
  return "DOA4_RPO_SIM_SEED=" + v + " is not a number (0-999999999)";
}

static void SimParsedWhenAllowed() {
  {
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({{"DOA4_RPO_SIM", "40,5,2"}, {"DOA4_RPO_SIM_SEED", "7"}}, true, &problems, &asked);
    CHECK(s.rpo_sim == "40,5,2" && s.rpo_sim_seed == 7 && problems.empty());
    CHECK(Asked(asked, "DOA4_RPO_SIM") && Asked(asked, "DOA4_RPO_SIM_SEED"));
  }
  {  // unset: the defaults, no problem
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({}, true, &problems, &asked);
    CHECK(s.rpo_sim.empty() && s.rpo_sim_seed == 1 && problems.empty());
  }
  // np_transport.cpp sim::Parse's shape: three unsigned decimal fields of 1-5 digits, delay and jitter <= 10000, loss <=
  // 100. Accepted values are copied verbatim.
  for (const char* v : {"10000,10000,100", "0,0,0", "00001,0,0", "40,5,2"}) {
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({{"DOA4_RPO_SIM", v}}, true, &problems, &asked);
    CHECK(s.rpo_sim == v && problems.empty());
  }
  // "000001,0,0": six digits of a value in range, refused by the digit rule alone (the round-1 survivor s_digits_6)
  for (const char* v : {"10001,0,0", "0,10001,0", "0,0,101", "100000,0,0", "1,2", "1,2,3,4", "1,,3", "1,2,3,", "a,1,1",
                        "-1,0,0", "000001,0,0"}) {
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({{"DOA4_RPO_SIM", v}}, true, &problems, &asked);
    CHECK(s.rpo_sim.empty() && problems.size() == 1 && problems[0] == SimProblem(v));
  }
  {  // a byte that is not printable is shown as \xHH
    std::vector<std::string> problems, asked;
    RunOnline({{"DOA4_RPO_SIM", std::string("1,2,\x01")}}, true, &problems, &asked);
    CHECK(problems.size() == 1 && problems[0] == SimProblem(doa4::rp::Printable(std::string("1,2,\x01"))));
  }
  // the seed: rp_switch.cpp's Number(), canonical decimal of at most 9 digits (F3: 0..999999999)
  static const std::pair<const char*, uint32_t> kSeeds[] = {{"0", 0}, {"999999999", 999999999u}, {"7", 7}};
  for (const auto& [v, n] : kSeeds) {
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({{"DOA4_RPO_SIM_SEED", v}}, true, &problems, &asked);
    CHECK(s.rpo_sim_seed == n && problems.empty());
  }
  for (const char* v : {"4294967295", "1000000000", "007", "x"}) {
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({{"DOA4_RPO_SIM_SEED", v}}, true, &problems, &asked);
    CHECK(s.rpo_sim_seed == 1 && problems.size() == 1 && problems[0] == SeedProblem(v));
  }
}

// ---- Task 8b, Part 1 (D3): DOA4_RPO_SIM_DROP_END_ACKS, read as the two above ----
static void DropEndAcksIgnoredWhenNotAllowed() {
  for (const char* v : {"1", "x"}) {  // a bad value is not read either: no problem
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({{"DOA4_RPO_SIM_DROP_END_ACKS", v}}, false, &problems, &asked);
    CHECK(!s.rpo_sim_drop_end_acks && problems.empty());
    CHECK(!Asked(asked, "DOA4_RPO_SIM_DROP_END_ACKS") && Asked(asked, "DOA4_RPO_SERVER"));
  }
}

static void DropEndAcksParsedWhenAllowed() {
  {
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({{"DOA4_RPO_SIM_DROP_END_ACKS", "1"}}, true, &problems, &asked);
    CHECK(s.rpo_sim_drop_end_acks);
    CHECK(problems.empty() && s.rpo_sim.empty() && s.rpo_sim_seed == 1);  // and it is on alone
    CHECK(Asked(asked, "DOA4_RPO_SIM_DROP_END_ACKS"));
  }
  for (const Env& env : {Env{}, Env{{"DOA4_RPO_SIM_DROP_END_ACKS", ""}}}) {  // empty is unset
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline(env, true, &problems, &asked);
    CHECK(!s.rpo_sim_drop_end_acks && problems.empty());
  }
  for (const char* v : {"0", "2", "01", "11", "1 ", " 1", "-1", "true", "1,0,0"}) {
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({{"DOA4_RPO_SIM_DROP_END_ACKS", v}}, true, &problems, &asked);
    CHECK(!s.rpo_sim_drop_end_acks);
    CHECK(problems.size() == 1 && problems[0] == "DOA4_RPO_SIM_DROP_END_ACKS=" + std::string(v) + " is not 1");
  }
  {  // a byte that is not printable is shown as a hex escape
    const std::string v = std::string("1") + char(2);
    std::vector<std::string> problems, asked;
    RunOnline({{"DOA4_RPO_SIM_DROP_END_ACKS", v}}, true, &problems, &asked);
    CHECK(problems.size() == 1 &&
          problems[0] == "DOA4_RPO_SIM_DROP_END_ACKS=" + doa4::rp::Printable(v) + " is not 1");
  }
}

// Through Parse, by build; and a switch refused for another reason keeps nothing of it.
static void ParseDropEndAcksByBuild() {
  std::vector<std::string> asked;
  const Switch s = RunAsked(Online({{"DOA4_RPO_SIM_DROP_END_ACKS", "1"}}), &asked);
  const Switch bad = Run(Online({{"DOA4_RPO_SIM_DROP_END_ACKS", "0"}}));
  CHECK(s.mode == Mode::kOnline && s.problem.empty());
#ifdef DOA4_RPO_RELEASE
  CHECK(!s.rpo_sim_drop_end_acks && !Asked(asked, "DOA4_RPO_SIM_DROP_END_ACKS"));
  CHECK(bad.mode == Mode::kOnline && bad.problem.empty());
#else
  CHECK(s.rpo_sim_drop_end_acks && Asked(asked, "DOA4_RPO_SIM_DROP_END_ACKS"));
  CHECK(Refused(bad, "DOA4_RPO_SIM_DROP_END_ACKS"));
#endif
  CHECK(Refused(Run(Online({{"DOA4_RPO_SIM_DROP_END_ACKS", "1"}, {"DOA4_RPO_UDP_PORT", "x"}})), "DOA4_RPO_UDP_PORT"));
}

// ---- DOA4_RPO_SIM_REFUSE_LOADS=every,tries, read as the three above ----
static void RefuseLoadsIgnoredWhenNotAllowed() {
  for (const char* v : {"4,3", "x"}) {
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({{"DOA4_RPO_SIM_REFUSE_LOADS", v}}, false, &problems, &asked);
    CHECK(s.rpo_sim_refuse_every == 0 && s.rpo_sim_refuse_tries == 0 && problems.empty());
    CHECK(!Asked(asked, "DOA4_RPO_SIM_REFUSE_LOADS") && Asked(asked, "DOA4_RPO_SERVER"));
  }
}

static void RefuseLoadsParsedWhenAllowed() {
  struct Good { const char* v; uint32_t every, tries; };
  for (const Good& g : {Good{"4,3", 4, 3}, Good{"1,0", 1, 0}, Good{"999,999", 999, 999}}) {
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({{"DOA4_RPO_SIM_REFUSE_LOADS", g.v}}, true, &problems, &asked);
    CHECK(s.rpo_sim_refuse_every == g.every && s.rpo_sim_refuse_tries == g.tries && problems.empty());
  }
  for (const Env& env : {Env{}, Env{{"DOA4_RPO_SIM_REFUSE_LOADS", ""}}}) {  // empty is unset
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline(env, true, &problems, &asked);
    CHECK(s.rpo_sim_refuse_every == 0 && s.rpo_sim_refuse_tries == 0 && problems.empty());
  }
  for (const char* v : {"0,1", "1000,1", "1,1000", "4", "4,", ",3", "4,3,2", "04,3", "4, 3", "-1,2", "x"}) {
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({{"DOA4_RPO_SIM_REFUSE_LOADS", v}}, true, &problems, &asked);
    CHECK(s.rpo_sim_refuse_every == 0 && s.rpo_sim_refuse_tries == 0);
    CHECK(problems.size() == 1 && problems[0] == "DOA4_RPO_SIM_REFUSE_LOADS=" + std::string(v) +
                                                     " is not every,tries (1-999,0-999)");
  }
}

static void ParseRefuseLoadsByBuild() {
  std::vector<std::string> asked;
  const Switch s = RunAsked(Online({{"DOA4_RPO_SIM_REFUSE_LOADS", "4,3"}}), &asked);
  const Switch bad = Run(Online({{"DOA4_RPO_SIM_REFUSE_LOADS", "x"}}));
  CHECK(s.mode == Mode::kOnline && s.problem.empty());
#ifdef DOA4_RPO_RELEASE
  CHECK(s.rpo_sim_refuse_every == 0 && !Asked(asked, "DOA4_RPO_SIM_REFUSE_LOADS"));
  CHECK(bad.mode == Mode::kOnline && bad.problem.empty());
#else
  CHECK(s.rpo_sim_refuse_every == 4 && s.rpo_sim_refuse_tries == 3 && Asked(asked, "DOA4_RPO_SIM_REFUSE_LOADS"));
  CHECK(Refused(bad, "DOA4_RPO_SIM_REFUSE_LOADS"));
#endif
}

// ---- DOA4_RPO_SIM_DESYNC=tick, read as the four above ----
static void SimDesync() {
  for (const char* v : {"300", "x"}) {
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({{"DOA4_RPO_SIM_DESYNC", v}}, false, &problems, &asked);
    CHECK(s.rpo_sim_desync == 0 && problems.empty() && !Asked(asked, "DOA4_RPO_SIM_DESYNC"));
  }
  for (const auto& [v, want] : {std::pair<const char*, uint32_t>{"300", 300}, {"1", 1}, {"999999999", 999999999}, {"", 0}}) {
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({{"DOA4_RPO_SIM_DESYNC", v}}, true, &problems, &asked);
    CHECK(s.rpo_sim_desync == want && problems.empty() && Asked(asked, "DOA4_RPO_SIM_DESYNC"));
  }
  for (const char* v : {"0", "x", "-1", "1000000000", "03"}) {
    std::vector<std::string> problems, asked;
    const Switch s = RunOnline({{"DOA4_RPO_SIM_DESYNC", v}}, true, &problems, &asked);
    CHECK(s.rpo_sim_desync == 0);
    CHECK(problems.size() == 1 &&
          problems[0] == "DOA4_RPO_SIM_DESYNC=" + std::string(v) + " is not a tick (1-999999999)");
  }
  std::vector<std::string> asked;
  const Switch s = RunAsked(Online({{"DOA4_RPO_SIM_DESYNC", "300"}}), &asked);
  CHECK(s.mode == Mode::kOnline && s.problem.empty());
#ifdef DOA4_RPO_RELEASE
  CHECK(s.rpo_sim_desync == 0 && !Asked(asked, "DOA4_RPO_SIM_DESYNC"));
#else
  CHECK(s.rpo_sim_desync == 300);
#endif
}

// Through Parse: the production call passes allow_sim false in the release build only.
static void ParsePassesAllowSimByBuild() {
  std::vector<std::string> asked;
  const Switch s = RunAsked(Online({{"DOA4_RPO_SIM", "40,5,2"}, {"DOA4_RPO_SIM_SEED", "7"}}), &asked);
  CHECK(s.mode == Mode::kOnline && s.problem.empty());
#ifdef DOA4_RPO_RELEASE
  CHECK(s.rpo_sim.empty() && s.rpo_sim_seed == 1 && !Asked(asked, "DOA4_RPO_SIM") &&
        !Asked(asked, "DOA4_RPO_SIM_SEED"));
#else
  CHECK(s.rpo_sim == "40,5,2" && s.rpo_sim_seed == 7 && Asked(asked, "DOA4_RPO_SIM"));
#endif
}

int main(int argc, char** argv) {
  // the runner passes the define this exe was meant to get: a compile line that lost it builds another variant
  CHECK(argc == 2 && std::string_view(argv[1]) == kVariantDefine);
  SimIgnoredWhenNotAllowed();
  SimParsedWhenAllowed();
  ParsePassesAllowSimByBuild();
  SimDesync();
  DropEndAcksIgnoredWhenNotAllowed();
  DropEndAcksParsedWhenAllowed();
  ParseDropEndAcksByBuild();
  RefuseLoadsIgnoredWhenNotAllowed();
  RefuseLoadsParsedWhenAllowed();
  ParseRefuseLoadsByBuild();
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path root = fs::temp_directory_path(ec) / ("doa4_rp_switch_test_" + std::to_string(RP_GETPID()));
  fs::create_directories(root / "meet", ec);
  const std::string meet = (root / "meet").string();
  const std::string missing = (root / "not_there").string();
  const std::string file = (root / "a_file.txt").string();
  { std::ofstream(file) << "x"; }
  CHECK(fs::is_directory(meet) && !fs::exists(missing) && fs::is_regular_file(file));  // the fixture itself

  // A valid `on` copy; each case below changes one value of it.
  const Env on = {{"DOA4_RP", "on"}, {"DOA4_RP_INDEX", "1"}, {"DOA4_RP_NAME", "PLAYER1"}, {"DOA4_RP_DIR", meet}};
  auto with = [&on](const char* key, const std::string& value) {
    Env e = on;
    e[key] = value;
    return e;
  };
  auto without = [&on](const char* key) {
    Env e = on;
    e.erase(key);
    return e;
  };

  {  // unset: the base build; log: the log only
    const Switch off = Run({});
    CHECK(off.mode == kUnset && off.problem.empty() && !off.hash_session);  // Task 12: kOff; test/release: online
    const Switch log = Run({{"DOA4_RP", "log"}});
    CHECK(log.mode == Mode::kLog && log.problem.empty());
  }
  {  // on, valid: every value as given, the defaults where unset
    const Switch s = Run(on);
    CHECK(s.mode == Mode::kOn);
    CHECK(s.problem.empty());
    CHECK(s.index == 1);
    CHECK(s.name == "PLAYER1");
    CHECK(s.dir == meet);
    CHECK(s.ping_ms == 10);
    CHECK(!s.poke_frame.has_value());  // "none" is an empty optional
    CHECK(!s.stats_empty);
    CHECK(!s.hash_session);
    const Switch two = Run(with("DOA4_RP_INDEX", "2"));
    CHECK(two.mode == Mode::kOn && two.index == 2);
  }
  {  // the name: A-Z and 0-9 only, 1 to 15 characters
    CHECK(Refused(Run(with("DOA4_RP_NAME", "player1")), "DOA4_RP_NAME"));
    CHECK(Refused(Run(with("DOA4_RP_NAME", "PLAYER 1")), "DOA4_RP_NAME"));
    CHECK(Refused(Run(with("DOA4_RP_NAME", "ABCDEFGHIJKLMNOP")), "DOA4_RP_NAME"));  // 16
    CHECK(Refused(Run(with("DOA4_RP_NAME", "")), "DOA4_RP_NAME"));
    CHECK(Refused(Run(without("DOA4_RP_NAME")), "DOA4_RP_NAME"));
    CHECK(Refused(Run(with("DOA4_RP_NAME", "PLAYER-1")), "DOA4_RP_NAME"));
    CHECK(Refused(Run(with("DOA4_RP_NAME", "PLAYER@")), "DOA4_RP_NAME"));  // '@' sits just below 'A'
    CHECK(Refused(Run(with("DOA4_RP_NAME", "PLAYER[")), "DOA4_RP_NAME"));  // '[' just above 'Z'
    CHECK(Refused(Run(with("DOA4_RP_NAME", "PLAYER/")), "DOA4_RP_NAME"));  // '/' just below '0'
    CHECK(Refused(Run(with("DOA4_RP_NAME", "PLAYER:")), "DOA4_RP_NAME"));  // ':' just above '9'
    CHECK(Refused(Run(with("DOA4_RP_NAME", "CAF" + std::string(1, char(0xC9)))), "DOA4_RP_NAME=CAF\\xC9 is not"));
    const Switch fifteen = Run(with("DOA4_RP_NAME", "ABCDEFGHIJKLMNO"));
    CHECK(fifteen.mode == Mode::kOn && fifteen.name == "ABCDEFGHIJKLMNO");
    const Switch one = Run(with("DOA4_RP_NAME", "Z"));
    CHECK(one.mode == Mode::kOn && one.name == "Z");
    const Switch digits = Run(with("DOA4_RP_NAME", "AZ09"));
    CHECK(digits.mode == Mode::kOn && digits.name == "AZ09");
  }
  {  // the index: 1 or 2
    CHECK(Refused(Run(with("DOA4_RP_INDEX", "0")), "DOA4_RP_INDEX"));
    CHECK(Refused(Run(with("DOA4_RP_INDEX", "3")), "DOA4_RP_INDEX"));
    CHECK(Refused(Run(with("DOA4_RP_INDEX", "01")), "DOA4_RP_INDEX"));
    CHECK(Refused(Run(without("DOA4_RP_INDEX")), "DOA4_RP_INDEX"));
  }
  {  // the folder: exists, is a folder (not a file), takes a file
    CHECK(Refused(Run(with("DOA4_RP_DIR", missing)), "DOA4_RP_DIR"));
    CHECK(Refused(Run(with("DOA4_RP_DIR", file)), "DOA4_RP_DIR"));
    CHECK(Refused(Run(without("DOA4_RP_DIR")), "DOA4_RP_DIR"));
    // a value that cannot be turned into a path (bytes that are not UTF-8) is a refusal, never an exception (M1); the
    // problem text shows such bytes as \xHH, so the line that prints it is plain ASCII
    for (const std::string& tail : {std::string(1, char(0xE9)), std::string(1, char(0x80)), std::string(1, char(0xC3))}) {
      Switch s;
      const bool threw = Threw(with("DOA4_RP_DIR", meet + "/caf" + tail), &s);
      CHECK(!threw);
      CHECK(!threw && Refused(s, "DOA4_RP_DIR") && Names(s, "is not a path"));
      CHECK(!threw && s.problem.find(tail) == std::string::npos);
    }
    {
      Switch s;
      const bool threw = Threw(with("DOA4_RP_DIR", meet + "/caf" + std::string(1, char(0xE9))), &s);
      CHECK(!threw && Names(s, "/caf\\xE9 is not a path"));
    }
    // the write probe leaves nothing behind
    size_t left = 0;
    for (auto it = fs::directory_iterator(meet, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) ++left;
    CHECK(left == 0);
  }
  {  // the ping: 1 to 999, default 10
    CHECK(Refused(Run(with("DOA4_RP_PING", "0")), "DOA4_RP_PING"));
    CHECK(Refused(Run(with("DOA4_RP_PING", "1000")), "DOA4_RP_PING"));
    CHECK(Refused(Run(with("DOA4_RP_PING", "5x")), "DOA4_RP_PING"));
    const Switch p150 = Run(with("DOA4_RP_PING", "150"));
    CHECK(p150.mode == Mode::kOn && p150.ping_ms == 150);
    const Switch p1 = Run(with("DOA4_RP_PING", "1"));
    CHECK(p1.mode == Mode::kOn && p1.ping_ms == 1);
    const Switch p999 = Run(with("DOA4_RP_PING", "999"));
    CHECK(p999.mode == Mode::kOn && p999.ping_ms == 999);
    // canonical decimal only (fix round 1, M5): no leading zero, like DOA4_RP_INDEX=01
    CHECK(Refused(Run(with("DOA4_RP_PING", "010")), "DOA4_RP_PING"));
    CHECK(Refused(Run(with("DOA4_RP_PING", "000000999")), "DOA4_RP_PING"));
    CHECK(Refused(Run(with("DOA4_RP_PING", "01")), "DOA4_RP_PING"));
  }
  {  // the poke: a frame number, default none
    const Switch p = Run(with("DOA4_RP_POKE", "600"));
    CHECK(p.mode == Mode::kOn && p.poke_frame.has_value() && *p.poke_frame == 600u);
    CHECK(Refused(Run(with("DOA4_RP_POKE", "abc")), "DOA4_RP_POKE"));
    CHECK(Refused(Run(with("DOA4_RP_POKE", "-5")), "DOA4_RP_POKE"));
    CHECK(Refused(Run(with("DOA4_RP_POKE", "12x")), "DOA4_RP_POKE"));
    // the single digit 0 is frame 0; any other leading zero is refused (M5)
    const Switch p0 = Run(with("DOA4_RP_POKE", "0"));
    CHECK(p0.mode == Mode::kOn && p0.poke_frame.has_value() && *p0.poke_frame == 0u);
    CHECK(Refused(Run(with("DOA4_RP_POKE", "00")), "DOA4_RP_POKE"));
    CHECK(Refused(Run(with("DOA4_RP_POKE", "0600")), "DOA4_RP_POKE"));
    const Switch p9 = Run(with("DOA4_RP_POKE", "999999999"));  // nine digits: the largest accepted
    CHECK(p9.mode == Mode::kOn && p9.poke_frame.has_value() && *p9.poke_frame == 999999999u);
    CHECK(Refused(Run(with("DOA4_RP_POKE", "1000000000")), "DOA4_RP_POKE"));  // ten digits
  }
  {  // the stats: keep (default) or empty
    const Switch keep = Run(with("DOA4_RP_STATS", "keep"));
    CHECK(keep.mode == Mode::kOn && !keep.stats_empty);
    const Switch empty = Run(with("DOA4_RP_STATS", "empty"));
    CHECK(empty.mode == Mode::kOn && empty.stats_empty);
    CHECK(Refused(Run(with("DOA4_RP_STATS", "Empty")), "DOA4_RP_STATS"));
    CHECK(Refused(Run(with("DOA4_RP_STATS", "none")), "DOA4_RP_STATS"));
  }
  {  // DOA4_RP itself: anything but log and on is refused
    CHECK(Refused(Run({{"DOA4_RP", "yes"}}), "DOA4_RP"));
    CHECK(Refused(Run(with("DOA4_RP", "ON")), "DOA4_RP"));
    // exact words only (M5): no other case, no surrounding space
    CHECK(Refused(Run({{"DOA4_RP", "LOG"}}), "DOA4_RP=LOG"));
    CHECK(Refused(Run({{"DOA4_RP", " log"}}), "DOA4_RP= log"));
    CHECK(Refused(Run({{"DOA4_RP", "log "}}), "DOA4_RP=log "));
    CHECK(Refused(Run(with("DOA4_RP", "on ")), "DOA4_RP=on "));
    // `on` without the required values: refused, naming each one missing
    const Switch bare = Run({{"DOA4_RP", "on"}});
    CHECK(Refused(bare, "DOA4_RP_INDEX") && Names(bare, "DOA4_RP_NAME") && Names(bare, "DOA4_RP_DIR"));
  }
  {  // log or unset: the `on` values are not read, so bad ones are no problem
    const Env bad = {{"DOA4_RP_INDEX", "7"}, {"DOA4_RP_NAME", "bad name"}, {"DOA4_RP_DIR", missing},
                     {"DOA4_RP_PING", "0"},  {"DOA4_RP_POKE", "abc"},      {"DOA4_RP_STATS", "none"}};
    Env log = bad;
    log["DOA4_RP"] = "log";
    const Switch l = Run(log);
    CHECK(l.mode == Mode::kLog && l.problem.empty() && l.index == 0 && l.name.empty() && l.dir.empty());
    const Switch u = Run(bad);
    CHECK(u.mode == kUnset && u.problem.empty());
  }
  {  // the hash-session control: read whatever DOA4_RP is
    const Switch h = Run({{"DOA4_RP_HASH_SESSION", "1"}});
    CHECK(h.mode == kUnset && h.hash_session && h.problem.empty());
    const Switch hl = Run({{"DOA4_RP", "log"}, {"DOA4_RP_HASH_SESSION", "1"}});
    CHECK(hl.mode == Mode::kLog && hl.hash_session && hl.problem.empty());
    const Switch ho = Run(with("DOA4_RP_HASH_SESSION", "1"));
    CHECK(ho.mode == Mode::kOn && ho.hash_session && ho.problem.empty());
    const Switch he = Run({{"DOA4_RP_HASH_SESSION", ""}});
    CHECK(he.mode == kUnset && !he.hash_session && he.problem.empty());
    CHECK(Refused(Run({{"DOA4_RP_HASH_SESSION", "2"}}), "DOA4_RP_HASH_SESSION"));
    CHECK(Refused(Run({{"DOA4_RP", "log"}, {"DOA4_RP_HASH_SESSION", "yes"}}), "DOA4_RP_HASH_SESSION"));
    CHECK(Refused(Run(with("DOA4_RP_HASH_SESSION", "true")), "DOA4_RP_HASH_SESSION"));
    // a refused DOA4_RP runs as if it were unset, and the control is read whatever DOA4_RP is: it stays on
    const Switch ro = Run({{"DOA4_RP", "on"}, {"DOA4_RP_HASH_SESSION", "1"}});
    CHECK(ro.mode == Mode::kOff && Names(ro, "DOA4_RP_INDEX") && ro.hash_session);
    const Switch ry = Run({{"DOA4_RP", "yes"}, {"DOA4_RP_HASH_SESSION", "1"}});
    CHECK(ry.mode == Mode::kOff && Names(ry, "DOA4_RP=yes") && ry.hash_session);
  }

  {  // DOA4_RP_DIAG (R32): unset or 1, read with log and on; any other non-empty value refuses the switch
    const Switch dl = Run({{"DOA4_RP", "log"}, {"DOA4_RP_DIAG", "1"}});
    CHECK(dl.mode == Mode::kLog && dl.diag && dl.problem.empty());
    const Switch don = Run(with("DOA4_RP_DIAG", "1"));
    CHECK(don.mode == Mode::kOn && don.diag && don.problem.empty());
    CHECK(!Run({{"DOA4_RP", "log"}}).diag);
    CHECK(!Run(on).diag);
    CHECK(Refused(Run({{"DOA4_RP", "log"}, {"DOA4_RP_DIAG", "yes"}}), "DOA4_RP_DIAG=yes"));
    CHECK(Refused(Run(with("DOA4_RP_DIAG", "0")), "DOA4_RP_DIAG=0"));
    CHECK(Refused(Run(with("DOA4_RP_DIAG", "1 ")), "DOA4_RP_DIAG=1 "));
    // unset DOA4_RP: not read, so neither a bad value nor 1 does anything
    const Switch du = Run({{"DOA4_RP_DIAG", "x"}});
    CHECK(du.mode == kUnset && du.problem.empty() && !du.diag);
    CHECK(!Run({{"DOA4_RP_DIAG", "1"}}).diag);
    // a refused switch carries no diag
    const Switch dr = Run({{"DOA4_RP", "on"}, {"DOA4_RP_DIAG", "1"}});
    CHECK(dr.mode == Mode::kOff && !dr.diag);
  }
  {  // DOA4_RP_ANSWERS (R32): a file, read with on only; unreadable or unparsable refuses the switch naming file and line
    const std::string good = (root / "answers_good.txt").string();
    const std::string bad = (root / "answers_bad.txt").string();
    // Task 7 round 3b: NetDll_XNetQosRelease in place of NetDll_XNetQosListen, which the built-in qos_listen now covers
    { std::ofstream(good, std::ios::binary) << "# answers\r\nskip signin\r\n  net NetDll_XNetQosRelease 0x0\r\n"; }
    { std::ofstream(bad, std::ios::binary) << "skip signin\n\nskip nosuch\n"; }
    const Switch a = Run(with("DOA4_RP_ANSWERS", good));
    CHECK(a.mode == Mode::kOn && a.problem.empty() && a.answers_file == good);
    CHECK(a.answers.Skipped("signin") && a.answers.net.count("NetDll_XNetQosRelease") == 1);
    CHECK(a.answers.Counts() == std::make_pair(size_t(1), size_t(1)));
    CHECK(Run(on).answers_file.empty() && Run(on).answers.Counts() == std::make_pair(size_t(0), size_t(0)));
    const Switch b = Run(with("DOA4_RP_ANSWERS", bad));
    CHECK(Refused(b, "DOA4_RP_ANSWERS=") && Names(b, "answers_bad.txt") && Names(b, "line 3"));
    CHECK(b.answers_file.empty() && b.answers.Counts() == std::make_pair(size_t(0), size_t(0)));
    const Switch m = Run(with("DOA4_RP_ANSWERS", missing));
    CHECK(Refused(m, "DOA4_RP_ANSWERS=") && Names(m, "cannot be read"));
    const Switch d = Run(with("DOA4_RP_ANSWERS", meet));  // a folder is not a file
    CHECK(Refused(d, "DOA4_RP_ANSWERS=") && Names(d, "cannot be read"));
    // log: not read, so a bad file is no problem and nothing is taken
    const Switch l = Run({{"DOA4_RP", "log"}, {"DOA4_RP_ANSWERS", bad}});
    CHECK(l.mode == Mode::kLog && l.problem.empty() && l.answers_file.empty());
    fs::remove(good, ec);
    fs::remove(bad, ec);
  }

  OnlineChecks(missing);

  fs::remove(file, ec);
  fs::remove(root / "meet", ec);
  fs::remove(root, ec);
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
