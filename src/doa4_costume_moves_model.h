// Who wears which of our costumes, and where its moving parts are in the loaded model file. Only reads; no SDK;
// host-tested by tests/host/costume_moves_host_test.cpp. The hooks are in doa4_costume_moves_hooks.cpp.
//
// The parts of a loaded file that are read here, big-endian (all offsets from the file's address `file`):
//   entry k at 16 * k, its word at + 20 is the offset of block k, whose contents begin 12 bytes later. Block 0 is the
//   header: + 16 the number of vertex buffers, + 20 the first one's block. A vertex buffer's block: + 12 the address of
//   its vertices (the low two bits are flags; below 0x20000000 it is a physical address), + 16 their size in bytes.
//   The word at 0x24 is the offset of the geometry: + 0x20 the number of objects, + 0x2C the address of their table; an
//   object: + 0x14 the number of meshes, + 0x20 the address of their table; a mesh whose word at + 0x20 is 0x80 has a
//   colour block there, and that block's last word is our mark ('XMP' + k on present k).

#pragma once

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "doa4_alpha_colours.h"
#include "doa4_colour_costumes.h"
#include "doa4_costume_art.h"
#include "doa4_costume_looks.h"
#include "doa4_costume_moves.h"
#include "doa4_costumes.h"
#include "doa4_guest.h"

