// Native bit-exact hooks for the hottest recompiled PPC functions in DOA4:
//   - sub_8275C7F8: D3D9 PM4 dirty scalar register bitmask emitter
//   - sub_8275C9B0: D3D9 PM4 dirty 64-byte (4-vec) shader constant bitmask emitter
//   - sub_82770990: 96-byte vertex/constant block fill loop
//   - sub_827799E8: 4-slot D3D9 constant reset
//   - sub_82311FA8: 4x4 XMMatrixInverse (pure leaf)
//   - sub_82627E08: Frustum/projection visibility test (pure leaf)
//   - sub_8296E4D0: XAudio 256-sample channel matrix mixer
//
// Compiled with DOA4_SUITCONV_COMPILE_OPTIONS (-mno-fma -ffp-contract=off -fno-fast-math -fno-math-errno)
// so every FP operation matches the recompiled SSE code bit-for-bit on both Windows and Linux.
//
// Environment, read once at start:
//   DOA4_NATIVE_HOT         unset or 1: on; 0: off (fall back to recompiled functions)
//   DOA4_NATIVE_HOT_VERIFY  1: run both native and recompiled on every call of sub_82311FA8 and sub_82627E08 and log any
//                           mismatch; the other hooks have no such check

#include <simde/x86/sse4.1.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string_view>

#include <rex/logging/log_category.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>
#if defined(DOA4_ROLLBACK)
#include <rex/savestate.h>
#endif

#include "generated/default/dead_or_alive_4_pch.h"

REX_EXTERN(__imp__sub_8275C7F8);
REX_EXTERN(__imp__sub_8275C9B0);
REX_EXTERN(__imp__sub_82770990);
REX_EXTERN(__imp__sub_827799E8);
REX_EXTERN(__imp__sub_82311FA8);
REX_EXTERN(__imp__sub_82627E08);
REX_EXTERN(__imp__sub_8296E4D0);
REX_EXTERN(__imp__sub_82339498);

REX_EXTERN(sub_8275C740);
REX_EXTERN(sub_8296F598);
REX_EXTERN(sub_8296F778);
REX_EXTERN(sub_82790270);
REX_EXTERN(sub_8278FAE8);
REX_EXTERN(__imp__KeRaiseIrqlToDpcLevel);
REX_EXTERN(__imp__KeAcquireSpinLockAtRaisedIrql);
REX_EXTERN(__imp__KeReleaseSpinLockFromRaisedIrql);
REX_EXTERN(__imp__KfLowerIrql);

namespace {

bool ReadEnabled() {
  const char* text = std::getenv("DOA4_NATIVE_HOT");
  if (!text || !*text) return true;
  return std::string_view(text) != "0";
}

bool ReadVerify() {
  const char* text = std::getenv("DOA4_NATIVE_HOT_VERIFY");
  return text && std::string_view(text) == "1";
}

const bool g_enabled = ReadEnabled();
const bool g_verify = ReadVerify();

alignas(16) constexpr uint8_t kVecMaskL[16] = {
    15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0,
};

__attribute__((always_inline)) inline uint32_t PhysOff(uint32_t addr) {
#if defined(REX_PHYSICAL_OFFSET_IN_CODE) && REX_PHYSICAL_OFFSET_IN_CODE
  return addr >= 0xE0000000u ? 0x1000u : 0u;
#else
  (void)addr;
  return 0u;
#endif
}

__attribute__((always_inline)) inline uint8_t* GuestPtr(uint8_t* base, uint32_t addr) {
  return base + addr + PhysOff(addr);
}

__attribute__((always_inline)) inline const uint8_t* GuestConstPtr(const uint8_t* base, uint32_t addr) {
  return base + addr + PhysOff(addr);
}

__attribute__((always_inline)) inline uint8_t LoadU8(const uint8_t* base, uint32_t addr) {
  return *GuestConstPtr(base, addr);
}

__attribute__((always_inline)) inline uint32_t LoadU32(const uint8_t* base, uint32_t addr) {
  uint32_t v;
  std::memcpy(&v, GuestConstPtr(base, addr), 4);
  return __builtin_bswap32(v);
}

__attribute__((always_inline)) inline uint64_t LoadU64(const uint8_t* base, uint32_t addr) {
  uint64_t v;
  std::memcpy(&v, GuestConstPtr(base, addr), 8);
  return __builtin_bswap64(v);
}

__attribute__((always_inline)) inline float LoadF32(const uint8_t* base, uint32_t addr) {
  uint32_t bits = LoadU32(base, addr);
  float f;
  std::memcpy(&f, &bits, 4);
  return f;
}

__attribute__((always_inline)) inline void StoreU8Raw(uint8_t* base, uint32_t addr, uint8_t val) {
  *GuestPtr(base, addr) = val;
}

__attribute__((always_inline)) inline void StoreU32Raw(uint8_t* base, uint32_t addr, uint32_t val) {
  uint32_t sw = __builtin_bswap32(val);
  std::memcpy(GuestPtr(base, addr), &sw, 4);
}

__attribute__((always_inline)) inline void StoreU64Raw(uint8_t* base, uint32_t addr, uint64_t val) {
  uint64_t sw = __builtin_bswap64(val);
  std::memcpy(GuestPtr(base, addr), &sw, 8);
}

__attribute__((always_inline)) inline void StoreF32Raw(uint8_t* base, uint32_t addr, float f) {
  uint32_t bits;
  std::memcpy(&bits, &f, 4);
  StoreU32Raw(base, addr, bits);
}

__attribute__((always_inline)) inline simde__m128i LoadVec128(const uint8_t* base, uint32_t addr) {
  const simde__m128i mask = simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(kVecMaskL));
  return simde_mm_shuffle_epi8(
      simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(GuestConstPtr(base, addr & ~0xFu))), mask);
}

__attribute__((always_inline)) inline simde__m128 LoadVecF128(const uint8_t* base, uint32_t addr) {
  return simde_mm_castsi128_ps(LoadVec128(base, addr));
}

__attribute__((always_inline)) inline void StoreVec128Raw(uint8_t* base, uint32_t addr, simde__m128i v) {
  const simde__m128i mask = simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(kVecMaskL));
  simde_mm_store_si128(reinterpret_cast<simde__m128i*>(GuestPtr(base, addr & ~0xFu)),
                       simde_mm_shuffle_epi8(v, mask));
}

__attribute__((always_inline)) inline void StoreVecF128Raw(uint8_t* base, uint32_t addr, simde__m128 v) {
  StoreVec128Raw(base, addr, simde_mm_castps_si128(v));
}

#if defined(DOA4_ROLLBACK)
__attribute__((always_inline)) inline void RbCheckPages(const uint8_t* base, uint32_t addr, uint32_t len) {
  const uint8_t* map = base - 0x100000;
  const uint32_t first = addr >> 12;
  const uint32_t last = (addr + len - 1u) >> 12;
  if (__builtin_expect(first == last, 1)) {
    if (__builtin_expect(map[first] != 0, 0)) {
      rex_savestate_miss(addr, len);
    }
    return;
  }
  for (uint32_t p = first; p <= last; ++p) {
    if (__builtin_expect(map[p] != 0, 0)) {
      rex_savestate_miss(p << 12, 1u);
    }
  }
}
#else
__attribute__((always_inline)) inline void RbCheckPages(const uint8_t*, uint32_t, uint32_t) {}
#endif

