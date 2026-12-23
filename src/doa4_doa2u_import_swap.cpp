// The DOA2U one-pick import's swap at start. See doa4_doa2u_import_swap.h.

#include "doa4_doa2u_import_swap.h"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <optional>
#include <sstream>
#include <string_view>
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
#endif

#include "doa4_gamefiles.h"  // gamefiles::Sha1 (Windows CNG; the SDK's TinySHA1 elsewhere)
#include "doa4_utf8.h"

namespace doa4::doa2u_import {

namespace fs = std::filesystem;

namespace {

#if defined(_WIN32)
bool IsBlocked(int code) { return code == ERROR_ACCESS_DENIED || code == ERROR_SHARING_VIOLATION; }
std::string OsErrorText(int code) { return std::system_category().message(code); }
#else
bool IsBlocked(int) { return false; }  // an open file never blocks a rename on POSIX
std::string OsErrorText(int code) { return std::generic_category().message(code); }
#endif

// importer.py's os.path.lexists: the path itself is there (a link counts, followed or not).
bool LExists(const fs::path& p) {
  std::error_code ec;
  return fs::exists(fs::symlink_status(p, ec));
}

// nullopt when the file cannot be opened or read, or ends before `size` bytes: Windows' streams report a refused read as
// the end of the file.
std::optional<std::string> Sha1HexOfFile(const fs::path& path, uint64_t size = 0) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::nullopt;
  gamefiles::Sha1 hash;
  std::vector<char> buf(1 << 20);
  uint64_t got = 0;
  while (in) {
    in.read(buf.data(), std::streamsize(buf.size()));
    if (in.gcount() > 0) hash.Update(buf.data(), size_t(in.gcount()));
    got += uint64_t(in.gcount());
  }
  if (in.bad() || got < size) return std::nullopt;
  return hash.HexDigest();
}

// Whether `path` is there as a file: kDamaged only when the system says that it is not, kUnread when it cannot tell.
LibraryState FileThere(const fs::path& path) {
  std::error_code ec;
  const fs::file_type type = fs::status(path, ec).type();
  if (type == fs::file_type::regular) return LibraryState::kWhole;
  if (type == fs::file_type::none || type == fs::file_type::unknown) return LibraryState::kUnread;
  return LibraryState::kDamaged;
}

struct FileLine {
  std::string name, sha1;
  uint64_t size = 0;
};

// A manifest's `file <name> <size> <sha1>` line, as doa4_library.cpp's FileLine takes it; nullopt for any other line.
std::optional<FileLine> ReadFileLine(const std::string& line) {
  static constexpr std::string_view kName = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-";
  std::istringstream words(line);  // splits at the CR of a CRLF line too
  std::string kind, size, more;
  FileLine out;
  if (!(words >> kind >> out.name >> size >> out.sha1) || kind != "file" || (words >> more)) return std::nullopt;
  if (out.name[0] == '.' || out.name.find_first_not_of(kName) != std::string::npos) return std::nullopt;
  const auto [end, ec] = std::from_chars(size.data(), size.data() + size.size(), out.size);
  if (ec != std::errc() || end != size.data() + size.size()) return std::nullopt;
  if (out.sha1.size() != 40 || out.sha1.find_first_not_of("0123456789abcdef") != std::string::npos) return std::nullopt;
  return out;
}

// The looks of an `outfit <char> <label> <underwear> <rows>` line, underwear 1 to 4 and the rows separated by commas
// (doa4_library.cpp's OutfitLine); 0 when it is not one, since the game then does not load it.
int LooksOf(const std::string& line) {
  std::istringstream words(line);
  std::string kind, character, label, underwear, rows;
  if (!(words >> kind >> character >> label >> underwear >> rows)) return 0;
  if (underwear.size() != 1 || underwear[0] < '1' || underwear[0] > '4') return 0;
  return (underwear[0] - '0') * int(1 + std::count(rows.begin(), rows.end(), ','));
}

// A library that waits (N or F) out of the way: to costumes_old/<id>.new-<stamp>[-n] (importer.py's name for a library
// it moves away), then its marker removed. False with *why when it could not be moved; the marker then stays, so the
// library is not lost. `reason` is for the log. *moved_to, when given: where it is now.
bool ArchiveAside(const fs::path& from, const fs::path& marker, const fs::path& old, const std::string& id,
                  const std::string& stamp, const RenameFn& rename, const char* reason,
                  const std::function<void(const std::string&)>& say, std::string* why,
                  fs::path* moved_to = nullptr) {
  if (LExists(from)) {
    std::error_code mk;
    fs::create_directories(old, mk);
    const fs::path dest = FreeName(old, id + ".new-" + stamp);
    const bool moved = rename(from, dest, why);
    say(Utf8(from) + (moved ? " moved to " + Utf8(dest) + " (" + reason + ")"
                            : " could not be moved to " + Utf8(dest) + " (" + *why + ")"));
    if (!moved) return false;
    if (moved_to) *moved_to = dest;
  }
  std::error_code rm;
  fs::remove(marker, rm);
  return true;
}
constexpr char kNewer[] = "a newer import takes its place";
constexpr char kDamaged[] = "it is damaged";

}  // namespace

