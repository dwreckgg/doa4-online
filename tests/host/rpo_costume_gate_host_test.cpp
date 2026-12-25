// Host test for the DOA ONLINE costume gate (src/retail/rpo_costume_gate.h; real online plan Task 21, rulings
// R252-R257). Built and run by run_rpo_costume_gate_test.bat. Pure: no file, no socket, no thread.
//
// Every table here is made up (the bytes are counted, never the game's). Part 0 reads the process-wide state BEFORE any
// reset, so the production initial values are checked and not the test seam's (ResetForTest). Then the plan's Step 1
// list for this runner, each with a fixture on which the likeliest wrong version differs:
// - the room flag: false at start, true after OnRoomEntered, false after OnRoomLeft, true at a second entry;
// - TakeOverlay: true once after the first entry, false on the next call and after a second entry;
// - CaptureRetailMax: 28 bytes copied byte for byte with count 28; empty and 65 bytes give no value; 64 is the edge;
// - ClampCount: 12 against 8 is 8, 5 stays 5, 0 stays 0, a character at count gives 0 (and per-character maxima that
//   differ, so a clamp that reads the wrong entry is seen);
// - ApplyRow: gate off: the row equals the fake raise's output and raise ran once on the row; gate on: raise never ran
//   and 12, 5, 0 against 8, 8, 8 becomes 8, 5, 0;
// - RandomPool (R255): the clamp, at least 1;
// - RedirectLoad (rule (b), R253): a custom model with an Applied record gives the recorded retail model; without one
//   (or a record without `before`) the character's first retail model; a retail model unchanged; and the same model on
//   two PCs whose installs differ for the same costume index.
// - B2 HostDraw31: 10,000 draws below 2^31 (the first draws of the process: the OS seed), the first 16 of them not a
//   default-seeded std::mt19937's (fix round 1, I1); SeedHostDrawForTest(7) twice
//   gives the same 16 draws, seed 8 other ones; seed 7 then one draw then 15 more is the seed-7 sequence (no reseed on a
//   later call); ResetForTest between them changes nothing.
// - the fixed set of a room (unlock parity plan Task 1): CaptureRetailSelect's sizes and the stored value; FixedOpen and
//   FixedCount for every character byte (Alpha-152 closed even in a cell, the stand-in's record scanned, the edges 25
//   and max.count); WriteFixedGrid over two different prefills, all 960 bytes; WriteFixedRow from rows of 0, 1 and 12,
//   and 300 bytes long; WriteFixedSnapshot's 36 bytes; FixedRandomPick with scripted draws, the draws counted; the Tag
//   window opened twice and closed; SwitchByte, FixedGridFits; ParityDigest against published FNV-1a 64 values.

#include "../../src/retail/rpo_costume_gate.h"
#include "../../src/doa4_random_costume_slot.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <random>
#include <span>
#include <string_view>
#include <vector>

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      std::fflush(stdout);                                        \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

namespace gate = doa4::rpo::gate;
using doa4::costumes::Applied;

// ---- part 0: the production initial values (no reset has run) ----
static void InitialValues() {
  CHECK(!gate::InRoom());
  CHECK(!gate::RetailOnly());
  CHECK(!gate::MatchCustomSync());
  CHECK(!gate::RetailMaxCaptured() && gate::CapturedRetailMax() == nullptr);
  CHECK(gate::CapturedLoadFacts() == nullptr);
  CHECK(gate::CapturedRetailSelect() == nullptr);
  gate::OnRoomLeft();  // a leave with no room: still off
  CHECK(!gate::InRoom());
  CHECK(!gate::RetailOnly());
  CHECK(!gate::MatchCustomSync());
}

// ---- B2: the host generator (HostDraw31; SeedHostDrawForTest is the seam) ----
// Order matters: the range check is the process's first HostDraw31 (it may take the OS seed); the seed-7 / seed-8
// checks come after it; the generator is never touched by ResetForTest.
static std::array<uint32_t, 16> Draws16() {
  std::array<uint32_t, 16> d{};
  for (uint32_t& v : d) v = gate::HostDraw31();
  return d;
}

static void HostDraws() {
  // The production first-use seed: the first draws a process takes (no SeedHostDrawForTest before them) are NOT those
  // of a default-seeded std::mt19937 (masked to 31 bits as HostDraw31 masks), i.e. the first call did seed the engine.
  // This cannot catch a FIXED non-default seed (the same draws in every process would pass): that needs a second
  // process to compare with.
  std::mt19937 default_engine;
  bool below = true;
  bool first16_default = true;
  for (int k = 0; k < 10000; ++k) {
    const uint32_t v = gate::HostDraw31();
    below = below && v < 0x80000000u;
    if (k < 16) first16_default = first16_default && v == (uint32_t(default_engine()) & 0x7FFFFFFFu);
  }
  CHECK(below);              // 31 bits: the top bit always 0
  CHECK(!first16_default);   // seeded at first use, not the engine's default seed
  gate::SeedHostDrawForTest(7);
  const std::array<uint32_t, 16> seven = Draws16();
  gate::SeedHostDrawForTest(7);
  CHECK(Draws16() == seven);  // the same seed, the same 16 draws
  gate::SeedHostDrawForTest(8);
  CHECK(Draws16() != seven);  // another seed, other draws
  {  // seed 7, one draw, then 15 more: the seed-7 sequence (a later call never reseeds)
    gate::SeedHostDrawForTest(7);
    std::array<uint32_t, 16> d{};
    d[0] = gate::HostDraw31();
    for (size_t k = 1; k < d.size(); ++k) d[k] = gate::HostDraw31();
    CHECK(d == seven);
  }
  {  // ResetForTest leaves the generator alone: seed 7, one draw, a reset, then 15 more: still the seed-7 sequence
    gate::SeedHostDrawForTest(7);
    std::array<uint32_t, 16> d{};
    d[0] = gate::HostDraw31();
    gate::ResetForTest();
    for (size_t k = 1; k < d.size(); ++k) d[k] = gate::HostDraw31();
    CHECK(d == seven);
  }
}

// ---- the room flag and match custom_sync ----
static int g_room_enter_cb_calls = 0;
static void OnRoomEnterForTest() { ++g_room_enter_cb_calls; }

static void RoomFlag() {
  gate::ResetForTest();
  g_room_enter_cb_calls = 0;
  gate::SetRoomEnterCallback(&OnRoomEnterForTest);
  CHECK(!gate::InRoom() && !gate::RetailOnly() && !gate::MatchCustomSync());
  gate::OnRoomEntered();
  CHECK(gate::InRoom() && gate::RetailOnly());
  CHECK(g_room_enter_cb_calls == 1);
  gate::SetMatchCustomSync(true);
  CHECK(gate::MatchCustomSync());
  gate::OnRoomLeft();
  CHECK(!gate::InRoom() && !gate::RetailOnly());
  CHECK(!gate::MatchCustomSync());  // cleared on OnRoomLeft
  gate::OnRoomEntered();
  CHECK(gate::InRoom() && gate::RetailOnly());
  CHECK(g_room_enter_cb_calls == 2);
  gate::ResetForTest();
  gate::OnRoomEntered();
  CHECK(g_room_enter_cb_calls == 2);  // callback cleared by ResetForTest
  gate::OnRoomLeft();
  gate::SetMatchCustomSync(true);
  gate::OnRoomEntered();  // entered again without a leave (a second create): still on
  CHECK(gate::InRoom() && gate::RetailOnly());
  gate::OnRoomLeft();
  CHECK(!gate::InRoom() && !gate::RetailOnly() && !gate::MatchCustomSync());
  gate::OnRoomLeft();  // a second leave: still off
  CHECK(!gate::InRoom() && !gate::RetailOnly());
  CHECK(std::string_view(gate::kNoTablesText) == "DOA ONLINE is offline: costume tables could not be read.");
}

// ---- the capture ----
static void Capture() {
  gate::ResetForTest();
  std::array<uint8_t, 65> bytes{};
  for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = uint8_t(3 + (i * 7) % 13);  // made up
  {  // 28 bytes (the recon's distance from kMax to kLength), copied byte for byte
    const std::optional<gate::RetailMax> m = gate::CaptureRetailMax(std::span<const uint8_t>(bytes.data(), 28));
    CHECK(m && m->count == 28);
    bool same = m.has_value();
    for (size_t i = 0; m && i < 28; ++i) same = same && m->by_character[i] == bytes[i];
    CHECK(same);
    bool zero_after = m.has_value();
    for (size_t i = 28; m && i < gate::kMaxCharacters; ++i) zero_after = zero_after && m->by_character[i] == 0;
    CHECK(zero_after);
  }
  CHECK(!gate::CaptureRetailMax(std::span<const uint8_t>()).has_value());
  CHECK(!gate::CaptureRetailMax(std::span<const uint8_t>(bytes.data(), 65)).has_value());
  {
    const std::optional<gate::RetailMax> m = gate::CaptureRetailMax(std::span<const uint8_t>(bytes.data(), 64));
    CHECK(m && m->count == 64 && m->by_character[63] == bytes[63]);
  }
  {
    const std::optional<gate::RetailMax> m = gate::CaptureRetailMax(std::span<const uint8_t>(bytes.data(), 1));
    CHECK(m && m->count == 1 && m->by_character[0] == bytes[0] && m->by_character[1] == 0);
  }
  // stored and read back
  CHECK(!gate::RetailMaxCaptured() && gate::CapturedRetailMax() == nullptr);
  gate::SetRetailMax(gate::CaptureRetailMax(std::span<const uint8_t>(bytes.data(), 25)));
  CHECK(gate::RetailMaxCaptured());
  const gate::RetailMax* got = gate::CapturedRetailMax();
  CHECK(got != nullptr && got->count == 25 && got->by_character[24] == bytes[24] && got->by_character[3] == bytes[3]);
  gate::SetRetailMax(std::nullopt);
  CHECK(!gate::RetailMaxCaptured() && gate::CapturedRetailMax() == nullptr);
}

static gate::RetailMax MaxOf(const std::vector<uint8_t>& v) {
  gate::RetailMax m;
  for (size_t i = 0; i < v.size(); ++i) m.by_character[i] = v[i];
  m.count = uint8_t(v.size());
  return m;
}

// ---- the clamp ----
static void Clamp() {
  const gate::RetailMax m = MaxOf({8, 8, 8, 3, 6});
  CHECK(gate::ClampCount(0, 12, m) == 8);
  CHECK(gate::ClampCount(1, 5, m) == 5);
  CHECK(gate::ClampCount(2, 0, m) == 0);
  CHECK(gate::ClampCount(2, 8, m) == 8);  // at the maximum: kept
  CHECK(gate::ClampCount(3, 5, m) == 3);  // her own maximum, not another's
  CHECK(gate::ClampCount(4, 7, m) == 6);
  CHECK(gate::ClampCount(5, 5, m) == 0);  // at count: 0 (by_character[5] holds 0 anyway)
  {  // a character at count gives 0 even where the array still holds a value past it
    gate::RetailMax odd = m;
    odd.by_character[5] = 9;
    CHECK(gate::ClampCount(5, 5, odd) == 0 && gate::ClampCount(4, 5, odd) == 5);
  }
  CHECK(gate::ClampCount(63, 5, m) == 0);
  CHECK(gate::ClampCount(200, 5, m) == 0);  // past the array: 0, no read past it
  const gate::RetailMax full = MaxOf(std::vector<uint8_t>(64, 4));
  CHECK(gate::ClampCount(63, 9, full) == 4);
}

// ---- the count-copy rule ----
static void Row() {
  {  // gate off: today's raise and nothing else
    std::vector<uint8_t> row = {12, 5, 0};
    int calls = 0;
    const uint8_t* seen = nullptr;
    size_t seen_size = 0;
    gate::ApplyRow(row, MaxOf({8, 8, 8}), false, [&](std::span<uint8_t> r) {
      ++calls;
      seen = r.data();
      seen_size = r.size();
      for (uint8_t& v : r) v = uint8_t(v + 2);
    });
    CHECK(calls == 1 && seen == row.data() && seen_size == 3);
    CHECK(row == std::vector<uint8_t>({14, 7, 2}));  // the fake's output, not clamped after it
  }
  {  // gate on: raise never runs; 12, 5, 0 against 8, 8, 8
    std::vector<uint8_t> row = {12, 5, 0};
    int calls = 0;
    gate::ApplyRow(row, MaxOf({8, 8, 8}), true, [&](std::span<uint8_t>) { ++calls; });
    CHECK(calls == 0);
    CHECK(row == std::vector<uint8_t>({8, 5, 0}));
  }
  {  // gate on, maxima that differ per entry, and a row longer than the table: each entry by its own index
    std::vector<uint8_t> row = {12, 5, 3, 1, 9};
    gate::ApplyRow(row, MaxOf({8, 4, 2}), true, [](std::span<uint8_t> r) {
      for (uint8_t& v : r) v = 99;
    });
    CHECK(row == std::vector<uint8_t>({8, 4, 2, 0, 0}));
  }
  {  // gate off with an empty raise: the row is left as it was
    std::vector<uint8_t> row = {12, 5, 0};
    gate::ApplyRow(row, MaxOf({8, 8, 8}), false, [](std::span<uint8_t>) {});
    CHECK(row == std::vector<uint8_t>({12, 5, 0}));
  }
}