__attribute__((always_inline)) inline simde__m128 Vnmsub(simde__m128 a, simde__m128 b, simde__m128 c) {
  return simde_mm_xor_ps(simde_mm_sub_ps(simde_mm_mul_ps(a, b), c),
                         simde_mm_castsi128_ps(simde_mm_set1_epi32(static_cast<int>(0x80000000u))));
}

__attribute__((always_inline)) inline simde__m128 Vmadd(simde__m128 a, simde__m128 b, simde__m128 c) {
  return simde_mm_add_ps(simde_mm_mul_ps(a, b), c);
}

// ---------------------------------------------------------------------------
// 1. sub_8275C7F8: D3D9 PM4 dirty scalar register bitmask emitter
// ---------------------------------------------------------------------------
void NativeEmitDirtyScalars(PPCContext& ctx, uint8_t* base) {
  const uint32_t ring_ctx = ctx.r3.u32;
  uint64_t mask = ctx.r4.u64;
  uint32_t reg_idx = ctx.r5.u32;
  uint32_t src_prev = ctx.r6.u32 - 4u;
  if (__builtin_expect(mask == 0ull, 0)) {
    __imp__sub_8275C7F8(ctx, base);
    return;
  }
  uint32_t dst = LoadU32(base, ring_ctx);
  const uint32_t r1_orig = ctx.r1.u32;
  const uint64_t lr_orig = ctx.lr;
  bool frame_pushed = false;

  while (mask != 0ull) {
    const uint32_t lz = static_cast<uint32_t>(__builtin_clzll(mask));
    const uint32_t limit = LoadU32(base, ring_ctx + 4u);
    const uint32_t reg = reg_idx + lz;
    src_prev += lz * 4u;
    mask <<= lz;
    const uint64_t inv = ~mask;
    const uint32_t run = inv == 0ull ? 64u : static_cast<uint32_t>(__builtin_clzll(inv));
    const uint32_t run_bytes = run * 4u;
    if (__builtin_expect(static_cast<uint32_t>(dst + run_bytes) < limit, 1)) {
      const uint32_t hdr = (((run - 1u) & 0xFFFFu) << 16) | reg;
      const uint32_t hdr_ea = dst + 4u;
      RbCheckPages(base, hdr_ea, 4u + run_bytes);
      StoreU32Raw(base, hdr_ea, hdr);
      std::memcpy(GuestPtr(base, dst + 8u), GuestConstPtr(base, src_prev + 4u), run_bytes);
      dst += 4u + run_bytes;
      src_prev += run_bytes;
      reg_idx = reg + run;
      mask = (run == 64u) ? 0ull : (mask << run);
    } else {
      if (!frame_pushed) {
        const uint32_t new_r1 = r1_orig - 144u;
        StoreU32Raw(base, new_r1, r1_orig);
        ctx.r1.u32 = new_r1;
        frame_pushed = true;
      }
      ctx.r3.u64 = ring_ctx;
      ctx.r4.u64 = dst;
      ctx.r5.u64 = reg;
      ctx.r6.u64 = src_prev;
      ctx.r7.u64 = run;
      ctx.r8.s64 = 1;
      ctx.lr = 0x8275C864u;
      sub_8275C740(ctx, base);
      dst = ctx.r3.u32;
      src_prev += run_bytes;
      reg_idx = reg + run;
      mask = (run == 64u) ? 0ull : (mask << run);
    }
  }
  RbCheckPages(base, ring_ctx, 4u);
  StoreU32Raw(base, ring_ctx, dst);
  if (frame_pushed) {
    ctx.r1.u32 = r1_orig;
  }
  ctx.lr = lr_orig;
}

// ---------------------------------------------------------------------------
// 2. sub_8275C9B0: D3D9 PM4 dirty 64-byte (4-vec) shader constant emitter
// ---------------------------------------------------------------------------
void NativeEmitDirtyConstants64(PPCContext& ctx, uint8_t* base) {
  const uint32_t ring_ctx = ctx.r3.u32;
  uint64_t mask = ctx.r4.u64;
  uint32_t reg_idx = ctx.r5.u32;
  uint32_t src_prev = ctx.r6.u32 - 4u;
  if (__builtin_expect(mask == 0ull || (ctx.r6.u32 & 0xFu) != 0u, 0)) {
    __imp__sub_8275C9B0(ctx, base);
    return;
  }
  uint32_t dst = LoadU32(base, ring_ctx);
  const uint32_t r1_orig = ctx.r1.u32;
  const uint64_t lr_orig = ctx.lr;
  bool frame_pushed = false;

  while (mask != 0ull) {
    const uint32_t lz = static_cast<uint32_t>(__builtin_clzll(mask));
    const uint32_t limit = LoadU32(base, ring_ctx + 4u);
    src_prev += lz * 64u;
    const uint32_t reg = reg_idx + lz * 16u;
    mask <<= lz;
    const uint64_t inv = ~mask;
    const uint32_t run = inv == 0ull ? 64u : static_cast<uint32_t>(__builtin_clzll(inv));
    const uint32_t run_regs = run * 16u;
    const uint32_t run_bytes = run * 64u;
    if (__builtin_expect(static_cast<uint32_t>(dst + (run_regs + 3u) * 4u) < limit, 1)) {
      const uint32_t pad = (0u - 8u - dst) & 0xFu;
      const uint32_t total_write = std::max<uint32_t>(12u, pad + 4u + run_bytes);
      RbCheckPages(base, dst + 4u, total_write);
      StoreU32Raw(base, dst + 4u, 0x80000000u);
      StoreU32Raw(base, dst + 8u, 0x80000000u);
      StoreU32Raw(base, dst + 12u, 0x80000000u);
      dst += pad + 4u;
      const uint32_t hdr = (((run_regs - 1u) & 0xFFFFu) << 16) | reg;
      StoreU32Raw(base, dst, hdr);
      std::memcpy(GuestPtr(base, dst + 4u), GuestConstPtr(base, src_prev + 4u), run_bytes);
      dst += run_bytes;
      src_prev += run_bytes;
      reg_idx = reg + run_regs;
      mask = (run == 64u) ? 0ull : (mask << run);
    } else {
      if (!frame_pushed) {
        const uint32_t new_r1 = r1_orig - 144u;
        StoreU32Raw(base, new_r1, r1_orig);
        ctx.r1.u32 = new_r1;
        frame_pushed = true;
      }
      ctx.r3.u64 = ring_ctx;
      ctx.r4.u64 = dst;
      ctx.r5.u64 = reg;
      ctx.r6.u64 = src_prev;
      ctx.r7.u64 = run_regs;
      ctx.r8.s64 = 16;
      ctx.lr = 0x8275CA28u;
      sub_8275C740(ctx, base);
      dst = ctx.r3.u32;
      src_prev += run_bytes;
      reg_idx = reg + run_regs;
      mask = (run == 64u) ? 0ull : (mask << run);
    }
  }
  RbCheckPages(base, ring_ctx, 4u);
  StoreU32Raw(base, ring_ctx, dst);
  if (frame_pushed) {
    ctx.r1.u32 = r1_orig;
  }
  ctx.lr = lr_orig;
}

