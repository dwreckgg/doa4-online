// The DOA3 one-pick import's swap at start: puts <ud>/costumes_work/doa3.new into <ud>/costumes/doa3 when
// <ud>/costumes_work/doa3.ready matches its manifest.txt SHA-1, archiving any previous <ud>/costumes/doa3 to
// <ud>/costumes_old/doa3-<stamp>[-n]. The swap is doa4_doa2u_import_swap.h's CompleteSwapAtStartFor, whose rules hold
// here with "doa3" for "doa2u".

#pragma once

#include <filesystem>
#include <functional>
#include <string>

#include "doa4_doa2u_import_swap.h"

namespace doa4::doa3_import {

using RenameFn = doa2u_import::RenameFn;
using SwapSeams = doa2u_import::SwapSeams;
inline constexpr doa2u_import::SwapGame kSwapGame = {"doa3", "DOA3"};

// "" on success or when there is nothing to do, else a problem text (UTF-8) for the Extras note. log gets one line per
// action or decision (may be empty).
std::string CompleteSwapAtStart(const std::filesystem::path& user_data, std::function<void(const std::string&)> log);
std::string CompleteSwapAtStart(const std::filesystem::path& user_data, std::function<void(const std::string&)> log,
                                const SwapSeams& seams);

}  // namespace doa4::doa3_import
