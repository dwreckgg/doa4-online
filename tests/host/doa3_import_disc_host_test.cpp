// Host test of the DOA3 one-pick import's disc extract (src/doa4_doa3_import_disc.h) on synthetic XDVDFS images
// (xdvdfs_fixtures.h, both offset 0 XISO and offset 0x18300000 XGD1): loadfile.afs found with case ignored at any
// depth (and which folder wins when two hold loadfile.afs), Default.xbe from that folder first and then the root,
// the four outcomes that refuse, a cancel mid-file, a kept same-size file, the source.txt stamp, the .part names and
// the progress calls. Files go under %TEMP%\doa4_doa3_import_disc_test\data-<stamp>\<row>, each row in its own folder
// made fresh; the data folder is removed when every check passed. Each group prints "group <name>" (flushed) before
// its checks; a failed check prints "FAIL <file>:<line>: <expr>". Prints "PASSED: N checks, 0 failures" (or FAILED)
// as its last line.

#include "../../src/doa4_doa3_import_disc.h"
#include "../../src/doa4_utf8.h"
#include "xdvdfs_fixtures.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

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
namespace fx = doa4::xdvdfs::fixtures;
namespace fs = std::filesystem;
using R = imp::DiscResult;

namespace {

fs::path g_data;

void Group(const char* name) {
  std::printf("group %s\n", name);
  std::fflush(stdout);
}

// Bytes that differ per seed and per position.
std::string Bytes(size_t n, int seed) {
  std::string s(n, '\0');
  for (size_t i = 0; i < n; ++i) s[i] = char((i * 31 + size_t(seed) * 77 + 5) % 251);
  return s;
}

std::string ReadAll(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  if (!in) return "<missing>";
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool WriteAll(const fs::path& p, const std::string& data) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(data.data(), std::streamsize(data.size()));
  return bool(out);
}

// A fresh folder for one row (removed first, so an earlier failed row leaves nothing behind for this one).
fs::path Row(const char* name) {
  const fs::path dir = g_data / name;
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir, ec);
  return dir;
}

fs::path WriteImage(const fs::path& row, const std::vector<fx::FakeFile>& files,
                    const char* filename = "disc.iso") {
  const fx::BuiltImage img = fx::BuildImage(files);
  const fs::path p = row / filename;
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(reinterpret_cast<const char*>(img.bytes.data()), std::streamsize(img.bytes.size()));
  return p;
}

bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// How many entries a folder holds (0 when it does not exist).
size_t Count(const fs::path& dir) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return 0;
  size_t n = 0;
  for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) ++n;
  return n;
}

struct Progress {
  std::vector<std::pair<uint64_t, uint64_t>> calls;
  std::function<void(uint64_t, uint64_t)> Fn() {
    return [this](uint64_t d, uint64_t t) { calls.emplace_back(d, t); };
  }
  bool Monotonic() const {
    for (size_t i = 1; i < calls.size(); ++i)
      if (calls[i].first < calls[i - 1].first || calls[i].second != calls[0].second) return false;
    return true;
  }
};

// An image held in memory from `img_.base` on (bytes before `base` read as zeros, so XGD1 at 0x18300000 needs no
// 400 MB buffer), whose reads fail when they touch [fail_lo, fail_hi).
class SparseFaultSource : public doa4::xdvdfs::Source {
 public:
  explicit SparseFaultSource(fx::BuiltImage img) : img_(std::move(img)) {}
  uint64_t size() const override { return img_.base + img_.bytes.size(); }
  bool Read(uint64_t offset, void* dst, size_t n) override {
    if (offset > size() || n > size() - offset) return false;
    if (offset < fail_hi && offset + n > fail_lo) return false;
    auto* out = static_cast<uint8_t*>(dst);
    size_t done = 0;
    if (offset < img_.base) {
      const size_t zeros = size_t(std::min<uint64_t>(n, img_.base - offset));
      std::memset(out, 0, zeros);
      done += zeros;
    }
    if (done < n) {
      const size_t from = size_t((offset + done) - img_.base);
      std::memcpy(out + done, img_.bytes.data() + from, n - done);
    }
    return true;
  }
  uint64_t fail_lo = 0, fail_hi = 0;

