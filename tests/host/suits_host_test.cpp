// Host test for src/doa4_suits.cpp: an import folder against a fake game folder and the image's
// real costume tables, read from your own image (DOA4_TEST_IMAGE, doa4_test_image.h; no game byte is in this
// repository). With the variable unset the sections that need the tables print SKIPPED (set but unreadable or failing a pin, they FAIL);
// the manifest and folder checks that fail before the tables are read run on an empty guest. Built and run by run_suits_test.bat. Optional real-archive check:
// DOA4_SUITS_GAME_DIR=<the DOA4 folder holding chrone.afs, chrtwo.afs, chrthree.afs> (read-only).
// Prints "suits: N checks run" before its verdict line: a run that ends a section early shows
// as a smaller N.

#include "../../src/doa4_suits.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "../../src/doa4_costumes.h"
#include "../../src/doa4_gamefiles.h"
#include "../../src/doa4_suits_picks.h"
#include "../../src/doa4_utf8.h"
#include "doa4_test_image.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "../../src/doa4_suits_extra.h"

static int g_failures = 0;
static int g_checks = 0;  // every CHECK that ran: a mutant that skips or ends a section shows here
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

using namespace doa4::suits;
namespace fs = std::filesystem;

// The image's costume ranges, loaded once in main; null when the image is not there (FakeGuest is then empty).
static const doa4_test::CostumeImage* g_image = nullptr;

struct FakeGuest {
  std::map<uint32_t, uint8_t> bytes;
  doa4::GuestBytes guest{[this](uint32_t a) {
                           auto it = bytes.find(a);
                           return it == bytes.end() ? uint8_t(0) : it->second;
                         },
                         [this](uint32_t a, uint8_t v) { bytes[a] = v; }};
  FakeGuest() {
    if (!g_image) return;
    Load(doa4_test::kCostumeTablesRange.address, g_image->tables);
    Load(doa4_test::kCostumeRecordsRange.address, g_image->records);
    Load(doa4_test::kCostumeFilesRange.address, g_image->files);
  }
  void Load(uint32_t start, const std::vector<uint8_t>& data) {
    for (size_t i = 0; i < data.size(); ++i) bytes[start + uint32_t(i)] = data[i];
  }
};

static void Put32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
  for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i));
}

// What the game's empty costume slots hold: sixteen 0x77 bytes (68 of the real archives' 16-byte
// entries; the 69th, chrone entry 0 = file 204, is 00 00 00 01 and zeros). Written here on its own
// so a changed constant in the module under test is a failure, not a shared mistake.
static constexpr uint8_t kFiller = 0x77;

// An AFS archive of `count` entries, every one a 16-byte placeholder (16 x kFiller) except those
// in `sizes` (whose bytes are zeros, apart from a 16-byte one, which is filled like the rest).
static std::vector<uint8_t> Archive(uint32_t count, const std::map<uint32_t, uint32_t>& sizes = {}) {
  const uint64_t first = (8 + 8ull * count + 8 + 2047) / 2048 * 2048;
  std::vector<uint64_t> offsets;
  uint64_t pos = first;
  for (uint32_t i = 0; i < count; ++i) {
    offsets.push_back(pos);
    const auto it = sizes.find(i);
    pos = (pos + (it == sizes.end() ? 16 : it->second) + 2047) / 2048 * 2048;
  }
  std::vector<uint8_t> a(size_t((pos + 48ull * count + 2047) / 2048 * 2048), 0);
  std::memcpy(a.data(), "AFS\0", 4);
  Put32(a, 4, count);
  for (uint32_t i = 0; i < count; ++i) {
    const auto it = sizes.find(i);
    const uint32_t size = it == sizes.end() ? 16 : it->second;
    Put32(a, 8 + 8 * i, uint32_t(offsets[i]));
    Put32(a, 12 + 8 * i, size);
    if (size == 16) std::memset(a.data() + offsets[i], kFiller, 16);
  }
  Put32(a, 8 + 8 * count, uint32_t(pos));
  Put32(a, 12 + 8 * count, 48 * count);
  return a;
}

static void Write(const fs::path& p, const std::vector<uint8_t>& bytes) {
  std::ofstream(p, std::ios::binary)
      .write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}
static void WriteText(const fs::path& p, const std::string& text) {
  std::ofstream(p, std::ios::binary).write(text.data(), std::streamsize(text.size()));
}
static std::vector<uint8_t> Content(int seed, size_t n) {
  std::vector<uint8_t> v(n);
  for (size_t i = 0; i < n; ++i) v[i] = uint8_t(seed * 31 + i * 7);
  return v;
}
static std::string Sha(const std::vector<uint8_t>& v) {
  return doa4::gamefiles::Sha1Hex(v.data(), v.size());
}

// A reason or label by index, or "" past the end: a mutant that loads too few or too many suits
// must fail a check, not read past a vector and end the run.
static std::string SkippedAt(const ImportStatus& s, size_t i) {
  return i < s.skipped.size() ? s.skipped[i] : std::string();
}

// 0 when `p` opens for writing (nobody holds it); else the Win32 error (ERROR_SHARING_VIOLATION
// while the loader holds the file open without write sharing).
static DWORD WriteOpenError(const fs::path& p) {
  HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return GetLastError();
  CloseHandle(h);
  return 0;
}

static std::vector<uint8_t> ReadAll(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// Overwrites byte `index` of entry `entry` of the fake archive file `p` (found through its TOC).
static void PokeEntry(const fs::path& p, uint32_t entry, size_t index, uint8_t value) {
  std::vector<uint8_t> bytes = ReadAll(p);
  const size_t toc_at = 8 + 8 * size_t(entry);
  if (toc_at + 4 > bytes.size()) return;
  const size_t at = size_t(bytes[toc_at]) | size_t(bytes[toc_at + 1]) << 8 | size_t(bytes[toc_at + 2]) << 16 |
                    size_t(bytes[toc_at + 3]) << 24;
  if (at + index >= bytes.size()) return;
  bytes[at + index] = value;
  Write(p, bytes);
}

// A folder's files by name: size and SHA-1 of the bytes. "Nothing is written" is a comparison of
// two of these, taken before and after.
static std::map<std::string, std::string> Snapshot(const fs::path& dir) {
  std::map<std::string, std::string> out;
  for (const auto& e : fs::directory_iterator(dir)) {
    if (!e.is_regular_file()) continue;
    const std::vector<uint8_t> bytes = ReadAll(e.path());
    out[doa4::Utf8(e.path().filename())] = std::to_string(bytes.size()) + " " + Sha(bytes);
  }
  return out;
}

// Whether a loaded suit's source holds exactly `want`.
static bool SourceHolds(const std::shared_ptr<const doa4::afs::Source>& source,
                        const std::vector<uint8_t>& want) {
  if (!source || source->size() != want.size()) return false;
  std::vector<uint8_t> got(want.size());
  return source->Read(0, got.data(), got.size()) && got == want;
}

using Overlays = std::map<std::string, std::shared_ptr<const doa4::afs::Overlay>>;

// Whether `entry` of the combined `archive` has exactly `want` as its bytes.
static bool EntryHolds(const Overlays& overlays, const char* archive, uint32_t entry,
                       const std::vector<uint8_t>& want) {
  const auto it = overlays.find(archive);
  if (it == overlays.end() || !it->second) return false;
  const doa4::afs::Overlay& o = *it->second;
  if (o.entry_size(entry) != want.size()) return false;
  std::vector<uint8_t> got(want.size());
  return o.Read(o.entry_offset(entry), got.data(), got.size()) && got == want;
}

struct World {
  fs::path root, game, import;
  std::map<std::string, std::vector<uint8_t>> files;
  explicit World(const std::u8string& import_name = u8"doax2_suits",
                 const std::u8string& game_name = u8"game") {
    // One folder per process and per World: two runs at once, or a test that leaks a handle, must
    // not take another test's files with them.
    static int counter = 0;
    root = fs::temp_directory_path() /
           ("doa4_suits_test_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(++counter));
    std::error_code ec;
    fs::remove_all(root, ec);
    game = root / fs::path(game_name);
    import = root / fs::path(import_name);
    fs::create_directories(game);
    fs::create_directories(import);
    Write(game / "chrone.afs", Archive(73));
    Write(game / "chrtwo.afs", Archive(128));
    Write(game / "chrthree.afs", Archive(188));
  }
  // Every status that holds a file open is destroyed before its World, so the folder must go. A
  // handle the code under test leaked keeps a file undeletable: that shows here as a failed check
  // (and not as an exception out of a destructor).
  ~World() {
    std::error_code ec;
    fs::remove_all(root, ec);
    std::error_code ec2;
    CHECK(!ec && !fs::exists(root, ec2));
  }
  std::string LineSized(const std::string& head, const std::string& name, int seed, size_t tpr_n,
                        size_t cat_n) {
    files[name + ".tpr"] = Content(seed, tpr_n);
    files[name + ".cat"] = Content(seed + 1, cat_n);
    Write(import / (name + ".tpr"), files[name + ".tpr"]);
    Write(import / (name + ".cat"), files[name + ".cat"]);
    return head + " " + name + ".tpr " + std::to_string(tpr_n) + " " + Sha(files[name + ".tpr"]) + " " +
           name + ".cat " + std::to_string(cat_n) + " " + Sha(files[name + ".cat"]) + "\n";
  }
  std::string Line(const std::string& head, const std::string& name, int seed) {
    return LineSized(head, name, seed, 5000, 700);
  }
  // Kasumi in her own m7 (chrone 65/66) and Ayane appended on chrone 71/72.
  std::string TwoSuits() {
    return "doax2-suits 1\nconverter test\n" +
           Line("suit 5 own:7 269 270 509 510 vks_ch_d 0", "ka", 1) +
           Line("suit 13 append 275 276 543 544 vay_cs_b 0", "ay", 3);
  }
};

static void TestNoFolder() {
  World w;
  FakeGuest g;
  const ImportStatus s = LoadImport(w.root / "nothing", w.game, g.guest);
  CHECK(!s.folder && s.suits.empty());
  CHECK(s.Summary() == "DOAX2 swimsuits: none imported");
  CHECK(s.path == w.root / "nothing" && s.problem.empty() && s.fingerprint.empty());
}

// The manifest's converter word is read into the status (the first-run offer compares it with the current converter).
static void TestConverterWordRead() {
  World w;
  FakeGuest g;
  std::string text = w.TwoSuits();
  const std::string from = "converter test\n";
  text.replace(text.find(from), from.size(), "converter proto-1c\n");
  WriteText(w.import / "manifest.txt", text);
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.size() == 2 && s.problem.empty());
  CHECK(s.converter == "proto-1c");
}

// A manifest that parses reports its word even when every suit in it fails a check.
static void TestConverterWordKeptWhenSuitsFail() {
  World w;
  FakeGuest g;
  std::string text = w.TwoSuits();
  const std::string from = "converter test\n";
  text.replace(text.find(from), from.size(), "converter proto-1c\n");
  WriteText(w.import / "manifest.txt", text);
  for (const char* name : {"ka.tpr", "ay.tpr"}) {
    std::vector<uint8_t> changed = w.files[name];
    changed[100] ^= 1;
    Write(w.import / name, changed);
  }
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.empty() && s.skipped.size() == 2);
  CHECK(s.converter == "proto-1c");
  CHECK(!s.fingerprint.empty());
}

// No word without a manifest that parses: no folder, a folder without a manifest, a manifest that does not parse.
static void TestConverterWordEmptyWithoutManifest() {
  World w;
  FakeGuest g;
  CHECK(LoadImport(w.import, w.game, g.guest).converter.empty());
  CHECK(LoadImport(w.root / "nothing", w.game, g.guest).converter.empty());
  WriteText(w.import / "manifest.txt", "not a manifest\n");
  const ImportStatus bad = LoadImport(w.import, w.game, g.guest);
  CHECK(!bad.problem.empty() && bad.converter.empty());
}

// A regular file where the folder should be is not an import folder.
static void TestImportIsAFile() {
  World w;
  FakeGuest g;
  WriteText(w.root / "afile", "doax2-suits 1\n");
  const ImportStatus s = LoadImport(w.root / "afile", w.game, g.guest);
  CHECK(!s.folder && s.problem.empty() && s.Summary() == "DOAX2 swimsuits: none imported");
}

static void TestNoManifest() {
  World w;
  FakeGuest g;
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.folder && s.problem == "manifest.txt is missing or unreadable");
  CHECK(s.Summary() == "DOAX2 swimsuits: none loaded (manifest.txt is missing or unreadable)");
  CHECK(s.path == w.import && s.fingerprint.empty() && s.suits.empty());
}

static void TestBadManifest() {
  World w;
  FakeGuest g;
  WriteText(w.import / "manifest.txt", "hello\n");
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.problem.rfind("manifest.txt: line 1: not a doax2-suits 1 manifest", 0) == 0);
  CHECK(s.folder && s.fingerprint.empty() && s.suits.empty() && s.skipped.empty());
}

// The read limit: a manifest of exactly kManifestLimit bytes is read (and here refused by the
// parser, with the parser's reason); one byte more is unreadable. An empty file is read too.
static void TestManifestSizeLimit() {
  World w;
  FakeGuest g;
  std::string text = "hello\n";
  text.resize(size_t(kManifestLimit), ' ');
  WriteText(w.import / "manifest.txt", text);
  {
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.problem.rfind("manifest.txt: line 1: not a doax2-suits 1 manifest", 0) == 0);
  }
  text.push_back(' ');
  WriteText(w.import / "manifest.txt", text);
  {
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.problem == "manifest.txt is missing or unreadable");
  }
  WriteText(w.import / "manifest.txt", "");
  {
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.problem == "manifest.txt: empty manifest");
  }
}

static void TestLoadsTwo() {
  World w;
  FakeGuest g;
  const std::string text = w.TwoSuits();
  WriteText(w.import / "manifest.txt", text);
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.problem.empty() && s.skipped.empty());
  CHECK(s.suits.size() == 2);
  CHECK(s.Summary() == "DOAX2 swimsuits: 2 loaded");
  CHECK(s.fingerprint == Sha(std::vector<uint8_t>(text.begin(), text.end())));  // already canonical
  CHECK(SuitsOf(s).size() == 2 && SuitsOf(s)[1].design == "vay_cs_b");
  CHECK(s.folder && s.path == w.import);
  // Manifest order, and each suit holds its own two files (different sizes and contents, so a
  // swapped tpr/cat or a swapped suit shows).
  CHECK(SuitsOf(s).size() == 2 && SuitsOf(s)[0].design == "vks_ch_d");
  CHECK(s.suits.size() == 2 && SourceHolds(s.suits[0].tpr, w.files["ka.tpr"]) &&
        SourceHolds(s.suits[0].cat, w.files["ka.cat"]) && SourceHolds(s.suits[1].tpr, w.files["ay.tpr"]) &&
        SourceHolds(s.suits[1].cat, w.files["ay.cat"]));
}

// Moves every loose suit file of `folder` into suits.pack + suits.idx, as an import writes them.
static void PackFolder(const fs::path& folder) {
  doa4::suits::SuitPackWriter pack;
  std::string why;
  CHECK(pack.Create(folder, &why));
  std::vector<fs::path> loose;
  for (const auto& e : fs::directory_iterator(folder)) {
    const std::string ext = doa4::Utf8(e.path().extension());
    if (ext == ".tpr" || ext == ".cat") loose.push_back(e.path());
  }
  CHECK(!loose.empty());
  for (const fs::path& p : loose) {
    const std::vector<uint8_t> b = ReadAll(p);
    CHECK(pack.Add(doa4::Utf8(p.filename()), b.data(), b.size(), &why));
    fs::remove(p);
  }
  CHECK(pack.Close(&why));
  Write(folder / "suits.idx", pack.Index());
}

// The same import with its files in a pack loads the same suits, the same bytes and the same fingerprint (what an online
// session compares), and says so when the pack or its index is not usable.
static void TestLoadsPacked() {
  World w;
  FakeGuest g;
  const std::string text = w.TwoSuits();
  WriteText(w.import / "manifest.txt", text);
  PackFolder(w.import);
  CHECK(!fs::exists(w.import / "ka.tpr") && fs::exists(w.import / "suits.pack"));
  {
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.problem.empty() && s.skipped.empty() && s.suits.size() == 2);
    CHECK(s.fingerprint == Sha(std::vector<uint8_t>(text.begin(), text.end())));
    CHECK(s.suits.size() == 2 && SourceHolds(s.suits[0].tpr, w.files["ka.tpr"]) &&
          SourceHolds(s.suits[0].cat, w.files["ka.cat"]) && SourceHolds(s.suits[1].tpr, w.files["ay.tpr"]) &&
          SourceHolds(s.suits[1].cat, w.files["ay.cat"]));
    CHECK(WriteOpenError(w.import / "suits.pack") == ERROR_SHARING_VIOLATION);  // held, as loose files are
  }
  CHECK(WriteOpenError(w.import / "suits.pack") == 0);
  const std::vector<uint8_t> index = ReadAll(w.import / "suits.idx"), pack = ReadAll(w.import / "suits.pack");
  {
    std::vector<uint8_t> b = pack;  // a changed byte costs the suits that hold it, and only them
    b[0] ^= 1;
    Write(w.import / "suits.pack", b);
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.suits.size() == 1 && s.skipped.size() == 1 && SkippedAt(s, 0).find("does not match its checksum") != std::string::npos);
    Write(w.import / "suits.pack", pack);
  }
  {
    std::vector<uint8_t> b = index;
    b[20] ^= 1;
    Write(w.import / "suits.idx", b);
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.suits.empty() && s.problem == "suits.idx is damaged (its checksum)");
    Write(w.import / "suits.idx", index);
  }
  fs::remove(w.import / "suits.pack");
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.empty() && s.problem == "suits.pack is missing or in use");
}

// The fingerprint is the SHA-1 of the CANONICAL text (spec: it keys the saved state), so the same
// manifest with a BOM, CRLF line ends, comments and blank lines has the same fingerprint, and it
// is not the SHA-1 of the file's bytes.
static void TestFingerprintIsCanonical() {
  World w;
  FakeGuest g;
  const std::string canonical = w.TwoSuits();
  std::string raw = "\xEF\xBB\xBF# written by hand\r\n\r\n";
  for (char c : canonical) {
    if (c == '\n') raw += '\r';
    raw += c;
  }
  raw += "# trailing comment\r\n";
  WriteText(w.import / "manifest.txt", raw);
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.size() == 2);
  CHECK(s.fingerprint == Sha(std::vector<uint8_t>(canonical.begin(), canonical.end())));
  CHECK(s.fingerprint != Sha(std::vector<uint8_t>(raw.begin(), raw.end())));
}

// Known-answer SHA-1 vectors (FIPS 180: "abc" and the 56-byte message), and three sizes around
// the 1 MiB read chunk with SHA-1s computed by Python's hashlib, so the loader's chunked hashing
// is checked against values that did not come from the code under test.
static void TestKnownChecksums() {
  World w;
  FakeGuest g;
  const std::string abc = "abc";
  const std::string longer = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
  WriteText(w.import / "k.tpr", abc);
  WriteText(w.import / "k.cat", longer);
  WriteText(w.import / "manifest.txt",
            "doax2-suits 1\nconverter test\n"
            "suit 5 own:7 269 270 509 510 vks_ch_d 0 k.tpr 3 a9993e364706816aba3e25717850c26c9cd0d89d "
            "k.cat 56 84983e441c3bd26ebaae4aa1f95129e5e54670f1\n");
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.size() == 1 && s.skipped.empty());
}

static void TestBigFiles() {
  struct Big {
    int seed;
    size_t n;
    const char* sha1;
  };
  const Big bigs[] = {{4, 1048576, "6f0b81475fb660da5c2dd138f031681028499ce5"},    // exactly one chunk
                      {6, 1048577, "270c4118f45caca6a2d9c4ebf7233f9b7ee73bb4"},    // one chunk and a byte
                      {2, 2097169, "deaec3d6c8552e642584ce50fcb18e2071e2020c"}};  // two chunks and 17 bytes
  for (const Big& b : bigs) {
    World w;
    FakeGuest g;
    w.files["big.tpr"] = Content(b.seed, b.n);
    w.files["big.cat"] = Content(b.seed + 1, 700);
    Write(w.import / "big.tpr", w.files["big.tpr"]);
    Write(w.import / "big.cat", w.files["big.cat"]);
    WriteText(w.import / "manifest.txt",
              "doax2-suits 1\nconverter test\nsuit 5 own:7 269 270 509 510 vks_ch_d 0 big.tpr " +
                  std::to_string(b.n) + " " + b.sha1 + " big.cat 700 " + Sha(w.files["big.cat"]) + "\n");
    {
      const ImportStatus s = LoadImport(w.import, w.game, g.guest);
      CHECK(s.suits.size() == 1 && s.skipped.empty());
      CHECK(s.suits.size() == 1 && SourceHolds(s.suits[0].tpr, w.files["big.tpr"]));
    }
    std::vector<uint8_t> changed = w.files["big.tpr"];
    changed.back() ^= 1;  // the very last byte: only a hash over every chunk sees it
    Write(w.import / "big.tpr", changed);
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.suits.empty() && s.skipped.size() == 1 &&
          SkippedAt(s, 0) == "vks_ch_d c0: big.tpr does not match its checksum");
  }
}

static void TestChecksumMismatch() {
  World w;
  FakeGuest g;
  const std::string text = w.TwoSuits();
  WriteText(w.import / "manifest.txt", text);
  std::vector<uint8_t> changed = w.files["ay.tpr"];
  changed[100] ^= 1;
  Write(w.import / "ay.tpr", changed);
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.size() == 1 && s.suits[0].suit.design == "vks_ch_d");
  CHECK(s.skipped.size() == 1 && s.skipped[0] == "vay_cs_b c0: ay.tpr does not match its checksum");
  CHECK(s.Summary() == "DOAX2 swimsuits: 1 loaded, 1 skipped");
  // The fingerprint is of the manifest, not of what loaded.
  CHECK(s.fingerprint == Sha(std::vector<uint8_t>(text.begin(), text.end())));
  CHECK(WriteOpenError(w.import / "ay.tpr") == 0);  // a suit left out holds nothing open
}

