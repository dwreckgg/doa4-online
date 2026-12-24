// Host test for src/doa4_costume_art.h/.cpp and the pack in the program (doa4_costume_art_data.h): the art pack's
// reader, the splice, the making of a costume and what moves on it. The packs are built here, byte by byte from the
// format in doa4_costume_art.h (PackOf, Ops and the ...Section functions, never the code under test), except the one in
// open_reference, which a Python script wrote, and the program's own. No SDK, no socket, no game data; reads
// assets/costume_art/christmas.d4art and, where DOA4_SUITS_GAME_DIR names the game's folder, its chrthree.afs
// (real_files: the proof that the ten costumes come out as the Python program that wrote the pack made them).
#include "../../src/doa4_costume_art.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "../../src/doa4_afs_overlay.h"
#include "../../src/doa4_colourgen.h"
#include "../../src/doa4_costume_art_data.h"
#include "../../src/doa4_costume_art_texture.h"
#include "../../src/doa4_gamefiles.h"
#include "miniz.h"

namespace {
// The allocations that still work before one fails, and with it every later one unless g_fail_once; below 0 none fails.
int g_allocations_left = -1;
bool g_fail_once = false;
bool g_allocation_failed = false;

void* Allocate(size_t size) {
  if (g_allocations_left == 0) {
    g_allocation_failed = true;
    if (g_fail_once) g_allocations_left = -1;
    return nullptr;
  }
  if (g_allocations_left > 0) --g_allocations_left;
  return std::malloc(size ? size : 1);
}
}  // namespace

void* operator new(size_t size) {
  if (void* p = Allocate(size)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }
// miniz's malloc: the runner compiles miniz.c with -Dmalloc=costume_art_test_malloc.
extern "C" void* costume_art_test_malloc(size_t size) { return Allocate(size); }

#if defined(_WIN32)
// Stands in front of bcrypt.dll's function of this name, so that a hash can fail. Elsewhere a hash cannot fail.
static bool g_hash_fails = false;
extern "C" LONG WINAPI BCryptFinishHash(void* hash, unsigned char* digest, ULONG size, ULONG flags) {
  if (g_hash_fails) return static_cast<LONG>(0xC0000001);  // STATUS_UNSUCCESSFUL
  static const auto real = reinterpret_cast<decltype(&BCryptFinishHash)>(
      reinterpret_cast<void*>(GetProcAddress(LoadLibraryA("bcrypt.dll"), "BCryptFinishHash")));
  return real(hash, digest, size, flags);
}
#endif

namespace {

using namespace doa4::costume_art;

int g_checks = 0;
int g_fails = 0;
const char* g_group = "";

void Check(bool ok, const char* expr, int line) {
  ++g_checks;
  if (!ok) {
    ++g_fails;
    std::printf("FAIL %s:%d [%s] : %s\n", __FILE__, line, g_group, expr);
    std::fflush(stdout);
  }
}

#define CHECK(expr) Check(static_cast<bool>(expr), #expr, __LINE__)

// `got` is one of the ...Why results below: the reason of a refusal, or "(...)" when nothing was refused. Each refusal
// is known by its own words, so a fixture refused for another reason fails here.
void CheckRefused(const std::string& got, std::string_view words, int line) {
  ++g_checks;
  if (got.find(words) == std::string::npos) {
    ++g_fails;
    std::printf("FAIL %s:%d [%s] : wanted a refusal with \"%s\", got \"%s\"\n", __FILE__, line, g_group,
                std::string(words).c_str(), got.c_str());
    std::fflush(stdout);
  }
}

#define CHECK_REFUSED(got, words) CheckRefused(got, words, __LINE__)

constexpr uint32_t k64MiB = 67108864;  // the format's limit, written out
constexpr uint32_t kStored = 0x80000000u;

Bytes FromHex(std::string_view hex) {
  const auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'A' + 10; };
  Bytes out;
  for (size_t i = 0; i + 1 < hex.size(); i += 2) {
    out.push_back(static_cast<uint8_t>(digit(hex[i]) * 16 + digit(hex[i + 1])));
  }
  return out;
}

// ---- building a pack ----

void Put32(Bytes* out, size_t at, uint32_t v) {
  for (int i = 0; i < 4; ++i) (*out)[at + static_cast<size_t>(i)] = static_cast<uint8_t>(v >> (8 * i));
}

void Add32(Bytes* out, uint32_t v) {
  out->resize(out->size() + 4);
  Put32(out, out->size() - 4, v);
}

Bytes Zlib(const Bytes& raw) {
  mz_ulong size = mz_compressBound(static_cast<mz_ulong>(raw.size()));
  Bytes z(size);
  CHECK(mz_compress(z.data(), &size, raw.data(), static_cast<mz_ulong>(raw.size())) == MZ_OK);
  z.resize(size);
  return z;
}

Bytes Sha1Of(const Bytes& raw) {
  std::string hex = doa4::gamefiles::Sha1Hex(raw.data(), raw.size());
  for (char& c : hex) c = c >= 'a' ? static_cast<char>(c - 'a' + 'A') : c;
  return FromHex(hex);
}

struct Section {
  std::string name;
  Bytes raw;
  bool stored = false;
  Bytes packed;  // what stands in the file
  Bytes sha1;
};

Section Zipped(std::string name, Bytes raw) {
  Bytes packed = Zlib(raw);
  Bytes sha1 = Sha1Of(raw);
  return {std::move(name), std::move(raw), false, std::move(packed), std::move(sha1)};
}

Section Plain(std::string name, Bytes raw) {
  Bytes sha1 = Sha1Of(raw);
  Bytes packed = raw;
  return {std::move(name), std::move(raw), true, std::move(packed), std::move(sha1)};
}

// Where the fields of table row `i` stand.
constexpr size_t Row(size_t i) { return 12 + 64 * i; }
constexpr size_t kOffset = 32, kPacked = 36, kRaw = 40, kSha1 = 44;

// `gap`: that many zero bytes between the table and the first section.
Bytes PackOf(const std::vector<Section>& sections, size_t gap = 0) {
  Bytes out;
  for (const char c : std::string_view("D4ART001")) out.push_back(static_cast<uint8_t>(c));
  Add32(&out, static_cast<uint32_t>(sections.size()));
  size_t at = Row(sections.size()) + gap;
  for (const Section& s : sections) {
    for (size_t i = 0; i < 32; ++i) out.push_back(i < s.name.size() ? static_cast<uint8_t>(s.name[i]) : uint8_t{0});
    Add32(&out, static_cast<uint32_t>(at) | (s.stored ? kStored : 0u));
    Add32(&out, static_cast<uint32_t>(s.packed.size()));
    Add32(&out, static_cast<uint32_t>(s.raw.size()));
    out.insert(out.end(), s.sha1.begin(), s.sha1.end());
    at += s.packed.size();
  }
  out.resize(out.size() + gap);
  for (const Section& s : sections) out.insert(out.end(), s.packed.begin(), s.packed.end());
  return out;
}

Bytes With32(Bytes pack, size_t at, uint32_t v) {
  Put32(&pack, at, v);
  return pack;
}

Bytes Flipped(Bytes pack, size_t at) {
  pack[at] ^= 0x01;
  return pack;
}

Bytes Counting(size_t n) {
  Bytes out(n);
  for (size_t i = 0; i < n; ++i) out[i] = static_cast<uint8_t>(i);
  return out;
}

// ---- asking the reader ----

std::string OpenWhy(std::span<const uint8_t> file) {
  std::string why;
  if (Pack::Open(file, &why)) return "(opened)";
  return why.empty() ? "(no reason)" : why;
}

std::optional<Bytes> ReadFrom(std::span<const uint8_t> file, std::string_view name) {
  std::string why;
  const auto pack = Pack::Open(file, &why);
  return pack ? pack->Read(name, &why) : std::nullopt;
}

std::string ReadWhy(std::span<const uint8_t> file, std::string_view name) {
  std::string why;
  const auto pack = Pack::Open(file, &why);
  if (!pack) return "(not opened: " + why + ")";
  if (pack->Read(name, &why)) return "(read)";
  return why.empty() ? "(no reason)" : why;
}

bool HasIn(std::span<const uint8_t> file, std::string_view name) {
  std::string why;
  const auto pack = Pack::Open(file, &why);
  return pack && pack->Has(name);
}

// ---- building a splice ----

struct Ops {
  Bytes bytes;
  explicit Ops(uint32_t out_size) { Add32(&bytes, out_size); }
  Ops& U32(uint32_t v) {
    Add32(&bytes, v);
    return *this;
  }
  Ops& Copy(uint32_t offset, uint32_t length) { return U32(length).U32(offset); }
  Ops& New(uint32_t length) { return U32(0x40000000u | length); }
  Ops& Add(uint32_t offset, uint32_t length, const std::vector<uint32_t>& add) {
    U32(0x80000000u | length).U32(offset).U32(static_cast<uint32_t>(add.size()));
    for (const uint32_t v : add) U32(v);
    return *this;
  }
};

std::optional<Bytes> Spliced(const Bytes& source, const Ops& ops, const Bytes& literals = {}) {
  std::string why;
  return Splice(source, ops.bytes, literals, &why);
}

std::string SpliceWhy(std::span<const uint8_t> source, std::span<const uint8_t> ops,
                      std::span<const uint8_t> literals = {}) {
  std::string why;
  if (Splice(source, ops, literals, &why)) return "(spliced)";
  return why.empty() ? "(no reason)" : why;
}

Bytes BigEndian(const std::vector<uint32_t>& words) {
  Bytes out;
  for (const uint32_t w : words) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<uint8_t>(w >> shift));
  }
  return out;
}

// ---- the pack ----

