// Third-party code: DOA2U import patch (2026-11-04), used in DOA4 Online with its authors' permission; see THIRD_PARTY_NOTICES.md.
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>
namespace doa4::doa2u {
// One costume's DOA2U package, its files named by role (the start-up check finds them; the runtime never scans a
// folder). `chains` and `head_chains` are exclusive. `eyes` (DOA4 Online, Task 9) is read: the D2EYE1 format of
// doa4_doa2u_eyes.h (31 bytes, both eyes' DOA2U pivots), used by the eye writer's exit hook. `neck` (DOA2U fix 4) is
// read: the D2NECK1 format of doa4_doa2u_neck.h (20 bytes, DOA2U's head row), used by DOA2U fix 4's draw window.
struct PackageFiles {
  std::string name;
  std::filesystem::path surface;
  std::optional<std::filesystem::path> arm_roll, chains, head_chains, grids, accessories, materials, eyes, neck;
};
// loaded: the number of distinct packages installed (entries naming one model with equal role-file bytes count once).
// refused: (name, reason) for every entry not installed.
struct InstallResult {
  int loaded = 0;
  std::vector<std::pair<std::string, std::string>> refused;
};
// Native retail prop sidecar (e.g. virtual part-1 nunchuck .tpr extracted from retail ryu00/jan00): rendered natively
// by DOA4 without DOA2U surface/material overrides, and ignored by DOA2U neck/arms/portrait mix checks when paired
// alongside a DOA2U/DOA3 body in holder 0.
struct PropSidecar {
  uint32_t bytes = 0;
  std::array<uint8_t, 32> hash{};
};
// Register prop sidecar resource hashes before InstallPackages / InstallAtStartUp.
void SetPropSidecars(std::vector<PropSidecar> sidecars);
// Where captures may go: the user data `logs` folder. Captures are on only when `<logs>/doa2u-capture.enabled`
// exists at InstallPackages; they are written under `<logs>/doa2u-surface-<process id>`. Not called: captures off.
// Call before InstallPackages.
void SetCaptureLogsFolder(const std::filesystem::path& logs);
// Reads and checks every package, keyed by model hash (the SHA-256 and byte count of the converted .tpr, read from
// the surface file; every role file but `eyes` and `neck` carries the same hash; `eyes` (31 bytes) and `neck` (20
// bytes) carry no hash and are compared byte for byte like the others). A package whose file is missing or fails a check is
// refused alone, with its name and the reason; an equal model hash with different role files refuses every entry of
// that model. Never throws. Runs at most once per process: a later call refuses every entry "already installed" and
// changes nothing. With nothing installed every hook stays null (native rendering).
InstallResult InstallPackages(const std::vector<PackageFiles>& packages);
// The app's one start-up call (DOA2U Task 6, ruling Q6.4): SetCaptureLogsFolder(logs), then InstallPackages(packages).
InstallResult InstallAtStartUp(const std::filesystem::path& logs, const std::vector<PackageFiles>& packages);
// DOA4 Online: true once InstallPackages loaded at least one package (set with the hooks, before any guest code runs;
// never changed after). The game hooks (doa4_doa2u_hooks.cpp) run the generated body alone while it is false.
bool Active();
// DOA4 Online: keeps same-fighter DOA2U/DOA3 paired two-layer hair drawing after that fighter's nearby body Pass-8
// sheer clothing (matching DOA2U's FIFO Queue A body-before-head order) without disturbing stage or P1-vs-P2 sorting.
void AdjustPass8SortKeys(const uint8_t* base, std::vector<std::pair<float, uint32_t>>& items);
// Host-test only: overrides the SHA-256 digests used to identify Ayane's DOA2U C20 visor placeholder textures
// (Beach render-target placeholder + dummy depth buffer) so unit tests can exercise the full bind/paint/2-stage/sh12
// path on synthetic XPR2 buffers without embedding retail texture bytes.
void SetAyaneC20VisorHashesForTest(const std::array<uint8_t, 32>& base_hash,
                                   const std::array<uint8_t, 32>& env_hash);
}  // namespace doa4::doa2u
namespace doa4 {
void ReportDoa2uSurface();
}
