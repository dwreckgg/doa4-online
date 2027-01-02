// Guest D3D9 ring/fence/tiling-replay/draw/resource hooks for the doa4_native graphics driver.
//
// When ActiveNativeDriver() == nullptr (default Xenos path), every hook takes a
// single-branch fast-path passthrough to __imp__sub_* with zero behavioral change.

#include <algorithm>
#include <cstdint>
#include <limits>
#include <mutex>

#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>
#include <rex/savestate.h>

#include "doa4_sdk.h"
#include "render/doa4_native_capture.h"
#include "render/doa4_native_driver.h"
#include "render/doa4_native_sync.h"
#include "rollback/rb_announce.h"

extern "C" {
REX_EXTERN(__imp__sub_82759CE8);
REX_EXTERN(__imp__sub_82759980);
REX_EXTERN(__imp__sub_8275BFB0);
REX_EXTERN(__imp__sub_82761560);
REX_EXTERN(__imp__sub_8274F0C0);
REX_EXTERN(__imp__sub_82758A48);
REX_EXTERN(__imp__sub_82758DB0);
REX_EXTERN(__imp__sub_82750AC8);
REX_EXTERN(__imp__sub_82750FA8);
REX_EXTERN(__imp__sub_82750D68);
REX_EXTERN(__imp__sub_82779F68);
REX_EXTERN(__imp__sub_8278E7C8);
REX_EXTERN(__imp__sub_8278EB70);
REX_EXTERN(__imp__sub_8274FDD8);
REX_EXTERN(__imp__sub_8274C840);
REX_EXTERN(__imp__sub_8274C280);
REX_EXTERN(__imp__sub_82791BD8);
REX_EXTERN(__imp__sub_82535150);
REX_EXTERN(__imp__sub_82453C30);
REX_EXTERN(__imp__sub_8247D360);
REX_EXTERN(__imp__sub_8247D6F8);
REX_EXTERN(__imp__sub_8247E0A8);
REX_EXTERN(__imp__sub_82474170);
REX_EXTERN(__imp__sub_82470E68);
REX_EXTERN(__imp__sub_824595F8);
REX_EXTERN(__imp__sub_82456B50);
REX_EXTERN(__imp__sub_82456ED8);
#if !defined(DOA4_ROLLBACK)
REX_EXTERN(__imp__sub_82451F20);
REX_EXTERN(__imp__sub_824524A8);
REX_EXTERN(__imp__sub_824F0F78);
REX_EXTERN(__imp__sub_82751AF0);
REX_EXTERN(__imp__sub_827517E8);
#endif
}

// gfx_EmitSegmentPointerMemWrites: preserve ring/fence counter bookkeeping in
// __imp__sub_82759CE8, then publish completedFence and completedSegmentPos
// directly so guest fence waits complete without a Xenos command processor.
REX_HOOK_RAW(sub_82759CE8) {
  if (doa4::native_render::ActiveNativeDriver() == nullptr) {
    __imp__sub_82759CE8(ctx, base);
    return;
  }
  const uint32_t dev = ctx.r3.u32;
  if (dev == 0) {
    __imp__sub_82759CE8(ctx, base);
    return;
  }
  const uint32_t fence_block = rex::memory::load_and_swap<uint32_t>(
      rex::memory::GuestPtr(base, dev + doa4::native_render::kDevFenceBlockOffset));
  const uint32_t cur_fence = rex::memory::load_and_swap<uint32_t>(
      rex::memory::GuestPtr(base, dev + doa4::native_render::kDevCurrentFenceOffset));
  const uint32_t ring_wrap = rex::memory::load_and_swap<uint32_t>(
      rex::memory::GuestPtr(base, dev + doa4::native_render::kDevRingWrapCountOffset));
  const uint32_t cmd_ptr = rex::memory::load_and_swap<uint32_t>(
      rex::memory::GuestPtr(base, dev + doa4::native_render::kDevCmdPtrOffset));

  __imp__sub_82759CE8(ctx, base);

  if (fence_block != 0) {
    DOA4_RB_ANNOUNCE(rex::memory::GuestPtr(base, fence_block + doa4::native_render::kFenceCompletedFenceOffset), 8u);
    rex::memory::store_and_swap<uint32_t>(
        rex::memory::GuestPtr(base, fence_block + doa4::native_render::kFenceCompletedFenceOffset), cur_fence);
    rex::memory::store_and_swap<uint32_t>(
        rex::memory::GuestPtr(base, fence_block + doa4::native_render::kFenceCompletedSegmentPosOffset),
        doa4::native_render::ComputeCompletedSegmentPos(ring_wrap, cmd_ptr));
  }
}

