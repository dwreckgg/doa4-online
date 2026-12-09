// Suit converter (X042 Stage 2): Ayane COS. 9 (vay_sk_d c0, as1_v2) retail kind-2 sheet builder with bind-derived
// 8 mm back-underwear hip clearance. Port of oracle_042/scripts_snapshot/gen_ayane_as1v2.py and ayane_sheet.py.
// Pure C++ (no SDK, no game bytes).

#pragma once

#include <cstdint>
#include <span>

#include "doa4_suitconv_core.h"

namespace doa4::suitconv::ayanesheet {

// Runs after slim::AddCopies on vay_sk_d c0 at Level::kX042:
//  1. Decodes aya03 (ref_cat entry 0) and validates (ring, axis, flags).
//  2. Extracts 6x18 closed-loop strands (+1 spare row = segs 7, 1 or 2 members/node, slit column) from G1 MULTI_CLOTH
//     on obj 3 decl 1 (stride 60).
//  3. Fits 4 collision shapes (starts A & B, E136/E140 cover/deep/floor terms, fixed-point inactive reset, choose_start).
//  4. Fits 5th hip ellipsoid against DOA4 simulated bind skirt (sheet::SheetBindPoints) targeting >= 8 mm back-underwear
//     clearance with >= +1.0 mm bind edge/node clearance and front <= 0.
//  5. Quantizes all 5 shapes to float32, encodes kind-2 sheet with purely derived laterals and aya03 coeffs, patches
//     *cat_bytes (disabling MULTI_CLOTH), and asserts final float32 geometric gates. Never modifies tpr_bytes.
// Atomic on error: *cat_bytes is untouched if ConvertError is thrown.
void Apply(std::span<const uint8_t> tpr_bytes, core::Bytes* cat_bytes, std::span<const uint8_t> ref_tpr,
           std::span<const uint8_t> ref_cat);

}  // namespace doa4::suitconv::ayanesheet
