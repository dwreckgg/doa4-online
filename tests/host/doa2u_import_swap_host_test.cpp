// Host test of the DOA2U one-pick import's swap at start (src/doa4_doa2u_import_swap.h, one-pick plan Task 4): the M
// check's table (the same rows importer.py's three-line comparison answers, ruling R1), one row per row of the swap
// table (spec 4.5), the costumes_old name clash, the folders made when absent, the refusals of a non-folder N or C or a
// folder M, the rename that fails after C went to the archive (moved back; and when the move back fails too, the text
// says where C is), a held file in C (Windows only), and what the swap never touches. Each row's user data is its own
// fresh folder under %TEMP%\doa4_doa2u_import_swap_test\data-<stamp>\<row>; the data folder is removed when every check
// passed. Each group prints "group <name>" (flushed) before its checks; a failed check prints
// "FAIL <file>:<line>: <expr>". Prints "PASSED: N checks, 0 failures" (or FAILED) as its last line.

#include "../../src/doa4_doa2u_import_swap.h"
#include "../../src/doa4_gamefiles.h"  // Sha1Hex, for the marker of a manifest made here

#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      std::fflush(stdout);                                        \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

namespace imp = doa4::doa2u_import;
namespace fs = std::filesystem;

namespace {

fs::path g_data;

void Group(const char* name) {
  std::printf("group %s\n", name);
  std::fflush(stdout);
}

// SHA-1("abc"), the FIPS 180 example: an oracle that does not come from the code under test.
const std::string kAbcHex = "a9993e364706816aba3e25717850c26c9cd0d89d";
const std::string kStamp = "20261128-130000";

std::string ReadAll(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  if (!in) return "<missing>";
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool WriteAll(const fs::path& p, const std::string& data) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(data.data(), std::streamsize(data.size()));
  return bool(out);
}

bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// A fresh user data folder for one row (removed first, so an earlier failed row leaves nothing for this one).
fs::path Row(const char* name) {
  const fs::path dir = g_data / name;
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir, ec);
  return dir;
}

struct Paths {
  fs::path ud, work, N, M, costumes, C, old;
  explicit Paths(const fs::path& u)
      : ud(u),
        work(u / "costumes_work"),
        N(u / "costumes_work" / "doa2u.new"),
        M(u / "costumes_work" / "doa2u.ready"),
        costumes(u / "costumes"),
        C(u / "costumes" / "doa2u"),
        old(u / "costumes_old") {}
};

// N: manifest.txt = "abc" and new.txt. C: old.txt.
void MakeN(const Paths& p) {
  WriteAll(p.N / "manifest.txt", "abc");
  WriteAll(p.N / "new.txt", "the new library");
}
void MakeC(const Paths& p) { WriteAll(p.C / "old.txt", "the old library"); }
void MakeGoodM(const Paths& p) { WriteAll(p.M, kAbcHex + "\n"); }

// Every path under `root` (relative, generic form) with a file's bytes, or "<dir>".
std::map<std::string, std::string> Snap(const fs::path& root) {
  std::map<std::string, std::string> out;
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator();
       it.increment(ec)) {
    const std::string rel = fs::relative(it->path(), root, ec).generic_string();
    out[rel] = it->is_directory(ec) ? std::string("<dir>") : ReadAll(it->path());
  }
  return out;
}

struct Log {
  std::vector<std::string> lines;
  std::function<void(const std::string&)> Fn() {
    return [this](const std::string& l) { lines.push_back(l); };
  }
  bool Any(const std::string& part) const {
    for (const auto& l : lines)
      if (Has(l, part)) return true;
    return false;
  }
};

imp::SwapSeams Fixed() {
  imp::SwapSeams s;
  s.stamp = [] { return kStamp; };
  return s;
}

// ---- R1: the M check -------------------------------------------------------------------------------------------

void TestMarkerTable() {
  Group("R1: the M check, row by row (expected answers from importer.py's rule)");
  struct Case {
    const char* name;
    std::string m;
    bool manifest;
    bool want;  // Python: f.read(200).split(b"\n")[0].decode("ascii", "replace") == sha1hex, and manifest is a file
  };
  std::string upper = kAbcHex;
  for (char& c : upper)
    if (c >= 'a' && c <= 'f') c = char(c - 'a' + 'A');
  const std::vector<Case> cases = {
      {"hex_lf", kAbcHex + "\n", true, true},
      {"hex_nolf", kAbcHex, true, true},
      {"hex_upper", upper + "\n", true, false},
      {"hex_crlf", kAbcHex + "\r\n", true, false},
      {"hex_lf_more", kAbcHex + "\nmore bytes\n", true, true},
      {"wrong_hex", "0000000000000000000000000000000000000000\n", true, false},
      {"empty", "", true, false},
      {"long_nolf", kAbcHex + std::string(200, 'x'), true, false},
      {"no_manifest", kAbcHex + "\n", false, false},
  };
  const fs::path row = Row("r1");
  for (const Case& c : cases) {
    const fs::path dir = row / c.name;
    WriteAll(dir / "M", c.m);
    if (c.manifest) {
      WriteAll(dir / "N" / "manifest.txt", "abc");
    } else {
      WriteAll(dir / "N" / "other.txt", "abc");
    }
    const bool got = imp::MarkerMatches(dir / "M", dir / "N");
    std::printf("  r1 %-12s cpp=%s want=%s\n", c.name, got ? "True" : "False", c.want ? "True" : "False");
    CHECK(got == c.want);
  }
  // A manifest.txt that is a folder is not a file (Python's os.path.isfile).
  const fs::path dir = row / "manifest_is_folder";
  WriteAll(dir / "M", kAbcHex + "\n");
  WriteAll(dir / "N" / "manifest.txt" / "inside", "abc");
  CHECK(!imp::MarkerMatches(dir / "M", dir / "N"));
  // No M at all.
  CHECK(!imp::MarkerMatches(dir / "no_such_M", dir / "N"));
}

// ---- the costumes a library lists --------------------------------------------------------------------------------

void TestCountCostumes() {
  Group("CountCostumes: outfit lines of format 2, costume lines of format 1");
  const fs::path row = Row("count");
  const auto count = [&](const std::string& text) {
    WriteAll(row / "manifest.txt", text);
    const std::optional<imp::LibrarySize> size = imp::CountCostumes(row);
    return size ? size->costumes : -1;
  };
  const auto looks = [&](const std::string& text) {
    WriteAll(row / "manifest.txt", text);
    const std::optional<imp::LibrarySize> size = imp::CountCostumes(row);
    return size ? size->looks : -1;
  };
  CHECK(count("doa4-costumes 2\nfile outfit 16 x\npart 1 h0 a b ORIGINAL\noutfit 1 kas01 2 h0\nbody a b\nbody default\n"
              "outfit 1 kas02 1 none\nbody a b\npackage a surface=outfit\n") == 2);
  CHECK(count("doa4-costumes 2\r\n# outfit\r\noutfit 1 kas01 1 none\r\nbody a b\r\n\r\n") == 1);  // CRLF, a comment
  CHECK(count("doa4-costumes 2\noutfit 1 kas01 1 none") == 1);                                    // no last line end
  CHECK(count("doa4-costumes 2\noutfits 3\noutfit\t1 a 1 none\n outfit 1 b 1 none\n") == 2);      // whole words
  CHECK(count("doa4-costumes 1\ncostume 1 0 a x 1 y z 1 y\ncostume 1 0 b x 1 y z 1 y\n") == 2);
  CHECK(count("doa4-costumes 2\n") == 0);
  CHECK(count("") == 0);
  // looks: underwear choices times hairstyle rows (0.4.46 review: a failed hairstyle costs a row, not an outfit line)
  CHECK(looks("doa4-costumes 2\noutfit 1 a 2 h0,h1,none\noutfit 1 b 1 none\nbody a b\n") == 7);
  CHECK(looks("doa4-costumes 2\noutfit 1 a 2 h0,none\noutfit 1 b 1 none\nbody a b\n") == 5);
  CHECK(looks("doa4-costumes 2\r\noutfit 1 a 4 retail:1,retail:2\r\nbody a b\r\n") == 8);
  CHECK(looks("doa4-costumes 2\npart 1 h0,h1 a b X\n#outfit 1 a 2 h0,h1\nbody a,b c,d\n") == 0);
  CHECK(looks("doa4-costumes 1\ncostume 1 0 a x 1 y z 1 y\ncostume 1 0 b x 1 y z 1 y\n") == 2);
  CHECK(looks("doa4-costumes 2\noutfit 1 a\noutfit 1 b x h0,h1\n") == 0);  // the loader refuses such a line
  CHECK(!imp::CountCostumes(row / "no_such_folder"));
}

