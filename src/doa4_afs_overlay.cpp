// The combined archive. See doa4_afs_overlay.h.

#include "doa4_afs_overlay.h"

#include <algorithm>
#include <cstring>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#endif

namespace doa4::afs {

namespace {

uint64_t Align(uint64_t v) { return (v + kSector - 1) / kSector * kSector; }

uint32_t Get32(const uint8_t* p) {
  return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

void Put32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i));
}

}  // namespace

bool MemorySource::Read(uint64_t offset, void* dst, size_t n) const {
  if (offset > bytes_.size() || n > bytes_.size() - offset) return false;
  if (n) std::memcpy(dst, bytes_.data() + offset, n);
  return true;
}

DynamicMemorySource::DynamicMemorySource(std::vector<uint8_t> bytes)
    : bytes_(std::make_shared<const std::vector<uint8_t>>(std::move(bytes))) {}

uint64_t DynamicMemorySource::size() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return bytes_ ? bytes_->size() : 0;
}

std::shared_ptr<const std::vector<uint8_t>> DynamicMemorySource::Snapshot() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return bytes_;
}

bool DynamicMemorySource::Read(uint64_t offset, void* dst, size_t n) const {
  const std::shared_ptr<const std::vector<uint8_t>> snap = Snapshot();
  const uint64_t sz = snap ? snap->size() : 0;
  if (offset > sz || n > sz - offset) return false;
  if (n) std::memcpy(dst, snap->data() + offset, n);
  return true;
}

bool DynamicMemorySource::ReadPadded(uint64_t offset, void* dst, size_t n, uint64_t virtual_length) const {
  if (offset > virtual_length || n > virtual_length - offset) return false;
  if (n == 0) return true;
  const std::shared_ptr<const std::vector<uint8_t>> snap = Snapshot();
  const uint64_t sz = snap ? snap->size() : 0;
  auto* out = static_cast<uint8_t*>(dst);
  if (offset >= sz) {
    std::memset(out, 0, n);
    return true;
  }
  const size_t avail = static_cast<size_t>(std::min<uint64_t>(n, sz - offset));
  std::memcpy(out, snap->data() + offset, avail);
  if (avail < n) std::memset(out + avail, 0, n - avail);
  return true;
}

void DynamicMemorySource::Swap(std::vector<uint8_t> new_bytes) {
  SwapShared(std::make_shared<const std::vector<uint8_t>>(std::move(new_bytes)));
}

void DynamicMemorySource::SwapShared(std::shared_ptr<const std::vector<uint8_t>> new_bytes) {
  if (!new_bytes) new_bytes = std::make_shared<const std::vector<uint8_t>>();
  std::lock_guard<std::mutex> lock(mutex_);
  bytes_ = std::move(new_bytes);
}

#if defined(_WIN32)
std::shared_ptr<FileSource> FileSource::Open(const std::filesystem::path& path) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return nullptr;
  LARGE_INTEGER size{};
  if (!GetFileSizeEx(h, &size)) {
    CloseHandle(h);
    return nullptr;
  }
  return std::shared_ptr<FileSource>(new FileSource(h, uint64_t(size.QuadPart)));
}

FileSource::~FileSource() { CloseHandle(static_cast<HANDLE>(handle_)); }

bool FileSource::Read(uint64_t offset, void* dst, size_t n) const {
  if (offset > size_ || n > size_ - offset) return false;
  auto* out = static_cast<uint8_t*>(dst);
  while (n > 0) {
    const DWORD chunk = DWORD(std::min<size_t>(n, size_t(1) << 30));
    OVERLAPPED ov{};
    ov.Offset = DWORD(offset);
    ov.OffsetHigh = DWORD(offset >> 32);
    DWORD got = 0;
    if (!ReadFile(static_cast<HANDLE>(handle_), out, chunk, &got, &ov) || got != chunk) {
      return false;
    }
    out += got;
    offset += got;
    n -= got;
  }
  return true;
}
#else
std::shared_ptr<FileSource> FileSource::Open(const std::filesystem::path& path) {
  const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return nullptr;
  struct stat st;
  if (fstat(fd, &st) != 0) {
    close(fd);
    return nullptr;
  }
  return std::shared_ptr<FileSource>(new FileSource(fd, uint64_t(st.st_size)));
}

FileSource::~FileSource() { close(fd_); }

