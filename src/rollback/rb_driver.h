// The driver: Save and Load in a fight (rollback savestate core, Stage 3, T15; design 6.6, 6.7, 6.10, G1; plan R-11 to
// R-17, B5, M2, M10, M11; brief t15-brief.md P1-P13 and Q1-Q14, ledger R214, R215). Rollback target only
// (dead_or_alive_4_rb).
//
// Two halves:
// - The pure driver (class Driver, rb_driver.cpp): the cut's order, the ring of host blocks, the site compare,
//   LoadFrame's refusals and call order, the close sequence's order and the counters. Every SDK, game and clock call
//   goes through one struct of function pointers (DriverOps), as rb_list's WatchOps, so the host test
//   (tests/host/rb_driver_host_test.cpp, run_rb_driver_test.bat) drives it with fakes.
// - The glue (rb_driver_glue.cpp): binds DriverOps to the SDK (rex::savestate), ParkOthersNow, the flows (rb_fiber.h),
//   the game's fiber registry (FiberRecordsForRollback, doa4_app_hooks.cpp), SavePtr and the fight byte; reads the
//   switches DOA4_RB_DRIVER and DOA4_RB_LOAD_SMOKE; makes the judge (MakeJudge, DOA4_RB_JUDGE*) and calls
//   JudgeAtDriverCut before every Cut; prints the "[rb]" lines; and gives DriverCut and Close.
//
// The cut (K1, P2): DriverCut(ctx, base) is called at the END of rb::ListFrame (after its drain), which the frame hook
// REX_HOOK_RAW(sub_824F4498) (np_session.cpp) calls on the main guest thread right before the original frame function.
// So the hook's order is: np::OnFrame, ListFrame (drain, then the cut), the original. It runs every frame of the
// rollback exe, np active or not; the fight byte decides. On by default; DOA4_RB_DRIVER=0 turns it off (logged once).
//
// At the cut, in order (P3, B5 at today's lines; Q3):
//   (1) the fight byte 0x830ACF85 == 2 (R-12: a round being fought), read by the glue;
//   (2) a fight and the log not started: Start(window);
//   (3) the log started (or to be stopped): CutBegin(); false (switch off, or a cut held) = no save this frame, counted
//       (cuts_refused), and NO CutEnd (R193); else ParkOthers;
//   (4) not a fight and started: ParkOthers kParked = Stop(), the "list stop" line, CutEnd(), done (the ring drops
//       with the log); not kParked = CutEnd(), counted stop_deferred, the Stop pending (Stop's contract is threads
//       parked, savestate.h:182). T15 fix 1 F1 (ledger R220): while it is pending, a non-fight cut retries only at every
//       kStopRetryEvery-th cut (the cuts between make no call, counted stop_retry_skipped); a fight cut while it is
//       pending: parked = Stop then Start (history dropped, n = 1); not parked = the frame as usual, then the frame
//       open across the round change marked kRoundCrossed after the Boundary that seals it (counted round_crossed).
//       Either way no load crosses a round. The cut publishes "in the cut", calls the cut_published seam, then reads
//       the closing flag (F2);
//   (5) the host block of frame n (BuildBlock copies the nv sets before Boundary, T15f), Boundary(n), then
//       MarkNotLoadable(n, reason) if any, the "[rb] frame" line, the judge hook (AtCut, T16c), the load smoke if due
//       (P8), then CutEnd().
//   Outside fights with the log stopped nothing parks. n is the driver's own counter (K10): open + 1; the first after
//   each Start is 1 (Q5); after LoadFrame(F) the next is F + 1 (savestate.h:200).
//
// The host block of frame n (P4, K4, K8, K9): the caller's whole PPCContext (its bytes); SaveFibers's snapshot; every
// record in the game's fiber registry copied whole (kFiberRecordBytes each, read page by page through SavePtr); and
// the census rows ParkOthers returned in this cut, kind 1 and 2 only (the parked kinds; kind 3 runs free and is never
// compared), the caller's own row skipped by id: id, site, sp, lr, ctx_hash (the SDK's CtxHash register set, K8), kind;
// T15f (R-21): at a parked cut, each host kind-2 row idle outside guest code (site 0, lr 0) also gets its whole hashed
// set copied (DriverOps copy_nv, kNvSetBytes); a kOk load writes those sets back (write_nv) after the fiber records and
// before the caller's context, and its site compare skips their hash but requires them idle now ("not idle now").
// T15f fix 2 (plan R-34, ledger R270-R272): every saved kind 1 row's set is copied too (any site, lr, start: the cut
// parked it) and written back the same way; its site compare skips its hash but requires it parked now ("not parked
// now", depth >= 1) at its saved site, sp and lr. SitesDiffer logs every differing row, then one summary line.
// A record whose page is not committed (its fiber deleted and the page given back) is skipped and counted (R216).
// The site compare (R216) is both ways: a saved kind 1 or 2 thread gone now, or a kind 1 or 2 thread now that F did not
// have, is kSitesDiffer (loading F with a thread F never had is unsafe).
//
// What the driver does NOT rewind (T15 (c)): np's frame number (State::frame) and the staged input. A load puts back
// guest memory, the flows, the fiber records and the caller's context; part 3 rewinds the rest (rung 2's class (b)).
//
// Threads: Cut and LoadFrame run on the main guest thread only (the frame hook). Close runs on the UI thread only (the
// game's OnClosing and OnShutdown). The counters Close prints are atomics written by the cut's thread (Q7). Close's
// steps 1-4 take no lock the cut can hold; step 5 (Disable) takes the page log's lock, bounded at 1 s with a lock-less
// fallback (savestate_switch.cpp DisableCore; T15g fix 1, review C X4).

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <rex/savestate.h>

