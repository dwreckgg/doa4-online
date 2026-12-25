// Host test for pure DOA ONLINE lobby rollback state machine (src/retail/rpo_rollback.h/.cpp).
// Standard C++20 only (no SDK, no Windows). Prints "PASSED: N checks, 0 failures".
#include "../../src/retail/rpo_rollback.h"
#include "../../src/rollback/rb_sfx.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

using namespace doa4::rpo::rb_core;

int g_checks = 0;
uint32_t g_armed = 0, g_unprotected = 0, g_hangs = 0, g_answered = 0;
int g_failures = 0;

void Check(bool cond, const char* expr, int line) {
  ++g_checks;
  if (!cond) {
    ++g_failures;
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
  }
}

#define CHECK(x) Check(static_cast<bool>(x), #x, __LINE__)

InputBytes MakeInput(uint32_t buttons, uint8_t tag = 0) {
  InputBytes b{};
  b[0] = uint8_t(buttons >> 24);
  b[1] = uint8_t(buttons >> 16);
  b[2] = uint8_t(buttons >> 8);
  b[3] = uint8_t(buttons);
  b[4] = tag;
  return b;
}

void TestSyncMatchAndCutKeys() {
  RollbackEngine eng;
  const uint64_t xuids[4] = {0x1001, 0x2002, 0, 0};
  eng.SyncMatch(0xAA01, 3, 2, xuids, 0, 2, 8);
  CHECK(eng.Active());
  CHECK(eng.Epoch() >= 1);
  const uint32_t ep1 = eng.Epoch();

  const int64_t k10 = MakeCutKey(ep1, 10);
  const int64_t k11 = MakeCutKey(ep1, 11);
  CHECK(k10 > 0);
  CHECK(k11 == k10 + 1);

  // Stalled / non-advancing cut-key dedup (Review Focus #1).
  CHECK(eng.ShouldSaveCut(k10));
  eng.NoteCutSaved(k10);
  CHECK(!eng.ShouldSaveCut(k10));
  CHECK(eng.ShouldSaveCut(k11));
  eng.NoteCutSaved(k11);
  CHECK(!eng.ShouldSaveCut(k11));

  // Match change increments epoch and resets cut dedup.
  eng.SyncMatch(0xAA02, 3, 2, xuids, 0, 2, 8);
  CHECK(eng.Epoch() == ep1 + 1);
  CHECK(MakeCutKey(eng.Epoch(), 10) > k11);
  CHECK(eng.ShouldSaveCut(MakeCutKey(eng.Epoch(), 10)));

  // state == 0 deactivates.
  eng.SyncMatch(0, 0, 2, xuids, 0, 2, 8);
  CHECK(!eng.Active());
}

void TestPredictionHitAndMispredictionRollback() {
  RollbackEngine eng;
  const uint64_t xuids[4] = {0x1001, 0x2002, 0, 0};
  eng.SyncMatch(0xBB01, 3, 2, xuids, 0, 1, 8);

  const InputBytes neutral{};
  const InputBytes p0_a = MakeInput(0x00001000, 1);
  const InputBytes p1_a = MakeInput(0x00002000, 2);
  const InputBytes p1_b = MakeInput(0x00004000, 3);

  // Seed ticks 1..10 with real inputs from both peers.
  for (uint32_t t = 1; t <= 10; ++t) {
    eng.RecordLocalInput(t, p0_a);
    eng.OnRemoteInput(0xBB01, 0x2002, t, p1_a);
    std::array<InputBytes, kMaxParticipants> out{};
    bool pred = false;
    CHECK(eng.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvanceReal);
    CHECK(!pred);
    CHECK(out[0] == p0_a);
    CHECK(out[1] == p1_a);
  }
  CHECK(eng.ConfirmedTick() == 10);
  CHECK(!eng.HasUnconfirmed(10));
  CHECK(!eng.CheckRollback(10).has_value());

  // Tick 11..13: local recorded, remote missing -> predict p1_a (last confirmed).
  for (uint32_t t = 11; t <= 13; ++t) {
    eng.RecordLocalInput(t, p0_a);
    std::array<InputBytes, kMaxParticipants> out{};
    bool pred = false;
    CHECK(eng.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvancePredicted);
    CHECK(pred);
    CHECK(out[0] == p0_a);
    CHECK(out[1] == p1_a);
  }
  CHECK(eng.ConfirmedTick() == 10);
  CHECK(eng.HasUnconfirmed(13));

  // Remote tick 11 arrives matching prediction -> hit, no rollback, confirmed advances to 11.
  eng.OnRemoteInput(0xBB01, 0x2002, 11, p1_a);
  CHECK(eng.ConfirmedTick() == 11);
  CHECK(!eng.CheckRollback(13).has_value());
  CHECK(eng.Summary().pred_hits == 1);
  CHECK(eng.Summary().pred_misses == 0);

  // Remote tick 12 arrives with p1_b != p1_a -> misprediction!
  eng.OnRemoteInput(0xBB01, 0x2002, 12, p1_b);
  CHECK(eng.Summary().pred_misses == 1);
  const auto plan = eng.CheckRollback(13);
  CHECK(plan.has_value());
  CHECK(plan->load_cut_tick == 11);
  CHECK(plan->first_resim_tick == 12);
  CHECK(plan->target_tick == 13);
  CHECK(plan->depth == 2);

  // Commit rollback -> enters re-sim; cut dedup resets to load_cut_tick (11).
  eng.BeginResim(*plan);
  CHECK(eng.ResimActive());
  CHECK(eng.ResimNextTick() == 12);
  CHECK(eng.ResimTargetTick() == 13);
  CHECK(eng.ResimFirstFrame());
  CHECK(!eng.ShouldSaveCut(MakeCutKey(eng.Epoch(), 11)));
  CHECK(eng.ShouldSaveCut(MakeCutKey(eng.Epoch(), 12)));

  // Re-sim tick 12 uses real p1_b; tick 13 re-predicts p1_b (new last confirmed!).
  {
    std::array<InputBytes, kMaxParticipants> out{};
    bool pred = false;
    CHECK(eng.PrepareTickInputs(12, true, out, &pred) == StepDecision::kAdvanceReal);
    CHECK(!pred);
    CHECK(out[0] == p0_a);
    CHECK(out[1] == p1_b);
    eng.CompleteResimTick();
    CHECK(eng.ResimActive());
    CHECK(eng.ResimNextTick() == 13);
  }
  {
    std::array<InputBytes, kMaxParticipants> out{};
    bool pred = false;
    CHECK(eng.PrepareTickInputs(13, true, out, &pred) == StepDecision::kAdvancePredicted);
    CHECK(pred);
    CHECK(out[0] == p0_a);
    CHECK(out[1] == p1_b);  // updated last confirmed!
    eng.CompleteResimTick();
    CHECK(!eng.ResimActive());
  }
  CHECK(eng.Summary().rollbacks == 1);
  CHECK(eng.Summary().max_depth == 2);
  CHECK(eng.Summary().resim_frames == 2);

  // Remote tick 13 arrives matching updated prediction p1_b -> zero second rollback!
  eng.OnRemoteInput(0xBB01, 0x2002, 13, p1_b);
  CHECK(!eng.CheckRollback(13).has_value());
  CHECK(eng.ConfirmedTick() == 13);
  CHECK(!eng.HasUnconfirmed(13));
  (void)neutral;
}

// A packet 128 ticks late shares its slot with a newer input: the newer one stays (rollback review B5).
void TestLateInputKeepsNewerSlot() {
  RollbackEngine eng;
  const uint64_t xuids[4] = {0x1001, 0x2002, 0, 0};
  eng.SyncMatch(0xCC05, 3, 2, xuids, 0, 1, 4);
  for (uint32_t t = 1; t <= 140; ++t) {
    eng.RecordLocalInput(t, MakeInput(t));
    if (t <= 138) eng.OnRemoteInput(0xCC05, 0x2002, t, MakeInput(t));
  }
  eng.OnRemoteInput(0xCC05, 0x2002, 140, MakeInput(0x140));  // 139 is still missing
  CHECK(eng.ConfirmedTick() == 138);
  eng.OnRemoteInput(0xCC05, 0x2002, 12, MakeInput(0xBAD));  // 140 - 128: the slot of 140
  eng.OnRemoteInput(0xCC05, 0x2002, 139, MakeInput(0x139));
  CHECK(eng.ConfirmedTick() == 140);
  std::array<InputBytes, kMaxParticipants> out{};
  bool pred = true;
  CHECK(eng.PrepareTickInputs(140, true, out, &pred) == StepDecision::kAdvanceReal);
  CHECK(!pred && out[1] == MakeInput(0x140));
}

void TestWindowCapAndResendHistory128() {
  RollbackEngine eng;
  const uint64_t xuids[4] = {0x1001, 0x2002, 0, 0};
  eng.SyncMatch(0xCC01, 3, 2, xuids, 0, 1, 4);  // window = 4

  // Record 60 local inputs (> 32 guest ring slots) and confirm up to 50.
  for (uint32_t t = 1; t <= 60; ++t) {
    eng.RecordLocalInput(t, MakeInput(t, uint8_t(t & 0xFF)));
    if (t <= 50) eng.OnRemoteInput(0xCC01, 0x2002, t, MakeInput(0));
  }
  CHECK(eng.ConfirmedTick() == 50);
  CHECK(eng.LocalSentMaxTick() == 60);

  // Review Focus #2: GetLocalInput serves ticks older than 32 slots back (e.g. tick 10 while at tick 60).
  InputBytes got{};
  CHECK(eng.GetLocalInput(10, &got));
  CHECK(got == MakeInput(10, 10));
  CHECK(eng.GetLocalInput(60, &got));
  CHECK(got == MakeInput(60, 60));

  // Ticks 51..54 allowed within window=4; tick 55 blocked -> kWaitWindow + window_stalls (earlier ticks predicted).
  for (uint32_t t = 51; t <= 54; ++t) {
    std::array<InputBytes, kMaxParticipants> out{};
    bool pred = false;
    CHECK(eng.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvancePredicted);
    CHECK(out[0] == MakeInput(t, uint8_t(t & 0xFF)));  // local always injected from 128-tick ring!
  }
  {
    std::array<InputBytes, kMaxParticipants> out{};
    bool pred = false;
    CHECK(eng.PrepareTickInputs(55, true, out, &pred) == StepDecision::kWaitWindow);
    CHECK(eng.Summary().window_stalls == 1);
  }
}

void TestFourPlayerTagConfirmedTick() {
  RollbackEngine eng;
  const uint64_t xuids[4] = {0x10, 0x20, 0x30, 0x40};
  eng.SyncMatch(0xDD01, 3, 4, xuids, 1, 2, 8);  // delay=2 -> tick 1 pre-confirmed neutral (match_InitPeerMask)
  CHECK(eng.ConfirmedTick() == 1);

  // Tick 2: first real wire frame for delay=2.
  eng.RecordLocalInput(2, MakeInput(0x20));
  eng.OnRemoteInput(0xDD01, 0x10, 2, MakeInput(0x10));
  eng.OnRemoteInput(0xDD01, 0x30, 2, MakeInput(0x30));
  CHECK(eng.ConfirmedTick() == 1);  // 0x40 still missing for tick 2!

  std::array<InputBytes, kMaxParticipants> out{};
  bool pred = false;
  CHECK(eng.PrepareTickInputs(2, true, out, &pred) == StepDecision::kAdvancePredicted);
  CHECK(pred);
  CHECK(out[0] == MakeInput(0x10));
  CHECK(out[1] == MakeInput(0x20));
  CHECK(out[2] == MakeInput(0x30));
  CHECK(out[3] == InputBytes{});  // neutral prediction for 0x40

  // Now 0x40 arrives with non-zero -> misprediction on tick 2, confirmed advances to 2.
  eng.OnRemoteInput(0xDD01, 0x40, 2, MakeInput(0x40));
  CHECK(eng.ConfirmedTick() == 2);
  const auto plan = eng.CheckRollback(2);
  CHECK(plan.has_value());
  CHECK(plan->load_cut_tick == 1);
  CHECK(plan->first_resim_tick == 2);
  CHECK(plan->depth == 1);
}

