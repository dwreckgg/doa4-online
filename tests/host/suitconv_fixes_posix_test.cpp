// Portable whole-suit test of the suit converter (Wave 1+2 / kX044, originally X040 Task 10 / X041 Task 8 / X042 Task 6 /
// X043): the same bytes on every PC. It includes no Windows header on any platform, so clang-cl builds it on Windows
// (run_suitconv_fixes_posix_test.bat) and g++ / clang++ builds it on Linux from the same sources; every suit the converter
// makes must have the sizes and SHA-1s of the recipe table's kSuits pins (out_tpr_* / out_cat_*, the approved Wave 1+2 /
// kX044 files) on both.
//
// Environment variables, both optional and read-only: DOA4_SUITCONV_DISC (the DOAX2 image or an extracted folder) and
// DOA4_SUITCONV_GAME_DIR (the DOA4 game folder). With both set: the inputs are opened with the import's own tables
// (CheckedDiscEntries / CheckedGameEntries, the 0.4.0/0.4.2 fix entries included), CheckDisc and CheckGame must say kOk
// with nothing mismatched, and all 327 suits are converted at Level::kX044 in table order. Each converted suit prints
//   <girl> <design> <colour> <tpr sha1> <cat sha1>
// (the SHA-1s are those of the converted bytes, never the pins), then a line "time <stem> <seconds>"; the
// first form is the same text on every PC, so two logs can be compared. With neither set the section is skipped; with
// only one set (an empty value counts as set) the run FAILS. The table checks run always.
// Last lines: "skipped sections: K", then "PASSED: N checks, 0 failures" or "FAILED: N checks, M failures" (exit 1).

#include "../../src/doa4_gamefiles.h"
#include "../../src/doa4_suitconv.h"
#include "../../src/doa4_suitconv_inputs.h"
#include "../../src/doa4_suitconv_recipe.h"
#include "../../src/doa4_suits_picks.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace doa4::suitconv;

static int g_checks = 0;
static int g_failures = 0;
static int g_skipped = 0;

// One check; a failed one prints "FAIL <the text>".
static bool Check(bool ok, const char* fmt, ...) {
  ++g_checks;
  if (ok) return true;
  ++g_failures;
  std::printf("FAIL ");
  va_list args;
  va_start(args, fmt);
  std::vprintf(fmt, args);
  va_end(args);
  std::printf("\n");
  std::fflush(stdout);
  return false;
}

static std::string Stem(size_t i, const SuitRecipe& s) {
  std::string stem = std::string(s.design) + "_" + std::to_string(s.colour);
  if (i < std::size(doa4::suits::picks::kRows)) {
    const char* tag = doa4::suits::picks::kRows[i].file_tag;
    if (tag && tag[0] != '\0') {
      stem += '_';
      stem += tag;
    }
  }
  return stem;
}

static bool IsSha1Hex(const char* s) {
  return s && std::strlen(s) == 40 && std::strspn(s, "0123456789abcdef") == 40;
}

// The table itself: 346 rows, 346 different disambiguated stems, every row with a girl and with usable pins.
static void TestTable() {
  Check(Suits().size() == 346, "table: %zu suits, want 346", Suits().size());
  Check(std::size(doa4::suits::picks::kRows) == 346, "table: %zu picks rows, want 346",
        std::size(doa4::suits::picks::kRows));
  std::set<std::string> stems;
  for (size_t i = 0; i < Suits().size(); ++i) {
    const SuitRecipe& s = Suits()[i];
    const std::string stem = Stem(i, s);
    stems.insert(stem);
    Check(FindGirl(s.girl) != nullptr, "table %s: no girl '%s'", stem.c_str(), s.girl);
    Check(s.out_tpr_size > 0 && IsSha1Hex(s.out_tpr_sha1), "table %s: the .tpr pin is not a size and 40 hex digits",
          stem.c_str());
    Check(s.out_cat_size > 0 && IsSha1Hex(s.out_cat_sha1), "table %s: the .cat pin is not a size and 40 hex digits",
          stem.c_str());
  }
  Check(stems.size() == 346, "table: %zu different file stems, want 346", stems.size());
}

static bool CheckSide(const char* side, const InputCheck& c) {
  for (const std::string& label : c.mismatched) std::printf("  %s mismatched: %s\n", side, label.c_str());
  return Check(c.status == InputStatus::kOk && c.mismatched.empty(),
               "inputs: the %s check has status %d, %zu mismatched, %s", side, static_cast<int>(c.status),
               c.mismatched.size(), c.detail.c_str());
}