 private:
  fx::BuiltImage img_;
};

constexpr uint64_t kSmallChunk = 1000;
constexpr uint64_t kXgd1Base = 0x18300000;

const std::string kAfs = Bytes(2500, 1);
const std::string kXbe = Bytes(1300, 2);
const std::string kRootXbe = Bytes(1150, 3);

void TestConstants() {
  Group("constants");
  CHECK(imp::kDiscChunk == uint64_t(8) * 1024 * 1024);
}

void TestMixedCase() {
  Group("mixed case XISO (offset 0), Default.xbe in folder beside root Default.xbe");
  const fs::path row = Row("mixed");
  const fs::path image = WriteImage(row, {{"Doa3/LOADFILE.AFS", kAfs},
                                          {"Doa3/default.xbe", kXbe},
                                          {"Default.xbe", kRootXbe},
                                          {"Doa3/other.bin", Bytes(10, 9)}},
                                    "doa3.xiso");
  Progress pr;
  const fs::path target = row / "doa3-disc";
  const R r = imp::ExtractDoa3Files(image, target, [] { return false; }, pr.Fn(), kSmallChunk);
  const fs::path out = target / "DOA3";
  CHECK(r.outcome == R::kOk);
  CHECK(Has(r.detail, "DOA3"));
  CHECK(ReadAll(out / "loadfile.afs") == kAfs);
  CHECK(ReadAll(out / "Default.xbe") == kXbe);  // the folder's xbe, not the root's
  CHECK(!fs::exists(out / "other.bin"));
  CHECK(Count(out) == 3);  // loadfile.afs, Default.xbe, source.txt; no .part file stays
  // Each name as the importer spells it (the directory lists the real case).
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(out, ec)) names.push_back(e.path().filename().string());
  std::sort(names.begin(), names.end());
  CHECK(names == (std::vector<std::string>{"Default.xbe", "loadfile.afs", "source.txt"}));
  // Progress: total = both files; at least one call per chunk (3 + 2); ends at total.
  const uint64_t total = kAfs.size() + kXbe.size();
  CHECK(pr.calls.size() >= 5);
  CHECK(!pr.calls.empty() && pr.calls.back().first == total && pr.calls.back().second == total);
  CHECK(pr.Monotonic());
}

void TestXgd1Offset() {
  Group("XGD1 offset 0x18300000 (root and subfolder layouts)");
  {
    const fs::path row = Row("xgd1root");
    SparseFaultSource src(fx::BuildImage({{"LOADFILE.AFS", kAfs}, {"default.xbe", kXbe}}, kXgd1Base));
    Progress pr;
    const R r = imp::ExtractDoa3FilesFrom(src, "doa3-xgd1.iso", row / "t", nullptr, pr.Fn(), kSmallChunk);
    const fs::path out = row / "t" / "DOA3";
    CHECK(r.outcome == R::kOk);
    CHECK(ReadAll(out / "loadfile.afs") == kAfs);
    CHECK(ReadAll(out / "Default.xbe") == kXbe);
    CHECK(Count(out) == 3);
    const std::string expected_stamp = "doa3-xgd1.iso\t" + std::to_string(src.size()) + "\t0\n";
    CHECK(ReadAll(out / "source.txt") == expected_stamp);
    const uint64_t total = kAfs.size() + kXbe.size();
    CHECK(!pr.calls.empty() && pr.calls.back().first == total && pr.calls.back().second == total);
    CHECK(pr.Monotonic());
  }
  {
    const fs::path row = Row("xgd1sub");
    SparseFaultSource src(fx::BuildImage({{"DOA3/loadfile.afs", kAfs}, {"DEFAULT.XBE", kRootXbe}}, kXgd1Base));
    const R r = imp::ExtractDoa3FilesFrom(src, "doa3-xgd1-sub.iso", row / "t", nullptr, nullptr, kSmallChunk);
    const fs::path out = row / "t" / "DOA3";
    CHECK(r.outcome == R::kOk);
    CHECK(ReadAll(out / "loadfile.afs") == kAfs);
    CHECK(ReadAll(out / "Default.xbe") == kRootXbe);
    CHECK(Count(out) == 3);
  }
}

