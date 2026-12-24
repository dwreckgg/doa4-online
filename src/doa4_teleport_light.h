// Alpha-152's teleport light in her colour costume's colour (plan notes/plans/2026-11-24-doa4-alpha-teleport-colour-plan.md,
// Part C): the pure logic the two hooks call (Task 5: sub_82378CB8's keeps the fighter, sub_82737418's swaps the light).
//
// The light is two DXT1 textures of the shared effect file efc0.tpr, which every fighter's teleport effect draws from
// one pair of descriptors. A colour fighter's effect is given the descriptor of a copy instead: a "light set" in a guest
// block of our own (plan D2), holding both textures' data recoloured with her recipe and a descriptor copy for each that
// points at that data. Sets are keyed by (recipe, source) and never change once built (D1); two fighters with one key
// share a set. The swap itself (D4): sub_82737418, called from sub_82736258 at call A (return address kCallA, the entry's
// texture 0) or call B (kCallB, texture 1), copies the descriptor pointer it finds at *(*(r5 + 88)) into the effect
// object; the hook replaces that one stack word with the set's descriptor for the call and puts it back after. The 14
// other callers of sub_82737418 pass through untouched.
//
// What the game writes into a descriptor it binds (recon notes/research/2026-11-24-tpc-recon.md, Q1): +0's bind count
// (bits 19-23, kGameWrittenMask0) at every bind and unbind, and the fence word +4 at every unbind. After an unbind it
// frees the descriptor's pages and the descriptor itself when (+0 & 0x00F800FF) == 0, so a copy keeps the source's
// non-zero low byte, and a source whose low byte is 0 (or whose type is not 3) is refused. The fetch constant's +20
// base field holds the data's GUEST address (the vE0000000 view, 0xE.......) with its low 12 bits; the game turns it
// into the physical page when it binds.
//
// Header only, no SDK: the host test (tests/host/teleport_light_host_test.cpp) runs it on a fake GuestBytes.

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "doa4_alpha_colours.h"
#include "doa4_colour_costumes.h"
#include "doa4_colourgen.h"
#include "doa4_costumes.h"
#include "doa4_guest.h"

