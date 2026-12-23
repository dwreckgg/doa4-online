// Host test of the rollback exe's flows (src/rollback/rb_fiber.h; rollback savestate core, Stage 3, T13; design 6.7,
// plan R-14, M11; ledger R166). Built by run_rb_fiber_test.bat with clang-cl (no CMake, no SDK): it compiles
// src/rollback/rb_fiber.cpp and src/rollback/rb_fiber_switch.cpp, which call only Windows and the C++ library. Every
// group really switches stacks. Groups:
//   (0) the initial state, read before any other call (observation 0850): no flow, no count, no headroom;
//   (c) inside each flow the TIB's StackBase / StackLimit equal that flow's bounds; back on the initial flow, the
//       thread's own;
//   (a) two flows ping-pong 1,000 times through doa4_rb_switch_stacks itself: a naked helper (rbt_switch_with_regs)
//       loads rbx rbp rsi rdi r12-r15, xmm6-xmm15, MXCSR (control bits other than the default) and the x87 control
//       word from a block, calls the routine and stores them back; the other flow loads a DIFFERENT pattern into every
//       one of them before it switches back (the clobber in the callee's tree, observation 0864); every value read
//       back equals the value set, on both sides; the peer's hop count shows both sides ran;
//   (h) at FlowStart's entry rsp is 8 mod 16, the home area [rsp + 8, rsp + 40) lies inside the block, and the slot
//       FlowStart returns to holds 0;
//   (g2) FlowResumable (the switch's guard) at its edges: rsp at limit and at base - kSavedSize pass, one slot past
//       either fails, a zero saved return fails, an initial flow with no saved bounds fails;
//   (b) the guard in a CHILD PROCESS (this exe started again with --child=<case>, its output in a file under TEMP, 30 s
//       limit): rsp below the block, rsp + kSavedSize past the base, a zero saved return, an initial flow's rsp outside
//       its saved bounds: each exits 3 (abort) with the guard's ERROR line, reason "frame"; a flow another thread is
//       on (fix 1, K1): exits 3 with reason "running"; a valid switch exits 0 (the route's own control); an entry that
//       returns exits 3 with FlowStart's line; an access violation on a flow reaches the process's top-level filter
//       (FlowStart's __except, as a Win32 fiber's start routine has one) and exits 0xC0000005; a thread stop thrown on
//       a flow ends the process with 0xE06D7363 when nothing catches it there (control "stop_raw"), and with
//       doa4::FiberBodyStopped it reaches the initial flow, which throws it again on the thread's own stack ("stop");
//   (k) FlowDelete and the free list: a suspended flow goes on the list and FlowCreate takes it back (same block);
//       refusals (initial, running, already free); a failed allocation returns null and counts nothing;
//   (d) SaveFibers, run on, LoadFibers, switch: it resumes from the saved point with the saved values; three hops
//       (save, load, save gives an equal snapshot; the same snapshot loaded twice); membership varied across hops
//       (observation 0870): a flow made after the save is reset (e) and restored by a later snapshot that holds it,
//       and a flow deleted after the save comes back off the free list;
//   (e) the reset state of a flow made after the save: initial frame in its own block, new serial, user_flag 0, no
//       owner; its entry starts afresh;
//   (i) reuse-then-load (M11): A restarted after the save (FIX 7's path), LoadFibers gives back A's stack bytes, rsp,
//       serial and user_flag, and A resumes from the saved point;
//   (g) FlowRestart keeps the block's address, takes a new serial, clears user_flag, counts kDel then kNew through
//       the counting seam; refusals (initial, running); (i2), (c2), (p): fix 1's groups, described above TestFpStart;
//   (f) SaveFibers and LoadFibers refuse while a non-initial flow runs on the calling thread (kRunningHere) or on
//       another thread (kRunningOther), with the running flow's serial; then a switch to a flow owned by the other
//       thread is counted (cross_thread) and logged once;
//   (s) GetFiberStats: counts and the headroom (lowest saved rsp minus limit) after the groups above.
// A watchdog ends the program with a FAIL line and the FAILED summary when it runs over 120 s.

#include "../../src/doa4_fiber_stop.h"
#include "../../src/rollback/rb_fiber.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <xmmintrin.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using doa4::rb::FiberRefusal;
using doa4::rb::FiberSnapshot;
using doa4::rb::FiberStats;
using doa4::rb::FlowEvent;
using doa4::rb::FlowStack;
using doa4::rb::kSavedReturn;
using doa4::rb::kSavedSize;
using doa4::rb::kStartRspBelowBase;

namespace {

std::atomic<int> g_checks{0};
std::atomic<int> g_failures{0};
std::atomic<bool> g_done{false};

void Check(const char* name, bool ok) {
  g_checks.fetch_add(1);
  if (!ok) g_failures.fetch_add(1);
  std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
  std::fflush(stdout);
}

void Group(const char* name) {
  std::printf("group: %s\n", name);
  std::fflush(stdout);
}

void Watchdog() {
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(120);
  while (!g_done.load()) {
    if (std::chrono::steady_clock::now() > end) {
      std::printf("FAIL watchdog: the test ran over 120 s\n");
      std::printf("FAILED: %d checks, %d failures\n", g_checks.load() + 1, g_failures.load() + 1);
      std::fflush(stdout);
      std::_Exit(1);
    }
    Sleep(50);
  }
}

// ---- seams ------------------------------------------------------------------------------------------------------------
std::mutex g_seam_mu;
std::vector<FlowEvent> g_events;
std::string g_log;

void TestCount(FlowEvent e) {
  std::lock_guard<std::mutex> lk(g_seam_mu);
  g_events.push_back(e);
}
void TestLog(const char* line) {
  std::lock_guard<std::mutex> lk(g_seam_mu);
  g_log += line;
  g_log += '\n';
}
size_t LogCount(const char* needle) {
  std::lock_guard<std::mutex> lk(g_seam_mu);
  size_t n = 0;
  for (size_t at = g_log.find(needle); at != std::string::npos; at = g_log.find(needle, at + 1)) ++n;
  return n;
}

NT_TIB* Tib() { return reinterpret_cast<NT_TIB*>(NtCurrentTeb()); }

uintptr_t InitialRsp(const FlowStack* f) { return f->base - kStartRspBelowBase - kSavedSize; }
uint64_t SavedReturn(uintptr_t rsp) { return *reinterpret_cast<const uint64_t*>(rsp + kSavedReturn); }

// ---- (a) the register helper ------------------------------------------------------------------------------------------
struct alignas(16) RegBlock {
  uint64_t gpr[8];   // rbx rbp rsi rdi r12 r13 r14 r15
  uint64_t xmm[20];  // xmm6..xmm15, two words each
  uint32_t mxcsr;
  uint16_t fcw;
  uint16_t pad;
  uint64_t pad2;
};
static_assert(offsetof(RegBlock, xmm) == 64, "helper offsets");
static_assert(offsetof(RegBlock, mxcsr) == 224, "helper offsets");
static_assert(offsetof(RegBlock, fcw) == 228, "helper offsets");

}  // namespace

// rcx = in, rdx = out, r8 = from_rsp, r9 = to_rsp. Keeps its caller's callee-saved registers, MXCSR and control word
// (pushes and a 216-byte frame: shadow 0-31, out 40, MXCSR 48, control word 52, xmm6-xmm15 56-215); loads `in`, calls
// doa4_rb_switch_stacks(from_rsp, to_rsp) with rsp 0 mod 16, stores every register into `out` the moment it returns.
extern "C" __attribute__((naked)) void rbt_switch_with_regs(const RegBlock* /*in*/, RegBlock* /*out*/,
                                                            uintptr_t* /*from_rsp*/, uintptr_t /*to_rsp*/) {
  __asm__ volatile(
      "pushq %rbp\n\t"
      "pushq %rbx\n\t"
      "pushq %rsi\n\t"
      "pushq %rdi\n\t"
      "pushq %r12\n\t"
      "pushq %r13\n\t"
      "pushq %r14\n\t"
      "pushq %r15\n\t"
      "subq $216, %rsp\n\t"
      "movdqu %xmm6, 56(%rsp)\n\t"
      "movdqu %xmm7, 72(%rsp)\n\t"
      "movdqu %xmm8, 88(%rsp)\n\t"
      "movdqu %xmm9, 104(%rsp)\n\t"
      "movdqu %xmm10, 120(%rsp)\n\t"
      "movdqu %xmm11, 136(%rsp)\n\t"
      "movdqu %xmm12, 152(%rsp)\n\t"
      "movdqu %xmm13, 168(%rsp)\n\t"
      "movdqu %xmm14, 184(%rsp)\n\t"
      "movdqu %xmm15, 200(%rsp)\n\t"
      "stmxcsr 48(%rsp)\n\t"
      "fnstcw 52(%rsp)\n\t"
      "movq %rdx, 40(%rsp)\n\t"
      "movq %rcx, %rax\n\t"
      "movq %r8, %rcx\n\t"
      "movq %r9, %rdx\n\t"
      "movq 0(%rax), %rbx\n\t"
      "movq 8(%rax), %rbp\n\t"
      "movq 16(%rax), %rsi\n\t"
      "movq 24(%rax), %rdi\n\t"
      "movq 32(%rax), %r12\n\t"
      "movq 40(%rax), %r13\n\t"
      "movq 48(%rax), %r14\n\t"
      "movq 56(%rax), %r15\n\t"
      "movdqu 64(%rax), %xmm6\n\t"
      "movdqu 80(%rax), %xmm7\n\t"
      "movdqu 96(%rax), %xmm8\n\t"
      "movdqu 112(%rax), %xmm9\n\t"
      "movdqu 128(%rax), %xmm10\n\t"
      "movdqu 144(%rax), %xmm11\n\t"
      "movdqu 160(%rax), %xmm12\n\t"
      "movdqu 176(%rax), %xmm13\n\t"
      "movdqu 192(%rax), %xmm14\n\t"
      "movdqu 208(%rax), %xmm15\n\t"
      "ldmxcsr 224(%rax)\n\t"
      "fldcw 228(%rax)\n\t"
      "callq doa4_rb_switch_stacks\n\t"
      "movq 40(%rsp), %rax\n\t"
      "movq %rbx, 0(%rax)\n\t"
      "movq %rbp, 8(%rax)\n\t"
      "movq %rsi, 16(%rax)\n\t"
      "movq %rdi, 24(%rax)\n\t"
      "movq %r12, 32(%rax)\n\t"
      "movq %r13, 40(%rax)\n\t"
      "movq %r14, 48(%rax)\n\t"
      "movq %r15, 56(%rax)\n\t"
      "movdqu %xmm6, 64(%rax)\n\t"
      "movdqu %xmm7, 80(%rax)\n\t"
      "movdqu %xmm8, 96(%rax)\n\t"
      "movdqu %xmm9, 112(%rax)\n\t"
      "movdqu %xmm10, 128(%rax)\n\t"
      "movdqu %xmm11, 144(%rax)\n\t"
      "movdqu %xmm12, 160(%rax)\n\t"
      "movdqu %xmm13, 176(%rax)\n\t"
      "movdqu %xmm14, 192(%rax)\n\t"
      "movdqu %xmm15, 208(%rax)\n\t"
      "stmxcsr 224(%rax)\n\t"
      "fnstcw 228(%rax)\n\t"
      "ldmxcsr 48(%rsp)\n\t"
      "fldcw 52(%rsp)\n\t"
      "movdqu 56(%rsp), %xmm6\n\t"
      "movdqu 72(%rsp), %xmm7\n\t"
      "movdqu 88(%rsp), %xmm8\n\t"
      "movdqu 104(%rsp), %xmm9\n\t"
      "movdqu 120(%rsp), %xmm10\n\t"
      "movdqu 136(%rsp), %xmm11\n\t"
      "movdqu 152(%rsp), %xmm12\n\t"
      "movdqu 168(%rsp), %xmm13\n\t"
      "movdqu 184(%rsp), %xmm14\n\t"
      "movdqu 200(%rsp), %xmm15\n\t"
      "addq $216, %rsp\n\t"
      "popq %r15\n\t"
      "popq %r14\n\t"
      "popq %r13\n\t"
      "popq %r12\n\t"
      "popq %rdi\n\t"
      "popq %rsi\n\t"
      "popq %rbx\n\t"
      "popq %rbp\n\t"
      "retq\n\t");
}

