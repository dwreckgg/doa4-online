// Host test for src/doa4_doa3_import_flow.cpp (the DOA3 one-pick import's screen logic). Built and run by
// run_doa3_import_flow_test.bat. Links the real LogTail, ParseAtLine, doa2u_import helpers, and doa2u_importer::Decide;
// the child process, disc extract, and importer download are fakes.
// Every FAIL line names its row. Last line: "PASSED: N checks, 0 failures" or "FAILED: N checks, M failures".

#define _CRT_SECURE_NO_WARNINGS

#include "../../src/doa4_doa3_import_flow.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>
#if defined(_WIN32)
#include <share.h>  // _SH_DENYRW
#endif

#include "../../src/doa4_doa2u_import_runner.h"
#include "../../src/doa4_doa3_import_swap.h"
#include "../../src/doa4_gamefiles.h"  // Sha1Hex, for a ready marker
#include "../../src/doa4_utf8.h"

static int g_failures = 0;
static int g_checks = 0;
static const char* g_row = "";
#define CHECK(cond)                                                            \
  do {                                                                         \
    ++g_checks;                                                                \
    if (!(cond)) {                                                             \
      std::printf("FAIL [%s] %s:%d: %s\n", g_row, __FILE__, __LINE__, #cond); \
      std::fflush(stdout);                                                     \
      ++g_failures;                                                            \
    }                                                                          \
  } while (0)

using namespace doa4::doa3_import;
namespace fs = std::filesystem;
using Lines = std::vector<std::string>;
using Clock = std::chrono::steady_clock;

static void CheckLinesAt(int line, const char* what, const Lines& actual, const Lines& expected) {
  ++g_checks;
  if (actual == expected) return;
  ++g_failures;
  std::printf("FAIL [%s] %s:%d: %s\n  actual (%zu):\n", g_row, __FILE__, line, what, actual.size());
  for (const auto& l : actual) std::printf("    [%s]\n", l.c_str());
  std::printf("  expected (%zu):\n", expected.size());
  for (const auto& l : expected) std::printf("    [%s]\n", l.c_str());
  std::fflush(stdout);
}
#define CHECK_LINES(actual, expected) CheckLinesAt(__LINE__, #actual, (actual), (expected))

static std::string S(std::string_view v) { return std::string(v); }
static bool Has(const std::string& hay, std::string_view needle) { return hay.find(needle) != std::string::npos; }
static bool AnyHas(const Lines& lines, std::string_view needle) {
  for (const auto& l : lines) {
    if (Has(l, needle)) return true;
  }
  return false;
}

static fs::path TempRoot() {
  static const fs::path root =
      fs::temp_directory_path() /
      ("d3_t8_flow_" + std::to_string(Clock::now().time_since_epoch().count()));
  return root;
}
static int g_folder = 0;
static fs::path Fresh(const std::string& what) {
  const fs::path p = TempRoot() / (std::to_string(++g_folder) + "_" + what);
  fs::create_directories(p);
  return p;
}
static void WriteFile(const fs::path& p, const std::string& bytes) {
  if (p.empty() || p.is_relative()) return;
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream f(p, std::ios::binary);
  f << bytes;
}

static fs::path MakeExe(const fs::path& root, bool with_python = true, bool with_doa3_entry = true) {
  const fs::path exe = root / "exe";
  fs::create_directories(exe / "doa2u" / "importer");
  if (with_python) WriteFile(PythonExe(exe), "MZ");
  if (with_doa3_entry) WriteFile(exe / "doa2u" / "importer" / "doa3_importer" / "__main__.py", "# doa3\n");
  return exe;
}

static const std::string kPinId = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
static const std::string kOtherId = "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210";
static std::string MarkerJson(const std::string& content_id, int library_version = 1) {
  return "{\"content_id\": \"" + content_id + "\", \"library_version\": " + std::to_string(library_version) + "}\n";
}
static void InstallImporter(const fs::path& exe, const std::string& content_id, bool with_doa3_entry = true) {
  WriteFile(exe / "doa2u" / "importer.json", MarkerJson(content_id));
  WriteFile(PythonExe(exe), "MZ");
  if (with_doa3_entry) WriteFile(exe / "doa2u" / "importer" / "doa3_importer" / "__main__.py", "# doa3\n");
}

struct JobState {
  std::atomic<int> kills{0};
  std::atomic<int> running_calls{0};
  std::atomic<bool> release{false};
  std::atomic<bool> destroyed{false};
};

struct FakeJob : Job {
  std::shared_ptr<JobState> st;
  fs::path log;
  std::vector<std::string> chunks;
  int exit = 0;
  bool until_kill = false;
  int kills_needed = 1;
  mutable size_t next = 0;
  std::function<void()> writes;  // the files the importer leaves, at the first running() call
  fs::path marker;
  Clock::time_point safety = Clock::now() + std::chrono::seconds(4);
  ~FakeJob() override { st->destroyed = true; }
  bool running() const override {
    if (++st->running_calls == 1) {
      if (writes) writes();
      if (!marker.empty()) WriteFile(marker, "0123456789abcdef0123456789abcdef01234567\n");
    }
    if (next < chunks.size()) {
      std::ofstream f(log, std::ios::binary | std::ios::app);
      f << chunks[next++];
      return true;
    }
    if (!until_kill) return false;
    if (st->kills.load() >= kills_needed) return false;
    if (st->release.load() || Clock::now() > safety) return false;
    return true;
  }
  int exit_code() const override {
    if (until_kill && st->kills.load() >= kills_needed) return int(doa4::doa2u_import::kKilledExitCode);
    return exit;
  }
  void Kill() override { ++st->kills; }
  fs::path log_path() const override { return log; }
};

struct Fake {
  std::deque<std::optional<fs::path>> isos, folders;
  std::vector<fs::path> dialog_starts;
  std::vector<bool> pending_calls;
  std::vector<fs::path> source_calls;
  Lines logs;
  std::mutex m;
  std::vector<JobRequest> requests;
  std::vector<std::string> order;
  std::vector<std::string> chunks;
  int exit = 0;
  bool until_kill = false;
  int kills_needed = 1;
  std::string log_suffix;
  std::function<void()> writes;
  fs::path marker;
  bool start_throw = false, start_null = false;
  std::shared_ptr<JobState> job = std::make_shared<JobState>();
  int extracts = 0;
  fs::path extract_image, extract_target;
  DiscResult disc;
  bool extract_saw_cancel_fn = false;
  bool extract_wait_cancel = false;
  std::atomic<bool> extract_started{false}, extract_saw_cancel{false};
  std::atomic<int> post_count{0};
  std::vector<fs::path> free_paths;
  bool swap = true;
  std::optional<uint64_t> free;
  bool windows = true;
  bool defer = false;
  std::vector<std::function<void()>> queued;
  bool real_thread = false;
  std::thread thread;
  bool defer_posts = false;
  std::mutex posts_mutex;
  std::deque<std::function<void()>> posts;
  int run_asyncs = 0;
  std::deque<double> times;
  double t = 1000.0, step = 60.0;
  int reads = 0;
  std::function<void()> after_post;
  std::optional<doa4::doa2u_importer::Pin> pin;
  fs::path exe_folder;
  int gets = 0;
  fs::path get_exe;
  doa4::doa2u_importer::Pin get_pin;
  bool get_saw_cancel_fn = false, get_saw_progress_fn = false;
  std::vector<doa4::doa2u_importer::GetProgress> get_posts;
  doa4::doa2u_importer::GetResult get_result = [] {
    doa4::doa2u_importer::GetResult r;
    r.outcome = doa4::doa2u_importer::GetResult::Outcome::kOk;
    r.downloaded = true;
    return r;
  }();
  bool get_throw = false, get_wait_cancel = false, get_install = false;
  std::atomic<bool> get_started{false}, get_saw_cancel{false};
  std::map<fs::path, uint64_t> free_by;

  ~Fake() {
    job->release = true;
    if (thread.joinable()) thread.join();
  }

  Effects Make() {
    Effects e;
    e.pick_iso = [this](const fs::path& start) {
      dialog_starts.push_back(start);
      if (isos.empty()) return std::optional<fs::path>();
      auto r = isos.front();
      isos.pop_front();
      return r;
    };
    e.pick_folder = [this](const fs::path& start) {
      dialog_starts.push_back(start);
      if (folders.empty()) return std::optional<fs::path>();
      auto r = folders.front();
      folders.pop_front();
      return r;
    };
    e.start_job = [this](const JobRequest& req, std::string* error) -> std::unique_ptr<Job> {
      std::lock_guard<std::mutex> lock(m);
      requests.push_back(req);
      order.push_back("start");
      if (start_throw) throw std::runtime_error("bad path text");
      if (start_null) {
        if (error) *error = "CreateProcessW failed (2)";
        return nullptr;
      }
      auto j = std::make_unique<FakeJob>();
      j->st = job;
      j->log = log_suffix.empty() ? req.log
                                  : req.log.parent_path() / (req.log.stem().string() + log_suffix + ".log");
      j->chunks = chunks;
      j->exit = exit;
      j->until_kill = until_kill;
      j->kills_needed = kills_needed;
      j->writes = writes;
      j->marker = marker;
      return j;
    };
    e.extract_disc = [this](const fs::path& image, const fs::path& target, std::function<bool()> cancelled,
                            std::function<void(uint64_t, uint64_t)> progress) {
      {
        std::lock_guard<std::mutex> lock(m);
        ++extracts;
        order.push_back("extract");
        extract_image = image;
        extract_target = target;
        extract_saw_cancel_fn = bool(cancelled);
      }
      if (progress) progress(50, 100);
      if (extract_wait_cancel) {
        extract_started = true;
        const auto end = Clock::now() + std::chrono::seconds(3);
        while (Clock::now() < end) {
          if (cancelled && cancelled()) {
            extract_saw_cancel = true;
            DiscResult r;
            r.outcome = DiscResult::kCancelled;
            return r;
          }
          std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
      }
      return disc;
    };
    e.run_async = [this](std::function<void()> work) {
      ++run_asyncs;
      if (real_thread) {
        if (thread.joinable()) thread.join();
        thread = std::thread(std::move(work));
      } else if (defer) {
        queued.push_back(std::move(work));
      } else {
        work();
      }
    };
    e.post = [this](std::function<void()> fn) {
      ++post_count;
      if (defer_posts || real_thread) {
        std::lock_guard<std::mutex> lock(posts_mutex);
        posts.push_back(std::move(fn));
      } else {
        fn();
        if (after_post) after_post();
      }
    };
    e.now_s = [this] {
      ++reads;
      if (!times.empty()) {
        const double x = times.front();
        times.pop_front();
        return x;
      }
      const double r = t;
      t += step;
      return r;
    };
    e.save_pending = [this](bool p) {
      pending_calls.push_back(p);
      return std::string();
    };
    e.save_source = [this](const fs::path& p) {
      source_calls.push_back(p);
      return std::string();
    };
    e.swap_done = [this] { return swap; };
    e.free_bytes = [this](const fs::path& p) -> std::optional<uint64_t> {
      free_paths.push_back(p);
      const auto it = free_by.find(p);
      if (it != free_by.end()) return it->second;
      return free ? *free : uint64_t(1) << 40;
    };
    e.pin = pin;
    e.exe_folder = exe_folder;
    e.get_importer = [this](const fs::path& exe, const doa4::doa2u_importer::Pin& p,
                            const std::function<bool()>& cancelled,
                            const std::function<void(const doa4::doa2u_importer::GetProgress&)>& progress) {
      using GR = doa4::doa2u_importer::GetResult;
      {
        std::lock_guard<std::mutex> lock(m);
        ++gets;
        order.push_back("get");
        get_exe = exe;
        get_pin = p;
        get_saw_cancel_fn = bool(cancelled);
        get_saw_progress_fn = bool(progress);
      }
      for (const auto& gp : get_posts) {
        if (progress) progress(gp);
      }
      if (get_throw) throw std::runtime_error("boom");
      if (get_wait_cancel) {
        get_started = true;
        const auto end = Clock::now() + std::chrono::seconds(3);
        while (Clock::now() < end) {
          if (cancelled && cancelled()) {
            get_saw_cancel = true;
            GR r;
            r.outcome = GR::Outcome::kCancelled;
            return r;
          }
          std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
      }
      if (get_install && get_result.outcome == GR::Outcome::kOk) InstallImporter(exe, p.content_id);
      return get_result;
    };
    e.stamp = [] { return std::string("20261208-150000"); };
    e.log = [this](const std::string& line) { logs.push_back(line); };
    e.windows = windows;
    e.poll_ms = 1;
    return e;
  }

  void RunQueued() {
    auto q = std::move(queued);
    queued.clear();
    for (auto& w : q) w();
  }
  void Pump() {
    for (;;) {
      std::function<void()> fn;
      {
        std::lock_guard<std::mutex> lock(posts_mutex);
        if (posts.empty()) return;
        fn = std::move(posts.front());
        posts.pop_front();
      }
      fn();
    }
  }
  bool PumpUntilResult(Flow& flow) {
    const auto end = Clock::now() + std::chrono::seconds(5);
    while (Clock::now() < end) {
      Pump();
      if (flow.stage() == Stage::kResult) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
  }
};

static const std::string kReadyScript =
    "@phase checking\n@phase templates\n@phase converting\n@progress 0 10\n@progress 3 10\nplain line\n"
    "@progress 10 10\n@phase planning\n@phase writing\n@phase ready\n@result ready C:/ud/r.json\n";
static const std::vector<std::string> kReadyChunks = {
    "@phase checking\n@phase templates\n", "@phase converting\n@progress 0 10\n",
    "@progress 3 10\nplain line\n@progress 10 10\n",
    "@phase planning\n@phase writing\n@phase ready\n@result ready C:/ud/r.json\n"};

struct Env {
  fs::path root, exe, ud, game, src;
};
static Env MakeEnv(const std::string& what) {
  Env e;
  e.root = Fresh(what);
  e.exe = MakeExe(e.root);
  e.ud = e.root / "ud";
  fs::create_directories(e.ud);
  e.game = e.root / "game";
  fs::create_directories(e.game);
  e.src = e.root / "doa3 src";
  fs::create_directories(e.src);
  return e;
}

static fs::path LogOf(const Env& e) { return e.ud / "costumes_work" / "doa3-import-20261208-150000.log"; }

static void TestTexts() {
  g_row = "texts";
  CHECK(kSectionTitle == "DOA3 (Japan) costumes (optional): needs your own copy of Dead or Alive 3 (Japan)");
  CHECK(kReadyLine == "The DOA3 costumes are ready. They are put in place when the game next starts.");
  CHECK(kRestartLine == "Restart the game to use them.");
  CHECK(kCancelledLine == "Import cancelled. Nothing was changed.");
  CHECK(kWrongDoa3Line ==
        "This folder or disc is not a DOA3 copy the costumes can be built from. Nothing was changed.");
  CHECK(kGameFilesDifferLine ==
        "Your DOA4 game files are not a version the DOA3 costumes are built from. Nothing was changed.");
  CHECK(kMissingImporterLine ==
        "The DOA3 importer files are missing from this folder. Self-built games need the doa2u folder from "
        "tools/doa2u_stage.py.");
  CHECK(kUnsupportedLine == "The DOA3 import runs on Windows only for now.");
  CHECK(kReimportLine == "These costumes were built by an older importer. Import them again to get the newest ones.");
  CHECK(kBusyText == "Wait for the DOA3 import to finish first.");
  CHECK(kAsciiLimitLine == "The DOA3 import cannot use a folder whose name has letters outside English yet.");
  CHECK(kOfferAgainButton == "Import the DOA3 costumes again");
  CHECK(kOfferSkipButton == "Start without DOA3 costumes");
  CHECK(kChosenPrefix == "DOA3 costumes from: ");
  CHECK(kImportPeakBytes == (uint64_t(2) << 30));
  CHECK(kDiscExtractBytes == (uint64_t(512) << 20));
}

static void TestDecideStartup() {
  g_row = "decide_startup";
  for (int l = 0; l < 2; ++l) {
    for (int p = 0; p < 2; ++p) {
      for (int f = 0; f < 2; ++f) CHECK(DecideStartup(l, p, f).offer == (l && p && !f));
    }
  }
  CHECK(!DecideStartup(false, true, false).offer);
  CHECK(StartAllowed(true));
  CHECK(!StartAllowed(false));
}

static void TestFormatMB() {
  g_row = "format_mb";
  CHECK(FormatMB(kImportPeakBytes) == "2048 MB");
  CHECK(FormatMB(kImportPeakBytes + kDiscExtractBytes) == "2560 MB");
}

static void TestOutcomeForRefusal() {
  g_row = "outcome_for_refusal";
  CHECK(OutcomeForRefusal("wrong-doa3") == Outcome::kWrongDoa3);
  CHECK(OutcomeForRefusal("wrong-doa2u") == Outcome::kFailed);
  CHECK(OutcomeForRefusal("doa4-files-differ") == Outcome::kGameFilesDiffer);
  CHECK(OutcomeForRefusal("no-space") == Outcome::kNoSpace);
  CHECK(OutcomeForRefusal("no-write") == Outcome::kNoWriteAccess);
  CHECK(OutcomeForRefusal("read-error") == Outcome::kReadError);
  CHECK(OutcomeForRefusal("locked") == Outcome::kFailed);
  CHECK(OutcomeForRefusal("other") == Outcome::kFailed);
  CHECK(OutcomeForRefusal("") == Outcome::kFailed);
}

static ChildLines LinesOf(const std::vector<std::string>& lines) {
  ChildLines c;
  for (const auto& l : lines) c.Add(l);
  return c;
}

static void TestChildLines() {
  g_row = "child_lines";
  ChildLines c = LinesOf({"@phase converting", "@progress 3 95", "Traceback (most recent call last):",
                          "@weird thing", "ValueError: bad"});
  CHECK(c.progress.step == Progress::Step::kImporter);
  CHECK(c.progress.phase == "converting");
  CHECK(c.progress.done == 3 && c.progress.total == 95);
  CHECK(c.last_plain == "ValueError: bad");
  CHECK(!c.result_seen && !c.refused);
  c.Add("@refused other the import stopped while x (y)");
  c.Add("@result failed -");
  CHECK(c.refused && c.refused_code == "other" && c.refused_text == "the import stopped while x (y)");
  CHECK(c.result_seen && c.result_word == "failed" && c.report.empty());
  ChildLines cr = LinesOf({"@result ready C:/ud/r.json\r"});
  CHECK(cr.result_seen && cr.result_word == "ready" && cr.report == "C:/ud/r.json");
}

static void TestJudgeChild() {
  g_row = "judge_child";
  const ChildLines ready = LinesOf({"@phase ready", "@result ready C:/ud/r.json"});
  Result r = JudgeChild(ready, 0, false);
  CHECK(r.outcome == Outcome::kReady);
  CHECK(r.report == fs::path("C:/ud/r.json"));
  r = JudgeChild(ready, 1, false);
  CHECK(r.outcome == Outcome::kFailed);
  CHECK(r.detail == "the importer ended with exit code 1");
  CHECK(JudgeChild(ready, 0, true).outcome == Outcome::kReady);
  r = JudgeChild(LinesOf({"@phase converting"}), 0, false);
  CHECK(r.outcome == Outcome::kFailed);
  CHECK(r.detail == "the importer ended without a result");
  r = JudgeChild(LinesOf({"Traceback (most recent call last):", "ModuleNotFoundError: No module named 'x'"}), 1,
                 false);
  CHECK(r.outcome == Outcome::kFailed);
  CHECK(r.detail == "the importer ended with exit code 1: ModuleNotFoundError: No module named 'x'");
  r = JudgeChild(LinesOf({"@refused wrong-doa3 D:/x: not DOA3", "@result failed -"}), 1, false);
  CHECK(r.outcome == Outcome::kWrongDoa3);
  CHECK(r.detail == "D:/x: not DOA3");
  r = JudgeChild(LinesOf({"@refused doa4-files-differ D:/g: mismatch", "@result failed -"}), 1, false);
  CHECK(r.outcome == Outcome::kGameFilesDiffer);
  CHECK(r.detail == "D:/g: mismatch");
  r = JudgeChild(LinesOf({"@refused locked C:/ud/costumes_work/doa3.lock: held", "@result failed C:/r.json"}), 1,
                 false);
  CHECK(r.outcome == Outcome::kFailed);
  CHECK(r.detail == "C:/ud/costumes_work/doa3.lock: held");
  CHECK(r.report == fs::path("C:/r.json"));
  CHECK(JudgeChild(LinesOf({"@phase converting"}), int(doa4::doa2u_import::kKilledExitCode), true).outcome ==
        Outcome::kCancelled);
  CHECK(JudgeChild(LinesOf({"@refused other x", "@result failed -"}), 1, true).outcome == Outcome::kCancelled);
  r = JudgeChild(LinesOf({"@phase checking", "@result failed C:/ud/f.json"}), 0, false);
  CHECK(r.outcome == Outcome::kFailed);
  CHECK(r.detail == "the importer reported a failed run (report C:/ud/f.json)");
  r = JudgeChild(LinesOf({"@result failed -", "plain"}), 1, false);
  CHECK(r.detail == "the importer reported a failed run, exit code 1");
  r = JudgeChild(LinesOf({}), int(doa4::doa2u_import::kKilledExitCode), false);
  CHECK(r.outcome == Outcome::kFailed);
  CHECK(r.detail == "the importer ended with exit code 0xC000013A");
}

static void TestResultLines() {
  g_row = "result_lines";
  const fs::path ud = doa4::PathFromUtf8("C:/Users/p/ud \xC3\x9Cn\xC3\xAF");
  const std::string uds = doa4::Utf8(ud);
  auto lines = [&](Outcome o, std::string detail = {}) {
    Result r;
    r.outcome = o;
    r.detail = std::move(detail);
    return ResultLinesFor(r, ud);
  };
  CHECK_LINES(lines(Outcome::kRunning), Lines{});
  CHECK_LINES(lines(Outcome::kReady), (Lines{S(kReadyLine), S(kRestartLine)}));
  {
    Result r;
    r.outcome = Outcome::kReady;
    r.old_bytes = (uint64_t(1) << 20) + 1000;
    r.old_folders = 2;
    CHECK_LINES(ResultLinesFor(r, ud),
                (Lines{S(kReadyLine), S(kRestartLine),
                       "Earlier DOA3 costume copies in " + doa4::Utf8(ud / "costumes_old") + " take 2 MB."}));
  }
  CHECK_LINES(lines(Outcome::kCancelled), Lines{S(kCancelledLine)});
  CHECK_LINES(lines(Outcome::kWrongDoa3, "x"), Lines{S(kWrongDoa3Line)});
  CHECK_LINES(lines(Outcome::kGameFilesDiffer, "x"), Lines{S(kGameFilesDifferLine)});
  {
    Result r;
    r.outcome = Outcome::kNoSpace;
    r.bytes_needed = kImportPeakBytes;
    r.bytes_free = (uint64_t(100) << 20);
    CHECK_LINES(ResultLinesFor(r, ud),
                Lines{"Needs 2048 MB free in " + uds + "; 100 MB free. Nothing was changed."});
  }
  CHECK_LINES(lines(Outcome::kNoSpace, "C:/ud/costumes_work/doa3.new: disk full"),
              Lines{"Not enough free space in " + uds +
                    " (C:/ud/costumes_work/doa3.new: disk full). Nothing was changed."});
  CHECK_LINES(lines(Outcome::kNoWriteAccess, "E:/exe/doa2u/engine/_internal/data: denied"),
              Lines{"A file the import needs cannot be written (E:/exe/doa2u/engine/_internal/data: denied). "
                    "Nothing was changed."});
  CHECK_LINES(lines(Outcome::kReadError, "loadfile.afs"),
              Lines{"The DOA3 files could not be read (loadfile.afs). Nothing was changed."});
  CHECK_LINES(lines(Outcome::kMissingImporter), Lines{S(kMissingImporterLine)});
  CHECK_LINES(lines(Outcome::kUnsupported), Lines{S(kUnsupportedLine)});
  CHECK_LINES(lines(Outcome::kAsciiLimit), Lines{S(kAsciiLimitLine)});
  CHECK_LINES(lines(Outcome::kFailed, "the importer ended with exit code 1"),
              Lines{"The DOA3 import failed (the importer ended with exit code 1). Nothing was changed."});
  {
    Result r;
    r.outcome = Outcome::kFailed;
    r.detail = "the importer ended with exit code 1";
    r.log = ud / "costumes_work" / "doa3-import-x.log";
    CHECK_LINES(ResultLinesFor(r, ud),
                (Lines{"The DOA3 import failed (the importer ended with exit code 1). Nothing was changed.",
                       "Log: " + doa4::Utf8(r.log)}));
  }
  CHECK_LINES(lines(Outcome::kFailed), Lines{"The DOA3 import failed. Nothing was changed."});
  for (Outcome o : {Outcome::kRunning, Outcome::kReady, Outcome::kCancelled, Outcome::kWrongDoa3,
                    Outcome::kGameFilesDiffer, Outcome::kNoSpace, Outcome::kNoWriteAccess, Outcome::kReadError,
                    Outcome::kMissingImporter, Outcome::kUnsupported, Outcome::kAsciiLimit, Outcome::kFailed,
                    Outcome::kDownloadFailed, Outcome::kUnpackFailed}) {
    CHECK(OutcomeName(o).size() > 1 && OutcomeName(o)[0] == 'k' && OutcomeName(o) != "kUnknown");
  }
  CHECK(OutcomeName(Outcome::kWrongDoa3) == "kWrongDoa3");

  g_row = "result_lines_download";
  {
    Result r;
    r.outcome = Outcome::kDownloadFailed;
    r.detail = "HTTP 500";
    r.asset = "DOA2U-importer-abcdef012345.zip";
    r.cause = doa4::doa2u_importer::FailCause::kNetwork;
    CHECK_LINES(ResultLinesFor(r, ud),
                Lines{"The DOA3 importer could not be downloaded (HTTP 500). Check your connection, then start the "
                      "DOA3 import again. Or download DOA2U-importer-abcdef012345.zip from the release page, delete "
                      "the old doa2u folder beside dead_or_alive_4.exe if there is one, and unzip the file so that the "
                      "doa2u folder sits beside dead_or_alive_4.exe."});
    r.cause = doa4::doa2u_importer::FailCause::kNone;
    CHECK_LINES(ResultLinesFor(r, ud),
                Lines{"The DOA3 importer could not be downloaded (HTTP 500). Start the DOA3 import again. If it "
                      "fails again, download DOA2U-importer-abcdef012345.zip from the release page, delete the old "
                      "doa2u folder beside dead_or_alive_4.exe if there is one, and unzip the file so that the doa2u "
                      "folder sits beside dead_or_alive_4.exe."});
    r.outcome = Outcome::kUnpackFailed;
    r.detail = "doa2u/engine/x.dll: a link";
    r.asset.clear();
    CHECK_LINES(ResultLinesFor(r, ud),
                Lines{"The DOA3 importer download could not be unpacked (doa2u/engine/x.dll: a link). Nothing was "
                      "changed."});
  }
}

static void TestProgressText() {
  g_row = "progress_text";
  Progress p;
  CHECK(ProgressText(p) == "Waiting for the game to finish starting");
  p.step = Progress::Step::kDisc;
  p.disc_done = 25;
  p.disc_total = 100;
  CHECK(ProgressText(p) == "Copying the DOA3 files from the disc image");
  CHECK(ProgressFraction(p) == 0.25);
  p = {};
  p.step = Progress::Step::kStarting;
  CHECK(ProgressText(p) == "Starting the importer");
  p.step = Progress::Step::kImporter;
  const std::pair<const char*, const char*> words[] = {{"checking", "Checking the DOA3 files"},
                                                       {"templates", "Preparing the DOA4 template files"},
                                                       {"planning", "Planning the outfits"},
                                                       {"writing", "Writing the costumes"},
                                                       {"ready", "Finishing"},
                                                       {"newword", "Working"},
                                                       {"", "Working"}};
  for (const auto& [w, t] : words) {
    p.phase = w;
    CHECK(ProgressText(p) == t);
  }
  p.phase = "converting";
  p.done = 37;
  p.total = 95;
  CHECK(ProgressText(p) == "Converting: 37 of 95 jobs done");
  CHECK(ProgressFraction(p) == 37.0 / 95.0);
  p.eta_s = 475;
  CHECK(ProgressText(p) == "Converting: 37 of 95 jobs done (about 8 minutes left)");
}

static void TestLibraryVersion() {
  g_row = "library_version";
  const fs::path root = Fresh("ver");
  const fs::path exe = root / "exe", ud = root / "ud";
  CHECK(InstalledVersionFile(ud) == ud / "costumes" / "doa3" / "doa3-import.json");
  CHECK(BundledVersionFile(exe) == exe / "doa2u" / "importer" / "doa3_importer" / "data" / "version.json");
  CHECK(ReimportNote(ud, exe).empty());
  WriteFile(BundledVersionFile(exe), "{\"conversion_version\": 1, \"library_version\": 2}");
  CHECK(ReimportNote(ud, exe).empty());
  WriteFile(InstalledVersionFile(ud), "{\"conversion_version\": 1, \"library_version\": 1}\n");
  CHECK(ReimportNote(ud, exe) == kReimportLine);
  // DOA3's installed version is unaffected by DOA2U's doa2u-import.json or library_version 5 unless passed explicitly
  WriteFile(ud / "costumes" / "doa2u" / "doa2u-import.json", "{\"conversion_version\": 1, \"library_version\": 1}\n");
  WriteFile(InstalledVersionFile(ud), "{\"conversion_version\": 1, \"library_version\": 2}\n");
  CHECK(ReimportNote(ud, exe).empty());
  CHECK(ReimportNote(ud, exe, 3) == kReimportLine);
}

static std::string ReadAll(const fs::path& p);  // below

// The repository's root: works whether __FILE__ is absolute (Windows .bat) or repo-relative (POSIX runner, cwd tests/host).
static fs::path RepoRoot() {
  const fs::path file(__FILE__);
  return file.is_absolute() ? file.parent_path().parent_path().parent_path() : fs::path("..") / "..";
}

// 0.4.46 review B2: DOA3's library_version was 1 from its first release on while its conversion_version went up with
// every model fix, so a library with old models never got the note.
static void TestReimportNoteConversion() {
  namespace dl = doa4::doa2u_importer;
  const auto versions = [](int conversion) {
    return "{\"conversion_version\": " + std::to_string(conversion) + ", \"library_version\": 1}\n";
  };
  const fs::path tree = RepoRoot();
  const fs::path ours = tree / "tools" / "doa3_importer" / "data" / "version.json";
  const int now = ReadConversionVersion(ours).value_or(0);
  dl::Pin pin;
  pin.content_id = kPinId;
  pin.conversion_version = 1;  // DOA2U's, never DOA3's reference
  pin.doa3_conversion_version = now;
  g_row = "doa3_older_conversions";
  CHECK(now >= 6);  // this tree's own importer
  CHECK(ReadLibraryVersion(ours) == 1);
  for (const bool in_place : {false, true}) {  // before the importer download, and with the pinned importer in place
    const fs::path root = Fresh(in_place ? "conv_in_place" : "conv_due");
    const fs::path exe = MakeExe(root, true, true), ud = root / "ud";
    WriteFile(exe / "doa2u" / "importer.json", MarkerJson(in_place ? kPinId : kOtherId));
    WriteFile(BundledVersionFile(exe), in_place ? ReadAll(ours) : versions(3));  // due: the older importer's own file
    CHECK(PinConversionVersion(exe, pin) == (in_place ? std::optional<int>() : std::optional<int>(now)));
    for (int c = 1; c <= now; ++c) {
      WriteFile(InstalledVersionFile(ud), versions(c));
      CHECK(ReimportNote(ud, exe, std::nullopt, PinConversionVersion(exe, pin)).empty() == (c == now));
    }
    WriteFile(InstalledVersionFile(ud), "{\"library_version\": 1}\n");  // written before conversion_version existed
    CHECK(ReimportNote(ud, exe, std::nullopt, PinConversionVersion(exe, pin)) == kReimportLine);
  }
  // The tree ahead of the pinned importer: a new import writes the pinned importer's number, and the note must then go.
  g_row = "doa3_tree_ahead_of_pin";
  {
    const fs::path root = Fresh("conv_ahead");
    const fs::path exe = MakeExe(root, true, true), ud = root / "ud";
    pin.doa3_conversion_version = now + 1;
    WriteFile(exe / "doa2u" / "importer.json", MarkerJson(kPinId));
    WriteFile(BundledVersionFile(exe), versions(now));
    WriteFile(InstalledVersionFile(ud), versions(now));
    CHECK(ReimportNote(ud, exe, std::nullopt, PinConversionVersion(exe, pin)).empty());
    // the shared importer is the pinned one but has no DOA3 part (DecideDoa3): a download is due
    fs::remove(ImporterEntry(exe));
    CHECK(PinConversionVersion(exe, pin) == now + 1);
    pin.doa3_conversion_version = 0;  // not known
    CHECK(!PinConversionVersion(exe, pin));
    CHECK(!PinConversionVersion(exe, std::nullopt));
  }
}

static void TestBuildRequestAndDecideDoa3() {
  g_row = "build_request";
  const fs::path exe = "E:/DOA4 Online", ud = "C:/ud x", game = "D:/game", src = "F:/DOA3", log = "C:/ud x/l.log";
  const JobRequest r = BuildRequest(exe, ud, game, src, log);
#if defined(_WIN32)
  CHECK(PythonExe(exe) == exe / "doa2u" / "engine" / "_internal" / "python" / "python.exe");
  const fs::path want_probe = (exe / "dead_or_alive_4.exe").make_preferred();
#else
  CHECK(PythonExe(exe) == exe / "doa2u" / "engine" / "_internal" / "python" / "bin" / "python3");
  const fs::path want_probe = (exe / "dead_or_alive_4").make_preferred();
#endif
  CHECK(ImporterEntry(exe) == exe / "doa2u" / "importer" / "doa3_importer" / "__main__.py");
  CHECK(r.exe == PythonExe(exe));
  CHECK(r.cwd == exe / "doa2u" / "importer");
  CHECK(r.log == log);
  const std::vector<std::wstring> want = {L"-X",          L"utf8",
                                          L"-E",          L"-s",
                                          L"-B",          L"-m",
                                          L"doa3_importer", L"import",
                                          L"--user-data", ud.wstring(),
                                          L"--engine",    (exe / "doa2u" / "engine").wstring(),
                                          L"--game",      game.wstring(),
                                          L"--doa3",      src.wstring(),
                                          L"--probe-exe", want_probe.wstring(),
                                          L"--from-game", L"--progress"};
  CHECK(r.args == want);
  CHECK(DiscFolder(ud) == ud / "costumes_work" / "doa3-disc");

  g_row = "decide_doa3";
  namespace dl = doa4::doa2u_importer;
  dl::Pin pin;
  pin.name = "DOA2U-importer-0123456789ab.zip";
  pin.sha256 = "aa00bb11cc22dd33ee44ff5566778899aa00bb11cc22dd33ee44ff5566778899";
  pin.zip_bytes = 190840833;
  pin.unpacked_bytes = 452984833;
  pin.files = 783;
  pin.content_id = kPinId;
  pin.library_version = 1;

  // Self-built without python -> kMissing
  const fs::path e_no_py = MakeExe(Fresh("dec_nopy"), false, true);
  CHECK(DecideDoa3(e_no_py, std::nullopt) == dl::Need::kMissing);
  // Self-built with python, WITHOUT doa3_importer/__main__.py -> kMissing
  const fs::path e_no_entry = MakeExe(Fresh("dec_noentry"), true, false);
  CHECK(DecideDoa3(e_no_entry, std::nullopt) == dl::Need::kMissing);
  // Self-built with both -> kUse
  const fs::path e_ok = MakeExe(Fresh("dec_ok"), true, true);
  CHECK(DecideDoa3(e_ok, std::nullopt) == dl::Need::kUse);
  // Release with matching importer.json + python, WITHOUT doa3_importer/__main__.py -> kDownload
  const fs::path e_rel_no_entry = MakeExe(Fresh("dec_rel_noentry"), true, false);
  WriteFile(e_rel_no_entry / "doa2u" / "importer.json", MarkerJson(kPinId));
  CHECK(dl::Decide(e_rel_no_entry, pin) == dl::Need::kUse);
  CHECK(DecideDoa3(e_rel_no_entry, pin) == dl::Need::kDownload);
  // Release with matching importer.json + python + doa3_importer/__main__.py -> kUse
  WriteFile(ImporterEntry(e_rel_no_entry), "# entry\n");
  CHECK(DecideDoa3(e_rel_no_entry, pin) == dl::Need::kUse);
}

static void TestReadyFromFolder() {
  g_row = "flow_ready_folder";
  Env e = MakeEnv("ready");
  e.ud = e.root / doa4::PathFromUtf8("ud \xC3\x9Cn\xC3\xAF");
  fs::create_directories(e.ud);
  Fake f;
  f.chunks = kReadyChunks;
  f.folders.push_back(e.src);
  Flow flow(f.Make());
  flow.ChooseFolder();
  CHECK(flow.source() == e.src);
  CHECK(flow.Start(e.game, e.ud, e.exe));
  CHECK(flow.stage() == Stage::kResult);
  CHECK(flow.result() && flow.result()->outcome == Outcome::kReady);
  CHECK(f.pending_calls == (std::vector<bool>{true, false}));
  CHECK(f.source_calls == std::vector<fs::path>{e.src});
  CHECK(f.requests.size() == 1 && f.extracts == 0);
  if (f.requests.size() == 1) {
    const JobRequest want = BuildRequest(e.exe, e.ud, e.game, e.src, LogOf(e));
    CHECK(f.requests[0].exe == want.exe);
    CHECK(f.requests[0].args == want.args);
    CHECK(f.requests[0].cwd == want.cwd);
    CHECK(f.requests[0].log == LogOf(e));
  }
  CHECK(flow.result() && flow.result()->log == LogOf(e));
  CHECK_LINES(flow.ResultLines(), (Lines{S(kReadyLine), S(kRestartLine)}));
  CHECK(!flow.can_retry());
  CHECK(!flow.busy());
  CHECK(AnyHas(f.logs, "doa3: result kReady"));
  flow.Back();
  CHECK(flow.stage() == Stage::kChoose && flow.source() == e.src);
  CHECK(flow.Shutdown(std::chrono::milliseconds(0)));
}

static void TestRefusals() {
  g_row = "flow_refused";
  const std::pair<const char*, Outcome> codes[] = {
      {"wrong-doa3", Outcome::kWrongDoa3}, {"doa4-files-differ", Outcome::kGameFilesDiffer},
      {"no-space", Outcome::kNoSpace},     {"no-write", Outcome::kNoWriteAccess},
      {"read-error", Outcome::kReadError}, {"locked", Outcome::kFailed},
      {"other", Outcome::kFailed}};
  for (const auto& [code, outcome] : codes) {
    Env e = MakeEnv(std::string("ref_") + code);
    Fake f;
    f.exit = 1;
    f.chunks = {"@phase checking\nimport refused: x\r\n", std::string("@refused ") + code + " P:/x: why\n@result failed -\n"};
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == outcome);
    CHECK(flow.result() && flow.result()->detail == "P:/x: why");
    CHECK(f.pending_calls == std::vector<bool>{true});
    CHECK(flow.can_retry());
  }
}

static void TestIsoAndDiscPolicy() {
  g_row = "flow_iso";
  {
    Env e = MakeEnv("iso");
    const fs::path iso = e.root / "doa3.xiso.iso";
    WriteFile(iso, "x");
    Fake f;
    f.chunks = kReadyChunks;
    f.isos.push_back(iso);
    Flow flow(f.Make());
    flow.ChooseImage();
    CHECK(flow.source() == iso);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(f.extracts == 1);
    CHECK(f.order == (std::vector<std::string>{"extract", "start"}));
    CHECK(f.extract_image == iso);
    CHECK(f.extract_target == DiscFolder(e.ud));
    CHECK(f.requests.size() == 1 &&
          f.requests[0].args == BuildRequest(e.exe, e.ud, e.game, DiscFolder(e.ud) / "DOA3", LogOf(e)).args);
    CHECK(flow.result() && flow.result()->outcome == Outcome::kReady);
    CHECK(AnyHas(f.logs, "phase Copying the DOA3 files from the disc image"));
  }

  g_row = "flow_iso_outcomes";
  const std::pair<DiscResult::Outcome, Outcome> map[] = {{DiscResult::kNotDoa3, Outcome::kWrongDoa3},
                                                         {DiscResult::kReadError, Outcome::kReadError},
                                                         {DiscResult::kCancelled, Outcome::kCancelled},
                                                         {DiscResult::kNoWriteAccess, Outcome::kNoWriteAccess}};
  for (const auto& [disc, outcome] : map) {
    Env e2 = MakeEnv("isoout");
    WriteFile(e2.root / "d.xiso", "x");
    Fake f2;
    f2.chunks = {kReadyScript};
    f2.disc.outcome = disc;
    f2.disc.detail = "loadfile.afs";
    Flow flow2(f2.Make());
    flow2.SetSource(e2.root / "d.xiso");
    CHECK(flow2.Start(e2.game, e2.ud, e2.exe));
    CHECK(f2.requests.empty());
    CHECK(flow2.result() && flow2.result()->outcome == outcome);
    CHECK(flow2.result() && flow2.result()->detail == "loadfile.afs");
  }

  struct Case {
    const char* row;
    std::string script;
    int exit;
    bool cancel;
    bool removed;
    Outcome outcome;
  };
  const Case cases[] = {
      {"disc_ready_removed", kReadyScript, 0, false, true, Outcome::kReady},
      {"disc_wrong_removed", "@refused wrong-doa3 x\n@result failed -\n", 1, false, true, Outcome::kWrongDoa3},
      {"disc_differ_removed", "@refused doa4-files-differ x\n@result failed -\n", 1, false, true,
       Outcome::kGameFilesDiffer},
      {"disc_failed_kept", "@phase converting\n", 1, false, false, Outcome::kFailed},
      {"disc_readerror_kept", "@refused read-error x\n@result failed -\n", 1, false, false, Outcome::kReadError},
      {"disc_nowrite_kept", "@refused no-write x\n@result failed -\n", 1, false, false, Outcome::kNoWriteAccess},
      {"disc_cancelled_kept", "@phase converting\n", 0, true, false, Outcome::kCancelled},
  };
  for (const Case& c : cases) {
    g_row = c.row;
    Env e = MakeEnv(c.row);
    const fs::path iso = e.root / "d.iso";
    WriteFile(iso, "x");
    const fs::path kept = DiscFolder(e.ud) / "DOA3" / "loadfile.afs";
    WriteFile(kept, "afs");
    Fake f;
    f.chunks = {c.script};
    f.exit = c.exit;
    if (c.cancel) {
      f.real_thread = true;
      f.until_kill = true;
    }
    Flow flow(f.Make());
    flow.SetSource(iso);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    if (c.cancel) {
      const auto end = Clock::now() + std::chrono::seconds(3);
      while (f.job->running_calls.load() < 2 && Clock::now() < end)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      flow.Cancel();
      CHECK(f.PumpUntilResult(flow));
      if (f.thread.joinable()) f.thread.join();
    }
    CHECK(flow.result() && flow.result()->outcome == c.outcome);
    CHECK(fs::exists(kept) == !c.removed);
    CHECK(fs::exists(DiscFolder(e.ud)) == !c.removed);
  }
}

static void TestStartChecksAndQueue() {
  g_row = "flow_missing_python";
  {
    Env e = MakeEnv("missing_py");
    fs::remove(PythonExe(e.exe));
    Fake f;
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kMissingImporter);
    CHECK(flow.result() && flow.result()->detail == doa4::Utf8(PythonExe(e.exe)));
    CHECK_LINES(flow.ResultLines(), Lines{S(kMissingImporterLine)});
    CHECK(f.pending_calls.empty() && f.run_asyncs == 0);
  }
  g_row = "flow_missing_doa3_entry";
  {
    Env e = MakeEnv("missing_entry");
    fs::remove(ImporterEntry(e.exe));
    Fake f;
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kMissingImporter);
    CHECK(flow.result() && flow.result()->detail == doa4::Utf8(ImporterEntry(e.exe)));
    CHECK_LINES(flow.ResultLines(), Lines{S(kMissingImporterLine)});
    CHECK(f.pending_calls.empty() && f.run_asyncs == 0);
  }
  g_row = "flow_unsupported";
  {
    Env e = MakeEnv("unsupported");
    Fake f;
    f.windows = false;
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kUnsupported);
    CHECK_LINES(flow.ResultLines(), Lines{S(kUnsupportedLine)});
  }
  g_row = "flow_no_space";
  {
    Env e = MakeEnv("space");
    Fake f;
    f.free = kImportPeakBytes - 1;
    f.chunks = kReadyChunks;
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kNoSpace);
    CHECK_LINES(flow.ResultLines(),
                Lines{"Needs 2048 MB free in " + doa4::Utf8(e.ud) + "; 2048 MB free. Nothing was changed."});
  }
  g_row = "flow_no_space_iso";
  {
    Env e = MakeEnv("space_iso");
    WriteFile(e.root / "d.iso", "x");
    Fake f;
    f.free = kImportPeakBytes;
    f.chunks = kReadyChunks;
    Flow flow(f.Make());
    flow.SetSource(e.root / "d.iso");
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kNoSpace);
    CHECK(flow.result() && flow.result()->bytes_needed == kImportPeakBytes + kDiscExtractBytes);
    CHECK(f.extracts == 0);
  }
  g_row = "flow_space_iso_planned";  // 0.4.46 review B3
  {
    Env e = MakeEnv("space_iso_planned");
    WriteFile(e.root / "d.iso", "x");
    Fake f;
    f.free = kImportPeakBytes + 1000;
    f.chunks = kReadyChunks;
    std::optional<uint64_t> bytes = 1001;
    Effects fx = f.Make();
    fx.disc_bytes = [&](const fs::path&) { return bytes; };
    Flow flow(fx);
    flow.SetSource(e.root / "d.iso");
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kNoSpace);
    CHECK(flow.result() && flow.result()->bytes_needed == kImportPeakBytes + 1001);
    bytes = 1000;
    flow.Back();
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kReady);
  }
  g_row = "flow_queue";
  {
    Env e = MakeEnv("queue");
    Fake f;
    f.swap = false;
    f.chunks = kReadyChunks;
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.stage() == Stage::kQueued && flow.busy());
    flow.Tick();
    CHECK(f.run_asyncs == 0);
    f.swap = true;
    flow.Tick();
    CHECK(f.run_asyncs == 1 && f.requests.size() == 1);
    CHECK(flow.result() && flow.result()->outcome == Outcome::kReady);
  }
  g_row = "flow_queue_space";
  {
    Env e = MakeEnv("queue_space");
    Fake f;
    f.swap = false;
    f.chunks = kReadyChunks;
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    f.free = kImportPeakBytes - 1;
    f.swap = true;
    flow.Tick();
    CHECK(f.run_asyncs == 0);
    CHECK(flow.result() && flow.result()->outcome == Outcome::kNoSpace);
    CHECK(f.pending_calls == std::vector<bool>{true});
  }
}

