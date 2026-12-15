# DOAX2 Swimsuit Accessories (Phase 1 — Offline) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Import all 134 DOAX2 Head, Eye, and Foot accessories (~45–50 MB on disk via 2× texture downscaling), compose selected accessories onto any of the 346 DOAX2 swimsuits at load time with native DOA4 `type-0` knock-off physics for hats and glasses, and expose a Level 3 `HEAD / EYES / FEET` picker with blinking `< >` arrows and in-place color cycling across all offline DOA4 modes.

**Architecture:** Offline import extracts and converts the 134 rigid accessories from `itm.afs` into `userdata/doax2_accessories/` independently of `userdata/doax2_suits/`. At runtime, a strict-FP byte-deterministic splicer merges 1–3 accessory chunks into the chosen suit's `.tpr` + `.cat` into per-slot dynamic `doa4_afs_overlay` buffers (with a +2 MB per-girl `.tpr` budget bump and native DOA4 `type-0` knock-off blocks for hats and glasses), driven by a 3rd-level state machine in `doa4_doa2u_select` and a DOA4-styled metallic row overlay aligned to `COS. 1 / 2 / 3`. Phase 2 (DOA ONLINE room sync) will follow in a separate plan building directly on the 3-byte `AccessorySelection` and `AccessoriesChecksum` produced here.

**Tech Stack:** C++20/C++latest (`clang-cl` on Windows, strict FP flags for converter/splicer TUs + `suitconv_fp_scan.py`), Python 3 (offline recipe generator), ReXGlue SDK / ImGui overlay, host unit tests (`tests/host/run_*_test.bat` + `tests/host/posix_manifest.txt`).

**Spec:** `docs/superpowers/specs/2026-12-14-doax2-accessories-design.md`

## Global Constraints

- Target branch: `0.4.31-doax2-346` (`wt-0431-x346`).
- All converter and splicer TUs (`doa4_accconv*.cpp`, `doa4_acc_splice.cpp`, `doa4_acc_recipe.cpp`) must `#include "doa4_suitconv_fp.h"` first, build under `DOA4_SUITCONV_SOURCES` FP flags (`/clang:-march=x86-64-v2 /clang:-mno-fma /clang:-ffp-contract=off /clang:-fno-fast-math /clang:-fno-math-errno`), and pass `tests/host/suitconv_fp_scan.py`.
- Pure-C++ logic modules (`doa4_acc_recipe`, `doa4_acc_manifest`, `doa4_accconv`, `doa4_acc_splice`, `doa4_acc_select`) must have zero ReXGlue SDK / Windows-only header dependencies where avoidable and ship with standalone host tests + `tests/host/posix_manifest.txt` entries.
- Do **not** bump `doa4::suitconv::kConverterWord` (`"proto-4a"`) or alter `userdata/doax2_suits/` layout.
- When `(head, eyes, feet) == (0, 0, 0)`, serve the original suit `.tpr`/`.cat` unchanged with zero splicing overhead.
- Existing opposing-team mirror/duplicate swimsuit blocking (`sub_825267D0` and Level 2 taken-row dimming) must remain unchanged.
- Phase 1 covers offline playable modes (Local VS, Sparring, Arcade, Time Attack, Survival, Tag, Team Battle); Replay Theater `.rpl` persistence and DOA ONLINE room sync are explicitly deferred to Phase 2.

## Review Focus

1. **Stripped DOAX2 folder without `itm.afs`:** Importer receives a folder containing `chr.afs`/`werone.afs`/`wertwo.afs` only → must import all 346 swimsuits cleanly and gracefully skip accessories with a status note, never failing with `kNoArchives`. *(Pinned in Task 3)*
2. **Existing `proto-4a` user upgrading:** `userdata/doax2_suits/` is already verified at `proto-4a` and user imports from a full disc containing `itm.afs` → importer must take the accessories-only fast path without re-converting or modifying `doax2_suits/`. *(Pinned in Task 3)*
3. **Worst-case 3-slot payload on Kokoro's heaviest suit (12.62 MB) + dual knock-off:** Splicing the largest Head (hat) + Eye (glasses) + Foot accessories onto Kokoro's 12.62 MB suit must fit inside her bumped `budget_tpr` (`0xEB0000`), emit two independent `type-0` knock-off blocks, and produce byte-identical output across repeated calls. *(Pinned in Task 4)*
4. **Rapid held scroll + immediate `A` confirm or `B` back mid-debounce:** Holding Left/Right on `HEAD`, then pressing `A` or `B` before the preview debounce expires must commit the final scrolled accessory on `A` (never the stale preview) or discard and restore the base suit on `B`. *(Pinned in Task 6)*
5. **1-color DOAX2 suit vs. non-DOAX2 costume & missing accessory pack:** Pressing `A` on a 1-color DOAX2 swimsuit enters Level 3 directly (and `B` returns to Level 1); pressing `A` on retail/DOA2U/DOA3/colour costumes—or on any DOAX2 suit when no accessories are loaded—must bypass Level 3 completely. *(Pinned in Task 6)*

---

## File Structure Map

