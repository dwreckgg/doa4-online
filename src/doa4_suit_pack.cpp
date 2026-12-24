// The swimsuit import's shared storage. See doa4_suit_pack.h.

#include "doa4_suit_pack.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>
#else
#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#endif

#include <algorithm>
#include <cstring>
#include <optional>
#include <utility>

#include "doa4_gamefiles.h"

namespace doa4::suits {
namespace {

constexpr char kMagic[] = "D4SPACK1";  // 8 bytes without the terminator
constexpr size_t kMagicSize = 8, kHexSize = 40;
constexpr uint32_t kMaxExtent = uint32_t(1) << 30;

template <class T>
void Put(std::vector<uint8_t>* out, T v) {
  for (size_t i = 0; i < sizeof(T); ++i) out->push_back(uint8_t(uint64_t(v) >> (8 * i)));
}

// Reads little-endian fields; once a field does not fit, ok() is false and every later field is 0.
class Cursor {
 public:
  Cursor(const uint8_t* p, size_t n) : p_(p), left_(n) {}
  template <class T>
  T Get() {
    if (!Has(sizeof(T))) return 0;
    uint64_t v = 0;
    for (size_t i = 0; i < sizeof(T); ++i) v |= uint64_t(p_[i]) << (8 * i);
    Skip(sizeof(T));
    return T(v);
  }
  std::string Text(size_t n) {
    if (!Has(n)) return {};
    std::string s(reinterpret_cast<const char*>(p_), n);
    Skip(n);
    return s;
  }
  bool Has(size_t n) {
    if (n > left_) ok_ = false;
    return ok_;
  }
  bool ok() const { return ok_; }
  size_t left() const { return left_; }

 private:
  void Skip(size_t n) {
    p_ += n;
    left_ -= n;
  }
  const uint8_t* p_;
  size_t left_;
  bool ok_ = true;
};

int HexValue(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

std::optional<std::array<uint8_t, 20>> Digest20(const uint8_t* data, size_t size) {
  const std::string hex = gamefiles::Sha1Hex(data, size);
  if (hex.size() != kHexSize) return std::nullopt;  // the system's hash failed
  std::array<uint8_t, 20> d{};
  for (size_t i = 0; i < d.size(); ++i) d[i] = uint8_t(HexValue(hex[2 * i]) * 16 + HexValue(hex[2 * i + 1]));
  return d;
}

std::string LastError() {
#if defined(_WIN32)
  return "Windows error " + std::to_string(GetLastError());
#else
  return std::string(std::strerror(errno));
#endif
}

void Append(std::vector<PackExtent>* extents, uint64_t offset, uint32_t length) {
  if (!extents->empty()) {
    PackExtent& last = extents->back();
    if (last.offset + last.length == offset && last.length <= kMaxExtent - length) {
      last.length += length;
      return;
    }
  }
  extents->push_back({offset, length});
}

}  // namespace

std::string PackPartName(uint64_t part) { return part == 0 ? kPackName : std::string(kPackName) + "." + std::to_string(part); }

// ---- reading -----------------------------------------------------------------------------------------------------

class PackedSource final : public afs::Source {
 public:
  PackedSource(std::shared_ptr<const SuitPack> pack, const SuitPack::Entry* entry) : pack_(std::move(pack)), entry_(entry) {}
  uint64_t size() const override { return entry_->size; }
  bool Read(uint64_t offset, void* dst, size_t n) const override {
    if (offset > entry_->size || n > entry_->size - offset) return false;
    if (n == 0) return true;
    const std::vector<uint64_t>& starts = entry_->starts;
    size_t i = size_t(std::upper_bound(starts.begin(), starts.end(), offset) - starts.begin()) - 1;  // starts[0] is 0
    auto* out = static_cast<uint8_t*>(dst);
    while (n > 0) {
      const PackExtent& e = entry_->extents[i];
      const uint64_t skip = offset - starts[i];
      const size_t take = size_t(std::min<uint64_t>(n, e.length - skip));
      if (!pack_->ReadPack(e.offset + skip, out, take)) return false;
      out += take;
      offset += take;
      n -= take;
      ++i;
    }
    return true;
  }

