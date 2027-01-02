#!/bin/bash
# Launch the experimental native ARM64/Metal build with an isolated save directory.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
preset=mac-arm64-metal
# Older shortcuts pass --online. Both modes now use the same executable.
case "${1:-}" in
  --online) shift ;;
  --offline)
    shift
    export DOA4_RP=off
    unset DOA4_NP DOA4_NP_HANDOFF DOA4_NP_AFTER_SESSION
    ;;
esac
# Optional immutable runtime for local A/B benchmarking.
build="${DOA4_MAC_BUILD_DIR:-$root/out/build/$preset}"
game="${DOA4_GAME_DATA:-$root/out/game-data/DOA4}"
user_data="${DOA4_USER_DATA:-$root/out/macos-user-data}"
if [[ ! -x "$build/dead_or_alive_4" ]]; then
  echo "Missing build. Run cmake --preset $preset and cmake --build --preset $preset first." >&2
  exit 1
fi
# Assemble both scaled scene strips from the current swap.
# Average both samples and assemble the scene in the same compute pass.
export XE_METAL_DOA4_4K_MSAA_RESOLVE="${XE_METAL_DOA4_4K_MSAA_RESOLVE:-1}"
# Pack the selected 2x scene color directly into tiled guest memory.
export XE_METAL_DOA4_4K_HALF_PAIR="${XE_METAL_DOA4_4K_HALF_PAIR:-1}"
export XE_METAL_DOA4_4K_REUSE_STRIP="${XE_METAL_DOA4_4K_REUSE_STRIP:-1}"
export XE_METAL_DOA4_4K_PAIR_PACK="${XE_METAL_DOA4_4K_PAIR_PACK:-1}"
# Only fuse known ordinary 3x columns. Keep the high pair on separate blits.
export XE_METAL_DOA4_4K_FUSE_SCENE="${XE_METAL_DOA4_4K_FUSE_SCENE:-1}"
export XE_METAL_DOA4_DUAL_SCENE="${XE_METAL_DOA4_DUAL_SCENE:-0}"
export XE_METAL_SCENE_STRIPS="${XE_METAL_SCENE_STRIPS:-1}"
# Use guest writebacks for the aliased 320-wide effects only.
export XE_METAL_GUEST_REDUCTIONS="${XE_METAL_GUEST_REDUCTIONS:-1}"
# At 3x submit maps between passes and use paired direct gamma.
export XE_METAL_DOA4_4K="${XE_METAL_DOA4_4K:-1}"
export XE_METAL_DOA4_4K_BOUNDARY="${XE_METAL_DOA4_4K_BOUNDARY:-1}"
# Start long first strips when the GPU has completed the effect maps.
export XE_METAL_DOA4_4K_OVERLAP="${XE_METAL_DOA4_4K_OVERLAP:-1}"
# Overlap the first 4K scene batch on stages without an effect map kickoff.
export XE_METAL_DOA4_4K_SCENE_LEAD="${XE_METAL_DOA4_4K_SCENE_LEAD:-1}"
# Queue one scene batch behind the last effect map on repeatedly late frames.
export XE_METAL_DOA4_4K_QUEUE_SCENE="${XE_METAL_DOA4_4K_QUEUE_SCENE:-1}"
# Optional strip scheduling experiments. Both slowed the 4K combat test.
export XE_METAL_DOA4_4K_LATE_STRIP="${XE_METAL_DOA4_4K_LATE_STRIP:-0}"
export XE_METAL_DOA4_4K_MAP_PAIR="${XE_METAL_DOA4_4K_MAP_PAIR:-0}"
# Let long scenes move the split later if the GPU stalls after it.
export XE_METAL_DOA4_4K_WIDE_BALANCE="${XE_METAL_DOA4_4K_WIDE_BALANCE:-1}"
# Start earlier after sustained late frames, using existing swap timestamps.
# Balance idle gaps around the existing first scene submission on late frames.
export XE_METAL_DOA4_4K_BALANCE="${XE_METAL_DOA4_4K_BALANCE:-1}"
export XE_METAL_DOA4_4K_ADAPTIVE="${XE_METAL_DOA4_4K_ADAPTIVE:-1}"
# The experimental single pass requires LIGHT_STATS=0 as well.
export XE_METAL_DOA4_DIRECT_GAMMA="${XE_METAL_DOA4_DIRECT_GAMMA:-0}"
export XE_METAL_FUSE_PRESENT="${XE_METAL_FUSE_PRESENT:-0}"
# Keep cache diagnostics and aggregate frame times without per-frame GPU readback.
export XE_METAL_LIGHT_STATS="${XE_METAL_LIGHT_STATS:-0}"
export XE_METAL_DOA4_FAST_A0A="${XE_METAL_DOA4_FAST_A0A:-1}"
# Keep the pending scaled scene when the adjacent allocation shares its last page.
export XE_METAL_DOA4_SCENE_TAIL="${XE_METAL_DOA4_SCENE_TAIL:-1}"
# Leave the experimental brightness filter off.
export XE_METAL_DOA4_LIGHT_GUARD="${XE_METAL_DOA4_LIGHT_GUARD:-0}"
if [[ "$XE_METAL_FUSE_PRESENT" == 1 ]]; then
  export XE_METAL_LIGHT_STATS=0
