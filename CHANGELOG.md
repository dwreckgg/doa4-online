# Changelog

## 0.4.47 (2026-12-25)

### Added
- **Christmas costumes:** Ten new costumes for Spartan-458 and Alpha-152. They are made on your PC at the first start, with no import; together with the extra colours they take about 193 MB in `user/colour_costumes`.
  - **Spartan-458 (offline and DOA ONLINE):** COS. 12 Santa (a hat that swings, and presents that get knocked off), COS. 13 Christmas Tree (her taunt switches the lights on), COS. 14 Ugly Sweater, COS. 15 Nutcracker.
  - **Alpha-152 (offline, with Alpha-152 playable in Extras):** COS. 7 Santa, COS. 8 Candy Cane, COS. 9 Evergreen, COS. 10 Snow Queen, COS. 11 Tree Lights (changes colour), COS. 12 Rudolph.
  - In a DOA ONLINE room, a player who is missing the costume's file sees Spartan-458's plain costume instead.
- **Alpha-152 in DOA ONLINE lobbies:** **Create Lobby** has a new option, **Alpha-152** (Yes / No, off by default). In such a lobby everyone can pick her, in her original costume, also without the Extras switch.
  - A match with Alpha-152 in it is unranked: no grade points, win streak or leaderboard entry. You still earn Zack Cash as normal. Matches without her in the same lobby count as always.
  - The rules card in the lobby shows **Alpha-152: ON**. Quick Match offers you one of these lobbies only when no other lobby has room.
- **Holiday gift (DOA ONLINE, for 48 hours):** Sign in during the event for 30,000 Zack Cash, then visit Zack's Shop and open a present with an avatar you do not have yet.

### Changed
- **0 frames of input delay on more connections (online rollback):** With Auto delay, rollback fights now use **0 frames** on a steady ping up to about 30 ms (was about 16 ms). In our test matches corrections rarely went back more than 2 frames and the fights kept 60 FPS.
- **Smoother intros, breaks and winner scenes in DOA ONLINE rooms:** Outside the fight your game now sends its inputs further ahead, so these scenes no longer slow down when the delay is low for the ping. The delay in the fight stays the same.
- **CUSTOM costume set:** Alpha-152's and Spartan-458's extra colours moved there from DOA4. The Christmas costumes are there too, and so are costume packs of your own (they were under DOAX2). Inside a set the numbers start at COS. 1 again; the numbers above are those of ALL. In ALL, your own packs for Alpha-152 and Spartan-458 now come after the Christmas costumes, so their COS. numbers are higher (by 6 for Alpha-152, by 4 for Spartan-458).

### Fixed
- **False "This match is out of sync" notice (DOA ONLINE rooms):** It could appear when a fighter touched a wall although both games agreed, seen between a Windows and a Linux player. The check now ignores where the stage lies in memory.
- **120 / 240 FPS:** The game no longer crashes at the end of closing it.
- **DOA2U and DOA3 outfits online (Windows):** After a rollback correction parts of the outfit could be drawn wrong for a frame or two.
- **Zack's Shop:** With imported costumes installed, the shop kept offering costumes for characters who already had all of theirs. They now show as sold out, and playtime gifts no longer offer them.

### Improved
- **Performance:** Rebuilt Windows and Linux performance optimization profiles (PGO) for `0.4.47`.

## 0.4.46 (2026-12-24)

