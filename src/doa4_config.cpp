#include "doa4_config.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <mutex>
#include <system_error>
#include <utility>

#include <toml++/toml.hpp>

#include "doa4_durable.h"
#include "doa4_utf8.h"

namespace doa4 {

namespace {

std::string_view Trim(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return s;
}

constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";

// The SDK loads the config with toml++ and drops the WHOLE file on a parse
// error (rex::cvar::LoadConfig), so `updated` must parse and must hold exactly
// `key = value_literal`. Returns "" when it does, else why not.
std::string CheckLoadable(const std::string& updated, std::string_view key,
                          std::string_view value_literal) {
  try {
    toml::table expected = toml::parse(std::string(key) + " = " + std::string(value_literal));
    toml::table table = toml::parse(updated);
    if (table[key] != expected[key]) {
      return "the file has a form the menu cannot edit (" + std::string(key) + ")";
    }
  } catch (const toml::parse_error& e) {
    return "the file would not load (" + std::string(e.description()) + ")";
  }
  return {};
}

}  // namespace

std::string UpsertTomlKey(std::string_view text, std::string_view key,
                          std::string_view value_literal) {
  const std::string_view nl = text.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";
  const std::string new_line = std::string(key) + " = " + std::string(value_literal);

  std::string out;
  out.reserve(text.size() + new_line.size() + 2);
  // Set once the key is written. The first table header writes a missing key,
  // so nothing inside a table is ever matched.
  bool done = false;
  size_t pos = 0;
  if (text.substr(0, kUtf8Bom.size()) == kUtf8Bom) {
    out += kUtf8Bom;  // kept, and not part of the first line's key
    pos = kUtf8Bom.size();
  }
  while (pos < text.size()) {
    size_t end = text.find('\n', pos);
    size_t next = end == std::string_view::npos ? text.size() : end + 1;
    std::string_view line = text.substr(pos, next - pos);  // with its line ending
    std::string_view content = Trim(line);
    if (!done && !content.empty() && content.front() == '[') {
      out += new_line;
      out += nl;
      done = true;
    }
    size_t eq = content.find('=');
    if (!done && !content.empty() && content.front() != '#' && eq != std::string_view::npos &&
        Trim(content.substr(0, eq)) == key) {
      out += new_line;
      // Keep this line's own ending ("\r\n", "\n" or none at end of file).
      size_t body = line.find_last_not_of("\r\n");
      out += line.substr(body == std::string_view::npos ? 0 : body + 1);
      done = true;
    } else {
      out += line;
    }
    pos = next;
  }
  if (!done) {
    if (!out.empty() && out.back() != '\n') out += nl;
    out += new_line;
    out += nl;
  }
  return out;
}

std::string TomlString(std::string_view value) {
  std::string out = "\"";
  for (char c : value) {
    if (c == '\\' || c == '"') out += '\\';
    out += c;
  }
  out += '"';
  return out;
}

std::string SaveTomlKeys(const std::filesystem::path& path,
                         std::initializer_list<TomlKey> keys) {
  if (keys.size() == 0) return "no setting to save; dead_or_alive_4.toml was left unchanged";
  // The move into the portable folder saves from its own thread: two saves at once must not drop one another's key.
  static std::mutex saving;
  const std::lock_guard<std::mutex> lock(saving);
  std::string text;
  {
#if !defined(_WIN32)
    // A folder in the file's place: libstdc++ opens it and its read throws (Windows refuses the open), so it is
    // refused here first, the same answer on both.
    std::error_code dir_ec;
    if (std::filesystem::is_directory(path, dir_ec)) return "cannot read " + Utf8(path);
#endif
    std::ifstream in(path, std::ios::binary);
    if (in) {
      text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    } else if (std::filesystem::exists(path)) {
      return "cannot read " + Utf8(path);
    }
  }
  // Each key goes into the text the previous one produced, and every key is
  // checked against the final text, the one that is written.
  std::string updated = std::move(text);
  for (const TomlKey& k : keys) updated = UpsertTomlKey(updated, k.key, k.value_literal);
  for (const TomlKey& k : keys) {
    if (std::string error = CheckLoadable(updated, k.key, k.value_literal); !error.empty()) {
      return error + "; dead_or_alive_4.toml was left unchanged";
    }
  }
  if (std::string error = durable::WriteFile(path, updated); !error.empty()) return error;
  KeepLastGood(path, updated);
  return {};
}

std::string SaveTomlKey(const std::filesystem::path& path, std::string_view key,
                        std::string_view value_literal) {
  return SaveTomlKeys(path, {{key, value_literal}});
}

namespace {

struct Mistake {
  size_t line = 0;  // counted from 1; 0 = the text loads
  std::string why;
};

Mistake FindMistake(std::string_view text) {
  try {
    (void)toml::parse(text);
  } catch (const toml::parse_error& e) {
    return {std::max<size_t>(e.source().begin.line, 1), std::string(e.description())};
  }
  return {};
}

// No setting and no comment: a file of zero bytes, or white space only.
bool IsBlank(std::string_view text) {
  if (text.substr(0, kUtf8Bom.size()) == kUtf8Bom) text.remove_prefix(kUtf8Bom.size());
  return Trim(text).empty();
}

// The bounds of line `line` (from 1) in `text`, without its line ending.
std::pair<size_t, size_t> LineBounds(std::string_view text, size_t line) {
  size_t begin = 0;
  for (; line > 1; --line) {
    const size_t end = text.find('\n', begin);
    if (end == std::string_view::npos) return {text.size(), text.size()};
    begin = end + 1;
  }
  size_t end = text.find('\n', begin);
  if (end == std::string_view::npos) end = text.size();
  if (end > begin && text[end - 1] == '\r') --end;
  return {begin, end};
}

// `text` without the lines that hold a mistake, each left as an empty line so that the line numbers stay; "" when that
// does not lead to a text that loads (a string that is never closed, no TOML at all). `left_out` counts the lines.
std::string WithoutMistakes(std::string text, int* left_out) {
  constexpr int kMostLines = 20;
  for (*left_out = 0; *left_out < kMostLines; ++*left_out) {
    const Mistake m = FindMistake(text);
    if (m.line == 0) return IsBlank(text) ? std::string() : text;
    const auto [begin, end] = LineBounds(text, m.line);
    if (begin == end) break;  // reported at an empty line: the mistake is somewhere else
    text.erase(begin, end - begin);
  }
  return {};
}

bool ReadFile(const std::filesystem::path& path, std::string* text) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) return false;
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  text->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return !in.bad();
}

