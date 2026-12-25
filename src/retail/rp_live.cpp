// The retail online proof's stand-in for Xbox Live and its diagnostics (rp_live.h). The game build only.
//
// Hooks run on whichever guest thread made the call. One mutex (State::mu) guards the stand-in's shared state; it is
// never held across BroadcastNotification or across a log write: lines and notifications are collected under it and
// sent after it is released. The diagnostics' memory checks (Mapped: Memory::LookupHeap and
// BaseHeap::QueryRangeAccess, which take the memory's own lock) do run under it, so the lock order is State::mu, then
// the memory's lock; nothing here takes them the other way round.
//
// Round 4 (rp_async.h): an answered asynchronous message is taken at the call (LaterHook, on the calling guest thread:
// the message buffer copied into the system heap, the request queued under State::mu) and completed by the frame step
// (OnFrame, the main thread, before the game's frame function): the queue is read under State::mu, then, with the
// mutex released, the answer runs (XmsgHook on the copy: the checked reads and writes of rounds 3 and 4) and
// KernelState::CompleteOverlappedEx writes the overlapped's result, extended error and length and sets its event (it
// takes the object table's lock and the event's own; neither is held by the stand-in, and State::mu is not held
// across it). A cancel (CancelHook) completes a pending request on the cancelling thread, the same way.
// Round 3a (reviews F2, F3, F4 of round 4): the SDK marks the overlapped pending before it asks LaterHook, so a request
// is never completed before its pending mark; a taken request stays in the queue as running until the frame step has
// finished it, and the take, the finish and a cancel each decide and write the overlapped under State::overlapped_mu,
// so a restart or a cancel from another thread during the completion completes nothing twice; a request shorter than
// the structure its answer reads is not copied, and the answer refuses it.
#include "rp_live.h"
#include "rollback/rb_announce.h"

#include <algorithm>  // M1 B3: std::find over the board holds' lists
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <optional>
#include <random>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <rex/kernel/guest_allocator.h>
#include <rex/kernel/heap.h>
#include <rex/kernel/object/event_object.h>
#include <rex/kernel/object/notification_broadcaster.h>
#include <rex/kernel/object/object_table.h>
#include <rex/kernel/object/xam_object.h>
#include <rex/kernel/thread_registry.h>
#include <rex/kernel/title_runtime.h>
#include <rex/kernel/types/io.h>
#include <rex/kernel/types/status.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>
#include <rex/utility.h>
#include <rex/xam/live_hooks.h>

#include "generated/default/dead_or_alive_4_funcs.h"

#include "../doa4_intro_skip.h"
#include "../doa4_sdk.h"
#include "../doa4_ta_tag_all.h"

// Mirrors sdk/src/xam/enumerator_object.h (not yet installed in include/rex/xam/; all symbols are
// REX_XAM_API exported by rexxam).
namespace rex::xam {
using EnumeratorWriter =
    rex::MoveOnlyFunction<u32(u32 buffer_ptr, u8* buffer_data, u32* written_count)>;

struct EnumeratorObject final : kernel::IXAMObject {
  static constexpr u32 kTag = 0x454E554D;
  REX_XAM_API EnumeratorObject(size_t items_per_enumerate_in, size_t item_size_in,
                               EnumeratorWriter write_items_in);
  [[nodiscard]] u32 GetTag() const override { return kTag; }

  size_t items_per_enumerate;
  size_t item_size;
  EnumeratorWriter write_items;
  bool results_in_buffer = false;
};

struct EnumeratorInit {
  u32 user_index;
  u32 app_id;
  u32 open_message;
  u32 close_message;
  u32 flags;
};

REX_XAM_API kernel::X_STATUS CreateEnumerator(kernel::X_HANDLE* out_handle,
                                              const EnumeratorInit& init,
                                              EnumeratorObject&& enumerator, u32 extra_size = 0,
                                              void** extra_buffer = nullptr);
}  // namespace rex::xam

// M1 B3 (R328): np_session.h:115's declaration alone (that header pulls in the netplay session's headers, which this
// file needs nothing else of); the definition is np_session.cpp's, in the same game build.
namespace doa4::np {
const char* TestSwitch(const char* name);
}
#include "rp_answers.h"
#include "rp_async.h"
#include "rp_enum.h"
#include "rp_meet.h"
#include "rp_net.h"
#include "rp_rules.h"
#include "rp_session.h"
#include "rp_stats.h"
#include "rp_storage.h"
#include "rp_verify.h"
#include "rpo_addr.h"
#include "rpo_live.h"
#include "rpo_match_hooks.h"  // match-wait Task 5: OnFrameTop
#include "rpo_sessions.h"

