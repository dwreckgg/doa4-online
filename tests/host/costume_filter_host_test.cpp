// Host test for the Costume Set Filter core module (src/doa4_costume_filter.h/.cpp)
// and scoped RANDOM costume integration (src/doa4_random_costume_slot.h/.cpp).

#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "../../src/doa4_costume_filter.h"
#include "../../src/doa4_random_costume_slot.h"

namespace {

int g_checks = 0;
int g_failures = 0;

void Check(bool cond, const char* expr, int line) {
  ++g_checks;
  if (!cond) {
    ++g_failures;
    std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
  }
}

#define CHECK(x) Check((x), #x, __LINE__)

using namespace doa4::costume_filter;
namespace rcs = doa4::random_costume_slot;

doa4::library::Entry MakeEntry(int ch, const char* source, const char* label) {
  doa4::library::Entry e;
  e.costume.character = ch;
  e.costume.source = source;
  e.costume.label = label;
  return e;
}

doa4::costumes::Applied MakeApplied(uint32_t ch, uint32_t cos, uint32_t model, bool replaced = false) {
  doa4::costumes::Applied a;
  a.character = ch;
  a.costume = cos;
  a.model = model;
  a.replaced = replaced;
  return a;
}

// One character's catalogue: `retail` DOA4 costumes, then `rows` as Apply numbers them.
struct Row {
  const char* source;
  uint32_t costume;
  bool replaced = false;
};
Catalog BuildOneCharacter(int ch, uint32_t retail, const std::vector<Row>& rows) {
  std::array<uint32_t, doa4::costumes::kCharCount> max_before{};
  max_before[size_t(ch)] = retail;
  std::vector<doa4::library::Entry> list;
  std::vector<doa4::costumes::Applied> applied;
  std::vector<size_t> applied_rows;
  for (const Row& r : rows) {
    applied_rows.push_back(list.size());
    list.push_back(MakeEntry(ch, r.source, "row"));
    applied.push_back(MakeApplied(uint32_t(ch), r.costume, 40u + uint32_t(list.size()), r.replaced));
  }
  return BuildCatalogFromApply(max_before, applied, applied_rows, list);
}

// Spartan-458: 7 of her own (0..6), eight colour slots appended (7..14).
constexpr int kSpartan = 18;  // doa4_costume_moves_model.h kSpartan
Catalog BuildSpartan() {
  std::vector<Row> rows;
  for (uint32_t c = 7; c < 15; ++c) rows.push_back({"", c});
  return BuildOneCharacter(kSpartan, 7, rows);
}

// Alpha-152: two of her own (0, 1); the red slot takes over the list entry of COS. 2 (1), ten slots appended (2..11).
constexpr int kAlpha = 16;  // doa4_costume_moves_model.h kAlpha
Catalog BuildAlpha() {
  std::vector<Row> rows{{"", 1, true}};
  for (uint32_t c = 2; c < 12; ++c) rows.push_back({"", c});
  return BuildOneCharacter(kAlpha, 2, rows);
}

Catalog BuildSampleCatalog() {
  std::array<uint32_t, doa4::costumes::kCharCount> max_before{};
  max_before[5] = 7;   // Kasumi: 7 retail DOA4 costumes (0..6)
  max_before[12] = 7;  // Lei Fang: 7 retail DOA4 costumes (0..6)
  max_before[1] = 4;   // Hayabusa: 4 retail DOA4 costumes (0..3), no imports
  max_before[2] = 5;   // 5 retail DOA4 costumes (0..4) and nothing else: one set

  std::vector<doa4::library::Entry> list;
  std::vector<doa4::costumes::Applied> applied;
  std::vector<size_t> applied_rows;

  auto add = [&](int ch, const char* src, const char* lbl, uint32_t cos, uint32_t model, bool replaced = false) {
    applied_rows.push_back(list.size());
    list.push_back(MakeEntry(ch, src, lbl));
    applied.push_back(MakeApplied(uint32_t(ch), cos, model, replaced));
  };

  // Kasumi (5): 1 colour slot (7), 2 DOA2U (8, 9), 2 DOA3 (10, 11), 3 DOAX2 (12, 13, 14)
  add(5, "", "kas_colour", 7, 40);
  add(5, "doa2u", "kas01", 8, 41);
  add(5, "doa2u", "kas02", 9, 42);
  add(5, "doa3", "kas3_01", 10, 43);
  add(5, "doa3", "kas3_02", 11, 44);
  add(5, "doax2_suits", "venus_01", 12, 45);
  add(5, "doax2_suits", "venus_02", 13, 46);
  add(5, "doax2_suits", "extra_01", 14, 47);

  // Lei Fang (12): DOA4 (0..6) + DOAX2 only (7, 8)
  add(12, "doax2_suits", "lei_suit1", 7, 50);
  add(12, "doax2_suits", "lei_suit2", 8, 51);

  // Hayabusa (1): DOA4 (0..3) + one colour slot (4)
  add(1, "", "ryu_colour", 4, 60);

  return BuildCatalogFromApply(max_before, applied, applied_rows, list);
}

void TestCategoryLabelsAndClassification() {
  CHECK(std::string(CategoryLabel(Category::kAll)) == "ALL");
  CHECK(std::string(CategoryLabel(Category::kDoa4)) == "DOA4");
  CHECK(std::string(CategoryLabel(Category::kDoa2u)) == "DOA2U");
  CHECK(std::string(CategoryLabel(Category::kDoa3)) == "DOA3");
  CHECK(std::string(CategoryLabel(Category::kDoax2)) == "DOAX2");
  CHECK(std::string(CategoryLabel(Category::kCustom)) == "CUSTOM");
  // Every set has a label of its own (a set added without one would read "ALL").
  std::set<std::string> labels;
  for (size_t i = 0; i < kCategoryCount; ++i) labels.insert(CategoryLabel(Category(uint8_t(i))));
  CHECK(kCategoryCount == size_t(Category::kCustom) + 1u);
  CHECK(labels.size() == kCategoryCount);

  CHECK(CategoryForEntry(MakeEntry(5, "", "col")) == Category::kCustom);
  CHECK(CategoryForEntry(MakeEntry(5, "doa2u", "kas01")) == Category::kDoa2u);
  CHECK(CategoryForEntry(MakeEntry(5, "doa3", "kas01")) == Category::kDoa3);
  CHECK(CategoryForEntry(MakeEntry(5, "doax2_suits", "suit")) == Category::kDoax2);
  CHECK(CategoryForEntry(MakeEntry(5, "custom", "pack")) == Category::kCustom);
  // A player's own pack whose folder name is only near one of the three: exact bytes, no prefix, no case folding.
  for (const char* folder : {"doax2", "doax2_suits2", "DOAX2_SUITS", "swimsuits", "DOA2U", "doa2u_mine", "Doa3", "doa3x", "doa4"}) {
    if (CategoryForEntry(MakeEntry(5, folder, "pack")) != Category::kCustom) std::fprintf(stderr, "  source %s:\n", folder);
    CHECK(CategoryForEntry(MakeEntry(5, folder, "pack")) == Category::kCustom);
  }
}

// The table of sources through the catalogue, as the app builds it: one character with a costume of each kind.
void TestOwnersFromApply() {
  const Catalog cat = BuildOneCharacter(5, 2, {{"", 2}, {"doa2u", 3}, {"doa3", 4}, {"doax2_suits", 5}, {"my_pack", 6}});
  CHECK(cat.OwnerOf(5, 0) == Category::kDoa4);
  CHECK(cat.OwnerOf(5, 1) == Category::kDoa4);
  CHECK(cat.OwnerOf(5, 2) == Category::kCustom);
  CHECK(cat.OwnerOf(5, 3) == Category::kDoa2u);
  CHECK(cat.OwnerOf(5, 4) == Category::kDoa3);
  CHECK(cat.OwnerOf(5, 5) == Category::kDoax2);
  CHECK(cat.OwnerOf(5, 6) == Category::kCustom);
  CHECK(cat.FilteredCostumes(5, 7, Category::kCustom) == (std::vector<uint8_t>{2, 6}));
  CHECK(cat.FilteredCostumes(5, 7, Category::kDoax2) == (std::vector<uint8_t>{5}));
}

// Whether the accessory picker may open, one row per source. The rule is 0.4.46's (ac790309), where every source but
// these three was the set DOAX2: none (a colour slot), doa2u, doa3.
void TestTakesAccessories() {
  CHECK(!TakesAccessoriesForEntry(MakeEntry(5, "", "col")));
  CHECK(!TakesAccessoriesForEntry(MakeEntry(5, "doa2u", "kas01")));
  CHECK(!TakesAccessoriesForEntry(MakeEntry(5, "doa3", "kas01")));
  CHECK(TakesAccessoriesForEntry(MakeEntry(5, "doax2_suits", "suit")));
  CHECK(TakesAccessoriesForEntry(MakeEntry(5, "my_pack", "pack")));
  CHECK(TakesAccessoriesForEntry(MakeEntry(5, "doa2u_mine", "pack")));  // exact bytes, as in 0.4.46
  CHECK(TakesAccessoriesForEntry(MakeEntry(5, "DOA3", "pack")));

  // Through the catalogue: the game's own (0, 1), then one costume of each source, a colour slot last.
  const Catalog cat =
      BuildOneCharacter(5, 2, {{"", 2}, {"doa2u", 3}, {"doa3", 4}, {"doax2_suits", 5}, {"my_pack", 6}, {"", 7}});
  CHECK(!cat.TakesAccessories(5, 0));
  CHECK(!cat.TakesAccessories(5, 1));
  CHECK(!cat.TakesAccessories(5, 2));
  CHECK(!cat.TakesAccessories(5, 3));
  CHECK(!cat.TakesAccessories(5, 4));
  CHECK(cat.TakesAccessories(5, 5));
  CHECK(cat.TakesAccessories(5, 6));
  CHECK(!cat.TakesAccessories(5, 7));
  // The own pack and the colour slot stand in one set, so the set does not tell them apart.
  CHECK(cat.OwnerOf(5, 6) == cat.OwnerOf(5, 7));
  // Out of range: a costume past the last one, a character without rows, no character.
  CHECK(!cat.TakesAccessories(5, 8));
  CHECK(!cat.TakesAccessories(6, 5));
  CHECK(!cat.TakesAccessories(-1, 5));
  CHECK(!cat.TakesAccessories(kCharCount, 5));

  // Spartan's and Alpha's colour slots never had the picker, Alpha's red in COS. 2's own list entry included.
  const Catalog sp = BuildSpartan();
  const Catalog al = BuildAlpha();
  CHECK(sp.OwnerOf(kSpartan, 14) == Category::kCustom && al.OwnerOf(kAlpha, 1) == Category::kCustom);
  for (uint32_t c = 0; c < 15; ++c) CHECK(!sp.TakesAccessories(kSpartan, c));
  for (uint32_t c = 0; c < 12; ++c) CHECK(!al.TakesAccessories(kAlpha, c));
}

void TestSpartanAndAlpha() {
  const Catalog sp = BuildSpartan();
  CHECK(sp.any_multi_category);
  CHECK(sp.AvailableCategories(kSpartan, 15) ==
        (std::vector<Category>{Category::kAll, Category::kDoa4, Category::kCustom}));
  CHECK(sp.FilteredCostumes(kSpartan, 15, Category::kDoa4) == (std::vector<uint8_t>{0, 1, 2, 3, 4, 5, 6}));
  CHECK(sp.FilteredCostumes(kSpartan, 15, Category::kCustom) == (std::vector<uint8_t>{7, 8, 9, 10, 11, 12, 13, 14}));
  CHECK(sp.FilteredListCount(kSpartan, 15, Category::kCustom, true) == 9);
  CHECK(sp.StepCategory(kSpartan, 15, Category::kAll, -1) == Category::kCustom);
  CHECK(sp.LandingCostumeForCategory(kSpartan, 15, 16, Category::kCustom, true, 0) == 7);

  const Catalog al = BuildAlpha();
  CHECK(al.any_multi_category);
  CHECK(al.AvailableCategories(kAlpha, 12) ==
        (std::vector<Category>{Category::kAll, Category::kDoa4, Category::kCustom}));
  CHECK(al.OwnerOf(kAlpha, 1) == Category::kCustom);  // the red one stands in COS. 2's own list entry
  CHECK(al.FilteredCostumes(kAlpha, 12, Category::kDoa4) == (std::vector<uint8_t>{0}));
  CHECK(al.FilteredCostumes(kAlpha, 12, Category::kCustom) == (std::vector<uint8_t>{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}));
  // Only the red one of the eleven unlocked: two sets of one costume each.
  CHECK(al.AvailableCategories(kAlpha, 2).size() == 3);
}

void TestCatalogCategoriesAndOrder() {
  const Catalog cat = BuildSampleCatalog();
  CHECK(cat.any_multi_category);

  // Kasumi: ALL -> DOA2U -> DOA3 -> DOA4 -> DOAX2 -> CUSTOM: every set there is
  CHECK(cat.HasMultipleCategories(5, 15));
  const auto k_avail = cat.AvailableCategories(5, 15);
  CHECK(k_avail.size() == 6);
  CHECK(k_avail.size() == kCategoryCount);
  CHECK(k_avail[0] == Category::kAll);
  CHECK(k_avail[1] == Category::kDoa2u);
  CHECK(k_avail[2] == Category::kDoa3);
  CHECK(k_avail[3] == Category::kDoa4);
  CHECK(k_avail[4] == Category::kDoax2);
  CHECK(k_avail.back() == Category::kCustom);

  // Lei Fang: ALL -> DOA4 -> DOAX2 (no DOA2U / DOA3)
  CHECK(cat.HasMultipleCategories(12, 9));
  const auto l_avail = cat.AvailableCategories(12, 9);
  CHECK(l_avail.size() == 3);
  CHECK(l_avail[0] == Category::kAll);
  CHECK(l_avail[1] == Category::kDoa4);
  CHECK(l_avail[2] == Category::kDoax2);

  // Hayabusa: DOA4 + one colour slot -> ALL, DOA4, CUSTOM
  CHECK(cat.HasMultipleCategories(1, 5));
  CHECK(cat.AvailableCategories(1, 5) == (std::vector<Category>{Category::kAll, Category::kDoa4, Category::kCustom}));

  // Kasumi with actual_count = 8 (only DOA4 + colour slot unlocked): two sets
  CHECK(cat.HasMultipleCategories(5, 8));
  CHECK(cat.AvailableCategories(5, 8) == (std::vector<Category>{Category::kAll, Category::kDoa4, Category::kCustom}));

  // One set only: character 2 has nothing but DOA4 costumes, and Hayabusa's slot is past an actual_count of 4.
  for (const auto& [ch, count] : {std::pair<int, uint32_t>{2, 5u}, {1, 4u}}) {
    CHECK(!cat.HasMultipleCategories(ch, count));
    CHECK(cat.AvailableCategories(ch, count) == (std::vector<Category>{Category::kAll}));
  }
  // A character whose costumes are all of one kind has none either, whatever the kind.
  CHECK(!BuildOneCharacter(3, 0, {{"", 0}, {"my_pack", 1}}).HasMultipleCategories(3, 2));
}

void TestCategorySteppingAndWrap() {
  const Catalog cat = BuildSampleCatalog();

  // Right wrap on Kasumi: ALL -> DOA2U -> DOA3 -> DOA4 -> DOAX2 -> CUSTOM -> ALL
  Category c = Category::kAll;
  c = cat.StepCategory(5, 15, c, +1); CHECK(c == Category::kDoa2u);
  c = cat.StepCategory(5, 15, c, +1); CHECK(c == Category::kDoa3);
  c = cat.StepCategory(5, 15, c, +1); CHECK(c == Category::kDoa4);
  c = cat.StepCategory(5, 15, c, +1); CHECK(c == Category::kDoax2);
  c = cat.StepCategory(5, 15, c, +1); CHECK(c == Category::kCustom);
  c = cat.StepCategory(5, 15, c, +1); CHECK(c == Category::kAll);

  // Left wrap on Kasumi: ALL -> CUSTOM -> DOAX2 -> DOA4 -> DOA3 -> DOA2U -> ALL
  c = cat.StepCategory(5, 15, c, -1); CHECK(c == Category::kCustom);
  c = cat.StepCategory(5, 15, c, -1); CHECK(c == Category::kDoax2);
  c = cat.StepCategory(5, 15, c, -1); CHECK(c == Category::kDoa4);
  c = cat.StepCategory(5, 15, c, -1); CHECK(c == Category::kDoa3);
  c = cat.StepCategory(5, 15, c, -1); CHECK(c == Category::kDoa2u);
  c = cat.StepCategory(5, 15, c, -1); CHECK(c == Category::kAll);

  // Single-category character always stays on ALL
  CHECK(cat.StepCategory(2, 5, Category::kAll, +1) == Category::kAll);
  CHECK(cat.StepCategory(2, 5, Category::kAll, -1) == Category::kAll);
}

void TestFilteredMappingAndNavigation() {
  const Catalog cat = BuildSampleCatalog();
  const uint32_t actual = 15;
  const uint32_t unfiltered_list = 16;  // 0..14 real + 15 RANDOM

  // DOA4 has 0..6 (7 costumes), CUSTOM has 7, DOA2U has 8..9 (2), DOA3 has 10..11 (2), DOAX2 has 12..14 (3)
  CHECK(cat.FilteredCostumes(5, actual, Category::kDoa4) == (std::vector<uint8_t>{0, 1, 2, 3, 4, 5, 6}));
  CHECK(cat.FilteredCostumes(5, actual, Category::kCustom) == (std::vector<uint8_t>{7}));
  CHECK(cat.FilteredCostumes(5, actual, Category::kDoa2u) == (std::vector<uint8_t>{8, 9}));
  CHECK(cat.FilteredCostumes(5, actual, Category::kDoa3) == (std::vector<uint8_t>{10, 11}));
  CHECK(cat.FilteredCostumes(5, actual, Category::kDoax2) == (std::vector<uint8_t>{12, 13, 14}));

  CHECK(cat.FilteredListCount(5, actual, Category::kDoa2u, true) == 3);   // COS. 1, COS. 2, RANDOM
  CHECK(cat.FilteredListCount(5, actual, Category::kDoa2u, false) == 2);  // COS. 1, COS. 2

  // Real <-> Filtered mapping including RANDOM row
  CHECK(cat.RealToFilteredRow(5, actual, unfiltered_list, Category::kDoa2u, true, 8) == 0);
  CHECK(cat.RealToFilteredRow(5, actual, unfiltered_list, Category::kDoa2u, true, 9) == 1);
  CHECK(cat.RealToFilteredRow(5, actual, unfiltered_list, Category::kDoa2u, true, 15) == 2);
  CHECK(cat.FilteredRowToReal(5, actual, unfiltered_list, Category::kDoa2u, true, 0) == 8);
  CHECK(cat.FilteredRowToReal(5, actual, unfiltered_list, Category::kDoa2u, true, 1) == 9);
  CHECK(cat.FilteredRowToReal(5, actual, unfiltered_list, Category::kDoa2u, true, 2) == 15);

  // LandingCostumeForCategory:
  // On COS 1 (0, DOA4) -> switch to DOA4 keeps 0; switch to DOA2U jumps to 8; switch from 8 to ALL keeps 8
  CHECK(cat.LandingCostumeForCategory(5, actual, unfiltered_list, Category::kDoa4, true, 0) == 0);
  CHECK(cat.LandingCostumeForCategory(5, actual, unfiltered_list, Category::kDoa2u, true, 0) == 8);
  CHECK(cat.LandingCostumeForCategory(5, actual, unfiltered_list, Category::kAll, true, 8) == 8);
  // On RANDOM (15) -> switch to DOAX2 jumps to 12 (first DOAX2 costume)
  CHECK(cat.LandingCostumeForCategory(5, actual, unfiltered_list, Category::kDoax2, true, 15) == 12);
  // Duplicate avoidance on landing: if 8 is taken, land on 9
  CHECK(cat.LandingCostumeForCategory(5, actual, unfiltered_list, Category::kDoa2u, true, 0,
                                      [](uint8_t c) { return c == 8; }) == 9);
  // Per-category cursor memory: returning to DOA2U restores remembered costume (9) instead of resetting to 8
  CHECK(cat.LandingCostumeForCategory(5, actual, unfiltered_list, Category::kDoa2u, true, 10, {}, 9u) == 9);
  // Remembered RANDOM cursor is restored too
  CHECK(cat.LandingCostumeForCategory(5, actual, unfiltered_list, Category::kDoa2u, true, 10, {}, 15u) == 15);
  // If remembered costume is now taken as duplicate, falls back to first non-duplicate (8)
  CHECK(cat.LandingCostumeForCategory(5, actual, unfiltered_list, Category::kDoa2u, true, 10,
                                      [](uint8_t c) { return c == 9; }, 9u) == 8);

  // Up/Down stepping inside DOA2U (8, 9, RANDOM=15):
  uint32_t cur = 8;
  cur = cat.StepFilteredCostume(5, actual, unfiltered_list, Category::kDoa2u, true, cur, +1);
  CHECK(cur == 9);
  cur = cat.StepFilteredCostume(5, actual, unfiltered_list, Category::kDoa2u, true, cur, +1);
  CHECK(cur == 15);  // RANDOM
  cur = cat.StepFilteredCostume(5, actual, unfiltered_list, Category::kDoa2u, true, cur, +1);
  CHECK(cur == 8);   // wraps back to COS. 1 of DOA2U
  cur = cat.StepFilteredCostume(5, actual, unfiltered_list, Category::kDoa2u, true, cur, -1);
  CHECK(cur == 15);  // Up wraps to RANDOM

  // Duplicate skipping while stepping inside DOAX2 (12, 13, 14, RANDOM=15), with 13 taken:
  cur = 12;
  cur = cat.StepFilteredCostume(5, actual, unfiltered_list, Category::kDoax2, true, cur, +1,
                                [](uint8_t c) { return c == 13; });
  CHECK(cur == 14);
  cur = cat.StepFilteredCostume(5, actual, unfiltered_list, Category::kDoax2, true, cur, +1,
                                [](uint8_t c) { return c == 13; });
  CHECK(cur == 15);  // RANDOM is never skipped
}

void TestPlayerResetAndCharacterSync() {
  Players players{};
  SyncCharacter(players, 0, 5);
  players[0].category = Category::kDoa2u;
  players[0].saved_cursor[size_t(Category::kDoa2u)] = 9u;
  SyncCharacter(players, 0, 5);  // same character keeps active category & saved cursors
  CHECK(players[0].category == Category::kDoa2u);
  CHECK(players[0].saved_cursor[size_t(Category::kDoa2u)] == 9u);

  SyncCharacter(players, 0, 12);  // switching characters resets to ALL & clears saved cursors
  CHECK(players[0].category == Category::kAll);
  CHECK(players[0].character == 12);
  CHECK(!players[0].saved_cursor[size_t(Category::kDoa2u)].has_value());

  // The last set has a place of its own in the per-set memory.
  CHECK(players[0].saved_cursor.size() > size_t(Category::kCustom));
  if (players[0].saved_cursor.size() > size_t(Category::kCustom)) {
    players[0].saved_cursor[size_t(Category::kCustom)] = 7u;
    SyncCharacter(players, 0, 12);
    CHECK(players[0].saved_cursor[size_t(Category::kCustom)] == 7u);
    SyncCharacter(players, 0, 5);
    CHECK(!players[0].saved_cursor[size_t(Category::kCustom)].has_value());
    SyncCharacter(players, 0, 12);
  }

  players[0].category = Category::kDoax2;
  players[0].saved_cursor[size_t(Category::kDoax2)] = 13u;
  ResetPlayer(players, 0);
  CHECK(players[0].category == Category::kAll);
  CHECK(players[0].character == -1);
  CHECK(!players[0].saved_cursor[size_t(Category::kDoax2)].has_value());
}

void TestScopedRandomCostume() {
  const Catalog cat = BuildSampleCatalog();
  const std::vector<uint8_t> doa3_pool = cat.FilteredCostumes(5, 15, Category::kDoa3);  // {10, 11}
  CHECK(doa3_pool == (std::vector<uint8_t>{10, 11}));

  uint32_t state = 0x12345u;
  auto draw31 = [&]() -> uint32_t {
    state = state * 1103515245u + 12345u;
    return (state >> 1) & 0x7FFFFFFFu;
  };

  std::set<uint8_t> seen;
  for (int i = 0; i < 64; ++i) {
    rcs::RollInput in;
    in.character = 5;
    in.actual_count = 15;
    in.retail_max = 7;
    in.underwear_button = 1;
    in.allowed_costumes = doa3_pool;
    const rcs::RollResult r = rcs::RollRandomCostumeAndVariant(
        in,
        [](uint8_t) -> rcs::CostumeMeta {
          return {rcs::PartsPolicy{rcs::PartsKind::kHairstyle, 3, 2, 0}, 1};
        },
        draw31);
    CHECK(r.costume == 10 || r.costume == 11);
    CHECK((r.variant % 2u) == 1u);  // underwear button 1 honored
    CHECK(r.variant < 6u);          // row in 0..2, u=1
    seen.insert(r.costume);
  }
  CHECK(seen.size() == 2);

  // Mirror-match avoidance stays inside allowed_costumes
  rcs::RollInput avoid_in;
  avoid_in.character = 5;
  avoid_in.actual_count = 15;
  avoid_in.retail_max = 7;
  avoid_in.avoid_costume = 10;
  avoid_in.allowed_costumes = doa3_pool;
  const rcs::RollResult r_avoid = rcs::RollRandomCostumeAndVariant(
      avoid_in, [](uint8_t) { return rcs::CostumeMeta{}; }, []() -> uint32_t { return 0; });
  CHECK(r_avoid.costume == 11);

  // ResolveCommittedRandomSlots with scoped pool on team 0 and unscoped (ALL) on team 1
  const std::vector<rcs::CommittedSlot> slots = {
      {0, 0, 5, rcs::kRandomCostumeSentinel, 0},
      {1, 0, 5, rcs::kRandomCostumeSentinel, 0},
  };
  const auto resolved = rcs::ResolveCommittedRandomSlots(
      slots,
      [&](const rcs::CommittedSlot& s) -> rcs::SlotOwnerInfo {
        rcs::SlotOwnerInfo info;
        info.actual_count = 15;
        info.retail_max = 7;
        if (s.team == 0) info.allowed_costumes = cat.FilteredCostumes(5, 15, Category::kDoax2);  // {12, 13, 14}
        return info;
      },
      draw31);
  CHECK(resolved.size() == 2);
  CHECK(resolved[0].rolled_costume >= 12 && resolved[0].rolled_costume <= 14);
  CHECK(resolved[1].rolled_costume < 15);
}

void TestRandomInsideCustom() {
  // What a player confirmed is read back by team and row; every set there is survives, a value past the last is ALL.
  ClearCommittedRandomCategories();
  CHECK(CommittedRandomCategory(1, 3) == Category::kAll);
  RecordCommittedRandomCategory(1, 3, Category::kCustom);
  CHECK(CommittedRandomCategory(1, 3) == Category::kCustom);
  CHECK(CommittedRandomCategory(0, 3) == Category::kAll);
  RecordCommittedRandomCategory(1, 3, Category(uint8_t(size_t(Category::kCustom) + 1u)));
  CHECK(CommittedRandomCategory(1, 3) == Category::kAll);
  ClearCommittedRandomCategories();

  // The draw as sub_82523120's hook makes it: the pool is the set read back above.
  uint32_t state = 0x9E3779B9u;
  auto draw31 = [&]() -> uint32_t {
    state = state * 1103515245u + 12345u;
    return (state >> 1) & 0x7FFFFFFFu;
  };
  const Catalog al = BuildAlpha();
  const std::vector<rcs::CommittedSlot> slots = {{0, 0, uint8_t(kAlpha), rcs::kRandomCostumeSentinel, 0}};
  std::set<uint8_t> seen;
  int outside = 0;
  for (int i = 0; i < 400; ++i) {
    const auto r = rcs::ResolveCommittedRandomSlots(
        slots,
        [&](const rcs::CommittedSlot&) -> rcs::SlotOwnerInfo {
          rcs::SlotOwnerInfo info;
          info.actual_count = 12;
          info.retail_max = 2;
          info.allowed_costumes = al.FilteredCostumes(kAlpha, 12, Category::kCustom);
          return info;
        },
        draw31);
    if (r.size() != 1 || r[0].rolled_costume < 1 || r[0].rolled_costume > 11) ++outside;
    if (r.size() == 1) seen.insert(uint8_t(r[0].rolled_costume));
  }
  CHECK(outside == 0);
  CHECK(seen.size() == 11);  // COS. 2, where the red one stands, among them

  // The same draw with ALL, as the hook makes it: no list of allowed costumes. COS. 1 to 12, the red one included.
  std::set<uint8_t> seen_all;
  outside = 0;
  for (int i = 0; i < 400; ++i) {
    const auto r = rcs::ResolveCommittedRandomSlots(
        slots,
        [](const rcs::CommittedSlot&) -> rcs::SlotOwnerInfo {
          rcs::SlotOwnerInfo info;
          info.actual_count = 12;
          info.retail_max = 2;
          return info;
        },
        draw31);
    if (r.size() != 1 || r[0].rolled_costume > 11) ++outside;
    if (r.size() == 1) seen_all.insert(uint8_t(r[0].rolled_costume));
  }
  CHECK(outside == 0);
  CHECK(seen_all.size() == 12);
}

void TestOverlayBadgeLayoutAndVisibility() {
  int cb_calls = 0;
  bool last_want = false;
  SetOverlayVisibilityCallback([&](bool want) {
    ++cb_calls;
    last_want = want;
  });

  // 16:9 P1 portrait box (left side) and P2 portrait box (right side)
  OverlayBadge b1{};
  b1.visible = true;
  b1.category = Category::kDoa2u;
  b1.vx = 60.0f; b1.vy = 80.0f; b1.vw = 520.0f; b1.vh = 400.0f;
  b1.fb_w = 1280.0f; b1.fb_h = 720.0f; b1.uw_scale = 1.0f;
  PublishOverlayBadge(0, b1);
  CHECK(cb_calls == 1 && last_want);

  const BadgeRect r16 = ComputeBadgeRect(b1, 0.0f, 0.0f, 1920.0f, 1080.0f);
  CHECK(r16.valid);
  // Right edge of badge must sit inside portrait right edge (580 * 1.5 = 870) and to the right of portrait center
  const float p1_left_16 = 60.0f * 1.5f;
  const float p1_right_16 = (60.0f + 520.0f) * 1.5f;
  CHECK(r16.box_x > (p1_left_16 + p1_right_16) * 0.5f);
  CHECK(r16.box_x + r16.box_w + r16.arrow_gap + r16.arrow_size <= p1_right_16 + 1.0f);

  // 21:9 ultrawide (2560x1080, uw_scale = 0.75, portrait narrowed: vx = 60*0.75 + 160 = 205, vw = 520*0.75 = 390)
  OverlayBadge b21 = b1;
  b21.vx = 60.0f * 0.75f + 160.0f;
  b21.vw = 520.0f * 0.75f;
  b21.uw_scale = 0.75f;
  const BadgeRect r21 = ComputeBadgeRect(b21, 0.0f, 0.0f, 2560.0f, 1080.0f);
  CHECK(r21.valid);
  // Same physical pixel dimensions as 1920x1080!
  CHECK(std::fabs(r21.box_w - r16.box_w) < 0.5f);
  CHECK(std::fabs(r21.box_h - r16.box_h) < 0.5f);
  CHECK(std::fabs(r21.box_x - (r16.box_x + 320.0f)) < 0.5f);

  // 32:9 ultrawide (3840x1080, uw_scale = 0.5, portrait narrowed: vx = 60*0.5 + 320 = 350, vw = 520*0.5 = 260)
  OverlayBadge b32 = b1;
  b32.vx = 60.0f * 0.5f + 320.0f;
  b32.vw = 520.0f * 0.5f;
  b32.uw_scale = 0.5f;
  const BadgeRect r32 = ComputeBadgeRect(b32, 0.0f, 0.0f, 3840.0f, 1080.0f);
  CHECK(r32.valid);
  CHECK(std::fabs(r32.box_w - r16.box_w) < 0.5f);
  CHECK(std::fabs(r32.box_x - (r16.box_x + 960.0f)) < 0.5f);

  // Hiding player 0 triggers visibility callback false
  HideOverlayBadge(0);
  CHECK(cb_calls == 2 && !last_want);
  SetOverlayVisibilityCallback(nullptr);
}

void WriteBe32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t((v >> 24) & 0xFFu);
  p[1] = uint8_t((v >> 16) & 0xFFu);
  p[2] = uint8_t((v >> 8) & 0xFFu);
  p[3] = uint8_t(v & 0xFFu);
}

