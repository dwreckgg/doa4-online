# Dead or Alive 4 Online

[![Join the Discord](https://img.shields.io/badge/Join%20the%20Discord-5865F2?style=for-the-badge&logo=discord&logoColor=white)](https://discord.gg/3VtKVreXww)
[![r/doa4online](https://img.shields.io/badge/r%2Fdoa4online-FF4500?style=for-the-badge&logo=reddit&logoColor=white)](https://www.reddit.com/r/doa4online)

![Dead or Alive 4 Online title screen running on PC](docs/images/title-screen.jpg)

**Dead or Alive 4 Online** is a native Windows and Linux (x86-64) PC port of **Dead or Alive 4** (Xbox 360) — with an experimental Apple Silicon [macOS](#macos) port — statically recompiled with the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk). It brings back **DOA ONLINE** public lobbies with **rollback netcode**, leaderboards, and **cross-play**, alongside a **live frame data display**, **DOA4 Jukebox**, **playable Alpha-152**, **all stages unlocked for Tag mode**, optional **DOAX2 swimsuits**, **DOA2U costumes and stages**, **DOA3 costumes**, **120/240 FPS** support, **Free Camera**, **live hitboxes**, and more.

> **No game data is included.** You need your own copy of *Dead or Alive 4* (USA/Europe Rev 1), and optional costume, stage, or music imports require your own *DOAX2* (USA), *DOA2U* (NTSC), or *DOA3* (Japan) discs. This project is currently in **alpha** — see [Known issues](#known-issues).

Published at [Dwreckgg/doa4-online](https://github.com/Dwreckgg/doa4-online). Contributors looking to build from source should see [docs/BUILDING.md](docs/BUILDING.md).

---

## Table of Contents

- [Easy setup](#easy-setup)
- [DOA ONLINE](#doa-online)
- [PC features & enhancements](#pc-features--enhancements)
  - [Live frame data display](#live-frame-data-display)
- [Custom costumes](#custom-costumes)
  - [DOAX2 swimsuits](#doax2-swimsuits)
  - [DOA2U costumes and stages](#doa2u-costumes-and-stages)
  - [DOA3 costumes](#doa3-costumes)
  - [Custom Costumes](#custom-costumes-1)
- [The Esc menu and hotkeys](#the-esc-menu-and-hotkeys)
  - [Controller navigation](#controller-navigation)
  - [Hotkeys](#hotkeys)
- [Updating](#updating)
  - [Manual update from older versions](#manual-update-from-older-versions)
- [Saves, settings, photos and logs](#saves-settings-photos-and-logs)
- [Linux](#linux)
- [macOS](#macos)
- [Troubleshooting](#troubleshooting)
- [Known issues](#known-issues)
- [Roadmap](#roadmap)
- [Community & reporting bugs](#community--reporting-bugs)
- [Credits](#credits)
- [Contributing, license & AI disclosure](#contributing-license--ai-disclosure)

---

## Easy setup

No building required — just download, extract, and point the game at your disc image or folder.

### Requirements

- **Windows:** Windows 10/11 (64-bit) and the [Visual C++ 2015–2022 x64 runtime](https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist) (required if you see a `VCRUNTIME140.dll` error).
- **Linux:** 64-bit Linux x86-64 (Ubuntu 22.04+, Debian 12+, SteamOS / Steam Deck, Fedora, or Arch; glibc 2.35+) with a Vulkan-capable GPU driver.
- **Hardware & game files:** A 2+ core CPU with SSE4.2 (Intel Nehalem 2008 / AMD Bulldozer 2011 or newer) and your own copy of *Dead or Alive 4 (USA, Europe) (Rev 1)* as an `.iso` or extracted folder.

### Steps

1. **Download the latest release.** Go to the [Releases page](https://github.com/Dwreckgg/doa4-online/releases) and grab `DOA4-alpha-v...-Windows-x64.zip` (Windows) or `DOA4-alpha-v...-Linux-x64.tar.gz` (Linux). If you already have an older version, use **Check for Updates** in the Esc menu's **Online** tab instead ([Updating](#updating)).
2. **Extract to its own folder** — e.g. `C:\Games\Dead or Alive 4 Online` on Windows (outside OneDrive; any Unicode characters work in the path) or `tar -xzf DOA4-alpha-v...-Linux-x64.tar.gz` on Linux (keep all bundled `.so` files beside `dead_or_alive_4`).
3. **Run `dead_or_alive_4.exe` (Windows) or `./dead_or_alive_4` (Linux).** On first launch, the setup screen walks you through everything:

   ![The setup screen: choose the disc image or the extracted folder](docs/images/setup-screen.png)

   - **DOA4 files:** Pick your *Dead or Alive 4* `.iso` (extracted to `game/` beside the executable by default) or an already extracted folder.
   - **Optional — DOAX2 swimsuits & music:** Pick your **USA** *DOAX2* `.iso` or folder to build all 367 swimsuits & accessories locally (~215 MB packed in `user/doax2_suits`, plus optional music ~35 MB Opus), or skip and import later from **Esc -> Extras**.
   - **Optional — DOA2U costumes, stages & music (Windows and Linux):** Pick your **NTSC** *DOA2U* `.iso` or folder and choose any combination of **Costumes** (~125 MB packed), **Stages** (~50 MB upscaled or ~13 MB original), and **Music** (~105 MB Opus) ([more](#doa2u-costumes-and-stages)). Or skip and import later from **Esc -> Extras**.
   - **Optional — DOA3 costumes & music (Windows):** Pick your **Japan edition** *Dead or Alive 3* `.iso` or folder to import costumes (~50 MB packed) and/or music (~40 MB Opus) in the background, or skip and import later from **Esc -> Extras**.
4. **Play online.** Select **DOA ONLINE** from the in-game **MODE SELECT** menu to join or create a public lobby — no Xbox account or port forwarding needed. Set your gamertag anytime in **Esc -> Online**.

---

## DOA ONLINE

**DOA ONLINE** restores Dead or Alive 4's retail Xbox Live lobby system using a built-in replacement server. Pick **DOA ONLINE** from **MODE SELECT** to jump right in — no account signup or extra setup is needed.

### How lobbies work

- **Public rooms (up to 16 players):** Create or browse live lobbies with real-time player counts and **60 FPS lobby TV** match previews. Official Windows and Linux builds on the same release can **cross-play** seamlessly (every player must be on the same release version).
- **Rollback netcode:** Activates automatically in DOA ONLINE lobby matches for both 2-player rooms and 3+ player lobbies (spectators watch without rollback overhead).
- **Automatic connection & relay:** The game attempts a direct peer-to-peer connection first and automatically falls back to the server relay when a direct path isn't possible.
- **Default room rules:** New rooms (and pressing **Default** on Create Match) default to **Single Match**, **60 seconds**, **Largest** health bar, and **Best of 5 (first to 3)**.
- **Post-match ready-up:** Between matches, both fighters confirm ready-up (or back out) on a 20-second timer so AFK players never stall a room.
- **Spectating:** Watch live matches from the lobby queue with improved packet-loss recovery and press **Kick (B)** to toggle the spectator camera icon.
- **Lobby chat:** Press **Enter** on your keyboard to type messages, and press **Back** to toggle the chat display. Voice chat is not supported.

### Supported modes

All retail DOA ONLINE room modes are playable:
- **Single Match** & **Winner Stays**
- **Tag Battle** (including 3–4 player Tag)
- **Survival**, **Team Battle**, and **Tournament**

### Costumes & stages online

- **Full retail unlocks in rooms:** Every retail fighter (Alpha-152 only in lobbies where she is enabled by the host), retail costume, and retail stage is automatically unlocked inside DOA ONLINE rooms without modifying your local save.
- **Custom costumes work online:** Across every room mode and for spectators, you can wear:
  - **DOAX2 swimsuits** (all 367 suits)
  - **DOA2U costumes** (including hairstyles, underwear variants, and accessories)
  - **DOA3 costumes** (including hairstyle variants)
  - **Spartan-458 Custom Costumes** (COS. 8–15, with the four Christmas costumes)
  - **Extra retail costumes** (Helena's opera dress, Kokoro's kimonos, Christie's cutscene costume)
  - The **`RANDOM` costume slot** at the end of each character's list
- **Automatic catalog sync:** Players exchange compact costume catalogs when joining a room. Anyone who owns the same custom costume sees it regardless of install order; players without it seamlessly see **COS. 1** with no desyncs.
- **DOA2U stages:** Imported DOA2U stages (*The Aquarium*, *The Island*, *The White Storm*) unlock on a second stage row (press **Up/Down** on **RANDOM**) whenever everyone in the lobby has them imported, or can be enforced with **Create Lobby -> DOA2U Stages: Required** (full rollback, Zack Cash awarded, unranked).

### Avatars, accessories, lobbies & Zack's Shop

- **Full avatar & lobby customization:** Buy and equip avatars, accessories, lobby themes, and BGM at **Zack's Shop**, and earn **Zack Cash** and playtime milestone gifts by playing online.
- **Server-synced progression:** Your Zack Cash, owned items, equipped avatar/accessories/lobby, and GP grades are stored server-side and tied to your identity key (`user/online/identity`). Even if competitive ranks are ever reset, your avatars, lobbies, accessories, cosmetics, and Zack Cash are **never reset**.

### Ranks & leaderboards

- Every match in a public DOA ONLINE lobby is **ranked** (separate Single and Tag GP tracks), except matches with **Alpha-152** in them or on **DOA2U stages**: those give Zack Cash but no GP, win streak, or leaderboard entry.
- **World Ranking** boards sync automatically, including **Time Attack**, **Survival**, **Time Attack Tag — All Stages**, **World Strength**, and **World Popularity**.

### Input delay & ping

- **Input delay (Esc -> Online):** Choose **Auto** (recommended) or **Manual** (**1–8 frames**). In DOA ONLINE rooms, **Auto** automatically tunes for rollback when rollback is active (**0 frames** only on a steady ping up to about **30 ms**, **1 frame** or more above it), and uses jitter-aware p90 RTT tracking (**1–10 frames**, down to **1 frame** on low-ping `<= 25 ms` links) in delay-based matches.
  - When the room host fights on Manual, their delay is used; when the host spectates, Auto is used unless all active fighters set a lower Manual delay.
- **Live ping & rollback readout:** **Esc -> Online -> Current Connections** lists each room member's live ping and Auto delay. Toggle the compact in-match HUD with **F9** (shows Ping, Input Delay, and a live `Rollback X/8f` readout when rollback is active).

### Gamertag & server privacy

- **Gamertag rules:** 1–15 characters (letters in any case, numbers, and single spaces; must start with a letter; no leading/trailing/double spaces). Changed in **Esc -> Online** and applied on next start. Duplicate gamertags are allowed.
- **What the server stores:** Only your generated sign-in key, gamertag, player number, ranking results, and online economy/cosmetic profile. Back up `user/online/identity` to keep your identity and cosmetics on a new PC. Server logs record aggregate counts and errors only — never IPs beside names or match histories, and never your local save files.
- **Server limits:** If the server is full or a limit is hit, the Online tab explains why and offers **Restart now** once a slot opens.

---

## PC features & enhancements

- **Unlocked frame rate (120 / 240 / Unlocked FPS — experimental):** Select under **Esc -> Game -> Frame rate** (needs a restart; VSync has no effect at these rates). Uses predicted presentation during live fights at 1x–3x render scale (offline and DOA ONLINE fights & fullscreen spectating — each player keeps their own setting while simulation stays locked at 60 Hz), automatically adapting to GPU headroom and stepping down cleanly to 60 FPS in menus, the 3D DOA ONLINE lobby room, intros/outros, KO slow-motion, pauses/stalls, Free Camera, or 4x scale.
- **DOA4 Jukebox (Custom BGM):** Replace or mix music across stages, menus, Character Select, and DOA ONLINE lobbies using tracks from DOA4, DOA2U, DOA3, and DOAX2. Open **Jukebox** from DOA4's in-game **Settings** menu with game presets, per-stage rules, 3 custom playlists, and live previews.
- **Free Camera (`F1` or `L3 + R3`):** Full 3D noclip fly camera through walls, floors, and stage tiers with **Set Camera & Play** (`Back` / `L` to lock a fixed angle and keep playing), pause (`Start` / `P`), +1 frame step (`Y` / `.`), `0.25x`–`2x` speed tiers (`D-Pad Left/Right` or `-`/`=`), `4x` boost (`A` / `Shift`), full-quality photo capture (`X` / `F12`), 2D HUD toggle (`L3` / `U`), controls HUD toggle (`B` / `H`), look sensitivity slider, and remappable bindings under **Esc -> Controls -> Free Camera**. Camera-only Free Camera (including **Set Camera & Watch**) also works during fullscreen DOA ONLINE spectating.
- **Live hitbox & hurtbox overlay (`F10`):** Toggleable local-only 3D overlay (red = active hitbox, yellow = hurtbox) that hides automatically on menus and pause screens and is never visible to other players online.
- **Live frame data display (`F2`):** Toggleable local-only HUD (**Off / Simple / Detailed**) with optional **3D fighter tint** showing real-time startup, frame advantage, move properties, and spacing in any mode ([details below](#live-frame-data-display)).
- **Alternate stage tier starting points:** Press **Up/Down** on Stage Select to start directly on lower tiers: *Seaside Market – Beach*, *Ninja Hideout – Cavern*, and *Temple – Basement* (works offline and online, with dedicated lower-tier camera previews and Sparring reset support).
- **Time Attack (Tag) — All Stages:** Choose between retail stages or all 16 stages when entering Tag Time Attack, complete with separate offline personal-best records and dedicated online World Ranking boards (toggle with **Y**).
- **`RANDOM` costume slot & costume set filter:** Switch between **ALL**, **DOA2U**, **DOA3**, **DOA4**, **DOAX2**, and **CUSTOM** costume sets on Character Select (it remembers your place in each set until you move to another character). Inside a set the numbers start at COS. 1 again; the COS. numbers in this README are those of **ALL**. The **`RANDOM`** slot at the end of each list rolls from the active set (or all unlocked/installed costumes on **ALL**) and automatically re-rolls on offline Versus rematches.

### Live frame data display

Press **`F2`** anytime to cycle **Off -> Simple -> Detailed -> Off**, or configure **Frame data display** and **3D fighter tint** under **Esc -> Game -> General** (rebindable under **Controls -> Hotkeys**). The overlay is local-only, hides automatically on menus, character select, intros, and pause screens, and works in offline modes, Sparring, Command Training, and DOA ONLINE lobbies without affecting gameplay or other players.

- **Simple mode:** Compact bottom strip showing startup (`i10`), frame advantage (`+3`, `-7`), hit level, and outcome.
- **Detailed mode:** Full 3-row panel per fighter with frame breakdown, advantage & defender state, late-active meaty bonus, damage/combo readout, live action state, posture (`STAND` / `CROUCH` / `AIR` / `DOWN`), move property tags, and a center **`DIST`** meter readout.
- **3D fighter tint:** Optional toggle beside the dropdown that tints fighter models **blue** while actionable/plus and **red** while recovering/minus or stunned (visual-only on your screen).
- **Advantage color coding:** **Blue** (`+1` or better) = plus; **White** (`0`) = neutral; **Orange** (`-1` to `-4`) = safe minus; **Red** (`-5` to `-8`) = throw-punishable; **Bright red** (`-9` or worse) = strike-punishable.

#### Abbreviations & suffixes

| Symbol | Meaning |
|---|---|
| `iN` *(e.g. `i10`)* | **Startup / impact frames** — connects on frame `N`. |
| `(N)` *(e.g. `(3)`)* | **Active frames** — how many frames the hitbox stays active. |
| `NR` *(e.g. `14R`)* | **Recovery frames** after active frames end. |
| `NT` *(e.g. `27T`)* | **Total move duration** (`startup + active + recovery`). |
| `+NM` *(e.g. `+1M`)* | **Meaty / late-active bonus** — connected on a later active frame, adding `+N` extra frames of advantage. |
| `a` *(e.g. `+30a`)* | **Airborne / launched** — opponent is launched into the air. |
| `d` *(e.g. `+24d`)* | **Down / knockdown** — opponent is knocked to the ground. |
| `c` *(e.g. `+2c`)* | **Crouching** — opponent is forced into a crouching state. |
| Trailing `+` / `-` *(e.g. `+12+`, `-5-`)* | **Lower bound** — an early cancel or follow-up ended counting before full recovery, so true advantage was at least that amount. |
| `TRK` | **Tracking** — circular/homing attack that tracks sidesteps / free-step. |
| `GB` | **Guard Break** — attack leaves the attacker plus on block. |
| `TC` | **Tech Crouch** — high-crushing move that ducks under high attacks. |
| `TJ` | **Tech Jump** — low-crushing airborne move that jumps over low attacks. |
| `CH` / `HI-CH` | **Counter Hit** / **Hi-Counter Hit** (`C-THROW` / `HI-THROW` and `C-HOLD` / `HI-HOLD` for throws and holds). |
| `PUNISH` | **Punish** — struck the opponent during their recovery frames. |
| `DIST` | **Distance** between P1 and P2 in meters (Detailed mode). |

---

## Custom costumes

### DOAX2 swimsuits

Build **367 swimsuits** (grouped into 113 colour-variant slots) from *Dead or Alive Xtreme 2* locally from your own disc. They appear after each character's regular and extra costumes and work both **offline** and in **DOA ONLINE** rooms.

![Ayane and Kasumi in two DOAX2 swimsuits on Seaside Market](docs/images/doax2-swimsuits.jpg)

- **Required disc:** Your own **USA** copy of *DOAX2* (`.iso` or extracted folder), paired with *DOA4* Rev 1 files.
- **How to import:** Offered during first-run setup, or anytime via **Esc -> Extras -> Import DOAX2 swimsuits...** (**Import again...** to refresh).
- **Time & space:** ~30–60 seconds on a modern multi-core PC; writes **~215 MB** packed (lossless zstd) to `user/doax2_suits` on both Windows and Linux (plus optional 21 Jukebox tracks, ~35 MB Opus; needs ~1 GB free while building). Older unpacked imports (~560 MB–3.4 GB) keep working and can be shrunk in place with **Esc -> Extras -> Optimize storage**. Restart when prompted (**Restart now**).
- **Bonus:** Importing unlocks all retail DOA4 costumes for the nine girls who receive swimsuits without altering your save.
- **Accessories (offline):** After picking a swimsuit, choose hair ornaments, tiaras, glasses, shoes and more in the **HEAD**, **EYES** and **FEET** rows. DOA ONLINE matches show the swimsuits without them. Turn the picker off under **Esc -> Extras -> DOAX2 swimsuit accessories**.
- **Online:** Works in **DOA ONLINE** (automatic per-player catalog sync; players without a suit see **COS. 1**).

### DOA2U costumes and stages

Build the costumes (190 outfits, including hairstyles, underwear variants, and accessories), three stages (**The Aquarium**, **The Island**, and **The White Storm**), and Jukebox music of *Dead or Alive 2 Ultimate* locally from your own disc. Both costumes and stages work **offline** and in **DOA ONLINE** rooms.

- **Required disc & platform:** Your own **NTSC** *DOA2U* `.iso` or extracted folder (PAL is not supported; folder path must use ASCII letters). Works on Windows and Linux.
- **How to import:** Offered during first-run setup or anytime via **Esc -> Extras**. Pick any combination of **Costumes**, **Stages**, and **Music** checkboxes. Runs in the background while you play; click **Restart now** when finished.
- **Stage textures:** Choose **Upscaled** (sharper) or **Original** when you import, or later under **Esc -> Extras -> DOA2U stage textures**, without the disc. The choice counts from the next start.
  - **Upscaled** is made on your PC by your graphics card, which needs Vulkan. The program for it is downloaded once (~33 MB on Windows, ~35 MB on Linux).
  - The upscaling goes on in the background while you are in the menus, and waits while you fight. It takes from about 3 minutes on a fast graphics card to about 20 minutes on a slow one, and carries on after a restart if you close the game before it is done.
  - Until it is done you can play the stages with the original textures.
- **One-time importer download:** The first DOA2U or DOA3 import automatically downloads and SHA-256-verifies the shared `DOA2U-importer-<id>.zip` (~31 MB download on Windows, ~55 MB on Linux, unpacked into `doa2u/` beside the exe) from GitHub Releases. If the download fails, you can retry or manually extract `doa2u/` from the release page beside `dead_or_alive_4.exe`.
- **Time & space:** Cold costume import takes **~1 min 40 sec** on a fast PC (longer on slower CPUs); warm re-imports take **~6 seconds**. Final disk space is **~125 MB** packed in `user/costumes/doa2u` for costumes (lossless zstd), **~50 MB** upscaled or **~13 MB** original for stages, and **~105 MB** Opus for music. Needs ~3 GB free temporary space in `user/` while building costumes (+~4.2 GB temporarily if extracting from an `.iso`). Existing unpacked imports can be compacted via **Esc -> Extras -> Optimize storage**.

### DOA3 costumes

Build the costumes (92 outfits, including hairstyle variants, shadows, and glass/water reflections) and Jukebox music of *Dead or Alive 3* locally from your own disc. Costumes work both **offline** and in **DOA ONLINE** rooms.

- **Required disc & platform:** Your own **Japan edition** *Dead or Alive 3* `.iso` or extracted folder (**Japan edition is required** for the import to work; USA and PAL editions are not supported; folder path must use ASCII letters). **Windows only** for costumes for now.
- **How to import:** Offered during first-run setup or anytime via **Esc -> Extras**. Pick **Costumes**, **Music**, or both. Runs in the background while you play; click **Restart now** when finished.
- **Shared importer bundle:** Uses the same one-time `DOA2U-importer-<id>.zip` bundle as DOA2U (downloaded and SHA-256-verified automatically if you haven't already imported DOA2U).
- **Time & space:** Cold costume import takes **~3 minutes** on a fast PC (longer on slower CPUs); warm re-imports finish in a few seconds. Final disk space is **~50 MB** packed in `user/costumes/doa3` for costumes (lossless zstd) and **~40 MB** Opus for music. Existing unpacked imports can be compacted via **Esc -> Extras -> Optimize storage**.
- **Character Select filter:** Use **Left / Right** on the costume-set box in the upper right of the character portrait to switch between the sets **ALL**, **DOA2U**, **DOA3**, **DOA4**, **DOAX2**, and **CUSTOM**. **CUSTOM** holds Alpha-152's and Spartan-458's extra colours, the Christmas costumes, and costume packs of your own. Until you move to another character, the game remembers the costume you were on in each set. **RANDOM** picks from the set you are in.

### Custom Costumes

Alpha-152 and Spartan-458 include extra colour variants and ten Christmas costumes, built locally on first launch (~2 seconds, **~22 MB** packed with lossless zstd in `user/colour_costumes`). They need no import: the game makes them from your own DOA4 files and art that comes with the program.

**Extra colours**

- **Alpha-152** *(offline with **Alpha-152 playable** in Extras; in DOA ONLINE only in lobbies where she is enabled by the host)*: COS. 2 red, COS. 3 blue, COS. 4 lilac, COS. 5 light blue, COS. 6 dark purple (with matching teleport glow).
- **Spartan-458** *(works offline and in DOA ONLINE)*: COS. 8 Halo 3 pink, COS. 9 Halo 3 orchid, COS. 10 Halo 2 orange, COS. 11 Halo 2 cyan.

**Christmas costumes**

- **Spartan-458** *(offline and in DOA ONLINE)*:
  - COS. 12 **Santa:** a hat that swings, a candy cane on her thigh, and presents on her back. The presents fall off one or two at a time, only from blows that knock her over (light blows never take one), and are back at the next match.
  - COS. 13 **Christmas Tree:** a star on her head. Her taunt switches the lights on instead of cloaking her, for as long as the cloak would last.
  - COS. 14 **Ugly Sweater**
  - COS. 15 **Nutcracker**
- **Alpha-152** *(offline with **Alpha-152 playable** in Extras; in DOA ONLINE only in lobbies where she is enabled by the host)*, each with its own smoke and kick trail:
  - COS. 7 **Santa** (with a hat that swings)
  - COS. 8 **Candy Cane**
  - COS. 9 **Evergreen**
  - COS. 10 **Snow Queen**
  - COS. 11 **Tree Lights:** she changes colour by herself, and her smoke and kick trail follow.
  - COS. 12 **Rudolph:** antlers, a red nose and brown bells.

In a DOA ONLINE room, a player who is missing the costume's file sees the character's plain costume instead.

Turn off all non-retail custom costumes offline with **Esc -> Extras -> Vanilla DoA4 content only**. If you imported from several games, **Hide duplicate imported costumes** below it shows an outfit they share only once (DOA4 > DOAX2 > DOA2U > DOA3).

---

## The Esc menu and hotkeys

Press **Esc** (or the **Xbox / PS** controller button) anytime to open the overlay menu. Settings save to `dead_or_alive_4.toml` beside the executable. The red **Quit Game** button in the top right always asks for confirmation first.

![The top of the Esc menu's Game tab: the Quit Game button, the tabs, display mode, VSync, output size, Show FPS and render scale](docs/images/game-tab.png)

### Tabs at a glance

| Tab | What's inside |
|---|---|
| **Game** | **General** (**Language** [8 languages], **Skip intro at start-up**, **Discord Rich Presence**, **Offline player name**, **Easy mode** [offline], **Show hitboxes / hurtboxes** `F10`, **Frame data display** `F2` [Off / Simple / Detailed] & **3D fighter tint**), **Audio** (**Volume** 0–200%, **Slow the sound with the game**, **Speakers** Automatic / Stereo / 5.1), **Video** (**Display mode**, **VSync**, **Output size**, **Show FPS** `F7`, **Render scale** x1 720p to x5 3600p, **Frame rate** 60 / 120 / 240 / Unlocked, **Anti-aliasing**, **Texture filtering**, **Batch GPU uploads** [on by default; follows your own setting in DOA ONLINE lobbies]), and **Files and saves** (**Game files** & **Save data** folders + **Move files into game folder...**). |
| **Controls** | Per-slot **Controller remapping** (P1–P4, requires default SDL backend) & **Vibration** toggle, **Keyboard as controller** (P1–P4 + remappable keys; `Enter` is Start), **Free Camera** enable/sensitivity/bindings, and the **Hotkeys** table (rebindable with automatic conflict swapping; `Open / close this menu` always keeps a key). |
| **Photo** | **F12** clean frame capture (no overlays), **Format** (PNG monitor size, PNG full render size, JPG full render size), **Folder** (default `Pictures/DOA4`), and **In-game snapshots** auto-copy (saves a full-quality copy whenever you save to DOA4's in-game Album). |
| **Extras** | **Vanilla DoA4 content only** toggle (restart), **Hide duplicate imported costumes** toggle (restart), **Unlocks** (characters, costumes, voices, stages, or everything — auto-backs up your save first) & **Wipe unlocks...**, **Game tweaks** (*All stages in Tag battle*, *Hidden characters in multiplayer select*, *Alpha-152 playable* [restart]), **Extra costumes** (*Helena's opera dress*, *Kokoro's kimonos*, *Christie's cutscene costume* — with reflections/shadows after restart), **Physics** (`Age:` 1–99; 18 = retail), and the **DOAX2**, **DOA2U (NTSC)**, and **DOA3 (Japan)** importers. |
| **Online** | **DOA ONLINE** status, **Gamertag**, **Current Connections** (room pings & Auto delay), **Input delay** (Auto / Manual 1–8), **Show ping and input delay** (`F9`), **Ping when it's your turn to ready up**, **Check for Updates**, **Read release notes**, **Start-up update notice**, and **Open session logs**. |
| **Achievements** | View all ReXGlue SDK achievements, unlock progress, gamerscore, icons, and descriptions directly inside the Esc menu. |

![A snapshot from the game's photo mode, saved as a full-quality copy (shown here reduced)](docs/images/photo-mode.jpg)

### Controller navigation

- Press the **Xbox / PS button** (or Series **Share** / PS **touchpad**) to open and close the menu (requires default `input_backend = sdl`; disable with `guide_button = false` in `dead_or_alive_4.toml`).
- Navigate with **D-pad / Left stick**, **A** to confirm, **B** to cancel/back, **LB / RB** to switch tabs, and **Right** from the Online tab header to reach **Quit Game**.
- If Windows Xbox Game Bar or Steam overlay intercepts the Guide button, turn off its controller shortcut in Windows/Steam settings.

### Hotkeys

Default keys (all rebindable under **Controls -> Hotkeys**):

| Key | Action |
|---|---|
| **Esc** | Open / close the Esc menu |
| **F1** | Toggle Free Camera *(offline and fullscreen online spectating; controller default: `L3 + R3`)* |
| **F2** | Cycle live frame data display (`Off` / `Simple` / `Detailed`, *local only*) |
| **F3** | Debug overlay |
| **F4** | Settings overlay |
| **F5** | Achievements overlay |
| **F6** | Diagnostics overlay |
| **F7** | Show / hide FPS counter |
| **F8** | Online: mark a glitch and save frame-by-frame trace CSVs to the session folder |
| **F9** | Show / hide online ping, input delay, and rollback HUD |
| **F10** | Show / hide live hitboxes & hurtboxes *(local only)* |
| **F11** | Toggle fullscreen / windowed |
| **F12** | Take a full-quality photo |
| **Backtick (`` ` ``)** | Open / close the console |

---

## Updating

- **In-game updater (Windows & Linux):** Open **Esc -> Online** and click **Check for Updates**. The game downloads the latest release archive, verifies its SHA-256 checksums, swaps the files in safely, and prompts you to restart.
- **Start-up notice:** When a new release is out, the title screen displays `"Update available: ..."` until you press Start (toggleable in **Esc -> Online**).
- **Manual update:** Download the latest `.zip` (Windows) or `.tar.gz` (Linux) from [Releases](https://github.com/Dwreckgg/doa4-online/releases) and extract it over your existing game folder (see [Manual update from older versions](#manual-update-from-older-versions) for step-by-step instructions).
- **RecompLauncher:** Also supported via [RecompLauncher](https://github.com/elripalda/RecompLauncher) (enable its beta toggle while releases are pre-releases). Note that its save backup targets `Documents\dead_or_alive_4`, not portable `user/` folders.

### Manual update from older versions

If you are running **`alpha-v0.4.24` or older** (or a legacy **`netplay-v1.0.x`** build), **Esc -> Online -> Check for Updates** can no longer update automatically — older loose-file releases have been retired, and current releases ship as `.zip` / `.tar.gz` archives. Do a one-time manual update to get back on the automatic updater:

#### Windows

1. Close DOA4 if it is running.
2. Go to the [Releases page](https://github.com/Dwreckgg/doa4-online/releases) and download the latest `DOA4-alpha-v...-Windows-x64.zip`.
3. Extract the `.zip` directly into your existing DOA4 folder and choose **Replace** / **Overwrite** when prompted.
   - *Optional clean folder:* If you want to clear out older unused `.dll` files, extract the `.zip` into a brand-new folder instead (outside OneDrive) and copy over your existing `dead_or_alive_4.toml` plus `game/` and `user/` folders (if present).
4. Launch `dead_or_alive_4.exe`.

#### Linux

1. Close DOA4 if it is running.
2. Go to the [Releases page](https://github.com/Dwreckgg/doa4-online/releases) and download the latest `DOA4-alpha-v...-Linux-x64.tar.gz`.
3. Extract it over your existing DOA4 folder (keep all bundled `.so` files beside `./dead_or_alive_4`):
   ```bash
   tar -xzf DOA4-alpha-v...-Linux-x64.tar.gz -C /path/to/your/doa4-folder
   ```
4. Launch `./dead_or_alive_4`.

#### Your saves, settings, and game files

- Overwriting the executable and runtime libraries does **not** touch `dead_or_alive_4.toml`, `game/`, `user/`, or your saves.
- If your saves are still in `Documents\dead_or_alive_4` (Windows) or `~/.local/share/dead_or_alive_4` (Linux), or your extracted game files are in another folder, the updated build will detect them and offer a one-click prompt on startup to move them into portable `user/` and `game/` folders (see [Saves, settings, photos and logs](#saves-settings-photos-and-logs)).
- Once updated to a current release, **Esc -> Online -> Check for Updates** will handle all future updates automatically again.

---

## Saves, settings, photos and logs

Starting with **`0.4.25`**, DOA4 Online is **portable by default**:

- **Saves & custom data (`user/` beside the exe):** Holds your saves, shader cache, `doax2_suits/`, `costumes/doa2u/`, `costumes/doa3/`, `colour_costumes/`, `online/identity`, and `netplay/sessions/` (changeable in **Esc -> Game -> Files and saves** or via `doa4_user_data` in `dead_or_alive_4.toml`). Keep your game folder outside OneDrive.
- **Game files (`game/` beside the exe):** Default extraction target for your DOA4 ISO, stored as a relative path so moving the entire game folder to another drive or PC works automatically.
- **Upgrading from older versions:** Players with existing saves in `Documents\dead_or_alive_4` (Windows) or `~/.local/share/dead_or_alive_4` (Linux), or external game files, are offered a one-click startup prompt to move them into `user/` and `game/` — or can do so later via **Esc -> Game -> Move files into game folder...**.
- **Settings:** `dead_or_alive_4.toml` beside the executable.
- **Photos:** Default to your system `Pictures/DOA4` folder (changeable in **Esc -> Photo**).
- **Logs:** `logs/dead_or_alive_4_NNN.log` beside the executable.

---

## Linux

Native Linux x86-64 builds (`DOA4-alpha-v...-Linux-x64.tar.gz`) ship with every release on the [Releases page](https://github.com/Dwreckgg/doa4-online/releases), built on Ubuntu 22.04 with bundled runtime libraries for **Ubuntu 22.04+, Debian 12+, SteamOS / Steam Deck, Fedora, and Arch**. Extract and run `./dead_or_alive_4` (keep all `.so` files beside the binary).

- **Cross-play:** Official Linux and Windows builds share the same build identity and cross-play in **DOA ONLINE**.
- **Portable folders:** Defaults to `user/` and `game/` beside `./dead_or_alive_4` (with startup migration from `~/.local/share/dead_or_alive_4`).
- **In-game updater:** Works natively on Linux via **Esc -> Online -> Check for Updates** (requires `curl` and `tar`, preinstalled on supported distros).
- **Proton & building from source:** The Windows build also runs under Proton (set `cheap_physical_protect = false` in `dead_or_alive_4.toml` if needed). To build natively from source, see [docs/BUILDING.md, section 12](docs/BUILDING.md#12-native-linux-build).

---

## macOS

Experimental native Apple Silicon (ARM64) macOS builds (`DOA4-alpha-v...-macOS-arm64.tar.gz`) are attached to releases on the [Releases page](https://github.com/Dwreckgg/doa4-online/releases), using the upstream SDL_GPU **Metal** renderer (macOS 26 or later). Extract the archive and open `Play DOA4 macOS.command` to launch.

- **First launch & Gatekeeper:** Builds are not notarized. On first launch, `Play DOA4 macOS.command` verifies bundled signatures and offers a one-time approval prompt to clear download quarantine on only the game binary, its dylibs, and the launcher script.
- **Graphics defaults:** Fresh macOS installations default to native 2x MSAA (toggleable via **Disable 2x MSAA** in **Esc -> Game -> Video**).
- **Online & rollback:** Supports local play and **DOA ONLINE** public lobbies with rollback and cross-play.
- **Updating:** Manual updates only for now — download and extract the newest `DOA4-alpha-v...-macOS-arm64.tar.gz` over your existing folder.
- **More details & building from source:** See [docs/MACOS_NATIVE.md](docs/MACOS_NATIVE.md).

---

## Troubleshooting

| Symptom | Cause & fix |
|---|---|
| Game does not start | Check the newest log in `logs/` (`[doa4][SETUP]` lines show which game folder was used and why). |
| Game does not start after Check for Updates | Rename `dead_or_alive_4.exe.old` (and any `.dll.old`) back, or extract the latest release archive over the folder. |
| Setup screen keeps reappearing | `dead_or_alive_4.toml` couldn't be written (check `logs/`), or the game folder moved. |
| *"This folder holds an unfinished extraction"* | An earlier extraction was interrupted. Delete that folder and extract again. |
| DOAX2 import refused | Use the **USA** DOAX2 disc/folder with **USA/Europe Rev 1** DOA4 files, ~1 GB free space, and write permissions in `user/`. |
| DOAX2 suits missing or mismatched online | Check `logs/`. If imported on an older version, run **Extras -> Import again...** and restart. |
| Slowdown on older/integrated GPU | Try **Esc -> Game -> Performance -> Batch GPU uploads** (may draw moving hair/cloth 1 frame late occasionally). |

---

## Known issues

| Issue | Status |
|---|---|
| Rare crash with `Call to invalid or unregistered function at guest address 0x...` at a specific move/moment | A guest function missed by the recompiler. Report it with `logs/` and the move/moment so it can be added. |
| Rare desync in DOA ONLINE rooms | Can still occur rarely (especially under high ping or aggressive delay). Report with match details and logs. |
| DOAX2 swimsuits visual polish | Some suits still have minor clipping, physics quirks, or visible seams; ongoing improvements are in progress. |
| Alpha-152 icon shows `?` in Team Battle lists and results screens | Proper icon planned. |
| Game folder stored inside OneDrive can crash on start or fail to save | Move the game folder outside OneDrive (e.g., `C:\Games\Dead or Alive 4 Online`). |
| Extras tab still prints `"DOAX2 swimsuits: N loaded"` while **Vanilla DoA4 content only** is enabled | Display text only; the swimsuits are hidden from costume select as expected. |
| Interrupted first-start Custom Costume generation leaves a `.tmp` file in `user/colour_costumes/` | Harmless; the next start regenerates any missing costume and you can delete the `.tmp` file. |

---

## Roadmap

Planned (no dates):
- **Implementing a native renderer.**

---

## Community & reporting bugs

Join the [Discord](https://discord.gg/3VtKVreXww) or [r/doa4online](https://www.reddit.com/r/doa4online) to find matches and share feedback.

Please report bugs on the [GitHub Issues page](https://github.com/Dwreckgg/doa4-online/issues):
1. Search existing issues first and add your details if one already matches.
2. Include your **version** (**Esc -> Online -> About**), steps to reproduce, offline vs. online, and whether DOAX2/DOA2U/DOA3 costumes are imported.
3. Attach your newest log (`logs/dead_or_alive_4_NNN.log`), plus the newest folder from **Esc -> Online -> Open session logs** for online issues (both players' logs help most).
4. **Never attach game files, disc images, or extracted assets.**

---

## Credits

- **Major thanks to NoRain211** for helping with development and driving major optimizations across netcode and CPU/GPU performance.
- **[CubicRt](https://github.com/CubicRt)**: author of the Apple Silicon macOS native Metal port ([CubicRt/doa4-online-mac](https://github.com/CubicRt/doa4-online-mac)).
- [parkerallan](https://github.com/parkerallan): the original [doa4-recomp](https://github.com/parkerallan/doa4-recomp) this is forked from, and the DOA2U recompilation netplay foundation this port built upon.
- The [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) team.
- **cambion0685 (Discord)**: the DOA2U model editor and conversion engine that powers the DOA2U costume import and in-game rendering (used with permission).
- **ryu_highabusa** ([xenia-canary/game-patches](https://github.com/xenia-canary/game-patches)): author of the Xenia Rev 1 game patches (`544307D1 - DEAD OR ALIVE 4 (Rev1).patch.toml`) behind **All stages in Tag battle**, **Alpha-152 playable**, **Hidden characters in multiplayer select**, and the unlockable cutscene costumes.
- [GekkoNet](https://github.com/HeatXD/GekkoNet) by HeatXD (input exchange) and [miniupnpc](https://github.com/miniupnp/miniupnp) by Thomas Bernard (router port mapping); licenses in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- Rollback research references (no code taken): [Project Slippi](https://github.com/project-slippi/Ishiiruka) (and Arte / [JulienBernard3383279](https://github.com/JulienBernard3383279), whose input-suggestion concept led to our 1-frame pad lag fix), [Flycast](https://github.com/flyinghead/flycast), [Xenia Canary netplay](https://github.com/AdrianCassar/xenia-canary) (AdrianCassar), [RMG-K](https://github.com/Jay-Day/RMG-K), [3SX](https://github.com/crowded-street/3sx), and [Giuroll](https://github.com/Hagb/giuroll).
- [sheikproject](https://github.com/sheikproject): heavily modified XeNTaX Blender DOA4 import script that informed the DOAX2 swimsuit converter recipe.
- Everyone who playtested online, downloaded the port, and reported bugs.

Full attributions and licenses are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

---

## Contributing, license & AI disclosure

- **Contributing:** Pull requests are welcome! See [docs/BUILDING.md](docs/BUILDING.md) to build from source.
- **License:** [MIT License](LICENSE). Third-party code keeps its own licenses ([THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)). No game data is included.
- **AI disclosure:** AI tools were used to help write and test the code and documentation of this branch.
