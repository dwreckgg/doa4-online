// Files that must survive a power cut: the one place that writes a file in a single step. The bytes go to <path>.tmp, are
// flushed to the disk, and only then take the file's name by one replacing rename. Without the flush the rename can
// reach the disk before the bytes do, and the file comes back empty after a cut.
// No SDK, no ImGui; host-tested (tests/host/toml_upsert_host_test.cpp, update_notice_host_test.cpp).
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace doa4::durable {

// `path` := `bytes`, by way of <path>.tmp as described above (Linux: the folder is flushed too, so that the rename itself
// is on the disk). After a kill or a power cut at any moment `path` holds its old bytes or the new ones, never a part.
// Returns "" on success, else why it failed (naming the file), with `path` untouched and no .tmp left.
std::string WriteFile(const std::filesystem::path& path, std::string_view bytes);

// How long to wait for files that another program holds for a moment (Windows: a virus scanner reads a file that was just
// written, and lets nobody write to it or rename it meanwhile). One for a group of files, so that their waits do not add
// up; a single file gets kOneFileMs of it at most.
struct Patience {
  static constexpr uint32_t kOneFileMs = 3000;
  uint32_t left_ms = kOneFileMs;
};

// Flushes the bytes of a file that was written before (a copy, an unpacked file), once it is not held any more. "" or why
// not. Without a `patience` the file has kOneFileMs for itself.
std::string FlushFile(const std::filesystem::path& path, Patience* patience = nullptr);

// Linux: flushes the folder's own entries, so that files made in it are found after a cut. Windows needs no such step
// (NTFS keeps the entries in order with the flushed files) and does nothing.
void FlushDir(const std::filesystem::path& dir);

// Renames a file or a folder on one drive; on the disk when it returns. Windows refuses when `to` exists. "" or why not.
std::string Rename(const std::filesystem::path& from, const std::filesystem::path& to);

// Deletes a file, once it is not held any more (as Rename waits). "" when it is gone, or was not there; else why not.
std::string Remove(const std::filesystem::path& path);

// Tests only: called after each step that worked, in order: "write", "flush", "rename" (with the new name), "remove" and, on Linux,
// "flush-dir". Returns the function that was set before; null switches it off.
using TraceFn = void (*)(const char* step, const std::filesystem::path& path);
TraceFn SetTraceForTest(TraceFn fn);
// A step of another module that a cut must survive (doa4_portable.cpp, doa4_updater.cpp), for the same tests.
void Step(const char* step, const std::filesystem::path& path);

}  // namespace doa4::durable