void TestXbePlaces() {
  Group("xbe: root fallback, subfolder preferred over root, and both at disc root");
  {
    const fs::path row = Row("rootxbe");
    const fs::path image = WriteImage(row, {{"DOA3/loadfile.afs", kAfs}, {"default.XBE", kRootXbe}});
    // The default chunk (kDiscChunk) and empty callbacks.
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr);
    CHECK(r.outcome == R::kOk);
    CHECK(ReadAll(row / "t" / "DOA3" / "loadfile.afs") == kAfs);
    CHECK(ReadAll(row / "t" / "DOA3" / "Default.xbe") == kRootXbe);
    CHECK(Count(row / "t" / "DOA3") == 3);
  }
  {
    const fs::path row = Row("folderfirst");
    const fs::path image =
        WriteImage(row, {{"DOA3/loadfile.afs", kAfs}, {"DOA3/default.xbe", kXbe}, {"Default.xbe", kRootXbe}});
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk);
    CHECK(r.outcome == R::kOk);
    CHECK(ReadAll(row / "t" / "DOA3" / "Default.xbe") == kXbe);
  }
  {
    const fs::path row = Row("afsatroot");
    const fs::path image = WriteImage(row, {{"LOADFILE.afs", kAfs}, {"default.xbe", kXbe}});
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk);
    const fs::path out = row / "t" / "DOA3";
    CHECK(r.outcome == R::kOk);
    CHECK(ReadAll(out / "loadfile.afs") == kAfs);
    CHECK(ReadAll(out / "Default.xbe") == kXbe);
    std::vector<std::string> names;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(out, ec)) names.push_back(e.path().filename().string());
    std::sort(names.begin(), names.end());
    CHECK(names == (std::vector<std::string>{"Default.xbe", "loadfile.afs", "source.txt"}));
  }
}

void TestWhichFolder() {
  Group("two folders hold loadfile.afs: the first in a depth-first walk sorted by name");
  {
    // "B" sorts before "a" by byte value; with case ignored "a" comes first. Given in the image B first.
    const fs::path row = Row("twofolders");
    const fs::path image = WriteImage(row, {{"B/loadfile.afs", Bytes(100, 20)},
                                            {"B/Default.xbe", kRootXbe},
                                            {"a/x/loadfile.afs", kAfs},
                                            {"a/x/Default.xbe", kXbe}});
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk);
    CHECK(r.outcome == R::kOk);
    CHECK(ReadAll(row / "t" / "DOA3" / "loadfile.afs") == kAfs);
    CHECK(ReadAll(row / "t" / "DOA3" / "Default.xbe") == kXbe);
  }
  {
    // A folder comes before the folders inside it, though "x" (a folder) is listed first.
    const fs::path row = Row("nested");
    const fs::path image = WriteImage(row, {{"a/x/loadfile.afs", Bytes(100, 21)},
                                            {"a/x/Default.xbe", kRootXbe},
                                            {"a/loadfile.afs", kAfs},
                                            {"a/Default.xbe", kXbe}});
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk);
    CHECK(r.outcome == R::kOk);
    CHECK(ReadAll(row / "t" / "DOA3" / "loadfile.afs") == kAfs);
    CHECK(ReadAll(row / "t" / "DOA3" / "Default.xbe") == kXbe);
  }
}

