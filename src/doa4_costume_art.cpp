// The art pack's reader and the splice. The format is in doa4_costume_art.h. Every size, count and offset below comes
// from a file: it is a uint32_t until it is checked, and sums of two of them are made in 64 bits.
#include "doa4_costume_art.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <utility>

#include "doa4_gamefiles.h"
#include "miniz.h"

namespace doa4::costume_art {

namespace {

constexpr std::string_view kMagic = "D4ART001";
constexpr size_t kHeadBytes = 12;
constexpr size_t kNameBytes = 32;
constexpr size_t kRowBytes = 64;
constexpr uint32_t kStoredBit = 0x80000000u;
constexpr uint32_t kMaxBytes = 64u << 20;  // of a section's raw bytes and of a spliced file

enum Kind : uint32_t { kCopy = 0, kNewBytes = 1, kCopyAndAdd = 2 };
constexpr uint32_t kLengthMask = 0x3FFFFFFFu;
constexpr uint32_t kMaxStride = 8;

std::nullopt_t Refuse(std::string* why, std::string reason) {
  *why = std::move(reason);
  return std::nullopt;
}

// For the catch blocks: the text fits in the string itself, so that this allocates nothing.
std::nullopt_t RefuseNoMemory(std::string* why) { return Refuse(why, "out of memory"); }

uint32_t Le32(std::span<const uint8_t> bytes, size_t at) {
  return uint32_t{bytes[at]} | uint32_t{bytes[at + 1]} << 8 | uint32_t{bytes[at + 2]} << 16 |
         uint32_t{bytes[at + 3]} << 24;
}

uint32_t Be32(std::span<const uint8_t> bytes, size_t at) {
  return uint32_t{bytes[at]} << 24 | uint32_t{bytes[at + 1]} << 16 | uint32_t{bytes[at + 2]} << 8 |
         uint32_t{bytes[at + 3]};
}

bool Inside(uint32_t offset, uint32_t length, size_t size) { return uint64_t{offset} + length <= size; }

std::string Hex(std::span<const uint8_t> bytes) {
  constexpr std::string_view kDigits = "0123456789abcdef";
  std::string out;
  for (const uint8_t b : bytes) {
    out += kDigits[b >> 4];
    out += kDigits[b & 15];
  }
  return out;
}

void Append(Bytes* out, std::span<const uint8_t> run) { out->insert(out->end(), run.begin(), run.end()); }

}  // namespace

std::optional<Pack> Pack::Open(std::span<const uint8_t> file, std::string* why) try {
  if (file.size() < kHeadBytes) return Refuse(why, "the pack ends inside its head");
  if (!std::equal(kMagic.begin(), kMagic.end(), file.begin())) return Refuse(why, "not a costume art pack");
  const uint32_t count = Le32(file, kMagic.size());
  if (kHeadBytes + uint64_t{count} * kRowBytes > file.size()) return Refuse(why, "the pack ends inside its table");

  Pack pack;
  pack.sections_.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    const auto row = file.subspan(kHeadBytes + i * kRowBytes, kRowBytes);
    const auto name = row.first(kNameBytes);
    const auto zero = std::find(name.begin(), name.end(), uint8_t{0});
    if (zero == name.end()) return Refuse(why, "a section name without an end");
    Section s;
    s.name = {reinterpret_cast<const char*>(name.data()), static_cast<size_t>(zero - name.begin())};
    const uint32_t marked_offset = Le32(row, 32);
    const uint32_t offset = marked_offset & ~kStoredBit;
    const uint32_t packed = Le32(row, 36);
    s.stored = marked_offset != offset;
    s.raw = Le32(row, 40);
    s.sha1 = row.subspan(44, 20);
    const std::string which = "section " + std::string(s.name);
    if (s.raw > kMaxBytes) return Refuse(why, which + " is larger than 64 MiB");
    if (s.stored && packed != s.raw) return Refuse(why, which + " is stored, but its two sizes differ");
    if (!Inside(offset, packed, file.size())) return Refuse(why, which + " lies outside the pack");
    s.bytes = file.subspan(offset, packed);
    pack.sections_.push_back(s);
  }

  auto& sections = pack.sections_;
  std::sort(sections.begin(), sections.end(), [](const Section& a, const Section& b) { return a.name < b.name; });
  const auto twice = std::adjacent_find(sections.begin(), sections.end(),
                                        [](const Section& a, const Section& b) { return a.name == b.name; });
  if (twice != sections.end()) return Refuse(why, "two sections are named " + std::string(twice->name));
  return pack;
} catch (const std::exception&) {
  return RefuseNoMemory(why);
}