// ---- the library's files against its manifest (0.4.46 review B4) ---------------------------------------------------

// A library of two files whose SHA-1 is known from outside: a.tpr holds "abc", b.cat 1,000,000 times "a" (FIPS 180).
const std::string kMillionHex = "34aa973cd4c4daa4f61eeb2bdbad27316534016f";
const std::string kMillion(1000000, 'a');
std::string GoodManifest() {
  return "doa4-costumes 2\n# made by a test\nfile a.tpr 3 " + kAbcHex + "\nfile b.cat 1000000 " + kMillionHex +
         "\noutfit 1 a 1 none\nbody a.tpr b.cat\n";
}
void MakeLibrary(const fs::path& folder) {
  WriteAll(folder / "a.tpr", "abc");
  WriteAll(folder / "b.cat", kMillion);
  WriteAll(folder / "manifest.txt", GoodManifest());
}

void TestLibraryProblem() {
  Group("LibraryProblem: every file line's size, then its SHA-1");
  const fs::path lib = Row("library");
  int checked = -1;
  MakeLibrary(lib);
  CHECK(imp::LibraryProblem(lib, &checked).empty());
  CHECK(checked == 2);
  CHECK(imp::LibraryProblem(lib).empty());
  // a power cut's usual results: the right size filled with zeros, a short file, an empty file, no file
  WriteAll(lib / "a.tpr", std::string(3, '\0'));
  CHECK(Has(imp::LibraryProblem(lib), "a.tpr"));
  WriteAll(lib / "a.tpr", "ab");
  CHECK(imp::LibraryProblem(lib) == "a.tpr has 2 bytes, not 3");
  WriteAll(lib / "a.tpr", "");
  CHECK(imp::LibraryProblem(lib) == "a.tpr has 0 bytes, not 3");
  fs::remove(lib / "a.tpr");
  CHECK(imp::LibraryProblem(lib) == "a.tpr is missing");
  fs::create_directories(lib / "a.tpr");
  CHECK(imp::LibraryProblem(lib) == "a.tpr is missing");  // a folder by that name is not the file
  fs::remove(lib / "a.tpr");
  WriteAll(lib / "a.tpr", "abc");
  std::string last_zero = kMillion;
  last_zero.back() = '\0';
  WriteAll(lib / "b.cat", last_zero);  // one byte, the last
  CHECK(Has(imp::LibraryProblem(lib), "b.cat"));
  // the sizes are compared before anything is hashed: the short file is named, though a damaged one comes first
  WriteAll(lib / "a.tpr", "xyz");
  WriteAll(lib / "b.cat", "short");
  CHECK(imp::LibraryProblem(lib) == "b.cat has 5 bytes, not 1000000");
  // what cannot be checked is not a problem: an older library without file lines, lines it does not understand
  WriteAll(lib / "manifest.txt", "doa4-costumes 1\ncostume 1 0 a a.tpr 9 " + kAbcHex + " b.cat 9 " + kAbcHex + "\n");
  CHECK(imp::LibraryProblem(lib, &checked).empty());
  CHECK(checked == 0);
  WriteAll(lib / "manifest.txt", "abc");
  CHECK(imp::LibraryProblem(lib, &checked).empty());
  CHECK(checked == 0);
  WriteAll(lib / "a.tpr", "abc");
  WriteAll(lib / "manifest.txt", "doa4-costumes 3\nfile gone.tpr\nfile gone.tpr 3x " + kAbcHex + "\nfile gone.tpr 3 12\n" +
                                     "file ../gone.tpr 3 " + kAbcHex + "\nfile a.tpr 3 " + kAbcHex + "\n");
  CHECK(imp::LibraryProblem(lib, &checked).empty());
  CHECK(checked == 1);
  // CRLF and no last line end
  WriteAll(lib / "manifest.txt", "doa4-costumes 2\r\nfile a.tpr 3 " + kAbcHex + "\r\nfile b.cat 5 " + kAbcHex);
  CHECK(imp::LibraryProblem(lib, &checked) == "b.cat does not hold what the import wrote");
  CHECK(!imp::LibraryProblem(lib / "none").empty());  // no manifest.txt to read
}

void TestDamagedLibrary() {
  Group("a finished library with a damaged file is not put in place");
  {
    const Paths p(Row("damaged"));
    MakeLibrary(p.N);
    WriteAll(p.M, doa4::gamefiles::Sha1Hex(GoodManifest().data(), GoodManifest().size()) + "\n");
    WriteAll(p.N / "a.tpr", std::string(3, '\0'));
    MakeC(p);
    const auto library = Snap(p.N), in_use = Snap(p.C);
    Log log;
    const std::string why = imp::CompleteSwapAtStart(p.ud, log.Fn(), Fixed());
    CHECK(why ==
          "The new DOA2U costumes are damaged (a.tpr does not hold what the import wrote) and were not put in place; the "
          "previous ones stay in use. Import them again");
    CHECK(Snap(p.C) == in_use);  // the good library is where it was
    // the damaged one is kept in costumes_old, so the next start neither reads it again nor says it again
    CHECK(Snap(p.old / ("doa2u.new-" + kStamp)) == library);
    CHECK(!fs::exists(p.N) && !fs::exists(p.M));
    CHECK(log.Any("doa2u.new-" + kStamp));
    const auto after = Snap(p.ud);
    Log again;
    CHECK(imp::CompleteSwapAtStart(p.ud, again.Fn(), Fixed()).empty());
    CHECK(Snap(p.ud) == after);
    CHECK(!again.Any("damaged"));
  }
  {
    const Paths p(Row("damaged_held"));  // it cannot be moved: it waits with its marker, and the next start tries again
    MakeLibrary(p.N);
    WriteAll(p.M, doa4::gamefiles::Sha1Hex(GoodManifest().data(), GoodManifest().size()) + "\n");
    WriteAll(p.N / "a.tpr", "ab");
    MakeC(p);
    const auto before = Snap(p.work);
    imp::SwapSeams seams = Fixed();
    seams.rename = [](const fs::path&, const fs::path&, std::string* why) {
      *why = "held";
      return false;
    };
    CHECK(Has(imp::CompleteSwapAtStart(p.ud, nullptr, seams), "are damaged (a.tpr has 2 bytes, not 3)"));
    CHECK(Snap(p.work) == before);
    CHECK(Has(imp::CompleteSwapAtStart(p.ud, nullptr, Fixed()), "are damaged (a.tpr has 2 bytes, not 3)"));
    CHECK(!fs::exists(p.N) && !fs::exists(p.M));
    CHECK(ReadAll(p.C / "old.txt") == "the old library");
  }
  {
    const Paths p(Row("whole"));  // and a whole one takes the old one's place
    MakeLibrary(p.N);
    WriteAll(p.M, doa4::gamefiles::Sha1Hex(GoodManifest().data(), GoodManifest().size()) + "\n");
    MakeC(p);
    Log log;
    CHECK(imp::CompleteSwapAtStart(p.ud, log.Fn(), Fixed()).empty());
    CHECK(ReadAll(p.C / "a.tpr") == "abc");
    CHECK(ReadAll(p.old / ("doa2u-" + kStamp) / "old.txt") == "the old library");
    CHECK(!fs::exists(p.N) && !fs::exists(p.M));
    CHECK(log.Any("2 files"));
  }
  {
    // No library before it: in place, damaged as it is (the game leaves out only the costumes whose files are bad).
    const Paths p(Row("damaged_first"));
    MakeLibrary(p.N);
    WriteAll(p.M, doa4::gamefiles::Sha1Hex(GoodManifest().data(), GoodManifest().size()) + "\n");
    fs::remove(p.N / "b.cat");
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
    CHECK(why ==
          "The new DOA2U costumes are in place, but a file is damaged (b.cat is missing), so some of them are left out. "
          "Import them again");
    CHECK(ReadAll(p.C / "manifest.txt") == GoodManifest() && ReadAll(p.C / "a.tpr") == "abc");
    CHECK(!fs::exists(p.N) && !fs::exists(p.M));
    CHECK(imp::CompleteSwapAtStart(p.ud, nullptr, Fixed()).empty());  // said once
  }
}