fi
export XE_METAL_RGBA8_STRIP="${XE_METAL_RGBA8_STRIP:-1}"
# Restrict render-only color storage to 3x scene strips by default.
export XE_METAL_DOA4_4K_STRIPS="${XE_METAL_DOA4_4K_STRIPS:-1}"
export XE_METAL_RT_COMPRESSIBLE="${XE_METAL_RT_COMPRESSIBLE:-0}"
export XE_METAL_POINT_VS="${XE_METAL_POINT_VS:-0}"
# Preserve offscreen color maps at native scale.
export XE_METAL_KEEP_SQUARE_MAPS="${XE_METAL_KEEP_SQUARE_MAPS:-1}"
export XE_METAL_MAP_TRACE="${XE_METAL_MAP_TRACE:-0}"
export XE_METAL_WATER_PROJECTION="${XE_METAL_WATER_PROJECTION:-1}"
export XE_METAL_WATER_SAMPLING="${XE_METAL_WATER_SAMPLING:-1}"
export XE_METAL_WATER_TRACE="${XE_METAL_WATER_TRACE:-0}"
export XE_METAL_WATER_PREVIEW="${XE_METAL_WATER_PREVIEW-$build/water-reflection.ppm}"
# Use native color clears only for strips with independently backed padding.
export XE_METAL_DOA4_4K_STRIP_LOAD="${XE_METAL_DOA4_4K_STRIP_LOAD:-1}"
# Overwrite complete 3x tile spans without first copying discarded pixels.
export XE_METAL_DOA4_4K_CLEAR="${XE_METAL_DOA4_4K_CLEAR:-1}"
# Full 2x strips cover 720 tiles. Preserve all 16 padding tiles separately.
export XE_METAL_DOA4_4K_MSAA_CLEAR="${XE_METAL_DOA4_4K_MSAA_CLEAR:-1}"
# Save only the 2x color padding when it prevents a native full clear.
export XE_METAL_DOA4_4K_SAVE_PADDING="${XE_METAL_DOA4_4K_SAVE_PADDING:-1}"
# Keep the extra copy only when matched combat frames benefit from it.
export XE_METAL_DOA4_4K_TUNE_PADDING="${XE_METAL_DOA4_4K_TUNE_PADDING:-1}"
# Pack 3x scene depth directly from its verified owner when the bridge is off.
export XE_METAL_DOA4_4K_DIRECT_DEPTH="${XE_METAL_DOA4_4K_DIRECT_DEPTH:-1}"
# Read the selected guest sample directly from eligible 2x depth strips.
export XE_METAL_DOA4_4K_MSAA_DEPTH="${XE_METAL_DOA4_4K_MSAA_DEPTH:-1}"
# Decode the tiled guest depth buffer, including both 640-wide strips.
export XE_METAL_DEPTH_BRIDGE="${XE_METAL_DEPTH_BRIDGE:-0}"
# Record aggregate GPU timings alongside the existing 128-frame stats.
export XE_METAL_PRESENT_TIMING="${XE_METAL_PRESENT_TIMING:-1}"
export XE_METAL_GPU_BUSY="${XE_METAL_GPU_BUSY:-1}"
# Start GPU work before the end of a frame. The imported renderer defaults
# to one large submission for DOA4, which prevents most CPU/GPU overlap
# even though it uses asynchronous Metal submissions. Split at existing
# resolve boundaries only (no additional render pass breaks or skipped waits).
# Retain environment overrides for A/B profiling and other Macs.
# Avoid a second full-resolution scaling pass on Retina displays.
export XE_METAL_PRESENT_METALFX="${XE_METAL_PRESENT_METALFX:-0}"
# Copy independent, completed results during the final GPU wait.
# Try two workers if four fail the speed or tail latency checks.
export XE_METAL_DOA4_4K_TUNE_COPY="${XE_METAL_DOA4_4K_TUNE_COPY:-1}"
# Optional staged copies found no eligible batches during Alpha-152 combat.
export XE_METAL_DOA4_STAGED_PUBLICATION="${XE_METAL_DOA4_STAGED_PUBLICATION:-0}"
export XE_METAL_DOA4_OVERLAP_PUBLICATION="${XE_METAL_DOA4_OVERLAP_PUBLICATION:-1}"
# Specialize known pixel texture signs and omit unused bias/gamma switches.
export XE_METAL_DOA4_PLAIN_FETCH="${XE_METAL_DOA4_PLAIN_FETCH:-1}"
# Omit neutral integer factors and zero texture exponents on known slots.
export XE_METAL_DOA4_FETCH_SCALE="${XE_METAL_DOA4_FETCH_SCALE:-1}"
# Keep coarse gradients without scaling them by one at zero bias.
export XE_METAL_DOA4_ZERO_LOD_BIAS="${XE_METAL_DOA4_ZERO_LOD_BIAS:-1}"
# Use a single read path for non-exporting 3x vertex shaders.
export XE_METAL_DOA4_VERTEX_SRV="${XE_METAL_DOA4_VERTEX_SRV:-1}"
# Bake the actual vertex stream byte orders into 3x shader variants.
export XE_METAL_DOA4_VERTEX_ORDERS="${XE_METAL_DOA4_VERTEX_ORDERS:-1}"
# Publish exact GPU-current tiled spans through a bounded layout cache.
export XE_METAL_CACHED_TILED_PUBLISH="${XE_METAL_CACHED_TILED_PUBLISH:-1}"
# Prove neutral vertex-index range operations per draw, and use the existing
# CPU-normalized index upload where the shader previously repeated byte swaps.
export XE_METAL_DOA4_VERTEX_RANGE="${XE_METAL_DOA4_VERTEX_RANGE:-1}"
export XE_METAL_DOA4_CPU_INDEX="${XE_METAL_DOA4_CPU_INDEX:-1}"
# Replace the two per-vertex index byte order switches on Apple GPUs.
export XE_METAL_DOA4_INDEX_SELECT="${XE_METAL_DOA4_INDEX_SELECT:-1}"
# Select vertex byte order without switch blocks in each fetch.
export XE_METAL_DOA4_VERTEX_SELECT="${XE_METAL_DOA4_VERTEX_SELECT:-1}"
# Resolve live textures, then deduplicate identical 3x descriptor uploads.
export XE_METAL_DOA4_MATERIALS="${XE_METAL_DOA4_MATERIALS:-1}"
# Keep two exact descriptor tables per bucket in the current submission.
export XE_METAL_DOA4_TABLE_PAIRS="${XE_METAL_DOA4_TABLE_PAIRS:-1}"
# Reserve the per-draw shader constants together when they fit contiguously.
export XE_METAL_DOA4_BATCH_CONSTANTS="${XE_METAL_DOA4_BATCH_CONSTANTS:-1}"
# Batch short 320/1280-wide post passes without changing the scene splits.
export XE_METAL_DOA4_BATCH_POST="${XE_METAL_DOA4_BATCH_POST:-1}"
# Reduce timer overshoot on the guest VSync thread without busy-waiting.
export XE_METAL_DOA4_VBLANK_SLEEP="${XE_METAL_DOA4_VBLANK_SLEEP:-1}"
# Heavy combat consistently favored batching and a separate scene strip.
# Compare a second scene submission only on sustained heavy frames.
export XE_METAL_DOA4_4K_COMPACT_STRIP="${XE_METAL_DOA4_4K_COMPACT_STRIP:-1}"
export XE_METAL_DOA4_4K_SECOND_STRIP="${XE_METAL_DOA4_4K_SECOND_STRIP:-1}"
# Allow the timing feedback to move the split beyond 288 draws.
export XE_METAL_DOA4_4K_LONG_STRIP="${XE_METAL_DOA4_4K_LONG_STRIP:-1}"
export XE_METAL_DOA4_4K_MAP_LEAD="${XE_METAL_DOA4_4K_MAP_LEAD:-0}"
# Compare early and batched effect passes on similar heavy 3x frames.
export XE_METAL_DOA4_4K_TUNE_MAPS="${XE_METAL_DOA4_4K_TUNE_MAPS:-0}"
# Compare a single render pass with the optional early strip submission.
export XE_METAL_DOA4_4K_TUNE_STRIP="${XE_METAL_DOA4_4K_TUNE_STRIP:-0}"
# Group small maps with the start of the scaled scene.
export XE_METAL_DOA4_BATCH_MAPS="${XE_METAL_DOA4_BATCH_MAPS:-1}"
export XE_METAL_RESOLVE_COMMIT_MIN_BYTES="${XE_METAL_RESOLVE_COMMIT_MIN_BYTES:-262144}"
export XE_METAL_RESOLVE_COMMIT_MIN_DRAWS="${XE_METAL_RESOLVE_COMMIT_MIN_DRAWS:-128}"
# Bake proven power-of-two texture offsets without divisions.
export XE_METAL_DOA4_POT_FETCH_OFFSETS="${XE_METAL_DOA4_POT_FETCH_OFFSETS:-1}"
# Directly load native single-level GPU-written B5G6R5 textures.
export XE_METAL_DOA4_565_DIRECT_LOAD="${XE_METAL_DOA4_565_DIRECT_LOAD:-1}"
# Materialize exact uniform native-depth prefixes in hardware.
export XE_METAL_DOA4_NATIVE_DEPTH_MATERIALIZE="${XE_METAL_DOA4_NATIVE_DEPTH_MATERIALIZE:-1}"
# Keep independent tile padding in native RGBA8 saves.
export XE_METAL_DOA4_1X_SAVE_PADDING="${XE_METAL_DOA4_1X_SAVE_PADDING:-1}"
# Tested Metal redesign profile, enabled by default for the Mac launcher.
# Set DOA4_MAC_REDESIGN_PERF=0 to compare the previous renderer; individual
# exact-route flags may still be overridden. Rejected experiments stay off.
if [[ "${DOA4_MAC_REDESIGN_PERF:-1}" == 1 ]]; then
  export DOA4_MAC_4K_PERF="${DOA4_MAC_4K_PERF:-1}"
  export DOA4_MAC_TAG_PERF="${DOA4_MAC_TAG_PERF:-1}"
  export XE_METAL_ENCODER_STATUS="${XE_METAL_ENCODER_STATUS:-0}"
  export XE_METAL_DOA4_OMIT_565_SNAPSHOT="${XE_METAL_DOA4_OMIT_565_SNAPSHOT:-1}"
  export XE_METAL_DOA4_OMIT_565_NO_FORWARD="${XE_METAL_DOA4_OMIT_565_NO_FORWARD:-1}"
  export XE_METAL_DOA4_COMPONENT_STAGED_PUBLICATION="${XE_METAL_DOA4_COMPONENT_STAGED_PUBLICATION:-1}"
  export XE_METAL_DOA4_DEPTH_REPEAT_DEDUP="${XE_METAL_DOA4_DEPTH_REPEAT_DEDUP:-1}"
  export XE_METAL_DOA4_BATCH_565_RESOLVES="${XE_METAL_DOA4_BATCH_565_RESOLVES:-4}"
  export XE_METAL_DOA4_MAP_LOD0="${XE_METAL_DOA4_MAP_LOD0:-1}"
  export XE_METAL_DOA4_POST_LOD0="${XE_METAL_DOA4_POST_LOD0:-1}"
  export XE_METAL_DOA4_POST_LEFT_PAIR_COMMIT="${XE_METAL_DOA4_POST_LEFT_PAIR_COMMIT:-1}"
  export XE_METAL_DOA4_POST_LEFT_PAIR_HIGH="${XE_METAL_DOA4_POST_LEFT_PAIR_HIGH:-1}"
  export XE_METAL_DOA4_RGBA8_FORWARD_EXACT_256="${XE_METAL_DOA4_RGBA8_FORWARD_EXACT_256:-1}"
  export XE_METAL_DOA4_DEFER_SCENE_COLOR_CLEAR="${XE_METAL_DOA4_DEFER_SCENE_COLOR_CLEAR:-1}"
  export XE_METAL_DOA4_4K_UNMAPPED_LEAD_DRAWS="${XE_METAL_DOA4_4K_UNMAPPED_LEAD_DRAWS:-96}"
  export XE_METAL_ENCODE_SPINS="${XE_METAL_ENCODE_SPINS:-16384}"
  export XE_METAL_ENCODE_PUBLISH_BYTES="${XE_METAL_ENCODE_PUBLISH_BYTES:-1024}"