namespace doa4::teleport_light {

// efc0's file: *(*(*kEfcRoot)) (generated/default/dead_or_alive_4_recomp.42.cpp:3485, 3508, 3578).
inline constexpr uint32_t kEfcRoot = 0x831A7724;
// sub_82737418's return addresses at sub_82736258's two calls (42.cpp:3706, 3848) and its list pointer *(r5 + 88)
// (42.cpp:6311-6312).
inline constexpr uint32_t kCallA = 0x827363F8, kCallB = 0x827364D8;
inline constexpr uint32_t kListPtr = 88;
// The other 14 calls of sub_82737418 (plan D4): never swapped.
inline constexpr uint32_t kOtherCalls[14] = {0x82740E2C, 0x82740F00, 0x827410B8, 0x8274117C, 0x82741394,
                                             0x82741458, 0x82743244, 0x82743308, 0x827434C4, 0x82743580,
                                             0x8274373C, 0x827437F8, 0x827439A8, 0x82743A6C};
// The block (plan D1-D3, ruling TC5): kMaxLightSets sets of kSetStride bytes; in a set, the 128x128 texture's data at
// +0x0000 (8 KiB), the 128x256's at +0x2000 (16 KiB), descriptor k (tex[k]'s copy) at kDescPage + kDescStride * k.
inline constexpr uint32_t kMaxLightSets = 15;
inline constexpr uint32_t kAlphaRecipeStride = 5;  // alpha_red=0, alpha_blue=1, alpha_lilac=2, alpha_light_blue=3, alpha_fallen_angel=4
inline constexpr uint32_t kSetStride = 0x7000;
inline constexpr uint32_t kDataOffset[2] = {0x0000, 0x2000};
inline constexpr uint32_t kDataBytes[2] = {0x2000, 0x4000};
inline constexpr uint32_t kSetDataBytes = 0x6000;  // both data ranges, one after the other
inline constexpr uint32_t kDescPage = 0x6000;
inline constexpr uint32_t kDescStride = 0x40;
// The descriptor (recon Q1): 40 bytes; +0 Common (type bits 16-18, bind count bits 19-23, low byte), +4 the fence,
// +8/+12, +16..+39 the fetch constant: +16 bit 31 tiled; +20 base page | endian (bits 6-7) | format (bits 0-5);
// +24 width - 1 (bits 0-12) | height - 1 (bits 13-25); +36 mip address (bits 12-31).
inline constexpr uint32_t kDescCopyBytes = 40;
inline constexpr uint32_t kFetchDword0Offset = 16;
inline constexpr uint32_t kFetchBaseOffset = 20, kFetchSizeOffset = 24, kFetchMipOffset = 36;
inline constexpr uint32_t kGameWrittenMask0 = 0x00F80000;  // +0's bind count: the game's
inline constexpr uint32_t kFenceOffset = 4;                // the game's, whole
inline constexpr uint32_t kTextureType = 3, kFormatDxt1 = 0x12, kEndian8in16 = 1;

struct LightTexture {
  uint32_t desc, data, bytes;  // the descriptor's guest address, its data's (vE guest), the data's size
  uint16_t width, height;
};
// tex[0]: the descriptor call A passes (the entry's +20), tex[1]: call B's (+36).
struct EfcLight {
  LightTexture tex[2];
};

// A descriptor's fields, as the probe's DUMP lines print them.
struct DescFields {
  uint32_t type = 0, low = 0, bind = 0;
  bool tiled = false;
  uint32_t format = 0, endian = 0, base = 0, width = 0, height = 0, mip = 0;
};
inline DescFields DecodeDescriptor(const GuestBytes& g, uint32_t desc) {
  DescFields d;
  const uint32_t common = g.ReadBe32(desc);
  d.type = (common >> 16) & 7;
  d.bind = (common & kGameWrittenMask0) >> 19;
  d.low = common & 0xFF;
  d.tiled = (g.ReadBe32(desc + kFetchDword0Offset) >> 31) != 0;
  const uint32_t base = g.ReadBe32(desc + kFetchBaseOffset);
  d.format = base & 0x3F;
  d.endian = (base >> 6) & 3;
  d.base = base & ~0xFFFu;
  const uint32_t size = g.ReadBe32(desc + kFetchSizeOffset);
  d.width = (size & 0x1FFF) + 1;
  d.height = ((size >> 13) & 0x1FFF) + 1;
  d.mip = g.ReadBe32(desc + kFetchMipOffset) & ~0xFFFu;
  return d;
}

namespace detail {
inline void SetWhy(std::string* why, const std::string& text) {
  if (why) *why = text;
}
inline std::string Hex(uint32_t v) {
  static const char* const kDigits = "0123456789abcdef";
  std::string s = "0x";
  for (int i = 28; i >= 0; i -= 4) s += kDigits[(v >> i) & 15];
  return s;
}
// One texture's shape (`name` "A" or "B"): empty when it is a one-level tiled 8in16 DXT1 texture of type 3 with a non-zero
// low byte and a data address, else why not.
inline std::string ShapeFault(const DescFields& d, const char* name) {
  const std::string t = std::string("texture ") + name + ": ";
  if (d.type != kTextureType) return t + "type " + std::to_string(d.type) + ", not 3";
  if (d.low == 0) return t + "common low byte 0";
  if (!d.tiled) return t + "not tiled";
  if (d.format != kFormatDxt1) return t + "not DXT1 (format " + Hex(d.format) + ")";
  if (d.endian != kEndian8in16) return t + "not 8in16 (endian " + std::to_string(d.endian) + ")";
  if (d.mip != 0) return t + "has a mip address (" + Hex(d.mip) + ")";
  if (d.base == 0) return t + "data address 0";
  return std::string();
}
inline uint32_t Be(const std::array<uint8_t, kDescCopyBytes>& d, uint32_t at) {
  return (uint32_t(d[at]) << 24) | (uint32_t(d[at + 1]) << 16) | (uint32_t(d[at + 2]) << 8) | uint32_t(d[at + 3]);
}
inline void SetBe(std::array<uint8_t, kDescCopyBytes>& d, uint32_t at, uint32_t v) {
  for (uint32_t i = 0; i < 4; ++i) d[at + i] = uint8_t(v >> (24 - 8 * i));
}
inline constexpr uint64_t kFnvBasis = 0xCBF29CE484222325ull;
inline uint64_t Fnv1a64Step(uint64_t h, uint8_t v) { return (h ^ v) * 0x100000001B3ull; }
inline uint64_t Fnv1a64(const GuestBytes& g, uint32_t at, uint32_t n) {
  uint64_t h = kFnvBasis;
  for (uint32_t i = 0; i < n; ++i) h = Fnv1a64Step(h, g.Read(at + i));
  return h;
}
// A byte written only when it differs (the rewrite: a word the game may read meanwhile is never rewritten needlessly).
inline void WriteIfDiffers(const GuestBytes& g, uint32_t at, uint8_t v) {
  if (g.Read(at) != v) g.Write(at, v);
}
// The data slot of a texture: 0 for the 128x128, 1 for the 128x256, -1 for anything else.
inline int SlotOf(const LightTexture& t) {
  if (t.width == 128 && t.height == 128 && t.bytes == kDataBytes[0]) return 0;
  if (t.width == 128 && t.height == 256 && t.bytes == kDataBytes[1]) return 1;
  return -1;
}
// The two textures' data copied out of the source and recoloured (data[slot]), and each texture's slot.
struct Copies {
  std::vector<uint8_t> data[2];
  int slot[2] = {-1, -1};
};
inline bool MakeCopies(const GuestBytes& g, const EfcLight& efc, const colourgen::AlphaRecipe& r, Copies* c,
                       std::string* why) {
  for (int k = 0; k < 2; ++k) c->slot[k] = SlotOf(efc.tex[k]);
  if (c->slot[0] < 0 || c->slot[1] < 0 || c->slot[0] == c->slot[1]) {
    SetWhy(why, "light set: texture sizes are not one 128x128 and one 128x256");
    return false;
  }
  for (int k = 0; k < 2; ++k) {
    const LightTexture& t = efc.tex[k];
    std::vector<uint8_t> b(t.bytes);
    for (uint32_t i = 0; i < t.bytes; ++i) b[i] = g.Read(t.data + i);
    if (!colourgen::RecolourLightDxt1(std::span<uint8_t>(b.data(), b.size()), r)) {
      SetWhy(why, "light set: the recolour refused the recipe");
      return false;
    }
    c->data[c->slot[k]] = std::move(b);
  }
  return true;
}
// tex's descriptor copy: its 40 bytes with +0's bind count bits cleared and +20's page bits set to data_va (a guest
// address), every other bit as the source's.
inline std::array<uint8_t, kDescCopyBytes> DescCopy(const GuestBytes& g, uint32_t src, uint32_t data_va) {
  std::array<uint8_t, kDescCopyBytes> d{};
  for (uint32_t i = 0; i < kDescCopyBytes; ++i) d[i] = g.Read(src + i);
  SetBe(d, 0, Be(d, 0) & ~kGameWrittenMask0);
  SetBe(d, kFetchBaseOffset, (data_va & ~0xFFFu) | (Be(d, kFetchBaseOffset) & 0xFFFu));
  return d;
}
}  // namespace detail

// efc0's two light textures, read along the game's own chain: file = *(*(*kEfcRoot)); table = file + *(file + 20);
// entry = file + 16 * *(table + 24); tex[k]'s descriptor = file + *(entry + 20 for k 0, + 36 for k 1) + 12
// (42.cpp:3588-3650); its data = the +20 base field's page (a guest address). nullopt + *why (why may be null) unless the
// chain has no null word and both textures are of type 3 with a non-zero low byte, tiled, 8in16, DXT1, with no mip
// address and a data address, one 128x128 and the other 128x256 (in either order). Writes nothing.
inline std::optional<EfcLight> FindEfcLight(const GuestBytes& g, std::string* why) {
  const uint32_t w0 = g.ReadBe32(kEfcRoot);
  const uint32_t w1 = w0 ? g.ReadBe32(w0) : 0;
  const uint32_t file = w1 ? g.ReadBe32(w1) : 0;
  if (w0 == 0 || w1 == 0 || file == 0) {
    detail::SetWhy(why, "efc0 chain: a null pointer (" + detail::Hex(w0) + " " + detail::Hex(w1) + " " +
                            detail::Hex(file) + ")");
    return std::nullopt;
  }
  const uint32_t table = file + g.ReadBe32(file + 20);
  const uint32_t entry = file + 16 * g.ReadBe32(table + 24);
  EfcLight e{};
  static const char* const kNames[2] = {"A", "B"};
  for (int k = 0; k < 2; ++k) {
    const uint32_t desc = file + g.ReadBe32(entry + (k == 0 ? 20 : 36)) + 12;
    const DescFields d = DecodeDescriptor(g, desc);
    const std::string fault = detail::ShapeFault(d, kNames[k]);
    if (!fault.empty()) {
      detail::SetWhy(why, "efc0 " + fault + " (descriptor " + detail::Hex(desc) + ")");
      return std::nullopt;
    }
    e.tex[k] = {desc, d.base, d.width * d.height / 2, uint16_t(d.width), uint16_t(d.height)};
  }
  if (detail::SlotOf(e.tex[0]) < 0 || detail::SlotOf(e.tex[1]) < 0 ||
      detail::SlotOf(e.tex[0]) == detail::SlotOf(e.tex[1])) {
    detail::SetWhy(why, "efc0 sizes: " + std::to_string(e.tex[0].width) + "x" + std::to_string(e.tex[0].height) +
                            " and " + std::to_string(e.tex[1].width) + "x" + std::to_string(e.tex[1].height) +
                            ", not one 128x128 and one 128x256");
    return std::nullopt;
  }
  return e;
}

// One light set as built: its two descriptors' guest addresses (desc[k] is tex[k]'s copy), the FNV-1a 64 of its
// kSetDataBytes data bytes, and each descriptor's 40 bytes as written.
struct LightSet {
  uint32_t desc[2];
  uint64_t data_hash;
  std::array<std::array<uint8_t, kDescCopyBytes>, 2> built_desc;
};

// Builds the set at set_va (4 KiB aligned): each texture's data copied out of efc0 and recoloured with r (the
// 128x128's at +0x0000, the 128x256's at +0x2000, whichever of tex[0] / tex[1] it is), then descriptor k = tex[k]'s 40
// bytes with +0's bind count bits cleared and the +20 base field's page set to its data's guest address (low 12 bits and
// every other bit as the source's). set_phys is the block's physical address, for the caller's log line only (the base
// field holds the guest address). Writes only inside the set, never a source byte; on false (+ *why: the address, the
// sizes or the recolour) nothing is written.
inline bool BuildLightSet(const GuestBytes& g, const EfcLight& efc, const colourgen::AlphaRecipe& r, uint32_t set_va,
                          uint32_t set_phys, LightSet* out, std::string* why) {
  (void)set_phys;
  if ((set_va & 0xFFFu) != 0) {
    detail::SetWhy(why, "light set: the set address " + detail::Hex(set_va) + " is not 4 KiB aligned");
    return false;
  }
  detail::Copies c;
  if (!detail::MakeCopies(g, efc, r, &c, why)) return false;
  LightSet s{};
  for (int slot = 0; slot < 2; ++slot)
    for (uint32_t i = 0; i < c.data[slot].size(); ++i) g.Write(set_va + kDataOffset[slot] + i, c.data[slot][i]);
  for (int k = 0; k < 2; ++k) {
    const uint32_t at = set_va + kDescPage + kDescStride * uint32_t(k);
    s.built_desc[k] = detail::DescCopy(g, efc.tex[k].desc, set_va + kDataOffset[c.slot[k]]);
    for (uint32_t i = 0; i < kDescCopyBytes; ++i) g.Write(at + i, s.built_desc[k][i]);
    s.desc[k] = at;
  }
  s.data_hash = detail::Fnv1a64(g, set_va, kSetDataBytes);
  *out = s;
  return true;
}

// D9's check (ruling TC7): the set's data bytes hash to s.data_hash, and per descriptor +0 equals the built word outside
// kGameWrittenMask0 (its low byte non-zero) and +8..+39 equal the built bytes. +4 and +0's bind count bits are the
// game's and are never compared.
inline bool SetIntact(const GuestBytes& g, const LightSet& s, uint32_t set_va) {
  if (detail::Fnv1a64(g, set_va, kSetDataBytes) != s.data_hash) return false;
  for (int k = 0; k < 2; ++k) {
    const uint32_t at = set_va + kDescPage + kDescStride * uint32_t(k);
    const uint32_t w0 = g.ReadBe32(at);
    if ((w0 & ~kGameWrittenMask0) != (detail::Be(s.built_desc[k], 0) & ~kGameWrittenMask0)) return false;
    if ((w0 & 0xFFu) == 0) return false;
    for (uint32_t i = 8; i < kDescCopyBytes; ++i)
      if (g.Read(at + i) != s.built_desc[k][i]) return false;
  }
  return true;
}

// The rewrite after a failed SetIntact (ruling TC36): the data copied and recoloured from the source again (as
// BuildLightSet does), and per descriptor +8..+39 and +0's bits outside kGameWrittenMask0 from s.built_desc; the bind
// count bits as they are now and +4 are never written (a device stage slot may still hold the descriptor). Only bytes
// that differ are written; never a source byte. False (+ *why) and nothing written when BuildLightSet would refuse, and
// when the copies made now do not hash to s.data_hash ("source changed": efc0's data is no longer what the set was built
// from, and rewriting it would put bytes in the set that were never built; plan D9's invariant, ruling TC40); then
// *source_changed (when given) is true, and false after every other outcome. A descriptor's +0 is read once and, when
// g.write_be32 is set, written with one 32-bit store (only when it differs; ruling TC45), else byte by byte.
inline bool RewriteLightSet(const GuestBytes& g, const EfcLight& efc, const colourgen::AlphaRecipe& r, uint32_t set_va,
                            const LightSet& s, std::string* why, bool* source_changed = nullptr) {
  if (source_changed) *source_changed = false;
  if ((set_va & 0xFFFu) != 0) {
    detail::SetWhy(why, "light set: the set address " + detail::Hex(set_va) + " is not 4 KiB aligned");
    return false;
  }
  detail::Copies c;
  if (!detail::MakeCopies(g, efc, r, &c, why)) return false;
  uint64_t h = detail::kFnvBasis;
  for (int slot = 0; slot < 2; ++slot)
    for (uint8_t v : c.data[slot]) h = detail::Fnv1a64Step(h, v);
  if (h != s.data_hash) {
    detail::SetWhy(why, "light set: source changed since the build (the data no longer hashes to the built set's)");
    if (source_changed) *source_changed = true;
    return false;
  }
  for (int slot = 0; slot < 2; ++slot)
    for (uint32_t i = 0; i < c.data[slot].size(); ++i)
      detail::WriteIfDiffers(g, set_va + kDataOffset[slot] + i, c.data[slot][i]);
  for (int k = 0; k < 2; ++k) {
    const uint32_t at = set_va + kDescPage + kDescStride * uint32_t(k);
    const uint32_t now = g.ReadBe32(at);
    const uint32_t want = (now & kGameWrittenMask0) | (detail::Be(s.built_desc[k], 0) & ~kGameWrittenMask0);
    if (g.write_be32) {  // ruling TC45: one 32-bit store, so the game's bind count update never meets a half-written word
      if (want != now) g.write_be32(at, want);
    } else {
      for (uint32_t i = 0; i < 4; ++i) detail::WriteIfDiffers(g, at + i, uint8_t(want >> (24 - 8 * i)));
    }
    for (uint32_t i = 8; i < kDescCopyBytes; ++i) detail::WriteIfDiffers(g, at + i, s.built_desc[k][i]);
  }
  return true;
}

// A set's key (plan D1): the recipe's index and the source, efc0's two descriptor addresses.
struct SetKey {
  uint32_t recipe, desc0, desc1;
  bool operator==(const SetKey&) const = default;
};

// The places of the block. By default, places are given out in order of first need; with `deterministic_per_recipe`
// enabled (used in production for rollback determinism), each `(desc0, desc1)` source group reserves a fixed stride of
// `kAlphaRecipeStride` places (`group * kAlphaRecipeStride + recipe`) so speculative rollbacks in mixed-colour
// Alpha-152 mirrors never assign different block indices / descriptor VAs across peers.
//
// Get returns the key's set, building it with `build` (its place's index) the first time the key is asked for; a build
// that fails (or throws) marks its place failed, and that key gets nullopt from then on, never a second build. A key
// that finds no free place gets nullopt and sets Full(). A built set is never built again (D9's rewrite writes the same
// bytes, outside the store). One mutex: a second caller of a key being built waits and gets the same set. `build` runs
// under it and must not call Get. When a set is returned and index_out is given, *index_out is its place's index (the
// set's address is the block's + kSetStride * index).
class SetStore {
 public:
  using Build = std::function<bool(uint32_t set_index, LightSet* out)>;
  explicit SetStore(bool deterministic_per_recipe = false) : deterministic_per_recipe_(deterministic_per_recipe) {}
  std::optional<LightSet> Get(const SetKey& key, const Build& build, uint32_t* index_out = nullptr) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (uint32_t i = 0; i < kMaxLightSets; ++i) {
      const Place& p = places_[i];
      if (!p.occupied || !(p.key == key)) continue;
      if (!p.built) return std::nullopt;
      if (index_out) *index_out = i;
      return p.set;
    }
    uint32_t index = kMaxLightSets;
    if (!deterministic_per_recipe_) {
      if (next_seq_ >= kMaxLightSets) {
        full_ = true;
        return std::nullopt;
      }
      index = next_seq_++;
    } else {
      uint32_t group_idx = uint32_t(source_groups_.size());
      for (uint32_t g = 0; g < source_groups_.size(); ++g) {
        if (source_groups_[g].first == key.desc0 && source_groups_[g].second == key.desc1) {
          group_idx = g;
          break;
        }
      }
      const uint32_t preferred =
          (key.recipe < kAlphaRecipeStride && group_idx < (kMaxLightSets / kAlphaRecipeStride + 1))
              ? group_idx * kAlphaRecipeStride + key.recipe
              : kMaxLightSets;
      if (preferred < kMaxLightSets && !places_[preferred].occupied) {
        index = preferred;
      } else {
        for (uint32_t j = kMaxLightSets; j > 0; --j) {
          if (!places_[j - 1].occupied) {
            index = j - 1;
            break;
          }
        }
        if (index >= kMaxLightSets) {
          full_ = true;
          return std::nullopt;
        }
      }
      if (group_idx == source_groups_.size()) {
        source_groups_.emplace_back(key.desc0, key.desc1);
      }
    }
    places_[index] = Place{key, /*occupied=*/true, /*built=*/false, {}};
    LightSet s{};
    const bool ok = build(index, &s);
    places_[index].built = ok;
    if (!ok) return std::nullopt;
    places_[index].set = s;
    if (index_out) *index_out = index;
    return s;
  }
  // A key found no free place (once set, it stays set).
  bool Full() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return full_;
  }

 private:
  struct Place {
    SetKey key{};
    bool occupied = false;
    bool built = false;
    LightSet set{};
  };
  mutable std::mutex mutex_;
  bool deterministic_per_recipe_ = false;
  std::array<Place, kMaxLightSets> places_{};
  uint32_t next_seq_ = 0;
  std::vector<std::pair<uint32_t, uint32_t>> source_groups_;
  bool full_ = false;
};