namespace doa4::rp::live {
namespace {

namespace xam = rex::xam;

// M1 B3 fix 1 (R332), Task 3b (R335/R336): an entry's enumerator reference (State::board_refs) and the fixed holder
// (kMaxHolds, no allocation) of the references one lock section takes out of State.
using EnumeratorRef = rex::kernel::Pinned<rex::xam::EnumeratorObject>;
using BoardOutRefs = rpo::board_hold::OutRefs<EnumeratorRef>;

constexpr uint32_t kUiWord = 0x830C1CAC;
constexpr uint32_t kBusyWord = 0x830CA810;
// sub_824A6218 stores here the word at its r3+20: a pointer to the screen object it switches to (measured values
// 0x82E751F4 and 0x82E6FB54 are screen-object pointers, not ids)
constexpr uint32_t kScreenNext = 0x830CA80C;
constexpr uint32_t kManagerPtr = 0x82E6EC10;
constexpr uint32_t kErrorAccessDenied = 0x5;
// The stats reader's state machine (sub_8243FBD0's r30, generated/default/dead_or_alive_4_recomp.11.cpp:56035): its
// state word at +0, and the eleven "view taken in" words that sub_8243F738 (recomp.11.cpp:55382) checks, in its order,
// to decide whether another stats read is needed. Round 3 diagnostics.
constexpr uint32_t kStatsBlock = 0x833FDB40;
constexpr std::array<uint32_t, 11> kStatsViewFlags = {8, 56, 72, 96, 88, 92, 240, 276, 312, 348, 384};
// Round 4 diagnostics. The storage step's object: the pointer at kStatsBlock + 1860 (sub_8243F070's r3), whose word at +0
// sub_8243F588 polls (recomp.11.cpp:58133-58140 reads it for 7). The flush flag kStatsBlock + 3948 and the manager's
// words +100 and +92: loc_8244099C's second route to state 7 (recomp.11.cpp:57998-58034, ruling R54 d).
constexpr uint32_t kStorageObjSlot = kStatsBlock + 1860;
constexpr uint32_t kFlushFlag = kStatsBlock + 3948;
constexpr uint32_t kOverlappedSize = 0x1C;  // XAM_OVERLAPPED
constexpr uint32_t kNotEnoughMemory = 0x8;  // X_ERROR_NOT_ENOUGH_MEMORY (Task 13: no system heap block)

static_assert(int(xam::LiveRoute::kBind) == kRouteBind && int(xam::LiveRoute::kSendTo) == kRouteSendTo &&
                  int(xam::LiveRoute::kRecvFrom) == kRouteRecvFrom,
              "rp_rules.h route values are the SDK's LiveRoute");
static_assert(int(xam::LiveAddressKind::kNoAnswer) == int(AddressKind::kNoAnswer) &&
                  int(xam::LiveAddressKind::kUse) == int(AddressKind::kUse) &&
                  int(xam::LiveAddressKind::kDrop) == int(AddressKind::kDrop),
              "rp_rules.h answer kinds are the SDK's LiveAddressKind");
// Task 14: rpo_net.h mirrors the same two enums (a pure host runner cannot include live_hooks.h)
static_assert(int(xam::LiveRoute::kBind) == int(rpo::net::Route::kBind) &&
                  int(xam::LiveRoute::kSendTo) == int(rpo::net::Route::kSendTo) &&
                  int(xam::LiveRoute::kRecvFrom) == int(rpo::net::Route::kRecvFrom),
              "rpo_net.h Route is the SDK's LiveRoute");
static_assert(int(xam::LiveAddressKind::kNoAnswer) == int(rpo::net::Kind::kNoAnswer) &&
                  int(xam::LiveAddressKind::kUse) == int(rpo::net::Kind::kUse) &&
                  int(xam::LiveAddressKind::kDrop) == int(rpo::net::Kind::kDrop),
              "rpo_net.h Kind is the SDK's LiveAddressKind");
static_assert(rpo::live::kRefusedResult == async::kRefused, "a refused held request completes with X_E_FAIL");

// A watched value: logged at its first sample and on every change.
struct Watch {
  const char* name;
  bool off = false;   // a fixed address failed the check (logged once)
  bool seen = false;  // sampled at least once (value or unreadable)
  bool readable = false;
  uint32_t value = 0;
  uint32_t object = 0;  // 69A8.r3+40 only: the object whose byte was sampled
};

struct State {
  std::mutex mu;
  int index = 0;
  std::string name;
  Answers answers;
  SigninOrder order = SigninOrder::kNever;  // written once in Install, before guest code
  SigninSchedule schedule;
  LiveConnection live;
  // The late order's flag: set by the frame step right before it broadcasts the sign-in screen's 0xA/1 (OnFrame).
  std::atomic<bool> signin_delivered{false};
  // A listener with the Live bit in its mask exists (set by AfterHook on XamNotifyCreateListener's success).
  std::atomic<bool> live_listener{false};
  // diagnostics (under mu)
  Watch ui_word{"ui_word"}, busy_word{"busy_word"}, mgr{"mgr"}, mgr16{"mgr+16"}, mgr4380{"mgr+4380"};
  Watch screen_next{"screen_next"};
  Watch stats_state{"stats_state"}, stats_views{"stats_views"};
  Watch s_ui_word{"69A8.ui_word"}, s_mgr16{"69A8.mgr+16"}, s_obj40{"69A8.r3+40"};
  // round 4: the requests answered later (under mu), their timing (written once in Install), two watches
  async::Queue pending;
  async::Timing timing;
  Watch fbd0_thread{"FBD0.thread"}, route7{"route7"};
  // Round 3a (review F3): the overlapped lock. Held by LaterHook, Complete and CancelHook around the queue's decision
  // (taken, finished, cancelled; under mu, which is taken inside it) together with the stand-in's writes to that
  // overlapped (the pending mark at the take, a completion, a cancel's completion), so that a restart or a cancel from
  // another thread and the frame step's completion are each one step for the other. Lock order: overlapped_mu, then
  // mu, then the memory's lock and the kernel's object table and event locks (KernelState::CompleteOverlappedEx,
  // XEvent::Reset). Only those three hooks take it; none runs guest code while holding it. M1 B3 (R314): also the board
  // holds' places (StatsEnum's mark, after its State::mu scope; EnumerateLater; the frame step's BoardStep; CancelHook's
  // hold removal; BoardDropHold; BoardFailedTake), which call under it only the hold list, the Boards leaf mutex
  // (rpo::live::BoardWantFirst), the kernel's object table (LookupObject), the memory's lock (Mapped) and
  // CompleteOverlappedEx: never mu, never a store or rooms call, never a log write.
  std::mutex overlapped_mu;
  async::Delivered delivered;  // under overlapped_mu: the completions a rollback can undo (RollbackLoaded)
  // Live in-place XNQOS RTT refresh (never taken with mu or overlapped_mu held).
  std::mutex live_qos_mu;
  net::LiveQosTracker live_qos;
  // Task 7 round 3b. The meeting store (rp_meet.h): one per process, opened by Install under `on` only, before guest
  // code, on the switch's DOA4_RP_DIR; never destroyed, never replaced, so it is read without a lock. Its methods block
  // on file I/O under the store's own mutex (round 3a: about 20 ms per file another process holds, a put that reads
  // first up to about 42 ms), so it is called only with neither mu nor overlapped_mu held (ledger ruling R92): from the
  // frame step's completion of a deferred request (Complete) or from a synchronous call's hook. Its sink writes a
  // line to live_calls.log and never calls back into it.
  meet::Store* store = nullptr;
  // Task 11: DOA4_RP_STATS=empty (written once in Install, before guest code), for the stats read's line only: the
  // store itself reads every view as none then (rp_meet.h), and writes still go to it.
  bool stats_empty = false;
  // Ledger ruling R94: the hosted session's put, tried again by the frame step after a failure (rp_session.h Putter;
  // its put function calls store->PutSession). Made by Install under `on` with the store; never destroyed.
  session::Putter* putter = nullptr;
  // The contexts and properties this copy last set (session_context, session_property; under mu), copied out under
  // mu for a hosted create's record.
  session::Settings settings;
  // The id of the session this copy last hosted (session_create; under mu): the seam for round 3b's second half (the
  // QoS answers, which read and write that session's QoS data in the store). The look-around fix round (B1): the next
  // hosted create removes this session from the store (SessionCreate).
  std::optional<uint64_t> hosted;
  // Task 7 round 3b, second half (rp_net.h). The QoS data's put, tried again by the frame step after a failure (R94; a
  // second Putter, its put function store->PutQos of the record's bytes). Made by Install under `on`; never destroyed.
  session::Putter* qos_putter = nullptr;
  uint32_t ping = 10;  // DOA4_RP_PING, the qos_lookup's rtt values (written once in Install)
  // Part D (diagnostics, under mu): the member table's last text, the table switched off after its count's address
  // failed the check, and whether the last sample of mgr+16 was 10 (in a room; its change away is the session's end).
  std::string room_text;
  bool room_off = false;
  bool in_room = false;
  // The look-around fix round (R168, rp_enum.h BlockKeeper; under mu): the stats enumerator's results blocks kept per
  // handle pointer (the last two creates'), each freed by StatsEnum at that handle pointer's create after next (m4).
  stats_enum::BlockKeeper enum_blocks;
  // M1 session identity round (R298, rpo_sessions.h; DOA4_RP=online only): the game's sessions by their session object,
  // so each XSessionDelete / Leave / Start / End goes to its own session's sid (XmsgHook), a host create begun while a
  // joined room lives leaves that room first (OnlineBegin), and the stats-only create is LOCAL. Read and written by
  // LaterHook, XmsgHook and CancelHook on guest threads and by SessionCreateOnline and Complete on the frame step
  // (SessionCreateOnline also on a guest thread, the inline route). Its lock is taken alone: never while mu,
  // overlapped_mu or rpo_live's rooms mutex is held, and released before any rpo::live call (the Session* helpers).
  std::mutex sessions_mu;
  rpo::sessions::Table sessions;
  // M1 B3 (R314; rp_live.h "the ranking boards' holds"), all under overlapped_mu: the hold list (StatsEnum marks,
  // EnumerateLater claims, the frame step BoardStep completes, CancelHook and BoardDropHold remove); the overlapped
  // values the frame step completed as failed, each with its mark kind (BoardFailedTake; rp_board_fail.h FailMarks, a
  // fixed list of kMaxFailedMarks, the oldest forgotten, never allocates; M1 U16b-1, R358); and the
  // results blocks whose free BlockKeeper asked while a hold still pointed at them (freed by the frame step once no
  // hold does; a block whose hold was COMPLETED is kept for the process, as the reference never frees its blocks).
  rpo::board_hold::HoldList board_holds;
  board_fail::FailMarks board_failed;
  std::vector<uint32_t> board_kept;
  // M1 B3 Task 3b, R335/R336 (extends fix 1's R332): one reference per ENTRY of board_holds, mark or claim, to its
  // enumerator, keyed by the entry's (handle, enumerator) pair (rpo_board_hold.h KeptRef; never by handle alone, never
  // by overlapped: R336c), under overlapped_mu. Taken at the Mark (StatsEnum, from the enumerator it has just made); a
  // claim PROMOTES the mark's reference (EnumerateLater takes none). Every lock section that changes the list runs
  // rpo_board_hold.h ReleaseOrphans at its end (BoardRefsAtEnd, on every exit), which moves each reference whose entry
  // has left (a replace, an eviction, a claim's replaced hold, Remove, DropMark) into that section's BoardOutRefs,
  // released only after overlapped_mu is released (a last release runs ~XObject, which frees the object's guest
  // memory). While it lives the object's guest memory cannot be handed to another object, so HoldList::Claim's match
  // (handle and guest address) and the frame step's R327 check cannot be fooled by a closed handle's slot and memory
  // reused for a new enumerator (R335: an unclaimed mark of a closed create claimed by another request). No
  // handle-close hook drops a mark (R336f): an unclaimed mark of a closed create keeps its enumerator object (and its
  // one item) alive until it is replaced, evicted or claimed and completed; the cost, at most kMaxHolds small objects
  // for the process, is accepted. Reserved once to kMaxHolds + 1 (StatsEnum, before its first add); at every section end it holds at
  // most kMaxHolds (one per entry).
  std::vector<rpo::board_hold::KeptRef<EnumeratorRef>> board_refs;
};
constexpr size_t kMaxFailedMarks = 16;  // M1 B3: a few game objects' overlapped values
static_assert(kMaxFailedMarks == board_fail::FailMarks::kMax);  // M1 U16b-1 (R358): the list's own bound
State& St() {
  static State* s = new State;  // never destroyed: a guest thread may call a hook while the process exits
  return *s;
}

std::atomic<bool> g_diag{false};
std::atomic<bool> g_on{false};
// Real online Task 12: DOA4_RP=online (set by Install, before guest code, with g_on). The stand-in then runs as under
// `on` with these differences: the sign-in state, xuid and name come from the start (rpo_live.h), no meeting store is
// made (every store call site answers as with no store: a refusal or no row, PR-12c), the copy index is 1 (the proof's
// copy-1 identity for the answers Task 14 replaces), the Live connection order is chosen at the first frame step from
// the start (online: as `on`'s boot order; offline: never, as run rp5_skipsignin), and every hook answers as the base
// build unless the start answers (rpo_live.h Answers, PR-12e).
std::atomic<bool> g_online{false};
// M1 B3 (R314): the board holds' enumerate_later member is installed (Install: online and Members::later); one term of
// THE GATE (BoardHoldsOn).
std::atomic<bool> g_board_holds{false};
// The Live connection's order is still to be set from the start (g_online; the frame step, under State::mu).
bool g_online_order_pending = false;
// Task 14: no kOnline path reaches the meeting store (Install never makes one under online); a debug assert after each
// call site's null check (the 10 sites of GetQos, ReadStats x2, WriteStats, RemoveSessionsOfHost x2, RemoveSession,
// FindSessions, PutSession, PutQos).
inline void AssertNotOnline() { assert(!g_online.load(std::memory_order_relaxed)); }
// Real online Task 16a (item 10(b), R128): under kOnline the stats reads' records come from rpo::live StatsRead (the
// player's own rows; any other id "no row"), never from a store. Wiring, compiled by t16a, run first by Task 18.
// M1 session identity round (R298, design D6): `made_up_own` (the stats READ only, never the stats enumerator's own-row
// page): the player's own row of a view with no record is read from rp_stats.h MadeUpOwnRecord (today view 0x0D:
// {rank=1}, column 1 answered), so a new player's game holds the reset mark and the reset box comes for nobody. Also
// under an offline start of the online mode (no view ever seeded): intended.
stats::ReadRecord OnlineReadRecord(bool made_up_own = false) {
  return [made_up_own](uint64_t id, uint32_t view, meet::StatsMiss* miss) {
    std::optional<meet::Record> record = rpo::live::StatsRead(id, view);
    if (!record && made_up_own && id == rpo::live::Xuid()) record = stats::MadeUpOwnRecord(view);
    if (miss) *miss = record ? meet::StatsMiss::kNone : meet::StatsMiss::kNoFile;
    return record;
  };
}
// Task 14: the client ticket of the held request whose answer runs on this thread (Complete sets it around the answer;
// 0 on the inline route and for an unheld request).
thread_local uint32_t t_held = 0;
// Task 14: this guest thread's state for rpo_net.h Answer (WSAGetLastError after a sendto/recvfrom answered here).
thread_local rpo::net::ThreadState t_net;
thread_local int t_bound_port = -1;  // the host port this thread's last bind was mapped to (the socket line)
// Task 7 round 3b (review M-a): true on the frame step's thread while it completes the requests it took (OnFrame). A
// request is running only then, and that thread runs no guest code meanwhile (the answers and CompleteOverlappedEx run
// none: a completion routine is queued as an APC, sdk-rp kernel_state.cpp:1000-1007), so a cancel never comes from it
// while it holds a running request; CancelHook still settles such a cancel itself rather than let it wait on itself.
thread_local bool t_completing = false;
// Task 7 round 3b (review m4 of the first half, R96; R84's caller rule): the store's sink lines on this thread (each a
// file read that missed: held past the store's budget, or malformed), and the search's (and, from the look-around fix
// round's B4, the stats read's) ask-again state, set by Complete for a deferred request (rp_async.h Retry): may it ask
// again, which try this is, and did it ask.
thread_local uint32_t t_meet_misses = 0;
thread_local bool t_may_retry = false, t_retry = false;
thread_local uint32_t t_retries = 0;
// Task 11: the frame of the call of a deferred request whose answer runs on this thread (set by Complete around the
// answer); no value on the inline route, where the call's frame is the current one (StartedFrame).
thread_local std::optional<uint32_t> t_call_frame;
std::atomic<uint32_t> g_frame_thread{0};  // diagnostics: the frame step's thread number (OnFrame)
// Task 7 round 3b, diagnostics (ruling R66's trigger, R88 (1)): each thread line once per run.
std::atomic<bool> g_frame_thread_logged{false};
std::atomic<bool> g_create_started{false}, g_search_started{false};
std::atomic<bool> g_create_answered{false}, g_search_answered{false};

// This thread's number as the C++ runtime prints it (the OS thread id on Windows); diagnostics only.
uint32_t ThreadNumber() {
  thread_local const uint32_t n = [] {
    std::ostringstream text;
    text << std::this_thread::get_id();
    return uint32_t(std::strtoul(text.str().c_str(), nullptr, 10));
  }();
  return n;
}

// `size` bytes at `address` are guest memory with at least `access`.
bool Mapped(uint32_t address, uint32_t size, rex::memory::PageAccess access) {
  rex::kernel::GuestAddressSpace* memory = doa4::sdk::GuestSpace();
  if (!memory || size == 0 || uint64_t(address) + size - 1 > 0xFFFFFFFFull) return false;
  rex::kernel::BaseHeap* heap = memory->LookupHeap(address);
  if (!heap || heap != memory->LookupHeap(address + size - 1)) return false;
  const rex::memory::PageAccess got = heap->QueryRangeAccess(address, address + size - 1);
  if (access == rex::memory::PageAccess::kReadWrite) return got == rex::memory::PageAccess::kReadWrite;
  return got != rex::memory::PageAccess::kNoAccess;
}
bool Readable(uint32_t address, uint32_t size) { return Mapped(address, size, rex::memory::PageAccess::kReadOnly); }

uint8_t* Host(uint32_t address) {
  return doa4::sdk::GuestSpace()->TranslateVirtual<uint8_t*>(address);
}

bool CompleteOverlapped(uint32_t overlapped, uint32_t result, uint32_t extended, uint32_t length) {
  auto* disp = REX_INTERFACE(rex::kernel::IOverlappedDispatcher);
  if (!disp || !Mapped(overlapped, kOverlappedSize, rex::memory::PageAccess::kReadWrite)) {
    return false;
  }
  disp->Complete(overlapped, {.result = result, .extended_error = extended, .length = length});
  return true;
}
std::optional<uint32_t> Read32(uint32_t address) {
  if (!Readable(address, 4)) return std::nullopt;
  return rex::memory::load_and_swap<uint32_t>(Host(address));
}
std::optional<uint32_t> Read8(uint32_t address) {
  if (!Readable(address, 1)) return std::nullopt;
  return uint32_t(*Host(address));
}
std::optional<std::vector<uint64_t>> ReadLeaveXuids(uint32_t buffer) {
  return rpo::sessions::ReadLeaveXuids(buffer, Read32);
}

std::string Hex8(uint32_t v) { return fmt::format("{:08X}", v); }
std::string Hex16(uint64_t v) { return fmt::format("{:016X}", v); }

// One sample of `w`: `value` is the sample, or std::nullopt with `why` when it could not be read.
void Sample(Watch& w, std::optional<uint32_t> value, const std::string& why, std::vector<std::string>& out,
            const std::string& suffix = {}) {
  if (w.off) return;
  if (!value) {
    if (!w.seen || w.readable) out.push_back(fmt::format("diag watch {} = unreadable ({}){}", w.name, why, suffix));
    w.seen = true;
    w.readable = false;
    return;
  }
  if (!w.seen || !w.readable) {
    out.push_back(fmt::format("diag watch {} = {:#x} (first sample){}", w.name, *value, suffix));
  } else if (w.value != *value) {
    out.push_back(fmt::format("diag watch {} = {:#x} (was {:#x}){}", w.name, *value, w.value, suffix));
  }
  w.seen = true;
  w.readable = true;
  w.value = *value;
}

// A watch on a fixed address: when the address fails the check the watch logs it once and stops.
void SampleFixed(Watch& w, uint32_t address, std::vector<std::string>& out) {
  if (w.off) return;
  const std::optional<uint32_t> v = Read32(address);
  if (!v) {
    w.off = true;
    out.push_back(fmt::format("diag watch {} off: {} is not readable guest memory", w.name, Hex8(address)));
    return;
  }
  Sample(w, v, {}, out);
}

// The manager's word at +offset: the pointer at kManagerPtr is checked, then the word it points into.
std::optional<uint32_t> ManagerWord(uint32_t offset, std::string& why) {
  const std::optional<uint32_t> mgr = Read32(kManagerPtr);
  if (!mgr) {
    why = "manager pointer slot " + Hex8(kManagerPtr) + " not readable";
    return std::nullopt;
  }
  const std::optional<uint32_t> v = *mgr ? Read32(*mgr + offset) : std::nullopt;
  if (!v) why = "pointer @" + Hex8(*mgr);
  return v;
}

// stats_views: bit i is set when the i-th word of kStatsViewFlags (from kStatsBlock) is non-zero, i.e. the game has
// taken in that view's result. A word that fails the check turns the watch off, as SampleFixed does.
void SampleViews(Watch& w, std::vector<std::string>& out) {
  if (w.off) return;
  uint32_t mask = 0;
  for (size_t i = 0; i < kStatsViewFlags.size(); ++i) {
    const std::optional<uint32_t> v = Read32(kStatsBlock + kStatsViewFlags[i]);
    if (!v) {
      w.off = true;
      out.push_back(fmt::format("diag watch {} off: {} is not readable guest memory", w.name,
                                Hex8(kStatsBlock + kStatsViewFlags[i])));
      return;
    }
    if (*v != 0) mask |= 1u << i;
  }
  Sample(w, mask, {}, out);
}

void Emit(const std::vector<std::string>& lines) {
  for (const std::string& l : lines) rp::LogLine(l);
}

// The answer a notification belongs to, for its log line.
constexpr uint32_t kNotifyLiveInviteAccepted = 0x02000002u;
constexpr uint32_t kInviteAcceptedInfoMsg = 0x00058023u;
constexpr uint32_t kMarshalArgsSize = 516u;

const char* Source(const Notification& n) {
  if (n.id == kNotifyLiveConnection) return "live_connection";
  if (n.id == kNotifyLiveInviteAccepted) return "invite_accepted";
  return "XamShowSigninUI";
}

void Broadcast(const std::vector<Notification>& notes, const std::string& why) {
  auto* rt = doa4::sdk::Runtime();
  for (const Notification& n : notes) {
    if (rt && rt->IsLoaded()) rt->GetNotificationBroadcaster().BroadcastNotification(n.id, n.value);
    rp::LogLine(fmt::format("stand-in {}: notify {:#x} {:#x}{}", Source(n), n.id, n.value, why));
  }
}

// ---- the hooks ----

std::optional<uint32_t> SigninState(uint32_t user) {
  State& s = St();
  // Task 12: under `online`, user 0 is 2 in an online start and 1 in an offline one (rpo_live.h SigninStateFor)
  if (g_online.load(std::memory_order_relaxed)) return rpo::live::SigninStateFor(user, rpo::live::Started());
  // acquire: pairs with the frame step's release store, made before the 0xA/1 is queued (OnFrame)
  return SigninAnswer(user, s.order, s.signin_delivered.load(std::memory_order_acquire));
}

std::optional<uint64_t> XuidHook(uint32_t user) {
  State& s = St();
  // Task 12: under `online`, the start's xuid (rpo_live.h Xuid: the cached number's in an offline start)
  if (g_online.load(std::memory_order_relaxed)) return rpo::live::XuidFor(user, rpo::live::Started(), rpo::live::Xuid());
  if (user != 0 || s.answers.Skipped("xuid")) return std::nullopt;
  return Xuid(s.index);
}

std::optional<std::string> NameHook(uint32_t user) {
  State& s = St();
  // Task 12: under `online`, the identity's name
  if (g_online.load(std::memory_order_relaxed)) return rpo::live::NameFor(user, rpo::live::Started(), rpo::live::Name());
  if (user != 0 || s.answers.Skipped("name")) return std::nullopt;
  return s.name;
}

std::optional<uint32_t> PrivilegeHook(uint32_t user, uint32_t) {
  State& s = St();
  // user 0, or 0xFF ("any signed-in user", which the SDK answers like user 0)
  if ((user != 0 && user != 0xFF) || s.answers.Skipped("privilege")) return std::nullopt;
  return 1u;  // granted
}

// ---- Task 7 round 3b, second half, part C: three answers by reading (rp_net.h), not yet asked in any run ----
// Each is a synchronous call's hook (the net hook, on the calling guest thread: by reading, the frame step's), so it may
// call the store with neither State::mu nor State::overlapped_mu held (R92); none holds a stand-in lock across the store.

std::string IdOrUnknown(const std::optional<uint64_t>& id) { return id ? session::IdText(*id) : std::string("?"); }

// XNetQosListen (built-in answer qos_listen). (caller, XNKID* id, data, size, bits per second, flags) -> 0, always, as
// the reference (fork: src/xenia/kernel/xam/xam_net.cc:1157-1215). The id's 8 bytes are read through a check. With
// SET_DATA, data, at most meet::kMaxQosBytes bytes, and the id of the session this copy hosts (St().hosted; I2: a
// joiner's listen on the host's id keeps nothing), the data's bytes (read through a check) are put into the store as
// that session's QoS data through the QoS Putter: the answer never depends on the put, and a failed put is put again
// by a later frame step (R94). Every other case keeps nothing (rp_net.h says what each flag does). Under DOA4_RP=online
// (real online Task 15, R111) the hosted id is rpo::live::HostedSid() and the data goes to rpo::live::KeepHostedQos (the
// next heartbeat carries it to the server); no store, no Putter. One line:
//   stand-in qos_listen: flags=0x<f> (<names>) id=<16 hex|?> size=<n> bits=<n> -> 0x0 (<put: ok | put: failed:
//     <reason> (tried again later) | kept for the server | nothing to keep | not kept: <why>>)
//   (online: size=<n> hash=<8 hex FNV-1a of the data given | none>)
uint32_t QosListen(std::span<const uint32_t> args) {
  State& s = St();
  const uint32_t id_ptr = args[1], data = args[2], size = args[3], bits = args[4], flags = args[5];
  std::optional<uint64_t> id;
  if (id_ptr != 0 && Readable(id_ptr, 8)) id = rex::memory::load_and_swap<uint64_t>(Host(id_ptr));
  // Task 15, the kOnline branch (wiring, compiled by t15a, run first by Task 18): the hosted sid is rpo::live's (R111),
  // and the data is kept there for the server (the next heartbeat), never put into a store
  const bool online = g_online.load(std::memory_order_relaxed);
  std::optional<uint64_t> hosted;
  if (online) {
    hosted = rpo::live::HostedSid();
  } else {
    std::lock_guard<std::mutex> lock(s.mu);
    hosted = s.hosted;
  }
  const net::ListenAction action = net::ListenDecision(flags, data, size, id, hosted);
  std::string what(net::ActionText(action));
  if (action == net::ListenAction::kPut) {
    if (!Readable(data, size)) {
      what = "not kept: data @" + Hex8(data) + " not readable";
    } else {
      try {
        const std::vector<uint8_t> bytes(Host(data), Host(data) + size);
        if (online) {  // wiring (Task 15)
          what = rpo::live::KeepHostedQos(*id, bytes) ? "kept for the server" : "not kept: not hosted now";
        } else {
          const meet::Status put =
              s.qos_putter ? s.qos_putter->Put(*id, net::QosRecord(bytes)) : meet::Status{false, "no store"};
          what = put.ok ? std::string("put: ok") : "put: failed: " + put.reason + " (tried again later)";
        }
      } catch (...) {  // an allocation failure never leaves through the hook (R52 m2)
        what = "not kept: internal error";
      }
    }
  } else if (action != net::ListenAction::kNothing) {
    what = "not kept: " + what;
  }
  // fix round 1 (R118; wiring, compiled by t15b, run first by Task 18): under online the line names the data it was given,
  // kept or not, by its FNV-1a (rp_net.h DataHash), "none" when there is no readable data of at most kMaxQosBytes
  std::string size_text = std::to_string(size);
  if (online) {
    const bool hashable = data != 0 && size != 0 && size <= meet::kMaxQosBytes && Readable(data, size);
    size_text += " hash=" + (hashable ? fmt::format("{:08x}", net::DataHash(std::span<const uint8_t>(Host(data), size)))
                                      : std::string("none"));
  }
  rp::LogLine(fmt::format("stand-in qos_listen: flags={:#x} ({}) id={} size={} bits={} -> 0x0 ({})", flags,
                          net::ListenFlags(flags), IdOrUnknown(id), size_text, bits, what));
  return 0;
}

// XNetQosLookup (built-in answer qos_lookup). The 13 arguments as the SDK's export reads them. The XNQOS block (rp_net.h
// BuildQos: every console complete, nothing pending, both rtt values DOA4_RP_PING, each with the store's QoS data for
// its session id when there is any) is taken from the SDK's system heap (Memory::SystemHeapAlloc, which zeroes it: the
// heap LaterHook takes its copies from), because the game hands it to the SDK's XNetQosRelease, which frees it with
// SystemHeapFree (sdk-rp xam_net.cpp:552-558); its address is written to *ppxnqos, and an event given is set, as the
// reference sets it (xam_net.cc:1363-1366). The session ids are read through checks (an id that cannot be read gets no
// data). Not answered (the SDK's stub, r3 untouched): a gateway count other than 0 (the game asks none, reading B3), more
// than kMaxLookup consoles. A *ppxnqos that is not writable: X_WSAEACCES (the reference's answer to none,
// xam_net.cc:1226-1228). A store read that misses for a moment gives that console no data (no second try: the game
// reads the block when the call returns). Under DOA4_RP=online (real online Task 15, R110-R113; wiring, compiled by
// t15a, run first by Task 18) each console's XNADDR (36 bytes through the pointer array apxna, args[2], read as the ids
// are; an unreadable one is 36 zero bytes, which no player's is) gives its ping (rpo::live::PingFor: measured, the
// server sum or the fixed 150, each logged in rpo.log), its session id its data (rpo::live::QosDataFor, never the
// store), and the block is the per-entry BuildQos; a refused block (empty, R113) is the internal-error answer. One line:
//   stand-in qos_lookup: consoles=<n> ids=[<16 hex|?>,..] data=[<n|none>,..] probes=<n> ping=<ms> event=<none|set|
//     not found> block=@<8 hex> size=0x<n> -> 0x0
//   (online: data=[<n>/<8 hex FNV-1a>|none,..] ping=[<ms> <measured|sum|fixed>,..])
//   stand-in qos_lookup: consoles=<n> gateways=<n> -> not answered (<why>)
//   stand-in qos_lookup: consoles=<n> ... -> 0x<code> (<why>)
std::optional<uint32_t> QosLookup(std::span<const uint32_t> args) {
  State& s = St();
  const std::optional<net::LookupRequest> r = net::DecodeLookup(args);
  if (!r) return std::nullopt;
  if (r->gateways != 0 || r->consoles > net::kMaxLookup) {
    rp::LogLine(fmt::format("stand-in qos_lookup: consoles={} gateways={} -> not answered ({})", r->consoles,
                            r->gateways, r->gateways != 0 ? "gateways asked" : "more than 64 consoles"));
    return std::nullopt;
  }
  if (r->out == 0 || !Mapped(r->out, 4, rex::memory::PageAccess::kReadWrite)) {
    rp::LogLine(fmt::format("stand-in qos_lookup: consoles={} out=@{} -> {:#x} (no place for the block)", r->consoles,
                            Hex8(r->out), net::kWsaEaccess));
    return net::kWsaEaccess;
  }
  // The look-around fix round (B5): the system heap block not yet handed to the game is freed when anything throws (as
  // StatsEnum frees a block it did not keep). Once its address is written to *ppxnqos it is the game's (XNetQosRelease
  // frees it): a throw after that (the event or the line) does not free it, so *ppxnqos never points at a freed block.
  auto* rt = doa4::sdk::Runtime();
  auto* space = doa4::sdk::GuestSpace();
  uint32_t block = 0;
  try {
    std::vector<std::optional<std::vector<uint8_t>>> data(r->consoles);
    std::string ids, sizes;
    const bool array_ok = r->consoles == 0 || (r->ids != 0 && Readable(r->ids, 4 * r->consoles));
    // Task 15, the kOnline branch (wiring, compiled by t15a, run first by Task 18): one ping per console from its XNADDR
    const bool online = g_online.load(std::memory_order_relaxed);
    const bool xn_ok = r->consoles == 0 || (r->xnaddrs != 0 && Readable(r->xnaddrs, 4 * r->consoles));
    std::vector<uint32_t> pings;
    std::vector<net::LiveQosEntry> tracked_entries;
    std::string pinged;
    for (uint32_t i = 0; i < r->consoles; ++i) {
      std::optional<uint64_t> id;
      if (array_ok) {
        const uint32_t p = rex::memory::load_and_swap<uint32_t>(Host(r->ids + 4 * i));
        if (p != 0 && Readable(p, 8)) id = rex::memory::load_and_swap<uint64_t>(Host(p));
      }
      if (online) {  // wiring (Task 15)
        std::array<uint8_t, 36> xn{};  // unreadable: 36 zero bytes, no player's: (150, fixed)
        if (xn_ok) {
          const uint32_t p = rex::memory::load_and_swap<uint32_t>(Host(r->xnaddrs + 4 * i));
          if (p != 0 && Readable(p, 36)) std::memcpy(xn.data(), Host(p), xn.size());
        }
        const rpo::live::PingAnswer a = rpo::live::PingFor(xn);
        pings.push_back(a.ms);
        if (const std::optional<uint32_t> num = rpo::NumberOfXnAddr(xn); num && *num != rpo::live::Number()) {
          tracked_entries.push_back(net::LiveQosEntry{net::kQosHeaderSize + net::kQosInfoSize * i, *num,
                                                      uint16_t(std::min<uint32_t>(a.ms, 65535u))});
        }
        pinged += (i ? "," : "") + std::to_string(a.ms) + " " + rpo::live::SourceText(a.source);
        if (id) data[i] = rpo::live::QosDataFor(*id);
      } else if (id && s.store) {
        data[i] = (AssertNotOnline(), s.store->GetQos(*id));
      }
      ids += (i ? "," : "") + IdOrUnknown(id);
      // fix round 1 (R118; wiring, compiled by t15b): under online each data as <n>/<FNV-1a, 8 hex> (or none)
      std::string one = data[i] ? std::to_string(data[i]->size()) : std::string("none");
      if (online && data[i]) one += fmt::format("/{:08x}", net::DataHash(*data[i]));
      sizes += (i ? "," : "") + one;
    }
    const uint32_t size = net::QosBlockSize(data);
    block = space ? space->SystemHeapAlloc(size) : 0;
    if (block == 0) {
      rp::LogLine(fmt::format("stand-in qos_lookup: consoles={} ids=[{}] size={:#x} -> {:#x} (no system heap block)",
                              r->consoles, ids, size, session::kFail));
      return session::kFail;
    }
    const std::vector<uint8_t> bytes = online ? net::BuildQos(block, r->probes, std::span<const uint32_t>(pings), data)
                                              : net::BuildQos(block, r->probes, s.ping, data);
    if (bytes.size() != size) {  // R113 (wiring, Task 15): a refused block is the internal-error answer
      space->SystemHeapFree(block);  // B5: not handed to the game
      block = 0;
      rp::LogLine(fmt::format("stand-in qos_lookup: consoles={} -> {:#x} (internal error)", r->consoles, session::kFail));
      return session::kFail;
    }
    DOA4_RB_ANNOUNCE(Host(block), bytes.size());
    std::memcpy(Host(block), bytes.data(), bytes.size());  // == size bytes
    rex::memory::store_and_swap<uint32_t>(Host(r->out), block);
    const uint32_t handed = block;
    block = 0;  // B5: the game's from here (XNetQosRelease)
    if (online) {
      std::lock_guard<std::mutex> ql(s.live_qos_mu);
      s.live_qos.Track(handed, std::move(tracked_entries));
    }
    std::string event = "none";
    if (r->event != 0) {
      auto ev = (rt && rt->IsLoaded()) ? rt->GetObjectTable().Get<rex::kernel::IGuestEvent>(r->event)
                                       : rex::kernel::Pinned<rex::kernel::IGuestEvent>{};
      event = ev ? "set" : "not found";
      if (ev) ev->Set();
    }
    rp::LogLine(fmt::format("stand-in qos_lookup: consoles={} ids=[{}] data=[{}] probes={} ping={} event={} block=@{} "
                            "size={:#x} -> 0x0",
                            r->consoles, ids, sizes, r->probes,
                            online ? "[" + pinged + "]" : std::to_string(s.ping),  // wiring (Task 15)
                            event, Hex8(handed), size));
    return 0u;
  } catch (...) {  // an allocation failure never leaves through the hook (R52 m2)
    if (block != 0 && space) space->SystemHeapFree(block);  // B5: not handed to the game: nothing points into it
    rp::LogLine(fmt::format("stand-in qos_lookup: consoles={} -> {:#x} (internal error)", r->consoles, session::kFail));
    return session::kFail;
  }
}

// XNetXnAddrToInAddr (built-in answer xnaddr_inaddr). (caller, XNADDR*, XNKID*, in_addr*): for an XNADDR (36 bytes,
// read through a check) that is exactly copy 1's or copy 2's address record (rp_rules.h XnAddrBytes), its ina is
// written to the in_addr (checked writable) and the answer is 0 (fork: xam_net.cc:767-793 gives ina or inaOnline;
// both are 10.99.0.<k> here). Anything else is not answered (the SDK's 1, nothing written). One line:
//   stand-in xnaddr_inaddr: xnaddr=copy <k> -> in_addr 10.99.0.<k> -> 0x0
//   stand-in xnaddr_inaddr: xnaddr=@<8 hex> -> not answered (<why>)
std::optional<uint32_t> XnAddrToInAddr(std::span<const uint32_t> args) {
  if (args.size() < 4) return std::nullopt;
  const uint32_t xn = args[1], out = args[3];
  std::string why;
  std::array<uint8_t, 36> a{};
  std::optional<std::array<uint8_t, 4>> in;
  if (xn == 0 || !Readable(xn, 36)) {
    why = "XNADDR not readable";
  } else {
    std::memcpy(a.data(), Host(xn), a.size());
    in = net::InAddrFor(a);
    if (!in) {
      why = "not a copy's address record";
    } else if (out == 0 || !Mapped(out, 4, rex::memory::PageAccess::kReadWrite)) {
      why = "in_addr @" + Hex8(out) + " not writable";
    }
  }
  if (!why.empty()) {
    rp::LogLine(fmt::format("stand-in xnaddr_inaddr: xnaddr=@{} -> not answered ({})", Hex8(xn), why));
    return std::nullopt;
  }
  DOA4_RB_ANNOUNCE(Host(out), in->size());
  std::memcpy(Host(out), in->data(), in->size());
  rp::LogLine(fmt::format("stand-in xnaddr_inaddr: xnaddr=copy {} -> in_addr {}.{}.{}.{} -> 0x0", net::CopyOf(a),
                          (*in)[0], (*in)[1], (*in)[2], (*in)[3]));
  return 0u;
}

// XamUserCreateStatsEnumerator (built-in answer stats_enum; rp_enum.h, Task 13, R166). The net hook's nine values
// (sdk-rp live_hooks.h REX_LIVE_EXPORT_NET_STUB_ARGS, wide 0x4: r3 to r10, then r5's high half) are decoded; the
// reference's checks run with each of the two pointers checked writable (4 bytes). Then the specs are read through a
// check (refused, 0x57, when they cannot be read),
// the size computed, a block of that size taken from the SDK's system heap, the results built for it (rp_enum
// BuildResults: the rows the store gives as the stats read takes them, called with neither State lock held, R92; the id
// rp_enum RowId of the pivot and the copy's own id Xuid(index)), the block filled, an SDK enumerator of one item of that
// size made with the same bytes as its item (fork: XStaticUntypedEnumerator, xam_user.cc:1715-1768). Every guest write
// is made last, exactly those of rp_enum Writes: the zeros the reference writes before a later check, then, for a made
// enumerator, the size and the handle (the game waits in this synchronous call, so it never sees the writes' moment
// differ from the reference's). The block is not freed at the handle's close (the item's pointers point into it after the SDK's XamEnumerate copies
// the item into the game's buffer, which the game reads after its NtClose; the reference never frees its block). The
// look-around fix round (R168): it is kept per handle pointer (State::enum_blocks, rp_enum.h BlockKeeper) and freed at
// the create after next made on the same handle pointer (final review m4: the previous create's block stays allocated).
// The game's XamEnumerate, its overlapped
// and its NtClose of the handle are the SDK's own. One line, the same text for the same request and store:
//   <rp_enum Line>[<rp_stats DescribeStored> (when the results were made)][<rp_stats DescribeCut>]
//   stand-in stats_enum: values=<n> -> not answered (not 9 values)
// then, when a block was freed:
//   stand-in stats_enum: freed @<8 hex> of handle @<8 hex>
// M1 B3 (R314): some hold of the list points at `block` (its results). Under overlapped_mu.
bool HoldsBlock(const State& s, uint32_t block) {
  for (const rpo::board_hold::Hold& h : s.board_holds.All()) {
    if (h.results == block) return true;
  }
  return false;
}

// Task 3b (R336e): declared right AFTER a section's overlapped_mu lock_guard, its destructor runs ReleaseOrphans at the
// section's end on every exit (a return, the throw path) while the lock is still held, moving each reference whose
// entry left the list into `out`; `out` is declared BEFORE the lock_guard, so its releases (a last one runs ~XObject)
// come after overlapped_mu is released. ReleaseOrphans never allocates and never throws (noexcept moves of object_ref,
// sdk-ro xobject.h:277-286; an in-place erase), so the destructor cannot throw.
struct BoardRefsAtEnd {
  State& s;
  BoardOutRefs& out;
  ~BoardRefsAtEnd() { rpo::board_hold::ReleaseOrphans(s.board_holds, s.board_refs, out); }
};

std::optional<uint32_t> StatsEnum(std::span<const uint32_t> args) {
  State& s = St();
  const std::optional<stats_enum::Request> decoded = stats_enum::DecodeArgs(args);
  if (!decoded) {
    rp::LogLine(fmt::format("stand-in stats_enum: values={} -> not answered (not {} values)", args.size(),
                            stats_enum::kArgs));
    return std::nullopt;
  }
  stats_enum::Report rep;
  rep.request = *decoded;
  const stats_enum::Request& r = rep.request;
  std::vector<stats::StoredHit> hits;
  std::vector<stats::StoredMiss> misses;
  std::string stored, cut;
  meet::Store* store = s.store;
  // Task 16a: under online the rows are the player's own (rpo::live StatsRead); wiring, compiled by t16a (Task 18)
  const std::string none_why = g_online.load(std::memory_order_relaxed) ? "online: no own row"
                               : !store                                 ? "no store"
                               : s.stats_empty                          ? "DOA4_RP_STATS=empty"
                                                                        : "";
  const auto writable = [](uint32_t p) { return p != 0 && Mapped(p, 4, rex::memory::PageAccess::kReadWrite); };
  const stats_enum::Check check = stats_enum::CheckRequest(r, writable(r.handle_ptr), writable(r.size_ptr));
  rep.code = check.code;
  rep.why = check.why;
  std::optional<uint32_t> freed;  // R168, m4: the block of this handle pointer's create before last
  std::optional<rpo::board_hold::Hold> hold;  // M1 B3 (R314): this create's board hold, under BoardHoldsOn only
  bool freed_kept = false, mark_refused = false;  // M1 B3: for the lines after the locks
  uint32_t mark_handle = 0, mark_enumerator = 0;
  // M1 B3 Task 3b (R336b): the hold's enumerator reference, copied from the enumerator made below and carried out of
  // its block; declared before the overlapped_mu lock below, so a Mark that keeps nothing (refused, or not made) lets
  // it go after that lock
  EnumeratorRef hold_ref;
  if (check.code == stats_enum::kSuccess) {
    auto* rt = doa4::sdk::Runtime();
    auto* space = doa4::sdk::GuestSpace();
    uint32_t block = 0;
    try {
      if (!Readable(r.specs_ptr, r.specs_count * stats::kSpecSize)) {  // specs_count <= 64: no overflow
        rep.code = stats_enum::kInvalidParameter;
        rep.why = "specs not readable";
      } else {
        rep.views = stats::DecodeSpecs(
            std::span<const uint8_t>(Host(r.specs_ptr), r.specs_count * stats::kSpecSize), r.specs_count);
        std::vector<uint32_t> guest_view_ids;
        guest_view_ids.reserve(rep.views->size());
        const bool remap_ta_tag_all = doa4::ta_tag_all::ShouldRemapStatsEnum();
        for (stats::View& v : *rep.views) {
          guest_view_ids.push_back(v.id);
          v.id = doa4::ta_tag_all::MaybeRemapView(v.id, remap_ta_tag_all);
        }
        const uint32_t size = stats_enum::BufferSize(r.rows, *rep.views);
        rep.size = size;
        block = space ? space->SystemHeapAlloc(size) : 0;
        if (block == 0) {
          rep.code = kNotEnoughMemory;
          rep.why = "no system heap block";
        } else {
          stats::ReadRecord read;
          if (g_online.load(std::memory_order_relaxed)) {  // wiring, compiled by t16a, run first by Task 18
            read = OnlineReadRecord();                      // wiring, compiled by t16a, run first by Task 18 (R130)
          } else if (store) {
            read = [store](uint64_t id, uint32_t view, meet::StatsMiss* miss) {
              AssertNotOnline();  // Task 14 (Task 16 replaces the stats sites under online)
              return store->ReadStats(id, view, miss);
            };
          }
          // R130 (CARRY R84): the own row's id is the start's xuid under online, as OwnXuid at the storage path does
          const uint64_t row =
              stats_enum::RowId(r, rpo::live::OwnXuid(g_online.load(std::memory_order_relaxed), s.index));  // wiring
          const stats::Shape shape = stats_enum::ShapeFor(s.answers);
          // Task 16b (R151): under online, this create's board page from the cache (rpo_live.h BoardFor: memory only,
          // one rpo.log line); a page -> rp_enum BuildPageResults over rpo_stats GuestRows, none -> the own-row page
          // as before. Wiring, compiled by t16d, run first by Task 18.
          std::optional<rpo::wire::BoardPage> page;                                                 // wiring (t16d)
          if (g_online.load(std::memory_order_relaxed)) {                                           // wiring (t16d)
            page = rpo::live::BoardFor(r.type, r.pivot, r.rows, *rep.views);                       // wiring (t16d)
          }
          uint32_t skipped = 0;                                                                     // wiring (t16d)
          const rpo::stats::GuestPage guest = page ? rpo::stats::GuestRows(*page, &skipped)        // wiring (t16d)
                                                   : rpo::stats::GuestPage{};                       // wiring (t16d)
          const stats::Reply reply =
              page ? stats_enum::BuildPageResults(r, *rep.views, block, size, guest.ids, page->total,  // wiring (t16d)
                                                  guest.rows)                                            // wiring (t16d)
                   : stats_enum::BuildResults(r, row, *rep.views, block, size, shape,
                                              stats::StoreRows(read, &hits, &misses));
          if (reply.code != stats_enum::kSuccess) {
            rep.code = reply.code;
            rep.why = "the results do not fit";
          } else {
            // the line's texts first: nothing that can throw runs once the block is kept
            std::string stored_text =                                                          // wiring (t16d)
                page ? " from_board=" + std::to_string(page->rows.size()) + " rows, " +           // wiring (t16d)
                           std::to_string(skipped) + " props skipped"                             // wiring (t16d)
                     : stats::DescribeStored(hits, none_why, misses);
            std::string cut_text = stats::DescribeCut(reply);
            std::vector<uint8_t> item_bytes = reply.bytes;
            if (remap_ta_tag_all) {
              doa4::ta_tag_all::RestoreGuestViewIds(item_bytes, guest_view_ids);
            }
            const std::vector<uint8_t> block_bytes = item_bytes;
            rex::kernel::X_HANDLE enum_handle = rex::kernel::kXInvalidHandleValue;
            const rex::kernel::X_STATUS init = rex::xam::CreateEnumerator(
                &enum_handle,
                rex::xam::EnumeratorInit{stats_enum::kUserNone, stats_enum::kApp,
                                         stats_enum::kOpenMessage, stats_enum::kCloseMessage, 0},
                rex::xam::EnumeratorObject(
                    1, size,
                    [item = std::move(item_bytes), delivered = false](
                        uint32_t /*buffer_ptr*/, uint8_t* buffer_data,
                        uint32_t* written_count) mutable -> uint32_t {
                      if (delivered) return rex::kernel::X_ERROR_NO_MORE_FILES;
                      delivered = true;
                      DOA4_RB_ANNOUNCE(buffer_data, item.size());
                      std::memcpy(buffer_data, item.data(), item.size());
                      if (written_count) *written_count = 1;
                      return rex::kernel::X_ERROR_SUCCESS;
                    }));
            if (rex::kernel::XFAILED(init)) {
              rep.code = uint32_t(init);
              rep.why = "the enumerator was not made";
            } else {
              auto e = (rt && rt->IsLoaded())
                           ? rt->GetObjectTable().Get<rex::xam::EnumeratorObject>(enum_handle)
                           : EnumeratorRef{};
              // M1 B3 (R314; rp_live.h "the ranking boards' holds"): this create's hold, built before the block is
              // kept (copying the views can throw: the catch then frees the block and keeps nothing). It WAITS when it
              // is on the allow-list (rpo_board_hold.h InAllowList), has a key (rpo_stats.h AskFor, the call BoardFor
              // makes) and BoardFor gave no page (the block is the own-row page: no page held, or a fresh one of no
              // row, which BoardFor drops); any other create is ready (its block is final) and is served by the next
              // frame step. Only under an online start (THE GATE, fix 1 R331: an offline start's boards take the
              // SDK's path as today); the wait's former rpo::live::Online() term was dropped as redundant: Online()
              // is Started() == kOnline AND P().online, and P().online is written only by AtPostSetup before the start
              // is stored (rpo_live.cpp:398/:429 before :432), so under the gate it is always true.
              if (BoardHoldsOn() && e) {
                const rpo::stats::BoardAsk ask = rpo::stats::AskFor(r.type, r.pivot, r.rows, *rep.views);
                hold.emplace();
                hold->handle = enum_handle;
                hold->enumerator = e.GetGuestAddress();  // the SDK object's guest address
                hold->results = block;
                hold->size = size;
                hold->own_row = row;
                hold->request = r;
                hold->views = *rep.views;
                hold->guest_view_ids = guest_view_ids;
                if (ask.key) hold->key = *ask.key;
                hold->began_ms = rpo::live::BoardNow();  // ONE CLOCK (rpo_live.h BoardNow)
                hold->ready = !(rpo::board_hold::InAllowList(r, *rep.views) && ask.key && !page);
                // World-aggregate views 0x12-0x15 (Popularity / Strength) are fetched from the server like other
                // boards; an older server returning an empty page falls back to FailKind::kNoWorld in Decide.
                hold->no_world = false;
                hold_ref = std::move(e);
              }
              DOA4_RB_ANNOUNCE(Host(block), block_bytes.size());
              std::memcpy(Host(block), block_bytes.data(), block_bytes.size());  // == size bytes
              const uint32_t results = block;
              {  // R168: kept for this handle pointer; the create-before-last's block (m4) is freed below (an
                 // allocation that throws here keeps nothing: the catch frees this block, and nothing is freed)
                std::lock_guard<std::mutex> lock(s.mu);
                freed = s.enum_blocks.Replace(r.handle_ptr, results);
              }
              block = 0;  // kept: the item's pointers point into it
              rep.made = stats_enum::Made{results, row, shape, enum_handle};
              stored.swap(stored_text);
              cut.swap(cut_text);
            }
          }
        }
      }
    } catch (...) {  // an allocation failure never leaves through the hook (R52 m2)
      rep.code = session::kFail;
      rep.why = "internal error";
      rep.made.reset();
      hold.reset();  // M1 B3: nothing made, nothing held
      hold_ref = {};  // Task 3b (R336b): no hold, no reference (no lock is held here)
    }
    if (block != 0 && space) space->SystemHeapFree(block);  // not kept: nothing points into it
    // M1 B3 (R314): a create that waits wants its key FIRST, before the hold's first Decide (WantFirst clears an old
    // SentAt: review L22cl concern 1; a kRefusedFull answer fails the hold at its first step); no State lock is held.
    if (hold && !hold->ready) {
      try {
        hold->want_refused = rpo::live::BoardWantFirst(hold->key) == rpo::stats::WantResult::kRefusedFull;
      } catch (...) {  // an allocation failure never leaves through the hook (R52 m2): as a refused want
        hold->want_refused = true;
      }
    }
    if (hold) {
      mark_handle = hold->handle;
      mark_enumerator = hold->enumerator;
    }
    // M1 B3: then, outside s.mu, under overlapped_mu, the mark (refused: the handle stays on the SDK's path), and the
    // create-before-last's block kept (not freed) while a hold still points at it (rp_enum.h BlockKeeper frees it at the
    // second create on the same handle pointer, which can come while a hold waits; the frame step frees it later)
    if (hold || (freed && BoardHoldsOn())) {
      BoardOutRefs out;  // Task 3b (R336e): declared before the lock, so its releases come after it
      std::lock_guard<std::mutex> olock(s.overlapped_mu);
      BoardRefsAtEnd at_end{s, out};
      if (hold) {
        bool marked = false;
        try {
          s.board_refs.reserve(rpo::board_hold::kMaxHolds + 1);  // Task 3b: once; then the add below never allocates
          marked = s.board_holds.Mark(std::move(*hold));
        } catch (...) {  // an allocation failure: not marked, today's path
          marked = false;
        }
        // Task 3b (R336e): a replaced or evicted mark's reference (or one whose entry a throwing Mark erased) leaves
        // first; then the kept set holds one reference per OTHER entry, at most kMaxHolds - 1, below the capacity
        rpo::board_hold::ReleaseOrphans(s.board_holds, s.board_refs, out);
        if (marked && s.board_refs.size() >= s.board_refs.capacity()) {  // never (see above): then not marked (R336a)
          s.board_holds.DropMark(mark_handle);  // the new mark: Mark left no other unclaimed mark of this handle
          marked = false;
        }
        if (marked) {  // R336b: the new mark's reference, within the capacity (a noexcept move: no allocation)
          s.board_refs.push_back(
              rpo::board_hold::KeptRef<EnumeratorRef>{mark_handle, mark_enumerator, std::move(hold_ref)});
        }
        mark_refused = !marked;
      }
      if (freed && HoldsBlock(s, *freed)) {
        freed_kept = true;  // set first: a push_back that throws leaves the block allocated, never freed under a hold
        try {
          s.board_kept.push_back(*freed);
        } catch (...) {
        }
      }
    }
    // R168, final review m4: the block of the create before last on this handle pointer (the game has closed that
    // enumerator and freed its copy of those rows at the previous create, by sub_8243EDA8's order; the previous
    // create's block, which the game's copy may still point into until after this create, stays kept: rp_enum.h)
    if (freed && !freed_kept && space) space->SystemHeapFree(*freed);
  }
  // every guest write of the call, from rp_enum Writes (the check's zeros; for a made enumerator the size and the
  // handle); each pointer was checked writable by CheckRequest's inputs, and nothing has unmapped it since (same thread)
  for (const stats_enum::Write& w : stats_enum::Writes(r, check, rep.made, rep.size.value_or(0))) {
    rex::memory::store_and_swap<uint32_t>(Host(w.at), w.value);
  }
  rp::LogLine(stats_enum::Line(rep) + stored + cut);
  if (freed && !freed_kept) {
    rp::LogLine(fmt::format("stand-in stats_enum: freed @{} of handle @{}", Hex8(*freed), Hex8(r.handle_ptr)));
  }
  // M1 B3 (R314): the two cases the board holds add
  //   boards: block @<8 hex> of handle @<8 hex> kept (a board hold points at it)
  //   boards: create handle 0x<8 hex> not held (every hold claimed): the SDK's path
  if (freed && freed_kept) {
    rp::LogLine(fmt::format("boards: block @{} of handle @{} kept (a board hold points at it)", Hex8(*freed),
                            Hex8(r.handle_ptr)));
  }
  if (mark_refused) {
    rp::LogLine(fmt::format("boards: create handle {:#010x} not held (every hold claimed): the SDK's path", mark_handle));
  }
  return rep.code;
}

// Task 14, the kOnline branch: every export goes to rpo_net.h Answer first (it clears this thread's WSAGetLastError
// state on every other name); an export it owns ends here with its answer or the SDK's own path; the others go on to
// the proof's answers below (the QoS answers, the stats enumerator, the answers file).
constexpr uint32_t kGuestFlatEnd = 0xE0000000;  // from here a heap adds a host offset: rpo_net leaves it to the SDK

std::optional<uint32_t> NetHook(std::string_view name, std::span<const uint32_t> args) {
  State& s = St();
  if (g_online.load(std::memory_order_relaxed)) {  // wiring, compiled by t14a, run first by Task 18
    auto* space = doa4::sdk::GuestSpace();
    const rpo::net::GuestMemory mem{space ? space->GetVirtualMembase() : nullptr, kGuestFlatEnd};
    const std::optional<uint32_t> a = rpo::net::Answer(name, args, mem, rpo::live::GamePort(), t_net);
    if (a || rpo::net::Owns(name)) return a;
  }
  if (name == "NetDll_XNetGetTitleXnAddr") {
    // (caller, XNADDR*) -> status
    if (s.answers.Skipped("xnaddr") || args.size() < 2) return std::nullopt;
    if (!Mapped(args[1], 36, rex::memory::PageAccess::kReadWrite)) return std::nullopt;  // the SDK's own path
    const auto bytes = XnAddrBytes(s.index);
    DOA4_RB_ANNOUNCE(Host(args[1]), bytes.size());
    std::memcpy(Host(args[1]), bytes.data(), bytes.size());
    return kXnAddrStatus;
  }
  // Task 7 round 3b, second half: the three answers by reading, each skippable on its own (a skipped or declined one
  // takes the SDK's path). This hook may call the store with neither State::mu nor State::overlapped_mu held (R92).
  if (name == "NetDll_XNetQosListen" && !s.answers.Skipped("qos_listen") && args.size() >= 6) return QosListen(args);
  if (name == "NetDll_XNetQosLookup" && !s.answers.Skipped("qos_lookup")) return QosLookup(args);
  if (name == "NetDll_XNetQosRelease" && args.size() >= 2) {
    bool was_tracked = false;
    {
      std::lock_guard<std::mutex> ql(s.live_qos_mu);
      was_tracked = s.live_qos.Release(args[1]);
    }
    if (args[1] != 0u && !was_tracked && g_online.load(std::memory_order_relaxed)) {
      // Guard against duplicate XNetQosRelease after a rollback rewind resurrects an already-freed member's XNQOS ptr.
      return 0u;
    }
    return std::nullopt;  // let SDK free the system-heap XNQOS block
  }
  if (name == "NetDll_XNetCleanup") {
    std::lock_guard<std::mutex> ql(s.live_qos_mu);
    s.live_qos.Clear();
    return std::nullopt;
  }
  if (name == "NetDll_XNetXnAddrToInAddr" && !s.answers.Skipped("xnaddr_inaddr")) return XnAddrToInAddr(args);
  // Task 13: the stats enumerator (a synchronous call's hook: the store may be called here, R92)
  if (stats_enum::Takes(name, s.answers)) return StatsEnum(args);
  if (const auto it = s.answers.net.find(name); it != s.answers.net.end()) return it->second;
  return std::nullopt;
}

std::optional<uint32_t> UiHook(std::string_view name, std::span<const uint32_t>) {
  State& s = St();
  if (name == "XamShowSigninUI") {
    if (s.answers.Skipped("signin_ui")) return std::nullopt;
    std::vector<Notification> now;
    bool started;
    {
      std::lock_guard<std::mutex> lock(s.mu);
      started = s.schedule.Start(doa4::intro_skip::Frames(), now);
    }
    if (!started) return kErrorAccessDenied;  // a sign-in screen is already up (fork: xam_ui.cc:2226-2228)
    Broadcast(now, "");
    // Task 12: an offline start's sign-in screen (the game then returns to MODE SELECT, run rp5_skipsignin): the app
    // shows the start text for rpo_live.h kNoticeMs (NoteSigninUi does nothing for any other start)
    if (g_online.load(std::memory_order_relaxed)) rpo::live::NoteSigninUi();
    return 0u;  // X_ERROR_SUCCESS
  }
  if (const auto it = s.answers.ui.find(name); it != s.answers.ui.end()) return it->second;
  return std::nullopt;
}

// XUserReadStats (built-in answers stats_read and stats_rows; rp_stats.h): the request at `buffer` is read through
// checked reads (its 28 bytes; then, only once CheckRequest has bounded the counts, the ids and the specs), the reply
// is built by rp_stats and written only when [results_ptr, results_ptr + results_size) is writable guest memory (the
// sum checked against wrapping by BuildReply). A request that fails a check writes nothing. Task 11: the rows come
// from the store (rp_stats.h StoreRows over Store::ReadStats; none with no store, or with DOA4_RP_STATS=empty, when the
// store reads every view as none: the reply is then byte for byte the reply with EmptyRows). One line in
// live_calls.log, the same text for the same request and the same store (so a request repeated every frame folds):
//   stand-in stats_read: <rp_stats Describe> shape=<rows|none> -> 0x<code>[ (<why>)] from_store=<[rows]|none[ (<why>)]>
//     [ bad_files=[0x<view 8 hex>:<id 16 hex> <malformed|unreadable>, ...]][ cut=[rows <n>, column arrays <m>]]
// (bad_files, Task 11 fix round: every asked view whose file exists and gave no record because it does not parse or
// cannot be read, whether or not other views gave rows; kept when the result does not fit, since it describes the store.
// Task 11 cols round: each row from the store is "0x<view>:<id> rank=<n> rating=<n> columns=[<id>:<type>=<value>|
// <id>:unset|<id>:bad, ...][ left_out=[<id>, ...]]", the columns the read asked for that the view's title table holds
// (bad: the key is there with a value that is not 8 or 16 hex digits; unset: no key; both UNSET in the reply; a column
// followed by "(stand-in)" was answered in place of what the record holds, rp11c; rp_stats.h DescribeStored); cut, only when not zero, counts the rows and the rows' column arrays the result had no room for, so
// a row listed in from_store may then be missing from the reply or carry no column)
// The look-around fix round (B4): on the deferred route, when the store reports "unreadable: retry" (rp_stats.h
// StoreOutcome: an asked view's file is there but could not be read), nothing is written and the read is asked again
// at a later frame step (Complete's gate t_may_retry: at most async::kMaxRetries times, async::kRetryDelay frames apart)
// with one line in place of the line above:
//   stand-in stats_read: the store's read missed <n> unreadable file(s): asked again at a later frame (try <k> of 3)
// After the last retry, and on the inline route, the answer is given as before ("no row" for that view, named in
// bad_files), and the line above ends with " tries=<n>" when the answer came after retries.
bool OnLive();

uint32_t StatsRead(uint32_t buffer, stats::Shape shape) {
  State& s = St();
  stats::Request r;
  std::vector<uint64_t> ids;
  std::vector<stats::View> views;
  uint32_t code = stats::kInvalidArg;
  std::string why;
  std::vector<stats::StoredHit> hits;
  std::vector<stats::StoredMiss> misses;  // Task 11 fix round: asked views whose file is malformed or unreadable
  std::string cut;                        // Task 11 cols round: stats::DescribeCut of the reply written
  meet::Store* store = s.store;
  // Task 16a: under online the rows are the player's own (rpo::live StatsRead); wiring, compiled by t16a (Task 18)
  const std::string none_why = g_online.load(std::memory_order_relaxed) ? "online: no own row"
                               : !store                                 ? "no store"
                               : s.stats_empty                          ? "DOA4_RP_STATS=empty"
                                                                        : "";
  if (buffer == 0 || !Readable(buffer, stats::kRequestSize)) {  // round 3a: 0 is the deferred route's "no copy" (F4)
    why = "request @" + Hex8(buffer) + " not readable";
  } else {
    std::array<uint8_t, stats::kRequestSize> raw;
    std::memcpy(raw.data(), Host(buffer), raw.size());
    r = stats::DecodeRequest(raw);
    code = stats::CheckRequest(r, OnLive());
    if (code != stats::kSuccess) {
      why = fmt::format("check: ids {:#x} @{} specs {:#x} @{}", r.xuids_count, Hex8(r.xuids_ptr), r.specs_count,
                        Hex8(r.specs_ptr));
    } else if (!Readable(r.xuids_ptr, r.xuids_count * 8) || !Readable(r.specs_ptr, r.specs_count * stats::kSpecSize)) {
      code = stats::kInvalidArg;
      why = "ids or specs not readable";
    } else {
      ids = stats::DecodeIds(std::span<const uint8_t>(Host(r.xuids_ptr), r.xuids_count * 8), r.xuids_count);
      views = stats::DecodeSpecs(std::span<const uint8_t>(Host(r.specs_ptr), r.specs_count * stats::kSpecSize),
                                 r.specs_count);
      std::vector<uint32_t> guest_view_ids;
      guest_view_ids.reserve(views.size());
      const bool remap_ta_tag_all = doa4::ta_tag_all::ShouldRemapStatsRead();
      for (stats::View& v : views) {
        guest_view_ids.push_back(v.id);
        v.id = doa4::ta_tag_all::MaybeRemapView(v.id, remap_ta_tag_all);
      }
      // The buffer is checked first: a size the guest has not mapped is never allocated here.
      if (!Mapped(r.results_ptr, r.results_size, rex::memory::PageAccess::kReadWrite)) {
        code = stats::kInvalidArg;
        why = "result buffer not writable";
      } else {
        // Task 11: the store's rows (it is called here with neither State lock held, R92)
        stats::ReadRecord read;
        if (g_online.load(std::memory_order_relaxed)) {  // wiring, compiled by t16a, run first by Task 18
          read = OnlineReadRecord(true);  // wiring (t16a, item 10(b)); R298: a made-up own 0x0D row when none came
        } else if (store) {
          read = [store](uint64_t id, uint32_t view, meet::StatsMiss* miss) {
            AssertNotOnline();  // Task 14 (Task 16 replaces the stats sites under online)
            return store->ReadStats(id, view, miss);
          };
        }
        stats::StoreOutcome outcome = stats::StoreOutcome::kAnswer;
        stats::Reply reply =
            stats::BuildReply(r, ids, views, shape, stats::StoreRows(read, &hits, &misses, &outcome));
        code = reply.code;
        if (outcome == stats::StoreOutcome::kUnreadableRetry && t_may_retry) {
          // The look-around fix round (B4): a view's file could not be read (held by another copy past the store's
          // budget); ask again at a later frame step (rp_async.h Retry: kMaxRetries times, kRetryDelay frames apart)
          // before answering with what was read. Nothing is written to the game now. After the last retry, and on the
          // inline route (t_may_retry false), the answer below is given: "no row" for that view.
          t_retry = true;
          size_t unreadable = 0;
          for (const stats::StoredMiss& m : misses) unreadable += m.why == meet::StatsMiss::kUnreadable ? 1 : 0;
          rp::LogLine(fmt::format("stand-in stats_read: the store's read missed {} unreadable file(s): asked again at "
                                  "a later frame (try {} of {})",
                                  unreadable, t_retries + 1, async::kMaxRetries));
          return stats::kSuccess;
        }
        if (code != stats::kSuccess) {
          why = "the result does not fit";
          hits.clear();  // nothing was written: no row was given
        } else {
          if (remap_ta_tag_all) {
            doa4::ta_tag_all::RestoreGuestViewIds(reply.bytes, guest_view_ids);
          }
          DOA4_RB_ANNOUNCE(Host(r.results_ptr), reply.bytes.size());
          std::memcpy(Host(r.results_ptr), reply.bytes.data(), reply.bytes.size());  // == results_size bytes
          cut = stats::DescribeCut(reply);  // Task 11 cols round: rows or column arrays left out for want of room
        }
      }
    }
  }
  rp::LogLine(fmt::format("stand-in stats_read: {} shape={} -> {:#x}{}{}{}{}", stats::Describe(r, ids, views),
                          shape == stats::Shape::kRowPerId ? "rows" : "none", code,
                          why.empty() ? "" : " (" + why + ")", stats::DescribeStored(hits, none_why, misses), cut,
                          t_retries != 0 ? fmt::format(" tries={}", t_retries + 1) : std::string()));
  return code;
}

// Task 11: the frame of the call being answered: the deferred request's call frame (Complete), or now (inline).
uint32_t StartedFrame() { return t_call_frame ? *t_call_frame : doa4::intro_skip::Frames(); }

// XSessionWriteStats (built-in answer stats_write; rp_stats.h, Task 11). The request's 24 bytes (the deferred route's
// copy, or the game's buffer inline) are read through a check and decoded (XGI_STATS_WRITE); the views array at
// views_ptr (TakenViews entries) and each view's properties (TakenProperties entries) are read from guest memory only
// when the whole array passes the check, as StatsRead reads its arrays. Each view's record (rp_stats.h ViewRecord) is
// merged into the store's stats/<xuid>/<view>.txt (Store::WriteStats, with neither State lock held, R92), whatever
// DOA4_RP_STATS says (that switch empties the reads only). THE ANSWER DOES NOT DEPEND ON THE DECODE OR ON THE STORE: a
// request whose 24 bytes can be read is answered success (0); what could not be read or stored is in the log lines. A
// request that cannot be read is X_E_INVALIDARG with nothing read. Task 11 cols round: a property the title table marks
// "sum" for the view is stored as the stored value plus the written one (stats::SumCombine, one step under the store's
// lock). Lines in live_calls.log, the request's first:
//   stand-in stats_write: raw=<48 hex> obj=@<8 hex> xuid=<16 hex> views=<asked> taken=<n> at=@<8 hex>
//     started=<frame> -> 0x0[ (<why>)]
//   stand-in stats_write view: xuid=<16 hex> view=0x<8 hex> properties=<asked> taken=<n> at=@<8 hex>
//     [p<id 8 hex>:<type>=<value hex>[ (<decimal>)][ total=<hex>[ (<decimal>)][ restarted (<case>)]]|not-stored, ...]
//     store=<stored|stored (replaced a malformed file)|refused (<reason>)|off (no store)|not attempted (<why>)>
//     (Task 16a, under DOA4_RP=online: store=<queued|not kept (<reason>)|not attempted (<why>)>, never stored or off)
//   (total= only for a summed property and only with store=stored: the value the store now holds, on the last copy of
//   a property id written twice; restarted when there was nothing to add to: no file, no key, replaced a malformed
//   file, old value not <8|16> hex digits)
//   (taken= is 0 when the views could not be read)
//   stand-in stats_write: raw=- started=<frame> -> 0x80070057 (request @<8 hex> not readable)
uint32_t StatsWrite(uint32_t buffer) {
  meet::Store* store = St().store;
  const uint32_t started = StartedFrame();
  if (buffer == 0 || !Readable(buffer, stats::kWriteRequestSize)) {  // 0 is the deferred route's "no copy" (F4)
    rp::LogLine(stats::WriteLine(std::nullopt, 0, started, stats::kInvalidArg,
                                 "request @" + Hex8(buffer) + " not readable"));
    return stats::kInvalidArg;
  }
  std::array<uint8_t, stats::kWriteRequestSize> raw;
  std::memcpy(raw.data(), Host(buffer), raw.size());
  const stats::WriteRequest r = stats::DecodeWriteRequest(raw);
  const uint32_t taken = stats::TakenViews(r.num_views);
  uint32_t taken_shown = taken;  // the line's taken=: 0 when the views could not be read (Task 11 fix round, S3)
  std::vector<std::string> lines;
  std::string why;
  // Real online Task 16a (item 11, R133): under kOnline the views that pass NotStoredWhy go to ONE rpo::live::StatsWrite
  // after the loop (this branch sits before the store branch); their lines say "queued" or "not kept (<reason>)".
  const bool online = g_online.load(std::memory_order_relaxed);  // wiring, compiled by t16a, run first by Task 18
  std::vector<std::pair<uint32_t, meet::Record>> online_views;   // wiring, compiled by t16a, run first by Task 18
  try {
    if (taken != 0 && (r.views_ptr == 0 || !Readable(r.views_ptr, taken * stats::kWriteViewSize))) {
      why = "views @" + Hex8(r.views_ptr) + " not readable";
      taken_shown = 0;
    } else if (taken != 0) {
      const std::vector<stats::WriteView> views = stats::DecodeWriteViews(
          std::span<const uint8_t>(Host(r.views_ptr), taken * stats::kWriteViewSize), r.num_views);
      struct ViewLine {
        stats::WriteView view;
        std::vector<stats::Property> properties;
        stats::StoreResult result;
        std::vector<stats::SumNote> sums;
        bool online = false;  // Task 16a: the result is the online write's, set after the loop
      };
      std::vector<ViewLine> view_lines;
      const bool remap_ta_tag_all = doa4::ta_tag_all::ShouldRemapStatsWrite();
      for (stats::WriteView v : views) {
        v.id = doa4::ta_tag_all::MaybeRemapView(v.id, remap_ta_tag_all);
        const uint32_t n = stats::TakenProperties(v.properties_count);
        std::vector<stats::Property> properties;
        stats::StoreResult result;
        std::vector<stats::SumNote> sums;  // the summed properties' totals, for the view line (Task 11 cols round)
        if (n != 0 && (v.properties_ptr == 0 || !Readable(v.properties_ptr, n * stats::kPropertySize))) {
          result = {stats::StoreResult::Kind::kNotAttempted, "properties @" + Hex8(v.properties_ptr) + " not readable"};
        } else {
          if (n != 0) {
            properties = stats::DecodeProperties(
                std::span<const uint8_t>(Host(v.properties_ptr), n * stats::kPropertySize), v.properties_count);
          }
          meet::Record record = stats::ViewRecord(properties);
          if (std::string not_stored = stats::NotStoredWhy(r.xuid, record); !not_stored.empty()) {
            result = {stats::StoreResult::Kind::kNotAttempted, std::move(not_stored)};
          } else if (online) {  // wiring, compiled by t16a, run first by Task 18
            online_views.emplace_back(v.id, std::move(record));  // wiring, compiled by t16a, run first by Task 18
            view_lines.push_back({v, std::move(properties), {}, {}, true});
            continue;
          } else if (!store) {
            result = {stats::StoreResult::Kind::kOff, {}};
          } else {
            AssertNotOnline();      // Task 14 (Task 16 replaces the stats sites under online)
            bool replaced = false;  // the view's file did not parse and was replaced whole (Task 11 fix round, S2)
            // Task 11 cols round: the title table's sum, read-add-write as one step under the store's lock
            const meet::Status put = store->WriteStats(r.xuid, v.id, record, &replaced, stats::SumCombine(v.id, &sums));
            result = put.ok ? stats::StoreResult{stats::StoreResult::Kind::kStored, {}, replaced}
                            : stats::StoreResult{stats::StoreResult::Kind::kRefused, put.reason};
          }
        }
        if (!online) {  // as before Task 16a: the line at once
          lines.push_back(stats::WriteViewLine(r.xuid, v, properties, result, sums));
          continue;
        }
        view_lines.push_back({v, std::move(properties), std::move(result), std::move(sums), false});  // wiring (t16a)
      }
      if (!online_views.empty()) {  // wiring, compiled by t16a, run first by Task 18: ONE write (R133)
        if (rpo::live::SuppressStatsWrite()) {
          for (ViewLine& l : view_lines) {
            if (l.online) l.result = {stats::StoreResult::Kind::kOnline, "skipped (unranked alpha-152)"};
          }
        } else {
          const rpo::live::WriteOutcome out = rpo::live::StatsWrite(r.xuid, online_views);  // wiring (t16a, Task 18)
          const std::string kept = out.fate == rpo::live::WriteFate::kQueued ? std::string() : out.reason;  // wiring
          for (ViewLine& l : view_lines) {
            if (l.online) l.result = {stats::StoreResult::Kind::kOnline, kept};  // wiring, compiled by t16a (Task 18)
          }
        }
      }
      for (const ViewLine& l : view_lines) {
        lines.push_back(stats::WriteViewLine(r.xuid, l.view, l.properties, l.result, l.sums));
      }
    }
  } catch (...) {
    // An exception in the decode or the store's merge above (an allocation failure) is caught here and the answer
    // stays success; the log lines below, and StatsFlush, are not guarded (rp::LogLine's own allocations). On this path
    // taken= still prints the bounded count, which may be more views than were handled before the exception.
    why = "internal error";
  }
  rp::LogLine(stats::WriteLine(raw, taken_shown, started, stats::kSuccess, why));
  for (const std::string& line : lines) rp::LogLine(line);
  return stats::kSuccess;
}

// XSessionFlushStats (built-in answer stats_flush; Task 11): one line and success. Nothing is read beyond the request
// and nothing changes in the store (this stand-in stores at the write). A request that cannot be read is
// X_E_INVALIDARG.
//   stand-in stats_flush: raw=<48 hex> obj=@<8 hex> started=<frame> -> 0x0
//   stand-in stats_flush: raw=- started=<frame> -> 0x80070057 (request @<8 hex> not readable)
// (the raw bytes and the object only: the game writes only the object into its 24-byte flush request, the rest is stack
// left-overs; Task 11 fix round, S1)
uint32_t StatsFlush(uint32_t buffer) {
  const uint32_t started = StartedFrame();
  if (buffer == 0 || !Readable(buffer, stats::kWriteRequestSize)) {
    rp::LogLine(stats::FlushLine(std::nullopt, started, stats::kInvalidArg,
                                 "request @" + Hex8(buffer) + " not readable"));
    return stats::kInvalidArg;
  }
  std::array<uint8_t, stats::kWriteRequestSize> raw;
  std::memcpy(raw.data(), Host(buffer), raw.size());
  rp::LogLine(stats::FlushLine(raw, started, stats::kSuccess, {}));
  return stats::kSuccess;
}

// Logged on to Live as the stand-in answers it: user 0 is answered 2 now (acquire as in SigninState).
bool OnLive() {
  State& s = St();
  if (g_online.load(std::memory_order_relaxed)) return rpo::live::Online();  // Task 12: an online start
  return SigninAnswer(0, s.order, s.signin_delivered.load(std::memory_order_acquire)).has_value();
}

// A UTF-16 big-endian string at `address`, read one checked character at a time up to its 0 or `max` characters; no
// value when a character is not readable before either.
std::optional<std::u16string> ReadU16(uint32_t address, size_t max) {
  std::u16string out;
  for (size_t i = 0; i < max; ++i) {
    const uint32_t at = address + uint32_t(2 * i);
    if (!Readable(at, 2)) return std::nullopt;
    const uint8_t* p = Host(at);
    const char16_t c = char16_t((uint16_t(p[0]) << 8) | p[1]);
    if (c == 0) return out;
    out += c;
  }
  return out;
}

// XStorageBuildServerPath (built-in answer storage_path; rp_storage.h). The request's 0x28 bytes, the file name and the
// length are read through checks; the path and the length are written only when both targets are writable guest
// memory. One line in live_calls.log:
//   stand-in storage_path: user=0x<n> facility=<n> file=<name> path=<path> length=<n|-> -> 0x<code>[ (<why>)]
uint32_t StoragePath(uint32_t buffer) {
  State& s = St();
  storage::BuildRequest r;
  std::u16string file;
  storage::BuildReply reply;
  std::string why;
  if (buffer == 0 || !Readable(buffer, storage::kBuildRequestSize)) {
    why = "request @" + Hex8(buffer) + " not readable";
  } else {
    std::array<uint8_t, storage::kBuildRequestSize> raw;
    std::memcpy(raw.data(), Host(buffer), raw.size());
    r = storage::DecodeBuild(raw);
    std::optional<std::u16string> name = std::u16string();
    if (r.file_name_ptr != 0) name = ReadU16(r.file_name_ptr, storage::kMaxFileName);
    std::optional<uint32_t> length_in = 0u;
    if (r.server_path_length_ptr != 0) length_in = Read32(r.server_path_length_ptr);
    if (!name || !length_in) {
      why = "file name or length not readable";
    } else {
      file = *name;
      const bool on_live = OnLive();
      const std::optional<uint64_t> user_xuid =
          (r.user_index == 0 && on_live)
              // Task 14 (R84): under online the start's xuid (rpo_live.h OwnXuid); wiring, compiled by t14a
              ? std::optional<uint64_t>(rpo::live::OwnXuid(g_online.load(std::memory_order_relaxed), s.index))
              : std::nullopt;
      auto* rt = doa4::sdk::Runtime();
      reply = storage::BuildServerPath(r, on_live, user_xuid, file, *length_in,
                                       (rt && rt->IsLoaded()) ? rt->GetTitleID() : 0);
      if (reply.code == storage::kSuccess) {
        const bool path_ok = reply.path_bytes.empty() ||
                             Mapped(r.server_path_ptr, uint32_t(reply.path_bytes.size()),
                                    rex::memory::PageAccess::kReadWrite);
        const bool length_ok = Mapped(r.server_path_length_ptr, 4, rex::memory::PageAccess::kReadWrite);
        if (!path_ok || !length_ok) {
          reply.code = storage::kInvalidArg;
          why = "path or length not writable";
        } else {
          if (!reply.path_bytes.empty()) {
            DOA4_RB_ANNOUNCE(Host(r.server_path_ptr), reply.path_bytes.size());
            std::memcpy(Host(r.server_path_ptr), reply.path_bytes.data(), reply.path_bytes.size());
          }
          rex::memory::store_and_swap<uint32_t>(Host(r.server_path_length_ptr), *reply.length);
        }
      }
    }
  }
  rp::LogLine(fmt::format("stand-in storage_path: user={:#x} facility={} file={} path={} length={} -> {:#x}{}",
                          r.user_index, r.facility, storage::Ascii(file), storage::Ascii(reply.path),
                          reply.length && reply.code == storage::kSuccess ? std::to_string(*reply.length) : "-",
                          reply.code, why.empty() ? "" : " (" + why + ")"));
  return reply.code;
}

// Async XLiveBase (0xFC) tasks (XStorageEnumerate 0x0005000A, XStringVerify 0x0005000D) allocate their
// XLIVE_ASYNC_TASK block (~12-36 KB) from the 384 KB title workspace via XamAlloc(0, ...) and skip XamFree when
// XMsgStartIORequest returns ERROR_IO_PENDING; XLiveBase owns freeing the block on completion. Free it here so
// repeated chat verifications and storage enumerations never exhaust the title workspace (E_OUTOFMEMORY -> censored
// lobby chat).
bool IsAsyncTaskMessage(uint32_t app, uint32_t message) {
  return app == verify::kApp && (message == storage::kEnumerate || message == verify::kMessage);
}

void FreeTaskBlock(uint32_t task_ptr) {
  if (task_ptr == 0) return;
  if (auto* rt = doa4::sdk::Runtime(); rt && rt->IsLoaded()) {
    rt->GetGuestWorkspace().Free(task_ptr);
  }
}

void FreeDroppedTask(const async::Request& r) {
  if (!IsAsyncTaskMessage(r.app, r.message) || r.copy == 0) return;
  if (const std::optional<uint32_t> task_ptr = Read32(r.copy)) FreeTaskBlock(*task_ptr);
}

// XStorageEnumerate (built-in answer storage_enum; rp_storage.h). The message's first word (the task), the task's 0x4C
// bytes and its marshalled request (at most kMaxMarshalled bytes) are read through checks; the results are written only
// when [results_ptr, results_ptr + results_size) is writable guest memory, checked before anything is built. One line:
//   stand-in storage_enum: path=<path> start=<n> max=<n> results=0x<size> at=@<8 hex> -> 0x<code>[ (<why>)]
uint32_t StorageEnum(uint32_t buffer) {
  std::optional<storage::Task> task;
  std::optional<storage::EnumRequest> req;
  uint32_t code = storage::kInvalidArg;
  std::string why;
  const std::optional<uint32_t> task_ptr = buffer ? Read32(buffer) : std::nullopt;
  if (!task_ptr) {
    why = "message @" + Hex8(buffer) + " not readable";
  } else if (*task_ptr != 0 && !Readable(*task_ptr, storage::kTaskSize)) {
    why = "task @" + Hex8(*task_ptr) + " not readable";
  } else {
    std::vector<uint8_t> marshalled;
    bool readable = true;
    if (*task_ptr != 0) {
      std::array<uint8_t, storage::kTaskSize> raw;
      std::memcpy(raw.data(), Host(*task_ptr), raw.size());
      task = storage::DecodeTask(raw);
      if (task->marshalled_ptr != 0) {
        if (task->marshalled_size > storage::kMaxMarshalled ||
            (task->marshalled_size != 0 && !Readable(task->marshalled_ptr, task->marshalled_size))) {
          readable = false;
          why = "marshalled request not readable or above the bound";
        } else if (task->marshalled_size != 0) {
          marshalled.assign(Host(task->marshalled_ptr), Host(task->marshalled_ptr) + task->marshalled_size);
        }
      }
    }
    req = storage::DecodeEnum(marshalled);
    if (readable && task && task->results_ptr != 0 && task->results_size != 0 &&
        !Mapped(task->results_ptr, task->results_size, rex::memory::PageAccess::kReadWrite)) {
      readable = false;
      why = "results not writable";
    }
    if (readable) {
      const storage::EnumReply reply = storage::Enumerate(task, marshalled);
      code = reply.code;
      if (code == storage::kSuccess) {
        DOA4_RB_ANNOUNCE(Host(task->results_ptr), reply.bytes.size());
        std::memcpy(Host(task->results_ptr), reply.bytes.data(), reply.bytes.size());
      }
    }
  }
  rp::LogLine(fmt::format("stand-in storage_enum: path={} start={} max={} results={:#x} at=@{} -> {:#x}{}",
                          req ? storage::Ascii(req->path) : "-", req ? req->starting_index : 0,
                          req ? req->max_results : 0, task ? task->results_size : 0,
                          Hex8(task ? task->results_ptr : 0), code, why.empty() ? "" : " (" + why + ")"));
  if (task_ptr && *task_ptr != 0) FreeTaskBlock(*task_ptr);
  return code;
}

// XStringVerify (built-in answer string_verify; rp_verify.h; the look-around fix round, U1/U5, LR2). DOA4's schema index
// 0x0D = ordinal 0x0801 (XStringVerify); see LR1. The message's first word (the task, as storage_enum reads it), the
// task's 0x4C bytes (rp_storage.h DecodeTask), its marshalled request and its results are each checked as guest memory
// (Mapped) before anything is read or written; the reply (verify::BuildReply: every string accepted) is written over the
// whole results buffer. Refusals, as stats_read's: an unmapped task, request or results range is X_E_INVALIDARG
// (0x80070057), a request shorter than its header, a request whose records do not hold its declared strings (final
// review m3, verify::RecordsError's reason) or results too small for the reply 0x8007007A, an exception (an
// allocation failure: the look-around fix round, M6) X_E_FAIL with the reason "internal error"; nothing is written then.
// One line (fix round 1, LR34: req= is the marshalled request's size and its first 16 bytes in hex, "-" before the
// request range has passed its check; DOA4 marshals it little-endian, rp_verify.h):
//   stand-in string_verify: strings=<n|-> req=<size>:<hex|-> results=@<8 hex> size=<n> -> 0x<code>[ (<why>)]
uint32_t StringVerify(uint32_t buffer) {
  uint32_t code = verify::kInvalidArg;
  std::string why;
  std::optional<uint16_t> strings;
  std::string req = "-";  // fix round 1 (LR34): verify::RequestText once the request range is readable
  std::optional<uint32_t> task_ptr;
  storage::Task task;
  // The look-around fix round (M6 of 2a's review, R-g): verify::BuildReply allocates results_size host bytes, a size the
  // guest sets, so the whole answer runs under a catch, as StatsEnum's (an allocation failure never leaves through the
  // hook, R52 m2): X_E_FAIL (session::kFail), the reason "internal error", nothing written (the only guest write is the
  // last statement of the success branch, after which nothing throws).
  try {
    task_ptr = buffer ? Read32(buffer) : std::nullopt;
    if (!task_ptr) {
      why = "message @" + Hex8(buffer) + " not readable";
    } else if (*task_ptr == 0 || !Readable(*task_ptr, storage::kTaskSize)) {
      why = "task @" + Hex8(*task_ptr) + " not readable";
    } else {
      std::array<uint8_t, storage::kTaskSize> raw;
      std::memcpy(raw.data(), Host(*task_ptr), raw.size());
      task = storage::DecodeTask(raw);
      if (task.marshalled_ptr == 0 ||
          (task.marshalled_size != 0 && !Readable(task.marshalled_ptr, task.marshalled_size))) {
        why = "request @" + Hex8(task.marshalled_ptr) + " not readable";
      } else {
        const std::span<const uint8_t> request(Host(task.marshalled_ptr), task.marshalled_size);
        // fix round 1 (LR34): the request's size and first bytes on every line from here on, whatever the decode says
        req = verify::RequestText(request);
        if (!Mapped(task.results_ptr, task.results_size, rex::memory::PageAccess::kReadWrite)) {
          why = "results not writable";  // also a null pointer or a size of 0 (Mapped refuses both)
        } else {
          // the request's header (NumStrings reads its first 12 bytes, little-endian, rp_verify.h), then its records
          // against the declared count (final review m3: RecordsError, the reason or empty; strings= keeps the count
          // the request declares)
          strings = verify::NumStrings(request);
          std::string records;
          if (!strings) {
            code = verify::kInsufficientBuffer;
            why = "request shorter than its header";
          } else if (!(records = verify::RecordsError(request)).empty()) {
            code = verify::kInsufficientBuffer;
            why = records;
          } else if (const std::optional<std::vector<uint8_t>> reply =
                         verify::BuildReply(*strings, task.results_ptr, task.results_size)) {
            DOA4_RB_ANNOUNCE(Host(task.results_ptr), reply->size());
            std::memcpy(Host(task.results_ptr), reply->data(), reply->size());  // == results_size bytes
            code = verify::kSuccess;
          } else {
            code = verify::kInsufficientBuffer;
            why = "results smaller than the reply";
          }
        }
      }
    }
  } catch (...) {  // an allocation failure never leaves through the hook (R52 m2); nothing was written to the game
    code = session::kFail;
    why = "internal error";
  }
  rp::LogLine(fmt::format("stand-in string_verify: strings={} req={} results=@{} size={} -> {:#x}{}",
                          strings ? std::to_string(*strings) : std::string("-"), req, Hex8(task.results_ptr),
                          task.results_size, code, why.empty() ? "" : " (" + why + ")"));
  if (task_ptr && *task_ptr != 0) FreeTaskBlock(*task_ptr);
  return code;
}

// ---- Task 7 round 3b: the session answers (rp_session.h) ----

// Diagnostics: "diag thread <what> <verb> on 0x<this thread> frame_step=0x<the frame step's thread>", once per run per
// flag (ruling R66's trigger: an answered request started off the frame-step thread would show a number other than
// frame_step on its "started" line).
void ThreadLine(std::atomic<bool>& once, std::string_view what, std::string_view verb) {
  if (!g_diag.load(std::memory_order_relaxed) || once.exchange(true)) return;
  rp::LogLine(fmt::format("diag thread {} {} on {:#x} frame_step={:#x}", what, verb, ThreadNumber(),
                          g_frame_thread.load(std::memory_order_relaxed)));
}

// A 64-bit random value (the reference draws ids and nonces from std::random_device, fork: src/xenia/kernel/xnet.h
// :1681-1686, xsession.cc:181-183); a random_device that throws falls back to a generator seeded from the clock.
uint64_t Random64() {
  try {
    std::random_device rd;
    return uint64_t(rd()) << 32 ^ uint64_t(rd());
  } catch (...) {
    static std::atomic<uint64_t> n{0};
    std::mt19937_64 g(uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()) ^ n.fetch_add(1));
    return g();
  }
}

// The user this copy has signed in (user 0, Xuid(index); Task 14 (R84): under online the start's xuid, rpo_live.h
// IsOwnUser): a request for another user is not remembered.
bool OwnUser(uint32_t user_index, uint64_t xuid) {
  return rpo::live::IsOwnUser(user_index, xuid, g_online.load(std::memory_order_relaxed), St().index);  // wiring
}

// XUserSetContext (built-in answer session_context). The request's 0x18 bytes are read through a check; the value is
// remembered (under State::mu) for the session record and the answer is X_E_SUCCESS, the SDK's own result
// (sdk-rp xgi_app.cpp:38-50). One line, the same text for the same request (it folds):
//   stand-in session_context: user=0x<n> id=0x<id> value=0x<v>[ (not kept: <why>)] -> 0x<code>[ (<why>)]
uint32_t SessionContext(uint32_t buffer) {
  State& s = St();
  session::ContextRequest r;
  uint32_t code = session::kInvalidArg;
  std::string why, kept;
  if (buffer == 0 || !Readable(buffer, session::kContextRequestSize)) {
    why = "request @" + Hex8(buffer) + " not readable";
  } else {
    r = session::DecodeContext(std::span<const uint8_t, session::kContextRequestSize>(Host(buffer),
                                                                                    session::kContextRequestSize));
    if (OwnUser(r.user_index, r.xuid)) {
      {
        std::lock_guard<std::mutex> lock(s.mu);
        s.settings.contexts[r.id] = r.value;
      }
      if (g_online.load(std::memory_order_relaxed) && rpo::live::Online() &&
          (r.id == 0x00008001u || r.id == 0x00000002u)) {
        rpo::live::SetLocalPresenceContext(r.id, r.value);
      }
    } else {
      kept = " (not kept: another user)";
    }
    code = session::kSuccess;
  }
  rp::LogLine(fmt::format("stand-in session_context: user={:#x} id={:#x} value={:#x}{} -> {:#x}{}", r.user_index, r.id,
                          r.value, kept, code, why.empty() ? "" : " (" + why + ")"));
  return code;
}

// XUserSetProperty (built-in answer session_property). The request's 0x20 bytes and then the value's 4 or 8 bytes
// (rp_session.h ValueSize) are read through checks; the value is remembered as for a context. A property whose value
// is not kept (a binary or wide-string type, unreadable bytes, another user) is still answered X_E_SUCCESS. One line:
//   stand-in session_property: user=0x<n> id=0x<id> size=<n> value=<hex|-> [(not kept: <why>) ]-> 0x<code>[ (<why>)]
uint32_t SessionProperty(uint32_t buffer) {
  State& s = St();
  session::PropertyRequest r;
  uint32_t code = session::kInvalidArg;
  std::string why, value = "-", kept;
  if (buffer == 0 || !Readable(buffer, session::kPropertyRequestSize)) {
    why = "request @" + Hex8(buffer) + " not readable";
  } else {
    r = session::DecodeProperty(std::span<const uint8_t, session::kPropertyRequestSize>(Host(buffer),
                                                                                      session::kPropertyRequestSize));
    const std::optional<uint32_t> n = session::ValueSize(r.id, r.size);
    if (!n) {
      kept = " (not kept: a binary or wide-string type)";
    } else if (r.data_ptr == 0 || !Readable(r.data_ptr, *n)) {
      kept = " (not kept: value @" + Hex8(r.data_ptr) + " not readable)";
    } else if (!OwnUser(r.user_index, r.xuid)) {
      kept = " (not kept: another user)";
    } else {
      std::vector<uint8_t> bytes(Host(r.data_ptr), Host(r.data_ptr) + *n);
      value.clear();
      for (uint8_t b : bytes) value += fmt::format("{:02X}", b);
      std::lock_guard<std::mutex> lock(s.mu);
      s.settings.properties[r.id] = std::move(bytes);
    }
    code = session::kSuccess;
  }
  rp::LogLine(fmt::format("stand-in session_property: user={:#x} id={:#x} size={} value={}{} -> {:#x}{}", r.user_index,
                          r.id, r.size, value, kept, code, why.empty() ? "" : " (" + why + ")"));
  return code;
}

// M1 session identity round (R298): the session table's calls (State::sessions), each under State::sessions_mu alone.
// No caller holds another lock of the stand-in or rpo_live's rooms mutex, and no rpo::live call is made under it.
void SessionsPutLocal(uint32_t object) {
  State& s = St();
  std::lock_guard<std::mutex> lock(s.sessions_mu);
  s.sessions.PutLocal(object);
}
void SessionsPutRoom(uint32_t object, uint64_t sid, bool host, uint32_t ticket) {
  State& s = St();
  std::lock_guard<std::mutex> lock(s.sessions_mu);
  s.sessions.PutRoom(object, sid, host, ticket);
}
// A held create (or search) that ended without the game being told success: the entry its ticket made goes (a search
// ticket made none). Ticket 0 (not held) or not online: nothing.
void SessionsDropTicket(uint32_t ticket) {
  if (ticket == 0 || !g_online.load(std::memory_order_relaxed)) return;
  State& s = St();
  std::lock_guard<std::mutex> lock(s.sessions_mu);
  s.sessions.DropTicket(ticket);
}
std::vector<uint64_t> SessionsLeaveJoinedBefore(uint32_t object) {
  State& s = St();
  std::lock_guard<std::mutex> lock(s.sessions_mu);
  return s.sessions.LeaveJoinedBefore(object);
}
bool SessionsHasActiveJoined(uint32_t exclude_object, uint64_t sid) {
  State& s = St();
  std::lock_guard<std::mutex> lock(s.sessions_mu);
  return s.sessions.HasActiveJoined(exclude_object, sid);
}
std::optional<uint64_t> SessionsActiveJoinedSid(uint32_t object) {
  State& s = St();
  std::lock_guard<std::mutex> lock(s.sessions_mu);
  return s.sessions.ActiveJoinedSid(object);
}
std::vector<uint64_t> SessionsLeaveJoinedExcept(uint32_t object, uint64_t keep_sid) {
  State& s = St();
  std::lock_guard<std::mutex> lock(s.sessions_mu);
  return s.sessions.LeaveJoinedExcept(object, keep_sid);
}
void SessionsMarkJoinedLeft(uint32_t exclude_object, uint64_t sid) {
  if (sid == 0) return;
  State& s = St();
  std::lock_guard<std::mutex> lock(s.sessions_mu);
  s.sessions.MarkJoinedLeft(exclude_object, sid);
}
void SessionsFinishHostCreate(uint32_t object, uint32_t ticket, uint64_t final_sid, uint64_t mark_left_sid) {
  State& s = St();
  std::lock_guard<std::mutex> lock(s.sessions_mu);
  s.sessions.FinishHostCreate(object, ticket, final_sid, mark_left_sid);
}
rpo::sessions::Route SessionsReport(uint32_t object, rpo::sessions::Kind kind) {
  State& s = St();
  std::lock_guard<std::mutex> lock(s.sessions_mu);
  return s.sessions.Report(object, kind);
}

// XSessionCreate (built-in answer session_create). The request's 0x1C bytes are read through a check. With the host
// bit (rp_session.h Hosts): the 8-byte nonce and the 60-byte session info are written only when both targets are
// writable guest memory (else X_E_INVALIDARG, nothing written), and the session is put into the store (I2: only the
// hosting copy writes sessions/<id>.txt) through the Putter: the answer never depends on the put (ruling R94; the
// reference too ignores its server's answer, fork: src/xenia/kernel/xsession.cc:222-223), and a failed put is put again
// by a later frame step (OnFrame). Without the host bit: X_E_SUCCESS,
// nothing written, nothing put (the game copied the result's info in itself, reading B6). The store is called with no
// stand-in lock held (R92). The look-around fix round (B1): before the put, every session of this copy the store lists
// (its record's host = the copy's index) is removed (Store::RemoveSessionsOfHost: removed=<n>), and after it the
// session this copy hosted before (State::hosted) is removed by its id (previous=). One line:
//   stand-in session_create: flags=0x<f> public=<n> private=<n> user=0x<n> host id=<16 hex> nonce=<16 hex> copy=<k>
//     contexts=<n> properties=<n> put=<ok|failed: <reason>> removed=<n> previous=<none|<16 hex> (removed|not there|
//     not removed: <reason>)> -> 0x<code>
//   stand-in session_create: flags=0x<f> public=<n> private=<n> user=0x<n> join: nothing written, nothing put -> 0x0
//   stand-in session_create: flags=.. public=.. private=.. user=.. -> 0x80070057 (<why>)
// Task 14, the kOnline branch of XSessionCreate (wiring, compiled by t14a, run first by Task 18). The request was begun
// at the call (LaterHook: rpo_live.h BeginGameCreate) and this is its completion on the frame step (t_held, Complete);
// rpo_live.h FinishGameCreate decides the result. A host's success writes the nonce and the info (the session id, the
// player's W3 XNADDR, rp_session.h InfoBytes kPlayer) when both targets are writable; otherwise the room just made is
// deleted again (Report) and the answer is X_E_INVALIDARG. A create that was not held (the inline route) is refused
// (R87: never success without the server). One line:
//   stand-in session_create: online <host|join> id=<16 hex> -> 0x<code>[ (<why>)]
//   stand-in session_create: online not held -> 0x80004005
// M1 session identity round (R298, rpo_sessions.h): a create that was not held and whose request has neither the host
// nor the matchmaking bit (the stats-only session, flags 0x4: the reset-box flow and Survival; design D5) is LOCAL:
// answered 0 here with no request to the server (as the offline proof answered a non-host create), and put in the
// session table again (the inline route, with no overlapped, never passed LaterHook). Any create that ends here with a
// code other than 0 drops the table entry its ticket made (a refused reply, "info or nonce not writable", "ticket
// unknown", an internal error). One line for a local create:
//   stand-in session_create: online local obj=@<8 hex> flags=0x<f> -> 0x0
uint32_t SessionCreateOnline(uint32_t buffer) {
  const uint32_t ticket = t_held;
  uint32_t code = rpo::live::kRefusedResult;
  std::string what = "not held", why;
  std::optional<session::CreateRequest> local;  // R298: a local create's request
  std::optional<rpo::live::CreateCall> call;
  uint32_t create_obj = 0;
  try {
    call = ticket ? rpo::live::GameCreate(ticket) : std::nullopt;
    if (buffer != 0 && Readable(buffer, session::kCreateRequestSize)) {
      create_obj = session::DecodeCreate(
                       std::span<const uint8_t, session::kCreateRequestSize>(Host(buffer), session::kCreateRequestSize))
                       .object;
    }
    if (call) {
      code = rpo::live::FinishGameCreate(ticket);  // first: the ticket is taken whatever follows
      what = std::string(call->host ? "host" : "join") + " id=" + session::IdText(call->sid);
      if (code == 0 && call->host) {
        session::CreateRequest c;
        bool ok = buffer != 0 && Readable(buffer, session::kCreateRequestSize);
        if (ok) {
          c = session::DecodeCreate(
              std::span<const uint8_t, session::kCreateRequestSize>(Host(buffer), session::kCreateRequestSize));
          ok = Mapped(c.info_ptr, session::kInfoSize, rex::memory::PageAccess::kReadWrite) &&
               Mapped(c.nonce_ptr, 8, rex::memory::PageAccess::kReadWrite);
        }
        if (!ok) {
          rpo::live::Report(rpo::wire::kTypeRoomDelete, call->sid);
          if (call->claim_orig_sid != 0) SessionsMarkJoinedLeft(create_obj, call->claim_orig_sid);
          code = session::kInvalidArg;
          why = "info or nonce not writable: the room is deleted again";
        } else {
          const std::array<uint8_t, 8> nonce = session::NonceBytes(call->nonce);
          const std::array<uint8_t, session::kInfoSize> info =
              session::InfoBytes(call->sid, int(rpo::live::Number()), session::HostForm::kPlayer);
          DOA4_RB_ANNOUNCE(Host(c.nonce_ptr), nonce.size());
          std::memcpy(Host(c.nonce_ptr), nonce.data(), nonce.size());
          DOA4_RB_ANNOUNCE(Host(c.info_ptr), info.size());
          std::memcpy(Host(c.info_ptr), info.data(), info.size());
          SessionsFinishHostCreate(c.object, ticket, call->sid, call->claim_orig_sid);
        }
      }
    } else if (ticket != 0) {
      what = "ticket unknown";
    } else if (buffer != 0 && Readable(buffer, session::kCreateRequestSize)) {  // R298: not held
      const session::CreateRequest c = session::DecodeCreate(
          std::span<const uint8_t, session::kCreateRequestSize>(Host(buffer), session::kCreateRequestSize));
      if (rpo::sessions::ShapeOf(c.flags) == rpo::sessions::Shape::kLocal) {
        SessionsPutLocal(c.object);
        local = c;
        code = session::kSuccess;
      }
    }
  } catch (...) {  // an allocation failure never leaves through the hook (R52 m2)
    code = session::kFail;
    why = "internal error";
    local.reset();
  }
  if (local) {
    rp::LogLine(fmt::format("stand-in session_create: online local obj=@{} flags={:#x} -> {:#x}", Hex8(local->object),
                            local->flags, code));
  } else {
    rp::LogLine(
        fmt::format("stand-in session_create: online {} -> {:#x}{}", what, code, why.empty() ? "" : " (" + why + ")"));
  }
  if (code != 0) {
    if (call && call->left_previous && call->claim_orig_sid != 0) {
      SessionsMarkJoinedLeft(create_obj, call->claim_orig_sid);
    }
    SessionsDropTicket(ticket);  // R298: no success for the game, no session entry
  }
  return code;
}

uint32_t SessionCreate(uint32_t buffer) {
  State& s = St();
  ThreadLine(g_create_answered, "session_create", "answered");
  if (g_online.load(std::memory_order_relaxed)) return SessionCreateOnline(buffer);  // Task 14 (wiring)
  session::CreateRequest c;
  uint32_t code = session::kInvalidArg;
  std::string why, detail;
  try {
    if (buffer == 0 || !Readable(buffer, session::kCreateRequestSize)) {
      why = "request @" + Hex8(buffer) + " not readable";
    } else {
      c = session::DecodeCreate(std::span<const uint8_t, session::kCreateRequestSize>(Host(buffer),
                                                                                    session::kCreateRequestSize));
      if (!session::Hosts(c.flags)) {
        code = session::kSuccess;
        detail = " join: nothing written, nothing put";
      } else if (!Mapped(c.info_ptr, session::kInfoSize, rex::memory::PageAccess::kReadWrite) ||
                 !Mapped(c.nonce_ptr, 8, rex::memory::PageAccess::kReadWrite)) {
        why = "info @" + Hex8(c.info_ptr) + " or nonce @" + Hex8(c.nonce_ptr) + " not writable";
      } else {
        session::Settings settings;
        std::optional<uint64_t> previous;  // B1: the session this copy hosted before this create
        {
          std::lock_guard<std::mutex> lock(s.mu);
          settings = s.settings;
          previous = s.hosted;
        }
        // The look-around fix round (B1): this copy's earlier hosted sessions are removed before the new one is put
        // (the store with neither State lock held, R92: both were released above and are not taken again until the
        // put is done); the answer never depends on the removals (neither store call throws, and their results only
        // reach the line)
        const int removed = s.store ? (AssertNotOnline(), s.store->RemoveSessionsOfHost(uint32_t(s.index))) : 0;
        // R94: the answer (code, nonce, info) never depends on the put; a failed put waits in the Putter and the
        // frame step puts it again (OnFrame)
        const session::HostCreateAnswer a =
            session::AnswerHostCreate(s.index, c, Random64(), Random64(), settings, *s.putter);
        // B1: the previous hosted id by its id, after the put (the Putter's waiting record, if any, is now the new
        // one, so a later frame step cannot write the previous record again; a file the listing above could not read
        // is removed too)
        std::string previous_text = "none";
        if (previous && *previous != a.id) {
          const meet::Removed r = s.store ? (AssertNotOnline(), s.store->RemoveSession(*previous))
                                          : meet::Removed{false, false, "no store"};
          previous_text = session::IdText(*previous) + (!r.ok      ? " (not removed: " + r.reason + ")"
                                                        : r.existed ? std::string(" (removed)")
                                                                    : std::string(" (not there)"));
        }
        DOA4_RB_ANNOUNCE(Host(c.nonce_ptr), a.nonce_bytes.size());
        std::memcpy(Host(c.nonce_ptr), a.nonce_bytes.data(), a.nonce_bytes.size());
        DOA4_RB_ANNOUNCE(Host(c.info_ptr), a.info.size());
        std::memcpy(Host(c.info_ptr), a.info.data(), a.info.size());
        {
          std::lock_guard<std::mutex> lock(s.mu);
          s.hosted = a.id;
        }
        code = a.code;
        detail = fmt::format(" host id={} nonce={} copy={} contexts={} properties={} put={} removed={} previous={}",
                             session::IdText(a.id), session::IdText(a.nonce), s.index, settings.contexts.size(),
                             settings.properties.size(),
                             a.put.ok ? std::string("ok") : "failed: " + a.put.reason + " (tried again later)", removed,
                             previous_text);
      }
    }
  } catch (...) {  // an allocation failure never leaves through the hook (R52 m2)
    code = session::kFail;
    why = "internal error";
  }
  rp::LogLine(fmt::format("stand-in session_create: flags={:#x} public={} private={} user={:#x}{} -> {:#x}{}", c.flags,
                          c.public_slots, c.private_slots, c.user_index, detail, code,
                          why.empty() ? "" : " (" + why + ")"));
  return code;
}

// XSessionSearch (built-in answer session_search). The request's 0x20 bytes are read through a check; the game's
// whole result buffer [results_ptr, results_ptr + results_size) must be writable guest memory before the store is
// read. The store's sessions (FindSessions with no filter: the game filters itself) are read back (rp_session.h
// FromRecord; an unreadable record is left out and named), the reply is built as the result only (BuildSearch: not the
// copy's own session, at most the count asked, only what fits), then the game's whole buffer is zeroed in place and the
// reply copied to its start (R52 m1, m2). An empty store is 0 results ("No games found" in the game; it searches again
// when the player does): the search does not expect a record, so it does not wait for one. One line, the same text
// for the same request and store (it folds):
//   stand-in session_search: results=<n> [<ids>] found=<n> own=<n> unreadable=<n>[ (<id>: <why>)] over=<n> no_room=<n>
//     max=<n> size=0x<size> at=@<8 hex> -> 0x<code>[ (<why>)]
// Task 14, the kOnline branch of XSessionSearch (wiring, compiled by t14a, run first by Task 18): the held search's
// completion (t_held). rpo_live.h FinishSearch first (it takes the ticket; its rooms are bounded and checked there);
// a refusal writes nothing and answers 0x80004005; otherwise the rooms are read back (rp_session.h FromRecord kPlayer),
// the reply built (BuildSearch kPlayer, the own check by player number) and written as on the proof's path. One line:
//   stand-in session_search: online results=<n> [<ids>] rooms=<n> unreadable=<n> max=<n> size=0x<size> at=@<8 hex>
//     -> 0x<code>[ (<why>)]
uint32_t SessionSearchOnline(uint32_t buffer) {
  const uint32_t ticket = t_held;
  session::SearchRequest r;
  session::SearchReply reply;
  uint32_t code = rpo::live::kRefusedResult;
  size_t rooms = 0, unreadable = 0;
  std::string why, ids;
  try {
    uint32_t finished = rpo::live::kRefusedResult;
    const std::vector<meet::Entry> entries =
        ticket ? rpo::live::FinishSearch(ticket, &finished) : std::vector<meet::Entry>{};
    rooms = entries.size();
    if (finished != 0) {
      why = ticket ? "refused or no answer" : "not held";
    } else if (buffer == 0 || !Readable(buffer, session::kSearchRequestSize)) {
      code = session::kInvalidArg;
      why = "request @" + Hex8(buffer) + " not readable";
    } else {
      r = session::DecodeSearch(
          std::span<const uint8_t, session::kSearchRequestSize>(Host(buffer), session::kSearchRequestSize));
      if (r.results_ptr == 0 || r.results_size < session::kHeaderSize ||
          !Mapped(r.results_ptr, r.results_size, rex::memory::PageAccess::kReadWrite)) {
        code = session::kInvalidArg;
        why = "result buffer not writable";
      } else {
        std::vector<session::Session> sessions;
        for (const meet::Entry& e : entries) {
          std::string w;
          if (std::optional<session::Session> one =
                  session::FromRecord(e.id, e.record, w, session::HostForm::kPlayer)) {
            sessions.push_back(std::move(*one));
          } else {
            ++unreadable;
          }
        }
        reply = session::BuildSearch(r, sessions, int(rpo::live::Number()), session::HostForm::kPlayer);
        code = reply.code;
        if (code == session::kSuccess) {
          DOA4_RB_ANNOUNCE(Host(r.results_ptr), r.results_size);
          std::memset(Host(r.results_ptr), 0, r.results_size);
          DOA4_RB_ANNOUNCE(Host(r.results_ptr), reply.bytes.size());
          std::memcpy(Host(r.results_ptr), reply.bytes.data(), reply.bytes.size());  // <= results_size bytes
        } else {
          why = "refused by the reply's checks";
        }
        for (uint64_t id : reply.ids) ids += (ids.empty() ? "" : ",") + session::IdText(id);
      }
    }
  } catch (...) {  // an allocation failure never leaves through the hook (R52 m2); nothing was written to the game
    code = session::kFail;
    why = "internal error";
  }
  rp::LogLine(fmt::format("stand-in session_search: online results={} [{}] rooms={} unreadable={} max={} size={:#x} "
                          "at=@{} -> {:#x}{}",
                          reply.ids.size(), ids, rooms, unreadable, r.num_results, r.results_size, Hex8(r.results_ptr),
                          code, why.empty() ? "" : " (" + why + ")"));
  return code;
}

uint32_t SessionSearch(uint32_t buffer) {
  State& s = St();
  ThreadLine(g_search_answered, "session_search", "answered");
  if (g_online.load(std::memory_order_relaxed)) return SessionSearchOnline(buffer);  // Task 14 (wiring)
  session::SearchRequest r;
  session::SearchReply reply;
  uint32_t code = session::kInvalidArg;
  size_t found = 0, unreadable = 0;
  uint32_t missed = 0;  // review m4: the store's sink lines during the listing
  std::string why, first_unreadable, ids;
  try {
    if (buffer == 0 || !Readable(buffer, session::kSearchRequestSize)) {
      why = "request @" + Hex8(buffer) + " not readable";
    } else {
      r = session::DecodeSearch(std::span<const uint8_t, session::kSearchRequestSize>(Host(buffer),
                                                                                    session::kSearchRequestSize));
      if (r.results_ptr == 0 || r.results_size < session::kHeaderSize ||
          !Mapped(r.results_ptr, r.results_size, rex::memory::PageAccess::kReadWrite)) {
        why = "result buffer not writable";
      } else {
        const uint32_t misses_before = t_meet_misses;
        const std::vector<meet::Entry> entries =
            s.store ? (AssertNotOnline(), s.store->FindSessions({})) : std::vector<meet::Entry>{};
        missed = t_meet_misses - misses_before;
        if (missed != 0 && t_may_retry) {
          // review m4 (R96): a file the listing could not read; ask again at a later frame step (rp_async.h Retry, at
          // most kMaxRetries times) before answering with what was read. Nothing is written to the game now.
          t_retry = true;
          rp::LogLine(fmt::format("stand-in session_search: the store's read missed {} file(s): asked again at a later "
                                  "frame (try {} of {})",
                                  missed, t_retries + 1, async::kMaxRetries));
          return session::kSuccess;
        }
        found = entries.size();
        std::vector<session::Session> sessions;
        for (const meet::Entry& e : entries) {
          std::string w;
          if (std::optional<session::Session> one = session::FromRecord(e.id, e.record, w)) {
            sessions.push_back(std::move(*one));
          } else {
            if (unreadable++ == 0) first_unreadable = " (" + session::IdText(e.id) + ": " + w + ")";
          }
        }
        reply = session::BuildSearch(r, sessions, s.index);
        code = reply.code;
        if (code == session::kSuccess) {
          DOA4_RB_ANNOUNCE(Host(r.results_ptr), r.results_size);
          std::memset(Host(r.results_ptr), 0, r.results_size);
          DOA4_RB_ANNOUNCE(Host(r.results_ptr), reply.bytes.size());
          std::memcpy(Host(r.results_ptr), reply.bytes.data(), reply.bytes.size());  // <= results_size bytes
        } else {
          why = "refused by the reply's checks";
        }
        for (uint64_t id : reply.ids) ids += (ids.empty() ? "" : ",") + session::IdText(id);
      }
    }
  } catch (...) {  // an allocation failure never leaves through the hook (R52 m2); nothing was written to the game
    code = session::kFail;
    why = "internal error";
  }
  rp::LogLine(fmt::format("stand-in session_search: results={} [{}] found={} own={} unreadable={}{} over={} no_room={} "
                          "max={} size={:#x} at=@{}{} -> {:#x}{}",
                          reply.ids.size(), ids, found, reply.own, unreadable, first_unreadable, reply.over_count,
                          reply.no_room, r.num_results, r.results_size, Hex8(r.results_ptr),
                          missed || t_retries ? fmt::format(" missed={} tries={}", missed, t_retries + 1) : "", code,
                          why.empty() ? "" : " (" + why + ")"));
  return code;
}

// XSessionSearchByID (0xFB / 0x000B001B; built-in answer session_search_by_id).
// DOA4 allocates exactly 180 bytes (0xB4) for the result buffer; BuildSearchById emits only compact contexts
// {3, 4, 5, 0x0000800A} and prop[0x10000001] (<= 160 B <= 180 B), omitting ctx[8] and rank props.
uint32_t SessionSearchById(uint32_t buffer) {
  session::SearchByIdRequest r;
  session::SearchReply reply;
  uint32_t code = session::kInvalidArg;
  std::string why;
  bool found_room = false;
  try {
    if (buffer == 0 || !Readable(buffer, session::kSearchByIdRequestSize)) {
      why = "request @" + Hex8(buffer) + " not readable";
    } else {
      r = session::DecodeSearchById(std::span<const uint8_t, session::kSearchByIdRequestSize>(
          Host(buffer), session::kSearchByIdRequestSize));
      if (r.results_ptr == 0 || r.results_size < session::kHeaderSize ||
          !Mapped(r.results_ptr, r.results_size, rex::memory::PageAccess::kReadWrite)) {
        why = "result buffer not writable";
      } else {
        std::optional<session::Session> sess;
        if (g_online.load(std::memory_order_relaxed)) {
          rpo::wire::RoomEntry entry;
          if (rpo::live::PeekPendingInviteRoom(r.sid, &entry)) {
            found_room = true;
            if (std::optional<meet::Record> rec = rpo::wire::DecodeRecord(entry.record)) {
              std::string w;
              if (rpo::live::RecordFollowsMeetRules(*rec)) {
                sess = session::FromRecord(r.sid, *rec, w, session::HostForm::kPlayer);
                if (sess && sess->host == int(entry.host_number)) {
                  const uint32_t pub_cap = sess->open_public + sess->filled_public;
                  const uint32_t priv_cap = sess->open_private + sess->filled_private;
                  const bool has_live_slots =
                      (uint64_t(pub_cap) + priv_cap) > 0 &&
                      (uint64_t(sess->filled_public) + sess->filled_private) == uint64_t(entry.filled);
                  if (!has_live_slots) {
                    const uint32_t filled_pub = std::min<uint32_t>(entry.filled, pub_cap);
                    const uint32_t filled_priv =
                        std::min<uint32_t>(uint32_t(entry.filled) - filled_pub, priv_cap);
                    sess->filled_public = filled_pub;
                    sess->open_public = pub_cap - filled_pub;
                    sess->filled_private = filled_priv;
                    sess->open_private = priv_cap - filled_priv;
                  }
                } else {
                  why = sess ? "host mismatch" : ("unreadable record: " + w);
                  sess.reset();
                }
              } else {
                why = "record breaks meet rules";
              }
            } else {
              why = "record decode failed";
            }
          }
        }
        reply = session::BuildSearchById(r, sess, session::HostForm::kPlayer);
        code = reply.code;
        if (code == session::kSuccess) {
          DOA4_RB_ANNOUNCE(Host(r.results_ptr), r.results_size);
          std::memset(Host(r.results_ptr), 0, r.results_size);
          DOA4_RB_ANNOUNCE(Host(r.results_ptr), reply.bytes.size());
          std::memcpy(Host(r.results_ptr), reply.bytes.data(), reply.bytes.size());
        } else {
          why = "refused by the reply's checks";
        }
      }
    }
  } catch (...) {
    code = session::kFail;
    why = "internal error";
  }
  rp::LogLine(fmt::format("stand-in session_search_by_id: sid={} found={} results={} bytes={} size={:#x} at=@{} -> "
                          "{:#x}{}",
                          session::IdText(r.sid), found_room ? 1 : 0, reply.ids.size(), reply.bytes.size(),
                          r.results_size, Hex8(r.results_ptr), code, why.empty() ? "" : " (" + why + ")"));
  return code;
}

// XInviteGetAcceptedInfo (0xFC / 0x00058023; built-in answer invite_accepted_info).
// Called via XMsgInProcessCall(0xFC, 0x00058023, r5=task_ptr, r6=args_ptr), where r6 (`length`) is a guest pointer
// to a 516-byte XMARSHAL_ARGS struct: +12 = user_index_ptr, +28 = pInviteInfo (84 B), +512 = arg_count (>= 2).
uint32_t InviteAcceptedInfo(uint32_t args_ptr) {
  uint32_t code = session::kFail;  // 0x80004005 (E_FAIL)
  std::string why;
  uint32_t user_index = 0;
  uint32_t p_invite_info = 0;
  if (!g_online.load(std::memory_order_relaxed)) {
    why = "not online";
  } else if (args_ptr == 0 || !Readable(args_ptr, kMarshalArgsSize)) {
    why = "args @" + Hex8(args_ptr) + " not readable";
  } else {
    const uint32_t arg_count = rex::memory::load_and_swap<uint32_t>(Host(args_ptr + 512));
    const uint32_t user_index_ptr = rex::memory::load_and_swap<uint32_t>(Host(args_ptr + 12));
    p_invite_info = rex::memory::load_and_swap<uint32_t>(Host(args_ptr + 28));
    if (arg_count < 2) {
      why = fmt::format("arg_count={} < 2", arg_count);
    } else if (user_index_ptr == 0 || !Readable(user_index_ptr, 4)) {
      why = "user_index @" + Hex8(user_index_ptr) + " not readable";
    } else if (p_invite_info == 0 ||
               !Mapped(p_invite_info, uint32_t(rpo::friends::kXInviteInfoSize),
                       rex::memory::PageAccess::kReadWrite)) {
      why = "pInviteInfo @" + Hex8(p_invite_info) + " not writable";
    } else {
      user_index = rex::memory::load_and_swap<uint32_t>(Host(user_index_ptr));
      std::array<uint8_t, rpo::friends::kXInviteInfoSize> info{};
      if (!rpo::live::TakePendingInviteInfo(&info)) {
        why = "no pending invite";
      } else {
        DOA4_RB_ANNOUNCE(Host(p_invite_info), info.size());
        std::memcpy(Host(p_invite_info), info.data(), info.size());
        code = session::kSuccess;
      }
    }
  }
  rp::LogLine(fmt::format("stand-in invite_accepted_info: user={} args=@{} out=@{} -> {:#x}{}", user_index,
                          Hex8(args_ptr), Hex8(p_invite_info), code, why.empty() ? "" : " (" + why + ")"));
  return code;
}

std::optional<uint32_t> XmsgHook(uint32_t app, uint32_t message, uint32_t buffer, uint32_t length) {
  State& s = St();
  // Task 14, the kOnline branch (wiring, compiled by t14a, run first by Task 18): XSessionDelete, leave, start and end
  // are reported to the server (rpo_live.h Report, fire and forget); the SDK answers them as before (no value here), on
  // both XMsg routes (the SDK's dispatch asks this hook for either). M1 session identity round (R298): each goes to the
  // sid of ITS session, found by the session object in the buffer's first big-endian word (rpo_sessions.h Report; 0
  // when the buffer is null or not readable: unknown), never to the current room as such. A LOCAL session, a room left
  // before a host create, or an object the table does not hold is not reported; one line:
  //   stand-in session: <delete|leave|start|end> obj=@<8 hex> not reported (<local|left before a create|unknown
  //     session>)
  if (g_online.load(std::memory_order_relaxed) && app == session::kApp) {
    if (const std::optional<uint8_t> type = rpo::live::ReportTypeFor(message)) {
      const uint32_t object = buffer != 0 ? Read32(buffer).value_or(0) : 0;
      const rpo::sessions::Kind kind = *type == rpo::wire::kTypeRoomDelete  ? rpo::sessions::Kind::kDelete
                                       : *type == rpo::wire::kTypeRoomLeave ? rpo::sessions::Kind::kLeave
                                                                            : rpo::sessions::Kind::kOther;
      bool skip_report = false;
      if (*type == rpo::wire::kTypeRoomLeave) {
        const std::optional<std::vector<uint64_t>> xuids = ReadLeaveXuids(buffer);
        const uint64_t self_xuid = rpo::live::Xuid();
        const rpo::sessions::LeaveWho who = rpo::sessions::ClassifyLeave(xuids, self_xuid);
        std::string xuid_list;
        if (xuids) {
          for (size_t i = 0; i < xuids->size(); ++i) {
            if (i != 0) xuid_list += ',';
            xuid_list += Hex16((*xuids)[i]);
          }
        }
        rp::LogLine(fmt::format("stand-in session: leave obj=@{} who={} self={} xuids=[{}]", Hex8(object),
                                rpo::sessions::LeaveWhoName(who), Hex16(self_xuid), xuid_list));
        if (who == rpo::sessions::LeaveWho::kRemote) {
          skip_report = true;
        } else if (const std::optional<uint64_t> joined_sid = SessionsActiveJoinedSid(object);
                   joined_sid && rpo::live::ClaimingSid(*joined_sid)) {
          // Host migration: DOA4 queues XSessionLeaveRemote(self) on the old joined handle in the same frame as
          // XSessionCreate(HOST). Suppress it without marking the old entry left so that if the claim is cancelled
          // before finishing, XSessionDelete(old_obj) still cleans up the room; on claim/fallback completion
          // SessionsFinishHostCreate marks the old entry left.
          skip_report = true;
          rp::LogLine(fmt::format("stand-in session: leave obj=@{} suppressed (claim in flight for {})", Hex8(object),
                                  session::IdText(*joined_sid)));
        }
      }
      if (!skip_report) {
        const rpo::sessions::Route route = SessionsReport(object, kind);
        if (route.what == rpo::sessions::What::kPost) {
          rpo::live::Report(*type, route.sid);
        } else {
          const char* name = *type == rpo::wire::kTypeRoomDelete  ? "delete"
                             : *type == rpo::wire::kTypeRoomLeave ? "leave"
                             : *type == rpo::wire::kTypeRoomStart ? "start"
                                                                  : "end";
          const char* why = route.what == rpo::sessions::What::kLocal  ? "local"
                            : route.what == rpo::sessions::What::kLeft ? "left before a create"
                                                                       : "unknown session";
          rp::LogLine(fmt::format("stand-in session: {} obj=@{} not reported ({})", name, Hex8(object), why));
        }
      }
    }
  }
  if (app == session::kApp) {  // Task 7 round 3b
    if (message == session::kSetContext && !s.answers.Skipped("session_context")) return SessionContext(buffer);
    if (message == session::kSetProperty && !s.answers.Skipped("session_property")) return SessionProperty(buffer);
    if (message == session::kCreate && !s.answers.Skipped("session_create")) return SessionCreate(buffer);
    if (message == session::kSearch && !s.answers.Skipped("session_search")) return SessionSearch(buffer);
    if (message == session::kSearchById && !s.answers.Skipped("session_search_by_id")) {
      return SessionSearchById(buffer);
    }
  }
  if (app == stats::kApp && message == stats::kMessage) {
    if (const std::optional<stats::Shape> shape =
            stats::ShapeFor(s.answers.Skipped("stats_read"), s.answers.Skipped("stats_rows"))) {
      return StatsRead(buffer, *shape);
    }
  }
  // Task 11: the stats write and flush (rp_stats.h), each with its own skip
  if (app == stats::kApp && message == stats::kWriteMessage && !s.answers.Skipped("stats_write")) {
    return StatsWrite(buffer);
  }
  if (app == stats::kApp && message == stats::kFlushMessage && !s.answers.Skipped("stats_flush")) {
    return StatsFlush(buffer);
  }
  if (app == storage::kApp && message == storage::kBuildPath && !s.answers.Skipped("storage_path")) {
    return StoragePath(buffer);
  }
  if (app == storage::kApp && message == storage::kEnumerate && !s.answers.Skipped("storage_enum")) {
    return StorageEnum(buffer);
  }
  // the look-around fix round: XStringVerify (DOA4's schema index 0x0D = ordinal 0x0801; see LR1)
  if (app == verify::kApp && message == verify::kMessage && !s.answers.Skipped("string_verify")) {
    return StringVerify(buffer);
  }
  // XInviteGetAcceptedInfo (0xFC / 0x00058023): XMsgInProcessCall passes XMARSHAL_ARGS* in r6 (`length`)
  if (app == kFileXmsgAppXlivebase && message == kInviteAcceptedInfoMsg &&
      !s.answers.Skipped("invite_accepted_info")) {
    return InviteAcceptedInfo(length);
  }
  if (const auto it = s.answers.xmsg.find({app, message}); it != s.answers.xmsg.end()) return it->second;
  // XLIVEBASE 0x0005800E (XUserMuteListQuery, sub_82965258):
  //   arg1 (buffer) = { be<u32> user_index, u32 pad, be<u64> remote_xuid, be<u32> out_result }
  //   arg2 (length) = guest pointer to BOOL pfOnMuteList
  // sub_82965258 initializes out_result=0 and returns out_result (ignoring XMsgInProcessCall's
  // return value). Always write 0 (FALSE, not muted) to *pfOnMuteList and 0 (ERROR_SUCCESS) to
  // out_result so lobby chat send/receive (sub_8242DCE0 / sub_8242DE80) never read uninitialized
  // stack garbage and treat remote players as muted.
  if (app == kFileXmsgAppXlivebase && message == 0x0005800Eu) {
    if (length != 0 && Mapped(length, 4, rex::memory::PageAccess::kReadWrite)) {
      rex::memory::store_and_swap<uint32_t>(Host(length), 0u);
    }
    if (buffer != 0 && buffer <= 0xFFFFFFECu &&
        Mapped(buffer + 16, 4, rex::memory::PageAccess::kReadWrite)) {
      rex::memory::store_and_swap<uint32_t>(Host(buffer + 16), 0u);
    }
    return 0u;
  }
  return std::nullopt;
}

// Task 14 (wiring, compiled by t14a, run first by Task 18): the server request of a held create or search, at the call,
// from the request's copy (`copy`, LaterHook): rpo_live.h BeginSearch, or BeginGameCreate with the create's 28 bytes,
// the sid of the info a joiner's game filled in (its 8 bytes big-endian, read through a check) and this copy's
// settings. A host's create whose info or nonce is not writable is not begun (no room is made that the game cannot be
// told about). 0: nothing was begun. M1 session identity round (R298, design D3): a HOST create first posts the ROOM_LEAVE
// of every room this player joined and has not left (rpo_sessions.h LeaveJoinedBefore, the table's lock released
// before the posts), so the server sees each leave before the ROOM_CREATE (one FIFO: rpo_client.cpp Post and Submit)
// and does not refuse it in_room; one line each:
//   stand-in session: left <16 hex> before a host create
// A create begun (ticket not 0) is put in the session table as a ROOM with its sid and ticket.
uint32_t OnlineBegin(uint32_t message, uint32_t copy) {
  if (message == session::kSearch) return rpo::live::BeginSearch();
  if (copy == 0 || !Readable(copy, session::kCreateRequestSize)) return 0;
  const session::CreateRequest c =
      session::DecodeCreate(std::span<const uint8_t, session::kCreateRequestSize>(Host(copy), session::kCreateRequestSize));
  std::optional<uint64_t> joined;
  if (!session::Hosts(c.flags)) {
    if (c.info_ptr != 0 && Readable(c.info_ptr, 8)) joined = rex::memory::load_and_swap<uint64_t>(Host(c.info_ptr));
  } else if (!Mapped(c.info_ptr, session::kInfoSize, rex::memory::PageAccess::kReadWrite) ||
             !Mapped(c.nonce_ptr, 8, rex::memory::PageAccess::kReadWrite)) {
    return 0;
  }
  session::Settings settings;
  {
    State& s = St();
    std::lock_guard<std::mutex> lock(s.mu);
    settings = s.settings;
  }
  const bool host = rpo::sessions::ShapeOf(c.flags) == rpo::sessions::Shape::kHost;  // R298
  std::optional<uint64_t> claim_sid;
  if (host) {
    const uint64_t cur = rpo::live::CurrentSid();
    if (cur != 0 && !rpo::live::Hosting() && SessionsHasActiveJoined(c.object, cur)) {
      claim_sid = cur;
      for (const uint64_t sid : SessionsLeaveJoinedExcept(c.object, cur)) {
        rpo::live::Report(rpo::wire::kTypeRoomLeave, sid);
        rp::LogLine(fmt::format("stand-in session: left {} before a host create", session::IdText(sid)));
      }
      rp::LogLine(fmt::format("stand-in session: claiming {} for host migration", session::IdText(*claim_sid)));
    } else {
      for (const uint64_t sid : SessionsLeaveJoinedBefore(c.object)) {
        rpo::live::Report(rpo::wire::kTypeRoomLeave, sid);
        rp::LogLine(fmt::format("stand-in session: left {} before a host create", session::IdText(sid)));
      }
    }
  }
  const rpo::live::CreateCall call =
      rpo::live::BeginGameCreate(c, joined, settings, Random64(), Random64(), claim_sid);
  if (call.ticket != 0) SessionsPutRoom(c.object, call.sid, host, call.ticket);  // R298
  return call.ticket;
}

// ---- round 4: answered asynchronous messages completed later (rp_async.h) ----

void FreeCopy(uint32_t copy) {
  auto* space = doa4::sdk::GuestSpace();
  if (copy != 0 && space) space->SystemHeapFree(copy);
}

// Diagnostics: the state the stats reader's machine is in, for a completion line: " stats_state=.. mgr+16=..
// storage=.." ("?" for a word that fails the check). Built only under DOA4_RP_DIAG=1.
std::string MachineDetail() {
  if (!g_diag.load(std::memory_order_relaxed)) return {};
  auto hex = [](std::optional<uint32_t> v) { return v ? fmt::format("{:#x}", *v) : std::string("?"); };
  std::string why;
  const std::optional<uint32_t> obj = Read32(kStorageObjSlot);
  const std::optional<uint32_t> storage = obj && *obj ? Read32(*obj) : std::nullopt;
  return fmt::format(" stats_state={} mgr+16={} storage={}", hex(Read32(kStatsBlock)), hex(ManagerWord(16, why)),
                     hex(storage));
}

// Round 3a (review F4, test gap b): the bytes of the request each built-in application message answer reads from its
// buffer (stats_read the 0x1C request, storage_path the 0x28 request, storage_enum and string_verify the task pointer,
// its first word);
// 0 for a result-only answer of the answers file, which reads nothing. The deferred route copies no shorter request
// (rp_async.h CopySize), so no answer reads past its copy. The assertions tie XmsgHook's own constants to kBuiltIns'
// app and message fields, so a drift in either is a compile error.
constexpr uint32_t RequestBytes(uint32_t app, uint32_t message) {
  if (app == stats::kApp && message == stats::kMessage) return stats::kRequestSize;
  if (app == storage::kApp && message == storage::kBuildPath) return storage::kBuildRequestSize;
  if (app == storage::kApp && message == storage::kEnumerate) return 4;
  // Task 7 round 3b (round 3a's F4: every newly answered message adds its request size)
  if (app == session::kApp && message == session::kSetContext) return session::kContextRequestSize;
  if (app == session::kApp && message == session::kSetProperty) return session::kPropertyRequestSize;
  if (app == session::kApp && message == session::kCreate) return session::kCreateRequestSize;
  if (app == session::kApp && message == session::kSearch) return session::kSearchRequestSize;
  if (app == session::kApp && message == session::kSearchById) return session::kSearchByIdRequestSize;
  // Task 11: XGI_STATS_WRITE for both (the arrays it points to are read from guest memory by the answer)
  if (app == stats::kApp && message == stats::kWriteMessage) return stats::kWriteRequestSize;
  if (app == stats::kApp && message == stats::kFlushMessage) return stats::kWriteRequestSize;
  // the look-around fix round: XStringVerify reads the task pointer, its first word, as storage_enum does
  if (app == verify::kApp && message == verify::kMessage) return 4;
  if (app == kFileXmsgAppXlivebase && message == kInviteAcceptedInfoMsg) return 4;
  return 0;
}
// True when kBuiltIns holds the answer `name` and it answers app:message.
constexpr bool BuiltInAnswers(std::string_view name, uint32_t app, uint32_t message) {
  for (const BuiltIn& b : kBuiltIns) {
    if (b.name == name) return b.app == app && b.message == message;
  }
  return false;
}
static_assert(BuiltInAnswers("stats_read", stats::kApp, stats::kMessage));
static_assert(BuiltInAnswers("storage_path", storage::kApp, storage::kBuildPath));
static_assert(BuiltInAnswers("storage_enum", storage::kApp, storage::kEnumerate));
static_assert(BuiltInAnswers("session_context", session::kApp, session::kSetContext));
static_assert(BuiltInAnswers("session_property", session::kApp, session::kSetProperty));
static_assert(BuiltInAnswers("session_create", session::kApp, session::kCreate));
static_assert(BuiltInAnswers("session_search", session::kApp, session::kSearch));
static_assert(BuiltInAnswers("session_search_by_id", session::kApp, session::kSearchById));
static_assert(BuiltInAnswers("invite_accepted_info", 0xFC, 0x00058023));
static_assert(BuiltInAnswers("stats_write", stats::kApp, stats::kWriteMessage));
static_assert(BuiltInAnswers("stats_flush", stats::kApp, stats::kFlushMessage));
static_assert(BuiltInAnswers("string_verify", 0xFC, 0x0005000D) &&
              BuiltInAnswers("string_verify", verify::kApp, verify::kMessage));
static_assert(RequestBytes(0xFC, 0x0005000D) == 4 && RequestBytes(0xFC, 0x0005000C) == 0 &&
              RequestBytes(0xFC, 0x0005000E) == 0 && RequestBytes(0xFC, 0x00058023) == 4);
static_assert(RequestBytes(0xFB, 0x000B0021) == 0x1C && RequestBytes(0xFC, 0x00058035) == 0x28 &&
                  RequestBytes(0xFC, 0x0005000A) == 4 && RequestBytes(0xFB, 0x000B0022) == 0 &&
                  RequestBytes(0xFB, 0x000B0006) == 0x18 && RequestBytes(0xFB, 0x000B0007) == 0x20 &&
                  RequestBytes(0xFB, 0x000B0010) == 0x1C && RequestBytes(0xFB, 0x000B0016) == 0x20 &&
                  RequestBytes(0xFB, 0x000B001B) == 0x14 &&
                  RequestBytes(0xFB, 0x000B0012) == 0 && RequestBytes(0xFB, 0x000B0025) == 0x18 &&
                  RequestBytes(0xFB, 0x000B0026) == 0x18 && RequestBytes(0xFB, 0x000B0024) == 0,
              "the request sizes of rp_async.h CopySize's need (XGI structures: fork src/xenia/kernel/xam/apps/"
              "xgi_app.cc:69-85, src/xenia/kernel/xnet.h:1492-1503, :1580-1589 and :1591-1597)");
static_assert(session::kSearchRequestSize <= async::kMaxCopy && session::kCreateRequestSize <= async::kMaxCopy &&
              session::kSearchByIdRequestSize <= async::kMaxCopy);
static_assert([] {
  int answered = 0;  // every built-in answer of an application message has its request size here
  for (const BuiltIn& b : kBuiltIns) {
    if (b.app == 0 && b.message == 0) continue;
    if (RequestBytes(b.app, b.message) == 0) return false;
    ++answered;
  }
  return answered == 12;  // + session_search_by_id, invite_accepted_info
}());

// Round 3a (review F3): the pending mark the SDK makes before it asks xmsg_later (result 997, the event reset), made
// again with the request taken under the overlapped lock. A completion of an older request on the same overlapped
// that landed between the SDK's mark and the take (another thread finishing it) is then overwritten before the start
// call returns, so the newer request is never seen completed with the older one's result. The SDK set the context
// (the calling thread) and nothing since writes it.
void MarkPending(uint32_t overlapped) {
  auto* rt = doa4::sdk::Runtime();
  if (!rt || !rt->IsLoaded() || !Mapped(overlapped, kOverlappedSize, rex::memory::PageAccess::kReadWrite)) return;
  uint8_t* p = Host(overlapped);
  rex::kernel::XOverlappedSetResult(p, async::kPending);
  if (const uint32_t event = rex::kernel::XOverlappedGetEvent(p)) {
    if (auto ev = rt->GetObjectTable().Get<rex::kernel::IGuestEvent>(event)) ev->Reset();
  }
}

// xmsg_later: XMsgStartIORequest(Ex) with an overlapped, on the calling guest thread. The SDK has marked the
// overlapped pending before it asks (round 3a, review F2: sdk-rp xam_msg.cpp), so the frame step can complete the
// request at any moment after the take. A message the stand-in answers (rp_answers.h AnswersMessage) is taken: its
// buffer copied (rp_async.h CopySize with the answer's RequestBytes, checked readable), the request queued and the
// overlapped marked pending again under the overlapped lock; 997 (pending), or X_E_FAIL when the queue is full (the SDK
// then completes it at once). Any other message: no value, the SDK's own path.
//   stand-in async refused: <app>:<message> @<overlapped> <n> pending -> 0x80004005
//   stand-in async: <app>:<message> @<overlapped> started again while pending; the earlier <app>:<message> is dropped
//   stand-in async: <app>:<message> @<overlapped> started again while its answer runs; the earlier <app>:<message> is
//     not completed
//   stand-in async: <app>:<message> @<overlapped> length 0x<n> is shorter than the request (0x<need>): no copy, the
//     answer refuses it
std::optional<uint32_t> LaterHook(uint32_t app, uint32_t message, uint32_t overlapped, uint32_t buffer,
                                  uint32_t length) {
  State& s = St();
  if (!AnswersMessage(s.answers, app, message)) {
    // Task 7 round 3b (review M-b of round 3a, R94): a start the stand-in does not take supersedes an answered request
    // still held for the overlapped, decided under the overlapped lock as on the answered branch (Add): a pending one is
    // dropped and its copy freed once, a running one finishes without writing (Finish: kSuperseded; the frame step frees
    // its copy). The SDK then dispatches the message and completes the overlapped itself.
    std::optional<async::Request> dropped;
    async::Superseded superseded;
    {
      std::lock_guard<std::mutex> olock(s.overlapped_mu);
      std::lock_guard<std::mutex> lock(s.mu);
      superseded = s.pending.Supersede(overlapped, &dropped);
    }
    if (superseded == async::Superseded::kDropped && dropped) {
      FreeDroppedTask(*dropped);
      FreeCopy(dropped->copy);
      if (dropped->held != 0) rpo::live::Abandon(dropped->held);  // Task 14 (wiring): its ticket is Taken until done
      SessionsDropTicket(dropped->held);                           // R298: superseded, never told success
      rp::LogLine(fmt::format("stand-in async: {:X}:{:08X} @{} (not answered) started while {:X}:{:08X} was pending; "
                              "the earlier is dropped",
                              app, message, Hex8(overlapped), dropped->app, dropped->message));
    } else if (superseded == async::Superseded::kRunning) {
      rp::LogLine(fmt::format("stand-in async: {:X}:{:08X} @{} (not answered) started while an answer runs; the earlier "
                              "request is not completed",
                              app, message, Hex8(overlapped)));
    }
    return std::nullopt;
  }
  // Task 7 round 3b (R88 (1)): the thread that starts each newly answered asynchronous message, once per run (--diag)
  if (app == session::kApp && message == session::kCreate) ThreadLine(g_create_started, "FB:000B0010", "started");
  if (app == session::kApp && message == session::kSearch) ThreadLine(g_search_started, "FB:000B0016", "started");
  async::Request r;
  r.overlapped = overlapped;
  r.app = app;
  r.message = message;
  r.buffer = buffer;
  r.length = length;
  r.call_frame = doa4::intro_skip::Frames();
  r.delay = s.timing.delay;
  const uint32_t need = RequestBytes(app, message);
  if (const std::optional<uint32_t> n = async::CopySize(buffer, length, need); n && Readable(buffer, *n)) {
    auto* space = doa4::sdk::GuestSpace();
    const uint32_t copy = space ? space->SystemHeapAlloc(*n) : 0;
    if (copy != 0) {
      DOA4_RB_ANNOUNCE(Host(copy), *n);
      std::memcpy(Host(copy), Host(buffer), *n);
      r.copy = copy;
    }
  } else if (buffer != 0 && length != 0 && length < need) {
    rp::LogLine(fmt::format("stand-in async: {:X}:{:08X} @{} length {:#x} is shorter than the request ({:#x}): no copy, "
                            "the answer refuses it",
                            app, message, Hex8(overlapped), length, need));
  }
  // Task 14 (wiring, compiled by t14a, run first by Task 18): under online a create or a search is HELD: begun now
  // through the server (rpo_live.h), with no lock of the stand-in held, and completed by the frame step when its reply
  // is in or at HeldUntil (rp_async.h TakeDue with rpo::live::Ready). No ticket: refused now (R87, R91).
  //   stand-in async refused: FB:<message> @<overlapped> online: no request to the server -> 0x80004005
  // M1 session identity round (R298): a create whose copy decodes to neither the host nor the matchmaking bit (the
  // stats-only session) is LOCAL: put in the session table, NOT held and not begun (no request to the server), and
  // queued like any unheld request (due by its frame, rp_async.h TakeDue), so SessionCreateOnline answers it 0 after the
  // usual delay. A null or unreadable copy goes on to OnlineBegin as before, which refuses it.
  bool local = false;
  if (g_online.load(std::memory_order_relaxed) && app == session::kApp && message == session::kCreate && r.copy != 0 &&
      Readable(r.copy, session::kCreateRequestSize)) {
    const session::CreateRequest c = session::DecodeCreate(
        std::span<const uint8_t, session::kCreateRequestSize>(Host(r.copy), session::kCreateRequestSize));
    if (rpo::sessions::ShapeOf(c.flags) == rpo::sessions::Shape::kLocal) {
      SessionsPutLocal(c.object);
      local = true;
    }
  }
  if (g_online.load(std::memory_order_relaxed) && app == session::kApp &&
      (message == session::kCreate || message == session::kSearch) && !local) {
    r.held = OnlineBegin(message, r.copy);
    if (r.held == 0) {
      FreeCopy(r.copy);
      rp::LogLine(fmt::format("stand-in async refused: {:X}:{:08X} @{} online: no request to the server -> {:#x}", app,
                              message, Hex8(overlapped), async::kRefused));
      return async::kRefused;
    }
    r.held_until_ms = rpo::live::HeldUntil(r.held);
  }
  std::optional<async::Request> dropped;
  async::Added added;
  size_t size;
  {
    std::lock_guard<std::mutex> olock(s.overlapped_mu);
    {
      std::lock_guard<std::mutex> lock(s.mu);
      added = s.pending.Add(r, &dropped);
      size = s.pending.Size();
    }
    if (added != async::Added::kRefused) MarkPending(overlapped);
  }
  if (added == async::Added::kRefused) {
    FreeDroppedTask(r);
    FreeCopy(r.copy);
    if (r.held != 0) rpo::live::Abandon(r.held);  // Task 14 (wiring)
    SessionsDropTicket(r.held);                   // R298: refused by the full queue
    rp::LogLine(fmt::format("stand-in async refused: {:X}:{:08X} @{} {} pending -> {:#x}", app, message,
                            Hex8(overlapped), size, async::kRefused));
    return async::kRefused;
  }
  if (added == async::Added::kReplaced && dropped) {
    FreeDroppedTask(*dropped);
    FreeCopy(dropped->copy);
    if (dropped->held != 0) rpo::live::Abandon(dropped->held);  // Task 14 (wiring)
    SessionsDropTicket(dropped->held);                           // R298: replaced, never told success
    rp::LogLine(fmt::format("stand-in async: {:X}:{:08X} @{} started again while pending; the earlier {:X}:{:08X} is "
                            "dropped",
                            app, message, Hex8(overlapped), dropped->app, dropped->message));
  }
  if (added == async::Added::kSuperseded) {  // its copy stays with the frame step, which frees it
    rp::LogLine(fmt::format("stand-in async: {:X}:{:08X} @{} started again while its answer runs; the earlier request "
                            "is not completed",
                            app, message, Hex8(overlapped)));
  }
  return async::kPending;
}

// One taken request, on the frame step's thread: the answer runs on the copy with no lock held (its checks and writes
// as on the inline route); then, under the overlapped lock, the queue says what to do (rp_async.h Finish): complete
// the overlapped with rp_async.h CompletionFor, complete it as cancelled (a cancel came while the answer ran), or
// nothing (a newer request on the overlapped took its place). An overlapped that is no longer writable guest memory is
// not completed (logged). One line, the same text for the same request and timing (so a repeated request folds):
//   stand-in async done: <app>:<message> @<overlapped> +<frames since the call> frames -> 0x<code>[ (<why>)][ <diag>]
void Complete(const async::Request& r, uint32_t frame) {
  State& s = St();
  // Review m4 (R96): the search may ask again (rp_async.h Retry) while its retries are below kMaxRetries; the
  // look-around fix round (B4): so may the stats read (StatsRead asks only when the store reported "unreadable: retry")
  // Task 14 (R81, R83 (b); wiring): a held request never asks again (rpo_live.h MayAskAgain), so it never reaches Retry:
  // its answer (FinishGameCreate / FinishSearch through t_held) decides it, once
  t_may_retry = rpo::live::MayAskAgain(r, (r.app == session::kApp && r.message == session::kSearch) ||
                                              (r.app == stats::kApp && r.message == stats::kMessage));
  t_retries = r.retries;
  t_retry = false;
  t_call_frame = r.call_frame;  // Task 11: the stats write's and flush's "started=" (StartedFrame)
  t_held = r.held;              // Task 14 (wiring): the ticket the online answers finish
  uint32_t code = XmsgHook(r.app, r.message, r.copy, r.length).value_or(async::kRefused);
  t_held = 0;
  t_call_frame.reset();
  const bool again = t_retry;
  t_may_retry = t_retry = false;
  t_retries = 0;
  std::string why;
  if (again) {
    // in place of Finish: pending again (its copy kept), or, if a cancel or a newer start came while it ran, as Finish
    //   stand-in async again: <app>:<message> @<overlapped> +<n> frames: asked again in 1 frame (retry <k> of 3)
    async::Retried retried;
    {
      std::lock_guard<std::mutex> olock(s.overlapped_mu);
      {
        std::lock_guard<std::mutex> lock(s.mu);
        retried = s.pending.Retry(r, frame);
      }
      if (retried == async::Retried::kCancelled) {
        const async::Completion c = async::CancelledCompletion();
        if (CompleteOverlapped(r.overlapped, c.result, c.extended, c.length)) {
          s.delivered.Note(r.app, r.message, r.overlapped, c);
        }
      }
    }
    if (retried == async::Retried::kRequeued) {
      rp::LogLine(fmt::format("stand-in async again: {:X}:{:08X} @{} +{} frames: asked again in {} frame (retry {} of {})",
                              r.app, r.message, Hex8(r.overlapped), frame - r.call_frame, async::kRetryDelay,
                              r.retries + 1, async::kMaxRetries));
      return;
    }
    FreeCopy(r.copy);
    rp::LogLine(fmt::format("stand-in async done: {:X}:{:08X} @{} +{} frames -> {}", r.app, r.message, Hex8(r.overlapped),
                            frame - r.call_frame,
                            retried == async::Retried::kCancelled
                                ? fmt::format("{:#x} (cancelled while its answer ran)", async::kCancelled)
                                : std::string("none (a newer request on the overlapped took its place: not completed)")));
    return;
  }
  bool delivered = false;  // Task 14 fix round 1 (R107): the overlapped was completed with the answer's result
  {
    std::lock_guard<std::mutex> olock(s.overlapped_mu);
    async::Finished finished;
    {
      std::lock_guard<std::mutex> lock(s.mu);
      finished = s.pending.Finish(r);
    }
    if (finished == async::Finished::kSuperseded) {
      why = " (a newer request on the overlapped took its place: not completed)";
    } else {
      const async::Completion c =
          finished == async::Finished::kCancelled ? async::CancelledCompletion() : async::CompletionFor(code);
      if (finished == async::Finished::kCancelled) {
        why = fmt::format(" (cancelled while its answer ran: completed as cancelled, the answer gave {:#x})", code);
        code = c.result;
      }
      if (!CompleteOverlapped(r.overlapped, c.result, c.extended, c.length)) {
        why += " (overlapped not writable: not completed)";
      } else {
        delivered = finished == async::Finished::kComplete;
        s.delivered.Note(r.app, r.message, r.overlapped, c);
      }
    }
  }
  // Task 14 fix round 1 (R107; wiring, compiled by t14b, run first by Task 18): a held create or join whose answer was
  // NOT delivered (cancelled, superseded, overlapped not writable) leaves the room it made (rpo_live.h; a no-op unless
  // that ticket finished with success)
  if (r.held != 0 && !delivered) rpo::live::UndeliveredCreate(r.held);
  if (!delivered) SessionsDropTicket(r.held);  // R298: the game never saw this create's success
  FreeCopy(r.copy);
  rp::LogLine(fmt::format("stand-in async done: {:X}:{:08X} @{} +{} frames -> {:#x}{}{}", r.app, r.message,
                          Hex8(r.overlapped), frame - r.call_frame, code, why, MachineDetail()));
}

// xmsg_cancel: XMsgCancelIORequest, on the cancelling guest thread. A request pending here is removed and completed now
// as cancelled (rp_async.h), and the answer is true (the export returns 0 at once). One whose answer is running on the
// frame step is marked, and the frame step completes it as cancelled (Complete), once; then (round 3b, review M-a) the
// answer is false, so the SDK's own cancel waits for that completion when the overlapped has an event and the game asks
// to wait, as the reference waits for a running request (kernel_state.cc:1358-1366); with no event it returns at once
// (the look-around fix round, B3: the line says which). Anything else: false, the SDK's own path.
//   stand-in async cancelled: <app>:<message> @<overlapped> +<frames> frames -> 0x4c7[ (<why>)]
//   stand-in async cancelled: @<overlapped> while its answer runs: the frame step completes it as cancelled<next>
// where <next> is one of
//   " (cancelled on the completing thread: not waited for)"
//   "; the SDK's cancel waits on its event 0x<h> for that completion when the game asked to wait"
//   "; no event: the SDK's cancel returns at once"   (or "; no event (0x<h> not found): ..." for a handle not found)
//   "; its event not read (overlapped not readable)"
bool CancelHook(uint32_t overlapped) {
  State& s = St();
  std::optional<async::Request> r;
  async::Cancelled cancelled;
  const async::Completion c = async::CancelledCompletion();
  std::string why;
  // M1 B3 (R314, design 5.5): FIRST, a claimed board hold on this overlapped is removed and completed as cancelled here,
  // under overlapped_mu (so the frame step's completion and this cancel are each one step for the other); the key's want
  // or fetch goes on (no Abandon, no SessionsDropTicket: its page is Put when it lands). One line after the lock:
  //   boards: hold @<overlapped> cancelled after <ms> ms (download goes on)[ (overlapped not writable: not completed)]
  {
    std::optional<rpo::board_hold::Hold> held;
    // fix 1 (R332), Task 3b (R336e): the removed hold's reference lands here (BoardRefsAtEnd); declared before the
    // lock, so its last release runs after it
    BoardOutRefs released;
    {
      std::lock_guard<std::mutex> olock(s.overlapped_mu);
      BoardRefsAtEnd at_end{s, released};
      held = s.board_holds.Remove(overlapped);  // fix 1 (F4): out of the list BEFORE the completion below
      if (held) {
        if (!CompleteOverlapped(overlapped, c.result, c.extended, c.length)) {
          why = " (overlapped not writable: not completed)";
        }
      }
    }
    if (held) {
      const uint32_t ms = rpo::board_hold::AgeMs(rpo::live::BoardNow(), held->began_ms);
      rp::LogLine(fmt::format("boards: hold @{} cancelled after {} ms (download goes on){}", Hex8(overlapped), ms, why));
      return true;
    }
  }
  {
    std::lock_guard<std::mutex> olock(s.overlapped_mu);
    {
      std::lock_guard<std::mutex> lock(s.mu);
      cancelled = s.pending.Cancel(overlapped, &r);
    }
    if (cancelled == async::Cancelled::kRemoved && r) {
      if (!CompleteOverlapped(overlapped, c.result, c.extended, c.length)) {
        why = " (overlapped not writable: not completed)";
      } else {
        s.delivered.Note(r->app, r->message, overlapped, c);
      }
    }
  }
  if (cancelled == async::Cancelled::kNone) return false;
  if (cancelled == async::Cancelled::kRunning) {
    // Task 7 round 3b (review M-a of round 3a, R94): every cancel the game makes asks to wait. A running request is
    // handed to the SDK's own cancel (rp_async.h CancelSettledHere: false), which, with wait set and an event in the
    // overlapped, waits on that event (sdk-rp xam_msg.cpp XMsgCancelIORequest_entry; it completes nothing itself), so
    // the game goes on only after the frame step's completion has written the overlapped (as cancelled) and set its
    // event; with no event (or one not found) it returns at once, before that completion (B3). No lock of the stand-in
    // is held while it waits: both were released above.
    const bool here = async::CancelSettledHere(cancelled, t_completing);
    // The look-around fix round (B3): the line says only what the SDK's cancel does next, read from the overlapped's
    // event as the SDK reads it (sdk-rp xam_msg.cpp:121-126: it waits only when the event is not 0, the event is found
    // and the game asked to wait; the hook is not told whether it asked, so the line does not claim a wait).
    std::string next;
    if (here) {
      next = " (cancelled on the completing thread: not waited for)";
    } else if (!Readable(overlapped, kOverlappedSize)) {
      next = "; its event not read (overlapped not readable)";
    } else {
      auto* rt = doa4::sdk::Runtime();
      const uint32_t event = rex::kernel::XOverlappedGetEvent(Host(overlapped));
      if (event != 0 && rt && rt->IsLoaded() && rt->GetObjectTable().Get<rex::kernel::IGuestEvent>(event)) {
        next = fmt::format("; the SDK's cancel waits on its event {:#x} for that completion when the game asked to wait",
                           event);
      } else {
        next = event != 0 ? fmt::format("; no event ({:#x} not found): the SDK's cancel returns at once", event)
                          : std::string("; no event: the SDK's cancel returns at once");
      }
    }
    rp::LogLine(fmt::format("stand-in async cancelled: @{} while its answer runs: the frame step completes it as "
                            "cancelled{}",
                            Hex8(overlapped), next));
    return here;
  }
  if (!r) return true;
  FreeDroppedTask(*r);
  FreeCopy(r->copy);
  if (r->held != 0) rpo::live::Abandon(r->held);  // Task 14 (wiring): its ticket is Taken until done
  SessionsDropTicket(r->held);                     // R298: cancelled before its answer, never told success
  rp::LogLine(fmt::format("stand-in async cancelled: {:X}:{:08X} @{} +{} frames -> {:#x}{}", r->app, r->message,
                          Hex8(overlapped), doa4::intro_skip::Frames() - r->call_frame, c.result, why));
  return true;
}

// ---- M1 B3 (R314): the ranking boards' holds (rp_live.h; rpo_board_hold.h decides) ----

constexpr uint32_t kNoMoreFiles = 0x12;                       // X_ERROR_NO_MORE_FILES: a second enumerate, claimed handle
// The failure (design 5.4; ruling L22cq 3): X_ERROR_FUNCTION_FAILED (0x65B) and its HRESULT
// (0x8007065B), length 0
constexpr uint32_t kBoardFailResult = rex::kernel::X_ERROR_FUNCTION_FAILED;
constexpr uint32_t kBoardFailExtended = rex::kernel::XHRESULTFromWin32(rex::kernel::X_ERROR_FUNCTION_FAILED);
static_assert(kBoardFailResult == 0x65B && kBoardFailExtended == 0x8007065B);
constexpr uint32_t kBadParameter = 0x57;                      // X_ERROR_INVALID_PARAMETER (the SDK's run, buffer 0)
constexpr uint32_t kShortBuffer = 0x7A;                       // X_ERROR_INSUFFICIENT_BUFFER (R329)

// The failed mark of `overlapped` (BoardFailedTake) with its kind, once per overlapped (a re-mark takes the new kind
// in place; full: the oldest forgotten). `kind` is kDownload or kNoWorld (rpo_board_hold.h FailKindOf; M1 U16b-1,
// R358). Under overlapped_mu. Never allocates (FailMarks is a fixed array).
void MarkBoardFailed(State& s, uint32_t overlapped, board_fail::FailKind kind) {
  s.board_failed.Mark(overlapped, kind);
}

// enumerate_later (sdk-ro live_hooks.h:80-93: the SDK marks NOTHING before it asks; 997 queues nothing, any other value
// v is completed at once with v, XHRESULTFromWin32(v), length 0), on the calling guest thread, installed under online
// with Members::later and gated by the start (Install). Under overlapped_mu: the handle's enumerator is looked up as the
// SDK's XamEnumerate does (sdk-ro xam_enum.cpp:45; none: the SDK's path), then rpo_board_hold.h Claim:
//   kClaimed -> the pending mark the SDK's deferred path writes (result 997, context the calling thread: sdk-ro
//               dispatcher.cpp:154-155; no event reset, as that path makes none) into the overlapped, checked
//               writable first (not: the hold removed, the SDK's path); the overlapped's failed mark cleared; 997
//   kAgain   -> 0x12 (a second enumerate on a claimed handle; the SDK completes it at once, nothing is held for it)
//   kNotMine -> the SDK's path (an unmarked handle: every create that was not held)
std::optional<uint32_t> EnumerateLater(uint32_t handle, uint32_t buffer, uint32_t length, uint32_t overlapped) {
  State& s = St();
  auto* rt = doa4::sdk::Runtime();
  if (!rt || !rt->IsLoaded()) return std::nullopt;
  // fix 1 (R331): no hold is ever marked outside THE GATE (an offline start's creates), so such a call is the SDK's at
  // once, with no lock and no lookup (the gate does not change after the start: no claimed hold is left behind by this)
  if (!BoardHoldsOn()) return std::nullopt;
  // fix 1 (R332), Task 3b (R336e): every reference this call looks up (e) or takes out of State (released, filled by
  // BoardRefsAtEnd) lives in these locals, declared before the lock, so a last release (~KernelObject) runs after
  // overlapped_mu is released. No allocation here any more: a claim takes no reference (below).
  EnumeratorRef e;
  BoardOutRefs released;
  std::lock_guard<std::mutex> olock(s.overlapped_mu);
  BoardRefsAtEnd at_end{s, released};
  // the lookup gives the guest address Claim matches on (the mark's own reference keeps that address the object's)
  e = rt->GetObjectTable().Get<rex::xam::EnumeratorObject>(handle);
  if (!e) return std::nullopt;
  switch (s.board_holds.Claim(handle, e.GetGuestAddress(), buffer, length, overlapped)) {
    case rpo::board_hold::ClaimResult::kClaimed: {
      // Task 3b (R336b): the claim PROMOTES the mark's reference (State::board_refs, taken at the Mark and keyed by
      // handle and enumerator, which Claim leaves alone): none is taken here. A claim on an overlapped another claimed
      // hold had dropped that hold (HoldList::Claim, counted replaced): its reference leaves through BoardRefsAtEnd,
      // as does this hold's when it is removed at once because its overlapped is not writable.
      if (!Mapped(overlapped, kOverlappedSize, rex::memory::PageAccess::kReadWrite)) {
        s.board_holds.Remove(overlapped);
        return std::nullopt;
      }
      uint8_t* p = Host(overlapped);
      rex::kernel::XOverlappedSetResult(p, async::kPending);
      rex::kernel::XOverlappedSetContext(p, doa4::sdk::CurrentThreadHandle());
      s.board_failed.Clear(overlapped);
      return async::kPending;
    }
    case rpo::board_hold::ClaimResult::kAgain:
      return kNoMoreFiles;
    case rpo::board_hold::ClaimResult::kNotMine:
      break;
  }
  return std::nullopt;
}

// The board holds' frame step (OnFrame, right after rpo::live::OnFrame so this frame's Puts are seen; BoardHoldsOn
// only), on the frame step's thread. now = rpo::live::BoardNow() (ONE CLOCK). Phase A: under overlapped_mu each waiting
// claimed hold's fields are copied; then, with no State lock held, its key's BoardState is read (rpo::live::BoardWait)
// and, for a fresh page with rows, its results built (rp_enum.h BuildPageResults over rpo_stats.h GuestRows, into the
// create's block's addresses). Phase B, under overlapped_mu, for each claimed hold still present (one re-keyed or
// replaced since phase A waits for the next frame; a ready one needs no state): R327 first (its handle no longer
// resolves to the same enumerator: removed, nothing written), then rpo_board_hold.h Decide:
//   kWait nothing; kWantAgain WantFirst(key); kWantTop re-key to TopKeyOf(key) and WantFirst it, nothing written (R318)
//   (a kRefusedFull WantFirst sets want_refused: the next step fails it)
//   kServeBuilt / kServeOwnRow  the create's block as it is; kServe  the built results written into the block first
//     (a build that is not success: failed "build"). R329: buffer 0 -> 0x57 (extended X_HRESULT_FROM_WIN32(0x57),
//     length 0); length < size -> 0x7A (its HRESULT, length 0), nothing copied; buffer or overlapped not writable ->
//     removed, nothing written; else `size` bytes from the block into the buffer and CompleteOverlappedEx(0, 0, 1)
//   kFail  CompleteOverlappedEx(X_ERROR_FUNCTION_FAILED 0x65B, 0x8007065B, 0) and the failed mark (BoardFailedTake)
//   a served hold (ready, own row, page) first consumes the SDK enumerator's one item (R330): a later XamEnumerate on
//   that handle then gets 0x12, as on the SDK's path
// each completion removes the hold in the same step under the lock (design 5.4: a cancel sees it pending or done). Fix 1
// (F4): on every completion path every line is built and pushed, every scratch buffer allocated and the failed mark set
// BEFORE the first guest write, and the hold's Remove follows the completion at once, with nothing that can throw after
// the first guest write: a throw can never leave a completed hold listed, to be written again by the next frame after
// the game saw its completion. Fix 1 (R332), Task 3b (R336e): every enumerator reference this step looks up goes into
// `released` (reserved before the lock, so a push never allocates); every removed hold's own reference is moved by
// BoardRefsAtEnd at phase B's end (the throw path included) into `out`; both are released after the lock. Then the kept
// blocks no hold points at any more are freed (with the lock released). Lines, written after the lock:
//   boards: hold @<overlapped> view 0x<8 hex> -> <ready|page <n> rows|own row|failed (<why>)>[ (top for around)] after
//     <ms> ms
//   boards: hold @<overlapped> view 0x<8 hex> -> <buffer 0 (0x57)|buffer short (length 0x<n> < size 0x<n>: 0x7a)|
//     not completed (<buffer|overlapped> not writable)> after <ms> ms
//   boards: hold @<overlapped> view 0x<8 hex> -> dropped (handle closed) after <ms> ms                       (R327)
//   boards: hold @<overlapped> view 0x<8 hex> no row around me (total <n>) -> top page wanted               (R318)
//   boards: block @<8 hex> kept for the process (its hold completed)  /  boards: block @<8 hex> freed (no hold left)
void BoardStep() {
  namespace bh = rpo::board_hold;
  // M1 B3 Task 5 (R323, R341): the frame step's thread, once, beside the board hooks' "board ui: <hook> thread" lines
  // (written before any lock is taken; not diag-gated)
  static std::atomic<bool> thread_logged{false};
  if (!thread_logged.exchange(true, std::memory_order_relaxed)) {
    rp::LogLine(fmt::format("boards: frame step thread {:#x}", ThreadNumber()));
  }
  State& s = St();
  auto* rt = doa4::sdk::Runtime();
  auto* space = doa4::sdk::GuestSpace();
  if (!rt || !rt->IsLoaded() || !space) return;
  std::vector<std::string> lines;
  std::vector<uint32_t> to_free;
  // fix 1 (R332), Task 3b (R336e): the enumerator references phase B looks up (released, one per claimed hold) and the
  // ones it takes out of State (out, filled by BoardRefsAtEnd), released when this function returns (after
  // overlapped_mu, also on the catch's path: both live outside the try)
  std::vector<EnumeratorRef> released;
  BoardOutRefs out;
  try {
    struct Seen {
      uint32_t overlapped = 0, handle = 0, results = 0, size = 0;
      rpo::stats::BoardKey key;
      stats_enum::Request request;
      std::vector<stats::View> views;
      std::vector<uint32_t> guest_view_ids;
      bh::BoardState state;
      std::optional<stats::Reply> built;
    };
    std::vector<Seen> seen;
    {  // Phase A: the copies
      std::lock_guard<std::mutex> olock(s.overlapped_mu);
      for (const bh::Hold& h : s.board_holds.All()) {
        if (!h.enumerated || h.ready) continue;
        Seen v;
        v.overlapped = h.overlapped;
        v.handle = h.handle;
        v.results = h.results;
        v.size = h.size;
        v.key = h.key;
        v.request = h.request;
        v.views = h.views;
        v.guest_view_ids = h.guest_view_ids;
        seen.push_back(std::move(v));
      }
    }
    const uint32_t now = rpo::live::BoardNow();
    for (Seen& v : seen) {  // no State lock held: the Boards leaf mutex and the clock's only
      v.state = rpo::live::BoardWait(v.key);
      if (v.state.fresh && !v.state.fresh->rows.empty()) {
        uint32_t skipped = 0;
        const rpo::stats::GuestPage guest = rpo::stats::GuestRows(*v.state.fresh, &skipped);
        v.built = stats_enum::BuildPageResults(v.request, v.views, v.results, v.size, guest.ids,
                                               v.state.fresh->total, guest.rows);
        if (v.built->code == stats_enum::kSuccess && !v.guest_view_ids.empty()) {
          doa4::ta_tag_all::RestoreGuestViewIds(v.built->bytes, v.guest_view_ids);
        }
      }
    }
    released.reserve(bh::kMaxHolds);  // R332, Task 3b: per claimed hold (at most kMaxHolds) its lookup only
    {  // Phase B: the decisions and the completions, each one step under the lock
      std::lock_guard<std::mutex> olock(s.overlapped_mu);
      BoardRefsAtEnd at_end{s, out};  // Task 3b (R336e): each removed hold's reference into `out`, on every exit
      std::vector<uint32_t> claimed;
      for (const bh::Hold& h : s.board_holds.All()) {
        if (h.enumerated) claimed.push_back(h.overlapped);
      }
      for (const uint32_t ov : claimed) {
        bh::Hold* h = nullptr;
        for (bh::Hold& x : s.board_holds.All()) {
          if (x.enumerated && x.overlapped == ov) h = &x;
        }
        if (!h) continue;  // removed meanwhile
        // R332, Task 3b: room for this hold's lookup in `released` without an allocation (never short: at most
        // kMaxHolds claimed holds); were it short, this hold and the rest wait for the next frame
        if (released.size() + 1 > released.capacity()) break;
        const uint32_t age = bh::AgeMs(now, h->began_ms);
        const std::string head = fmt::format("boards: hold @{} view 0x{:08X}", Hex8(ov), h->key.view);
        // R327: the handle closed (or its value reissued) since the claim: the game no longer polls this overlapped.
        // Fix 1 (R332), Task 3b (R336): the hold's own reference (State::board_refs, taken at its Mark and promoted by
        // its claim, so it has lived since the create) keeps its enumerator alive, so that object's guest memory
        // (CreateNative's) cannot be freed and given to a new object: a closed handle whose slot and value were
        // reissued to a new enumerator resolves here to a different guest_object, and handle plus guest_object is a
        // sound identity of the claimed enumerator (without the reference, a close and a new create of the same size
        // could give back the same handle AND the same guest address: review F2, R335).
        released.push_back(rt->GetObjectTable().Get<rex::xam::EnumeratorObject>(h->handle));
        const EnumeratorRef& e = released.back();
        if (!e || e.GetGuestAddress() != h->enumerator) {
          lines.push_back(fmt::format("{} -> dropped (handle closed) after {} ms", head, age));
          s.board_holds.Remove(ov);  // its reference leaves through BoardRefsAtEnd (Task 3b)
          continue;
        }
        const Seen* v = nullptr;
        if (!h->ready) {
          for (const Seen& x : seen) {
            if (x.overlapped == ov && x.handle == h->handle && x.results == h->results && x.key == h->key) v = &x;
          }
          if (!v) continue;  // claimed, re-keyed or replaced since phase A: the next frame
        }
        const bh::BoardState none;
        const bh::Decision d = bh::Decide(*h, now, v ? v->state : none);
        if (d.verdict == bh::Verdict::kWait) continue;
        if (d.verdict == bh::Verdict::kWantAgain) {
          if (rpo::live::BoardWantFirst(h->key) == rpo::stats::WantResult::kRefusedFull) h->want_refused = true;
          continue;
        }
        if (d.verdict == bh::Verdict::kWantTop) {  // R318: only from a fresh page (v set)
          const uint32_t total = v && v->state.fresh ? v->state.fresh->total : 0;
          h->key = bh::TopKeyOf(h->key);
          if (rpo::live::BoardWantFirst(h->key) == rpo::stats::WantResult::kRefusedFull) h->want_refused = true;
          lines.push_back(fmt::format("{} no row around me (total {}) -> top page wanted", head, total));
          continue;
        }
        // a completion: served (kServeBuilt, kServeOwnRow, kServe) or failed (kFail)
        // a re-keyed hold (kWantTop) is an around-me create (type 0, whose AskFor key is mode 1) now keyed by rank
        const bool top = h->request.type == 0 && h->key.mode == rpo::stats::kModeFromRank;
        std::string what, why = d.why;
        bool failed = d.verdict == bh::Verdict::kFail;
        const std::vector<uint8_t>* bytes = nullptr;
        if (d.verdict == bh::Verdict::kServe) {
          if (!v || !v->built || v->built->code != stats_enum::kSuccess || v->built->bytes.size() != h->size) {
            failed = true;
            why = "build";
          } else {
            bytes = &v->built->bytes;
            what = fmt::format("page {} rows", v->state.fresh->rows.size());
          }
        } else if (!failed) {
          what = d.verdict == bh::Verdict::kServeBuilt ? "ready" : "own row";
        }
        if (failed) what = "failed (" + why + ")";
        // Fix 1 (F4): first the path, from reads only (nothing written yet); then everything that allocates (the
        // lines, the scratch buffer) and the failed mark (a fixed list since M1 U16b-1); then the guest writes and the
        // completion, and at once the hold's Remove (its reference leaves at the section's end: BoardRefsAtEnd, Task
        // 3b). Nothing after the first guest write allocates or throws.
        enum class Path { kNoWrite /* removed, nothing written */, kFail, kNullBuffer, kShort, kServe };
        Path path = Path::kNoWrite;
        if (!Mapped(ov, kOverlappedSize, rex::memory::PageAccess::kReadWrite)) {
          what = "not completed (overlapped not writable)";
        } else if (failed) {
          path = Path::kFail;
        } else if (h->buffer == 0) {  // R329: as the SDK's run answers a null buffer
          path = Path::kNullBuffer;
          what = fmt::format("buffer 0 ({:#x})", kBadParameter);
        } else if (h->length < h->size) {  // R329: the game allocates the size the create wrote: never expected
          path = Path::kShort;
          what = fmt::format("buffer short (length {:#x} < size {:#x}: {:#x})", h->length, h->size, kShortBuffer);
        } else if (!Mapped(h->buffer, h->size, rex::memory::PageAccess::kReadWrite)) {
          what = "not completed (buffer not writable)";
        } else {
          path = Path::kServe;
          if (top) what += " (top for around)";
        }
        const uint32_t results = h->results, size = h->size, buffer = h->buffer;
        // R330 (L22cq 6): a served hold consumes the SDK enumerator's one item first, through its own WriteItems
        // (sdk-ro xenumerator.h:63; XStaticUntypedEnumerator's advances current_item_, xenumerator.cpp:55-73) into a
        // host scratch buffer of item_size (xenumerator.h:66), so a later XamEnumerate on this handle gets 0x12 as on
        // the SDK's own path after its item. The scratch is allocated here, before any guest write.
        std::vector<uint8_t> scratch;
        if (path == Path::kServe) scratch.resize(e->item_size);
        lines.push_back(fmt::format("{} -> {} after {} ms", head, what, age));
        const bool completes = path != Path::kNoWrite;
        // the game may read the block after this completion: a kept one is never freed (its line built here, before)
        const bool block_kept =
            completes && std::find(s.board_kept.begin(), s.board_kept.end(), results) != s.board_kept.end();
        if (block_kept) {
          lines.push_back(fmt::format("boards: block @{} kept for the process (its hold completed)", Hex8(results)));
        }
        // for BoardFailedTake, with the hold's kind (M1 U16b-1, R358): a fixed list, no allocation
        if (path == Path::kFail) MarkBoardFailed(s, ov, rpo::board_hold::FailKindOf(*h, why));
        switch (path) {  // the guest writes and the completion
          case Path::kNoWrite:
            break;
          case Path::kFail:
            CompleteOverlapped(ov, kBoardFailResult, kBoardFailExtended, 0);
            break;
          case Path::kNullBuffer:
            CompleteOverlapped(ov, kBadParameter, rex::kernel::XHRESULTFromWin32(kBadParameter), 0);
            break;
          case Path::kShort:
            CompleteOverlapped(ov, kShortBuffer, rex::kernel::XHRESULTFromWin32(kShortBuffer), 0);
            break;
          case Path::kServe: {
            uint32_t consumed = 0;
            e->write_items(0, scratch.data(), &consumed);
            if (bytes) {
              DOA4_RB_ANNOUNCE(Host(results), size);
              std::memcpy(Host(results), bytes->data(), size);  // kServe: the page's results
            }
            DOA4_RB_ANNOUNCE(Host(buffer), size);
            std::memcpy(Host(buffer), Host(results), size);              // one item, as XamEnumerate copies it
            CompleteOverlapped(ov, 0, 0, 1);
            break;
          }
        }
        s.board_holds.Remove(ov);  // at once (h points at a removed entry from here); its reference: BoardRefsAtEnd
        if (block_kept) {
          if (const auto it = std::find(s.board_kept.begin(), s.board_kept.end(), results); it != s.board_kept.end()) {
            s.board_kept.erase(it);
          }
        }
      }
      for (auto it = s.board_kept.begin(); it != s.board_kept.end();) {  // kept blocks no hold points at any more
        if (HoldsBlock(s, *it)) {
          ++it;
          continue;
        }
        to_free.push_back(*it);
        it = s.board_kept.erase(it);
      }
    }
  } catch (...) {  // an allocation failure never leaves the frame step
    lines.push_back("boards: hold step: internal error (the holds wait for the next frame)");
  }
  for (const uint32_t block : to_free) {
    space->SystemHeapFree(block);
    lines.push_back(fmt::format("boards: block @{} freed (no hold left)", Hex8(block)));
  }
  for (const std::string& l : lines) rp::LogLine(l);
}

// The socket mapping (built-in answer socket, never skipped): rp_rules.h AnswerAddress decides; the bind's host port
// is kept for the socket line (AfterHook). Task 14, the kOnline branch: rpo_net.h AnswerAddress (bind: 127.0.0.1 port
// 0; sendto and recvfrom: no answer).
xam::LiveAddress AddressHook(xam::LiveRoute route, xam::LiveEndpoint e) {
  if (g_online.load(std::memory_order_relaxed)) {  // wiring, compiled by t14a, run first by Task 18
    const rpo::net::Address o = rpo::net::AnswerAddress(rpo::net::Route(int(route)), e);
    return xam::LiveAddress{xam::LiveAddressKind(int(o.kind)), o.endpoint};
  }
  const AddressAnswer a = AnswerAddress(int(route), Endpoint{e.address, e.port}, St().index);
  if (route == xam::LiveRoute::kBind && a.kind == AddressKind::kUse) t_bound_port = a.endpoint.port;
  return xam::LiveAddress{xam::LiveAddressKind(int(a.kind)), xam::LiveEndpoint{a.endpoint.address, a.endpoint.port}};
}

std::string AfterHook(std::string_view name, std::span<const uint32_t> args, uint32_t result, uint32_t lr) {
  if (g_on.load(std::memory_order_relaxed) && name == "NetDll_bind") {
    const int port = t_bound_port;
    t_bound_port = -1;
    const int index = St().index;
    if (result == 0 && port == kHostPortBase + index) {
      REXLOG_INFO("[doa4][RP] socket: copy {} guest 10.99.0.{}:{} host 127.0.0.1:{}", index, index, kGuestPort, port);
    }
  }
  // (mask, ...) -> a listener handle, 0 on failure: the Live connection notification waits for a Live listener
  if (g_on.load(std::memory_order_relaxed) && name == "XamNotifyCreateListener" && result != 0 && !args.empty() &&
      (args[0] & kNotifyLiveBit) != 0) {
    St().live_listener.store(true, std::memory_order_release);
    if (g_online.load(std::memory_order_relaxed)) rpo::live::SetLiveNotifyReady(true);
  }
  if (!g_diag.load(std::memory_order_relaxed)) return {};
  if (name == "XNotifyGetNext") {
    // (handle, match_id, id_ptr, param_ptr): a notification taken
    if (result == 0 || args.size() < 4) return {};
    const std::optional<uint32_t> id = Read32(args[2]);
    const std::optional<uint32_t> param = args[3] ? Read32(args[3]) : std::nullopt;
    return fmt::format("id={} param={}", id ? fmt::format("{:#x}", *id) : "?",
                       param ? fmt::format("{:#x}", *param) : "?");
  }
  if (name.starts_with("XamShow") || name == "XamUserCheckPrivilege") return "lr=" + Hex8(lr);
  return {};
}

// ---- diagnostics at the game's own functions ----

void AtScreenUpdate(uint32_t r3, uint32_t r4, uint32_t lr) {
  std::vector<std::string> out;
  out.push_back(fmt::format("diag enter sub_824A69A8 r3=@{} r4=@{} lr={}", Hex8(r3), Hex8(r4), Hex8(lr)));
  {
    State& s = St();
    std::lock_guard<std::mutex> lock(s.mu);
    SampleFixed(s.s_ui_word, kUiWord, out);
    std::string why;
    const std::optional<uint32_t> m16 = ManagerWord(16, why);
    Sample(s.s_mgr16, m16, why, out);
    const std::string object = " r3=@" + Hex8(r3);
    if (s.s_obj40.seen && s.s_obj40.object != r3) s.s_obj40.seen = false;  // another object: a first sample again
    s.s_obj40.object = r3;
    const std::optional<uint32_t> b = Read8(r3 + 40);
    Sample(s.s_obj40, b, "r3+40 not readable", out, object);
  }
  Emit(out);
}

void AtEntry(const char* function, uint32_t r3, uint32_t r4, uint32_t lr) {
  rp::LogLine(fmt::format("diag enter {} r3=@{} r4=@{} lr={}", function, Hex8(r3), Hex8(r4), Hex8(lr)));
}

// Round 4 (ruling R54 b): the thread that runs the stats reader sub_8243FBD0, sampled at each of its entries, beside the
// frame step's thread (OnFrame): "diag watch FBD0.thread = 0x<n> (first sample) frame_step=0x<m>", again on a change.
void AtStatsMachine() {
  std::vector<std::string> out;
  {
    State& s = St();
    std::lock_guard<std::mutex> lock(s.mu);
    Sample(s.fbd0_thread, ThreadNumber(), {}, out,
           fmt::format(" frame_step={:#x}", g_frame_thread.load(std::memory_order_relaxed)));
  }
  Emit(out);
}

// Round 4 (ruling R54 d): loc_8244099C's second route to state 7 as four bits: 1 mgr+16 is 10, 2 the flush flag at
// kStatsBlock + 3948 is non-zero, 4 the manager's word +100 is non-zero, 8 its word +92 is 0. 0xF: the route is open.
std::optional<uint32_t> Route7(std::string& why) {
  const std::optional<uint32_t> m16 = ManagerWord(16, why), m100 = ManagerWord(100, why), m92 = ManagerWord(92, why);
  const std::optional<uint32_t> flag = Read32(kFlushFlag);
  if (!m16 || !m100 || !m92 || !flag) {
    if (why.empty()) why = "flush flag " + Hex8(kFlushFlag) + " not readable";
    return std::nullopt;
  }
  return uint32_t(*m16 == 10) | uint32_t(*flag != 0) << 1 | uint32_t(*m100 != 0) << 2 | uint32_t(*m92 == 0) << 3;
}

// Task 7 round 3b, part D (R88 (6), R32; DOA4_RP_DIAG=1 only, under State::mu, from the frame step): the room's member
// table (rp_net.h). Every address is checked before it is read: the count's word, then per entry below it its 16-byte
// name and its 8-byte id; a count above 16 is logged and not walked. A line whenever the table's text changes (its count,
// or a name or id below it: the joiner's name can land a frame after the count), and one at the session's end (mgr+16
// leaving 10, "in a room", reading's state word):
//   diag room count=<n> [<i>: name=<text> id=<16 hex>; ...]
//   diag room end count=<n> [...]
//   diag room off: 833F9A90 is not readable guest memory   (once; the table is then not read again)
void SampleRoom(State& s, std::optional<uint32_t> mgr16, std::vector<std::string>& out) {
  if (s.room_off) return;
  const std::optional<uint32_t> count = Read32(net::kMemberCountAt);
  if (!count) {
    s.room_off = true;
    out.push_back(fmt::format("diag room off: {} is not readable guest memory", Hex8(net::kMemberCountAt)));
    return;
  }
  std::vector<net::Member> members;
  if (*count <= net::kMaxMembers) {
    for (uint32_t i = 0; i < *count; ++i) {
      const uint32_t entry = net::kMemberTable + net::kMemberStride * i;
      net::Member m;
      if (Readable(entry, net::kNameBytes)) {
        std::array<uint8_t, net::kNameBytes> name;
        std::memcpy(name.data(), Host(entry), name.size());
        m.name = name;
      }
      if (Readable(entry + net::kIdAt, 8)) m.id = rex::memory::load_and_swap<uint64_t>(Host(entry + net::kIdAt));
      members.push_back(m);
    }
  }
  const std::string text = net::RoomText(*count, members);
  if (text != s.room_text) out.push_back("diag room " + text);
  s.room_text = text;
  const bool in_room = mgr16 && *mgr16 == 10;
  if (s.in_room && !in_room) out.push_back("diag room end " + text);
  s.in_room = in_room;
}

}  // namespace