// ---------------------------------------------------------------------------
// 3. sub_82770990: 96-byte vertex/constant block fill loop (pure leaf)
// ---------------------------------------------------------------------------
void NativeFill96Loop(PPCContext& ctx, uint8_t* base) {
  const uint32_t state = ctx.r3.u32;
  const uint32_t dev = ctx.r4.u32;
  const uint32_t dst_base = ctx.r5.u32;
  const uint32_t src = ctx.r6.u32;
  int32_t cur = static_cast<int32_t>(LoadU32(base, state + 240u));
  const int32_t end = static_cast<int32_t>(LoadU32(base, state + 244u));
  if (cur < end) {
    const uint32_t diff = static_cast<uint32_t>(end - cur);
    const uint32_t iters = (diff + 3u) >> 2;
    const uint32_t dst_start = dst_base + static_cast<uint32_t>(cur) * 24u;
    const uint64_t total_bytes = static_cast<uint64_t>(iters) * 96ull;
    const uint64_t dst_end = static_cast<uint64_t>(dst_start) + total_bytes;
    const bool overlaps_state = (static_cast<uint64_t>(state + 240u) + 8ull > dst_start) &&
                                (static_cast<uint64_t>(state + 240u) < dst_end);
    const bool overlaps_src = (static_cast<uint64_t>(src) + 96ull > dst_start) &&
                              (static_cast<uint64_t>(src) < dst_end);
    if (__builtin_expect(dst_end > 0x100000000ull || overlaps_state || overlaps_src, 0)) {
      __imp__sub_82770990(ctx, base);
      return;
    }
    RbCheckPages(base, dst_start, static_cast<uint32_t>(total_bytes));
    const uint8_t* s = GuestConstPtr(base, src);
    const simde__m128i b0 = simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(s + 0));
    const simde__m128i b1 = simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(s + 16));
    const simde__m128i b2 = simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(s + 32));
    const simde__m128i b3 = simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(s + 48));
    const simde__m128i b4 = simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(s + 64));
    const simde__m128i b5 = simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(s + 80));
    uint8_t* d = GuestPtr(base, dst_start);
    for (uint32_t i = 0; i < iters; ++i, d += 96) {
      simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(d + 0), b0);
      simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(d + 16), b1);
      simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(d + 32), b2);
      simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(d + 48), b3);
      simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(d + 64), b4);
      simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(d + 80), b5);
    }
    cur += static_cast<int32_t>(iters * 4u);
    RbCheckPages(base, state + 240u, 4u);
    StoreU32Raw(base, state + 240u, static_cast<uint32_t>(cur));
  }
  const uint32_t p = LoadU32(base, dev + 60u);
  const uint32_t v = LoadU32(base, p + 13636u);
  RbCheckPages(base, p, 4u);
  StoreU32Raw(base, p, v);
}

// ---------------------------------------------------------------------------
// 4. sub_827799E8: 4-slot D3D9 constant reset (pure leaf)
// ---------------------------------------------------------------------------
void NativeReset4Slots(PPCContext& ctx, uint8_t* base) {
  const uint32_t flags = ctx.r3.u32;
  uint32_t any = 0;
  for (uint32_t i = 0; i < 4u; ++i) {
    any |= LoadU32(base, flags + i * 4u);
  }
  if (!any) {
    return;
  }
  // r4 = -2091384832 - 25560 = 0x83579C28
  const uint32_t dev_ptr_ea = 0x83579C28u + 60u;
  const uint32_t f0_raw = LoadU32(base, 0x8217D2C4u);
  const uint32_t f13_raw = LoadU32(base, 0x8204FE70u);
  for (uint32_t i = 0; i < 4u; ++i) {
    const uint32_t flag_ea = flags + i * 4u;
    if (LoadU32(base, flag_ea) != 0u) {
      const uint32_t dev = LoadU32(base, dev_ptr_ea);
      const uint32_t dst = dev + 1280u + i * 16u + 1920u;
      RbCheckPages(base, dst, 16u);
      StoreU32Raw(base, dst + 0u, f13_raw);
      StoreU32Raw(base, dst + 4u, f0_raw);
      StoreU32Raw(base, dst + 8u, f13_raw);
      StoreU32Raw(base, dst + 12u, f0_raw);
      // r6 = 80..83 -> (r6 >> 2) == 20 -> bit = (1ULL << 63) >> 20 = 1ULL << 43
      const uint64_t dirty = LoadU64(base, dev + 16u) | (1ull << 43);
      RbCheckPages(base, dev + 16u, 8u);
      StoreU64Raw(base, dev + 16u, dirty);
      RbCheckPages(base, flag_ea, 4u);
      StoreU32Raw(base, flag_ea, 0u);
    }
  }
}