namespace detail {
inline thread_local int t_fighter = -1;  // the fighter of the innermost FighterScope on this thread, -1 = none
}  // namespace detail

// D5: sub_82378CB8's hook holds one around the game's function with its r3; the swap hook reads Current(). The
// destructor puts the previous value back, also when an exception leaves the scope. Current() is -1 on a thread with no
// scope; a scope holds the value it was given (Replacement treats anything outside 0-3 as no fighter).
class FighterScope {
 public:
  explicit FighterScope(int fighter) : previous_(detail::t_fighter) { detail::t_fighter = fighter; }
  ~FighterScope() { detail::t_fighter = previous_; }
  FighterScope(const FighterScope&) = delete;
  FighterScope& operator=(const FighterScope&) = delete;
  static int Current() { return detail::t_fighter; }

 private:
  int previous_;
};

// D6: the recipe index of `fighter`'s light: her load slot (alpha_colours::SlotForPlayer: the player record for fighters
// 0 and 1, which in Tag holds the active partner's slot, ruling TC35) -> the model that slot has loaded, when it is a
// model (< 256) and the load row's character is 16 -> the slot whose light the model uses, in `rows` (LightName) -> a
// name with an Alpha recipe (colourgen::AlphaRecipeFor) -> its position among colour_costumes::Slots() rows with
// character 16 (red 0, blue 1, lilac 2, light blue 3, fallen angel 4: below kAlphaRecipeStride). A costume that borrows a
// colour's light has that colour's index; one with a row for the outline and no light of ours keeps the game's light.
inline std::optional<uint32_t> RecipeIndexFor(const GuestBytes& g, uint32_t fighter, const alpha_colours::Rows& rows) {
  const uint32_t slot = alpha_colours::SlotForPlayer(g, fighter);
  const uint32_t model = alpha_colours::ModelForPlayer(g, fighter);
  if (model >= 256) return std::nullopt;
  if (g.Read(costumes::kLoadSlots + costumes::kLoadSlotBytes * slot + alpha_colours::kRowCharacter) !=
      alpha_colours::kAlphaCharacter)
    return std::nullopt;
  const std::string name = alpha_colours::LightName(rows, model);
  if (name.empty() || !colourgen::AlphaRecipeFor(name)) return std::nullopt;
  uint32_t index = 0;
  for (const colour_costumes::SlotDef& d : colour_costumes::Slots()) {
    if (d.character != alpha_colours::kAlphaCharacter) continue;
    if (name == d.name) return index;
    ++index;
  }
  return std::nullopt;
}

