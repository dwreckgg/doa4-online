// Host test for src/doa4_teleport_light.h: Alpha-152's teleport light in her colour costume's colour (plan Part C, Task 4).
// The pure logic the two hooks call: finding efc0's two light textures (FindEfcLight, DecodeDescriptor), building and
// checking a light set in a guest block (BuildLightSet, SetIntact, RewriteLightSet), the set store (SetStore), the
// fighter scope (FighterScope), the recipe for a fighter (RecipeIndexFor, RecipeForIndex) and the swap decision
// (Replacement: the descriptor, the store's place and set), the swap sequence the hook runs (DecideSwap, rulings TC44,
// TC45: SetIntact, the rewrite with the fighter's recipe, the "source changed" latch, +0 as one 32-bit store); plus
// alpha_colours::RowName(const Rows&, model). All on synthetic guest bytes (a map; unset bytes read 0): no byte of any
// game file is in this file. Built and run by run_teleport_light_test.bat. Each test prints "-- <name>" when it starts;
// the last lines are GREEN-SITES and RED-SITES (check lines that ran without and with a failure: the mutation probe
// census) and "PASSED: N checks, 0 failures" or "FAILED: N checks, M failures".
//
// Where the values come from (generated code at 04a6db9, generated/default/dead_or_alive_4_recomp.N.cpp; plan
// notes/plans/2026-11-24-doa4-alpha-teleport-colour-plan.md; recon notes/research/2026-11-24-tpc-recon.md):
//   the chain *(*(*0x831A7724)) to efc0's file: 42.cpp:3485, 3508, 3578 (plan D8); table = file + *(file + 20),
//     entry = file + 16 * *(table + 24), descriptor = file + *(entry + 20 or + 36) + 12: 42.cpp:3588-3650;
//   call A returns to 0x827363F8 (descriptor from the entry's +20), call B to 0x827364D8 (+36): 42.cpp:3706, 3848; the
//     list pointer *(r5 + 88): 42.cpp:6311-6312; the other 14 return addresses: plan D4;
//   the descriptor's 40 bytes: +0 Common (type bits 16-18, the bind count bits 19-23 = 0x00F80000, written by the game at
//     every bind and unbind, 43.cpp:5510-5523, 5665-5674; low byte), +4 the fence (game-written), +8/+12, +16..+39 the
//     fetch constant: +16 bit 31 tiled; +20 base page (bits 12-31) | endian (bits 6-7, 1 = 8in16) | format (bits 0-5,
//     0x12 = DXT1); +24 width - 1 (bits 0-12) | height - 1 (bits 13-25); +36 mip address (bits 12-31): recon Q1;
//   the set layout (plan D3, TC5): data of the 128x128 texture at +0x0000, of the 128x256 at +0x2000, descriptor k at
//     +0x6000 + 0x40 * k; the block at 0xE0FFF000 (D2), physical = va - 0xE0000000 + 0x1000 (recon Q7);
//   player record 0x83033B40 + 156 * p, +33 the load slot; Tag records 0x830BC6C0 (odd) / 0x830BCEB0 (even), +8 the
//     slot; load rows 0x830ADBEC + 44 * slot, +5 character, +6 model: src/doa4_alpha_colours.h:56-64,
//     src/doa4_costumes.h:235-237 (tests/host/alpha_colours_host_test.cpp cites the generated code).
// The recolour itself (RecolourLightDxt1) is pinned by colourgen_host_test.cpp; here it is run as a dependency to get the
// expected set bytes.

#include "../../src/doa4_teleport_light.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../../src/doa4_alpha_colours.h"
#include "../../src/doa4_colour_costumes.h"
#include "../../src/doa4_colourgen.h"
#include "../../src/doa4_guest.h"

namespace tl = doa4::teleport_light;
namespace ac = doa4::alpha_colours;
namespace cc = doa4::colour_costumes;
namespace cg = doa4::colourgen;
using Bytes = std::vector<uint8_t>;

static int g_checks = 0;
static int g_failures = 0;
static std::map<int, std::pair<int, int>> g_sites;  // check line -> (runs, failures), printed last (the probe census)