fi
# Tested second-generation tile authority profile is enabled by default on
# Mac. Set DOA4_MAC_TILE_AUTHORITY_PERF=0 for the earlier redesign; the old
# DOA4_MAC_REDESIGN_PERF=0 comparison also disables this group by default.
# Individual overrides remain available; no graphics settings are changed.
if [[ "${DOA4_MAC_TILE_AUTHORITY_PERF:-${DOA4_MAC_REDESIGN_PERF:-1}}" == 1 ]]; then
  export XE_METAL_DOA4_FUSE_NATIVE_SCENE_CLEAR_LOAD="${XE_METAL_DOA4_FUSE_NATIVE_SCENE_CLEAR_LOAD:-1}"
  export XE_METAL_DOA4_FUSED_RGBA8_FORWARD="${XE_METAL_DOA4_FUSED_RGBA8_FORWARD:-1}"
  export XE_METAL_DOA4_POST_LOD0_MIX_BIAS48="${XE_METAL_DOA4_POST_LOD0_MIX_BIAS48:-1}"
  export XE_METAL_DOA4_MULTI_WAVE_PUBLICATION="${XE_METAL_DOA4_MULTI_WAVE_PUBLICATION:-1}"
  export XE_METAL_DOA4_FUSE_NATIVE_SCENE_DEPTH_PREFIX="${XE_METAL_DOA4_FUSE_NATIVE_SCENE_DEPTH_PREFIX:-1}"
  export XE_METAL_DOA4_FAST_PACKED_565="${XE_METAL_DOA4_FAST_PACKED_565:-1}"
  export XE_METAL_DOA4_FUSED_MSAA_SCENE="${XE_METAL_DOA4_FUSED_MSAA_SCENE:-1}"
  export XE_METAL_DOA4_4K_LOCK_PROVEN_SECOND="${XE_METAL_DOA4_4K_LOCK_PROVEN_SECOND:-1}"
  export XE_METAL_DOA4_4K_SEED_HEAVY_SECOND="${XE_METAL_DOA4_4K_SEED_HEAVY_SECOND:-1}"
  export XE_METAL_DOA4_SMALL_MAP_HANDOFF="${XE_METAL_DOA4_SMALL_MAP_HANDOFF:-1}"
  export XE_METAL_DOA4_SMALL_MAP_FUSED="${XE_METAL_DOA4_SMALL_MAP_FUSED:-1}"
  export XE_METAL_DOA4_GAMMA_LUT8="${XE_METAL_DOA4_GAMMA_LUT8:-1}"
  export XE_METAL_DOA4_VERTEX_BOOL="${XE_METAL_DOA4_VERTEX_BOOL:-1}"
  export XE_METAL_DOA4_VERTEX_BOOL_FAST="${XE_METAL_DOA4_VERTEX_BOOL_FAST:-1}"
  export XE_METAL_DOA4_EARLY_GAMMA="${XE_METAL_DOA4_EARLY_GAMMA:-1}"
