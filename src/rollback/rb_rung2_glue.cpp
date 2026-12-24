// Rung 2's hook in the exe (plan T18, Amendment G4: G4-R1, G4-R3, G4-R4, G4-R5, G4-R7, G4-R8, G4-T; G4-F B1, M5, M6;
// ledger R401 carries (1)-(3), R404 (3), (5), R406, R408; brief t18c-brief.md section 1 (b)). Rollback target only
// (dead_or_alive_4_rb). Rung2Hook is the driver's JudgeHook while DOA4_RB_RUNG2=<F> is set (the judge and the smoke
// are refused beside it): at the fight cut whose block carries np frame F it snapshots np's host state (the clocks,
// the 19 counters, the D3D declaration word, the three D3D per-present counters; the audio units and the SDK's audio
// values are read for the snapshot line and the refusals only) and F's whole-list state; at F + 1 .. F + 7 it keeps the
// first pass's states; at F + 8 (once) it loads F (Driver::LoadFrame), restores np's host state and arms the re-run
// hold (rb_rung2.cpp RunLoad: a failure after the kOk exits 71; T19 Step 6a, ledger R429, R430 (2), A13: the audio
// units and the SDK's lockstep values are not put back, the re-run's boundaries grant nothing instead, rb_rewind.h
// RerunHold, np_det_middleware.cpp); at the re-run's F + 1 .. F + 8 it reports what
// differs from the first pass ("[rb] rung2 report ..."), and prints the totals line after the re-run's F + 8 or at
// Finish. The schedule, refusals, restore order, compare and lines are the pure rb_rung2.{h,cpp} (host-tested).
//
// R401's carries: (1)+(2) no PointJudge state (loaded_ok_, CloseTail): the schedule's Kept() is the flag; (3) the hook
// never calls Driver::PutBackCtx or RetireForTest; from LoadFrame's kOk to the restore's end it tests no closing or
// dead flag (its callees and what each tests: the T18c hand-back, #1108). Accepted (R408 B3): RewindForLoad turns
// false after a Close's Disable inside the load cut (AudioSet, which did too, is gone: T19 Step 6a), and Restore
// re-runs the clock Check, so a
// clock row made or removed during LoadFrame's DrainGpu is fatal after kOk (exit 71), as LoadFrame's own tests are.
//
// Hashes (G4-R8): what PointJudge::Sample hashes for the listed pages, the flows and the block, through the same
// JudgeOps (MakeJudgeOps) and helpers (rb_judge_point.h): every listed key's PageHash (masked when listed_mask is
// true; 0 when not committed), each saved flow's {serial, rsp, user_flag, owner, entry, arg, StackHash(rsp, base)},
// the cut's context, each of the block's fiber records (kFiberRecordBytes), the block's nv_restore rows' copy_nv sets
// and the host fiber table (HostTableHashOf); not Sample's outside pages. Nothing of the judge's state. A null block
// or page (a fiber record's included), or a failed copy_nv, marks the set "capture failed": the report says so; rung
// 2 never stops the game. What no host test shows: this file (Step 5's review and T18's function run). Known (ledger
// R414, S5 Q4): a guest fiber made inside F+1..F+8 gets a new host fiber on the re-run, so the host table's hash can
// differ with the guest state right; T19 reads block_differ knowing it.

#include "doa4_alpha_colours.h"
#include "doa4_costume_moves.h"
#include "rollback/rb_d3d_shader_state.h"
#include "rollback/rb_rung2_glue.h"

#include "rollback/rb_driver.h"
#include "rollback/rb_heap.h"
#include "rollback/rb_judge_glue.h"
#include "rollback/rb_judge_point.h"
#include "rollback/rb_list.h"
#include "rollback/rb_rewind.h"
#include "rollback/rb_rung2.h"
#include "rollback/rb_spans.h"

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <rex/kernel/savestate_glue.h>
#include <rex/logging/log_category.h>
#include <rex/logging/logger.h>
#include <rex/savestate.h>

#include "net/np_rollback_glue.h"

