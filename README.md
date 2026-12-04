# Dead or Alive 4 Online

**Join the Discord: [discord.gg/3VtKVreXww](https://discord.gg/3VtKVreXww)**

![Dead or Alive 4 Online title screen running on PC](docs/images/title-screen.jpg)

**Dead or Alive 4 Online** is a native Windows build of **Dead or Alive 4** (Xbox 360) with **DOA ONLINE**
public lobbies and leaderboards plus private two-player online matches, statically recompiled with the
[ReXGlue SDK](https://github.com/rexglue/rexglue-sdk). It also builds **58 swimsuits from Dead or Alive Xtreme 2**
(DOAX2) and **costumes from Dead or Alive 2 Ultimate** (DOA2U) on your PC from your own discs. This is
**alpha 0.3.9**: it works and is used, but it is still an alpha, and the [known issues](#known-issues) are listed
below. **No game data is included.** You need your own copy of the game, and optional costume imports need your own
DOAX2 / DOA2U discs.

It is a fork of [parkerallan/doa4-recomp](https://github.com/parkerallan/doa4-recomp), published at
[Dwreckgg/doa4-online](https://github.com/Dwreckgg/doa4-online). On top of it: **DOA ONLINE** public rooms and
leaderboards, private lobby-code **online play** (down to 1-frame input delay), DOAX2 swimsuits, DOA2U costumes,
colour costumes for Alpha-152 and Spartan-458, a first-run setup that finds or extracts the game files, an Esc menu
(with full controller navigation, rebindable hotkeys, graphics and display options), experimental 120 / 240 / unlocked
frame rate support, an option to skip the boot intro,
full-quality photos, a toggle to unlock all in-game content, and more.
Building it yourself is for contributors: see [docs/BUILDING.md](docs/BUILDING.md).

## Easy setup and how to play online with a friend

You do not need to build anything. Each player does steps 1-3 once.

**What you need:** Windows 10 or 11, 64-bit; a CPU with SSE4.2 (Intel Core from 2008 (Nehalem) / AMD FX from 2011 (Bulldozer) or newer) and at
least two cores; the Microsoft Visual C++ 2015-2022 x64 runtime (if it is missing, the game stops with a "VCRUNTIME140.dll was not found" style error: install it from
[Microsoft's download page](https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist));
your own copy of *Dead or Alive 4 (USA, Europe) (Rev 1)* as a disc image (`.iso`) or an extracted
folder; and, only for the swimsuits, your own **USA** copy of *Dead or Alive Xtreme 2*.

1. **Download the game program.** Open the
   [Releases page](https://github.com/Dwreckgg/doa4-online/releases), pick the newest `alpha-v...`
   release and download `DOA4-alpha-v...-Windows-x64.zip`. Both players must use the **same** release. If you
   already have an older copy, update it in the game instead: see [Updating](#updating).
2. **Unzip it** into a folder of its own, for example `C:\Games\Dead or Alive 4 Online` (any
   characters work in the path, Japanese folder names included).
3. **Start `dead_or_alive_4.exe`.** The first time, the game shows its setup screen:

   ![The setup screen: choose the disc image or the extracted folder](docs/images/setup-screen.png)

   - Pick your *Dead or Alive 4* disc image or an already extracted game folder, and it sets itself up
     (it shows the space needed and free, and a progress bar). No game data comes with the download.
   - **Optional: the DOAX2 swimsuits.** The setup then offers the swimsuits: pick your **USA** DOAX2 disc
     image (`.iso`) or its extracted folder. Nothing from DOAX2 is installed or downloaded: the game
     builds the swimsuits on your PC, which takes a few seconds on a recent PC, and writes about 535 MB
     into your saves folder (it needs about 600 MB free there). Press **Start without swimsuits** to
     skip it; you can import later from the Esc menu ([DOAX2 swimsuits](#doax2-swimsuits-and-doa2u-costumes)).
   - **Optional: the DOA2U costumes.** Below the swimsuits, pick your *Dead or Alive 2 Ultimate* (NTSC) disc image
     or folder. The import runs while you play and takes about 10 minutes on a fast PC (longer on a slower one);
     restart the game when it is done. See [DOAX2 swimsuits and DOA2U costumes](#doax2-swimsuits-and-doa2u-costumes).
4. **Connect.** In the game press **Esc** and open the **Online** tab.
   - The **host** presses **Host**, then **Copy** to copy the code, and sends it to the friend.
   - The **friend** pastes the code and presses **Join**.
   - **Windows Firewall:** when Windows asks, tick **both Private and Public** and allow the game
     (both players). If the prompt is hidden behind the game, press **Alt+Tab**.
5. **Play.** When both show *Connected*, the host presses **Start online session**. Both games
   restart into the session (host = player 1). Pick **Versus**, your characters and a stage, and
   fight. Everything is unlocked in a session and your own save is never changed.
6. **Finish.** **Leave online session** in the Online tab; both games restart offline.

**Can't connect?** On the host's router, turn on UPnP or NAT-PMP, or forward **UDP port 7200** to the host's PC.
If the friend's game shows its own code while connecting, the host can type it under
**Strict router?** and press **Reach out**. More detail, and what each message means:
[Online play](#online-play-in-more-detail).

## Online play in more detail

**How it works:** online play links the two games so they play as if both players sat at one console. The host is player 1 and the friend is player 2 of an ordinary offline game (pick **Versus**, characters and a stage as you would at home), and each player's controller input is sent to the other PC. This is the private mode with a lobby code, in the Esc menu's **Online** tab. The game's own online mode, with public lobbies, rooms and ranking boards, is [DOA ONLINE](#doa-online-the-games-own-online-mode).

**Language in a session:** both games use the host's text language and subtitles. Your own choice is not
changed, and it is back when the session ends.

**Slower PCs:** both games run at the speed of the slower PC. On a CPU with fewer cores (for example 4
cores) the game can slow down a lot when playing online. Online, avoid the CPU-heavy stages, such as
Savannah Safari and Experimental Playground, and avoid the DOAX2 swimsuits: they take more CPU than the
original DOA4 costumes.

**Slow graphics card:** if your graphics card is the slow part (a built-in or older card), try the Esc menu,
**Game** tab, **Performance**, **Batch GPU uploads (for slower graphics cards)**. It can raise the frame rate; as a
side effect, hair and other moving parts can be drawn one frame late now and then. It does not help a slow CPU,
which is what slows online play down above. Online, the host's choice is used for both players, so the host ticks
it. If the game ran slowly for you before 0.3.6 because of the graphics card, please try it and tell us how it goes
in [issue #20](https://github.com/dwreckgg/doa4-online/issues/20): your graphics card, the frame rate with it off
and on, and anything that looks wrong.

**Worker order (host only):** since 0.3.6 an online session runs the game's job workers side by side, in one fixed
order that both PCs follow (`netplay_worker_order = "lanes"` in `dead_or_alive_4.toml`, the default). The host can
set it to `"serial"` to run them one at a time as 0.3.5 did; the host's choice is used for both players. Try it only
if sessions end with "could not keep the session's timing" or go out of sync where 0.3.5 did not, and say so in an
issue.

Both players need the **same** release: the online handshake compares the compiled code, so two
different builds refuse each other. The releases are built by GitHub Actions and published as
pre-releases named `alpha-v<x.y.z>` on
[the Releases page](https://github.com/Dwreckgg/doa4-online/releases). A release holds the game's exe
and its two DLLs (the zip also holds RecompLauncher's `recomplauncher.json`), never game data. `SHA256SUMS.txt` (in the zip and on the page) holds the SHA-256 of
the three files.

**Firewall (both players):** the first time you **Host or Join**, Windows asks whether to allow the game
through the firewall. Tick **both Private and Public networks**: Public is unticked by default, and a
Public network then blocks the connection. The prompt can hide behind the fullscreen game: press
**Alt+Tab**. If the other player still cannot connect, turn on UPnP or NAT-PMP in the host's router, or forward
UDP 7200 to the host PC.

**When the code does not connect:** the host's game asks the router to open its port (UPnP or NAT-PMP). If the
router does not, the host's tab offers **Strict router?** ("If the other player cannot connect, type
the code they show and press Reach out."); failing that, forward UDP port 7200 (DOA4 uses 7200-7215:
7200 unless another program holds it) on the host's router to the host PC. Some routers refuse a
mapping that expires after an hour; the game then asks for a permanent one. A permanent mapping stays
until the router restarts or you remove it in the router's own settings. While hosting, the host's tab
shows a **Router:** line: whether the router opened the port, whether it sits behind another router or
the internet provider's equipment, or whether the game's traffic may leave through another address (a
VPN, or a second internet connection). When it says so, the other player hosts instead, or the host
uses **Reach out** with the joiner's code; for a VPN, the host can also turn the VPN off for the game.

**What the messages mean:**

| Message | Meaning |
|---|---|
| "You have an older release (...): press Check for Updates, then restart the game." / "The other player has an older release (...): they need to press Check for Updates." | Two different releases: refused at the handshake. The older side updates. A copy from the old `netplay-v1.0.x` releases is always the older one, whatever its numbers; the message then shows both full tags. |
| "You run a self-built exe ..." / "The other player runs a self-built exe ..." | One game was built from source: both should use the latest release. On an old `netplay-v1.0.x` copy, "The other player runs a self-built exe" also appears when the other player has the alpha: press **Check for Updates**. |
| "The game files differ (...): both players need the same game files." | The named file groups of the two games' data differ. |
| "A direct connection is not possible between your networks; relay arrives with lobbies." | The routers change the port per destination (symmetric NAT), or every attempt to connect failed: the two PCs cannot reach each other directly yet. Before that sentence the message asks the joiner to swap ("If it still fails, swap: you host, and the other player joins with your code."): the joiner hosts and the host joins with the joiner's code, which often works when only one router is the problem. |
| "Waiting for the other player..." | The other player's input is late and the game holds. After 10 s: "The other player stopped responding. The session ended; both games restart." |
| "The games went out of sync. The session ended; both games restart." | A desync. Both games wrote diagnostics: send the session logs (below). |
| "This PC could not keep the session's timing. The session ended; both games restart." / "The other player's PC could not keep the session's timing. ..." | One PC fell more than 8 seconds behind in a frame (a long hitch: a virus scan, another heavy program) and ended the session cleanly before the games could go out of sync. Close other heavy programs and start a new session. If it happens again, send the session logs (below) of the PC that shows "This PC". A hitch longer than 10 s can show "The other player stopped responding" on the other PC instead. |

**Session logs:** **Open session logs** in the Online tab opens `<saves folder>\netplay\sessions`
(the saves folder is the one the Game tab shows, [Saves, settings, photos and logs](#saves-settings-photos-and-logs)). After a
desync, send the newest session's folder. If you pressed F8 during the session, send that session's folder too: it
holds the trace files.

## DOA ONLINE (the game's own online mode)

**What it is.** DOA4's own online mode, the one the Xbox 360 game ran through Xbox Live, with its lobbies, rooms and
ranking boards. This build runs it through a server that stands in for Xbox Live. You do not need an Xbox account.

**How to get in.** Start the game and pick **DOA ONLINE** on MODE SELECT. It is on for everyone; there is no switch to
turn it on. Your gamertag and the sign-in line are in the Esc menu's **Online** tab (**Gamertag**; "DOA ONLINE: signed in
as <name>").

**Ranks.** Every match played through a public lobby is ranked. Private matches through a lobby code don't affect your
rank. The project owner may reset all ranks in the future, for example when rollback netcode is released. Avatars,
lobbies, cosmetics and Zack cash are never reset.

**Chat.** There is no voice chat. You can type messages to other players only in the avatar lobby, after you leave the
match queue.

**What you need.**
- The same release as the other players: the server and the game compare the build, and rooms made by other builds are
  not listed.
- A connection that can reach the server. The game tries a direct link to the other player first and uses the server as
  a relay when it cannot.
- The costumes in a DOA ONLINE room are DOA4's own: DOA2U costumes, DOAX2 swimsuits and the colour costumes are not
  offered for now. Extra costumes are planned for DOA ONLINE later, once the public lobbies are more polished.

**Players and ping.** In the Esc overlay menu's **Online** tab, under **Current Connections**, each other player in your
room shows as "NAME: ping N ms, auto input delay = N frames", or "NAME: measuring" until the game has a ping for them.

**Gamertag rules.** 1 to 15 characters. Letters in either case (kept as you type them), digits and single spaces. The
first character must be a letter. No space at the start or the end, no two spaces in a row. A new gamertag is used from
the next start. Two players can have the same gamertag. If a name does not fit, the tab says: "Use 1 to 15 letters,
numbers and single spaces, starting with a letter." The hint under the field says: "1-15 letters, numbers and spaces,
starting with a letter."

**What the server keeps.**
- Your sign-in key (made by your game) and the gamertag with it, a player number, and your ranking-board results. A
  gamertag and number are tied to the key, so your saved identity stays yours. Keep the file `online\identity` in your
  saves folder if you want the same gamertag on a new PC.
- The server's log holds counts and errors only: no names beside addresses, no history of who played whom.
- Rooms last while a host keeps one open (a room with no heartbeat for 15 s is removed).
- It does not keep your saves or game files.

**Server limits.** If a server limit stops you, the Online tab says which, and a new player who was refused is offered
**Restart now** when there is room.

**Ranking boards.** Boards download when you sign in and again when you open one that is not fresh. World Popularity
and Strength are not available yet.

**DOA ONLINE and private matches.** DOA ONLINE has public lobbies and rooms (up to 6 players, supporting 1v1 and 3-4
player Tag). Private matches through a lobby code (Host / Join in the Esc menu's **Online** tab) are a separate mode
for the two of you only, with no server lobbies, and they don't affect your rank. While you are in a DOA ONLINE room,
**Host** and **Join** are greyed and the tab says: "Please exit the Online Lobby match if you'd like to Host or Join a
Private match via Lobby Code". The input delay is set in the same place for both (**Input delay**, **Auto** or **Manual**
1 to 8 frames, down to 1 frame on low-ping connections <= 25 ms).

**Known issues.** A DOA ONLINE room match can, rarely, go out of sync. The server can be busy or full in release week.

## DOAX2 swimsuits and DOA2U costumes

### DOAX2 swimsuits

The game can build 58 swimsuits from *Dead or Alive Xtreme 2* as extra costumes for the girls. They
come after each character's own and extra costumes on the costume select screen, and you can pick them
straight away on any save.

![Ayane and Tina in two of the DOAX2 swimsuits, in Training mode](docs/images/doax2-swimsuits.jpg)

- **You need your own USA copy of DOAX2**, as a disc image (`.iso`) or an extracted folder. Other
  pressings do not match and are refused as a wrong disc. Your *Dead or Alive 4* files must be the Rev 1
  files the game is set up with.
- **Where:** on the first start (the setup screen's optional step), or any time in the Esc menu: **Extras**
  tab, **Import DOAX2 swimsuits...** (it reads **Import again...** once you have them). It shows its
  progress and has **Cancel**.
- **How long, how much:** under a minute on a recent PC (all 58 suits took about 6 seconds on the test PC
  with its default threads, about 17 seconds on one thread). It writes about 535 MB into a
  `doax2_suits` folder in your saves folder and needs about 600 MB free there while it works. Nothing
  else is written, and DOAX2 itself is only read.
- **Restart to use them.** When an import changes the suits, the result screen offers **Restart now**.
  Host and Join stay off until you restart.
- **Costumes:** importing also unlocks all the DOA4 costumes for the nine girls who have them. Your save
  isn't changed.
- **Age:** (Extras tab, Physics) sets the breast movement for every costume. Off is retail DOA4; on, the
  slider goes from 1 to 99, and 18 is retail. It takes effect at once. Online, the host's setting is used.

**Online with swimsuits:**

- A player with the suits keeps them in a session. If the other player does not have them, that player
  sees **COS. 1** for those costumes.
- A session where only one player has the suits has weaker protection against the two games drifting
  apart (a desync). The Online tab says who has them (*Swimsuits: both*, *only you*, *only the other
  player*, or *neither player*).
- Two players without the swimsuits play exactly as before.
- Two imports made by different versions of the importer count as different imports.

### DOA2U costumes

The game can also build the costumes of *Dead or Alive 2 Ultimate* as extra costumes. They come after each
character's other costumes on the costume select screen.

- **You need your own copy of the NTSC version of DOA2U** (the European PAL version does not work), as a disc image
  (`.iso`) or its folder. A copy the costumes cannot be built from is refused, and nothing is changed. The folder's
  name must use English letters for now. Windows only for now.
- **Where:** on the first start, the setup screen has a DOA2U step under the swimsuits: pick the disc image or the
  folder, and the import starts by itself once the game is set up (the game does not wait for it). Or any time in the
  Esc menu: **Extras** tab, **Import DOA2U costumes...**. It shows its progress ("Converting: N of 256 jobs done",
  then an estimate of the time left) and has **Cancel**.
- **The importer is downloaded once.** The game's zip does not carry the DOA2U importer. The first import downloads
  it from the release page on GitHub (`DOA2U-importer-<id>.zip`, about 171 MB) and unpacks it into the `doa2u`
  folder beside `dead_or_alive_4.exe` (about 412 MB). The import shows "Downloading the DOA2U importer: N of 171 MB",
  then "Unpacking the DOA2U importer: N of 790 files". The file is checked against the checksum built into the game
  before it is used. Later imports, and game updates whose importer did not change, download nothing.
- **No connection, or the download fails?** The import says why and keeps the importer you already had, if any. Press
  **Import** again later, or do it by hand: download `DOA2U-importer-<id>.zip` from the same release's page, delete
  the old `doa2u` folder beside `dead_or_alive_4.exe` if there is one, and unzip the file so that the `doa2u` folder
  sits beside `dead_or_alive_4.exe`.
- **How long, how much:** the first import took 9 to 11 minutes on the developer's PC (AMD Ryzen 7 9800X3D, 32 GB
  DDR5-5600, Samsung 990 PRO NVMe SSD), not counting the importer download; it can take longer on a slower PC.
  Importing again later reuses what was already built, so it is much quicker (about 20 seconds when nothing changed).
  It needs about 3 GB free in your saves folder while it works, and about 4.2 GB more from a disc image, plus about
  412 MB for the importer in the game folder. The costumes go in `costumes\doa2u` in your saves
  folder; DOA2U itself is only read.
- **Restart to use them.** When the import is done, **Restart now** puts them in place. If the game closes while an
  import is running, the next start offers **Import the DOA2U costumes again** or **Start without DOA2U costumes**.
- **Offline only for now.** Online sessions use DOA4's own costumes, whether or not the players have DOA2U costumes.
  The DOA2U costumes will be made available online in a future update.
- **Thanks to cambion0685** (Discord), whose DOA2U model editor and import tool this is built on (see
  [Credits](#credits)).

## Colour costumes

Since 0.3.8 Alpha-152 and Spartan-458 have new colour costumes
([issue #13](https://github.com/dwreckgg/doa4-online/issues/13)):

- **Alpha-152:** COS. 2 red, COS. 3 blue and COS. 4 lilac. COS. 1 is unchanged; COS. 2 used to be a copy of
  it. She needs **Alpha-152 playable** (Esc menu, **Extras** tab).
- **Spartan-458:** COS. 8 Halo 3 pink, COS. 9 Halo 3 orchid, COS. 10 Halo 2 orange and COS. 11 Halo 2 cyan,
  after her seven own costumes, which are unchanged.
- **Made on your PC.** No game data comes with the download: at the first start the game makes the seven
  costumes from your own *Dead or Alive 4* files and checks each one. It takes about a second; meanwhile the
  window title says "Preparing colour costumes". They go into a `colour_costumes`
  folder in your saves folder (about 86 MB), and later starts use them as they are.
- **If one cannot be made** (for example the drive is full), that costume shows a stand-in on your PC, and
  the game tries again at the next start. The log's `[doa4][COLOURS]` lines say why.
- **Online:** every 0.3.8 session has the seven colour costumes, for both players, whether or not they have
  the swimsuits. A PC that shows a stand-in plays the same match; only the look differs on that PC.
- **Vanilla DoA4 content only** (Esc menu, **Extras** tab) leaves them out of offline play
  ([the Esc menu](#the-esc-menu-and-hotkeys)).

## Updating

When a new release is out, press **Check for Updates** in the Online tab of the Esc menu: it shows the
newest release, downloads its three files, checks each against its `SHA256SUMS.txt`, swaps them in, and
asks you to restart. Press it again if it says to. It is off while you are online. Both players need the
same release. You can also download the new zip and unzip it over the old folder.

When a newer release is out, the title screen also says so ("Update available:" with its version number)
until you press Start. It only tells you and downloads nothing; turn it off in the Online tab with **Tell me
about new versions at start-up**.

- **The launcher is retired for now.** The DOA4 launcher is not shipped with the releases any more, and its
  Update button should no longer be used: start `dead_or_alive_4.exe` and use **Check for Updates**. It may come
  back later.
- **Copies from the old `netplay-v1.0.x` releases** (v1.0.7, v1.0.9 and so on): press **Check for
  Updates** once. A last bridge release on the old channel carries the alpha build, and from then on the
  game follows the `alpha-v...` releases.

### RecompLauncher

You can also install and update the game with [RecompLauncher](https://github.com/elripalda/RecompLauncher). It sets
the game up from your own copy (disc image or extracted folder) and backs up the saves the game keeps in
`Documents\dead_or_alive_4` (not a moved `doa4_user_data` folder). While the releases are pre-releases, the launcher
only shows them with its beta button. Online, both players still need the same release.

## The Esc menu and hotkeys

Press **Esc** at any time in the game to open the menu, and **Esc** again (or **Close (Esc)** at the
bottom) to close it. You can also open and close it with the Xbox / PS button of a controller (see
**The menu from a controller** below). **Esc** is the menu's key until you change it
under **Controls > Hotkeys**; the other keys named below are the defaults. Your choices are saved to `dead_or_alive_4.toml` next to the exe and come back on
the next start. The menu has five tabs: **Game**, **Controls**, **Photo**, **Extras** and **Online**.
The red **Quit Game** button at the top right asks first ("Quit the game? Any unsaved progress will be lost."):
**Quit** closes the game, and **Cancel** (highlighted first) goes back to the menu. While a DOA2U or DOAX2
costume import is running, the window also says that the import will stop and is offered again at the next start.

**Game**, from the top:
- **Display mode:** Windowed, Borderless fullscreen, or Exclusive fullscreen (experimental). The note
  under it: "Experimental: measured no lower input lag than borderless fullscreen." **F11** switches
  between fullscreen and windowed without opening the menu (see **Hotkeys** below).
- **VSync** (off unless you turn it on): "Removes tearing on monitors without G-Sync/FreeSync; can add up
  to one screen refresh of input lag."
- **Output size:** the size of the window in Windowed, the monitor mode in Exclusive fullscreen, and
  always the desktop size in Borderless fullscreen. "The size the picture is shown at. Render scale sets
  how sharp the game draws."
- **Show FPS over the game (F7).**
- **Render scale:** x1 (1280x720), x2 (2560x1440), x3 (3840x2160) or x4 (5120x2880, supersampling).
  It takes effect after a restart: until then the tab says "Applies after a restart (running at x1)."
  (with the scale the game runs at), and **Restart now** restarts the game for you.
- **Anti-aliasing:** Off, FXAA or FXAA Extreme. "The game uses 2x MSAA; FXAA Extreme suits it best. FXAA
  also softens text a little."
- **Texture filtering:** Off, 2x, 4x, 8x or 16x. "Applies to textures as the game draws them; you may
  see it after the next screen loads."
- **Volume:** the game's overall loudness on your PC, 0 to 200 % (100 % by default), with a **Reset**
  button and **Slow the sound with the game (online)** (on by default, prevents audio crackling if an online match slows
  down). It acts at once. In an online session the tab says "In an online session the volume is kept until the game
  closes."
- **Speakers:** Automatic, Stereo or 5.1 surround. "Automatic follows Windows: 5.1 when the speakers are
  set to 5.1 or more, stereo otherwise. 5.1 surround always sends six channels." It takes effect after a
  restart: until then the tab says "Applies after a restart (running on Automatic)." (with the choice
  the game runs on) and offers **Restart now**. **Output device** under it shows how many channels your
  device has and what the game is sending.
- **Language:** the game's text language: English, Japanese, French, German, Italian, Spanish,
  Traditional Chinese or Korean. Your pick is applied to the running game and kept for the next start.
  The text language and subtitles you choose on the game's own options screen are kept the same way.
- **Start-up:** **Skip the intro at start-up** (off unless you turn it on): "Starts at the title screen.
  Applies at the next start."
- **Game files:** the folder the game runs from, with **Change...** to pick another and **Open
  folder**. "A new location is used from the next start."
- **Saves:** the folder that holds your saves and shader cache.

**Unlocked frame rate (experimental, Windows D3D12):** DOA4 runs its game logic at 60 fps. You can optionally enable
predicted intermediate frames at **120 fps**, **240 fps**, or **unlocked** by adding `unlocked_frame_rate = 120` (or
`240`, or `0` for unlocked) to `dead_or_alive_4.toml` next to `dead_or_alive_4.exe` and restarting the game (default is
`60`, completely off with zero overhead). Every real 60 Hz frame stays pixel-exact and the 60 Hz simulation is never
altered; an automatic adaptive GPU/CPU budget guard steps down smoothly if a heavy scene or high render scale would
ever slow the game below 60 Hz.

The top of the Game tab:

![The top of the Esc menu's Game tab: the Quit Game button, the tabs, display mode, VSync, output size, Show FPS and render scale](docs/images/game-tab.png)

**Controls**
- **Controller:** pick **Player 1** to **Player 4**, then click a button in the list and press the
  controller button you want for it (Esc cancels). **Reset Player N** restores the default layout.
  Remapping needs the SDL input backend (`input_backend = sdl`).
- **Vibration (Player N)** under the player buttons (on unless you turn it off): off means the controller in
  that slot never vibrates, and unticking it stops a vibration at once. It works with every input backend. It is
  your own setting: online, the other player's game is not affected.
- **Keyboard:** **Use keyboard as controller** turns keyboard play on. Choose which player the
  keyboard is (**P1** to **P4**), click an action and press the key you want for it; **Reset keyboard**
  restores the defaults. Esc opens the menu, so the keyboard's Start is Enter. The **Guide** row (no key
  by default) opens and closes the menu from the keyboard, while **Use keyboard as controller** is on;
  the game never sees that key as a button.
- **Hotkeys:** a table under the keyboard keys with one row for each key that does something outside the
  fight: **Open / close this menu** (Esc), **Fullscreen / windowed** (F11), **Take a photo** (F12),
  **Show frames per second** (F7), **Show online ping and delay** (F9), **Mark an audio glitch in the
  online log** (F8), **Diagnostics overlay** (F6), **Debug overlay** (F3), **Settings overlay** (F4) and
  **Console** (Backtick). Click a key, press the key you want (Esc cancels; a mouse button is not
  accepted here), and the row shows it at once. **Clear** sets a row to "(none)": it then has no key.
  **Reset hotkeys** puts every row back to the key named above. Your keys are saved and come back on the
  next start, also when you change them during an online session (they are your own, like the keyboard
  keys).
  - If the key you press is already used by another row (in this table or in the keyboard table), the
    two swap: the other row gets the key this row had.
  - The menu always keeps a key: it has no **Clear**, and a change that would leave it without one
    is refused with "The menu needs a key: pick another key for ...".
  - **Reset hotkeys** and **Reset keyboard** can take a key from a row of the other table. That row is
    then set to "(none)", and the red line under the table says so ("Set to (none), its key is used by
    the reset: ..."). Set it again if you want it.
  - Text and buttons that name a key (the **Show FPS** box, **Close**, the Photo tab) show the key you set.

**Photo**
- **F12** (or the key you set for **Take a photo**) saves a photo of the game's own frame at the render scale, without any overlay.
- **Format:** PNG at monitor size (the default), PNG at full render size, or JPG at full render size.
- **Folder:** where photos go (default `Pictures\DOA4`): **Choose folder...**, **Open folder**, and
  **Use default** to go back to the default.
- **In-game snapshots:** "Also save a full-quality copy when you save a snapshot to the in-game Album"
  saves a full-quality copy of every snapshot you save in the game's own photo mode (the game's Album
  keeps a small, compressed copy).
  ![A snapshot from the game's photo mode, saved as a full-quality copy (shown here reduced)](docs/images/photo-mode.jpg)

**Extras**
- **Vanilla DoA4 content only** (off unless you turn it on), with the note beside it "(Turns off all custom
  costumes not included inside the retail DoA4 game files)". While it is on, the costume select screen leaves
  out the [colour costumes](#colour-costumes) and the DOAX2 swimsuits, and **Import DOAX2 swimsuits...** is off
  ("off: vanilla mode"). Nothing is deleted. The game tweaks, the extra costumes and **Age:** follow their own
  boxes as usual. It applies after a restart: until then the tab says "Applies after a restart" and offers
  **Restart now**. It only changes the game you start: an online session ignores it, and it is not sent to the
  other player.
- **Unlocks:** Unlock all characters, Unlock all costumes, Unlock all system voices, Unlock all
  stages, or Unlock everything. Load your profile first (reach the main menu). Before the first unlock
  the game backs up your save, and the tab shows where.
- **Game tweaks:** "All stages in Tag battle", "Hidden characters in multiplayer select" and "Alpha-152
  playable". "Alpha-152 playable" applies after a restart: the tab says so and offers **Restart now**.
- **Extra costumes:** "Helena's opera dress", "Kokoro's pink and blue kimonos" and "Christie's cutscene
  costume", added after each character's own costumes. Since 0.3.8 the opera dress and the kimonos show in stage
  reflections and shadows: the game builds those copies from your game files at start-up, so after ticking one of
  them the tab offers **Restart now**.
- **Wipe unlocks...** locks everything again, as in a new save, after it asks; a backup of your save is
  made first.
- **Physics:** **Age:** sets the breast movement for every costume. Off (the default) is retail DOA4; on, the
  slider goes from 1 to 99, and 18 is retail ("Breast movement. 18 is the default amount of physics in retail
  DOA4."). It takes effect at once. Online, the host's setting is used for both players.
- **DOAX2 swimsuits:** **Import DOAX2 swimsuits...** (or **Import again...**), then **Restart now** to
  use them; see [DOAX2 swimsuits](#doax2-swimsuits-and-doa2u-costumes).
- **DOA2U costumes:** **Import DOA2U costumes...** (NTSC disc image or folder), then **Restart now** once
  finished; see [DOA2U costumes](#doa2u-costumes).

**Online**
- **Play with a friend:** **Host** shows **Your code** (**Copy** puts it on the clipboard); the other
  player types it and presses **Join**. The tab then shows the connection and the ping. The host
  presses **Start online session** to begin, and **Leave online session** ends it. **Disconnect**
  stops hosting or drops the connection before a session starts.
- **Input delay:** **Auto**, or **Manual** with a slider from **1 to 8 frames** (applies to both private matches and
  DOA ONLINE rooms). Auto picks 1 frame at <= 25 ms, 2 at 26-65 ms, 3 at 66-105 ms, 4 at 106-140 ms, 5 at 141-175 ms,
  6 at 176-210 ms, 7 at 211-245 ms, and 8 above 245 ms. Once connected, the host sees what Auto picks for the measured
  ping.
- **Router:** (the host, while hosting) what the router did with the game's port: opened it, sits behind
  another router or the internet provider's equipment, opened it but the game's traffic may leave
  through another address (a VPN, or a second internet connection), or did not open it. In the last
  three cases the line is highlighted and the hint below says what to do: often, let the other player
  host; for a VPN, turn the VPN off for the game.
- **Strict router?:** if the other player cannot connect, type the code their game shows and press
  **Reach out**.
- **Show ping and input delay during matches (F9)** (on unless you turn it off): a small box at the top
  of the screen while you fight online.
- **Check for Updates** downloads the newest release, **Read release notes** opens the GitHub releases page, and
  **Open session logs** opens the folder of online session logs. **About** shows which version you run.
- **Tell me about new versions at start-up** (on unless you turn it off): when a newer release is out,
  the title screen shows "Update available:" with its version number (for example "Update available:
  0.3.2") until you press Start. It only tells you; **Check for Updates** does the download.

During an online session some options are locked so both games stay identical: the Extras tab, options
that need a restart, the language, and changing the game folder. Controls tab settings changed during a
session (button remaps, the keyboard keys and player, **Use keyboard as controller** and
**Vibration (Player N)**) are your own and are kept. Other settings changed during a session are
restored when it ends.

**The menu from a controller**

Press the **Xbox button** (or the **PS button**) of a controller while the game window has focus to open
the menu, and press it again to close it. The game never sees that button. The controller that opened the
menu drives it:
- The D-pad or the left stick moves, **A** presses the highlighted control, **B** goes back (it closes an
  open drop-down list).
- **LB** and **RB** step to the previous and next tab.
- With the **Online** tab's name highlighted, **Right** goes up to **Quit Game** and **Left** comes back,
  and in the window **Quit Game** opens, **B** is the same as **Cancel**.
- The key buttons in the Keyboard and Hotkeys tables are skipped (a key is pressed on the keyboard, or
  clicked with the mouse); **Clear** and **Reset hotkeys** can be reached. To give a controller control a
  new button, click its row, then press the button (**A** or any other).
- On a Series controller the **Share** button, and on a PS controller the touchpad, open and close the
  menu too.
- Windows' Xbox Game Bar may open on the same button. Turn it off in **Settings > Gaming > Xbox Game Bar**
  ("Open Xbox Game Bar using this button on a controller"). Steam's overlay can also take the button when the
  game is started through Steam: turn off its controller shortcut in Steam's settings (**Settings >
  Controller**), or start the game outside Steam.
- The controller menu needs the SDL input backend (`input_backend = sdl`, the default). With another
  backend the Controls tab says "Controller remapping needs the SDL input backend (input_backend =
  sdl)." and the button does nothing. Esc and the mouse work as always.
- The menu is opened from the controller only while `guide_button` is on. The game turns it on at start-up
  unless `dead_or_alive_4.toml` sets it; `guide_button = false` there turns the controller's way in off.

**F11** switches the window between fullscreen and windowed. From windowed it goes to borderless
fullscreen; it goes to exclusive fullscreen if the last fullscreen mode you picked under **Display
mode** was **Exclusive** (Windows only). From fullscreen it goes to windowed. The change is saved like a
pick in the Game tab, except during an online session: then the window changes but nothing is saved, and
when the session ends the game goes back to your saved display mode.

**Hotkeys**

These are the default keys; change them under **Controls > Hotkeys**.

| Key | What it does |
|---|---|
| **Esc** | Opens and closes the menu |
| **F11** | Fullscreen / windowed |
| **F12** | Saves a photo |
| **F7** | Shows the frames per second |
| **F9** | Shows or hides the ping and input delay during online matches |
| **F6** | Shows the diagnostics overlay |
| **F3** | Shows the debug overlay |
| **F4** | Shows the settings overlay |
| **Backtick** | Opens the console |
| **F8** | Online: marks a glitch (sound, picture or timing). About 2 seconds later the last 12 seconds are saved frame by frame as `trace_f<frame>.csv` in the session's folder; when the session ends in the game (not after a crash), `trace_end_f<frame>.csv` is saved too. Send the session's folder with your report |

## Saves, settings, photos and logs

- **Saves and the shader cache** go to the folder in `doa4_user_data` in `dead_or_alive_4.toml` (for
  example `doa4_user_data = "C:/Games/DOA4saves"`, with forward slashes), else to
  `Documents\dead_or_alive_4`. Keep it outside OneDrive if you can (OneDrive can lock files the game is
  writing). The Esc menu's Game tab shows the folder in use. The imported swimsuits are in its
  `doax2_suits` folder, the colour costumes in its `colour_costumes` folder.
- **Settings** live in `dead_or_alive_4.toml` next to the exe; the **Esc** menu edits them.
- **Photos** go to `Pictures\DOA4` unless the Photo tab says otherwise (**Open folder** opens it).
- **Logs:** `logs\dead_or_alive_4_NNN.log` next to the exe. Send the newest one with a bug report.
- **Online session logs:** **Open session logs** in the Online tab ([Online play in more detail](#online-play-in-more-detail)).

## Linux

Linux is not officially supported yet, and there is no Linux download. **Use the Windows build under Proton**: players
report that it works offline and online, including online sessions with players on Windows.

Since 0.3.8 the source also builds as a native Linux program (thanks to rynoster): the steps are in
[docs/BUILDING.md, section 12](docs/BUILDING.md#12-native-linux-build). That is for people who build it themselves: online, a self-built game can only
join the same self-built game, never the release, so for playing online with everyone else, Proton is the way.

- **0.3.8 fixes the black screen at start-up under Proton**
  ([issue #12](https://github.com/dwreckgg/doa4-online/issues/12)). The `net.ipv4.ip_unprivileged_port_start`
  workaround is no longer needed.
- **Savannah Safari and Experimental Playground** spend less time in a slow memory call under Proton since 0.3.8. If
  anything misbehaves there, `cheap_physical_protect = false` in `dead_or_alive_4.toml` goes back to 0.3.7's
  behaviour.

## Troubleshooting

| Symptom | Cause and fix |
|---|---|
| The game does not start | Check the newest log in `logs\` (lines tagged `[doa4][SETUP]` say which game folder was used and why). |
| The game does not start after Check for Updates | Rename `dead_or_alive_4.exe.old` back to `dead_or_alive_4.exe` (and the same for a `.dll.old`), or unzip the newest release over the folder. |
| The setup screen keeps coming back | The saved location could not be written to `dead_or_alive_4.toml` (the log says why), or the folder has moved. |
| "This folder holds an unfinished extraction" | An earlier extraction was interrupted (the game was killed or the PC lost power). Delete that folder and extract again. |
| "Needs your own USA copy of DOAX2: this disc's files are not the ones the swimsuits are built from. Nothing was changed." | The disc is not the USA pressing of Dead or Alive Xtreme 2 (another region or another game). Pick your USA disc image or its extracted folder. |
| "Your DOA4 game files are not the Rev 1 files the swimsuits are built from. Nothing was changed." | The *Dead or Alive 4* files the game runs from are not the USA, Europe Rev 1 ones. Point the Game tab at Rev 1 files. |
| "Needs 600 MB free in (your saves folder); (some number) MB free. Nothing was changed." | The saves folder's drive is too full. Free the space (about 600 MB), or move the saves folder (`doa4_user_data`). |
| "Cannot write to (your saves folder). Nothing was changed." | The saves folder is read-only or protected. Choose another saves folder (`doa4_user_data`) or fix its permissions. |
| "The disc could not be read (...). Nothing was changed." | The disc image or the folder is damaged, or was moved or unplugged during the import. Check it and try again. |
| "The import failed (...). Nothing was changed." | Something unexpected stopped the import. Send the newest log from `logs\`. |
| "Import cancelled. Nothing was changed." / "The import is offered again at the next start." | You cancelled, or the game was closed during the import. The game offers the import again at the next start; **Start without swimsuits** skips it. |
| "The swimsuits are ready. They are put in place when the game next starts." | The game still held the files, so the swap waits. Restart the game. |
| "No swimsuit could be built:" or "57 swimsuits imported, 1 skipped:" (the numbers vary) | The lines under it say which suit was skipped and why. Send the log from `logs\` if you want it looked at. |
| "N of them differ from the reference build on this PC: they work, and online they count as a different import." | The swimsuits work, but their files are not byte for byte the ones the reference importer makes. In an online session they count as a different import (see Online with swimsuits above). |
| "These swimsuits were built by an older importer. Import them again to match players who have the new ones." | Your swimsuits come from an older version of the importer. **Import again...** in the Extras tab rebuilds them, so they match players who have the new ones. |
| "Restart the game to use them." | The import changed the suits. Press **Restart now**. |

## Known issues

| Issue | Status |
|---|---|
| A rare crash with `Call to invalid or unregistered function at guest address 0x...` in the log, at one particular move or moment. | A function the recompiler missed. Send the log (`logs\`) and say which move or moment, so it can be added in the next release. |
| The imported DOAX2 swimsuits still need polish: some show clipping, physics that don't look right, or visible seams in the models. | Being worked on in later releases. |
| First start with an extracted *Dead or Alive 4* folder: choosing it on the setup screen starts the game right away, before the optional DOAX2 swimsuit step. | Import the swimsuits any time from the Esc menu, **Extras** tab, **Import DOAX2 swimsuits...**. A fix is planned. |
| Alpha-152 (Esc menu, **Extras** tab, **Alpha-152 playable**): her icon in the Team Battle team list and on the results screen shows "?". | A proper icon is planned. |
| Alpha-152: her model does not show on character select in an online match where the two players' DOAX2 swimsuit imports differ, or in Tag's second-fighter panel. | She is still playable there; only the select-screen model is missing. A fix is planned. |
| Online: on a CPU with fewer cores (for example 4 cores) the game can slow down a lot, because both games run at the speed of the slower PC. | Avoid the CPU-heavy stages, such as Savannah Safari and Experimental Playground, when playing online. Avoid the DOAX2 swimsuits online too: they take more CPU than the original DOA4 costumes. If the graphics card rather than the CPU is the slow part, the host can tick **Batch GPU uploads** (Esc menu, **Game** tab). |
| Keeping the game folder inside OneDrive (for example on a Desktop or in Documents that OneDrive backs up) can make the game crash when it starts or fail to save. | Keep the whole game folder, with its saves, outside OneDrive, for example in `C:\Games\Dead or Alive 4 Online`. |
| With **Vanilla DoA4 content only** on, the Extras tab still says "DOAX2 swimsuits: N loaded", although the swimsuits are left out of the costume select screen. | Only the text is misleading: the swimsuits stay loaded but are not offered, as the box says. |
| If the first start is cut off while it prepares the colour costumes (the game is killed or the PC loses power), a temporary file whose name ends in `.tmp` can stay in the `colour_costumes` folder in your saves folder. | It is never used, and the next start makes any missing colour costume again. You can delete the `.tmp` file. |

## Roadmap

Planned, no dates:

- Rollback netcode for online play.
- Online support for extra costumes (DOA2U costumes, DOAX2 swimsuits, and colour costumes) in DOA ONLINE rooms.
- A free camera / noclip mode.
- A toggle to show hitboxes and hurtboxes.

## Community

The [Discord](https://discord.gg/3VtKVreXww) and the subreddit [r/doa4online](https://www.reddit.com/r/doa4online)
are the places to share feedback and to find other players to play with online. Bugs should still be reported on the Issues page (next section).

## Reporting bugs

Report bugs on the [Issues page](https://github.com/Dwreckgg/doa4-online/issues):

1. Search the open issues first. If yours is already there, add what you saw to it.
2. Otherwise press **New issue** and describe:
   - which release you run (the Esc menu's **About** shows it);
   - what you did, what you expected, and what happened instead;
   - whether it happened offline or online, and whether you have the DOAX2 swimsuits imported.
3. Attach the newest log, `logs\dead_or_alive_4_NNN.log` next to the exe. For a problem online, also
   attach the newest folder from **Open session logs** in the Online tab. Both players' logs help most.
4. Do not attach game files, disc images or anything extracted from them.

## Credits

- [parkerallan](https://github.com/parkerallan): the original
  [doa4-recomp](https://github.com/parkerallan/doa4-recomp) this is a fork of, and the DOA2U
  recompilation whose netplay layer this port's lobby, join codes and connection code are ported from.
- The ReXGlue SDK ([rexglue/rexglue-sdk](https://github.com/rexglue/rexglue-sdk)).
- cambion0685 (Discord): the DOA2U model editor and import tool that let us bring the DOA2U costumes into DOA4.
  The costume import runs the editor's conversion engine, and the code that draws the costumes in game is built on
  their work. Used with their permission.
- Tekken 6 Native Online by Ekspym and mahmoud-mess
  ([Ekspym/tekken6-native-online-source](https://github.com/Ekspym/tekken6-native-online-source),
  [mahmoud-mess/tekken6-recomp](https://github.com/mahmoud-mess/tekken6-recomp)): the SDK fork's audio
  and XMA lockstep is theirs; also the main reference for the rollback-ready design.
- [GekkoNet](https://github.com/HeatXD/GekkoNet) by HeatXD (the input exchange) and
  [miniupnpc](https://github.com/miniupnp/miniupnp) by Thomas Bernard (the router port); licences in
  [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- [MK-3D-rollback](https://github.com/Jstackzz/MK-3D-rollback) by Jstackzz: studied for the lobby,
  rotation and hold-point design.
- Also studied for the rollback research, no code taken:
  [Project Slippi](https://github.com/project-slippi/Ishiiruka),
  [Flycast](https://github.com/flyinghead/flycast),
  [Xenia Canary netplay](https://github.com/AdrianCassar/xenia-canary) (AdrianCassar),
  [RMG-K](https://github.com/Jay-Day/RMG-K), [3SX](https://github.com/crowded-street/3sx) and
  [Giuroll](https://github.com/Hagb/giuroll).
- [Project Slippi](https://github.com/project-slippi/Ishiiruka) and Arte
  ([JulienBernard3383279](https://github.com/JulienBernard3383279)): the one-frame input lag fix in 0.3.7 was found
  by checking Slippi 3.7.0's "input suggestions" (Arte's "subframe rollback" idea) against this game. The fix
  itself is different (Slippi sends mid-frame inputs to the other player; this reads your own pad fresh); no code
  taken.
- [sheikproject](https://github.com/sheikproject): the original Blender script to import models into
  DOA4 was found on the XeNTaX forums; it could load a basic armature and the models. sheikproject
  heavily modified and updated it, and the swimsuit converter's recipe is built on that version. The
  original script's author is not known.
- Thanks to everyone who helped playtest the online play, all users who downloaded the recomp, and everyone who
  has taken the time to report the bugs they found.

The same names, and the licences of the code taken, are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Contributing

Pull requests are welcome. To build the game yourself, see [docs/BUILDING.md](docs/BUILDING.md).

## License

This project is under the [MIT License](LICENSE). Third-party code keeps its own licenses, listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). No game data is included. You need your own copy of the game.

## AI disclosure

AI tools were used to help write and test the code and documentation of this branch, changes were tested before they were published.
