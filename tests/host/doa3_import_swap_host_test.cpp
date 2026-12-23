// Host test of the DOA3 one-pick import's swap at start (src/doa4_doa3_import_swap.h): one row per row of the swap
// table (costumes_work/doa3.new + doa3.ready -> costumes/doa3, archiving prior costumes/doa3 to
// costumes_old/doa3-<stamp>[-n]), the costumes_old name clash, the folders made when absent, the refusals of a
// non-folder N or C or a folder M, the rename that fails after C went to the archive (moved back; and when the move
// back fails too, the text says where C is), a held file in C (Windows only), and what the swap never touches (including
// DOA2U files). Each row's user data is its own fresh folder under %TEMP%\doa4_doa3_import_swap_test\data-<stamp>\<row>.
// Prints "PASSED: N checks, 0 failures" (or FAILED) as its last line.

#include "../../src/doa4_doa3_import_swap.h"
#include "../../src/doa4_gamefiles.h"  // Sha1Hex, for the marker of a manifest made here

#include <chrono>
#include <cstdio>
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

namespace imp = doa4::doa3_import;
namespace imp2 = doa4::doa2u_import;
namespace fs = std::filesystem;

namespace {

fs::path g_data;

void Group(const char* name) {
  std::printf("group %s\n", name);
  std::fflush(stdout);
}

// SHA-1("abc"), the FIPS 180 example.
const std::string kAbcHex = "a9993e364706816aba3e25717850c26c9cd0d89d";
const std::string kStamp = "20261208-130000";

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
        N(u / "costumes_work" / "doa3.new"),
        M(u / "costumes_work" / "doa3.ready"),
        costumes(u / "costumes"),
        C(u / "costumes" / "doa3"),
        old(u / "costumes_old") {}
};

void MakeN(const Paths& p) {
  WriteAll(p.N / "manifest.txt", "abc");
  WriteAll(p.N / "new.txt", "the new DOA3 library");
}
void MakeC(const Paths& p) { WriteAll(p.C / "old.txt", "the old DOA3 library"); }
void MakeGoodM(const Paths& p) { WriteAll(p.M, kAbcHex + "\n"); }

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

// 0.4.46 review B4 (LibraryProblem's own rows are in the DOA2U suite).
void TestDamagedLibrary() {
  Group("a finished library with a damaged file is not put in place");
  const Paths p(Row("damaged"));
  const std::string manifest = "doa4-costumes 2\nfile a.tpr 3 " + kAbcHex + "\noutfit 1 a 1 none\nbody a.tpr a.tpr\n";
  WriteAll(p.N / "manifest.txt", manifest);
  WriteAll(p.N / "a.tpr", std::string(3, '\0'));
  WriteAll(p.M, doa4::gamefiles::Sha1Hex(manifest.data(), manifest.size()) + "\n");
  MakeC(p);
  const auto before = Snap(p.ud);
  Log log;
  CHECK(imp::CompleteSwapAtStart(p.ud, log.Fn(), Fixed()) ==
        "The new DOA3 costumes are damaged (a.tpr does not hold what the import wrote) and were not put in place; the "
        "previous ones stay in use. Import them again");
  CHECK(Snap(p.ud) == before);
  WriteAll(p.N / "a.tpr", "abc");
  CHECK(imp::CompleteSwapAtStart(p.ud, log.Fn(), Fixed()).empty());
  CHECK(ReadAll(p.C / "a.tpr") == "abc");
  CHECK(ReadAll(p.old / ("doa3-" + kStamp) / "old.txt") == "the old DOA3 library");
}

// 0.4.46 review B5 (the rest of its rows are in the DOA2U suite): DOA3's names, and DOA2U's folders are not touched.
void TestSetAside() {
  Group("a finished library set aside before another import, then put in place");
  const Paths p(Row("aside"));
  MakeN(p);
  MakeGoodM(p);
  WriteAll(p.work / "doa2u.new" / "manifest.txt", "abc");
  WriteAll(p.work / "doa2u.ready", kAbcHex + "\n");
  CHECK(imp2::SetFinishedAside(imp::kSwapGame, p.ud, nullptr, Fixed()).empty());
  CHECK(!fs::exists(p.N) && !fs::exists(p.M));
  CHECK(ReadAll(p.work / "doa3.finished" / "new.txt") == "the new DOA3 library");
  CHECK(ReadAll(p.work / "doa3.finished.ready") == kAbcHex + "\n");
  CHECK(fs::exists(p.work / "doa2u.new") && fs::exists(p.work / "doa2u.ready"));
  CHECK(imp::CompleteSwapAtStart(p.ud, nullptr, Fixed()).empty());
  CHECK(ReadAll(p.C / "new.txt") == "the new DOA3 library");
  CHECK(!fs::exists(p.costumes / "doa2u"));
}

