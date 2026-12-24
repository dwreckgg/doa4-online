// The art pack: our own paint and mesh bytes for the costumes that are made on the player's PC from the player's own
// model files. Pack opens a pack and reads its sections; Splice puts a costume file together from the player's file and
// two sections. No SDK, no files; host-tested by tests/host/costume_art_host_test.cpp.
//
// The format, little-endian:
//   Head      "D4ART001", u32 count
//   Table     count times: char name[32] (zero-filled), u32 offset, packed, raw, u8 sha1[20] of the raw bytes
//   Sections  zlib streams of `packed` bytes at `offset`; the top bit of `offset` set (then packed == raw) means stored
//   <slot>.splice (a section's raw bytes): u32 out_size, then ops. An op starts with a u32: the top two bits are its
//     kind, the rest its length in bytes (never 0).
//       0 copy          u32 source_offset
//       1 new bytes     the next `length` bytes of <slot>.bytes
//       2 copy and add  u32 source_offset, u32 stride (1 to 8), u32 add[stride]: word i of the run, big-endian, becomes
//                       word + add[i % stride] (wrapping), big-endian; length and source_offset are multiples of 4
// `raw` and `out_size` are at most 64 MiB. Every number is checked before it is used, and a refusal returns nothing but
// its reason. Accepted, because it can do no harm: sections that overlap, and any bytes after a name's first zero.

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace doa4::costume_art {

using Bytes = std::vector<uint8_t>;

// `why` is written only by a refusal; it must not be null.
class Pack {
 public:
  // Checks the magic, the table and that every section lies inside `file`. `file` must outlive the Pack. Never throws.
  static std::optional<Pack> Open(std::span<const uint8_t> file, std::string* why);
  bool Has(std::string_view name) const;
  // Inflates the section; nullopt + *why when it is missing, when its packed bytes are not exactly one stream of its
  // size, or when its SHA-1 differs or cannot be made. Never throws.
  std::optional<Bytes> Read(std::string_view name, std::string* why) const;

 private:
  struct Section {
    std::string_view name;           // in `file`, as are the two spans
    std::span<const uint8_t> bytes;  // as they stand there: a zlib stream, or the raw bytes when `stored`
    std::span<const uint8_t> sha1;
    uint32_t raw = 0;
    bool stored = false;
  };
  const Section* Find(std::string_view name) const;
  std::vector<Section> sections_;  // by name
};

// Builds a costume file's bytes from the splice sections; textures are not touched here. Never throws.
// It checks bounds, not identity: the caller checks the source's SHA-1 before and the result's after.
std::optional<Bytes> Splice(std::span<const uint8_t> source, std::span<const uint8_t> ops,
                            std::span<const uint8_t> literals, std::string* why);

}  // namespace doa4::costume_art
