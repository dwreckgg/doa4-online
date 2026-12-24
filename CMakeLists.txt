# dead_or_alive_4 - ReXGlue Recompiled Project
#
# SDK boilerplate lives in generated/rexglue.cmake.

cmake_minimum_required(VERSION 3.25)
project(dead_or_alive_4 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (NOT DEFINED REXGLUE_SKIP_CODEGEN AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/generated/default/sources.cmake" AND NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../xex/DOA4/default.xex")
    set(REXGLUE_SKIP_CODEGEN ON CACHE BOOL "Skip rexglue codegen when generated sources are checked in and default.xex is absent")
endif ()
if (REXSDK_DIR)
    add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
else ()
    find_package(rexglue 0.13.0 REQUIRED CONFIG)
endif ()
rexglue_project(dead_or_alive_4 OUTPUT_DIR generated/default)

# Host sources (OBJECT library so REX_HOOK_RAW / REX_EXPORT symbols are never dropped by an archive).
# src/main.cpp stays on the executable.
set(DEADORALIVE4_HOST_SOURCES
    src/dead_or_alive_4_hooks.cpp
    src/doa4_sdk.cpp
    src/doa4_app_hooks.cpp
    src/doa4_idle_waits.cpp
    src/doa4_cloth_native_hooks.cpp
    src/doa4_worker_native_hooks.cpp
    src/doa4_move_guard_hooks.cpp
src/doa4_texture_guard_hooks.cpp
    src/doa4_start_rules_hooks.cpp
    src/doa4_ta_tag_all.cpp
    src/doa4_ta_tag_all_hooks.cpp
    src/doa4_stage_tiers.cpp
    src/doa4_stage_tiers_copies.cpp
    src/doa4_stage_tiers_hooks.cpp
    src/doa4_alpha_select_hooks.cpp
    src/doa4_alpha_colours_hooks.cpp
    src/doa4_teleport_light_hooks.cpp
    src/doa4_kyoto_reflection_hooks.cpp
    src/doa4_stage11_headlight_hooks.cpp
    src/doa4_debug_hooks.cpp
    src/doa4_diag_overlay.cpp
    src/doa4_hitboxes.cpp
    src/doa4_costume_filter.cpp
    src/doa4_costume_filter_overlay.cpp
    src/doa4_duplicate_costumes.cpp
    src/doa4_hitbox_overlay.cpp
    src/doa4_freecam.cpp
    src/doa4_freecam_state.cpp
    src/doa4_freecam_binds.cpp
    src/doa4_freecam_runtime.cpp
    src/doa4_freecam_overlay.cpp
    src/doa4_config.cpp
    src/doa4_menu.cpp
    src/doa4_online_view.cpp
    src/doa4_online_tab.cpp
    src/doa4_updater.cpp
    src/doa4_updater_zip.cpp
    src/doa4_net_overlay.cpp
    src/doa4_afs_overlay.cpp
    src/doa4_afs_vfs.cpp
    src/doa4_display.cpp
    src/doa4_hotkeys.cpp
    src/doa4_pad_menu.cpp
    src/doa4_pad_box.cpp
    src/doa4_lagtrace.cpp
    src/doa4_lagtrace_live.cpp
    src/doa4_language.cpp
    src/doa4_language_hooks.cpp
    src/doa4_age_sync.cpp
    src/doa4_age_sync_hooks.cpp
    src/doa4_music_mute_hooks.cpp
    src/doa4_title_word.cpp
    src/doa4_button_prompts.cpp
    src/doa4_intro_skip.cpp
    src/doa4_discord.cpp
    src/doa4_discord_proto.cpp
    src/doa4_update_notice.cpp
    src/doa4_suits_manifest.cpp
    src/doa4_acc_manifest.cpp
    src/doa4_acc_runtime.cpp
    src/doa4_acc_select.cpp
    src/doa4_acc_overlay.cpp
    src/doa4_costumes.cpp
    src/doa4_file_rows.cpp
    src/doa4_library.cpp
    src/doa4_library_layout.cpp
    src/doa4_archive_grow.cpp
    src/doa4_file_readers.cpp
    src/doa4_select_drawer.cpp
    src/doa4_select_window.cpp
    src/doa4_quick_picker.cpp
    src/doa4_random_costume_slot.cpp
    src/doa4_threshold_readers.cpp
    src/doa4_ultrawide.cpp
    src/doa4_ultrawide_copies.cpp
    src/doa4_colour_costumes.cpp
    src/doa4_colour_make.cpp
    src/doa4_suit_pack.cpp
    src/doa4_suits.cpp
    src/doa4_suits_hooks.cpp
    src/doa4_suits_labels.cpp
    src/doa4_unlocks.cpp
    src/doa4_tweaks.cpp
    src/doa4_easy_mode.cpp
    src/doa4_easy_mode_hooks.cpp
    src/doa4_jannlee_taunt.cpp
    src/doa4_jannlee_taunt_hooks.cpp
    src/doa4_backup.cpp
    src/doa4_extras.cpp
    src/doa4_cvars.cpp
    src/doa4_graphics.cpp
    src/doa4_lowmem.cpp
    src/doa4_speakers.cpp
    src/doa4_photo.cpp
    src/doa4_photo_service.cpp
    src/doa4_photo_notice.cpp
    src/doa4_photo_watch.cpp
    src/doa4_photo_hook.cpp
    src/doa4_xdvdfs.cpp
    src/doa4_gamefiles.cpp
    src/doa4_portable.cpp
    src/doa4_setup_flow.cpp
    src/doa4_suits_import_flow.cpp
    src/doa4_suits_import_runner.cpp
    src/doa4_suits_import_view.cpp
    src/doa4_setup_dialog.cpp
    src/doa4_portable_dialog.cpp
    src/doa4_sha256.cpp
    # The DOA2U runtime (third-party: the DOA2U import patch, see THIRD_PARTY_NOTICES.md); portable, so in the list
    # every platform builds. Inert until doa2u::InstallPackages loads a package.
    src/doa2u_runtime.cpp
    src/doa2u_surface.cpp
    src/doa2u_frames.cpp
    src/doa2u_arm_roll.cpp
    src/doa2u_chain.cpp
    src/doa2u_grid.cpp
    src/doa2u_guest_chain.cpp
    src/doa2u_guest_accessory.cpp
    src/doa2u_guest_effects.cpp
    src/doa2u_guest_material.cpp
    src/doa2u_shader_recipe.cpp
    # Its game hooks: 14 REX_HOOK_RAW wrappers, 7 of them calling CopyOf_ copies (tests/tools/test_doa2u_copies.py), and
    # 6 more of DOA4 Online's own: the select screen's DOA2U outfit decode and resets (Tasks 7 and 8,
    # doa4_doa2u_select.cpp; the costume lookup's DOA2U half is a helper the suits hook calls), the eye writer's exit (Task 9, its hook in doa4_doa2u_hooks.cpp, its maths in
    # doa4_doa2u_eyes.cpp) and the swap lock around sub_823391D0 (fix 2b flicker, doa4_doa2u_swap_lock.cpp).
    src/doa4_doa2u_hooks.cpp
    # The per-model lock around DOA4's alternate-binding swap, held by the hooks of sub_823391D0 and sub_82338668 (fix 2b flicker).
    src/doa4_doa2u_swap_lock.cpp
    src/doa4_doa2u_copies.cpp
    src/doa4_doa2u_select.cpp
    src/doa4_doa2u_eyes.cpp
    # DOA2U fix 4 (necks): the pure neck correction and draw window (Task 2); its hooks are in src/doa4_doa2u_hooks.cpp.
    src/doa4_doa2u_neck.cpp
    # DOA2U fix 5 (select-box portraits): the pure raise table and camera arithmetic (Task 1); Task 2 wires it in.
    src/doa4_doa2u_portrait.cpp
    # The DOA2U one-pick import's child-process runner (one-pick plan Task 3, doa4_doa2u_import_runner.cpp).
    src/doa4_doa2u_import_runner.cpp
    # Its disc extract and the swap at start (one-pick plan Task 4, doa4_doa2u_import_disc.cpp, doa4_doa2u_import_swap.cpp).
    src/doa4_doa2u_import_disc.cpp
    src/doa4_doa2u_import_swap.cpp
    # Its screen logic and ImGui view (one-pick plan Task 5a, doa4_doa2u_import_flow.cpp, doa4_doa2u_import_view.cpp).
    src/doa4_doa2u_import_flow.cpp
    src/doa4_doa2u_import_view.cpp
    # The DOA3 one-pick import: disc extract, swap at start, screen logic, and ImGui view.
    src/doa4_doa3_import_disc.cpp
    src/doa4_doa3_import_swap.cpp
    src/doa4_doa3_import_flow.cpp
    src/doa4_doa3_import_view.cpp
    # The importer downloaded on demand (importer download plan Tasks 1-4): the step, the unpack (miniz, doa4_miniz
    # below) and the game's pin and deps.
    src/doa4_doa2u_importer_get.cpp
    src/doa4_doa2u_importer_unpack.cpp
    src/doa4_doa2u_importer_game.cpp
    src/net/np_core.cpp
    src/net/np_trace.cpp
    src/net/np_exec.cpp
    src/net/np_gekko.cpp
    src/net/np_session.cpp
    src/net/np_det.cpp
    src/net/np_det_middleware.cpp
    src/net/np_det_workers.cpp
    src/net/np_det_lanes.cpp
    src/net/np_lanes_pure.cpp
    src/net/np_vsm_pure.cpp
    src/net/np_det_trace.cpp
    src/net/np_det_online.cpp
    src/net/np_wire.cpp
    src/net/np_rules.cpp
    src/net/np_handoff.cpp
    src/net/np_start_rules.cpp
    src/net/np_transport.cpp
    src/net/np_upnp.cpp
    src/net/np_gateway.cpp
    src/net/np_portmap_pure.cpp
    src/net/np_files.cpp
    src/net/np_online.cpp
    src/net/np_live.cpp
    src/net/np_restart.cpp
    src/retail/rp_switch.cpp
    src/retail/rp_fold.cpp
    src/retail/rp_log.cpp
    src/retail/rp_answers.cpp
    src/retail/rp_rules.cpp
    src/retail/rp_stats.cpp
    src/retail/rp_verify.cpp
    src/retail/rp_storage.cpp
    src/retail/rp_async.cpp
    src/retail/rp_meet.cpp
    src/retail/rp_session.cpp
    src/retail/rp_net.cpp
    src/retail/rp_live.cpp
    src/retail/rp_board_ui_hooks.cpp
    src/retail/rp_gap.cpp
    src/retail/rp_hash.cpp
    src/retail/rpo_crypto.cpp
    src/retail/rpo_wire.cpp
    src/retail/rpo_economy.cpp
    src/retail/rpo_economy_hooks.cpp
    src/retail/rpo_promos.cpp
    src/retail/rpo_promo_hooks.cpp
    src/retail/rpo_addr.cpp
    src/retail/rpo_identity.cpp
    src/retail/rpo_client.cpp
    src/retail/rpo_live.cpp
    src/retail/rpo_catalog.cpp
    src/retail/rpo_costume_gate.cpp
    src/retail/rpo_delay.cpp
    src/retail/rpo_delay_hooks.cpp
    src/retail/rpo_match.cpp
    src/retail/rpo_match_hooks.cpp
    src/retail/rpo_ready.cpp
    src/retail/rpo_ready_hooks.cpp
    src/retail/rpo_net.cpp
    src/retail/rpo_carrier.cpp
    src/retail/rpo_ping.cpp
    src/retail/rpo_paths.cpp
    src/retail/rpo_unsent.cpp
    src/retail/rpo_stats.cpp
    src/retail/rpo_sessions.cpp
)

# The platform parts behind doa4_photo_win.h and doa4_setup_win.h: Windows' own, or SDL3's elsewhere.
if(WIN32)
    list(APPEND DEADORALIVE4_HOST_SOURCES src/doa4_photo_win.cpp src/doa4_setup_win.cpp)
else()
    list(APPEND DEADORALIVE4_HOST_SOURCES src/doa4_photo_posix.cpp src/doa4_setup_posix.cpp src/doa4_sdl_dialog.cpp)
endif()

add_library(dead_or_alive_4_common OBJECT ${DEADORALIVE4_HOST_SOURCES})
rexglue_setup_host_library(dead_or_alive_4_common)

if(WIN32)
    # The window, taskbar, Explorer and Task Manager icon (src/dead_or_alive_4.rc).
    enable_language(RC)
    add_executable(dead_or_alive_4 WIN32 src/main.cpp src/dead_or_alive_4.rc)
else()
    add_executable(dead_or_alive_4 src/main.cpp)
endif()

rexglue_setup_target(dead_or_alive_4)
target_link_libraries(dead_or_alive_4 PRIVATE dead_or_alive_4_common)

# Release identity (the release workflow sets these; local builds are "dev"). The version is set by hand, three
# numbers; the workflow builds the tag alpha-v<DOA4_NETPLAY_VERSION> and refuses a version whose release exists.
set(DOA4_RELEASE_TAG "dev" CACHE STRING "Release tag: alpha-v<major>.<minor>.<patch> in CI")
set(DOA4_RELEASE_REPO "dwreckgg/doa4-online" CACHE STRING "GitHub repository of the releases")
set(DOA4_RELEASE_CHANNEL "alpha" CACHE STRING "Release channel (the tag prefix)")
set(DOA4_RELEASE_PORT_COMMIT "" CACHE STRING "Port git commit SHA for official CI release cross-play build ID")
set(DOA4_RELEASE_SDK_COMMIT "" CACHE STRING "SDK git commit SHA for official CI release cross-play build ID")
set(DOA4_NETPLAY_VERSION "0.4.31" CACHE STRING "major.minor.patch of the next release, set by hand")
foreach(_doa4_t dead_or_alive_4 dead_or_alive_4_common)
    target_compile_definitions(${_doa4_t} PRIVATE DOA4_RELEASE_TAG="${DOA4_RELEASE_TAG}"
        DOA4_RELEASE_REPO="${DOA4_RELEASE_REPO}" DOA4_RELEASE_CHANNEL="${DOA4_RELEASE_CHANNEL}"
        DOA4_RELEASE_PORT_COMMIT="${DOA4_RELEASE_PORT_COMMIT}"
        DOA4_RELEASE_SDK_COMMIT="${DOA4_RELEASE_SDK_COMMIT}")
endforeach()

# ---- rpo test build (begin) ----
# Real online Task 22 (plan D22, rulings R282 and R283): the two-PC test build compiles with DOA4_RPO_TEST_BUILD (an
# unset DOA4_RP is then `online`, and rpo_config.h has the droplet's address and key). It is ON only through the
# win-amd64-rpo-test preset (CMakePresets.json), whose build folder is its own: a cache option is kept in its folder,
# so ON in the shared win-amd64-release folder would reach every later build there. Refused here: ON in a folder not
# named win-amd64-rpo-test, and ON with a release tag (the release workflow sets DOA4_RELEASE_TAG). The test build
# logs src/retail/rpo_config.h's kTestBuildMarker at start, and tools/release_stage.py refuses an exe holding it.
option(DOA4_RPO_TEST_BUILD "Real online: the two-PC test build (preset win-amd64-rpo-test only)" OFF)
if(DOA4_RPO_TEST_BUILD)
    get_filename_component(DOA4_RPO_TEST_FOLDER "${CMAKE_BINARY_DIR}" NAME)
    if(NOT DOA4_RPO_TEST_FOLDER STREQUAL "win-amd64-rpo-test")
        message(FATAL_ERROR "DOA4_RPO_TEST_BUILD=ON only in a build folder named win-amd64-rpo-test (cmake --preset "
            "win-amd64-rpo-test), never in ${CMAKE_BINARY_DIR}; to clear it here: -DDOA4_RPO_TEST_BUILD=OFF")
    endif()
    if(NOT DOA4_RELEASE_TAG STREQUAL "dev")
        message(FATAL_ERROR "DOA4_RPO_TEST_BUILD=ON with DOA4_RELEASE_TAG=${DOA4_RELEASE_TAG}: a release never "
            "carries the two-PC test build")
    endif()
    message(STATUS "DOA4_RPO_TEST_BUILD: the two-PC test build")
    target_compile_definitions(dead_or_alive_4 PRIVATE DOA4_RPO_TEST_BUILD)
    target_compile_definitions(dead_or_alive_4_common PRIVATE DOA4_RPO_TEST_BUILD)
endif()
# ---- rpo test build (end) ----

# ---- rpo release build (begin) ----
# Release plan Task 1: the public release build compiles with DOA4_RPO_RELEASE (an unset DOA4_RP is then `online`,
# rpo_config.h has the droplet's DNS name and key, and kBuildId is DOA4_RPO_BUILD_ID = DOA4_NETPLAY_VERSION). Every
# dev, suite and host-test build stays without it, so none contacts the server unless it asks to. Locally it is ON only
# through the win-amd64-rpo-release preset (CMakePresets.json), whose build folder is its own, as the test build's;
# the release workflow passes a release tag, which allows it in any folder (CI: win-amd64-release). Refused here: ON
# together with DOA4_RPO_TEST_BUILD (checked first), and ON in a folder not named win-amd64-rpo-release while
# DOA4_RELEASE_TAG is dev.
# The release build logs src/retail/rpo_config.h's kReleaseMarker at start.
option(DOA4_RPO_RELEASE "Real online: the release build with the built-in server (preset win-amd64-rpo-release)" OFF)
if(DOA4_RPO_RELEASE)
    if(DOA4_RPO_TEST_BUILD)
        message(FATAL_ERROR "DOA4_RPO_RELEASE=ON with DOA4_RPO_TEST_BUILD=ON: two different builds, never both; to "
            "clear one here: -DDOA4_RPO_TEST_BUILD=OFF or -DDOA4_RPO_RELEASE=OFF")
    endif()
    get_filename_component(DOA4_RPO_RELEASE_FOLDER "${CMAKE_BINARY_DIR}" NAME)
    if(NOT DOA4_RPO_RELEASE_FOLDER STREQUAL "win-amd64-rpo-release" AND DOA4_RELEASE_TAG STREQUAL "dev")
        message(FATAL_ERROR "DOA4_RPO_RELEASE=ON in a local build only in a build folder named win-amd64-rpo-release "
            "(cmake --preset win-amd64-rpo-release), never in ${CMAKE_BINARY_DIR}; to clear it here: "
            "-DDOA4_RPO_RELEASE=OFF")
    endif()
    message(STATUS "DOA4_RPO_RELEASE: the release build (built-in server, build id ${DOA4_NETPLAY_VERSION})")
    target_compile_definitions(dead_or_alive_4 PRIVATE DOA4_RPO_RELEASE DOA4_RPO_BUILD_ID="${DOA4_NETPLAY_VERSION}")
    target_compile_definitions(dead_or_alive_4_common PRIVATE DOA4_RPO_RELEASE DOA4_RPO_BUILD_ID="${DOA4_NETPLAY_VERSION}")
endif()
# ---- rpo release build (end) ----

# ---- doa2u fix 4 test-build options (begin) ----
# DOA2U fix 4: test-build options (never in a release): DOA4_DOA2U_TEST_NP and DOA4_DOA2U_EYE_COUNTERS, each default OFF,
# game target only, refused with a release tag and with DOA4_RPO_RELEASE (a local release build has the tag "dev").
# DOA4_DOA2U_TEST_NP (plan P8, Task 6b): a record or replay process with no session (DOA4_NP=record|replay) takes the
# lobby costume route (the costume library and the DOA2U packages), and its recording's meta carries the DOA2U library's
# key (doa2u=). Default OFF; game target only. A cache option stays in its build folder and nothing marks the exe, so
# every configure of a fix-4 build passes -DDOA4_DOA2U_TEST_NP=ON or =OFF explicitly; refused with a release tag.
option(DOA4_DOA2U_TEST_NP "DOA2U fix 4: record and replay take the lobby costume route (test builds only)" OFF)
if(DOA4_DOA2U_TEST_NP)
    if(DOA4_RPO_RELEASE)
        message(FATAL_ERROR "DOA4_DOA2U_TEST_NP=ON with DOA4_RPO_RELEASE=ON: a release build never carries "
            "the DOA2U record/replay test build")
    endif()
    if(NOT DOA4_RELEASE_TAG STREQUAL "dev")
        message(FATAL_ERROR "DOA4_DOA2U_TEST_NP=ON with DOA4_RELEASE_TAG=${DOA4_RELEASE_TAG}: a release never "
            "carries the DOA2U record/replay test build")
    endif()
    message(STATUS "DOA4_DOA2U_TEST_NP: test build (record/replay install DOA2U costumes)")
    target_compile_definitions(dead_or_alive_4 PRIVATE DOA4_DOA2U_TEST_NP)
    target_compile_definitions(dead_or_alive_4_common PRIVATE DOA4_DOA2U_TEST_NP)
endif()
# DOA4_DOA2U_EYE_COUNTERS (plan P7, Task 5; test builds only): the eye hook's counters ("DOA2U eye counters" lines) and
# the owner log ("DOA2U eye owners" lines) in src/doa2u_runtime.cpp. Default OFF; game target only. A cache option stays
# in its build folder and nothing marks the exe, so every configure of a fix-4 build passes -DDOA4_DOA2U_EYE_COUNTERS=ON
# or =OFF explicitly; refused with a release tag.
option(DOA4_DOA2U_EYE_COUNTERS "DOA2U fix 4: eye hook counters and the owner log (test builds only)" OFF)
if(DOA4_DOA2U_EYE_COUNTERS)
    if(DOA4_RPO_RELEASE)
        message(FATAL_ERROR "DOA4_DOA2U_EYE_COUNTERS=ON with DOA4_RPO_RELEASE=ON: a release build never carries "
            "the DOA2U eye counters")
    endif()
    if(NOT DOA4_RELEASE_TAG STREQUAL "dev")
        message(FATAL_ERROR "DOA4_DOA2U_EYE_COUNTERS=ON with DOA4_RELEASE_TAG=${DOA4_RELEASE_TAG}: a release never "
            "carries the DOA2U eye counters")
    endif()
    message(STATUS "DOA4_DOA2U_EYE_COUNTERS: test build (eye counters and owner log)")
    target_compile_definitions(dead_or_alive_4 PRIVATE DOA4_DOA2U_EYE_COUNTERS)
    target_compile_definitions(dead_or_alive_4_common PRIVATE DOA4_DOA2U_EYE_COUNTERS)
endif()
# DOA4_DOA2U_PORTRAIT_TEST (DOA2U fix 5, Task 2; test builds only): the select-box portrait raise's env override
# (DOA4_DOA2U_PORTRAIT_TEST, rows "c=r" / "c.k=r" that replace the compiled table) and the instrument lines ("DOA2U box
# eyes") in src/doa2u_runtime.cpp. Default OFF; game target only. Like DOA4_DOA2U_EYE_COUNTERS: every configure of a
# fix-5 build passes -DDOA4_DOA2U_PORTRAIT_TEST=ON or =OFF explicitly; refused with a release tag.
option(DOA4_DOA2U_PORTRAIT_TEST "DOA2U fix 5: portrait override and box eye lines (test builds only)" OFF)
if(DOA4_DOA2U_PORTRAIT_TEST)
    if(DOA4_RPO_RELEASE)
        message(FATAL_ERROR "DOA4_DOA2U_PORTRAIT_TEST=ON with DOA4_RPO_RELEASE=ON: a release build never carries "
            "the DOA2U portrait test build")
    endif()
    if(NOT DOA4_RELEASE_TAG STREQUAL "dev")
        message(FATAL_ERROR "DOA4_DOA2U_PORTRAIT_TEST=ON with DOA4_RELEASE_TAG=${DOA4_RELEASE_TAG}: a release never "
            "carries the DOA2U portrait test build")
    endif()
    message(STATUS "DOA4_DOA2U_PORTRAIT_TEST: test build (portrait override and box eye lines)")
    target_compile_definitions(dead_or_alive_4 PRIVATE DOA4_DOA2U_PORTRAIT_TEST)
    target_compile_definitions(dead_or_alive_4_common PRIVATE DOA4_DOA2U_PORTRAIT_TEST)
endif()
# ---- doa2u fix 4 test-build options (end) ----

# The DOA2U importer's pin (importer download plan, P1): when doa2u_importer_pin.txt exists, its seven key=value lines
# become DOA4_DOA2U_PIN_* definitions (doa4_doa2u_importer_game.cpp's BuiltInPin); without the file the exe has no pin
# and never downloads. Only the keys' presence is checked here (file(STRINGS) drops CR bytes); the full grammar is
# doa2u_asset.py --check-pin's, which the release workflow runs before building. A pin change reconfigures.
set(DOA4_DOA2U_PIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/doa2u_importer_pin.txt")
if(EXISTS "${DOA4_DOA2U_PIN_FILE}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${DOA4_DOA2U_PIN_FILE}")
    set(DOA4_DOA2U_PIN_KEYS name sha256 content_id zip_bytes unpacked_bytes files library_version)
    foreach(key IN LISTS DOA4_DOA2U_PIN_KEYS)
        unset(DOA4_DOA2U_PIN_VALUE_${key})
    endforeach()
    file(STRINGS "${DOA4_DOA2U_PIN_FILE}" DOA4_DOA2U_PIN_LINES)
    foreach(line IN LISTS DOA4_DOA2U_PIN_LINES)
        string(REGEX REPLACE "\r$" "" line "${line}")  # a no-op: file(STRINGS) already drops CR bytes (kept anyway)
        if(line MATCHES "^([a-z0-9_]+)=(.*)$")
            set(DOA4_DOA2U_PIN_VALUE_${CMAKE_MATCH_1} "${CMAKE_MATCH_2}")
        endif()
    endforeach()
    foreach(key IN LISTS DOA4_DOA2U_PIN_KEYS)
        if(NOT DEFINED DOA4_DOA2U_PIN_VALUE_${key})
            message(FATAL_ERROR "doa2u_importer_pin.txt: ${key} missing")
        endif()
    endforeach()
    foreach(_doa4_t dead_or_alive_4 dead_or_alive_4_common)
        target_compile_definitions(${_doa4_t} PRIVATE
            DOA4_DOA2U_PIN_NAME="${DOA4_DOA2U_PIN_VALUE_name}"
            DOA4_DOA2U_PIN_SHA256="${DOA4_DOA2U_PIN_VALUE_sha256}"
            DOA4_DOA2U_PIN_CONTENT_ID="${DOA4_DOA2U_PIN_VALUE_content_id}"
            DOA4_DOA2U_PIN_ZIP_BYTES=${DOA4_DOA2U_PIN_VALUE_zip_bytes}ULL
            DOA4_DOA2U_PIN_UNPACKED_BYTES=${DOA4_DOA2U_PIN_VALUE_unpacked_bytes}ULL
            DOA4_DOA2U_PIN_FILES=${DOA4_DOA2U_PIN_VALUE_files}u
            DOA4_DOA2U_PIN_LIBRARY_VERSION=${DOA4_DOA2U_PIN_VALUE_library_version})
    endforeach()
    message(STATUS "DOA2U importer pin: ${DOA4_DOA2U_PIN_VALUE_name}")
else()
    # A pin added later is read only at the next configure (the file is a configure dependency only once it exists).
    message(STATUS "DOA2U importer pin: none (this exe never downloads)")
endif()

# Netplay: GekkoNet (BSD-2) for the lockstep input exchange, without its ASIO adapter (the port's transport
# carries its packets), and miniupnpc (BSD-3) to open the host's port on the router. Both from the DOA2U
# netplay tree (third_party/README.md).
enable_language(C)
file(GLOB DOA4_GEKKO_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/GekkoNet/src/*.cpp)
add_library(gekkonet STATIC ${DOA4_GEKKO_SOURCES})
target_include_directories(gekkonet
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/GekkoNet/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/GekkoNet/include/private
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/GekkoNet/thirdparty)
target_compile_definitions(gekkonet PUBLIC GEKKONET_STATIC GEKKONET_NO_ASIO)
set_target_properties(gekkonet PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
set(DOA4_UPNP ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniupnpc)
add_library(miniupnpc STATIC
    ${DOA4_UPNP}/src/igd_desc_parse.c ${DOA4_UPNP}/src/miniupnpc.c ${DOA4_UPNP}/src/minixml.c
    ${DOA4_UPNP}/src/minisoap.c ${DOA4_UPNP}/src/minissdpc.c ${DOA4_UPNP}/src/miniwget.c
    ${DOA4_UPNP}/src/upnpcommands.c ${DOA4_UPNP}/src/upnpdev.c ${DOA4_UPNP}/src/upnpreplyparse.c
    ${DOA4_UPNP}/src/upnperrors.c ${DOA4_UPNP}/src/connecthostport.c ${DOA4_UPNP}/src/portlistingparse.c
    ${DOA4_UPNP}/src/receivedata.c ${DOA4_UPNP}/src/addr_is_reserved.c)
target_include_directories(miniupnpc PUBLIC ${DOA4_UPNP}/include PRIVATE ${DOA4_UPNP} ${DOA4_UPNP}/src)
target_compile_definitions(miniupnpc PUBLIC MINIUPNP_STATICLIB PRIVATE _WIN32_WINNT=0x0601 _CRT_SECURE_NO_WARNINGS)
target_link_libraries(dead_or_alive_4 PRIVATE gekkonet miniupnpc)
target_link_libraries(dead_or_alive_4_common PRIVATE gekkonet miniupnpc)
# miniz 3.0.2 (MIT, third_party/miniz) for the DOA2U importer's unpack (importer download plan, P4): a reader only, its
# file functions compiled out (MINIZ_NO_STDIO), so doa4_doa2u_importer_unpack.cpp reads and writes through its own
# wide-path streams.
add_library(doa4_miniz STATIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz/miniz.c)
target_include_directories(doa4_miniz PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz)
target_compile_definitions(doa4_miniz PUBLIC MINIZ_NO_STDIO MINIZ_NO_ARCHIVE_WRITING_APIS MINIZ_NO_TIME)
target_link_libraries(dead_or_alive_4 PRIVATE doa4_miniz)
target_link_libraries(dead_or_alive_4_common PRIVATE doa4_miniz)
if(WIN32)
    target_link_libraries(miniupnpc PUBLIC ws2_32 iphlpapi)
    target_link_libraries(dead_or_alive_4 PRIVATE ws2_32 iphlpapi winhttp bcrypt)
    target_link_libraries(dead_or_alive_4_common PRIVATE ws2_32 iphlpapi winhttp bcrypt)
endif()
# Real online: Monocypher 4.0.2 (CC0 or BSD-2, from monocypher.org; third_party/monocypher/VERSION.txt) for the request
# side's handshake and frame macs (src/retail/rpo_crypto.cpp): RFC 8032 Ed25519 and HMAC-SHA-512 from its optional
# monocypher-ed25519.c, X25519 from monocypher.c.
set(DOA4_MONO ${CMAKE_CURRENT_SOURCE_DIR}/third_party/monocypher)
add_library(monocypher STATIC ${DOA4_MONO}/monocypher.c ${DOA4_MONO}/monocypher-ed25519.c)
target_include_directories(monocypher PUBLIC ${DOA4_MONO})
target_link_libraries(dead_or_alive_4 PRIVATE monocypher)
target_link_libraries(dead_or_alive_4_common PRIVATE monocypher)

# v0.12.0 SDK: ImGui is exported by rexbase (IMGUI_API=REX_API) and its headers sit in the SDK include / imgui target.
if(TARGET imgui)
    target_include_directories(dead_or_alive_4 PRIVATE $<TARGET_PROPERTY:imgui,INTERFACE_INCLUDE_DIRECTORIES>)
    target_include_directories(dead_or_alive_4_common PRIVATE $<TARGET_PROPERTY:imgui,INTERFACE_INCLUDE_DIRECTORIES>)
endif()
if(NOT WIN32 AND TARGET SDL3::SDL3)
    target_link_libraries(dead_or_alive_4 PRIVATE SDL3::SDL3)
    target_link_libraries(dead_or_alive_4_common PRIVATE SDL3::SDL3)
endif()
if(REXSDK_DIR)
    target_include_directories(dead_or_alive_4 PRIVATE ${CMAKE_BINARY_DIR}/rexglue-sdk/include ${REXSDK_DIR}/thirdparty/imgui ${REXSDK_DIR}/thirdparty/tomlplusplus/include ${REXSDK_DIR}/thirdparty/xxHash)
    target_include_directories(dead_or_alive_4_common PRIVATE ${CMAKE_BINARY_DIR}/rexglue-sdk/include ${REXSDK_DIR}/thirdparty/imgui ${REXSDK_DIR}/thirdparty/tomlplusplus/include ${REXSDK_DIR}/thirdparty/xxHash)
else()
    set(DOA4_SDK_THIRDPARTY "" CACHE PATH "Path to rexglue-sdk thirdparty headers (tomlplusplus, xxHash)")
    if(DOA4_SDK_THIRDPARTY)
        target_include_directories(dead_or_alive_4 PRIVATE ${DOA4_SDK_THIRDPARTY}/tomlplusplus/include ${DOA4_SDK_THIRDPARTY}/xxHash)
        target_include_directories(dead_or_alive_4_common PRIVATE ${DOA4_SDK_THIRDPARTY}/tomlplusplus/include ${DOA4_SDK_THIRDPARTY}/xxHash)
    endif()
endif()
# Netplay (spec section 4, FMA row): no floating-point contraction anywhere in the recompiled or host targets, and
# disable math-errno so recompiled scalar fsqrt/fsqrts emit inline hardware sqrtsd.
if(NOT TARGET dead_or_alive_4_recompiled)
    message(FATAL_ERROR "dead_or_alive_4_recompiled missing (run codegen before configure)")
endif()
target_compile_options(dead_or_alive_4_recompiled PRIVATE -ffp-contract=off -fno-math-errno)
target_precompile_headers(
    dead_or_alive_4_recompiled PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/rx12_dot_product.h"
)
target_compile_options(dead_or_alive_4_common PRIVATE -ffp-contract=off -fno-math-errno)
target_compile_options(dead_or_alive_4 PRIVATE -ffp-contract=off -fno-math-errno)
# Suit converter (Plan 2, "Same bytes on every PC"): the converter's sources must give the same bytes on every PC,
# so they are built with FMA switched off (these options come after -march=x86-64-v2 from CMAKE_CXX_FLAGS), no
# contraction, no fast-math and no errno. Each includes src/doa4_suitconv_fp.h first, which refuses to compile
# when FMA or fast-math is on. Later converter sources are appended to this list.
set(DOA4_SUITCONV_SOURCES
    src/doa4_suitconv_num.cpp
    src/doa4_suitconv_sort.cpp
    src/doa4_suitconv_recipe.cpp
    src/doa4_suitconv_inputs.cpp
    src/doa4_suitconv_tpr.cpp
    src/doa4_suitconv_core.cpp
    src/doa4_suitconv_trace.cpp
    src/doa4_suitconv.cpp
    src/doa4_suitconv_catx.cpp
    src/doa4_suitconv_bust.cpp
    src/doa4_suitconv_waist.cpp
    src/doa4_suitconv_hands.cpp
    src/doa4_suitconv_cloth.cpp
    src/doa4_suitconv_gencloth.cpp
    src/doa4_suitconv_wrist.cpp
    src/doa4_suitconv_neck.cpp
    src/doa4_suitconv_chains.cpp
    src/doa4_suitconv_hair.cpp
    src/doa4_suitconv_job.cpp
    src/doa4_suitconv_slimread.cpp
    src/doa4_suitconv_slimgrid.cpp
    src/doa4_suitconv_slimscan.cpp
    src/doa4_suitconv_slimwrite.cpp
    src/doa4_suitconv_skirt.cpp
    src/doa4_suitconv_bustcover.cpp
    src/doa4_suitconv_sarong.cpp
    src/doa4_suitconv_sheet.cpp
    src/doa4_suitconv_leisheet.cpp
    src/doa4_suitconv_ayanesheet.cpp
    src/doa4_acc_recipe.cpp
    src/doa4_accconv.cpp
    src/doa4_accconv_job.cpp
    src/doa4_acc_splice.cpp
)
target_sources(dead_or_alive_4_common PRIVATE ${DOA4_SUITCONV_SOURCES})
# Extras copies (the start-up builder that calls the slim core): not a converter file, so not in the list above; the
# core runs under its own floating-point environment inside SlimCopies.
target_sources(dead_or_alive_4_common PRIVATE src/doa4_extras_copies.cpp)
# -mno-fma exists only for x86 targets (clang refuses it for aarch64); arm64 has no implicit FMA once
# contraction is off.
set(DOA4_SUITCONV_COMPILE_OPTIONS -ffp-contract=off -fno-fast-math -fno-math-errno)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64|x64)$")
    list(PREPEND DOA4_SUITCONV_COMPILE_OPTIONS -mno-fma)
endif()
set_source_files_properties(${DOA4_SUITCONV_SOURCES} PROPERTIES
    COMPILE_OPTIONS "${DOA4_SUITCONV_COMPILE_OPTIONS}")
# Native cloth collision and worker morph blending: bit-equal to the recompiled functions, so they get the converter's floating-point options too.
set_source_files_properties(src/doa4_cloth_native_hooks.cpp src/doa4_worker_native_hooks.cpp PROPERTIES
    COMPILE_OPTIONS "${DOA4_SUITCONV_COMPILE_OPTIONS}")
# Colour generator: a made file is used only when its SHA-1 equals the one compiled into the slot table, so these
# sources get the converter's floating-point options too (each includes src/doa4_suitconv_fp.h first).
set(DOA4_COLOURGEN_SOURCES
    src/doa4_colourgen_alpha.cpp
    src/doa4_colourgen_spartan.cpp
    src/doa4_colourgen_dxt.cpp
    src/doa4_colourgen_light.cpp
)
target_sources(dead_or_alive_4_common PRIVATE ${DOA4_COLOURGEN_SOURCES})
set_source_files_properties(${DOA4_COLOURGEN_SOURCES} PROPERTIES
    COMPILE_OPTIONS "${DOA4_SUITCONV_COMPILE_OPTIONS}")

# Rollback exe (rollback savestate core, Stage 3; plan rulings R-1, R-2, B2): a second target, dead_or_alive_4_rb,
# built from a patched COPY of generated/default in which every guest store tests the store map first
# (tools/rollback_patch.py). Off by default: CI and release builds never configure it, and with it off the graph is
# the plain one. tools/np_build.bat turns it on when DOA4_ROLLBACK_TARGET=1. Everything below mirrors the plain
# three-target layout (recompiled + common + executable) with rollback_gen in place of generated/default: a source or
# option added to the plain targets above is added here too.
# ---- rollback target guard (begin) ----
option(DOA4_ROLLBACK_TARGET "Also build dead_or_alive_4_rb, the rollback exe (patched copy of generated/default)" OFF)
# Option A: DOA4_ROLLBACK_TARGET=ON is allowed alongside DOA4_RPO_RELEASE=ON and DOA4_RELEASE_TAG so release builds
# bundle sibling dead_or_alive_4_rb(.exe) beside dead_or_alive_4(.exe) for zero-overhead auto-handoff.
# ---- rollback target guard (end) ----
if(DOA4_ROLLBACK_TARGET)
    # Python runs the patch tool at build time only; 3.8 for os.path.realpath resolving junctions (T10a review m7).
    find_package(Python3 3.8 COMPONENTS Interpreter REQUIRED)
    set(DOA4_RB_PLAIN_GEN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/generated/default)
    set(DOA4_RB_GEN_ROOT ${CMAKE_BINARY_DIR}/rollback_gen)
    set(DOA4_RB_GEN_DIR ${DOA4_RB_GEN_ROOT}/generated/default)
    set(DOA4_RB_PATCH_TOOL ${CMAKE_CURRENT_SOURCE_DIR}/tools/rollback_patch.py)
    # The copy's sources, mapped at configure time from the plain list (generated/default/sources.cmake); the copy's
    # own sources.cmake does not exist at configure time and is never included.
    set(DOA4_RB_GEN_SOURCES "")
    set(DOA4_RB_GEN_FUNCS_INPUTS "")
    set(DOA4_RB_GEN_FUNCS_OUTPUTS "")
    foreach(_rb_src IN LISTS GENERATED_SOURCES)
        cmake_path(GET _rb_src PARENT_PATH _rb_dir)
        cmake_path(GET _rb_src FILENAME _rb_name)
        if(NOT _rb_dir STREQUAL DOA4_RB_PLAIN_GEN_DIR)
            message(FATAL_ERROR "rollback target: generated source ${_rb_src} is not in ${DOA4_RB_PLAIN_GEN_DIR}")
        endif()
        list(APPEND DOA4_RB_GEN_SOURCES ${DOA4_RB_GEN_DIR}/${_rb_name})
        if(_rb_name MATCHES "^dead_or_alive_4_recomp\\.([0-9]+)\\.cpp$")
            set(_rb_fn "dead_or_alive_4_funcs.${CMAKE_MATCH_1}.h")
            list(APPEND DOA4_RB_GEN_FUNCS_INPUTS ${DOA4_RB_PLAIN_GEN_DIR}/${_rb_fn})
            list(APPEND DOA4_RB_GEN_FUNCS_OUTPUTS ${DOA4_RB_GEN_DIR}/${_rb_fn})
        endif()
    endforeach()
    # The tool's 342 inputs and 342 outputs: 170 generated sources, 168 per-part funcs headers, the pch/init/funcs
    # headers, and sources.cmake.
    set(DOA4_RB_GEN_INPUTS ${GENERATED_SOURCES} ${DOA4_RB_GEN_FUNCS_INPUTS}
        ${DOA4_RB_PLAIN_GEN_DIR}/dead_or_alive_4_pch.h
        ${DOA4_RB_PLAIN_GEN_DIR}/dead_or_alive_4_init.h
        ${DOA4_RB_PLAIN_GEN_DIR}/dead_or_alive_4_funcs.h
        ${DOA4_RB_PLAIN_GEN_DIR}/sources.cmake)
    set(DOA4_RB_GEN_OUTPUTS ${DOA4_RB_GEN_SOURCES} ${DOA4_RB_GEN_FUNCS_OUTPUTS}
        ${DOA4_RB_GEN_DIR}/dead_or_alive_4_pch.h
        ${DOA4_RB_GEN_DIR}/dead_or_alive_4_init.h
        ${DOA4_RB_GEN_DIR}/dead_or_alive_4_funcs.h
        ${DOA4_RB_GEN_DIR}/sources.cmake)
    list(LENGTH DOA4_RB_GEN_INPUTS _rb_count)
    if(NOT _rb_count EQUAL 342)
        message(FATAL_ERROR "rollback target: ${_rb_count} generated files, the patch tool expects 342")
    endif()
    # The stamp is the only OUTPUT: the tool rewrites only the copies whose bytes change, and the copies are
    # BYPRODUCTS, so with Ninja's restat an unchanged copy recompiles nothing. ROLLBACK_PATCH_EXPECT (the tool's
    # test-only count override) never reaches a build (T10a review m6).
    add_custom_command(
        OUTPUT ${DOA4_RB_GEN_DIR}/rollback_patch.stamp
        BYPRODUCTS ${DOA4_RB_GEN_OUTPUTS}
        COMMAND ${CMAKE_COMMAND} -E env --unset=ROLLBACK_PATCH_EXPECT
                ${Python3_EXECUTABLE} -I ${DOA4_RB_PATCH_TOOL} ${DOA4_RB_PLAIN_GEN_DIR} ${DOA4_RB_GEN_DIR}
        DEPENDS ${DOA4_RB_GEN_INPUTS} ${DOA4_RB_PATCH_TOOL}
        COMMENT "rollback: patching a copy of generated/default into ${DOA4_RB_GEN_DIR}"
        VERBATIM)
    add_custom_target(dead_or_alive_4_rb_patch DEPENDS ${DOA4_RB_GEN_DIR}/rollback_patch.stamp)
    add_dependencies(dead_or_alive_4_rb_patch dead_or_alive_4_codegen)

    # Copied recompiled guest code living under src/ (doa4_doa2u_copies.cpp: 128 raw lines / 38 stvx;
    # retail/rp_gap.cpp: 8 raw lines / 2 stvx; doa4_stage_tiers_copies.cpp: 364 raw lines / 168 stvx;
    # doa4_ultrawide_copies.cpp: 139 raw lines / 52 stvx): patch copies into rollback_gen/src/ at build time so the
    # src/ originals stay byte-identical while dead_or_alive_4_rb store-checks every vector store.
    set(DOA4_RB_PATCHED_SRC_PLAIN
        src/doa4_doa2u_copies.cpp
        src/retail/rp_gap.cpp
        src/doa4_stage_tiers_copies.cpp
        src/doa4_ultrawide_copies.cpp)
    set(DOA4_RB_PATCHED_DOA2U ${DOA4_RB_GEN_ROOT}/src/doa4_doa2u_copies.cpp)
    set(DOA4_RB_PATCHED_RPGAP ${DOA4_RB_GEN_ROOT}/src/retail/rp_gap.cpp)
    set(DOA4_RB_PATCHED_STAGETIERS ${DOA4_RB_GEN_ROOT}/src/doa4_stage_tiers_copies.cpp)
    set(DOA4_RB_PATCHED_ULTRAWIDE ${DOA4_RB_GEN_ROOT}/src/doa4_ultrawide_copies.cpp)
    set(DOA4_RB_PATCHED_SRC_OUT
        ${DOA4_RB_PATCHED_DOA2U}
        ${DOA4_RB_PATCHED_RPGAP}
        ${DOA4_RB_PATCHED_STAGETIERS}
        ${DOA4_RB_PATCHED_ULTRAWIDE})
    add_custom_command(
        OUTPUT ${DOA4_RB_PATCHED_DOA2U}
        COMMAND ${Python3_EXECUTABLE} -I ${DOA4_RB_PATCH_TOOL} --src-file
                ${CMAKE_CURRENT_SOURCE_DIR}/src/doa4_doa2u_copies.cpp ${DOA4_RB_PATCHED_DOA2U} 128 38
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/doa4_doa2u_copies.cpp ${DOA4_RB_PATCH_TOOL}
        COMMENT "rollback: patching src/doa4_doa2u_copies.cpp into ${DOA4_RB_PATCHED_DOA2U}"
        VERBATIM)
    add_custom_command(
        OUTPUT ${DOA4_RB_PATCHED_RPGAP}
        COMMAND ${Python3_EXECUTABLE} -I ${DOA4_RB_PATCH_TOOL} --src-file
                ${CMAKE_CURRENT_SOURCE_DIR}/src/retail/rp_gap.cpp ${DOA4_RB_PATCHED_RPGAP} 8 2
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/retail/rp_gap.cpp ${DOA4_RB_PATCH_TOOL}
        COMMENT "rollback: patching src/retail/rp_gap.cpp into ${DOA4_RB_PATCHED_RPGAP}"
        VERBATIM)
    add_custom_command(
        OUTPUT ${DOA4_RB_PATCHED_STAGETIERS}
        COMMAND ${Python3_EXECUTABLE} -I ${DOA4_RB_PATCH_TOOL} --src-file
                ${CMAKE_CURRENT_SOURCE_DIR}/src/doa4_stage_tiers_copies.cpp ${DOA4_RB_PATCHED_STAGETIERS} 364 168
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/doa4_stage_tiers_copies.cpp ${DOA4_RB_PATCH_TOOL}
        COMMENT "rollback: patching src/doa4_stage_tiers_copies.cpp into ${DOA4_RB_PATCHED_STAGETIERS}"
        VERBATIM)
    add_custom_command(
        OUTPUT ${DOA4_RB_PATCHED_ULTRAWIDE}
        COMMAND ${Python3_EXECUTABLE} -I ${DOA4_RB_PATCH_TOOL} --src-file
                ${CMAKE_CURRENT_SOURCE_DIR}/src/doa4_ultrawide_copies.cpp ${DOA4_RB_PATCHED_ULTRAWIDE} 139 52
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/doa4_ultrawide_copies.cpp ${DOA4_RB_PATCH_TOOL}
        COMMENT "rollback: patching src/doa4_ultrawide_copies.cpp into ${DOA4_RB_PATCHED_ULTRAWIDE}"
        VERBATIM)
    set_source_files_properties(${DOA4_RB_PATCHED_RPGAP} PROPERTIES
        INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/src/retail")
    set(DEADORALIVE4_RB_SOURCES "")
    set(_rb_sub_doa2u 0)
    set(_rb_sub_rpgap 0)
    set(_rb_sub_stagetiers 0)
    set(_rb_sub_ultrawide 0)
    foreach(_rb_s IN LISTS DEADORALIVE4_HOST_SOURCES)
        if(_rb_s STREQUAL "src/doa4_doa2u_copies.cpp")
            list(APPEND DEADORALIVE4_RB_SOURCES ${DOA4_RB_PATCHED_DOA2U})
            set(_rb_sub_doa2u 1)
        elseif(_rb_s STREQUAL "src/retail/rp_gap.cpp")
            list(APPEND DEADORALIVE4_RB_SOURCES ${DOA4_RB_PATCHED_RPGAP})
            set(_rb_sub_rpgap 1)
        elseif(_rb_s STREQUAL "src/doa4_stage_tiers_copies.cpp")
            list(APPEND DEADORALIVE4_RB_SOURCES ${DOA4_RB_PATCHED_STAGETIERS})
            set(_rb_sub_stagetiers 1)
        elseif(_rb_s STREQUAL "src/doa4_ultrawide_copies.cpp")
            list(APPEND DEADORALIVE4_RB_SOURCES ${DOA4_RB_PATCHED_ULTRAWIDE})
            set(_rb_sub_ultrawide 1)
        else()
            list(APPEND DEADORALIVE4_RB_SOURCES ${_rb_s})
        endif()
    endforeach()
    if(NOT _rb_sub_doa2u OR NOT _rb_sub_rpgap OR NOT _rb_sub_stagetiers OR NOT _rb_sub_ultrawide)
        message(FATAL_ERROR "rollback target: failed to substitute patched src copies (doa2u=${_rb_sub_doa2u}, rp_gap=${_rb_sub_rpgap}, stage_tiers=${_rb_sub_stagetiers}, ultrawide=${_rb_sub_ultrawide})")
    endif()

    # 1. Patched recompiled OBJECT library (mirrors dead_or_alive_4_recompiled).
    add_library(dead_or_alive_4_rb_recompiled OBJECT ${DOA4_RB_GEN_SOURCES} ${DOA4_RB_GEN_DIR}/rollback_patch.stamp)
    add_dependencies(dead_or_alive_4_rb_recompiled dead_or_alive_4_rb_patch)
    target_include_directories(dead_or_alive_4_rb_recompiled BEFORE PRIVATE ${DOA4_RB_GEN_ROOT} ${DOA4_RB_GEN_DIR})
    target_include_directories(dead_or_alive_4_rb_recompiled PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(dead_or_alive_4_rb_recompiled PRIVATE rex::sdk)
    rexglue_apply_target_settings(dead_or_alive_4_rb_recompiled)
    rexglue_apply_recomp_settings(dead_or_alive_4_rb_recompiled "${DOA4_RB_GEN_DIR}/dead_or_alive_4_pch.h")
    target_precompile_headers(
        dead_or_alive_4_rb_recompiled PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/rx12_dot_product.h")
    target_compile_options(dead_or_alive_4_rb_recompiled PRIVATE -ffp-contract=off -fno-math-errno)
    target_compile_definitions(dead_or_alive_4_rb_recompiled PRIVATE DOA4_ROLLBACK REX_SAVESTATE_ANNOUNCE)

    # 2. Rollback host OBJECT library (mirrors dead_or_alive_4_common + src/rollback/*).
    add_library(dead_or_alive_4_rb_common OBJECT ${DEADORALIVE4_RB_SOURCES})
    add_dependencies(dead_or_alive_4_rb_common dead_or_alive_4_rb_patch)
    rexglue_apply_target_settings(dead_or_alive_4_rb_common)
    target_include_directories(dead_or_alive_4_rb_common BEFORE PRIVATE ${DOA4_RB_GEN_ROOT} ${DOA4_RB_GEN_DIR})
    target_include_directories(dead_or_alive_4_rb_common PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(dead_or_alive_4_rb_common PRIVATE rex::sdk gekkonet miniupnpc doa4_miniz monocypher)
    if(WIN32)
        target_link_libraries(dead_or_alive_4_rb_common PRIVATE ws2_32 iphlpapi winhttp bcrypt)
    endif()
    # The suit converter's and colour generator's floating-point options are source properties (set above): they
    # apply in this target too.
    target_sources(dead_or_alive_4_rb_common PRIVATE ${DOA4_SUITCONV_SOURCES})
    target_sources(dead_or_alive_4_rb_common PRIVATE src/doa4_extras_copies.cpp)
    target_sources(dead_or_alive_4_rb_common PRIVATE ${DOA4_COLOURGEN_SOURCES})
    # The rollback exe's own: its start (src/rollback/), the store test's announce in the SDK's helpers
    # (REX_SAVESTATE_ANNOUNCE) and DOA4_ROLLBACK for the game's own sites. Never REX_SAVESTATE_IN_DLL: g_on stays
    # imported (T8 ruling A2).
    target_sources(dead_or_alive_4_rb_common PRIVATE
        src/rollback/rb_main.cpp
        src/rollback/rb_heap.cpp
        src/rollback/rb_owner.cpp
        src/rollback/rb_chain.cpp
        src/rollback/rb_spans.cpp
        src/rollback/rb_bracket.cpp
        src/rollback/rb_list_glue.cpp
        src/rollback/rb_list.cpp
        src/rollback/rb_fiber.cpp
        src/rollback/rb_fiber_switch.cpp
        src/rollback/rb_park.cpp
        src/rollback/rb_park_glue.cpp
        src/rollback/rb_driver.cpp
        src/rollback/rb_driver_glue.cpp
        src/rollback/rb_judge.cpp
        src/rollback/rb_judge_point.cpp
        src/rollback/rb_judge_glue.cpp
        src/rollback/rb_judge_walk_win.cpp
        src/rollback/rb_rewind.cpp
        src/rollback/rb_rung2.cpp
        src/rollback/rb_rung2_glue.cpp
        src/rollback/rb_owner_table.cpp
        src/rollback/rb_host_ring.cpp
        src/rollback/rb_sfx.cpp)

    # 3. Rollback executable (Option A: sibling dead_or_alive_4_rb(.exe) beside dead_or_alive_4(.exe)).
    if(WIN32)
        add_executable(dead_or_alive_4_rb WIN32 src/main.cpp src/dead_or_alive_4.rc)
    else()
        add_executable(dead_or_alive_4_rb src/main.cpp)
    endif()
    set_target_properties(dead_or_alive_4_rb PROPERTIES
        OUTPUT_NAME dead_or_alive_4_rb)
    add_dependencies(dead_or_alive_4_rb dead_or_alive_4_rb_patch)
    target_include_directories(dead_or_alive_4_rb BEFORE PRIVATE ${DOA4_RB_GEN_ROOT} ${DOA4_RB_GEN_DIR})
    target_include_directories(dead_or_alive_4_rb PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(dead_or_alive_4_rb PRIVATE
        dead_or_alive_4_rb_recompiled dead_or_alive_4_rb_common rex::sdk gekkonet miniupnpc doa4_miniz monocypher)
    if(WIN32)
        target_link_libraries(dead_or_alive_4_rb PRIVATE ws2_32 iphlpapi winhttp bcrypt)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/metadata/icons")
        rexglue_embed_metadata(
            dead_or_alive_4_rb DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/metadata/icons" PREFIX "icons")
    endif()
    rexglue_configure_target(dead_or_alive_4_rb)

    # Common host/exe definitions, thirdparty includes, and FP flags (mirroring dead_or_alive_4 + dead_or_alive_4_common).
    foreach(_doa4_rb_t dead_or_alive_4_rb dead_or_alive_4_rb_common)
        target_compile_definitions(${_doa4_rb_t} PRIVATE
            DOA4_RELEASE_TAG="${DOA4_RELEASE_TAG}"
            DOA4_RELEASE_REPO="${DOA4_RELEASE_REPO}"
            DOA4_RELEASE_CHANNEL="${DOA4_RELEASE_CHANNEL}"
            DOA4_RELEASE_PORT_COMMIT="${DOA4_RELEASE_PORT_COMMIT}"
            DOA4_RELEASE_SDK_COMMIT="${DOA4_RELEASE_SDK_COMMIT}"
            DOA4_ROLLBACK
            REX_SAVESTATE_ANNOUNCE)
        if(DOA4_RPO_RELEASE)
            target_compile_definitions(${_doa4_rb_t} PRIVATE
                DOA4_RPO_RELEASE
                DOA4_RPO_BUILD_ID="${DOA4_NETPLAY_VERSION}")
        endif()
        if(DOA4_RPO_TEST_BUILD)
            target_compile_definitions(${_doa4_rb_t} PRIVATE DOA4_RPO_TEST_BUILD)
        endif()
        if(DOA4_DOA2U_TEST_NP)
            target_compile_definitions(${_doa4_rb_t} PRIVATE DOA4_DOA2U_TEST_NP)
        endif()
        if(DOA4_DOA2U_EYE_COUNTERS)
            target_compile_definitions(${_doa4_rb_t} PRIVATE DOA4_DOA2U_EYE_COUNTERS)
        endif()
        if(DOA4_DOA2U_PORTRAIT_TEST)
            target_compile_definitions(${_doa4_rb_t} PRIVATE DOA4_DOA2U_PORTRAIT_TEST)
        endif()
        if(EXISTS "${DOA4_DOA2U_PIN_FILE}")
            target_compile_definitions(${_doa4_rb_t} PRIVATE
                DOA4_DOA2U_PIN_NAME="${DOA4_DOA2U_PIN_VALUE_name}"
                DOA4_DOA2U_PIN_SHA256="${DOA4_DOA2U_PIN_VALUE_sha256}"
                DOA4_DOA2U_PIN_CONTENT_ID="${DOA4_DOA2U_PIN_VALUE_content_id}"
                DOA4_DOA2U_PIN_ZIP_BYTES=${DOA4_DOA2U_PIN_VALUE_zip_bytes}ULL
                DOA4_DOA2U_PIN_UNPACKED_BYTES=${DOA4_DOA2U_PIN_VALUE_unpacked_bytes}ULL
                DOA4_DOA2U_PIN_FILES=${DOA4_DOA2U_PIN_VALUE_files}u
                DOA4_DOA2U_PIN_LIBRARY_VERSION=${DOA4_DOA2U_PIN_VALUE_library_version})
        endif()
        if(TARGET imgui)
            target_include_directories(${_doa4_rb_t} PRIVATE $<TARGET_PROPERTY:imgui,INTERFACE_INCLUDE_DIRECTORIES>)
        endif()
        if(REXSDK_DIR)
            target_include_directories(${_doa4_rb_t} PRIVATE
                ${CMAKE_BINARY_DIR}/rexglue-sdk/include
                ${REXSDK_DIR}/thirdparty/imgui
                ${REXSDK_DIR}/thirdparty/tomlplusplus/include
                ${REXSDK_DIR}/thirdparty/xxHash)
        elseif(DOA4_SDK_THIRDPARTY)
            target_include_directories(${_doa4_rb_t} PRIVATE
                ${DOA4_SDK_THIRDPARTY}/tomlplusplus/include
                ${DOA4_SDK_THIRDPARTY}/xxHash)
        endif()
        target_compile_options(${_doa4_rb_t} PRIVATE -ffp-contract=off -fno-math-errno)
    endforeach()

    # T10b fix 1, F5 (review m4): the two targets cannot drift silently. dead_or_alive_4_common's SOURCES without its
    # two build-patched files, and dead_or_alive_4_rb_common's SOURCES without their patched copies and without
    # src/rollback/*, must be the same set of files; a difference stops the configure and names them.
    function(doa4_rb_absolute_sources out_var)
        set(_rb_out "")
        foreach(_rb_s IN LISTS ARGN)
            cmake_path(ABSOLUTE_PATH _rb_s BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE
                OUTPUT_VARIABLE _rb_abs)
            list(APPEND _rb_out "${_rb_abs}")
        endforeach()
        list(REMOVE_DUPLICATES _rb_out)
        set(${out_var} "${_rb_out}" PARENT_SCOPE)
    endfunction()
    get_target_property(_rb_plain_prop dead_or_alive_4_common SOURCES)
    get_target_property(_rb_rb_prop dead_or_alive_4_rb_common SOURCES)
    doa4_rb_absolute_sources(_rb_plain ${_rb_plain_prop})
    doa4_rb_absolute_sources(_rb_rb_all ${_rb_rb_prop})
    doa4_rb_absolute_sources(_rb_plain_gen ${DOA4_RB_PATCHED_SRC_PLAIN})
    doa4_rb_absolute_sources(_rb_rb_gen ${DOA4_RB_PATCHED_SRC_OUT})
    list(REMOVE_ITEM _rb_plain ${_rb_plain_gen})
    list(REMOVE_ITEM _rb_rb_all ${_rb_rb_gen})
    set(_rb_own_dir "${CMAKE_CURRENT_SOURCE_DIR}/src/rollback/")
    set(_rb_rb "")
    foreach(_rb_s IN LISTS _rb_rb_all)
        string(FIND "${_rb_s}" "${_rb_own_dir}" _rb_at)
        if(NOT _rb_at EQUAL 0)
            list(APPEND _rb_rb "${_rb_s}")
        endif()
    endforeach()
    set(_rb_only_plain ${_rb_plain})
    set(_rb_only_rb ${_rb_rb})
    if(_rb_rb)
        list(REMOVE_ITEM _rb_only_plain ${_rb_rb})
    endif()
    if(_rb_plain)
        list(REMOVE_ITEM _rb_only_rb ${_rb_plain})
    endif()
    list(LENGTH _rb_plain _rb_n_plain)
    list(LENGTH _rb_rb _rb_n_rb)
    if(_rb_only_plain OR _rb_only_rb OR _rb_n_plain EQUAL 0)
        list(JOIN _rb_only_plain ", " _rb_text_plain)
        list(JOIN _rb_only_rb ", " _rb_text_rb)
        message(FATAL_ERROR "rollback target: the two targets' sources differ (T10b fix 1, F5). Only in "
            "dead_or_alive_4_common: [${_rb_text_plain}]. Only in dead_or_alive_4_rb_common: [${_rb_text_rb}]. "
            "Compared ${_rb_n_plain} plain and ${_rb_n_rb} rollback sources.")
    endif()
    message(STATUS "rollback target: sources agree with the plain target (${_rb_n_plain} host files; generated and "
        "src/rollback/ left out)")
endif()
