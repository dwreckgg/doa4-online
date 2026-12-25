// Colour generator (DOA4 Online 0.3.8): makes colour costume files on the player's PC from the player's own game
// files. A made file is used only when its SHA-1 equals the value compiled into the slot table, so every function here
// must give the same bytes on every PC: the sources are built under the converter's floating-point rules
// (doa4_suitconv_fp.h, CMakeLists.txt DOA4_COLOURGEN_SOURCES) and call no C runtime maths function.
//
// Alpha-152 effect recolour: the two RGB565 colour endpoints of every DXT5 block of textures 0..120 of the effect
// texture file get a new hue; alpha blocks, index bits and everything else in the file keep their bytes.
// Alpha-152 teleport light (doa4_colourgen_light.cpp): the same recolour on the DXT1 light textures of efc0.tpr.
// Spartan-458 armour repaint (doa4_colourgen_spartan.cpp, with the DXT1 codec and tiling of doa4_colourgen_dxt.cpp):
// see the second half of this header.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace doa4::colourgen {

using Bytes = std::vector<uint8_t>;

// hue: degrees; spread: how much of each colour's own hue distance from 0.5 is kept; sat: saturation factor (the
// result is clamped at 1.0 from above only).
struct AlphaRecipe {
  double hue, spread, sat;
};
inline constexpr AlphaRecipe kAlphaRed{352.0, 0.3, 1.2}, kAlphaBlue{238.0, 0.3, 1.2}, kAlphaLilac{256.0, 0.3, 1.1};
inline constexpr AlphaRecipe kAlphaLightBlue{212.0, 0.3, 1.0}, kAlphaFallenAngel{275.0, 0.3, 1.25};

// One RGB565 word recoloured: to HSV (doubles), h' = (hue / 360 + (h - 0.5) * spread) mod 1, s' = min(1, s * sat),
// back to RGB, each channel rounded half to even. Defined for recipes with 0 <= hue <= 360, -1 <= spread <= 1 and
// 0 <= sat < infinity (MakeAlpha refuses others). The caller runs it under the converter's floating-point control word
// (num::RunUnderConvertEnv; MakeAlpha does).
uint16_t AlphaRecolour565(uint16_t c, const AlphaRecipe& r);

// Textures 0..120 of the 144 (all DXT5, tiled, 16-bit swapped, no mip address, sizes multiples of 128): the two endpoint
// words at +8 and +10 of every 16-byte block. Anything else in the file is copied. nullopt + *why on any other layout.
// why may be null. Nothing is thrown: a malformed file, an exception of the reader or a recipe outside the domain
// above gives nullopt and the reason.
std::optional<Bytes> MakeAlpha(std::span<const uint8_t> source, const AlphaRecipe& r, std::string* why);

// The domain above: 0 <= hue <= 360, -1 <= spread <= 1, 0 <= sat < infinity (NaN fails). MakeAlpha and
// RecolourLightDxt1 refuse a recipe outside it.
bool AlphaRecipeInDomain(const AlphaRecipe& r);

// The Alpha recipe of a colour slot's name: "alpha_red" -> kAlphaRed, "alpha_blue" -> kAlphaBlue, "alpha_lilac" ->
// kAlphaLilac, "alpha_light_blue" -> kAlphaLightBlue, "alpha_fallen_angel" -> kAlphaFallenAngel; any other name (matched
// exactly) -> nullopt.
std::optional<AlphaRecipe> AlphaRecipeFor(std::string_view slot);

// Alpha-152's teleport light (doa4_colourgen_light.cpp): the two DXT1 textures of the shared effect file efc0.tpr
// recoloured with an Alpha recipe. `blocks` holds 8-byte DXT1 blocks in the file's byte order: the endpoint words c0
// and c1 big-endian at +0 and +2, the index bytes at +4..+7. Per block: n0, n1 = AlphaRecolour565 of c0, c1; the block
// is four-colour when c0 > c1. A four-colour block whose n0 == n1 gets n0 += 1 when n0's blue field is below 31, then
// n1 -= 1 if the two are still equal. When (n0 > n1) differs from the block's mode the two are swapped and every 2-bit
// index remapped (four-colour: p ^ 1; three-colour: p ^ 1 for p < 2, 2 and 3 kept). False, and nothing written, when
// the size is not a multiple of 8 or the recipe is outside AlphaRecipeInDomain. Works in place under the converter's
// floating-point control word (num::RunUnderConvertEnv), so any thread may call it; callers pass a copy of the game's
// bytes, never the source.
bool RecolourLightDxt1(std::span<uint8_t> blocks, const AlphaRecipe& r);