// ---------------------------------------------------------------------------
// 5. sub_82311FA8: 4x4 XMMatrixInverse (pure leaf)
// ---------------------------------------------------------------------------
void NativeMatrixInverse(PPCContext& ctx, uint8_t* base) {
  const uint32_t r1 = ctx.r1.u32;
  if (__builtin_expect((r1 & 0xFu) != 0u, 0)) {
    __imp__sub_82311FA8(ctx, base);
    return;
  }
  const uint32_t out_mat = ctx.r3.u32 & ~0xFu;
  const uint32_t out_det = ctx.r4.u32 & ~0xFu;

  const simde__m128i v12_i = simde_mm_set_epi32(
      static_cast<int>(ctx.r5.u64 >> 32), static_cast<int>(ctx.r5.u32),
      static_cast<int>(ctx.r6.u64 >> 32), static_cast<int>(ctx.r6.u32));
  const simde__m128i v10_i = simde_mm_set_epi32(
      static_cast<int>(ctx.r7.u64 >> 32), static_cast<int>(ctx.r7.u32),
      static_cast<int>(ctx.r8.u64 >> 32), static_cast<int>(ctx.r8.u32));
  const simde__m128i v0_i = simde_mm_set_epi32(
      static_cast<int>(ctx.r9.u64 >> 32), static_cast<int>(ctx.r9.u32),
      static_cast<int>(ctx.r10.u64 >> 32), static_cast<int>(ctx.r10.u32));
  const simde__m128i v11_i = LoadVec128(base, r1 + 80u);

  const simde__m128i t7 = simde_mm_unpackhi_epi32(v11_i, v10_i);
  const simde__m128i t13 = simde_mm_unpackhi_epi32(v0_i, v12_i);
  const simde__m128i t6 = simde_mm_unpacklo_epi32(v0_i, v12_i);
  const simde__m128i t12 = simde_mm_unpacklo_epi32(v11_i, v10_i);

  const simde__m128i m11 = simde_mm_unpackhi_epi32(t7, t13);
  const simde__m128i m10 = simde_mm_unpacklo_epi32(t7, t13);
  const simde__m128i m9 = simde_mm_unpackhi_epi32(t12, t6);
  const simde__m128i m8 = simde_mm_unpacklo_epi32(t12, t6);

  ctx.fpscr.SetFlushMode(ctx.vscr.nj);

  const simde__m128 v2_a = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m10, 0x44));
  simde__m128 v4 = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m11, 0xFA));
  const simde__m128 v1_a = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m9, 0xFA));
  v4 = simde_mm_mul_ps(v4, v2_a);
  const simde__m128 v31_a = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m8, 0x44));
  const simde__m128 v30 = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m9, 0x44));
  const simde__m128 v2_b = simde_mm_mul_ps(v1_a, v31_a);
  const simde__m128 v1_b = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m11, 0x44));
  const simde__m128 v31_b = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m10, 0xFA));
  const simde__m128 v29_a = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m8, 0xFA));

  const simde__m128 v27_a = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m10, 0x9E));
  const simde__m128 v26_a = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m11, 0x7B));
  const simde__m128 v25_a = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m8, 0x9E));
  const simde__m128 v24 = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m9, 0x7B));

  simde__m128 v0_f = simde_mm_castsi128_ps(t6);
  simde__m128 v5_f = simde_mm_castsi128_ps(t7);
  v4 = Vnmsub(v1_b, v31_b, v4);
  v0_f = simde_mm_blend_ps(v0_f, simde_mm_shuffle_ps(simde_mm_castsi128_ps(t13), simde_mm_castsi128_ps(t13), 78), 3);
  v5_f = simde_mm_blend_ps(v5_f, simde_mm_shuffle_ps(simde_mm_castsi128_ps(t12), simde_mm_castsi128_ps(t12), 78), 12);
  const simde__m128 v12_f = simde_mm_blend_ps(simde_mm_castsi128_ps(t12), simde_mm_shuffle_ps(simde_mm_castsi128_ps(t7), simde_mm_castsi128_ps(t7), 78), 3);
  const simde__m128 v7_f = Vnmsub(v30, v29_a, v2_b);
  const simde__m128 v13_f = simde_mm_blend_ps(simde_mm_castsi128_ps(t13), simde_mm_shuffle_ps(simde_mm_castsi128_ps(t6), simde_mm_castsi128_ps(t6), 78), 12);
  v0_f = simde_mm_mul_ps(v0_f, v5_f);

  // v3 == 0, v2 == 0x80000000 -> v29 = {0x80000000, 0, 0x80000000, 0}, v28 = {0, 0x80000000, 0, 0x80000000}
  const simde__m128i sign_hi = simde_mm_set_epi32(0, static_cast<int>(0x80000000u), 0, static_cast<int>(0x80000000u));
  const simde__m128i sign_lo = simde_mm_set_epi32(static_cast<int>(0x80000000u), 0, static_cast<int>(0x80000000u), 0);

  simde__m128 v6_f = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(v7_f), 0x39));
  v0_f = Vnmsub(v12_f, v13_f, v0_f);
  const simde__m128 v13_s = v4;
  simde__m128 v12_s = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(v7_f), 0x63));
  simde__m128 v1_s = v6_f;
  simde__m128 v5_s = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(v13_s), 0x63));
  simde__m128 v4_s = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(v13_s), 0x39));
  simde__m128 v2_s = v12_s;
  simde__m128 v31_s = v5_s;
  simde__m128 v30_s = v4_s;

  v2_s = simde_mm_blend_ps(v2_s, simde_mm_shuffle_ps(v0_f, v0_f, 147), 8);
  v1_s = simde_mm_blend_ps(v1_s, simde_mm_shuffle_ps(v0_f, v0_f, 228), 4);
  v31_s = simde_mm_blend_ps(v31_s, simde_mm_shuffle_ps(v0_f, v0_f, 57), 8);
  v30_s = simde_mm_blend_ps(v30_s, simde_mm_shuffle_ps(v0_f, v0_f, 78), 4);
  v2_s = simde_mm_mul_ps(v27_a, v2_s);
  v6_f = simde_mm_blend_ps(v6_f, simde_mm_shuffle_ps(v0_f, v0_f, 147), 1);
  v1_s = simde_mm_mul_ps(v26_a, v1_s);
  const simde__m128 v27_b = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m10, 0x49));
  v12_s = simde_mm_blend_ps(v12_s, simde_mm_shuffle_ps(v0_f, v0_f, 78), 2);
  const simde__m128 v26_b = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m11, 0x12));
  const simde__m128i v22 = simde_mm_alignr_epi8(simde_mm_castps_si128(v7_f), simde_mm_castps_si128(v0_f), 8);
  v30_s = simde_mm_mul_ps(v24, v30_s);
  v31_s = simde_mm_mul_ps(v25_a, v31_s);
  v5_s = simde_mm_blend_ps(v5_s, simde_mm_shuffle_ps(v0_f, v0_f, 228), 2);
  const simde__m128 v23 = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m9, 0x12));
  v4_s = simde_mm_blend_ps(v4_s, simde_mm_shuffle_ps(v0_f, v0_f, 57), 1);
  const simde__m128 v25_b = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(m8, 0x49));

  simde__m128 v7_b = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(v7_f), 0xB1));
  simde__m128i v9_b = simde_mm_shuffle_epi32(m9, 0x8D);
  simde__m128i v8_b = simde_mm_shuffle_epi32(m8, 0x33);
  v7_b = simde_mm_blend_ps(v7_b, simde_mm_shuffle_ps(v0_f, v0_f, 147), 9);
  v2_s = Vnmsub(v27_b, v6_f, v2_s);
  simde__m128i v6_b = simde_mm_unpacklo_epi32(simde_mm_castps_si128(v0_f), simde_mm_castps_si128(v13_s));
  v1_s = Vnmsub(v26_b, v12_s, v1_s);
  simde__m128i v12_b = simde_mm_shuffle_epi32(m10, 0x33);
  const simde__m128 v10_b = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(v22, 0xC7));
  v9_b = simde_mm_xor_si128(v9_b, sign_lo);
  simde__m128 v13_b = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(v13_s), 0xB1));
  v30_s = Vnmsub(v23, v5_s, v30_s);
  v31_s = Vnmsub(v25_b, v4_s, v31_s);

  v12_b = simde_mm_xor_si128(v12_b, sign_hi);
  simde__m128i v5_b = simde_mm_shuffle_epi32(m11, 0x8D);
  v6_b = simde_mm_shuffle_epi32(v6_b, 0xCB);
  v8_b = simde_mm_xor_si128(v8_b, sign_hi);
  v13_b = simde_mm_blend_ps(v13_b, simde_mm_shuffle_ps(v0_f, v0_f, 57), 9);
  v5_b = simde_mm_xor_si128(v5_b, sign_lo);

  const simde__m128 ones = simde_mm_set1_ps(1.0f);
  const simde__m128 r10 = Vmadd(simde_mm_castsi128_ps(v12_b), v10_b, v2_s);
  const simde__m128 r7 = Vmadd(simde_mm_castsi128_ps(v5_b), v7_b, v1_s);
  const simde__m128 r9 = Vmadd(simde_mm_castsi128_ps(v9_b), v13_b, v30_s);
  const simde__m128 r8 = Vmadd(simde_mm_castsi128_ps(v8_b), simde_mm_castsi128_ps(v6_b), v31_s);

  const simde__m128 det = simde_mm_dp_ps(r10, simde_mm_castsi128_ps(m11), 0xFF);
  RbCheckPages(base, out_det, 16u);
  StoreVecF128Raw(base, out_det, det);

  const simde__m128 rcp0 = simde_mm_div_ps(ones, det);
  simde__m128 rcp = Vmadd(rcp0, Vnmsub(det, rcp0, ones), rcp0);
  const simde__m128 err = Vnmsub(det, rcp, ones);
  const simde__m128 eq = simde_mm_cmpeq_ps(rcp, rcp);
  rcp = Vmadd(rcp, err, rcp);
  const simde__m128 inv_det = simde_mm_castsi128_ps(simde_mm_or_si128(
      simde_mm_andnot_si128(simde_mm_castps_si128(eq), simde_mm_castps_si128(rcp0)),
      simde_mm_and_si128(simde_mm_castps_si128(eq), simde_mm_castps_si128(rcp))));

  RbCheckPages(base, out_mat, 64u);
  StoreVecF128Raw(base, out_mat + 0u, simde_mm_mul_ps(r10, inv_det));
  StoreVecF128Raw(base, out_mat + 16u, simde_mm_mul_ps(r7, inv_det));
  StoreVecF128Raw(base, out_mat + 32u, simde_mm_mul_ps(r8, inv_det));
  StoreVecF128Raw(base, out_mat + 48u, simde_mm_mul_ps(r9, inv_det));
}

