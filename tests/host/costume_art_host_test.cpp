// Host test for src/doa4_costume_art.h/.cpp: the art pack's reader and the splice. The packs are built here, byte by
// byte from the format in doa4_costume_art.h (PackOf and Ops below, never the code under test), except the one in
// open_reference, which a Python script wrote. No SDK and no game data; opens no file and no socket.
#include "../../src/doa4_costume_art.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

using doa4::costume_art::Bytes;
using doa4::costume_art::Pack;
using doa4::costume_art::Splice;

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

// None of the three throws: the memory runs out at each allocation in turn, up to the first call that has enough. With
// `once` only that one allocation fails: the words of another refusal then have the memory they need.
template <typename Call>
void CheckOutOfMemory(Call call, bool once, int line) {
  g_fail_once = once;
  int refused = 0;
  bool clean = true;
  for (int n = 0; n < 100; ++n) {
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
      break;
    }
    ++refused;
    clean = clean && !made && why == "out of memory";
  }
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
}

}  // namespace

int main() {
  open_good();
  open_reference();
  open_refusals();
  read_refusals();
  splice_good();
  splice_add();
  splice_refusals();
  why_unwritten();
  out_of_memory();
  if (g_fails == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_fails);
  return 1;
}
