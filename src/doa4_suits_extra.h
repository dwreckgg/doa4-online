// The extra swimsuits' file numbers: the block of 680 numbers past the game's own table (336 suits and the
// unused numbers of four retired ones, files 1640-2319,
// the .tpr on the even number and its .cat on the next one). Their files are entries 73-752 appended to chrone.afs
// (doa4_suits.h BuildOverlays), and their rows live in the second file table (doa4_file_rows.h), which a match process
// installs when BlockOn says so. "An extra suit" is a suit whose body pair passes IsExtraPair.
//
// Every function here is inline or constexpr and the header has no .cpp: the manifest parser includes it and its host test
// links nothing else (SecondTable needs doa4_file_rows.cpp, so only a program that calls it does). No Windows header.

#pragma once

#include <cstdint>
#include <vector>

#include "doa4_file_rows.h"

namespace doa4::suits::extra {

inline constexpr uint32_t kFirst = 1640;        // the first number past the game's table
inline constexpr uint32_t kFiles = 680;         // 340 pairs (files 1640..2319, chrone.afs entries 73..752), tpr then cat
inline constexpr uint32_t kRetailEntries = 73;  // chrone.afs as shipped; its first added entry
inline constexpr uint8_t kArchiveId = 3;        // chrone.afs's archive byte in the file table
inline constexpr const char* kArchive = "chrone.afs";
static_assert(kFirst == file_rows::kRetailCount);

// Reserved tail dynamic slots for DOAX2 accessories: 4 select preview pairs + 4 match fighter pairs
// placed strictly past the static extra-files block (never colliding with the 367 swimsuits).
inline constexpr uint32_t kDynamicSlotsPerKind = 4;
inline constexpr uint32_t kDynamicPairs = kDynamicSlotsPerKind * 2;
inline constexpr uint32_t kDynamicFiles = kDynamicPairs * 2;
inline constexpr uint32_t kDynamicDefaultFirst = kFirst + kFiles;  // 2320..2335 in standalone host default

constexpr bool IsExtraFile(uint32_t file) { return file >= kFirst && file < kFirst + kFiles; }

// Both numbers in the block, the .tpr's even and the .cat's the next one.
constexpr bool IsExtraPair(uint32_t tpr, uint32_t cat) {
  return IsExtraFile(tpr) && IsExtraFile(cat) && tpr % 2 == 0 && cat == tpr + 1;
}

// The chrone.afs entry a block number names.
constexpr uint32_t EntryOf(uint32_t file) { return kRetailEntries + file - kFirst; }

// The second file table's rows for the block: row i is file kFirst + i.
inline std::vector<uint8_t> SecondTable() {
  std::vector<uint8_t> out;
  for (uint32_t i = 0; i < kFiles; ++i) {
    const std::vector<uint8_t> row = file_rows::RowBytes(kArchiveId, uint16_t(EntryOf(kFirst + i)));
    out.insert(out.end(), row.begin(), row.end());
  }
  return out;
}

// Whether this process installs the block: a match process only; in a session exactly when the session has swimsuits (the
// hand-off's state, equal on both PCs); without a session (record, replay) when the import holds an extra suit.
inline bool BlockOn(bool match_process, bool session, bool session_has_suits, bool extra_suit_loaded) {
  return match_process && (session ? session_has_suits : extra_suit_loaded);
}

}  // namespace doa4::suits::extra