bool MarkerMatches(const fs::path& marker, const fs::path& new_folder) {
  // importer.py, leftovers:
  //   with open(self.M, "rb") as f:
  //       first = f.read(200).split(b"\n")[0].decode("ascii", "replace")
  //   matches = os.path.isfile(manifest) and first == _sha1_file(manifest)
  // The hex digest is ASCII, so comparing the raw bytes gives the same answer as comparing after the ASCII decode
  // (a byte above 127 becomes U+FFFD there and never equals a hex digit).
  std::ifstream in(marker, std::ios::binary);
  if (!in) return false;
  std::string head(200, '\0');
  in.read(head.data(), std::streamsize(head.size()));
  head.resize(size_t(in.gcount()));
  const std::string first = head.substr(0, head.find('\n'));
  const fs::path manifest = new_folder / "manifest.txt";
  std::error_code ec;
  if (!fs::is_regular_file(manifest, ec)) return false;
  const std::optional<std::string> hex = Sha1HexOfFile(manifest);
  return hex && first == *hex;
}

// MarkerMatches with the third answer: kUnread when the marker or the manifest is there and cannot be opened now, so that
// they cannot be compared. kDamaged: they do not match.
static LibraryState MarkerState(const fs::path& marker, const fs::path& folder) {
  for (const fs::path& p : {marker, folder / "manifest.txt"}) {
    if (!std::ifstream(p, std::ios::binary) && FileThere(p) != LibraryState::kDamaged) return LibraryState::kUnread;
  }
  return MarkerMatches(marker, folder) ? LibraryState::kWhole : LibraryState::kDamaged;
}

std::optional<LibrarySize> CountCostumes(const fs::path& folder) {
  std::ifstream in(folder / "manifest.txt", std::ios::binary);
  if (!in) return std::nullopt;
  LibrarySize size;
  for (std::string line; std::getline(in, line);) {
    const size_t start = line.find_first_not_of(" \t");
    if (start == std::string::npos) continue;
    const std::string word = line.substr(start, line.find_first_of(" \t\r", start) - start);
    if (word != "outfit" && word != "costume") continue;
    ++size.costumes;
    size.looks += word == "outfit" ? LooksOf(line) : 1;
  }
  if (in.bad()) return std::nullopt;
  return size;
}

