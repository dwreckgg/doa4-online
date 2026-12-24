# DOAX2 Swimsuit Accessories (Head, Eyes, Feet) — Design Specification

**Date:** 2026-12-14
**Target branch:** `0.4.31-doax2-346` (`wt-0431-x346`, extending the 346-suit DOAX2 system)
**Status:** Approved (2026-12-14)

---

## 1. Intent & Why

The `0.4.31-doax2-346` branch brings all 346 DOAX2 swimsuits into DOA4 with a 2-level select flow (Costume → Suit Color). Players want to complete the DOAX2 look by equipping DOAX2 **Head**, **Eye**, and **Foot** accessories on top of any DOAX2 swimsuit—picking both accessory design and color right inside the character-select flow, seeing them live on the fighter, and having hats and glasses knock off mid-fight just like DOA4's native hats and sunglasses.

Because combining 346 suits with 134 accessories across 3 independent slots creates tens of thousands of combinations per suit, accessories must be stored modularly (minimal disk footprint) and composed onto the selected swimsuit at load time, while preserving DOA4's native rendering, knock-off physics, and rollback determinism.

---

## 2. Goals, Non-Goals, and Anti-Goals

### Goals
- **Modular accessory storage (~45–50 MB on disk):** Import all 134 wearable Head (`acc_hea_`, 81), Eye/Face (`acc_fac_`, 35), and Foot/Ankle (`acc_ank_`, 18) accessories once from DOAX2's `itm.afs`, halving accessory texture resolution during import so all 3 equipped slots together add only ~1.0–1.5 MB to a fighter's `.tpr`.
- **Level 3 accessory picker in costume select:** After selecting a DOAX2 swimsuit and its color (or directly after selecting a 1-color DOAX2 swimsuit), open a 3-row menu in the `COS. 1 / 2 / 3` positions labeled **HEAD**, **EYES**, and **FEET**, with blinking `< >` arrows on the active row, Left/Right scrolling over base designs (~34 Head / ~14 Eyes / ~11 Feet), in-place color cycling without leaving Level 3, live 3D character preview, and **A** on any row confirming and proceeding.
- **Authentic DOA4 knock-off physics:** Glasses (`EYES`) and hats/headpieces (`HEAD`) detach and fly off on hard or repeated hits using DOA4's native `.cat` `type-0` detachable-accessory mechanic (matching retail costumes such as Tina's `tin00.cat` hat + sunglasses).
- **Per-fighter `.tpr` budget bump:** Raise the per-fighter `.tpr` budget ceiling (~2 MB headroom across all 9 girls) so even the heaviest `x346` suits (e.g., Kokoro's 12.62 MB suit) comfortably fit 3 equipped accessories in both 1v1 and 4-fighter Tag.
- **Phased delivery with Online/Netplay built into the data model:**
  - **Phase 1 (Offline):** Full import pipeline, runtime splicer, budget bump, Level 3 UI, live preview, knock-off physics, and offline playable modes (Local VS, Sparring, Arcade, Time Attack, Survival, Tag, Team Battle). Native DOA4 Replay Theater (`.rpl`) persistence is deferred (saved `.rpl` replays play back bare-suit).
  - **Phase 2 (DOA ONLINE Rooms):** Sync the 3-byte per-fighter accessory selection across DOA ONLINE lobbies (`src/retail/rpo_*`), shared select, and Quick Picker (`doa4_quick_picker`) with per-match graceful fallback to `None` when any active fighter or spectator simulating a match lacks the accessory pack.

### Non-Goals
- Wrist/nail accessories (`acc_wri_`, 42 items) — out of scope for now (data model leaves room to add later).
- Accessories on non-DOAX2 costumes (retail DOA4, DOA2U, DOA3, colour-generator costumes).
- Native DOA4 Replay Theater (`.rpl`) accessory persistence in Phase 1.
- Legacy Direct-IP (`src/net/np_*` / `ProcessKind::kMatch` / `np_wire::Hello`) accessory sync in Phase 2 (focus is DOA ONLINE rooms).
- Changing DOA4's existing opposing-team duplicate/mirror-color block (`sub_825267D0`).
- Pre-baking swimsuit × accessory combinations on disk.
- Custom non-native rigid-body physics or custom fight-time accessory draw hooks.

### Anti-Goals
- **Breaking rollback determinism or netplay parity:** Any runtime composition or knock-off state that causes peer divergence is a failure.
- **Corrupting existing suit selections or mirror-color rules:** When all 3 accessory slots are `None`, DOAX2 swimsuits must behave identically to `0.4.31-doax2-346` today with zero extra overhead.
- **Sluggish 81-click flat scrolling:** Players must not have to tap 81 times to browse head designs; grouping by base design with in-place color cycling is mandatory.

---

## 3. Constraints & Codebase Grounding

### DOAX2 Source Assets (`itm.afs`)
Measured directly from retail `itm.afs` (964 entries, 352 wearable `acc_*` files):
- `acc_hea_` (Head): **81 pairs** (`109.33 MB` `.tpr` + `0.12 MB` `.cat`, avg `1.35 MB`, max `2.00 MB`) → **~34 base designs** (1–9 color variants each). Every `.cat` is 1,548 bytes with `phys_off == 0` (rigid head-bone attachment, zero DOAX2 cloth).
- `acc_fac_` (Eye/Face): **35 pairs** (`42.24 MB` `.tpr` + `0.05 MB` `.cat`, avg `1.21 MB`, max `1.95 MB`) → **~14 base designs** (1–3 color variants each). Every `.cat` is 1,548 bytes, rigid head-bone attachment.
- `acc_ank_` (Foot/Ankle): **18 pairs** (`30.20 MB` `.tpr` + `0.04 MB` `.cat`, avg `1.68 MB`, max `1.93 MB`) → **~11 base designs** (1–3 color variants each). Every `.cat` is 2,268 bytes, rigid left/right ankle/foot attachment.
- **Halving texture resolution** (2× per axis / dropping top mip) reduces total disk footprint from ~182 MB to **~45–50 MB**, and runtime worst-case 3-slot payload from ~5.9 MB to **~1.0–1.5 MB** per fighter.

### DOA4 Per-Girl `.tpr` Budgets (`src/doa4_suitconv_recipe.cpp`)
Current `kGirls` ceilings vs. heaviest `x346` suits:
- Kokoro (`vco`): max `12.62 MB` / `12.69 MB` budget (**0.06 MB** headroom)
- Christie (`vcr`): max `13.60 MB` / `14.00 MB` (**0.40 MB** headroom)
- Kasumi (`vks`): max `13.54 MB` / `14.00 MB` (**0.46 MB** headroom)
- Ayane (`vay`): max `9.40 MB` / `10.00 MB` (**0.60 MB** headroom)
- Lei Fang (`vle`): max `13.32 MB` / `14.00 MB` (**0.68 MB** headroom)
- Lisa (`vls`), Helena (`vhe`), Hitomi (`vht`), Tina (`vtn`): `2.09`–`3.99 MB` headroom.

A **+2 MB** per-fighter `.tpr` ceiling bump (verified against DOA4's guest fighter loader allocator in 4-fighter Tag) gives every girl safe headroom even on her largest suit with all 3 accessories equipped.

### DOA4 Native Systems We Build On
- **2-level select state machine:** `src/doa4_doa2u_select.{h,cpp}` + `src/doa4_doa2u_hooks.cpp` + `src/doa4_select_drawer.cpp` (already handles Level 1 Costume → Level 2 Suit Color, mirror-variant tracking, cursor memory, and preview reloads).
- **Select-screen UI rendering:** Sheet 6 (`src/doa4_suits_labels.{h,cpp}`) has no runtime font; `src/doa4_costume_filter_overlay.cpp` already renders DOA4-styled metallic plates, tracked text, and blinking elements via ImGui aligned to select-screen coordinates.
- **Virtual AFS serving:** `src/doa4_afs_overlay.{h,cpp}` already intercepts guest archive reads and serves host-backed `.tpr`/`.cat` streams (`MemorySource` / `FileSource`).
- **Native knock-off accessories:** DOA4's `.cat` physics table supports multiple native `type-0` detachable accessory descriptors per costume (confirmed in retail `tin00.cat`, which has two simultaneous `type-0` descriptors for Tina's cowboy hat and sunglasses). DOA4's own engine handles hit thresholds, detachment velocity, spinning/floor bounce, visibility state (`state == 3` when knocked off), round-reset re-attachment, and rollback state.
- **Head-bone attachment across all 9 girls:** Although 8 girls use separate DOA4 head parts (`509/510`, etc.) while Tina carries her head in the body `.tpr`, DOA4 merges body + head skeletons at runtime—body `.tpr` objects bound to the head bone channel (the same mechanism already used by `x346` animal-ears suits like `vks_cs_a`, `vay_cs_b`, `vco_cs_i`) follow the head cleanly for all 9 girls.

---

## 4. Approaches Considered

### Approach 1: On-the-Fly `.tpr` + `.cat` Splice into DOA4's Native Costume Loader *(Selected)*
- **How it works:** Pre-convert the 134 accessories once at import time into compact rig-ready chunks (~45–50 MB on disk in `userdata/doax2_accessories/`), including `type-0` knock-off templates for glasses and hats. At runtime—when scrolling in Level 3 or loading into a match—splice the 0–3 chosen accessory chunks into the base suit's `.tpr` + `.cat` in memory (~10–20 ms) and serve the assembled files through `doa4_afs_overlay`, with a ~2 MB bump to DOA4's per-fighter `.tpr` ceiling.
- **Trade-offs:** Produces a 100% standard DOA4 costume so native knock-off physics, hit thresholds, floor bounce, shadows, water reflections, and rollback determinism all work out of the box with zero fight-time draw hooks. Costs a brief preview reload on scroll and a ~2 MB per-fighter budget bump.

### Approach 2: Separate Runtime Accessory Draw Hooks *(Rejected)*
- **How it works:** Keep suit `.tpr`/`.cat` untouched, load accessory models into separate buffers, and emit extra draw calls attached to head/ankle bone matrices (similar to `doa2u_guest_accessory.cpp`).
- **Trade-offs:** Instant zero-reload preview and no `.tpr` budget bump, **but** DOA4's native `type-0` knock-off engine only operates on objects inside the fighter's `.cat` + `.tpr`. Re-implementing knock-off triggers, rigid-body bounce, shadow/water-reflection passes, and rollback state snapshots externally would be far more complex and fragile for online sync.

### Approach 3: Pre-Baked Suit × Accessory Combinations *(Rejected)*
- **Why ruled out:** `346 × 82 × 36 × 19 ≈ 19.4M` files (~250 PB). Completely infeasible on disk.

---

## 5. Detailed Design

### 5.1 Offline Import & Accessory Catalogue (`userdata/doax2_accessories/`)

1. **Import integration & upgrade path *(our call)*:** Keep `userdata/doax2_accessories/` separate from `userdata/doax2_suits/`—do **not** bump `kConverterWord` (`"proto-4a"`) or force existing 346-suit users to re-convert 346 swimsuits. Extend `doa4_suitconv` / `doa4_suits_import_flow` so:
   - On a fresh DOAX2 disc/extract containing `itm.afs`, the importer converts both the 346 swimsuits (`doax2_suits/`) and the 134 accessories (`doax2_accessories/`).
   - If `doax2_suits/` is already present and verified at `proto-4a`, running import takes an **accessories-only fast path** (converting only `doax2_accessories/`).
   - If the user supplies a stripped DOAX2 folder containing `chr.afs`/`werone.afs`/`wertwo.afs` without `itm.afs`, import the 346 swimsuits and gracefully skip accessories with a clear status note rather than failing the entire import.
2. **Texture downscaling:** During conversion, downscale accessory `TX2D` textures by 2× per dimension (dropping top mip level / re-encoding DXT with valid Xbox 360 tiling, keeping tiny textures ≤ 64×64 untouched) so disk footprint stays ~45–50 MB and 3-slot runtime payload stays ~1.0–1.5 MB.
3. **Design + color grouping:** Group the 134 entries into deterministic base designs and color variants:
   - `HEAD`: ~34 base designs (1-based `design_id`), each with `1..C` color variants.
   - `EYES`: ~14 base designs, each with `1..C` color variants.
   - `FEET`: ~11 base designs, each with `1..C` color variants.
   - Grouping is verified by mesh geometry signature (vertex/index counts + `itm.afs` ordering) and locked into a static recipe table (`doa4_acc_recipe.inc`) with expected `itm.afs` entry indices, sizes, SHA-1s, design/color IDs, and `knockoff_eligible` flag.
4. **Per-girl fit offsets:** Because DOA4 heads and ankles differ slightly in scale/offset across the 9 girls (and from DOAX2's reference skeleton), maintain a small static per-girl transform offset table `(tx, ty, tz, scale)` per category (`HEAD`, `EYES`, `FEET`)—plus per-design overrides where needed (e.g., wide hats vs. snug glasses vs. anklets)—applied cleanly to accessory vertex positions (and `type-0` pivot) during splice.
5. **On-disk format:** Store converted accessory chunks in `userdata/doax2_accessories/` with `manifest.txt` listing each accessory's ID, category, design, color, `knockoff_eligible` bit, chunk filename, byte size, and SHA-1. Compute a deterministic `accessories_hash` (SHA-1 over sorted manifest entries) for Phase 2 netplay capability checks.

### 5.2 Runtime `.tpr` + `.cat` Splicer, Dynamic AFS Overlay & Budget Bump

1. **Zero-overhead passthrough:** If a fighter's selection is `(head=0, eyes=0, feet=0)`, serve the original suit `.tpr`/`.cat` unchanged with no splicing and no extra memory.
2. **Splicing mechanics:** Given a base suit's `(base_tpr, base_cat)` and 1–3 selected accessory chunks:
   - **`.tpr` merge:** Append each accessory's `TX2D` textures, `VBUF`/`IBUF` buffers, vertex declarations, materials, and `ObjInfo`/object records to the base `.tpr` (remapping texture indices, object IDs, and `XPR2` header/data offsets cleanly). Apply per-girl/per-design fit transform to the appended vertices. Include simplified proxy entries (or standard `kSlimV2` visibility flags) so accessories render cleanly in stage shadows and reflections without corrupting them.
   - **`.cat` merge:**
     - Append bone-channel mappings (`0x01000200`) binding rigid `HEAD`/`EYES` objects to DOA4's head bone channel and `FEET` objects to DOA4's left/right ankle/foot bone channels.
     - For every `knockoff_eligible` accessory (`EYES` + hat/headpiece `HEAD`), append a native DOA4 **`type-0` detachable accessory descriptor** to the `.cat` physics table, pointing to the spliced object ID(s), head parent bone, bounding/pivot offset, and hit-knockoff parameters calibrated from retail DOA4 costumes (`tin00.cat`, `zac02.cat`, `cri00.cat`). When both a knockable hat and glasses are equipped, emit **two** independent `type-0` descriptors.
   - **Determinism:** Given identical `(suit, girl, head, eyes, feet)`, the splicer must produce **byte-identical** `.tpr` and `.cat` output across runs and platforms (Windows/Linux) for rollback safety.
3. **Dynamic AFS serving:**
   - Allocate a small pool of dynamic in-memory overlay slots (`MemorySource`)—one per select preview slot (`0..3`) and one per active match fighter slot (`0..3`, or up to active lineup size in Team Battle)—so `doa4_afs_overlay` redirects reads for that fighter's body `.tpr`/`.cat` to the freshly spliced bytes without mutating any file on disk.
   - Each select preview slot and each active match fighter slot resolves through its own dynamic overlay handle so concurrent previews or permitted same-suit picks (e.g., same-team Tag/Team Battle) never overwrite each other's spliced costume. Existing opposing-team duplicate/mirror-color blocking (`sub_825267D0` in `src/doa4_suits_hooks.cpp` and Level 2 taken-row dimming) remains unchanged *(our call)*.
4. **Per-fighter `.tpr` budget bump:**
   - Bump `kGirls[i].budget_tpr` (and DOA4's corresponding guest costume-loader allocation ceiling for each fighter slot) by **+2 MB** (`0x200000`)—verified in 4-fighter Tag mode so total guest RAM stays safely within DOA4's mapped guest memory arena.

### 5.3 Level 3 Select Menu UX & Rendering

#### Flow & State Machine
Extend `doa4::doa2u_select::Player` (per select slot `0..3`):
- **Level 1 (Costume grid):** Existing behavior.
- **Level 2 (Suit Color list):** Existing behavior for multi-color DOAX2 swimsuits.
- **Level 3 (Accessories — new):**
  - Entered when pressing confirm on a Level 2 suit color, OR immediately when pressing confirm on a **1-color DOAX2 swimsuit** (skipping Level 2).
  - Never entered for retail DOA4, DOA2U, DOA3, or colour-generator costumes, or when no accessory pack is imported.
  - State per player:
    ```cpp
    struct AccessorySelection {
      uint8_t head = 0;  // 0 = None, 1..81
      uint8_t eyes = 0;  // 0 = None, 1..35
      uint8_t feet = 0;  // 0 = None, 1..18
    };
    ```
    Plus Level-3 cursor state: `acc_open` (bool), `acc_row` (`0` = HEAD, `1` = EYES, `2` = FEET), and per-row `(design_idx, color_idx)` mapped bijectively to the flat `uint8_t` IDs.
  - Entering Level 3 initializes all 3 rows to `None` (`0, 0, 0`) (or restores last selection if backing out and re-entering is desired—builder call; default `None` on fresh suit entry).

#### Visual Layout & Blinking Arrows
```text
  < HEAD 04-2 >    ← COS. 1 row position; blinking < > on highlighted row
    EYES 02-1      ← COS. 2 row position; dimmed (non-highlighted)
    FEET           ← COS. 3 row position; dimmed, no number when None
```
- **Positioning:** The 3 rows occupy the exact anchor coordinates and row pitch (`y = 131 + 25 * row`) of `COS. 1`, `COS. 2`, and `COS. 3` in `doa4_select_drawer.cpp`.
- **Rendering:** While `acc_open` is true for a select slot, `doa4_select_drawer.cpp` suppresses the sheet-6 `COS.` label draws for that slot and publishes the 3 row anchor rectangles + `(row, active, label_text, show_arrows)` to a lightweight DOA4-styled metallic plate overlay (reusing `doa4_costume_filter_overlay.cpp`'s metallic plate aesthetic, tracked font, scale `1.0` highlighted / `0.8` dimmed, alpha `255` / `127`, and smooth blinking `<` and `>` arrows on the left and right edges of the active row).
- **Label format:**
  - `None`: `HEAD`, `EYES`, `FEET`
  - 1-color design selected: `HEAD 04`
  - Multi-color design selected: `HEAD 04-2` (2-digit design index + `-` + color index)

#### Controls (All Inside Level 3)
- **Up / Down:** Move active row between `HEAD`, `EYES`, `FEET` (wraps top↔bottom); plays `kMoveSound` (`9`).
- **Left / Right:** Cycle **base design** (`None` → `01` → `02` → … → `N` → `None`) with held-direction repeat; resets color to `1` for the new design; plays `kMoveSound`; triggers live 3D preview update.
- **LB / RB** (and **X** as forward cycle): Cycle **color variant** (`1..C`) of the active row's selected design in place; no-op when `None` or 1-color; plays `kMoveSound`; triggers live 3D preview update.
- **A** (on *any* of the 3 rows): Commit the suit + `(head, eyes, feet)` and proceed through DOA4's normal `sub_82525848` confirm path; plays `kConfirmSound` (`60`).
- **B / Back:** Close Level 3 and return one step (to Level 2 Suit Color list for multi-color suits, or Level 1 Costume grid for 1-color suits); restores base suit preview; plays `kCloseSound` (`5`).
- **Live preview reload:** Debounce rapid held-scroll inputs (~60–100 ms) before firing the `.tpr`/`.cat` splice + preview reload so scrolling fast feels snappy, while single taps update immediately.
- **Mirror picks:** Unlike suit colors, accessory selections are never blocked/dimmed by another player's choice.

### 5.4 Mid-Fight Knock-Off Behavior (Hats & Glasses)
- **Classification in `doa4_acc_recipe.inc`:**
  - **Knockable (`knockoff_eligible = true`):** All 35 `EYES` (`acc_fac_`) items + all hat/headpiece designs in `HEAD` (`acc_hea_`, e.g., cowboy hats, straw hats, top hats, caps, explorer hats, visors, crowns/tiaras if loose-fitting).
  - **Stay attached (`knockoff_eligible = false`):** Small hairpins, hair flowers, ribbons, scrunchies, earrings in `HEAD`, and all 18 `FEET` (`acc_ank_`) items.
- **Native DOA4 physics parameters:** Copy/calibrate `type-0` descriptor parameters (hit-strength threshold, hit-count/damage trigger, detachment impulse, gravity/bounce damping) directly from DOA4's own `tin00.cat` (hat & glasses) and `zac02.cat` (glasses) so knock-offs feel indistinguishable from retail DOA4 accessories.
- **Dual knock-off:** Equipping both a hat and glasses emits two separate `type-0` descriptors so each knocks off independently on hits.
- **Round reset & rollback:** Handled natively by DOA4's guest physics reset and rollback snapshot of guest memory—zero custom host rollback state needed for knock-off status.

### 5.5 Phase 2 — DOA ONLINE Rooms Sync (Designed In, Implemented After Offline)
- **Target stack:** **DOA ONLINE rooms** (`src/retail/rpo_*`, running in `ProcessKind::kLobby` via `d4ro`, `rpo_catalog`, shared select, and `doa4_quick_picker`). Legacy Direct-IP (`src/net/np_*` / `ProcessKind::kMatch` / `np_wire::Hello`) is not targeted in Phase 2.
- **Capability handshake:** Embed `accessories_hash` (SHA-1 of the verified `doax2_accessories/manifest.txt`) inside each peer's opaque `rpo_catalog` binary blob so peers can check accessory parity without requiring a breaking `d4ro` server protocol bump.
- **Per-match mixed-room fallback:** Level 3 stays enabled in the room for any player who has the accessory pack. Before each match loads, check every peer simulating that match (active fighters + any live spectators):
  - If all simulating peers advertise the matching `accessories_hash`, everyone runs the deterministic splicer locally from the synced `(character, suit, color, head, eyes, feet)` tuple, producing byte-identical `.tpr`/`.cat` files in guest memory so rollback stays 100% deterministic.
  - If any active fighter or live spectator in that match lacks the matching `accessories_hash`, accessories cleanly fall back to `(0, 0, 0)` for that match (bare swimsuits, no desync).
- **Room & Quick Picker transport:** Carry the 3-byte `AccessorySelection` per committed fighter slot alongside DOA ONLINE's Packet 19/23 roster sync (via a small sidecar/extension message or catalog/sync channel without overflowing fixed-layout guest room structs), and add matching Head / Eyes / Feet pickers to `doa4_quick_picker`.

---

## 6. What's Left to the Builder

The builder is free to settle these implementation details without coming back:
- Exact per-design classification of the ~34 `acc_hea_` base designs into "hat/headpiece (knockable)" vs. "hair ornament (stay-on)" after inspecting renders/textures from `itm.afs`.
- Exact per-girl `(tx, ty, tz, scale)` head/eye/ankle fit offset constants and per-design overrides (verified visually on all 9 girls).
- Whether **Y** in Level 3 acts as a quick "clear current row to None" shortcut.
- Exact debounce window (e.g., 60–100 ms) for held Left/Right preview reloads and LRU cache sizing for recently spliced preview models.
- Exact guest address/hook site for raising DOA4's per-fighter `.tpr` loader allocation ceiling by +2 MB and verifying 4-fighter Tag RAM headroom.
- Exact `itm.afs` extraction/downscaling helper structure (pure C++ inside `doa4_suitconv` vs. offline recipe generation script matching existing `x346` conventions).
- Host unit test suite layout (select state machine transitions, design/color wrapping, splicer byte-determinism, `type-0` CAT emission, budget validation, and netplay fallback).