static fs::path MarkerOf(const Env& e) { return e.ud / "costumes_work" / "doa3.ready"; }
static fs::path NewManifestOf(const Env& e) { return e.ud / "costumes_work" / "doa3.new" / "manifest.txt"; }
static std::string ReadAll(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}
static const std::string kFakeMarker = "0123456789abcdef0123456789abcdef01234567\n";

static void TestReadyMarkerAndShutdown() {
  g_row = "flow_marker_cancel";
  {
    Env e = MakeEnv("marker_cancel");
    WriteFile(NewManifestOf(e), "manifest\n");
    Fake f;
    f.real_thread = true;
    f.until_kill = true;
    f.chunks = {"@phase converting\n@progress 9 9\n@phase writing\n"};
    f.marker = MarkerOf(e);
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    const auto end = Clock::now() + std::chrono::seconds(3);
    while (f.job->running_calls.load() < 3 && Clock::now() < end)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(ReadAll(MarkerOf(e)) == kFakeMarker);
    flow.Cancel();
    CHECK(f.PumpUntilResult(flow));
    if (f.thread.joinable()) f.thread.join();
    CHECK(flow.result() && flow.result()->outcome == Outcome::kCancelled);
    CHECK(!fs::exists(MarkerOf(e)));
    CHECK(ReadAll(NewManifestOf(e)) == "manifest\n");
    CHECK(AnyHas(f.logs, "doa3.ready removed"));
  }
  g_row = "flow_marker_failed";
  {
    Env e = MakeEnv("marker_failed");
    Fake f;
    f.chunks = {"@phase writing\n"};
    f.exit = 1;
    f.marker = MarkerOf(e);
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kFailed);
    CHECK(!fs::exists(MarkerOf(e)));
  }
  g_row = "flow_marker_ready";
  {
    Env e = MakeEnv("marker_ready");
    Fake f;
    f.chunks = kReadyChunks;
    f.marker = MarkerOf(e);
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kReady);
    CHECK(ReadAll(MarkerOf(e)) == kFakeMarker);
  }
  g_row = "flow_marker_before_kept";
  {
    Env e = MakeEnv("marker_before");
    WriteFile(MarkerOf(e), "earlier\n");
    Fake f;
    f.chunks = {"@phase checking\n"};
    f.exit = 1;
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kFailed);
    CHECK(ReadAll(MarkerOf(e)) == "earlier\n");
  }
  g_row = "flow_shutdown";
  {
    Env e = MakeEnv("shutdown");
    Fake f;
    f.real_thread = true;
    f.until_kill = true;
    f.kills_needed = 2;
    f.chunks = {"@phase converting\n"};
    f.marker = MarkerOf(e);
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    const auto end = Clock::now() + std::chrono::seconds(3);
    while (f.job->running_calls.load() < 3 && Clock::now() < end)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(flow.Shutdown(std::chrono::milliseconds(2000)));
    CHECK(!fs::exists(MarkerOf(e)));
    CHECK(f.job->kills.load() >= 2);
    if (f.thread.joinable()) f.thread.join();
    CHECK(!flow.Start(e.game, e.ud, e.exe));
  }
  g_row = "flow_shutdown_bound";
  {
    Env e = MakeEnv("shutdown_bound");
    Fake f;
    f.real_thread = true;
    f.until_kill = true;
    f.kills_needed = 1 << 30;
    f.chunks = {"@phase converting\n"};
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    const auto end = Clock::now() + std::chrono::seconds(3);
    while (f.job->running_calls.load() < 3 && Clock::now() < end)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::thread releaser([st = f.job] {
      std::this_thread::sleep_for(std::chrono::milliseconds(1500));
      st->release = true;
    });
    const bool ended = flow.Shutdown(std::chrono::milliseconds(200));
    CHECK(!ended);
    f.Pump();
    const int posts_at = f.post_count.load();
    releaser.join();
    if (f.thread.joinable()) f.thread.join();
    CHECK(f.post_count.load() == posts_at);
  }
}

