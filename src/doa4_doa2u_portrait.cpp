// DOA2U select-box portraits (DOA2U fix 5, Task 1; DOA4 Online's own code): see doa4_doa2u_portrait.h.
#include "doa4_doa2u_portrait.h"

#include <array>
#include <charconv>
#include <cmath>
#include <system_error>

namespace doa4::doa2u_portrait {

namespace {

constexpr int kMaxCharacter = 24;  // game charIds 0..24
constexpr int kMaxKey = 99;        // DOA2U source costume numbers 0..99
constexpr float kMaxRaise = 0.20f; // |r| <= 0.20 m, compared in float

// The compiled table (Task 5): rendered by np_runs/d2u2lk/fix5/T4/table.py --cpp from the Task 4 measure tables
// (TABLE.md, ledger P32); do not edit by hand. One row per neck character, r = the median over its DOA2U costumes at +28
// (ledger P37, P46); the neck-less characters get no row (ledger P41).
// BEGIN kTable (table.py --cpp)
constexpr std::array<Row, 8> kTable{{
    {0, -1, 0.00741f},  // zac: median of 8 DOA2U costumes at +28 (m_zac, eyes_m_zac.tsv); confirmed v_zac; sheets/look_zac.png
    // tin (1): no row (no neck role; P41)
    {2, -1, 0.00431f},  // jan: bone-aligned 0.00149 + 3.5 px visual eye-mesh offset at 1240.4 px/m (DOA2U/DOA3 vs DOA4)
    {3, -1, 0.04809f},  // ein: median of 6 DOA2U costumes at +28 (m_ein, eyes_m_ein.tsv); confirmed v_ein; sheets/look_ein.png
    {4, -1, 0.00830f},  // ryu: median of 9 DOA2U costumes at +28 (m_ryu, eyes_m_ryu.tsv); confirmed v_ryu; sheets/look_ryu.png
    // kas (5): no row (no neck role; P41)
    {6, -1, 0.03600f},  // gen: median of 8 DOA2U costumes at +28 (m_gen, eyes_m_gen.tsv); confirmed v_gen; sheets/look_gen.png
    // hel (7): no row (no neck role; P41)
    {8, -1, 0.02272f},  // leo: median of 7 DOA2U costumes at +28 (m_leo, eyes_m_leo.tsv); confirmed v_leo; sheets/look_leo.png
    {9, -1, 0.03711f},  // bas: median of 8 DOA2U costumes at +28 (m_bas, eyes_m_bas.tsv); confirmed v_bas; sheets/look_bas.png
    // lei (12): no row (no neck role; P41)
    // aya (13): no row (no neck role; P41)
    // tng (17): no row (no neck role; P41)
    // kor (21): no row (no neck role; P41)
    {24, -1, 0.04276f},  // bay: median of 6 DOA2U costumes at +28 (m_bay, eyes_m_bay.tsv); confirmed v_bay; sheets/look_bay.png
}};
// END kTable (table.py --cpp)

// DOA3 select-box portrait raises: the 8 neck characters shared with DOA2U match kTable (with a per-key
// row for doa3/bas01 whose head mesh sits 16 px lower than the other Bass costumes); Hayate (11) and
// Brad Wong (19) are DOA3-only neck characters measured across all DOA3 costumes at identical +44f phase;
// Lei Fang (12) is a neck-less DOA3 character whose DOA3 eye pivot sits 3.1 px above DOA4.
constexpr std::array<Row, 12> kDoa3Table{{
    {0, -1, 0.00741f},    // zac
    {2, -1, 0.00431f},    // jan (matches DOA4 visual eye line across jan00..04)
    {3, -1, 0.04809f},    // ein (kte)
    {4, -1, 0.00830f},    // ryu
    {6, -1, 0.03600f},    // gen
    {8, -1, 0.02272f},    // leo (bay)
    {9, 1, 0.05168f},     // bas01 (bare-eyed DOA3 head mesh sits 16 px lower than bas00/02..04 at 1097.9 px/m)
    {9, -1, 0.03711f},    // bas
    {11, -1, 0.02136f},   // hyt (nin: median of nin00..03 at +44f)
    {12, -1, -0.00239f},  // lei (neck-less DOA3: median of lei00..06 at +44f)
    {19, -1, 0.00493f},   // brad (sui: median of sui00..04 at +44f)
    {24, -1, 0.04276f},   // bay (sam)
}};

bool ValidRaise(float r) { return std::isfinite(r) && !(std::fabs(r) > kMaxRaise); }

// A non-empty run of decimal digits whose value is <= max; nothing else (no sign, no space).
bool ParseIndex(std::string_view s, int max, int* out) {
  if (s.empty() || s.size() > 3) return false;
  int value = 0;
  for (const char ch : s) {
    if (ch < '0' || ch > '9') return false;
    value = value * 10 + (ch - '0');
  }
  if (value > max) return false;
  *out = value;
  return true;
}

std::optional<Row> ParseItem(std::string_view item) {
  const size_t eq = item.find('=');
  if (eq == std::string_view::npos) return std::nullopt;
  const std::string_view lhs = item.substr(0, eq), rhs = item.substr(eq + 1);
  const size_t dot = lhs.find('.');
  int character = 0, key = -1;
  if (dot == std::string_view::npos) {
    if (!ParseIndex(lhs, kMaxCharacter, &character)) return std::nullopt;
  } else {
    if (!ParseIndex(lhs.substr(0, dot), kMaxCharacter, &character)) return std::nullopt;
    if (!ParseIndex(lhs.substr(dot + 1), kMaxKey, &key)) return std::nullopt;
  }
  float r = 0.0f;  // an empty rhs is refused by from_chars (invalid_argument)
  const auto [end, ec] = std::from_chars(rhs.data(), rhs.data() + rhs.size(), r);
  if (ec != std::errc() || end != rhs.data() + rhs.size()) return std::nullopt;
  if (!ValidRaise(r)) return std::nullopt;
  return Row{static_cast<uint8_t>(character), key, r};
}

}  // namespace

const std::span<const Row> kRows{kTable};
const std::span<const Row> kDoa3Rows{kDoa3Table};

float RaiseFor(std::span<const Row> rows, uint8_t character, int32_t key) {
  if (character > kMaxCharacter) return 0.0f;
  const Row* key_row = nullptr;
  const Row* all_row = nullptr;
  for (const Row& row : rows) {
    if (row.character != character) continue;
    if (!key_row && row.key == key) key_row = &row;
    if (!all_row && row.key == -1) all_row = &row;
  }
  if (key_row && ValidRaise(key_row->raise_m)) return key_row->raise_m;
  if (all_row && ValidRaise(all_row->raise_m)) return all_row->raise_m;
  return 0.0f;
}

std::optional<std::vector<Row>> ParseOverride(std::string_view text, std::string* reason) {
  std::vector<Row> rows;
  if (text.empty()) return rows;
  size_t start = 0;
  while (true) {
    const size_t comma = text.find(',', start);
    const std::string_view item =
        text.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start);
    const std::optional<Row> row = ParseItem(item);
    if (!row) {
      if (reason) *reason = std::string(item);
      return std::nullopt;
    }
    rows.push_back(*row);
    if (comma == std::string_view::npos) break;
    start = comma + 1;
  }
  return rows;
}