void TestFramePaceAndRbCapWire() {
  float ema = 0.0f;
  // No remote frame yet -> 0 (no pacing).
  CHECK(ComputeFramePaceUs(10, 0, 2, 60, &ema) == 0);

  // Perfectly synced at 44 ms RTT (L = 1.32f): local=100, remote_max=101 (delay=2 -> est_remote=99, diff=1.0, raw_ahead=-0.32).
  // Deadband holds exact 16667 us (60.000 Hz) — NEVER 15500 us (~64.5 Hz) which caused runaway drift!
  ema = -0.32f;
  int us = ComputeFramePaceUs(100, 101, 2, 44, &ema);
  CHECK(us == 16667);

  // Synced worst-case equal phase (+0.49f): still inside deadband (-0.75, +0.60) -> exact 16667 us (no mutual braking).
  ema = 0.49f;
  us = ComputeFramePaceUs(100, 101, 2, 17, &ema);  // raw_ahead = 100 - 99 - 0.51 = 0.49
  CHECK(us == 16667);

  // Genuinely behind peer (<= -0.75f): gentle 16000 us catch-up (~62.5 Hz).
  ema = -1.5f;
  us = ComputeFramePaceUs(98, 100, 2, 44, &ema);
  CHECK(us == 16000);

  // +1 frame ahead at 44 ms RTT (remote_max=100 -> raw_ahead=+0.68, ema>=0.60): MUST brake gently above 16667 us!
  ema = 0.68f;
  us = ComputeFramePaceUs(100, 100, 2, 44, &ema);
  CHECK(us > 16667 && us <= 18167);

  // +2 frames ahead at 44 ms RTT (remote_max=99 -> raw_ahead=+1.68): brakes harder so peer never locks at +1.75!
  ema = 1.68f;
  const int us2 = ComputeFramePaceUs(100, 99, 2, 44, &ema);
  CHECK(us2 > us && us2 <= 18167);

  // Large opponent hitch (+5.2f ahead): capped at 18167 us (16667 + 1500).
  ema = 5.0f;
  us = ComputeFramePaceUs(105, 100, 2, 60, &ema);
  CHECK(us == 18167);

  // Unknown RTT (e.g. 3s probe window after relay<->direct switch): hold exact 16667 us without corrupting EMA.
  ema = -0.25f;
  us = ComputeFramePaceUs(105, 100, 2, std::nullopt, &ema);
  CHECK(us == 16667);
  CHECK(ema == -0.25f);

  // 0xFFB3 RB_CAP wire format: strictly < 21 bytes (8 bytes) and byte +2 == 0x52 ('R' > 26).
  const auto pkt = PackRbCap(8);
  CHECK(pkt.size() == kRbCapBytes);
  CHECK(pkt.size() < 21);
  CHECK(pkt[0] == 0xFFu && pkt[1] == 0xB3u && pkt[2] == 0x52u);
  CHECK(IsRbCapPacket(pkt));
  const auto parsed = ParseRbCap(pkt);
  CHECK(parsed.has_value());
  CHECK(*parsed == 8);

  // Invalid / truncated / wrong magic refused.
  std::array<uint8_t, 8> bad = pkt;
  bad[1] = 0xB2u;
  CHECK(!IsRbCapPacket(bad));
  CHECK(!ParseRbCap(bad).has_value());
  CHECK(!ParseRbCap(std::span<const uint8_t>(pkt.data(), 4)).has_value());
}

void TestPhaseLockedPaceDeadline() {
  int64_t deadline = 0;
  // First call anchors deadline to now_us with zero sleep.
  CHECK(AdvancePaceDeadlineUs(1000000, 16667, &deadline) == 0);
  CHECK(deadline == 1000000);

  // Normal frame finishing 6667 us early sleeps 6667 us to land on exact 60 Hz phase (+16667).
  CHECK(AdvancePaceDeadlineUs(1010000, 16667, &deadline) == 6667);
  CHECK(deadline == 1016667);

  // Rollback resim burst runs 7333 us past deadline (now = 1040667 vs next = 1033334):
  // sleeps 0 on this frame AND preserves 60 Hz phase so the following fast frame sleeps to 1050001!
  CHECK(AdvancePaceDeadlineUs(1040667, 16667, &deadline) == 0);
  CHECK(deadline == 1033334);
  CHECK(AdvancePaceDeadlineUs(1044000, 16667, &deadline) == 6001);
  CHECK(deadline == 1050001);

  // Long stall (200 ms late): catch-up is clamped to at most 1 frame (16667 us) so we never burst multiple frames.
  CHECK(AdvancePaceDeadlineUs(1250001, 16667, &deadline) == 0);
  CHECK(deadline == 1250001 - 16667);

  // When braking (target_us > 16667): no catch-up credit (deadline clamps >= now_us).
  deadline = 2000000;
  CHECK(AdvancePaceDeadlineUs(2050000, 17500, &deadline) == 0);
  CHECK(deadline == 2050000);

  // target_us <= 0 resets deadline so next round re-anchors cleanly.
  CHECK(AdvancePaceDeadlineUs(2060000, 0, &deadline) == 0);
  CHECK(deadline == 0);
}

void TestProactiveResendGapVsStallAndCooldown() {
  // Cooldown is always >= 60 ms and >= 1.25 * RTT (never shorter than 1 full RTT!).
  CHECK(ProactiveResendCooldownUs(0) == 60000);
  CHECK(ProactiveResendCooldownUs(44) == 60000);
  CHECK(ProactiveResendCooldownUs(60) == 75000);
  CHECK(ProactiveResendCooldownUs(120) == 150000);

  // Gap age is aggressive (2 ticks); trailing-head stall age waits >= one_way + 4 ticks.
  const uint32_t gap_age = ProactiveResendMinAgeTicks(44, 2, /*is_gap=*/true);
  const uint32_t stall_age = ProactiveResendMinAgeTicks(44, 2, /*is_gap=*/false);
  CHECK(gap_age == 2u);
  CHECK(stall_age >= 6u);

  RollbackEngine eng;
  const uint64_t xuids[kMaxParticipants] = {0x1111u, 0x2222u, 0, 0};
  eng.SyncMatch(0xAA08u, 3u, 2u, xuids, 0u, /*delay=*/2u, /*window=*/8u);
  for (uint32_t t = 2; t <= 20; ++t) eng.RecordLocalInput(t, MakeInput(1));
  for (uint32_t t = 2; t <= 8; ++t) eng.OnRemoteInput(0xAA08u, 0x2222u, t, MakeInput(1));

  // Trailing head (max_remote_frame == 8, missing tick 9): NOT a gap -> suppressed until stall_min_age (6)!
  uint32_t p_idx = 99u, req_t = 0u;
  CHECK(!eng.NeedsProactiveResend(11u, 2u, 1000000, 60000, &p_idx, &req_t, 6u));
  CHECK(!eng.NeedsProactiveResend(14u, 2u, 1000000, 60000, &p_idx, &req_t, 6u));
  CHECK(eng.NeedsProactiveResend(15u, 2u, 1000000, 60000, &p_idx, &req_t, 6u));
  CHECK(p_idx == 1u && req_t == 9u);

  // Out-of-order gap (tick 10 arrives while tick 9 is still missing -> max_remote_frame == 10 > 9):
  // fires immediately at gap min_age = 2!
  RollbackEngine eng2;
  eng2.SyncMatch(0xAA09u, 3u, 2u, xuids, 0u, /*delay=*/2u, /*window=*/8u);
  for (uint32_t t = 2; t <= 20; ++t) eng2.RecordLocalInput(t, MakeInput(1));
  for (uint32_t t = 2; t <= 8; ++t) eng2.OnRemoteInput(0xAA09u, 0x2222u, t, MakeInput(1));
  eng2.OnRemoteInput(0xAA09u, 0x2222u, 10u, MakeInput(1));  // out-of-order! tick 9 is a confirmed gap.
  CHECK(eng2.NeedsProactiveResend(11u, 2u, 1000000, 60000, &p_idx, &req_t, 6u));
  CHECK(p_idx == 1u && req_t == 9u);
}

void TestHasAllRemoteReal() {
  RollbackEngine eng;
  const uint64_t xuids[kMaxParticipants] = {0x10, 0x20, 0x30, 0x40};
  eng.SyncMatch(0xAA10u, 3u, 4u, xuids, 1u, /*delay=*/2u, /*window=*/8u);
  CHECK(!eng.HasAllRemoteReal(2u));
  eng.OnRemoteInput(0xAA10u, 0x10, 2u, MakeInput(1));
  eng.OnRemoteInput(0xAA10u, 0x30, 2u, MakeInput(2));
  CHECK(!eng.HasAllRemoteReal(2u));
  eng.OnRemoteInput(0xAA10u, 0x40, 2u, MakeInput(3));
  CHECK(eng.HasAllRemoteReal(2u));
  CHECK(!eng.HasAllRemoteReal(3u));
}

void TestDelay1InitialTickConfirmed() {
  RollbackEngine eng;
  const uint64_t xuids[kMaxParticipants] = {0x1111u, 0x2222u, 0, 0};
  eng.SyncMatch(0xAA01u, 3u, 2u, xuids, 0u, /*delay=*/1u, /*window=*/8u);
  CHECK(eng.ConfirmedTick() == 0u);
  CHECK(!eng.HasRealInput(0u, 1u));
  CHECK(!eng.HasRealInput(1u, 1u));

  // If local tick 1 (frame 0 + delay) is NOT recorded yet, confirmed tick stays at 0 even when tick 2+ arrive.
  eng.OnRemoteInput(0xAA01u, 0x2222u, 1u, MakeInput(0x10));
  eng.RecordLocalInput(2u, MakeInput(0x20));
  eng.OnRemoteInput(0xAA01u, 0x2222u, 2u, MakeInput(0x21));
  CHECK(eng.ConfirmedTick() == 0u);

  // Once tick 1 local input is absorbed (via OnLocalInputStored or ring mirror), confirmed jumps directly to 2!
  eng.RecordLocalInput(1u, MakeInput(0x11));
  CHECK(eng.HasRealInput(0u, 1u));
  CHECK(eng.ConfirmedTick() == 2u);
}