namespace doa4::rb {

namespace {

constexpr size_t kMaskBytes = 512;
constexpr uint32_t kPage = 0x1000u;

// rb_driver_glue.cpp's LogOp and FlushLog, copied (as rb_judge_glue.cpp does).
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
void Linef(int level, const char* fmt, ...) {
  char line[512];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  LogOp(level, line);
}

std::string ClockText(const rewind::ClockResult& r) {
  return std::string(rewind::ClockStatusName(r.status)) + " id=" + std::to_string(r.thread_id) + " kind=" + r.kind_name;
}

class Rung2Hook final : public JudgeHook {
 public:
  Rung2Hook(const rung2::Rung2Config& c, void (*terminate)(uint32_t))
      : cfg_(c), sched_(c.F), ops_(judge::MakeJudgeOps()), terminate_(terminate) {
    const char* dir = std::getenv("DOA4_NP_DIR");
    if (dir != nullptr) keys_dir_ = dir;
    const char* disc = std::getenv("DOA4_RB_RUNG2_DISCARD");
    discard_gpu_ = disc != nullptr && std::strcmp(disc, "1") == 0;
  }

  void AtCut(uint32_t n, uint64_t fight_boundary, Driver& d) override;
  void Finish();

 private:
  bool ReadBytes(uint32_t address, uint8_t* out, size_t n);
  bool WriteBytes(uint32_t address, const uint8_t* in, size_t n);
  bool ReadBe32(uint32_t address, uint32_t* out);
  void Capture(const HostBlock* blk, Driver& d, rung2::StateSet* out);
  void KeyCheck(int64_t np, const rung2::StateSet& now);
  rung2::PartTables Parts() const;
  void Report(int64_t np, const rung2::StateSet* ref, const rung2::StateSet& now, bool rerun);
  void AppendKeys(int64_t np, const std::vector<uint32_t>& keys, const rung2::PartTables& t);
  void Snapshot(uint32_t n, Driver& d);
  void LoadAt(uint32_t n, int64_t np, Driver& d);
  void Totals();

  // RunLoad's bindings (ctx = this).
  static Rung2Hook* H(void* c) { return static_cast<Rung2Hook*>(c); }
  static int OpLoad(void* c, uint32_t n);
  static bool OpRewind(void* c) { return ::doa4::np::RewindForLoad(H(c)->cfg_.F); }
  static const char* OpClocks(void* c);
  static bool OpCounters(void* c) {
    ::doa4::alpha_colours::RestoreTrailState(H(c)->alpha_trail_);
    ::doa4::costume_moves::Restore(H(c)->moves_);
    return ::doa4::np::det::CountersSet(H(c)->counters_.values.data(), ::doa4::np::det::kGlueCounterCount);
  }
  // T19 Step 6a (ledger R430 (2)): the re-run hold, in place of the audio units' and the SDK values' restore.
  static void OpHold(void* c) { rewind::TheHold().Arm(H(c)->cfg_.F); }
  // The declaration word back as raw guest bytes (G4-T: no byte swap, no InvalidateGpu, no count).
  static bool OpDecl(void* c) { return H(c)->WriteBytes(H(c)->device_ + rung2::kDeclOffset, H(c)->decl_, 4); }
  // The D3D per-present counters + ring 1 slots back as raw guest bytes (ledger A13 + main-thread ring 1 timestamps;
  // OpDecl's form; the fence counter not touched).
  static bool OpD3d(void* c) {
    Rung2Hook* const h = H(c);
    auto read_fn = [h](uint32_t a, uint8_t* o, uint32_t n) { return h->ReadBytes(a, o, n); };
    auto write_fn = [h](uint32_t a, const uint8_t* i, uint32_t n) { return h->WriteBytes(a, i, n); };
    auto comm_fn = [h](uint32_t a, uint32_t n) { return h->CommittedRange(a, n); };
    return RestoreD3dShaderState(h->device_, h->d3d_shader_state_, read_fn, write_fn, comm_fn) &&
           h->WriteBytes(rung2::kD3dPresentCount, h->d3d_, 4) && h->WriteBytes(rung2::kD3dRing1Index, h->d3d_ + 4, 8) &&
           h->WriteBytes(rung2::kD3dRing1Slots, h->d3d_ring1_slots_, sizeof h->d3d_ring1_slots_) &&
           h->WriteBytes(rung2::kD3dRing2Index, h->d3d_ + 12, 8);
  }
  bool CommittedRange(uint32_t address, uint32_t n) const {
    if (n == 0) return false;
    const uint32_t first_key = address >> 12;
    const uint32_t last_key = (address + n - 1u) >> 12;
    for (uint32_t key = first_key; key <= last_key; ++key) {
      uint8_t comm = 0;
      ops_.committed_keys(&key, 1, &comm);
      if (comm == 0 || ops_.page_ptr(key) == nullptr) return false;
    }
    return true;
  }
  static void OpPad(void* c) { rewind::ThePad().Arm(H(c)->cfg_.F, H(c)->cfg_.pad); }
  static void OpLog(void*, int level, const char* text) { LogOp(level, text); }
  static void OpTerminate(void* c, uint32_t code) { H(c)->terminate_(code); }