bool FileSource::Read(uint64_t offset, void* dst, size_t n) const {
  if (offset > size_ || n > size_ - offset) return false;
  auto* out = static_cast<uint8_t*>(dst);
  while (n > 0) {
    const ssize_t got = pread(fd_, out, n, off_t(offset));
    if (got < 0 && errno == EINTR) continue;
    if (got <= 0) return false;
    out += got;
    offset += uint64_t(got);
    n -= size_t(got);
  }
  return true;
}
#endif

std::optional<Toc> ReadToc(const Source& archive, std::string* error) {
  auto fail = [&](const std::string& why) -> std::optional<Toc> {
    if (error) *error = why;
    return std::nullopt;
  };
  uint8_t head[8];
  if (archive.size() < 16 || !archive.Read(0, head, 8)) return fail("too small to be an AFS archive");
  if (std::memcmp(head, "AFS\0", 4) != 0) return fail("not an AFS archive");
  const uint32_t n = Get32(head + 4);
  if (n == 0 || n > 0x10000) return fail("bad entry count " + std::to_string(n));
  std::vector<uint8_t> tab(8 * size_t(n) + 8);
  if (!archive.Read(8, tab.data(), tab.size())) return fail("the TOC runs past the end");
  Toc toc;
  toc.count = n;
  for (uint32_t i = 0; i < n; ++i) {
    toc.offsets.push_back(Get32(&tab[8 * size_t(i)]));
    toc.sizes.push_back(Get32(&tab[8 * size_t(i) + 4]));
    if (uint64_t(toc.offsets[i]) + toc.sizes[i] > archive.size()) {
      return fail("entry " + std::to_string(i) + " runs past the end");
    }
  }
  toc.names_offset = Get32(&tab[8 * size_t(n)]);
  toc.names_size = Get32(&tab[8 * size_t(n) + 4]);
  if (uint64_t(toc.names_offset) + toc.names_size > archive.size()) {
    return fail("the name table runs past the end");
  }
  if (toc.offsets[0] < 8 + 8 * uint64_t(n) + 8) return fail("entry 0 overlaps the TOC");
  return toc;
}

std::shared_ptr<const Overlay> Overlay::Build(std::shared_ptr<const Source> original,
                                              std::vector<Replacement> replacements,
                                              std::string* error) {
  return Build(std::move(original), std::move(replacements), {}, error);
}