// ---- R255: the RANDOM pool ----
static void Pool() {
  const gate::RetailMax m = MaxOf({8, 3, 1});
  CHECK(gate::RandomPool(0, 12, m) == 8);
  CHECK(gate::RandomPool(0, 5, m) == 5);
  CHECK(gate::RandomPool(1, 5, m) == 3);
  CHECK(gate::RandomPool(0, 0, m) == 1);   // never 0
  CHECK(gate::RandomPool(3, 5, m) == 1);   // a character past the table: 0, raised to 1
  CHECK(gate::RandomPool(0, 256, m) == 8); // a count past a byte is read as 255 (not wrapped to 0), then clamped
  CHECK(gate::RandomPool(0, 300, m) == 8);
  CHECK(gate::RandomPool(2, 1, m) == 1);
}

// ---- rule (b) ----
static Applied Rec(uint8_t c, uint32_t model, uint32_t costume, bool replaced, int32_t before) {
  Applied a;
  a.character = c;
  a.model = model;
  a.costume = costume;
  a.label = "made up";
  a.replaced = replaced;
  a.before = before;
  return a;
}

static void Redirect() {
  // character 7: 10 records in the image; on this PC an extra replaced costume 1 (list entry 4 before) with model 10, an
  // appended costume got model 11; character 9 has a replacing record for the same model number with another `before`
  gate::LoadFacts facts;
  facts.image_records[7] = 10;
  facts.image_records[9] = 10;
  facts.applied = {Rec(9, 10, 1, true, 1), Rec(7, 10, 1, true, 4), Rec(7, 11, 5, false, -1)};
  int asked = 0;
  const auto first = [&asked] {
    ++asked;
    return uint32_t(2);
  };
  CHECK(gate::IsCustomModel(7, 10, facts) && gate::IsCustomModel(7, 11, facts) && gate::IsCustomModel(7, 12, facts));
  CHECK(!gate::IsCustomModel(7, 9, facts) && !gate::IsCustomModel(7, 0, facts) && !gate::IsCustomModel(7, 255, facts));
  CHECK(!gate::IsCustomModel(8, 200, facts));  // no image records known: nothing of hers is custom
  CHECK(!gate::IsCustomModel(99, 200, facts));
  CHECK(gate::RedirectLoad(7, 10, facts, first) == 4 && asked == 0);  // the record's retail model, her own record
  CHECK(gate::RedirectLoad(9, 10, facts, first) == 1 && asked == 0);
  CHECK(gate::RedirectLoad(7, 11, facts, first) == 2 && asked == 1);  // a record without `before`: her first retail
  CHECK(gate::RedirectLoad(7, 12, facts, first) == 2 && asked == 2);  // no record: her first retail model
  CHECK(gate::RedirectLoad(7, 9, facts, first) == 9 && asked == 2);   // retail: unchanged, nothing read
  CHECK(gate::RedirectLoad(7, 3, facts, first) == 3 && asked == 2);
  CHECK(gate::RedirectLoad(7, 255, facts, first) == 255 && asked == 2);  // "none" to the loader
  CHECK(gate::RedirectLoad(8, 200, facts, first) == 200 && asked == 2);
  {  // her list entry 0 is itself a replacing extra's model (costume 0 replaced): its `before`
    gate::LoadFacts f2;
    f2.image_records[7] = 10;
    f2.applied = {Rec(7, 10, 0, true, 6), Rec(7, 11, 5, false, -1)};
    CHECK(gate::RedirectLoad(7, 12, f2, [] { return uint32_t(10); }) == 6);
    CHECK(gate::RedirectLoad(7, 11, f2, [] { return uint32_t(10); }) == 6);
  }
  {  // two PCs, the same character and costume index 1 chosen in lockstep: PC A has the replacing extra (its lookup
     // gives model 10), PC B has none (its lookup gives the image's entry, 4) and an appended suit (model 10 there is
     // an appended costume's, never reached by index 1): both load 4
    gate::LoadFacts a;
    a.image_records[7] = 10;
    a.applied = {Rec(7, 10, 1, true, 4)};
    gate::LoadFacts b;
    b.image_records[7] = 10;
    b.applied = {Rec(7, 10, 8, false, -1)};
    const auto first_a = [] { return uint32_t(2); };
    const auto first_b = [] { return uint32_t(2); };
    CHECK(gate::RedirectLoad(7, 10, a, first_a) == 4);
    CHECK(gate::RedirectLoad(7, 4, b, first_b) == 4);
  }
  // stored and read back
  gate::ResetForTest();
  CHECK(gate::CapturedLoadFacts() == nullptr);
  gate::SetLoadFacts(facts);
  const gate::LoadFacts* got = gate::CapturedLoadFacts();
  CHECK(got != nullptr && got->image_records[7] == 10 && got->applied.size() == 3 && got->applied[1].before == 4);
  gate::SetLoadFacts(std::nullopt);
  CHECK(gate::CapturedLoadFacts() == nullptr);
}

// ---- fix round 1 (R258): the costume lookup ----
static void Lookup() {
  // character 7: 10 image records; this PC: red replaced costume 1 (entry 4 before) with model 10, an appended costume
  // got model 11; character 9 has a replacing record for model 12; character 5 a replacing record for model 10
  gate::LoadFacts facts;
  facts.image_records[7] = 10;
  facts.image_records[9] = 10;
  facts.image_records[5] = 10;
  facts.applied = {Rec(5, 10, 1, true, 3), Rec(7, 10, 1, true, 4), Rec(7, 11, 5, false, -1), Rec(9, 12, 2, true, 6)};
  CHECK(gate::RetailLookup(7, 10, true, facts) == 4);    // a replaced entry: the model it held before Apply
  CHECK(gate::RetailLookup(5, 10, true, facts) == 3);    // its own character's record, not another's
  CHECK(gate::RetailLookup(7, 11, true, facts) == 11);   // an appended costume's model: unchanged (rule (a) keeps it out)
  CHECK(gate::RetailLookup(7, 4, true, facts) == 4);     // a retail entry: unchanged
  CHECK(gate::RetailLookup(7, 0, true, facts) == 0);
  CHECK(gate::RetailLookup(7, 12, true, facts) == 12);   // custom with no record of hers: unchanged (character 9's is not)
  CHECK(gate::RetailLookup(7, 255, true, facts) == 255);
  CHECK(gate::RetailLookup(8, 10, true, facts) == 10);   // no image records known for her: nothing is custom
  CHECK(gate::RetailLookup(7, 10, false, facts) == 10);  // gate off: the lookup as today
  CHECK(gate::RetailLookup(9, 12, false, facts) == 12);
  CHECK(gate::RetailLookup(9, 12, true, facts) == 6);
  {  // a replacing record whose model is below her image count (never made by Apply): not custom, unchanged
    gate::LoadFacts odd;
    odd.image_records[7] = 10;
    odd.applied = {Rec(7, 3, 1, true, 4)};
    CHECK(gate::RetailLookup(7, 3, true, odd) == 3);
  }
  {  // the two PCs of the R253 case: A (red) WANTS 4 for costume 1, B's lookup gives 4 already
    gate::LoadFacts a;
    a.image_records[7] = 10;
    a.applied = {Rec(7, 10, 1, true, 4)};
    gate::LoadFacts b;
    b.image_records[7] = 10;
    b.applied = {Rec(7, 10, 8, false, -1)};
    CHECK(gate::RetailLookup(7, 10, true, a) == 4 && gate::RetailLookup(7, 4, true, b) == 4);
  }
}

// ---- the fixed set of a DOA ONLINE room ----
// The fixture (made up): cell i holds id i for 0..15 and i + 1 for 16..21 (0x10 skipped), cell 22 the Random id 0xFF,
// cell 23 the stand-in 0xFE; byte j of cell i past byte 0 is i + j (so bytes 36..39 are never a state word). The
// profile order is those 22 ids permuted, with 0x10 at index 13. Maxima: all different but the 0s (9 in the grid, 23 and
// 25 not); ids 23 and 24 are in no cell; by_character[28] holds 9 past count 28.
constexpr uint8_t kNotInGridMax0 = 23;
constexpr uint8_t kNotInGridMax3 = 24;
constexpr size_t kAlphaProfile = 13;
constexpr std::array<uint8_t, 28> kMaxima = {6,  5,  8,  9,  7,  4,  20, 10, 11, 0,  15, 16, 12, 2,
                                             14, 19, 21, 18, 24, 23, 25, 13, 17, 0,  3,  0,  22, 26};

static gate::RetailMax SelectMax() {
  gate::RetailMax m;
  for (size_t i = 0; i < kMaxima.size(); ++i) m.by_character[i] = kMaxima[i];
  m.by_character[28] = 9;
  m.count = 28;
  return m;
}

static gate::RetailSelect Select() {
  gate::RetailSelect s;
  for (size_t i = 0; i < 24; ++i) {
    for (size_t j = 1; j < 40; ++j) s.cells[i * 40 + j] = uint8_t(i + j);
    s.cells[i * 40] = uint8_t(i < 16 ? i : i + 1);
  }
  s.cells[22 * 40] = 0xFF;
  s.cells[23 * 40] = 0xFE;
  for (size_t i = 0, k = 0; i < 23; ++i) {
    if (i == kAlphaProfile) {
      s.profile_char[i] = 0x10;
      continue;
    }
    const size_t n = (k++ * 5 + 3) % 22;
    s.profile_char[i] = uint8_t(n < 16 ? n : n + 1);
  }
  return s;
}

static gate::RetailSelect SelectWithAlphaCell() {
  gate::RetailSelect s = Select();
  s.cells[22 * 40] = 0x10;
  return s;
}

// The rule as the plan words it, from the fixture's layout (never from the code under test): the open ids are 0..22
// without 0x10; an open one counts its maximum, another one min(1, maximum), one at or past 28 nothing.
static bool ExpectOpen(size_t c) { return c < 23 && c != 0x10; }
static uint8_t ExpectCount(size_t c) {
  if (c >= 28) return 0;
  return ExpectOpen(c) ? kMaxima[c] : uint8_t(kMaxima[c] == 0 ? 0 : 1);
}

static uint32_t State(std::span<const uint8_t> g, size_t i) {
  const size_t at = i * 40 + 36;
  return (uint32_t(g[at]) << 24) | (uint32_t(g[at + 1]) << 16) | (uint32_t(g[at + 2]) << 8) | uint32_t(g[at + 3]);
}

static void SelectCapture() {
  gate::ResetForTest();
  const gate::RetailSelect s = Select();
  std::array<uint8_t, 921> cells{};
  for (size_t i = 0; i < cells.size(); ++i) cells[i] = i < 920 ? s.cells[i] : uint8_t(0x77);
  std::array<uint8_t, 41> stand_in{};
  for (size_t i = 0; i < stand_in.size(); ++i) stand_in[i] = i < 40 ? s.cells[920 + i] : uint8_t(0x77);
  std::array<uint8_t, 24> chars{};
  for (size_t i = 0; i < chars.size(); ++i) chars[i] = i < 23 ? s.profile_char[i] : uint8_t(0x77);
  const auto capture = [&](size_t a, size_t b, size_t c) {
    return gate::CaptureRetailSelect(std::span<const uint8_t>(cells.data(), a),
                                     std::span<const uint8_t>(stand_in.data(), b),
                                     std::span<const uint8_t>(chars.data(), c));
  };
  for (size_t a = 919; a <= 921; ++a) {
    for (size_t b = 39; b <= 41; ++b) {
      for (size_t c = 22; c <= 24; ++c) CHECK(capture(a, b, c).has_value() == (a == 920 && b == 40 && c == 23));
    }
  }
  const std::optional<gate::RetailSelect> got = capture(920, 40, 23);
  CHECK(got && got->cells == s.cells);  // 0..919 the cells, 920..959 the stand-in
  CHECK(got && got->profile_char == s.profile_char);
  // stored and read back
  CHECK(gate::CapturedRetailSelect() == nullptr);
  gate::SetRetailSelect(got);
  const gate::RetailSelect* p = gate::CapturedRetailSelect();
  CHECK(p != nullptr && p->cells[21 * 40] == 22 && p->cells[23 * 40 + 39] == 62 && p->profile_char[0] == 3);
  gate::SetRetailSelect(std::nullopt);
  CHECK(gate::CapturedRetailSelect() == nullptr);
}