// M1 B3 (R314; rp_live.h): THE GATE, the failed mark and the reset's drop. Fix 1 (R331, review F1): the start's term is
// an ONLINE start only (rpo_live.h Started() == Start::kOnline; GateOnline's Answers is true for kOffline too, which
// held an offline start's boards that today take the SDK's CompleteOverlappedDeferredEx). Started() is stored once by
// AtPostSetup and never changes after it in the game (rpo_live.cpp Started; only the host tests' ResetForTest clears
// it), so the gate cannot turn off under a claimed hold: never rpo::live::Online() here.
bool BoardHoldsOn() {
  return g_online.load(std::memory_order_relaxed) && g_board_holds.load(std::memory_order_acquire) &&
         rpo::live::Started() == rpo::live::Start::kOnline;
}

board_fail::FailKind BoardFailedTake(uint32_t overlapped) {
  State& s = St();
  std::lock_guard<std::mutex> olock(s.overlapped_mu);
  return s.board_failed.Take(overlapped);  // M1 U16b-1 (R358): the mark's kind, kNone when none; removed when taken
}

bool BoardDropHold(uint32_t overlapped) {
  State& s = St();
  std::optional<rpo::board_hold::Hold> gone;
  // fix 1 (R332), Task 3b (R336e): the removed hold's reference lands here (BoardRefsAtEnd); declared before the lock,
  // so its last release runs after it
  BoardOutRefs released;
  {
    std::lock_guard<std::mutex> olock(s.overlapped_mu);
    BoardRefsAtEnd at_end{s, released};
    gone = s.board_holds.Remove(overlapped);  // no completion, nothing written into guest memory
  }
  if (!gone) return false;
  rp::LogLine(fmt::format("boards: hold @{} dropped (reset) after {} ms", Hex8(overlapped),
                          rpo::board_hold::AgeMs(rpo::live::BoardNow(), gone->began_ms)));
  return true;  // M1 B3 Task 5 (R341): a hold was found
}