void open_good() {
  g_group = "open_good";
  Bytes text;
  for (int i = 0; i < 1000; ++i) text.push_back(static_cast<uint8_t>("hat and beard "[i % 14]));
  const Bytes numbers = Counting(300);
  // The table is not in the order of the names, and one name starts another.
  const Bytes file = PackOf({Zipped("hat.splice", text), Plain("hat", numbers)});
  CHECK(ReadFrom(file, "hat.splice") == text);
  CHECK(ReadFrom(file, "hat") == numbers);
  CHECK(HasIn(file, "hat.splice"));
  CHECK(HasIn(file, "hat"));
  CHECK(!HasIn(file, "ha"));
  CHECK(!HasIn(file, "hat.splic"));
  CHECK(!HasIn(file, "hat.splice2"));
  CHECK(!HasIn(file, "zebra"));
  CHECK(!HasIn(file, ""));

  // The longest name: 31 characters and one zero byte.
  const std::string longest(31, 'n');
  CHECK(ReadFrom(PackOf({Plain(longest, numbers)}), longest) == numbers);

  // Nothing in it: 12 bytes. Sections of no bytes, the stored one at the very end of the file.
  const Bytes empty = PackOf({});
  CHECK(empty.size() == 12 && OpenWhy(empty) == "(opened)");
  CHECK(!HasIn(empty, "hat"));
  const Bytes none = PackOf({Zipped("zipped", {}), Plain("plain", {})});
  CHECK(ReadFrom(none, "zipped") == Bytes{});
  CHECK(ReadFrom(none, "plain") == Bytes{});

  // The largest section.
  const Bytes large(k64MiB);
  CHECK(ReadFrom(PackOf({Zipped("large", large)}), "large") == large);
}

// Written by a Python script from the format alone (struct, zlib, hashlib): an outside reading of the byte order, the
// offsets and both kinds of section. `same.size` is a zlib stream as long as its raw bytes: only the top bit of the
// offset says stored. The splice (source: the bytes 0 to 255) is copy(16, 6), new 5, add(offset 8, 28 bytes, stride 3:
// 0x10, 0xFFFFFFFF, 0x01020304), new 2, copy(250, 6).
void open_reference() {
  g_group = "open_reference";
  const Bytes file = FromHex(
      "4434415254303031030000007265662E73706C69636500000000000000000000000000000000000000000000CC0000002E000000"
      "340000003997BDD081F015E268D8AE9CFC891F8B8E9512CD7265662E627974657300000000000000000000000000000000000000"
      "00000000FA00008007000000070000006692D16F2AB62A6E6D7A1F4F8FEA64000238FB4373616D652E73697A6500000000000000"
      "0000000000000000000000000000000001010000460000004600000050E4EEC936991CF5BCB7D027690FB5D321E1221678DAD367"
      "606060036201206665607090616068E000B299A162FF81808599899109280752F78B818101007FA8068AA1A2A3A4A5B1B278DAE3"
      "FEC9657A77FD5AD5EBC97FBF3CFB18D239EB544BD33C76F157AFB6953DCEFEBCDAEBC87D698B6D2C4DD2730EB22F5B3B4F324B73"
      "85ADA2E3B48BEB1850000015BB1D87");
  const Bytes same = FromHex(
      "0BF90A35DDAFAD25D763FDF4E6F154899ACA84829E0717EAEAB676E36BF3AB4AC4DF1B38B604821B9CC107A6AD9E196A29A83D21"
      "4196D1AE0000000000000000000000000000");
  CHECK(ReadFrom(file, "same.size") == same);
  const auto ops = ReadFrom(file, "ref.splice");
  const auto literals = ReadFrom(file, "ref.bytes");
  CHECK(literals == FromHex("A1A2A3A4A5B1B2"));
  std::string why;
  const auto out = ops && literals ? Splice(Counting(256), *ops, *literals, &why) : std::nullopt;
  CHECK(out ==
        FromHex("101112131415A1A2A3A4A508090A1B0C0D0E0E111315171415162718191A1A1D1F212320212233B1B2FAFBFCFDFEFF"));
}

void open_refusals() {
  g_group = "open_refusals";
  const Bytes text(500, 't');
  const Section zipped = Zipped("zipped", text);
  const Section plain = Plain("plain", Counting(100));
  const Bytes file = PackOf({zipped, plain});
  const size_t table_end = Row(2);
  CHECK(OpenWhy(file) == "(opened)");

  for (size_t i = 0; i < 8; ++i) CHECK_REFUSED(OpenWhy(Flipped(file, i)), "not a costume art pack");

  // Every shorter file.
  for (size_t n = 0; n < file.size(); ++n) {
    const std::string got = OpenWhy(std::span<const uint8_t>(file).first(n));
    CHECK_REFUSED(got, n < 12 ? "ends inside its head" : n < table_end ? "ends inside its table" : "outside the pack");
  }
  // 0x04000000 rows of 64 bytes are 2^32: no bytes at all in 32-bit numbers.
  CHECK_REFUSED(OpenWhy(With32(file, 8, 0x04000000u)), "ends inside its table");

  // Sections past the end: by one byte in the size, by one in the offset, and by a sum that wraps 32 bits to 16.
  const auto size = static_cast<uint32_t>(zipped.packed.size());
  const auto end = static_cast<uint32_t>(file.size());
  CHECK(OpenWhy(With32(file, Row(0) + kOffset, end - size)) == "(opened)");
  CHECK_REFUSED(OpenWhy(With32(file, Row(0) + kOffset, end - size + 1)), "outside the pack");
  CHECK_REFUSED(OpenWhy(With32(With32(file, Row(0) + kOffset, end - size), Row(0) + kPacked, size + 1)),
                "outside the pack");
  CHECK_REFUSED(OpenWhy(With32(With32(file, Row(0) + kOffset, 0x7FFFFFF0u), Row(0) + kPacked, 0x80000020u)),
                "outside the pack");
  const Bytes none = PackOf({Plain("none", {})});
  CHECK(OpenWhy(none) == "(opened)");
  CHECK_REFUSED(OpenWhy(With32(none, Row(0) + kOffset, static_cast<uint32_t>(none.size() + 1) | kStored)),
                "outside the pack");

  CHECK(OpenWhy(With32(file, Row(0) + kRaw, k64MiB)) == "(opened)");
  CHECK_REFUSED(OpenWhy(With32(file, Row(0) + kRaw, k64MiB + 1)), "larger than 64 MiB");
  CHECK_REFUSED(OpenWhy(With32(file, Row(0) + kRaw, 0xFFFFFFFFu)), "larger than 64 MiB");
  CHECK_REFUSED(OpenWhy(With32(file, Row(1) + kRaw, 99)), "sizes differ");
  CHECK_REFUSED(OpenWhy(With32(file, Row(1) + kRaw, 101)), "sizes differ");

  // 32 characters and no zero byte. The section stands at 256, so the byte behind the name is a zero.
  const Bytes unending = PackOf({Zipped(std::string(32, 'n'), text)}, 256 - Row(1));
  CHECK(unending[Row(0) + kOffset] == 0);
  CHECK_REFUSED(OpenWhy(unending), "without an end");

  CHECK_REFUSED(OpenWhy(PackOf({zipped, zipped})), "two sections");
  CHECK_REFUSED(OpenWhy(PackOf({plain, zipped, Plain("plain", text)})), "two sections");
}

void read_refusals() {
  g_group = "read_refusals";
  const Bytes text(500, 't');
  const Bytes numbers = Counting(100);
  const Section zipped = Zipped("zipped", text);
  const Section plain = Plain("plain", numbers);
  const Bytes file = PackOf({zipped, plain});
  const size_t zipped_at = Row(2);
  const size_t plain_at = zipped_at + zipped.packed.size();
  CHECK(ReadWhy(file, "zipped") == "(read)" && ReadWhy(file, "plain") == "(read)");

  CHECK_REFUSED(ReadWhy(file, "nothing"), "no section");
  CHECK_REFUSED(ReadWhy(file, "zippe"), "no section");
  CHECK_REFUSED(ReadWhy(file, "Plain"), "no section");
  CHECK_REFUSED(ReadWhy(file, ""), "no section");
  CHECK_REFUSED(ReadWhy(PackOf({}), "plain"), "no section");

  // Stored: nothing but the SHA-1 sees a changed byte.
  CHECK_REFUSED(ReadWhy(Flipped(file, plain_at), "plain"), "SHA-1");
  CHECK_REFUSED(ReadWhy(Flipped(file, plain_at + 99), "plain"), "SHA-1");
  for (size_t i = 0; i < 20; ++i) {
    CHECK_REFUSED(ReadWhy(Flipped(file, Row(0) + kSha1 + i), "zipped"), "SHA-1");
  }
  CHECK(ReadWhy(Flipped(file, Row(0) + kSha1), "plain") == "(read)");
  CHECK_REFUSED(ReadWhy(Flipped(file, plain_at - 1), "zipped"), "inflate");  // the last byte of zlib's own checksum
  CHECK_REFUSED(ReadWhy(Flipped(file, zipped_at), "zipped"), "inflate");
  CHECK_REFUSED(ReadWhy(With32(file, Row(0) + kPacked, static_cast<uint32_t>(zipped.packed.size() - 1)), "zipped"),
                "inflate");
  // One byte more: the first of the next section. The stream still inflates to its size and its SHA-1.
  CHECK_REFUSED(ReadWhy(With32(file, Row(0) + kPacked, static_cast<uint32_t>(zipped.packed.size() + 1)), "zipped"),
                "bytes after its stream");

  // A stream of 100 bytes in a section that says 99, then 101. The SHA-1 is that of the 99 bytes, or of the 100 and a
  // zero byte: what a reader without the size check would have in its hands.
  Section wrong = Zipped("wrong", numbers);
  wrong.raw = Counting(99);
  wrong.sha1 = Sha1Of(wrong.raw);
  CHECK_REFUSED(ReadWhy(PackOf({wrong}), "wrong"), "inflate");
  wrong.raw = numbers;
  wrong.raw.push_back(0);
  wrong.sha1 = Sha1Of(wrong.raw);
  CHECK_REFUSED(ReadWhy(PackOf({wrong}), "wrong"), "inflate");

#if defined(_WIN32)
  g_hash_fails = true;
  const std::string unhashed = ReadWhy(file, "plain");
  g_hash_fails = false;
  CHECK_REFUSED(unhashed, "could not be made");
#endif
}

// ---- the splice ----

void splice_good() {
  g_group = "splice_good";
  const Bytes source = Counting(256);
  const Bytes literals = {0xA1, 0xA2, 0xA3};
  const Bytes want = {10, 11, 12, 13, 14, 0xA1, 0xA2, 0xA3, 0, 1};
  CHECK(Spliced(source, Ops(10).Copy(10, 5).New(3).Copy(0, 2), literals) == want);

  // New bytes in two runs, and a copy up to the source's last byte.
  const Bytes twice = {0xA1, 254, 255, 0xA2, 0xA3};
  CHECK(Spliced(source, Ops(5).New(1).Copy(254, 2).New(2), literals) == twice);

  CHECK(Spliced(source, Ops(0)) == Bytes{});

  // The largest result.
  const Bytes large(k64MiB, 0x5A);
  CHECK(Spliced(large, Ops(k64MiB).Copy(0, k64MiB)) == large);
}