static void CheckFile(const std::string& name, size_t size, const std::string& sha1, uint64_t want_size,
                      const char* want_sha1) {
  Check(size == want_size, "suit %s: %zu bytes, want %llu", name.c_str(), size,
        static_cast<unsigned long long>(want_size));
  Check(sha1 == want_sha1, "suit %s: sha1 %s, want %s", name.c_str(), sha1.c_str(), want_sha1);
}

// One suit: converts, prints its line and checks both files. False (with one failed check) when it does not convert.
static bool ConvertOne(InputSet& set, size_t i, const SuitRecipe& suit) {
  const std::string stem = Stem(i, suit);
  const auto start = std::chrono::steady_clock::now();
  ConvertFailure failure;
  std::optional<SuitOutput> out;
  const GirlRecipe* girl = FindGirl(suit.girl);
  if (!girl) return Check(false, "suit %s: no girl '%s'", stem.c_str(), suit.girl);
  try {
    const SuitInputs in = ReadSuitInputs(set, suit, *girl);
    out = ConvertSuit(suit, *girl, in, Level::kX044, nullptr, nullptr, &failure);
  } catch (const std::exception& e) {
    return Check(false, "suit %s: did not convert, exception: %s", stem.c_str(), e.what());
  }
  if (!out) {
    return Check(false, "suit %s: did not convert, stage %s: %s", stem.c_str(), failure.stage.c_str(),
                 failure.what.c_str());
  }
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  const std::string tpr = doa4::gamefiles::Sha1Hex(out->tpr.data(), out->tpr.size());
  const std::string cat = doa4::gamefiles::Sha1Hex(out->cat.data(), out->cat.size());
  std::printf("%s %s %d %s %s\n", suit.girl, suit.design, suit.colour, tpr.c_str(), cat.c_str());
  std::printf("time %s %.2f\n", stem.c_str(), seconds);
  std::fflush(stdout);
  Check(out->tpr.size() <= girl->budget_tpr, "suit %s.tpr: %zu bytes exceeds budget %llu", stem.c_str(),
        out->tpr.size(), static_cast<unsigned long long>(girl->budget_tpr));
  Check(out->cat.size() <= girl->budget_cat, "suit %s.cat: %zu bytes exceeds budget %llu", stem.c_str(),
        out->cat.size(), static_cast<unsigned long long>(girl->budget_cat));
  CheckFile(stem + ".tpr", out->tpr.size(), tpr, suit.out_tpr_size, suit.out_tpr_sha1);
  CheckFile(stem + ".cat", out->cat.size(), cat, suit.out_cat_size, suit.out_cat_sha1);
  return true;
}

static void TestAllSuits() {
  const char* disc = std::getenv("DOA4_SUITCONV_DISC");
  const char* game = std::getenv("DOA4_SUITCONV_GAME_DIR");
  if (!disc && !game) {
    std::printf("all_suits_x044: SKIPPED (DOA4_SUITCONV_DISC and DOA4_SUITCONV_GAME_DIR unset)\n");
    ++g_skipped;
    return;
  }
  if (!Check(disc && game, "inputs: only %s is set; set both or neither",
             disc ? "DOA4_SUITCONV_DISC" : "DOA4_SUITCONV_GAME_DIR")) {
    return;
  }
  std::string error;
  const std::unique_ptr<InputSet> set =
      InputSet::Open(fs::path(disc), fs::path(game), CheckedDiscEntries(), CheckedGameEntries(), &error);
  if (!Check(set != nullptr, "inputs: Open: %s", error.c_str())) return;
  const CancelToken cancel;
  const bool disc_ok = CheckSide("disc", set->CheckDisc(cancel, {}));
  const bool game_ok = CheckSide("game", set->CheckGame(cancel, {}));
  if (!disc_ok || !game_ok) return;
  int converted = 0;
  for (size_t i = 0; i < Suits().size(); ++i) {
    if (ConvertOne(*set, i, Suits()[i])) ++converted;
  }
  // the literal, not the table's size or the loop's bound: a loop that stops early must not end green
  Check(converted == 346, "count: %d suits converted, want 346", converted);
}

int main() {
  TestTable();
  TestAllSuits();
  std::printf("skipped sections: %d\n", g_skipped);
  if (g_failures) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  return 0;
}
