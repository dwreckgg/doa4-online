// Writes settings into dead_or_alive_4.toml (the config the SDK loads
// at start-up) without touching the rest of the file. rex::cvar::SaveConfig is
// not used: it writes every non-default cvar, including the launcher's
// --game_data_root / --user_data_root.

#pragma once

#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace doa4 {

// `text` with the top-level line for `key` set to `key = value_literal`.
// A top-level line is one before the first [table] header; its key is the
// text before its first '=', trimmed. Other lines are kept byte for byte.
// A missing key is inserted before the first table header, or appended (a
// missing final newline is added first). New lines use "\r\n" if `text`
// contains one, else "\n".
std::string UpsertTomlKey(std::string_view text, std::string_view key,
                          std::string_view value_literal);

// A TOML basic string: "..." with \ and " escaped.
std::string TomlString(std::string_view value);

// One `key = value_literal` line for SaveTomlKeys.
struct TomlKey {
  std::string_view key;
  std::string_view value_literal;
};

// The file at `path` (created if missing) read once, every key upserted with
// UpsertTomlKey in list order into the same text, every key checked against
// the final text, then written once with durable::WriteFile (flushed to the
// disk, then renamed over `path`). Returns "" on success, else a description of
// the failure, with the file untouched. An empty list is an error. The new
// text is then kept as the last good one (KeepLastGood).
std::string SaveTomlKeys(const std::filesystem::path& path,
                         std::initializer_list<TomlKey> keys);

// SaveTomlKeys with the one key.
std::string SaveTomlKey(const std::filesystem::path& path, std::string_view key,
                        std::string_view value_literal);

// The player's settings file holds a mistake (a hand edit, a folder name with single backslashes, a file emptied by a
// power cut): what the start does about it.
//
// The SDK drops the WHOLE file on one mistake, so every setting would be lost, the folder of the saves included. Beside
// the settings file the game therefore keeps <file>.last-good, the last text that loaded. Call this before anything reads
// the settings file:
//   - it loads: <file>.last-good is brought up to date (nothing is written when nothing changed), and the result is empty.
//   - it does not load: the player's file is copied to <name>.broken.toml (.broken-2.toml, ...: an earlier copy is never
//     overwritten, and nothing deletes one), then <file>.last-good is put in its place. Without a good copy that loads,
//     the player's own file is used without the lines that hold a mistake, and with no settings when that does not help.
//   - it is there but blank and a good copy exists: the good copy is put back.
//   - it is missing: nothing. Deleting the file is how a player starts over.
// When the disk refuses (a read-only file or folder), the player's file stays as it is, and `use_text` says that this
// start must take its settings from `text` instead of from the file.
struct ConfigRepair {
  std::string heading;  // the one message for the player; "" = nothing to say
  std::string message;
  bool use_text = false;
  std::string text;
};
ConfigRepair RepairConfigAtStart(const std::filesystem::path& path);

// <file>.last-good := `text`, when `text` loads, holds something and differs from the copy. SaveTomlKeys calls it after
// each save, so that the copy also holds what the menu saved. A copy that cannot be written is no error.
void KeepLastGood(const std::filesystem::path& path, std::string_view text);

// The config a netplay session leaves behind: `snapshot` (the file at session
// start, "" if there was none) with each kept (key, value_literal) applied by
// UpsertTomlKey in list order. The list is the player's own controller saves
// made with the Esc menu during the session, in the order they were made, so a
// key the snapshot lacked lands where the save put it.
std::string ConfigAfterSession(std::string_view snapshot,
                               const std::vector<std::pair<std::string, std::string>>& kept);

}  // namespace doa4