void TestGetRealInputPreservedAfterRollback() {
  RollbackEngine eng;
  const uint64_t xuids[kMaxParticipants] = {0x1111u, 0x2222u, 0, 0};
  eng.SyncMatch(0xAA02u, 3u, 2u, xuids, 1u, /*delay=*/2u, /*window=*/8u);
  // Pre-send local inputs up to tick 12 (current tick 10 + delay 2), with distinct payloads.
  for (uint32_t t = 2; t <= 12; ++t) {
    eng.RecordLocalInput(t, MakeInput(static_cast<uint8_t>(0x40u + t)));
  }
  for (uint32_t t = 2; t <= 8; ++t) {
    eng.OnRemoteInput(0xAA02u, 0x1111u, t, MakeInput(0x01u));
  }
  // Predict ticks 9 and 10 (remote missing), then real remote 9 arrives with a different button -> depth-2 rollback!
  std::array<InputBytes, kMaxParticipants> inputs{};
  bool pred = false;
  CHECK(eng.PrepareTickInputs(9u, true, inputs, &pred) == StepDecision::kAdvancePredicted);
  CHECK(eng.PrepareTickInputs(10u, true, inputs, &pred) == StepDecision::kAdvancePredicted);
  eng.OnRemoteInput(0xAA02u, 0x1111u, 9u, MakeInput(0x99u));
  const auto plan = eng.CheckRollback(10u);
  CHECK(plan.has_value());
  CHECK(plan->load_cut_tick == 8u);
  CHECK(plan->depth == 2u);
  eng.BeginResim(*plan);

  // After LoadRpoCut(8) + BeginResim, local real inputs 9..12 (beyond load_cut_tick + delay) AND remote real input 9
  // must all remain retrievable via GetRealInput so the guest ring can be restored before any lockstep wait.
  InputBytes got{};
  for (uint32_t t = 9; t <= 12; ++t) {
    CHECK(eng.GetRealInput(1u, t, &got));
    CHECK(got == MakeInput(static_cast<uint8_t>(0x40u + t)));
  }
  CHECK(eng.GetRealInput(0u, 9u, &got));
  CHECK(got == MakeInput(0x99u));
  CHECK(!eng.GetRealInput(0u, 10u, &got));
}

void TestResimConfirmedCutPruning() {
  RollbackEngine eng;
  const uint64_t xuids[kMaxParticipants] = {0x1111u, 0x2222u, 0, 0};
  eng.SyncMatch(0xAA03u, 3u, 2u, xuids, 0u, /*delay=*/2u, /*window=*/8u);
  for (uint32_t t = 2; t <= 12; ++t) eng.RecordLocalInput(t, MakeInput(1));
  for (uint32_t t = 2; t <= 8; ++t) eng.OnRemoteInput(0xAA03u, 0x2222u, t, MakeInput(1));
  std::array<InputBytes, kMaxParticipants> out{};
  bool pred = false;
  CHECK(eng.PrepareTickInputs(9u, true, out, &pred) == StepDecision::kAdvancePredicted);
  CHECK(eng.PrepareTickInputs(10u, true, out, &pred) == StepDecision::kAdvancePredicted);
  CHECK(eng.PrepareTickInputs(11u, true, out, &pred) == StepDecision::kAdvancePredicted);
  // Real inputs arrive for 9 and 10 (10 is confirmed; 11 still unconfirmed). Mispred at 9 -> load cut 8, resim 9..11.
  eng.OnRemoteInput(0xAA03u, 0x2222u, 9u, MakeInput(0x55));
  eng.OnRemoteInput(0xAA03u, 0x2222u, 10u, MakeInput(0x56));
  CHECK(eng.ConfirmedTick() == 10u);
  const auto plan = eng.CheckRollback(11u);
  CHECK(plan.has_value());
  CHECK(plan->load_cut_tick == 8u);
  eng.BeginResim(*plan);
  // Done tick 9 < confirmed_tick (10): cannot ever be rolled back to again -> skip cut!
  CHECK(!eng.ShouldSaveResimCut(9u));
  // Done tick 10 == confirmed_tick (10): earliest future load_cut_tick -> MUST save cut!
  CHECK(eng.ShouldSaveResimCut(10u));
  eng.NoteCutSaved(MakeCutKey(eng.Epoch(), 10u));
  // Deduplicated once saved.
  CHECK(!eng.ShouldSaveResimCut(10u));
  // Done tick 11 > confirmed_tick (10): MUST save cut!
  CHECK(eng.ShouldSaveResimCut(11u));

  // Depth-2 rollback where first_resim_tick is the new confirmed tick (next tick still unconfirmed):
  // load_cut_tick is deduplicated by BeginResim's NoteCutSaved, while first_resim_tick MUST be saved on Path [A]!
  RollbackEngine eng2;
  eng2.SyncMatch(0xAA05u, 3u, 2u, xuids, 0u, /*delay=*/2u, /*window=*/8u);
  for (uint32_t t = 2; t <= 12; ++t) eng2.RecordLocalInput(t, MakeInput(1));
  for (uint32_t t = 2; t <= 8; ++t) eng2.OnRemoteInput(0xAA05u, 0x2222u, t, MakeInput(1));
  CHECK(eng2.PrepareTickInputs(9u, true, out, &pred) == StepDecision::kAdvancePredicted);
  CHECK(eng2.PrepareTickInputs(10u, true, out, &pred) == StepDecision::kAdvancePredicted);
  eng2.OnRemoteInput(0xAA05u, 0x2222u, 9u, MakeInput(0x77));
  CHECK(eng2.ConfirmedTick() == 9u);
  const auto plan2 = eng2.CheckRollback(10u);
  CHECK(plan2.has_value());
  CHECK(plan2->load_cut_tick == 8u);
  CHECK(plan2->depth == 2u);
  eng2.BeginResim(*plan2);
  // Before tick 9 finishes (resim_next == 9, done_tick == 8): deduplicated against load_cut_tick (8).
  CHECK(!eng2.ShouldSaveResimCut(8u));
  // After tick 9 finishes (resim_next == 10, done_tick == 9 == confirmed_tick): MUST save cut 9 so tick 10 can roll back to 9!
  eng2.CompleteResimTick();
  CHECK(eng2.ResimNextTick() == 10u);
  CHECK(eng2.ShouldSaveResimCut(eng2.ResimNextTick() - 1u));
}

void TestProactiveResendRequestAndCooldown() {
  RollbackEngine eng;
  const uint64_t xuids[kMaxParticipants] = {0x1111u, 0x2222u, 0, 0};
  eng.SyncMatch(0xAA04u, 3u, 2u, xuids, 0u, /*delay=*/2u, /*window=*/8u);
  for (uint32_t t = 2; t <= 15; ++t) eng.RecordLocalInput(t, MakeInput(1));
  for (uint32_t t = 2; t <= 8; ++t) eng.OnRemoteInput(0xAA04u, 0x2222u, t, MakeInput(1));
  // Remote tick 9 is missing; confirmed == 8.
  uint32_t p_idx = 99u, req_t = 0u;
  // Too young (current 11 < 9 + 3 = 12): no resend yet.
  CHECK(!eng.NeedsProactiveResend(11u, 3u, 1000000, 50000, &p_idx, &req_t));
  // Reaches age 3 (current 12 >= 9 + 3): fires resend for participant 1, tick 9!
  CHECK(eng.NeedsProactiveResend(12u, 3u, 1000000, 50000, &p_idx, &req_t));
  CHECK(p_idx == 1u);
  CHECK(req_t == 9u);
  CHECK(eng.Summary().proactive_resends == 1u);
  // Within cooldown (20 ms < 50 ms): suppressed.
  CHECK(!eng.NeedsProactiveResend(13u, 3u, 1020000, 50000, &p_idx, &req_t));
  // After cooldown (60 ms >= 50 ms): fires again.
  CHECK(eng.NeedsProactiveResend(14u, 3u, 1060000, 50000, &p_idx, &req_t));
  CHECK(req_t == 9u);
  CHECK(eng.Summary().proactive_resends == 2u);
  // Once tick 9 arrives, confirmed advances to 9; tick 10 is now the earliest missing tick.
  eng.OnRemoteInput(0xAA04u, 0x2222u, 9u, MakeInput(1));
  CHECK(eng.NeedsProactiveResend(14u, 3u, 1065000, 50000, &p_idx, &req_t));
  CHECK(req_t == 10u);
}

void TestOutOfOrderPacketEnforcesWindowCap() {
  RollbackEngine eng;
  const uint64_t xuids[kMaxParticipants] = {0x1111u, 0x2222u, 0, 0};
  eng.SyncMatch(0xAA06u, 3u, 2u, xuids, 0u, /*delay=*/2u, /*window=*/8u);
  for (uint32_t t = 2; t <= 30; ++t) eng.RecordLocalInput(t, MakeInput(1));
  for (uint32_t t = 2; t <= 10; ++t) eng.OnRemoteInput(0xAA06u, 0x2222u, t, MakeInput(1));
  CHECK(eng.ConfirmedTick() == 10u);

  // Tick 11 is dropped, while ticks 12..25 all arrive out-of-order!
  for (uint32_t t = 12; t <= 25; ++t) eng.OnRemoteInput(0xAA06u, 0x2222u, t, MakeInput(2));
  CHECK(eng.ConfirmedTick() == 10u);

  std::array<InputBytes, kMaxParticipants> out{};
  bool pred = false;
  // Tick 11 is predicted (distance 1 <= 8).
  CHECK(eng.PrepareTickInputs(11u, true, out, &pred) == StepDecision::kAdvancePredicted);
  CHECK(pred);
  CHECK(eng.HasPredictedBefore(12u));
  // Ticks 12..18 advance with real inputs (distance 2..8 <= 8).
  for (uint32_t t = 12; t <= 18; ++t) {
    CHECK(eng.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvanceReal);
    CHECK(!pred);
  }
  // Tick 19 has all_real == true, BUT tick 11 is still unconfirmed (19 - 10 = 9 > window 8):
  // MUST stall with kWaitWindow so rollback depth never exceeds 8 or evicts cut 10 from the 20-frame ring!
  CHECK(eng.PrepareTickInputs(19u, true, out, &pred) == StepDecision::kWaitWindow);
  CHECK(eng.Summary().window_stalls == 1u);

  // When tick 11 finally arrives (mispredicted), rollback depth is bounded to 8 (18 - 11 + 1 = 8), never 20 or 33!
  eng.OnRemoteInput(0xAA06u, 0x2222u, 11u, MakeInput(0x99));
  CHECK(eng.ConfirmedTick() == 25u);
  const auto plan = eng.CheckRollback(18u);
  CHECK(plan.has_value());
  CHECK(plan->load_cut_tick == 10u);
  CHECK(plan->depth == 8u);

  // Second check: if tick 11 matches prediction (hit), tick 19 immediately unblocks to kAdvanceReal.
  RollbackEngine eng2;
  eng2.SyncMatch(0xAA07u, 3u, 2u, xuids, 0u, /*delay=*/2u, /*window=*/8u);
  for (uint32_t t = 2; t <= 30; ++t) eng2.RecordLocalInput(t, MakeInput(1));
  for (uint32_t t = 2; t <= 10; ++t) eng2.OnRemoteInput(0xAA07u, 0x2222u, t, MakeInput(1));
  for (uint32_t t = 12; t <= 25; ++t) eng2.OnRemoteInput(0xAA07u, 0x2222u, t, MakeInput(1));
  CHECK(eng2.PrepareTickInputs(11u, true, out, &pred) == StepDecision::kAdvancePredicted);
  for (uint32_t t = 12; t <= 18; ++t) CHECK(eng2.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvanceReal);
  CHECK(eng2.PrepareTickInputs(19u, true, out, &pred) == StepDecision::kWaitWindow);
  eng2.OnRemoteInput(0xAA07u, 0x2222u, 11u, MakeInput(1));  // matches prediction!
  CHECK(!eng2.CheckRollback(18u).has_value());
  CHECK(!eng2.HasPredictedBefore(19u));
  CHECK(eng2.PrepareTickInputs(19u, true, out, &pred) == StepDecision::kAdvanceReal);
}