// gfx_EmitIndirectBufferPacket: skip primary ring writes, CP_RB_WPTR MMIO pokes,
// and PM4 submission when doa4_native is active.
REX_HOOK_RAW(sub_82759980) {
  if (doa4::native_render::ActiveNativeDriver() == nullptr) {
    __imp__sub_82759980(ctx, base);
    return;
  }
}

namespace {

bool IsGuestRangeReadable(const uint8_t* base, uint32_t guest_addr, size_t byte_len) noexcept {
  if (base == nullptr || guest_addr == 0u || byte_len == 0u) {
    return false;
  }
  if (guest_addr >
      std::numeric_limits<uint32_t>::max() - static_cast<uint32_t>(byte_len - 1u)) {
    return false;
  }
  uint8_t* const non_const_base = const_cast<uint8_t*>(base);
  const uint8_t* const start = rex::memory::GuestPtr<const uint8_t*>(non_const_base, guest_addr);
  const uint8_t* const end_last = rex::memory::GuestPtr<const uint8_t*>(
      non_const_base, guest_addr + static_cast<uint32_t>(byte_len - 1u));
  // Reject ranges crossing a guest virtual/physical host-offset boundary.
  const uintptr_t start_addr = reinterpret_cast<uintptr_t>(start);
  const uintptr_t end_last_addr = reinterpret_cast<uintptr_t>(end_last);
  if (end_last_addr < start_addr ||
      static_cast<size_t>(end_last_addr - start_addr) != byte_len - 1u) {
    return false;
  }
  // Query under the guest heap lock (matching doa4_native_capture.cpp) so a concurrent revoke
  // cannot race a page-protection check against CaptureProtectEpoch().
  return doa4::sdk::IsGuestMapped(guest_addr, static_cast<uint32_t>(byte_len), false);
}

struct GammaRampValidCache {
  std::mutex mutex;
  const uint8_t* base = nullptr;
  uint32_t ramp_addr = 0u;
  uint64_t epoch = 0u;
};

GammaRampValidCache& GetGammaRampValidCache() {
  static GammaRampValidCache cache;
  return cache;
}

bool IsGammaRampReadableCached(const uint8_t* base, uint32_t ramp) noexcept {
  if (base == nullptr || ramp == 0u) {
    return false;
  }
  const uint64_t epoch = doa4::native_render::CaptureProtectEpoch();
  if (epoch == 0u) {
    return IsGuestRangeReadable(base, ramp, doa4::native_render::kXboxGammaRampBytes);
  }
  GammaRampValidCache& cache = GetGammaRampValidCache();
  {
    std::lock_guard<std::mutex> lock(cache.mutex);
    if (cache.base == base && cache.ramp_addr == ramp && cache.epoch == epoch) {
      return true;
    }
  }
  if (!IsGuestRangeReadable(base, ramp, doa4::native_render::kXboxGammaRampBytes)) {
    return false;
  }
  {
    std::lock_guard<std::mutex> lock(cache.mutex);
    if (epoch >= cache.epoch) {
      cache.base = base;
      cache.ramp_addr = ramp;
      cache.epoch = epoch;
    }
  }
  return true;
}

}  // namespace

