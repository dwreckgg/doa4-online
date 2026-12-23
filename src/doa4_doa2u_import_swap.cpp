// The DOA2U one-pick import's swap at start. See doa4_doa2u_import_swap.h.

#include "doa4_doa2u_import_swap.h"

#include <cerrno>
#include <chrono>
#include <fstream>
#include <optional>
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

std::optional<std::string> Sha1HexOfFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::nullopt;
  gamefiles::Sha1 hash;
  std::vector<char> buf(1 << 20);
  while (in) {
    in.read(buf.data(), std::streamsize(buf.size()));
    if (in.gcount() > 0) hash.Update(buf.data(), size_t(in.gcount()));
  }
  if (in.bad()) return std::nullopt;
  return hash.HexDigest();
}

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

std::optional<int> CountCostumes(const fs::path& folder) {
  std::ifstream in(folder / "manifest.txt", std::ios::binary);
  if (!in) return std::nullopt;
  int count = 0;
  for (std::string line; std::getline(in, line);) {
    const size_t start = line.find_first_not_of(" \t");
    if (start == std::string::npos) continue;
    const std::string word = line.substr(start, line.find_first_of(" \t\r", start) - start);
    if (word == "outfit" || word == "costume") ++count;
  }
  if (in.bad()) return std::nullopt;
  return count;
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
  const fs::path N = work / "doa2u.new";
  const fs::path M = work / "doa2u.ready";
  const fs::path C = costumes / "doa2u";

  // importer.py, leftovers: a non-folder N or C, or a folder M, refuses by name and moves nothing.
  std::error_code ec;
  if (LExists(N) && !fs::is_directory(N, ec)) {
    return Utf8(N) + " is not a folder; the DOA2U costumes were not put in place (move it away and start again)";
  }
  if (LExists(C) && !fs::is_directory(C, ec)) {
    return Utf8(C) + " is not a folder; the DOA2U costumes were not put in place (move it away and start again)";
  }
  if (LExists(M) && fs::is_directory(M, ec)) {
    return Utf8(M) + " is a folder, not the marker file; the DOA2U costumes were not put in place (move it away and "
                     "start again)";
  }
  const bool n = fs::is_directory(N, ec);
  const bool m = LExists(M);
  const bool c = fs::is_directory(C, ec);

  if (!n) {
    if (!m) return std::string();  // nothing to do
    std::error_code rm;
    if (!fs::remove(M, rm) || rm) {
      return Utf8(M) + " could not be removed (" + (rm ? rm.message() : std::string("it was not removed")) +
             "); it is left from an earlier DOA2U import and changes nothing";
    }
    say(Utf8(M) + " removed (no finished import beside it)");
    return std::string();
  }
  if (!m || !MarkerMatches(M, N)) {
    say(Utf8(N) + " left alone: " + (m ? "its marker " + Utf8(M) + " does not match it" : "it has no marker") +
        " (an unfinished import; the next DOA2U import moves it to costumes_old)");
    return std::string();
  }

  // N with M matching: put N in place.
  for (const fs::path& dir : {costumes, old}) {
    std::error_code mk;
    fs::create_directories(dir, mk);
    if (!fs::is_directory(dir, mk)) {
      return Utf8(dir) + " could not be made; the DOA2U costumes were not put in place";
    }
  }
  fs::path archive;
  if (c) {
    archive = FreeName(old, "doa2u-" + (seams.stamp ? seams.stamp() : LocalStamp()));
    std::string why;
    if (!rename(C, archive, &why)) {
      return Utf8(C) + " could not be moved to " + Utf8(archive) + " (" + why +
             "); the DOA2U costumes were not put in place and the previous ones stay in use. Close every program "
             "that shows files in that folder and start the game again";
    }
    say(Utf8(C) + " moved to " + Utf8(archive) + " (the previous DOA2U library)");
  }
  std::string why;
  if (!rename(N, C, &why)) {
    std::string text = Utf8(N) + " could not be renamed to " + Utf8(C) + " (" + why + ")";
    if (c) {
      std::string back_why;
      if (rename(archive, C, &back_why)) {
        say(Utf8(archive) + " moved back to " + Utf8(C));
        text += "; the previous DOA2U costumes stay in use";
      } else {
        text += "; and the previous DOA2U library could not be moved back (" + back_why + "): it is now in " +
                Utf8(archive);
      }
    }
    return text + ". The game tries again at its next start";
  }
  say(Utf8(N) + " renamed to " + Utf8(C));
  std::error_code rm;
  if (!fs::remove(M, rm) || rm) {
    return Utf8(M) + " could not be removed (" + (rm ? rm.message() : std::string("it was not removed")) +
           "); the new DOA2U costumes are in place, and the game removes the marker at its next start";
  }
  say(Utf8(M) + " removed");
  return std::string();
}

}  // namespace doa4::doa2u_import
