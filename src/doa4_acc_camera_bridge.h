// Bridge between doa4_doa2u_hooks.cpp (Level 3 accessory select camera) and
// doa4_alpha_select_hooks.cpp (sub_82733A90 loop-end restore).
#pragma once

#include <cstdint>

struct PPCContext;

namespace doa4::acc_camera {

// Restores any Character Select camera modified for DOAX2 Level 3 accessory preview
// at the end of the portrait box panel loop (kPortraitLoopEndReturn).
void LoopEndRestore(PPCContext& ctx, uint8_t* base);

}  // namespace doa4::acc_camera
