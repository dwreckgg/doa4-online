// The art pack's reader, the splice, and the making of a costume from both. The format is in doa4_costume_art.h. Every
// size, count and offset below comes from a file: it is a uint32_t until it is checked, and sums of two of them are
// made in 64 bits. What becomes of a texel is in doa4_costume_art_texture.cpp.
#include "doa4_costume_art.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <exception>
#include <mutex>
#include <utility>

#include "doa4_achievements.h"
#include "doa4_colourgen.h"
#include "doa4_costume_art_data.h"
#include "doa4_costume_art_texture.h"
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

namespace {

// ---- the textures of a costume ----

constexpr std::array<std::string_view, 10> kSlots = {
    "spartan_santa",    "spartan_tree",     "spartan_sweater",   "spartan_nutcracker", "alpha_santa",
    "alpha_candy_cane", "alpha_evergreen",  "alpha_snow_queen",  "alpha_tree_lights",  "alpha_rudolph"};

enum TextureKind : uint32_t { kPaint = 1, kTable = 2, kSmoke = 3, kTrail = 4 };
constexpr uint32_t kMaxTextures = 1024;
constexpr size_t kTextureBytes = 224;
constexpr size_t kLayers = 6;
constexpr uint32_t kSheetWidth = 1024, kSheetHeight = 512, kFrameSide = 128, kFramesARow = 8, kFrames = 30;
constexpr uint32_t kTrailSide = 256;
constexpr size_t kRowsBytes = 256 * 3;  // a table of 256 colours

// One record of <slot>.textures, checked but for its places in the files.
struct Texture {
  uint32_t kind = 0, out_offset = 0, source_file = 0, source_offset = 0;
  uint32_t w = 0, h = 0, cell = 0;
  uint8_t set_colour[3] = {};
  bool times_alpha = false;
  std::array<std::string_view, kLayers> layers;  // in the section

