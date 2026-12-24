// Cvars the port defines. The Escape menu saves them to dead_or_alive_4.toml.

#include "doa4_sdk.h"

// Extras tab, first row: vanilla mode (doa4_vanilla.h). Latched once at start-up in a lobby process; a match process ignores
// it. In a lobby it leaves out the colour and swimsuit rows and refuses the import; tweaks and Age follow their own boxes.
// Never carried into a session (it is neither a tweak nor a carried port setting) and never writes another setting.
REXCVAR_DEFINE_BOOL(doa4_vanilla_only, false, "DOA4", "Vanilla DoA4 content only (applies at the next start)");

// Extras tab, second row: hide duplicate imported costumes (doa4_duplicate_costumes.h). Latched once at start-up in a
// lobby process (including DOA ONLINE); a legacy match process ignores it. Never carried into a session.
REXCVAR_DEFINE_BOOL(doa4_hide_duplicate_costumes, false, "DOA4",
                    "Hide duplicate imported costumes (DOA4 > DOAX2 > DOA2U > DOA3; applies at the next start)");

// Extras tab: game tweaks (doa4_tweaks.h). Applied at load (OnPostLoadXexImage).
REXCVAR_DEFINE_BOOL(doa4_tag_all_stages, false, "DOA4",
                    "All stages in Tag battle (Xenia patch by ryu_highabusa)");
REXCVAR_DEFINE_BOOL(doa4_mp_hidden_characters, false, "DOA4",
                    "Hidden characters in multiplayer select (Xenia patch by ryu_highabusa)");
REXCVAR_DEFINE_BOOL(doa4_helena_opera, false, "DOA4", "Helena's opera dress as an extra costume");
REXCVAR_DEFINE_BOOL(doa4_kokoro_kimonos, false, "DOA4", "Kokoro's pink and blue kimonos as extra costumes");
REXCVAR_DEFINE_BOOL(doa4_christie_costume, false, "DOA4", "Christie's cutscene costume as an extra costume");
// Alpha-152 playable: read once at start-up (the game copies her select cell at boot), so the menu's box only saves it and a
// change applies at the next start. Carried into a session like every tweak: both PCs start with the host's.
REXCVAR_DEFINE_BOOL(doa4_alpha152, false, "DOA4",
                    "Alpha-152 playable, with a Random cell beside her (Xenia patch by ryu_highabusa); applies at the next start");

// Game tab: the picture's aspect ratio (doa4_ultrawide.h): "16:9", "21:9" or "32:9". Latched at start-up in a lobby process
// (a change applies at the next start); a match process always runs 16:9. Host-only: not carried to the other player.
REXCVAR_DEFINE_STRING(doa4_aspect_ratio, "16:9", "DOA4",
                      "Aspect ratio: 16:9, 21:9 or 32:9 (ultrawide; HUD and menus stay 16:9, centred); applies at the next start");
// Game tab: every story ending can be skipped, the first viewing included (Xenia patch "Skippable Story Endings on First
// Playthrough"). Read live, lobby processes only. Host-only: not carried to the other player.
REXCVAR_DEFINE_BOOL(doa4_skippable_endings, false, "DOA4", "Story endings can be skipped the first time they play");

// Game tab and F7: frames per second over the game. Host-only: not carried to the other player.
REXCVAR_DEFINE_BOOL(doa4_show_fps, false, "DOA4", "Show frames per second over the game");

// Game tab and F10: live hitboxes (red) and hurtboxes (yellow) during matches. Host-only: not carried to the other player.
REXCVAR_DEFINE_BOOL(doa4_show_hitboxes, false, "DOA4",
                    "Show live hitboxes (red) and hurtboxes (yellow) during matches (local overlay only)");

// Controls tab: Free Camera mode enable toggle, look sensitivity, and remappable controller/keyboard binds. Host-only: never carried.
REXCVAR_DEFINE_BOOL(doa4_freecam_enabled, true, "DOA4",
                    "Enable Free Camera mode keybinds (offline only; disabled during online play)");
REXCVAR_DEFINE_INT32(doa4_freecam_look_sens, 100, "DOA4",
                     "Free Camera look sensitivity percentage (25-300; 100 = default)")
    .range(25, 300);