// Every way a file can be wrong is its own reason, and the .tpr is looked at before the .cat.
static void TestFileReasons() {
  World w;
  FakeGuest g;
  const std::string text = w.TwoSuits();
  WriteText(w.import / "manifest.txt", text);
  {  // a bit flipped in the .cat only
    std::vector<uint8_t> changed = w.files["ay.cat"];
    changed[10] ^= 1;
    Write(w.import / "ay.cat", changed);
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.suits.size() == 1 && s.skipped.size() == 1 &&
          SkippedAt(s, 0) == "vay_cs_b c0: ay.cat does not match its checksum");
    Write(w.import / "ay.cat", w.files["ay.cat"]);
  }
  {  // control: the restored files load again
    const ImportStatus again = LoadImport(w.import, w.game, g.guest);
    CHECK(again.suits.size() == 2 && again.skipped.empty());
  }
  {  // longer than the manifest says (the other direction from 4999)
    Write(w.import / "ay.tpr", Content(9, 5001));
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.suits.size() == 1 && s.skipped.size() == 1 &&
          SkippedAt(s, 0) == "vay_cs_b c0: ay.tpr is 5001 bytes, the manifest says 5000");
    Write(w.import / "ay.tpr", w.files["ay.tpr"]);
  }
  {  // the .cat the wrong size too (shorter)
    Write(w.import / "ay.cat", Content(9, 699));
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.suits.size() == 1 && s.skipped.size() == 1 &&
          SkippedAt(s, 0) == "vay_cs_b c0: ay.cat is 699 bytes, the manifest says 700");
    Write(w.import / "ay.cat", w.files["ay.cat"]);
  }
  {  // both files bad: the .tpr is named, and only it
    Write(w.import / "ka.tpr", Content(9, 4999));
    fs::remove(w.import / "ka.cat");
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.suits.size() == 1 && s.skipped.size() == 1 &&
          SkippedAt(s, 0) == "vks_ch_d c0: ka.tpr is 4999 bytes, the manifest says 5000");
  }
}

static void TestMissingAndWrongSize() {
  World w;
  FakeGuest g;
  WriteText(w.import / "manifest.txt", w.TwoSuits());
  fs::remove(w.import / "ka.cat");
  Write(w.import / "ay.tpr", Content(9, 4999));
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.empty() && s.skipped.size() == 2);
  CHECK(SkippedAt(s, 0) == "vks_ch_d c0: ka.cat is missing or in use");
  CHECK(SkippedAt(s, 1) == "vay_cs_b c0: ay.tpr is 4999 bytes, the manifest says 5000");
  CHECK(s.Summary() == "DOAX2 swimsuits: 0 loaded, 2 skipped");
  // ka.tpr was opened and checked before ka.cat turned out to be missing: it is let go.
  CHECK(WriteOpenError(w.import / "ka.tpr") == 0);
}

// A file another program holds open for writing cannot be read safely: the suit is left out.
static void TestFileInUse() {
  World w;
  FakeGuest g;
  WriteText(w.import / "manifest.txt", w.TwoSuits());
  HANDLE h = CreateFileW((w.import / "ay.tpr").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         nullptr, OPEN_EXISTING, 0, nullptr);
  CHECK(h != INVALID_HANDLE_VALUE);
  {
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.suits.size() == 1 && s.skipped.size() == 1 &&
          SkippedAt(s, 0) == "vay_cs_b c0: ay.tpr is missing or in use");
  }
  if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
}

static void TestNotAPlaceholder() {
  World w;
  FakeGuest g;
  Write(w.game / "chrone.afs", Archive(73, {{66, 100}}));
  WriteText(w.import / "manifest.txt", w.TwoSuits());
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.size() == 1 && s.suits[0].suit.design == "vay_cs_b");
  CHECK(s.skipped.size() == 1 &&
        SkippedAt(s, 0) ==
            "vks_ch_d c0: file 270 (entry 66 of chrone.afs) is not an empty costume slot (100 bytes)");
  // The suit after a refused one holds its own files.
  CHECK(s.suits.size() == 1 && SourceHolds(s.suits[0].tpr, w.files["ay.tpr"]) && SourceHolds(s.suits[0].cat, w.files["ay.cat"]));
}

// The placeholder rule is "exactly 16 bytes", on BOTH files of the pair, and the first bad file
// is the one named.
static void TestPlaceholderEdges() {
  const auto Run = [](const std::map<uint32_t, uint32_t>& sizes, size_t* loaded, std::string* reason) {
    World w;
    FakeGuest g;
    Write(w.game / "chrone.afs", Archive(73, sizes));
    WriteText(w.import / "manifest.txt", w.TwoSuits());
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    *loaded = s.suits.size();
    *reason = s.skipped.size() == 1 ? s.skipped[0] : "<" + std::to_string(s.skipped.size()) + " skipped>";
  };
  size_t loaded = 0;
  std::string reason;
  Run({{65, 5000}}, &loaded, &reason);  // the .tpr slot of Kasumi's pair (the brief's case is the .cat)
  CHECK(loaded == 1 && reason == "vks_ch_d c0: file 269 (entry 65 of chrone.afs) is not an empty costume slot (5000 bytes)");
  Run({{66, 15}}, &loaded, &reason);  // one byte under
  CHECK(loaded == 1 && reason == "vks_ch_d c0: file 270 (entry 66 of chrone.afs) is not an empty costume slot (15 bytes)");
  Run({{66, 17}}, &loaded, &reason);  // one byte over
  CHECK(loaded == 1 && reason == "vks_ch_d c0: file 270 (entry 66 of chrone.afs) is not an empty costume slot (17 bytes)");
  Run({{65, 17}, {66, 17}}, &loaded, &reason);  // both bad: the first is named
  CHECK(loaded == 1 && reason == "vks_ch_d c0: file 269 (entry 65 of chrone.afs) is not an empty costume slot (17 bytes)");
  Run({{71, 100}}, &loaded, &reason);  // the second suit's slot: the first still loads
  CHECK(loaded == 1 && reason == "vay_cs_b c0: file 275 (entry 71 of chrone.afs) is not an empty costume slot (100 bytes)");
  Run({}, &loaded, &reason);  // control: all 16 bytes loads both
  CHECK(loaded == 2 && reason == "<0 skipped>");
}

// A file number whose entry is past the end of the archive the game has.
static void TestEntryBeyondArchive() {
  const auto Run = [](uint32_t count, std::string* reason) {
    World w;
    FakeGuest g;
    Write(w.game / "chrone.afs", Archive(count));
    WriteText(w.import / "manifest.txt", w.TwoSuits());
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    *reason = s.skipped.empty() ? std::string("<none skipped>") : s.skipped[0];
  };
  std::string reason;
  Run(65, &reason);  // entry 65 == the count: the first file is already outside
  CHECK(reason == "vks_ch_d c0: file 269 is entry 65 of chrone.afs, which has 65");
  Run(66, &reason);  // the .tpr (65) is inside, the .cat (66) is the first one outside
  CHECK(reason == "vks_ch_d c0: file 270 is entry 66 of chrone.afs, which has 66");
  Run(67, &reason);  // both inside: Kasumi loads; Ayane's pair (71/72) is outside
  CHECK(reason == "vay_cs_b c0: file 275 is entry 71 of chrone.afs, which has 67");
}

static void TestArchiveMissing() {
  World w;
  FakeGuest g;
  fs::remove(w.game / "chrtwo.afs");
  const std::string text = "doax2-suits 1\nconverter test\n" +
                           w.Line("suit 15 append 355 356 545 546 vls_cs_h 0", "li", 5);
  WriteText(w.import / "manifest.txt", text);
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.empty() && s.skipped.size() == 1 &&
        SkippedAt(s, 0) == "vls_cs_h c0: chrtwo.afs is missing or not an AFS archive");
  // Present but not an archive: garbage, and too small to hold a header.
  Write(w.game / "chrtwo.afs", Content(3, 100));
  const ImportStatus garbage = LoadImport(w.import, w.game, g.guest);
  CHECK(garbage.suits.empty() && garbage.skipped.size() == 1 &&
        SkippedAt(garbage, 0) == "vls_cs_h c0: chrtwo.afs is missing or not an AFS archive");
  Write(w.game / "chrtwo.afs", Content(3, 10));
  const ImportStatus tiny = LoadImport(w.import, w.game, g.guest);
  CHECK(tiny.suits.empty() && tiny.skipped.size() == 1 &&
        SkippedAt(tiny, 0) == "vls_cs_h c0: chrtwo.afs is missing or not an AFS archive");
  // Control: a good archive in its place loads the suit.
  Write(w.game / "chrtwo.afs", Archive(128));
  const ImportStatus good = LoadImport(w.import, w.game, g.guest);
  CHECK(good.suits.size() == 1 && good.skipped.empty());
}

static void TestTableReasonPropagates() {
  World w;
  FakeGuest g;
  const std::string text = "doax2-suits 1\nconverter test\n" +
                           w.Line("suit 5 own:7 271 272 509 510 vks_cs_a 0", "kw", 7);
  WriteText(w.import / "manifest.txt", text);
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.skipped.size() == 1 &&
        SkippedAt(s, 0) == "vks_cs_a c0: model record m7 holds files 269/270, not the suit's 271/272");
}

// The game's tables are asked first: a suit they refuse is refused for that reason even when its
// slots are not empty and its files are gone, and nothing about its files is looked at.
static void TestTableReasonComesFirst() {
  World w;
  FakeGuest g;
  Write(w.game / "chrone.afs", Archive(73, {{67, 100}, {68, 100}}));
  const std::string text = "doax2-suits 1\nconverter test\n" +
                           w.Line("suit 5 own:7 271 272 509 510 vks_cs_a 0", "kw", 7);
  WriteText(w.import / "manifest.txt", text);
  fs::remove(w.import / "kw.tpr");
  fs::remove(w.import / "kw.cat");
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.empty() && s.skipped.size() == 1 &&
        SkippedAt(s, 0) == "vks_cs_a c0: model record m7 holds files 269/270, not the suit's 271/272");
  // The same suit with its table right (own:7 is 269/270) and the slots not empty is refused for
  // the slots, and files that are gone do not change that (slots are looked at before files).
  Write(w.game / "chrone.afs", Archive(73, {{65, 100}}));
  const std::string fixed = "doax2-suits 1\nconverter test\n"
                            "suit 5 own:7 269 270 509 510 vks_cs_a 0 kw.tpr 5000 " +
                            Sha(w.files["kw.tpr"]) + " kw.cat 700 " + Sha(w.files["kw.cat"]) + "\n";
  WriteText(w.import / "manifest.txt", fixed);
  const ImportStatus t = LoadImport(w.import, w.game, g.guest);
  CHECK(t.suits.empty() && t.skipped.size() == 1 &&
        SkippedAt(t, 0) == "vks_cs_a c0: file 269 (entry 65 of chrone.afs) is not an empty costume slot (100 bytes)");
}

static void TestUnicodeFolder() {
  // UTF-8 bytes in hex escapes, split so a hex escape ends where the next letter starts:
  // "Donn" e-acute "es_" and two CJK characters.
  World w(u8"Donn\xC3\xA9" u8"es_\xE6\x97\xA5\xE6\x9C\xAC");
  FakeGuest g;
  WriteText(w.import / "manifest.txt", w.TwoSuits());
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.size() == 2);
}

// The game folder can be somewhere with such a name too.
static void TestUnicodeGameFolder() {
  World w(u8"doax2_suits", u8"G\xC3\xA4" u8"me_\xE6\x97\xA5\xE6\x9C\xAC");
  FakeGuest g;
  WriteText(w.import / "manifest.txt", w.TwoSuits());
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.size() == 2 && s.skipped.empty());
  std::string error;
  const auto overlays = BuildOverlays(s, w.game, g.guest, &error);
  CHECK(error.empty() && overlays.size() == 1 && EntryHolds(overlays, "chrone.afs", 65, w.files["ka.tpr"]));
}

static void TestBuildOverlays() {
  World w;
  FakeGuest g;
  WriteText(w.import / "manifest.txt", w.TwoSuits());
  const auto game_before = Snapshot(w.game);
  const auto import_before = Snapshot(w.import);
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  std::string error;
  const auto overlays = BuildOverlays(s, w.game, g.guest, &error);
  CHECK(error.empty() && overlays.size() == 1 && overlays.count("chrone.afs"));
  if (!overlays.count("chrone.afs")) return;
  const doa4::afs::Overlay& o = *overlays.at("chrone.afs");
  CHECK(o.entry_size(65) == 5000 && o.entry_size(66) == 700 && o.entry_size(71) == 5000);
  std::vector<uint8_t> got(5000);
  CHECK(o.Read(o.entry_offset(65), got.data(), got.size()) && got == w.files["ka.tpr"]);
  CHECK(o.Read(o.entry_offset(71), got.data(), got.size()) && got == w.files["ay.tpr"]);
  CHECK(o.entry_offset(66) % 2048 == 0 && o.entry_offset(72) % 2048 == 0);
  // All four replaced entries, byte for byte, and an entry nobody replaced still its 16 bytes.
  CHECK(EntryHolds(overlays, "chrone.afs", 66, w.files["ka.cat"]));
  CHECK(EntryHolds(overlays, "chrone.afs", 72, w.files["ay.cat"]));
  CHECK(o.entry_size(64) == 16 && o.entry_size(67) == 16 && o.entry_size(72) == 700);
  const auto labels = EntryLabels(s, g.guest);
  const auto ArchiveLabels = [&](const char* name) {
    const auto it = labels.find(name);
    return it == labels.end() ? std::map<uint32_t, std::string>() : it->second;
  };
  const auto LabelAt = [&](const char* name, uint32_t entry) {
    const auto m = ArchiveLabels(name);
    const auto it = m.find(entry);
    return it == m.end() ? std::string("<none>") : it->second;
  };
  CHECK(LabelAt("chrone.afs", 65) == "vks_ch_d c0 (tpr)");
  CHECK(LabelAt("chrone.afs", 72) == "vay_cs_b c0 (cat)");
  // The whole map: no other archive, no other entry.
  const std::map<std::string, std::map<uint32_t, std::string>> want = {
      {"chrone.afs",
       {{65, "vks_ch_d c0 (tpr)"}, {66, "vks_ch_d c0 (cat)"}, {71, "vay_cs_b c0 (tpr)"}, {72, "vay_cs_b c0 (cat)"}}}};
  CHECK(labels == want);
  // Spec 3.1 / 3.2: nothing is written to the game folder, and the import folder is only read.
  CHECK(!game_before.empty() && Snapshot(w.game) == game_before);
  CHECK(!import_before.empty() && Snapshot(w.import) == import_before);
}

// Suits in all three archives, and a pair that straddles two: the combined archives are grouped
// by the archive each FILE is in, one overlay each, every replaced entry right.
static void TestThreeArchives() {
  World w;
  FakeGuest g;
  const std::string text = "doax2-suits 1\nconverter test\n" +
                           w.Line("suit 5 own:7 269 270 509 510 vks_ch_d 0", "ka", 1) +    // chrone 65/66
                           w.Line("suit 15 append 355 356 545 546 vls_cs_h 0", "li", 3) +   // chrtwo 78/79
                           w.Line("suit 13 append 547 548 543 544 vay_cs_c 0", "ax", 5) +   // chrthree 142/143
                           w.Line("suit 1 append 276 277 - - vxx_cs_a 0", "xa", 7);          // chrone 72 + chrtwo 0
  WriteText(w.import / "manifest.txt", text);
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.size() == 4 && s.skipped.empty());
  {  // the overlays hold the game's archives open, so they go before an archive is removed
    std::string error;
    const auto overlays = BuildOverlays(s, w.game, g.guest, &error);
    CHECK(error.empty() && overlays.size() == 3);
    CHECK(EntryHolds(overlays, "chrone.afs", 65, w.files["ka.tpr"]));
    CHECK(EntryHolds(overlays, "chrone.afs", 66, w.files["ka.cat"]));
    CHECK(EntryHolds(overlays, "chrone.afs", 72, w.files["xa.tpr"]));
    CHECK(EntryHolds(overlays, "chrtwo.afs", 0, w.files["xa.cat"]));
    CHECK(EntryHolds(overlays, "chrtwo.afs", 78, w.files["li.tpr"]));
    CHECK(EntryHolds(overlays, "chrtwo.afs", 79, w.files["li.cat"]));
    CHECK(EntryHolds(overlays, "chrthree.afs", 142, w.files["ax.tpr"]));
    CHECK(EntryHolds(overlays, "chrthree.afs", 143, w.files["ax.cat"]));
  }
  const std::map<std::string, std::map<uint32_t, std::string>> want = {
      {"chrone.afs", {{65, "vks_ch_d c0 (tpr)"}, {66, "vks_ch_d c0 (cat)"}, {72, "vxx_cs_a c0 (tpr)"}}},
      {"chrtwo.afs", {{0, "vxx_cs_a c0 (cat)"}, {78, "vls_cs_h c0 (tpr)"}, {79, "vls_cs_h c0 (cat)"}}},
      {"chrthree.afs", {{142, "vay_cs_c c0 (tpr)"}, {143, "vay_cs_c c0 (cat)"}}}};
  CHECK(EntryLabels(s, g.guest) == want);
  // SuitsOf keeps the manifest order of all four.
  const std::vector<Suit> suits = SuitsOf(s);
  CHECK(suits.size() == 4 && suits[0].design == "vks_ch_d" && suits[1].design == "vls_cs_h" &&
        suits[2].design == "vay_cs_c" && suits[3].design == "vxx_cs_a");

  // One archive that cannot be opened ends the whole build: no partial map.
  std::error_code ec;
  fs::remove(w.game / "chrtwo.afs", ec);
  CHECK(!ec);
  std::string error2;
  const auto none = BuildOverlays(s, w.game, g.guest, &error2);
  CHECK(none.empty() && error2 == "cannot open chrtwo.afs in the game folder");
}

static void TestBuildOverlaysEdges() {
  World w;
  FakeGuest g;
  WriteText(w.import / "manifest.txt", w.TwoSuits());
  {  // nothing loaded: nothing to build, nothing wrong
    ImportStatus empty;
    std::string error;
    const auto overlays = BuildOverlays(empty, w.game, g.guest, &error);
    CHECK(overlays.empty() && error.empty());
    CHECK(EntryLabels(empty, g.guest).empty() && SuitsOf(empty).empty());
  }
  {  // the game's archive is not an archive: the reason names the file and what is wrong with it
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.suits.size() == 2);
    Write(w.game / "chrone.afs", Content(3, 100));
    std::string error;
    const auto overlays = BuildOverlays(s, w.game, g.guest, &error);
    CHECK(overlays.empty() && error == "chrone.afs: not an AFS archive");
    fs::remove(w.game / "chrone.afs");
    std::string error2;
    const auto gone = BuildOverlays(s, w.game, g.guest, &error2);
    CHECK(gone.empty() && error2 == "cannot open chrone.afs in the game folder");
  }
  {  // a loaded suit whose files the table does not place in a character archive (the tables
     // cannot change under LoadImport, so this is built by hand): either of the two files
    std::string error;
    ImportStatus hand;
    LoadedSuit l;
    l.suit.design = "vks_ch_d";
    l.suit.body_tpr = 0;  // the image's file 0 is not in chrone/chrtwo/chrthree
    l.suit.body_cat = 269;
    hand.suits.push_back(l);
    CHECK(!doa4::costumes::FileLocation(g.guest, 0).has_value());
    auto overlays = BuildOverlays(hand, w.game, g.guest, &error);
    CHECK(overlays.empty() && error == "vks_ch_d c0: its files are not character archive files");
    hand.suits[0].suit.body_tpr = 269;
    hand.suits[0].suit.body_cat = 0;
    error.clear();
    overlays = BuildOverlays(hand, w.game, g.guest, &error);
    CHECK(overlays.empty() && error == "vks_ch_d c0: its files are not character archive files");
  }
}

// ---- Task 5 (colour costumes): BuildOverlays' `extra` entries ----

static uint32_t Get32(const std::vector<uint8_t>& b, size_t at) {
  if (at + 4 > b.size()) return 0;
  return uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16 | uint32_t(b[at + 3]) << 24;
}

// An archive in which every entry holds bytes of its own (entry i: Content(900 + i, its size)), so an entry served from
// another place reads as other bytes; sizes as `sizes`, 16 elsewhere. Entry 0 starts after the TOC rounded up to 2048:
// for 700 entries 0x1800, as the game's avt.afs (the colour test's real-folder tier reads that off the game's file).
static std::vector<uint8_t> DistinctArchive(uint32_t count, const std::map<uint32_t, uint32_t>& sizes) {
  std::vector<uint8_t> a = Archive(count, sizes);
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t at = Get32(a, 8 + 8 * i), size = Get32(a, 12 + 8 * i);
    const std::vector<uint8_t> c = Content(int(900 + i), size);
    if (size_t(at) + size <= a.size()) std::memcpy(a.data() + at, c.data(), size);
  }
  return a;
}

// Entry `i` of an archive held in memory, through its TOC (empty when the TOC does not place it).
static std::vector<uint8_t> EntryOf(const std::vector<uint8_t>& archive, uint32_t i) {
  const uint32_t at = Get32(archive, 8 + 8 * size_t(i)), size = Get32(archive, 12 + 8 * size_t(i));
  if (size_t(at) + size > archive.size()) return {};
  return std::vector<uint8_t>(archive.begin() + at, archive.begin() + at + size);
}

static std::shared_ptr<const doa4::afs::Source> Bytes(std::vector<uint8_t> v);  // defined with the marks' fixtures

// An archive with only extra entries gets an overlay; the extras are real files, so the suits' empty-slot check is not
// made on them (both entries are 26,624 bytes, as avt.afs's creature placeholders). Amendment 2: an avt-shaped archive
// (700 entries, entry 0 at 0x1800) keeps entry 0's offset, and every entry nobody replaced keeps its bytes.
static void TestBuildOverlaysExtraOnly() {
  World w;
  FakeGuest g;  // no suits: nothing reads the tables, so this runs with or without the image
  const std::vector<uint8_t> avt = DistinctArchive(700, {{373, 26624}, {374, 26624}});
  Write(w.game / "avt.afs", avt);
  CHECK(Get32(avt, 4) == 700 && Get32(avt, 8) == 0x1800);  // precondition: avt.afs's shape
  CHECK(EntryOf(avt, 373).size() == 26624);                // precondition: not an empty slot
  const std::vector<uint8_t> red = Content(41, 70001), blue = Content(43, 3001);
  const auto game_before = Snapshot(w.game);
  const ImportStatus none;
  {
    std::string error;
    const auto overlays =
        BuildOverlays(none, w.game, g.guest, &error, {{"avt.afs", {{373, Bytes(red)}, {374, Bytes(blue)}}}});
    CHECK(error.empty() && overlays.size() == 1 && overlays.count("avt.afs") == 1);
    CHECK(EntryHolds(overlays, "avt.afs", 373, red));
    CHECK(EntryHolds(overlays, "avt.afs", 374, blue));
    if (overlays.count("avt.afs")) {
      const doa4::afs::Overlay& o = *overlays.at("avt.afs");
      CHECK(o.original_size() == avt.size());
      CHECK(o.entry_offset(0) == 0x1800);
      // The combined archive's own TOC (what the game reads): the count, entry 0 at 0x1800, every word the layout's.
      std::vector<uint8_t> head(8 + 8 * 700 + 8);
      CHECK(o.Read(0, head.data(), head.size()));
      CHECK(Get32(head, 4) == 700 && Get32(head, 8) == 0x1800);
      size_t compared = 0, differ = 0, toc_wrong = 0;
      for (uint32_t i = 0; i < 700; ++i) {
        if (Get32(head, 8 + 8 * size_t(i)) != o.entry_offset(i) || Get32(head, 12 + 8 * size_t(i)) != o.entry_size(i)) {
          ++toc_wrong;
        }
        if (i == 373 || i == 374) continue;
        ++compared;
        if (!EntryHolds(overlays, "avt.afs", i, EntryOf(avt, i))) ++differ;
      }
      CHECK(compared == 698 && differ == 0 && toc_wrong == 0);
      // Entries before the first replaced one are where the game's file has them.
      size_t moved = 0;
      for (uint32_t i = 0; i < 373; ++i) moved += o.entry_offset(i) == Get32(avt, 8 + 8 * size_t(i)) ? 0 : 1;
      CHECK(moved == 0);
    }
  }
  // Nothing to build: no extra entries and no suits (an archive named with an empty list included) is no overlay and no
  // error.
  {
    std::string error;
    CHECK(BuildOverlays(none, w.game, g.guest, &error, {}).empty() && error.empty());
    CHECK(BuildOverlays(none, w.game, g.guest, &error, {{"avt.afs", {}}}).empty() && error.empty());
  }
  // An archive the game folder does not have, and an entry past the archive's end: no overlays, the reason.
  {
    std::string error;
    CHECK(BuildOverlays(none, w.game, g.guest, &error, {{"nothere.afs", {{0, Bytes(red)}}}}).empty());
    CHECK(error == "cannot open nothere.afs in the game folder");
    error.clear();
    CHECK(BuildOverlays(none, w.game, g.guest, &error, {{"avt.afs", {{700, Bytes(red)}}}}).empty());
    CHECK(error == "avt.afs: replacement for entry 700 of 700");
  }
  CHECK(!game_before.empty() && Snapshot(w.game) == game_before);  // the game folder is only read
}