// gfx_EmitGammaRampPwl(device=r3, ramp=r4): read-only capture of the 1536-byte big-endian
// 3x256 planar DC_LUT_30_COLOR ramp for optional host-side Xbox 360 display gamma emulation.
// Never writes guest RAM; forwards verbatim to __imp__sub_82761560.
REX_HOOK_RAW(sub_82761560) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82761560(ctx, base);
    return;
  }
  const uint32_t ramp = ctx.r4.u32;
  if (IsGammaRampReadableCached(base, ramp)) {
    const uint8_t* const ramp_ptr = rex::memory::GuestPtr<const uint8_t*>(base, ramp);
    drv->UpdateXboxGammaRamp(ramp_ptr, doa4::native_render::kXboxGammaRampBytes);
  }
  __imp__sub_82761560(ctx, base);
}

// gfx_EndTilingReplay: temporarily set commandFlags bit 2 to skip only
// gfx_AppendCommandSegmentLocked so replay.pendingBlocks never increments,
// while running all recordRetainPos/segmentList/drawPatchList cleanup verbatim.
REX_HOOK_RAW(sub_8275BFB0) {
  if (doa4::native_render::ActiveNativeDriver() == nullptr) {
    __imp__sub_8275BFB0(ctx, base);
    return;
  }
  const uint32_t dev = ctx.r3.u32;
  if (dev == 0) {
    __imp__sub_8275BFB0(ctx, base);
    return;
  }
  uint8_t* const flags_ptr = rex::memory::GuestPtr(base, dev + doa4::native_render::kDevCommandFlagsOffset);
  const uint8_t saved = *flags_ptr;
  DOA4_RB_ANNOUNCE(flags_ptr, 1u);
  *flags_ptr = static_cast<uint8_t>(saved | doa4::native_render::kDevCommandFlagSkipReplayBit);

  __imp__sub_8275BFB0(ctx, base);

  // Restore only bit 2 without clobbering other flag bits changed inside __imp__sub_8275BFB0.
  DOA4_RB_ANNOUNCE(flags_ptr, 1u);
  *flags_ptr = static_cast<uint8_t>(
      (*flags_ptr & ~doa4::native_render::kDevCommandFlagSkipReplayBit) |
      (saved & doa4::native_render::kDevCommandFlagSkipReplayBit));
}

// D3DDevice_ClearF(dev=r3, flags=r4, pRect=r5, pColor=r6, Z=f1, Stencil=r8).
REX_HOOK_RAW(sub_8274F0C0) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_8274F0C0(ctx, base);
    return;
  }
  doa4::native_render::CaptureClearF(base, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32,
                                     static_cast<float>(ctx.f1.f64), ctx.r8.u32);
  __imp__sub_8274F0C0(ctx, base);
}

// D3DDevice_SetRenderTargetSlot(dev=r3, slot=r4, pRenderTarget=r5).
REX_HOOK_RAW(sub_82758A48) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82758A48(ctx, base);
    return;
  }
  doa4::native_render::CaptureSetRenderTargetSlot(base, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32);
  __imp__sub_82758A48(ctx, base);
}

// D3DDevice_SetDepthStencilSurface(dev=r3, dsAddr=r4).
REX_HOOK_RAW(sub_82758DB0) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82758DB0(ctx, base);
    return;
  }
  doa4::native_render::CaptureSetDepthStencilTarget(base, ctx.r3.u32, ctx.r4.u32);
  __imp__sub_82758DB0(ctx, base);
}

// gfx_BeginFrameTiling(frameTarget=r3).
REX_HOOK_RAW(sub_82779F68) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82779F68(ctx, base);
    return;
  }
  const uint32_t frame_target = ctx.r3.u32;
  doa4::native_render::CaptureBeginFrameTilingBefore(base, frame_target);
  __imp__sub_82779F68(ctx, base);
  doa4::native_render::CaptureBeginFrameTilingAfter(base, frame_target);
}

