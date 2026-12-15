// A CRI AFS archive with some entries replaced, served on the fly: nothing is written to disk.
//
// DOA4's AFS reader (sub_829BB5D0) ignores every TOC offset after entry 0: it derives each
// entry's start as entry 0's offset + the sum of the earlier entries' sizes rounded up to 2048,
// and sizes its per-archive state for the original entry count. So the combined archive keeps
// the entry count and entry 0's offset, lays the entries out back to back on 2048-byte
// boundaries in index order (zero padding), rewrites the TOC offsets and sizes, and puts the
// name table (48 bytes per entry) after the last entry, padded to 2048; name record i's last u32
// holds TOC word i (word 0 = the entry count), as in the game's archives. With no replacements
// the combined archive is byte-identical to the original: the rule
// the stage-0 archive rebuild script (Python, not in this repository) checked on the game's own archives.
//
// Appended entries (the costume library): entry original_count + i is appended[i]. The count word
// and the TOC grow; entry 0 keeps its offset while the longer TOC still ends at or before it, else
// it moves to the TOC's end rounded up to 2048; every entry stays back to back on 2048-byte
// boundaries, the appended ones after the last original entry; the name table (one 48-byte record
// per entry, an appended one named c250_NNNNN by its entry number, last word as above) follows the
// last entry. The game sizes its per-archive state (ptinfo) for the original count, so a grown
// archive needs a larger ptinfo block (doa4_archive_grow.h). TOC words hold 32 bits: past 4 GiB the
// TOC's offsets (not read by the game after entry 0) keep the low 32 bits of the served offset.
// Pure C++ apart from FileSource (Win32 reads), so host tests build it.

#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace doa4::afs {

inline constexpr uint64_t kSector = 2048;
// The game's ptinfo mode 0 refuses an entry this large (design C5, ruling C30): it counts an entry in
// 2048-byte sectors rounded up (srawi r8,r11,11 / addze, +1 on a remainder) and refuses a count with
// any of its high 16 bits set (rlwinm. r11,r8,0,0,15 / bne -> 0x820477E8, "E2122501:AFS file has
// 128MB or more of inside file.(adxf_GetPtStat)"), generated/default/dead_or_alive_4_recomp.63.cpp
// :23458-23490 and :23515-23518. So the largest entry it takes is 65535 * 2048 = 134,215,680 bytes: a
// replaced or appended entry must be smaller than kEntryLimit.
inline constexpr uint64_t kEntryLimit = 65535ull * 2048 + 1;
// The most entries an archive may hold, original and appended together (ptinfo and ReadToc).
inline constexpr uint32_t kCountLimit = 65536;

// Positional reads. Read fills all n bytes or returns false; implementations allow concurrent
// Read calls (the game reads an archive from several threads).
class Source {
 public:
  virtual ~Source() = default;
  virtual uint64_t size() const = 0;
  virtual bool Read(uint64_t offset, void* dst, size_t n) const = 0;
};

class MemorySource final : public Source {
 public:
  explicit MemorySource(std::vector<uint8_t> bytes) : bytes_(std::move(bytes)) {}
  uint64_t size() const override { return bytes_.size(); }
  bool Read(uint64_t offset, void* dst, size_t n) const override;

 private:
  std::vector<uint8_t> bytes_;
};

// Thread-safe swappable memory source for dynamic AFS entries (DOAX2 accessories).
// Readers snapshot the immutable byte buffer shared_ptr under a short lock and
// bounds-check against that snapshot; Swap updates the pointer atomically under lock.
class DynamicMemorySource final : public Source {
 public:
  explicit DynamicMemorySource(std::vector<uint8_t> bytes = {});
  uint64_t size() const override;
  bool Read(uint64_t offset, void* dst, size_t n) const override;
  // Serves within a fixed virtual window of `virtual_length` bytes, zero-padding past live size.
  bool ReadPadded(uint64_t offset, void* dst, size_t n, uint64_t virtual_length) const;
  void Swap(std::vector<uint8_t> new_bytes);
  void SwapShared(std::shared_ptr<const std::vector<uint8_t>> new_bytes);
  std::shared_ptr<const std::vector<uint8_t>> Snapshot() const;

 private:
  mutable std::mutex mutex_;
  std::shared_ptr<const std::vector<uint8_t>> bytes_;
};

// A host file opened for reading. On Windows others may read it but not write it while it is
// open, so a checked file cannot change under the game (POSIX has no such share mode). Reads pass
// their offset (an OVERLAPPED, or pread), so concurrent calls are safe. Open returns null when the
// file cannot be opened.
class FileSource final : public Source {
 public:
  static std::shared_ptr<FileSource> Open(const std::filesystem::path& path);
  ~FileSource() override;
  FileSource(const FileSource&) = delete;
  FileSource& operator=(const FileSource&) = delete;
  uint64_t size() const override { return size_; }
  bool Read(uint64_t offset, void* dst, size_t n) const override;

 private:
#if defined(_WIN32)
  FileSource(void* handle, uint64_t size) : handle_(handle), size_(size) {}
  void* handle_;
#else
  FileSource(int fd, uint64_t size) : fd_(fd), size_(size) {}
  int fd_;
#endif
  uint64_t size_;
};

