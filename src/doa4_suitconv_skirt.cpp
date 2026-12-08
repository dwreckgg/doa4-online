// Suit converter (X041 Stage 1): K1 skirt fit stub (implemented in Task 4).

#include "doa4_suitconv_fp.h"

#include "doa4_suitconv_skirt.h"

namespace doa4::suitconv::skirt {

std::vector<uint8_t> FitChunk(const std::vector<uint8_t>& chunk,
                              const core::PyDict<int64_t, core::Vec3>& /*bones*/,
                              const core::Vec3& /*bind_own*/,
                              const std::map<int64_t, std::vector<core::Vec3>>& /*legs*/,
                              const std::vector<core::Vec3>& /*hips*/) {
  return chunk;
}

}  // namespace doa4::suitconv::skirt