// Suits and extras together: ONE overlay per archive holding both (an extra in the suits' own archive), an archive with
// only extras beside it, and the suits keep their own empty-slot recheck when extras are there.
static void TestBuildOverlaysExtraAndSuits() {
  World w;
  FakeGuest g;
  WriteText(w.import / "manifest.txt", w.TwoSuits());
  Write(w.game / "avt.afs", DistinctArchive(700, {{373, 26624}}));
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.size() == 2 && s.skipped.empty());
  const std::vector<uint8_t> x = Content(51, 4321), y = Content(53, 26629);
  const std::map<std::string, std::vector<doa4::afs::Replacement>> extra = {{"chrone.afs", {{10, Bytes(x)}}},
                                                                            {"avt.afs", {{373, Bytes(y)}}}};
  {
    std::string error;
    const auto overlays = BuildOverlays(s, w.game, g.guest, &error, extra);
    CHECK(error.empty() && overlays.size() == 2 && overlays.count("chrone.afs") == 1 && overlays.count("avt.afs") == 1);
    CHECK(EntryHolds(overlays, "chrone.afs", 65, w.files["ka.tpr"]) && EntryHolds(overlays, "chrone.afs", 66, w.files["ka.cat"]));
    CHECK(EntryHolds(overlays, "chrone.afs", 71, w.files["ay.tpr"]) && EntryHolds(overlays, "chrone.afs", 72, w.files["ay.cat"]));
    CHECK(EntryHolds(overlays, "chrone.afs", 10, x));
    CHECK(EntryHolds(overlays, "avt.afs", 373, y));
    if (overlays.count("chrone.afs")) {
      const doa4::afs::Overlay& o = *overlays.at("chrone.afs");
      CHECK(o.entry_size(9) == 16 && o.entry_size(11) == 16 && o.entry_size(64) == 16);
    }
    // Without the extras (the default argument: every caller before the colour costumes): the suits' overlay alone.
    std::string error2;
    const auto plain = BuildOverlays(s, w.game, g.guest, &error2);
    CHECK(error2.empty() && plain.size() == 1 && plain.count("chrone.afs") == 1);
    if (plain.count("chrone.afs")) CHECK(plain.at("chrone.afs")->entry_size(10) == 16);
  }
  // A suit's entry that stopped being an empty slot fails the whole build, extras or not (the overlays above are gone, so
  // the archive can be written).
  PokeEntry(w.game / "chrone.afs", 71, 0, 0x00);
  std::string error;
  const auto changed = BuildOverlays(s, w.game, g.guest, &error, extra);
  CHECK(changed.empty() && error == "chrone.afs changed since the import was checked (entry 71)");
}

// An entry named by both a suit and an extra: no overlays, and the error names the suit and says "another start-up
// replacement" (the extras are the colour costumes' avt.afs entries and the extras copies' chrtwo.afs entries; cannot
// happen with the compiled tables: no suit may be in avt.afs, and the copies replace retail costumes, never a slot).
static void TestBuildOverlaysExtraCollides() {
  World w;
  FakeGuest g;
  WriteText(w.import / "manifest.txt", w.TwoSuits());
  Write(w.game / "avt.afs", DistinctArchive(700, {{373, 26624}}));
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.size() == 2 && s.skipped.empty());
  const auto x = Bytes(Content(61, 999));
  std::string error;
  auto overlays = BuildOverlays(s, w.game, g.guest, &error, {{"avt.afs", {{373, x}}}, {"chrone.afs", {{65, x}}}});
  CHECK(overlays.empty());
  CHECK(error == "chrone.afs entry 65 is both the swimsuit vks_ch_d c0 (tpr) and another start-up replacement");
  error.clear();
  overlays = BuildOverlays(s, w.game, g.guest, &error, {{"chrone.afs", {{72, x}}}});
  CHECK(overlays.empty());
  CHECK(error == "chrone.afs entry 72 is both the swimsuit vay_cs_b c0 (cat) and another start-up replacement");
  // Control: the entry between the two suits' pairs collides with nothing, and builds.
  error.clear();
  overlays = BuildOverlays(s, w.game, g.guest, &error, {{"chrone.afs", {{70, x}}}});
  CHECK(error.empty() && overlays.size() == 1 && EntryHolds(overlays, "chrone.afs", 70, Content(61, 999)));
}

// What Fail does: the reason is kept, the suits go, and so do the files they held.
static void TestFailDropsSuits() {
  World w;
  FakeGuest g;
  WriteText(w.import / "manifest.txt", w.TwoSuits());
  ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.size() == 2 && s.problem.empty());
  CHECK(WriteOpenError(w.import / "ka.tpr") == ERROR_SHARING_VIOLATION);
  s.Fail("the game tables do not fit");
  CHECK(s.problem == "the game tables do not fit" && s.suits.empty() && SuitsOf(s).empty());
  CHECK(s.Summary() == "DOAX2 swimsuits: none loaded (the game tables do not fit)");
  CHECK(s.folder);
  CHECK(WriteOpenError(w.import / "ka.tpr") == 0 && WriteOpenError(w.import / "ay.cat") == 0);
}

// The files of a loaded suit stay open without write sharing while the status lives; they are
// let go with it. The positive control (the same open succeeds afterwards) shows the refusal is
// the loader's hold and not something else about the file.
static void TestFileHeldOpen() {
  World w;
  FakeGuest g;
  WriteText(w.import / "manifest.txt", w.TwoSuits());
  CHECK(WriteOpenError(w.import / "ka.tpr") == 0);  // before: free
  {
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.suits.size() == 2);
    HANDLE h = CreateFileW((w.import / "ka.tpr").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(h == INVALID_HANDLE_VALUE);  // a checked file cannot be rewritten while loaded
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    CHECK(WriteOpenError(w.import / "ka.tpr") == ERROR_SHARING_VIOLATION);
    CHECK(WriteOpenError(w.import / "ka.cat") == ERROR_SHARING_VIOLATION);
    CHECK(WriteOpenError(w.import / "ay.tpr") == ERROR_SHARING_VIOLATION);
    CHECK(WriteOpenError(w.import / "ay.cat") == ERROR_SHARING_VIOLATION);
  }
  CHECK(WriteOpenError(w.import / "ka.tpr") == 0 && WriteOpenError(w.import / "ay.cat") == 0);  // after
}

// An empty slot is sixteen 0x77 bytes, not just sixteen bytes: any other 16-byte entry is data
// (the real chrone entry 0, file 204, is 00 00 00 01 and zeros). Every byte position of the slot,
// with two different wrong values (0x00 and 0x77 + 1, so neither a "below" nor an "above" test of
// the byte passes), then the data shapes the real archive has and the old fakes had.
static void TestPlaceholderContent() {
  World w;
  FakeGuest g;
  WriteText(w.import / "manifest.txt", w.TwoSuits());
  const fs::path archive = w.game / "chrone.afs";
  const std::string tpr65 =
      "vks_ch_d c0: file 269 (entry 65 of chrone.afs) is not an empty costume slot (it holds data)";
  const std::string cat66 =
      "vks_ch_d c0: file 270 (entry 66 of chrone.afs) is not an empty costume slot (it holds data)";
  const std::string tpr71 =
      "vay_cs_b c0: file 275 (entry 71 of chrone.afs) is not an empty costume slot (it holds data)";
  struct Result {
    size_t loaded;
    size_t skipped;
    std::string first;
  };
  const auto Load = [&]() {
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    return Result{s.suits.size(), s.skipped.size(), SkippedAt(s, 0)};
  };
  const auto Fresh = [&]() { Write(archive, Archive(73)); };
  Fresh();
  {  // control: the fake's slots are what the real ones are, and both suits load
    const Result r = Load();
    CHECK(r.loaded == 2 && r.skipped == 0);
  }
  for (size_t at = 0; at < 16; ++at) {
    for (uint8_t v : {uint8_t(0x00), uint8_t(kFiller + 1)}) {
      Fresh();
      PokeEntry(archive, 65, at, v);
      const Result r = Load();
      CHECK(r.loaded == 1 && r.skipped == 1 && r.first == tpr65);
    }
  }
  Fresh();  // the .cat slot of the same pair, first and last byte
  PokeEntry(archive, 66, 0, 0x00);
  {
    const Result r = Load();
    CHECK(r.loaded == 1 && r.skipped == 1 && r.first == cat66);
  }
  Fresh();
  PokeEntry(archive, 66, 15, 0x00);
  {
    const Result r = Load();
    CHECK(r.loaded == 1 && r.skipped == 1 && r.first == cat66);
  }
  Fresh();  // all zeros: what the fakes of the first version held
  for (size_t at = 0; at < 16; ++at) PokeEntry(archive, 65, at, 0x00);
  {
    const Result r = Load();
    CHECK(r.loaded == 1 && r.skipped == 1 && r.first == tpr65);
  }
  Fresh();  // 00 00 00 01 and zeros: the real chrone entry 0
  for (size_t at = 0; at < 16; ++at) PokeEntry(archive, 65, at, at == 3 ? 0x01 : 0x00);
  {
    const Result r = Load();
    CHECK(r.loaded == 1 && r.skipped == 1 && r.first == tpr65);
  }
  Fresh();  // both slots of the pair hold data: the first file is the one named
  PokeEntry(archive, 65, 4, 0x00);
  PokeEntry(archive, 66, 4, 0x00);
  {
    const Result r = Load();
    CHECK(r.loaded == 1 && r.skipped == 1 && r.first == tpr65);
  }
  Fresh();  // the second suit's slot: the first suit still loads
  PokeEntry(archive, 71, 9, 0x00);
  {
    const Result r = Load();
    CHECK(r.loaded == 1 && r.skipped == 1 && r.first == tpr71);
  }
}

// BuildOverlays opens the game's archive again after LoadImport checked it, so what it is about
// to replace is checked on that open, entry by entry in replacement order (Kasumi's 65 and 66,
// then Ayane's 71 and 72), and the reason names the archive and the first entry that changed.
static void TestOverlayRecheck() {
  World w;
  FakeGuest g;
  WriteText(w.import / "manifest.txt", w.TwoSuits());
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.size() == 2);
  const fs::path archive = w.game / "chrone.afs";
  struct Built {
    size_t overlays;
    std::string error;
  };
  // The overlays hold the archive open, so they are gone before the next rewrite.
  const auto Build = [&]() {
    std::string error;
    const auto overlays = BuildOverlays(s, w.game, g.guest, &error);
    return Built{overlays.size(), error};
  };
  const auto Changed = [](uint32_t entry) {
    return "chrone.afs changed since the import was checked (entry " + std::to_string(entry) + ")";
  };
  {  // control: nothing changed
    const Built b = Build();
    CHECK(b.overlays == 1 && b.error.empty());
  }
  Write(archive, Archive(73, {{66, 100}}));  // a replaced entry grew
  {
    const Built b = Build();
    CHECK(b.overlays == 0 && b.error == Changed(66));
  }
  Write(archive, Archive(73));  // a replaced entry's bytes changed
  PokeEntry(archive, 65, 9, 0x00);
  {
    const Built b = Build();
    CHECK(b.overlays == 0 && b.error == Changed(65));
  }
  Write(archive, Archive(73));  // only the last replaced entry changed
  PokeEntry(archive, 72, 15, 0x00);
  {
    const Built b = Build();
    CHECK(b.overlays == 0 && b.error == Changed(72));
  }
  Write(archive, Archive(73, {{66, 100}, {72, 100}}));  // two changed: the first in replacement order
  {
    const Built b = Build();
    CHECK(b.overlays == 0 && b.error == Changed(66));
  }
  Write(archive, Archive(60));  // fewer entries than the one it replaces
  {
    const Built b = Build();
    CHECK(b.overlays == 0 && b.error == Changed(65));
  }
  // Entries it does not replace are not its business, however odd they are.
  Write(archive, Archive(73, {{3, 5000}}));
  PokeEntry(archive, 4, 0, 0x00);
  {
    const Built b = Build();
    CHECK(b.overlays == 1 && b.error.empty());
  }
}

// ---- Fix round 1 (F1): MarkEmptySlots, the load-request guard's empty-slot marks ----

using Marks = std::set<std::pair<uint32_t, uint32_t>>;     // (character, model)
using Slots = std::set<std::pair<std::string, uint32_t>>;  // (archive name, entry)

static Marks MarksOf(const doa4::costumes::GuardState& s) {
  Marks out;
  for (uint32_t c = 0; c < doa4::costumes::kCharCount; ++c) {
    for (uint32_t m = 0; m < 256; ++m) {
      if (s.empty_slot[c].contains(m)) out.insert({c, m});
    }
  }
  return out;
}

// An independent reading of the rule on the guest's tables, written from the table layout and not
// from the module: model m (below `counts`) of character c is marked when its body .tpr or its
// body .cat is a file of one of the three character archives (file table 0x82C3B2E8: {u8 archive
// 3/4/5, u8, be16 entry}) whose entry is in `empty`. Records: be32 at 0x82C5E738 + 8c + 4, 8 bytes
// per model {be16 body tpr, be16 body cat, ...}.
static Marks Expected(const FakeGuest& g, const Slots& empty, const doa4::costumes::GuardState& counts) {
  const auto b8 = [&](uint32_t a) {
    const auto it = g.bytes.find(a);
    return it == g.bytes.end() ? 0u : unsigned(it->second);
  };
  const auto be16 = [&](uint32_t a) { return (b8(a) << 8) | b8(a + 1); };
  const auto be32 = [&](uint32_t a) { return (be16(a) << 16) | be16(a + 2); };
  const auto in_empty = [&](uint32_t file) {
    if (file >= 1640) return false;
    const uint32_t at = 0x82C3B2E8 + 4 * file;
    const char* name = b8(at) == 3 ? "chrone.afs" : b8(at) == 4 ? "chrtwo.afs" : b8(at) == 5 ? "chrthree.afs" : nullptr;
    return name != nullptr && empty.count({name, be16(at + 2)}) != 0;
  };
  Marks out;
  for (uint32_t c = 0; c < 25; ++c) {
    const uint32_t records = be32(0x82C5E738 + 8 * c + 4);
    for (uint32_t m = 0; m < counts.records[c] && m < 256; ++m) {
      if (in_empty(be16(records + 8 * m)) || in_empty(be16(records + 8 * m + 2))) out.insert({c, m});
    }
  }
  return out;
}
static Marks Expected(const FakeGuest& g, const Slots& empty) {
  return Expected(g, empty, doa4::costumes::ReadGuardState(g.guest));
}

// An archive of `count` entries: every entry is 32 bytes of data, except those in `empty` (empty
// slots: 16 x 0x77) and those in `data16` (16 bytes, which the caller then pokes to non-0x77).
static std::vector<uint8_t> SlotArchive(uint32_t count, const std::set<uint32_t>& empty,
                                        const std::set<uint32_t>& data16 = {}) {
  std::map<uint32_t, uint32_t> sizes;
  for (uint32_t i = 0; i < count; ++i) {
    if (!empty.count(i) && !data16.count(i)) sizes[i] = 32;
  }
  return Archive(count, sizes);
}

// The game folder's three archives with exactly the entries of `empty` as empty slots (every
// other entry data); entry counts as in World's archives unless given.
static void WriteSlotArchives(World& w, const Slots& empty, uint32_t one = 73, uint32_t two = 128,
                              uint32_t three = 188, const std::set<uint32_t>& one_data16 = {}) {
  std::set<uint32_t> e1, e2, e3;
  for (const auto& [name, entry] : empty) {
    (name == "chrone.afs" ? e1 : name == "chrtwo.afs" ? e2 : e3).insert(entry);
  }
  Write(w.game / "chrone.afs", SlotArchive(one, e1, one_data16));
  Write(w.game / "chrtwo.afs", SlotArchive(two, e2));
  Write(w.game / "chrthree.afs", SlotArchive(three, e3));
}

static Slots AllEntries(uint32_t one, uint32_t two, uint32_t three) {
  Slots all;
  for (uint32_t i = 0; i < one; ++i) all.insert({"chrone.afs", i});
  for (uint32_t i = 0; i < two; ++i) all.insert({"chrtwo.afs", i});
  for (uint32_t i = 0; i < three; ++i) all.insert({"chrthree.afs", i});
  return all;
}

struct Marked {
  Marks marks;
  std::string note;
};
static Marked Mark(const fs::path& game, const FakeGuest& g, const Overlays& overlays = {}) {
  doa4::costumes::GuardState s = doa4::costumes::ReadGuardState(g.guest);
  Marked out;
  out.note = MarkEmptySlots(&s, g.guest, game, overlays);
  out.marks = MarksOf(s);
  return out;
}

static std::shared_ptr<const doa4::afs::Overlay> MakeOverlay(const fs::path& game, const char* name,
                                                             std::vector<doa4::afs::Replacement> replacements) {
  std::string error;
  const auto original = doa4::afs::FileSource::Open(game / name);
  std::shared_ptr<const doa4::afs::Overlay> o =
      original ? doa4::afs::Overlay::Build(original, std::move(replacements), &error) : nullptr;
  CHECK(o != nullptr && error.empty());
  return o;
}

static std::shared_ptr<const doa4::afs::Source> Bytes(std::vector<uint8_t> v) {
  return std::make_shared<doa4::afs::MemorySource>(std::move(v));
}

// Which entries are empty slots decides it, per FILE and per ARCHIVE: a .tpr-only slot, a
// .cat-only slot, a file shared by several models, a 16-byte entry that is data, an empty entry of
// the same number in ANOTHER archive (decoy), and a size-32 entry.
static void TestMarkSingleFiles() {
  World w;
  FakeGuest g;
  // chrone 65 = Kasumi m7's .tpr; 52 = the .cat of m0 and m10 (they share body 255/256 = 51/52);
  // chrtwo 127 = Ayane m5's .cat; chrthree 14 = the .tpr of Lisa m2 and m7 (shared 419/420);
  // chrtwo 53 is the DECOY: Kasumi m1's .tpr is chrone 53, which is data here.
  const Slots empty = {{"chrone.afs", 65}, {"chrone.afs", 52}, {"chrtwo.afs", 127},
                       {"chrtwo.afs", 53}, {"chrthree.afs", 14}};
  // chrone 67 (Kasumi m8's .tpr) is 16 bytes that are NOT a slot (one byte differs): data.
  WriteSlotArchives(w, empty, 73, 128, 188, {67});
  PokeEntry(w.game / "chrone.afs", 67, 3, 0x00);
  const Marks want = Expected(g, empty);
  CHECK(want.count({5, 7}) && want.count({5, 0}) && want.count({5, 10}) && want.count({13, 5}) &&
        want.count({15, 2}) && want.count({15, 7}));  // the fixture does produce these
  CHECK(!want.count({5, 8}) && !want.count({5, 1}));  // 16-byte data; the decoy's archive differs
  const Marked got = Mark(w.game, g);
  CHECK(got.note.empty());
  CHECK(got.marks == want);
  CHECK(got.marks.count({5, 7}) && got.marks.count({5, 0}) && got.marks.count({5, 10}));  // .tpr-only, .cat-only, shared
  CHECK(got.marks.count({13, 5}) && got.marks.count({15, 2}) && got.marks.count({15, 7}));
  CHECK(!got.marks.count({5, 8}));  // a size-16 entry that is not 0x77 is data, not a slot
  CHECK(!got.marks.count({5, 1}));  // the same entry number empty in chrtwo does not count for chrone
  CHECK(got.marks.size() == want.size() && want.size() == 14);  // the count an independent script gave
}

// Every entry an empty slot: every model whose body files have a location is marked (the whole
// population, against the independent reading).
static void TestMarkEverything() {
  World w;  // World's archives: every entry a placeholder
  FakeGuest g;
  const Marks want = Expected(g, AllEntries(73, 128, 188));
  CHECK(want.size() == 240);  // the count an independent script gave (counts are the image's: 31 for Kasumi)
  const Marked got = Mark(w.game, g);
  CHECK(got.note.empty() && got.marks == want);
  // Characters whose count is unknown (0) have no models to mark.
  bool any_unknown = false;
  for (const auto& mark : got.marks) any_unknown = any_unknown || mark.first == 24;
  CHECK(!any_unknown);
  CHECK(got.marks.count({5, 0}) && got.marks.count({5, 30}) && !got.marks.count({5, 31}));  // 31 records
}

