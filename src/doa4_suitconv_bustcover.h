// Suit converter (X041 Stage 1): B2/B3 bust cover (bust_cover.py port, Task 5). Stub until Task 5. Pure C++.

#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "doa4_suitconv_core.h"

namespace doa4::suitconv::bustcover {

std::pair<core::Vec3, core::Vec3> ClosestOnTri(const core::Vec3& p, const core::Vec3& a,
                                               const core::Vec3& b, const core::Vec3& c);
void FollowTop(std::vector<std::optional<core::Object>>& objects, int64_t chest, const core::Model& suit);

}  // namespace doa4::suitconv::bustcover