fi
# Exact tag-stability profile, enabled with the tile-authority renderer.
# It changes only submission boundaries, shader specialization and redundant
# ordered dependency checks; render resolution and MSAA are untouched.
# Disable independently when comparing the previous renderer.
if [[ "${DOA4_MAC_TAG_STABILITY_PERF:-${DOA4_MAC_TILE_AUTHORITY_PERF:-${DOA4_MAC_REDESIGN_PERF:-1}}}" == 1 ]]; then
  export XE_METAL_DOA4_4K_MAP_STALL_LEAD="${XE_METAL_DOA4_4K_MAP_STALL_LEAD:-1}"
  export XE_METAL_DOA4_4K_MAP_STALL_LIVE="${XE_METAL_DOA4_4K_MAP_STALL_LIVE:-1}"
  export XE_METAL_DOA4_4K_MAP_STALL_RIGHT="${XE_METAL_DOA4_4K_MAP_STALL_RIGHT:-1}"
  export XE_METAL_DOA4_VERTEX_BOOL_LATE_VARIANTS="${XE_METAL_DOA4_VERTEX_BOOL_LATE_VARIANTS:-1}"
  export XE_METAL_DOA4_ORDERED_TEX_DEP_MEMO="${XE_METAL_DOA4_ORDERED_TEX_DEP_MEMO:-1}"
  export XE_METAL_DOA4_4K_SEED_REGULAR_CONTINUE="${XE_METAL_DOA4_4K_SEED_REGULAR_CONTINUE:-1}"
