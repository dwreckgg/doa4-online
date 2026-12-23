// The DOA2U one-pick import's swap at start (one-pick spec 4.5, plan Task 4). The importer's --from-game mode stops at
// N + M (it never renames C, which the running game holds open); the game's next start puts N in place here, in the
// lobby process, outside a session, before InstallLobbyCostumes opens C. Same meaning as importer.py's swap (step 10)
// and its leftover rule for M; this module shares no code with the Python, so the host test pins each row.
//
// The DOA3 import's swap (doa4_doa3_import_swap.h) is this code with "doa3" for "doa2u" in every name.
//
// Names (importer.py's docstring, step 3 and step 10), under <ud> = user_data:
//   N = <ud>/costumes_work/doa2u.new        the finished library, not yet in place
//   M = <ud>/costumes_work/doa2u.ready      the marker: SHA-1 hex of N/manifest.txt + LF
//   F = <ud>/costumes_work/doa2u.finished   an earlier import's finished library, not yet in place, set aside by the
//                                           game (SetFinishedAside) before it starts another import, whose leftover
//                                           rule would move N to costumes_old
//   FM = <ud>/costumes_work/doa2u.finished.ready   F's marker, as M is N's
//   C = <ud>/costumes/doa2u                 the library the game loads
//   the archive = <ud>/costumes_old/doa2u-<stamp>[-n], <stamp> local time YYYYMMDD-HHMMSS, -1, -2, ... on a clash
//
// | State                                   | Action                                                                  |
// | N with M matching, its files whole      | costumes/ and costumes_old/ made when absent; C, if any, to the archive; |
// |                                         | N renamed to C; M removed                                               |
// | N with M matching, a file damaged       | N to costumes_old/doa2u.new-<stamp>[-n], then M removed; a text for the |
// |                                         | player, this once (again at the next start when N cannot be moved)      |
// |  and there is no C and no F, or a       | put in place all the same, with a text: the game leaves out only the    |
// |  damaged one                            | outfits whose files are bad (library::Load). An F as well               |
// | N with M matching, a file that is there | nothing moved, no F put in place; a text for the player; the next start |
// |  and cannot be read now, C              | looks again: C is the better one until then                             |
// | the same without C                      | a whole F is put in place and N stays for the next start, with a text;  |
// |                                         | without one N is put in place all the same, with a text                 |
// | N put in place, and there is an F       | first F to costumes_old/doa2u.new-<stamp>[-n], then FM removed: N is    |
// |                                         | newer (an F that cannot be moved only loses FM)                         |
// | no N to put in place (none, unfinished  | F, when FM matches it and its files are whole, is put in place as N     |
// |  or damaged), F                         | would be; a damaged F, or one that cannot be read now, as such an N.    |
// |                                         | Without C, an FM that cannot be read now counts as matching             |
// | M without N; FM without F               | the marker removed                                                      |
// | N without a matching M                  | left alone (logged): the next import's leftover rule handles it         |
// | anything else                           | nothing                                                                 |
// "M matching" is importer.py's rule, byte for byte: M's first 200 bytes, up to the first LF, equal the lowercase hex
// SHA-1 of N/manifest.txt (no LF at all counts as the whole 200 bytes); a missing manifest.txt never matches.
// "Files whole" is LibraryProblem: M proves only the manifest, and a power cut soon after an import can leave the other
// files short or filled with zeros. "Damaged" is a file that is missing or has the wrong size or content, never one that
// cannot be read now. It reads the whole new library once, at the start after an import: about 1.2 s for
// 671 MB in the file cache on a busy PC (measured 2026-12-23), more from a slow disk.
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

// Whose costumes: the folder names' first part, and the name in the texts.
struct SwapGame {
  const char* id;
  const char* title;
};
inline constexpr SwapGame kSwapGame = {"doa2u", "DOA2U"};

struct SwapSeams {
  RenameFn rename;                     // empty: RenameNoReplace
  std::function<std::string()> stamp;  // empty: LocalStamp
};

// "" on success or when there is nothing to do, else a text for the player (UTF-8, the Extras note): what went wrong, or
// that the library put in place is damaged. log gets one line per
// action or decision (may be empty).
std::string CompleteSwapAtStart(const std::filesystem::path& user_data, std::function<void(const std::string&)> log);
std::string CompleteSwapAtStart(const std::filesystem::path& user_data, std::function<void(const std::string&)> log,
                                const SwapSeams& seams);
std::string CompleteSwapAtStartFor(const SwapGame& game, const std::filesystem::path& user_data,
                                   std::function<void(const std::string&)> log, const SwapSeams& seams);

// Called by the import flow just before it starts the importer: a finished library that waits for the next start (N with
// M matching) becomes F and FM, so an import that is then cancelled or fails does not cost it. FM is written before N is
// renamed and M is removed last, so a crash between any two steps leaves a state the table above puts in place. An F
// already there is older and goes to costumes_old/doa2u.new-<stamp>[-n], unless N is not whole and F is not damaged: then
// N is not set aside. "" when done or when there is nothing to set aside, else why not (N, M, F and FM are then as they
// were: an F that was moved before N could not be renamed is moved back).
std::string SetFinishedAside(const SwapGame& game, const std::filesystem::path& user_data,
                             std::function<void(const std::string&)> log, const SwapSeams& seams = {});

// What a library offers in the costume menu.
struct LibrarySize {
  bool Less(const LibrarySize& other) const {
    return other.unread || costumes < other.costumes || looks < other.looks;
  }
  int costumes = 0;  // the `outfit` lines of its manifest.txt (format 2) or its `costume` lines (format 1)
  int looks = 0;     // an outfit's underwear choices times its hairstyle rows (doa4_library.h), 1 for a `costume` line
  bool unread = false;  // CountInstalled: its manifest.txt cannot be read now, so nothing is known to be better
};

// CountCostumes of the library the game has at its next start when no newer import is finished by then: F when FM
// matches it and it is not damaged, else C. nullopt when C is damaged (logged): it is no reason to refuse an import that
// would repair it. A file that cannot be read now (kUnread) is not damage. Reads the library (LibraryProblem), so this
// can take a second or two.
std::optional<LibrarySize> CountInstalled(const SwapGame& game, const std::filesystem::path& user_data,
                                          std::function<void(const std::string&)> log = nullptr);

enum class LibraryState {
  kWhole,
  kDamaged,  // a file is not there, or its size or content is wrong
  kUnread    // a file is there and cannot be opened or read now (a virus scanner or another program holds it)
};
// A library folder against its own manifest.txt: every file a `file <name> <size> <sha1>` line names is there at that
// size (all sizes first), then has that SHA-1. "" when they do, else the first file that does not and why. Lines it does
// not understand are not checked, so a manifest without `file` lines (format 1) passes. *checked, when given: the
// number of files checked. *state, when given: what kind of problem it is.
std::string LibraryProblem(const std::filesystem::path& folder, int* checked = nullptr, LibraryState* state = nullptr);

// importer.py's M check (leftovers, step 3): see above.
bool MarkerMatches(const std::filesystem::path& marker, const std::filesystem::path& new_folder);

// How much a library folder's manifest.txt lists. nullopt when it has no manifest.txt that can be read.
std::optional<LibrarySize> CountCostumes(const std::filesystem::path& folder);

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