std::shared_ptr<const Overlay> Overlay::Build(std::shared_ptr<const Source> original,
                                              std::vector<Replacement> replacements,
                                              std::vector<Appended> appended, std::string* error) {
  auto fail = [&](const std::string& why) -> std::shared_ptr<const Overlay> {
    if (error) *error = why;
    return nullptr;
  };
  if (!original) return fail("no archive");
  std::string toc_error;
  const std::optional<Toc> toc = ReadToc(*original, &toc_error);
  if (!toc) return fail(toc_error);
  const uint32_t n = toc->count;
  if (uint64_t(toc->names_size) != 0x30 * uint64_t(n)) {
    return fail("the name table is not 48 bytes per entry");
  }
  const auto too_big = [](uint64_t size) {
    return " is over " + std::to_string(kEntryLimit - 1) + " bytes (" + std::to_string(size) + " bytes)";
  };
  std::vector<const Source*> by_entry(n, nullptr);
  for (const Replacement& r : replacements) {
    const std::string which = "replacement for entry " + std::to_string(r.entry);
    if (r.entry >= n) return fail(which + " of " + std::to_string(n));
    if (!r.data) return fail(which + " has no data");
    if (by_entry[r.entry]) return fail("entry " + std::to_string(r.entry) + " replaced twice");
    if (r.data->size() == 0) return fail(which + " is empty");
    if (r.data->size() >= kEntryLimit) return fail(which + too_big(r.data->size()));
    by_entry[r.entry] = r.data.get();
  }
  if (uint64_t(n) + appended.size() > kCountLimit) {
    const uint64_t i = uint64_t(kCountLimit) - n;  // the first appended entry past the limit
    return fail("appended entry " + std::to_string(i) + " (archive entry " + std::to_string(n + i) +
                ") is past the " + std::to_string(kCountLimit) + "-entry limit");
  }
  const uint32_t total = n + uint32_t(appended.size());
  std::vector<const Source*> added(appended.size(), nullptr);  // null: the placeholder
  std::vector<const DynamicMemorySource*> dyn_added(appended.size(), nullptr);
  for (size_t i = 0; i < appended.size(); ++i) {
    const std::shared_ptr<const Source>& data = appended[i].data;
    const uint64_t rsv = appended[i].reserved_size;
    const std::string which =
        "appended entry " + std::to_string(i) + " (archive entry " + std::to_string(n + i) + ")";
    if (rsv > 0) {
      if (rsv >= kEntryLimit) return fail(which + " reserved_size" + too_big(rsv));
      const auto* dyn = data ? dynamic_cast<const DynamicMemorySource*>(data.get()) : nullptr;
      if (!dyn) return fail(which + " reserved_size requires a DynamicMemorySource");
      dyn_added[i] = dyn;
    }
    if (!data) continue;
    const uint64_t sz = data->size();
    if (sz == 0) return fail(which + " is empty");
    if (sz >= kEntryLimit) return fail(which + too_big(sz));
    if (rsv > 0 && sz > rsv) return fail(which + " exceeds reserved_size");
    added[i] = data.get();
  }

  std::shared_ptr<Overlay> o(new Overlay());
  o->original_ = original;
  o->replacements_ = std::move(replacements);
  o->appended_ = std::move(appended);
  o->placeholder_ = std::make_shared<MemorySource>(std::vector<uint8_t>(16, 0x77));
  const uint64_t old_first = toc->offsets[0];
  // Entry 0 keeps its offset while the (longer) TOC still ends at or before it.
  const uint64_t toc_end = 8 + 8 * uint64_t(total) + 8;
  const uint64_t first = toc_end <= old_first ? old_first : Align(toc_end);
  o->header_.resize(size_t(old_first));
  if (!original->Read(0, o->header_.data(), o->header_.size())) {
    return fail("cannot read the archive header");
  }
  o->header_.resize(size_t(first), 0);
  o->names_.resize(toc->names_size);
  if (!original->Read(toc->names_offset, o->names_.data(), o->names_.size())) {
    return fail("cannot read the name table");
  }
  o->names_.resize(0x30 * size_t(total), 0);
  for (uint32_t i = n; i < total; ++i) {  // an appended entry's name: c250_<entry number>
    const std::string digits = std::to_string(i);
    const std::string name = "c250_" + std::string(digits.size() < 5 ? 5 - digits.size() : 0, '0') + digits;
    std::memcpy(&o->names_[0x30 * size_t(i)], name.data(), name.size());
  }

  o->dynamic_by_entry_.assign(total, nullptr);
  std::vector<uint32_t> words{total};  // TOC words: count, then offset/size per entry (low 32 bits past 4 GiB)
  uint64_t pos = first;
  for (uint32_t i = 0; i < total; ++i) {
    uint64_t size;
    uint64_t span;
    if (i < n) {
      size = by_entry[i] ? by_entry[i]->size() : toc->sizes[i];
      span = size;
    } else {
      const size_t idx = size_t(i - n);
      size = added[idx] ? added[idx]->size() : o->placeholder_->size();
      const uint64_t rsv = o->appended_[idx].reserved_size;
      span = (dyn_added[idx] && rsv > 0) ? std::max(size, rsv) : size;
      o->dynamic_by_entry_[i] = dyn_added[idx];
    }
    o->entry_offsets_.push_back(pos);
    o->entry_sizes_.push_back(size);
    words.push_back(uint32_t(pos));
    words.push_back(uint32_t(size));
    pos = Align(pos + span);
  }
  const uint64_t names_at = pos;
  const uint32_t names_size = 0x30 * total;
  Put32(&o->header_[4], total);
  for (uint32_t i = 0; i < total; ++i) {
    Put32(&o->header_[8 + 8 * size_t(i)], uint32_t(o->entry_offsets_[i]));
    Put32(&o->header_[12 + 8 * size_t(i)], uint32_t(o->entry_sizes_[i]));
    Put32(&o->names_[0x30 * size_t(i) + 44], words[i]);
  }
  Put32(&o->header_[8 + 8 * size_t(total)], uint32_t(names_at));
  Put32(&o->header_[12 + 8 * size_t(total)], names_size);

  auto add = [&](Segment s) {
    if (s.length) o->segments_.push_back(s);
  };
  add({0, first, nullptr, 0, &o->header_, -1});
  for (uint32_t i = 0; i < total; ++i) {
    const uint64_t start = o->entry_offsets_[i], length = o->entry_sizes_[i];
    if (i >= n) {
      const size_t idx = size_t(i - n);
      const uint64_t rsv = o->appended_[idx].reserved_size;
      if (dyn_added[idx] && rsv > 0) {
        const uint64_t span = Align(std::max(length, rsv));
        add({start, span, nullptr, 0, nullptr, -1, int(i), false, dyn_added[idx]});
        continue;
      }
      add({start, length, added[idx] ? added[idx] : o->placeholder_.get(), 0, nullptr, -1, int(i),
           added[idx] == nullptr});
    } else if (by_entry[i]) {
      add({start, length, by_entry[i], 0, nullptr, int(i)});
    } else {
      add({start, length, original.get(), toc->offsets[i], nullptr, -1});
    }
    add({start + length, Align(start + length) - (start + length), nullptr, 0, nullptr, -1});
  }
  add({names_at, names_size, nullptr, 0, &o->names_, -1});
  const uint64_t names_end = names_at + names_size;
  add({names_end, Align(names_end) - names_end, nullptr, 0, nullptr, -1});
  o->size_ = Align(names_end);
  return o;
}