bool RaiseApplies(bool head_moved, bool in_box, float r) { return head_moved && in_box && r != 0.0f; }

void LowerCamera(float r, Vec3& eye, Vec3& aim, Matrix& view, Matrix& view_proj) {
  if (r == 0.0f) return;  // every word stays bit-equal
  eye[1] -= r;
  aim[1] -= r;
  for (int j = 0; j < 4; ++j) {
    view[12 + j] += r * view[4 + j];
    view_proj[12 + j] += r * view_proj[4 + j];
  }
}

int32_t KeyFromName(std::string_view name) {
  constexpr std::string_view kSuffix = "-pv.tpr";
  if (name.size() < kSuffix.size() + 2 || name.substr(name.size() - kSuffix.size()) != kSuffix) return -1;
  const size_t at = name.size() - kSuffix.size() - 2;  // the two digits NN
  const auto digit = [](char ch) { return ch >= '0' && ch <= '9'; };
  if (!digit(name[at]) || !digit(name[at + 1])) return -1;
  if (at > 0 && digit(name[at - 1])) return -1;  // a third digit: not NN
  return (name[at] - '0') * 10 + (name[at + 1] - '0');
}

int32_t KeyFromNames(std::span<const std::string> names, bool* conflict) {
  if (conflict) *conflict = false;
  if (names.empty()) return -1;
  const int32_t first = KeyFromName(names[0]);
  for (size_t i = 1; i < names.size(); ++i)
    if (KeyFromName(names[i]) != first) {
      if (conflict) *conflict = true;
      return -1;
    }
  return first;
}

bool IsDoa2uNames(std::span<const std::string> names) {
  if (names.empty()) return false;
  for (const std::string& name : names) {
    if (!name.starts_with("doa2u/")) return false;
  }
  return true;
}

bool IsDoa3Names(std::span<const std::string> names) {
  if (names.empty()) return false;
  for (const std::string& name : names) {
    if (!name.starts_with("doa3/")) return false;
  }
  return true;
}

EyeRow BoxEyeRow(const Vec3& mid, const Matrix& view, const Matrix& view_proj, float box_y, float box_h) {
  EyeRow out;
  const auto column = [](const Matrix& m, double x, double y, double z, int j) {
    return x * m[j] + y * m[4 + j] + z * m[8 + j] + m[12 + j];
  };
  const double x = mid[0], y = mid[1], z = mid[2];
  const double depth = column(view, x, y, z, 2);
  if (std::isfinite(depth)) out.depth = static_cast<float>(depth);
  // eye_px of (x, y', z), or NaN when not computable
  const auto row = [&](double y_at, double* ndc) {
    const double w = column(view_proj, x, y_at, z, 3);
    const double n = w == 0.0 ? NAN : column(view_proj, x, y_at, z, 1) / w;
    if (ndc) *ndc = n;
    return double(box_y) + (1.0 - n) / 2.0 * double(box_h);
  };
  double ndc = NAN;
  const double px = row(y, &ndc), raised = row(y + 0.01, nullptr);
  if (!std::isfinite(ndc) || !std::isfinite(px)) return out;
  out.ndc_y = static_cast<float>(ndc);
  out.eye_px = static_cast<float>(px);
  const double k = (px - raised) / 0.01;
  if (std::isfinite(k)) out.px_per_m = static_cast<float>(k);
  return out;
}

}  // namespace doa4::doa2u_portrait
