// Host test of src/doa4_doa2u_portrait.cpp (DOA2U fix 5, Task 1): the raise table lookup (RaiseFor), the test-only
// override parser (ParseOverride), the gate (RaiseApplies) and the shape V camera arithmetic (LowerCamera); Task 5: the
// compiled table (kRows) against the Task 4 override string and table.
// Every expected value is written here from the Task 1 brief's contracts, never computed by the code under test.
// LowerCamera is checked against an independent oracle built here in double: a right-handed look-at view for
// row-vector row-major matrices and a fixed perspective P, so "the camera moved down by r" is judged by rebuilding the
// view from the moved eye, not by re-running the brief's row arithmetic.
// Every CHECK stays on one line, so a FAIL line's number names one check.
// Built by run_doa2u_portrait_test.bat; prints "PASSED: N checks, 0 failures" (or FAILED) as its last line.

#include "../../src/doa4_doa2u_portrait.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

namespace {

namespace P = doa4::doa2u_portrait;
namespace eyes = doa4::doa2u_eyes;
using Rows = std::vector<P::Row>;

// The eyes header's types are reused, never re-declared; the row's field types are the brief's.
static_assert(std::is_same_v<P::Matrix, eyes::Matrix>);
static_assert(std::is_same_v<P::Vec3, eyes::Vec3>);
static_assert(std::is_same_v<decltype(P::Row{}.character), uint8_t>);
static_assert(std::is_same_v<decltype(P::Row{}.key), int32_t>);
static_assert(std::is_same_v<decltype(P::Row{}.raise_m), float>);

int g_checks = 0;
int g_failures = 0;
const char* g_case = "";

#define CHECK(cond)                                                                      \
  do {                                                                                   \
    ++g_checks;                                                                          \
    if (!(cond)) {                                                                       \
      ++g_failures;                                                                      \
      std::printf("FAIL [%s] line %d: %s\n", g_case, __LINE__, #cond);                   \
      std::fflush(stdout);                                                               \
    }                                                                                    \
  } while (0)

constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr float kInf = std::numeric_limits<float>::infinity();

uint32_t Bits(float f) { return std::bit_cast<uint32_t>(f); }
// Exactly this float, sign of zero included.
bool Is(float got, float want) { return Bits(got) == Bits(want); }
bool RowIs(const P::Row& r, int character, int key, float raise) {
  return r.character == character && r.key == key && Is(r.raise_m, raise);
}

// ---- RaiseFor ----

void CaseMinusOneRowOnly() {
  g_case = "raise_minus_one_row_only";
  const Rows rows{{7, -1, 0.031f}};
  CHECK(Is(P::RaiseFor(rows, 7, 0), 0.031f));
  CHECK(Is(P::RaiseFor(rows, 7, 42), 0.031f));
  CHECK(Is(P::RaiseFor(rows, 7, -1), 0.031f));
}

void CaseKeyRowWins() {
  g_case = "raise_key_row_wins";
  const Rows key_first{{7, 5, 0.02f}, {7, -1, 0.031f}};
  CHECK(Is(P::RaiseFor(key_first, 7, 5), 0.02f));
  CHECK(Is(P::RaiseFor(key_first, 7, 6), 0.031f));
  // The -1 row first in span order: the key row still wins (precedence is by kind, not by position).
  const Rows minus_one_first{{7, -1, 0.031f}, {7, 5, 0.02f}};
  CHECK(Is(P::RaiseFor(minus_one_first, 7, 5), 0.02f));
  CHECK(Is(P::RaiseFor(minus_one_first, 7, 6), 0.031f));
}

void CaseInvalidKeyRowFallsBack() {
  g_case = "raise_invalid_key_row_falls_back";
  const Rows nan_key{{7, 5, kNaN}, {7, -1, 0.031f}};
  CHECK(Is(P::RaiseFor(nan_key, 7, 5), 0.031f));
  const Rows big_key{{7, 5, 0.21f}, {7, -1, 0.031f}};
  CHECK(Is(P::RaiseFor(big_key, 7, 5), 0.031f));
  const Rows inf_key{{7, 5, -kInf}, {7, -1, 0.031f}};
  CHECK(Is(P::RaiseFor(inf_key, 7, 5), 0.031f));
  // An invalid key row with no -1 row: exactly +0.0f.
  const Rows lone_big_key{{7, 5, 0.21f}};
  CHECK(Is(P::RaiseFor(lone_big_key, 7, 5), 0.0f));
}

void CaseNoRow() {
  g_case = "raise_no_row";
  const Rows none{};
  CHECK(Is(P::RaiseFor(none, 7, 5), 0.0f));
  CHECK(Is(P::RaiseFor(none, 7, -1), 0.0f));
}

void CaseCharacterRange() {
  g_case = "raise_character_range";
  const Rows rows{{24, -1, 0.03f}, {25, -1, 0.04f}, {25, 5, 0.04f}};
  CHECK(Is(P::RaiseFor(rows, 24, 0), 0.03f));
  CHECK(Is(P::RaiseFor(rows, 25, 0), 0.0f));
  CHECK(Is(P::RaiseFor(rows, 25, 5), 0.0f));
  const Rows zero{{0, -1, 0.01f}};
  CHECK(Is(P::RaiseFor(zero, 0, 3), 0.01f));
}

void CaseInvalidMinusOneRows() {
  g_case = "raise_invalid_minus_one_rows";
  CHECK(Is(P::RaiseFor(Rows{{7, -1, kNaN}}, 7, 0), 0.0f));
  CHECK(Is(P::RaiseFor(Rows{{7, -1, kInf}}, 7, 0), 0.0f));
  CHECK(Is(P::RaiseFor(Rows{{7, -1, -kInf}}, 7, 0), 0.0f));
  CHECK(Is(P::RaiseFor(Rows{{7, -1, 0.21f}}, 7, 0), 0.0f));
  CHECK(Is(P::RaiseFor(Rows{{7, -1, -0.21f}}, 7, 0), 0.0f));
}

void CaseBoundAccepted() {
  g_case = "raise_bound_accepted";
  CHECK(Is(P::RaiseFor(Rows{{7, -1, -0.20f}}, 7, 0), -0.20f));
  CHECK(Is(P::RaiseFor(Rows{{7, -1, 0.20f}}, 7, 0), 0.20f));
  // The same bound on a key row (its validity may be a separate code path).
  CHECK(Is(P::RaiseFor(Rows{{7, 5, 0.20f}, {7, -1, 0.01f}}, 7, 5), 0.20f));
  CHECK(Is(P::RaiseFor(Rows{{7, 5, -0.20f}, {7, -1, 0.01f}}, 7, 5), -0.20f));
}

void CaseDuplicatesFirstCounts() {
  g_case = "raise_duplicates_first_counts";
  CHECK(Is(P::RaiseFor(Rows{{7, -1, 0.01f}, {7, -1, 0.02f}}, 7, 0), 0.01f));
  CHECK(Is(P::RaiseFor(Rows{{7, 5, 0.01f}, {7, 5, 0.02f}, {7, -1, 0.03f}}, 7, 5), 0.01f));
  // The first (7, 5) row counts even when invalid: it falls back to the -1 row, never to the second (7, 5) row.
  CHECK(Is(P::RaiseFor(Rows{{7, 5, kNaN}, {7, 5, 0.02f}, {7, -1, 0.03f}}, 7, 5), 0.03f));
}

void CaseOtherCharacterNeverAnswers() {
  g_case = "raise_other_character_never_answers";
  CHECK(Is(P::RaiseFor(Rows{{3, -1, 0.05f}}, 4, 0), 0.0f));
  CHECK(Is(P::RaiseFor(Rows{{3, 5, 0.05f}, {4, -1, 0.02f}}, 4, 5), 0.02f));
  CHECK(Is(P::RaiseFor(Rows{{3, 5, 0.05f}, {3, -1, 0.04f}, {4, -1, 0.02f}}, 4, 6), 0.02f));
}

// ---- The compiled table (Task 5: the Task 4 measured raises) ----

// The override string the Task 4 confirm runs used, verbatim from np_runs/d2u2lk/fix5/T4/override.txt (its one line
// without the LF; np_runs/d2u2lk/fix5/T5/koverride_check.py compares these bytes with the file's). The compiled rows must
// be exactly these rows, in this order, bit for bit.
constexpr std::string_view kOverride = "0=0.00741,2=0.00431,3=0.04809,4=0.00830,6=0.03600,8=0.02272,9=0.03711,24=0.04276";

// The compiled table: charId and r of each of the eight DOA2U character rows, written here as literals,
// never read from the code under test; the seven neck-less characters with DOA2U costumes (no row, ruling P41) and
// charId 10 (no DOA2U costumes) have none.
struct ExpectedRow {
  uint8_t character;
  float raise_m;
};
constexpr ExpectedRow kExpectedRows[] = {{0, 0.00741f}, {2, 0.00431f}, {3, 0.04809f}, {4, 0.00830f},
                                         {6, 0.03600f}, {8, 0.02272f}, {9, 0.03711f}, {24, 0.04276f}};
constexpr uint8_t kNoRowCharacters[] = {1, 5, 7, 12, 13, 17, 21, 10};

void CaseCompiledTableSize() {
  g_case = "compiled_table_size";
  CHECK(P::kRows.size() == 8);
}

// Every row is one RaiseFor would use: character 0..24, key -1 or 0..99, r finite, |r| <= 0.20 (float compare), r != 0.
void CaseCompiledTableRowsValid() {
  g_case = "compiled_table_rows_valid";
  for (const P::Row& r : P::kRows) {
    CHECK(r.character <= 24);
    CHECK(r.key == -1 || (0 <= r.key && r.key <= 99));
    CHECK(std::isfinite(r.raise_m));
    CHECK(!(std::fabs(r.raise_m) > 0.20f));
    CHECK(r.raise_m != 0.0f);
  }
}

// No two rows share (character, key): for each row, exactly one row (itself) has its pair.
void CaseCompiledTableUnique() {
  g_case = "compiled_table_unique";
  for (const P::Row& r : P::kRows) {
    int same = 0;
    for (const P::Row& q : P::kRows) same += (q.character == r.character && q.key == r.key) ? 1 : 0;
    CHECK(same == 1);
  }
}

// The compiled rows equal the override the confirm runs used: same count, and per row the same character, key and r bits.
void CaseCompiledTableEqualsOverride() {
  g_case = "compiled_table_equals_override";
  std::string why = "unset";
  const auto parsed = P::ParseOverride(kOverride, &why);
  CHECK(parsed.has_value());
  const Rows rows = parsed.value_or(Rows{});
  CHECK(rows.size() == P::kRows.size());
  for (size_t i = 0; i < rows.size() && i < P::kRows.size(); ++i)
    CHECK(RowIs(P::kRows[i], rows[i].character, rows[i].key, rows[i].raise_m));
}

// RaiseFor over the compiled table: each character row answers its r for key -1 and for key 3 (no key row exists, so
// key 3 checks the fallback to the -1 row only); the characters without a row answer 0.
void CaseCompiledTableRaiseFor() {
  g_case = "compiled_table_raise_for";
  for (const ExpectedRow& e : kExpectedRows) {
    CHECK(Is(P::RaiseFor(P::kRows, e.character, -1), e.raise_m));
    CHECK(Is(P::RaiseFor(P::kRows, e.character, 3), e.raise_m));
  }
  for (const uint8_t c : kNoRowCharacters) {
    CHECK(Is(P::RaiseFor(P::kRows, c, -1), 0.0f));
    CHECK(Is(P::RaiseFor(P::kRows, c, 3), 0.0f));
  }
}

// ---- ParseOverride ----

#define REFUSES(text_, bad_)                                                             \
  do {                                                                                   \
    std::string why = "unset";                                                           \
    const auto got = P::ParseOverride(text_, &why);                                      \
    CHECK(!got.has_value());                                                             \
    CHECK(why == std::string(bad_));                                                     \
  } while (0)

void CaseParseAccepts() {
  g_case = "parse_accepts";
  const auto one = P::ParseOverride("7=0.031", nullptr);
  CHECK(one.has_value() && one->size() == 1 && RowIs((*one)[0], 7, -1, 0.031f));
  const auto two = P::ParseOverride("7.5=0.02,3=-0.01", nullptr);
  CHECK(two.has_value() && two->size() == 2 && RowIs((*two)[0], 7, 5, 0.02f) && RowIs((*two)[1], 3, -1, -0.01f));
  const auto top = P::ParseOverride("24.99=0.2", nullptr);
  CHECK(top.has_value() && top->size() == 1 && RowIs((*top)[0], 24, 99, 0.2f));
  const auto low = P::ParseOverride("0=0.01,7.0=-0.2", nullptr);
  CHECK(low.has_value() && low->size() == 2 && RowIs((*low)[0], 0, -1, 0.01f) && RowIs((*low)[1], 7, 0, -0.2f));
  std::string why = "unset";
  const auto empty = P::ParseOverride("", &why);
  CHECK(empty.has_value() && empty->empty());
}

void CaseParseRefuses() {
  g_case = "parse_refuses";
  REFUSES("25=0.01", "25=0.01");
  REFUSES("7.100=0.01", "7.100=0.01");
  REFUSES("7.-1=0.01", "7.-1=0.01");
  REFUSES("7=nan", "7=nan");
  REFUSES("7=inf", "7=inf");
  REFUSES("7=0.3", "7=0.3");
  REFUSES("7=0.2000001", "7=0.2000001");
  REFUSES("7=-0.2000001", "7=-0.2000001");
  REFUSES("7=1e999", "7=1e999");
  REFUSES("7=", "7=");
  REFUSES("=0.1", "=0.1");
  REFUSES("7=0.01,", "");
  REFUSES("7=0.01,,3=0.02", "");
  REFUSES("x=0.1", "x=0.1");
  REFUSES("7=0.1abc", "7=0.1abc");
  REFUSES("3=0.01,25=0.02", "25=0.02");
  // A refusal with no reason pointer does not crash.
  CHECK(!P::ParseOverride("25=0.01", nullptr).has_value());
}

// ---- RaiseApplies ----

void CaseRaiseApplies() {
  g_case = "raise_applies";
  CHECK(P::RaiseApplies(true, true, 0.03f));
  CHECK(!P::RaiseApplies(false, true, 0.03f));
  CHECK(!P::RaiseApplies(true, false, 0.03f));
  CHECK(!P::RaiseApplies(true, true, 0.0f));
  CHECK(!P::RaiseApplies(true, true, -0.0f));
  CHECK(P::RaiseApplies(true, true, -0.03f));
}

// ---- LowerCamera, against an independent oracle ----

using V3d = std::array<double, 3>;
using M4d = std::array<double, 16>;

V3d Sub(const V3d& a, const V3d& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double Dot(const V3d& a, const V3d& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3d Cross(const V3d& a, const V3d& b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
V3d Normalize(const V3d& a) {
  const double n = std::sqrt(Dot(a, a));
  return {a[0] / n, a[1] / n, a[2] / n};
}

// Right-handed look-at, row-vector form (p_view = p_world * V), up = (0, 1, 0).
M4d LookAt(const V3d& eye, const V3d& aim) {
  const V3d z = Normalize(Sub(eye, aim));
  const V3d x = Normalize(Cross({0.0, 1.0, 0.0}, z));
  const V3d y = Cross(z, x);
  return {x[0], y[0], z[0], 0.0, x[1], y[1], z[1], 0.0, x[2], y[2], z[2], 0.0,
          -Dot(x, eye), -Dot(y, eye), -Dot(z, eye), 1.0};
}

// Right-handed perspective, row-vector form: fov y 60 degrees, aspect 16:9, near 0.1, far 100.
M4d Perspective() {
  const double ys = 1.0 / std::tan(30.0 * 3.14159265358979323846 / 180.0);
  const double xs = ys / (16.0 / 9.0);
  const double zn = 0.1, zf = 100.0;
  return {xs, 0.0, 0.0, 0.0, 0.0, ys, 0.0, 0.0, 0.0, 0.0, zf / (zn - zf), -1.0, 0.0, 0.0, zn * zf / (zn - zf), 0.0};
}

M4d Mul(const M4d& a, const M4d& b) {
  M4d out{};
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j) {
      double s = 0.0;
      for (int k = 0; k < 4; ++k) s += a[i * 4 + k] * b[k * 4 + j];
      out[i * 4 + j] = s;
    }
  return out;
}

P::Matrix ToFloat(const M4d& m) {
  P::Matrix out{};
  for (int i = 0; i < 16; ++i) out[i] = static_cast<float>(m[i]);
  return out;
}

double MaxDiff(const P::Matrix& got, const M4d& want) {
  double worst = 0.0;
  for (int i = 0; i < 16; ++i) worst = std::fmax(worst, std::fabs(double(got[i]) - want[i]));
  return worst;
}

// NDC y of the world point (x, y, z) through a view-projection (row-vector: clip = (x, y, z, 1) * VP).
double NdcY(const P::Matrix& vp, double x, double y, double z) {
  const double cy = x * vp[1] + y * vp[5] + z * vp[9] + vp[13];
  const double cw = x * vp[3] + y * vp[7] + z * vp[11] + vp[15];
  return cy / cw;
}

bool SameWords(const void* a, const void* b, size_t floats) { return std::memcmp(a, b, floats * sizeof(float)) == 0; }

void CaseLowerLevel() {
  g_case = "lower_level";
  const M4d proj = Perspective();
  const M4d v0 = LookAt({0.0, 1.0, 3.0}, {0.0, 1.0, 0.0});
  P::Vec3 eye{0.0f, 1.0f, 3.0f}, aim{0.0f, 1.0f, 0.0f};
  P::Matrix view = ToFloat(v0), vp = ToFloat(Mul(v0, proj));
  const P::Vec3 eye0 = eye, aim0 = aim;
  const P::Matrix view0 = view, vp0 = vp;
  CHECK(view0[4] == 0.0f && view0[5] == 1.0f && view0[0] == 1.0f);  // precondition: rows 0 and 1 differ
  P::LowerCamera(0.05f, eye, aim, view, vp);
  CHECK(eye[1] == 1.0f - 0.05f);
  CHECK(aim[1] == 1.0f - 0.05f);
  CHECK(std::fabs(eye[1] - 0.95f) <= 1e-6f && std::fabs(aim[1] - 0.95f) <= 1e-6f);
  CHECK(Bits(eye[0]) == Bits(eye0[0]) && Bits(eye[2]) == Bits(eye0[2]));
  CHECK(Bits(aim[0]) == Bits(aim0[0]) && Bits(aim[2]) == Bits(aim0[2]));
  const M4d v1 = LookAt({0.0, 0.95, 3.0}, {0.0, 0.95, 0.0});
  CHECK(MaxDiff(view, v1) <= 1e-6);
  CHECK(MaxDiff(vp, Mul(v1, proj)) <= 1e-5);
  CHECK(SameWords(view.data(), view0.data(), 12));
  CHECK(SameWords(vp.data(), vp0.data(), 12));
  // The face point rises on screen: larger NDC y (pixel row (1 - ndc_y) / 2 * height falls).
  CHECK(NdcY(vp, 0.0, 1.0, 0.0) > NdcY(vp0, 0.0, 1.0, 0.0));
}

void CaseLowerTilted() {
  g_case = "lower_tilted";
  const M4d proj = Perspective();
  const M4d v0 = LookAt({0.4, 1.6, 2.5}, {0.0, 1.0, 0.0});
  P::Vec3 eye{0.4f, 1.6f, 2.5f}, aim{0.0f, 1.0f, 0.0f};
  P::Matrix view = ToFloat(v0), vp = ToFloat(Mul(v0, proj));
  const P::Vec3 eye0 = eye, aim0 = aim;
  const P::Matrix view0 = view, vp0 = vp;
  // Preconditions: view row 1 has non-zero entries in more than one column; VP row 1 column 3 is non-zero.
  CHECK((view0[4] != 0.0f) + (view0[5] != 0.0f) + (view0[6] != 0.0f) >= 2);
  CHECK(vp0[7] != 0.0f);
  const float r = 0.05f;
  P::LowerCamera(r, eye, aim, view, vp);
  CHECK(eye[1] == 1.6f - r && aim[1] == 1.0f - r);
  CHECK(Bits(eye[0]) == Bits(eye0[0]) && Bits(eye[2]) == Bits(eye0[2]));
  CHECK(Bits(aim[0]) == Bits(aim0[0]) && Bits(aim[2]) == Bits(aim0[2]));
  const M4d v1 = LookAt({0.4, 1.55, 2.5}, {0.0, 0.95, 0.0});
  CHECK(MaxDiff(view, v1) <= 1e-6);
  CHECK(MaxDiff(vp, Mul(v1, proj)) <= 1e-5);
  CHECK(SameWords(view.data(), view0.data(), 12));
  CHECK(SameWords(vp.data(), vp0.data(), 12));
  CHECK(NdcY(vp, 0.0, 1.0, 0.0) > NdcY(vp0, 0.0, 1.0, 0.0));
}

void CaseLowerZeroIsBitExact() {
  g_case = "lower_zero_is_bit_exact";
  const M4d proj = Perspective();
  const M4d v0 = LookAt({0.4, 1.6, 2.5}, {0.0, 1.0, 0.0});
  for (const float r : {0.0f, -0.0f}) {
    P::Vec3 eye{0.4f, 1.6f, 2.5f}, aim{0.0f, 1.0f, 0.0f};
    P::Matrix view = ToFloat(v0), vp = ToFloat(Mul(v0, proj));
    view[12] = -0.0f;  // row 3 holds -0.0f; row 1 [0] is +0.0f, so -0.0f + 0.0f * x would turn it into +0.0f
    vp[5] = kNaN;      // a NaN in row 1: 0.0f * NaN would write a NaN into row 3
    CHECK(!std::signbit(view[4]) && view[4] == 0.0f);  // precondition
    const P::Vec3 eye0 = eye, aim0 = aim;
    const P::Matrix view0 = view, vp0 = vp;
    P::LowerCamera(r, eye, aim, view, vp);
    CHECK(SameWords(view.data(), view0.data(), 16));
    CHECK(SameWords(vp.data(), vp0.data(), 16));
    CHECK(SameWords(eye.data(), eye0.data(), 3) && SameWords(aim.data(), aim0.data(), 3));
  }
}

// Added after the mutation round (survivors 28 and 39): the brief's grammar refuses c = 25 in the "c.k=r" form too,
// and an item without '=' (neither "c=r" nor "c.k=r").
void CaseParseRefusesMore() {
  g_case = "parse_refuses_more";
  REFUSES("25.3=0.01", "25.3=0.01");
  REFUSES("0", "0");
  REFUSES("3=0.01,0", "0");
  // Ruling P11 (the Task 1 review's Minor M1): c and k past their ranges by many digits; an int overflow must not wrap
  // into range (4294967303 = 2^32 + 7, 4294967301 = 2^32 + 5).
  REFUSES("4294967303=0.01", "4294967303=0.01");
  REFUSES("7.4294967301=0.01", "7.4294967301=0.01");
}

// ---- Task 2: the package key (ruling P7) ----

void CaseKeyFromName() {
  g_case = "key_from_name";
  CHECK(P::KeyFromName("doa2u/zac00 zac00-pv.tpr") == 0);  // the play_5 log's name; "doa2u" holds a digit first
  CHECK(P::KeyFromName("doa2u/kor15 kor15-pv.tpr") == 15);
  CHECK(P::KeyFromName("gen99-pv.tpr") == 99);
  CHECK(P::KeyFromName("07-pv.tpr") == 7);                 // an empty prefix
  CHECK(P::KeyFromName("neckA") == -1);
  CHECK(P::KeyFromName("") == -1);
  CHECK(P::KeyFromName("-pv.tpr") == -1);
  CHECK(P::KeyFromName("zac00-ed.tpr") == -1);
  CHECK(P::KeyFromName("zac1-pv.tpr") == -1);              // one digit is not NN
  CHECK(P::KeyFromName("zac100-pv.tpr") == -1);            // three digits: not read as 00
  CHECK(P::KeyFromName("zac0x-pv.tpr") == -1);
  CHECK(P::KeyFromName("zac03-pv.tpr.bak") == -1);
}

void CaseKeyFromNames() {
  g_case = "key_from_names";
  bool conflict = true;
  const std::vector<std::string> one = {"doa2u/zac03 zac03-pv.tpr"};
  CHECK(P::KeyFromNames(one, &conflict) == 3 && !conflict);
  const std::vector<std::string> same = {"doa2u/zac03 zac03-pv.tpr", "doa2u/zak03 zak03-pv.tpr"};
  conflict = true;
  CHECK(P::KeyFromNames(same, &conflict) == 3 && !conflict);
  const std::vector<std::string> differ = {"doa2u/zac03 zac03-pv.tpr", "doa2u/zac04 zac04-pv.tpr"};
  conflict = false;
  CHECK(P::KeyFromNames(differ, &conflict) == -1 && conflict);
  const std::vector<std::string> later = {"neckA", "doa2u/zac04 zac04-pv.tpr"};  // -1 then 4: they disagree
  conflict = false;
  CHECK(P::KeyFromNames(later, &conflict) == -1 && conflict);
  const std::vector<std::string> none = {"neckA"};
  conflict = true;
  CHECK(P::KeyFromNames(none, &conflict) == -1 && !conflict);
  const std::vector<std::string> empty;
  conflict = true;
  CHECK(P::KeyFromNames(empty, &conflict) == -1 && !conflict);
}

// ---- Task 2: the instrument line's eye row (BoxEyeRow) ----

void CaseBoxEyeRow() {
  g_case = "box_eye_row";
  // view = identity; view_proj: x * 1, y * 2, z * 1, w = z (row-vector: clip = (x, y, z, 1) * VP).
  P::Matrix identity{};
  identity[0] = identity[5] = identity[10] = identity[15] = 1.0f;
  P::Matrix vp{};
  vp[0] = 1.0f;
  vp[5] = 2.0f;
  vp[10] = 1.0f;
  vp[11] = 1.0f;
  // mid (0, 0.5, 2): clip.y = 1, clip.w = 2, ndc_y = 0.5; box y 100, h 200: eye_px = 100 + (1 - 0.5) / 2 * 200 = 150.
  // raised 0.01: clip.y = 1.02, ndc_y = 0.51, eye_px = 100 + 0.49 / 2 * 200 = 149; px_per_m = (150 - 149) / 0.01 = 100.
  // depth = view-space z = 2 (identity view).
  const auto a = P::BoxEyeRow({0.0f, 0.5f, 2.0f}, identity, vp, 100.0f, 200.0f);
  CHECK(a.ndc_y && std::fabs(*a.ndc_y - 0.5f) <= 1e-5f);
  CHECK(a.eye_px && std::fabs(*a.eye_px - 150.0f) <= 1e-3f);
  CHECK(a.px_per_m && std::fabs(*a.px_per_m - 100.0f) <= 1e-2f);
  CHECK(a.depth && std::fabs(*a.depth - 2.0f) <= 1e-6f);
  // view row 3 = (0, 0, 5): depth = 2 + 5 = 7, the rest unchanged (the clip comes from view_proj alone).
  P::Matrix moved = identity;
  moved[14] = 5.0f;
  const auto b = P::BoxEyeRow({0.0f, 0.5f, 2.0f}, moved, vp, 100.0f, 200.0f);
  CHECK(b.depth && std::fabs(*b.depth - 7.0f) <= 1e-6f);
  CHECK(b.eye_px && std::fabs(*b.eye_px - 150.0f) <= 1e-3f);
  // box y 40, h 80, mid (0, -0.25, 1): clip.y = -0.5, w = 1, ndc_y = -0.5, eye_px = 40 + 1.5 / 2 * 80 = 100;
  // raised: clip.y = -0.48, eye_px = 40 + 1.48 / 2 * 80 = 99.2; px_per_m = 0.8 / 0.01 = 80.
  const auto c = P::BoxEyeRow({0.0f, -0.25f, 1.0f}, identity, vp, 40.0f, 80.0f);
  CHECK(c.ndc_y && std::fabs(*c.ndc_y + 0.5f) <= 1e-5f);
  CHECK(c.eye_px && std::fabs(*c.eye_px - 100.0f) <= 1e-3f);
  CHECK(c.px_per_m && std::fabs(*c.px_per_m - 80.0f) <= 1e-2f);
  // w = 0 (mid z = 0): eye_px, ndc_y, px_per_m not computable; depth still is (0).
  const auto d = P::BoxEyeRow({0.0f, 0.5f, 0.0f}, identity, vp, 100.0f, 200.0f);
  CHECK(!d.ndc_y && !d.eye_px && !d.px_per_m);
  CHECK(d.depth && *d.depth == 0.0f);
  // a NaN in the midpoint: nothing computable
  const auto e = P::BoxEyeRow({kNaN, 0.5f, 2.0f}, identity, vp, 100.0f, 200.0f);
  CHECK(!e.ndc_y && !e.eye_px && !e.px_per_m && !e.depth);
}

// ---- DOA3 Task 6: portrait collision guard (IsDoa2uNames) ----

void TestDoa3NeckPackageGetsZeroPortraitRaise() {
  g_case = "doa3_neck_package_gets_zero_portrait_raise";
  const std::vector<std::string> doa2u_one = {"doa2u/bas00 bas00-pv.tpr"};
  const std::vector<std::string> doa2u_two = {"doa2u/bas00 bas00-pv.tpr", "doa2u/bas01 bas00-pv.tpr"};
  const std::vector<std::string> doa3_one = {"doa3/bas00 bas00-pv.tpr"};
  const std::vector<std::string> mixed = {"doa2u/bas00 bas00-pv.tpr", "doa3/bas00 bas00-pv.tpr"};
  const std::vector<std::string> empty;
  const std::vector<std::string> bare = {"bas00-pv.tpr"};
  const std::vector<std::string> prefix_only = {"doa2u_old/bas00 bas00-pv.tpr"};
  const std::vector<std::string> no_slash = {"doa2u"};
  CHECK(P::IsDoa2uNames(doa2u_one));
  CHECK(P::IsDoa2uNames(doa2u_two));
  CHECK(!P::IsDoa2uNames(doa3_one));
  CHECK(!P::IsDoa2uNames(mixed));
  CHECK(!P::IsDoa2uNames(empty));
  CHECK(!P::IsDoa2uNames(bare));
  CHECK(!P::IsDoa2uNames(prefix_only));
  CHECK(!P::IsDoa2uNames(no_slash));
  // Precondition: Bass (char 9) has a non-zero row in kRows, which DOA3 packages must not inherit via IsDoa2uNames.
  CHECK(P::RaiseFor(P::kRows, 9, 0) != 0.0f);
}

void TestDoa3PortraitTableAndNames() {
  g_case = "doa3_portrait_table_and_names";
  const std::vector<std::string> doa3_one = {"doa3/kte00 kte00-pv.tpr"};
  const std::vector<std::string> doa3_two = {"doa3/kte00 kte00-pv.tpr", "doa3/kte01 kte01-pv.tpr"};
  const std::vector<std::string> doa2u_one = {"doa2u/ein00 ein00-pv.tpr"};
  const std::vector<std::string> mixed = {"doa2u/ein00 ein00-pv.tpr", "doa3/kte00 kte00-pv.tpr"};
  const std::vector<std::string> empty;
  const std::vector<std::string> prefix_only = {"doa3_old/kte00 kte00-pv.tpr"};
  const std::vector<std::string> no_slash = {"doa3"};
  CHECK(P::IsDoa3Names(doa3_one));
  CHECK(P::IsDoa3Names(doa3_two));
  CHECK(!P::IsDoa3Names(doa2u_one));
  CHECK(!P::IsDoa3Names(mixed));
  CHECK(!P::IsDoa3Names(empty));
  CHECK(!P::IsDoa3Names(prefix_only));
  CHECK(!P::IsDoa3Names(no_slash));
  CHECK(P::kDoa3Rows.size() == 12);
  for (const P::Row& r : P::kDoa3Rows) {
    CHECK(r.character <= 24);
    CHECK(r.key == -1 || (0 <= r.key && r.key <= 99));
    CHECK(std::isfinite(r.raise_m));
    CHECK(!(std::fabs(r.raise_m) > 0.20f));
    CHECK(r.raise_m != 0.0f);
  }
  // Measured DOA3 raises: Ein (3), Jann Lee (2), Bass default (9,0) vs bas01 (9,1), Hayate (11), Lei Fang (12),
  // Brad Wong (19); neck-less characters without offsets (5, 13, 20, 21) get 0.
  CHECK(Is(P::RaiseFor(P::kDoa3Rows, 2, 0), 0.00431f));
  CHECK(Is(P::RaiseFor(P::kDoa3Rows, 3, 0), 0.04809f));
  CHECK(Is(P::RaiseFor(P::kDoa3Rows, 9, 0), 0.03711f));
  CHECK(Is(P::RaiseFor(P::kDoa3Rows, 9, 1), 0.05168f));
  CHECK(Is(P::RaiseFor(P::kDoa3Rows, 11, 0), 0.02136f));
  CHECK(Is(P::RaiseFor(P::kDoa3Rows, 12, 0), -0.00239f));
  CHECK(Is(P::RaiseFor(P::kDoa3Rows, 19, 0), 0.00493f));
  CHECK(Is(P::RaiseFor(P::kDoa3Rows, 5, 0), 0.0f));
  CHECK(Is(P::RaiseFor(P::kDoa3Rows, 13, 0), 0.0f));
  CHECK(Is(P::RaiseFor(P::kDoa3Rows, 20, 0), 0.0f));
  CHECK(Is(P::RaiseFor(P::kDoa3Rows, 21, 0), 0.0f));
}

struct Case {
  const char* name;
  void (*run)();
};

const Case kCases[] = {
    {"raise_minus_one_row_only", CaseMinusOneRowOnly},
    {"raise_key_row_wins", CaseKeyRowWins},
    {"raise_invalid_key_row_falls_back", CaseInvalidKeyRowFallsBack},
    {"raise_no_row", CaseNoRow},
    {"raise_character_range", CaseCharacterRange},
    {"raise_invalid_minus_one_rows", CaseInvalidMinusOneRows},
    {"raise_bound_accepted", CaseBoundAccepted},
    {"raise_duplicates_first_counts", CaseDuplicatesFirstCounts},
    {"raise_other_character_never_answers", CaseOtherCharacterNeverAnswers},
    {"compiled_table_size", CaseCompiledTableSize},
    {"compiled_table_rows_valid", CaseCompiledTableRowsValid},
    {"compiled_table_unique", CaseCompiledTableUnique},
    {"compiled_table_equals_override", CaseCompiledTableEqualsOverride},
    {"compiled_table_raise_for", CaseCompiledTableRaiseFor},
    {"parse_accepts", CaseParseAccepts},
    {"parse_refuses", CaseParseRefuses},
    {"raise_applies", CaseRaiseApplies},
    {"lower_level", CaseLowerLevel},
    {"lower_tilted", CaseLowerTilted},
    {"lower_zero_is_bit_exact", CaseLowerZeroIsBitExact},
    {"parse_refuses_more", CaseParseRefusesMore},
    {"key_from_name", CaseKeyFromName},
    {"key_from_names", CaseKeyFromNames},
    {"box_eye_row", CaseBoxEyeRow},
    {"doa3_neck_package_gets_zero_portrait_raise", TestDoa3NeckPackageGetsZeroPortraitRaise},
    {"doa3_portrait_table_and_names", TestDoa3PortraitTableAndNames},
};

}  // namespace

int main() {
  for (const auto& c : kCases) {
    std::printf("== %s\n", c.name);
    std::fflush(stdout);
    c.run();
  }
  if (g_failures == 0)
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  else
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