static void FixedRules() {
  const gate::RetailSelect s = Select();
  const gate::RetailMax m = SelectMax();
  // 0xFF and 0xFE are in cells, but never open
  bool open_all = true;
  for (size_t c = 0; c < 256; ++c) open_all = open_all && gate::FixedOpen(uint8_t(c), s) == ExpectOpen(c);
  CHECK(open_all);
  CHECK(!gate::FixedOpen(0x10, SelectWithAlphaCell()));  // an Alpha cell inside the captured cells: closed all the same
  {  // the stand-in's record is scanned like the others; the bound 25, both sides
    gate::RetailSelect t = Select();
    t.cells[23 * 40] = 24;
    CHECK(gate::FixedOpen(24, t) && gate::FixedCount(24, t, m) == 3);
    CHECK(!gate::FixedOpen(24, s));
    t.cells[23 * 40] = 25;
    CHECK(!gate::FixedOpen(25, t));
  }
  bool count_all = true;
  for (size_t c = 0; c < 256; ++c) count_all = count_all && gate::FixedCount(uint8_t(c), s, m) == ExpectCount(c);
  CHECK(count_all);
  CHECK(gate::FixedCount(0x10, s, m) == 1 && gate::FixedCount(kNotInGridMax0, s, m) == 0 &&
        gate::FixedCount(kNotInGridMax3, s, m) == 1 && gate::FixedCount(uint8_t(m.count), s, m) == 0);
  {  // at or past count: 0 for an open character too, whatever the array holds there
    gate::RetailMax short_max = m;
    short_max.count = 4;
    CHECK(gate::FixedCount(3, s, short_max) == 9 && gate::FixedCount(4, s, short_max) == 0);
    short_max.count = 255;
    CHECK(gate::FixedCount(200, s, short_max) == 0);  // past the array: 0, no read past it
  }
  CHECK(gate::FixedOpen(9, s) && gate::FixedCount(9, s, m) == 0);  // open with a maximum of 0
}

static void FixedGrid() {
  const gate::RetailSelect s = Select();
  const std::array<uint8_t, 960> fixture = s.cells;
  std::array<uint8_t, 960> a{};
  a.fill(0xAA);
  // what both Extras options leave in a grid: an Alpha cell at 22, cell 16's byte +2 set
  std::array<uint8_t, 960> b = fixture;
  b[22 * 40] = 0x10;
  b[16 * 40 + 2] = 1;
  CHECK(gate::WriteFixedGrid(a, s) && gate::WriteFixedGrid(b, s) && a == b);
  CHECK(State(a, 0) == 3 && State(a, 16) == 3 && State(a, 21) == 3 && State(a, 22) == 3 && State(a, 23) == 1);
  CHECK(a[16 * 40 + 2] == fixture[16 * 40 + 2]);  // the image's byte, not the Extras one
  // every one of the 960 bytes: 0..35 the fixture's, then the state big-endian (cells 0..22 open or Random, 23 locked)
  bool a_all = true;
  bool b_all = true;
  for (size_t i = 0; i < 24; ++i) {
    for (size_t j = 0; j < 40; ++j) {
      const uint8_t want = j < 36 ? fixture[i * 40 + j] : uint8_t(j < 39 ? 0 : (i < 23 ? 3 : 1));
      a_all = a_all && a[i * 40 + j] == want;
      b_all = b_all && b[i * 40 + j] == want;
    }
  }
  CHECK(a_all);
  CHECK(b_all);
  std::vector<uint8_t> grid959(959, 0xAA);
  const std::vector<uint8_t> before959 = grid959;
  CHECK(!gate::WriteFixedGrid(grid959, s) && grid959 == before959);
  std::vector<uint8_t> grid961(961, 0xAA);
  const std::vector<uint8_t> before961 = grid961;
  CHECK(!gate::WriteFixedGrid(grid961, s) && grid961 == before961);
  {  // an Alpha cell inside the captured cells: closed all the same
    std::array<uint8_t, 960> g{};
    g.fill(0xAA);
    CHECK(gate::WriteFixedGrid(g, SelectWithAlphaCell()) && State(g, 22) == 1 && State(g, 21) == 3);
  }
}

static void FixedRow() {
  const gate::RetailSelect s = Select();
  const gate::RetailMax m = SelectMax();
  // raised from 0 and from 2, cut from 12: each entry is the character's OWN maximum
  std::vector<uint8_t> row(25, 0);
  row[4] = 2;
  row[0] = 12;
  gate::WriteFixedRow(row, s, m);
  CHECK(row[3] == 9 && row[4] == 7 && row[0] == 6);
  // two routes, one result: a row of zeros, of 1s and of 12s become equal
  std::vector<uint8_t> zeros(25, 0);
  std::vector<uint8_t> ones(25, 1);
  std::vector<uint8_t> twelves(25, 12);
  gate::WriteFixedRow(zeros, s, m);
  gate::WriteFixedRow(ones, s, m);
  gate::WriteFixedRow(twelves, s, m);
  CHECK(zeros == ones && ones == twelves && zeros == row);
  // any length: a 300-byte row, every entry; past a byte's range 0, not character i % 256 (character 0 counts 6)
  std::vector<uint8_t> big(300, 7);
  gate::WriteFixedRow(big, s, m);
  bool below = true;
  for (size_t i = 0; i < 256; ++i) below = below && big[i] == ExpectCount(i);
  CHECK(below);
  bool past = true;
  for (size_t i = 256; i < 300; ++i) past = past && big[i] == 0;
  CHECK(past && gate::FixedCount(0, s, m) != 0);
}

static void FixedSnapshot() {
  const gate::RetailSelect s = Select();
  const gate::RetailMax m = SelectMax();
  std::vector<uint8_t> snap(36, 0x5A);
  CHECK(gate::WriteFixedSnapshot(snap, s, m));
  CHECK(snap[0] == 0x5A && snap[1] == 0x5A);
  bool tail = true;
  for (size_t i = 27; i < 36; ++i) tail = tail && snap[i] == 0x5A;
  CHECK(tail);
  CHECK(snap[25] == 1 && snap[26] == 1);
  CHECK(snap[2 + kAlphaProfile] == 0);     // 0x10: closed, though its count is 1
  CHECK(snap[2] == 9 && snap[3] == 11);    // profile 0 and 1 are the ids 3 and 8: their own maxima
  bool entries = true;
  for (size_t i = 0; i < 23; ++i) {
    const uint8_t c = s.profile_char[i];
    entries = entries && snap[2 + i] == (ExpectOpen(c) ? kMaxima[c] : 0);
  }
  CHECK(entries);
  for (const size_t n : {size_t(35), size_t(37)}) {
    std::vector<uint8_t> other(n, 0x5A);
    CHECK(!gate::WriteFixedSnapshot(other, s, m) && other == std::vector<uint8_t>(n, 0x5A));
  }
}

// Draws from a script; past its end 22 (the Random cell: never taken). Counts every draw.
struct Script {
  std::vector<uint32_t> values;
  size_t calls = 0;
  uint32_t operator()() {
    const size_t k = calls++;
    return k < values.size() ? values[k] : 22;
  }
};

static void FixedRandom() {
  const gate::RetailSelect s = Select();
  const gate::RetailMax m = SelectMax();
  const auto pick = [&m](const gate::RetailSelect& sel, Script& script) {
    return gate::FixedRandomPick(sel, m, [&script] { return script(); });
  };
  {  // cell 22 refused, cell 4 taken, then one costume draw, masked: 1000 % 7 = 6 (unmasked 1: 2^31 % 7 = 2)
    Script d{{22, 4, 0x80000000u | 1000u}};
    const gate::FixedPick p = pick(s, d);
    CHECK(p.character == 4 && p.costume == 6);
    CHECK(d.calls == 3);  // one draw a try, one for the costume
  }
  {  // a cell draw with the top bit set: cell 3 (unmasked it would be 11); 100 % 9 = 1
    Script d{{0x80000003u, 100}};
    const gate::FixedPick p = pick(s, d);
    CHECK(p.character == 3 && p.costume == 1 && d.calls == 2);
  }
  {  // draw 23 is cell 23 (refused), not cell 0 (% 23); then 32 is cell 8 (% 23: 9); 25 % 11 = 3
    Script d{{23, 32, 25}};
    const gate::FixedPick p = pick(s, d);
    CHECK(p.character == 8 && p.costume == 3 && d.calls == 3);
  }
  {  // the id is the cell's byte 0, not the cell's number: cell 16 holds 17; 1000 % 18 = 10
    Script d{{16, 1000}};
    const gate::FixedPick p = pick(s, d);
    CHECK(p.character == 17 && p.costume == 10 && d.calls == 2);
  }
  {  // an Alpha cell is skipped (its count is 1: the open test decides)
    Script d{{22, 4, 1000}};
    const gate::FixedPick p = pick(SelectWithAlphaCell(), d);
    CHECK(p.character == 4 && p.costume == 6 && d.calls == 3);
  }
  {  // an open id whose maximum is 0 is skipped like a closed one
    Script d{{9, 4, 1000}};
    const gate::FixedPick p = pick(s, d);
    CHECK(p.character == 4 && p.costume == 6 && d.calls == 3);
  }
  {  // an open id whose maximum is 1 still takes its costume draw: one try, one costume draw
    gate::RetailMax one = SelectMax();
    one.by_character[4] = 1;
    Script d{{4, 1000}};
    const gate::FixedPick p = gate::FixedRandomPick(s, one, [&d] { return d(); });
    CHECK(p.character == 4 && p.costume == 0 && d.calls == 2);
  }
  {  // 10000 refusals: {5, 0}, and no draw after them
    Script d;
    const gate::FixedPick p = pick(s, d);
    CHECK(p.character == 5 && p.costume == 0);
    CHECK(d.calls == 10000);
  }
}

static void TagWindow() {
  std::array<uint8_t, 17> allowed{};
  for (size_t k = 0; k < 17; ++k) allowed[k] = uint8_t(k % 2);  // 0 at the even entries, the first and the last too
  allowed[3] = 2;                                               // neither 0 nor 1: never touched
  const std::array<uint8_t, 17> before = allowed;
  std::array<uint8_t, 17> all_open{};
  all_open.fill(1);
  all_open[3] = 2;
  const uint32_t opened = gate::OpenTagWindow(allowed);
  CHECK(opened == 0x15555u);
  CHECK(allowed == all_open);
  const uint32_t second = gate::OpenTagWindow(allowed);  // a second window inside the first
  CHECK(second == 0 && allowed == all_open);
  gate::CloseTagWindow(allowed, second);
  CHECK(allowed == all_open);
  gate::CloseTagWindow(allowed, opened);
  CHECK(allowed == before);
  {  // a byte changed to 2 inside the window is left alone, the others are put back
    const uint32_t again = gate::OpenTagWindow(allowed);
    allowed[8] = 2;
    gate::CloseTagWindow(allowed, again);
    std::array<uint8_t, 17> want = before;
    want[8] = 2;
    CHECK(again == 0x15555u && allowed == want);
  }
  for (const size_t n : {size_t(16), size_t(18)}) {  // not 17 entries: nothing touched
    std::vector<uint8_t> other(n, 0);
    CHECK(gate::OpenTagWindow(other) == 0 && other == std::vector<uint8_t>(n, 0));
    std::vector<uint8_t> ones(n, 1);
    gate::CloseTagWindow(ones, 0x1FFFFu);
    CHECK(ones == std::vector<uint8_t>(n, 1));
  }
  CHECK(gate::SwitchByte(true) == 0);
  CHECK(gate::SwitchByte(false) == 1);
  CHECK(gate::FixedGridFits(24));
  CHECK(!gate::FixedGridFits(18));
  CHECK(!gate::FixedGridFits(0) && !gate::FixedGridFits(25));
}