fi
# Optional development profile for reproducing the native-4K performance
# experiments. These do not change render resolution, MSAA, or game settings.
# Individual XE_* overrides remain available. The default redesign profile
# above enables this established 4K profile unless explicitly overridden.
if [[ "${DOA4_MAC_4K_PERF:-0}" == 1 ]]; then
  export XE_METAL_DOA4_STRUCTURED_CF="${XE_METAL_DOA4_STRUCTURED_CF:-1}"
  export XE_METAL_DOA4_SCALED_RESOLVE_FORWARD="${XE_METAL_DOA4_SCALED_RESOLVE_FORWARD:-1}"
  export XE_METAL_DOA4_565_RESOLVE_FORWARD="${XE_METAL_DOA4_565_RESOLVE_FORWARD:-1}"
  export XE_METAL_DOA4_DEFER_DEPTH_CLEAR="${XE_METAL_DOA4_DEFER_DEPTH_CLEAR:-1}"
  export XE_METAL_DOA4_SNAPSHOT_INIT="${XE_METAL_DOA4_SNAPSHOT_INIT:-1}"
  export XE_METAL_DOA4_IDENTITY_OUTPUT="${XE_METAL_DOA4_IDENTITY_OUTPUT:-1}"
  export XE_METAL_DOA4_SKIP_DEAD_ATTACHMENT_LOAD="${XE_METAL_DOA4_SKIP_DEAD_ATTACHMENT_LOAD:-1}"
  export XE_METAL_DOA4_DEAD_LOAD_DONTCARE="${XE_METAL_DOA4_DEAD_LOAD_DONTCARE:-1}"
  export XE_METAL_DOA4_EFFECT_COMPRESS="${XE_METAL_DOA4_EFFECT_COMPRESS:-1}"
  export XE_METAL_PRESENT_1TO1="${XE_METAL_PRESENT_1TO1:-1}"