  const rung2::Rung2Config cfg_;
  rung2::Schedule sched_;
  const judge::JudgeOps ops_;
  void (*const terminate_)(uint32_t);
  std::string keys_dir_;
  std::timed_mutex mu_;  // held for the whole AtCut and by Finish (PointJudge's form)
  bool finished_ = false, totals_printed_ = false, keys_warned_ = false;
  bool discard_gpu_ = false, discard_active_ = false;
  uint64_t rerun_start_us_ = 0, rerun_elapsed_us_ = 0;
  uint32_t pages_max_ = 0;  // over the re-run's report lines (np F + 1 .. F + 8)
  // F's snapshot (taken at F's cut, threads parked).
  rewind::ClockSnapshot clocks_;
  ::doa4::np::det::GlueCounters counters_;
  ::doa4::alpha_colours::TrailArray alpha_trail_{};
  ::doa4::costume_moves::State moves_{};
  rewind::UnitsSnap units_;
  rewind::AudioSnap audio_;
  uint32_t device_ = 0;
  uint8_t decl_[4] = {};
  uint8_t d3d_[20] = {};  // ledger A13: present count (4), ring 1's index (8), ring 2's index (8), raw guest bytes
  uint8_t d3d_ring1_slots_[rung2::kD3dRing1SlotsBytes] = {};  // ring 1's 64 start + 64 end u64 CPU timestamps (sub_82765AE0)
  D3dShaderState d3d_shader_state_{};
  rung2::StateSet f_set_;
  std::map<int64_t, rung2::StateSet> first_;  // the first pass's sets of F + 1 .. F + 8
  // The load (LoadAt): the driver and F's save number, for OpLoad; Restore's refusal text for OpClocks.
  Driver* d_ = nullptr;
  uint32_t n_f_ = 0;
  std::string restore_why_;
  // Capture's buffers (kept: a capture runs at up to 18 cuts).
  std::vector<uint8_t> masks_, has_mask_, committed_;
};

bool Rung2Hook::ReadBytes(uint32_t address, uint8_t* out, size_t n) {
  size_t done = 0;
  while (done < n) {
    const uint32_t a = uint32_t(address + done);
    const size_t off = a & (kPage - 1);
    const size_t chunk = std::min<size_t>(kPage - off, n - done);
    const uint8_t* p = ops_.page_ptr(a >> 12);
    if (p == nullptr || !ops_.guarded_copy(out + done, p + off, chunk)) return false;
    done += chunk;
  }
  return true;
}

// PointJudge::WriteGuest's form (rb_judge_point.cpp): page_ptr, a page at a time; false = a page_ptr null.
bool Rung2Hook::WriteBytes(uint32_t address, const uint8_t* in, size_t n) {
  size_t done = 0;
  while (done < n) {
    const uint32_t a = uint32_t(address + done);
    const size_t off = a & (kPage - 1);
    const size_t chunk = std::min<size_t>(kPage - off, n - done);
    uint8_t* p = ops_.page_ptr(a >> 12);
    if (p == nullptr) return false;
    std::memcpy(p + off, in + done, chunk);
    done += chunk;
  }
  return true;
}

bool Rung2Hook::ReadBe32(uint32_t address, uint32_t* out) {
  uint8_t b[4] = {};
  if (!ReadBytes(address, b, 4)) return false;
  *out = (uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | uint32_t{b[3]};
  return true;
}

// What PointJudge::Sample reads at :683-775 for the keys, masks, commit states, pages, flows, context and nv rows.
void Rung2Hook::Capture(const HostBlock* blk, Driver& d, rung2::StateSet* out) {
  *out = rung2::StateSet{};
  if (blk == nullptr) {
    out->failed = true;
    return;
  }
  std::vector<uint32_t>& keys = out->keys;
  size_t count = ops_.listed_keys(nullptr, 0);  // PointJudge::ReadKeys's form
  for (int tries = 0; tries < 4; ++tries) {
    keys.assign(count, 0);
    const size_t again = ops_.listed_keys(keys.data(), keys.size());
    if (again <= keys.size()) {
      keys.resize(again);
      break;
    }
    count = again;
  }
  masks_.assign(keys.size() * kMaskBytes, 0);
  has_mask_.assign(keys.size(), 0);
  for (size_t i = 0; i < keys.size(); ++i) {
    has_mask_[i] = ops_.listed_mask(keys[i], masks_.data() + i * kMaskBytes) ? 1 : 0;
  }
  committed_.assign(keys.size(), 0);
  if (!keys.empty()) ops_.committed_keys(keys.data(), keys.size(), committed_.data());
  out->page_hash.assign(keys.size(), 0);
  for (size_t i = 0; i < keys.size(); ++i) {
    if (committed_[i] == 0) continue;
    const uint8_t* p = ops_.page_ptr(keys[i]);
    if (p == nullptr) {
      out->failed = true;
      continue;
    }
    out->page_hash[i] = judge::PageHash(p, has_mask_[i] ? masks_.data() + i * kMaskBytes : nullptr);
  }
  std::vector<judge::LiveFlow> live;
  ops_.for_each_saved_flow(&judge::CollectFlow, &live);
  for (const judge::LiveFlow& f : live) {
    const uint64_t v[7] = {f.serial, uint64_t(f.rsp), uint64_t(f.user_flag), uint64_t(f.owner),
                           uint64_t(reinterpret_cast<uintptr_t>(f.entry)), uint64_t(reinterpret_cast<uintptr_t>(f.arg)),
                           judge::StackHash(f.rsp, f.base)};
    out->flow_hash.push_back(judge::Hash(v, sizeof v));
  }
  out->ctx_hash = judge::Hash(d.CutCtx(), d.CutCtxBytes());
  // The block's fiber records, read as PointJudge::ReadGuest reads them (page by page through page_ptr: a record can
  // cross a page); a null page marks the set failed and hashes that record as 0 (ledger R414 C-2).
  std::vector<uint8_t> rec(kFiberRecordBytes);
  for (const uint32_t address : blk->records) {
    bool ok = true;
    for (size_t done = 0; done < rec.size();) {
      const uint32_t a = uint32_t(address + done);
      const size_t off = a & 0xFFFu;
      const size_t chunk = std::min(size_t{0x1000} - off, rec.size() - done);
      const uint8_t* p = ops_.page_ptr(a >> 12);
      if (p == nullptr) {
        ok = false;
        break;
      }
      std::memcpy(rec.data() + done, p + off, chunk);
      done += chunk;
    }
    if (!ok) out->failed = true;
    out->record_hash.push_back(ok ? judge::Hash(rec.data(), rec.size()) : 0);
  }
  std::vector<uint8_t> nv(rex::savestate::kNvSetBytes);
  for (const SavedRow& row : blk->rows) {
    if (!row.nv_restore) continue;
    if (!ops_.copy_nv(row.id, nv.data())) {
      out->failed = true;
      out->nv.emplace_back(row.id, 0);
      continue;
    }
    out->nv.emplace_back(row.id, judge::Hash(nv.data(), nv.size()));
  }
  out->host_hash = judge::HostTableHashOf(ops_, nullptr);
}

// G4-R8 (S5 B4): the listed keys must equal F's at every boundary of both passes.
void Rung2Hook::KeyCheck(int64_t np, const rung2::StateSet& now) {
  if (now.failed || f_set_.failed || now.keys == f_set_.keys) return;
  LogOp(1, rung2::ListChangedLine(np, f_set_.keys.size(), now.keys.size()).c_str());
}

// R404 (3): the list's published tables as key ranges (Span lo/hi are guest addresses, rb_spans.h SpanEvent).
rung2::PartTables Rung2Hook::Parts() const {
  rung2::PartTables t;
  if (const ListState* l = ListStateForRung2(); l != nullptr) {
    for (const Span& s : *l->Physical().Snapshot()) t.physical.push_back(rung2::KeysOfSpan(s.lo, s.hi));
    for (const Span& s : *l->Regions().Snapshot()) t.regions.push_back(rung2::KeysOfSpan(s.lo, s.hi));
    for (const Span& s : *l->Fibers().Snapshot()) t.fibers.push_back(rung2::KeysOfSpan(s.lo, s.hi));
  }
  for (const Span& s : GameHeapSpansForRung2()) t.heap.push_back(rung2::KeysOfSpan(s.lo, s.hi));
  return t;
}

void Rung2Hook::Report(int64_t np, const rung2::StateSet* ref, const rung2::StateSet& now, bool rerun) {
  const rung2::PartTables t = Parts();
  if (ref == nullptr) {  // the first pass's cut of this np was skipped (S5 m4)
    LogOp(0, rung2::ReportLine(np, rung2::Report{}, t, now.failed, true).c_str());
    return;
  }
  const rung2::Report r = rung2::Compare(*ref, now);
  if (r.list_changed) {
    LogOp(1, rung2::ListChangedLine(np, ref->keys.size(), now.keys.size()).c_str());
    return;
  }
  if (rerun) pages_max_ = std::max(pages_max_, r.pages_differ);
  LogOp(0, rung2::ReportLine(np, r, t, ref->failed || now.failed, false).c_str());
  AppendKeys(np, r.keys, t);
}

// G4-F M6 (1): every differing key, one line each, to rung2_keys.txt in DOA4_NP_DIR (appended).
void Rung2Hook::AppendKeys(int64_t np, const std::vector<uint32_t>& keys, const rung2::PartTables& t) {
  if (keys.empty()) return;
  std::string why;
  FILE* f = nullptr;
  if (keys_dir_.empty()) {
    why = "DOA4_NP_DIR not set";
  } else {
    const std::string path = keys_dir_ + "/rung2_keys.txt";
    f = std::fopen(path.c_str(), "a");
    if (f == nullptr) why = "open failed: " + path;
  }
  if (f == nullptr) {
    if (!keys_warned_) {
      keys_warned_ = true;
      LogOp(1, ("[rb] rung2 keys file not written: " + why).c_str());
    }
    return;
  }
  for (const uint32_t k : keys) {
    std::fprintf(f, "np=%lld key=0x%05X part=%s\n", static_cast<long long>(np), k, rung2::PartOf(k, t));
  }
  std::fclose(f);
}

// F's cut (G4-R4, G4-R5, G4-F B1): the snapshot, in this order, then F's set; any refusal ends rung 2 for the run.
void Rung2Hook::Snapshot(uint32_t n, Driver& d) {
  clocks_ = rewind::TheClocks().Snapshot();
  const bool counters_ok = ::doa4::np::det::CountersGet(counters_.values.data(), ::doa4::np::det::kGlueCounterCount);
  units_ = ::doa4::np::det::UnitsGet();
  const bool audio_ok = ::doa4::np::det::AudioGet(&audio_);
  const uint32_t extra = ::doa4::np::det::ExtraVblanks();
  const uint32_t limiter = ::doa4::np::det::LimiterPending();
  const uint32_t frames = ::doa4::np::ReplayFrames();
  const bool device_ok = ReadBe32(judge::kD3dDevicePtr, &device_);
  alpha_trail_ = ::doa4::alpha_colours::SnapshotTrailState();
  moves_ = ::doa4::costume_moves::Snapshot();
  const bool decl_ok =
      device_ok && rung2::DeviceInRange(device_) && ReadBytes(device_ + rung2::kDeclOffset, decl_, sizeof decl_);
  auto read_fn = [this](uint32_t a, uint8_t* o, uint32_t n) { return ReadBytes(a, o, n); };
  auto comm_fn = [this](uint32_t a, uint32_t n) { return CommittedRange(a, n); };
  const bool d3d_ok = decl_ok && CaptureD3dShaderState(device_, &d3d_shader_state_, read_fn, comm_fn) &&
                      ReadBytes(rung2::kD3dPresentCount, d3d_, 4) && ReadBytes(rung2::kD3dRing1Index, d3d_ + 4, 8) &&
                      ReadBytes(rung2::kD3dRing1Slots, d3d_ring1_slots_, sizeof d3d_ring1_slots_) &&
                      ReadBytes(rung2::kD3dRing2Index, d3d_ + 12, 8);  // ledger A13 + ring 1 slots: raw, no byte swap
  Capture(d.BlockOf(n), d, &f_set_);
  rung2::PreLoad in;
  in.F = cfg_.F;
  in.replay_frames = frames;
  in.audio_ok = audio_ok;
  in.done = audio_.done;
  in.budget = audio_.budget;
  in.extra_vblanks = extra;
  in.limiter_pending = limiter;
  in.device = device_;
  if (clocks_.result.status != rewind::ClockStatus::kOk) in.clocks = "clocks: " + ClockText(clocks_.result);
  std::string why;
  if (!counters_ok) {
    why = "counters not readable";
  } else if (!device_ok) {
    why = "device not readable";
  } else if (const char* w = rung2::PreLoadRefusal(in); w != nullptr) {
    why = w;
  } else if (!decl_ok) {
    why = "decl not readable";
  } else if (!d3d_ok) {
    why = "d3d counters not readable";
  }
  if (!why.empty()) {
    sched_.Refused(why);
    Linef(1, "[rb] rung2 snapshot np=%u refused: %s", cfg_.F, why.c_str());
    return;
  }
  Linef(0,
        "[rb] rung2 snapshot np=%u clocks=%u (k1=%u k2=%u k3=%u) counters=%d audio done=%llu/budget=%llu/base=%llu "
        "units=%llu decl=%02X%02X%02X%02X",
        cfg_.F, clocks_.n, clocks_.k1, clocks_.k2, clocks_.k3, ::doa4::np::det::kGlueCounterCount,
        static_cast<unsigned long long>(audio_.done), static_cast<unsigned long long>(audio_.budget),
        static_cast<unsigned long long>(audio_.lock_base), static_cast<unsigned long long>(units_.units), decl_[0],
        decl_[1], decl_[2], decl_[3]);
  // Ledger A13: the three counters as big-endian numbers (the guest's byte order).
  const auto be = [this](size_t at, size_t len) {
    unsigned long long v = 0;
    for (size_t i = 0; i < len; ++i) v = (v << 8) | d3d_[at + i];
    return v;
  };
  Linef(0, "[rb] rung2 d3d np=%u present=%08llX ring1=%016llX ring2=%016llX", cfg_.F, be(0, 4), be(4, 8), be(12, 8));
}

int Rung2Hook::OpLoad(void* c, uint32_t n) {
  Rung2Hook* const h = H(c);
  const RbLoad r = h->d_->LoadFrame(n);
  // Right after LoadFrame returns, before any restore (the driver's own "[rb] load %u ok:" line came first).
  Linef(r == RbLoad::kOk ? 0 : 1, "[rb] rung2 load np=%u at np=%llu n=%u -> %s", h->cfg_.F,
        static_cast<unsigned long long>(h->cfg_.F) + 8, n, RbLoadName(r));
  return int(r);
}

const char* Rung2Hook::OpClocks(void* c) {
  Rung2Hook* const h = H(c);
  const rewind::ClockResult r = rewind::TheClocks().Restore(h->clocks_);
  if (r.status == rewind::ClockStatus::kOk) return nullptr;
  h->restore_why_ = ClockText(r);
  return h->restore_why_.c_str();
}

// The load cut, np F + 8 of the first pass (G4-R3, G4-R5; BL3 of R405: every refusal before LoadFrame).
void Rung2Hook::LoadAt(uint32_t n, int64_t np, Driver& d) {
  {
    rung2::StateSet s;
    Capture(d.BlockOf(n), d, &s);
    KeyCheck(np, s);
    first_[np] = std::move(s);
  }
  rewind::AudioSnap audio_now;
  const bool audio_ok = ::doa4::np::det::AudioGet(&audio_now);
  uint32_t device_now = 0;
  const bool device_ok = ReadBe32(judge::kD3dDevicePtr, &device_now);
  const rewind::ClockResult cr = rewind::TheClocks().Check(clocks_);
  n_f_ = d.SaveOfNpFrame(int64_t(cfg_.F));
  rung2::PreLoad in;
  in.F = cfg_.F;
  in.replay_frames = ::doa4::np::ReplayFrames();
  in.audio_ok = audio_ok;
  in.done = audio_now.done;
  in.budget = audio_now.budget;
  in.extra_vblanks = ::doa4::np::det::ExtraVblanks();
  in.limiter_pending = ::doa4::np::det::LimiterPending();
  in.device = device_now;
  if (cr.status != rewind::ClockStatus::kOk) in.clocks = "clocks: " + ClockText(cr);
  std::string why;
  if (n_f_ == 0) {
    why = "not in ring";
  } else if (!device_ok) {
    why = "device not readable";
  } else if (const char* w = rung2::PreLoadRefusal(in); w != nullptr) {
    why = w;
  } else if (device_now != device_) {
    why = "device moved";
  }
  if (!why.empty()) {
    sched_.Refused(why);
    Linef(1, "[rb] rung2 load np=%u at np=%lld n=%u -> refused %s", cfg_.F, static_cast<long long>(np), n_f_,
          why.c_str());
    return;
  }
  d_ = &d;
  rung2::LoadOps ops;
  ops.ctx = this;
  ops.load_frame = &OpLoad;
  ops.rewind = &OpRewind;
  ops.restore_clocks = &OpClocks;
  ops.set_counters = &OpCounters;
  ops.arm_hold = &OpHold;
  ops.write_decl = &OpDecl;
  ops.write_d3d = &OpD3d;
  ops.arm_pad = &OpPad;
  ops.log = &OpLog;
  ops.terminate = &OpTerminate;
  const rung2::LoadOutcome o = rung2::RunLoad(ops, n_f_, rung2::LoadPlan{cfg_.control_k, cfg_.has_pad});
  if (o.kind == rung2::LoadKind::kRefused) {  // a refused load leaves no duplicate rows (G4-R3)
    sched_.Refused(RbLoadName(RbLoad(o.code)));
    return;
  }
  if (o.kind == rung2::LoadKind::kFatal) return;  // terminate(71) was called
  sched_.Loaded();  // after RunLoad returned kept
  if (discard_gpu_) {
    rex::savestate::BeginGpuDiscard();
    discard_active_ = true;
    rerun_start_us_ = ops_.now_us();
  }
  // S5 B1: a kOk LoadFrame moved every block above F, this cut's own included, to spare_: F's block holds the nv rows
  // LoadFrame wrote back. Printed as np=F (not counted in report_pages_differ_max).
  rung2::StateSet after;
  Capture(d.BlockOf(n_f_), d, &after);
  Report(int64_t(cfg_.F), &f_set_, after, false);
}

void Rung2Hook::Totals() {
  if (discard_active_) {
    rex::savestate::EndGpuDiscard();
    discard_active_ = false;
  }
  if (totals_printed_) return;
  totals_printed_ = true;
  if (discard_gpu_) {
    const auto st = rex::savestate::GetGpuDiscardStats();
    Linef(0, "[rb] rung2 gpu_discard frames=%llu draws=%llu waits=%llu rerun_ms=%.2f",
          static_cast<unsigned long long>(st.frames), static_cast<unsigned long long>(st.draws),
          static_cast<unsigned long long>(st.waits), double(rerun_elapsed_us_) / 1000.0);
  }
  LogOp(0, rung2::TotalsLine(sched_, pages_max_).c_str());
  FlushLog();
}

void Rung2Hook::AtCut(uint32_t n, uint64_t /*fight_boundary*/, Driver& d) {
  std::lock_guard<std::timed_mutex> hold(mu_);
  if (finished_) return;
  const HostBlock* const blk = d.BlockOf(n);
  const int64_t np = blk != nullptr ? blk->np_frame : -1;
  switch (sched_.OnCut(np)) {
    case rung2::Step::kNone:
      return;
    case rung2::Step::kSnapshot:
      Snapshot(n, d);
      return;
    case rung2::Step::kFirst: {
      rung2::StateSet s;
      Capture(blk, d, &s);
      KeyCheck(np, s);
      first_[np] = std::move(s);
      return;
    }
    case rung2::Step::kLoad:
      LoadAt(n, np, d);
      return;
    case rung2::Step::kRerun: {
      if (discard_active_ && np >= int64_t(cfg_.F) + 7) {
        rex::savestate::EndGpuDiscard();
        discard_active_ = false;
      }
      if (discard_gpu_ && np == int64_t(cfg_.F) + 8 && rerun_start_us_ != 0) {
        rerun_elapsed_us_ = ops_.now_us() - rerun_start_us_;
      }
      rung2::StateSet now;
      Capture(blk, d, &now);
      KeyCheck(np, now);
      const auto it = first_.find(np);
      Report(np, it != first_.end() ? &it->second : nullptr, now, true);
      if (sched_.Done()) Totals();
      return;
    }
    case rung2::Step::kLost:
      Linef(1, "[rb] rung2 lost: expected np=%lld got np=%lld", static_cast<long long>(sched_.Expected()),
            static_cast<long long>(np));
      return;
  }
}

void Rung2Hook::Finish() {
  if (!mu_.try_lock_for(std::chrono::milliseconds(2000))) {
    LogOp(1, "[rb] rung2 totals not printed: a cut still running");
    FlushLog();
    return;
  }
  std::lock_guard<std::timed_mutex> hold(mu_, std::adopt_lock);
  finished_ = true;
  Totals();
}

}  // namespace

const rung2::Rung2Config& Rung2Switches() {
  static const rung2::Rung2Config c = rung2::ParseRung2(std::getenv("DOA4_RB_RUNG2"),
                                                        std::getenv("DOA4_RB_RUNG2_CONTROL"),
                                                        std::getenv("DOA4_RB_RUNG2_PAD"));
  return c;
}

JudgeHook* MakeRung2(bool driver_on, void (*terminate)(uint32_t)) {
  const rung2::Rung2Config& c = Rung2Switches();
  if (!c.on) return nullptr;
  if (!c.refused.empty()) {
    LogOp(2, ("[rb] rung2 refused: " + c.refused).c_str());
    return nullptr;
  }
  if (!driver_on) {
    LogOp(2, "[rb] rung2 refused: driver off");
    return nullptr;
  }
  LogOp(0, rung2::OnLine(c).c_str());
  return new Rung2Hook(c, terminate);
}

void FinishRung2(JudgeHook* hook, const Driver& /*d*/) {
  if (hook == nullptr) return;
  static_cast<Rung2Hook*>(hook)->Finish();  // MakeRung2 makes every non-null rung2 slot
}

}  // namespace doa4::rb