std::string SetFinishedAside(const SwapGame& game, const fs::path& user_data,
                             std::function<void(const std::string&)> log, const SwapSeams& seams) {
  const std::string id = game.id;
  const auto say = [&](const std::string& line) {
    if (log) log(line);
  };
  const RenameFn rename = seams.rename ? seams.rename : RenameFn(RenameNoReplace);
  const fs::path work = user_data / "costumes_work";
  const fs::path N = work / (id + ".new"), M = work / (id + ".ready");
  const fs::path F = work / (id + ".finished"), FM = work / (id + ".finished.ready");
  std::error_code ec;
  if (!fs::is_directory(N, ec) || !MarkerMatches(M, N)) return std::string();
  std::string why, f_marker;  // what FM holds when it matches
  fs::path archived;  // where F went
  if (LExists(F)) {  // an earlier one still; renaming N needs the name free, so F itself must go
    if (MarkerState(FM, F) != LibraryState::kDamaged) {
      LibraryState n_state, f_state = LibraryState::kDamaged;
      const std::string problem = LibraryProblem(N, nullptr, &n_state);
      if (n_state != LibraryState::kWhole) LibraryProblem(F, nullptr, &f_state);
      if (f_state != LibraryState::kDamaged) {  // N is not sure to be any good, and F may well be
        return Utf8(N) + (n_state == LibraryState::kDamaged ? " is damaged (" : " was not set aside (") + problem + ")";
      }
      if (const std::optional<std::string> hex = Sha1HexOfFile(F / "manifest.txt")) f_marker = *hex + "\n";
    }
    const std::string stamp = seams.stamp ? seams.stamp() : LocalStamp();
    if (!ArchiveAside(F, FM, user_data / "costumes_old", id, stamp, rename, kNewer, say, &why, &archived)) {
      return Utf8(F) + " could not be moved away (" + why + ")";
    }
  }
  // N does not become F after all: the earlier F comes back with its marker, or a cancel would leave neither of them.
  const auto give_back = [&] {
    fs::remove(FM, ec);
    if (archived.empty()) return;
    std::string back_why;
    if (!rename(archived, F, &back_why)) {
      say(Utf8(archived) + " could not be moved back to " + Utf8(F) + " (" + back_why + ")");
      return;
    }
    if (!f_marker.empty()) std::ofstream(FM, std::ios::binary) << f_marker;
    say(Utf8(archived) + " moved back to " + Utf8(F));
  };
  if (!fs::copy_file(M, FM, fs::copy_options::overwrite_existing, ec) || ec) {
    why = Utf8(FM) + " could not be written (" + ec.message() + ")";
    give_back();
    return why;
  }
  if (!rename(N, F, &why)) {
    give_back();
    return Utf8(N) + " could not be renamed to " + Utf8(F) + " (" + why + ")";
  }
  if (!fs::remove(M, ec) || ec) say(Utf8(M) + " could not be removed (" + ec.message() + ")");  // names no library now
  say(Utf8(N) + " set aside as " + Utf8(F) + " (a finished import that was not put in place yet: the next start puts it "
      "in place unless a newer import is finished by then)");
  return std::string();
}

std::optional<LibrarySize> CountInstalled(const SwapGame& game, const fs::path& user_data,
                                          std::function<void(const std::string&)> log) {
  const std::string id = game.id;
  // nullopt when it is damaged
  const auto size_of = [&log](const fs::path& folder) -> std::optional<LibrarySize> {
    LibraryState state;
    const std::string problem = LibraryProblem(folder, nullptr, &state);
    if (log && !problem.empty()) {
      log(Utf8(folder) + (state == LibraryState::kDamaged ? " is damaged: " : " counts as whole: ") + problem);
    }
    if (state == LibraryState::kDamaged) return std::nullopt;
    const std::optional<LibrarySize> size = CountCostumes(folder);
    return size ? *size : LibrarySize{0, 0, /*unread=*/true};
  };
  const fs::path F = user_data / "costumes_work" / (id + ".finished");
  if (MarkerState(user_data / "costumes_work" / (id + ".finished.ready"), F) != LibraryState::kDamaged) {
    if (const std::optional<LibrarySize> size = size_of(F)) return size;
  }
  const fs::path C = user_data / "costumes" / id;
  std::error_code ec;
  if (!fs::is_directory(C, ec)) return std::nullopt;
  return size_of(C);
}