std::filesystem::path LastGoodPath(const std::filesystem::path& path) {
  std::filesystem::path good = path;
  good += ".last-good";
  return good;
}

// Copies the player's file to the first free <name>.broken[-N].toml; one that already holds the same text is used as it
// is (a file that cannot be repaired comes here at every start). Returns "" and sets *kept, or why it failed.
std::string KeepBroken(const std::filesystem::path& path, const std::string& text, std::filesystem::path* kept) {
  for (int n = 1; n <= 999; ++n) {
    std::filesystem::path name = path.stem();
    name += n == 1 ? std::string(".broken") : ".broken-" + std::to_string(n);
    name += path.extension();
    *kept = path.parent_path() / name;
    std::error_code ec;
    if (std::filesystem::symlink_status(*kept, ec).type() == std::filesystem::file_type::not_found) {
      return durable::WriteFile(*kept, text);
    }
    std::string there;
    if (ReadFile(*kept, &there) && there == text) return {};
  }
  return "there are too many broken copies in " + Utf8(path.parent_path());
}

}  // namespace

void KeepLastGood(const std::filesystem::path& path, std::string_view text) {
  std::string kept;
  if (IsBlank(text) || (ReadFile(LastGoodPath(path), &kept) && kept == text) || FindMistake(text).line != 0) return;
  (void)durable::WriteFile(LastGoodPath(path), text);
}

ConfigRepair RepairConfigAtStart(const std::filesystem::path& path) {
  ConfigRepair out;
  std::string text;
  if (!ReadFile(path, &text)) return out;
  const std::string name = Utf8(path.filename());
  const Mistake mistake = FindMistake(text);
  std::string good;
  const bool have_good = ReadFile(LastGoodPath(path), &good) && !IsBlank(good) && FindMistake(good).line == 0;
  if (mistake.line == 0) {
    if (!IsBlank(text)) {
      KeepLastGood(path, text);
    } else if (have_good) {
      const std::string error = durable::WriteFile(path, good);
      out.heading = "Your settings were put back";
      out.message = name + " was empty. The game uses your last working settings.\n\nTo start over with the default "
                           "settings, delete the file instead of emptying it.";
      out.use_text = !error.empty();
      if (out.use_text) out.text = std::move(good);
    }
    return out;
  }

  int left_out = 0;
  out.text = have_good ? good : WithoutMistakes(text, &left_out);
  const bool nothing_left = out.text.empty();
  if (nothing_left) out.text = "# DOA4 Online starts here with its default settings: the file before this one could not be read.\n";
  const std::string at = "line " + std::to_string(mistake.line);
  out.heading = "Mistake in your settings file";
  out.message = name + " has a mistake in " + at;
  if (left_out > 1) out.message += " (and " + std::to_string(left_out - 1) + " more)";
  out.message += ":\n" + mistake.why + "\n";
  const auto [begin, end] = LineBounds(text, mistake.line);
  if (std::string_view(text).substr(begin, end - begin).find('\\') != std::string_view::npos) {
    out.message += "In a folder name, write / instead of \\.\n";
  }
  out.message += have_good      ? "\nThe game uses your last working settings instead.\n"
                 : nothing_left ? "\nNothing in it could be used: the game starts with its default settings.\n"
                                : "\nThe game leaves that out and uses the rest of the file.\n";

  // The player's text goes to its copy first: until that is on the disk, the settings file is the only place that has it.
  std::filesystem::path kept;
  std::string error = KeepBroken(path, text, &kept);
  if (error.empty()) error = durable::WriteFile(path, out.text);
  if (!error.empty()) {
    out.use_text = true;
    out.message += "\nThe file itself could not be repaired (" + error + ").\nCorrect " + at + " in it and save it.";
    return out;
  }
  KeepLastGood(path, out.text);
  out.message += "\nYour own file is kept as\n" + Utf8(kept) + "\nTo use it, correct " + at + " and save it as " + name + ".";
  out.text.clear();
  return out;
}

std::string ConfigAfterSession(std::string_view snapshot,
                               const std::vector<std::pair<std::string, std::string>>& kept) {
  std::string text(snapshot);
  for (const auto& [key, value_literal] : kept) text = UpsertTomlKey(text, key, value_literal);
  return text;
}

}  // namespace doa4
