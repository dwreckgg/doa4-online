// Host test of the in-room quick "Change Character" picker pure logic (src/doa4_quick_picker.h/.cpp, Task 6):
// costume count parity + custom catalogs (> 17, capped at 255, Alpha-152 excluded), uniform 23-character RANDOM with
// custom costumes, DOA2U second-list & underwear button state machine, Reset, DrawerWindow scroll preservation, pad
// direction decoding, and single-slot COS. 11+ / STYLE label formatting. Synthetic fixtures only (no game data).
// Prints "PASSED: N checks, 0 failures" (or FAILED) as its last line.

#include "../../src/doa4_quick_picker.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

namespace qp = doa4::quick_picker;
namespace gate = doa4::rpo::gate;
namespace cat = doa4::rpo::catalog;
namespace sel = doa4::doa2u_select;
namespace sw = doa4::select_window;

namespace {

void Group(const char* name) {
  std::printf("group %s\n", name);
  std::fflush(stdout);
}

// Synthetic retail select fixture matching DOA4's 23 open retail characters (0..23 excluding Alpha-152 0x10) in cells
// 0..22, with cell 23 (`stand_in`) holding either Alpha-152 (0x10) or RANDOM (0xFF).
struct Fixture {
  gate::RetailSelect select{};
  gate::RetailMax max{};
};

Fixture MakeRetailFixture(uint8_t stand_in_id = gate::kAlpha152Char) {
  Fixture f{};
  std::array<uint8_t, 23 * gate::kCellBytes> cells23{};
  std::array<uint8_t, gate::kCellBytes> stand_in{};
  std::array<uint8_t, gate::kProfileChars> profile_char{};

  // 23 distinct open characters (0..15, 17..23, skipping 16 = Alpha-152) in cells 0..22; stand_in in cell 23.
  uint8_t open_idx = 0;
  for (uint8_t c = 0; c < 24; ++c) {
    if (c == gate::kAlpha152Char) continue;
    cells23[size_t(open_idx) * gate::kCellBytes] = c;
    profile_char[open_idx] = c;
    ++open_idx;
  }
  stand_in[0] = stand_in_id;

  auto captured_sel = gate::CaptureRetailSelect(cells23, stand_in, profile_char);
  CHECK(captured_sel.has_value());
  f.select = *captured_sel;

  std::array<uint8_t, 25> kmax{};
  for (size_t c = 0; c < 25; ++c) kmax[c] = uint8_t(4 + (c % 5));  // 4..8 retail costumes each
  kmax[gate::kAlpha152Char] = 1;
  kmax[24] = 3;  // non-open extra charId
  auto captured_max = gate::CaptureRetailMax(kmax);
  CHECK(captured_max.has_value());
  f.max = *captured_max;
  return f;
}

cat::CatalogEntry MakeAppended(uint8_t ch, uint8_t cos_idx, uint8_t first_model, uint8_t U = 1, uint8_t R = 1) {
  cat::CatalogEntry e{};
  e.character = ch;
  e.kind = cat::EntryKind::kCustomAppended;
  e.costume_index = cos_idx;
  e.first_model = first_model;
  e.underwear = U;
  e.rows = R;
  e.identity[0] = ch;
  e.identity[1] = cos_idx;
  return e;
}

cat::CatalogEntry MakeReplaced(uint8_t ch, uint8_t cos_idx, uint8_t first_model) {
  cat::CatalogEntry e = MakeAppended(ch, cos_idx, first_model);
  e.kind = cat::EntryKind::kCustomReplaced;
  return e;
}

void TestCostumeCountFor() {
  Group("costume_count_for");
  const Fixture f = MakeRetailFixture();

  // Null and empty catalog match retail maxima for open characters.
  const cat::Catalog empty{};
  CHECK(qp::CostumeCountFor(5, f.select, f.max, nullptr) == f.max.by_character[5]);
  CHECK(qp::CostumeCountFor(5, f.select, f.max, &empty) == f.max.by_character[5]);

  // Custom entries past 17 increase count; replacing entries do NOT inflate count.
  cat::Catalog custom{};
  const uint8_t retail5 = f.max.by_character[5];  // 4
  custom.entries.push_back(MakeReplaced(5, 0, 50));
  for (uint8_t i = 0; i < 20; ++i) {
    custom.entries.push_back(MakeAppended(5, uint8_t(retail5 + i), uint8_t(60 + i)));
  }
  CHECK(qp::CostumeCountFor(5, f.select, f.max, &custom) == uint32_t(retail5 + 20));  // 24 > 17

  // Cap at 255 even with 254 appended entries.
  cat::Catalog huge{};
  for (uint8_t i = 0; i < 254; ++i) {
    huge.entries.push_back(MakeAppended(1, i, i));
  }
  CHECK(qp::CostumeCountFor(1, f.select, f.max, &huge) == 255u);

  // Non-open characters (Alpha-152, unlisted 24, out-of-range 30) ignore custom catalog and clamp to min(1, max) >= 1.
  cat::Catalog alpha_cat{};
  alpha_cat.entries.push_back(MakeAppended(gate::kAlpha152Char, 1, 10));
  alpha_cat.entries.push_back(MakeAppended(gate::kAlpha152Char, 2, 11));
  alpha_cat.entries.push_back(MakeAppended(24, 3, 12));
  CHECK(qp::CostumeCountFor(gate::kAlpha152Char, f.select, f.max, &alpha_cat) == 1u);
  CHECK(qp::CostumeCountFor(24, f.select, f.max, &alpha_cat) == 1u);
  CHECK(qp::CostumeCountFor(30, f.select, f.max, &alpha_cat) == 1u);

  // Open character with retail_max == 0 still returns at least 1 (never 0 -> divide-by-zero safe).
  Fixture zero_max = f;
  zero_max.max.by_character[0] = 0;
  CHECK(qp::CostumeCountFor(0, zero_max.select, zero_max.max, nullptr) == 1u);
}

void TestRollRandomPick() {
  Group("roll_random_pick");
  const Fixture f = MakeRetailFixture();

  // Add 18 custom costumes to character 5 (Kasumi: retail 4 -> total 22).
  cat::Catalog custom{};
  const uint8_t retail5 = f.max.by_character[5];
  for (uint8_t i = 0; i < 18; ++i) {
    custom.entries.push_back(MakeAppended(5, uint8_t(retail5 + i), uint8_t(40 + i)));
  }

  // Sweep character draws 0..22 with fixed costume draw 0 -> hits all 23 open characters exactly once, never Alpha-152.
  std::set<uint8_t> seen_chars;
  for (uint32_t c_draw = 0; c_draw < 23; ++c_draw) {
    uint32_t step = 0;
    const gate::FixedPick pick = qp::RollRandomPick(f.select, f.max, &custom, [&]() -> uint32_t {
      return step++ == 0 ? c_draw : 0u;
    });
    CHECK(pick.character != gate::kAlpha152Char);
    CHECK(pick.character != gate::kRandomCellId);
    CHECK(gate::FixedOpen(pick.character, f.select));
    seen_chars.insert(pick.character);
  }
  CHECK(seen_chars.size() == 23u);
  CHECK(seen_chars.count(gate::kAlpha152Char) == 0u);

  // Sweep costume draws 0..21 for character 5 -> hits every costume 0..21 including custom costumes past retail & 17.
  // Character 5 is at open index 5 (since 0..4 precede it, Alpha-152 is 16).
  std::set<uint32_t> seen_costumes;
  for (uint32_t cos_draw = 0; cos_draw < 22; ++cos_draw) {
    uint32_t step = 0;
    const gate::FixedPick pick = qp::RollRandomPick(f.select, f.max, &custom, [&]() -> uint32_t {
      return step++ == 0 ? 5u : cos_draw;
    });
    CHECK(pick.character == 5);
    seen_costumes.insert(pick.costume);
  }
  CHECK(seen_costumes.size() == 22u);
  CHECK(seen_costumes.count(0u) == 1u);
  CHECK(seen_costumes.count(17u) == 1u);
  CHECK(seen_costumes.count(21u) == 1u);

  // Without catalog, costume draw wraps at retail max (4) for character 5.
  {
    uint32_t step = 0;
    const gate::FixedPick pick = qp::RollRandomPick(f.select, f.max, nullptr, [&]() -> uint32_t {
      return step++ == 0 ? 5u : 19u;
    });
    CHECK(pick.character == 5);
    CHECK(pick.costume == (19u % retail5));
  }

  // Fixture with stand_in[0] == gate::kRandomCellId (0xFF): RANDOM cell is not open, CostumeCountFor(0xFF) stays at
  // the safe floor of 1, and all 23 open retail characters remain uniformly selectable.
  {
    const Fixture f_rand = MakeRetailFixture(gate::kRandomCellId);
    CHECK(!gate::FixedOpen(gate::kRandomCellId, f_rand.select));
    CHECK(qp::CostumeCountFor(gate::kRandomCellId, f_rand.select, f_rand.max, &custom) == 1u);
    std::set<uint8_t> seen_rand_chars;
    for (uint32_t char_draw = 0; char_draw < 23; ++char_draw) {
      uint32_t step = 0;
      const gate::FixedPick pick = qp::RollRandomPick(f_rand.select, f_rand.max, &custom, [&]() -> uint32_t {
        return step++ == 0 ? char_draw : 0u;
      });
      CHECK(pick.character != gate::kRandomCellId);
      CHECK(pick.character != gate::kAlpha152Char);
      CHECK(gate::FixedOpen(pick.character, f_rand.select));
      seen_rand_chars.insert(pick.character);
    }
    CHECK(seen_rand_chars.size() == 23u);
  }

  // Degenerate fixture with no open characters returns {5, 0} without drawing.
  {
    gate::RetailSelect empty_sel{};
    for (size_t i = 0; i < gate::kGridCells; ++i) {
      empty_sel.cells[i * gate::kCellBytes] = gate::kAlpha152Char;
    }
    int draws = 0;
    const gate::FixedPick pick = qp::RollRandomPick(empty_sel, f.max, nullptr, [&]() -> uint32_t {
      ++draws;
      return 0;
    });
    CHECK(pick.character == 5);
    CHECK(pick.costume == 0u);
    CHECK(draws == 0);
  }
}

void TestDoa2uSecondList() {
  Group("doa2u_r_gt_1");
  qp::State st{};
  const sel::Dims dims{3, 4};  // U = 3, R = 4

  // Direction-first order: when direction_step() is true, do NOT open list; call original().
  {
    int orig = 0, open_cb = 0;
    const sel::SelectStep step = qp::HandleCostumeInput(
        st, 5, 12, &dims, sel::kA, [] { return true; }, [&] { ++orig; }, [&] { ++open_cb; });
    CHECK(step == sel::SelectStep::kOriginal);
    CHECK(orig == 1);
    CHECK(open_cb == 0);
    CHECK(!st.doa2u.open);
  }

  // Pressing X (underwear 1) with no direction opens the second list at cursor 0.
  {
    int orig = 0, open_cb = 0;
    const sel::SelectStep step = qp::HandleCostumeInput(
        st, 5, 12, &dims, sel::kX, [] { return false; }, [&] { ++orig; }, [&] { ++open_cb; });
    CHECK(step == sel::SelectStep::kOpened);
    CHECK(orig == 0);
    CHECK(open_cb == 1);
    CHECK(st.doa2u.open);
    CHECK(st.doa2u.cursor == 0);
    CHECK(st.doa2u.underwear == 1);
    CHECK(st.doa2u.costume == 12);
  }

  // While open, HandleCostumeInput returns kConsumed without calling any callback.
  {
    int dir = 0, orig = 0, open_cb = 0;
    const sel::SelectStep step = qp::HandleCostumeInput(
        st, 5, 12, &dims, sel::kA,
        [&] {
          ++dir;
          return false;
        },
        [&] { ++orig; }, [&] { ++open_cb; });
    CHECK(step == sel::SelectStep::kConsumed);
    CHECK(dir == 0 && orig == 0 && open_cb == 0);
  }

  // Scroll up (-1) wraps 0 -> 3; scroll down (+1) wraps 3 -> 0; scroll down (+1) -> 1 -> 2.
  {
    std::vector<uint32_t> sounds;
    int previews = 0, commits = 0;
    auto on_sound = [&](uint32_t id) { sounds.push_back(id); };
    auto on_preview = [&] { ++previews; };
    auto on_commit = [&](int) { ++commits; };

    CHECK(qp::HandleOpenListInput(st, -1, 0, &dims, on_sound, on_preview, on_commit) == sel::ListStep::kMoved);
    CHECK(st.doa2u.cursor == 3);
    CHECK(qp::HandleOpenListInput(st, +1, 0, &dims, on_sound, on_preview, on_commit) == sel::ListStep::kMoved);
    CHECK(st.doa2u.cursor == 0);
    CHECK(qp::HandleOpenListInput(st, +1, 0, &dims, on_sound, on_preview, on_commit) == sel::ListStep::kMoved);
    CHECK(st.doa2u.cursor == 1);
    CHECK(qp::HandleOpenListInput(st, +1, 0, &dims, on_sound, on_preview, on_commit) == sel::ListStep::kMoved);
    CHECK(st.doa2u.cursor == 2);
    CHECK(sounds.size() == 4u);
    CHECK(sounds[0] == sel::kMoveSound);
    CHECK(previews == 4);
    CHECK(commits == 0);
  }

  // B / Back closes back to costume list without losing costume cursor.
  {
    std::vector<uint32_t> sounds;
    int previews = 0;
    const sel::ListStep ls = qp::HandleOpenListInput(
        st, 0, sel::kBack, &dims, [&](uint32_t id) { sounds.push_back(id); }, [&] { ++previews; }, [&](int) {});
    CHECK(ls == sel::ListStep::kClosed);
    CHECK(!st.doa2u.open);
    CHECK(st.doa2u.costume == 12);
    CHECK(sounds.size() == 1u && sounds[0] == sel::kCloseSound);
    CHECK(previews == 1);
  }

  // Re-open with Start (button index 3 >= U=3 -> underwear wraps to 0!), move to cursor 2, commit with A.
  {
    const sel::SelectStep step = qp::HandleCostumeInput(
        st, 5, 12, &dims, sel::kStart, [] { return false; }, [] {}, [] {});
    CHECK(step == sel::SelectStep::kOpened);
    CHECK(st.doa2u.open);
    CHECK(st.doa2u.underwear == 0);

    CHECK(qp::HandleOpenListInput(st, +1, 0, &dims, [](uint32_t) {}, [] {}, [](int) {}) == sel::ListStep::kMoved);
    CHECK(qp::HandleOpenListInput(st, +1, 0, &dims, [](uint32_t) {}, [] {}, [](int) {}) == sel::ListStep::kMoved);
    CHECK(st.doa2u.cursor == 2);

    int committed_variant = -1;
    std::vector<uint32_t> sounds;
    const sel::ListStep ls = qp::HandleOpenListInput(
        st, 0, sel::kA, &dims, [&](uint32_t id) { sounds.push_back(id); }, [] {},
        [&](int v) { committed_variant = v; });
    CHECK(ls == sel::ListStep::kCommitted);
    CHECK(committed_variant == sel::Fold(2, 0, 3));  // 6
    CHECK(sounds.size() == 1u && sounds[0] == sel::kConfirmSound);
    CHECK(st.from_open_list);

    // ResolveCommitVariant keeps folded variant and clears open + from_open_list.
    const int resolved = qp::ResolveCommitVariant(st, committed_variant, &dims, true);
    CHECK(resolved == 6);
    CHECK(!st.doa2u.open);
    CHECK(!st.from_open_list);
  }

  // Also test non-zero underwear fold (Y -> underwear 2, cursor 3, U = 3 -> 3*3 + 2 = 11).
  {
    CHECK(qp::HandleCostumeInput(st, 5, 12, &dims, sel::kY, [] { return false; }, [] {}, [] {}) ==
          sel::SelectStep::kOpened);
    CHECK(st.doa2u.underwear == 2);
    CHECK(qp::HandleOpenListInput(st, -1, 0, &dims, [](uint32_t) {}, [] {}, [](int) {}) == sel::ListStep::kMoved);
    CHECK(st.doa2u.cursor == 3);
    int committed_variant = -1;
    CHECK(qp::HandleOpenListInput(st, 0, sel::kA, &dims, [](uint32_t) {}, [] {},
                                  [&](int v) { committed_variant = v; }) == sel::ListStep::kCommitted);
    CHECK(committed_variant == sel::Fold(3, 2, 3));  // 11
    CHECK(qp::ResolveCommitVariant(st, committed_variant, &dims, true) == 11);
    CHECK(!st.doa2u.open);
  }
}

void TestDoa2uUnderwearOnly() {
  Group("doa2u_r_eq_1_u_gt_1");
  qp::State st{};
  const sel::Dims dims{3, 1};  // U = 3, R = 1

  // Does NOT open second list; calls original().
  int orig = 0, open_cb = 0;
  const sel::SelectStep step = qp::HandleCostumeInput(
      st, 5, 14, &dims, sel::kY, [] { return false; }, [&] { ++orig; }, [&] { ++open_cb; });
  CHECK(step == sel::SelectStep::kOriginal);
  CHECK(orig == 1 && open_cb == 0);
  CHECK(!st.doa2u.open);

  // Maps A=0 -> 0, X=1 -> 1, Y=2 -> 2, Start=3 (>= U=3) -> 0; Lei Fang Y+held (4..9) -> Y(2) -> 2.
  CHECK(qp::ResolveCommitVariant(st, 0, &dims, false) == 0);
  CHECK(qp::ResolveCommitVariant(st, 1, &dims, false) == 1);
  CHECK(qp::ResolveCommitVariant(st, 2, &dims, false) == 2);
  CHECK(qp::ResolveCommitVariant(st, 3, &dims, false) == 0);
  CHECK(qp::ResolveCommitVariant(st, 4, &dims, false) == 2);
  CHECK(qp::ResolveCommitVariant(st, 9, &dims, false) == 2);
  CHECK(qp::ResolveCommitVariant(st, -1, &dims, false) == 0);
  CHECK(qp::ResolveCommitVariant(st, 10, &dims, false) == 0);

  // U = 2: A=0 -> 0, X=1 -> 1, Y=2 (>= U=2) -> 0, Start=3 -> 0, Lei Fang 5 -> Y(2) -> 0.
  const sel::Dims dims2{2, 1};
  CHECK(qp::ResolveCommitVariant(st, 0, &dims2, false) == 0);
  CHECK(qp::ResolveCommitVariant(st, 1, &dims2, false) == 1);
  CHECK(qp::ResolveCommitVariant(st, 2, &dims2, false) == 0);
  CHECK(qp::ResolveCommitVariant(st, 3, &dims2, false) == 0);
  CHECK(qp::ResolveCommitVariant(st, 5, &dims2, false) == 0);
}

void TestRetailPassthrough() {
  Group("retail_passthrough");
  qp::State st{};

  // nullptr dims passes through unchanged (including Lei Fang variant 7).
  int orig = 0;
  CHECK(qp::HandleCostumeInput(st, 12, 3, nullptr, sel::kY, [] { return false; }, [&] { ++orig; }, [] {}) ==
        sel::SelectStep::kOriginal);
  CHECK(orig == 1);
  CHECK(qp::ResolveCommitVariant(st, 7, nullptr, false) == 7);
  CHECK(qp::ResolveCommitVariant(st, 2, nullptr, false) == 2);

  // 1x1 dims also passes through unchanged.
  const sel::Dims one{1, 1};
  CHECK(qp::ResolveCommitVariant(st, 3, &one, false) == 3);
}

void TestResetAndDrawerWindow() {
  Group("reset_and_drawer_window");
  qp::State st{};

  // Scroll costume list of 24 costumes down to cursor 19 -> window [7, 20).
  sw::ListView v1 = qp::DrawerWindow(st, 19, 24, nullptr);
  CHECK(!v1.row_is_list);
  CHECK(v1.first == 7u && v1.end == 20u);
  CHECK(v1.highlight == 19u);
  CHECK(st.costume_prev == 7u);

  // Open a DOA2U second list of R = 4 rows, cursor at 2 -> window shows list rows [0, 4), costume_prev stays 7!
  const sel::Dims dims{2, 4};
  st.doa2u.open = true;
  st.doa2u.cursor = 2;
  st.doa2u.costume = 19;
  sw::ListView v2 = qp::DrawerWindow(st, 19, 24, &dims);
  CHECK(v2.row_is_list);
  CHECK(v2.first == 0u && v2.end == 4u);
  CHECK(v2.highlight == 2u);
  CHECK(st.costume_prev == 7u);

  // Close the DOA2U second list -> costume window resumes at [7, 20) without jumping!
  st.doa2u.open = false;
  sw::ListView v3 = qp::DrawerWindow(st, 19, 24, &dims);
  CHECK(!v3.row_is_list);
  CHECK(v3.first == 7u && v3.end == 20u);
  CHECK(v3.highlight == 19u);

  // Reset clears everything.
  st.doa2u.open = true;
  st.doa2u.cursor = 3;
  st.doa2u.underwear = 2;
  st.doa2u.costume = 19;
  st.costume_prev = 5;
  st.list_prev = 2;
  st.from_open_list = true;
  qp::Reset(st);
  CHECK(!st.doa2u.open);
  CHECK(st.doa2u.cursor == 0);
  CHECK(st.doa2u.underwear == 0);
  CHECK(st.doa2u.costume == 0);
  CHECK(st.costume_prev == 0u);
  CHECK(st.list_prev == 0u);
  CHECK(!st.from_open_list);
}

void TestDirectionsAndLabels() {
  Group("directions_and_labels");

  // D-pad (held & 0xF0000 == 0): Left=0x4, Right=0x8, Up=0x1, Down=0x2.
  CHECK(qp::CostumeDirectionStep(0, 0x4) == -1);
  CHECK(qp::CostumeDirectionStep(0, 0x8) == +1);
  CHECK(qp::CostumeDirectionStep(0, 0x1) == 0);
  CHECK(qp::CostumeDirectionStep(0, 0x2) == 0);
  CHECK(qp::CostumeDirectionStep(0, 0) == 0);

  // Stick active (held & 0xF0000 != 0): Left=0x40000, Right=0x80000, Up=0x10000, Down=0x20000.
  CHECK(qp::CostumeDirectionStep(0x40000, 0x40000) == -1);
  CHECK(qp::CostumeDirectionStep(0x80000, 0x80000) == +1);
  CHECK(qp::CostumeDirectionStep(0x40000, 0x4) == 0);  // stick active masks D-pad bits, matching sub_825399A8

  // ListDirectionStep accepts both Left/Right and Up/Down.
  CHECK(qp::ListDirectionStep(0, 0x4) == -1);
  CHECK(qp::ListDirectionStep(0, 0x1) == -1);
  CHECK(qp::ListDirectionStep(0, 0x8) == +1);
  CHECK(qp::ListDirectionStep(0, 0x2) == +1);
  CHECK(qp::ListDirectionStep(0x10000, 0x10000) == -1);
  CHECK(qp::ListDirectionStep(0x20000, 0x20000) == +1);
  CHECK(qp::ListDirectionStep(0x40000, 0x40000) == -1);
  CHECK(qp::ListDirectionStep(0x80000, 0x80000) == +1);

  // Single-slot labels for sub_8253A160:
  qp::State st{};
  CHECK(!qp::NeedsCustomLabel(0, st, nullptr));
  CHECK(!qp::NeedsCustomLabel(9, st, nullptr));
  CHECK(qp::NeedsCustomLabel(10, st, nullptr));
  CHECK(qp::LabelText(10, st, nullptr) == "COS. 11");
  CHECK(qp::LabelText(17, st, nullptr) == "COS. 18");
  CHECK(qp::LabelText(254, st, nullptr) == "COS. 255");

  // Open DOA2U second list triggers custom label even when costume < 10.
  const sel::Dims dims{2, 4};
  st.doa2u.open = true;
  st.doa2u.cursor = 0;
  st.doa2u.costume = 8;
  CHECK(qp::NeedsCustomLabel(8, st, &dims));
  CHECK(qp::LabelText(8, st, &dims) == "STYLE 1/4");
  st.doa2u.cursor = 2;
  CHECK(qp::LabelText(8, st, &dims) == "STYLE 3/4");
}

void TestInitialCostume() {
  Group("initial_costume");

  // New character (prev_saved_char != char): starts at 0; bumps to 1 on duplicate when count > 1.
  CHECK(qp::InitialCostume(5, 1, 7, 10, [](uint32_t) { return false; }) == 0u);
  CHECK(qp::InitialCostume(5, 1, 7, 10, [](uint32_t c) { return c == 0u; }) == 1u);

  // Same character on cos 0 (raw_count <= 1 edge case): collides at 0 -> bumps to 1!
  CHECK(qp::InitialCostume(5, 5, 0, 10, [](uint32_t c) { return c == 0u; }) == 1u);
  CHECK(qp::InitialCostume(5, 5, 0, 10, [](uint32_t) { return false; }) == 0u);

  // Same character on custom costume 15 (< count 24): keeps 15 when non-colliding, bumps to 16 on collision.
  CHECK(qp::InitialCostume(5, 5, 15, 24, [](uint32_t) { return false; }) == 15u);
  CHECK(qp::InitialCostume(5, 5, 15, 24, [](uint32_t c) { return c == 15u; }) == 16u);

  // Collision on last costume wraps back to 0.
  CHECK(qp::InitialCostume(5, 5, 23, 24, [](uint32_t c) { return c == 23u; }) == 0u);

  // Out-of-range prev_saved_cos resets to 0, then bumps to 1 if 0 collides.
  CHECK(qp::InitialCostume(5, 5, 30, 24, [](uint32_t) { return false; }) == 0u);
  CHECK(qp::InitialCostume(5, 5, 30, 24, [](uint32_t c) { return c == 0u; }) == 1u);

  // count <= 1 never calls duplicate check and returns 0.
  int dup_calls = 0;
  CHECK(qp::InitialCostume(5, 5, 0, 1, [&](uint32_t) {
          ++dup_calls;
          return true;
        }) == 0u);
  CHECK(qp::InitialCostume(5, 5, 3, 0, [&](uint32_t) {
          ++dup_calls;
          return true;
        }) == 0u);
  CHECK(dup_calls == 0);
}

}  // namespace

int main() {
  TestCostumeCountFor();
  TestRollRandomPick();
  TestDoa2uSecondList();
  TestDoa2uUnderwearOnly();
  TestRetailPassthrough();
  TestResetAndDrawerWindow();
  TestDirectionsAndLabels();
  TestInitialCostume();
  if (g_failures != 0) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  return 0;
}
