// The driver's glue (rollback savestate core, Stage 3, T15; rb_driver.h; brief t15-brief.md P1, P2, P6, P7, P8).
// Rollback target only (dead_or_alive_4_rb). Binds the pure driver's DriverOps to the exe: rex::savestate (the log,
// the cut gate, the drain, the stats, Disable), ParkOthersNow, the flows (rb_fiber.h), the game's fiber registry
// (FiberRecordsForRollback, doa4_app_hooks.cpp), SavePtr, the game heap's routing switch (rb_heap.h), the list's lines
// (rb_list_glue.cpp) and TerminateProcess; reads DOA4_RB_DRIVER and DOA4_RB_LOAD_SMOKE once (raw getenv, as the other
// rb switches); prints the "[rb] frame" lines.
//
// Guest bytes: the fiber records are read and written through the save view (SavePtr) a page at a time, as a
// 2640-byte record can cross a page boundary and SavePtr(a) is only good up to the end of a's page (savestate.h). The
// writes happen only inside LoadFrame, after Load(F) wrote the log's pages through the same view, with the other
// threads parked: they put back frame F's bytes (copied at F's cut, before Boundary(F)), so they are never announced
// (announce_sites.txt: class control, as the load's own writes).
//
// What no host test shows (the wiring list): this file's bindings; the fight byte's read; the close sequence on real
// threads (OnClosing on the UI thread while the main guest thread is in its cut); the registry accessor; SavePtr's
// page crossing; the real census rows and clock; T16e (ledger R296): the judge's install (TheInstalled makes the
// driver, then rb_judge_glue.cpp's MakeJudge, and sets the judge before the first Cut), FinishJudge after Close's
// Driver::Close, and DriverCut handing the guest base to JudgeAtDriverCut before each Cut. T18c (ledger R404 (5),
// R408): rung 2's install (DOA4_RB_RUNG2* parsed once before ReadConfig's lines; on and not refused, it refuses the
// smoke and the judge, and with the driver on its hook takes the judge slot), FinishRung2 after FinishJudge.

#include "doa4_alpha_colours.h"
#include "doa4_costume_moves.h"
#include "rollback/rb_announce.h"
#include "rollback/rb_chain.h"
#include "rollback/rb_d3d_shader_state.h"
#include "rollback/rb_driver.h"
#include "rollback/rb_changed.h"
#include "rollback/rb_heap.h"
#include "rollback/rb_host_ring.h"
#include "rollback/rb_judge_glue.h"
#include "rollback/rb_judge_point.h"
#include "rollback/rb_list.h"
#include "rollback/rb_rewind.h"
#include "rollback/rb_rung2.h"
#include "rollback/rb_rung2_glue.h"

#include <xmmintrin.h>

#include <algorithm>
#include <chrono>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <type_traits>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include "rollback/rb_judge_walk_win.h"
#endif

#include <rex/kernel/object/kernel_thread.h>
#include <rex/kernel/savestate_glue.h>
#include <rex/logging/log_category.h>
#include <rex/logging/logger.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>
#include <rex/savestate.h>

#include "net/np_rollback_glue.h"
#include "net/np_rules.h"
#include "net/np_session.h"
#include "retail/rpo_rollback_runtime.h"

extern "C" {
REX_EXTERN(__imp__sub_829BBCF0);
}

