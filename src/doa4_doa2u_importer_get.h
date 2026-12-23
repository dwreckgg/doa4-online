// The DOA2U importer downloaded on demand (spec 2026-11-30, section 4): what the release exe expects (the pin), the
// checks every zip entry passes before it is written, the marker the unpacked folder carries, the one way the step
// deletes a folder, and the step itself (GetImporter: download, check, unpack through an injected function, swap).
// No miniz and no WinHTTP here: the unpack itself is doa4_doa2u_importer_unpack.cpp, and the GET, the SHA-256 and the
// unpack come in through GetDeps (the game's are in doa4_doa2u_importer_game.cpp; the host test's are fakes).

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "doa4_updater.h"  // updater::Sink only (the unit does not link doa4_updater.cpp)

namespace doa4::doa2u_importer {

inline constexpr const char* kFolder = "doa2u";
inline constexpr const char* kOldFolder = "doa2u.old";
inline constexpr const char* kNewFolder = "doa2u_new";
inline constexpr const char* kDownloadFolder = "doa2u_download";
inline constexpr const char* kMarkerName = "importer.json";  // <exe>/doa2u/importer.json
// The importer's Python, relative to <exe>/doa2u (the flow's PythonExe is <exe>/doa2u/<this>).
#if defined(_WIN32)
inline constexpr const char* kPythonRel = "engine/_internal/python/python.exe";
#else
inline constexpr const char* kPythonRel = "engine/_internal/python/bin/python3";
#endif

struct Pin {
  std::string name;             // "DOA2U-importer-<content_id[0..12)>.zip"
  std::string sha256;           // 64 lower-case hex, of the zip file
  uint64_t zip_bytes = 0;
  uint64_t unpacked_bytes = 0;  // sum over every zip entry, the marker included (P6)
  uint32_t files = 0;           // every zip entry, the marker included (P6)
  std::string content_id;       // 64 lower-case hex
  int library_version = 0;
  // The conversion_version of the two importers in the tree this exe was built from (tools/doa2u_importer and
  // tools/doa3_importer, data/version.json; CMakeLists.txt reads them, the pin file has no line for them). 0: not known.
  int conversion_version = 0;
  int doa3_conversion_version = 0;
};

// "" when the entry may be written, else why (player-facing, short: "a link", "outside doa2u/", ...).
// seen_folded: the ASCII-lower-cased names seen so far (duplicates refused; the call inserts this one).
// Refused: not starting `doa2u/`; nothing after it; a backslash; a colon; a byte < 0x20; a leading `/`; an empty, `.`
// or `..` component; a component ending in `.` or space; a reserved device name component (CON, PRN, AUX, NUL,
// COM0-9, LPT0-9 and COM/LPT with a superscript 1, 2 or 3; any case; with or without an extension; trailing spaces
// before the extension ignored, as Windows does); a trailing `/` or is_directory; !supported or encrypted; a Unix
// symlink ((external_attr >> 16) & 0xF000 == 0xA000) or a reparse point (external_attr & 0x400); a folded duplicate.
// A null seen_folded skips the duplicate check.
std::string EntryProblem(std::string_view name, uint32_t external_attr, bool is_directory, bool supported,
                         bool encrypted, std::set<std::string>* seen_folded);

// Why a download or unpack failed, as the flow's player text needs it (text fix T1/T2: one advice sentence per cause).
// Set where the failure is made (GetImporter, UnpackImporter); the flow never reads it from the detail text. kNone:
// not set (the flow prints kUnexpected's advice for a download failure, the plain line for an unpack failure).
//   kNetwork     the GET failed (any error but HTTP 404), or the download was damaged (too long, size, SHA-256)
//   kNoFileYet   HTTP 404: the release has no importer file yet
//   kNotWritten  the .part could not be created or written
//   kOtherCopy   another copy holds the folder lock (a lock that could not be created is kUnexpected)
//   kUnexpected  anything else (an exception, a relative game folder, a GET error with no text, ...)
//   kPathTooLong the unpack (kUnpackFailed) could not write a file because the game folder's path is too long
enum class FailCause { kNone, kNetwork, kNoFileYet, kNotWritten, kOtherCopy, kUnexpected, kPathTooLong };

// What UnpackImporter (doa4_doa2u_importer_unpack.h) answers; declared here so the download step can take an unpack
// function without including miniz (R-PF2).
struct UnpackResult {
  enum class Outcome { kOk, kRefused, kCancelled } outcome = Outcome::kRefused;
  std::string detail;  // kRefused: "<entry name>: <why>" or "<why>" (the player text's parenthesis); "" otherwise
  std::string log;     // the system error, for the log only
  FailCause cause = FailCause::kNone;  // kRefused: kPathTooLong when the path's length is the cause, else kNone
};

struct Marker {
  std::string content_id;
  std::optional<int> library_version;
};
// <doa2u_folder>/importer.json. At most the first 4096 bytes; content_id must be 64 lower-case hex after "content_id"
// and a colon (spaces allowed), quoted; library_version as ReadLibraryVersion reads it. nullopt when absent,
// unreadable or no match.
std::optional<Marker> ReadMarker(const std::filesystem::path& doa2u_folder);

// Deletes `folder` bottom-up. A link is removed as a link, never entered: a symlink; on Windows any name-surrogate
// reparse point (IsReparseTagNameSurrogate: a symlink, a junction). Other reparse points (a cloud placeholder, for
// example) are entered like folders. A missing folder is true. False with *error at the first failure (what is left
// stays).
bool RemoveTreeNoLinks(const std::filesystem::path& folder, std::string* error);

// ---- The download step (Task 2) ------------------------------------------------------------------------------------

enum class Need { kUse, kDownload, kMissing };
// pin = the release pin (nullopt: self-built). With a pin: kUse iff ReadMarker(<exe>/doa2u)->content_id ==
// pin->content_id AND <exe>/doa2u/<kPythonRel> is a regular file; else kDownload. Without: kUse iff that python is a
// regular file; else kMissing.
Need Decide(const std::filesystem::path& exe_folder, const std::optional<Pin>& pin);
// "" unless Decide == kDownload; else "The first import downloads the DOA2U importer from GitHub (about <FormatMB
// zip_bytes>, about <FormatMB unpacked_bytes> on disk)." FormatMB = ceil(bytes / 2^20) + " MB" (flow.h's rule).
std::string DownloadNote(const std::filesystem::path& exe_folder, const std::optional<Pin>& pin);
// "https://github.com/<repo>/releases/download/<tag>/<pin.name>"
std::string DownloadUrl(std::string_view repo, std::string_view tag, const Pin& pin);
// True when both paths have the same non-empty root_name (ASCII case ignored), e.g. "C:" and "c:". Never true
// outside Windows (no root names there).
bool SameDrive(const std::filesystem::path& a, const std::filesystem::path& b);

// The player text of a failed swap (spec 4.4), and the log's note when the old importer could not be put back (D5).
inline constexpr const char* kInUseText = "the importer folder is in use";
inline constexpr const char* kPutBackNote = "the next start puts the old importer back";

// Spec 4.3 step 5, from <exe>/doa2u_new/doa2u. Steps: 0 remove a leftover doa2u.old (RemoveWorkFolder), refused
// (kInUseText, nothing touched) when doa2u is missing and doa2u.old present (a D5 state: it is the only importer);
// 1 rename doa2u -> doa2u.old (skipped when doa2u is absent); 2 rename doa2u_new/doa2u -> doa2u, on failure rename doa2u.old
// back (when step 1 ran). A failed rename in step 1, step 2 or the rename back is retried up to 10 times, 200 ms apart
// (D10), before it counts as failed. "" when done, else kInUseText; *log (may be null) gets the system error(s), and
// kPutBackNote when the rename back failed too (D5: doa2u is then missing and doa2u.old holds the old importer).
// fail_at (tests only): 0, 1 or 2 = that step fails without trying it (and without retries); 3 = step 2 fails AND the
// rename back fails, both untried (R-PF6). Clean-up of the three work folders is NOT part of SwapIn (GetImporter does
// it).
std::string SwapIn(const std::filesystem::path& exe_folder, std::string* log, int fail_at = -1);

// Spec 4.3 "Start-up clean-up". First of all it takes the folder lock (D4) with a zero wait; held by another copy:
// does nothing and returns {"another copy of the game holds the importer lock: nothing cleaned"}, or {"the importer
// lock could not be created (error <n>): nothing cleaned"} when CreateMutexW failed (FF-C4). Then: doa2u missing
// and doa2u.old present -> rename it back (retried as in SwapIn); then remove doa2u.old (only when doa2u exists),
// doa2u_new, doa2u_download. Returns one line per action or failure (P13); nothing to do -> empty. An empty or
// relative exe_folder touches nothing and returns one line saying so.
std::vector<std::string> CleanUpAtStart(const std::filesystem::path& exe_folder);

// The only way the step deletes: `name` must be kOldFolder, kNewFolder or kDownloadFolder (anything else, an empty
// exe_folder or a relative one: false, nothing touched, *error says why); then RemoveTreeNoLinks(exe_folder / name).
bool RemoveWorkFolder(const std::filesystem::path& exe_folder, std::string_view name, std::string* error);

// D4 (as amended by ruling T2-I1). Windows: a named mutex "Local\doa4-doa2u-importer-<16 lower hex of FNV-1a 64 over
// the exe folder's identity>", acquired with a zero wait (WAIT_ABANDONED counts as acquired). The identity is the UTF-8
// of the folder's final path (GetFinalPathNameByHandleW on a handle to it: 8.3 names, subst drives and junctions
// resolved), lower-cased over full Unicode, without a trailing separator; when the folder cannot be opened, the path
// as given, folded the same way. So every spelling the system resolves to one final path shares one lock; the
// open-failure fallback and SMB server-name aliases can still differ. Other platforms: always held.
// Create and destroy it on one thread (a mutex is owned by the thread that acquired it, and the same thread may
// acquire it again).
class FolderLock {
 public:
  explicit FolderLock(const std::filesystem::path& exe_folder);  // tries once, never waits
  ~FolderLock();                                                // releases when held
  FolderLock(const FolderLock&) = delete;
  FolderLock& operator=(const FolderLock&) = delete;
  bool held() const;
  // Windows: GetLastError() when CreateMutexW failed (held() is then false: a refusal whose cause is not another
  // holder, e.g. access denied by an elevated copy's mutex); 0 when the mutex was created or opened.
  unsigned long create_error() const;

