// Pure duplicate-costume filter table and implementation (see doa4_duplicate_costumes.h).
#include "doa4_duplicate_costumes.h"

#include <array>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>

namespace doa4::duplicate_costumes {

namespace {

// 71 verified duplicate entries (1 DOAX2 + 36 DOA2U + 34 DOA3; DOA4 > DOAX2 > DOA2U > DOA3).
// Kept on purpose, near matches only: DOAX2's Kasumi sailor uniform vks_sk_f and Lei Fang dress vle_on_i.
constexpr std::array<Rule, 71> kRules = {{
    // ---- DOAX2 duplicates of DOA4 retail (1) ----
    // 10: Kokoro
    {"doax2_suits", 10, "vco_cs_j", "", ""},  // White off-shoulder top + leopard mini skirt -> DOA4 C6 + C7 (hak10, hak11)

    // ---- DOA2U duplicates of DOA4 retail (34) & DOAX2 (2) ----
    // 0: Zack
    {"doa2u", 0, "zac02", "", ""},  // C3 Silver Alien -> DOA4 C3
    // 1: Tina
    {"doa2u", 1, "tin02", "", ""},  // C3 Black leather cat bodysuit -> DOA4 C3
    {"doa2u", 1, "tin13", "", ""},  // C13 White/gold fuzzy cat bodysuit -> DOA4 C4
    // 3: Ein
    {"doa2u", 3, "ein02", "", ""},  // C3 Red pants + shackles -> DOA4 C4
    {"doa2u", 3, "ein03", "", ""},  // C4 White shirt + leather pants -> DOA4 C3
    {"doa2u", 3, "ein04", "", ""},  // C5 Karategi -> DOA4 C1
    // 4: Ryu Hayabusa
    {"doa2u", 4, "ryu06", "", ""},  // C1 Legendary Black Falcon -> DOA4 C1
    {"doa2u", 4, "ryu00", "", ""},  // C2 DOA2 Throwback -> DOA4 C2
    {"doa2u", 4, "ryu02", "", ""},  // C4 Traditional Dark Blue -> DOA4 C3
    {"doa2u", 4, "ryu08", "", ""},  // C9 Doppelganger Fiend -> DOA4 C4
    // 5: Kasumi
    {"doa2u", 5, "kas00", "", ""},  // C1 Blue shinobi -> DOA4 C1
    {"doa2u", 5, "kas01", "", ""},  // C2 White/red shinobi -> DOA4 C2
    {"doa2u", 5, "kas04", "", ""},  // C5 Navy blue winter sailor fuku -> DOA4 C6
    {"doa2u", 5, "kas05", "", ""},  // C6 White winter sailor fuku -> DOA4 C5
    {"doa2u", 5, "kas16", "", ""},  // C12 White shirt/red straps/flower pants -> DOA4 C3
    // 6: Gen Fu
    {"doa2u", 6, "gen00", "", ""},  // C1 Black/red tunic + tiger pants -> DOA4 C1
    {"doa2u", 6, "gen02", "", ""},  // C3 Black/gold tunic + douli -> DOA4 C2
    {"doa2u", 6, "gen05", "", ""},  // C6 White/gold tunic -> DOA4 C3
    // 7: Helena (hel09 Opera dress intentionally kept)
    {"doa2u", 7, "hel05", "", ""},  // C6 Black/blue catsuit -> DOA4 C1
    {"doa2u", 7, "hel07", "", ""},  // C8 Black/maroon catsuit -> DOA4 C4
    // 8: Leon
    {"doa2u", 8, "leo00", "", ""},  // C1 Camo uniform + turban -> DOA4 C1
    {"doa2u", 8, "leo05", "", ""},  // C6 Green pants + bandolier -> DOA4 C3
    // 9: Bass
    {"doa2u", 9, "bas00", "", ""},  // C1 Cowboy -> DOA4 C3
    // 12: Leifang
    {"doa2u", 12, "lei00", "", ""},  // C1 Red/gold qipao -> DOA4 C1
    {"doa2u", 12, "lei01", "", ""},  // C2 White qipao -> DOA4 C2
    {"doa2u", 12, "lei17", "", ""},  // C7 Blue/gold qipao -> DOA4 C4
    {"doa2u", 12, "lei18", "", ""},  // C11 Black/gold qipao -> DOA4 C5
    // 13: Ayane
    {"doa2u", 13, "aya02", "", ""},  // C1 Purple/black shinobi -> DOA4 C1
    {"doa2u", 13, "aya03", "", ""},  // C4 Summer school uniform -> DOA4 C3
    {"doa2u", 13, "aya18", "", ""},  // C20 Toreko bodysuit -> DOA4 C6
    // 17: Tengu
    {"doa2u", 17, "tng00", "", ""},  // C1 Classic brown vest + white wings -> DOA4 C1
    // 21: Hitomi
    {"doa2u", 21, "kor00", "", ""},  // C1 Denim jacket + eagle shirt -> DOA4 C1
    {"doa2u", 21, "kor14", "doax2_suits", "vht_sk_g"},  // -> DOAX2 vht_sk_g
    {"doa2u", 21, "kor15", "doax2_suits", "vht_sk_g"},  // -> DOAX2 vht_sk_g
    // 24: Bayman
    {"doa2u", 24, "bay00", "", ""},  // C1 Orange vest + urban camo + red beret -> DOA4 C2
    {"doa2u", 24, "bay05", "", ""},  // C6 Black/orange scuba suit -> DOA4 C3

    // ---- DOA3 duplicates of DOA4 retail (20) & DOA2U (14) ----
    // 0: Zack
    {"doa3", 0, "zac02", "", ""},  // C3 Silver Alien -> DOA4 C3
    // 1: Tina
    {"doa3", 1, "tin00", "doa2u", "tin00"},  // C2 Black bra/silver vest -> DOA2U C1
    // 3: Ein
    {"doa3", 3, "kte01", "", ""},  // C2 Karategi -> DOA4 C1
    {"doa3", 3, "kte02", "", ""},  // C3 Red pants -> DOA4 C4
    // 4: Ryu Hayabusa (ryu00 intentionally kept)
    // 5: Kasumi
    {"doa3", 5, "kas00", "", ""},  // C1 Blue shinobi -> DOA4 C1
    {"doa3", 5, "kas01", "", ""},  // C2 White/red shinobi -> DOA4 C2
    {"doa3", 5, "kas11", "", ""},  // C4 White winter sailor fuku -> DOA4 C5
    {"doa3", 5, "kas14", "", ""},  // C5 Navy blue winter sailor fuku -> DOA4 C6
    // 6: Gen Fu
    {"doa3", 6, "gen00", "", ""},  // C1 Black tunic + tiger pants -> DOA4 C1
    // 7: Helena
    {"doa3", 7, "hik01", "", ""},       // C1 Black/blue catsuit -> DOA4 C1
    {"doa3", 7, "hik00", "doa2u", "hel01"},  // C2 Blue slit dress -> DOA2U C2
    {"doa3", 7, "hik02", "doa2u", "hel03"},  // C2 alt Black/gold slit dress -> DOA2U C4
    // 8: Leon (bay01 intentionally kept)
    {"doa3", 8, "bay04", "", ""},       // C3 Silver gladiator -> DOA4 C4
    {"doa3", 8, "bay02", "doa2u", "leo03"},  // C2 Black tank + red pants -> DOA2U C4
    // 9: Bass
    {"doa3", 9, "bas04", "", ""},  // C3 Viking -> DOA4 C4
    // 11: Hayate
    {"doa3", 11, "nin01", "", ""},  // C1 White/blue shinobi -> DOA4 C1
    {"doa3", 11, "nin02", "", ""},  // C2 Red shinobi -> DOA4 C3
    // 12: Leifang
    {"doa3", 12, "lei00", "", ""},       // C1 Red/gold qipao -> DOA4 C1
    {"doa3", 12, "lei01", "", ""},       // C1 alt Blue/gold qipao -> DOA4 C4
    {"doa3", 12, "lei02", "", ""},       // C1 alt White qipao -> DOA4 C2
    {"doa3", 12, "lei03", "", ""},       // C1 alt Black/gold qipao -> DOA4 C5
    {"doa3", 12, "lei04", "doa2u", "lei03"},  // C2 Leather vest + hot pants -> DOA2U C4
    {"doa3", 12, "lei06", "doa2u", "lei07"},  // C4 Black leather slit dress -> DOA2U C9
    // 13: Ayane
    {"doa3", 13, "aya00", "doa2u", "aya00"},  // C2 Purple minidress -> DOA2U C2
    {"doa3", 13, "aya01", "doa2u", "aya01"},  // C2 alt White minidress -> DOA2U C3
    {"doa3", 13, "aya03", "doa2u", "aya04"},  // C3 Blue-blazer winter school -> DOA2U C5
    // 20: Christie
    {"doa3", 20, "gok00", "", ""},  // C1 White/teal catsuit -> DOA4 C2
    // 21: Hitomi
    {"doa3", 21, "kor05", "", ""},       // C1 Denim jacket -> DOA4 C1
    {"doa3", 21, "kor02", "doa2u", "kor02"},  // C2 Karate gi -> DOA2U C3
    {"doa3", 21, "kor04", "doa2u", "kor01"},  // C1 alt Gold tank + jeans -> DOA2U C2
    {"doa3", 21, "kor09", "doa2u", "kor03"},  // C3 Blue hooded jacket + plaid skirt -> DOA2U C4
    {"doa3", 21, "kor10", "doa2u", "kor04"},  // C4 Orange jacket + teal bustier -> DOA2U C5
    {"doa3", 21, "kor11", "doa2u", "kor05"},  // C5 Teal bustier -> DOA2U C6
    // 24: Bayman
    {"doa3", 24, "sam00", "", ""},  // C1 Orange vest + urban camo + red beret -> DOA4 C2
}};

const Rule* FindRule(std::string_view source, int character, std::string_view label) {
  for (const Rule& r : kRules) {
    if (r.character == character && source == r.source && label == r.label) {
      return &r;
    }
  }
  return nullptr;
}

}  // namespace

std::span<const Rule> Rules() { return kRules; }

int Priority(std::string_view source) {
  constexpr std::array<std::string_view, 4> kOrder = {"", "doax2_suits", "doa2u", "doa3"};
  for (size_t i = 0; i < kOrder.size(); ++i) {
    if (kOrder[i] == source) return int(i);
  }
  return -1;
}

std::vector<std::string> FilterOutfits(std::vector<library::CheckedOutfit>& outfits) {
  // What was loaded, before anything is hidden. An owner that is hidden itself still counts: its own owner, of higher
  // priority, is then listed and is the same outfit. The labels are copies: compaction below moves the outfits.
  std::set<std::tuple<std::string, int, std::string>> loaded;
  for (const library::CheckedOutfit& co : outfits) {
    loaded.emplace(co.outfit.source, co.outfit.character, co.outfit.label);
  }

  std::vector<std::string> hidden;
  std::vector<library::CheckedOutfit> kept;
  kept.reserve(outfits.size());
  for (library::CheckedOutfit& co : outfits) {
    const Rule* rule = FindRule(co.outfit.source, co.outfit.character, co.outfit.label);
    const bool drop = rule != nullptr && (rule->owner_source[0] == '\0' ||
                                          loaded.count({rule->owner_source, rule->character, rule->owner_label}) != 0);
    if (drop) {
      hidden.push_back(co.outfit.source + "/" + co.outfit.label);
    } else {
      kept.push_back(std::move(co));
    }
  }
  outfits = std::move(kept);
  return hidden;
}

}  // namespace doa4::duplicate_costumes
