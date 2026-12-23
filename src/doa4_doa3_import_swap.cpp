// The DOA3 one-pick import's swap at start. See doa4_doa3_import_swap.h.

#include "doa4_doa3_import_swap.h"

#include <utility>

namespace doa4::doa3_import {

namespace fs = std::filesystem;

std::string CompleteSwapAtStart(const fs::path& user_data, std::function<void(const std::string&)> log) {
  return doa3_import::CompleteSwapAtStart(user_data, std::move(log), SwapSeams{});
}

std::string CompleteSwapAtStart(const fs::path& user_data, std::function<void(const std::string&)> log,
                                const SwapSeams& seams) {
  return doa2u_import::CompleteSwapAtStartFor(kSwapGame, user_data, std::move(log), seams);
}

}  // namespace doa4::doa3_import
