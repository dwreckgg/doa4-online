// Host test for the real-online addresses (src/retail/rpo_addr.h, rpo_addr.cpp). Built and run by
// run_rpo_addr_test.bat. Writes no file, opens no socket.
//
// Oracle: WIRE.md W3 (notes/plans/2026-11-24-doa4-real-online-m1/WIRE.md), copied below by hand as literals; the
// XNADDR port's byte order is the one rp::XnAddrBytes uses (src/retail/rp_rules.cpp:103-104: b[8] = port >> 8,
// b[9] = port & 0xFF, so 1000 is 03 E8).
//
// Wrong versions these fixtures exclude: a little-endian address or port (n = 0x010203 has three different bytes;
// the port literal is 03 E8); a platform byte at 32 left 0 (W3 after ledger R67: 1, as rp::XnAddrBytes writes it at
// rp_rules.cpp:108; a record with 0 there is refused); the proof's 0xCC abEnet; an
// inverse that reads only the low 32 bits of a xuid (base + 0x100000001 would give 1) or only the low 24 bits of an
// address (11.1.2.3); a ValidNumber that checks only the low byte (0x01000001), only the range (0x0102FF), or the bound
// one off at either edge (0xFFFFFE accepted, 0xFFFFFF refused); an XNADDR inverse that checks only ina (each other
// field changed alone is refused); a sign-extended byte (n = 0xABCDEF, bytes over 0x7F).

#include "../../src/retail/rpo_addr.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>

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

using namespace doa4::rpo;
using Bytes36 = std::array<uint8_t, 36>;

namespace {

std::optional<uint32_t> Inv(const Bytes36& b) { return NumberOfXnAddr(std::span<const uint8_t, 36>(b)); }

constexpr uint64_t kBase = 0x0009000000000000ull;  // W3 literal, not the header's constant

}  // namespace