// M1 B3 Task 5 (R323, R341; rp_live.h): ThreadNumber for the board hooks' thread lines.
uint32_t CurrentThreadNumber() { return ThreadNumber(); }

// Task 12 (PR-12e): a hook installed under `online` answers as the base build (`none`, the SDK's own) unless the start
// answers (rpo_live.h Answers: an online or offline start; not before the start, not after a refused one).
template <class R, class... A>
void GateOnline(std::function<R(A...)>& hook, R none) {
  if (!hook) return;
  hook = [inner = std::move(hook), none](A... args) -> R {
    if (!rpo::live::Answers(rpo::live::Started())) return none;
    return inner(args...);
  };
}

void Install(const Switch& sw) {
  State& s = St();
  xam::LiveHooks& h = xam::live_hooks();
  const bool online = sw.mode == Mode::kOnline;  // Task 12: installed as `on`, with the differences of g_online
  const InstallMode mode = (sw.mode == Mode::kOn || online) ? InstallMode::kOn
                           : sw.mode == Mode::kLog          ? InstallMode::kLog
                                                            : InstallMode::kOff;
  // review m5: the built-in message answers are read from kBuiltIns (rp_answers.h AnyMessageAnswer)
  const async::Timing timing = async::TimingFor(sw.answers.Skipped("async_later"), sw.answers.Skipped("async_short"));
  const Members m =
      MembersFor(mode, sw.diag, sw.answers.xmsg, AnyMessageAnswer(sw.answers), timing.later);
  if (sw.diag) {
    g_diag.store(true, std::memory_order_release);
    REXLOG_INFO("[doa4][RP] diagnostics on");
  }
  if (mode == InstallMode::kOn) {
    std::lock_guard<std::mutex> lock(s.mu);
    // Task 12: under `online` the switch carries no copy index, name, answers file or folder (rp_switch.h): the
    // proof's copy 1 for the answers that still read the index (Task 14 replaces them), no store
    s.index = online ? 1 : sw.index;
    s.name = sw.name;
    s.answers = sw.answers;
    s.order = OrderOf(sw.answers.Skipped("signin"), sw.answers.Skipped("signin_boot"),
                      sw.answers.Skipped("signin_ui"));
    if (online) {
      s.order = SigninOrder::kNever;  // unused under `online` (SigninState and OnLive read the start); the log line
      g_online_order_pending = true;  // the Live connection's order: at the first frame step, from the start
    }
    s.live = LiveConnection(s.order, sw.answers.Skipped("live_connection"));
    s.timing = timing;
    // Task 7 round 3b: the one meeting store of this process, on DOA4_RP_DIR (rp_switch.cpp checked that it is an
    // existing folder this process can write in; the same UTF-8 conversion). Under `on` only: never under unset or
    // `log`, nor (Task 12, PR-12c) under `online`. The constructor does no file I/O.
    try {
      if (!online) {
        s.store = new meet::Store(std::filesystem::path(std::u8string(sw.dir.begin(), sw.dir.end())), sw.stats_empty,
                                  [](std::string_view line) {
                                    ++t_meet_misses;  // called on the calling thread (rp_meet.h), for the search's m4
                                    rp::LogLine("stand-in meet: " + std::string(line));
                                  });
      }
    } catch (...) {
      s.store = nullptr;  // every store answer then logs "no store"
    }
    s.stats_empty = sw.stats_empty;
    s.putter = new session::Putter([](uint64_t id, const meet::Record& record) {
      meet::Store* store = St().store;
      return store ? (AssertNotOnline(), store->PutSession(id, record)) : meet::Status{false, "no store"};
    });
    // Round 3b, second half: the QoS data's put (R94), its record rp_net.h QosRecord
    s.qos_putter = new session::Putter([](uint64_t id, const meet::Record& record) {
      meet::Store* store = St().store;
      const std::optional<std::vector<uint8_t>> bytes = net::QosFromRecord(record);
      if (!bytes) return meet::Status{false, "not a QoS record"};
      return store ? (AssertNotOnline(), store->PutQos(id, *bytes)) : meet::Status{false, "no store"};
    });
    s.ping = uint32_t(sw.ping_ms);
    if (online) g_online.store(true, std::memory_order_release);  // before g_on: no hook runs yet (before guest code)
    g_on.store(true, std::memory_order_release);
  }
  // The members MembersFor names (rp_rules.h), each with its hook.
  if (m.signin_state) h.signin_state = SigninState;
  if (m.xuid) h.xuid = XuidHook;
  if (m.name) h.name = NameHook;
  if (m.privilege) h.privilege = PrivilegeHook;
  if (m.net) h.net = NetHook;
  if (m.ui) h.ui = UiHook;
  if (m.xmsg) h.xmsg = XmsgHook;
  if (m.address) h.address = AddressHook;
  if (m.after) h.after = AfterHook;  // the socket line and the Live listener (on), the diagnostics' details (diag)
  if (m.later) {  // round 4: answered asynchronous messages completed by the frame step (rp_async.h)
    h.xmsg_later = LaterHook;
    h.xmsg_cancel = CancelHook;
    h.current_thread_handle = [] { return doa4::sdk::CurrentThreadHandle(); };
  }
  // M1 B3 (R314): the board holds' enumerate_later rides `later` under online (rp_rules.h Members: no field of its own;
  // the hook is meaningless without CancelHook and the frame step's completions, which `later` gates)
  if (online && m.later) {
    h.enumerate_later = EnumerateLater;
    g_board_holds.store(true, std::memory_order_release);  // before guest code
  }
  if (online) {  // Task 12 (PR-12e): each hook answers as the base build until the start answers (the log is not gated)
    GateOnline(h.signin_state, std::optional<uint32_t>());
    GateOnline(h.xuid, std::optional<uint64_t>());
    GateOnline(h.name, std::optional<std::string>());
    GateOnline(h.privilege, std::optional<uint32_t>());
    GateOnline(h.xmsg, std::optional<uint32_t>());
    GateOnline(h.net, std::optional<uint32_t>());
    GateOnline(h.ui, std::optional<uint32_t>());
    GateOnline(h.address, xam::LiveAddress{});
    GateOnline(h.after, std::string());
    GateOnline(h.xmsg_later, std::optional<uint32_t>());
    GateOnline(h.xmsg_cancel, false);
    GateOnline(h.enumerate_later, std::optional<uint32_t>());  // M1 B3 (review L22ch m1)
  }
  if (mode != InstallMode::kOn) return;
  // M1 B3 (R328): the board test switch, online only, through np_session.h TestSwitch, handed to rpo_live.h SetBoardTest
  // (empty when not given). Fix 1 (F5): Install runs after np::SetSwitchContext on every launch path (the app's
  // OnPostInitLogging -> NetplayAtStart sets it, dead_or_alive_4_app.h:580; Install is reached from OnPostLoadXexImage ->
  // rp::AtStart, dead_or_alive_4_app.h:772, rp_log.cpp:294; the SDK calls the first before the second, rex_app.cpp:145
  // and :251). TestSwitch's "online" there is a netplay session (session_), which DOA4_RP=online refuses, so this switch
  // is read from the environment whether or not a test folder is set (np_core.cpp:695 SwitchesAllowed). Ruling R334:
  // it keeps the project's test-switch rule as it is (no test-folder gate outside a netplay session).
  if (online) {
    const char* board_test = doa4::np::TestSwitch("DOA4_RPO_BOARD_TEST");
    rpo::live::SetBoardTest(board_test ? std::string_view(board_test) : std::string_view());
  }
  // The look-around fix round (B1): the sessions this copy hosted at an earlier start over the same DOA4_RP_DIR (the
  // play folder reuses its meeting folder) are removed, so another copy's search does not list them as rooms. Here,
  // before guest code, with State::mu released above and State::overlapped_mu never taken by Install (R92). One line:
  //   stand-in meet: removed <n> session(s) of copy <k> at start
  if (s.store) {
    AssertNotOnline();
    const int removed = s.store->RemoveSessionsOfHost(uint32_t(s.index));
    rp::LogLine(fmt::format("stand-in meet: removed {} session(s) of copy {} at start", removed, s.index));
  }
  RegisterGap();  // rp_gap.cpp: the 18 functions of rp_gap_list.h, under `on` only
  std::string given;
  for (const BuiltIn& b : kBuiltIns) {
    if (sw.answers.Skipped(b.name)) continue;
    if (!given.empty()) given += ' ';
    given += b.name;
  }
  REXLOG_INFO("[doa4][RP] stand-in: {}", given);
  REXLOG_INFO("[doa4][RP] meet: {}", s.store  ? "store opened on DOA4_RP_DIR"
                                     : online ? "no store (DOA4_RP=online: rooms and stats through the server)"
                                              : "no store (it could not be opened)");
  if (online) {
    REXLOG_INFO("[doa4][RP] sign-in order: by the start (online: state 2, Live connection at the first listener; "
                "offline: state 1, no Live connection)");
  } else {
    REXLOG_INFO("[doa4][RP] sign-in order: {}", s.order == SigninOrder::kBoot   ? "boot"
                                                : s.order == SigninOrder::kLate ? "late"
                                                                                : "never");
  }
  if (!sw.answers_file.empty()) {
    const auto [skip, result] = sw.answers.Counts();
    REXLOG_INFO("[doa4][RP] answers: {} skip, {} result", skip, result);
  }
  if (m.later) {
    REXLOG_INFO("[doa4][RP] async: answered requests completed {} frames after the call", timing.delay);
  } else {
    REXLOG_INFO("[doa4][RP] async: answered requests completed inside the call");
  }
}

