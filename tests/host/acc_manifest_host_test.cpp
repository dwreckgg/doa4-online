// Host unit test for DOAX2 accessory recipe catalogue, ArcId::kItm, +2MB girl budgets,
// FitFor/AccessorySelection, and doax2-accessories 1 manifest parser/formatter/checksum.

#include "doa4_acc_manifest.h"
#include "doa4_acc_recipe.h"
#include "doa4_suitconv_recipe.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

int g_checks = 0;
int g_failures = 0;

void Check(bool cond, const char* file, int line, const char* msg) {
  ++g_checks;
  if (!cond) {
    ++g_failures;
    std::fprintf(stderr, "FAIL %s:%d: %s\n", file, line, msg);
  }
}

#define CK(cond) Check(static_cast<bool>(cond), __FILE__, __LINE__, #cond)

bool IsLowerHex40(const char* s) {
  if (!s || std::strlen(s) != 40) return false;
  for (int i = 0; i < 40; ++i) {
    const char c = s[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

void TestArcIdAndGirlsBudget() {
  using namespace doa4::suitconv;

  CK(std::strcmp(ArcName(ArcId::kItm), "itm") == 0);
  CK(std::strcmp(ArcFileName(ArcId::kItm), "itm.afs") == 0);
  CK(ArcIsDisc(ArcId::kItm));
  CK(kConverterWord == "proto-4e");

  struct ExpectBudget {
    const char* name;
    uint32_t budget_tpr;
  };
  static const ExpectBudget kExpected[] = {
      {"vks", 0x1200000u},
      {"vay", 0x1200000u},
      {"vht", 0x1200000u},
      {"vco", 0x1100000u},
      {"vhe", 0x11A0000u},
      {"vls", 0xE00000u},
      {"vcr", 0x1200000u},
      {"vle", 0x1200000u},
      {"vtn", 0x1600000u},
  };

  auto girls = Girls();
  CK(girls.size() == 9);
  for (size_t i = 0; i < girls.size() && i < 9; ++i) {
    CK(std::strcmp(girls[i].girl, kExpected[i].name) == 0);
    CK(girls[i].budget_tpr == kExpected[i].budget_tpr);
  }
}

void TestAccessoryCatalogue() {
  using namespace doa4::acc;
  using doa4::suitconv::ArcId;

  const auto all = AllAccessories();
  CK(all.size() == 94);

  size_t count_head = 0, count_eyes = 0, count_feet = 0;
  std::set<std::pair<uint8_t, uint8_t>> seen_ids;
  std::set<std::tuple<uint8_t, uint8_t, uint8_t>> seen_design_colors;
  std::set<uint32_t> seen_tpr_indices;

  for (const auto& r : all) {
    if (r.category == Category::kHead) ++count_head;
    else if (r.category == Category::kEyes) ++count_eyes;
    else if (r.category == Category::kFeet) ++count_feet;
    else CK(false);

    CK(r.tpr.arc == ArcId::kItm);
    CK(r.cat.arc == ArcId::kItm);
    CK(r.tpr.size > 0);
    CK((r.category == Category::kFeet && r.cat.size == 2268) ||
       (r.category != Category::kFeet && r.cat.size == 1548));
    CK((r.tpr.index % 2) == 0);
    CK(r.cat.index == r.tpr.index + 1);
    CK(IsLowerHex40(r.tpr.sha1));
    CK(IsLowerHex40(r.cat.sha1));

    CK(seen_ids.emplace(static_cast<uint8_t>(r.category), r.id).second);
    CK(seen_design_colors.emplace(static_cast<uint8_t>(r.category), r.design_id, r.color_id).second);
    CK(seen_tpr_indices.insert(r.tpr.index).second);

    const AccessoryRecipe* by_id = FindAccessory(r.category, r.id);
    CK(by_id == &r);
    const AccessoryRecipe* by_dc = FindByDesignColor(r.category, r.design_id, r.color_id);
    CK(by_dc == &r);

    CK(r.design_id >= 1 && r.design_id <= DesignCount(r.category));
    CK(r.color_count >= 1);
    CK(r.color_id >= 1 && r.color_id <= r.color_count);
    CK(ColorCount(r.category, r.design_id) == r.color_count);

    if (r.category == Category::kEyes) CK(r.knockoff_eligible);
    if (r.category == Category::kFeet) CK(!r.knockoff_eligible);
  }

  CK(count_head == 40);
  CK(count_eyes == 36);
  CK(count_feet == 18);

  CK(DesignCount(Category::kHead) == 11);
  CK(DesignCount(Category::kEyes) == 15);
  CK(DesignCount(Category::kFeet) == 11);
  CK(DesignCount(static_cast<Category>(99)) == 0);

  // Boundary lookups return nullptr / 0.
  CK(FindAccessory(Category::kHead, 0) == nullptr);
  CK(FindAccessory(Category::kEyes, 0) == nullptr);
  CK(FindAccessory(Category::kFeet, 0) == nullptr);
  CK(FindAccessory(Category::kHead, 41) == nullptr);
  CK(FindAccessory(Category::kEyes, 37) == nullptr);
  CK(FindAccessory(Category::kFeet, 19) == nullptr);
  CK(FindAccessory(static_cast<Category>(99), 1) == nullptr);

  CK(FindByDesignColor(Category::kHead, 0, 1) == nullptr);
  CK(FindByDesignColor(Category::kHead, 1, 0) == nullptr);
  CK(FindByDesignColor(Category::kHead, 12, 1) == nullptr);
  CK(FindByDesignColor(Category::kEyes, 16, 1) == nullptr);
  CK(FindByDesignColor(Category::kFeet, 12, 1) == nullptr);
  CK(ColorCount(Category::kHead, 0) == 0);
  CK(ColorCount(Category::kHead, 12) == 0);

  // Head knockoff_eligible has both true (hats/headpieces) and false (hair ornaments),
  // and each design's colors agree.
  bool saw_head_true = false;
  bool saw_head_false = false;
  for (uint8_t d = 1; d <= DesignCount(Category::kHead); ++d) {
    const uint8_t cc = ColorCount(Category::kHead, d);
    CK(cc >= 1);
    const AccessoryRecipe* first = FindByDesignColor(Category::kHead, d, 1);
    CK(first != nullptr);
    if (!first) continue;
    if (first->knockoff_eligible) saw_head_true = true;
    else saw_head_false = true;
    for (uint8_t c = 2; c <= cc; ++c) {
      const AccessoryRecipe* next = FindByDesignColor(Category::kHead, d, c);
      CK(next != nullptr);
      if (next) CK(next->knockoff_eligible == first->knockoff_eligible);
    }
  }
  CK(saw_head_true);
  CK(saw_head_false);

  // Spot check known classifications: goggles (itm.afs 70) moved to Eyes design 9 (id 18);
  // Head flower crown / crowns / tiaras -> true; side ornaments / flowers / ribbons -> false.
  const AccessoryRecipe* gog = FindAccessory(Category::kEyes, 18);
  const AccessoryRecipe* bat = FindAccessory(Category::kHead, 1);
  const AccessoryRecipe* flo = FindByDesignColor(Category::kHead, 2, 1);
  const AccessoryRecipe* lei = FindByDesignColor(Category::kHead, 7, 1);
  const AccessoryRecipe* rib = FindByDesignColor(Category::kHead, 8, 1);
  const AccessoryRecipe* crn = FindByDesignColor(Category::kHead, 9, 1);
  const AccessoryRecipe* tia = FindByDesignColor(Category::kHead, 10, 1);
  CK(gog && gog->category == Category::kEyes && gog->design_id == 9 && gog->tpr.index == 70 && gog->knockoff_eligible);
  CK(bat && !bat->knockoff_eligible);
  CK(flo && !flo->knockoff_eligible);
  CK(lei && lei->knockoff_eligible);
  CK(rib && !rib->knockoff_eligible);
  CK(crn && crn->knockoff_eligible);
  CK(tia && tia->knockoff_eligible);
}

void TestSelectionAndFit() {
  using namespace doa4::acc;

  AccessorySelection empty;
  CK(empty.Empty());
  CK(empty.head == 0 && empty.eyes == 0 && empty.feet == 0);

  AccessorySelection a{1, 0, 0};
  AccessorySelection b{0, 2, 0};
  AccessorySelection c{0, 0, 3};
  CK(!a.Empty() && !b.Empty() && !c.Empty());
  CK(a != empty);
  CK(a == (AccessorySelection{1, 0, 0}));

  const auto girls = doa4::suitconv::Girls();
  CK(girls.size() == 9);
  for (const auto& g : girls) {
    const FitTransform eye_fit = FitFor(g.character, Category::kEyes, 1);
    for (uint8_t d = 1; d <= DesignCount(Category::kHead); ++d) {
      const FitTransform head_fit = FitFor(g.character, Category::kHead, d);
      CK(head_fit.tx == eye_fit.tx && head_fit.ty == eye_fit.ty &&
         head_fit.tz == eye_fit.tz && head_fit.scale == 1.0f);
    }
    for (const Category cat : {Category::kHead, Category::kEyes, Category::kFeet}) {
      for (const uint8_t design : {uint8_t{1}, DesignCount(cat), uint8_t{99}}) {
        const FitTransform ft = FitFor(g.character, cat, design);
        CK(std::isfinite(ft.tx) && std::isfinite(ft.ty) && std::isfinite(ft.tz) && std::isfinite(ft.scale));
        CK(ft.scale > 0.0f);
      }
    }
  }
  const FitTransform fallback = FitFor(255, Category::kHead, 1);
  CK(std::isfinite(fallback.tx) && std::isfinite(fallback.ty) && std::isfinite(fallback.tz) && std::isfinite(fallback.scale));
  CK(fallback.scale > 0.0f);
}

void TestAccManifestAndChecksum() {
  using namespace doa4::acc;

  AccManifest empty;
  empty.converter = "proto-4a";
  CK(AccessoriesChecksum(empty).empty());

  AccManifest m;
  m.converter = "proto-4a";
  m.items.push_back({Category::kHead, 7, 3, 1, true, "head_007.bin", 1456128,
                     "de00f44d9c10479f4af692e68cbccbdd0e2af799"});
  m.items.push_back({Category::kEyes, 12, 4, 3, true, "eyes_012.bin", 839680,
                     "0123456789abcdef0123456789abcdef01234567"});
  m.items.push_back({Category::kFeet, 2, 1, 2, false, "feet_002.bin", 2027520,
                     "91a602a5b0c8f30eaa2c9d116b56f70f52d91025"});

  const std::string formatted = FormatAccManifest(m);
  const AccParseResult parsed = ParseAccManifest(formatted);
  CK(parsed.error.empty());
  CK(parsed.manifest.has_value());
  if (parsed.manifest.has_value()) {
    CK(parsed.manifest->converter == m.converter);
    CK(parsed.manifest->items.size() == m.items.size());
    for (size_t i = 0; i < m.items.size() && i < parsed.manifest->items.size(); ++i) {
      const auto& x = m.items[i];
      const auto& y = parsed.manifest->items[i];
      CK(x.category == y.category);
      CK(x.local_id == y.local_id);
      CK(x.design_id == y.design_id);
      CK(x.color_id == y.color_id);
      CK(x.knockoff_eligible == y.knockoff_eligible);
      CK(x.chunk_file == y.chunk_file);
      CK(x.size == y.size);
      CK(x.sha1 == y.sha1);
    }
    CK(FormatAccManifest(*parsed.manifest) == formatted);
  }

  // BOM, CRLF, comments, extra spaces/tabs.
  std::string noisy = "\xEF\xBB\xBF# DOAX2 accessories\r\n\r\n";
  for (char ch : formatted) {
    if (ch == '\n') noisy += "\r\n";
    else if (ch == ' ') noisy += " \t ";
    else noisy += ch;
  }
  noisy += "   # trailing comment\r\n";
  const AccParseResult noisy_res = ParseAccManifest(noisy);
  CK(noisy_res.error.empty());
  CK(noisy_res.manifest.has_value() && noisy_res.manifest->items.size() == 3);

  // Checksum properties: 40-char lowercase hex, permutation-invariant, value-sensitive, FIPS 180-4 exact.
  const std::string csum = AccessoriesChecksum(m);
  CK(IsLowerHex40(csum.c_str()));
  CK(csum == "e2d558b231a5f4c03561c34d385a907f5e457e6f");

  AccManifest permuted = m;
  std::reverse(permuted.items.begin(), permuted.items.end());
  CK(AccessoriesChecksum(permuted) == csum);

  AccManifest mutated = m;
  mutated.items[0].sha1[0] = (mutated.items[0].sha1[0] == 'a') ? 'b' : 'a';
  CK(AccessoriesChecksum(mutated) != csum);

  AccManifest mutated_ko = m;
  mutated_ko.items[0].knockoff_eligible = !mutated_ko.items[0].knockoff_eligible;
  CK(AccessoriesChecksum(mutated_ko) != csum);

  // Reject malformed manifests.
  const char* kBadInputs[] = {
      "",
      "doax2-suits 1\nconverter proto-4a\n",
      "doax2-accessories 2\nconverter proto-4a\n",
      "doax2-accessories 1\n",
      "doax2-accessories 1\nconverter proto-4a\nconverter proto-4b\n",
      "doax2-accessories 1\nconverter\n",
      "doax2-accessories 1\nconverter proto-4a\nunknown foo\n",
      "doax2-accessories 1\nconverter proto-4a\nacc head 1 1 1 1 file.bin 123\n",
      "doax2-accessories 1\nconverter proto-4a\nacc wrist 1 1 1 1 file.bin 123 de00f44d9c10479f4af692e68cbccbdd0e2af799\n",
      "doax2-accessories 1\nconverter proto-4a\nacc head 0 1 1 1 file.bin 123 de00f44d9c10479f4af692e68cbccbdd0e2af799\n",
      "doax2-accessories 1\nconverter proto-4a\nacc head 41 1 1 1 file.bin 123 de00f44d9c10479f4af692e68cbccbdd0e2af799\n",
      "doax2-accessories 1\nconverter proto-4a\nacc eyes 37 1 1 1 file.bin 123 de00f44d9c10479f4af692e68cbccbdd0e2af799\n",
      "doax2-accessories 1\nconverter proto-4a\nacc feet 19 1 1 0 file.bin 123 de00f44d9c10479f4af692e68cbccbdd0e2af799\n",
      "doax2-accessories 1\nconverter proto-4a\nacc head 1 0 1 1 file.bin 123 de00f44d9c10479f4af692e68cbccbdd0e2af799\n",
      "doax2-accessories 1\nconverter proto-4a\nacc head 1 1 0 1 file.bin 123 de00f44d9c10479f4af692e68cbccbdd0e2af799\n",
      "doax2-accessories 1\nconverter proto-4a\nacc head 1 1 1 2 file.bin 123 de00f44d9c10479f4af692e68cbccbdd0e2af799\n",
      "doax2-accessories 1\nconverter proto-4a\nacc head 1 1 1 1 ../bad.bin 123 de00f44d9c10479f4af692e68cbccbdd0e2af799\n",
      "doax2-accessories 1\nconverter proto-4a\nacc head 1 1 1 1 dir/bad.bin 123 de00f44d9c10479f4af692e68cbccbdd0e2af799\n",
      "doax2-accessories 1\nconverter proto-4a\nacc head 1 1 1 1 file.bin 0 de00f44d9c10479f4af692e68cbccbdd0e2af799\n",
      "doax2-accessories 1\nconverter proto-4a\nacc head 1 1 1 1 file.bin abc de00f44d9c10479f4af692e68cbccbdd0e2af799\n",
      "doax2-accessories 1\nconverter proto-4a\nacc head 1 1 1 1 file.bin 123 deadbeef\n",
      "doax2-accessories 1\nconverter proto-4a\nacc head 1 1 1 1 file.bin 123 DE00F44D9C10479F4AF692E68CBCCBDD0E2AF799\n",
      "doax2-accessories 1\nconverter proto-4a\nacc head 1 1 1 1 file.bin 123 de00f44d9c10479f4af692e68cbccbdd0e2af79z\n",
      "doax2-accessories 1\nconverter proto-4a\n"
      "acc head 7 3 1 1 a.bin 10 de00f44d9c10479f4af692e68cbccbdd0e2af799\n"
      "acc head 7 3 1 1 b.bin 10 de00f44d9c10479f4af692e68cbccbdd0e2af799\n",
  };
  for (const char* bad : kBadInputs) {
    const AccParseResult r = ParseAccManifest(bad);
    CK(!r.manifest.has_value());
    CK(!r.error.empty());
  }
}

}  // namespace

int main() {
  TestArcIdAndGirlsBudget();
  TestAccessoryCatalogue();
  TestSelectionAndFit();
  TestAccManifestAndChecksum();

  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