static void Digest() {  // the published FNV-1a 64 test values
  const auto digest = [](std::string_view t) {
    const std::vector<uint8_t> v(t.begin(), t.end());
    return gate::ParityDigest(v);
  };
  CHECK(digest("") == 0xcbf29ce484222325ull);
  CHECK(digest("a") == 0xaf63dc4c8601ec8cull);
  CHECK(digest("foobar") == 0x85944171f73967e8ull);
}

// ---- Task 5: room catalog rows, snapshots, RANDOM pool, shared-select slot mapping, local catalog builder ----
static std::array<uint8_t, 20> FakeHash(uint8_t seed) {
  std::array<uint8_t, 20> h{};
  for (size_t i = 0; i < h.size(); ++i) h[i] = uint8_t(seed + i * 3 + 1);
  return h;
}

static void RoomCatalogParity() {
  namespace cat = doa4::rpo::catalog;
  const gate::RetailSelect s = Select();
  const gate::RetailMax m = SelectMax();

  // Empty/null catalog matches retail unlock parity identically.
  {
    std::vector<uint8_t> r_fixed(25, 0), r_null(25, 0), r_empty(25, 0);
    gate::WriteFixedRow(r_fixed, s, m);
    gate::WriteRoomRow(r_null, s, m, nullptr);
    cat::Catalog empty;
    gate::WriteRoomRow(r_empty, s, m, &empty);
    CHECK(r_null == r_fixed && r_empty == r_fixed);

    std::vector<uint8_t> s_fixed(36, 0x5A), s_null(36, 0x5A), s_empty(36, 0x5A);
    CHECK(gate::WriteFixedSnapshot(s_fixed, s, m));
    CHECK(gate::WriteRoomSnapshot(s_null, s, m, nullptr));
    CHECK(gate::WriteRoomSnapshot(s_empty, s, m, &empty));
    CHECK(s_null == s_fixed && s_empty == s_fixed);
  }

  // Non-empty catalog: char 5 (retail max 4) gets 2 appended + 1 replaced (= 6); char 7 (retail max 10) gets 1 retail
  // addition (= 11); Alpha-152 (0x10) stays locked even if a catalog entry were present; char 24 (not open) stays 1;
  // cap at 255 checked on a high retail max.
  cat::Catalog custom;
  custom.entries.push_back({5, cat::EntryKind::kCustomReplaced, 1, 20, 1, 1, FakeHash(1), 0});
  custom.entries.push_back({5, cat::EntryKind::kCustomAppended, 4, 21, 2, 3, FakeHash(2), 0});
  custom.entries.push_back({5, cat::EntryKind::kCustomAppended, 5, 27, 1, 1, FakeHash(3), 0});
  custom.entries.push_back({7, cat::EntryKind::kRetailAddition, 10, 3, 1, 1, {}, 3});
  custom.entries.push_back({gate::kAlpha152Char, cat::EntryKind::kCustomAppended, 21, 40, 1, 1, FakeHash(4), 0});
  custom.entries.push_back({kNotInGridMax3, cat::EntryKind::kCustomAppended, 3, 41, 1, 1, FakeHash(5), 0});

  {
    std::vector<uint8_t> row(25, 0);
    gate::WriteRoomRow(row, s, m, &custom);
    CHECK(row[5] == uint8_t(kMaxima[5] + 2));  // 4 + 2 appended; replaced does not increase count
    CHECK(row[7] == uint8_t(kMaxima[7] + 1));  // 10 + 1 retail addition
    CHECK(row[0] == kMaxima[0]);               // untouched retail max
    CHECK(row[gate::kAlpha152Char] == 1);      // Alpha-152 stays locked
    CHECK(row[kNotInGridMax3] == 1);           // non-open char stays min(1, max)
  }

  // Cap at 255
  {
    gate::RetailMax high = m;
    high.by_character[5] = 254;
    std::vector<uint8_t> row(25, 0);
    gate::WriteRoomRow(row, s, high, &custom);
    CHECK(row[5] == 255);
  }

  // WriteSharedRoomRow: with peer catalog uses TotalCountFor; without peer catalog keeps max(received, RetailMax).
  {
    std::vector<uint8_t> row(25, 2);
    row[5] = 19;  // peer sent 19 in snapshot
    row[gate::kAlpha152Char] = 9;
    gate::WriteSharedRoomRow(row, s, m, nullptr);
    CHECK(row[5] == 19);                       // kept received count > RetailMax
    CHECK(row[7] == kMaxima[7]);               // raised low received count 2 -> RetailMax 10
    CHECK(row[gate::kAlpha152Char] == 1);      // Alpha-152 locked
    CHECK(row[kNotInGridMax3] == 1);

    // When peer catalog IS present, TotalCountFor wins even if snapshot had fewer or more
    row[5] = 2;
    row[7] = 50;
    gate::WriteSharedRoomRow(row, s, m, &custom);
    CHECK(row[5] == uint8_t(kMaxima[5] + 2));
    CHECK(row[7] == uint8_t(kMaxima[7] + 1));
    CHECK(row[gate::kAlpha152Char] == 1);
  }

  // WriteRoomSnapshot
  {
    std::vector<uint8_t> snap(36, 0x5A);
    CHECK(gate::WriteRoomSnapshot(snap, s, m, &custom));
    CHECK(snap[0] == 0x5A && snap[1] == 0x5A && snap[25] == 1 && snap[26] == 1);
    CHECK(snap[2 + kAlphaProfile] == 0);
    bool ok = true;
    for (size_t i = 0; i < gate::kProfileChars; ++i) {
      const uint8_t c = s.profile_char[i];
      const uint8_t want = ExpectOpen(c) ? cat::TotalCountFor(&custom, c, kMaxima[c]) : uint8_t(0);
      ok = ok && snap[2 + i] == want;
    }
    CHECK(ok);
    std::vector<uint8_t> bad(35, 0x5A);
    CHECK(!gate::WriteRoomSnapshot(bad, s, m, &custom) && bad == std::vector<uint8_t>(35, 0x5A));
  }

  // RandomPoolForRoom
  {
    CHECK(gate::RandomPoolForRoom(5, 10, m, &custom) == uint32_t(kMaxima[5] + 2));  // importer includes custom
    CHECK(gate::RandomPoolForRoom(5, 5, m, &custom) == 5);                          // count below total
    CHECK(gate::RandomPoolForRoom(5, 10, m, nullptr) == kMaxima[5]);                // non-importer stays retail
    CHECK(gate::RandomPoolForRoom(5, 0, m, &custom) == 1);                          // >= 1
    CHECK(gate::RandomPoolForRoom(200, 10, m, &custom) == 1);                       // out of bounds >= 1
    gate::RetailMax high = m;
    high.by_character[5] = 254;
    CHECK(gate::RandomPoolForRoom(5, 300, high, &custom) == 255);                   // capped at 255
  }
}

static void SharedSelectSlotMapping() {
  // Single (is_tag = false): 2 members
  CHECK(gate::SelectSlotForMember(0, 2, false, false) == 0);
  CHECK(gate::SelectSlotForMember(1, 2, false, false) == 1);
  CHECK(gate::SelectSlotForMember(0, 2, true, false) == 1);
  CHECK(gate::SelectSlotForMember(1, 2, true, false) == 0);
  CHECK(gate::MemberForSelectSlot(0, false, false, false, false) == 0);
  CHECK(gate::MemberForSelectSlot(1, false, false, false, false) == 1);
  CHECK(gate::MemberForSelectSlot(0, false, true, false, false) == 1);
  CHECK(gate::MemberForSelectSlot(1, false, true, false, false) == 0);
  CHECK(gate::MemberForSelectSlot(2, false, false, false, false) == -1);

  // 2P Tag: team0_2p=false, team1_2p=false -> partner slots share owner with lead slot
  CHECK(gate::MemberForSelectSlot(0, true, false, false, false) == 0);
  CHECK(gate::MemberForSelectSlot(1, true, false, false, false) == 1);
  CHECK(gate::MemberForSelectSlot(2, true, false, false, false) == 0);
  CHECK(gate::MemberForSelectSlot(3, true, false, false, false) == 1);
  CHECK(gate::MemberForSelectSlot(0, true, true, false, false) == 1);
  CHECK(gate::MemberForSelectSlot(1, true, true, false, false) == 0);
  CHECK(gate::MemberForSelectSlot(2, true, true, false, false) == 1);
  CHECK(gate::MemberForSelectSlot(3, true, true, false, false) == 0);

  // 3P Tag: team0_2p=true, team1_2p=false (swap=0 -> {0,2,1}; swap=1 -> {1,0,2})
  CHECK(gate::MemberForSelectSlot(0, true, false, true, false) == 0);
  CHECK(gate::MemberForSelectSlot(1, true, false, true, false) == 2);
  CHECK(gate::MemberForSelectSlot(2, true, false, true, false) == 1);
  CHECK(gate::MemberForSelectSlot(3, true, false, true, false) == 2);
  CHECK(gate::MemberForSelectSlot(0, true, true, true, false) == 1);
  CHECK(gate::MemberForSelectSlot(1, true, true, true, false) == 0);
  CHECK(gate::MemberForSelectSlot(2, true, true, true, false) == 2);
  CHECK(gate::MemberForSelectSlot(3, true, true, true, false) == 0);

  // 3P Tag: team0_2p=false, team1_2p=true (swap=0 -> {0,1,3}; swap=1 -> {1,3,0})
  CHECK(gate::MemberForSelectSlot(0, true, false, false, true) == 0);
  CHECK(gate::MemberForSelectSlot(1, true, false, false, true) == 1);
  CHECK(gate::MemberForSelectSlot(2, true, false, false, true) == 0);
  CHECK(gate::MemberForSelectSlot(3, true, false, false, true) == 2);
  CHECK(gate::MemberForSelectSlot(0, true, true, false, true) == 2);
  CHECK(gate::MemberForSelectSlot(1, true, true, false, true) == 0);
  CHECK(gate::MemberForSelectSlot(2, true, true, false, true) == 2);
  CHECK(gate::MemberForSelectSlot(3, true, true, false, true) == 1);

  // 4P Tag: team0_2p=true, team1_2p=true (swap=0 -> {0,2,1,3}; swap=1 -> {1,3,0,2})
  CHECK(gate::MemberForSelectSlot(0, true, false, true, true) == 0);
  CHECK(gate::MemberForSelectSlot(1, true, false, true, true) == 2);
  CHECK(gate::MemberForSelectSlot(2, true, false, true, true) == 1);
  CHECK(gate::MemberForSelectSlot(3, true, false, true, true) == 3);
  CHECK(gate::MemberForSelectSlot(0, true, true, true, true) == 2);
  CHECK(gate::MemberForSelectSlot(1, true, true, true, true) == 0);
  CHECK(gate::MemberForSelectSlot(2, true, true, true, true) == 3);
  CHECK(gate::MemberForSelectSlot(3, true, true, true, true) == 1);

  CHECK(gate::MemberForSelectSlot(-1, true, false, false, false) == -1);
  CHECK(gate::MemberForSelectSlot(4, true, false, false, false) == -1);
}