| File | Action | Responsibility |
|---|---|---|
| `tools/gen_acc_recipe.py` | Create | One-time generator reading `itm.afs` to emit verified `src/doa4_acc_recipe_disc.inc` (134 entries, SHA-1s, base-design/color grouping, knock-off flags) |
| `src/doa4_acc_recipe.h`, `src/doa4_acc_recipe.cpp`, `src/doa4_acc_recipe_disc.inc` | Create | Static accessory catalogue (81 Head / 35 Eyes / 18 Feet), design↔flat-ID lookup, `knockoff_eligible` metadata, per-girl fit offsets |
| `src/doa4_suitconv_recipe.h`, `src/doa4_suitconv_recipe.cpp`, `src/doa4_suitconv_inputs.cpp` | Modify | Add `ArcId::kItm` (optional during disc check), bump `kGirls[i].budget_tpr` by `+0x200000` |
| `src/doa4_acc_manifest.h`, `src/doa4_acc_manifest.cpp` | Create | `AccessorySelection` (3 bytes), `doax2-accessories 1` manifest parse/format, `AccessoriesChecksum` (Phase 2 ready) |
| `src/doa4_accconv.h`, `src/doa4_accconv.cpp` | Create | Strict-FP converter for one `itm.afs` `(tpr, cat)` pair: 2× `TX2D` texture downsample (DXT1/DXT5 tiled, skipping ≤ 64×64) into compact rig-ready chunk |
| `src/doa4_accconv_job.h`, `src/doa4_accconv_job.cpp` | Create | Parallel conversion job + atomic stage/swap of `userdata/doax2_accessories/` |
| `src/doa4_suits_import_flow.{h,cpp}`, `src/doa4_suitconv_job.{h,cpp}` | Modify | Wire accessories-only fast path (when `doax2_suits` is verified `proto-4a`) and graceful `itm.afs`-missing skip |
| `src/doa4_acc_splice.h`, `src/doa4_acc_splice.cpp` | Create | Strict-FP byte-deterministic runtime `.tpr` + `.cat` splicer, per-girl fit transform, bone binding (`0x01000200`), native DOA4 `type-0` knock-off emission |
| `src/doa4_afs_overlay.{h,cpp}` | Modify | Add `DynamicMemorySource` (lock-free / mutex-guarded swappable `std::shared_ptr<const Bytes>`) for per-slot spliced `.tpr`/`.cat` serving |
| `src/doa4_acc_runtime.h`, `src/doa4_acc_runtime.cpp` | Create | Loads verified `userdata/doax2_accessories/`, caches/splices per-slot dynamic costumes (select slots `0..3` + match slots `0..3`) |
| `src/doa4_suits_hooks.cpp`, `src/dead_or_alive_4_app.h` | Modify | Mount `doa4_acc_runtime` at startup, resolve per-slot dynamic costume handles on load, raise guest `.tpr` loader ceiling by +2 MB |
| `src/doa4_acc_select.h`, `src/doa4_acc_select.cpp` | Create | Pure-C++ Level 3 select state machine (`HEAD`/`EYES`/`FEET`, Left/Right design, LB/RB/X color, Y clear, A confirm, B back, debounce, label text) |
| `src/doa4_doa2u_select.{h,cpp}`, `src/doa4_doa2u_hooks.cpp` | Modify | Chain Level 2 & 1-color DOAX2 confirm into Level 3, dispatch pad inputs (including Left/Right/LB/RB), trigger debounced live preview reloads |
| `src/doa4_acc_overlay.h`, `src/doa4_acc_overlay.cpp` | Create | ImGui metallic plate renderer for `HEAD`/`EYES`/`FEET` rows + blinking `< >` arrows at `COS. 1 / 2 / 3` anchors |
| `src/doa4_select_drawer.cpp` | Modify | Suppress sheet-6 `COS.` labels while `acc_open` and publish 3 row anchor rects to `doa4_acc_overlay` |
| `CMakeLists.txt`, `tests/host/posix_manifest.txt` | Modify | Register all new sources and host tests |

---

### Task 1: Accessory Recipe Catalogue, `ArcId::kItm`, and Manifest Parser

**Files:**
- Create: `tools/gen_acc_recipe.py`
- Create: `src/doa4_acc_recipe.h`, `src/doa4_acc_recipe.cpp`, `src/doa4_acc_recipe_disc.inc`
- Create: `src/doa4_acc_manifest.h`, `src/doa4_acc_manifest.cpp`
- Modify: `src/doa4_suitconv_recipe.h:43-68`, `src/doa4_suitconv_recipe.cpp:46-84`
- Test: `tests/host/acc_manifest_host_test.cpp`, `tests/host/run_acc_manifest_test.bat`, `tests/host/posix_manifest.txt`

**Interfaces:**
- Consumes: `doa4::suitconv::EntryRef`, `doa4::suitconv::ArcId`, `doa4::suits::SafeFileName`
- Produces:
  - `doa4::suitconv::ArcId::kItm` (with `ArcName` = `"itm"`, `ArcFileName` = `"itm.afs"`, `ArcIsDisc(kItm) == true`)
  - `kGirls[i].budget_tpr` bumped by `+0x200000` (e.g. `vco` `0xCB0000 -> 0xEB0000`, `vay` `0xA00000 -> 0xC00000`, `vks` `0xE00000 -> 0x1000000`, etc.)
  - `namespace doa4::acc`:
    - `enum class Category : uint8_t { kHead = 0, kEyes = 1, kFeet = 2 };`
    - `struct AccessorySelection { uint8_t head = 0; uint8_t eyes = 0; uint8_t feet = 0; bool Empty() const; bool operator==(const AccessorySelection&) const = default; };`
    - `struct FitTransform { float tx, ty, tz, scale; };`
    - `struct AccessoryRecipe { uint8_t id; Category category; uint8_t design_id; uint8_t color_id; uint8_t color_count; bool knockoff_eligible; suitconv::EntryRef tpr; suitconv::EntryRef cat; };`
    - `std::span<const AccessoryRecipe> AllAccessories();` (134 entries: 81 `kHead`, 35 `kEyes`, 18 `kFeet`)
    - `const AccessoryRecipe* FindAccessory(Category cat, uint8_t local_id);` (`local_id` 1-based; returns `nullptr` for `0` or out of range)
    - `const AccessoryRecipe* FindByDesignColor(Category cat, uint8_t design_id, uint8_t color_id);`
    - `uint8_t DesignCount(Category cat);` and `uint8_t ColorCount(Category cat, uint8_t design_id);`
    - `FitTransform FitFor(uint8_t character, Category cat, uint8_t design_id);`
    - `struct AccManifestEntry { Category category; uint8_t local_id; uint8_t design_id; uint8_t color_id; bool knockoff_eligible; std::string chunk_file; uint64_t size; std::string sha1; };`
    - `struct AccManifest { std::string converter; std::vector<AccManifestEntry> items; };`
    - `AccParseResult ParseAccManifest(std::string_view text);`
    - `std::string FormatAccManifest(const AccManifest& m);`
    - `std::string AccessoriesChecksum(const AccManifest& m);` (40-char lowercase hex SHA-1 over sorted entries, `""` if empty)

