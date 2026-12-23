// DOA4 application hooks — REAL FIXES ONLY.
//
// This file collects the guest-function overrides that are required for the
// recompiled title to make forward progress.  Diagnostic / scratch tracing
// belongs in `doa4_debug_hooks.cpp`.
//
// Each hook is annotated with what it does and *why* it is necessary.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

#include <rex/kernel/object/kernel_thread.h>
#include <rex/kernel/thread_state.h>
#include <rex/logging/log_category.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>

#include "doa2u_runtime.h"
#include "doa4_fiber_stop.h"
#include "doa4_intro_skip.h"
#include "doa4_lobby_tv.h"
#include "doa4_online_chat.h"
#include "doa4_online_item_block.h"
#include "doa4_sdk.h"
#include "doa4_spectator_toggle.h"
#include "doa4_thread_init.h"
#include "doa4_title_word.h"
#include "doa4_update_notice.h"
#include "generated/default/dead_or_alive_4_funcs.h"
#include "net/np_session.h"
#include "rollback/rb_announce.h"
#if defined(DOA4_ROLLBACK)
#include <algorithm>  // T16 fix 1 W12: HostFiberTable's sort and vector, inside the guard (the plain object gains nothing)
#include <vector>

#include "rollback/rb_driver.h"  // T15: FiberRecordsForRollback's declaration
#include "rollback/rb_heap.h"
#if defined(_WIN32)
#include <rex/savestate.h>

#include "rollback/rb_fiber.h"
#endif
#endif


namespace {

uint32_t Tid() {
  return doa4::sdk::CurrentThreadId();
}

uint32_t LoadU32(uint8_t* base, uint32_t guest_addr) {
  if (guest_addr == 0) return 0;
  return rex::memory::load_and_swap<uint32_t>(base + guest_addr);
}

}  // namespace

// ===========================================================================
// FIX 1 — DbgBreakPoint trampoline neutralizer.
//
// sub_82790420 is literally `b DbgBreakPoint`.  The record parser in
// sub_82881C38 hits it when it encounters invalid opcodes triggered by our
// zero-buffer shader bypass (FIX 2 below).  We let the parser skip past
// failed assertions instead of trapping.
// ===========================================================================
extern "C" {
REX_EXTERN(__imp__sub_82790420);
REX_EXTERN(__imp__sub_823BB470);
}

// "ONLINE" under the title logo (doa4_title_word.h): sub_823BB470(r3 = draw description) reserves a new 2D command and fills it
// from the description, which it only reads. Right after the logo's draw it runs once more for the word: the same description,
// so the same fade and scale, with the id and the centre changed for that one call and put back after, on the game's own
// thread. (Not one level down, in the resolver sub_823BF210: that is handed the command, so a second call overwrites the
// logo.) Both players' builds do this, so their guest memory stays equal.
namespace {
std::atomic<bool> g_title_word{false};

float LoadFloat(uint8_t* base, uint32_t address) {
  const uint32_t bits = rex::memory::load_and_swap<uint32_t>(base + address);
  float value;
  std::memcpy(&value, &bits, sizeof value);
  return value;
}
void StoreFloat(uint8_t* base, uint32_t address, float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, sizeof bits);
  rex::memory::store_and_swap<uint32_t>(base + address, bits);
}
}  // namespace

void doa4::title_word::EnableWordDraw() { g_title_word.store(true, std::memory_order_release); }

REX_HOOK_RAW(sub_823BB470) {
  const uint32_t draw = ctx.r3.u32;
  const uint32_t sprite = rex::memory::load_and_swap<uint32_t>(base + draw + 4);
  const bool visible = (rex::memory::load<uint8_t>(base + draw + 23) & 0x08) != 0;
  // MODE SELECT's DOA ONLINE caption on screen: the pad read drops A and START (doa4_online_item_block.h).
  doa4::online_item_block::Get().NoteDraw(sprite, visible, doa4::intro_skip::Frames());
  // The netplay title mask's latch (net/np_title_mask.h): the title logo arms it, Mode Select's item captions disarm it.
  // Nothing outside an np session.
  doa4::np::NoteTitleMaskSprite(sprite, visible);
  // The first title logo draw of the run (doa4_intro_skip.h): the intro skip's latch, set once, never reset.
  if (doa4::intro_skip::NoteSpriteDraw(sprite)) {
    REXLOG_INFO("[doa4][INTRO] first title logo draw at swap {} frame {} (lr {:08X}, {} thread {:#x})",
                doa4::intro_skip::Swaps(), doa4::intro_skip::Frames(), uint32_t(ctx.lr),
                doa4::sdk::IsMainGuestThread() ? "main" : "guest", Tid());
  }
  // The start-up update notice (doa4_update_notice.h): every submission with its draw bit (byte 23 & 0x08; the original
  // returns at once without drawing when it is clear). PRESS START (0x30001) drawn = the title on screen; a sprite id the
  // title never drew, submitted while a press on the title is pending, confirms that press (R105). Logged, capped: PRESS
  // START's draw-bit changes, each sprite id's first visible submission (the census), the confirming sprite.
  if (sprite == doa4::update_notice::kPressStartSprite || (visible && !doa4::update_notice::Title().Ended())) {
    const uint32_t swap = doa4::intro_skip::Swaps();
    const auto event = doa4::update_notice::Title().NoteDraw(sprite, visible, swap);
    using E = doa4::update_notice::TitleWatch::Event;
    static std::atomic<int> s_events{0}, s_new{0};
    if (event == E::kConfirmed) {
      REXLOG_INFO("[doa4][UPDATE] title: press confirmed by sprite {:#x} at swap {} frame {}", sprite, swap,
                  doa4::intro_skip::Frames());
    } else if (event == E::kNewSprite) {
      if (s_new.fetch_add(1) < 64)
        REXLOG_INFO("[doa4][UPDATE] sprite census: {:#x} first drawn at swap {}", sprite, swap);
    } else if (event != E::kNone && s_events.fetch_add(1) < 64) {
      REXLOG_INFO("[doa4][UPDATE] title: PRESS START {} at swap {} frame {}",
                  event == E::kFirstVisible ? "first drawn" : event == E::kHidden ? "draw bit clear" : "drawn again", swap,
                  doa4::intro_skip::Frames());
    }
  }
  // DOA ONLINE spectator camera icon (sprite 0x000201D9, submitted solely by sub_823CC4A0 after verifying
  // online mode, spectator role, and no overlay/menu hiding the match HUD). Pressing Xbox B / Kick (DOA4 bit
  // 0x20 without Start 0x100, and while online chat input is closed) toggles its visibility; purely a local 2D
  // draw skip on spectators.
  if (sprite == doa4::spectator::kCameraSpriteId) {
    static std::atomic<bool> s_hide_spectator_icon{false};
    static std::atomic<uint64_t> s_last_spectator_frame{UINT64_MAX};
    const uint64_t frame = doa4::intro_skip::Frames();
    if (s_last_spectator_frame.exchange(frame, std::memory_order_relaxed) != frame) {
      constexpr uint32_t kPadArrayBase = 0x831011E0u;
      constexpr uint32_t kPadStride = 44u;
      const bool chat_open = doa4::online_chat::IsChatInputOpen();
      for (uint32_t slot = 0; slot < 6; ++slot) {
        const uint32_t pad = kPadArrayBase + slot * kPadStride;
        const uint32_t held = LoadU32(base, pad);
        const uint32_t edge = LoadU32(base, pad + 8u);
        if (doa4::spectator::ShouldToggleCameraIcon(edge, held, chat_open)) {
          const bool hidden = !s_hide_spectator_icon.load(std::memory_order_relaxed);
          s_hide_spectator_icon.store(hidden, std::memory_order_relaxed);
          break;
        }
      }
    }
    if (s_hide_spectator_icon.load(std::memory_order_relaxed)) {
      ctx.r3.u64 = 0;
      return;
    }
  }
  if (!g_title_word.load(std::memory_order_acquire) || sprite != doa4::title_word::kLogoSprite) {
    __imp__sub_823BB470(ctx, base);
    return;
  }
  // Once, for the log's thread column: the word's brief change to the description has to be on the thread that hashes frames
  // (the session's checksum sweep over .data must never see it half done).
  static std::atomic<bool> s_logged{false};
  if (!s_logged.exchange(true)) REXLOG_INFO("[doa4][TITLE] first word draw, description at {:#x}", draw);
  const uint64_t lr = ctx.lr;
  const float x = LoadFloat(base, draw + 12), y = LoadFloat(base, draw + 16);
  __imp__sub_823BB470(ctx, base);
  const uint64_t result = ctx.r3.u64;
  const doa4::title_word::WordDraw word =
      doa4::title_word::WordDrawFor(x, y, LoadFloat(base, draw + 24), LoadFloat(base, draw + 28));
  rex::memory::store_and_swap<uint32_t>(base + draw + 4, word.id);
  StoreFloat(base, draw + 12, word.x);
  StoreFloat(base, draw + 16, word.y);
  ctx.r3.u64 = draw;
  __imp__sub_823BB470(ctx, base);
  rex::memory::store_and_swap<uint32_t>(base + draw + 4, doa4::title_word::kLogoSprite);
  StoreFloat(base, draw + 12, x);
  StoreFloat(base, draw + 16, y);
  ctx.r3.u64 = result;
  ctx.lr = lr;
}

REX_HOOK_RAW(sub_82790420) {
  static std::atomic<uint64_t> s_n{0};
  uint64_t n = s_n.fetch_add(1, std::memory_order_relaxed);
  if (n < 40 || (n % 1000) == 0) {
    REXLOG_INFO("[doa4][FIX][DbgBreak] sub_82790420 suppressed #{} tid={} lr={:#x}",
                n, Tid(), (uint32_t)ctx.lr);
  }
  ctx.r3.s64 = 0;
}

