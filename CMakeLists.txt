# dead_or_alive_4 - ReXGlue Recompiled Project
#
# SDK boilerplate lives in generated/rexglue.cmake.

cmake_minimum_required(VERSION 3.25)
if (APPLE)
    # Floating-point std::from_chars in Apple libc++ requires macOS 26.
    if (NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET OR CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS "26.0")
        set(CMAKE_OSX_DEPLOYMENT_TARGET "26.0" CACHE STRING "Minimum macOS version to build for" FORCE)
    endif ()
endif ()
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
    src/doa4_mem_native_hooks.cpp
    src/doa4_hot_native_hooks.cpp
    src/doa4_move_guard_hooks.cpp
src/doa4_texture_guard_hooks.cpp
    src/doa4_start_rules_hooks.cpp
    src/doa4_ta_tag_all.cpp
    src/doa4_ta_tag_all_hooks.cpp
    src/doa4_cpu_costumes_hooks.cpp
    src/doa4_stage_tiers.cpp
    src/doa4_stage_tiers_copies.cpp
    src/doa4_stage_tiers_hooks.cpp
    src/doa4_doa2u_stages.cpp
    src/doa4_doa2u_stage_library.cpp
    src/doa4_doa2u_stage_select.cpp
    src/doa4_doa2u_stage_thumbs.cpp
    src/doa4_doa2u_stage_motion.cpp
    src/doa4_doa2u_stage_tables.cpp
    src/doa4_host_sfx.cpp
    src/doa4_alpha_select_hooks.cpp
    src/doa4_alpha_colours_hooks.cpp
    src/doa4_teleport_light_hooks.cpp
    src/doa4_kyoto_reflection_hooks.cpp
    src/doa4_water_reflection_edge_hooks.cpp
    src/doa4_stage11_headlight_hooks.cpp
    src/doa4_heliport_danger_hooks.cpp
    src/doa4_safari_stampede_shake_hooks.cpp
    src/doa4_stage_seam_weld.cpp
    src/doa4_stage_seam_weld_hooks.cpp
    src/doa4_safari_dust_fade_hooks.cpp
    src/doa4_debug_hooks.cpp
    src/doa4_diag_overlay.cpp
    src/doa4_hitboxes.cpp
    src/doa4_frame_data.cpp
    src/doa4_frame_data_runtime.cpp
    src/doa4_frame_data_overlay.cpp
    src/doa4_costume_filter.cpp
    src/doa4_costume_filter_overlay.cpp
    src/doa4_duplicate_costumes.cpp
    src/doa4_hitbox_overlay.cpp
    src/doa4_freecam.cpp
    src/doa4_freecam_state.cpp
    src/doa4_freecam_binds.cpp
    src/doa4_freecam_runtime.cpp
    src/doa4_freecam_overlay.cpp
    src/doa4_online_chat.cpp
    src/doa4_chat_overlay.cpp
    src/doa4_config.cpp
    src/doa4_durable.cpp
    src/doa4_menu.cpp
    src/doa4_online_view.cpp
    src/doa4_online_tab.cpp
    src/doa4_friends_view.cpp
    src/doa4_friends_tab.cpp
    src/doa4_updater.cpp
    src/doa4_updater_zip.cpp
    src/doa4_net_overlay.cpp
    src/doa4_afs_overlay.cpp
    src/doa4_afs_vfs.cpp
    src/doa4_display.cpp
    src/doa4_achievements.cpp
    src/doa4_hotkeys.cpp
    src/doa4_pad_menu.cpp
    src/doa4_pad_calibration_ui.cpp
    src/doa4_pad_box.cpp
    src/doa4_lagtrace.cpp
    src/doa4_lagtrace_live.cpp
    src/doa4_language.cpp
    src/doa4_language_hooks.cpp
    src/doa4_mod_signal.cpp
    src/doa4_motto.cpp
    src/doa4_motto_hooks.cpp
    src/doa4_age_sync.cpp
    src/doa4_age_sync_hooks.cpp
    src/doa4_music_mute_hooks.cpp
    src/doa4_streamer_mode_hooks.cpp
    src/doa4_audio_guard_hooks.cpp
    src/doa4_title_word.cpp
    src/doa4_button_prompts.cpp
    src/doa4_intro_skip.cpp
    src/doa4_discord.cpp
    src/doa4_discord_proto.cpp
    src/doa4_update_notice.cpp
    src/doa4_import_notice.cpp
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
    src/doa4_costume_art.cpp
    src/doa4_costume_art_data.cpp
    src/doa4_costume_art_texture.cpp
    src/doa4_costume_moves.cpp
    src/doa4_costume_moves_hooks.cpp
    src/doa4_suit_pack.cpp
    src/doa4_storage_compact.cpp
    src/doa4_suits.cpp
    src/doa4_suits_hooks.cpp
    src/doa4_suits_labels.cpp
    src/doa4_unlocks.cpp
    src/doa4_tweaks.cpp
    src/doa4_easy_leaderboard.cpp
    src/doa4_easy_mode.cpp
    src/doa4_easy_mode_hooks.cpp
    src/doa4_jannlee_taunt.cpp
    src/doa4_jannlee_taunt_hooks.cpp
    src/doa4_backup.cpp
    src/doa4_extras.cpp
    src/doa4_cvars.cpp
    src/doa4_graphics.cpp
    src/doa4_software_renderer.cpp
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
    # DOA2U/DOA3 draw-time 2-bone arm proportion solver (shoulders/upper-arms/forearms derived from D2SURF).
    src/doa4_doa2u_arms.cpp
    # DOA2U/DOA3 runtime virtual part-1 nunchuck prop sidecar extractor (Story Mode Ryu & Jann Lee).
    src/doa4_doa2u_props.cpp
    # DOA2U fix 5 (select-box portraits): the pure raise table and camera arithmetic (Task 1); Task 2 wires it in.
    src/doa4_doa2u_portrait.cpp
    # The DOA2U one-pick import's child-process runner (one-pick plan Task 3, doa4_doa2u_import_runner.cpp).
    src/doa4_doa2u_import_runner.cpp
    # Its disc extract and the swap at start (one-pick plan Task 4, doa4_doa2u_import_disc.cpp, doa4_doa2u_import_swap.cpp).
    src/doa4_doa2u_import_disc.cpp
    src/doa4_doa2u_import_swap.cpp
    # Its screen logic and ImGui view (one-pick plan Task 5a, doa4_doa2u_import_flow.cpp, doa4_doa2u_import_view.cpp).
    src/doa4_doa2u_import_flow.cpp
    # The background upscaling of the stages' textures (doa4_doa2u_upscale_job.h).
    src/doa4_doa2u_upscale_job.cpp
    src/doa4_doa2u_stage_choice.cpp
    src/doa4_doa2u_import_view.cpp
    # The DOA3 one-pick import: disc extract, swap at start, screen logic, and ImGui view.
    src/doa4_doa3_import_disc.cpp
    src/doa4_doa3_import_swap.cpp
    src/doa4_doa3_import_flow.cpp
    src/doa4_doa3_import_view.cpp
    # Jukebox (Tasks 3-7): pure audio decoders, loudness meter, container parsers, catalog, config, rules, importer, player, runtime, and hooks.
    src/doa4_jukebox_adx.cpp
    src/doa4_jukebox_opus.cpp
    src/doa4_jukebox_art.cpp
    src/doa4_jukebox_loudness.cpp
    src/doa4_jukebox_containers.cpp
    src/doa4_jukebox_catalog.cpp
    src/doa4_jukebox_config.cpp
    src/doa4_jukebox_rules.cpp
    src/doa4_jukebox_import.cpp
    src/doa4_jukebox_player.cpp
    src/doa4_jukebox_runtime.cpp
    src/doa4_jukebox_ui_state.cpp
    src/doa4_jukebox_overlay.cpp
    src/doa4_jukebox_hooks.cpp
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
    src/retail/rpo_friends.cpp
    src/retail/rpo_live.cpp
    src/retail/rpo_catalog.cpp
    src/retail/rpo_costume_gate.cpp
    src/retail/rpo_delay.cpp
    src/retail/rpo_delay_hooks.cpp
    src/retail/rpo_match.cpp
    src/retail/rpo_match_hooks.cpp
    src/retail/rpo_rollback.cpp
    src/retail/rpo_rollback_runtime.cpp
    src/retail/rpo_ready.cpp
    src/retail/rpo_ready_hooks.cpp
    src/retail/rpo_chat_hooks.cpp
    src/retail/rpo_net.cpp
    src/retail/rpo_carrier.cpp
    src/retail/rpo_desync.cpp
    src/retail/rpo_ping.cpp
    src/retail/rpo_paths.cpp
    src/retail/rpo_unsent.cpp
    src/retail/rpo_stats.cpp
    src/retail/rpo_sessions.cpp
    src/retail/rpo_conn_type.cpp
    src/retail/rpo_fight_conn_hud.cpp
    src/retail/rpo_fight_conn_hud_hooks.cpp
    src/retail/rpo_lobby_rules.cpp
    src/retail/rpo_lobby_rules_hooks.cpp
    src/retail/rpo_max_ping.cpp
    src/retail/rpo_max_ping_hooks.cpp
    src/render/doa4_native_driver.cpp
    src/render/doa4_native_provider.cpp
    src/render/doa4_native_hooks.cpp
    src/render/doa4_native_texture.cpp
    src/render/doa4_native_backend.cpp
    src/render/doa4_native_capture.cpp
    src/render/doa4_native_ucode_hlsl.cpp
    src/render/doa4_native_ucode_glsl.cpp
    src/render/doa4_native_msl.cpp
    src/render/doa4_native_pso_manifest.cpp
    src/render/doa4_native_shader_cache.cpp
)