// ---- a finished library set aside before another import (0.4.46 review B5) ------------------------------------------

struct Aside : Paths {
  fs::path F, FM;
  explicit Aside(const fs::path& u) : Paths(u), F(work / "doa2u.finished"), FM(work / "doa2u.finished.ready") {}
};
// A finished library at `folder` whose one file says which it is, and its marker.
void MakeFinished(const fs::path& folder, const fs::path& marker, const std::string& which) {
  WriteAll(folder / "a.tpr", which);
  const std::string manifest = "doa4-costumes 2\nfile a.tpr " + std::to_string(which.size()) + " " +
                               doa4::gamefiles::Sha1Hex(which.data(), which.size()) +
                               "\noutfit 1 a 1 none\nbody a.tpr a.tpr\n";
  WriteAll(folder / "manifest.txt", manifest);
  WriteAll(marker, doa4::gamefiles::Sha1Hex(manifest.data(), manifest.size()) + "\n");
}
std::string Which(const fs::path& folder) { return ReadAll(folder / "a.tpr"); }

void TestSetAside() {
  Group("SetFinishedAside: N with M matching becomes F with FM; everything else stays");
  const auto set = [](const Aside& p, Log* log = nullptr, const imp::SwapSeams& seams = Fixed()) {
    return imp::SetFinishedAside(imp::kSwapGame, p.ud, log ? log->Fn() : nullptr, seams);
  };
  {
    const Aside p(Row("aside"));
    MakeFinished(p.N, p.M, "first");
    const std::string marker = ReadAll(p.M);
    MakeC(p);
    Log log;
    CHECK(set(p, &log).empty());
    CHECK(Which(p.F) == "first");
    CHECK(ReadAll(p.FM) == marker);
    CHECK(!fs::exists(p.N) && !fs::exists(p.M));
    CHECK(ReadAll(p.C / "old.txt") == "the old library");
    CHECK(!fs::exists(p.old));
    CHECK(log.Any("doa2u.finished"));
    const auto after = Snap(p.ud);
    CHECK(set(p).empty());  // nothing more to set aside: F stays
    CHECK(Snap(p.ud) == after);
  }
  {
    const Aside p(Row("aside_nothing"));
    CHECK(set(p).empty());
    CHECK(Snap(p.ud).empty());
    MakeN(p);  // unfinished: the importer's leftover rule keeps it in costumes_old
    auto before = Snap(p.ud);
    CHECK(set(p).empty());
    CHECK(Snap(p.ud) == before);
    WriteAll(p.M, "0000000000000000000000000000000000000000\n");
    before = Snap(p.ud);
    CHECK(set(p).empty());
    CHECK(Snap(p.ud) == before);
  }
  {
    const Aside p(Row("aside_twice"));  // three imports in one session: the newest finished one is F
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    CHECK(set(p).empty());
    CHECK(Which(p.F) == "second");
    CHECK(imp::MarkerMatches(p.FM, p.F));
    CHECK(Which(p.old / ("doa2u.new-" + kStamp)) == "first");
    CHECK(!fs::exists(p.N) && !fs::exists(p.M));
  }
  {
    const Aside p(Row("aside_refused"));  // N cannot be renamed: nothing changed, and why
    MakeFinished(p.N, p.M, "first");
    const auto before = Snap(p.ud);
    imp::SwapSeams seams = Fixed();
    seams.rename = [](const fs::path&, const fs::path&, std::string* why) {
      *why = "held";
      return false;
    };
    CHECK(Has(set(p, nullptr, seams), "held"));
    CHECK(Snap(p.ud) == before);
  }
  // A program holds a file of `held` open: its folder cannot be renamed, everything else can.
  const auto holding = [](const fs::path& held) {
    imp::SwapSeams seams = Fixed();
    seams.rename = [held](const fs::path& from, const fs::path& to, std::string* why) {
      if (from != held) return imp::RenameNoReplace(from, to, why);
      *why = "held";
      return false;
    };
    return seams;
  };
  {
    const Aside p(Row("aside_first_held"));  // F cannot be moved: it keeps its marker, so it is not lost
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    const auto before = Snap(p.work);
    CHECK(Has(set(p, nullptr, holding(p.F)), "held"));
    CHECK(Snap(p.work) == before);
    fs::rename(p.N, p.old / "doa2u.new-x");  // the importer's leftover rule, then a cancel
    fs::remove(p.M);
    CHECK(imp::CompleteSwapAtStart(p.ud, nullptr, Fixed()).empty());
    CHECK(Which(p.C) == "first");
  }
  for (const bool marked : {true, false}) {  // N cannot be renamed after F was moved: F comes back as it was
    const Aside p(Row(marked ? "aside_second_held" : "aside_second_held_unmarked"));
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    if (!marked) fs::remove(p.FM);
    const auto before = Snap(p.work);
    Log log;
    CHECK(Has(set(p, &log, holding(p.N)), "held"));
    CHECK(Snap(p.work) == before);
    CHECK(Snap(p.old).empty());
    CHECK(log.Any("moved back"));
    fs::rename(p.N, p.old / "doa2u.new-x");  // the importer's leftover rule, then a cancel
    fs::remove(p.M);
    CHECK(imp::CompleteSwapAtStart(p.ud, nullptr, Fixed()).empty());
    CHECK(marked ? Which(p.C) == "first" : !fs::exists(p.C));
  }
  {
    const Aside p(Row("aside_second_held_no_way_back"));  // and F cannot be moved back either: said, nothing lost
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    imp::SwapSeams seams = Fixed();
    seams.rename = [&](const fs::path& from, const fs::path& to, std::string* why) {
      if (from == p.F) return imp::RenameNoReplace(from, to, why);
      *why = "held";
      return false;
    };
    Log log;
    CHECK(Has(set(p, &log, seams), "held"));
    CHECK(log.Any("could not be moved back"));
    CHECK(Which(p.old / ("doa2u.new-" + kStamp)) == "first");
    CHECK(Which(p.N) == "second" && fs::exists(p.M) && !fs::exists(p.FM));
  }
  {
    const Aside p(Row("aside_damaged"));  // N is damaged: it does not push the whole F away
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    WriteAll(p.N / "a.tpr", std::string(6, '\0'));
    const auto before = Snap(p.ud);
    CHECK(Has(set(p), "doa2u.new is damaged (a.tpr does not hold what the import wrote)"));
    CHECK(Snap(p.ud) == before);
  }
  {
    const Aside p(Row("aside_both_damaged"));  // neither is whole: the newer one, as ever
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    WriteAll(p.F / "a.tpr", "fir");
    WriteAll(p.N / "a.tpr", "sec");
    CHECK(set(p).empty());
    CHECK(Which(p.F) == "sec" && Which(p.old / ("doa2u.new-" + kStamp)) == "fir");
  }
  {
    const Aside p(Row("start_first_held"));  // at the start N is about to be in place: F only loses its marker
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    CHECK(imp::CompleteSwapAtStart(p.ud, nullptr, holding(p.F)).empty());
    CHECK(Which(p.C) == "second");
    CHECK(Which(p.F) == "first" && !fs::exists(p.FM));
    CHECK(imp::CompleteSwapAtStart(p.ud, nullptr, Fixed()).empty());
    CHECK(Which(p.C) == "second");
  }
}