REXCVAR_DEFINE_STRING(doa4_freecam_pad_binds, "", "DOA4",
                      "Free Camera controller binding overrides (action=button,...; empty = defaults)");
REXCVAR_DEFINE_STRING(doa4_freecam_key_binds, "", "DOA4",
                      "Free Camera keyboard binding overrides (action=key,...; empty = defaults)");

// Issue #4 (CPU heat): the loader and GPU fence waits sleep instead of spinning a core each (doa4_idle_waits.cpp). Read once
// at start-up; not in the menu (a fallback and the A/B switch). Host-only: not carried to the other player (it changes no
// guest state, only the host time between the guest's own checks).
REXCVAR_DEFINE_BOOL(doa4_idle_waits, true, "DOA4", "Let the game's loader and GPU waits sleep instead of spinning (lower CPU use)");
REXCVAR_DEFINE_BOOL(doa4_low_latency_sync, false, "DOA4",
                    "Wait directly on the current frame GPU fence in D3DDevice_Swap (-1 frame input lag at 60 fps; auto-disabled above 60 fps)");
REXCVAR_DEFINE_BOOL(doa4_disable_native_msaa, false, "DOA4",
                    "Disable 2x native MSAA to use single-tile 1x rendering (~50% fewer 3D scene draws/resolves; recommended with resolution scale >= 2)");

// Game tab: skip the boot intro (doa4_intro_skip.h), read once at start-up: the game starts at the title screen. Host-only: not
// carried to the other player (a session skips every movie on both PCs anyway).
REXCVAR_DEFINE_BOOL(doa4_skip_intro, false, "DOA4", "Skip the intro at start-up: start at the title screen");

// Controls tab: the button prompts (doa4_button_prompts.h): auto (detect connected gamepad at start-up), xbox,
// playstation, playstation_white, switch or steam; read once at start-up (the pictures are composed into spr.afs before
// the game runs). Host-only: not carried to the other player (it changes only pictures, outside what the netplay check
// hashes).
REXCVAR_DEFINE_STRING(doa4_button_prompts, "auto", "DOA4",
                      "Button prompts: auto, xbox, playstation, playstation_white, switch or steam (applies at the next start)");

// Game tab and the fullscreen hotkey: the fullscreen mode last picked or left (doa4_display.h StepScreenMode). Host-only:
// not carried to the other player (a window setting of this PC); saved through SetPresentationSetting, quoted (memory only
// near a session).
REXCVAR_DEFINE_STRING(doa4_fullscreen_last, "", "DOA4",
                      "The fullscreen mode the fullscreen hotkey goes to: borderless or exclusive (empty: never picked)");

// Game tab: the Discord status "Playing Dead or Alive 4 Online" (doa4_discord.h). Host-only: not carried to the other player
// (it talks to the Discord app on this PC and touches no guest memory).
REXCVAR_DEFINE_BOOL(doa4_discord_status, true, "DOA4", "Show 'Playing Dead or Alive 4 Online' as my Discord status");

// Online tab: the start-up update notice (doa4_update_notice.h), read once at start-up. Host-only: not carried to the other
// player (a session relaunch never checks and never shows it).
REXCVAR_DEFINE_BOOL(doa4_update_notice, true, "DOA4", "Tell me about new versions at start-up");

// First-run setup (doa4_gamefiles.h): the folder the setup chose. The command
// line's --game_data_root overrides it.
REXCVAR_DEFINE_STRING(doa4_game_files, "", "DOA4",
                      "Folder holding the game files (default.xex), chosen by the first-run setup");

// DOAX2 swimsuit import (doa4_suits_import_flow.h): set when an import starts, cleared when it ends well; while set, the
// next start offers the import again.
REXCVAR_DEFINE_BOOL(doa4_suits_import_pending, false, "DOA4",
                    "A DOAX2 swimsuit import was started and has not finished; the next start offers it again");

// DOA2U costume import (doa4_doa2u_import_flow.h, one-pick plan Task 5): set when an import starts, cleared when it
// ends ready; while set, the next start offers the import again. The source is the last DOA2U folder or disc image
// picked, so the offer can run it again without a new pick.
REXCVAR_DEFINE_BOOL(doa4_doa2u_import_pending, false, "DOA4",
                    "A DOA2U costume import was started and has not finished; the next start offers it again");
