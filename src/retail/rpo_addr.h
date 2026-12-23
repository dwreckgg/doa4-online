// Real online, milestone 1: the addresses the game sees for a player number (WIRE.md W3, the same rule on every PC).
//
// A player number n is 1 to 16,777,214 and its low byte is never 0 or 255 (the server never issues such a number):
// ValidNumber. For n:
// - xuid = 0x0009000000000000 + n;
// - game address = 10.b2.b1.b0 (b2 = bits 16-23 of n, b0 = bits 0-7), held in host order as 0x0A000000 | n; port 1000;
// - XNADDR (36 bytes): ina and inaOnline = the game address (big-endian, as rp::XnAddrBytes writes its addresses),
//   wPortOnline = 1000 (big-endian, rp::XnAddrBytes's port order: 03 E8), abEnet = 02 44 34 b2 b1 b0, abOnline = n as 4
//   big-endian bytes, then 12 zero bytes, then byte 32 (platform type) = 1 as rp::XnAddrBytes writes it (ledger R67),
//   then 3 zero bytes.
//
// The forward functions are formulas, meaningful for a ValidNumber only. Every inverse gives nullopt unless its input
// is exactly the value the forward function gives for a ValidNumber: NumberOfXuid and NumberOfGameAddress check the
// fixed part and the number; NumberOfXnAddr takes the number from ina and then requires all 36 bytes to equal
// XnAddrOf(that number), as the proof's rp::net::CopyOf compares whole records.
//
// The proof's own addresses (rp_rules.h: 10.99.0.k, xuid base + k) decode here as the numbers 0x630000 + k and k: the
// proof's rules live under DOA4_RP=on only and the two modes never mix.
//
// Every function is pure: safe on any thread; no network, no disk.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace doa4::rpo {

inline constexpr uint64_t kXuidBase = 0x0009000000000000ull;
inline constexpr uint32_t kGameNet = 0x0A000000u;  // 10.0.0.0
inline constexpr uint16_t kGamePort = 1000;
inline constexpr uint32_t kMaxNumber = 16777214u;  // 0xFFFFFE

bool ValidNumber(uint32_t n);

uint64_t XuidOf(uint32_t n);
std::optional<uint32_t> NumberOfXuid(uint64_t xuid);
// The id is exactly player number n's. False for a number that is not valid.
bool XuidIsOf(uint32_t n, uint64_t xuid);

uint32_t GameAddressOf(uint32_t n);
std::optional<uint32_t> NumberOfGameAddress(uint32_t address);

std::array<uint8_t, 36> XnAddrOf(uint32_t n);
std::optional<uint32_t> NumberOfXnAddr(std::span<const uint8_t, 36> xnaddr);

}  // namespace doa4::rpo