// The slot is judged in the archive AS THE GAME READS IT: through the overlay when the archive has
// one. An overlay that serves real data for the entry unmarks the model; one that serves an empty
// slot (16 x 0x77) does not; one replacing only the .tpr leaves the empty .cat; an overlay of
// another archive changes nothing here.
static void TestMarkThroughOverlay() {
  World w;
  FakeGuest g;
  WriteSlotArchives(w, {{"chrone.afs", 65}, {"chrone.afs", 66}, {"chrtwo.afs", 120}, {"chrtwo.afs", 121}});
  const Slots empty = {{"chrone.afs", 65}, {"chrone.afs", 66}, {"chrtwo.afs", 120}, {"chrtwo.afs", 121}};
  const Marks want = Expected(g, empty);
  CHECK(want.count({5, 7}) && want.count({13, 2}));
  {
    const Marked none = Mark(w.game, g);  // no overlays: the originals
    CHECK(none.note.empty() && none.marks == want);
  }
  const auto data = [] { return Bytes(Content(7, 5000)); };
  const auto slot = [] { return Bytes(std::vector<uint8_t>(16, kFiller)); };
  const auto Minus = [&](std::initializer_list<std::pair<const char*, uint32_t>> served) {
    Slots left = empty;
    for (const auto& [name, entry] : served) left.erase({name, entry});
    return left;
  };
  {
    // Real data in both entries Kasumi m7 reads (chrone 65/66; character 23 shares them): unmarked.
    const Overlays both = {{"chrone.afs", MakeOverlay(w.game, "chrone.afs", {{65, data()}, {66, data()}})}};
    const Marked got = Mark(w.game, g, both);
    const Marks served = Expected(g, Minus({{"chrone.afs", 65}, {"chrone.afs", 66}}));
    CHECK(got.note.empty() && got.marks == served);
    CHECK(!got.marks.count({5, 7}) && !got.marks.count({23, 7}));
    CHECK(got.marks.count({13, 2}));  // chrtwo has no overlay: its original's empty slots
  }
  {
    const Overlays tpr_only = {{"chrone.afs", MakeOverlay(w.game, "chrone.afs", {{65, data()}})}};
    const Marked got = Mark(w.game, g, tpr_only);
    CHECK(got.marks == Expected(g, Minus({{"chrone.afs", 65}})));
    CHECK(got.marks.count({5, 7}));  // the .cat entry 66 is still an empty slot
  }
  {
    const Overlays cat_only = {{"chrone.afs", MakeOverlay(w.game, "chrone.afs", {{66, data()}})}};
    const Marked got = Mark(w.game, g, cat_only);
    CHECK(got.marks == Expected(g, Minus({{"chrone.afs", 66}})));
    CHECK(got.marks.count({5, 7}));  // the .tpr entry 65 is still an empty slot
  }
  {
    const Overlays slots = {{"chrone.afs", MakeOverlay(w.game, "chrone.afs", {{65, slot()}, {66, slot()}})}};
    CHECK(Mark(w.game, g, slots).marks == want);  // replaced by empty slots: still empty
  }
  {
    const Overlays other = {{"chrtwo.afs", MakeOverlay(w.game, "chrtwo.afs", {{120, data()}, {121, data()}})}};
    const Marked got = Mark(w.game, g, other);
    CHECK(got.marks == Expected(g, Minus({{"chrtwo.afs", 120}, {"chrtwo.afs", 121}})));
    CHECK(got.marks.count({5, 7}) && !got.marks.count({13, 2}));  // chrone's original still marks Kasumi m7
  }
}

// A body file with no location (0xFFFF, or a file of another archive such as mot.afs = 23) marks
// nothing, even in archives full of empty slots; the other file of the record still can.
static void TestMarkNoLocation() {
  World w;  // every entry an empty slot
  FakeGuest g;
  const uint32_t rec = g.guest.ReadBe32(0x82C5E738 + 8 * 5 + 4);
  const auto put16 = [&](uint32_t at, uint16_t v) {
    g.guest.Write(at, uint8_t(v >> 8));
    g.guest.Write(at + 1, uint8_t(v));
  };
  put16(rec + 8 * 7, 0xFFFF);      // m7: neither file has a location
  put16(rec + 8 * 7 + 2, 0xFFFF);
  put16(rec + 8 * 8, 23);          // m8: .tpr is in mot.afs, .cat has no location
  put16(rec + 8 * 8 + 2, 0xFFFF);
  put16(rec + 8 * 9, 0xFFFF);      // m9: no .tpr; its .cat (274, chrone 70) is an empty slot
  const Marks want = Expected(g, AllEntries(73, 128, 188));
  CHECK(!want.count({5, 7}) && !want.count({5, 8}) && want.count({5, 9}) && want.count({5, 6}));
  const Marked got = Mark(w.game, g);
  CHECK(got.note.empty() && got.marks == want);
  CHECK(!got.marks.count({5, 7}) && !got.marks.count({5, 8}) && got.marks.count({5, 9}));
}

// An entry past the archive's end marks nothing (the model's files are not there to be empty).
static void TestMarkEntryPastEnd() {
  World w;
  FakeGuest g;
  const Slots empty = AllEntries(60, 128, 188);  // chrone has 60 entries; Kasumi m7 is entry 65/66
  WriteSlotArchives(w, empty, 60, 128, 188);
  const Marks want = Expected(g, empty);
  CHECK(want.count({5, 0}) && !want.count({5, 7}));
  const Marked got = Mark(w.game, g);
  CHECK(got.note.empty() && got.marks == want);
  CHECK(got.marks.count({5, 0}) && !got.marks.count({5, 7}));
}

// An archive that cannot be opened or read marks nothing for its files, is named once in the
// note, and the other archives are still marked.
static void TestMarkUnreadableArchive() {
  World w;
  FakeGuest g;
  std::error_code ec;
  fs::remove(w.game / "chrone.afs", ec);
  CHECK(!ec);
  {
    const Marks want = Expected(g, AllEntries(0, 128, 188));
    const Marked got = Mark(w.game, g);
    CHECK(got.marks == want);
    CHECK(want.count({13, 0}) && want.count({15, 0}) && !want.count({5, 0}));
    CHECK(!got.note.empty() && got.note.find("chrone.afs") != std::string::npos);
    CHECK(got.note.find("chrtwo.afs") == std::string::npos && got.note.find("chrthree.afs") == std::string::npos);
    CHECK(got.note.find("chrone.afs") == got.note.rfind("chrone.afs"));  // named once, not once per model
  }
  // Present but not an AFS archive (and one too short to hold a TOC): the TOC check says no.
  Write(w.game / "chrtwo.afs", std::vector<uint8_t>(4096, 0));
  Write(w.game / "chrthree.afs", std::vector<uint8_t>(5, 'A'));
  {
    const Marked got = Mark(w.game, g);
    CHECK(got.marks.empty());
    CHECK(got.note.find("chrone.afs") != std::string::npos && got.note.find("chrtwo.afs") != std::string::npos &&
          got.note.find("chrthree.afs") != std::string::npos);
  }
  // The reasons differ for a missing and a bad archive, so the note says which.
  {
    const Marked got = Mark(w.game, g);
    CHECK(got.note.find("chrone.afs: ") != std::string::npos && got.note.find("chrtwo.afs: ") != std::string::npos);
  }
}

// Marks are recomputed from nothing: an earlier mark does not survive.
static void TestMarkClearsOldMarks() {
  World w;
  FakeGuest g;
  WriteSlotArchives(w, {});
  doa4::costumes::GuardState s = doa4::costumes::ReadGuardState(g.guest);
  s.empty_slot[3].insert(1);
  s.empty_slot[24].insert(200);
  CHECK(MarkEmptySlots(&s, g.guest, w.game, {}).empty());
  CHECK(MarksOf(s).empty());
}

// The pipeline SetUpSuits runs: import, overlays, Apply, then the marks on Apply's guard. Kasumi's
// own model 7 (chrone 65/66) and Ayane's appended model 6 (chrone 71/72) are served by overlays,
// so neither is marked; without the overlays both are (the appended record exists in the heap copy
// and in the raised count).
static void TestMarkAppliedTables() {
  World w;  // every entry an empty slot
  FakeGuest g;
  WriteText(w.import / "manifest.txt", w.TwoSuits());
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  std::string error;
  const Overlays overlays = BuildOverlays(s, w.game, g.guest, &error);
  CHECK(s.suits.size() == 2 && error.empty() && overlays.size() == 1);
  uint32_t next_block = 0x40000000;
  const doa4::costumes::ApplyResult applied = doa4::costumes::Apply(
      g.guest,
      [&](uint32_t size) {
        const uint32_t block = next_block;
        next_block += (size + 31) / 32 * 32;
        return block;
      },
      SuitsOf(s));
  CHECK(applied.applied.size() == 2 && applied.errors.empty());
  CHECK(applied.guard.records[13] == 7 && applied.guard.records[5] == 31);
  const Slots all = AllEntries(73, 128, 188);
  {
    doa4::costumes::GuardState state = applied.guard;
    CHECK(MarkEmptySlots(&state, g.guest, w.game, {}).empty());
    const Marks want = Expected(g, all, applied.guard);
    CHECK(MarksOf(state) == want);
    CHECK(want.count({5, 7}) && want.count({13, 6}) && want.count({13, 5}));  // appended model 6 exists
    CHECK(!want.count({13, 7}));                                                // ... and only up to the raised count
  }
  {
    doa4::costumes::GuardState state = applied.guard;
    CHECK(MarkEmptySlots(&state, g.guest, w.game, overlays).empty());
    Slots served = all;
    for (uint32_t e : {65u, 66u, 71u, 72u}) served.erase({"chrone.afs", e});
    const Marks want = Expected(g, served, applied.guard);
    CHECK(MarksOf(state) == want);
    CHECK(!want.count({5, 7}) && !want.count({13, 6}) && want.count({13, 5}) && want.count({5, 6}));
  }
}

// Task 10 (L34): the marks over a GROWN chrone.afs with the second file table installed. Three library rows appended to
// Kasumi (charId 5, 31 retail records: models 31, 32, 33) name files 1640 + 4k + j; the second table (installed through
// the real file_rows lookup, not the test-side reading above, which ignores it) puts file 1640 + i at chrone entry 73 + i.
// Every retail entry is data, so only an appended entry can mark. k = 0 holds bytes (not marked); k = 1 is unheld (null
// appended entries, served as the 16-byte placeholder: marked); k = 2 holds 16 bytes of 0x77 (a placeholder: marked).
// Without the second table files 1640 and up have no location and nothing is marked (the control).
static void TestMarkAppendedEntries() {
  World w;
  FakeGuest g;
  WriteSlotArchives(w, {});  // 73 / 128 / 188 entries, every one data
  uint32_t next_block = 0x40000000;
  const auto alloc = [&](uint32_t size) {
    const uint32_t block = next_block;
    next_block += (size + 31) / 32 * 32;
    return block;
  };
  std::vector<doa4::costumes::Extra> rows;
  for (uint16_t k = 0; k < 3; ++k) {
    const uint16_t f = uint16_t(1640 + 4 * k);
    rows.push_back({5, f, uint16_t(f + 1), -1, "lib" + std::to_string(k), uint16_t(f + 2), uint16_t(f + 3)});
  }
  const doa4::costumes::ApplyResult applied = doa4::costumes::Apply(g.guest, alloc, rows, {});
  CHECK(applied.applied.size() == 3 && applied.errors.empty() && applied.guard.records[5] == 34);  // models 31-33
  std::vector<doa4::afs::Appended> appended(12);
  for (uint32_t j = 0; j < 4; ++j) appended[j].data = Bytes(Content(int(40 + j), 3000));         // k = 0: held
  for (uint32_t j = 8; j < 12; ++j) appended[j].data = Bytes(std::vector<uint8_t>(16, kFiller));  // k = 2: 0x77 x 16
  std::string error;
  const auto original = doa4::afs::FileSource::Open(w.game / "chrone.afs");
  const std::shared_ptr<const doa4::afs::Overlay> grown =
      original ? doa4::afs::Overlay::Build(original, {}, std::move(appended), &error) : nullptr;
  CHECK(grown != nullptr && error.empty() && grown->entry_count() == 85);
  const uint32_t table = 0x50000000;
  for (uint32_t i = 0; i < 12; ++i) {
    const std::vector<uint8_t> row = doa4::file_rows::RowBytes(3, uint16_t(73 + i));
    for (uint32_t b = 0; b < 4; ++b) g.guest.write(table + 4 * i + b, row[b]);
  }
  const Overlays overlays = {{"chrone.afs", grown}};
  {
    doa4::file_rows::Install({table, 12});
    doa4::costumes::GuardState state = applied.guard;
    CHECK(MarkEmptySlots(&state, g.guest, w.game, overlays).empty());
    CHECK((MarksOf(state) == Marks{{5, 32}, {5, 33}}));
    CHECK(!state.empty_slot[5].contains(31));  // the held costume's entries hold bytes
  }
  {
    doa4::file_rows::Install({});  // the control: no second table, no location for 1640 and up
    doa4::costumes::GuardState state = applied.guard;
    CHECK(MarkEmptySlots(&state, g.guest, w.game, overlays).empty());
    CHECK(MarksOf(state).empty());
  }
  doa4::file_rows::Install({});
}

// ClassifySlot (exposed for the costume library's heads predicate, ruling C36): an empty slot, 16 bytes of data, an
// entry of another size, on an archive as on disk.
static void TestClassifySlotExposed() {
  World w;
  Write(w.game / "chrone.afs", SlotArchive(4, {1}, {2}));
  PokeEntry(w.game / "chrone.afs", 2, 0, 0x00);
  const auto source = doa4::afs::FileSource::Open(w.game / "chrone.afs");
  std::string why;
  const std::optional<doa4::afs::Toc> toc = source ? doa4::afs::ReadToc(*source, &why) : std::nullopt;
  CHECK(toc.has_value());
  if (!toc) return;
  CHECK(ClassifySlot(*source, *toc, 1) == Slot::kEmpty);
  CHECK(ClassifySlot(*source, *toc, 2) == Slot::kHoldsData);
  CHECK(ClassifySlot(*source, *toc, 0) == Slot::kWrongSize);
}

// ---- Task 10b (the DOAX2 converter's extra swimsuits): the block of file numbers 1640-2319 (doa4_suits_extra.h) ----

// Puts back "no second table" (ruling C21) when a test that installed one ends, also when a check failed.
struct PutBackNoSecond {
  ~PutBackNoSecond() { doa4::file_rows::Install({}); }
};

// A loaded suit made by hand, label "<design> c0".
static LoadedSuit HandSuit(const char* design, uint16_t tpr, uint16_t cat, std::vector<uint8_t> tpr_bytes,
                           std::vector<uint8_t> cat_bytes) {
  LoadedSuit l;
  l.suit.design = design;
  l.suit.body_tpr = tpr;
  l.suit.body_cat = cat;
  l.tpr = Bytes(std::move(tpr_bytes));
  l.cat = Bytes(std::move(cat_bytes));
  return l;
}

// The entries of the combined chrone.afs, 0 when there is none.
static uint32_t BlockEntryCount(const Overlays& overlays) {
  const auto it = overlays.find("chrone.afs");
  return it == overlays.end() || !it->second ? 0 : it->second->entry_count();
}
// EntryHolds on chrone.afs, false for an entry past its end (EntryHolds reads past it).
static bool BlockHolds(const Overlays& overlays, uint32_t entry, const std::vector<uint8_t>& want) {
  return entry < BlockEntryCount(overlays) && EntryHolds(overlays, "chrone.afs", entry, want);
}
// How many of chrone.afs's entries [from, to) are served as 16 bytes of 0x77.
static uint32_t PlaceholdersIn(const Overlays& overlays, uint32_t from, uint32_t to) {
  uint32_t n = 0;
  for (uint32_t i = from; i < to; ++i) n += BlockHolds(overlays, i, std::vector<uint8_t>(16, kFiller)) ? 1 : 0;
  return n;
}
// How many of entries [0, 73) hold the bytes `archive` has there, `except` left out.
static uint32_t RetailKept(const Overlays& overlays, const std::vector<uint8_t>& archive, const std::set<uint32_t>& except) {
  uint32_t n = 0;
  for (uint32_t i = 0; i < 73; ++i) {
    if (!except.count(i) && BlockHolds(overlays, i, EntryOf(archive, i))) ++n;
  }
  return n;
}
// A chrone.afs whose 73 entries all differ (so an entry served from another place reads as other bytes), of three sizes.
static std::vector<uint8_t> DistinctChrone(uint32_t count = 73) {
  return DistinctArchive(count, {{0, 32}, {10, 5000}, {20, 300}, {count - 1, 2049}});
}

// second_table_rows: the block's numbers and its rows in the second file table.
static void TestSecondTableRows() {
  CHECK(extra::kFirst == 1640 && extra::kFiles == 680 && extra::kRetailEntries == 73 && extra::kArchiveId == 3);
  CHECK(std::string(extra::kArchive) == "chrone.afs");
  CHECK(!extra::IsExtraFile(0) && !extra::IsExtraFile(1639) && extra::IsExtraFile(1640) && extra::IsExtraFile(2319));
  CHECK(!extra::IsExtraFile(2320) && !extra::IsExtraFile(0xFFFF) && !extra::IsExtraFile(65536 + 1640));
  CHECK(extra::EntryOf(1640) == 73 && extra::EntryOf(1641) == 74 && extra::EntryOf(2319) == 752);
  const std::vector<uint8_t> table = extra::SecondTable();
  CHECK(table.size() == 680 * 4);
  const auto row = [&table](size_t i) {
    return table.size() >= 4 * i + 4 ? std::vector<uint8_t>(table.begin() + 4 * i, table.begin() + 4 * i + 4)
                                     : std::vector<uint8_t>();
  };
  CHECK((row(0) == std::vector<uint8_t>{3, 0, 0x00, 0x49}));
  CHECK((row(679) == std::vector<uint8_t>{3, 0, 0x02, 0xF0}));
  size_t right = 0;
  for (size_t i = 0; i < 680; ++i) {
    const uint32_t entry = 73 + uint32_t(i);
    right += row(i) == std::vector<uint8_t>{3, 0, uint8_t(entry >> 8), uint8_t(entry & 0xFFu)} ? 1 : 0;
  }
  CHECK(right == 680);
}

// is_extra_pair: both numbers in the block, the first even, the second the next one.
static void TestIsExtraPair() {
  CHECK(extra::IsExtraPair(1640, 1641) && extra::IsExtraPair(1642, 1643) && extra::IsExtraPair(1688, 1689) &&
        extra::IsExtraPair(2318, 2319));
  CHECK(!extra::IsExtraPair(1641, 1642));  // the first one odd
  CHECK(!extra::IsExtraPair(1640, 1640));
  CHECK(!extra::IsExtraPair(1641, 1641));
  CHECK(!extra::IsExtraPair(1641, 1640));
  CHECK(!extra::IsExtraPair(1640, 1643));
  CHECK(!extra::IsExtraPair(2319, 2320));
  CHECK(!extra::IsExtraPair(2320, 2321));
  CHECK(!extra::IsExtraPair(1639, 1640));
  CHECK(!extra::IsExtraPair(1638, 1639));
  CHECK(!extra::IsExtraPair(270, 1640));
  CHECK(!extra::IsExtraPair(1640, 270));
  CHECK(!extra::IsExtraPair(269, 270));
}

// block_on_truth_table: the expected column is written out, not computed.
static void TestBlockOnTruthTable() {
  struct Row {
    int match, session, session_suits, loaded, want;
  };
  const Row rows[16] = {
      {0, 0, 0, 0, 0}, {0, 0, 0, 1, 0}, {0, 0, 1, 0, 0}, {0, 0, 1, 1, 0},
      {0, 1, 0, 0, 0}, {0, 1, 0, 1, 0}, {0, 1, 1, 0, 0}, {0, 1, 1, 1, 0},
      {1, 0, 0, 0, 0}, {1, 0, 0, 1, 1}, {1, 0, 1, 0, 0}, {1, 0, 1, 1, 1},
      {1, 1, 0, 0, 0}, {1, 1, 0, 1, 0}, {1, 1, 1, 0, 1}, {1, 1, 1, 1, 1},
  };
  std::set<int> seen;
  for (const Row& r : rows) {
    seen.insert(8 * r.match + 4 * r.session + 2 * r.session_suits + r.loaded);
    CHECK(extra::BlockOn(r.match != 0, r.session != 0, r.session_suits != 0, r.loaded != 0) == (r.want != 0));
  }
  CHECK(seen.size() == 16);  // every combination once
}

// extra_suits_held (X040 Task 10d): AnyExtraSuit is BlockOn's `extra_suit_loaded` in a record run or a replay, ExtraSuitsHeld
// the block line's "<n> of 24 held". Statuses with 0, 1 and 24 extra suits. The one extra suit sits last in one status and
// first in another (a loop that reads only one end fails one of them); a status with numbers past the table that are not an
// extra pair (an odd .tpr, a .cat outside the block, a pair past the block) holds none (a ">= 1640" test fails it).
static void TestExtraSuitsHeld() {
  const auto status_of = [](std::vector<std::pair<uint16_t, uint16_t>> pairs) {
    ImportStatus s;
    for (const auto& [tpr, cat] : pairs) s.suits.push_back(HandSuit("vxx_xx_a", tpr, cat, {}, {}));
    return s;
  };
  const ImportStatus none = status_of({{269, 270}, {271, 272}});
  CHECK(doa4::suits::ExtraSuitsHeld(none) == 0 && !doa4::suits::AnyExtraSuit(none));
  const ImportStatus empty;
  CHECK(doa4::suits::ExtraSuitsHeld(empty) == 0 && !doa4::suits::AnyExtraSuit(empty));
  const ImportStatus last = status_of({{269, 270}, {271, 272}, {1640, 1641}});
  CHECK(doa4::suits::ExtraSuitsHeld(last) == 1 && doa4::suits::AnyExtraSuit(last));
  const ImportStatus first = status_of({{2318, 2319}, {269, 270}, {271, 272}});
  CHECK(doa4::suits::ExtraSuitsHeld(first) == 1 && doa4::suits::AnyExtraSuit(first));
  std::vector<std::pair<uint16_t, uint16_t>> block;
  for (uint16_t i = 0; i < 340; ++i) block.push_back({uint16_t(1640 + 2 * i), uint16_t(1641 + 2 * i)});
  block.push_back({269, 270});
  const ImportStatus all = status_of(block);
  CHECK(doa4::suits::ExtraSuitsHeld(all) == 340 && doa4::suits::AnyExtraSuit(all));
  const ImportStatus not_pairs = status_of({{1641, 1642}, {1640, 270}, {2320, 2321}, {269, 1641}});
  CHECK(doa4::suits::ExtraSuitsHeld(not_pairs) == 0 && !doa4::suits::AnyExtraSuit(not_pairs));
}

// block_overlay: one extra suit held and one retail entry replaced (an `extra` start-up replacement) in one overlay of 753
// entries. Reads no costume table (no retail suit).
static void TestBlockOverlay() {
  World w;
  FakeGuest g;
  const std::vector<uint8_t> chrone = DistinctChrone();
  Write(w.game / "chrone.afs", chrone);
  const auto game_before = Snapshot(w.game);
  const std::vector<uint8_t> tpr = Content(71, 5000), cat = Content(73, 700), other = Content(75, 4001);
  ImportStatus s;
  s.suits.push_back(HandSuit("vxx_cs_a", 1640, 1641, tpr, cat));
  std::string error;
  const Overlays overlays = BuildOverlays(s, w.game, g.guest, &error, {{"chrone.afs", {{10, Bytes(other)}}}}, true);
  CHECK(error.empty() && overlays.size() == 1 && overlays.count("chrone.afs") == 1);
  CHECK(BlockEntryCount(overlays) == 753);
  CHECK(BlockHolds(overlays, 73, tpr) && BlockHolds(overlays, 74, cat));
  CHECK(PlaceholdersIn(overlays, 75, 753) == 678);
  CHECK(BlockHolds(overlays, 10, other));
  CHECK(RetailKept(overlays, chrone, {10}) == 72);
  if (overlays.count("chrone.afs")) {  // the combined archive's own header (what the game reads)
    const doa4::afs::Overlay& o = *overlays.at("chrone.afs");
    std::vector<uint8_t> head(8);
    CHECK(o.Read(0, head.data(), head.size()) && Get32(head, 4) == 753);
  }
  CHECK(!game_before.empty() && Snapshot(w.game) == game_before);  // the game folder is only read
}