void TestFinishedAtStart() {
  Group("the start: F is put in place when there is no newer finished library");
  const auto start = [](const Aside& p, Log* log = nullptr) {
    return imp::CompleteSwapAtStart(p.ud, log ? log->Fn() : nullptr, Fixed());
  };
  {
    const Aside p(Row("f_alone"));
    MakeFinished(p.F, p.FM, "first");
    MakeC(p);
    CHECK(start(p).empty());
    CHECK(Which(p.C) == "first");
    CHECK(ReadAll(p.old / ("doa2u-" + kStamp) / "old.txt") == "the old library");
    CHECK(!fs::exists(p.F) && !fs::exists(p.FM));
  }
  {
    const Aside p(Row("f_cancelled"));  // the import after it was cancelled: its N has no marker and stays
    MakeFinished(p.F, p.FM, "first");
    MakeN(p);
    CHECK(start(p).empty());
    CHECK(Which(p.C) == "first");
    CHECK(ReadAll(p.N / "new.txt") == "the new library");
  }
  {
    const Aside p(Row("f_newer"));  // the import after it finished: that one, and F never comes back
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    MakeC(p);
    CHECK(start(p).empty());
    CHECK(Which(p.C) == "second");
    CHECK(Which(p.old / ("doa2u.new-" + kStamp)) == "first");
    CHECK(ReadAll(p.old / ("doa2u-" + kStamp) / "old.txt") == "the old library");
    CHECK(Snap(p.work).empty());
    const auto after = Snap(p.ud);
    CHECK(start(p).empty());
    CHECK(Snap(p.ud) == after);
  }
  {
    const Aside p(Row("f_newer_damaged"));  // the newer one is damaged: F, and the text about the newer one
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    WriteAll(p.N / "a.tpr", std::string(6, '\0'));
    const std::string why = start(p);
    CHECK(Has(why, "are damaged (a.tpr does not hold what the import wrote)"));
    CHECK(Has(why, "the previous ones stay in use"));
    CHECK(Which(p.C) == "first");
    CHECK(Which(p.old / ("doa2u.new-" + kStamp)) == std::string(6, '\0'));  // kept there, out of the next start's way
    CHECK(Snap(p.work).empty());
    CHECK(start(p).empty());
  }
  {
    const Aside p(Row("f_damaged"));
    MakeFinished(p.F, p.FM, "first");
    WriteAll(p.F / "a.tpr", "fir");
    MakeC(p);
    CHECK(start(p) ==
          "The new DOA2U costumes are damaged (a.tpr has 3 bytes, not 5) and were not put in place; the previous ones "
          "stay in use. Import them again");
    CHECK(ReadAll(p.C / "old.txt") == "the old library");
    CHECK(Which(p.old / ("doa2u.new-" + kStamp)) == "fir");
    CHECK(Snap(p.work).empty());
    CHECK(start(p).empty());
  }
  {
    const Aside p(Row("f_damaged_first"));  // damaged, and there is nothing else
    MakeFinished(p.F, p.FM, "first");
    WriteAll(p.F / "a.tpr", "fir");
    CHECK(Has(start(p), "are in place, but a file is damaged (a.tpr has 3 bytes, not 5)"));
    CHECK(Which(p.C) == "fir");
    CHECK(Snap(p.work).empty());
  }
  {
    const Aside p(Row("both_damaged_first"));  // both damaged, and there is nothing else: the newer one
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    WriteAll(p.F / "a.tpr", "fir");
    WriteAll(p.N / "a.tpr", "sec");
    CHECK(Has(start(p), "are in place, but a file is damaged (a.tpr has 3 bytes, not 6)"));
    CHECK(Which(p.C) == "sec");
    CHECK(Which(p.old / ("doa2u.new-" + kStamp)) == "fir");
    CHECK(Snap(p.work).empty());
  }
  {
    const Aside p(Row("f_unmarked"));  // no marker, or another library's: never put in place
    MakeFinished(p.F, p.FM, "first");
    fs::remove(p.FM);
    MakeC(p);
    const auto before = Snap(p.ud);
    CHECK(start(p).empty());
    CHECK(Snap(p.ud) == before);
  }
  {
    const Aside p(Row("fm_alone"));
    WriteAll(p.FM, kAbcHex + "\n");
    CHECK(start(p).empty());
    CHECK(!fs::exists(p.FM));
  }
  // what a crash inside SetFinishedAside leaves
  {
    const Aside p(Row("crash_marker_copied"));  // FM written, N not yet renamed
    MakeFinished(p.N, p.M, "first");
    WriteAll(p.FM, ReadAll(p.M));
    CHECK(start(p).empty());
    CHECK(Which(p.C) == "first");
    CHECK(Snap(p.work).empty());
  }
  {
    const Aside p(Row("crash_renamed"));  // N renamed to F, M not yet removed
    MakeFinished(p.F, p.FM, "first");
    WriteAll(p.M, ReadAll(p.FM));
    CHECK(start(p).empty());
    CHECK(Which(p.C) == "first");
    CHECK(Snap(p.work).empty());
  }
  {
    // F can neither be moved nor lose its marker: N waits too, or the next start would put the older F over it
    const Aside p(Row("f_stuck"));
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    fs::remove(p.FM);
    WriteAll(p.FM / "in the way.txt", "x");  // a folder with a file in it: fs::remove refuses it
    MakeC(p);
    imp::SwapSeams seams = Fixed();
    seams.rename = [&](const fs::path& from, const fs::path& to, std::string* why) {
      if (from != p.F) return imp::RenameNoReplace(from, to, why);
      *why = "held";
      return false;
    };
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, seams);
    CHECK(Has(why, "held") && Has(why, "tries again at its next start"));
    CHECK(ReadAll(p.C / "old.txt") == "the old library");
    CHECK(Which(p.N) == "second" && fs::exists(p.M));
  }
}

void TestCountInstalled() {
  Group("CountInstalled: F when it is finished, else C");
  const Aside p(Row("count_installed"));
  const auto installed = [&] {  // -1: there is none
    const std::optional<imp::LibrarySize> size = imp::CountInstalled(imp::kSwapGame, p.ud);
    return size ? size->costumes : -1;
  };
  CHECK(installed() == -1);
  WriteAll(p.C / "manifest.txt", "doa4-costumes 2\noutfit 1 a 1 none\noutfit 1 b 1 none\n");
  CHECK(installed() == 2);
  MakeFinished(p.F, p.FM, "first");
  CHECK(installed() == 1);
  WriteAll(p.F / "a.tpr", std::string(5, '\0'));  // damaged: the next start never puts it in place, so C counts
  CHECK(installed() == 2);
  WriteAll(p.F / "a.tpr", "first");
  CHECK(installed() == 1);
  fs::remove(p.FM);
  CHECK(installed() == 2);
  // 0.4.46 review: a damaged library in use is no reason to keep it
  WriteAll(p.C / "manifest.txt", "doa4-costumes 2\nfile a.tpr 3 " + kAbcHex + "\noutfit 1 a 1 none\nbody a.tpr a.tpr\n");
  WriteAll(p.C / "a.tpr", "abc");
  CHECK(installed() == 1);
  WriteAll(p.C / "a.tpr", std::string(3, '\0'));
  CHECK(installed() == -1);
}