static void LocalCatalogBuilder() {
  namespace cat = doa4::rpo::catalog;
  const gate::RetailMax m = SelectMax();  // Helena(7)=10, Kokoro(10)=15, Christie(20)=25, Alpha(16)=21
  const std::vector<gate::LocalAppliedItem> applied = {
      {cat::kHelenaChar, 10, 30, false, 2, 3, FakeHash(10)},      // DOA2U outfit on Helena (2x3)
      {cat::kHelenaChar, 11, 36, false, 1, 1, FakeHash(11)},      // DOAX2 suit on Helena
      {cat::kKokoroChar, 15, 40, false, 1, 1, FakeHash(12)},      // colour slot on Kokoro
      {cat::kChristieChar, 25, 50, false, 4, 2, FakeHash(13)},    // DOA2U outfit on Christie
      {cat::kAlpha152Char, 1, 60, true, 1, 1, FakeHash(14)},      // Alpha-152 red: MUST be excluded
      {cat::kAlpha152Char, 21, 61, false, 1, 1, FakeHash(15)},    // Alpha-152 appended: MUST be excluded
      {5, 1, 70, true, 1, 1, FakeHash(16)},                       // replacing extra on Kasumi
  };

  // Extras OFF: appended costumes start right at RetailMax[c].
  {
    const cat::Catalog c = gate::BuildLocalCatalog(m, {false, false, false}, applied);
    CHECK(c.entries.size() == 5);
    const auto* hel_o = cat::FindByCostume(c, cat::kHelenaChar, m.by_character[cat::kHelenaChar]);
    const auto* hel_s = cat::FindByCostume(c, cat::kHelenaChar, uint8_t(m.by_character[cat::kHelenaChar] + 1));
    CHECK(hel_o != nullptr && hel_o->kind == cat::EntryKind::kCustomAppended && hel_o->first_model == 30 &&
          hel_o->underwear == 2 && hel_o->rows == 3 && hel_o->identity == FakeHash(10));
    CHECK(hel_s != nullptr && hel_s->first_model == 36 && hel_s->identity == FakeHash(11));
    const auto* kok = cat::FindByCostume(c, cat::kKokoroChar, m.by_character[cat::kKokoroChar]);
    CHECK(kok != nullptr && kok->first_model == 40 && kok->identity == FakeHash(12));
    const auto* chr = cat::FindByCostume(c, cat::kChristieChar, m.by_character[cat::kChristieChar]);
    CHECK(chr != nullptr && chr->first_model == 50 && chr->underwear == 4 && chr->rows == 2);
    const auto* kas = cat::FindByCostume(c, 5, 1);
    CHECK(kas != nullptr && kas->kind == cat::EntryKind::kCustomReplaced && kas->first_model == 70);
    // Alpha-152 excluded
    CHECK(cat::FindByModel(c, cat::kAlpha152Char, 60).entry == nullptr);
    CHECK(cat::FindByModel(c, cat::kAlpha152Char, 61).entry == nullptr);
    // Encodes & decodes cleanly
    const std::vector<uint8_t> enc = cat::Encode(c);
    CHECK(!enc.empty());
    const std::optional<cat::Catalog> dec = cat::Decode(enc);
    CHECK(dec.has_value() && *dec == c);
  }

  // Extras ON: Helena (+1), Kokoro (+2), Christie (+1) shift appended costume_index accordingly!
  {
    const cat::Catalog c = gate::BuildLocalCatalog(m, {true, true, true}, applied);
    CHECK(c.entries.size() == 9);  // 5 custom + 4 retail additions (1 Helena, 2 Kokoro, 1 Christie)
    const uint8_t h0 = m.by_character[cat::kHelenaChar];
    const auto* hel_ex = cat::FindByCostume(c, cat::kHelenaChar, h0);
    const auto* hel_o = cat::FindByCostume(c, cat::kHelenaChar, uint8_t(h0 + 1));
    const auto* hel_s = cat::FindByCostume(c, cat::kHelenaChar, uint8_t(h0 + 2));
    CHECK(hel_ex != nullptr && hel_ex->kind == cat::EntryKind::kRetailAddition && hel_ex->retail_model == 3 &&
          hel_ex->first_model == 3);
    CHECK(hel_o != nullptr && hel_o->first_model == 30 && hel_o->costume_index == uint8_t(h0 + 1));
    CHECK(hel_s != nullptr && hel_s->first_model == 36 && hel_s->costume_index == uint8_t(h0 + 2));

    const uint8_t k0 = m.by_character[cat::kKokoroChar];
    const auto* kok_ex0 = cat::FindByCostume(c, cat::kKokoroChar, k0);
    const auto* kok_ex1 = cat::FindByCostume(c, cat::kKokoroChar, uint8_t(k0 + 1));
    const auto* kok_c = cat::FindByCostume(c, cat::kKokoroChar, uint8_t(k0 + 2));
    CHECK(kok_ex0 != nullptr && kok_ex0->kind == cat::EntryKind::kRetailAddition && kok_ex0->retail_model == 8);
    CHECK(kok_ex1 != nullptr && kok_ex1->kind == cat::EntryKind::kRetailAddition && kok_ex1->retail_model == 3);
    CHECK(kok_c != nullptr && kok_c->first_model == 40 && kok_c->costume_index == uint8_t(k0 + 2));

    const uint8_t ch0 = m.by_character[cat::kChristieChar];
    const auto* chr_ex = cat::FindByCostume(c, cat::kChristieChar, ch0);
    const auto* chr_o = cat::FindByCostume(c, cat::kChristieChar, uint8_t(ch0 + 1));
    CHECK(chr_ex != nullptr && chr_ex->kind == cat::EntryKind::kRetailAddition && chr_ex->retail_model == 5);
    CHECK(chr_o != nullptr && chr_o->first_model == 50 && chr_o->costume_index == uint8_t(ch0 + 1));

    const std::vector<uint8_t> enc = cat::Encode(c);
    CHECK(!enc.empty());
    const std::optional<cat::Catalog> dec = cat::Decode(enc);
    CHECK(dec.has_value() && *dec == c);
  }

  // Leon (charId 8) DOA2U outfits propagate default_row (leo00->0, leo03->1, leo04->2, leo06->3),
  // out-of-range default_row >= rows clamps safely to 0, and non-outfit/replaced items keep 0.
  {
    const std::vector<gate::LocalAppliedItem> leon_applied = {
        {8, 1, 19, true, 1, 1, FakeHash(19), 2},    // replaced retail slot: default_row forced to 0
        {8, 10, 20, false, 1, 4, FakeHash(20), 0},  // leo00 -> none (0)
        {8, 11, 24, false, 1, 4, FakeHash(21), 1},  // leo03 -> g1 (1)
        {8, 12, 28, false, 1, 4, FakeHash(22), 2},  // leo04 -> g2 (2)
        {8, 13, 32, false, 1, 4, FakeHash(23), 3},  // leo06 -> g3 (3)
        {8, 14, 36, false, 1, 4, FakeHash(24), 4},  // invalid default_row == rows -> clamped to 0
    };
    const cat::Catalog c = gate::BuildLocalCatalog(m, {false, false, false}, leon_applied);
    CHECK(c.entries.size() == 6);
    const uint8_t l0 = m.by_character[8];
    const auto* er = cat::FindByCostume(c, 8, 1);
    const auto* e0 = cat::FindByCostume(c, 8, uint8_t(l0 + 0));
    const auto* e1 = cat::FindByCostume(c, 8, uint8_t(l0 + 1));
    const auto* e2 = cat::FindByCostume(c, 8, uint8_t(l0 + 2));
    const auto* e3 = cat::FindByCostume(c, 8, uint8_t(l0 + 3));
    const auto* e4 = cat::FindByCostume(c, 8, uint8_t(l0 + 4));
    CHECK(er != nullptr && er->kind == cat::EntryKind::kCustomReplaced && er->default_row == 0);
    CHECK(e0 != nullptr && e0->default_row == 0);
    CHECK(e1 != nullptr && e1->default_row == 1);
    CHECK(e2 != nullptr && e2->default_row == 2);
    CHECK(e3 != nullptr && e3->default_row == 3);
    CHECK(e4 != nullptr && e4->default_row == 0);
    const std::vector<uint8_t> enc = cat::Encode(c);
    CHECK(!enc.empty());
    const std::optional<cat::Catalog> dec = cat::Decode(enc);
    CHECK(dec.has_value() && *dec == c);
  }
}

// ---- Fix Round 1: RemoteCommitVariant, OwnerCanonicalModelForCostume, ResolveMatchFighters, RoomRandomPick ----
static void RemoteCommitVariantTests() {
  namespace cat = doa4::rpo::catalog;
  const gate::RetailMax m = SelectMax();  // char 5 retail_max = 4

  cat::Catalog peer_cat;
  peer_cat.entries.push_back({5, cat::EntryKind::kCustomAppended, 4, 21, 2, 3, FakeHash(20), 0});  // 6 variants (0..5)
  peer_cat.entries.push_back({5, cat::EntryKind::kCustomAppended, 130, 30, 1, 1, FakeHash(21), 0});  // >= 128 costume

  // DOA2U outfit in peer catalog: preserves/clamps against peer's U * R (6 -> 0..5).
  CHECK(gate::RemoteCommitVariant(&peer_cat, m, 4, 5, 4, 4, 0xFF) == std::optional<uint8_t>(4));
  CHECK(gate::RemoteCommitVariant(&peer_cat, m, 4, 5, 4, 99, 0xFF) == std::optional<uint8_t>(5));
  CHECK(gate::RemoteCommitVariant(&peer_cat, m, 4, 5, 4, -2, 0xFF) == std::optional<uint8_t>(0));

  // Costume >= 128 (extsb sign-extension edge): masked u8 130 matches peer entry cleanly.
  CHECK(gate::RemoteCommitVariant(&peer_cat, m, 4, 5, 130, 0, 0xFF) == std::optional<uint8_t>(0));

  // Non-DOA2U custom costume (or missing peer catalog) where sub_82525848 read var[c][costume]==0 OOB and wrote 0xFF:
  // MUST clear 0xFF -> 0 even when !peer_cat or !entry!
  CHECK(gate::RemoteCommitVariant(nullptr, m, 4, 5, 6, 0, 0xFF) == std::optional<uint8_t>(0));
  CHECK(gate::RemoteCommitVariant(&peer_cat, m, 4, 5, 6, 0, 0xFF) == std::optional<uint8_t>(0));
  CHECK(gate::RemoteCommitVariant(&peer_cat, m, 4, 5, 6, 0, 2) == std::optional<uint8_t>(0));  // costume >= retail_max

  // Pure retail costume within both retail_max and local_max with valid written_byte: untouched (nullopt).
  CHECK(!gate::RemoteCommitVariant(&peer_cat, m, 4, 5, 2, 1, 1).has_value());
  CHECK(!gate::RemoteCommitVariant(nullptr, m, 4, 5, 2, 0, 0).has_value());
  // Even on a retail index, if written_byte is 0xFF (degenerate), clear to 0.
  CHECK(gate::RemoteCommitVariant(nullptr, m, 4, 5, 2, 0, 0xFF) == std::optional<uint8_t>(0));
}

static void OwnerCanonicalModelTests() {
  namespace cat = doa4::rpo::catalog;
  const gate::RetailMax m = SelectMax();

  cat::Catalog peer_cat;
  peer_cat.entries.push_back({5, cat::EntryKind::kCustomReplaced, 1, 19, 1, 1, FakeHash(30), 0});
  peer_cat.entries.push_back({5, cat::EntryKind::kCustomAppended, 4, 21, 2, 3, FakeHash(31), 0});
  peer_cat.entries.push_back({7, cat::EntryKind::kRetailAddition, 10, 3, 1, 1, {}, 3});

  // Custom appended with DOA2U variant: owner's first_model + clamped variant (never host-local!).
  CHECK(gate::OwnerCanonicalModelForCostume(&peer_cat, m, 5, 4, 0, 2) == 21);
  CHECK(gate::OwnerCanonicalModelForCostume(&peer_cat, m, 5, 4, 4, 2) == 25);
  CHECK(gate::OwnerCanonicalModelForCostume(&peer_cat, m, 5, 4, 99, 2) == 26);  // clamped to 21 + 5
  // Custom replaced: owner's first_model.
  CHECK(gate::OwnerCanonicalModelForCostume(&peer_cat, m, 5, 1, 0, 2) == 19);
  // Extras retail addition: retail_model (3).
  CHECK(gate::OwnerCanonicalModelForCostume(&peer_cat, m, 7, 10, 0, 0) == 3);
  // Pure retail costume (no catalog entry): fallback retail model.
  CHECK(gate::OwnerCanonicalModelForCostume(&peer_cat, m, 5, 0, 0, 7) == 7);
  // Missing peer catalog: fallback model.
  CHECK(gate::OwnerCanonicalModelForCostume(nullptr, m, 5, 4, 0, 7) == 7);
}