uint32_t ReadBe32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

void TestSelectStructWriteAndCancelRestore() {
  const Catalog cat = BuildSampleCatalog();
  std::array<uint8_t, kSelectStructSize> s{};
  WriteBe32(s.data() + kSelectTimerOffset, 0x12345678u);
  WriteBe32(s.data() + kSelectSlotIndexOffset, 0u);
  WriteBe32(s.data() + kSelectCursorWordOffset, 0u);
  s[kSelectSlotCostumesOffset + 0u] = 0u;
  s[kSelectCharCostumesOffset + 5u] = 0u;

  // Player filters to DOA3 and lands on Kasumi's DOA3 COS. 1 (real index 10).
  WriteSelectStructCostume(s.data(), 5, 10u);
  CHECK(s[kSelectCharCostumesOffset + 5u] == 10u);
  CHECK(s[kSelectSlotCostumesOffset + 0u] == 10u);
  CHECK(ReadBe32(s.data() + kSelectCursorWordOffset) == 10u);
  CHECK(ReadBe32(s.data() + kSelectTimerOffset) == 0u);

  // Confirm increments slot_idx (0 -> 1); pressing B (sub_82525C70) decrements slot_idx (1 -> 0)
  // and copies struct[52 + slot_idx] back into struct[112 + character].
  WriteBe32(s.data() + kSelectSlotIndexOffset, 1u);
  const uint32_t cancelled_slot = ReadBe32(s.data() + kSelectSlotIndexOffset) - 1u;
  WriteBe32(s.data() + kSelectSlotIndexOffset, cancelled_slot);
  const uint8_t restored = s[kSelectSlotCostumesOffset + cancelled_slot];
  s[kSelectCharCostumesOffset + 5u] = restored;
  CHECK(restored == 10u);
  CHECK(s[kSelectCharCostumesOffset + 5u] == 10u);
  CHECK(cat.CursorBelongsToCategory(5, 15u, 16u, Category::kDoa3, true, restored));

  // Tag mode slot 1 preserves slot 0's saved costume and writes slot 1 independently.
  WriteBe32(s.data() + kSelectSlotIndexOffset, 1u);
  WriteBe32(s.data() + kSelectTimerOffset, 0x00000042u);
  WriteSelectStructCostume(s.data(), 12, 8u, /*reset_timer=*/false);
  CHECK(s[kSelectSlotCostumesOffset + 0u] == 10u);
  CHECK(s[kSelectSlotCostumesOffset + 1u] == 8u);
  CHECK(s[kSelectCharCostumesOffset + 12u] == 8u);
  CHECK(ReadBe32(s.data() + kSelectCursorWordOffset) == 8u);
  CHECK(ReadBe32(s.data() + kSelectTimerOffset) == 0x00000042u);

  // Out-of-range slot_idx (>= 15) clamps to 14, matching sub_825265E0.
  WriteBe32(s.data() + kSelectSlotIndexOffset, 19u);
  WriteSelectStructCostume(s.data(), 5, 15u);  // RANDOM cursor
  CHECK(s[kSelectSlotCostumesOffset + 14u] == 15u);
  CHECK(s[kSelectCharCostumesOffset + 5u] == 15u);
  CHECK(ReadBe32(s.data() + kSelectCursorWordOffset) == 15u);
}