void TestNotDoa3() {
  Group("not a DOA3 disc");
  {
    const fs::path row = Row("noloadfile");
    const fs::path image = WriteImage(row, {{"DOA3/loadfile.afs.bak", kAfs}, {"Default.xbe", kXbe}});
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk);
    CHECK(r.outcome == R::kNotDoa3);
    CHECK(Has(r.detail, "loadfile.afs"));
    CHECK(!fs::exists(row / "t"));  // nothing created
  }
  {
    const fs::path row = Row("noxbe");
    const fs::path image = WriteImage(row, {{"DOA3/loadfile.afs", kAfs}, {"DOA3/sub/Default.xbe", kXbe}});
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk);
    CHECK(r.outcome == R::kNotDoa3);
    CHECK(Has(r.detail, "Default.xbe"));
    CHECK(Has(r.detail, "neither"));
    CHECK(!fs::exists(row / "t"));
  }
  {
    const fs::path row = Row("noxberoot");
    const fs::path image = WriteImage(row, {{"loadfile.afs", kAfs}, {"sub/Default.xbe", kXbe}});
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk);
    CHECK(r.outcome == R::kNotDoa3);
    CHECK(Has(r.detail, "Default.xbe"));
    CHECK(Has(r.detail, "not in the disc's root"));
    CHECK(!fs::exists(row / "t"));
  }
  {
    const fs::path row = Row("notxbox");
    const fs::path image = row / "random.iso";
    CHECK(WriteAll(image, Bytes(100000, 30)));
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk);
    CHECK(r.outcome == R::kNotDoa3);
    CHECK(Has(r.detail, "random.iso"));
    CHECK(!fs::exists(row / "t"));
  }
}

void TestReadErrors() {
  Group("read errors");
  {
    const fs::path row = Row("missingimage");
    const R r = imp::ExtractDoa3Files(row / "nothere.iso", row / "t", nullptr, nullptr, kSmallChunk);
    CHECK(r.outcome == R::kReadError);
    CHECK(Has(r.detail, "nothere.iso"));
  }
  {
    // A damaged table: the root table's sector points past the end.
    const fs::path row = Row("damaged");
    fx::BuiltImage img = fx::BuildImage({{"loadfile.afs", kAfs}, {"Default.xbe", kXbe}});
    const uint32_t far_sector = 0x00FFFFFF;
    std::memcpy(&img.bytes[32 * fx::kSector + 20], &far_sector, 4);
    const fs::path image = row / "damaged.iso";
    CHECK(WriteAll(image, std::string(img.bytes.begin(), img.bytes.end())));
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk);
    CHECK(r.outcome == R::kReadError);
    CHECK(Has(r.detail, "damaged.iso"));
  }
  {
    // Truncated image: last sector (holding the root directory table) cut short before the end.
    const fs::path row = Row("truncated");
    fx::BuiltImage img = fx::BuildImage({{"loadfile.afs", kAfs}, {"Default.xbe", kXbe}});
    img.bytes.resize(img.bytes.size() - fx::kSector);
    const fs::path image = row / "trunc.iso";
    CHECK(WriteAll(image, std::string(img.bytes.begin(), img.bytes.end())));
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk);
    CHECK(r.outcome == R::kReadError);
    CHECK(Has(r.detail, "trunc.iso"));
    CHECK(!fs::exists(row / "t"));
  }
  {
    // A read of Default.xbe's data fails part-way (its second chunk); loadfile.afs was already copied.
    const fs::path row = Row("shortread");
    const std::vector<fx::FakeFile> files = {{"DOA3/loadfile.afs", kAfs}, {"DOA3/Default.xbe", kXbe}};
    SparseFaultSource probe(fx::BuildImage(files));
    doa4::xdvdfs::Error err;
    const auto vol = doa4::xdvdfs::ReadVolume(probe, &err);
    const doa4::xdvdfs::Entry* xbe = vol ? doa4::xdvdfs::FindFile(*vol, "DOA3/Default.xbe") : nullptr;
    CHECK(xbe != nullptr);
    if (xbe) {
      SparseFaultSource src(fx::BuildImage(files));
      src.fail_lo = xbe->offset + kSmallChunk + 10;
      src.fail_hi = xbe->offset + kSmallChunk + 11;
      const R r = imp::ExtractDoa3FilesFrom(src, "fault.iso", row / "t", nullptr, nullptr, kSmallChunk);
      CHECK(r.outcome == R::kReadError);
      CHECK(Has(r.detail, "Default.xbe"));
      CHECK(!fs::exists(row / "t" / "DOA3" / "Default.xbe"));
      CHECK(ReadAll(row / "t" / "DOA3" / "loadfile.afs") == kAfs);
    }
  }
}