// ---------------------------------------------------------------------------
// 6. sub_82627E08: Frustum/projection visibility test (pure leaf)
// ---------------------------------------------------------------------------
uint32_t NativeFrustumTest(PPCContext& ctx, uint8_t* base) {
  const uint32_t obj = ctx.r3.u32;
  // Constants from .rdata (exact guest addresses)
  const float c_f13 = LoadF32(base, 0x8204FE70u);   // -2113601536 - 400
  const float c_f0a = LoadF32(base, 0x82172830u);   // -2112421888 + 10288
  const float c_f0b = LoadF32(base, 0x8217D2C4u);   // -2112356352 - 11580
  const float c_f11a = LoadF32(base, 0x822BC69Cu);  // -2111045632 - 14692
  const float c_f11b = LoadF32(base, 0x821E80A4u);  // -2111897600 - 32604

  // Note: In original, v0 = {lane0=c_f13, lane1=c_f0a, lane2=c_f0b, lane3=c_f0b}
  // v9 = splat(lane1=c_f0a), v6 = splat(lane2=c_f0b), v5 = splat(lane3=c_f0b)
  const simde__m128 mA0 = LoadVecF128(base, 0x83475660u);
  const simde__m128 mA1 = LoadVecF128(base, 0x83475670u);
  const simde__m128 mA2 = LoadVecF128(base, 0x83475680u);
  const simde__m128 mA3 = LoadVecF128(base, 0x83475690u);

  const simde__m128 mB0 = LoadVecF128(base, 0x83475880u);
  const simde__m128 mB1 = LoadVecF128(base, 0x83475890u);
  const simde__m128 mB2 = LoadVecF128(base, 0x834758A0u);
  const simde__m128 mB3 = LoadVecF128(base, 0x834758B0u);

  const simde__m128 pt = LoadVecF128(base, obj + 16u);
  const simde__m128 ones = simde_mm_set1_ps(1.0f);

  ctx.fpscr.SetFlushMode(ctx.vscr.nj);

  simde__m128 pA = Vmadd(mA2, simde_mm_set1_ps(c_f0a), mA3);
  pA = Vmadd(simde_mm_set1_ps(c_f0b), mA1, pA);
  pA = Vmadd(simde_mm_set1_ps(c_f0b), mA0, pA);

  const simde__m128 wA = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(pA), 0x00));
  const simde__m128 rA0 = simde_mm_div_ps(ones, wA);
  simde__m128 rA = Vmadd(rA0, Vnmsub(wA, rA0, ones), rA0);
  const simde__m128 eA = Vnmsub(wA, rA, ones);
  const simde__m128 eqA = simde_mm_cmpeq_ps(rA, rA);
  rA = Vmadd(rA, eA, rA);
  const simde__m128 invA = simde_mm_castsi128_ps(simde_mm_or_si128(
      simde_mm_andnot_si128(simde_mm_castps_si128(eqA), simde_mm_castps_si128(rA0)),
      simde_mm_and_si128(simde_mm_castps_si128(eqA), simde_mm_castps_si128(rA))));
  const simde__m128 ndcA = simde_mm_mul_ps(pA, invA);

  const simde__m128 pt_z = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(pt), 0x55));
  const simde__m128 pt_y = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(pt), 0xAA));
  const simde__m128 pt_x = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(pt), 0xFF));

  simde__m128 pB = Vmadd(mB2, pt_z, mB3);
  pB = Vmadd(pt_y, mB1, pB);
  pB = Vmadd(pt_x, mB0, pB);

  const simde__m128 wB = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(pB), 0x00));
  const simde__m128 rB0 = simde_mm_div_ps(ones, wB);
  simde__m128 rB = Vmadd(rB0, Vnmsub(wB, rB0, ones), rB0);
  const simde__m128 eB = Vnmsub(wB, rB, ones);
  const simde__m128 eqB = simde_mm_cmpeq_ps(rB, rB);
  rB = Vmadd(rB, eB, rB);
  const simde__m128 invB = simde_mm_castsi128_ps(simde_mm_or_si128(
      simde_mm_andnot_si128(simde_mm_castps_si128(eqB), simde_mm_castps_si128(rB0)),
      simde_mm_and_si128(simde_mm_castps_si128(eqB), simde_mm_castps_si128(rB))));

  // Scalar f12 = ndcA.z (at -8(r1) = PPC word 2 = host lane 1!)
  alignas(16) float ndcA_arr[4];
  simde_mm_store_ps(ndcA_arr, ndcA);
  const float f12_f = ndcA_arr[1];

  ctx.fpscr.DisableFlushModeUnconditional();
  const double d_f12 = static_cast<double>(f12_f);
  const float f11_s = static_cast<float>(d_f12 * static_cast<double>(c_f11a));
  const float f10_s = static_cast<float>(d_f12 * static_cast<double>(c_f11b));
  ctx.fpscr.SetFlushMode(ctx.vscr.nj);

  // v0 = {lane0=f0b, lane1=f0b, lane2=f0b, lane3=f11_s} (check: -48=f0b,-44=f0b,-40=f0b,-36=f11_s)
  // After lvlx/vrlimi:
  //   v0_l: -36(r8)=f11_s -> lane3, -44(r9)=f0b -> lane2 (via v5), wait:
  //   line 10588: v0 = lvlx(-48)=f0b, v5 = lvlx(-44)=f0b -> v0[3]=f0b, v0[2]=f0b
  //   line 10591: v12 = lvlx(-36)=f11_s, v4 = lvlx(-40)=f0b -> v12[3]=f11_s, v12[2]=f0b
  //   line 10611: blend(v0, permute(v12, 78), 3) -> v0 = {lane0=f0b, lane1=f11_s, lane2=f0b, lane3=f0b}
  const simde__m128 v_bias = simde_mm_set_ps(c_f0b, c_f0b, f11_s, c_f0b);
  // Similarly v8: -48=f13, -44=f13, -40=f10_s, -36=f0b:
  //   v8 = lvlx(-48)=f13, v2 = lvlx(-44)=f13 -> v8[3]=f13, v8[2]=f13
  //   v7 = lvlx(-40)=f10_s, v1 = lvlx(-36)=f0b -> v7[3]=f10_s, v7[2]=f0b
  //   blend(v8, permute(v7, 78), 3) -> v8 = {lane0=f0b, lane1=f10_s, lane2=f13, lane3=f13}
  const simde__m128 v_lim = simde_mm_set_ps(c_f13, c_f13, f10_s, c_f0b);

  const simde__m128 ndcB = simde_mm_mul_ps(pB, invB);
  simde__m128 v = simde_mm_add_ps(ndcB, v_bias);
  const simde__m128 sign_mask = simde_mm_castsi128_ps(simde_mm_set1_epi32(static_cast<int>(0x80000000u)));
  v = simde_mm_andnot_ps(sign_mask, v);
  v = simde_mm_sub_ps(v, v_lim);
  v = simde_mm_max_ps(simde_mm_setzero_ps(), v);
  v = simde_mm_min_ps(ones, v);

  alignas(16) float v_arr[4];
  simde_mm_store_ps(v_arr, v);
  // -32(r1)=word0=lane3, -28(r1)=word1=lane2, -24(r1)=word2=lane1
  ctx.fpscr.DisableFlushModeUnconditional();
  const float sum2 = static_cast<float>(static_cast<double>(v_arr[1]) + static_cast<double>(v_arr[2]));
  const float sum3 = static_cast<float>(static_cast<double>(sum2) + static_cast<double>(v_arr[3]));
  return (static_cast<double>(sum3) == static_cast<double>(c_f0b)) ? 1u : 0u;
}

