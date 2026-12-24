# DOAX2 Stage 2 (`Level::kX042`, `proto-3b`) + PR #31 Slim/Christie Carry-Over Design

**Date:** 2026-12-08
**Branch:** `x2conv-042` (branched from Stage 1 `x2conv-041` @ `53df8c38` in `C:\Users\fsop1\doa4\wt-x041`)
**Goal:** Bring all 58/58 DOAX2 swimsuits to user-approved visual parity inside DOA4 Online's deterministic C++ converter (`proto-3b`), while carrying over `wt-pr31` (`7cdc6b0a`)'s slim-copy hardening and Christie cutscene costume (`cri05`) reflections/shadows.

---

## 1. Scope

### Included
1. **PR #31 (`wt-pr31` @ `7cdc6b0a`) `slim` hardening + Christie `cri05` extras carry-over:**
   - `DerivedNormals` + `StateOnlyObjects` (`src/doa4_suitconv_slimscan.cpp`).
   - `DisableStrippedCopyTransfers` + own state-group preservation (`src/doa4_suitconv_slimwrite.cpp`, `src/doa4_suitconv_slim.h`, `src/doa4_suitconv_slimread.cpp`).
   - Christie `cri05` (`chrthree.afs` entries `64/65`) reflection & shadow copies behind `doa4_christie_costume` (`src/doa4_extras_copies.{h,cpp}`, `src/dead_or_alive_4_app.h`, `src/doa4_menu.cpp`).
   - **Not carried over from `wt-pr31`:** post-convert `ImportJob` copy wrapper, `proto-2c` revert, `0xA00000` Kasumi budget revert, or silent copy fallback. `wt-x041`'s inside-`RunConvert` `slim::AddCopies`, `0xB00000` Kasumi `.tpr` split (with vanilla-lobby `suits_checksum_` invariance), and post-slim oracle pinning stay authoritative.
2. **Kokoro COS. 11 (`vco_sk_c c0`) — Helena-style smooth sarong (`k2_helena_v2`, replacing `S2F` at `Level::kX042`):**
   - Preserves clean DOAX2 `MULTI_CLOTH` (`PROPERTY`, `GRID_DATA` bind rest lengths, `FIX_GRID` 23 pins, `THREAD_DATA` `poolC`, smooth `BRIDG9` thigh bridges — no `S2F` `ECYL8`/`RelaxFree`).
   - Bind-fits symmetric hip ellipsoids `[2,3]`, full-coverage broadphase bounds `[0]`, `[4,11]` (containing 90° bent-knee shins so lower sarong never skips `[10,17]`), symmetric thigh/knee colliders `[5..9, 12..16]`, and calf-centered shin capsules `[10,17]`.
   - Smoothly tucks covered back/side bikini bottom vertices (`obj 5 decl 1`, non-knot submeshes) underneath the bind sarong by `>= 6 mm` **before** `slim::AddCopies` so both main and reflection copies stay clip-free.
3. **Lei Fang COS. 10 (`vle_sk_h c0`) — Retail kind-2 skirt (`rs5`) + post-slim `.tpr` trim:**
   - Runs **after** `slim::AddCopies`.
   - Reads `chrtwo.afs` `#94/#95` (`lei02.{tpr,cat}`) + `#125` (`aya04.cat` coefficients) at convert time.
   - Extracts `5×22` closed-loop strands (+1 spare row) from G1 `MULTI_CLOTH`, fits 5 shapes via Gao-Han Nelder-Mead (`A/B` starts + `reset_inactive`), fits 6th hip shape using Xenos tiled DXT1 bikini print mask (`obj 7 decl 2` textures `18, 20`) + back-side union (`128` target pts, `5 mm` clearance), encodes kind-2 sheet at `.cat +8`, disables `MULTI_CLOTH`, and applies post-slim `TrimUnderBand` (`T4-C1` coincidence closure skipping `CopyObjects`, patching `x,z` in-place).
