// Kyoto in Bloom (Day & Night) water-reflection throttle lift.
//
// Retail Xbox 360 DOA4 sets a per-stage framerate-throttle flag whenever BOTH active fighters are in the 5-character
// set {Kasumi (5), Kokoro (10), Lei Fang (12), Brad Wong (19), Hitomi (21)}:
//   - Kyoto Day:   sub_82613B40 writes *(u32*)0x8317061C = 1; sub_82616768 skips full canal prop reflections and
//                  both fighter reflections (sub_8234F9A8(0, 1) / sub_8234F9A8(1, 1)) when non-zero.
//   - Kyoto Night: sub_82636C40 writes *(u32*)0x831718BC = 1; sub_82629398 skips the same reflection passes.
//
// On PC we lift the throttle inside the reflection render passes by temporarily zeroing the flag and restoring its
// exact prior 4 bytes before return, leaving guest .data (0x82B70000..0x835B0000) bit-identical for netplay.

#include <atomic>
#include <cstdint>
#include <cstring>

#include <rex/logging/log_category.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>

extern "C" {
REX_EXTERN(__imp__sub_82616768);
REX_EXTERN(__imp__sub_82629398);
}

namespace {

constexpr uint32_t kKyotoDayThrottleAddr = 0x8317061Cu;
constexpr uint32_t kKyotoNightThrottleAddr = 0x831718BCu;

struct ZeroU32Guard {
  uint8_t* ptr;
  uint32_t saved;
  ZeroU32Guard(uint8_t* base, uint32_t guest_addr) : ptr(rex::memory::GuestPtr(base, guest_addr)), saved(0) {
    std::memcpy(&saved, ptr, sizeof saved);
    if (saved != 0) {
      const uint32_t zero = 0;
      std::memcpy(ptr, &zero, sizeof zero);
    }
  }
  ~ZeroU32Guard() {
    if (saved != 0) std::memcpy(ptr, &saved, sizeof saved);
  }
  ZeroU32Guard(const ZeroU32Guard&) = delete;
  ZeroU32Guard& operator=(const ZeroU32Guard&) = delete;
};

std::atomic<bool> g_logged_day{false};
std::atomic<bool> g_logged_night{false};

}  // namespace

REX_HOOK_RAW(sub_82616768) {
  ZeroU32Guard guard(base, kKyotoDayThrottleAddr);
  if (guard.saved != 0 && !g_logged_day.exchange(true, std::memory_order_relaxed)) {
    REXLOG_INFO("[doa4][KYOTO] lifted Kyoto Day canal water-reflection throttle (0x{:08x})", kKyotoDayThrottleAddr);
  }
  __imp__sub_82616768(ctx, base);
}

REX_HOOK_RAW(sub_82629398) {
  ZeroU32Guard guard(base, kKyotoNightThrottleAddr);
  if (guard.saved != 0 && !g_logged_night.exchange(true, std::memory_order_relaxed)) {
    REXLOG_INFO("[doa4][KYOTO] lifted Kyoto Night canal water-reflection throttle (0x{:08x})", kKyotoNightThrottleAddr);
  }
  __imp__sub_82629398(ctx, base);
}
