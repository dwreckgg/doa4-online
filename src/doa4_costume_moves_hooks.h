// What moves on the Christmas costumes, in the game (doa4_costume_moves_hooks.cpp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "doa4_colour_costumes.h"
#include "doa4_costumes.h"
#include "doa4_guest.h"

namespace doa4::costume_moves {

// Once, at start-up, after costumes::Apply. A slot that shows another file than its own (LoadedSlot::stand_in) is left
// out. Returns how many costumes have moving parts; with none the hooks do nothing.
size_t Install(const std::vector<costumes::Applied>& applied, const colour_costumes::Status& status);

// The costume of ours that the model in this slot wears, by the slot's load row; null for anyone else.
const colour_costumes::Slot* WornBy(const GuestBytes& guest, uint32_t model_slot);

// The game's start of an online match (sub_824302F8; character select, stage select and fight each have one). Both PCs
// pass it on the game's thread before the match's first tick, so what one of them has played before does not count.
void OnlineMatchStarts();

}  // namespace doa4::costume_moves