void TestNWithMatchingMNoC() {
  Group("row 1: N with M matching, no C (costumes/ and costumes_old/ absent)");
  const Paths p(Row("n_m"));
  MakeN(p);
  MakeGoodM(p);
  Log log;
  const std::string why = imp::CompleteSwapAtStart(p.ud, log.Fn(), Fixed());
  CHECK(why.empty());
  CHECK(ReadAll(p.C / "new.txt") == "the new DOA3 library");
  CHECK(ReadAll(p.C / "manifest.txt") == "abc");
  CHECK(!fs::exists(p.N));
  CHECK(!fs::exists(p.M));
  CHECK(fs::is_directory(p.old));
  CHECK(Snap(p.old).empty());
  CHECK(log.Any("doa3.new"));
}

void TestNWithMatchingMAndC() {
  Group("row 1: N with M matching, C there: C to costumes_old/doa3-<stamp>");
  const Paths p(Row("n_m_c"));
  MakeN(p);
  MakeGoodM(p);
  MakeC(p);
  Log log;
  const std::string why = imp::CompleteSwapAtStart(p.ud, log.Fn(), Fixed());
  CHECK(why.empty());
  CHECK(ReadAll(p.C / "new.txt") == "the new DOA3 library");
  CHECK(!fs::exists(p.C / "old.txt"));
  CHECK(ReadAll(p.old / ("doa3-" + kStamp) / "old.txt") == "the old DOA3 library");
  CHECK(!fs::exists(p.N));
  CHECK(!fs::exists(p.M));
  CHECK(log.Any("doa3-" + kStamp));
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
  CHECK(ReadAll(p.C / "old.txt") == "the old DOA3 library");
  CHECK(!fs::exists(p.old));
  CHECK(log.Any("doa3.ready"));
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
  CHECK(log.Any("DOA3"));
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
    WriteAll(p.work / "doa3-cache" / "x.bin", "cache");
    const auto before = Snap(p.ud);
    Log log;
    CHECK(imp::CompleteSwapAtStart(p.ud, log.Fn(), Fixed()).empty());
    CHECK(Snap(p.ud) == before);
  }
  {
    const fs::path missing = g_data / "no_such_ud";
    Log log;
    CHECK(imp::CompleteSwapAtStart(missing, log.Fn(), Fixed()).empty());
    CHECK(!fs::exists(missing));
  }
}

void TestNameClash() {
  Group("costumes_old name clash: -1, then -2 (reused FreeName)");
  {
    const Paths p(Row("clash1"));
    MakeN(p);
    MakeGoodM(p);
    MakeC(p);
    WriteAll(p.old / ("doa3-" + kStamp) / "earlier.txt", "an earlier archive");
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
    CHECK(why.empty());
    CHECK(ReadAll(p.old / ("doa3-" + kStamp + "-1") / "old.txt") == "the old DOA3 library");
    CHECK(ReadAll(p.old / ("doa3-" + kStamp) / "earlier.txt") == "an earlier archive");
    CHECK(ReadAll(p.C / "new.txt") == "the new DOA3 library");
  }
  {
    const Paths p(Row("clash2"));
    MakeN(p);
    MakeGoodM(p);
    MakeC(p);
    WriteAll(p.old / ("doa3-" + kStamp), "a file by that name");
    WriteAll(p.old / ("doa3-" + kStamp + "-1") / "earlier.txt", "an earlier archive");
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
    CHECK(why.empty());
    CHECK(ReadAll(p.old / ("doa3-" + kStamp + "-2") / "old.txt") == "the old DOA3 library");
    CHECK(ReadAll(p.old / ("doa3-" + kStamp)) == "a file by that name");
  }
}

void TestDefaultStamp() {
  Group("default seams: archive named doa3-<local stamp>");
  const Paths p(Row("defaultstamp"));
  MakeN(p);
  MakeGoodM(p);
  MakeC(p);
  CHECK(imp::CompleteSwapAtStart(p.ud, nullptr).empty());
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(p.old, ec)) names.push_back(e.path().filename().string());
  CHECK(names.size() == 1 && names[0].size() == 20 && names[0].substr(0, 5) == "doa3-" && names[0][13] == '-');
  CHECK(ReadAll(p.C / "new.txt") == "the new DOA3 library");
}