namespace {

constexpr int kHops = 1000;
const char* const kRegNames[20] = {"rbx", "rbp", "rsi", "rdi", "r12", "r13", "r14", "r15", "xmm6", "xmm7",
                                   "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15", "MXCSR",
                                   "x87 control word"};

// side 0 (the initial flow) and side 1 (the peer) never share a value; MXCSR keeps every exception masked and sets
// rounding / FZ / DAZ bits other than the default 0x1F80; the control word keeps every exception masked and sets
// precision / rounding other than the default 0x027F.
void MakePattern(int side, int i, RegBlock* b) {
  for (int j = 0; j < 8; ++j)
    b->gpr[j] = (side ? 0xB000000000000000ull : 0xA000000000000000ull) | (uint64_t(i) << 16) | (uint64_t(j) << 8) | 0x11u;
  for (int j = 0; j < 20; ++j)
    b->xmm[j] = (side ? 0xBB00000000000000ull : 0xAA00000000000000ull) | (uint64_t(i) << 20) | (uint64_t(j) << 4) | 0x5u;
  static const uint32_t kMx[2][2] = {{0x7F80u, 0x9FC0u}, {0x3F80u, 0x5F80u}};
  static const uint16_t kCw[2][2] = {{0x0F7Fu, 0x077Fu}, {0x0B7Fu, 0x037Fu}};
  b->mxcsr = kMx[side][i & 1];
  b->fcw = kCw[side][i & 1];
  b->pad = 0;
  b->pad2 = 0;
}

// Per register: the hops whose value read back differs from the value set. No library call (it runs while the TIB
// still holds the other flow's bounds).
void Tally(const RegBlock& in, const RegBlock& out, int* mismatches) {
  for (int j = 0; j < 8; ++j) mismatches[j] += in.gpr[j] != out.gpr[j];
  for (int j = 0; j < 10; ++j) mismatches[8 + j] += in.xmm[2 * j] != out.xmm[2 * j] || in.xmm[2 * j + 1] != out.xmm[2 * j + 1];
  mismatches[18] += in.mxcsr != out.mxcsr;
  mismatches[19] += in.fcw != out.fcw;
}

struct PingPong {
  FlowStack* main = nullptr;
  FlowStack* peer = nullptr;
  int peer_hops = 0;
  int main_hops = 0;
  int mm_main[20] = {};
  int mm_peer[20] = {};
};

void PeerEntry(void* arg) {
  PingPong* pp = static_cast<PingPong*>(arg);
  RegBlock in{}, out{};
  for (int i = 0; i < kHops; ++i) {
    MakePattern(1, i, &in);
    rbt_switch_with_regs(&in, &out, &pp->peer->rsp, pp->main->rsp);
    Tally(in, out, pp->mm_peer);
    ++pp->peer_hops;
  }
  for (;;) doa4::rb::SwitchTo(pp->main);
}

// ---- small flow bodies ------------------------------------------------------------------------------------------------
// Returns to `back` at once, every time it is resumed.
void BackEntry(void* arg) {
  for (;;) doa4::rb::SwitchTo(static_cast<FlowStack*>(arg));
}

// (c): records the TIB's bounds seen inside the flow, then goes back.
struct TibProbe {
  FlowStack* back = nullptr;
  uintptr_t base = 0, limit = 0;
  uintptr_t local = 0;
};
void TibEntry(void* arg) {
  TibProbe* p = static_cast<TibProbe*>(arg);
  for (;;) {
    volatile int here = 0;
    p->base = reinterpret_cast<uintptr_t>(Tib()->StackBase);
    p->limit = reinterpret_cast<uintptr_t>(Tib()->StackLimit);
    p->local = reinterpret_cast<uintptr_t>(&here);
    doa4::rb::SwitchTo(p->back);
  }
}

// (d), (e), (i): a flow with state on its own stack. Each resume adds 10 to a stack local and 1 to every byte of a
// stack array, records them, and goes back; `starts` counts the entry's runs from its top.
struct Stepper {
  FlowStack* back = nullptr;
  volatile int starts = 0;
  volatile int seen = 0;
  volatile unsigned sum = 0;
};
void StepEntry(void* arg) {
  Stepper* s = static_cast<Stepper*>(arg);
  s->starts = s->starts + 1;
  volatile int local = 1;
  volatile uint8_t bytes[512];
  for (int i = 0; i < 512; ++i) bytes[i] = uint8_t(i);
  for (;;) {
    unsigned sum = 0;
    for (int i = 0; i < 512; ++i) sum += bytes[i];
    s->seen = local;
    s->sum = sum;
    doa4::rb::SwitchTo(s->back);
    local = local + 10;
    for (int i = 0; i < 512; ++i) bytes[i] = uint8_t(bytes[i] + 1);
  }
}
unsigned SumAfter(int resumes) {  // the sum StepEntry records after `resumes` resumes past its first switch
  unsigned sum = 0;
  for (int i = 0; i < 512; ++i) sum += uint8_t(i + resumes);
  return sum;
}

// (f): calls SaveFibers and LoadFibers while it is the running flow, then goes back.
struct InsideProbe {
  FlowStack* back = nullptr;
  bool saved = true, loaded = true;
  FiberRefusal save_why = FiberRefusal::kNone, load_why = FiberRefusal::kNone;
  uint64_t refused_serial = 0;
  bool delete_self = true, restart_self = true;
};
void InsideEntry(void* arg) {
  InsideProbe* p = static_cast<InsideProbe*>(arg);
  FiberSnapshot snap;
  p->saved = doa4::rb::SaveFibers(&snap);
  p->save_why = snap.refusal;
  p->refused_serial = snap.refused_serial;
  FiberSnapshot empty;
  p->loaded = doa4::rb::LoadFibers(empty, &p->load_why);
  p->delete_self = doa4::rb::FlowDelete(doa4::rb::CurrentFlow());
  p->restart_self = doa4::rb::FlowRestart(doa4::rb::CurrentFlow(), &BackEntry, p->back);
  for (;;) doa4::rb::SwitchTo(p->back);
}

// (h): FlowStart has recorded its entry rsp before this runs; go back.
// (b), child: see ChildMain.

bool SameSnapshot(const FiberSnapshot& a, const FiberSnapshot& b) {
  if (a.flows.size() != b.flows.size() || a.flows.empty()) return false;
  for (size_t i = 0; i < a.flows.size(); ++i) {
    const auto& x = a.flows[i];
    const auto& y = b.flows[i];
    if (x.flow != y.flow || x.serial != y.serial || x.rsp != y.rsp || x.owner != y.owner || x.user_flag != y.user_flag ||
        x.entry != y.entry || x.arg != y.arg || x.stack != y.stack || x.stack.empty())
      return false;
  }
  return true;
}
const FiberSnapshot::Flow* Find(const FiberSnapshot& s, const FlowStack* f) {
  for (const auto& e : s.flows)
    if (e.flow == f) return &e;
  return nullptr;
}

// ---- (b) child processes ----------------------------------------------------------------------------------------------
struct ChildResult {
  bool started = false;
  bool timed_out = false;
  DWORD code = 0;
  std::string out;
};

ChildResult RunChild(const char* scenario) {
  ChildResult r;
  wchar_t exe[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  wchar_t tmp[MAX_PATH] = {};
  GetTempPathW(MAX_PATH, tmp);
  std::wstring wscen;
  for (const char* c = scenario; *c; ++c) wscen += wchar_t(*c);
  const std::wstring path = std::wstring(tmp) + L"rb_fiber_child_" + wscen + L".txt";
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return r;
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = nullptr;
  si.hStdOutput = file;
  si.hStdError = file;
  std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --child=" + wscen;
  PROCESS_INFORMATION pi{};
  const BOOL ok = CreateProcessW(exe, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
  CloseHandle(file);
  if (!ok) return r;
  r.started = true;
  if (WaitForSingleObject(pi.hProcess, 30000) != WAIT_OBJECT_0) {
    r.timed_out = true;
    TerminateProcess(pi.hProcess, 99);
    WaitForSingleObject(pi.hProcess, 5000);
  }
  GetExitCodeProcess(pi.hProcess, &r.code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  std::FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"rb") == 0 && f != nullptr) {
    char buf[4096];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) r.out.append(buf, n);
    std::fclose(f);
  }
  return r;
}

LONG WINAPI MarkerFilter(EXCEPTION_POINTERS* info) {
  std::fprintf(stderr, "child: top-level filter ran, code %08lX\n", info->ExceptionRecord->ExceptionCode);
  std::fflush(stderr);
  return EXCEPTION_EXECUTE_HANDLER;
}

void AvEntry(void*) {
  volatile int* p = nullptr;
  *p = 1;
}
void ReturnEntry(void*) {}

// Children "stop_raw" and "stop": the SDK's way to end a thread (a throw caught at the thread's entry) met on a flow.
// GuestStop stands for rex::ThreadStop; StopGuest for a guest body whose kernel call throws, two frames down.
struct GuestStop {
  int exit_code = 0;
};
std::atomic<bool> g_stop_pending{false};
int g_stop_code = 0;
std::atomic<int> g_stop_unwound{0};
struct CountUnwind {
  ~CountUnwind() { g_stop_unwound.fetch_add(1); }
};
__declspec(noinline) void StopKernelCall() { throw GuestStop{7}; }
__declspec(noinline) void StopGuest() {
  CountUnwind frame;
  StopKernelCall();
}
void StopRawEntry(void*) { StopGuest(); }
void StopEntry(void* arg) {
  int code = 0;
  if (doa4::FiberBodyStopped<GuestStop>([] { StopGuest(); }, &code)) {
    g_stop_code = code;
    g_stop_pending.store(true);
  }
  for (;;) doa4::rb::SwitchTo(static_cast<FlowStack*>(arg));  // the park loop of GuestFiberProc
}
// The thread's entry: runs the "title" on the initial flow, which switches to the flow that is stopped.
int ChildStop(FlowStack* f) {
  try {
    doa4::rb::SwitchTo(f);
    if (g_stop_pending.load()) throw GuestStop{g_stop_code};  // DoFiberSwap, after its switch
  } catch (const GuestStop& stop) {
    std::printf("child stop: caught at the thread's entry, code %d, %d frame unwound, in flight %d\n", stop.exit_code,
                g_stop_unwound.load(), std::uncaught_exceptions());
  }
  std::printf("child stop back on the initial flow\n");
  std::fflush(stdout);
  return 0;
}
void CorruptInitialEntry(void* arg) {
  FlowStack* init = static_cast<FlowStack*>(arg);
  init->rsp = init->limit - 4096;  // below the initial flow's saved bounds
  doa4::rb::SwitchTo(init);
}

// Child "running" (T13 fix 1, K1, review I1): thread T runs flow Q, Q switches out once (a real saved frame) and T
// resumes it, so T is on Q with Q's saved frame still intact below T's call-free spin: the frame guard passes it (the
// I1 shape: a stale but well-formed saved rsp). The main thread then switches to Q. The guard must refuse it (abort,
// reason "running"); without the check the main thread resumes Q while T is on it: Q's resume point runs a second
// time (this exits 4).
struct RunningCtx {
  std::atomic<int> phase{0};    // 1: T is on Q (resumed); 9: T could not make Q
  std::atomic<int> resumes{0};  // Q's returns from its first switch-out
  FlowStack* q = nullptr;
  FlowStack* t_init = nullptr;
};
RunningCtx g_running;
void RunningQEntry(void*) {
  doa4::rb::SwitchTo(g_running.t_init);  // the switch-out: Q's frame saved
  if (g_running.resumes.fetch_add(1) != 0) {
    std::printf("child running: Q resumed a second time while thread T is on it (two threads on one stack)\n");
    std::fflush(stdout);
    std::_Exit(4);
  }
  g_running.phase.store(1);
  // T stays on Q until the process ends: an atomic load (forward progress) and no call, so Q's saved frame below stays
  // as it was.
  while (g_running.phase.load() != 2) {
  }
}
void RunningThread() {
  g_running.t_init = doa4::rb::ConvertThread();
  g_running.q = doa4::rb::FlowCreate(&RunningQEntry, nullptr);
  if (g_running.q == nullptr) {
    g_running.phase.store(9);
    return;
  }
  doa4::rb::SwitchTo(g_running.q);  // Q's first run: it switches straight back
  doa4::rb::SwitchTo(g_running.q);  // Q resumed on T: it stays
}
int ChildRunning() {
  std::thread(RunningThread).detach();  // never joined: a joinable std::thread at exit would abort (exit 3) itself
  while (g_running.phase.load() == 0) Sleep(1);
  if (g_running.phase.load() != 1) {
    std::printf("child running: no flow Q\n");
    return 22;
  }
  std::printf("child running: Q is running on thread T (running %d); switching to it from the main thread\n",
              int(g_running.q->running.load()));
  std::fflush(stdout);
  doa4::rb::SwitchTo(g_running.q);
  std::printf("child running back on the initial flow\n");
  std::fflush(stdout);
  return 0;
}

int ChildMain(const char* scenario) {
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
  _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
  std::printf("child %s start\n", scenario);
  std::fflush(stdout);
  if (std::strcmp(scenario, "running") == 0) return ChildRunning();
  FlowStack* init = doa4::rb::ConvertThread();
  if (init == nullptr) {
    std::printf("child %s: no initial flow\n", scenario);
    return 20;
  }
  const std::string s = scenario;
  if (s == "av" || s == "stop" || s == "stop_raw") SetUnhandledExceptionFilter(&MarkerFilter);
  FlowStack* f = doa4::rb::FlowCreate(s == "av"       ? &AvEntry
                                      : s == "return" ? &ReturnEntry
                                      : s == "init"   ? &CorruptInitialEntry
                                      : s == "stop"   ? &StopEntry
                                      : s == "stop_raw" ? &StopRawEntry
                                                      : &BackEntry,
                                      init);
  if (f == nullptr) {
    std::printf("child %s: no flow\n", scenario);
    return 21;
  }
  if (s == "low") f->rsp = f->limit - 64;
  if (s == "high") f->rsp = f->base - kSavedSize + 8;
  if (s == "ret") *reinterpret_cast<uint64_t*>(f->rsp + kSavedReturn) = 0;
  if (s == "stop") return ChildStop(f);
  doa4::rb::SwitchTo(f);
  if (s == "ok") doa4::rb::SwitchTo(f);  // twice: a resumed flow, not only a first run
  std::printf("child %s back on the initial flow\n", scenario);
  std::fflush(stdout);
  return 0;
}

void CheckChild(const char* scenario, DWORD want, const char* want_text) {
  const ChildResult r = RunChild(scenario);
  std::printf("child %s: exit code %lu (0x%08lX)%s\n", scenario, r.code, r.code, r.timed_out ? ", TIMED OUT" : "");
  const std::string started = std::string("child ") + scenario + " start";
  const std::string back = std::string("child ") + scenario + " back on the initial flow";
  std::string name = std::string("(b) child ") + scenario + ": started, ran, exit code " + std::to_string(want) +
                     (want_text ? std::string(", output holds \"") + want_text + "\"" : std::string()) +
                     (want == 0 ? ", back on the initial flow" : ", never back on the initial flow");
  Check(name.c_str(), r.started && !r.timed_out && r.code == want && r.out.find(started) != std::string::npos &&
                          (want_text == nullptr || r.out.find(want_text) != std::string::npos) &&
                          ((want == 0) == (r.out.find(back) != std::string::npos)));
  if (r.code != want) std::printf("  child %s output:\n%s\n", scenario, r.out.c_str());
}

// ---- (f) a flow running on another thread -----------------------------------------------------------------------------
// T15 (K5): a suspended flow K and a snapshot taken before Q runs, for CanLoadFibers and the refused LoadFibers.
FlowStack* g_flow_k = nullptr;
FiberSnapshot g_before_q;
struct OtherCtx {
  std::atomic<int> phase{0};
  FlowStack* t_init = nullptr;
  FlowStack* q = nullptr;
  FlowStack* resume_back = nullptr;
  std::atomic<int> resumed{0};
};
void QEntry(void* arg) {
  OtherCtx* c = static_cast<OtherCtx*>(arg);
  c->phase.store(1);
  while (c->phase.load() != 2) Sleep(1);
  doa4::rb::SwitchTo(c->t_init);
  for (;;) {
    c->resumed.fetch_add(1);
    doa4::rb::SwitchTo(c->resume_back);
  }
}
void OtherThread(OtherCtx* c) {
  c->t_init = doa4::rb::ConvertThread();
  c->q = doa4::rb::FlowCreate(&QEntry, c);
  if (c->q == nullptr) {
    c->phase.store(9);
    return;
  }
  doa4::rb::SwitchTo(c->q);
  c->phase.store(3);
}

// ---- (c2) a flow that alters the TIB's bounds before it switches out (fix 1, K5, review M5) ---------------------------
struct TibAlter {
  FlowStack* back = nullptr;
  uintptr_t seen_base = 0, seen_limit = 0;  // the TIB's bounds at the top of each run, before the change
  int runs = 0;
};
void TibAlterEntry(void* arg) {
  TibAlter* p = static_cast<TibAlter*>(arg);
  for (;;) {
    NT_TIB* const t = Tib();
    p->seen_base = reinterpret_cast<uintptr_t>(t->StackBase);
    p->seen_limit = reinterpret_cast<uintptr_t>(t->StackLimit);
    // Still around this flow's few frames near the base: limit raised two pages, base lowered 16 bytes.
    t->StackLimit = reinterpret_cast<PVOID>(p->seen_limit + 0x2000);
    t->StackBase = reinterpret_cast<PVOID>(p->seen_base - 0x10);
    ++p->runs;
    doa4::rb::SwitchTo(p->back);
  }
}

uint16_t ReadFcw() {
  uint16_t cw = 0;
  __asm__ volatile("fnstcw %0" : "=m"(cw));
  return cw;
}
void SetFcw(uint16_t cw) { __asm__ volatile("fldcw %0" : : "m"(cw)); }

}  // namespace

