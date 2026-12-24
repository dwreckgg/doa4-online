// Which code makes a slot's file: the colour generator (doa4_colourgen.h) or the art pack built into the program
// (doa4_costume_art.h). It is MakeOptions::generate of the app, and of the host test that makes every file from the
// player's archive (tests/host/colourgen_host_test.cpp). Header only.

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "doa4_colourgen.h"
#include "doa4_costume_art.h"

namespace doa4::colour_costumes {

// The finished file of `slot`, or nullopt with *why (must not be null). source and metal: MakeDef's (doa4_colour_make.h),
// checked by the caller, as is the result. Several threads may call it at once. When the pack in this program is damaged
// the art slots are refused, each with the pack's reason, and the colours are made as ever.
inline std::optional<std::vector<uint8_t>> MakeSlotFile(std::string_view slot, std::span<const uint8_t> source,
                                                        std::span<const uint8_t> metal, std::string* why) {
  if (!costume_art::IsArtSlot(slot)) return colourgen::Make(slot, source, why);
  const costume_art::Pack* pack = costume_art::BuiltIn(why);
  if (!pack) return std::nullopt;
  return costume_art::Make(*pack, slot, source, metal, why);
}

}  // namespace doa4::colour_costumes