// ---------------------------------------------------------------------------
// 7. sub_8296E4D0: XAudio 256-sample channel matrix mixer
// ---------------------------------------------------------------------------
void NativeXAudioMix(PPCContext& ctx, uint8_t* base) {
  const uint32_t r27 = ctx.r3.u32;
  const uint32_t r29 = ctx.r4.u32;
  const uint32_t r28 = ctx.r5.u32;
  const uint32_t r1_orig = ctx.r1.u32;
  const uint64_t lr_orig = ctx.lr;

  // Save callee-saved regs that guest helpers might expect or that we use via stack frame.
  const uint32_t sp = r1_orig - 272u;
  StoreU32Raw(base, sp, r1_orig);
  ctx.r1.u32 = sp;

  ctx.r3.u64 = (r29 != 0u) ? (r29 - 8u) : 0u;
  ctx.r4.u64 = sp + 112u;
  ctx.lr = 0x8296E508u;
  sub_8296F598(ctx, base);
  if (ctx.r3.s32 < 0) {
    ctx.r1.u32 = r1_orig;
    ctx.lr = lr_orig;
    return;
  }

  const uint32_t r31_obj = (r28 != 0u) ? (r28 - 8u) : 0u;
  ctx.r3.u64 = r31_obj;
  ctx.r4.u64 = sp + 96u;
  ctx.lr = 0x8296E52Cu;
  sub_8296F598(ctx, base);
  if (ctx.r3.s32 < 0) {
    ctx.r1.u32 = r1_orig;
    ctx.lr = lr_orig;
    return;
  }

  if (LoadU8(base, r27 + 32u) == 1u) {
    StoreU8Raw(base, sp + 97u, LoadU8(base, r27 + 29u));
    ctx.r3.u64 = r31_obj;
    ctx.r4.u64 = sp + 96u;
    ctx.r5.s64 = 1;
    ctx.lr = 0x8296E558u;
    sub_8296F778(ctx, base);
  }
  if (ctx.r3.s32 < 0) {
    ctx.r1.u32 = r1_orig;
    ctx.lr = lr_orig;
    return;
  }

  ctx.lr = 0x8296E564u;
  __imp__KeRaiseIrqlToDpcLevel(ctx, base);
  const uint32_t irql = ctx.r3.u32;
  // r26 = -2097741824 - 14320 = 0x82F6C810
  const uint32_t lock_ea = 0x82F6C810u;
  const uint32_t cur_thr = ctx.r13.u32;
  uint32_t lock_cnt = LoadU32(base, lock_ea + 4u);
  if (lock_cnt == 0u || LoadU32(base, lock_ea + 8u) != cur_thr) {
    ctx.r3.u64 = lock_ea;
    ctx.lr = 0x8296E594u;
    __imp__KeAcquireSpinLockAtRaisedIrql(ctx, base);
    RbCheckPages(base, lock_ea + 8u, 5u);
    StoreU32Raw(base, lock_ea + 8u, cur_thr);
    StoreU8Raw(base, lock_ea + 12u, static_cast<uint8_t>(irql));
    lock_cnt = LoadU32(base, lock_ea + 4u);
  }
  RbCheckPages(base, lock_ea + 4u, 4u);
  StoreU32Raw(base, lock_ea + 4u, lock_cnt + 1u);

  const uint8_t map_count = LoadU8(base, r27 + 20u);
  const simde__m128i vmask = simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(kVecMaskL));

  if (map_count != 0u) {
    const float f26 = LoadF32(base, 0x82002150u);  // -2113929216 + 8528
    const float f27 = LoadF32(base, 0x822BCA50u);  // -2111045632 - 13744
    const float f28 = LoadF32(base, 0x8200214Cu);  // -2113929216 + 8524
    const float f29 = LoadF32(base, 0x8229B510u);  // -2111176704 - 19184
    const float f30 = LoadF32(base, 0x82002128u);  // -2113929216 + 8488
    const float f31 = LoadF32(base, 0x82299F3Cu);  // -2111176704 - 24772
    // PPC words [f31, f30, f29, f28] -> host lanes [f28, f29, f30, f31]
    const simde__m128 v_ramp = simde_mm_set_ps(f31, f30, f29, f28);

    uint32_t idx = 0;
    uint32_t off = 0;
    do {
      const uint32_t entry = LoadU32(base, r27 + 24u) + off;
      const uint32_t out_base = LoadU32(base, sp + 104u);
      const uint8_t out_ch_cnt = LoadU8(base, sp + 97u);
      const uint8_t in_ch_cnt = LoadU8(base, sp + 113u);
      const uint8_t out_ch = LoadU8(base, entry + 1u);
      const uint8_t in_ch = LoadU8(base, entry + 0u);
      const uint32_t dst_ea = out_base + (static_cast<uint32_t>(out_ch) << 10);
      const uint32_t src_ea = LoadU32(base, sp + 120u) + (static_cast<uint32_t>(in_ch) << 10);
      const float target_gain = LoadF32(base, entry + 8u);

      if (out_ch < out_ch_cnt) {
        if (in_ch < in_ch_cnt) {
          ctx.fpscr.DisableFlushMode();
          const float cur_gain = LoadF32(base, entry + 4u);
          const float delta = static_cast<float>(static_cast<double>(target_gain) - static_cast<double>(cur_gain));
          const float step1 = static_cast<float>(static_cast<double>(delta) * static_cast<double>(f27));
          const float step4 = static_cast<float>(static_cast<double>(step1) * static_cast<double>(f26));
          const uint8_t mode = LoadU8(base, r27 + 32u);

          ctx.fpscr.SetFlushMode(ctx.vscr.nj);
          simde__m128 v_gain = Vmadd(simde_mm_set1_ps(step1), v_ramp, simde_mm_set1_ps(cur_gain));
          const simde__m128 v_step4 = simde_mm_set1_ps(step4);
          const uint32_t dst_al = dst_ea & ~0xFu;
          const uint32_t src_al = src_ea & ~0xFu;
          RbCheckPages(base, dst_al, 1024u);
          uint8_t* dp = GuestPtr(base, dst_al);
          const uint8_t* sp_buf = GuestConstPtr(base, src_al);

          if (mode == 0u) {
            for (int k = 0; k < 64; ++k, dp += 16, sp_buf += 16) {
              const simde__m128 g = v_gain;
              v_gain = simde_mm_add_ps(v_gain, v_step4);
              const simde__m128 d_v = simde_mm_castsi128_ps(simde_mm_shuffle_epi8(
                  simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(dp)), vmask));
              const simde__m128 s_v = simde_mm_castsi128_ps(simde_mm_shuffle_epi8(
                  simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(sp_buf)), vmask));
              const simde__m128 res = Vmadd(s_v, g, d_v);
              simde_mm_store_si128(reinterpret_cast<simde__m128i*>(dp),
                                   simde_mm_shuffle_epi8(simde_mm_castps_si128(res), vmask));
            }
          } else {
            for (int k = 0; k < 64; ++k, dp += 16, sp_buf += 16) {
              const simde__m128 g = v_gain;
              v_gain = simde_mm_add_ps(v_gain, v_step4);
              const simde__m128 s_v = simde_mm_castsi128_ps(simde_mm_shuffle_epi8(
                  simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(sp_buf)), vmask));
              const simde__m128 res = simde_mm_mul_ps(s_v, g);
              simde_mm_store_si128(reinterpret_cast<simde__m128i*>(dp),
                                   simde_mm_shuffle_epi8(simde_mm_castps_si128(res), vmask));
            }
          }
          ctx.fpscr.DisableFlushModeUnconditional();
          RbCheckPages(base, entry + 4u, 4u);
          StoreF32Raw(base, entry + 4u, target_gain);
        } else {
          if (LoadU8(base, r27 + 32u) != 0u) {
            ctx.r3.u64 = dst_ea;
            ctx.r4.s64 = 0;
            ctx.r5.s64 = 1024;
            ctx.lr = 0x8296E750u;
            sub_82790270(ctx, base);
          }
        }
      }
      ++idx;
      off += 12u;
    } while (idx < LoadU8(base, r27 + 20u));
  } else if (r29 != r28) {
    uint8_t out_ch_cnt = LoadU8(base, sp + 97u);
    if (out_ch_cnt != 0u) {
      uint32_t ch = 0;
      uint32_t ch_off = 0;
      uint8_t in_ch_cnt = LoadU8(base, sp + 113u);
      uint32_t src_ea = LoadU32(base, sp + 120u);
      uint32_t dst_ea = LoadU32(base, sp + 104u);
      while (true) {
        if (ch < in_ch_cnt) {
          if (LoadU8(base, r27 + 32u) == 0u) {
            ctx.fpscr.SetFlushMode(ctx.vscr.nj);
            const uint32_t dst_al = dst_ea & ~0xFu;
            const uint32_t src_al = src_ea & ~0xFu;
            RbCheckPages(base, dst_al, 1024u);
            uint8_t* dp = GuestPtr(base, dst_al);
            const uint8_t* sp_buf = GuestConstPtr(base, src_al);
            for (int k = 0; k < 64; ++k, dp += 16, sp_buf += 16) {
              const simde__m128 d_v = simde_mm_castsi128_ps(simde_mm_shuffle_epi8(
                  simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(dp)), vmask));
              const simde__m128 s_v = simde_mm_castsi128_ps(simde_mm_shuffle_epi8(
                  simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(sp_buf)), vmask));
              const simde__m128 res = simde_mm_add_ps(s_v, d_v);
              simde_mm_store_si128(reinterpret_cast<simde__m128i*>(dp),
                                   simde_mm_shuffle_epi8(simde_mm_castps_si128(res), vmask));
            }
          } else {
            ctx.r3.u64 = dst_ea;
            ctx.r4.u64 = src_ea;
            ctx.r5.s64 = 1024;
            ctx.lr = 0x8296E7F0u;
            sub_8278FAE8(ctx, base);
          }
        } else {
          if (LoadU8(base, r27 + 32u) == 0u) {
            break;
          }
          ctx.r3.u64 = dst_ea;
          ctx.r4.s64 = 0;
          ctx.r5.s64 = 1024;
          ctx.lr = 0x8296E80Cu;
          sub_82790270(ctx, base);
        }
        ++ch;
        ch_off += 1024u;
        out_ch_cnt = LoadU8(base, sp + 97u);
        in_ch_cnt = LoadU8(base, sp + 113u);
        src_ea = ch_off + LoadU32(base, sp + 120u);
        dst_ea = ch_off + LoadU32(base, sp + 104u);
        if (ch >= out_ch_cnt) break;
      }
    }
  }

  uint32_t cur_lock = LoadU32(base, lock_ea + 4u);
  if (cur_lock != 0u && LoadU32(base, lock_ea + 8u) == cur_thr) {
    --cur_lock;
    RbCheckPages(base, lock_ea + 4u, 4u);
    StoreU32Raw(base, lock_ea + 4u, cur_lock);
    if (cur_lock == 0u) {
      const uint8_t saved_irql = LoadU8(base, lock_ea + 12u);
      RbCheckPages(base, lock_ea + 8u, 5u);
      StoreU8Raw(base, lock_ea + 12u, 0u);
      StoreU32Raw(base, lock_ea + 8u, 0u);
      ctx.r3.u64 = lock_ea;
      ctx.lr = 0x8296E874u;
      __imp__KeReleaseSpinLockFromRaisedIrql(ctx, base);
      ctx.r3.u64 = saved_irql;
      ctx.lr = 0x8296E87Cu;
      __imp__KfLowerIrql(ctx, base);
    }
  }
  ctx.r3.s64 = 0;
  ctx.r1.u32 = r1_orig;
  ctx.lr = lr_orig;
}

