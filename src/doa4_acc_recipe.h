// DOAX2 accessory catalogue (94 head, eyes, and feet items in itm.afs) and per-girl fit defaults.
// Pure C++ recipe data + lookup API; doa4_acc_recipe.cpp builds under the suit-converter strict FP flags.

#pragma once

#include <cstdint>
#include <span>

#include "doa4_suitconv_recipe.h"

namespace doa4::acc {

enum class Category : uint8_t { kHead = 0, kEyes = 1, kFeet = 2 };

struct AccessorySelection {
  uint8_t head = 0;  // 1-based local_id in kHead, or 0 for None
  uint8_t eyes = 0;  // 1-based local_id in kEyes, or 0 for None
  uint8_t feet = 0;  // 1-based local_id in kFeet, or 0 for None

  bool Empty() const { return head == 0 && eyes == 0 && feet == 0; }
  bool operator==(const AccessorySelection&) const = default;
};

struct FitTransform {
  float tx = 0.0f;
  float ty = 0.0f;
  float tz = 0.0f;
  float scale = 1.0f;
};

struct AccessoryRecipe {
  uint8_t id;                   // 1-based local_id within category (1..81, 1..35, 1..18)
  Category category;
  uint8_t design_id;            // 1-based base design within category
  uint8_t color_id;             // 1-based color variant within design
  uint8_t color_count;          // total color variants in this design
  bool knockoff_eligible;       // true for eyes and loose hats/headpieces; false for hair ornaments and feet
  suitconv::EntryRef tpr;       // .tpr entry in ArcId::kItm
  suitconv::EntryRef cat;       // .cat entry in ArcId::kItm
};

std::span<const AccessoryRecipe> AllAccessories();
const AccessoryRecipe* FindAccessory(Category cat, uint8_t local_id);
const AccessoryRecipe* FindByDesignColor(Category cat, uint8_t design_id, uint8_t color_id);
uint8_t DesignCount(Category cat);
uint8_t ColorCount(Category cat, uint8_t design_id);
// Selectable designs exposed in the Level 3 picker (held items like FEET 02..07 high heels/wedges remain in
// AllAccessories() so on-disk manifests stay valid, while the picker cycles 1..SelectableDesignCount(cat)).
uint8_t SelectableDesignCount(Category cat);
uint8_t SelectableDesignId(Category cat, uint8_t selectable_index);
FitTransform FitFor(uint8_t character, Category cat, uint8_t design_id);

}  // namespace doa4::acc
