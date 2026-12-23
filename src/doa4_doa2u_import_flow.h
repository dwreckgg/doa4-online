// The DOA2U one-pick import's screen logic, without ImGui (one-pick spec 4.6 and 11, plan Task 5): choose the player's
// DOA2U disc image or folder, run the importer in the background (the disc extract first for an image), show progress,
// cancel, and show the result. One Flow, owned by the app, is shared by the first-run screen, the start-up offer and the
// Esc menu's Extras tab (spec 11c): closing a screen never touches it. Only Cancel, Shutdown (game exit) and a new Start
// after a result change a run. ~Flow cancels nothing (no destructor cancel): the app calls Shutdown first.
// Every outside effect (dialogs, the child process, the disc extract, the worker thread, the settings, free space, the
// swap-done flag, the log) is injected, so the host test drives it with fakes.
//
// Threading (as suits_import::Flow): every Flow method and every `post`ed callback runs on the UI thread. `run_async`
// runs one function, the worker, which never holds the Flow: it holds a Run block (the copied effects, the paths, an
// atomic cancel flag, the job under a mutex) and `post`s progress and the final result. Each posted callback checks the
// guard token (gone after ~Flow) and that its Run is still the Flow's current one, so a late post does nothing.
//
// The worker, in order: (0) a download due (Start's Decide): get_importer, whose non-kOk result ends the run (kCancelled,
// kDownloadFailed, kUnpackFailed; a throw or an empty get_importer is kFailed); (1) an image source: ExtractFn into <ud>/costumes_work/doa2u-disc (its DOA2 folder is then the
// importer's --doa2u); (2) a finished library still waiting for the next start is set aside (SetFinishedAside), then
// StartJobFn inside a try (a throw or a null job is kFailed); (3) every poll_ms: read the
// job's log_path() (the name the job actually created) with LogTail, parse each whole line with ParseAtLine, and on
// a cancel kill the job once; once the process has ended, one last read, then JudgeChild. A torn last line (no LF)
// is never read, so it counts as absent. A ready run's report is then read for failed costumes (ReadFailures): when some
// failed and the new library has fewer costumes or fewer looks (LibrarySize) than the one of the next start
// (CountInstalled), the ready marker is removed, so the next start leaves the new library alone in
// costumes_work/doa2u.new (the next import moves it to costumes_old), and the result is kKeptInstalled. A smaller library
// without failures (another source, picked on purpose) is put in place as always. (4) The disc folder
// <ud>/costumes_work/doa2u-disc is removed at kReady,
// kWrongDoa2u and kGameFilesDiffer (whatever the source; plan-check S8 and the Task 4 carry), kept otherwise; at kReady
// the bytes under <ud>/costumes_old/doa2u* are summed for the result screen (spec 11.4). (5) The result is posted.
//
// The importer itself (importer download spec 4.3-4.5, plan Task 3): Start asks doa2u_importer::Decide once (P15) with
// Effects::pin. A release exe (pin set) whose <exe>/doa2u has no marker naming the pin's content_id downloads it: the
// worker runs Effects::get_importer first of all, before the disc extract, and goes on only after kOk (never with the
// folder that was there, P14). A self-built exe (no pin) never downloads: no python.exe is kMissingImporter.
//
// Pending flag (doa4_doa2u_import_pending): set by an accepted Start (after its checks, before any run or queue), with
// the source saved as doa4_doa2u_source; cleared only at kReady. Any other ending leaves it set, so the next start
// offers the import again (DecideStartup).
//
// Swap first (plan-check S3): a Start while swap_done() reads false is queued (Stage::kQueued, busy); the first Tick()
// that sees swap_done() true launches it. The app sets the flag once per process, after CompleteSwapAtStart or on
// InstallSuitsAndColours' early return (5a ruling), so a queued Start never waits for a swap that cannot come.

#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "doa4_doa2u_import_disc.h"
#include "doa4_doa2u_importer_get.h"