- [ ] **Step 1: Write `tools/gen_acc_recipe.py` and generate `src/doa4_acc_recipe_disc.inc`**

Run against `C:\Users\fsop1\doax2_work\iso_extract\itm.afs`: extract all 81 `acc_hea_`, 35 `acc_fac_`, and 18 `acc_ank_` pairs with exact `EntryRef` index/size/SHA-1, group contiguous same-topology pairs into 1-based `(design_id, color_id, color_count)`, set `knockoff_eligible = true` for all `kEyes` and hat/headpiece `kHead` designs (inspecting texture/geometry headers or visual renders of the 34 `kHead` base designs), and emit `src/doa4_acc_recipe_disc.inc`.

Run: `py -3 -I tools/gen_acc_recipe.py C:\Users\fsop1\doax2_work\iso_extract\itm.afs src/doa4_acc_recipe_disc.inc`
Expected: Writes 134 verified entries (81 Head, 35 Eyes, 18 Feet) with exit code 0.

- [ ] **Step 2: Write the failing host test `tests/host/acc_manifest_host_test.cpp` + `tests/host/run_acc_manifest_test.bat`**

Assert:
- `AllAccessories().size() == 134` with exact category counts `81 / 35 / 18`.
- Every `FindAccessory(cat, id)` round-trips cleanly through `FindByDesignColor(cat, r->design_id, r->color_id) == r`.
- `FindAccessory(Category::kHead, 0) == nullptr`; all `kEyes` entries have `knockoff_eligible == true`; all `kFeet` entries have `knockoff_eligible == false`; at least one `kHead` entry is `knockoff_eligible == true` and at least one is `false`.
- `kGirls` budgets reflect the `+0x200000` bump (e.g., `vco` `0xEB0000`, `vay` `0xC00000`).
- `ParseAccManifest(FormatAccManifest(m))` round-trips identically, rejects bad headers/duplicates/unsafe filenames, and `AccessoriesChecksum` is order-independent and 40 lowercase hex chars.

- [ ] **Step 3: Run test to verify it fails**

Run: `tests\host\run_acc_manifest_test.bat`
Expected: FAIL (missing `doa4_acc_recipe.h` / `doa4_acc_manifest.h`).

- [ ] **Step 4: Implement `ArcId::kItm`, budget bump, `src/doa4_acc_recipe.{h,cpp}`, and `src/doa4_acc_manifest.{h,cpp}`**

Add `ArcId::kItm` to `src/doa4_suitconv_recipe.h`, bump `budget_tpr` by `+0x200000` for all 9 girls in `src/doa4_suitconv_recipe.cpp`, implement the catalogue lookup tables and per-girl default `FitTransform` table in `src/doa4_acc_recipe.{h,cpp}`, and implement `ParseAccManifest`/`FormatAccManifest`/`AccessoriesChecksum` in `src/doa4_acc_manifest.{h,cpp}` (reusing `doa4::suits::SafeFileName` and a pure-C++ SHA-1 helper). Register in `CMakeLists.txt` (`DOA4_SUITCONV_SOURCES` for `doa4_acc_recipe.cpp`) and `tests/host/posix_manifest.txt`.

- [ ] **Step 5: Run host tests and FP scan to verify pass**

Run: `tests\host\run_acc_manifest_test.bat` and `tests\host\run_suitconv_tpr_test.bat`
Expected: `PASSED: N checks, 0 failures` (and `suitconv_fp_scan.py` clean).

- [ ] **Step 6: Commit**

```bash
git add tools/gen_acc_recipe.py src/doa4_acc_recipe.h src/doa4_acc_recipe.cpp src/doa4_acc_recipe_disc.inc src/doa4_acc_manifest.h src/doa4_acc_manifest.cpp src/doa4_suitconv_recipe.h src/doa4_suitconv_recipe.cpp CMakeLists.txt tests/host/acc_manifest_host_test.cpp tests/host/run_acc_manifest_test.bat tests/host/posix_manifest.txt
git commit -m "feat(acc): add DOAX2 accessory recipe catalogue, manifest, and +2MB girl TPR budget"
```

---

### Task 2: Accessory Converter & 2× Texture Downscaler (`doa4_accconv`)

