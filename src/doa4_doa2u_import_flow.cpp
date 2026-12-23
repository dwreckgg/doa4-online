// The DOA2U one-pick import's screen logic. See doa4_doa2u_import_flow.h.

#include "doa4_doa2u_import_flow.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <exception>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>
#include <system_error>
#include <thread>

#include "doa4_doa2u_import_runner.h"
#include "doa4_doa2u_import_swap.h"
#include "doa4_utf8.h"

namespace doa4::doa2u_import {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

// What a posted callback checks before it touches the Flow: ~Flow clears `flow` (UI thread) and drops the owner.
struct Token {
  Flow* flow = nullptr;
};

// What the worker holds instead of the Flow. Everything above `cancel` is fixed before run_async.
struct Run {
  std::function<void(std::function<void()>)> post;
  StartJobFn start_job;
  ExtractFn extract_disc;
  GetImporterFn get_importer;
  bool download = false;    // Start's Decide said kDownload (P15: the worker never reads the folder again)
  doa2u_importer::Pin pin;  // download only: the release pin
  int poll_ms = 250;
  fs::path exe_folder, user_data, game_root, source, log;
  bool image = false;
  std::weak_ptr<Token> token;

  std::atomic<bool> cancel{false};
  std::mutex m;
  std::condition_variable cv;
  bool finished = false;     // under m: the worker has posted its result and touches nothing more
  bool abandoned = false;    // under m: Shutdown gave up waiting; the worker calls post no more (the app may be gone)
  std::shared_ptr<Job> job;  // under m: the running child (Shutdown kills it)
  // Every site that takes m: FlowBridge::Post (the post enqueue), Work (finished), Body (job set and reset) on the
  // worker, and Shutdown on the UI thread, which releases m while it waits on cv. None waits for the UI thread to run
  // anything while holding m: post only queues (on Win32 CallInUIThread retries PostMessage while the queue is full, a
  // wait for room in the queue, not for the UI thread).
  // Residual: Shutdown's own wait to take m sits outside its bound; it waits only while a post holds m, which is long
  // only when the UI message queue is full.
};

namespace {

constexpr size_t kPlainMax = 300;
constexpr std::chrono::milliseconds kShutdownKillEvery{20};

std::string ExitText(int code) {
  const unsigned u = unsigned(code);
  if (u <= 255) return std::to_string(u);
  char buf[16];
  std::snprintf(buf, sizeof buf, "0x%08X", u);
  return buf;
}

std::string LocalStampNow() {
  const std::time_t now = std::time(nullptr);
  std::tm tm{};
#if defined(_WIN32)
  localtime_s(&tm, &now);
#else
  localtime_r(&now, &tm);
#endif
  char buf[32];
  std::strftime(buf, sizeof buf, "%Y%m%d-%H%M%S", &tm);
  return buf;
}

// At most `max` bytes, never cutting a UTF-8 sequence.
std::string Clip(std::string_view text, size_t max) {
  if (text.size() <= max) return std::string(text);
  size_t n = max;
  while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) --n;
  return std::string(text.substr(0, n));
}

bool RemovesDisc(Outcome o) {
  return o == Outcome::kReady || o == Outcome::kWrongDoa2u || o == Outcome::kGameFilesDiffer;
}

bool SameProgress(const Progress& a, const Progress& b) {
  return a.step == b.step && a.phase == b.phase && a.done == b.done && a.total == b.total &&
         a.disc_done == b.disc_done && a.disc_total == b.disc_total && a.get_done == b.get_done &&
         a.get_total == b.get_total;
}

Result Make(Outcome o, std::string detail = {}) {
  Result r;
  r.outcome = o;
  r.detail = std::move(detail);
  return r;
}

// The folders <ud>/costumes_old/doa2u* and the bytes of every file under them.
void SumOld(const fs::path& user_data, Result& r) {
  std::error_code ec;
  const fs::path old = user_data / "costumes_old";
  for (fs::directory_iterator it(old, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = Utf8(it->path().filename());
    std::error_code ec2;
    if (name.rfind("doa2u", 0) != 0 || !it->is_directory(ec2)) continue;
    ++r.old_folders;
    for (fs::recursive_directory_iterator f(it->path(), ec2), fend; !ec2 && f != fend; f.increment(ec2)) {
      std::error_code ec3;
      if (f->is_regular_file(ec3)) {
        const uint64_t size = f->file_size(ec3);
        if (!ec3) r.old_bytes += size;
      }
    }
  }
}

// The ready marker M = <ud>/costumes_work/doa2u.ready (swap.h) as one Seen: its bytes and write time; nullopt when it
// is absent or cannot be read.
struct Seen {
  std::string bytes;
  fs::file_time_type time;
  bool operator==(const Seen&) const = default;
};
fs::path ReadyMarker(const fs::path& user_data) { return user_data / "costumes_work" / "doa2u.ready"; }
std::optional<Seen> SeeMarker(const fs::path& m) {
  std::error_code ec;
  Seen s;
  s.time = fs::last_write_time(m, ec);
  if (ec) return std::nullopt;
  std::ifstream in(m, std::ios::binary);
  if (!in) return std::nullopt;
  s.bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return s;
}

// ChildJob behind Job.
struct ChildJobAdapter : Job {
  std::unique_ptr<ChildJob> child;
  bool running() const override { return child->running(); }
  int exit_code() const override { return child->exit_code(); }
  void Kill() override { child->Kill(); }
  fs::path log_path() const override { return child->log_path(); }
};

}  // namespace

std::unique_ptr<Job> StartChildJob(const JobRequest& request, std::string* error) {
  std::unique_ptr<ChildJob> child =
      ChildJob::Start(request.exe, request.args, request.cwd, request.log, error, /*reject_cfg=*/true);
  if (!child) return nullptr;
  auto job = std::make_unique<ChildJobAdapter>();
  job->child = std::move(child);
  return job;
}

// The only door from the worker into a Flow: a callback posted to the UI thread that checks the guard token and that its
// Run is still the Flow's current one.
struct FlowBridge {
  static void Post(const std::shared_ptr<Run>& run, std::function<void(Flow&, const Run*)> fn) {
    if (!run->post) return;
    std::lock_guard<std::mutex> lock(run->m);
    if (run->abandoned) return;  // Shutdown returned false: the post effect may point into a destroyed app
    run->post([weak = run->token, keep = run, fn = std::move(fn)] {
      const std::shared_ptr<Token> token = weak.lock();
      if (!token || !token->flow) return;  // the Flow is gone
      fn(*token->flow, keep.get());
    });
  }
  static void PostProgress(const std::shared_ptr<Run>& run, const Progress& p) {
    Post(run, [p](Flow& flow, const Run* r) { flow.OnProgress(r, p); });
  }
  static void PostLog(const std::shared_ptr<Run>& run, std::string line) {
    Post(run, [line = std::move(line)](Flow& flow, const Run* r) {
      if (flow.run_.get() == r) flow.Log(line);
    });
  }