// block_overlay, two suits listed against their file numbers' order: the slot is the file number, not the suit's place.
static void TestBlockOverlayTwoSuits() {
  World w;
  FakeGuest g;
  const std::vector<uint8_t> chrone = DistinctChrone();
  Write(w.game / "chrone.afs", chrone);
  const std::vector<uint8_t> t0 = Content(81, 6000), c0 = Content(83, 900), t1 = Content(85, 5100), c1 = Content(87, 800);
  ImportStatus s;
  s.suits.push_back(HandSuit("vxx_cs_a", 2318, 2319, t0, c0));
  s.suits.push_back(HandSuit("vxx_cs_b", 1642, 1643, t1, c1));
  std::string error;
  const Overlays overlays = BuildOverlays(s, w.game, g.guest, &error, {}, true);
  CHECK(error.empty() && overlays.size() == 1);
  CHECK(BlockEntryCount(overlays) == 753);
  CHECK(BlockHolds(overlays, 751, t0) && BlockHolds(overlays, 752, c0));
  CHECK(BlockHolds(overlays, 75, t1) && BlockHolds(overlays, 76, c1));
  CHECK(PlaceholdersIn(overlays, 73, 753) == 676);
  CHECK(PlaceholdersIn(overlays, 73, 75) == 2 && PlaceholdersIn(overlays, 77, 751) == 674);
  CHECK(RetailKept(overlays, chrone, {}) == 73);
}

// block_no_suits_held: the block's overlay is there with nothing held and nothing else to replace, and beside another
// archive's overlay; an archive that cannot be opened is today's error.
static void TestBlockNoSuitsHeld() {
  World w;
  FakeGuest g;
  const std::vector<uint8_t> chrone = DistinctChrone();
  Write(w.game / "chrone.afs", chrone);
  const std::vector<uint8_t> other = Content(91, 26624);
  {
    std::string error;
    const Overlays overlays = BuildOverlays(ImportStatus{}, w.game, g.guest, &error, {}, true);
    CHECK(error.empty() && overlays.size() == 1);
    CHECK(BlockEntryCount(overlays) == 753 && PlaceholdersIn(overlays, 73, 753) == 680);
    CHECK(RetailKept(overlays, chrone, {}) == 73);
  }
  {
    std::string error;
    const Overlays overlays = BuildOverlays(ImportStatus{}, w.game, g.guest, &error, {{"chrtwo.afs", {{5, Bytes(other)}}}}, true);
    CHECK(error.empty() && overlays.size() == 2 && overlays.count("chrtwo.afs") == 1);
    CHECK(EntryHolds(overlays, "chrtwo.afs", 5, other));
    CHECK(overlays.count("chrtwo.afs") && overlays.at("chrtwo.afs")->entry_count() == 128);  // only chrone.afs grows
    CHECK(BlockEntryCount(overlays) == 753 && PlaceholdersIn(overlays, 73, 753) == 680);
  }
  std::error_code ec;
  fs::remove(w.game / "chrone.afs", ec);
  CHECK(!ec);
  std::string error;
  CHECK(BuildOverlays(ImportStatus{}, w.game, g.guest, &error, {}, true).empty());
  CHECK(error == "cannot open chrone.afs in the game folder");
}

// block_wrong_entry_count: an archive with another entry count builds nothing (an overlay of an earlier archive included:
// avt.afs comes first) and says both numbers; 73 is the control. (The fixtures hold no retail suit on chrone.afs, so the
// empty-slot recheck never runs here: whether the 73 check comes before it is not tested, 10b review M1.)
static void TestBlockWrongEntryCount() {
  World w;
  FakeGuest g;
  Write(w.game / "avt.afs", DistinctArchive(40, {}));
  const std::vector<uint8_t> other = Content(95, 999);
  for (const uint32_t count : {72u, 74u}) {
    Write(w.game / "chrone.afs", DistinctChrone(count));
    ImportStatus s;
    s.suits.push_back(HandSuit("vxx_cs_a", 1640, 1641, Content(71, 5000), Content(73, 700)));
    for (const ImportStatus& status : {ImportStatus{}, s}) {
      std::string error;
      CHECK(BuildOverlays(status, w.game, g.guest, &error, {{"avt.afs", {{3, Bytes(other)}}}}, true).empty());
      CHECK(error == "chrone.afs has " + std::to_string(count) + " entries, the extra swimsuits need 73");
    }
    // Without the block the count is not this function's business.
    std::string error;
    const Overlays off = BuildOverlays(ImportStatus{}, w.game, g.guest, &error, {{"chrone.afs", {{3, Bytes(other)}}}});
    CHECK(error.empty() && BlockEntryCount(off) == count);
  }
  Write(w.game / "chrone.afs", DistinctChrone(73));  // the control
  std::string error;
  const Overlays on = BuildOverlays(ImportStatus{}, w.game, g.guest, &error, {{"avt.afs", {{3, Bytes(other)}}}}, true);
  CHECK(error.empty() && on.size() == 2 && BlockEntryCount(on) == 753);
}

// block_off, an extra suit: an error, with a second table that names its files' rows installed (the library's shape: a
// fall-through to FileLocation would put the suit over another archive's entries, all empty slots here) and without one; a
// body pair that touches 1640 or more and is no extra pair is today's error, block or not.
static void TestBlockOffRefused() {
  PutBackNoSecond put_back;
  World w;
  FakeGuest g;
  const uint32_t table = 0x50000000;
  for (uint32_t i = 0; i < 60; ++i) {
    const std::vector<uint8_t> row = doa4::file_rows::RowBytes(4, uint16_t(i));  // file 1640 + i = chrtwo.afs entry i
    for (uint32_t b = 0; b < 4; ++b) g.guest.write(table + 4 * i + b, row[b]);
  }
  for (const uint32_t count : {0u, 12u, 60u}) {
    doa4::file_rows::Install(count ? doa4::file_rows::Second{table, count} : doa4::file_rows::Second{});
    CHECK(doa4::costumes::FileLocation(g.guest, 1640).has_value() == (count != 0));  // precondition
    ImportStatus s;
    s.suits.push_back(HandSuit("vxx_cs_a", 1640, 1641, Content(71, 5000), Content(73, 700)));
    for (const bool explicit_false : {false, true}) {
      std::string error;
      const Overlays overlays = explicit_false ? BuildOverlays(s, w.game, g.guest, &error, {}, false)
                                               : BuildOverlays(s, w.game, g.guest, &error);
      CHECK(overlays.empty() && error == "vxx_cs_a c0: an extra swimsuit needs the extra block");
    }
    struct Pair {
      uint16_t tpr, cat;
    };
    for (const Pair& p : {Pair{2320, 2321}, Pair{1641, 1642}, Pair{1640, 1640}, Pair{1640, 1643}, Pair{2319, 2320},
                          Pair{1640, 270}, Pair{269, 1641}}) {
      ImportStatus bad;
      bad.suits.push_back(HandSuit("vxx_cs_b", p.tpr, p.cat, Content(71, 5000), Content(73, 700)));
      for (const bool block : {false, true}) {
        std::string error;
        CHECK(BuildOverlays(bad, w.game, g.guest, &error, {}, block).empty());
        CHECK(error == "vxx_cs_b c0: its files are not character archive files");
      }
    }
  }
}

// block_off, the bytes: an import with no extra suit builds what it built before the block existed.
struct BlockOffFixture {  // two retail suits on two archives and one other replacement, over archives whose entries all differ
  World w;
  FakeGuest g;
  ImportStatus s;
  std::map<std::string, std::vector<doa4::afs::Replacement>> others;
  BlockOffFixture() {
    const auto empty_slots = [](std::vector<uint8_t> a, const std::vector<uint32_t>& entries) {
      for (uint32_t e : entries) {
        const uint32_t at = Get32(a, 8 + 8 * size_t(e));
        if (size_t(at) + 16 <= a.size()) std::memset(a.data() + at, 0x77, 16);
      }
      return a;
    };
    Write(w.game / "chrone.afs", empty_slots(DistinctArchive(73, {{0, 32}, {10, 5000}, {20, 300}, {72, 2049}}), {65, 66}));
    Write(w.game / "chrtwo.afs", empty_slots(DistinctArchive(128, {{3, 4097}}), {78, 79}));
    WriteText(w.import / "manifest.txt", "doax2-suits 1\nconverter test\n" +
                                             w.Line("suit 5 own:7 269 270 509 510 vks_ch_d 0", "ka", 1) +
                                             w.Line("suit 15 append 355 356 545 546 vls_cs_h 0", "li", 3));
    s = LoadImport(w.import, w.game, g.guest);
    others["chrone.afs"].push_back({10, Bytes(Content(97, 3333))});
  }
};
// "<archive> <size> <SHA-1 of its bytes>", one after the other in name order.
static std::string OverlayText(const Overlays& overlays) {
  std::string out;
  for (const auto& [name, overlay] : overlays) {
    std::vector<uint8_t> all(overlay ? size_t(overlay->size()) : 0);
    const bool read = overlay && overlay->Read(0, all.data(), all.size());
    out += name + " " + std::to_string(all.size()) + " " + (read ? Sha(all) : std::string("unread")) + "\n";
  }
  return out;
}

// The expected text was printed by BuildOverlays at 19958cf, the commit before the block (its five-argument form, this same
// fixture): it is not computed here.
static void TestBlockOffBytes() {
  BlockOffFixture f;
  CHECK(f.s.suits.size() == 2 && f.s.skipped.empty());
  const std::string want =
      "chrone.afs 163840 47b626b83e2d7f533c10181c9d51ab162441a911\n"
      "chrtwo.afs 278528 42c5819026d7d9b8e907bc563f5d60219559e546\n";
  std::string error, error2;
  const Overlays by_default = BuildOverlays(f.s, f.w.game, f.g.guest, &error, f.others);
  const Overlays off = BuildOverlays(f.s, f.w.game, f.g.guest, &error2, f.others, false);
  CHECK(error.empty() && error2.empty());
  const std::string got = OverlayText(by_default), got_off = OverlayText(off);
  if (got != want) std::printf("  got:\n%s", got.c_str());
  CHECK(got == want);
  CHECK(got_off == want);
}

// load_extra: a retail-slot suit and two extras, no second table: all three load (the extras need no entry in an archive),
// and BuildOverlays with the block serves all of them in one overlay.
static void TestLoadExtra() {
  PutBackNoSecond put_back;
  World w;
  FakeGuest g;
  const std::string text = "doax2-suits 1\nconverter test\n" +
                           w.Line("suit 5 own:7 269 270 509 510 vks_ch_d 0", "ka", 1) +
                           w.Line("suit 13 append 1640 1641 543 544 vay_cs_x 0", "xa", 3) +
                           w.Line("suit 0 append 2318 2319 - - vti_cs_y 0", "xt", 5);
  WriteText(w.import / "manifest.txt", text);
  CHECK(doa4::file_rows::Installed().count == 0);  // precondition
  {
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.problem.empty() && s.suits.size() == 3 && s.skipped.empty());
    if (s.suits.size() == 3) {
      CHECK(s.suits[0].suit.body_tpr == 269 && s.suits[1].suit.body_tpr == 1640 && s.suits[2].suit.body_tpr == 2318);
      CHECK(SourceHolds(s.suits[1].tpr, w.files["xa.tpr"]) && SourceHolds(s.suits[1].cat, w.files["xa.cat"]));
      CHECK(SourceHolds(s.suits[2].tpr, w.files["xt.tpr"]) && SourceHolds(s.suits[2].cat, w.files["xt.cat"]));
    }
    std::string error;
    const Overlays overlays = BuildOverlays(s, w.game, g.guest, &error, {}, true);
    CHECK(error.empty() && overlays.size() == 1 && BlockEntryCount(overlays) == 753);
    CHECK(BlockHolds(overlays, 65, w.files["ka.tpr"]) && BlockHolds(overlays, 66, w.files["ka.cat"]));
    CHECK(BlockHolds(overlays, 73, w.files["xa.tpr"]) && BlockHolds(overlays, 74, w.files["xa.cat"]));
    CHECK(BlockHolds(overlays, 751, w.files["xt.tpr"]) && BlockHolds(overlays, 752, w.files["xt.cat"]));
    CHECK(PlaceholdersIn(overlays, 73, 753) == 676);
  }
  {  // the retail suit's entry stopped being an empty slot: the block changes nothing about that recheck
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    PokeEntry(w.game / "chrone.afs", 66, 4, 0x00);
    std::string error;
    CHECK(BuildOverlays(s, w.game, g.guest, &error, {}, true).empty());
    CHECK(error == "chrone.afs changed since the import was checked (entry 66)");
  }
  {  // a retail suit on a filled slot is still skipped, the extras load
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.suits.size() == 2 && s.skipped.size() == 1);
    CHECK(SkippedAt(s, 0) == "vks_ch_d c0: file 270 (entry 66 of chrone.afs) is not an empty costume slot (it holds data)");
    if (s.suits.size() == 2) CHECK(s.suits[0].suit.body_tpr == 1640 && s.suits[1].suit.body_tpr == 2318);
  }
  // A second table that puts the extras' files on filled entries, and archives that are not there: an extra suit asks neither.
  const uint32_t table = 0x50000000;
  for (uint32_t i = 0; i < extra::kFiles; ++i) {
    const std::vector<uint8_t> row = doa4::file_rows::RowBytes(4, uint16_t(i % 128));
    for (uint32_t b = 0; b < 4; ++b) g.guest.write(table + 4 * i + b, row[b]);
  }
  doa4::file_rows::Install({table, extra::kFiles});
  Write(w.game / "chrtwo.afs", DistinctArchive(128, {}));
  {
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.suits.size() == 2 && s.skipped.size() == 1);
  }
  std::error_code ec;
  for (const char* name : {"chrone.afs", "chrtwo.afs", "chrthree.afs"}) fs::remove(w.game / name, ec);
  {
    const ImportStatus s = LoadImport(w.import, w.game, g.guest);
    CHECK(s.suits.size() == 2 && s.skipped.size() == 1);
    CHECK(SkippedAt(s, 0) == "vks_ch_d c0: chrone.afs is missing or not an AFS archive");
  }
}

// load_extra_bad_sha: an extra suit's files keep their size and SHA-1 checks: one changed byte, same size, in either file.
static void TestLoadExtraBadSha() {
  World w;
  FakeGuest g;
  const std::string text = "doax2-suits 1\nconverter test\n" +
                           w.Line("suit 5 own:7 269 270 509 510 vks_ch_d 0", "ka", 1) +
                           w.Line("suit 13 append 1640 1641 543 544 vay_cs_x 0", "xa", 3) +
                           w.Line("suit 0 append 1642 1643 - - vti_cs_y 0", "xt", 5);
  WriteText(w.import / "manifest.txt", text);
  for (const char* name : {"xa.tpr", "xa.cat"}) {
    std::vector<uint8_t> changed = w.files[name];
    changed[100] ^= 1;
    Write(w.import / name, changed);
    {
      const ImportStatus s = LoadImport(w.import, w.game, g.guest);
      CHECK(s.problem.empty() && s.suits.size() == 2 && s.skipped.size() == 1);
      CHECK(SkippedAt(s, 0) == "vay_cs_x c0: " + std::string(name) + " does not match its checksum");
      if (s.suits.size() == 2) CHECK(s.suits[0].suit.body_tpr == 269 && s.suits[1].suit.body_tpr == 1642);
    }
    Write(w.import / name, w.files[name]);  // put back for the next one
  }
  std::vector<uint8_t> longer = w.files["xa.cat"];
  longer.push_back(0);
  Write(w.import / "xa.cat", longer);
  const ImportStatus s = LoadImport(w.import, w.game, g.guest);
  CHECK(s.suits.size() == 2 && s.skipped.size() == 1);
  CHECK(SkippedAt(s, 0) == "vay_cs_x c0: xa.cat is 701 bytes, the manifest says 700");
}

// mark_empty_extra: after Apply, over the block's overlay and with the block's second table, a model whose extra files the
// block holds is not marked and one whose files it does not hold is. Every retail entry is data, so only the block's can mark.
static void TestMarkEmptyExtra() {
  PutBackNoSecond put_back;
  World w;
  FakeGuest g;
  WriteSlotArchives(w, {});
  const LoadedSuit a = HandSuit("vks_xx_a", 1640, 1641, Content(71, 5000), Content(73, 700));
  const LoadedSuit b = HandSuit("vks_xx_b", 1642, 1643, Content(75, 5000), Content(77, 700));
  std::vector<Suit> suits = {a.suit, b.suit};
  for (Suit& s : suits) {
    s.character = 5;
    s.part_tpr = 509;
    s.part_cat = 510;
  }
  uint32_t next_block = 0x40000000;
  const doa4::costumes::ApplyResult applied = doa4::costumes::Apply(
      g.guest,
      [&](uint32_t size) {
        const uint32_t block = next_block;
        next_block += (size + 31) / 32 * 32;
        return block;
      },
      suits);
  CHECK(applied.applied.size() == 2 && applied.errors.empty() && applied.guard.records[5] == 33);  // models 31 and 32
  const uint32_t table = 0x50000000;
  const std::vector<uint8_t> rows = extra::SecondTable();
  for (size_t i = 0; i < rows.size(); ++i) g.guest.write(table + uint32_t(i), rows[i]);
  const auto marks = [&](const std::vector<LoadedSuit>& held) {
    ImportStatus status;
    status.suits = held;
    std::string error;
    const Overlays overlays = BuildOverlays(status, w.game, g.guest, &error, {}, true);
    CHECK(error.empty() && BlockEntryCount(overlays) == 753);
    doa4::costumes::GuardState state = applied.guard;
    CHECK(MarkEmptySlots(&state, g.guest, w.game, overlays).empty());
    return MarksOf(state);
  };
  doa4::file_rows::Install({table, extra::kFiles});
  CHECK((marks({}) == Marks{{5, 31}, {5, 32}}));  // precondition: neither held, both marked
  CHECK((marks({a}) == Marks{{5, 32}}));
  CHECK((marks({b}) == Marks{{5, 31}}));
  CHECK(marks({a, b}).empty());
  doa4::file_rows::Install({});  // the control: no second table, no location for 1640 and up
  CHECK(marks({}).empty());
}

// The first 34 picks' body pairs (the ones on the game's own slots): file numbers, and where the image's file table puts
// them (archive and the .tpr's entry; the .cat is the next entry). From the slot strings in
// the author's picks catalogue (a JSON file, not in this repository); numbers only, no game bytes.
struct Pick {
  uint16_t tpr, cat;
  const char* archive;
  uint32_t entry;
};
static const Pick kPicks[] = {
    {269, 270, "chrone.afs", 65},   {271, 272, "chrone.afs", 67},   {273, 274, "chrone.afs", 69},
    {349, 350, "chrtwo.afs", 72},   {275, 276, "chrone.afs", 71},   {211, 212, "chrone.afs", 7},
    {235, 236, "chrone.afs", 31},   {481, 482, "chrthree.afs", 76}, {347, 348, "chrtwo.afs", 70},
    {345, 346, "chrtwo.afs", 68},   {245, 246, "chrone.afs", 41},   {321, 322, "chrtwo.afs", 44},
    {319, 320, "chrtwo.afs", 42},   {335, 336, "chrtwo.afs", 58},   {343, 344, "chrtwo.afs", 66},
    {381, 382, "chrtwo.afs", 104},  {367, 368, "chrtwo.afs", 90},   {373, 374, "chrtwo.afs", 96},
    {375, 376, "chrtwo.afs", 98},   {295, 296, "chrtwo.afs", 18},   {285, 286, "chrtwo.afs", 8},
    {365, 366, "chrtwo.afs", 88},   {383, 384, "chrtwo.afs", 106},  {355, 356, "chrtwo.afs", 78},
    {353, 354, "chrtwo.afs", 76},   {351, 352, "chrtwo.afs", 74},   {463, 464, "chrthree.afs", 58},
    {465, 466, "chrthree.afs", 60}, {385, 386, "chrtwo.afs", 108},  {407, 408, "chrthree.afs", 2},
    {225, 226, "chrone.afs", 21},   {431, 432, "chrthree.afs", 26}, {449, 450, "chrthree.afs", 44},
    {451, 452, "chrthree.afs", 46},
};

// Against the real archives: every one of the first 34 picks' body files is an empty slot (16 bytes of
// 0x77) where the file table says, no two picks share an entry, and the 16-byte entries of the
// three archives are exactly the 68 + 1 the filler rule was derived from.
static void CheckRealPicks(const fs::path& game, const doa4::GuestBytes& guest) {
  struct Real {
    std::shared_ptr<doa4::afs::FileSource> source;
    std::optional<doa4::afs::Toc> toc;
  };
  std::map<std::string, Real> real;
  for (const char* name : {"chrone.afs", "chrtwo.afs", "chrthree.afs"}) {
    Real r;
    r.source = doa4::afs::FileSource::Open(game / name);
    if (r.source) r.toc = doa4::afs::ReadToc(*r.source, nullptr);
    real[name] = r;
  }
  // Whether entry `entry` of `name` is 16 bytes, all kFiller (false when anything is unreadable).
  const auto IsEmptySlot = [&](const std::string& name, uint32_t entry) {
    const Real& r = real[name];
    if (!r.source || !r.toc || entry >= r.toc->count || r.toc->sizes[entry] != 16) return false;
    uint8_t bytes[16];
    if (!r.source->Read(r.toc->offsets[entry], bytes, sizeof bytes)) return false;
    for (uint8_t b : bytes) {
      if (b != kFiller) return false;
    }
    return true;
  };
  CHECK(std::size(kPicks) == 34);
  std::set<std::pair<std::string, uint32_t>> seen;
  for (const Pick& p : kPicks) {
    const auto t = doa4::costumes::FileLocation(guest, p.tpr);
    const auto c = doa4::costumes::FileLocation(guest, p.cat);
    const bool placed = t && c && std::string(t->archive) == p.archive && std::string(c->archive) == p.archive &&
                        t->entry == p.entry && c->entry == p.entry + 1;
    const bool empty = IsEmptySlot(p.archive, p.entry) && IsEmptySlot(p.archive, p.entry + 1);
    const bool fresh = seen.insert({p.archive, p.entry}).second & seen.insert({p.archive, p.entry + 1}).second;
    if (!placed || !empty || !fresh) std::printf("  (pick %u/%u in %s entry %u)\n", p.tpr, p.cat, p.archive, p.entry);
    CHECK(placed);
    CHECK(empty);
    CHECK(fresh);
  }
  CHECK(seen.size() == 68);
  // The 16-byte entries: 17 in chrone (16 filler + entry 0), 38 in chrtwo, 14 in chrthree, all
  // filler but chrone's entry 0.
  const struct {
    const char* name;
    uint32_t sixteen, filler;
  } want[] = {{"chrone.afs", 17, 16}, {"chrtwo.afs", 38, 38}, {"chrthree.afs", 14, 14}};
  for (const auto& wnt : want) {
    uint32_t sixteen = 0, filler = 0;
    const Real& r = real[wnt.name];
    if (r.toc) {
      for (uint32_t i = 0; i < r.toc->count; ++i) {
        if (r.toc->sizes[i] != 16) continue;
        ++sixteen;
        filler += IsEmptySlot(wnt.name, i) ? 1u : 0u;
      }
    }
    CHECK(sixteen == wnt.sixteen && filler == wnt.filler);
  }
  CHECK(!IsEmptySlot("chrone.afs", 0) && real["chrone.afs"].toc && real["chrone.afs"].toc->sizes[0] == 16);
}