void TestCursorBelongsToCategoryAndDesyncRecovery() {
  const Catalog cat = BuildSampleCatalog();
  const uint32_t actual = 15u;
  const uint32_t unfiltered = 16u;

  // ALL accepts any real costume and RANDOM (when enabled).
  CHECK(cat.CursorBelongsToCategory(5, actual, unfiltered, Category::kAll, true, 0u));
  CHECK(cat.CursorBelongsToCategory(5, actual, unfiltered, Category::kAll, true, 15u));
  CHECK(!cat.CursorBelongsToCategory(5, actual, actual, Category::kAll, false, 15u));

  // DOA3 for Kasumi owns {10, 11} plus RANDOM=15 when random_slot_enabled.
  CHECK(cat.CursorBelongsToCategory(5, actual, unfiltered, Category::kDoa3, true, 10u));
  CHECK(cat.CursorBelongsToCategory(5, actual, unfiltered, Category::kDoa3, true, 11u));
  CHECK(cat.CursorBelongsToCategory(5, actual, unfiltered, Category::kDoa3, true, 15u));
  CHECK(!cat.CursorBelongsToCategory(5, actual, actual, Category::kDoa3, false, 15u));
  CHECK(!cat.CursorBelongsToCategory(5, actual, unfiltered, Category::kDoa3, true, 0u));
  CHECK(!cat.CursorBelongsToCategory(5, actual, unfiltered, Category::kDoa3, true, 8u));
  CHECK(!cat.CursorBelongsToCategory(5, actual, unfiltered, Category::kDoa3, true, 12u));

  // Duplicate bump out of DOA3 (11 -> 12 into DOAX2 because opponent took 11):
  // CursorBelongsToCategory detects the desync and LandingCostumeForCategory recovers inside DOA3 (10).
  const uint32_t bumped = 12u;
  CHECK(!cat.CursorBelongsToCategory(5, actual, unfiltered, Category::kDoa3, true, bumped));
  const uint32_t recovered = cat.LandingCostumeForCategory(
      5, actual, unfiltered, Category::kDoa3, true, bumped, [](uint8_t c) { return c == 11u; }, 11u);
  CHECK(recovered == 10u);
  CHECK(cat.CursorBelongsToCategory(5, actual, unfiltered, Category::kDoa3, true, recovered));
}