void TestCancel() {
  Group("a cancel mid-file leaves no final name");
  const fs::path row = Row("cancel");
  const fs::path image = WriteImage(row, {{"loadfile.afs", kAfs}, {"Default.xbe", kXbe}});
  Progress pr;
  int asked = 0;
  // Asked before each chunk: the first chunk of loadfile.afs is written, the second is cancelled.
  const auto cancelled = [&] { return ++asked >= 2; };
  const R r = imp::ExtractDoa3Files(image, row / "t", cancelled, pr.Fn(), kSmallChunk);
  const fs::path out = row / "t" / "DOA3";
  CHECK(r.outcome == R::kCancelled);
  CHECK(Has(r.detail, "loadfile.afs"));
  CHECK(!fs::exists(out / "loadfile.afs"));
  CHECK(!fs::exists(out / "Default.xbe"));
  CHECK(asked == 2);
  CHECK(!pr.calls.empty() && pr.calls.back().first == kSmallChunk);
}

void TestKeepSameSize() {
  Group("the same image again: a file already there at the same size is kept; another size is replaced");
  const fs::path row = Row("keep");
  const fs::path image = WriteImage(row, {{"loadfile.afs", kAfs}, {"Default.xbe", kXbe}});
  const fs::path out = row / "t" / "DOA3";
  CHECK(imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk).outcome == R::kOk);
  const std::string same(kAfs.size(), 'Z');         // same size, other bytes: kept
  const std::string shorter(kXbe.size() - 1, 'Y');  // another size: replaced
  CHECK(WriteAll(out / "loadfile.afs", same));
  CHECK(WriteAll(out / "Default.xbe", shorter));
  Progress pr;
  const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, pr.Fn(), kSmallChunk);
  CHECK(r.outcome == R::kOk);
  CHECK(ReadAll(out / "loadfile.afs") == same);
  CHECK(ReadAll(out / "Default.xbe") == kXbe);
  const uint64_t total = kAfs.size() + kXbe.size();
  CHECK(!pr.calls.empty() && pr.calls.back().first == total && pr.calls.back().second == total);
  // The kept file counts at once: one call for it, then 2 chunks for Default.xbe.
  CHECK(!pr.calls.empty() && pr.calls.front().first == kAfs.size());
  CHECK(pr.calls.size() == 3);
}