// ---------------------------------------------------------------- Spartan-458 armour repaint
// Twelve paint textures of a Spartan costume file (DXT1, tiled, 16-bit swapped) are decoded, every texel repainted
// (the armour colour node group: shadow part, scratch part, mix with the paint, then hue / saturation / value), and
// encoded again. colour: the armour colour as sRGB bytes; vref: the costume's median linear paint value.
struct SpartanRecipe {
  uint8_t colour[3];
  double amount, hue_shift, saturation, brightness, vref;
};
inline constexpr SpartanRecipe kH3Pink{{0xFF, 0x8F, 0xEC}, 1.0, 0.0, 1.0, 1.4266, 0.41254261348390375};
inline constexpr SpartanRecipe kH3Orchid{{0x76, 0x60, 0xAA}, 1.0, 0.0, 1.0, 1.0, 0.6104955708078648};
inline constexpr SpartanRecipe kH2Orange{{0xAB, 0x6D, 0x2D}, 1.0, 0.0, 1.0, 1.0, 0.2704977910130658};
inline constexpr SpartanRecipe kH2Cyan{{0x24, 0x69, 0x69}, 1.0, 0.0, 1.0, 1.0, 0.05780543019106723};
// The texture numbers (k-th TX2D resource) of the paint textures, in the order MakeSpartan writes them.
inline constexpr int kPaintTextures[12] = {11, 22, 27, 31, 36, 42, 46, 52, 61, 63, 67, 69};

// Repaints `pixels` sRGB pixels (3 bytes each, r g b) from srgb_in to srgb_out (the two may be the same buffer). Defined
// for recipes with no NaN, -1 <= hue_shift <= 0, 0 < vref < 1, 0 <= saturation < inf, 0 <= brightness < inf and a
// finite amount (clamped to 0..1); it cannot refuse, MakeSpartan enforces that domain. The caller runs it under the
// converter's floating-point control word (num::RunUnderConvertEnv; MakeSpartan does).
void Repaint(const SpartanRecipe& r, const uint8_t* srgb_in, uint8_t* srgb_out, size_t pixels);

// One DXT1 endpoint (r, g, b as 0..255 floats) to its RGB565 word: each channel (e * steps) / 255 in float, rounded half
// to even, clipped to the field. The caller runs it under the converter's control word.
uint16_t Quant565(const float e[3]);

// bw x bh little-endian DXT1 blocks (8 bytes: c0, c1, index word; row-major) to (4 * bw) x (4 * bh) RGBA pixels,
// row-major, 4 bytes each, with the decoder's integer palette (index 3 of a block with c0 <= c1: black, alpha 0).
void DecodeDxt1(const uint8_t* blocks_le, uint32_t bw, uint32_t bh, uint8_t* rgba);

// w x h RGB pixels (row-major, 3 bytes each; w and h multiples of 4) to (w / 4) x (h / 4) opaque DXT1 blocks,
// little-endian, row-major: every block has c0 > c1, or c0 == c1 with every index 0. The caller runs it under the
// converter's control word.
void EncodeDxt1(const uint8_t* rgb, uint32_t w, uint32_t h, uint8_t* blocks_le);

// The Xbox 360 tiled position of block (bx, by) in a grid bw blocks wide, for 8-byte blocks.
uint32_t TiledBlockIndex(uint32_t bx, uint32_t by, uint32_t bw);

// A copy of the source in which only the data of the twelve paint textures differs: each is decoded from the source,
// repainted, encoded and written back at its own range, in kPaintTextures order. nullopt + *why (why may be null) when
// the file has fewer than 70 textures, a paint texture is not one-level tiled 16-bit-swapped DXT1 with a block grid a
// multiple of 32 inside the file, or holds a transparent texel, or the recipe is outside Repaint's domain. Nothing is
// thrown.
std::optional<Bytes> MakeSpartan(std::span<const uint8_t> source, const SpartanRecipe& r, std::string* why);

// The recipe table by slot name ("alpha_red", "alpha_blue", "alpha_lilac", "alpha_light_blue", "alpha_fallen_angel",
// "spartan_h3_pink", "spartan_h3_orchid", "spartan_h2_orange", "spartan_h2_cyan"): MakeAlpha or MakeSpartan with that
// recipe. nullopt + *why for an unknown name (names are matched exactly) or when the maker refuses the source.
std::optional<Bytes> Make(std::string_view slot, std::span<const uint8_t> source, std::string* why);