const Overlay::Segment* Overlay::Find(uint64_t offset) const {
  auto it = std::upper_bound(segments_.begin(), segments_.end(), offset,
                             [](uint64_t v, const Segment& s) { return v < s.start + s.length; });
  return it == segments_.end() ? nullptr : &*it;
}

bool Overlay::Read(uint64_t offset, void* dst, size_t n) const {
  if (offset > size_ || n > size_ - offset) return false;
  auto* out = static_cast<uint8_t*>(dst);
  const Segment* s = n ? Find(offset) : nullptr;
  while (n > 0) {
    if (!s || s == segments_.data() + segments_.size()) return false;
    const uint64_t within = offset - s->start;
    const size_t take = size_t(std::min<uint64_t>(n, s->length - within));
    if (s->dynamic) {
      if (!s->dynamic->ReadPadded(s->source_offset + within, out, take, s->length)) return false;
    } else if (s->source) {
      if (!s->source->Read(s->source_offset + within, out, take)) return false;
    } else if (s->bytes) {
      std::memcpy(out, s->bytes->data() + within, take);
    } else {
      std::memset(out, 0, take);
    }
    out += take;
    offset += take;
    n -= take;
    ++s;
  }
  return true;
}

int Overlay::ReplacedEntryAt(uint64_t offset) const {
  const Segment* s = Find(offset);
  return s ? s->replaced_entry : -1;
}

std::optional<FirstRead> Overlay::NotedEntryAt(uint64_t offset) const {
  const Segment* s = Find(offset);
  if (!s) return std::nullopt;
  if (s->replaced_entry >= 0) return FirstRead{uint32_t(s->replaced_entry), false, false};
  if (s->appended_entry >= 0) return FirstRead{uint32_t(s->appended_entry), true, s->placeholder};
  return std::nullopt;
}

bool Overlay::DynamicEntryInfo(uint32_t entry, uint64_t* out_offset, uint64_t* out_size) const {
  if (entry >= dynamic_by_entry_.size()) return false;
  const DynamicMemorySource* dyn = dynamic_by_entry_[entry];
  if (!dyn) return false;
  if (out_offset) *out_offset = entry_offsets_[entry];
  if (out_size) *out_size = dyn->size();
  return true;
}

std::optional<FirstRead> FirstReads::Note(const Overlay& overlay, uint64_t offset) {
  const std::optional<FirstRead> read = overlay.NotedEntryAt(offset);
  if (!read) return std::nullopt;
  std::lock_guard<std::mutex> lock(mutex_);
  if (!seen_.insert(read->entry).second) return std::nullopt;
  return read;
}

std::string FirstReadText(const FirstRead& read, const std::map<uint32_t, std::string>& labels) {
  const auto it = labels.find(read.entry);
  if (!read.appended) return it == labels.end() ? std::string("?") : it->second;
  if (read.placeholder) return "appended placeholder";
  return it == labels.end() ? std::string("appended") : "appended " + it->second;
}

}  // namespace doa4::afs