void splice_add() {
  g_group = "splice_add";
  const Bytes source = BigEndian({1, 2, 3, 4, 5});
  CHECK(Spliced(source, Ops(20).Add(0, 20, {0x10, 0xFFFFFFFFu})) == BigEndian({0x11, 1, 0x13, 3, 0x15}));

  // The numbers go by the word of the run, not of the source, and start again with each op.
  CHECK(Spliced(source, Ops(16).Add(4, 12, {0x100, 0x200}).Add(16, 4, {0x300, 0x400})) ==
        BigEndian({0x102, 0x203, 0x104, 0x305}));

  // Strides 1 and 8, the ends of the range, on words with four different bytes; the last run ends with the source.
  std::vector<uint32_t> words, by_one, by_eight, eight;
  for (uint32_t i = 0; i < 8; ++i) eight.push_back((i + 1) * 0x11000000u);
  for (uint32_t i = 0; i < 10; ++i) {
    words.push_back(0x01020304u + i);
    by_one.push_back(words[i] + 0x000000FFu);
    by_eight.push_back(words[i] + (i % 8 + 1) * 0x11000000u);
  }
  CHECK(Spliced(BigEndian(words), Ops(40).Add(0, 40, {0xFF})) == BigEndian(by_one));
  CHECK(Spliced(BigEndian(words), Ops(40).Add(0, 40, eight)) == BigEndian(by_eight));
}

void splice_refusals() {
  g_group = "splice_refusals";
  const Bytes source = Counting(256);
  const Bytes literals = {0xA1, 0xA2, 0xA3};
  const auto why = [&](const Ops& ops, const Bytes& more = {}) { return SpliceWhy(source, ops.bytes, more); };

  // The source's end, for both kinds that read it. 0xFFFFFFF0 + 0x20 wraps 32 bits to 16.
  CHECK_REFUSED(why(Ops(7).Copy(250, 7)), "outside the source");
  CHECK_REFUSED(why(Ops(1).Copy(256, 1)), "outside the source");
  CHECK_REFUSED(why(Ops(0x20).Copy(0xFFFFFFF0u, 0x20)), "outside the source");
  CHECK_REFUSED(why(Ops(8).Add(252, 8, {1})), "outside the source");
  CHECK_REFUSED(why(Ops(0x20).Add(0xFFFFFFF0u, 0x20, {1})), "outside the source");

  CHECK_REFUSED(why(Ops(4).New(4), literals), "runs out of new bytes");
  CHECK_REFUSED(why(Ops(5).New(2).New(3), {0xA1, 0xA2, 0xA3, 0xA4}), "runs out of new bytes");
  CHECK_REFUSED(why(Ops(2).New(2), literals), "leaves new bytes over");
  CHECK_REFUSED(why(Ops(5).Copy(0, 5), {0xA1}), "leaves new bytes over");

  CHECK_REFUSED(why(Ops(9).Copy(10, 5).New(3).Copy(0, 2), literals), "more bytes");
  CHECK_REFUSED(why(Ops(9).Copy(10, 5).New(3).New(2), {1, 2, 3, 4, 5}), "more bytes");
  CHECK_REFUSED(why(Ops(9).Copy(0, 2).Add(0, 8, {1})), "more bytes");
  CHECK_REFUSED(why(Ops(11).Copy(10, 5).New(3).Copy(0, 2), literals), "fewer bytes");
  CHECK_REFUSED(why(Ops(1)), "fewer bytes");
  CHECK_REFUSED(why(Ops(4).U32(0x20000004u).U32(0)), "more bytes");  // bit 29 is the length's, not the kind's
  CHECK_REFUSED(why(Ops(k64MiB + 1).Copy(0, 1)), "larger than 64 MiB");
  CHECK_REFUSED(why(Ops(0xFFFFFFFFu).Copy(0, 1)), "larger than 64 MiB");

  CHECK_REFUSED(why(Ops(4).Copy(0, 4).Copy(0, 0)), "length 0");
  CHECK_REFUSED(why(Ops(4).Copy(0, 4).New(0)), "length 0");
  CHECK_REFUSED(why(Ops(4).Copy(0, 4).Add(0, 0, {1})), "length 0");

  // Kind 3, followed by what a copy, new bytes and an add would want.
  CHECK_REFUSED(why(Ops(4).U32(0xC0000004u).U32(0)), "unknown kind");
  CHECK_REFUSED(why(Ops(4).U32(0xC0000004u), {1, 2, 3, 4}), "unknown kind");
  CHECK_REFUSED(why(Ops(4).U32(0xC0000004u).U32(0).U32(1).U32(1)), "unknown kind");

  CHECK_REFUSED(why(Ops(4).Add(0, 4, {})), "not 1 to 8");
  CHECK_REFUSED(why(Ops(4).Add(0, 4, {1, 2, 3, 4, 5, 6, 7, 8, 9})), "not 1 to 8");
  for (const uint32_t length : {5u, 6u, 7u}) {
    CHECK_REFUSED(why(Ops(length).Add(0, length, {1})), "whole words");
  }
  for (const uint32_t offset : {1u, 2u, 3u}) {
    CHECK_REFUSED(why(Ops(4).Add(offset, 4, {1})), "whole words");
  }

  // Every shorter list of ops: cut inside a number, before one, or (after the copy and after the new bytes) between two
  // ops, where bytes are missing instead.
  const Ops all = Ops(16).Copy(8, 5).New(3).Add(16, 8, {1, 2});
  CHECK(SpliceWhy(source, all.bytes, literals) == "(spliced)");
  CHECK(all.bytes.size() == 36);
  for (size_t n = 0; n < all.bytes.size(); ++n) {
    const std::string got = SpliceWhy(source, std::span<const uint8_t>(all.bytes).first(n), literals);
    CHECK_REFUSED(got, n == 4 || n == 12 || n == 16 ? "fewer bytes" : "cut short");
  }
}

// Open, Read and Splice leave the reason alone when they refuse nothing.
void why_unwritten() {
  g_group = "why_unwritten";
  const Bytes file = PackOf({Zipped("zipped", Bytes(500, 't'))});
  std::string why = "as it was";
  const auto pack = Pack::Open(file, &why);
  CHECK(pack && why == "as it was");
  CHECK(pack && pack->Read("zipped", &why) && why == "as it was");
  CHECK(Splice(Counting(256), Ops(5).Copy(10, 5).bytes, {}, &why) && why == "as it was");
}

// ---- the numbers of the shipped pack ----

constexpr size_t kPackBytes = 10211607;
constexpr uint32_t kPackSections = 281;
constexpr const char* kPackSha1 = "083d1434174d835e5b3178b360b525a1f95db409";

// Entries of the supported disc's chrthree.afs.
struct RealSource {
  uint32_t entry;
  size_t bytes;
  const char* sha1;
};
constexpr RealSource kRealSources[3] = {
    {22, 3758080, "b2d94ab7b1da6d4ccdf0e136140d58216639a209"},
    {30, 18741248, "623593d063db61591fde91a3c12e28eba768e24a"},
    {34, 18741248, "2f8b20c08c23ec96635bbc10d042c77260e27062"},
};

// What the Python program that wrote the pack made of it and of those three.
struct RealCostume {
  const char* slot;
  size_t bytes;
  const char* sha1;
};
constexpr RealCostume kRealCostumes[10] = {
    {"spartan_santa", 19195904, "0d2cbd6916462f6fc2cd0ccdd4b5d7cd3dbb09ea"},
    {"spartan_tree", 19101696, "fa6d637d384392184df434dc6398d41c913f7ff0"},
    {"spartan_sweater", 18741248, "6092727b3385becaaa7fd9e451751acbde29201e"},
    {"spartan_nutcracker", 18741248, "f4a453b4ebab74f96d1f8f4677cef05c005d4422"},
    {"alpha_santa", 3897344, "4ab1dc121401472b86aa0741c2d10e9ea0600f60"},
    {"alpha_candy_cane", 3758080, "9fd5d50f58dfeeda5db0b1342f94454aa87af3c2"},
    {"alpha_evergreen", 3758080, "2f2f1ea2154dc7a2a3e70abb4e318ad1a36e6892"},
    {"alpha_snow_queen", 3758080, "12faf57f13a4e300b7624d645d0f4e36ff1a13cf"},
    {"alpha_tree_lights", 3758080, "751d9e3a4fe2e69a713742120f52295dc4db4f68"},
    {"alpha_rudolph", 4503552, "7e317fafffb39366989ec7a776f72d276fb54732"},
};

// ---- building a costume ----
//
// The sections are laid down here from the format in doa4_costume_art.h, and the finished textures are worked out here
// from the same rules (Repainted), so that a costume is compared byte for byte with one that Make had no hand in. What
// the texture step itself does (Paint, Smoke, Trail, the encoders) is pinned by costume_art_texture_host_test.cpp.

void Append(Bytes* out, const Bytes& more) { out->insert(out->end(), more.begin(), more.end()); }

void Add16(Bytes* out, uint32_t v) {
  out->push_back(static_cast<uint8_t>(v));
  out->push_back(static_cast<uint8_t>(v >> 8));
}

Bytes Noise(uint32_t seed, size_t n) {
  Bytes out(n);
  uint32_t v = seed;
  for (uint8_t& b : out) {
    v = v * 1664525u + 1013904223u;
    b = static_cast<uint8_t>(v >> 24);
  }
  return out;
}

Bytes Flat(size_t texels, const Bytes& colour) {
  Bytes out;
  out.reserve(texels * colour.size());
  for (size_t i = 0; i < texels; ++i) Append(&out, colour);
  return out;
}

// 8 bits a channel, rows without a filter, one IDAT. As many channels as the pixels give: 1 (grey) or 3 (r g b).
Bytes Png(uint32_t w, uint32_t h, const Bytes& pixels) {
  const size_t channels = pixels.size() / (size_t{w} * h);
  Bytes out = FromHex("89504E470D0A1A0A");
  const auto chunk = [&out](std::string_view type, const Bytes& data) {
    Append(&out, BigEndian({static_cast<uint32_t>(data.size())}));
    const size_t from = out.size();
    for (const char c : type) out.push_back(static_cast<uint8_t>(c));
    Append(&out, data);
    const mz_ulong crc = mz_crc32(MZ_CRC32_INIT, out.data() + from, out.size() - from);
    Append(&out, BigEndian({static_cast<uint32_t>(crc)}));
  };
  Bytes head = BigEndian({w, h});
  Append(&head, {8, static_cast<uint8_t>(channels == 3 ? 2 : 0), 0, 0, 0});
  Bytes rows;
  for (size_t y = 0; y < h; ++y) {
    rows.push_back(0);
    const auto from = pixels.begin() + static_cast<ptrdiff_t>(y * w * channels);
    rows.insert(rows.end(), from, from + static_cast<ptrdiff_t>(w * channels));
  }
  chunk("IHDR", head);
  chunk("IDAT", Zlib(rows));
  chunk("IEND", {});
  return out;
}