### Added
- **367 DOAX2 swimsuits (was 58):** They fill 113 costume slots; suits that differ only in colour share one slot, and two players can wear the same swimsuit offline in different colours. The import now takes about 240 MB on Windows (about 560 MB on Linux).
  - **Please import your DOAX2 swimsuits again** (**Esc -> Extras -> Import again...**). Until then your old import keeps working, without the new suits, accessories and fixes. Seven suits of the old set are gone: each was on a character who does not have it in DOAX2 (for example Kasumi in one of Lei Fang's).
  - **Found a bug with a DOAX2 costume or accessory?** Please report it in [issue #64](https://github.com/dwreckgg/doa4-online/issues/64), with the character, costume number and stage.
- **DOAX2 swimsuit accessories (offline):** After picking a swimsuit you can add hair ornaments, tiaras, glasses, shoes and more in three rows, **HEAD**, **EYES** and **FEET**. Online matches show the swimsuits without accessories. The switch is in **Esc -> Extras**.
- **Hide duplicate imported costumes:** A new switch in **Esc -> Extras**. If you imported from several games, an outfit they share is listed only once.

### Changed
- **0 frames of input delay on very low ping (online rollback):** Auto delay in rollback fights can now drop to **0 frames** (was 1 frame minimum in `0.4.45`) on a steady ping up to about 16 ms, saving another full 16.7 ms frame on LAN/local fiber. Above ~16 ms it stays at 1 frame or more so intros, pauses between rounds, and winner scenes keep running at 60 FPS.
- **Lobbies in Search:** A full lobby with at least one public slot is now listed too. A lobby made with friend slots only is hidden from Search. If no public slot is free you get a message that says so, and Quick Match offers a lobby you can enter.
- **Leaving at the KO counts as a loss.** A player whose connection drops and who is back within 20 seconds is not charged.
- **VSync at 120 FPS and above** has no effect; the menu says so now. The special low-latency VSync mode of 0.4.1 and 0.4.2 is no longer in the game: measured again for this version, plain VSync at 60 Hz has less lag without it.

### Fixed
- **Online matches:** Closing the window no longer crashes at random. Vibration goes to the right player in private matches. Joining a lobby is retried by itself when a message gets lost. **Max Ping** measures and keeps the ping correctly.
- **Online ranking:** Rematches are rated, and one lost message no longer leaves a match unrated.
- **120 / 240 FPS:** The real picture now goes out before the predicted ones, so input lag is a little lower and steadier (at 120 FPS, button to picture in a fight: typically 4.6 ms, was 5.3; the slowest frames 5.5 ms, were 8.3). At 240 FPS a single late frame no longer lowers the frame rate for seconds.
- **Linux (Vulkan):** 120 and 240 FPS work with VSync switched on. Before, nearly all of the extra pictures were lost and the game stuttered.
- **Controllers:** Opposite directions on the D-pad or keyboard cancel out. Very short button taps are no longer missed. Plugging in a controller (a Switch controller above all) no longer freezes a running match. Vibration stops after a quarter of a second when the game freezes.
- **Sound:** No more click when the limiter steps in on loud scenes. Switching from surround speakers to headphones no longer leaves the sound quiet (Windows).
- **DOA2U costumes:** The visor and the forearm strips of Ayane's COS. 20 show a metal reflection, no longer a picture of a beach (`#77`).
- **Settings, updates and imports:** One typing mistake in the settings file no longer loses all settings. An update that was cut off is repaired at the next start. A failed costume import no longer costs you the costumes you had.

### Improved
- **Lower input lag offline and online (low-latency GPU sync on by default at 60 and 120 FPS):** The game now waits on the current frame's GPU fence instead of queuing a full frame ahead (`doa4_low_latency_sync`, on by default), cutting nearly a full 60 Hz frame of game-side input delay without affecting online sync or determinism. It automatically steps back to 2-slot sync if sustained heavy GPU load or high render scale threatens 60 FPS (or 120 FPS pacing), and stays off during rollback resimulation and at 180/240 FPS.
  - **Offline (60 FPS):** Button-to-present latency dropped from **18.8 ms** to **3.8 ms** median (**-15.0 ms / -80%**; p95 **19.7 ms -> 4.5 ms**), holding **3.9 ms** at 2x render scale on 6 cores.
  - **Offline (120 FPS):** Real-frame button-to-present latency dropped from **20.1 ms** to **4.9 ms** (**-15.2 ms**; further tightened to **4.6 ms** median / **5.5 ms** slowest frames with the real-before-predicted present fix above).
  - **Online (lobbies and private matches):** Eliminates the `+1 frame` GPU queue spikes that previously hit **46.8%** of frames in rollback play (**p95 17.8 ms -> 5.5 ms**, frames over 10 ms down from **1,683/3,600** to **0/3,600**, with 0 digest diffs) and removes the same **~15 ms** in lockstep rooms and lobby screens. Combined with **0-frame Auto rollback delay** on steady <= 16 ms connections, low-ping online fights now approach offline responsiveness.
- **Quicker start with imported costumes:** The imported files are checked on several processor cores at once. With all DOA2U, DOA3 and DOAX2 costumes imported, our test PC was ready about 13 seconds sooner.
- **Performance:** Rebuilt Windows and Linux performance optimization profiles (PGO) for `0.4.46`.

## 0.4.45 (2026-12-22)

### Added
- **Wired / Wi-Fi connection icons during online matches:** Shows a monochrome Ethernet or Wi-Fi icon next to each fighter's name during online fights so players can see each other's connection type.
- **Lobby Ready-Up Rules Card:** Displays the current lobby rules (Game Type, Life Gauge, Time Limit, and Match Point) on the lobby ready-up screen before entering character select so players know the exact match settings ahead of time.
- **Max Ping lobby filter:** Added a **Max Ping** option (`Off`, `50 ms`, `100 ms`, `150 ms`, `200 ms`) when creating a DOA ONLINE lobby, placed side-by-side with the lobby flag. Players whose ping to the lobby creator exceeds the chosen limit are blocked from joining and shown a clear notice explaining why.

### Changed
- **Spectator HUD camera toggle remapped:** Toggling the spectator camera HUD icon now uses the **Kick** button (**B** on Xbox controllers) instead of **Back**, so it no longer opens and closes the chat box at the same time.
- **ESC menu layout & readability:**
  - Placed **Show FPS overlay** next to **Frame Rate**, renamed **Render Scale** to **Resolution (Render Scale)** with an **Internal** label, and moved **Overlays** and **Discord** into the **Extras** tab (with Discord under Physics).
  - Added **Check for Updates** (showing your currently installed version) to the top of the **Game** tab and moved the start-up update notice toggle into **Start-up** (while keeping the Online tab copies).
  - Reordered the tab bar to place **Photo** between **Friends** and **Achievements**, increased the fullscreen ESC menu font size for better readability, and made the **Online chat** settings (including **Always hide**) always visible in the **Online** tab.
- **Online Simple Frame Data HUD:** Moved the Simple-mode live frame data display closer to the bottom-center of the screen during online fights so it is easier to read mid-match.

### Fixed
- **Missing fighter reflections on select stages:** Restored fighter reflections on **Experimental Playground**, **Savannah Safari**, and **Gambler's Paradise** in matchups where the original console version skipped them.
- **Online lobby costume mismatches:** Disabled local costume set filtering during shared DOA ONLINE lobby character select so both players stay in sync and load the same costume.
- **Online rollback reliability:** Fixed cases where a mid-round rollback load issue could leave following rounds stuck in lockstep or trigger false savestate mismatches with audio threads.

### Improved
- **Performance:** Rebuilt Windows and Linux performance optimization profiles (PGO) for `0.4.45`.

## 0.4.44 (2026-12-22)

### Fixed
- **Online match slowdowns on older / non-ERMS CPUs (`#74`):**
  - Replaced byte-wise `rep movsb` / `rep stosb` in rollback savestate dirty-page capture with 64-bit `rep movsq` / `rep stosq` (~6-8x faster page copies on CPUs without ERMS such as AMD FX / Ryzen 1000-2000 / older Intel, and faster on modern CPUs too).
  - Replaced the per-miss/per-boundary memory-view table scan and modulo with direct O(1) alias math and added a single-page fast path in `LogMiss`.
  - Retained up to 64 warm 1 MiB savestate chunks between rounds instead of freeing and re-faulting ~64-80 MiB of OS memory at the start of every new round.
- **Duplicate Discord Rich Presence under RecompLauncher (`#75`):** Added `"handles_discord_presence": true` to `recomplauncher.json` so RecompLauncher suppresses its own Discord status while Dead or Alive 4 Online is running.

### Improved
- **Online tab clarity:** Labeled the `Esc -> Online` rollback toggle and slider as applying to **Private matches** only, noting that DOA ONLINE lobbies always use rollback.
- **Performance:** Rebuilt Windows and Linux performance optimization profiles (PGO) for `0.4.44`.

## 0.4.43 (2026-12-21)

### Added
- **Live Frame Data HUD (`Esc -> Game` / `F2`):**
  - Added a live frame data overlay (`Off` / `Simple` / `Detailed`) displaying startup, active, recovery, total/meaty frames, and hit/block frame advantage with Tekken-style defender state suffixes (`a` airborne, `d` downed, `c` crouching) and move property tags (`PUNISH`, `TRK`, `GB`, `TC`, `TJ`).
  - Added an optional **3D character frame advantage tint** (blue = plus, red = minus) and a rebindable `F2` cycle hotkey.
  - Works in offline modes and online rollback matches without affecting netplay determinism.
- **Controller Stick Calibration, Analog Deadzones, & Trigger Actuation Thresholds (`Esc -> Controls -> Controller`):**
  - Added per-player-slot (`Player 1`-`Player 4`) **Left and Right analog stick deadzone** sliders (`0%`-`50%`) with smooth circular radial rescaling and live 2D stick previews.
  - Added two stick recalibration options per player slot: one-click **Re-center sticks** and a guided 2-step **Full stick calibration...** wizard (recommended for worn sticks that drift or don't reach the outer edges; usable with mouse/keyboard or controller).
  - Added separate **LT and RT actuation threshold** sliders (`0` = Default, `1`-`254` hair-trigger actuation) with live trigger bars, plus a separate **Reset sticks & triggers** button that keeps button remaps intact.
  - Suppressed analog stick menu navigation while on the **Controls** tab so moving sticks to inspect previews does not move the overlay focus cursor (D-pad, A/B, and LB/RB still navigate).

### Fixed
- **Crash when loading retail Jann Lee alongside imported prop sidecars (`#73`):** Preserved existing non-zero retail character TPR split entries (such as Jann Lee's `janAA.tpr` part-1 buffer) instead of overwriting them with the smaller 2 MiB prop split.
- **Legacy global radial stick deadzone sign bug:** Fixed quadrant sign handling in `ApplyRadial` so legacy radial deadzones preserve axis direction across all four quadrants.

### Improved
- **Performance:** Rebuilt Windows and Linux performance optimization profiles (PGO) for `0.4.43`.

## 0.4.42 (2026-12-21)

> [!NOTE]
> - **Unique Gamertags:** DOA ONLINE gamertags are now unique per player. If another player registered the same gamertag before you, the game will prompt you to pick a new one under **Esc -> Online** and restart.
> - **No costume re-import needed:** All DOA2U and DOA3 costume fixes in this update apply automatically -- you do not need to re-import your costumes.

### Added
- **Friends List, Online Status, & Lobby Invites (`Esc -> Friends`):**
  - Added a new **Friends** tab to the `Esc` menu that works with both mouse/keyboard and controller.
  - Search for players by gamertag or quick-add people from your current lobby, and accept or decline friend requests right in-game.
  - See when friends come online and what they are doing (menus, offline modes, in a DOA ONLINE lobby with open slot counts, or in a match).
  - Invite friends directly into your DOA ONLINE lobby and join invites with one click. **Private lobby slots** are now strictly reserved for invited friends so public players or uninvited joins cannot take them.
  - Includes bottom-center pop-up notifications for friend requests, invites, and friends coming online, plus privacy options (**Appear Offline** and **Invite-Only** joins).
- **In-Game Online Chat:**
  - Added a live chat box and pop-up message notifications for DOA ONLINE lobbies, character/stage select, matches, and spectating.
  - Press **Back** on your controller (or your chat hotkey on keyboard) to open, close, or quickly dismiss chat, with per-player colors and a built-in slur filter.
  - Customize chat visibility and keybinds under **Esc -> Online** (including an **Always hide** option) and **Esc -> Controls**.

### Fixed
- **DOA2U & DOA3 Ryu Hayabusa and Jann Lee costumes:**
  - Restored missing nunchucks during Story Mode cutscenes when wearing imported DOA2U or DOA3 costumes.
  - Fixed shoulder distortion/clipping on Ryu Hayabusa's DOA2U and DOA3 costumes.
  - Fixed Ryu Hayabusa's mouth and face animations not moving during match intros and voice lines on imported costumes.
- **DOA2U Kasumi costumes:**
  - Removed the unintended blue tint on Kasumi's white dress (C14), fixed thin see-through cutouts in layered hair, and fixed a hair-strand split on her loose back hair during movement.
- **Story Mode burning stage audio:** Kept the original louder fire, explosion, and helicopter sound effects in Story Mode while keeping the quieter ambience mix in Versus matches.
- **Linux online Quick Match & lobby joins:** Fixed a networking bug where Linux players could fail to connect when joining Quick Match or other players' lobbies.

### Improved
- **Performance:** Rebuilt Windows and Linux performance optimization profiles (PGO) for `0.4.42`.

## 0.4.41 (2026-12-20)

### Fixed
- **Random online lobby disconnects under packet loss:** Added staggered resends (`+150 ms`, `+350 ms`) for DOA4's 21-byte room keepalive (`0x15`) and refreshed DOA4's keepalive silence counter whenever active game traffic (`kChanGame`) proves a peer's game loop is alive, preventing false 20-second host evictions during UDP loss bursts.
- **Mid-fight QoS double-free after rollback:** Tracked all online `XNetQosLookup` allocations in `LiveQosTracker` (up to 256 blocks) and guarded `NetDll_XNetQosRelease` against duplicate frees when a rollback savestate rewind resurrects a recently evicted room member.
- **Online rollback desyncs, 60 Hz resim pacing, & window enforcement:** Kept `g_resim_active` active through the end of the final re-simulation frame so limiter, keepalive, and timeout hooks stay suppressed until the next live frame, suppressed D3D kick-thread keepalive re-presents during active online rollback, enforced `window_` when a mid-frame misprediction is pending (without stalling shallow in-window mispredictions), and added missing rollback memory announcements (`DOA4_RB_ANNOUNCE`).
- **Burning stage fire, explosion, and helicopter audio volume:** Attenuated loud burning-stage ambience cues in DOATEC Great Hall (Burning: -13% on fire cues) and Tritower Heliport (Burning & Inferno: -50% on fire, timed explosions, and evacuating helicopters) without affecting other stage cues, BGM, fighter SFX, voices, or UI.

## 0.4.40 (2026-12-19)

> [!NOTE]
> **Costume re-import guide for the latest character/costume models (`Esc -> Extras -> Imported costumes`):**
> - **Re-import DOA3 costumes** to get fixed hair depth/layering on **Kasumi, Hitomi, Christie, Ein, Hayate, Ryu Hayabusa**, updated two-layer hanging braid tips on **Leifang** (`lei00`-`lei03`, `lei06`), and fixed **Ayane and Ryu Hayabusa** character-select hand poses (`#69`).
> - **No DOA2U re-import needed** -- Ein's front bang and side hair clipping fixes and the Pass-8 transparent hair sort fix apply automatically at runtime.

### Added
- **In-game Achievements tab & hotkey (`Esc -> Achievements` / `F5`):** Added an Achievements tab to the `Esc` menu and a rebindable `F5` hotkey to view DOA4 achievements in-game.

### Fixed
- **Online rollback double hit/grab/hold sound effects:** Tagged live rollback SFX with `current_tick + 1` so rollback re-simulation no longer replays hit, grab, and hold sound effects twice.
- **Online rollback 60 Hz pacing, character/stage select cadence, & RTT-aware resends:** Switched the rollback live-frame pacer to a phase-locked 60 Hz deadline (preventing single-frame resim bursts from drifting below 60 FPS), fixed round-transition reset handling, enabled non-blocking input drain/scoping on low-delay character/stage select screens (60 Hz select instead of ~40 Hz stalls), and tuned proactive input resend cooldowns and thresholds to account for RTT.
- **DOA3 hair depth/layering, Ein hair clipping, & Leifang hanging braid tips:** Restored depth writes (`zwrite=1`) on paired DOA3 hair layers (fixing inside-out/translucent hair on Kasumi, Hitomi, and other DOA3 costumes), switched Pass-8 transparent object sorting to a stable sort to prevent two-layer hair foreground pop on all stages, tuned Ein's outer front bang and side hair physics chains to stop inner-layer clipping across all DOA2U/DOA3 costumes, and rebuilt Leifang's DOA3 hanging braid tips (`lei00`-`lei03`, `lei06`) as back-to-front culled double strips for full volumetric density without dark bleed or skin cutouts (`conversion_version=6`).
- **DOA3 Ayane & Ryu Hayabusa character-select hand poses (`#69`):** Fixed swapped left/right hand morph channels during DOA3 costume conversion so Ayane and Ryu Hayabusa display their intended hand poses on character select.

## 0.4.39 (2026-12-18)

> [!NOTE]
> **Linux DOA2U & DOA3 costume importing is now supported!** Linux players can now import DOA2U and DOA3 costumes directly in-game under `Esc -> Extras -> Imported costumes`.
>
> **Costume re-import guide for the latest character/costume models (`Esc -> Extras -> Imported costumes`):**
> - **Re-import DOA3 costumes** to get updated models for **Kasumi** (COS 1-2: weapon & sheath physics), **Ayane** (COS 1-5: neck transition), **Bass** (COS 2 / `bas01`: head alignment), and **Ein, Christie, Hayate, and Ryu Hayabusa** (`kte00`-`kte02`, `gok00`-`gok04`, `nin00`-`nin03`, `ryu03`: two-layer hair flicker fix).
> - **Re-import DOAX2 swimsuits** to get the updated **Kokoro fur bikini** (`vco_cs_i`: floating ears fix).
> - **No DOA2U re-import needed** -- the arm proportion fixes (Ein, Bass, Gen Fu, Bayman, etc.) and Leon's default glasses on C4/C5/C7 apply automatically at runtime.

### Added
- **Vulkan unlocked frame rate (120 / 240 / Unlocked) for Linux & Windows Vulkan:** Ported the Batch-4 unlocked frame rate engine (`unlocked_frames`) to the Vulkan GPU backend with 1x-5x resolution scaling, FXAA / FXAA Extreme / gamma-only swap support, `kHostRenderTargets` and `kPixelShaderInterlock` EDRAM state save/restore, `VkQueryPool` GPU timing with `BudgetGuard` (`LateWindow` fallback on drivers without timestamps), and cross-platform `rex::platform::Wait` pacing, while preserving zero overhead at 60 FPS.
- **Hide duplicate imported costumes (`Esc -> Extras`):** Added a **Hide duplicate imported costumes** toggle under Vanilla content that hides imported DOA2U/DOA3 costumes already present in DOA4 (keeping DOA4 > DOA2U > DOA3 across 68 known cross-game duplicates).
- **Video menu dropdowns & Alpha-152 variants:** Updated Video settings (Frame Rate, Resolution Scale, Display Mode) to dropdowns and added Alpha-152 Light Blue and Dark Purple custom variants.

### Fixed
- **DOA2U/DOA3 arm proportions & DOA3 Bass (`bas01`) head alignment:** Added a draw-time 2-bone arm proportion solver for DOA2U/DOA3 costumes (fixing shoulder/arm geometry distortion on Ein, Bass, Gen Fu, Bayman, and other mismatched-proportion fighters) and raised DOA3 Bass (`bas01`) head mesh `+2.15 cm` to match DOA4/DOA2U proportions.
- **Single-costume filtered `RANDOM` collision:** Blocked confirming `RANDOM` (or the sole costume) in offline character select when a filtered set has only one costume and an opposing player already confirmed it.
- **Unlocked frame rate (120+ FPS) background prop flicker & multi-pass recovery:** Added unequal-count nearest-neighbor pairing, 1-in/1-out frustum-shift cycle salvage, and a global camera-VP fallback for unpaired draws (eliminating Biolab Core cloning-tube glass/panel popping during camera pans on D3D12 & Vulkan), and fixed `BudgetGuard` to re-arm recovery all the way back to 3 extra passes after two step-downs.
- **Disappearing hands during forward dashes/backsteps & native hook constant fixes:** Fixed `BlendMorphVertices1OverVB` (`sub_823769C0`) loading `1.0f` from `0x8205FE70` instead of `0x8204FE70` (64 KiB off, corrupting `1 - w` and blowing morphed hand vertices off-screen), fixed two `-64 KiB` constant addresses in `NativeFrustumTest` (`sub_82627E08`: `0x822BC69C`, `0x821E80A4`), fixed swapped Z/W reset values (`{1, 0, 1, 0}`) in `NativeReset4Slots` (`sub_827799E8`), and fixed three `-64 KiB` ramp constants in `NativeXAudioMix` (`sub_8296E4D0`: `0x822BCA50`, `0x8229B510`, `0x82299F3C`).
- **Body-part / hand flickering during rollback fights:** Prevented discarded rollback re-simulation frames from aging out learned dynamic vertex buffers in `submit_snapshot` (`Learner::SkipFrame` / `State::GpuDiscardedFrameBoundary`), and kept actively uploaded dynamic vertex buffers alive across post-`DrainGpu` guest/GPU lockstep (`Learner::NoteRequest`).
- **DOA2U/DOA3 costume arm-roll rejections and rollback staleness:** Replaced `PrepareArmRoll()`'s `"Invalid forearm roll range"` throw on extreme wrist folds with a continuous zero-elbow-roll fallback, invalidated cached arm-roll poses when rollback rewinds the guest frame counter, and skipped wasted DOA2U CPU skinning during discarded rollback re-simulation frames.
- **Online rollback slowdown at low-to-medium ping:** Tightened `RollbackDelayFromRtt()`'s `delay=1` threshold from `<= 65 ms` to `<= 40 ms` so ~45-65 ms matches use `delay=2` instead of stalling non-combat lockstep phases, and widened `ComputeFramePaceUs()`'s deadband from `1.25f` to `1.75f` to stop synced peers from mutually braking each other due to send/poll quantization.
- **Unlocked frame rate pause/menu brightness flicker:** Allowed guest-thread direct present to resume while unlocked frame prediction is stood down (menus, loading, pause, replays) via `unlocked::StoodDown()`, matching 60 FPS presentation cadence.
- **Unlocked frame rate round-start slowdown on heavy stages (e.g. Crash Club x3):** Restricted `BudgetGuard` observations to active-fight GPU timestamps with `OnSceneEnter()` reset, added cold-start GPU headroom protection and exponential multi-pass backoff, pre-warmed unlocked D3D12 objects with geometric buffer growth, and skipped start-save texture rewinds for newly created `COPY_DEST` textures.
- **DOA3 Kasumi COS 1/2 hand weapon, back-sheath physics, and Ayane neck transition:** Preserved DOA3 CAT `0xFE` alternate physics tags so Kasumi's COS 1/2 (`kas00`/`kas01`) no longer draw her alternate left-hand sword or pull her back-sheath string/tassel sideways at rest; smoothed DOA3 Ayane (`aya00`-`aya04`) neck transitions by remapping interior `J(1,0)` neck spline weights (`8->5, 13->6` on `aya00`-`aya02`; `6->5, 9->6, 10->7` on `aya03`-`aya04`), damping upward interior-ring normals, and widening upper-neck seam texture blending (`conversion_version=3`).
- **DOAX2 Kokoro fur bikini (`vco_cs_i`) floating ears:** Enabled rule H2 `HeadFit` (`HeadFit::kVco`, matching DOAX2 `vcoAA.tpr` object 2 against DOA4 `hakAA.tpr` object 0) on `vco_cs_i` so Kokoro's ears use the exact head translation instead of the torso affine map, removing the ~3.4 cm vertical / 1.7 cm forward float above her head (`proto-2c`).
- **DOA3 Ein (`kte00`-`kte02`) & paired two-layer hair flickering:** Disabled depth writes (`zwrite=0`) on inner alpha-blended `OBJ 1` hair materials paired with a coplanar `cull_flag=2` outer hair shell (`kte00`-`kte02`, `gok00`-`gok04`, `nin00`-`nin03`, `ryu03`) and synced coplanar Pass-8 `ObjInfo+0x60` sort centers so subtle float32 ULP rounding during idle breathing/victory poses can no longer flip inner `zwrite=1` hair fringes ahead of the outer shell and punch background/ear/neck cutouts (`conversion_version=4`).
- **DOA2U Leon default glasses on costume select:** Defaulted Leon's imported DOA2U C4 (`leo03`), C5 (`leo04`), and C7 (`leo06`) costumes to their original DOA2U glasses (`g1`/`COS. 2`, `g2`/`COS. 3`, and `g3`/`COS. 4` on the 2nd-level list) in both the select-screen preview and initial 2nd-level cursor (including DOA ONLINE shared select and quick picker) while preserving all four glasses/no-glasses options.

### Improved
- **DOA2U/DOA3 costume import, PGO, & release CI:** Sped up DOA2U/DOA3 costume conversion using the persistent native probe server and streamlined Windows/Linux PGO and release CI pipelines.

## 0.4.38 (2026-12-17)

### Added
- **Linux x86-64 Rollback Netcode & PGO:** Ported the unified rollback executable (`dead_or_alive_4`) and LLVM 23 PGO build pipeline to native Linux x86-64 (SysV fiber switching and `process_vm_readv` page checks), enabling Windows-Linux rollback cross-play in DOA ONLINE lobbies.
- **Disable 2x MSAA option (`force_1x_msaa`):** Added **Disable 2x MSAA (faster on low-end GPUs)** under **Esc -> Game -> Video -> Anti-aliasing**, downgrading 2x MSAA render targets and resolves to 1x in the Xenos GPU backend to reduce GPU load.
- **Random CPU costumes across imported packs:** Time Attack (Single & Tag) and Survival (Single & Tag) CPU opponents now randomly draw from all installed costume packs (retail, Extras, Spartan-458 custom colours, DOAX2, DOA2U, DOA3) and costume variants. Added an optional **Story Mode: Random CPU Costumes** toggle (default off, includes Alpha-152 custom colours) under **Esc -> Extras**.

### Fixed
- **Alpha-152 rollback shader state desync:** Snapshotted and restored `D3DDevice` vertex/pixel shader slots across rollback restores and reconciled `g_gfx_ShaderStateCache`, preventing rollback restores from leaving Alpha-152 (or other fighters) with stale shader state for the rest of a session.
- **Online lobby RANDOM character select:** Seeded Mode 3 lobby RANDOM fighter selection with host randomness (`HostDraw31`) instead of the cold initial guest RNG state, preventing repeated first-match picks (such as always rolling Christie on a fresh launch).

### Improved
- **CPU & rollback performance (Waves 1-4 + ThinLTO):** Unified Windows and Linux rollback builds with ThinLTO, non-volatile Mode-2 stack/load/store paths, native C++ hot-path and worker hooks (CRT `memcpy`/`memset`, cloth colliders, morph blending, SIMD `HasStashWords`, unrolled `BoxBlur`), CFG-based `DisableFlushMode` elision, fast-path SDK savestate announce/GPU shader cache/sleep spin-tail (`e2815fdb`), and refreshed LLVM 23 Windows and Linux PGO profiles.

## 0.4.37 (2026-12-16)

### Changed
- **Single Windows executable with Rollback built in:** Windows releases now ship a single `dead_or_alive_4.exe` with Rollback Netcode enabled out of the box -- there is no longer a separate `dead_or_alive_4_rb.exe`. If you are updating from `0.4.36`, launch `dead_or_alive_4.exe` directly (you can delete any leftover `dead_or_alive_4_rb.exe`).

### Fixed
- **DOA ONLINE rollback mid-match 20-second disconnect:** Preserved DOA4's room-member keepalive timers across rollback state restores and skipped timeout sweeps during re-simulation, preventing rollback from erasing keepalive resets and falsely evicting peers after 20 seconds.
- **Sluggish / slow-motion feel in rollback matches:** Ignored un-deadzoned analog stick float jitter during rollback input comparison and normalized guest controller axes during lobby rollback (eliminating >95% false rollback mispredictions), and kept GPU rendering discarded across all re-simulation ticks including 1-frame rollbacks.

### Improved
- **Performance:** Rebuilt the LLVM 23.1.4 Windows PGO profile directly against the unified rollback executable for `0.4.37`.

### Notes
- **Linux:** Rollback netcode has not been added to the Linux build yet.

## 0.4.36 (2026-12-16)

> [!IMPORTANT]
> **To play with Rollback Netcode on Windows, you MUST launch `dead_or_alive_4_rb.exe` instead of `dead_or_alive_4.exe`.**
> All active fighters in the match must run `dead_or_alive_4_rb.exe` for rollback to activate. Launching `dead_or_alive_4.exe` (or fighting someone on `dead_or_alive_4.exe`, Linux, or an older build) will fall back to delay-based netcode.

### Added
- **DOA ONLINE Lobby Rollback netcode:** Rollback netcode is now live in DOA ONLINE lobbies for both 2-player matches and 3+ player lobbies (spectators watch without rollback overhead).
  - Automatically activates when all active fighters launch **`dead_or_alive_4_rb.exe`** and falls back cleanly to delay-based netcode otherwise.
  - Adds a live `Rollback X/8f` readout on the online match HUD next to Ping and Input Delay when rollback is active.
  - Auto input delay now tunes automatically for rollback across all ping ranges, with smoother 60 FPS pacing and improved packet recovery.

### Fixed
- **DOA2U costume broken eyelash textures (issue #63):** Fixed solid/blocky eyelash rendering on imported female DOA2U costumes -- no costume re-import required.
- **Stage transitions, Seaside Market camera, and rollback desyncs:** Fixed tag match multi-tier stage transitions (including DOATEC Great Hall stairs), Seaside Market camera issues, and rollback desyncs.

### Improved
- **Performance:** Refreshed the Windows performance optimization profile for `0.4.36`.

### Special Thanks
- Special thanks to **LividMint** and **gatto tom** for their efforts playtesting rollback and finding many bugs to fix.

## 0.4.35 (2026-12-15)

### Fixed
- **Missing lobby music when watching matches on the Avatar Lobby TV:** Replaced the exclusive mode-6 voice stop on `[0x30000000, 0x3FFFFFFF]` in `fight_ApplyRecordHeader` (`sub_823EB380`) with inclusive mode-5 stage/fight cue ranges (`0x0..0x2`, `0x4..0x6`, `0x8`, `0xA..0xE`), preserving lobby BGM (`0x9xxxxxxx`), lobby avatar SFX (`0x7xxxxxxx`), system/UI cues (`0x3xxxxxxx`), and `0xFxxxxxxx` voices across spectated round transitions while still clearing stale looping stage cues.
- **DOA ONLINE mid-match rage-quit / disconnect stall (~20s -> ~6s):** Lowered the server joiner disconnect grace period (`DefaultJoinerGrace`) from 30s to 5s and added carrier-backed dual-silence fast eviction (`ShouldEvictSilentPeer` in `rpo_match_hooks.cpp`) gated on fresh server UDP PONG heartbeats (`< 4s`), cutting mid-match rage-quit and frozen-peer recovery from DOA4's 20s timeout down to ~6s (host: 6.0s, guest opponent: 7.5s) without risking false kicks on local connection hiccups or host migration.
- **Linux Vulkan FIFO VSync & MangoHud compatibility (`sdk-041` `90700ffc`):** Switched Vulkan `present_vsync` to `VK_PRESENT_MODE_FIFO_KHR`, hid `spdlog` symbols in `librexbase.so` (verified by CI), and fixed symbol collisions that could crash or stall when running under MangoHud or similar Vulkan layers.

### Improved
- **Linux Vulkan GPU performance (`sdk-041` `90700ffc`):** Ported GPU watch-ahead, soft write-watches, shader cache improvements, register copies, and upload hoisting to Vulkan, avoided mid-pass upload splits, added texture descriptor set caching, and switched to dynamic UBOs.
- **Profile-Guided Optimization (PGO):** Refreshed the LLVM 23.1.4 PGO profile (`pgo/doa4.profdata`) for `0.4.35`.

### Known Issues
- **Rollback stair transitions (including DOATEC Great Hall):** Stairs do not function correctly in rollback matches on this build, including on DOATEC Great Hall.

## 0.4.34 (2026-12-14)

### Fixed
- **Free Camera pause while airborne & during Story Mode cutscenes:**
  - Transiently holds DOA4's native pause fiber slots (`{2, 3, 5, 6, 7, 8, 9, 10}`, plus slot `1` in attract/demo mode) around `frame_RunFiberTaskTable` (`sub_824F31E8`) without mutating DOA4's hold-priority table (`0x830B8CC0`), freezing falling/airborne fighters and cutscene script progression in place while keeping the camera fiber responsive.
  - Pauses and cleanly restores XACT SFX/Music categories (`Voice`, `Stage`, `Fight`, and `Music` in cutscenes) while respecting DOA4's native pause menu, compensates BGM stream elapsed time in `snd_GetElapsedTimeOfActiveSource` (`sub_82778868`) so unpausing cutscenes never jumps ahead or skips lines, and freezes subtitle tweens/timers in `ui_StepSubtitleTweenAndDraw` (`sub_823C5BC8`).
  - **Cutscene frame-step crash on Kasumi's Waterfall Bridge (Hayate teleport):** Suppressed paused-frame emitter spawns in `fx_SpawnEmitterC` (`sub_8237C4D0`), `fx_CreateRotatingEmitterNodeA` (`sub_8237CAE8`), and `fx_StepFighterSlotEffects` (`sub_82378CB8`) while `fx_UpdateEffectNodeLists` is paused, preventing Stage `0x1A` scene 24 frame 2211 (which omits DOA4's `DAT_83101f3b == 0` check) and persistent fighter effects from piling up in `liveNodes` and overflowing `g_gfx_FrameArena` (`std::bad_alloc`).
- **Avatar Lobby TV audio disconnect on Savannah Safari (`0x18`) and all stages (`sdk-041` `ee0ba24d`):**
  - Reimplemented `snd_AllocVoice` (`sub_8277A998`) and `snd_DestroyWaveBankVoices` (`sub_8277B140`) in `doa4_audio_guard_hooks.cpp` so failed voice allocations (`0x80004005`) never leave dangling nodes or corrupt the `voiceCount` cap, clamped invalid zero/negative 3D spread (`sub_82541F00`), stopped stale stage-cue range `0x30000000-0x3FFFFFFF` on spectate round transitions (`sub_823EB380`), and detected/reset poisoned `AudioDspReverb` NaN/Inf state (`sub_8296C020`) alongside SDK-level XMA/APU non-finite output sanitization (`ee0ba24d`).
- **Match Search / Lobby connection speed indicator accuracy:**
  - Periodically reports each peer's actual measured RTT to the DOA4 Online server (`RTT_REPORT`) even before entering a lobby, clamps sub-millisecond loopback RTT to `1 ms` instead of `0`, maintains a recent-RTT cache across lobby transitions, and live-updates active `XNQOS` probe result blocks (`LiveQosTracker`) inside `live_qos_mu` as fresher direct/relay/server-sum RTT measurements arrive.
- **High CPU usage in Zack's Shop and Avatar Customize menu (`sdk-041` `ee0ba24d`):**
  - Added a `SharedMemory::MakeTilesResident` fast path in `rexglue-sdk` (`ee0ba24d`) that skips redundant `WatchPhysicalWrites` (`VirtualProtect`) syscalls on per-frame render-target resolves whose pages are already valid, GPU-written, and hard-watched, cutting repeated kernel page-protection churn in Zack's Shop and Avatar Customize menus.

### Improved
- **Profile-Guided Optimization (PGO):** Refreshed the LLVM 23.1.4 PGO profile (`pgo/doa4.profdata`) for `0.4.34`.

## 0.4.33 (2026-12-14)

### Added
- **Free Camera auto-pause toggle (issue #61):** Added a **"Pause match on Free Camera activation"** checkbox in **Esc -> Controls -> Free Camera** (`doa4_freecam_pause_on_enter`, default `false`, saved to `dead_or_alive_4.toml`). When enabled, entering Free Camera immediately pauses the match or replay and freezes round/transition timers while still allowing single-frame stepping, manual resume, and automatic unpause on exit.

### Fixed
- **Rollback desync on Seaside Market Beach (`0x16`) & Alpha-152 attacks:**
  - Hooked `gfx_RenderTargetObj_Create` (`sub_82459F48`) and `gfx_RenderTargetObj_CreateAndTally` (`sub_8245A0B0`) and expanded `StaticRbD3dSurfaceSlots` (`rb_owner_table.cpp`) to canonicalize `D3DSurface*` slots created directly via `sub_8274E6B0` (including Seaside Market Beach's `0x82F527A0` and sibling render-target slots).
  - Snapshotted and restored Alpha-152's host trail ring state (`g_trail`) inside `rb_host_ring`, and made `doa4::teleport_light::SetStore` assign deterministic per-recipe block indices so Alpha-152 spinning cartwheel, teleport, and trail attacks no longer diverge across rollback or host/peer execution.
- **DOA ONLINE ~10-second lobby pause on player leave / host migration:** Reconciled authoritative server roster departures (`live::CurrentMembers()`) directly into DOA4's guest lobby roster (`0x833F81D0`) and host-migration `0x0C`/`0x0D` wait-list (`session_obj + 4104`), immediately pruned departed members during migration probes, and refreshed guest cached host `in_addr`/`XNADDR` and heartbeat silence counters on same-SID `ROOM_CLAIM` (`0x0C`) migration probes.
- **Tritower Heliport (`0x25`) electric-rope dangerzone SFX:** Fixed missing/misfired electric-rope dangerzone sound effects (`hel_danger`) when an opponent is hit into the electrified ropes on Tritower Heliport.
- **Savannah Safari giraffe vertical seam & stage-wide mirrored-normal seams:** Added an in-place big-endian `HEND3N` normal seam welder on stage `XPR2` loads (`sub_8277E648`) that averages unwelded mirrored `X = 0` centerline normals on curved stage meshes while preserving thin double-sided sheets (`|n_a + n_b| < 0.4`) and UV boundaries -- fixing the vertical lighting crease on Safari animals (giraffe, zebra, bird, baby gazelle, elephant, wildebeest), Experimental Playground dinosaurs, Tritower Heliport helicopters, and symmetrical stage props across all affected stages without mutating disk assets or simulation state.
- **Experimental Playground water flickering & story-ending green-screen coherence (`sdk-041` `36e822db`):** Restored DOA4's `gpu.xenos.gpu_submit_snapshot = "true"` title default in `dead_or_alive_4_app.h` (preventing CPU workers and `PrefetchFrameUploads` from racing GPU tile draws on dynamic vertex buffers) and bumped `netplay_sdk.txt` to `36e822db` (bringing in `6f698a40` to exclude GPU-written resolved surfaces such as 256x256 water/reflection targets from upload prefetch and `36e822db` to force-invalidate GPU cache on host `TranslatePhysical` writes).

## 0.4.32 (2026-12-12)

### Fixed
- **Rollback desync on Savannah Safari (`0x18`) & Alpha-152 immediate desync:** Updated `ZeroStaticD3dResourceFences` (`rb_owner_table.cpp`) to recognize static `D3DIndexBuffer` headers (Savannah Safari `0x8351686C..0x83516A04`) and `D3DCOMMON_CPU_CACHED_MEMORY` (`0x40030001`) `D3DTexture` headers (Alpha-152 `0x830C5D18..0x830C6037`) so local GPU fence numbers no longer leak into rollback sweep hashes.
- **Movie black / green / flashing green-black screen (issue #60 & boot Team Ninja logo):** Fixed three SDK physical write-watch / `SharedMemory` coherence bugs (`sdk-041` `df168001`): preserved host `PAGE_READONLY` on hard-watched pages during `PAGE_READONLY | PAGE_WRITECOMBINE` (`0x402`) protects, invalidated promoted soft-watched pages before `RequestRangesForConversion` texture uploads, and forced `SharedMemory` invalidation on `PhysicalHeap::Release`/`Decommit` and unwatched read-only-to-writable transitions.

## 0.4.31 (2026-12-12)

### Fixed
- **DOA ONLINE host migration self-disconnect / cascading lobby collapse:** Suppressed DOA4's same-frame `XSessionLeaveRemote(self)` (`0x000B0013`) on the old joined session handle while an in-place `ROOM_CLAIM` is in flight for that room (in both `rp_live` and `rpo_live::Report`), preventing promoting peers from posting `ROOM_LEAVE`, clearing their own room/carrier/gate state before `ROOM_CREATED` arrives, and triggering a self-delete cascade across the lobby.
- **Character Select costume-filter B-cancel desync:** Synced `select_struct[52 + slot]` on filtered costume cursor moves so backing out with B and re-entering Character Select no longer desyncs the selected costume index.

### Improved
- **Profile-Guided Optimization (PGO):** Refreshed the LLVM 23.1.4 PGO profile (`pgo/doa4.profdata`) for `0.4.31`.

## 0.4.30 (2026-12-11)

### Fixed
- **60 fps Avatar Lobby TVs black screen / DOA2U freeze:** Replaced retail's unused double-`BeginTiling` TV path with a single-frame TV pass (`sub_824F4E90` hook) that commits and captures the lobby TV in one frame before starting the lobby tile pass, restoring 60 fps Avatar Lobby TV video without discarding draw commands or hanging when a DOA2U fight starts.
- **Gambler's Paradise (Vegas Casino) car bobbing corruption in Tag mode:** Guarded `sub_825BF2A0`'s 2-slot car headlight record array (`0x82BDFAB0`) for Tag fighter slots 2-3 by redirecting them onto a shadow scratch buffer so they no longer overwrite the adjacent 50-float car vertical bobbing curve (`0x82BDFB18`) when playing Stage 0x11 in Tag mode.
- **Character Select portrait eye-level alignment (DOA2U & DOA3 costumes):**
  - Fixed stale Tag-battle slots (`2`/`3`) clobbering the active player's portrait character/key in `neck_apply`, which caused Leon, Gen Fu, Ein, and Ryu to drop their DOA2U/DOA3 portrait raises after playing Tag mode.
  - Added and recalibrated DOA2U/DOA3 select-box portrait raises across the roster: **Brad Wong** (DOA3), **Hayate** (DOA3), **Lei Fang** (neck-less DOA3 support), **Jann Lee** (DOA2U & DOA3 visual eye alignment), and **Bass** (`doa3/bas01` bare-eyed outlier).

## 0.4.29 (2026-12-11)

### Fixed
- **DOA3 Costume Importer crash (`TypeError: unsupported operand type(s) for -: 'list' and 'set'`):** Fixed `doa3_importer/split.py`'s `editor_sources()` returning a `list` instead of a `set`, restoring full 91-costume DOA3 (Japan) imports out of the box, and rebuilt the shared DOA2U/DOA3 importer bundle (`doa2u_importer_pin.txt`).
- **Windows Control Flow Guard (CFG) fast-fail diagnostic (issue #57):** Fail fast with a clear instructions message in both the in-game import runner and the DOA2U/DOA3 importers when Windows CFG is enabled for the bundled `python.exe` (which otherwise crashes Unicorn with `0xC0000409`).

## 0.4.28 (2026-12-11)

### Added
- **DOA3 Costume Importer (`Dead or Alive 3 (Japan)`):** Added full 91-costume Dead or Alive 3 costume importer (disc/folder/XISO extraction, Format 2 library builder, Esc -> Extras UI with mutual exclusion and startup swap), including 2nd-level hairstyle menus for Kasumi and Lei Fang, Zack COS. 3 chrome specular, Hitomi hair colliders, `kas10` matte beige pasties/panties, copied-seam elbow/knee joint fixes (`flags & 0x20`), `+0x60` secondary hair-layer bindings, and genuine 15-bone `buf[7]` Section 2/4 reflection and shadow proxies.
- **Private Match 1v1 Rollback Netplay (Early Experimental Playtest, Windows):** Rollback netcode is available for playtesting ONLY in Private Match 1v1 Netplay (formerly "Play with a friend"), with automatic handoff to sibling `dead_or_alive_4_rb.exe` when Rollback is enabled and automatic return to `dead_or_alive_4.exe` afterward (zero overhead on standard play). It is still in an early experimental build and is not ready to push live into DOA ONLINE lobbies yet -- players should expect desyncs, bugs, and crashes while playtesting rollback in its current state. You can help expedite the playtest period by playing with friends and posting crash/bug logs on GitHub Issues or the official project Discord.
- **Character Select Costume Set Filter & Cursor Memory:** Added a metallic `PLAYER 1`-style badge with blinking Left/Right arrows in the top-right of each active portrait box (`ALL` -> `DOA2U` -> `DOA3` -> `DOA4` -> `DOAX2`, skipping unimported sets) that filters the costume list, remembers per-category cursor positions (including backing out with B and re-entering with A), scopes the Random (last COS) slot to the active set, and previews COS. 1 of the active set when hovering RANDOM.
- **DOA ONLINE World Ranking - Strength & Popularity leaderboards (views `0x12`-`0x15`):** Re-enabled World, Japan/Asia, North America, and Europe character Popularity and Strength leaderboards by aggregating players' per-match character play/win tallies (`0x16`-`0x19`) on the server with a Windows FILETIME "Last Updated" timestamp and graceful fallback against older servers.
- **`x5 (6400x3600, supersampling)` render scale:** Added a `x5` render scale option in Esc -> Game -> Video.
- **Savedata folder picker & Game tab layout:** Reordered Esc -> Game to General -> Audio -> Video -> Files & Saves, and added a savedata folder **Change...** / **Restart now** option.

### Improved
- **60 fps Avatar Lobby TVs:** Hooked `sub_823EAE20` to use DOA4's single-frame TV capture phase so spectated matches on Avatar Lobby TVs play smoothly at 60 fps.
- **Batch GPU uploads enabled by default:** Enabled `gpu.xenos.gpu_upload_prefetch` by default for new players and updated the Esc menu hint to note that DOA ONLINE lobbies follow your own local setting while Private Match 1v1 uses the host's choice.
- **DOA ONLINE automatic router port mapping (UPnP / PCP / NAT-PMP):** Extended `np_upnp` with an independent `Slot::kRetail` mapping slot on the shared background worker and wired DOA ONLINE startup/shutdown to automatically map the room carrier's UDP port (default `7240`, respecting `netplay_upnp`, skipping loopback test servers, and unmapping cleanly on exit without conflicting with Private Lobby's `Slot::kLobby` port). Lets home-router peers behind port-restricted NAT accept direct probes from symmetric-NAT / tethered players so `0.4.27`'s peer port learning establishes direct P2P instead of falling back to relay, and logs a privacy-safe diagnostic (`path <n> direct probe from different ip`) if a peer's carrier uses a multi-IP CGNAT pool.
- **Non-blocking UI overlay presentation (`rexglue-sdk` `5599169c`, `d45e9083`):** Double-buffers ImGui overlay draw lists on the UI thread so the present thread no longer blocks in `RunSynchronous` when F7, Esc menu, or other overlays are visible, cutting overlay-open present wait by ~84% (`47-52 -> 7-9 us` median, `86-140 -> 12-19 us` p99) and preventing frame freezes during window drag/resize (`DOA4_ASYNC_OVERLAY=0` to disable).
- **Direct GekkoNet transport path (`DOA4_DIRECT_NET=0` to disable):** Sends and drains non-blocking GekkoNet UDP packets directly on the game thread when the network simulator is off and reuses scratch packet buffers, cutting one-way transport latency by ~49-58% (`19.5-21.2 -> 10.3-10.5 us` median, `65-69 -> 29-33 us` p99) and transport heap allocations per packet by ~98% (`5.07 -> 0.10`).
- **Bit-exact native cloth-collision kernels (`DOA4_NATIVE_CLOTH=0` to disable):** Replaced the five hottest cloth-collision guest functions (`0x8235D4A0`, `0x82364700`, `0x82361E58`, `0x82366CC0`, `0x82358698`) with bit-exact native C++ implementations verified byte-for-byte across 211 million real calls and all 7 scripted fights (51,609 frames, 0 mismatches), cutting worker CPU cycles by 19.9-29.0% and total process CPU by 7.3-9.6%.
- **Bit-exact native morph-target vertex blending (`sub_82375330`):** Replaced the hot morph-target blending loop with bit-exact native C++ (verified across 7 scripted fights / 51,609 frames, 0 mismatches), cutting worker CPU cycles by 7.1-13.4%, total process CPU by 3.1-5.4%, and worker wait p99 by 16.7-28.6%.
- **Profile-Guided Optimization (PGO):** Refreshed the LLVM 23.1.4 PGO profile (`pgo/doa4.profdata`) for `0.4.28`.

### Fixed
- **DOA3 and DOA2U shadows, glass reflections, and water reflections:** Mapped DOA2U/DOA3 `shader_type == 2` submeshes to reflection VS mode 1 (`0x821C9C60`) in `sub_82474818` and redirected missing Section 2/3 reflection streams and legacy DOA3 extruded stencil-prism Section 4 meshes in `sub_82354160`, restoring proper cast shadows, glass reflections, and water reflections across all existing DOA3 and DOA2U costumes with zero re-import.
- **Extras costume reflections and shadows (Kokoro kimonos `hak03`/`hak08`, Helena opera dress `hel03`, Christie cutscene costume `cri05`):** Added Christie `cri05` reflection/shadow copies (`chrthree.afs` 64/65) and slim copy hardening (special thanks to **Moonalesca (Moon)** for PR #31), upgraded all four Extras costumes to `kSlimV2` (`4000/2500` targets with global seam welding, joint overlap, and covered-skin tuck), removed floating torso-welded eyeballs, fixed Kokoro's disembodied T-pose forearms, and rigged Kokoro's outer kimono skirt to hips (`0x9002`).
- **Kyoto in Bloom (Day & Night) water reflections:** Lifted retail DOA4's 5-character framerate throttle inside `sub_82616768` / `sub_82629398` (restoring exact guest bytes on return) so all matchups render full canal water reflections.
- **DOA2U and DOA3 Story Mode / facial expression closed-eye bug:** Sanitizes legacy DOA2U/DOA3 `APA[1]` `req >= 100` eye expression mappings that closed upper eyelids (`>= 45%` of blink, affecting 53 heads across Kasumi, Ayane, Ein, Hayate, and Tina) back to neutral open eyes at model load while preserving normal blinks, winks, and open-eyed expressions.
- **Keyboard control bindings (issue #56):** Handled multi-key defaults, validated keyboard binds, and allowed binding standalone left/right modifier keys and NumpadPeriod (`rexglue-sdk` `e9133f30`).
- **Intermittent online start-up desync (`0x834C2020` / `stage_HazardBodyPoolT30`):** Zeroed all non-preserved 64-bit guest thread registers (`r0-r31`, `ctr`, `reserved`, `f0-f31`) at `xstart` and `XapiThreadStartup` so uninitialized upper bytes of `PPCRegister` (host heap garbage left by `union Register` aggregate zero-init) can no longer spill through the CRT stack into `.data` and desync online matches (`0/31` dirty boots vs `2/30` baseline).

## 0.4.27 (2026-12-11)

### Added
- **Offline Easy difficulty:** Enabled DOA4's Easy difficulty across all five offline Game Settings screens (Story, Time Attack, Survival, Team Battle, Versus) in all 8 languages, backed by a dedicated beginner-friendly AI behavior table and gentler per-mode difficulty curves while supporting Story and Time Attack character/costume unlocks (Normal, Hard, Very Hard, and online play are unchanged).
- **Original Chrome Blade app icon:** Replaced the application icon with an original vector Chrome Blade emblem (`assets/doa4.ico` / `assets/doa4_icon_512.png`).

### Improved
- **DOA ONLINE P2P against symmetric-NAT peers:** The room carrier now learns a peer's observed source port when an authenticated direct probe arrives from a different port on that member's server-reported IP while on relay (preserving the learned port across room roster updates and leaving active direct paths untouched), enabling direct P2P instead of relay when symmetric-NAT / tethered players match against open, full-cone, or port-forwarded peers.
- **GPU upload hoisting by segment (`rexglue-sdk` `bbbee9d1`):** Batches mid-frame shared-memory GPU copies into 4-5 hazard-tracked segment starts per frame while preserving request-time CPU captures, cutting steady-state GPU frame time by 41-62% (`tag_b` 2.45 -> 0.94 ms, `single_savanna` 1.65 -> 0.97 ms) without stale-hair artefacts.
- **GPU-thread CPU overhead (`rexglue-sdk` `962db0de`, `a2d7a9a5`):** Batched 2-frame watch-ahead page protection with a lockless no-upload fast path, added a kernel-watched guest `IM_LOAD` shader cache, per-fetch texture-key caching, and bulk plain-register copies - reducing GPU-thread CPU cycles by ~21% on top of upload hoisting (~30-33% cumulative).
- **Soft physical write-watch & `PageEntry` Windows ABI fix (`rexglue-sdk` `aa336705`, `4b3d4865`, `dfe27dd7`):** Fixed a 64-bit bitfield overflow in `PageEntry` that dropped cheap-protect's host-writable mark on Windows/Proton, enabled cheap-protect by default, and ported `soft_physical_watch` - cutting title `VirtualProtect` calls by 96.6-99.6% and worker CPU cycles by 4-8% (with projected ~2.6-2.7 ms/frame savings on Proton heavy stages).
- **Direct GPU-thread Present (`rexglue-sdk` `36f1b61d`..`210e5889`):** Presents directly from the command-processor thread when no visible overlay is drawing (ignoring invisible registered dialogs such as the idle achievement toast), cutting `swap -> Present` hand-off by ~0.10 ms (hand-offs >0.5 ms down 92%: 117 -> 9) for ~1.2 ms lower offline pad-to-Present latency vs `0.3.10` (`19.16 / 19.89 / 20.47 ms`).
- **Recompiler register-local codegen (`ctr`/`cr`/`xer`/`reserved_as_local`):** Regenerated all 23,755 guest functions after auditing every hook and register read, cutting worker CPU cycles by 12-18%, main-thread CPU cycles by 6-12%, and executable size by 8.2% (`48.68 -> 44.69 MB`) with 0 digest mismatches across all 7 scripted fights.
- **Profile-Guided Optimization (PGO):** Refreshed the LLVM 23.1.4 PGO profile (`pgo/doa4.profdata`) for `0.4.27` (on top of the new codegen, SDK optimizations, Easy mode, and app icon), cutting process CPU time by 4.3-8.5%, GPU-thread CPU time by 8.0-13.3%, and executable size by a further 1.4% (`44.70 -> 44.05 MB`) with 0 digest mismatches and clean D3D12 debug-layer validation.

### Fixed
- **DOA ONLINE host migration (rooms no longer disband when host leaves or drops):** Kept multi-player rooms alive across both clean host departures and host timeouts/crashes while preserving UDP direct/relay connections, custom costume catalogs, and in-progress spectated matches. The game's promoted host now claims the existing room in place via `ROOM_CLAIM` (with retry handling and clean fallback) so remaining players stay together in the lobby instead of being booted back to the avatar screen.
- **Asleep-monitor / headless CPU spin (`rexglue-sdk` `483e206f`):** Paced `DXGI UI Tick` when `WaitForVBlank` returns immediately while displays are asleep or headless, cutting UI-tick thread CPU by 99.8% (saving a full CPU core) while preserving normal vblank waits on awake monitors.

### Performance Benchmark (0.4.26 -> 0.4.27)
Headless, muted interleaved A/B benchmark of the shipped Windows x64 releases (`2` pairs per script, `DOA4_RP=off`, `DOA4_GX=timing`, steady-state mean):

| Script | GPU Frame Time | GPU Upload | GPU Thread CPU | Process CPU | Worker Threads |
|---|---:|---:|---:|---:|---:|
| **`tag_b`** | `2.49 -> 0.94 ms` (**-62.4%**) | `1.39 -> 0.10 ms` (**-92.5%**) | `2.84 -> 2.21 ms` (**-22.0%**) | `11.40 -> 9.49 ms` (**-16.8%**) | `-17.9%` cycles |
| **`single_savanna`** | `1.59 -> 0.93 ms` (**-41.9%**) | `0.59 -> 0.06 ms` (**-89.1%**) | `2.82 -> 2.15 ms` (**-23.7%**) | `9.61 -> 7.59 ms` (**-21.0%**) | `-19.2%` cycles |
| **`single_playground`** | `3.92 -> 1.16 ms` (**-70.3%**) | `2.12 -> 0.17 ms` (**-92.0%**) | `3.90 -> 2.99 ms` (**-23.3%**) | `13.10 -> 10.51 ms` (**-19.8%**) | `-26.4%` cycles |

- **Binary & package size:** `dead_or_alive_4.exe` `48.22 -> 44.12 MB` (**-8.5%**); Windows release `.zip` `24.36 -> 23.44 MB` (**-3.8%**).
- **Determinism:** 100% bit-identical `game_obj` and `netmatch` digests across all 22,545 measured frames (`tag_b`: 7,739; `single_savanna`: 7,573; `single_playground`: 7,233; 0 mismatches).

## 0.4.26 (2026-12-10)

### Added
- **Ultrawide (`21:9` / `32:9`) & skippable story endings (PR #33, Moonalesca):** Added `21:9` and `32:9` aspect ratio options in Esc -> Game (with live hitbox viewport alignment and edge-to-edge HUD backdrop gradients) and a live **Skip story endings on first playthrough** toggle.
- **PlayStation, Nintendo Switch, and Steam Controller button prompts (PR #34 & PR #38, Moonalesca):** Added **PlayStation (DualShock 4 colours)**, **PlayStation (DualSense white)**, **Nintendo Switch**, and **Steam Controller** prompt styles in Esc -> Controls via an in-memory `spr.afs` overlay. Prompts automatically match your connected controller at startup until you choose a style manually, and Sparring Command List `F`/`P`/`K` balls stay cleanly separated from controller icons with retail colour coding.
- **Mute BGM toggle:** Added a **Mute BGM** toggle beside Volume in Esc -> Game that mutes background music only while leaving SFX and character voices intact.
- **Two-way Age sync:** Synced the Esc -> Extras **Age** slider (`1-99`) with the in-game Options **Age** setting (`13-99`) so both always stay aligned.
- **Collapsible Esc menu sections & Star on GitHub button:** Added collapsible groups across the Game, Controls, and Extras tabs with automatic window resizing on expand, plus a non-intrusive **Star on GitHub** button in the Esc menu footer.

### Fixed
- **3P/4P online Tag Battle spectator crash:** Guarded the Tag partner-change check (`sub_82305728`) and pad-to-action translator (`sub_822F0098`) against unassigned spectator pad-config IDs (`0xFF`) so pressing buttons while spectating a 3-player or 4-player online Tag match no longer crashes the game.
- **Free Camera pause timer & Battle Viewer replay pause:** Freezing gameplay in Free Camera now also freezes the match round timer, round-transition countdowns, and Battle Viewer replay playback (while keeping `+1` frame step working in sync).

### Improved
- **Profile-Guided Optimization (PGO):** Refreshed the LLVM 23.1.4 PGO profile (`pgo/doa4.profdata`) for `0.4.26`.

### Credits
- Special thanks to **Moonalesca (Moon)** for PR #33 (ultrawide & skippable story endings), PR #34 (PlayStation & Nintendo Switch button prompts), and PR #38 (Steam Controller button prompts)!

## 0.4.25 (2026-12-09)

### Added
- **Jann Lee Taunt 3 (`88 F+P+K` / `8a`):** Restored Jann Lee's retail CPU-only taunt (move `0x131`) to his base kit as **Taunt 3**, added to his Command List and Command Training without replacing any existing taunts.
- **Time Attack (Tag) - All Stages:** Native DOA4 stage-pool prompt for Tag Time Attack with all 16 stages, dedicated World Ranking views (`Y` toggle), and a separate offline local PB leaderboard in Records.
- **Selectable lower-tier & Story stage variants:** Press Up/Down on Stage Select to pick lower tiers of multi-tier stages (with preview camera orbits and tier badges) as well as Story burning variants for DOATEC Great Hall and Tritower Heliport (including Random Select support).
- **Portable default layout & zip-based Windows updater:** Defaults saves and game files beside the executable with a first-launch merge prompt for legacy folders, and switches Windows in-game updates to zip-based staging.
- **Linux in-game Check for Updates & self-updater:** Native Linux release downloads, tar extraction, and rollback-safe executable/symlink swaps.
- **Editable offline local player name (`doa4_player_name`):** Customize your local offline display name in the menu.

### Fixed
- **DOA ONLINE spectator smoothness under packet loss:** Added staggered spectator resends, ring-stall skip recovery, and late-rewind guards.
- **Alpha-152 Tag character select:** Fixed P2 and P4 preview rendering when selecting Alpha-152 in Tag Battle.

### Improved
- **Profile-Guided Optimization (PGO):** Refreshed the LLVM 23.1.4 PGO profile (`pgo/doa4.profdata`) for `0.4.25`.

## 0.4.24 (2026-12-08)

### Holiday Event
- **10,000 bonus Zack Cash:** Sign in to DOA ONLINE during the Holiday Event (active through January 8, 2027) to receive a **10,000 Zack Cash** holiday gift.
- **Free Winter Wonderland lobby:** Claim the **Winter Wonderland** lobby for free at Zack's Shop (if you already own Winter Wonderland, Nikki lets you pick another lobby of your choice instead).
- **2x Zack Cash rewards from online play:** Earn **2x (200%) Zack Cash** rewards from DOA ONLINE matches and room play.

### Added
- **Free-roam camera mode (`F1` or `L3 + R3`, Esc -> Controls -> Free Camera):** Offline-only 3D fly camera with full noclip through walls, floors, and stage transitions (such as flying down to the lower Temple tier), native pause (`Start` / `P`), +1 frame step (`Y` / `.`), `0.25x` / `0.50x` / `1x` / `2x` speed tiers (`D-Pad Left/Right` or `-` / `=`), `4x` speed boost (`A` / `Shift`), full-quality photo capture (`X` / `F12`), clean-view 2D HUD toggle (`L3` / `U`), toggleable on-screen controls HUD (`B` / `H`), adjustable look sensitivity slider, and remappable controller/keyboard bindings in the Controls tab. Strictly disabled during online play.
- **Jitter-aware DOA ONLINE room Auto delay (`1-10` frames):** Uses 25-sample p90 RTT tracking for room Auto delay selection (extended up to 10 frames), previews jitter-aware Auto delay in the UI, and removes the match-box border for a cleaner HUD.

### Fixed
- **Deterministic worker lanes in DOA ONLINE rooms:** Runs deterministic worker-lane scheduling during online room matches to prevent multi-thread divergence.
- **Tag spectator stage-tier and hazard sync:** Syncs stage tier and hazards in the Tag spectator relay trailer so spectators stay aligned across multi-tier transitions.
- **Setup `--game_data_root` override & costume pointer guard (issue #48):** Overrides `--game_data_root` at runtime, rejects all non-`kOk` game-files verdicts cleanly, and guards costume table pointers.

### Improved
- **Profile-Guided Optimization (PGO):** Refreshed the LLVM 23.1.4 PGO profile (`pgo/doa4.profdata`) for `0.4.24`.

## 0.4.23 (2026-12-07)

### Added
- **Live hitbox / hurtbox overlay (`F10` or Esc -> Game tab):** Toggleable local-only overlay that draws live 3D hurtboxes (yellow) and active hitboxes (red) during matches, automatically hiding on menus and pause screens. Strictly read-only on guest memory and host-only so other players in online matches or lobbies never see it.

### Fixed
- **Missing or low-volume character voices and music in XMA1 streams:** Fixed ReXGlue's XMA1 decoder (`XmaContext`) handling of 15-bit frame headers split across 2 KB packet boundaries so voice and music packets are no longer dropped mid-session.
- **Avatar Lobby chat & lobby name keyboard prompt:** Fixed `XamInputGetKeystrokeEx` to return `X_ERROR_DEVICE_NOT_CONNECTED` for keyboard-only queries when keyboard passthrough is disabled, restoring the `XamShowKeyboardUI` prompt when holding X in Avatar Lobby or entering a lobby name.
- **Bloom grid artifacts at high resolution scaling (issue #45):** Ported Xenia Canary's `draw_resolution_scale_threshold` for host render targets (D3D12 and Vulkan) and defaulted it to `320` for DOA4 so low-resolution bloom passes render cleanly at native scale without grid artifacts.
- **Tag-in softlock on multi-tier stages (`All stages in Tag battle`):** Cleared stale stage-fall and stage-transition state (`0x83033B94`, `0x831019EC`, `0x831019F1`, `0x83101660`) for the entering side in `sub_8250A7B0` so incoming tag partners no longer freeze mid-entry with the round timer and pause menu locked on non-Tag stages such as DOATEC Great Hall.
- **Randomly dropped hit SFX, pain voices, and announcer lines:** Fixed ReXGlue's `ObjectTable::ResolveObject` to validate a sentinel in `X_DISPATCH_HEADER::wait_list_flink` for guest-owned kernel objects, so inline `X_KEVENT` stop-notification structs reused by XACT no longer inherit a stale signaled state from a finished cue and destroy new voices 0 ms after starting.

## 0.4.22 (2026-12-06)

### Added
- **Ready-to-download Linux x86-64 release (`DOA4-alpha-v0.4.22-Linux-x64.tar.gz`) with Windows-Linux cross-play:** Every release now ships a portable Linux x86-64 archive built on Ubuntu 22.04 (compatible with Ubuntu 22.04+, Debian 12+, SteamOS / Steam Deck, Fedora, and Arch) alongside the Windows zip, with bundled runtime libraries and full cross-play with Windows in both DOA ONLINE and Direct Netplay.

### Fixed
- **Lobby costume list overflow (PR #37, Moonalesca):** Reduced the windowed costume list from 15 rows to 13 rows so it stays cleanly inside the character preview frame.
- **Clang 18 `select_window` range check (PR #35, Moonalesca):** `GameId` now reads from a lookup table so Clang 18 cannot fold the bounds check into the index calculation.
- **Game files verification & startup crash guard (issue #39):** Verify `default.xex` SHA-1 when launched with `--game_data_root` and guard `CaptureRetailCostumeMax` pointers.
- **Setup screen clarity (issue #41):** Added "or" between the ISO and folder source buttons and passed per-game ISO dialog titles.
- **Linux updater SHA-256 build:** Replaced the removed `picosha2` header with the built-in portable SHA-256 implementation so Linux builds compile cleanly.

### Credits
- Special thanks to **Moonalesca (Moon)** for PR #35 and PR #37!

## 0.4.21 (2026-12-06)

### Fixed
- **Post-match D3D12 device-lost crash on stale texture descriptors:** Added a `D3DDevice_SetTexture` descriptor guard (`[doa4][TEXGUARD]`) that rejects stale or overwritten `D3DTexture` pointers before bind-count mutation or GPU submission, and hardened ReXGlue's `TextureCache` to reject invalid 1D/3D/Cube fetch constant flags, 0-byte-per-block formats, and textures whose base or mip footprint exceeds the 512 MB Xbox 360 physical address space.

## 0.4.2 (2026-12-06)

> **Updating from 0.4.0 or earlier:** Players still on `0.4.0` or older must manually download `DOA4-alpha-v0.4.2-Windows-x64.zip` from GitHub Releases and extract it over their existing game folder (the old `rexruntime.dll` can be deleted). Players already on `0.4.1` can update automatically via **Check for Updates** in the Online tab.

### Fixed
- **VSync off, 120/240 FPS unlocked frame rate, and intro movie / attract scenes:** Split host presentation VSync (`gpu.present_vsync`, default off) from the Xbox 360 60 Hz guest vblank clock (`gpu.vsync`, default on) and updated the `present_vsync` setting alias. Unchecking VSync in the Esc menu (or enabling 120/240 FPS / Unlocked) no longer uncaps the guest simulation clock to 200-600+ FPS, fixing runaway game speed, broken 120+ FPS prediction, and broken opening movie / intro attract scenes.
- **DXGI waitable swapchain scope:** Enabled `DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT` (`SetMaximumFrameLatency(1)`) only when host VSync is active at 60 FPS, keeping immediate tearing presentation clean at 120/240 FPS and VSync-off.

### Improved
- **Profile-Guided Optimization (PGO):** Added a fresh LLVM 23.1.4 PGO profile (`pgo/doa4.profdata`) trained on ReXGlue v0.13.0 for `0.4.2`.

### Notes
- **Extended FPS (120 / 240 / Unlocked) & render scale:** Some high render/resolution scale combinations (such as 4x) intentionally stand down to 60 FPS by design whenever the GPU does not have enough headroom inside the 16.67 ms 60 Hz budget, protecting game speed. Use 1x-3x resolution scale for 120/240 FPS in fights (menus stay at 60 FPS by design).

## 0.4.1 (2026-12-05)

### New
- **ReXGlue v0.13.0 runtime upgrade & codegen optimizations:** Upgraded from ReXGlue v0.8.0 to ReXGlue v0.13.0 with modular runtime DLLs, manifest-driven in-app updater (`SHA256SUMS.txt`), `dirty_blocks_` frame-end GPU optimization, ported `gpu_submit_snapshot`, and regenerated PowerPC codegen that removes over 3,000 redundant FP flush-mode toggles from prologue/epilogue loads and stores.
- **5.8x faster DOA2U costume importer (`DOA2U-importer-0d0bec27f184.zip`):** Vectorized NumPy texture decoding, persistent conversion worker pool, in-process AFS extraction, skeleton/machine caching, and faster neutral-fit refinement cut full cold imports (255 costumes) from **9m 42s to 1m 40s** (-82.8%) and warm re-imports from **~26s to 6.4s** (-75.5%) with 100% byte-identical output.
- **Per-character `RANDOM` costume slot:** Every character's costume list (main select and in-room `< RANDOM >` quick picker) now ends with a `RANDOM` option that rolls from all unlocked and installed costumes (including retail and DOA2U hairstyles, preserving Leon's original DOA2U glasses on `leo03`/`leo04`/`leo06` and respecting DOA2U underwear confirm buttons), stays spoiler-free until match load, and re-rolls automatically on offline Versus **Fight Again** rematches.

### Fixed & Improved
- **Lower frame latency & GPU/CPU overhead:** Added DXGI waitable swapchain (`SetMaximumFrameLatency(1)`), persistent fence event for unlocked FPS, Windows `REX_CHEAP_PHYSICAL_PROTECT=1` default (opt out with `0`), command processor `WAIT_REG_MEM`/`NOP`/`MEM_WRITE` fast paths, presenter frame-time clamping, trimmed guest/middleware idle waits, and native soft-body collision optimization. Also added opt-in `doa4_low_latency_sync` and `doa4_disable_native_msaa` cvars.
- **XMA audio fixes:** Fixed XMA loop end offset, input buffer wrap handling, sub-packet bit-offset clamping, lockstep ring buffering, and removed XMA lock/unlock log spam.
- **DOA ONLINE & costume/move-guard hardening:** Fixed online match input/delay hooks (`sub_8242F558`), spectator XZ convergence, command buffer pre-reserve, unconditional DOA2U `swap_lock` protection + chain bounds, move-guard validation, and costume slot edge cases.

### Performance Benchmark (`0.4.1` vs `0.4.0`)
Measured head-to-head on a quiet PC (`single.txt` 6,994-frame scripted fight, 2x render scale, warm shader caches, 2 repeats each, `0.4.1` non-PGO vs shipped `0.4.0` PGO):
- **GPU frame time (2x VSync On):** `6.99 ms` -> **`2.54 ms`** (**-63.7%**; draw `-36.4%`, resolve `-96.1%`)
- **GPU thread CPU:** `3.14 ms/f` -> **`2.46 ms/f`** (**-21.6%**) with **-23.1%** fewer GPU submissions per 600 frames
- **Total CPU time:** `92.84 s` -> **`71.76 s`** (**-22.7%**, `-10.3%` main-thread fight cycles)
- **Peak RAM (RSS):** `1,020 MB` -> **`862 MB`** (**-15.5%**, -159 MB; `-19.4%` / -207 MB with VSync Off)

## 0.4.0 (2026-12-05)

### New
- **Unlocked frame rate (120 / 240 FPS):** Added a **Frame rate** option in the Esc menu's **Graphics** tab (with live predicted presentation, 4-bone skinning and shadow prediction, adaptive `BudgetGuard`, and an `F7` presented FPS readout). Works in offline play and DOA4 Online PC netplay sessions (available up to 3x resolution scale; 4x cleanly stands down to 60 FPS).
- **Custom costumes in DOA ONLINE rooms:** Colour costumes, DOAX2 swimsuits, DOA2U outfits (including hairstyles, underwear variants, and accessories), and unlocked Extras costumes now work across all DOA ONLINE room modes (Single, Survival, Team, Tournament, Tag, Spectators, and the in-room quick Change Character picker).
- **Per-player costume catalog sync (`kProto = 2`):** Players exchange compact costume catalogs over the server before room membership updates, so anyone who owns the same custom costume renders it regardless of install order while players without it seamlessly see COS. 1 without dummy slots or desyncs.
- **Mixed-match scene RNG synchronization:** When any active fighter wears a non-retail costume in a DOA ONLINE room, the scene generator is deterministically resynchronized on every fight step while retail-only matches remain byte-identical.
- **Post-match fighter ready-up / back-out confirmation in DOA ONLINE rooms:** Both fighters now confirm ready-up (or back out) between matches with a 15-second countdown and HUD icons so AFK players no longer stall the room.
- **Spectator camera icon toggle:** Press the controller **Back** button while spectating in a DOA ONLINE room to toggle the spectator camera icon.

### Fixed
- **DOA ONLINE avatar lobby chat:** Implemented `XUserMuteListQuery` (`XLIVEBASE 0x0005800E`), fixing typing/sending and receiving chat messages in DOA ONLINE avatar lobbies.
- **DOA2U costume importer crash with system Python 3.12 installed (#30):** Isolated all conversion worker and step subprocesses (`-X utf8 -E -s -B`) so a system Python 3.12 installation's Windows Registry `PythonPath` can no longer break the bundled Python's `ctypes`/`numpy` import (`DOA2U-importer-49481d58de5b.zip`).
- **Remote player leave / lobby disconnect bug in DOA ONLINE rooms:** Players no longer get kicked out of their own room or crash the lobby when another member leaves.
- **Server display name filter:** Tightened server-side name filtering against slurs, lookalike characters, and bypasses.

## 0.3.10 (2026-12-04)

### Fixed
- **High-ping DOA ONLINE match slowdown (6+ frame delay):** Widened the type-9 input accept window across all match delays (1-10) so early Send-Before-Wait inputs are no longer dropped when a peer is ahead, eliminating the ~27 fps resend-loop slowdown at 6+ frame delay.
- **Public lobby search player counts:** Lobby search results now show live player counts (e.g. `1/8`, `2/8`) from the server instead of always displaying `0/8`.

### Changed
- **Default online lobby rules:** New online lobbies (and pressing **Default** on Create Match) now default to **Single Match**, **60 seconds**, **Largest** health bar, and **Best of 5 (first to 3 rounds)**.

## 0.3.9 (2026-12-04)

**Join the Discord: [discord.gg/3VtKVreXww](https://discord.gg/3VtKVreXww)**

### Special Thanks
- **Major thanks to NoRain211** for helping with development and driving rapid, major optimizations across the
  project, spanning both netcode and CPU/GPU performance.

### New
- **DOA ONLINE is back (public lobbies, rooms, and leaderboards).** Pick **DOA ONLINE** on MODE SELECT to join public
  rooms of up to 6 players and compete on live online leaderboards (Survival, Time Attack, and more; Popularity and
  Strength rankings are not available yet). Nothing to configure and no Xbox account needed. All retail DOA4 characters,
  costumes, and stages are unlocked inside DOA ONLINE rooms (your own save is untouched; extra/imported costumes are
  offline-only for now and planned for DOA ONLINE in a future update). Public lobby matches are ranked; private
  lobby-code matches (Esc menu > **Online**) still work as before and are unranked. There is no voice chat (text chat
  works in the avatar lobby). You can set a custom **Gamertag** (1-15 letters, numbers, and single spaces) and view
  everyone's ping and input delay in the **Online** tab.
- **Lower input delay (down to 1 frame) and smoother online play.** Both public DOA ONLINE rooms (including 3-4 player
  Tag) and private lobby-code matches now cut input delay by **1 to 2 frames** while holding a steady 60 fps. Manual
  input delay now ranges from **1 to 8 frames** (previously 2 to 8), and **Auto** picks lower delay across every ping
  tier. A compact in-match **Ping & Delay** HUD now shows at the top of the screen during online fights (toggle with
  **F9** or in the **Online** tab), and online audio now smoothly slows down instead of crackling during laggy matches
  (Esc menu > **Game** > **Slow the sound with the game (online)**).
- **DOA2U costumes (from your own NTSC Dead or Alive 2 Ultimate disc/folder).** Import DOA2U costumes during first-time
  setup or from Esc menu > **Extras** > **Import DOA2U costumes...**. The first import downloads the importer tool once
  (~171 MB) and builds the costumes on your PC (~9-11 minutes on a fast PC; re-imports take ~20 seconds). Offline and
  Windows only for now. Built on the DOA2U model editor and import tool by cambion0685 (Discord), used with permission.
- **58 DOAX2 swimsuits (+24 new).** The DOAX2 swimsuit import now builds 58 swimsuits from your USA DOAX2 disc/folder
  (~535 MB in your saves folder). If you imported the old 34, use **Import again...** in the **Extras** tab to add the
  new ones.
- **Controller menu support, rebindable hotkeys, and quality-of-life upgrades.**
  - Open and navigate the Esc menu with your controller (Xbox / PS button, Series Share, or PS touchpad; requires default
    SDL input).
  - Rebind all game hotkeys under **Controls > Hotkeys**, and toggle fullscreen/windowed anytime with **F11**.
  - **Quit Game** now asks for confirmation before closing.
  - **Alpha-152's teleport light** now matches her colour costumes (including Tag, online, and replays).
  - **RecompLauncher** support (`DOA4-<tag>-Windows-x64.zip` includes `recomplauncher.json`).
  - Improved connection troubleshooting: automatic PCP / NAT-PMP router fallback, better port traversal for strict
    routers, clear router/connection hints in the **Online** tab, and a **Read release notes** button.

### Performance & Netcode Benchmarks

Measured against the previous local 0.3.9 build on the test PC (Ryzen 7 9800X3D, RTX 5070, 1440p / 2x render scale):

- **Netcode & Input Delay:**
  - **1-frame delay (16.7 ms) on low ping:** Live 20 ms ping matches held **60.4 fps** with **99.95% stall-free play**
    (only 4 brief stalls across a full ~7,500-frame match) and **0 desyncs**.
  - **Much smoother on high ping:** At 116 ms ping pushed down to 3-frame delay, match stalls dropped by **80.4%**
    (1,338 -> 262 stalls) and match speed rose **+14.1%** (51.35 -> 58.60 ticks/s), with **0 desyncs** across 14,988
    live test frames.

  | Ping | Previous Auto delay | New Auto delay | Saved |
  |---|---|---|---|
  | <= 25 ms (LAN / local fiber) | 2 frames (33.3 ms) | **1 frame (16.7 ms)** | **-16.7 ms (-50%)** |
  | 26-65 ms (regional) | 3 frames (50.0 ms) | **2 frames (33.3 ms)** | **-16.7 ms (-33%)** |
  | 66-105 ms (cross-region) | 4-5 frames (66.7-83.3 ms) | **3 frames (50.0 ms)** | **-16.7 to -33.3 ms** |
  | 106-140 ms (long-distance) | 5 frames (83.3 ms) | **4 frames (66.7 ms)** | **-16.7 ms (-20%)** |
  | 141-175 ms | 6 frames (100.0 ms) | **5 frames (83.3 ms)** | **-16.7 ms (-17%)** |
  | 176-210 ms | 7 frames (116.7 ms) | **6 frames (100.0 ms)** | **-16.7 ms (-14%)** |
  | 211-245 ms | 8 frames (133.3 ms) | **7 frames (116.7 ms)** | **-16.7 ms (-13%)** |
  | > 245 ms | 8 frames (133.3 ms) | **8 frames (133.3 ms)** | -- |

  *(In DOA ONLINE rooms, the room host's Auto/Manual setting decides when they fight; when spectating, fighters who all
  choose a lower Manual delay use the highest of their picks. If a match ever feels like slow motion, raise Manual delay
  by 1 frame.)*
- **GPU:** **20.8% less total GPU time per frame** overall (3.68 ms -> 2.92 ms), **66.1% faster EDRAM frame resolve**
  (1.11 ms -> 0.38 ms) by only reading back frames from the GPU when taking a photo instead of every frame, and
  **14.7% fewer D3D12 command submissions** per 600 frames (2,098 -> 1,790).
- **CPU & Graphics Thread:** **18.4% less graphics-thread CPU time** per frame (4.28 ms -> 3.49 ms), **12.7% lower
  main-thread CPU cycles**, **9.3% lower background worker CPU cycles**, and **27.3% lower p99 stage-wait latency**
  (2.75 ms -> 2.00 ms) from caching SDK readback settings, scoping strict floating-point flags to guest/audio code,
  trimming the GPU worker idle spin-wait, faster host math, and reduced per-frame overlay/menu overhead (6,995 / 6,995
  frames bit-identical across all 13 determinism regions).
- **Online Server & Logs:** Online relay packet forwarding is **2.3x faster** (**-56.9%** CPU time, zero memory
  allocations per packet), connection auth is **1.6x-1.8x faster**, and room lookups under load are **1.9x faster**
  (verified live across 37,994 relayed UDP packets with 0 errors and 12/12 Go race-detector packages passing). Client
  online log files are also **94.3% smaller** (13,649 harmless background warnings eliminated).

### Fixed
- **Crash message when closing the game window (issue #22).** Closing the window no longer triggers a spurious crash /
  access-violation error during shutdown.
- **Esc menu clipping.** Long status messages on the **Online** tab now wrap cleanly instead of pushing the menu off the
  right edge of the window.
- **Settings file corruption in the F4 overlay.** **Save to config** now properly saves paths containing quotes or
  backslashes (such as custom photo folders).

### Known issues
- **Rare desync in DOA ONLINE rooms.** In testing at high simulated ping (150 ms) with aggressive delay, a DOA ONLINE
  room match can rarely go out of sync partway through a fight. If this happens to you, please open an issue with the
  match time and your ping.

## 0.3.8 (2026-11-24)

### New
- **No AVX2 needed any more (issue #18).** The game now runs on CPUs with SSE4.2 (Intel Core from 2008 / AMD FX from 2011). Tested by a player on an AMD FX-8350. About 1 % more CPU on newer CPUs.
- **Heavy stages under Linux/Proton: less time in a memory call.** On Safari and the Experimental Playground the
  game changes the protection of its animation buffers about 170 to 190 times a frame. Under Proton each of those
  calls cost 37 to 39 microseconds on a tester's PC (about 2.4 on the developer's Windows PC). The game now skips
  the host's part of the call where the host's protection would not change or would only become stricter. In the
  tester's runs (on a test build with the same change) the main thread's
  wait for the background jobs fell from 12.7 to 8.8 ms a frame on Safari and from 14.0 to 10.7 ms on the
  Playground; the game's state was identical with the change off and on. On Windows the call was already cheap.
  If anything misbehaves, `cheap_physical_protect = false` in `dead_or_alive_4.toml` goes back to 0.3.7's
  behaviour.
- **Turn controller vibration off** ([issue #25](https://github.com/dwreckgg/doa4-online/issues/25)). Esc menu >
  Controls: under Player 1 to 4, a "Vibration" box for each controller slot (on by default). Off means that pad never
  rumbles; unticking it during a rumble stops it at once. It is your own setting: online, the other player's game is
  not affected.
- **Colour costumes for Alpha-152 and Spartan-458** ([issue #13](https://github.com/dwreckgg/doa4-online/issues/13)).
  Alpha-152: COS. 2 red (it was a copy of COS. 1), COS. 3 blue and COS. 4 lilac. Spartan-458: COS. 8 Halo 3 pink,
  COS. 9 Halo 3 orchid, COS. 10 Halo 2 orange and COS. 11 Halo 2 cyan, after her seven own costumes. No game data is
  in the release: at the first start the game makes them from your own DOA4 files (about a second, while the window
  title says "Preparing colour costumes") into a `colour_costumes` folder in your saves folder, about 86 MB. They are
  in every online session, for both players. A PC that could not make one shows a stand-in for it and still plays
  the same match.
  **These colours are not final, and feedback is welcome.** None of these costumes are meant to stay exactly as they
  are in this release; they are open to change. Alpha-152's colours are based on her costume colours in DOA
  Dimensions, but her costume there is less transparent than in this game, which changes how the colours look, so
  they may not carry over as well as hoped.
  Tell us what you think of the Alpha-152 and Spartan-458 colours on the subreddit
  [r/doa4online](https://www.reddit.com/r/doa4online) or on
  [issue #13](https://github.com/dwreckgg/doa4-online/issues/13), the request for more Alpha-152 colours.
- **"Vanilla DoA4 content only"** (Esc menu > Extras, at the top). While it is on (it applies after a restart), the
  costume select screen leaves out the colour costumes and the DOAX2 swimsuits, and the swimsuit import is off.
  Nothing is deleted, and the game tweaks, the extra costumes and the "Age:" box follow their own boxes as before. It
  only changes the game you start: an online session ignores it, and it is not sent to the other player.
- **Extras costumes: proper reflections and shadows.** Helena's opera dress and Kokoro's pink and blue kimonos
  (unlocked in the Esc menu's Extras tab) showed a plain stand-in body in stage reflections (the DOATEC Great Hall
  glass, the Waterfall Valley water), and their shadows had no long skirt or sleeves. At start-up the game now builds
  proper reflection and shadow copies of these three costumes from your own DOA4 files (no game data is in the
  release). They are built only at start-up, so the Extras tab now says so under those boxes and shows a "Restart
  now" button after you tick one. If a selected costume's copies could not be built or installed, a match with them
  (online, record or replay) is refused with a message saying so, instead of starting with a picture that differs
  between the players; untick the extra-costume boxes (online: on the host) or check the game files, then restart.
- **"Age:" box and slider for breast movement** (Esc menu > Extras > Physics). Off (the default) is retail DOA4; on,
  the slider sets the movement for every costume from 1 to 99, and 18 is retail. It takes effect at once. Online, the
  host's box and age are used for both players. It replaces the "Full DOAX2 breast movement" box, whose old setting is
  not carried over: the "Age:" box starts off.

### Fixed
- **Linux/Proton: no black screen at start-up** ([issue #12](https://github.com/dwreckgg/doa4-online/issues/12)).
  Outside an online session the game opens UDP port 1000 at start. Linux refuses that port to a normal user, and the
  game then waited on it forever. It now closes that port when the system refuses it, so the game starts under
  Proton without the `net.ipv4.ip_unprivileged_port_start` workaround. A player confirmed it under GE-Proton11-6. On
  Windows, where the port is free, nothing changes.
- **Controller settings changed during an online session are kept.** Button remaps, the keyboard keys, "Use keyboard
  as controller" and the new vibration boxes, changed in the Esc menu's Controls tab while playing online, were put
  back to what they were when the session ended. They are your own settings and now stay. Everything the host's
  game decides for the session is still never saved into your settings.
- **Story mode fades: no half-second still picture** ([issue #23](https://github.com/dwreckgg/doa4-online/issues/23)).
  The cross-fade after YOU LOSE / CONTINUE? (and other fades drawn the same way) now fades into the next round
  instead of holding the old picture for about half a second and then cutting. If a picture looks wrong,
  `d3d12_constant_alpha_blend_factor = false` in `dead_or_alive_4.toml` draws as 0.3.7 did.
- **Online Tag matches: no false "desync" at the character select.** When the second fighters were picked, the
  online check could end the session as a desync although both games were in step: a drawing pointer of the menus,
  which can differ for a few frames with each PC's loading speed, was part of the check. It is left out now, like
  the other drawing and timing values. Tested with four online Tag sessions that hit the old cause.
- **Experimental Playground: no seam through the raptors.** The small raptors on the
  Playground were cut by a vertical seam at the middle of the screen, and the left half could jump to another pose.
  The game draws each frame in two halves, and the emulated GPU read the creatures' pose data while the game was
  already writing the next frame's. It now reads a copy of that data taken when the frame was handed over. The
  game's state is the same with the fix on and off; online, the host's setting is used for both players. If
  anything looks wrong, `gpu_submit_snapshot = false` in `dead_or_alive_4.toml` draws as 0.3.7 did.
- Native Linux: the 3D picture, the PRESS START bar and a missing-library start-up error fixed (rynoster,
  Dwreckgg/rexglue-sdk#1).

### Notes
- Both players need 0.3.8: it does not connect to 0.3.7.
- Linux: players report that the Windows build works under Proton, offline and online, including online with players
  on Windows. Linux is still not officially supported.
- The source now also builds as a native Linux program, for people who build it themselves (steps:
  [docs/BUILDING.md, section 12](https://github.com/dwreckgg/doa4-online/blob/main/docs/BUILDING.md#12-native-linux-build));
  there is no Linux download. Online, a self-built game only joins the same self-built game, so Proton stays the way
  to play with everyone else.

## 0.3.7 (2026-11-19)

### New
- **A faster build of the game (profile-guided optimisation).** The game is now compiled with a profile of how it
  actually runs: four scripted fights were played on an instrumented build, and the compiler used what they recorded
  to lay out and inline the code that runs most. On the developer's PC, over seven scripted fights on a development
  build (four of them the training fights, three not), the main thread's work per frame took 1.8 to 5.7 % less CPU
  time on all seven, and the game's background jobs 0.8 to 6.2 % less on six of seven (the seventh unchanged). This
  release's own build, checked on two of those fights: 3.4 and 4.5 % less for the main thread, 1.0 and 3.8 % less
  for the background jobs. It is CPU time saved each frame; how much of it shows as frame rate depends on the PC (most
  where the processor is the slow part). Parts of the game no training fight plays (story, menus, other characters)
  are compiled as before. How the profile is made: `docs/PGO.md`.
- **One frame less input lag with a pad.** The game now reads the pads just before it uses them, instead of using
  what was read up to one frame earlier. On the developer's PC with four different pads (Xbox One S, 8BitDo in
  XInput mode, Switch Pro and a hitbox), the time from a press to the game's read fell from about 16.6 ms to under
  0.1 ms. That frame counts online too, at any distance: it is the
  same as one frame less input delay. The automatic input delay adds a frame for about every 33 ms of round-trip
  ping, so a connection one step farther away now feels about as responsive as the nearer one did in 0.3.6. If
  anything feels wrong with a pad, `pad_fresh_read = false` in `dead_or_alive_4.toml` goes back to 0.3.6's
  behaviour. Thanks to [Project Slippi](https://github.com/project-slippi/Ishiiruka) and Arte
  ([JulienBernard3383279](https://github.com/JulienBernard3383279)): this fix was found by checking Slippi 3.7.0's
  "input suggestions" (Arte's "subframe rollback" idea) against this game. The change itself is a different one:
  Slippi sends mid-frame inputs to the other player, this reads your own pad fresh. No code was taken.
- **Intel graphics: playable menus** ([issue #21](https://github.com/dwreckgg/doa4-online/issues/21)). On Intel GPUs
  the game now uses its faster drawing mode, with a fix for an Intel driver problem that left half the screen black
  in that mode. If anything looks wrong on an Intel GPU, `d3d12_clear_depth_via_drawing_intel = false` in
  `dead_or_alive_4.toml` goes back to 0.3.6's behaviour.

### Fixed
- Savanna Safari: slits could show through the buffaloes
  ([issue #10](https://github.com/dwreckgg/doa4-online/issues/10)).

### Notes
- Both players need 0.3.7: it does not connect to 0.3.6.

## 0.3.6 (2026-11-18)

### New
- **Online: the game's background jobs run side by side.** An online session used to run the game's 25 job workers
  (the threads that do cloth and other per-frame work) one at a time, and the game waited for them every frame. They now run
  in two lanes side by side, in one fixed order that both PCs follow, so both games still compute the same fight. On
  the developer's PC, in tests on a development build of the same order, the game's wait for the workers fell from
  1.8 to 7.7 ms a frame to 1.4 to 2.7 ms. It has not been measured on a slower PC yet: reports welcome. The host can
  go back to 0.3.5's order for a session with `netplay_worker_order = "serial"` in `dead_or_alive_4.toml`.
- **Batch GPU uploads.** The Esc menu's Game tab has a **Batch GPU uploads (for slower graphics cards)** checkbox
  under **Performance**. It is off by default. It can raise the frame rate when the graphics card is the slow part;
  as a side effect, hair and other moving parts can be drawn one frame late now and then. Online, the host's choice
  is used for both players. On the developer's PC, in tests on a development build of the same change over four
  scripted fights, the graphics card's work fell from 3.4 to 4.5 ms a frame to 1.7 to 2.2 ms (37 to 52 % less): the
  same data goes up in 6 to 23 times fewer uploads, the main thread's cost did not get worse, and every fight came out
  the same as without it. That PC's graphics card was far from its limit, so it shows no frame-rate change there;
  the gain on a slower graphics card has not been measured yet. **If an earlier version ran slowly for you because
  of the graphics card (high GPU usage, a low frame rate), please turn it on and tell us how it goes in
  [issue #20](https://github.com/dwreckgg/doa4-online/issues/20)**: your graphics card, the frame rate with it off
  and on, and anything that looks wrong.

### Fixed
- Kyoto in Bloom (day and night): after a fall into the canal, the water could stay flat and streaked for the rest of
  the fight, mostly on the first starts while the shader cache was still empty. The game now prepares each effect
  before drawing it; the cost is a short hitch the first time an effect is drawn, until the shader cache holds it.
- Online: when a session ended right at its start, before the other player's game had connected, the other player's
  game waited a minute and then said the other player did not connect. It is now told at once, and both games
  restart.

### Notes
- Online: a new message, "This PC could not keep the session's timing. The session ended; both games restart." (and
  "The other player's PC could not keep the session's timing. ..." on the other PC). It shows when one PC falls more
  than 8 seconds behind in one frame, for example during a virus scan or another heavy program, and ends the session
  cleanly before the games could go out of sync. A hitch longer than 10 seconds can show "The other player stopped
  responding" on the other PC instead.
- Both players need 0.3.6: it does not connect to 0.3.5.

## 0.3.5 (2026-11-17)

### New
- **Volume slider.** The Esc menu's Game tab has a **Volume** slider (0 to 200 %, 100 % by default) with a Reset
  button. It sets the game's overall loudness on your PC only and acts at once. A volume changed during an online
  session is kept until the game closes. (issue #16)
- **Online matches start on the same rules for everyone.** Every online session now starts with the life gauge at
  its largest setting, Single matches at first to 3 rounds with a 60 second time limit, and Tag matches at 99 seconds.
  These are starting values only: they can still be changed in the game's Settings during the session. Your own saved
  settings are never changed.

### Fixed
- Game audio was too quiet. On stereo output (speakers or headphones) the game is now about 8 dB louder, 2.5 times
  the old level. 5.1 surround output is unchanged. (issue #16)
- The "Select a Device" pop-up on the first start showed "?" characters in place of its text, and the mouse pointer
  was hidden. The text is readable now and the pointer shows while the pop-up is open. The pop-up is in English in
  every game language.
- Online: the joining player pressing START on the title screen at the start of a session froze both games. The
  joining player's controller is now ignored on the title screen and before it; the host presses START.

### Notes
- There is now a subreddit, https://www.reddit.com/r/doa4online, for sharing feedback and finding other players to
  play with online. Bugs still go to the GitHub Issues page: https://github.com/dwreckgg/doa4-online/issues
- Online: when a session returns to the title screen later on, a press by the joining player in the instant the title
  appears can still open the menu in the host's place. Nothing freezes.
- The log now has a line at start-up with the processor's name, its cores and threads, and the PC's memory. It helps
  with slowdown reports.

## 0.3.4 (2026-11-12)

### New
- **Alpha-152 is playable.** Tick "Alpha-152 playable" in the Esc menu's Extras tab, then restart the game (the
  "Restart now" button beside it does that). It is off by default. Online, the host's setting is used for both players.
  - She takes the old RANDOM cell on character select. RANDOM moves to a new last cell, and it can now pick her.
  - She has one costume.
  - Her model is not shown on character select in an online match where the two players' DOAX2 swimsuit imports
    differ, or in Tag's second-fighter panel. She is still playable there.
  - In Team Battle her icon in the team list shows "?".

### Fixed
- Fixed a crash when a throw is the final hit (seen at the end of Ayane's story against Alpha-152).
- Pressing START and BACK together in Sparring no longer leaves streaks on the paused picture (the pause now opens one
  frame after the position reset).

## 0.3.3 (2026-11-12)

### New
- A red **Quit Game** button at the top right of the Esc menu closes the game, offline or online.
- **Paste** buttons beside the join-code field and the Reach out field in the Online tab put a copied code in.
- Discord shows **"Playing Dead or Alive 4 Online"** (with the time played) while the game runs and the Discord app is
  open. Turn it off in the Esc menu's Game tab.
- The Esc menu's text is larger in fullscreen (borderless and exclusive). In a window it keeps the old size.

### Fixed
- The game's own DOA ONLINE (Xbox Live) item on MODE SELECT can no longer be entered: it froze the game. Everything else
  on that screen works as before.
- Ctrl+V, Ctrl+C, Ctrl+X and Ctrl+A now work in the Esc menu's text fields, so a join code can be pasted.
- Spaces and line breaks copied along with a code are removed, whether it is pasted with Ctrl+V or the Paste button.
- RANDOM on character select now gives every costume the same chance. Before, COS. 1 came up far more often than the rest.

### Notes
- RANDOM includes the DOAX2 swimsuits when you imported them. In an online match where only one player has the
  swimsuits (or the two imports differ), RANDOM gives both players only the normal costumes, because a randomly picked
  swimsuit there could make the match go out of sync. Picking a swimsuit by hand works as before.

## 0.3.2 (2026-11-11)

### Fixed
- The F7 FPS counter no longer makes the game send extra frames to the screen. With F7 on, the game showed each frame
  about 3 to 4 times (about 225 presents a second on a 144-164 Hz monitor), so other FPS overlays read 120-138 fps while
  F7 read 60, and motion could look uneven. Now every frame sent to the screen is a new one: 60 a second.
- Much lower CPU use, so the CPU runs cooler. Two of the game's threads (the file loader and the main thread's wait for
  the graphics) kept a CPU core each busy at 100% the whole time, even on the title screen. They now sleep while they wait.

### CPU use, measured (same scripted fight, same PC)
- Offline fight: about 2.7 CPU cores busy before, about 0.9 after (about a third).
- Online match (host): 1.8-2.4 cores before, about 0.7 after.
- The two threads that held a full core each now use almost none.
- Temperatures were not measured; the drop in CPU use is what lowers them.

### Unchanged (checked)
- Gameplay: the same fight recorded with the change off and on gives identical game state on every one of its 6995
  frames, and online matches stay in sync.
- Input lag: pad read to the frame handed to Windows, offline 20.5 ms before and after (online test 11.2 -> 10.9 ms).
- Frame rate and loading times.

### Notes
- If the new CPU behaviour ever causes trouble, add the line `doa4_idle_waits = false` to `dead_or_alive_4.toml`
  (in the game's folder) to go back to the old behaviour.

## 0.3.1 (2026-11-11)

### New
- Language and subtitles are saved, with a dropdown in the Esc menu's Game tab.
- Exclusive fullscreen (experimental), a VSync option (off by default), and customizable video output size.
- Shorter input lag (offline about 33 -> 20 ms).
- "Update available" notice on the title screen.
- The boot intro can be skipped.

### Fixed
- The white box behind PRESS START.

### Notes
- The first start after updating rebuilds the shader cache, so it is slower once.