// ---- Fix round 1 (F1), against the real archives ----

// The game's lookup sub_82526B78 (the same helper as costumes_host_test.cpp's GameLookup, read from
// .19.cpp:39404-39472): the variant is raised to at least 0 and lowered to var[costume] - 1; index
// = sum of var[0..costume) + variant; model 0 when the index is outside [0, len - 1].
static uint32_t GameLookup(const FakeGuest& g, uint32_t c, uint32_t costume, uint32_t variant) {
  const uint32_t var = g.guest.ReadBe32(0x82C34928 + 4 * c), list = g.guest.ReadBe32(0x82C348C0 + 4 * c);
  const int last = int(g.guest.Read(var + costume)) - 1;
  int v = int(variant);
  if (v < 0) v = 0;
  if (last < v) v = last;
  int sum = 0;
  for (uint32_t k = 0; k < costume; ++k) sum += g.guest.Read(var + k);
  const int index = sum + v;
  if (index < 0 || index > int(g.guest.Read(0x82C348A4 + c)) - 1) return 0;
  return g.guest.Read(list + uint32_t(index));
}

// The 14 own suits of an import (the `suit <char> own:<model>` lines of its manifest = the rows of kRows in
// doa4_suits_picks.h that are not kAppend; every other row, extras included, is appended): (character, model).
// Kasumi's (5, 9) is not one: vks_on_o is appended because her model 9 draws nothing (picks.h).
static const std::pair<uint32_t, uint32_t> kOwnSuits[] = {
    {5, 7}, {5, 8}, {21, 4}, {10, 2}, {10, 9}, {10, 13}, {7, 4},
    {20, 2}, {20, 3}, {12, 7}, {12, 0}, {12, 3}, {12, 4}, {1, 5}};

// The census: every (character, model) of the UNPATCHED image whose body .tpr or .cat is an empty
// slot in the game's own archives (68 slots of 0x77: 16 in chrone, 38 in chrtwo, 14 in chrthree).
// Taken from the run below and agreed by an independent script that reads the archives' TOCs and
// the image's tables with its own parser. 14 are the own suits' models; the other 22 share a slot with a
// suit: (5, 9), whose files (273/274) vks_on_o's appended record reads, and 21 dummy models (Kasumi's
// (23, 7..9) share (5, 7..9)'s files, and so on).
static const std::pair<uint32_t, uint32_t> kCensus[] = {
    {0, 3},   {1, 5},   {2, 4},   {3, 4},   {5, 7},   {5, 8},   {5, 9},   {6, 4},   {7, 4},
    {10, 1},  {10, 2},  {10, 9},  {10, 13}, {10, 14}, {10, 15}, {10, 16}, {10, 17}, {10, 18},
    {10, 19}, {11, 4},  {12, 0},  {12, 3},  {12, 4},  {12, 7},  {12, 8},  {12, 9},  {14, 1},
    {17, 1},  {18, 7},  {19, 0},  {20, 2},  {20, 3},  {21, 4},  {23, 7},  {23, 8},  {23, 9}};

static void PrintMarks(const char* what, const Marks& marks) {
  std::printf("%s (%zu):", what, marks.size());
  for (const auto& [c, m] : marks) std::printf(" (%u,%u)", c, m);
  std::printf("\n");
}

// MarkEmptySlots on the real archives and the image's real tables, read-only.
static void CheckRealMarks(const fs::path& game) {
  FakeGuest g;
  // (a) No overlays: the game's own archives.
  doa4::costumes::GuardState state = doa4::costumes::ReadGuardState(g.guest);
  const std::string note = MarkEmptySlots(&state, g.guest, game, {});
  const Marks census = MarksOf(state);
  PrintMarks("real census, no overlays", census);
  CHECK(note.empty());
  const Marks pinned(std::begin(kCensus), std::end(kCensus));
  CHECK(pinned.size() == 36 && census == pinned);
  CHECK(census.count({5, 7}));  // Kasumi model 7: her own suit's slot
  for (const auto& own : kOwnSuits) CHECK(census.count(own));
  CHECK(Marks(std::begin(kOwnSuits), std::end(kOwnSuits)).size() == 14);
  // NO model a player can reach through the game's own lookup (any costume below max, any variant)
  // is marked: marking one would change the unmodified game. Characters 22 and 23 keep their list
  // outside the image (0x831A649F, not a costume list in the image: costumes::CheckSuit refuses
  // it too), so what their lookup returns cannot be read here and they are not walked.
  Marks reachable;
  for (uint32_t c = 0; c < 25; ++c) {
    const uint32_t var = g.guest.ReadBe32(0x82C34928 + 4 * c), list = g.guest.ReadBe32(0x82C348C0 + 4 * c);
    const auto in_image = [](uint32_t a) { return a >= 0x82000000 && a < 0x83000000; };
    if (!in_image(var) || !in_image(list)) continue;
    for (uint32_t costume = 0; costume < g.guest.Read(0x82C34888 + c); ++costume) {
      for (uint32_t variant = 0; variant < std::max<uint32_t>(g.guest.Read(var + costume), 1); ++variant) {
        reachable.insert({c, GameLookup(g, c, costume, variant)});
      }
    }
  }
  CHECK(reachable.size() == 168);  // (the same population an independent script walked)
  Marks reachable_and_marked;
  for (const auto& r : reachable) {
    if (census.count(r)) reachable_and_marked.insert(r);
  }
  PrintMarks("reachable and marked (must be none)", reachable_and_marked);
  CHECK(reachable_and_marked.empty());
}

// With a real import (DOA4_SUITS_IMPORT_DIR=<that folder>): the all34 one, or one of all 58 (X040 Task 10c: the 24 extra
// suits' files are in the block, which the overlays then hold and the second table, installed here, gives a place; no retail
// slot is theirs, so every number below is the same for both). The overlays serve the 34 suits'
// files, so the models that read those slots are no longer empty. None of the 14 own suits' models
// stays marked; every census model whose body file is one of the 68 replaced entries goes (the 14
// own models and the 22 that share their slots); the guard on Apply's tables marks none,
// and marks the 20 appended records of rows 0-33 when the overlays are left out.
static void CheckRealMarksWithImport(const fs::path& game, const fs::path& import) {
  PutBackNoSecond put_back;
  FakeGuest g;
  const ImportStatus s = LoadImport(import, game, g.guest);
  const bool block = s.suits.size() == 58;
  CHECK(s.problem.empty() && s.skipped.empty() && (s.suits.size() == 34 || block));
  const size_t extras = size_t(std::count_if(s.suits.begin(), s.suits.end(), [](const LoadedSuit& l) {
    return extra::IsExtraPair(l.suit.body_tpr, l.suit.body_cat);
  }));
  CHECK(extras == (block ? 24u : 0u));
  std::printf("  real import: %zu suits, %zu of them extra\n", s.suits.size(), extras);
  Marks own;
  Slots replaced;
  for (const LoadedSuit& l : s.suits) {
    if (l.suit.own_model >= 0) own.insert({l.suit.character, uint32_t(l.suit.own_model)});
    for (uint32_t file : {uint32_t(l.suit.body_tpr), uint32_t(l.suit.body_cat)}) {
      if (const auto loc = doa4::costumes::FileLocation(g.guest, file)) replaced.insert({loc->archive, loc->entry});
    }
  }
  PrintMarks("  own models of the import", own);
  CHECK(own == Marks(std::begin(kOwnSuits), std::end(kOwnSuits)));  // the literal above is the manifest's
  CHECK(replaced.size() == 68);
  std::string error;
  const Overlays overlays = BuildOverlays(s, game, g.guest, &error, {}, block);
  CHECK(error.empty() && overlays.size() == 3);
  CHECK(BlockEntryCount(overlays) == (block ? 697u : 73u));
  doa4::costumes::GuardState state = doa4::costumes::ReadGuardState(g.guest);
  CHECK(MarkEmptySlots(&state, g.guest, game, overlays).empty());
  const Marks after = MarksOf(state);
  const Marks census(std::begin(kCensus), std::end(kCensus));
  const Marks served = Expected(g, replaced);  // the models that read a replaced entry
  Marks want;
  for (const auto& m : census) {
    if (!served.count(m)) want.insert(m);
  }
  PrintMarks("real census, all58 overlays", after);
  CHECK(after == want);
  for (const auto& m : own) CHECK(!after.count(m));
  CHECK(census.size() - after.size() == 36 && after.empty());  // every census model reads a slot a suit fills
  // On the patched tables (what SetUpSuits marks): the appended models are served too.
  FakeGuest h;
  const ImportStatus s2 = LoadImport(import, game, h.guest);
  std::string error2;
  const Overlays overlays2 = BuildOverlays(s2, game, h.guest, &error2, {}, block);
  if (block) {
    const uint32_t table = 0x50000000;
    const std::vector<uint8_t> rows = extra::SecondTable();
    for (size_t i = 0; i < rows.size(); ++i) h.guest.write(table + uint32_t(i), rows[i]);
    doa4::file_rows::Install({table, extra::kFiles});
  }
  uint32_t next_block = 0x40000000;
  const doa4::costumes::ApplyResult applied = doa4::costumes::Apply(
      h.guest,
      [&](uint32_t size) {
        const uint32_t block = next_block;
        next_block += (size + 31) / 32 * 32;
        return block;
      },
      SuitsOf(s2));
  CHECK(error2.empty() && applied.applied.size() == s.suits.size() && applied.errors.empty());
  doa4::costumes::GuardState with = applied.guard, without = applied.guard;
  CHECK(MarkEmptySlots(&with, h.guest, game, overlays2).empty());
  CHECK(MarkEmptySlots(&without, h.guest, game, {}).empty());
  PrintMarks("patched tables, all58 overlays", MarksOf(with));
  CHECK(MarksOf(with).empty());
  // the census plus the 20 appended records of rows 0-33 (no overlay: still empty slots; vks_on_o's is one, see kOwnSuits);
  // the extras' entries are past the archive's end, so MarkEmptySlots skips them
  std::printf("  marked without overlays: %zu (census %zu)\n", MarksOf(without).size(), census.size());
  CHECK(MarksOf(without).size() == 36 + 20);
}

// Task 5, on the game's own avt.afs (read-only): one colour-sized extra (3,758,080 bytes, Alpha's body tpr's size) in entry
// 373 builds an overlay that keeps the archive's entry count and entry 0 at 0x1800, puts every entry before 373 where the
// game's file has it, and serves a sample of the other entries as the game's bytes.
static void CheckRealAvtOverlay(const fs::path& game) {
  const std::shared_ptr<doa4::afs::FileSource> original = doa4::afs::FileSource::Open(game / "avt.afs");
  CHECK(original != nullptr);
  if (!original) return;
  std::string why;
  const std::optional<doa4::afs::Toc> toc = doa4::afs::ReadToc(*original, &why);
  CHECK(toc && toc->count == 700 && toc->offsets[0] == 0x1800);
  if (!toc || toc->count != 700) return;
  FakeGuest g;
  const std::vector<uint8_t> colour = Content(71, 3758080);
  std::string error;
  const auto overlays = BuildOverlays(ImportStatus{}, game, g.guest, &error, {{"avt.afs", {{373, Bytes(colour)}}}});
  CHECK(error.empty() && overlays.size() == 1 && overlays.count("avt.afs") == 1);
  if (!overlays.count("avt.afs")) return;
  const doa4::afs::Overlay& o = *overlays.at("avt.afs");
  CHECK(o.original_size() == original->size());
  CHECK(o.entry_offset(0) == 0x1800 && EntryHolds(overlays, "avt.afs", 373, colour));
  size_t moved = 0;
  for (uint32_t i = 0; i < 373; ++i) moved += o.entry_offset(i) == toc->offsets[i] ? 0 : 1;
  CHECK(moved == 0);
  for (const uint32_t i : {0u, 1u, 372u, 374u, 379u, 699u}) {
    std::vector<uint8_t> want(toc->sizes[i]);
    CHECK(original->Read(toc->offsets[i], want.data(), want.size()));
    CHECK(EntryHolds(overlays, "avt.afs", i, want));
  }
  std::printf("real avt.afs: %u entries, entry 0 at %#x, entry 373 overlaid (%llu bytes)\n", toc->count, toc->offsets[0],
              static_cast<unsigned long long>(o.entry_size(373)));
}

// Optional: the same checks against the REAL archives (DOA4_SUITS_GAME_DIR=<the DOA4 folder with
// chrone.afs, chrtwo.afs and chrthree.afs>, opened read-only). The fake archives above say the
// image's file table points at 16-byte placeholders of 0x77; this says the game's own archives
// agree.
static void TestRealGameFolder() {
  wchar_t dir[1024];
  const DWORD len = GetEnvironmentVariableW(L"DOA4_SUITS_GAME_DIR", dir, DWORD(std::size(dir)));
  if (len == 0 || len >= std::size(dir)) {
    std::printf("real game folder: SKIPPED (DOA4_SUITS_GAME_DIR unset)\n");
    return;
  }
  const fs::path game(dir);
  World w;
  FakeGuest g;
  const std::string text = "doax2-suits 1\nconverter test\n" +
                           w.Line("suit 5 own:7 269 270 509 510 vks_ch_d 0", "ka", 1) +
                           w.Line("suit 13 append 275 276 543 544 vay_cs_b 0", "ay", 3) +
                           w.Line("suit 15 append 355 356 545 546 vls_cs_h 0", "li", 5);
  WriteText(w.import / "manifest.txt", text);
  {
    const ImportStatus s = LoadImport(w.import, game, g.guest);
    CHECK(s.problem.empty() && s.skipped.empty() && s.suits.size() == 3);
    std::string error;
    const auto overlays = BuildOverlays(s, game, g.guest, &error);
    CHECK(error.empty() && overlays.size() == 2);
    CHECK(EntryHolds(overlays, "chrone.afs", 65, w.files["ka.tpr"]) &&
          EntryHolds(overlays, "chrone.afs", 72, w.files["ay.cat"]) &&
          EntryHolds(overlays, "chrtwo.afs", 79, w.files["li.cat"]));
  }
  // The real chrone.afs has the entry count the extra swimsuits' block is built on, and the block goes over it.
  {
    const auto chrone = doa4::afs::FileSource::Open(game / "chrone.afs");
    const std::optional<doa4::afs::Toc> toc = chrone ? doa4::afs::ReadToc(*chrone, nullptr) : std::nullopt;
    CHECK(toc && toc->count == extra::kRetailEntries && toc->count == 73);
    std::string error;
    const Overlays block = BuildOverlays(ImportStatus{}, game, g.guest, &error, {}, true);
    CHECK(error.empty() && block.size() == 1);
    CHECK(BlockEntryCount(block) == 753 && PlaceholdersIn(block, 73, 753) == 680);
    std::printf("real chrone.afs: %u entries, %u with the extra block\n", toc ? toc->count : 0u, BlockEntryCount(block));
  }
  // A pair that is real data in the game (Ayane's head-part files, chrthree 138/139) is refused
  // as a body. Its head part is her own (543/544, one of her records' pairs), so the head-part
  // check passes and it is the slot check that speaks.
  WriteText(w.import / "manifest.txt",
            "doax2-suits 1\nconverter test\n" + w.Line("suit 13 append 543 544 543 544 vay_cs_x 0", "az", 9));
  {
    const ImportStatus real = LoadImport(w.import, game, g.guest);
    CHECK(real.suits.empty() && real.skipped.size() == 1 &&
          SkippedAt(real, 0) ==
              "vay_cs_x c0: file 543 (entry 138 of chrthree.afs) is not an empty costume slot (2394112 bytes)");
  }
  // File 204 (chrone entry 0) is exactly 16 bytes, but of data (00 00 00 01 and zeros): not a slot.
  WriteText(w.import / "manifest.txt",
            "doax2-suits 1\nconverter test\n" + w.Line("suit 1 append 204 205 - - vxx_cs_z 0", "d4", 11));
  {
    const ImportStatus data = LoadImport(w.import, game, g.guest);
    CHECK(data.suits.empty() && data.skipped.size() == 1 &&
          SkippedAt(data, 0) ==
              "vxx_cs_z c0: file 204 (entry 0 of chrone.afs) is not an empty costume slot (it holds data)");
  }
  CheckRealPicks(game, g.guest);
  CheckRealMarks(game);
  CheckRealAvtOverlay(game);
  wchar_t import_dir[1024];
  const DWORD import_len = GetEnvironmentVariableW(L"DOA4_SUITS_IMPORT_DIR", import_dir, DWORD(std::size(import_dir)));
  if (import_len == 0 || import_len >= std::size(import_dir)) {
    std::printf("real import folder: SKIPPED (DOA4_SUITS_IMPORT_DIR unset)\n");
  } else {
    CheckRealMarksWithImport(game, fs::path(import_dir));
  }
}

// ---- Task 5: the compiled picks, what makes two imports the same, and the files this PC holds ----

// "" when `suits` (a manifest's, in its order) name the compiled table: every field but the file sizes and hashes.
static std::string DifferenceFromPicks(const std::vector<Suit>& suits) {
  const std::vector<Suit> picks = PickSuits();
  if (suits.size() != picks.size()) return "count " + std::to_string(suits.size());
  for (size_t i = 0; i < picks.size(); ++i) {
    const Suit& a = suits[i];
    const Suit& p = picks[i];
    const std::string at = "line " + std::to_string(i) + " (" + a.Label() + "): ";
    if (a.character != p.character) return at + "character";
    if (a.own_model != p.own_model) return at + "own_model";
    if (a.body_tpr != p.body_tpr || a.body_cat != p.body_cat) return at + "body";
    if (a.part_tpr != p.part_tpr || a.part_cat != p.part_cat) return at + "part";
    if (a.design != p.design) return at + "design";
    if (a.colour != p.colour) return at + "colour";
    if (a.tpr.name != p.tpr.name || a.cat.name != p.cat.name) return at + "file name";
  }
  return "";
}

static void TestPicksTable() {
  const std::vector<Suit> picks = PickSuits();
  CHECK(picks.size() == 367);
  // A real manifest's rules hold for the table: ParseManifest refuses a repeated file, placeholder or label.
  Manifest m;
  m.converter = "picks";
  for (Suit s : picks) {
    s.tpr.size = 1;
    s.tpr.sha1 = std::string(40, 'a');
    s.cat.size = 1;
    s.cat.sha1 = std::string(40, 'b');
    m.suits.push_back(s);
  }
  const ParseResult parsed = ParseManifest(FormatManifest(m));
  CHECK(parsed.manifest.has_value());
  if (parsed.manifest) CHECK(DifferenceFromPicks(parsed.manifest->suits).empty());
  // Nothing is claimed about a file the table does not know.
  for (const Suit& s : picks) CHECK(s.tpr.size == 0 && s.cat.size == 0 && s.tpr.sha1.empty() && s.cat.sha1.empty());
  // The fixture list above (kPicks, from picks.json's slot strings) agrees on the body pairs.
  std::map<std::pair<uint16_t, uint16_t>, int> slots;
  for (const Pick& p : kPicks) ++slots[{p.tpr, p.cat}];
  size_t found = 0;
  for (const Suit& s : picks) found += slots.count({s.body_tpr, s.body_cat});
  // The first 31 (the 34 of kPicks without Hitomi's vks_wi_b, Kokoro's vhe_on_c and Tina's vls_on_b, retired 2026-12-23); the
  // other 336 are in the extra block (20 X040 + 228 Wave 1 + 41 Wave 2 + 19 Wave 3 + 28 Wave 4).
  CHECK(found == 31);
  size_t in_block = 0;
  for (const Suit& s : picks) in_block += extra::IsExtraPair(s.body_tpr, s.body_cat);
  CHECK(in_block == 336);
  // Per girl, as the full 367-suit catalogue has them (Wave 4: Hitomi +5, Lei Fang +2, Kokoro, Ayane and Lisa +7 each).
  std::map<int, int> per;
  for (const Suit& s : picks) ++per[s.character];
  CHECK(per[5] == 41 && per[13] == 48 && per[21] == 41 && per[10] == 51 && per[7] == 39 && per[15] == 34 &&
        per[20] == 37 && per[12] == 35 && per[1] == 41);
  // Pinned for a run with no real manifest: the SHA-1 of the table's own lines (the 51 legacy rows, the 339 before Wave 4,
  // which it may only add to, then all 367, computed outside this program from the header's rows). The first two were
  // computed outside this program, from the 346-row table's lines (whose own pins, 9d58585c... for 58 rows and a8ac250b...
  // for 346, that computation reproduced) with the seven retired suits' lines taken out: no other line changed.
  std::string lines51, lines339, lines;
  for (size_t i = 0; i < picks.size(); ++i) {
    const std::string line = FormatSuitLine(picks[i]);
    if (i < 51) lines51 += line;
    if (i < 339) lines339 += line;
    lines += line;
  }
  CHECK(doa4::gamefiles::Sha1Hex(lines51.data(), lines51.size()) == "7c04e9ebcb0eb5aeb8c4f57691162523e0d7024c");
  CHECK(doa4::gamefiles::Sha1Hex(lines339.data(), lines339.size()) == "2766d9f0ae847b71799da6ba40a4bbe50edeaa47");
  CHECK(doa4::gamefiles::Sha1Hex(lines.data(), lines.size()) == "98b46120679837df8722024cd72fc9b2800fb779");
  // The instrument can see each field: one change each, every one named.
  const std::vector<Suit> base = picks;
  CHECK(DifferenceFromPicks(base).empty());
  const auto seen = [&](auto&& change) {
    std::vector<Suit> v = base;
    change(v[2]);
    return !DifferenceFromPicks(v).empty();
  };
  CHECK(seen([](Suit& s) { s.character = 6; }));
  CHECK(seen([](Suit& s) { s.own_model = 9; }));
  CHECK(seen([](Suit& s) { s.body_tpr = 1; }));
  CHECK(seen([](Suit& s) { s.body_cat = 1; }));
  CHECK(seen([](Suit& s) { s.part_tpr = 1; }));
  CHECK(seen([](Suit& s) { s.part_cat = 1; }));
  CHECK(seen([](Suit& s) { s.design = "x"; }));
  CHECK(seen([](Suit& s) { s.colour = 1; }));
  CHECK(seen([](Suit& s) { s.tpr.name = "x"; }));
  CHECK(seen([](Suit& s) { s.cat.name = "x"; }));
}