  // The function given to run_async.
  static void Work(const std::shared_ptr<Run>& run) {
    Result r = Body(run);
    if (RemovesDisc(r.outcome)) {
      std::error_code ec;
      const fs::path disc = DiscFolder(run->user_data);
      fs::remove_all(disc, ec);
      if (ec) PostLog(run, "could not remove " + Utf8(disc) + ": " + ec.message());
    }
    if (r.outcome == Outcome::kReady) SumOld(run->user_data, r);
    Post(run, [r](Flow& flow, const Run* x) { flow.OnResult(x, r); });
    {
      std::lock_guard<std::mutex> lock(run->m);
      run->finished = true;
    }
    run->cv.notify_all();
  }

  static Result Body(const std::shared_ptr<Run>& run) {
    Run& R = *run;
    if (R.download) {
      std::optional<Result> stop = Download(run);
      if (stop) return std::move(*stop);
    }
    fs::path doa2u = R.source;
    if (R.image) {
      Progress p;
      p.step = Progress::Step::kDisc;
      PostProgress(run, p);
      if (!R.extract_disc) return Make(Outcome::kFailed, "the disc image cannot be read in this build");
      DiscResult d;
      try {
        d = R.extract_disc(
            R.source, DiscFolder(R.user_data), [run] { return run->cancel.load(); },
            [run](uint64_t done, uint64_t total) {
              Progress q;
              q.step = Progress::Step::kDisc;
              q.disc_done = done;
              q.disc_total = total;
              PostProgress(run, q);
            });
      } catch (const std::exception& e) {
        return Make(Outcome::kFailed, std::string("the disc extract stopped: ") + e.what());
      } catch (...) {
        return Make(Outcome::kFailed, "the disc extract stopped");
      }
      switch (d.outcome) {
        case DiscResult::kOk:
          break;
        case DiscResult::kNotDoa2u:
          return Make(Outcome::kWrongDoa2u, d.detail);
        case DiscResult::kReadError:
          return Make(Outcome::kReadError, d.detail);
        case DiscResult::kCancelled:
          return Make(Outcome::kCancelled, d.detail);
        case DiscResult::kNoWriteAccess:
          return Make(Outcome::kNoWriteAccess, d.detail);
      }
      doa2u = DiscFolder(R.user_data) / "DOA2";
    }
    if (R.cancel.load()) return Make(Outcome::kCancelled);

    Progress starting;
    starting.step = Progress::Step::kStarting;
    PostProgress(run, starting);
    std::shared_ptr<Job> job;
    std::string error;
    const fs::path marker = ReadyMarker(R.user_data);
    // 0.4.46 review B5: a library an earlier import finished and no start has put in place yet: the importer would move
    // it to costumes_old first of all, and a cancel or failure of this run would then cost it.
    const std::string aside =
        SetFinishedAside(kSwapGame, R.user_data, [&run](const std::string& line) { PostLog(run, line); });
    if (!aside.empty()) PostLog(run, aside + ": the importer moves that finished import to costumes_old");
    const std::optional<Seen> marker_before = SeeMarker(marker);  // DropMarker's "not this run's" reference
    if (R.start_job) {
      try {  // ChildJob::Start can throw on a path that is not valid UTF-16 (Task 3 review M5)
        job = R.start_job(BuildRequest(R.exe_folder, R.user_data, R.game_root, doa2u, R.log), &error);
      } catch (const std::exception& e) {
        job.reset();
        error = e.what();
      } catch (...) {
        job.reset();
        error = "an unknown error";
      }
    }
    if (!job) {
      return Make(Outcome::kFailed,
                  "the importer could not be started" + (error.empty() ? std::string() : ": " + error));
    }
    {
      std::lock_guard<std::mutex> lock(R.m);
      R.job = job;
    }
    PostLog(run, "importer started, log " + Utf8(job->log_path()));

    LogTail tail(job->log_path());  // the name the job created, never the requested one
    ChildLines lines;
    Progress shown = starting;
    bool killed = false;
    for (;;) {
      if (R.cancel.load() && !killed) {
        killed = true;
        job->Kill();  // once; Shutdown kills again while it waits
      }
      const bool still = job->running();
      for (const std::string& line : tail.ReadNewLines()) lines.Add(line);  // whole lines only
      if (lines.progress.step == Progress::Step::kImporter && !SameProgress(lines.progress, shown)) {
        shown = lines.progress;
        PostProgress(run, shown);
      }
      if (!still) break;  // the read after the end saw every whole line
      std::this_thread::sleep_for(std::chrono::milliseconds(R.poll_ms));
    }
    Result r = JudgeChild(lines, job->exit_code(), R.cancel.load());
    r.log = job->log_path();
    if (r.outcome == Outcome::kReady) CheckFailures(run, r);
    if (r.outcome == Outcome::kKeptInstalled) {
      // The marker stays when it cannot be removed: the next start then installs the new library, as kReady says.
      if (!DropMarker(run, marker, marker_before, "the installed costumes are kept")) r.outcome = Outcome::kReady;
    } else if (r.outcome != Outcome::kReady) {
      DropMarker(run, marker, marker_before, "the import did not end ready");
    }
    {
      std::lock_guard<std::mutex> lock(R.m);
      R.job.reset();
    }
    return r;
  }