// ===========================================================================
// FIX 2 — CompiledShader getter (sub_828980E0) NULL-buffer bypass.
//
// When *(self+44) is NULL, the caller sub_82882968 reads *(NULL+0) as a
// state-block count and busy-loops in a pure-asm byte-swap.  We install a
// pointer to a one-time 16 KiB zero buffer (allocated from the GAME'S heap
// via sub_827930E0) so the caller reads count=0 and exits cleanly.
//
// Workaround, NOT a real shader-compile fix — unblocks the main thread so
// we can observe the next bottleneck.
// ===========================================================================
extern "C" {
REX_EXTERN(__imp__sub_828980E0);
REX_EXTERN(__imp__sub_827930E0);  // game's malloc: r3=size, r4=flags
}

namespace {

constexpr uint32_t kBypassBufBytes = 0x4000;  // 16 KiB

uint32_t GuestHeapAllocZero(PPCContext& ctx, uint8_t* base) {
  uint64_t saved_r3 = ctx.r3.u64;
  uint64_t saved_r4 = ctx.r4.u64;
  uint64_t saved_lr = ctx.lr;

  ctx.r3.s64 = kBypassBufBytes;
  ctx.r4.s64 = 0x64200000;
  ctx.lr = 0;
#if defined(DOA4_ROLLBACK)
  {
    // T12 (ruling H7): this buffer stays in the process heap; the RtlAllocateHeap hook does not route while the
    // scope lives (cleared on every path out). The call bypasses the XMemAlloc hook, so it carries no allocator ID.
    const ::doa4::rb::ProcessHeapScope process_heap_only;
    __imp__sub_827930E0(ctx, base);
  }
#else
  __imp__sub_827930E0(ctx, base);
#endif
  uint32_t addr = (uint32_t)ctx.r3.u64;

  ctx.r3.u64 = saved_r3;
  ctx.r4.u64 = saved_r4;
  ctx.lr = saved_lr;

  if (addr) {
    DOA4_RB_ANNOUNCE(base + addr, kBypassBufBytes);
    std::memset(base + addr, 0, kBypassBufBytes);
  }
  return addr;
}

}  // namespace

REX_HOOK_RAW(sub_828980E0) {
  static std::atomic<uint64_t> s_n{0};
  static std::atomic<uint64_t> s_bypass{0};
  uint64_t n = s_n.fetch_add(1, std::memory_order_relaxed);
  uint32_t self = (uint32_t)ctx.r3.u64;
  uint32_t lr = (uint32_t)ctx.lr;
  uint32_t cs = LoadU32(base, self + 44);
  if (cs == 0 && self != 0) {
    uint32_t buf = GuestHeapAllocZero(ctx, base);
    if (buf) {
      rex::memory::store_and_swap<uint32_t>(base + self + 44, buf);
      uint64_t b = s_bypass.fetch_add(1, std::memory_order_relaxed);
      if (b < 20 || (b % 100) == 0) {
        REXLOG_INFO("[doa4][FIX][CS] #{} self={:#x} +44 was NULL, installed buf={:#x} (lr={:#x})",
                    b, self, buf, lr);
      }
    } else {
      REXLOG_ERROR("[doa4][FIX][CS] #{} self={:#x} GuestHeapAlloc FAILED (lr={:#x})",
                   n, self, lr);
    }
  } else if (n < 20) {
    REXLOG_INFO("[doa4][FIX][CS] passthrough #{} tid={} self={:#x} *(self+44)={:#x} lr={:#x}",
                n, Tid(), self, cs, lr);
  }
  __imp__sub_828980E0(ctx, base);
}

// ===========================================================================
// FIX 3 — KiSwapContext via Win32 fibers (cooperative scheduler real-fix).
//
// sub_82793F80 is the title's KiSwapContext: save current PPC NV regs to
// the current fiber's save buffer (looked up via *(*(r13+256)+356)), load
// NV regs from r3's buffer, update KPCR's "current fiber" field, then
// `mtlr r7 ; b KeSetCurrentStackPointers` — which on real PPC performs a
// cross-stack jump into the destination fiber's saved LR.
//
// Our recompiler translates `blr` as plain C++ `return`, so the cross-stack
// jump is lost and execution falls back into the original C++ caller chain
// with the destination fiber's PPC register set grafted on. That doesn't
// run the destination fiber — at best it confuses the source's caller, at
// worst it AVs.
//
// Real fix: every guest fiber gets its own Win32 fiber (i.e. its own host
// stack). Our hook
//   1. invokes the original swap inline (which correctly saves outgoing NV
//      regs, loads incoming NV regs, updates KPCR, and calls
//      KeSetCurrentStackPointers — so ctx is left in destination-fiber
//      state); then
//   2. SwitchToFiber()s to the destination's host fiber so the destination
//      runs on its own C++ stack with ctx already containing its state.
//
// When the destination later yields back to us via the same hook, the
// SwitchToFiber call here resumes; ctx will have been re-loaded with our
// state by whoever switched us back in. We just return from the hook and
// the original recompiled caller chain continues.
//
// PPCContext is per-host-thread (lives in ThreadState, TLS-bound) and is
// SHARED across all fibers running on the same host thread — which is
// exactly the cooperative-scheduling model we want.
// ===========================================================================

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <poll.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <rex/platform/thread.h>
#endif

#include <mutex>
#include <thread>
#include <unordered_map>

extern "C" {
REX_EXTERN(__imp__sub_82793F80);  // original swap (unhooked alias)
}

namespace {

struct GuestFiber {
  void* host_fiber = nullptr;  // host fiber handle (HostFiberCurrent etc.)
  uint32_t buf = 0;            // guest save-buffer address (= map key)
  uint8_t* base = nullptr;     // captured for GuestFiberProc
  PPCContext* ctx = nullptr;   // host thread's guest context (shared by its fibers)
  bool is_initial = false;     // true if this represents the host thread's
                               // original stack (no GuestFiberProc — we just
                               // SwitchToFiber back to its handle on resume).
  bool dispatched = false;     // true once GuestFiberProc has dispatched the
                               // entry on this host fiber. Used to detect the
                               // guest reusing a save-buffer for a *fresh*
                               // fiber while our host fiber is still parked in
                               // the previous execution (see FIX 7).
};

std::mutex g_fiber_mu;
std::unordered_map<uint32_t, std::unique_ptr<GuestFiber>> g_fibers;

}  // namespace

#if defined(DOA4_ROLLBACK)
// T15 (ledger R214 K4): the registry's records (its keys, the guest fiber records) for the rollback driver's host block
// (rollback/rb_driver.h). Entries are never erased, so no liveness rule: a record's bytes copied at frame F and written
// back by a load of F are F's bytes. The premise (T15g fix 1, review W-M2): the guest fiber records live in the game
// heap, which is listed, so Load(F) has already put back those same bytes (a deleted fiber's record, still registered,
// included), and R216's committed check skips a page given back. A record in an unlisted heap would be reverted where
// design 6.4 says memory "stays as it is".
size_t doa4::rb::FiberRecordsForRollback(uint32_t* out, size_t cap) {
  std::lock_guard<std::mutex> lk(g_fiber_mu);
  size_t i = 0;
  for (const auto& entry : g_fibers) {
    if (i < cap) out[i] = entry.first;
    ++i;
  }
  return i;
}

// T16c (rulings Z5, RZ-6; ledger R288): the table itself for the judge (rollback/rb_driver.h), sorted ascending by
// buf (the map's key): unordered_map order can change on a rehash.
size_t doa4::rb::HostFiberTable(HostFiberEntry* out, size_t max) {
  std::lock_guard<std::mutex> lk(g_fiber_mu);
  const size_t count = g_fibers.size();
  if (out == nullptr) return count;
  std::vector<HostFiberEntry> all;
  all.reserve(count);
  for (const auto& entry : g_fibers) {
    all.push_back(HostFiberEntry{entry.first, entry.second->host_fiber, entry.second->is_initial});
  }
  std::sort(all.begin(), all.end(), [](const HostFiberEntry& a, const HostFiberEntry& b) { return a.buf < b.buf; });
  for (size_t i = 0; i < count && i < max; ++i) out[i] = all[i];
  return count;
}
#endif

// Diagnostic heartbeat lives in doa4_debug_hooks.cpp; we just notify it on
// each successful fiber resume so it can update its per-fiber tables.
extern "C" bool doa4_fiber_beat_enabled();
extern "C" void doa4_record_fiber_tick(uint32_t dst_buf, uint32_t entry_pc);
extern "C" void doa4_start_fiber_beat_thread();
extern "C" void doa4_record_fiber_swap_out(uint32_t out_buf, uint32_t lr, uint32_t r1,
                                           uint32_t r3, uint32_t host_tid);
extern "C" void doa4_record_fiber_swap_in(uint32_t dst_buf, uint32_t lr, uint32_t r1,
                                          uint32_t r3, uint32_t host_tid);