static void Check(bool ok, const char* file, int line, const char* expr, const char* fmt = nullptr, ...) {
  ++g_checks;
  std::pair<int, int>& site = g_sites[line];
  ++site.first;
  if (ok) return;
  ++site.second;
  ++g_failures;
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

static void Group(const char* name) { std::printf("-- %s\n", name); }

// ---- the fake guest memory (a copy of alpha_colours_host_test.cpp's Fake, with guarded ranges) ----

struct Fake {
  std::unordered_map<uint32_t, uint8_t> mem;
  size_t writes = 0;
  std::vector<std::pair<uint32_t, uint32_t>> guarded;  // [lo, hi): the code under test must write nothing there
  size_t guarded_writes = 0;
  // Task 5 (additive: empty in every older test): reads counted in [lo, hi) (a rewrite attempt reads efc0's data), and
  // bytes whose writes are counted but dropped (memory that does not keep what the code writes).
  std::vector<std::pair<uint32_t, uint32_t>> read_watch;
  size_t watched_reads = 0;
  std::vector<std::pair<uint32_t, uint32_t>> stuck;
  // Task 5 fix round 1 (additive): called at every read before the byte is returned (a state change timed by a read).
  std::function<void(uint32_t)> on_read;
  doa4::GuestBytes g;
  Fake()
      : g{[this](uint32_t a) {
            if (on_read) on_read(a);
            for (const auto& r : read_watch)
              if (a >= r.first && a < r.second) ++watched_reads;
            const auto it = mem.find(a);
            return it == mem.end() ? uint8_t(0) : it->second;
          },
          [this](uint32_t a, uint8_t v) {
            ++writes;
            for (const auto& r : guarded)
              if (a >= r.first && a < r.second) ++guarded_writes;
            for (const auto& r : stuck)
              if (a >= r.first && a < r.second) return;
            mem[a] = v;
          }} {}
  Fake(const Fake&) = delete;
  Fake& operator=(const Fake&) = delete;
  // Fixture writes go straight into the map (not counted as writes of the code under test).
  void Put8(uint32_t a, uint8_t v) { mem[a] = v; }
  void Put32(uint32_t a, uint32_t v) {
    for (uint32_t i = 0; i < 4; ++i) mem[a + i] = uint8_t(v >> (24 - 8 * i));
  }
  void PutBytes(uint32_t a, const Bytes& b) {
    for (size_t i = 0; i < b.size(); ++i) mem[a + uint32_t(i)] = b[i];
  }
  uint8_t Get8(uint32_t a) const {
    const auto it = mem.find(a);
    return it == mem.end() ? uint8_t(0) : it->second;
  }
  uint32_t Get32(uint32_t a) const {
    return (uint32_t(Get8(a)) << 24) | (uint32_t(Get8(a + 1)) << 16) | (uint32_t(Get8(a + 2)) << 8) | uint32_t(Get8(a + 3));
  }
  Bytes GetBytes(uint32_t a, uint32_t n) const {
    Bytes b(n);
    for (uint32_t i = 0; i < n; ++i) b[i] = Get8(a + i);
    return b;
  }
};

// ---- a synthetic efc0 (addresses and data are this file's own; the descriptor fields the code reads hold the values
// recon Q1 gives efc0, the others distinct values so a copy is seen whole) ----

static constexpr uint32_t kRootAt = 0x831A7724;
static constexpr uint32_t kW0 = 0x40002230, kW1 = 0x40002250, kFile = 0xE7310000;
static constexpr uint32_t kTableOff = 0x200, kEntryIndex = 3;
static constexpr uint32_t kOffA = 0x1A2A, kOffB = 0x1A52;
// 2-byte aligned, NOT 4-byte aligned, as efc0's real descriptors are (TC37 a)
static constexpr uint32_t kDescA = kFile + kOffA + 12, kDescB = kFile + kOffB + 12;
static_assert(kDescA % 4 == 2 && kDescB % 4 == 2, "descriptors must sit at addresses that are not 4-aligned");
static constexpr uint32_t kDataA = 0xE7334000, kDataB = 0xE7336000;    // 128x128 (8 KiB), 128x256 (16 KiB)
static constexpr uint32_t kDataTallA = 0xE7338000, kDataFlatB = 0xE733C000;  // the swapped order: A 128x256, B 128x128
static constexpr uint32_t kCommonA = 0x001B0002;  // type 3, bind count 3 (bits 19-23 SET), low byte 2
static constexpr uint32_t kCommonB = 0x00030001;  // type 3, bind count 0, low byte 1
static constexpr uint32_t kBindMask = 0x00F80000;

static constexpr uint32_t kBlockVa = 0xE0FFF000;                 // plan D2
static constexpr uint32_t kSetVa = kBlockVa + 2 * 0x7000;        // set 2
static constexpr uint32_t kSetPhys = kSetVa - 0xE0000000 + 0x1000;  // as GetPhysicalAddress gives it (recon Q7)
static_assert(kSetVa == 0xE100D000 && kSetPhys == 0x0100E000, "set addresses");

using Words = std::array<uint32_t, 10>;
static Words Desc(uint32_t common, uint32_t data, bool tall) {
  return {common,
          0x00C0FFEEu,                       // +4 fence
          0x12340000u, 0x56780000u,          // +8, +12
          0x81000002u,                       // +16 tiled (bit 31)
          data | 0x052u,                     // +20 base page | endian 1 | DXT1
          tall ? 0x001FE07Fu : 0x000FE07Fu,  // +24 128 x 256 / 128 x 128
          0x00000A54u, 0x00000003u,          // +28, +32
          0x00000200u};                      // +36 mip address 0 (bits 9-10 set)
}
struct Layout {
  uint32_t w0 = kW0, w1 = kW1, file = kFile;
  Words a = Desc(kCommonA, kDataA, false), b = Desc(kCommonB, kDataB, true);
  uint32_t data_a = kDataA, data_b = kDataB;
  bool tall_a = false;
};
static Layout Swapped() {
  Layout L;
  L.a = Desc(kCommonA, kDataTallA, true);
  L.b = Desc(kCommonB, kDataFlatB, false);
  L.data_a = kDataTallA;
  L.data_b = kDataFlatB;
  L.tall_a = true;
  return L;
}
static Bytes DataBytes(size_t n, uint32_t seed) {
  Bytes b(n);
  uint32_t x = seed;
  for (size_t i = 0; i < n; ++i) {
    x = x * 1664525u + 1013904223u;
    b[i] = uint8_t(x >> 24);
  }
  return b;
}
static Bytes DataOf(const Layout& L, int k) {
  const bool tall = (k == 0) == L.tall_a;
  return DataBytes(tall ? 16384 : 8192, k == 0 ? 0xA11CE : 0xB0B);
}
static void Lay(Fake& f, const Layout& L) {
  f.Put32(kRootAt, L.w0);
  f.Put32(L.w0, L.w1);  // also when a chain word is 0: a missing null check then finds a good chain
  f.Put32(L.w1, L.file);
  f.Put32(kFile + 20, kTableOff);
  f.Put32(kFile + kTableOff + 24, kEntryIndex);
  f.Put32(kFile + 16 * kEntryIndex + 20, kOffA);
  f.Put32(kFile + 16 * kEntryIndex + 36, kOffB);
  for (uint32_t i = 0; i < 10; ++i) f.Put32(kDescA + 4 * i, L.a[i]);
  for (uint32_t i = 0; i < 10; ++i) f.Put32(kDescB + 4 * i, L.b[i]);
  f.PutBytes(L.data_a, DataOf(L, 0));
  f.PutBytes(L.data_b, DataOf(L, 1));
}
static bool Has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
static bool SameTex(const tl::LightTexture& t, uint32_t desc, uint32_t data, uint32_t bytes, uint16_t w, uint16_t h) {
  return t.desc == desc && t.data == data && t.bytes == bytes && t.width == w && t.height == h;
}
static uint64_t Fnv1a64(const Bytes& b) {
  uint64_t h = 0xCBF29CE484222325ull;
  for (uint8_t v : b) {
    h ^= v;
    h *= 0x100000001B3ull;
  }
  return h;
}
static Bytes WordBytes(const Words& w) {
  Bytes b(40);
  for (size_t i = 0; i < 10; ++i)
    for (size_t j = 0; j < 4; ++j) b[4 * i + j] = uint8_t(w[i] >> (24 - 8 * j));
  return b;
}
static Bytes Recoloured(Bytes b, const cg::AlphaRecipe& r) {
  if (!cg::RecolourLightDxt1(std::span<uint8_t>(b.data(), b.size()), r)) b.clear();
  return b;
}

// ---------------------------------------------------------------------------------------------------------------

static void TestFindAccepts() {
  Group("FindEfcLightAccepts");
  for (int order = 0; order < 2; ++order) {
    Fake f;
    const Layout L = order == 0 ? Layout() : Swapped();
    Lay(f, L);
    std::string why;
    const std::optional<tl::EfcLight> e = tl::FindEfcLight(f.g, &why);
    CKF(e.has_value(), "order %d refused: %s", order, why.c_str());
    if (!e) continue;
    if (order == 0) {
      CK(SameTex(e->tex[0], kDescA, kDataA, 8192, 128, 128));
      CK(SameTex(e->tex[1], kDescB, kDataB, 16384, 128, 256));
    } else {
      CK(SameTex(e->tex[0], kDescA, kDataTallA, 16384, 128, 256));
      CK(SameTex(e->tex[1], kDescB, kDataFlatB, 8192, 128, 128));
    }
    CKF(f.writes == 0, "order %d: %zu writes", order, f.writes);
  }
  // the descriptor decode (the same fields the probe's DUMP lines printed)
  Fake f;
  Lay(f, Layout());
  const tl::DescFields a = tl::DecodeDescriptor(f.g, kDescA);
  CK(a.type == 3 && a.low == 2 && a.bind == 3 && a.tiled && a.format == 0x12 && a.endian == 1);
  CK(a.base == kDataA && a.width == 128 && a.height == 128 && a.mip == 0);
  const tl::DescFields b = tl::DecodeDescriptor(f.g, kDescB);
  CK(b.type == 3 && b.low == 1 && b.bind == 0 && b.tiled && b.format == 0x12 && b.endian == 1);
  CK(b.base == kDataB && b.width == 128 && b.height == 256 && b.mip == 0);
}

static void TestFindRefuses() {
  Group("FindEfcLightRefusesShape");
  struct Row {
    const char* name;
    void (*poke)(Words&);
    const char* why;
  };
  static const Row kRows[] = {
      {"DXT5", [](Words& w) { w[5] = (w[5] & ~0x3Fu) | 0x14u; }, "not DXT1"},
      {"linear", [](Words& w) { w[4] &= ~0x80000000u; }, "not tiled"},
      {"4in32 endian", [](Words& w) { w[5] = (w[5] & ~0xC0u) | (2u << 6); }, "not 8in16"},
      {"a mip word", [](Words& w) { w[9] = 0xE7340000u | 0x200u; }, "has a mip address"},
      {"low byte 0", [](Words& w) { w[0] &= ~0xFFu; }, "common low byte 0"},
      {"type 2", [](Words& w) { w[0] = (w[0] & ~0x00070000u) | 0x00020000u; }, "type 2, not 3"},
      {"data address 0", [](Words& w) { w[5] &= 0xFFFu; }, "data address 0"},
  };
  for (int t = 0; t < 2; ++t) {
    for (const Row& row : kRows) {
      Fake f;
      Layout L;
      row.poke(t == 0 ? L.a : L.b);
      Lay(f, L);
      std::string why;
      const std::optional<tl::EfcLight> e = tl::FindEfcLight(f.g, &why);
      const std::string want = std::string(t == 0 ? "texture A: " : "texture B: ") + row.why;
      CKF(!e && Has(why, want.c_str()), "%s on %c: %s, why '%s' (want '%s')", row.name, t == 0 ? 'A' : 'B',
          e ? "accepted" : "refused", why.c_str(), want.c_str());
    }
  }
  struct SizeRow {
    const char* name;
    uint32_t a24, b24;
  };
  static const SizeRow kSizes[] = {{"128x128 twice", 0x000FE07Fu, 0x000FE07Fu},
                                   {"128x256 twice", 0x001FE07Fu, 0x001FE07Fu},
                                   {"256x128 in place of 128x256", 0x000FE07Fu, 0x000FE0FFu},
                                   {"128x128 and 256x256", 0x000FE07Fu, 0x001FE0FFu}};
  for (const SizeRow& row : kSizes) {
    Fake f;
    Layout L;
    L.a[6] = row.a24;
    L.b[6] = row.b24;
    Lay(f, L);
    std::string why;
    const std::optional<tl::EfcLight> e = tl::FindEfcLight(f.g, &why);
    CKF(!e && Has(why, "sizes"), "%s: %s, why '%s'", row.name, e ? "accepted" : "refused", why.c_str());
  }
  for (int i = 0; i < 3; ++i) {
    Fake f;
    Layout L;
    (i == 0 ? L.w0 : i == 1 ? L.w1 : L.file) = 0;
    Lay(f, L);
    std::string why;
    const std::optional<tl::EfcLight> e = tl::FindEfcLight(f.g, &why);
    CKF(!e && Has(why, "chain"), "null chain word %d: %s, why '%s'", i, e ? "accepted" : "refused", why.c_str());
  }
  {
    Fake f;  // nothing laid at all: the root reads 0
    std::string why;
    const bool found = tl::FindEfcLight(f.g, &why).has_value();
    CKF(!found && Has(why, "chain"), "empty memory: why '%s'", why.c_str());
  }
}

static void TestBuildLayout() {
  Group("BuildLightSetLayout");
  for (int order = 0; order < 2; ++order) {  // 0: tex[0] is the 128x128 (as efc0); 1: tex[0] is the 128x256
    Fake f;
    const Layout L = order == 0 ? Layout() : Swapped();
    Lay(f, L);
    std::string why;
    const std::optional<tl::EfcLight> e = tl::FindEfcLight(f.g, &why);
    CKF(e.has_value(), "order %d: FindEfcLight refused: %s", order, why.c_str());
    if (!e) continue;
    const Words src[2] = {L.a, L.b};
    const uint32_t src_desc[2] = {kDescA, kDescB}, src_data[2] = {L.data_a, L.data_b};
    const Bytes data0 = DataOf(L, 0), data1 = DataOf(L, 1);
    const Bytes src_bytes[2] = {data0, data1};
    CKF((src[0][0] & kBindMask) != 0 && (src[1][0] & kBindMask) == 0, "fixture: A bound, B not");
    for (uint32_t i = 0; i < 0x7000; ++i) f.Put8(kSetVa + i, 0xCD);  // the block before: poison
    for (int k = 0; k < 2; ++k) {
      f.guarded.push_back({src_desc[k], src_desc[k] + 40});
      f.guarded.push_back({src_data[k], src_data[k] + uint32_t(src_bytes[k].size())});
    }
    tl::LightSet s{};
    const size_t writes_before = f.writes;
    const bool ok = tl::BuildLightSet(f.g, *e, cg::kAlphaBlue, kSetVa, kSetPhys, &s, &why);
    CKF(ok, "order %d: refused: %s", order, why.c_str());
    // the contract's writes, each once: the 0x6000 data bytes and the two 40-byte descriptors
    CKF(f.writes - writes_before == 0x6000 + 2 * 40, "order %d: %zu writes", order, f.writes - writes_before);
    CKF(s.desc[0] == kSetVa + 0x6000 && s.desc[1] == kSetVa + 0x6040, "order %d: desc %08x %08x", order, s.desc[0],
        s.desc[1]);
    // data by SIZE: the 128x128 texture's at +0x0000, the 128x256's at +0x2000, whichever of tex[0] / tex[1] it is
    const int small = order == 0 ? 0 : 1;
    const Bytes want_small = Recoloured(src_bytes[small], cg::kAlphaBlue);
    const Bytes want_tall = Recoloured(src_bytes[1 - small], cg::kAlphaBlue);
    CKF(want_small.size() == 8192 && want_tall.size() == 16384 && want_small != src_bytes[small], "fixture: recolour");
    CKF(f.GetBytes(kSetVa + 0x0000, 8192) == want_small, "order %d: +0x0000 is not the 128x128 recoloured", order);
    CKF(f.GetBytes(kSetVa + 0x2000, 16384) == want_tall, "order %d: +0x2000 is not the 128x256 recoloured", order);
    for (int k = 0; k < 2; ++k) {
      const uint32_t page = kSetVa + ((k == small) ? 0x0000u : 0x2000u);
      Words w = src[k];
      w[0] &= ~kBindMask;
      w[5] = page | (src[k][5] & 0xFFFu);
      const Bytes want = WordBytes(w);
      const uint32_t at = kSetVa + 0x6000 + 0x40 * uint32_t(k);
      CKF(f.GetBytes(at, 40) == want, "order %d desc %d: the 40 bytes differ", order, k);
      CKF((f.Get32(at) & kBindMask) == 0, "order %d desc %d: bind count bits %08x", order, k, f.Get32(at));
      CKF(f.Get32(at + 20) == (page | 0x052u) && f.Get32(at + 20) != ((kSetPhys + (page - kSetVa)) | 0x052u),
          "order %d desc %d: base %08x (want the guest page %08x)", order, k, f.Get32(at + 20), page);
      CKF(Bytes(s.built_desc[k].begin(), s.built_desc[k].end()) == want, "order %d desc %d: built_desc", order, k);
      bool untouched = true;
      for (uint32_t i = 40; i < 0x40; ++i) untouched = untouched && f.Get8(at + i) == 0xCD;
      CKF(untouched, "order %d desc %d: bytes past the 40 written", order, k);
    }
    CKF(s.data_hash == Fnv1a64(f.GetBytes(kSetVa, 0x6000)), "order %d: data hash", order);
    CKF(f.guarded_writes == 0, "order %d: %zu writes into a source range", order, f.guarded_writes);
    CKF(f.GetBytes(kDescA, 40) == WordBytes(src[0]) && f.GetBytes(kDescB, 40) == WordBytes(src[1]) &&
            f.GetBytes(L.data_a, uint32_t(data0.size())) == data0 && f.GetBytes(L.data_b, uint32_t(data1.size())) == data1,
        "order %d: a source byte changed", order);
  }
  // refusals: nothing written
  Fake f;
  Lay(f, Layout());
  std::string why;
  const std::optional<tl::EfcLight> e = tl::FindEfcLight(f.g, &why);
  CKF(e.has_value(), "refusal fixture: %s", why.c_str());
  if (!e) return;
  tl::LightSet s{};
  // (each call is its own statement: a check's message arguments may be evaluated before its condition, #0811)
  const size_t w0 = f.writes;
  bool ok = tl::BuildLightSet(f.g, *e, cg::kAlphaBlue, kSetVa + 0x800, kSetPhys + 0x800, &s, &why);
  CKF(!ok && Has(why, "not 4 KiB aligned") && f.writes == w0, "an unaligned set address: why '%s', %zu writes",
      why.c_str(), f.writes - w0);
  tl::EfcLight twice = *e;
  twice.tex[1] = twice.tex[0];
  why.clear();
  ok = tl::BuildLightSet(f.g, twice, cg::kAlphaBlue, kSetVa, kSetPhys, &s, &why);
  CKF(!ok && Has(why, "sizes") && f.writes == w0, "128x128 twice: why '%s', %zu writes", why.c_str(), f.writes - w0);
  why.clear();
  ok = tl::BuildLightSet(f.g, *e, cg::AlphaRecipe{361.0, 0.3, 1.2}, kSetVa, kSetPhys, &s, &why);
  CKF(!ok && Has(why, "recolour") && f.writes == w0, "a recipe outside the domain: why '%s', %zu writes", why.c_str(),
      f.writes - w0);
}

static void TestSetIntact() {
  Group("SetIntactDetectsZeroedBlock");
  Fake f;
  Lay(f, Layout());
  std::string why;
  const std::optional<tl::EfcLight> e = tl::FindEfcLight(f.g, &why);
  CKF(e.has_value(), "fixture: %s", why.c_str());
  if (!e) return;
  tl::LightSet s{};
  const bool built = tl::BuildLightSet(f.g, *e, cg::kAlphaLilac, kSetVa, kSetPhys, &s, &why);
  CKF(built, "build: %s", why.c_str());
  CK(tl::SetIntact(f.g, s, kSetVa));
  const uint32_t d0 = kSetVa + 0x6000, d1 = kSetVa + 0x6040;
  // one byte changed, the check, the byte put back (each from the intact set)
  struct Poke {
    const char* name;
    uint32_t at;
    uint8_t value;  // the byte's new value (xor-ed in when 0: see below)
    bool intact;
  };
  const uint8_t data_byte = f.Get8(kSetVa + 0x2000 + 777);
  CKF(data_byte != 0, "fixture: the data byte is not 0");
  const Poke pokes[] = {
      {"a data byte zeroed", kSetVa + 0x2000 + 777, 0x00, false},
      {"the first data byte", kSetVa, uint8_t(f.Get8(kSetVa) ^ 0x01), false},
      {"the last data byte (+0x5FFF)", kSetVa + 0x5FFF, uint8_t(f.Get8(kSetVa + 0x5FFF) ^ 0x80), false},
      {"desc 1 +12", d1 + 12, uint8_t(f.Get8(d1 + 12) ^ 0x10), false},
      {"desc 0 +8 (first compared byte)", d0 + 8, uint8_t(f.Get8(d0 + 8) ^ 0x01), false},
      {"desc 1 +39 (last compared byte)", d1 + 39, uint8_t(f.Get8(d1 + 39) ^ 0x01), false},
      {"desc 0 +0 low byte zeroed", d0 + 3, 0x00, false},
      {"desc 0 +0 type bit 18", d0 + 1, uint8_t(f.Get8(d0 + 1) ^ 0x04), false},
      {"desc 0 +0 bit 24", d0 + 0, uint8_t(f.Get8(d0 + 0) ^ 0x01), false},
      {"desc 0 +0 bind count bits", d0 + 1, uint8_t(f.Get8(d0 + 1) | 0x50), true},
      {"desc 1 +0 bind count bits", d1 + 1, uint8_t(f.Get8(d1 + 1) | 0xF8), true},
      {"desc 1 +4 (fence)", d1 + 4, uint8_t(f.Get8(d1 + 4) ^ 0xFF), true},
      {"desc 0 +7 (fence)", d0 + 7, uint8_t(f.Get8(d0 + 7) ^ 0x01), true},
      {"desc 0 +40 (past the copy)", d0 + 40, uint8_t(f.Get8(d0 + 40) ^ 0xFF), true},
  };
  for (const Poke& p : pokes) {
    const uint8_t old = f.Get8(p.at);
    CKF(old != p.value, "fixture: %s changes nothing", p.name);
    f.Put8(p.at, p.value);
    CKF(tl::SetIntact(f.g, s, kSetVa) == p.intact, "%s: SetIntact %s", p.name, p.intact ? "false" : "true");
    f.Put8(p.at, old);
  }
  CK(tl::SetIntact(f.g, s, kSetVa));
  // the rewrite: data, +8..+39 and +0's other bits put back; the bind count bits and +4 kept as they now are
  f.guarded = {{kDescA, kDescA + 40}, {kDescB, kDescB + 40}, {kDataA, kDataA + 8192}, {kDataB, kDataB + 16384}};
  const Bytes built_data = f.GetBytes(kSetVa, 0x6000);
  f.Put8(kSetVa + 0x2000 + 777, 0x00);
  f.Put8(d1 + 12, uint8_t(f.Get8(d1 + 12) ^ 0x10));
  f.Put8(d0 + 36, uint8_t(f.Get8(d0 + 36) ^ 0x22));
  const uint32_t built0 = f.Get32(d0);
  CKF((built0 & kBindMask) == 0 && ((built0 >> 16) & 7) == 3, "fixture: built +0 %08x", built0);
  f.Put32(d0, (built0 & ~0x00070000u) | 0x00010000u | 0x00500000u);  // type bits changed, bind count 0b01010
  f.Put32(d1 + 4, 0xDEADBEEFu);
  f.Put32(d1, f.Get32(d1) | 0x00880000u);  // desc 1's bind count 0b10001
  const uint32_t bind1 = f.Get32(d1);
  CK(!tl::SetIntact(f.g, s, kSetVa));
  const size_t w0 = f.writes;
  const bool rewritten = tl::RewriteLightSet(f.g, *e, cg::kAlphaLilac, kSetVa, s, &why);
  CKF(rewritten, "rewrite: %s", why.c_str());
  CK(tl::SetIntact(f.g, s, kSetVa));
  CKF(f.GetBytes(kSetVa, 0x6000) == built_data, "the rewrite did not put the data back");
  CKF(f.Get32(d0) == (built0 | 0x00500000u), "desc 0 +0 after the rewrite %08x (want %08x: type back, bind count kept)",
      f.Get32(d0), built0 | 0x00500000u);
  CKF(f.Get32(d1) == bind1, "desc 1 +0 after the rewrite %08x (want %08x)", f.Get32(d1), bind1);
  CKF(f.Get32(d1 + 4) == 0xDEADBEEFu, "desc 1 +4 after the rewrite %08x (want it kept)", f.Get32(d1 + 4));
  CKF(f.GetBytes(d0 + 8, 32) == Bytes(s.built_desc[0].begin() + 8, s.built_desc[0].end()) &&
          f.GetBytes(d1 + 8, 32) == Bytes(s.built_desc[1].begin() + 8, s.built_desc[1].end()),
      "+8..+39 not put back");
  CKF(f.writes > w0 && f.guarded_writes == 0, "%zu writes, %zu into a source range", f.writes - w0, f.guarded_writes);
}

static void TestRewriteRefusals() {
  Group("RewriteRefusals");
  // ruling TC40: every refusal of RewriteLightSet by its own reason, nothing written
  Fake f;
  Lay(f, Layout());
  std::string why;
  const std::optional<tl::EfcLight> e = tl::FindEfcLight(f.g, &why);
  CKF(e.has_value(), "fixture: %s", why.c_str());
  if (!e) return;
  tl::LightSet s{};
  const bool built = tl::BuildLightSet(f.g, *e, cg::kAlphaRed, kSetVa, kSetPhys, &s, &why);
  CKF(built, "build: %s", why.c_str());
  f.Put8(kSetVa + 0x1234, uint8_t(f.Get8(kSetVa + 0x1234) ^ 0x5A));  // damage: the set is not intact
  CK(!tl::SetIntact(f.g, s, kSetVa));
  // (each call is its own statement: a check's message arguments may be evaluated before its condition, #0811)
  const size_t w0 = f.writes;
  why.clear();
  bool ok = tl::RewriteLightSet(f.g, *e, cg::kAlphaRed, kSetVa + 0x800, s, &why);
  CKF(!ok && Has(why, "not 4 KiB aligned") && f.writes == w0, "rewrite, an unaligned set address: why '%s', %zu writes",
      why.c_str(), f.writes - w0);
  tl::EfcLight twice = *e;
  twice.tex[1] = twice.tex[0];
  why.clear();
  ok = tl::RewriteLightSet(f.g, twice, cg::kAlphaRed, kSetVa, s, &why);
  CKF(!ok && Has(why, "sizes") && f.writes == w0, "rewrite, 128x128 twice: why '%s', %zu writes", why.c_str(),
      f.writes - w0);
  why.clear();
  ok = tl::RewriteLightSet(f.g, *e, cg::AlphaRecipe{361.0, 0.3, 1.2}, kSetVa, s, &why);
  CKF(!ok && Has(why, "recolour") && f.writes == w0, "rewrite, a recipe outside the domain: why '%s', %zu writes",
      why.c_str(), f.writes - w0);
  // efc0's data changed since the build (one index byte of texture B: its recolour differs): refused, nothing written
  f.Put8(kDataB + 8 * 10 + 5, uint8_t(f.Get8(kDataB + 8 * 10 + 5) ^ 0x0F));
  why.clear();
  ok = tl::RewriteLightSet(f.g, *e, cg::kAlphaRed, kSetVa, s, &why);
  CKF(!ok && Has(why, "source changed") && f.writes == w0, "rewrite, source changed: why '%s', %zu writes", why.c_str(),
      f.writes - w0);
  CK(!tl::SetIntact(f.g, s, kSetVa));
}

// ---- fighters, rows and the store ----

static constexpr uint32_t kPlayerRec = 0x83033B40, kPlayerStride = 156;
static constexpr uint32_t kTagOdd = 0x830BC6C0, kTagEven = 0x830BCEB0;
static constexpr uint32_t kLoadRow = 0x830ADBEC, kLoadStride = 44;
static constexpr uint32_t kCallA = 0x827363F8, kCallB = 0x827364D8;
static constexpr uint32_t kOther[14] = {0x82740E2C, 0x82740F00, 0x827410B8, 0x8274117C, 0x82741394, 0x82741458, 0x82743244,
                                        0x82743308, 0x827434C4, 0x82743580, 0x8274373C, 0x827437F8, 0x827439A8, 0x82743A6C};
static constexpr uint32_t kR5 = 0x7018EC10;  // a stack address (recon Q5: stacks from 0x70000000)
// Alpha's models in the rows: 7 red, 8 blue, 9 lilac; 0 her COS. 1 (no row).
static constexpr uint8_t kRed = 7, kBlue = 8, kLilac = 9, kVanilla = 0;

static void SetPlayerSlot(Fake& f, uint32_t p, uint8_t slot) { f.Put8(kPlayerRec + kPlayerStride * p + 33, slot); }
static void SetTagSlot(Fake& f, bool odd, uint8_t slot) { f.Put8((odd ? kTagOdd : kTagEven) + 8, slot); }
static void SetLoadRow(Fake& f, uint32_t slot, uint8_t character, uint8_t model) {
  const uint32_t row = kLoadRow + kLoadStride * slot;
  f.Put8(row + 3, character);
  f.Put8(row + 4, kLilac);  // what is asked: a decoy with a row
  f.Put8(row + 5, character);
  f.Put8(row + 6, model);
}
// *(*(r5 + 88)) = word
static void SetList(Fake& f, uint32_t word) {
  f.Put32(kR5 + 88, kR5 + 96);
  f.Put32(kR5 + 96, word);
}
static ac::Rows FullRows() {
  ac::Rows r;
  r.installed = true;
  r.by_model[kRed] = cc::AlphaRowFor(cc::Slot::kAlphaRed);
  r.by_model[kBlue] = cc::AlphaRowFor(cc::Slot::kAlphaBlue);
  r.by_model[kLilac] = cc::AlphaRowFor(cc::Slot::kAlphaLilac);
  r.names[kRed] = "alpha_red";
  r.names[kBlue] = "alpha_blue";
  r.names[kLilac] = "alpha_lilac";
  r.lights = r.names;  // each of the three has its own light
  return r;
}
static tl::EfcLight Efc(uint32_t desc_a = kDescA, uint32_t desc_b = kDescB) {
  tl::EfcLight e{};
  e.tex[0] = {desc_a, kDataA, 8192, 128, 128};
  e.tex[1] = {desc_b, kDataB, 16384, 128, 256};
  return e;
}

// A store with a build that writes nothing: set i's descriptors are kBlockVa + 0x7000 * i + 0x6000 (+ 0x40).
struct World {
  Fake f;
  ac::Rows rows = FullRows();
  tl::SetStore store;
  std::vector<std::array<uint32_t, 4>> builds;  // (recipe, set index, tex[0].desc, tex[1].desc) per build call
  std::vector<tl::LightSet> wrote;              // the set each build call wrote
  bool build_ok = true;
  std::function<bool(const tl::EfcLight&, uint32_t, uint32_t, tl::LightSet*)> build =
      [this](const tl::EfcLight& e, uint32_t recipe, uint32_t index, tl::LightSet* out) {
        builds.push_back({recipe, index, e.tex[0].desc, e.tex[1].desc});
        out->desc[0] = kBlockVa + 0x7000 * index + 0x6000;
        out->desc[1] = out->desc[0] + 0x40;
        out->data_hash = 0xABC00000ull + 16 * recipe + index;
        out->built_desc[0].fill(uint8_t(0x10 + index));
        out->built_desc[1].fill(uint8_t(0x20 + recipe));
        wrote.push_back(*out);
        return build_ok;
      };
  std::optional<tl::Swap> SwapFull(uint32_t lr, int fighter, const tl::EfcLight& e = Efc()) {
    return tl::Replacement(f.g, lr, kR5, fighter, e, rows, store, build);
  }
  // the descriptor of the swap (Replacement's desc), or none
  std::optional<uint32_t> Swap(uint32_t lr, int fighter, const tl::EfcLight& e = Efc()) {
    const std::optional<tl::Swap> s = SwapFull(lr, fighter, e);
    return s ? std::optional<uint32_t>(s->desc) : std::nullopt;
  }
};
static bool SameSet(const tl::LightSet& a, const tl::LightSet& b) {
  return a.desc[0] == b.desc[0] && a.desc[1] == b.desc[1] && a.data_hash == b.data_hash && a.built_desc == b.built_desc;
}
static uint32_t SetDesc(uint32_t index, int k) { return kBlockVa + 0x7000 * index + 0x6000 + 0x40 * uint32_t(k); }

static void TestResolveFollowsModel() {
  Group("ResolveFollowsModelChange");
  World w;
  SetPlayerSlot(w.f, 0, 1);
  SetLoadRow(w.f, 1, 16, kRed);
  SetList(w.f, kDescA);
  std::optional<uint32_t> r = w.Swap(kCallA, 0);
  CKF(tl::RecipeIndexFor(w.f.g, 0, w.rows) == std::optional<uint32_t>(0), "red: index 0");
  CKF(r == std::optional<uint32_t>(SetDesc(0, 0)), "red: %08x", r.value_or(0));
  SetLoadRow(w.f, 1, 16, kBlue);
  r = w.Swap(kCallA, 0);
  CKF(tl::RecipeIndexFor(w.f.g, 0, w.rows) == std::optional<uint32_t>(1), "blue: index 1");
  CKF(r == std::optional<uint32_t>(SetDesc(1, 0)), "blue: %08x", r.value_or(0));
  SetLoadRow(w.f, 1, 16, kVanilla);
  CK(!tl::RecipeIndexFor(w.f.g, 0, w.rows).has_value());
  CK(!w.Swap(kCallA, 0).has_value());
  SetLoadRow(w.f, 1, 16, kRed);
  CK(w.Swap(kCallA, 0) == std::optional<uint32_t>(SetDesc(0, 0)));
  CKF(w.builds.size() == 2 && w.builds[0][0] == 0 && w.builds[0][1] == 0 && w.builds[1][0] == 1 && w.builds[1][1] == 1,
      "%zu builds", w.builds.size());
  CKF(w.f.writes == 0, "%zu writes", w.f.writes);
}

static void TestNoSwapCharacter() {
  Group("NoSwapWhenRowCharacterNot16");
  World w;
  SetPlayerSlot(w.f, 0, 1);
  SetLoadRow(w.f, 1, 16, kRed);
  SetList(w.f, kDescA);
  CK(w.Swap(kCallA, 0).has_value());  // the control: the same fixture with character 16
  for (uint8_t c : {uint8_t(18), uint8_t(0), uint8_t(17), uint8_t(15)}) {
    SetLoadRow(w.f, 1, c, kRed);  // a model number of another character that has an Alpha row
    CKF(!tl::RecipeIndexFor(w.f.g, 0, w.rows).has_value() && !w.Swap(kCallA, 0).has_value(), "character %u", c);
  }
  CKF(w.builds.size() == 1, "%zu builds", w.builds.size());
}

static void TestNoSwapNoLoadRow() {
  Group("NoSwapWhenNoLoadRow");
  World w;
  for (uint32_t s = 0; s < 6; ++s) SetLoadRow(w.f, s, 16, kRed);  // rows 4 and 5 lie past the table (other data)
  SetList(w.f, kDescA);
  SetPlayerSlot(w.f, 0, 3);
  CK(w.Swap(kCallA, 0).has_value());  // slot 3: the last load row
  for (uint8_t slot : {uint8_t(4), uint8_t(5), uint8_t(255)}) {
    SetPlayerSlot(w.f, 0, slot);
    CKF(!tl::RecipeIndexFor(w.f.g, 0, w.rows).has_value() && !w.Swap(kCallA, 0).has_value(), "slot %u", slot);
  }
}

static void TestNoSwapEmptyRows() {
  Group("NoSwapWithEmptyRows");
  World w;
  SetPlayerSlot(w.f, 0, 0);
  SetLoadRow(w.f, 0, 16, kRed);
  SetList(w.f, kDescA);
  CK(w.Swap(kCallA, 0).has_value());  // the control: full rows
  w.rows = ac::Rows{};
  CK(!w.Swap(kCallA, 0).has_value());
  w.rows = FullRows();
  w.rows.lights = {};  // installed, no lights
  CK(!w.Swap(kCallA, 0).has_value());
  w.rows = FullRows();
  w.rows.installed = false;  // lights, not installed
  CK(!tl::RecipeIndexFor(w.f.g, 0, w.rows).has_value() && !w.Swap(kCallA, 0).has_value());
  CKF(w.builds.size() == 1, "%zu builds", w.builds.size());
}

static void TestTagPartner() {
  Group("TagPartnerSlotFromPlayerRecord");
  // TC35: the dispatcher's r3 is the team (0/1); the player record's slot byte holds the active Tag partner's load slot.
  World w;
  SetPlayerSlot(w.f, 0, 2);
  SetPlayerSlot(w.f, 1, 3);
  SetLoadRow(w.f, 0, 3, kVanilla);  // slot = r3 would land here: another character, no row
  SetLoadRow(w.f, 1, 3, kVanilla);
  SetLoadRow(w.f, 2, 16, kBlue);   // index 1
  SetLoadRow(w.f, 3, 16, kLilac);  // index 2
  SetTagSlot(w.f, false, 3);       // kTagEven (r3 0 read through the Tag records): lilac, another recipe
  SetTagSlot(w.f, true, 2);        // kTagOdd (r3 1): blue
  const std::optional<uint32_t> i0 = tl::RecipeIndexFor(w.f.g, 0, w.rows), i1 = tl::RecipeIndexFor(w.f.g, 1, w.rows);
  CKF(i0 == std::optional<uint32_t>(1) && i0 != std::optional<uint32_t>(2), "r3 0: %d", i0 ? int(*i0) : -1);
  CKF(i1 == std::optional<uint32_t>(2) && i1 != std::optional<uint32_t>(1), "r3 1: %d", i1 ? int(*i1) : -1);
  SetList(w.f, kDescA);
  CK(w.Swap(kCallA, 0) == std::optional<uint32_t>(SetDesc(0, 0)) && w.builds.size() == 1 && w.builds[0][0] == 1);
}

static void TestSharedRecipe() {
  Group("SharedRecipeOneSet");
  World w;
  SetPlayerSlot(w.f, 0, 0);
  SetPlayerSlot(w.f, 1, 1);
  SetLoadRow(w.f, 0, 16, kRed);
  SetLoadRow(w.f, 1, 16, kRed);
  SetList(w.f, kDescA);
  const std::optional<uint32_t> a0 = w.Swap(kCallA, 0), a1 = w.Swap(kCallA, 1);
  SetList(w.f, kDescB);
  const std::optional<uint32_t> b1 = w.Swap(kCallB, 1);
  CKF(a0 == std::optional<uint32_t>(SetDesc(0, 0)) && a1 == a0, "A: %08x %08x", a0.value_or(0), a1.value_or(0));
  CKF(b1 == std::optional<uint32_t>(SetDesc(0, 1)), "B: %08x", b1.value_or(0));
  CKF(w.builds.size() == 1 && w.builds[0][2] == kDescA && w.builds[0][3] == kDescB, "%zu builds", w.builds.size());
}

static void TestTwoRecipes() {
  Group("TwoRecipesTwoSets");
  World w;
  SetPlayerSlot(w.f, 0, 0);
  SetPlayerSlot(w.f, 1, 1);
  SetLoadRow(w.f, 0, 16, kRed);
  SetLoadRow(w.f, 1, 16, kLilac);
  SetList(w.f, kDescB);
  const std::optional<uint32_t> b0 = w.Swap(kCallB, 0), b1 = w.Swap(kCallB, 1);
  CKF(b0 == std::optional<uint32_t>(SetDesc(0, 1)) && b1 == std::optional<uint32_t>(SetDesc(1, 1)), "%08x %08x",
      b0.value_or(0), b1.value_or(0));
  CKF(w.builds.size() == 2 && w.builds[0][0] == 0 && w.builds[1][0] == 2 && w.builds[1][1] == 1, "%zu builds",
      w.builds.size());
}

static void TestNewSource() {
  Group("NewSourceNewSet");
  World w;
  SetPlayerSlot(w.f, 0, 0);
  SetLoadRow(w.f, 0, 16, kRed);
  SetList(w.f, kDescA);
  CK(w.Swap(kCallA, 0) == std::optional<uint32_t>(SetDesc(0, 0)));
  const tl::EfcLight moved = Efc(kDescA + 0x100, kDescB + 0x100);  // efc0 loaded again elsewhere
  SetList(w.f, kDescA + 0x100);
  CK(w.Swap(kCallA, 0, moved) == std::optional<uint32_t>(SetDesc(1, 0)));
  const tl::EfcLight b_only = Efc(kDescA, kDescB + 0x200);  // only tex[1]'s descriptor differs
  SetList(w.f, kDescA);
  CK(w.Swap(kCallA, 0, b_only) == std::optional<uint32_t>(SetDesc(2, 0)));
  CK(w.Swap(kCallA, 0) == std::optional<uint32_t>(SetDesc(0, 0)));  // the first source again: its own set
  CKF(w.builds.size() == 3 && w.builds[1][2] == kDescA + 0x100 && w.builds[2][3] == kDescB + 0x200, "%zu builds",
      w.builds.size());
}

static void TestNinthKey() {
  Group("NinthKeyNoSwap");
  World w;
  SetPlayerSlot(w.f, 0, 0);
  SetLoadRow(w.f, 0, 16, kRed);
  for (uint32_t i = 0; i < tl::kMaxLightSets + 1; ++i) {
    SetList(w.f, kDescA + 0x100 * i);
    const std::optional<uint32_t> r = w.Swap(kCallA, 0, Efc(kDescA + 0x100 * i, kDescB + 0x100 * i));
    if (i < tl::kMaxLightSets) {
      CKF(r == std::optional<uint32_t>(SetDesc(i, 0)), "key %u (place %u): %08x", i + 1, i, r.value_or(0));
      CKF(!w.store.Full(), "full after key %u", i + 1);
    } else {
      CKF(!r.has_value() && w.store.Full(), "key past capacity: %s, full %d", r ? "swapped" : "none", int(w.store.Full()));
    }
  }
  CKF(w.builds.size() == tl::kMaxLightSets, "%zu builds", w.builds.size());
  SetList(w.f, kDescA);
  CK(w.Swap(kCallA, 0) == std::optional<uint32_t>(SetDesc(0, 0)));  // a built set is still served
  CKF(w.builds.size() == tl::kMaxLightSets, "%zu builds", w.builds.size());
}

static void TestBuildOnce() {
  Group("BuildOnce");
  tl::SetStore store;
  int calls = 0;
  const auto cb = [&](uint32_t index, tl::LightSet* out) {
    ++calls;
    out->desc[0] = 0x1000 + index;
    out->desc[1] = 0x2000 + index;
    out->data_hash = 0x5EED;
    return true;
  };
  const std::optional<tl::LightSet> a = store.Get({1, kDescA, kDescB}, cb), b = store.Get({1, kDescA, kDescB}, cb);
  CKF(calls == 1, "%d builds", calls);
  CK(a.has_value() && b.has_value() && a->desc[0] == 0x1000 && b->desc[0] == 0x1000 && b->data_hash == 0x5EED);
}

static void TestFailedNotRetried() {
  Group("FailedNotRetried");
  tl::SetStore store;
  int calls = 0;
  bool ok = false;
  const auto cb = [&](uint32_t index, tl::LightSet* out) {
    ++calls;
    out->desc[0] = 0x1000 + index;
    return ok;
  };
  CK(!store.Get({0, kDescA, kDescB}, cb).has_value());
  ok = true;  // the same key never builds again, even when a build would now work
  CK(!store.Get({0, kDescA, kDescB}, cb).has_value());
  CKF(calls == 1, "%d builds", calls);
  const std::optional<tl::LightSet> other = store.Get({1, kDescA, kDescB}, cb);  // another key: the next place
  CKF(calls == 2 && other.has_value() && other->desc[0] == 0x1001, "%d builds", calls);
}

static void TestStoreConcurrent() {
  Group("StoreConcurrentGet");
  tl::SetStore store;
  std::atomic<int> calls{0}, ready{0};
  const auto cb = [&](uint32_t index, tl::LightSet* out) {
    calls.fetch_add(1);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    out->desc[0] = 0x1000 + index;
    out->desc[1] = 0x2000 + index;
    out->data_hash = 0xC0C0;
    return true;
  };
  std::optional<tl::LightSet> got[2];
  std::thread t[2];
  for (int i = 0; i < 2; ++i)
    t[i] = std::thread([&, i] {
      ready.fetch_add(1);
      while (ready.load() < 2) std::this_thread::yield();
      got[i] = store.Get({2, kDescA, kDescB}, cb);
    });
  for (std::thread& th : t) th.join();
  const bool same = got[0] && got[1] && got[0]->desc[0] == got[1]->desc[0] && got[0]->desc[1] == got[1]->desc[1] &&
                    got[0]->data_hash == got[1]->data_hash;
  CKF(calls.load() == 1 && same, "%d builds, same %d", calls.load(), int(same));
}

static void TestOtherCallers() {
  Group("OtherCallersUntouched");
  World w;
  SetPlayerSlot(w.f, 0, 0);
  SetLoadRow(w.f, 0, 16, kRed);
  for (uint32_t word : {kDescA, kDescB}) {  // either descriptor: an lr guard read as "not A, so B" would swap B's
    SetList(w.f, word);
    for (uint32_t lr : kOther) CKF(!w.Swap(lr, 0).has_value(), "lr %08x, word %08x", lr, word);
  }
  CKF(w.f.writes == 0 && w.builds.empty(), "%zu writes, %zu builds", w.f.writes, w.builds.size());
  SetList(w.f, kDescA);
  CK(w.Swap(kCallA, 0).has_value());  // the control
}

static void TestNoFighter() {
  Group("NoFighterNoSwap");
  World w;
  SetPlayerSlot(w.f, 0, 0);
  SetLoadRow(w.f, 0, 16, kRed);
  SetLoadRow(w.f, 2, 16, kRed);
  SetTagSlot(w.f, true, 2);   // fighters 3 and -1 (odd) read kTagOdd: slot 2, an Alpha row
  SetTagSlot(w.f, false, 2);  // fighter 4 (even) reads kTagEven: the same row, so only the fighter bound refuses it
  SetList(w.f, kDescA);
  CK(!w.Swap(kCallA, -1).has_value());
  CK(!w.Swap(kCallA, 4).has_value());
  CK(w.Swap(kCallA, 3) == std::optional<uint32_t>(SetDesc(0, 0)));
  CK(w.Swap(kCallA, 0) == std::optional<uint32_t>(SetDesc(0, 0)));
  CKF(w.f.writes == 0, "%zu writes", w.f.writes);
}

static void TestForeignDescriptor() {
  Group("ForeignDescriptorUntouched");
  World w;
  SetPlayerSlot(w.f, 0, 0);
  SetLoadRow(w.f, 0, 16, kRed);
  SetList(w.f, kDescB);
  CK(!w.Swap(kCallA, 0).has_value());  // call A meeting texture B's descriptor
  SetList(w.f, kDescA);
  CK(!w.Swap(kCallB, 0).has_value());  // call B meeting texture A's
  SetList(w.f, 0xE0001234);
  CK(!w.Swap(kCallA, 0).has_value() && !w.Swap(kCallB, 0).has_value());
  CKF(w.builds.empty() && w.f.writes == 0, "%zu builds, %zu writes", w.builds.size(), w.f.writes);
  SetList(w.f, kDescB);
  CK(w.Swap(kCallB, 0) == std::optional<uint32_t>(SetDesc(0, 1)));
  SetList(w.f, kDescA);
  CK(w.Swap(kCallA, 0) == std::optional<uint32_t>(SetDesc(0, 0)));
}

static void TestScopeFreshThread() {
  Group("FighterScopeFreshThread");
  int seen = 99, seen_under_main = 99;
  std::thread([&] { seen = tl::FighterScope::Current(); }).join();
  CKF(seen == -1, "a fresh thread reads %d", seen);
  {
    tl::FighterScope outer(2);
    std::thread([&] { seen_under_main = tl::FighterScope::Current(); }).join();
  }
  CKF(seen_under_main == -1, "another thread sees this thread's scope: %d", seen_under_main);
}

static void TestScopeNests() {
  Group("FighterScopeNests");
  const int before = tl::FighterScope::Current();
  {
    tl::FighterScope outer(1);
    CK(tl::FighterScope::Current() == 1);
    {
      tl::FighterScope inner(2);
      CK(tl::FighterScope::Current() == 2);
    }
    CK(tl::FighterScope::Current() == 1);
  }
  CK(tl::FighterScope::Current() == before);
}

static void TestScopeThrow() {
  Group("FighterScopeRestoresOnThrow");
  bool caught = false;
  {
    tl::FighterScope outer(0);
    try {
      tl::FighterScope inner(3);
      throw std::runtime_error("from the game's function");
    } catch (const std::runtime_error&) {
      caught = true;
    }
    CK(caught && tl::FighterScope::Current() == 0);
  }
  CK(tl::FighterScope::Current() == -1);
}

static void TestRecipeIndexSlots() {
  Group("RecipeIndexFromSlots");
  // TC37 c: the index is the LIGHT's position among colour_costumes::Slots() rows with character 16 (the real table). A
  // costume that borrows a colour's light has that colour's index; one without a light has none.
  static const int kWant[] = {0, 1, 2, 3, 4, 0, 0, -1, 3, -1, -1};  // red .. fallen angel, then the Christmas costumes
  uint32_t i = 0;
  for (const cc::SlotDef& d : cc::Slots()) {
    if (d.character != 16) continue;
    World w;
    static_cast<ac::RowMap&>(w.rows) =
        ac::RowsByModel({{16, 50 + i, i, std::string("colour ") + d.name, false}});  // as the app builds them
    w.rows.installed = true;
    CK(w.rows.names[50 + i] == d.name && w.rows.by_model[50 + i].has_value());
    SetPlayerSlot(w.f, 0, 0);
    SetLoadRow(w.f, 0, 16, uint8_t(50 + i));
    const std::optional<uint32_t> r = tl::RecipeIndexFor(w.f.g, 0, w.rows);
    const int want = i < std::size(kWant) ? kWant[i] : -2;
    CKF((r ? int(*r) : -1) == want, "%s: %d (want %d)", d.name, r ? int(*r) : -1, want);
    CKF(!r || *r < tl::kAlphaRecipeStride, "%s: %u is no recipe of the block", d.name, r ? *r : 0);
    ++i;
  }
  CKF(i == 11, "%u Alpha rows", i);
  // D1's order, by hand: red 0, blue 1, lilac 2
  World w;
  SetPlayerSlot(w.f, 0, 0);
  const uint8_t models[3] = {kRed, kBlue, kLilac};
  for (uint32_t k = 0; k < 3; ++k) {
    SetLoadRow(w.f, 0, 16, models[k]);
    CK(tl::RecipeIndexFor(w.f.g, 0, w.rows) == std::optional<uint32_t>(k));
  }
  // a name with no Alpha recipe (a Spartan slot's) gives none, nor does a slot's own name without a light
  w.rows.names[60] = "alpha_red";
  w.rows.lights[60] = "spartan_h3_pink";
  SetLoadRow(w.f, 0, 16, 60);
  CK(!tl::RecipeIndexFor(w.f.g, 0, w.rows).has_value());
  w.rows.lights[60].clear();
  CK(!tl::RecipeIndexFor(w.f.g, 0, w.rows).has_value());
}

static void TestSwapCarriesStoreSet() {
  Group("SwapCarriesStoreSet");
  // ruling TC41: Replacement gives the store's place and its copy of the set, for the hook's D9 check
  World w;
  SetPlayerSlot(w.f, 0, 0);
  SetPlayerSlot(w.f, 1, 1);
  SetLoadRow(w.f, 0, 16, kRed);
  SetLoadRow(w.f, 1, 16, kLilac);
  SetList(w.f, kDescA);
  const std::optional<tl::Swap> a = w.SwapFull(kCallA, 0);  // the first key: place 0
  SetList(w.f, kDescB);
  const std::optional<tl::Swap> b = w.SwapFull(kCallB, 1);  // the second key: place 1
  const std::optional<tl::Swap> again = w.SwapFull(kCallB, 0);  // the first key again, from the store
  // the second key again: the found path at place 1, so a found path that reports no index cannot read as right (TC42)
  const std::optional<tl::Swap> second_again = w.SwapFull(kCallB, 1);
  CKF(w.wrote.size() == 2, "%zu builds", w.wrote.size());
  if (w.wrote.size() != 2) return;
  CKF(a && a->set_index == 0 && a->desc == SetDesc(0, 0) && SameSet(a->set, w.wrote[0]), "first: index %u",
      a ? a->set_index : 99u);
  CKF(b && b->set_index == 1 && b->desc == SetDesc(1, 1) && SameSet(b->set, w.wrote[1]), "second: index %u",
      b ? b->set_index : 99u);
  CKF(again && again->set_index == 0 && again->desc == SetDesc(0, 1) && SameSet(again->set, w.wrote[0]),
      "first again: index %u", again ? again->set_index : 99u);
  CKF(second_again && second_again->set_index == 1 && second_again->desc == SetDesc(1, 1) &&
          SameSet(second_again->set, w.wrote[1]),
      "second again: index %u", second_again ? second_again->set_index : 99u);
  CK(!SameSet(w.wrote[0], w.wrote[1]));  // fixture: the two builds wrote different sets
}

static void TestRecipeForIndex() {
  Group("RecipeForIndexFromSlots");
  // the inverse of RecipeIndexFor's index over the real colour_costumes::Slots() rows of character 16: the five colours
  // have a recipe, the Christmas costumes after them have none of their own
  uint32_t i = 0;
  for (const cc::SlotDef& d : cc::Slots()) {
    if (d.character != 16) continue;
    const std::optional<cg::AlphaRecipe> want = cg::AlphaRecipeFor(d.name), got = tl::RecipeForIndex(i);
    CKF(want.has_value() == (i < tl::kAlphaRecipeStride) && got.has_value() == want.has_value(), "%u (%s)", i, d.name);
    CKF(!want || !got || (got->hue == want->hue && got->spread == want->spread && got->sat == want->sat), "%u (%s)", i,
        d.name);
    ++i;
  }
  CKF(i == 11, "%u Alpha rows", i);
  CKF(!tl::RecipeForIndex(i).has_value() && !tl::RecipeForIndex(0xFFFFFFFFu).has_value(), "past the %u rows", i);
  // D1's order, by hand: red 0, blue 1, lilac 2, light_blue 3, fallen_angel 4
  const cg::AlphaRecipe pins[5] = {cg::kAlphaRed, cg::kAlphaBlue, cg::kAlphaLilac, cg::kAlphaLightBlue,
                                   cg::kAlphaFallenAngel};
  for (uint32_t k = 0; k < 5; ++k) {
    const std::optional<cg::AlphaRecipe> got = tl::RecipeForIndex(k);
    CKF(got && got->hue == pins[k].hue && got->sat == pins[k].sat, "index %u", k);
  }
}

static void TestRowNameRows() {
  Group("RowNameRows");
  ac::Rows r = FullRows();
  r.names[255] = "edge";
  CK(ac::RowName(r, kRed) == "alpha_red" && ac::RowName(r, kLilac) == "alpha_lilac");
  CK(ac::RowName(r, 255) == "edge");
  CK(ac::RowName(r, 256).empty() && ac::RowName(r, 0xFFFFFFFFu).empty());
  CK(ac::RowName(r, kVanilla).empty());
  r.installed = false;
  CK(ac::RowName(r, kRed).empty());
}

// ---- the swap sequence (ruling TC44: DecideSwap) and the +0 store of the rewrite (ruling TC45) ----

static constexpr uint32_t kBlockPhys = kBlockVa - 0xE0000000 + 0x1000;  // as GetPhysicalAddress gives it (recon Q7)
static constexpr uint32_t kStride = 0x7000;                             // plan D3
static_assert(kBlockPhys == 0x01000000, "block physical address");

// A live store: sets built by the real BuildLightSet into the fake's block (place i at kBlockVa + 0x7000 * i) from the
// synthetic efc0, with the recipe RecipeForIndex gives the build's recipe index (as the hook's build does). Fighter 0
// is red (load slot 0, model 7: recipe 0), fighter 1 lilac (slot 1, model 9: recipe 2); the stack word is efc0's A.
struct Live {
  Fake f;
  ac::Rows rows = FullRows();
  tl::SetStore store;
  tl::RefusalLatch latch;
  tl::EfcLight efc{};
  bool found = false;
  std::vector<std::pair<uint32_t, uint32_t>> builds;  // (recipe, place) per build call
  tl::SetBuilder build = [this](const tl::EfcLight& e, uint32_t recipe, uint32_t index, tl::LightSet* out) {
    builds.push_back({recipe, index});
    const std::optional<cg::AlphaRecipe> r = tl::RecipeForIndex(recipe);
    std::string why;
    return r.has_value() &&
           tl::BuildLightSet(f.g, e, *r, kBlockVa + kStride * index, kBlockPhys + kStride * index, out, &why);
  };
  Live() {
    Lay(f, Layout());
    const std::optional<tl::EfcLight> e = tl::FindEfcLight(f.g, nullptr);
    found = e.has_value();
    if (e) efc = *e;
    SetPlayerSlot(f, 0, 0);
    SetPlayerSlot(f, 1, 1);
    SetLoadRow(f, 0, 16, kRed);
    SetLoadRow(f, 1, 16, kLilac);
    SetList(f, kDescA);
    f.read_watch = {{kDataA, kDataA + 8192}, {kDataB, kDataB + 16384}};  // efc0's data: read only by a build or rewrite
    // production's shape (the hook's Guest() always sets write_be32; ruling TC53): a descriptor's +0 is rewritten by one
    // 32-bit store, counted here and not in f.writes. The byte-wise +0 branch stays covered by
    // SetIntactDetectsZeroedBlock's rewrite (a Fake without write_be32).
    f.g.write_be32 = [this](uint32_t a, uint32_t v) {
      ++be32;
      f.Put32(a, v);
    };
  }
  Live(const Live&) = delete;
  Live& operator=(const Live&) = delete;
  size_t be32 = 0;
  tl::SwapDecision Decide(uint32_t lr, int fighter) {
    return tl::DecideSwap(f.g, lr, kR5, fighter, efc, rows, store, build, kBlockVa, latch);
  }
  void Zero() {
    f.writes = 0;
    f.watched_reads = 0;
    f.guarded_writes = 0;
    be32 = 0;
  }
};
static uint32_t Desc0(const tl::SwapDecision& d) { return d.swap ? d.swap->desc : 0; }

static void TestDecideIntact() {
  Group("DecideSwapIntactSwaps");
  Live L;
  CKF(L.found, "fixture: efc0 found");
  const tl::SwapDecision first = L.Decide(kCallA, 0);  // builds red's set in place 0, then checks it
  CKF(first.swap.has_value() && Desc0(first) == SetDesc(0, 0) && L.builds.size() == 1 && L.f.watched_reads > 0,
      "first call: swap %08x, %zu builds, %zu source reads", Desc0(first), L.builds.size(), L.f.watched_reads);
  L.Zero();
  const tl::SwapDecision d = L.Decide(kCallA, 0);  // the set is intact: swap, nothing written, no rewrite attempt
  CKF(d.swap.has_value() && Desc0(d) == kBlockVa + 0x6000 && d.swap->set_index == 0, "intact: swap %08x", Desc0(d));
  CKF(!d.rewrote && d.why.empty() && d.intact_checks == 1, "intact: rewrote %d, why '%s', %u checks", int(d.rewrote),
      d.why.c_str(), d.intact_checks);
  CKF(L.f.writes == 0 && L.f.watched_reads == 0, "intact: %zu writes, %zu reads of efc0's data", L.f.writes,
      L.f.watched_reads);
  SetList(L.f, kDescB);
  const tl::SwapDecision b = L.Decide(kCallB, 0);
  CKF(Desc0(b) == kBlockVa + 0x6040 && L.builds.size() == 1, "call B: swap %08x", Desc0(b));
}

static void TestDecideRewrites() {
  Group("DecideSwapRewritesDamaged");
  Live L;
  const tl::SwapDecision first = L.Decide(kCallA, 0);
  CKF(first.swap.has_value(), "fixture: the set built");
  if (!first.swap) return;
  const Bytes built = L.f.GetBytes(kBlockVa, 0x6000);
  L.f.Put8(kBlockVa + 0x2000 + 99, uint8_t(L.f.Get8(kBlockVa + 0x2000 + 99) ^ 0x3C));  // one data byte damaged
  CKF(!tl::SetIntact(L.f.g, first.swap->set, kBlockVa), "fixture: the damage is seen");
  L.Zero();
  const tl::SwapDecision d = L.Decide(kCallA, 0);
  CKF(d.swap.has_value() && Desc0(d) == SetDesc(0, 0) && d.rewrote && d.why.empty() && d.intact_checks == 2,
      "damaged: swap %08x, rewrote %d, why '%s', %u checks", Desc0(d), int(d.rewrote), d.why.c_str(), d.intact_checks);
  CKF(L.f.GetBytes(kBlockVa, 0x6000) == built && L.f.watched_reads > 0 && L.f.writes == 1,
      "the data put back by one write: %zu writes, %zu source reads", L.f.writes, L.f.watched_reads);
  // ruling TC54: the timing gives the longest single check beside the total (two checks here, each a 24 KiB hash)
  CKF(d.intact_max_ns > 0 && d.intact_max_ns < d.intact_ns, "two checks: max %llu ns, total %llu ns",
      (unsigned long long)d.intact_max_ns, (unsigned long long)d.intact_ns);
  // desc 0's +0 damaged (a type bit): put back by one 32-bit store, no byte write (production's write_be32)
  const uint32_t d0 = kBlockVa + 0x6000;
  const uint32_t w0 = L.f.Get32(d0);
  L.f.Put32(d0, w0 ^ 0x00040000u);
  L.Zero();
  const tl::SwapDecision e = L.Decide(kCallA, 0);
  CKF(Desc0(e) == SetDesc(0, 0) && e.rewrote && L.be32 == 1 && L.f.writes == 0 && L.f.Get32(d0) == w0,
      "+0 damaged: swap %08x, rewrote %d, %zu 32-bit stores, %zu byte writes, +0 %08x (want %08x)", Desc0(e),
      int(e.rewrote), L.be32, L.f.writes, L.f.Get32(d0), w0);
}

static void TestDecideLatch() {
  Group("DecideSwapSourceChangedLatched");
  Live L;
  CK(L.Decide(kCallA, 0).swap.has_value());  // red's set, place 0
  const uint8_t set_byte = L.f.Get8(kBlockVa + 0x10);
  L.f.Put8(kBlockVa + 0x10, uint8_t(set_byte ^ 0x01));  // the set damaged
  const uint8_t src = L.f.Get8(kDataB + 8 * 10 + 5);
  L.f.Put8(kDataB + 8 * 10 + 5, uint8_t(src ^ 0x0F));  // efc0's data changed since the build (an index byte)
  L.Zero();
  const tl::SwapDecision d1 = L.Decide(kCallA, 0);
  CKF(!d1.swap && Has(d1.why, "source changed") && L.f.writes == 0, "first: swap %08x, why '%s', %zu writes", Desc0(d1),
      d1.why.c_str(), L.f.writes);
  CKF(L.f.watched_reads > 0, "first: a rewrite attempt reads efc0's data (%zu reads)", L.f.watched_reads);
  L.Zero();
  const tl::SwapDecision d2 = L.Decide(kCallA, 0);  // the key is latched: no rewrite attempt, no new line
  CKF(!d2.swap && d2.why.empty() && L.f.watched_reads == 0 && L.f.writes == 0,
      "second: swap %08x, why '%s', %zu source reads, %zu writes", Desc0(d2), d2.why.c_str(), L.f.watched_reads,
      L.f.writes);
  L.f.Put8(kDataB + 8 * 10 + 5, src);  // the source as built again: the key stays latched (deliberate: no attempt)
  L.Zero();
  const tl::SwapDecision d3 = L.Decide(kCallA, 0);
  CKF(!d3.swap && d3.why.empty() && L.f.watched_reads == 0, "third: swap %08x, why '%s', %zu source reads", Desc0(d3),
      d3.why.c_str(), L.f.watched_reads);
  // ruling TC51: the latch stops rewrites, never the swap of an intact set: the key is still latched and its set is
  // intact again (the damaged byte put back by hand), so the first SetIntact decides: a swap after one check
  L.f.Put8(kBlockVa + 0x10, set_byte);
  L.Zero();
  const tl::SwapDecision d5 = L.Decide(kCallA, 0);
  CKF(Desc0(d5) == SetDesc(0, 0) && d5.intact_checks == 1 && !d5.rewrote && d5.why.empty() && L.f.watched_reads == 0,
      "latched, intact again: swap %08x, %u checks, rewrote %d, why '%s', %zu source reads", Desc0(d5),
      d5.intact_checks, int(d5.rewrote), d5.why.c_str(), L.f.watched_reads);
  // per key: lilac's set (another key, place 1) damaged gets its own rewrite
  CK(L.Decide(kCallA, 1).swap.has_value());
  L.f.Put8(kBlockVa + kStride + 0x10, uint8_t(L.f.Get8(kBlockVa + kStride + 0x10) ^ 0x01));
  L.Zero();
  const tl::SwapDecision d4 = L.Decide(kCallA, 1);
  CKF(Desc0(d4) == SetDesc(1, 0) && d4.rewrote && L.f.watched_reads > 0, "lilac: swap %08x, rewrote %d", Desc0(d4),
      int(d4.rewrote));
}

static void TestDecideRecipeReadOnce() {
  Group("DecideSwapRecipeReadOnce");
  // ruling TC52: the rewrite takes the recipe index the set's key was made with (read once, inside Replacement). The
  // load row changes from red to blue between that read and the rewrite (when SetIntact first reads the set's data):
  // the rewrite must still be red's.
  Live L;
  CK(L.Decide(kCallA, 0).swap.has_value());  // red (recipe 0) in place 0
  const Bytes built = L.f.GetBytes(kBlockVa, 0x6000);
  L.f.Put8(kBlockVa + 0x2000 + 40, uint8_t(L.f.Get8(kBlockVa + 0x2000 + 40) ^ 0x21));
  bool fired = false;
  L.f.on_read = [&L, &fired](uint32_t a) {
    if (fired || a != kBlockVa) return;
    fired = true;
    SetLoadRow(L.f, 0, 16, kBlue);  // fighter 0 now blue (recipe 1)
  };
  L.Zero();
  const tl::SwapDecision d = L.Decide(kCallA, 0);
  L.f.on_read = nullptr;
  CKF(fired && tl::RecipeIndexFor(L.f.g, 0, L.rows) == std::optional<uint32_t>(1), "fixture: the row changed to blue");
  CKF(Desc0(d) == SetDesc(0, 0) && d.rewrote && d.why.empty(), "red's set rewritten: swap %08x, rewrote %d, why '%s'",
      Desc0(d), int(d.rewrote), d.why.c_str());
  CKF(L.f.GetBytes(kBlockVa, 0x6000) == built, "place 0 is not red's data after the rewrite");
}

static void TestDecideStillDamaged() {
  Group("DecideSwapStillNotIntact");
  Live L;
  CK(L.Decide(kCallA, 0).swap.has_value());
  const uint32_t at = kBlockVa + 0x1000 + 7;
  L.f.Put8(at, uint8_t(L.f.Get8(at) ^ 0x81));
  L.f.stuck = {{at, at + 1}};  // the rewrite's write to this byte does not hold
  L.Zero();
  const tl::SwapDecision d = L.Decide(kCallA, 0);
  CKF(!d.swap && Has(d.why, "still not intact") && !d.rewrote && d.intact_checks == 2,
      "swap %08x, why '%s', rewrote %d, %u checks", Desc0(d), d.why.c_str(), int(d.rewrote), d.intact_checks);
  CKF(L.f.watched_reads > 0 && L.f.writes == 1, "the rewrite ran: %zu source reads, %zu writes", L.f.watched_reads,
      L.f.writes);
}

static void TestDecideRecipeNotPlace() {
  Group("DecideSwapRewriteRecipeNotPlace");
  Live L;
  const tl::SwapDecision lilac = L.Decide(kCallA, 1);  // the first key: lilac (recipe 2) in place 0
  const tl::SwapDecision red = L.Decide(kCallA, 0);    // the second: red (recipe 0) in place 1
  CKF(lilac.swap && lilac.swap->set_index == 0 && red.swap && red.swap->set_index == 1 && L.builds.size() == 2 &&
          L.builds[1].first == 0 && L.builds[1].second == 1,
      "fixture: lilac at place 0, red at place 1 (%zu builds)", L.builds.size());
  const Layout lay;
  const Bytes red_small = Recoloured(DataOf(lay, 0), cg::kAlphaRed), red_tall = Recoloured(DataOf(lay, 1), cg::kAlphaRed);
  const Bytes blue_small = Recoloured(DataOf(lay, 0), cg::kAlphaBlue);  // RecipeForIndex(1): place 1's index as a recipe
  const uint32_t set1 = kBlockVa + kStride;
  CKF(red_small.size() == 8192 && red_small != blue_small && L.f.GetBytes(set1, 8192) == red_small,
      "fixture: place 1 holds red, which differs from blue");
  const Bytes lilac_set = L.f.GetBytes(kBlockVa, 0x7000);
  L.f.Put8(set1 + 0x2000 + 5, uint8_t(L.f.Get8(set1 + 0x2000 + 5) ^ 0x44));
  L.Zero();
  const tl::SwapDecision d = L.Decide(kCallA, 0);
  CKF(Desc0(d) == SetDesc(1, 0) && d.rewrote && d.why.empty(), "red rewritten: swap %08x, rewrote %d, why '%s'", Desc0(d),
      int(d.rewrote), d.why.c_str());
  CKF(L.f.GetBytes(set1, 8192) == red_small && L.f.GetBytes(set1 + 0x2000, 16384) == red_tall,
      "place 1 is not red's data after the rewrite");
  CKF(L.f.GetBytes(kBlockVa, 0x7000) == lilac_set, "place 0 (lilac) was written");
}

static void TestDecideNoReplacement() {
  Group("DecideSwapNoReplacementNothing");
  Live L;
  CK(L.Decide(kCallA, 0).swap.has_value());  // a built set exists, damaged below: a skipped gate would rewrite it
  L.f.Put8(kBlockVa + 0x20, uint8_t(L.f.Get8(kBlockVa + 0x20) ^ 0x01));
  L.Zero();
  struct Call {
    uint32_t lr;
    int fighter;
    uint32_t word;
  };
  const Call calls[] = {{kOther[0], 0, kDescA}, {kOther[13], 0, kDescB}, {kCallA, -1, kDescA},
                        {kCallA, 4, kDescA},    {kCallA, 0, kDescB},     {kCallB, 0, kDescA}};
  for (const Call& c : calls) {
    SetList(L.f, c.word);
    const tl::SwapDecision d = L.Decide(c.lr, c.fighter);
    CKF(!d.swap && d.why.empty() && !d.rewrote && d.intact_checks == 0,
        "lr %08x fighter %d word %08x: swap %08x, why '%s', %u checks", c.lr, c.fighter, c.word, Desc0(d), d.why.c_str(),
        d.intact_checks);
  }
  CKF(L.f.writes == 0 && L.f.watched_reads == 0 && L.builds.size() == 1, "%zu writes, %zu source reads, %zu builds",
      L.f.writes, L.f.watched_reads, L.builds.size());
}

static void TestRewriteBe32() {
  Group("RewriteStoresWordZeroOnce");
  Fake f;
  Lay(f, Layout());
  std::string why;
  const std::optional<tl::EfcLight> e = tl::FindEfcLight(f.g, &why);
  CKF(e.has_value(), "fixture: %s", why.c_str());
  if (!e) return;
  tl::LightSet s{};
  const bool built = tl::BuildLightSet(f.g, *e, cg::kAlphaRed, kSetVa, kSetPhys, &s, &why);
  CKF(built, "build: %s", why.c_str());
  const uint32_t d0 = kSetVa + 0x6000, d1 = kSetVa + 0x6040;
  const uint32_t built0 = f.Get32(d0), built1 = f.Get32(d1);
  f.Put32(d0, (built0 ^ 0x00040000u) | 0x00280000u);  // type bit 18 flipped (ours), bind count 0b00101 (the game's)
  std::vector<std::pair<uint32_t, uint32_t>> stores;
  f.g.write_be32 = [&f, &stores](uint32_t a, uint32_t v) {
    stores.push_back({a, v});
    f.Put32(a, v);
  };
  f.guarded = {{d0, d0 + 4}, {d1, d1 + 4}};  // byte writes to either +0
  CK(!tl::SetIntact(f.g, s, kSetVa));
  const bool ok = tl::RewriteLightSet(f.g, *e, cg::kAlphaRed, kSetVa, s, &why);
  CKF(ok && stores.size() == 1 && stores[0].first == d0 && stores[0].second == (built0 | 0x00280000u),
      "rewrite %d: %zu 32-bit stores (first at %08x value %08x; want one at %08x value %08x)", int(ok), stores.size(),
      stores.empty() ? 0u : stores[0].first, stores.empty() ? 0u : stores[0].second, d0, built0 | 0x00280000u);
  CKF(f.guarded_writes == 0, "%zu byte writes to a descriptor's +0..+3", f.guarded_writes);
  CK(tl::SetIntact(f.g, s, kSetVa) && f.Get32(d1) == built1);
}

static void TestSetStoreDeterministicPerRecipe() {
  Group("SetStoreDeterministicPerRecipe");

  auto make_cb = [](std::vector<uint32_t>* indices) {
    return [indices](uint32_t index, tl::LightSet* out) {
      if (indices) indices->push_back(index);
      out->desc[0] = SetDesc(index, 0);
      out->desc[1] = SetDesc(index, 1);
      out->data_hash = 0x100u + index;
      return true;
    };
  };

  // Peer A: speculative P0 (red=0) teleports first, rolls back, then P1 (blue=1) and lilac=2 teleport.
  // Peer B: never speculates P0; P1 (blue=1) teleports first, then lilac=2, then P0 (red=0).
  // Both peers MUST assign identical block indices and descriptors to every recipe.
  tl::SetStore peer_a(/*deterministic_per_recipe=*/true);
  tl::SetStore peer_b(/*deterministic_per_recipe=*/true);
  std::vector<uint32_t> built_a, built_b;
  uint32_t idx_a = 99, idx_b = 99;

  const auto a_red = peer_a.Get({0, kDescA, kDescB}, make_cb(&built_a), &idx_a);
  CK(a_red.has_value() && idx_a == 0 && a_red->desc[0] == SetDesc(0, 0));

  const auto a_blue = peer_a.Get({1, kDescA, kDescB}, make_cb(&built_a), &idx_a);
  const auto b_blue = peer_b.Get({1, kDescA, kDescB}, make_cb(&built_b), &idx_b);
  CKF(a_blue.has_value() && b_blue.has_value() && idx_a == 1 && idx_b == 1 && a_blue->desc[0] == b_blue->desc[0] &&
          a_blue->desc[1] == b_blue->desc[1],
      "blue mismatch: A idx=%u desc0=%08x, B idx=%u desc0=%08x", idx_a, a_blue ? a_blue->desc[0] : 0u, idx_b,
      b_blue ? b_blue->desc[0] : 0u);

  const auto a_lilac = peer_a.Get({2, kDescA, kDescB}, make_cb(&built_a), &idx_a);
  const auto b_lilac = peer_b.Get({2, kDescA, kDescB}, make_cb(&built_b), &idx_b);
  CKF(a_lilac.has_value() && b_lilac.has_value() && idx_a == 2 && idx_b == 2 && a_lilac->desc[0] == b_lilac->desc[0],
      "lilac mismatch: A idx=%u, B idx=%u", idx_a, idx_b);

  const auto b_red = peer_b.Get({0, kDescA, kDescB}, make_cb(&built_b), &idx_b);
  CKF(b_red.has_value() && idx_b == 0 && b_red->desc[0] == a_red->desc[0] && b_red->desc[1] == a_red->desc[1],
      "red mismatch: B idx=%u desc0=%08x", idx_b, b_red ? b_red->desc[0] : 0u);

  // Second efc0 source pair maps deterministically to places kAlphaRecipeStride + recipe regardless of recipe order.
  const uint32_t kDescA2 = kDescA + 0x100, kDescB2 = kDescB + 0x100;
  uint32_t idx_s2 = 99;
  const auto s2_lilac = peer_a.Get({2, kDescA2, kDescB2}, make_cb(nullptr), &idx_s2);
  CKF(s2_lilac.has_value() && idx_s2 == tl::kAlphaRecipeStride + 2, "source2 lilac idx=%u (want %u)", idx_s2,
      tl::kAlphaRecipeStride + 2);
  const auto s2_red = peer_a.Get({0, kDescA2, kDescB2}, make_cb(nullptr), &idx_s2);
  CKF(s2_red.has_value() && idx_s2 == tl::kAlphaRecipeStride + 0, "source2 red idx=%u (want %u)", idx_s2,
      tl::kAlphaRecipeStride + 0);
  const auto s2_blue = peer_a.Get({1, kDescA2, kDescB2}, make_cb(nullptr), &idx_s2);
  CKF(s2_blue.has_value() && idx_s2 == tl::kAlphaRecipeStride + 1, "source2 blue idx=%u (want %u)", idx_s2,
      tl::kAlphaRecipeStride + 1);

  // Failed build on one recipe caches failure and never blocks other recipes.
  tl::SetStore fail_store(/*deterministic_per_recipe=*/true);
  int fail_calls = 0;
  const auto fail_cb = [&fail_calls](uint32_t, tl::LightSet*) {
    ++fail_calls;
    return false;
  };
  CK(!fail_store.Get({1, kDescA, kDescB}, fail_cb).has_value());
  CK(!fail_store.Get({1, kDescA, kDescB}, fail_cb).has_value());
  CKF(fail_calls == 1, "failed recipe retried: %d calls", fail_calls);
  uint32_t ok_idx = 99;
  const auto ok_lilac = fail_store.Get({2, kDescA, kDescB}, make_cb(nullptr), &ok_idx);
  CK(ok_lilac.has_value() && ok_idx == 2 && !fail_store.Full());

  // Filling all kMaxLightSets slots succeeds; next distinct key sets Full() and returns nullopt.
  tl::SetStore cap_store(/*deterministic_per_recipe=*/true);
  for (uint32_t i = 0; i < tl::kMaxLightSets; ++i) {
    const uint32_t group = i / tl::kAlphaRecipeStride;
    const uint32_t recipe = i % tl::kAlphaRecipeStride;
    uint32_t got = 99;
    const auto r = cap_store.Get({recipe, kDescA + 0x100 * group, kDescB + 0x100 * group}, make_cb(nullptr), &got);
    CKF(r.has_value() && got == i && !cap_store.Full(), "slot %u: has=%d got=%u full=%d", i, int(r.has_value()), got,
        int(cap_store.Full()));
  }
  const uint32_t overflow_group = tl::kMaxLightSets / tl::kAlphaRecipeStride;
  const auto overflow = cap_store.Get({0, kDescA + 0x100 * overflow_group, kDescB + 0x100 * overflow_group}, make_cb(nullptr));
  CK(!overflow.has_value() && cap_store.Full());
}

// ---------------------------------------------------------------------------------------------------------------

// A group that throws loses its remaining checks, never the other groups'.
static void RunGroup(void (*fn)(), const char* name) {
  try {
    fn();
  } catch (const std::exception& e) {
    ++g_checks;
    ++g_failures;
    std::printf("FAIL %s threw: %s\n", name, e.what());
  }
}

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
  RunGroup(TestScopeFreshThread, "FighterScopeFreshThread");  // first: no scope has run on any thread yet
  RunGroup(TestFindAccepts, "FindEfcLightAccepts");
  RunGroup(TestFindRefuses, "FindEfcLightRefusesShape");
  RunGroup(TestBuildLayout, "BuildLightSetLayout");
  RunGroup(TestSetIntact, "SetIntactDetectsZeroedBlock");
  RunGroup(TestResolveFollowsModel, "ResolveFollowsModelChange");
  RunGroup(TestNoSwapCharacter, "NoSwapWhenRowCharacterNot16");
  RunGroup(TestNoSwapNoLoadRow, "NoSwapWhenNoLoadRow");
  RunGroup(TestNoSwapEmptyRows, "NoSwapWithEmptyRows");
  RunGroup(TestTagPartner, "TagPartnerSlotFromPlayerRecord");
  RunGroup(TestSharedRecipe, "SharedRecipeOneSet");
  RunGroup(TestTwoRecipes, "TwoRecipesTwoSets");
  RunGroup(TestNewSource, "NewSourceNewSet");
  RunGroup(TestNinthKey, "NinthKeyNoSwap");
  RunGroup(TestBuildOnce, "BuildOnce");
  RunGroup(TestFailedNotRetried, "FailedNotRetried");
  RunGroup(TestStoreConcurrent, "StoreConcurrentGet");
  RunGroup(TestOtherCallers, "OtherCallersUntouched");
  RunGroup(TestNoFighter, "NoFighterNoSwap");
  RunGroup(TestForeignDescriptor, "ForeignDescriptorUntouched");
  RunGroup(TestScopeNests, "FighterScopeNests");
  RunGroup(TestScopeThrow, "FighterScopeRestoresOnThrow");
  RunGroup(TestRecipeIndexSlots, "RecipeIndexFromSlots");
  RunGroup(TestRowNameRows, "RowNameRows");
  RunGroup(TestRewriteRefusals, "RewriteRefusals");
  RunGroup(TestSwapCarriesStoreSet, "SwapCarriesStoreSet");
  RunGroup(TestRecipeForIndex, "RecipeForIndexFromSlots");
  RunGroup(TestDecideIntact, "DecideSwapIntactSwaps");
  RunGroup(TestDecideRewrites, "DecideSwapRewritesDamaged");
  RunGroup(TestDecideLatch, "DecideSwapSourceChangedLatched");
  RunGroup(TestDecideStillDamaged, "DecideSwapStillNotIntact");
  RunGroup(TestDecideRecipeReadOnce, "DecideSwapRecipeReadOnce");
  RunGroup(TestDecideRecipeNotPlace, "DecideSwapRewriteRecipeNotPlace");
  RunGroup(TestDecideNoReplacement, "DecideSwapNoReplacementNothing");
  RunGroup(TestRewriteBe32, "RewriteStoresWordZeroOnce");
  RunGroup(TestSetStoreDeterministicPerRecipe, "SetStoreDeterministicPerRecipe");
  PrintSites();
  std::printf("teleport_light: %d checks run\n", g_checks);
  if (g_failures) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  return 0;
}