  // The importer download (spec 4.3 steps 1-5), first of all on the worker: before the disc extract, so a failed
  // download costs no extract. nullopt after kOk (the import goes on); else the result to post. GetResult.log goes to
  // the log. The progress callback runs on the worker; it posts a snapshot only when it differs from the last one.
  static std::optional<Result> Download(const std::shared_ptr<Run>& run) {
    Run& R = *run;
    auto last = std::make_shared<Progress>();
    last->step = Progress::Step::kDownload;
    last->get_total = R.pin.zip_bytes;
    PostProgress(run, *last);
    if (!R.get_importer) return Make(Outcome::kFailed, "the importer cannot be downloaded in this build");
    doa2u_importer::GetResult g;
    try {
      g = R.get_importer(
          R.exe_folder, R.pin, [run] { return run->cancel.load(); },
          [run, last](const doa2u_importer::GetProgress& gp) {
            Progress q;
            q.step = gp.step == doa2u_importer::GetProgress::Step::kUnpack ? Progress::Step::kUnpack
                                                                           : Progress::Step::kDownload;
            q.get_done = gp.done;
            q.get_total = gp.total;
            if (SameProgress(q, *last)) return;
            *last = q;
            PostProgress(run, q);
          });
    } catch (const std::exception& e) {
      return Make(Outcome::kFailed, std::string("the importer download stopped: ") + e.what());
    } catch (...) {
      return Make(Outcome::kFailed, "the importer download stopped");
    }
    if (!g.log.empty()) PostLog(run, "importer download: " + g.log);
    switch (g.outcome) {
      case doa2u_importer::GetResult::Outcome::kOk:  // N1a: GetImporter's early kOk downloaded nothing
        PostLog(run, (g.downloaded ? "importer downloaded and put in place: " : "importer already in place: ") +
                         R.pin.name);
        return std::nullopt;
      case doa2u_importer::GetResult::Outcome::kCancelled:
        return Make(Outcome::kCancelled);
      case doa2u_importer::GetResult::Outcome::kDownloadFailed: {
        Result r = Make(Outcome::kDownloadFailed, g.detail);
        r.asset = R.pin.name;
        r.cause = g.cause;  // T1: the advice sentence
        return r;
      }
      case doa2u_importer::GetResult::Outcome::kUnpackFailed: {
        Result r = Make(Outcome::kUnpackFailed, g.detail);
        r.cause = g.cause;  // T2: kPathTooLong's own sentence
        return r;
      }
    }
    return Make(Outcome::kFailed, "the importer download ended with an unknown result");
  }

  // 0.4.46 review B1: a ready run can have failed costumes (importer.py refuses only when no outfit survives). Reads the
  // report into r.failures; when some failed and the new library has fewer costumes or fewer looks than the installed
  // one (a model that fails often costs its outfits hairstyles, not the outfits), r becomes kKeptInstalled. Without a
  // readable report nothing is known: r stays as it is, with a log line. An installed library with a damaged file never
  // stops the import that repairs it. When either manifest cannot be read now, the installed library stays.
  static void CheckFailures(const std::shared_ptr<Run>& run, Result& r) {
    const std::optional<ImportFailures> failures = ReadFailures(r.report);
    if (!failures) {
      PostLog(run, "the import report " + Utf8(r.report) + " could not be read: costumes that failed are not counted");
      return;
    }
    r.failures = *failures;
    if (!failures->any()) return;
    PostLog(run, FailedText(*failures) + " (named in " + Utf8(r.report) + ")");
    const std::optional<LibrarySize> made = CountCostumes(run->user_data / "costumes_work" / "doa2u.new");
    const std::optional<LibrarySize> have =
        CountInstalled(kSwapGame, run->user_data, [&run](const std::string& line) { PostLog(run, line); });
    if (!have || (made && !made->Less(*have))) return;
    r.outcome = Outcome::kKeptInstalled;
    if (!made || have->unread) {
      PostLog(run, std::string("the ") + (made ? "installed" : "new") + " library's manifest.txt cannot be read, so the "
                       "two cannot be compared: the installed one stays");
      return;
    }
    PostLog(run, "the new library has " + std::to_string(made->costumes) + " costumes and " +
                     std::to_string(made->looks) + " looks, the installed one " + std::to_string(have->costumes) +
                     " and " + std::to_string(have->looks) + ": the installed one stays");
    r.new_costumes = made->costumes;
    r.kept_costumes = have->costumes;
  }

  // OP-SDD39 (final review A, I-1). importer.py writes M (version file, then M) before its sweep and its "@result
  // ready"; a cancel, a game exit (Shutdown's cancel) or a failure after that point is judged kCancelled / kFailed
  // with "Nothing was changed", yet CompleteSwapAtStart would put N in place at the next start. So once a started
  // child has ended (running() false: the importer process, the only writer of M, is gone and its lock with it) and the
  // outcome is not kReady, the worker removes M, and the swap takes its "N without M" row: N is left alone and the next
  // import moves it to costumes_old. An M equal to the one seen before the child started (bytes and write time) is not
  // this run's (no import rewrote it) and stays. Runs before the result is posted, so in this process no later Start
  // (refused until kResult, and for good after Shutdown) can overlap it. A worker Shutdown abandoned (detached) still
  // removes M when it gets here, inside this process's life only: it dies with the process. Not covered: the process
  // ending before the worker gets here (the detach case); then M stays and the next start installs the N it names.
  // `why` goes to the log. True when no M is left.
  static bool DropMarker(const std::shared_ptr<Run>& run, const fs::path& marker, const std::optional<Seen>& before,
                         const std::string& why) {
    std::error_code ec;
    if (!fs::exists(marker, ec)) return true;
    const std::optional<Seen> now = SeeMarker(marker);
    if (before && now && *before == *now) return false;
    if (!fs::remove(marker, ec) || ec) {
      PostLog(run, "could not remove " + Utf8(marker) + " (" + (ec ? ec.message() : std::string("not removed")) +
                       "): the next start may put this import's costumes in place");
      return false;
    }
    PostLog(run, Utf8(marker) + " removed (" + why + "; the new doa2u.new is left alone at the next start)");
    return true;
  }
};

// ---- Pure parts --------------------------------------------------------------------------------------------------------
void ChildLines::Add(std::string_view line) {
  const std::optional<AtLine> at = ParseAtLine(line);
  if (!at) {
    if (!line.empty()) last_plain = Clip(line, kPlainMax);
    return;
  }
  switch (at->kind) {
    case AtLine::kPhase:
      progress.step = Progress::Step::kImporter;
      progress.phase = at->a;
      break;
    case AtLine::kProgress:
      progress.step = Progress::Step::kImporter;
      progress.done = at->done;
      progress.total = at->total;
      break;
    case AtLine::kResult:
      result_seen = true;
      result_word = at->a;
      report = at->b == "-" ? std::string() : at->b;
      break;
    case AtLine::kRefused:
      refused = true;
      refused_code = at->a;
      refused_text = at->b;
      break;
    case AtLine::kOther:
      break;
  }
}

Result JudgeChild(const ChildLines& lines, int exit_code, bool cancel_requested) {
  Result r;
  if (!lines.report.empty()) r.report = PathFromUtf8(lines.report);
  if (lines.result_seen && lines.result_word == "ready" && exit_code == 0) {
    r.outcome = Outcome::kReady;
  } else if (cancel_requested) {
    r.outcome = Outcome::kCancelled;
  } else if (lines.refused) {
    r.outcome = OutcomeForRefusal(lines.refused_code);
    r.detail = lines.refused_text;
  } else if (lines.result_seen) {  // "@result failed" (or a "ready" whose exit is not 0)
    r.outcome = Outcome::kFailed;
    if (lines.result_word != "ready") {
      r.detail = "the importer reported a failed run";
      if (!lines.report.empty()) r.detail += " (report " + lines.report + ")";
      if (exit_code != 0) r.detail += ", exit code " + ExitText(exit_code);
    } else {
      r.detail = "the importer ended with exit code " + ExitText(exit_code);
      if (!lines.last_plain.empty()) r.detail += ": " + lines.last_plain;
    }
  } else {
    r.outcome = Outcome::kFailed;
    if (exit_code == 0) {
      r.detail = "the importer ended without a result";
    } else {
      r.detail = "the importer ended with exit code " + ExitText(exit_code);
      if (!lines.last_plain.empty()) r.detail += ": " + lines.last_plain;
    }
  }
  return r;
}

Outcome OutcomeForRefusal(std::string_view code) {
  if (code == "wrong-doa2u") return Outcome::kWrongDoa2u;
  if (code == "doa4-files-differ") return Outcome::kGameFilesDiffer;
  if (code == "no-space") return Outcome::kNoSpace;
  if (code == "no-write") return Outcome::kNoWriteAccess;
  if (code == "read-error") return Outcome::kReadError;
  return Outcome::kFailed;  // locked, other, and any code a newer importer adds
}

namespace {

// Just enough JSON to find two lists in the importer's report. Each call reads one value (or the member and item starts
// of one) at the cursor and answers false when the text is not JSON or is nested deeper than any report.
class JsonReader {
 public:
  explicit JsonReader(std::string_view text) : text_(text) {}