enum : uint32_t { kPaint = 1, kTable = 2, kSmoke = 3, kTrail = 4 };

// One record of <slot>.textures.
struct Texture {
  uint32_t kind = 0, out_offset = 0, source_file = 0, source_offset = 0;
  uint32_t w = 128, h = 128;
  std::vector<std::string> layers;
  uint32_t cell = 0;
  uint8_t set_colour[3] = {};
  uint8_t times_alpha = 0;
  uint32_t last = 0;

  size_t block() const { return kind == kPaint || kind == kTable ? 8 : 16; }
  size_t bytes() const { return size_t{w} / 4 * (h / 4) * block(); }
};

Bytes TexturesSection(const std::vector<Texture>& textures) {
  Bytes out;
  Add32(&out, static_cast<uint32_t>(textures.size()));
  for (const Texture& t : textures) {
    for (const uint32_t v : {t.kind, t.out_offset, t.source_file, t.source_offset}) Add32(&out, v);
    Add16(&out, t.w);
    Add16(&out, t.h);
    Add32(&out, t.cell);
    Append(&out, {t.set_colour[0], t.set_colour[1], t.set_colour[2], t.times_alpha});
    Add32(&out, t.last);
    for (size_t i = 0; i < 6; ++i) {
      for (size_t k = 0; k < 32; ++k) {
        const bool letter = i < t.layers.size() && k < t.layers[i].size();
        out.push_back(letter ? static_cast<uint8_t>(t.layers[i][k]) : uint8_t{0});
      }
    }
  }
  return out;
}

Bytes TablesSection(const PaintTables& t) {
  Bytes out;
  for (const uint16_t v : t.lin) Add16(&out, v);
  for (const uint16_t v : t.hi) Add16(&out, v);
  for (const auto& row : t.dark) {
    for (const uint16_t v : row) Add16(&out, v);
  }
  Append(&out, t.srgb);
  return out;
}

// Tables with which Paint gives back the paint as it is: all light kept, no worn edge, srgb the inverse of lin.
PaintTables PlainTables() {
  PaintTables t{};
  for (uint32_t i = 0; i < 256; ++i) t.lin[i] = static_cast<uint16_t>(i * 257);
  for (auto& row : t.dark) row.assign(256, 65535);
  for (uint32_t i = 0; i < 65536; ++i) t.srgb.push_back(static_cast<uint8_t>(i >> 8));
  return t;
}

// Tables in which every number matters: no two rows of `dark` are alike.
PaintTables UnevenTables() {
  PaintTables t{};
  for (uint32_t i = 0; i < 256; ++i) {
    t.lin[i] = static_cast<uint16_t>(i * i + 2 * i);
    t.hi[i] = static_cast<uint16_t>(i * 200);
    for (uint32_t old = 0; old < 256; ++old) t.dark[i].push_back(static_cast<uint16_t>(65535 - i * 97 - old * 151));
  }
  for (uint32_t i = 0; i < 65536; ++i) t.srgb.push_back(static_cast<uint8_t>((i >> 8) + i));
  return t;
}

struct Costume {
  std::string slot;
  Bytes body, metal;
  std::map<std::string, Bytes> sections;  // all but <slot>.textures
  std::vector<Texture> textures;
};

Bytes PackFor(const Costume& c) {
  std::vector<Section> sections;
  for (const auto& [name, raw] : c.sections) sections.push_back(Plain(name, raw));
  if (!c.sections.contains(c.slot + ".textures")) {
    sections.push_back(Zipped(c.slot + ".textures", TexturesSection(c.textures)));
  }
  return PackOf(sections);
}

std::optional<Bytes> Made(const Costume& c, std::string* why) {
  const Bytes file = PackFor(c);
  const auto pack = Pack::Open(file, why);
  return pack ? Make(*pack, c.slot, c.body, c.metal, why) : std::nullopt;
}

std::string MakeWhy(const Costume& c) {
  std::string why;
  if (Made(c, &why)) return "(made)";
  return why.empty() ? "(no reason)" : why;
}

// A costume with one texture of `kind`, whose old bytes and place are the first ones of the files. The pictures are one
// colour each, so that they are quick to read.
Costume Simple(uint32_t kind) {
  Costume c;
  c.slot = "alpha_santa";
  c.body = Noise(9, 65536 + 100);
  const auto size = static_cast<uint32_t>(c.body.size());
  c.sections = {{"paint.tables", TablesSection(PlainTables())}, {"alpha_santa.splice", Ops(size).Copy(0, size).bytes}};
  Texture t;
  t.kind = kind;
  const uint32_t w = kind == kPaint ? 128 : kind == kSmoke ? 1024 : 256;
  const uint32_t h = kind == kPaint ? 128 : kind == kSmoke ? 512 : 256;
  const Bytes grey = Png(w, h, Flat(w * h, {7})), rgb = Png(w, h, Flat(w * h, {1, 2, 3}));
  switch (kind) {
    case kPaint:
    case kSmoke:
      t.layers = {"rgb", "grey1", "grey2"};
      break;
    case kTable:
      t.layers = {"raw"};
      c.sections["raw"] = Bytes(768, 5);
      break;
    default:
      t.w = t.h = 256;
      t.layers = {"raw", "grey1", "rgb", "grey2", "grey3", "grey4"};
      c.sections["raw"] = Bytes(1536, 5);
  }
  for (const std::string& name : t.layers) {
    if (name == "rgb") c.sections[name] = rgb;
    if (name.starts_with("grey")) c.sections[name] = grey;
  }
  c.textures = {t};
  return c;
}

// The finished texture of `t`: old: its old bytes in the file; pictures: its layers as pixels.
Bytes Repainted(const Texture& t, std::span<const uint8_t> old, const PaintTables& tables,
                const std::vector<Bytes>& pictures) {
  const uint32_t bw = t.w / 4, bh = t.h / 4;
  const size_t block = t.block(), texels = size_t{t.w} * t.h;
  // Byte `i` of block (x, y) in the file: tiled, the two bytes of every word exchanged.
  const auto at = [&](uint32_t x, uint32_t y, size_t i) {
    const uint32_t index = block == 8 ? doa4::colourgen::TiledBlockIndex(x, y, bw) : TiledIndex16(x, y, bw);
    return index * block + (i % 2 == 0 ? i + 1 : i - 1);
  };
  Bytes blocks, before(texels * 4), after;
  for (uint32_t y = 0; y < bh; ++y) {
    for (uint32_t x = 0; x < bw; ++x) {
      for (size_t i = 0; i < block; ++i) blocks.push_back(old[at(x, y, i)]);
    }
  }
  if (block == 8) doa4::colourgen::DecodeDxt1(blocks.data(), bw, bh, before.data());
  if (block == 16) DecodeDxt5(blocks.data(), bw, bh, before.data());

  const auto largest = [&](size_t i) { return std::max({before[4 * i], before[4 * i + 1], before[4 * i + 2]}); };
  size_t channels = 4;
  if (t.kind == kPaint) {
    channels = 3;
    Bytes base;
    for (size_t i = 0; i < texels; ++i) Append(&base, {before[4 * i], before[4 * i + 1], before[4 * i + 2]});
    after.resize(texels * 3);
    Paint(tables, base.data(), pictures[0].data(), pictures[1].data(), pictures[2].data(), after.data(), texels);
  } else if (t.kind == kTable) {
    channels = 3;
    for (size_t i = 0; i < texels; ++i) {
      for (size_t c = 0; c < 3; ++c) after.push_back(pictures[0][size_t{largest(i)} * 3 + c]);
    }
  } else if (t.kind == kSmoke) {
    Bytes cut[3];
    for (size_t layer = 0; layer < 3; ++layer) {
      const size_t n = layer == 0 ? 3 : 1;
      for (size_t y = 0; y < 128; ++y) {
        for (size_t i = 0; i < 128 * n; ++i) {
          cut[layer].push_back(pictures[layer][(t.cell / 8 * 128 + y) * 1024 * n + t.cell % 8 * 128 * n + i]);
        }
      }
    }
    after.resize(texels * 4);
    Smoke(before.data(), t.set_colour, {cut[0].data(), cut[1].data(), cut[2].data()}, after.data());
  } else {
    after.resize(texels * 4);
    Trail(before.data(),
          {pictures[0].data(), pictures[0].data() + 768, pictures[1].data(), pictures[2].data(), pictures[3].data(),
           pictures[4].data(), pictures[5].data(), t.times_alpha == 1},
          after.data());
  }

  Bytes out(t.bytes());
  for (uint32_t y = 0; y < bh; ++y) {
    for (uint32_t x = 0; x < bw; ++x) {
      uint8_t rgb[48], alpha[16], made[16];
      uint16_t weight[16];
      for (size_t k = 0; k < 16; ++k) {
        const size_t texel = ((y * 4 + k / 4) * t.w + x * 4 + k % 4) * channels;
        for (size_t c = 0; c < 3; ++c) rgb[3 * k + c] = after[texel + c];
        alpha[k] = channels == 4 ? after[texel + 3] : uint8_t{0};
        weight[k] = static_cast<uint16_t>(channels == 4 ? alpha[k] + 1 : 1);
      }
      if (block == 16) EncodeAlpha(alpha, made);
      EncodeColour(rgb, weight, made + block - 8);
      for (size_t i = 0; i < block; ++i) out[at(x, y, i)] = made[i];
    }
  }
  return out;
}

void Overwrite(Bytes* file, size_t at, const Bytes& with) {
  for (size_t i = 0; i < with.size(); ++i) (*file)[at + i] = with[i];
}

// ---- the costumes ----

constexpr std::string_view kSlots[10] = {"spartan_santa", "spartan_tree",    "spartan_sweater",  "spartan_nutcracker",
                                         "alpha_santa",   "alpha_candy_cane", "alpha_evergreen", "alpha_snow_queen",
                                         "alpha_tree_lights", "alpha_rudolph"};

