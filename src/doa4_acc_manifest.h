// The DOAX2 accessory import folder's manifest (<user data>/doax2_accessories/manifest.txt).
//
// Text, one item per line:
//   doax2-accessories 1
//   converter <name: 1-32 of A-Za-z0-9._->
//   acc <head|eyes|feet> <local_id> <design_id> <color_id> <knockoff:0|1> <chunk_file> <size> <sha1>
// Blank lines and '#' lines ignored; CRLF line ends and UTF-8 BOM accepted.
// Pure C++ (no SDK or Windows headers), so host tests compile standalone.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "doa4_acc_recipe.h"

namespace doa4::acc {

struct AccManifestEntry {
  Category category = Category::kHead;
  uint8_t local_id = 0;
  uint8_t design_id = 0;
  uint8_t color_id = 0;
  bool knockoff_eligible = false;
  std::string chunk_file;  // plain filename inside doax2_accessories/ (suits::SafeFileName)
  uint64_t size = 0;
  std::string sha1;        // 40 lowercase hex digits
  bool operator==(const AccManifestEntry&) const = default;
};

struct AccManifest {
  std::string converter;
  std::vector<AccManifestEntry> items;
  bool operator==(const AccManifest&) const = default;
};

struct AccParseResult {
  std::optional<AccManifest> manifest;
  std::string error;  // "line N: ..." or a whole-file reason when manifest is empty
};

AccParseResult ParseAccManifest(std::string_view text);

// Canonical LF text matching ParseAccManifest(FormatAccManifest(m)) == m when m is valid.
std::string FormatAccManifest(const AccManifest& m);

// Order-independent 40-char lowercase hex SHA-1 over sorted canonical entry lines, or "" if m.items is empty.
std::string AccessoriesChecksum(const AccManifest& m);

}  // namespace doa4::acc