static void TestOldBytes() {
  g_row = "flow_old_bytes";
  Env e = MakeEnv("old");
  WriteFile(e.ud / "costumes_old" / "doa3-20261201-000000" / "a" / "x.bin", std::string(1000, 'a'));
  WriteFile(e.ud / "costumes_old" / "doa3.new-20261202-000000" / "b.bin", std::string(1 << 20, 'b'));
  WriteFile(e.ud / "costumes_old" / "doa2u-20261101-000000" / "c.bin", std::string(5000, 'c'));
  WriteFile(e.ud / "costumes_old" / "doa3-loose-file.txt", std::string(7, 'd'));
  Fake f;
  f.chunks = kReadyChunks;
  Flow flow(f.Make());
  flow.SetSource(e.src);
  CHECK(flow.Start(e.game, e.ud, e.exe));
  CHECK(flow.result() && flow.result()->outcome == Outcome::kReady);
  CHECK(flow.result() && flow.result()->old_bytes == 1000 + (1u << 20));
  CHECK(flow.result() && flow.result()->old_folders == 2);
  CHECK_LINES(flow.ResultLines(),
              (Lines{S(kReadyLine), S(kRestartLine),
                     "Earlier DOA3 costume copies in " + doa4::Utf8(e.ud / "costumes_old") + " take 2 MB."}));
}