std::atomic<uint64_t> g_verify_err{0};

}  // namespace

REX_HOOK_RAW(sub_8275C7F8) {
  if (__builtin_expect(!g_enabled, 0)) {
    __imp__sub_8275C7F8(ctx, base);
    return;
  }
  NativeEmitDirtyScalars(ctx, base);
}

REX_HOOK_RAW(sub_8275C9B0) {
  if (__builtin_expect(!g_enabled, 0)) {
    __imp__sub_8275C9B0(ctx, base);
    return;
  }
  NativeEmitDirtyConstants64(ctx, base);
}

REX_HOOK_RAW(sub_82770990) {
  if (__builtin_expect(!g_enabled, 0)) {
    __imp__sub_82770990(ctx, base);
    return;
  }
  NativeFill96Loop(ctx, base);
}

REX_HOOK_RAW(sub_827799E8) {
  if (__builtin_expect(!g_enabled, 0)) {
    __imp__sub_827799E8(ctx, base);
    return;
  }
  NativeReset4Slots(ctx, base);
}

REX_HOOK_RAW(sub_82311FA8) {
  if (__builtin_expect(!g_enabled, 0)) {
    __imp__sub_82311FA8(ctx, base);
    return;
  }
  if (__builtin_expect(g_verify, 0)) {
    const uint32_t out_mat = ctx.r3.u32 & ~0xFu;
    const uint32_t out_det = ctx.r4.u32 & ~0xFu;
    PPCContext orig_ctx = ctx;
    NativeMatrixInverse(ctx, base);
    uint8_t nat_mat[64], nat_det[16];
    std::memcpy(nat_mat, GuestConstPtr(base, out_mat), 64);
    std::memcpy(nat_det, GuestConstPtr(base, out_det), 16);
    ctx = orig_ctx;
    __imp__sub_82311FA8(ctx, base);
    if (std::memcmp(nat_mat, GuestConstPtr(base, out_mat), 64) != 0 ||
        std::memcmp(nat_det, GuestConstPtr(base, out_det), 16) != 0) {
      if (g_verify_err.fetch_add(1) < 10) {
        REXLOG_ERROR("[hot_verify] sub_82311FA8 MISMATCH!");
      }
    }
    return;
  }
  NativeMatrixInverse(ctx, base);
}

REX_HOOK_RAW(sub_82627E08) {
  if (__builtin_expect(!g_enabled, 0)) {
    __imp__sub_82627E08(ctx, base);
    return;
  }
  if (__builtin_expect(g_verify, 0)) {
    PPCContext orig_ctx = ctx;
    const uint32_t nat_r3 = NativeFrustumTest(ctx, base);
    ctx = orig_ctx;
    __imp__sub_82627E08(ctx, base);
    if (nat_r3 != ctx.r3.u32) {
      if (g_verify_err.fetch_add(1) < 10) {
        REXLOG_ERROR("[hot_verify] sub_82627E08 MISMATCH: nat={} orig={}", nat_r3, ctx.r3.u32);
      }
    }
    return;
  }
  ctx.r3.u64 = NativeFrustumTest(ctx, base);
}