// D3DDevice_BeginTiling(dev=r3, flags=r4, count=r5, tileRects=r6, clearColor=r7, clearZ=f1,
// clearStencil=r9).
REX_HOOK_RAW(sub_8278E7C8) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_8278E7C8(ctx, base);
    return;
  }
  const uint32_t dev = ctx.r3.u32;
  const uint32_t clear_color = ctx.r7.u32;
  const float clear_z = static_cast<float>(ctx.f1.f64);
  const uint32_t clear_stencil = ctx.r9.u32;
  doa4::native_render::CaptureBeginTilingBefore(base, dev, clear_color, clear_z, clear_stencil);
  __imp__sub_8278E7C8(ctx, base);
  doa4::native_render::CaptureBeginTilingAfter(base, dev, clear_color, clear_z, clear_stencil);
}

// D3DDevice_EndTiling(dev=r3, resolveFlags=r4, rects=r5, destTex=r6, clearColor=r7, clearZ=f1,
// clearStencil=r9).
REX_HOOK_RAW(sub_8278EB70) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_8278EB70(ctx, base);
    return;
  }
  const uint32_t dev = ctx.r3.u32;
  const uint32_t dest_tex = ctx.r6.u32;
  const uint32_t clear_color = ctx.r7.u32;
  const float clear_z = static_cast<float>(ctx.f1.f64);
  const uint32_t clear_stencil = ctx.r9.u32;
  doa4::native_render::CaptureEndTilingBefore(base, dev, dest_tex, clear_color, clear_z,
                                              clear_stencil);
  __imp__sub_8278EB70(ctx, base);
  doa4::native_render::CaptureEndTilingAfter(base, dev);
}

// D3DDevice_BeginVertices(dev=r3, primType=r4, vertexCount=r5, stride=r6) -> vertexPtr in r3.
REX_HOOK_RAW(sub_82750AC8) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82750AC8(ctx, base);
    return;
  }
  const uint32_t dev = ctx.r3.u32;
  const uint32_t prim_type = ctx.r4.u32;
  const uint32_t vertex_count = ctx.r5.u32;
  const uint32_t stride = ctx.r6.u32;
  doa4::native_render::CaptureBeginVerticesBefore(base, dev);
  __imp__sub_82750AC8(ctx, base);
  doa4::native_render::CaptureBeginVerticesAfter(base, dev, prim_type, vertex_count, stride,
                                                 ctx.r3.u32);
}

// D3DDevice_DrawIndexedVertices(dev=r3, primType=r4, startIndex=r6, indexCount=r7).
REX_HOOK_RAW(sub_82750FA8) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82750FA8(ctx, base);
    return;
  }
  const uint32_t dev = ctx.r3.u32;
  const uint32_t prim_type = ctx.r4.u32;
  const uint32_t start_index = ctx.r6.u32;
  const uint32_t index_count = ctx.r7.u32;
  doa4::native_render::CaptureDrawIndexedVerticesBefore(base, dev);
  __imp__sub_82750FA8(ctx, base);
  doa4::native_render::CaptureDrawIndexedVerticesAfter(base, dev, prim_type, start_index,
                                                       index_count);
}

// D3DDevice_DrawVerticesAutoIndex(dev=r3, primType=r4, vertexCount=r6).
REX_HOOK_RAW(sub_82750D68) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82750D68(ctx, base);
    return;
  }
  const uint32_t dev = ctx.r3.u32;
  const uint32_t prim_type = ctx.r4.u32;
  const uint32_t vertex_count = ctx.r6.u32;
  doa4::native_render::CaptureDrawVerticesAutoIndexBefore(base, dev);
  __imp__sub_82750D68(ctx, base);
  doa4::native_render::CaptureDrawVerticesAutoIndexAfter(base, dev, prim_type, vertex_count);
}