void OnFrame(uint8_t* base) {
  State& s = St();
  std::vector<Notification> due;
  std::optional<Notification> live_now;
  std::vector<std::string> out;
  std::vector<async::Request> complete;
  const uint32_t frame = doa4::intro_skip::Frames();
  if (g_diag.load(std::memory_order_relaxed)) {
    g_frame_thread.store(ThreadNumber(), std::memory_order_relaxed);
    // Task 7 round 3b: the frame step's thread, once per run, to compare with the "diag thread" lines' numbers
    if (!g_frame_thread_logged.exchange(true)) {
      rp::LogLine(fmt::format("diag thread frame_step on {:#x}", ThreadNumber()));
    }
  }
  // Task 14 (wiring, compiled by t14a, run first by Task 18): the rooms' frame step (pushes, heartbeat, re-join, late
  // replies, RTT_REPORT), with no lock of the stand-in held, before the held requests are taken below
  const bool online = g_online.load(std::memory_order_relaxed);
  if (online) {
    rpo::live::OnFrame(async::NowMs());
    std::lock_guard<std::mutex> ql(s.live_qos_mu);
    if (!rpo::live::Online()) {
      s.live_qos.Clear();
    } else {
      const std::vector<net::LiveQosUpdate> qos_updates = s.live_qos.CollectUpdates(rpo::live::LivePingFor);
      for (const net::LiveQosUpdate& u : qos_updates) {
        if (Mapped(u.guest_addr, 4, rex::memory::PageAccess::kReadWrite)) {
          DOA4_RB_ANNOUNCE(Host(u.guest_addr), 4);
          rex::memory::store_and_swap<uint16_t>(Host(u.guest_addr), u.rtt_ms);
          rex::memory::store_and_swap<uint16_t>(Host(u.guest_addr + 2), u.rtt_ms);
        }
      }
    }
  }
  // M1 B3 (R314): the board holds' step, right after the rooms' frame step so this frame's Puts are seen, with no lock
  // of the stand-in held (BoardStep takes overlapped_mu itself, never mu)
  if (online && BoardHoldsOn()) BoardStep();
  // Match-wait Task 5: the frame-top wait (rpo_match_hooks.h), after the rooms' step, with no lock of the stand-in held
  if (online) rpo::match::OnFrameTop(base, async::NowMs());
  {
    std::lock_guard<std::mutex> lock(s.mu);
    if (g_online_order_pending) {
      // Task 12: the first frame step runs after the start (rp::OnFrame steps only once Lifted, which waits for it):
      // an online start's Live connection as `on`'s boot order, an offline start's never (as run rp5_skipsignin)
      g_online_order_pending = false;
      s.live = LiveConnection(rpo::live::Online() ? SigninOrder::kBoot : SigninOrder::kNever, false);
    }
    // round 4: empty unless taken; Task 11: the clock for held requests (none exists under kOn, so kOn is unchanged)
    // Task 14 (wiring): under online a held request is also due when rpo::live::Ready says its reply is in (R83 (d):
    // Ready reads the client's state only; the order is State::mu -> the client's mutex, never the other way)
    if (g_on.load(std::memory_order_relaxed)) {
      complete = online ? s.pending.TakeDue(frame, async::NowMs(), rpo::live::Ready, rpo::live::HeldUntil)
                        : s.pending.TakeDue(frame, async::NowMs());
    }
    if (g_on.load(std::memory_order_relaxed)) {
      due = s.schedule.Due(doa4::intro_skip::Frames());  // {0xA/1, 9/0} or empty
      if (!due.empty()) {
        if (const auto n = s.live.AtSignin()) due.insert(due.begin() + 1, *n);  // late order: right after 0xA/1
      }
      live_now = s.live.AtFrame(s.live_listener.load(std::memory_order_acquire));  // boot order
    }
    if (g_diag.load(std::memory_order_relaxed)) {
      SampleFixed(s.ui_word, kUiWord, out);
      SampleFixed(s.busy_word, kBusyWord, out);
      SampleFixed(s.screen_next, kScreenNext, out);
      SampleFixed(s.stats_state, kStatsBlock, out);
      SampleViews(s.stats_views, out);
      SampleFixed(s.mgr, kManagerPtr, out);
      std::string why16, why4380;
      const std::optional<uint32_t> m16 = s.mgr.off ? std::nullopt : ManagerWord(16, why16);
      const std::optional<uint32_t> m4380 = s.mgr.off ? std::nullopt : ManagerWord(4336 + 44, why4380);
      if (!s.mgr.off) {
        Sample(s.mgr16, m16, why16, out);
        Sample(s.mgr4380, m4380, why4380, out);
        std::string why7;
        const std::optional<uint32_t> r7 = Route7(why7);
        Sample(s.route7, r7, why7, out);
      }
      SampleRoom(s, m16, out);  // Task 7 round 3b, part D
    }
  }
  Emit(out);
  // Ledger ruling R94: a hosted session's put that failed is put again here, at a later frame step than its first try
  // (before this step's completions, so a put that fails inside one of them is tried at the next step), with no lock of
  // the stand-in held. One line per try:
  //   stand-in session_create: put again id=<16 hex> try <n> -> <written|failed: <reason>>
  if (g_on.load(std::memory_order_relaxed) && s.putter) {
    if (const std::optional<session::Putter::Attempt> a = s.putter->Step(frame)) {
      rp::LogLine(fmt::format("stand-in session_create: put again id={} try {} -> {}", session::IdText(a->id),
                              a->tries, a->status.ok ? std::string("written") : "failed: " + a->status.reason));
    }
  }
  // Task 7 round 3b, second half (R94): the QoS data's put that failed, put again the same way. One line per try:
  //   stand-in qos_listen: put again id=<16 hex> try <n> -> <written|failed: <reason>>
  if (g_on.load(std::memory_order_relaxed) && s.qos_putter) {
    if (const std::optional<session::Putter::Attempt> a = s.qos_putter->Step(frame)) {
      rp::LogLine(fmt::format("stand-in qos_listen: put again id={} try {} -> {}", session::IdText(a->id), a->tries,
                              a->status.ok ? std::string("written") : "failed: " + a->status.reason));
    }
  }
  // Round 4: the requests due now, completed on this thread (the main thread, before the game's frame function), with
  // State::mu released. Round 3b (review M-a): t_completing marks this thread as the completing one meanwhile.
  t_completing = true;
  for (const async::Request& r : complete) Complete(r, frame);
  t_completing = false;
  if (live_now) Broadcast({*live_now}, " (a Live listener exists)");
  if (!due.empty()) {
    // Before the 0xA/1 is queued: a state call made after the game takes it sees the flag (the queue's lock orders the
    // store before the game's dequeue; SigninState loads it with acquire).
    s.signin_delivered.store(true, std::memory_order_release);
    Broadcast(due, fmt::format(" (+{} frames)", kSigninUiDelay));
  }
  if (online && rpo::live::TakeInviteAcceptedNotify()) {
    Broadcast({Notification{kNotifyLiveInviteAccepted, 0u}}, " (friends invite join)");
  }
}