  bool Dxt1() const { return kind == kPaint || kind == kTable; }
  uint32_t BlockBytes() const { return Dxt1() ? 8 : 16; }
  uint32_t Size() const { return w / 4 * (h / 4) * BlockBytes(); }
};

enum class LayerForm { kNone, kRaw, kColour, kGrey };

constexpr std::array<LayerForm, kLayers> Forms(uint32_t kind) {
  using enum LayerForm;
  switch (kind) {
    case kPaint:  // the paint, wear, soft
    case kSmoke:  // c, t, m
      return {kColour, kGrey, kGrey};
    case kTable:
      return {kRaw};
    default:  // the two tables, pick, c, t, p, m
      return {kRaw, kGrey, kColour, kGrey, kGrey, kGrey};
  }
}

uint32_t Le16(std::span<const uint8_t> bytes, size_t at) { return uint32_t{bytes[at]} | uint32_t{bytes[at + 1]} << 8; }

bool SizeFits(const Texture& t) {
  if (t.kind == kSmoke) return t.w == kFrameSide && t.h == kFrameSide;
  if (t.kind == kTrail) return t.w == kTrailSide && t.h == kTrailSide;
  // Blocks lie in squares of 32 x 32: with whole squares no block lies outside w x h texels.
  const auto side_fits = [](uint32_t side) { return side >= 128 && side <= 1024 && side % 128 == 0; };
  return side_fits(t.w) && side_fits(t.h);
}

std::optional<Texture> ReadTexture(std::span<const uint8_t> row, std::string* why) {
  Texture t;
  t.kind = Le32(row, 0);
  t.out_offset = Le32(row, 4);
  t.source_file = Le32(row, 8);
  t.source_offset = Le32(row, 12);
  t.w = Le16(row, 16);
  t.h = Le16(row, 18);
  t.cell = Le32(row, 20);
  for (size_t i = 0; i < 3; ++i) t.set_colour[i] = row[24 + i];
  t.times_alpha = row[27] == 1;
  if (t.kind < kPaint || t.kind > kTrail) return Refuse(why, "it is of an unknown kind");
  if (t.source_file > 1) return Refuse(why, "it comes from an unknown source file");
  if (!SizeFits(t)) return Refuse(why, "it has a width or height that its kind does not have");
  if (t.cell >= (t.kind == kSmoke ? kFrames : 1)) return Refuse(why, "it wants a frame that is not there");
  if (t.kind != kSmoke && (t.set_colour[0] || t.set_colour[1] || t.set_colour[2])) {
    return Refuse(why, "it has a cloud's colour, but is no smoke");
  }
  if (row[27] > (t.kind == kTrail ? 1 : 0)) return Refuse(why, "it has a times_alpha that its kind does not have");
  if (Le32(row, 28) != 0) return Refuse(why, "it has a number where 0 belongs");

  const auto forms = Forms(t.kind);
  for (size_t i = 0; i < kLayers; ++i) {
    const auto name = row.subspan(32 + i * kNameBytes, kNameBytes);
    const auto zero = std::find(name.begin(), name.end(), uint8_t{0});
    if (zero == name.end()) return Refuse(why, "it has a layer name without an end");
    t.layers[i] = {reinterpret_cast<const char*>(name.data()), static_cast<size_t>(zero - name.begin())};
    if (forms[i] != LayerForm::kNone && t.layers[i].empty()) return Refuse(why, "one of its layers has no name");
    if (forms[i] == LayerForm::kNone && !t.layers[i].empty()) return Refuse(why, "it has one name too many");
  }
  return t;
}

// A layer as the texture step takes it: 3 bytes a texel (kColour), 1 (kGrey), or the section as it stands (kRaw).
std::optional<Bytes> ReadLayer(const Pack& pack, const Texture& t, size_t i, std::string* why) {
  auto section = pack.Read(t.layers[i], why);
  if (!section) return std::nullopt;
  const std::string which = "layer " + std::string(t.layers[i]);
  const LayerForm form = Forms(t.kind)[i];
  if (form == LayerForm::kRaw) {
    const size_t size = t.kind == kTrail ? 2 * kRowsBytes : kRowsBytes;
    if (section->size() != size) return Refuse(why, which + " is not " + std::to_string(size) + " bytes long");
    return section;
  }

  auto picture = achievements::DecodePngRgba(*section);
  if (!picture) return Refuse(why, which + " could not be decoded");
  const uint32_t w = t.kind == kSmoke ? kSheetWidth : t.w, h = t.kind == kSmoke ? kSheetHeight : t.h;
  if (std::cmp_not_equal(picture->width, w) || std::cmp_not_equal(picture->height, h)) {
    return Refuse(why, which + " is not " + std::to_string(w) + " x " + std::to_string(h) + " texels");
  }
  const size_t texels = size_t{w} * h, channels = form == LayerForm::kColour ? 3 : 1;
  Bytes out(texels * channels);
  for (size_t k = 0; k < texels; ++k) {
    for (size_t c = 0; c < channels; ++c) out[k * channels + c] = picture->pixels[k * 4 + c];
  }
  return out;
}

// The layers of one texture. The frames of a smoke set share theirs, so they stay until a texture has others.
struct Layers {
  Texture of;  // kind 0: none yet
  std::array<Bytes, kLayers> bytes;
};

bool ReadLayers(const Pack& pack, const Texture& t, Layers* layers, std::string* why) {
  const Texture& of = layers->of;
  if (of.kind == t.kind && of.w == t.w && of.h == t.h && of.layers == t.layers) return true;
  *layers = {};
  for (size_t i = 0; i < kLayers; ++i) {
    if (t.layers[i].empty()) continue;
    auto bytes = ReadLayer(pack, t, i, why);
    if (!bytes) return false;
    layers->bytes[i] = std::move(*bytes);
  }
  layers->of = t;
  return true;
}

constexpr size_t kTablesBytes = 197632;  // 256 + 256 + 256 * 256 words and 65536 bytes

std::optional<PaintTables> ReadTables(const Pack& pack, std::string* why) {
  const auto section = pack.Read("paint.tables", why);
  if (!section) return std::nullopt;
  if (section->size() != kTablesBytes) {
    return Refuse(why, "paint.tables is not " + std::to_string(kTablesBytes) + " bytes long");
  }
  PaintTables t{};
  size_t at = 0;
  const auto word = [&] {
    at += 2;
    return static_cast<uint16_t>(Le16(*section, at - 2));
  };
  for (uint16_t& v : t.lin) v = word();
  for (uint16_t& v : t.hi) v = word();
  for (auto& row : t.dark) {
    row.resize(256);
    for (uint16_t& v : row) v = word();
  }
  t.srgb.assign(section->begin() + static_cast<ptrdiff_t>(at), section->end());
  return t;
}

// Where a texture has block (bx, by), in bytes from its beginning.
size_t PlaceOf(const Texture& t, uint32_t bx, uint32_t by) {
  const uint32_t bw = t.w / 4;
  return size_t{t.Dxt1() ? colourgen::TiledBlockIndex(bx, by, bw) : TiledIndex16(bx, by, bw)} * t.BlockBytes();
}

// The old texture's texels, 4 bytes each. In the files the two bytes of every 16-bit word are exchanged.
Bytes Decoded(const Texture& t, std::span<const uint8_t> tiled) {
  const uint32_t bw = t.w / 4, bh = t.h / 4, block = t.BlockBytes();
  Bytes blocks(tiled.size());
  size_t to = 0;
  for (uint32_t by = 0; by < bh; ++by) {
    for (uint32_t bx = 0; bx < bw; ++bx) {
      const auto from = tiled.subspan(PlaceOf(t, bx, by), block);
      for (size_t i = 0; i < block; ++i) blocks[to++] = from[i ^ 1];
    }
  }
  Bytes rgba(size_t{t.w} * t.h * 4);
  if (t.Dxt1()) {
    colourgen::DecodeDxt1(blocks.data(), bw, bh, rgba.data());
  } else {
    DecodeDxt5(blocks.data(), bw, bh, rgba.data());
  }
  return rgba;
}

// `picture`: 3 bytes a texel for DXT1, 4 for DXT5.
void Encode(const Texture& t, const Bytes& picture, std::span<uint8_t> tiled) {
  const size_t channels = t.Dxt1() ? 3 : 4;
  for (uint32_t by = 0; by < t.h / 4; ++by) {
    for (uint32_t bx = 0; bx < t.w / 4; ++bx) {
      uint8_t rgb[16 * 3], alpha[16], block[16];
      uint16_t weight[16];
      for (size_t k = 0; k < 16; ++k) {
        const uint8_t* texel = &picture[((by * 4 + k / 4) * t.w + bx * 4 + k % 4) * channels];
        for (size_t c = 0; c < 3; ++c) rgb[3 * k + c] = texel[c];
        alpha[k] = t.Dxt1() ? 0 : texel[3];
        weight[k] = static_cast<uint16_t>(alpha[k] + 1);
      }
      if (t.Dxt1()) {
        EncodeColour(rgb, weight, block);
      } else {
        EncodeAlpha(alpha, block);
        EncodeColour(rgb, weight, block + 8);
      }
      const auto to = tiled.subspan(PlaceOf(t, bx, by), t.BlockBytes());
      for (size_t i = 0; i < to.size(); ++i) to[i ^ 1] = block[i];
    }
  }
}

// Frame `cell` of a sheet.
Bytes Frame(const Bytes& sheet, uint32_t cell, size_t channels) {
  const size_t line = kFrameSide * channels;
  Bytes out;
  out.reserve(line * kFrameSide);
  for (uint32_t y = 0; y < kFrameSide; ++y) {
    const size_t texel = size_t{cell / kFramesARow * kFrameSide + y} * kSheetWidth + cell % kFramesARow * kFrameSide;
    Append(&out, std::span(sheet).subspan(texel * channels, line));
  }
  return out;
}

// The new picture, as Encode takes it.
Bytes Repainted(const Texture& t, Bytes old_rgba, const PaintTables& tables, const std::array<Bytes, kLayers>& layers) {
  const size_t texels = size_t{t.w} * t.h;
  Bytes out(texels * (t.Dxt1() ? 3 : 4));
  switch (t.kind) {
    case kPaint:
      for (size_t k = 0; k < texels; ++k) {  // in place: 3 bytes a texel from here on
        for (size_t c = 0; c < 3; ++c) old_rgba[3 * k + c] = old_rgba[4 * k + c];
      }
      Paint(tables, old_rgba.data(), layers[0].data(), layers[1].data(), layers[2].data(), out.data(), texels);
      break;
    case kTable:
      for (size_t k = 0; k < texels; ++k) {
        const size_t row = std::max({old_rgba[4 * k], old_rgba[4 * k + 1], old_rgba[4 * k + 2]});
        for (size_t c = 0; c < 3; ++c) out[3 * k + c] = layers[0][3 * row + c];
      }
      break;
    case kSmoke: {
      const Bytes c = Frame(layers[0], t.cell, 3);
      const Bytes through = Frame(layers[1], t.cell, 1), least = Frame(layers[2], t.cell, 1);
      Smoke(old_rgba.data(), t.set_colour, {c.data(), through.data(), least.data()}, out.data());
      break;
    }
    default:  // kTrail
      Trail(old_rgba.data(),
            {.lut0 = layers[0].data(),
             .lut1 = layers[0].data() + kRowsBytes,
             .pick = layers[1].data(),
             .c_rgb = layers[2].data(),
             .t = layers[3].data(),
             .p = layers[4].data(),
             .m = layers[5].data(),
             .times_alpha = t.times_alpha},
            out.data());
  }
  return out;
}

std::nullopt_t RefuseSlot(std::string* why, std::string_view slot) {
  return Refuse(why, "there is no costume named " + std::string(slot));
}

}  // namespace