int main() {
  std::printf("group: literals for n = 0x010203\n");
  {
    const uint32_t n = 0x010203;
    CHECK(XuidOf(n) == 0x0009000000010203ull);
    CHECK(GameAddressOf(n) == 0x0A010203u);  // 10.1.2.3 in host order
    const Bytes36 want = {0x0A, 0x01, 0x02, 0x03,                     // 0-3 ina
                          0x0A, 0x01, 0x02, 0x03,                     // 4-7 inaOnline
                          0x03, 0xE8,                                 // 8-9 wPortOnline 1000, rp::XnAddrBytes order
                          0x02, 0x44, 0x34, 0x01, 0x02, 0x03,         // 10-15 abEnet
                          0x00, 0x01, 0x02, 0x03,                     // 16-19 abOnline: n big-endian
                          0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,         // 20-31 zero
                          0x01,                                       // 32 platform type: 1 (R67, rp_rules.cpp:108)
                          0, 0, 0};                                   // 33-35 zero
    CHECK(XnAddrOf(n) == want);
    CHECK(NumberOfXuid(0x0009000000010203ull) == std::optional<uint32_t>(n));
    CHECK(XuidIsOf(n, 0x0009000000010203ull));
    CHECK(!XuidIsOf(n, 0x0009000000010204ull) && !XuidIsOf(n + 1, 0x0009000000010203ull));
    CHECK(!XuidIsOf(0, 0x0009000000000000ull) && !XuidIsOf(0, 0));  // no player, no id: never a match
    CHECK(NumberOfGameAddress(0x0A010203u) == std::optional<uint32_t>(n));
    CHECK(Inv(want) == std::optional<uint32_t>(n));
    CHECK(ValidNumber(n));
  }

  std::printf("group: literals for n = 0xABCDEF (bytes over 0x7F)\n");
  {
    const uint32_t n = 0xABCDEF;
    CHECK(XuidOf(n) == 0x0009000000ABCDEFull);
    CHECK(GameAddressOf(n) == 0x0AABCDEFu);
    const Bytes36 want = {0x0A, 0xAB, 0xCD, 0xEF, 0x0A, 0xAB, 0xCD, 0xEF, 0x03, 0xE8, 0x02, 0x44,
                          0x34, 0xAB, 0xCD, 0xEF, 0x00, 0xAB, 0xCD, 0xEF, 0,    0,    0,    0,
                          0,    0,    0,    0,    0,    0,    0,    0,    1,    0,    0,    0};  // 32 = 1
    CHECK(XnAddrOf(n) == want);
    CHECK(Inv(want) == std::optional<uint32_t>(n));
    CHECK(NumberOfXuid(0x0009000000ABCDEFull) == std::optional<uint32_t>(n));
    CHECK(NumberOfGameAddress(0x0AABCDEFu) == std::optional<uint32_t>(n));
  }

  std::printf("group: the proof's 10.99.0.1 is the number 0x630001\n");
  {
    CHECK(NumberOfGameAddress(0x0A630001u) == std::optional<uint32_t>(0x630001u));
    CHECK(ValidNumber(0x630001u));
  }

  std::printf("group: ValidNumber at its edges\n");
  {
    CHECK(!ValidNumber(0));
    CHECK(ValidNumber(1));           // first accepted
    CHECK(ValidNumber(0xFE));
    CHECK(!ValidNumber(0xFF));       // low byte 255
    CHECK(!ValidNumber(0x100));      // low byte 0
    CHECK(ValidNumber(0x101));
    CHECK(!ValidNumber(0x0102FF));   // low byte 255 inside the range
    CHECK(!ValidNumber(0x010200));   // low byte 0 inside the range
    CHECK(ValidNumber(16777214u));   // W3's top, 0xFFFFFE: last accepted
    CHECK(!ValidNumber(16777215u));  // 0xFFFFFF
    CHECK(!ValidNumber(0x01000001u));  // above the range with a good low byte
    CHECK(!ValidNumber(0xFFFFFFFEu));
  }

  std::printf("group: round trips\n");
  {
    const uint32_t ns[] = {1u, 0xFEu, 0x101u, 0x630001u, 0x123456u, 16777214u};
    for (uint32_t n : ns) {
      CHECK(ValidNumber(n));
      CHECK(NumberOfXuid(XuidOf(n)) == std::optional<uint32_t>(n));
      CHECK(NumberOfGameAddress(GameAddressOf(n)) == std::optional<uint32_t>(n));
      CHECK(Inv(XnAddrOf(n)) == std::optional<uint32_t>(n));
      CHECK(XuidOf(n) == kBase + n);
      CHECK(GameAddressOf(n) == (0x0A000000u | n));
    }
  }

  std::printf("group: NumberOfXuid refuses\n");
  {
    CHECK(!NumberOfXuid(kBase).has_value());                // n 0
    CHECK(!NumberOfXuid(kBase + 0x010200).has_value());     // low byte 0
    CHECK(!NumberOfXuid(kBase + 0x0102FF).has_value());     // low byte 255
    CHECK(!NumberOfXuid(kBase + 0xFFFFFF).has_value());     // above W3's top
    CHECK(!NumberOfXuid(kBase + 0x01000001).has_value());   // above the range, good low byte
    CHECK(!NumberOfXuid(kBase + 0x100000001ull).has_value());  // low 32 bits read alone would give 1
    CHECK(!NumberOfXuid(kBase - 1).has_value());            // below the base
    CHECK(!NumberOfXuid(0x0109000000010203ull).has_value());  // another top part, number bits valid
    CHECK(!NumberOfXuid(0x0000000000010203ull).has_value());
    CHECK(NumberOfXuid(kBase + 16777214u) == std::optional<uint32_t>(16777214u));
    CHECK(NumberOfXuid(kBase + 1) == std::optional<uint32_t>(1u));
  }

  std::printf("group: NumberOfGameAddress refuses\n");
  {
    CHECK(!NumberOfGameAddress(0x0B010203u).has_value());  // 11.1.2.3
    CHECK(!NumberOfGameAddress(0x00010203u).has_value());
    CHECK(!NumberOfGameAddress(0x8A010203u).has_value());  // top byte with 10 in its low bits
    CHECK(!NumberOfGameAddress(0x0A010200u).has_value());  // low byte 0
    CHECK(!NumberOfGameAddress(0x0A0102FFu).has_value());  // low byte 255
    CHECK(!NumberOfGameAddress(0x0A000000u).has_value());
    CHECK(!NumberOfGameAddress(0x0AFFFFFFu).has_value());
    CHECK(NumberOfGameAddress(0x0AFFFFFEu) == std::optional<uint32_t>(16777214u));
    CHECK(NumberOfGameAddress(0x0A000001u) == std::optional<uint32_t>(1u));
  }

  std::printf("group: NumberOfXnAddr refuses (one field changed at a time from a good record)\n");
  {
    const Bytes36 good = XnAddrOf(0x010203);
    CHECK(Inv(good) == std::optional<uint32_t>(0x010203u));  // control: the base record is accepted
    {
      Bytes36 b = good;  // 11.1.2.3 in both ina fields
      b[0] = 0x0B;
      b[4] = 0x0B;
      CHECK(!Inv(b).has_value());
    }
    {
      Bytes36 b = good;  // abEnet's last byte does not match ina
      b[15] = 0x04;
      CHECK(!Inv(b).has_value());
    }
    {
      Bytes36 b = good;  // abEnet's prefix (02 44 34) wrong
      b[10] = 0x00;
      CHECK(!Inv(b).has_value());
    }
    {
      Bytes36 b = good;  // the proof's abEnet (CC CC CC CC CC index)
      for (size_t i = 10; i < 15; ++i) b[i] = 0xCC;
      b[15] = 0x03;
      CHECK(!Inv(b).has_value());
    }
    {
      Bytes36 b = good;  // inaOnline differs from ina
      b[7] = 0x04;
      CHECK(!Inv(b).has_value());
    }
    {
      Bytes36 b = good;  // port little-endian
      b[8] = 0xE8;
      b[9] = 0x03;
      CHECK(!Inv(b).has_value());
    }
    {
      Bytes36 b = good;  // abOnline's number differs
      b[19] = 0x04;
      CHECK(!Inv(b).has_value());
    }
    {
      Bytes36 b = good;  // the platform byte left at 0 (W3 after R67: 1, as rp::XnAddrBytes)
      CHECK(good[32] == 1);
      b[32] = 0;
      CHECK(!Inv(b).has_value());
    }
    {
      Bytes36 b = good;  // the last byte
      b[35] = 1;
      CHECK(!Inv(b).has_value());
    }
    // Consistent records for numbers that are not valid: low byte 0, low byte 255.
    CHECK(!Inv(XnAddrOf(0x010200)).has_value());
    CHECK(!Inv(XnAddrOf(0x0102FF)).has_value());
    CHECK(!Inv(Bytes36{}).has_value());
  }

  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