  // fn(key) must read the member's value; false from it stops the walk. Keys and strings keep their escapes.
  bool Object(const std::function<bool(const std::string&)>& fn) {
    return List('{', '}', [&] {
      std::string key;
      return String(&key) && Take(':') && fn(key);
    });
  }
  bool Array(const std::function<bool()>& fn) { return List('[', ']', fn); }
  bool String(std::string* out) {
    if (!Take('"')) return false;
    const size_t start = at_;
    for (; at_ < text_.size(); ++at_) {
      if (text_[at_] == '\\') {
        ++at_;  // the escaped character, a quote among them
      } else if (text_[at_] == '"') {
        if (out) *out = std::string(text_.substr(start, at_ - start));
        ++at_;
        return true;
      }
    }
    return false;
  }
  bool Skip() {
    switch (Peek()) {
      case '{':
        return Object([this](const std::string&) { return Skip(); });
      case '[':
        return Array([this] { return Skip(); });
      case '"':
        return String(nullptr);
      default: {  // a number, true, false or null
        const size_t start = at_;
        while (at_ < text_.size() && (std::isalnum(static_cast<unsigned char>(text_[at_])) || text_[at_] == '-' ||
                                      text_[at_] == '+' || text_[at_] == '.')) {
          ++at_;
        }
        return at_ > start;
      }
    }
  }
  char Peek() {
    while (at_ < text_.size() && std::string_view(" \t\r\n").find(text_[at_]) != std::string_view::npos) ++at_;
    return at_ < text_.size() ? text_[at_] : '\0';
  }

 private:
  static constexpr int kMaxDepth = 64;
  bool Take(char c) {
    if (Peek() != c) return false;
    ++at_;
    return true;
  }
  bool List(char open, char close, const std::function<bool()>& item) {
    if (depth_ >= kMaxDepth || !Take(open)) return false;
    ++depth_;
    bool ok = Take(close);
    if (!ok) {
      do {
        if (!item()) return false;
      } while (Take(','));
      ok = Take(close);
    }
    --depth_;
    return ok;
  }