void TestSingleCostumeRandomBlockedByOpponent() {
  // Reproduces Ein with duplicates hidden: DOA4 (0..3), DOA2U (4..6), and a SINGLE DOA3 costume (7).
  std::array<uint32_t, doa4::costumes::kCharCount> max_before{};
  max_before[18] = 4;  // Ein: 4 retail DOA4 costumes (0..3)

  std::vector<doa4::library::Entry> list;
  std::vector<doa4::costumes::Applied> applied;
  std::vector<size_t> applied_rows;
  auto add = [&](int ch, const char* src, const char* lbl, uint32_t cos, uint32_t model) {
    applied_rows.push_back(list.size());
    list.push_back(MakeEntry(ch, src, lbl));
    applied.push_back(MakeApplied(uint32_t(ch), cos, model, false));
  };
  add(18, "doa2u", "ein01", 4, 20);
  add(18, "doa2u", "ein02", 5, 21);
  add(18, "doa2u", "ein03", 6, 22);
  add(18, "doa3", "ein04", 7, 23);  // Single non-duplicated DOA3 costume

  const Catalog cat = BuildCatalogFromApply(max_before, applied, applied_rows, list);
  const uint32_t actual = 8u;
  CHECK(cat.FilteredCostumes(18, actual, Category::kDoa3) == (std::vector<uint8_t>{7u}));

  // 1) CommittedRandomClaimedCostume returns sole costume only for 1-costume sets.
  CHECK(cat.CommittedRandomClaimedCostume(18, actual, Category::kDoa3) == std::optional<uint8_t>{7u});
  CHECK(!cat.CommittedRandomClaimedCostume(18, actual, Category::kDoa2u).has_value());
  CHECK(!cat.CommittedRandomClaimedCostume(18, actual, Category::kAll).has_value());

  // 2) Nobody confirmed yet -> RANDOM is allowed on DOA3.
  const std::vector<Catalog::CommittedEntry> none{};
  CHECK(!cat.IsRandomSlotBlocked(18, actual, Category::kDoa3, none));
  CHECK(!cat.IsCostumeClaimedByCommitted(18, 7u, none));

  // 3) Opponent directly confirmed Ein's sole DOA3 costume (7) -> RANDOM on DOA3 is blocked, ALL/DOA2U still allowed.
  const std::vector<Catalog::CommittedEntry> opp_direct{{18u, 7u, Category::kAll, actual}};
  CHECK(cat.IsCostumeClaimedByCommitted(18, 7u, opp_direct));
  CHECK(!cat.IsCostumeClaimedByCommitted(18, 4u, opp_direct));
  CHECK(cat.IsRandomSlotBlocked(18, actual, Category::kDoa3, opp_direct));
  CHECK(!cat.IsRandomSlotBlocked(18, actual, Category::kDoa2u, opp_direct));
  CHECK(!cat.IsRandomSlotBlocked(18, actual, Category::kAll, opp_direct));

  // 4) Opponent confirmed RANDOM (0xFE) on DOA3 (1 costume) -> claims 7 and blocks P2's RANDOM on DOA3!
  const std::vector<Catalog::CommittedEntry> opp_doa3_random{
      {18u, rcs::kRandomCostumeSentinel, Category::kDoa3, actual}};
  CHECK(cat.IsCostumeClaimedByCommitted(18, 7u, opp_doa3_random));
  CHECK(!cat.IsCostumeClaimedByCommitted(18, 0u, opp_doa3_random));
  CHECK(cat.IsRandomSlotBlocked(18, actual, Category::kDoa3, opp_doa3_random));
  CHECK(!cat.IsRandomSlotBlocked(18, actual, Category::kDoa2u, opp_doa3_random));
  CHECK(!cat.IsRandomSlotBlocked(18, actual, Category::kAll, opp_doa3_random));

  // 5) Opponent confirmed RANDOM (0xFE) on ALL or DOA2U (multi-costume) -> does NOT block P2's RANDOM on DOA3.
  const std::vector<Catalog::CommittedEntry> opp_all_random{
      {18u, rcs::kRandomCostumeSentinel, Category::kAll, actual}};
  CHECK(!cat.IsCostumeClaimedByCommitted(18, 7u, opp_all_random));
  CHECK(!cat.IsRandomSlotBlocked(18, actual, Category::kDoa3, opp_all_random));

  // 6) Opponent confirmed a different costume (e.g. DOA4 cos 0) or a different character -> does NOT block DOA3 RANDOM.
  const std::vector<Catalog::CommittedEntry> opp_other{
      {18u, 0u, Category::kAll, actual},
      {5u, 7u, Category::kAll, 15u},
      {18u, 0xFFu, Category::kDoa3, actual},  // cancelled slot
  };
  CHECK(!cat.IsCostumeClaimedByCommitted(18, 7u, opp_other));
  CHECK(!cat.IsRandomSlotBlocked(18, actual, Category::kDoa3, opp_other));
}