 private:
  std::shared_ptr<const SuitPack> pack_;  // keeps the open parts and the entry alive
  const SuitPack::Entry* entry_;
};

bool SuitPack::ReadPack(uint64_t offset, uint8_t* dst, size_t n) const {
  while (n > 0) {
    const uint64_t in_part = offset % part_size_;
    const size_t take = size_t(std::min<uint64_t>(n, part_size_ - in_part));
    if (!parts_[size_t(offset / part_size_)]->Read(in_part, dst, take)) return false;
    dst += take;
    offset += take;
    n -= take;
  }
  return true;
}

std::shared_ptr<const SuitPack> SuitPack::Open(const std::filesystem::path& folder, std::string* why) {
  why->clear();
  const std::string index = kPackIndexName;
  std::error_code ec;
  if (std::filesystem::status(folder / index, ec).type() == std::filesystem::file_type::not_found) return nullptr;
  const auto fail = [&](const std::string& what) {
    *why = what;
    return nullptr;
  };
  std::vector<uint8_t> bytes;
  {
    const std::shared_ptr<afs::FileSource> file = afs::FileSource::Open(folder / index);
    if (!file) return fail(index + " is in use or unreadable");
    if (file->size() > kPackIndexLimit || file->size() < kMagicSize + kHexSize) return fail(index + " is damaged (its size)");
    bytes.resize(size_t(file->size()));
    if (!file->Read(0, bytes.data(), bytes.size())) return fail(index + " is unreadable");
  }
  const size_t body = bytes.size() - kHexSize;
  if (std::memcmp(bytes.data(), kMagic, kMagicSize) != 0) return fail(index + " is not of a version this game reads");
  if (gamefiles::Sha1Hex(bytes.data(), body) != std::string(bytes.begin() + ptrdiff_t(body), bytes.end())) {
    return fail(index + " is damaged (its checksum)");
  }
  Cursor in(bytes.data() + kMagicSize, body - kMagicSize);
  auto pack = std::make_shared<SuitPack>();
  const uint64_t pack_size = in.Get<uint64_t>();
  const uint32_t part_size = pack->part_size_ = in.Get<uint32_t>();
  if (part_size == 0 || pack_size > kPackPartLimit * part_size) return fail(index + " is damaged (its part size)");
  const uint32_t count = in.Get<uint32_t>();
  for (uint32_t f = 0; f < count && in.ok(); ++f) {
    const std::string file_name = in.Text(in.Get<uint16_t>());
    Entry e;
    e.size = in.Get<uint64_t>();
    const uint32_t extents = in.Get<uint32_t>();
    if (!in.ok() || extents > in.left() / 12) return fail(index + " is damaged (it ends early)");
    e.extents.reserve(extents);
    e.starts.reserve(extents);
    uint64_t at = 0;
    for (uint32_t i = 0; i < extents; ++i) {
      PackExtent x;
      x.offset = in.Get<uint64_t>();
      x.length = in.Get<uint32_t>();
      if (x.length == 0 || x.offset > pack_size || x.length > pack_size - x.offset) {
        return fail(index + " is damaged (" + file_name + " points outside the pack)");
      }
      e.starts.push_back(at);
      e.extents.push_back(x);
      at += x.length;
    }
    if (at != e.size) return fail(index + " is damaged (" + file_name + "'s size)");
    if (file_name.empty() || !pack->files_.emplace(file_name, std::move(e)).second) {
      return fail(index + " is damaged (a file name)");
    }
  }
  if (!in.ok() || in.left() != 0) return fail(index + " is damaged (its length)");
  for (uint64_t at = 0; at == 0 || at < pack_size; at += part_size) {
    const std::string name = PackPartName(at / part_size);
    const uint64_t want = std::min<uint64_t>(part_size, pack_size - at);
    std::shared_ptr<const afs::Source> part = afs::FileSource::Open(folder / name);
    if (!part) return fail(name + " is missing or in use");
    if (part->size() != want) {
      return fail(name + " is " + std::to_string(part->size()) + " bytes, the index says " + std::to_string(want));
    }
    pack->parts_.push_back(std::move(part));
  }
  return pack;
}

std::shared_ptr<const afs::Source> SuitPack::Find(std::string_view name) const {
  const auto it = files_.find(name);
  if (it == files_.end()) return nullptr;
  return std::make_shared<PackedSource>(shared_from_this(), &it->second);
}

// ---- writing -----------------------------------------------------------------------------------------------------

size_t SuitPackWriter::DigestHash::operator()(const Digest& d) const {
  size_t h = 0;
  std::memcpy(&h, d.data(), sizeof h);
  return h;
}

SuitPackWriter::~SuitPackWriter() { CloseHandleOnly(); }

void SuitPackWriter::CloseHandleOnly() {
  if (!open_) return;
  open_ = false;
#if defined(_WIN32)
  CloseHandle(static_cast<HANDLE>(handle_));
  handle_ = nullptr;
#else
  close(fd_);
  fd_ = -1;
#endif
}

bool SuitPackWriter::OpenPart(std::string* why) {
  const std::string name = PackPartName(parts_);
  const std::filesystem::path path = folder_ / name;
#if defined(_WIN32)
  const HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  const bool made = h != INVALID_HANDLE_VALUE;
  if (made) handle_ = h;
#else
  fd_ = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  const bool made = fd_ >= 0;
#endif
  if (!made) {
    *why = "cannot create " + name + ": " + LastError();
    return false;
  }
  open_ = true;
  ++parts_;
  part_used_ = 0;
  return true;
}

bool SuitPackWriter::FlushPart(std::string* why) {
#if defined(_WIN32)
  const bool flushed = FlushFileBuffers(static_cast<HANDLE>(handle_)) != 0;
#else
  const bool flushed = fsync(fd_) == 0;
#endif
  if (!flushed) *why = "cannot write " + PackPartName(parts_ - 1) + ": " + LastError();
  return flushed;
}

bool SuitPackWriter::Create(const std::filesystem::path& folder, std::string* why, uint32_t part_size) {
  std::lock_guard<std::mutex> lk(mu_);
  CloseHandleOnly();
  folder_ = folder;
  part_size_ = part_size;
  parts_ = 0;
  broken_ = false;
  size_ = 0;
  blocks_.clear();
  files_.clear();
  return OpenPart(why);
}

bool SuitPackWriter::Write(const uint8_t* data, size_t size, std::string* why) {
  while (size > 0) {
    if (part_used_ == part_size_) {
      if (!FlushPart(why)) return false;
      CloseHandleOnly();
      if (!OpenPart(why)) return false;
    }
    const size_t room = std::min<size_t>(size, part_size_ - part_used_);
#if defined(_WIN32)
    const DWORD want = DWORD(std::min<size_t>(room, size_t(1) << 20));
    DWORD put = 0;
    if (!WriteFile(static_cast<HANDLE>(handle_), data, want, &put, nullptr) || put != want) {
#else
    const ssize_t put = write(fd_, data, room);
    if (put < 0 && errno == EINTR) continue;
    if (put <= 0) {
#endif
      *why = "cannot write " + PackPartName(parts_ - 1) + ": " + LastError();
      return false;
    }
    data += put;
    size -= size_t(put);
    part_used_ += uint32_t(put);
  }
  return true;
}

bool SuitPackWriter::Add(std::string_view name, const uint8_t* data, size_t size, std::string* why) {
  // The hashing is outside the lock: it is most of the work, and the importer's workers call this side by side.
  std::vector<Digest> digests;
  digests.reserve(size / kPackBlock + 1);
  for (size_t at = 0; at < size; at += kPackBlock) {
    const std::optional<Digest> d = Digest20(data + at, std::min(kPackBlock, size - at));
    if (!d) {
      *why = std::string("cannot hash ") + std::string(name);
      return false;
    }
    digests.push_back(*d);
  }
  std::lock_guard<std::mutex> lk(mu_);
  if (!open_ || broken_) {
    *why = std::string(kPackName) + " is not open for writing";
    return false;
  }
  if (name.empty() || name.size() > 0xFFFF || files_.find(name) != files_.end()) {
    *why = std::string(kPackName) + " cannot take a file named '" + std::string(name) + "'";
    return false;
  }
  broken_ = true;  // until the end: from here blocks_ names blocks that are not in the pack yet
  File file;
  file.size = size;
  std::vector<uint8_t> fresh;  // the blocks the pack does not hold, written in one go
  for (size_t i = 0; i < digests.size(); ++i) {
    const size_t at = i * kPackBlock, n = std::min(kPackBlock, size - at);
    const auto [it, added] = blocks_.try_emplace(digests[i], size_ + fresh.size());
    if (added) fresh.insert(fresh.end(), data + at, data + at + n);
    Append(&file.extents, it->second, uint32_t(n));
  }
  const bool interrupted = std::exchange(interrupt_next_, false);
  if (!Write(fresh.data(), interrupted ? fresh.size() / 2 : fresh.size(), why) || interrupted) {
    if (interrupted) *why = "interrupted";
    return false;
  }
  size_ += fresh.size();
  files_.emplace(std::string(name), std::move(file));
  broken_ = false;
  return true;
}

bool SuitPackWriter::Close(std::string* why) {
  std::lock_guard<std::mutex> lk(mu_);
  if (!open_ || broken_) {
    CloseHandleOnly();
    *why = std::string(kPackName) + " is not complete";
    return false;
  }
  const bool flushed = FlushPart(why);
  CloseHandleOnly();
  return flushed;
}

void SuitPackWriter::Abandon() {
  std::lock_guard<std::mutex> lk(mu_);
  CloseHandleOnly();
}

uint64_t SuitPackWriter::pack_size() const {
  std::lock_guard<std::mutex> lk(mu_);
  return size_;
}

uint64_t SuitPackWriter::part_count() const {
  std::lock_guard<std::mutex> lk(mu_);
  return parts_;
}

uint64_t SuitPackWriter::Compress(const std::function<bool()>& stop, std::string* why) const {
  const uint64_t count = part_count();
  for (uint64_t i = 0; i < count; ++i) {
    if (stop() || !CompressOnDisk(folder_ / PackPartName(i), why)) return i;
  }
  return count;
}

std::vector<uint8_t> SuitPackWriter::Index() const {
  std::lock_guard<std::mutex> lk(mu_);
  std::vector<uint8_t> out(kMagic, kMagic + kMagicSize);
  Put<uint64_t>(&out, size_);
  Put<uint32_t>(&out, part_size_);
  Put<uint32_t>(&out, uint32_t(files_.size()));
  for (const auto& [name, f] : files_) {
    Put<uint16_t>(&out, uint16_t(name.size()));
    out.insert(out.end(), name.begin(), name.end());
    Put<uint64_t>(&out, f.size);
    Put<uint32_t>(&out, uint32_t(f.extents.size()));
    for (const PackExtent& e : f.extents) {
      Put<uint64_t>(&out, e.offset);
      Put<uint32_t>(&out, e.length);
    }
  }
  const std::string sha = gamefiles::Sha1Hex(out.data(), out.size());
  out.insert(out.end(), sha.begin(), sha.end());
  return out;
}

// ---- the disk's own compression ----------------------------------------------------------------------------------

bool CompressOnDisk(const std::filesystem::path& file, std::string* why) {
#if defined(_WIN32)
  const HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    *why = "cannot open it: " + LastError();
    return false;
  }
  struct {
    WOF_EXTERNAL_INFO wof;
    FILE_PROVIDER_EXTERNAL_INFO_V1 file;
  } request{};
  request.wof.Version = WOF_CURRENT_VERSION;
  request.wof.Provider = WOF_PROVIDER_FILE;
  request.file.Version = FILE_PROVIDER_CURRENT_VERSION;
  request.file.Algorithm = FILE_PROVIDER_COMPRESSION_LZX;
  DWORD got = 0;
  const bool ok = DeviceIoControl(h, FSCTL_SET_EXTERNAL_BACKING, &request, sizeof request, nullptr, 0, &got, nullptr) != 0;
  if (!ok) *why = LastError();
  CloseHandle(h);
  return ok;
#else
  (void)file;
  *why = "this system cannot";
  return false;
#endif
}

}  // namespace doa4::suits