namespace doa4::doa2u_import {

// ---- Fixed copy (constraints.md "Exact player texts"; tests pin each) -------------------------------------------------
inline constexpr std::string_view kSectionTitle =
    "DOA2U (NTSC) costumes (optional): needs your own NTSC copy of Dead or Alive 2 Ultimate";
inline constexpr std::string_view kReadyLine =
    "The DOA2U costumes are ready. They are put in place when the game next starts.";
inline constexpr std::string_view kRestartLine = "Restart the game to use them.";
inline constexpr std::string_view kCancelledLine = "Import cancelled. Nothing was changed.";
inline constexpr std::string_view kWrongDoa2uLine =
    "This folder or disc is not a DOA2U copy the costumes can be built from. Nothing was changed.";
inline constexpr std::string_view kGameFilesDifferLine =
    "Your DOA4 game files are not a version the DOA2U costumes are built from. Nothing was changed.";
// Spec 4.5: only a self-built exe can show it now (a release exe downloads the importer instead).
inline constexpr std::string_view kMissingImporterLine =
    "The DOA2U importer files are missing from this folder. Self-built games need the doa2u folder from "
    "tools/doa2u_stage.py.";
inline constexpr std::string_view kUnsupportedLine = "The DOA2U import runs on Windows only for now.";
inline constexpr std::string_view kReimportLine =
    "These costumes were built by an older importer. Import them again to get the newest ones.";
inline constexpr std::string_view kBusyText = "Wait for the DOA2U import to finish first.";
inline constexpr std::string_view kAsciiLimitLine =
    "The DOA2U import cannot use a folder whose name has letters outside English yet.";
// The start-up offer's two buttons (spec 4.6; drawn by the setup dialog in 5b).
inline constexpr std::string_view kOfferAgainButton = "Import the DOA2U costumes again";
inline constexpr std::string_view kOfferSkipButton = "Start without DOA2U costumes";
inline constexpr std::string_view kChosenPrefix = "DOA2U costumes from: ";

// ---- Free space (G8) ------------------------------------------------------------------------------------------------
// Measured (Task 7 Run 1, ledger 2026-11-29 06:09; final review A m-1, OP-SDD39), sampling costumes_work and the new
// library N every 5 s over a full import: the largest sum seen was 2,409.5 MB, and the bound max(costumes_work) +
// max(N) = 2,177.4 + 671.0 = 2,848 MB is under 3 GiB with about 370 MB of room (a 5 s sample can miss a shorter peak).
// The importer already kept its converted files for reuse then (since 2026-11-28; the store is in costumes_work, so it is
// in these numbers). It has changed since (a second conversion route, 2026-11-30): measure again before lowering this.
// An image source adds what its extract writes (Effects::disc_bytes): the costume entries of the three afs files alone
// on a disc whose tables read, kDiscExtractBytes (the four files whole: 4,184 MB) when that is not known.
inline constexpr uint64_t kImportPeakBytes = uint64_t(3) << 30;
inline constexpr uint64_t kDiscExtractBytes = uint64_t(4184) << 20;

enum class Outcome {
  kRunning,
  kReady,
  kCancelled,
  kWrongDoa2u,
  kGameFilesDiffer,
  kNoSpace,
  kNoWriteAccess,
  kReadError,
  kMissingImporter,
  kUnsupported,
  kAsciiLimit,  // OP5; no producer yet: spec 11.6's fallback comes only if Task 7 Run 1 needs it
  kFailed,
  kDownloadFailed,  // the importer download (GetResult kDownloadFailed): detail = the reason, asset = the pin's name
  kUnpackFailed,    // the importer download's unpack or swap (GetResult kUnpackFailed): detail = the entry or reason
  kKeptInstalled    // the import ended ready, but some costumes failed and the library in use has more: that one stays
};
enum class Stage { kChoose, kQueued, kRunning, kResult };

// What the importer's report (the path on its "@result ready" line) says went wrong: the different costumes of its
// "failed" list (one that failed on both routes counts once) and its "plan_failures" (one entry for each character
// whose costumes were all left out). Its "skipped" list is not counted: it only ever holds ein05, whose conversion is
// known to fail (convert.py EIN05_SKIP), so a complete import has that entry too.
struct ImportFailures {
  int costumes = 0;
  int characters = 0;
  bool any() const { return costumes > 0 || characters > 0; }
};
// nullopt when the report is missing, is not JSON or has no "failed" list.
std::optional<ImportFailures> ReadFailures(const std::filesystem::path& report);
// "3 costumes could not be converted", "The costumes of 1 character could not be converted", or "3 costumes and all
// those of 1 character could not be converted".
std::string FailedText(const ImportFailures& failures);

struct Result {
  Outcome outcome = Outcome::kRunning;
  std::string detail;                     // UTF-8: the importer's refusal text, a file name, an exit code
  std::filesystem::path log;              // the child's log (log_path()), when a child was started
  std::filesystem::path report;           // the @result line's report path ("-" or none: empty)
  uint64_t bytes_needed = 0, bytes_free = 0;  // kNoSpace found by Start (0 when the importer refused no-space)
  uint64_t old_bytes = 0;                 // kReady: the bytes under <ud>/costumes_old/doa2u*
  int old_folders = 0;                    // kReady: how many such folders
  std::filesystem::path space_folder;     // kNoSpace: the folder whose drive is short ("" = the user data, P7)
  std::string asset;                      // kDownloadFailed: the pin's asset name (the manual route's file)
  // kDownloadFailed / kUnpackFailed: GetResult::cause, copied by the worker; picks ResultLinesFor's advice sentence
  doa2u_importer::FailCause cause = doa2u_importer::FailCause::kNone;
  ImportFailures failures;                  // kReady and kKeptInstalled: what the report says failed
  // kKeptInstalled: this import's costumes, and those of the library kept; both 0 when they could not be compared
  int new_costumes = 0, kept_costumes = 0;
};

// What the worker shows while it runs. step kImporter carries the importer's last @phase word and @progress numbers
// (`done` / `total` count conversion JOBS, editor + pivot: never a costume count). kDownload / kUnpack carry the
// importer download's GetProgress in get_done / get_total (bytes of the zip; zip entries).
struct Progress {
  enum class Step { kWaiting, kDisc, kStarting, kImporter, kDownload, kUnpack } step = Step::kWaiting;
  std::string phase;
  int done = 0, total = 0;
  uint64_t disc_done = 0, disc_total = 0;
  uint64_t get_done = 0, get_total = 0;
  // Converting only: the Flow's estimate of the seconds left (EtaFromSamples); -1 = none shown. The worker never sets
  // it, and SameProgress ignores it.
  int eta_s = -1;
};
// One converting snapshot as the Flow saw it, for the time-left estimate: when (now_s) and how many jobs were done.
struct EtaSample {
  double t = 0.0;
  int done = 0;
};

// ---- The child process, as the flow sees it -------------------------------------------------------------------------
struct JobRequest {
  std::filesystem::path exe;
  std::vector<std::wstring> args;  // after the program
  std::filesystem::path cwd;
  std::filesystem::path log;       // the requested log name; the job may create another (log_path)
};
// What ChildJob offers. running() and exit_code() are called by the worker; Kill() by the worker and by Shutdown (UI
// thread), so it must be safe from two threads.
struct Job {
  virtual ~Job() = default;
  virtual bool running() const = 0;
  virtual int exit_code() const = 0;
  virtual void Kill() = 0;
  virtual std::filesystem::path log_path() const = 0;
};
// Null with *error on failure; may throw (ChildJob::Start's u8string, Task 3 review M5): the flow catches it.
using StartJobFn = std::function<std::unique_ptr<Job>(const JobRequest&, std::string* error)>;
// The real one: ChildJob::Start behind Job (5b passes this as Effects::start_job).
std::unique_ptr<Job> StartChildJob(const JobRequest& request, std::string* error);

// ExtractDoa2uFiles' shape (5b passes a lambda calling it).
using ExtractFn = std::function<DiscResult(const std::filesystem::path& image, const std::filesystem::path& target_dir,
                                           std::function<bool()> cancelled,
                                           std::function<void(uint64_t done, uint64_t total)> progress)>;

// doa2u_importer::GetImporter's shape with the deps bound (Task 4 passes a lambda capturing nothing that builds GameDeps
// and calls it). Runs on the worker; may throw (the flow catches it: kFailed "the importer download stopped: <what>").
using GetImporterFn = std::function<doa2u_importer::GetResult(
    const std::filesystem::path& exe_folder, const doa2u_importer::Pin& pin, const std::function<bool()>& cancelled,
    const std::function<void(const doa2u_importer::GetProgress&)>& progress)>;

#if defined(_WIN32) || defined(__linux__)
inline constexpr bool kWindows = true;
#else
inline constexpr bool kWindows = false;
#endif

struct Effects {
  // File dialogs (UI thread); the argument is the folder to start in (empty: the dialog's default); nullopt = cancelled.
  std::function<std::optional<std::filesystem::path>(const std::filesystem::path&)> pick_iso, pick_folder;
  // The worker calls start_job, extract_disc (and the two callbacks it gives it) and post. After a Shutdown that
  // returned false it calls post no more (Run::abandoned); start_job and extract_disc may still be inside a call or
  // reach one call more, and the Job that start_job returned is still used (running, exit_code, Kill, log_path) until
  // the worker ends. So neither function nor the Job may capture or point into the app or anything it owns
  // (StartChildJob, whose ChildJob holds only its own handles, and a lambda calling ExtractDoa2uFiles capture nothing).
  StartJobFn start_job;                                   // empty: kFailed
  ExtractFn extract_disc;                                 // empty: an image source is kFailed
  // The bytes extract_disc would write for the image (Doa2uExtractBytes), asked once by Start on the UI thread; empty
  // or nullopt: kDiscExtractBytes.
  std::function<std::optional<uint64_t>(const std::filesystem::path&)> disc_bytes;
  std::function<void(std::function<void()>)> run_async;   // runs the worker on another thread; empty: kFailed
  // Back to the UI thread. Called with the Run's mutex held, so it must never wait for the UI thread to run anything
  // (CallInUIThread queues; on Win32 it retries PostMessage while the queue is full, a wait for room in the queue, not
  // for the UI thread), and a callable it runs inline must not call Shutdown. The callable it queues may run after
  // Shutdown: it may hold what the Flow gave it (its token), never the app (the X2 menu flow's [this, fn] wrapper is not
  // a model here).
  std::function<void(std::function<void()>)> post;
  // Each returns an error text, "" when saved.
  std::function<std::string(bool)> save_pending;                        // doa4_doa2u_import_pending
  std::function<std::string(const std::filesystem::path&)> save_source;  // doa4_doa2u_source
  std::function<bool()> swap_done;  // the app's doa2u_swap_done_ (UI thread); empty: true
  // Free bytes on the drive of the folder; nullopt: unknown (the check is skipped and logged). Empty: filesystem::space.
  std::function<std::optional<uint64_t>(const std::filesystem::path&)> free_bytes;
  std::function<std::string()> stamp;          // the log name's stamp; empty: local "%Y%m%d-%H%M%S"
  std::function<void(const std::string&)> log;  // UI thread only
  std::function<double()> now_s;  // seconds on a steady clock, for the time-left estimate (UI thread); empty: SteadySeconds
  bool windows = kWindows;  // false: Start ends in kUnsupported (a test seam on Windows)
  int poll_ms = 250;        // the worker's log read interval (spec 4.2)
  // The importer download (P2, P11). pin: a release exe's pin; nullopt = self-built: never downloads. get_importer: the
  // worker calls it, first of all, when Start's Decide said kDownload; empty then: kFailed "the importer cannot be
  // downloaded in this build". Same no-capture rule as start_job and extract_disc (the worker may outlive the app).
  // exe_folder: for DownloadNote() only (drawn before any Start; Start uses its own argument).
  std::optional<doa2u_importer::Pin> pin;
  GetImporterFn get_importer;
  std::filesystem::path exe_folder;
};

struct Token;  // the guard a posted callback checks
struct Run;    // what the worker holds (flow.cpp)
struct FlowBridge;

class Flow {
 public:
  explicit Flow(Effects effects);
  ~Flow();  // cancels nothing; posts that run later do nothing
  Flow(const Flow&) = delete;
  Flow& operator=(const Flow&) = delete;