// The inverse of RecipeIndexFor's index: the recipe of the index-th colour_costumes::Slots() row with character 16
// (colourgen::AlphaRecipeFor of its name), nullopt for a row without a recipe of its own and past the last one.
inline std::optional<colourgen::AlphaRecipe> RecipeForIndex(uint32_t index) {
  uint32_t i = 0;
  for (const colour_costumes::SlotDef& d : colour_costumes::Slots()) {
    if (d.character != alpha_colours::kAlphaCharacter) continue;
    if (i == index) return colourgen::AlphaRecipeFor(d.name);
    ++i;
  }
  return std::nullopt;
}

// A swap (ruling TC41): the descriptor to put in place of the stack word, and the store's place and copy of its set (the
// hook's D9 check runs on that set at kSetStride * set_index into the block), and the recipe index the set's key was made
// with (RecipeIndexFor's, read once: DecideSwap's rewrite and latch key use it, ruling TC52).
struct Swap {
  uint32_t desc, set_index;
  LightSet set;
  uint32_t recipe_index = 0;
};

// The swap decision at one call of sub_82737418 (return address lr, its r5), or nullopt to leave the word
// *(*(r5 + kListPtr)) as it is. nullopt unless lr is kCallA or kCallB, fighter is 0-3, that word is efc0's own descriptor
// for the call (tex[0] for A, tex[1] for B), RecipeIndexFor gives an index, and the store gives the set of (that index,
// efc0's two descriptors), built with `build` on first need; then the set's desc[0] (A) or desc[1] (B), its place and the
// set. Writes nothing.
inline std::optional<Swap> Replacement(
    const GuestBytes& g, uint32_t lr, uint32_t r5, int fighter, const EfcLight& efc, const alpha_colours::Rows& rows,
    SetStore& store, const std::function<bool(const EfcLight&, uint32_t recipe, uint32_t set_index, LightSet*)>& build) {
  if (lr != kCallA && lr != kCallB) return std::nullopt;
  const int k = lr == kCallA ? 0 : 1;
  if (fighter < 0 || fighter > 3) return std::nullopt;
  const uint32_t list = g.ReadBe32(r5 + kListPtr);
  if (g.ReadBe32(list) != efc.tex[k].desc) return std::nullopt;
  const std::optional<uint32_t> recipe = RecipeIndexFor(g, uint32_t(fighter), rows);
  if (!recipe) return std::nullopt;
  uint32_t index = kMaxLightSets;  // no place has it: a Get that returns a set without its index cannot pass as place 0
  const std::optional<LightSet> set =
      store.Get(SetKey{*recipe, efc.tex[0].desc, efc.tex[1].desc},
                [&](uint32_t i, LightSet* out) { return build(efc, *recipe, i, out); }, &index);
  if (!set) return std::nullopt;
  return Swap{set->desc[k], index, *set, *recipe};
}