4. **Ayane COS. 9 (`vay_sk_d c0`) — Retail kind-2 skirt (`as1_v2`) with bind-derived `8 mm` back-underwear hip clearance:**
   - Enables `gen_cloth` (`vay_sk_d` in `gencloth::kGenerated` + `kDonorProperty`), `soft_hem` (`0.05`), `skirt_k1`, and `unstick_cloth` on `vay_sk_d c0` at `>= Level::kX042` before T1 + `slim::AddCopies`.
   - Runs **after** `slim::AddCopies`.
   - Reads `chrtwo.afs` `#122/#123` (`aya03.{tpr,cat}`) at convert time.
   - Extracts 6 slit pairs from the hem boundary loop and builds `6×18` closed-loop strands (+1 spare row, 1-or-2 members/node), computes `aya_row_map`, fits 4 shapes (`E136` cover/floor + fixed-point `reset_inactive_ay`), fits 5th hip shape with bind-derived per-vertex seat depth hinge (`>= 8 mm` back underwear clearance on `y < -15 mm`, `emin >= 1.05 mm` outside bind skirt edges, `front <= 0`), encodes kind-2 sheet at `.cat +8`, disables `MULTI_CLOTH`, leaves `.tpr` untouched.
5. **Re-pinning, crossplay parity, & end-to-end verification:**
   - `kConverterWord = "proto-3b"`, `Level::kX042`, all 58 `kSuits[]` sizes/SHA-1s pinned to `oracle_042`, `BytesNeeded` & `README.md` updated.
   - Windows + WSL Linux 58/58 bit-identical crossplay parity (`suitconv_fixes_posix_test`), zero FMA / zero CRT libm (`suitconv_fp_scan.py`).
   - Release build, fresh `proto-3b` re-import, 58-suit + `kasAA..DA` + `cri05` load tour, GekkoNet netplay rollback checks (`kSame`/`kMixed`/`kNone`/`vanilla_same`).

### Explicitly Out of Scope
- Merging to `0.4.23`/`0.4.24`/`main`, pushing to remotes, creating releases, or modifying the user's real `Documents\dead_or_alive_4` play folder.
- Modifying `Kasumi suit fixes test`, `wt-041-rel`, `sdk-041`, `doax2_work/physics_spike/scripts/`, or `doax2_work/oracle_041/scripts_snapshot/`.
- Kyoto in Bloom / dinosaur stage water reflections (pre-existing retail engine behavior).

---

## 2. Global Constraints

1. **Zero game bytes in repo:** No DOA4/DOAX2 game bytes or game-derived parameter tables in any source or test file. Every sheet field, reference shape, coefficient, and collider is computed at convert time from verified DOA4 (`chrtwo.afs` `#94/#95/#122/#123/#125`) + DOAX2 inputs.
2. **Strict cross-platform IEEE-754 determinism:** Every new converter TU must be in `DOA4_SUITCONV_SOURCES` (`CMakeLists.txt`), `#include "doa4_suitconv_fp.h"` first, run under `num::RunUnderConvertEnv` (`MXCSR 0x1F80` / `FPCR 0`), emit **0 FMA instructions** and **0 CRT libm transcendental calls** (`suitconv_fp_scan.py` clean), and produce **58/58 bit-identical** `.tpr`/`.cat` outputs across MSVC x64 and WSL Linux GCC/Clang.
3. **Stage 1 (`Level::kX041`) compatibility preserved:** Keep `Level::kX041` selectable in `ConvertSuit` so Stage 1 unit tests remain valid; `ImportJob` runs `Level::kX042` (`proto-3b`).
4. **Vanilla lobby checksum invariance:** `suits_checksum_` and vanilla lobby compatibility (including Kasumi `0xB00000` `kasumi_split_override`) must remain 100% preserved.
5. **Commit hygiene:** Author `Dwreck <91009554+dwreckgg@users.noreply.github.com>`, commit message via `git commit -F <file>`, no AI attribution lines.
6. **Process safety:** Verify `Get-Process -Name dead_or_alive_4` is empty before any automated game capture/tour/netplay launch; all automated launches muted and headless/minimized.