REXCVAR_DEFINE_STRING(doa4_doa2u_source, "", "DOA4",
                      "The DOA2U folder or disc image the last DOA2U costume import used");

// DOA3 costume import (doa4_doa3_import_flow.h): set when an import starts, cleared when it ends ready; while set, the
// next start offers the import again. The source is the last DOA3 folder or disc image picked, so the offer can run it
// again without a new pick.
REXCVAR_DEFINE_BOOL(doa4_doa3_import_pending, false, "DOA4",
                    "A DOA3 costume import was started and has not finished; the next start offers it again");
REXCVAR_DEFINE_STRING(doa4_doa3_source, "", "DOA4",
                      "The DOA3 folder or disc image the last DOA3 costume import used");

// Colour costumes (doa4_colour_costumes.h): the folder holding manifest.txt and the colour files. Empty: <user
// data>/colour_costumes, where a lobby start makes the files this PC lacks; a folder named here is read as it is, in
// every process, and nothing is made in it.
REXCVAR_DEFINE_STRING(doa4_colour_costumes_dir, "", "DOA4",
                      "Folder holding the colour costume files (empty: the user data folder's colour_costumes)");

// The save and shader-cache folder (doa4_portable.h ResolveUserData); the
// command line's --user_data_root overrides it. Empty: portable <exe_dir>/user
// (or the legacy OS user-data folder while migrating or when <exe_dir> is read-only).
REXCVAR_DEFINE_STRING(doa4_user_data, "", "DOA4",
                      "Folder for saves and the shader cache (empty: portable <exe_dir>/user)");

// Portable folder migration (doa4_portable.h, doa4_portable_dialog.h). Host-only: never carried.
REXCVAR_DEFINE_BOOL(doa4_portable_prompt_done, false, "DOA4",
                    "Whether the startup prompt to move legacy folders into the portable game folder has been handled");
REXCVAR_DEFINE_BOOL(doa4_portable_merge_pending, false, "DOA4",
                    "One-shot flag set by the Esc menu to open the portable folder merge screen on next start");

// Photo tab: full-quality photos (doa4_photo_service.h).
REXCVAR_DEFINE_STRING(doa4_photo_format, "png_monitor", "DOA4",
                      "Photo files: png_monitor, png_full or jpg_full")
    .allowed({"png_monitor", "png_full", "jpg_full"});
REXCVAR_DEFINE_STRING(doa4_photo_dir, "", "DOA4",
                      "Folder for photos (empty: the Pictures folder's DOA4 folder)");
REXCVAR_DEFINE_BOOL(doa4_photo_auto, false, "DOA4",
                    "Also save a full-quality copy when an in-game snapshot is saved to the Album");

// Online tab (netplay phase 1; np_online.h). Saved through doa4::SaveTomlKey by the Online tab (Task 14). Host-only:
// none of them is carried to the other player (np_handoff's census lists them as not carried).
REXCVAR_DEFINE_UINT32(netplay_port, 7200, "DOA4",
                      "Online play: preferred UDP port (7200-7215 keep the join code short)");
REXCVAR_DEFINE_BOOL(netplay_delay_auto, true, "DOA4",
                    "Online play: input delay from the measured ping");
REXCVAR_DEFINE_INT32(netplay_delay, 2, "DOA4",
                     "Online play: input delay in frames when not automatic (1-8)")
    .range(1, 8);
REXCVAR_DEFINE_STRING(netplay_last_join, "", "DOA4",
                      "Online play: the last code joined");
// Lockstep port B3 (design section 4): the order of the game's job workers in a session this PC hosts. Read once by the host's lobby
// when it builds the hand-off at Start; the session processes take the order from the hand-off's byte, never from this key. Any
// text other than lanes or serial counts as lanes and is logged. No menu entry.
REXCVAR_DEFINE_STRING(netplay_worker_order, "lanes", "DOA4",
                      "Online play (host): job worker order of a session, lanes or serial");
REXCVAR_DEFINE_BOOL(netplay_match_box, true, "DOA4", "Online play: show ping and input delay during matches");
REXCVAR_DEFINE_BOOL(netplay_upnp, true, "DOA4",
                    "Online play: open the port on the router (UPnP, then PCP / NAT-PMP) when hosting");
