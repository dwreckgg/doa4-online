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

inline constexpr size_t kHeadCount = 80;
inline constexpr size_t kEyesCount = 36;
inline constexpr size_t kFeetCount = 18;
inline constexpr size_t kTotalCount = kHeadCount + kEyesCount + kFeetCount;

constexpr CategoryRange RangeFor(Category cat) {
  switch (cat) {
    case Category::kHead: return {0, kHeadCount, 33};
    case Category::kEyes: return {kHeadCount, kEyesCount, 15};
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
// Head & Eyes offsets equal the exact DOA4-minus-DOAX2 head mesh displacement in 0x9001 bone space
// (eyeball, nose, and crown landmarks agree to ~0.1 mm for all 9 girls).
struct GirlFitRow {
  uint8_t character;
  FitTransform defaults[3];
};

inline constexpr GirlFitRow kGirlFits[] = {
    {1,  {{0.0f, 0.0762f, 0.0153f, 1.0f},  {0.0f, 0.0762f, 0.0153f, 1.0f},  {}}},  // Tina
    {5,  {{0.0f, 0.0669f, 0.0178f, 1.0f},  {0.0f, 0.0669f, 0.0178f, 1.0f},  {}}},  // Kasumi
    {7,  {{0.0f, 0.0824f, 0.0153f, 1.0f},  {0.0f, 0.0824f, 0.0153f, 1.0f},  {}}},  // Helena
    {10, {{0.0f, 0.0564f, 0.0139f, 1.0f},  {0.0f, 0.0564f, 0.0139f, 1.0f},  {}}},  // Kokoro
    {12, {{0.0f, 0.0692f, -0.0045f, 1.0f}, {0.0f, 0.0692f, -0.0045f, 1.0f}, {}}},  // Leifang
    {13, {{0.0f, 0.0669f, 0.0178f, 1.0f},  {0.0f, 0.0669f, 0.0178f, 1.0f},  {}}},  // Ayane
    {15, {{0.0f, 0.0825f, 0.0153f, 1.0f},  {0.0f, 0.0825f, 0.0153f, 1.0f},  {}}},  // Lisa
    {20, {{0.0f, 0.0500f, 0.0158f, 1.0f},  {0.0f, 0.0500f, 0.0158f, 1.0f},  {}}},  // Christie
    {21, {{0.0f, 0.0564f, 0.0138f, 1.0f},  {0.0f, 0.0564f, 0.0138f, 1.0f},  {}}},  // Hitomi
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
    if (row.character == character) {
      const FitTransform base = row.defaults[cat_idx];
      if (cat == Category::kHead) {
        const AccessoryRecipe* rec = FindByDesignColor(cat, design_id, 1);
        if (rec && rec->knockoff_eligible) {
          // Crowns & tiara (designs 29..31) rest on top of the hair rather than wrapping the skull.
          if (design_id >= 29 && design_id <= 31) {
            return {base.tx, base.ty + 0.015f, base.tz + 0.005f, 1.05f};
          }
          // Full hats, caps, visors, sun hats, and cowboy hats: DOAX2 scales them down for tucked
          // hat-hair meshes, whereas DOA4 keeps full hairstyles/bangs; widen & lift to clear hair
          // and match retail DOA4 hat brim heights (e.g. tin00 cowboy hat brim +0.1507 m).
          return {base.tx, base.ty + 0.014f, base.tz + 0.008f, 1.16f};
        }
        return base;
      }
      if (cat == Category::kFeet) {
        // DOAX2 flat sandals (designs 2..4 = feet_004..006; designs 5..7 = feet_007..009)
        // are authored ~3.0 cm below DOA4's bare foot sole (-0.090 m) and ~1.5-1.8 cm behind.
        if (design_id >= 2 && design_id <= 4) return {0.0f, 0.030f, 0.018f, 1.0f};
        if (design_id >= 5 && design_id <= 7) return {0.0f, 0.030f, 0.015f, 1.0f};
      }
      return base;
    }
  }
  return {};
}

}  // namespace doa4::acc
