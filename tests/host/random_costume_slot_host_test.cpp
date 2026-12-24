// Host test for the per-character RANDOM costume slot & variant policy module
// (src/doa4_random_costume_slot.h/.cpp). Built and run by run_random_costume_slot_test.bat.

#include "../../src/doa4_random_costume_slot.h"
#include "../../src/retail/rpo_catalog.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <set>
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

using namespace doa4::random_costume_slot;
namespace lib = doa4::library;

namespace {

lib::PartRef MakePart(const char* id, const char* tpr_name) {
  lib::PartRef p;
  p.kind = lib::PartRef::Kind::kPart;
  p.id = id;
  p.files.tpr.name = tpr_name;
  return p;
}

lib::PartRef MakeNone() {
  lib::PartRef p;
  p.kind = lib::PartRef::Kind::kNone;
  return p;
}

lib::Outfit MakeLeonOutfit(const char* label, const char* g1_tpr = "leo03-ed.tpr",
                           const char* g2_tpr = "leo04-ed.tpr", const char* g3_tpr = "leo06-ed.tpr") {
  lib::Outfit o;
  o.character = lib::kLeon;
  o.label = label;
  o.underwear = 1;
  o.parts = {MakeNone(), MakePart("g1", g1_tpr), MakePart("g2", g2_tpr), MakePart("g3", g3_tpr)};
  return o;
}

struct SplitMix31 {
  uint64_t state = 0x9E3779B97F4A7C15ull;
  uint32_t draws = 0;
  uint32_t operator()() {
    ++draws;
    state ^= state >> 12;
    state ^= state << 25;
    state ^= state >> 27;
    return uint32_t((state * 0x2545F4914F6CDD1Dull) >> 33);
  }
};

}  // namespace

