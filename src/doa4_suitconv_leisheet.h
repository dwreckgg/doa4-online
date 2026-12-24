// Suit converter (X042 Stage 2): Lei Fang COS. 10 (vle_sk_h c0, rs5) retail kind-2 sheet builder + 6th hip shape
// fitter + post-slim TrimUnderBand. Port of oracle_042/scripts_snapshot/gen_lei_rs5.py, retail_sheet.py,
// sheet_control.py, fit_hip6_t5.py, and s5_regions.py. Pure C++ (no SDK, no game bytes).

#pragma once

#include <cstdint>
#include <span>

#include "doa4_suitconv_core.h"

namespace doa4::suitconv::leisheet {

// Runs after slim::AddCopies on vle_sk_h c0 at Level::kX042:
//  1. Decodes lei02 (ref_cat entry 0) and aya04 (coeff_cat entry 0; asserts ring/axis/flags match).
//  2. Extracts 5x22 closed-loop strands (+1 spare row = segs 6) from G1 MULTI_CLOTH on obj 7 decl 1.
//  3. Fits 5 collision shapes (starts A & B, inactive-param reset, choose_start).
//  4. Fits 6th hip ellipsoid via Xenos DXT1 bikini print mask + back-side union (128 targets, 1106 sphere samples).
//  5. Builds kind-2 sheet and patches *cat_bytes (disabling MULTI_CLOTH).
//  6. Runs post-slim TrimUnderBand on *tpr_bytes (T4-C1 coincidence closure skipping CopyObjects, layering check).
// Atomic on error: *tpr_bytes and *cat_bytes are untouched if ConvertError is thrown.
void Apply(core::Bytes* tpr_bytes, core::Bytes* cat_bytes, std::span<const uint8_t> ref_tpr,
           std::span<const uint8_t> ref_cat, std::span<const uint8_t> coeff_cat);

}  // namespace doa4::suitconv::leisheet