static void TestSharedDownloadAndExtractCancel() {
  namespace dl = doa4::doa2u_importer;
  using Step = dl::GetProgress::Step;
  dl::Pin pin;
  pin.name = "DOA2U-importer-0123456789ab.zip";
  pin.sha256 = "aa00bb11cc22dd33ee44ff5566778899aa00bb11cc22dd33ee44ff5566778899";
  pin.zip_bytes = 190840833;
  pin.unpacked_bytes = 452984833;
  pin.files = 783;
  pin.content_id = kPinId;
  pin.library_version = 1;

  const std::string kNoteText =
      "The first import downloads the DOA3 importer from GitHub (about 183 MB, about 433 MB on disk).";

  g_row = "download_before_extract";
  {
    Env e = MakeEnv("dl_extract");
    fs::remove_all(e.exe / "doa2u");
    WriteFile(e.root / "d.iso", "x");
    Fake f;
    f.pin = pin;
    f.exe_folder = e.exe;
    f.chunks = kReadyChunks;
    f.get_install = true;
    f.get_posts = {{Step::kDownload, 47185921, 190840833}, {Step::kUnpack, 300, 783}};
    Flow flow(f.Make());
    CHECK(flow.DownloadNote() == kNoteText);
    flow.SetSource(e.root / "d.iso");
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(f.gets == 1 && f.extracts == 1 && f.requests.size() == 1);
    CHECK(f.order == (std::vector<std::string>{"get", "extract", "start"}));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kReady);
    CHECK(flow.DownloadNote().empty());
    CHECK(AnyHas(f.logs, "phase Downloading the DOA3 importer: 0 of 183 MB"));
    CHECK(AnyHas(f.logs, "phase Unpacking the DOA3 importer: 300 of 783 files"));
  }
  g_row = "download_note_cache";
  {
    Env e = MakeEnv("note_cache");
    WriteFile(PythonExe(e.exe), "MZ");
    Fake f;
    f.pin = pin;
    f.exe_folder = e.exe;
    f.defer = true;
    f.chunks = kReadyChunks;
    f.get_install = true;
    Flow flow(f.Make());
    CHECK(flow.DownloadNote() == kNoteText);
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    InstallImporter(e.exe, kPinId);
    CHECK(DecideDoa3(e.exe, f.pin) == dl::Need::kUse);
    CHECK(flow.DownloadNote() == kNoteText);  // cached until Finish
    f.RunQueued();
    CHECK(f.gets == 1);
    CHECK(flow.result() && flow.result()->outcome == Outcome::kReady);
    CHECK(flow.DownloadNote().empty());  // invalidated by Finish
  }
  g_row = "outdated_doa2u_without_doa3_entry_triggers_download";
  {
    Env e = MakeEnv("outdated_d2u");
    WriteFile(e.exe / "doa2u" / "importer.json", MarkerJson(kPinId));
    fs::remove(ImporterEntry(e.exe));
    Fake f;
    f.pin = pin;
    f.exe_folder = e.exe;
    f.chunks = kReadyChunks;
    f.get_install = true;
    Flow flow(f.Make());
    CHECK(flow.DownloadNote() == kNoteText);
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(f.gets == 1 && f.requests.size() == 1);
    CHECK(flow.result() && flow.result()->outcome == Outcome::kReady);
  }
  g_row = "post_get_importer_still_missing_doa3_entry";
  {
    Env e = MakeEnv("post_get_no_entry");
    WriteFile(e.exe / "doa2u" / "importer.json", MarkerJson(kPinId));
    fs::remove(ImporterEntry(e.exe));
    WriteFile(e.root / "d.iso", "x");
    Fake f;
    f.pin = pin;
    f.exe_folder = e.exe;
    f.chunks = kReadyChunks;
    f.get_install = false;
    f.get_result.outcome = dl::GetResult::Outcome::kOk;
    f.get_result.downloaded = false;
    Flow flow(f.Make());
    flow.SetSource(e.root / "d.iso");
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(f.gets == 1 && f.extracts == 0 && f.requests.empty());
    CHECK(flow.result() && flow.result()->outcome == Outcome::kMissingImporter);
    CHECK(flow.result() && flow.result()->detail == doa4::Utf8(ImporterEntry(e.exe)));
    CHECK_LINES(flow.ResultLines(), Lines{S(kMissingImporterLine)});
  }
  g_row = "extract_cancel";
  {
    Env e = MakeEnv("xcancel");
    WriteFile(e.root / "d.iso", "x");
    const fs::path kept = DiscFolder(e.ud) / "DOA3" / "loadfile.afs";
    WriteFile(kept, "afs");
    Fake f;
    f.real_thread = true;
    f.extract_wait_cancel = true;
    Flow flow(f.Make());
    flow.SetSource(e.root / "d.iso");
    CHECK(flow.Start(e.game, e.ud, e.exe));
    const auto end = Clock::now() + std::chrono::seconds(3);
    while (!f.extract_started.load() && Clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    flow.Cancel();
    CHECK(f.PumpUntilResult(flow));
    if (f.thread.joinable()) f.thread.join();
    CHECK(f.extract_saw_cancel.load());
    CHECK(flow.result() && flow.result()->outcome == Outcome::kCancelled);
    CHECK(f.requests.empty());
    CHECK(fs::exists(kept));
  }
  g_row = "space_same_and_other_drive";
  {
    const uint64_t game_need = pin.zip_bytes + pin.unpacked_bytes;
    Env e = MakeEnv("space_other");
    fs::remove_all(e.exe / "doa2u");
#ifdef _WIN32
    const fs::path exe = fs::path(std::wstring(L"\\\\?\\") + e.exe.wstring());
#else
    const fs::path exe = e.exe;
#endif
    Fake f;
    f.pin = pin;
    f.chunks = kReadyChunks;
    f.get_install = true;
    f.free_by[e.ud] = kImportPeakBytes;
    f.free_by[exe] = game_need - 1;
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kNoSpace);
    CHECK(flow.result() && flow.result()->space_folder == exe);
    CHECK(flow.result() && flow.result()->bytes_needed == game_need);
  }