struct Toc {
  uint32_t count = 0;
  std::vector<uint32_t> offsets;
  std::vector<uint32_t> sizes;
  uint32_t names_offset = 0;
  uint32_t names_size = 0;
};

// The archive's TOC, checked: "AFS\0", 1-65536 entries, every entry and the name table inside
// the file, entry 0 after the TOC. *error says why when it returns nothing.
std::optional<Toc> ReadToc(const Source& archive, std::string* error);

struct Replacement {
  uint32_t entry = 0;
  std::shared_ptr<const Source> data;
};

// An entry added after the original's last one; null data = the 16-byte 0x77 placeholder (what an
// empty slot holds today). If reserved_size > 0, `data` must be a DynamicMemorySource and the
// overlay reserves a fixed aligned virtual window of `reserved_size` bytes so live swaps never shift
// subsequent entry offsets.
struct Appended {
  std::shared_ptr<const Source> data;
  uint64_t reserved_size = 0;
};

// An entry whose first read the VFS logs: a replaced one, or an appended one (placeholder = no data, the 16 x 0x77).
struct FirstRead {
  uint32_t entry = 0;
  bool appended = false;
  bool placeholder = false;
};

class Overlay {
 public:
  // The combined archive, or null with *error (error may be null). Entry original_count + i is
  // appended[i]. Refused, naming the entry: a replaced or appended entry over kEntryLimit - 1
  // (134,215,680) bytes, and more than kCountLimit entries in all.
  static std::shared_ptr<const Overlay> Build(std::shared_ptr<const Source> original,
                                              std::vector<Replacement> replacements,
                                              std::vector<Appended> appended, std::string* error);
  // The same with nothing appended.
  static std::shared_ptr<const Overlay> Build(std::shared_ptr<const Source> original,
                                              std::vector<Replacement> replacements,
                                              std::string* error);
  Overlay(const Overlay&) = delete;
  Overlay& operator=(const Overlay&) = delete;

  uint64_t size() const { return size_; }
  uint64_t original_size() const { return original_->size(); }
  // Copies [offset, offset + n) of the combined archive; false when that runs past the end or a
  // source read fails.
  bool Read(uint64_t offset, void* dst, size_t n) const;
  // Original and appended entries together.
  uint32_t entry_count() const { return uint32_t(entry_offsets_.size()); }
  uint64_t entry_offset(uint32_t i) const { return entry_offsets_[i]; }
  uint64_t entry_size(uint32_t i) const { return entry_sizes_[i]; }
  // If `entry` was built with reserved_size > 0 and a DynamicMemorySource, writes its fixed
  // archive byte offset and current live byte size and returns true.
  bool DynamicEntryInfo(uint32_t entry, uint64_t* out_offset, uint64_t* out_size) const;
  // The replaced entry whose bytes hold `offset`, or -1.
  int ReplacedEntryAt(uint64_t offset) const;
  // The replaced or appended entry whose bytes hold `offset`, or nothing (a retail entry, the header, padding, names).
  std::optional<FirstRead> NotedEntryAt(uint64_t offset) const;

 private:
  Overlay() = default;
  struct Segment {
    uint64_t start = 0;
    uint64_t length = 0;
    const Source* source = nullptr;             // read from a source, or
    uint64_t source_offset = 0;
    const std::vector<uint8_t>* bytes = nullptr;  // copy from memory, or (both null) zeros
    int replaced_entry = -1;
    int appended_entry = -1;  // its archive entry number, for an appended entry
    bool placeholder = false;
    const DynamicMemorySource* dynamic = nullptr;  // padded dynamic source (reserved window)
  };
  const Segment* Find(uint64_t offset) const;

  std::shared_ptr<const Source> original_;
  std::vector<Replacement> replacements_;  // keeps the replacement sources alive
  std::vector<Appended> appended_;         // and the appended ones
  std::shared_ptr<const Source> placeholder_;  // 16 x 0x77, for appended entries with no data
  std::vector<uint8_t> header_;            // [0, entry 0) with the rewritten TOC
  std::vector<uint8_t> names_;             // the name table with its rewritten last words
  std::vector<Segment> segments_;          // in offset order, no gaps
  std::vector<uint64_t> entry_offsets_;
  std::vector<uint64_t> entry_sizes_;
  std::vector<const DynamicMemorySource*> dynamic_by_entry_;
  uint64_t size_ = 0;
};

// The first-read log of one VFS entry (doa4_afs_vfs.cpp keeps one per device and archive): Note returns the replaced
// or appended entry a read at `offset` starts in, the first time only; nothing for anything else. Thread-safe.
class FirstReads {
 public:
  std::optional<FirstRead> Note(const Overlay& overlay, uint64_t offset);

 private:
  std::mutex mutex_;
  std::set<uint32_t> seen_;
};

// The log line's text after "read: ": a replaced entry's label or "?"; "appended" and the label when there is one;
// "appended placeholder".
std::string FirstReadText(const FirstRead& read, const std::map<uint32_t, std::string>& labels);

}  // namespace doa4::afs