void TestRefusals() {
  Group("a non-folder N or C, or a folder M: nothing moved, the text names the path");
  {
    const Paths p(Row("n_file"));
    WriteAll(p.N, "a file named doa3.new");
    MakeGoodM(p);
    MakeC(p);
    const auto before = Snap(p.ud);
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
    CHECK(Has(why, p.N.string()));
    CHECK(Has(why, "DOA3"));
    CHECK(Snap(p.ud) == before);
  }
  {
    const Paths p(Row("c_file"));
    MakeN(p);
    MakeGoodM(p);
    WriteAll(p.C, "a file named doa3");
    const auto before = Snap(p.ud);
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
    CHECK(Has(why, p.C.string()));
    CHECK(Has(why, "DOA3"));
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
    CHECK(Has(why, "DOA3"));
    CHECK(Snap(p.ud) == before);
  }
  {
    const Paths p(Row("costumes_file"));
    MakeN(p);
    MakeGoodM(p);
    WriteAll(p.costumes, "a file named costumes");
    const auto before = Snap(p.ud);
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
    CHECK(Has(why, p.costumes.string() + " could not be made"));
    CHECK(Snap(p.ud) == before);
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
      return imp2::RenameNoReplace(from, to, why);
    };
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, s);
    CHECK(Has(why, "doa3.new"));
    CHECK(Has(why, "injected failure"));
    CHECK(Has(why, "DOA3"));
    CHECK(ReadAll(p.C / "old.txt") == "the old DOA3 library");
    CHECK(!fs::exists(p.old / ("doa3-" + kStamp)));
    CHECK(ReadAll(p.N / "new.txt") == "the new DOA3 library");
    CHECK(ReadAll(p.M) == kAbcHex + "\n");
  }
  {
    const Paths p(Row("restorefails"));
    MakeN(p);
    MakeGoodM(p);
    MakeC(p);
    imp::SwapSeams s = Fixed();
    const fs::path n = p.N, archive = p.old / ("doa3-" + kStamp);
    s.rename = [n, archive](const fs::path& from, const fs::path& to, std::string* why) {
      if (from == n || from == archive) {
        *why = "injected failure";
        return false;
      }
      return imp2::RenameNoReplace(from, to, why);
    };
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, s);
    CHECK(Has(why, "doa3-" + kStamp));
    CHECK(ReadAll(archive / "old.txt") == "the old DOA3 library");
    CHECK(!fs::exists(p.C));
    CHECK(ReadAll(p.N / "new.txt") == "the new DOA3 library");
    CHECK(ReadAll(p.M) == kAbcHex + "\n");
  }
  {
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
      return imp2::RenameNoReplace(from, to, why);
    };
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, s);
    CHECK(Has(why, "injected failure"));
    CHECK(!Has(why, "moved back") && !Has(why, "previous"));
    CHECK(!fs::exists(p.C));
    CHECK(ReadAll(p.N / "new.txt") == "the new DOA3 library");
    CHECK(ReadAll(p.M) == kAbcHex + "\n");
  }
  {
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
      return imp2::RenameNoReplace(from, to, why);
    };
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, s);
    CHECK(Has(why, "injected failure"));
    auto after = Snap(p.ud);
    after.erase("costumes_old");
    CHECK(after == before);
  }
}

struct Refuser {
  fs::path who;
  int code = 0;
  int refusals = 0;
  int asked = 0;
  imp2::RawMoveFn Fn() {
    return [this](const fs::path& from, const fs::path& to, int* os_error) {
      if (from == who && asked++ < refusals) {
        *os_error = code;
        return false;
      }
      return imp2::RawMove(from, to, os_error);
    };
  }
};

imp::SwapSeams Through(const imp2::RawMoveFn& raw) {
  imp::SwapSeams s = Fixed();
  s.rename = [raw](const fs::path& from, const fs::path& to, std::string* why) {
    return imp2::RenameNoReplaceWith(raw, from, to, why);
  };
  return s;
}

void TestRetry() {
  Group("reused RenameNoReplace retry works through CompleteSwapAtStart");
  {
    const Paths p(Row("retry_other"));
    MakeN(p);
    MakeGoodM(p);
    Refuser r{p.N, 2, 100};
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Through(r.Fn()));
    CHECK(!why.empty());
    CHECK(r.asked == 1);
    CHECK(ReadAll(p.N / "new.txt") == "the new DOA3 library");
  }