void slots() {
  g_group = "slots";
  for (const std::string_view slot : kSlots) CHECK(IsArtSlot(slot));
  for (const std::string_view slot : {"", "alpha", "alpha_red", "spartan_h3_pink", "alpha_sant", "alpha_santa2",
                                      "Alpha_santa", "alpha_santa.splice"}) {
    CHECK(!IsArtSlot(slot));
  }
}

// Where Make puts a block, and which frame of a sheet it takes, on textures that are known without the test's own
// arithmetic: flat blocks of colours that 565 has. The places are the examples of the pack's format document.
void make_places() {
  g_group = "make_places";
  // `colour` (565) as a flat block of the file: the end colours twice, big-endian, every index 0.
  const auto flat = [](uint32_t colour) {
    const auto high = static_cast<uint8_t>(colour >> 8), low = static_cast<uint8_t>(colour);
    return Bytes{high, low, high, low, 0, 0, 0, 0};
  };
  const auto rgb = [](uint32_t colour) {
    return Bytes{static_cast<uint8_t>((colour >> 11) * 255 / 31), static_cast<uint8_t>((colour >> 5 & 63) * 255 / 63),
                 static_cast<uint8_t>((colour & 31) * 255 / 31)};
  };
  const auto fill = [&](Bytes* picture, size_t w, size_t bx, size_t by, uint32_t colour) {
    for (size_t k = 0; k < 16; ++k) Overwrite(picture, ((by * 4 + k / 4) * w + bx * 4 + k % 4) * 3, rgb(colour));
  };
  struct Place {
    size_t bx, by, index;
    uint32_t colour;
  };
  std::string why;

  {
    Costume c = Simple(kPaint);
    c.body = Noise(1, 262144);
    c.sections["alpha_santa.splice"] = Ops(262144).Copy(0, 262144).bytes;
    c.textures[0].w = 1024;
    c.textures[0].h = 512;
    Bytes picture(1024 * 512 * 3), want(262144);
    for (const Place& p : {Place{1, 0, 1, 0xF800}, {2, 0, 4, 0x07E0}, {0, 1, 2, 0x001F}, {5, 3, 99, 0xFFFF},
                           {32, 0, 1024, 0xF81F}, {0, 32, 8192, 0xFFE0}, {255, 127, 32751, 0x07FF}}) {
      fill(&picture, 1024, p.bx, p.by, p.colour);
      Overwrite(&want, p.index * 8, flat(p.colour));
    }
    c.sections["rgb"] = Png(1024, 512, picture);
    c.sections["grey1"] = c.sections["grey2"] = Png(1024, 512, Bytes(1024 * 512));
    CHECK(Made(c, &why) == want);
  }

  // Thirty frames, each of its own colour with three blocks of others in it; the shapes cover the cloud.
  {
    Costume c = Simple(kSmoke);
    const auto colour = [](uint32_t cell) { return (cell + 1) << 11 | (2 * cell + 2) << 5 | (31 - cell); };
    c.body = Noise(2, 30 * 16384);
    c.sections["alpha_santa.splice"] = Ops(30 * 16384).Copy(0, 30 * 16384).bytes;
    c.sections["grey1"] = Png(1024, 512, Bytes(1024 * 512));
    c.sections["grey2"] = Png(1024, 512, Bytes(1024 * 512, 255));
    const Texture first = c.textures[0];
    c.textures.clear();
    Bytes sheet(1024 * 512 * 3), want;
    for (uint32_t cell = 0; cell < 30; ++cell) {
      Texture t = first;
      t.cell = cell;
      t.out_offset = t.source_offset = cell * 16384;
      c.textures.push_back(t);
      const size_t left = cell % 8 * 32, top = cell / 8 * 32;  // in blocks
      for (size_t k = 0; k < 1024; ++k) fill(&sheet, 1024, left + k % 32, top + k / 32, colour(cell));
      Bytes frame;
      for (size_t k = 0; k < 1024; ++k) {
        Append(&frame, {255, 255, 0, 0, 0, 0, 0, 0});
        Append(&frame, flat(colour(cell)));
      }
      for (const Place& p : {Place{1, 0, 2, 0xF800}, {5, 3, 99, 0x07E0}, {31, 31, 1015, 0xFFFF}}) {
        fill(&sheet, 1024, left + p.bx, top + p.by, p.colour);
        Overwrite(&frame, p.index * 16 + 8, flat(p.colour));
      }
      Append(&want, frame);
    }
    c.sections["rgb"] = Png(1024, 512, sheet);
    const auto made = Made(c, &why);
    CHECK(made && made->size() == want.size());
    for (size_t cell = 0; cell < 30; ++cell) {
      Check(made && made->size() == want.size() &&
                std::equal(want.begin() + static_cast<ptrdiff_t>(cell * 16384),
                           want.begin() + static_cast<ptrdiff_t>((cell + 1) * 16384),
                           made->begin() + static_cast<ptrdiff_t>(cell * 16384)),
            "a frame of the sheets", __LINE__);
    }
  }

  // The table is asked by the largest channel: red 16 of 31 is 131, green 32 of 63 is 129, blue 15 of 31 is 123.
  {
    Costume c = Simple(kTable);
    c.body = Bytes(8192);
    c.sections["alpha_santa.splice"] = Ops(8192).Copy(0, 8192).bytes;
    Bytes want = c.body;
    Overwrite(&c.body, 0, flat(0x8021));
    Overwrite(&c.body, 8, flat(0x0C01));
    Overwrite(&c.body, 16, flat(0x082F));
    Bytes rows(768);
    Overwrite(&rows, 131 * 3, rgb(0xF800));
    Overwrite(&rows, 129 * 3, rgb(0x07FF));
    Overwrite(&rows, 123 * 3, rgb(0xFFE0));
    c.sections["raw"] = rows;
    Overwrite(&want, 0, flat(0xF800));
    Overwrite(&want, 8, flat(0x07FF));
    Overwrite(&want, 16, flat(0xFFE0));
    CHECK(Made(c, &why) == want);
  }
}

// A whole costume of noise: new bytes in front, the body behind them, then a piece of it again; textures of every kind.
// No texture's old bytes stand where the finished file has the texture, so one that is read from anywhere but its
// source shows. Textures end with the finished file, the body and the metal; the sides of the first two differ; the two
// frames share their sheets; the last two paints differ in the order of wear and soft alone.
void make_good() {
  g_group = "make_good";
  constexpr uint32_t kNew = 512;
  const PaintTables tables = UnevenTables();
  Costume c;
  c.slot = "spartan_tree";
  c.body = Noise(1, 0x24000);
  c.metal = Noise(2, 0x4800);
  const Bytes literals = Noise(3, kNew);

  std::vector<Texture>& t = c.textures;
  t.resize(8);
  t[0] = {kPaint, kNew + 0xC000, 1, 0x800, 256, 128, {"p.colour", "p.wear", "p.soft"}};
  t[1] = {kTable, kNew + 0x8000, 0, 0, 128, 256, {"table"}};
  t[2] = {kSmoke, kNew + 0x4000, 0, 0x8000, 128, 128, {"s.c", "s.t", "s.m"}, 17, {255, 120, 60}};
  t[3] = {kSmoke, kNew, 0, 0xC000, 128, 128, {"s.c", "s.t", "s.m"}, 10, {40, 90, 250}};
  t[4] = {kTrail, kNew + 0x14000, 0, 0x4000, 256, 256, {"l.lut", "l.pick", "l.c", "l.t", "l.p", "l.m"}, 0, {}, 1};
  t[5] = {kPaint, kNew + 0x10000, 0, 0x22000, 128, 128, {"q.colour", "q.wear", "q.soft"}};
  t[6] = {kPaint, kNew + 0x34000, 0, 0x2000, 128, 128, {"q.colour", "q.soft", "q.wear"}};
  t[7] = {kTrail, kNew + 0x24000, 0, 0x8000, 256, 256, {"l.lut", "l.pick", "l.c", "l.t", "l.p", "l.m"}, 0, {}, 0};

  std::map<std::string, Bytes> pictures;
  uint32_t seed = 10;
  const auto picture = [&](const std::string& name, uint32_t w, uint32_t h, size_t channels) {
    pictures[name] = Noise(++seed, w * h * channels);
    c.sections[name] = Png(w, h, pictures[name]);
  };
  picture("p.colour", 256, 128, 3);
  picture("p.wear", 256, 128, 1);
  picture("p.soft", 256, 128, 1);
  picture("q.colour", 128, 128, 3);
  picture("q.wear", 128, 128, 1);
  picture("q.soft", 128, 128, 1);
  picture("s.c", 1024, 512, 3);
  picture("s.t", 1024, 512, 1);
  picture("s.m", 1024, 512, 1);
  picture("l.pick", 256, 256, 1);
  picture("l.c", 256, 256, 3);
  picture("l.t", 256, 256, 1);
  picture("l.p", 256, 256, 1);
  picture("l.m", 256, 256, 1);
  pictures["table"] = c.sections["table"] = Noise(++seed, 768);
  pictures["l.lut"] = c.sections["l.lut"] = Noise(++seed, 1536);
  c.sections["paint.tables"] = TablesSection(tables);
  c.sections["spartan_tree.splice"] = Ops(kNew + 0x36000).New(kNew).Copy(0, 0x24000).Copy(0, 0x12000).bytes;
  c.sections["spartan_tree.bytes"] = literals;

  Bytes want = literals;
  Append(&want, c.body);
  want.insert(want.end(), c.body.begin(), c.body.begin() + 0x12000);
  for (const Texture& texture : t) {
    const std::span<const uint8_t> source = texture.source_file == 1 ? c.metal : c.body;
    const auto old = source.subspan(texture.source_offset, texture.bytes());
    CHECK(!std::equal(old.begin(), old.end(), want.begin() + texture.out_offset));
    std::vector<Bytes> layers;
    for (const std::string& name : texture.layers) layers.push_back(pictures[name]);
    Overwrite(&want, texture.out_offset, Repainted(texture, old, tables, layers));
  }
  CHECK(t[6].out_offset + t[6].bytes() == want.size());
  CHECK(t[0].source_offset + t[0].bytes() == c.metal.size() && t[5].source_offset + t[5].bytes() == c.body.size());

  std::string why = "as it was";
  const auto made = Made(c, &why);
  CHECK(made.has_value() && why == "as it was");
  CHECK(made && made->size() == want.size());
  if (made && made->size() == want.size()) {
    for (size_t i = 0; i < t.size(); ++i) {
      const auto at = static_cast<ptrdiff_t>(t[i].out_offset);
      Check(std::equal(want.begin() + at, want.begin() + at + static_cast<ptrdiff_t>(t[i].bytes()), made->begin() + at),
            ("texture " + std::to_string(i)).c_str(), __LINE__);
    }
  }
  CHECK(made == want);  // and nothing else

  // Nothing of the costume is known to `why` or to the program afterwards: the same again.
  CHECK(Made(c, &why) == want);
}

