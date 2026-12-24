#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "doa4_acc_recipe.h"
#include "doa4_accconv.h"

namespace doa4::acc {

struct SpliceInput {
  uint8_t character = 0;
  std::span<const uint8_t> base_tpr;
  std::span<const uint8_t> base_cat;
  uint64_t budget_tpr = 0;
  uint64_t budget_cat = 0;
  std::array<const AccChunkData*, 3> chunks{};
  std::array<FitTransform, 3> fits{};
};

struct SpliceOutput {
  std::vector<uint8_t> tpr;
  std::vector<uint8_t> cat;
  uint8_t knockoff_blocks_emitted = 0;
};

// Splices up to three converted DOAX2 accessory chunks (Head/Eyes/Feet) onto a
// converted DOA4 suit (.tpr + .cat), emitting native DOA4 type-0 knock-off
// descriptors in .cat +8 for knockoff-eligible slots. Throws
// suitconv::ConvertError on malformed inputs or budget overflow.
SpliceOutput SpliceCostume(const SpliceInput& in);

}  // namespace doa4::acc