#include "rb_fiber.h"
#include "rb_park.h"

struct PPCContext;  // rex/ppc/context.h (global namespace)

namespace doa4::np {
struct FrameInput;
}  // namespace doa4::np

namespace doa4::rb {

// R-17's not-loadable reasons (K7; the `reason` of MarkNotLoadable). Q3's mapping: 1 = ParkOthers returned kTimeout;
// 2 = kUnlisted (a kind 0 thread alive, or more rows than the driver's row buffer holds); 3 = SaveFibers false (a
// non-initial flow running: the main thread not on its own flow, or another thread on a task fiber); 4 = the host
// block could not be filled (a record read failed); 5 = the round changed while the Stop was deferred and the first
// fight cut of the new round did not park (T15 fix 1 F1 (b), ledger R220): marked on the frame that was open across the
// round change, after the Boundary that seals it, so by CanLoad's rule every older frame is refused (no load crosses a
// round). 6 = the window changed (T15g fix 1 F1, ledger R233; rb_changed.h): a list table (regions, physical, fibers),
// a thread stack's watch or drain, a game-heap segment, or a guest write made off the cut at a wall-clock moment
// changed while the sealed frame was open (the take at the cut, before Boundary(n), returned true). The guest writes
// marked (T15g fix 1 F4, fix 2 G2): SyncCostumeCounts' clamp and raise (UI thread), the Esc menu's unlock
// (UnlockWithBackup true), wipe (WipeWithBackup true) and tweak (TweakPatcher::Apply, every return) (UI thread), the
// DOA4_EXTRAS_TEST watcher's unlock (its own thread), and the Esc menu's live language text (doa4_language_hooks.cpp
// OnFrame, ApplyLiveRequest returned a value; the game thread, a wall-clock-chosen frame; T15f, R245 Minor 1); marked
// on the sealed frame after the round-crossed
// mark (MarkNotLoadable keeps the first reason, so a crossing keeps 5), so by CanLoad's rule no load crosses the
// change. Overflow keeps the log's own mark.
inline constexpr uint32_t kNotParked = 1;
inline constexpr uint32_t kUnlistedThread = 2;
inline constexpr uint32_t kFiberPremise = 3;
inline constexpr uint32_t kSaveFailed = 4;
inline constexpr uint32_t kRoundCrossed = 5;
inline constexpr uint32_t kListChanged = 6;
inline constexpr uint32_t kReasonCount = 7;  // 0 (none) to 6

inline constexpr uint32_t kDriverWindow = 10;        // Start(10) (plan T15 Step 1)
inline constexpr uint32_t kFiberRecordBytes = 2640;  // the guest CreateFiber's allocation (recon Q3b, rb_owner.h:49)
inline constexpr size_t kDriverRows = 256;           // census rows ParkOthers may return
inline constexpr size_t kDriverRecords = 256;        // the first registry read's room (grown once when too small)
inline constexpr uint32_t kGpuDrainMs = 100;         // DrainGpu's limit (plan R-18)
inline constexpr uint64_t kCloseWaitUs = 500000;     // Close's wait for the cut (K3)
inline constexpr uint32_t kSmokeEvery = 300;         // the smoke's loads: at the 300th, 600th and 900th Boundary (P8)
inline constexpr uint32_t kSmokeLoads = 3;
inline constexpr uint32_t kDetectorSites = 8;        // DetectorSite 0-6, one spare
inline constexpr uint32_t kStopRetryEvery = 30;      // a deferred Stop is retried at every 30th non-fight cut (F1 (a))
// Audited guest kind-2 loader thread idle wait (doa4_app_hooks.cpp LoaderLoopWithIdleWaits + doa4_loader_idle_wait):
// after a job runs and drains before a frame boundary, r27/r28/r31 hold dead job pointers even though the loader is
// parked at the exact same site, sp and lr. Copying/restoring its NV set avoids false kSitesDiffer refusals.
inline constexpr uint32_t kLoaderThreadStart = 0x823FC5A0u;
inline constexpr int kLoaderIdleWaitSite = 6;
inline constexpr uint32_t kLoaderIdleWaitLr = 0x823FC648u;

// LoadFrame's answer (K6, M10). Refusals in this order: kNotAtCut, kNotLoadable, kSitesDiffer, kFiberRunning, kGpuBusy,
// then Load's own: kNotStarted -> kNotLoadable, kProtectOnRelease, kNotLoadable, kNoMemory.
enum class RbLoad : uint8_t {
  kOk,
  kNotLoadable,
  kSitesDiffer,
  kGpuBusy,
  kFiberRunning,
  kNoMemory,
  kNotAtCut,
  kProtectOnRelease,
};
inline constexpr uint32_t kRbLoadCount = 8;
const char* RbLoadName(RbLoad r);

// One saved census row (P4). T15f (plan R-21, G3-I; ledger R256): kind (1 or 2, the census row's); nv_restore = a
// row whose set CopyThreadNv copied into nv at a parked save: a kind 1 row (T15f fix 2, plan R-34: any site, lr and
// start) or a kind-2 HOST row (start 0; T15f fix 1, ledger R258) idle outside guest code (site 0, lr 0). At a load
// its set is written back (DriverOps write_nv) instead of its hash being compared. A copy that failed leaves
// nv_restore false (the row keeps the hash compare; counted copy_nv_failed). Guest kind-2 rows (start != 0) and host
// kind-2 rows in another wait never copy. start: the census row's (ThreadRow::start), carried for that test.
// Memory (T15f fix 1, review 5): every saved row holds the whole nv array (kNvSetBytes = 1636 bytes)
// whether or not it was copied; the frame line's nv_bytes (bytes) and HostBlock::NvBytes count only the restored
// sets, so G5's memory figure is not the bytes field (it is at least saved rows x 1636 a frame).
struct SavedRow {
  uint32_t id = 0;
  int site = 0;
  uint32_t sp = 0;
  uint32_t lr = 0;
  uint64_t ctx_hash = 0;
  uint8_t kind = 0;
  uint32_t start = 0;  // T15f fix 1 (X1): the census row's start address (0 = a host thread)
  bool nv_restore = false;
  std::array<uint8_t, rex::savestate::kNvSetBytes> nv{};
};

// One live guest-stack byte range captured in HostBlock (Mode 2: REX_STACK_STORE_* exempt from store-map test).
struct GuestStackRange {
  uint32_t addr = 0;    // guest start address (inclusive)
  uint32_t offset = 0;  // byte offset inside HostBlock::guest_stack_bytes
  uint32_t size = 0;    // byte length
};

// The host block of one savestate frame (P4).
struct HostBlock {
  uint32_t frame = 0;
  int64_t np_frame = -1;              // np::CurrentFrame() when np was active at the cut, else -1 (the map, part 3)
  bool filled = false;                // every part copied (false: the frame is marked not loadable)
  std::vector<uint8_t> ctx;           // the caller's PPCContext, its bytes
  FiberSnapshot fibers;               // SaveFibers's snapshot
  std::vector<uint32_t> records;      // the registry's records (guest addresses), in its order
  std::vector<uint8_t> record_bytes;  // records.size() * kFiberRecordBytes
  std::vector<GuestStackRange> guest_stacks;  // Mode 2: live guest thread & fiber stack slices
  std::vector<uint8_t> guest_stack_bytes;     // flat backing buffer for guest_stacks
  std::vector<SavedRow> rows;         // kind 1 and 2 rows, the caller's skipped
  uint64_t StackBytes() const;
  uint64_t NvBytes() const;           // T15f: kNvSetBytes for each row with nv_restore
  uint64_t Bytes() const;             // ctx + fiber stacks + records + nv sets (the "[rb] frame" bytes field, Q7;
                                      // T15f: the nv sets added, as FrameLine's sum)
};

// A sealed frame's log counts (the glue: FrameStats and DetectorFrameStats).
struct FrameLog {
  uint32_t pages = 0;
  uint32_t overflow = 0;
  uint32_t kind3_miss = 0;
  uint32_t not_loadable = 0;
  uint32_t det_count = 0;                  // detector writes counted in the frame
  uint32_t det_site[kDetectorSites] = {};  // the kept triples (at most 64) by site
  // T15f (plan R-22): FrameStats' first kind-3 miss (page key 0xFFFFFFFF = none; name null = none), and the kept
  // triples' page keys in their order (det_kept of them).
  uint32_t kind3_page = 0xFFFFFFFFu;
  const char* kind3_thread = nullptr;
  uint32_t det_kept = 0;
  uint32_t det_keys[rex::savestate::kDetectorKept] = {};
};

// One "[rb] frame" line (P7, Q7): the cut of frame n, and the log counts of the frame its Boundary sealed (n - 1).
struct FrameLine {
  uint32_t n = 0;
  int64_t np_frame = -1;
  uint32_t sealed = 0;   // the frame Boundary(n) sealed (0: none, the first after Start or a load reopened it)
  FrameLog log;          // of `sealed`
  uint32_t reason = 0;   // the not-loadable reason marked on n (0 = none)
  uint64_t park_us = 0;  // ParkStats::waited_us
  uint64_t boundary_us = 0;
  // T15f fix 2 (plan R-34, ledger R271, Y5): the time BuildBlock's copy loop took (two now_us readings around it, only
  // when the loop runs, at a parked cut; 0 otherwise). Not in boundary_us, which times Boundary(n) only.
  uint64_t nv_us = 0;
  uint64_t ctx_bytes = 0, stack_bytes = 0, record_bytes = 0;
  uint64_t nv_bytes = 0;  // T15f (fix 2, R-34): the sets copied at this cut, kind 1 and host kind 2 rows (kNvSetBytes
                          // each), in the bytes sum; not the memory the saved rows' nv arrays hold (1636 bytes in every
                          // saved row, SavedRow)
  int park = 0;          // int(Park)
};

// A fight's totals (the "list stop" line's driver fields, P7, Q4).
struct FightTotals {
  uint32_t boundaries = 0;  // Boundary calls in this fight
  uint32_t last = 0;        // the open frame at Stop
  uint32_t kept_first = 0, kept_last = 0, kept = 0;  // the frames kept at Stop (the ring's = the log's)
  uint64_t pages_sum = 0;   // over the kept frames, read before Stop (the old fields)
  uint32_t pages_max = 0;
  uint64_t overflow_sum = 0;
  uint32_t overflow_max = 0;
  uint64_t not_loadable[kReasonCount] = {};
  uint64_t park_parked = 0, park_timeout = 0, park_unlisted = 0;
  uint64_t park_us_sum = 0, park_us_max = 0, park_waited = 0;  // park_waited: cuts that waited above 0 us
  uint64_t boundary_us_sum = 0, boundary_us_max = 0;
  uint64_t det_count = 0;
  uint64_t det_site[kDetectorSites] = {};
  uint64_t kind3_miss = 0;
  uint64_t sealed_pages_sum = 0;  // over every sealed frame of the fight (the "[rb] frame" lines)
  uint32_t sealed_pages_max = 0;
  uint64_t bytes_max = 0;
  uint64_t cuts_refused = 0, stop_deferred = 0;
  uint64_t loads[kRbLoadCount] = {};
  uint64_t gpu_none = 0;    // DrainGpu kNoGpu with Enabled() true: the load went on
  uint64_t records_skipped = 0;  // registry records not copied: a page not committed (R216)
  // T15g fix 1 F1: cuts whose take found the window changed with a sealed frame (whatever reason that frame ends with);
  // loads refused because the flag was set at LoadFrame's entry or at its safe point before Load.
  uint64_t list_changed = 0, load_refused_changed = 0;
  // T15f (plan R-22): the first kDetKeysKept DISTINCT detector page keys of the fight's sealed frames, in order of
  // arrival (the kept triples' keys, frame by frame); det_key_count of them (the "list stop" line's det_keys=).
  static constexpr uint32_t kDetKeysKept = 16;
  uint32_t det_keys[kDetKeysKept] = {};
  uint32_t det_key_count = 0;
};

// The run's totals: written by the cut's thread, read by Close on the UI thread (Q7: atomics, no lock).
struct RunTotals {
  std::atomic<uint64_t> cuts{0}, fights{0}, boundaries{0}, stops{0};
  std::atomic<uint64_t> cuts_refused{0}, stop_deferred{0}, cuts_after_close{0};
  std::atomic<uint64_t> not_loadable[kReasonCount] = {};
  std::atomic<uint64_t> park_us_max{0}, boundary_us_max{0}, bytes_max{0};
  std::atomic<uint64_t> nv_us_max{0};  // T15f fix 2 (Y5): FrameLine::nv_us's max over the run's cuts (Max: one writer)
  std::atomic<uint64_t> sealed_pages_sum{0}, sealed_pages_max{0}, overflow_sum{0};
  std::atomic<uint64_t> det_count{0}, kind3_miss{0};
  std::atomic<uint64_t> loads[kRbLoadCount] = {};
  std::atomic<uint64_t> gpu_none{0};
  std::atomic<uint64_t> records_skipped{0};
  // T15 fix 1 (ledger R220): non-fight cuts that skipped a deferred Stop's retry (F1 (a)); rounds crossed with the Stop
  // deferred and the new round's first cut not parked (F1 (b)); loads refused for a fiber record's page not committed
  // at the load (F4).
  std::atomic<uint64_t> stop_retry_skipped{0}, round_crossed{0}, records_uncommitted{0};
  // T15g fix 1: F1's list_changed and load_refused_changed (as FightTotals'); F3's csr_changed = cuts whose
  // fpscr.csr differs from the previous cut's (DriverCut in the glue counts it through NoteCsrChanged). A kOk load
  // can add one count: the next cut compares the loaded frame F's csr with the value from before the load.
  std::atomic<uint64_t> list_changed{0}, load_refused_changed{0}, csr_changed{0};
  // T15f (plan R-21; G3-I takes nv_restored, copy_nv_failed is the T15f brief's; fix 2, plan R-34): sets written back
  // by kOk loads (kind 1 and host kind 2 rows); rows of those kinds whose copy at a parked save returned false (the
  // row kept the hash compare).
  std::atomic<uint64_t> nv_restored{0}, copy_nv_failed{0};
  // T16c (rulings Z3, ledger R288): the ring frames RetireForTest dropped, summed over the run (the totals line's last
  // field, after copy_nv_failed=).
  std::atomic<uint64_t> retired_by_test{0};
};

// Every outside call of the pure driver (P1). The glue binds the real ones; the host test binds fakes.
struct DriverOps {
  // rex::savestate: the switch, the log, the cut gate, the drain.
  bool (*enabled)();
  void (*start)(uint32_t window);
  void (*stop)();
  void (*boundary)(uint32_t frame);
  bool (*can_load)(uint32_t frame);
  rex::savestate::LoadResult (*load)(uint32_t frame);
  void (*mark_not_loadable)(uint32_t frame, uint32_t reason);
  bool (*cut_begin)();
  void (*cut_end)();
  rex::savestate::GpuDrain (*drain_gpu)(uint32_t timeout_ms);
  void (*frame_log)(uint32_t frame, FrameLog* out);  // a frame's counts (stats calls: inside the cut only)
  // The park (K9): ParkOthersNow, and the calling thread's id it skips (the caller's row).
  Park (*park_others)(rex::savestate::ThreadRow* rows, size_t* n, ParkStats* stats);
  uint32_t (*caller_id)();
  // The flows (rb_fiber.h).
  bool (*save_fibers)(FiberSnapshot* out);
  bool (*can_load_fibers)(const FiberSnapshot& snapshot, FiberRefusal* why);
  bool (*load_fibers)(const FiberSnapshot& snapshot, FiberRefusal* why);
  // The game's fiber registry: writes at most cap addresses, returns how many records exist.
  size_t (*fiber_records)(uint32_t* out, size_t cap);
  // Whether every page of [address, address + n) is committed (R216: a record whose page was decommitted after its
  // DeleteFiber is skipped and counted, never read: a read of an uncommitted save-view page faults).
  bool (*guest_committed)(uint32_t address, uint32_t n);
  // Guest bytes through the save view (SavePtr, page by page): false = not readable (before Enable).
  bool (*read_guest)(uint32_t address, uint8_t* out, uint32_t n);
  void (*write_guest)(uint32_t address, const uint8_t* in, uint32_t n);
  // The caller's context written back (host memory).
  void (*write_ctx)(void* ctx, const uint8_t* bytes, size_t n);
  // T15f (plan R-21, G3-I; fix 2, R-34): a kind 1 or 2 thread's set (rex::savestate::kNvSetBytes bytes): copied at a
  // parked save (CopyThreadNv) and written back inside LoadFrame (WriteThreadNv, which also requires the caller's
  // held cut).
  // false: no such thread, kind not 1 or 2, (write) the cut not held.
  bool (*copy_nv)(uint32_t thread_id, uint8_t* out);
  bool (*write_nv)(uint32_t thread_id, const uint8_t* in);
  // A seam between the cut's publish of "in the cut" and its read of the closing flag (T15 fix 1 F2, ledger R220): a
  // no-op in the glue; the host test calls Close from it to pin the publish-then-check order.
  void (*cut_published)();
  // T15g fix 1 F1 (rb_changed.h): the window-changed flag, taken (cleared) and peeked. The glue binds
  // TakeWindowChanged / PeekWindowChanged; the host test binds the same with a log, and sets the flag at chosen moments.
  bool (*take_changed)();
  bool (*peek_changed)();
  // The clock (steady, microseconds) and a 1 ms sleep (Close's wait).
  uint64_t (*now_us)();
  void (*sleep_1ms)();
  // The glue's own lines and counters (Q4): the "[rb] list pages" line and the fiber counts' reset at Start; the
  // fiber counts' take after each Boundary; the "list stop" and "[rb] fibers" lines after Stop (inside the cut).
  void (*fight_start)();
  void (*frame_sealed)();
  void (*fight_stop)(const FightTotals& totals);
  void (*frame_line)(const FrameLine& line);
  // A text line: level 0 info, 1 warning, 2 error.
  void (*log)(int level, const char* text);
  // Close's last two steps (K3): the game heap's routing off (rb_heap.h), then rex::savestate::Disable().
  void (*heap_routing_off)();
  void (*disable)();
  // The fatal exit (M2, M10): TerminateProcess(GetCurrentProcess(), code). The test's fake returns; the driver then
  // makes no further call.
  void (*terminate)(uint32_t code);
  // Optional batched NV register copy (acquires ThreadRegistry lock once for all parked rows).
  void (*copy_nv_batch)(const uint32_t* ids, uint8_t* const* outs, bool* oks, size_t count) = nullptr;
  // Optional Mode 2 guest stack collector: enumerates live [addr, size) stack slices to snapshot into HostBlock
  // and restore directly in LoadFrame (allowing REX_STACK_STORE_* to skip the store-map test).
  bool (*collect_guest_stacks)(const void* ctx, size_t ctx_bytes, const rex::savestate::ThreadRow* rows,
                               size_t row_count, const uint32_t* records, const uint8_t* record_bytes,
                               size_t record_count, std::vector<GuestStackRange>* out) = nullptr;
};

struct DriverConfig {
  bool on = true;          // DOA4_RB_DRIVER != "0"
  bool load_smoke = false; // DOA4_RB_LOAD_SMOKE == "1"
  uint32_t window = kDriverWindow;
};

class Driver;

// T16c (rulings Z1, Z2; ledger R288): the judge's hook. Driver::Cut calls AtCut(n, Fight().boundaries, driver) at
// every fight cut that reaches its "[rb] frame" line (after Boundary(n), the marks and frame_line; before the load
// smoke), filled or not: deciding by BlockOf(n)->filled is the judge's. fight_boundary is 1 at a fight's first cut and
// restarts at every StartFight (the F1 (b) Stop + Start path included); a RetireForTest leaves it counting. The cut's
// thread; LoadFrame, RetireForTest, WindowReasons, CutCtx and PutBackCtx are valid inside it. The driver does not own
// the hook (SetJudge).
struct JudgeHook {
  virtual void AtCut(uint32_t n, uint64_t fight_boundary, Driver& d) = 0;

