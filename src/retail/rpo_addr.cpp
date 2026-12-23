// Real online, milestone 1: player number <-> xuid, game address and XNADDR (WIRE.md W3). See rpo_addr.h.
#include "rpo_addr.h"

#include <algorithm>

namespace doa4::rpo {

bool ValidNumber(uint32_t n) {
  const uint32_t low = n & 0xFFu;
  return n <= kMaxNumber && low != 0 && low != 0xFFu;
}

uint64_t XuidOf(uint32_t n) { return kXuidBase + uint64_t(n); }

bool XuidIsOf(uint32_t n, uint64_t xuid) { return NumberOfXuid(xuid) == std::optional<uint32_t>(n); }

std::optional<uint32_t> NumberOfXuid(uint64_t xuid) {
  if (xuid < kXuidBase || xuid - kXuidBase > kMaxNumber) return std::nullopt;
  const uint32_t n = uint32_t(xuid - kXuidBase);
  if (!ValidNumber(n)) return std::nullopt;
  return n;
}

uint32_t GameAddressOf(uint32_t n) { return kGameNet | n; }

std::optional<uint32_t> NumberOfGameAddress(uint32_t address) {
  if ((address & 0xFF000000u) != kGameNet) return std::nullopt;
  const uint32_t n = address & 0x00FFFFFFu;
  if (!ValidNumber(n)) return std::nullopt;
  return n;
}

std::array<uint8_t, 36> XnAddrOf(uint32_t n) {
  std::array<uint8_t, 36> b{};
  auto put32 = [&b](size_t at, uint32_t v) {
    b[at] = uint8_t(v >> 24);
    b[at + 1] = uint8_t(v >> 16);
    b[at + 2] = uint8_t(v >> 8);
    b[at + 3] = uint8_t(v);
  };
  const uint32_t a = GameAddressOf(n);
  put32(0, a);  // ina
  put32(4, a);  // inaOnline
  b[8] = uint8_t(kGamePort >> 8);  // wPortOnline, big-endian as rp::XnAddrBytes (rp_rules.cpp:103-104)
  b[9] = uint8_t(kGamePort & 0xFF);
  b[10] = 0x02;  // abEnet = 02 44 34 b2 b1 b0
  b[11] = 0x44;
  b[12] = 0x34;
  b[13] = uint8_t(n >> 16);
  b[14] = uint8_t(n >> 8);
  b[15] = uint8_t(n);
  put32(16, n);  // abOnline: n big-endian; 20-31 stay 0
  b[32] = 1;     // platform type Xbox 360, as rp::XnAddrBytes (rp_rules.cpp:108; ledger R67); 33-35 stay 0
  return b;
}

std::optional<uint32_t> NumberOfXnAddr(std::span<const uint8_t, 36> xnaddr) {
  const uint32_t ina = (uint32_t(xnaddr[0]) << 24) | (uint32_t(xnaddr[1]) << 16) | (uint32_t(xnaddr[2]) << 8) |
                       uint32_t(xnaddr[3]);
  const std::optional<uint32_t> n = NumberOfGameAddress(ina);
  if (!n) return std::nullopt;
  const std::array<uint8_t, 36> want = XnAddrOf(*n);
  if (!std::equal(want.begin(), want.end(), xnaddr.begin())) return std::nullopt;
  return n;
}

}  // namespace doa4::rpo
