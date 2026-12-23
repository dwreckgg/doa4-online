// The game's side of the DOA2U importer download (importer download plan, Task 4): the pin compiled in from
// doa2u_importer_pin.txt (CMakeLists.txt turns its seven keys into DOA4_DOA2U_PIN_* definitions, ruling P1), whether
// this exe is a release (P2), and the real GET, SHA-256 and unpack behind GetDeps. Game target only: the host tests
// pass their own fakes through GetDeps and never compile this file.

#include <optional>
#include <string_view>

#include "doa4_doa2u_importer_get.h"
#include "doa4_doa2u_importer_unpack.h"
#include "doa4_updater.h"
#include "net/np_rules.h"

#if !defined(DOA4_RELEASE_TAG)
#error "doa4_doa2u_importer_game.cpp needs DOA4_RELEASE_TAG (CMakeLists.txt)"
#endif

// CMake defines all seven or none (it refuses a pin file that lacks a key).
#if defined(DOA4_DOA2U_PIN_SHA256)
#if !defined(DOA4_DOA2U_PIN_NAME) || !defined(DOA4_DOA2U_PIN_CONTENT_ID) || !defined(DOA4_DOA2U_PIN_ZIP_BYTES) || \
    !defined(DOA4_DOA2U_PIN_UNPACKED_BYTES) || !defined(DOA4_DOA2U_PIN_FILES) || !defined(DOA4_DOA2U_PIN_LIBRARY_VERSION)
#error "doa2u_importer_pin.txt: DOA4_DOA2U_PIN_SHA256 is defined without the other six pin definitions"
#endif
// CMake reads these two from tools/doa2u_importer and tools/doa3_importer (data/version.json) when there is a pin file.
#if !defined(DOA4_DOA2U_CONVERSION_VERSION) || !defined(DOA4_DOA3_CONVERSION_VERSION)
#error "DOA4_DOA2U_PIN_SHA256 is defined without the importers' conversion versions (CMakeLists.txt)"
#endif
static_assert(sizeof(DOA4_DOA2U_PIN_SHA256) == 65, "doa2u_importer_pin.txt: sha256 must be 64 hex digits");
static_assert(sizeof(DOA4_DOA2U_PIN_CONTENT_ID) == 65, "doa2u_importer_pin.txt: content_id must be 64 hex digits");
// T4-m1: the name reaches a file path (doa2u_download/<name>.part) and the download URL; a local release-tag build
// skips CI's --check-pin, so the compiler checks its shape: DOA2U-importer-<content_id's first 12>.zip, 31 characters.
namespace doa4::doa2u_importer::pin_check {
inline constexpr std::string_view kName = DOA4_DOA2U_PIN_NAME;
inline constexpr std::string_view kContentId = DOA4_DOA2U_PIN_CONTENT_ID;
inline constexpr std::string_view kSha256 = DOA4_DOA2U_PIN_SHA256;
// Task 6a review r1: sha256 and content_id are compared with lower-case hex (the SHA-256 the game computes, the
// marker's content_id) and content_id's first 12 reach a file name; 64 lower-case hex digits and nothing else.
constexpr bool IsLowerHex64(std::string_view s) {
  if (s.size() != 64) return false;
  for (const char c : s) {
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}
constexpr bool IsValidPinName(std::string_view name, std::string_view cid) {
  if (name.size() == 31 && name.substr(0, 15) == "DOA2U-importer-" && name.substr(27, 4) == ".zip" &&
      name.substr(15, 12) == cid.substr(0, 12)) {
    return true;
  }
  if (name.size() == 37 && name.substr(0, 21) == "DOA2U-importer-linux-" && name.substr(33, 4) == ".zip" &&
      name.substr(21, 12) == cid.substr(0, 12)) {
    return true;
  }
  return false;
}
}  // namespace doa4::doa2u_importer::pin_check
static_assert(doa4::doa2u_importer::pin_check::IsLowerHex64(doa4::doa2u_importer::pin_check::kSha256),
              "doa2u_importer_pin.txt: sha256 must be 64 lower-case hex digits");
static_assert(doa4::doa2u_importer::pin_check::IsLowerHex64(doa4::doa2u_importer::pin_check::kContentId),
              "doa2u_importer_pin.txt: content_id must be 64 lower-case hex digits");
static_assert(doa4::doa2u_importer::pin_check::IsValidPinName(doa4::doa2u_importer::pin_check::kName,
                                                              doa4::doa2u_importer::pin_check::kContentId),
              "doa2u_importer_pin.txt: name must be DOA2U-importer-[linux-]<12 hex of content_id>.zip");
#endif

namespace doa4::doa2u_importer {

std::optional<Pin> BuiltInPin() {
#if defined(DOA4_DOA2U_PIN_SHA256)
  Pin pin;
  pin.name = DOA4_DOA2U_PIN_NAME;
  pin.sha256 = DOA4_DOA2U_PIN_SHA256;
  pin.zip_bytes = DOA4_DOA2U_PIN_ZIP_BYTES;
  pin.unpacked_bytes = DOA4_DOA2U_PIN_UNPACKED_BYTES;
  pin.files = DOA4_DOA2U_PIN_FILES;
  pin.content_id = DOA4_DOA2U_PIN_CONTENT_ID;
  pin.library_version = DOA4_DOA2U_PIN_LIBRARY_VERSION;
  pin.conversion_version = DOA4_DOA2U_CONVERSION_VERSION;
  pin.doa3_conversion_version = DOA4_DOA3_CONVERSION_VERSION;
  return pin;
#else
  return std::nullopt;  // no doa2u_importer_pin.txt at configure time: a self-built game, never downloads
#endif
}

std::optional<Pin> GameReleasePin() {
  if (np::rules::IsDevBuild(DOA4_RELEASE_TAG)) return std::nullopt;  // P2: a self-built exe ("dev") has no pin
  return BuiltInPin();
}

GetDeps GameDeps() {
  const updater::Env env = updater::GameEnv();
  GetDeps deps;
  deps.get = env.get;
  deps.sha256 = updater::Sha256File;
  deps.unpack = UnpackImporter;
  deps.repo = env.repo;
  deps.tag = env.current;
  return deps;
}

}  // namespace doa4::doa2u_importer