// The block (plan D2, ruling TC19): reserved once at start-up before any guest code (dead_or_alive_4_app.h, beside the
// move guard's block), in every process; kMaxLightSets * kSetStride bytes. Until InstallBlock runs (or when the
// reservation failed: "Part C off") BlockInstalled() is false and the swap hook passes every call through.
inline constexpr uint32_t kBlockBytes = kMaxLightSets * kSetStride;
namespace detail {
inline std::atomic<uint32_t> g_block_va{0}, g_block_phys{0};
}  // namespace detail
inline void InstallBlock(uint32_t va, uint32_t phys) {
  detail::g_block_phys.store(phys, std::memory_order_relaxed);
  detail::g_block_va.store(va, std::memory_order_release);
}
inline bool BlockInstalled() { return detail::g_block_va.load(std::memory_order_acquire) != 0; }
inline uint32_t BlockVa() { return detail::g_block_va.load(std::memory_order_acquire); }
inline uint32_t BlockPhys() { return detail::g_block_phys.load(std::memory_order_relaxed); }

// The keys whose rewrite RewriteLightSet refused as "source changed" (ruling TC44): DecideSwap makes no rewrite attempt
// and writes no new log line for a latched key. One mutex; Add is true only for the call that latched the key.
class RefusalLatch {
 public:
  bool Has(const SetKey& key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const SetKey& k : keys_)
      if (k == key) return true;
    return false;
  }
  bool Add(const SetKey& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const SetKey& k : keys_)
      if (k == key) return false;
    keys_.push_back(key);
    return true;
  }

 private:
  mutable std::mutex mutex_;
  std::vector<SetKey> keys_;
};