bool DiagOn() { return g_diag.load(std::memory_order_relaxed); }
bool BindRemapped() {
  return rpo::live::BindRemappedFor(g_on.load(std::memory_order_acquire), g_online.load(std::memory_order_acquire),
                                    rpo::live::Started());
}
void ScreenUpdate(uint32_t r3, uint32_t r4, uint32_t lr) { AtScreenUpdate(r3, r4, lr); }
void Entry(const char* function, uint32_t r3, uint32_t r4, uint32_t lr) { AtEntry(function, r3, r4, lr); }
void StatsMachine() { AtStatsMachine(); }

// ---- completions and rollback (rp_live.h; rp_async.h Delivered decides) ----

void RollbackHead(uint32_t tick) {
  State& s = St();
  std::lock_guard<std::mutex> olock(s.overlapped_mu);
  s.delivered.Head(tick);
}

void RollbackOff() {
  State& s = St();
  std::lock_guard<std::mutex> olock(s.overlapped_mu);
  s.delivered.Off();
}

//   stand-in async done again after a rollback to <tick>: <app>:<message> @<overlapped> -> 0x<code>
// One whose overlapped does not read pending needs nothing: the request itself was undone, and the game starts it again.
// One with a newer request in the queue is completed by that.
void RollbackLoaded(uint32_t cut_tick) {
  State& s = St();
  std::vector<async::Delivered::Entry> again;
  {
    std::lock_guard<std::mutex> olock(s.overlapped_mu);
    for (const async::Delivered::Entry& e : s.delivered.Undone(cut_tick)) {
      if (!Readable(e.overlapped, kOverlappedSize) ||
          rex::kernel::XOverlappedGetResult(Host(e.overlapped)) != async::kPending) {
        continue;
      }
      {
        std::lock_guard<std::mutex> lock(s.mu);
        if (s.pending.Has(e.overlapped)) continue;
      }
      if (!CompleteOverlapped(e.overlapped, e.c.result, e.c.extended, e.c.length)) continue;
      s.delivered.Note(e.app, e.message, e.overlapped, e.c);
      again.push_back(e);
    }
  }
  for (const async::Delivered::Entry& e : again) {
    rp::LogLine(fmt::format("stand-in async done again after a rollback to {}: {:X}:{:08X} @{} -> {:#x}", cut_tick, e.app,
                            e.message, Hex8(e.overlapped), e.c.result));
  }
}

}  // namespace doa4::rp::live