 protected:
  ~JudgeHook() = default;
};

class Driver {
 public:
  Driver(const DriverOps& ops, const DriverConfig& config);

  // T16c (rulings Z1, Z3, Z7, Z8, Z14, Z16 (f), RZ-3, RZ-5; ledger R288, R289): the judge's reach.
  // SetJudge: null = off; called before the first Cut or on the cut's thread (judge_ is a plain pointer).
  void SetJudge(JudgeHook* j) { judge_ = j; }
  // Inside a filled fight cut only (at the cut, on its thread, started, not dead, not closing, this cut's block
  // filled: cut_filled_, never BlockOf(open_), which a kOk load inside the hook has moved to F): ops stop() then
  // start(window), open 0, the ring moved to spare (RunTotals::retired_by_test += the ring frames dropped), started
  // kept. Never StopFight / StartFight: fight_, not_loadable[], stops, fights, the smoke counters, stop_skip_ and
  // stop_pending_ stay; no fight_stop, fight_start or take_changed. False, nothing done, otherwise.
  bool RetireForTest();
  // Z7: for f = from .. to inclusive (ops frame_log): bit r for not_loadable == r (r 1..6), bit 0 for overflow != 0;
  // bit 7 when peek_changed() (read once). 0, nothing called: from > to, or outside the cut (frame_log is inside the
  // cut only), or dead.
  uint32_t WindowReasons(uint32_t from, uint32_t to) const;
  // This cut's context (the frame hook's PPCContext) and its size; null and 0 outside the cut.
  const uint8_t* CutCtx() const;
  size_t CutCtxBytes() const;
  // Inside the cut only (on its thread), not dead, n == CutCtxBytes(): ops write_ctx(ctx, bytes, n) (the glue sets the
  // host MXCSR from fpscr.csr there) and true; else false, nothing written. Closing does not refuse (T18-0, R397 J-F1):
  // the judge's step 13 must finish once begun.
  bool PutBackCtx(const uint8_t* bytes, size_t n);
  bool PeekChanged() const;  // ops peek_changed()
  // Z16 (f), RZ-3: while on, LoadFrame's nv write-back loop writes nothing (no write_nv, no nv_restored count, no
  // "[rb] nv restored" line); every other step of LoadFrame unchanged. Off by default.
  void SetSkipNvForTest(bool on) { skip_nv_ = on; }

