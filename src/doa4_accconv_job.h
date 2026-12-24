// Parallel DOAX2 accessory conversion job (<user data>/doax2_accessories/).
// Checks optional ArcId::kItm entries, converts all 94 accessories in parallel into
// <user data>/doax2_accessories.staging, writes & verifies manifest.txt + chunk files,
// and atomically swaps into <user data>/doax2_accessories. On cancel or failure, cleans up
// staging and leaves any prior doax2_accessories/ intact.

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>

#include "doa4_acc_recipe.h"
#include "doa4_accconv.h"
#include "doa4_suitconv_inputs.h"
#include "doa4_suitconv_recipe.h"

namespace doa4::acc {

enum class AccJobStatus { kOk, kSkippedNoItm, kCancelled, kWrongDisc, kReadError, kFailed };

struct AccJobResult {
  AccJobStatus status = AccJobStatus::kFailed;
  size_t converted = 0;
  std::string detail;
  std::vector<std::string> mismatched;
};

struct AccJobOptions {
  std::span<const AccessoryRecipe> recipes = AllAccessories();
  int workers = 0;  // 0 = clamp(hardware_concurrency - 1, 1, 8)
  std::string_view converter_word = suitconv::kConverterWord;
  std::function<AccChunk(std::span<const uint8_t> tpr, std::span<const uint8_t> cat,
                         const AccessoryRecipe& recipe)>
      convert;
  std::function<void(size_t done, size_t total)> on_staged_item;
  std::function<void(uint64_t bytes_done)> on_check_bytes;
  std::function<void()> on_writing;
  std::function<void()> on_swapping;
  std::function<void()> after_swap;  // tests: the new folder is in, the result not yet returned
};

// Runs the parallel accessory import into <user_data_root>/doax2_accessories/.
// Returns AccJobStatus::kSkippedNoItm when !inputs.HasArchive(ArcId::kItm), leaving
// doax2_suits/ and any existing doax2_accessories/ untouched.
AccJobResult RunAccImportJob(suitconv::InputSet& inputs,
                             const std::filesystem::path& user_data_root,
                             const suitconv::CancelToken& cancel,
                             const std::function<void(size_t done, size_t total)>& progress);

AccJobResult RunAccImportJobForTest(suitconv::InputSet& inputs,
                                    const std::filesystem::path& user_data_root,
                                    const suitconv::CancelToken& cancel,
                                    const std::function<void(size_t done, size_t total)>& progress,
                                    const AccJobOptions& options);

// Verifies <folder>/manifest.txt parses, carries expected_converter (when non-empty), matches
// every recipe entry in `recipes`, and every chunk file on disk matches its recorded size & SHA-1.
// Returns "" on success or the first failure reason.
std::string VerifyAccImportFolder(const std::filesystem::path& folder,
                                  std::string_view expected_converter = suitconv::kConverterWord,
                                  std::span<const AccessoryRecipe> recipes = AllAccessories());

// Deterministic chunk filename within doax2_accessories/ (e.g. "head_001.bin", "eyes_001.bin", "feet_001.bin").
std::string AccChunkFileName(Category category, uint8_t local_id);

// Conservative free-space requirement for an accessory import (reserve + recipe input sizes).
uint64_t AccBytesNeeded(std::span<const AccessoryRecipe> recipes = AllAccessories());

// Reclaimable bytes in a leftover marked/owner-less doax2_accessories.staging folder.
uint64_t ReclaimableAccStagingBytes(const std::filesystem::path& user_data_root);

// Completes or clears a pending accessory swap/staging folder left under <user_data_root>.
// Returns "" when nothing was pending or recovery succeeded, otherwise an error message.
std::string CompletePendingAccSwap(const std::filesystem::path& user_data_root,
                                   const std::function<void(std::string_view)>& log = {});

}  // namespace doa4::acc