static void MatchFighterResolutionTests() {
  namespace cat = doa4::rpo::catalog;
  constexpr uint64_t kHostXuid = 0x1001;
  constexpr uint64_t kJoinerXuid = 0x1002;
  constexpr uint64_t kSpecXuid = 0x1003;
  const auto hash_a = FakeHash(40);
  const auto hash_b = FakeHash(41);

  cat::LocalStartupFacts facts;
  for (size_t c = 0; c < cat::kCharCount; ++c) {
    facts.retail_max[c] = kMaxima[c];
    facts.retail_first_model[c] = uint8_t(c == 5 ? 2 : 0);  // Kasumi's COS 1 model = 2
    facts.image_records[c] = 16;
  }

  // Host has custom costume A at model 20 (costume 4).
  cat::Catalog host_cat;
  host_cat.entries.push_back({5, cat::EntryKind::kCustomAppended, 4, 20, 2, 2, hash_a, 0});
  const cat::LocalIndex host_idx = cat::BuildLocalIndex(host_cat, facts);

  // Joiner ALSO has custom costume A, but installed at model 35 (different local slot!), plus B at model 40.
  cat::Catalog joiner_cat;
  joiner_cat.entries.push_back({5, cat::EntryKind::kCustomAppended, 4, 35, 2, 2, hash_a, 0});
  joiner_cat.entries.push_back({13, cat::EntryKind::kCustomAppended, 16, 40, 1, 1, hash_b, 0});
  const cat::LocalIndex joiner_idx = cat::BuildLocalIndex(joiner_cat, facts);

  // Spectator has 0 custom costumes.
  cat::Catalog spec_cat;
  const cat::LocalIndex spec_idx = cat::BuildLocalIndex(spec_cat, facts);

  const auto lookup = [&](uint64_t xuid) -> std::optional<cat::Catalog> {
    if (xuid == kHostXuid) return host_cat;
    if (xuid == kJoinerXuid) return joiner_cat;
    if (xuid == kSpecXuid) return spec_cat;
    return std::nullopt;
  };

  // Case 1: Host wears custom A variant 2 (owner_model = 22); Joiner wears retail Ayane model 1.
  // Packet 23 carries owner-canonical models {22, 1} to ALL THREE peers.
  {
    const gate::MatchFighterSlot wire[2] = {
        {kHostXuid, 5, 22},
        {kJoinerXuid, 13, 1},
    };
    const gate::MatchResolution on_host = gate::ResolveMatchFighters(wire, kHostXuid, &host_idx, lookup);
    const gate::MatchResolution on_joiner = gate::ResolveMatchFighters(wire, kJoinerXuid, &joiner_idx, lookup);
    const gate::MatchResolution on_spec = gate::ResolveMatchFighters(wire, kSpecXuid, &spec_idx, lookup);

    CHECK(on_host.local_models[0] == 22 && on_host.local_models[1] == 1 && on_host.needs_custom_sync);
    CHECK(on_joiner.local_models[0] == 37 && on_joiner.local_models[1] == 1 && on_joiner.needs_custom_sync);
    CHECK(on_spec.local_models[0] == 2 && on_spec.local_models[1] == 1 && on_spec.needs_custom_sync);
  }

  // Case 2: Joiner wears custom B (model 40) that Host does NOT own; Spectator has neither.
  // Host must NOT erase Joiner's model 40 on the wire, and ALL THREE peers compute needs_custom_sync == true.
  {
    const gate::MatchFighterSlot wire[2] = {
        {kHostXuid, 5, 2},     // Host retail COS 1
        {kJoinerXuid, 13, 40}, // Joiner custom B
    };
    const gate::MatchResolution on_host = gate::ResolveMatchFighters(wire, kHostXuid, &host_idx, lookup);
    const gate::MatchResolution on_joiner = gate::ResolveMatchFighters(wire, kJoinerXuid, &joiner_idx, lookup);
    const gate::MatchResolution on_spec = gate::ResolveMatchFighters(wire, kSpecXuid, &spec_idx, lookup);

    CHECK(on_host.local_models[0] == 2 && on_host.local_models[1] == 0 && on_host.needs_custom_sync);
    CHECK(on_joiner.local_models[0] == 2 && on_joiner.local_models[1] == 40 && on_joiner.needs_custom_sync);
    CHECK(on_spec.local_models[0] == 2 && on_spec.local_models[1] == 0 && on_spec.needs_custom_sync);
  }

  // Case 3: Pure retail match -> all three peers keep retail models and needs_custom_sync == false.
  {
    const gate::MatchFighterSlot wire[2] = {
        {kHostXuid, 5, 2},
        {kJoinerXuid, 13, 1},
    };
    const gate::MatchResolution on_host = gate::ResolveMatchFighters(wire, kHostXuid, &host_idx, lookup);
    const gate::MatchResolution on_joiner = gate::ResolveMatchFighters(wire, kJoinerXuid, &joiner_idx, lookup);
    const gate::MatchResolution on_spec = gate::ResolveMatchFighters(wire, kSpecXuid, &spec_idx, lookup);

    CHECK(on_host.local_models[0] == 2 && on_host.local_models[1] == 1 && !on_host.needs_custom_sync);
    CHECK(on_joiner.local_models[0] == 2 && on_joiner.local_models[1] == 1 && !on_joiner.needs_custom_sync);
    CHECK(on_spec.local_models[0] == 2 && on_spec.local_models[1] == 1 && !on_spec.needs_custom_sync);
  }

  // Case 4: 4-fighter Tag match where slot 3 (Joiner's partner) wears custom B -> all peers agree needs_custom_sync == true.
  {
    const gate::MatchFighterSlot wire[4] = {
        {kHostXuid, 5, 2},
        {kJoinerXuid, 13, 1},
        {kHostXuid, 7, 0},
        {kJoinerXuid, 13, 40},
    };
    const gate::MatchResolution on_host = gate::ResolveMatchFighters(wire, kHostXuid, &host_idx, lookup);
    const gate::MatchResolution on_joiner = gate::ResolveMatchFighters(wire, kJoinerXuid, &joiner_idx, lookup);
    const gate::MatchResolution on_spec = gate::ResolveMatchFighters(wire, kSpecXuid, &spec_idx, lookup);

    CHECK(on_host.local_models[3] == 0 && on_host.needs_custom_sync);
    CHECK(on_joiner.local_models[3] == 40 && on_joiner.needs_custom_sync);
    CHECK(on_spec.local_models[3] == 0 && on_spec.needs_custom_sync);
  }

  // Case 5 (Fix Round 1 — Bayman charId == 24, last block in image):
  // With bounded image_records[24] populated (e.g. 2 retail models: COS 1 = model 0, COS 2 = model 1):
  // - Retail Bayman COS 1 & COS 2 resolve cleanly with is_non_retail == false and symmetric needs_custom_sync == false
  //   on owner, remote opponent, and spectator.
  // - Out-of-range Bayman custom model (>= image_records[24]) not owned by viewer falls back to COS 1 (model 0)
  //   with is_non_retail == true and symmetric needs_custom_sync == true on owner, opponent, and spectator.
  {
    cat::LocalStartupFacts bayman_facts = facts;
    bayman_facts.retail_max[24] = 2;
    bayman_facts.retail_first_model[24] = 0;
    bayman_facts.image_records[24] = 2;  // RecordCountBounded(guest, 24)

    cat::Catalog owner_cat;
    owner_cat.entries.push_back({24, cat::EntryKind::kCustomAppended, 2, 2, 1, 1, FakeHash(42), 0});
    const cat::LocalIndex owner_idx = cat::BuildLocalIndex(owner_cat, bayman_facts);
    const cat::LocalIndex viewer_idx = cat::BuildLocalIndex(cat::Catalog{}, bayman_facts);
    const auto bayman_lookup = [&](uint64_t xuid) -> std::optional<cat::Catalog> {
      if (xuid == kHostXuid) return owner_cat;
      return cat::Catalog{};
    };

    // Retail Bayman COS 1 (model 0) and COS 2 (model 1): both stay intact and needs_custom_sync == false on all peers!
    for (uint8_t retail_model : {uint8_t(0), uint8_t(1)}) {
      const gate::MatchFighterSlot wire[2] = {
          {kHostXuid, 24, retail_model},
          {kJoinerXuid, 5, 2},
      };
      const gate::MatchResolution on_owner = gate::ResolveMatchFighters(wire, kHostXuid, &owner_idx, bayman_lookup);
      const gate::MatchResolution on_opp = gate::ResolveMatchFighters(wire, kJoinerXuid, &viewer_idx, bayman_lookup);
      const gate::MatchResolution on_spec = gate::ResolveMatchFighters(wire, kSpecXuid, &viewer_idx, bayman_lookup);

      CHECK(on_owner.local_models[0] == retail_model && !on_owner.needs_custom_sync);
      CHECK(on_opp.local_models[0] == retail_model && !on_opp.needs_custom_sync);
      CHECK(on_spec.local_models[0] == retail_model && !on_spec.needs_custom_sync);
    }

    // Custom Bayman model 2 (>= image_records[24] == 2): unowned viewer/spectator get COS 1 (0) + needs_custom_sync=true.
    {
      const gate::MatchFighterSlot wire[2] = {
          {kHostXuid, 24, 2},
          {kJoinerXuid, 5, 2},
      };
      const gate::MatchResolution on_owner = gate::ResolveMatchFighters(wire, kHostXuid, &owner_idx, bayman_lookup);
      const gate::MatchResolution on_opp = gate::ResolveMatchFighters(wire, kJoinerXuid, &viewer_idx, bayman_lookup);
      const gate::MatchResolution on_spec = gate::ResolveMatchFighters(wire, kSpecXuid, &viewer_idx, bayman_lookup);

      CHECK(on_owner.local_models[0] == 2 && on_owner.needs_custom_sync);
      CHECK(on_opp.local_models[0] == 0 && on_opp.needs_custom_sync);
      CHECK(on_spec.local_models[0] == 0 && on_spec.needs_custom_sync);
    }

    // Even if peer catalog is missing/omitted, out-of-range Bayman model 5 (>= image_records[24] == 2) still clamps to
    // COS 1 (model 0) with is_non_retail == true on remote viewer.
    {
      const gate::MatchFighterSlot wire[2] = {
          {kHostXuid, 24, 5},
          {kJoinerXuid, 5, 2},
      };
      const gate::MatchResolution on_opp = gate::ResolveMatchFighters(wire, kJoinerXuid, &viewer_idx, {});
      CHECK(on_opp.local_models[0] == 0 && on_opp.needs_custom_sync);
    }
  }
}