// ---- (p) a flow entry whose FIRST instructions store MXCSR and the x87 control word (fix 1, K3, review I2): nothing
// between the switch routine's ldmxcsr / fldcw and here (FlowStart, CurrentFlow, RunEntry) touches either; then it
// continues in C++ as BackEntry (rcx, its argument, untouched; jmp keeps rsp 8 mod 16 for the body).
extern "C" {
volatile uint32_t rbt_entry_mxcsr = 0;
volatile uint16_t rbt_entry_fcw = 0;
void rbt_fp_entry_body(void* back) {
  for (;;) doa4::rb::SwitchTo(static_cast<FlowStack*>(back));
}
}
extern "C" __attribute__((naked)) void rbt_fp_entry(void* /*back*/) {
  __asm__ volatile(
      "stmxcsr rbt_entry_mxcsr(%rip)\n\t"
      "fnstcw rbt_entry_fcw(%rip)\n\t"
      "jmp rbt_fp_entry_body\n\t");
}

namespace {

// =======================================================================================================================
void TestInitialState() {
  Group("(0) the initial state, before any other call");
  const FiberStats s = doa4::rb::GetFiberStats();
  Check("(0) no flow, no count, no headroom before any call",
        s.flows == 0 && s.initial == 0 && s.free == 0 && s.created == 0 && s.restarted == 0 && s.cross_thread == 0 &&
            !s.have_headroom);
  FlowStack* cur = doa4::rb::CurrentFlow();
  FlowStack* init = doa4::rb::ConvertThread();
  Check("(0) CurrentFlow on an unconverted thread converts it: its initial flow, running, owned by this thread, and "
        "ConvertThread returns the same flow",
        cur != nullptr && cur == init && cur->is_initial && cur->block == nullptr && cur->running.load() &&
            cur->owner.load() == GetCurrentThreadId());
  Check("(0) one initial flow counted", doa4::rb::GetFiberStats().initial == 1);
  if (init != nullptr) {
    const uintptr_t before = init->rsp;
    doa4::rb::SwitchTo(init);
    Check("(0) SwitchTo the current flow does nothing (no switch-out recorded)", init->rsp == before);
  }
}

void TestTib() {
  Group("(c) the TIB's stack bounds inside each flow");
  const uintptr_t orig_base = reinterpret_cast<uintptr_t>(Tib()->StackBase);
  const uintptr_t orig_limit = reinterpret_cast<uintptr_t>(Tib()->StackLimit);
  FlowStack* init = doa4::rb::CurrentFlow();
  TibProbe p1, p2;
  p1.back = p2.back = init;
  FlowStack* f1 = doa4::rb::FlowCreate(&TibEntry, &p1);
  FlowStack* f2 = doa4::rb::FlowCreate(&TibEntry, &p2);
  Check("(c) two flows created", f1 != nullptr && f2 != nullptr && f1 != f2);
  if (f1 == nullptr || f2 == nullptr) return;
  Check("(c) block layout: limit = block + 4 KiB, base = limit + 1 MiB",
        f1->limit == reinterpret_cast<uintptr_t>(f1->block) + doa4::rb::kFlowGuardBytes &&
            f1->base == f1->limit + doa4::rb::kFlowStackBytes);
  MEMORY_BASIC_INFORMATION mb{};
  VirtualQuery(f1->block, &mb, sizeof(mb));
  const bool guard_noaccess = mb.Protect == PAGE_NOACCESS && mb.RegionSize == doa4::rb::kFlowGuardBytes;
  VirtualQuery(reinterpret_cast<void*>(f1->limit), &mb, sizeof(mb));
  Check("(c) the lowest 4 KiB is no-access, the 1 MiB above it committed read-write (R-14)",
        guard_noaccess && mb.State == MEM_COMMIT && mb.Protect == PAGE_READWRITE &&
            mb.RegionSize >= doa4::rb::kFlowStackBytes);
  doa4::rb::SwitchTo(f1);
  doa4::rb::SwitchTo(f2);
  Check("(c) inside flow 1 the TIB's StackBase / StackLimit are flow 1's bounds, and its locals lie inside them",
        p1.base == f1->base && p1.limit == f1->limit && p1.local > f1->limit && p1.local < f1->base);
  Check("(c) inside flow 2 the TIB holds flow 2's bounds (not flow 1's)",
        p2.base == f2->base && p2.limit == f2->limit && p2.local > f2->limit && p2.local < f2->base);
  Check("(c) back on the initial flow the TIB holds the thread's own bounds again",
        reinterpret_cast<uintptr_t>(Tib()->StackBase) == orig_base &&
            reinterpret_cast<uintptr_t>(Tib()->StackLimit) == orig_limit);
  Check("(c) the initial flow kept the thread's bounds at its switch-out", init->base == orig_base && init->limit == orig_limit);
  Check("(c) the flows' owner is this thread after their first run",
        f1->owner.load() == GetCurrentThreadId() && f2->owner.load() == GetCurrentThreadId());
}

void TestPingPong() {
  Group("(a) 1,000 hops; every callee-saved register set and read by assembly on both sides");
  PingPong pp;
  pp.main = doa4::rb::CurrentFlow();
  pp.peer = doa4::rb::FlowCreate(&PeerEntry, &pp);
  Check("(a) peer created", pp.peer != nullptr);
  if (pp.peer == nullptr) return;
  RegBlock a0{}, b0{};
  MakePattern(0, 0, &a0);
  MakePattern(1, 0, &b0);
  int differ = 0;
  for (int j = 0; j < 20; ++j) differ += a0.xmm[j] != b0.xmm[j];
  for (int j = 0; j < 8; ++j) differ += a0.gpr[j] != b0.gpr[j];
  differ += (a0.mxcsr != b0.mxcsr) + (a0.fcw != b0.fcw) + (a0.mxcsr != 0x1F80u) + (b0.mxcsr != 0x1F80u) +
            (a0.fcw != 0x027Fu) + (b0.fcw != 0x027Fu);
  Check("(a) fixture: the two sides' patterns differ in every register, and MXCSR / control word differ from the "
        "defaults",
        differ == 20 + 8 + 2 + 4);
  doa4::rb::SwitchTo(pp.peer);  // the peer's first run; it answers by the raw helper
  RegBlock in{}, out{};
  for (int i = 0; i < kHops; ++i) {
    MakePattern(0, i, &in);
    rbt_switch_with_regs(&in, &out, &pp.main->rsp, pp.peer->rsp);
    Tally(in, out, pp.mm_main);
    ++pp.main_hops;
  }
  // The peer's last SwitchTo(main) set the TIB and the current flow back to main's.
  Check("(a) both sides ran every hop (the peer resumed 1,000 times: the switch really switched)",
        pp.main_hops == kHops && pp.peer_hops == kHops);
  Check("(a) back on the initial flow: CurrentFlow and the TIB are the initial flow's",
        doa4::rb::CurrentFlow() == pp.main && reinterpret_cast<uintptr_t>(Tib()->StackBase) == pp.main->base);
  for (int side = 0; side < 2; ++side) {
    for (int j = 0; j < 20; ++j) {
      const int mm = side == 0 ? pp.mm_main[j] : pp.mm_peer[j];
      std::string name = std::string("(a) ") + kRegNames[j] + " read back equal on the " +
                         (side == 0 ? "initial flow" : "peer") + " side over 1,000 hops (" + std::to_string(mm) +
                         " differ)";
      Check(name.c_str(), mm == 0 && pp.peer_hops == kHops);
    }
  }
}

void TestStartRsp() {
  Group("(h) FlowStart's entry: rsp 8 mod 16, the home area inside the block, a zero return slot");
  FlowStack* init = doa4::rb::CurrentFlow();
  FlowStack* f = doa4::rb::FlowCreate(&BackEntry, init);
  Check("(h) flow created", f != nullptr);
  if (f == nullptr) return;
  Check("(h) the unstarted flow's saved rsp is base - 56 - 240, its saved return non-zero",
        f->rsp == InitialRsp(f) && SavedReturn(f->rsp) != 0);
  doa4::rb::SwitchTo(f);
  const uintptr_t r = f->start_rsp.load();
  Check("(h) FlowStart recorded its entry rsp", r != 0);
  Check("(h) rsp at FlowStart's entry is 8 mod 16", r % 16 == 8);
  Check("(h) the home area [rsp + 8, rsp + 40) lies inside [limit, base)", r + 8 >= f->limit && r + 40 <= f->base);
  Check("(h) the slot FlowStart returns to holds 0 (stack walks end there)",
        r >= f->limit && r + 8 <= f->base && *reinterpret_cast<const uint64_t*>(r) == 0);
}

void TestGuardEdges() {
  Group("(g2) FlowResumable at its edges");
  FlowStack* init = doa4::rb::CurrentFlow();
  FlowStack* f = doa4::rb::FlowCreate(&BackEntry, init);
  Check("(g2) flow created", f != nullptr);
  if (f == nullptr) return;
  const uintptr_t keep = f->rsp;
  Check("(g2) an unstarted flow is resumable", doa4::rb::FlowResumable(f));
  auto at = [&](uintptr_t rsp, uint64_t ret) {
    f->rsp = rsp;
    if (rsp >= f->limit && rsp + kSavedSize <= f->base) *reinterpret_cast<uint64_t*>(rsp + kSavedReturn) = ret;
    return doa4::rb::FlowResumable(f);
  };
  Check("(g2) rsp == limit passes", at(f->limit, 1));
  Check("(g2) rsp == limit - 8 fails", !at(f->limit - 8, 1));
  Check("(g2) rsp + kSavedSize == base passes", at(f->base - kSavedSize, 1));
  Check("(g2) rsp + kSavedSize == base + 8 fails", !at(f->base - kSavedSize + 8, 1));
  Check("(g2) a zero saved return fails (rsp inside)", !at(f->limit + 4096, 0));
  Check("(g2) the same frame with a non-zero return passes (the control)", at(f->limit + 4096, 1));
  f->rsp = keep;
  doa4::rb::FlowRestart(f, &BackEntry, init);  // a clean frame again
  FlowStack bare;
  bare.is_initial = true;
  bare.rsp = 0x1000;
  Check("(g2) an initial flow with no saved bounds (never switched out) fails", !doa4::rb::FlowResumable(&bare));
  Check("(g2) the initial flow of this thread, switched out before, has bounds holding its saved rsp",
        init->limit != 0 && init->base > init->limit && init->rsp >= init->limit && init->rsp < init->base);
}

void TestChildren() {
  Group("(b) the guard, FlowStart and the top-level filter, in child processes");
  CheckChild("ok", 0, nullptr);
  // Each refusal names its reason (fix 1, K1): "frame" for the saved frame's bounds and return, "running" for a flow
  // another thread is on.
  CheckChild("low", 3, "cannot be resumed (frame)");
  CheckChild("high", 3, "cannot be resumed (frame)");
  CheckChild("ret", 3, "cannot be resumed (frame)");
  CheckChild("init", 3, "cannot be resumed (frame)");
  CheckChild("running", 3, "cannot be resumed (running)");
  CheckChild("return", 3, "[rb] fiber entry returned");
  CheckChild("av", 0xC0000005u, "child: top-level filter ran, code C0000005");
  CheckChild("stop_raw", 0xE06D7363u, "child: top-level filter ran, code E06D7363");
  CheckChild("stop", 0, "child stop: caught at the thread's entry, code 7, 1 frame unwound, in flight 0");
  {  // only the stop is taken: a real failure on a fiber goes on as before, never swallowed
    struct Other {};
    int code = -1;
    bool passed_on = false;
    try {
      doa4::FiberBodyStopped<GuestStop>([] { throw Other{}; }, &code);
    } catch (const Other&) {
      passed_on = true;
    }
    Check("(b) another exception passes through", passed_on && code == -1);
    Check("(b) a body that returns is no stop", !doa4::FiberBodyStopped<GuestStop>([] {}, &code) && code == -1);
  }
}

void TestFreeList() {
  Group("(k) FlowDelete, the free list, a failed allocation");
  FlowStack* init = doa4::rb::CurrentFlow();
  FlowStack* f = doa4::rb::FlowCreate(&BackEntry, init);
  Check("(k) flow created", f != nullptr);
  if (f == nullptr) return;
  doa4::rb::SwitchTo(f);  // started, suspended in BackEntry
  const FiberStats s0 = doa4::rb::GetFiberStats();
  uint8_t* const block = f->block;
  Check("(k) FlowDelete of a suspended flow: true, the flow on the free list",
        doa4::rb::FlowDelete(f) && f->is_free && doa4::rb::GetFiberStats().free == s0.free + 1 &&
            doa4::rb::GetFiberStats().flows == s0.flows - 1);
  Check("(k) FlowDelete of a flow already free: false", !doa4::rb::FlowDelete(f));
  Check("(k) FlowDelete of an initial flow: false, still not free", !doa4::rb::FlowDelete(init) && !init->is_free);
  Check("(k) FlowDelete(nullptr): false", !doa4::rb::FlowDelete(nullptr));
  const uint64_t old_serial = f->serial;
  FlowStack* g = doa4::rb::FlowCreate(&BackEntry, init);
  Check("(k) FlowCreate takes the free flow first: same flow, same block, off the list, new serial, unstarted frame",
        g == f && g->block == block && !g->is_free && g->serial != old_serial && g->rsp == InitialRsp(g) &&
            g->owner.load() == 0 && doa4::rb::GetFiberStats().free == s0.free);
  doa4::rb::FailNextAllocForTest();
  const uint64_t created = doa4::rb::GetFiberStats().created;
  FlowStack* none = doa4::rb::FlowCreate(&BackEntry, init);
  Check("(k) a failed allocation returns null and counts nothing",
        none == nullptr && doa4::rb::GetFiberStats().created == created);
  FlowStack* again = doa4::rb::FlowCreate(&BackEntry, init);
  Check("(k) the next FlowCreate allocates again", again != nullptr && again->block != nullptr &&
                                                        doa4::rb::GetFiberStats().created == created + 1);
}

void TestSaveLoad() {
  Group("(d) save, run on, load, resume; three hops; membership varied across hops");
  FlowStack* init = doa4::rb::CurrentFlow();
  Stepper sd, sg, se;
  sd.back = sg.back = se.back = init;
  FlowStack* d = doa4::rb::FlowCreate(&StepEntry, &sd);
  FlowStack* g = doa4::rb::FlowCreate(&StepEntry, &sg);
  Check("(d) flows created", d != nullptr && g != nullptr);
  if (d == nullptr || g == nullptr) return;
  doa4::rb::SwitchTo(d);
  doa4::rb::SwitchTo(g);
  Check("(d) fixture: D and G ran once (seen 1)", sd.seen == 1 && sg.seen == 1 && sd.sum == SumAfter(0));
  FiberSnapshot s1;
  Check("(d) SaveFibers on the initial flow with every other flow suspended: true", doa4::rb::SaveFibers(&s1));
  const FiberSnapshot::Flow* d1 = Find(s1, d);
  Check("(d) the snapshot holds D: its serial, rsp, and its stack from rsp to base",
        d1 != nullptr && d1->serial == d->serial && d1->rsp == d->rsp && d1->stack.size() == d->base - d->rsp &&
            d1->stack.size() > kSavedSize && Find(s1, init) == nullptr);
  doa4::rb::SwitchTo(d);
  Check("(d) D run on: seen 11, its stack array moved", sd.seen == 11 && sd.sum == SumAfter(1));
  doa4::rb::SwitchTo(d);
  Check("(d) D run on again: seen 21", sd.seen == 21);
  FiberRefusal why = FiberRefusal::kRunningOther;
  Check("(d) LoadFibers(s1): true", doa4::rb::LoadFibers(s1, &why) && why == FiberRefusal::kNone);
  FiberSnapshot s2;
  Check("(d) three hops: save, load, save gives an equal snapshot", doa4::rb::SaveFibers(&s2) && SameSnapshot(s1, s2));
  doa4::rb::SwitchTo(d);
  Check("(d) D resumes from the saved point with the saved values: seen 11 (not 31), the array as after one resume, "
        "not restarted",
        sd.seen == 11 && sd.sum == SumAfter(1) && sd.starts == 1);
  Check("(d) LoadFibers(s1) a second time: true", doa4::rb::LoadFibers(s1));
  doa4::rb::SwitchTo(d);
  Check("(d) the same snapshot loaded twice: D again resumes at the saved point (seen 11)", sd.seen == 11 && sd.starts == 1);

  // Membership across hops: E made after s1; G deleted after s1.
  FlowStack* e = doa4::rb::FlowCreate(&StepEntry, &se);
  Check("(d) E created after s1", e != nullptr && Find(s1, e) == nullptr);
  if (e == nullptr) return;
  doa4::rb::SwitchTo(e);
  FiberSnapshot s3;
  Check("(d) s3 holds E (a flow the older snapshot lacks)", doa4::rb::SaveFibers(&s3) && Find(s3, e) != nullptr);
  const uint64_t e_serial = e->serial;
  doa4::rb::SwitchTo(e);
  Check("(d) fixture: E ran on to seen 11, started once", se.seen == 11 && se.starts == 1);
  Check("(d) G deleted after s1 (on the free list)", doa4::rb::FlowDelete(g) && g->is_free);
  Check("(d) LoadFibers(s1) with E made and G deleted since: true", doa4::rb::LoadFibers(s1));

  Group("(e) a flow made after the save is reset by the load");
  Check("(e) E: initial frame in its own block, new serial, user_flag 0, no owner, not running, still live",
        e->rsp == InitialRsp(e) && SavedReturn(e->rsp) != 0 && e->serial != e_serial && e->user_flag == 0 &&
            e->owner.load() == 0 && !e->running.load() && !e->is_free && e->block != nullptr);
  doa4::rb::SwitchTo(e);
  Check("(e) E's entry starts afresh (starts 2, seen 1)", se.starts == 2 && se.seen == 1 && se.sum == SumAfter(0));
  Check("(d) G came back off the free list with s1's serial", !g->is_free && g->serial == Find(s1, g)->serial);
  doa4::rb::SwitchTo(g);
  Check("(d) G resumes from s1's point (seen 11, started once)", sg.seen == 11 && sg.starts == 1);
  Check("(d) LoadFibers(s3), a snapshot holding E: true", doa4::rb::LoadFibers(s3));
  doa4::rb::SwitchTo(e);
  Check("(d) E resumes from s3's point (seen 11, not restarted: starts still 2), with s3's serial",
        se.seen == 11 && se.starts == 2 && e->serial == e_serial);
}

void TestReuseThenLoad() {
  Group("(i) reuse-then-load: A restarted after the save, then the load");
  FlowStack* init = doa4::rb::CurrentFlow();
  Stepper sa;
  sa.back = init;
  FlowStack* a = doa4::rb::FlowCreate(&StepEntry, &sa);
  Check("(i) A created", a != nullptr);
  if (a == nullptr) return;
  doa4::rb::SwitchTo(a);
  doa4::rb::SetFlowUserFlag(a, 1);
  FiberSnapshot s;
  Check("(i) saved", doa4::rb::SaveFibers(&s));
  const FiberSnapshot::Flow* saved = Find(s, a);
  if (saved == nullptr) {
    Check("(i) the snapshot holds A", false);
    return;
  }
  uint8_t* const block = a->block;
  Check("(i) A restarted (FIX 7's path): same block, new serial, user_flag 0",
        doa4::rb::FlowRestart(a, &StepEntry, &sa) && a->block == block && a->serial != saved->serial &&
            a->user_flag == 0 && a->rsp == InitialRsp(a));
  doa4::rb::SwitchTo(a);
  Check("(i) fixture: the restarted A ran afresh (starts 2), its stack rewritten", sa.starts == 2 && sa.seen == 1);
  Check("(i) LoadFibers: true", doa4::rb::LoadFibers(s));
  const bool bytes_back = a->rsp == saved->rsp &&
                          std::memcmp(reinterpret_cast<const void*>(a->rsp), saved->stack.data(), saved->stack.size()) == 0;
  Check("(i) A's stack bytes, rsp, serial and user_flag are the saved ones",
        bytes_back && a->serial == saved->serial && a->user_flag == 1);
  doa4::rb::SwitchTo(a);
  Check("(i) A resumes from the saved point (seen 11), not afresh (starts stays 2)", sa.seen == 11 && sa.starts == 2);
}

void TestRestart() {
  Group("(g) FlowRestart: same block, new serial, kDel then kNew");
  FlowStack* init = doa4::rb::CurrentFlow();
  Stepper sr;
  sr.back = init;
  FlowStack* r = doa4::rb::FlowCreate(&StepEntry, &sr);
  Check("(g) flow created", r != nullptr);
  if (r == nullptr) return;
  doa4::rb::SwitchTo(r);
  doa4::rb::SetFlowUserFlag(r, 1);
  uint8_t* const block = r->block;
  const uint64_t serial = r->serial;
  const uint64_t restarted = doa4::rb::GetFiberStats().restarted;
  {
    std::lock_guard<std::mutex> lk(g_seam_mu);
    g_events.clear();
  }
  const bool ok = doa4::rb::FlowRestart(r, &StepEntry, &sr);
  std::vector<FlowEvent> ev;
  {
    std::lock_guard<std::mutex> lk(g_seam_mu);
    ev = g_events;
  }
  Check("(g) FlowRestart: true; the block's address kept; a new serial; user_flag 0; no owner; the initial frame",
        ok && r->block == block && r->serial != serial && r->user_flag == 0 && r->owner.load() == 0 &&
            r->rsp == InitialRsp(r));
  Check("(g) counted through the seam: exactly one kDel then one kNew",
        ev.size() == 2 && ev[0] == FlowEvent::kDel && ev[1] == FlowEvent::kNew);
  Check("(g) FiberStats::restarted grew by one", doa4::rb::GetFiberStats().restarted == restarted + 1);
  doa4::rb::SwitchTo(r);
  Check("(g) the restarted flow runs its entry afresh", sr.starts == 2 && sr.seen == 1);
  {
    std::lock_guard<std::mutex> lk(g_seam_mu);
    g_events.clear();
  }
  Check("(g) FlowRestart of an initial flow: false", !doa4::rb::FlowRestart(init, &StepEntry, &sr));
  Check("(g) FlowRestart(nullptr): false", !doa4::rb::FlowRestart(nullptr, &StepEntry, &sr));
  std::lock_guard<std::mutex> lk(g_seam_mu);
  Check("(g) a refused FlowRestart counts nothing", g_events.empty());
}

// Fix 1's groups (T13 fix round 1, ledger R175; kept out of the header comment so the manifest's windows.h line holds):
//   (i2) (K4) a flow restarted after the save with another entry and argument and not run (owner 0): the load gives
//       back its owner, entry and arg;
//   (c2) (K5) a block flow that alters the TIB's bounds before it switches out keeps its own limit and base;
//   (p) (K3) a new, a restarted and a load-reset flow each start with MXCSR 0x1F80 and control word 0x027F (a fresh
//       Win32 fiber's), read by the entry's first instructions while the creator runs 0xFFC0 / 0x0C7F.
void TestLoadRestoresOwnerEntryArg() {
  Group("(i2) the load restores owner, entry and arg (fix 1, K4, review M9)");
  FlowStack* init = doa4::rb::CurrentFlow();
  Stepper sb;
  sb.back = init;
  FlowStack* b = doa4::rb::FlowCreate(&StepEntry, &sb);
  Check("(i2) B created", b != nullptr);
  if (b == nullptr) return;
  doa4::rb::SwitchTo(b);  // B's first run sets its owner to this thread
  FiberSnapshot s;
  const bool saved = doa4::rb::SaveFibers(&s);
  const FiberSnapshot::Flow* e = Find(s, b);
  const uint32_t self = GetCurrentThreadId();
  Check("(i2) fixture: saved, B's snapshot holds owner = this thread, entry StepEntry, arg &sb",
        saved && e != nullptr && e->owner == self && e->entry == &StepEntry && e->arg == &sb);
  if (e == nullptr) return;
  // FIX 7's path after the save, not run: owner 0, another entry and argument.
  const bool restarted = doa4::rb::FlowRestart(b, &BackEntry, init);
  Check("(i2) fixture: B restarted after the save (not run): owner 0, entry BackEntry, arg the initial flow; each "
        "differs from the saved value",
        restarted && b->owner.load() == 0 && b->entry == &BackEntry && b->arg == init && self != 0 &&
            static_cast<void*>(init) != static_cast<void*>(&sb));
  Check("(i2) LoadFibers: true", doa4::rb::LoadFibers(s));
  Check("(i2) the load gives back B's owner (this thread, NOT the restart's 0)", b->owner.load() == self);
  Check("(i2) the load gives back B's entry and arg (StepEntry, &sb; NOT BackEntry, the initial flow)",
        b->entry == &StepEntry && b->arg == &sb);
  doa4::rb::SwitchTo(b);
  Check("(i2) B resumes from the saved point (seen 11, started once)", sb.seen == 11 && sb.starts == 1);
}

void TestBlockBounds() {
  Group("(c2) a block flow keeps its bounds across a switch-out with the TIB altered (fix 1, K5)");
  FlowStack* init = doa4::rb::CurrentFlow();
  TibAlter p;
  p.back = init;
  FlowStack* f = doa4::rb::FlowCreate(&TibAlterEntry, &p);
  Check("(c2) flow created", f != nullptr);
  if (f == nullptr) return;
  const uintptr_t limit = reinterpret_cast<uintptr_t>(f->block) + doa4::rb::kFlowGuardBytes;
  const uintptr_t base = limit + doa4::rb::kFlowStackBytes;
  doa4::rb::SwitchTo(f);
  Check("(c2) fixture: inside the flow the TIB held its bounds, then the flow altered them",
        p.runs == 1 && p.seen_base == base && p.seen_limit == limit);
  Check("(c2) after the switch-out the flow's limit and base are still block + 4 KiB and limit + 1 MiB (NOT the "
        "TIB's altered limit + 0x2000 / base - 0x10)",
        f->limit == limit && f->base == base);
  doa4::rb::SwitchTo(f);
  Check("(c2) at the next switch-in the TIB holds the flow's own bounds again, and they stay after a second switch-out",
        p.runs == 2 && p.seen_base == base && p.seen_limit == limit && f->limit == limit && f->base == base);
}

void TestFpStart() {
  Group("(p) the MXCSR and x87 control word a new, restarted and reset flow starts with (fix 1, K3)");
  // What a fresh Win32 fiber starts with, whatever its creator runs: the plain exe's behaviour, measured by the T13
  // review's probe P1 (t13-review-p2.md, I2: creator 9FC0, fresh Win32 fiber 1F80, cw 027F).
  constexpr uint32_t kWantMx = 0x1F80u;
  constexpr uint16_t kWantCw = 0x027Fu;
  // Creator values (fix 2, ledger R177): each differs from the constant in every field the constant leaves clear, and
  // keeps every exception mask set like the constant (so the test cannot fault).
  constexpr uint32_t kCreatorMx = 0xFFC0u;  // FZ 1, rounding 11, DAZ 1, masks set; kWantMx: FZ 0, rounding 00, DAZ 0
  constexpr uint16_t kCreatorCw = 0x0C7Fu;  // rounding 11, precision 24-bit, masks set; kWantCw: rounding 00, 53-bit
  FlowStack* init = doa4::rb::CurrentFlow();
  const uint32_t mx0 = _mm_getcsr();
  const uint16_t cw0 = ReadFcw();
  auto set_creator = [&] {
    _mm_setcsr(kCreatorMx);
    SetFcw(kCreatorCw);
  };
  auto clear = [] {
    rbt_entry_mxcsr = 0xFFFFFFFFu;
    rbt_entry_fcw = 0xFFFFu;
  };
  // A new flow, made and first run while the creator runs kCreatorMx / kCreatorCw.
  set_creator();
  const uint32_t creator_mx = _mm_getcsr();
  const uint16_t creator_cw = ReadFcw();
  FlowStack* f = doa4::rb::FlowCreate(&rbt_fp_entry, init);
  clear();
  if (f != nullptr) doa4::rb::SwitchTo(f);
  const uint32_t new_mx = rbt_entry_mxcsr;
  const uint16_t new_cw = rbt_entry_fcw;
  const uint32_t back_mx = _mm_getcsr();
  const uint16_t back_cw = ReadFcw();
  // The same flow restarted (FIX 7's path) and run, the creator's state unchanged.
  clear();
  const bool restarted = f != nullptr && doa4::rb::FlowRestart(f, &rbt_fp_entry, init);
  if (restarted) doa4::rb::SwitchTo(f);
  const uint32_t rs_mx = rbt_entry_mxcsr;
  const uint16_t rs_cw = rbt_entry_fcw;
  // A flow made after a save with the thread's own state and run once, then reset by the load while the creator runs
  // kCreatorMx / kCreatorCw.
  _mm_setcsr(mx0);
  SetFcw(cw0);
  FiberSnapshot s;
  const bool saved = doa4::rb::SaveFibers(&s);
  FlowStack* x = doa4::rb::FlowCreate(&rbt_fp_entry, init);
  if (x != nullptr) doa4::rb::SwitchTo(x);
  set_creator();
  clear();
  const bool loaded = saved && x != nullptr && Find(s, x) == nullptr && doa4::rb::LoadFibers(s);
  if (loaded) doa4::rb::SwitchTo(x);
  const uint32_t ld_mx = rbt_entry_mxcsr;
  const uint16_t ld_cw = rbt_entry_fcw;
  _mm_setcsr(mx0);
  SetFcw(cw0);
  std::printf("(p) creator %04X/%04X; new flow %04X/%04X; back on the creator %04X/%04X; restarted %04X/%04X; reset by "
              "the load %04X/%04X\n",
              creator_mx, creator_cw, new_mx, new_cw, back_mx, back_cw, rs_mx, rs_cw, ld_mx, ld_cw);
  Check("(p) fixture: the creator ran MXCSR 0xFFC0 and control word 0x0C7F (differ from 0x1F80 / 0x027F in FZ, DAZ, "
        "rounding and in rounding, precision)",
        creator_mx == kCreatorMx && creator_cw == kCreatorCw && f != nullptr);
  Check("(p) a new flow's entry starts with MXCSR 0x1F80 and control word 0x027F (NOT the creator's 0xFFC0 / 0x0C7F)",
        new_mx == kWantMx && new_cw == kWantCw);
  Check("(p) back on the creator: its own 0xFFC0 / 0x0C7F (the switch gave them back)",
        back_mx == kCreatorMx && back_cw == kCreatorCw);
  Check("(p) a restarted flow's entry starts with 0x1F80 / 0x027F", restarted && rs_mx == kWantMx && rs_cw == kWantCw);
  Check("(p) a flow reset by LoadFibers starts with 0x1F80 / 0x027F", loaded && ld_mx == kWantMx && ld_cw == kWantCw);
  Check("(p) the creator's own MXCSR and control word are restored after the group", _mm_getcsr() == mx0 && ReadFcw() == cw0);
}

void TestRefusals() {
  Group("(f) SaveFibers / LoadFibers refuse while a non-initial flow runs");
  FlowStack* init = doa4::rb::CurrentFlow();
  InsideProbe ip;
  ip.back = init;
  FlowStack* in = doa4::rb::FlowCreate(&InsideEntry, &ip);
  Check("(f) flow created", in != nullptr);
  if (in == nullptr) return;
  doa4::rb::SwitchTo(in);
  Check("(f) inside a non-initial flow: SaveFibers false, kRunningHere, that flow's serial",
        !ip.saved && ip.save_why == FiberRefusal::kRunningHere && ip.refused_serial == in->serial);
  Check("(f) inside a non-initial flow: LoadFibers false, kRunningHere", !ip.loaded && ip.load_why == FiberRefusal::kRunningHere);
  Check("(f) inside: FlowDelete and FlowRestart of the running flow refused", !ip.delete_self && !ip.restart_self);

  g_flow_k = doa4::rb::FlowCreate(&BackEntry, init);  // unstarted: in a snapshot, never run here
  Check("(f) flow K created", g_flow_k != nullptr);
  if (g_flow_k == nullptr) return;
  doa4::rb::SetFlowUserFlag(g_flow_k, 5);
  Check("(f) the snapshot before Q runs: SaveFibers true, K in it with user_flag 5",
        doa4::rb::SaveFibers(&g_before_q) && Find(g_before_q, g_flow_k) != nullptr &&
            Find(g_before_q, g_flow_k)->user_flag == 5);
  OtherCtx c;
  std::thread t(OtherThread, &c);
  while (c.phase.load() == 0) Sleep(1);
  Check("(f) fixture: the other thread runs its flow Q", c.phase.load() == 1 && c.q != nullptr);
  FiberSnapshot snap;
  const bool saved = doa4::rb::SaveFibers(&snap);
  Check("(f) with Q running on another thread: SaveFibers false, kRunningOther, Q's serial, no flows kept",
        !saved && snap.refusal == FiberRefusal::kRunningOther && c.q != nullptr && snap.refused_serial == c.q->serial &&
            snap.flows.empty());
  FiberRefusal why = FiberRefusal::kNone;
  FiberSnapshot empty;
  Check("(f) LoadFibers false, kRunningOther", !doa4::rb::LoadFibers(empty, &why) && why == FiberRefusal::kRunningOther);
  // T15 (K5, brief Q2): CanLoadFibers refuses the running flow too, and LoadFibers' refusal writes nothing: a snapshot
  // taken before Q ran names flow K with user_flag 5; K is changed to 7 since; LoadFibers(that snapshot) is refused and
  // K keeps 7 (a load would write 5 back).
  Check("(f) CanLoadFibers false, kRunningOther (snapshot of the flows before Q ran)",
        g_before_q.flows.size() >= 1 && !doa4::rb::CanLoadFibers(g_before_q, &why) &&
            why == FiberRefusal::kRunningOther);
  doa4::rb::SetFlowUserFlag(g_flow_k, 7);
  why = FiberRefusal::kNone;
  Check("(f) LoadFibers(that snapshot) refused: kRunningOther, flow K's user_flag still 7 (nothing written)",
        !doa4::rb::LoadFibers(g_before_q, &why) && why == FiberRefusal::kRunningOther &&
            doa4::rb::FlowUserFlag(g_flow_k) == 7);
  c.phase.store(2);
  t.join();
  Check("(f) Q parked, the other thread ended: SaveFibers true again", c.phase.load() == 3 && doa4::rb::SaveFibers(&snap));

  Group("(f) a switch to a flow owned by another thread: counted, logged once");
  const uint64_t cross0 = doa4::rb::GetFiberStats().cross_thread;
  const size_t lines0 = LogCount("cross-thread");
  c.resume_back = init;
  doa4::rb::SwitchTo(c.q);
  Check("(f) Q resumed on this thread and came back", c.resumed.load() == 1);
  Check("(f) cross_thread grew by one, one ERROR line", doa4::rb::GetFiberStats().cross_thread == cross0 + 1 &&
                                                          LogCount("cross-thread") == lines0 + 1 && lines0 == 0);
  doa4::rb::SwitchTo(c.q);
  Check("(f) a second cross-thread switch: counted, no second line",
        c.resumed.load() == 2 && doa4::rb::GetFiberStats().cross_thread == cross0 + 2 &&
            LogCount("cross-thread") == lines0 + 1);
}

// ---- (t16c) the judge's flows (T16c brief section 2; rulings Z4, Z16 (c), RZ-1; ledger R288, R289) ------------------
// Kept out of the header comment so the manifest's windows.h line (:46) holds. Groups:
//   (t16c fe) ForEachSavedFlow: every live non-initial flow once, in SaveFibers' order; initial and free flows skipped;
//   (t16c pb) CopyFlowsForPutBack + PutBackFlows over [min(rsp at F, rsp now), base): X deeper now than at F, Y
//       shallower (the bytes [rsp at F, rsp now) a LoadFibers(F) writes come back: the row that separates the rule
//       from [rsp now, base)), Z unstarted at F (owner 0) and run since; each of the six fields differs between F and
//       the present; refusals on a running flow and on a flow freed since F;
//   (t16c ss) SetSkipStackForTest(serial): that flow's stack left, its fields written, the other flow's stack written;
//       persistent until 0; 0 skips nothing;
//   (t16c rs) FiberStats::reset: +2 for one LoadFibers that resets two flows; nothing for FlowCreate (free list and a
//       new block) or FlowRestart.
// Depth: a flow that switches back either shallow (from its entry) or deep (from DeepSwitch, 2 KiB of pad lower), its
// pad written with `fill` before the switch and again when it resumes there.
struct Depth {
  FlowStack* back = nullptr;
  volatile int deep_next = 0;
  volatile uint8_t fill = 0x11;
  volatile int loops = 0;
};
[[gnu::noinline]] void DeepSwitch(Depth* d) {
  volatile uint8_t pad[2048];
  for (int i = 0; i < 2048; ++i) pad[i] = d->fill;
  doa4::rb::SwitchTo(d->back);
  for (int i = 0; i < 2048; ++i) pad[i] = d->fill;
}
void DepthEntry(void* arg) {
  Depth* d = static_cast<Depth*>(arg);
  for (;;) {
    d->loops = d->loops + 1;
    if (d->deep_next != 0) {
      DeepSwitch(d);
    } else {
      doa4::rb::SwitchTo(d->back);
    }
  }
}
std::vector<uint8_t> Bytes(uintptr_t from, uintptr_t to) {
  const auto* p = reinterpret_cast<const uint8_t*>(from);
  return to > from ? std::vector<uint8_t>(p, p + (to - from)) : std::vector<uint8_t>();
}
const doa4::rb::FlowCopy* FindCopy(const std::vector<doa4::rb::FlowCopy>& v, const FlowStack* f) {
  for (const doa4::rb::FlowCopy& c : v) {
    if (c.flow == f) return &c;
  }
  return nullptr;
}
// (t16c pb): calls CopyFlowsForPutBack and PutBackFlows while it is the running flow, then goes back.
struct PutBackProbe {
  FlowStack* back = nullptr;
  const FiberSnapshot* at_f = nullptr;
  const std::vector<doa4::rb::FlowCopy>* present = nullptr;
  bool copied = true, put = true;
  FiberRefusal copy_why = FiberRefusal::kNone, put_why = FiberRefusal::kNone;
  size_t out_size = 99;
};
void PutBackInsideEntry(void* arg) {
  PutBackProbe* p = static_cast<PutBackProbe*>(arg);
  std::vector<doa4::rb::FlowCopy> out(1);  // not empty: a refusal clears it
  p->copied = doa4::rb::CopyFlowsForPutBack(*p->at_f, &out, &p->copy_why);
  p->out_size = out.size();
  p->put = doa4::rb::PutBackFlows(*p->present, &p->put_why);
  for (;;) doa4::rb::SwitchTo(p->back);
}
void CollectFlow(const FlowStack& f, void* ctx) { static_cast<std::vector<const FlowStack*>*>(ctx)->push_back(&f); }

void TestForEachSavedFlow() {
  Group("(t16c fe) ForEachSavedFlow");
  FlowStack* init = doa4::rb::CurrentFlow();
  FlowStack* a = doa4::rb::FlowCreate(&BackEntry, init);
  FlowStack* fr = doa4::rb::FlowCreate(&BackEntry, init);
  Check("(t16c fe) flows created", a != nullptr && fr != nullptr);
  if (a == nullptr || fr == nullptr) return;
  doa4::rb::SwitchTo(a);
  doa4::rb::SwitchTo(fr);
  Check("(t16c fe) fixture: one flow freed", doa4::rb::FlowDelete(fr) && fr->is_free);
  std::vector<const FlowStack*> seen, again;
  doa4::rb::ForEachSavedFlow(&CollectFlow, &seen);
  doa4::rb::ForEachSavedFlow(&CollectFlow, &again);
  FiberSnapshot s;
  const bool saved = doa4::rb::SaveFibers(&s);
  bool same_order = saved && seen.size() == s.flows.size() && !seen.empty();
  for (size_t i = 0; same_order && i < seen.size(); ++i) same_order = seen[i] == s.flows[i].flow;
  std::vector<const FlowStack*> sorted = seen;
  std::sort(sorted.begin(), sorted.end());
  const bool once = std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end();
  Check("(t16c fe) every live non-initial flow once, in SaveFibers' order (the same flows as its snapshot)",
        same_order && once && std::find(seen.begin(), seen.end(), a) != seen.end());
  Check("(t16c fe) a second call with no flow made, freed or restarted between: the same order", again == seen);
  Check("(t16c fe) GUARD: the free flow and the initial flow are skipped",
        std::find(seen.begin(), seen.end(), fr) == seen.end() &&
            std::find(seen.begin(), seen.end(), init) == seen.end());
}

void TestPutBack() {
  Group("(t16c pb) CopyFlowsForPutBack + PutBackFlows: [min(rsp at F, rsp now), base) and the six fields");
  FlowStack* init = doa4::rb::CurrentFlow();
  Depth dx, dy, dz;
  dx.back = dy.back = dz.back = init;
  dy.deep_next = 1;
  FlowStack* x = doa4::rb::FlowCreate(&DepthEntry, &dx);
  FlowStack* y = doa4::rb::FlowCreate(&DepthEntry, &dy);
  FlowStack* z = doa4::rb::FlowCreate(&DepthEntry, &dz);
  Check("(t16c pb) flows created", x != nullptr && y != nullptr && z != nullptr);
  if (x == nullptr || y == nullptr || z == nullptr) return;
  doa4::rb::SwitchTo(x);  // X shallow
  doa4::rb::SwitchTo(y);  // Y deep, its pad 0x11; Z never run (owner 0)
  FiberSnapshot at_f;
  const bool saved = doa4::rb::SaveFibers(&at_f);
  const FiberSnapshot::Flow* fx = Find(at_f, x);
  const FiberSnapshot::Flow* fy = Find(at_f, y);
  const FiberSnapshot::Flow* fz = Find(at_f, z);
  Check("(t16c pb) fixture: F holds X, Y and Z; Z's owner 0 at F", saved && fx != nullptr && fy != nullptr &&
                                                                       fz != nullptr && fz->owner == 0);
  if (fx == nullptr || fy == nullptr || fz == nullptr) return;
  const uintptr_t x_rsp_f = fx->rsp, y_rsp_f = fy->rsp;
  const uint64_t x_serial_f = fx->serial;
  // The present: X deep (pad 0x33), Y shallow (its deep pad rewritten 0x22 on the way out), Z run once.
  dx.deep_next = 1;
  dx.fill = 0x33;
  dy.deep_next = 0;
  dy.fill = 0x22;
  doa4::rb::SwitchTo(x);
  doa4::rb::SwitchTo(y);
  doa4::rb::SwitchTo(z);
  const uint32_t self = GetCurrentThreadId();
  doa4::rb::SetFlowUserFlag(x, 3);
  doa4::rb::SetFlowUserFlag(y, 4);
  x->serial = 0xC0DE0001ull;  // poked: each field differs between F and the present
  x->entry = &BackEntry;
  x->arg = init;
  const uintptr_t x_now = x->rsp, y_now = y->rsp, z_now = z->rsp;
  Check("(t16c pb) fixture: X deeper now than at F, Y shallower, Z run (owner this thread, rsp moved)",
        x_now < x_rsp_f && y_now > y_rsp_f && z->owner.load() == self && z_now != fz->rsp);
  const uintptr_t z_from = fz->rsp < z_now ? fz->rsp : z_now;  // min (windows.h defines a min macro)
  const std::vector<uint8_t> px = Bytes(x_now, x->base), py = Bytes(y_rsp_f, y->base), pz = Bytes(z_from, z->base);
  const size_t y_gap = size_t(y_now - y_rsp_f);
  Check("(t16c pb) fixture (the separating row): Y's present bytes [rsp at F, rsp now) differ from F's",
        y_gap > 0 && fy->stack.size() >= y_gap && py.size() >= y_gap &&
            !std::equal(py.begin(), py.begin() + std::ptrdiff_t(y_gap), fy->stack.begin()));
  std::vector<doa4::rb::FlowCopy> copies;
  FiberRefusal why = FiberRefusal::kRunningOther;
  const bool copied = doa4::rb::CopyFlowsForPutBack(at_f, &copies, &why);
  bool order = copied && copies.size() == at_f.flows.size();
  for (size_t i = 0; order && i < copies.size(); ++i) order = copies[i].flow == at_f.flows[i].flow;
  const doa4::rb::FlowCopy* cx = FindCopy(copies, x);
  const doa4::rb::FlowCopy* cy = FindCopy(copies, y);
  const doa4::rb::FlowCopy* cz = FindCopy(copies, z);
  Check("(t16c pb) CopyFlowsForPutBack: true, kNone, one copy per flow of F in F's order",
        copied && why == FiberRefusal::kNone && order && cx != nullptr && cy != nullptr && cz != nullptr);
  if (cx == nullptr || cy == nullptr || cz == nullptr) return;
  Check("(t16c pb) the copies: from = min(rsp at F, rsp now), rsp = rsp now, the bytes [from, base) as now",
        cx->from == x_now && cx->rsp == x_now && cx->bytes == px && cy->from == y_rsp_f && cy->rsp == y_now &&
            cy->bytes == py && cz->from == z_from && cz->rsp == z_now && cz->bytes == pz);
  Check("(t16c pb) LoadFibers(F): true; F's fields and Y's F bytes are in place (the put-back has work to do)",
        doa4::rb::LoadFibers(at_f) && x->rsp == x_rsp_f && x->serial == x_serial_f && x->user_flag == 0 &&
            y->rsp == y_rsp_f && y->user_flag == 0 && z->owner.load() == 0 && Bytes(y_rsp_f, y->base) == fy->stack);
  why = FiberRefusal::kRunningOther;
  Check("(t16c pb) PutBackFlows: true, kNone", doa4::rb::PutBackFlows(copies, &why) && why == FiberRefusal::kNone);
  Check("(t16c pb) Y (shallower now): [rsp at F, base) holds the present bytes again, the load's [rsp at F, rsp now) "
        "included",
        Bytes(y_rsp_f, y->base) == py);
  Check("(t16c pb) X (deeper now) and Z: [from, base) hold the present bytes again",
        Bytes(x_now, x->base) == px && Bytes(z_from, z->base) == pz);
  Check("(t16c pb) the six fields are the present's: X rsp, serial, owner, user_flag, entry, arg",
        x->rsp == x_now && x->serial == 0xC0DE0001ull && x->owner.load() == self && x->user_flag == 3 &&
            x->entry == &BackEntry && x->arg == init);
  Check("(t16c pb) Y rsp and user_flag; Z rsp and owner (this thread, NOT F's 0)",
        y->rsp == y_now && y->user_flag == 4 && z->rsp == z_now && z->owner.load() == self);
  x->serial = x_serial_f;  // the pokes undone (they are not the flow's own)
  x->entry = &DepthEntry;
  x->arg = &dx;
  const int lx = dx.loops, ly = dy.loops, lz = dz.loops;
  doa4::rb::SwitchTo(x);
  doa4::rb::SwitchTo(y);
  doa4::rb::SwitchTo(z);
  Check("(t16c pb) X, Y and Z resume from the present and come back", dx.loops == lx + 1 && dy.loops == ly + 1 &&
                                                                          dz.loops == lz + 1);

  Group("(t16c pb) refusals: a running flow; a flow freed since F");
  std::vector<doa4::rb::FlowCopy> bad(1);
  bad[0].flow = x;
  bad[0].from = x->rsp;
  bad[0].rsp = x->rsp;
  bad[0].serial = x->serial;
  bad[0].owner = x->owner.load();
  bad[0].user_flag = 9;
  bad[0].entry = x->entry;
  bad[0].arg = x->arg;
  bad[0].bytes = Bytes(x->rsp, x->base);
  PutBackProbe pp;
  pp.back = init;
  pp.at_f = &at_f;
  pp.present = &bad;
  FlowStack* in = doa4::rb::FlowCreate(&PutBackInsideEntry, &pp);
  Check("(t16c pb) probe flow created", in != nullptr);
  if (in == nullptr) return;
  doa4::rb::SwitchTo(in);
  Check("(t16c pb) inside a running flow: CopyFlowsForPutBack false, kRunningHere, out cleared",
        !pp.copied && pp.copy_why == FiberRefusal::kRunningHere && pp.out_size == 0);
  Check("(t16c pb) inside a running flow: PutBackFlows false, kRunningHere, nothing written (X's user_flag still 3)",
        !pp.put && pp.put_why == FiberRefusal::kRunningHere && x->user_flag == 3);
  FlowStack* v = doa4::rb::FlowCreate(&BackEntry, init);
  Check("(t16c pb) flow V created", v != nullptr);
  if (v == nullptr) return;
  doa4::rb::SwitchTo(v);
  FiberSnapshot sv;
  const bool saved_v = doa4::rb::SaveFibers(&sv) && Find(sv, v) != nullptr;
  Check("(t16c pb) fixture: V in the snapshot, then freed", saved_v && doa4::rb::FlowDelete(v));
  std::vector<doa4::rb::FlowCopy> out(1);
  why = FiberRefusal::kNone;
  Check("(t16c pb) a flow of F freed since: CopyFlowsForPutBack false, kFreedSinceSave, out cleared",
        !doa4::rb::CopyFlowsForPutBack(sv, &out, &why) && why == FiberRefusal::kFreedSinceSave && out.empty());
}

void TestSkipStack() {
  Group("(t16c ss) SetSkipStackForTest(serial)");
  FlowStack* init = doa4::rb::CurrentFlow();
  Stepper sp, sq;
  sp.back = sq.back = init;
  FlowStack* p = doa4::rb::FlowCreate(&StepEntry, &sp);
  FlowStack* q = doa4::rb::FlowCreate(&StepEntry, &sq);
  Check("(t16c ss) flows created", p != nullptr && q != nullptr);
  if (p == nullptr || q == nullptr) return;
  doa4::rb::SwitchTo(p);
  doa4::rb::SwitchTo(q);
  FiberSnapshot s;
  const bool saved = doa4::rb::SaveFibers(&s);
  const FiberSnapshot::Flow* fp = Find(s, p);
  const FiberSnapshot::Flow* fq = Find(s, q);
  if (!saved || fp == nullptr || fq == nullptr) {
    Check("(t16c ss) the snapshot holds P and Q", false);
    return;
  }
  doa4::rb::SwitchTo(p);  // both run on: seen 11, their stacks moved
  doa4::rb::SwitchTo(q);
  std::vector<uint8_t> now_p = Bytes(p->rsp, p->base);
  Check("(t16c ss) fixture: P's rsp as at F, its stack bytes moved since F; Q's too",
        p->rsp == fp->rsp && now_p != fp->stack && q->rsp == fq->rsp && Bytes(q->rsp, q->base) != fq->stack);
  doa4::rb::SetFlowUserFlag(p, 6);
  p->serial = fp->serial + 0x1000;
  doa4::rb::SetSkipStackForTest(fp->serial);
  Check("(t16c ss) LoadFibers with P's serial skipped: true", doa4::rb::LoadFibers(s));
  Check("(t16c ss) P's stack bytes left as they were (the present's)", Bytes(p->rsp, p->base) == now_p);
  Check("(t16c ss) GUARD: P's fields written (serial, user_flag, rsp F's)",
        p->serial == fp->serial && p->user_flag == fp->user_flag && p->rsp == fp->rsp);
  Check("(t16c ss) GUARD: the other flow's (Q's) stack written (F's bytes)", Bytes(q->rsp, q->base) == fq->stack);
  doa4::rb::SwitchTo(p);  // P runs on from the present: seen 21
  Check("(t16c ss) fixture: P resumed from its present stack (seen 21)", sp.seen == 21);
  now_p = Bytes(p->rsp, p->base);
  Check("(t16c ss) persistent: a second LoadFibers still leaves P's stack",
        doa4::rb::LoadFibers(s) && Bytes(p->rsp, p->base) == now_p);
  doa4::rb::SetSkipStackForTest(0);
  Check("(t16c ss) GUARD: SetSkipStackForTest(0): the next LoadFibers writes P's stack (F's bytes)",
        doa4::rb::LoadFibers(s) && Bytes(p->rsp, p->base) == fp->stack);
  doa4::rb::SwitchTo(p);
  Check("(t16c ss) P resumes from F's point (seen 11)", sp.seen == 11);
}

void TestResetCount() {
  Group("(t16c rs) FiberStats::reset");
  FlowStack* init = doa4::rb::CurrentFlow();
  const uint64_t r0 = doa4::rb::GetFiberStats().reset;
  FlowStack* t = doa4::rb::FlowCreate(&BackEntry, init);
  if (t != nullptr) doa4::rb::SwitchTo(t);
  const bool freed = t != nullptr && doa4::rb::FlowDelete(t);
  const uint32_t free0 = doa4::rb::GetFiberStats().free;
  FlowStack* t2 = doa4::rb::FlowCreate(&BackEntry, init);
  Check("(t16c rs) fixture: a FlowCreate from the free list", freed && free0 >= 1 && t2 != nullptr &&
                                                                 doa4::rb::GetFiberStats().free == free0 - 1);
  for (int i = 0; i < 64 && doa4::rb::GetFiberStats().free > 0; ++i) doa4::rb::FlowCreate(&BackEntry, init);
  const FiberStats s1 = doa4::rb::GetFiberStats();
  FlowStack* t3 = doa4::rb::FlowCreate(&BackEntry, init);
  const FiberStats s2 = doa4::rb::GetFiberStats();
  Check("(t16c rs) fixture: a FlowCreate with a new block (the free list empty)",
        s1.free == 0 && t3 != nullptr && s2.free == 0 && s2.flows == s1.flows + 1);
  const bool restarted = t2 != nullptr && doa4::rb::FlowRestart(t2, &BackEntry, init);
  Check("(t16c rs) GUARD: FlowCreate (free list, new block) and FlowRestart count no reset",
        restarted && doa4::rb::GetFiberStats().reset == r0);
  FiberSnapshot s;
  const bool saved = doa4::rb::SaveFibers(&s);
  FlowStack* a = doa4::rb::FlowCreate(&BackEntry, init);
  FlowStack* b = doa4::rb::FlowCreate(&BackEntry, init);
  const uint64_t r1 = doa4::rb::GetFiberStats().reset;
  const bool loaded = saved && a != nullptr && b != nullptr && doa4::rb::LoadFibers(s);
  const uint64_t r2 = doa4::rb::GetFiberStats().reset;
  std::printf("(t16c rs) reset before the load %llu, after %llu\n", (unsigned long long)r1, (unsigned long long)r2);
  Check("(t16c rs) one LoadFibers resetting two flows made since the save: reset +2 (NOT 1)",
        loaded && r1 == r0 && r2 == r0 + 2);
}

void TestStats() {
  Group("(s) GetFiberStats after the groups");
  const FiberStats s = doa4::rb::GetFiberStats();
  std::printf("stats: flows=%u initial=%u free=%u created=%llu restarted=%llu cross_thread=%llu min_headroom_resumed=%llu "
              "(serial %llu)\n",
              s.flows, s.initial, s.free, (unsigned long long)s.created, (unsigned long long)s.restarted,
              (unsigned long long)s.cross_thread, (unsigned long long)s.min_headroom, (unsigned long long)s.min_serial);
  Check("(s) two initial flows (this thread and the ended one)", s.initial == 2);
  Check("(s) headroom measured: above 900 KiB of 1 MiB for these shallow flows, below 1 MiB, with a serial",
        s.have_headroom && s.min_headroom > 900u * 1024u && s.min_headroom < doa4::rb::kFlowStackBytes &&
            s.min_serial != 0);
  Check("(s) created counts every FlowCreate success, restarted every FlowRestart success",
        s.created >= 15 && s.restarted >= 3);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 2 && std::strncmp(argv[1], "--child=", 8) == 0) return ChildMain(argv[1] + 8);
  std::thread watchdog(Watchdog);
  TestInitialState();  // first: reads the state no seam or other group has touched
  doa4::rb::SetFlowCounter(&TestCount);
  doa4::rb::SetFlowLog(&TestLog);
  TestTib();
  TestPingPong();
  TestStartRsp();
  TestGuardEdges();
  TestChildren();
  TestFreeList();
  TestSaveLoad();
  TestReuseThenLoad();
  TestRestart();
  TestLoadRestoresOwnerEntryArg();
  TestBlockBounds();
  TestFpStart();
  TestRefusals();
  TestForEachSavedFlow();
  TestPutBack();
  TestSkipStack();
  TestResetCount();
  TestStats();
  g_done.store(true);
  watchdog.join();
  if (g_failures.load() != 0) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks.load(), g_failures.load());
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks.load());
  return 0;
}
