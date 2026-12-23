// The DOA2U one-pick import's disc extract (one-pick spec 4.4, plan Task 4): copies the files the importer needs out of a
// picked DOA2U disc image (XDVDFS, read with doa4::xdvdfs only) into <target_dir>/DOA2/, which the importer's
// resolve_doa2u_folder then accepts as it accepts a picked folder. The caller passes <ud>/costumes_work/doa2u-disc.
//
// - The afs folder is the folder that holds datadvd.afs, its name matched with ASCII case ignored, at any depth. When
//   several folders hold one, the first in a depth-first walk with each folder's entries sorted by name (ASCII case
//   ignored) wins, a folder before what lies inside it: the root, then "a", then "a/x", then "b".
// - Copied: that folder's datadvd.afs, datahdd.afs and datahdd2.afs, and one xbe: DOA2.xbe, else default.xbe, looked
//   for in that folder first, then in the root (sources.find_xbe looks in the afs folder first). Each lands under its
//   own name as the importer spells it (sources.AFS_FILES, XBE_NAMES), whatever the disc's letter case.
// - Each file is copied in chunks (kDiscChunk, 8 MiB) into <name>.part, then renamed to <name>. cancelled() is asked
//   before each chunk: a cancel leaves no final name for that file (its .part file may stay). progress(done, total) is
//   called at least once per chunk and once per kept file; total is the bytes of the four files.
// - The source stamp <target_dir>/DOA2/source.txt is one line: the image's absolute path, its size in bytes and its
//   last-write time (file_time ticks), tab separated, then LF (ExtractDoa2uFilesFrom: image_name, the source's size,
//   0). When the stamp there is missing or differs, every name the extract writes (the three afs files, DOA2.xbe,
//   default.xbe and their .part files) is removed first, and the stamp is written (temp + rename) before any copy.
//   A file already present under its final name at the disc file's size is kept only when the stamp matched: a retry of
//   the same image (after a cancel or a failure) keeps the files it finished; another image never keeps a file. The
//   importer reads only the four names (sources.resolve_doa2u_folder, find_xbe), so source.txt changes nothing there.
// - Nothing is created in the target before the disc is known to hold all four files.
//
// Outcomes; `detail` names the file (or folder) concerned in every one:
//   kOk             the four files are in <target_dir>/DOA2 (detail: that folder);
//   kNotDoa2u       not an Xbox disc image, or no datadvd.afs on it, or datahdd.afs / datahdd2.afs not beside it, or no
//                   xbe in the afs folder or the root;
//   kReadError      the image cannot be opened, its tables are damaged, or a read of a file's data fails or comes up
//                   short;
//   kCancelled      cancelled() said true;
//   kNoWriteAccess  a folder, a .part file or a rename in the target failed.

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "doa4_xdvdfs.h"

namespace doa4::doa2u_import {

inline constexpr uint64_t kDiscChunk = uint64_t(8) << 20;  // 8 MiB

struct DiscResult {
  enum Outcome { kOk, kNotDoa2u, kReadError, kCancelled, kNoWriteAccess } outcome = kOk;
  std::string detail;
};

// cancelled and progress may be empty (never cancelled, no progress). `chunk` is a test seam; 0 counts as kDiscChunk.
DiscResult ExtractDoa2uFiles(const std::filesystem::path& image, const std::filesystem::path& target_dir,
                             std::function<bool()> cancelled,
                             std::function<void(uint64_t done, uint64_t total)> progress,
                             uint64_t chunk = kDiscChunk);

// The same from an opened source (a test seam for short reads); `image_name` is what a detail calls the image.
DiscResult ExtractDoa2uFilesFrom(xdvdfs::Source& source, const std::string& image_name,
                                 const std::filesystem::path& target_dir, std::function<bool()> cancelled,
                                 std::function<void(uint64_t done, uint64_t total)> progress,
                                 uint64_t chunk = kDiscChunk);

// The bytes the extract of this image writes into an empty target (its progress total), for the free-space check: an
// afs file that shrinks to its costume entries counts at that size, one that is copied whole at its full size. 0 for a
// disc the extract refuses as kNotDoa2u (it writes nothing); nullopt when the image or its tables cannot be read.
// Reads the disc's tables only.
std::optional<uint64_t> Doa2uExtractBytes(const std::filesystem::path& image);

}  // namespace doa4::doa2u_import