// picks_extra_rows (X040 Task 10c): rows 0-33 are the base commit's (8d24422, copied by script from git show, not from the
// table under test), so no existing costume moves; rows 34-57 are appended records on files 1640 + 2i and 1641 + 2i, with
// the head part pairs, girls, designs and colours of the recon table the files were numbered by. The seven rows of another
// girl's suit (retired 2026-12-23) stay written out here, marked by kRetiredHere: the check walks the table past them, so it
// also shows that taking them out moved no other suit's file number.
static const picks::Row kOldRows[] = {
    {5, 7, 269, 270, 509, 510, "vks_ch_d", 0},
    {5, 8, 271, 272, 509, 510, "vks_cs_a", 0},
    {5, -1, 273, 274, 509, 510, "vks_on_o", 0},
    {5, -1, 349, 350, 509, 510, "vks_hn_i", 0},
    {13, -1, 275, 276, 543, 544, "vay_cs_b", 0},
    {13, -1, 211, 212, 543, 544, "vay_on_k", 0},
    {13, -1, 235, 236, 543, 544, "vay_sk_d", 0},
    {21, 4, 481, 482, 559, 560, "vht_cs_f", 0},
    {21, -1, 347, 348, 559, 560, "vht_sp_h", 0},
    {21, -1, 345, 346, 559, 560, "vht_on_e", 0},
    {21, -1, 245, 246, 559, 560, "vks_wi_b", 0},
    {10, 2, 321, 322, 569, 570, "vco_cs_i", 0},
    {10, -1, 319, 320, 569, 570, "vco_sk_c", 0},
    {10, 9, 335, 336, 569, 570, "vhe_on_c", 0},
    {10, 13, 343, 344, 569, 570, "vco_ch_f", 0},
    {7, 4, 295, 296, 585, 586, "vhe_cm_a", 0},
    {7, -1, 285, 286, 591, 592, "vhe_on_d", 0},
    {7, -1, 365, 366, 591, 592, "vhe_sk_a", 0},
    {7, -1, 383, 384, 589, 590, "vhe_dl_l", 0},
    {15, -1, 355, 356, 545, 546, "vls_cs_h", 0},
    {15, -1, 353, 354, 545, 546, "vls_on_j", 1},
    {15, -1, 351, 352, 545, 546, "vls_sp_a", 0},
    {20, 2, 463, 464, 557, 558, "vcr_cs_g", 0},
    {20, 3, 465, 466, 557, 558, "vcr_on_n", 0},
    {20, -1, 385, 386, 557, 558, "vcr_ch_e", 0},
    {20, -1, 407, 408, 557, 558, "vcr_cm_c", 0},
    {12, 7, 381, 382, 517, 518, "vle_cs_c", 0},
    {12, 0, 367, 368, 517, 518, "vle_on_i", 2},
    {12, 3, 373, 374, 517, 518, "vle_sk_h", 0},
    {12, 4, 375, 376, 517, 518, "vle_dl_a", 0},
    {1, 5, 225, 226, kNoPart, kNoPart, "vtn_cs_e", 0},
    {1, -1, 431, 432, kNoPart, kNoPart, "vtn_ch_i", 0},
    {1, -1, 449, 450, kNoPart, kNoPart, "vtn_sh_c", 0},
    {1, -1, 451, 452, kNoPart, kNoPart, "vls_on_b", 1},
};
static const struct {
  uint8_t character;
  uint16_t part_tpr, part_cat;
  const char* design;
  int colour;
} kExtraRows[] = {
    {5, 509, 510, "vks_sp_d", 0},
    {5, 509, 510, "vks_ch_d", 1},
    {5, 509, 510, "vle_hn_a", 0},
    {21, 559, 560, "vht_sh_g", 2},
    {21, 559, 560, "vht_on_e", 3},
    {10, 569, 570, "vco_sh_f", 0},
    {10, 569, 570, "vhe_on_l", 0},
    {10, 569, 570, "vco_ch_f", 1},
    {10, 569, 570, "vco_ch_f", 2},
    {7, 591, 592, "vhe_on_l", 2},
    {7, 585, 586, "vhe_cm_a", 1},
    {7, 591, 592, "vhe_cs_d", 0},
    {15, 545, 546, "vay_wi_c", 1},
    {15, 545, 546, "vls_tk_a", 2},
    {15, 545, 546, "vls_tk_a", 1},
    {20, 557, 558, "vcr_sp_c", 0},
    {20, 557, 558, "vcr_hn_c", 0},
    {20, 557, 558, "vtn_on_m", 1},
    {12, 517, 518, "vle_tk_c", 1},
    {12, 517, 518, "vle_sh_b", 1},
    {12, 517, 518, "vle_sh_b", 2},
    {1, kNoPart, kNoPart, "vtn_on_y", 0},
    {1, kNoPart, kNoPart, "vtn_sp_e", 2},
    {1, kNoPart, kNoPart, "vtn_tk_b", 1},
};
static const struct {
  int character;
  const char* design;
  int colour;
} kRetiredHere[] = {{21, "vks_wi_b", 0}, {10, "vhe_on_c", 0}, {1, "vls_on_b", 1}, {5, "vle_hn_a", 0},
                    {10, "vhe_on_l", 0}, {15, "vay_wi_c", 1}, {20, "vtn_on_m", 1}};
static bool RetiredHere(int character, const std::string& design, int colour) {
  for (const auto& r : kRetiredHere) {
    if (r.character == character && design == r.design && r.colour == colour) return true;
  }
  return false;
}
static void TestPicksExtraRows() {
  static_assert(std::size(kOldRows) == 34 && std::size(kExtraRows) == 24 && std::size(kRetiredHere) == 7);
  const size_t rows = std::size(picks::kRows);
  CHECK(rows == 367);  // picks_extra_rows (31 retail + 20 X040 + 228 Wave 1 + 41 Wave 2 + 19 Wave 3 + 28 Wave 4)
  size_t old_same = 0, extra_same = 0, wave12_ok = 0, retired = 0;
  size_t at = 0;  // the table's row; kOldRows and kExtraRows also hold the retired ones, which it has not
  for (size_t i = 0; i < 34 && at < rows; ++i) {
    const picks::Row& o = kOldRows[i];
    if (RetiredHere(o.character, o.design, o.colour)) {
      ++retired;
      continue;
    }
    const picks::Row& r = picks::kRows[at];
    const bool same = r.character == o.character && r.own_model == o.own_model && r.body_tpr == o.body_tpr &&
                      r.body_cat == o.body_cat && r.part_tpr == o.part_tpr && r.part_cat == o.part_cat &&
                      std::string(r.design) == o.design && r.colour == o.colour;
    if (!same) std::printf("  (picks_extra_rows: row %zu, %s, is not the base commit's)\n", at, r.design);
    old_same += same;
    ++at;
  }
  CHECK(at == 31);
  for (size_t i = 0; i < 24 && at < rows; ++i) {
    const auto& e = kExtraRows[i];
    if (RetiredHere(e.character, e.design, e.colour)) {
      ++retired;
      continue;
    }
    const picks::Row& r = picks::kRows[at];
    const bool same = r.character == e.character && r.own_model == -1 && r.body_tpr == 1640 + 2 * i &&
                      r.body_cat == 1641 + 2 * i && r.part_tpr == e.part_tpr && r.part_cat == e.part_cat &&
                      std::string(r.design) == e.design && r.colour == e.colour;
    if (!same) std::printf("  (picks_extra_rows: row %zu, %s c%d, differs)\n", at, r.design, r.colour);
    extra_same += same;
    ++at;
  }
  CHECK(at == 51 && retired == 7);
  for (size_t i = 51; i < rows; ++i) {
    const picks::Row& r = picks::kRows[i];
    const uint16_t want_tpr = uint16_t(1688 + 2 * (i - 51));
    const bool ok = r.own_model == -1 && r.body_tpr == want_tpr && r.body_cat == want_tpr + 1 &&
                    extra::IsExtraPair(r.body_tpr, r.body_cat);
    wave12_ok += ok;
  }
  std::printf("picks_extra_rows: %zu/31 old rows, %zu/20 extra rows, %zu/316 Wave 1-4 rows\n", old_same, extra_same, wave12_ok);
  CHECK(old_same == 31);     // picks_extra_rows
  CHECK(extra_same == 20);   // picks_extra_rows
  CHECK(wave12_ok == 316);   // Wave 1-4 rows (files 1688..2319)
}

// The user's two rules of 2026-12-23. A suit in the table is on the girl whose code its design starts with, and the seven
// that were not are exactly picks::kRetired, so an old import's copies are recognised. The one exception is DOAX2's own:
// it sells the Chinese dress and the sailor uniform to every girl, one file per body type, named for one girl of it.
// kShared is the shop table's list of who else wears which file (items 228-232 and 203-204), and its rows are the last
// ones, in this order, each file name ending in the wearer's code.
static const struct {
  int character;
  const char *design, *wearer;
  int colours;
} kShared[] = {
    {13, "vks_on_p", "vay", 5}, {13, "vks_sk_f", "vay", 2},  // Ayane: Kasumi's body type
    {21, "vle_on_i", "vht", 5},                             // Hitomi: Lei Fang's
    {10, "vle_on_i", "vco", 5}, {10, "vht_sk_k", "vco", 2},  // Kokoro: Lei Fang's and Hitomi's
    {15, "vhe_on_r", "vls", 5}, {15, "vhe_sk_i", "vls", 2},  // Lisa: Helena's
    {12, "vht_sk_k", "vle", 2},                             // Lei Fang: Hitomi's
};
static void TestPicksOnlyHerOwn() {
  const std::map<int, std::string> prefix = {{5, "vks"}, {13, "vay"}, {21, "vht"}, {10, "vco"}, {7, "vhe"},
                                             {15, "vls"}, {20, "vcr"}, {12, "vle"}, {1, "vtn"}};
  size_t own = 0;
  for (size_t i = 0; i < std::size(picks::kRows); ++i) {
    const picks::Row& r = picks::kRows[i];
    CHECK(!picks::IsRetired(r.character, r.design, r.colour));
    if (i >= 339) continue;
    const auto it = prefix.find(r.character);
    const bool ok = it != prefix.end() && std::string(r.design).substr(0, 3) == it->second;
    if (!ok) std::printf("  (picks_only_her_own: charId %d has %s c%d)\n", r.character, r.design, r.colour);
    own += ok;
  }
  CHECK(own == 339);
  size_t at = 339, shared = 0;
  for (const auto& w : kShared) {
    CHECK(prefix.at(w.character) == w.wearer);
    for (int c = 0; c < w.colours; ++c, ++at) {
      CHECK(at < std::size(picks::kRows));
      if (at >= std::size(picks::kRows)) return;
      const picks::Row& r = picks::kRows[at];
      const bool ok = r.character == w.character && std::string(r.design) == w.design && r.colour == c && r.file_tag &&
                      std::string(r.file_tag) == w.wearer;
      if (!ok) std::printf("  (picks_only_her_own: row %zu is charId %d %s c%d)\n", at, r.character, r.design, r.colour);
      shared += ok;
      // The design's own girl has the same colour, under the file name with no wearer's code.
      size_t owner = 0;
      for (const picks::Row& o : picks::kRows) {
        owner += prefix.at(o.character) == std::string(w.design).substr(0, 3) && std::string(o.design) == w.design &&
                 o.colour == c && !o.file_tag;
      }
      CHECK(owner == 1);
    }
  }
  CHECK(shared == 28 && at == std::size(picks::kRows));
  std::set<std::string> names;  // no two suits share a file name
  for (const Suit& s : PickSuits()) names.insert(s.tpr.name);
  CHECK(names.size() == 367);
  CHECK(std::size(picks::kRetired) == 7);
  for (const auto& r : kRetiredHere) {
    CHECK(picks::IsRetired(uint32_t(r.character), r.design, r.colour));
    CHECK(!picks::IsRetired(uint32_t(r.character), r.design, r.colour + 1));  // another colour of it is not
    CHECK(!picks::IsRetired(6, r.design, r.colour));                          // nor the suit on another girl
  }
}

// The order inside a girl's DOAX2 list, bottom up: sailor uniform, Chinese dress, animal suit; the rest above, class
// kSwimsuit. Every girl has exactly one of each, the animal suits written out here from the suits' own pictures.
static void TestPicksListClasses() {
  using picks::ListClass;
  CHECK(ListClass::kSwimsuit < ListClass::kAnimal && ListClass::kAnimal < ListClass::kChineseDress &&
        ListClass::kChineseDress < ListClass::kSailor);
  struct Want {
    int character;
    const char *animal, *dress, *sailor;
  };
  const Want want[] = {
      {5, "vks_cs_a", "vks_on_p", "vks_sk_f"},  // Kasumi: rabbit
      {13, "vay_cs_b", "vks_on_p", "vks_sk_f"},  // Ayane: raccoon dog
      {21, "vht_cs_f", "vle_on_i", "vht_sk_k"},  // Hitomi: bear
      {10, "vco_cs_i", "vle_on_i", "vht_sk_k"},  // Kokoro: fox
      {7, "vhe_cs_d", "vhe_on_r", "vhe_sk_i"},  // Helena: white cat
      {15, "vls_cs_h", "vhe_on_r", "vhe_sk_i"},  // Lisa: leopard
      {20, "vcr_cs_g", "vcr_on_u", "vcr_sk_l"},  // Christie: grey leopard
      {12, "vle_cs_c", "vle_on_i", "vht_sk_k"},  // Lei Fang: panda
      {1, "vtn_cs_e", "vtn_on_s", "vtn_sk_j"},  // Tina: black cat
  };
  for (const Want& w : want) {
    std::map<ListClass, std::set<std::string>> has;
    for (const picks::Row& r : picks::kRows) {
      if (r.character == w.character) has[picks::ListClassOf(r.design)].insert(r.design);
    }
    const auto only = [](const char* d) { return std::set<std::string>{d}; };
    CHECK(has[ListClass::kAnimal] == only(w.animal));
    CHECK(has[ListClass::kChineseDress] == only(w.dress));
    CHECK(has[ListClass::kSailor] == only(w.sailor));
    CHECK(has[ListClass::kSwimsuit].size() >= 9);
  }
  CHECK(picks::ListClassOf("vco_cs_j") == ListClass::kSwimsuit);  // a "cs" suit that is no animal
  CHECK(picks::ListClassOf("vtn_on_m") == ListClass::kSwimsuit);  // Tina's bunny-girl suit
}

// Env-gated, as the disc's checks are: DOA4_SUITS_MANIFEST_REAL=<a real import's manifest.txt>.
static void TestPicksAgainstRealManifest() {
  const char* path = std::getenv("DOA4_SUITS_MANIFEST_REAL");
  if (!path) {
    std::printf("real manifest: SKIPPED (DOA4_SUITS_MANIFEST_REAL unset)\n");
    return;
  }
  const std::vector<uint8_t> bytes = ReadAll(path);
  const std::string text(bytes.begin(), bytes.end());
  const ParseResult parsed = ParseManifest(text);
  CHECK(parsed.manifest.has_value());
  if (!parsed.manifest) return;
  const std::string diff = DifferenceFromPicks(parsed.manifest->suits);
  if (!diff.empty()) std::printf("the manifest differs from the picks: %s\n", diff.c_str());
  CHECK(diff.empty());
  std::printf("real manifest: %zu suits compared with the picks\n", parsed.manifest->suits.size());
}

// A real manifest line for pick `i`, with these file contents.
static Suit PickWithFiles(size_t i, const std::vector<uint8_t>& tpr, const std::vector<uint8_t>& cat) {
  Suit s = PickSuits()[i];
  s.tpr.size = tpr.size();
  s.tpr.sha1 = Sha(tpr);
  s.cat.size = cat.size();
  s.cat.sha1 = Sha(cat);
  return s;
}

static ImportStatus StatusOf(std::vector<Suit> suits) {
  ImportStatus st;
  st.folder = true;
  for (Suit& s : suits) st.suits.push_back({std::move(s), nullptr, nullptr});
  return st;
}

static void TestImportChecksum() {
  const std::vector<uint8_t> a = Content(1, 64), b = Content(2, 64), c = Content(3, 64);
  const Suit s0 = PickWithFiles(0, a, b), s1 = PickWithFiles(1, a, c), s2 = PickWithFiles(2, b, c);
  const std::string whole = ImportChecksum(StatusOf({s0, s1, s2}));
  CHECK(whole.size() == 40);
  CHECK(ImportChecksum(StatusOf({})).empty());  // no import is the empty text SuitSessionOf reads as none
  // The same: the line order and the converter are not part of it (the session's order comes from the picks).
  CHECK(ImportChecksum(StatusOf({s2, s0, s1})) == whole);
  // Not the same: any suit's bytes, or a suit this PC could not load (the spec: a changed or missing file counts as a different import).
  CHECK(ImportChecksum(StatusOf({s0, s1})) != whole);
  Suit other = s2;
  other.cat.sha1 = std::string(40, 'f');
  CHECK(ImportChecksum(StatusOf({s0, s1, other})) != whole);
  other = s2;
  other.tpr.size += 1;
  CHECK(ImportChecksum(StatusOf({s0, s1, other})) != whole);
  // Its input is the suit lines, whatever else the manifest holds: a suit the picks do not list is not in a session, so not in the hash.
  Suit stranger = s2;
  stranger.design = "vzz_xx_x";
  CHECK(!IsPick(stranger));
  CHECK(ImportChecksum(StatusOf({s0, s1, s2, stranger})) == whole);
  CHECK(ImportChecksum(StatusOf({stranger})).empty());
  // The right label on other numbers is not that pick either.
  for (const auto& change : std::vector<std::function<void(Suit&)>>{[](Suit& s) { s.own_model = 3; }, [](Suit& s) { s.body_tpr = 5; },
                                                                    [](Suit& s) { s.body_cat = 5; }, [](Suit& s) { s.part_tpr = 5; },
                                                                    [](Suit& s) { s.part_cat = 5; }, [](Suit& s) { s.character = 6; },
                                                                    [](Suit& s) { s.colour = 3; }}) {
    Suit bent = s0;
    change(bent);
    CHECK(!IsPick(bent));
  }
  CHECK(IsPick(s0));
  CHECK(IsPick(s2));
}

// picks_checksum (X040 Task 10c): an extra suit is part of what makes two imports the same: (a) the first 31, (b) those and
// extra 31, (c) those and extras 31 and 32 are three checksums, and (c) with extra 32 left out is (b). Every value comes from
// the code under test; only equality and inequality are asserted.
static void TestPicksChecksum() {
  const bool have = PickSuits().size() >= 33;
  CHECK(have);  // picks_checksum: the table holds extra suits
  if (!have) return;
  const auto held = [](size_t i) { return PickWithFiles(i, Content(int(300 + 2 * i), 64), Content(int(301 + 2 * i), 64)); };
  std::vector<Suit> a;
  for (size_t i = 0; i < 31; ++i) a.push_back(held(i));
  std::vector<Suit> b = a, c = a;
  b.push_back(held(31));
  c.push_back(held(31));
  c.push_back(held(32));
  std::set<std::string> hashes;  // precondition: no two files of the fixture hold the same bytes
  for (const Suit& s : c) hashes.insert({s.tpr.sha1, s.cat.sha1});
  CHECK(hashes.size() == 66);
  const std::string sa = ImportChecksum(StatusOf(a)), sb = ImportChecksum(StatusOf(b)), sc = ImportChecksum(StatusOf(c));
  CHECK(sa.size() == 40 && sb.size() == 40 && sc.size() == 40);
  CHECK(sa != sb);  // picks_checksum: an extra suit more
  CHECK(sb != sc);  // picks_checksum: one more, or left out
  CHECK(sa != sc);
  std::vector<Suit> without = c;
  without.pop_back();
  CHECK(ImportChecksum(StatusOf(without)) == sb);  // picks_checksum: the same lines, the same checksum
}

// A session: SessionFiles leaves the loaded suits that are picks; the tables come from the picks whatever this PC holds; a model
// whose file this PC lacks is an empty slot to the guard, so the load request goes to her first costume.
static void TestSessionFilesAndGuard() {
  World w;  // every entry of the fake archives an empty slot
  FakeGuest with_files, no_files;
  const std::vector<uint8_t> a = Content(21, 4096), b = Content(22, 2048);
  // the import: one real pick (Ayane's vay_on_k, append) and one suit the picks do not list
  const size_t pick_index = 5;
  Suit in_picks = PickWithFiles(pick_index, a, b);
  CHECK(in_picks.design == "vay_on_k" && in_picks.character == 13 && in_picks.own_model == -1);
  Manifest m;
  m.converter = "t";
  m.suits.push_back(in_picks);
  Suit outsider = PickWithFiles(0, b, a);
  outsider.design = "vzz_xx_x";
  outsider.tpr.name = "vzz_xx_x_0.tpr";
  outsider.cat.name = "vzz_xx_x_0.cat";
  m.suits.push_back(outsider);
  Write(w.import / in_picks.tpr.name, a);
  Write(w.import / in_picks.cat.name, b);
  Write(w.import / outsider.tpr.name, b);
  Write(w.import / outsider.cat.name, a);
  WriteText(w.import / "manifest.txt", FormatManifest(m));
  ImportStatus s = LoadImport(w.import, w.game, with_files.guest);
  CHECK(s.suits.size() == 2);
  const std::vector<LoadedSuit> files = SessionFiles(s);
  CHECK(files.size() == 1);
  if (files.size() == 1) CHECK(files[0].suit.Label() == "vay_on_k c0");
  s.suits = files;
  std::string error;
  const Overlays overlays = BuildOverlays(s, w.game, with_files.guest, &error);
  CHECK(error.empty() && overlays.size() == 1);

  const auto build = [](FakeGuest& g) {
    uint32_t next_block = 0x40000000;
    return doa4::costumes::Apply(
        g.guest,
        [&](uint32_t size) {
          const uint32_t block = next_block;
          next_block += (size + 31) / 32 * 32;
          return block;
        },
        doa4::costumes::Fitting(g.guest, PickSuits(), nullptr));
  };
  const doa4::costumes::ApplyResult ra = build(with_files), rb = build(no_files);
  CHECK(with_files.bytes == no_files.bytes);  // the tables, byte for byte, whatever each PC holds
  CHECK(ra.applied.size() == 367 && rb.applied.size() == 367);

  doa4::costumes::GuardState ga = ra.guard, gb = rb.guard;
  CHECK(MarkEmptySlots(&ga, with_files.guest, w.game, overlays).empty());
  CHECK(MarkEmptySlots(&gb, no_files.guest, w.game, {}).empty());
  uint32_t ayane_model = 0xFF;
  for (const auto& ap : ra.applied) {
    if (ap.label == "vay_on_k c0") ayane_model = ap.model;
  }
  CHECK(ayane_model != 0xFF);
  // The PC with the file loads the suit; the PC without sends that request to her first costume.
  CHECK(!ga.empty_slot[13].contains(ayane_model));
  CHECK(gb.empty_slot[13].contains(ayane_model));
  const auto first = [](FakeGuest& g, uint32_t c) { return uint32_t(g.guest.Read(g.guest.ReadBe32(doa4::costumes::kListTable + 4 * c))); };
  CHECK(doa4::costumes::DecideLoad(&ga, with_files.guest, 13, ayane_model).use == ayane_model);
  CHECK(doa4::costumes::DecideLoad(&gb, no_files.guest, 13, ayane_model).use == first(no_files, 13));
  CHECK(doa4::costumes::DecideLoad(&gb, no_files.guest, 13, ayane_model).rule == doa4::costumes::GuardRule::kEmptySlot);
}