void make_refusals() {
  g_group = "make_refusals";
  std::map<uint32_t, Costume> simple;
  for (const uint32_t kind : {kPaint, kTable, kSmoke, kTrail}) {
    simple[kind] = Simple(kind);
    CHECK(MakeWhy(simple[kind]) == "(made)");
  }
  // One thing changed in the record of the simple costume, or in the costume itself.
  const auto with = [&](uint32_t kind, auto change) {
    Costume c = simple[kind];
    if constexpr (std::is_invocable_v<decltype(change), Texture&>) {
      change(c.textures[0]);
    } else {
      change(c);
    }
    return MakeWhy(c);
  };

  // The costume.
  for (const std::string_view slot : {"alpha_red", "", "alpha_santa2"}) {
    Costume c = simple[kTable];
    for (const std::string_view part : {".splice", ".textures"}) {
      c.sections[std::string(slot) + std::string(part)] =
          part == ".splice" ? c.sections["alpha_santa.splice"] : TexturesSection(c.textures);
    }
    c.slot = slot;
    CHECK_REFUSED(MakeWhy(c), "no costume named");
  }
  CHECK_REFUSED(with(kTable, [](Costume& c) { c.sections.erase("alpha_santa.splice"); }), "no section");
  CHECK_REFUSED(with(kTable, [](Costume& c) { c.sections.erase("paint.tables"); }), "no section");
  CHECK_REFUSED(with(kTable, [](Costume& c) { c.sections["alpha_santa.bytes"] = {1}; }), "leaves new bytes over");
  CHECK_REFUSED(with(kTable, [](Costume& c) { c.body.pop_back(); }), "outside the source");
  {
    Costume c = simple[kTable];
    c.slot = "alpha_evergreen";  // has no section at all
    std::string why;
    const Bytes file = PackFor(simple[kTable]);
    const auto pack = Pack::Open(file, &why);
    CHECK(pack && !Make(*pack, c.slot, c.body, c.metal, &why));
    CHECK_REFUSED(why, "no section alpha_evergreen.");
  }
  // .bytes is there but damaged, .textures is not there: not the same as a costume without .bytes.
  {
    const Costume& c = simple[kTable];
    std::vector<Section> sections;
    for (const auto& [name, raw] : c.sections) sections.push_back(Plain(name, raw));
    std::string why;
    Bytes file = PackOf(sections);
    auto pack = Pack::Open(file, &why);
    CHECK(pack && !Make(*pack, c.slot, c.body, c.metal, &why));
    CHECK_REFUSED(why, "no section alpha_santa.textures");
    sections.push_back(Plain("alpha_santa.textures", TexturesSection(c.textures)));
    sections.push_back(Plain("alpha_santa.bytes", {}));
    sections.back().sha1[0] ^= 1;
    file = PackOf(sections);
    pack = Pack::Open(file, &why);
    CHECK(pack && !Make(*pack, c.slot, c.body, c.metal, &why));
    CHECK_REFUSED(why, "alpha_santa.bytes has another SHA-1");
  }

  // The tables: srgb without its last entry, dark without the last entry or without a row, and one byte more.
  for (const size_t less : {1u, 2u, 512u}) {
    CHECK_REFUSED(with(kPaint, [&](Costume& c) { c.sections["paint.tables"].resize(197632 - less); }),
                  "not 197632 bytes");
  }
  CHECK_REFUSED(with(kPaint, [](Costume& c) { c.sections["paint.tables"].resize(197633); }), "not 197632 bytes");
  CHECK_REFUSED(with(kPaint, [](Costume& c) { c.sections["paint.tables"].clear(); }), "not 197632 bytes");

  // The list of the textures.
  const auto list = [&](auto change) {
    return with(kTable, [&](Costume& c) {
      Bytes section = TexturesSection(c.textures);
      change(section);
      c.sections["alpha_santa.textures"] = section;
    });
  };
  for (const size_t size : {0u, 1u, 2u, 3u}) CHECK_REFUSED(list([&](Bytes& s) { s.resize(size); }), "cut short");
  CHECK_REFUSED(list([](Bytes& s) { s.assign(4, 0); }), "not 1 to 1024");
  CHECK_REFUSED(list([](Bytes& s) { s.resize(s.size() - 1); }), "not as long as its count");
  CHECK_REFUSED(list([](Bytes& s) { s.push_back(0); }), "not as long as its count");
  CHECK_REFUSED(list([](Bytes& s) { Put32(&s, 0, 2); }), "not as long as its count");
  // 0x08000001 records of 224 bytes are 224 bytes in 32-bit numbers.
  CHECK_REFUSED(list([](Bytes& s) { Put32(&s, 0, 0x08000001u); }), "not 1 to 1024");
  // 1024 records are read (the first is of no kind), 1025 good ones are not.
  CHECK_REFUSED(with(kTable, [](Costume& c) {
    c.textures.resize(1024, c.textures[0]);
    c.textures[0].kind = 0;
  }), "unknown kind");
  CHECK_REFUSED(with(kTable, [](Costume& c) { c.textures.resize(1025, c.textures[0]); }), "not 1 to 1024");

  // A record: its numbers.
  for (const uint32_t kind : {0u, 5u, 0x101u}) {
    CHECK_REFUSED(with(kTable, [&](Texture& t) { t.kind = kind; }), "unknown kind");
  }
  CHECK_REFUSED(with(kTable, [](Costume& c) {
    c.metal = c.body;
    c.textures[0].source_file = 2;
  }), "unknown source file");
  for (const uint32_t side : {0u, 64u, 127u, 129u, 192u, 1088u, 1152u, 0x8000u}) {
    for (const uint32_t kind : {kPaint, kTable}) {
      CHECK_REFUSED(with(kind, [&](Texture& t) { t.w = side; }), "width or height");
      CHECK_REFUSED(with(kind, [&](Texture& t) { t.h = side; }), "width or height");
    }
  }
  for (const auto& [w, h] : {std::pair{1024u, 128u}, {128u, 1024u}, {384u, 256u}}) {
    CHECK(with(kTable, [&](Texture& t) {
      t.w = w;
      t.h = h;
    }) == "(made)");
  }
  for (const auto& [w, h] : {std::pair{256u, 128u}, {128u, 256u}, {256u, 256u}, {0u, 128u}}) {
    CHECK_REFUSED(with(kSmoke, [&](Texture& t) {
      t.w = w;
      t.h = h;
    }), "width or height");
  }
  for (const auto& [w, h] : {std::pair{128u, 256u}, {256u, 128u}, {128u, 128u}, {256u, 0u}}) {
    CHECK_REFUSED(with(kTrail, [&](Texture& t) {
      t.w = w;
      t.h = h;
    }), "width or height");
  }
  CHECK(with(kSmoke, [](Texture& t) { t.cell = 29; }) == "(made)");
  for (const uint32_t cell : {30u, 31u, 32u, 0xFFFFFFFFu}) {
    CHECK_REFUSED(with(kSmoke, [&](Texture& t) { t.cell = cell; }), "a frame");
  }
  for (const uint32_t kind : {kPaint, kTable, kTrail}) {
    CHECK_REFUSED(with(kind, [](Texture& t) { t.cell = 1; }), "a frame");
    for (size_t i = 0; i < 3; ++i) {
      CHECK_REFUSED(with(kind, [&](Texture& t) { t.set_colour[i] = 1; }), "a cloud's colour");
    }
  }
  for (const uint32_t kind : {kPaint, kTable, kSmoke}) {
    CHECK_REFUSED(with(kind, [](Texture& t) { t.times_alpha = 1; }), "times_alpha");
  }
  CHECK(with(kTrail, [](Texture& t) { t.times_alpha = 1; }) == "(made)");
  CHECK_REFUSED(with(kTrail, [](Texture& t) { t.times_alpha = 2; }), "times_alpha");
  for (const uint32_t kind : {kPaint, kTable, kSmoke, kTrail}) {
    for (const uint32_t last : {1u, 0x01000000u}) {
      CHECK_REFUSED(with(kind, [&](Texture& t) { t.last = last; }), "where 0 belongs");
    }
  }

  // A record: its names.
  for (const uint32_t kind : {kPaint, kTable, kSmoke, kTrail}) {
    const size_t used = simple[kind].textures[0].layers.size();
    CHECK(used == (kind == kTable ? 1u : kind == kTrail ? 6u : 3u));
    for (size_t i = 0; i < 6; ++i) {
      const auto named = [&](const std::string& name) {
        return with(kind, [&](Costume& c) {
          c.textures[0].layers.resize(6);
          c.textures[0].layers[i] = name;
          c.sections[std::string(31, 'n')] = i < used ? c.sections[simple[kind].textures[0].layers[i]] : Bytes{};
        });
      };
      CHECK_REFUSED(named(std::string(32, 'n')), "without an end");
      if (i < used) {
        CHECK(named(std::string(31, 'n')) == "(made)");
        CHECK_REFUSED(named(""), "has no name");
        CHECK_REFUSED(named("nothing"), "no section nothing");
      } else {
        CHECK_REFUSED(named("n"), "one name too many");
      }
    }
  }

  // The ends of the files. The simple body has 65636 bytes: one byte too far, and sums that wrap 32 bits to 0. A DXT5
  // texture has as many bytes as texels, a DXT1 one half of that.
  for (const uint32_t kind : {kPaint, kTable, kSmoke, kTrail}) {
    const auto size = static_cast<uint32_t>(simple[kind].textures[0].bytes());
    CHECK(size == (kind == kTrail ? 65536u : kind == kSmoke ? 16384u : 8192u));
    CHECK(with(kind, [&](Texture& t) { t.out_offset = t.source_offset = 65636 - size; }) == "(made)");
    for (const uint32_t offset : {65636 - size + 1, 65636u, 0u - size}) {
      CHECK_REFUSED(with(kind, [&](Texture& t) { t.out_offset = offset; }), "outside the finished file");
      CHECK_REFUSED(with(kind, [&](Texture& t) { t.source_offset = offset; }), "outside its source file");
    }
  }
  // Each offset has its own file: a finished file shorter than the body, a metal shorter and one longer than it.
  CHECK_REFUSED(with(kTable, [](Costume& c) { c.sections["alpha_santa.splice"] = Ops(8191).Copy(0, 8191).bytes; }),
                "outside the finished file");
  const auto from_metal = [&](size_t size, uint32_t offset) {
    return with(kTable, [&](Costume& c) {
      c.metal = Noise(4, size);
      c.textures[0].source_file = 1;
      c.textures[0].source_offset = offset;
    });
  };
  CHECK_REFUSED(from_metal(0, 0), "outside its source file");
  CHECK_REFUSED(from_metal(8191, 0), "outside its source file");
  CHECK(from_metal(8192, 0) == "(made)");
  CHECK(from_metal(100000, 100000 - 8192) == "(made)");

  // The layers. A picture of 64 x 256 has as many texels as one of 128 x 128.
  for (const uint32_t kind : {kPaint, kSmoke, kTrail}) {
    const uint32_t w = kind == kPaint ? 128 : kind == kSmoke ? 1024 : 256, h = kind == kSmoke ? 512 : w;
    for (const std::string& name : simple[kind].textures[0].layers) {
      if (name == "raw") continue;
      const size_t channels = name == "rgb" ? 3 : 1;
      for (const auto& [pw, ph] : {std::pair{w - 1, h}, {w, h - 1}, {w, h + 1}, {w / 2, h * 2}}) {
        const Bytes other = Png(pw, ph, Bytes(size_t{pw} * ph * channels));
        CHECK_REFUSED(with(kind, [&](Costume& c) { c.sections[name] = other; }),
                      "layer " + name + " is not " + std::to_string(w) + " x " + std::to_string(h));
      }
      CHECK_REFUSED(with(kind, [&](Costume& c) { c.sections[name] = Bytes(500, 1); }), name + " could not be decoded");
    }
  }
  for (const auto& [kind, size] : {std::pair{kTable, 768u}, {kTrail, 1536u}}) {
    for (const uint32_t wrong : {0u, size - 1, size + 1}) {
      CHECK_REFUSED(with(kind, [&](Costume& c) { c.sections["raw"] = Bytes(wrong); }),
                    "layer raw is not " + std::to_string(size) + " bytes");
    }
  }
  // The second record names the layers of the first, which are not of its size.
  for (const auto& [w, h] : {std::pair{256u, 128u}, {128u, 256u}}) {
    CHECK_REFUSED(with(kPaint, [&](Costume& c) {
      c.textures.push_back(c.textures[0]);
      c.textures[1].w = w;
      c.textures[1].h = h;
    }), "texture 1 of alpha_santa: layer rgb is not");
  }
  // The same between kinds: a frame of smoke is as large as the paint before it, its sheets are not.
  CHECK_REFUSED(with(kPaint, [](Costume& c) {
    c.textures.push_back(c.textures[0]);
    c.textures[1].kind = kSmoke;
  }), "texture 1 of alpha_santa: layer rgb is not 1024 x 512");
}

