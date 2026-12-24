// The texture step of the costumes that are made on the player's PC: decodes a texture of the player's own model files,
// repaints it with the art pack's layers and encodes it again. Whole numbers only, so that every PC makes the same
// bytes. No SDK, no files, no state; host-tested by tests/host/costume_art_texture_host_test.cpp.
//
// Pictures are row-major: y outer, x inner, then the channel (r, g, b, a). Block bytes are little-endian (the game's
// files hold them with every 16-bit word byte-swapped) and row-major, not tiled. No output may overlap an input.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace doa4::costume_art {

// The Xbox 360 tiled position of block (bx, by) in a grid bw blocks wide, for 16-byte blocks. For 8-byte blocks:
// doa4::colourgen::TiledBlockIndex.
uint32_t TiledIndex16(uint32_t bx, uint32_t by, uint32_t bw);

// bw x bh DXT5 blocks (16 bytes: the alpha half, then the colour half) to (4 * bw) x (4 * bh) texels of 4 bytes. The
// colour half has four colours whichever of its two end colours is the larger.
void DecodeDxt5(const uint8_t* blocks_le, uint32_t bw, uint32_t bh, uint8_t* rgba);

// One 4 x 4 block of 16 colours to a DXT1 block or the colour half of a DXT5 block, with c0 > c1, or c0 == c1 and every
// index 0. w16: how much each texel counts, 1 to 256 (DXT1: all 1; DXT5: alpha + 1). A weight outside that range counts
// as the nearest one inside it: the sums are only known to fit for these.
void EncodeColour(const uint8_t* rgb16x3, const uint16_t* w16, uint8_t* block8_le);

// One 4 x 4 block of 16 alphas to the alpha half of a DXT5 block.
void EncodeAlpha(const uint8_t* a16, uint8_t* block8_le);

// Made with the pack and shipped in it. All but srgb are indexed by a byte; srgb has 65536 entries, and dark[s] has 256
// for every s that occurs in `soft`.
struct PaintTables {
  uint16_t lin[256];                              // an sRGB byte as a share of 65535 of the light
  uint16_t hi[256];                               // the light a worn edge adds, by the old brightness
  std::vector<uint8_t> srgb;                      // lin's inverse
  std::array<std::vector<uint16_t>, 256> dark;    // [soft][old brightness]: the light the paint keeps
};

// The paint colour_rgb, shaded by the old picture's brightness. wear and soft: one number per texel, in hundredths.
void Paint(const PaintTables& t, const uint8_t* base_rgb, const uint8_t* colour_rgb, const uint8_t* wear,
           const uint8_t* soft, uint8_t* out_rgb, size_t pixels);

// One frame of Alpha's smoke, 128 x 128: the old cloud blurred and tinted, with our shapes over it. t: how much of the
// cloud shows through a shape; c_rgb: the shape's colour, added; m: the least alpha. Smoke allocates (about 460 KB) and
// can throw std::bad_alloc; no other function here does.
struct SmokeLayer {
  const uint8_t* c_rgb;
  const uint8_t* t;
  const uint8_t* m;
};
void Smoke(const uint8_t* old_rgba, const uint8_t set_colour[3], const SmokeLayer& layer, uint8_t* out_rgba);

// Alpha's trail, 256 x 256: the old brightness looked up in two tables of 256 colours, mixed by `pick`, with our shapes
// over it. c_rgb, t, m as in the smoke; p: how much of the old alpha stays; times_alpha: the colour is dimmed by the
// old alpha.
struct TrailLayer {
  const uint8_t* lut0;
  const uint8_t* lut1;
  const uint8_t* pick;
  const uint8_t* c_rgb;
  const uint8_t* t;
  const uint8_t* p;
  const uint8_t* m;
  bool times_alpha;
};
void Trail(const uint8_t* old_rgba, const TrailLayer& layer, uint8_t* out_rgba);

}  // namespace doa4::costume_art