static void TeamBattleRosterResolutionTests() {
  namespace cat = doa4::rpo::catalog;
  cat::LocalStartupFacts facts{};
  facts.retail_max.fill(8);
  facts.retail_first_model.fill(0);
  facts.image_records.fill(20);
  facts.retail_first_model[5] = 0;
  facts.retail_first_model[13] = 1;
  facts.retail_max[24] = 2;
  facts.image_records[24] = 2;

  constexpr uint64_t kHostXuid = 0x1001;
  constexpr uint64_t kJoinerXuid = 0x2002;
  constexpr uint64_t kSpecXuid = 0x3003;

  // Mismatched install orders:
  // - Host owns hash 10 on char 5 at model 21 (single), and hash 30 on char 13 at model 25 (DOA2U 2x2 = 25..28).
  // - Joiner owns hash 10 on char 5 at model 34 (different!), hash 20 on char 24 (Bayman) at model 2 (not owned by
  //   Host or Spectator), and hash 30 on char 13 at model 40 (2x2 = 40..43).
  // - Spectator owns NO custom costumes.
  cat::Catalog host_cat;
  host_cat.entries.push_back({5, cat::EntryKind::kCustomAppended, 8, 21, 1, 1, FakeHash(10), 0});
  host_cat.entries.push_back({13, cat::EntryKind::kCustomAppended, 8, 25, 2, 2, FakeHash(30), 0});

  cat::Catalog joiner_cat;
  joiner_cat.entries.push_back({5, cat::EntryKind::kCustomAppended, 8, 34, 1, 1, FakeHash(10), 0});
  joiner_cat.entries.push_back({24, cat::EntryKind::kCustomAppended, 2, 2, 1, 1, FakeHash(20), 0});
  joiner_cat.entries.push_back({13, cat::EntryKind::kCustomAppended, 8, 40, 2, 2, FakeHash(30), 0});

  const cat::LocalIndex host_idx = cat::BuildLocalIndex(host_cat, facts);
  const cat::LocalIndex joiner_idx = cat::BuildLocalIndex(joiner_cat, facts);
  const cat::LocalIndex spec_idx = cat::BuildLocalIndex(cat::Catalog{}, facts);

  const auto lookup = [&](uint64_t xuid) -> std::optional<cat::Catalog> {
    if (xuid == kHostXuid) return host_cat;
    if (xuid == kJoinerXuid) return joiner_cat;
    return cat::Catalog{};
  };

  // 3v3 Team Battle roster (pristine wire bytes in room+299):
  // Team 0 (Host):   [0] char 5 retail model 2, [1] char 5 custom model 21 (hash 10), [2] char 13 retail model 4
  // Team 1 (Joiner): [0] char 24 retail model 1, [1] char 24 custom model 2 (hash 20), [2] char 13 DOA2U model 42 (v=2)
  gate::TeamBattleRoster roster{};
  roster.team_counts = {3, 3};
  roster.slots[0][0] = {kHostXuid, 5, 2};
  roster.slots[0][1] = {kHostXuid, 5, 21};
  roster.slots[0][2] = {kHostXuid, 13, 4};
  roster.slots[1][0] = {kJoinerXuid, 24, 1};
  roster.slots[1][1] = {kJoinerXuid, 24, 2};
  roster.slots[1][2] = {kJoinerXuid, 13, 42};  // variant 2 of hash 30 -> model 27 on Host, 42 on Joiner, 1 on Spec

  // Bout 1: rem = {3, 3} -> active = {0, 0} (retail vs retail) -> needs_custom_sync == false on ALL three peers!
  // Meanwhile ALL 3x2 roster entries are translated cleanly for 0x83033A18 / 0x830AD108.
  roster.team_remaining = {3, 3};
  {
    const auto on_host = gate::ResolveTeamBattleRoster(roster, kHostXuid, &host_idx, lookup);
    const auto on_joiner = gate::ResolveTeamBattleRoster(roster, kJoinerXuid, &joiner_idx, lookup);
    const auto on_spec = gate::ResolveTeamBattleRoster(roster, kSpecXuid, &spec_idx, lookup);

    CHECK(on_host.active_index[0] == 0 && on_host.active_index[1] == 0);
    CHECK(on_joiner.active_index[0] == 0 && on_joiner.active_index[1] == 0);
    CHECK(on_spec.active_index[0] == 0 && on_spec.active_index[1] == 0);

    // Every roster slot translated onto each PC's local model:
    CHECK(on_host.local_models[0][0] == 2 && on_host.local_models[0][1] == 21 && on_host.local_models[0][2] == 4);
    CHECK(on_host.local_models[1][0] == 1 && on_host.local_models[1][1] == 0 && on_host.local_models[1][2] == 27);

    CHECK(on_joiner.local_models[0][0] == 2 && on_joiner.local_models[0][1] == 34 && on_joiner.local_models[0][2] == 4);
    CHECK(on_joiner.local_models[1][0] == 1 && on_joiner.local_models[1][1] == 2 && on_joiner.local_models[1][2] == 42);

    CHECK(on_spec.local_models[0][0] == 2 && on_spec.local_models[0][1] == 0 && on_spec.local_models[0][2] == 4);
    CHECK(on_spec.local_models[1][0] == 1 && on_spec.local_models[1][1] == 0 && on_spec.local_models[1][2] == 1);

    // Bout 1 is retail vs retail -> symmetric false on Host, Joiner, AND Spectator!
    CHECK(!on_host.needs_custom_sync);
    CHECK(!on_joiner.needs_custom_sync);
    CHECK(!on_spec.needs_custom_sync);
  }

  // Mid-match advance -> Bout 2: Team 0 loses fighter 0 -> rem = {2, 3} -> active = {1, 0} (Host custom vs Joiner retail)
  roster.team_remaining = {2, 3};
  {
    const auto on_host = gate::ResolveTeamBattleRoster(roster, kHostXuid, &host_idx, lookup);
    const auto on_joiner = gate::ResolveTeamBattleRoster(roster, kJoinerXuid, &joiner_idx, lookup);
    const auto on_spec = gate::ResolveTeamBattleRoster(roster, kSpecXuid, &spec_idx, lookup);

    CHECK(on_host.active_index[0] == 1 && on_host.active_index[1] == 0);
    CHECK(on_host.needs_custom_sync && on_joiner.needs_custom_sync && on_spec.needs_custom_sync);
  }

  // Mid-match advance -> Bout 3: Team 0 loses fighter 1 -> rem = {1, 3} -> active = {2, 0} (retail vs retail again!)
  roster.team_remaining = {1, 3};
  {
    const auto on_host = gate::ResolveTeamBattleRoster(roster, kHostXuid, &host_idx, lookup);
    const auto on_joiner = gate::ResolveTeamBattleRoster(roster, kJoinerXuid, &joiner_idx, lookup);
    const auto on_spec = gate::ResolveTeamBattleRoster(roster, kSpecXuid, &spec_idx, lookup);

    CHECK(on_host.active_index[0] == 2 && on_host.active_index[1] == 0);
    CHECK(!on_host.needs_custom_sync && !on_joiner.needs_custom_sync && !on_spec.needs_custom_sync);
  }

  // Mid-match advance -> Bout 4: Team 1 loses fighter 0 -> rem = {1, 2} -> active = {2, 1} (retail vs unowned Bayman custom)
  roster.team_remaining = {1, 2};
  {
    const auto on_host = gate::ResolveTeamBattleRoster(roster, kHostXuid, &host_idx, lookup);
    const auto on_joiner = gate::ResolveTeamBattleRoster(roster, kJoinerXuid, &joiner_idx, lookup);
    const auto on_spec = gate::ResolveTeamBattleRoster(roster, kSpecXuid, &spec_idx, lookup);

    CHECK(on_host.active_index[0] == 2 && on_host.active_index[1] == 1);
    CHECK(on_host.needs_custom_sync && on_joiner.needs_custom_sync && on_spec.needs_custom_sync);
  }

  // Mid-match advance -> Bout 5: Team 1 loses fighter 1 -> rem = {1, 1} -> active = {2, 2} (retail vs DOA2U custom)
  roster.team_remaining = {1, 1};
  {
    const auto on_host = gate::ResolveTeamBattleRoster(roster, kHostXuid, &host_idx, lookup);
    const auto on_joiner = gate::ResolveTeamBattleRoster(roster, kJoinerXuid, &joiner_idx, lookup);
    const auto on_spec = gate::ResolveTeamBattleRoster(roster, kSpecXuid, &spec_idx, lookup);

    CHECK(on_host.active_index[0] == 2 && on_host.active_index[1] == 2);
    CHECK(on_host.needs_custom_sync && on_joiner.needs_custom_sync && on_spec.needs_custom_sync);
  }

  // Pre-match uninitialized remaining ({0, 0} while teams are non-empty): defaults active to {0, 0}.
  {
    gate::TeamBattleRoster pre = roster;
    pre.slots[0][0] = {kHostXuid, 5, 21};  // custom in slot 0
    pre.team_remaining = {0, 0};
    const auto on_host = gate::ResolveTeamBattleRoster(pre, kHostXuid, &host_idx, lookup);
    const auto on_spec = gate::ResolveTeamBattleRoster(pre, kSpecXuid, &spec_idx, lookup);
    CHECK(on_host.active_index[0] == 0 && on_host.active_index[1] == 0);
    CHECK(on_host.needs_custom_sync && on_spec.needs_custom_sync);
  }

  // Eliminated team (rem = {0, 2}, team 0 out): team 0 active_index == 255, team 1 active_index == 1 (custom).
  {
    gate::TeamBattleRoster elim = roster;
    elim.team_remaining = {0, 2};
    const auto on_spec = gate::ResolveTeamBattleRoster(elim, kSpecXuid, &spec_idx, lookup);
    CHECK(on_spec.active_index[0] == 255 && on_spec.active_index[1] == 1);
    CHECK(on_spec.needs_custom_sync);
  }

  // Empty roster & oversized team_counts (> 15) clamp cleanly.
  {
    gate::TeamBattleRoster empty{};
    const auto res = gate::ResolveTeamBattleRoster(empty, kSpecXuid, &spec_idx, lookup);
    CHECK(res.active_index[0] == 255 && res.active_index[1] == 255 && !res.needs_custom_sync);

    gate::TeamBattleRoster big{};
    big.team_counts = {99, 0};
    big.team_remaining = {99, 0};
    big.slots[0][0] = {kHostXuid, 5, 21};
    const auto res_big = gate::ResolveTeamBattleRoster(big, kSpecXuid, &spec_idx, lookup);
    CHECK(res_big.active_index[0] == 0 && res_big.active_index[1] == 255);
    CHECK(res_big.local_models[0][0] == 0 && res_big.needs_custom_sync);
  }
}

static void RoomRandomPickTests() {
  namespace cat = doa4::rpo::catalog;
  const gate::RetailSelect s = Select();
  const gate::RetailMax m = SelectMax();

  // Without catalog (nullptr or empty), matches FixedRandomPick identically.
  {
    const auto run_fixed = [&](std::initializer_list<uint32_t> draws) {
      std::vector<uint32_t> q(draws);
      size_t i = 0;
      return gate::FixedRandomPick(s, m, [&] { return q[i++]; });
    };
    const auto run_room = [&](const cat::Catalog* c, std::initializer_list<uint32_t> draws) {
      std::vector<uint32_t> q(draws);
      size_t i = 0;
      return gate::RoomRandomPick(s, m, c, [&] { return q[i++]; });
    };
    const cat::Catalog empty;
    const auto f = run_fixed({5, 11});
    const auto rn = run_room(nullptr, {5, 11});
    const auto re = run_room(&empty, {5, 11});
    CHECK(rn.character == f.character && rn.costume == f.costume);
    CHECK(re.character == f.character && re.costume == f.costume);
  }

  // With custom entries for char 5 (retail_max = 4, +2 appended -> total 6): draw 5 yields costume 5 (custom!).
  cat::Catalog custom;
  custom.entries.push_back({5, cat::EntryKind::kCustomAppended, 4, 21, 1, 1, FakeHash(50), 0});
  custom.entries.push_back({5, cat::EntryKind::kCustomAppended, 5, 22, 1, 1, FakeHash(51), 0});
  custom.entries.push_back({gate::kAlpha152Char, cat::EntryKind::kCustomAppended, 21, 40, 1, 1, FakeHash(52), 0});
  {
    const uint32_t draws[] = {5, 5};  // cell 5 = char 5; 5 % 6 = 5 (custom costume!)
    size_t i = 0;
    const gate::FixedPick p = gate::RoomRandomPick(s, m, &custom, [&] { return draws[i++]; });
    CHECK(p.character == 5 && p.costume == 5 && i == 2);
  }
  // Alpha-152 cell (cell 22 in SelectWithAlphaCell) and stand-in cell 23 are skipped even with catalog entries.
  {
    const gate::RetailSelect s_alpha = SelectWithAlphaCell();
    const uint32_t draws[] = {22, 23, 5, 4};  // cell 22 = Alpha-152, cell 23 = 0xFE, cell 5 = char 5 -> 4 % 6 = 4
    size_t i = 0;
    const gate::FixedPick p = gate::RoomRandomPick(s_alpha, m, &custom, [&] { return draws[i++]; });
    CHECK(p.character == 5 && p.costume == 4 && i == 4);
  }
}

// ---- the test seam: every value back to its initial state ----
static void Reset() {
  gate::OnRoomEntered();
  gate::SetMatchCustomSync(true);
  std::array<uint8_t, 3> b = {1, 2, 3};
  gate::SetRetailMax(gate::CaptureRetailMax(b));
  gate::SetLoadFacts(gate::LoadFacts{});
  gate::SetRetailSelect(Select());
  gate::ResetForTest();
  CHECK(!gate::InRoom() && !gate::RetailOnly() && !gate::MatchCustomSync() && !gate::RetailMaxCaptured() &&
        gate::CapturedLoadFacts() == nullptr);
  CHECK(gate::CapturedRetailSelect() == nullptr);
}

// ---- Random Costume Slot +1 / ActualCountFromList invariant with WriteRoomRow & RandomPoolForRoom ----
static void RandomCostumeSlotRoomInvariant() {
  namespace cat = doa4::rpo::catalog;
  namespace rcs = doa4::random_costume_slot;
  const gate::RetailSelect s = Select();
  const gate::RetailMax m = SelectMax();  // char 5 retail_max = 4, char 16 Alpha = 2 (closed)

  cat::Catalog custom;
  custom.entries.push_back({5, cat::EntryKind::kCustomAppended, 4, 21, 1, 1, FakeHash(41), 0});
  custom.entries.push_back({5, cat::EntryKind::kCustomAppended, 5, 22, 1, 1, FakeHash(42), 0});

  std::array<uint8_t, 25> row{};
  gate::WriteRoomRow(row, s, m, &custom);
  // Simulate main select's +1 RANDOM row for open characters with actual > 0.
  for (uint8_t c = 0; c < 25; ++c) {
    if (gate::FixedOpen(c, s) && row[c] > 0) row[c] = uint8_t(rcs::ListCountWithRandom(row[c]));
  }
  CHECK(row[5] == uint8_t(kMaxima[5] + 2 + 1));  // 6 real + 1 RANDOM = 7
  CHECK(row[16] == 1);                           // Alpha-152 stays closed (not +1)
  // sub_825211D0 strips +1 via ActualCountFromList BEFORE calling RandomPoolForRoom: never includes RANDOM row.
  const uint32_t stripped = rcs::ActualCountFromList(row[5]);
  CHECK(stripped == uint32_t(kMaxima[5] + 2));
  CHECK(gate::RandomPoolForRoom(5, stripped, m, &custom) == uint32_t(kMaxima[5] + 2));

  // Saturation boundary: 254 / 255 real costumes cap list_count at 255, ActualCountFromList(255) == 254.
  gate::RetailMax high = m;
  high.by_character[5] = 254;
  gate::WriteRoomRow(row, s, high, &custom);
  const uint8_t list_255 = uint8_t(rcs::ListCountWithRandom(row[5]));
  CHECK(list_255 == 255u);
  const uint32_t pool_254 = gate::RandomPoolForRoom(5, rcs::ActualCountFromList(list_255), high, &custom);
  CHECK(pool_254 == rcs::kMaxRealCostumes);  // strictly 0..253, never 0xFE (254)
}