// Make needs every index of a tiled texture to lie inside it: it checks the sizes, not each block.
void tiles_inside() {
  g_group = "tiles_inside";
  int wrong = 0;
  for (uint32_t bh = 32; bh <= 256; bh += 32) {
    for (uint32_t bw = 32; bw <= 256; bw += 32) {
      std::vector<bool> eight(size_t{bw} * bh), sixteen(size_t{bw} * bh);
      for (uint32_t k = 0; k < bw * bh; ++k) {
        const uint32_t a = doa4::colourgen::TiledBlockIndex(k % bw, k / bw, bw), b = TiledIndex16(k % bw, k / bw, bw);
        wrong += a >= bw * bh || eight[a];
        wrong += b >= bw * bh || sixteen[b];
        if (a < bw * bh) eight[a] = true;
        if (b < bw * bh) sixteen[b] = true;
      }
    }
  }
  CHECK(wrong == 0);
}

// ---- what moves ----

void AddF32(Bytes* out, float v) { Add32(out, std::bit_cast<uint32_t>(v)); }

struct Mesh {
  uint32_t buffer, group;
  std::vector<uint32_t> full;
};

Bytes MovesSection(uint32_t head, uint32_t twin, const std::vector<float>& offset, uint32_t first_present,
                   const std::vector<float>& rest, const std::vector<Mesh>& meshes) {
  Bytes out;
  for (const uint32_t v : {static_cast<uint32_t>(rest.size() / 8), head, twin}) Add32(&out, v);
  for (const float v : offset) AddF32(&out, v);
  Add32(&out, static_cast<uint32_t>(meshes.size()));
  Add32(&out, first_present);
  for (const float v : rest) AddF32(&out, v);
  for (const Mesh& m : meshes) {
    for (const uint32_t v : {m.buffer, m.group, static_cast<uint32_t>(m.full.size())}) Add32(&out, v);
    for (const uint32_t v : m.full) Add32(&out, v);
  }
  return out;
}

std::optional<MoveData> Moves(const Bytes& section, std::string* why, std::string_view slot = "spartan_santa") {
  const Bytes file = PackOf({Plain("spartan_santa.moves", section)});
  const auto pack = Pack::Open(file, why);
  return pack ? ReadMoves(*pack, slot, why) : std::nullopt;
}

std::string MovesWhy(const Bytes& section) {
  std::string why;
  if (Moves(section, &why)) return "(read)";
  return why.empty() ? "(no reason)" : why;
}

constexpr uint32_t kNoPresent = 0xFFFFFFFFu;

void moves_good() {
  g_group = "moves_good";
  std::string why = "as it was";
  std::vector<float> rest;
  for (int i = 0; i < 24; ++i) rest.push_back(static_cast<float>(i) * 0.5f - 3.0f);
  const std::vector<Mesh> meshes = {{95, 2, {0xFFFF6EDC, 0xFF000001}}, {96, 3, {0xFF3C96FF}}, {7, 0, {1, 2, 3, 4}}};

  const auto all = Moves(MovesSection(93, 94, {0.25f, -0.5f, 8.0f}, 62, rest, meshes), &why);
  CHECK(all && all->hat && all->hat->head_buffer == 93 && all->hat->twin_buffer == 94);
  CHECK(all && all->hat && all->hat->twin_offset[0] == 0.25f && all->hat->twin_offset[1] == -0.5f &&
        all->hat->twin_offset[2] == 8.0f);
  CHECK(all && all->hat && all->hat->rest == rest);
  CHECK(all && all->first_present == 62);
  CHECK(all && all->glow.size() == 3);
  for (size_t i = 0; i < 3; ++i) {
    CHECK(all && i < all->glow.size() && all->glow[i].buffer == meshes[i].buffer &&
          all->glow[i].group == meshes[i].group && all->glow[i].full == meshes[i].full);
  }

  const auto lights = Moves(MovesSection(0, 0, {0, 0, 0}, kNoPresent, {}, meshes), &why);
  CHECK(lights && !lights->hat && lights->glow.size() == 3 && lights->first_present == -1);
  const auto still = Moves(MovesSection(0, 0, {0, 0, 0}, kNoPresent, {}, {}), &why);
  CHECK(still && !still->hat && still->glow.empty() && still->first_present == -1);
  // No section of this costume: nothing moves.
  const auto none = Moves(MovesSection(93, 94, {0, 0, 0}, 62, rest, meshes), &why, "alpha_evergreen");
  CHECK(none && !none->hat && none->glow.empty() && none->first_present == -1);

  // The largest numbers.
  const auto hat = Moves(MovesSection(0xFFFFFFFFu, 0, {0, 0, 0}, 65535, std::vector<float>(65535 * 8, 1.5f), {}), &why);
  CHECK(hat && hat->hat && hat->hat->rest.size() == 65535 * 8 && hat->hat->head_buffer == 0xFFFFFFFFu);
  CHECK(hat && hat->first_present == 65535);
  const auto many = Moves(MovesSection(0, 0, {0, 0, 0}, 0, {}, std::vector<Mesh>(1024, {1, 1, {5}})), &why);
  CHECK(many && many->glow.size() == 1024 && many->first_present == 0);
  const auto large = Moves(MovesSection(0, 0, {0, 0, 0}, 0, {}, {{1, 3, std::vector<uint32_t>(65535, 6)}}), &why);
  CHECK(large && large->glow.size() == 1 && large->glow[0].full.size() == 65535);
  CHECK(why == "as it was");
}

void moves_refusals() {
  g_group = "moves_refusals";
  const std::vector<float> rest(16, 1.0f);
  const Bytes good = MovesSection(93, 94, {1, 2, 3}, 62, rest, {{95, 0, {1, 2}}, {96, 1, {3}}});
  CHECK(good.size() == 32 + 64 + 20 + 16);
  CHECK(MovesWhy(good) == "(read)");
  for (size_t n = 0; n < good.size(); ++n) {
    CHECK_REFUSED(MovesWhy(Bytes(good.begin(), good.begin() + static_cast<ptrdiff_t>(n))), "cut short");
  }
  Bytes longer = good;
  longer.push_back(0);
  CHECK_REFUSED(MovesWhy(longer), "bytes left over");

  CHECK_REFUSED(MovesWhy(MovesSection(1, 2, {0, 0, 0}, 62, std::vector<float>(65536 * 8), {})), "65535 vertices");
  CHECK_REFUSED(MovesWhy(With32(good, 0, 0x08000002u)), "65535 vertices");  // times 32: 64 in 32-bit numbers
  CHECK_REFUSED(MovesWhy(MovesSection(0, 0, {0, 0, 0}, 0, {}, std::vector<Mesh>(1025, {1, 1, {5}}))), "1024 glowing");
  for (const uint32_t present : {65536u, 0x7FFFFFFFu, 0xFFFFFFFEu}) {
    CHECK_REFUSED(MovesWhy(With32(good, 28, present)), "object number");
  }
  for (const uint32_t group : {4u, 0xFFFFFFFFu}) CHECK_REFUSED(MovesWhy(With32(good, 32 + 64 + 4, group)), "group");
  CHECK_REFUSED(MovesWhy(With32(good, 32 + 64 + 20 + 4, 4)), "group");
  CHECK_REFUSED(MovesWhy(MovesSection(0, 0, {0, 0, 0}, 0, {}, {{1, 1, {}}})), "not 1 to 65535");
  CHECK_REFUSED(MovesWhy(MovesSection(0, 0, {0, 0, 0}, 0, {}, {{1, 1, std::vector<uint32_t>(65536)}})),
                "not 1 to 65535");

  // Infinity, its negative and a NaN, in each number of the offset and in each word of the last vertex.
  for (const uint32_t bits : {0x7F800000u, 0xFF800000u, 0x7FC00000u}) {
    for (size_t i = 0; i < 3; ++i) CHECK_REFUSED(MovesWhy(With32(good, 12 + 4 * i, bits)), "not finite");
    for (size_t i = 8; i < 16; ++i) CHECK_REFUSED(MovesWhy(With32(good, 32 + 4 * i, bits)), "not finite");
  }
  CHECK(MovesWhy(With32(good, 12, 0x7F7FFFFFu)) == "(read)");

  std::string why;
  CHECK(!Moves(good, &why, "spartan_h3_pink"));
  CHECK_REFUSED(why, "no costume named");
  Section damaged = Plain("spartan_santa.moves", good);
  damaged.sha1[0] ^= 1;
  const Bytes file = PackOf({damaged});
  const auto pack = Pack::Open(file, &why);
  CHECK(pack && !ReadMoves(*pack, "spartan_santa", &why));
  CHECK_REFUSED(why, "another SHA-1");
}