  // Refused (nothing happens) while busy. The dialog starts in the folder of the last pick.
  void ChooseImage();
  void ChooseFolder();
  void SetSource(const std::filesystem::path& source);  // the start-up offer's saved doa4_doa2u_source
  void Clear();                                         // forget the source (not while busy)
  // From kChoose or kResult. False, with refusal() set and logged and nothing changed: while busy (kBusyText), after
  // Shutdown, or with no source. Otherwise true; the checks below end in kResult at once, without the pending flag:
  // !windows -> kUnsupported; doa2u_importer::Decide(exe_folder, Effects::pin): kMissing (self-built, no
  // <exe>/doa2u/engine/_internal/python/python.exe) -> kMissingImporter (detail: that path), kDownload -> make
  // <exe>/doa2u_download, failing that kNoWriteAccess (detail "<exe folder>: <error>"); <ud>/costumes_work cannot be
  // made -> kNoWriteAccess; then the space check (SpaceOk) -> kNoSpace. A source that is a folder is a folder;
  // anything else is a disc image.
  bool Start(const std::filesystem::path& game_root, const std::filesystem::path& user_data,
             const std::filesystem::path& exe_folder);
  // UI thread, every frame / UiTick: launches a queued Start once swap_done() reads true, after checking the free
  // space again (X2 may have written GBs meanwhile, OP6): a shortage then ends in kNoSpace, pending kept set.
  void Tick();
  void Cancel();  // kQueued: kCancelled at once; kRunning: asks the worker to stop (it kills the job once)
  void Back();    // kResult -> kChoose (the source stays)
  // Game exit (5b calls it beside EndMenuSuits, under the 5 s watchdog): sets cancel, kills the job (again every
  // 20 ms while it runs), and waits for the worker's end up to `bound`. True when no worker runs any more: the app may
  // join its thread at once. False: the worker still runs (blocked in a read); Shutdown marks its Run abandoned under
  // the Run's mutex, so from then on it calls post no more (no progress, log or result reaches the app), and the app
  // may detach it. Later Starts are refused. In kQueued there is no worker: true at once, pending stays set, the
  // queue never launches, and busy() stays true for the rest of the process (the game is closing).
  bool Shutdown(std::chrono::milliseconds bound);