#ifdef _WIN32
  g_row = "space_same_drive";
  {
    Env e = MakeEnv("space_same");
    fs::remove_all(e.exe / "doa2u");
    CHECK(dl::SameDrive(e.ud, e.exe));
    const uint64_t game_need = pin.zip_bytes + pin.unpacked_bytes;
    const uint64_t need = kImportPeakBytes + game_need;
    Fake f;
    f.pin = pin;
    f.chunks = kReadyChunks;
    f.get_install = true;
    f.free_by[e.ud] = need - 1;
    f.free_by[e.exe] = 0;
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kNoSpace);
    CHECK(flow.result() && flow.result()->bytes_needed == need && flow.result()->bytes_free == need - 1);
    CHECK(flow.result() && flow.result()->space_folder.empty());
  }
#endif
  g_row = "download_note_not_windows";
  {
    Env e = MakeEnv("note_not_win");
    fs::remove_all(e.exe / "doa2u");
    Fake off;
    off.pin = pin;
    off.exe_folder = e.exe;
    off.windows = false;
    Flow flow_off(off.Make());
    CHECK(flow_off.DownloadNote().empty());
  }
  g_row = "download_fail_causes";
  {
    using FC = dl::FailCause;
    using GO = dl::GetResult::Outcome;
    const struct {
      GO get;
      FC cause;
      const char* detail;
      const char* expected_substr;
    } cases[] = {
        {GO::kDownloadFailed, FC::kNoFileYet, "this release has no importer file yet", "Try again later."},
        {GO::kDownloadFailed, FC::kNotWritten, "the download could not be written", "drive has free space"},
        {GO::kDownloadFailed, FC::kOtherCopy, "another copy of the game is downloading the importer",
         "Wait until the other copy"},
        {GO::kUnpackFailed, FC::kPathTooLong, "the game folder's path is too long", "Move the game folder"},
        {GO::kCancelled, FC::kNone, "", "Import cancelled."},
    };
    for (const auto& c : cases) {
      Env e = MakeEnv("dl_fail");
      fs::remove_all(e.exe / "doa2u");
      Fake f;
      f.pin = pin;
      f.get_result.outcome = c.get;
      f.get_result.cause = c.cause;
      f.get_result.detail = c.detail;
      Flow flow(f.Make());
      flow.SetSource(e.src);
      CHECK(flow.Start(e.game, e.ud, e.exe));
      CHECK(AnyHas(flow.ResultLines(), c.expected_substr));
    }
  }
}