  // The cut (main guest thread). ctx: the frame hook's PPCContext, ctx_bytes its size; fight: the fight byte == 2;
  // np_frame: np::CurrentFrame() when np is active, else -1.
  void Cut(void* ctx, size_t ctx_bytes, bool fight, int64_t np_frame);

  // Only inside the cut, on its thread, after Boundary and the marks (else kNotAtCut). The order on kOk: DrainGpu,
  // Load(F), LoadFibers, the fiber records written back, the nv sets written back (T15f: write_nv per row; a refusal
  // is fatal, "write_nv refused", terminate(71)), the caller's context written back; Enabled() is tested between each
  // (false after Load wrote: "[rb] disabled during a load", terminate(71)); LoadFibers false after Load: the same exit
  // (M10). The frame number and staged input are NOT rewound (see the file's head).
  RbLoad LoadFrame(uint32_t frame);

  // Enters a parked cut outside Driver::Cut specifically to load `frame` (online rollback).
  // Acquires in_cut_ / checks closing_ / calls cut_begin / parks others (with 1 retry on kTimeout).
  // Refuses with kNotLoadable if park != kParked (never loads over unparked threads). On kOk from
  // LoadFrame(frame), invokes after_load(after_user) while still parked inside the cut before EndCut.
  // If after_load returns false, calls Fatal("post-load restore").
  RbLoad LoadCut(void* ctx, size_t ctx_bytes, uint32_t frame, bool (*after_load)(void* user) = nullptr,
                 void* after_user = nullptr);