std::string LibraryProblem(const fs::path& folder, int* checked, LibraryState* state) {
  if (checked) *checked = 0;
  if (state) *state = LibraryState::kDamaged;
  const auto unread = [state](const std::string& name) {
    if (state) *state = LibraryState::kUnread;
    return name + " cannot be read right now";
  };
  std::ifstream in(folder / "manifest.txt", std::ios::binary);
  if (!in) {
    if (FileThere(folder / "manifest.txt") == LibraryState::kDamaged) return "manifest.txt is missing";
    return unread("manifest.txt");
  }
  std::vector<FileLine> files;
  for (std::string line; std::getline(in, line);) {
    if (std::optional<FileLine> file = ReadFileLine(line)) files.push_back(std::move(*file));
  }
  if (in.bad()) return unread("manifest.txt");
  for (const FileLine& f : files) {
    const LibraryState there = FileThere(folder / f.name);
    if (there == LibraryState::kDamaged) return f.name + " is missing";
    if (there == LibraryState::kUnread) return unread(f.name);
    std::error_code ec;
    const uint64_t size = fs::file_size(folder / f.name, ec);
    if (ec) return unread(f.name);
    if (size != f.size) return f.name + " has " + std::to_string(size) + " bytes, not " + std::to_string(f.size);
  }
  for (const FileLine& f : files) {
    const std::optional<std::string> hex = Sha1HexOfFile(folder / f.name, f.size);
    if (!hex) return unread(f.name);
    if (*hex != f.sha1) return f.name + " does not hold what the import wrote";
  }
  if (state) *state = LibraryState::kWhole;
  if (checked) *checked = int(files.size());
  return std::string();
}

fs::path FreeName(const fs::path& folder, const std::string& base) {
  // importer.py: path, n = os.path.join(folder, base + ext), 0
  //              while os.path.lexists(path): n += 1; path = os.path.join(folder, "%s-%d%s" % (base, n, ext))
  fs::path path = folder / base;
  for (int n = 1; LExists(path); ++n) path = folder / (base + "-" + std::to_string(n));
  return path;
}

std::string FormatStamp(const std::tm& t) {
  char text[32];
  if (std::strftime(text, sizeof(text), "%Y%m%d-%H%M%S", &t) == 0) return std::string();
  return text;
}

std::string LocalStamp() {
  // importer.py: datetime.datetime.now().strftime("%Y%m%d-%H%M%S") (local time).
  const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm t{};
#if defined(_WIN32)
  localtime_s(&t, &now);
#else
  localtime_r(&now, &t);
#endif
  return FormatStamp(t);
}

bool RawMove(const fs::path& from, const fs::path& to, int* os_error) {
#if defined(_WIN32)
  if (MoveFileExW(from.c_str(), to.c_str(), 0)) return true;  // no flags: never replaces
  *os_error = int(GetLastError());
  return false;
#else
  std::error_code ec;
  fs::rename(from, to, ec);  // RenameNoReplaceWith checked that `to` does not exist
  if (!ec) return true;
  *os_error = ec.value();
  return false;
#endif
}

bool RenameNoReplace(const fs::path& from, const fs::path& to, std::string* why) {
  return RenameNoReplaceWith(RawMove, from, to, why);
}

bool RenameNoReplaceWith(const RawMoveFn& raw, const fs::path& from, const fs::path& to, std::string* why) {
  // importer.py's _rename: the destination must not exist (FileExistsError); a refusal while something holds a file for
  // a moment is tried again (X2's RenameRetrying: kRenameTries tries, k * kRenameBackoffMs ms after try k).
  if (LExists(to)) {
    if (why) *why = Utf8(to) + " already exists";
    return false;
  }
  for (int attempt = 1;; ++attempt) {
    int code = 0;
    if (raw(from, to, &code)) return true;
    if (!IsBlocked(code) || attempt >= kRenameTries) {
      if (why) {
        *why = OsErrorText(code);
        if (attempt > 1) *why += " (tried " + std::to_string(attempt) + " times)";
      }
      return false;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(kRenameBackoffMs * attempt));
  }
}

std::string CompleteSwapAtStart(const fs::path& user_data, std::function<void(const std::string&)> log) {
  return CompleteSwapAtStart(user_data, std::move(log), SwapSeams{});
}

std::string CompleteSwapAtStart(const fs::path& user_data, std::function<void(const std::string&)> log,
                                const SwapSeams& seams) {
  return CompleteSwapAtStartFor(kSwapGame, user_data, std::move(log), seams);
}