  Stage stage() const { return stage_; }
  bool busy() const { return stage_ == Stage::kQueued || stage_ == Stage::kRunning; }
  const std::filesystem::path& source() const { return source_; }
  const Progress& progress() const { return progress_; }  // the latest posted snapshot
  const std::optional<Result>& result() const { return result_; }
  const std::string& refusal() const { return refusal_; }  // the last refused Start's text, "" after an accepted one
  std::vector<std::string> ResultLines() const;           // kResult only
  bool can_retry() const;  // kResult, and not kReady / kUnsupported / kMissingImporter (kDownloadFailed and
                           // kUnpackFailed: true, the import can be started again)
  // The view's "Choose another..." (X2's rule, suits_import_view.cpp: can_retry() or nothing to restart): kResult and
  // not kReady. After kReady the restart line is the way on.
  bool back_offered() const;
  // P11: doa2u_importer::DownloadNote(Effects::exe_folder, Effects::pin), computed at the first call and cached until
  // the next Finish (a download that ended kReady put the marker in place, so the note then goes); "" when no download
  // is due (and always for a self-built exe, and when Effects::windows is false: that section is drawn disabled).
  const std::string& DownloadNote();

 private:
  friend struct FlowBridge;
  void Log(const std::string& line) const;
  void Launch();
  // The G8 check (Start, and Tick's re-check): the user data's drive needs kImportPeakBytes (+ disc_bytes_ for an
  // image); with a download due, the game folder's drive needs pin zip_bytes + unpacked_bytes (spec 4.4): on the same
  // drive (SameDrive) the two add up in one check, else a second check on the exe folder (space_folder = it). False
  // after Finish(kNoSpace). A free size that is unknown skips that check (logged).
  bool SpaceOk();
  void Finish(Result r);
  void OnProgress(const Run* run, const Progress& p);
  void OnResult(const Run* run, Result r);