**Files:**
- Create: `src/doa4_accconv.h`, `src/doa4_accconv.cpp`
- Test: `tests/host/accconv_host_test.cpp`, `tests/host/run_accconv_test.bat`, `tests/host/posix_manifest.txt`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: `doa4::suitconv::tpr::Xpr`, `TexFc`, `TexAddrs`, `TexSet`, `BufSpan`, `ParseMdlGeo`, `ParseMdlInfo`, `ParseHie`, `doa4::acc::AccessoryRecipe`
- Produces:
  - `namespace doa4::acc`:
    - `struct AccChunk { std::vector<uint8_t> bytes; };` (self-contained binary chunk: magic `"D4AC"`, version `1`, category, knockoff flag, local vertex/index buffers, downscaled `TX2D` descriptors + tiled pixel data, `ObjGeo`/`ObjInfo`/material blocks, and attachment bone IDs).
    - `struct AccChunkData { Category category; bool knockoff_eligible; std::vector<suitconv::tpr::Res> textures; std::vector<uint8_t> tex_data; std::vector<uint8_t> geo_data; std::vector<suitconv::tpr::ObjGeo> geos; std::vector<suitconv::tpr::ObjInfo> infos; std::vector<uint32_t> attach_bones; };`
    - `AccChunk ConvertAccessory(std::span<const uint8_t> doax2_tpr, std::span<const uint8_t> doax2_cat, const AccessoryRecipe& recipe);`
    - `AccChunkData ParseAccChunk(std::span<const uint8_t> chunk_bytes);`
    - `std::vector<uint8_t> DownscaleTiledDxt2x(std::span<const uint8_t> tiled_bytes, uint32_t width, uint32_t height, uint32_t gpu_format, uint32_t* out_width, uint32_t* out_height);`

- [ ] **Step 1: Write the failing host test `tests/host/accconv_host_test.cpp` + `tests/host/run_accconv_test.bat`**

Assert:
- `DownscaleTiledDxt2x` on synthetic tiled DXT1 and DXT5 `256x256` textures outputs valid `128x128` tiled DXT bytes at ~1/4 byte size, leaves `64x64` textures unchanged, and is byte-identical across repeated invocations.
- When `DOA4_SUITCONV_DISC` is set (optional real-disc section matching `run_suitconv_tpr_test.bat` convention), converting sample `acc_hea_`, `acc_fac_`, and `acc_ank_` pairs from `itm.afs` succeeds, round-trips through `ParseAccChunk`, shrinks average chunk size to ≤ 550 KB (projected 134-item total ≤ 65 MB), and preserves non-empty `geos`, `infos`, `textures`, and `attach_bones`.
- Malformed / truncated `.tpr` or `.cat` throws `suitconv::ConvertError` cleanly without OOB reads.

- [ ] **Step 2: Run test to verify it fails**

Run: `tests\host\run_accconv_test.bat`
Expected: FAIL (missing `doa4_accconv.h`).

- [ ] **Step 3: Implement `src/doa4_accconv.{h,cpp}`**

Include `doa4_suitconv_fp.h` first. For each `TX2D` with `width > 64 || height > 64`: if stored mip level 1 exists in the `XPR2` texture block, promote mip 1 to base (zero lossy re-compression, exact Xbox 360 tiled layout); otherwise untile base level, 2× box-filter into DXT1/DXT5 blocks, and retile using Xbox 360 tiled addressing (`XGAddress2DTiledOffset`). Serialize the stripped `AccChunk` deterministically (fixed endianness, zero uninitialized padding). Register in `CMakeLists.txt` (`DOA4_SUITCONV_SOURCES`) and `tests/host/posix_manifest.txt`.

- [ ] **Step 4: Run host tests (synthetic + real `itm.afs`) and FP scan**

Run: `set DOA4_SUITCONV_DISC=C:\Users\fsop1\doax2_work\iso_extract && tests\host\run_accconv_test.bat`
Expected: `PASSED: N checks, 0 failures`, FP scan clean, real 134-item projected size ~45–55 MB.

- [ ] **Step 5: Commit**

```bash
git add src/doa4_accconv.h src/doa4_accconv.cpp CMakeLists.txt tests/host/accconv_host_test.cpp tests/host/run_accconv_test.bat tests/host/posix_manifest.txt
git commit -m "feat(accconv): convert DOAX2 itm.afs accessories with 2x texture downscaling"
```

---

### Task 3: Optional `itm.afs` Input Support, Parallel `accconv_job`, and Fast-Path Import Flow

**Files:**
- Modify: `src/doa4_suitconv_inputs.h`, `src/doa4_suitconv_inputs.cpp`
- Create: `src/doa4_accconv_job.h`, `src/doa4_accconv_job.cpp`
- Modify: `src/doa4_suits_import_flow.h`, `src/doa4_suits_import_flow.cpp`, `src/doa4_suits_import_view.cpp`
- Test: `tests/host/accconv_job_host_test.cpp`, `tests/host/run_accconv_job_test.bat`, `tests/host/posix_manifest.txt`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: `doa4::acc::AllAccessories`, `ConvertAccessory`, `FormatAccManifest`, `ParseAccManifest`, `doa4::suitconv::InputSet`, `CancelToken`
- Produces:
  - `InputSet::HasArchive(ArcId arc) const` (so `itm.afs` can be probed optionally without failing a 3-archive disc check)
  - `InputSet::CheckOptionalArchive(ArcId arc, std::span<const EntryRef> entries, const CancelToken& cancel, const std::function<void(uint64_t)>& bytes_done)`
  - `namespace doa4::acc`:
    - `enum class AccJobStatus { kOk, kSkippedNoItm, kCancelled, kFailed };`
    - `struct AccJobResult { AccJobStatus status; size_t converted = 0; std::string detail; };`
    - `AccJobResult RunAccImportJob(suitconv::InputSet& inputs, const std::filesystem::path& user_data_root, const suitconv::CancelToken& cancel, const std::function<void(size_t done, size_t total)>& progress);`
  - Fast-path rule in `doa4_suits_import_flow`: when `userdata/doax2_suits/manifest.txt` is already verified at `proto-4a` and `userdata/doax2_accessories/manifest.txt` is missing/stale, skip re-converting the 346 suits and run `RunAccImportJob` directly.

