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

}  // namespace doa4::suitconv::sarong