// ---------------------------------------------------------------------------
// 8. sub_82339498: Body/hair collision transform + indirect collider loop
// ---------------------------------------------------------------------------
void NativeCollisionLoop(PPCContext& ctx, uint8_t* base) {
  const uint32_t r1 = ctx.r1.u32;
  if (__builtin_expect((r1 & 0xFu) != 0u, 0)) {
    __imp__sub_82339498(ctx, base);
    return;
  }
  const uint32_t frame = r1 - 352u;
  StoreU32Raw(base, frame, r1);
  StoreU64Raw(base, frame + 400u, ctx.r7.u64);
  StoreU64Raw(base, frame + 408u, ctx.r8.u64);
  StoreU64Raw(base, frame + 416u, ctx.r9.u64);
  StoreU64Raw(base, frame + 424u, ctx.r10.u64);

  uint32_t list_ptr = ctx.r3.u32;
  if (!list_ptr) {
    return;
  }
  const uint32_t base_pos_ptr = ctx.r5.u32;
  const uint32_t delta_ptr = ctx.r6.u32;
  const uint64_t saved_lr = ctx.lr;

  const uint32_t zero_bits = LoadU32(base, 0x8217D2C4u);
  auto load_vec3 = [&](uint32_t a) -> simde__m128 {
    return simde_mm_castsi128_ps(simde_mm_set_epi32(
        static_cast<int>(LoadU32(base, a)),
        static_cast<int>(LoadU32(base, a + 4u)),
        static_cast<int>(LoadU32(base, a + 8u)),
        static_cast<int>(zero_bits)));
  };

  ctx.fpscr.SetFlushMode(ctx.vscr.nj);
  simde__m128 v_pos = simde_mm_add_ps(load_vec3(base_pos_ptr), load_vec3(delta_ptr));
  uint32_t collider_type = LoadU8(base, list_ptr + 1u);
  if (collider_type == 255u) {
    return;
  }

  const uint32_t fwd_mats = LoadU32(base, frame + 5860u);
  const uint32_t inv_mats = LoadU32(base, frame + 5856u);
  constexpr uint32_t kColliderTable = 0x82CE8F9Cu;

  uint32_t cur_bone = 255u;
  uint32_t hit_mask = 0u;
  uint32_t any_xform_back = 0u;
  const simde__m128i vmask = simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(kVecMaskL));

  auto load_mat_row = [&](uint32_t addr) -> simde__m128 {
    return simde_mm_castsi128_ps(simde_mm_shuffle_epi8(
        simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(GuestConstPtr(base, addr))), vmask));
  };

  ctx.r1.u32 = frame;
  do {
    const uint32_t bone = LoadU8(base, list_ptr);
    if (bone != cur_bone) {
      cur_bone = bone;
      const uint32_t mat_ptr = (bone >= 128u)
          ? (frame + 5136u + ((bone - 128u) << 6))
          : (fwd_mats + (bone << 6));
      ctx.fpscr.SetFlushMode(ctx.vscr.nj);
      const simde__m128 m0 = load_mat_row(mat_ptr + 0u);
      const simde__m128 m1 = load_mat_row(mat_ptr + 16u);
      const simde__m128 m2 = load_mat_row(mat_ptr + 32u);
      const simde__m128 m3 = load_mat_row(mat_ptr + 48u);
      const simde__m128 vx = simde_mm_shuffle_ps(v_pos, v_pos, 0xFF);
      const simde__m128 vy = simde_mm_shuffle_ps(v_pos, v_pos, 0xAA);
      const simde__m128 vz = simde_mm_shuffle_ps(v_pos, v_pos, 0x55);
      simde__m128 loc = simde_mm_add_ps(simde_mm_mul_ps(m2, vz), m3);
      loc = simde_mm_add_ps(simde_mm_mul_ps(vy, m1), loc);
      loc = simde_mm_add_ps(simde_mm_mul_ps(vx, m0), loc);
      simde_mm_store_si128(reinterpret_cast<simde__m128i*>(GuestPtr(base, frame + 96u)),
                           simde_mm_shuffle_epi8(simde_mm_castps_si128(loc), vmask));
      hit_mask = 0u;
    }

    const uint32_t fn = LoadU32(base, kColliderTable + (collider_type << 2));
    ctx.r3.u64 = frame + 96u;
    ctx.r4.u64 = list_ptr + 4u;
    ctx.lr = 0x82339650u;
    REX_CALL_INDIRECT_FUNC(fn);

    list_ptr += 28u;
    hit_mask |= ctx.r3.u32;
    collider_type = LoadU8(base, list_ptr + 1u);

    if (collider_type == 255u || (LoadU8(base, list_ptr) != cur_bone && hit_mask != 0u)) {
      const uint32_t inv_ptr = (cur_bone >= 128u)
          ? (frame + 4496u + ((cur_bone - 128u) << 6))
          : (inv_mats + (cur_bone << 6));
      ctx.fpscr.SetFlushMode(ctx.vscr.nj);
      const simde__m128 loc = load_mat_row(frame + 96u);
      const simde__m128 m0 = load_mat_row(inv_ptr + 0u);
      const simde__m128 m1 = load_mat_row(inv_ptr + 16u);
      const simde__m128 m2 = load_mat_row(inv_ptr + 32u);
      const simde__m128 m3 = load_mat_row(inv_ptr + 48u);
      const simde__m128 lx = simde_mm_shuffle_ps(loc, loc, 0xFF);
      const simde__m128 ly = simde_mm_shuffle_ps(loc, loc, 0xAA);
      const simde__m128 lz = simde_mm_shuffle_ps(loc, loc, 0x55);
      simde__m128 acc = simde_mm_add_ps(simde_mm_mul_ps(m2, lz), m3);
      acc = simde_mm_add_ps(simde_mm_mul_ps(ly, m1), acc);
      v_pos = simde_mm_add_ps(simde_mm_mul_ps(lx, m0), acc);
      any_xform_back = 1u;
    }
  } while (collider_type != 255u);

  ctx.r1.u32 = r1;
  ctx.lr = saved_lr;

  if (any_xform_back != 0u) {
    ctx.fpscr.DisableFlushMode();
    alignas(16) float out[4];
    simde_mm_store_ps(out, v_pos);
    const float bx = LoadF32(base, base_pos_ptr + 0u);
    const float by = LoadF32(base, base_pos_ptr + 4u);
    const float bz = LoadF32(base, base_pos_ptr + 8u);
    const float dx = static_cast<float>(static_cast<double>(out[3]) - static_cast<double>(bx));
    const float dy = static_cast<float>(static_cast<double>(out[2]) - static_cast<double>(by));
    const float dz = static_cast<float>(static_cast<double>(out[1]) - static_cast<double>(bz));
    RbCheckPages(base, delta_ptr, 12u);
    StoreF32Raw(base, delta_ptr + 0u, dx);
    StoreF32Raw(base, delta_ptr + 4u, dy);
    StoreF32Raw(base, delta_ptr + 8u, dz);
  }
}

REX_HOOK_RAW(sub_8296E4D0) {
  if (__builtin_expect(!g_enabled, 0)) {
    __imp__sub_8296E4D0(ctx, base);
    return;
  }
  NativeXAudioMix(ctx, base);
}

REX_HOOK_RAW(sub_82339498) {
  if (__builtin_expect(!g_enabled, 0)) {
    __imp__sub_82339498(ctx, base);
    return;
  }
  NativeCollisionLoop(ctx, base);
}