void TestSlotFilterAllowedSharedRoomSelect() {
  // Offline play and DOA ONLINE Mode 3 private select (in_shared_room_select == false) allow players 0..3.
  for (int p = 0; p < kPlayers; ++p) {
    CHECK(SlotFilterAllowed(p, /*in_shared_room_select=*/false));
    // DOA ONLINE shared room select disables filtering for ALL slots (local and remote) to prevent cursor divergence.
    CHECK(!SlotFilterAllowed(p, /*in_shared_room_select=*/true));
  }
  CHECK(!SlotFilterAllowed(-1, false));
  CHECK(!SlotFilterAllowed(kPlayers, false));
  CHECK(!SlotFilterAllowed(-1, true));
  CHECK(!SlotFilterAllowed(kPlayers, true));
}

}  // namespace

int main() {
  TestCategoryLabelsAndClassification();
  TestOwnersFromApply();
  TestTakesAccessories();
  TestSpartanAndAlpha();
  TestCatalogCategoriesAndOrder();
  TestCategorySteppingAndWrap();
  TestFilteredMappingAndNavigation();
  TestPlayerResetAndCharacterSync();
  TestScopedRandomCostume();
  TestRandomInsideCustom();
  TestOverlayBadgeLayoutAndVisibility();
  TestSelectStructWriteAndCancelRestore();
  TestCursorBelongsToCategoryAndDesyncRecovery();
  TestSingleCostumeRandomBlockedByOpponent();
  TestSlotFilterAllowedSharedRoomSelect();

  std::printf("%s: %d checks, %d failures\n", g_failures ? "FAILED" : "PASSED", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
