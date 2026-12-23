// Host test for the updater's platform rule (native Linux bring-in, Task 7): a non-Windows build never downloads or
// installs a release (the release's files are Windows programs), whatever it reports itself as; it may still list
// releases (CheckOnly). Portable: standard C++ and src/doa4_updater.h only, so the same file runs on Windows
// (run_updater_refusal_test.bat) and on Linux (the Linux job). The rule's value comes in through Env::may_install and
// CleanUpAtStart's second argument; each refusal is checked by what it leaves (nothing asked, the folder unchanged, no
// offer, no latch), and a control with may_install = true installs through the same fake, so the test tells the two
// rules apart. No network: the HTTP source is a fake; GameEnv() is called only to read its may_install and launcher.
// Issue #27: a game started by RecompLauncher (Env::launcher, from RECOMPLAUNCHER=1) refuses every check before anything
// else, answering doa4::launcher::kUpdatesText; checks 10L-15. Check 15 sets RECOMPLAUNCHER and puts it back.
// Files go under <temp>/doa4_updater_refusal_<time stamp>/ and only that folder is removed at the end.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#else
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "../../src/doa4_durable.h"
#include "../../src/doa4_launcher.h"
#include "../../src/doa4_sha256.h"
#include "../../src/doa4_updater.h"

namespace fs = std::filesystem;
namespace up = doa4::updater;
namespace la = doa4::launcher;

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                               \
    }                                                             \
  } while (0)
#define CHECK_EQ(a, b)                                                                                    \
  do {                                                                                                    \
    ++g_checks;                                                                                           \
    const std::string va_ = (a), vb_ = (b);                                                               \
    if (va_ != vb_) {                                                                                     \
      std::printf("FAIL %s:%d: %s\n   got:  [%s]\n   want: [%s]\n", __FILE__, __LINE__, #a, va_.c_str(), \
                  vb_.c_str());                                                                           \
      ++g_failures;                                                                                       \
    }                                                                                                     \
  } while (0)

static const char* FoundName(up::Found f) {
  return f == up::Found::kNewer ? "newer" : f == up::Found::kUpToDate ? "up to date" : "failed";
}
#define CHECK_FOUND(r, want) CHECK_EQ(FoundName((r).found), FoundName(want))

// ---- files ----
static fs::path g_root;
static int g_dir_n = 0;
static fs::path NewDir(const std::string& tag) {
  const fs::path d = g_root / (tag + "_" + std::to_string(++g_dir_n));
  std::error_code ec;
  fs::create_directories(d, ec);
  return d;
}
static void Write(const fs::path& p, const std::string& bytes) {
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f.write(bytes.data(), std::streamsize(bytes.size()));
}
static bool Read(const fs::path& p, std::string* out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  out->assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return true;
}
static bool Exists(const fs::path& p) {
  std::error_code ec;
  return fs::exists(p, ec);
}
static bool Holds(const fs::path& p, const std::string& want) {
  std::string got;
  return Read(p, &got) && got == want;
}
// Every file and folder under `dir` (relative generic path -> bytes, "<dir>" for a folder, "<unreadable>" when a file
// cannot be read). Never throws.
static std::map<std::string, std::string> Snapshot(const fs::path& dir) {
  std::map<std::string, std::string> m;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code e2;
    const std::string rel = fs::relative(it->path(), dir, e2).generic_string();
    if (it->is_directory(e2)) {
      m[rel] = "<dir>";
    } else {
      std::string bytes;
      m[rel] = Read(it->path(), &bytes) ? bytes : std::string("<unreadable>");
    }
  }
  if (ec) m["<iteration error>"] = ec.message();
  return m;
}
static std::string Describe(const std::map<std::string, std::string>& m) {
  std::string s;
  for (const auto& kv : m) s += kv.first + "(" + std::to_string(kv.second.size()) + ") ";
  return s;
}

// ---- the fixture: a release whose three game files hold "abc" ----
static const char* const kShaAbc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";  // FIPS 180-2
static const std::string kOld[3] = {"old exe bytes", "old runtime bytes", "old tracy bytes"};
static constexpr const char* kTestFiles[3] = {"dead_or_alive_4.exe", "rexapp.dll", "TracyClient.dll"};
static std::string Asset(const std::string& name, const std::string& tag) {
  return "{\"name\":\"" + name + "\",\"browser_download_url\":\"https://github.com/o/r/releases/download/" + tag + "/" +
         name + "\"}";
}
static std::string Release(const std::string& tag, const std::vector<std::string>& names) {
  std::string a;
  for (size_t i = 0; i < names.size(); ++i) a += (i ? "," : "") + Asset(names[i], tag);
  return "{\"tag_name\":\"" + tag + "\",\"draft\":false,\"prerelease\":true,\"assets\":[" + a + "]}";
}
static const std::vector<std::string> kAll = {"dead_or_alive_4.exe", "rexapp.dll", "TracyClient.dll",
                                              "SHA256SUMS.txt"};