#if defined(_WIN32)
  {
    const Paths p(Row("retry_3"));
    MakeN(p);
    MakeGoodM(p);
    MakeC(p);
    Refuser r{p.N, ERROR_ACCESS_DENIED, 3};
    const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Through(r.Fn()));
    CHECK(why.empty());
    CHECK(r.asked == 4);
    CHECK(ReadAll(p.C / "new.txt") == "the new DOA3 library");
    CHECK(ReadAll(p.old / ("doa3-" + kStamp) / "old.txt") == "the old DOA3 library");
    CHECK(!fs::exists(p.N));
    CHECK(!fs::exists(p.M));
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
  CHECK(ReadAll(p.C / "new.txt") == "the new DOA3 library");
  CHECK(ReadAll(p.old / ("doa3-" + kStamp) / "old.txt") == "the old DOA3 library");
  CHECK(!fs::exists(p.N));
  CHECK(!fs::exists(p.M));
}

void TestUntouched() {
  Group("never touched: doa3.ready.tmp*, costumes_old contents, DOA2U files, other names");
  const Paths p(Row("untouched"));
  MakeN(p);
  MakeGoodM(p);
  MakeC(p);
  WriteAll(p.work / "doa3.ready.tmp1234", "temp");
  WriteAll(p.work / "doa3-cache" / "x.bin", "cache");
  WriteAll(p.work / "doa3-disc" / "DOA3" / "loadfile.afs", "disc");
  WriteAll(p.work / "doa2u.new" / "manifest.txt", "d2u");
  WriteAll(p.work / "doa2u.ready", kAbcHex + "\n");
  WriteAll(p.costumes / "doa2u" / "keep.txt", "d2u live");
  WriteAll(p.old / "doa3.new-20250101-000000" / "f.txt", "kept");
  WriteAll(p.old / "doa2u-20250101-000000" / "d.txt", "kept d2u");
  WriteAll(p.costumes / "other" / "g.txt", "other");
  auto before = Snap(p.ud);
  const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
  CHECK(why.empty());
  auto after = Snap(p.ud);
  for (const char* gone : {"costumes_work/doa3.new", "costumes_work/doa3.new/manifest.txt",
                           "costumes_work/doa3.new/new.txt", "costumes_work/doa3.ready", "costumes/doa3/old.txt"})
    before.erase(gone);
  before["costumes/doa3/manifest.txt"] = "abc";
  before["costumes/doa3/new.txt"] = "the new DOA3 library";
  before["costumes_old/doa3-" + kStamp] = "<dir>";
  before["costumes_old/doa3-" + kStamp + "/old.txt"] = "the old DOA3 library";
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
  after.erase("costumes_old");
  CHECK(after == before);
}

void TestMNotRemovable() {
  Group("Windows: M held open without FILE_SHARE_DELETE: library in place, text names M");
  const Paths p(Row("m_held"));
  MakeN(p);
  MakeGoodM(p);
  const std::wstring held = p.M.wstring();
  HANDLE h = CreateFileW(held.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(h != INVALID_HANDLE_VALUE);
  const std::string why = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
  CHECK(Has(why, p.M.string()));
  CHECK(ReadAll(p.C / "new.txt") == "the new DOA3 library");
  CHECK(fs::exists(p.M));
  const std::string why2 = imp::CompleteSwapAtStart(p.ud, nullptr, Fixed());
  CHECK(Has(why2, p.M.string()));
  if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  CHECK(imp::CompleteSwapAtStart(p.ud, nullptr, Fixed()).empty());
  CHECK(!fs::exists(p.M));
}
#endif

}  // namespace

int main() {
  const auto now = std::chrono::system_clock::now().time_since_epoch();
  g_data = fs::temp_directory_path() / "doa4_doa3_import_swap_test" /
           ("data-" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(now).count()));
  std::error_code ec;
  fs::create_directories(g_data, ec);
  if (ec || !fs::is_directory(g_data)) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, 1);
    return 1;
  }
  TestDamagedLibrary();
  TestSetAside();
  TestNWithMatchingMNoC();
  TestNWithMatchingMAndC();
  TestMWithoutN();
  TestNWithoutM();
  TestNWithWrongM();
  TestNothing();
  TestNameClash();
  TestDefaultStamp();
  TestRefusals();
  TestRestore();
  TestRetry();
  TestThrowingLogger();
  TestUntouched();
#if defined(_WIN32)
  TestHeldC();
  TestMNotRemovable();
#else
  Group("the held-file rows are Windows only (POSIX renames an open file)");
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
