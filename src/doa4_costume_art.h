// The art pack: our own paint and mesh bytes for the costumes that are made on the player's PC from the player's own
// model files. Pack opens a pack and reads its sections; Splice puts a costume file together from the player's file and
// two sections; Make does that and repaints the textures; ReadMoves reads what moves on a costume. No SDK, no files;
// host-tested by tests/host/costume_art_host_test.cpp.
//
// The pack, little-endian:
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
//
// The sections of a costume, whose name is <slot>. Only .bytes and .moves may be missing.
//   paint.tables      one for all: u16 lin[256], hi[256], dark[256][256], u8 srgb[65536], as in PaintTables
//   <slot>.textures   u32 count (1 to 1024), then count records of 224 bytes:
//       0 u32 kind            1 paint, 2 table (both DXT1), 3 smoke, 4 trail (both DXT5)
//       4 u32 out_offset      of the texture in the finished file
//       8 u32 source_file     of the old texture: 0 body, 1 metal
//      12 u32 source_offset   of the old texture in that file
//      16 u16 w, h            texels: multiples of 128 up to 1024; smoke 128 x 128, trail 256 x 256
//      20 u32 cell            smoke: the frame on the sheets, below 30
//      24 u8  set_colour[3]   smoke: the cloud's r, g, b
//      27 u8  times_alpha     trail: 0 or 1
//      28 u32 0
//      32 char layer[6][32]   zero-filled section names; a number or name that a kind does not use is 0
//   layers            pictures are PNGs of 8 bits a channel, r g b or grey; raw ones are rows of r, g, b
//       paint  colour (r g b), wear, soft: each w x h
//       table  raw, 256 rows, by the old texel's largest channel
//       smoke  c (r g b), t, m: sheets of 1024 x 512, frames of 128 x 128, eight a row
//       trail  raw, 256 rows of lut0 and 256 of lut1; pick, c (r g b), t, p, m: each 256 x 256
//   <slot>.moves      a head, the hat's vertices, the glowing meshes; "buffer" is the number of a vertex buffer
//       0 u32 vertices of the hat (up to 65535, 0: no hat), head_buffer, twin_buffer; f32 twin_offset[3]
//      24 u32 glowing meshes (up to 1024), first_present (up to 65535, 0xFFFFFFFF: none)
//      32 f32 rest[8] for each vertex, then for each mesh u32 buffer, group (0 to 3), vertices (1 to 65535) and that
//         many u32 0xFFRRGGBB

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

// The pack built into this program, opened once; nullptr + *why when it is damaged. Any thread may call it.
const Pack* BuiltIn(std::string* why);

// spartan_santa, spartan_tree, spartan_sweater, spartan_nutcracker, alpha_santa, alpha_candy_cane, alpha_evergreen,
// alpha_snow_queen, alpha_tree_lights, alpha_rudolph.
bool IsArtSlot(std::string_view slot);

// The finished costume file. body: entry 30 (Spartan) or 22 (Alpha) of the player's chrthree.afs; metal: entry 34 for a
// Spartan, empty for an Alpha. Never throws; never gives a file that is only partly made.
// It checks bounds, not identity: that body and metal are the files the pack was made for, and that the result is the
// costume, is for the caller to check, by their SHA-1s. Other files of the same size give a wrong file, not a refusal.
std::optional<Bytes> Make(const Pack& pack, std::string_view slot, std::span<const uint8_t> body,
                          std::span<const uint8_t> metal, std::string* why);

// What moves on a costume. A buffer is counted from 0 among the vertex buffers of the finished file: whoever uses the
// number on a loaded model checks there that the buffer exists and has the size that belongs to the vertices.
struct HatShape {
  uint32_t head_buffer = 0, twin_buffer = 0;  // twin: the same hat on the low-detail model
  float twin_offset[3] = {};                  // metres, from a vertex of the head's hat to the twin's
  std::vector<float> rest;                    // 8 floats a vertex, as in the finished file: x, y, z, then five others
};
struct GlowMesh {
  uint32_t buffer = 0, group = 0;  // groups 0, 1, 2 blink in turn; 3 is the star
  std::vector<uint32_t> full;      // 0xFFRRGGBB a vertex; the finished file holds black
};
struct MoveData {
  std::optional<HatShape> hat;
  std::vector<GlowMesh> glow;
  int first_present = -1;  // an object number; the next three are presents too
};

// A costume of which nothing moves gives an empty MoveData. Never throws.
std::optional<MoveData> ReadMoves(const Pack& pack, std::string_view slot, std::string* why);

}  // namespace doa4::costume_art