namespace {

// Per-host-thread: the fiber handle obtained from ConvertThreadToFiber
// on first entry to the swap hook. Represents the "initial" fiber — the
// scheduler / first guest fiber whose stack is the OS thread's original.
thread_local void* tls_initial_fiber = nullptr;

#if defined(_WIN32)
#define DOA4_FIBER_PROC WINAPI
#else
#define DOA4_FIBER_PROC
#endif
static void DOA4_FIBER_PROC GuestFiberProc(void* param);

// Host fiber primitives. Windows keeps its Win32 fibers; elsewhere the SDK's
// rex::thread::Fiber (ucontext), which XThread already uses to convert every
// guest thread, so Fiber::Current() is set when the swap hook first runs.
#if defined(DOA4_ROLLBACK)
// The rollback exe (T13, design 6.7, R-14; ledger R166): every guest fiber's host side is a flow of rb_fiber.h, a
// 1 MiB stack of ours switched by our routine, so SaveFibers / LoadFibers can copy and restore it. The OS thread stays
// the Win32 fiber XThread::Execute made (xthread.cpp:643-645); GetCurrentFiber() then returns that one handle for
// every flow, and nothing here reads it. A host fiber handle (GuestFiber::host_fiber, tls_initial_fiber) is a
// doa4::rb::FlowStack*. Create, delete and FIX 7's restart run under g_fiber_mu; rb_fiber's own registry lock is taken
// inside them, never the other way round, so no new lock order. The counts (T15g fix 1 F2, ledger R233): kFibNew and
// kFibDel are counted at the guest CreateFiber / DeleteFiber hooks (rb_list_glue.cpp), not at the host flows here; no
// counter is bound to rb_fiber's seam (a FIX 7 restart is put back by LoadFibers, so it needs no count).
void RbFlowEntry(void* param) { GuestFiberProc(param); }
void RbLogFlowError(const char* line) {
  REXLOG_ERROR("{}", line);
  ::rex::log::Flush();  // a guard failure aborts next
}
void* HostFiberCreate(GuestFiber* fs) {
  return doa4::rb::FlowCreate(&RbFlowEntry, fs);
}
// No caller in the rollback exe: FIX 7 restarts a flow in place (FlowRestart) instead of deleting it.
[[maybe_unused]] void HostFiberDelete(void* fiber) { doa4::rb::FlowDelete(static_cast<doa4::rb::FlowStack*>(fiber)); }
void* HostFiberCurrent() { return doa4::rb::CurrentFlow(); }
void HostFiberSwitch(void* fiber) { doa4::rb::SwitchTo(static_cast<doa4::rb::FlowStack*>(fiber)); }
void* HostFiberConvertThread() {
  // The log seam is bound here: the first call on any thread comes before any create or restart (DoFiberSwap calls
  // EnsureInitialFiber before GetOrCreateFiber and FIX 7). No Win32 call: the thread's initial flow, made once a thread.
  // No counting seam (T15g fix 1 F2): the guest fiber hooks count.
  doa4::rb::SetFlowLog(&RbLogFlowError);
  return doa4::rb::ConvertThread();
}
bool HostFiberDispatched(const GuestFiber* fs) {
  return fs->host_fiber != nullptr && doa4::rb::FlowUserFlag(static_cast<const doa4::rb::FlowStack*>(fs->host_fiber)) != 0;
}
#elif defined(_WIN32)
// 64 KiB host stack — fibers in DOA4 don't recurse deeply on the host side.
// (The commit size: the reserve is the exe's default stack reserve.)
constexpr size_t kHostFiberStack = 64 * 1024;
void* HostFiberCreate(GuestFiber* fs) { return CreateFiber(kHostFiberStack, &GuestFiberProc, fs); }
void HostFiberDelete(void* fiber) { DeleteFiber(fiber); }
void* HostFiberCurrent() { return GetCurrentFiber(); }
void HostFiberSwitch(void* fiber) { SwitchToFiber(fiber); }
void* HostFiberConvertThread() {
  void* fiber = ConvertThreadToFiber(nullptr);
  if (fiber) return fiber;
  DWORD err = GetLastError();
  if (err == ERROR_ALREADY_FIBER /* 1280 */) {
    // Host thread was already converted to a fiber by XThread::Execute().
    // Use the existing current fiber handle as our initial fiber.
    return GetCurrentFiber();
  }
  REXLOG_ERROR("[doa4][Fiber] ConvertThreadToFiber FAILED on tid={} err={}", Tid(), err);
  return nullptr;
}
#else
// A ucontext stack does not grow like a Win32 fiber's reserve, so it gets the
// 1 MiB a Windows fiber can grow to (the exe's default stack reserve).
constexpr size_t kHostFiberStack = 1024 * 1024;
void* HostFiberCreate(GuestFiber* fs) { return rex::platform::Fiber::Create(kHostFiberStack, &GuestFiberProc, fs); }
void HostFiberDelete(void* fiber) { static_cast<rex::platform::Fiber*>(fiber)->Destroy(); }
void* HostFiberCurrent() { return rex::platform::Fiber::GetCurrent(); }
void HostFiberSwitch(void* fiber) { rex::platform::Fiber::SwitchTo(static_cast<rex::platform::Fiber*>(fiber)); }
void* HostFiberConvertThread() {
  // Normally set by KernelThread::Execute(); a thread it did not start is converted here.
  if (void* fiber = rex::platform::Fiber::GetCurrent()) return fiber;
  void* fiber = rex::platform::Fiber::ConvertCurrentThread();
  if (!fiber) REXLOG_ERROR("[doa4][Fiber] ConvertCurrentThread FAILED on tid={}", Tid());
  return fiber;
}
#endif

// GuestFiberProc's park loop reads tls_initial_fiber after a switch that may come back on another OS thread. In the
// rollback exe (T13 fix 1, K2, review I1) the read goes through a noinline accessor, so the TLS slot is found again on
// the thread running then (as rb_fiber.cpp reads its own thread_locals; observation 0919): the compiler hoisted the
// slot's address out of the loop. The plain exes expand to today's tokens (the plain object stays the same).
#if defined(DOA4_ROLLBACK)
[[gnu::noinline]] void* LoadTlsInitialFiber() { return tls_initial_fiber; }
#define DOA4_TLS_INITIAL_FIBER() LoadTlsInitialFiber()
#else
#define DOA4_TLS_INITIAL_FIBER() tls_initial_fiber
#endif

GuestFiber* GetOrCreateFiber(uint32_t buf, uint8_t* base, PPCContext* ctx) {
  // Fibers are never removed from g_fibers (RecreateHostFiber mutates host_fiber in place), so a small thread-local
  // direct-mapped cache avoids g_fiber_mu + unordered_map on >99.9% of cooperative swaps.
  struct FiberCacheEntry {
    uint32_t buf = 0;
    GuestFiber* ptr = nullptr;
  };
  constexpr uint32_t kCacheMask = 31;
  thread_local FiberCacheEntry t_cache[kCacheMask + 1];
  auto& slot = t_cache[(buf >> 4) & kCacheMask];
  if (slot.buf == buf && slot.ptr != nullptr) return slot.ptr;

  std::lock_guard<std::mutex> lk(g_fiber_mu);
  auto it = g_fibers.find(buf);
  if (it != g_fibers.end()) {
    slot = {buf, it->second.get()};
    return slot.ptr;
  }
  auto p = std::make_unique<GuestFiber>();
  p->buf = buf;
  p->base = base;
  p->ctx = ctx;
  p->host_fiber = HostFiberCreate(p.get());
  if (!p->host_fiber) {
    REXLOG_ERROR("[doa4][Fiber] CreateFiber FAILED for buf={:#x}", buf);
  }
  GuestFiber* raw = p.get();
  g_fibers.emplace(buf, std::move(p));
  REXLOG_DEBUG("[doa4][Fiber] created fiber for buf={:#x} host={:p}", buf, raw->host_fiber);
  slot = {buf, raw};
  return raw;
}

// FIX 7 — recreate a stale host fiber when the guest re-dispatches its buffer.
// The guest reuses a KiSwapContext save-buffer address for a brand-new fiber
// (fresh stack top, bootstrap LR). Our host fiber for that buffer is still
// parked deep in the PREVIOUS execution. SwitchToFiber-ing into it would resume
// that old C++ call chain with the new (fresh) ctx.r1, so every guest epilogue
// unwinds from the wrong stack pointer (observed: sub_824F3448 restores r31
// from the wrong slot -> 0 -> null store crash on the title screen). Tear down
// the parked host fiber and create a clean one so GuestFiberProc runs the new
// entry from scratch. The abandoned execution's guest state was already
// discarded by the guest when it reinitialised the buffer.
void RecreateHostFiber(GuestFiber* fs) {
  std::lock_guard<std::mutex> lk(g_fiber_mu);
#if defined(DOA4_ROLLBACK)
  // T13 (design 6.7, R-14): the same flow and block, its initial frame made again in place; a new serial, user_flag
  // (dispatched) cleared; FlowRestart's kFibDel / kFibNew go to rb_fiber's counting seam, which the product leaves
  // unbound since T15g fix 1 F2 (not counted). No FlowCreate or FlowDelete here.
  void* old = fs->host_fiber;
  void* fresh = old;
  if (!doa4::rb::FlowRestart(static_cast<doa4::rb::FlowStack*>(old), &RbFlowEntry, fs)) {
    REXLOG_ERROR("[doa4][Fiber][FIX7] FlowRestart REFUSED for buf={:#x} (null, initial, free or running); keeping old",
                 fs->buf);
    return;
  }
#else
  void* old = fs->host_fiber;
  void* fresh = HostFiberCreate(fs);
  if (!fresh) {
    REXLOG_ERROR("[doa4][Fiber][FIX7] CreateFiber FAILED recreating buf={:#x}; keeping old", fs->buf);
    return;
  }
  fs->host_fiber = fresh;
  fs->dispatched = false;
  if (old) HostFiberDelete(old);  // old is parked (not current/running) -> safe
#endif
  static std::atomic<uint64_t> s_n{0};
  uint64_t n = s_n.fetch_add(1, std::memory_order_relaxed);
  if (n < 40 || (n % 200) == 0) {
    REXLOG_INFO("[doa4][Fiber][FIX7] #{} recreated stale host fiber for buf={:#x} "
                "(old={:p} new={:p})", n, fs->buf, old, fresh);
  }
}

void EnsureInitialFiber(uint32_t out_buf, uint8_t* base, PPCContext* ctx) {
  if (tls_initial_fiber) return;
  tls_initial_fiber = HostFiberConvertThread();
  if (!tls_initial_fiber) return;
  REXLOG_DEBUG("[doa4][Fiber] host tid={} converted to fiber={:p}, initial buf={:#x}",
               Tid(), tls_initial_fiber, out_buf);
  if (out_buf) {
    std::lock_guard<std::mutex> lk(g_fiber_mu);
    if (g_fibers.find(out_buf) == g_fibers.end()) {
      auto p = std::make_unique<GuestFiber>();
      p->buf = out_buf;
      p->base = base;
      p->ctx = ctx;
      p->is_initial = true;
      p->host_fiber = tls_initial_fiber;
      g_fibers.emplace(out_buf, std::move(p));
    }
  }
}

// Set by GuestFiberProc once a thread stop (window closed, or the guest thread ended itself) unwound a guest fiber.
std::atomic<bool> g_stop_met_on_fiber{false};

void DoFiberSwap(PPCContext& ctx, uint8_t* base) {
  uint32_t dst_buf = (uint32_t)ctx.r3.u64;
  if (!dst_buf) {
    __imp__sub_82793F80(ctx, base);
    return;
  }

  const bool beat = doa4_fiber_beat_enabled();
  if (beat) doa4_start_fiber_beat_thread();

  uint32_t kpcr = LoadU32(base, ctx.r13.u32 + 256);
  uint32_t out_buf = kpcr ? LoadU32(base, kpcr + 356) : 0;
  EnsureInitialFiber(out_buf, base, &ctx);

  GuestFiber* dst = GetOrCreateFiber(dst_buf, base, &ctx);
  dst->ctx = &ctx;

  // Record the outgoing fiber's last guest state BEFORE the swap overwrites
  // ctx — this is what powers the freeze-dump / per-fiber gap diagnostics.
  uint32_t host_tid = 0;
  if (beat) {
    host_tid = Tid();
    if (out_buf) {
      doa4_record_fiber_swap_out(out_buf, (uint32_t)ctx.lr, ctx.r1.u32, ctx.r3.u32, host_tid);
    }
  }

  // Let the original swap do all the bookkeeping: save outgoing NV regs to
  // out_buf, load NV regs from dst_buf, update KPCR's current-fiber pointer
  // to dst_buf, and call KeSetCurrentStackPointers which sets ctx.r1 to
  // dst's guest stack pointer. After this returns, ctx is in destination
  // state.
  __imp__sub_82793F80(ctx, base);

  if (beat) {
    doa4_record_fiber_tick(dst_buf, ctx.r31.u32);
    doa4_record_fiber_swap_in(dst_buf, (uint32_t)ctx.lr, ctx.r1.u32, ctx.r3.u32, host_tid);
  }

  // FIX 7: the guest is dispatching this buffer FRESH (bootstrap LR) but our
  // host fiber for it is still parked in a previous execution. Resuming it
  // would run the old chain with the new stack pointer -> corruption. Recreate
  // a clean host fiber so GuestFiberProc runs the new entry from scratch.
#if defined(DOA4_ROLLBACK)
  if ((uint32_t)ctx.lr == 0x82793F70u && HostFiberDispatched(dst) && !dst->is_initial &&
      dst->host_fiber != HostFiberCurrent()) {
#else
  if ((uint32_t)ctx.lr == 0x82793F70u && dst->dispatched && !dst->is_initial &&
      dst->host_fiber != HostFiberCurrent()) {
#endif
    RecreateHostFiber(dst);
  }

  // If destination is the fiber we're already running, nothing to do.
  if (!dst->host_fiber || dst->host_fiber == HostFiberCurrent()) {
    return;
  }

  // Actually transfer host execution to the destination fiber's stack.
  // When some other fiber later switches back to us, SwitchToFiber resumes
  // here with ctx already loaded by that swapper to our state.
  HostFiberSwitch(dst->host_fiber);

  // A stop met on another fiber (GuestFiberProc) goes on here, on the thread's first fiber: thrown again, it reaches the
  // SDK's catch at the thread's entry. On any other fiber it ends that fiber's body the same way. The flag keeps the
  // swap as cheap as it was: it is false until a thread is being stopped.
  if (g_stop_met_on_fiber.load(std::memory_order_acquire)) rex::kernel::KernelThread::CheckStop();
}

static void DOA4_FIBER_PROC GuestFiberProc(void* param) {
  GuestFiber* fs = (GuestFiber*)param;
  auto* ts = rex::kernel::ThreadState::Get();
  PPCContext& ctx = *(fs->ctx ? fs->ctx : ts->GetContext());
  uint8_t* base = fs->base;

  REXLOG_DEBUG("[doa4][Fiber] proc start buf={:#x} lr={:#x} r1={:#x} r3={:#x} r31={:#x}",
               fs->buf, (uint32_t)ctx.lr, ctx.r1.u32, ctx.r3.u32, ctx.r31.u32);

  // The original swap has already loaded the fiber's saved state into ctx.
  // Only a buffer whose saved LR is the bootstrap sub_82793F70 is a *fresh*
  // fiber (one that hasn't run yet). For those we need to dispatch the entry
  // function (ctx.r31) ourselves; for anything else, the fiber was
  // previously running on a different host stack we never knew about, and
  // the only sensible thing is to park here -- the title shouldn't actually
  // SwitchToFiber to such a buffer since we register every fiber the first
  // time we see it, but we guard just in case.
  if ((uint32_t)ctx.lr == 0x82793F70u) {
    uint32_t entry = ctx.r31.u32;
    uint32_t arg = LoadU32(base, fs->buf + 0);
    ctx.r3.s64 = (int32_t)arg;
    ctx.ctr.u64 = entry;
    ctx.lr = 0;
#if defined(DOA4_ROLLBACK)
    // T13: FIX 7's mark lives in the flow (user_flag), so SaveFibers / LoadFibers carry it.
    doa4::rb::SetFlowUserFlag(static_cast<doa4::rb::FlowStack*>(fs->host_fiber), 1);
#else
    fs->dispatched = true;  // FIX 7: mark this host fiber as carrying a live
                            // dispatch so a later fresh reuse of the buffer
                            // recreates it instead of resuming this chain.
#endif

    int stop_code = 0;
    if (doa4::FiberBodyStopped<rex::ThreadStop>([&] { REX_CALL_INDIRECT_FUNC(ctx.ctr.u32); }, &stop_code)) {
      REXLOG_INFO("[doa4][Fiber] buf={:#x} the thread is stopping (code {}); the first fiber ends it", fs->buf, stop_code);
      rex::kernel::KernelThread::GetCallingThread()->RequestStop(stop_code);
      g_stop_met_on_fiber.store(true, std::memory_order_release);
    } else {
      REXLOG_ERROR("[doa4][Fiber] buf={:#x} body returned (entry={:#x} arg={:#x}); parking",
                   fs->buf, entry, arg);
    }
  } else {
    REXLOG_ERROR("[doa4][Fiber] buf={:#x} GuestFiberProc on non-fresh fiber (lr={:#x}); parking",
                 fs->buf, (uint32_t)ctx.lr);
  }

  // Fibers MUST NOT let their proc return. Park forever, yielding to the
  // initial fiber so the rest of the title can keep running.
  while (true) {
    if (DOA4_TLS_INITIAL_FIBER() && DOA4_TLS_INITIAL_FIBER() != HostFiberCurrent()) {
      HostFiberSwitch(DOA4_TLS_INITIAL_FIBER());
    } else {
#if defined(_WIN32)
      Sleep(1000);
#else
      std::this_thread::sleep_for(std::chrono::seconds(1));
#endif
    }
  }
}

}  // namespace

REX_HOOK_RAW(sub_82793F80) { DoFiberSwap(ctx, base); }

// ===========================================================================
// FIX 4 — Secondary KiSwapContext entry point `sub_827925E8`.
//
// The title has a second fiber-swap symbol that shares the same calling
// convention and semantics as sub_82793F80 (it's a sibling trampoline,
// reached via a different call site). It hits the same `blr`-vs-`return`
// mismatch problem and needs the same Win32-fiber treatment as FIX 3.
// Route it through the shared DoFiberSwap helper.
// ===========================================================================
REX_HOOK_RAW(sub_827925E8) { DoFiberSwap(ctx, base); }

// ===========================================================================
// FIX 5 — Optional-callback gate `sub_82A04560` (root cause of black screen).
//
// The function dispatches through a function-pointer slot at guest 0x835A5008:
//     lis  r4, -31910        ; r4 = 0x835A0000
//     lwz  r0, 20488(r4)     ; r0 = *(0x835A5008)
//     cmpwi r0, 0
//     mtctr r0
//     bnectr                 ; tail-call if non-zero
//     ;; falls off the end without touching r3
//
// The slot is never written by any PPC code in the title — it ships NULL
// (typical "optional validation/perf-trace callback" idiom). The fall-through
// path leaves r3 untouched, so callers see whatever r3 they passed in.
//
// The SSM shader-bytecode loader `sub_8290DDA0` uses this as a gate:
//     addi  r3, r31, 16
//     bl    0x82a04560
//     cmpwi r3, 0
//     bne   error_path       ; skips `bl 0x82897FB8` (SetBytecode)
// Because the gate's r3 stays as `self+16` (non-zero), the setter is never
// called, `*(self+44)` stays NULL, and FIX 2's zero-buffer bypass kicks in —
// giving the GPU stub shader bytecode and a permanently black framebuffer.
//
// The correct semantics for an empty callback slot is "no callback installed
// → success (0)". Override the function to return r3=0 in that case.
// ===========================================================================
extern "C" {
REX_EXTERN(__imp__sub_82A04560);
}

REX_HOOK_RAW(sub_82A04560) {
  constexpr uint32_t kSlot = 0x835A5008;
  uint32_t slot = LoadU32(base, kSlot);
  if (slot == 0) {
    static std::atomic<uint64_t> s_n{0};
    uint64_t n = s_n.fetch_add(1, std::memory_order_relaxed);
    if (n < 8 || (n & 0xFFFF) == 0) {
      REXLOG_INFO("[doa4][FIX][CbGate] sub_82A04560 #{} slot empty -> r3=0 (lr={:#x})",
                  n, (uint32_t)ctx.lr);
    }
    ctx.r3.s64 = 0;
    return;
  }
  __imp__sub_82A04560(ctx, base);
}

// NOTE: a former "FIX 6" hooked MmDeleteKernelStack to retain (never free)
// kernel stacks, on the theory that the Start-screen crash was a reaped-while-
// yielded stack. That theory was DISPROVEN (the stack was intact; the real bug
// was stale host-fiber reuse, fixed in FIX 7 in this file). The retain hook
// never fired before the crash and only risked leaking the 0x70000000 stack
// heap over long sessions, so it has been removed — kernel stacks free normally.

// ===========================================================================
// FIX 8 — sub_8279CDF8 missing-epilogue ABI repair (snapshot-save crash).
//
// sub_8279CDF8 (a vtable method used by the snapshot/photo save path) was
// recompiled WITHOUT its function epilogue: it ends with `bl sub_82A04220` and
// then returns, never restoring r1, r31, or lr (compare the very next function
// sub_8279CE30, which restores them). sub_82A04220 is an ordinary function that
// returns normally, so this is a genuine codegen miss, not a tail call. The
// result: sub_8279CDF8 returns to its caller (sub_827DD6D0) with the stack
// pointer and non-volatile registers clobbered. sub_827DD6D0 then does
// `stw r29,420(r30)` with r30 no longer the object -> AV writing guest 0x1a4.
//
// Per the PPC ABI a normal call must preserve r1, lr and the non-volatile GPRs
// (r14-r31). We enforce exactly that: snapshot them on entry, run the (buggy)
// recompiled body for its side effects, then restore them. r3 (return value) is
// left as-is; the sole caller overwrites r3 immediately, so it doesn't matter.
// ===========================================================================
extern "C" {
REX_EXTERN(__imp__sub_8279CDF8);
}

REX_HOOK_RAW(sub_8279CDF8) {
  const uint32_t s_r1 = ctx.r1.u32;
  const uint64_t s_lr = ctx.lr;
  const uint64_t s_r14 = ctx.r14.u64, s_r15 = ctx.r15.u64, s_r16 = ctx.r16.u64,
                 s_r17 = ctx.r17.u64, s_r18 = ctx.r18.u64, s_r19 = ctx.r19.u64,
                 s_r20 = ctx.r20.u64, s_r21 = ctx.r21.u64, s_r22 = ctx.r22.u64,
                 s_r23 = ctx.r23.u64, s_r24 = ctx.r24.u64, s_r25 = ctx.r25.u64,
                 s_r26 = ctx.r26.u64, s_r27 = ctx.r27.u64, s_r28 = ctx.r28.u64,
                 s_r29 = ctx.r29.u64, s_r30 = ctx.r30.u64, s_r31 = ctx.r31.u64;

  __imp__sub_8279CDF8(ctx, base);

  ctx.r1.u32 = s_r1;  ctx.lr = s_lr;
  ctx.r14.u64 = s_r14; ctx.r15.u64 = s_r15; ctx.r16.u64 = s_r16; ctx.r17.u64 = s_r17;
  ctx.r18.u64 = s_r18; ctx.r19.u64 = s_r19; ctx.r20.u64 = s_r20; ctx.r21.u64 = s_r21;
  ctx.r22.u64 = s_r22; ctx.r23.u64 = s_r23; ctx.r24.u64 = s_r24; ctx.r25.u64 = s_r25;
  ctx.r26.u64 = s_r26; ctx.r27.u64 = s_r27; ctx.r28.u64 = s_r28; ctx.r29.u64 = s_r29;
  ctx.r30.u64 = s_r30; ctx.r31.u64 = s_r31;

  static std::atomic<uint64_t> s_n{0};
  uint64_t n = s_n.fetch_add(1, std::memory_order_relaxed);
  if (n < 8) {
    REXLOG_INFO("[doa4][FIX8] sub_8279CDF8 #{} NV/SP restored (r1={:#x} r30={:#x} r31={:#x})",
                n, s_r1, (uint32_t)s_r30, (uint32_t)s_r31);
  }
}

// NOTE: a former "FIX 9" hooked the pool allocator sub_827962D0 to bypass its
// per-heap process-type KeBugCheck(0xF4) guard by transiently clearing the
// 0x40000 "process-restricted" flag bit. It was superseded by FIX 11 below,
// which fixes the shared root (KeGetCurrentProcessType) and so covers ALL the
// sibling allocators that carry the same guard. FIX 9 was removed to drop its
// per-allocation overhead on that hot path.

// ===========================================================================
// FIX 10 — image decoder graceful-fail on format mismatch (snapshot save).
//
// Saving a snapshot must decode the game's embedded 64x64 PNG save-icon. The
// image loader sub_827A26F0 AUTO-DETECTS the format by trying each decoder in a
// fixed order (format list {0,5,4,1,3,8,7,2,6}); a decoder that returns a
// negative value means "not my format — try the next one".
//
// Format 1 in that list is sub_8279FAA8, the JPEG decoder. When handed the PNG
// it correctly detects the mismatch and heads for its E_FAIL (0x80004005)
// return — but on the way out its finalize step (sub_827DBB50 -> sub_827DB998)
// UNCONDITIONALLY dereferences the decoder's output-stream object at
// session+0x1A8 (offset 424). On an aborted/failed decode that object was never
// created, so the field is NULL and sub_827DB998 faults (observed: AV read at
// guest 0x0). That crash happens *instead of* the clean E_FAIL return, so the
// auto-detect loop never advances to the PNG decoder later in the list.
//
// (The earlier-tried decoders 0/5/4 already fail gracefully on the PNG — that's
// how execution even reaches format 1 — so only the JPEG path is broken.)
//
// sub_827DB998 exists solely to flush that output-stream object; when it is NULL
// there is nothing to flush. Skip the whole function in that case, letting the
// JPEG decoder return E_FAIL cleanly so format auto-detect proceeds to (and
// succeeds with) the PNG decoder. The normal success path always has a valid
// +424 object, so it is unaffected.
// ===========================================================================
extern "C" {
REX_EXTERN(__imp__sub_827DB998);
}

REX_HOOK_RAW(sub_827DB998) {
  const uint32_t session = ctx.r3.u32;
  if (session && LoadU32(base, session + 424) == 0) {
    static std::atomic<uint64_t> s_n{0};
    uint64_t n = s_n.fetch_add(1, std::memory_order_relaxed);
    if (n < 8) {
      REXLOG_INFO("[doa4][FIX10] sub_827DB998 skipped: session={:#x} +424 NULL "
                  "(aborted decode, nothing to flush) (lr={:#x})",
                  session, (uint32_t)ctx.lr);
    }
    return;  // leave r3 as-is; caller ignores it and proceeds to E_FAIL return
  }
  __imp__sub_827DB998(ctx, base);
}

// ===========================================================================
// FIX 11 — KeGetCurrentProcessType returns the title process type (generalizes
// FIX 9).
//
// The title's pool-allocator family guards every "process-restricted" heap
// (flag bit 0x40000 at heap+0x14) with:
//     if (KeGetCurrentProcessType() != *(heap+0x17B)) KeBugCheckEx(0xF4, ...)
// This guard appears in SEVERAL sibling allocators (recomp.45 has KeBugCheckEx
// sites at ~0x827963xx [FIX 9's sub_827962D0], 0x82796C28, and more), so the
// surgical per-function flag-clear in FIX 9 only covered one of them and the
// snapshot save still bugchecked from a different allocator.
//
// All of the title's heaps are owned by the title process (observed owner type =
// X_PROCTYPE_USER = 1). The panic happens only because rexglue's
// KeGetCurrentProcessType reads the per-thread KTHREAD.process_type (or
// processtype_value_in_dpc when a DPC/APC frame is active), which on the save
// path doesn't equal the title type. In a single-title recompilation the
// "current process" is ALWAYS the title, so the correct return is simply the
// title process type. Overriding the import to return it satisfies every such
// guard at once (and is what the per-thread value should already be).
// ===========================================================================
extern "C" {
REX_EXTERN(__imp__KeGetCurrentProcessType);
}

REX_HOOK_RAW(KeGetCurrentProcessType) {
  ctx.r3.u64 = 1;  // X_PROCTYPE_USER (single-title recompilation)
}

// ===========================================================================
// FIX 12 — JPEG decoder rejects non-JPEG input up front (snapshot save).
//
// Saving a snapshot decodes the game's embedded 64x64 PNG save-icon through an
// auto-detect image loader (sub_827A26F0) that tries each decoder in turn and
// expects a negative return to mean "not my format, try the next". Format 1 is
// sub_8279FAA8, the JPEG decoder (r3=loader ctx, r4=input buffer, r5=size).
//
// On the PNG, sub_8279FAA8 does NOT bail at its `FF D8` SOI check — it keeps
// going, interpreting PNG bytes as JPEG markers/segment-lengths. A segment
// handler (sub_827DC5F0) then reads a bogus 16-bit length, walks off into a
// wild pointer, and does an out-of-bounds store (observed: AV write at random
// guest addresses; also previously a NULL deref in finalize, see FIX 10). So
// the decoder crashes instead of returning its own E_FAIL, and auto-detect
// never reaches the PNG decoder.
//
// A JPEG file ALWAYS begins with the SOI marker 0xFF 0xD8. Reject any input
// that doesn't, returning sub_8279FAA8's own failure code (E_FAIL 0x80004005,
// negative) so the loader advances to the next decoder (the PNG one). Genuine
// JPEGs (0xFF 0xD8 ...) still run the real decoder unchanged.
// ===========================================================================
extern "C" {
REX_EXTERN(__imp__sub_8279FAA8);
}

REX_HOOK_RAW(sub_8279FAA8) {
  const uint32_t buf = ctx.r4.u32;
  const uint32_t size = ctx.r5.u32;
  if (buf && size >= 2) {
    uint8_t b0 = base[buf];
    uint8_t b1 = base[buf + 1];
    if (!(b0 == 0xFF && b1 == 0xD8)) {  // not a JPEG (SOI marker missing)
      static std::atomic<uint64_t> s_n{0};
      uint64_t n = s_n.fetch_add(1, std::memory_order_relaxed);
      if (n < 8) {
        REXLOG_INFO("[doa4][FIX12] sub_8279FAA8 not-a-JPEG (magic {:#04x} {:#04x}) -> "
                    "E_FAIL so auto-detect tries next decoder (buf={:#x} size={:#x})",
                    b0, b1, buf, size);
      }
      ctx.r3.u64 = 0x80004005;  // E_FAIL (negative) = "not my format, try next"
      return;
    }
  }
  __imp__sub_8279FAA8(ctx, base);
}

// ===========================================================================
// FIX 13 — the loader thread waits until its critical section is initialised.
//
// sub_824F4560 (the main loop's init) creates the loader thread (start
// 0x823FC5A0, CreateThread flags 0: it may run at once), sets its affinity
// and its priority (-15, idle), and only then initialises the loader's
// critical section: RtlInitializeCriticalSection(0x830ADBCC) at 0x824F4858,
// the last call before it returns. The loader's first act is
// RtlEnterCriticalSection(0x830ADBCC) (lr 0x823FC5CC). This runtime ignores
// thread priorities and gives the new thread its own host thread, so now and
// then the loader gets there first: the section's words are still zero, the
// SDK's lock count goes 0 -> 1 and the loader waits on the section's header
// (the SDK makes a host event for it and stashes its handle in the header, at
// boot instead of at the first real contention). The initialisation then
// sets the lock count back to -1 under the waiter. From then on the section
// looks free: the main thread enters and leaves it without ever signalling,
// and the loader waits for good. The first queued load job (ring 0x830ADB0C
// entry 0, frame 44 of a session) is never taken: a desync at frame 44
// online, a hung replay offline.
//
// The fix keeps the order the game's code assumes: the loader thread's start
// waits until sub_824F4560 has returned. Nothing in sub_824F4560 after the
// thread creation waits for the loader, so the wait cannot deadlock; it is
// bounded at 10 s anyway (then the loader runs as before, with a WARN). At
// the loader's start one line says whether it had to wait and the section's
// state; a state other than "initialised, free" (type 1, lock count -1, no
// owner) logs a WARN: the assumption this fix relies on did not hold.
// ===========================================================================
extern "C" {
REX_EXTERN(__imp__sub_824F4560);
REX_EXTERN(__imp__sub_823FC5A0);
}

namespace {
constexpr uint32_t kLoaderCriticalSection = 0x830ADBCC;
std::mutex g_loader_init_mu;
std::condition_variable g_loader_init_cv;
bool g_loader_init_done = false;
}  // namespace

// Idle waits (issue #4, CPU heat; doa4_idle_wait.h, doa4_idle_waits.cpp): the loader loop below is the generated body of
// sub_823FC5A0 (generated/default/dead_or_alive_4_recomp.9.cpp, DEFINE_REX_FUNC(sub_823FC5A0)) copied verbatim, so every
// guest register, stack word and memory write stays what the guest loop makes. Two calls are added: the idle branch (the
// slot was not queued) sleeps in doa4_loader_idle_wait after leaving the critical section, and a pass that ran a job
// reports it (doa4_loader_ran_job, the missed-wake count). The original spins a host core on the idle branch.
extern "C" bool doa4_idle_waits_on();
extern "C" void doa4_loader_idle_wait(uint8_t* base);
extern "C" void doa4_loader_ran_job();
extern "C" {
REX_EXTERN(__imp__RtlEnterCriticalSection);
REX_EXTERN(__imp__RtlLeaveCriticalSection);
REX_EXTERN(sub_8277EFC8);
REX_EXTERN(__savegprlr_25);
}

static void LoaderLoopWithIdleWaits(PPCContext& __restrict ctx, uint8_t* base) {
  REX_FUNC_PROLOGUE();
  uint32_t ea{};
  ctx.r12.u64 = ctx.lr;
  ctx.lr = 0x823FC5A8;
  __savegprlr_25(ctx, base);
  ea = -160 + ctx.r1.u32;
  REX_STORE_U32(ea, ctx.r1.u32);
  ctx.r1.u32 = ea;
  ctx.r11.s64 = -2096431104;
  ctx.r25.s64 = 2;
  ctx.r29.s64 = ctx.r11.s64 + -9268;
  ctx.r11.s64 = -2096431104;
  ctx.r26.s64 = 3;
  ctx.r30.s64 = ctx.r11.s64 + -9464;
loc_823FC5C4:
  ctx.r3.u64 = ctx.r29.u64;
  ctx.lr = 0x823FC5CC;
  __imp__RtlEnterCriticalSection(ctx, base);
  ctx.r11.u64 = REX_LOAD_U32(ctx.r30.u32 + 0);
  ctx.r10.s64 = ctx.r30.s64 + 4;
  ctx.r9.u64 = __builtin_rotateleft64(ctx.r11.u32 | (ctx.r11.u64 << 32), 1) & 0xFFFFFFFE;
  ctx.r11.u64 = ctx.r11.u64 + ctx.r9.u64;
  ctx.r11.u64 = __builtin_rotateleft64(ctx.r11.u32 | (ctx.r11.u64 << 32), 2) & 0xFFFFFFFC;
  ctx.r31.u64 = ctx.r11.u64 + ctx.r10.u64;
  ctx.r10.u64 = REX_LOAD_U8(ctx.r31.u32 + 0);
  ctx.cr6.Compare<uint32_t>(ctx.r10.u32, 1, ctx.xer);
  if (!ctx.cr6.eq) goto loc_823FC640_idle;
  REX_STORE_U8(ctx.r31.u32 + 0, ctx.r25.u8);
  ctx.r3.u64 = ctx.r29.u64;
  ctx.r9.u64 = REX_LOAD_U32(ctx.r31.u32 + 0);
  ctx.r28.u64 = REX_LOAD_U32(ctx.r31.u32 + 4);
  ctx.r27.u64 = REX_LOAD_U32(ctx.r31.u32 + 8);
  REX_STORE_U32(ctx.r1.u32 + 80, ctx.r9.u32);
  ctx.lr = 0x823FC60C;
  __imp__RtlLeaveCriticalSection(ctx, base);
  ctx.r4.u64 = ctx.r27.u64;
  ctx.r3.u64 = ctx.r28.u64;
  ctx.lr = 0x823FC618;
  sub_8277EFC8(ctx, base);
  doa4_loader_ran_job();  // added (missed-wake count); touches no guest state
  ctx.r3.u64 = ctx.r29.u64;
  ctx.lr = 0x823FC620;
  __imp__RtlEnterCriticalSection(ctx, base);
  REX_STORE_U8(ctx.r31.u32 + 0, ctx.r26.u8);
  ctx.r11.u64 = REX_LOAD_U32(ctx.r30.u32 + 0);
  ctx.r11.s64 = ctx.r11.s64 + 1;
  ctx.cr6.Compare<int32_t>(ctx.r11.s32, 16, ctx.xer);
  REX_STORE_U32(ctx.r30.u32 + 0, ctx.r11.u32);
  if (ctx.cr6.lt) goto loc_823FC640;
  ctx.r11.s64 = 0;
  REX_STORE_U32(ctx.r30.u32 + 0, ctx.r11.u32);
loc_823FC640:
  ctx.r3.u64 = ctx.r29.u64;
  ctx.lr = 0x823FC648;
  __imp__RtlLeaveCriticalSection(ctx, base);
  goto loc_823FC5C4;
loc_823FC640_idle:  // the same leave as loc_823FC640, reached from the "not queued" branch; then the added sleep
  ctx.r3.u64 = ctx.r29.u64;
  ctx.lr = 0x823FC648;
  __imp__RtlLeaveCriticalSection(ctx, base);
  doa4_loader_idle_wait(base);  // added: sleeps until the enqueue wakes it or 5 ms; touches no guest state
  goto loc_823FC5C4;
}

REX_HOOK_RAW(sub_824F15B0) {
  // Stable descending Pass-8 transparent draw sort by camera-space Z (*(be float*)(base + ptr + 0)).
  // Retail DOA4's std::sort (sub_824F15B0) uses insertion sort for <= 32 entries and unstable introsort
  // (sub_824F1FB0) above 32 entries. On stages with > 32 Pass-8 objects (e.g. Biolab), unstable
  // partitioning can reverse equal-Z two-layer DOA2U/DOA3 hair pairs (MAIN zwrite=1 vs ALT zwrite=0),
  // popping the back hair layer into the foreground while a stage partition crosses head Z.
  const uint32_t first = ctx.r3.u32;
  const uint32_t last = ctx.r4.u32;
  if (last <= first || ((last - first) & 3u) != 0u) {
    return;
  }
  const size_t count = size_t(last - first) >> 2;
  if (count <= 1u) {
    return;
  }
  thread_local std::vector<std::pair<float, uint32_t>> items;
  items.resize(count);
  for (size_t i = 0; i < count; ++i) {
    uint32_t raw_be = 0;
    std::memcpy(&raw_be, base + first + i * 4u, 4);
    const uint32_t ptr = rex::memory::load_and_swap<uint32_t>(base + first + i * 4u);
    float z = -std::numeric_limits<float>::infinity();
    if (ptr != 0u) {
      const uint32_t bits = rex::memory::load_and_swap<uint32_t>(base + ptr);
      std::memcpy(&z, &bits, 4);
      if (std::isnan(z)) z = -std::numeric_limits<float>::infinity();
    }
    items[i] = {z, raw_be};
  }
  if (doa4::doa2u::Active()) {
    doa4::doa2u::AdjustPass8SortKeys(base, items);
  }
  std::stable_sort(items.begin(), items.end(),
                   [](const std::pair<float, uint32_t>& a, const std::pair<float, uint32_t>& b) {
                     return a.first > b.first;
                   });
  DOA4_RB_ANNOUNCE(base + first, count * 4u);
  for (size_t i = 0; i < count; ++i) {
    std::memcpy(base + first + i * 4u, &items[i].second, 4);
  }
}

REX_HOOK_RAW(sub_824F4560) {
  __imp__sub_824F4560(ctx, base);
  {
    std::lock_guard lk(g_loader_init_mu);
    g_loader_init_done = true;
  }
  g_loader_init_cv.notify_all();
}

REX_HOOK_RAW(sub_823FC5A0) {
  const auto t0 = std::chrono::steady_clock::now();
  bool waited = false, timed_out = false;
  {
    std::unique_lock lk(g_loader_init_mu);
    if (!g_loader_init_done) {
      waited = true;
      timed_out = !g_loader_init_cv.wait_for(lk, std::chrono::seconds(10), [] { return g_loader_init_done; });
    }
  }
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  const uint8_t* cs = base + kLoaderCriticalSection;
  const uint8_t type = cs[0];
  int32_t lock_count = 0;  // the SDK keeps this word in host order (X_RTL_CRITICAL_SECTION::lock_count)
  std::memcpy(&lock_count, cs + 0x10, 4);
  const uint32_t owner = rex::memory::load_and_swap<uint32_t>(cs + 0x18);
  if (timed_out) {
    REXLOG_WARN("[doa4][FIX][Loader] the main loop's init had not returned 10 s after the loader thread started; "
                "the loader runs anyway (critical section {:08X}: type {} lock count {} owner {:08X})",
                kLoaderCriticalSection, type, lock_count, owner);
  } else if (type != 1 || lock_count != -1 || owner != 0) {
    REXLOG_WARN("[doa4][FIX][Loader] the loader's critical section {:08X} is not initialised and free at the "
                "loader's start (type {} lock count {} owner {:08X}); the loader may never take a job",
                kLoaderCriticalSection, type, lock_count, owner);
  } else {
    REXLOG_INFO("[doa4][FIX][Loader] loader thread starts after the critical section init ({}; waited {:.1f} ms)",
                waited ? "it started before the init returned" : "the init had returned", ms);
  }
  if (doa4_idle_waits_on()) {
    LoaderLoopWithIdleWaits(ctx, base);  // never returns, like the guest loop
    return;
  }
  __imp__sub_823FC5A0(ctx, base);
}

// "Restart now" in the menu (doa4_menu.cpp) starts the new instance with
// DOA4_WAIT_PID = the old one's pid. The new instance waits here (OnPreSetup,
// before its window, save data and shader cache) until the old one has exited,
// up to 15 s (the old one's shutdown watchdog ends it after 5 s).
#if defined(_WIN32)
extern "C" void doa4_wait_for_previous_instance() {
  char text[32];
  DWORD length = GetEnvironmentVariableA("DOA4_WAIT_PID", text, sizeof(text));
  if (length == 0 || length >= sizeof(text)) return;
  SetEnvironmentVariableA("DOA4_WAIT_PID", nullptr);  // not for our own children
  DWORD pid = std::strtoul(text, nullptr, 10);
  HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
  if (!process) return;  // already gone
  DWORD result = WaitForSingleObject(process, 15000);
  CloseHandle(process);
  REXLOG_INFO("[doa4][LIFE] previous instance {} {}", pid,
              result == WAIT_OBJECT_0 ? "has exited" : "still running after 15 s; starting anyway");
}
#else
extern "C" void doa4_wait_for_previous_instance() {
  const char* text = std::getenv("DOA4_WAIT_PID");
  if (!text) return;
  const pid_t pid = static_cast<pid_t>(std::strtoul(text, nullptr, 10));
  unsetenv("DOA4_WAIT_PID");  // not for our own children
  const int process = static_cast<int>(syscall(SYS_pidfd_open, pid, 0));
  if (process < 0) return;  // already gone
  pollfd exited{process, POLLIN, 0};
  const int result = poll(&exited, 1, 15000);
  close(process);
  REXLOG_INFO("[doa4][LIFE] previous instance {} {}", pid,
              result > 0 ? "has exited" : "still running after 15 s; starting anyway");
}
#endif

// Shutdown watchdog. ReXGlue's teardown sometimes deadlocks in SDL audio
// shutdown (SDL_DestroyAudioStream waits for the SDL audio thread, which,
// like other exiting threads, waits forever on the Windows loader lock), so
// the process outlives its window. Seen in 5 of 6 window closes on the
// unmodified v0.8.0 build. The guest has stopped by the time this is armed,
// so if teardown has not finished after 5 s the process is ended outright
// (TerminateProcess: ExitProcess would need the same loader lock).
extern "C" void doa4_arm_shutdown_watchdog() {
  REXLOG_INFO("[doa4][LIFE] shutdown watchdog armed (5 s)");
#if defined(_WIN32)
  HANDLE thread = CreateThread(
      nullptr, 0,
      [](LPVOID) -> DWORD {
        Sleep(5000);
        TerminateProcess(GetCurrentProcess(), 0);
        return 0;
      },
      nullptr, 0, nullptr);
  if (thread) CloseHandle(thread);
#else
  std::thread([] {
    std::this_thread::sleep_for(std::chrono::seconds(5));
    _exit(0);
  }).detach();
#endif
}

// ===========================================================================
// Wave 3 rendering optimizations:
//  - 3.2 Opt-in single-tile non-MSAA mode (doa4_disable_native_msaa)
//  - 3.3 Elide dead 0x82765540 debug-FPS GPU interrupt callbacks in D3DDevice_Swap
//  - 3.4 Elide dead dcbf cache-flush loop + mfence in sub_8275C6A0 on x86-64
// ===========================================================================

extern "C" {
REX_EXTERN(__imp__sub_8275A1A0);
REX_EXTERN(__imp__sub_8275C6A0);
REX_EXTERN(__imp__sub_82765960);
REX_EXTERN(__imp__sub_8277A3C0);
}

REXCVAR_DECLARE(bool, doa4_disable_native_msaa);

REX_HOOK_RAW(sub_8275A1A0) {
  // Callback 0x82765540 only writes unused debug FPS timestamps (0x8357A560, already masked in kSweepMasks).
  // Skipping it eliminates two synchronous GPU->PPC interrupt round-trips per frame.
  if (ctx.r6.u32 == 0x82765540u) {
    ctx.r3.u64 = ctx.r4.u64;
    return;
  }
  __imp__sub_8275A1A0(ctx, base);
}

REX_HOOK_RAW(sub_8275C6A0) {
  // Original function only executes dcbf (commented out by recompiler) + sync. On x86-64 TSO this is a no-op.
#if !defined(__x86_64__) && !defined(_M_X64)
  std::atomic_thread_fence(std::memory_order_release);
#endif
  (void)ctx;
  (void)base;
}

REX_HOOK_RAW(sub_82765960) {
  if (!doa4::np::Active() && REXCVAR_GET(doa4_disable_native_msaa)) {
    rex::memory::store_and_swap<uint32_t>(base + 0x8357D0E0u, 0u);
  }
  __imp__sub_82765960(ctx, base);
}

REX_HOOK_RAW(sub_8277A3C0) {
  if (!doa4::np::Active() && REXCVAR_GET(doa4_disable_native_msaa)) {
    ctx.r6.u64 = 0u;  // 1x MSAA
    ctx.r7.u64 = (ctx.r7.u32 & 0x00FFFFFFu) | 0x01000000u;  // single-tile (1 tile)
  }
  __imp__sub_8277A3C0(ctx, base);
}

// ===========================================================================
// Wave 4 soft-body collision optimization (6.3): native sub_82348D20
// Replaces per-particle guest sub_8279B450 calls (and their stack spills +
// MXCSR flushes) with native float32 row-major transforms, and restores exact
// original world coordinates for particles untouched by capsule callbacks
// (eliminating both redundant M*v multiplies and M * M^-1 FP drift).
// ===========================================================================

extern "C" {
REX_EXTERN(__imp__sub_82348D20);
}

namespace {
inline void TransformPointRowMajor(const float m[16], float x, float y, float z, float out[3]) {
  out[0] = ((z * m[8] + m[12]) + y * m[4]) + x * m[0];
  out[1] = ((z * m[9] + m[13]) + y * m[5]) + x * m[1];
  out[2] = ((z * m[10] + m[14]) + y * m[6]) + x * m[2];
}
}  // namespace

REX_HOOK_RAW(sub_82348D20) {
#if defined(DOA4_ROLLBACK)
  __imp__sub_82348D20(ctx, base);
  return;
#else
  if (doa4::np::Active()) {
    __imp__sub_82348D20(ctx, base);
    return;
  }
  const uint32_t cloth = ctx.r3.u32;
  if (cloth == 0) return;
  uint32_t cap = LoadU32(base, cloth + 88u);
  if (cap == 0 || base[cap + 1u] == 255u) return;

  const uint32_t rows = base[cloth + 6u];
  const uint32_t cols = base[cloth + 7u];
  const uint32_t total = rows * cols;
  if (total == 0 || total > 256u) {
    __imp__sub_82348D20(ctx, base);
    return;
  }

  const uint32_t particles = LoadU32(base, cloth + 112u);
  const uint32_t row_table = LoadU32(base, cloth + 72u);
  const uint32_t owner = LoadU32(base, cloth + 124u);
  const uint32_t r18 = base[cloth + 0u] == 0u ? rows : (rows > 0 ? rows - 1u : 0u);
  const uint32_t r19 = base[cloth + 0u] == 0u ? 0u : 1u;
  const uint32_t r20 = base[cloth + 0u] == 0u ? (rows > 0 ? rows - 1u : 0u) : 0u;

  constexpr uint32_t kPinLimitAddr = static_cast<uint32_t>(-32212 * 65536 - 13668);  // 0x822BCA9C
  constexpr uint32_t kWConstAddr = static_cast<uint32_t>(-32251 * 65536 - 400);      // 0x8204FE70
  constexpr uint32_t kVtableAddr = static_cast<uint32_t>(-32049 * 65536 - 27604);    // 0x82CE942C
  constexpr uint32_t kScratchMatAddr = static_cast<uint32_t>(-31974 * 65536 - 3392); // 0x8319F2C0
  constexpr uint32_t kBoneOffset = 0x371B0u;

  const float pin_limit = rex::memory::load_and_swap<float>(base + kPinLimitAddr);
  uint32_t w_const_raw = 0;
  std::memcpy(&w_const_raw, base + kWConstAddr, 4);

  struct SavedParticle {
    uint32_t world_raw[3];
    uint32_t local_raw[3];
  };
  SavedParticle saved[256];

  const PPCContext saved_ctx = ctx;
  const uint32_t saved_csr = ctx.fpscr.GetCSR();

  while (base[cap + 1u] != 255u) {
    const uint32_t bone = base[cap + 0u];
    const uint32_t bone_base = owner + kBoneOffset;
    const uint32_t inv_addr =
        bone >= 128u ? (bone_base + (bone - 54u) * 64u) : (LoadU32(base, bone_base + 5460u) + bone * 64u);
    std::memcpy(base + kScratchMatAddr, base + inv_addr, 64u);
    float inv[16];
    for (int k = 0; k < 16; ++k) inv[k] = rex::memory::load_and_swap<float>(base + inv_addr + uint32_t(k) * 4u);

    for (uint32_t i = 0; i < total; ++i) {
      uint8_t* p = base + particles + i * 64u;
      std::memcpy(saved[i].world_raw, p, 12u);
      const float wx = rex::memory::load_and_swap<float>(p + 0u);
      const float wy = rex::memory::load_and_swap<float>(p + 4u);
      const float wz = rex::memory::load_and_swap<float>(p + 8u);
      float loc[3];
      TransformPointRowMajor(inv, wx, wy, wz, loc);
      rex::memory::store_and_swap<float>(p + 0u, loc[0]);
      rex::memory::store_and_swap<float>(p + 4u, loc[1]);
      rex::memory::store_and_swap<float>(p + 8u, loc[2]);
      std::memcpy(p + 12u, &w_const_raw, 4u);
      std::memcpy(saved[i].local_raw, p, 12u);
    }

    do {
      const uint32_t shape = base[cap + 1u];
      const uint32_t fn = LoadU32(base, kVtableAddr + shape * 4u);
      if (r18 > 0 && cols > 0 && fn != 0) {
        uint32_t off_b = r19 * 32u;
        uint32_t off_a = r20 * 32u;
        for (uint32_t r = 0; r < r18; ++r) {
          uint32_t pA = LoadU32(base, row_table + off_a + 20u);
          uint32_t pB = LoadU32(base, row_table + off_b + 20u);
          for (uint32_t c = 0; c < cols; ++c) {
            const float pinA = rex::memory::load_and_swap<float>(base + pA + 32u);
            const float pinB = rex::memory::load_and_swap<float>(base + pB + 32u);
            if (!(pinA >= pin_limit) && !(pinB >= pin_limit)) {
              ctx.r3.u64 = pA;
              ctx.r4.u64 = pB;
              ctx.r5.u64 = cap + 4u;
              ctx.ctr.u64 = fn;
              ctx.lr = 0x82348EE8u;
              REX_CALL_INDIRECT_FUNC(fn);
            }
            pA += 64u;
            pB += 64u;
          }
          off_a = off_b;
          off_b += 32u;
        }
      }
      cap += 28u;
    } while (base[cap + 1u] != 255u && base[cap + 0u] == bone);

    const uint32_t fwd_addr =
        bone >= 128u ? (bone_base + (bone - 64u) * 64u) : (LoadU32(base, bone_base + 5456u) + bone * 64u);
    std::memcpy(base + kScratchMatAddr, base + fwd_addr, 64u);
    bool fwd_loaded = false;
    float fwd[16];
    for (uint32_t i = 0; i < total; ++i) {
      uint8_t* p = base + particles + i * 64u;
      if (std::memcmp(p, saved[i].local_raw, 12u) == 0) {
        std::memcpy(p, saved[i].world_raw, 12u);
        std::memcpy(p + 12u, &w_const_raw, 4u);
      } else {
        if (!fwd_loaded) {
          for (int k = 0; k < 16; ++k) fwd[k] = rex::memory::load_and_swap<float>(base + fwd_addr + uint32_t(k) * 4u);
          fwd_loaded = true;
        }
        const float lx = rex::memory::load_and_swap<float>(p + 0u);
        const float ly = rex::memory::load_and_swap<float>(p + 4u);
        const float lz = rex::memory::load_and_swap<float>(p + 8u);
        float wld[3];
        TransformPointRowMajor(fwd, lx, ly, lz, wld);
        rex::memory::store_and_swap<float>(p + 0u, wld[0]);
        rex::memory::store_and_swap<float>(p + 4u, wld[1]);
        rex::memory::store_and_swap<float>(p + 8u, wld[2]);
        std::memcpy(p + 12u, &w_const_raw, 4u);
      }
    }
  }

  ctx = saved_ctx;
  ctx.fpscr.SetCSR(saved_csr);
#endif
}

// ===========================================================================
// Guest thread entry register sanitization (0x834C2020 start-up desync fix).
//
// SDK ThreadState aggregate-initializes PPCContext, which only zeroes byte 0
// of each PPCRegister union (i8 s8), leaving bytes 1..7 with stale host heap
// memory. Zero all uninitialized 64-bit GPRs/FPRs/ctr/reserved on entry to
// the main thread (xstart, 0x827929B0) and XAPI worker threads (sub_82797768).
// ===========================================================================
extern "C" {
REX_EXTERN(__imp__xstart);
REX_EXTERN(__imp__sub_82797768);
REX_EXTERN(__imp__sub_823EAE20);
}

REX_HOOK_RAW(xstart) {
  doa4::ZeroUninitializedThreadRegisters(ctx, /*keep_args=*/1);
  __imp__xstart(ctx, base);
}

REX_HOOK_RAW(sub_82797768) {
  doa4::ZeroUninitializedThreadRegisters(ctx, /*keep_args=*/2);
  __imp__sub_82797768(ctx, base);
}

// ===========================================================================
// DOA Online Avatar Lobby TV 60 fps hook (sub_823EAE20, fight_ResetOnlineStateRecord).
//
// The retail spectator stream (0x833F9F14) already runs at 60 fps, but retail
// time-slices the local offscreen fight-to-TV capture across 2+ frames
// (0x82E7621C = 3, plus optional idle skip 0x82E76240). Switching to single-frame
// phase 1 (0x82E7621C = 1, 0x82E76240 = 0) works together with the corrected
// case-1 runner in REX_HOOK_RAW(sub_824F4E90) (doa4_alpha_select_hooks.cpp +
// doa4_lobby_tv.h), which avoids retail case 1's broken double-BeginTiling bug.
// Purely local/visual; zero online desync risk.
// ===========================================================================
REX_HOOK_RAW(sub_823EAE20) {
  __imp__sub_823EAE20(ctx, base);
  namespace tv = doa4::lobby_tv;
  const uint8_t spectator_mode = base[tv::kSpectatorModeAddr];
  const uint32_t state = rex::memory::load_and_swap<uint32_t>(base + tv::kTvStateAddr);
  const uint32_t phase = rex::memory::load_and_swap<uint32_t>(base + tv::kTvPhaseAddr);
  if (tv::ShouldEnableSingleFrameMode(spectator_mode, state, phase)) {
    DOA4_RB_ANNOUNCE(base + tv::kTvPhaseAddr, 4);
    rex::memory::store_and_swap<uint32_t>(base + tv::kTvPhaseAddr, 1u);
    DOA4_RB_ANNOUNCE(base + tv::kTvIdleSkipAddr, 4);
    rex::memory::store_and_swap<uint32_t>(base + tv::kTvIdleSkipAddr, 0u);
  }
}
