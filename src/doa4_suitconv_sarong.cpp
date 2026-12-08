// Suit converter (X041 Stage 1): S2F sarong stub (implemented in Task 6).

#include "doa4_suitconv_fp.h"

#include "doa4_suitconv_num.h"
#include "doa4_suitconv_sarong.h"

namespace doa4::suitconv::sarong {

Frame8 ReadFrame8(std::span<const uint8_t> /*blob*/, int64_t /*at*/) {
  throw ConvertError("not yet implemented");
}

std::vector<uint8_t> ApplyChunk(const std::vector<uint8_t>& chunk,
                                const std::vector<std::optional<core::Object>>& /*objects*/,
                                const core::Model& /*suit*/,
                                const core::PyDict<int64_t, core::Vec3>& /*bind4*/,
                                const core::PyDict<int64_t, int64_t>& /*chan2id*/,
                                int64_t /*cloth_owner*/,
                                bool /*unstick*/) {
  return chunk;
}

std::vector<uint8_t> RelaxFree(const std::vector<uint8_t>& chunk) {
  return chunk;
}

}  // namespace doa4::suitconv::sarong
