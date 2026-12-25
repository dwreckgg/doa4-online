// The judge's glue (plan T16; T16e brief Z31, Z32, Z35, Z36, Z38 and its S5 check BLK-2, m3, m8-m11; ledger R296,
// R297). Rollback target only (dead_or_alive_4_rb). Binds PointJudge's JudgeOps (rb_judge_point.h) to the exe:
// rex::savestate (ListedKeys, ListedMask, SavePtr, CopyThreadNv, WriteThreadNv, DrainGpu, InvalidateGpu, FreeRunning,
// SetMissDropForTest, DetectorFrameStats), the walk (rb_judge_walk_win.h: CommittedKeys, CommitRunOver, GuardedCopy,
// ReadOnlyPages, GuestViewRuns),
// the flows (rb_fiber.h), the list's fiber sums (rb_list.h), the game's host fiber table (rb_driver.h), VirtualAlloc,
// the clock and the logger; reads DOA4_RB_JUDGE, DOA4_RB_JUDGE_CONTROL and DOA4_RB_JUDGE_NOLOAD once, when the driver
// is made (Z31; raw getenv, as the other rb switches); makes the PointJudge (MakeJudge) and ends it (FinishJudge).
// rb_driver_glue.cpp installs it (TheInstalled, Close, DriverCut).
//
// Z36 (i), ruled (R295, R297; amended by T16 fix 1 W5, R302): finished-dirty, logged. A control-(b) byte poked at a
// point the run's end round-ended is not XORed back by Finish (T16d2 deviation 8): Finish runs on the UI thread while
// guest threads run, so a write back would race the game's own writes to that page. Finish logs it instead, "[rb]
// judge control b: left poked key= addr= old= new= point=" (level 1, once), and the report tool prints that line.
// Finish runs only from rb::Close(), the close sequence of a process that is ending (dead_or_alive_4_app.h OnShutdown
// and the window listener); no guest code reads the byte afterwards that a judged state depends on. On the OnClosing route frames still run between rb::Close() and TerminateTitle: np
// record/replay lines after the judge totals in a control-(b) run are not evidence (whether np's digest reads the
// byte there is UNVERIFIED-np_session). T17 labels a control-(b) run "ends dirty".
// Z36 (ii): every stop calls set_miss_drop(0) and set_skip_stack(0), also a stop before the SDK was enabled; both are
// bound directly, as both are one relaxed atomic store and nothing else (SetMissDropForTest, savestate_log.cpp;
// SetSkipStackForTest, rb_fiber.cpp), safe at any time.
//
// Z35 (R-10, BLK-2): after a load no page may stay read-only because of the GPU watch. The save view is never
// re-protected, so this reads the guest views. The watch is set per heap view (A0, C0 and E0 each protect their own
// view of a physical page: EnablePhysicalMemoryAccessCallbacks), so the put-back's invalidate_gpu wrapper queries, for
// each page pa = address - 0xA0000000 of the run it was given, all three views of that physical page: the guest base
// plus 0xA0000000 + pa, plus 0xC0000000 + pa, and (pa >= 0x1000) plus 0xE0000000 + pa - 0x1000 + off, off = 0x1000
// when the allocation granularity is above 0x1000, else 0 (the SDK's guest translation, xmemory.h:417-424, adds the
// heap's host offset, xmemory.cpp PhysicalHeap::Initialize; E0's guest page holds physical pa + 0x1000,
// GetPhysicalAddress). It counts the pages (checked) and the read-only ones per view (ReadOnlyPages). T16 fix 2 (X6,
// X7; R314: one query per page was quadratic, ~40 s a point): GuestViewRuns gives the same pages as one contiguous
// range per view (its host test holds fix 1's per-page loop as the oracle), and each range is counted by ONE
// ReadOnlyPages call, a walk by VirtualQuery region; checked += the page count. One known divergence, accepted: a
// VirtualQuery that fails ends that range's count, where the per-page form counted 0 for that one page and went on;
// inside the guest reservation a query does not fail (every view address lies in the process's reserved range). The
// counters are
// relaxed atomics (Finish may time out with a point still running while the UI thread prints them). The count does
// not cover LoadFrame's own invalidation separately: the put-back's call on the same pages follows it, and if the
// load's form left them read-only, the same form leaves them read-only again. A page the guest itself made read-only
// also counts (R-10's own note). watched_max is the positive control: while a judge was made, every 256th cut walks
// each 512 MiB view by VirtualQuery region and keeps the largest read-only page count per view, which shows the
// instrument sees the watch's protection and in which views DOA4's pages are watched. Printed once, after Finish:
// "[rb] judge guest protect: checked= read_only a0= c0= e0= watched_max a0= c0= e0=" (level 0 when every read_only
// is 0, else 1). A count, never a verdict row: T17's pre-flight rules on any read_only > 0, and on checked == 0 or
// every watched_max == 0 (the count tested nothing).
//
// T17b (ledger R328-R333): HostStacksOp, the host_stacks binding (the 24th member). See its comment below for the
// object table's lock and why the walk cannot hang the cut thread. No host runner compiles this file (the
// controller's exe build does); the judge's "[rb] judge host stacks:" once line is the walk's check in the first run
// (jp2a: 39 XThreads, 34 guest, so 5 host-only; thread 4 [0x700D0000, 0x700F0000)).
//
// What no host test shows: the 24 bindings, the counting wrapper and its walk, the install (MakeJudge -> SetJudge ->
// AtCut, FinishJudge after Close), and the five SDK exports this exe imports (ListedKeys, ListedMask,
// SetMissDropForTest, FreeRunning, InvalidateGpu). Settled by the exe builds and their runs, not by a host test: the
// rbk-s4b build linked them, and the T16 Step 5 and T17 run lines show them working (ledger R322, R387).