// D3DDevice_Resolve(dev=r3, flags=r4, pSourceRect=r5, pDestTexture=r6, pDestPoint=r7,
// clearColor=r10, clearZ=f1, clearStencil=*(r1+92) per 8274FDD8.asm:6,279,854).
REX_HOOK_RAW(sub_8274FDD8) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_8274FDD8(ctx, base);
    return;
  }
  const uint32_t flags = ctx.r4.u32;
  const uint32_t clear_stencil =
      ctx.r1.u32 != 0u
          ? rex::memory::load_and_swap<uint32_t>(rex::memory::GuestPtr(base, ctx.r1.u32 + 92u))
          : 0u;
  doa4::native_render::CaptureResolve(base, ctx.r3.u32, flags, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32,
                                      ctx.r10.u32, static_cast<float>(ctx.f1.f64), clear_stencil);
  if ((flags & 0x300u) != 0u) {
    const bool prev = doa4::native_render::CaptureSetSuppressInternalClears(true);
    __imp__sub_8274FDD8(ctx, base);
    doa4::native_render::CaptureSetSuppressInternalClears(prev);
  } else {
    __imp__sub_8274FDD8(ctx, base);
  }
}

// D3DResource_Unlock(res=r3, ...).
REX_HOOK_RAW(sub_8274C840) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_8274C840(ctx, base);
    return;
  }
  doa4::native_render::CaptureTextureUnlock(base, ctx.r3.u32);
  __imp__sub_8274C840(ctx, base);
}

// gfx_DestroyD3DResource(resAddr=r3): inspect guest descriptors before freeing guest RAM.
REX_HOOK_RAW(sub_8274C280) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_8274C280(ctx, base);
    return;
  }
  doa4::native_render::CaptureDestroyD3DResource(base, ctx.r3.u32);
  __imp__sub_8274C280(ctx, base);
}

// MmSetAddressProtect_thunk(guestVa=r3, regionSize=r4, protectBits=r5).
REX_HOOK_RAW(sub_82791BD8) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82791BD8(ctx, base);
    return;
  }
  const uint32_t guest_va = ctx.r3.u32;
  const uint32_t region_size = ctx.r4.u32;
  const uint32_t protect_bits = ctx.r5.u32;
  __imp__sub_82791BD8(ctx, base);
  constexpr uint32_t kXPageWritableMask = 0x04u | 0x08u | 0x40u | 0x80u;
  if (region_size != 0u) {
    if ((protect_bits & kXPageWritableMask) != 0u) {
      doa4::native_render::CaptureMemoryProtectChanged(base, guest_va, region_size);
    } else {
      doa4::native_render::CaptureBumpProtectEpoch();
    }
  }
}

// savemenu_StepState(menu=r3, state=r4): read back 64x64 thumbnail and 1280x720 album photo
// textures into guest RAM before the save menu encodes them into PNG/BMP/PTC.
REX_HOOK_RAW(sub_82535150) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82535150(ctx, base);
    return;
  }
  doa4::native_render::CapturePhotoSaveMenuReadback(base, ctx.r3.u32, ctx.r4.u32);
  __imp__sub_82535150(ctx, base);
}

// gfx_RunPhotoAutofocus(focusPoints=r3): batch read back the 55 1x1 R32F depth textures of the
// previous double-buffer set before the guest locks and sorts focus distances.
REX_HOOK_RAW(sub_82453C30) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82453C30(ctx, base);
    return;
  }
  doa4::native_render::CapturePhotoAutofocusReadback(base);
  __imp__sub_82453C30(ctx, base);
}

// gfx_ClearScenePassTargets: scale the 256x256 shadow RT clear on the host side when
// doa4_native_shadow_scale != 100 (and shadows are enabled).
REX_HOOK_RAW(sub_8247D360) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_8247D360(ctx, base);
    return;
  }
  const auto opts = doa4::native_render::CaptureGetLowSpecOptions();
  const bool apply_scale = !drv->IsGpuDiscardActive() && !rex::savestate::IsGpuDiscardActive() &&
                           opts.shadows && opts.shadow_scale_pct != 100;
  doa4::native_render::ScopedOffscreenScalePct scale_guard(
      apply_scale, static_cast<uint16_t>(opts.shadow_scale_pct));
  __imp__sub_8247D360(ctx, base);
}