void TestSourceStamp() {
  Group("the source stamp: another image or no stamp keeps nothing; a retry of the same image keeps what it finished");
  const std::vector<fx::FakeFile> a = {{"loadfile.afs", kAfs}, {"Default.xbe", kXbe}};
  {
    // The stamp's form: the absolute path, the size, the ticks; tab separated; LF.
    const fs::path row = Row("stampform");
    const fs::path image = WriteImage(row, a);
    CHECK(imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk).outcome == R::kOk);
    const std::string stamp = ReadAll(row / "t" / "DOA3" / "source.txt");
    const std::string prefix = doa4::Utf8(fs::absolute(image)) + "\t" + std::to_string(fs::file_size(image)) + "\t";
    CHECK(stamp.compare(0, prefix.size(), prefix) == 0);
    CHECK(stamp.size() > prefix.size() + 1 && stamp.back() == '\n' && stamp.find('\n') == stamp.size() - 1);
    CHECK(!fs::exists(row / "t" / "DOA3" / "source.txt.tmp"));
  }
  {
    // Another image whose files have the same sizes: nothing kept.
    const fs::path row = Row("otherimage");
    const fs::path image_a = WriteImage(row, a);
    CHECK(imp::ExtractDoa3Files(image_a, row / "t", nullptr, nullptr, kSmallChunk).outcome == R::kOk);
    const std::string afs_b = Bytes(kAfs.size(), 41), xbe_b = Bytes(kXbe.size(), 42);
    const fs::path image_b = WriteImage(row, {{"loadfile.afs", afs_b}, {"default.xbe", xbe_b}}, "other.xiso");
    Progress pr;
    const R r = imp::ExtractDoa3Files(image_b, row / "t", nullptr, pr.Fn(), kSmallChunk);
    const fs::path out = row / "t" / "DOA3";
    CHECK(r.outcome == R::kOk);
    CHECK(ReadAll(out / "loadfile.afs") == afs_b);
    CHECK(ReadAll(out / "Default.xbe") == xbe_b);
    CHECK(pr.calls.size() == 5);  // every chunk copied: 3 + 2
    CHECK(Has(ReadAll(out / "source.txt"), "other.xiso"));
  }
  {
    // No stamp beside same-size files: nothing kept.
    const fs::path row = Row("nostamp");
    const fs::path image = WriteImage(row, a);
    const fs::path out = row / "t" / "DOA3";
    CHECK(imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk).outcome == R::kOk);
    std::error_code ec;
    CHECK(fs::remove(out / "source.txt", ec));
    CHECK(WriteAll(out / "loadfile.afs", std::string(kAfs.size(), 'Z')));
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk);
    CHECK(r.outcome == R::kOk);
    CHECK(ReadAll(out / "loadfile.afs") == kAfs);
    CHECK(fs::exists(out / "source.txt"));
  }
  {
    // A cancel in the second file, then the same image: the finished first file is kept, the rest is copied.
    const fs::path row = Row("cancelretry");
    const fs::path image = WriteImage(row, a);
    const fs::path out = row / "t" / "DOA3";
    int asked = 0;
    // 3 chunks for loadfile.afs (asked 1,2,3), 1st chunk of Default.xbe (asked 4), 2nd chunk cancelled (asked 5).
    const R r1 = imp::ExtractDoa3Files(image, row / "t", [&] { return ++asked >= 5; }, nullptr, kSmallChunk);
    CHECK(r1.outcome == R::kCancelled);
    CHECK(Has(r1.detail, "Default.xbe"));
    CHECK(ReadAll(out / "loadfile.afs") == kAfs);
    CHECK(!fs::exists(out / "Default.xbe"));
    const std::string marked(kAfs.size(), 'Z');  // same size, other bytes: shows the file is kept, not copied again
    CHECK(WriteAll(out / "loadfile.afs", marked));
    Progress pr;
    const R r2 = imp::ExtractDoa3Files(image, row / "t", nullptr, pr.Fn(), kSmallChunk);
    CHECK(r2.outcome == R::kOk);
    CHECK(ReadAll(out / "loadfile.afs") == marked);
    CHECK(ReadAll(out / "Default.xbe") == kXbe);
    CHECK(!pr.calls.empty() && pr.calls.front().first == kAfs.size());
  }
}

void TestNoWriteAccess() {
  Group("a create or write failure in the target");
  {
    const fs::path row = Row("doa3isfile");
    const fs::path image = WriteImage(row, {{"loadfile.afs", kAfs}, {"Default.xbe", kXbe}});
    std::error_code ec;
    fs::create_directories(row / "t", ec);
    CHECK(WriteAll(row / "t" / "DOA3", "a file where the folder goes"));
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk);
    CHECK(r.outcome == R::kNoWriteAccess);
    CHECK(Has(r.detail, "DOA3"));
  }
  {
    const fs::path row = Row("partisfolder");
    const fs::path image = WriteImage(row, {{"loadfile.afs", kAfs}, {"Default.xbe", kXbe}});
    std::error_code ec;
    fs::create_directories(row / "t" / "DOA3" / "Default.xbe.part", ec);
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk);
    CHECK(r.outcome == R::kNoWriteAccess);
    CHECK(Has(r.detail, "Default.xbe"));
    CHECK(ReadAll(row / "t" / "DOA3" / "loadfile.afs") == kAfs);
    CHECK(!fs::exists(row / "t" / "DOA3" / "Default.xbe"));
  }
  {
    const fs::path row = Row("finalisfolder");
    const fs::path image = WriteImage(row, {{"loadfile.afs", kAfs}, {"Default.xbe", kXbe}});
    std::error_code ec;
    fs::create_directories(row / "t" / "DOA3" / "Default.xbe" / "inside", ec);
    const R r = imp::ExtractDoa3Files(image, row / "t", nullptr, nullptr, kSmallChunk);
    CHECK(r.outcome == R::kNoWriteAccess);
    CHECK(Has(r.detail, "Default.xbe"));
    CHECK(fs::is_directory(row / "t" / "DOA3" / "Default.xbe" / "inside"));
  }
}

