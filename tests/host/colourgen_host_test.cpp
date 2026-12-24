// Host test for the colour generator: src/doa4_colourgen_alpha.cpp (the Alpha-152 effect recolour),
// src/doa4_colourgen_spartan.cpp (the Spartan-458 armour repaint, MakeSpartan, Make), src/doa4_colourgen_dxt.cpp
// (DXT1 and tiling) and src/doa4_colourgen_light.cpp (the Alpha-152 teleport light recolour). Built and run by run_colourgen_test.bat under the converter's floating-point flags.
//
// Groups:
//   alpha_exhaustive        SHA-1 of AlphaRecolour565 over all 65,536 inputs, per recipe, equals kAlphaPin
//                           (colourgen_pins.h: hashes over synthetic input made by the reference model)
//   alpha_samples           eight literal input -> output pairs per recipe (outputs of the reference tool), so a pin
//                           mismatch has a readable neighbour
//   alpha_edge_recipes      the same over two recipes at the domain's edges, where each branch of the recipe's
//                           `% 1.0` decides outputs (values from the reference tool)
//   make_alpha_synthetic    a synthetic XPR2 laid out by hand here: only the endpoint words of textures 0..120 change,
//                           each to AlphaRecolour565's value (expected bytes built from the layout this file chose)
//   make_alpha_refusals     every layout refusal, one input each, each differing from the good synthetic file in one
//                           property; the good file itself is the accepted control
//   repaint_exhaustive      SHA-1 of Repaint over all 16,777,216 colours for the four shipping recipes (kRepaintPin) and
//                           the five test recipes (kRepaintTestPin)
//   quant_ties              Quant565 at every kQuantTies row, the whole 565 word compared
//   tiled                   kTiledPin over five grids; each grid's index set (and 32x64's) is a permutation
//   family_inputs           the twelve family pictures built here hash to kFamilyInputPin (the fixture is the pin maker's)
//   encode_families         SHA-1 of EncodeDxt1 of each family equals kEncodePin
//   decode_round_trip       the encoded families' block shapes and opacity; four hand-written blocks decode to the
//                           reference tool's output (literals)
//   make_spartan_synthetic  a synthetic 70-texture XPR2: only the twelve paint ranges change, each to this file's own
//                           tile(encode(repaint(decode(blocks it chose)))); a shared range; the caller's control word
//   make_spartan_refusals   every layout and recipe refusal, one input each; properties of other textures never refuse
//   make_by_name            the first seven slots' names give their recipe's output; other names refuse
//   source_table            cg::kSources agrees with colour_costumes::Slots() (names, order, stand-in files) and with
//                           the chrthree.afs numbering; the metal of Spartan's art slots; Make accepts every colour
//                           slot's name on its kind's synthetic source and refuses the art slots' names
//   slot_generator          MakeSlotFile (doa4_colour_generator.h, what the app passes to MakeMissing): a colour slot's
//                           name goes to cg::Make, an art slot's to the pack built into this program
//   light_exhaustive        SHA-1 of RecolourLightDxt1 over 327,680 synthetic DXT1 blocks, per recipe, equals kLightPin
//                           (colourgen_pins.h: the reference efc_recolour.py's own block rule on the same set)
//   light_samples           one literal block per case (four-colour kept, swapped, equal after the recolour with blue
//                           < 31 and = 31, three-colour kept, swapped, c0 == c1, all zero) and recipe; each recipe's
//                           eight blocks again in one call
//   light_refusals          size 7, size 9, a recipe with hue 361: false and the buffer unchanged, beside the accepted
//                           control (size 8, kAlphaRed) that changes the same bytes
//   light_recipe_names      AlphaRecipeFor: the Alpha colours' names give their recipes and Make's file; the light of
//                           every Alpha slot that uses one (LightSlotFor) has a recipe; other names (a trailing space, a
//                           Spartan name, a prefix, an embedded NUL) give nullopt
//   real_files             gated on DOA4_SUITS_GAME_DIR (the game folder holding chrthree.afs, read only): each
//                           slot's retail source entries have kSources' size and SHA-1, and MakeSlotFile of them has
//                           Slots()' size and SHA-1; then every slot again on four threads, byte-equal. Unset: SKIPPED
//                           (one skipped section); set but unreadable: one failed check. Prints time lines (never
//                           asserted). On a
//                           SHA-1 miss, with DOA4_COLOURGEN_APPROVED_DIR (a folder of <slot>.tpr) set, "diag" lines
//                           compare the made file with the approved one (no check). First the teleport light: cmn.afs
//                           entry 2 (efc0.tpr), textures 0 and 1 checked for layout and recoloured with each recipe;
//                           with DOA4_TPC_LIGHT_OUT set the six outputs are written there for compare_light.py.
//   make_perturbed_fp       Make on a worker thread whose rounding and denormal modes were changed: the same bytes,
//                           and the worker keeps the state it set
//   light_perturbed_fp      the same for RecolourLightDxt1 (kLightPin's set, kAlphaRed): main() holds an FpEnvGuard,
//                           so only a worker can see a recolour run outside num::RunUnderConvertEnv
//   real_make_missing      gated on DOA4_SUITS_GAME_DIR and DOA4_COLOURGEN_UD (a test user-data folder; the game
//                           folder set and this one unset or not creatable: one failed check):
//                           colour_costumes::MakeMissing makes every slot's file into
//                           <DOA4_COLOURGEN_UD>/colourgen_make_test/colour_costumes, Load serves them, a second
//                           call touches nothing, two deleted files are made again; only
//                           <DOA4_COLOURGEN_UD>/colourgen_make_test is removed (at the start and at the end)
// Every group prints its run time. No byte of any game file is stored; only real_make_missing writes files (into its
// own folder, removed when it ends) and real_files' light part (only with DOA4_TPC_LIGHT_OUT set). The last four lines:
// GREEN-SITES and RED-SITES (check lines that ran without and with a failure: the mutation probe census),
// "skipped sections: K", then "PASSED: N checks, 0 failures" or "FAILED: N checks, M failures".

#include "../../src/doa4_afs_overlay.h"
#include "../../src/doa4_colour_costumes.h"
#include "../../src/doa4_colour_generator.h"
#include "../../src/doa4_colour_make.h"
#include "../../src/doa4_colourgen.h"
#include "../../src/doa4_gamefiles.h"
#include "../../src/doa4_suitconv_num.h"
#include "../../src/doa4_suitconv_tpr.h"
#include "colourgen_pins.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cfloat>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(_M_X64) || defined(__x86_64__)
#include <immintrin.h>
#endif

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#endif

namespace cg = doa4::colourgen;
namespace tp = doa4::suitconv::tpr;
using cg::Bytes;

static int g_checks = 0;
static int g_failures = 0;
static int g_printed = 0;
static int g_skipped = 0;  // gated sections that did not run (printed as "skipped sections: K")
static constexpr int kPrintCap = 200;  // per group; the SITES lines at the end name every failing check site anyway
static std::map<int, std::pair<int, int>> g_sites;  // check line -> (runs, failures), printed last (the probe census)

static void Check(bool ok, const char* file, int line, const char* expr, const char* fmt = nullptr, ...) {
  ++g_checks;
  std::pair<int, int>& site = g_sites[line];
  ++site.first;
  if (ok) return;
  ++site.second;
  ++g_failures;
  if (g_printed++ >= kPrintCap) return;
  std::printf("FAIL %s:%d: %s", file, line, expr);
  if (fmt) {
    std::printf("  [");
    va_list ap;
    va_start(ap, fmt);
    std::vprintf(fmt, ap);
    va_end(ap);
    std::printf("]");
  }
  std::printf("\n");
}
#define CK(cond) Check((cond), __FILE__, __LINE__, #cond)
#define CKF(cond, ...) Check((cond), __FILE__, __LINE__, #cond, __VA_ARGS__)

static void Group(const char* name) {
  g_printed = 0;
  std::printf("-- %s\n", name);
}

static std::string Sha1(const Bytes& b) {
  static const uint8_t kEmpty = 0;
  return doa4::gamefiles::Sha1Hex(b.empty() ? &kEmpty : b.data(), b.size());
}

static std::span<const uint8_t> Sp(const Bytes& b) { return std::span<const uint8_t>(b.data(), b.size()); }

static const cg::AlphaRecipe kRecipes[3] = {cg::kAlphaRed, cg::kAlphaBlue, cg::kAlphaLilac};
static const char* const kRecipeNames[3] = {"red", "blue", "lilac"};

// ---------------------------------------------------------------------------------------------------------------
// alpha_exhaustive
// ---------------------------------------------------------------------------------------------------------------

static void TestAlphaExhaustive() {
  Group("alpha_exhaustive");
  // the recipes are the plan's values (design 5.1's numbers)
  CK(cg::kAlphaRed.hue == 352.0 && cg::kAlphaRed.spread == 0.3 && cg::kAlphaRed.sat == 1.2);
  CK(cg::kAlphaBlue.hue == 238.0 && cg::kAlphaBlue.spread == 0.3 && cg::kAlphaBlue.sat == 1.2);
  CK(cg::kAlphaLilac.hue == 256.0 && cg::kAlphaLilac.spread == 0.3 && cg::kAlphaLilac.sat == 1.1);
  for (int i = 0; i < 3; ++i) {
    Bytes w(2 * 65536);
    int changed = 0;
    for (uint32_t c = 0; c < 65536; ++c) {
      const uint16_t o = cg::AlphaRecolour565(static_cast<uint16_t>(c), kRecipes[i]);
      changed += o != c;
      w[2 * c] = static_cast<uint8_t>(o >> 8);  // big-endian words, as the pin is defined
      w[2 * c + 1] = static_cast<uint8_t>(o & 0xFF);
    }
    const std::string got = Sha1(w);
    CKF(got == colourgen_pins::kAlphaPin[i], "%s: sha1 %s, pin %s (%d of 65536 inputs changed)", kRecipeNames[i],
        got.c_str(), colourgen_pins::kAlphaPin[i], changed);
  }
}

// ---------------------------------------------------------------------------------------------------------------
// alpha_samples: the reference tool's outputs on eight synthetic inputs per recipe
// ---------------------------------------------------------------------------------------------------------------

