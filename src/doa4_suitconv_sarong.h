// Suit converter (X041 Stage 1): S2F Kokoro sarong port (sarong_r5.py active S2F paths, Task 6). Pure C++.

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "doa4_suitconv_core.h"

namespace doa4::suitconv::sarong {

struct Frame8 {
  core::Vec3 x, y, z;
  double rx, hl, rz;
};

Frame8 ReadFrame8(std::span<const uint8_t> blob, int64_t at);
std::vector<bool> InsideType8(std::span<const uint8_t> blob, int64_t at, const core::Vec3& center,
                              std::span<const core::Vec3> pts);
std::vector<core::Vec3> PushOutType8(std::span<const uint8_t> blob, int64_t at, const core::Vec3& center,
                                     std::span<const core::Vec3> pts, double margin);
void BendNative(std::vector<uint8_t>& blob, int64_t cloth_off);
void PropsNative(std::vector<uint8_t>& blob, int64_t cloth_off);
std::vector<uint8_t> ApplyChunk(const std::vector<uint8_t>& chunk,
                                const std::vector<std::optional<core::Object>>& objects,
                                const core::Model& suit,
                                const core::PyDict<int64_t, core::Vec3>& bind4,
                                const core::PyDict<int64_t, int64_t>& chan2id,
                                int64_t cloth_owner,
                                bool unstick);
std::vector<uint8_t> RelaxFree(const std::vector<uint8_t>& chunk);

// X042 Stage 2 (Task 2): Kokoro COS. 11 (vco_sk_c) Helena-style smooth sarong (k2_helena_v2).
// Runs on post-T1, pre-slim .tpr and .cat bytes:
//  1. Patches the 18-shape MULTI_CLOTH collider chain in *cat_bytes from un-tucked bind geometry.
//  2. Smoothly tucks covered back/side bikini bottom vertices beneath the 21x16 bind sarong grid
//     (min_gap = 0.006 m) in-place in *tpr_bytes before slim::AddCopies.
// Throws ConvertError on missing MULTI_CLOTH, wrong collider count (!= 18), unexpected collider record types,
// or truncated/OOB offsets; inputs are left unchanged on error.
void ApplyHelenaStyle(core::Bytes* tpr_bytes, core::Bytes* cat_bytes);

}  // namespace doa4::suitconv::sarong
