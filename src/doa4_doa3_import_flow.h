// The DOA3 one-pick import's screen logic, without ImGui: choose the player's DOA3 disc image or folder, run the
// importer in the background (sharing <exe>/doa2u/ engine download and ExtractDoa3Files first for an image), show
// progress, cancel, and show the result. Mirrors doa4_doa2u_import_flow.h and reuses doa2u_import / doa2u_importer
// types and helpers directly (Ruling P8-1).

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

#include "doa4_doa2u_import_flow.h"
#include "doa4_doa3_import_disc.h"

namespace doa4::doa3_import {

// ---- Reused types & helpers (Ruling P8-1) ---------------------------------------------------------------------------
using JobRequest = doa2u_import::JobRequest;
using Job = doa2u_import::Job;
using StartJobFn = doa2u_import::StartJobFn;
using GetImporterFn = doa2u_import::GetImporterFn;
using EtaSample = doa2u_import::EtaSample;
using ImportFailures = doa2u_import::ImportFailures;

using doa2u_import::EtaFromSamples;
using doa2u_import::EtaSeconds;
using doa2u_import::EtaText;
using doa2u_import::FailedText;
using doa2u_import::FormatMB;
using doa2u_import::kEtaMaxS;
using doa2u_import::kEtaMinJobs;
using doa2u_import::kEtaMinS;
using doa2u_import::kEtaWindowS;
using doa2u_import::kWindows;
using doa2u_import::PythonExe;
using doa2u_import::ReadConversionVersion;
using doa2u_import::ReadFailures;
using doa2u_import::ReadLibraryVersion;
using doa2u_import::StartChildJob;
using doa2u_import::SteadySeconds;

// ---- Fixed copy -----------------------------------------------------------------------------------------------------
inline constexpr std::string_view kSectionTitle =
    "DOA3 (Japan) costumes (optional): needs your own copy of Dead or Alive 3 (Japan)";
inline constexpr std::string_view kReadyLine =
    "The DOA3 costumes are ready. They are put in place when the game next starts.";
inline constexpr std::string_view kRestartLine = "Restart the game to use them.";
inline constexpr std::string_view kCancelledLine = "Import cancelled. Nothing was changed.";
inline constexpr std::string_view kWrongDoa3Line =
    "This folder or disc is not a DOA3 copy the costumes can be built from. Nothing was changed.";
inline constexpr std::string_view kGameFilesDifferLine =
    "Your DOA4 game files are not a version the DOA3 costumes are built from. Nothing was changed.";
inline constexpr std::string_view kMissingImporterLine =
    "The DOA3 importer files are missing from this folder. Self-built games need the doa2u folder from "
    "tools/doa2u_stage.py.";
inline constexpr std::string_view kUnsupportedLine = "The DOA3 import runs on Windows only for now.";
inline constexpr std::string_view kReimportLine =
    "These costumes were built by an older importer. Import them again to get the newest ones.";
inline constexpr std::string_view kBusyText = "Wait for the DOA3 import to finish first.";
inline constexpr std::string_view kAsciiLimitLine =
    "The DOA3 import cannot use a folder whose name has letters outside English yet.";
inline constexpr std::string_view kOfferAgainButton = "Import the DOA3 costumes again";
inline constexpr std::string_view kOfferSkipButton = "Start without DOA3 costumes";
inline constexpr std::string_view kChosenPrefix = "DOA3 costumes from: ";

// ---- Free space -----------------------------------------------------------------------------------------------------
// DOA3 has 91 models (~1/3 of DOA2U's 255). An image source adds what its extract writes (Effects::disc_bytes): the
// costume entries of loadfile.afs and Default.xbe, or kDiscExtractBytes when that is not known (both files whole are
// ~422 MiB: loadfile.afs ~418 MiB + Default.xbe ~4 MiB).
inline constexpr uint64_t kImportPeakBytes = uint64_t(2) << 30;
inline constexpr uint64_t kDiscExtractBytes = uint64_t(512) << 20;

enum class Outcome {
  kRunning,
  kReady,
  kCancelled,
  kWrongDoa3,
  kGameFilesDiffer,
  kNoSpace,
  kNoWriteAccess,
  kReadError,
  kMissingImporter,
  kUnsupported,
  kAsciiLimit,
  kFailed,
  kDownloadFailed,
  kUnpackFailed,
  kKeptInstalled  // the import ended ready, but some costumes failed and the library in use has more: that one stays
};
enum class Stage { kChoose, kQueued, kRunning, kResult };

struct Result {
  Outcome outcome = Outcome::kRunning;
  std::string detail;
  std::filesystem::path log;
  std::filesystem::path report;
  uint64_t bytes_needed = 0, bytes_free = 0;
  uint64_t old_bytes = 0;
  int old_folders = 0;
  std::filesystem::path space_folder;
  std::string asset;
  doa2u_importer::FailCause cause = doa2u_importer::FailCause::kNone;
  ImportFailures failures;                  // kReady and kKeptInstalled: what the report says failed
  // kKeptInstalled: this import's costumes, and those of the library kept; both 0 when they could not be compared
  int new_costumes = 0, kept_costumes = 0;
};

struct Progress {
  enum class Step { kWaiting, kDisc, kStarting, kImporter, kDownload, kUnpack } step = Step::kWaiting;
  std::string phase;
  int done = 0, total = 0;
  uint64_t disc_done = 0, disc_total = 0;
  uint64_t get_done = 0, get_total = 0;
  int eta_s = -1;
};

using ExtractFn = std::function<DiscResult(const std::filesystem::path& image, const std::filesystem::path& target_dir,
                                           std::function<bool()> cancelled,
                                           std::function<void(uint64_t done, uint64_t total)> progress)>;

struct Effects {
  std::function<std::optional<std::filesystem::path>(const std::filesystem::path&)> pick_iso, pick_folder;
  StartJobFn start_job;
  ExtractFn extract_disc;
  std::function<std::optional<uint64_t>(const std::filesystem::path&)> disc_bytes;  // Doa3ExtractBytes; as DOA2U's
  std::function<void(std::function<void()>)> run_async;
  std::function<void(std::function<void()>)> post;
  std::function<std::string(bool)> save_pending;                        // doa4_doa3_import_pending
  std::function<std::string(const std::filesystem::path&)> save_source;  // doa4_doa3_source
  std::function<bool()> swap_done;
  std::function<std::optional<uint64_t>(const std::filesystem::path&)> free_bytes;
  std::function<std::string()> stamp;
  std::function<void(const std::string&)> log;
  std::function<double()> now_s;
  bool windows = kWindows;
  int poll_ms = 250;
  std::optional<doa2u_importer::Pin> pin;
  GetImporterFn get_importer;
  std::filesystem::path exe_folder;
};

struct Token;
struct Run;
struct FlowBridge;

class Flow {
 public:
  explicit Flow(Effects effects);
  ~Flow();
  Flow(const Flow&) = delete;
  Flow& operator=(const Flow&) = delete;

