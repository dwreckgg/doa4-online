#include "doa4_suitconv_fp.h"

#include "doa4_acc_recipe.h"

#include <array>
#include <cstddef>
#include <iterator>

namespace doa4::acc {
namespace {

#include "doa4_acc_recipe_disc.inc"

struct CategoryRange {
  size_t offset = 0;
  size_t count = 0;
  uint8_t design_count = 0;
};

inline constexpr size_t kHeadCount = 81;
inline constexpr size_t kEyesCount = 35;
inline constexpr size_t kFeetCount = 18;
inline constexpr size_t kTotalCount = kHeadCount + kEyesCount + kFeetCount;

constexpr CategoryRange RangeFor(Category cat) {
  switch (cat) {
    case Category::kHead: return {0, kHeadCount, 34};
    case Category::kEyes: return {kHeadCount, kEyesCount, 14};
    case Category::kFeet: return {kHeadCount + kEyesCount, kFeetCount, 11};
  }
  return {};
}

constexpr bool ValidateCatalogue() {
  if (std::size(kDiscAccessories) != kTotalCount) return false;

  const Category cats[] = {Category::kHead, Category::kEyes, Category::kFeet};
  for (Category cat : cats) {
    const CategoryRange r = RangeFor(cat);
    uint8_t prev_design = 0;
    uint8_t prev_color = 0;
    uint8_t expected_colors = 0;
    bool expected_knockoff = false;

    for (size_t i = 0; i < r.count; ++i) {
      const AccessoryRecipe& rec = kDiscAccessories[r.offset + i];
      if (rec.category != cat) return false;
      if (rec.id != i + 1) return false;
      if (rec.tpr.arc != suitconv::ArcId::kItm || rec.cat.arc != suitconv::ArcId::kItm) return false;
      if (rec.color_count == 0 || rec.color_id == 0 || rec.color_id > rec.color_count) return false;
      if (cat == Category::kEyes && !rec.knockoff_eligible) return false;
      if (cat == Category::kFeet && rec.knockoff_eligible) return false;

      if (rec.design_id == prev_design) {
        if (rec.color_id != prev_color + 1) return false;
        if (rec.color_count != expected_colors) return false;
        if (rec.knockoff_eligible != expected_knockoff) return false;
      } else {
        if (prev_design != 0 && prev_color != expected_colors) return false;
        if (rec.design_id != prev_design + 1 || rec.color_id != 1) return false;
        expected_colors = rec.color_count;
        expected_knockoff = rec.knockoff_eligible;
      }
      prev_design = rec.design_id;
      prev_color = rec.color_id;
    }
    if (prev_design != r.design_count || prev_color != expected_colors) return false;
  }
  return true;
}

static_assert(ValidateCatalogue(), "DOAX2 accessory recipe table failed structural invariant check");

// Per-girl fit baseline table (charId -> (head, eyes, feet) FitTransform defaults).
// Phase 1 establishes the table shape and identity defaults; empirical per-girl/design tuning lands in Task 4.
struct GirlFitRow {
  uint8_t character;
  FitTransform defaults[3];
};

inline constexpr GirlFitRow kGirlFits[] = {
    {1, {{}, {}, {}}},   // Tina
    {5, {{}, {}, {}}},   // Kasumi
    {7, {{}, {}, {}}},   // Helena
    {10, {{}, {}, {}}},  // Kokoro
    {12, {{}, {}, {}}},  // Leifang
    {13, {{}, {}, {}}},  // Ayane
    {15, {{}, {}, {}}},  // Lisa
    {20, {{}, {}, {}}},  // Christie
    {21, {{}, {}, {}}},  // Hitomi
};

}  // namespace

std::span<const AccessoryRecipe> AllAccessories() {
  return kDiscAccessories;
}

const AccessoryRecipe* FindAccessory(Category cat, uint8_t local_id) {
  const CategoryRange r = RangeFor(cat);
  if (local_id == 0 || local_id > r.count) return nullptr;
  return &kDiscAccessories[r.offset + (local_id - 1)];
}

const AccessoryRecipe* FindByDesignColor(Category cat, uint8_t design_id, uint8_t color_id) {
  const CategoryRange r = RangeFor(cat);
  if (design_id == 0 || design_id > r.design_count || color_id == 0) return nullptr;
  for (size_t i = 0; i < r.count; ++i) {
    const AccessoryRecipe& rec = kDiscAccessories[r.offset + i];
    if (rec.design_id == design_id && rec.color_id == color_id) return &rec;
  }
  return nullptr;
}

uint8_t DesignCount(Category cat) {
  return RangeFor(cat).design_count;
}

uint8_t ColorCount(Category cat, uint8_t design_id) {
  const AccessoryRecipe* first = FindByDesignColor(cat, design_id, 1);
  return first ? first->color_count : 0;
}

FitTransform FitFor(uint8_t character, Category cat, uint8_t design_id) {
  if (design_id == 0 || design_id > DesignCount(cat)) return {};
  const size_t cat_idx = static_cast<size_t>(cat);
  if (cat_idx >= 3) return {};
  for (const auto& row : kGirlFits) {
    if (row.character == character) return row.defaults[cat_idx];
  }
  return {};
}

}  // namespace doa4::acc