- [ ] **Step 1: Write the failing host test `tests/host/accconv_job_host_test.cpp` + `tests/host/run_accconv_job_test.bat`**

Assert (including Review Focus #1 and #2):
- **Review Focus #1:** Opening an `InputSet` over a folder with only `chr.afs`/`werone.afs`/`wertwo.afs` (no `itm.afs`) reports `HasArchive(ArcId::kItm) == false`, `CheckDisc` succeeds for the 346 suits, and `RunAccImportJob` returns `AccJobStatus::kSkippedNoItm` without touching `doax2_suits/`.
- **Review Focus #2:** Given a pre-existing verified `proto-4a` `userdata/doax2_suits/` directory + valid `itm.afs` source, the import coordinator takes the accessories-only fast path (`suits_reconverted == false`, `doax2_suits/manifest.txt` mtime/bytes untouched) and atomically writes `userdata/doax2_accessories/manifest.txt` + chunk files.
- Cancellation mid-job cleans up staging directory and leaves any prior `userdata/doax2_accessories/` intact.

- [ ] **Step 2: Run test to verify it fails**

Run: `tests\host\run_accconv_job_test.bat`
Expected: FAIL (missing `doa4_accconv_job.h` / `HasArchive`).

- [ ] **Step 3: Implement optional `ArcId::kItm` handling in `doa4_suitconv_inputs`, `doa4_accconv_job.{h,cpp}`, and fast-path integration in `doa4_suits_import_flow.{h,cpp}`**

Follow the exact atomic stage-then-swap pattern used by `doa4_suitconv_job.cpp` (`doax2_accessories.staging` → verify manifest round-trip → swap into `doax2_accessories`). Keep `kConverterWord` unchanged at `"proto-4a"`. Register in `CMakeLists.txt` and `tests/host/posix_manifest.txt`.

- [ ] **Step 4: Run host tests to verify pass**

Run: `tests\host\run_accconv_job_test.bat`, `tests\host\run_suitconv_inputs_test.bat`, `tests\host\run_suitconv_job_test.bat`, `tests\host\run_suits_import_flow_test.bat`
Expected: All `PASSED`, 0 failures.

- [ ] **Step 5: Commit**

```bash
git add src/doa4_suitconv_inputs.h src/doa4_suitconv_inputs.cpp src/doa4_accconv_job.h src/doa4_accconv_job.cpp src/doa4_suits_import_flow.h src/doa4_suits_import_flow.cpp src/doa4_suits_import_view.cpp CMakeLists.txt tests/host/accconv_job_host_test.cpp tests/host/run_accconv_job_test.bat tests/host/posix_manifest.txt
git commit -m "feat(accconv): add parallel accessory import job, optional itm.afs, and fast-path upgrade"
```

---

### Task 4: Byte-Deterministic `.tpr` + `.cat` Splicer & Native DOA4 `type-0` Knock-Off Emission

**Files:**
- Create: `src/doa4_acc_splice.h`, `src/doa4_acc_splice.cpp`
- Test: `tests/host/acc_splice_host_test.cpp`, `tests/host/run_acc_splice_test.bat`, `tests/host/posix_manifest.txt`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: `doa4::acc::AccChunkData`, `FitTransform`, `AccessorySelection`, `doa4::suitconv::tpr::Xpr` & chunk/CAT helpers, `doa4::suitconv::GirlRecipe`
- Produces:
  - `namespace doa4::acc`:
    - `struct SpliceInput { uint8_t character; std::span<const uint8_t> base_tpr; std::span<const uint8_t> base_cat; uint64_t budget_tpr; uint64_t budget_cat; std::array<const AccChunkData*, 3> chunks; std::array<FitTransform, 3> fits; };`
    - `struct SpliceOutput { std::vector<uint8_t> tpr; std::vector<uint8_t> cat; uint8_t knockoff_blocks_emitted = 0; };`
    - `SpliceOutput SpliceCostume(const SpliceInput& in);` (throws `suitconv::ConvertError` on malformed input or budget overflow)

- [ ] **Step 1: Write the failing host test `tests/host/acc_splice_host_test.cpp` + `tests/host/run_acc_splice_test.bat`**

Assert (including Review Focus #3):
- All-null `chunks` returns exact byte-for-byte copy of `base_tpr`/`base_cat` with `knockoff_blocks_emitted == 0`.
- Splicing a knockable `kHead` hat + `kEyes` glasses + non-knockable `kFeet` anklet produces valid parseable `Xpr::Parse(out.tpr)` and valid `CAT` directory:
  - `out.knockoff_blocks_emitted == 2` (two independent native DOA4 `type-0` descriptors in the `.cat` physics table, each targeting its spliced `ObjInfo` object ID and head bone).
  - Non-knockable `kHead` hair ornament + `kFeet` anklet yields `out.knockoff_blocks_emitted == 0` with rigid bone-channel (`0x01000200`) entries intact.
  - Splicing applies `FitTransform` `(tx, ty, tz, scale)` to appended vertex positions and `type-0` pivot.
  - Calling `SpliceCostume` twice yields byte-identical `tpr` and `cat` (SHA-1 equality).
- **Review Focus #3 (real-asset gate when `DOA4_SUITCONV_DISC` + `x346` suit dir are set):** Splicing the largest `acc_hea_` hat + largest `acc_fac_` glasses + largest `acc_ank_` anklet onto Kokoro's heaviest suit (`vco_sk_c` / 12.62 MB) succeeds with `out.tpr.size() <= 0xEB0000` (`kGirls[vco].budget_tpr`) and `out.knockoff_blocks_emitted == 2`.
- Exceeding `budget_tpr` throws `suitconv::ConvertError` naming the budget violation.

- [ ] **Step 2: Run test to verify it fails**

Run: `tests\host\run_acc_splice_test.bat`
Expected: FAIL (missing `doa4_acc_splice.h`).

- [ ] **Step 3: Implement `src/doa4_acc_splice.{h,cpp}`**

Include `doa4_suitconv_fp.h` first. Calibrate the native DOA4 `type-0` detachable accessory descriptor template directly from retail `tin00.cat` / `zac02.cat` (hat & glasses hit threshold, detachment velocity, gravity/bounce damping, parent head bone channel, and object ID link). Remap appended `TX2D` indices, `VBUF`/`IBUF` data offsets, `ObjGeo`/`ObjInfo` IDs, and `0x01000200` bone channel mappings cleanly (handling both Tina's carry-head skeleton and the other 8 girls' head-channel bone IDs). Register in `CMakeLists.txt` (`DOA4_SUITCONV_SOURCES`) and `tests/host/posix_manifest.txt`.

- [ ] **Step 4: Run host test and FP scan**

Run: `tests\host\run_acc_splice_test.bat`
Expected: `PASSED: N checks, 0 failures`, FP scan clean.

- [ ] **Step 5: Commit**

```bash
git add src/doa4_acc_splice.h src/doa4_acc_splice.cpp CMakeLists.txt tests/host/acc_splice_host_test.cpp tests/host/run_acc_splice_test.bat tests/host/posix_manifest.txt
git commit -m "feat(acc): add byte-deterministic TPR/CAT splicer with native type-0 knock-off descriptors"
```

---

### Task 5: Dynamic AFS Overlay Slots, `doa4_acc_runtime`, and Guest `.tpr` Loader Budget Bump

**Files:**
- Modify: `src/doa4_afs_overlay.h`, `src/doa4_afs_overlay.cpp`
- Create: `src/doa4_acc_runtime.h`, `src/doa4_acc_runtime.cpp`
- Modify: `src/doa4_suits_hooks.cpp`, `src/dead_or_alive_4_app.h`, `CMakeLists.txt`
- Test: `tests/host/acc_runtime_host_test.cpp`, `tests/host/run_acc_runtime_test.bat`, `tests/host/posix_manifest.txt`

**Interfaces:**
- Consumes: `doa4::acc::ParseAccManifest`, `ParseAccChunk`, `SpliceCostume`, `AccessorySelection`, `doa4::afs::Overlay`
- Produces:
  - `doa4::afs::DynamicMemorySource` (thread-safe swappable `std::shared_ptr<const std::vector<uint8_t>>`, implements `afs::Source`)
  - `namespace doa4::acc`:
    - `bool InitializeRuntime(const std::filesystem::path& user_data_root, std::string* note);`
    - `bool RuntimeActive();` (true iff verified `userdata/doax2_accessories/` loaded)
    - `std::string RuntimeChecksum();` (Phase 2 ready)
    - `void SetPreviewSelection(int select_slot, uint8_t character, uint16_t base_tpr, uint16_t base_cat, AccessorySelection sel);`
    - `void SetMatchSelection(int fighter_slot, uint8_t character, uint16_t base_tpr, uint16_t base_cat, AccessorySelection sel);`
    - `std::optional<std::pair<uint16_t, uint16_t>> ResolveDynamicPair(int slot, bool is_preview, uint16_t base_tpr, uint16_t base_cat);` (returns `std::nullopt` when `(0,0,0)` so passthrough is zero-overhead; otherwise returns that slot's dedicated dynamic file pair in the extra-files block so concurrent slots never clobber each other).

- [ ] **Step 1: Write the failing host test `tests/host/acc_runtime_host_test.cpp` + `tests/host/run_acc_runtime_test.bat`**

Assert:
- `DynamicMemorySource` serves updated bytes cleanly after `Swap(new_bytes)` and bounds-checks reads.
- `ResolveDynamicPair` returns `std::nullopt` when `AccessorySelection` is `(0, 0, 0)` (zero overhead passthrough).
- Concurrent slots (e.g. `fighter_slot 0` and `fighter_slot 1` loading the *same* base `(tpr, cat)` with *different* `AccessorySelection`s) receive distinct dynamic file numbers and read back their own spliced bytes independently.
- Re-selecting the same `(suit, sel)` hits the small LRU cache without re-running `SpliceCostume`.
- Missing `userdata/doax2_accessories/` leaves `RuntimeActive() == false` with zero errors.

- [ ] **Step 2: Run test to verify it fails**

Run: `tests\host\run_acc_runtime_test.bat`
Expected: FAIL (missing `DynamicMemorySource` / `doa4_acc_runtime.h`).

- [ ] **Step 3: Implement `DynamicMemorySource`, `doa4_acc_runtime.{h,cpp}`, hook `sub_823FE870`/`sub_823FE150` in `doa4_suits_hooks.cpp`, and bump DOA4's guest `.tpr` loader ceiling by +2 MB**

Reserve 8 dynamic `(tpr, cat)` pairs (4 select preview slots + 4 match fighter slots) at the tail of the extra-files overlay block (`doa4_suits_extra.h`), wire `InitializeRuntime` into `DeadOrAlive4App` startup right after `doax2_suits` loads, redirect guest costume load requests through `ResolveDynamicPair`, and patch DOA4's guest per-fighter `.tpr` allocation ceiling by `+0x200000` (logging the bumped ceiling at startup). Register in `CMakeLists.txt` and `tests/host/posix_manifest.txt`.

- [ ] **Step 4: Run host tests to verify pass**

Run: `tests\host\run_acc_runtime_test.bat`, `tests\host\run_afs_overlay_test.bat`, `tests\host\run_suits_test.bat`
Expected: All `PASSED`, 0 failures.

- [ ] **Step 5: Commit**

```bash
git add src/doa4_afs_overlay.h src/doa4_afs_overlay.cpp src/doa4_acc_runtime.h src/doa4_acc_runtime.cpp src/doa4_suits_hooks.cpp src/doa4_suits_extra.h src/dead_or_alive_4_app.h CMakeLists.txt tests/host/acc_runtime_host_test.cpp tests/host/run_acc_runtime_test.bat tests/host/posix_manifest.txt
git commit -m "feat(acc): wire dynamic AFS overlay slots, runtime splicer cache, and +2MB guest loader ceiling"
```

---

### Task 6: Level 3 Select State Machine & Live Preview Hooks (`doa4_acc_select`)

**Files:**
- Create: `src/doa4_acc_select.h`, `src/doa4_acc_select.cpp`
- Modify: `src/doa4_doa2u_select.h`, `src/doa4_doa2u_select.cpp`, `src/doa4_doa2u_hooks.cpp`
- Test: `tests/host/acc_select_host_test.cpp`, `tests/host/run_acc_select_test.bat`, `tests/host/posix_manifest.txt`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: `doa4::acc::AccessorySelection`, `DesignCount`, `ColorCount`, `FindByDesignColor`, `RuntimeActive`, `SetPreviewSelection`, `SetMatchSelection`
- Produces:
  - `namespace doa4::acc_select`:
    - `struct RowState { uint8_t design = 0; uint8_t color = 1; };` (`design == 0` means None)
    - `struct AccPlayerState { bool open = false; bool from_color_list = false; uint8_t active_row = 0; std::array<RowState, 3> rows{}; bool preview_dirty = false; int64_t preview_due_ms = 0; acc::AccessorySelection committed{}; };`
    - `enum class Action { kNone, kMoved, kConfirm, kBackToColor, kBackToCostume };`
    - `struct StepResult { Action action = Action::kNone; bool play_move = false; bool play_confirm = false; bool play_close = false; bool trigger_preview_now = false; acc::AccessorySelection selection{}; };`
    - `void OpenLevel3(AccPlayerState& st, bool from_color_list);`
    - `StepResult StepLevel3(AccPlayerState& st, int vert_step, int horiz_step, uint32_t pressed, int64_t now_ms);` (Up/Down wraps 0↔2; Left/Right cycles design `0..DesignCount` and resets `color=1`; LB/RB or X cycles `color` `1..ColorCount`; Y clears active row to `design=0`; A on any row flushes pending selection immediately and returns `kConfirm`; B returns `kBackToColor` or `kBackToCostume`).
    - `bool PollPreviewDue(AccPlayerState& st, int64_t now_ms, acc::AccessorySelection* out);` (debounce window `80 ms` for held scrolls; instant flush when `trigger_preview_now` or `A` pressed).
    - `std::string FormatRowLabel(acc::Category cat, RowState row);` (`"HEAD"`, `"HEAD 04"`, `"HEAD 04-2"`, etc.)
    - `bool ShouldOpenAccessories(bool is_doax2_suit, bool runtime_active);`
    - `std::array<AccPlayerState, 4>& LivePlayers();`

- [ ] **Step 1: Write the failing host test `tests/host/acc_select_host_test.cpp` + `tests/host/run_acc_select_test.bat`**

Assert (including Review Focus #4 and #5):
- `FormatRowLabel`: `design=0` → `"HEAD"` / `"EYES"` / `"FEET"`; 1-color design `4` → `"HEAD 04"`; multi-color design `4`, color `2` → `"HEAD 04-2"`.
- `Up`/`Down` wraps `0 -> 2 -> 1 -> 0` with `play_move == true`.
- `Left`/`Right` wraps `0 -> 1 -> ... -> DesignCount -> 0` and resets `color` to `1`.
- `LB`/`RB` and `X` cycle `color` within `1..ColorCount` (no-op when `design == 0` or `ColorCount == 1`); `Y` resets active row to `design = 0`.
- **Review Focus #4:** After rapid Left/Right steps while `preview_dirty == true` (before 80 ms debounce), pressing `A` returns `Action::kConfirm` with `selection` equal to the *final* scrolled design (not the stale pre-debounce state) and clears `preview_dirty`; pressing `B` discards pending state and returns `kBackToColor` (if `from_color_list`) or `kBackToCostume` (if 1-color suit).
- **Review Focus #5:** `ShouldOpenAccessories(true, true) == true` (for both multi-color and 1-color DOAX2 suits); `ShouldOpenAccessories(false, true) == false` (retail/DOA2U/DOA3/colour); `ShouldOpenAccessories(true, false) == false` (no accessory pack loaded).

- [ ] **Step 2: Run test to verify it fails**

Run: `tests\host\run_acc_select_test.bat`
Expected: FAIL (missing `doa4_acc_select.h`).

- [ ] **Step 3: Implement `src/doa4_acc_select.{h,cpp}` and hook Level 3 into `doa4_doa2u_select.{h,cpp}` + `doa4_doa2u_hooks.cpp`**

Chain multi-color Level 2 confirm (`from_color_list = true`) and 1-color DOAX2 swimsuit confirm (`from_color_list = false`) into `OpenLevel3` when `ShouldOpenAccessories` is true. Decode Left/Right and LB/RB/X/Y/A/B from `kPadRecords + kPadStride * pad + kPressedOffset` (plus held repeat). On `PollPreviewDue` / immediate tap, call `SetPreviewSelection` and invoke DOA4's preview reload (`sub_82526CF0`). On `Action::kConfirm`, store `committed` into `SetMatchSelection` and forward into `sub_82525848`. Register in `CMakeLists.txt` and `tests/host/posix_manifest.txt`.

- [ ] **Step 4: Run host tests to verify pass**

Run: `tests\host\run_acc_select_test.bat` and `tests\host\run_doa2u_select_test.bat`
Expected: All `PASSED`, 0 failures.

- [ ] **Step 5: Commit**

```bash
git add src/doa4_acc_select.h src/doa4_acc_select.cpp src/doa4_doa2u_select.h src/doa4_doa2u_select.cpp src/doa4_doa2u_hooks.cpp CMakeLists.txt tests/host/acc_select_host_test.cpp tests/host/run_acc_select_test.bat tests/host/posix_manifest.txt
git commit -m "feat(acc): add Level 3 HEAD/EYES/FEET select state machine and live preview hooks"
```

---

### Task 7: Level 3 Metallic Plate & Blinking `< >` Arrow Overlay + End-to-End Build & Verification

**Files:**
- Create: `src/doa4_acc_overlay.h`, `src/doa4_acc_overlay.cpp`
- Modify: `src/doa4_select_drawer.cpp`, `src/dead_or_alive_4_app.h`, `CMakeLists.txt`
- Test: `tests/host/acc_overlay_host_test.cpp`, `tests/host/run_acc_overlay_test.bat`, `tests/host/posix_manifest.txt`

**Interfaces:**
- Consumes: `doa4::acc_select::AccPlayerState`, `FormatRowLabel`, `doa4::AddCostumeBadgeFont` (shared bold plate font in `doa4_costume_filter_overlay.cpp`)
- Produces:
  - `namespace doa4::acc_overlay`:
    - `struct RowAnchor { float x, y, scale; uint8_t alpha; bool active; char label[24]; };`
    - `struct PlayerPanel { bool visible = false; std::array<RowAnchor, 3> rows{}; int64_t timestamp_ms = 0; };`
    - `void PublishPanel(int player, const PlayerPanel& panel);`
    - `void ClearPanel(int player);`
    - `float BlinkAlpha(int64_t now_ms);` (smooth periodic pulse matching DOA4 cursor blink cadence)
    - `class AccOverlayDialog : public doa4::ui::ImGuiDialog;` (attaches only while at least one player panel is visible, zero overhead during matches)

- [ ] **Step 1: Write the failing host test `tests/host/acc_overlay_host_test.cpp` + `tests/host/run_acc_overlay_test.bat`**

Assert:
- `PublishPanel` / `ClearPanel` tracks visibility across slots `0..3` and expires stale panels after `150 ms` (matching `doa4_costume_filter_overlay.cpp`).
- `BlinkAlpha(t)` stays bounded in `[0.25f, 1.0f]` and oscillates smoothly with period ~700 ms.
- `PlayerPanel` row anchors place `HEAD`, `EYES`, `FEET` at exact `y = 131 + 25 * row` (`131, 156, 181`), with active row `scale = 1.0f, alpha = 255` and inactive rows `scale = 0.8f, alpha = 127`.

- [ ] **Step 2: Run test to verify it fails**

Run: `tests\host\run_acc_overlay_test.bat`
Expected: FAIL (missing `doa4_acc_overlay.h`).

- [ ] **Step 3: Implement `src/doa4_acc_overlay.{h,cpp}`, wire `doa4_select_drawer.cpp` and `dead_or_alive_4_app.h`**

In `doa4_select_drawer.cpp`, when `acc_select::LivePlayers()[index].open` is true: suppress the sheet-6 `COS.` sprite draw calls for that player slot and call `acc_overlay::PublishPanel` with the exact `COS. 1 / 2 / 3` coordinates (`x` from the layout, `y = 131, 156, 181`). In `doa4_acc_overlay.cpp`, render each row using DOA4's metallic plate style with tracked bold text (`HEAD`, `HEAD 04-2`, `EYES`, `FEET`) and blinking left/right `< >` chevron arrows flanking the highlighted row. Attach `AccOverlayDialog` in `DeadOrAlive4App` alongside `CostumeFilterOverlayDialog`. Register in `CMakeLists.txt` and `tests/host/posix_manifest.txt`.

- [ ] **Step 4: Run host tests and full DOA4 build verification**

Run:
1. `tests\host\run_acc_overlay_test.bat`
2. Full DOA4 CMake build in `wt-0431-x346` (`cmake --build ...`)
3. Smoke-test in-game offline (Local VS & Tag): import `itm.afs` via fast path, pick a multi-color and a 1-color DOAX2 swimsuit, verify `HEAD` / `EYES` / `FEET` + blinking `< >` arrows + LB/RB/X color cycling + live 3D preview + `A` proceed + mid-fight hat & glasses knock-off on hits.
Expected: All host tests PASS, clean build, verified in-game knock-off and Tag stability.

- [ ] **Step 5: Commit**

```bash
git add src/doa4_acc_overlay.h src/doa4_acc_overlay.cpp src/doa4_select_drawer.cpp src/dead_or_alive_4_app.h CMakeLists.txt tests/host/acc_overlay_host_test.cpp tests/host/run_acc_overlay_test.bat tests/host/posix_manifest.txt
git commit -m "feat(acc): render Level 3 HEAD/EYES/FEET plates with blinking arrows in costume select"
```