void TestAnalogFloatJitterDoesNotMispredict() {
  // Identical pad_buttons (bytes 0..3) with jittering raw analog floats (bytes 4..27) must count as a
  // prediction hit and never trigger false rollbacks (e.g. resting stick drift or unpatched peer floats).
  InputBytes prev{};
  prev[0] = 0x04;  // left stick octant bit
  prev[3] = 0x10;  // button bit
  prev[4] = 0x3C; prev[5] = 0x23; prev[6] = 0xD7; prev[7] = 0x0A;  // ~0.01f

  InputBytes jitter = prev;
  jitter[4] = 0x3C; jitter[5] = 0x30; jitter[6] = 0x00; jitter[7] = 0x00;  // slightly different float
  jitter[27] = 0xFF;

  InputBytes diff_btn = prev;
  diff_btn[3] = 0x11;

  CHECK(InputsEqualForRollback(prev, jitter));
  CHECK(!InputsEqualForRollback(prev, diff_btn));

  RollbackEngine eng;
  const uint64_t xuids[kMaxParticipants] = {0x1001, 0x2002, 0, 0};
  eng.SyncMatch(0xEE01, 3, 2, xuids, 0, /*delay=*/1, /*window=*/8);
  eng.RecordLocalInput(1, MakeInput(0));
  eng.OnRemoteInput(0xEE01, 0x2002, 1, prev);
  std::array<InputBytes, kMaxParticipants> out{};
  bool pred = false;
  CHECK(eng.PrepareTickInputs(1, true, out, &pred) == StepDecision::kAdvanceReal);

  // Predict tick 2 (uses `prev`), then receive `jitter` (same pad_buttons, different floats) -> HIT, no rollback!
  eng.RecordLocalInput(2, MakeInput(0));
  CHECK(eng.PrepareTickInputs(2, true, out, &pred) == StepDecision::kAdvancePredicted);
  CHECK(pred);
  eng.OnRemoteInput(0xEE01, 0x2002, 2, jitter);
  CHECK(!eng.CheckRollback(2).has_value());
  CHECK(eng.Summary().pred_hits == 1);
  CHECK(eng.Summary().pred_misses == 0);
  // Real wire bytes are still stored verbatim in history.
  InputBytes stored{};
  CHECK(eng.GetRealInput(1, 2, &stored));
  CHECK(stored == jitter);

  // Tick 3: receive `diff_btn` (buttons changed) -> MISS and rollback!
  eng.RecordLocalInput(3, MakeInput(0));
  CHECK(eng.PrepareTickInputs(3, true, out, &pred) == StepDecision::kAdvancePredicted);
  eng.OnRemoteInput(0xEE01, 0x2002, 3, diff_btn);
  CHECK(eng.CheckRollback(3).has_value());
  CHECK(eng.Summary().pred_hits == 1);
  CHECK(eng.Summary().pred_misses == 1);
}

void TestLiveSfxTickRollbackDedup() {
  // Mirrors rpo_rollback_runtime.cpp OnFrameHead + OnMatchStepPre + SfxJournal:
  // On a live pass where v.tick == current_tick (e.g. 10), OnMatchStepPre advances next_tick = 11.
  // Any grab/hold/hit SFX played during that tick MUST be tagged with LiveSfxTick(10) == 11 so that:
  //  1. PruneConfirmed(10) on the next frame does NOT delete tick 11's unconfirmed SFX.
  //  2. BeginResim(plan->first_resim_tick == 11) moves tick 11's SFX into prev_entries_,
  //     deduplicating it on a 1-frame rollback and cancelling it if it turns out to be a phantom.
  RollbackEngine eng;
  doa4::rb::sfx::SfxJournal sfx;
  const uint64_t xuids[4] = {0x1001, 0x2002, 0, 0};
  eng.SyncMatch(0xFF01, 3, 2, xuids, 0, 1, 8);

  const InputBytes p0 = MakeInput(0x00001000, 1);
  const InputBytes p1_a = MakeInput(0x00002000, 2);
  const InputBytes p1_b = MakeInput(0x00004000, 3);
  std::array<InputBytes, kMaxParticipants> out{};
  bool pred = false;

  // Confirm ticks 1..10.
  for (uint32_t t = 1; t <= 10; ++t) {
    eng.RecordLocalInput(t, p0);
    eng.OnRemoteInput(0xFF01, 0x2002, t, p1_a);
    CHECK(eng.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvanceReal);
    eng.NoteTickAdvanced(t);
  }
  CHECK(eng.ConfirmedTick() == 10);

  // Live pass at v.tick == 10: steps next_tick = 11 (predicted) and plays grab SFX 0x555 (handle 77).
  const uint32_t sfx_tick_11 = LiveSfxTick(10);
  eng.RecordLocalInput(11, p0);
  CHECK(eng.PrepareTickInputs(11, true, out, &pred) == StepDecision::kAdvancePredicted);
  CHECK(!sfx.TryDedup(sfx_tick_11, 0x555u).has_value());
  sfx.RecordPlayed(sfx_tick_11, 0x555u, 77);
  eng.NoteTickAdvanced(11);

  // Next live pass at v.tick == 11: PruneConfirmed(10) runs before tick 11 mispredicts!
  sfx.PruneConfirmed(static_cast<int32_t>(eng.ConfirmedTick()));
  CHECK(sfx.LiveCount() == 1);  // tick 11 is still unconfirmed; must NOT be pruned!

  // Remote tick 11 arrives with different buttons -> 1-frame rollback (load_cut=10, first_resim=11, target=11).
  eng.OnRemoteInput(0xFF01, 0x2002, 11, p1_b);
  const auto plan1 = eng.CheckRollback(11);
  CHECK(plan1.has_value());
  CHECK(plan1->load_cut_tick == 10);
  CHECK(plan1->first_resim_tick == 11);
  CHECK(plan1->target_tick == 11);
  eng.BeginResim(*plan1);
  sfx.BeginResim(plan1->first_resim_tick);

  // Re-sim tick 11 plays the same grab SFX 0x555 -> MUST deduplicate and return original handle 77!
  const std::optional<int32_t> deduped = sfx.TryDedup(plan1->first_resim_tick, 0x555u);
  CHECK(deduped.has_value() && *deduped == 77);
  eng.CompleteResimTick();
  CHECK(sfx.EndResim().empty());

  // Now test 2-frame rollback where first_resim_tick (12) plays a phantom hold SFX (0x666, handle 88)
  // and second tick (13) plays a surviving hit SFX (0x777, handle 89).
  const uint32_t sfx_tick_12 = LiveSfxTick(11);
  eng.RecordLocalInput(12, p0);
  CHECK(eng.PrepareTickInputs(12, true, out, &pred) == StepDecision::kAdvancePredicted);
  sfx.RecordPlayed(sfx_tick_12, 0x666u, 88);
  eng.NoteTickAdvanced(12);

  // Confirmed tick is now 11; pruning 11 must preserve tick 12's SFX.
  CHECK(eng.ConfirmedTick() == 11);
  sfx.PruneConfirmed(static_cast<int32_t>(eng.ConfirmedTick()));
  CHECK(sfx.LiveCount() == 1);

  const uint32_t sfx_tick_13 = LiveSfxTick(12);
  eng.RecordLocalInput(13, p0);
  CHECK(eng.PrepareTickInputs(13, true, out, &pred) == StepDecision::kAdvancePredicted);
  sfx.RecordPlayed(sfx_tick_13, 0x777u, 89);
  eng.NoteTickAdvanced(13);

  eng.OnRemoteInput(0xFF01, 0x2002, 12, p1_a);
  const auto plan2 = eng.CheckRollback(13);
  CHECK(plan2.has_value());
  CHECK(plan2->first_resim_tick == 12);
  CHECK(plan2->target_tick == 13);
  eng.BeginResim(*plan2);
  sfx.BeginResim(plan2->first_resim_tick);
  // Tick 12 no longer plays 0x666 (phantom); tick 13 still plays 0x777 (deduped -> handle 89).
  eng.CompleteResimTick();
  const std::optional<int32_t> deduped13 = sfx.TryDedup(eng.ResimNextTick(), 0x777u);
  CHECK(deduped13.has_value() && *deduped13 == 89);
  eng.CompleteResimTick();
  const std::vector<int32_t> cancelled = sfx.EndResim();
  CHECK(cancelled.size() == 1 && cancelled[0] == 88);
}

void TestPrepareTickInputsStallsWhenMispredictionPending() {
  // Regression for Match 1 max_depth=9 > window=8: when tick 11 was predicted, ticks 12..18 arrived out-of-order,
  // and tick 11 then arrives inside OnMatchStepPre's DrainCarrierInputsLocked with a MISPREDICTION,
  // AdvanceConfirmedTick() advances confirmed_tick_ to 18. PrepareTickInputs(19) MUST still return kWaitWindow
  // instead of advancing tick 19 before OnFrameHead runs CheckRollback(18), keeping depth <= window_!
  RollbackEngine eng;
  const uint64_t xuids[kMaxParticipants] = {0x1111u, 0x2222u, 0, 0};
  eng.SyncMatch(0xAA08u, 3u, 2u, xuids, 0u, /*delay=*/1u, /*window=*/8u);
  std::array<InputBytes, kMaxParticipants> out{};
  bool pred = false;

  for (uint32_t t = 1; t <= 10; ++t) {
    eng.RecordLocalInput(t, MakeInput(0));
    eng.OnRemoteInput(0xAA08u, 0x2222u, t, MakeInput(1));
    CHECK(eng.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvanceReal);
  }
  CHECK(eng.ConfirmedTick() == 10u);

  // Record local 11..20 and out-of-order remote 12..19 (tick 11 missing).
  for (uint32_t t = 11; t <= 20; ++t) eng.RecordLocalInput(t, MakeInput(0));
  for (uint32_t t = 12; t <= 19; ++t) eng.OnRemoteInput(0xAA08u, 0x2222u, t, MakeInput(1));

  // Predict tick 11, then advance 12..18 (now 8 ticks past confirmed=10).
  CHECK(eng.PrepareTickInputs(11u, true, out, &pred) == StepDecision::kAdvancePredicted);
  for (uint32_t t = 12; t <= 18; ++t) {
    CHECK(eng.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvanceReal);
  }

  // Now tick 11 arrives mid-frame (OnMatchStepPre) with a DIFFERENT input (misprediction!):
  // confirmed_tick_ jumps to 19, yet earliest_mispred_tick_ is 11!
  eng.OnRemoteInput(0xAA08u, 0x2222u, 11u, MakeInput(99));
  CHECK(eng.ConfirmedTick() == 19u);

  // PrepareTickInputs(19) MUST stall (kWaitWindow) while misprediction at 11 is pending rollback!
  CHECK(eng.PrepareTickInputs(19u, true, out, &pred) == StepDecision::kWaitWindow);

  // Shallow pending misprediction (tick - earliest_mispred_tick_ < window_) must NOT cause an unnecessary frame stall:
  // predict tick 11, advance 12..14, then mispredict at 11 -> advancing tick 15 yields depth = 15 - 11 + 1 = 5 <= 8.
  {
    RollbackEngine shallow;
    shallow.SyncMatch(0xAA09u, 3u, 2u, xuids, 0u, /*delay=*/1u, /*window=*/8u);
    for (uint32_t t = 1; t <= 10; ++t) {
      shallow.RecordLocalInput(t, MakeInput(0));
      shallow.OnRemoteInput(0xAA09u, 0x2222u, t, MakeInput(1));
      CHECK(shallow.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvanceReal);
    }
    for (uint32_t t = 11; t <= 16; ++t) shallow.RecordLocalInput(t, MakeInput(0));
    for (uint32_t t = 12; t <= 15; ++t) shallow.OnRemoteInput(0xAA09u, 0x2222u, t, MakeInput(1));
    CHECK(shallow.PrepareTickInputs(11u, true, out, &pred) == StepDecision::kAdvancePredicted);
    for (uint32_t t = 12; t <= 14; ++t) {
      CHECK(shallow.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvanceReal);
    }
    shallow.OnRemoteInput(0xAA09u, 0x2222u, 11u, MakeInput(99));
    CHECK(shallow.PrepareTickInputs(15u, true, out, &pred) == StepDecision::kAdvanceReal);
    CHECK(shallow.Summary().window_stalls == 0u);
  }

  // CheckRollback(18) yields depth == 8 (<= window), NOT 9!
  const auto plan = eng.CheckRollback(18u);
  CHECK(plan.has_value());
  if (plan) {
    CHECK(plan->load_cut_tick == 10u);
    CHECK(plan->first_resim_tick == 11u);
    CHECK(plan->target_tick == 18u);
    CHECK(plan->depth == 8u);
  }
}