 private:
  void* handle_ = nullptr;
  bool held_ = false;
  unsigned long create_error_ = 0;
};

struct GetProgress {
  enum class Step { kDownload, kUnpack } step = Step::kDownload;
  uint64_t done = 0, total = 0;
};
struct GetResult {
  enum class Outcome { kOk, kDownloadFailed, kUnpackFailed, kCancelled } outcome = Outcome::kDownloadFailed;
  std::string detail;  // the reason or entry for the player text (spec 4.4)
  std::string log;     // the system error(s), for the log
  FailCause cause = FailCause::kNone;  // kDownloadFailed: set at every failure (T1); kUnpackFailed: the unpack's cause
  bool downloaded = false;  // kOk: this call downloaded and swapped in; false when the importer was already in place
};
using HttpGetFn = std::function<bool(const std::string& url, bool api, const updater::Sink& sink, std::string* error)>;
// The file's SHA-256 as 64 lower-case hex; "" with *error when it cannot be read.
using Sha256Fn = std::function<std::string(const std::filesystem::path& file, std::string* error)>;
using UnpackFn = std::function<UnpackResult(const std::filesystem::path& zip, const std::filesystem::path& target,
                                            const Pin& pin, const std::function<bool()>& cancelled,
                                            const std::function<void(uint32_t, uint32_t)>& progress)>;
struct GetDeps {
  HttpGetFn get;
  Sha256Fn sha256;
  UnpackFn unpack;
  std::string repo, tag;
};
// Spec 4.3 steps 1-5, under FolderLock (not held: kDownloadFailed "another copy of the game is downloading the
// importer", kOtherCopy, nothing touched, the log says "the importer lock is held: nothing touched"; when CreateMutexW
// failed: kDownloadFailed "an unexpected error", kUnexpected, nothing touched, the log says "the importer lock could
// not be created (error <n>)", review M3). First a D5 state is repaired (doa2u missing, doa2u.old
// present: rename it back; failing that kUnpackFailed kInUseText, nothing deleted). Then, still under the lock,
// Decide(exe_folder, pin) == kUse (another copy put the pin's importer in place after this copy's Start decided) ->
// kOk at once with downloaded false: no request, nothing touched but an EMPTY <exe>/doa2u_download (removed; a
// non-empty one stays, its failed remove logged), the log says "the current importer is already in place: nothing
// downloaded" (final review Minor 2; text fixes N1, N4). Then: create
// <exe>/doa2u_download; GET DownloadUrl(repo, tag, pin) (api=false) into <exe>/doa2u_download/<pin.name>.part, the sink refusing a chunk that would take the total past
// pin.zip_bytes, and any chunk once cancelled(); size == zip_bytes and sha256 == pin.sha256; unpack into exactly
// <exe>/doa2u_new; SwapIn; then remove doa2u.old, doa2u_new, doa2u_download (failures go to log only). cancelled() is
// also read before the unpack and before the swap. progress: kDownload once per whole MiB passed and at the end
// (done == total == zip_bytes), kUnpack per entry.
// Outcomes (spec 4.4): GET false after cancelled() -> kCancelled; the sink refused for size -> kDownloadFailed "the
// download was damaged"; error "HTTP 404" -> "this release has no importer file yet" (P9); another GET error -> that
// error text; the .part could not be written -> "the download could not be written"; size or SHA differs (or the SHA
// cannot be read) -> "the download was damaged"; unpack kRefused -> kUnpackFailed with its detail; unpack kCancelled
// -> kCancelled; SwapIn failure -> kUnpackFailed kInUseText; an exception (or a relative exe folder) ->
// kDownloadFailed "an unexpected error" (P16). Every kDownloadFailed sets cause (text fix T1): the lock held
// kOtherCopy (not created: kUnexpected); 404 kNoFileYet; the .part not written kNotWritten; another GET error with a
// text, too long, size or SHA kNetwork; a GET error with no text, an exception or a relative exe folder kUnexpected. kUnpackFailed from the unpack
// carries the unpack's cause (kPathTooLong, T2); a kOk after the swap has downloaded true.
// Every non-kOk outcome reached under the lock removes doa2u_new and
// doa2u_download (the .part with it), except the D5-repair failure (nothing deleted), never doa2u.old, and leaves
// doa2u as it was (except D5's rename-back failure); all deletes go through RemoveWorkFolder. swap_fail_at is SwapIn's
// fail_at (tests only).
GetResult GetImporter(const std::filesystem::path& exe_folder, const Pin& pin, const GetDeps& deps,
                      const std::function<bool()>& cancelled, const std::function<void(const GetProgress&)>& progress,
                      int swap_fail_at = -1);

// ---- The game's side (Task 4): defined in doa4_doa2u_importer_game.cpp, game target only (no host test links it) -----

// The pin compiled in from doa2u_importer_pin.txt (the DOA4_DOA2U_PIN_* definitions CMake makes, P1); nullopt when
// DOA4_DOA2U_PIN_SHA256 is undefined (no pin file at configure time).
std::optional<Pin> BuiltInPin();
// P2: BuiltInPin() when !np::rules::IsDevBuild(DOA4_RELEASE_TAG) (a release exe), else nullopt (a self-built exe).
std::optional<Pin> GameReleasePin();
// The real deps: updater::GameEnv()'s get, repo and current (the tag); updater::Sha256File; UnpackImporter.
GetDeps GameDeps();

}  // namespace doa4::doa2u_importer