#include "rollback/rb_judge_glue.h"

#include "rollback/rb_driver.h"
#include "rollback/rb_fiber.h"
#include "rollback/rb_judge_point.h"
#include "rollback/rb_judge_walk_win.h"
#include "rollback/rb_list.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#include <rex/kernel/object/kernel_thread.h>
#include <rex/kernel/savestate_glue.h>
#include <rex/kernel/thread_registry.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/logging/logger.h>
#include <rex/savestate.h>

#include "doa4_sdk.h"

namespace doa4::rb::judge {

namespace {

constexpr uint32_t kPage = 0x1000u;
constexpr uint32_t kA0 = 0xA0000000u, kC0 = 0xC0000000u, kE0 = 0xE0000000u;
constexpr uint32_t kViewPages = 0x20000000u / kPage;  // one 512 MiB view
constexpr uint32_t kWalkEvery = 256;

// ---- the bindings' wrappers (Z32) -------------------------------------------------------------------------------
uint8_t* PagePtr(uint32_t key) { return rex::savestate::SavePtr(key << 12); }
// T16 fix 2b (R318, the fix 2 review's Q6): CommittedKeys' query counts, printed once after the protect line ("[rb]
// judge commit queries: calls= sum= max="): the run's evidence that this binding ran (calls = the samples plus the
// step-5 calls) and that the region cache holds in the game (sum / calls = queries a call). Written on the cut thread
// only; relaxed atomics, as the Z35 counters (Finish may print them while a point still runs).
std::atomic<uint64_t> g_commit_calls{0};
std::atomic<uint64_t> g_commit_queries{0};
std::atomic<uint64_t> g_commit_max{0};
void CommittedKeysOp(const uint32_t* keys, size_t n, uint8_t* out) {
  const uint64_t q = CommittedKeys(&PagePtr, keys, n, out);
  g_commit_calls.fetch_add(1, std::memory_order_relaxed);
  g_commit_queries.fetch_add(q, std::memory_order_relaxed);
  if (q > g_commit_max.load(std::memory_order_relaxed)) g_commit_max.store(q, std::memory_order_relaxed);
}
uint32_t CommitRunOp(uint32_t key, uint32_t end, bool* committed) {
  return CommitRunOver(&PagePtr, key, end, committed);
}
uint32_t DetectorCount(uint32_t frame) { return rex::savestate::DetectorFrameStats(frame).count; }
// Committed and zeroed by the OS; never freed; null on failure.
uint8_t* Alloc(size_t bytes) {
#if defined(_WIN32)
  return static_cast<uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
  void* p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  return p == MAP_FAILED ? nullptr : static_cast<uint8_t*>(p);
#endif
}

// rb_driver_glue.cpp's NowUs and LogOp, copied (its anonymous namespace stays as it is).
uint64_t NowUs() {
  return uint64_t(
      std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count());
}
void FlushLog() {
  ::rex::log::Flush();
}
void LogOp(int level, const char* text) {
  if (level >= 2) {
    REXLOG_ERROR("{}", text);
    FlushLog();
  } else if (level == 1) {
    REXLOG_WARN("{}", text);
  } else {
    REXLOG_INFO("{}", text);
  }
}

// ---- Z35: the guest protect count ---------------------------------------------------------------------------------
uint8_t* g_guest_base = nullptr;  // DriverCut's base, stored before each Cut (the cut's thread, as every AtCut)
uint32_t g_cuts = 0;              // JudgeAtDriverCut's calls while a judge was made (the cut's thread)
std::atomic<bool> g_made{false};
std::atomic<bool> g_printed{false};
std::atomic<uint64_t> g_checked{0};
std::atomic<uint64_t> g_read_only[3] = {};    // a0, c0, e0
std::atomic<uint64_t> g_watched_max[3] = {};  // a0, c0, e0

// A guest view's host byte: the guest base plus a 32-bit view offset (VirtualQuery only reads its protection).
const uint8_t* View(const uint8_t* base, uint64_t offset) { return base + offset; }

void Add(std::atomic<uint64_t>& a, uint64_t v) { a.fetch_add(v, std::memory_order_relaxed); }

bool InvalidateGpuCounted(uint32_t address, uint32_t length) {
  const bool r = rex::savestate::InvalidateGpu(address, length);
  const uint8_t* const g = g_guest_base;
  ViewRun runs[3];
  uint32_t checked = 0;
  if (g != nullptr && (checked = GuestViewRuns(address, length, rex::memory::detail::PhysicalHostOffset(0xE0000000u), runs)) > 0) {
    Add(g_checked, checked);
    for (int v = 0; v < 3; ++v) {
      if (runs[v].pages > 0) Add(g_read_only[v], ReadOnlyPages(View(g, runs[v].offset), runs[v].pages));
    }
  }
  return r;
}

void WalkWatched(const uint8_t* g) {
  const uint64_t starts[3] = {kA0, kC0, kE0};
  for (int v = 0; v < 3; ++v) {
    const uint64_t n = ReadOnlyPages(View(g, starts[v]), kViewPages);
    if (n > g_watched_max[v].load(std::memory_order_relaxed)) g_watched_max[v].store(n, std::memory_order_relaxed);
  }
}

// ---- T17b: the host-only threads' guest stacks ---------------------------------------------------------------------
// A big-endian u32 of the save view, one GuardedCopy per 4 KB page it touches (no write; read through PagePtr).
bool ReadSaveBe32(uint32_t address, uint32_t* out) {
  uint8_t b[4] = {};
  uint32_t done = 0;
  while (done < 4) {
    const uint32_t a = address + done;
    const uint32_t off = a & (kPage - 1);
    const uint32_t chunk = std::min<uint32_t>(kPage - off, 4 - done);
    const uint8_t* p = PagePtr(a >> 12);
    if (p == nullptr || !GuardedCopy(b + done, p + off, chunk)) return false;
    done += chunk;
  }
  *out = (uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | uint32_t{b[3]};
  return true;
}
constexpr uint32_t kPcrStackBasePtr = 0x70;  // X_KPCR stack_base_ptr, the high address (xthread.h:204)
constexpr uint32_t kPcrStackEndPtr = 0x74;   // X_KPCR stack_end_ptr, the low address (xthread.h:205)

// R332 (a): every XThread of the kernel's object table with is_guest_thread() false and pcr_ptr() != 0; its stack
// [stack_end_ptr, stack_base_ptr) read big-endian from its PCR through the save view. T17c (R347, S5 M3/M4): the op
// returns the RAW entry per such thread (HostStack: pcr, range = {low, high - low} as read, unchecked; {0, 0} with
// read_ok false when a word could not be read; {low, 0} with inverted true when low > high) and the JUDGE applies the
// stack checks (rb_judge_point.cpp ReadHostStacks: read_ok, low < high, inside kHostStackFloor..kHostStackCeiling,
// moved there from here) and keeps the PCR page whenever the entry exists. A host-only thread with pcr_ptr() == 0 is
// left out (no entry: neither a PCR nor a stack to read) and counted in *skipped (T17b fix 1, M-3 (a)); *skipped is
// this walk's count, and the judge sums it over its walks (one per executed point), not per thread (M-3 (b)). One
// entry per thread (M-4): GetObjectsByType copies one ref per table slot, i.e. per handle, with no dedup
// (object_table.cpp:387-398), so a thread with two handles comes twice; the walk keeps the first ref of each
// thread_id() and drops the rest before counting, so n (the once line's n=), *skipped and the judge's 64 cap count
// threads. An ended host-only thread stays in the table until its handle closes (observation 0880), so its stack
// and PCR stay in the lists: they are still not rewound state.
//
// The lock (SDK 1fb3953c): GetObjectsByType (object_table.cpp:387-398) holds `global_critical_region_`
// (object_table.h:121) while it copies the refs: `auto global_lock = global_critical_region_.Acquire();`, i.e.
// rex::thread::global_critical_region::mutex(), one process-wide static std::recursive_mutex (thread/mutex.h:56-58,
// core/mutex.cpp:16). It is held for the copy only (each object Retain()ed, pushed); the PCR reads below run after
// it is released. Why the walk cannot hang the cut thread:
//  - It adds no new wait edge. The cut thread already takes this same mutex at every cut and at every judged point,
//    holding what it holds here: the driver's park (rb_park_glue.cpp: ThreadCensus, savestate_glue.cpp:243
//    `AcquireDirect()`) at each cut, CopyThreadNv (savestate_glue.cpp:204) at the sample and at step 8 a few lines
//    before this call, WriteThreadNv (:230) inside LoadFrame. At this call the cut thread holds only the judge's own
//    mu_ (taken elsewhere only by Finish on the UI thread, try_lock_for 2000 ms) and the cut itself (no SDK lock:
//    the gate is an atomic wait, savestate.h:846-848); it holds no g_lock (SDK calls release it before returning).
//  - Parked kind-1 (and kind-2) threads: they park in rex_savestate_wait_leave, a host wait on an atomic that holds
//    no SDK lock; a parked thread keeps only what its own wait site holds at the leave. No WaitScope site at
//    1fb3953c encloses a GCR hold: the guest-reachable sites (audio_system.cpp:147-251, xma_context.cpp:174,
//    xma_decoder.cpp:162/188, xboxkrnl_audio_xma.cpp:352, xmp_app.cpp:42/414, xam_ui.cpp, the game's sites 1, 4-6
//    over XObject::Wait, which takes no GCR, xobject.cpp) take the GCR only in short scopes apart from their waits
//    (audio_system.cpp:207-210 copies two words and unlocks). The one site that waits with the GCR is the kernel
//    dispatch thread (kernel_state.cpp:593-602, `dispatch_cond_.wait(global_lock)`), which releases it while it
//    waits and is kind 3 (never gated). So no parked thread holds the mutex.
//  - Unparked kind-3 threads (vsync, CP, kernel dispatch) may hold it at a cut; they are never gated by the cut
//    (savestate.h:846: kind 3 never blocks), so a holder runs on to its release unless it waits on something the
//    cut thread holds; the cut thread holds no SDK lock here (above), and a GCR holder that waited on a parked
//    guest thread would already hang ThreadCensus at every cut (each cut takes the mutex with the same threads
//    parked), which the runs to date (thousands of cuts, jp2a's same walk at the cut, R328) did not show.
//  - Dropping the refs: the vector's object_refs are released on the cut thread when it goes out of scope (T17b fix
//    1, M-1). ~XThread runs on the cut thread if a thread that is not parked (kind 3) ends between the copy and this
//    scope's end: its own ReleaseHandle at exit (xthread.cpp:464/:543/:566) leaves the walk's ref last. ~XThread
//    (xthread.cpp:89-112) then takes the GCR (recursive, free here) and frees the PCR, TLS, scratch and stack, which
//    the thread would have freed itself; no SDK lock is held, so it cannot hang.
size_t HostStacksOp(HostStack* out, size_t max, uint32_t* skipped) {
  *skipped = 0;
  rex::kernel::TitleRuntime* const runtime = doa4::sdk::Runtime();
  if (runtime == nullptr) return 0;
  size_t n = 0;
  std::vector<uint32_t> seen;  // M-4: the host-only thread_ids met so far in this walk (one entry per thread)
  {
    const std::vector<rex::kernel::ThreadPin> threads = runtime->GetThreadRegistry().All();
    for (const auto& t : threads) {
      if (!t || t->IsGuestThread()) continue;
      const uint32_t id = t->GetThreadID();
      if (std::find(seen.begin(), seen.end(), id) != seen.end()) continue;  // M-4: a second handle of a thread
      seen.push_back(id);
      const uint32_t pcr = t->GetPCRPtr();
      if (pcr == 0) {  // M-3 (a): left out, counted
        ++*skipped;
        continue;
      }
      HostStack h{id, Range{0, 0}};  // T17c: the raw entry; the judge decides (see above)
      h.pcr = pcr;
      uint32_t high = 0, low = 0;
      if (!ReadSaveBe32(pcr + kPcrStackBasePtr, &high) || !ReadSaveBe32(pcr + kPcrStackEndPtr, &low)) {
        h.read_ok = false;
      } else if (low > high) {
        h.range = Range{low, 0};
        h.inverted = true;
      } else {
        h.range = Range{low, high - low};
      }
      if (n < max) out[n] = h;
      ++n;
    }
  }  // the refs dropped here, before the judge's outside copy (see above)
  return n;
}

}  // namespace

// ---- Z32: the 24 members, by name, in JudgeOps' order (T17b: host_stacks) ----------------------------------------
// T18c (ledger R408): out of the anonymous namespace (body unchanged), declared in rb_judge_glue.h for rung 2's hook.
JudgeOps MakeJudgeOps() {
  JudgeOps o{};
  o.listed_keys = &rex::savestate::ListedKeys;
  o.listed_mask = &rex::savestate::ListedMask;
  o.page_ptr = &PagePtr;
  o.committed_keys = &CommittedKeysOp;
  o.commit_run = &CommitRunOp;
  o.guarded_copy = &GuardedCopy;
  o.copy_nv = &rex::savestate::CopyThreadNv;
  o.write_nv = &rex::savestate::WriteThreadNv;
  o.drain_gpu = &rex::savestate::DrainGpu;
  o.invalidate_gpu = &InvalidateGpuCounted;
  o.free_running = &rex::savestate::FreeRunning;
  o.set_miss_drop = &rex::savestate::SetMissDropForTest;
  o.detector_count = &DetectorCount;
  o.for_each_saved_flow = &ForEachSavedFlow;
  o.copy_flows = &CopyFlowsForPutBack;
  o.put_back_flows = &PutBackFlows;
  o.set_skip_stack = &SetSkipStackForTest;
  o.fiber_stats = &GetFiberStats;
  o.fiber_event_sums = &FiberEventSums;
  o.host_fiber_table = &HostFiberTable;
  o.host_stacks = &HostStacksOp;
  o.alloc = &Alloc;
  o.now_us = &NowUs;
  o.log = &LogOp;
  return o;
}

namespace {

void Refused(const std::string& why) { LogOp(2, ("[rb] judge refused: " + why).c_str()); }

}  // namespace

PointJudge* MakeJudge(bool driver_on, bool load_smoke, bool rung2_on) {
  const JudgeSwitches s = ParseJudgeSwitches(std::getenv("DOA4_RB_JUDGE"), std::getenv("DOA4_RB_JUDGE_CONTROL"),
                                             std::getenv("DOA4_RB_JUDGE_NOLOAD"));
  if (!s.off_line.empty()) LogOp(1, s.off_line.c_str());
  if (!s.on) return nullptr;
  if (rung2_on) {  // T18c (G4-R1, ledger R404 (5)): the rung 2 hook takes the driver's one judge slot
    Refused("rung2 on");
    return nullptr;
  }
  if (!driver_on) {
    Refused("driver off");
    return nullptr;
  }
  if (!s.refused.empty()) {
    Refused(s.refused);
    return nullptr;
  }
  std::string why;
  PointJudge* const j = PointJudge::Create(MakeJudgeOps(), s.config, load_smoke, &why);
  if (j == nullptr) {
    Refused(why);
    return nullptr;
  }
  g_made.store(true, std::memory_order_relaxed);
  return j;
}

void FinishJudge(PointJudge* judge, const Driver& d) {
  if (judge == nullptr) return;
  // W11 (T16 fix 1, A-F3): the protect line only after a printed totals line (a Finish that timed out returns false;
  // the second rb::Close of a window close then prints both). W10 / m7: flushed on both routes (the not-printed
  // warning is level 1, which LogOp does not flush; OnShutdown's watchdog ends the process with no flush).
  if (!judge->Finish(d)) {
    FlushLog();
    return;
  }
  if (g_printed.exchange(true)) {
    FlushLog();
    return;
  }
  uint64_t ro[3], wm[3];
  for (int v = 0; v < 3; ++v) {
    ro[v] = g_read_only[v].load(std::memory_order_relaxed);
    wm[v] = g_watched_max[v].load(std::memory_order_relaxed);
  }
  char line[256];
  std::snprintf(line, sizeof line,
                "[rb] judge guest protect: checked=%llu read_only a0=%llu c0=%llu e0=%llu watched_max a0=%llu c0=%llu "
                "e0=%llu",
                static_cast<unsigned long long>(g_checked.load(std::memory_order_relaxed)),
                static_cast<unsigned long long>(ro[0]), static_cast<unsigned long long>(ro[1]),
                static_cast<unsigned long long>(ro[2]), static_cast<unsigned long long>(wm[0]),
                static_cast<unsigned long long>(wm[1]), static_cast<unsigned long long>(wm[2]));
  LogOp(ro[0] + ro[1] + ro[2] == 0 ? 0 : 1, line);
  std::snprintf(line, sizeof line, "[rb] judge commit queries: calls=%llu sum=%llu max=%llu",
                static_cast<unsigned long long>(g_commit_calls.load(std::memory_order_relaxed)),
                static_cast<unsigned long long>(g_commit_queries.load(std::memory_order_relaxed)),
                static_cast<unsigned long long>(g_commit_max.load(std::memory_order_relaxed)));
  LogOp(0, line);  // R318; carries none of rb_judge_report.py's marks, so the tool passes it by
  FlushLog();  // W10: the totals and protect lines reach the log before OnShutdown's 5 s watchdog can end the process
}

void JudgeAtDriverCut(uint8_t* base) {
  g_guest_base = base;
  if (base == nullptr || !g_made.load(std::memory_order_relaxed)) return;
  if (g_cuts++ % kWalkEvery == 0) WalkWatched(base);
}

}  // namespace doa4::rb::judge