// The retail file each slot is made from: its global file number, its entry in chrthree.afs, and the size and
// SHA-1 the entry has on the supported disc. The art costumes (doa4_costume_art.h) are in the table too: Spartan's have
// a second source, the metal under the paint (0 and nullptr for a slot without one). A source that differs is not
// passed to the maker.
struct SourceDef {
  const char* slot;
  uint16_t file;
  uint32_t afs_entry;
  uint64_t size;
  const char* sha1;
  uint16_t metal_file;
  uint32_t metal_entry;
  uint64_t metal_size;
  const char* metal_sha1;
};
inline constexpr SourceDef kSources[19] = {
    {"alpha_red", 427, 22, 3758080, "b2d94ab7b1da6d4ccdf0e136140d58216639a209", 0, 0, 0, nullptr},
    {"alpha_blue", 427, 22, 3758080, "b2d94ab7b1da6d4ccdf0e136140d58216639a209", 0, 0, 0, nullptr},
    {"alpha_lilac", 427, 22, 3758080, "b2d94ab7b1da6d4ccdf0e136140d58216639a209", 0, 0, 0, nullptr},
    {"spartan_h3_pink", 439, 34, 18741248, "2f8b20c08c23ec96635bbc10d042c77260e27062", 0, 0, 0, nullptr},
    {"spartan_h3_orchid", 445, 40, 18741248, "7467381f8b20fa3a0ab739e3f4486ddba81b3fe2", 0, 0, 0, nullptr},
    {"spartan_h2_orange", 437, 32, 18741248, "05274f0370b48e8306580d3585ce7f6de655e098", 0, 0, 0, nullptr},
    {"spartan_h2_cyan", 447, 42, 18741248, "9c4fc2f8019a2b12a1c5bfd9374a4d2d8f1b40ea", 0, 0, 0, nullptr},
    {"alpha_light_blue", 427, 22, 3758080, "b2d94ab7b1da6d4ccdf0e136140d58216639a209", 0, 0, 0, nullptr},
    {"alpha_fallen_angel", 427, 22, 3758080, "b2d94ab7b1da6d4ccdf0e136140d58216639a209", 0, 0, 0, nullptr},
    {"spartan_santa", 435, 30, 18741248, "623593d063db61591fde91a3c12e28eba768e24a", 439, 34, 18741248,
     "2f8b20c08c23ec96635bbc10d042c77260e27062"},
    {"spartan_tree", 435, 30, 18741248, "623593d063db61591fde91a3c12e28eba768e24a", 439, 34, 18741248,
     "2f8b20c08c23ec96635bbc10d042c77260e27062"},
    {"spartan_sweater", 435, 30, 18741248, "623593d063db61591fde91a3c12e28eba768e24a", 439, 34, 18741248,
     "2f8b20c08c23ec96635bbc10d042c77260e27062"},
    {"spartan_nutcracker", 435, 30, 18741248, "623593d063db61591fde91a3c12e28eba768e24a", 439, 34, 18741248,
     "2f8b20c08c23ec96635bbc10d042c77260e27062"},
    {"alpha_santa", 427, 22, 3758080, "b2d94ab7b1da6d4ccdf0e136140d58216639a209", 0, 0, 0, nullptr},
    {"alpha_candy_cane", 427, 22, 3758080, "b2d94ab7b1da6d4ccdf0e136140d58216639a209", 0, 0, 0, nullptr},
    {"alpha_evergreen", 427, 22, 3758080, "b2d94ab7b1da6d4ccdf0e136140d58216639a209", 0, 0, 0, nullptr},
    {"alpha_snow_queen", 427, 22, 3758080, "b2d94ab7b1da6d4ccdf0e136140d58216639a209", 0, 0, 0, nullptr},
    {"alpha_tree_lights", 427, 22, 3758080, "b2d94ab7b1da6d4ccdf0e136140d58216639a209", 0, 0, 0, nullptr},
    {"alpha_rudolph", 427, 22, 3758080, "b2d94ab7b1da6d4ccdf0e136140d58216639a209", 0, 0, 0, nullptr},
};
static_assert(sizeof(kSources) / sizeof(kSources[0]) == 19, "nineteen slots: nineteen source rows");
static_assert(
    [] {
      for (const SourceDef& s : kSources) {
        if (s.slot == nullptr || s.sha1 == nullptr) return false;
        const bool metal = s.metal_sha1 != nullptr;
        if (metal != (s.metal_file != 0) || metal != (s.metal_entry != 0) || metal != (s.metal_size != 0)) return false;
      }
      return true;
    }(),
    "every source row names its slot and its SHA-1, and has all of a second source or nothing of it");

}  // namespace doa4::colourgen