static void TestEdgeBehaviors() {
  g_row = "flow_log_path_crlf_torn";
  {
    Env e = MakeEnv("logpath");
    WriteFile(LogOf(e), "@phase ready\n@result ready C:/old/r.json\n");
    Fake f;
    f.log_suffix = "-2";
    f.chunks = {"@phase checking\r\n@progress 1 2\r\n@phase converting\r\n"};
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kFailed);
    CHECK(flow.result() && flow.result()->log == (e.ud / "costumes_work" / "doa3-import-20261208-150000-2.log"));
  }
  {
    Env e = MakeEnv("torn");
    Fake f;
    f.chunks = {"@phase ready\n@result ready C:/ud/r.json"};  // no LF
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kFailed);
    CHECK(flow.result() && flow.result()->detail == "the importer ended without a result");
  }
  g_row = "flow_eta_and_progress_posts";
  {
    Env e = MakeEnv("eta");
    Fake f;
    f.chunks = {"@phase converting\n@progress 0 20\n", "@progress 3 20\n", "@progress 5 20\n",
                "@progress 10 20\n", "@result ready C:/ud/r.json\n"};
    int last_eta = -999;
    Flow flow(f.Make());
    f.after_post = [&] {
      if (flow.progress().phase == "converting" && flow.progress().done == 5) last_eta = flow.progress().eta_s;
    };
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(last_eta == 360);
    CHECK(flow.result() && flow.result()->outcome == Outcome::kReady);
    f.after_post = nullptr;
  }
  g_row = "flow_start_failures_and_back";
  {
    Env e = MakeEnv("startfail");
    Fake f;
    f.start_throw = true;
    Flow flow(f.Make());
    CHECK(!flow.back_offered());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kFailed);
    CHECK(flow.back_offered());
    flow.Back();
    CHECK(flow.stage() == Stage::kChoose);
    f.start_throw = false;
    f.start_null = true;
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == Outcome::kFailed);
    CHECK(Has(flow.result()->detail, "CreateProcessW failed"));
  }
  g_row = "flow_cancel_before_worker_and_no_dtor_cancel";
  {
    Env e = MakeEnv("early_cancel");
    Fake f;
    f.defer = true;
    f.chunks = kReadyChunks;
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    flow.Cancel();
    f.RunQueued();
    CHECK(f.requests.empty());
    CHECK(flow.result() && flow.result()->outcome == Outcome::kCancelled);
  }
  {
    Env e = MakeEnv("nodtor");
    Fake f;
    f.real_thread = true;
    f.until_kill = true;
    f.chunks = {"@phase converting\n"};
    {
      Flow flow(f.Make());
      flow.SetSource(e.src);
      CHECK(flow.Start(e.game, e.ud, e.exe));
      const auto end = Clock::now() + std::chrono::seconds(3);
      while (f.job->running_calls.load() < 3 && Clock::now() < end)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      f.Pump();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CHECK(f.job->kills.load() == 0);
    f.job->release = true;
    if (f.thread.joinable()) f.thread.join();
    f.Pump();
    CHECK(f.job->destroyed.load());
  }
}