# The platform parts behind doa4_photo_win.h and doa4_setup_win.h: Windows' own, or SDL3's elsewhere.
if(WIN32)
    list(APPEND DEADORALIVE4_HOST_SOURCES src/doa4_photo_win.cpp src/doa4_setup_win.cpp src/retail/rpo_conn_type_win.cpp src/retail/rpo_ready_notify_win.cpp)
else()
    list(APPEND DEADORALIVE4_HOST_SOURCES src/doa4_photo_posix.cpp src/doa4_setup_posix.cpp src/doa4_sdl_dialog.cpp src/retail/rpo_conn_type_posix.cpp src/retail/rpo_ready_notify_posix.cpp)
endif()

# Unified rollback executable: on Windows x64 and Linux x86_64, dead_or_alive_4 includes rollback netcode directly
# using a build-time patched copy of generated/default (Mode 2 stack-exempt store-map checks + inline GPR/FPR
# prologue/epilogue helpers via tools/rollback_patch.py) and src/rollback/*. The macOS ARM64 Metal preset also enables this.
set(_doa4_rb_default OFF)
if((WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux") AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64|x64)$")
    set(_doa4_rb_default ON)
endif()
option(DOA4_UNIFIED_ROLLBACK "Build dead_or_alive_4 with rollback netcode built in" ${_doa4_rb_default})
if(DOA4_UNIFIED_ROLLBACK)
    find_package(Python3 3.8 COMPONENTS Interpreter REQUIRED)
    set(DOA4_RB_PLAIN_GEN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/generated/default)
    set(DOA4_RB_GEN_ROOT ${CMAKE_BINARY_DIR}/rollback_gen)
    set(DOA4_RB_GEN_DIR ${DOA4_RB_GEN_ROOT}/generated/default)
    set(DOA4_RB_PATCH_TOOL ${CMAKE_CURRENT_SOURCE_DIR}/tools/rollback_patch.py)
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
    if(NOT _rb_count EQUAL 340)
        message(FATAL_ERROR "rollback target: ${_rb_count} generated files, the patch tool expects 340")
    endif()
    set(_doa4_orig_host_sources ${DEADORALIVE4_HOST_SOURCES})
    add_custom_command(
        OUTPUT ${DOA4_RB_GEN_DIR}/rollback_patch.stamp
        BYPRODUCTS ${DOA4_RB_GEN_OUTPUTS}
        COMMAND ${CMAKE_COMMAND} -E env --unset=ROLLBACK_PATCH_EXPECT
                ${Python3_EXECUTABLE} -I ${DOA4_RB_PATCH_TOOL}
                --hooks-src-dir ${CMAKE_CURRENT_SOURCE_DIR}/src
                ${DOA4_RB_PLAIN_GEN_DIR} ${DOA4_RB_GEN_DIR}
        DEPENDS ${DOA4_RB_GEN_INPUTS} ${DOA4_RB_PATCH_TOOL} ${_doa4_orig_host_sources}
        COMMENT "rollback: patching a copy of generated/default into ${DOA4_RB_GEN_DIR}"
        VERBATIM)
    add_custom_target(dead_or_alive_4_rb_patch DEPENDS ${DOA4_RB_GEN_DIR}/rollback_patch.stamp)
    add_dependencies(dead_or_alive_4_rb_patch dead_or_alive_4_codegen)

    # Copied recompiled guest code living under src/ (doa4_doa2u_copies.cpp: 128 raw / 38 stvx;
    # retail/rp_gap.cpp: 8 raw / 2 stvx; doa4_stage_tiers_copies.cpp: 364 raw / 168 stvx;
    # doa4_ultrawide_copies.cpp: 139 raw / 52 stvx): patch copies into rollback_gen/src/ at build time.
    set(DOA4_RB_PATCHED_DOA2U ${DOA4_RB_GEN_ROOT}/src/doa4_doa2u_copies.cpp)
    set(DOA4_RB_PATCHED_RPGAP ${DOA4_RB_GEN_ROOT}/src/retail/rp_gap.cpp)
    set(DOA4_RB_PATCHED_STAGETIERS ${DOA4_RB_GEN_ROOT}/src/doa4_stage_tiers_copies.cpp)
    set(DOA4_RB_PATCHED_ULTRAWIDE ${DOA4_RB_GEN_ROOT}/src/doa4_ultrawide_copies.cpp)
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

    set(_doa4_unified_sources "")
    set(_rb_sub_doa2u 0)
    set(_rb_sub_rpgap 0)
    set(_rb_sub_stagetiers 0)
    set(_rb_sub_ultrawide 0)
    foreach(_rb_s IN LISTS DEADORALIVE4_HOST_SOURCES)
        if(_rb_s STREQUAL "src/doa4_doa2u_copies.cpp")
            list(APPEND _doa4_unified_sources ${DOA4_RB_PATCHED_DOA2U})
            set(_rb_sub_doa2u 1)
        elseif(_rb_s STREQUAL "src/retail/rp_gap.cpp")
            list(APPEND _doa4_unified_sources ${DOA4_RB_PATCHED_RPGAP})
            set(_rb_sub_rpgap 1)
        elseif(_rb_s STREQUAL "src/doa4_stage_tiers_copies.cpp")
            list(APPEND _doa4_unified_sources ${DOA4_RB_PATCHED_STAGETIERS})
            set(_rb_sub_stagetiers 1)
        elseif(_rb_s STREQUAL "src/doa4_ultrawide_copies.cpp")
            list(APPEND _doa4_unified_sources ${DOA4_RB_PATCHED_ULTRAWIDE})
            set(_rb_sub_ultrawide 1)
        else()
            list(APPEND _doa4_unified_sources ${_rb_s})
        endif()
    endforeach()
    if(NOT _rb_sub_doa2u OR NOT _rb_sub_rpgap OR NOT _rb_sub_stagetiers OR NOT _rb_sub_ultrawide)
        message(FATAL_ERROR "rollback target: failed to substitute patched src copies (doa2u=${_rb_sub_doa2u}, rp_gap=${_rb_sub_rpgap}, stage_tiers=${_rb_sub_stagetiers}, ultrawide=${_rb_sub_ultrawide})")
    endif()
    if(WIN32)
        set(_doa4_rb_fiber_switch src/rollback/rb_fiber_switch.cpp)
    elseif(APPLE AND CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
        set(_doa4_rb_fiber_switch src/rollback/rb_fiber_switch_macos.cpp)
    else()
        set(_doa4_rb_fiber_switch src/rollback/rb_fiber_switch_sysv.cpp)
    endif()
    set(DEADORALIVE4_HOST_SOURCES ${_doa4_unified_sources}
        src/rollback/rb_main.cpp
        src/rollback/rb_heap.cpp
        src/rollback/rb_owner.cpp
        src/rollback/rb_chain.cpp
        src/rollback/rb_spans.cpp
        src/rollback/rb_bracket.cpp
        src/rollback/rb_list_glue.cpp
        src/rollback/rb_list.cpp
        src/rollback/rb_fiber.cpp
        ${_doa4_rb_fiber_switch}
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
        src/rollback/rb_render_skip.cpp
        src/rollback/rb_render_skip_hooks.cpp
        src/rollback/rb_sfx.cpp)

    # Pre-create dead_or_alive_4_recompiled from the patched sources so rexglue_setup_target links it directly.
    add_library(dead_or_alive_4_recompiled OBJECT ${DOA4_RB_GEN_SOURCES} ${DOA4_RB_GEN_DIR}/rollback_patch.stamp)
    add_dependencies(dead_or_alive_4_recompiled dead_or_alive_4_rb_patch)
    target_include_directories(dead_or_alive_4_recompiled BEFORE PRIVATE ${DOA4_RB_GEN_ROOT} ${DOA4_RB_GEN_DIR})
    target_include_directories(dead_or_alive_4_recompiled PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(dead_or_alive_4_recompiled PRIVATE rex::sdk)
    rexglue_apply_target_settings(dead_or_alive_4_recompiled)
    rexglue_apply_recomp_settings(dead_or_alive_4_recompiled "${DOA4_RB_GEN_DIR}/dead_or_alive_4_pch.h")
    target_compile_definitions(dead_or_alive_4_recompiled PRIVATE DOA4_ROLLBACK REX_SAVESTATE_ANNOUNCE)
endif()

add_library(dead_or_alive_4_common OBJECT ${DEADORALIVE4_HOST_SOURCES})
rexglue_setup_host_library(dead_or_alive_4_common)

set(DOA4_NATIVE_SHADER_OUT_DIR ${CMAKE_BINARY_DIR}/generated_shaders)

if(WIN32)
    find_package(Python3 3.8 COMPONENTS Interpreter REQUIRED)
    set(DOA4_NATIVE_SHADER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders)
    set(DOA4_NATIVE_SHADER_TOOL ${CMAKE_CURRENT_SOURCE_DIR}/tools/compile_native_shaders.py)
    set(DOA4_NATIVE_SHADER_HEADER ${DOA4_NATIVE_SHADER_OUT_DIR}/doa4_native_shaders_dxbc.h)
    set(DOA4_NATIVE_SHADER_SOURCES
        ${DOA4_NATIVE_SHADER_DIR}/blit_2d_vs.hlsl
        ${DOA4_NATIVE_SHADER_DIR}/blit_untextured_ps.hlsl
        ${DOA4_NATIVE_SHADER_DIR}/blit_textured_ps.hlsl
        ${DOA4_NATIVE_SHADER_DIR}/blit_paletted_ps.hlsl
        ${DOA4_NATIVE_SHADER_DIR}/yuv_video_ps.hlsl
        ${DOA4_NATIVE_SHADER_DIR}/dummy_depth_ps.hlsl
        ${DOA4_NATIVE_SHADER_DIR}/depth_resolve_ps.hlsl
        ${DOA4_NATIVE_SHADER_DIR}/clear_rect_vs.hlsl
        ${DOA4_NATIVE_SHADER_DIR}/clear_rect_ps.hlsl
        ${DOA4_NATIVE_SHADER_DIR}/fxaa_present_ps.hlsl
        ${DOA4_NATIVE_SHADER_DIR}/tier1_postfx_common.hlsli
        ${DOA4_NATIVE_SHADER_DIR}/tier1_blur12_ps.hlsl
        ${DOA4_NATIVE_SHADER_DIR}/tier1_blur4_ps.hlsl
        ${DOA4_NATIVE_SHADER_DIR}/tier1_dof_composite_ps.hlsl
        ${DOA4_NATIVE_SHADER_DIR}/tier1_copy_rgba_ps.hlsl
        ${DOA4_NATIVE_SHADER_DIR}/tier1_brightpass_ps.hlsl)
    add_custom_command(
        OUTPUT ${DOA4_NATIVE_SHADER_HEADER}
        COMMAND ${Python3_EXECUTABLE} -I ${DOA4_NATIVE_SHADER_TOOL}
                --shader-dir ${DOA4_NATIVE_SHADER_DIR}
                --out ${DOA4_NATIVE_SHADER_HEADER}
        DEPENDS ${DOA4_NATIVE_SHADER_TOOL} ${DOA4_NATIVE_SHADER_SOURCES}
        COMMENT "native render: compiling Tier 1 SM5_1 HLSL shaders into ${DOA4_NATIVE_SHADER_HEADER}"
        VERBATIM)
    add_custom_target(doa4_native_shaders DEPENDS ${DOA4_NATIVE_SHADER_HEADER})
    add_dependencies(dead_or_alive_4_common doa4_native_shaders)
endif()

# Vendored minimal SPIRV-Cross (Apache 2.0, core + GLSL + MSL) for macOS Metal (ShaderFormatKind::kMsl)
# build-time Tier 1 and runtime Tier 2 SPIR-V -> MSL 2.2 translation (zero external DXC / metal-shader-converter).
set(DOA4_SPIRV_CROSS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/spirv-cross)
add_library(spirv_cross_msl STATIC
    ${DOA4_SPIRV_CROSS_DIR}/spirv_cross.cpp
    ${DOA4_SPIRV_CROSS_DIR}/spirv_parser.cpp
    ${DOA4_SPIRV_CROSS_DIR}/spirv_cross_parsed_ir.cpp
    ${DOA4_SPIRV_CROSS_DIR}/spirv_cfg.cpp
    ${DOA4_SPIRV_CROSS_DIR}/spirv_glsl.cpp
    ${DOA4_SPIRV_CROSS_DIR}/spirv_msl.cpp)
set_target_properties(spirv_cross_msl PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_include_directories(spirv_cross_msl PUBLIC ${DOA4_SPIRV_CROSS_DIR})
if(MSVC AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(spirv_cross_msl PRIVATE /w $<$<CONFIG:DEBUG>:/bigobj>)
else()
    target_compile_options(spirv_cross_msl PRIVATE -w)
endif()

if(NOT TARGET glslang OR NOT TARGET glslang::SPIRV)
    message(FATAL_ERROR "vendored glslang and glslang::SPIRV targets are required to build Tier 1 SPIR-V shaders (pass -DREXSDK_DIR=...)")
endif()
add_executable(doa4_glsl_to_spv
    tools/compile_spirv_shaders.cpp
    src/render/doa4_native_msl.cpp)
set_target_properties(doa4_glsl_to_spv PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
target_include_directories(doa4_glsl_to_spv PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(doa4_glsl_to_spv PRIVATE DOA4_HAS_SPIRV_CROSS=1)
target_link_libraries(doa4_glsl_to_spv PRIVATE glslang::SPIRV glslang MachineIndependent GenericCodeGen OSDependent OGLCompiler spirv_cross_msl)
set(DOA4_NATIVE_GLSL_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/glsl)
set(DOA4_NATIVE_SPIRV_HEADER ${DOA4_NATIVE_SHADER_OUT_DIR}/doa4_native_shaders_spirv.h)
set(DOA4_NATIVE_MSL_HEADER ${DOA4_NATIVE_SHADER_OUT_DIR}/doa4_native_shaders_msl.h)
set(DOA4_NATIVE_GLSL_SOURCES
    ${DOA4_NATIVE_GLSL_DIR}/blit_2d.vert
    ${DOA4_NATIVE_GLSL_DIR}/blit_untextured.frag
    ${DOA4_NATIVE_GLSL_DIR}/blit_textured.frag
    ${DOA4_NATIVE_GLSL_DIR}/blit_paletted.frag
    ${DOA4_NATIVE_GLSL_DIR}/yuv_video.frag
    ${DOA4_NATIVE_GLSL_DIR}/dummy_depth.frag
    ${DOA4_NATIVE_GLSL_DIR}/depth_resolve.frag
    ${DOA4_NATIVE_GLSL_DIR}/clear_rect.vert
    ${DOA4_NATIVE_GLSL_DIR}/clear_rect.frag
    ${DOA4_NATIVE_GLSL_DIR}/fxaa_present.frag
    ${DOA4_NATIVE_GLSL_DIR}/tier1_postfx_common.glsl
    ${DOA4_NATIVE_GLSL_DIR}/tier1_blur12.frag
    ${DOA4_NATIVE_GLSL_DIR}/tier1_blur4.frag
    ${DOA4_NATIVE_GLSL_DIR}/tier1_dof_composite.frag
    ${DOA4_NATIVE_GLSL_DIR}/tier1_copy_rgba.frag
    ${DOA4_NATIVE_GLSL_DIR}/tier1_brightpass.frag)
add_custom_command(
    OUTPUT ${DOA4_NATIVE_SPIRV_HEADER} ${DOA4_NATIVE_MSL_HEADER}
    COMMAND $<TARGET_FILE:doa4_glsl_to_spv>
            --shader-dir ${DOA4_NATIVE_GLSL_DIR}
            --out ${DOA4_NATIVE_SPIRV_HEADER}
            --msl-out ${DOA4_NATIVE_MSL_HEADER}
    DEPENDS doa4_glsl_to_spv ${DOA4_NATIVE_GLSL_SOURCES}
    COMMENT "native render: compiling Tier 1 GLSL 450 shaders into SPIR-V and MSL headers"
    VERBATIM)
add_custom_target(doa4_native_shaders_spirv DEPENDS ${DOA4_NATIVE_SPIRV_HEADER} ${DOA4_NATIVE_MSL_HEADER})
add_dependencies(dead_or_alive_4_common doa4_native_shaders_spirv)
target_include_directories(dead_or_alive_4_common PRIVATE ${DOA4_NATIVE_SHADER_OUT_DIR})
target_compile_definitions(dead_or_alive_4_common PRIVATE DOA4_HAS_NATIVE_SPIRV_SHADERS=1 DOA4_HAS_NATIVE_MSL_SHADERS=1 DOA4_HAS_GLSLANG=1 DOA4_HAS_SPIRV_CROSS=1)
target_link_libraries(dead_or_alive_4_common PRIVATE glslang::SPIRV glslang MachineIndependent GenericCodeGen OSDependent OGLCompiler spirv_cross_msl)

add_executable(doa4_spirv_compiler_test
    tests/host/native_spirv_compiler_test.cpp
    src/render/doa4_native_shader_cache.cpp
    src/render/doa4_native_ucode_hlsl.cpp
    src/render/doa4_native_ucode_glsl.cpp
    src/render/doa4_native_msl.cpp)
set_target_properties(doa4_spirv_compiler_test PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
target_include_directories(doa4_spirv_compiler_test PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${DOA4_NATIVE_SHADER_OUT_DIR})
if(REXSDK_DIR)
    target_include_directories(doa4_spirv_compiler_test PRIVATE ${REXSDK_DIR}/include)
endif()
target_compile_definitions(doa4_spirv_compiler_test PRIVATE
    REX_PHYSICAL_OFFSET_IN_CODE=0
    DOA4_HAS_GLSLANG=1
    DOA4_HAS_SPIRV_CROSS=1
    DOA4_HAS_NATIVE_SPIRV_SHADERS=1
    DOA4_HAS_NATIVE_MSL_SHADERS=1)
if(TARGET doa4_native_shaders)
    add_dependencies(doa4_spirv_compiler_test doa4_native_shaders)
endif()
add_dependencies(doa4_spirv_compiler_test doa4_native_shaders_spirv)
target_link_libraries(doa4_spirv_compiler_test PRIVATE glslang::SPIRV glslang MachineIndependent GenericCodeGen OSDependent OGLCompiler spirv_cross_msl)

if(WIN32)
    # The window, taskbar, Explorer and Task Manager icon (src/dead_or_alive_4.rc).
    enable_language(RC)
    add_executable(dead_or_alive_4 WIN32 src/main.cpp src/doa4_costume_probe.cpp src/dead_or_alive_4.rc)
else()
    add_executable(dead_or_alive_4 src/main.cpp src/doa4_costume_probe.cpp)
endif()

rexglue_setup_target(dead_or_alive_4)
target_link_libraries(dead_or_alive_4 PRIVATE dead_or_alive_4_common rex::apu)
target_link_libraries(dead_or_alive_4_common PRIVATE rex::apu)

# Runtime-switchable FPU/VMX dispatch (Option 1: kFast by default for PC-PC rollback; bit-exact Xbox 360
# helpers activated on Xbox 360 crossplay room entry). Keeps universal x86-64-v2 compatibility + tiny size.
set(DOA4_FPU_DISPATCH_SOURCES src/doa4_fpu_dispatch.cpp)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64|x64)$" AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64|ARM64)$" AND NOT (APPLE AND CMAKE_OSX_ARCHITECTURES MATCHES "(^|;)arm64(;|$)"))
    list(APPEND DOA4_FPU_DISPATCH_SOURCES src/doa4_fpu_v2.cpp src/doa4_fpu_v3.cpp)
else()
    list(APPEND DOA4_FPU_DISPATCH_SOURCES src/doa4_fpu_arm64.cpp)
endif()
add_library(doa4_fpu_dispatch STATIC ${DOA4_FPU_DISPATCH_SOURCES})
target_link_libraries(doa4_fpu_dispatch PRIVATE rex::sdk)
target_include_directories(doa4_fpu_dispatch PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(doa4_fpu_dispatch PRIVATE -ffp-contract=off -fno-math-errno)
if(WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(doa4_fpu_dispatch PRIVATE -fno-async-exceptions)
endif()
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64|x64)$" AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64|ARM64)$" AND NOT (APPLE AND CMAKE_OSX_ARCHITECTURES MATCHES "(^|;)arm64(;|$)"))
    set_source_files_properties(src/doa4_fpu_v3.cpp PROPERTIES COMPILE_OPTIONS "-march=x86-64-v3")
endif()
foreach(_doa4_fpu_t dead_or_alive_4_recompiled dead_or_alive_4_common dead_or_alive_4)
    target_include_directories(${_doa4_fpu_t} BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/fpu_override)
endforeach()
target_link_libraries(dead_or_alive_4 PRIVATE doa4_fpu_dispatch)
target_link_libraries(dead_or_alive_4_common PRIVATE doa4_fpu_dispatch)

if(APPLE)
    target_link_libraries(dead_or_alive_4 PRIVATE "-framework SystemConfiguration" "-framework CoreFoundation")
    if(TARGET rexgpu-xenos-metal)
        add_custom_command(TARGET dead_or_alive_4 POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${DXILCONV_LIBRARY}" "$<TARGET_FILE_DIR:dead_or_alive_4>"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${METAL_IRCONVERTER_LIBRARY}" "$<TARGET_FILE_DIR:dead_or_alive_4>"
            VERBATIM)
    endif()
endif()

if(DOA4_UNIFIED_ROLLBACK)
    foreach(_doa4_rb_u dead_or_alive_4 dead_or_alive_4_common)
        add_dependencies(${_doa4_rb_u} dead_or_alive_4_rb_patch)
        target_include_directories(${_doa4_rb_u} BEFORE PRIVATE ${DOA4_RB_GEN_ROOT} ${DOA4_RB_GEN_DIR})
        target_compile_definitions(${_doa4_rb_u} PRIVATE DOA4_ROLLBACK REX_SAVESTATE_ANNOUNCE)
    endforeach()
endif()

# Release identity (the release workflow sets these; local builds are "dev"). The version is set by hand, three
# numbers; the workflow builds the tag alpha-v<DOA4_NETPLAY_VERSION> and refuses a version whose release exists.
set(DOA4_RELEASE_TAG "dev" CACHE STRING "Release tag: alpha-v<major>.<minor>.<patch> in CI")
set(DOA4_RELEASE_REPO "dwreckgg/doa4-online" CACHE STRING "GitHub repository of the releases")
set(DOA4_RELEASE_CHANNEL "alpha" CACHE STRING "Release channel (the tag prefix)")
set(DOA4_RELEASE_PORT_COMMIT "" CACHE STRING "Port git commit SHA for official CI release cross-play build ID")
set(DOA4_RELEASE_SDK_COMMIT "" CACHE STRING "SDK git commit SHA for official CI release cross-play build ID")
set(DOA4_NETPLAY_VERSION "0.4.53" CACHE STRING "major.minor.patch of the next release, set by hand")
target_compile_definitions(dead_or_alive_4 PRIVATE
    DOA4_RELEASE_TAG="${DOA4_RELEASE_TAG}"
    DOA4_RELEASE_REPO="${DOA4_RELEASE_REPO}"
    DOA4_RELEASE_CHANNEL="${DOA4_RELEASE_CHANNEL}"
    DOA4_RELEASE_PORT_COMMIT="${DOA4_RELEASE_PORT_COMMIT}"
    DOA4_RELEASE_SDK_COMMIT="${DOA4_RELEASE_SDK_COMMIT}")
# Scope release-identity macros to ONLY the 4 host TUs that read them (keeping ~260 other dead_or_alive_4_common TUs
# cache-stable across commits when DOA4_RELEASE_PORT_COMMIT / DOA4_RELEASE_TAG changes).
set_source_files_properties(
    src/doa4_doa2u_importer_game.cpp
    src/doa4_menu.cpp
    src/doa4_updater.cpp
    src/net/np_session.cpp
    PROPERTIES COMPILE_DEFINITIONS
    "DOA4_RELEASE_TAG=\"${DOA4_RELEASE_TAG}\";DOA4_RELEASE_REPO=\"${DOA4_RELEASE_REPO}\";DOA4_RELEASE_CHANNEL=\"${DOA4_RELEASE_CHANNEL}\";DOA4_RELEASE_PORT_COMMIT=\"${DOA4_RELEASE_PORT_COMMIT}\";DOA4_RELEASE_SDK_COMMIT=\"${DOA4_RELEASE_SDK_COMMIT}\"")

# The art pack comes into doa4_costume_art_data.cpp by #embed, which ccache (the release workflow's) does not look at:
# without the pack's SHA-1 on that file's command line it answers a changed pack with the old one's object.
set(DOA4_ART_PACK ${CMAKE_CURRENT_SOURCE_DIR}/assets/costume_art/christmas.d4art)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${DOA4_ART_PACK})
file(SHA1 ${DOA4_ART_PACK} _doa4_art_pack_sha1)
set_source_files_properties(src/doa4_costume_art_data.cpp PROPERTIES
    COMPILE_DEFINITIONS "DOA4_ART_PACK_SHA1=${_doa4_art_pack_sha1}")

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
    if(APPLE AND CMAKE_OSX_ARCHITECTURES STREQUAL "arm64" AND
       DOA4_RPO_RELEASE_FOLDER STREQUAL "mac-arm64-metal" AND DOA4_UNIFIED_ROLLBACK)
        message(STATUS "Unified macOS Metal build")
    elseif(NOT DOA4_RPO_RELEASE_FOLDER STREQUAL "win-amd64-rpo-release" AND DOA4_RELEASE_TAG STREQUAL "dev")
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
# DOA4_STAGES_TEST_NP (DOA2U stages; test builds only): in this build the variable DOA4_STAGES_TEST_NP=1 lets a recording
# without a session (DOA4_NP=record) use the player's own DOA2U stages, which no other recording, replay or online game
# may (src/doa4_doa2u_stage_gate.h). Default OFF; every configure passes =ON or =OFF explicitly; refused with a release
# tag and with DOA4_RPO_RELEASE.
option(DOA4_STAGES_TEST_NP "DOA2U stages: a recording may use them (test builds only)" OFF)
if(DOA4_STAGES_TEST_NP)
    if(DOA4_RPO_RELEASE)
        message(FATAL_ERROR "DOA4_STAGES_TEST_NP=ON with DOA4_RPO_RELEASE=ON: a release build never carries "
            "the DOA2U stages' record test build")
    endif()
    if(NOT DOA4_RELEASE_TAG STREQUAL "dev")
        message(FATAL_ERROR "DOA4_STAGES_TEST_NP=ON with DOA4_RELEASE_TAG=${DOA4_RELEASE_TAG}: a release never "
            "carries the DOA2U stages' record test build")
    endif()
    message(STATUS "DOA4_STAGES_TEST_NP: test build (DOA4_STAGES_TEST_NP=1 lets a recording use the DOA2U stages)")
    target_compile_definitions(dead_or_alive_4 PRIVATE DOA4_STAGES_TEST_NP)
    target_compile_definitions(dead_or_alive_4_common PRIVATE DOA4_STAGES_TEST_NP)
endif()
# ---- doa2u fix 4 test-build options (end) ----

# The pins of the two packages the game downloads (importer download plan, P1): the DOA2U importer and the upscaling
# program for its stages. When a pin file exists, its seven key=value lines become <prefix>_* definitions
# (doa4_doa2u_importer_game.cpp's BuiltInPin and UpscalerPin); without the file the exe has no such pin and never
# downloads that package. Only the keys' presence is checked here (file(STRINGS) drops CR bytes); the full grammar is
# --check-pin's in tools/doa2u_asset.py and tools/doa2u_upscaler_asset.py, which the release workflow runs before
# building. A pin change reconfigures.
function(doa4_define_pin pin_file prefix)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${pin_file}")
    set(keys name sha256 content_id zip_bytes unpacked_bytes files library_version)
    foreach(key IN LISTS keys)
        unset(value_${key})
    endforeach()
    file(STRINGS "${pin_file}" lines)
    foreach(line IN LISTS lines)
        if(line MATCHES "^([a-z0-9_]+)=(.*)$")
            set(value_${CMAKE_MATCH_1} "${CMAKE_MATCH_2}")
        endif()
    endforeach()
    foreach(key IN LISTS keys)
        if(NOT DEFINED value_${key})
            message(FATAL_ERROR "${pin_file}: ${key} missing")
        endif()
    endforeach()
    foreach(target dead_or_alive_4 dead_or_alive_4_common)
        target_compile_definitions(${target} PRIVATE
            ${prefix}_NAME="${value_name}"
            ${prefix}_SHA256="${value_sha256}"
            ${prefix}_CONTENT_ID="${value_content_id}"
            ${prefix}_ZIP_BYTES=${value_zip_bytes}ULL
            ${prefix}_UNPACKED_BYTES=${value_unpacked_bytes}ULL
            ${prefix}_FILES=${value_files}u
            ${prefix}_LIBRARY_VERSION=${value_library_version})
    endforeach()
    message(STATUS "${prefix}: ${value_name}")
endfunction()
if(WIN32)
    set(DOA4_DOA2U_PIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/doa2u_importer_pin.txt")
    set(DOA4_UPSCALER_PIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/doa2u_upscaler_pin.txt")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(DOA4_DOA2U_PIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/doa2u_importer_pin_linux.txt")
    set(DOA4_UPSCALER_PIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/doa2u_upscaler_pin_linux.txt")
else()
    set(DOA4_DOA2U_PIN_FILE "")
    set(DOA4_UPSCALER_PIN_FILE "")
endif()
if(EXISTS "${DOA4_UPSCALER_PIN_FILE}")
    doa4_define_pin("${DOA4_UPSCALER_PIN_FILE}" DOA4_UPSCALER_PIN)
else()
    message(STATUS "DOA4_UPSCALER_PIN: none (this exe never downloads the upscaler)")
endif()
if(EXISTS "${DOA4_DOA2U_PIN_FILE}")
    doa4_define_pin("${DOA4_DOA2U_PIN_FILE}" DOA4_DOA2U_PIN)
    # The conversion_version of this tree's two importers, for the "import them again" notes (Pin in
    # doa4_doa2u_importer_get.h). The pin file has no line for them: doa2u_asset.py --check-pin takes its seven keys only.
    foreach(_doa4_game doa2u doa3)
        set(_doa4_version_file "${CMAKE_CURRENT_SOURCE_DIR}/tools/${_doa4_game}_importer/data/version.json")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_doa4_version_file}")
        file(READ "${_doa4_version_file}" _doa4_version_text)
        if(NOT _doa4_version_text MATCHES "\"conversion_version\"[ \t]*:[ \t]*([0-9]+)")
            message(FATAL_ERROR "${_doa4_version_file}: conversion_version missing")
        endif()
        set(_doa4_version "${CMAKE_MATCH_1}")
        string(TOUPPER "${_doa4_game}" _doa4_game_upper)
        foreach(_doa4_t dead_or_alive_4 dead_or_alive_4_common)
            target_compile_definitions(${_doa4_t} PRIVATE
                DOA4_${_doa4_game_upper}_CONVERSION_VERSION=${_doa4_version})
        endforeach()
    endforeach()
    # The stages_version of the DOA2U importer, for the same reason.
    set(_doa4_version_file "${CMAKE_CURRENT_SOURCE_DIR}/tools/doa2u_importer/data/expected_stages.json")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_doa4_version_file}")
    file(READ "${_doa4_version_file}" _doa4_version_text)
    if(NOT _doa4_version_text MATCHES "\"stages_version\"[ \t]*:[ \t]*([0-9]+)")
        message(FATAL_ERROR "${_doa4_version_file}: stages_version missing")
    endif()
    foreach(_doa4_t dead_or_alive_4 dead_or_alive_4_common)
        target_compile_definitions(${_doa4_t} PRIVATE DOA4_DOA2U_STAGES_VERSION=${CMAKE_MATCH_1})
    endforeach()
else()
    # A pin added later is read only at the next configure (the file is a configure dependency only once it exists).
    message(STATUS "DOA4_DOA2U_PIN: none (this exe never downloads the importer)")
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
    target_link_libraries(dead_or_alive_4 PRIVATE ws2_32 iphlpapi winhttp bcrypt winmm)
    target_link_libraries(dead_or_alive_4_common PRIVATE ws2_32 iphlpapi winhttp bcrypt winmm)
endif()
# Real online: Monocypher 4.0.2 (CC0 or BSD-2, from monocypher.org; third_party/monocypher/VERSION.txt) for the request
# side's handshake and frame macs (src/retail/rpo_crypto.cpp): RFC 8032 Ed25519 and HMAC-SHA-512 from its optional
# monocypher-ed25519.c, X25519 from monocypher.c.
set(DOA4_MONO ${CMAKE_CURRENT_SOURCE_DIR}/third_party/monocypher)
add_library(monocypher STATIC ${DOA4_MONO}/monocypher.c ${DOA4_MONO}/monocypher-ed25519.c)
target_include_directories(monocypher PUBLIC ${DOA4_MONO})
target_link_libraries(dead_or_alive_4 PRIVATE monocypher glslang::SPIRV glslang MachineIndependent GenericCodeGen OSDependent OGLCompiler spirv_cross_msl)
target_link_libraries(dead_or_alive_4_common PRIVATE monocypher)

# Jukebox audio codec: libopus 1.5.2 (BSD 3-Clause, third_party/opus/VERSION.txt) for compact 96 kbps VBR Ogg Opus
# encoding and sample-accurate streaming playback of imported music tracks.
set(DOA4_OPUS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/opus)
file(GLOB DOA4_OPUS_SRC_C   "${DOA4_OPUS}/src/*.c")
file(GLOB DOA4_OPUS_CELT_C  "${DOA4_OPUS}/celt/*.c")
file(GLOB DOA4_OPUS_SILK_C  "${DOA4_OPUS}/silk/*.c")
file(GLOB DOA4_OPUS_FLOAT_C "${DOA4_OPUS}/silk/float/*.c")
set(DOA4_OPUS_SOURCES ${DOA4_OPUS_SRC_C} ${DOA4_OPUS_CELT_C} ${DOA4_OPUS_SILK_C} ${DOA4_OPUS_FLOAT_C})
set(DOA4_OPUS_DEFS OPUS_BUILD PACKAGE_VERSION="1.5.2" ENABLE_HARDENING DISABLE_DEBUG_FLOAT HAVE_LRINT HAVE_LRINTF)
if(MSVC)
    list(APPEND DOA4_OPUS_DEFS USE_ALLOCA _CRT_SECURE_NO_WARNINGS)
else()
    list(APPEND DOA4_OPUS_DEFS VAR_ARRAYS)
endif()
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64|x64)$" AND NOT (APPLE AND CMAKE_OSX_ARCHITECTURES STREQUAL "arm64"))
    list(APPEND DOA4_OPUS_SOURCES
        ${DOA4_OPUS}/celt/x86/pitch_sse.c
        ${DOA4_OPUS}/celt/x86/pitch_sse2.c
        ${DOA4_OPUS}/celt/x86/vq_sse2.c)
    list(APPEND DOA4_OPUS_DEFS
        OPUS_X86_MAY_HAVE_SSE OPUS_X86_PRESUME_SSE
        OPUS_X86_MAY_HAVE_SSE2 OPUS_X86_PRESUME_SSE2)
endif()
add_library(doa4_opus STATIC ${DOA4_OPUS_SOURCES})
target_include_directories(doa4_opus
    PUBLIC  ${DOA4_OPUS}/include
    PRIVATE ${DOA4_OPUS} ${DOA4_OPUS}/celt ${DOA4_OPUS}/silk ${DOA4_OPUS}/silk/float)
target_compile_definitions(doa4_opus PRIVATE ${DOA4_OPUS_DEFS})
if(MSVC)
    target_compile_options(doa4_opus PRIVATE /w $<$<NOT:$<CONFIG:Debug>>:/O2>)
else()
    target_compile_options(doa4_opus PRIVATE -w $<$<NOT:$<CONFIG:Debug>>:-O2>)
endif()
if(UNIX AND NOT APPLE)
    target_link_libraries(doa4_opus PUBLIC m)
endif()
target_link_libraries(dead_or_alive_4 PRIVATE doa4_opus)
target_link_libraries(dead_or_alive_4_common PRIVATE doa4_opus)

# Costume pack compression: libzstd 1.6.0 (BSD 3-Clause, third_party/zstd/VERSION.txt) for lossless per-character
# deduplicated costume storage (D4SPACK2) with fast on-demand decompression.
set(DOA4_ZSTD ${CMAKE_CURRENT_SOURCE_DIR}/third_party/zstd)
file(GLOB DOA4_ZSTD_COMMON_C     "${DOA4_ZSTD}/common/*.c")
file(GLOB DOA4_ZSTD_COMPRESS_C   "${DOA4_ZSTD}/compress/*.c")
file(GLOB DOA4_ZSTD_DECOMPRESS_C "${DOA4_ZSTD}/decompress/*.c")
add_library(doa4_zstd STATIC ${DOA4_ZSTD_COMMON_C} ${DOA4_ZSTD_COMPRESS_C} ${DOA4_ZSTD_DECOMPRESS_C})
target_include_directories(doa4_zstd
    PUBLIC  ${DOA4_ZSTD}
    PRIVATE ${DOA4_ZSTD}/common)
target_compile_definitions(doa4_zstd PRIVATE ZSTD_DISABLE_ASM ZSTD_LEGACY_SUPPORT=0)
if(MSVC)
    target_compile_options(doa4_zstd PRIVATE /w $<$<NOT:$<CONFIG:Debug>>:/O2>)
else()
    target_compile_options(doa4_zstd PRIVATE -w $<$<NOT:$<CONFIG:Debug>>:-O2>)
endif()
target_link_libraries(dead_or_alive_4 PRIVATE doa4_zstd)
target_link_libraries(dead_or_alive_4_common PRIVATE doa4_zstd)

# v0.12.0 SDK: ImGui is exported by rexbase (IMGUI_API=REX_API) and its headers sit in the SDK include / imgui target.
if(TARGET imgui)
    target_include_directories(dead_or_alive_4 PRIVATE $<TARGET_PROPERTY:imgui,INTERFACE_INCLUDE_DIRECTORIES>)
    target_include_directories(dead_or_alive_4_common PRIVATE $<TARGET_PROPERTY:imgui,INTERFACE_INCLUDE_DIRECTORIES>)
endif()
if(TARGET SDL3::SDL3)
    target_link_libraries(dead_or_alive_4 PRIVATE SDL3::SDL3)
    target_link_libraries(dead_or_alive_4_common PRIVATE SDL3::SDL3)
endif()
set(DOA4_IMGUI_DIR "")
if(REXSDK_DIR)
    set(DOA4_IMGUI_DIR "${REXSDK_DIR}/thirdparty/imgui")
    target_include_directories(dead_or_alive_4 PRIVATE ${CMAKE_BINARY_DIR}/rexglue-sdk/include ${REXSDK_DIR}/thirdparty/tomlplusplus/include ${REXSDK_DIR}/thirdparty/xxHash)
    target_include_directories(dead_or_alive_4_common PRIVATE ${CMAKE_BINARY_DIR}/rexglue-sdk/include ${REXSDK_DIR}/thirdparty/tomlplusplus/include ${REXSDK_DIR}/thirdparty/xxHash)
else()
    set(DOA4_SDK_THIRDPARTY "" CACHE PATH "Path to rexglue-sdk thirdparty headers (imgui, tomlplusplus, xxHash)")
    if(DOA4_SDK_THIRDPARTY)
        set(DOA4_IMGUI_DIR "${DOA4_SDK_THIRDPARTY}/imgui")
        target_include_directories(dead_or_alive_4 PRIVATE ${DOA4_SDK_THIRDPARTY}/tomlplusplus/include ${DOA4_SDK_THIRDPARTY}/xxHash)
        target_include_directories(dead_or_alive_4_common PRIVATE ${DOA4_SDK_THIRDPARTY}/tomlplusplus/include ${DOA4_SDK_THIRDPARTY}/xxHash)
    endif()
endif()
set(DOA4_IMGUI_SDLGPU3_SRC "${DOA4_IMGUI_DIR}/backends/imgui_impl_sdlgpu3.cpp")
if(NOT DOA4_IMGUI_DIR OR NOT EXISTS "${DOA4_IMGUI_SDLGPU3_SRC}")
    message(FATAL_ERROR "imgui_impl_sdlgpu3.cpp not found (looked in '${DOA4_IMGUI_SDLGPU3_SRC}'). Set REXSDK_DIR or DOA4_SDK_THIRDPARTY to the rexglue-sdk thirdparty directory containing imgui/backends/imgui_impl_sdlgpu3.cpp.")
endif()
target_sources(dead_or_alive_4_common PRIVATE "${DOA4_IMGUI_SDLGPU3_SRC}")
set_source_files_properties("${DOA4_IMGUI_SDLGPU3_SRC}" src/render/doa4_native_driver.cpp
    PROPERTIES COMPILE_DEFINITIONS "IMGUI_IMPL_API=")
set_source_files_properties("${DOA4_IMGUI_SDLGPU3_SRC}" PROPERTIES COMPILE_OPTIONS "-w")
target_include_directories(dead_or_alive_4 PRIVATE "${DOA4_IMGUI_DIR}" "${DOA4_IMGUI_DIR}/backends")
target_include_directories(dead_or_alive_4_common PRIVATE "${DOA4_IMGUI_DIR}" "${DOA4_IMGUI_DIR}/backends")
# Netplay (spec section 4, FMA row): no floating-point contraction anywhere in the recompiled or host targets, and
# disable math-errno so recompiled scalar fsqrt/fsqrts emit inline hardware sqrtsd.
if(NOT TARGET dead_or_alive_4_recompiled)
    message(FATAL_ERROR "dead_or_alive_4_recompiled missing (run codegen before configure)")
endif()
target_compile_options(dead_or_alive_4_recompiled PRIVATE -ffp-contract=off -fno-math-errno -fno-strict-aliasing)
if(WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    # Zero DOA4 recompiled functions use REX_SEH_TRY; disable async EH on the recompiled TU so Clang can freely
    # optimize/hoist/vectorize guest memory accesses.
    target_compile_options(dead_or_alive_4_recompiled PRIVATE -fno-async-exceptions)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND NOT APPLE)
    # ThinLTO on recompiled guest code lets PGO inline unhooked __imp__sub_82* functions across all 168 TUs while
    # keeping them inside the rexguest section (host TUs stay out of LTO so host frames never absorb rexguest code).
    target_compile_options(dead_or_alive_4_recompiled PRIVATE $<$<NOT:$<CONFIG:Debug>>:-flto=thin>)
    set(DOA4_LTO_CACHE_DIR "${CMAKE_BINARY_DIR}/lto_cache" CACHE PATH "ThinLTO cache directory")
    if(WIN32)
        target_link_options(dead_or_alive_4 PRIVATE $<$<NOT:$<CONFIG:Debug>>:-Wl,/opt:lldltojobs=4 -Wl,/lldltocache:${DOA4_LTO_CACHE_DIR}>)
    else()
        target_link_options(dead_or_alive_4 PRIVATE $<$<NOT:$<CONFIG:Debug>>:-flto=thin -Wl,--thinlto-jobs=4 -Wl,--thinlto-cache-dir=${DOA4_LTO_CACHE_DIR}>)
    endif()
endif()
target_precompile_headers(
    dead_or_alive_4_recompiled PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/rx12_dot_product.h"
)
target_compile_options(dead_or_alive_4_common PRIVATE -ffp-contract=off -fno-math-errno -fno-strict-aliasing)
target_compile_options(dead_or_alive_4 PRIVATE -ffp-contract=off -fno-math-errno -fno-strict-aliasing)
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
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64|x64)$" AND NOT (APPLE AND CMAKE_OSX_ARCHITECTURES STREQUAL "arm64"))
    list(PREPEND DOA4_SUITCONV_COMPILE_OPTIONS -mno-fma)
endif()
set_source_files_properties(${DOA4_SUITCONV_SOURCES} PROPERTIES
    COMPILE_OPTIONS "${DOA4_SUITCONV_COMPILE_OPTIONS}")
# Native cloth collision and worker morph blending: bit-equal to the recompiled functions, so they get the converter's floating-point options too.
set_source_files_properties(src/doa4_cloth_native_hooks.cpp src/doa4_worker_native_hooks.cpp src/doa4_hot_native_hooks.cpp PROPERTIES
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

# ---- rollback target guard (begin) ----
option(DOA4_ROLLBACK_TARGET "Also build dead_or_alive_4_rb, the rollback exe (deprecated on Windows: dead_or_alive_4 includes rollback)" OFF)
# Unified rollback executable: on Windows, dead_or_alive_4.exe includes rollback netcode directly.
# ---- rollback target guard (end) ----
if(DOA4_ROLLBACK_TARGET AND WIN32)
    message(STATUS "DOA4_ROLLBACK_TARGET=ON: Windows dead_or_alive_4 already includes rollback (single unified exe)")
endif()
