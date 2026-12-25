// Host test for DOA ONLINE Max Ping policy, record codec & pre-join probe planner (src/retail/rpo_max_ping.{h,cpp}).
#include "../../src/retail/rpo_max_ping.h"
#include <algorithm>

#include <cstdint>
#include <cstdio>
#include <iostream>
#include <limits>
#include <optional>
#include <string>

namespace {

int g_checks = 0;
int g_failures = 0;

void Check(bool ok, const char* expr, int line) {
  ++g_checks;
  if (!ok) {
    ++g_failures;
    std::cerr << "FAIL line " << line << ": " << expr << "\n";
  }
}

#define CHECK(expr) Check(static_cast<bool>(expr), #expr, __LINE__)

using doa4::rp::meet::Record;
using doa4::rpo::CreateLobbyMaxPingMenuState;
using doa4::rpo::CreateLobbyMaxPingStepResult;
using doa4::rpo::EncodeUtf16BeNullTerminated;
using doa4::rpo::FormatAlpha152Label;
using doa4::rpo::FormatMaxPingLabel;
using doa4::rpo::FormatJoinRefusalUtf16Be;
using doa4::rpo::FormatPingRefusalMessage;
using doa4::rpo::FormatPingRefusalUtf16Be;
using doa4::rpo::IsAllowedMaxPing;
using doa4::rpo::kAllowedMaxPings;
using doa4::rpo::kCreateAlpha152FirstTimeNotice;
using doa4::rpo::kCreateAlpha152HelpText;
using doa4::rpo::kCreateAlpha152Label;
using doa4::rpo::kCreateAlpha152RowIndex;
using doa4::rpo::kCreateFocusMoveSfxId;
using doa4::rpo::kCreateLobbyPageAddr;
using doa4::rpo::kCreateMaxPingHelpText;
using doa4::rpo::kCreateMaxPingLabel;
using doa4::rpo::kCreateMaxPingRowIndex;
using doa4::rpo::kCreateMaxPingSfxId;
using doa4::rpo::kJoinNoticePageAddr;
using doa4::rpo::kJoinSearchLostNoticePageAddr;
using doa4::rpo::kLrApplyMessageToWidgets;
using doa4::rpo::kRecordKeyAlpha152;
using doa4::rpo::kRecordKeyMaxPing;
using doa4::rpo::PreJoinProbePlanner;
using doa4::rpo::PreJoinProbeResult;
using doa4::rpo::ReadRecordAlpha152;
using doa4::rpo::ReadRecordMaxPing;
using doa4::rpo::SanitizeMaxPing;
using doa4::rpo::ShouldSwapJoinRefusalDialog;
using doa4::rpo::StepMaxPing;
using doa4::rpo::WriteRecordAlpha152;
using doa4::rpo::WriteRecordMaxPing;

void TestAllowedAndSanitize() {
  CHECK(kAllowedMaxPings.size() == 5);
  CHECK(kAllowedMaxPings[0] == 0);
  CHECK(kAllowedMaxPings[1] == 50);
  CHECK(kAllowedMaxPings[2] == 100);
  CHECK(kAllowedMaxPings[3] == 150);
  CHECK(kAllowedMaxPings[4] == 200);
  CHECK(std::string(kRecordKeyMaxPing) == "rpo_max_ping");

  for (uint16_t v : {uint16_t{0}, uint16_t{50}, uint16_t{100}, uint16_t{150}, uint16_t{200}}) {
    CHECK(IsAllowedMaxPing(v));
    CHECK(SanitizeMaxPing(v) == v);
  }

  for (uint16_t v : {uint16_t{1}, uint16_t{25}, uint16_t{49}, uint16_t{51}, uint16_t{75},
                     uint16_t{199}, uint16_t{201}, uint16_t{250}, uint16_t{300}, uint16_t{65535}}) {
    CHECK(!IsAllowedMaxPing(v));
    CHECK(SanitizeMaxPing(v) == 0);
  }

  CHECK(SanitizeMaxPing(-1) == 0);
  CHECK(SanitizeMaxPing(-50) == 0);
  CHECK(SanitizeMaxPing(70000) == 0);
  CHECK(SanitizeMaxPing(std::numeric_limits<int32_t>::min()) == 0);
  CHECK(SanitizeMaxPing(std::numeric_limits<int32_t>::max()) == 0);
}

void TestStepMaxPing() {
  CHECK(StepMaxPing(0, 1) == 50);
  CHECK(StepMaxPing(50, 1) == 100);
  CHECK(StepMaxPing(100, 1) == 150);
  CHECK(StepMaxPing(150, 1) == 200);
  CHECK(StepMaxPing(200, 1) == 0);

  CHECK(StepMaxPing(0, -1) == 200);
  CHECK(StepMaxPing(200, -1) == 150);
  CHECK(StepMaxPing(150, -1) == 100);
  CHECK(StepMaxPing(100, -1) == 50);
  CHECK(StepMaxPing(50, -1) == 0);

  CHECK(StepMaxPing(0, 2) == 100);
  CHECK(StepMaxPing(0, 5) == 0);
  CHECK(StepMaxPing(50, -2) == 200);
  CHECK(StepMaxPing(50, -7) == 200);
  CHECK(StepMaxPing(50, -8) == 150);
  CHECK(StepMaxPing(100, 0) == 100);

  // Invalid current value resets to index 0 (0 ms) before stepping.
  CHECK(StepMaxPing(75, 0) == 0);
  CHECK(StepMaxPing(75, 1) == 50);
  CHECK(StepMaxPing(75, -1) == 200);
}

void TestFormatMaxPingLabel() {
  CHECK(FormatMaxPingLabel(0) == "Off");
  CHECK(FormatMaxPingLabel(50) == "50 ms");
  CHECK(FormatMaxPingLabel(100) == "100 ms");
  CHECK(FormatMaxPingLabel(150) == "150 ms");
  CHECK(FormatMaxPingLabel(200) == "200 ms");
  CHECK(FormatMaxPingLabel(75) == "Off");
  CHECK(FormatMaxPingLabel(250) == "Off");
}

void TestRecordCodec() {
  Record rec;
  CHECK(ReadRecordMaxPing(rec) == 0);

  rec["name"] = "Lobby";
  WriteRecordMaxPing(&rec, 0);
  CHECK(rec.find(kRecordKeyMaxPing) == rec.end());
  CHECK(rec["name"] == "Lobby");
  CHECK(ReadRecordMaxPing(rec) == 0);

  for (uint16_t v : {uint16_t{50}, uint16_t{100}, uint16_t{150}, uint16_t{200}}) {
    WriteRecordMaxPing(&rec, v);
    CHECK(rec.count(kRecordKeyMaxPing) == 1);
    CHECK(rec[kRecordKeyMaxPing] == std::to_string(v));
    CHECK(ReadRecordMaxPing(rec) == v);
  }

  // Writing 0 or invalid value erases the key.
  WriteRecordMaxPing(&rec, 0);
  CHECK(rec.find(kRecordKeyMaxPing) == rec.end());
  CHECK(ReadRecordMaxPing(rec) == 0);

  WriteRecordMaxPing(&rec, 150);
  CHECK(ReadRecordMaxPing(rec) == 150);
  WriteRecordMaxPing(&rec, 250);
  CHECK(rec.find(kRecordKeyMaxPing) == rec.end());
  CHECK(ReadRecordMaxPing(rec) == 0);

  // Corrupt values read safely as 0.
  for (const char* bad : {"", "0", "25", "75", "250", "300", "abc", "-50", "+50", "050", "50 ", " 50", "50ms",
                          "9999999999"}) {
    rec[kRecordKeyMaxPing] = bad;
    CHECK(ReadRecordMaxPing(rec) == 0);
  }

  // Null pointer safety.
  WriteRecordMaxPing(nullptr, 100);

  // Alpha-152 record codec & formatting.
  CHECK(std::string(kRecordKeyAlpha152) == "rpo_alpha152");
  CHECK(FormatAlpha152Label(false) == "No");
  CHECK(FormatAlpha152Label(true) == "Yes");
  Record arec;
  CHECK(!ReadRecordAlpha152(arec));
  WriteRecordAlpha152(&arec, true);
  CHECK(arec.count(kRecordKeyAlpha152) == 1);
  CHECK(arec[kRecordKeyAlpha152] == "1");
  CHECK(ReadRecordAlpha152(arec));
  WriteRecordAlpha152(&arec, false);
  CHECK(arec.find(kRecordKeyAlpha152) == arec.end());
  CHECK(!ReadRecordAlpha152(arec));
  for (const char* bad : {"", "0", "2", "true", "yes", "01", "1 ", " 1"}) {
    arec[kRecordKeyAlpha152] = bad;
    CHECK(!ReadRecordAlpha152(arec));
  }
  WriteRecordAlpha152(nullptr, true);
}

void TestPreJoinProbeScheduleAndEarlyDirect() {
  PreJoinProbePlanner planner;
  CHECK(!planner.active());
  CHECK(!planner.result().done);
  CHECK(!planner.TakeDueProbe(0).has_value());
  CHECK(planner.Tick(1000) == (PreJoinProbeResult{false, 0xFFFF, 0}));

  planner.Start(1000);
  CHECK(planner.active());
  CHECK(planner.sent_count() == 0);

  CHECK(planner.TakeDueProbe(1000) == std::optional<uint32_t>{0});
  CHECK(!planner.TakeDueProbe(1000).has_value());
  CHECK(!planner.TakeDueProbe(1119).has_value());
  CHECK(planner.TakeDueProbe(1120) == std::optional<uint32_t>{1});
  CHECK(!planner.TakeDueProbe(1239).has_value());
  CHECK(planner.TakeDueProbe(1240) == std::optional<uint32_t>{2});
  CHECK(planner.TakeDueProbe(1360) == std::optional<uint32_t>{3});
  CHECK(planner.TakeDueProbe(1480) == std::optional<uint32_t>{4});
  CHECK(!planner.TakeDueProbe(1600).has_value());
  CHECK(planner.sent_count() == 5);

  // Unsolicited / invalid probe ids are ignored.
  CHECK(!planner.OnDirectReply(5, 1500).done);
  CHECK(!planner.OnRelayReply(99, 1500).done);

  // Restart: 3 direct replies finish immediately (~265 ms) with path=2 and direct median even with 0 relay replies.
  planner.Start(0);
  CHECK(planner.TakeDueProbe(0) == std::optional<uint32_t>{0});
  PreJoinProbeResult r = planner.OnDirectReply(0, 30);
  CHECK(!r.done);

  // Duplicate direct reply for probe 0 (e.g. 2nd hole-punch PrePong) must not count twice.
  r = planner.OnDirectReply(0, 32);
  CHECK(!r.done);
  CHECK(planner.direct_count() == 1);

  CHECK(planner.TakeDueProbe(120) == std::optional<uint32_t>{1});
  r = planner.OnDirectReply(1, 160);  // rtt = 40
  CHECK(!r.done);
  CHECK(planner.direct_count() == 2);

  CHECK(planner.TakeDueProbe(240) == std::optional<uint32_t>{2});
  r = planner.OnDirectReply(2, 265);  // rtt = 25; sorted = {25, 30, 40}, median = 30
  CHECK(r.done);
  CHECK(r.path == 2);
  CHECK(r.rtt_ms == 30);
  CHECK(planner.relay_count() == 0);
  CHECK(!planner.TakeDueProbe(360).has_value());
}

void TestPreJoinProbeRelayWaitsUntil360() {
  PreJoinProbePlanner planner;
  planner.Start(0);

  CHECK(planner.TakeDueProbe(0) == std::optional<uint32_t>{0});
  CHECK(!planner.OnRelayReply(0, 45).done);   // rtt = 45

  CHECK(planner.TakeDueProbe(120) == std::optional<uint32_t>{1});
  CHECK(!planner.OnRelayReply(1, 180).done);  // rtt = 60

  CHECK(planner.TakeDueProbe(240) == std::optional<uint32_t>{2});
  PreJoinProbeResult r = planner.OnRelayReply(2, 290);  // rtt = 50; 3 relay replies, but elapsed=290 < 360
  CHECK(!r.done);
  CHECK(planner.relay_count() == 3);

  CHECK(!planner.Tick(359).done);
  r = planner.Tick(360);
  CHECK(r.done);
  CHECK(r.path == 1);
  CHECK(r.rtt_ms == 50);
}

void TestPreJoinProbeDirectWinsOverRelay() {
  PreJoinProbePlanner planner;
  planner.Start(0);

  CHECK(planner.TakeDueProbe(0) == std::optional<uint32_t>{0});
  CHECK(!planner.OnRelayReply(0, 70).done);  // relay rtt = 70

  CHECK(planner.TakeDueProbe(120) == std::optional<uint32_t>{1});
  CHECK(!planner.OnDirectReply(1, 155).done);  // direct rtt = 35
  CHECK(!planner.OnRelayReply(1, 200).done);   // relay rtt = 80

  CHECK(planner.TakeDueProbe(240) == std::optional<uint32_t>{2});
  CHECK(!planner.OnDirectReply(2, 285).done);  // direct rtt = 45 (2 direct replies)
  CHECK(!planner.OnRelayReply(2, 330).done);   // relay rtt = 90 (3 relay replies, elapsed 330 < 360)

  // At 360 ms, relay >= 3 & elapsed >= 360 finishes, and 2 direct replies beat 3 relay replies.
  const PreJoinProbeResult r = planner.Tick(360);
  CHECK(r.done);
  CHECK(r.path == 2);
  CHECK(r.rtt_ms == 35);  // lower middle of {35, 45}
}

// One direct answer beside three over the server at 360 ms (the host's router ate a direct probe, another was lost): the
// direct path works, so it waits for the second answer instead of judging the slower way over the server.
void TestPreJoinProbeLoneDirectAnswerWaits() {
  for (const bool second_comes : {true, false}) {
    PreJoinProbePlanner planner;
    planner.Start(0);
    CHECK(planner.TakeDueProbe(0) == std::optional<uint32_t>{0});
    CHECK(planner.TakeDueProbe(120) == std::optional<uint32_t>{1});
    CHECK(!planner.OnRelayReply(0, 140).done);
    CHECK(!planner.OnDirectReply(1, 180).done);  // rtt = 60
    CHECK(planner.TakeDueProbe(240) == std::optional<uint32_t>{2});
    CHECK(!planner.OnRelayReply(1, 260).done);
    CHECK(planner.TakeDueProbe(360) == std::optional<uint32_t>{3});
    CHECK(!planner.OnRelayReply(2, 380).done);  // the third over the server, past 360 ms
    CHECK(!planner.Tick(410).done);
    PreJoinProbeResult r;
    if (second_comes) {
      r = planner.OnDirectReply(3, 422);  // rtt = 62
      CHECK(r.done && r.path == 2 && r.rtt_ms == 60);
    } else {
      CHECK(planner.TakeDueProbe(480) == std::optional<uint32_t>{4});
      CHECK(!planner.Tick(999).done);
      r = planner.Tick(1000);
      CHECK(r.done && r.path == 1 && r.rtt_ms == 140);
    }
  }
}

void TestPreJoinProbeTimeoutAndWrap() {
  PreJoinProbePlanner planner;

  // 0 replies -> timeout at 1000 ms.
  planner.Start(500);
  CHECK(planner.TakeDueProbe(500) == std::optional<uint32_t>{0});
  CHECK(!planner.Tick(1499).done);
  PreJoinProbeResult r = planner.Tick(1500);
  CHECK(r.done);
  CHECK(r.path == 0);
  CHECK(r.rtt_ms == 0xFFFF);

  // 1 direct + 1 relay reply (< 2 each) -> timeout at 1000 ms with {true, 0xFFFF, 0}.
  planner.Start(0);
  CHECK(planner.TakeDueProbe(0) == std::optional<uint32_t>{0});
  CHECK(!planner.OnDirectReply(0, 20).done);
  CHECK(!planner.OnRelayReply(0, 40).done);
  CHECK(!planner.Tick(999).done);
  // Reply arriving at or after timeout (1000 ms) is ignored.
  CHECK(planner.TakeDueProbe(120) == std::optional<uint32_t>{1});
  r = planner.OnDirectReply(1, 1000);
  CHECK(r.done);
  CHECK(r.path == 0);
  CHECK(r.rtt_ms == 0xFFFF);

  // 2 relay replies + 1 direct reply at timeout -> picks relay (path=1).
  planner.Start(100);
  CHECK(planner.TakeDueProbe(100) == std::optional<uint32_t>{0});
  CHECK(!planner.OnRelayReply(0, 180).done);   // rtt = 80
  CHECK(!planner.OnDirectReply(0, 140).done);  // rtt = 40
  CHECK(planner.TakeDueProbe(220) == std::optional<uint32_t>{1});
  CHECK(!planner.OnRelayReply(1, 320).done);  // rtt = 100
  r = planner.Tick(1100);
  CHECK(r.done);
  CHECK(r.path == 1);
  CHECK(r.rtt_ms == 80);  // lower middle of {80, 100}

  // Wrap-around across uint32_t boundary.
  planner.Start(0xFFFFFE00u);
  CHECK(planner.TakeDueProbe(0xFFFFFE00u) == std::optional<uint32_t>{0});
  CHECK(planner.TakeDueProbe(0xFFFFFE78u) == std::optional<uint32_t>{1});  // +120 ms
  CHECK(planner.TakeDueProbe(0xFFFFFF68u) == std::optional<uint32_t>{2});  // +360 ms (missed +240, catches up)
  CHECK(!planner.OnRelayReply(0, 0xFFFFFE32u).done);                       // rtt = 50
  CHECK(!planner.OnRelayReply(1, 0xFFFFFEB4u).done);                       // rtt = 60
  r = planner.OnRelayReply(2, 0xFFFFFFAEu);                                // +430 ms >= 360, rtt = 70
  CHECK(r.done);
  CHECK(r.path == 1);
  CHECK(r.rtt_ms == 60);

  // Reset clears active state.
  planner.Reset();
  CHECK(!planner.active());
  CHECK(!planner.result().done);
}

void TestFormatPingRefusalMessage() {
  CHECK(FormatPingRefusalMessage(185, 150) ==
        "Your connection speed doesn't meet the lobby criteria set by the host.\n(Your ping: 185 ms / Max: 150 ms)");
  // no probe came back: nothing is known about the connection, so the text must not call it slow
  CHECK(FormatPingRefusalMessage(0xFFFF, 150) ==
        "Could not measure your ping to the host. This lobby has a ping limit, so please try again.");
  CHECK(FormatPingRefusalMessage(120, 0) ==
        "Your connection speed doesn't meet the lobby criteria set by the host.");
  CHECK(FormatPingRefusalMessage(0xFFFF, 0) ==
        "Could not measure your ping to the host. This lobby has a ping limit, so please try again.");
}

std::string DecodeUtf16BeAscii(const std::vector<uint8_t>& bytes) {
  if (bytes.size() < 2 || (bytes.size() % 2) != 0) return "<bad-len>";
  if (bytes[bytes.size() - 2] != 0 || bytes[bytes.size() - 1] != 0) return "<no-nul>";
  std::string out;
  for (size_t i = 0; i + 2 < bytes.size(); i += 2) {
    const uint16_t u = static_cast<uint16_t>((static_cast<uint16_t>(bytes[i]) << 8) | bytes[i + 1]);
    CHECK(u != 0);
    if (u >= 128) return "<non-ascii>";
    out.push_back(static_cast<char>(u));
  }
  return out;
}

void TestCreateLobbyMaxPingMenuState() {
  CHECK(kCreateMaxPingRowIndex == 16);
  CHECK(kCreateAlpha152RowIndex == 17);
  CHECK(kCreateMaxPingSfxId == 0xBCu);
  CHECK(kCreateFocusMoveSfxId == 9u);
  CHECK(std::string(kCreateMaxPingLabel) == "Max Ping");
  CHECK(std::string(kCreateMaxPingHelpText) == "Set the maximum ping allowed to join this lobby.");
  CHECK(std::string(kCreateAlpha152Label) == "Alpha-152");
  CHECK(std::string(kCreateAlpha152HelpText) ==
        "Allow Alpha-152 in character select (matches with her are unranked).");
  CHECK(std::string(kCreateAlpha152FirstTimeNotice) ==
        "Matches in this lobby where Alpha-152 is picked are unranked and will not count for grade points or "
        "leaderboard stats.\nYou will still earn Zack Cash as normal.");

  CreateLobbyMaxPingMenuState menu;
  CHECK(!menu.open());
  CHECK(!menu.row_16_focused());
  CHECK(!menu.row_17_focused());
  CHECK(!menu.alpha152_enabled());
  CHECK(!menu.confirmed_alpha152());
  CHECK(menu.alpha152_label() == "No");
  CHECK(!menu.HandleInput(15, false, true, false, false, false, false).handled);

  // Open sanitizes invalid initial value to 0 ("Off") and always resets Alpha-152 to No (false).
  menu.Open(75);
  CHECK(menu.open());
  CHECK(!menu.row_16_focused());
  CHECK(!menu.row_17_focused());
  CHECK(menu.value_ms() == 0);
  CHECK(menu.confirmed_ms() == 0);
  CHECK(menu.value_label() == "Off");
  CHECK(!menu.alpha152_enabled());
  CHECK(!menu.confirmed_alpha152());
  CHECK(menu.alpha152_label() == "No");

  // Unrelated native rows & directions pass through untouched.
  CHECK(!menu.HandleInput(7, false, true, false, false, false, false).handled);
  CHECK(!menu.HandleInput(15, true, false, false, false, false, false).handled);
  CHECK(!menu.HandleInput(15, false, false, true, false, false, false).handled);
  CHECK(!menu.HandleInput(15, false, false, false, true, false, false).handled);
  CHECK(!menu.HandleInput(0, false, true, false, false, false, false).handled);
  CHECK(!menu.HandleInput(0, false, false, true, false, false, false).handled);
  CHECK(!menu.row_16_focused());

  // 15 (Flag) + Down -> 16 (Max Ping).
  CreateLobbyMaxPingStepResult r = menu.HandleInput(15, false, true, false, false, false, false);
  CHECK(r.handled && r.entered_row_16 && !r.exited_to_flag && !r.exited_to_create && !r.value_changed);
  CHECK(r.sfx_id == kCreateFocusMoveSfxId);
  CHECK(menu.row_16_focused());

  // Idle frame stays on row 16 without SFX.
  r = menu.HandleInput(15, false, false, false, false, false, false);
  CHECK(r.handled && !r.entered_row_16 && !r.exited_to_flag && !r.exited_to_create && !r.value_changed);
  CHECK(r.sfx_id == 0);
  CHECK(menu.row_16_focused());

  // Right steps 0 -> 50 -> 100 -> 150 -> 200 -> 0 with SFX 0xBC.
  for (uint16_t expected : {uint16_t{50}, uint16_t{100}, uint16_t{150}, uint16_t{200}, uint16_t{0}}) {
    r = menu.HandleInput(15, false, false, false, true, false, false);
    CHECK(r.handled && r.value_changed && r.sfx_id == 0xBCu && r.value_ms == expected);
    CHECK(menu.value_ms() == expected);
  }

  // Left steps 0 -> 200 -> 150 -> 100 -> 50 -> 0 with SFX 0xBC.
  for (uint16_t expected : {uint16_t{200}, uint16_t{150}, uint16_t{100}, uint16_t{50}, uint16_t{0}}) {
    r = menu.HandleInput(15, false, false, true, false, false, false);
    CHECK(r.handled && r.value_changed && r.sfx_id == 0xBCu && r.value_ms == expected);
    CHECK(menu.value_ms() == expected);
  }

  // Confirm (A) on row 16 steps +1 with SFX 0xBC.
  r = menu.HandleInput(15, false, false, false, false, true, false);
  CHECK(r.handled && r.value_changed && r.sfx_id == 0xBCu && r.value_ms == 50);
  CHECK(menu.value_label() == "50 ms");

  // 16 + Up -> 15 (Flag).
  r = menu.HandleInput(15, true, false, false, false, false, false);
  CHECK(r.handled && r.exited_to_flag && !r.exited_to_create && r.sfx_id == kCreateFocusMoveSfxId);
  CHECK(!menu.row_16_focused());

  // 15 + Down -> 16, then 16 + Down -> 17 (Alpha-152), then 17 + Down -> 0 (Create).
  r = menu.HandleInput(15, false, true, false, false, false, false);
  CHECK(r.handled && r.entered_row_16 && !r.entered_row_17 && menu.row_16_focused() && !menu.row_17_focused());
  r = menu.HandleInput(15, false, true, false, false, false, false);
  CHECK(r.handled && r.entered_row_17 && !r.exited_to_create && !r.exited_to_flag && r.sfx_id == kCreateFocusMoveSfxId);
  CHECK(!menu.row_16_focused() && menu.row_17_focused());

  // Idle frame stays on row 17 without SFX.
  r = menu.HandleInput(15, false, false, false, false, false, false);
  CHECK(r.handled && !r.entered_row_17 && !r.alpha152_changed && r.sfx_id == 0 && menu.row_17_focused());

  // Left, Right, and A toggle Alpha-152 No <-> Yes with SFX 0xBC.
  r = menu.HandleInput(15, false, false, false, true, false, false);
  CHECK(r.handled && r.alpha152_changed && r.alpha152_enabled && r.sfx_id == 0xBCu);
  CHECK(menu.alpha152_enabled() && menu.alpha152_label() == "Yes");
  r = menu.HandleInput(15, false, false, true, false, false, false);
  CHECK(r.handled && r.alpha152_changed && !r.alpha152_enabled && r.sfx_id == 0xBCu);
  CHECK(!menu.alpha152_enabled() && menu.alpha152_label() == "No");
  r = menu.HandleInput(15, false, false, false, false, true, false);
  CHECK(r.handled && r.alpha152_changed && r.alpha152_enabled && r.sfx_id == 0xBCu);
  CHECK(menu.alpha152_enabled() && menu.alpha152_label() == "Yes");

  // 17 + Up -> 16 (Max Ping), then 16 + Down -> 17 (Alpha-152), then 17 + Down -> 0 (Create).
  r = menu.HandleInput(15, true, false, false, false, false, false);
  CHECK(r.handled && r.entered_row_16 && !r.entered_row_17 && r.sfx_id == kCreateFocusMoveSfxId);
  CHECK(menu.row_16_focused() && !menu.row_17_focused());
  r = menu.HandleInput(15, false, true, false, false, false, false);
  CHECK(r.handled && r.entered_row_17 && menu.row_17_focused());
  r = menu.HandleInput(15, false, true, false, false, false, false);
  CHECK(r.handled && r.exited_to_create && !r.exited_to_flag && r.sfx_id == kCreateFocusMoveSfxId);
  CHECK(!menu.row_16_focused() && !menu.row_17_focused());

  // 0 (Create) + Up -> 17 (Alpha-152).
  r = menu.HandleInput(0, true, false, false, false, false, false);
  CHECK(r.handled && r.entered_row_17 && !r.entered_row_16 && r.sfx_id == kCreateFocusMoveSfxId);
  CHECK(menu.row_17_focused() && !menu.row_16_focused());

  // Confirm commits both Max Ping and Alpha-152; reopening keeps Max Ping but ALWAYS resets Alpha-152 to No!
  CHECK(menu.Confirm() == 50);
  CHECK(!menu.open());
  CHECK(!menu.row_16_focused() && !menu.row_17_focused());
  CHECK(menu.confirmed_ms() == 50);
  CHECK(menu.confirmed_alpha152());

  menu.Open(50);
  CHECK(!menu.alpha152_enabled());
  CHECK(!menu.confirmed_alpha152());
  CHECK(menu.alpha152_label() == "No");
  CHECK(menu.HandleInput(0, true, false, false, false, false, false).entered_row_17);
  CHECK(menu.HandleInput(0, false, false, false, true, false, false).alpha152_enabled);
  CHECK(menu.HandleInput(0, true, false, false, false, false, false).entered_row_16);
  CHECK(menu.HandleInput(0, false, false, false, true, false, false).value_ms == 100);
  // Cancel via B reverts uncommitted Max Ping (back to 50 ms) and Alpha-152 (back to false).
  r = menu.HandleInput(0, false, false, false, false, false, true);
  CHECK(r.handled && r.cancelled && r.value_ms == 50 && !r.alpha152_enabled);
  CHECK(!menu.open());
  CHECK(!menu.row_16_focused() && !menu.row_17_focused());
  CHECK(menu.value_ms() == 50);
  CHECK(menu.confirmed_ms() == 50);
  CHECK(!menu.alpha152_enabled());
  CHECK(!menu.confirmed_alpha152());

  // Cancel via B directly from Row 17 also reverts uncommitted Alpha-152.
  menu.Open(50);
  CHECK(menu.HandleInput(0, true, false, false, false, false, false).entered_row_17);
  CHECK(menu.HandleInput(0, false, false, false, false, true, false).alpha152_enabled);
  r = menu.HandleInput(0, false, false, false, false, false, true);
  CHECK(r.handled && r.cancelled && !r.alpha152_enabled);
  CHECK(!menu.open() && !menu.row_17_focused() && !menu.alpha152_enabled());
}

void TestUtf16BeEncoderAndRefusalDialog() {
  const std::vector<uint8_t> empty = EncodeUtf16BeNullTerminated("");
  CHECK(empty.size() == 2 && empty[0] == 0x00 && empty[1] == 0x00);

  const std::vector<uint8_t> hi = EncodeUtf16BeNullTerminated("Hi!");
  CHECK(hi.size() == 8);
  CHECK(hi[0] == 0x00 && hi[1] == 'H');
  CHECK(hi[2] == 0x00 && hi[3] == 'i');
  CHECK(hi[4] == 0x00 && hi[5] == '!');
  CHECK(hi[6] == 0x00 && hi[7] == 0x00);

  // Truncation respects max_chars and never leaves a dangling surrogate pair.
  const std::vector<uint8_t> trunc_ascii = EncodeUtf16BeNullTerminated("abcdef", 3);
  CHECK(DecodeUtf16BeAscii(trunc_ascii) == "abc");
  // U+1F600 (4-byte UTF-8 -> 2 UTF-16BE units: D83D DE00) fits in max_chars=2, skipped if max_chars=1.
  const std::vector<uint8_t> emoji_skip = EncodeUtf16BeNullTerminated("\xF0\x9F\x98\x80", 1);
  CHECK(emoji_skip.size() == 2 && emoji_skip[0] == 0x00 && emoji_skip[1] == 0x00);
  const std::vector<uint8_t> emoji_fit = EncodeUtf16BeNullTerminated("\xF0\x9F\x98\x80", 2);
  CHECK(emoji_fit.size() == 6);
  CHECK(emoji_fit[0] == 0xD8 && emoji_fit[1] == 0x3D && emoji_fit[2] == 0xDE && emoji_fit[3] == 0x00);
  CHECK(emoji_fit[4] == 0x00 && emoji_fit[5] == 0x00);

  // Full ping refusal dialog string + detail line in UTF-16BE.
  const std::vector<uint8_t> detail = FormatPingRefusalUtf16Be(185, 150);
  CHECK(DecodeUtf16BeAscii(detail) ==
        "Your connection speed doesn't meet the lobby criteria set by the host.\n(Your ping: 185 ms / Max: 150 ms)");
  const std::vector<uint8_t> plain = FormatPingRefusalUtf16Be(0xFFFF, 150);
  CHECK(DecodeUtf16BeAscii(plain) ==
        "Could not measure your ping to the host. This lobby has a ping limit, so please try again.");

  // The notice's text by the refusal's reason.
  CHECK(DecodeUtf16BeAscii(FormatJoinRefusalUtf16Be({.no_public_slot = true})) ==
        "No public slots are available in this lobby.");
  CHECK(DecodeUtf16BeAscii(FormatJoinRefusalUtf16Be({.lobby_full = true})) == "This lobby is full.");
  CHECK(FormatJoinRefusalUtf16Be({185, 150}) == detail);
  CHECK(FormatJoinRefusalUtf16Be({0xFFFF, 150}) == plain);
  CHECK(DecodeUtf16BeAscii(FormatJoinRefusalUtf16Be({.no_public_slot = true}, 9)) == "No public");

  // Dialog interception gate: only online join-failure pages via sub_824A43D8 (r3=1, r4=20).
  CHECK(ShouldSwapJoinRefusalDialog(true, kLrApplyMessageToWidgets, 1u, 20u, kJoinNoticePageAddr));
  CHECK(ShouldSwapJoinRefusalDialog(true, kLrApplyMessageToWidgets, 1u, 20u, kJoinSearchLostNoticePageAddr));
  CHECK(!ShouldSwapJoinRefusalDialog(false, kLrApplyMessageToWidgets, 1u, 20u, kJoinNoticePageAddr));
  CHECK(!ShouldSwapJoinRefusalDialog(true, 0x824AAC20u, 1u, 20u, kJoinNoticePageAddr));
  CHECK(!ShouldSwapJoinRefusalDialog(true, kLrApplyMessageToWidgets, 0u, 1u, kJoinNoticePageAddr));
  CHECK(!ShouldSwapJoinRefusalDialog(true, kLrApplyMessageToWidgets, 1u, 10u, kJoinNoticePageAddr));
  CHECK(!ShouldSwapJoinRefusalDialog(true, kLrApplyMessageToWidgets, 1u, 20u, kCreateLobbyPageAddr));
  CHECK(!ShouldSwapJoinRefusalDialog(true, kLrApplyMessageToWidgets, 1u, 20u, 0x82E6FDA4u));
  CHECK(!ShouldSwapJoinRefusalDialog(true, kLrApplyMessageToWidgets, 1u, 20u, 0x82E7482Cu));
  CHECK(!ShouldSwapJoinRefusalDialog(true, kLrApplyMessageToWidgets, 1u, 20u, 0x82E745BCu));
}

// One result as the game keeps it (0x88 bytes): the sid, the four slot counts the row shows, the measured ping's pointer.
std::vector<uint8_t> GameResult(uint8_t sid_low, uint8_t open_pub, uint8_t open_priv, uint8_t filled_pub) {
  std::vector<uint8_t> e(0x88, 0xEE);
  const uint8_t sid[8] = {0x80, 0, 0, 0, 0, 0, 0, sid_low};
  std::copy(std::begin(sid), std::end(sid), e.begin());
  const uint8_t slots[4] = {open_pub, open_priv, filled_pub, 0};
  for (size_t i = 0; i < 4; ++i) {
    for (size_t b = 0; b < 4; ++b) e[0x44 + 4 * i + b] = b == 3 ? slots[i] : uint8_t(0);
  }
  e[0x87] = sid_low;  // the last byte moves with its entry
  return e;
}

void TestQuickMatchResults() {
  // ids of the entries Quick Match keeps; each must come through whole.
  const auto kept = [](const std::vector<std::vector<uint8_t>>& in, uint64_t invited_to) {
    std::vector<uint8_t> all;
    for (const auto& e : in) all.insert(all.end(), e.begin(), e.end());
    const std::vector<uint8_t> out =
        doa4::rpo::QuickMatchResults(all, [&](uint64_t sid) { return sid == invited_to; });
    std::vector<int> ids;
    CHECK(out.size() % 0x88 == 0);
    for (size_t at = 0; at + 0x88 <= out.size(); at += 0x88) {
      ids.push_back(out[at + 7]);
      const bool whole = std::any_of(in.begin(), in.end(), [&](const std::vector<uint8_t>& e) {
        return std::equal(e.begin(), e.end(), out.begin() + ptrdiff_t(at));
      });
      CHECK(whole);
    }
    return ids;
  };
  using Ids = std::vector<int>;
  constexpr uint64_t kNone = 0, kTo1 = 0x8000000000000001ull;
  const auto full = GameResult(1, 0, 0, 6), priv = GameResult(1, 0, 3, 3), free2 = GameResult(2, 1, 0, 5),
             full3 = GameResult(3, 0, 0, 2), free4 = GameResult(4, 5, 1, 1);
  // A full lobby with the better ping is left out, the free ones keep the game's order.
  CHECK(kept({full, free2, full3, free4}, kNone) == (Ids{2, 4}));
  CHECK(kept({free4, full, free2}, kNone) == (Ids{4, 2}));
  CHECK(kept({free2, free4}, kNone) == (Ids{2, 4}));
  // Only full ones: they stay, so the player still finds the lobby.
  CHECK(kept({full, full3}, kNone) == (Ids{1, 3}));
  CHECK(kept({full}, kNone) == (Ids{1}));
  CHECK(kept({}, kNone).empty());
  // Private slots free: for a player invited to that lobby only, and not when they are taken too.
  CHECK(kept({priv, free2}, kNone) == (Ids{2}));
  CHECK(kept({priv, free2}, kTo1) == (Ids{1, 2}));
  CHECK(kept({priv, full3}, kTo1) == (Ids{1}));
  CHECK(kept({priv, full3}, kNone) == (Ids{1, 3}));
  CHECK(kept({full, free2}, kTo1) == (Ids{2}));

  // Alpha-152 lobbies: offered only when no normal lobby can be entered, whatever their place in the ping order.
  const auto kept_alpha = [](const std::vector<std::vector<uint8_t>>& in, uint64_t invited_to,
                             std::initializer_list<uint8_t> alpha_lows) {
    std::vector<uint8_t> all;
    for (const auto& e : in) all.insert(all.end(), e.begin(), e.end());
    const std::vector<uint8_t> out = doa4::rpo::QuickMatchResults(
        all, [&](uint64_t sid) { return sid == invited_to; },
        [&](uint64_t sid) {
          for (uint8_t low : alpha_lows) {
            if ((sid & 0xFFu) == low) return true;
          }
          return false;
        });
    std::vector<int> ids;
    CHECK(out.size() % 0x88 == 0);
    for (size_t at = 0; at + 0x88 <= out.size(); at += 0x88) ids.push_back(out[at + 7]);
    return ids;
  };
  CHECK(kept_alpha({free2, free4}, kNone, {2}) == (Ids{4}));
  CHECK(kept_alpha({free2, free4}, kNone, {2, 4}) == (Ids{2, 4}));
  CHECK(kept_alpha({free2}, kNone, {2}) == (Ids{2}));
  CHECK(kept_alpha({priv, free2}, kTo1, {1, 2}) == (Ids{1, 2}));
  CHECK(kept_alpha({priv, free2}, kNone, {1, 2}) == (Ids{2}));
  CHECK(kept_alpha({priv, free4}, kTo1, {1}) == (Ids{4}));
  // A full normal lobby does not hide an open Alpha-152 one; with everything full the normal one stays in front.
  CHECK(kept_alpha({full, free2}, kNone, {2}) == (Ids{2}));
  CHECK(kept_alpha({full, full3}, kNone, {1}) == (Ids{3}));
  CHECK(kept_alpha({full, full3}, kNone, {1, 3}) == (Ids{1, 3}));
  CHECK(kept_alpha({full, full3}, kNone, {}) == (Ids{1, 3}));
}

}  // namespace

int main() {
  TestAllowedAndSanitize();
  TestStepMaxPing();
  TestFormatMaxPingLabel();
  TestRecordCodec();
  TestPreJoinProbeScheduleAndEarlyDirect();
  TestPreJoinProbeRelayWaitsUntil360();
  TestPreJoinProbeDirectWinsOverRelay();
  TestPreJoinProbeLoneDirectAnswerWaits();
  TestPreJoinProbeTimeoutAndWrap();
  TestFormatPingRefusalMessage();
  TestCreateLobbyMaxPingMenuState();
  TestUtf16BeEncoderAndRefusalDialog();
  TestQuickMatchResults();
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