void TestLoadRefusedClearsStalePredictionsAcrossRoundBoundary() {
  // Regression for dead_or_alive_4_013.log: when rollback load is refused mid-round (e.g. kSitesDiffer),
  // remaining predicted ticks from that round used to keep `used_predicted = true`, so late-arriving remote
  // inputs during lockstep fallback re-armed `has_mispred_` at the old round's tick. When the next round
  // called ClearRoundFallback(), CheckRollback() immediately asked for a ~1000-frame rollback to the
  // previous round ("driver not ready"), knocking the next round into lockstep too.
  RollbackEngine eng;
  const uint64_t xuids[kMaxParticipants] = {0x1111u, 0x2222u, 0, 0};
  eng.SyncMatch(0xAB10u, 3u, 2u, xuids, 0u, /*delay=*/1u, /*window=*/8u);
  std::array<InputBytes, kMaxParticipants> out{};
  bool pred = false;

  const InputBytes p0 = MakeInput(0x0001u);
  const InputBytes p1_old = MakeInput(0x0010u);
  const InputBytes p1_new = MakeInput(0x0020u);

  for (uint32_t t = 1; t <= 10; ++t) {
    eng.RecordLocalInput(t, p0);
    eng.OnRemoteInput(0xAB10u, 0x2222u, t, p1_old);
    CHECK(eng.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvanceReal);
  }

  // Predict ticks 11..14 (4 frames ahead).
  for (uint32_t t = 11; t <= 14; ++t) {
    eng.RecordLocalInput(t, p0);
    CHECK(eng.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvancePredicted);
    CHECK(pred);
  }

  // Tick 11 arrives with misprediction -> rollback refused (e.g. kSitesDiffer).
  eng.OnRemoteInput(0xAB10u, 0x2222u, 11u, p1_new);
  CHECK(eng.CheckRollback(14u).has_value());
  CHECK(eng.NoteLoadRefused(0, true) == LoadRefusal::kRetry);
  CHECK(eng.NoteLoadRefused(kLoadRetryLimitUs, true) == LoadRefusal::kGaveUp);
  CHECK(eng.RoundFallback());
  CHECK(!eng.HasPendingMisprediction());
  CHECK(!eng.CheckRollback(14u).has_value());

  // Remaining ticks 12..14 arrive during lockstep fallback with different inputs -> MUST NOT re-arm misprediction!
  for (uint32_t t = 12; t <= 14; ++t) {
    eng.OnRemoteInput(0xAB10u, 0x2222u, t, p1_new);
  }
  CHECK(!eng.HasPendingMisprediction());

  // Run lockstep through the rest of the round (ticks 15..99).
  for (uint32_t t = 15; t <= 99; ++t) {
    eng.RecordLocalInput(t, p0);
    eng.OnRemoteInput(0xAB10u, 0x2222u, t, p1_new);
    CHECK(eng.PrepareTickInputs(t, /*allow_predict=*/false, out, &pred) == StepDecision::kAdvanceReal);
  }

  // Next round starts at tick 100: ClearRoundFallback() re-enables rollback cleanly with zero stale plan!
  eng.ClearRoundFallback();
  CHECK(!eng.RoundFallback());
  CHECK(!eng.HasPendingMisprediction());
  CHECK(!eng.CheckRollback(100u).has_value());

  // Verify normal rollback works again in the new round.
  eng.RecordLocalInput(100u, p0);
  eng.OnRemoteInput(0xAB10u, 0x2222u, 100u, p1_new);
  CHECK(eng.PrepareTickInputs(100u, true, out, &pred) == StepDecision::kAdvanceReal);
  eng.RecordLocalInput(101u, p0);
  eng.RecordLocalInput(102u, p0);
  CHECK(eng.PrepareTickInputs(101u, true, out, &pred) == StepDecision::kAdvancePredicted);
  CHECK(eng.PrepareTickInputs(102u, true, out, &pred) == StepDecision::kAdvancePredicted);
  eng.OnRemoteInput(0xAB10u, 0x2222u, 101u, p1_old);
  const auto plan = eng.CheckRollback(102u);
  CHECK(plan.has_value());
  if (plan) {
    CHECK(plan->load_cut_tick == 100u);
    CHECK(plan->first_resim_tick == 101u);
    CHECK(plan->depth == 2u);
  }
}

// Brings `eng` to the state after a rolled-back knockout. Ticks 97..100 are predicted and tick 100 shows a knockout;
// the peer's real tick 97 (a guard) undoes it, and 97..100 are simulated again with 98..100 still predicted. The fight
// state byte then goes "knockout" -> "round", which OnFrameHead reads as a new round and calls ClearRoundFallback().
void RunToUndoneKnockout(RollbackEngine& eng, uint64_t match_id, const InputBytes& idle, const InputBytes& guard) {
  const uint64_t xuids[kMaxParticipants] = {0x1111u, 0x2222u, 0, 0};
  eng.SyncMatch(match_id, 3u, 2u, xuids, 0u, /*delay=*/2u, /*window=*/8u);
  std::array<InputBytes, kMaxParticipants> out{};
  bool pred = false;
  for (uint32_t t = 1; t <= 102; ++t) eng.RecordLocalInput(t, idle);
  for (uint32_t t = 1; t <= 96; ++t) eng.OnRemoteInput(match_id, 0x2222u, t, idle);
  for (uint32_t t = 1; t <= 96; ++t) CHECK(eng.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvanceReal);
  for (uint32_t t = 97; t <= 100; ++t) {
    CHECK(eng.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvancePredicted);
  }
  eng.OnRemoteInput(match_id, 0x2222u, 97u, guard);
  const auto plan = eng.CheckRollback(100u);
  CHECK(plan.has_value() && plan->load_cut_tick == 96u && plan->depth == 4u);
  if (!plan) return;
  eng.BeginResim(*plan);
  for (uint32_t guard_steps = 0; eng.ResimActive() && guard_steps < 16u; ++guard_steps) {
    (void)eng.PrepareTickInputs(eng.ResimNextTick(), true, out, &pred);
    eng.CompleteResimTick();
  }
  CHECK(!eng.ResimActive());
  CHECK(!eng.RoundFallback());
}

void TestUndoneKnockoutKeepsPredictedMarkers() {
  // The re-simulated ticks 98..100 used predictions. If the "new round" call forgets that, a real input that differs
  // from its prediction plans no rollback and the two copies stay apart for the rest of the match.
  const InputBytes idle = MakeInput(0), guard = MakeInput(0x0004u), other = MakeInput(0x0008u);
  RollbackEngine eng;
  RunToUndoneKnockout(eng, 0xAB20u, idle, guard);

  eng.ClearRoundFallback();

  eng.OnRemoteInput(0xAB20u, 0x2222u, 98u, guard);  // as predicted
  CHECK(!eng.HasPendingMisprediction());
  eng.OnRemoteInput(0xAB20u, 0x2222u, 99u, other);  // not as predicted
  const auto plan = eng.CheckRollback(100u);
  CHECK(plan.has_value());
  if (plan) {
    CHECK(plan->load_cut_tick == 98u);
    CHECK(plan->first_resim_tick == 99u);
    CHECK(plan->depth == 2u);
  }
}

void TestUndoneKnockoutKeepsPendingMisprediction() {
  // The same, with the differing input already in before the "new round" call (it arrived inside the last match step).
  const InputBytes idle = MakeInput(0), guard = MakeInput(0x0004u), other = MakeInput(0x0008u);
  RollbackEngine eng;
  RunToUndoneKnockout(eng, 0xAB21u, idle, guard);
  eng.OnRemoteInput(0xAB21u, 0x2222u, 98u, other);
  CHECK(eng.HasPendingMisprediction());

  eng.ClearRoundFallback();

  CHECK(eng.HasPendingMisprediction());
  const auto plan = eng.CheckRollback(100u);
  CHECK(plan.has_value() && plan->load_cut_tick == 97u && plan->depth == 3u);
}

// Ticks 1..10 real, 11..14 predicted, and the peer's real tick `wrong_tick` differs from its prediction. Local inputs are
// sent through tick 20.
void RunToMisprediction(RollbackEngine& eng, uint64_t match_id, uint32_t wrong_tick, const InputBytes& old_input,
                        const InputBytes& new_input) {
  const uint64_t xuids[kMaxParticipants] = {0x1111u, 0x2222u, 0, 0};
  eng.SyncMatch(match_id, 3u, 2u, xuids, 0u, /*delay=*/1u, /*window=*/8u);
  std::array<InputBytes, kMaxParticipants> out{};
  bool pred = false;
  for (uint32_t t = 1; t <= 20; ++t) eng.RecordLocalInput(t, MakeInput(0x0001u));
  for (uint32_t t = 1; t <= 10; ++t) {
    eng.OnRemoteInput(match_id, 0x2222u, t, old_input);
    CHECK(eng.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvanceReal);
  }
  for (uint32_t t = 11; t <= 14; ++t) {
    CHECK(eng.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvancePredicted);
  }
  eng.OnRemoteInput(match_id, 0x2222u, wrong_tick, new_input);
  CHECK(eng.CheckRollback(14u).has_value());
}

