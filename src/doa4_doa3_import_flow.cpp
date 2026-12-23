// The DOA3 one-pick import's screen logic. See doa4_doa3_import_flow.h.

#include "doa4_doa3_import_flow.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iterator>
#include <mutex>
#include <system_error>
#include <thread>

#include "doa4_doa2u_import_runner.h"
#include "doa4_doa3_import_swap.h"
#include "doa4_utf8.h"

namespace doa4::doa3_import {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

static_assert(static_cast<int>(Progress::Step::kWaiting) == static_cast<int>(doa2u_import::Progress::Step::kWaiting));
static_assert(static_cast<int>(Progress::Step::kDisc) == static_cast<int>(doa2u_import::Progress::Step::kDisc));
static_assert(static_cast<int>(Progress::Step::kStarting) ==
              static_cast<int>(doa2u_import::Progress::Step::kStarting));
static_assert(static_cast<int>(Progress::Step::kImporter) ==
              static_cast<int>(doa2u_import::Progress::Step::kImporter));
static_assert(static_cast<int>(Progress::Step::kDownload) ==
              static_cast<int>(doa2u_import::Progress::Step::kDownload));
static_assert(static_cast<int>(Progress::Step::kUnpack) == static_cast<int>(doa2u_import::Progress::Step::kUnpack));

struct Token {
  Flow* flow = nullptr;
};

struct Run {
  std::function<void(std::function<void()>)> post;
  StartJobFn start_job;
  ExtractFn extract_disc;
  GetImporterFn get_importer;
  bool download = false;
  doa2u_importer::Pin pin;
  int poll_ms = 250;
  fs::path exe_folder, user_data, game_root, source, log;
  bool image = false;
  std::weak_ptr<Token> token;

