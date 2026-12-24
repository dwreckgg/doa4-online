// The Christmas costumes' art pack (assets/costume_art/christmas.d4art) as it stands in the program. Its reader:
// doa4_costume_art.h.
#pragma once

#include <cstdint>
#include <span>

namespace doa4::costume_art {

std::span<const uint8_t> BuiltInBytes();

}  // namespace doa4::costume_art