void TestRefusedLoadHoldsTheTickUntilItLoads() {
  // The state after a refused load is the wrong one. Stepping it with real inputs (the old "lockstep this round") keeps
  // the error for the rest of the match, so the tick is held and the same load is asked again.
  const InputBytes old_input = MakeInput(0x0010u), new_input = MakeInput(0x0020u);
  RollbackEngine eng;
  std::array<InputBytes, kMaxParticipants> out{};
  bool pred = false;
  RunToMisprediction(eng, 0xAC01u, 12u, old_input, new_input);
  CHECK(!eng.LoadHeld());

  constexpr int64_t kFrame = 16667;
  const int64_t t0 = 7'000'000;  // a clock that does not start at 0
  CHECK(eng.NoteLoadRefused(t0, true) == LoadRefusal::kRetry);
  CHECK(eng.LoadHeld());
  CHECK(!eng.RoundFallback());
  // No step, whether tick 15's inputs are in or not, and whether prediction is allowed or not.
  CHECK(eng.PrepareTickInputs(15u, true, out, &pred) == StepDecision::kWaitWindow);
  CHECK(eng.PrepareTickInputs(15u, false, out, &pred) == StepDecision::kWaitWindow);
  for (uint32_t t = 13; t <= 15; ++t) eng.OnRemoteInput(0xAC01u, 0x2222u, t, new_input);
  CHECK(eng.PrepareTickInputs(15u, true, out, &pred) == StepDecision::kWaitWindow);
  CHECK(eng.PrepareTickInputs(15u, false, out, &pred) == StepDecision::kWaitWindow);
  CHECK(eng.Summary().window_stalls == 0u);  // not a stall for a late peer

  // The next head asks for the same rollback. Tick 11 arrives during the hold and was wrong too: the plan reaches back.
  auto plan = eng.CheckRollback(14u);
  CHECK(plan.has_value() && plan->load_cut_tick == 11u && plan->depth == 3u);
  CHECK(eng.NoteLoadRefused(t0 + kFrame, true) == LoadRefusal::kRetry);
  eng.OnRemoteInput(0xAC01u, 0x2222u, 11u, new_input);
  plan = eng.CheckRollback(14u);
  CHECK(plan.has_value() && plan->load_cut_tick == 10u && plan->first_resim_tick == 11u && plan->depth == 4u);
  CHECK(eng.LoadHeld());
  CHECK(eng.PrepareTickInputs(15u, true, out, &pred) == StepDecision::kWaitWindow);
  // Every input to tick 15 is in, but ticks 11..14 ran on wrong ones: nothing past tick 10 may be published as final.
  CHECK(eng.ConfirmedTick() == 15u && eng.SettledTick() == 10u);
  CHECK(eng.Summary().load_refused == 1u);  // one refused rollback, however many tries it takes
  if (!plan) return;

  // The third try loads: the hold ends, and 11..14 run again on the real inputs.
  eng.BeginResim(*plan);
  CHECK(!eng.LoadHeld());
  for (uint32_t t = 11; t <= 14; ++t) {
    CHECK(eng.ResimActive() && eng.ResimNextTick() == t);
    CHECK(eng.PrepareTickInputs(t, true, out, &pred) == StepDecision::kAdvanceReal);
    CHECK(out[1] == new_input);
    eng.CompleteResimTick();
  }
  CHECK(!eng.ResimActive());
  CHECK(!eng.HasPendingMisprediction());
  CHECK(eng.SettledTick() == 15u);
  CHECK(eng.PrepareTickInputs(15u, true, out, &pred) == StepDecision::kAdvanceReal);

  // A refusal much later is a new one with its own time limit.
  CHECK(eng.PrepareTickInputs(16u, true, out, &pred) == StepDecision::kAdvancePredicted);
  eng.OnRemoteInput(0xAC01u, 0x2222u, 16u, old_input);
  CHECK(eng.CheckRollback(16u).has_value());
  CHECK(eng.NoteLoadRefused(t0 + 60'000'000, true) == LoadRefusal::kRetry);
  CHECK(eng.LoadHeld());
  CHECK(eng.Summary().load_refused == 2u);
}

void TestRefusedLoadGivesUpAtTheLimit() {
  // A load that never succeeds must not freeze the match: at the limit the round goes on in lockstep, as before.
  const InputBytes old_input = MakeInput(0x0010u), new_input = MakeInput(0x0020u);
  RollbackEngine eng;
  std::array<InputBytes, kMaxParticipants> out{};
  bool pred = false;
  RunToMisprediction(eng, 0xAC02u, 11u, old_input, new_input);
  const int64_t t0 = 7'000'000;
  CHECK(eng.NoteLoadRefused(t0, true) == LoadRefusal::kRetry);
  CHECK(eng.NoteLoadRefused(t0 + kLoadRetryLimitUs - 1, true) == LoadRefusal::kRetry);
  CHECK(eng.LoadHeld() && !eng.RoundFallback());
  CHECK(eng.CheckRollback(14u).has_value());
  CHECK(eng.SettledTick() == 10u);
  CHECK(eng.NoteLoadRefused(t0 + kLoadRetryLimitUs, true) == LoadRefusal::kGaveUp);
  CHECK(eng.SettledTick() == eng.ConfirmedTick());
  CHECK(!eng.LoadHeld() && eng.RoundFallback());
  CHECK(!eng.HasPendingMisprediction());
  CHECK(!eng.CheckRollback(14u).has_value());
  CHECK(eng.Summary().load_refused == 1u);
  // The match steps again on real inputs, and only on those.
  CHECK(eng.PrepareTickInputs(15u, false, out, &pred) == StepDecision::kWaitLockstep);
  for (uint32_t t = 12; t <= 15; ++t) eng.OnRemoteInput(0xAC02u, 0x2222u, t, new_input);
  CHECK(!eng.HasPendingMisprediction());
  CHECK(eng.PrepareTickInputs(15u, false, out, &pred) == StepDecision::kAdvanceReal);
}

void TestRefusedLoadLimitIsNotExtended() {
  // An earlier wrong tick found during the hold deepens the plan; the time limit still runs from the first refusal.
  const InputBytes old_input = MakeInput(0x0010u), new_input = MakeInput(0x0020u);
  RollbackEngine eng;
  RunToMisprediction(eng, 0xAC06u, 12u, old_input, new_input);
  const int64_t t0 = 7'000'000;
  CHECK(eng.NoteLoadRefused(t0, true) == LoadRefusal::kRetry);
  eng.OnRemoteInput(0xAC06u, 0x2222u, 11u, new_input);
  CHECK(eng.NoteLoadRefused(t0 + kLoadRetryLimitUs - 1, true) == LoadRefusal::kRetry);
  CHECK(eng.NoteLoadRefused(t0 + kLoadRetryLimitUs, true) == LoadRefusal::kGaveUp);
}

void TestLostCutGivesUpAtOnce() {
  // Holding everyone for a load that can never work only adds a freeze.
  const InputBytes old_input = MakeInput(0x0010u), new_input = MakeInput(0x0020u);
  std::array<InputBytes, kMaxParticipants> out{};
  bool pred = false;
  {  // Lost at the first refusal.
    RollbackEngine eng;
    RunToMisprediction(eng, 0xAC07u, 11u, old_input, new_input);
    CHECK(eng.NoteLoadRefused(7'000'000, false) == LoadRefusal::kGaveUp);
    CHECK(!eng.LoadHeld() && eng.RoundFallback() && !eng.HasPendingMisprediction());
    CHECK(eng.Summary().load_refused == 1u);
    CHECK(eng.PrepareTickInputs(15u, false, out, &pred) == StepDecision::kWaitLockstep);
  }
  {  // Lost during the hold.
    RollbackEngine eng;
    RunToMisprediction(eng, 0xAC08u, 11u, old_input, new_input);
    CHECK(eng.NoteLoadRefused(7'000'000, true) == LoadRefusal::kRetry);
    CHECK(eng.NoteLoadRefused(7'016'667, false) == LoadRefusal::kGaveUp);
    CHECK(!eng.LoadHeld() && eng.RoundFallback());
    CHECK(eng.Summary().load_refused == 1u);
  }
}

void TestRefusedLoadHoldEndsWithTheMatch() {
  const InputBytes old_input = MakeInput(0x0010u), new_input = MakeInput(0x0020u);
  const uint64_t xuids[kMaxParticipants] = {0x1111u, 0x2222u, 0, 0};
  {  // The match ends during the hold.
    RollbackEngine eng;
    RunToMisprediction(eng, 0xAC03u, 11u, old_input, new_input);
    CHECK(eng.NoteLoadRefused(1000, true) == LoadRefusal::kRetry);
    CHECK(eng.LoadHeld());
    eng.SyncMatch(0u, 0u, 0u, xuids, 0u, 1u, 8u);
    CHECK(!eng.Active() && !eng.LoadHeld());
  }
  {  // The next match (a new id with no gap) starts free, and its first refusal has the whole limit.
    RollbackEngine eng;
    RunToMisprediction(eng, 0xAC04u, 11u, old_input, new_input);
    CHECK(eng.NoteLoadRefused(1000, true) == LoadRefusal::kRetry);
    RunToMisprediction(eng, 0xAC05u, 11u, old_input, new_input);
    CHECK(!eng.LoadHeld());
    CHECK(eng.NoteLoadRefused(1000 + kLoadRetryLimitUs, true) == LoadRefusal::kRetry);
  }
}

// DOA4_RPO_SIM_REFUSE_LOADS=every,tries: which load attempts are refused.
void TestLoadRefuserPicksAttempts() {
  using Act = LoadRefuser::Act;
  {  // Off: nothing, and a rollback seen while off is not counted.
    LoadRefuser r;
    for (int i = 0; i < 5; ++i) CHECK(r.Next(0u, 3u, false) == Act::kNone);
    CHECK(r.Next(2u, 1u, false) == Act::kNone);
    CHECK(r.Next(2u, 1u, false) == Act::kRefuse);
  }
  {  // Every 3rd rollback, 2 attempts: the third attempt of that rollback goes through.
    LoadRefuser r;
    for (int round = 0; round < 2; ++round) {
      CHECK(r.Next(3u, 2u, false) == Act::kNone);
      CHECK(r.Next(3u, 2u, false) == Act::kNone);
      CHECK(r.Next(3u, 2u, false) == Act::kRefuse);
      CHECK(r.Next(3u, 2u, true) == Act::kRefuse);
      CHECK(r.Next(3u, 2u, true) == Act::kNone);
    }
  }
  {  // A real refusal's retry is no new rollback, and is not refused by the switch.
    LoadRefuser r;
    CHECK(r.Next(2u, 1u, false) == Act::kNone);
    CHECK(r.Next(2u, 1u, true) == Act::kNone);
    CHECK(r.Next(2u, 1u, false) == Act::kRefuse);
  }
  {  // Refusals left from a rollback that was given up do not reach the next one.
    LoadRefuser r;
    CHECK(r.Next(2u, 9u, false) == Act::kNone);
    CHECK(r.Next(2u, 9u, false) == Act::kRefuse);
    CHECK(r.Next(2u, 9u, false) == Act::kNone);
    CHECK(r.Next(2u, 9u, true) == Act::kNone);
  }
  {  // tries 0: the cut is lost instead, once.
    LoadRefuser r;
    CHECK(r.Next(2u, 0u, false) == Act::kNone);
    CHECK(r.Next(2u, 0u, false) == Act::kLoseCut);
    CHECK(r.Next(2u, 0u, true) == Act::kNone);
  }
}

