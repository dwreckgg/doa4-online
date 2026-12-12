#pragma once

// Guard for Gambler's Paradise (Stage 0x11) per-fighter car-headlight callback (sub_825BF2A0).
//
// In retail DOA4, Stage 0x11 is Singles-only, so its static per-fighter light-record array at
// 0x82BDFAB0 only allocates 2 entries of 52 bytes (0x34):
//   slot 0: 0x82BDFAB0..0x82BDFAE3
//   slot 1: 0x82BDFAE4..0x82BDFB17
//
// Immediately at 0x82BDFB18 sits Curve 0 (50 floats, 0x82BDFB18..0x82BDFBE0), the Stage 0x11
// car vertical bobbing table sampled by sub_825C97D0. When Stage 0x11 is played in Tag mode
// (doa4_tag_all_stages), sub_8234F9A8 invokes sub_825BF2A0 with fighter slots r3 = 2 and 3,
// computing r27 = 0x82BDFAB0 + r3 * 52 = 0x82BDFB18 / 0x82BDFB4C and permanently overwriting
// Curve 0 in writable .data for the remainder of the process.
//
// This header holds the pure, host-testable redirect logic: for r5 == 0x82BDFAB0 and r3 >= 2,
// we redirect the 52-byte record onto an 80-byte aligned scratch frame on the guest stack and
// mirror extra slots 2..3 in host memory (seeded from 0x82BDFAB0 at runtime before first use).
// Slots 0..1 run untouched in guest .data, and guest .data at 0x82BDFB18.. is never mutated.

#include <array>
#include <cstdint>
#include <cstring>

namespace doa4::stage11_headlight {

inline constexpr uint32_t kLightArrayAddr = 0x82BDFAB0u;
inline constexpr uint32_t kRecordBytes = 52u;
inline constexpr uint32_t kRetailSlots = 2u;
inline constexpr uint32_t kBobCurve0Addr = kLightArrayAddr + kRetailSlots * kRecordBytes;  // 0x82BDFB18
inline constexpr uint32_t kExtraSlots = 2u;                                                // tag slots 2 and 3

// 16-byte-aligned guest stack frame pushed below old_r1:
//   [new_r1 +  0 .. new_r1 + 15] : backchain word (old_r1) + alignment padding
//   [new_r1 + 16 .. new_r1 + 67] : 52-byte scratch light record (16-byte aligned)
//   [new_r1 + 68 .. new_r1 + 79] : padding up to old_r1
// sub_825BF2A0's prologue saves GPR/FPR/VMX/LR strictly below new_r1 (-96..-8) and allocates
// its own 256-byte frame at [new_r1 - 256 .. new_r1 - 1], so it never overlaps [new_r1 + 16..67].
inline constexpr uint32_t kStackFrameBytes = 80u;
inline constexpr uint32_t kScratchOffset = 16u;
inline constexpr uint32_t kMinStackPtr = 0x1000u;

static_assert(kBobCurve0Addr == 0x82BDFB18u);
static_assert((kStackFrameBytes % 16u) == 0u);
static_assert((kScratchOffset % 16u) == 0u);
static_assert(kScratchOffset + kRecordBytes <= kStackFrameBytes);

struct CallPlan {
  bool redirect = false;
  bool skip = false;
  uint32_t new_r1 = 0;
  uint32_t scratch_addr = 0;
  uint32_t adjusted_r5 = 0;
  int extra_index = -1;
};

inline constexpr bool NeedsRedirect(uint32_t slot, uint32_t array_addr) noexcept {
  return array_addr == kLightArrayAddr && slot >= kRetailSlots;
}

inline constexpr CallPlan PlanCall(uint32_t slot, uint32_t array_addr, uint32_t old_r1) noexcept {
  CallPlan plan{};
  if (!NeedsRedirect(slot, array_addr)) {
    return plan;
  }
  plan.redirect = true;
  if (old_r1 < kMinStackPtr) {
    plan.skip = true;
    return plan;
  }
  plan.new_r1 = (old_r1 - kStackFrameBytes) & ~0xFu;
  plan.scratch_addr = plan.new_r1 + kScratchOffset;
  // sub_825BF2A0 computes r27 = r5 + r3 * 52 (mod 2^32), so adjusted_r5 lands r27 on scratch_addr.
  plan.adjusted_r5 = static_cast<uint32_t>(plan.scratch_addr - slot * kRecordBytes);
  const uint32_t extra = slot - kRetailSlots;
  plan.extra_index = (extra < kExtraSlots) ? static_cast<int>(extra) : -1;
  return plan;
}

class ShadowTable {
 public:
  void SeedTemplateIfNeeded(const uint8_t* slot0_bytes) noexcept {
    if (seeded_ || !slot0_bytes) {
      return;
    }
    std::memcpy(template_.data(), slot0_bytes, kRecordBytes);
    for (auto& rec : extra_) {
      rec = template_;
    }
    seeded_ = true;
  }

  bool seeded() const noexcept { return seeded_; }

  void LoadIntoScratch(int extra_index, uint8_t* dst) const noexcept {
    if (!dst) {
      return;
    }
    if (extra_index >= 0 && static_cast<uint32_t>(extra_index) < kExtraSlots) {
      std::memcpy(dst, extra_[static_cast<size_t>(extra_index)].data(), kRecordBytes);
    } else {
      std::memcpy(dst, template_.data(), kRecordBytes);
    }
  }

  void SaveFromScratch(int extra_index, const uint8_t* src) noexcept {
    if (!src) {
      return;
    }
    if (extra_index >= 0 && static_cast<uint32_t>(extra_index) < kExtraSlots) {
      std::memcpy(extra_[static_cast<size_t>(extra_index)].data(), src, kRecordBytes);
    }
  }

  void ResetForTest() noexcept {
    seeded_ = false;
    template_.fill(0);
    for (auto& rec : extra_) {
      rec.fill(0);
    }
  }

 private:
  bool seeded_ = false;
  std::array<uint8_t, kRecordBytes> template_{};
  std::array<std::array<uint8_t, kRecordBytes>, kExtraSlots> extra_{};
};

}  // namespace doa4::stage11_headlight