// ---- Mode 3 RANDOM vs missing-fighter stand-in RNG dispatch (sub_82523638) ----
static void Mode3RandomPickDispatchTests() {
  namespace cat = doa4::rpo::catalog;
  const gate::RetailSelect s = Select();
  const gate::RetailMax m = SelectMax();  // char 5 is cell 0 with retail_max = kMaxima[5]
  cat::Catalog custom;
  custom.entries.push_back({5, cat::EntryKind::kCustomAppended, kMaxima[5], 21, 1, 1, FakeHash(91), 0});
  custom.entries.push_back({5, cat::EntryKind::kCustomAppended, uint8_t(kMaxima[5] + 1), 22, 1, 1, FakeHash(92), 0});

  // Mode 3 main select RANDOM (kMode3RandomReturn == 0x82525914): must use host_draw only,
  // never guest_draw (boot-timebase scene MT sub_8276B770), and include local room catalog costumes.
  CHECK(gate::kMode3RandomReturn == 0x82525914u);
  int host_calls = 0, guest_calls = 0;
  const uint32_t host_seq[] = {5u, uint32_t(kMaxima[5] + 1)};  // cell 5 = char 5
  auto host_draw = [&]() -> uint32_t {
    const uint32_t v = host_seq[host_calls < 2 ? host_calls : 1];
    ++host_calls;
    return v;
  };
  auto guest_draw = [&]() -> uint32_t {
    ++guest_calls;
    return 1u;
  };
  const gate::FixedPick mode3 =
      gate::SelectStandInOrRandomPick(gate::kMode3RandomReturn, s, m, &custom, host_draw, guest_draw);
  CHECK(host_calls == 2 && guest_calls == 0);
  CHECK(mode3.character == 5 && mode3.costume == uint32_t(kMaxima[5] + 1));

  // Missing-fighter stand-in (lr == 0x825238A0): must use guest_draw only, never host_draw,
  // and stay retail-only (ignores local custom costumes).
  host_calls = 0;
  guest_calls = 0;
  const uint32_t guest_seq[] = {5u, uint32_t(kMaxima[5] + 1)};  // cell 5 = char 5
  auto guest_draw2 = [&]() -> uint32_t {
    const uint32_t v = guest_seq[guest_calls < 2 ? guest_calls : 1];
    ++guest_calls;
    return v;
  };
  const gate::FixedPick standin =
      gate::SelectStandInOrRandomPick(0x825238A0u, s, m, &custom, host_draw, guest_draw2);
  CHECK(host_calls == 0 && guest_calls == 2);
  CHECK(standin.character == 5 && standin.costume == uint32_t((kMaxima[5] + 1) % kMaxima[5]));
}

// ---- Dynamic per-room Alpha-152 select parity & callbacks (Review Focus #5) ----
static void Alpha152RoomParityTests() {
  namespace cat = doa4::rpo::catalog;
  const gate::RetailSelect s = Select();
  const gate::RetailMax m = SelectMax();

  // FixedOpen / FixedCount with include_alpha152
  CHECK(!gate::FixedOpen(gate::kAlpha152Char, s, false));
  CHECK(gate::FixedOpen(gate::kAlpha152Char, s, true));
  CHECK(gate::FixedCount(gate::kAlpha152Char, s, m, false) == 1);
  CHECK(gate::FixedCount(gate::kAlpha152Char, s, m, true) == kMaxima[gate::kAlpha152Char]);
  CHECK(!gate::FixedOpen(25, s, true));

  // WriteFixedGrid(..., true) writes Alpha-152 (0x10, state 3) at cell 22 and Random (0xFF, state 3) at cell 23.
  {
    std::array<uint8_t, gate::kGridBytes> grid_on{}, grid_off{};
    grid_on.fill(0xAA);
    grid_off.fill(0xAA);
    CHECK(gate::WriteFixedGrid(grid_off, s, false));
    CHECK(gate::WriteFixedGrid(grid_on, s, true));

    // Standard 23-cell grid unchanged when include_alpha152 == false.
    CHECK(grid_off[22 * 40] == gate::kRandomCellId && State(grid_off, 22) == 3);
    CHECK(grid_off[23 * 40] == 0xFE && State(grid_off, 23) == 1);

    // Alpha-152 grid: cells 0..21 identical, cell 22 = Alpha-152 state 3, cell 23 = Random state 3.
    const std::array<uint8_t, 40> want_alpha = {
        0x10, 0x01, 0x01, 0x01, 0x00, 0x06, 0x00, 0x18, 0x00, 0x06, 0x00, 0x18, 0x00, 0x06,
        0x00, 0x32, 0x00, 0x06, 0x00, 0x32, 0x00, 0x06, 0x00, 0xB9, 0x00, 0x06, 0x00, 0xB9,
        0x00, 0x06, 0x00, 0x61, 0x00, 0x06, 0x00, 0x49, 0x00, 0x00, 0x00, 0x03,
    };
    const std::array<uint8_t, 40> want_random = {
        0xFF, 0x01, 0x01, 0x01, 0x00, 0x06, 0x00, 0x11, 0x00, 0x06, 0x00, 0x11, 0x00, 0x06,
        0x00, 0x11, 0x00, 0x06, 0x00, 0x11, 0x00, 0x06, 0x00, 0xB8, 0x00, 0x06, 0x00, 0xB8,
        0x00, 0x06, 0x00, 0x3E, 0x00, 0x06, 0x00, 0x6E, 0x00, 0x00, 0x00, 0x03,
    };
    CHECK(std::equal(grid_off.begin(), grid_off.begin() + 22 * 40, grid_on.begin()));
    CHECK(std::equal(want_alpha.begin(), want_alpha.end(), grid_on.begin() + 22 * 40));
    CHECK(std::equal(want_random.begin(), want_random.end(), grid_on.begin() + 23 * 40));
    CHECK(State(grid_on, 22) == 3 && State(grid_on, 23) == 3);
  }

  // WriteRoomRow, WriteSharedRoomRow, WriteRoomSnapshot populate Alpha-152's retail costume count when true,
  // keeping custom catalog entries for Alpha-152 excluded.
  {
    cat::Catalog custom;
    custom.entries.push_back({5, cat::EntryKind::kCustomAppended, kMaxima[5], 21, 1, 1, FakeHash(61), 0});
    custom.entries.push_back({gate::kAlpha152Char, cat::EntryKind::kCustomAppended, kMaxima[gate::kAlpha152Char], 40, 1, 1,
                              FakeHash(62), 0});

    std::vector<uint8_t> row_on(25, 0), row_off(25, 0);
    gate::WriteRoomRow(row_off, s, m, &custom, false);
    gate::WriteRoomRow(row_on, s, m, &custom, true);
    CHECK(row_off[gate::kAlpha152Char] == 1);
    CHECK(row_on[gate::kAlpha152Char] == kMaxima[gate::kAlpha152Char]);  // retail max, custom excluded
    CHECK(row_on[5] == uint8_t(kMaxima[5] + 1));

    std::vector<uint8_t> shared_on(25, 2), shared_off(25, 2);
    shared_on[gate::kAlpha152Char] = 99;
    shared_off[gate::kAlpha152Char] = 99;
    gate::WriteSharedRoomRow(shared_off, s, m, &custom, false);
    gate::WriteSharedRoomRow(shared_on, s, m, &custom, true);
    CHECK(shared_off[gate::kAlpha152Char] == 1);
    CHECK(shared_on[gate::kAlpha152Char] == kMaxima[gate::kAlpha152Char]);

    std::vector<uint8_t> shared_null(25, 2);
    shared_null[gate::kAlpha152Char] = 99;
    gate::WriteSharedRoomRow(shared_null, s, m, nullptr, true);
    CHECK(shared_null[gate::kAlpha152Char] == kMaxima[gate::kAlpha152Char]);

    std::vector<uint8_t> snap_on(36, 0x5A), snap_off(36, 0x5A);
    CHECK(gate::WriteRoomSnapshot(snap_off, s, m, &custom, false));
    CHECK(gate::WriteRoomSnapshot(snap_on, s, m, &custom, true));
    CHECK(snap_off[2 + kAlphaProfile] == 0);
    CHECK(snap_on[2 + kAlphaProfile] == kMaxima[gate::kAlpha152Char]);
  }

  // SwitchByte: inside room follows room_alpha152; outside room follows offline_alpha152; 1-arg compatibility preserved.
  CHECK(gate::SwitchByte(true) == 0);
  CHECK(gate::SwitchByte(false) == 1);
  CHECK(gate::SwitchByte(true, true, false) == 1);
  CHECK(gate::SwitchByte(true, true, true) == 1);
  CHECK(gate::SwitchByte(true, false, true) == 0);
  CHECK(gate::SwitchByte(true, false, false) == 0);
  CHECK(gate::SwitchByte(false, false, false) == 0);
  CHECK(gate::SwitchByte(false, true, false) == 0);
  CHECK(gate::SwitchByte(false, false, true) == 1);
  CHECK(gate::SwitchByte(false, true, true) == 1);

  // OnRoomEntered(bool) / OnRoomLeft() / RoomAlpha152() / SetRoomAlphaCallback (Review Focus #5)
  {
    gate::ResetForTest();
    CHECK(!gate::InRoom() && !gate::RoomAlpha152());
    std::vector<std::pair<bool, bool>> events;
    gate::SetRoomAlphaCallback([&](bool in_room, bool alpha152) { events.emplace_back(in_room, alpha152); });

    gate::OnRoomEntered(true);
    CHECK(gate::InRoom() && gate::RoomAlpha152());
    CHECK(events.size() == 1 && events[0].first == true && events[0].second == true);

    gate::OnRoomLeft();
    CHECK(!gate::InRoom() && !gate::RoomAlpha152());
    CHECK(events.size() == 2 && events[1].first == false && events[1].second == false);

    gate::OnRoomEntered(false);
    CHECK(gate::InRoom() && !gate::RoomAlpha152());
    CHECK(events.size() == 3 && events[2].first == true && events[2].second == false);

    gate::OnRoomLeft();
    CHECK(!gate::InRoom() && !gate::RoomAlpha152());
    CHECK(events.size() == 4 && events[3].first == false && events[3].second == false);

    gate::ResetForTest();
    gate::OnRoomEntered(true);
    CHECK(events.size() == 4);  // callback cleared by ResetForTest
    gate::OnRoomLeft();
  }
}

int main() {
  InitialValues();  // first: before any reset
  HostDraws();      // B2: its range check is the process's first HostDraw31
  RoomFlag();
  Capture();
  Clamp();
  Row();
  Pool();
  Redirect();
  Lookup();
  SelectCapture();
  FixedRules();
  FixedGrid();
  FixedRow();
  FixedSnapshot();
  FixedRandom();
  TagWindow();
  Digest();
  RoomCatalogParity();
  SharedSelectSlotMapping();
  LocalCatalogBuilder();
  RemoteCommitVariantTests();
  OwnerCanonicalModelTests();
  MatchFighterResolutionTests();
  TeamBattleRosterResolutionTests();
  RoomRandomPickTests();
  RandomCostumeSlotRoomInvariant();
  Mode3RandomPickDispatchTests();
  Alpha152RoomParityTests();
  Reset();
  gate::ResetForTest();
  std::printf("%s: %d checks, %d failures\n", g_failures ? "FAILED" : "PASSED", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
