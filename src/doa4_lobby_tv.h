// DOA Online Avatar Lobby TV 60 fps single-frame capture (sub_823EAE20 + sub_824F4E90).
//
// Retail DOA4 drives the lobby TV render-to-texture through the transition object at
// 0x82E76218 (scene_StepTransitionTargets 0x824F4CE8, scene_StepTransition 0x824F4E90):
//   +0x00 state      (0 idle, 1 active, 2 create RTs, 3 release RTs)
//   +0x04 phase      (retail sets 3 -> alternates 3 <-> 4 at 30 fps; our sub_823EAE20 hook
//                     switches it to 1 for 60 fps single-frame capture)
//   +0x10 tex0       (front/back TV texture pointer 0)
//   +0x14 tex1       (front/back TV texture pointer 1)
//   +0x28 idle_skip  (optional extra idle frames between captures; 0 for 60 fps)
//   +0x2C countdown  (remaining idle frames in phase 0/2/5)
//
// Retail's unused `case 1` in sub_824F4E90 (0x824F4F40) has a bug: after stage_CallObjectVfunc18
// (sub_82566B80) it calls sub_824F0F00 (gfx_BeginFrameTilingAndClearDrawLists -> D3DDevice_BeginTiling)
// while the TV RT is bound, and then calls sub_824F0F00 a SECOND time at the end for the main
// lobby scene with no EndTiling in between. The first BeginTiling defers the TV draws + Resolve
// into tiling chunks; the second BeginTiling overwrites dev[0xD38..0xD41] (gfx_SaveTilingCommandState)
// and discards the entire TV pass (solid black TV while fight audio plays), leaking the TV RT
// refcount and orphaning tiling command chunks/fences (freezing Main XThread on DOA2U fights).
//
// Fix: when state == 1, phase == 1, and both TV textures exist, run retail case 3's TV pre-pass +
// scene_TransitionCommitFrame followed immediately by retail case 4's TV draw +
// scene_TransitionCaptureFrame in the same frame, calling sub_824F0F00 ONCE at the end for the
// main lobby scene. Purely local/visual; no online state touched.

#pragma once

#include <cstdint>

namespace doa4::lobby_tv {

inline constexpr uint32_t kSpectatorModeAddr = 0x830318FBu;
inline constexpr uint32_t kTvObjAddr = 0x82E76218u;
inline constexpr uint32_t kStateOffset = 0x00u;
inline constexpr uint32_t kPhaseOffset = 0x04u;
inline constexpr uint32_t kTex0Offset = 0x10u;
inline constexpr uint32_t kTex1Offset = 0x14u;
inline constexpr uint32_t kIdleSkipOffset = 0x28u;
inline constexpr uint32_t kCountdownOffset = 0x2Cu;

inline constexpr uint32_t kTvStateAddr = kTvObjAddr + kStateOffset;
inline constexpr uint32_t kTvPhaseAddr = kTvObjAddr + kPhaseOffset;
inline constexpr uint32_t kTvIdleSkipAddr = kTvObjAddr + kIdleSkipOffset;

// Return address retail case 1 passes to sub_82566920 (stage_StepObjectAndQueueRender),
// preserved so np_det_workers's stage-wait site logging sees the expected retail call site.
inline constexpr uint32_t kStageUpdateReturnAddr = 0x824F4F5Cu;

inline constexpr bool ShouldEnableSingleFrameMode(uint8_t spectator_mode, uint32_t state,
                                                  uint32_t phase) noexcept {
  return spectator_mode == 2u && state == 2u && phase == 3u;
}

inline constexpr bool ShouldRunFixedSingleFramePass(uint32_t state, uint32_t phase, uint32_t tex0,
                                                    uint32_t tex1) noexcept {
  return state == 1u && phase == 1u && tex0 != 0u && tex1 != 0u;
}

// Runs the corrected single-frame TV pass (retail case 3 pre-pass + retail case 4 draw/resolve)
// and invokes BeginFrameTilingAndClearDrawLists exactly once, at the end, for the main lobby scene.
template <typename Callbacks>
void RunSingleFrameTvPass(Callbacks& cb, int32_t idle_skip) {
  // Pre-pass (retail case 3 TV half): bind TV RT, clear, run stage vfunc18, commit draw-list
  // and frame-arena watermarks and restore default RT/viewport.
  cb.setup_viewport();
  cb.clear_target();
  cb.stage_vfunc18();
  cb.commit_frame();

  // Main TV draw + resolve (retail case 4 TV half): re-bind TV RT/viewport (stage vfunc18 may
  // have switched RTs for shadow/reflection maps), clear, draw stage/fighters/fx directly into
  // the TV RT (no BeginTiling active), flush, and D3DDevice_Resolve into the TV texture.
  cb.setup_viewport();
  cb.clear_target();
  cb.stage_update();
  cb.draw_fighters();
  cb.run_effects();
  cb.flush_draw_lists();
  cb.capture_frame();

  // Lobby banner + single BeginTiling for the main lobby scene (retail case 1/4 epilogue).
  cb.render_split_banner();
  cb.begin_frame_tiling();

  if (idle_skip > 0) {
    cb.schedule_idle_skip(idle_skip);
  }
}

}  // namespace doa4::lobby_tv