// ---- Hooks on the game's functions (diagnostics only; without DOA4_RP_DIAG=1 each only calls through) ----
// Each exists in the generated code as an entry the build can hook (DEFINE_REX_FUNC, listed in PPCFuncMappings):
// sub_824A69A8 recomp.15.cpp:29462 (reached only through the function table), sub_824A6218 :28383, sub_824A61A8 :28324
// (both tail-called from sub_824A69A8 and called from elsewhere); sub_8243F070 recomp.11.cpp:54387 (init.cpp
// :3001), called from sub_8243FBD0 at recomp.11.cpp:57750 (loc_824407C0: right after the stats results are taken in
// and sub_8243F738 finds no view left to read) and :57988 (round 3).

REX_HOOK_RAW(sub_824A69A8) {
  if (doa4::rp::live::DiagOn()) doa4::rp::live::ScreenUpdate(ctx.r3.u32, ctx.r4.u32, uint32_t(ctx.lr));
  __imp__sub_824A69A8(ctx, base);
}

REX_HOOK_RAW(sub_824A6218) {
  if (doa4::rp::live::DiagOn()) doa4::rp::live::Entry("sub_824A6218", ctx.r3.u32, ctx.r4.u32, uint32_t(ctx.lr));
  __imp__sub_824A6218(ctx, base);
}