void TestSelectiveAfsCompaction() {
  Group("selective DOA3 loadfile.afs compaction via Default.xbe path table");
  auto put32 = [](std::string& s, size_t off, uint32_t v) {
    s[off + 0] = char(v & 0xFFu);
    s[off + 1] = char((v >> 8) & 0xFFu);
    s[off + 2] = char((v >> 16) & 0xFFu);
    s[off + 3] = char((v >> 24) & 0xFFu);
  };
  auto get32 = [](const std::string& s, size_t off) -> uint32_t {
    return uint32_t(uint8_t(s[off])) | (uint32_t(uint8_t(s[off + 1])) << 8) |
           (uint32_t(uint8_t(s[off + 2])) << 16) | (uint32_t(uint8_t(s[off + 3])) << 24);
  };

  constexpr uint32_t kCount = 1174u;
  constexpr uint32_t kBase = 0x10000u;
  constexpr uint32_t kTableVa = 0x3001E0u;
  constexpr uint32_t kSecOff = 0x1000u;
  constexpr uint32_t kStrRel = kCount * 4u + 16u;
  std::string xbe(kSecOff + kStrRel + 128u, '\0');
  xbe[0] = 'X'; xbe[1] = 'B'; xbe[2] = 'E'; xbe[3] = 'H';
  put32(xbe, 0x104u, kBase);
  put32(xbe, 0x11Cu, 1u);
  put32(xbe, 0x120u, kBase + 0x200u);
  // Section 0 covering VA [kTableVa, kTableVa + kStrRel + 128)
  put32(xbe, 0x200u + 4u, kTableVa);
  put32(xbe, 0x200u + 12u, kSecOff);
  put32(xbe, 0x200u + 16u, kStrRel + 128u);
  const std::string s_stage = "stage/st01.xpr";
  const std::string s_kas_xpr = "chr/kas00.xpr";
  const std::string s_kas_cat = "chr/kas00.cat";
  const uint32_t va_stage = kTableVa + kStrRel;
  const uint32_t va_xpr = va_stage + uint32_t(s_stage.size()) + 1u;
  const uint32_t va_cat = va_xpr + uint32_t(s_kas_xpr.size()) + 1u;
  std::memcpy(xbe.data() + kSecOff + kStrRel, s_stage.data(), s_stage.size() + 1);
  std::memcpy(xbe.data() + kSecOff + (va_xpr - kTableVa), s_kas_xpr.data(), s_kas_xpr.size() + 1);
  std::memcpy(xbe.data() + kSecOff + (va_cat - kTableVa), s_kas_cat.data(), s_kas_cat.size() + 1);
  for (uint32_t i = 0; i < kCount; ++i) {
    uint32_t va = va_stage;
    if (i == 5u) va = va_xpr;
    if (i == 6u) va = va_cat;
    put32(xbe, kSecOff + i * 4u, va);
  }

  const size_t hdr_end = ((8 + (kCount + 1) * 8 + 2047) / 2048) * 2048;
  std::string afs(hdr_end, '\0');
  afs[0] = 'A'; afs[1] = 'F'; afs[2] = 'S'; afs[3] = '\0';
  put32(afs, 4, kCount);
  const std::string stage_big = Bytes(60000, 21);
  const std::string kas_xpr = Bytes(3200, 22);
  const std::string kas_cat = Bytes(1800, 23);
  auto append_entry = [&](uint32_t idx, const std::string& data) {
    const size_t off = afs.size();
    put32(afs, 8 + idx * 8, uint32_t(off));
    put32(afs, 8 + idx * 8 + 4, uint32_t(data.size()));
    afs.append(data);
    const size_t pad = ((data.size() + 2047) / 2048) * 2048 - data.size();
    afs.append(pad, '\0');
  };
  append_entry(0u, stage_big);
  append_entry(5u, kas_xpr);
  append_entry(6u, kas_cat);

  const fs::path row = Row("selective_doa3");
  const fs::path image = WriteImage(row, {{"DOA3/loadfile.afs", afs}, {"DOA3/Default.xbe", xbe}});
  Progress pr;
  const fs::path target = row / "doa3-disc";
  const R r = imp::ExtractDoa3Files(image, target, [] { return false; }, pr.Fn(), kSmallChunk);
  CHECK(r.outcome == R::kOk);
  CHECK(!pr.calls.empty() && pr.Monotonic() && pr.calls.back().first == pr.calls.back().second);
  const std::string got_afs = ReadAll(target / "DOA3" / "loadfile.afs");
  CHECK(got_afs.size() < afs.size());
  CHECK(got_afs.substr(0, 4) == std::string("AFS\0", 4));
  CHECK(get32(got_afs, 4) == kCount);
  CHECK(get32(got_afs, 8) == 0u && get32(got_afs, 12) == 0u);  // entry 0 (stage) dropped
  const uint32_t o5 = get32(got_afs, 8 + 5 * 8), s5 = get32(got_afs, 8 + 5 * 8 + 4);
  const uint32_t o6 = get32(got_afs, 8 + 6 * 8), s6 = get32(got_afs, 8 + 6 * 8 + 4);
  CHECK(s5 == kas_xpr.size() && got_afs.substr(o5, s5) == kas_xpr);
  CHECK(s6 == kas_cat.size() && got_afs.substr(o6, s6) == kas_cat);
  // the free-space check's number is what was written (0.4.46 review B3)
  CHECK(imp::Doa3ExtractBytes(image) == got_afs.size() + xbe.size());
  CHECK(pr.calls.back().second == got_afs.size() + xbe.size());
}