  void ChooseImage();
  void ChooseFolder();
  void SetSource(const std::filesystem::path& source);
  void Clear();
  bool Start(const std::filesystem::path& game_root, const std::filesystem::path& user_data,
             const std::filesystem::path& exe_folder);
  void Tick();
  void Cancel();
  void Back();
  bool Shutdown(std::chrono::milliseconds bound);

  Stage stage() const { return stage_; }
  bool busy() const { return stage_ == Stage::kQueued || stage_ == Stage::kRunning; }
  const std::filesystem::path& source() const { return source_; }
  const Progress& progress() const { return progress_; }
  const std::optional<Result>& result() const { return result_; }
  const std::string& refusal() const { return refusal_; }
  std::vector<std::string> ResultLines() const;
  bool can_retry() const;
  bool back_offered() const;
  const std::string& DownloadNote();

 private:
  friend struct FlowBridge;
  void Log(const std::string& line) const;
  void Launch();
  bool SpaceOk();
  void Finish(Result r);
  void OnProgress(const Run* run, const Progress& p);
  void OnResult(const Run* run, Result r);

  Effects fx_;
  Stage stage_ = Stage::kChoose;
  std::filesystem::path source_, last_dir_, game_root_, user_data_, exe_folder_;
  bool image_ = false;
  uint64_t disc_bytes_ = 0;  // what the extract of the image writes (0: a folder source)
  doa2u_importer::Need need_ = doa2u_importer::Need::kUse;
  std::optional<std::string> download_note_;
  Progress progress_;
  std::vector<EtaSample> convert_samples_;
  std::optional<Result> result_;
  std::string refusal_;
  std::shared_ptr<Run> run_;
  bool cancel_sent_ = false, shut_down_ = false;
  std::shared_ptr<Token> token_;
};

// ---- Pure parts -----------------------------------------------------------------------------------------------------
struct ChildLines {
  bool result_seen = false;
  std::string result_word, report;
  bool refused = false;
  std::string refused_code, refused_text;
  std::string last_plain;
  Progress progress;
  void Add(std::string_view line);
};

Result JudgeChild(const ChildLines& lines, int exit_code, bool cancel_requested);
Outcome OutcomeForRefusal(std::string_view code);
std::vector<std::string> ResultLinesFor(const Result& r, const std::filesystem::path& user_data);
std::string ProgressText(const Progress& p);
double ProgressFraction(const Progress& p);
std::string_view OutcomeName(Outcome outcome);

JobRequest BuildRequest(const std::filesystem::path& exe_folder, const std::filesystem::path& user_data,
                        const std::filesystem::path& game_root, const std::filesystem::path& doa3_folder,
                        const std::filesystem::path& log);
std::filesystem::path DiscFolder(const std::filesystem::path& user_data);
// <exe>/doa2u/importer/doa3_importer/__main__.py
std::filesystem::path ImporterEntry(const std::filesystem::path& exe_folder);
// Calls doa2u_importer::Decide and, when it returns kUse, also verifies ImporterEntry(exe_folder): if missing and
// pin.has_value() -> kDownload; if missing and !pin.has_value() -> kMissing.
doa2u_importer::Need DecideDoa3(const std::filesystem::path& exe_folder, const std::optional<doa2u_importer::Pin>& pin);

std::filesystem::path InstalledVersionFile(const std::filesystem::path& user_data);
std::filesystem::path BundledVersionFile(const std::filesystem::path& exe_folder);
// doa2u_import::ReimportNote's rule over DOA3's two version files. Model fixes raise only DOA3's conversion_version.
std::string ReimportNote(const std::filesystem::path& user_data, const std::filesystem::path& exe_folder,
                         std::optional<int> pin_library_version = std::nullopt,
                         std::optional<int> pin_conversion_version = std::nullopt);
// doa2u_import::PinConversionVersion with DecideDoa3 and the pin's doa3_conversion_version.
std::optional<int> PinConversionVersion(const std::filesystem::path& exe_folder,
                                        const std::optional<doa2u_importer::Pin>& pin);

struct StartupDoa3 {
  bool offer;
};
StartupDoa3 DecideStartup(bool lobby, bool pending, bool first_run_shown);
bool StartAllowed(bool lobby);

}  // namespace doa4::doa3_import