#if defined(_WIN32)
// A file that is there and cannot be read for a while: another program opened it for itself alone (kOpen), or it opens
// and its second half is locked, so that a read of it is refused (kRead).
struct Busy {
  enum Kind { kOpen, kRead };
  HANDLE h = INVALID_HANDLE_VALUE;
  Busy(const fs::path& file, Kind kind = kOpen) {
    for (int i = 0; i < 100 && h == INVALID_HANDLE_VALUE; ++i) {  // the PC's own scanner may hold a file just written
      if (i > 0) Sleep(20);
      h = CreateFileW(file.c_str(), GENERIC_READ, kind == kOpen ? 0 : FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    CHECK(h != INVALID_HANDLE_VALUE);
    if (kind == kRead) {
      const DWORD size = GetFileSize(h, nullptr);
      CHECK(LockFile(h, size / 2, 0, size - size / 2, 0));
    }
  }
  ~Busy() { Free(); }
  void Free() {
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    h = INVALID_HANDLE_VALUE;
  }
  Busy(const Busy&) = delete;
  Busy& operator=(const Busy&) = delete;
};

// A start while `file` is busy. The other program lets go at the first rename, so a wrong move would succeed.
std::string StartWhileBusy(const Paths& p, const fs::path& file, int* renames, Busy::Kind kind = Busy::kOpen,
                           Log* log = nullptr) {
  Busy busy(file, kind);
  *renames = 0;
  imp::SwapSeams seams = Fixed();
  seams.rename = [&](const fs::path& from, const fs::path& to, std::string* why) {
    ++*renames;
    busy.Free();
    return imp::RenameNoReplace(from, to, why);
  };
  return imp::CompleteSwapAtStart(p.ud, log ? log->Fn() : nullptr, seams);
}

void TestBusyFile() {
  Group("a file that is there and cannot be read now is not damage: the library waits for the next start");
  const auto start = [](const Paths& p) { return imp::CompleteSwapAtStart(p.ud, nullptr, Fixed()); };
  const std::string marker = doa4::gamefiles::Sha1Hex(GoodManifest().data(), GoodManifest().size()) + "\n";
  int renames = 0;
  {
    const fs::path lib = Row("busy_state");
    MakeLibrary(lib);
    const auto state = [&] {
      imp::LibraryState s = imp::LibraryState::kWhole;
      const std::string problem = imp::LibraryProblem(lib, nullptr, &s);
      CHECK(problem.empty() == (s == imp::LibraryState::kWhole));
      return s;
    };
    CHECK(state() == imp::LibraryState::kWhole);
    for (const char* name : {"a.tpr", "b.cat", "manifest.txt"}) {
      const Busy busy(lib / name);
      CHECK(state() == imp::LibraryState::kUnread);
      CHECK(imp::LibraryProblem(lib) == std::string(name) + " cannot be read right now");
    }
    {
      const Busy busy(lib / "b.cat", Busy::kRead);
      CHECK(state() == imp::LibraryState::kUnread);
    }
    CHECK(state() == imp::LibraryState::kWhole);
    WriteAll(lib / "a.tpr", "xyz");
    CHECK(state() == imp::LibraryState::kDamaged);
    WriteAll(lib / "a.tpr", "ab");
    CHECK(state() == imp::LibraryState::kDamaged);
    fs::remove(lib / "a.tpr");
    CHECK(state() == imp::LibraryState::kDamaged);
    fs::remove(lib / "manifest.txt");
    CHECK(state() == imp::LibraryState::kDamaged);
  }
  for (const Busy::Kind kind : {Busy::kOpen, Busy::kRead}) {
    const Paths p(Row(kind == Busy::kOpen ? "busy_open" : "busy_read"));
    MakeLibrary(p.N);
    WriteAll(p.M, marker);
    MakeC(p);
    const auto before = Snap(p.ud);
    Log log;
    CHECK(StartWhileBusy(p, p.N / "b.cat", &renames, kind, &log) ==
          "The new DOA2U costumes will be put in place at the next start (b.cat cannot be read right now). If this keeps "
          "coming back, import them again");
    CHECK(renames == 0);
    CHECK(Snap(p.ud) == before);
    CHECK(log.Any("b.cat cannot be read right now"));
    CHECK(start(p).empty());
    CHECK(ReadAll(p.C / "a.tpr") == "abc");
    CHECK(Snap(p.work).empty());
  }
  {
    // Nothing installed to protect: in place as it is, or a file that can never be read would keep it out for good. The
    // game reads the files again at every start and leaves out only the costumes it cannot read.
    const Paths p(Row("busy_first"));
    MakeLibrary(p.N);
    WriteAll(p.M, marker);
    CHECK(StartWhileBusy(p, p.N / "a.tpr", &renames) ==
          "The new DOA2U costumes are in place, but a.tpr cannot be read right now, so some of them may be missing. If "
          "they stay missing, import them again");
    CHECK(ReadAll(p.C / "a.tpr") == "abc");
    CHECK(Snap(p.work).empty());
    CHECK(start(p).empty());
  }
  {
    const Aside p(Row("busy_newer_first"));  // nothing installed, N cannot be read, F is whole: F now, N when it can be
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    CHECK(Has(StartWhileBusy(p, p.N / "a.tpr", &renames), "will be put in place at the next start"));
    CHECK(Which(p.C) == "first");
    CHECK(Which(p.N) == "second" && fs::exists(p.M));
    CHECK(start(p).empty());
    CHECK(Which(p.C) == "second");
    CHECK(Which(p.old / ("doa2u-" + kStamp)) == "first");
  }
  {
    const Aside p(Row("busy_f_first"));  // nothing installed and only F
    MakeFinished(p.F, p.FM, "first");
    CHECK(Has(StartWhileBusy(p, p.F / "a.tpr", &renames), "are in place, but a.tpr cannot be read right now"));
    CHECK(Which(p.C) == "first");
    CHECK(Snap(p.work).empty());
  }
  {
    const Aside p(Row("busy_both_first"));  // nothing installed, neither can be read: the newer one
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    Busy f(p.F / "a.tpr"), n(p.N / "a.tpr");
    imp::SwapSeams seams = Fixed();
    seams.rename = [&](const fs::path& from, const fs::path& to, std::string* why) {
      f.Free();
      n.Free();
      return imp::RenameNoReplace(from, to, why);
    };
    CHECK(Has(imp::CompleteSwapAtStart(p.ud, nullptr, seams), "are in place, but a.tpr cannot be read right now"));
    f.Free();
    n.Free();
    CHECK(Which(p.C) == "second");
    CHECK(Which(p.old / ("doa2u.new-" + kStamp)) == "first");
    CHECK(Snap(p.work).empty());
  }
  {
    const Aside p(Row("busy_newer"));  // N cannot be read: F is not put in place for it
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    MakeC(p);
    const auto before = Snap(p.ud);
    CHECK(Has(StartWhileBusy(p, p.N / "a.tpr", &renames), "will be put in place at the next start"));
    CHECK(renames == 0);
    CHECK(Snap(p.ud) == before);
    CHECK(start(p).empty());
    CHECK(Which(p.C) == "second");
  }
  {
    const Aside p(Row("busy_f"));
    MakeFinished(p.F, p.FM, "first");
    MakeC(p);
    const auto before = Snap(p.ud);
    CHECK(Has(StartWhileBusy(p, p.F / "a.tpr", &renames), "will be put in place at the next start"));
    CHECK(renames == 0);
    CHECK(Snap(p.ud) == before);
    CHECK(start(p).empty());
    CHECK(Which(p.C) == "first");
  }
  {
    const Aside p(Row("busy_f_n_damaged"));  // nothing installed, N is damaged and F may be whole: F
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    WriteAll(p.N / "a.tpr", "sec");
    CHECK(Has(StartWhileBusy(p, p.F / "a.tpr", &renames), "are damaged (a.tpr has 3 bytes, not 6)"));
    CHECK(Which(p.C) == "first");
    CHECK(Which(p.old / ("doa2u.new-" + kStamp)) == "sec");
    CHECK(Snap(p.work).empty());
  }
  for (const char* name : {"doa2u.finished.ready", "doa2u.finished/manifest.txt"}) {
    // Nothing installed, N is damaged, and F's marker or manifest cannot be read, so they cannot be compared: F.
    const Aside p(Row(name[14] == '.' ? "busy_f_marker" : "busy_f_manifest"));
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    WriteAll(p.N / "a.tpr", "sec");
    CHECK(Has(StartWhileBusy(p, p.work / name, &renames), "are damaged (a.tpr has 3 bytes, not 6)"));
    CHECK(Which(p.C) == "first");
    CHECK(Which(p.old / ("doa2u.new-" + kStamp)) == "sec");
    CHECK(start(p).empty());
    CHECK(Which(p.C) == "first");
  }
  {
    const Aside p(Row("busy_f_marker_installed"));  // with an installed library F waits for its marker
    MakeFinished(p.F, p.FM, "first");
    MakeC(p);
    const auto before = Snap(p.ud);
    CHECK(StartWhileBusy(p, p.FM, &renames).empty());
    CHECK(renames == 0);
    CHECK(Snap(p.ud) == before);
    CHECK(start(p).empty());
    CHECK(Which(p.C) == "first");
  }
  {
    const Aside p(Row("busy_aside_marker"));  // SetFinishedAside and CountInstalled: F is still a finished library
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    WriteAll(p.N / "a.tpr", "sec");
    const auto before = Snap(p.ud);
    {
      const Busy busy(p.FM);
      CHECK(Has(imp::SetFinishedAside(imp::kSwapGame, p.ud, nullptr, Fixed()), "doa2u.new is damaged"));
      const std::optional<imp::LibrarySize> have = imp::CountInstalled(imp::kSwapGame, p.ud);
      CHECK(have && have->costumes == 1);
    }
    CHECK(Snap(p.ud) == before);
  }
  {
    const Aside p(Row("busy_aside"));  // SetFinishedAside: a damaged N does not push away an F that may be whole
    MakeFinished(p.F, p.FM, "first");
    MakeFinished(p.N, p.M, "second");
    WriteAll(p.N / "a.tpr", "sec");
    const auto before = Snap(p.ud);
    Busy busy(p.F / "a.tpr");
    imp::SwapSeams seams = Fixed();
    seams.rename = [&](const fs::path& from, const fs::path& to, std::string* why) {
      busy.Free();
      return imp::RenameNoReplace(from, to, why);
    };
    CHECK(Has(imp::SetFinishedAside(imp::kSwapGame, p.ud, nullptr, seams), "doa2u.new is damaged"));
    busy.Free();
    CHECK(Snap(p.ud) == before);
  }
  {
    const Aside p(Row("busy_installed"));  // what is installed counts, though a file of it cannot be read now
    MakeFinished(p.C, p.C / "marker", "in use");
    const auto less = [&](int costumes) {  // would an import of so many costumes and looks be the poorer one?
      const std::optional<imp::LibrarySize> have = imp::CountInstalled(imp::kSwapGame, p.ud);
      return have && imp::LibrarySize{costumes, costumes}.Less(*have);
    };
    CHECK(less(0) && !less(1));
    {
      const Busy busy(p.C / "a.tpr");
      CHECK(less(0) && !less(1));
    }
    {
      const Busy busy(p.C / "manifest.txt");  // its size is not known: never the poorer one
      CHECK(less(0) && less(1000));
    }
    WriteAll(p.C / "manifest.txt", "doa4-costumes 2\n");  // no costumes
    MakeFinished(p.F, p.FM, "first");
    const Busy busy(p.F / "a.tpr");
    CHECK(less(0) && !less(1));  // F counts, not C
  }
}
#endif

// ---- the swap table ----------------------------------------------------------------------------------------------

void TestNWithMatchingMNoC() {
  Group("row 1: N with M matching, no C (costumes/ and costumes_old/ absent)");
  const Paths p(Row("n_m"));
  MakeN(p);
  MakeGoodM(p);
  Log log;
  const std::string why = imp::CompleteSwapAtStart(p.ud, log.Fn(), Fixed());
  CHECK(why.empty());
  CHECK(ReadAll(p.C / "new.txt") == "the new library");
  CHECK(ReadAll(p.C / "manifest.txt") == "abc");
  CHECK(!fs::exists(p.N));
  CHECK(!fs::exists(p.M));
  CHECK(fs::is_directory(p.old));          // made when absent
  CHECK(Snap(p.old).empty());              // nothing archived: there was no C
  CHECK(log.Any("doa2u.new"));
}

void TestNWithMatchingMAndC() {
  Group("row 1: N with M matching, C there: C to costumes_old/doa2u-<stamp>");
  const Paths p(Row("n_m_c"));
  MakeN(p);
  MakeGoodM(p);
  MakeC(p);
  Log log;
  const std::string why = imp::CompleteSwapAtStart(p.ud, log.Fn(), Fixed());
  CHECK(why.empty());
  CHECK(ReadAll(p.C / "new.txt") == "the new library");
  CHECK(!fs::exists(p.C / "old.txt"));
  CHECK(ReadAll(p.old / ("doa2u-" + kStamp) / "old.txt") == "the old library");
  CHECK(!fs::exists(p.N));
  CHECK(!fs::exists(p.M));
  CHECK(log.Any("doa2u-" + kStamp));
}

void TestMWithoutN() {
  Group("row 2: M without N: M removed");
  const Paths p(Row("m_only"));
  MakeGoodM(p);
  MakeC(p);
  Log log;
  const std::string why = imp::CompleteSwapAtStart(p.ud, log.Fn(), Fixed());
  CHECK(why.empty());
  CHECK(!fs::exists(p.M));
  CHECK(ReadAll(p.C / "old.txt") == "the old library");
  CHECK(!fs::exists(p.old));
  CHECK(log.Any("doa2u.ready"));
}

void TestNWithoutM() {
  Group("row 3: N without M: left alone, logged");
  const Paths p(Row("n_only"));
  MakeN(p);
  MakeC(p);
  const auto before = Snap(p.ud);
  Log log;
  const std::string why = imp::CompleteSwapAtStart(p.ud, log.Fn(), Fixed());
  CHECK(why.empty());
  CHECK(Snap(p.ud) == before);
  CHECK(log.Any("left alone"));
}

void TestNWithWrongM() {
  Group("row 3: N with M holding the wrong SHA-1: left alone, M kept");
  const Paths p(Row("n_wrong_m"));
  MakeN(p);
  WriteAll(p.M, "0000000000000000000000000000000000000000\n");
  MakeC(p);
  const auto before = Snap(p.ud);
  Log log;
  const std::string why = imp::CompleteSwapAtStart(p.ud, log.Fn(), Fixed());
  CHECK(why.empty());
  CHECK(Snap(p.ud) == before);
  CHECK(log.Any("left alone"));
}

void TestNothing() {
  Group("row 4: anything else: nothing (no folder made)");
  {
    const Paths p(Row("empty"));
    Log log;
    CHECK(imp::CompleteSwapAtStart(p.ud, log.Fn(), Fixed()).empty());
    CHECK(Snap(p.ud).empty());
  }
  {
    const Paths p(Row("c_only"));
    MakeC(p);
    WriteAll(p.work / "doa2u-cache" / "x.bin", "cache");
    const auto before = Snap(p.ud);
    Log log;
    CHECK(imp::CompleteSwapAtStart(p.ud, log.Fn(), Fixed()).empty());
    CHECK(Snap(p.ud) == before);
  }
  {
    // The user data folder itself missing: nothing, and nothing made.
    const fs::path missing = g_data / "no_such_ud";
    Log log;
    CHECK(imp::CompleteSwapAtStart(missing, log.Fn(), Fixed()).empty());
    CHECK(!fs::exists(missing));
  }
}

// ---- edges ---------------------------------------------------------------------------------------------------------

void TestNameClash() {
  Group("costumes_old name clash: -1, then -2 (importer.free_name)");
  {
    const Paths p(Row("clash1"));
    MakeN(p);
    MakeGoodM(p);
    MakeC(p);
    WriteAll(p.old / ("doa2u-" + kStamp) / "earlier.txt", "an earlier archive");
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
    CHECK(why.empty());
    CHECK(ReadAll(p.old / ("doa2u-" + kStamp + "-1") / "old.txt") == "the old library");
    CHECK(ReadAll(p.old / ("doa2u-" + kStamp) / "earlier.txt") == "an earlier archive");
    CHECK(ReadAll(p.C / "new.txt") == "the new library");
  }
  {
    const Paths p(Row("clash2"));
    MakeN(p);
    MakeGoodM(p);
    MakeC(p);
    WriteAll(p.old / ("doa2u-" + kStamp), "a file by that name");
    WriteAll(p.old / ("doa2u-" + kStamp + "-1") / "earlier.txt", "an earlier archive");
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
    CHECK(why.empty());
    CHECK(ReadAll(p.old / ("doa2u-" + kStamp + "-2") / "old.txt") == "the old library");
    CHECK(ReadAll(p.old / ("doa2u-" + kStamp)) == "a file by that name");
  }
  {
    const fs::path row = Row("freename");
    CHECK(imp::FreeName(row, "doa2u-x") == row / "doa2u-x");
    WriteAll(row / "doa2u-x", "");
    CHECK(imp::FreeName(row, "doa2u-x") == row / "doa2u-x-1");
  }
}

void TestStamp() {
  Group("stamp: local time %Y%m%d-%H%M%S");
  std::tm t{};
  t.tm_year = 2026 - 1900;
  t.tm_mon = 0;  // January
  t.tm_mday = 2;
  t.tm_hour = 3;
  t.tm_min = 4;
  t.tm_sec = 5;
  CHECK(imp::FormatStamp(t) == "20260102-030405");
  const std::string s = imp::LocalStamp();
  bool shape = s.size() == 15 && s[8] == '-';
  for (size_t i = 0; shape && i < s.size(); ++i)
    if (i != 8 && (s[i] < '0' || s[i] > '9')) shape = false;
  CHECK(shape);
  CHECK(s.size() == 15 && s.substr(0, 2) == "20");
  // The default seams name the archive with the local stamp.
  const Paths p(Row("defaultstamp"));
  MakeN(p);
  MakeGoodM(p);
  MakeC(p);
  CHECK(imp::CompleteSwapAtStart(p.ud, nullptr).empty());
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(p.old, ec)) names.push_back(e.path().filename().string());
  CHECK(names.size() == 1 && names[0].size() == 21 && names[0].substr(0, 6) == "doa2u-" && names[0][14] == '-');
  CHECK(ReadAll(p.C / "new.txt") == "the new library");
}

void TestRefusals() {
  Group("a non-folder N or C, or a folder M: nothing moved, the text names the path");
  {
    const Paths p(Row("n_file"));
    WriteAll(p.N, "a file named doa2u.new");
    MakeGoodM(p);
    MakeC(p);
    const auto before = Snap(p.ud);
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
    CHECK(Has(why, p.N.string()));
    CHECK(Snap(p.ud) == before);
  }
  {
    const Paths p(Row("c_file"));
    MakeN(p);
    MakeGoodM(p);
    WriteAll(p.C, "a file named doa2u");
    const auto before = Snap(p.ud);
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
    CHECK(Has(why, p.C.string()));
    CHECK(Snap(p.ud) == before);
  }
  {
    const Paths p(Row("m_folder"));
    MakeN(p);
    WriteAll(p.M / "inside.txt", kAbcHex + "\n");
    MakeC(p);
    const auto before = Snap(p.ud);
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
    CHECK(Has(why, p.M.string()));
    CHECK(Snap(p.ud) == before);
  }
  {
    // costumes/ cannot be made (a file has its name): nothing moved, the text names it.
    const Paths p(Row("costumes_file"));
    MakeN(p);
    MakeGoodM(p);
    WriteAll(p.costumes, "a file named costumes");
    const auto before = Snap(p.ud);
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
    CHECK(Has(why, p.costumes.string() + " could not be made"));
    auto after = Snap(p.ud);
    CHECK(after == before);
  }
}

void TestRestore() {
  Group("N to C fails after C went to the archive: the archive moves back; when that fails too, the text says where C is");
  {
    const Paths p(Row("restore"));
    MakeN(p);
    MakeGoodM(p);
    MakeC(p);
    imp::SwapSeams s = Fixed();
    const fs::path n = p.N;
    s.rename = [n](const fs::path& from, const fs::path& to, std::string* why) {
      if (from == n) {
        *why = "injected failure";
        return false;
      }
      return imp::RenameNoReplace(from, to, why);
    };
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, s);
    CHECK(Has(why, "doa2u.new"));
    CHECK(Has(why, "injected failure"));
    CHECK(ReadAll(p.C / "old.txt") == "the old library");  // moved back
    CHECK(!fs::exists(p.old / ("doa2u-" + kStamp)));
    CHECK(ReadAll(p.N / "new.txt") == "the new library");
    CHECK(ReadAll(p.M) == kAbcHex + "\n");
  }
  {
    const Paths p(Row("restorefails"));
    MakeN(p);
    MakeGoodM(p);
    MakeC(p);
    imp::SwapSeams s = Fixed();
    const fs::path n = p.N, archive = p.old / ("doa2u-" + kStamp);
    s.rename = [n, archive](const fs::path& from, const fs::path& to, std::string* why) {
      if (from == n || from == archive) {
        *why = "injected failure";
        return false;
      }
      return imp::RenameNoReplace(from, to, why);
    };
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, s);
    CHECK(Has(why, "doa2u-" + kStamp));  // where C now is
    CHECK(ReadAll(archive / "old.txt") == "the old library");
    CHECK(!fs::exists(p.C));
    CHECK(ReadAll(p.N / "new.txt") == "the new library");
    CHECK(ReadAll(p.M) == kAbcHex + "\n");
  }
  {
    // N to C fails with no C: no archive to move back; N and M stay for the next start.
    const Paths p(Row("restore_noc"));
    MakeN(p);
    MakeGoodM(p);
    imp::SwapSeams s = Fixed();
    const fs::path n = p.N;
    s.rename = [n](const fs::path& from, const fs::path& to, std::string* why) {
      if (from == n) {
        *why = "injected failure";
        return false;
      }
      return imp::RenameNoReplace(from, to, why);
    };
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, s);
    CHECK(Has(why, "injected failure"));
    CHECK(!Has(why, "moved back") && !Has(why, "previous"));
    CHECK(!fs::exists(p.C));
    CHECK(ReadAll(p.N / "new.txt") == "the new library");
    CHECK(ReadAll(p.M) == kAbcHex + "\n");
  }
  {
    // The archive rename itself fails: nothing moved.
    const Paths p(Row("archivefails"));
    MakeN(p);
    MakeGoodM(p);
    MakeC(p);
    const auto before = Snap(p.ud);
    imp::SwapSeams s = Fixed();
    const fs::path c = p.C;
    s.rename = [c](const fs::path& from, const fs::path& to, std::string* why) {
      if (from == c) {
        *why = "injected failure";
        return false;
      }
      return imp::RenameNoReplace(from, to, why);
    };
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, s);
    CHECK(Has(why, "injected failure"));
    auto after = Snap(p.ud);
    after.erase("costumes_old");  // made before the renames
    CHECK(after == before);
  }
}

