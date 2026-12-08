// Suit converter (X041 Stage 1): B2/B3 bust cover, a port of bust_cover.py (lines 15-262, SHA-1
// 607a2091dd31e548ccaccbca9304b6fe6cf6cdd8): unflip (rule B3), _closest_on_tri, and follow_top (rule B2).
// Pure C++ (no SDK).

#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "doa4_suitconv_core.h"

namespace doa4::suitconv::bustcover {

// Closest point to p on triangle (a, b, c) and its barycentric weights (for a, b, c).
// Ericson, Real-Time Collision Detection 5.1.5 (bust_cover.py:105-133, census B2-01/B2-02).
std::pair<core::Vec3, core::Vec3> ClosestOnTri(const core::Vec3& p, const core::Vec3& a,
                                               const core::Vec3& b, const core::Vec3& c);

// Rule B3 (unflip on moving suit tops) + Rule B2 (skin under suit cloth follows the cloth's motion, blending
// back over open edges and sitting `clearance` further from the cloth when fully covered).
// Port of bust_cover.py:136-262 (diagnostic report lines 263-357 with sink=0.0 omitted).
void FollowTop(std::vector<std::optional<core::Object>>& objects, int64_t chest, const core::Model& suit);

}  // namespace doa4::suitconv::bustcover