struct FakeHttp {
  std::map<std::string, std::string> bodies;
  std::vector<std::string> asked;
  bool Get(const std::string& url, bool, const up::Sink& sink, std::string* error) {
    asked.push_back(url);
    const auto it = bodies.find(url);
    if (it == bodies.end()) {
      *error = "HTTP 404";
      return false;
    }
    const std::string& b = it->second;
    for (size_t at = 0; at < b.size(); at += 4096) {
      if (!sink(b.data() + at, std::min<size_t>(4096, b.size() - at))) {
        *error = "stopped by the sink";
        return false;
      }
    }
    return true;
  }
};
static const std::string kApi = "https://api.github.com/repos/o/r/releases?per_page=30";
static const std::string kTag = "netplay-v1.0.6";
static std::string Url(const std::string& name) { return "https://github.com/o/r/releases/download/" + kTag + "/" + name; }
static void Serve(FakeHttp& h) {
  h.bodies[kApi] = "[" + Release(kTag, kAll) + "]";
  std::string sums;
  for (int i = 0; i < 3; ++i) {
    h.bodies[Url(kTestFiles[i])] = "abc";
    sums += std::string(kShaAbc) + "  " + kTestFiles[i] + "\n";
  }
  h.bodies[Url("SHA256SUMS.txt")] = sums;
}
static up::Env MakeEnv(FakeHttp& h, const fs::path& dir, const std::string& current) {
  up::Env e;
  e.get = [&h](const std::string& u, bool api, const up::Sink& s, std::string* err) { return h.Get(u, api, s, err); };
  e.dir = dir;
  e.repo = "o/r";
  e.channel = "netplay";
  e.current = current;
  e.platform = up::Platform::kWindows;  // existing refusal/control fixtures serve Windows assets
  return e;
}
static fs::path GameDir(const std::string& tag) {  // the three old files and a toml
  const fs::path d = NewDir(tag);
  for (int i = 0; i < 3; ++i) Write(d / kTestFiles[i], kOld[i]);
  Write(d / "dead_or_alive_4.toml", "t");
  return d;
}
static fs::path WithSuffix(const fs::path& d, int i, const char* suffix) { return d / (std::string(kTestFiles[i]) + suffix); }
// A check that must change nothing: the folder (no update_new left either) and the latch.
static void ExpectUnchanged(const char* what, const fs::path& d, const std::map<std::string, std::string>& d0) {
  const auto d1 = Snapshot(d);
  ++g_checks;
  if (d1 != d0 || up::RestartPending()) {
    std::printf("FAIL %s: changed (restart pending %d)\n  before: %s\n  after:  %s\n", what, int(up::RestartPending()),
                Describe(d0).c_str(), Describe(d1).c_str());
    ++g_failures;
  }
}
template <class F>
static bool WaitFor(F f, int ms) {
  const auto t0 = std::chrono::steady_clock::now();
  while (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(ms)) {
    if (f()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return f();
}

// ---- 1-3: the values ----
static void TestValues() {
#if defined(_WIN32)
  CHECK(up::kIsWindows == true);
#else
  CHECK(up::kIsWindows == false);
#endif
  CHECK(up::rules::MayInstall(false) == false);
  CHECK(up::rules::MayInstall(true) == true);
  CHECK_EQ(up::kNoInstallText, "This build cannot update itself. Build the new version from source.");
  CHECK(up::Env{}.may_install == true);
  CHECK(up::GameEnv().may_install == true);  // GameEnv only fills a struct: nothing is asked
  CHECK(up::Env{}.platform == (up::kIsWindows ? up::Platform::kWindows : up::Platform::kLinux));
  CHECK(up::GameEnv().platform == (up::kIsWindows ? up::Platform::kWindows : up::Platform::kLinux));
}

// ---- 4: a release build that may not install asks nothing and changes nothing ----
static void TestRefuseRelease() {
  up::ResetForTest();
  FakeHttp h;
  Serve(h);
  const fs::path d = GameDir("refuse_release");
  const auto d0 = Snapshot(d);
  up::Env env = MakeEnv(h, d, "netplay-v1.0.5");
  env.may_install = false;
  const up::Result r = up::CheckAndUpdate(up::Request{}, env);
  CHECK(!r.ok);
  CHECK_EQ(r.message, up::kNoInstallText);
  CHECK(r.tag.empty());
  CHECK_FOUND(r, up::Found::kFailed);
  CHECK(h.asked.empty());  // not even the release list
  ExpectUnchanged("refused release build", d, d0);
  CHECK(!up::OfferPending());
}

// ---- 5: a self-built game: neither the offer nor the confirming press ----
static void TestRefuseDev() {
  up::ResetForTest();
  FakeHttp h;
  Serve(h);
  const fs::path d = GameDir("refuse_dev");
  const auto d0 = Snapshot(d);
  up::Env env = MakeEnv(h, d, "dev");
  env.may_install = false;
  const up::Result r1 = up::CheckAndUpdate(up::Request{}, env);
  CHECK_EQ(r1.message, up::kNoInstallText);  // not OfferText
  CHECK(h.asked.empty());
  CHECK(!up::OfferPending());
  up::Request c;
  c.confirm = true;
  const up::Result r2 = up::CheckAndUpdate(c, env);
  CHECK_EQ(r2.message, up::kNoInstallText);
  CHECK(h.asked.empty());
  CHECK(!up::OfferPending());
  ExpectUnchanged("refused self-built game", d, d0);
  for (int i = 0; i < 3; ++i) CHECK(!Exists(WithSuffix(d, i, ".dev")));
  CHECK(!up::RestartPending());
}

// ---- 6: through Start, as the Online tab and the lobby seam reach it ----
static void TestRefuseThroughStart() {
  up::ResetForTest();
  // static: a check thread that outlived a timed-out wait must not reach a dead stack frame
  static FakeHttp h;
  static std::mutex mu;
  static std::vector<std::string> lines;
  static up::Result done_r;
  static std::atomic<bool> done_called{false};
  Serve(h);
  const fs::path d = GameDir("refuse_start");
  const auto d0 = Snapshot(d);
  up::Env env = MakeEnv(h, d, "netplay-v1.0.5");
  env.may_install = false;
  up::Request q;
  q.log = [](const std::string& l) {
    std::lock_guard<std::mutex> g(mu);
    lines.push_back(l);
  };
  q.done = [](const up::Result& r) {
    std::lock_guard<std::mutex> g(mu);
    done_r = r;
    done_called = true;
  };
  CHECK(up::Start(q, [env](const up::Request& r) { return up::CheckAndUpdate(r, env); }));
  CHECK(WaitFor([] { return !up::Busy(); }, 10000));
  CHECK_EQ(up::Message(), up::kNoInstallText);
  std::lock_guard<std::mutex> g(mu);
  const std::string want = "[doa4][UPDATE] " + std::string(up::kNoInstallText);
  CHECK(std::count(lines.begin(), lines.end(), want) == 1);
  CHECK(done_called.load());
  CHECK_FOUND(done_r, up::Found::kFailed);
  CHECK(!done_r.ok);
  CHECK(h.asked.empty());
  ExpectUnchanged("refused through Start", d, d0);
}

// ---- 7 (the control) and 10 (the refusal comes before the latch) ----
static void TestControlThenLatch() {
  up::ResetForTest();
  {  // 7: may_install = true installs the same release through the same kind of fake and folder
    FakeHttp h;
    Serve(h);
    const fs::path d = GameDir("control");
    up::Env env = MakeEnv(h, d, "netplay-v1.0.5");
    env.may_install = true;
    const up::Result r = up::CheckAndUpdate(up::Request{}, env);
    CHECK(r.ok);
    CHECK_EQ(r.message, up::UpdatedText(kTag, false));
    CHECK(h.asked.size() == 5);  // the list, SHA256SUMS.txt, and the three files
    for (int i = 0; i < 3; ++i) CHECK(Holds(d / kTestFiles[i], "abc"));
    for (int i = 0; i < 3; ++i) CHECK(Holds(WithSuffix(d, i, ".old"), kOld[i]));
    CHECK(!Exists(d / up::kStagingName));
    CHECK(up::RestartPending());
  }
  {  // 10: no ResetForTest, so the "already installed" latch is set; the refusal still answers first
    CHECK(up::RestartPending());
    FakeHttp h;
    Serve(h);
    const fs::path d = GameDir("latch");
    up::Env env = MakeEnv(h, d, "netplay-v1.0.5");
    env.may_install = false;
    const up::Result r = up::CheckAndUpdate(up::Request{}, env);
    CHECK_EQ(r.message, up::kNoInstallText);  // not UpdatedText
    CHECK(r.tag.empty());
    CHECK(h.asked.empty());
  }
  {  // 10L: the same latch; a game started by RecompLauncher (may_install = true) is refused first as well
    CHECK(up::RestartPending());
    FakeHttp h;
    Serve(h);
    const fs::path d = GameDir("latch_launcher");
    up::Env env = MakeEnv(h, d, "netplay-v1.0.5");
    env.may_install = true;
    env.launcher = true;
    const up::Result r = up::CheckAndUpdate(up::Request{}, env);
    CHECK_EQ(r.message, la::kUpdatesText);  // not UpdatedText
    CHECK(r.tag.empty());
    CHECK(h.asked.empty());
  }
  up::ResetForTest();
}

// ---- 11-14: started by RecompLauncher (issue #27): every check is refused, whatever may_install says ----
static void TestLauncherRefusal() {
  CHECK(up::Env{}.launcher == false);  // every construction that does not set it keeps today's behaviour
  for (const char* current : {"netplay-v1.0.5", "dev"}) {  // 11: a release build, and a self-built game (no offer)
    up::ResetForTest();
    FakeHttp h;
    Serve(h);
    const fs::path d = GameDir(std::string("launcher_") + (current[0] == 'd' ? "dev" : "release"));
    const auto d0 = Snapshot(d);
    up::Env env = MakeEnv(h, d, current);
    env.may_install = true;
    env.launcher = true;
    const up::Result r = up::CheckAndUpdate(up::Request{}, env);
    CHECK(!r.ok);
    CHECK_EQ(r.message, la::kUpdatesText);
    CHECK(r.tag.empty());
    CHECK_FOUND(r, up::Found::kFailed);
    CHECK(h.asked.empty());
    CHECK(!up::OfferPending());
    up::Request c;  // the confirming press is refused the same way
    c.confirm = true;
    CHECK_EQ(up::CheckAndUpdate(c, env).message, la::kUpdatesText);
    CHECK(h.asked.empty());
    CHECK(!up::OfferPending());
    ExpectUnchanged("refused: started by RecompLauncher", d, d0);
    CHECK(!Exists(d / up::kStagingName));
    for (int i = 0; i < 3; ++i) CHECK(!Exists(WithSuffix(d, i, ".dev")) && !Exists(WithSuffix(d, i, ".old")));
  }
  {  // 12: the launcher refusal answers before the platform refusal
    up::ResetForTest();
    FakeHttp h;
    Serve(h);
    const fs::path d = GameDir("launcher_no_install");
    up::Env env = MakeEnv(h, d, "netplay-v1.0.5");
    env.may_install = false;
    env.launcher = true;
    CHECK_EQ(up::CheckAndUpdate(up::Request{}, env).message, la::kUpdatesText);  // not kNoInstallText
    CHECK(h.asked.empty());
  }
  {  // 13: CheckOnly (the start-up notice's check) asks nothing either
    up::ResetForTest();
    FakeHttp h;
    Serve(h);
    const fs::path d = GameDir("launcher_check_only");
    const auto d0 = Snapshot(d);
    up::Env env = MakeEnv(h, d, "netplay-v1.0.5");
    env.may_install = true;
    env.launcher = true;
    const up::Result r = up::CheckOnly(env);
    CHECK(!r.ok);
    CHECK_FOUND(r, up::Found::kFailed);
    CHECK_EQ(r.message, la::kUpdatesText);
    CHECK(r.tag.empty());
    CHECK(h.asked.empty());
    ExpectUnchanged("check only: started by RecompLauncher", d, d0);
  }
  {  // 14: through Start, as the Online tab and np_ctl reach it
    up::ResetForTest();
    static FakeHttp h;  // static: see TestRefuseThroughStart
    static std::atomic<bool> done_called{false};
    static up::Result done_r;
    static std::mutex mu;
    Serve(h);
    const fs::path d = GameDir("launcher_start");
    const auto d0 = Snapshot(d);
    up::Env env = MakeEnv(h, d, "netplay-v1.0.5");
    env.may_install = true;
    env.launcher = true;
    up::Request q;
    q.done = [](const up::Result& r) {
      std::lock_guard<std::mutex> g(mu);
      done_r = r;
      done_called = true;
    };
    CHECK(up::Start(q, [env](const up::Request& r) { return up::CheckAndUpdate(r, env); }));
    CHECK(WaitFor([] { return !up::Busy(); }, 10000));
    CHECK_EQ(up::Message(), la::kUpdatesText);
    std::lock_guard<std::mutex> g(mu);
    CHECK(done_called.load());
    CHECK_FOUND(done_r, up::Found::kFailed);
    CHECK(h.asked.empty());
    ExpectUnchanged("refused through Start: started by RecompLauncher", d, d0);
    CHECK(!up::RestartPending() && !up::OfferPending());
  }
  up::ResetForTest();
}

// ---- 15: the wiring: GameEnv reads RECOMPLAUNCHER (only "1" counts); the variable is put back as it was ----
static void SetVar(const char* value) {  // nullptr: remove it
#if defined(_WIN32)
  _putenv_s("RECOMPLAUNCHER", value ? value : "");  // an empty value removes a variable on Windows
#else
  if (value)
    setenv("RECOMPLAUNCHER", value, 1);
  else
    unsetenv("RECOMPLAUNCHER");
#endif
}
static void TestLauncherWiring() {
  const char* was = std::getenv("RECOMPLAUNCHER");
  const bool had = was != nullptr;
  const std::string before = had ? was : "";
  SetVar(nullptr);
  CHECK(up::GameEnv().launcher == false);
  SetVar("");
  CHECK(up::GameEnv().launcher == false);
  SetVar("0");
  CHECK(up::GameEnv().launcher == false);
  SetVar("1");
  CHECK(up::GameEnv().launcher == true);
  CHECK(up::GameEnv().may_install == true);  // both Windows and Linux support self-updating
  SetVar(had ? before.c_str() : nullptr);
  const char* now = std::getenv("RECOMPLAUNCHER");
  CHECK((now != nullptr) == had && (!had || before == now));
}

// ---- 8: CheckOnly still says that a newer release exists ----
static void TestCheckOnlyAllowed() {
  up::ResetForTest();
  FakeHttp h;
  Serve(h);
  const fs::path d = GameDir("check_only");
  const auto d0 = Snapshot(d);
  up::Env env = MakeEnv(h, d, "netplay-v1.0.5");
  env.may_install = false;
  const up::Result r = up::CheckOnly(env);
  CHECK_FOUND(r, up::Found::kNewer);
  CHECK_EQ(r.tag, kTag);
  CHECK_EQ(r.message, "Release netplay-v1.0.6 is available");
  CHECK(h.asked.size() == 1 && h.asked[0] == kApi);
  ExpectUnchanged("check only", d, d0);
}

// ---- 9: CleanUpAtStart ----
static fs::path Planted(const std::string& tag) {  // three files, three .old files, update_new holding a file
  const fs::path d = NewDir(tag);
  for (int i = 0; i < 3; ++i) {
    Write(d / kTestFiles[i], kOld[i]);
    Write(WithSuffix(d, i, ".old"), "old");
  }
  std::error_code ec;
  fs::create_directories(d / up::kStagingName, ec);
  Write(d / up::kStagingName / "dead_or_alive_4.exe", "half a download");
  return d;
}
static void TestCleanUp() {
  const fs::path d = Planted("cleanup");
  up::CleanUpAtStart(d, false);  // may not install: nothing to clean up, nothing touched
  for (int i = 0; i < 3; ++i) {
    CHECK(Exists(d / kTestFiles[i]));
    CHECK(Exists(WithSuffix(d, i, ".old")));
  }
  CHECK(Exists(d / up::kStagingName / "dead_or_alive_4.exe"));
  up::ResetForTest();
  up::CleanUpAtStart(d, true);  // the control: the same folder is cleaned, its .old files at the title screen
  for (int i = 0; i < 3; ++i) CHECK(Exists(WithSuffix(d, i, ".old")));
  up::TitleReached(d);
  for (int i = 0; i < 3; ++i) {
    CHECK(!Exists(WithSuffix(d, i, ".old")));
    CHECK(Exists(d / kTestFiles[i]));
  }
  CHECK(!Exists(d / up::kStagingName));
  const fs::path d2 = Planted("cleanup_default");
  up::CleanUpAtStart(d2);  // as the game calls it: both Windows and Linux clean up .old (at the title) and staging
  up::TitleReached(d2);
  for (int i = 0; i < 3; ++i) {
    CHECK(!Exists(WithSuffix(d2, i, ".old")));
    CHECK(Exists(d2 / kTestFiles[i]));
  }
  CHECK(!Exists(d2 / up::kStagingName));
}

static std::string HexOf(const std::array<uint8_t, 32>& d) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out(64, '0');
  for (size_t i = 0; i < d.size(); ++i) {
    out[2 * i] = kHex[d[i] >> 4];
    out[2 * i + 1] = kHex[d[i] & 0x0F];
  }
  return out;
}

static void TestSha256Streaming() {
  // Empty message (FIPS 180-4)
  {
    doa4::Sha256Hasher h;
    CHECK_EQ(HexOf(h.Finish()), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  }
  // "abc" split byte-by-byte
  {
    doa4::Sha256Hasher h;
    const uint8_t abc[3] = {'a', 'b', 'c'};
    for (uint8_t b : abc) h.Update(std::span<const uint8_t>(&b, 1));
    CHECK_EQ(HexOf(h.Finish()), kShaAbc);
  }
  // 448-bit message (exact 56-byte two-block boundary)
  {
    const std::string msg = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    doa4::Sha256Hasher h;
    const auto* p = reinterpret_cast<const uint8_t*>(msg.data());
    h.Update(std::span<const uint8_t>(p, 17));
    h.Update(std::span<const uint8_t>(p + 17, msg.size() - 17));
    CHECK_EQ(HexOf(h.Finish()), "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  }
  // 200,003-byte pattern fed in irregular chunks, matching one-shot Sha256 and Sha256File
  {
    std::string pat(200003, '\0');
    for (size_t i = 0; i < pat.size(); ++i) pat[i] = char((i * 7 + 3) & 0xFF);
    doa4::Sha256Hasher h;
    const auto* p = reinterpret_cast<const uint8_t*>(pat.data());
    const size_t chunks[] = {1, 17, 64, 131, 4096, 65536};
    size_t pos = 0, ci = 0;
    while (pos < pat.size()) {
      const size_t n = std::min(chunks[ci++ % 6], pat.size() - pos);
      h.Update(std::span<const uint8_t>(p + pos, n));
      pos += n;
    }
    const std::string streamed = HexOf(h.Finish());
    const std::string oneshot = HexOf(doa4::Sha256(std::span<const uint8_t>(p, pat.size())));
    const fs::path f = NewDir("sha_stream") / "pat.bin";
    Write(f, pat);
    std::string err;
    const std::string from_file = up::Sha256File(f, &err);
    CHECK_EQ(streamed, "aaa1137a572394ab285096ae86aa5e48fac554adfe277fe868729e38f469329d");
    CHECK_EQ(streamed, oneshot);
    CHECK_EQ(from_file, streamed);
  }
}

static void TestHttpParsing() {
  // ParseHttpsHost: https only, no userinfo, extracts host (strips optional :port / path / query / fragment)
  CHECK_EQ(up::ParseHttpsHost("https://api.github.com/repos/o/r/releases?per_page=30"), "api.github.com");
  CHECK_EQ(up::ParseHttpsHost("https://objects.githubusercontent.com/path/file?a=1#b"), "objects.githubusercontent.com");
  CHECK_EQ(up::ParseHttpsHost("https://github.com:443/o/r"), "github.com");
  CHECK(up::HostAllowed(up::ParseHttpsHost("https://github.com/o/r")));
  CHECK(up::ParseHttpsHost("http://github.com/o/r").empty());
  CHECK(up::ParseHttpsHost("https://user@github.com/o/r").empty());
  CHECK(up::ParseHttpsHost("https://user:pass@github.com/o/r").empty());
  CHECK(up::ParseHttpsHost("https://").empty());
  CHECK(up::ParseHttpsHost("/relative/path").empty());
  CHECK(!up::HostAllowed(up::ParseHttpsHost("https://github.com.evil.com/o/r")));

  // ParseHttpResponseHead: 200 + Content-Length, 302 + Location, proxy CONNECT, 100 Continue, 404, malformed
  {
    up::HttpHead h;
    CHECK(up::ParseHttpResponseHead("HTTP/2 200\r\ncontent-length: 1234\r\ncontent-type: application/json", &h));
    CHECK(h.status == 200 && !h.proxy_connect && h.has_content_length && h.content_length == 1234 && h.location.empty());
  }
  {
    up::HttpHead h;
    CHECK(up::ParseHttpResponseHead(
        "HTTP/1.1 302 Found\r\nLocation: https://objects.githubusercontent.com/asset\r\nContent-Length: 0", &h));
    CHECK(h.status == 302 && !h.proxy_connect && h.location == "https://objects.githubusercontent.com/asset");
  }
  {
    up::HttpHead h;
    CHECK(up::ParseHttpResponseHead("HTTP/1.1 200 Connection established\r\nProxy-Agent: test", &h));
    CHECK(h.status == 200 && h.proxy_connect);
  }
  {
    up::HttpHead h;
    CHECK(up::ParseHttpResponseHead("HTTP/1.1 100 Continue", &h));
    CHECK(h.status == 100 && !h.proxy_connect);
  }
  {
    up::HttpHead h;
    CHECK(up::ParseHttpResponseHead("HTTP/1.1 404 Not Found\r\nContent-Length: 9", &h));
    CHECK(h.status == 404 && h.has_content_length && h.content_length == 9);
  }
  {
    up::HttpHead h;
    CHECK(!up::ParseHttpResponseHead("NOT-HTTP 200", &h));
    CHECK(!up::ParseHttpResponseHead("HTTP/1.1 200 OK\r\nContent-Length: notanumber", &h));
  }
}

static void TestLinuxChooseAndNames() {
  // ValidLinuxUpdateFileName
  CHECK(up::ValidLinuxUpdateFileName("dead_or_alive_4"));
  CHECK(up::ValidLinuxUpdateFileName("librexapp.so"));
  CHECK(up::ValidLinuxUpdateFileName("libSDL3.so.0.2.0"));
  CHECK(up::ValidLinuxUpdateFileName("libTracyClient.so"));
  CHECK(up::ValidLinuxUpdateFileName("libc++.so.1"));
  CHECK(up::ValidLinuxUpdateFileName("libc++abi.so.1"));
  CHECK(up::ValidLinuxUpdateFileName("libunwind.so.1"));
  CHECK(!up::ValidLinuxUpdateFileName(""));
  CHECK(!up::ValidLinuxUpdateFileName("../dead_or_alive_4"));
  CHECK(!up::ValidLinuxUpdateFileName("sub/librexapp.so"));
  CHECK(!up::ValidLinuxUpdateFileName("dead_or_alive_4.exe"));
  CHECK(!up::ValidLinuxUpdateFileName("default.xex"));
  CHECK(!up::ValidLinuxUpdateFileName("libother.so"));
  CHECK(!up::ValidLinuxUpdateFileName(".hidden.so"));

  // Choose on Platform::kLinux skips newer Windows-only releases and picks the highest Linux release
  const std::string json =
      R"([{"tag_name":"alpha-v0.4.24","draft":false,"assets":[)"
      R"({"name":"dead_or_alive_4.exe","browser_download_url":"https://github.com/o/r/releases/download/alpha-v0.4.24/dead_or_alive_4.exe"},)"
      R"({"name":"rexapp.dll","browser_download_url":"https://github.com/o/r/releases/download/alpha-v0.4.24/rexapp.dll"},)"
      R"({"name":"SHA256SUMS.txt","browser_download_url":"https://github.com/o/r/releases/download/alpha-v0.4.24/SHA256SUMS.txt"}]},)"
      R"({"tag_name":"alpha-v0.4.23","draft":false,"assets":[)"
      R"({"name":"DOA4-alpha-v0.4.23-Linux-x64.tar.gz","browser_download_url":"https://github.com/o/r/releases/download/alpha-v0.4.23/DOA4-alpha-v0.4.23-Linux-x64.tar.gz"},)"
      R"({"name":"SHA256SUMS-linux.txt","browser_download_url":"https://github.com/o/r/releases/download/alpha-v0.4.23/SHA256SUMS-linux.txt"}]}])";
  const up::Choice c = up::Choose(json, "alpha", "alpha-v0.4.22", up::Platform::kLinux);
  CHECK(c.update && c.tag == "alpha-v0.4.23");
  CHECK(c.urls.count("DOA4-alpha-v0.4.23-Linux-x64.tar.gz") == 1);
  CHECK(c.urls.count(up::kLinuxSumsName) == 1);

  // Release with SHA256SUMS-linux.txt but missing matching tarball is refused with empty tag
  const std::string missing_tar =
      R"([{"tag_name":"alpha-v0.4.23","draft":false,"assets":[)"
      R"({"name":"SHA256SUMS-linux.txt","browser_download_url":"https://github.com/o/r/releases/download/alpha-v0.4.23/SHA256SUMS-linux.txt"}]}])";
  const up::Choice bad = up::Choose(missing_tar, "alpha", "alpha-v0.4.22", up::Platform::kLinux);
  CHECK(!bad.update && bad.tag.empty());
}

static std::string HashBytes(const std::string& bytes) {
  const auto* p = reinterpret_cast<const uint8_t*>(bytes.data());
  return HexOf(doa4::Sha256(std::span<const uint8_t>(p, bytes.size())));
}

static void TestLinuxUpdateFlow() {
  const std::string json =
      R"([{"tag_name":"alpha-v0.4.24","draft":false,"assets":[)"
      R"({"name":"DOA4-alpha-v0.4.24-Linux-x64.tar.gz","browser_download_url":"https://github.com/o/r/releases/download/alpha-v0.4.24/DOA4-alpha-v0.4.24-Linux-x64.tar.gz"},)"
      R"({"name":"SHA256SUMS-linux.txt","browser_download_url":"https://github.com/o/r/releases/download/alpha-v0.4.24/SHA256SUMS-linux.txt"}]}])";
  const std::string new_bin = "NEW-ELF-0424";
  const std::string new_lib = "NEW-LIB-0424";
  const std::string fake_tar = "FAKE-TARBALL-BYTES-0424";
  const std::string outer_sums = HashBytes(fake_tar) + "  DOA4-alpha-v0.4.24-Linux-x64.tar.gz\n";
  const std::string inner_sums = HashBytes(new_bin) + "  dead_or_alive_4\n" + HashBytes(new_lib) + "  librexapp.so\n";

  FakeHttp h;
  h.bodies[kApi] = json;
  h.bodies["https://github.com/o/r/releases/download/alpha-v0.4.24/SHA256SUMS-linux.txt"] = outer_sums;
  h.bodies["https://github.com/o/r/releases/download/alpha-v0.4.24/DOA4-alpha-v0.4.24-Linux-x64.tar.gz"] = fake_tar;

  // 1. Corrupted tarball must be refused BEFORE extract_tar is called
  {
    up::ResetForTest();
    const fs::path d = NewDir("linux_bad_tar");
    Write(d / "dead_or_alive_4", "OLD-ELF");
    Write(d / "librexapp.so", "OLD-LIB");
    FakeHttp bad_h = h;
    bad_h.bodies["https://github.com/o/r/releases/download/alpha-v0.4.24/DOA4-alpha-v0.4.24-Linux-x64.tar.gz"] = "CORRUPT";
    bool extracted = false;
    up::Env env = MakeEnv(bad_h, d, "alpha-v0.4.23");
    env.channel = "alpha";
    env.platform = up::Platform::kLinux;
    env.may_install = true;
    env.extract_tar = [&](const fs::path&, const fs::path&, std::string*) {
      extracted = true;
      return true;
    };
    const up::Result r = up::CheckAndUpdate(up::Request{}, env);
    CHECK(!r.ok && !extracted);
    CHECK(Holds(d / "dead_or_alive_4", "OLD-ELF"));
    CHECK(Holds(d / "librexapp.so", "OLD-LIB"));
    CHECK(!Exists(d / up::kStagingName));
  }

  // 2. Valid tarball installs, swaps atomically, refreshes existing SHA256SUMS.txt, and sets RestartPending
  {
    up::ResetForTest();
    const fs::path d = NewDir("linux_ok");
    Write(d / "dead_or_alive_4", "OLD-ELF");
    Write(d / "librexapp.so", "OLD-LIB");
    Write(d / "SHA256SUMS.txt", "stale sums\n");
    up::Env env = MakeEnv(h, d, "alpha-v0.4.23");
    env.channel = "alpha";
    env.platform = up::Platform::kLinux;
    env.may_install = true;
    env.extract_tar = [&](const fs::path&, const fs::path& dest, std::string*) {
      Write(dest / "dead_or_alive_4", new_bin);
      Write(dest / "librexapp.so", new_lib);
      Write(dest / "SHA256SUMS.txt", inner_sums);
      return true;
    };
    const up::Result r = up::CheckAndUpdate(up::Request{}, env);
    CHECK(r.ok);
    CHECK_EQ(r.tag, "alpha-v0.4.24");
    CHECK_EQ(r.message, up::UpdatedText("alpha-v0.4.24", false));
    CHECK(Holds(d / "dead_or_alive_4", new_bin));
    CHECK(Holds(d / "librexapp.so", new_lib));
    CHECK(Holds(d / "dead_or_alive_4.old", "OLD-ELF"));
    CHECK(Holds(d / "librexapp.so.old", "OLD-LIB"));
    CHECK(Holds(d / "SHA256SUMS.txt", inner_sums));
    CHECK(!Exists(d / up::kStagingName));
    CHECK(up::RestartPending());
  }

  // 3. Self-built Linux build ("dev") requires second confirming press and keeps backups as .dev
  {
    up::ResetForTest();
    const fs::path d = NewDir("linux_dev");
    Write(d / "dead_or_alive_4", "DEV-ELF");
    Write(d / "librexapp.so", "DEV-LIB");
    up::Env env = MakeEnv(h, d, "dev");
    env.channel = "alpha";
    env.platform = up::Platform::kLinux;
    env.may_install = true;
    env.extract_tar = [&](const fs::path&, const fs::path& dest, std::string*) {
      Write(dest / "dead_or_alive_4", new_bin);
      Write(dest / "librexapp.so", new_lib);
      Write(dest / "SHA256SUMS.txt", inner_sums);
      return true;
    };
    const up::Result r1 = up::CheckAndUpdate(up::Request{}, env);
    CHECK(!r1.ok && up::OfferPending());
    CHECK_EQ(r1.message, up::OfferText("alpha-v0.4.24"));
    CHECK(Holds(d / "dead_or_alive_4", "DEV-ELF"));
    up::Request confirm_req;
    confirm_req.confirm = true;
    const up::Result r2 = up::CheckAndUpdate(confirm_req, env);
    CHECK(r2.ok && !up::OfferPending());
    CHECK_EQ(r2.message, up::UpdatedText("alpha-v0.4.24", true));
    CHECK(Holds(d / "dead_or_alive_4", new_bin));
    CHECK(Holds(d / "dead_or_alive_4.dev", "DEV-ELF"));
    CHECK(Holds(d / "librexapp.so.dev", "DEV-LIB"));
  }
  up::ResetForTest();
}

static void TestLinuxSymlinkSwapAndRollback() {
#if !defined(_WIN32)
  std::error_code ec;
  const std::string new_bin = "NEW-ELF-SYM";
  const std::string new_rex = "NEW-REX-SYM";
  const std::string new_sdl = "NEW-SDL-020";
  const std::string sums = HashBytes(new_bin) + "  dead_or_alive_4\n" +
                           HashBytes(new_rex) + "  librexapp.so\n" +
                           HashBytes(new_sdl) + "  libSDL3.so.0.2.0\n";

  // 1. A manifest entry that is a symlink in staging must be refused before any rename
  {
    const fs::path d = NewDir("linux_sym_manifest");
    const fs::path st = NewDir("linux_sym_manifest_st");
    Write(d / "dead_or_alive_4", "OLD-ELF");
    Write(d / "librexapp.so", "OLD-REX");
    Write(st / "dead_or_alive_4", new_bin);
    Write(st / "librexapp.so.real", new_rex);
    fs::create_symlink("librexapp.so.real", st / "librexapp.so", ec);
    Write(st / "libSDL3.so.0.2.0", new_sdl);
    const std::string err = up::VerifyAndSwap(d, st, sums, -1, ".old", up::Platform::kLinux);
    CHECK(!err.empty());
    CHECK(Holds(d / "dead_or_alive_4", "OLD-ELF"));
    CHECK(Holds(d / "librexapp.so", "OLD-REX"));
  }

  // 2. Valid intra-dir .so symlink swaps atomically; escaping/dangling symlinks are ignored; CleanUpAtStart cleans .old symlinks
  {
    const fs::path d = NewDir("linux_sym_ok");
    const fs::path st = NewDir("linux_sym_ok_st");
    Write(d / "dead_or_alive_4", "OLD-ELF");
    Write(d / "librexapp.so", "OLD-REX");
    Write(d / "libSDL3.so.0.1.0", "OLD-SDL-010");
    fs::create_symlink("libSDL3.so.0.1.0", d / "libSDL3.so.0", ec);
    Write(st / "dead_or_alive_4", new_bin);
    Write(st / "librexapp.so", new_rex);
    Write(st / "libSDL3.so.0.2.0", new_sdl);
    fs::create_symlink("libSDL3.so.0.2.0", st / "libSDL3.so.0", ec);
    fs::create_symlink("libSDL3.so.0", st / "libSDL3.so", ec);  // valid 2-hop intra-dir chain
    fs::create_symlink("/etc/passwd", st / "librex_escape.so", ec);
    fs::create_symlink("librex_escape.so", st / "libSDL3.so.2hop", ec);  // 2-hop escape must be rejected
    fs::create_symlink("librex_cycB.so", st / "librex_cycA.so", ec);     // cycle must be rejected
    fs::create_symlink("librex_cycA.so", st / "librex_cycB.so", ec);
    fs::create_symlink("dead_or_alive_4", st / "librex_to_bin.so", ec);  // symlink to binary must be rejected
    fs::create_symlink("libSDL3.so.missing", st / "libSDL3.so.9", ec);
    const std::string err = up::VerifyAndSwap(d, st, sums, -1, ".old", up::Platform::kLinux);
    CHECK_EQ(err, "");
    CHECK(Holds(d / "dead_or_alive_4", new_bin));
    CHECK(fs::is_symlink(fs::symlink_status(d / "libSDL3.so.0", ec)));
    CHECK_EQ(fs::read_symlink(d / "libSDL3.so.0", ec).string(), "libSDL3.so.0.2.0");
    CHECK(fs::is_symlink(fs::symlink_status(d / "libSDL3.so", ec)));
    CHECK_EQ(fs::read_symlink(d / "libSDL3.so", ec).string(), "libSDL3.so.0");
    CHECK(fs::is_symlink(fs::symlink_status(d / "libSDL3.so.0.old", ec)));
    CHECK_EQ(fs::read_symlink(d / "libSDL3.so.0.old", ec).string(), "libSDL3.so.0.1.0");
    CHECK(!fs::exists(fs::symlink_status(d / "librex_escape.so", ec)));
    CHECK(!fs::exists(fs::symlink_status(d / "libSDL3.so.2hop", ec)));
    CHECK(!fs::exists(fs::symlink_status(d / "librex_cycA.so", ec)));
    CHECK(!fs::exists(fs::symlink_status(d / "librex_cycB.so", ec)));
    CHECK(!fs::exists(fs::symlink_status(d / "librex_to_bin.so", ec)));
    CHECK(!fs::exists(fs::symlink_status(d / "libSDL3.so.9", ec)));
    struct stat sb{};
    CHECK(stat((d / "dead_or_alive_4").c_str(), &sb) == 0 && (sb.st_mode & 0100) != 0);
    // At the title the regular .old files and the .old symlinks go; .dev is not touched
    Write(d / "dead_or_alive_4.dev", "KEEP-DEV");
    up::ResetForTest();
    up::CleanUpAtStart(d, true);
    up::TitleReached(d);
    CHECK(!fs::exists(fs::symlink_status(d / "dead_or_alive_4.old", ec)));
    CHECK(!fs::exists(fs::symlink_status(d / "libSDL3.so.0.old", ec)));
    CHECK(Holds(d / "dead_or_alive_4.dev", "KEEP-DEV"));
    CHECK(Holds(d / "libSDL3.so.0.1.0", "OLD-SDL-010"));  // symlink target was never followed or deleted
  }

  // 3. Failure during symlink placement step rolls back both symlinks and all previously swapped regular files
  {
    const fs::path d = NewDir("linux_sym_rb");
    const fs::path st = NewDir("linux_sym_rb_st");
    Write(d / "dead_or_alive_4", "OLD-ELF");
    Write(d / "librexapp.so", "OLD-REX");
    Write(d / "libSDL3.so.0.1.0", "OLD-SDL-010");
    fs::create_symlink("libSDL3.so.0.1.0", d / "libSDL3.so.0", ec);
    Write(st / "dead_or_alive_4", new_bin);
    Write(st / "librexapp.so", new_rex);
    Write(st / "libSDL3.so.0.2.0", new_sdl);
    fs::create_symlink("libSDL3.so.0.2.0", st / "libSDL3.so.0", ec);
    // 3 regular files (steps 0..5), then 1 symlink: step 6 backs up libSDL3.so.0 -> .old, step 7 places new symlink
    const std::string err = up::VerifyAndSwap(d, st, sums, 7, ".old", up::Platform::kLinux);
    CHECK(!err.empty());
    CHECK(Holds(d / "dead_or_alive_4", "OLD-ELF"));
    CHECK(Holds(d / "librexapp.so", "OLD-REX"));
    CHECK(!fs::exists(fs::symlink_status(d / "dead_or_alive_4.old", ec)));
    CHECK(!fs::exists(fs::symlink_status(d / "libSDL3.so.0.old", ec)));
    CHECK(fs::is_symlink(fs::symlink_status(d / "libSDL3.so.0", ec)));
    CHECK_EQ(fs::read_symlink(d / "libSDL3.so.0", ec).string(), "libSDL3.so.0.1.0");
  }
#endif
}

static void TestLinuxRealTarAndCurl() {
#if !defined(_WIN32)
  std::error_code ec;
  // 1. Real LinuxExtractTar via GameEnv().extract_tar over a real .tar.gz built with system `tar`
  const fs::path pkg = NewDir("linux_real_tar_src");
  const std::string new_bin = "#!/bin/sh\necho new\n";
  const std::string new_rex = "REAL-REX-SO";
  const std::string new_sdl = "REAL-SDL-SO";
  const std::string inner_sums = HashBytes(new_bin) + "  dead_or_alive_4\n" +
                                 HashBytes(new_rex) + "  librexapp.so\n" +
                                 HashBytes(new_sdl) + "  libSDL3.so.0.2.0\n";
  Write(pkg / "dead_or_alive_4", new_bin);
  chmod((pkg / "dead_or_alive_4").c_str(), 0644);  // intentionally non-exec in archive to prove VerifyAndSwap sets 0755
  Write(pkg / "librexapp.so", new_rex);
  Write(pkg / "libSDL3.so.0.2.0", new_sdl);
  fs::create_symlink("libSDL3.so.0.2.0", pkg / "libSDL3.so.0", ec);
  Write(pkg / "SHA256SUMS.txt", inner_sums);

  const fs::path tar_path = NewDir("linux_real_tar_out") / "DOA4-alpha-v0.4.25-Linux-x64.tar.gz";
  const pid_t pid = fork();
  if (pid == 0) {
    const std::string tar_s = tar_path.string();
    const std::string pkg_s = pkg.string();
    const char* args[] = {"tar", "-czf", tar_s.c_str(), "-C", pkg_s.c_str(),
                          "dead_or_alive_4", "librexapp.so", "libSDL3.so.0.2.0", "libSDL3.so.0", "SHA256SUMS.txt",
                          nullptr};
    execvp("tar", const_cast<char* const*>(args));
    _exit(127);
  }
  int status = 0;
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
  CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);

  std::string tar_bytes;
  CHECK(Read(tar_path, &tar_bytes));
  const std::string outer_sums = HashBytes(tar_bytes) + "  DOA4-alpha-v0.4.25-Linux-x64.tar.gz\n";
  const std::string json =
      R"([{"tag_name":"alpha-v0.4.25","draft":false,"assets":[)"
      R"({"name":"DOA4-alpha-v0.4.25-Linux-x64.tar.gz","browser_download_url":"https://github.com/o/r/releases/download/alpha-v0.4.25/DOA4-alpha-v0.4.25-Linux-x64.tar.gz"},)"
      R"({"name":"SHA256SUMS-linux.txt","browser_download_url":"https://github.com/o/r/releases/download/alpha-v0.4.25/SHA256SUMS-linux.txt"}]}])";

  FakeHttp h;
  h.bodies[kApi] = json;
  h.bodies["https://github.com/o/r/releases/download/alpha-v0.4.25/SHA256SUMS-linux.txt"] = outer_sums;
  h.bodies["https://github.com/o/r/releases/download/alpha-v0.4.25/DOA4-alpha-v0.4.25-Linux-x64.tar.gz"] = tar_bytes;

  up::ResetForTest();
  const fs::path game_dir = NewDir("linux:colon:game");
  Write(game_dir / "dead_or_alive_4", "OLD-ELF");
  Write(game_dir / "librexapp.so", "OLD-REX");
  up::Env env = MakeEnv(h, game_dir, "alpha-v0.4.24");
  env.channel = "alpha";
  env.platform = up::Platform::kLinux;
  env.extract_tar = up::GameEnv().extract_tar;
  CHECK(bool(env.extract_tar));
  const up::Result r = up::CheckAndUpdate(up::Request{}, env);
  CHECK(r.ok);
  CHECK(Holds(game_dir / "dead_or_alive_4", new_bin));
  CHECK(Holds(game_dir / "librexapp.so", new_rex));
  CHECK(Holds(game_dir / "libSDL3.so.0.2.0", new_sdl));
  CHECK(fs::is_symlink(fs::symlink_status(game_dir / "libSDL3.so.0", ec)));
  CHECK_EQ(fs::read_symlink(game_dir / "libSDL3.so.0", ec).string(), "libSDL3.so.0.2.0");
  struct stat sb{};
  CHECK(stat((game_dir / "dead_or_alive_4").c_str(), &sb) == 0 && (sb.st_mode & 0111) != 0);

  // 2. BuildLinuxCurlArgs enforces -q (first), --globoff, --suppress-connect-headers, stall timeout, and API header only on hop 0
  {
    const auto a0 = up::BuildLinuxCurlArgs("https://api.github.com/repos/o/r/releases", true, 0);
    CHECK(a0.size() >= 2 && a0[0] == "curl" && a0[1] == "-q");
    auto has = [](const std::vector<std::string>& v, const std::string& x) {
      return std::find(v.begin(), v.end(), x) != v.end();
    };
    CHECK(has(a0, "--globoff"));
    CHECK(has(a0, "--suppress-connect-headers"));
    CHECK(has(a0, "--speed-limit"));
    CHECK(has(a0, "--speed-time"));
    CHECK(!has(a0, "180"));
    CHECK(has(a0, "Accept: application/vnd.github+json"));
    const auto a1 = up::BuildLinuxCurlArgs("https://objects.githubusercontent.com/file", true, 1);
    CHECK(!has(a1, "Accept: application/vnd.github+json"));
  }

  // 3. Real LinuxHttpGet refuses non-HTTPS and non-GitHub hosts locally before spawning curl
  {
    const auto real_get = up::GameEnv().get;
    CHECK(bool(real_get));
    std::string err;
    CHECK(!real_get("http://github.com/o/r", false, [](const char*, size_t) { return true; }, &err));
    CHECK(!err.empty());
    err.clear();
    CHECK(!real_get("https://example.com/file", false, [](const char*, size_t) { return true; }, &err));
    CHECK(err.find("example.com") != std::string::npos);
  }
  up::ResetForTest();
#endif
}

static void TestWindowsArchiveFlow() {
  const std::string tag = "alpha-v0.4.25";
  const std::string zip_name = "DOA4-" + tag + "-Windows-x64.zip";
  const std::string json =
      "[" + Release(tag, {zip_name, up::kWindowsSumsName, "DOA4-" + tag + "-Linux-x64.tar.gz", up::kLinuxSumsName}) + "]";
  const std::string fake_zip = "FAKE-WIN-ZIP-0425";
  const std::string outer_sums = HashBytes(fake_zip) + "  " + zip_name + "\n";
  const std::string inner_sums = std::string(kShaAbc) + "  dead_or_alive_4.exe\n" +
                                 std::string(kShaAbc) + "  rexapp.dll\n" +
                                 std::string(kShaAbc) + "  TracyClient.dll\n";
  const std::string base = "https://github.com/o/r/releases/download/" + tag + "/";

  // 1. Corrupted zip is refused before extract_zip runs
  {
    up::ResetForTest();
    FakeHttp h;
    h.bodies[kApi] = json;
    h.bodies[base + up::kWindowsSumsName] = outer_sums;
    h.bodies[base + zip_name] = "CORRUPT";
    const fs::path d = GameDir("win_arch_corrupt");
    const auto d0 = Snapshot(d);
    bool extracted = false;
    up::Env env = MakeEnv(h, d, "alpha-v0.4.24");
    env.channel = "alpha";
    env.platform = up::Platform::kWindows;
    env.may_install = true;
    env.extract_zip = [&](const fs::path&, const fs::path&, std::string*) {
      extracted = true;
      return true;
    };
    const up::Result r = up::CheckAndUpdate(up::Request{}, env);
    CHECK(!r.ok && !extracted);
    ExpectUnchanged("corrupt windows archive", d, d0);
  }

  // 2. Valid archive downloads only 3 URLs (no loose DLLs), unpacks, swaps, refreshes SHA256SUMS.txt
  {
    up::ResetForTest();
    FakeHttp h;
    h.bodies[kApi] = json;
    h.bodies[base + up::kWindowsSumsName] = outer_sums;
    h.bodies[base + zip_name] = fake_zip;
    const fs::path d = GameDir("win_arch_ok");
    Write(d / "SHA256SUMS.txt", "stale\n");
    up::Env env = MakeEnv(h, d, "alpha-v0.4.24");
    env.channel = "alpha";
    env.platform = up::Platform::kWindows;
    env.may_install = true;
    env.extract_zip = [&](const fs::path&, const fs::path& dest, std::string*) {
      for (int i = 0; i < 3; ++i) Write(dest / kTestFiles[i], "abc");
      Write(dest / "SHA256SUMS.txt", inner_sums);
      return true;
    };
    const up::Result r = up::CheckAndUpdate(up::Request{}, env);
    CHECK(r.ok);
    CHECK_EQ(r.tag, tag);
    CHECK_EQ(r.message, up::UpdatedText(tag, false));
    CHECK(h.asked.size() == 3);
    for (int i = 0; i < 3; ++i) CHECK(Holds(d / kTestFiles[i], "abc"));
    for (int i = 0; i < 3; ++i) CHECK(Holds(WithSuffix(d, i, ".old"), kOld[i]));
    CHECK(Holds(d / "SHA256SUMS.txt", inner_sums));
    CHECK(!Exists(d / up::kStagingName));
    CHECK(up::RestartPending());
  }
  up::ResetForTest();
}

// ---- 17: a kill or a power cut at any step of the swap, and of the next start's repair ----
//
// A child process runs the swap and leaves by _Exit at step N, as a kill would. The parent looks at the folder as the
// next start finds it. N goes up until the child gets through; the repair itself is cut in the same way.

struct CutFile {
  const char* name;
  std::string was, now;  // "" = not there
};
static const std::vector<CutFile> kCut = {{"dead_or_alive_4.exe", "old exe", "new exe"},
                                          {"SDL3.dll", "old sdl", "new sdl"},
                                          {"rexapp.dll", "old app", "new app"},
                                          {"rexnew.dll", "", "only in the new release"},
                                          {"rexsame.dll", "the same in both", "the same in both"}};
static std::string CutSums() {
  std::string t;
  for (const CutFile& f : kCut) t += HashBytes(f.now) + "  " + f.name + "\n";
  return t;
}
static fs::path CutStaging(const fs::path& d) { return d / up::kStagingName / "unpacked"; }
static void MakeCut(const fs::path& d) {
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(CutStaging(d), ec);
  for (const CutFile& f : kCut) {
    if (!f.was.empty()) Write(d / f.name, f.was);
    Write(CutStaging(d) / f.name, f.now);
  }
  Write(CutStaging(d) / up::kSumsName, CutSums());
  Write(d / up::kSumsName, "the old release's sums\n");
  Write(d / "dead_or_alive_4.toml", "vsync = true\n");
}
static std::string OrNothing(const fs::path& p) {
  std::string bytes;
  return Read(p, &bytes) ? bytes : std::string();
}
// "old", "new", or the files of a mix.
static std::string WhichSet(const fs::path& d) {
  bool all_old = true, all_new = true;
  std::string mix;
  for (const CutFile& f : kCut) {
    const std::string now = OrNothing(d / f.name);
    all_old = all_old && now == f.was;
    all_new = all_new && now == f.now;
    mix += std::string(f.name) + "=[" + now + "] ";
  }
  return all_old ? "old" : all_new ? "new" : "mix: " + mix;
}

static int g_stop_at = 0;
static int g_step = 0;
static void StopAtStep(const char*, const fs::path&) {
  if (++g_step == g_stop_at) std::_Exit(77);
}
static int RunChild(const std::string& what, const fs::path& d, bool links, const std::string& suffix, int stop_at) {
  up::SetNoHardLinksForTest(!links);
  g_stop_at = stop_at;
  doa4::durable::SetTraceForTest(StopAtStep);
  if (what == "swap") {
    const std::string why = up::VerifyAndSwap(d, CutStaging(d), CutSums(), -1, suffix, up::Platform::kWindows);
    if (!why.empty()) std::printf("  child: %s\n", why.c_str());
    return why.empty() ? 0 : 3;
  }
  up::CleanUpAtStart(d, true, up::Platform::kWindows);
  return 0;
}

static std::string g_exe;
static bool StoppedChild(const char* what, const fs::path& d, bool links, const char* suffix, int stop_at) {
#if defined(_WIN32)
  std::wstring cmd = L"\"" + fs::path(g_exe).wstring() + L"\" --child " + fs::path(what).wstring() + L" \"" +
                     d.wstring() + L"\" " + (links ? L"1 " : L"0 ") + fs::path(suffix).wstring() + L" " +
                     std::to_wstring(stop_at);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  DWORD code = 0;
  if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    CHECK(!"the child did not start");
    return false;
  }
  WaitForSingleObject(pi.hProcess, INFINITE);
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
#else
  const pid_t pid = fork();
  if (pid == 0) std::_Exit(RunChild(what, d, links, suffix, stop_at));
  int status = 0;
  waitpid(pid, &status, 0);
  const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif
  CHECK(code == 77 || code == 0);
  return code == 77;
}

// What must be true after a start has dealt with the folder, whatever happened before it.
static void ExpectOneSet(const char* what, int n, const fs::path& d, const char* suffix, const up::StartCleanUp& r) {
  const std::string set = WhichSet(d);
  if (set != "old" && set != "new") std::printf("  %s, cut at step %d: %s\n", what, n, set.c_str());
  CHECK(set == "old" || set == "new");
  CHECK(r.complete);
  CHECK(!Exists(d / up::kStagingName) && !Exists(d / "update_swap.txt"));
  CHECK(Holds(d / "dead_or_alive_4.toml", "vsync = true\n"));
  for (const CutFile& f : kCut) {
    // the new set can be undone by hand; the old one leaves nothing behind that would stop the next update
    const bool changed = set == "new" && !f.was.empty() && f.was != f.now;
    CHECK(OrNothing(d / (std::string(f.name) + suffix)) == (changed ? f.was : std::string()));
  }
  const auto before = Snapshot(d);
  const up::StartCleanUp again = up::CleanUpAtStart(d, true, up::Platform::kWindows);
  CHECK(!again.relaunch && again.complete);
  CHECK(Snapshot(d) == before);
}

static void TestSwapCutAtEveryStep() {
  const fs::path d = NewDir("swap_cut");
  for (const bool links : {true, false}) {
    for (const char* suffix : {".old", ".dev"}) {
      const std::string what = std::string(links ? "hard links, " : "no hard links, ") + suffix;
      int cuts = 0, no_exe = 0, no_exe_repair = 0, ended_old = 0, ended_new = 0;
      for (int n = 1; n < 200; ++n) {
        MakeCut(d);
        const bool stopped = StoppedChild("swap", d, links, suffix, n);
        const bool swap_left_exe = Exists(d / "dead_or_alive_4.exe");
        bool startable = swap_left_exe;
        // (the repair's own cuts: once is enough for the two kinds of backup name)
        const bool cut_repair = std::string(suffix) == ".old";
        for (int m = 1; cut_repair && stopped && startable && m < 100 && StoppedChild("start", d, links, suffix, m); ++m) {
          startable = Exists(d / "dead_or_alive_4.exe");
        }
        if (!startable) {  // nobody can start the game: the old exe is there under its other name
          (swap_left_exe ? no_exe_repair : no_exe)++;
          ++cuts;
          CHECK(Holds(d / (std::string("dead_or_alive_4.exe") + suffix), "old exe"));
          continue;
        }
        const std::string before = WhichSet(d);
        up::SetNoHardLinksForTest(!links);
        const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
        CHECK(r.relaunch == (WhichSet(d) != before));
        ExpectOneSet(what.c_str(), n, d, suffix, r);
        (WhichSet(d) == "old" ? ended_old : ended_new)++;
        up::SetNoHardLinksForTest(false);
        if (!stopped) {
          CHECK(WhichSet(d) == "new" && !r.relaunch);
          break;
        }
        ++cuts;
      }
      std::printf("  %s: %d cuts, %d ended old, %d ended new, %d + %d (repair) without an exe\n", what.c_str(), cuts,
                  ended_old, ended_new, no_exe, no_exe_repair);
      CHECK(cuts >= 15 && ended_old >= 5 && ended_new >= 5);
      // without hard links there is the one moment between the exe's two renames
      CHECK(no_exe == (links ? 0 : 1));
      CHECK(!links || no_exe_repair == 0);
    }
  }
}

// What a kill cannot show: a new file whose bytes never reached the disk. So the order of the steps is checked too.
static std::vector<std::string> g_order;
static void TestSwapOrder() {
  const fs::path d = NewDir("swap_order");
  MakeCut(d);
  g_order.clear();
  doa4::durable::SetTraceForTest([](const char* step, const fs::path& p) {
    g_order.push_back(std::string(step) + " " + p.filename().string());
  });
  CHECK_EQ(up::VerifyAndSwap(d, CutStaging(d), CutSums(), -1, ".old", up::Platform::kWindows), "");
  doa4::durable::SetTraceForTest(nullptr);
  const auto at = [](const std::string& step) {
    return size_t(std::find(g_order.begin(), g_order.end(), step) - g_order.begin());
  };
  const size_t note = at("rename update_swap.txt");
  const size_t exe = at("rename dead_or_alive_4.exe");
  CHECK(note < g_order.size() && exe < g_order.size());
  for (const CutFile& f : kCut) CHECK(at(std::string("flush ") + f.name) < note);
  CHECK(at("flush SHA256SUMS.txt") < note);
  for (const char* f : {"SDL3.dll", "rexapp.dll"}) {
    CHECK(at(std::string("keep ") + f + ".old") > note && at(std::string("keep ") + f + ".old") < g_order.size());
    CHECK(at(std::string("rename ") + f) < exe);  // the exe is the last file to change
  }
  CHECK(at("keep dead_or_alive_4.exe.old") < at("rename SDL3.dll"));  // every old file is kept before the first one changes
  CHECK(at("rename rexnew.dll") < exe);
  CHECK(at("rename rexsame.dll") == g_order.size());  // a file that is the same in both is left alone
  CHECK(exe < at("remove update_swap.txt") && at("remove update_swap.txt") < g_order.size());
}

// ---- 18: what 0.4.46 and older leave: 2N renames in the order of the list (the exe first), and no note ----
static void OlderSwapUntil(const fs::path& d, int renames) {
  std::error_code ec;
  for (int step = 0; step < renames; ++step) {
    const CutFile& f = kCut[size_t(step / 2)];
    if (step % 2 == 0) {
      if (!f.was.empty()) fs::rename(d / f.name, d / (std::string(f.name) + ".old"), ec);
    } else {
      fs::rename(CutStaging(d) / f.name, d / f.name, ec);
    }
    CHECK(!ec);
  }
}
static void TestOlderSwapCut() {
  const int last = 2 * int(kCut.size());
  for (int k = 0; k <= last; ++k) {
    if (k == 1) continue;  // the exe is away: nothing of ours can run
    {
      const fs::path d = NewDir("older_cut");
      MakeCut(d);
      OlderSwapUntil(d, k);
      const std::string before = WhichSet(d);
      const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
      CHECK_EQ(WhichSet(d), k == 0 ? "old" : "new");
      CHECK(r.complete && r.relaunch == (WhichSet(d) != before));
      CHECK(!Exists(d / up::kStagingName) && !Exists(d / "update_swap.txt"));
      CHECK(Holds(d / up::kSumsName, k == 0 ? std::string("the old release's sums\n") : CutSums()));
      if (k != 0) {
        for (const char* f : {"dead_or_alive_4.exe", "SDL3.dll", "rexapp.dll"}) CHECK(Exists(d / (std::string(f) + ".old")));
      }
    }
    if (k >= 2 && k < last - 1) {  // it did not flush what it unpacked: the power cut took the bytes of a file still to be placed
      const fs::path d = NewDir("older_cut_zeros");
      MakeCut(d);
      OlderSwapUntil(d, k);
      Write(CutStaging(d) / kCut.back().name, std::string(16, '\0'));
      Write(d / kCut.back().name, "an older one");  // so that the new release's copy is needed
      const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
      CHECK(r.complete && r.relaunch);
      for (const CutFile& f : kCut) {
        // a file the old release did not have may stay, nothing loads it
        if (!f.was.empty() && f.was != f.now) CHECK_EQ(OrNothing(d / f.name), f.was);
      }
      CHECK(Holds(d / kCut.back().name, "an older one"));
      CHECK(!Exists(d / up::kStagingName) && !Exists(d / "update_swap.txt"));
    }
  }
  {  // neither set can be completed: nothing is deleted, nothing is started again (no loop), the log says it
    const fs::path d = NewDir("older_cut_lost");
    MakeCut(d);
    OlderSwapUntil(d, 4);
    Write(CutStaging(d) / "rexapp.dll", "zeros");
    std::error_code ec;
    fs::remove(d / "rexapp.dll", ec);
    const std::string exe = OrNothing(d / "dead_or_alive_4.exe");
    const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
    CHECK(!r.complete && !r.relaunch && !r.notes.empty());
    CHECK(OrNothing(d / "dead_or_alive_4.exe") == exe && Exists(d / "dead_or_alive_4.exe.old"));
    CHECK(Exists(CutStaging(d) / "rexnew.dll"));
  }
  {  // the player installs a release by hand over such a folder: theirs counts, the cut-off update is forgotten
    const fs::path d = NewDir("older_reinstalled");
    MakeCut(d);
    OlderSwapUntil(d, 4);
    std::string sums;
    for (const CutFile& f : kCut) {
      Write(d / f.name, std::string("by hand: ") + f.name);
      sums += HashBytes(std::string("by hand: ") + f.name) + "  " + f.name + "\n";
    }
    Write(d / up::kSumsName, sums);
    Write(d / "update_swap.txt", "doa4 swap 1\n.old\nupdate_new/unpacked\n" + HashBytes("new app") + "\t" +
                                     HashBytes("old app") + "\trexapp.dll\n");
    const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
    CHECK(r.complete && !r.relaunch);
    for (const CutFile& f : kCut) CHECK_EQ(OrNothing(d / f.name), std::string("by hand: ") + f.name);
    CHECK(!Exists(d / up::kStagingName) && !Exists(d / "update_swap.txt"));
  }
  {  // its download was cut off, nothing was renamed: dropped as before
    const fs::path d = NewDir("older_download");
    MakeCut(d);
    std::error_code ec;
    fs::remove(CutStaging(d) / "rexapp.dll", ec);
    const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
    CHECK_EQ(WhichSet(d), "old");
    CHECK(r.complete && !r.relaunch && !Exists(d / up::kStagingName));
  }
}

// ---- 19: the .old files wait for the new version's title ----
static void TestOldFilesWaitForTheTitle() {
  up::ResetForTest();
  const auto count_old = [](const fs::path& d) {
    int n = 0;
    for (const auto& kv : Snapshot(d)) n += kv.first.size() > 4 && kv.first.compare(kv.first.size() - 4, 4, ".old") == 0;
    return n;
  };
  const fs::path d = NewDir("title");
  MakeCut(d);
  CHECK(up::CleanUpAtStart(d, true, up::Platform::kWindows).complete);  // the old version's start: no .old file
  MakeCut(d);
  CHECK_EQ(up::VerifyAndSwap(d, CutStaging(d), CutSums(), -1, ".old", up::Platform::kWindows), "");
  CHECK(count_old(d) == 3);
  up::TitleReached(d);  // the old version, back at its title after it swapped the new one in: not the new one's proof
  CHECK(count_old(d) == 3);
  Write(d / "rexapp.dll.dev", "a self-built one");
  CHECK(!up::CleanUpAtStart(d, true, up::Platform::kWindows).relaunch);  // the new version starts...
  CHECK(count_old(d) == 3);                                              // ... and may still die before its title
  up::TitleReached(d);
  CHECK(count_old(d) == 0);
  CHECK(Holds(d / "rexapp.dll.dev", "a self-built one"));
  CHECK_EQ(WhichSet(d), "new");
  up::ResetForTest();
  {  // .old files of an earlier update were there at start, but then this process installed the next one: the .old files
     // are now its own, and the newest version has still to prove itself
    FakeHttp h;
    Serve(h);
    const fs::path g = GameDir("title_two_updates");
    Write(WithSuffix(g, 1, ".old"), "of the update before");
    up::CleanUpAtStart(g, true, up::Platform::kWindows);
    CHECK(up::CheckAndUpdate(up::Request{}, MakeEnv(h, g, "netplay-v1.0.5")).ok);
    up::TitleReached(g);
    for (int i = 0; i < 3; ++i) CHECK(Holds(WithSuffix(g, i, ".old"), kOld[i]));
    up::ResetForTest();
  }
}

// The swap went wrong and could not be undone either (the note is still there), and the player presses Check for Updates
// again before the game has been restarted: the folder is put right first, whatever becomes of the new download.
static void TestCheckAgainRepairsFirst() {
  up::ResetForTest();
  const fs::path d = NewDir("check_again");
  int mixed = 0;
  for (int n = 1; n < 100; ++n) {
    MakeCut(d);
    if (!StoppedChild("swap", d, true, ".old", n)) break;
    mixed += WhichSet(d).starts_with("mix");
    FakeHttp h;
    Serve(h);
    h.bodies.erase(Url(kTestFiles[1]));  // the second file does not arrive
    CHECK(!up::CheckAndUpdate(up::Request{}, MakeEnv(h, d, "netplay-v1.0.5")).ok);
    CHECK(h.asked.size() == 4);
    const std::string set = WhichSet(d);
    CHECK(set == "old" || set == "new");
    CHECK(!Exists(d / "update_swap.txt"));
  }
  CHECK(mixed > 0);
  up::ResetForTest();
}

// ---- 20: two copies of the game in one folder (a normal test set-up) ----
static void TestSecondCopyLeavesTheUpdateAlone() {
  up::ResetForTest();
  FakeHttp h;
  Serve(h);
  const fs::path d = GameDir("two_copies");
  Write(WithSuffix(d, 0, ".old"), "of the update before");
  up::CleanUpAtStart(d, true, up::Platform::kWindows);
  int seen = 0;
  up::Env env = MakeEnv(h, d, "netplay-v1.0.5");
  env.get = [&](const std::string& url, bool api, const up::Sink& sink, std::string* error) {
    if (url == Url(kTestFiles[2])) {  // two files are down, the third is on its way: the second copy starts now
      ++seen;
      const auto before = Snapshot(d);
      CHECK(Holds(d / up::kStagingName / kTestFiles[1], "abc"));
      const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
      CHECK(r.complete && !r.relaunch && r.notes.size() == 1);
      up::TitleReached(d);  // and it reaches its title
      FakeHttp other;
      Serve(other);
      const up::Result second = up::CheckAndUpdate(up::Request{}, MakeEnv(other, d, "netplay-v1.0.5"));  // and updates too
      CHECK(!second.ok && second.message.find("another copy of the game") != std::string::npos);
      CHECK(other.asked.size() == 1);  // the list of releases only
      const auto after = Snapshot(d);
      CHECK(after == before);
      if (after != before) std::printf("  before: %s\n  after:  %s\n", Describe(before).c_str(), Describe(after).c_str());
    }
    return h.Get(url, api, sink, error);
  };
  const up::Result r = up::CheckAndUpdate(up::Request{}, env);
  CHECK(seen == 1);
  CHECK(r.ok);
  if (!r.ok) std::printf("  %s\n", r.message.c_str());
  for (int i = 0; i < 3; ++i) CHECK(Holds(d / kTestFiles[i], "abc") && Holds(WithSuffix(d, i, ".old"), kOld[i]));
  CHECK(!Exists(d / "update_new.lock"));
  up::ResetForTest();
  // the file a power cut leaves behind is nobody's lock
  Write(d / "update_new.lock", "");
  std::error_code ec;
  fs::create_directories(d / up::kStagingName, ec);
  CHECK(up::CleanUpAtStart(d, true, up::Platform::kWindows).notes.empty() && !Exists(d / up::kStagingName));
  up::TitleReached(d);
  CHECK(!Exists(WithSuffix(d, 0, ".old")));
  up::ResetForTest();
}

// ---- 21: a repair that does not understand what it sees changes nothing ----

// The swap in this process, left right after `step` as a kill would leave it.
static std::string g_cut_at;
static void CutAt(const fs::path& d, const std::string& step) {
  g_cut_at = step;
  bool cut = false;
  doa4::durable::SetTraceForTest([](const char* s, const fs::path& p) {
    if (std::string(s) + " " + p.filename().string() == g_cut_at) throw 1;
  });
  try {
    (void)up::VerifyAndSwap(d, CutStaging(d), CutSums(), -1, ".old", up::Platform::kWindows);
  } catch (int) {
    cut = true;
  }
  doa4::durable::SetTraceForTest(nullptr);
  CHECK(cut);
}
// The folder without the updater's own note and download.
static std::map<std::string, std::string> PlayersFiles(const fs::path& d) {
  auto files = Snapshot(d);
  std::erase_if(files, [](const auto& kv) { return kv.first.starts_with("update_"); });
  return files;
}
// The start left every file as it was, and forgot the update that was cut off.
static void ExpectLeftAlone(const char* what, const fs::path& d, const std::map<std::string, std::string>& before) {
  const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
  CHECK(r.complete && !r.relaunch && !r.later);
  CHECK(r.notes.size() == 1 && r.notes[0].find("if the game does not work, install it again from the GitHub Releases page") !=
                                   std::string::npos);
  const auto after = PlayersFiles(d);
  CHECK(after == before);
  if (after != before)
    std::printf("  %s\n  before: %s\n  after:  %s\n", what, Describe(before).c_str(), Describe(after).c_str());
  CHECK(!Exists(d / up::kStagingName) && !Exists(d / "update_swap.txt"));
}

static void TestHandInstallAfterCut() {
  std::error_code ec;
  for (const bool in_place : {true, false}) {  // Explorer writes into the old file (and its .old), 7-Zip makes a new one
    for (const bool download_gone : {true, false}) {
      for (const std::string what : {"his own exe", "a newer release", "a newer release, one file missing", "one dll"}) {
        const fs::path d = NewDir("hand_install");
        MakeCut(d);
        CutAt(d, "rename rexapp.dll");
        for (const CutFile& f : kCut) {
          const std::string name = f.name;
          if (what == "his own exe" && name != "dead_or_alive_4.exe") continue;
          if (what == "one dll" && name != "SDL3.dll") continue;
          if (!in_place) fs::remove(d / name, ec);
          Write(d / name, "by hand: " + name);
        }
        if (what == "a newer release, one file missing") fs::remove(d / "SDL3.dll", ec);
        if (download_gone) fs::remove_all(d / up::kStagingName, ec);
        ExpectLeftAlone(what.c_str(), d, PlayersFiles(d));
      }
    }
  }
}

// The new version is in place, and one of its files is lost afterwards (a virus scanner's quarantine). The kept old files
// could give a complete old version, but that would put an older exe over the newer one the player has.
static void TestFileLostAfterInstall() {
  std::error_code ec;
  for (const bool by_hand : {false, true}) {
    for (const bool download_gone : {false, true}) {
      const fs::path d = NewDir("file_lost");
      MakeCut(d);
      CutAt(d, by_hand ? "rename SDL3.dll" : "rename dead_or_alive_4.exe");
      if (by_hand) {  // the same new release, unpacked over the folder
        for (const CutFile& f : kCut) {
          fs::remove(d / f.name, ec);
          Write(d / f.name, f.now);
        }
      }
      fs::remove(d / "rexapp.dll", ec);
      if (download_gone) fs::remove_all(d / up::kStagingName, ec);
      if (by_hand && !download_gone) {  // its new copy is still in the download: it is put in place
        const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
        CHECK(r.complete && r.relaunch);
        CHECK_EQ(WhichSet(d), "new");
      } else {
        ExpectLeftAlone("one file lost", d, PlayersFiles(d));
        CHECK(Holds(d / "dead_or_alive_4.exe", "new exe"));
      }
    }
  }
  {  // the control: an old file is still in place, so the folder is half way, and the old version is completed
    const fs::path d = NewDir("file_lost_half_way");
    MakeCut(d);
    CutAt(d, "rename SDL3.dll");
    fs::remove(d / "rexapp.dll", ec);
    fs::remove_all(d / up::kStagingName, ec);
    const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
    CHECK(r.complete && r.relaunch);
    CHECK_EQ(WhichSet(d), "old");
  }
}

// An updater up to 0.4.46 did not flush: a power cut may leave garbage under a new file's name. That is undone from the
// .old files, also when the repair itself is cut off and the next start goes on with it.
static void TestOlderSwapGarbageIsUndone() {
  int cuts = 0;
  for (int m = 1; m < 100; ++m) {
    const fs::path d = NewDir("older_garbage");
    MakeCut(d);
    OlderSwapUntil(d, 6);
    Write(d / "SDL3.dll", std::string(16, '\0'));
    const bool stopped = StoppedChild("start", d, true, ".old", m);
    const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
    CHECK(r.complete && !r.later);
    CHECK_EQ(WhichSet(d), "old");
    CHECK(!Exists(d / up::kStagingName) && !Exists(d / "update_swap.txt"));
    if (!stopped) break;
    ++cuts;
  }
  CHECK(cuts >= 8);
}

// The undo of an older updater's swap is cut off when the old exe is back. That exe is 0.4.46: it does not know the note,
// removes the .old files and the download, updates to a newer release, and is cut off again. The note tells nothing then.
static void TestNoteFromBeforeAnotherOlderSwap() {
  const auto newer = [](const CutFile& f) { return "newer " + f.now; };
  for (const bool broken_download : {false, true}) {
    for (int k = 2; k <= 2 * int(kCut.size()) - 2; ++k) {
      const fs::path d = NewDir("old_note");
      MakeCut(d);
      OlderSwapUntil(d, 4);
      Write(CutStaging(d) / "rexapp.dll", std::string(16, 'x'));  // so that it is undone
      bool cut = false;
      doa4::durable::SetTraceForTest([](const char* s, const fs::path& p) {
        if (std::string(s) == "rename" && p.filename() == "dead_or_alive_4.exe") throw 1;
      });
      try {
        up::CleanUpAtStart(d, true, up::Platform::kWindows);
      } catch (int) {
        cut = true;
      }
      doa4::durable::SetTraceForTest(nullptr);
      CHECK(cut && Exists(d / "update_swap.txt") && Holds(d / "dead_or_alive_4.exe", "old exe"));
      std::error_code ec;
      up::DeleteOldFiles(d);  // the start of 0.4.46
      fs::remove_all(d / up::kStagingName, ec);
      fs::create_directories(CutStaging(d), ec);
      std::string sums;
      for (const CutFile& f : kCut) {
        Write(CutStaging(d) / f.name, newer(f));
        sums += HashBytes(newer(f)) + "  " + f.name + "\n";
      }
      Write(CutStaging(d) / up::kSumsName, sums);
      OlderSwapUntil(d, k);
      if (broken_download) {
        if (!Exists(CutStaging(d) / "rexsame.dll")) continue;
        Write(CutStaging(d) / "rexsame.dll", std::string(16, 'x'));
      }
      const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
      CHECK(r.complete && r.relaunch && !r.later);
      for (const CutFile& f : kCut) {
        if (broken_download && f.was.empty()) continue;  // may stay, the old release does not load it
        CHECK_EQ(OrNothing(d / f.name), broken_download ? f.was : newer(f));
      }
      CHECK(!Exists(d / up::kStagingName) && !Exists(d / "update_swap.txt"));
    }
  }
}

#if defined(_WIN32)
// Another program has the file open; `share` 0: it cannot even be read, FILE_SHARE_READ: it cannot be renamed or replaced.
class Held {
 public:
  Held(const fs::path& p, DWORD share) : h_(CreateFileW(p.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, 0, nullptr)) {
    CHECK(h_ != INVALID_HANDLE_VALUE);
  }
  ~Held() { CloseHandle(h_); }
  Held(const Held&) = delete;
  Held& operator=(const Held&) = delete;

 private:
  HANDLE h_;
};
static std::thread HoldFor(const fs::path& p, DWORD share, DWORD ms) {
  auto held = std::make_unique<Held>(p, share);
  return std::thread([held = std::move(held), ms]() mutable {
    Sleep(ms);
    held.reset();
  });
}

static void TestUnreadableFileChangesNothing() {
  up::ResetForTest();
  up::SetReadPatienceForTest(100);
  const auto expect_later = [](const char* what, const fs::path& d, const fs::path& held) {
    const auto before = Snapshot(d);
    {
      const Held h(held, 0);
      const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
      CHECK(r.later && r.complete && !r.relaunch && !r.notes.empty());
      up::TitleReached(d);  // the old files are still needed
    }
    const auto after = Snapshot(d);
    CHECK(after == before);
    if (after != before)
      std::printf("  %s, %s held\n  before: %s\n  after:  %s\n", what, held.filename().string().c_str(),
                  Describe(before).c_str(), Describe(after).c_str());
  };
  for (const char* cut : {"rename rexapp.dll", "rename dead_or_alive_4.exe"}) {
    for (const char* held : {"SDL3.dll", "rexsame.dll", "update_swap.txt"}) {
      const fs::path d = NewDir("held");
      MakeCut(d);
      CutAt(d, cut);
      expect_later(cut, d, d / held);
      const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);  // the next start can read it
      CHECK(!r.later);
      ExpectOneSet(cut, 0, d, ".old", r);
      up::ResetForTest();
    }
  }
  // what 0.4.46 and older leave: no note
  for (const char* held : {"SDL3.dll", "SDL3.dll.old", "update_new/unpacked/SHA256SUMS.txt"}) {
    const fs::path d = NewDir("held_older");
    MakeCut(d);
    OlderSwapUntil(d, 4);
    expect_later("older", d, d / held);
    CHECK(up::CleanUpAtStart(d, true, up::Platform::kWindows).complete);
    CHECK_EQ(WhichSet(d), "new");
    up::ResetForTest();
  }
  {  // neither way can be judged while the download and the .old file are held
    const fs::path d = NewDir("held_both");
    MakeCut(d);
    CutAt(d, "rename SDL3.dll");
    const Held h(CutStaging(d) / "rexapp.dll", 0);
    expect_later("both", d, d / "SDL3.dll.old");
  }
  up::SetReadPatienceForTest(3000);
  {  // a scanner that lets go after a moment: the same start repairs
    const fs::path d = NewDir("held_moment");
    MakeCut(d);
    CutAt(d, "rename rexapp.dll");
    std::thread scan = HoldFor(d / "SDL3.dll", 0, 400);
    const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
    scan.join();
    CHECK(r.relaunch && !r.later);
    ExpectOneSet("held for a moment", 0, d, ".old", r);
  }
  up::ResetForTest();
}

// The repair could read every file at first. Then it cannot replace the exe, and by now another program has opened a file so
// that it cannot be read, though it could be renamed: nobody knows what it is, so nothing is undone either.
static void TestNoUndoWhileAFileCannotBeRead() {
  static fs::path d;
  static std::vector<std::unique_ptr<Held>> held;
  up::ResetForTest();
  up::SetReadPatienceForTest(100);
  d = NewDir("undo_unread");
  MakeCut(d);
  CutAt(d, "rename SDL3.dll");
  doa4::durable::SetTraceForTest([](const char* s, const fs::path& p) {
    if (std::string(s) != "rename" || p != d / "rexapp.dll" || !held.empty()) return;
    held.push_back(std::make_unique<Held>(d / "dead_or_alive_4.exe", FILE_SHARE_READ));
    held.push_back(std::make_unique<Held>(d / "SDL3.dll", FILE_SHARE_WRITE | FILE_SHARE_DELETE));
  });
  const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
  doa4::durable::SetTraceForTest(nullptr);
  CHECK(held.size() == 2);
  held.clear();
  CHECK(r.later && r.complete && !r.relaunch);
  CHECK(Holds(d / "SDL3.dll", "new sdl") && Holds(d / "SDL3.dll.old", "old sdl"));
  CHECK(Exists(d / "update_swap.txt") && Exists(CutStaging(d) / up::kSumsName));
  up::SetReadPatienceForTest(3000);
  const up::StartCleanUp next = up::CleanUpAtStart(d, true, up::Platform::kWindows);
  CHECK(next.relaunch);
  ExpectOneSet("undo while unread", 0, d, ".old", next);
  CHECK_EQ(WhichSet(d), "new");
  up::ResetForTest();
}

// The undo puts the exe back last. When a file before it cannot be put back, the exe stays the new one: an old exe up to
// 0.4.46 would delete the .old files at its start, and with them the only way back.
static void TestUndoStopsAtTheFirstFailure() {
  const fs::path d = NewDir("undo_stops");
  MakeCut(d);
  OlderSwapUntil(d, 6);
  Write(CutStaging(d) / "rexnew.dll", std::string(16, '\0'));  // so that the new version cannot be completed
  {
    const Held h(d / "SDL3.dll", FILE_SHARE_READ);
    const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
    CHECK(!r.complete && !r.relaunch && !r.later && !r.notes.empty());
  }
  for (const CutFile& f : kCut) {
    if (f.was.empty() || f.was == f.now) continue;
    CHECK_EQ(OrNothing(d / f.name), f.now);
    CHECK_EQ(OrNothing(d / (std::string(f.name) + ".old")), f.was);
  }
  CHECK(Exists(d / "update_swap.txt") && Exists(CutStaging(d) / up::kSumsName));
  const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
  CHECK(r.complete && r.relaunch);
  CHECK_EQ(WhichSet(d), "old");
}

// The note is removed like the files are renamed: with patience.
static void TestNoteHeldForAMoment() {
  static fs::path note;
  static std::thread scan;
  const fs::path d = NewDir("note_held");
  MakeCut(d);
  note = d / "update_swap.txt";
  doa4::durable::SetTraceForTest([](const char* s, const fs::path& p) {
    if (std::string(s) == "rename" && p.filename() == "dead_or_alive_4.exe") scan = HoldFor(note, FILE_SHARE_READ, 400);
  });
  CHECK_EQ(up::VerifyAndSwap(d, CutStaging(d), CutSums(), -1, ".old", up::Platform::kWindows), "");
  doa4::durable::SetTraceForTest(nullptr);
  CHECK(scan.joinable());
  if (scan.joinable()) scan.join();
  CHECK(!Exists(note));
}
#endif

// "Check for Updates" in a folder where a swap was cut off and cannot be repaired now: the update stops before the download,
// and nothing is touched, above all not the .old files and the first download.
static void TestCheckAgainStopsWhenNotRepaired() {
  const auto press = [](const char* what, const fs::path& d, const std::function<up::Result(const up::Env&)>& check) {
    FakeHttp h;
    Serve(h);
    const auto before = Snapshot(d);
    const up::Result r = check(MakeEnv(h, d, "netplay-v1.0.5"));
    CHECK(!r.ok && r.message.find("an earlier update was cut off") != std::string::npos);
    CHECK(h.asked.size() == 1);  // the list of releases only
    const auto after = Snapshot(d);
    CHECK(after == before);
    if (after != before)
      std::printf("  %s: %s\n  before: %s\n  after:  %s\n", what, r.message.c_str(), Describe(before).c_str(),
                  Describe(after).c_str());
  };
  up::ResetForTest();
  {  // neither version can be completed
    const fs::path d = NewDir("again_lost");
    MakeCut(d);
    CutAt(d, "rename SDL3.dll");
    Write(d / "SDL3.dll.old", "broken");
    Write(CutStaging(d) / "rexapp.dll", "broken");
    press("lost", d, [](const up::Env& env) { return up::CheckAndUpdate(up::Request{}, env); });
  }
#if defined(_WIN32)
  up::SetReadPatienceForTest(100);
  for (const bool older : {false, true}) {  // (older: no note, only the download tells)
    const fs::path d = NewDir("again_held");
    MakeCut(d);
    if (older) {
      OlderSwapUntil(d, 4);
    } else {
      CutAt(d, "rename rexapp.dll");
    }
    press("held", d, [&](const up::Env& env) {
      const Held h(d / "SDL3.dll", 0);
      return up::CheckAndUpdate(up::Request{}, env);
    });
  }
  up::SetReadPatienceForTest(3000);
#endif
  up::ResetForTest();
}

// The .old files of the update before go only when the new one is really swapped in.
static void TestOldFilesStayWhenTheSwapIsNotAsked() {
  up::ResetForTest();
  FakeHttp h;
  Serve(h);
  const fs::path d = GameDir("old_stay");
  for (int i = 0; i < 3; ++i) Write(WithSuffix(d, i, ".old"), "of the update before");
  const auto before = Snapshot(d);
  up::Request q;
  q.may_swap = [] { return false; };  // the player joined a match during the download
  const up::Result r = up::CheckAndUpdate(q, MakeEnv(h, d, "netplay-v1.0.5"));
  CHECK(!r.ok && r.message.find("online play started") != std::string::npos);
  CHECK(Snapshot(d) == before);
  up::ResetForTest();
}

// A .old file is put back only when it is the file that was there before the update: one that something else has changed
// since then (it is the only copy left once the new file is in place) must not become a game file.
static void TestBrokenOldFileIsNotPutBack() {
  for (const char* broken : {"SDL3.dll.old", "rexapp.dll.old"}) {
    const fs::path d = NewDir("broken_old");
    MakeCut(d);
    CutAt(d, "rename rexapp.dll");
    std::error_code ec;
    fs::remove_all(d / up::kStagingName, ec);  // so that the new version cannot be completed either
    Write(d / broken, std::string(16, '\0'));
    const auto before = Snapshot(d);
    const up::StartCleanUp r = up::CleanUpAtStart(d, true, up::Platform::kWindows);
    CHECK(!r.complete && !r.relaunch && !r.later && !r.notes.empty());
    CHECK(Snapshot(d) == before);
  }
}

#if defined(_WIN32)
// The swap fails half way, and what it did cannot be undone either: the note and the download stay, and the next start,
// when nobody holds the files any more, ends with one version.
static void TestNoteStaysWhenTheUndoFails() {
  static fs::path d;
  static std::vector<std::unique_ptr<Held>> held;
  up::ResetForTest();
  FakeHttp h;
  Serve(h);
  d = GameDir("undo_fails");
  doa4::durable::SetTraceForTest([](const char* s, const fs::path& p) {
    if (std::string(s) != "rename" || p != d / kTestFiles[1] || !held.empty()) return;
    for (const int i : {1, 2}) held.push_back(std::make_unique<Held>(d / kTestFiles[i], FILE_SHARE_READ));
  });
  const up::Result r = up::CheckAndUpdate(up::Request{}, MakeEnv(h, d, "netplay-v1.0.5"));
  doa4::durable::SetTraceForTest(nullptr);
  CHECK(held.size() == 2);
  held.clear();
  CHECK(!r.ok && r.message.find("failed too") != std::string::npos && !up::RestartPending());
  CHECK(Holds(d / kTestFiles[1], "abc") && Holds(d / kTestFiles[2], kOld[2]));
  CHECK(Exists(d / "update_swap.txt") && Exists(d / up::kStagingName));
  up::ResetForTest();
  CHECK(up::CleanUpAtStart(d, true, up::Platform::kWindows).complete);
  int now = 0, was = 0;
  for (int i = 0; i < 3; ++i) {
    now += Holds(d / kTestFiles[i], "abc");
    was += Holds(d / kTestFiles[i], kOld[i]);
  }
  CHECK(now == 3 || was == 3);
  CHECK(!Exists(d / "update_swap.txt") && !Exists(d / up::kStagingName));
  up::ResetForTest();
}
#endif

// The repository's root: works whether __FILE__ is absolute (Windows .bat) or repo-relative (POSIX runner, cwd tests/host).
static fs::path RepoRoot() {
  const fs::path file(__FILE__);
  return file.is_absolute() ? file.parent_path().parent_path().parent_path() : fs::path("..") / "..";
}

// The app side, read from the source: the repair comes before anything else at start, and the title deletes the .old files.
static void TestAppRepairsFirst() {
  const std::string app = OrNothing(RepoRoot() / "src" / "dead_or_alive_4_app.h");
  const size_t configure = app.find("OnConfigure(rex::SettingsRegistry& settings) override {");
  const size_t wait = app.find("doa4_wait_for_previous_instance();", configure);
  const size_t clean = app.find("doa4::updater::CleanUpAtStart(", configure);
  const size_t again = app.find("if (update_start_.relaunch) StartAgainAfterRepair();", configure);
  const size_t read = app.find("RepairConfigAtStart(ConfigPath())", configure);
  CHECK(configure != std::string::npos && again != std::string::npos && read != std::string::npos);
  CHECK(wait < clean && clean < again && again < read);
  CHECK(app.find("doa4::updater::StartTitleReached()") > app.find("void PollUpdateNotice() {"));
  CHECK(app.find("doa4::updater::StartTitleReached()") != std::string::npos);
  CHECK(app.find("updater::DeleteOldFiles(") == std::string::npos);
}

int main(int argc, char** argv) {
#if defined(_WIN32)
  if (int count = 0; wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count)) {
    if (count == 7 && fs::path(args[1]) == "--child") {
      return RunChild(fs::path(args[2]).string(), args[3], fs::path(args[4]) == "1", fs::path(args[5]).string(),
                      _wtoi(args[6]));
    }
    LocalFree(args);
  }
#endif
  g_exe = argc > 0 ? argv[0] : "";
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  std::error_code ec;
  const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
  const fs::path temp = fs::temp_directory_path(ec);
  if (ec || temp.empty()) {  // never fall back to a relative root in the working directory
    std::printf("FAILED: no temp folder (%s); nothing was created\n", ec ? ec.message().c_str() : "an empty path");
    return 1;
  }
  g_root = temp / ("doa4_updater_refusal_" + std::to_string(stamp));
  fs::create_directories(g_root, ec);
  CHECK(!ec && Exists(g_root));
  TestValues();
  TestRefuseRelease();
  TestRefuseDev();
  TestRefuseThroughStart();
  TestControlThenLatch();
  TestCheckOnlyAllowed();
  TestCleanUp();
  TestLauncherRefusal();
  TestLauncherWiring();
  TestSha256Streaming();
  TestHttpParsing();
  TestLinuxChooseAndNames();
  TestLinuxUpdateFlow();
  TestWindowsArchiveFlow();
  TestLinuxSymlinkSwapAndRollback();
  TestLinuxRealTarAndCurl();
  TestSwapCutAtEveryStep();
  TestSwapOrder();
  TestOlderSwapCut();
  TestOldFilesWaitForTheTitle();
  TestCheckAgainRepairsFirst();
  TestSecondCopyLeavesTheUpdateAlone();
  TestHandInstallAfterCut();
  TestFileLostAfterInstall();
  TestOlderSwapGarbageIsUndone();
  TestNoteFromBeforeAnotherOlderSwap();
#if defined(_WIN32)
  TestUnreadableFileChangesNothing();
  TestNoUndoWhileAFileCannotBeRead();
  TestUndoStopsAtTheFirstFailure();
  TestNoteHeldForAMoment();
#endif
  TestCheckAgainStopsWhenNotRepaired();
  TestOldFilesStayWhenTheSwapIsNotAsked();
  TestBrokenOldFileIsNotPutBack();
#if defined(_WIN32)
  TestNoteStaysWhenTheUndoFails();
#endif
  TestAppRepairsFirst();
  fs::remove_all(g_root, ec);
  CHECK(!ec && !Exists(g_root));
  std::printf("%s: %d checks, %d failures\n", g_failures ? "FAILED" : "PASSED", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