  std::atomic<bool> cancel{false};
  std::mutex m;
  std::condition_variable cv;
  bool finished = false;
  bool abandoned = false;
  std::shared_ptr<Job> job;
};

namespace {

constexpr std::chrono::milliseconds kShutdownKillEvery{20};

std::string ExitText(int code) {
  const unsigned u = unsigned(code);
  if (u <= 255) return std::to_string(u);
  char buf[16];
  std::snprintf(buf, sizeof buf, "0x%08X", u);
  return buf;
}

bool RemovesDisc(Outcome o) {
  return o == Outcome::kReady || o == Outcome::kWrongDoa3 || o == Outcome::kGameFilesDiffer;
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

// The folders <ud>/costumes_old/doa3* and the bytes of every file under them.
void SumOld(const fs::path& user_data, Result& r) {
  std::error_code ec;
  const fs::path old = user_data / "costumes_old";
  for (fs::directory_iterator it(old, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = Utf8(it->path().filename());
    std::error_code ec2;
    if (name.rfind("doa3", 0) != 0 || !it->is_directory(ec2)) continue;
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

struct Seen {
  std::string bytes;
  fs::file_time_type time;
  bool operator==(const Seen&) const = default;
};
fs::path ReadyMarker(const fs::path& user_data) { return user_data / "costumes_work" / "doa3.ready"; }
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

}  // namespace

struct FlowBridge {
  static void Post(const std::shared_ptr<Run>& run, std::function<void(Flow&, const Run*)> fn) {
    if (!run->post) return;
    std::lock_guard<std::mutex> lock(run->m);
    if (run->abandoned) return;
    run->post([weak = run->token, keep = run, fn = std::move(fn)] {
      const std::shared_ptr<Token> token = weak.lock();
      if (!token || !token->flow) return;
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
      std::error_code ec;
      const fs::path entry = ImporterEntry(R.exe_folder);
      if (!fs::is_regular_file(fs::status(entry, ec))) {
        return Make(Outcome::kMissingImporter, Utf8(entry));
      }
    }
    fs::path doa3 = R.source;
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
        case DiscResult::kNotDoa3:
          return Make(Outcome::kWrongDoa3, d.detail);
        case DiscResult::kReadError:
          return Make(Outcome::kReadError, d.detail);
        case DiscResult::kCancelled:
          return Make(Outcome::kCancelled, d.detail);
        case DiscResult::kNoWriteAccess:
          return Make(Outcome::kNoWriteAccess, d.detail);
      }
      doa3 = DiscFolder(R.user_data) / "DOA3";
    }
    if (R.cancel.load()) return Make(Outcome::kCancelled);

    Progress starting;
    starting.step = Progress::Step::kStarting;
    PostProgress(run, starting);
    std::shared_ptr<Job> job;
    std::string error;
    const fs::path marker = ReadyMarker(R.user_data);
    // As the DOA2U flow: a finished import that no start has put in place yet must outlive a cancel of this one.
    const std::string aside = doa2u_import::SetFinishedAside(
        kSwapGame, R.user_data, [&run](const std::string& line) { PostLog(run, line); });
    if (!aside.empty()) PostLog(run, aside + ": the importer moves that finished import to costumes_old");
    const std::optional<Seen> marker_before = SeeMarker(marker);
    if (R.start_job) {
      try {
        job = R.start_job(BuildRequest(R.exe_folder, R.user_data, R.game_root, doa3, R.log), &error);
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

    doa2u_import::LogTail tail(job->log_path());
    ChildLines lines;
    Progress shown = starting;
    bool killed = false;
    for (;;) {
      if (R.cancel.load() && !killed) {
        killed = true;
        job->Kill();
      }
      const bool still = job->running();
      for (const std::string& line : tail.ReadNewLines()) lines.Add(line);
      if (lines.progress.step == Progress::Step::kImporter && !SameProgress(lines.progress, shown)) {
        shown = lines.progress;
        PostProgress(run, shown);
      }
      if (!still) break;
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
      case doa2u_importer::GetResult::Outcome::kOk:
        PostLog(run, (g.downloaded ? "importer downloaded and put in place: " : "importer already in place: ") +
                         R.pin.name);
        return std::nullopt;
      case doa2u_importer::GetResult::Outcome::kCancelled:
        return Make(Outcome::kCancelled);
      case doa2u_importer::GetResult::Outcome::kDownloadFailed: {
        Result r = Make(Outcome::kDownloadFailed, g.detail);
        r.asset = R.pin.name;
        r.cause = g.cause;
        return r;
      }
      case doa2u_importer::GetResult::Outcome::kUnpackFailed: {
        Result r = Make(Outcome::kUnpackFailed, g.detail);
        r.cause = g.cause;
        return r;
      }
    }
    return Make(Outcome::kFailed, "the importer download ended with an unknown result");
  }

  // As the DOA2U flow's: some costumes failed and the new library has fewer costumes or looks than the installed one ->
  // kKeptInstalled; also when either manifest cannot be read now.
  static void CheckFailures(const std::shared_ptr<Run>& run, Result& r) {
    const std::optional<ImportFailures> failures = ReadFailures(r.report);
    if (!failures) {
      PostLog(run, "the import report " + Utf8(r.report) + " could not be read: costumes that failed are not counted");
      return;
    }
    r.failures = *failures;
    if (!failures->any()) return;
    PostLog(run, FailedText(*failures) + " (named in " + Utf8(r.report) + ")");
    using doa2u_import::LibrarySize;
    const std::optional<LibrarySize> made =
        doa2u_import::CountCostumes(run->user_data / "costumes_work" / "doa3.new");
    const std::optional<LibrarySize> have = doa2u_import::CountInstalled(
        kSwapGame, run->user_data, [&run](const std::string& line) { PostLog(run, line); });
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

  // True when no ready marker is left.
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
    PostLog(run, Utf8(marker) + " removed (" + why + "; the new doa3.new is left alone at the next start)");
    return true;
  }
};

// ---- Pure parts -----------------------------------------------------------------------------------------------------
void ChildLines::Add(std::string_view line) {
  doa2u_import::ChildLines c;
  c.result_seen = result_seen;
  c.result_word = std::move(result_word);
  c.report = std::move(report);
  c.refused = refused;
  c.refused_code = std::move(refused_code);
  c.refused_text = std::move(refused_text);
  c.last_plain = std::move(last_plain);
  c.progress.step = static_cast<doa2u_import::Progress::Step>(progress.step);
  c.progress.phase = std::move(progress.phase);
  c.progress.done = progress.done;
  c.progress.total = progress.total;
  c.Add(line);
  result_seen = c.result_seen;
  result_word = std::move(c.result_word);
  report = std::move(c.report);
  refused = c.refused;
  refused_code = std::move(c.refused_code);
  refused_text = std::move(c.refused_text);
  last_plain = std::move(c.last_plain);
  progress.step = static_cast<Progress::Step>(c.progress.step);
  progress.phase = std::move(c.progress.phase);
  progress.done = c.progress.done;
  progress.total = c.progress.total;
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
  } else if (lines.result_seen) {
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
  if (code == "wrong-doa3") return Outcome::kWrongDoa3;
  if (code == "doa4-files-differ") return Outcome::kGameFilesDiffer;
  if (code == "no-space") return Outcome::kNoSpace;
  if (code == "no-write") return Outcome::kNoWriteAccess;
  if (code == "read-error") return Outcome::kReadError;
  return Outcome::kFailed;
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
        lines.push_back("Earlier DOA3 costume copies in " + Utf8(user_data / "costumes_old") + " take " +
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
    case Outcome::kWrongDoa3:
      lines.emplace_back(kWrongDoa3Line);
      break;
    case Outcome::kGameFilesDiffer:
      lines.emplace_back(kGameFilesDifferLine);
      break;
    case Outcome::kNoSpace: {
      const fs::path& folder = r.space_folder.empty() ? user_data : r.space_folder;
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
      lines.push_back(with_detail("The DOA3 files could not be read"));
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
      lines.push_back(with_detail("The DOA3 import failed"));
      if (!r.log.empty()) lines.push_back("Log: " + Utf8(r.log));
      break;
    case Outcome::kDownloadFailed: {
      const std::string manual = "download " + r.asset +
                                 " from the release page, delete the old doa2u folder beside dead_or_alive_4.exe if "
                                 "there is one, and unzip the file so that the doa2u folder sits beside "
                                 "dead_or_alive_4.exe.";
      std::string advice;
      switch (r.cause) {
        case doa2u_importer::FailCause::kNetwork:
          advice = "Check your connection, then start the DOA3 import again. Or " + manual;
          break;
        case doa2u_importer::FailCause::kNoFileYet:
          advice = "Try again later.";
          break;
        case doa2u_importer::FailCause::kNotWritten:
          advice = "Check that the game folder's drive has free space and that the folder is not read-only, then "
                   "start the DOA3 import again.";
          break;
        case doa2u_importer::FailCause::kOtherCopy:
          advice = "Wait until the other copy of the game has finished, then start the DOA3 import again.";
          break;
        case doa2u_importer::FailCause::kNone:
        case doa2u_importer::FailCause::kUnexpected:
        case doa2u_importer::FailCause::kPathTooLong:
          advice = "Start the DOA3 import again. If it fails again, " + manual;
          break;
      }
      lines.push_back("The DOA3 importer could not be downloaded" + (r.detail.empty() ? "" : " (" + r.detail + ")") +
                      ". " + advice);
      break;
    }
    case Outcome::kUnpackFailed:
      if (r.cause == doa2u_importer::FailCause::kPathTooLong) {
        lines.push_back("The DOA3 importer download could not be unpacked (" + r.detail +
                        "). Move the game folder to a shorter path, for example C:\\Games\\DOA4, and start the game "
                        "from there.");
      } else {
        lines.push_back(with_detail("The DOA3 importer download could not be unpacked"));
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
      return "Copying the DOA3 files from the disc image";
    case Progress::Step::kStarting:
      return "Starting the importer";
    case Progress::Step::kDownload: {
      const std::string total = FormatMB(p.get_total);
      const std::string done = p.get_done == p.get_total ? total.substr(0, total.size() - 3)
                                                         : std::to_string(p.get_done >> 20);
      return "Downloading the DOA3 importer: " + done + " of " + total;
    }
    case Progress::Step::kUnpack:
      return "Unpacking the DOA3 importer: " + std::to_string(p.get_done) + " of " + std::to_string(p.get_total) +
             " files";
    case Progress::Step::kImporter:
      break;
  }
  if (p.phase == "checking") return "Checking the DOA3 files";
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

double ProgressFraction(const Progress& p) {
  doa2u_import::Progress q;
  q.step = static_cast<doa2u_import::Progress::Step>(p.step);
  q.phase = p.phase;
  q.done = p.done;
  q.total = p.total;
  q.disc_done = p.disc_done;
  q.disc_total = p.disc_total;
  q.get_done = p.get_done;
  q.get_total = p.get_total;
  return doa2u_import::ProgressFraction(q);
}

std::string_view OutcomeName(Outcome outcome) {
  switch (outcome) {
    case Outcome::kRunning:
      return "kRunning";
    case Outcome::kReady:
      return "kReady";
    case Outcome::kCancelled:
      return "kCancelled";
    case Outcome::kWrongDoa3:
      return "kWrongDoa3";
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
                        const fs::path& doa3_folder, const fs::path& log) {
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
            L"doa3_importer", L"import",
            L"--user-data", user_data.wstring(),
            L"--engine",    (exe_folder / "doa2u" / "engine").wstring(),
            L"--game",      game_root.wstring(),
            L"--doa3",      doa3_folder.wstring(),
            L"--probe-exe", probe_exe.wstring(),
            L"--from-game", L"--progress"};
  return r;
}

fs::path DiscFolder(const fs::path& user_data) { return user_data / "costumes_work" / "doa3-disc"; }

fs::path ImporterEntry(const fs::path& exe_folder) {
  return (exe_folder / doa2u_importer::kFolder / "importer" / "doa3_importer" / "__main__.py").make_preferred();
}

doa2u_importer::Need DecideDoa3(const fs::path& exe_folder, const std::optional<doa2u_importer::Pin>& pin) {
  const doa2u_importer::Need need = doa2u_importer::Decide(exe_folder, pin);
  if (need != doa2u_importer::Need::kUse) return need;
  std::error_code ec;
  if (fs::is_regular_file(fs::status(ImporterEntry(exe_folder), ec))) return doa2u_importer::Need::kUse;
  return pin ? doa2u_importer::Need::kDownload : doa2u_importer::Need::kMissing;
}

fs::path InstalledVersionFile(const fs::path& user_data) {
  return user_data / "costumes" / "doa3" / "doa3-import.json";
}

fs::path BundledVersionFile(const fs::path& exe_folder) {
  return exe_folder / "doa2u" / "importer" / "doa3_importer" / "data" / "version.json";
}

std::optional<int> PinConversionVersion(const fs::path& exe_folder, const std::optional<doa2u_importer::Pin>& pin) {
  if (!pin || pin->doa3_conversion_version <= 0) return std::nullopt;
  if (DecideDoa3(exe_folder, pin) != doa2u_importer::Need::kDownload) return std::nullopt;
  return pin->doa3_conversion_version;
}

std::string ReimportNote(const fs::path& user_data, const fs::path& exe_folder, std::optional<int> pin_library_version,
                         std::optional<int> pin_conversion_version) {
  return doa2u_import::ReimportNoteFor(InstalledVersionFile(user_data), BundledVersionFile(exe_folder),
                                       pin_library_version, pin_conversion_version)
             ? std::string(kReimportLine)
             : std::string();
}

StartupDoa3 DecideStartup(bool lobby, bool pending, bool first_run_shown) {
  return {lobby && pending && !first_run_shown};
}

bool StartAllowed(bool lobby) { return lobby; }

// ---- Flow -----------------------------------------------------------------------------------------------------------
Flow::Flow(Effects effects) : fx_(std::move(effects)), token_(std::make_shared<Token>()) { token_->flow = this; }

Flow::~Flow() {
  token_->flow = nullptr;
  token_.reset();
}

void Flow::Log(const std::string& line) const {
  if (fx_.log) fx_.log("doa3: " + line);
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
  convert_samples_.clear();
}

void Flow::Finish(Result r) {
  if (r.outcome == Outcome::kReady && fx_.save_pending) {
    const std::string err = fx_.save_pending(false);
    if (!err.empty()) Log("could not clear the pending flag: " + err);
  }
  Log("result " + std::string(OutcomeName(r.outcome)) + (r.detail.empty() ? std::string() : ": " + r.detail));
  result_ = std::move(r);
  stage_ = Stage::kResult;
  download_note_.reset();
}

bool Flow::Start(const fs::path& game_root, const fs::path& user_data, const fs::path& exe_folder) {
  const auto refuse = [&](std::string text) {
    Log("start refused: " + text);
    refusal_ = std::move(text);
    return false;
  };
  if (busy()) return refuse(std::string(kBusyText));
  if (shut_down_) return refuse("the game is closing");
  if (source_.empty()) return refuse("no DOA3 folder or disc image chosen");
  refusal_.clear();
  result_.reset();
  progress_ = {};
  convert_samples_.clear();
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
  need_ = DecideDoa3(exe_folder, fx_.pin);
  if (need_ == doa2u_importer::Need::kMissing) {
    std::error_code ec_py;
    const fs::path python = PythonExe(exe_folder);
    const fs::path missing = fs::is_regular_file(fs::status(python, ec_py)) ? ImporterEntry(exe_folder) : python;
    Finish(Make(Outcome::kMissingImporter, Utf8(missing)));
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
  if (!SpaceOk()) return;
  Launch();
}

bool Flow::SpaceOk() {
  uint64_t need = kImportPeakBytes + disc_bytes_;
  uint64_t game_need = 0;
  if (need_ == doa2u_importer::Need::kDownload && fx_.pin) game_need = fx_.pin->zip_bytes + fx_.pin->unpacked_bytes;
  const bool same_drive = game_need > 0 && doa2u_importer::SameDrive(user_data_, exe_folder_);
  if (same_drive) need += game_need;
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
    if (name_folder) r.space_folder = folder;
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
  const std::string stamp = fx_.stamp ? fx_.stamp() : doa2u_import::LocalStamp();
  run->log = user_data_ / "costumes_work" / ("doa3-import-" + stamp + ".log");
  run_ = run;
  stage_ = Stage::kRunning;
  progress_ = {};
  convert_samples_.clear();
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
    if (!done) run->abandoned = true;
  }
  Log(done ? "shutdown: the import has stopped" : "shutdown: the import's worker is still running");
  return done;
}

void Flow::OnProgress(const Run* run, const Progress& p) {
  if (stage_ != Stage::kRunning || run != run_.get()) return;
  if (p.step != progress_.step || p.phase != progress_.phase) Log("phase " + ProgressText(p));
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
  if (!download_note_) {
    if (!fx_.windows || !fx_.pin || DecideDoa3(fx_.exe_folder, fx_.pin) != doa2u_importer::Need::kDownload) {
      download_note_ = "";
    } else {
      download_note_ = "The first import downloads the DOA3 importer from GitHub (about " +
                       FormatMB(fx_.pin->zip_bytes) + ", about " + FormatMB(fx_.pin->unpacked_bytes) +
                       " on disk).";
    }
  }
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

}  // namespace doa4::doa3_import
