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
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "doa4_colour_costumes.h"
#include "doa4_costume_art.h"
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

// ---- the loaded file ----

// The address to announce a write to the game's memory by. What the 0xE0000000 view shows begins at physical 0x1000; the
// announce of the SDK (KeyOfHostOffset) rounds that down to 0, though Windows maps it as it is, and so would save the
// page before each page that is written. The 0xA0000000 view shows the same memory and has no such offset.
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