const Pack::Section* Pack::Find(std::string_view name) const {
  const auto at = std::lower_bound(sections_.begin(), sections_.end(), name,
                                   [](const Section& s, std::string_view wanted) { return s.name < wanted; });
  return at != sections_.end() && at->name == name ? &*at : nullptr;
}

bool Pack::Has(std::string_view name) const { return Find(name) != nullptr; }

std::optional<Bytes> Pack::Read(std::string_view name, std::string* why) const try {
  const Section* s = Find(name);
  if (!s) return Refuse(why, "there is no section " + std::string(name));
  Bytes raw;
  if (s->stored) {
    raw.assign(s->bytes.begin(), s->bytes.end());
  } else {
    raw.resize(s->raw);
    mz_ulong raw_size = s->raw;
    mz_ulong packed_size = static_cast<mz_ulong>(s->bytes.size());
    const int status = mz_uncompress2(raw.data(), &raw_size, s->bytes.data(), &packed_size);
    if (status == MZ_MEM_ERROR) return RefuseNoMemory(why);
    if (status != MZ_OK || raw_size != s->raw) {
      return Refuse(why, "section " + std::string(name) + " does not inflate to its size");
    }
    // packed_size is now what the stream took.
    if (packed_size != s->bytes.size()) {
      return Refuse(why, "section " + std::string(name) + " has bytes after its stream");
    }
  }
  const std::string sha1 = gamefiles::Sha1Hex(raw.data(), raw.size());
  if (sha1.empty()) return Refuse(why, "the SHA-1 of section " + std::string(name) + " could not be made");
  if (sha1 != Hex(s->sha1)) return Refuse(why, "section " + std::string(name) + " has another SHA-1");
  return raw;
} catch (const std::exception&) {
  return RefuseNoMemory(why);
}

std::optional<Bytes> Splice(std::span<const uint8_t> source, std::span<const uint8_t> ops,
                            std::span<const uint8_t> literals, std::string* why) try {
  constexpr const char* kCutShort = "the splice is cut short";
  size_t read = 0;  // bytes of `ops` taken
  size_t used = 0;  // bytes of `literals` taken
  const auto next = [&](uint32_t* number) {
    if (ops.size() - read < 4) return false;
    *number = Le32(ops, read);
    read += 4;
    return true;
  };

  uint32_t out_size = 0;
  if (!next(&out_size)) return Refuse(why, kCutShort);
  if (out_size > kMaxBytes) return Refuse(why, "the spliced file is larger than 64 MiB");
  Bytes out;
  out.reserve(out_size);
  while (read < ops.size()) {
    uint32_t head = 0;
    if (!next(&head)) return Refuse(why, kCutShort);
    const uint32_t kind = head >> 30;
    const uint32_t length = head & kLengthMask;
    if (length == 0) return Refuse(why, "a splice op of length 0");
    if (length > out_size - out.size()) return Refuse(why, "the splice makes more bytes than its size");
    if (kind == kNewBytes) {
      if (length > literals.size() - used) return Refuse(why, "the splice runs out of new bytes");
      Append(&out, literals.subspan(used, length));
      used += length;
      continue;
    }
    if (kind != kCopy && kind != kCopyAndAdd) return Refuse(why, "a splice op of an unknown kind");

    uint32_t offset = 0;
    if (!next(&offset)) return Refuse(why, kCutShort);
    if (!Inside(offset, length, source.size())) return Refuse(why, "a splice op reads outside the source");
    const auto run = source.subspan(offset, length);
    if (kind == kCopy) {
      Append(&out, run);
      continue;
    }

    if (length % 4 != 0 || offset % 4 != 0) return Refuse(why, "a splice add that is not in whole words");
    uint32_t stride = 0;
    if (!next(&stride)) return Refuse(why, kCutShort);
    if (stride < 1 || stride > kMaxStride) return Refuse(why, "a splice stride that is not 1 to 8");
    std::array<uint32_t, kMaxStride> add{};
    for (uint32_t i = 0; i < stride; ++i) {
      if (!next(&add[i])) return Refuse(why, kCutShort);
    }
    for (uint32_t i = 0; i < length / 4; ++i) {
      const uint32_t word = Be32(run, size_t{i} * 4) + add[i % stride];
      for (const int shift : {24, 16, 8, 0}) out.push_back(static_cast<uint8_t>(word >> shift));
    }
  }
  if (out.size() != out_size) return Refuse(why, "the splice makes fewer bytes than its size");
  if (used != literals.size()) return Refuse(why, "the splice leaves new bytes over");
  return out;
} catch (const std::exception&) {
  return RefuseNoMemory(why);
}

}  // namespace doa4::costume_art
