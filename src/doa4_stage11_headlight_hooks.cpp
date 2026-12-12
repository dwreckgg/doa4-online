// Guest hook for Gambler's Paradise (Stage 0x11) per-fighter car-headlight callback (sub_825BF2A0).
// See doa4_stage11_headlight.h for the exact memory layout and overflow analysis.

#include <atomic>
#include <cstdint>
#include <mutex>

#include <rex/logging/log_category.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>

#include "doa4_stage11_headlight.h"
#include "generated/default/dead_or_alive_4_funcs.h"

extern "C" {
REX_EXTERN(__imp__sub_825BF2A0);
}

namespace {

namespace s11 = doa4::stage11_headlight;

std::mutex g_shadow_mutex;
s11::ShadowTable g_shadow;
std::atomic<bool> g_seeded{false};
std::atomic<uint32_t> g_logged_slots{0};
std::atomic<bool> g_logged_stack_skip{false};

}  // namespace

REX_HOOK_RAW(sub_825BF2A0) {
  const uint32_t slot = ctx.r3.u32;
  const uint32_t array_addr = ctx.r5.u32;

  if (array_addr == s11::kLightArrayAddr && !g_seeded.load(std::memory_order_acquire)) {
    std::lock_guard<std::mutex> lock(g_shadow_mutex);
    g_shadow.SeedTemplateIfNeeded(rex::memory::GuestPtr(base, s11::kLightArrayAddr));
    g_seeded.store(true, std::memory_order_release);
  }

  if (!s11::NeedsRedirect(slot, array_addr)) {
    __imp__sub_825BF2A0(ctx, base);
    return;
  }

  const uint64_t saved_r1 = ctx.r1.u64;
  const uint64_t saved_r5 = ctx.r5.u64;
  const s11::CallPlan plan = s11::PlanCall(slot, array_addr, ctx.r1.u32);
  if (plan.skip) {
    if (!g_logged_stack_skip.exchange(true, std::memory_order_relaxed)) {
      REXLOG_WARN(
          "[doa4][STAGE11] skipped Gambler's Paradise headlight callback for slot {} "
          "(unexpected guest r1={:#010x}) to protect 0x82bdfb18",
          slot, ctx.r1.u32);
    }
    return;
  }

  if (slot < 32u) {
    const uint32_t bit = 1u << slot;
    if ((g_logged_slots.fetch_or(bit, std::memory_order_relaxed) & bit) == 0u) {
      REXLOG_INFO(
          "[doa4][STAGE11] redirected Gambler's Paradise headlight light record for tag slot {} "
          "off 0x82bdfab0 (protects car bob curve at 0x82bdfb18)",
          slot);
    }
  }

  uint8_t* const scratch_ptr = rex::memory::GuestPtr(base, plan.scratch_addr);
  {
    std::lock_guard<std::mutex> lock(g_shadow_mutex);
    g_shadow.LoadIntoScratch(plan.extra_index, scratch_ptr);
  }
  rex::memory::store_and_swap<uint32_t>(rex::memory::GuestPtr(base, plan.new_r1), ctx.r1.u32);

  ctx.r1.u64 = plan.new_r1;
  ctx.r5.u64 = plan.adjusted_r5;
  __imp__sub_825BF2A0(ctx, base);
  ctx.r1.u64 = saved_r1;
  ctx.r5.u64 = saved_r5;

  {
    std::lock_guard<std::mutex> lock(g_shadow_mutex);
    g_shadow.SaveFromScratch(plan.extra_index, scratch_ptr);
  }
}