REX_HOOK_RAW(sub_8243F070) {
  if (doa4::rp::live::DiagOn()) doa4::rp::live::Entry("sub_8243F070", ctx.r3.u32, ctx.r4.u32, uint32_t(ctx.lr));
  __imp__sub_8243F070(ctx, base);
}

// Round 4: sub_8243FBD0, the stats reader's state machine (recomp.11.cpp:56035, init.cpp mapping), called once a frame
// from sub_82449EA8 (recomp.12.cpp:4405): the thread it runs on (watch FBD0.thread).
REX_HOOK_RAW(sub_8243FBD0) {
  if (doa4::rp::live::DiagOn()) doa4::rp::live::StatsMachine();
  __imp__sub_8243FBD0(ctx, base);
}

REX_HOOK_RAW(sub_824A61A8) {
  if (doa4::rp::live::DiagOn()) doa4::rp::live::Entry("sub_824A61A8", ctx.r3.u32, ctx.r4.u32, uint32_t(ctx.lr));
  __imp__sub_824A61A8(ctx, base);
}

// Default online lobby settings (recomp.0.cpp:51761): Single Match (mode 0, type 0), 60s time limit (3),
// Best of 5 / first to 3 rounds (2), Largest life gauge (4). Vanilla defaults are 99s (4), Bo3 (1), Normal (2).
REX_HOOK_RAW(sub_82306DF0) {
  __imp__sub_82306DF0(ctx, base);
  const uint32_t dst = ctx.r3.u32;
  if (dst != 0) {
    DOA4_RB_ANNOUNCE(base + dst + 33, 1);
    base[dst + 33] = 0;  // Match mode: Winner Stays
    DOA4_RB_ANNOUNCE(base + dst + 34, 1);
    base[dst + 34] = 0;  // Match type: Single Match
    DOA4_RB_ANNOUNCE(base + dst + 35, 1);
    base[dst + 35] = 3;  // Time limit: 60s
    DOA4_RB_ANNOUNCE(base + dst + 36, 1);
    base[dst + 36] = 2;  // Match point: 3 rounds (Best of 5)
    DOA4_RB_ANNOUNCE(base + dst + 37, 1);
    base[dst + 37] = 4;  // Life gauge: Largest
  }
}