const Pack* BuiltIn(std::string* why) {
  static std::mutex mutex;
  static std::optional<Pack> pack;
  const std::lock_guard lock(mutex);
  if (!pack) pack = Pack::Open(BuiltInBytes(), why);  // a refusal is not kept: it may have been for want of memory
  return pack ? &*pack : nullptr;
}

bool IsArtSlot(std::string_view slot) { return std::find(kSlots.begin(), kSlots.end(), slot) != kSlots.end(); }

std::optional<Bytes> Make(const Pack& pack, std::string_view slot, std::span<const uint8_t> body,
                          std::span<const uint8_t> metal, std::string* why) try {
  if (!IsArtSlot(slot)) return RefuseSlot(why, slot);
  const std::string name(slot);
  std::optional<Bytes> out;
  {
    const auto ops = pack.Read(name + ".splice", why);
    if (!ops) return std::nullopt;
    auto literals = std::optional(Bytes{});
    if (pack.Has(name + ".bytes")) literals = pack.Read(name + ".bytes", why);
    if (!literals) return std::nullopt;
    out = Splice(body, *ops, *literals, why);
    if (!out) return std::nullopt;
  }

  const auto tables = ReadTables(pack, why);
  if (!tables) return std::nullopt;
  const std::string list_name = name + ".textures";
  const auto list = pack.Read(list_name, why);
  if (!list) return std::nullopt;
  if (list->size() < 4) return Refuse(why, list_name + " is cut short");
  const uint32_t count = Le32(*list, 0);
  if (count < 1 || count > kMaxTextures) return Refuse(why, list_name + " has not 1 to 1024 records");
  if (list->size() != 4 + count * kTextureBytes) return Refuse(why, list_name + " is not as long as its count says");

  Layers layers;
  for (uint32_t i = 0; i < count; ++i) {
    const std::string which = "texture " + std::to_string(i) + " of " + name + ": ";
    std::string reason;
    const auto t = ReadTexture(std::span(*list).subspan(4 + i * kTextureBytes, kTextureBytes), &reason);
    if (!t) return Refuse(why, which + reason);
    const auto source = t->source_file == 1 ? metal : body;
    const uint32_t size = t->Size();
    if (!Inside(t->out_offset, size, out->size())) return Refuse(why, which + "it ends outside the finished file");
    if (!Inside(t->source_offset, size, source.size())) return Refuse(why, which + "it ends outside its source file");
    if (!ReadLayers(pack, *t, &layers, &reason)) return Refuse(why, which + reason);
    // From the source, not from `out`: a Spartan's old paint is in `metal`.
    const Bytes picture = Repainted(*t, Decoded(*t, source.subspan(t->source_offset, size)), *tables, layers.bytes);
    Encode(*t, picture, std::span(*out).subspan(t->out_offset, size));
  }
  return out;
} catch (const std::exception&) {
  return RefuseNoMemory(why);
}