// A single move that refuses with `code` the first `refusals` times it is asked to move `who`, then moves for real.
struct Refuser {
  fs::path who;
  int code = 0;
  int refusals = 0;
  int asked = 0;  // moves of `who` asked for
  imp::RawMoveFn Fn() {
    return [this](const fs::path& from, const fs::path& to, int* os_error) {
      if (from == who && asked++ < refusals) {
        *os_error = code;
        return false;
      }
      return imp::RawMove(from, to, os_error);
    };
  }
};

imp::SwapSeams Through(const imp::RawMoveFn& raw) {
  imp::SwapSeams s = Fixed();
  s.rename = [raw](const fs::path& from, const fs::path& to, std::string* why) {
    return imp::RenameNoReplaceWith(raw, from, to, why);
  };
  return s;
}

void TestRetry() {
  Group("a briefly blocked rename is tried again (X2's numbers); other errors fail at once");
  CHECK(imp::kRenameTries == 10);
  CHECK(imp::kRenameBackoffMs == 22);
  {
    // An error that is not "blocked" (2, file not found, on Windows; ENOENT elsewhere): one try, no wait.
    const Paths p(Row("retry_other"));
    MakeN(p);
    MakeGoodM(p);
    Refuser r{p.N, 2, 100};
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Through(r.Fn()));
    CHECK(!why.empty());
    CHECK(r.asked == 1);
    CHECK(ReadAll(p.N / "new.txt") == "the new library");
  }