void TestExtractBytes() {
  Group("the bytes an extract writes");
  const fs::path row = Row("bytes");
  const std::string afs = Bytes(70000, 41), xbe = Bytes(9000, 42);  // no AFS tables: copied whole
  const fs::path image = WriteImage(row, {{"DOA3/loadfile.afs", afs}, {"DOA3/Default.xbe", xbe}});
  CHECK(imp::Doa3ExtractBytes(image) == afs.size() + xbe.size());
  CHECK(WriteAll(row / "random.iso", Bytes(100000, 30)));
  CHECK(imp::Doa3ExtractBytes(row / "random.iso") == uint64_t(0));
  CHECK(!imp::Doa3ExtractBytes(row / "none.iso"));
}

}  // namespace

int main() {
  const auto now = std::chrono::system_clock::now().time_since_epoch();
  g_data = fs::temp_directory_path() / "doa4_doa3_import_disc_test" /
           ("data-" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(now).count()));
  std::error_code ec;
  fs::create_directories(g_data, ec);
  if (ec || !fs::is_directory(g_data)) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, 1);
    return 1;
  }
  TestConstants();
  TestMixedCase();
  TestXgd1Offset();
  TestXbePlaces();
  TestWhichFolder();
  TestNotDoa3();
  TestReadErrors();
  TestCancel();
  TestKeepSameSize();
  TestSourceStamp();
  TestNoWriteAccess();
  TestSelectiveAfsCompaction();
  TestExtractBytes();
  if (g_failures == 0) {
    fs::remove_all(g_data, ec);
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("data kept in %s\n", g_data.string().c_str());
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