namespace doa4::rb {

namespace {

constexpr uint32_t kFightState = 0x830ACF85u;  // == 2 while a round is fought (R-12; np_digest.h kFightState)
constexpr uint32_t kPage = 0x1000u;

static_assert(std::is_trivially_copyable_v<::PPCContext>, "the host block copies the caller's context as bytes");

bool SdkEnabled() { return rex::savestate::Enabled(); }
void SdkStart(uint32_t window) { rex::savestate::Start(window); }
void SdkStop() { rex::savestate::Stop(); }
void SdkBoundary(uint32_t frame) { rex::savestate::Boundary(frame); }
bool SdkCanLoad(uint32_t frame) { return rex::savestate::CanLoad(frame); }
rex::savestate::LoadResult SdkLoad(uint32_t frame) { return rex::savestate::Load(frame); }
void SdkMark(uint32_t frame, uint32_t reason) { rex::savestate::MarkNotLoadable(frame, reason); }
bool SdkCutBegin() {
  if (doa4::rpo::rollback::Active()) WaitHostKind2Idle();
  return rex::savestate::CutBegin();
}
void SdkCutEnd() { rex::savestate::CutEnd(); }
rex::savestate::GpuDrain SdkDrain(uint32_t ms) { return rex::savestate::DrainGpu(ms); }

// P7: pages, overflow, kind3_miss and not_loadable from FrameStats; the detector's count and its kept triples by
// site from DetectorFrameStats. Both take the log's lock shared: called inside the cut only (never after Disable).
void SdkFrameLog(uint32_t frame, FrameLog* out) {
  const rex::savestate::LogStats s = rex::savestate::FrameStats(frame);
  const rex::savestate::DetectorStats d = rex::savestate::DetectorFrameStats(frame);
  *out = FrameLog{};
  out->pages = s.pages;
  out->overflow = s.overflow;
  out->kind3_miss = s.kind3_miss;
  out->not_loadable = s.not_loadable;
  out->kind3_page = s.kind3_page;      // T15f (R-22): the frame's first kind-3 miss
  out->kind3_thread = s.kind3_thread;
  out->det_count = d.count;
  const uint32_t kept = std::min<uint32_t>(d.kept, rex::savestate::kDetectorKept);
  out->det_kept = kept;
  for (uint32_t i = 0; i < kept; ++i) {
    const uint32_t site = uint32_t(d.triples[i].site);
    out->det_site[site < kDetectorSites ? site : kDetectorSites - 1] += 1;
    out->det_keys[i] = d.triples[i].page_key;  // T15f (R-22): the kept triples' page keys, in order
  }
}

uint32_t CallerId() {
  if (!rex::kernel::KernelThread::IsInThread()) return 0;
  rex::kernel::KernelThread* const thread = rex::kernel::KernelThread::GetCallingThread();
  return thread != nullptr ? thread->GetThreadID() : 0;
}

bool SaveFibersOp(FiberSnapshot* out) { return SaveFibers(out); }
bool CanLoadFibersOp(const FiberSnapshot& s, FiberRefusal* why) { return CanLoadFibers(s, why); }
bool LoadFibersOp(const FiberSnapshot& s, FiberRefusal* why) { return LoadFibers(s, why); }

// The save view, a page at a time (a record may cross a page; SavePtr(a) is good to the end of a's page).
bool SaveViewRead(uint32_t address, uint8_t* out, uint32_t n) {
  if (!rex::savestate::Enabled()) return false;
  uint32_t done = 0;
  while (done < n) {
    const uint32_t a = address + done;
    const uint32_t chunk = std::min<uint32_t>(n - done, kPage - (a & (kPage - 1)));
    const uint8_t* const src = rex::savestate::SavePtr(a);
    if (src == nullptr) return false;
    std::memcpy(out + done, src, chunk);
    done += chunk;
  }
  return true;
}

bool SaveViewWriteChecked(uint32_t address, const uint8_t* in, uint32_t n) {
  if (!rex::savestate::Enabled()) return false;
  uint32_t done = 0;
  while (done < n) {
    const uint32_t a = address + done;
    const uint32_t chunk = std::min<uint32_t>(n - done, kPage - (a & (kPage - 1)));
    uint8_t* const dst = rex::savestate::SavePtr(a);
    if (dst == nullptr) return false;
    std::memcpy(dst, in + done, chunk);
    done += chunk;
  }
  return true;
}

void SaveViewWrite(uint32_t address, const uint8_t* in, uint32_t n) { (void)SaveViewWriteChecked(address, in, n); }

bool SaveViewCommitted(uint32_t address, uint32_t n);

bool SaveViewReadBe32(uint32_t address, uint32_t* out) {
  uint8_t b[4] = {};
  if (!SaveViewRead(address, b, 4)) return false;
  *out = (uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | uint32_t{b[3]};
  return true;
}

// Runtime savestate ring capacity: 20 frames (within SDK kMaxWindow = 64) gives headroom for consecutive
// multi-frame rollbacks without evicting the oldest confirmed cut while keeping memory overhead ~1 MB.
constexpr uint32_t kRuntimeDriverWindow = 20;

HostRing& TheHostRing() {
  static HostRing* const ring = new HostRing(kRuntimeDriverWindow);
  return *ring;
}

void CaptureHostSnap(uint32_t save_frame, int64_t np_frame) {
  HostSnap snap;
  snap.save_frame = save_frame;
  snap.np_frame = np_frame;
  snap.clocks = rewind::TheClocks().Snapshot();
  if (snap.clocks.result.status != rewind::ClockStatus::kOk) {
    snap.invalid_why = std::string("clocks: ") + rewind::ClockStatusName(snap.clocks.result.status);
    TheHostRing().Push(std::move(snap));
    return;
  }
  if (!doa4::np::det::CountersGet(snap.counters.data(), doa4::np::det::kGlueCounterCount)) {
    snap.invalid_why = "counters unreadable";
    TheHostRing().Push(std::move(snap));
    return;
  }
  snap.seeds = doa4::np::det::SeedsGet();
  snap.pause_reset = doa4::np::PauseResetGet();
  snap.alpha_trail = doa4::alpha_colours::SnapshotTrailState();
  snap.moves = doa4::costume_moves::Snapshot();
  uint32_t device = 0;
  if (!SaveViewCommitted(judge::kD3dDevicePtr, 4) || !SaveViewReadBe32(judge::kD3dDevicePtr, &device)) {
    snap.invalid_why = "device unreadable";
    TheHostRing().Push(std::move(snap));
    return;
  }
  if (!rung2::DeviceInRange(device)) {
    snap.invalid_why = "device out of range";
    TheHostRing().Push(std::move(snap));
    return;
  }
  snap.device = device;
  const uint32_t decl_addr = device + rung2::kDeclOffset;
  if (!SaveViewCommitted(decl_addr, 4) || !SaveViewRead(decl_addr, snap.decl, 4) ||
      !CaptureD3dShaderState(device, &snap.d3d_shader_state, SaveViewRead, SaveViewCommitted) ||
      !SaveViewCommitted(rung2::kD3dPresentCount, 4) || !SaveViewRead(rung2::kD3dPresentCount, snap.d3d, 4) ||
      !SaveViewCommitted(rung2::kD3dRing1Index, 8) || !SaveViewRead(rung2::kD3dRing1Index, snap.d3d + 4, 8) ||
      !SaveViewCommitted(rung2::kD3dRing1Slots, rung2::kD3dRing1SlotsBytes) ||
      !SaveViewRead(rung2::kD3dRing1Slots, snap.d3d_ring1_slots, rung2::kD3dRing1SlotsBytes) ||
      !SaveViewCommitted(rung2::kD3dRing2Index, 8) || !SaveViewRead(rung2::kD3dRing2Index, snap.d3d + 12, 8)) {
    snap.invalid_why = "d3d state unreadable";
    TheHostRing().Push(std::move(snap));
    return;
  }
  snap.valid = true;
  TheHostRing().Push(std::move(snap));
}

void FightStopOp(const FightTotals& totals) {
  TheHostRing().Clear();
  ListFightStop(totals);
}

// R216: every page of the range committed in the save view. A save-view page no guest view has committed is reserved
// there and a read faults (savestate.h, SavePtr). The SDK's query is rex::memory::QueryProtect (rex/memory/utils.h:115,
// a VirtualQuery: an uncommitted page answers kNoAccess); this calls VirtualQuery itself, as doa4_alpha_select_hooks.cpp's
// Committed does, so the exe takes no new SDK import. One call a page (a record spans one or two).
bool SaveViewCommitted(uint32_t address, uint32_t n) {
  if (!rex::savestate::Enabled() || n == 0) return false;
  const uint32_t last = address + n - 1;
  for (uint32_t page = address & ~(kPage - 1);; page += kPage) {
    const uint8_t* const p = rex::savestate::SavePtr(page < address ? address : page);
#if defined(_WIN32)
    MEMORY_BASIC_INFORMATION info{};
    if (p == nullptr || VirtualQuery(p, &info, sizeof info) == 0 || info.State != MEM_COMMIT ||
        (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0 || info.Protect == 0) {
      return false;
    }
#else
    if (p == nullptr || !doa4::rb::judge::PageCommitted(p)) {
      return false;
    }
#endif
    if (page >= (last & ~(kPage - 1))) break;
  }
  return true;
}

// T15g fix 1 F3 (review C-M1): the memcpy puts back the cached MXCSR (fpscr.csr) but not the register; the generated
// code toggles flush mode by testing the cache (enableFlushMode / disableFlushMode, rex/ppc/context.h), so the register
// is set from the restored cache right after the write-back (setcsr: the platform's MXCSR store). Only when the whole
// context was written back.
void WriteCtx(void* ctx, const uint8_t* bytes, size_t n) {
  std::memcpy(ctx, bytes, std::min(n, sizeof(::PPCContext)));
  if (n >= sizeof(::PPCContext)) {
    ::PPCContext* const c = static_cast<::PPCContext*>(ctx);
    c->fpscr.SetCSR(c->fpscr.csr);
  }
}

// T15f (plan R-21; fix 2, plan R-34): the kind 1 and host kind 2 sets' copy and write-back (rex::savestate
// CopyThreadNv / WriteThreadNv, under the global critical region; the write also requires this driver's held cut).
bool CopyNvOp(uint32_t id, uint8_t* out) { return rex::savestate::CopyThreadNv(id, out); }
void CopyNvBatchOp(const uint32_t* ids, uint8_t* const* outs, bool* oks, size_t count) {
  rex::savestate::CopyThreadsNvBatch(ids, outs, oks, count);
}
bool WriteNvOp(uint32_t id, const uint8_t* in) { return rex::savestate::WriteThreadNv(id, in); }

constexpr uint32_t kGuestStackRedZone = 0x400u;    // 1024 B below sp (covers 288 B PPC64 red zone + alignment)
constexpr uint32_t kGuestStackMaxBytes = 0x100000u;  // 1 MiB sanity cap per stack

uint32_t LoadBe32Buf(const uint8_t* p) {
  return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | uint32_t{p[3]};
}

// Mode 2: collect live guest stack slices for the caller thread, all parked kind-1 guest threads, and all live
// CreateFiber stacks tracked by ListState::Fibers(). Deduplicated by stack top (hi), taking the union (min start).
bool CollectGuestStacksOp(const void* ctx, size_t ctx_bytes, const rex::savestate::ThreadRow* rows, size_t row_count,
                          const uint32_t* /*records*/, const uint8_t* record_bytes, size_t record_count,
                          std::vector<GuestStackRange>* out) {
  out->clear();
  if (ctx == nullptr || ctx_bytes < sizeof(::PPCContext)) return false;
  std::vector<std::pair<uint32_t, uint32_t>> by_hi;  // (hi, start)
  by_hi.reserve(64);
  auto add_stack = [&](uint32_t lo, uint32_t hi, uint32_t sp) -> bool {
    if (lo >= hi || (hi - lo) > kGuestStackMaxBytes) return false;
    uint32_t start = lo;
    if (sp >= lo && sp <= hi) {
      start = (sp - lo > kGuestStackRedZone) ? (sp - kGuestStackRedZone) : lo;
    }
    for (auto& kv : by_hi) {
      if (kv.first == hi) {
        if (start < kv.second) kv.second = start;
        return true;
      }
    }
    by_hi.emplace_back(hi, start);
    return true;
  };

  // 1. Caller (main guest thread).
  const auto* ppc = static_cast<const ::PPCContext*>(ctx);
  uint32_t caller_lo = 0, caller_hi = 0;
  if (!StackBounds(&SaveViewReadBe32, ppc->r13.u32, ppc->r1.u32, &caller_lo, &caller_hi)) return false;
  if (!add_stack(caller_lo, caller_hi, ppc->r1.u32)) return false;

  // 2. Parked kind-1 guest threads (caller skipped).
  const uint32_t caller_id = CallerId();
  for (size_t i = 0; i < row_count; ++i) {
    const rex::savestate::ThreadRow& r = rows[i];
    if (r.id == caller_id || r.kind != 1) continue;
    if ((r.kthread & 3u) != 0 || r.kthread < 0x10000u) return false;
    uint32_t hi = 0, lo = 0;
    if (!SaveViewReadBe32(r.kthread + 0x5Cu, &hi) || !SaveViewReadBe32(r.kthread + 0x60u, &lo)) return false;
    if (!add_stack(lo, hi, r.sp)) return false;
  }

  // 3. All currently-live guest fiber stacks tracked by ListState::Fibers().
  if (const ListState* list = ListStateForRung2(); list != nullptr) {
    const auto fib_spans = list->Fibers().Snapshot();
    for (const Span& fs : *fib_spans) {
      const uint32_t lo = fs.lo;
      const uint32_t hi = uint32_t(fs.hi);
      if (lo >= hi || (hi - lo) > kGuestStackMaxBytes) continue;
      bool matched = false;
      for (size_t k = 0; k < record_count; ++k) {
        const uint8_t* const rec = record_bytes + k * kFiberRecordBytes;
        const uint32_t rec_hi = LoadBe32Buf(rec + 4u);
        const uint32_t rec_lo = LoadBe32Buf(rec + 12u);
        if (rec_hi == hi && rec_lo == lo) {
          const uint32_t rec_sp = LoadBe32Buf(rec + 52u);  // low 32 bits of BE64 std r1,48(r5)
          if (rec_sp >= lo && rec_sp <= hi) {
            (void)add_stack(lo, hi, rec_sp);
            matched = true;
          }
        }
      }
      if (!matched) {
        (void)add_stack(lo, hi, lo);
      }
    }
  }

  std::sort(by_hi.begin(), by_hi.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
  for (const auto& [hi, start] : by_hi) {
    if (hi > start) out->push_back(GuestStackRange{start, 0, hi - start});
  }
  return true;
}

void CutPublished() {}  // T15 fix 1 F2 (ledger R220): the host test's seam; nothing in the exe

// T15g fix 1 F1 (rb_changed.h): the window-changed flag.
bool TakeChanged() { return TakeWindowChanged(); }
bool PeekChanged() { return PeekWindowChanged(); }

uint64_t NowUs() {
  return uint64_t(
      std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count());
}
void Sleep1ms() {
#if defined(_WIN32)
  Sleep(1);
#else
  std::this_thread::sleep_for(std::chrono::milliseconds(1));
#endif
}

// T15f: nv= (the sets copied at this cut: kind 1 and host kind 2 rows, fix 2 / R-34) inside the parentheses after
// records=, and in bytes=; R-22: when kind3_miss > 0, " kind3_page=<hex> kind3_thread=<name>" at the end (the sealed
// frame's first kind-3 miss; name "none" when the seam gave none). T15f fix 2 (Y5): nv_us= (the copy loop's time)
// right after boundary_us=.
bool RbVerboseLog() {
  static const bool on = []() {
    const char* e = std::getenv("DOA4_RB_VERBOSE_LOG");
    return e != nullptr && e[0] == '1';
  }();
  return on;
}

void FrameLineOp(const FrameLine& l) {
  if (l.np_frame >= 0 && l.reason == 0) {
    CaptureHostSnap(l.n, l.np_frame);
  }
  if (!RbVerboseLog() && l.reason == 0 && l.log.overflow == 0 && l.log.det_count == 0) {
    return;
  }
  char kind3[96] = "";
  if (l.log.kind3_miss > 0) {
    std::snprintf(kind3, sizeof kind3, " kind3_page=%X kind3_thread=%s", l.log.kind3_page,
                  l.log.kind3_thread != nullptr ? l.log.kind3_thread : "none");
  }
  REXLOG_INFO(
      "[rb] frame n={} np={} sealed={} pages={} overflow={} kind3_miss={} not_loadable={} park={} park_us={} "
      "boundary_us={} nv_us={} det={} det_sites={}/{}/{}/{}/{}/{}/{} bytes={} (ctx={} stacks={} records={} nv={}){}",
      l.n, l.np_frame, l.sealed, l.log.pages, l.log.overflow, l.log.kind3_miss, l.reason, l.park, l.park_us,
      l.boundary_us, l.nv_us, l.log.det_count, l.log.det_site[0], l.log.det_site[1], l.log.det_site[2], l.log.det_site[3],
      l.log.det_site[4], l.log.det_site[5], l.log.det_site[6], l.ctx_bytes + l.stack_bytes + l.record_bytes + l.nv_bytes,
      l.ctx_bytes, l.stack_bytes, l.record_bytes, l.nv_bytes, kind3);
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
    if (!RbVerboseLog() && text != nullptr &&
        (std::strncmp(text, "[rb] nv restored ", 17) == 0 || std::strncmp(text, "[rb] load ", 10) == 0)) {
      return;
    }
    REXLOG_INFO("{}", text);
  }
}

void HeapRoutingOff() { StopGameHeapRouting(); }
void SdkDisable() { rex::savestate::Disable(); }
void Terminate(uint32_t code) {
  FlushLog();
#if defined(_WIN32)
  TerminateProcess(GetCurrentProcess(), UINT(code));
#else
  std::_Exit(static_cast<int>(code));
#endif
}

DriverOps MakeOps() {
  DriverOps o{};
  o.enabled = &SdkEnabled;
  o.start = &SdkStart;
  o.stop = &SdkStop;
  o.boundary = &SdkBoundary;
  o.can_load = &SdkCanLoad;
  o.load = &SdkLoad;
  o.mark_not_loadable = &SdkMark;
  o.cut_begin = &SdkCutBegin;
  o.cut_end = &SdkCutEnd;
  o.drain_gpu = &SdkDrain;
  o.frame_log = &SdkFrameLog;
  o.park_others = &ParkOthersNow;
  o.caller_id = &CallerId;
  o.save_fibers = &SaveFibersOp;
  o.can_load_fibers = &CanLoadFibersOp;
  o.load_fibers = &LoadFibersOp;
  o.fiber_records = &FiberRecordsForRollback;
  o.guest_committed = &SaveViewCommitted;
  o.read_guest = &SaveViewRead;
  o.write_guest = &SaveViewWrite;
  o.write_ctx = &WriteCtx;
  o.copy_nv = &CopyNvOp;
  o.write_nv = &WriteNvOp;
  o.cut_published = &CutPublished;
  o.take_changed = &TakeChanged;
  o.peek_changed = &PeekChanged;
  o.now_us = &NowUs;
  o.sleep_1ms = &Sleep1ms;
  o.fight_start = &ListFightStart;
  o.frame_sealed = &ListFrameSealed;
  o.fight_stop = &FightStopOp;
  o.frame_line = &FrameLineOp;
  o.log = &LogOp;
  o.heap_routing_off = &HeapRoutingOff;
  o.disable = &SdkDisable;
  o.terminate = &Terminate;
  o.copy_nv_batch = &CopyNvBatchOp;
  o.collect_guest_stacks = &CollectGuestStacksOp;
  return o;
}

// T18c (R404 (5), S5 m2): rung2_on = DOA4_RB_RUNG2 parsed on and not refused. With the driver on, a smoke asked for
// is refused ("[rb] load smoke refused: rung2 on", before the driver line) and the config carries load_smoke false.
DriverConfig ReadConfig(bool rung2_on) {
  DriverConfig c;
  c.window = kRuntimeDriverWindow;
  const char* on = std::getenv("DOA4_RB_DRIVER");
  c.on = !(on != nullptr && std::strcmp(on, "0") == 0);
  const char* smoke = std::getenv("DOA4_RB_LOAD_SMOKE");
  c.load_smoke = smoke != nullptr && std::strcmp(smoke, "1") == 0;
  if (c.on && rung2_on && c.load_smoke) {
    REXLOG_WARN("[rb] load smoke refused: rung2 on");
    c.load_smoke = false;
  }
  if (!c.on) {
    REXLOG_WARN("[rb] driver off (DOA4_RB_DRIVER=0): no savestate is taken");
  } else {
    REXLOG_INFO("[rb] driver on: window {}, load smoke {}", c.window, c.load_smoke ? "on" : "off");
  }
  return c;
}

// Made at the first use (the first cut on the main guest thread, or Close on the UI thread); never destroyed (the
// process ends under it). T16e (Z38): one function-local static holds the driver and the judge (null when off or
// refused), made once by C++ static init, so Close on the UI thread sees both through the same guard; the judge is set
// before the first Cut (rb_driver.h SetJudge).
// T18c: the rung2 slot beside the judge (one of the two at most is non-null: rung 2 on refuses the judge).
struct Installed {
  Driver* driver;
  judge::PointJudge* judge;
  JudgeHook* rung2;
  bool always_save;
};
Installed& TheInstalled() {
  static Installed it = [] {
    const rung2::Rung2Config& r2 = Rung2Switches();  // parsed once, before ReadConfig's lines (S5 m2)
    const bool rung2_on = r2.on && r2.refused.empty();
    const DriverConfig c = ReadConfig(rung2_on);
    Driver* const d = new Driver(MakeOps(), c);
    judge::PointJudge* const j = judge::MakeJudge(c.on, c.load_smoke, rung2_on);
    if (j != nullptr) d->SetJudge(j);
    JudgeHook* const r = MakeRung2(c.on, &Terminate);
    if (r != nullptr) d->SetJudge(r);
    const char* on_env = std::getenv("DOA4_RB_DRIVER");
    const bool forced_on = on_env != nullptr && std::strcmp(on_env, "1") == 0;
    const bool always_save = forced_on || c.load_smoke || j != nullptr || r != nullptr;
    if (c.on && !always_save) {
      REXLOG_INFO("[rb] driver gate: savestates on-demand (active rollback sessions only)");
    }
    return Installed{d, j, r, always_save};
  }();
  return it;
}
Driver& TheDriver() { return *TheInstalled().driver; }

// Closes a CRI ADXF handle opened on a speculative frame that was rolled back out of guest memory.
// CRI ADXF/ADXSTM/cvFs globals live outside the savestate range, so leaving the handle open leaks a slot
// or causes stale completion state on re-simulation. Preserves registers, MXCSR, virtual clock, det
// counters (closing can invoke inline CRI jobs), and dead guest stack bytes.
void CloseSpeculativeAdxf(::PPCContext& ctx, uint8_t* base, uint32_t handle) {
  const ::PPCContext saved = ctx;
  const unsigned csr = _mm_getcsr();
  const doa4::np::ThreadClock saved_clock = doa4::np::det::SaveCurrentThreadClock();
  uint32_t saved_counters[doa4::np::det::kGlueCounterCount] = {};
  const bool have_counters = doa4::np::det::CountersGet(saved_counters, doa4::np::det::kGlueCounterCount);
  uint8_t stack_below[4096];
  uint8_t stack_params[32];
  const uint32_t sp = ctx.r1.u32;
  const bool save_stack = sp >= 0x70004000u && sp < 0x80000000u;
  if (save_stack) {
    std::memcpy(stack_below, base + sp - sizeof(stack_below), sizeof(stack_below));
    std::memcpy(stack_params, base + sp + 20, sizeof(stack_params));
  }
  ctx.r3.u64 = handle;
  __imp__sub_829BBCF0(ctx, base);
  if (save_stack) {
    DOA4_RB_ANNOUNCE(base + sp - sizeof(stack_below), sizeof(stack_below));
    std::memcpy(base + sp - sizeof(stack_below), stack_below, sizeof(stack_below));
    DOA4_RB_ANNOUNCE(base + sp + 20, sizeof(stack_params));
    std::memcpy(base + sp + 20, stack_params, sizeof(stack_params));
  }
  if (have_counters) {
    (void)doa4::np::det::CountersSet(saved_counters, doa4::np::det::kGlueCounterCount);
  }
  doa4::np::det::RestoreCurrentThreadClock(saved_clock);
  ctx = saved;
  _mm_setcsr(csr);
}

}  // namespace

void DriverCut(::PPCContext& ctx, uint8_t* base) {
  const Installed& inst = TheInstalled();
  const bool rb_needed = inst.always_save || doa4::rpo::rollback::Active() || doa4::np::OnlineRollbackActive();
  const bool fight = rb_needed && (base[kFightState] == 2);
  const int64_t np_frame = doa4::rpo::rollback::Active() ? doa4::rpo::rollback::CurrentCutKey()
                           : doa4::np::Active()          ? int64_t(doa4::np::CurrentFrame())
                                                         : -1;
  // T15g fix 1 F3: the evidence C-M1 asked for: cuts whose cached MXCSR differs from the previous cut's (every cut, in
  // a fight or not), printed as csr_changed= on "[rb] totals". Main guest thread only (the frame hook), so plain statics.
  static uint32_t prev_csr = 0;
  static bool have_prev = false;
  const uint32_t csr = ctx.fpscr.csr;
  if (have_prev && csr != prev_csr) inst.driver->NoteCsrChanged();
  prev_csr = csr;
  have_prev = true;
  if (inst.judge != nullptr) judge::JudgeAtDriverCut(base);  // T16e (Z35): the guest base before Cut; watched_max while a judge was made
  inst.driver->Cut(&ctx, sizeof ctx, fight, np_frame);
}

RbLoad LoadFrame(uint32_t frame) { return TheDriver().LoadFrame(frame); }

bool CanRollbackToNpFrame(int64_t target_np, std::string* why) {
  auto fail = [&](const std::string& w) {
    if (why != nullptr) *why = w;
    return false;
  };
  Driver& d = TheDriver();
  if (!d.Started() || d.Closing() || d.Dead()) return fail("driver not ready");
  const uint32_t save_frame = d.SaveOfNpFrame(target_np);
  if (save_frame == 0) return fail("not in ring");
  if (!rex::savestate::CanLoad(save_frame)) return fail("savestate not loadable");
  const HostSnap* const snap = TheHostRing().FindByNp(target_np);
  if (snap == nullptr) return fail("no host snap");
  if (!snap->valid) return fail(snap->invalid_why.empty() ? "invalid host snap" : snap->invalid_why);
  if (snap->save_frame != save_frame) return fail("host snap frame mismatch");
  const rewind::ClockResult cr = rewind::TheClocks().Check(snap->clocks);
  if (cr.status != rewind::ClockStatus::kOk) {
    return fail(std::string("clocks: ") + rewind::ClockStatusName(cr.status));
  }
  if (doa4::np::det::ExtraVblanks() != 0) return fail("extra vblanks pending");
  if (doa4::np::det::LimiterPending() != 0) return fail("limiter pending");
  rewind::AudioSnap audio_now;
  if (!doa4::np::det::AudioGet(&audio_now)) return fail("audio state not readable");
  if (audio_now.done != audio_now.budget) return fail("audio callback pending");
  uint32_t device_now = 0;
  if (!SaveViewCommitted(judge::kD3dDevicePtr, 4) || !SaveViewReadBe32(judge::kD3dDevicePtr, &device_now)) {
    return fail("device unreadable");
  }
  if (!rung2::DeviceInRange(device_now) || device_now != snap->device) return fail("device moved");
  if (!SaveViewCommitted(device_now + rung2::kDeclOffset, 4)) return fail("device decl uncommitted");
  if (!D3dShaderStateCommitted(device_now, SaveViewCommitted)) return fail("device shader state uncommitted");
  return true;
}

RbLoad LoadNpFrame(::PPCContext& ctx, uint8_t* base, uint32_t target_np, uint32_t current_np,
                   const doa4::np::FrameInput& target_input, bool discard_gpu, std::string* why) {
  if (!CanRollbackToNpFrame(int64_t(target_np), why)) {
    return RbLoad::kNotLoadable;
  }
  const HostSnap* const snap_ptr = TheHostRing().FindByNp(int64_t(target_np));
  if (snap_ptr == nullptr) {
    if (why != nullptr) *why = "no host snap";
    return RbLoad::kNotLoadable;
  }
  const uint32_t pre_load_adxf =
      (base != nullptr) ? rex::memory::load_and_swap<uint32_t>(base + doa4::np::rules::kAsyncReaderHandleAddr) : 0u;
  const HostSnap snap = *snap_ptr;
  struct ApplyCtx {
    const HostSnap* snap;
    uint32_t target_np;
    uint32_t current_np;
    const doa4::np::FrameInput* target_input;
    bool discard_gpu;
  } apply{&snap, target_np, current_np, &target_input, discard_gpu};
  auto apply_fn = [](void* u) -> bool {
    const auto* a = static_cast<const ApplyCtx*>(u);
    const HostSnap& s = *a->snap;
    if (!doa4::np::RewindOnlineForLoad(a->target_np, *a->target_input)) return false;
    if (rewind::TheClocks().Restore(s.clocks).status != rewind::ClockStatus::kOk) return false;
    if (!doa4::np::det::CountersSet(s.counters.data(), doa4::np::det::kGlueCounterCount)) return false;
    doa4::np::det::SeedsSet(s.seeds);
    doa4::np::PauseResetSet(s.pause_reset);
    doa4::alpha_colours::RestoreTrailState(s.alpha_trail);
    doa4::costume_moves::Restore(s.moves);
    rewind::TheHold().Arm(a->target_np, a->current_np);
    if (!SaveViewWriteChecked(s.device + rung2::kDeclOffset, s.decl, 4)) return false;
    if (!RestoreD3dShaderState(s.device, s.d3d_shader_state, SaveViewRead, SaveViewWriteChecked, SaveViewCommitted)) {
      return false;
    }
    if (!SaveViewWriteChecked(rung2::kD3dPresentCount, s.d3d, 4) ||
        !SaveViewWriteChecked(rung2::kD3dRing1Index, s.d3d + 4, 8) ||
        !SaveViewWriteChecked(rung2::kD3dRing1Slots, s.d3d_ring1_slots, rung2::kD3dRing1SlotsBytes) ||
        !SaveViewWriteChecked(rung2::kD3dRing2Index, s.d3d + 12, 8)) {
      return false;
    }
    TheHostRing().PruneAfter(int64_t(a->target_np));
    if (a->discard_gpu) {
      rex::savestate::BeginGpuDiscard();
    }
    return true;
  };
  const RbLoad r = TheDriver().LoadCut(&ctx, sizeof ctx, snap.save_frame, apply_fn, &apply);
  if (r == RbLoad::kOk && base != nullptr) {
    const uint32_t post_load_adxf =
        rex::memory::load_and_swap<uint32_t>(base + doa4::np::rules::kAsyncReaderHandleAddr);
    if (doa4::np::rules::ShouldCloseSpeculativeAdxf(pre_load_adxf, post_load_adxf)) {
      CloseSpeculativeAdxf(ctx, base, pre_load_adxf);
      REXLOG_INFO("[rb] closed speculative CRI ADXF handle 0x{:08X} on rollback {} -> {} (restored=0x{:08X})",
                  pre_load_adxf, current_np, target_np, post_load_adxf);
    }
  }
  if (r != RbLoad::kOk && why != nullptr && why->empty()) {
    *why = RbLoadName(r);
  }
  return r;
}

bool CanRollbackToRpoCut(int64_t target_cut_key, std::string* why) {
  auto fail = [&](const std::string& w) {
    if (why != nullptr) *why = w;
    return false;
  };
  if (target_cut_key < 0) return fail("invalid cut key");
  Driver& d = TheDriver();
  if (!d.Started() || d.Closing() || d.Dead()) return fail("driver not ready");
  const uint32_t save_frame = d.SaveOfNpFrame(target_cut_key);
  if (save_frame == 0) return fail("not in ring");
  if (!rex::savestate::CanLoad(save_frame)) return fail("savestate not loadable");
  const HostSnap* const snap = TheHostRing().FindByNp(target_cut_key);
  if (snap == nullptr) return fail("no host snap");
  if (!snap->valid) return fail(snap->invalid_why.empty() ? "invalid host snap" : snap->invalid_why);
  if (snap->save_frame != save_frame) return fail("host snap frame mismatch");
  const rewind::ClockResult cr = rewind::TheClocks().Check(snap->clocks);
  if (cr.status != rewind::ClockStatus::kOk) {
    return fail(std::string("clocks: ") + rewind::ClockStatusName(cr.status));
  }
  if (doa4::np::det::ExtraVblanks() != 0) return fail("extra vblanks pending");
  if (doa4::np::det::LimiterPending() != 0) return fail("limiter pending");
  rewind::AudioSnap audio_now;
  if (doa4::np::det::AudioGet(&audio_now) && audio_now.done != audio_now.budget) {
    return fail("audio callback pending");
  }
  uint32_t device_now = 0;
  if (!SaveViewCommitted(judge::kD3dDevicePtr, 4) || !SaveViewReadBe32(judge::kD3dDevicePtr, &device_now)) {
    return fail("device unreadable");
  }
  if (!rung2::DeviceInRange(device_now) || device_now != snap->device) return fail("device moved");
  if (!SaveViewCommitted(device_now + rung2::kDeclOffset, 4)) return fail("device decl uncommitted");
  if (!D3dShaderStateCommitted(device_now, SaveViewCommitted)) return fail("device shader state uncommitted");
  return true;
}

bool RpoLoadCanRetry(int64_t target_cut_key, RbLoad refused) {
  if (refused == RbLoad::kProtectOnRelease) return false;  // latched until the next Start
  const Driver& d = TheDriver();
  if (!d.Started() || d.Closing() || d.Dead()) return false;
  if (PeekWindowChanged()) return false;  // only the next cut takes the flag, and it marks the frame not loadable
  const uint32_t save_frame = d.SaveOfNpFrame(target_cut_key);
  return save_frame != 0 && rex::savestate::CanLoad(save_frame) && TheHostRing().FindByNp(target_cut_key) != nullptr;
}

RbLoad LoadRpoCut(::PPCContext& ctx, uint8_t* base, int64_t target_cut_key, int64_t current_cut_key, bool discard_gpu,
                  std::string* why, bool refuse_for_test) {
  if (!CanRollbackToRpoCut(target_cut_key, why)) {
    return RbLoad::kNotLoadable;
  }
  const HostSnap* const snap_ptr = TheHostRing().FindByNp(target_cut_key);
  if (snap_ptr == nullptr) {
    if (why != nullptr) *why = "no host snap";
    return RbLoad::kNotLoadable;
  }
  const uint32_t pre_load_adxf =
      (base != nullptr) ? rex::memory::load_and_swap<uint32_t>(base + doa4::np::rules::kAsyncReaderHandleAddr) : 0u;
  const HostSnap snap = *snap_ptr;
  struct ApplyCtx {
    const HostSnap* snap;
    int64_t target_cut_key;
    bool discard_gpu;
  } apply{&snap, target_cut_key, discard_gpu};
  auto apply_fn = [](void* u) -> bool {
    const auto* a = static_cast<const ApplyCtx*>(u);
    const HostSnap& s = *a->snap;
    if (rewind::TheClocks().Restore(s.clocks).status != rewind::ClockStatus::kOk) return false;
    if (!doa4::np::det::CountersSet(s.counters.data(), doa4::np::det::kGlueCounterCount)) return false;
    doa4::np::det::SeedsSet(s.seeds);
    doa4::np::PauseResetSet(s.pause_reset);
    doa4::alpha_colours::RestoreTrailState(s.alpha_trail);
    doa4::costume_moves::Restore(s.moves);
    if (!SaveViewWriteChecked(s.device + rung2::kDeclOffset, s.decl, 4)) return false;
    if (!RestoreD3dShaderState(s.device, s.d3d_shader_state, SaveViewRead, SaveViewWriteChecked, SaveViewCommitted)) {
      return false;
    }
    if (!SaveViewWriteChecked(rung2::kD3dPresentCount, s.d3d, 4) ||
        !SaveViewWriteChecked(rung2::kD3dRing1Index, s.d3d + 4, 8) ||
        !SaveViewWriteChecked(rung2::kD3dRing1Slots, s.d3d_ring1_slots, rung2::kD3dRing1SlotsBytes) ||
        !SaveViewWriteChecked(rung2::kD3dRing2Index, s.d3d + 12, 8)) {
      return false;
    }
    TheHostRing().PruneAfter(a->target_cut_key);
    if (a->discard_gpu) {
      rex::savestate::BeginGpuDiscard();
    }
    return true;
  };
  const uint32_t frame = refuse_for_test ? 0u : snap.save_frame;  // 0: no frame (SaveOfNpFrame)
  const RbLoad r = TheDriver().LoadCut(&ctx, sizeof ctx, frame, apply_fn, &apply);
  if (r == RbLoad::kOk && base != nullptr) {
    const uint32_t post_load_adxf =
        rex::memory::load_and_swap<uint32_t>(base + doa4::np::rules::kAsyncReaderHandleAddr);
    if (doa4::np::rules::ShouldCloseSpeculativeAdxf(pre_load_adxf, post_load_adxf)) {
      CloseSpeculativeAdxf(ctx, base, pre_load_adxf);
      REXLOG_INFO("[rb] closed speculative CRI ADXF handle 0x{:08X} on RPO rollback {} -> {} (restored=0x{:08X})",
                  pre_load_adxf, current_cut_key, target_cut_key, post_load_adxf);
    }
  }
  if (r != RbLoad::kOk && why != nullptr && why->empty()) {
    *why = RbLoadName(r);
  }
  return r;
}

void Close() {
  TheDriver().Close();
  judge::FinishJudge(TheInstalled().judge, TheDriver());  // T16e (Z38): after Driver::Close; Finish prints once
  FinishRung2(TheInstalled().rung2, TheDriver());          // T18c: the rung 2 totals, at most once
}

}  // namespace doa4::rb
