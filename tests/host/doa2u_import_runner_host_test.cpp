// Host test of the DOA2U one-pick import's child-process runner (src/doa4_doa2u_import_runner.h, one-pick plan Task 3):
// the "@" line parser, the CommandLineToArgvW quoting, the log tail, and (Windows only) the child job: Kill and the
// destructor end the tree, the exit code, the log holds stdout and stderr, a stale log is never reused, and only the
// log and NUL handles are inherited. Every child is cmd.exe (%ComSpec%) with CREATE_NO_WINDOW; a row that leaks a
// ping leaves it running at most about 30 s, and the test ends any process it saw survive. Files go under
// %TEMP%\doa4_doa2u_import_runner_test\data-<stamp>. Each group prints "group <name>" (flushed) before its checks; a
// failed check prints "FAIL <file>:<line>: <expr>". Prints "PASSED: N checks, 0 failures" (or FAILED) as its last line.

#include "../../src/doa4_doa2u_import_runner.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#pragma comment(lib, "shell32.lib")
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

namespace imp = doa4::doa2u_import;
namespace fs = std::filesystem;
using Kind = imp::AtLine::Kind;

namespace {

void Group(const char* name) {
  std::printf("group %s\n", name);
  std::fflush(stdout);
}

// "Ü", "n", "ï" in UTF-8 and as wide code points (built from numbers, so no escape layer can change them).
const std::string kUni = std::string("\xC3\x9C") + "n" + "\xC3\xAF";
const std::wstring kWUni = {wchar_t(0xDC), L'n', wchar_t(0xEF)};

std::wstring Bs(int n) { return std::wstring(size_t(n), L'\\'); }
std::string NBs(int n) { return std::string(size_t(n), '\\'); }

bool Is(const std::optional<imp::AtLine>& p, Kind k, std::string_view a, std::string_view b, int done = 0,
        int total = 0) {
  return p.has_value() && p->kind == k && p->a == a && p->b == b && p->done == done && p->total == total;
}

std::optional<imp::AtLine> P(const std::string& s) { return imp::ParseAtLine(s); }

void TestParse() {
  Group("parse_grammar");
  for (const char* w : {"checking", "templates", "converting", "planning", "writing", "ready"}) {
    CHECK(Is(P(std::string("@phase ") + w), Kind::kPhase, w, ""));
  }
  CHECK(Is(P("@progress 3 10"), Kind::kProgress, "", "", 3, 10));
  CHECK(Is(P("@progress 0 0"), Kind::kProgress, "", "", 0, 0));
  CHECK(Is(P("@progress 123456789 987654321"), Kind::kProgress, "", "", 123456789, 987654321));
  const std::string report = "C:" + NBs(1) + "ud " + kUni + NBs(1) + "costumes_work" + NBs(1) + "report.json";
  CHECK(Is(P("@result ready " + report), Kind::kResult, "ready", report));
  CHECK(Is(P("@result failed -"), Kind::kResult, "failed", "-"));
  CHECK(Is(P("@refused wrong-doa2u This folder or disc is not a DOA2U copy."), Kind::kRefused, "wrong-doa2u",
           "This folder or disc is not a DOA2U copy."));
  CHECK(Is(P("@refused other "), Kind::kRefused, "other", ""));

  Group("parse_non_ascii");
  const std::string src = "Cannot read C:" + NBs(1) + "src " + kUni + NBs(1) + "a.afs";
  CHECK(Is(P("@refused read-error " + src), Kind::kRefused, "read-error", src));
  CHECK(Is(P("@phase " + kUni), Kind::kOther, "phase", kUni));

  Group("parse_torn_and_unknown");
  CHECK(Is(P("@progress 3"), Kind::kOther, "progress", "3"));
  CHECK(Is(P("@resu"), Kind::kOther, "resu", ""));
  CHECK(Is(P("@result rea"), Kind::kOther, "result", "rea"));
  CHECK(Is(P("@result ready"), Kind::kOther, "result", "ready"));
  CHECK(Is(P("@result ready "), Kind::kOther, "result", "ready "));
  CHECK(Is(P("@phase"), Kind::kOther, "phase", ""));
  CHECK(Is(P("@refused other"), Kind::kOther, "refused", "other"));
  CHECK(Is(P("@hello world"), Kind::kOther, "hello", "world"));
  CHECK(Is(P("@"), Kind::kOther, "", ""));
  CHECK(Is(P("@phase Checking"), Kind::kOther, "phase", "Checking"));
  CHECK(Is(P("@progress -1 3"), Kind::kOther, "progress", "-1 3"));
  CHECK(Is(P("@progress +1 3"), Kind::kOther, "progress", "+1 3"));
  CHECK(Is(P("@progress 1234567890 1"), Kind::kOther, "progress", "1234567890 1"));
  CHECK(Is(P("@progress 3 10 x"), Kind::kOther, "progress", "3 10 x"));

  Group("parse_spaces");
  CHECK(Is(P("@phase  checking"), Kind::kOther, "phase", " checking"));
  CHECK(Is(P("@phase checking "), Kind::kOther, "phase", "checking "));
  CHECK(Is(P("@progress 3  10"), Kind::kOther, "progress", "3  10"));
  CHECK(Is(P("@result  ready C:" + NBs(1) + "r.json"), Kind::kOther, "result", " ready C:" + NBs(1) + "r.json"));
  const std::string spaced = "C:" + NBs(1) + "a  b" + NBs(1) + "r.json ";
  CHECK(Is(P("@result ready " + spaced), Kind::kResult, "ready", spaced));
  CHECK(Is(P("@refused other two  spaces "), Kind::kRefused, "other", "two  spaces "));
  // A refusal code is a word (a-z, 0-9, '-'); any other code makes the line kOther.
  CHECK(Is(P("@refused Bad-Code text"), Kind::kOther, "refused", "Bad-Code text"));
  CHECK(!P(" @phase checking").has_value());

  Group("parse_cr");
  CHECK(Is(P("@phase checking\r"), Kind::kPhase, "checking", ""));
  CHECK(Is(P("@progress 3 10\r"), Kind::kProgress, "", "", 3, 10));
  const std::string r = "C:" + NBs(1) + "x" + NBs(1) + "r.json";
  CHECK(Is(P("@result ready " + r + "\r"), Kind::kResult, "ready", r));
  CHECK(Is(P("@refused locked In use\r"), Kind::kRefused, "locked", "In use"));
  CHECK(Is(P("@phase checking\r\r"), Kind::kOther, "phase", "checking\r"));

  Group("parse_plain");
  CHECK(!P("").has_value());
  CHECK(!P("\r").has_value());
  CHECK(!P("Traceback (most recent call last):\r").has_value());
  CHECK(!P("plain text @phase checking").has_value());
}

struct QuoteCase {
  std::wstring arg, quoted;
};

std::vector<QuoteCase> QuoteCases() {
  return {
      {L"a b", L"\"a b\""},
      {L"a\"b", L"\"a" + Bs(1) + L"\"b\""},
      {L"a" + Bs(1), L"a" + Bs(1)},
      {L"a" + Bs(2) + L"\" b", L"\"a" + Bs(5) + L"\" b\""},
      {kWUni + L" &x", L"\"" + kWUni + L" &x\""},
      {L"", L"\"\""},
      {L"a b" + Bs(1), L"\"a b" + Bs(2) + L"\""},
      {L"a\tb", L"\"a\tb\""},
      {L"abc", L"abc"},
      {L"C:" + Bs(1) + L"x" + Bs(1), L"C:" + Bs(1) + L"x" + Bs(1)},
      // Backslash runs before an ordinary letter inside a quoted argument stay as they are (spec 4.2's paths).
      {L"C:" + Bs(1) + L"ud " + kWUni + Bs(1) + L"a.afs", L"\"C:" + Bs(1) + L"ud " + kWUni + Bs(1) + L"a.afs\""},
      {L"C:" + Bs(2) + L"x y" + Bs(2) + L"z", L"\"C:" + Bs(2) + L"x y" + Bs(2) + L"z\""},
  };
}

#if defined(_WIN32)
// CommandLineToArgvW's reading of a whole line.
std::vector<std::wstring> Split(const std::wstring& line) {
  std::vector<std::wstring> out;
  int n = 0;
  LPWSTR* v = CommandLineToArgvW(line.c_str(), &n);
  if (v == nullptr) return out;
  for (int i = 0; i < n; ++i) out.emplace_back(v[i]);
  LocalFree(v);
  return out;
}
#endif

void TestQuote() {
  Group("quote_fixed");
  for (const auto& c : QuoteCases()) CHECK(imp::QuoteArg(c.arg) == c.quoted);
#if defined(_WIN32)
  Group("quote_roundtrip");
  for (const auto& c : QuoteCases()) {
    const auto v = Split(L"prog " + imp::QuoteArg(c.arg));
    CHECK(v.size() == 2 && v[1] == c.arg);
  }
#endif
}

void TestCommandLine() {
  Group("cmdline");
  // argv[0] with a space and a non-ASCII letter (R2), then the same with a trailing backslash: QuoteArg's escaping
  // would double that backslash, and the program-name rule would keep both.
  const std::wstring exe1 = L"C:" + Bs(1) + L"x y" + Bs(1) + kWUni + Bs(1) + L"python.exe";
  const std::wstring exe2 = L"C:" + Bs(1) + L"x y" + Bs(1) + kWUni + Bs(1);
  for (const std::wstring& exe : {exe1, exe2}) {
    std::vector<std::wstring> argv = {exe};
    std::wstring want = L"\"" + exe + L"\"";
    for (const auto& c : QuoteCases()) {
      argv.push_back(c.arg);
      want += L" " + c.quoted;
    }
    const std::wstring line = imp::BuildCommandLine(argv);
    CHECK(line == want);
#if defined(_WIN32)
    CHECK(Split(line) == argv);
#endif
  }
  CHECK(imp::BuildCommandLine({L"prog"}) == L"\"prog\"");
  CHECK(imp::BuildCommandLine({L"C:" + Bs(1) + L"a\"b.exe", L"x"}).empty());
  CHECK(imp::BuildCommandLine({}).empty());
}

fs::path g_dir;

void Append(std::ofstream& f, const std::string& s) {
  f << s;
  f.flush();
}

void TestLogTail() {
  Group("logtail_missing");
  imp::LogTail none(g_dir / "none.log");
  CHECK(none.ReadNewLines().empty());
  CHECK(none.ReadNewLines().empty());

  Group("logtail_partial");
  const fs::path p = g_dir / "tail.log";
  imp::LogTail t(p);
  CHECK(t.ReadNewLines().empty());  // not created yet
  std::ofstream f(p, std::ios::binary);
  CHECK(f.is_open());
  using V = std::vector<std::string>;
  Append(f, "@phase che");
  CHECK(t.ReadNewLines().empty());
  Append(f, "cking\n@progress 1");
  CHECK(t.ReadNewLines() == V{"@phase checking"});
  Append(f, " 2\r\n");
  CHECK(t.ReadNewLines() == V{"@progress 1 2"});
  Append(f, "\n");
  CHECK(t.ReadNewLines() == V{""});
  CHECK(t.ReadNewLines().empty());
  Append(f, "a\nb\nc");
  CHECK(t.ReadNewLines() == (V{"a", "b"}));
  Append(f, "\n");
  CHECK(t.ReadNewLines() == V{"c"});
  Append(f, "x\r\r\n");
  CHECK(t.ReadNewLines() == V{"x\r"});
  Append(f, "y\r");
  CHECK(t.ReadNewLines().empty());
  Append(f, "\n");
  CHECK(t.ReadNewLines() == V{"y"});
  Append(f, kUni + "\n");
  CHECK(t.ReadNewLines() == V{kUni});
  const std::string big(200000, 'z');
  Append(f, big + "\n");
  const V got_big = t.ReadNewLines();
  CHECK(got_big.size() == 1 && got_big[0] == big);

  Group("logtail_from_zero");
  imp::LogTail again(p);
  const V all = again.ReadNewLines();
  CHECK(all.size() == 10 && all[0] == "@phase checking" && all[9] == big);
  CHECK(again.ReadNewLines().empty());
}

#if defined(_WIN32)
struct Proc {
  DWORD pid, parent;
  std::wstring exe;
};

std::vector<Proc> Snapshot() {
  std::vector<Proc> out;
  HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (s == INVALID_HANDLE_VALUE) return out;
  PROCESSENTRY32W e{};
  e.dwSize = sizeof(e);
  for (BOOL ok = Process32FirstW(s, &e); ok; ok = Process32NextW(s, &e)) {
    out.push_back({e.th32ProcessID, e.th32ParentProcessID, e.szExeFile});
  }
  CloseHandle(s);
  return out;
}

bool SameName(const std::wstring& a, const wchar_t* b) { return lstrcmpiW(a.c_str(), b) == 0; }

// PIDs whose parent is `parent` (and, when `exe` is not null, whose image is `exe`).
std::vector<DWORD> ChildrenOf(DWORD parent, const wchar_t* exe) {
  std::vector<DWORD> out;
  for (const auto& p : Snapshot()) {
    if (p.parent == parent && (exe == nullptr || SameName(p.exe, exe))) out.push_back(p.pid);
  }
  return out;
}

bool HasPid(const std::vector<DWORD>& v, DWORD pid) {
  for (DWORD x : v) {
    if (x == pid) return true;
  }
  return false;
}

// Polls `cond` every 20 ms until it holds or `bound_ms` passes.
bool WaitFor(const std::function<bool()>& cond, int bound_ms) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(bound_ms);
  for (;;) {
    if (cond()) return true;
    if (std::chrono::steady_clock::now() >= end) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
}

std::wstring ComSpec() {
  wchar_t buf[MAX_PATH];
  const DWORD n = GetEnvironmentVariableW(L"ComSpec", buf, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return L"C:\\Windows\\System32\\cmd.exe";
  return std::wstring(buf, n);
}

std::vector<HANDLE> g_seen;  // every cmd and ping the test found; ended at the end if still running

HANDLE Hold(DWORD pid) {
  HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (h != nullptr) g_seen.push_back(h);
  return h;
}

std::unique_ptr<imp::ChildJob> StartCmd(const std::wstring& script, const fs::path& log, std::string* error) {
  return imp::ChildJob::Start(ComSpec(), {L"/d", L"/c", script}, g_dir, log, error);
}

bool Ended(const std::unique_ptr<imp::ChildJob>& j) {
  return WaitFor([&] { return !j->running(); }, 5000);
}

std::string ReadAll(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

bool HasLine(const std::vector<std::string>& lines, const std::string& want) {
  for (const auto& l : lines) {
    if (l == want) return true;
  }
  return false;
}

// A started ping tree: the new cmd (a child of this process) and its ping.
struct Tree {
  DWORD cmd = 0, ping = 0;
  HANDLE cmd_h = nullptr, ping_h = nullptr;
};

Tree FindTree(const std::vector<DWORD>& cmds_before) {
  Tree t;
  WaitFor(
      [&] {
        for (DWORD pid : ChildrenOf(GetCurrentProcessId(), L"cmd.exe")) {
          if (!HasPid(cmds_before, pid)) {
            t.cmd = pid;
            return true;
          }
        }
        return false;
      },
      5000);
  if (t.cmd == 0) return t;
  WaitFor(
      [&] {
        const auto p = ChildrenOf(t.cmd, L"PING.EXE");
        if (p.empty()) return false;
        t.ping = p[0];
        return true;
      },
      5000);
  t.cmd_h = Hold(t.cmd);
  if (t.ping != 0) t.ping_h = Hold(t.ping);
  return t;
}

// The tree is gone: the cmd and ping handles are signalled and the snapshot holds no process whose parent is the
// cmd. The snapshot is polled under the same 5 s bound, because the console host Windows starts for cmd even with
// CREATE_NO_WINDOW (conhost.exe, a child of cmd) was seen in a snapshot taken a moment after the job emptied.
bool TreeEnded(const Tree& t) {
  const auto gone = [](HANDLE h) { return h != nullptr && WaitForSingleObject(h, 5000) == WAIT_OBJECT_0; };
  const bool cmd_gone = gone(t.cmd_h);
  const bool ping_gone = gone(t.ping_h);
  const bool no_children = WaitFor([&] { return ChildrenOf(t.cmd, nullptr).empty(); }, 5000);
  return cmd_gone && ping_gone && no_children;
}

const std::wstring kPing = L"ping -n 30 127.0.0.1";

void TestChildBasics() {
  Group("child_exit_code");
  std::string err;
  auto j = StartCmd(L"exit /b 7", g_dir / "exit.log", &err);
  CHECK(j != nullptr);
  if (j) {
    CHECK(j->log_path() == g_dir / "exit.log");
    CHECK(Ended(j));
    CHECK(j->exit_code() == 7);
    j->Kill();  // finished: does nothing
    CHECK(j->exit_code() == 7);
  }

  Group("child_stdout_stderr");
  j = StartCmd(L"echo hello-out& 1>&2 echo hello-err", g_dir / "out.log", &err);
  CHECK(j != nullptr);
  if (j) {
    CHECK(Ended(j));
    CHECK(j->exit_code() == 0);
    const auto lines = imp::LogTail(j->log_path()).ReadNewLines();
    CHECK(HasLine(lines, "hello-out"));
    CHECK(HasLine(lines, "hello-err"));
  }

  Group("child_stale_log");
  const std::string old = "@result ready C:" + NBs(1) + "old" + NBs(1) + "report.json\n";
  for (const char* name : {"stale.log", "stale-2.log"}) {
    std::ofstream(g_dir / name, std::ios::binary) << old;
  }
  j = StartCmd(L"echo @phase checking", g_dir / "stale.log", &err);
  CHECK(j != nullptr);
  if (j) {
    CHECK(j->log_path() != g_dir / "stale.log");
    CHECK(j->log_path() == g_dir / "stale-3.log");
    CHECK(Ended(j));
    const auto lines = imp::LogTail(j->log_path()).ReadNewLines();
    CHECK(HasLine(lines, "@phase checking"));
    bool any_result = false;
    for (const auto& l : lines) any_result = any_result || l.find("@result") != std::string::npos;
    CHECK(!any_result);
    CHECK(ReadAll(g_dir / "stale.log") == old);
  }

  Group("child_log_names_used_up");
  std::ofstream(g_dir / "full.log", std::ios::binary) << old;
  for (int i = 2; i <= 99; ++i) std::ofstream(g_dir / ("full-" + std::to_string(i) + ".log"), std::ios::binary) << old;
  err.clear();
  j = StartCmd(L"exit /b 0", g_dir / "full.log", &err);
  CHECK(j == nullptr);
  CHECK(err.find("full-99.log") != std::string::npos);

  Group("child_refusals");
  err.clear();
  j = imp::ChildJob::Start(L"C:\\a\"b.exe", {}, g_dir, g_dir / "quote.log", &err);
  CHECK(j == nullptr);
  CHECK(err.find("quote") != std::string::npos);
  CHECK(!fs::exists(g_dir / "quote.log"));
  err.clear();
  j = imp::ChildJob::Start(g_dir / "no-such.exe", {}, g_dir, g_dir / "missing.log", &err);
  CHECK(j == nullptr);
  CHECK(err.find("cannot start") != std::string::npos);
  err.clear();
  j = StartCmd(L"exit /b 0", g_dir / "no-such-folder" / "x.log", &err);
  CHECK(j == nullptr);
  CHECK(err.find("cannot create the log") != std::string::npos);
}

void TestChildRejectCfg() {
  Group("child_reject_cfg");
  // Windows cmd.exe (%ComSpec%) is compiled with /GUARD:CF, so reject_cfg=true must refuse it while still suspended.
  std::string err;
  const auto before = ChildrenOf(GetCurrentProcessId(), L"cmd.exe");
  const fs::path log = g_dir / "cfg_reject.log";
  auto j = imp::ChildJob::Start(ComSpec(), {L"/d", L"/c", L"echo should_not_run"}, g_dir, log, &err,
                                /*reject_cfg=*/true);
  CHECK(j == nullptr);
  CHECK(err.find("Control Flow Guard (CFG)") != std::string::npos);
  CHECK(err.find("Exploit protection") != std::string::npos);
  CHECK(ReadAll(log).empty());
  CHECK(ChildrenOf(GetCurrentProcessId(), L"cmd.exe") == before);
}

void TestChildKill() {
  Group("child_kill");
  std::string err;
  const auto before = ChildrenOf(GetCurrentProcessId(), L"cmd.exe");
  auto j = StartCmd(kPing, g_dir / "kill.log", &err);
  CHECK(j != nullptr);
  if (!j) return;
  const Tree t = FindTree(before);
  CHECK(t.cmd != 0 && t.ping != 0);
  CHECK(j->running());
  // The started process runs below normal priority (spec 4.2), read through the PID the test found.
  CHECK(t.cmd_h != nullptr && GetPriorityClass(t.cmd_h) == BELOW_NORMAL_PRIORITY_CLASS);
  CHECK(j->exit_code() == -1);
  CHECK(j->active_processes() >= 2);
  j->Kill();
  CHECK(WaitFor([&] { return j->active_processes() == 0; }, 5000));
  CHECK(TreeEnded(t));
  CHECK(!HasPid(ChildrenOf(GetCurrentProcessId(), nullptr), t.cmd));
  CHECK(Ended(j));
  CHECK(unsigned(j->exit_code()) == imp::kKilledExitCode);
  j->Kill();  // already killed: does nothing
  CHECK(unsigned(j->exit_code()) == imp::kKilledExitCode);
}

void TestChildDestructor() {
  Group("child_destructor");
  std::string err;
  const auto before = ChildrenOf(GetCurrentProcessId(), L"cmd.exe");
  auto j = StartCmd(kPing, g_dir / "dtor.log", &err);
  CHECK(j != nullptr);
  if (!j) return;
  const Tree t = FindTree(before);
  CHECK(t.ping_h != nullptr);
  j.reset();
  CHECK(t.ping_h != nullptr && WaitForSingleObject(t.ping_h, 5000) == WAIT_OBJECT_0);
  CHECK(TreeEnded(t));
}

void TestChildHandleList() {
  Group("child_handle_list");
  const fs::path scratch = g_dir / "locked.bin";
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE mine = CreateFileW(scratch.c_str(), GENERIC_WRITE, 0, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(mine != INVALID_HANDLE_VALUE);
  std::string err;
  const auto before = ChildrenOf(GetCurrentProcessId(), L"cmd.exe");
  auto j = StartCmd(kPing, g_dir / "inherit.log", &err);
  CHECK(j != nullptr);
  if (mine != INVALID_HANDLE_VALUE) CloseHandle(mine);
  if (!j) return;
  const Tree t = FindTree(before);
  CHECK(t.ping != 0);
  HANDLE again = CreateFileW(scratch.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(again != INVALID_HANDLE_VALUE);
  if (again != INVALID_HANDLE_VALUE) CloseHandle(again);
  CHECK(j->running());
  j->Kill();
  CHECK(WaitFor([&] { return j->active_processes() == 0; }, 5000));
  CHECK(TreeEnded(t));
}

void EndSurvivors() {
  int ended = 0;
  for (HANDLE h : g_seen) {
    if (WaitForSingleObject(h, 0) == WAIT_TIMEOUT) {
      TerminateProcess(h, 1);
      ++ended;
    }
    CloseHandle(h);
  }
  if (ended != 0) std::printf("note: ended %d leftover process(es)\n", ended);
}
#endif

void TestChild() {
#if defined(_WIN32)
  TestChildBasics();
  TestChildRejectCfg();
  TestChildKill();
  TestChildDestructor();
  TestChildHandleList();
  EndSurvivors();
#else
  Group("child_unsupported");
  std::string err;
  auto j = imp::ChildJob::Start("/bin/sh", {L"-c", L"exit 0"}, g_dir, g_dir / "x.log", &err);
  CHECK(j == nullptr);
  CHECK(err == "unsupported");
#endif
}

}  // namespace

int main() {
  const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
  g_dir = fs::temp_directory_path() / "doa4_doa2u_import_runner_test" / ("data-" + std::to_string(stamp));
  std::error_code ec;
  fs::create_directories(g_dir, ec);
  if (ec) {
    std::printf("FAIL cannot make the data folder\n");
    std::printf("FAILED: %d checks, %d failures\n", g_checks, 1);
    return 1;
  }
  TestParse();
  TestQuote();
  TestCommandLine();
  TestLogTail();
  TestChild();
  fs::remove_all(g_dir, ec);  // only this run's folder
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