---

## 3. Convert-Time DOA4 Input Additions (`kGameInputs[]`)

| Archive | Entry | Stem | Size (B) | SHA-1 | Consumer |
|---|---:|---|---:|---|---|
| `chrtwo.afs` | `94` | `lei02.tpr` | `11,364,352` | `793a96fe9b9b76fc7ed11b8480427812caae9214` | Lei `rs5` |
| `chrtwo.afs` | `95` | `lei02.cat` | `864,912` | `a75efa65c50513940df28f6949510e40f75e3dd2` | Lei `rs5` |
| `chrtwo.afs` | `125` | `aya04.cat` | `694,112` | `259ef60239cbc62935bcde7670a6ec989f2d7bae` | Lei `rs5` coeffs |
| `chrtwo.afs` | `122` | `aya03.tpr` | `6,715,392` | `c5513f2a9e6ce0ea262b0559d289f8ac76953a67` | Ayane `as1_v2` |
| `chrtwo.afs` | `123` | `aya03.cat` | `730,448` | `b29d7afe686119360b2951add892f4c5ded7bced` | Ayane `as1_v2` |

---

## 4. Pipeline Order in `RunConvert` (`Level::kX042`)

```
ConvertSuit core (parts, neck, head_fit, objects, bust, bust_cover, sink, cloth/gencloth/k1/unstick, hands)
  ├─ [vco_sk_c c0 @ kX042] sarong::TuckBikiniUnderSarong (on bo.objects before WriteTpr)
  ├─ WriteTpr / WriteCat
  ├─ [vco_sk_c c0 @ kX042] sarong::ApplyHelenaStyle (clean un-S2F'd MULTI_CLOTH colliders + full bounds)
  ├─ T1 wrist::TwistPass
  ├─ slim::AddCopies (all 58 suits, hardened with PR #31 fixes)
  ├─ [vle_sk_h c0 @ kX042] leisheet::Apply (kind-2 sheet + 6th hip shape + TrimUnderBand)
  └─ [vay_sk_d c0 @ kX042] ayanesheet::Apply (kind-2 sheet + 5th hip shape v2)
```

---

## 5. Module Decomposition

| File | Responsibility |
|---|---|
| `src/doa4_suitconv_slim*.{h,cpp}`, `src/doa4_extras_copies.{h,cpp}`, `src/dead_or_alive_4_app.h`, `src/doa4_menu.cpp` | PR #31 slim hardening + Christie `cri05` extras copies |
| `src/doa4_suitconv_num.{h,cpp}` | Add deterministic `NpInterpPeriodic360`, `NpMedian1D`, `PyFloorMod`, `Hypot` |
| `src/doa4_suitconv_sarong.{h,cpp}` | Add `TuckBikiniUnderSarong` and `ApplyHelenaStyle` for Kokoro `k2_helena_v2` |
| `src/doa4_suitconv_sheet.{h,cpp}` | Shared kind-2 sheet codec, geometry/standoff/ray helpers, Gao-Han Nelder-Mead, Xenos tiled DXT1 decoder |
| `src/doa4_suitconv_leisheet.{h,cpp}` | Lei Fang COS. 10 `rs5` pipeline + post-slim `TrimUnderBand` |
| `src/doa4_suitconv_ayanesheet.{h,cpp}` | Ayane COS. 9 `as1_v2` pipeline with 8 mm back-underwear hip fit |
| `src/doa4_suitconv_gencloth.cpp`, `src/doa4_suitconv_recipe.{h,cpp}`, `src/doa4_suitconv_job.{h,cpp}`, `src/doa4_suitconv.cpp` | `Level::kX042` (`proto-3b`), `vay_sk_d` gencloth entry, 5 new `chrtwo.afs` refs, wiring, 58-suit oracle pins |
