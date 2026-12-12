// Host tests for Gambler's Paradise (Stage 0x11) headlight callback guard (doa4_stage11_headlight.h).

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <unordered_map>

#include "../../src/doa4_stage11_headlight.h"

namespace s11 = doa4::stage11_headlight;

namespace {

int g_checks = 0;
int g_failures = 0;

void Check(bool cond, const char* expr, int line) {
  ++g_checks;
  if (!cond) {
    std::printf("FAIL line %d: %s\n", line, expr);
    ++g_failures;
  }
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

// Minimal mock guest memory covering the two regions touched by sub_825BF2A0:
//   - .data window around 0x82BDFAB0..0x82BDFBE0 (light array + Curve 0)
//   - guest stack window around 0x70010000
//   - output light record buffer at 0x830C6264 (52 bytes)
struct MockGuest {
  static constexpr uint32_t kDataBase = s11::kLightArrayAddr;
  static constexpr uint32_t kCurve0Floats = 50u;
  static constexpr uint32_t kDataSize = s11::kRetailSlots * s11::kRecordBytes + kCurve0Floats * 4u;

  static constexpr uint32_t kStackBase = 0x7000F000u;
  static constexpr uint32_t kStackSize = 0x2000u;
  static constexpr uint32_t kInitialR1 = 0x70010800u;

  std::array<uint8_t, kDataSize> data{};
  std::array<uint8_t, kStackSize> stack{};
  std::array<uint8_t, s11::kRecordBytes> last_loaded_light{};

  uint8_t* Ptr(uint32_t addr) {
    if (addr >= kDataBase && addr < kDataBase + kDataSize) {
      return data.data() + (addr - kDataBase);
    }
    if (addr >= kStackBase && addr < kStackBase + kStackSize) {
      return stack.data() + (addr - kStackBase);
    }
    return nullptr;
  }

  void WriteBE32(uint32_t addr, uint32_t val) {
    uint8_t* p = Ptr(addr);
    CHECK(p != nullptr);
    if (!p) return;
    p[0] = static_cast<uint8_t>((val >> 24) & 0xFFu);
    p[1] = static_cast<uint8_t>((val >> 16) & 0xFFu);
    p[2] = static_cast<uint8_t>((val >> 8) & 0xFFu);
    p[3] = static_cast<uint8_t>(val & 0xFFu);
  }

  uint32_t ReadBE32(uint32_t addr) {
    uint8_t* p = Ptr(addr);
    CHECK(p != nullptr);
    if (!p) return 0;
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
  }

  // Fill slots 0..1 with synthetic template values (distinct static fields at +16,+20,+36,+40,+44)
  // and fill Curve 0 (50 words at 0x82BDFB18) with unique sentinels.
  void InitPristine() {
    data.fill(0);
    stack.fill(0xAA);
    last_loaded_light.fill(0);
    for (uint32_t s = 0; s < s11::kRetailSlots; ++s) {
      const uint32_t base = s11::kLightArrayAddr + s * s11::kRecordBytes;
      WriteBE32(base + 0, 2u);
      WriteBE32(base + 4, 0x3F800000u);
      WriteBE32(base + 8, 0x3F800000u);
      WriteBE32(base + 12, 0x3F800000u);
      WriteBE32(base + 16, 0x11223344u);  // synthetic static field
      WriteBE32(base + 20, 0x55667788u);  // synthetic static field
      WriteBE32(base + 24, 0x00000000u);
      WriteBE32(base + 28, 0x3F000000u);
      WriteBE32(base + 32, 0x00000000u);
      WriteBE32(base + 36, 0x99AABBCCu);  // synthetic static field
      WriteBE32(base + 40, 0xDDEEFF00u);  // synthetic static field
      WriteBE32(base + 44, 0x3F800000u);  // synthetic static field
      WriteBE32(base + 48, 0x42C80000u);
    }
    for (uint32_t i = 0; i < kCurve0Floats; ++i) {
      WriteBE32(s11::kBobCurve0Addr + i * 4u, 0x3E9E0000u + i);
    }
  }

  bool Curve0Intact() {
    for (uint32_t i = 0; i < kCurve0Floats; ++i) {
      if (ReadBE32(s11::kBobCurve0Addr + i * 4u) != 0x3E9E0000u + i) {
        return false;
      }
    }
    return true;
  }

  // Faithful model of sub_825BF2A0's prologue stack writes, r27 calculation, record field writes,
  // and 52-byte copy out to the light-load buffer.
  void RunSimulatedSub825BF2A0(uint32_t r3_slot, uint32_t r5_base, uint32_t r1_sp, bool car_near,
                               uint32_t car_x_bits, uint32_t car_y_bits, uint32_t car_z_bits) {
    // Prologue saves at [r1 - 96 .. r1 - 8] and stwu r1, -256(r1).
    for (uint32_t off = 8; off <= 96; off += 4) {
      WriteBE32(r1_sp - off, 0xCC000000u | off);
    }
    WriteBE32(r1_sp - 256u, r1_sp);

    // Exact addressing from sub_825BF2A0:
    //   mulli r10, r3, 52
    //   add   r27, r10, r5
    const uint32_t r27 = static_cast<uint32_t>(r3_slot * s11::kRecordBytes + r5_base);
    if (car_near) {
      WriteBE32(r27 + 0, 2u);
      WriteBE32(r27 + 4, 0x3F400000u);
      WriteBE32(r27 + 8, 0x3F200000u);
      WriteBE32(r27 + 12, 0x3F000000u);
      WriteBE32(r27 + 24, car_x_bits);
      WriteBE32(r27 + 28, car_y_bits);
      WriteBE32(r27 + 32, car_z_bits);
      WriteBE32(r27 + 48, 0x420C0000u);  // 35.0f
    } else {
      WriteBE32(r27 + 0, 0u);
      WriteBE32(r27 + 4, 0u);
      WriteBE32(r27 + 8, 0u);
      WriteBE32(r27 + 12, 0u);
    }

    // Copy all 13 words from r27 to the light-load destination.
    uint8_t* src = Ptr(r27);
    CHECK(src != nullptr);
    if (src) {
      std::memcpy(last_loaded_light.data(), src, s11::kRecordBytes);
    }
  }
};

uint32_t ReadBE32FromBuf(const std::array<uint8_t, s11::kRecordBytes>& buf, uint32_t off) {
  return (uint32_t(buf[off + 0]) << 24) | (uint32_t(buf[off + 1]) << 16) |
         (uint32_t(buf[off + 2]) << 8) | uint32_t(buf[off + 3]);
}

void TestPlanDecisionsAndAddressing() {
  CHECK(!s11::NeedsRedirect(0, s11::kLightArrayAddr));
  CHECK(!s11::NeedsRedirect(1, s11::kLightArrayAddr));
  CHECK(s11::NeedsRedirect(2, s11::kLightArrayAddr));
  CHECK(s11::NeedsRedirect(3, s11::kLightArrayAddr));
  CHECK(s11::NeedsRedirect(4, s11::kLightArrayAddr));
  CHECK(!s11::NeedsRedirect(2, 0x831824A0u));  // another stage's table

  for (uint32_t slot : {2u, 3u, 4u, 7u}) {
    const s11::CallPlan plan = s11::PlanCall(slot, s11::kLightArrayAddr, MockGuest::kInitialR1);
    CHECK(plan.redirect);
    CHECK(!plan.skip);
    CHECK((plan.new_r1 % 16u) == 0u);
    CHECK((plan.scratch_addr % 16u) == 0u);
    CHECK(plan.new_r1 < MockGuest::kInitialR1);
    CHECK(plan.scratch_addr >= plan.new_r1 + 16u);
    CHECK(plan.scratch_addr + s11::kRecordBytes <= MockGuest::kInitialR1);
    // Reconstruct r27 exactly as sub_825BF2A0 does.
    const uint32_t r27 = static_cast<uint32_t>(slot * s11::kRecordBytes + plan.adjusted_r5);
    CHECK(r27 == plan.scratch_addr);
    CHECK(plan.extra_index == (slot < 4u ? static_cast<int>(slot - 2u) : -1));
  }

  // Unaligned old_r1 still yields 16-byte-aligned new_r1 & scratch_addr strictly below old_r1.
  {
    const uint32_t unaligned_r1 = 0x7001080Cu;
    const s11::CallPlan plan = s11::PlanCall(2u, s11::kLightArrayAddr, unaligned_r1);
    CHECK(plan.redirect && !plan.skip);
    CHECK((plan.new_r1 % 16u) == 0u);
    CHECK((plan.scratch_addr % 16u) == 0u);
    CHECK(plan.scratch_addr + s11::kRecordBytes <= unaligned_r1);
  }

  // Tiny/bogus stack pointer skips defensively rather than overflowing .data.
  {
    const s11::CallPlan plan = s11::PlanCall(2u, s11::kLightArrayAddr, 0x40u);
    CHECK(plan.redirect);
    CHECK(plan.skip);
  }
}

void TestUnguardedReproducesBugAndGuardedProtectsCurve0() {
  MockGuest guest;
  guest.InitPristine();

  // 1) Prove the unguarded bug: calling slot 2 directly on 0x82BDFAB0 corrupts Curve 0[0..12].
  guest.RunSimulatedSub825BF2A0(2u, s11::kLightArrayAddr, MockGuest::kInitialR1, true,
                                0x40000000u, 0xBF000000u, 0x42480000u);
  CHECK(!guest.Curve0Intact());
  CHECK(guest.ReadBE32(s11::kBobCurve0Addr + 24u) == 0x40000000u);  // Curve 0[6] = car.x (+2.0f)
  CHECK(guest.ReadBE32(s11::kBobCurve0Addr + 48u) == 0x420C0000u);  // Curve 0[12] = 35.0f

  // 2) Now test with the guard enabled across slots 0, 1, 2, 3, and defensive slot 4.
  guest.InitPristine();
  // Put caller sentinel bytes at [kInitialR1 .. kInitialR1 + 64) to verify caller frame untouched.
  for (uint32_t off = 0; off < 64u; off += 4u) {
    guest.WriteBE32(MockGuest::kInitialR1 + off, 0x55AA0000u + off);
  }

  s11::ShadowTable shadow;
  auto invoke_guarded = [&](uint32_t slot, bool car_near, uint32_t cx, uint32_t cy, uint32_t cz) {
    shadow.SeedTemplateIfNeeded(guest.Ptr(s11::kLightArrayAddr));
    if (!s11::NeedsRedirect(slot, s11::kLightArrayAddr)) {
      guest.RunSimulatedSub825BF2A0(slot, s11::kLightArrayAddr, MockGuest::kInitialR1, car_near,
                                    cx, cy, cz);
      return;
    }
    const s11::CallPlan plan = s11::PlanCall(slot, s11::kLightArrayAddr, MockGuest::kInitialR1);
    CHECK(plan.redirect && !plan.skip);
    uint8_t* scratch = guest.Ptr(plan.scratch_addr);
    shadow.LoadIntoScratch(plan.extra_index, scratch);
    guest.WriteBE32(plan.new_r1, MockGuest::kInitialR1);
    guest.RunSimulatedSub825BF2A0(slot, plan.adjusted_r5, plan.new_r1, car_near, cx, cy, cz);
    shadow.SaveFromScratch(plan.extra_index, scratch);
  };

  // Frame 1: slots 0..3 all see distinct nearby cars.
  invoke_guarded(0u, true, 0x3F800000u, 0x3F000000u, 0x41200000u);
  invoke_guarded(1u, true, 0xBF800000u, 0x3F000000u, 0xC1200000u);
  invoke_guarded(2u, true, 0x40000000u, 0xBF000000u, 0x42480000u);
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 0u) == 2u);
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 16u) == 0x11223344u);  // static template kept
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 20u) == 0x55667788u);  // static template kept
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 24u) == 0x40000000u);  // slot 2 car.x
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 36u) == 0x99AABBCCu);  // static template kept
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 40u) == 0xDDEEFF00u);  // static template kept
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 44u) == 0x3F800000u);  // static template kept
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 48u) == 0x420C0000u);  // 35.0f

  invoke_guarded(3u, true, 0x40400000u, 0x3E800000u, 0xC2200000u);
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 24u) == 0x40400000u);  // slot 3 car.x
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 16u) == 0x11223344u);

  // Defensive slot 4 (transient, not persisted, still never overflows).
  invoke_guarded(4u, true, 0x40800000u, 0x3E800000u, 0x42000000u);

  // Frame 2: slot 2 has no nearby car; verify it zeroes +0..+12 while keeping its own +24..+48
  // from Frame 1 (independent of slot 3!) and static fields.
  invoke_guarded(2u, false, 0, 0, 0);
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 0u) == 0u);
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 4u) == 0u);
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 16u) == 0x11223344u);
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 24u) == 0x40000000u);  // slot 2's own persisted x
  CHECK(ReadBE32FromBuf(guest.last_loaded_light, 44u) == 0x3F800000u);

  // Curve 0 must be 100% untouched bit-for-bit!
  CHECK(guest.Curve0Intact());

  // Slots 0 and 1 in .data must retain their own values undisturbed by slots 2..4.
  CHECK(guest.ReadBE32(s11::kLightArrayAddr + 24u) == 0x3F800000u);
  CHECK(guest.ReadBE32(s11::kLightArrayAddr + s11::kRecordBytes + 24u) == 0xBF800000u);

  // Caller stack frame must be completely untouched.
  for (uint32_t off = 0; off < 64u; off += 4u) {
    CHECK(guest.ReadBE32(MockGuest::kInitialR1 + off) == 0x55AA0000u + off);
  }
}

}  // namespace

int main() {
  TestPlanDecisionsAndAddressing();
  TestUnguardedReproducesBugAndGuardedProtectsCurve0();
  if (g_failures) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  return 0;
}
