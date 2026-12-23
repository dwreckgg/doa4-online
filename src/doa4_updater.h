// src/doa4_updater.h - Check for Updates in the Online tab (netplay plan 1b, Task 4; spec 6 "In game").
// Ported from DOA2U (doa2u-release netplay-release 6c35c7b, doa2u/src/ui/doa2u_ui.cpp 282-454: HttpGet over WinHTTP,
// CheckForUpdates, DrawUpdateButton), with plan 1b's ruling B1: the release's files are fetched one by one (no zip),
// each is checked against the release's SHA256SUMS.txt before anything is renamed, all three game files are swapped,
// and a failed step puts back everything done so far. A running exe and its loaded DLLs cannot be overwritten on
// Windows, but renamed, and replaced by a rename once they have a second name (<name>.old, a hard link). The .old files
// are deleted when the new version has reached its title screen (TitleReached). An update that a kill or a power cut
// ended half way is finished or undone at the next start (CleanUpAtStart, from the app's OnConfigure).
// Online play and an update exclude each other (review fix round I-1): a check starts only offline; while it runs, and
// after it swapped files in this process (RestartPending), the lobby refuses Host and Join; and just before the swap the
// caller's may_swap predicate is asked again.
// No SDK and no ImGui here. The network and the folder come in through Env, so the whole check is host-tested on temp
// folders with a fake HTTP source (tests/host/updater_host_test.cpp); only GameEnv's WinHTTP source is not.
// A non-Windows build never downloads or installs a release (Env::may_install, kIsWindows; native Linux bring-in Task 7,
// tests/host/updater_refusal_host_test.cpp); it may still list releases (CheckOnly).
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace doa4::updater {

// The game files this v0.13.0 release ships (exe + 20 modular DLLs), and the checksum manifest published beside them.
// Manifest-driven updates (ReXGlue v0.13.0+): Choose() requires dead_or_alive_4.exe, rexapp.dll and SHA256SUMS.txt
// (mutually exclusive with v0.8.0 releases which ship rexruntime.dll instead of rexapp.dll). CheckAndUpdate() downloads
// SHA256SUMS.txt first and installs every validated .exe/.dll listed in it, so future SDK module additions or renames
// update cleanly without changing the updater.
inline constexpr const char* kFiles[] = {
    "dead_or_alive_4.exe",
    "SDL3.dll",
    "TracyClient.dll",         "rexapp.dll",
    "rexapu-sdl3.dll",         "rexapu.dll",
    "rexbase.dll",             "rexfilesystem.dll",
    "rexgpu-xenos-d3d12.dll",  "rexgpu-xenos-null.dll",
    "rexgpu-xenos-vulkan.dll", "rexgpu.dll",
    "rexhid-sdl3.dll",         "rexhid-xinput.dll",
    "rexhid.dll",              "rexkernel.dll",
    "rexppc.dll",              "rexui-sdl3.dll",
    "rexui.dll",               "rexxam.dll",
    "rexxbdm.dll",
};
inline constexpr int kFileCount = 21;
inline constexpr const char* kRequiredAssets[] = {"dead_or_alive_4.exe", "rexapp.dll", "SHA256SUMS.txt"};
inline constexpr size_t kMaxManifestFiles = 128;
inline constexpr const char* kSumsName = "SHA256SUMS.txt";
inline constexpr const char* kWindowsSumsName = "SHA256SUMS-windows.txt";
inline constexpr const char* kLinuxSumsName = "SHA256SUMS-linux.txt";
// The folder beside the exe the downloads go to (removed after every check, and at start).
inline constexpr const char* kStagingName = "update_new";
// Shown beside the disabled button, and the answer to an np_ctl.on "update" request in online play.
inline constexpr const char* kOnlineText = "Disconnect from online play first.";
// Why Host and Join are refused (the lobby's event line) and disabled (the Online tab).
inline constexpr const char* kBusyText = "An update is downloading.";
inline constexpr const char* kRestartText = "Restart the game to finish the update.";
// Download caps (review M-3): a game file, SHA256SUMS.txt, the release list.
inline constexpr uint64_t kMaxFileBytes = uint64_t(256) << 20;
inline constexpr uint64_t kMaxSumsBytes = uint64_t(1) << 20;
inline constexpr uint64_t kMaxListBytes = uint64_t(16) << 20;

// What the release list said (Task 15: the start-up notice's memory follows it). kNewer: the channel's highest release
// is newer than the running tag (every release, for a self-built game); kUpToDate: it is not; kFailed: no answer, an
// error, no release of the channel, or nothing asked (a swap already done in this process, the game closing, or a
// CheckAndUpdate on a build that may not install: refused first, message kNoInstallText, found left at kFailed).
enum class Found { kFailed, kUpToDate, kNewer };

struct Result {
  bool ok = false;  // the files were swapped
  std::string tag;  // the release it looked at ("" when none was picked)
  std::string message;
  Found found = Found::kFailed;
};

// What a check gets from whoever asked for it.
struct Request {
  std::function<void(const std::string&)> log;  // "[doa4][UPDATE] <text>" lines, from the check's own thread; may be empty
  std::function<bool()> may_swap;               // asked just before the swap: still offline and no session (empty = yes)
  bool confirm = false;                         // the second press that installs a release over a self-built game
  std::function<void(const Result&)> done;      // Start: the result, on the check's thread, after its last log line
};

// True in a Windows build. Both Windows and Linux support in-game Check for Updates and self-updating;
// Env::may_install can still be set to false to disable installation (e.g., host tests).
#if defined(_WIN32)
inline constexpr bool kIsWindows = true;
#else
inline constexpr bool kIsWindows = false;
#endif
enum class Platform { kWindows, kLinux };
namespace rules {
constexpr bool MayInstall(bool is_windows) { return is_windows; }
}  // namespace rules
// The whole answer of a check on a build that may not install.
inline constexpr const char* kNoInstallText = "This build cannot update itself. Build the new version from source.";

// Where a check reads from and writes to: the game's own (GameEnv), or the host test's fakes and temp folder.
using Sink = std::function<bool(const char* data, size_t n)>;  // false = stop the transfer
struct Env {
  // GET `url` over HTTPS: the body goes to `sink`; false with *error set when it failed. `api`: the GitHub API request.
  std::function<bool(const std::string& url, bool api, const Sink& sink, std::string* error)> get;
  // Windows archive updates: extracts SHA256SUMS.txt and .exe/.dll files from a verified .zip archive into `dest_dir`;
  // false with *error set on failure.
  std::function<bool(const std::filesystem::path& archive, const std::filesystem::path& dest_dir, std::string* error)>
      extract_zip;
  // Linux only: extracts a verified .tar.gz release archive into `dest_dir`; false with *error set on failure.
  std::function<bool(const std::filesystem::path& archive, const std::filesystem::path& dest_dir, std::string* error)>
      extract_tar;
  std::filesystem::path dir;           // the game's folder (absolute)
  std::string repo, channel, current;  // DOA4_RELEASE_REPO, DOA4_RELEASE_CHANNEL, DOA4_RELEASE_TAG
  uint64_t max_file_bytes = kMaxFileBytes;
  Platform platform = kIsWindows ? Platform::kWindows : Platform::kLinux;
  bool may_install = true;  // false: CheckAndUpdate refuses before anything is asked or written
  // true: started by RecompLauncher (RECOMPLAUNCHER=1, doa4_launcher.h), which updates the game itself. CheckAndUpdate
  // and CheckOnly then refuse first of all (before may_install, the latches and any Env call): launcher::kUpdatesText.
  bool launcher = false;
};
// WinHTTP (system proxy; redirects followed only from HTTPS to HTTPS; the asked-for and the final host must pass
// HostAllowed; only a 200 answer; Content-Length, when sent, must equal the bytes received), ExeDir(), the build's
// DOA4_RELEASE_* values.
Env GameEnv();

// Blocks for the whole download (call it from Start's thread). GET https://api.github.com/repos/<repo>/releases?
// per_page=30; Choose. A self-built game (Choose's replaces_dev) is only told "Release <tag> replaces your self-built
// game. Press again to install." until a request with `confirm` finds that same tag offered by an earlier check; its
// files are then kept as <name>.dev, never .old. Downloads the three files and SHA256SUMS.txt into <dir>/update_new/
// (each game file at most max_file_bytes); deletes stale .old files; asks may_swap (a no leaves everything as it was);
// VerifyAndSwap; removes update_new in every case. After one successful swap, later checks in the same process download
// nothing and say so (RestartPending). After Shutdown, nothing more is downloaded or swapped.
// First of all: when env.launcher (started by RecompLauncher) it asks nothing, writes nothing and answers
// launcher::kUpdatesText; next, when !env.may_install (a non-Windows build), the same with kNoInstallText.
Result CheckAndUpdate(const Request& request, const Env& env);

// Task 15, the start-up notice: only the release list and Choose (blocks; call it from StartCheckOnly's thread). It never
// downloads, never creates update_new and never swaps: the only Env call is the one GET of the list, and nothing here
// reaches Download or VerifyAndSwap. ok stays false; found and tag say what the list holds; message: "Release <tag> is
// available", Choose's "Already on the latest ..." / "No ... release found yet", or "Could not reach GitHub (...)".
// Independent of Start: no Busy, no Message, no offer to a self-built game. After Shutdown: kFailed, nothing asked.
// env.launcher (started by RecompLauncher): kFailed, nothing asked, message launcher::kUpdatesText.
Result CheckOnly(const Env& env);
// CheckOnly on its own (detached) thread; `done` gets the result there (an exception in the check: kFailed). Returns false
// when the thread could not start or after Shutdown (done is then never called).
bool StartCheckOnly(Env env, std::function<void(const Result&)> done);

// The decision once the releases JSON arrived (pure). `json`: GitHub's release list; `channel`: DOA4_RELEASE_CHANNEL;
// `current`: DOA4_RELEASE_TAG. update = true when the highest release with kFiles + SHA256SUMS.txt
// (np::rules::PickRelease) is newer than `current` (CompareVersions > 0), or `current` is a self-built game
// (np::rules::IsDevBuild): any release.
// update = false: `message` says why ("No <channel> release found yet", "Already on the latest <channel> release
// (<current>)"). `urls` holds the four names -> their download URLs.
struct Choice {
  bool update = false;
  bool replaces_dev = false;  // `current` is a self-built game
  std::string tag;
  std::map<std::string, std::string> urls;
  std::string message;
};
Choice Choose(std::string_view json, std::string_view channel, std::string_view current,
              Platform platform = kIsWindows ? Platform::kWindows : Platform::kLinux);
// The message after a successful swap: "Updated to <tag>. Restart the game to use it.", with
// " (your self-built files are kept as .dev)" after the tag when `replaces_dev`.
std::string UpdatedText(std::string_view tag, bool replaces_dev);
// The first press over a self-built game: "Release <tag> replaces your self-built game. Press again to install."
std::string OfferText(std::string_view tag);

// Pure file steps (host-tested). First every kFiles[i] is checked: SHA256SUMS.txt (`sha256sums`) must name it exactly
// once and <staging>/<f> must exist with that SHA-256; anything else refuses before any rename. Then for each file in
// the list: step 2i keeps <dir>/<f> as <dir>/<f><backup> (nothing to keep when <dir>/<f> does not exist), step 2i+1 puts
// <staging>/<f> in its place. All files are kept before the first one is replaced, and the exe is replaced last; a kept
// file is a second name of the installed one (a hard link), so that every replacement is one rename and no file is ever
// missing. A drive without hard links gets two renames, the old file away and the new one in. A file whose bytes are the
// same in both is left alone. An existing <f><backup> fails step 2i with "an old copy of <f> is still in use: close other
// copies of the game and try again" (backup ".old"; review M-5) or a "move it out of the game's folder" text (".dev").
// Any failed step puts everything back, in reverse order. `fail_at` (tests only) makes step n fail without trying it.
// Before the first step the new files are flushed to the disk and <dir>/update_swap.txt names every file's old and new
// checksum; it is removed after the last. CleanUpAtStart repairs from it when a cut comes in between.
// Returns "" when all steps were done, else why it failed (naming the file). `backup` is ".old" or ".dev".
std::string VerifyAndSwap(const std::filesystem::path& dir, const std::filesystem::path& staging,
                          std::string_view sha256sums, int fail_at = -1, std::string_view backup = ".old",
                          Platform platform = Platform::kWindows);

// Deletes <dir>/<f>.old for every kFiles[i] whose <dir>/<f> exists (an .old whose file is missing may be the only copy
// left by an interrupted swap: kept). Never touches <f>.dev or anything else; a file that cannot be deleted (still in
// use) is left for the next start.
void DeleteOldFiles(const std::filesystem::path& dir);

// At start (OnConfigure, after the previous instance has exited, before anything else of the game runs). Nothing happens
// for an empty or relative `dir`, when !may_install, and while another copy of the game in the same folder is updating.
// - An update that a kill or a power cut ended in the middle of its renames is finished when every new file is there and
//   has its checksum, else undone from the kept old files. This also reads what a swap by 0.4.46 or older left (it wrote
//   no note, and put the exe in place first). A cut in here is dealt with by the next start in the same way.
// - Files that no cut explains are the player's: when one of them is neither the old nor the new one (another release was
//   unpacked over the folder), all of them stay as they are, and the cut-off update is forgotten. The same when nothing
//   old is left in place and a new file is missing: the new version was complete and lost it later, and the old exe must
//   not come back over a newer one. (After an updater up to 0.4.46, which did not flush, a file with other bytes may be
//   garbage from the power cut: that one is undone.)
// - A leftover <dir>/update_new is removed (review M-2), but not with `complete` false or `later`.
// - The .old files stay: TitleReached deletes them.
struct StartCleanUp {
  // The files were changed under this process, which may have loaded some of the old and some of the new ones: start the
  // game again before doing anything else. Only set when the folder now holds one complete set.
  bool relaunch = false;
  bool complete = true;  // false: neither set is complete; nothing was deleted, and the notes say so
  // Another program holds a file, so that nobody can say what it is: the update is as it was cut off, with its note and
  // its download, and the next start tries again.
  bool later = false;
  std::vector<std::string> notes;  // lines for the log
};
StartCleanUp CleanUpAtStart(const std::filesystem::path& dir, bool may_install = true,
                            Platform platform = kIsWindows ? Platform::kWindows : Platform::kLinux);
// The title screen is up: this version works, so the .old files of the update that brought it are no longer needed
// (DeleteOldFiles). Until then a bad release can be undone by hand: rename each <file>.old back to <file>. Does nothing
// when CleanUpAtStart found no .old file, or when this process itself swapped an update in (its .old files wait for the
// new version's own title).
void TitleReached(const std::filesystem::path& dir);
// The same for the game's own folder, on a thread of its own (deleting takes a moment). False when there is nothing to do.
bool StartTitleReached();

// SHA256SUMS.txt lines: "<64 hex digits>  <name>" (sha256sum's text mode) or "<64 hex> *<name>" (binary mode); CRLF or
// LF; a UTF-8 BOM is skipped; other lines are ignored. `hex`: name -> lower-case hex (the last line for a name);
// `count`: how many lines named it (VerifyAndSwap refuses a required name whose count is not 1).
struct Sums {
  std::map<std::string, std::string> hex;
  std::map<std::string, int> count;
  std::vector<std::string> order;  // unique names in order of first appearance
};
Sums ParseSums(std::string_view text);
// Plain basename (no path separators, no "..", no leading ".", printable ASCII) ending in .exe or .dll.
bool ValidUpdateFileName(std::string_view name);
// Extracts SHA256SUMS.txt and top-level .exe/.dll entries from a verified Windows release zip into `dest_dir`.
bool ExtractWindowsZip(const std::filesystem::path& archive, const std::filesystem::path& dest_dir, std::string* error);
// Plain basename for Linux release binaries/runtime libraries (dead_or_alive_4, librex*.so*, libSDL3.so*, etc.).
bool ValidLinuxUpdateFileName(std::string_view name);
// Pure URL & HTTP response-head helpers used by LinuxHttpGet (host-tested on all platforms).
// Extracts the host from an https:// URL (stripping optional valid :port); returns "" for non-https, userinfo, or bad syntax.
std::string ParseHttpsHost(std::string_view url);
struct HttpHead {
  int status = 0;
  bool proxy_connect = false;
  std::string location;
  bool has_content_length = false;
  uint64_t content_length = 0;
};
// Parses one HTTP response header block (without the trailing blank-line separator).
bool ParseHttpResponseHead(std::string_view head, HttpHead* out);
// Builds the argv vector passed to `curl` by LinuxHttpGet (host-tested on all platforms).
std::vector<std::string> BuildLinuxCurlArgs(const std::string& url, bool api, int hop);
// SHA-256 of a file (BCrypt), lower-case hex; "" with *error set when it cannot be read.
std::string Sha256File(const std::filesystem::path& file, std::string* error);
// Review M-3: the hosts a request may go to or end at (ASCII case ignored): github.com, api.github.com, or a download
// host <name>.githubusercontent.com. Nothing else (no other subdomain, no trailing dot, no lookalike).
bool HostAllowed(std::string_view host);

// The folder of the running exe.
std::filesystem::path ExeDir();

// One check at a time, shared by the Online tab's button and the np_ctl.on "update" request (any thread).
using CheckFn = std::function<Result(const Request&)>;
// Runs `check` (empty: CheckAndUpdate(request, GameEnv())) on its own thread and returns true; false when one is
// already running, or after Shutdown (nothing changes). Nothing is logged on the calling thread. An exception out of
// `check` ends the check with the message "The update check stopped unexpectedly".
bool Start(Request request, CheckFn check = {});
// A request its caller refused (online play): the message becomes `why`, unless a check is running.
void Refuse(std::string_view why);
bool Busy();
bool RestartPending();  // this process swapped a release in: it must restart before playing online
bool OfferPending();    // a self-built game was offered a release: the next press confirms it
// "" before the first Start or Refuse; "Checking for updates...", "Downloading <tag>...", then the Result's message.
std::string Message();
// Review M-1, first thing at shutdown: no further download or swap starts; waits at most `max_wait_ms` for a swap in
// progress to finish. A running download stops at its next chunk.
void Shutdown(uint32_t max_wait_ms);
// Shutdown has begun (ruling R107): a check still running then skips its result log line and its done / StartCheckOnly
// callback, so nothing reaches the app while the process ends.
bool Cancelling();

// Tests only: forgets the swap, the offer, the cancel flag, the message and what CleanUpAtStart found (Busy must be false).
void ResetForTest();
// Tests only: as on a drive without hard links (exFAT).
void SetNoHardLinksForTest(bool on);
// Tests only: how long CleanUpAtStart waits, in all, for files that it cannot read (3000 ms).
void SetReadPatienceForTest(uint32_t ms);

}  // namespace doa4::updater