// gfx_SetupScenePassView: when doa4_native_shadows == false, suppress host shadow-caster draws
// (while letting the preceding white/1.0 shadow clear and final resolve execute normally); when
// enabled with doa4_native_shadow_scale != 100, scale shadow RT/DS/resolve targets on the host.
REX_HOOK_RAW(sub_8247D6F8) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_8247D6F8(ctx, base);
    return;
  }
  const bool active = !drv->IsGpuDiscardActive() && !rex::savestate::IsGpuDiscardActive();
  const auto opts = doa4::native_render::CaptureGetLowSpecOptions();
  if (active && opts.shadows && opts.shadow_scale_pct != 100) {
    doa4::native_render::CaptureBeginShadowPassScale(static_cast<uint16_t>(opts.shadow_scale_pct));
  }
  __imp__sub_8247D6F8(ctx, base);
  if (active && !opts.shadows) {
    doa4::native_render::CaptureBeginShadowPassSuppression(base);
  }
}

// gfx_EndScenePassResolve: resolves the cleared white shadow RT into the shadow texture(s)
// while shadow blur draws stay suppressed, then releases shadow suppression / RT scale on exit.
REX_HOOK_RAW(sub_8247E0A8) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_8247E0A8(ctx, base);
    return;
  }
  __imp__sub_8247E0A8(ctx, base);
  doa4::native_render::CaptureEndShadowPassSuppression();
  doa4::native_render::CaptureEndShadowPassScale();
}

// gfx_ClearPassTargets: first step of every DOA4 planar mirror/water reflection pass. Clears
// pass->colorTarget to transparent black & depth to 1.0 (at 50% scale when reflections == Half),
// then engages host draw suppression (Off) or 50% offscreen RT scale (Half) until
// gfx_EndMirrorViewPass (sub_82470E68). Zero guest RAM changes (100% rollback VSM identical).
REX_HOOK_RAW(sub_82474170) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82474170(ctx, base);
    return;
  }
  const bool active = !drv->IsGpuDiscardActive() && !rex::savestate::IsGpuDiscardActive();
  const auto opts = doa4::native_render::CaptureGetLowSpecOptions();
  const uint16_t refl_scale = static_cast<uint16_t>(
      doa4::native_render::ResolveNativeReflectionScalePct(opts.reflections_mode));
  {
    doa4::native_render::ScopedOffscreenScalePct clear_scale(active && refl_scale != 100u,
                                                             refl_scale);
    __imp__sub_82474170(ctx, base);
  }
  if (active && opts.reflections_mode < 2) {
    doa4::native_render::CaptureBeginReflectionPass(base, opts.reflections_mode == 0, refl_scale);
  }
}

// gfx_EndMirrorViewPass: releases any reflection draw suppression or 50% RT scale before default
// render targets are restored (safe no-op for non-mirror texture passes).
REX_HOOK_RAW(sub_82470E68) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82470E68(ctx, base);
    return;
  }
  doa4::native_render::CaptureEndReflectionPass();
  __imp__sub_82470E68(ctx, base);
}

// gfx_RunBloomBlur: when doa4_native_bloom == false, suppress host bloom draws & resolves
// while letting guest bookkeeping run unchanged (zero guest RAM divergence).
REX_HOOK_RAW(sub_824595F8) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_824595F8(ctx, base);
    return;
  }
  const bool suppress_bloom =
      !drv->IsGpuDiscardActive() && !rex::savestate::IsGpuDiscardActive() &&
      !doa4::native_render::CaptureGetLowSpecOptions().bloom;
  doa4::native_render::ScopedCaptureSuppress suppress(suppress_bloom, true);
  __imp__sub_824595F8(ctx, base);
}