// ---- Failed costumes (0.4.46 review B1; the report reader and the texts' plurals are the DOA2U suite's rows) ----------
static std::string ReportText(bool failed) {
  return std::string("{\n \"failed\": [") +
         (failed ? "\n  {\n   \"asset\": \"kas04\",\n   \"reason\": \"failed twice\",\n   \"route\": \"editor\"\n  }\n " : "") +
         "],\n \"plan_failures\": [],\n \"result\": \"ready\",\n \"skipped\": []\n}\n";
}
static std::string ManifestOf(int outfits, const std::string& rows = "none") {
  std::string text = "doa4-costumes 2\n";
  for (int i = 0; i < outfits; ++i) text += "outfit 1 kas" + std::to_string(i) + " 1 " + rows + "\nbody a.tpr a.cat\n";
  return text;
}

static void TestFailedCostumes() {
  struct Case {
    const char* row;
    int made, have;
    std::string report;
    Outcome want;
    Lines lines;  // the log line of kKeptInstalled is added below
    std::string have_rows = "none";
  };
  const std::vector<Case> cases = {
      {"failed_smaller_kept", 4, 5, ReportText(true), Outcome::kKeptInstalled,
       {"1 costume could not be converted, so this import has fewer costumes (4) than the ones you have (5). The ones you "
        "have stay in use.",
        "Importing again may fix it."}},
      {"failed_not_smaller", 5, 5, ReportText(true), Outcome::kReady,
       {S(kReadyLine), "1 costume could not be converted. Importing again after the restart may fix it.",
        S(kRestartLine)}},
      {"failed_fewer_looks_kept", 5, 5, ReportText(true), Outcome::kKeptInstalled,
       {"1 costume could not be converted, so this import has fewer costumes or hairstyles than the ones you have. The "
        "ones you have stay in use.",
        "Importing again may fix it."},
       "h0,none"},
      {"smaller_without_failures", 1, 5, ReportText(false), Outcome::kReady, {S(kReadyLine), S(kRestartLine)}},
      {"failed_report_missing", 4, 5, "", Outcome::kReady, {S(kReadyLine), S(kRestartLine)}},
  };
  for (const Case& c : cases) {
    g_row = c.row;
    Env e = MakeEnv(c.row);
    const fs::path work = e.ud / "costumes_work", report = work / "doa3-import-1.json";
    WriteFile(e.ud / "costumes" / "doa3" / "manifest.txt", ManifestOf(c.have, c.have_rows));
    Fake f;
    f.chunks = {"@phase ready\n@result ready " + doa4::Utf8Generic(report) + "\n"};
    f.writes = [&] {
      WriteFile(work / "doa3.new" / "manifest.txt", ManifestOf(c.made));
      WriteFile(work / "doa3.ready", "marker\n");
      if (!c.report.empty()) WriteFile(report, c.report);
    };
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    CHECK(flow.result() && flow.result()->outcome == c.want);
    const bool kept = c.want == Outcome::kKeptInstalled;
    CHECK(fs::exists(work / "doa3.ready") == !kept);
    CHECK(ReadAll(work / "doa3.new" / "manifest.txt") == ManifestOf(c.made));
    CHECK(ReadAll(e.ud / "costumes" / "doa3" / "manifest.txt") == ManifestOf(c.have, c.have_rows));
    Lines want = c.lines;
    if (kept) want.push_back("Log: " + doa4::Utf8(LogOf(e)));
    CHECK_LINES(flow.ResultLines(), want);
    CHECK(flow.can_retry() == kept && flow.back_offered() == kept);
    CHECK(f.pending_calls == (kept ? std::vector<bool>{true} : std::vector<bool>{true, false}));
    CHECK(AnyHas(f.logs, "doa3-import-1.json could not be read") == c.report.empty());
  }
  g_row = "kept_name";
  CHECK(OutcomeName(Outcome::kKeptInstalled) == "kKeptInstalled");
}