#if defined(_WIN32)
  {
    // Refused as access-denied 3 times, then it moves: the swap completes on the 4th try.
    const Paths p(Row("retry_3"));
    MakeN(p);
    MakeGoodM(p);
    MakeC(p);
    Refuser r{p.N, ERROR_ACCESS_DENIED, 3};
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Through(r.Fn()));
    CHECK(why.empty());
    CHECK(r.asked == 4);
    CHECK(ReadAll(p.C / "new.txt") == "the new library");
    CHECK(ReadAll(p.old / ("doa2u-" + kStamp) / "old.txt") == "the old library");
    CHECK(!fs::exists(p.N));
    CHECK(!fs::exists(p.M));
  }
  {
    // Refused as a sharing violation every time: 10 tries over 990 ms, then the archive moves back; state unchanged.
    const Paths p(Row("retry_always"));
    MakeN(p);
    MakeGoodM(p);
    MakeC(p);
    const auto before = Snap(p.ud);
    Refuser r{p.N, ERROR_SHARING_VIOLATION, 1000};
    const auto t0 = std::chrono::steady_clock::now();
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Through(r.Fn()));
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    CHECK(Has(why, p.N.string()));
    CHECK(Has(why, "tried 10 times"));
    CHECK(r.asked == 10);
    CHECK(ms >= 900);
    auto after = Snap(p.ud);
    after.erase("costumes_old");  // made before the renames
    CHECK(after == before);
  }
  {
    // The move back goes through the same retry: N to C always refused, the move back refused twice, then it moves.
    const Paths p(Row("retry_back"));
    MakeN(p);
    MakeGoodM(p);
    MakeC(p);
    Refuser rn{p.N, ERROR_ACCESS_DENIED, 1000};
    Refuser rb{p.old / ("doa2u-" + kStamp), ERROR_ACCESS_DENIED, 2};
    const imp::RawMoveFn n_fn = rn.Fn(), b_fn = rb.Fn();
    const imp::RawMoveFn both = [&](const fs::path& from, const fs::path& to, int* e) {
      return from == rn.who ? n_fn(from, to, e) : b_fn(from, to, e);
    };
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Through(both));
    CHECK(Has(why, "stay in use"));
    CHECK(rb.asked == 3);
    CHECK(ReadAll(p.C / "old.txt") == "the old library");
    CHECK(!fs::exists(p.old / ("doa2u-" + kStamp)));
  }