  // UI thread; idempotent (an atomic exchange). (1) the closing flag; (2) wait up to kCloseWaitUs by the clock for the
  // driver to be outside its cut (else "[rb] close: driver still in its cut"); (3) the totals line from RunTotals only;
  // (4) heap_routing_off; (5) disable. After it the cut does nothing (counted cuts_after_close).
  void Close();

  // Read-only views (tests, the glue's lines).
  bool Started() const { return started_; }
  uint32_t Open() const { return open_; }
  size_t RingSize() const { return ring_.size(); }
  const HostBlock* BlockOf(uint32_t frame) const;
  std::vector<uint32_t> RingFrames() const;
  uint32_t SaveOfNpFrame(int64_t np_frame) const;  // the savestate number np frame `np_frame` was saved as; 0 = none
  bool InCut() const { return in_cut_.load(std::memory_order_seq_cst); }
  bool Closing() const { return closing_.load(std::memory_order_seq_cst); }
  bool Dead() const { return dead_; }
  bool StopPending() const { return stop_pending_; }
  uint64_t SmokeBoundaries() const { return run_boundaries_; }
  const RunTotals& Totals() const { return totals_; }
  const FightTotals& Fight() const { return fight_; }
  // F3 (T15g fix 1): one cut whose fpscr.csr differs from the previous cut's (the glue's DriverCut compares).
  void NoteCsrChanged() { totals_.csr_changed.fetch_add(1, std::memory_order_relaxed); }

