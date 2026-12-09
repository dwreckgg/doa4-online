# DOAX2 Full Exclusive Swimsuit Set (346 Swimsuits in 112 Design Slots, `Level::kX044`, `proto-4a`) Design

**Date:** 2026-12-09
**Branch / Worktree:** `doax2-all-346` in `C:\Users\fsop1\doa4\wt-x346` (branched from `x2conv-041` @ `28c092d4`, keeping `wt-x041` cleanly paused while inheriting Stage 2 cloth fixes, `CopyMode::kSlimV2` seamless reflections, and Kyoto in Bloom water reflections)
**Goal:** Expand DOA4 Online's built-in deterministic DOAX2 importer from **58** to **346** swimsuits so every one of the 9 DOA4 girls can wear all of her originally exclusive DOAX2 swimsuits (every unused design and every colour variant), **grouped into 1 COS slot per swimsuit design with an interactive colour-variant sub-list** (matching DOA2U hairstyles/glasses) and **full colour-variation rolling in Random Select** (both per-character `RANDOM` costume slot and Random Character `?`), with full physics (bust, cloth/skirts, dangling kind-1 chains, waist, hands, neck/wrist/head fixes, seamless reflections/shadows) and full online play support (both DOA Online `rpo::catalog` v2 and Direct-IP GekkoNet).

---

## 1. Scope & Exact Catalogue Breakdown

### Included (346 Total Swimsuit Colour Variants → 112 Design COS Slots)
1. **58 existing picks preserved in disc/file coverage** (all 51 owner picks + all 7 pre-existing cross-girl picks kept):
   - 7 cross-girl picks kept as single-colour (`R = 1`) swimsuit designs on those girls: `vks_wi_b c0` (Hitomi), `vhe_on_c c0` & `vhe_on_l c0` (Kokoro), `vls_on_b c1` (Tina), `vle_hn_a c0` (Kasumi), `vay_wi_c c1` (Lisa), `vtn_on_m c1` (Christie).
   - Multi-colour designs that previously had 2–3 separate COS slots among the 58 picks (`vks_ch_d`, `vht_on_e`, `vco_ch_f`, `vhe_cm_a`, `vls_tk_a`, `vle_sh_b`) merge cleanly into their design's single COS slot alongside all remaining colours of that design.