// gfx_DrawStageFurShellsCallback: filter 8-shell stage fur draws on the host side (Off/Half/Full).
REX_HOOK_RAW(sub_82456B50) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82456B50(ctx, base);
    return;
  }
  const int32_t fur_mode = doa4::native_render::CaptureGetLowSpecOptions().fur_mode;
  const bool filter =
      !drv->IsGpuDiscardActive() && !rex::savestate::IsGpuDiscardActive() && fur_mode < 2;
  doa4::native_render::ScopedFurShellFilter guard(filter, fur_mode);
  __imp__sub_82456B50(ctx, base);
}

// gfx_DrawModelSlotFurShellsCallback: filter 8-shell character fur draws on the host side.
REX_HOOK_RAW(sub_82456ED8) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82456ED8(ctx, base);
    return;
  }
  const int32_t fur_mode = doa4::native_render::CaptureGetLowSpecOptions().fur_mode;
  const bool filter =
      !drv->IsGpuDiscardActive() && !rex::savestate::IsGpuDiscardActive() && fur_mode < 2;
  doa4::native_render::ScopedFurShellFilter guard(filter, fur_mode);
  __imp__sub_82456ED8(ctx, base);
}

#if !defined(DOA4_ROLLBACK)
// gfx_RunDepthOfFieldPass fallback when DOA4_ROLLBACK is disabled (rollback builds chain
// inside src/rollback/rb_render_skip_hooks.cpp).
REX_HOOK_RAW(sub_82451F20) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_82451F20(ctx, base);
    return;
  }
  const bool suppress_dof =
      !drv->IsGpuDiscardActive() && !rex::savestate::IsGpuDiscardActive() &&
      !doa4::native_render::CaptureGetLowSpecOptions().dof;
  {
    doa4::native_render::ScopedCaptureSuppress suppress(suppress_dof, true);
    __imp__sub_82451F20(ctx, base);
  }
  if (suppress_dof) {
    doa4::native_render::CaptureEnsurePostDofTargetPopulated(base);
  }
}

// gfx_RunPhotoDepthOfFieldPass fallback when DOA4_ROLLBACK is disabled (rollback builds chain
// inside src/rollback/rb_render_skip_hooks.cpp).
REX_HOOK_RAW(sub_824524A8) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_824524A8(ctx, base);
    return;
  }
  doa4::native_render::CapturePhotoFocusDepthReadback(base);
  __imp__sub_824524A8(ctx, base);
}
// gfx_BeginFrameTargets fallback when DOA4_ROLLBACK is disabled (rollback builds chain inside
// src/rollback/rb_render_skip_hooks.cpp).
REX_HOOK_RAW(sub_824F0F78) {
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (drv == nullptr || !drv->HasSurface()) {
    __imp__sub_824F0F78(ctx, base);
    return;
  }
  doa4::native_render::CaptureBeginFrame(base);
  __imp__sub_824F0F78(ctx, base);
}

// Shader creation fallbacks when DOA4_ROLLBACK is disabled (rollback builds chain inside
// src/net/np_session.cpp).
REX_HOOK_RAW(sub_82751AF0) {
  const uint32_t bc = ctx.r3.u32;
  __imp__sub_82751AF0(ctx, base);
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (ctx.r3.u32 != 0u && drv != nullptr && drv->HasSurface()) {
    doa4::native_render::CaptureRegisterVertexShader(base, bc, ctx.r3.u32);
  }
}

REX_HOOK_RAW(sub_827517E8) {
  const uint32_t bc = ctx.r3.u32;
  __imp__sub_827517E8(ctx, base);
  auto* const drv = doa4::native_render::ActiveNativeDriver();
  if (ctx.r3.u32 != 0u && drv != nullptr && drv->HasSurface()) {
    doa4::native_render::CaptureRegisterPixelShader(base, bc, ctx.r3.u32);
  }
}
#endif