// Rollback netcode (M3; rollback build only in Online tab). Host-only: resolved into np_handoff v5 rollback_window at Start;
// not carried in guest_settings (np_handoff's census lists both as not carried).
REXCVAR_DEFINE_BOOL(netplay_rollback, true, "DOA4",
                    "Online play (host): use rollback netcode during fights (rollback build only)");
REXCVAR_DEFINE_INT32(netplay_rollback_window, 8, "DOA4",
                     "Online play (host): maximum rollback frames during fights (1-8)")
    .range(1, 8);
// DOA ONLINE room matches (match-wait plan Task 5; rpo_match_hooks.cpp reads them every frame and clamps them again).
// Dev tuning, not for players: no menu entry. Host-only: not carried (np_handoff's census lists them as not carried).
REXCVAR_DEFINE_INT32(rpo_match_wait_ms, 16, "DOA4",
                     "Online rooms: the most a frame waits for the other fighter's input, in ms (0-16, 0 = off)")
    .range(0, 16);
REXCVAR_DEFINE_INT32(rpo_match_repeats, 4, "DOA4",
                     "Online rooms: earlier inputs repeated in each input sent (0-4)")
    .range(0, 4);
REXCVAR_DEFINE_INT32(rpo_match_scope, 0, "DOA4",
                     "Online rooms: where frames wait, 0 = fights only, 1 = fights and select scenes")
    .range(0, 1);
// The game's text and subtitles language (doa4_language.h), saved when the player changes them on the game's own options
// screen and applied at boot (doa4_language_hooks.cpp). -1: never saved, the game's own. Carried into a session (np_handoff
// kPortSettings): both PCs boot with the host's, and nothing in a session saves them.
REXCVAR_DEFINE_INT32(doa4_language, -1, "DOA4",
                     "Game text language: -1 the game's own, 0 Japanese, 1 English, 2 French, 3 German, 4 Italian, "
                     "5 Spanish, 6 Traditional Chinese, 7 Korean");
REXCVAR_DEFINE_INT32(doa4_subtitles, -1, "DOA4",
                     "Game subtitles language (Language > Subtitles in the game's options): -1 the game's own, 0-7 as the "
                     "text language, 8 off/default");
// Extras tab, Physics: the "Age:" box and, below it, the slider for breast movement (doa4_suits_bust.h
// LineSetting, WantedAge). Box off: retail DOA4 (age 18) for every costume. The menu saves both keys together.
// Carried into a session (np_handoff kPortSettings): both PCs run the host's box and age.
REXCVAR_DEFINE_BOOL(doa4_bust_age_on, false, "DOA4",
                    "Extras tab Age: box; false = retail DOA4 breast movement for every costume (the slider is not applied)");
REXCVAR_DEFINE_INT32(doa4_bust_age, 0, "DOA4",
                     "Extras tab Age: slider, 1-99, applied while doa4_bust_age_on is true; 0 = never saved");
// The old full-bust checkbox's setting, retired on this line (ruling B1): nothing reads or writes it. It stays defined
// and carried (np_handoff kPortSettings) so a recording or hand-off that holds its line still applies.
REXCVAR_DEFINE_BOOL(doa4_suits_full_bust, false, "DOA4",
                    "Old setting from 0.3.7, no longer read (kept so old recordings and hand-offs still apply)");
// Offline local player name override (Esc -> Game -> Player name): replaces SDK default "User" when DOA ONLINE is off.
// Host-only, never carried into a P2P netplay session.
REXCVAR_DEFINE_STRING(doa4_player_name, "", "DOA4",
                      "Offline player name for local profile and leaderboards (1-15 chars; empty uses User)");
// Game tab, Audio: mute only the in-game music (BGM) track (doa4_music_mute.h). Host-only, live online and offline.
REXCVAR_DEFINE_BOOL(doa4_mute_music, false, "DOA4",
                    "Mute only the in-game music (BGM) track while keeping SFX and voices audible");
// Extras tab, Imported costumes: toggle DOAX2 swimsuit accessories picker & rendering (local and online).
// Host-only (never carried into a session): turning off keeps DOAX2 swimsuits usable without showing the Level 3
// accessory picker or rendering accessories on local or remote fighters.
REXCVAR_DEFINE_BOOL(doa4_doax2_accessories, true, "DOA4",
                    "Enable DOAX2 swimsuit accessories picker and rendering (local and online)");