static void TestAlphaSamples() {
  Group("alpha_samples");
  static const uint16_t kIn[8] = {0x0000, 0xFFFF, 0xF800, 0x07E0, 0x001F, 0x1234, 0x8410, 0xA5C3};
  static const uint16_t kOut[3][8] = {
      {0x0000, 0xFFFF, 0xF01F, 0xF80D, 0xF940, 0xA040, 0x8410, 0xB810},  // red
      {0x0000, 0xFFFF, 0x077F, 0x02BF, 0x401F, 0x1814, 0x8410, 0x0377},  // blue
      {0x0000, 0xFFFF, 0x051F, 0x005F, 0x901F, 0x4814, 0x8410, 0x09F7},  // lilac
  };
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 8; ++j) {
      const uint16_t got = cg::AlphaRecolour565(kIn[j], kRecipes[i]);
      CKF(got == kOut[i][j], "%s: 0x%04X -> 0x%04X, the tool's 0x%04X", kRecipeNames[i], kIn[j], got, kOut[i][j]);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// alpha_edge_recipes: two recipes at the domain's edges (for the three slot recipes x = hue / 360 + (h - 0.5) * 0.3
// never falls below 0.51, so the recipe's negative `% 1.0` branch is never taken there). SHA-1 over all 65,536
// results and samples, both from the reference tool.
//   A = (0, 1, 1):    x = h - 0.5 in [-0.5, 0.5): without the negative branch 31,247 results differ
//   B = (360, -1, 1): x = 1.5 - h in (0.5, 1.5]: the >= 1.0 branch is taken, but hsv_to_rgb's i % 6 absorbs its
//                     absence here (0 results differ); the kAlphaRed pin is what sees that branch (2 inputs)
// ---------------------------------------------------------------------------------------------------------------

static void TestAlphaEdgeRecipes() {
  Group("alpha_edge_recipes");
  static const cg::AlphaRecipe kEdge[2] = {{0.0, 1.0, 1.0}, {360.0, -1.0, 1.0}};
  static const char* const kPin[2] = {"01cd67ddb896e2be781845f388df732791415ee2",
                                      "54208e45b253faf334194839706d275c854d3e3d"};
  static const uint16_t kIn[10] = {0x0000, 0xFFFF, 0xF800, 0x07E0, 0x001F, 0x1234, 0x8410, 0xA5C3, 0x781F, 0x7BEF};
  static const uint16_t kOut[2][10] = {
      {0x0000, 0xFFFF, 0x07FF, 0xF81F, 0xFFE0, 0xA382, 0x8430, 0x30D7, 0x87E0, 0x7BCF},
      {0x0000, 0xFFFF, 0x07FF, 0xFFE0, 0xF81F, 0xA08E, 0x8410, 0x35C3, 0x801F, 0x7BEF},
  };
  for (int i = 0; i < 2; ++i) {
    Bytes w(2 * 65536);
    for (uint32_t c = 0; c < 65536; ++c) {
      const uint16_t o = cg::AlphaRecolour565(static_cast<uint16_t>(c), kEdge[i]);
      w[2 * c] = static_cast<uint8_t>(o >> 8);
      w[2 * c + 1] = static_cast<uint8_t>(o & 0xFF);
    }
    const std::string got = Sha1(w);
    CKF(got == kPin[i], "%c: sha1 %s, the tool's %s", 'A' + i, got.c_str(), kPin[i]);
    for (int j = 0; j < 10; ++j) {
      const uint16_t o = cg::AlphaRecolour565(kIn[j], kEdge[i]);
      CKF(o == kOut[i][j], "%c: 0x%04X -> 0x%04X, the tool's 0x%04X", 'A' + i, kIn[j], o, kOut[i][j]);
    }
  }
  // C = (the largest double below 180, 1, 1): for an input with h == 0 and s > 0, x = -2**-54, and x + 1.0 ties to
  // even at 1.0, so hsv_to_rgb gets h == 1.0: i = 6, which i % 6 turns into 0 (31 of the 65,536 inputs). Each of these
  // keeps its colour in the tool; without the i % 6 it would turn magenta (0xF800 -> 0xF81F).
  const cg::AlphaRecipe kC{0x1.67fffffffffffp+7, 1.0, 1.0};
  CK(kC.hue < 180.0 && kC.hue > 179.9999);
  for (const uint16_t c : {uint16_t(0xF800), uint16_t(0x8000), uint16_t(0x0800), uint16_t(0x1000)}) {
    const uint16_t o = cg::AlphaRecolour565(c, kC);
    CKF(o == c, "C: 0x%04X -> 0x%04X, the tool's 0x%04X", c, o, c);
  }
}

// ---------------------------------------------------------------------------------------------------------------
// the synthetic XPR2
// ---------------------------------------------------------------------------------------------------------------
//
// Resources, in table order: USER (8 bytes), textures 0..49, IBUF (24 bytes), textures 50..143, VBUF (32 bytes):
// 147 resources, so the k-th TX2D is not resource k (a reader indexing the table by k reads the wrong descriptor).
// The table is 16 + 16 * 147 = 2368 bytes; the blobs follow it; the header is padded to 0x2000 bytes, so the data
// section starts at byte 0x2000 (hs = 0x2000 - 12).
// A texture descriptor is 8 filler bytes and the six fetch-constant words (big-endian):
//   fc[0] = tiled << 31 | 0x01000002
//   fc[1] = base | 0x300 | endian << 6 | fmt          (0x300: other bits of the low 12)
//   fc[2] = (w - 1) | (h - 1) << 13 | 5 << 26         (5 << 26: bits above both size fields)
//   fc[3] = 0x00D10000, fc[4] = 0x12345678, fc[5] = mip | 0xA55
// Textures: 0 = 256x256, 1 = 128x256, 2 = 256x128, 3..121 = 128x128, all DXT5 (0x14), endian 1, tiled, no mip; 121 is
// outside the effect range although it is a valid DXT5 texture. 122..143 = 64x64 DXT1 (0x12), 2048 bytes in a
// 4096-byte slot, with odd properties (122 not tiled, 123 a mip address, 124 endian 0, 125 64x128): none of those
// may refuse.
// Data section: texture data in an address order unlike the index order (effect textures by (j * 67) % 120 for
// j = 0..119, an outside texture after every sixth, a 4096-byte gap of 0xEE after every fifth placed texture,
// texture 120 last, ending exactly at the end of the file).

struct TexSpec {
  uint32_t w = 128, h = 128, fmt = 0x14, endian = 1, tiled = 1, mip = 0, base = 0;
  uint32_t desc_len = 32;
  uint32_t data_bytes = 0;  // bytes this file fills at base
  bool dxt5 = true;
};

struct Layout {
  std::vector<TexSpec> tex;  // 144
  Bytes data;
  const char* magic = "XPR2";
  const char* last_tex_type = "TX2D";  // texture 143's resource type
  const char* tail_type = "VBUF";      // the last resource's type
  size_t truncate = 0;                 // bytes cut from the end of the data section
};

static constexpr uint32_t kData0 = 0x2000;

struct Lcg {
  uint32_t s;
  uint32_t Next() {
    s = s * 1103515245u + 12345u;
    return s >> 16;
  }
};

static void Put32(Bytes& b, uint32_t v) {
  b.push_back(uint8_t(v >> 24));
  b.push_back(uint8_t(v >> 16));
  b.push_back(uint8_t(v >> 8));
  b.push_back(uint8_t(v));
}

static Layout GoodLayout() {
  Layout L;
  L.tex.resize(144);
  L.tex[0].w = 256, L.tex[0].h = 256;
  L.tex[1].w = 128, L.tex[1].h = 256;
  L.tex[2].w = 256, L.tex[2].h = 128;
  for (int k = 0; k <= 121; ++k) L.tex[k].data_bytes = (L.tex[k].w / 4) * (L.tex[k].h / 4) * 16;
  for (int k = 122; k < 144; ++k) {
    TexSpec& t = L.tex[k];
    t.w = 64, t.h = 64, t.fmt = 0x12, t.dxt5 = false, t.data_bytes = 2048;
  }
  L.tex[122].tiled = 0;
  L.tex[123].mip = 0x7000;
  L.tex[124].endian = 0;
  L.tex[125].h = 128;
  // address order
  std::vector<int> order;
  int outside = 121;
  for (int j = 0; j < 120; ++j) {
    order.push_back((j * 67) % 120);
    if (j % 6 == 5 && outside < 144) order.push_back(outside++);
  }
  while (outside < 144) order.push_back(outside++);
  order.push_back(120);
  Lcg rng{0x5EED};
  uint32_t pos = 0;
  int placed = 0;
  for (int k : order) {
    TexSpec& t = L.tex[k];
    t.base = pos;
    const uint32_t slot = (t.data_bytes + 0xFFF) & ~0xFFFu;
    L.data.resize(pos + slot, 0);
    if (t.dxt5) {
      for (uint32_t i = 0; i < t.data_bytes / 16; ++i) {
        uint8_t* b = L.data.data() + pos + 16 * i;
        for (int a = 0; a < 8; ++a) b[a] = uint8_t(0x40 + a + 3 * k + i);  // alpha block
        for (int e = 8; e < 12; ++e) b[e] = uint8_t(rng.Next());           // two endpoint words
        for (int x = 12; x < 16; ++x) b[x] = uint8_t(0x90 ^ (x * 7 + k + 5 * i));  // index bits
      }
    } else {
      for (uint32_t i = 0; i < t.data_bytes; ++i) L.data[pos + i] = uint8_t(rng.Next());
    }
    for (uint32_t i = t.data_bytes; i < slot; ++i) L.data[pos + i] = 0xEE;
    pos += slot;
    if (++placed % 5 == 0 && k != 120) {
      L.data.resize(pos + 0x1000, 0xEE);
      pos += 0x1000;
    }
  }
  return L;
}

static Bytes Descriptor(const TexSpec& t) {
  Bytes d;
  for (int i = 0; i < 8; ++i) d.push_back(uint8_t(0xD0 + i));
  Put32(d, (t.tiled << 31) | 0x01000002u);
  Put32(d, t.base | 0x300u | (t.endian << 6) | t.fmt);
  Put32(d, (t.w - 1) | ((t.h - 1) << 13) | (5u << 26));
  Put32(d, 0x00D10000u);
  Put32(d, 0x12345678u);
  Put32(d, t.mip | 0xA55u);
  d.resize(t.desc_len);
  return d;
}

static Bytes Pack(const Layout& L) {
  struct R {
    const char* type;
    Bytes blob;
  };
  std::vector<R> rs;
  rs.push_back({"USER", Bytes(8, 0x55)});
  for (int k = 0; k < 144; ++k) {
    if (k == 50) rs.push_back({"IBUF", Bytes(24, 0x66)});
    rs.push_back({k == 143 ? L.last_tex_type : "TX2D", Descriptor(L.tex[k])});
  }
  rs.push_back({L.tail_type, Bytes(32, 0x77)});
  const uint32_t n = uint32_t(rs.size());
  const uint32_t hs = kData0 - 12;
  Bytes data(L.data.begin(), L.data.end() - L.truncate);
  Bytes f;
  for (int i = 0; i < 4; ++i) f.push_back(uint8_t(L.magic[i]));
  Put32(f, hs);
  Put32(f, uint32_t(data.size()));
  Put32(f, n);
  uint32_t at = 16 + 16 * n;  // file offset of the next blob
  for (const R& r : rs) {
    for (int i = 0; i < 4; ++i) f.push_back(uint8_t(r.type[i]));
    Put32(f, at - 12);
    Put32(f, uint32_t(r.blob.size()));
    Put32(f, 0);
    at += uint32_t(r.blob.size());
  }
  for (const R& r : rs) f.insert(f.end(), r.blob.begin(), r.blob.end());
  f.resize(kData0, 0);
  f.insert(f.end(), data.begin(), data.end());
  return f;
}

// The expected output, from this file's own knowledge of where each block is.
static Bytes Expected(const Layout& L, const Bytes& src, const cg::AlphaRecipe& r) {
  Bytes e = src;
  for (int k = 0; k <= 120; ++k)
    for (uint32_t i = 0; i < L.tex[k].data_bytes / 16; ++i)
      for (uint32_t j : {8u, 10u}) {
        const size_t o = kData0 + L.tex[k].base + 16 * i + j;
        const uint16_t c = uint16_t((src[o] << 8) | src[o + 1]);
        const uint16_t v = cg::AlphaRecolour565(c, r);
        e[o] = uint8_t(v >> 8);
        e[o + 1] = uint8_t(v & 0xFF);
      }
  return e;
}

// ---------------------------------------------------------------------------------------------------------------
// make_alpha_synthetic
// ---------------------------------------------------------------------------------------------------------------

static void TestMakeAlphaSynthetic() {
  Group("make_alpha_synthetic");
  const Layout L = GoodLayout();
  const Bytes src = Pack(L);
  // fixture preconditions: the layout is the one described above
  {
    const tp::Xpr x = tp::Xpr::Parse(Sp(src));
    CK(x.res.size() == 147 && x.OfType(tp::MakeFourcc("TX2D")).size() == 144);
    CK(x.hs && 12 + *x.hs == kData0);
    CK(src.size() == size_t(kData0) + L.tex[120].base + L.tex[120].data_bytes);  // 120 ends at the end of the file
  }
  int descending = 0, adjacent = 0, gaps = 0;
  {
    std::vector<std::pair<uint32_t, uint32_t>> spans;
    for (int k = 0; k <= 120; ++k) {
      if (k < 120 && L.tex[k + 1].base < L.tex[k].base) ++descending;
      spans.push_back({L.tex[k].base, L.tex[k].base + L.tex[k].data_bytes});
    }
    std::sort(spans.begin(), spans.end());
    for (size_t i = 0; i + 1 < spans.size(); ++i) {
      adjacent += spans[i].second == spans[i + 1].first;
      gaps += spans[i].second < spans[i + 1].first;
    }
  }
  CKF(descending > 10 && adjacent > 10 && gaps > 10, "descending %d adjacent %d gaps %d", descending, adjacent, gaps);
  // endpoint words whose recolour differs from them, and whose recoloured two bytes differ (a byte swap shows)
  int words = 0, changed = 0, swap_shows = 0, changed121 = 0;
  for (int k = 0; k <= 121; ++k)
    for (uint32_t i = 0; i < L.tex[k].data_bytes / 16; ++i)
      for (uint32_t j : {8u, 10u}) {
        const size_t o = kData0 + L.tex[k].base + 16 * i + j;
        const uint16_t c = uint16_t((src[o] << 8) | src[o + 1]);
        const uint16_t v = cg::AlphaRecolour565(c, cg::kAlphaRed);
        if (k == 121) {
          changed121 += v != c;
          continue;
        }
        ++words;
        changed += v != c;
        swap_shows += (v >> 8) != (v & 0xFF);
      }
  CKF(words == 2 * (4096 + 2048 + 2048 + 118 * 1024) && changed > words / 2 && swap_shows > words / 2,
      "words %d changed %d swap_shows %d", words, changed, swap_shows);
  CKF(changed121 > 1000, "texture 121 words a wrong range would change: %d", changed121);

  for (int ri = 0; ri < 2; ++ri) {
    const cg::AlphaRecipe& r = kRecipes[ri];
    std::string why;
    const std::optional<Bytes> out = cg::MakeAlpha(Sp(src), r, &why);
    const Bytes want = Expected(L, src, r);
    CKF(out.has_value(), "%s: refused: %s", kRecipeNames[ri], why.c_str());
    CKF(want != src, "%s: the expected output differs from the source", kRecipeNames[ri]);
    if (!out) continue;
    CKF(out->size() == src.size(), "%s: size %zu, source %zu", kRecipeNames[ri], out->size(), src.size());
    if (out->size() != src.size()) continue;
    CKF(*out == want, "%s: output differs from the expected bytes", kRecipeNames[ri]);
    // the same property read in parts, so a failure says which part moved
    CK(std::equal(out->begin(), out->begin() + kData0, src.begin()));  // header and descriptors
    int moved_outside = 0, moved_alpha_index = 0, endpoint_diff = 0;
    for (int k = 0; k < 144; ++k) {
      const size_t a = kData0 + L.tex[k].base;
      const TexSpec& t = L.tex[k];
      if (k > 120) {
        moved_outside += !std::equal(out->begin() + a, out->begin() + a + t.data_bytes, src.begin() + a);
        continue;
      }
      for (uint32_t i = 0; i < t.data_bytes / 16; ++i) {
        const size_t b = a + 16 * i;
        moved_alpha_index += !std::equal(out->begin() + b, out->begin() + b + 8, src.begin() + b) ||
                             !std::equal(out->begin() + b + 12, out->begin() + b + 16, src.begin() + b + 12);
        endpoint_diff += !std::equal(out->begin() + b + 8, out->begin() + b + 12, want.begin() + b + 8);
      }
    }
    CKF(moved_outside == 0, "%s: %d of textures 121..143 changed", kRecipeNames[ri], moved_outside);
    CKF(moved_alpha_index == 0, "%s: %d blocks with alpha or index bytes changed", kRecipeNames[ri], moved_alpha_index);
    CKF(endpoint_diff == 0, "%s: %d blocks with endpoint words unlike AlphaRecolour565's", kRecipeNames[ri],
        endpoint_diff);
    CK(tp::Xpr::Parse(Sp(*out)).res.size() == 147);
  }
#if defined(_M_X64) || defined(__x86_64__)
  // The same bytes whatever control word the caller runs under: MakeAlpha sets the converter's own (round to
  // nearest) and restores the caller's. Precondition: under round toward zero AlphaRecolour565 itself differs.
  {
    const Bytes want = Expected(L, src, cg::kAlphaRed);
    const unsigned saved = _mm_getcsr();
    _mm_setcsr(saved | 0x6000u);  // rounding control 11: toward zero
    const Bytes want_rz = Expected(L, src, cg::kAlphaRed);
    const std::optional<Bytes> rz = cg::MakeAlpha(Sp(src), cg::kAlphaRed, nullptr);
    const unsigned during = _mm_getcsr();
    _mm_setcsr(saved);
    CK(want_rz != want);
    CK(rz.has_value() && *rz == want);
    CK((during & 0x6000u) == 0x6000u);  // the caller's control word is back after the call
  }
#endif
}

// ---------------------------------------------------------------------------------------------------------------
// make_alpha_refusals
// ---------------------------------------------------------------------------------------------------------------

static void Refused(const char* name, const Bytes& f, const cg::AlphaRecipe& r = cg::kAlphaRed,
                    const char* want_why = nullptr) {
  std::string why;
  const std::optional<Bytes> out = cg::MakeAlpha(Sp(f), r, &why);
  CKF(!out.has_value() && !why.empty(), "%s: accepted=%d why '%s'", name, int(out.has_value()), why.c_str());
  if (want_why) CKF(why == want_why, "%s: why '%s', want '%s'", name, why.c_str(), want_why);
}

static void Accepted(const char* name, const Bytes& f, const cg::AlphaRecipe& r = cg::kAlphaRed) {
  std::string why;
  const std::optional<Bytes> out = cg::MakeAlpha(Sp(f), r, &why);
  CKF(out.has_value() && out->size() == f.size(), "%s: refused: %s", name, why.c_str());
}

static void TestMakeAlphaRefusals() {
  Group("make_alpha_refusals");
  const Layout good = GoodLayout();
  // the control: the good file (textures 122..143 not tiled, a mip address, endian 0, 64x64, DXT1) is accepted
  Accepted("good file", Pack(good));
  {
    std::string* none = nullptr;
    CK(cg::MakeAlpha(Sp(Pack(good)), cg::kAlphaRed, none).has_value());
  }
  auto with = [&](auto&& edit) {
    Layout L = good;
    edit(L);
    return Pack(L);
  };
  Refused("143 textures", with([](Layout& L) { L.last_tex_type = "VBUF"; }));
  Refused("145 textures", with([](Layout& L) { L.tail_type = "TX2D"; }));
  Refused("texture 60 DXT1", with([](Layout& L) { L.tex[60].fmt = 0x12; }));
  Refused("texture 60 endian 2", with([](Layout& L) { L.tex[60].endian = 2; }));
  Refused("texture 60 not tiled", with([](Layout& L) { L.tex[60].tiled = 0; }));
  Refused("texture 60 mip address", with([](Layout& L) { L.tex[60].mip = 0x5000; }));
  Refused("texture 60 width 64", with([](Layout& L) { L.tex[60].w = 64; }));
  Refused("texture 60 height 64", with([](Layout& L) { L.tex[60].h = 64; }));
  Refused("texture 0 width 192", with([](Layout& L) { L.tex[0].w = 192; }));
  Refused("data truncated by 1 byte inside texture 120", with([](Layout& L) { L.truncate = 1; }));
  Refused("texture 70 base 0xFFFFF000", with([](Layout& L) { L.tex[70].base = 0xFFFFF000u; }));
  Refused("textures 30 and 31 overlap", with([](Layout& L) { L.tex[30].base = L.tex[31].base; }));
  CK(good.tex[31].base >= 0x3000);  // precondition of the next row (no wrap below 0)
  Refused("texture 30 overlaps 31 by 4096 bytes", with([](Layout& L) { L.tex[30].base = L.tex[31].base - 0x3000; }));
  Refused("texture 10 descriptor of 20 bytes", with([](Layout& L) { L.tex[10].desc_len = 20; }));
  // the reader's ConvertError text, passed on unchanged (doa4_suitconv_tpr.cpp: Assert prefixes "assert ")
  Refused("bad magic", with([](Layout& L) { L.magic = "XPR3"; }), cg::kAlphaRed, "assert d[:4] == b'XPR2'");
  {
    const Bytes f = with([](Layout& L) { L.tex[60].fmt = 0x12; });
    CK(!cg::MakeAlpha(Sp(f), cg::kAlphaRed, nullptr).has_value());  // why may be null on a refusal too
  }
  // properties of textures 121..143 never refuse
  Accepted("texture 121 DXT1", with([](Layout& L) { L.tex[121].fmt = 0x12; }));
  Accepted("texture 143 mip address", with([](Layout& L) { L.tex[143].mip = 0x9000; }));
  Accepted("texture 121 overlapping texture 0", with([](Layout& L) { L.tex[121].base = L.tex[0].base; }));
  // recipes outside the domain AlphaRecolour565 is defined on
  const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
  const Bytes f = Pack(good);
  Refused("hue NaN", f, {nan, 0.3, 1.2});
  Refused("hue -0.5", f, {-0.5, 0.3, 1.2});
  Refused("hue 360.5", f, {360.5, 0.3, 1.2});
  Refused("spread 1.5", f, {352.0, 1.5, 1.2});
  Refused("spread -1.5", f, {352.0, -1.5, 1.2});
  Refused("spread NaN", f, {352.0, nan, 1.2});
  Refused("sat -0.1", f, {352.0, 0.3, -0.1});
  Refused("sat inf", f, {352.0, 0.3, inf});
  Refused("sat NaN", f, {352.0, 0.3, nan});
  Accepted("hue 0, spread -1", f, {0.0, -1.0, 1.2});
  Accepted("hue 360, spread 1, sat 0", f, {360.0, 1.0, 0.0});
}

// ===============================================================================================================
// Spartan-458: repaint, DXT1, tiling, MakeSpartan, Make
// ===============================================================================================================

namespace pins = colourgen_pins;

static const cg::SpartanRecipe kShip[4] = {cg::kH3Pink, cg::kH3Orchid, cg::kH2Orange, cg::kH2Cyan};
static const char* const kShipNames[4] = {"pink", "orchid", "orange", "cyan"};
static const char* const kTestNames[pins::kRepaintTestCount] = {"t1", "t2", "a1", "a2", "a3"};

static cg::SpartanRecipe TestRecipe(size_t i) {
  const pins::RepaintTestRecipe& t = pins::kRepaintTestRecipe[i];
  return cg::SpartanRecipe{{t.colour[0], t.colour[1], t.colour[2]}, t.amount, t.hue_shift, t.saturation,
                           t.brightness, t.vref};
}

static uint16_t Le16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
static uint32_t Le32(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

// ---------------------------------------------------------------------------------------------------------------
// repaint_exhaustive: SHA-1 of Repaint over all 16,777,216 colours (r outermost, b innermost; 3 output bytes each),
// for the four shipping recipes (kRepaintPin) and the five test recipes (kRepaintTestPin).
// ---------------------------------------------------------------------------------------------------------------

static void TestRepaintExhaustive() {
  Group("repaint_exhaustive");
  // the shipping recipes and the paint texture numbers are the plan's values (design 5.1's numbers)
  CK(cg::kH3Pink.colour[0] == 0xFF && cg::kH3Pink.colour[1] == 0x8F && cg::kH3Pink.colour[2] == 0xEC &&
     cg::kH3Pink.amount == 1.0 && cg::kH3Pink.hue_shift == 0.0 && cg::kH3Pink.saturation == 1.0 &&
     cg::kH3Pink.brightness == 1.4266 && cg::kH3Pink.vref == 0.41254261348390375);
  CK(cg::kH3Orchid.colour[0] == 0x76 && cg::kH3Orchid.colour[1] == 0x60 && cg::kH3Orchid.colour[2] == 0xAA &&
     cg::kH3Orchid.amount == 1.0 && cg::kH3Orchid.hue_shift == 0.0 && cg::kH3Orchid.saturation == 1.0 &&
     cg::kH3Orchid.brightness == 1.0 && cg::kH3Orchid.vref == 0.6104955708078648);
  CK(cg::kH2Orange.colour[0] == 0xAB && cg::kH2Orange.colour[1] == 0x6D && cg::kH2Orange.colour[2] == 0x2D &&
     cg::kH2Orange.amount == 1.0 && cg::kH2Orange.hue_shift == 0.0 && cg::kH2Orange.saturation == 1.0 &&
     cg::kH2Orange.brightness == 1.0 && cg::kH2Orange.vref == 0.2704977910130658);
  CK(cg::kH2Cyan.colour[0] == 0x24 && cg::kH2Cyan.colour[1] == 0x69 && cg::kH2Cyan.colour[2] == 0x69 &&
     cg::kH2Cyan.amount == 1.0 && cg::kH2Cyan.hue_shift == 0.0 && cg::kH2Cyan.saturation == 1.0 &&
     cg::kH2Cyan.brightness == 1.0 && cg::kH2Cyan.vref == 0.05780543019106723);
  {
    static const int kWant[12] = {11, 22, 27, 31, 36, 42, 46, 52, 61, 63, 67, 69};
    CK(std::equal(std::begin(kWant), std::end(kWant), std::begin(cg::kPaintTextures)));
  }
  const size_t n = size_t(1) << 24;
  Bytes in(3 * n), out(3 * n);
  for (uint32_t c = 0; c < n; ++c) {
    in[3 * c] = uint8_t(c >> 16);
    in[3 * c + 1] = uint8_t(c >> 8);
    in[3 * c + 2] = uint8_t(c);
  }
  auto one = [&](const cg::SpartanRecipe& r, const char* name, const char* pin) {
    std::fill(out.begin(), out.end(), uint8_t(0));
    cg::Repaint(r, in.data(), out.data(), n);
    size_t changed = 0;
    for (size_t i = 0; i < 3 * n; i += 3) changed += in[i] != out[i] || in[i + 1] != out[i + 1] || in[i + 2] != out[i + 2];
    const std::string got = Sha1(out);
    CKF(got == pin, "%s: sha1 %s, pin %s (%zu of 16777216 colours changed)", name, got.c_str(), pin, changed);
  };
  for (int i = 0; i < 4; ++i) one(kShip[i], kShipNames[i], pins::kRepaintPin[i]);
  for (size_t i = 0; i < pins::kRepaintTestCount; ++i) one(TestRecipe(i), kTestNames[i], pins::kRepaintTestPin[i]);
  // in place (srgb_in == srgb_out) gives the same bytes: the last 65,536 colours under t2
  {
    const cg::SpartanRecipe t2 = TestRecipe(1);
    Bytes a(in.end() - 3 * 65536, in.end()), b(3 * 65536);
    cg::Repaint(t2, a.data(), b.data(), 65536);
    cg::Repaint(t2, a.data(), a.data(), 65536);
    CK(a == b && b != Bytes(in.end() - 3 * 65536, in.end()));
  }
}

// ---------------------------------------------------------------------------------------------------------------
// quant_ties: Quant565 at every kQuantTies row (float32 values at and around each rounding tie), the value in one
// channel and the other two at 255.0 / 0.0 (fields known: all ones, zero), so the whole word is compared.
// ---------------------------------------------------------------------------------------------------------------

static void TestQuantTies() {
  Group("quant_ties");
  int n31 = 0, n63 = 0, other = 0;
  for (size_t i = 0; i < pins::kQuantTieCount; ++i) {
    const pins::QuantTie& t = pins::kQuantTies[i];
    const float v = std::bit_cast<float>(t.bits);
    if (t.steps == 31) {
      ++n31;
      const float er[3] = {v, 255.0f, 0.0f};  // red under test, green 63, blue 0
      const uint16_t qr = cg::Quant565(er);
      const uint16_t wr = uint16_t((t.q << 11) | (63 << 5));
      CKF(qr == wr, "row %zu red 0x%08X: 0x%04X, want 0x%04X", i, t.bits, qr, wr);
      const float eb[3] = {0.0f, 255.0f, v};  // blue under test
      const uint16_t qb = cg::Quant565(eb);
      const uint16_t wb = uint16_t((63 << 5) | t.q);
      CKF(qb == wb, "row %zu blue 0x%08X: 0x%04X, want 0x%04X", i, t.bits, qb, wb);
    } else if (t.steps == 63) {
      ++n63;
      const float eg[3] = {255.0f, v, 0.0f};  // green under test, red 31
      const uint16_t qg = cg::Quant565(eg);
      const uint16_t wg = uint16_t((31 << 11) | (t.q << 5));
      CKF(qg == wg, "row %zu green 0x%08X: 0x%04X, want 0x%04X", i, t.bits, qg, wg);
    } else {
      ++other;
    }
  }
  CKF(n31 > 0 && n63 > 0 && other == 0 && n31 + n63 == 846, "rows: 31 steps %d, 63 steps %d, other %d", n31, n63,
      other);
  // readable neighbours: (128 * 31) / 255 = 15.56 -> 16, (128 * 63) / 255 = 31.62 -> 32
  const float mid[3] = {128.0f, 128.0f, 128.0f}, white[3] = {255.0f, 255.0f, 255.0f}, black[3] = {0.0f, 0.0f, 0.0f};
  CK(cg::Quant565(mid) == 0x8410);
  CK(cg::Quant565(white) == 0xFFFF);
  CK(cg::Quant565(black) == 0x0000);
}

// ---------------------------------------------------------------------------------------------------------------
// tiled: kTiledPin over the grids 32x32, 64x32, 128x128, 256x128, 256x256 (bw x bh; by outer, bx inner; 32-bit LE
// words), and per grid that the index set is a permutation of 0..bw*bh-1 (also on 32x64, higher than wide).
// ---------------------------------------------------------------------------------------------------------------

static bool IsPermutation(uint32_t bw, uint32_t bh) {
  std::vector<uint8_t> seen(size_t(bw) * bh, 0);
  for (uint32_t by = 0; by < bh; ++by)
    for (uint32_t bx = 0; bx < bw; ++bx) {
      const uint32_t t = cg::TiledBlockIndex(bx, by, bw);
      if (t >= seen.size() || seen[t]) return false;
      seen[t] = 1;
    }
  return true;
}

static void TestTiled() {
  Group("tiled");
  static const uint32_t kGrids[5][2] = {{32, 32}, {64, 32}, {128, 128}, {256, 128}, {256, 256}};
  Bytes w;
  for (const auto& g : kGrids)
    for (uint32_t by = 0; by < g[1]; ++by)
      for (uint32_t bx = 0; bx < g[0]; ++bx) {
        const uint32_t t = cg::TiledBlockIndex(bx, by, g[0]);
        for (int i = 0; i < 4; ++i) w.push_back(uint8_t(t >> (8 * i)));
      }
  const std::string got = Sha1(w);
  CKF(got == pins::kTiledPin, "sha1 %s, pin %s", got.c_str(), pins::kTiledPin);
  for (const auto& g : kGrids) CKF(IsPermutation(g[0], g[1]), "%ux%u is not a permutation", g[0], g[1]);
  CK(IsPermutation(32, 64));
}

// ---------------------------------------------------------------------------------------------------------------
// family_inputs: the twelve 256x256 pictures of colourgen_pins.h (lines 80-95 there), built here, hash to
// kFamilyInputPin (the fixture is the pin maker's). encode_families and decode_round_trip use them.
// ---------------------------------------------------------------------------------------------------------------

struct XorShift32 {
  uint32_t x;
  uint8_t Draw() {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return uint8_t(x >> 24);
  }
};

static uint8_t Clamp255(int v) { return uint8_t(v < 0 ? 0 : v > 255 ? 255 : v); }

static Bytes Family(size_t f) {
  Bytes img(256 * 256 * 3, 0);
  if (f == 3) {  // F4: no draws
    for (int y = 0; y < 256; ++y)
      for (int x = 0; x < 256; ++x) {
        uint8_t* p = &img[(size_t(y) * 256 + x) * 3];
        p[0] = uint8_t(x), p[1] = uint8_t(y), p[2] = uint8_t((x + y) / 2);
      }
    return img;
  }
  XorShift32 rng{pins::kFamilySeed[f]};
  for (int by = 0; by < 64; ++by)
    for (int bx = 0; bx < 64; ++bx) {
      const int n = by * 64 + bx;
      auto px = [&](int k) { return &img[(size_t(by * 4 + (k >> 2)) * 256 + (bx * 4 + (k & 3))) * 3]; };
      int a[3], b[3];
      switch (f) {
        case 0:  // F1
          for (int k = 0; k < 16; ++k)
            for (int c = 0; c < 3; ++c) px(k)[c] = rng.Draw();
          break;
        case 1:  // F2
          for (int c = 0; c < 3; ++c) a[c] = rng.Draw();
          for (int k = 0; k < 16; ++k)
            for (int c = 0; c < 3; ++c) px(k)[c] = Clamp255(a[c] + rng.Draw() % 7 - 3);
          break;
        case 2:  // F3
          for (int c = 0; c < 3; ++c) a[c] = rng.Draw();
          for (int c = 0; c < 3; ++c) b[c] = rng.Draw();
          for (int k = 0; k < 16; ++k) {
            const int* s = (rng.Draw() & 1) == 0 ? a : b;
            for (int c = 0; c < 3; ++c) px(k)[c] = uint8_t(s[c]);
          }
          break;
        case 4:  // F5
          for (int c = 0; c < 3; ++c) a[c] = rng.Draw();
          for (int k = 0; k < 16; ++k)
            for (int c = 0; c < 3; ++c) px(k)[c] = uint8_t(a[c]);
          if (n % 4 == 3) px(0)[0] = uint8_t(std::min(a[0] + 1, 255));
          break;
        case 5: {  // F6
          const int base = rng.Draw();
          for (int k = 0; k < 16; ++k) {
            const uint8_t v = Clamp255(base + rng.Draw() % 25 - 12);
            px(k)[0] = v, px(k)[1] = v, px(k)[2] = v;
          }
          break;
        }
        case 6: {  // F7
          const int sel = rng.Draw() % 4;
          if (sel == 0) break;  // all black
          if (sel == 3) {
            for (int k = 0; k < 16; ++k)
              for (int c = 0; c < 3; ++c) px(k)[c] = uint8_t(rng.Draw() % 3);
            break;
          }
          for (int c = 0; c < 3; ++c) a[c] = rng.Draw();
          for (int k = 0; k < 16; ++k) {
            const bool black = sel == 2 && (rng.Draw() & 1) == 0;
            for (int c = 0; c < 3; ++c) px(k)[c] = black ? 0 : uint8_t(a[c]);
          }
          break;
        }
        case 7:  // F8
          for (int c = 0; c < 3; ++c) a[c] = rng.Draw();
          for (int c = 0; c < 3; ++c) b[c] = rng.Draw();
          for (int k = 0; k < 16; ++k) {
            const int w = rng.Draw() % 4;
            for (int c = 0; c < 3; ++c) px(k)[c] = Clamp255((a[c] * (3 - w) + b[c] * w) / 3 + rng.Draw() % 3 - 1);
          }
          break;
        case 8: {  // F9
          int d[3];
          for (int c = 0; c < 3; ++c) a[c] = rng.Draw();
          for (int c = 0; c < 3; ++c) d[c] = rng.Draw() % 16 - 8;
          for (int k = 0; k < 16; ++k) {
            const int t = rng.Draw() % 16;
            for (int c = 0; c < 3; ++c) px(k)[c] = Clamp255(a[c] + d[c] * (t - 8));
          }
          break;
        }
        case 9:   // F10
        case 10:  // F11 (the shape of F10, another seed)
          for (int c = 0; c < 3; ++c) a[c] = rng.Draw();
          for (int c = 0; c < 3; ++c) b[c] = rng.Draw();
          for (int k = 0; k < 16; ++k) {
            const int w = rng.Draw() % 16;
            for (int c = 0; c < 3; ++c) px(k)[c] = Clamp255((a[c] * (15 - w) + b[c] * w) / 15 + rng.Draw() % 3 - 1);
          }
          break;
        case 11:  // F12: no base colour; three draws a pixel (r, g, b), pixel 15 a dark outlier
          for (int k = 0; k < 16; ++k) {
            const int r = rng.Draw();
            const int g = rng.Draw();
            const int bl = rng.Draw();
            if (k < 15) {
              px(k)[0] = uint8_t((r & 1) == 0 ? 5 : 11);
              px(k)[1] = uint8_t(7 + g % 3);
              px(k)[2] = uint8_t(bl % 3);
            } else {
              px(k)[0] = uint8_t(3 + r % 4);
              px(k)[1] = uint8_t(g % 2);
              px(k)[2] = uint8_t(bl % 2);
            }
          }
          break;
        default:  // an index this builder has no shape for: a failed check, never some other family's shape
          CKF(false, "F%zu: the builder has no shape for this family", f + 1);
          return Bytes();
      }
    }
  return img;
}

static constexpr size_t kFamilyShapes = 12;  // the shapes Family() knows: F1 to F12
static std::vector<Bytes> g_family;          // the twelve pictures
static std::vector<Bytes> g_encoded;         // EncodeDxt1 of each (4,096 blocks)

static void TestFamilyInputs() {
  Group("family_inputs");
  CK(pins::kFamilyCount == kFamilyShapes);
  g_family.clear();
  for (size_t f = 0; f < pins::kFamilyCount; ++f) {
    g_family.push_back(Family(f));
    const std::string got = Sha1(g_family.back());
    CKF(got == pins::kFamilyInputPin[f], "F%zu: sha1 %s, pin %s", f + 1, got.c_str(), pins::kFamilyInputPin[f]);
  }
}

// ---------------------------------------------------------------------------------------------------------------
// encode_families: SHA-1 of EncodeDxt1 of each family picture (4,096 blocks row-major, 8 LE bytes) == kEncodePin
// ---------------------------------------------------------------------------------------------------------------

static void TestEncodeFamilies() {
  Group("encode_families");
  g_encoded.clear();
  for (size_t f = 0; f < g_family.size(); ++f) {
    const bool built = g_family[f].size() == size_t(256) * 256 * 3;
    CKF(built, "F%zu: no picture (family_inputs built none)", f + 1);
    if (!built) continue;
    Bytes blocks(4096 * 8 + 16, 0xCD);  // 16 sentinel bytes after the last block
    cg::EncodeDxt1(g_family[f].data(), 256, 256, blocks.data());
    CKF(std::all_of(blocks.end() - 16, blocks.end(), [](uint8_t v) { return v == 0xCD; }),
        "F%zu: bytes written past the last block", f + 1);
    blocks.resize(4096 * 8);
    const std::string got = Sha1(blocks);
    CKF(got == pins::kEncodePin[f], "F%zu: sha1 %s, pin %s", f + 1, got.c_str(), pins::kEncodePin[f]);
    g_encoded.push_back(std::move(blocks));
  }
  CK(g_encoded.size() == pins::kFamilyCount);
}

// ---------------------------------------------------------------------------------------------------------------
// decode_round_trip: every encoded family block is c0 > c1, or c0 == c1 with every index 0, and decodes opaque; four
// hand-written blocks decode to the reference tool's output (its decode_blocks run on these blocks: literals).
// ---------------------------------------------------------------------------------------------------------------

static void PutBlock(uint8_t* p, uint16_t c0, uint16_t c1, uint32_t bits) {
  p[0] = uint8_t(c0), p[1] = uint8_t(c0 >> 8), p[2] = uint8_t(c1), p[3] = uint8_t(c1 >> 8);
  for (int i = 0; i < 4; ++i) p[4 + i] = uint8_t(bits >> (8 * i));
}

static Bytes FromHex(const char* s) {
  Bytes b;
  auto nib = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
  for (; s[0] && s[1]; s += 2) b.push_back(uint8_t(nib(s[0]) * 16 + nib(s[1])));
  return b;
}

static void TestDecodeRoundTrip() {
  Group("decode_round_trip");
  CK(g_encoded.size() == pins::kFamilyCount);
  for (size_t f = 0; f < g_encoded.size(); ++f) {
    const Bytes& bl = g_encoded[f];
    int bad_mode = 0, four = 0, equal = 0;
    for (size_t i = 0; i + 8 <= bl.size(); i += 8) {
      const uint16_t c0 = Le16(&bl[i]), c1 = Le16(&bl[i + 2]);
      const uint32_t bits = Le32(&bl[i + 4]);
      if (c0 > c1) ++four;
      else if (c0 == c1 && bits == 0) ++equal;
      else ++bad_mode;
    }
    CKF(bad_mode == 0, "F%zu: %d blocks neither c0 > c1 nor c0 == c1 with indices 0 (%d four-colour, %d equal)", f + 1,
        bad_mode, four, equal);
    Bytes rgba(256 * 256 * 4 + 16, 0xCD);
    cg::DecodeDxt1(bl.data(), 64, 64, rgba.data());
    CKF(std::all_of(rgba.end() - 16, rgba.end(), [](uint8_t v) { return v == 0xCD; }),
        "F%zu: bytes written past the last pixel", f + 1);
    int transparent = 0;
    for (size_t p = 3; p < 256 * 256 * 4; p += 4) transparent += rgba[p] != 255;
    CKF(transparent == 0, "F%zu: %d pixels not opaque", f + 1, transparent);
  }
  // F7 holds all-black blocks (c0 == c1 == 0, indices 0): the encoder's c0 == c1 output shape is on the population
  {
    int equal = 0;
    if (g_encoded.size() > 6)
      for (size_t i = 0; i + 8 <= g_encoded[6].size(); i += 8)
        equal += Le16(&g_encoded[6][i]) == 0 && Le16(&g_encoded[6][i + 2]) == 0 && Le32(&g_encoded[6][i + 4]) == 0;
    CKF(equal > 0, "F7: %d blocks with c0 == c1 == 0 and indices 0", equal);
  }
  // hand-written blocks, 2 x 2: c0 > c1 (four colours), c0 < c1 (three colours and a transparent index 3), c0 == c1
  // (three-colour mode too), and c0 > c1 with the other index order. Expected: the tool's decode_blocks on them.
  Bytes bl(32);
  PutBlock(&bl[0], 0xA5C3, 0x1234, 0xE4E4E4E4u);   // indices 0 1 2 3 per row
  PutBlock(&bl[8], 0x1234, 0xA5C3, 0xE4E4E4E4u);
  PutBlock(&bl[16], 0x7BEF, 0x7BEF, 0xE4E4E4E4u);
  PutBlock(&bl[24], 0xF81F, 0x07E0, 0x1B1B1B1Bu);  // indices 3 2 1 0 per row
  static const char* const kRows[8] = {
      "a4ba18ff1044a4ff729246ff416b75ff1044a4ffa4ba18ff5a7f5eff00000000",
      "a4ba18ff1044a4ff729246ff416b75ff1044a4ffa4ba18ff5a7f5eff00000000",
      "a4ba18ff1044a4ff729246ff416b75ff1044a4ffa4ba18ff5a7f5eff00000000",
      "a4ba18ff1044a4ff729246ff416b75ff1044a4ffa4ba18ff5a7f5eff00000000",
      "7b7d7bff7b7d7bff7b7d7bff0000000055aa55ffaa55aaff00ff00ffff00ffff",
      "7b7d7bff7b7d7bff7b7d7bff0000000055aa55ffaa55aaff00ff00ffff00ffff",
      "7b7d7bff7b7d7bff7b7d7bff0000000055aa55ffaa55aaff00ff00ffff00ffff",
      "7b7d7bff7b7d7bff7b7d7bff0000000055aa55ffaa55aaff00ff00ffff00ffff",
  };
  Bytes want;
  for (const char* r : kRows) {
    const Bytes b = FromHex(r);
    want.insert(want.end(), b.begin(), b.end());
  }
  CK(want.size() == 256 && Sha1(want) == "5aa8a7d049ee8cf4a8d043cd4a2ff6ba4b2f5091");
  Bytes got(256 + 16, 0xCD);
  cg::DecodeDxt1(bl.data(), 2, 2, got.data());
  CK(std::all_of(got.end() - 16, got.end(), [](uint8_t v) { return v == 0xCD; }));
  got.resize(256);
  CK(got == want);
  // the same read in parts (pixel (x, y) at 4 * (8 * y + x)), so a failure says which rule moved
  auto pix = [&](int x, int y) { return std::vector<uint8_t>(got.begin() + 4 * (8 * y + x), got.begin() + 4 * (8 * y + x) + 4); };
  using V = std::vector<uint8_t>;
  CK(pix(2, 0) == V({0x72, 0x92, 0x46, 0xFF}) && pix(3, 1) == V({0x41, 0x6B, 0x75, 0xFF}));  // the two thirds
  CK(pix(6, 2) == V({0x5A, 0x7F, 0x5E, 0xFF}) && pix(7, 3) == V({0, 0, 0, 0}));  // c0 < c1: half, transparent black
  CK(pix(2, 4) == V({0x7B, 0x7D, 0x7B, 0xFF}) && pix(3, 5) == V({0, 0, 0, 0}));  // c0 == c1: index 3 transparent
  CK(pix(4, 6) == V({0x55, 0xAA, 0x55, 0xFF}) && pix(5, 7) == V({0xAA, 0x55, 0xAA, 0xFF}));  // other index order
}

// ---------------------------------------------------------------------------------------------------------------
// The synthetic Spartan file
// ---------------------------------------------------------------------------------------------------------------
//
// Resources, in table order: USER (8 bytes), textures 0..29, IBUF (24 bytes), textures 30..69 (70 TX2D; one more,
// texture 70, when ntex is 71), VBUF (32 bytes): the k-th TX2D is not resource k. Header padded to 0x1000 bytes (data
// section at byte 0x1000). Descriptor: 8 filler bytes and the six fetch-constant words (big-endian):
//   fc[0] = tiled << 31 | 0x01000002;  fc[1] = base | 0x300 | endian << 6 | fmt;  fc[2] = (w - 1) | (h - 1) << 13 | 5 << 26
//   fc[3] = 0x00D10000;  fc[4] = 0x12345438 | mip_max << 6 (bits 6..9 of the filler are 0: 0x12345438 & 0x3C0 == 0);
//   fc[5] = mip | 0xA55
// The twelve paint textures are DXT1, tiled, endian 1, of three sizes and a fourth (see kPaintSize); textures 10, 12,
// 21, 23 and 68 (neighbours of paint ones) are opaque DXT1 128x128 too; the others are DXT5 64x64, DXT1 64x64 or
// odd ones (not tiled, a mip address, endian 0, 20x20). Paint texture blocks: random bytes made opaque (c0 < c1: the
// two words swapped; c0 == c1: index word cleared; every 61st block forced to c0 == c1 first), placed by this file's
// own tiling loop (TiledBlockIndex, pinned by `tiled`) with each 16-bit word byte-swapped. Data: in the order
// (j * 37) % 69 for j = 0..68, texture 69 last and ending exactly at the end of the file; a 4096-byte gap of 0xEE
// after every fourth placed texture.

struct SpTex {
  uint32_t w = 64, h = 64, fmt = 0x14, endian = 1, tiled = 1, mip = 0, mip_max = 0, base = 0;
  uint32_t desc_len = 32;
  bool blocks_kind = false;  // the data is `blocks` (row-major LE DXT1 blocks), placed tiled
  Bytes blocks;
  uint32_t data_bytes = 0;  // bytes this file fills at base
};

struct SpLayout {
  std::vector<SpTex> tex;  // 70
  Bytes data;
  const char* magic = "XPR2";
  size_t ntex = 70;
  size_t truncate = 0;
};

static constexpr uint32_t kSpData0 = 0x1000;

// The paint texture numbers as the plan gives them (the fixture does not take them from the product).
static const int kPaintList[12] = {11, 22, 27, 31, 36, 42, 46, 52, 61, 63, 67, 69};

static bool IsPaint(int k) {
  return std::find(std::begin(kPaintList), std::end(kPaintList), k) != std::end(kPaintList);
}

// this file's own tiling: row-major LE blocks -> the file's bytes at dst (block n at TiledBlockIndex, words swapped)
static void PlaceTiled(uint8_t* dst, const Bytes& blocks, uint32_t bw, uint32_t bh) {
  for (uint32_t by = 0; by < bh; ++by)
    for (uint32_t bx = 0; bx < bw; ++bx) {
      const uint8_t* s = &blocks[(size_t(by) * bw + bx) * 8];
      uint8_t* d = dst + size_t(cg::TiledBlockIndex(bx, by, bw)) * 8;
      for (int i = 0; i < 4; ++i) {
        d[2 * i] = s[2 * i + 1];
        d[2 * i + 1] = s[2 * i];
      }
    }
}

static void Place(SpLayout& L, int k) {
  const SpTex& t = L.tex[k];
  if (t.blocks_kind) PlaceTiled(L.data.data() + t.base, t.blocks, t.w / 4, t.h / 4);
}

struct FixCounts {
  int blocks = 0, swapped = 0, cleared = 0;
};

static Bytes OpaqueBlocks(uint32_t nblocks, Lcg& rng, FixCounts& fc) {
  Bytes b(size_t(nblocks) * 8);
  for (uint32_t i = 0; i < nblocks; ++i) {
    uint8_t* p = &b[size_t(i) * 8];
    for (int j = 0; j < 8; ++j) p[j] = uint8_t(rng.Next());
    if (i % 61 == 0) p[2] = p[0], p[3] = p[1];
    ++fc.blocks;
    const uint16_t c0 = Le16(p), c1 = Le16(p + 2);
    if (c0 < c1) {
      std::swap(p[0], p[2]);
      std::swap(p[1], p[3]);
      ++fc.swapped;
    } else if (c0 == c1) {
      p[4] = p[5] = p[6] = p[7] = 0;
      ++fc.cleared;
    }
  }
  return b;
}

static const uint32_t kPaintSize[12][2] = {{128, 128}, {256, 128}, {128, 256}, {128, 128}, {256, 256}, {128, 128},
                                           {128, 128}, {256, 128}, {128, 128}, {128, 256}, {128, 128}, {128, 128}};

static FixCounts g_fix;  // what the opaque fix touched in the good layout (reported)

static SpLayout GoodSpLayout() {
  SpLayout L;
  L.tex.resize(71);  // texture 70 exists only when ntex is 71
  Lcg rng{0xC0DE};
  FixCounts fc;
  for (int i = 0; i < 12; ++i) {
    SpTex& t = L.tex[kPaintList[i]];
    t.w = kPaintSize[i][0], t.h = kPaintSize[i][1], t.fmt = 0x12, t.blocks_kind = true;
    t.blocks = OpaqueBlocks((t.w / 4) * (t.h / 4), rng, fc);
    t.data_bytes = uint32_t(t.blocks.size());
  }
  for (int k : {10, 12, 21, 23, 68}) {
    SpTex& t = L.tex[k];
    t.w = 128, t.h = 128, t.fmt = 0x12, t.blocks_kind = true;
    FixCounts unused;
    t.blocks = OpaqueBlocks(32 * 32, rng, unused);
    t.data_bytes = uint32_t(t.blocks.size());
  }
  for (int k = 0; k < 71; ++k) {
    SpTex& t = L.tex[k];
    if (t.blocks_kind) continue;
    if (k % 3 == 0) t.fmt = 0x12;  // DXT1 64x64, 2048 bytes
    t.data_bytes = t.fmt == 0x12 ? 2048 : 4096;
  }
  L.tex[13].tiled = 0;
  L.tex[14].mip = 0x7000, L.tex[14].mip_max = 2;
  L.tex[15].endian = 0;
  L.tex[16].w = 20, L.tex[16].h = 20, L.tex[16].data_bytes = 200;
  g_fix = fc;
  // address order
  std::vector<int> order;
  for (int j = 0; j < 69; ++j) order.push_back((j * 37) % 69);
  order.push_back(70);
  order.push_back(69);
  uint32_t pos = 0;
  int placed = 0;
  for (int k : order) {
    SpTex& t = L.tex[k];
    t.base = pos;
    const uint32_t slot = k == 69 ? t.data_bytes : (t.data_bytes + 0xFFF) & ~0xFFFu;
    L.data.resize(pos + slot, 0xEE);
    if (!t.blocks_kind)
      for (uint32_t i = 0; i < t.data_bytes; ++i) L.data[pos + i] = uint8_t(rng.Next());
    pos += slot;
    if (++placed % 4 == 0 && k != 69) {
      L.data.resize(pos + 0x1000, 0xEE);
      pos += 0x1000;
    }
  }
  for (int k = 0; k < 71; ++k) Place(L, k);
  return L;
}

static Bytes SpDescriptor(const SpTex& t) {
  Bytes d;
  for (int i = 0; i < 8; ++i) d.push_back(uint8_t(0xD0 + i));
  Put32(d, (t.tiled << 31) | 0x01000002u);
  Put32(d, t.base | 0x300u | (t.endian << 6) | t.fmt);
  Put32(d, (t.w - 1) | ((t.h - 1) << 13) | (5u << 26));
  Put32(d, 0x00D10000u);
  Put32(d, 0x12345438u | (t.mip_max << 6));
  Put32(d, t.mip | 0xA55u);
  d.resize(t.desc_len);
  return d;
}

static Bytes SpPack(const SpLayout& L) {
  struct R {
    const char* type;
    Bytes blob;
  };
  std::vector<R> rs;
  rs.push_back({"USER", Bytes(8, 0x55)});
  for (size_t k = 0; k < L.ntex; ++k) {
    if (k == 30) rs.push_back({"IBUF", Bytes(24, 0x66)});
    rs.push_back({"TX2D", SpDescriptor(L.tex[k])});
  }
  rs.push_back({"VBUF", Bytes(32, 0x77)});
  const uint32_t n = uint32_t(rs.size());
  Bytes data(L.data.begin(), L.data.end() - L.truncate);
  Bytes f;
  for (int i = 0; i < 4; ++i) f.push_back(uint8_t(L.magic[i]));
  Put32(f, kSpData0 - 12);
  Put32(f, uint32_t(data.size()));
  Put32(f, n);
  uint32_t at = 16 + 16 * n;
  for (const R& r : rs) {
    for (int i = 0; i < 4; ++i) f.push_back(uint8_t(r.type[i]));
    Put32(f, at - 12);
    Put32(f, uint32_t(r.blob.size()));
    Put32(f, 0);
    at += uint32_t(r.blob.size());
  }
  for (const R& r : rs) f.insert(f.end(), r.blob.begin(), r.blob.end());
  f.resize(kSpData0, 0);
  f.insert(f.end(), data.begin(), data.end());
  return f;
}

// tile(EncodeDxt1(Repaint(RGB of DecodeDxt1(blocks)))) as row-major LE blocks
static Bytes RepaintBlocks(const Bytes& blocks, uint32_t w, uint32_t h, const cg::SpartanRecipe& r) {
  const size_t px = size_t(w) * h;
  Bytes rgba(px * 4), rgb(px * 3), out(px / 2);
  cg::DecodeDxt1(blocks.data(), w / 4, h / 4, rgba.data());
  for (size_t i = 0; i < px; ++i)
    for (int c = 0; c < 3; ++c) rgb[3 * i + c] = rgba[4 * i + c];
  cg::Repaint(r, rgb.data(), rgb.data(), px);
  cg::EncodeDxt1(rgb.data(), w, h, out.data());
  return out;
}

// The expected output, from this file's own knowledge of where each texture's blocks are.
static Bytes SpExpected(const SpLayout& L, const Bytes& src, const cg::SpartanRecipe& r) {
  Bytes e = src;
  for (int k : kPaintList) {
    const SpTex& t = L.tex[k];
    PlaceTiled(e.data() + kSpData0 + t.base, RepaintBlocks(t.blocks, t.w, t.h, r), t.w / 4, t.h / 4);
  }
  return e;
}

static bool RangeEq(const Bytes& a, const Bytes& b, size_t at, size_t n) {
  return at + n <= a.size() && at + n <= b.size() && std::equal(a.begin() + at, a.begin() + at + n, b.begin() + at);
}

// ---------------------------------------------------------------------------------------------------------------
// make_spartan_synthetic
// ---------------------------------------------------------------------------------------------------------------

static void TestMakeSpartanSynthetic() {
  Group("make_spartan_synthetic");
  const SpLayout L = GoodSpLayout();
  const Bytes src = SpPack(L);
  std::printf("   fixture: %d paint blocks, %d had their words swapped, %d (c0 == c1) had their index word cleared\n",
              g_fix.blocks, g_fix.swapped, g_fix.cleared);
  CKF(g_fix.swapped > 1000 && g_fix.cleared > 100, "fix counts: swapped %d cleared %d", g_fix.swapped, g_fix.cleared);
  // fixture preconditions
  {
    const tp::Xpr x = tp::Xpr::Parse(Sp(src));
    CK(x.res.size() == 73 && x.OfType(tp::MakeFourcc("TX2D")).size() == 70);
    CK(x.hs && 12 + *x.hs == kSpData0);
    CK(src.size() == size_t(kSpData0) + L.tex[69].base + L.tex[69].data_bytes);  // 69 ends at the end of the file
  }
  int descending = 0, wide = 0, high = 0, square = 0;
  for (int i = 0; i < 12; ++i) {
    const SpTex& t = L.tex[kPaintList[i]];
    if (i < 11 && L.tex[kPaintList[i + 1]].base < t.base) ++descending;
    wide += t.w == 256 && t.h == 128;
    high += t.w == 128 && t.h == 256;
    square += t.w == 128 && t.h == 128;
  }
  CKF(descending >= 3 && wide >= 1 && high >= 1 && square >= 1, "descending %d wide %d high %d square %d", descending,
      wide, high, square);
  const cg::SpartanRecipe recipes[2] = {cg::kH3Pink, TestRecipe(1)};
  const char* const names[2] = {"pink", "t2"};
  Bytes outs[2];
  for (int ri = 0; ri < 2; ++ri) {
    const cg::SpartanRecipe& r = recipes[ri];
    std::string why;
    const std::optional<Bytes> out = cg::MakeSpartan(Sp(src), r, &why);
    const Bytes want = SpExpected(L, src, r);
    // each of the twelve ranges changes under this recipe (a recipe that leaves one alone would prove nothing there)
    int same_paint = 0;
    for (int k : kPaintList) same_paint += RangeEq(want, src, kSpData0 + L.tex[k].base, L.tex[k].data_bytes);
    CKF(same_paint == 0, "%s: %d paint ranges the recipe does not change", names[ri], same_paint);
    CKF(out.has_value(), "%s: refused: %s", names[ri], why.c_str());
    if (!out) continue;
    CKF(out->size() == src.size(), "%s: size %zu, source %zu", names[ri], out->size(), src.size());
    if (out->size() != src.size()) continue;
    outs[ri] = *out;
    CKF(*out == want, "%s: output differs from the expected bytes", names[ri]);
    CK(RangeEq(*out, src, 0, kSpData0));  // header and descriptors
    int other_moved = 0, paint_wrong = 0;
    for (int k = 0; k < 70; ++k) {
      const SpTex& t = L.tex[k];
      const size_t a = kSpData0 + t.base;
      if (IsPaint(k)) paint_wrong += !RangeEq(*out, want, a, t.data_bytes);
      else other_moved += !RangeEq(*out, src, a, t.data_bytes);
    }
    CKF(other_moved == 0, "%s: %d of the 58 other textures changed", names[ri], other_moved);
    CKF(paint_wrong == 0, "%s: %d paint textures unlike the expected bytes", names[ri], paint_wrong);
    // the gaps (0xEE) between textures
    size_t gap_moved = 0;
    {
      std::vector<uint8_t> covered(src.size(), 0);
      for (int k = 0; k < 70; ++k)
        for (uint32_t i = 0; i < L.tex[k].data_bytes; ++i) covered[kSpData0 + L.tex[k].base + i] = 1;
      for (size_t i = kSpData0; i < src.size(); ++i) gap_moved += !covered[i] && (*out)[i] != src[i];
    }
    CKF(gap_moved == 0, "%s: %zu gap bytes changed", names[ri], gap_moved);
  }
  CK(!outs[0].empty() && !outs[1].empty() && outs[0] != outs[1]);
  // Shared range (the tool accepts it): texture 69 has the base and the blocks of texture 67. Both are decoded from the
  // source, so the range holds the repaint of the source once; decoding 69 from the output being built would repaint
  // it twice.
  {
    SpLayout S = L;
    S.tex[69].base = S.tex[67].base;
    S.tex[69].blocks = S.tex[67].blocks;
    CK(S.tex[69].w == S.tex[67].w && S.tex[69].h == S.tex[67].h);
    const Bytes ssrc = SpPack(S);
    const SpTex& t = S.tex[67];
    const Bytes once = RepaintBlocks(t.blocks, t.w, t.h, cg::kH3Pink);
    const Bytes twice = RepaintBlocks(once, t.w, t.h, cg::kH3Pink);
    CK(once != twice);  // precondition: the double repaint differs
    Bytes want = ssrc;
    for (int k : kPaintList)
      if (k != 69) PlaceTiled(want.data() + kSpData0 + S.tex[k].base, RepaintBlocks(S.tex[k].blocks, S.tex[k].w, S.tex[k].h, cg::kH3Pink), S.tex[k].w / 4, S.tex[k].h / 4);
    std::string why;
    const std::optional<Bytes> out = cg::MakeSpartan(Sp(ssrc), cg::kH3Pink, &why);
    CKF(out.has_value() && *out == want, "shared range: refused=%d why '%s'", int(!out.has_value()), why.c_str());
  }
#if defined(_M_X64) || defined(__x86_64__)
  // The same bytes whatever control word the caller runs under. Precondition: under round toward zero the expected
  // computation itself (Repaint and EncodeDxt1 called directly) differs.
  {
    const Bytes want = SpExpected(L, src, TestRecipe(1));
    const unsigned saved = _mm_getcsr();
    _mm_setcsr(saved | 0x6000u);  // rounding control 11: toward zero
    const Bytes want_rz = SpExpected(L, src, TestRecipe(1));
    const std::optional<Bytes> rz = cg::MakeSpartan(Sp(src), TestRecipe(1), nullptr);
    const unsigned during = _mm_getcsr();
    _mm_setcsr(saved);
    CK(want_rz != want);
    CK(rz.has_value() && *rz == want);
    CK((during & 0x6000u) == 0x6000u);
  }
#endif
}

// ---------------------------------------------------------------------------------------------------------------
// make_spartan_refusals: one row per refusal, each differing from the good synthetic file in one property; the good
// file is the accepted control. Properties of textures outside kPaintTextures never refuse.
// ---------------------------------------------------------------------------------------------------------------

static void SpRefused(const char* name, const Bytes& f, const cg::SpartanRecipe& r = cg::kH3Pink,
                      const char* want_why = nullptr) {
  std::string why;
  const std::optional<Bytes> out = cg::MakeSpartan(Sp(f), r, &why);
  CKF(!out.has_value() && !why.empty(), "%s: accepted=%d why '%s'", name, int(out.has_value()), why.c_str());
  if (want_why) CKF(why.rfind(want_why, 0) == 0, "%s: why '%s', want it to start '%s'", name, why.c_str(), want_why);
}

static std::optional<Bytes> SpAccepted(const char* name, const Bytes& f, const cg::SpartanRecipe& r = cg::kH3Pink) {
  std::string why;
  std::optional<Bytes> out = cg::MakeSpartan(Sp(f), r, &why);
  CKF(out.has_value() && out->size() == f.size(), "%s: refused: %s", name, why.c_str());
  return out;
}

static void TestMakeSpartanRefusals() {
  Group("make_spartan_refusals");
  const SpLayout good = GoodSpLayout();
  const Bytes gf = SpPack(good);
  const std::optional<Bytes> good_out = SpAccepted("good file", gf);
  CK(cg::MakeSpartan(Sp(gf), cg::kH3Pink, nullptr).has_value());
  auto with = [&](auto&& edit) {
    SpLayout L = good;
    edit(L);
    return SpPack(L);
  };
  SpRefused("bad magic", with([](SpLayout& L) { L.magic = "XPR3"; }), cg::kH3Pink, "assert ");
  SpRefused("69 textures", with([](SpLayout& L) { L.ntex = 69; }), cg::kH3Pink, "the file has 69 textures, fewer than 70");
  SpRefused("texture 36 DXT5", with([](SpLayout& L) { L.tex[36].fmt = 0x14; }), cg::kH3Pink, "texture 36: format 20, not DXT1 (18)");
  SpRefused("texture 36 not tiled", with([](SpLayout& L) { L.tex[36].tiled = 0; }), cg::kH3Pink, "texture 36: not tiled");
  SpRefused("texture 36 endian 0", with([](SpLayout& L) { L.tex[36].endian = 0; }), cg::kH3Pink, "texture 36: endian 0, not 1");
  SpRefused("texture 36 endian 2", with([](SpLayout& L) { L.tex[36].endian = 2; }), cg::kH3Pink, "texture 36: endian 2, not 1");
  SpRefused("texture 36 mip address", with([](SpLayout& L) { L.tex[36].mip = 0x5000; }), cg::kH3Pink, "texture 36: has a mip address");
  SpRefused("texture 36 mip max 3, no mip address", with([](SpLayout& L) { L.tex[36].mip_max = 3; }), cg::kH3Pink, "texture 36: mip max 3, not 0");
  SpRefused("texture 22 width 192 (48 blocks)", with([](SpLayout& L) { L.tex[22].w = 192; }), cg::kH3Pink, "texture 22: width 192 is not a multiple of 32 blocks");
  SpRefused("texture 27 height 192 (48 blocks)", with([](SpLayout& L) { L.tex[27].h = 192; }), cg::kH3Pink, "texture 27: height 192 is not a multiple of 32 blocks");
  SpRefused("texture 11 width 130 (32 blocks)", with([](SpLayout& L) { L.tex[11].w = 130; }), cg::kH3Pink, "texture 11: width 130 is not a multiple of 4");
  SpRefused("texture 11 height 131 (32 blocks)", with([](SpLayout& L) { L.tex[11].h = 131; }), cg::kH3Pink, "texture 11: height 131 is not a multiple of 4");
  SpRefused("data truncated by 1 byte inside texture 69", with([](SpLayout& L) { L.truncate = 1; }), cg::kH3Pink, "texture 69: its blocks run past the end of the file");
  SpRefused("texture 36 base 0xFFFFF000", with([](SpLayout& L) { L.tex[36].base = 0xFFFFF000u; }), cg::kH3Pink, "texture 36: its blocks run past the end of the file");
  SpRefused("texture 31 descriptor of 20 bytes", with([](SpLayout& L) { L.tex[31].desc_len = 20; }));
  // a transparent texel: c0 < c1 with an index 3 (pixel 7 of block 5 of texture 42), and c0 == c1 with an index 3
  SpRefused("texture 42 transparent texel (c0 < c1)", with([](SpLayout& L) {
              PutBlock(&L.tex[42].blocks[5 * 8], 0x1234, 0xA5C3, 3u << 14);
              Place(L, 42);
            }), cg::kH3Pink, "texture 42: has transparent texels");
  SpRefused("texture 61 transparent texel (c0 == c1)", with([](SpLayout& L) {
              PutBlock(&L.tex[61].blocks[200 * 8], 0x7BEF, 0x7BEF, 0xC0000000u);
              Place(L, 61);
            }), cg::kH3Pink, "texture 61: has transparent texels");
  {
    const Bytes f = with([](SpLayout& L) { L.tex[36].fmt = 0x14; });
    CK(!cg::MakeSpartan(Sp(f), cg::kH3Pink, nullptr).has_value());  // why may be null on a refusal too
  }
  // accepted: more than 70 textures; a three-colour block with no index 3 (opaque); properties of other textures
  SpAccepted("71 textures", with([](SpLayout& L) { L.ntex = 71; }));
  SpAccepted("texture 42 c0 < c1 without an index 3", with([](SpLayout& L) {
               PutBlock(&L.tex[42].blocks[5 * 8], 0x1234, 0xA5C3, 0x24924924u);  // indices 0, 1, 2 only
               Place(L, 42);
             }));
  SpAccepted("texture 10 DXT5", with([](SpLayout& L) { L.tex[10].fmt = 0x14; }));
  SpAccepted("texture 12 mip address and mip max", with([](SpLayout& L) { L.tex[12].mip = 0x9000, L.tex[12].mip_max = 4; }));
  SpAccepted("texture 23 20x20", with([](SpLayout& L) { L.tex[23].w = 20, L.tex[23].h = 20; }));
  SpAccepted("texture 68 not tiled, endian 0", with([](SpLayout& L) { L.tex[68].tiled = 0, L.tex[68].endian = 0; }));
  SpAccepted("texture 21 base 0xFFFFF000", with([](SpLayout& L) { L.tex[21].base = 0xFFFFF000u; }));
  // recipes outside Repaint's domain
  const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
  auto rc = [](auto&& edit) {
    cg::SpartanRecipe r = cg::kH3Pink;
    edit(r);
    return r;
  };
  SpRefused("hue_shift 0.01", gf, rc([](cg::SpartanRecipe& r) { r.hue_shift = 0.01; }), "recipe: hue_shift above 0");
  SpRefused("hue_shift -1.01", gf, rc([](cg::SpartanRecipe& r) { r.hue_shift = -1.01; }), "recipe: hue_shift below -1 or NaN");
  SpRefused("hue_shift NaN", gf, rc([&](cg::SpartanRecipe& r) { r.hue_shift = nan; }), "recipe: hue_shift below -1 or NaN");
  SpRefused("vref 0", gf, rc([](cg::SpartanRecipe& r) { r.vref = 0.0; }), "recipe: vref not above 0, or NaN");
  SpRefused("vref 1", gf, rc([](cg::SpartanRecipe& r) { r.vref = 1.0; }), "recipe: vref not below 1");
  SpRefused("vref NaN", gf, rc([&](cg::SpartanRecipe& r) { r.vref = nan; }), "recipe: vref not above 0, or NaN");
  SpRefused("saturation -0.1", gf, rc([](cg::SpartanRecipe& r) { r.saturation = -0.1; }), "recipe: saturation negative or NaN");
  SpRefused("saturation inf", gf, rc([&](cg::SpartanRecipe& r) { r.saturation = inf; }), "recipe: saturation infinite");
  SpRefused("saturation NaN", gf, rc([&](cg::SpartanRecipe& r) { r.saturation = nan; }), "recipe: saturation negative or NaN");
  SpRefused("brightness -0.1", gf, rc([](cg::SpartanRecipe& r) { r.brightness = -0.1; }), "recipe: brightness negative or NaN");
  SpRefused("brightness inf", gf, rc([&](cg::SpartanRecipe& r) { r.brightness = inf; }), "recipe: brightness infinite");
  SpRefused("brightness NaN", gf, rc([&](cg::SpartanRecipe& r) { r.brightness = nan; }), "recipe: brightness negative or NaN");
  SpRefused("amount NaN", gf, rc([&](cg::SpartanRecipe& r) { r.amount = nan; }), "recipe: amount not finite");
  SpRefused("amount inf", gf, rc([&](cg::SpartanRecipe& r) { r.amount = inf; }), "recipe: amount not finite");
  SpRefused("amount -inf", gf, rc([&](cg::SpartanRecipe& r) { r.amount = -inf; }), "recipe: amount not finite");
  // the domain's edges are accepted; amount is clamped to 0..1, not refused
  SpAccepted("hue_shift -1", gf, rc([](cg::SpartanRecipe& r) { r.hue_shift = -1.0; }));
  SpAccepted("saturation 0, brightness 0", gf, rc([](cg::SpartanRecipe& r) { r.saturation = 0.0, r.brightness = 0.0; }));
  const std::optional<Bytes> a5 = SpAccepted("amount 5", gf, rc([](cg::SpartanRecipe& r) { r.amount = 5.0; }));
  CK(a5 && good_out && *a5 == *good_out);  // amount 5 is amount 1 (the pink recipe's)
  const std::optional<Bytes> am3 = SpAccepted("amount -3", gf, rc([](cg::SpartanRecipe& r) { r.amount = -3.0; }));
  const std::optional<Bytes> a0 = SpAccepted("amount 0", gf, rc([](cg::SpartanRecipe& r) { r.amount = 0.0; }));
  CK(am3 && a0 && *am3 == *a0 && *a0 != *good_out);
#if defined(_M_X64) || defined(__x86_64__)
  // The caller's control word is back after a REFUSAL thrown inside the job: the texture count refusal is raised in
  // RunJob, under RunUnderConvertEnv, so only the restore on its exception path puts the caller's word back. The
  // caller's rounding field (toward zero) differs from the conversion word's (to nearest, 0x1F80).
  {
    const Bytes f69 = with([](SpLayout& L) { L.ntex = 69; });
    const unsigned saved = _mm_getcsr();
    _mm_setcsr(saved | 0x6000u);  // rounding control 11: toward zero
    std::string why;
    const std::optional<Bytes> out = cg::MakeSpartan(Sp(f69), cg::kH3Pink, &why);
    const unsigned after = _mm_getcsr();
    _mm_setcsr(saved);
    CKF(!out.has_value() && why.rfind("the file has 69 textures, fewer than 70", 0) == 0,
        "refusal inside the job: accepted=%d why '%s'", int(out.has_value()), why.c_str());
    CKF((after & 0x6000u) == 0x6000u, "control word after a refusal inside the job: 0x%04X", after);
  }
  // Repaint's domain is tested under the conversion environment, not the caller's: with denormals-are-zero set by the
  // caller, a subnormal vref (strictly inside (0, 1)) is accepted with the same bytes as without it, and the caller's
  // word keeps its denormals-are-zero bit.
  {
    const cg::SpartanRecipe sub = rc([](cg::SpartanRecipe& r) { r.vref = 1e-310; });
    std::string why_plain;
    const std::optional<Bytes> plain = cg::MakeSpartan(Sp(gf), sub, &why_plain);
    CKF(plain.has_value(), "vref 1e-310 refused without denormals-are-zero: %s", why_plain.c_str());
    const unsigned saved = _mm_getcsr();
    _mm_setcsr(saved | 0x0040u);  // denormals-are-zero
    volatile double probe = 1e-310;
    const bool daz_sees_positive = probe > 0.0;
    std::string why_daz;
    const std::optional<Bytes> daz = cg::MakeSpartan(Sp(gf), sub, &why_daz);
    const unsigned after = _mm_getcsr();
    _mm_setcsr(saved);
    CK(!daz_sees_positive);  // precondition: under the caller's word the subnormal compares as zero
    CKF(daz.has_value(), "vref 1e-310 under denormals-are-zero: refused: %s", why_daz.c_str());
    CK(daz && plain && *daz == *plain);
    CKF((after & 0x0040u) == 0x0040u, "control word after the call: 0x%04X", after);
  }
#endif
}

// ---------------------------------------------------------------------------------------------------------------
// make_by_name: the first seven slots' names, each giving MakeAlpha / MakeSpartan with its own recipe (the seven direct outputs
// are first shown pairwise different within each kind, so two swapped names are visible); unknown names refuse.
// ---------------------------------------------------------------------------------------------------------------

static void TestMakeByName() {
  Group("make_by_name");
  const Bytes asrc = Pack(GoodLayout());
  const Bytes ssrc = SpPack(GoodSpLayout());
  std::optional<Bytes> direct[7] = {cg::MakeAlpha(Sp(asrc), cg::kAlphaRed, nullptr),
                                    cg::MakeAlpha(Sp(asrc), cg::kAlphaBlue, nullptr),
                                    cg::MakeAlpha(Sp(asrc), cg::kAlphaLilac, nullptr),
                                    cg::MakeSpartan(Sp(ssrc), cg::kH3Pink, nullptr),
                                    cg::MakeSpartan(Sp(ssrc), cg::kH3Orchid, nullptr),
                                    cg::MakeSpartan(Sp(ssrc), cg::kH2Orange, nullptr),
                                    cg::MakeSpartan(Sp(ssrc), cg::kH2Cyan, nullptr)};
  static const char* const kNames[7] = {"alpha_red",         "alpha_blue",        "alpha_lilac",    "spartan_h3_pink",
                                        "spartan_h3_orchid", "spartan_h2_orange", "spartan_h2_cyan"};
  int missing = 0, same = 0;
  for (int i = 0; i < 7; ++i) missing += !direct[i].has_value();
  CKF(missing == 0, "%d direct outputs missing", missing);
  if (missing) return;
  for (int i = 0; i < 7; ++i)
    for (int j = i + 1; j < 7; ++j) same += (i < 3) == (j < 3) && *direct[i] == *direct[j];
  CKF(same == 0, "%d pairs of direct outputs of one kind are equal", same);
  for (int i = 0; i < 7; ++i) {
    std::string why;
    const std::optional<Bytes> got = cg::Make(kNames[i], Sp(i < 3 ? asrc : ssrc), &why);
    CKF(got.has_value() && *got == *direct[i], "%s: refused=%d why '%s', or unlike its recipe's output", kNames[i],
        int(!got.has_value()), why.c_str());
  }
  for (const char* bad : {"alpha_green", "", "Alpha_Red", "spartan_h3_pink ", "spartan_h2_cyan2"}) {
    std::string why;
    const std::optional<Bytes> got = cg::Make(bad, Sp(ssrc), &why);
    CKF(!got.has_value() && !why.empty(), "'%s': accepted=%d why '%s'", bad, int(got.has_value()), why.c_str());
  }
  CK(!cg::Make("alpha_green", Sp(asrc), nullptr).has_value());
  // a Spartan name on the Alpha source: texture 11 there is DXT5; an Alpha name on the Spartan source: 70 textures
  {
    std::string why;
    const bool sp_no = !cg::Make("spartan_h3_pink", Sp(asrc), &why).has_value(); CKF(sp_no && why == "texture 11: format 20, not DXT1 (18)",
        "why '%s'", why.c_str());
    why.clear();
    const bool al_no = !cg::Make("alpha_red", Sp(ssrc), &why).has_value(); CKF(al_no && why == "the file has 70 textures, not 144", "why '%s'",
        why.c_str());
  }
}

// ---------------------------------------------------------------------------------------------------------------
// source_table: cg::kSources against colour_costumes::Slots() and the chrthree.afs numbering (file = 405 + entry);
// Make is driven by the names of Slots() (ruling G26 M3).
// ---------------------------------------------------------------------------------------------------------------

namespace cc = doa4::colour_costumes;
namespace fs = std::filesystem;

static bool IsLowerHex40(const char* s) {
  if (!s || std::strlen(s) != 40) return false;
  for (const char* p = s; *p; ++p)
    if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f'))) return false;
  return true;
}

static void TestSourceTable() {
  Group("source_table");
  const cc::SlotTable& slots = cc::Slots();
  CKF(std::size(cg::kSources) == cc::kSlotCount && slots.size() == cc::kSlotCount, "kSources %zu rows, Slots() %zu",
      std::size(cg::kSources), slots.size());
  if (std::size(cg::kSources) != slots.size()) return;
  int metal = 0;
  for (size_t i = 0; i < slots.size(); ++i) {
    const cg::SourceDef& s = cg::kSources[i];
    CKF(std::string_view(s.slot) == slots[i].name, "row %zu: kSources '%s', Slots() '%s'", i, s.slot, slots[i].name);
    CKF(s.file == slots[i].stand_in_file, "row %zu (%s): file %u, Slots() stand-in %u", i, s.slot, unsigned(s.file),
        unsigned(slots[i].stand_in_file));
    CKF(s.file == 405 + s.afs_entry, "row %zu (%s): file %u is not 405 + entry %u", i, s.slot, unsigned(s.file),
        unsigned(s.afs_entry));
    CKF(IsLowerHex40(s.sha1), "row %zu (%s): SHA-1 '%s' is not 40 lower-case hex digits", i, s.slot, s.sha1);
    // the second source, the metal: Spartan's art slots only
    if (slots[i].character == 18 && doa4::costume_art::IsArtSlot(s.slot)) {
      ++metal;
      CKF(s.metal_file == 405 + s.metal_entry && s.metal_entry != s.afs_entry && s.metal_size != 0 &&
              IsLowerHex40(s.metal_sha1),
          "row %zu (%s): metal file %u, entry %u", i, s.slot, unsigned(s.metal_file), unsigned(s.metal_entry));
    } else {
      CKF(!s.metal_sha1 && !s.metal_file && !s.metal_entry && !s.metal_size, "row %zu (%s) has metal", i, s.slot);
    }
  }
  CKF(metal == 4, "%d rows with metal", metal);
  // rows of one file agree on entry, size and SHA-1 (and the table has such rows: Alpha's rows share file 427)
  int shared_pairs = 0, disagree = 0;
  for (size_t i = 0; i < slots.size(); ++i)
    for (size_t j = i + 1; j < slots.size(); ++j) {
      const cg::SourceDef &a = cg::kSources[i], &b = cg::kSources[j];
      if (a.file != b.file) continue;
      ++shared_pairs;
      if (a.afs_entry != b.afs_entry || a.size != b.size || std::string_view(a.sha1) != b.sha1) {
        ++disagree;
        std::printf("   rows %zu and %zu (file %u) disagree\n", i, j, unsigned(a.file));
      }
    }
  CKF(shared_pairs >= 3, "%d pairs of rows share a file (three of Alpha's rows give 3)", shared_pairs);
  CKF(disagree == 0, "%d pairs of rows of one file disagree on entry, size or SHA-1", disagree);
  // Make by the names of Slots(): a colour is accepted on the synthetic source of its kind (character 16 = Alpha-152), a
  // costume of the art pack is not Make's
  const Bytes asrc = Pack(GoodLayout());
  const Bytes ssrc = SpPack(GoodSpLayout());
  int art = 0;
  for (const cc::SlotDef& d : slots) {
    CKF(d.character == 16 || d.character == 18, "%s: character %u", d.name, unsigned(d.character));
    std::string why;
    const std::optional<Bytes> got = cg::Make(d.name, Sp(d.character == 16 ? asrc : ssrc), &why);
    const bool is_art = doa4::costume_art::IsArtSlot(d.name);
    art += is_art ? 1 : 0;
    CKF(got.has_value() == !is_art, "Make('%s') on its kind's synthetic source: %s", d.name, got ? "made" : why.c_str());
  }
  CKF(art == 10, "%d art slots", art);
}

static void TestSlotGenerator() {
  Group("slot_generator");
  // A colour: Make's own result, and its own reason. The metal of another slot changes nothing.
  const Bytes asrc = Pack(GoodLayout());
  const Bytes none;
  std::string why, want_why;
  const std::optional<Bytes> want = cg::Make("alpha_red", Sp(asrc), &want_why);
  const std::optional<Bytes> got = cc::MakeSlotFile("alpha_red", Sp(asrc), Sp(none), &why);
  CK(want.has_value() && got.has_value() && *got == *want);
  CK(!cg::Make("alpha_red", Sp(none), &want_why) && !cc::MakeSlotFile("alpha_red", Sp(none), Sp(none), &why) &&
     !why.empty() && why == want_why);
  CK(!cg::Make("no_such_slot", Sp(asrc), &want_why) && !cc::MakeSlotFile("no_such_slot", Sp(asrc), Sp(none), &why) &&
     !why.empty() && why == want_why);
  // An art slot: refused by the art pack's own reasons, never by Make's "no such name". That it gives the costume, from
  // both sources, real_files checks.
  const doa4::costume_art::Pack* pack = doa4::costume_art::BuiltIn(&why);
  CKF(pack != nullptr, "the built-in pack: %s", why.c_str());
  if (!pack) return;
  for (const char* slot : {"alpha_santa", "spartan_santa"}) {
    std::string pack_why, make_why;
    CK(!doa4::costume_art::Make(*pack, slot, Sp(asrc), Sp(none), &pack_why) && !pack_why.empty());
    CK(!cg::Make(slot, Sp(asrc), &make_why) && make_why != pack_why);  // fixture: the two reasons can be told apart
    CK(!cc::MakeSlotFile(slot, Sp(asrc), Sp(none), &why));
    CKF(why == pack_why, "%s: '%s', the pack's '%s'", slot, why.c_str(), pack_why.c_str());
  }
}

// ---------------------------------------------------------------------------------------------------------------
// The teleport light: RecolourLightDxt1 and AlphaRecipeFor. Expected values (kLightPin, kLightSample) come from the
// private reference efc_recolour.py (its recolour565 and remap, and its build() rule for DXT1 blocks) through
// colourgen_pins.h; the block sets are synthetic. A block here is 8 bytes in the file's byte order: c0 and c1
// big-endian, then the four index bytes (an index word below is those four bytes read big-endian).
// ---------------------------------------------------------------------------------------------------------------

static void PutLightBlock(uint8_t* p, uint16_t c0, uint16_t c1, uint32_t idx) {
  p[0] = uint8_t(c0 >> 8), p[1] = uint8_t(c0 & 0xFF), p[2] = uint8_t(c1 >> 8), p[3] = uint8_t(c1 & 0xFF);
  p[4] = uint8_t(idx >> 24), p[5] = uint8_t(idx >> 16), p[6] = uint8_t(idx >> 8), p[7] = uint8_t(idx);
}

static std::string Hex8(const uint8_t* p) {
  char s[24];
  std::snprintf(s, sizeof s, "%02X%02X %02X%02X %02X%02X%02X%02X", p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]);
  return s;
}

static std::span<uint8_t> MutSp(Bytes& b, size_t n) { return std::span<uint8_t>(b.data(), n); }

// kLightPin's set: c0 = 0..65535 outer, c1 inner over 0x0000, c0 - 1, c0, c0 + 1, 0xFFFF (mod 2**16), index bytes
// E4 E4 E4 E4. Its c1 = c0 + 1 rows are three-colour blocks, c1 = c0 - 1 four-colour ones, c1 = c0 equal endpoints.
static constexpr size_t kLightSetBlocks = 65536 * 5;

static Bytes LightSet() {
  Bytes b(kLightSetBlocks * 8);
  size_t k = 0;
  for (uint32_t c0 = 0; c0 < 65536; ++c0)
    for (const uint32_t c1 : {0u, (c0 - 1) & 0xFFFFu, c0, (c0 + 1) & 0xFFFFu, 0xFFFFu})
      PutLightBlock(b.data() + 8 * k++, uint16_t(c0), uint16_t(c1), 0xE4E4E4E4u);
  return b;
}

static void TestLightExhaustive() {
  Group("light_exhaustive");
  const Bytes in = LightSet();
  CK(in.size() == kLightSetBlocks * 8);
  for (int i = 0; i < 3; ++i) {
    Bytes w = in;
    const bool ok = cg::RecolourLightDxt1(MutSp(w, w.size()), kRecipes[i]);
    size_t changed = 0;
    for (size_t k = 0; k < w.size(); k += 8) changed += !std::equal(w.begin() + k, w.begin() + k + 8, in.begin() + k);
    const std::string got = Sha1(w);
    CKF(ok, "%s: refused the set", kRecipeNames[i]);
    CKF(got == colourgen_pins::kLightPin[i], "%s: sha1 %s, pin %s (%zu of %zu blocks changed)", kRecipeNames[i],
        got.c_str(), colourgen_pins::kLightPin[i], changed, kLightSetBlocks);
  }
}

// One block per case and recipe (colourgen_pins.h names the case of each); then each recipe's blocks again in one
// call, so a walk that does not step 8 bytes at a time shows.
static void TestLightSamples() {
  Group("light_samples");
  CK(colourgen_pins::kLightSampleCount == 24);
  Bytes all[3], want_all[3];
  for (const colourgen_pins::LightSample& s : colourgen_pins::kLightSample) {
    const bool known = s.recipe < 3;
    CKF(known, "%s: recipe %u is not an Alpha recipe", s.what, unsigned(s.recipe));
    if (!known) continue;
    Bytes b(8), want(8);
    PutLightBlock(b.data(), s.c0, s.c1, s.idx);
    PutLightBlock(want.data(), s.n0, s.n1, s.nidx);
    all[s.recipe].insert(all[s.recipe].end(), b.begin(), b.end());
    want_all[s.recipe].insert(want_all[s.recipe].end(), want.begin(), want.end());
    const bool ok = cg::RecolourLightDxt1(MutSp(b, 8), kRecipes[s.recipe]);
    CKF(ok && b == want, "%s %s: %04X %04X %08X -> %s (returned %d), the reference's %s", kRecipeNames[s.recipe],
        s.what, unsigned(s.c0), unsigned(s.c1), unsigned(s.idx), Hex8(b.data()).c_str(), int(ok),
        Hex8(want.data()).c_str());
  }
  for (int i = 0; i < 3; ++i) {
    const bool ok = cg::RecolourLightDxt1(MutSp(all[i], all[i].size()), kRecipes[i]);
    CKF(ok && all[i].size() == 64 && all[i] == want_all[i], "%s: the eight blocks in one call (%zu bytes, returned %d)",
        kRecipeNames[i], all[i].size(), int(ok));
  }
}

// Refusals: each input differs from the accepted control in one property (size 7, size 9, hue 361). The block is one
// kAlphaRed changes (the control shows it), so "unchanged" can only mean "refused"; byte 8 is a byte after the block.
static void TestLightRefusals() {
  Group("light_refusals");
  Bytes base(9);
  PutLightBlock(base.data(), 0x1AAA, 0x129D, 0xE41B4EB1u);  // light_samples' red "four swapped" input
  base[8] = 0x5A;
  {
    Bytes b = base;
    const bool ok = cg::RecolourLightDxt1(MutSp(b, 8), cg::kAlphaRed);
    CKF(ok && !std::equal(b.begin(), b.begin() + 8, base.begin()) && b[8] == base[8],
        "control (size 8, kAlphaRed): returned %d, block %s", int(ok), Hex8(b.data()).c_str());
  }
  for (const size_t n : {size_t(7), size_t(9)}) {
    Bytes b = base;
    const bool ok = cg::RecolourLightDxt1(MutSp(b, n), cg::kAlphaRed);
    CKF(!ok && b == base, "size %zu: returned %d, block %s", n, int(ok), Hex8(b.data()).c_str());
  }
  cg::AlphaRecipe hue361 = cg::kAlphaRed;
  hue361.hue = 361.0;
  CK(!cg::AlphaRecipeInDomain(hue361) && cg::AlphaRecipeInDomain(cg::kAlphaRed));
  {
    Bytes b = base;
    const bool ok = cg::RecolourLightDxt1(MutSp(b, 8), hue361);
    CKF(!ok && b == base, "hue 361 (size 8): returned %d, block %s", int(ok), Hex8(b.data()).c_str());
  }
  {
    Bytes b = base;
    const bool ok = cg::RecolourLightDxt1(MutSp(b, 0), cg::kAlphaRed);
    CKF(ok && b == base, "size 0: returned %d", int(ok));
  }
}

// AlphaRecipeFor: the three names give their recipes (and the made file equals Make by that name); other names give
// nothing, a name with a trailing space or a string that only starts with a name among them.
static void TestLightRecipeNames() {
  Group("light_recipe_names");
  static const char* const kNames[5] = {"alpha_red", "alpha_blue", "alpha_lilac", "alpha_light_blue",
                                        "alpha_fallen_angel"};
  static const cg::AlphaRecipe kAllAlpha[5] = {cg::kAlphaRed, cg::kAlphaBlue, cg::kAlphaLilac, cg::kAlphaLightBlue,
                                               cg::kAlphaFallenAngel};
  static const char* const kExtraAlphaPin[2] = {
      "80655dc937f48900298d4345364a5d216409ca1e",
      "83768f087a0fcb2ae071b18c968b49c404a7d966",
  };
  static const char* const kExtraLightPin[2] = {
      "6599adc7c66aa135fb8941563a25aefe5f9bd609",
      "dc7cbd9bbaeecb4a359062e2effef81d8fc0d96c",
  };
  const Bytes light_in = LightSet();
  const Bytes src = Pack(GoodLayout());
  for (int i = 0; i < 5; ++i) {
    const std::optional<cg::AlphaRecipe> r = cg::AlphaRecipeFor(kNames[i]);
    CKF(r.has_value() && r->hue == kAllAlpha[i].hue && r->spread == kAllAlpha[i].spread && r->sat == kAllAlpha[i].sat,
        "%s: %s", kNames[i], r ? "another recipe" : "nullopt");
    const std::optional<Bytes> direct = r ? cg::MakeAlpha(Sp(src), *r, nullptr) : std::nullopt;
    const std::optional<Bytes> by_name = cg::Make(kNames[i], Sp(src), nullptr);
    CKF(direct.has_value() && by_name.has_value() && *direct == *by_name, "%s: MakeAlpha(src, *AlphaRecipeFor) %s Make",
        kNames[i], direct ? "differs from" : "missing beside");
    if (i >= 3) {
      Bytes w(2 * 65536);
      for (uint32_t c = 0; c < 65536; ++c) {
        const uint16_t o = cg::AlphaRecolour565(static_cast<uint16_t>(c), kAllAlpha[i]);
        w[2 * c] = static_cast<uint8_t>(o >> 8);
        w[2 * c + 1] = static_cast<uint8_t>(o & 0xFF);
      }
      const std::string got = Sha1(w);
      CKF(got == kExtraAlphaPin[i - 3], "%s: sha1 %s, pin %s", kNames[i], got.c_str(), kExtraAlphaPin[i - 3]);
      Bytes lw = light_in;
      const bool lok = cg::RecolourLightDxt1(MutSp(lw, lw.size()), kAllAlpha[i]);
      const std::string lgot = Sha1(lw);
      CKF(lok && lgot == kExtraLightPin[i - 3], "%s light: ok %d sha1 %s, pin %s", kNames[i], int(lok), lgot.c_str(),
          kExtraLightPin[i - 3]);
    }
  }
  // one name-to-recipe table (ruling TC30): every colour of Alpha's in the real slot table has a recipe, and so has the
  // light of every slot that uses one; a costume of the art pack has no recipe of its own
  for (const cc::SlotDef& d : cc::Slots()) {
    if (d.character != 16) continue;
    CKF(cg::AlphaRecipeFor(d.name).has_value() == !doa4::costume_art::IsArtSlot(d.name), "Slots() row %s", d.name);
    const char* light = cc::LightSlotFor(d.slot);
    CKF(!light || cg::AlphaRecipeFor(light).has_value(), "the light of Slots() row %s, %s, has no recipe", d.name, light);
  }
  for (const std::string_view bad : {std::string_view("alpha_red "), std::string_view("spartan_h3_pink"),
                                     std::string_view(" alpha_red"), std::string_view("Alpha_Red"),
                                     std::string_view("alpha_re"), std::string_view("alpha_redx"), std::string_view(""),
                                     std::string_view("alpha_green"), std::string_view("alpha_red\0x", 11)}) {
    const std::string shown(bad.begin(), bad.end());
    CKF(!cg::AlphaRecipeFor(bad).has_value(), "'%s' (%zu bytes) gave a recipe", shown.c_str(), bad.size());
  }
}

// ---------------------------------------------------------------------------------------------------------------
// real_files: every slot made from the retail chrthree.afs (gated on DOA4_SUITS_GAME_DIR), each source entry checked
// against kSources before MakeSlotFile sees it, each result against Slots()' size and SHA-1 (the gate); a second pass
// on four threads must give the same bytes. Nothing is written; the made files live in memory only.
// ---------------------------------------------------------------------------------------------------------------

// A non-empty environment variable as a path, or nothing.
static std::optional<fs::path> EnvPath(const wchar_t* name) {
  wchar_t* buf = nullptr;
  size_t len = 0;
  if (_wdupenv_s(&buf, &len, name) != 0 || !buf) return std::nullopt;
  std::wstring v(buf);
  std::free(buf);
  if (v.empty()) return std::nullopt;
  return fs::path(v);
}

static std::string PathText(const fs::path& p) {
  const std::u8string u = p.u8string();
  return std::string(u.begin(), u.end());
}

static double Secs(std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b) {
  return std::chrono::duration<double>(b - a).count();
}

// file bytes (tiled, 16-bit words swapped) at src -> row-major little-endian blocks; false when the grid is not one
// TiledBlockIndex maps inside itself
static bool UntileHere(const uint8_t* src, uint32_t bw, uint32_t bh, Bytes& blocks) {
  const uint64_t n = uint64_t(bw) * bh;
  blocks.assign(size_t(n) * 8, 0);
  for (uint32_t by = 0; by < bh; ++by)
    for (uint32_t bx = 0; bx < bw; ++bx) {
      const uint32_t t = cg::TiledBlockIndex(bx, by, bw);
      if (t >= n) return false;
      const uint8_t* s = src + size_t(t) * 8;
      uint8_t* d = &blocks[(size_t(by) * bw + bx) * 8];
      for (int i = 0; i < 4; ++i) {
        d[2 * i] = s[2 * i + 1];
        d[2 * i + 1] = s[2 * i];
      }
    }
  return true;
}

// Diagnosis of a SHA-1 miss against the approved file (no check; lines start "   diag "). Never throws.
static void Diagnose(const char* name, const Bytes& got, bool spartan) {
  const std::optional<fs::path> dir = EnvPath(L"DOA4_COLOURGEN_APPROVED_DIR");
  if (!dir) return;
  try {
    const fs::path p = *dir / (std::string(name) + ".tpr");
    std::ifstream in(p, std::ios::binary);
    Bytes ap;
    if (in) ap.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (!in.good() && !in.eof()) ap.clear();
    if (ap.empty()) {
      std::printf("   diag %s: cannot read the approved file %s\n", name, PathText(p).c_str());
      return;
    }
    std::printf("   diag %s: approved file %zu bytes, SHA-1 %s; made file %zu bytes\n", name, ap.size(),
                Sha1(ap).c_str(), got.size());
    const size_t n = std::min(ap.size(), got.size());
    size_t differ = 0, first = SIZE_MAX, last = 0;
    for (size_t i = 0; i < n; ++i)
      if (ap[i] != got[i]) {
        ++differ;
        if (first == SIZE_MAX) first = i;
        last = i;
      }
    if (differ)
      std::printf("   diag %s: %zu bytes differ (over the first %zu), first at 0x%zX, last at 0x%zX\n", name, differ, n,
                  first, last);
    else
      std::printf("   diag %s: no byte differs over the first %zu\n", name, n);
    const tp::Xpr x = tp::Xpr::Parse(Sp(ap));
    if (!x.hs) {
      std::printf("   diag %s: the approved file has no header size\n", name);
      return;
    }
    const uint64_t data0 = 12ull + *x.hs;
    const std::vector<size_t> tex = x.OfType(tp::MakeFourcc("TX2D"));
    std::vector<uint8_t> mark(n, 0);  // 1 = inside a paint range (Spartan) or an endpoint word (Alpha)
    if (spartan) {
      if (tex.size() < 70) {
        std::printf("   diag %s: the approved file has %zu textures\n", name, tex.size());
        return;
      }
      for (const int k : cg::kPaintTextures) {
        const std::array<uint32_t, 6> fc = tp::TexFc(x.res[tex[size_t(k)]].blob);
        const uint32_t w = (fc[2] & 0x1FFF) + 1, h = ((fc[2] >> 13) & 0x1FFF) + 1;
        const uint32_t bw = w / 4, bh = h / 4;
        const uint64_t start = data0 + (fc[1] & 0xFFFFF000u), bytes = uint64_t(bw) * bh * 8;
        if (start + bytes > n) {
          std::printf("   diag %s: texture %d: range past the compared bytes\n", name, k);
          continue;
        }
        size_t blocks_differ = 0;
        for (uint64_t b = 0; b < bytes; b += 8) {
          blocks_differ += !std::equal(ap.begin() + (start + b), ap.begin() + (start + b + 8), got.begin() + (start + b));
          for (int j = 0; j < 8; ++j) mark[size_t(start + b) + j] = 1;
        }
        Bytes ba, bg;
        if (!UntileHere(ap.data() + start, bw, bh, ba) || !UntileHere(got.data() + start, bw, bh, bg)) {
          std::printf("   diag %s: texture %d: %ux%u is not a tiled grid\n", name, k, w, h);
          continue;
        }
        Bytes ra(size_t(bw) * bh * 64), rg(ra.size());
        cg::DecodeDxt1(ba.data(), bw, bh, ra.data());
        cg::DecodeDxt1(bg.data(), bw, bh, rg.data());
        int maxd = 0;
        double sum = 0;
        const size_t px = size_t(bw) * bh * 16;
        for (size_t i = 0; i < px; ++i)
          for (int c = 0; c < 3; ++c) {
            const int d = std::abs(int(ra[4 * i + c]) - int(rg[4 * i + c]));
            maxd = std::max(maxd, d);
            sum += d;
          }
        std::printf("   diag %s: texture %d (%ux%u): %llu blocks, %zu differ; decoded channels: largest difference "
                    "%d, mean %.4f\n",
                    name, k, w, h, static_cast<unsigned long long>(uint64_t(bw) * bh), blocks_differ, maxd,
                    sum / double(px * 3));
      }
      size_t outside = 0;
      for (size_t i = 0; i < n; ++i) outside += !mark[i] && ap[i] != got[i];
      std::printf("   diag %s: %zu differing bytes outside the twelve paint ranges (expected 0)\n", name, outside);
    } else {
      if (tex.size() < 121) {
        std::printf("   diag %s: the approved file has %zu textures\n", name, tex.size());
        return;
      }
      for (size_t k = 0; k <= 120; ++k) {
        const std::array<uint32_t, 6> fc = tp::TexFc(x.res[tex[k]].blob);
        const uint32_t w = (fc[2] & 0x1FFF) + 1, h = ((fc[2] >> 13) & 0x1FFF) + 1;
        const uint64_t start = data0 + (fc[1] & 0xFFFFF000u), bytes = uint64_t(w) * h;  // DXT5: one byte per pixel
        for (uint64_t b = 0; b + 16 <= bytes && start + b + 12 <= n; b += 16)
          for (int j = 8; j < 12; ++j) mark[size_t(start + b) + j] = 1;
      }
      size_t words = 0, other = 0;
      for (size_t i = 0; i + 1 < n; ++i)
        if (mark[i] && ((i - data0) % 2 == 0)) words += ap[i] != got[i] || ap[i + 1] != got[i + 1];
      for (size_t i = 0; i < n; ++i) other += !mark[i] && ap[i] != got[i];
      std::printf("   diag %s: %zu endpoint words differ, %zu other bytes differ\n", name, words, other);
    }
  } catch (const std::exception& e) {
    std::printf("   diag %s: stopped: %s\n", name, e.what());
  } catch (...) {
    std::printf("   diag %s: stopped: unknown exception\n", name);
  }
}

// The four-thread pass calls MakeSlotFile only through this, so a pass that skips a call is visible in the count.
static std::atomic<int> g_worker_calls[cc::kSlotCount];

static std::optional<Bytes> WorkerMake(size_t i, const char* name, std::span<const uint8_t> src,
                                       std::span<const uint8_t> metal, std::string* why) {
  g_worker_calls[i].fetch_add(1);
  return cc::MakeSlotFile(name, src, metal, why);
}

// The teleport light on the retail efc0.tpr (cmn.afs entry 2, read only): textures 0 and 1 (fetch words read as
// efc_recolour.py build() reads them) must be one-level tiled 16-bit-swapped DXT1, 128x128 and 128x256; a copy of each
// is recoloured with each Alpha recipe (accepted, and changed). With DOA4_TPC_LIGHT_OUT set (only ever
// ou_runs/tpc_light/cpp, outside every repository) the six outputs are written there as <recipe>_tex<k>.bin for
// ou_runs/colourgen/ref/compare_light.py, which runs the reference on the same entry and compares byte for byte.
// Prints the entry's SHA-1 and the time to recolour one pair (never asserted).
static void RealLightBody(const fs::path& game) {
  const fs::path afs_path = game / "cmn.afs";
  const std::shared_ptr<doa4::afs::FileSource> archive = doa4::afs::FileSource::Open(afs_path);
  std::optional<doa4::afs::Toc> toc;
  std::string toc_why;
  if (archive) toc = doa4::afs::ReadToc(*archive, &toc_why);
  const bool usable = archive && toc && toc->count > 2;
  CKF(usable, "light: %s cannot be read: %s", PathText(afs_path).c_str(),
      !archive ? "cannot be opened" : !toc ? toc_why.c_str() : "fewer than 3 entries");
  if (!usable) return;
  Bytes e(toc->sizes[2], 0);
  const bool read_ok = archive->Read(toc->offsets[2], e.data(), e.size());
  CKF(read_ok, "light: cmn.afs entry 2 (%zu bytes) cannot be read", e.size());
  if (!read_ok) return;
  std::printf("   light: cmn.afs entry 2 %zu bytes SHA-1 %s\n", e.size(), Sha1(e).c_str());
  const tp::Xpr x = tp::Xpr::Parse(Sp(e));
  CK(x.hs.has_value());
  if (!x.hs) return;
  const uint64_t data0 = 12ull + *x.hs;
  const std::vector<size_t> tex = x.OfType(tp::MakeFourcc("TX2D"));
  CKF(tex.size() == 180, "light: efc0.tpr has %zu textures, not 180", tex.size());
  if (tex.size() < 2) return;
  static const uint32_t kW[2] = {128, 128}, kH[2] = {128, 256};
  uint64_t start[2] = {}, bytes[2] = {};
  bool layout_ok = true;
  for (int k = 0; k < 2; ++k) {
    const std::array<uint32_t, 6> fc = tp::TexFc(x.res[tex[size_t(k)]].blob);
    const uint32_t fmt = fc[1] & 0x3F, endian = (fc[1] >> 6) & 3, tiled = (fc[0] >> 31) & 1;
    const uint32_t w = (fc[2] & 0x1FFF) + 1, h = ((fc[2] >> 13) & 0x1FFF) + 1;
    const uint32_t base = fc[1] & 0xFFFFF000u, mip_addr = fc[5] & 0xFFFFF000u;
    start[k] = data0 + base;
    bytes[k] = uint64_t(w / 4) * (h / 4) * 8;
    const bool ok = fmt == 0x12 && endian == 1 && tiled == 1 && mip_addr == 0 && w == kW[k] && h == kH[k] &&
                    start[k] + bytes[k] <= e.size();
    CKF(ok, "light: texture %d: format 0x%X endian %u tiled %u mip 0x%X %ux%u, blocks at 0x%llX + %llu of %zu", k, fmt,
        endian, tiled, mip_addr, w, h, static_cast<unsigned long long>(start[k]),
        static_cast<unsigned long long>(bytes[k]), e.size());
    layout_ok = layout_ok && ok;
  }
  if (!layout_ok) return;
  const std::optional<fs::path> out = EnvPath(L"DOA4_TPC_LIGHT_OUT");
  if (out) std::filesystem::create_directories(*out);
  for (int i = 0; i < 3; ++i)
    for (int k = 0; k < 2; ++k) {
      const auto first = e.begin() + std::ptrdiff_t(start[k]);
      const Bytes src(first, first + std::ptrdiff_t(bytes[k]));
      Bytes b = src;
      const bool ok = cg::RecolourLightDxt1(MutSp(b, b.size()), kRecipes[i]);
      CKF(ok && b != src, "light: %s texture %d: returned %d, %s", kRecipeNames[i], k, int(ok),
          b == src ? "unchanged" : "changed");
      if (!out) continue;
      const fs::path p = *out / (std::string(kRecipeNames[i]) + "_tex" + std::to_string(k) + ".bin");
      std::ofstream f(p, std::ios::binary | std::ios::trunc);
      f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
      f.close();
      CKF(!f.fail(), "light: cannot write %s", PathText(p).c_str());
      std::printf("   light: wrote %s (%zu bytes)\n", PathText(p).c_str(), b.size());
    }
  // the time to recolour one pair (textures 0 and 1: 3,072 blocks), kAlphaRed, 21 calls: the first and the median
  const auto first0 = e.begin() + std::ptrdiff_t(start[0]);
  const auto first1 = e.begin() + std::ptrdiff_t(start[1]);
  const Bytes s0(first0, first0 + std::ptrdiff_t(bytes[0])), s1(first1, first1 + std::ptrdiff_t(bytes[1]));
  std::vector<double> ms;
  for (int rep = 0; rep < 21; ++rep) {
    Bytes b0 = s0, b1 = s1;
    const auto t0 = std::chrono::steady_clock::now();
    cg::RecolourLightDxt1(MutSp(b0, b0.size()), cg::kAlphaRed);
    cg::RecolourLightDxt1(MutSp(b1, b1.size()), cg::kAlphaRed);
    ms.push_back(Secs(t0, std::chrono::steady_clock::now()) * 1000.0);
  }
  const double first_ms = ms[0];
  std::sort(ms.begin(), ms.end());
  std::printf("   time light pair (%llu blocks): first %.3f ms, median %.3f ms, min %.3f ms, max %.3f ms of 21\n",
              static_cast<unsigned long long>((bytes[0] + bytes[1]) / 8), first_ms, ms[10], ms[0], ms[20]);
}

static void RealLight(const fs::path& game) {
  try {
    RealLightBody(game);
  } catch (const std::exception& ex) {
    CKF(false, "light: threw %s", ex.what());
  } catch (...) {
    CKF(false, "light: threw an unknown exception");
  }
}

static void TestRealFiles() {
  Group("real_files");
  const std::optional<fs::path> game = EnvPath(L"DOA4_SUITS_GAME_DIR");
  if (!game) {
    std::printf("real files: SKIPPED (DOA4_SUITS_GAME_DIR unset)\n");
    ++g_skipped;
    return;
  }
  RealLight(*game);
  const fs::path afs_path = *game / "chrthree.afs";
  const std::string afs_text = PathText(afs_path);
  const std::shared_ptr<doa4::afs::FileSource> archive = doa4::afs::FileSource::Open(afs_path);
  std::optional<doa4::afs::Toc> toc;
  std::string toc_why;
  if (archive) toc = doa4::afs::ReadToc(*archive, &toc_why);
  std::string unusable;
  if (!archive) unusable = "cannot be opened";
  else if (!toc) unusable = "its TOC cannot be read: " + toc_why;
  else if (toc->count < 43) unusable = "it has " + std::to_string(toc->count) + " entries, fewer than 43";
  CKF(unusable.empty(), "real files: DOA4_SUITS_GAME_DIR is set but %s %s", afs_text.c_str(), unusable.c_str());
  if (!unusable.empty()) return;
  std::printf("   %s: %u entries\n", afs_text.c_str(), unsigned(toc->count));

  const cc::SlotTable& slots = cc::Slots();
  struct Entry {
    bool read_ok = false;
    Bytes bytes;
    std::string sha1;
  };
  std::map<uint32_t, Entry> entries;            // each distinct entry read once, kept for both passes
  std::optional<Bytes> made[cc::kSlotCount];    // pass 1's accepted results
  const Bytes *source_of[cc::kSlotCount] = {}, *metal_of[cc::kSlotCount] = {};
  double gen_total = 0;
  const auto p1 = std::chrono::steady_clock::now();
  double diag_time = 0;
  for (size_t i = 0; i < slots.size(); ++i) {
    const cc::SlotDef& d = slots[i];
    const cg::SourceDef& s = cg::kSources[i];
    CKF(std::string_view(s.slot) == d.name, "slot %zu: Slots() '%s', kSources '%s'", i, d.name, s.slot);
    const auto t0 = std::chrono::steady_clock::now();
    const bool shared = entries.count(s.afs_entry) != 0;
    Entry& e = entries[s.afs_entry];
    if (!shared && s.afs_entry < toc->count) {
      e.bytes.assign(toc->sizes[s.afs_entry], 0);
      e.read_ok = archive->Read(toc->offsets[s.afs_entry], e.bytes.data(), e.bytes.size());
      if (e.read_ok) e.sha1 = Sha1(e.bytes);
    }
    const auto t1 = std::chrono::steady_clock::now();
    CKF(e.read_ok, "%s: entry %u of %s (%u entries) cannot be read", d.name, unsigned(s.afs_entry), afs_text.c_str(),
        unsigned(toc->count));
    const bool size_ok = e.read_ok && e.bytes.size() == s.size;
    const bool sha_ok = e.read_ok && e.sha1 == s.sha1;
    CKF(size_ok, "%s: source entry %u size %zu, kSources %llu", d.name, unsigned(s.afs_entry), e.bytes.size(),
        static_cast<unsigned long long>(s.size));
    CKF(sha_ok, "%s: source entry %u SHA-1 %s, kSources %s", d.name, unsigned(s.afs_entry), e.sha1.c_str(), s.sha1);
    if (!size_ok || !sha_ok) continue;  // no generator call on a source that failed its size or SHA-1
    // the metal: another slot's source, or read here
    static const Bytes kNoMetal;
    metal_of[i] = &kNoMetal;
    if (s.metal_sha1) {
      Entry& m = entries[s.metal_entry];
      if (m.bytes.empty() && s.metal_entry < toc->count) {
        m.bytes.assign(toc->sizes[s.metal_entry], 0);
        m.read_ok = archive->Read(toc->offsets[s.metal_entry], m.bytes.data(), m.bytes.size());
        if (m.read_ok) m.sha1 = Sha1(m.bytes);
      }
      const bool metal_ok = m.read_ok && m.bytes.size() == s.metal_size && m.sha1 == s.metal_sha1;
      CKF(metal_ok, "%s: metal entry %u size %zu SHA-1 %s, kSources %llu %s", d.name, unsigned(s.metal_entry),
          m.bytes.size(), m.sha1.c_str(), static_cast<unsigned long long>(s.metal_size), s.metal_sha1);
      if (!metal_ok) continue;
      metal_of[i] = &m.bytes;
    }
    source_of[i] = &e.bytes;
    std::string why;
    const auto t2 = std::chrono::steady_clock::now();
    std::optional<Bytes> got = cc::MakeSlotFile(d.name, Sp(e.bytes), Sp(*metal_of[i]), &why);
    const auto t3 = std::chrono::steady_clock::now();
    CKF(got.has_value(), "%s: refused the retail source: %s", d.name, why.c_str());
    if (!got) continue;
    const std::string sha = Sha1(*got);
    const auto t4 = std::chrono::steady_clock::now();
    CKF(got->size() == d.size, "%s: made %zu bytes, Slots() %llu", d.name, got->size(),
        static_cast<unsigned long long>(d.size));
    CKF(sha == d.sha1, "%s: made SHA-1 %s, Slots() %s", d.name, sha.c_str(), d.sha1);
    std::printf("   %s: source entry %u %zu bytes SHA-1 %s; made %zu bytes SHA-1 %s\n", d.name, unsigned(s.afs_entry),
                e.bytes.size(), e.sha1.c_str(), got->size(), sha.c_str());
    gen_total += Secs(t2, t3);
    if (shared)
      std::printf("   time %s: read+hash shared generate %.2f hash %.2f\n", d.name, Secs(t2, t3), Secs(t3, t4));
    else
      std::printf("   time %s: read+hash %.2f generate %.2f hash %.2f\n", d.name, Secs(t0, t1), Secs(t2, t3),
                  Secs(t3, t4));
    if (sha != d.sha1 && !doa4::costume_art::IsArtSlot(d.name)) {  // the diagnosis knows the colours' layout only
      const auto d0 = std::chrono::steady_clock::now();
      Diagnose(d.name, *got, d.character != 16);
      diag_time += Secs(d0, std::chrono::steady_clock::now());
    }
    made[i] = std::move(got);
  }
  std::printf("   time one thread, every slot: generate %.2f all %.2f\n", gen_total,
              Secs(p1, std::chrono::steady_clock::now()) - diag_time);

  // pass 2: the same calls on four workers taking slots from one counter; results kept per slot index
  std::optional<Bytes> made2[cc::kSlotCount];
  std::string fail2[cc::kSlotCount];
  for (auto& c : g_worker_calls) c.store(0);
  std::atomic<size_t> next{0};
  const auto q0 = std::chrono::steady_clock::now();
  {
    std::vector<std::thread> workers;
    for (int w = 0; w < 4; ++w)
      workers.emplace_back([&]() {
        for (;;) {
          const size_t i = next.fetch_add(1);
          if (i >= slots.size()) return;
          if (!made[i]) continue;
          try {
            std::string why;
            std::optional<Bytes> r = WorkerMake(i, slots[i].name, Sp(*source_of[i]), Sp(*metal_of[i]), &why);
            if (!r) fail2[i] = "refused: " + why;
            made2[i] = std::move(r);
          } catch (const std::exception& ex) {
            fail2[i] = std::string("threw: ") + ex.what();
          } catch (...) {
            fail2[i] = "threw an unknown exception";
          }
        }
      });
    for (std::thread& t : workers) t.join();
  }
  std::printf("   time four threads, every slot: generate %.2f\n", Secs(q0, std::chrono::steady_clock::now()));
  int eligible = 0;
  for (size_t i = 0; i < slots.size(); ++i) {
    if (!made[i]) continue;
    ++eligible;
    const int calls = g_worker_calls[i].load();
    CKF(calls == 1, "%s: the workers called the generator %d times", slots[i].name, calls);
    size_t differ = 0, first = SIZE_MAX;
    if (made2[i] && made2[i]->size() == made[i]->size())
      for (size_t k = 0; k < made[i]->size(); ++k)
        if ((*made2[i])[k] != (*made[i])[k]) {
          if (first == SIZE_MAX) first = k;
          ++differ;
        }
    CKF(made2[i].has_value() && made2[i]->size() == made[i]->size() && differ == 0,
        "%s: four-thread result: %s; %zu bytes (pass 1 %zu), %zu differ, first at 0x%zX", slots[i].name,
        fail2[i].empty() ? "made" : fail2[i].c_str(), made2[i] ? made2[i]->size() : size_t(0), made[i]->size(), differ,
        first == SIZE_MAX ? size_t(0) : first);
  }
  std::printf("   four-thread pass: %d slots\n", eligible);
  CKF(eligible == int(slots.size()), "%d of %zu slots reached the second pass", eligible, slots.size());
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS pmc{};
  pmc.cb = sizeof(pmc);
  if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
    std::printf("   peak working set of the test process: %.1f MB\n", double(pmc.PeakWorkingSetSize) / 1048576.0);
#endif
}

// ---------------------------------------------------------------------------------------------------------------
// make_perturbed_fp (always on): Make on a worker thread whose floating-point state the caller changed before the
// call: rounding toward zero, flush-to-zero and denormals-are-zero. The lobby step calls Make on worker threads of a
// process whose threads may carry any state.
//   - the bytes equal those made under the default state: excludes a Make that does its arithmetic under the caller's
//     rounding or denormal mode (one without its floating-point environment guard);
//   - the worker's control state after Make equals the state it set: excludes a Make that sets the converter's
//     environment and leaves it set, or resets the default instead of restoring what it found;
//   - the positive control (1/3 and a denormal product, computed by the worker itself) differs from an unperturbed
//     worker's: excludes a perturbation that never took effect, under which the two equalities would hold for any Make.
// The status flags (MXCSR bits 0 to 5) are not compared: arithmetic raises them.
// ---------------------------------------------------------------------------------------------------------------

static void TestMakePerturbedFp() {
  Group("make_perturbed_fp");
#if defined(_M_X64) || defined(__x86_64__)
  const Bytes asrc = Pack(GoodLayout());
  const Bytes ssrc = SpPack(GoodSpLayout());
  const std::optional<Bytes> ref_a = cg::Make("alpha_red", Sp(asrc), nullptr);
  const std::optional<Bytes> ref_s = cg::Make("spartan_h3_pink", Sp(ssrc), nullptr);
  CK(ref_a.has_value() && ref_s.has_value());
  struct Out {
    std::optional<Bytes> a, s;
    unsigned set = 0, after_a = 0, after_s = 0, cw_set = 0, cw_after = 0;
    float third = 0, tiny = 0;
  };
  Out plain, bent;
  auto worker = [&asrc, &ssrc](Out* o, bool perturb) {
    if (perturb) {
      unsigned int cw = 0;
      _controlfp_s(&cw, _RC_CHOP, _MCW_RC);  // rounding toward zero
      _mm_setcsr(_mm_getcsr() | 0x8040);     // flush-to-zero (bit 15) and denormals-are-zero (bit 6)
    }
    volatile float one = 1.0f, three = 3.0f, small = 1e-39f, unit = 1.0f;
    o->third = one / three;  // rounds up to nearest, down toward zero
    o->tiny = small * unit;  // a denormal: kept by default, zero under denormals-are-zero
    o->set = _mm_getcsr();
    _controlfp_s(&o->cw_set, 0, 0);
    o->a = cg::Make("alpha_red", Sp(asrc), nullptr);
    o->after_a = _mm_getcsr();
    o->s = cg::Make("spartan_h3_pink", Sp(ssrc), nullptr);
    o->after_s = _mm_getcsr();
    _controlfp_s(&o->cw_after, 0, 0);
  };
  std::thread(worker, &plain, false).join();
  std::thread(worker, &bent, true).join();
  const unsigned kControl = 0xFFC0;  // MXCSR without its six status flags
  CKF((bent.set & 0xE040) == 0xE040 && (plain.set & 0xE040) == 0, "MXCSR set: bent 0x%X plain 0x%X", bent.set, plain.set);
  CKF(std::bit_cast<uint32_t>(bent.third) != std::bit_cast<uint32_t>(plain.third), "1/3: bent 0x%08X plain 0x%08X",
      std::bit_cast<uint32_t>(bent.third), std::bit_cast<uint32_t>(plain.third));
  CKF(bent.tiny == 0.0f && plain.tiny != 0.0f, "denormal product: bent %g plain %g", double(bent.tiny), double(plain.tiny));
  CK(plain.a.has_value() && plain.s.has_value() && ref_a.has_value() && ref_s.has_value() && *plain.a == *ref_a &&
     *plain.s == *ref_s);
  CK(bent.a.has_value() && ref_a.has_value() && *bent.a == *ref_a);
  CK(bent.s.has_value() && ref_s.has_value() && *bent.s == *ref_s);
  CKF((bent.after_a & kControl) == (bent.set & kControl), "after the Alpha Make: MXCSR 0x%X, set 0x%X", bent.after_a,
      bent.set);
  CKF((bent.after_s & kControl) == (bent.set & kControl), "after the Spartan Make: MXCSR 0x%X, set 0x%X", bent.after_s,
      bent.set);
  CKF(bent.cw_after == bent.cw_set && bent.cw_set != plain.cw_set, "control word: bent 0x%X then 0x%X, plain 0x%X",
      bent.cw_set, bent.cw_after, plain.cw_set);
#else
  std::printf("make_perturbed_fp: not an x86-64 build, nothing to perturb\n");
#endif
}

// ---------------------------------------------------------------------------------------------------------------
// light_perturbed_fp (always on): RecolourLightDxt1 on kLightPin's set with kAlphaRed, on a plain worker and on a worker
// whose rounding and denormal modes were changed first (as make_perturbed_fp; the teleport light is recoloured on a
// game thread): both give the reference's bytes (kLightPin), and the bent worker's control state after the call is
// the state it set. main() holds an FpEnvGuard for the whole run, so only a worker can see a recolour that runs outside
// num::RunUnderConvertEnv. The positive control (1/3 and a denormal product) shows the perturbation took effect.
// ---------------------------------------------------------------------------------------------------------------

static void TestLightPerturbedFp() {
  Group("light_perturbed_fp");
#if defined(_M_X64) || defined(__x86_64__)
  const Bytes in = LightSet();
  struct Out {
    Bytes b;
    bool ok = false;
    unsigned set = 0, after = 0, cw_set = 0, cw_after = 0;
    float third = 0, tiny = 0;
  };
  Out plain, bent;
  auto worker = [&in](Out* o, bool perturb) {
    if (perturb) {
      unsigned int cw = 0;
      _controlfp_s(&cw, _RC_CHOP, _MCW_RC);  // rounding toward zero
      _mm_setcsr(_mm_getcsr() | 0x8040);     // flush-to-zero (bit 15) and denormals-are-zero (bit 6)
    }
    volatile float one = 1.0f, three = 3.0f, small = 1e-39f, unit = 1.0f;
    o->third = one / three;
    o->tiny = small * unit;
    o->b = in;
    o->set = _mm_getcsr();
    _controlfp_s(&o->cw_set, 0, 0);
    o->ok = cg::RecolourLightDxt1(MutSp(o->b, o->b.size()), cg::kAlphaRed);
    o->after = _mm_getcsr();
    _controlfp_s(&o->cw_after, 0, 0);
  };
  std::thread(worker, &plain, false).join();
  std::thread(worker, &bent, true).join();
  const unsigned kControl = 0xFFC0;  // MXCSR without its six status flags
  CKF((bent.set & 0xE040) == 0xE040 && (plain.set & 0xE040) == 0, "MXCSR set: bent 0x%X plain 0x%X", bent.set, plain.set);
  CKF(std::bit_cast<uint32_t>(bent.third) != std::bit_cast<uint32_t>(plain.third), "1/3: bent 0x%08X plain 0x%08X",
      std::bit_cast<uint32_t>(bent.third), std::bit_cast<uint32_t>(plain.third));
  CKF(bent.tiny == 0.0f && plain.tiny != 0.0f, "denormal product: bent %g plain %g", double(bent.tiny), double(plain.tiny));
  const std::string sp = Sha1(plain.b), sb = Sha1(bent.b);
  CKF(plain.ok && sp == colourgen_pins::kLightPin[0], "plain worker: returned %d, sha1 %s, pin %s", int(plain.ok),
      sp.c_str(), colourgen_pins::kLightPin[0]);
  CKF(bent.ok && sb == colourgen_pins::kLightPin[0], "bent worker: returned %d, sha1 %s, pin %s", int(bent.ok),
      sb.c_str(), colourgen_pins::kLightPin[0]);
  CKF((bent.after & kControl) == (bent.set & kControl), "after the recolour: MXCSR 0x%X, set 0x%X", bent.after, bent.set);
  CKF(bent.cw_after == bent.cw_set && bent.cw_set != plain.cw_set, "control word: bent 0x%X then 0x%X, plain 0x%X",
      bent.cw_set, bent.cw_after, plain.cw_set);
#else
  std::printf("light_perturbed_fp: not an x86-64 build, nothing to perturb\n");
#endif
}

// ---------------------------------------------------------------------------------------------------------------
// real_make_missing: gated on DOA4_SUITS_GAME_DIR as real_files is (unset: this group prints SKIPPED and adds no
// skipped section of its own), plus DOA4_COLOURGEN_UD, a test user-data folder (game folder set but this unset or not
// creatable: one failed check). colour_costumes::MakeMissing with the real slot table, MakeDefs(), MakeSlotFile, the
// folder's real free space and four workers makes every slot's file into
// <DOA4_COLOURGEN_UD>/colourgen_make_test/colour_costumes
// (the group removes only <DOA4_COLOURGEN_UD>/colourgen_make_test, never <DOA4_COLOURGEN_UD>/colour_costumes) from the retail
// chrthree.afs (found through a planted file table: the source files at kSources' entries, the slots' own entries in
// avt.afs); Load then serves them all; a second call makes nothing and touches nothing; with two files deleted a
// third call makes those two. The folder is removed at the end: the made files stay nowhere. Times are printed, never
// asserted.
// ---------------------------------------------------------------------------------------------------------------

static void TestRealMakeMissing() {
  Group("real_make_missing");
  const std::optional<fs::path> game = EnvPath(L"DOA4_SUITS_GAME_DIR");
  if (!game) {
    std::printf("real make missing: SKIPPED (DOA4_SUITS_GAME_DIR unset)\n");
    return;
  }
  const std::optional<fs::path> ud = EnvPath(L"DOA4_COLOURGEN_UD");
  std::error_code ec;
  if (ud) fs::create_directories(*ud, ec);
  const bool ud_ok = ud && fs::is_directory(*ud, ec);
  CKF(ud_ok, "real make missing: DOA4_SUITS_GAME_DIR is set but DOA4_COLOURGEN_UD is %s",
      ud ? "not a folder that can be created" : "unset");
  if (!ud_ok) return;
  // This group's own folder under the test user-data folder: it is the only thing removed, at the start and at the
  // end. <DOA4_COLOURGEN_UD>/colour_costumes (a real colour folder, if the variable names a real user-data folder) is
  // never touched.
  const fs::path base = *ud / "colourgen_make_test";
  const fs::path folder = base / "colour_costumes";
  struct Cleanup {  // the made files stay nowhere, whatever ends this group
    fs::path path;
    ~Cleanup() {
      std::error_code e;
      fs::remove_all(path, e);
    }
  } cleanup{base};
  fs::remove_all(base, ec);
  CK(!fs::exists(base));
  // One note per slot not made, and no note that names another slot (the colour costumes runner's check on every call).
  const auto slot_notes = [](const cc::MakeReport& r) {
    size_t n = 0;
    for (const std::string& note : r.notes) {
      for (const cc::SlotDef& d : cc::Slots()) n += note.rfind(std::string(d.name) + ": ", 0) == 0 ? 1 : 0;
    }
    return n;
  };

  const cc::SlotTable& slots = cc::Slots();
  std::map<uint32_t, uint8_t> mem;
  auto plant = [&mem](uint32_t file, uint8_t archive, uint32_t entry) {
    const uint32_t at = doa4::costumes::kFileTable + 4 * file;
    mem[at] = archive;
    mem[at + 1] = 0;
    mem[at + 2] = uint8_t(entry >> 8);
    mem[at + 3] = uint8_t(entry);
  };
  for (const cg::SourceDef& s : cg::kSources) {  // chrthree.afs
    plant(s.file, 5, s.afs_entry);
    if (s.metal_sha1) plant(s.metal_file, 5, s.metal_entry);
  }
  for (const cc::SlotDef& d : slots) plant(d.tpr_file, 0, d.tpr_file - 914u);  // avt.afs: file = 914 + entry
  const doa4::GuestBytes guest{[&mem](uint32_t a) {
                                 const auto it = mem.find(a);
                                 return it == mem.end() ? uint8_t(0) : it->second;
                               },
                               [&mem](uint32_t a, uint8_t v) { mem[a] = v; }};
  std::atomic<int> calls{0};
  std::vector<size_t> starts;
  cc::MakeOptions opt;
  opt.generate = [&calls](std::string_view slot, std::span<const uint8_t> source, std::span<const uint8_t> metal,
                          std::string* why) {
    calls.fetch_add(1);
    return cc::MakeSlotFile(slot, source, metal, why);
  };
  opt.free_bytes = [](const fs::path& p) {
    std::error_code e;
    const fs::space_info info = fs::space(p, e);
    return e ? uint64_t(0) : uint64_t(info.available);
  };
  opt.temp_tag = cc::MakeTempTag();
  opt.threads = 4;
  opt.on_start = [&starts](size_t n) { starts.push_back(n); };
  auto print = [](const char* what, const cc::MakeReport& r) {
    std::printf("   real make missing, %s: good %zu made %zu not made %zu, %.2f s\n", what, r.good, r.made, r.not_made,
                r.seconds);
    for (const std::string& note : r.notes) std::printf("   real make missing note: %s\n", note.c_str());
  };
  auto times = [&folder]() {
    std::map<std::string, fs::file_time_type> out;
    std::error_code e;
    for (fs::directory_iterator it(folder, e), end; !e && it != end; it.increment(e)) {
      std::error_code te;
      out[PathText(it->path().filename())] = fs::last_write_time(it->path(), te);
    }
    return out;
  };

  // (1) the folder is absent: all slots made
  const cc::MakeReport r1 = cc::MakeMissing(slots, cc::MakeDefs(), folder, *game, guest, opt);
  print("first call", r1);
  CK(slot_notes(r1) == r1.not_made);
  CK(r1.good == 0 && r1.made == cc::kSlotCount && r1.not_made == 0);
  CK(r1.notes.empty());
  CK(calls.load() == int(cc::kSlotCount));
  CK(starts.size() == 1 && starts[0] == cc::kSlotCount);
  // (2) Load serves all files
  {
    const cc::Status s = cc::Load(slots, folder, *game, guest, &r1);  // as the app does
    size_t from_files = 0;
    for (const cc::LoadedSlot& l : s.slots) from_files += (!l.stand_in && l.tpr) ? 1 : 0;
    CKF(s.usable && s.slots.size() == cc::kSlotCount && from_files == cc::kSlotCount && s.notes.empty(),
        "Load: usable %d, %zu slots, %zu from files, %zu notes", int(s.usable), s.slots.size(), from_files,
        s.notes.size());
  }
  // (3) a second call: all good, Make not called, no write time moved
  const std::map<std::string, fs::file_time_type> before = times();
  calls.store(0);
  const cc::MakeReport r2 = cc::MakeMissing(slots, cc::MakeDefs(), folder, *game, guest, opt);
  print("second call", r2);
  CK(slot_notes(r2) == r2.not_made);
  CK(r2.good == cc::kSlotCount && r2.made == 0 && r2.not_made == 0 && r2.notes.empty());
  CK(calls.load() == 0);
  CK(before.size() == cc::kSlotCount + 1 && times() == before);
  // (4) two files deleted, a colour and an art costume: those two are made
  const bool removed = fs::remove(folder / "alpha_blue.tpr", ec) && fs::remove(folder / "spartan_santa.tpr", ec);
  CK(removed);
  const cc::MakeReport r3 = cc::MakeMissing(slots, cc::MakeDefs(), folder, *game, guest, opt);
  print("third call", r3);
  CK(slot_notes(r3) == r3.not_made);
  CK(r3.good == cc::kSlotCount - 2 && r3.made == 2 && r3.not_made == 0 && r3.notes.empty());
  CK(calls.load() == 2);
  CK(starts.size() == 2 && starts[1] == 2);
  fs::remove_all(base, ec);
  CK(!fs::exists(base));
}

// A group that throws loses its remaining checks, never the other groups'.
static void RunGroup(void (*fn)(), const char* name) {
  const auto t0 = std::chrono::steady_clock::now();
  try {
    fn();
  } catch (const std::exception& e) {
    ++g_checks;
    ++g_failures;
    std::printf("FAIL %s threw: %s\n", name, e.what());
  }
  const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  std::printf("   (%s: %.2f s)\n", name, s);
}

// The probe census: every check line that ran, with and without a failure.
static void PrintSites() {
  std::printf("GREEN-SITES:");
  for (const auto& [line, rf] : g_sites)
    if (rf.second == 0) std::printf(" %d", line);
  std::printf("\nRED-SITES:");
  for (const auto& [line, rf] : g_sites)
    if (rf.second != 0) std::printf(" %d", line);
  std::printf("\n");
}

int main() {
  std::setvbuf(stdout, nullptr, _IONBF, 0);  // a crash must not swallow what was printed before it
  doa4::suitconv::num::FpEnvGuard fp;        // the converter's floating-point environment (MXCSR 0x1F80)
  const auto t0 = std::chrono::steady_clock::now();
  RunGroup(TestAlphaExhaustive, "alpha_exhaustive");
  RunGroup(TestAlphaSamples, "alpha_samples");
  RunGroup(TestAlphaEdgeRecipes, "alpha_edge_recipes");
  RunGroup(TestMakeAlphaSynthetic, "make_alpha_synthetic");
  RunGroup(TestMakeAlphaRefusals, "make_alpha_refusals");
  RunGroup(TestRepaintExhaustive, "repaint_exhaustive");
  RunGroup(TestQuantTies, "quant_ties");
  RunGroup(TestTiled, "tiled");
  RunGroup(TestFamilyInputs, "family_inputs");
  RunGroup(TestEncodeFamilies, "encode_families");
  RunGroup(TestDecodeRoundTrip, "decode_round_trip");
  RunGroup(TestMakeSpartanSynthetic, "make_spartan_synthetic");
  RunGroup(TestMakeSpartanRefusals, "make_spartan_refusals");
  RunGroup(TestMakeByName, "make_by_name");
  RunGroup(TestSourceTable, "source_table");
  RunGroup(TestSlotGenerator, "slot_generator");
  RunGroup(TestLightExhaustive, "light_exhaustive");
  RunGroup(TestLightSamples, "light_samples");
  RunGroup(TestLightRefusals, "light_refusals");
  RunGroup(TestLightRecipeNames, "light_recipe_names");
  RunGroup(TestRealFiles, "real_files");
  RunGroup(TestMakePerturbedFp, "make_perturbed_fp");
  RunGroup(TestLightPerturbedFp, "light_perturbed_fp");
  RunGroup(TestRealMakeMissing, "real_make_missing");
  std::printf("   (all groups: %.2f s)\n",
              std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
  PrintSites();
  std::printf("skipped sections: %d\n", g_skipped);
  if (g_failures) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  return 0;
}
