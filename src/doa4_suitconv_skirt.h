// Suit converter (X041 Stage 1): K1 skirt fit (skirt_fit.py port, Task 4) — widens skirt leg colliders and shrinks
// hip-joint spheres on generated/authored skirt cloth chunks. Pure C++.

#pragma once

#include <cstdint>
#include <map>
#include <vector>

#include "doa4_suitconv_core.h"

namespace doa4::suitconv::skirt {

std::vector<uint8_t> FitChunk(const std::vector<uint8_t>& chunk,
                              const core::PyDict<int64_t, core::Vec3>& bones,
                              const core::Vec3& bind_own,
                              const std::map<int64_t, std::vector<core::Vec3>>& legs,
                              const std::vector<core::Vec3>& hips);

}  // namespace doa4::suitconv::skirt