 private:
  void Log(int level, const char* fmt, ...);
  void EndCut();  // CutEnd (the cut was begun) and out of the cut
  void LeaveCut();  // out of the cut without CutEnd
  // T15f fix 2 (Y5): *nv_us = the copy loop's time (set to 0 at entry; a value handed out, never kept here).
  uint32_t BuildBlock(HostBlock* b, void* ctx, size_t ctx_bytes, Park park, int64_t np_frame, uint64_t* nv_us);
  // This cut's ParkOthers row with this id (rows_), or null.
  const rex::savestate::ThreadRow* RowNow(uint32_t id) const;
  void StopFight();
  void StartFight();
  void Fatal(const char* what);
  bool SitesDiffer(const HostBlock& b);
  void CountLoad(RbLoad r);
  RbLoad RefuseChanged(uint32_t frame, const char* where);
  void Max(std::atomic<uint64_t>& a, uint64_t v);

  DriverOps ops_;
  DriverConfig config_;
  // The cut's thread's state.
  bool started_ = false;
  uint32_t open_ = 0;                // the open frame (0 = none since Start)
  std::vector<HostBlock> ring_;      // ascending frames; at most window blocks
  std::vector<HostBlock> spare_;     // dropped blocks kept for their buffers
  rex::savestate::ThreadRow rows_[kDriverRows] = {};
  size_t row_count_ = 0;             // this cut's ParkOthers rows (the "now" of the site compare, Q3)
  std::vector<uint32_t> record_room_;
  bool at_cut_ = false;              // inside a fight cut after Boundary and the marks: LoadFrame allowed
  bool cut_filled_ = false;          // T16c (R289 BLK-1): this cut's own block was filled (BuildBlock returned 0)
  JudgeHook* judge_ = nullptr;       // T16c: not owned; null = no hook
  bool skip_nv_ = false;             // T16c: SetSkipNvForTest
  uint32_t cut_thread_ = 0;
  void* cut_ctx_ = nullptr;
  size_t cut_ctx_bytes_ = 0;
  bool dead_ = false;                // terminate called: no further call
  uint64_t run_boundaries_ = 0;      // Boundary calls of the run (the smoke's counter, Q5)
  uint32_t smoke_due_ = 0;           // smoke loads due, not yet made
  uint32_t smoke_made_ = 0;
  bool stop_pending_ = false;        // a Stop deferred (not parked on the stop path) and not yet made (F1)
  uint32_t stop_skip_ = 0;           // non-fight cuts since the last try while stop_pending_ (F1 (a))
  uint32_t open_reason_ = 0;         // the reason marked on the open frame at its own cut (T15g fix 1: 6= counts a
                                     // kListChanged mark only on a sealed frame with no earlier reason)
  FightTotals fight_;
  RunTotals totals_;
  // Shared with Close (UI thread).
  std::atomic<bool> in_cut_{false};
  std::atomic<bool> closing_{false};
  std::atomic<bool> close_once_{false};
};

// ---- the glue (rb_driver_glue.cpp, rollback target only) --------------------------------------------------------------
// The cut: rb::ListFrame's last step (main guest thread, after the drain). Reads the fight byte base[0x830ACF85] == 2.
void DriverCut(::PPCContext& ctx, uint8_t* base);
// The driver's LoadFrame from inside its cut (part 3's judge; the smoke calls the pure one). kNotAtCut elsewhere.
RbLoad LoadFrame(uint32_t frame);
// Online rollback helpers (M1/M2): checks whether target_np is saved and loadable with a valid HostSnap,
// and performs a parked LoadCut + full host-state restore (clocks, counters, seeds, pause_reset, D3D,
// RewindOnlineForLoad, RerunHold, and optional BeginGpuDiscard). Main guest thread only.
bool CanRollbackToNpFrame(int64_t target_np, std::string* why = nullptr);
RbLoad LoadNpFrame(::PPCContext& ctx, uint8_t* base, uint32_t target_np, uint32_t current_np,
                   const doa4::np::FrameInput& target_input, bool discard_gpu, std::string* why = nullptr);
// DOA ONLINE lobby rollback helpers: same savestate/host checks & restores as LoadNpFrame, without requiring
// np::Active() or rex_audio_lockstep (audio check runs only when lockstep audio is active). Main guest thread only.
bool CanRollbackToRpoCut(int64_t target_cut_key, std::string* why = nullptr);
// After LoadRpoCut refused target_cut_key: can the same load work later if no cut is taken until then? False once the
// driver is off or the cut is lost (out of the ring, marked not loadable, or the window changed since the last cut).
bool RpoLoadCanRetry(int64_t target_cut_key, RbLoad refused);
// refuse_for_test: the driver is asked for a frame it never has, so its own refusal path runs (a test switch's).
RbLoad LoadRpoCut(::PPCContext& ctx, uint8_t* base, int64_t target_cut_key, int64_t current_cut_key, bool discard_gpu,
                  std::string* why = nullptr, bool refuse_for_test = false);
// The close sequence (K3, P6): the rollback exe's window listener (dead_or_alive_4_app.h RbCloseListener, put ahead of
// rex::ReXApp's OnClosing and its TerminateTitle; R216) and OnShutdown's first rollback step. UI thread only; idempotent.
void Close();

// rb_list_glue.cpp (Q4): the list's own lines and counters, called by the driver inside its cut. ListFightStart: the
// "[rb] list pages" line (once a fight), the miss count and the fiber counts' reset at Start. ListFrameSealed: the
// fiber counts' take after each Boundary. ListFightStop: the "[rb] list stop" line (its old fields and the driver's)
// and the "[rb] fibers" line, after Stop.
void ListFightStart();
void ListFrameSealed();
void ListFightStop(const FightTotals& totals);

// doa4_app_hooks.cpp (#if defined(DOA4_ROLLBACK) only, under g_fiber_mu, K4): the game's fiber registry's records
// (its keys, the guest record addresses; never erased, so no liveness rule): writes at most cap of them to out and
// returns how many there are.
size_t FiberRecordsForRollback(uint32_t* out, size_t cap);
// T16c (rulings Z5, RZ-6; ledger R288): the game's host fiber table (g_fibers), under g_fiber_mu, sorted ascending by
// buf (the guest save-buffer address, the map's key): host_fiber is the flow (a doa4::rb::FlowStack*), is_initial the
// thread's own stack. out == nullptr: returns the count only; else fills min(max, count) entries and returns the
// count. Same #if as FiberRecordsForRollback.
struct HostFiberEntry {
  uint32_t buf;
  const void* host_fiber;
  bool is_initial;
};
size_t HostFiberTable(HostFiberEntry* out, size_t max);

}  // namespace doa4::rb