  std::string_view text_;
  size_t at_ = 0;
  int depth_ = 0;
};

std::string Count(int n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

}  // namespace

std::optional<ImportFailures> ReadFailures(const fs::path& report) {
  std::ifstream in(report, std::ios::binary);
  if (!in) return std::nullopt;
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  ImportFailures out;
  std::set<std::string> assets;
  bool failed_seen = false;
  JsonReader json(text);
  const bool ok = json.Object([&](const std::string& key) {
    if (key == "failed") {
      failed_seen = true;
      return json.Array([&] {
        return json.Object([&](const std::string& field) {
          std::string asset;
          if (field != "asset" || json.Peek() != '"') return json.Skip();
          if (!json.String(&asset)) return false;
          assets.insert(asset);
          return true;
        });
      });
    }
    if (key == "plan_failures") {
      return json.Array([&] {
        ++out.characters;
        return json.Skip();
      });
    }
    return json.Skip();
  });
  if (!ok || !failed_seen) return std::nullopt;
  out.costumes = int(assets.size());
  return out;
}

std::string FailedText(const ImportFailures& f) {
  const std::string characters = Count(f.characters, "character");
  std::string who;
  if (f.characters == 0) {
    who = Count(f.costumes, "costume");
  } else if (f.costumes == 0) {
    who = "The costumes of " + characters;
  } else {
    who = Count(f.costumes, "costume") + " and all those of " + characters;
  }
  return who + " could not be converted";
}

std::vector<std::string> ResultLinesFor(const Result& r, const fs::path& user_data) {
  std::vector<std::string> lines;
  const auto with_detail = [&](const std::string& head) {
    return r.detail.empty() ? head + ". Nothing was changed." : head + " (" + r.detail + "). Nothing was changed.";
  };
  switch (r.outcome) {
    case Outcome::kRunning:
      break;
    case Outcome::kReady:
      lines.emplace_back(kReadyLine);
      if (r.failures.any()) {
        lines.push_back(FailedText(r.failures) + ". Importing again after the restart may fix it.");
      }
      lines.emplace_back(kRestartLine);
      if (r.old_folders > 0) {
        lines.push_back("Earlier DOA2U costume copies in " + Utf8(user_data / "costumes_old") + " take " +
                        FormatMB(r.old_bytes) + ".");
      }
      break;
    case Outcome::kKeptInstalled:
      lines.push_back(FailedText(r.failures) +
                      (r.kept_costumes == 0
                           ? std::string(", and this import could not be compared with the costumes you have")
                       : r.new_costumes < r.kept_costumes
                           ? ", so this import has fewer costumes (" + std::to_string(r.new_costumes) +
                                 ") than the ones you have (" + std::to_string(r.kept_costumes) + ")"
                           : std::string(", so this import has fewer costumes or hairstyles than the ones you have")) +
                      ". The ones you have stay in use.");
      lines.emplace_back("Importing again may fix it.");
      if (!r.log.empty()) lines.push_back("Log: " + Utf8(r.log));
      break;
    case Outcome::kCancelled:
      lines.emplace_back(kCancelledLine);
      break;
    case Outcome::kWrongDoa2u:
      lines.emplace_back(kWrongDoa2uLine);
      break;
    case Outcome::kGameFilesDiffer:
      lines.emplace_back(kGameFilesDifferLine);
      break;
    case Outcome::kNoSpace: {
      const fs::path& folder = r.space_folder.empty() ? user_data : r.space_folder;  // P7
      if (r.bytes_needed > 0) {
        lines.push_back("Needs " + FormatMB(r.bytes_needed) + " free in " + Utf8(folder) + "; " +
                        FormatMB(r.bytes_free) + " free. Nothing was changed.");
      } else {
        lines.push_back(with_detail("Not enough free space in " + Utf8(folder)));
      }
      break;
    }
    case Outcome::kNoWriteAccess:
      lines.push_back(with_detail("A file the import needs cannot be written"));
      break;
    case Outcome::kReadError:
      lines.push_back(with_detail("The DOA2U files could not be read"));
      break;
    case Outcome::kMissingImporter:
      lines.emplace_back(kMissingImporterLine);
      break;
    case Outcome::kUnsupported:
      lines.emplace_back(kUnsupportedLine);
      break;
    case Outcome::kAsciiLimit:
      lines.emplace_back(kAsciiLimitLine);
      break;
    case Outcome::kFailed:
      lines.push_back(with_detail("The DOA2U import failed"));
      if (!r.log.empty()) lines.push_back("Log: " + Utf8(r.log));
      break;
    case Outcome::kDownloadFailed: {  // spec 4.4; the parenthesis only when there is a reason
      // Text fix T1 (the user's texts, 2026-12-01): the advice follows the failure's class (Result::cause, set by
      // GetImporter); no class (kNone) or one that is not a download class gets the unexpected class's advice. The
      // retry is named neutrally (fix round 1, the user's ruling): the screens name their buttons differently and the
      // first-run dialog has no Import button.
      const std::string manual = "download " + r.asset +
                                 " from the release page, delete the old doa2u folder beside dead_or_alive_4.exe if "
                                 "there is one, and unzip the file so that the doa2u folder sits beside "
                                 "dead_or_alive_4.exe.";
      std::string advice;
      switch (r.cause) {
        case doa2u_importer::FailCause::kNetwork:
          advice = "Check your connection, then start the DOA2U import again. Or " + manual;
          break;
        case doa2u_importer::FailCause::kNoFileYet:
          advice = "Try again later.";
          break;
        case doa2u_importer::FailCause::kNotWritten:
          advice = "Check that the game folder's drive has free space and that the folder is not read-only, then "
                   "start the DOA2U import again.";
          break;
        case doa2u_importer::FailCause::kOtherCopy:
          advice = "Wait until the other copy of the game has finished, then start the DOA2U import again.";
          break;
        case doa2u_importer::FailCause::kNone:
        case doa2u_importer::FailCause::kUnexpected:
        case doa2u_importer::FailCause::kPathTooLong:
          advice = "Start the DOA2U import again. If it fails again, " + manual;
          break;
      }
      lines.push_back("The DOA2U importer could not be downloaded" + (r.detail.empty() ? "" : " (" + r.detail + ")") +
                      ". " + advice);
      break;
    }
    case Outcome::kUnpackFailed:  // spec 4.4 (unpack and swap grains)
      if (r.cause == doa2u_importer::FailCause::kPathTooLong) {  // text fix T2: where to move the game folder
        lines.push_back("The DOA2U importer download could not be unpacked (" + r.detail +
                        "). Move the game folder to a shorter path, for example C:\\Games\\DOA4, and start the game "
                        "from there.");
      } else {
        lines.push_back(with_detail("The DOA2U importer download could not be unpacked"));
      }
      break;
  }
  return lines;
}

std::string ProgressText(const Progress& p) {
  switch (p.step) {
    case Progress::Step::kWaiting:
      return "Waiting for the game to finish starting";
    case Progress::Step::kDisc:
      return "Copying the DOA2U files from the disc image";
    case Progress::Step::kStarting:
      return "Starting the importer";
    case Progress::Step::kDownload: {
      // R-PF8: the bytes done floor, the total ceils (FormatMB); at the end the two figures are the same
      const std::string total = FormatMB(p.get_total);
      const std::string done = p.get_done == p.get_total ? total.substr(0, total.size() - 3)
                                                         : std::to_string(p.get_done >> 20);
      return "Downloading the DOA2U importer: " + done + " of " + total;
    }
    case Progress::Step::kUnpack:
      return "Unpacking the DOA2U importer: " + std::to_string(p.get_done) + " of " + std::to_string(p.get_total) +
             " files";
    case Progress::Step::kImporter:
      break;
  }
  if (p.phase == "checking") return "Checking the DOA2U files";
  if (p.phase == "templates") return "Preparing the DOA4 template files";
  if (p.phase == "converting") {
    if (p.total <= 0) return "Converting";
    std::string text = "Converting: " + std::to_string(p.done) + " of " + std::to_string(p.total) + " jobs done";
    if (p.eta_s >= 0) text += " (" + EtaText(p.eta_s) + ")";
    return text;
  }
  if (p.phase == "planning") return "Planning the outfits";
  if (p.phase == "writing") return "Writing the costumes";
  if (p.phase == "ready") return "Finishing";
  return "Working";
}

int EtaSeconds(int jobs, double elapsed_s, int left) {
  if (left <= 0 || jobs < kEtaMinJobs || !(elapsed_s >= kEtaMinS)) return -1;  // also NaN and negative elapsed
  const double s = std::ceil(elapsed_s / double(jobs) * double(left) - 1e-9);  // 1e-9: an exact product stays put
  return s >= double(kEtaMaxS) ? kEtaMaxS : int(s);
}

int EtaFromSamples(const std::vector<EtaSample>& samples, int total) {
  if (samples.empty()) return -1;
  const EtaSample& now = samples.back();
  for (size_t i = samples.size() - 1; i-- > 0;) {  // newest earlier first
    const EtaSample& ref = samples[i];
    if (now.t - ref.t >= kEtaWindowS && now.done - ref.done >= kEtaMinJobs)
      return EtaSeconds(now.done - ref.done, now.t - ref.t, total - now.done);
  }
  return -1;
}

double SteadySeconds() {
  return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
}

std::string EtaText(int seconds) {
  if (seconds < 60) return "less than a minute left";
  if (seconds >= kEtaMaxS) return "more than 90 minutes left";  // EtaSeconds' cap: the true time may be far longer
  const int minutes = (seconds + 30) / 60;
  return "about " + std::to_string(minutes) + (minutes == 1 ? " minute left" : " minutes left");
}

double ProgressFraction(const Progress& p) {
  switch (p.step) {
    case Progress::Step::kDisc:
      return p.disc_total ? std::min(1.0, double(p.disc_done) / double(p.disc_total)) : 0.0;
    case Progress::Step::kDownload:
    case Progress::Step::kUnpack:
      return p.get_total ? std::min(1.0, double(p.get_done) / double(p.get_total)) : 0.0;
    case Progress::Step::kImporter:
      if (p.phase == "converting") return p.total > 0 ? std::min(1.0, double(p.done) / double(p.total)) : 0.0;
      if (p.phase == "planning" || p.phase == "writing" || p.phase == "ready") return 1.0;
      return 0.0;
    default:
      return 0.0;
  }
}

std::string FormatMB(uint64_t bytes) {
  const uint64_t mb = (bytes >> 20) + ((bytes & ((uint64_t(1) << 20) - 1)) ? 1 : 0);
  return std::to_string(mb) + " MB";
}

std::string_view OutcomeName(Outcome outcome) {
  switch (outcome) {
    case Outcome::kRunning:
      return "kRunning";
    case Outcome::kReady:
      return "kReady";
    case Outcome::kCancelled:
      return "kCancelled";
    case Outcome::kWrongDoa2u:
      return "kWrongDoa2u";
    case Outcome::kGameFilesDiffer:
      return "kGameFilesDiffer";
    case Outcome::kNoSpace:
      return "kNoSpace";
    case Outcome::kNoWriteAccess:
      return "kNoWriteAccess";
    case Outcome::kReadError:
      return "kReadError";
    case Outcome::kMissingImporter:
      return "kMissingImporter";
    case Outcome::kUnsupported:
      return "kUnsupported";
    case Outcome::kAsciiLimit:
      return "kAsciiLimit";
    case Outcome::kFailed:
      return "kFailed";
    case Outcome::kDownloadFailed:
      return "kDownloadFailed";
    case Outcome::kUnpackFailed:
      return "kUnpackFailed";
    case Outcome::kKeptInstalled:
      return "kKeptInstalled";
  }
  return "kUnknown";
}

JobRequest BuildRequest(const fs::path& exe_folder, const fs::path& user_data, const fs::path& game_root,
                        const fs::path& doa2u_folder, const fs::path& log) {
  JobRequest r;
  r.exe = PythonExe(exe_folder);
  r.cwd = exe_folder / "doa2u" / "importer";
  r.log = log;
#if defined(_WIN32)
  const fs::path probe_exe = (exe_folder / "dead_or_alive_4.exe").make_preferred();
#else
  const fs::path probe_exe = (exe_folder / "dead_or_alive_4").make_preferred();
#endif
  r.args = {L"-X",          L"utf8",
            L"-E",          L"-s",
            L"-B",          L"-m",
            L"doa2u_importer", L"import",
            L"--user-data", user_data.wstring(),
            L"--engine",    (exe_folder / "doa2u" / "engine").wstring(),
            L"--game",      game_root.wstring(),
            L"--doa2u",     doa2u_folder.wstring(),
            L"--probe-exe", probe_exe.wstring(),
            L"--from-game", L"--progress"};
  return r;
}

// Decide's file (R-PF3). make_preferred: the native string goes to CreateProcessW and the log, so on Windows it holds no
// '/' (kPythonRel's), which a "\\?\" exe folder would read as part of a name (T3-m1).
fs::path PythonExe(const fs::path& exe_folder) {
  return (exe_folder / doa2u_importer::kFolder / PathFromUtf8(doa2u_importer::kPythonRel)).make_preferred();
}

fs::path DiscFolder(const fs::path& user_data) { return user_data / "costumes_work" / "doa2u-disc"; }

namespace {

// `"<key>": <digits>` of a version file (plan-check B2); `key` with its quotes.
std::optional<int> ReadVersionNumber(const fs::path& file, std::string_view key) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return std::nullopt;
  std::string text(4096, '\0');
  in.read(text.data(), std::streamsize(text.size()));
  text.resize(size_t(in.gcount()));
  size_t i = text.find(key);
  if (i == std::string::npos) return std::nullopt;
  i += key.size();
  const auto spaces = [&] {
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
  };
  spaces();
  if (i >= text.size() || text[i] != ':') return std::nullopt;
  ++i;
  spaces();
  const size_t start = i;
  while (i < text.size() && text[i] >= '0' && text[i] <= '9') ++i;
  const size_t digits = i - start;
  if (digits == 0 || digits > 9) return std::nullopt;
  return std::stoi(text.substr(start, digits));
}

}  // namespace

std::optional<int> ReadLibraryVersion(const fs::path& file) { return ReadVersionNumber(file, "\"library_version\""); }

std::optional<int> ReadConversionVersion(const fs::path& file) {
  return ReadVersionNumber(file, "\"conversion_version\"");
}

fs::path InstalledVersionFile(const fs::path& user_data) {
  return user_data / "costumes" / "doa2u" / "doa2u-import.json";
}

fs::path BundledVersionFile(const fs::path& exe_folder) {
  return exe_folder / "doa2u" / "importer" / "doa2u_importer" / "data" / "version.json";
}

std::string ReimportNote(const fs::path& user_data, const fs::path& exe_folder, std::optional<int> pin_library_version,
                         std::optional<int> pin_conversion_version) {
  return ReimportNoteFor(InstalledVersionFile(user_data), BundledVersionFile(exe_folder), pin_library_version,
                         pin_conversion_version)
             ? std::string(kReimportLine)
             : std::string();
}

bool ReimportNoteFor(const fs::path& installed_file, const fs::path& bundled_file,
                     std::optional<int> pin_library_version, std::optional<int> pin_conversion_version) {
  const std::optional<int> installed = ReadLibraryVersion(installed_file);
  if (!installed) return false;
  const std::optional<int> library = pin_library_version ? pin_library_version : ReadLibraryVersion(bundled_file);  // P10
  if (library && *installed < *library) return true;
  const std::optional<int> conversion =
      pin_conversion_version ? pin_conversion_version : ReadConversionVersion(bundled_file);
  return conversion && ReadConversionVersion(installed_file).value_or(0) < *conversion;
}

std::optional<int> PinConversionVersion(const fs::path& exe_folder, const std::optional<doa2u_importer::Pin>& pin) {
  if (!pin || pin->conversion_version <= 0) return std::nullopt;
  if (doa2u_importer::Decide(exe_folder, pin) != doa2u_importer::Need::kDownload) return std::nullopt;
  return pin->conversion_version;
}

StartupDoa2u DecideStartup(bool lobby, bool pending, bool first_run_shown) {
  return {lobby && pending && !first_run_shown};
}

bool StartAllowed(bool lobby) { return lobby; }

// ---- Flow --------------------------------------------------------------------------------------------------------------
Flow::Flow(Effects effects) : fx_(std::move(effects)), token_(std::make_shared<Token>()) { token_->flow = this; }

Flow::~Flow() {
  token_->flow = nullptr;
  token_.reset();  // a posted callback that runs from now on finds no token; nothing is cancelled
}

void Flow::Log(const std::string& line) const {
  if (fx_.log) fx_.log("doa2u: " + line);
}

void Flow::ChooseImage() {
  if (busy() || !fx_.pick_iso) return;
  const auto picked = fx_.pick_iso(last_dir_);
  if (!picked) return;
  source_ = *picked;
  last_dir_ = picked->parent_path();
}

void Flow::ChooseFolder() {
  if (busy() || !fx_.pick_folder) return;
  const auto picked = fx_.pick_folder(last_dir_);
  if (!picked) return;
  source_ = *picked;
  last_dir_ = *picked;
}

void Flow::SetSource(const fs::path& source) {
  if (busy()) return;
  source_ = source;
  std::error_code ec;
  last_dir_ = fs::is_directory(source, ec) ? source : source.parent_path();
}

void Flow::Clear() {
  if (busy()) return;
  source_.clear();
}

void Flow::Back() {
  if (stage_ != Stage::kResult) return;
  stage_ = Stage::kChoose;
  result_.reset();
  progress_ = {};
  convert_samples_.clear();  // the time-left estimate starts again with the next converting step
}

void Flow::Finish(Result r) {
  if (r.outcome == Outcome::kReady && fx_.save_pending) {
    const std::string err = fx_.save_pending(false);
    if (!err.empty()) Log("could not clear the pending flag: " + err);
  }
  Log("result " + std::string(OutcomeName(r.outcome)) + (r.detail.empty() ? std::string() : ": " + r.detail));
  result_ = std::move(r);
  stage_ = Stage::kResult;
  download_note_.reset();  // P11: the note is read again (a download that ended kReady makes it "")
}

bool Flow::Start(const fs::path& game_root, const fs::path& user_data, const fs::path& exe_folder) {
  const auto refuse = [&](std::string text) {
    Log("start refused: " + text);
    refusal_ = std::move(text);
    return false;
  };
  if (busy()) return refuse(std::string(kBusyText));
  if (shut_down_) return refuse("the game is closing");
  if (source_.empty()) return refuse("no DOA2U folder or disc image chosen");
  refusal_.clear();
  result_.reset();
  progress_ = {};
  convert_samples_.clear();  // the time-left estimate starts again with the next converting step
  cancel_sent_ = false;
  run_.reset();
  game_root_ = game_root;
  user_data_ = user_data;
  exe_folder_ = exe_folder;
  std::error_code ec;
  image_ = !fs::is_directory(source_, ec);
  Log("start " + Utf8(source_) + (image_ ? " (disc image)" : " (folder)") + " -> " + Utf8(user_data));

  if (!fx_.windows) {
    Finish(Make(Outcome::kUnsupported));
    return true;
  }
  // The importer (spec 4.3's table): Start decides here (P15) whether a download is due; the worker's GetImporter
  // reads it again under the folder lock (FR-2) and downloads nothing when the importer is in place by then.
  need_ = doa2u_importer::Decide(exe_folder, fx_.pin);
  if (need_ == doa2u_importer::Need::kMissing) {  // self-built only
    Finish(Make(Outcome::kMissingImporter, Utf8(PythonExe(exe_folder))));
    return true;
  }
  if (need_ == doa2u_importer::Need::kDownload) {
    Log("the importer is downloaded first: " + fx_.pin->name);
    const fs::path download = exe_folder / doa2u_importer::kDownloadFolder;
    std::error_code ec_dl, ec_is;
    fs::create_directories(download, ec_dl);
    if (ec_dl || !fs::is_directory(download, ec_is)) {
      Finish(Make(Outcome::kNoWriteAccess,
                  Utf8(exe_folder) + ": " + (ec_dl ? ec_dl.message() : std::string("the download folder was not made"))));
      return true;
    }
  } else {
    Log(fx_.pin ? "the importer in place matches this release" : "self-built: the importer in place is used as is");
  }
  const fs::path work = user_data / "costumes_work";
  std::error_code ec_make, ec_dir;
  fs::create_directories(work, ec_make);
  if (ec_make || !fs::is_directory(work, ec_dir)) {
    Finish(Make(Outcome::kNoWriteAccess, Utf8(work) + (ec_make ? ": " + ec_make.message() : std::string())));
    return true;
  }
  disc_bytes_ = 0;
  if (image_) {
    const std::optional<uint64_t> bytes = fx_.disc_bytes ? fx_.disc_bytes(source_) : std::nullopt;
    disc_bytes_ = bytes.value_or(kDiscExtractBytes);
    Log("the disc extract writes " + FormatMB(disc_bytes_) + (bytes ? "" : " at most (its size is not known)"));
  }
  if (!SpaceOk()) return true;

  if (fx_.save_pending) {
    const std::string err = fx_.save_pending(true);
    if (!err.empty()) Log("could not save the pending flag (starting anyway): " + err);
  }
  if (fx_.save_source) {
    const std::string err = fx_.save_source(source_);
    if (!err.empty()) Log("could not save the source: " + err);
  }
  stage_ = Stage::kQueued;
  if (fx_.swap_done && !fx_.swap_done()) {
    Log("queued: waits for the swap at start");
    return true;
  }
  Launch();
  return true;
}

void Flow::Tick() {
  if (stage_ != Stage::kQueued || shut_down_) return;
  if (fx_.swap_done && !fx_.swap_done()) return;
  if (!SpaceOk()) return;  // checked again: the queue may have waited while X2 wrote (OP6); pending stays set
  Launch();
}

bool Flow::SpaceOk() {
  uint64_t need = kImportPeakBytes + disc_bytes_;
  uint64_t game_need = 0;  // the importer download on the game folder's drive (spec 4.4)
  if (need_ == doa2u_importer::Need::kDownload && fx_.pin) game_need = fx_.pin->zip_bytes + fx_.pin->unpacked_bytes;
  const bool same_drive = game_need > 0 && doa2u_importer::SameDrive(user_data_, exe_folder_);
  if (same_drive) need += game_need;  // one drive: the two needs add up, one check
  // false after Finish(kNoSpace); true when there is room or the free size is unknown
  const auto check = [&](const fs::path& folder, uint64_t bytes, bool name_folder) {
    std::optional<uint64_t> free;
    if (fx_.free_bytes) {
      free = fx_.free_bytes(folder);
    } else {
      std::error_code ec_space;
      const fs::space_info info = fs::space(folder, ec_space);
      if (!ec_space) free = info.available;
    }
    if (!free) {
      Log("free space unknown" + (name_folder ? " in " + Utf8(folder) : std::string()) + ": the check is skipped");
      return true;
    }
    if (*free >= bytes) return true;
    Result r = Make(Outcome::kNoSpace);
    r.bytes_needed = bytes;
    r.bytes_free = *free;
    if (name_folder) r.space_folder = folder;  // P7
    Finish(std::move(r));
    return false;
  };
  if (!check(user_data_, need, false)) return false;
  if (game_need > 0 && !same_drive) return check(exe_folder_, game_need, true);
  return true;
}

void Flow::Launch() {
  if (!fx_.run_async) {
    Finish(Make(Outcome::kFailed, "the import cannot run in the background"));
    return;
  }
  auto run = std::make_shared<Run>();
  run->post = fx_.post;
  run->start_job = fx_.start_job;
  run->extract_disc = fx_.extract_disc;
  run->get_importer = fx_.get_importer;
  run->download = need_ == doa2u_importer::Need::kDownload && fx_.pin.has_value();
  if (run->download) run->pin = *fx_.pin;
  run->poll_ms = std::max(1, fx_.poll_ms);
  run->exe_folder = exe_folder_;
  run->user_data = user_data_;
  run->game_root = game_root_;
  run->source = source_;
  run->image = image_;
  run->token = token_;
  const std::string stamp = fx_.stamp ? fx_.stamp() : LocalStampNow();
  run->log = user_data_ / "costumes_work" / ("doa2u-import-" + stamp + ".log");
  run_ = run;
  stage_ = Stage::kRunning;  // before run_async: an inline run_async finishes the whole import in there
  progress_ = {};
  convert_samples_.clear();  // the time-left estimate starts again with the next converting step
  fx_.run_async([run] { FlowBridge::Work(run); });
}

void Flow::Cancel() {
  if (stage_ == Stage::kQueued) {
    Log("cancel requested before the import ran");
    Finish(Make(Outcome::kCancelled));
    return;
  }
  if (stage_ != Stage::kRunning || !run_ || cancel_sent_) return;
  cancel_sent_ = true;
  Log("cancel requested");
  run_->cancel = true;
}

bool Flow::Shutdown(std::chrono::milliseconds bound) {
  shut_down_ = true;
  const std::shared_ptr<Run> run = run_;
  if (!run) return true;
  run->cancel = true;
  const Clock::time_point deadline = Clock::now() + bound;
  bool done = false;
  {
    std::unique_lock<std::mutex> lock(run->m);
    while (!run->finished) {
      if (run->job) run->job->Kill();
      const Clock::time_point now = Clock::now();
      if (now >= deadline) break;
      run->cv.wait_until(lock, std::min(deadline, now + kShutdownKillEvery));
    }
    done = run->finished;
    if (!done) run->abandoned = true;  // under m: no post can be in flight past this point
  }
  Log(done ? "shutdown: the import has stopped" : "shutdown: the import's worker is still running");
  return done;
}

void Flow::OnProgress(const Run* run, const Progress& p) {
  if (stage_ != Stage::kRunning || run != run_.get()) return;
  if (p.step != progress_.step || p.phase != progress_.phase) Log("phase " + ProgressText(p));  // p: no estimate
  progress_ = p;
  progress_.eta_s = -1;
  if (p.step == Progress::Step::kImporter && p.phase == "converting" && p.total > 0) {
    convert_samples_.push_back({fx_.now_s ? fx_.now_s() : SteadySeconds(), p.done});
    progress_.eta_s = EtaFromSamples(convert_samples_, p.total);
  }
}

void Flow::OnResult(const Run* run, Result r) {
  if (stage_ != Stage::kRunning || run != run_.get()) return;
  Finish(std::move(r));
}

std::vector<std::string> Flow::ResultLines() const {
  if (stage_ != Stage::kResult || !result_) return {};
  return ResultLinesFor(*result_, user_data_);
}

const std::string& Flow::DownloadNote() {
  // T4-m2: never on a non-Windows exe, whose Start ends in kUnsupported and whose section is drawn disabled
  if (!download_note_) download_note_ = fx_.windows ? doa2u_importer::DownloadNote(fx_.exe_folder, fx_.pin) : "";
  return *download_note_;
}

bool Flow::back_offered() const {
  return stage_ == Stage::kResult && result_ && result_->outcome != Outcome::kReady;
}

bool Flow::can_retry() const {
  if (stage_ != Stage::kResult || !result_) return false;
  switch (result_->outcome) {
    case Outcome::kReady:
    case Outcome::kUnsupported:
    case Outcome::kMissingImporter:
      return false;
    default:
      return true;
  }
}

}  // namespace doa4::doa2u_import