#endif
}

void TestThrowingLogger() {
  Group("a logger that throws never leaves the swap half done");
  const Paths p(Row("throwlog"));
  MakeN(p);
  MakeGoodM(p);
  MakeC(p);
  int calls = 0;
  const auto thrower = [&calls](const std::string&) {
    ++calls;
    throw std::runtime_error("logger failed");
  };
  std::string why = "<threw>";
  try {
    why = imp::CompleteSwapAtStart(p.ud, thrower, Fixed());
  } catch (...) {
  }
  CHECK(why.empty());
  CHECK(calls >= 3);
  CHECK(ReadAll(p.C / "new.txt") == "the new library");
  CHECK(ReadAll(p.old / ("doa2u-" + kStamp) / "old.txt") == "the old library");
  CHECK(!fs::exists(p.N));
  CHECK(!fs::exists(p.M));
}

void TestRenameNeverReplaces() {
  Group("RenameNoReplace never replaces");
  const fs::path row = Row("noreplace");
  WriteAll(row / "a" / "x.txt", "a");
  WriteAll(row / "b" / "y.txt", "b");
  std::string why;
  CHECK(!imp::RenameNoReplace(row / "a", row / "b", &why));
  CHECK(!why.empty());
  CHECK(ReadAll(row / "a" / "x.txt") == "a");
  CHECK(ReadAll(row / "b" / "y.txt") == "b");
  WriteAll(row / "f1", "1");
  WriteAll(row / "f2", "2");
  CHECK(!imp::RenameNoReplace(row / "f1", row / "f2", &why));
  CHECK(ReadAll(row / "f2") == "2");
  CHECK(imp::RenameNoReplace(row / "a", row / "c", &why));
  CHECK(ReadAll(row / "c" / "x.txt") == "a");
}

void TestUntouched() {
  Group("never touched: doa2u.ready.tmp*, costumes_old contents, other names");
  const Paths p(Row("untouched"));
  MakeN(p);
  MakeGoodM(p);
  MakeC(p);
  WriteAll(p.work / "doa2u.ready.tmp1234", "temp");
  WriteAll(p.work / "doa2u-cache" / "x.bin", "cache");
  WriteAll(p.work / "doa2u-disc" / "DOA2" / "datadvd.afs", "disc");
  WriteAll(p.old / "doa2u.new-20250101-000000" / "f.txt", "kept");
  WriteAll(p.costumes / "other" / "g.txt", "other");
  auto before = Snap(p.ud);
  const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
  CHECK(why.empty());
  auto after = Snap(p.ud);
  // The expected changes, and only those.
  for (const char* gone : {"costumes_work/doa2u.new", "costumes_work/doa2u.new/manifest.txt",
                           "costumes_work/doa2u.new/new.txt", "costumes_work/doa2u.ready", "costumes/doa2u/old.txt"})
    before.erase(gone);
  before["costumes/doa2u/manifest.txt"] = "abc";
  before["costumes/doa2u/new.txt"] = "the new library";
  before["costumes_old/doa2u-" + kStamp] = "<dir>";
  before["costumes_old/doa2u-" + kStamp + "/old.txt"] = "the old library";
  CHECK(after == before);
}

#if defined(_WIN32)
void TestHeldC() {
  Group("Windows: a file in C held open without FILE_SHARE_DELETE: the rename fails, the state stays");
  const Paths p(Row("held"));
  MakeN(p);
  MakeGoodM(p);
  MakeC(p);
  const auto before = Snap(p.ud);
  const std::wstring held = (p.C / "old.txt").wstring();
  HANDLE h = CreateFileW(held.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(h != INVALID_HANDLE_VALUE);
  const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
  if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  CHECK(Has(why, p.C.string()));
  auto after = Snap(p.ud);
  after.erase("costumes_old");  // made before the renames
  CHECK(after == before);
}

void TestMNotRemovable() {
  // (A read-only attribute is no fault here: the MSVC library's remove deletes a read-only file.)
  Group("Windows: M held open without FILE_SHARE_DELETE, so it cannot be removed: the library is in place, the text names M");
  const Paths p(Row("m_held"));
  MakeN(p);
  MakeGoodM(p);
  const std::wstring held = p.M.wstring();
  HANDLE h = CreateFileW(held.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(h != INVALID_HANDLE_VALUE);
  const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
  CHECK(Has(why, p.M.string()));
  CHECK(ReadAll(p.C / "new.txt") == "the new library");
  CHECK(fs::exists(p.M));
  // M without N, still held: the text names M.
  const std::string why2 = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
  CHECK(Has(why2, p.M.string()));
  if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  // Released: the next start removes it.
  CHECK(imp::CompleteSwapAtStart(p.ud, nullptr, Fixed()).empty());
  CHECK(!fs::exists(p.M));
}
#endif

}  // namespace

int main() {
  const auto now = std::chrono::system_clock::now().time_since_epoch();
  g_data = fs::temp_directory_path() / "doa4_doa2u_import_swap_test" /
           ("data-" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(now).count()));
  std::error_code ec;
  fs::create_directories(g_data, ec);
  if (ec || !fs::is_directory(g_data)) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, 1);
    return 1;
  }
  TestMarkerTable();
  TestCountCostumes();
  TestLibraryProblem();
  TestDamagedLibrary();
  TestSetAside();
  TestFinishedAtStart();
  TestCountInstalled();
  TestNWithMatchingMNoC();
  TestNWithMatchingMAndC();
  TestMWithoutN();
  TestNWithoutM();
  TestNWithWrongM();
  TestNothing();
  TestNameClash();
  TestStamp();
  TestRefusals();
  TestRestore();
  TestRetry();
  TestThrowingLogger();
  TestRenameNeverReplaces();
  TestUntouched();
#if defined(_WIN32)
  TestBusyFile();
  TestHeldC();
  TestMNotRemovable();
#else
  Group("the held-file and read-only rows are Windows only (POSIX renames an open file and removes a read-only one)");
#endif
  if (g_failures == 0) {
    fs::remove_all(g_data, ec);
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("data kept in %s\n", g_data.string().c_str());
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