int main() {
  // 1. ListCountWithRandom / ActualCountFromList / IsRandomCursor & 254 cap (no uint8_t wrap).
  {
    CHECK(kMaxRealCostumes == 254u);
    CHECK(kRandomCostumeSentinel == 0xFEu);

    CHECK(ListCountWithRandom(0) == 0u);
    CHECK(ListCountWithRandom(1) == 2u);
    CHECK(ListCountWithRandom(10) == 11u);
    CHECK(ListCountWithRandom(254) == 255u);
    CHECK(ListCountWithRandom(255) == 255u);
    CHECK(ListCountWithRandom(300) == 255u);

    CHECK(ActualCountFromList(0) == 0u);
    CHECK(ActualCountFromList(1) == 1u);
    CHECK(ActualCountFromList(2) == 1u);
    CHECK(ActualCountFromList(11) == 10u);
    CHECK(ActualCountFromList(255) == 254u);

    CHECK(!IsRandomCursor(0, 0));
    CHECK(!IsRandomCursor(0, 1));
    CHECK(IsRandomCursor(1, 2));
    CHECK(!IsRandomCursor(0, 2));
    CHECK(IsRandomCursor(10, 11));
    CHECK(!IsRandomCursor(9, 11));
    CHECK(!IsRandomCursor(11, 11));
    CHECK(IsRandomCursor(254, 255));
    CHECK(!IsRandomCursor(253, 255));
  }

  // 2. UnderwearButtonFromConfirm: A=0, X=1, Y=2, Start=3, Lei Fang Y+held (4..9 at confirm sites)->2, OOB->0.
  {
    CHECK(UnderwearButtonFromConfirm(0x8252533Cu, 0) == 0u);
    CHECK(UnderwearButtonFromConfirm(0x82525370u, 1) == 1u);
    CHECK(UnderwearButtonFromConfirm(0x8252550Cu, 2) == 2u);
    CHECK(UnderwearButtonFromConfirm(0x8252550Cu, 3) == 3u);
    // Lei Fang Y+held confirm sites (r5 = 4..9 -> Y = 2).
    CHECK(UnderwearButtonFromConfirm(0x82525440u, 4) == 2u);
    CHECK(UnderwearButtonFromConfirm(0x82525474u, 5) == 2u);
    CHECK(UnderwearButtonFromConfirm(0x825254A8u, 6) == 2u);
    CHECK(UnderwearButtonFromConfirm(0x825254D8u, 7) == 2u);
    CHECK(UnderwearButtonFromConfirm(0x825253D0u, 8) == 2u);
    CHECK(UnderwearButtonFromConfirm(0x82525410u, 9) == 2u);
    // Out-of-range or non-confirm lr for r5 4..9 -> 0.
    CHECK(UnderwearButtonFromConfirm(0x8252550Cu, -1) == 0u);
    CHECK(UnderwearButtonFromConfirm(0x8252550Cu, 10) == 0u);
    CHECK(UnderwearButtonFromConfirm(0xDEADBEEFu, 5) == 0u);
    CHECK(UnderwearButtonFromConfirm(0u, 0) == 0u);
    CHECK(UnderwearButtonFromConfirm(0u, 3) == 3u);
  }

  // 3. PolicyFromOutfit, PolicyFromRemoteCatalogEntry, and local registry.
  {
    // Kasumi (5) h0..h3, U=4, R=4 -> kHairstyle, default_row=0.
    lib::Outfit kas;
    kas.character = 5;
    kas.label = "kas00";
    kas.underwear = 4;
    kas.parts = {MakePart("h0", "kas00-h0.tpr"), MakePart("h1", "kas00-h1.tpr"),
                 MakePart("h2", "kas00-h2.tpr"), MakePart("h3", "kas00-h3.tpr")};
    CHECK(PolicyFromOutfit(kas) == (PartsPolicy{PartsKind::kHairstyle, 4, 4, 0}));

    // Lei Fang (12) h0..h3, U=1, R=4 -> kHairstyle, default_row=0.
    lib::Outfit lei;
    lei.character = 12;
    lei.label = "lei00";
    lei.underwear = 1;
    lei.parts = {MakePart("h0", "lei-h0.tpr"), MakePart("h1", "lei-h1.tpr"),
                 MakePart("h2", "lei-h2.tpr"), MakePart("h3", "lei-h3.tpr")};
    CHECK(PolicyFromOutfit(lei) == (PartsPolicy{PartsKind::kHairstyle, 4, 1, 0}));

    // Single-row outfit (R=1, U=4) -> kNone, default_row=0.
    lib::Outfit single;
    single.character = 5;
    single.label = "kas09";
    single.underwear = 4;
    single.parts = {MakeNone()};
    CHECK(PolicyFromOutfit(single) == (PartsPolicy{PartsKind::kNone, 1, 4, 0}));

    // Leon (8) glasses outfits: leo03->1, leo04->2, leo06->3; leo00/01/02/05->0.
    CHECK(PolicyFromOutfit(MakeLeonOutfit("leo03")) == (PartsPolicy{PartsKind::kAccessory, 4, 1, 1}));
    CHECK(PolicyFromOutfit(MakeLeonOutfit("leo04")) == (PartsPolicy{PartsKind::kAccessory, 4, 1, 2}));
    CHECK(PolicyFromOutfit(MakeLeonOutfit("leo06")) == (PartsPolicy{PartsKind::kAccessory, 4, 1, 3}));
    CHECK(PolicyFromOutfit(MakeLeonOutfit("leo06", "leo03-ed.tpr", "leo04-ed.tpr", "LEO06-ED.TPR")) ==
          (PartsPolicy{PartsKind::kAccessory, 4, 1, 3}));
    CHECK(PolicyFromOutfit(MakeLeonOutfit("leo00")) == (PartsPolicy{PartsKind::kAccessory, 4, 1, 0}));
    CHECK(PolicyFromOutfit(MakeLeonOutfit("leo01")) == (PartsPolicy{PartsKind::kAccessory, 4, 1, 0}));
    CHECK(PolicyFromOutfit(MakeLeonOutfit("leo02")) == (PartsPolicy{PartsKind::kAccessory, 4, 1, 0}));
    CHECK(PolicyFromOutfit(MakeLeonOutfit("leo05")) == (PartsPolicy{PartsKind::kAccessory, 4, 1, 0}));
    // Prefix boundary: leo03 must NOT match leo030-ed.tpr.
    CHECK(PolicyFromOutfit(MakeLeonOutfit("leo03", "leo030-ed.tpr", "leo04-ed.tpr", "leo06-ed.tpr")) ==
          (PartsPolicy{PartsKind::kAccessory, 4, 1, 0}));
    // Leon with kNone at non-zero row and no matching tpr falls back to first kNone row.
    lib::Outfit leo_reordered;
    leo_reordered.character = lib::kLeon;
    leo_reordered.label = "leo01";
    leo_reordered.underwear = 1;
    leo_reordered.parts = {MakePart("g1", "leo03-ed.tpr"), MakeNone(), MakePart("g2", "leo04-ed.tpr")};
    CHECK(PolicyFromOutfit(leo_reordered) == (PartsPolicy{PartsKind::kAccessory, 3, 1, 1}));

    // PolicyFromRemoteCatalogEntry.
    CHECK(PolicyFromRemoteCatalogEntry(lib::kLeon, 1, 4, 2) == (PartsPolicy{PartsKind::kAccessory, 4, 1, 2}));
    CHECK(PolicyFromRemoteCatalogEntry(lib::kLeon, 1, 4, 4) == (PartsPolicy{PartsKind::kAccessory, 4, 1, 0}));
    CHECK(PolicyFromRemoteCatalogEntry(5, 4, 4, 3) == (PartsPolicy{PartsKind::kHairstyle, 4, 4, 0}));
    CHECK(PolicyFromRemoteCatalogEntry(5, 4, 1, 0) == (PartsPolicy{PartsKind::kNone, 1, 4, 0}));
    CHECK(PolicyFromRemoteCatalogEntry(5, 0, 0, 0) == (PartsPolicy{PartsKind::kNone, 1, 1, 0}));
    // Clamp rows <= kMaxRows (16) and underwear <= kMaxUnderwear (4) in both PolicyFromOutfit and remote policy.
    CHECK(PolicyFromRemoteCatalogEntry(5, 9, 25, 0) ==
          (PartsPolicy{PartsKind::kHairstyle, uint8_t(lib::kMaxRows), uint8_t(lib::kMaxUnderwear), 0}));
    CHECK(PolicyFromRemoteCatalogEntry(lib::kLeon, 9, 25, 16) ==
          (PartsPolicy{PartsKind::kAccessory, uint8_t(lib::kMaxRows), uint8_t(lib::kMaxUnderwear), 0}));
    {
      lib::Outfit oversized;
      oversized.character = 5;
      oversized.label = "kas99";
      oversized.underwear = 9;
      for (int i = 0; i < 20; ++i) oversized.parts.push_back(MakePart("h", "kas-h.tpr"));
      CHECK(PolicyFromOutfit(oversized) ==
            (PartsPolicy{PartsKind::kHairstyle, uint8_t(lib::kMaxRows), uint8_t(lib::kMaxUnderwear), 0}));
    }

    // Startup retail_max registry (both offline and DOA ONLINE).
    {
      std::array<uint8_t, 25> rmax{};
      rmax[5] = 7;
      rmax[8] = 4;
      rmax[12] = 7;
      SetRetailMax(rmax);
      CHECK(RetailMaxOf(5) == 7u);
      CHECK(RetailMaxOf(8) == 4u);
      CHECK(RetailMaxOf(12) == 7u);
      CHECK(RetailMaxOf(25) == 0u);
      CHECK(RetailMaxOf(255) == 0u);
    }

    // Local policy registry.
    ClearLocalPolicies();
    CHECK(!LocalPolicyOf(lib::kLeon, 10).has_value());
    CHECK(!LocalPolicyOf(-1, 0).has_value());
    CHECK(!LocalPolicyOf(25, 0).has_value());
    const PartsPolicy leo04_pol{PartsKind::kAccessory, 4, 1, 2};
    SetLocalPolicies(lib::kLeon, {{10, leo04_pol}});
    CHECK(LocalPolicyOf(lib::kLeon, 10) == std::optional<PartsPolicy>(leo04_pol));
    CHECK(!LocalPolicyOf(lib::kLeon, 11).has_value());
    ClearLocalPolicies();
    CHECK(!LocalPolicyOf(lib::kLeon, 10).has_value());
  }

  // 4. RetailHairstyleVariants (verified against retail DOA4 default.xex tables).
  {
    // Kasumi (5): cos 0..6 all have 4 hairstyles {0, 1, 2, 3}.
    for (uint8_t cos = 0; cos < 7; ++cos) {
      const RetailHairstyles hs = RetailHairstyleVariants(5, cos, 4);
      CHECK(hs.count == 4u);
      CHECK(hs.variants[0] == 0u && hs.variants[1] == 1u && hs.variants[2] == 2u && hs.variants[3] == 3u);
    }
    // Respects smaller var_count clamp.
    {
      const RetailHairstyles hs = RetailHairstyleVariants(5, 0, 2);
      CHECK(hs.count == 2u && hs.variants[0] == 0u && hs.variants[1] == 1u);
    }
    // Lei Fang (12): cos 0, 1, 3, 4 have 9 distinct hairstyle/ribbon variants {0,1,2,4,5,6,7,8,9}.
    for (uint8_t cos : {uint8_t(0), uint8_t(1), uint8_t(3), uint8_t(4)}) {
      const RetailHairstyles hs = RetailHairstyleVariants(12, cos, 10);
      CHECK(hs.count == 9u);
      const std::array<uint8_t, 9> want{0, 1, 2, 4, 5, 6, 7, 8, 9};
      bool match = (hs.count == want.size());
      for (size_t i = 0; i < want.size() && match; ++i) match = (hs.variants[i] == want[i]);
      CHECK(match);
    }
    // Lei Fang (12): cos 2, 5, 6 have 2 distinct hairstyles {0, 1}.
    for (uint8_t cos : {uint8_t(2), uint8_t(5), uint8_t(6)}) {
      const RetailHairstyles hs = RetailHairstyleVariants(12, cos, 10);
      CHECK(hs.count == 2u && hs.variants[0] == 0u && hs.variants[1] == 1u);
    }
    // Lisa (15) mask/glasses variants -> stay at {0}.
    for (uint8_t cos = 0; cos < 5; ++cos) {
      const RetailHairstyles hs = RetailHairstyleVariants(15, cos, 4);
      CHECK(hs.count == 1u && hs.variants[0] == 0u);
    }
    // Hitomi (21) cos 7 glasses/body swap -> stay at {0}.
    {
      const RetailHairstyles hs = RetailHairstyleVariants(21, 7, 4);
      CHECK(hs.count == 1u && hs.variants[0] == 0u);
    }
    // Other characters (Leon, Tina, Zack, Bayman, Bass, Gen Fu, Jann Lee, etc.) -> {0}.
    for (uint8_t ch : {uint8_t(0), uint8_t(1), uint8_t(2), uint8_t(6), uint8_t(7), uint8_t(8), uint8_t(9),
                       uint8_t(10), uint8_t(13), uint8_t(20), uint8_t(24)}) {
      const RetailHairstyles hs = RetailHairstyleVariants(ch, 0, 4);
      CHECK(hs.count == 1u && hs.variants[0] == 0u);
    }
    // var_count <= 1 always returns {0}.
    CHECK(RetailHairstyleVariants(5, 0, 1).count == 1u && RetailHairstyleVariants(5, 0, 1).variants[0] == 0u);
    CHECK(RetailHairstyleVariants(12, 0, 0).count == 1u && RetailHairstyleVariants(12, 0, 0).variants[0] == 0u);
  }

  // 5. RollRandomCostumeAndVariant: uniformity, hairstyles, Leon glasses, underwear, mirror avoid, edge cases.
  {
    // 5a. Uniformity across 0..11 over 2,400 draws; never returns actual_count or 0xFE.
    SplitMix31 rng;
    std::array<uint32_t, 12> hits{};
    RollInput in;
    in.character = 1;  // Tina
    in.actual_count = 12;
    in.retail_max = 5;
    for (int i = 0; i < 2400; ++i) {
      const RollResult r = RollRandomCostumeAndVariant(in, [](uint8_t) { return CostumeMeta{}; }, std::ref(rng));
      CHECK(r.costume < 12u && r.costume != kRandomCostumeSentinel);
      CHECK(r.variant == 0u);
      ++hits[r.costume];
    }
    for (uint32_t c = 0; c < 12; ++c) CHECK(hits[c] > 120u && hits[c] < 280u);

    // 5b. Kasumi DOA2U outfit rolls all 0..3 hairstyles and honors underwear button (0..3, fallback 0 when >= U).
    for (uint8_t btn = 0; btn < 4; ++btn) {
      SplitMix31 krng;
      RollInput kin;
      kin.character = 5;
      kin.actual_count = 1;
      kin.retail_max = 0;
      kin.underwear_button = btn;
      std::array<uint32_t, 4> rows{};
      for (int i = 0; i < 400; ++i) {
        const RollResult r = RollRandomCostumeAndVariant(
            kin,
            [](uint8_t) {
              CostumeMeta m;
              m.doa2u = PartsPolicy{PartsKind::kHairstyle, 4, 4, 0};
              return m;
            },
            std::ref(krng));
        CHECK(r.costume == 0u);
        CHECK(r.variant % 4u == btn);
        ++rows[r.variant / 4u];
      }
      for (uint32_t row = 0; row < 4; ++row) CHECK(rows[row] > 50u);
    }
    // Underwear button >= U falls back to 0 (e.g., U=2, btn=3 -> u=0).
    {
      SplitMix31 ur;
      RollInput uin;
      uin.character = 12;
      uin.actual_count = 1;
      uin.underwear_button = 3;
      const RollResult r = RollRandomCostumeAndVariant(
          uin,
          [](uint8_t) {
            CostumeMeta m;
            m.doa2u = PartsPolicy{PartsKind::kHairstyle, 4, 2, 0};
            return m;
          },
          ur);
      CHECK(r.variant % 2u == 0u);
    }

    // 5c. Leon DOA2U: leo03->1, leo04->2, leo06->3, leo00/01/02/05->0 across 1,000 draws each, 0 extra RNG draws!
    struct LeonCase {
      const char* label;
      uint8_t expected_row;
    };
    const std::array<LeonCase, 7> leon_cases{{
        {"leo00", 0}, {"leo01", 0}, {"leo02", 0}, {"leo03", 1}, {"leo04", 2}, {"leo05", 0}, {"leo06", 3},
    }};
    for (const auto& lc : leon_cases) {
      const PartsPolicy pol = PolicyFromOutfit(MakeLeonOutfit(lc.label));
      SplitMix31 lrng;
      RollInput lin;
      lin.character = lib::kLeon;
      lin.actual_count = 1;  // 0 draws for costume, 0 draws for accessory!
      lin.retail_max = 0;
      bool all_match = true;
      for (int i = 0; i < 1000; ++i) {
        const RollResult r = RollRandomCostumeAndVariant(
            lin, [pol](uint8_t) { return CostumeMeta{pol, 1}; }, std::ref(lrng));
        if (r.costume != 0u || r.variant != lc.expected_row) all_match = false;
      }
      CHECK(all_match);
      CHECK(lrng.draws == 0u);
    }

    // 5d. Retail DOA4 hairstyle costumes roll all verified variants; retail accessory costumes stay on variant 0.
    {
      // Lei Fang cos 0 (var=10) -> all 9 distinct variants seen, never duplicate 3.
      SplitMix31 lrng;
      RollInput lin;
      lin.character = 12;
      lin.actual_count = 1;
      lin.retail_max = 7;
      std::set<uint8_t> seen;
      for (int i = 0; i < 600; ++i) {
        const RollResult r = RollRandomCostumeAndVariant(
            lin, [](uint8_t) { return CostumeMeta{std::nullopt, 10}; }, std::ref(lrng));
        CHECK(r.costume == 0u && r.variant != 3u && r.variant < 10u);
        seen.insert(r.variant);
      }
      CHECK(seen.size() == 9u);
    }
    {
      // Lisa cos 0 (var=4, mask) -> ALWAYS variant 0, 0 extra RNG draws.
      SplitMix31 lrng;
      RollInput lin;
      lin.character = 15;
      lin.actual_count = 1;
      lin.retail_max = 5;
      for (int i = 0; i < 100; ++i) {
        const RollResult r = RollRandomCostumeAndVariant(
            lin, [](uint8_t) { return CostumeMeta{std::nullopt, 4}; }, std::ref(lrng));
        CHECK(r.costume == 0u && r.variant == 0u);
      }
      CHECK(lrng.draws == 0u);
    }

    // 5e. Mirror-match avoid_costume bumps deterministically (+1 mod actual_count) with ZERO extra RNG draws.
    {
      uint32_t draws = 0;
      RollInput min;
      min.character = 1;
      min.actual_count = 5;
      min.retail_max = 5;
      min.avoid_costume = 4;  // rolling 4 must wrap to 0
      const RollResult r = RollRandomCostumeAndVariant(
          min, [](uint8_t) { return CostumeMeta{}; }, [&]() {
            ++draws;
            return 4u;
          });
      CHECK(r.costume == 0u && r.variant == 0u);
      CHECK(draws == 1u);
    }
    {
      // actual_count == 1 with avoid_costume == 0 still returns 0 with 0 RNG draws.
      uint32_t draws = 0;
      RollInput min;
      min.character = 1;
      min.actual_count = 1;
      min.retail_max = 1;
      min.avoid_costume = 0;
      const RollResult r = RollRandomCostumeAndVariant(
          min, [](uint8_t) { return CostumeMeta{}; }, [&]() {
            ++draws;
            return 0u;
          });
      CHECK(r.costume == 0u && r.variant == 0u);
      CHECK(draws == 0u);
    }

    // 5f. Degenerate actual_count == 0 never divides by zero or draws; actual_count == 255 caps at 254.
    {
      uint32_t draws = 0;
      RollInput zin;
      zin.character = 5;
      zin.actual_count = 0;
      const RollResult r = RollRandomCostumeAndVariant(
          zin, [](uint8_t) { return CostumeMeta{}; }, [&]() {
            ++draws;
            return 7u;
          });
      CHECK(r.costume == 0u && r.variant == 0u && draws == 0u);
    }
    {
      RollInput cap_in;
      cap_in.character = 1;
      cap_in.actual_count = 255;
      const RollResult r = RollRandomCostumeAndVariant(
          cap_in, [](uint8_t) { return CostumeMeta{}; }, []() { return 254u; });
      CHECK(r.costume < kMaxRealCostumes && r.costume != kRandomCostumeSentinel);
    }

    // 5g. Task 1 review nice-to-have cases:
    // (1) Non-retail slot on Kasumi/Lei Fang (costume >= retail_max) skips retail hairstyles even if retail_var_count > 1.
    for (uint8_t ch : {uint8_t(5), uint8_t(12)}) {
      uint32_t draws = 0;
      RollInput nr;
      nr.character = ch;
      nr.actual_count = 10;
      nr.retail_max = 7;
      const RollResult r = RollRandomCostumeAndVariant(
          nr, [](uint8_t) { return CostumeMeta{std::nullopt, 10}; }, [&]() {
            ++draws;
            return 8u;  // costume 8 >= retail_max 7 (colour / DOAX2 / format 1)
          });
      CHECK(r.costume == 8u && r.variant == 0u && draws == 1u);
    }
    // (2) Remote Leon via PolicyFromRemoteCatalogEntry consumes exactly 1 RNG draw (costume only; 0 for glasses).
    {
      uint32_t draws = 0;
      RollInput rleo;
      rleo.character = lib::kLeon;
      rleo.actual_count = 8;
      rleo.retail_max = 4;
      const PartsPolicy pol = PolicyFromRemoteCatalogEntry(lib::kLeon, 1, 4, 2);  // leo04 -> g2
      const RollResult r = RollRandomCostumeAndVariant(
          rleo, [pol](uint8_t cos) { return cos == 6u ? CostumeMeta{pol, 1} : CostumeMeta{}; }, [&]() {
            ++draws;
            return 6u;
          });
      CHECK(r.costume == 6u && r.variant == 2u && draws == 1u);
    }
  }

  // 6. ResolveCommittedRandomSlots: Fight Again consecutive re-rolls, Tag 4-slot mixed + mirror avoidance,
  //    non-DOA2U Host resolving DOA2U Joiner Leon via rpo::catalog::CatalogEntry::default_row, and edge cases.
  {
    // 6a. Fight Again: two (and more) consecutive calls on an intact 0xFE slot produce fresh costumes while
    //     preserving saved_button for restoration.
    {
      SplitMix31 rng;
      const std::array<CommittedSlot, 2> slots{{
          {0, 0, 5, kRandomCostumeSentinel, 2},  // P1 Kasumi RANDOM pressed with Y (button 2)
          {1, 0, 1, 3, 0},                       // P2 Tina fixed COS. 4
      }};
      auto owner_for = [](const CommittedSlot&) -> SlotOwnerInfo {
        return {12u, 7u, [](uint8_t cos) -> CostumeMeta {
                  if (cos >= 7u) return {PartsPolicy{PartsKind::kHairstyle, 4, 4, 0}, 1};
                  return {std::nullopt, 4};
                }};
      };
      std::set<uint8_t> seen_costumes;
      for (int match = 0; match < 30; ++match) {
        const std::vector<ResolvedRandomSlot> res = ResolveCommittedRandomSlots(slots, owner_for, std::ref(rng));
        CHECK(res.size() == 1u);
        CHECK(res[0].team == 0u && res[0].idx == 0u && res[0].saved_button == 2u);
        CHECK(res[0].rolled_costume < 12u && res[0].rolled_costume != kRandomCostumeSentinel);
        if (res[0].rolled_costume >= 7u) {
          CHECK(res[0].rolled_variant % 4u == 2u);  // DOA2U underwear respects saved Y button
        } else {
          CHECK(res[0].rolled_variant < 4u);
        }
        seen_costumes.insert(res[0].rolled_costume);
      }
      CHECK(seen_costumes.size() >= 6u);  // Fight Again produces fresh rolls across consecutive rematches
    }

    // 6b. Tag Versus (4 slots across 2 teams): mixed fixed + 0xFE slots resolve independently, with mirror-match
    //     avoidance against both fixed opposing slots AND earlier-rolled opposing 0xFE slots.
    {
      const std::array<CommittedSlot, 4> tag_slots{{
          {0, 0, 5, 2, 0},                        // Team 0 lead: fixed Kasumi cos 2
          {0, 1, 12, kRandomCostumeSentinel, 1},  // Team 0 partner: RANDOM Lei Fang (btn X=1)
          {1, 0, 5, kRandomCostumeSentinel, 0},   // Team 1 lead: RANDOM Kasumi (mirror vs Team 0 fixed cos 2!)
          {1, 1, 12, kRandomCostumeSentinel, 0},  // Team 1 partner: RANDOM Lei Fang (mirror vs Team 0 rolled!)
      }};
      auto owner_for = [](const CommittedSlot& s) -> SlotOwnerInfo {
        return {7u, 7u, [ch = s.character](uint8_t) -> CostumeMeta {
                  return {std::nullopt, ch == 5 ? uint8_t(4) : uint8_t(10)};
                }};
      };
      // Deterministic draw31: always proposes costume 2 first (and variant 0) so mirror avoidance MUST bump!
      // Order of 0xFE slots: (0,1) Lei Fang -> rolls 2 (var 0); (1,0) Kasumi -> proposes 2 == Team 0 fixed 2 -> bumps to 3!
      // (1,1) Lei Fang -> proposes 2 == Team 0 rolled 2 -> bumps to 3!
      std::vector<uint32_t> seq{2u, 0u, 2u, 0u, 2u, 0u};
      size_t pos = 0;
      auto draw = [&]() -> uint32_t { return pos < seq.size() ? seq[pos++] : 0u; };
      const std::vector<ResolvedRandomSlot> res = ResolveCommittedRandomSlots(tag_slots, owner_for, draw);
      CHECK(res.size() == 3u);
      CHECK(res[0].team == 0u && res[0].idx == 1u && res[0].saved_button == 1u && res[0].rolled_costume == 2u);
      CHECK(res[1].team == 1u && res[1].idx == 0u && res[1].saved_button == 0u && res[1].rolled_costume == 3u);
      CHECK(res[2].team == 1u && res[2].idx == 1u && res[2].saved_button == 0u && res[2].rolled_costume == 3u);
    }

    // 6c. Non-DOA2U Host resolving DOA2U Joiner's 0xFE Leon slot via real rpo::catalog v2 Encode/Decode default_row
    //     (leo00->0, leo03->g1=1, leo04->g2=2, leo06->g3=3) with zero local DOA2U policies installed!
    {
      namespace cat = doa4::rpo::catalog;
      ClearLocalPolicies();  // Host has zero DOA2U outfits installed
      cat::Catalog joiner_cat;
      auto make_id = [](uint8_t tag) {
        std::array<uint8_t, 20> h{};
        h[0] = tag;
        return h;
      };
      // Retail Leon has 4 costumes (0..3); Joiner appends leo00 (4), leo03 (5), leo04 (6), leo06 (7).
      joiner_cat.entries.push_back({lib::kLeon, cat::EntryKind::kCustomAppended, 4, 20, 1, 4, make_id(1), 0, 0});
      joiner_cat.entries.push_back({lib::kLeon, cat::EntryKind::kCustomAppended, 5, 24, 1, 4, make_id(2), 0, 1});
      joiner_cat.entries.push_back({lib::kLeon, cat::EntryKind::kCustomAppended, 6, 28, 1, 4, make_id(3), 0, 2});
      joiner_cat.entries.push_back({lib::kLeon, cat::EntryKind::kCustomAppended, 7, 32, 1, 4, make_id(4), 0, 3});
      const std::vector<uint8_t> wire = cat::Encode(joiner_cat);
      const std::optional<cat::Catalog> host_view = cat::Decode(wire);
      CHECK(host_view.has_value());

      const std::array<CommittedSlot, 1> slots{{{1, 0, lib::kLeon, kRandomCostumeSentinel, 0}}};
      auto owner_for = [&](const CommittedSlot& s) -> SlotOwnerInfo {
        return {cat::TotalCountFor(&*host_view, s.character, 4u), 4u, [&](uint8_t cos) -> CostumeMeta {
                  if (const auto* e = cat::FindByCostume(*host_view, s.character, cos)) {
                    if (e->rows > 1 || e->underwear > 1) {
                      return {PolicyFromRemoteCatalogEntry(s.character, e->underwear, e->rows, e->default_row), 1};
                    }
                    return {std::nullopt, 1};
                  }
                  return {std::nullopt, 1};
                }};
      };
      const std::array<std::pair<uint32_t, uint8_t>, 4> want{{{4u, 0u}, {5u, 1u}, {6u, 2u}, {7u, 3u}}};
      for (const auto& [roll_cos, expected_var] : want) {
        uint32_t draws = 0;
        const auto res = ResolveCommittedRandomSlots(slots, owner_for, [&]() {
          ++draws;
          return roll_cos;
        });
        CHECK(res.size() == 1u);
        CHECK(res[0].rolled_costume == roll_cos && res[0].rolled_variant == expected_var);
        CHECK(draws == 1u);
      }
    }

    // 6d. Boundary cases: actual_count == 0 still emits {0, 0} replacement; char >= 25 (Random Character) ignored;
    //     empty 0xFF slots ignored for mirror avoidance.
    {
      const std::array<CommittedSlot, 4> edge_slots{{
          {0, 0, 254, kRandomCostumeSentinel, 1},  // Random Character (char >= 25) -> ignored
          {0, 1, 5, 0xFF, 0},                      // Empty costume -> ignored for mirror avoidance
          {1, 0, 5, kRandomCostumeSentinel, 3},    // Zero-count slot -> resolves safely to {0, 0}
          {1, 1, 1, kRandomCostumeSentinel, 2},    // Valid Tina slot -> resolves normally
      }};
      auto owner_for = [](const CommittedSlot& s) -> SlotOwnerInfo {
        if (s.character == 5) return {0u, 7u, {}};
        return {4u, 4u, {}};
      };
      const auto res = ResolveCommittedRandomSlots(edge_slots, owner_for, []() { return 2u; });
      CHECK(res.size() == 2u);
      CHECK(res[0].team == 1u && res[0].idx == 0u && res[0].saved_button == 3u && res[0].rolled_costume == 0u &&
            res[0].rolled_variant == 0u);
      CHECK(res[1].team == 1u && res[1].idx == 1u && res[1].saved_button == 2u && res[1].rolled_costume == 2u &&
            res[1].rolled_variant == 0u);
    }

    // 6e. Constrained 1-costume RANDOM resolves before opposing multi-costume RANDOM so they never collide,
    //     while preserving original slot order in the returned vector.
    {
      const std::array<CommittedSlot, 2> slots{{
          {0, 0, 18, kRandomCostumeSentinel, 0},  // Team 0: Ein ALL (0..7), draw31 would roll 7
          {1, 0, 18, kRandomCostumeSentinel, 1},  // Team 1: Ein DOA3 (only {7})
      }};
      auto owner_for = [](const CommittedSlot& s) -> SlotOwnerInfo {
        if (s.team == 1u) return {8u, 4u, {}, {7u}};
        return {8u, 4u, {}, {}};
      };
      const auto res = ResolveCommittedRandomSlots(slots, owner_for, []() { return 7u; });
      CHECK(res.size() == 2u);
      CHECK(res[0].team == 0u && res[0].idx == 0u && res[0].saved_button == 0u);
      CHECK(res[1].team == 1u && res[1].idx == 0u && res[1].saved_button == 1u);
      CHECK(res[1].rolled_costume == 7u);
      CHECK(res[0].rolled_costume != 7u);
    }
  }

  // 7. TestRandomCharRollGate: IsRandomCharacterLookupSite & RollRandomCharacterVariant.
  {
    CHECK(IsRandomCharacterLookupSite(0x82523604u));
    CHECK(!IsRandomCharacterLookupSite(0x825231DCu));
    CHECK(!IsRandomCharacterLookupSite(0x82526D90u));
    CHECK(!IsRandomCharacterLookupSite(0x82525914u));
    CHECK(!IsRandomCharacterLookupSite(0u));

    // Uniform rolling across 0..R-1 for PartsKind::kHairstyle (rows = 5, underwear = 1).
    {
      SplitMix31 rng;
      const std::optional<PartsPolicy> pol = PartsPolicy{PartsKind::kHairstyle, 5, 1, 0};
      std::array<uint32_t, 5> hits{};
      for (int i = 0; i < 500; ++i) {
        const uint8_t v = RollRandomCharacterVariant(pol, std::ref(rng));
        CHECK(v < 5u);
        ++hits[v];
      }
      for (uint32_t r = 0; r < 5u; ++r) CHECK(hits[r] > 50u);
    }
    // DOA2U outfit with underwear > 1 (rows = 4, underwear = 4) rolls hairstyle rows {0, 4, 8, 12}.
    {
      SplitMix31 rng;
      const std::optional<PartsPolicy> pol = PartsPolicy{PartsKind::kHairstyle, 4, 4, 0};
      std::array<uint32_t, 4> hits{};
      for (int i = 0; i < 400; ++i) {
        const uint8_t v = RollRandomCharacterVariant(pol, std::ref(rng));
        CHECK(v < 16u && v % 4u == 0u);
        ++hits[v / 4u];
      }
      for (uint32_t r = 0; r < 4u; ++r) CHECK(hits[r] > 50u);
    }
    // PartsKind::kAccessory (Leon glasses), rows == 1, kNone, and std::nullopt -> always 0 with 0 RNG draws.
    {
      uint32_t draws = 0;
      auto draw = [&]() -> uint32_t {
        ++draws;
        return 3u;
      };
      CHECK(RollRandomCharacterVariant(PartsPolicy{PartsKind::kAccessory, 4, 1, 2}, draw) == 0u);
      CHECK(RollRandomCharacterVariant(PartsPolicy{PartsKind::kHairstyle, 1, 1, 0}, draw) == 0u);
      CHECK(RollRandomCharacterVariant(PartsPolicy{PartsKind::kNone, 5, 1, 0}, draw) == 0u);
      CHECK(RollRandomCharacterVariant(std::nullopt, draw) == 0u);
      CHECK(draws == 0u);
    }
  }

  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