fi
# Experimental native-4K MSAA tag profile. These proof-gated optimizations
# were exercised in the Crash Club CPU Alpha mirror; no graphics settings
# are changed. Enable together with DOA4_MAC_4K_PERF=1.
if [[ "${DOA4_MAC_4K_PERF:-0}" == 1 && "${DOA4_MAC_TAG_PERF:-0}" == 1 ]]; then
  export XE_METAL_DOA4_SCALED_RESOLVE_SUPERSET="${XE_METAL_DOA4_SCALED_RESOLVE_SUPERSET:-1}"
  export XE_METAL_DOA4_565_FORWARD_EXACT_RANGE="${XE_METAL_DOA4_565_FORWARD_EXACT_RANGE:-1}"
  export XE_METAL_DOA4_MSAA_NATIVE_DEPTH_MATERIALIZE="${XE_METAL_DOA4_MSAA_NATIVE_DEPTH_MATERIALIZE:-1}"
  export XE_METAL_DOA4_DEFER_MSAA_DEPTH_CLEAR="${XE_METAL_DOA4_DEFER_MSAA_DEPTH_CLEAR:-1}"
  export XE_METAL_DOA4_STATIC_ALPHA_NOMASK="${XE_METAL_DOA4_STATIC_ALPHA_NOMASK:-1}"
  export XE_METAL_DOA4_VECTOR_DOT="${XE_METAL_DOA4_VECTOR_DOT:-1}"
  export XE_METAL_DOA4_CHEAP_ROUTE="${XE_METAL_DOA4_CHEAP_ROUTE:-1}"
  export XE_METAL_DOA4_STATIC_UNSCALED_FETCH="${XE_METAL_DOA4_STATIC_UNSCALED_FETCH:-1}"
fi
mkdir -p "$user_data"
cd "$build"
# On Apple Silicon, CoreAudio may report a six-channel built-in speaker
# device without a discrete 5.1 speaker layout. Default to a proper stereo
# downmix; allow explicit opt-in to automatic/surround output for HDMI users.
args=(--gpu.driver=doa4_native "--apu.speakers=${DOA4_MAC_SPEAKERS:-stereo}" "--user_data_root=$user_data")
if [[ -f "$game/default.xex" ]]; then
  args+=("--game_data_root=$game")
fi
exec ./dead_or_alive_4 "${args[@]}" "$@"