namespace doa4::costume_moves {

inline constexpr uint8_t kAlpha = 16, kSpartan = 18;  // the characters that have costumes of ours

// ---- who wears what ----

// Which slot each model of a character is.
struct Wardrobe {
  std::array<std::optional<colour_costumes::Slot>, 256> alpha{}, spartan{};
};

// A slot that shows another file than its own is left out: what the hooks know of its costume is not true of that file.
inline Wardrobe WardrobeOf(const std::vector<costumes::Applied>& applied, const colour_costumes::Status& status) {
  Wardrobe w;
  for (const costumes::Applied& a : applied) {
    if ((a.character != kAlpha && a.character != kSpartan) || a.model >= 256) continue;
    for (const colour_costumes::LoadedSlot& s : status.slots) {
      if (!s.def || s.stand_in || s.def->character != a.character) continue;
      if (a.label == std::string("colour ") + s.def->name) (a.character == kAlpha ? w.alpha : w.spartan)[a.model] = s.def->slot;
    }
  }
  return w;
}

inline uint8_t ModelIn(const GuestBytes& g, uint32_t model_slot) {
  return g.Read(costumes::kLoadSlots + costumes::kLoadSlotBytes * model_slot + 6);
}

// Null for everyone else.
inline const colour_costumes::Slot* WornBy(const Wardrobe& w, const GuestBytes& g, uint32_t model_slot) {
  if (model_slot >= kModelSlots) return nullptr;
  const uint8_t character = g.Read(costumes::kLoadSlots + costumes::kLoadSlotBytes * model_slot + 5);
  if (character != kAlpha && character != kSpartan) return nullptr;
  const auto& slot = (character == kAlpha ? w.alpha : w.spartan)[ModelIn(g, model_slot)];
  return slot ? &*slot : nullptr;
}

// ---- Alpha's looks that change colour: what the hooks ask for whoever is in a model slot ----

// The look of the model in this slot, null for anyone else.
inline const costume_looks::Look* LookIn(const Wardrobe& w, const GuestBytes& g, uint32_t model_slot) {
  const colour_costumes::Slot* const costume = WornBy(w, g, model_slot);
  return costume ? costume_looks::LookFor(*costume) : nullptr;
}

// What to add to the pictures first..last that an animation is being given. New smoke changes over as asker 1 does, half
// way through the fade.
inline uint32_t NewSmokeMove(const Wardrobe& w, const GuestBytes& g, uint32_t anim, uint32_t first, uint32_t last) {
  const costume_looks::Look* const look = LookIn(w, g, g.ReadBe32(anim + 8));
  if (!look) return 0;
  return costume_looks::SmokeMove(first, last, costume_looks::SmokeSetAt(*look, g.ReadBe32(costume_looks::kFrameCounter), 1));
}

inline constexpr uint32_t kRibbonFade = 0x8357A970 + 1328 + 12;  // the fourth word of the constant colour that was sent last

// The blend constant for the ribbon about to be drawn, 0 for one that is drawn as ever: only a look with `tint` has a trail
// that is grey in its file. The game has just written whose ribbon it is into the first trail word (sub_8234C2B8, the only
// caller).
inline uint32_t RibbonColour(const Wardrobe& w, const GuestBytes& g) {
  const costume_looks::Look* const look = LookIn(w, g, g.ReadBe32(alpha_colours::kTrailWords[0]));
  if (!look || !look->tint) return 0;
  return costume_looks::TrailColour(costume_looks::RowAt(*look, g.ReadBe32(costume_looks::kFrameCounter)),
                                    std::bit_cast<float>(g.ReadBe32(kRibbonFade)));
}

// How the outline's picture of this player is enlarged with her antlers in it; nullopt for one without antlers: whoever has
// a nose has antlers.
inline std::optional<costume_looks::Zoom> ZoomForAntlers(const Wardrobe& w, const GuestBytes& g, uint32_t player) {
  const costume_looks::Look* const look = LookIn(w, g, alpha_colours::SlotForPlayer(g, player));
  if (!look || !look->nose) return std::nullopt;
  return costume_looks::ZoomWithAntlers(g, player);
}

// ---- the loaded file ----

// The address to announce a write to the game's memory by. What the 0xE0000000 view shows begins at physical 0x1000. On
// Windows an SDK older than that of 0.4.47 rounds this down to 0 in its announce (KeyOfHostOffset), though Windows maps
// it as it is, and so would save the page before each page that is written; from 0.4.47 on the SDK counts it in. The
// 0xA0000000 view shows the same memory and has no such offset, so an address in it names the right page with both.
constexpr uint32_t AnnouncedAt(uint32_t address) {
  return address < 0xE0000000 ? address : 0xA0000000 + ((address - 0xE0000000 + 0x1000) & 0x1FFFFFFF);
}

inline constexpr uint32_t kHatStride = 32, kBulbStride = 24, kBulbColour = 12;  // bytes
inline constexpr uint32_t kPresentMark = 0x584D5000;                            // 'XMP'

// The address and size of vertex buffer `number`; no address when the file has no such buffer.
inline std::pair<uint32_t, uint32_t> VertexBuffer(const GuestBytes& g, uint32_t file, uint32_t number) {
  const uint32_t header = file + g.ReadBe32(file + 20) + 12;
  if (number >= g.ReadBe32(header + 16)) return {};
  const uint32_t block = file + g.ReadBe32(file + 16 * (g.ReadBe32(header + 20) + number) + 20) + 12;
  uint32_t at = g.ReadBe32(block + 12) & ~3u;
  if (at && at < 0x20000000) at += 0xA0000000;
  return {at, g.ReadBe32(block + 16) & 0x03FFFFFC};
}

// Whether a mesh of the file's object `number` has this mark.
inline bool ObjectHasMark(const GuestBytes& g, uint32_t file, uint32_t number, uint32_t mark) {
  const uint32_t geometry = file + g.ReadBe32(file + 0x24), table = g.ReadBe32(geometry + 0x2C);
  if (!table || number >= g.ReadBe32(geometry + 0x20)) return false;
  const uint32_t object = g.ReadBe32(table + 4 * number);
  if (!object) return false;
  const uint32_t meshes = g.ReadBe32(object + 0x14), list = g.ReadBe32(object + 0x20);
  if (!list || meshes > 256) return false;
  for (uint32_t k = 0; k < meshes; ++k) {
    const uint32_t mesh = g.ReadBe32(list + 4 * k);
    if (mesh && g.ReadBe32(mesh + 0x20) == 0x80 && g.ReadBe32(mesh + 0x80 + 0x3C) == mark) return true;
  }
  return false;
}

// ---- the presents among her loose items ----

// A model slot's record: + 5 how many loose items, + 0x3C30 four of them. An item: +0 what it may do (5 = come off, 0 =
// nothing), +1 where it is (0 gone, 1 on its bone, 2 loose), +4 the strength of the blow that takes it, +10 its object,
// +0x34 half its width.
inline constexpr uint32_t kItemCount = 5, kItems = 0x3C30, kItemStride = 0xE0;

// The record's loose items are the presents of a costume whose objects of them begin at this number. The game makes the
// record anew, with the items of the costume's own list, whenever it loads a model.
inline bool PresentsThere(const GuestBytes& g, uint32_t record, uint32_t first_present) {
  const uint32_t object = uint32_t(g.Read(record + kItems + 10)) << 8 | g.Read(record + kItems + 11);
  return g.Read(record + kItemCount) == kPresents && object == first_present;
}
// The same where a fighter of whom nothing is known has the record: the item is also as wide as the present is.
inline bool PresentsLeft(const GuestBytes& g, uint32_t record, uint32_t first_present) {
  return PresentsThere(g, record, first_present) && g.ReadBe32(record + kItems + 0x34) == std::bit_cast<uint32_t>(kPresentAt[0].radius);
}

// ---- the draw side ----

inline constexpr uint32_t kModelObjects = 0x830B5340;           // by model slot
inline constexpr uint32_t kTaunt = 0x8302F048, kTauntEach = 12;  // by model slot: +0 request (0x20), +1 cloaked

// The model file of a model object, 0 for none; and the one in a slot.
inline uint32_t FileOf(const GuestBytes& g, uint32_t model_object) {
  const uint32_t holder = model_object ? g.ReadBe32(model_object) : 0;
  return holder ? g.ReadBe32(holder) : 0;
}
inline uint32_t FileIn(const GuestBytes& g, uint32_t slot) { return FileOf(g, g.ReadBe32(kModelObjects + slot * 4)); }

// The slot's cloak byte when it is to read 0 while a fighter is drawn, else 0. lights_file: the file the slot had lights
// in at its last step, 0 for none; the slot must still hold it.
inline uint8_t CloakToHide(const GuestBytes& g, uint32_t slot, uint32_t lights_file) {
  const uint8_t cloaked = lights_file ? g.Read(kTaunt + slot * kTauntEach + 1) : uint8_t{0};
  return cloaked && FileIn(g, slot) == lights_file ? cloaked : uint8_t{0};
}
// Whether it is put back: not when the taunt ended meanwhile.
inline bool CloakToPutBack(const GuestBytes& g, uint32_t slot, uint8_t hidden) {
  return hidden && (g.Read(kTaunt + slot * kTauntEach) & 0x20);
}
// Whether object `number` of this model is a present of the slot. presents_file, first_present: as lights_file.
inline bool ShowsPresent(const GuestBytes& g, uint32_t slot, uint32_t presents_file, uint32_t first_present, uint32_t model_object,
                         uint32_t number) {
  return presents_file && number - first_present < kPresents && FileOf(g, model_object) == presents_file &&
         FileIn(g, slot) == presents_file;
}

// ---- where the moving parts are ----

// Where the vertices are that move or change colour.
struct Places {
  std::array<uint32_t, 2> hat{};  // the head's, then its low-detail twin's
  std::vector<uint32_t> bulbs;    // in the order of MoveData::glow
};

// Nullopt and *why when the file is not the one `moves` tells of. It holds for a file that is just loaded and for one
// that the hooks have already written to: of the hat it reads only what never moves, and the bulbs may be at any
// brightness (the game can hand a loaded model on to another slot).
inline std::optional<Places> PlacesIn(const GuestBytes& g, uint32_t file, const costume_art::MoveData& moves, std::string* why) {
  Places out;
  const auto refuse = [why](std::string text) {
    *why = std::move(text);
    return std::nullopt;
  };
  const auto number_of = [](uint32_t n) { return "vertex buffer " + std::to_string(n); };
  const auto near_to = [](float a, float b) { return std::abs(a - b) < 1e-4f; };  // false for what is no number
  if (moves.hat) {
    const costume_art::HatShape& hat = *moves.hat;
    const uint32_t bytes = uint32_t(hat.rest.size() * 4), numbers[2] = {hat.head_buffer, hat.twin_buffer};
    for (size_t b = 0; b < 2; ++b) {
      const auto [at, size] = VertexBuffer(g, file, numbers[b]);
      if (!at || size != bytes) return refuse(number_of(numbers[b]) + " is not the hat's size");
      for (uint32_t i = 0; i < hat.rest.size(); ++i) {
        const uint32_t vertex = i / 8, part = i % 8;
        if (part < 6 && vertex >= kFixedVertices) continue;  // the place and the normal of a vertex that moves
        const float moved = b && part < 3 ? hat.rest[i] + hat.twin_offset[part] : hat.rest[i];
        if (!near_to(std::bit_cast<float>(g.ReadBe32(at + 4 * i)), moved))
          return refuse(number_of(numbers[b]) + " is not the hat: vertex " + std::to_string(vertex));
      }
      out.hat[b] = at;
    }
  }
  for (const costume_art::GlowMesh& mesh : moves.glow) {
    const auto [at, size] = VertexBuffer(g, file, mesh.buffer);
    if (!at || size != mesh.full.size() * kBulbStride) return refuse(number_of(mesh.buffer) + " is not the bulbs' size");
    for (uint32_t k = 0; k < mesh.full.size(); ++k) {
      const uint32_t now = g.ReadBe32(at + k * kBulbStride + kBulbColour), full = mesh.full[k];
      bool ok = now >> 24 == 0xFF;
      for (uint32_t shift = 0; shift < 24; shift += 8) ok = ok && (now >> shift & 255) <= (full >> shift & 255);
      if (!ok) return refuse(number_of(mesh.buffer) + " is not the bulbs: vertex " + std::to_string(k));
    }
    out.bulbs.push_back(at);
  }
  for (uint32_t k = 0; moves.first_present >= 0 && k < kPresents; ++k) {
    const uint32_t object = uint32_t(moves.first_present) + k;
    if (!ObjectHasMark(g, file, object, kPresentMark + k)) return refuse("object " + std::to_string(object) + " is not present " + std::to_string(k));
  }
  return out;
}

}  // namespace doa4::costume_moves