  Effects fx_;
  Stage stage_ = Stage::kChoose;
  std::filesystem::path source_, last_dir_, game_root_, user_data_, exe_folder_;
  bool image_ = false;
  uint64_t disc_bytes_ = 0;  // what the extract of the image writes (0: a folder source); set by Start
  doa2u_importer::Need need_ = doa2u_importer::Need::kUse;  // Start's Decide (P15); the worker acts on it
  std::optional<std::string> download_note_;               // DownloadNote's cache; reset by Finish
  Progress progress_;
  std::vector<EtaSample> convert_samples_;  // this run's converting snapshots with a total (cleared with progress_)
  std::optional<Result> result_;
  std::string refusal_;
  std::shared_ptr<Run> run_;
  bool cancel_sent_ = false, shut_down_ = false;
  std::shared_ptr<Token> token_;
};

// ---- Pure parts (host-tested on their own) ----------------------------------------------------------------------------
// What the worker gathered from the child's log lines (ParseAtLine'd; nullopt lines are plain text).
struct ChildLines {
  bool result_seen = false;
  std::string result_word, report;       // the last @result
  bool refused = false;
  std::string refused_code, refused_text;  // the last @refused
  std::string last_plain;                // the last plain (non-@) line, at most 300 bytes
  Progress progress;                     // step kImporter, the last @phase and @progress
  void Add(std::string_view line);
};
// kReady only for `@result ready` AND exit 0 (the line is written while the importer still holds its lock). Then a
// cancel asked -> kCancelled; then a @refused code -> OutcomeForRefusal (detail = its text); else kFailed, detail:
// after a @result that is not ready, "the importer reported a failed run[ (report <path>)][, exit code <n>]";
// with no @result, "the importer ended without a result" for exit 0, "the importer ended with exit code <n>[: <last
// plain line>]" otherwise. (A "ready" line with an exit other than 0 is the exit-code text.)
Result JudgeChild(const ChildLines& lines, int exit_code, bool cancel_requested);
// wrong-doa2u, doa4-files-differ, no-space, no-write, read-error -> their outcome; every other code -> kFailed.
Outcome OutcomeForRefusal(std::string_view code);
// The result screen's lines for `r`, `user_data` naming the folder in kReady and in kNoSpace (kNoSpace names
// r.space_folder instead when it is set, P7). kReady ends with kRestartLine in every place (plan-check N12: no restart
// latch, spec 11.1); kFailed ends with "Log: <path>" when a log exists. kDownloadFailed and kUnpackFailed are spec
// 4.4's texts with the detail (and the asset) filled in; kDownloadFailed's advice sentence follows r.cause (text fix
// T1: kNone and any non-download cause get kUnexpected's), and kUnpackFailed with kPathTooLong ends with where to move
// the game folder instead of "Nothing was changed." (T2).
std::vector<std::string> ResultLinesFor(const Result& r, const std::filesystem::path& user_data);
std::string ProgressText(const Progress& p);   // "Converting: 37 of 512 jobs done" and the others (flow.cpp);
                                               // with eta_s >= 0: "Converting: 37 of 512 jobs done (about 8 minutes left)";
                                               // kDownload "Downloading the DOA2U importer: <a> of <FormatMB(get_total)>"
                                               // with a = get_done >> 20, or FormatMB's figure of get_total when
                                               // get_done == get_total (R-PF8: the end reads "183 of 183 MB");
                                               // kUnpack "Unpacking the DOA2U importer: <done> of <total> files"
// The time-left estimate for the converting step: `jobs` jobs finished in `elapsed_s` seconds, `left` jobs to go. The
// average over those jobs times `left`, rounded up, at most kEtaMaxS. -1 (none) below kEtaMinJobs jobs or kEtaMinS
// seconds, when left <= 0, or when elapsed_s is negative.
inline constexpr int kEtaMinJobs = 5;
inline constexpr double kEtaMinS = 5.0;
inline constexpr double kEtaWindowS = 60.0;
inline constexpr int kEtaMaxS = 99 * 60;
int EtaSeconds(int jobs, double elapsed_s, int left);
// The estimate from a run's snapshots, oldest first; the last one is now. The rate comes from the newest earlier
// snapshot that is at least kEtaWindowS older than now with at least kEtaMinJobs jobs done since (EtaSeconds over that
// span). So a burst of jobs reused from an earlier import (a resumed or repeated import finishes those in moments)
// drops out of the estimate a minute after it, instead of shortening it for the rest of the run. -1 while no snapshot
// qualifies (the first minute of the step).
int EtaFromSamples(const std::vector<EtaSample>& samples, int total);
double SteadySeconds();  // std::chrono::steady_clock now, in seconds (> 0): now_s when Effects leaves it empty
// "less than a minute left" below 60 s; "more than 90 minutes left" at kEtaMaxS (the cap); else "about N minute(s)
// left", N = seconds / 60 rounded to the nearest (>= 1).
std::string EtaText(int seconds);
double ProgressFraction(const Progress& p);    // 0..1 for the bar
std::string FormatMB(uint64_t bytes);          // suits_import::FormatMB's rule: ceil(bytes / 2^20), "<n> MB"
std::string_view OutcomeName(Outcome outcome);  // "kReady"

// The child's command line (spec 4.2 with fix a; never --cache, ruling OP-SDD6).
JobRequest BuildRequest(const std::filesystem::path& exe_folder, const std::filesystem::path& user_data,
                        const std::filesystem::path& game_root, const std::filesystem::path& doa2u_folder,
                        const std::filesystem::path& log);
// <exe>/doa2u/engine/_internal/python/python.exe, built from doa2u_importer::kFolder and kPythonRel (R-PF3), so Decide
// and the flow test the same file.
std::filesystem::path PythonExe(const std::filesystem::path& exe_folder);
std::filesystem::path DiscFolder(const std::filesystem::path& user_data);    // <ud>/costumes_work/doa2u-disc

// Plan-check B2: the "library_version" integer of a version file (`"library_version": <digits>`, spaces allowed
// around the colon), from at most its first 4096 bytes; nullopt when missing, unreadable or not matched.
std::optional<int> ReadLibraryVersion(const std::filesystem::path& file);
std::optional<int> ReadConversionVersion(const std::filesystem::path& file);  // "conversion_version", the same way
std::filesystem::path InstalledVersionFile(const std::filesystem::path& user_data);  // <ud>/costumes/doa2u/doa2u-import.json
std::filesystem::path BundledVersionFile(const std::filesystem::path& exe_folder);   // <exe>/doa2u/importer/doa2u_importer/data/version.json
// kReimportLine when the installed library's version file reads and its library_version or its conversion_version (what
// a fix of the converted models raises) is below the bundled one; "" otherwise. An installed file without a
// conversion_version counts as older than every one. The bundled library_version is pin_library_version when it has a
// value (a release exe: the pin's, P10, so the note shows before the download), else BundledVersionFile(exe_folder)'s (a
// self-built exe); the bundled conversion_version is pin_conversion_version (PinConversionVersion), else that file's. A
// bundled version that cannot be read is not compared.
std::string ReimportNote(const std::filesystem::path& user_data, const std::filesystem::path& exe_folder,
                         std::optional<int> pin_library_version = std::nullopt,
                         std::optional<int> pin_conversion_version = std::nullopt);
// The rule itself over the two version files (DOA3's note uses it too).
bool ReimportNoteFor(const std::filesystem::path& installed_file, const std::filesystem::path& bundled_file,
                     std::optional<int> pin_library_version, std::optional<int> pin_conversion_version);
// The pin's conversion_version while the next import would download the importer first (Decide: kDownload), so the note
// shows before that download. nullopt otherwise: the importer in place is the one the next import runs, and its own
// version.json is what that import would write (so a tree ahead of its pinned importer never shows the note for ever).
std::optional<int> PinConversionVersion(const std::filesystem::path& exe_folder,
                                        const std::optional<doa2u_importer::Pin>& pin);

struct StartupDoa2u {
  bool offer;
};
// offer = lobby && pending && !first_run_shown: suits_import::DecideStartup's twin, with `lobby` in place of !session
// (5b fix 1, M6): colour_costumes::KindOf(session, DOA4_NP) == kLobby, so neither a session process nor a DOA4_NP record
// or replay run gets the offer.
StartupDoa2u DecideStartup(bool lobby, bool pending, bool first_run_shown);
// Every DOA2U Start (the offer's, the first-run screen's, Extras' and the test seam's) is made only in a lobby process
// (5b fix 1, M6): the swap flag is set in every process, so a Start in a match process would run there.
bool StartAllowed(bool lobby);

}  // namespace doa4::doa2u_import