2. **288 missing original-owner variants appended** (covering all 105 DOAX2 designs / 339 exclusive owner variants across the 9 girls):
   - **104 remaining colourways** of the 50 already-imported designs (inheriting the proven physics/fix recipe of each design's existing colourway, adjusted per owner girl where the existing pick was cross-girl).
   - **184 variants across 55 brand-new designs:**
     - **36 clean bikini / one-piece / cami / crop-top / Venus-chain designs (127 variants):** core bust, waist, hands, T1 wrist, `kSlimV2` reflections, plus kind-1 dangling chains (`port_chains`) where authored (ties, bows, fringe `vls_dl_n`, bead/chain Venus suits `vcr_vs_b`, `vls_vs_a`, `vls_vs_c`, bow-front `vht_ch_a`, etc.).
     - **13 authored-cloth (`MULTI_CLOTH`) designs (38 variants):**
       - 4 long phoenix qipaos (`vks_on_p`, `vcr_on_u`, `vhe_on_r`, `vtn_on_s`, 5 colours each, `s=2` — exact twins of `vle_on_i`),
       - 5 sailor school uniforms (`vks_sk_f`, `vcr_sk_l`, `vhe_sk_i`, `vht_sk_k`, `vtn_sk_j`, 2 colours each, `s=1` authored pleated skirt),
       - 3 five-copy authored-cloth suits (`vhe_sh_a` twin of `vtn_sh_c`, `vht_sp_g` mini skirt, `vle_tk_d` striped cami),
       - 1 special 4-sheet costume (`vco_cs_j`, 2 colours — fur-trim off-shoulder top + suede shorts + animal ears, `s=4`).
     - **6 non-`MULTI_CLOTH` skirt / dress / wrap designs (19 variants):** candidates for generated cloth (`gen_cloth`) or retail kind-2 sheet physics (same quality bar as Stage 2): `vht_hn_e`, `vht_sk_b`, `vht_sk_g` (tennis skirt), `vks_hn_d`, `vle_hn_f`, `vle_on_f`.

#### Per-Girl Totals (Grouped by Design)

| Girl (`charId`) | Existing Colours | Missing Owner Colours | Total Colours | Grouped Swimsuit COS Slots | Total Costumes (~retail + extras + suits) |
|---|---:|---:|---:|---:|---:|
| Ayane (`13`) | 3 | 38 | **41** | **12** (12 owner) | ~20 |
| Kokoro (`10`) | 8 | 38 | **46** | **14** (12 owner + 2 cross) | ~23 |
| Christie (`20`) | 7 | 31 | **38** | **12** (11 owner + 1 cross) | ~20 |
| Helena (`7`) | 7 | 32 | **39** | **12** (12 owner) | ~21 |
| Hitomi (`21`) | 6 | 31 | **37** | **13** (12 owner + 1 cross) | ~21 |
| Kasumi (`5`) | 7 | 35 | **42** | **13** (12 owner + 1 cross) | ~22 |
| Lei Fang (`12`) | 7 | 26 | **33** | **11** (11 owner) | ~19 |
| Lisa (`15`) | 6 | 22 | **28** | **12** (11 owner + 1 cross) | ~20 |
| Tina (`1`) | 7 | 35 | **42** | **13** (12 owner + 1 cross) | ~21 |
| **Total** | **58** | **288** | **346** | **112** (1–7 colours/slot) | All ~19–23/girl (vs 255 limit) |

### Explicitly Out of Scope
- Cross-girl sharing of the 288 new swimsuits (each girl receives only her own exclusive designs/variants, plus the 7 pre-existing cross-girl picks).
- Modifying `wt-x041` (`x2conv-041`), merging into `0.4.23`/`0.4.24`/`main`, pushing to remotes, creating releases, or touching the user's real `Documents\dead_or_alive_4` folder.
- Modifying `Kasumi suit fixes test`, `wt-041-rel`, `sdk-041`, `doax2_work/physics_spike/scripts/`, `doax2_work/oracle_041/`, or `doax2_work/oracle_042/`.

---

## 2. Global Constraints & Invariants

1. **Zero game bytes in repo:** No DOA4/DOAX2 game bytes or game-derived parameter tables in any source or test file. Every mesh, texture, cloth sheet, chain, collider, and shape is computed at convert time from verified DOAX2 disc + DOA4 retail archives.
2. **Strict IEEE-754 determinism & crossplay parity:** Every converter TU belongs to `DOA4_SUITCONV_SOURCES`, includes `doa4_suitconv_fp.h` first, executes under `num::RunUnderConvertEnv` (`MXCSR 0x1F80` / `FPCR 0`), emits **0 FMA instructions** and **0 CRT libm calls** (`suitconv_fp_scan.py`), and produces **346/346 bit-identical** `.tpr`/`.cat` outputs across Windows (`clang-cl` / MSVC) and WSL Linux (`g++`).
3. **Existing levels & 58-suit compatibility preserved:** `Level::kX041`, `Level::kX042`, and `Level::kX043` remain selectable in `ConvertSuit` for existing host/oracle tests; `Level::kX044` is introduced in Wave 1 and finalized with pinned 346/346 reference SHA-1s and `kConverterWord = "proto-4a"` in Wave 3.
4. **Zero `d4ro` server or `rpo_wire` changes:** Design-grouped colour slots reuse `rpo::catalog` v2's existing `(underwear=1, rows=R, default_row=0, identity)` fields verbatim (`R <= 7 <= 16`).
5. **Vanilla lobby checksum invariance:** `suits_checksum_` remains invariant across normal vs vanilla lobbies (including any character body split overrides).
6. **Process safety & commit hygiene:** Verify `Get-Process -Name dead_or_alive_4` is empty before any automated game launch; all automated runs muted and minimized/headless. Commit author `Dwreck <91009554+dwreckgg@users.noreply.github.com>`, commit messages via `-F <file>`, no AI attribution lines.

---

## 3. Architecture & Core Engineering Changes

### 3.1 Extra Block, >4 GiB `chrone.afs` & `MarkEmptySlots` Fix
- **File numbering (`src/doa4_suits_extra.h`, `src/doa4_suits_picks.h`):**
  - Keep rows `0..33` (retail empty slots) and rows `34..57` (extra files `1640..1687`, `chrone.afs` entries `73..120`) completely unchanged in their file numbers.
  - Append the 288 new owner rows as rows `58..345`, all `kAppend`, occupying extra files `1688..2263` (`chrone.afs` entries `121..696`).
  - Expand `doa4::suits::extra::kFiles` from `48` (24 extra suits) to `624` (312 extra suits: 24 existing + 288 new). Total `chrone.afs` entries = `73 + 624 = 697` (far below `afs::kCountLimit = 65536`; second file table = `624 × 4 = 2,496` bytes; grown `ptinfo` = `288 + 4 × 697 = 3,076` bytes per table).
  - Eliminate `O(N^2)` heap churn in `IsPick` (`src/doa4_suits_picks.h`) by matching against `picks::kRows` directly (or caching `PickSuits()` in a function-local `static const`).
- **>4 GiB `chrone.afs` safety (guest verified + host `MarkEmptySlots` fix):**
  - Converted size of all 346 suits is ~3.3–3.5 GiB; combined with retail `chrone.afs` (~349 MiB) and optional DOA2U/library outfits, the virtual `chrone.afs` overlay approaches or crosses **4 GiB** (`0x100000000` bytes).
  - **Guest CRI ADXF reader verified 64-bit safe:** `sub_829BB5D0` accumulates 2048-byte sector offsets; `recomp.135.cpp` widens to 64-bit (`extsw` + `rldicr`) for both `OVERLAPPED.Offset` and `OffsetHigh`; `sub_829BFA60` and `sub_8278F3E8` pass 64-bit `LARGE_INTEGER` to `__imp__NtReadFile`.
  - **Required host fix (`src/doa4_suits.cpp:349-380`, `MarkEmptySlots`):** Currently `MarkEmptySlots` wraps an active `afs::Overlay` in `OverlaySource` and calls `afs::ReadToc`, which reads the truncated 32-bit TOC offset (`uint32_t(entry_offsets_[i])`) written by `Overlay::Build`. Any 16-byte `0x77` placeholder past `0x100000000` (e.g., an unowned suit in a `kMixed` Direct-IP session or DOA Online library) would read from 4 GiB earlier, misclassify as `Slot::kHoldsData`, and crash on selection. Fix: when `overlays` has an entry for an archive, `MarkEmptySlots` bypasses `afs::ReadToc` and inspects `overlay->entry_count()`, `overlay->entry_offset(entry)` (`uint64_t`), `overlay->entry_size(entry)` (`uint64_t`), and `overlay->Read(offset, bytes, 16)` directly. Add a dedicated host unit test verifying `MarkEmptySlots` classifies a 16-byte `0x77` placeholder at `offset >= 0x100000000` as `Slot::kEmpty`.

### 3.2 Pure Per-Suit Cross-Girl Collision Resolution (7 Shared `(design, colour)` Pairs)
Because the 7 pre-existing cross-girl picks remain on their assigned girls while their original DOAX2 owners also receive them, 7 `(design, colour)` pairs appear on **two** characters:

| Design & Colour | Existing Cross-Girl Pick (Row `0..57`) | Appended Original Owner (Row `58..345`) |
|---|---|---|
| `vks_wi_b c0` | Hitomi (`21`) — `vks_wi_b_0.{tpr,cat}` | Kasumi (`5`) — `vks_wi_b_0_vks.{tpr,cat}` |
| `vhe_on_c c0` | Kokoro (`10`) — `vhe_on_c_0.{tpr,cat}` | Helena (`7`) — `vhe_on_c_0_vhe.{tpr,cat}` |
| `vhe_on_l c0` | Kokoro (`10`) — `vhe_on_l_0.{tpr,cat}` | Helena (`7`) — `vhe_on_l_0_vhe.{tpr,cat}` |
| `vls_on_b c1` | Tina (`1`) — `vls_on_b_1.{tpr,cat}` | Lisa (`15`) — `vls_on_b_1_vls.{tpr,cat}` |
| `vle_hn_a c0` | Kasumi (`5`) — `vle_hn_a_0.{tpr,cat}` | Lei Fang (`12`) — `vle_hn_a_0_vle.{tpr,cat}` |
| `vay_wi_c c1` | Lisa (`15`) — `vay_wi_c_1.{tpr,cat}` | Ayane (`13`) — `vay_wi_c_1_vay.{tpr,cat}` |
| `vtn_on_m c1` | Christie (`20`) — `vtn_on_m_1.{tpr,cat}` | Tina (`1`) — `vtn_on_m_1_vtn.{tpr,cat}` |

Five concrete, batch-independent changes eliminate every collision without breaking any single-occurrence test or manifest parse:
1. **Filenames (`doa4_suits_picks.h` `PickSuits()` & `doa4_suitconv_job.cpp`):** Rows `0..57` and all 281 non-colliding new rows keep `<design>_<colour>.{tpr,cat}`. The 7 colliding owner rows use `<design>_<colour>_<girl>.{tpr,cat}` (stored via an optional `file_tag` suffix on `picks::Row`).
2. **Manifest duplicate check (`src/doa4_suits_manifest.cpp`):** Deduplicate suits by **`(character, design, colour)`** instead of global `s.Label()`, while keeping filename uniqueness and body file-number uniqueness global.
3. **Pure per-suit `Suit::Key()` (`src/doa4_suits_manifest.{h,cpp}`):**
   - Pure function of one `Suit` (never batch-dependent): returns `Label()` when `tpr.name == design + "_" + colour + ".tpr"`, else `Label() + " (" + tag + ")"` (e.g., `"vks_wi_b c0 (vks)"`) when `tpr.name` has a `_<tag>` suffix.
   - Used consistently for per-suit diagnostics, refusal keys, `doa4_suitconv_job.cpp` validation (`(character, design, colour)` via `FindGirl(hooks.suits[i].girl)->character`), and legacy ungrouped host tests.
4. **Converter fix lookup (`src/doa4_suitconv_recipe.{h,cpp}`):** `FixFor(const SuitRecipe& suit)` matches **`(girl, design, colour)`** instead of `(design, colour)`.
5. **Disc-entry deduplication (`src/doa4_suitconv_recipe.cpp`):** `DiscEntries()` holds each physical DOAX2 `(arc, index)` pair once (18 body entries + 339 unique suit `.tpr`/`.cat` pairs = 696 entries; `FindDisc` looks up by `(arc, index)`).

### 3.3 `SelectCopy` Deterministic Core-Joint Fallback (`src/doa4_suitconv_core.cpp`)
- **Problem verified on DOAX2 disc:** All 8 Type-C owner designs marked `nofit` in the old catalogue (`vco_ch_c`, `vco_dl_g`, `vco_sh_e`, `vht_ch_a`, `vht_hn_g`, `vht_sh_d`, `vle_hn_a` on Lei Fang, `vle_tk_d` — 31 variants total) have 37/39 or 38/40 skeleton joints matching the owner girl's nude body to `0.000000 m`. Only 2 symmetric accessory/spare nodes (~21.5–24.3 cm away) push the unweighted mean across all 39–40 nodes to `0.011–0.0125 m`, tripping `Assert(best.s < 0.005)`. *(Verified safe: `AccessoryIds` at `doa4_suitconv_core.cpp:553` uses `tol = 0.05` on the returned `only` set before `SuitToBodyIds`, cleanly routing the 2 ~21.5–24.3 cm outlier nodes to `accset`.)*
- **Deterministic fallback rule (strict IEEE-754 parity):**
  - Keep the existing `best.s < 0.005` + `second.s > 0.01` rule as the primary fast path (guarantees **zero change** on all 58 existing picks and all 47 other brand-new designs).
  - When `best.s >= 0.005`: for each copy `(r, ids)`, collect its per-node nearest-body distances `d` (asserting `!std::isnan(d)`), sort ascending, count `exact = count(d < 0.001)`, sum the smallest `K = min(30, ids.size())` distances with `num::PySum`, divide via `PyDiv(sum, double(K))`, and round with `num::PyRoundDigits(..., 6)` to obtain `core_s`.
  - Sort copies with `std::stable_sort` on `(core_s, r, ids)`. Accept the unique winner iff `core_best.core_s < 0.001`, `core_best.exact >= 30`, and `core_second.core_s > 0.01`.
  - Verified on all 7 brand-new `NOFIT` designs: `core_s = 0.000000`, `exact = 37..38`, `core_second = 0.01455..0.01544` (14.5× safety margin).

### 3.4 Modular Recipe Tables (`.inc`), Offline Discovery & Converter Extensions
- **FP-scan-safe modular recipe data (`.inc` headers):**
  - `tests/host/suitconv_fp_scan.py` rejects any `doa4_suitconv_*.obj`/`.o` with 0 disassembled instructions.
  - Keep `src/doa4_suitconv_recipe.cpp` as the single compiled TU, and include two cleanly separated generated data fragments:
    - `src/doa4_suitconv_recipe_disc.inc` (deduplicated `kDiscEntries[]` for 9 bodies + 339 unique suit pairs),
    - `src/doa4_suitconv_recipe_suits.inc` (346 `kSuits[]` + 346 `kSuitFixes[]` entries, zero game bytes).
- **Offline discovery pipeline (`doax2_work/scratch/`, not committed to repo):**
  - Scans every new suit against its owner girl's DOAX2 body + DOA4 reference model to deterministically discover `bust_down`/`bust_up`, T1 forearm layout (`kA`/`kB`), `wrist_w`, `holder_palette_ref`, `neck`, `head_fit`, `port_chains`, `hair_shapes` (all Lei Fang suits), `port_cloth` (13 authored `MULTI_CLOTH` designs), and converted `.tpr`/`.cat` sizes vs per-girl budgets.
- **Converter extensibility for Wave 1–3 discoveries:**
  - **Per-girl split overrides:** Generalize `kasumi_split_override` / `WriteKasumiSplit` (`doa4_costumes.{h,cpp}`, `doa4_suits.{h,cpp}`, `dead_or_alive_4_app.h`) to a per-girl split override table if Ayane (retail `0x900000`, largest new raw `.tpr` `vay_ch_g_c1` = 7.68 MiB) or any other girl exceeds her retail split budget, strictly preserving `kWholeTpr - split.tpr >= max_retail_head_tpr` and vanilla-lobby `suits_checksum_` invariance.
  - **Head/Neck enums & inputs:** Extend `HeadFit`, `NeckHead`, `FixDiscEntries`, `FixGameEntries`, and `ReadSuitInputs` (`doa4_suitconv_recipe.h`, `doa4_suitconv.cpp:864-894`) as needed for Wave 2 discoveries (e.g., Kokoro `vco_cs_j` animal ears).
  - **Multi-sheet cloth & chain bones:** Check `cloth_specs.size() <= 1` (`doa4_suitconv.cpp:454`), `objs.size() == 1` (`doa4_suitconv_cloth.cpp:286`), and `DoaxBone` (`doa4_suitconv_chains.cpp:67-70`) during Wave 1–2 discovery; extend cleanly if any new suit hits those asserts.

### 3.5 Design-Grouped Multi-Colour COS Slots, Second-List Colour Picker & Random Select

#### A. Grouping Rule (1 COS Slot per `(character, design)`, `R = 1..7` Colour Variants)
- All imported swimsuits belonging to the same `(character, design)` share **1 COS slot** (`var[c][cos] = R`, backed by `R` consecutive model records `[first_model .. first_model + R - 1]` where record `r` holds `{body_tpr[r], body_cat[r], part_tpr, part_cat}`).
- **Deterministic order:**
  - Designs per character appear in stable first-seen order from `doa4_suits_picks.h` (so existing designs appear first, followed by newly added designs alphabetically).
  - Colour variants inside each design are ordered by ascending DOAX2 colour index (`c0, c1, ...`, up to 7 colours; single-colour designs and cross-girl single-colour picks have `R = 1`).
- **Offline / Lobby / DOA Online path (`doa4_library.{h,cpp}`, `doa4_library_layout.cpp`):**
  - Add `bool colour_rows = false;` to `library::Outfit`.
  - When `colour_rows == true`: `underwear = 1`, `bodies.size() == R` (each colour's `.tpr`/`.cat`), and `parts.size() == R` (each row referencing the same shared retail head `PartRef::Kind::kRetail`, or `kNone` for Tina). Because `parts.size() == R`:
    - `dead_or_alive_4_app.h:4094` (`item.rows = e.outfit->parts.size()`),
    - `doa2u_select::DimsFromApply` (`{underwear = 1, rows = R}`),
    - `random_costume_slot::PolicyFromOutfit` (`PartsPolicy{PartsKind::kHairstyle, rows = R, underwear = 1, default_row = 0}`), and
    - `rpo::catalog` v2 (`Encode` / `Decode` / `ResolveEntry` — 112 entries × 25 B ≈ **2.8 KiB**, zero wire/server changes!)
    all work automatically!
  - `Layout::Order`, `Layout::TableRows`, `Layout::SplitRecords`, and `Layout::OutfitLine` handle `o.colour_rows`:
    - `Mixed(o)` returns `false` immediately when `o.colour_rows` is true (preventing spurious `no_part_numbers` 4-file allocation on non-Tina `kRetail` rows).
    - `Layout::Order` allocates `2 * R` body file numbers (`bodies[0..R-1]`) + `0` part file numbers; `Layout::TableRows` emits `R` records `{body_numbers[r], shared_part}` (instead of `U × R`).
    - `Layout::SplitRecords` uses `u_count = o.colour_rows ? 1u : std::max<size_t>(o.bodies.size(), 1)` so `row >= 1` stays in-bounds and never spuriously sets `without_part = true`.
    - `Layout::OutfitLine` prints `e.outfit->underwear` (`U1 R<R>`) rather than `e.outfit->bodies.size()`.
  - `library::Load` (`doa4_library.cpp`) validates all individual suits from `doax2_suits/manifest.txt`, then groups accepted suits sharing `(character, design)` (clamping/refusing groups exceeding `kMaxRows = 16` for hand-edited manifests so `rpo::catalog::Encode` never fails) into `CheckedOutfit`s with `colour_rows = true`, `source = "doax2_suits"`, `label = design`. Each group's 20-byte `Identity` hashes `"doa4-outfit-2\ncolour-rows\n"` + character + `R` + each colour's `(tpr_sha1, cat_sha1)` + head, guaranteeing unique identities across all costumes.
  - **Cross-girl `Extra::key` disambiguation:** For `colour_rows` (`doax2_suits`) outfits, `Layout::TableRows` sets `x.key = "doax2_suits/c" + std::to_string(character) + "/" + design` (including `character` so the 7 shared cross-girl designs never collide in `split_refused`, `ApplyExcept`, `applied.refused`, or `RefusedLabel`).
  - `Layout::Order` places `doax2_suits` outfits right after `doa2u` outfits (ahead of format-1 library costumes and other format-2 outfits), keeping all swimsuits contiguous per character.
  - `dead_or_alive_4_app.h:4005-4014, 4048-4059` (Extras tab swimsuit status & refusal logs) match grouped swimsuits by `(character, design)` and look up refusals by `"doax2_suits/c" + std::to_string(character) + "/" + design`.
- **Direct-IP GekkoNet match path (`dead_or_alive_4_app.h`, `doa4_costumes.cpp`):**
  - Group `table_suits` by `(character, design)` (exact same ordering rule) into `std::vector<costumes::Extra>` where each group has `records = [ {body_tpr[r], body_cat[r], part_tpr, part_cat} for r in 0..R-1 ]` (reusing rows `0..33`'s retail empty-slot file numbers and rows `34..345`'s extra block `1640..2263`, all appended as consecutive model records so `var[c][cos] = R`) and `key = "doax2_suits/c" + std::to_string(character) + "/" + design`.
  - Keep grouped swimsuit `Extra`s separate from `colour_labels` in `dead_or_alive_4_app.h:3494-3523` so post-`Apply` status checks `(character, design)` and logs swimsuits under `[doa4][SUITS]` rather than `[doa4][COLOURS]`.
  - Register `doa2u_select::SetOutfits` and `random_costume_slot::SetLocalPolicies` in match processes too (when `any_applied` / suits active), and enable the 13-row scrolling select window + digit-cell labels (`SetUpLabels(..., /*select_window=*/true)`) in Direct-IP match processes. Pass an explicit `bool random_slot` flag to `InstallSelectWindow(ink, random_slot)` (`true` in `InstallLobbyCostumes` when `!np::Online()`, `false` in `InstallSuitsAndColours`) read by both `RandomCostumeSlotEnabled()` and `doa4_select_drawer.cpp:128`, so Direct-IP record/replay runs (`Mode::kRecord`/`Mode::kReplay`) never accidentally enable the `RANDOM` costume slot.

#### B. Interactive Second-List Colour Selection UI
- **Main Character Select (Offline, DOA Online Shared Select, AND Direct-IP):**
  - Hovering a multi-colour swimsuit previews Colour 1 (`r = 0`).
  - Pressing `A` / `X` / `Y` / `Start` on any swimsuit with `R > 1` opens the **second list** right in the costume window (`doa4_doa2u_select::OnSelect` + `select_window::ListWindow`).
  - Scrolling Up/Down through rows `1..R` updates the **live 3D fighter preview in real time** (`PreviewSubstitute`) to show each colourway.
  - Pressing `A` confirms the highlighted colour (`variant = r`, matching `doa4_doa2u_select::OnOpenList`'s pinned contract); pressing `B` / `Back` closes the second list and returns to the COS list at the same slot.
  - Single-colour designs (`R == 1`) confirm immediately with no second list.
- **In-Room Quick Picker (`doa4_quick_picker`):**
  - Pressing confirm on a multi-colour swimsuit opens the sub-picker (`COLOR 1/R` or `STYLE 1/R`), cycling colours with Left/Right/Up/Down and confirming or backing out identically to DOA2U styles.
- **DOA Online Remote Shared Select:**
  - `SetRemoteDimsProvider` reads `{1, entry.rows}` from the remote player's `MemberCatalogCopy`, so Host and Spectators automatically see the second list open and receive the chosen colour variant `r` in Packet 23. Clients without the new import safely fall back to COS. 1 on missing identities.

#### C. Random Select (COS-Slot First, Then Uniform Random Colour)
- **Per-Character `RANDOM` Costume Slot (`doa4_random_costume_slot.cpp` — Offline Versus + Fight Again, Training, Survival, Time Attack, DOA Online Shared Select, Mode 3, In-Room Quick Picker):**
  - Rolls COS slot uniformly (`0 .. actual_count - 1`) — giving every retail costume and every swimsuit design equal first-roll weight (~35–40% retail, ~60–65% swimsuits, matching Kasumi/Lei Fang/DOA2U hairstyle weighting).
  - Whenever the rolled COS slot is a multi-colour swimsuit (`rows > 1`, `PartsKind::kHairstyle`), rolls `row = UniformBelow(rows, draw31)` uniformly across all `R` colour variants (`variant = row`), so every colour variation is fair game to roll on its own.
- **Random Character (`?` grid cell — `sub_82526B78` @ `0x82523604`, Mode 3 `sub_82523638` @ `0x82525914`, & quick picker `sub_8253A590`):**
  - **Main Select & DOA Online Shared Select (`sub_82526B78` when `lr == 0x82523604`):** `sub_82523120` Pass 2 exclusively resolves Random Character (`?`) slots via `sub_82526B78` at `lr == 0x82523604` with `r5 = 0` (fixed picks and pre-resolved `0xFE` slots use `lr == 0x825231DC` and are never touched). Rolling `variant = UniformBelow(rows, rng)` directly inside `sub_82526B78` at `lr == 0x82523604` (before `ResolveRemoteCostume` / `OwnerCanonicalModelForCostume` / `__imp__sub_82526B78`) guarantees both `tls_shared_owner_models` / Packet 23 and `MatchCustomSync` carry the rolled colour variant! Uses `peer_cat` + `PolicyFromRemoteCatalogEntry` for remote room slots, `Variant0Model` + `LocalPolicyOf` for local/offline/Direct-IP slots; RNG = `gate::HostDraw31` under `gate::RetailOnly()`, else `sub_824061A0` (saving/restoring `PPCContext` + `_mm_getcsr()`).
  - **DOA Online Mode 3 (`sub_82523638` at `lr == 0x82525914`, `doa4_suits_hooks.cpp:1024-1037`):** Replace hardcoded `ctx.r5.u64 = 0` with `Variant0Model` + `LocalPolicyOf` + `UniformBelow(rows, draw)` for multi-colour swimsuits (`rows > 1`, `PartsKind::kHairstyle`).
  - **In-Room Quick Picker (`sub_8253A590`, `doa4_suits_hooks.cpp:1406`):** After the duplicate-costume bump, roll `variant` via `Variant0Model` + `LocalPolicyOf` + `UniformBelow(rows, gate::HostDraw31)` when the rolled costume has `rows > 1` and `PartsKind::kHairstyle`.
  - *(In Direct-IP `kMixed` sessions, `sub_825211D0` already excludes swimsuits from Random Character via `SuitsOff`, keeping peers synchronized.)*

### 3.6 Import Job & Startup Swap (`src/doa4_suitconv_job.cpp`)
- Update `impl->io.reserve(64)` → `impl->io.reserve(std::max<size_t>(64, workers + 4))`.
- Raise default worker cap (`workers == 0`) from `std::clamp(hw - 1, 1, 4)` to `std::clamp(hw - 1, 1, 8)` (~90 s full import on 8+ core CPUs).
- `BytesNeeded()` and Setup UI disk-space display scale automatically from `Suits()` (~3.4–3.6 GiB + 64 MiB reserve; 346-line manifest is ~56 KiB << `kManifestLimit = 1 MiB`).
- One-time post-import restart `CompletePendingSwap` SHA-1 verification of `doax2_suits.new` runs synchronously once (~3–6 s on SSD) and does not affect subsequent startups.

---

## 4. Three-Wave Rollout Plan (Approach 1)

All three waves land sequentially on branch `doax2-all-346` (single re-import for players at the end):

### Wave 1 — Infrastructure + Design-Grouped Colour Slots + `SelectCopy` + 104 Colourways + 36 Clean Designs (58 → 289 colours)
1. Implement core infrastructure & fixes:
   - `doa4_suits_extra.h` (`kFiles = 624`), `doa4_suits.cpp` (`MarkEmptySlots` direct-overlay >4 GiB path), `doa4_suits_manifest.{h,cpp}` (per-character dedup + pure per-suit `Suit::Key()`), `doa4_suits_picks.h` (7 colliding `file_tag` stems + fast `IsPick`).
   - Design-grouped colour COS slots (`library::Outfit::colour_rows`, `doa4_library.cpp` grouping, `doa4_library_layout.cpp` `colour_rows` allocation/records, Direct-IP `Extra::records` grouping + `doa2u_select::SetOutfits` + 13-row select window/digit labels, Random Character `?` variant rolling in `sub_82523120` & `sub_8253A590`).
   - `doa4_suitconv_core.cpp` (`SelectCopy` deterministic core-joint fallback), `doa4_suitconv_recipe.{h,cpp}` + `.inc` split + `(girl, design, colour)` `FixFor` + deduplicated `DiscEntries()`, `doa4_suitconv_job.cpp` (`io.reserve`, 8-thread default cap, `(character, design, colour)` validation), `Level::kX044`, and any needed per-girl split override.
2. Run offline discovery for the **104 remaining colourways** + **36 clean designs** (231 new variants):
   - Calibrate bust strengths, T1 layout, wrist/neck/head fixes, Lei Fang hair shapes, and kind-1 dangling chains (`vls_dl_n` fringe, `vht_ch_a` bows, `vcr_vs_b`/`vls_vs_a`/`vls_vs_c` Venus chains, ribbon ties).
   - Verify all 289 convert cleanly, pass per-girl budgets, emit 0 FMA / 0 CRT libm, and achieve **289/289 Windows + WSL Linux bit-identical SHA-1 parity**.
3. Update & pass all host test suites (including >4 GiB `MarkEmptySlots`, 7-collision disambiguation, `colour_rows` `Layout`/`Identity`/`rpo::catalog` v2, second-list colour selection, Random Costume & Random Character colour rolling, `SelectCopy` core-joint, and updated `costumes_host_test` / `suits_*` / `suitconv_*` tests) + in-game spot check of grouped colour picker, Random Costume, and representative new designs.

### Wave 2 — 13 Authored-Cloth (`MULTI_CLOTH`) Designs (289 → 327 colours)
1. **4 Long Phoenix Qipaos (20 variants):** `vks_on_p`, `vcr_on_u`, `vhe_on_r`, `vtn_on_s` — enable `port_cloth`, `fit_leg_colliders`, `unstick_cloth`, `back_margin`/`sink_hamstrings` modeled directly on `vle_on_i c2`, tuned per girl's leg/hip geometry.
2. **5 Sailor School Uniforms (10 variants):** `vks_sk_f`, `vcr_sk_l`, `vhe_sk_i`, `vht_sk_k`, `vtn_sk_j` — enable `port_cloth` on their authored pleated skirt `MULTI_CLOTH`, verify waist/hip/thigh colliders + underwear clearance + bust cover under crop top.
3. **3 Five-Copy Authored-Cloth Suits (9 variants):** `vhe_sh_a` (twin of `vtn_sh_c`), `vht_sp_g` (tube top + green mini skirt), `vle_tk_d` (striped cami + navy bottom) — enable `port_cloth` + colliders + bust/hem checks.
4. **1 Special 4-Sheet Costume (2 variants):** `vco_cs_j` (Kokoro fur-trim off-shoulder top + suede shorts + animal ears) — verify all 4 authored cloth sheets (extending `cloth_specs`/`objs` limits if needed), animal-ear head/neck attachment (`HeadFit` / `chain_head_on_neck`), and `kSlimV2` reflection copy.
5. Verify **327/327** Windows + WSL Linux parity, 0 FMA / 0 CRT libm, and in-game motion/visual check across all 13 designs (idle, run, back-dash, crouch, kick).

### Wave 3 — 6 Non-`MULTI_CLOTH` Skirt/Dress/Wrap Designs + Full Online & Release QA (327 → 346 colours)
1. Inspect mesh topology & CAT structure of the 6 non-MC skirt/dress/wrap designs (19 variants):
   - `vht_hn_e` (blue hibiscus halter + white denim mini skirt),
   - `vht_sk_b` (orange halter crop top + grey mini skirt),
   - `vht_sk_g` (blue polo shirt + white pleated tennis skirt — check kind-1 pleat chains vs kind-2 cloth),
   - `vks_hn_d` (lilac ruffle halter + sheer mini wrap),
   - `vle_hn_f` (white halter + denim mini skirt),
   - `vle_on_f` (floral strapless mini dress).
2. Wire cloth physics for each (generalizing `gen_cloth` / `soft_hem` / `skirt_k1` / retail kind-2 sheet / bust cover / bikini tuck as appropriate for each garment's hem, slit, and length), keeping **zero game bytes in repo** (reusing verified DOA4 retail donors where needed).
3. Finalize `Level::kX044`, set `kConverterWord = "proto-4a"`, pin all **346/346** output sizes & SHA-1s across Windows and WSL Linux, update `README.md` / docs.
4. Full end-to-end Release verification:
   - Fresh 346-suit import from DOAX2 disc (~90 s on 8 threads),
   - All host test suites + `suitconv_fp_scan.py` (0 FMA / 0 CRT libm) + WSL Linux `suitconv_fixes_posix_test` (346/346 bit-identical),
   - Live Release in-game verification: grouped COS slots (~11–14/girl), second-list live 3D colour preview & confirm/back, Random Costume & Random Character rolling across all colour variants, last `chrone.afs` entries past 4 GiB, Kyoto in Bloom water reflections + glass reflections,
   - Online play verification: `rpo::catalog` v2 encode/decode/cross-client test with 112 grouped swimsuit entries (~2.8 KiB) + DOA2U outfits, AND Direct-IP GekkoNet lockstep check (`kSame`, `kMixed`, `kNone`, `vanilla_same`) with grouped colour picker + 13-row select window active (and `random_slot = false`).

---

## 5. Verification Strategy

| Check | Scope | Pass Criteria |
|---|---|---|
| Existing + new host test suites | `afs_overlay`, `suits_manifest`, `suits`, `costumes`, `library`, `doa2u_select`, `random_costume_slot`, `quick_picker`, `rpo_catalog`, `suitconv_inputs`, `suitconv_job`, `suitconv_convert`, `suitconv_fixes`, `suitconv_slim`, `suits_import_flow` | 100% pass, including >4 GiB `Overlay` + `MarkEmptySlots`, pure per-suit 7-collision disambiguation, `colour_rows` grouping & `Identity`, second-list colour picker, Random Costume + Random Character colour rolling, `SelectCopy` core-joint determinism, and 112-entry `rpo::catalog` v2 (~2.8 KiB) |
| FP & cross-platform determinism | `suitconv_fp_scan.py` + WSL Linux `g++` `suitconv_fixes_posix_test` | 0 FMA, 0 CRT libm calls across all converter objects; **346/346** bit-identical `.tpr` & `.cat` SHA-1s Windows vs Linux |
| Budgets & vanilla invariance | All 346 converted suits | Every suit <= character `budget_tpr` / `budget_cat`; `suits_checksum_` identical in normal vs vanilla lobby |
| In-game visual & physics QA | Release build + fresh `proto-4a` import | All 346 colours load cleanly across 112 COS slots; live 3D colour preview works on second list; Random Costume & Random Character roll all colours; Wave 2 & Wave 3 skirts/qipaos/sailor uniforms/ears verified in idle, run, back-dash, crouch, kick, and glass/Kyoto water reflections |
| Online play | `rpo::catalog` v2 + Direct-IP GekkoNet | Zero desyncs across `kSame`/`kMixed`/`kNone`/`vanilla_same`; 112 grouped swimsuit entries (~2.8 KiB) + DOA2U catalog fits cleanly under 32 KiB with zero `d4ro` server changes |
