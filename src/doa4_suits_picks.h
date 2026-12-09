// The 58 picks, compiled in: what a session's costume tables hold, so a PC with no suit files builds the same bytes as a PC
// with all of them (doa4_suits.h, "A session"). Design names and numbers only; no game data.
//
// One row per suit, in costume order per character: charId; her empty model record to fill (own) or kAppend for a record
// appended past her block; the placeholder file pair the suit replaces; her head part's file pair (kNoPart: Tina's head is in
// the body); the DOAX2 design and colour. The same fields as a manifest line without its file sizes and hashes. Kasumi's
// vks_on_o is an append because her model 9 draws nothing. Rows 34-57 are the extra suits (files 1640-1687,
// doa4_suits_extra.h): always appended records, after every older row. suits_host_test
// compares this table with a real manifest when DOA4_SUITS_MANIFEST_REAL names one.

#pragma once

#include <charconv>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "doa4_suits_manifest.h"

namespace doa4::suits {

namespace picks {

inline constexpr int kAppend = -1;

struct Row {
  uint8_t character;
  int own_model;  // kAppend: a record appended past her block
  uint16_t body_tpr, body_cat;
  uint16_t part_tpr, part_cat;
  const char* design;
  int colour;
  const char* file_tag = nullptr;  // non-null for cross-girl shared (design, colour): "<design>_<colour>_<file_tag>"
};

inline constexpr Row kRows[] = {
    // Kasumi
    {5, 7, 269, 270, 509, 510, "vks_ch_d", 0},
    {5, 8, 271, 272, 509, 510, "vks_cs_a", 0},
    {5, kAppend, 273, 274, 509, 510, "vks_on_o", 0},
    {5, kAppend, 349, 350, 509, 510, "vks_hn_i", 0},
    // Ayane
    {13, kAppend, 275, 276, 543, 544, "vay_cs_b", 0},
    {13, kAppend, 211, 212, 543, 544, "vay_on_k", 0},
    {13, kAppend, 235, 236, 543, 544, "vay_sk_d", 0},
    // Hitomi
    {21, 4, 481, 482, 559, 560, "vht_cs_f", 0},
    {21, kAppend, 347, 348, 559, 560, "vht_sp_h", 0},
    {21, kAppend, 345, 346, 559, 560, "vht_on_e", 0},
    {21, kAppend, 245, 246, 559, 560, "vks_wi_b", 0},
    // Kokoro
    {10, 2, 321, 322, 569, 570, "vco_cs_i", 0},
    {10, kAppend, 319, 320, 569, 570, "vco_sk_c", 0},
    {10, 9, 335, 336, 569, 570, "vhe_on_c", 0},
    {10, 13, 343, 344, 569, 570, "vco_ch_f", 0},
    // Helena
    {7, 4, 295, 296, 585, 586, "vhe_cm_a", 0},
    {7, kAppend, 285, 286, 591, 592, "vhe_on_d", 0},
    {7, kAppend, 365, 366, 591, 592, "vhe_sk_a", 0},
    {7, kAppend, 383, 384, 589, 590, "vhe_dl_l", 0},
    // Lisa
    {15, kAppend, 355, 356, 545, 546, "vls_cs_h", 0},
    {15, kAppend, 353, 354, 545, 546, "vls_on_j", 1},
    {15, kAppend, 351, 352, 545, 546, "vls_sp_a", 0},
    // Christie
    {20, 2, 463, 464, 557, 558, "vcr_cs_g", 0},
    {20, 3, 465, 466, 557, 558, "vcr_on_n", 0},
    {20, kAppend, 385, 386, 557, 558, "vcr_ch_e", 0},
    {20, kAppend, 407, 408, 557, 558, "vcr_cm_c", 0},
    // Leifang
    {12, 7, 381, 382, 517, 518, "vle_cs_c", 0},
    {12, 0, 367, 368, 517, 518, "vle_on_i", 2},
    {12, 3, 373, 374, 517, 518, "vle_sk_h", 0},
    {12, 4, 375, 376, 517, 518, "vle_dl_a", 0},
    // Tina: the head is in the body
    {1, 5, 225, 226, kNoPart, kNoPart, "vtn_cs_e", 0},
    {1, kAppend, 431, 432, kNoPart, kNoPart, "vtn_ch_i", 0},
    {1, kAppend, 449, 450, kNoPart, kNoPart, "vtn_sh_c", 0},
    {1, kAppend, 451, 452, kNoPart, kNoPart, "vls_on_b", 1},
    // The extra suits (0.4.0), files 1640-1687. Later suits may only be added after these rows and files.
    // Kasumi
    {5, kAppend, 1640, 1641, 509, 510, "vks_sp_d", 0},
    {5, kAppend, 1642, 1643, 509, 510, "vks_ch_d", 1},
    {5, kAppend, 1644, 1645, 509, 510, "vle_hn_a", 0},
    // Hitomi
    {21, kAppend, 1646, 1647, 559, 560, "vht_sh_g", 2},
    {21, kAppend, 1648, 1649, 559, 560, "vht_on_e", 3},
    // Kokoro
    {10, kAppend, 1650, 1651, 569, 570, "vco_sh_f", 0},
    {10, kAppend, 1652, 1653, 569, 570, "vhe_on_l", 0},
    {10, kAppend, 1654, 1655, 569, 570, "vco_ch_f", 1},
    {10, kAppend, 1656, 1657, 569, 570, "vco_ch_f", 2},
    // Helena
    {7, kAppend, 1658, 1659, 591, 592, "vhe_on_l", 2},
    {7, kAppend, 1660, 1661, 585, 586, "vhe_cm_a", 1},
    {7, kAppend, 1662, 1663, 591, 592, "vhe_cs_d", 0},
    // Lisa
    {15, kAppend, 1664, 1665, 545, 546, "vay_wi_c", 1},
    {15, kAppend, 1666, 1667, 545, 546, "vls_tk_a", 2},
    {15, kAppend, 1668, 1669, 545, 546, "vls_tk_a", 1},
    // Christie
    {20, kAppend, 1670, 1671, 557, 558, "vcr_sp_c", 0},
    {20, kAppend, 1672, 1673, 557, 558, "vcr_hn_c", 0},
    {20, kAppend, 1674, 1675, 557, 558, "vtn_on_m", 1},
    // Leifang
    {12, kAppend, 1676, 1677, 517, 518, "vle_tk_c", 1},
    {12, kAppend, 1678, 1679, 517, 518, "vle_sh_b", 1},
    {12, kAppend, 1680, 1681, 517, 518, "vle_sh_b", 2},
    // Tina: the head is in the body
    {1, kAppend, 1682, 1683, kNoPart, kNoPart, "vtn_on_y", 0},
    {1, kAppend, 1684, 1685, kNoPart, kNoPart, "vtn_sp_e", 2},
    {1, kAppend, 1686, 1687, kNoPart, kNoPart, "vtn_tk_b", 1},
};

inline bool MatchesFileName(std::string_view name, std::string_view design, int colour, const char* file_tag,
                            std::string_view ext) {
  char col_buf[16];
  const auto [end, ec] = std::to_chars(col_buf, col_buf + sizeof(col_buf), colour);
  if (ec != std::errc()) return false;
  const std::string_view col(col_buf, size_t(end - col_buf));
  const std::string_view tag = (file_tag && file_tag[0] != '\0') ? std::string_view(file_tag) : std::string_view();
  const size_t expected = design.size() + 1 + col.size() + (tag.empty() ? 0 : 1 + tag.size()) + ext.size();
  if (name.size() != expected) return false;
  size_t pos = 0;
  auto consume = [&](std::string_view part) {
    if (name.substr(pos, part.size()) != part) return false;
    pos += part.size();
    return true;
  };
  if (!consume(design)) return false;
  if (name[pos++] != '_') return false;
  if (!consume(col)) return false;
  if (!tag.empty()) {
    if (name[pos++] != '_') return false;
    if (!consume(tag)) return false;
  }
  return consume(ext);
}

}  // namespace picks

// The table as suits: file names as the importer writes them, sizes and hashes unknown (0 and empty, which every budget allows).
inline std::vector<Suit> PickSuits() {
  std::vector<Suit> out;
  out.reserve(std::size(picks::kRows));
  for (const picks::Row& r : picks::kRows) {
    Suit s;
    s.character = r.character;
    s.own_model = r.own_model;
    s.body_tpr = r.body_tpr;
    s.body_cat = r.body_cat;
    s.part_tpr = r.part_tpr;
    s.part_cat = r.part_cat;
    s.design = r.design;
    s.colour = r.colour;
    std::string stem = s.design + "_" + std::to_string(s.colour);
    if (r.file_tag && r.file_tag[0] != '\0') {
      stem += '_';
      stem += r.file_tag;
    }
    s.tpr.name = stem + ".tpr";
    s.cat.name = stem + ".cat";
    out.push_back(std::move(s));
  }
  return out;
}

// Whether a manifest's suit is that pick: every number and name the tables use, and the file names. Sizes and hashes are the
// import's own.
inline bool IsPick(const Suit& s) {
  for (const picks::Row& r : picks::kRows) {
    if (s.character == r.character && s.own_model == r.own_model && s.body_tpr == r.body_tpr &&
        s.body_cat == r.body_cat && s.part_tpr == r.part_tpr && s.part_cat == r.part_cat && s.colour == r.colour &&
        s.design == r.design && picks::MatchesFileName(s.tpr.name, r.design, r.colour, r.file_tag, ".tpr") &&
        picks::MatchesFileName(s.cat.name, r.design, r.colour, r.file_tag, ".cat")) {
      return true;
    }
  }
  return false;
}

}  // namespace doa4::suits