// Vanilla lobby LoadImport invariance (X041 + X044 Wave 1 + Wave 2): LoadImport(..., /*suit_split_override=*/true) on
// an untouched retail FakeGuest (kSplitTable[5/12/13/20] retail) accepts Kasumi (0xD53000), Lei Fang (0xD53000), Ayane
// (0x967000), and Christie (0xD53000) suits without modifying kSplitTable and produces the exact same ImportChecksum as
// when WriteSuitSplits was called.
static void TestLoadImportKasumiSplitOverride() {
  World w;
  WriteText(w.import / "manifest.txt",
            "doax2-suits 1\nconverter test\n" +
                w.Line("suit 5 own:7 269 270 509 510 vks_ch_d 0", "vks_ch_d_0", 1) +
                w.LineSized("suit 5 append 1640 1641 509 510 vks_sp_d 0", "vks_sp_d_0", 7, 0xD53000, 0x10000) +
                w.LineSized("suit 12 append 1688 1689 517 518 vle_on_i 4", "vle_on_i_4", 9, 0xD53000, 0x10000) +
                w.LineSized("suit 13 append 1690 1691 543 544 vay_dl_f 3", "vay_dl_f_3", 11, 0x967000, 0x10000) +
                w.LineSized("suit 20 append 1670 1671 557 558 vcr_sk_l 0", "vcr_sk_l_0", 13, 0xD53000, 0x10000));
  FakeGuest retail_no_override;
  const auto bytes_before = retail_no_override.bytes;
  const ImportStatus s_default = LoadImport(w.import, w.game, retail_no_override.guest);
  CHECK(s_default.suits.size() == 1 && s_default.skipped.size() == 4);
  CHECK(SkippedAt(s_default, 0) == "vks_sp_d c0: the model file is 0xD53000 bytes, over her budget of 0xA00000");

  FakeGuest retail_override;
  const auto override_before = retail_override.bytes;
  const ImportStatus s_override = LoadImport(w.import, w.game, retail_override.guest, /*suit_split_override=*/true);
  CHECK(s_override.suits.size() == 5 && s_override.skipped.empty());
  CHECK(retail_override.bytes == override_before);
  CHECK(retail_override.guest.ReadBe32(doa4::costumes::kSplitTable + 8 * doa4::costumes::kKasumiCharacter) == 0xA00000u);
  CHECK(retail_override.guest.ReadBe32(doa4::costumes::kSplitTable + 8 * doa4::costumes::kLeifangCharacter) == 0xC00000u);
  CHECK(retail_override.guest.ReadBe32(doa4::costumes::kSplitTable + 8 * doa4::costumes::kAyaneCharacter) == 0x900000u);
  CHECK(retail_override.guest.ReadBe32(doa4::costumes::kSplitTable + 8 * doa4::costumes::kChristieCharacter) == 0xC40000u);

  FakeGuest patched_split;
  doa4::costumes::WriteSuitSplits(patched_split.guest);
  CHECK(patched_split.guest.ReadBe32(doa4::costumes::kSplitTable + 8 * doa4::costumes::kKasumiCharacter) == 0xE00000u);
  CHECK(patched_split.guest.ReadBe32(doa4::costumes::kSplitTable + 8 * doa4::costumes::kLeifangCharacter) == 0xE00000u);
  CHECK(patched_split.guest.ReadBe32(doa4::costumes::kSplitTable + 8 * doa4::costumes::kAyaneCharacter) == 0xE00000u);
  CHECK(patched_split.guest.ReadBe32(doa4::costumes::kSplitTable + 8 * doa4::costumes::kChristieCharacter) == 0xE00000u);
  const ImportStatus s_patched = LoadImport(w.import, w.game, patched_split.guest);
  CHECK(s_patched.suits.size() == 5 && s_patched.skipped.empty());

  const std::string cksum_default = ImportChecksum(s_default);
  const std::string cksum_override = ImportChecksum(s_override);
  const std::string cksum_patched = ImportChecksum(s_patched);
  CHECK(!cksum_override.empty());
  CHECK(cksum_override == cksum_patched);
  CHECK(cksum_override != cksum_default);
  CHECK(retail_no_override.bytes == bytes_before);
}

// Sparse mock afs::Source returning a constant fill byte without allocating memory.
class SparseFillSource final : public doa4::afs::Source {
 public:
  SparseFillSource(uint64_t size, uint8_t fill) : size_(size), fill_(fill) {}
  uint64_t size() const override { return size_; }
  bool Read(uint64_t offset, void* dst, size_t n) const override {
    if (offset > size_ || n > size_ - offset) return false;
    if (n) std::memset(dst, fill_, n);
    return true;
  }

 private:
  uint64_t size_;
  uint8_t fill_;
};

static void TestExtraBlockRange680() {
  CHECK(extra::kFiles == 680);
  CHECK(extra::IsExtraPair(1688, 1689));
  CHECK(extra::IsExtraPair(2262, 2263) && extra::IsExtraPair(2264, 2265));  // the block's old end is inside it
  CHECK(extra::IsExtraPair(2318, 2319));
  CHECK(!extra::IsExtraPair(2320, 2321));
  CHECK(extra::SecondTable().size() == 680 * 4);
  // The accessories' own files start after the block.
  CHECK(extra::kDynamicDefaultFirst == 2320 && extra::kFirst + extra::kFiles == extra::kDynamicDefaultFirst);
}

static void TestPicksFileTag() {
  const picks::Row untagged{21, picks::kAppend, 245, 246, 559, 560, "vks_wi_b", 0};
  const picks::Row tagged{5, picks::kAppend, 1688, 1689, 509, 510, "vks_wi_b", 0, "vks"};
  CHECK(untagged.file_tag == nullptr);
  CHECK(tagged.file_tag != nullptr && std::string(tagged.file_tag) == "vks");
  CHECK(picks::MatchesFileName("vks_wi_b_0.tpr", untagged.design, untagged.colour, untagged.file_tag, ".tpr"));
  CHECK(!picks::MatchesFileName("vks_wi_b_0_vks.tpr", untagged.design, untagged.colour, untagged.file_tag, ".tpr"));
  CHECK(picks::MatchesFileName("vks_wi_b_0_vks.tpr", tagged.design, tagged.colour, tagged.file_tag, ".tpr"));
  CHECK(picks::MatchesFileName("vks_wi_b_0_vks.cat", tagged.design, tagged.colour, tagged.file_tag, ".cat"));
  CHECK(!picks::MatchesFileName("vks_wi_b_0.tpr", tagged.design, tagged.colour, tagged.file_tag, ".tpr"));
  CHECK(!picks::MatchesFileName("vks_wi_b_0_vks.cat", tagged.design, tagged.colour, tagged.file_tag, ".tpr"));
  // IsPick rejects a suit whose file name does not match the pick's expected name.
  Suit s = PickSuits()[0];
  CHECK(IsPick(s));
  s.tpr.name = "vks_ch_d_0_vks.tpr";
  CHECK(!IsPick(s));
  s = PickSuits()[0];
  s.cat.name = "vks_ch_d_0_vks.cat";
  CHECK(!IsPick(s));
}

// MarkEmptySlots must inspect active overlays through their 64-bit entry table, not through 32-bit afs::ReadToc:
// past 4 GiB the TOC offset wraps to `entry_offset & 0xFFFFFFFF`, which here points into non-0x77 data.
static void TestMarkEmptySlotsPast4GiB() {
  PutBackNoSecond put_back;
  World w;
  WriteSlotArchives(w, {});  // all 73 retail entries of chrone.afs are 32 bytes of data

  // Append 40 sparse 128 MiB-minus-1-sector entries filled with 0xAA (> 5 GiB total), followed by a 16-byte 0x77
  // placeholder pair (entries 113, 114) and a real-data pair (entries 115, 116) past 4 GiB.
  std::vector<doa4::afs::Appended> appended;
  const auto filler = std::make_shared<SparseFillSource>(134215680ull, 0xAA);
  for (int i = 0; i < 40; ++i) appended.push_back({filler});
  appended.push_back({nullptr});  // entry 113: 16 x 0x77 placeholder past 4 GiB
  appended.push_back({nullptr});  // entry 114: 16 x 0x77 placeholder past 4 GiB
  appended.push_back({Bytes(Content(91, 3000))});  // entry 115: real data past 4 GiB
  appended.push_back({Bytes(Content(92, 700))});   // entry 116: real data past 4 GiB

  std::string error;
  const auto original = doa4::afs::FileSource::Open(w.game / "chrone.afs");
  const std::shared_ptr<const doa4::afs::Overlay> grown =
      original ? doa4::afs::Overlay::Build(original, {}, std::move(appended), &error) : nullptr;
  CHECK(grown != nullptr && error.empty() && grown->entry_count() == 117);
  if (!grown) return;

  const uint64_t off113 = grown->entry_offset(113);
  const uint64_t off114 = grown->entry_offset(114);
  const uint64_t off115 = grown->entry_offset(115);
  CHECK(off113 >= 0x100000000ull && off114 >= 0x100000000ull && off115 >= 0x100000000ull);

  // Fixture precondition: the real 64-bit offset holds 16 x 0x77, while the truncated 32-bit offset holds 0xAA.
  uint8_t real_bytes[16]{}, wrapped_bytes[16]{};
  CHECK(grown->Read(off113, real_bytes, sizeof real_bytes));
  CHECK(grown->Read(off113 & 0xFFFFFFFFull, wrapped_bytes, sizeof wrapped_bytes));
  bool real_is_placeholder = true, wrapped_is_data = true;
  for (size_t i = 0; i < 16; ++i) {
    real_is_placeholder = real_is_placeholder && real_bytes[i] == kFiller;
    wrapped_is_data = wrapped_is_data && wrapped_bytes[i] == 0xAA;
  }
  CHECK(real_is_placeholder && wrapped_is_data);

  // Wire a minimal guest with two Kasumi models pointing at files 1640/1641 (entries 113/114) and 1642/1643 (115/116).
  FakeGuest g;
  const uint32_t records_addr = 0x40000000;
  const uint32_t table_addr = 0x50000000;
  const auto put16 = [&](uint32_t at, uint16_t v) {
    g.guest.Write(at, uint8_t(v >> 8));
    g.guest.Write(at + 1, uint8_t(v));
  };
  const auto put32 = [&](uint32_t at, uint32_t v) {
    g.guest.Write(at, uint8_t(v >> 24));
    g.guest.Write(at + 1, uint8_t(v >> 16));
    g.guest.Write(at + 2, uint8_t(v >> 8));
    g.guest.Write(at + 3, uint8_t(v));
  };
  put32(doa4::costumes::kModelTable + 8 * 5 + 4, records_addr);
  put16(records_addr + 0, 1640);
  put16(records_addr + 2, 1641);
  put16(records_addr + 8, 1642);
  put16(records_addr + 10, 1643);
  for (uint32_t i = 0; i < 4; ++i) {
    const std::vector<uint8_t> row = doa4::file_rows::RowBytes(3, uint16_t(113 + i));
    for (uint32_t b = 0; b < 4; ++b) g.guest.Write(table_addr + 4 * i + b, row[b]);
  }
  doa4::file_rows::Install({table_addr, 4});

  doa4::costumes::GuardState state{};
  state.records[5] = 2;
  const Overlays overlays = {{"chrone.afs", grown}};
  const std::string note = MarkEmptySlots(&state, g.guest, w.game, overlays);
  CHECK(note.empty());
  CHECK(state.empty_slot[5].contains(0));   // >4 GiB placeholder marked empty
  CHECK(!state.empty_slot[5].contains(1));  // >4 GiB real data not marked
  CHECK((MarksOf(state) == Marks{{5, 0}}));
}

// Wave 2 (>4 GiB 327-suit + DOA2U virtual chrone.afs overlay): 73 retail entries + 654 suit entries (~3.5 GiB)
// + 100 extra DOA2U entries (~768 MiB) push total archive size well past 0x100000000 (4 GiB). Verifies exact
// byte reads via afs::Overlay::Read at offsets >= 0x100000000 (including sector-straddling slices) and verifies
// MarkEmptySlots classifies a 16-byte 0x77 placeholder at >= 4 GiB as Slot::kEmpty and real data at >= 4 GiB as
// Slot::kHoldsData.
static void TestChroneOverlay327SuitsAndDoa2uPast4GiB() {
  PutBackNoSecond put_back;
  World w;
  WriteSlotArchives(w, {});  // 73 retail chrone.afs entries

  std::vector<doa4::afs::Appended> appended;
  appended.reserve(654 + 100);
  // 327 suit pairs (654 entries): 326 sparse pairs (10 MiB .tpr + 1 MiB .cat = 3,586 MiB) + 1 real final suit pair.
  const auto suit_tpr = std::make_shared<SparseFillSource>(10u * 1024u * 1024u - 2048u, 0xA5);
  const auto suit_cat = std::make_shared<SparseFillSource>(1u * 1024u * 1024u - 2048u, 0x5A);
  for (int i = 0; i < 326; ++i) {
    appended.push_back({suit_tpr});
    appended.push_back({suit_cat});
  }
  const std::vector<uint8_t> suit327_tpr = Content(189, 5000);
  const std::vector<uint8_t> suit327_cat = Content(190, 900);
  appended.push_back({Bytes(suit327_tpr)});  // entry 725 (suit #327 .tpr)
  appended.push_back({Bytes(suit327_cat)});  // entry 726 (suit #327 .cat)

  // 100 DOA2U extra entries (entries 727..826): 96 x 8 MiB (768 MiB -> total > 4.25 GiB) + placeholder pair + real data pair.
  const auto doa2u_filler = std::make_shared<SparseFillSource>(8u * 1024u * 1024u - 2048u, 0xCC);
  for (int i = 0; i < 96; ++i) appended.push_back({doa2u_filler});
  const uint32_t ph_tpr = 73u + 654u + 96u;      // entry 823: 16-byte 0x77 placeholder past 4 GiB
  const uint32_t ph_cat = ph_tpr + 1;            // entry 824: 16-byte 0x77 placeholder past 4 GiB
  const uint32_t data_tpr = ph_tpr + 2;          // entry 825: real multi-sector DOA2U payload past 4 GiB
  const uint32_t data_cat = ph_tpr + 3;          // entry 826: real DOA2U .cat payload past 4 GiB
  const std::vector<uint8_t> doa2u_tpr = Content(191, 4500);
  const std::vector<uint8_t> doa2u_cat = Content(192, 1200);
  appended.push_back({nullptr});
  appended.push_back({nullptr});
  appended.push_back({Bytes(doa2u_tpr)});
  appended.push_back({Bytes(doa2u_cat)});
  CHECK(appended.size() == 754);

  std::string error;
  const auto original = doa4::afs::FileSource::Open(w.game / "chrone.afs");
  const std::shared_ptr<const doa4::afs::Overlay> grown =
      original ? doa4::afs::Overlay::Build(original, {}, std::move(appended), &error) : nullptr;
  CHECK(grown != nullptr && error.empty() && grown->entry_count() == 73u + 754u);
  if (!grown) return;

  CHECK(grown->size() > 0x100000000ull);
  const uint64_t off_ph_tpr = grown->entry_offset(ph_tpr);
  const uint64_t off_ph_cat = grown->entry_offset(ph_cat);
  const uint64_t off_data_tpr = grown->entry_offset(data_tpr);
  const uint64_t off_data_cat = grown->entry_offset(data_cat);
  CHECK(off_ph_tpr >= 0x100000000ull && off_ph_cat >= 0x100000000ull);
  CHECK(off_data_tpr >= 0x100000000ull && off_data_cat >= 0x100000000ull);
  CHECK(grown->entry_size(ph_tpr) == 16 && grown->entry_size(ph_cat) == 16);
  CHECK(grown->entry_size(data_tpr) == doa2u_tpr.size() && grown->entry_size(data_cat) == doa2u_cat.size());

  // Exact reads at offsets >= 0x100000000 via afs::Overlay::Read (full payloads + sector-boundary slice).
  std::vector<uint8_t> got_ph(16, 0), got_tpr(doa2u_tpr.size(), 0), got_cat(doa2u_cat.size(), 0), got_slice(64, 0);
  CHECK(grown->Read(off_ph_tpr, got_ph.data(), got_ph.size()));
  CHECK(got_ph == std::vector<uint8_t>(16, kFiller));
  CHECK(grown->Read(off_data_tpr, got_tpr.data(), got_tpr.size()) && got_tpr == doa2u_tpr);
  CHECK(grown->Read(off_data_cat, got_cat.data(), got_cat.size()) && got_cat == doa2u_cat);
  CHECK(grown->Read(off_data_tpr + 2040, got_slice.data(), got_slice.size()));
  CHECK(std::equal(got_slice.begin(), got_slice.end(), doa2u_tpr.begin() + 2040));

  // Truncated 32-bit offset for ph_tpr points into non-0x77 suit filler in the lower 4 GiB.
  uint8_t wrapped[16]{};
  CHECK(grown->Read(off_ph_tpr & 0xFFFFFFFFull, wrapped, sizeof wrapped));
  bool wrapped_differs = false;
  for (uint8_t b : wrapped) wrapped_differs = wrapped_differs || (b != kFiller);
  CHECK(wrapped_differs);

  // Wire two Kasumi models pointing at entries ph_tpr/ph_cat (placeholder >= 4 GiB) and data_tpr/data_cat (real data >= 4 GiB).
  FakeGuest g;
  const uint32_t records_addr = 0x40000000;
  const uint32_t table_addr = 0x50000000;
  const auto put16 = [&](uint32_t at, uint16_t v) {
    g.guest.Write(at, uint8_t(v >> 8));
    g.guest.Write(at + 1, uint8_t(v));
  };
  const auto put32 = [&](uint32_t at, uint32_t v) {
    g.guest.Write(at, uint8_t(v >> 24));
    g.guest.Write(at + 1, uint8_t(v >> 16));
    g.guest.Write(at + 2, uint8_t(v >> 8));
    g.guest.Write(at + 3, uint8_t(v));
  };
  put32(doa4::costumes::kModelTable + 8 * 5 + 4, records_addr);
  put16(records_addr + 0, 1640);
  put16(records_addr + 2, 1641);
  put16(records_addr + 8, 1642);
  put16(records_addr + 10, 1643);
  const uint16_t mapped[4] = {uint16_t(ph_tpr), uint16_t(ph_cat), uint16_t(data_tpr), uint16_t(data_cat)};
  for (uint32_t i = 0; i < 4; ++i) {
    const std::vector<uint8_t> row = doa4::file_rows::RowBytes(3, mapped[i]);
    for (uint32_t b = 0; b < 4; ++b) g.guest.Write(table_addr + 4 * i + b, row[b]);
  }
  doa4::file_rows::Install({table_addr, 4});

  doa4::costumes::GuardState state{};
  state.records[5] = 2;
  const Overlays overlays = {{"chrone.afs", grown}};
  const std::string note = MarkEmptySlots(&state, g.guest, w.game, overlays);
  CHECK(note.empty());
  CHECK(state.empty_slot[5].contains(0));   // >4 GiB 16-byte 0x77 placeholder -> Slot::kEmpty
  CHECK(!state.empty_slot[5].contains(1));  // >4 GiB real DOA2U payload -> Slot::kHoldsData
  CHECK((MarksOf(state) == Marks{{5, 0}}));
  std::printf("chrone_327_doa2u_gt4gib: entries=%u size=%.2f GiB ph_off=0x%llx data_off=0x%llx\n",
              grown->entry_count(), double(grown->size()) / double(1ull << 30),
              static_cast<unsigned long long>(off_ph_tpr), static_cast<unsigned long long>(off_data_tpr));
}

int main() {
  // Unbuffered: a run that dies mid-way still shows the FAIL lines printed before it.
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  // Fail before the tables are read: an empty guest is enough, with or without the image.
  TestNoFolder();
  TestImportIsAFile();
  TestNoManifest();
  TestConverterWordEmptyWithoutManifest();
  TestConverterWordKeptWhenSuitsFail();  // not image-gated: the only pin of "a manifest whose suits all fail still reports its word"
  TestBadManifest();
  TestManifestSizeLimit();
  TestPicksTable();
  TestPicksExtraRows();
  TestPicksOnlyHerOwn();
  TestPicksListClasses();
  TestPicksAgainstRealManifest();
  TestImportChecksum();
  TestPicksChecksum();
  TestBuildOverlaysExtraOnly();  // no suits: needs no tables
  TestSecondTableRows();  // the extra block (Task 10b): the rows that read no costume table
  TestIsExtraPair();
  TestBlockOnTruthTable();
  TestExtraSuitsHeld();
  TestBlockOverlay();
  TestBlockOverlayTwoSuits();
  TestBlockNoSuitsHeld();
  TestBlockWrongEntryCount();
  TestBlockOffRefused();
  TestExtraBlockRange680();
  TestPicksFileTag();
  TestMarkEmptySlotsPast4GiB();
  TestChroneOverlay327SuitsAndDoa2uPast4GiB();
  std::string why;
  if (const std::optional<doa4_test::CostumeImage> image = doa4_test::LoadCostumeImage(&why)) {
    g_image = &*image;
    TestLoadsTwo();
    TestLoadsPacked();
    TestConverterWordRead();
    TestFingerprintIsCanonical();
    TestKnownChecksums();
    TestBigFiles();
    TestChecksumMismatch();
    TestFileReasons();
    TestMissingAndWrongSize();
    TestFileInUse();
    TestNotAPlaceholder();
    TestPlaceholderEdges();
    TestPlaceholderContent();
    TestEntryBeyondArchive();
    TestArchiveMissing();
    TestTableReasonPropagates();
    TestTableReasonComesFirst();
    TestUnicodeFolder();
    TestUnicodeGameFolder();
    TestBuildOverlays();
    TestThreeArchives();
    TestBuildOverlaysEdges();
    TestBuildOverlaysExtraAndSuits();
    TestBuildOverlaysExtraCollides();
    TestOverlayRecheck();
    TestFailDropsSuits();
    TestFileHeldOpen();
    TestMarkSingleFiles();
    TestMarkEverything();
    TestMarkThroughOverlay();
    TestMarkNoLocation();
    TestMarkEntryPastEnd();
    TestMarkUnreadableArchive();
    TestMarkClearsOldMarks();
    TestMarkAppliedTables();
    TestMarkAppendedEntries();
    TestClassifySlotExposed();
    TestLoadExtra();
    TestLoadExtraBadSha();
    TestBlockOffBytes();
    TestMarkEmptyExtra();
    TestRealGameFolder();
    TestSessionFilesAndGuard();
    TestLoadImportKasumiSplitOverride();
  } else if (doa4_test::ReportNoImage("suits: the sections on the image's costume tables", why)) {
    ++g_checks;
    ++g_failures;
  }
  std::printf("suits: %d checks run\n", g_checks);
  if (g_failures) {
    std::printf("%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("suits: all checks passed\n");
  return 0;
}