std::optional<MoveData> ReadMoves(const Pack& pack, std::string_view slot, std::string* why) try {
  constexpr uint32_t kMaxVertices = 65535, kMaxMeshes = 1024, kMaxObject = 65535, kNoPresent = 0xFFFFFFFFu;
  if (!IsArtSlot(slot)) return RefuseSlot(why, slot);
  const std::string name = std::string(slot) + ".moves";
  MoveData moves;
  if (!pack.Has(name)) return moves;
  const auto section = pack.Read(name, why);
  if (!section) return std::nullopt;

  std::span<const uint8_t> left = *section;
  const auto take = [&left](size_t bytes) {  // empty when there are not so many
    const auto taken = left.first(bytes <= left.size() ? bytes : 0);
    left = left.subspan(taken.size());
    return taken;
  };
  const auto number = [](std::span<const uint8_t> from, size_t at, float* out) {
    *out = std::bit_cast<float>(Le32(from, at));
    return std::isfinite(*out);
  };
  const std::string cut_short = name + " is cut short", not_finite = name + " has a number that is not finite";

  const auto head = take(32);
  if (head.empty()) return Refuse(why, cut_short);
  const uint32_t vertices = Le32(head, 0), meshes = Le32(head, 24), first_present = Le32(head, 28);
  if (vertices > kMaxVertices) return Refuse(why, name + " has a hat of more than 65535 vertices");
  if (meshes > kMaxMeshes) return Refuse(why, name + " has more than 1024 glowing meshes");
  if (first_present != kNoPresent) {
    if (first_present > kMaxObject) return Refuse(why, name + " has a present with a wrong object number");
    moves.first_present = static_cast<int>(first_present);
  }
  HatShape hat;
  hat.head_buffer = Le32(head, 4);
  hat.twin_buffer = Le32(head, 8);
  for (size_t i = 0; i < 3; ++i) {
    if (!number(head, 12 + 4 * i, &hat.twin_offset[i])) return Refuse(why, not_finite);
  }
  if (vertices != 0) {
    const auto rest = take(size_t{vertices} * 32);
    if (rest.empty()) return Refuse(why, cut_short);
    hat.rest.resize(rest.size() / 4);
    for (size_t i = 0; i < hat.rest.size(); ++i) {
      if (!number(rest, 4 * i, &hat.rest[i])) return Refuse(why, not_finite);
    }
    moves.hat = std::move(hat);
  }
  for (uint32_t i = 0; i < meshes; ++i) {
    const auto mesh = take(12);
    if (mesh.empty()) return Refuse(why, cut_short);
    GlowMesh glow{Le32(mesh, 0), Le32(mesh, 4), {}};
    const uint32_t colours = Le32(mesh, 8);
    if (glow.group > 3) return Refuse(why, name + " has a glowing mesh of an unknown group");
    if (colours < 1 || colours > kMaxVertices) {
      return Refuse(why, name + " has a glowing mesh of not 1 to 65535 vertices");
    }
    const auto full = take(size_t{colours} * 4);
    if (full.empty()) return Refuse(why, cut_short);
    glow.full.resize(colours);
    for (size_t k = 0; k < glow.full.size(); ++k) glow.full[k] = Le32(full, 4 * k);
    moves.glow.push_back(std::move(glow));
  }
  if (!left.empty()) return Refuse(why, name + " has bytes left over");
  return moves;
} catch (const std::exception&) {
  return RefuseNoMemory(why);
}

}  // namespace doa4::costume_art
