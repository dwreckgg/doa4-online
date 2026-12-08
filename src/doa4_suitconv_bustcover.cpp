// Suit converter (X041 Stage 1): B2/B3 bust cover stub (implemented in Task 5).

#include "doa4_suitconv_fp.h"

#include "doa4_suitconv_bustcover.h"
#include "doa4_suitconv_num.h"

namespace doa4::suitconv::bustcover {

std::pair<core::Vec3, core::Vec3> ClosestOnTri(const core::Vec3& /*p*/, const core::Vec3& /*a*/,
                                               const core::Vec3& /*b*/, const core::Vec3& /*c*/) {
  throw ConvertError("not yet implemented");
}

void FollowTop(std::vector<std::optional<core::Object>>& /*objects*/, int64_t /*chest*/,
               const core::Model& /*suit*/) {}

}  // namespace doa4::suitconv::bustcover