// ---- the pack in the program ----

// Works whether __FILE__ is absolute (Windows .bat) or relative to the repository (by hand elsewhere, in tests/host).
std::filesystem::path Repository() {
  const std::filesystem::path file(__FILE__);
  return file.is_absolute() ? file.parent_path().parent_path().parent_path() : std::filesystem::path("../..");
}

// Comes first in main: a refusal for want of memory is not kept, and what is opened stays open.
void built_in() {
  g_group = "built_in";
  std::string why;
  g_allocations_left = 0;
  const Pack* pack = BuiltIn(&why);
  g_allocations_left = -1;
  CHECK(!pack);
  CHECK_REFUSED(why, "out of memory");
  why = "as it was";
  pack = BuiltIn(&why);
  CHECK(pack && why == "as it was");
  g_allocations_left = 0;
  const Pack* again = BuiltIn(&why);
  g_allocations_left = -1;
  CHECK(pack && again == pack);

  const std::span<const uint8_t> bytes = doa4::costume_art::BuiltInBytes();
  CHECK(bytes.size() == kPackBytes);
  CHECK(doa4::gamefiles::Sha1Hex(bytes.data(), bytes.size()) == kPackSha1);
  std::ifstream in(Repository() / "assets/costume_art/christmas.d4art", std::ios::binary);
  const Bytes asset{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  CHECK(std::equal(asset.begin(), asset.end(), bytes.begin(), bytes.end()));

  // Every section, by the names in the table.
  const uint32_t count = bytes.size() < 12 ? 0 : uint32_t{bytes[8]} | uint32_t{bytes[9]} << 8;
  CHECK(count == kPackSections);
  for (size_t i = 0; i < count; ++i) {
    const std::string name(reinterpret_cast<const char*>(bytes.data()) + Row(i));
    Check(pack && pack->Read(name, &why), name.c_str(), __LINE__);
  }
  if (!pack) return;

  // The moving parts as the pack's format document has them.
  for (const std::string_view slot : kSlots) {
    const auto moves = ReadMoves(*pack, slot, &why);
    const bool santa = slot == "spartan_santa", tree = slot == "spartan_tree", alpha = slot == "alpha_santa";
    CHECK(moves && moves->hat.has_value() == (santa || alpha));
    CHECK(moves && moves->glow.size() == (tree ? 34u : 0u));
    CHECK(moves && moves->first_present == (santa ? 62 : -1));
    if (moves && moves->hat) {
      CHECK(moves->hat->head_buffer == (santa ? 93u : 88u) && moves->hat->twin_buffer == (santa ? 94u : 89u));
      CHECK(moves->hat->rest.size() == 1358 * 8);
      CHECK(!santa || (moves->hat->rest[0] > 0.11231f && moves->hat->rest[0] < 0.11233f));
    }
    if (moves && moves->glow.size() == 34) {
      const auto &first = moves->glow[0], &second = moves->glow[1], &star = moves->glow[33];
      CHECK(first.buffer == 95 && first.group == 0 && first.full.size() == 96 && first.full[0] == 0xFFFF6EDC);
      CHECK(second.buffer == 96 && second.group == 1 && second.full.size() == 120 && second.full[0] == 0xFF3C96FF);
      CHECK(star.buffer == 128 && star.group == 3 && star.full.size() == 164 && star.full[0] == 0xFF9E7523);
    }
  }
}

// ---- the player's own files ----

// Gated on DOA4_SUITS_GAME_DIR, the folder that holds chrthree.afs (read only). Unset: SKIPPED. Set, but not to be read
// or with other files in it: a failed check. The ten costumes are made in memory and never written.
void real_files() {
  g_group = "real_files";
  const char* folder = std::getenv("DOA4_SUITS_GAME_DIR");
  if (!folder || !*folder) {
    std::printf("real files: SKIPPED (DOA4_SUITS_GAME_DIR unset)\n");
    return;
  }
  const auto archive = doa4::afs::FileSource::Open(std::filesystem::path(folder) / "chrthree.afs");
  std::string why;
  const auto toc = archive ? doa4::afs::ReadToc(*archive, &why) : std::nullopt;
  CHECK(toc && toc->count > 34);
  const Pack* pack = BuiltIn(&why);
  CHECK(pack);
  if (!toc || toc->count <= 34 || !pack) return;

  std::map<uint32_t, Bytes> entries;
  for (const RealSource& s : kRealSources) {
    Bytes& entry = entries[s.entry];
    entry.resize(toc->sizes[s.entry]);
    const bool read = archive->Read(toc->offsets[s.entry], entry.data(), entry.size());
    CHECK(read && entry.size() == s.bytes && doa4::gamefiles::Sha1Hex(entry.data(), entry.size()) == s.sha1);
  }
  for (const RealCostume& r : kRealCostumes) {
    const bool spartan = std::string_view(r.slot).starts_with("spartan");
    const auto from = std::chrono::steady_clock::now();
    const auto made = Make(*pack, r.slot, entries[spartan ? 30 : 22], spartan ? entries[34] : Bytes{}, &why);
    const std::chrono::duration<double> took = std::chrono::steady_clock::now() - from;
    CHECK(made);
    if (!made) {
      std::printf("%s: %s\n", r.slot, why.c_str());
      continue;
    }
    const std::string sha1 = doa4::gamefiles::Sha1Hex(made->data(), made->size());
    std::printf("%s: made %zu bytes, SHA-1 %s, %.2f s%s\n", r.slot, made->size(), sha1.c_str(), took.count(),
                sha1 == r.sha1 ? "" : ", WRONG");
    CHECK(made->size() == r.bytes);
    CHECK(sha1 == r.sha1);
  }
}

// None of them throws: the memory runs out at each allocation in turn, up to the first call that has enough. With
// `once` only that one allocation fails: the words of another refusal then have the memory they need. `or_words`:
// another reason that is right, too: the PNG decoder does not say why it gives up. Make says at which texture it was.
template <typename Call>
void CheckOutOfMemory(Call call, bool once, int line, std::string_view or_words = "out of memory") {
  g_fail_once = once;
  int refused = 0;
  bool clean = true, ended = false;
  for (int n = 0; n < 1000 && !ended; ++n) {
    std::string why;
    bool made = false;
    g_allocation_failed = false;
    g_allocations_left = n;
    try {
      made = call(&why);
    } catch (...) {
      clean = false;
    }
    g_allocations_left = -1;
    if (!g_allocation_failed) {
      Check(made, "the call works once no allocation fails", line);
      ended = true;
      break;
    }
    ++refused;
    clean = clean && !made && (why.ends_with("out of memory") || why.find(or_words) != std::string::npos);
  }
  Check(ended, "a call had enough memory", line);
  Check(refused > 0, "an allocation failed", line);
  Check(clean, "each failed allocation is a refusal that says so, not an exception", line);
}

void out_of_memory() {
  g_group = "out_of_memory";
  const Bytes file = PackOf({Zipped("zipped", Bytes(500, 't')), Plain("plain", Counting(100))});
  const Bytes source = Counting(256);
  const Ops ops = Ops(100).Copy(0, 100);
  std::string opened;
  const auto pack = Pack::Open(file, &opened);
  for (const bool once : {false, true}) {
    CheckOutOfMemory([&](std::string* why) { return Pack::Open(file, why).has_value(); }, once, __LINE__);
    CheckOutOfMemory([&](std::string* why) { return pack && pack->Read("zipped", why).has_value(); }, once, __LINE__);
    CheckOutOfMemory([&](std::string* why) { return pack && pack->Read("plain", why).has_value(); }, once, __LINE__);
    CheckOutOfMemory([&](std::string* why) { return Splice(source, ops.bytes, {}, why).has_value(); }, once, __LINE__);
  }

  const std::vector<float> rest(16, 1.0f);
  const Bytes moves = MovesSection(93, 94, {1, 2, 3}, 62, rest, {{95, 0, {1, 2}}, {96, 1, {3}}});
  for (const uint32_t kind : {kPaint, kTable, kSmoke, kTrail}) {
    Costume c = Simple(kind);
    c.sections["alpha_santa.moves"] = moves;
    const Bytes costume = PackFor(c);
    const auto art = Pack::Open(costume, &opened);
    for (const bool once : {false, true}) {
      CheckOutOfMemory([&](std::string* why) { return art && Make(*art, c.slot, c.body, {}, why).has_value(); }, once,
                       __LINE__, "could not be decoded");
      CheckOutOfMemory([&](std::string* why) { return art && ReadMoves(*art, c.slot, why).has_value(); }, once,
                       __LINE__);
    }
  }
}

}  // namespace

int main() {
  built_in();
  open_good();
  open_reference();
  open_refusals();
  read_refusals();
  splice_good();
  splice_add();
  splice_refusals();
  why_unwritten();
  slots();
  tiles_inside();
  make_places();
  make_good();
  make_refusals();
  moves_good();
  moves_refusals();
  out_of_memory();
  real_files();
  if (g_fails == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_fails);
  return 1;
}