std::string CompleteSwapAtStartFor(const SwapGame& game, const fs::path& user_data,
                                   std::function<void(const std::string&)> log, const SwapSeams& seams) {
  const std::string id = game.id, title = game.title;
  const auto say = [&](const std::string& line) {
    try {
      if (log) log(line);
    } catch (...) {  // the caller's callback must not leave a swap half done (as X2's logger)
    }
  };
  const RenameFn rename = seams.rename ? seams.rename : RenameFn(RenameNoReplace);
  const fs::path work = user_data / "costumes_work";
  const fs::path costumes = user_data / "costumes";
  const fs::path old = user_data / "costumes_old";
  const fs::path N = work / (id + ".new");
  const fs::path M = work / (id + ".ready");
  const fs::path F = work / (id + ".finished");
  const fs::path FM = work / (id + ".finished.ready");
  const fs::path C = costumes / id;
  const auto stamp = [&] { return seams.stamp ? seams.stamp() : LocalStamp(); };

  // importer.py, leftovers: a non-folder N or C, or a folder M, refuses by name and moves nothing.
  std::error_code ec;
  if (LExists(N) && !fs::is_directory(N, ec)) {
    return Utf8(N) + " is not a folder; the " + title + " costumes were not put in place (move it away and start again)";
  }
  if (LExists(C) && !fs::is_directory(C, ec)) {
    return Utf8(C) + " is not a folder; the " + title + " costumes were not put in place (move it away and start again)";
  }
  if (LExists(M) && fs::is_directory(M, ec)) {
    return Utf8(M) + " is a folder, not the marker file; the " + title +
           " costumes were not put in place (move it away and start again)";
  }
  const bool n = fs::is_directory(N, ec);
  const bool m = LExists(M);
  const bool c = fs::is_directory(C, ec);

  // F, the library SetFinishedAside kept from the import before the last one. With a C, a marker that cannot be read now
  // waits for the next start; without one F counts, since only a finished library is ever there.
  const LibraryState f_marker = fs::is_directory(F, ec) ? MarkerState(FM, F) : LibraryState::kDamaged;
  const bool f = f_marker == LibraryState::kWhole || (f_marker == LibraryState::kUnread && !c);

  // A finished library's files, before the library in use is touched.
  struct Check {
    std::string problem;
    LibraryState state = LibraryState::kWhole;
  };
  const auto check = [&](const fs::path& from) {
    int files = 0;
    Check made;
    const auto start = std::chrono::steady_clock::now();
    made.problem = LibraryProblem(from, &files, &made.state);
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    if (made.state != LibraryState::kWhole) {
      say(Utf8(from) + (made.state == LibraryState::kDamaged ? " is damaged: " : ": ") + made.problem);
    } else if (files > 0) {
      say(Utf8(from) + ": " + std::to_string(files) + " files are whole (checked in " + std::to_string(ms) + " ms)");
    } else {
      say(Utf8(from) + ": its manifest.txt lists no file to check");
    }
    return made;
  };
  // A library with a file that is there and cannot be read now is not damaged: it stays as it is for the next start, but
  // only while there is another one to use (place_anyway).
  const auto wait = [&](const std::string& problem) {
    return "The new " + title + " costumes will be put in place at the next start (" + problem +
           "). If this keeps coming back, import them again";
  };
  // A damaged library while there is another one: kept in costumes_old, where no later start reads it again. When it
  // cannot be moved, the next start tries again.
  const auto refuse = [&](const fs::path& from, const fs::path& marker, const std::string& problem) {
    std::string why;
    ArchiveAside(from, marker, old, id, stamp(), rename, kDamaged, say, &why);
    return "The new " + title + " costumes are damaged (" + problem +
           ") and were not put in place; the previous ones stay in use. Import them again";
  };

  // Puts a finished library in place: "" or the player's text.
  const auto place = [&](const fs::path& from, const fs::path& marker) -> std::string {
    for (const fs::path& dir : {costumes, old}) {
      std::error_code mk;
      fs::create_directories(dir, mk);
      if (!fs::is_directory(dir, mk)) {
        return Utf8(dir) + " could not be made; the " + title + " costumes were not put in place";
      }
    }
    fs::path archive;
    if (c) {
      archive = FreeName(old, id + "-" + stamp());
      std::string why;
      if (!rename(C, archive, &why)) {
        return Utf8(C) + " could not be moved to " + Utf8(archive) + " (" + why + "); the " + title +
               " costumes were not put in place and the previous ones stay in use. Close every program that shows "
               "files in that folder and start the game again";
      }
      say(Utf8(C) + " moved to " + Utf8(archive) + " (the previous " + title + " library)");
    }
    std::string why;
    if (!rename(from, C, &why)) {
      std::string text = Utf8(from) + " could not be renamed to " + Utf8(C) + " (" + why + ")";
      if (c) {
        std::string back_why;
        if (rename(archive, C, &back_why)) {
          say(Utf8(archive) + " moved back to " + Utf8(C));
          text += "; the previous " + title + " costumes stay in use";
        } else {
          text += "; and the previous " + title + " library could not be moved back (" + back_why +
                  "): it is now in " + Utf8(archive);
        }
      }
      return text + ". The game tries again at its next start";
    }
    say(Utf8(from) + " renamed to " + Utf8(C));
    std::error_code rm;
    if (!fs::remove(marker, rm) || rm) {
      return Utf8(marker) + " could not be removed (" + (rm ? rm.message() : std::string("it was not removed")) +
             "); the new " + title + " costumes are in place, and the game removes the marker at its next start";
    }
    say(Utf8(marker) + " removed");
    return std::string();
  };
  // A library that is damaged or cannot be read now, when there is no better one: more than nothing, since library::Load
  // checks the files at every start and leaves out only the outfits whose files are bad.
  const auto place_anyway = [&](const fs::path& from, const fs::path& marker, const Check& made) {
    const std::string why = place(from, marker);
    if (!why.empty() || made.state == LibraryState::kWhole) return why;
    if (made.state == LibraryState::kUnread) {
      return "The new " + title + " costumes are in place, but " + made.problem +
             ", so some of them may be missing. If they stay missing, import them again";
    }
    return "The new " + title + " costumes are in place, but a file is damaged (" + made.problem +
           "), so some of them are left out. Import them again";
  };

  std::optional<Check> f_check;  // check(F), made when first asked for
  const auto f_is = [&](LibraryState state) {
    if (f && !f_check) f_check = check(F);
    return f && f_check->state == state;
  };
  std::string text;  // about N or M, for the player
  if (n && m && MarkerMatches(M, N)) {
    const Check made = check(N);
    if (made.state == LibraryState::kUnread && c) return wait(made.problem);
    if (made.state == LibraryState::kUnread && f_is(LibraryState::kWhole)) {
      text = wait(made.problem);  // F until then
    } else if (made.state == LibraryState::kDamaged && (c || (f && !f_is(LibraryState::kDamaged)))) {
      text = refuse(N, M, made.problem);
    } else {
      // N is newer than F, so F must not be what a later start finds: moved away or without its marker, one is enough.
      std::string why;
      if (!ArchiveAside(F, FM, old, id, stamp(), rename, kNewer, say, &why)) {
        std::error_code rm;
        fs::remove(FM, rm);
        if (LExists(FM)) {
          return Utf8(F) + " could not be moved to " + Utf8(old) + " (" + why + "); the new " + title +
                 " costumes were not put in place. The game tries again at its next start";
        }
        say(Utf8(FM) + " removed (a newer import takes its place)");
      }
      return place_anyway(N, M, made);
    }
  } else if (n) {
    say(Utf8(N) + " left alone: " + (m ? "its marker " + Utf8(M) + " does not match it" : "it has no marker") +
        " (an unfinished import; the next " + title + " import moves it to costumes_old)");
  } else if (m) {
    std::error_code rm;
    if (!fs::remove(M, rm) || rm) {
      text = Utf8(M) + " could not be removed (" + (rm ? rm.message() : std::string("it was not removed")) +
             "); it is left from an earlier " + title + " import and changes nothing";
    } else {
      say(Utf8(M) + " removed (no finished import beside it)");
    }
  }

  if (f) {
    const std::string placed = f_is(LibraryState::kWhole) || !c ? place_anyway(F, FM, *f_check)
                               : f_is(LibraryState::kUnread)    ? wait(f_check->problem)
                                                                : refuse(F, FM, f_check->problem);
    return text.empty() ? placed : text;
  }
  if (LExists(F)) {
    say(Utf8(F) + " left alone: its marker " + Utf8(FM) + " is missing or does not match it");
  } else if (LExists(FM)) {
    std::error_code rm;
    const bool removed = fs::remove(FM, rm);
    say(Utf8(FM) + (removed ? " removed" : " could not be removed") + " (no library beside it)");
  }
  return text;
}

}  // namespace doa4::doa2u_import