void TestZeroDelayRollbackAndPacing() {
  RollbackEngine eng;
  const uint64_t xuids[4] = {0x1001, 0x2002, 0, 0};
  eng.SyncMatch(0xEE01, 3, 2, xuids, 0, 0, 7);
  CHECK(eng.Active());
  CHECK(eng.Delay() == 0u);
  CHECK(eng.ConfirmedTick() == 0u);

  const InputBytes p0_a = MakeInput(0x00001000, 1);
  const InputBytes p1_a = MakeInput(0x00002000, 2);
  const InputBytes p1_b = MakeInput(0x00004000, 3);

  // Tick 1: local recorded for same tick (send_tick = next_tick + 0 = 1), remote arrives -> kAdvanceReal.
  eng.RecordLocalInput(1u, p0_a);
  eng.OnRemoteInput(0xEE01, 0x2002, 1u, p1_a);
  std::array<InputBytes, kMaxParticipants> out{};
  bool pred = false;
  CHECK(eng.PrepareTickInputs(1u, true, out, &pred) == StepDecision::kAdvanceReal);
  CHECK(!pred);
  CHECK(out[0] == p0_a);
  CHECK(out[1] == p1_a);
  CHECK(eng.ConfirmedTick() == 1u);

  // Tick 2: local input recorded immediately for tick 2; remote still in flight -> predicted p1_a, local is real p0_a.
  eng.RecordLocalInput(2u, p0_a);
  CHECK(eng.PrepareTickInputs(2u, true, out, &pred) == StepDecision::kAdvancePredicted);
  CHECK(pred);
  CHECK(out[0] == p0_a);
  CHECK(out[1] == p1_a);

  // Remote tick 2 arrives with p1_b != p1_a -> 1-frame rollback cleanly planned.
  eng.OnRemoteInput(0xEE01, 0x2002, 2u, p1_b);
  const auto plan = eng.CheckRollback(2u);
  CHECK(plan.has_value());
  if (plan) {
    CHECK(plan->load_cut_tick == 1u);
    CHECK(plan->first_resim_tick == 2u);
    CHECK(plan->depth == 1u);
  }

  // Time-sync pacer at delay == 0: remote sends tick+1, so at local_tick=100, RTT=20 ms (~0.60f one-way),
  // synced remote max frame is ~100 -> raw_ahead = 100 - (100 - 0) - 0.6 = -0.6 (inside deadband -> 16667 us).
  float ema = 0.0f;
  CHECK(ComputeFramePaceUs(100u, 100u, 0u, 20u, &ema) == 16667);
}

void TestLocalSendSpan() {
  // lead == delay: exactly the one tick every build sent, and nothing when it went out before a rollback
  SendSpan s = LocalSendSpan(/*next_tick=*/50, /*match_delay=*/1, /*lead=*/1, /*sent_max=*/50);
  CHECK(!s.Empty() && s.first == 51 && s.last == 51);
  CHECK(LocalSendSpan(50, 1, 1, 51).Empty());
  CHECK(LocalSendSpan(50, 1, 1, 53).Empty());
  // the first step of a match: ticks before next_tick + delay are not this step's
  s = LocalSendSpan(1, 2, 2, 0);
  CHECK(!s.Empty() && s.first == 3 && s.last == 3);
  // the lead goes up: every tick in between, without a hole
  s = LocalSendSpan(50, 1, 3, 50);
  CHECK(!s.Empty() && s.first == 51 && s.last == 53);
  // it stays up: one tick a step
  s = LocalSendSpan(51, 1, 3, 53);
  CHECK(!s.Empty() && s.first == 54 && s.last == 54);
  // it goes down: nothing until the ticks sent ahead are used up, then the next one follows on
  CHECK(LocalSendSpan(52, 1, 1, 54).Empty());
  CHECK(LocalSendSpan(53, 1, 1, 54).Empty());
  s = LocalSendSpan(54, 1, 1, 54);
  CHECK(!s.Empty() && s.first == 55 && s.last == 55);
  // a lead below the delay is not a thing: the delay counts
  s = LocalSendSpan(50, 3, 1, 52);
  CHECK(!s.Empty() && s.first == 53 && s.last == 53);
}

void TestSentInputsAreKept() {
  SentInputs sent;
  const InputBytes a = MakeInput(0x1000, 1), b = MakeInput(0x2000, 2);
  CHECK(sent.Keep(0xAB, 7, b) == b);  // nothing sent yet
  sent.Note(0xAB, 7, a);
  CHECK(sent.Keep(0xAB, 7, b) == a);   // on its way already: it stays
  CHECK(sent.Keep(0xAB, 8, b) == b);   // another tick
  CHECK(sent.Keep(0xAB, 39, b) == b);  // the same slot, 32 ticks on
  CHECK(sent.Keep(0xCD, 7, b) == b);   // another match
  sent.Note(0xAB, 39, b);
  CHECK(sent.Keep(0xAB, 39, a) == b);
  CHECK(sent.Keep(0xAB, 7, b) == b);  // its slot is tick 39's now
  CHECK(sent.MaxTick() == 39);
  sent.Note(0xCD, 8, a);  // a new match forgets the old one's ticks
  CHECK(sent.MaxTick() == 8);
  CHECK(sent.Keep(0xAB, 39, a) == a);
  CHECK(sent.Keep(0xCD, 39, a) == a);
  CHECK(sent.Keep(0xCD, 8, b) == a);
}

void TestSentInputsAnswerAfterTheEnd() {
  SentInputs sent;
  for (uint32_t t = 60; t <= 105; ++t) sent.Note(0xAB, t, MakeInput(t, 1));
  const auto is = [&sent](uint32_t t, uint32_t end) {
    const InputBytes* b = sent.AnswerAfterEnd(0xAB, t, end);
    return b && *b == MakeInput(t, 1);
  };
  CHECK(is(100, 100));  // the last tick played
  CHECK(is(90, 100));   // as far behind as the largest lead allows
  CHECK(is(74, 100));   // the oldest of the 32
  CHECK(sent.AnswerAfterEnd(0xAB, 73, 100) == nullptr);   // not kept any more
  CHECK(sent.AnswerAfterEnd(0xAB, 101, 100) == nullptr);  // sent, but beyond the end: the game says where it ended
  CHECK(sent.AnswerAfterEnd(0xCD, 100, 100) == nullptr);  // another match
}

void TestSentInputsReachAResetEngine() {
  const uint64_t xuids[4] = {0x1001, 0x2002, 0, 0};
  SentInputs sent;
  RollbackEngine eng;
  eng.SyncMatch(0xAB, 3, 2, xuids, 0, 1, 8);
  for (uint32_t t = 1; t <= 55; ++t) {
    eng.RecordLocalInput(t, MakeInput(t, 1));
    sent.Note(0xAB, t, MakeInput(t, 1));
  }
  const auto left = [&](uint32_t t) {
    InputBytes b{};
    return eng.GetLocalInput(t, &b) && b == MakeInput(t, 1);
  };
  eng.RecordLocalInput(56, MakeInput(56, 2));  // an engine that knows more keeps what it has
  sent.GiveTo(eng, 0xAB, 51);
  CHECK(eng.LocalSentMaxTick() == 56);
  eng.Reset();
  eng.SyncMatch(0xAB, 3, 2, xuids, 0, 1, 8);
  CHECK(eng.LocalSentMaxTick() < 51);
  sent.GiveTo(eng, 0xCD, 51);  // another match's
  CHECK(eng.LocalSentMaxTick() < 51);
  sent.GiveTo(eng, 0xAB, 51);
  CHECK(eng.LocalSentMaxTick() == 55);
  CHECK(left(51) && left(55) && !left(50));
  // A tick that is not in the record (the game's own first send) stays unknown: it is not made up.
  SentInputs gap;
  gap.Note(0xAB, 51, MakeInput(51, 1));
  gap.Note(0xAB, 53, MakeInput(53, 1));
  eng.Reset();
  eng.SyncMatch(0xAB, 3, 2, xuids, 0, 1, 8);
  gap.GiveTo(eng, 0xAB, 51);
  InputBytes none{};
  CHECK(left(51) && left(53) && !eng.GetLocalInput(52, &none));
  const SendSpan next = LocalSendSpan(51, 1, 7, eng.LocalSentMaxTick());
  CHECK(next.first == 54 && next.last == 58);
}

// Two copies of one match, each with its own lead: intro, a fight, the break, a fight, the winner scene and the game's own
// end. Copy 0 (the lead) stops at kEnd and tells copy 1, which plays up to kEnd with end_armed set: it stores the pad for
// tick + delay but no longer sends. A time unit is a quarter of a frame, a step's own work two of them. Every pad sample is unique, so any tick the
// copies play with different bytes shows.
struct LeadModel {
  static constexpr uint32_t kEnd = 440;
  static bool Fight(uint32_t tick) { return (tick >= 60 && tick < 200) || (tick >= 260 && tick < 400); }

  struct Packet {
    int at;
    uint32_t tick;
    InputBytes bytes;
    bool request = false;  // asks for the tick instead
  };
  struct Copy {
    RollbackEngine eng;
    SentInputs sent;
    std::vector<Packet> in;
    std::array<InputBytes, 32> ring{};  // this copy's own row of the guest's 32 slots
    std::array<std::array<InputBytes, 2>, kEnd + 1> used{};
    uint32_t tick = 0;
    int next_time = 0;
    int called = -1;  // when the step now waiting was first tried
    int asked = 0;    // when it last asked for a tick
    int intro_end = 0;
    uint32_t most_ahead = 0;
  };

  Copy c[2];
  uint64_t rng;
  uint32_t samples = 0;
  int end_at = INT_MAX;  // when copy 1 hears of the end
  uint32_t armed_steps = 0;
  uint64_t ended_rollbacks = 0;  // copy 0's, whose engine has let go of the match
  uint32_t loss = 0;             // lost packets, in 100
  bool answer_after_end = true;  // false: only the game's own handler answers once copy 0 has ended (the control)
  uint32_t answered = 0;         // requests that only AnswerAfterEnd could serve
  explicit LeadModel(uint64_t seed) : rng(seed * 2654435761u + 1) {}
  uint32_t Rand(uint32_t n) {
    rng = rng * 6364136223846793005ull + 1442695040888963407ull;
    return uint32_t(rng >> 33) % n;
  }

  void Send(Copy& to, int at, uint32_t tick, const InputBytes& bytes, bool request = false) {
    if (loss != 0 && Rand(100) < loss) return;
    to.in.push_back({at, tick, bytes, request});
  }

  // Copy i is asked for a tick: from the engine while it runs, after the end as OnType9Receive and the game's handler do
  // (sub_8242FA90 state 2: from 2 * delay ticks before the end).
  void Answer(uint32_t i, uint32_t tick, uint32_t delay, int at) {
    InputBytes b{};
    if (c[i].eng.Active()) {
      if (c[i].eng.GetLocalInput(tick, &b)) Send(c[i ^ 1], at, tick, b);
    } else if (tick <= kEnd && tick + 2 * delay >= kEnd && tick + 1 <= kEnd + delay) {
      Send(c[i ^ 1], at, tick, c[i].ring[tick & 31u]);
    } else if (const InputBytes* sent = answer_after_end ? c[i].sent.AnswerAfterEnd(kMatch, tick, kEnd) : nullptr) {
      ++answered;
      Send(c[i ^ 1], at, tick, *sent);
    }
  }

