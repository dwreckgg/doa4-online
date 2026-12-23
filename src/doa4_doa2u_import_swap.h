// The DOA2U one-pick import's swap at start (one-pick spec 4.5, plan Task 4). The importer's --from-game mode stops at
// N + M (it never renames C, which the running game holds open); the game's next start puts N in place here, in the
// lobby process, outside a session, before InstallLobbyCostumes opens C. Same meaning as importer.py's swap (step 10)
// and its leftover rule for M; this module shares no code with the Python, so the host test pins each row.
//
// Names (importer.py's docstring, step 3 and step 10), under <ud> = user_data:
//   N = <ud>/costumes_work/doa2u.new        the finished library, not yet in place
//   M = <ud>/costumes_work/doa2u.ready      the marker: SHA-1 hex of N/manifest.txt + LF
//   C = <ud>/costumes/doa2u                 the library the game loads
//   the archive = <ud>/costumes_old/doa2u-<stamp>[-n], <stamp> local time YYYYMMDD-HHMMSS, -1, -2, ... on a clash
//
// | State                                   | Action                                                                  |
// | N with M matching                       | costumes/ and costumes_old/ made when absent; C, if any, to the archive; |
// |                                         | N renamed to C; M removed                                               |
// | M without N                             | M removed                                                               |
// | N without a matching M                  | left alone (logged): the next import's leftover rule handles it         |
// | anything else                           | nothing                                                                 |
// "M matching" is importer.py's rule, byte for byte: M's first 200 bytes, up to the first LF, equal the lowercase hex
// SHA-1 of N/manifest.txt (no LF at all counts as the whole 200 bytes); a missing manifest.txt never matches.
// A non-folder N or C, or a folder M, moves nothing and returns a text naming the path. A failed rename keeps the state
// as it was: when N cannot be renamed to C after C went to the archive, the archive is moved back to C, and when that
// fails too the text says where C now is. Nothing else is touched: not doa2u.ready.tmp* files, not costumes_old's
// contents, nothing outside the four names. Renames never replace an existing path.

#pragma once

#include <ctime>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace doa4::doa2u_import {

// A rename that never replaces: false and *why (an OS error text) when `to` exists or the move fails.
using RenameFn = std::function<bool(const std::filesystem::path& from, const std::filesystem::path& to, std::string* why)>;

struct SwapSeams {
  RenameFn rename;                     // empty: RenameNoReplace
  std::function<std::string()> stamp;  // empty: LocalStamp
};

// "" on success or when there is nothing to do, else a problem text (UTF-8) for the Extras note. log gets one line per
// action or decision (may be empty).
std::string CompleteSwapAtStart(const std::filesystem::path& user_data, std::function<void(const std::string&)> log);
std::string CompleteSwapAtStart(const std::filesystem::path& user_data, std::function<void(const std::string&)> log,
                                const SwapSeams& seams);

// importer.py's M check (leftovers, step 3): see above.
bool MarkerMatches(const std::filesystem::path& marker, const std::filesystem::path& new_folder);

// How many costumes a library folder lists: the `outfit` lines of its manifest.txt (format 2) or its `costume` lines
// (format 1; doa4_library.h). nullopt when it has no manifest.txt that can be read.
std::optional<int> CountCostumes(const std::filesystem::path& folder);

// importer.py's free_name(folder, base): <folder>/<base>, or the first of <base>-1, <base>-2, ... that does not exist.
std::filesystem::path FreeName(const std::filesystem::path& folder, const std::string& base);

// "%Y%m%d-%H%M%S" of `t`, and of the local time now.
std::string FormatStamp(const std::tm& t);
std::string LocalStamp();

// The retry matches X2's RenameRetrying (doa4_suitconv_job.cpp): a move refused as blocked (Windows ERROR_ACCESS_DENIED
// or ERROR_SHARING_VIOLATION: a scanner or indexer holding a file for a moment) is tried again, 10 tries in all, the wait
// after try k being k * 22 ms (990 ms in all). Any other error, the last blocked one, and every POSIX error fail at once.
inline constexpr int kRenameTries = 10;
inline constexpr int kRenameBackoffMs = 22;
bool RenameNoReplace(const std::filesystem::path& from, const std::filesystem::path& to, std::string* why);

// One move that never replaces: true, or false with *os_error (GetLastError on Windows, errno elsewhere).
using RawMoveFn = std::function<bool(const std::filesystem::path& from, const std::filesystem::path& to, int* os_error)>;
bool RawMove(const std::filesystem::path& from, const std::filesystem::path& to, int* os_error);
// RenameNoReplace with the single move given (the retry's test seam); RenameNoReplace is this with RawMove.
bool RenameNoReplaceWith(const RawMoveFn& raw, const std::filesystem::path& from, const std::filesystem::path& to,
                         std::string* why);

}  // namespace doa4::doa2u_import