#if defined(_WIN32)
// `file` opened for this test alone, so that nothing else can read it; close it with fclose.
static std::FILE* HoldAlone(const fs::path& file) {
  std::FILE* held = nullptr;
  for (int i = 0; i < 100 && !held; ++i) {  // the PC's own scanner may hold a file just written
    if (i > 0) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    held = _fsopen(file.string().c_str(), "rb", _SH_DENYRW);
  }
  CHECK(held != nullptr);
  return held;
}
#endif

// 0.4.46 review: an installed library with a damaged file never stops the import that repairs it; one that cannot be read
// just now is kept when the import has failures. 5 costumes are installed.
static void TestInstalledFiles() {
  struct Case {
    const char* row;
    int made;
    bool failed;
    const char* damaged;  // a file of the installed library with wrong content; "" for none
    const char* busy;     // a file under <ud> that cannot be read while the import is judged; "" for none
    Outcome want;
    const char* line;  // part of the result text
  };
  const std::vector<Case> cases = {
      {"installed_damaged", 4, true, "a.tpr", "", Outcome::kReady, "Importing again after the restart may fix it."},
#if defined(_WIN32)
      {"installed_busy", 4, true, "", "costumes/doa3/a.tpr", Outcome::kKeptInstalled,
       "fewer costumes (4) than the ones you have (5)."},
      {"installed_busy_manifest", 6, true, "", "costumes/doa3/manifest.txt", Outcome::kKeptInstalled,
       "1 costume could not be converted, and this import could not be compared with the costumes you have. The ones you "
       "have stay in use."},
      // ... but an import without failures is installed, smaller or larger: only failures need the comparison
      {"clean_over_busy_manifest", 6, false, "", "costumes/doa3/manifest.txt", Outcome::kReady, kReadyLine.data()},
      {"clean_smaller_over_busy_manifest", 4, false, "", "costumes/doa3/manifest.txt", Outcome::kReady,
       kReadyLine.data()},
      {"new_busy_manifest", 1, true, "", "costumes_work/doa3.new/manifest.txt", Outcome::kKeptInstalled,
       "1 costume could not be converted, and this import could not be compared with the costumes you have. The ones you "
       "have stay in use."},
      {"new_busy_repairs", 1, true, "a.tpr", "costumes_work/doa3.new/manifest.txt", Outcome::kReady,
       "Importing again after the restart may fix it."},
#endif
  };
  const std::string file_line = "file a.tpr 3 a9993e364706816aba3e25717850c26c9cd0d89d\n";  // "abc"
  for (const Case& c : cases) {
    g_row = c.row;
    Env e = MakeEnv(c.row);
    const fs::path work = e.ud / "costumes_work", report = work / "doa3-import-1.json", C = e.ud / "costumes" / "doa3";
    WriteFile(C / "manifest.txt", ManifestOf(5) + file_line);
    WriteFile(C / "a.tpr", "abc");
    if (*c.damaged) WriteFile(C / c.damaged, std::string(3, '\0'));
    Fake f;
    std::FILE* held = nullptr;
    f.chunks = {"@phase ready\n@result ready " + doa4::Utf8Generic(report) + "\n"};
    f.writes = [&] {
      WriteFile(work / "doa3.new" / "manifest.txt", ManifestOf(c.made) + file_line);
      WriteFile(work / "doa3.ready", "marker\n");
      WriteFile(report, ReportText(c.failed));
#if defined(_WIN32)
      if (*c.busy) held = HoldAlone(e.ud / c.busy);
#endif
    };
    Flow flow(f.Make());
    flow.SetSource(e.src);
    CHECK(flow.Start(e.game, e.ud, e.exe));
    if (held) std::fclose(held);
    CHECK(flow.result() && flow.result()->outcome == c.want);
    CHECK(fs::exists(work / "doa3.ready") == (c.want == Outcome::kReady));
    CHECK(AnyHas(flow.ResultLines(), c.line));
    if (*c.damaged) CHECK(AnyHas(f.logs, "a.tpr does not hold what the import wrote"));
  }
}

// 0.4.46 review B5: as the DOA2U suite's TestFinishedLibraryKept.
static void TestFinishedLibraryKept() {
  g_row = "finished_then_failed";
  Env e = MakeEnv("finished_failed");
  const std::string manifest = "doa4-costumes 2\noutfit 1 kas01 1 none\n";
  WriteFile(NewManifestOf(e), manifest);
  WriteFile(MarkerOf(e), doa4::gamefiles::Sha1Hex(manifest.data(), manifest.size()) + "\n");
  Fake f;
  f.chunks = {"@phase converting\n"};
  f.exit = 1;
  bool there = true;
  f.writes = [&] {  // importer.py's leftover rule: a library it finds there is moved away, its marker removed
    there = fs::exists(MarkerOf(e)) || fs::exists(NewManifestOf(e));
    fs::remove_all(NewManifestOf(e).parent_path());
    fs::remove(MarkerOf(e));
  };
  Flow flow(f.Make());
  flow.SetSource(e.src);
  CHECK(flow.Start(e.game, e.ud, e.exe));
  CHECK(flow.result() && flow.result()->outcome == Outcome::kFailed);
  CHECK(!there);
  CHECK(doa4::doa2u_import::CompleteSwapAtStartFor(kSwapGame, e.ud, nullptr, {}).empty());
  CHECK(ReadAll(e.ud / "costumes" / "doa3" / "manifest.txt") == manifest);
}

int main() {
  TestTexts();
  TestDecideStartup();
  TestFormatMB();
  TestOutcomeForRefusal();
  TestChildLines();
  TestJudgeChild();
  TestResultLines();
  TestProgressText();
  TestLibraryVersion();
  TestReimportNoteConversion();
  TestBuildRequestAndDecideDoa3();
  TestReadyFromFolder();
  TestRefusals();
  TestIsoAndDiscPolicy();
  TestStartChecksAndQueue();
  TestReadyMarkerAndShutdown();
  TestFailedCostumes();
  TestInstalledFiles();
  TestFinishedLibraryKept();
  TestOldBytes();
  TestSharedDownloadAndExtractCancel();
  TestEdgeBehaviors();
  std::error_code ec;
  fs::remove_all(TempRoot(), ec);
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