  // A step that waits asks for the first missing tick, at most every 5 frames.
  void Ask(uint32_t i, uint32_t next, int now, int one_way) {
    if (now - c[i].asked < 20) return;
    c[i].asked = now;
    InputBytes b{};
    for (uint32_t t = next > 16 ? next - 16 : 1; t <= next; ++t) {
      if (c[i].eng.GetRealInput(i ^ 1, t, &b)) continue;
      Send(c[i ^ 1], now + one_way, t, {}, /*request=*/true);
      return;
    }
  }

  static constexpr uint64_t kMatch = 0xF00D;

  // `lead_of(copy, tick)` is the lead outside the fight; `keep` false leaves the sent bytes unprotected (the control).
  template <typename LeadOf>
  bool Run(uint32_t delay, int one_way, int jitter, int late, bool keep, LeadOf lead_of) {
    const uint64_t xuids[4] = {0x1001, 0x2002, 0, 0};
    for (uint32_t i = 0; i < 2; ++i) c[i].eng.SyncMatch(kMatch, 3, 2, xuids, i, delay, 8);
    c[1].next_time = int(Rand(uint32_t(late) + 1));  // it starts later too
    for (uint32_t i = 0; delay > 0 && i < 2; ++i) {  // the game's own first send, frame 0 + delay
      const InputBytes b = MakeInput(++samples, uint8_t(i));
      c[i].eng.RecordLocalInput(delay, b);
      c[i].ring[delay & 31u] = b;
      Send(c[i ^ 1], c[i].next_time + one_way, delay, b);
    }
    for (int now = 0; now < 40000 && (c[0].tick < kEnd || c[1].tick < kEnd); ++now) {
      for (uint32_t i = 0; i < 2; ++i) {
        Copy& me = c[i];
        Copy& peer = c[i ^ 1];
        for (size_t p = 0; p < me.in.size();) {
          if (me.in[p].at > now) {
            ++p;
            continue;
          }
          const Packet got = me.in[p];
          me.in.erase(me.in.begin() + long(p));
          if (got.request) {
            Answer(i, got.tick, delay, now + one_way);
          } else {
            me.eng.OnRemoteInput(kMatch, xuids[i ^ 1], got.tick, got.bytes);
          }
        }
        if (now < me.next_time || me.tick >= kEnd) continue;
        if (me.called < 0) me.called = now;
        std::array<InputBytes, kMaxParticipants> inputs{};
        bool pred = false;
        if (const auto plan = me.eng.CheckRollback(me.tick)) {
          me.eng.BeginResim(*plan);
          while (me.eng.ResimActive()) {
            const uint32_t r = me.eng.ResimNextTick();
            (void)me.eng.PrepareTickInputs(r, true, inputs, &pred);
            me.used[r] = {inputs[0], inputs[1]};
            me.eng.CompleteResimTick();
          }
        }
        const uint32_t next = me.tick + 1;
        const bool fight = Fight(me.tick);
        if (i == 1 && now >= end_at) {
          if (!me.eng.HasAllRemoteReal(next)) {
            Ask(i, next, now, one_way);
            continue;
          }
          ++armed_steps;
          for (uint32_t t = next; t <= std::max(next, me.eng.LocalSentMaxTick()); ++t) {
            InputBytes b{};
            if (me.eng.GetLocalInput(t, &b)) me.ring[t & 31u] = b;
          }
          InputBytes stored = MakeInput(++samples, uint8_t(i));
          if (keep) stored = me.sent.Keep(kMatch, next + delay, stored);
          me.ring[(next + delay) & 31u] = stored;
          me.eng.RecordLocalInput(next + delay, stored);
          InputBytes other{};
          CHECK(me.eng.GetRealInput(i ^ 1, next, &other));
          me.used[next][i] = me.ring[next & 31u];
          me.used[next][i ^ 1] = other;
        } else {
          const bool low = fight || me.eng.HasUnconfirmed(me.tick);
          const uint32_t lead = low ? delay : std::max(delay, lead_of(i, me.tick));
          const SendSpan span = LocalSendSpan(next, delay, lead, me.eng.LocalSentMaxTick());
          for (uint32_t t = span.first; !span.Empty() && t <= span.last; ++t) {
            const InputBytes b = MakeInput(++samples, uint8_t(i));
            me.eng.RecordLocalInput(t, b);
            me.sent.Note(kMatch, t, b);
            me.ring[t & 31u] = b;
            Send(peer, now + one_way + int(Rand(uint32_t(jitter) + 1)), t, b);
            me.most_ahead = std::max(me.most_ahead, t - next);
          }
          const StepDecision d = me.eng.PrepareTickInputs(next, fight && me.tick >= 10, inputs, &pred);
          if (d != StepDecision::kAdvanceReal && d != StepDecision::kAdvancePredicted) {
            Ask(i, next, now, one_way);
            continue;
          }
          me.used[next] = {inputs[0], inputs[1]};
        }
        me.tick = next;
        me.eng.NoteTickAdvanced(next);
        me.next_time = std::max(me.called + 4, now + 2);
        me.called = -1;
        if (i == 1 && next == kEnd - 8) me.next_time += late;  // it hitches and falls behind copy 0
        if (next == 60) me.intro_end = now;
        if (i == 0 && next == kEnd) {
          end_at = now + one_way;
          if (const auto done = me.eng.SyncMatch(kMatch, 2, 2, xuids, i, delay, 8)) {  // state 2: the engine lets go of it
            ended_rollbacks = done->rollbacks;
          }
        }
      }
    }
    if (c[0].tick != kEnd || c[1].tick != kEnd) {
      if (!answer_after_end) return false;
      std::fprintf(stderr, "model stopped at ticks %u and %u, delay %u, one way %d\n", c[0].tick, c[1].tick, delay, one_way);
      return false;
    }
    return true;
  }
  uint32_t Different() const {
    uint32_t n = 0;
    for (uint32_t t = 1; t <= kEnd; ++t) n += c[0].used[t] != c[1].used[t];
    return n;
  }
};

void TestLeadModelPlaysTheSameInputs() {
  uint32_t unprotected_differ = 0, armed = 0;
  for (uint64_t seed = 1; seed <= 200; ++seed) {
    const uint32_t delay = uint32_t(seed % 4);
    const int one_way = 1 + int(seed % 9), jitter = int(seed % 5);
    // the wildest use: each copy's lead jumps at random, step by step
    LeadModel m(seed);
    CHECK(m.Run(delay, one_way, jitter, 40, true, [&m](uint32_t, uint32_t) { return m.Rand(11); }));
    armed += m.armed_steps > 0;
    CHECK(m.Different() == 0);
    CHECK(m.c[0].most_ahead == 10 && m.c[1].most_ahead == 10);
    CHECK(m.ended_rollbacks + m.c[1].eng.Summary().rollbacks > 0 || int(delay) * 4 >= one_way + jitter);
    // the control: without keeping what was sent, the game's own store at the end changes a tick on one side only
    LeadModel u(seed);
    CHECK(u.Run(delay, one_way, jitter, 40, false, [&u](uint32_t, uint32_t) { return u.Rand(11); }));
    unprotected_differ += u.Different() != 0;
  }
  g_armed = armed;
  g_unprotected = unprotected_differ;
  // The same with lost packets. The control answers requests after the end as the game does: copy 1 then waits for good in
  // some matches (the review of 2026-12-24).
  uint32_t hangs = 0, answered = 0;
  for (uint64_t seed = 1; seed <= 200; ++seed) {
    LeadModel m(seed), u(seed);
    m.loss = u.loss = 30;
    u.answer_after_end = false;
    const uint32_t delay = m.Rand(3);
    const int one_way = 2 + int(m.Rand(18));
    (void)u.Rand(3), (void)u.Rand(18);
    CHECK(m.Run(delay, one_way, 4, 40, true, [&m](uint32_t, uint32_t) { return m.Rand(11); }));
    CHECK(m.Different() == 0);
    answered += m.answered != 0;
    hangs += !u.Run(delay, one_way, 4, 40, true, [&u](uint32_t, uint32_t) { return u.Rand(11); });
  }
  g_hangs = hangs;
  g_answered = answered;
  CHECK(answered >= 20);
  CHECK(hangs >= 20);
  CHECK(armed >= 150);
  CHECK(unprotected_differ >= 120);
}

void TestLeadModelSpeed() {
  // 1 frame for the fight at 1.5 frames one way: the intro waits on every step. With a lead of 2 it does not.
  LeadModel slow(1), fast(1), one_sided(1);
  CHECK(slow.Run(1, 9, 0, 0, true, [](uint32_t, uint32_t) { return 1u; }));
  CHECK(fast.Run(1, 9, 0, 0, true, [](uint32_t, uint32_t) { return 2u; }));
  CHECK(one_sided.Run(1, 9, 0, 0, true, [](uint32_t i, uint32_t) { return i == 0 ? 2u : 1u; }));
  CHECK(slow.c[0].intro_end >= 60 * 4 + 20);
  CHECK(fast.c[0].intro_end <= 60 * 4 + 12 && fast.c[1].intro_end <= 60 * 4 + 12);
  CHECK(slow.Different() == 0 && fast.Different() == 0 && one_sided.Different() == 0);
  // the fight itself runs on the match's delay again: as many ticks to roll back as before
  CHECK(fast.c[0].eng.Summary().max_depth == slow.c[0].eng.Summary().max_depth);
}

}  // namespace

int main() {
  TestSyncMatchAndCutKeys();
  TestPredictionHitAndMispredictionRollback();
  TestLateInputKeepsNewerSlot();
  TestWindowCapAndResendHistory128();
  TestFourPlayerTagConfirmedTick();
  TestFramePaceAndRbCapWire();
  TestPhaseLockedPaceDeadline();
  TestProactiveResendGapVsStallAndCooldown();
  TestHasAllRemoteReal();
  TestDelay1InitialTickConfirmed();
  TestGetRealInputPreservedAfterRollback();
  TestResimConfirmedCutPruning();
  TestProactiveResendRequestAndCooldown();
  TestOutOfOrderPacketEnforcesWindowCap();
  TestAnalogFloatJitterDoesNotMispredict();
  TestLiveSfxTickRollbackDedup();
  TestPrepareTickInputsStallsWhenMispredictionPending();
  TestLoadRefusedClearsStalePredictionsAcrossRoundBoundary();
  TestUndoneKnockoutKeepsPredictedMarkers();
  TestUndoneKnockoutKeepsPendingMisprediction();
  TestRefusedLoadHoldsTheTickUntilItLoads();
  TestRefusedLoadGivesUpAtTheLimit();
  TestRefusedLoadLimitIsNotExtended();
  TestLostCutGivesUpAtOnce();
  TestRefusedLoadHoldEndsWithTheMatch();
  TestLoadRefuserPicksAttempts();
  TestZeroDelayRollbackAndPacing();
  TestLocalSendSpan();
  TestSentInputsAreKept();
  TestSentInputsAnswerAfterTheEnd();
  TestSentInputsReachAResetEngine();
  TestLeadModelPlaysTheSameInputs();
  TestLeadModelSpeed();
  std::printf("lead model: %u of 200 matches ended armed, %u of 200 differ when sent inputs are not kept\n", g_armed,
              g_unprotected);
  std::printf("lead model, 30%% loss: %u of 200 needed an answer after the end, %u of 200 hang without it\n", g_answered,
              g_hangs);
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