// What the swap hook does at one call of sub_82737418 (DecideSwap).
struct SwapDecision {
  std::optional<Swap> swap;    // set: the word *(*(r5 + kListPtr)) becomes swap->desc for the call, and is put back after
  bool rewrote = false;        // the set was not intact and RewriteLightSet put it back (the hook logs it)
  std::string why;             // a degrade at this call, for one log line; empty when there is nothing to say
  uint32_t intact_checks = 0;  // SetIntact calls made at this call (0, 1 or 2)
  uint64_t intact_ns = 0;      // their time together, for the hook's timing line (rulings TC46, TC54)
  uint64_t intact_max_ns = 0;  // the longest single SetIntact call of them
};
using SetBuilder = std::function<bool(const EfcLight&, uint32_t recipe, uint32_t set_index, LightSet*)>;

// The swap sequence at one call of sub_82737418 (rulings TC40, TC44): Replacement (nothing at all when it gives none);
// the set's address = block_va + set_index * kSetStride; SetIntact(set) true: swap (also for a latched key: the latch
// stops rewrites, never a swap of an intact set). False: the recipe for the rewrite is the index RecipeIndexFor gave
// inside Replacement (Swap::recipe_index, the index the set's key was made with; read once, ruling TC52) ->
// RecipeForIndex, never the set's place (places are given out in order of first need, so a place's index is not a
// recipe index); a key latched by an earlier "source changed" refusal stops here (no rewrite attempt, no line); else
// RewriteLightSet, and on true SetIntact again: swap only when it now holds. Every other outcome is no swap (the stack
// word is left alone) and one reason in `why`; a "source changed" refusal latches the key. The SetIntact calls are
// timed (steady clock) for the hook's timing line. Writes only through RewriteLightSet.
inline SwapDecision DecideSwap(const GuestBytes& g, uint32_t lr, uint32_t r5, int fighter, const EfcLight& efc,
                               const alpha_colours::Rows& rows, SetStore& store, const SetBuilder& build,
                               uint32_t block_va, RefusalLatch& latch) {
  SwapDecision d;
  const std::optional<Swap> r = Replacement(g, lr, r5, fighter, efc, rows, store, build);
  if (!r) return d;
  const uint32_t set_va = block_va + r->set_index * kSetStride;
  const SetKey key{r->recipe_index, efc.tex[0].desc, efc.tex[1].desc};
  const auto intact = [&] {
    const auto t0 = std::chrono::steady_clock::now();
    const bool ok = SetIntact(g, r->set, set_va);
    const uint64_t ns = uint64_t(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
    d.intact_ns += ns;
    if (ns > d.intact_max_ns) d.intact_max_ns = ns;
    ++d.intact_checks;
    return ok;
  };
  if (intact()) {
    d.swap = r;
    return d;
  }
  const std::string place = "set " + std::to_string(r->set_index) + " (" + detail::Hex(set_va) + ")";
  if (latch.Has(key)) return d;
  const std::optional<colourgen::AlphaRecipe> recipe_values = RecipeForIndex(r->recipe_index);
  if (!recipe_values) {
    d.why = place + " not intact, and recipe index " + std::to_string(r->recipe_index) + " has no recipe";
    return d;
  }
  std::string why;
  bool source_changed = false;
  if (!RewriteLightSet(g, efc, *recipe_values, set_va, r->set, &why, &source_changed)) {
    if (source_changed && !latch.Add(key)) return d;  // another thread latched it first: its line says it
    d.why = place + " not intact; the rewrite refused: " + why + (source_changed ? " (no rewrite from now on)" : "");
    return d;
  }
  if (!intact()) {
    d.why = place + " still not intact after the rewrite";
    return d;
  }
  d.rewrote = true;
  d.swap = r;
  return d;
}

}  // namespace doa4::teleport_light
