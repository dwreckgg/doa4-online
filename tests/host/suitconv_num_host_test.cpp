// Host test for src/doa4_suitconv_num.cpp (the suit converter's floating-point environment and Python / numpy numeric
// primitives), against bit-exact pins from the real interpreter (suitconv_pins.h, written by make_suitconv_pins.py
// under CPython 3.12.1 + numpy 1.26.3). Built and run by run_suitconv_num_test.bat with the converter's compile flags.
//
// Groups: num_pins_match_python (bit equality per pin; where the pins name a plausible wrong implementation, NOT that
// value either), exp_atan2_within_one_ulp, fp_env_guard_restores, run_under_convert_env, contraction_probe_unfused,
// fused_dot (SoftFma and NpDotFused: Fraction-computed fma pins, the round-to-odd pins, np.linalg.norm pins),
// X040 Task 8's x040_argmax (np.argmax pins), X040 Task 6's x040_sin_cos (within 1 ulp), x040_interp, x040_arange.
// The runner also scans the converter objects (suitconv_fp_scan.py) and fails before this test runs on any hit.
// Last line: "PASSED: N checks, 0 failures" or "FAILED: N checks, M failures".

#include "../../src/doa4_suitconv_num.h"
#include "suitconv_pins.h"

#include <immintrin.h>

#include <bit>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace doa4::suitconv;
using namespace doa4::suitconv::num;
namespace P = suitconv_pins;

static int g_checks = 0;
static int g_failures = 0;
static int g_printed = 0;  // failure lines printed in the current group (capped, every failure still counts)
static constexpr int kPrintCap = 25;

static void Check(bool ok, const char* fmt, ...) {
  ++g_checks;
  if (ok) return;
  ++g_failures;
  if (g_printed++ >= kPrintCap) return;
  std::printf("FAIL ");
  va_list ap;
  va_start(ap, fmt);
  std::vprintf(fmt, ap);
  va_end(ap);
  std::printf("\n");
}

static void BeginGroup(const char* name) {
  g_printed = 0;
  std::printf("== %s\n", name);
}

static void EndGroup(const char* name, int checks0, int failures0) {
  int fails = g_failures - failures0;
  if (g_printed > kPrintCap) std::printf("   (%d more failure lines not printed)\n", g_printed - kPrintCap);
  std::printf("   %s: %d checks, %d failures\n", name, g_checks - checks0, fails);
}

static double D(uint64_t b) { return std::bit_cast<double>(b); }
static uint64_t B(double d) { return std::bit_cast<uint64_t>(d); }
static unsigned long long U(uint64_t v) { return static_cast<unsigned long long>(v); }

// Runs one pin's checks; an exception from the code under test fails that pin instead of ending the run.
template <typename F>
static void Pin(const char* what, size_t index, F&& f) {
  try {
    f();
  } catch (const std::exception& e) {
    Check(false, "%s pin %zu threw: %s", what, index, e.what());
  } catch (...) {
    Check(false, "%s pin %zu threw a non-standard exception", what, index);
  }
}

// A call that must throw ConvertError with exactly `message`; any other outcome fails, naming what happened.
template <typename F>
static void CheckThrows(F&& f, const char* message, const char* what) {
  std::string got = "returned normally";
  bool ok = false;
  try {
    f();
  } catch (const ConvertError& e) {
    got = std::string("ConvertError: ") + e.what();
    ok = std::strcmp(e.what(), message) == 0;
  } catch (...) {
    got = "another exception type";
  }
  Check(ok, "%s: expected ConvertError \"%s\", %s", what, message, got.c_str());
}

// ---------------------------------------------------------------------------------------------------------------
static void PySumPins() {
  for (size_t i = 0; i < P::kSumCount; i += 4) {
    const uint64_t off = P::kSum[i], n = P::kSum[i + 1], want = P::kSum[i + 2], naive = P::kSum[i + 3];
    PySum s;
    for (uint64_t k = 0; k < n; ++k) s.Add(D(P::kSumIn[off + k]));
    const uint64_t got = B(s.Result());
    Check(got == want, "PySum pin %zu (n=%llu): got 0x%016llx, want 0x%016llx", i / 4, U(n), U(got), U(want));
    if (naive != want)
      Check(got != naive, "PySum pin %zu: got the naive loop's 0x%016llx", i / 4, U(naive));
  }
}

static void FloorDivPins() {
  for (size_t i = 0; i < P::kFloorDivCount; i += 4) {
    const double x = D(P::kFloorDiv[i]), y = D(P::kFloorDiv[i + 1]);
    const uint64_t want = P::kFloorDiv[i + 2], alt = P::kFloorDiv[i + 3];
    Pin("PyFloorDiv", i / 4, [&] {
      const uint64_t got = B(PyFloorDiv(x, y));
      Check(got == want, "PyFloorDiv(0x%016llx, 0x%016llx): got 0x%016llx, want 0x%016llx", U(B(x)), U(B(y)), U(got),
            U(want));
      if (alt != want)
        Check(got != alt, "PyFloorDiv(0x%016llx, 0x%016llx): got floor(x / y) 0x%016llx", U(B(x)), U(B(y)), U(alt));
    });
  }
  CheckThrows([] { PyFloorDiv(1.0, 0.0); }, P::kFloorDivZeroMessage, "PyFloorDiv(1, 0)");
  CheckThrows([] { PyFloorDiv(-1.0, -0.0); }, P::kFloorDivZeroMessage, "PyFloorDiv(-1, -0)");
}

static void RoundPins() {
  for (size_t i = 0; i < P::kRoundCount; i += 4) {
    const double x = D(P::kRound[i]);
    const int n = static_cast<int>(P::kRound[i + 1]);
    const uint64_t want = P::kRound[i + 2], alt = P::kRound[i + 3];
    Pin("PyRoundDigits", i / 4, [&] {
      const uint64_t got = B(PyRoundDigits(x, n));
      Check(got == want, "PyRoundDigits(0x%016llx, %d): got 0x%016llx, want 0x%016llx", U(B(x)), n, U(got), U(want));
      if (alt != want)
        Check(got != alt, "PyRoundDigits(0x%016llx, %d): got the floor formula's 0x%016llx", U(B(x)), n, U(alt));
    });
  }
  for (int bad : {-1, 18}) {
    std::string got = "returned normally";
    bool ok = false;
    try {
      PyRoundDigits(1.5, bad);
    } catch (const ConvertError& e) {
      got = e.what();
      ok = got.find("ndigits") != std::string::npos;
    } catch (...) {
      got = "another exception type";
    }
    Check(ok, "PyRoundDigits(1.5, %d): expected a ConvertError naming ndigits, %s", bad, got.c_str());
  }
  for (size_t i = 0; i < P::kRoundHalfEvenCount; i += 3) {
    const double x = D(P::kRoundHalfEven[i]);
    const uint64_t want = P::kRoundHalfEven[i + 1], alt = P::kRoundHalfEven[i + 2];
    Pin("RoundHalfEven", i / 3, [&] {
      const uint64_t got = B(RoundHalfEven(x));
      Check(got == want, "RoundHalfEven(0x%016llx): got 0x%016llx, want 0x%016llx", U(B(x)), U(got), U(want));
      if (alt != want) Check(got != alt, "RoundHalfEven(0x%016llx): got C round()'s 0x%016llx", U(B(x)), U(alt));
    });
  }
  CheckThrows([] { RoundHalfEven(INFINITY); }, P::kRoundInfMessage, "RoundHalfEven(inf)");
  CheckThrows([] { RoundHalfEven(-INFINITY); }, P::kRoundInfMessage, "RoundHalfEven(-inf)");
  CheckThrows([] { RoundHalfEven(NAN); }, P::kRoundNanMessage, "RoundHalfEven(nan)");
}

static void PackPins() {
  for (size_t i = 0; i < P::kPackF32Count; i += 2) {
    const double x = D(P::kPackF32[i]);
    const uint32_t want = static_cast<uint32_t>(P::kPackF32[i + 1]);
    Pin("PackF32", i / 2, [&] {
      const uint32_t got = std::bit_cast<uint32_t>(PackF32(x));
      Check(got == want, "PackF32(0x%016llx): got 0x%08x, want 0x%08x", U(B(x)), got, want);
    });
  }
  for (size_t i = 0; i < P::kPackF32OverflowCount; ++i) {
    const double x = D(P::kPackF32Overflow[i]);
    char what[64];
    std::snprintf(what, sizeof what, "PackF32(0x%016llx)", U(B(x)));
    CheckThrows([x] { PackF32(x); }, P::kPackF32Message, what);
  }
  for (size_t i = 0; i < P::kPackF16Count; i += 3) {
    const double x = D(P::kPackF16[i]);
    const uint64_t want = P::kPackF16[i + 1], alt = P::kPackF16[i + 2];
    Pin("PackF16", i / 3, [&] {
      const uint16_t got = PackF16(x);
      Check(got == want, "PackF16(0x%016llx): got 0x%04x, want 0x%04llx", U(B(x)), got, U(want));
      if (alt != want)
        Check(got != alt, "PackF16(0x%016llx): got the through-float value 0x%04llx", U(B(x)), U(alt));
    });
  }
  for (size_t i = 0; i < P::kPackF16OverflowCount; ++i) {
    const double x = D(P::kPackF16Overflow[i]);
    char what[64];
    std::snprintf(what, sizeof what, "PackF16(0x%016llx)", U(B(x)));
    CheckThrows([x] { PackF16(x); }, P::kPackF16Message, what);
  }
  for (size_t i = 0; i < P::kHalfToDoubleCount; i += 2) {
    const uint16_t h = static_cast<uint16_t>(P::kHalfToDouble[i]);
    const uint64_t want = P::kHalfToDouble[i + 1], got = B(HalfToDouble(h));
    Check(got == want, "HalfToDouble(0x%04x): got 0x%016llx, want 0x%016llx", h, U(got), U(want));
  }
  uint64_t fnv = 0xcbf29ce484222325ull;
  for (uint32_t h = 0; h < 65536; ++h) {
    const uint64_t bits = B(HalfToDouble(static_cast<uint16_t>(h)));
    for (int k = 0; k < 8; ++k) {
      fnv ^= (bits >> (8 * k)) & 0xFF;
      fnv *= 0x100000001b3ull;
    }
  }
  Check(fnv == P::kHalfToDoubleDigest, "HalfToDouble over all 65536 halves: digest 0x%016llx, want 0x%016llx", U(fnv),
        U(P::kHalfToDoubleDigest));
}

static const char* kKindName[] = {"NpSumLastAxis", "NpSumAxis0", "NpSum1D", "NpMean1D", "NpMeanAxis0",
                                  "NpMedianAxis0"};

static void ReductionPins() {
  std::vector<double> pool(P::kPoolCount);
  for (size_t i = 0; i < P::kPoolCount; ++i) pool[i] = D(P::kPool[i]);
  for (size_t c = 0; c < P::kRedCount; c += 5) {
    const uint32_t kind = P::kRed[c], off = P::kRed[c + 1], rows = P::kRed[c + 2], cols = P::kRed[c + 3],
                   out0 = P::kRed[c + 4];
    const std::span<const double> in(pool.data() + off, size_t(rows) * cols);
    std::vector<double> got;
    if (kind > 5) {
      Check(false, "reduction case %zu: unknown kind %u", c / 5, kind);
      continue;
    }
    bool threw = false;
    Pin(kKindName[kind], c / 5, [&] {
      try {
        switch (kind) {
          case 0:
            for (uint32_t r = 0; r < rows; ++r) got.push_back(NpSumLastAxis(in.subspan(size_t(r) * cols, cols)));
            break;
          case 1:
            got.resize(cols);
            NpSumAxis0(in, cols, got);
            break;
          case 2:
            got.push_back(NpSum1D(in));
            break;
          case 3:
            got.push_back(NpMean1D(in));
            break;
          case 4:
            got.resize(cols);
            NpMeanAxis0(in, cols, got);
            break;
          case 5:
            got.resize(cols);
            NpMedianAxis0(in, cols, got);
            break;
        }
      } catch (...) {
        threw = true;
        throw;
      }
    });
    if (threw) continue;
    const size_t want_n = kind == 0 ? rows : (kind == 2 || kind == 3) ? 1 : cols;
    Check(got.size() == want_n, "%s case %zu: %zu outputs, want %zu", kKindName[kind], c / 5, got.size(), want_n);
    for (size_t k = 0; k < got.size(); ++k) {
      const uint64_t* o = &P::kRedOut[(size_t(out0) + k) * 4];
      const uint64_t g = B(got[k]);
      Check(g == o[0], "%s case %zu (%ux%u) output %zu: got 0x%016llx, want 0x%016llx", kKindName[kind], c / 5, rows,
            cols, k, U(g), U(o[0]));
      static const char* kCand[] = {"sequential", "pairwise", "pairwise per 8192 chunk"};
      for (int j = 0; j < 3; ++j)
        if (o[1 + j] != o[0])
          Check(g != o[1 + j], "%s case %zu output %zu: got the %s association's 0x%016llx", kKindName[kind], c / 5, k,
                kCand[j], U(o[1 + j]));
    }
  }
  for (size_t i = 0; i < P::kPercentileCount; i += 6) {
    const uint64_t off = P::kPercentile[i], n = P::kPercentile[i + 1];
    const double q = D(P::kPercentile[i + 2]);
    const uint64_t want = P::kPercentile[i + 3], other = P::kPercentile[i + 4], hi = P::kPercentile[i + 5];
    std::vector<double> v(pool.begin() + off, pool.begin() + off + n);
    Pin("NpPercentileLinear", i / 6, [&] {
      const uint64_t got = B(NpPercentileLinear(v, q));
      Check(got == want, "NpPercentileLinear pin %zu (n=%llu, q=%g, t %s 0.5): got 0x%016llx, want 0x%016llx", i / 6,
            U(n), q, hi ? ">=" : "<", U(got), U(want));
      if (other != want)
        Check(got != other, "NpPercentileLinear pin %zu (t %s 0.5): got the other _lerp branch 0x%016llx", i / 6,
              hi ? ">=" : "<", U(other));
    });
  }
  for (size_t i = 0; i < P::kLinspaceCount; i += 4) {
    const double a = D(P::kLinspace[i]), b = D(P::kLinspace[i + 1]);
    const int num = static_cast<int>(P::kLinspace[i + 2]);
    const uint64_t out0 = P::kLinspace[i + 3];
    Pin("NpLinspace", i / 4, [&] {
      const std::vector<double> y = NpLinspace(a, b, num);
      Check(y.size() == size_t(num), "NpLinspace pin %zu: %zu values, want %d", i / 4, y.size(), num);
      for (size_t k = 0; k < y.size() && k < size_t(num); ++k)
        Check(B(y[k]) == P::kLinspaceOut[out0 + k], "NpLinspace pin %zu value %zu: got 0x%016llx, want 0x%016llx",
              i / 4, k, U(B(y[k])), U(P::kLinspaceOut[out0 + k]));
    });
  }
  for (size_t i = 0; i < P::kRadiansCount; i += 2) {
    const uint64_t got = B(NpRadians(D(P::kRadians[i])));
    Check(got == P::kRadians[i + 1], "NpRadians(0x%016llx): got 0x%016llx, want 0x%016llx", U(P::kRadians[i]), U(got),
          U(P::kRadians[i + 1]));
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Distance in units in the last place between two doubles of the same kind; NaN only matches NaN, and two zeros
// of different sign are 1 apart (a sign error on a zero is an error).
static uint64_t UlpDistance(double a, double b) {
  if (std::isnan(a) || std::isnan(b)) return (std::isnan(a) && std::isnan(b)) ? 0 : UINT64_MAX;
  if (a == 0.0 && b == 0.0) return std::signbit(a) == std::signbit(b) ? 0 : 1;
  auto ordered = [](double d) {
    const int64_t i = std::bit_cast<int64_t>(d);
    return i < 0 ? INT64_MIN - i : i;
  };
  const int64_t ia = ordered(a), ib = ordered(b);
  return ia > ib ? uint64_t(ia) - uint64_t(ib) : uint64_t(ib) - uint64_t(ia);
}

static void ExpAtan2() {
  uint64_t worst = 0, worst_in = 0, ones = 0;
  for (size_t i = 0; i < P::kExpCount; i += 2) {
    const double x = D(P::kExp[i]), y = Exp(x), want = D(P::kExp[i + 1]);
    const uint64_t d = UlpDistance(y, want);
    if (d > worst) worst = d, worst_in = B(x);
    ones += d == 1;
    Check(d <= 1, "Exp(0x%016llx) = 0x%016llx, numpy 0x%016llx: %llu ulp", U(B(x)), U(B(y)), U(B(want)), U(d));
  }
  std::printf("   Exp: %zu pins, %llu at 1 ulp, max %llu ulp (at x = 0x%016llx)\n", P::kExpCount / 2, U(ones), U(worst),
              U(worst_in));
  uint64_t aworst = 0, aworst_y = 0, aworst_x = 0, aones = 0;
  for (size_t i = 0; i < P::kAtan2Count; i += 3) {
    const double y = D(P::kAtan2[i]), x = D(P::kAtan2[i + 1]), z = Atan2(y, x), want = D(P::kAtan2[i + 2]);
    const uint64_t d = UlpDistance(z, want);
    if (d > aworst) aworst = d, aworst_y = B(y), aworst_x = B(x);
    aones += d == 1;
    Check(d <= 1, "Atan2(0x%016llx, 0x%016llx) = 0x%016llx, numpy 0x%016llx: %llu ulp", U(B(y)), U(B(x)), U(B(z)),
          U(B(want)), U(d));
  }
  std::printf("   Atan2: %zu pins, %llu at 1 ulp, max %llu ulp (at y = 0x%016llx, x = 0x%016llx)\n",
              P::kAtan2Count / 3, U(aones), U(aworst), U(aworst_y), U(aworst_x));
  // Exact values (bits): pi = 0x400921fb54442d18, pi/2 = 0x3ff921fb54442d18.
  struct Exact {
    double y, x;
    uint64_t want;
  };
  const Exact exact[] = {{0.0, -1.0, 0x400921fb54442d18ull}, {-0.0, -1.0, 0xc00921fb54442d18ull},
                         {0.0, 1.0, 0x0000000000000000ull},  {-0.0, 1.0, 0x8000000000000000ull},
                         {1.0, 0.0, 0x3ff921fb54442d18ull},  {-1.0, 0.0, 0xbff921fb54442d18ull}};
  for (const Exact& e : exact) {
    const uint64_t got = B(Atan2(e.y, e.x));
    Check(got == e.want, "Atan2(%g, %g): got 0x%016llx, want exactly 0x%016llx", e.y, e.x, U(got), U(e.want));
  }
  Check(B(Exp(0.0)) == B(1.0), "Exp(0): got 0x%016llx, want exactly 1.0", U(B(Exp(0.0))));
}

// ---------------------------------------------------------------------------------------------------------------
static void FpEnvGuardRestores() {
  const uint32_t original = _mm_getcsr();
  const uint32_t odd = kConvertMxcsr | 0x8000u /* FTZ */ | 0x0040u /* DAZ */ | 0x4000u /* round up */;
  static const char* kName[] = {"FTZ (a denormal result)", "DAZ (denormal inputs)", "round-up"};
  _mm_setcsr(odd);
  // Control: under the odd mode each pin's result differs, so the checks inside the guard can see the mode.
  double control[3];
  for (int k = 0; k < 3; ++k) {
    const double ab[2] = {D(P::kFpEnv[3 * k]), D(P::kFpEnv[3 * k + 1])};
    control[k] = NpSum1D(ab);
  }
  const uint32_t before = Mxcsr();
  bool inside_ok = false;
  uint32_t inside = 0;
  double result[3];
  {
    FpEnvGuard guard;
    inside = Mxcsr();
    inside_ok = inside == kConvertMxcsr;
    for (int k = 0; k < 3; ++k) {
      const double ab[2] = {D(P::kFpEnv[3 * k]), D(P::kFpEnv[3 * k + 1])};
      result[k] = NpSum1D(ab);
    }
  }
  const uint32_t after = Mxcsr();
  _mm_setcsr(original);
  Check((before & 0xE040u) == 0xC040u, "the odd mode was not in force before the guard: MXCSR 0x%08x", before);
  for (int k = 0; k < 3; ++k)
    Check(B(control[k]) != P::kFpEnv[3 * k + 2], "control: %s left the pin 0x%016llx unchanged", kName[k],
          U(P::kFpEnv[3 * k + 2]));
  Check(inside_ok, "inside the guard MXCSR is 0x%08x, want 0x%08x", inside, kConvertMxcsr);
  for (int k = 0; k < 3; ++k)
    Check(B(result[k]) == P::kFpEnv[3 * k + 2], "inside the guard, %s pin: got 0x%016llx, want 0x%016llx", kName[k],
          U(B(result[k])), U(P::kFpEnv[3 * k + 2]));
  Check(after == before, "after the guard MXCSR is 0x%08x, want the old 0x%08x", after, before);
}

// RunUnderConvertEnv: the caller runs FTZ + DAZ + round-up; the callback must see kConvertMxcsr and compute the three
// FP-environment pins exactly, and the caller's control word must be back afterwards, also when the callback throws.
struct EnvProbe {
  uint32_t inside = 0;
  double result[3] = {0, 0, 0};
  bool throw_after = false;
};

static void EnvProbeBody(void* ctx) {
  EnvProbe& p = *static_cast<EnvProbe*>(ctx);
  p.inside = Mxcsr();
  for (int k = 0; k < 3; ++k) {
    const double ab[2] = {D(P::kFpEnv[3 * k]), D(P::kFpEnv[3 * k + 1])};
    p.result[k] = NpSum1D(ab);
  }
  if (p.throw_after) throw ConvertError("thrown inside RunUnderConvertEnv");
}

// X040 Task 2 (ledger X040-R21a) landed the 0.4.0 primitives as stubs; each porting task replaced its stub row with pins:
// Task 6 Sin, Cos, NpInterp and NpArange (x040_sin_cos, x040_interp, x040_arange), Task 7a NpRoundDecimals
// (x040_round_decimals), Task 8 NpArgmax (x040_argmax, here). No stub is left.
// x040_argmax (X040 Task 8, audit task-8-s5-audit.md item 4): np.argmax of float64 arrays under numpy 1.26.3: the first
// index of the maximum (ties of 2 and 3, -0.0 / +0.0 equal), the first NaN's index when there is one (NaN before a larger
// value, two NaNs, NaN last), max first / last / all equal / one value. Pins from interpreter E (numpy 1.26.3, -I -B),
// generator np_runs/x040/task8/gen_argmax_pins.py; a failure line prints the last-index answer beside the pin. An empty
// array is numpy's ValueError: refused.
// numpy 1.26.3 under E (Python 3.12.1), gen_argmax_pins.py
struct ArgmaxPin { const char* name; std::vector<uint64_t> v; size_t want; };
static const ArgmaxPin kArgmaxPins[] = {
    {"tie2", {0x3ff0000000000000ull, 0x4008000000000000ull, 0x4008000000000000ull, 0x4000000000000000ull}, 1},
    {"tie3", {0x3fc0000000000000ull, 0x3fc0000000000000ull, 0x3fc0000000000000ull}, 0},
    {"last_max", {0x3ff0000000000000ull, 0x4000000000000000ull, 0x4014000000000000ull}, 2},
    {"first_max", {0x4022000000000000ull, 0x4000000000000000ull, 0x4014000000000000ull}, 0},
    {"all_equal", {0x3fe0000000000000ull, 0x3fe0000000000000ull, 0x3fe0000000000000ull, 0x3fe0000000000000ull}, 0},
    {"neg_zero_first", {0x8000000000000000ull, 0x0000000000000000ull, 0xbff0000000000000ull}, 0},
    {"pos_zero_first", {0x0000000000000000ull, 0x8000000000000000ull, 0xbff0000000000000ull}, 0},
    {"nan_before_larger", {0x3ff0000000000000ull, 0x7ff8000000000000ull, 0x401c000000000000ull}, 1},
    {"two_nans", {0x7ff8000000000000ull, 0x4000000000000000ull, 0x7ff8000000000000ull}, 0},
    {"nan_last", {0x3ff0000000000000ull, 0x4000000000000000ull, 0x7ff8000000000000ull}, 2},
    {"single", {0xc008000000000000ull}, 0},
};
static void X040Argmax() {
  for (size_t i = 0; i < std::size(kArgmaxPins); ++i) {
    const ArgmaxPin& p = kArgmaxPins[i];
    std::vector<double> v;
    for (uint64_t b : p.v) v.push_back(D(b));
    Pin("NpArgmax", i, [&] {
      const size_t got = NpArgmax(std::span<const double>(v));
      size_t last = 0;  // the likeliest wrong port: the LAST index of the maximum (a >= scan), NaN ignored
      for (size_t k = 1; k < v.size(); ++k)
        if (v[k] >= v[last]) last = k;
      Check(got == p.want, "NpArgmax %s: got %zu, want %zu (np.argmax; the last-index scan gives %zu)", p.name, got, p.want,
            last);
    });
  }
  CheckThrows([] { (void)NpArgmax(std::span<const double>()); }, "ValueError: attempt to get argmax of an empty sequence",
              "NpArgmax of an empty array");
}

// X040 Task 7a: NpRoundDecimals bit-exact against np.round(x, decimals) on float64 arrays, signed zeros, inf, NaN and the
// overflow of x * 10**d included (kRoundDecimals from tests/host/make_suitconv_pins.py under interpreter E, numpy 1.26.3).
// The pins hold half-way products where numpy's half-even differs from Python's round() and from half-away (the
// generator asserts both counts are > 0; the counts are in the header's comment).
static void X040RoundDecimals() {
  size_t i = 0, cases = 0;
  while (i + 3 <= P::kRoundDecimalsCount) {
    const double x = D(P::kRoundDecimals[i]);
    const int d = static_cast<int>(static_cast<int64_t>(P::kRoundDecimals[i + 1]));
    const uint64_t want = P::kRoundDecimals[i + 2];
    const double got = NpRoundDecimals(x, d);
    Check(B(got) == want || (std::isnan(got) && std::isnan(D(want))),
          "NpRoundDecimals(%.17g, %d) = 0x%016llx, numpy 0x%016llx", x, d, U(B(got)), U(want));
    i += 3;
    ++cases;
  }
  Check(i == P::kRoundDecimalsCount && cases == 331, "kRoundDecimals parsed to its end: %zu cases", cases);
  std::printf("   NpRoundDecimals: %zu cases\n", cases);
}

// X040 Task 6: Sin / Cos (musl v1.2.4) within 1 ulp of np.sin / np.cos (UCRT on the oracle PC; census row 4: "any no-CRT
// sin/cos within 1 ulp"), pins kSinCos from tests/host/make_suitconv_pins.py under interpreter E. A NaN pin wants a NaN.
static void X040SinCos() {
  uint64_t worst = 0, ones = 0;
  for (size_t i = 0; i < P::kSinCosCount; i += 3) {
    const double x = D(P::kSinCos[i]);
    const double ws = D(P::kSinCos[i + 1]), wc = D(P::kSinCos[i + 2]);
    const double s = Sin(x), c = Cos(x);
    const uint64_t ds = std::isnan(ws) ? (std::isnan(s) ? 0 : 99) : UlpDistance(s, ws);
    const uint64_t dc = std::isnan(wc) ? (std::isnan(c) ? 0 : 99) : UlpDistance(c, wc);
    worst = std::max(worst, std::max(ds, dc));
    ones += (ds == 1) + (dc == 1);
    Check(ds <= 1, "Sin(0x%016llx) = 0x%016llx, numpy 0x%016llx: %llu ulp", U(B(x)), U(B(s)), U(B(ws)), U(ds));
    Check(dc <= 1, "Cos(0x%016llx) = 0x%016llx, numpy 0x%016llx: %llu ulp", U(B(x)), U(B(c)), U(B(wc)), U(dc));
  }
  std::printf("   Sin/Cos: %zu pins, %llu values at 1 ulp, max %llu ulp\n", P::kSinCosCount / 3, U(ones), U(worst));
  // The 1-ulp count, pinned (final review A M4): a change that moves values from 0 to 1 ulp stays inside the per-value
  // bound above. 928 is the count of the ledger (progress.md Task 6 line 116; first printed by this group in Task 6's run,
  // np_runs/x040/task6/g1_num.log, at 71869f7): a regression pin on the same pins and the same musl port, not a value
  // from an independent oracle (no Python side computes musl's result).
  Check(ones == 928, "Sin/Cos: %llu values at 1 ulp, pinned 928", U(ones));
}

// X040 Task 6: NpInterp bit-exact against np.interp (kInterp: per case n, m, xp, fp, x, out).
static void X040Interp() {
  size_t i = 0, cases = 0, values = 0;
  while (i < P::kInterpCount) {
    const size_t n = static_cast<size_t>(P::kInterp[i]), m = static_cast<size_t>(P::kInterp[i + 1]);
    i += 2;
    std::vector<double> xp, fp, x;
    for (size_t k = 0; k < n; ++k) xp.push_back(D(P::kInterp[i + k]));
    for (size_t k = 0; k < n; ++k) fp.push_back(D(P::kInterp[i + n + k]));
    for (size_t k = 0; k < m; ++k) x.push_back(D(P::kInterp[i + 2 * n + k]));
    const std::vector<double> got = NpInterp(x, xp, fp);
    Check(got.size() == m, "NpInterp case %zu: %zu results, want %zu", cases, got.size(), m);
    for (size_t k = 0; k < m && got.size() == m; ++k) {
      const uint64_t want = P::kInterp[i + 2 * n + m + k];
      Check(B(got[k]) == want, "NpInterp case %zu (n %zu) x = 0x%016llx: 0x%016llx, numpy 0x%016llx", cases, n,
            U(B(x[k])), U(B(got[k])), U(want));
      ++values;
    }
    i += 2 * n + 2 * m;
    ++cases;
  }
  Check(i == P::kInterpCount && cases == 300, "kInterp parsed to its end: %zu cases", cases);
  std::printf("   NpInterp: %zu cases, %zu values\n", cases, values);
}

// X040 Task 6: NpArange bit-exact against np.arange, length included (kArange: per case start, stop, step, len, values).
static void X040Arange() {
  size_t i = 0, cases = 0, values = 0;
  while (i < P::kArangeCount) {
    const double lo = D(P::kArange[i]), hi = D(P::kArange[i + 1]), st = D(P::kArange[i + 2]);
    const size_t n = static_cast<size_t>(P::kArange[i + 3]);
    i += 4;
    const std::vector<double> got = NpArange(lo, hi, st);
    Check(got.size() == n, "NpArange(%.17g, %.17g, %.17g): length %zu, numpy %zu", lo, hi, st, got.size(), n);
    for (size_t k = 0; k < n && got.size() == n; ++k) {
      Check(B(got[k]) == P::kArange[i + k], "NpArange(%.17g, %.17g, %.17g)[%zu] = 0x%016llx, numpy 0x%016llx", lo, hi, st,
            k, U(B(got[k])), U(P::kArange[i + k]));
      ++values;
    }
    i += n;
    ++cases;
  }
  Check(i == P::kArangeCount && cases == 309, "kArange parsed to its end: %zu cases", cases);
  std::printf("   NpArange: %zu cases, %zu values\n", cases, values);
}

static void RunUnderConvertEnvCheck() {
  const uint32_t original = _mm_getcsr();
  const uint32_t odd = kConvertMxcsr | 0x8000u /* FTZ */ | 0x0040u /* DAZ */ | 0x4000u /* round up */;
  static const char* kName[] = {"FTZ (a denormal result)", "DAZ (denormal inputs)", "round-up"};
  for (int throwing = 0; throwing < 2; ++throwing) {
    const char* how = throwing ? "throwing callback" : "returning callback";
    EnvProbe probe;
    probe.throw_after = throwing != 0;
    _mm_setcsr(odd);
    const uint32_t before = Mxcsr();
    std::string caught = "nothing";
    try {
      RunUnderConvertEnv(EnvProbeBody, &probe);
    } catch (const ConvertError& e) {
      caught = e.what();
    } catch (...) {
      caught = "another exception type";
    }
    const uint32_t after = Mxcsr();
    _mm_setcsr(original);
    Check((before & 0xE040u) == 0xC040u, "%s: the odd mode was not in force before the call: MXCSR 0x%08x", how, before);
    Check(probe.inside == kConvertMxcsr, "%s: inside RunUnderConvertEnv MXCSR is 0x%08x, want 0x%08x", how,
          probe.inside, kConvertMxcsr);
    for (int k = 0; k < 3; ++k)
      Check(B(probe.result[k]) == P::kFpEnv[3 * k + 2], "%s: %s pin inside: got 0x%016llx, want 0x%016llx", how,
            kName[k], U(B(probe.result[k])), U(P::kFpEnv[3 * k + 2]));
    Check(after == before, "%s: after RunUnderConvertEnv MXCSR is 0x%08x, want the caller's 0x%08x", how, after,
          before);
    const char* want_caught = throwing ? "thrown inside RunUnderConvertEnv" : "nothing";
    Check(caught == want_caught, "%s: the caller caught \"%s\", want \"%s\"", how, caught.c_str(), want_caught);
  }
}

static void ContractionProbeUnfused() {
  const double a = 1.0 + 0x1p-30, b = 1.0 - 0x1p-30, c = -1.0;
  const uint64_t got = B(ContractionProbe(a, b, c));
  Check(got == P::kContractionUnfused, "ContractionProbe: got 0x%016llx, want +0.0 (0x%016llx)", U(got),
        U(P::kContractionUnfused));
  Check(got != P::kContractionFused, "ContractionProbe: got the fused value -2^-60 (0x%016llx)", U(got));
}

// ---------------------------------------------------------------------------------------------------------------
// fused_dot: SoftFma and NpDotFused
// ---------------------------------------------------------------------------------------------------------------
// np.linalg.norm of a small vector is OpenBLAS's ddot, which fuses each multiply-add on the PC that made the oracle.
// SoftFma is the exact a*b + c rounded once (pins: Python Fraction arithmetic, correctly rounded); the norm pins are
// np.linalg.norm of [0, y, z] on that PC (numpy 1.26.3), equal to sqrt(NpDotFused(v, v, 3)). Seeded values, no game
// data. The first table's pins include cancellation cases and cases where the product's error term alone decides the
// last bit, so a plain a*b + c differs on some of them. A sum that rounds to nearest where the round-to-odd middle step
// belongs is separated only by the two round-to-odd pins after the tables (probe-checked: with a plain tl + ul the
// runner fails on exactly those).

static const uint64_t kFmaPins[][4] = {
    {0xbfb135f2c50fc325ull, 0x4006be149121c833ull, 0xbfa2221faf58ab6full, 0xbfccff2c7d3ca767ull},
    {0xbfa4593f57be2358ull, 0x401991bb8e52f8efull, 0x40136c49b5c7884aull, 0x40126823634db6eaull},
    {0xbf80d8c8bd0adebcull, 0x3fc45fa0d22134beull, 0xbfcbc9b90b704fdfull, 0xbfcbf4a06242df34ull},
    {0x3f7e0330479b8744ull, 0xbf57a660c9564755ull, 0x3f799016c1368d78ull, 0x3f7984ff963464f3ull},
    {0xbf50636527643a31ull, 0xbf4e3af58c5e86f6ull, 0xbfc058a7e2470945ull, 0xbfc058a02496aab1ull},
    {0xbf8880d471bfc07eull, 0x3f6797feaaccfe87ull, 0x3f72a10134fad01dull, 0x3f727cdf3dbf9ba7ull},
    {0xbf2773137319ecd0ull, 0x3f9f68021e360e56ull, 0xc002aebe2c040401ull, 0xc002aec10c7a5082ull},
    {0x3f8bf98d2af46c3cull, 0x3fa27d501fca5cbaull, 0xbf7a7a2aa00a7e94ull, 0xbf7874ed17a1e30full},
    {0x3f36c81b68d2f34dull, 0xbf8622e4c0aa448aull, 0xbf04a30aa12f3bc6ull, 0xbf069b57eb32ed99ull},
    {0x402153c1296c8bc3ull, 0x3ff758e79c70bb81ull, 0x3ffff54e38dcfa86ull, 0x402d4756ebaaf3f3ull},
    {0xbf469509b89fc691ull, 0xbfa8a14d8c03d846ull, 0x3fe8216bd7df5d6bull, 0x3fe821b15e4ed0a6ull},
    {0xbf6c0f3f1059b725ull, 0xbf628981dd9cf9ffull, 0xbfdd76b66ad99bb7ull, 0xbfdd7695e88c5dc4ull},
    {0x3f9a0010ba21256cull, 0x3fb1e997010a8603ull, 0x3ff83988a4636ad0ull, 0x3ff840cf8e6a54fcull},
    {0x3fccc55b7b89f424ull, 0x3f9cac2cf433018full, 0xbfb51b60589c910cull, 0xbfb37ee88470bd64ull},
    {0xbf8de2607ea176a1ull, 0xc01e319077d0ffe1ull, 0x3f5cc3a671a756d6ull, 0x3fbca5929ed722e7ull},
    {0xbf7f8170f4475052ull, 0xbf762f6c26afb859ull, 0xbfb26b037c284589ull, 0xbfb2684886602c11ull},
    {0xbf60acbc02177a0full, 0x3f6378153064ce5full, 0x3f67a5214107288bull, 0x3f679afc1e9a4fc0ull},
    {0x3f65f7ded4ff5c4full, 0xbfc6930f841c7b3eull, 0x3fec45fee033de4cull, 0x3fec421f0893a12dull},
    {0x400104fb8337ca47ull, 0xbff95eb460f59895ull, 0x3f613bd7bd1222b8ull, 0xc00af8372beb772bull},
    {0x3fe3cbf7d6e74c7cull, 0x401a21b084b76109ull, 0xbfd386c424b2aabcull, 0x400de4494fa8a18full},
    {0xbf7fe1659214a738ull, 0x3f7b36484db9c736ull, 0xbfe937599fe09040ull, 0xbfe937c610e8ed30ull},
    {0x3fa4d25c0d5f12e0ull, 0x4016aa19553f05d6ull, 0xbfa3e9372c18dbfeull, 0x3fc8844cd109f6ebull},
    {0xbfd7fcedea1afae8ull, 0xbf9385b75f78d61eull, 0xbf467564413d69efull, 0x3f7a76276386712aull},
    {0x4003daa0067cfeb8ull, 0x3f6ec588a374bc78ull, 0x401420ea25fd14abull, 0x40142a75e857fc4full},
    {0x3fea584d2dbfe332ull, 0x3ff3b80edf404254ull, 0xbff03bf5cd5f0351ull, 0xbca12d4429f68f98ull},
    {0x3ff308302d9f60a4ull, 0x3fee015c57d8eea7ull, 0xbff1d87c5810a2f1ull, 0xbca1d6e6cacf7d04ull},
    {0x3fe3f1ce1f02c966ull, 0x3feb613590054102ull, 0xbfe1109c45392393ull, 0x3cb2af7c50899e33ull},
    {0x3fee61f382fe7d4aull, 0x3fe8d0e8f8ea165full, 0xbfe78fd0838d2a94ull, 0x3c866f5b61b1b4ecull},
    {0x3fecc5a41054c577ull, 0x3feba2993ad3f528ull, 0xbfe8d8f4c2376ed5ull, 0x3c9de1fe654ebd98ull},
    {0x3ff4baf5dc3ff490ull, 0x3fef87c221e0e9a8ull, 0xbff46d10adfc2ba0ull, 0x3cb45935a6c7c740ull},
    {0x3ff4a7aa296d67dcull, 0x3fe897a7e8800d29ull, 0xbfefbf46562f965bull, 0x3c7efd93f65e71e0ull},
    {0x3ff68a9db43c6267ull, 0x3ff59bc54d75602aull, 0xbffe7163cc277957ull, 0x3c9a03acab871398ull},
    {0x3fecde3c6c4d024cull, 0x3fed75f1903e2618ull, 0xbfea93cd3ae8f422ull, 0x3ca39f9d71fbbf90ull},
    {0x3fed198e6548ea84ull, 0x3fe904db32f4ee7full, 0xbfe6c061c62acfbcull, 0x3ca0c303ab8187beull},
    {0x3fe17150aeaff37cull, 0x3ff2b9d1ee373fceull, 0xbfe46a0dd5497971ull, 0xbca475af89da8e38ull},
    {0x3ff079adc2baa41full, 0x3ff11a0dedd8bbd0ull, 0xbff19c1cb10975c5ull, 0x3ca8bad5755ffc60ull},
    {0x3ff11f46fbf76388ull, 0x3ff6cbc2735ed3f2ull, 0xbff8650e85c3f375ull, 0xbc800ce229568b80ull},
    {0x3ff7b44b41336afaull, 0x3fe8b09377811b56ull, 0xbff24a054b8cf976ull, 0xbc90df4d1cef6408ull},
    {0x3fe0e6f7307efd2cull, 0x3ff20f77b812a501ull, 0xbfe3142d168e9961ull, 0x3ca02b9276c4592cull},
    {0x3ff57f7561b1649full, 0x3ff1bcac102e651eull, 0xbff7d4ed8af40529ull, 0x3cb4424a740e85a2ull},
    {0x3ffbd59deb7a63c0ull, 0x3fff69c90a584656ull, 0x3cb0000000000000ull, 0x400b52f4c912b34dull},
    {0x3ff4b3f513c325deull, 0x3ffffd4d48b3265aull, 0xbcb0000000000000ull, 0x4004b23634d7d1ffull},
    {0x3ffbc06df09b2494ull, 0x3ff5913a5a337904ull, 0x3cb0000000000000ull, 0x4002b43ab3112bf0ull},
    {0x3ffe2a7204724fdaull, 0x3ff867555eb09471ull, 0xbcb0000000000000ull, 0x4007013e9c560bf3ull},
    {0x3ffe14aa673bcd3full, 0x3ffc2eba375fcb5bull, 0x3cc8000000000000ull, 0x400a7e01db74c2ffull},
    {0x3ff5bda85d679100ull, 0x3ff6dcae48413aeeull, 0x3c90000000000000ull, 0x3fff10a41c27c763ull},
    {0x3ff8e4274080e8b2ull, 0x3ffc0c7e8c392bdaull, 0xbcb0000000000000ull, 0x4005d15a56962e2aull},
    {0x3ff7fd33cf1cdab8ull, 0x3ff03420fed769ceull, 0x3ca0000000000000ull, 0x3ff84b5c2ffc263cull},
    {0x3ff2d55e5627c06eull, 0x3ff983c2a7c0becfull, 0x3ca0000000000000ull, 0x3ffe087b7b8d406full},
    {0x3ff9442493730c84ull, 0x3ff206d79a43cec4ull, 0x3c90000000000000ull, 0x3ffc77772adf2a7bull},
    {0x3ffae8e5fee4a0ffull, 0x3ff45261c6d7ccdfull, 0x3cb0000000000000ull, 0x400116d6c5dbc34cull},
    {0x3ff3d649001a0c68ull, 0x3ff01c510294223aull, 0x3c90000000000000ull, 0x3ff3f9646fde3c34ull},
    {0x3ff73071a782f9bbull, 0x3ff8e1c16a9ac7d0ull, 0x3cc8000000000000ull, 0x400207ee063228f1ull},
    {0x3ff36bf4c0aa0feaull, 0x3ff0f05a48b4a2cdull, 0x3cb8000000000000ull, 0x3ff48fb5af75d419ull},
    {0x3ffee39934b6f52eull, 0x3ff589a2e63a7360ull, 0xbcb0000000000000ull, 0x4004ca3830f5a41dull},
    {0x3ff262db7e4b08acull, 0x3ff1b722ef450497ull, 0x3cb8000000000000ull, 0x3ff45b7c09aa9e12ull},
    {0xbfbb8e917d246e5full, 0xbfbb8e917d246e5full, 0x3f0e39e59dbfc150ull, 0x3f87d94a96975559ull},
    {0x3f520820e63159d6ull, 0x3f520820e63159d6ull, 0x3ec5e2a4b372f555ull, 0x3ed005e5e37fb2f7ull},
    {0xbf43d6ea3270d6f3ull, 0xbf43d6ea3270d6f3ull, 0x3ec5f9502bfb6d3full, 0x3ec90c868bba16deull},
    {0x3fda769f85cea95cull, 0x3fda769f85cea95cull, 0x3f7229479983a86bull, 0x3fc673c531d2007full},
    {0x3f529dbf1e2c5985ull, 0x3f529dbf1e2c5985ull, 0x3e90b16f4407aa1full, 0x3eb9d55d1480baecull},
    {0x3f0b0be4d52a87bfull, 0x3f0b0be4d52a87bfull, 0x3eaa815f00f75942ull, 0x3eaa983b178ac7f7ull},
    {0x3f7b3ed45c3d9905ull, 0x3f7b3ed45c3d9905ull, 0x3e522d7c6bd71787ull, 0x3f0734c7679c2306ull},
    {0x3f774ed0919745c6ull, 0x3f774ed0919745c6ull, 0x3dd8d3b61f6e1ea2ull, 0x3f00fa1109d560f3ull},
    {0xbf733b97217089bbull, 0xbf733b97217089bbull, 0x3ef95920fd8b1a57ull, 0x3f083bc2ee90436eull},
    {0xbf0c5abf554d61e9ull, 0xbf0c5abf554d61e9ull, 0x3f0882ec4e87e536ull, 0x3f088350cdc89d33ull},
    {0xbfa08b722ef5fc68ull, 0xbfa08b722ef5fc68ull, 0x3ec802355d96bf1full, 0x3f5127a4cbb993ecull},
    {0xbf93e7f127ebd228ull, 0xbf93e7f127ebd228ull, 0x3eb9ffa28db819a3ull, 0x3f38ddfeb2f14791ull},
    {0xbf0ba07435655cbbull, 0xbf0ba07435655cbbull, 0x3f065d981b99a64bull, 0x3f065df7833c3da7ull},
    {0xbf5537ff2ad2cdedull, 0xbf5537ff2ad2cdedull, 0x3f217c937696b715ull, 0x3f21b4dafa2be16cull},
    {0xbfa34affd406bee5ull, 0xbfa34affd406bee5ull, 0x3eba64ca92703235ull, 0x3f574a1858986123ull},
    {0xbfd1ba69174c20cdull, 0xbfd1ba69174c20cdull, 0x3f854a67d832d859ull, 0x3fb64de81a980ca2ull},
};
static const uint64_t kNormPins[][3] = {
    {0xbf4a2cc1d5dc4a21ull, 0xbf4f6a44c8f6cc04ull, 0x3f5471fb28f25816ull},
    {0xbf31b7a301dcacdfull, 0x3f0da2cbd1fbbeceull, 0x3f3219b87fbc9843ull},
    {0x3f84514d9611781full, 0x3fa09acaa7f0d47full, 0x3fa15d3b1353a8c6ull},
    {0x3f07d24123f2031bull, 0xbf16c47f3bb55dd5ull, 0x3f19b1e23b39b7efull},
    {0x3f9b07124100b75cull, 0xbf760a78972dfe8eull, 0x3f9b9566c44888a8ull},
    {0xbee051ae269ba848ull, 0xbf1460e28a53717dull, 0x3f147af4d570e0caull},
    {0xbfdbda4453a0ddc0ull, 0xbfc08fe5f5751f18ull, 0x3fdd0ebe1674526aull},
    {0xbfa41376b8e028d7ull, 0x3fb2890b0ebbb16dull, 0x3fb51432c8533027ull},
    {0xbf2536312bca954bull, 0x3f07460a6634460dull, 0x3f25fec662b91dc3ull},
    {0x3f916708790092d2ull, 0x3f83e11e027e933eull, 0x3f940a81b36aaef5ull},
    {0xbf3ef92460b9ac30ull, 0xbf100cb7ae7fc8a2ull, 0x3f3f3b65ee98f091ull},
    {0x3f5fdd817ea0aad8ull, 0x3f2229ed9516dbedull, 0x3f5ff22fdf40e35bull},
    {0xbfcad041de1ab738ull, 0xbfac956a57c674f6ull, 0x3fcbbfd76b047a2cull},
    {0x3f491facf1bbf324ull, 0x3f46fc99d8dc6763ull, 0x3f5106c144d09fd3ull},
    {0x3f88eea81f6b228full, 0x3fb251bd9158e030ull, 0x3fb2951f06280237ull},
    {0x3f87b7e1767d9f1bull, 0xbf737eb1fedde9fbull, 0x3f89a4a3c7df1a23ull},
    {0xbf939bbeffac5db7ull, 0x3fcbe8a1d06ad41full, 0x3fcc0421e91b5311ull},
    {0x3f7ec311f10a1177ull, 0x3f9b7cae53b6bbddull, 0x3f9c8ae8cc86a142ull},
    {0xbf8f4ad0e8337068ull, 0x3fa29a7171bf1ce3ull, 0x3fa42e6660879d9dull},
    {0x3f85a77afe4b0d3aull, 0x3f7a2b4792044fb9ull, 0x3f894ce6f69b7630ull},
    {0x3f50efc6bbb67ca4ull, 0x3f6de7c7406ef9e8ull, 0x3f6f14cd08de2754ull},
    {0x3f3d410ed3de6d22ull, 0xbf2fc019fc820965ull, 0x3f40a45addc12075ull},
    {0xbf80fa2e7de65175ull, 0xbf8ee50de25517b7ull, 0x3f91a045e8b2a19dull},
    {0x3f3ecf76aafb3d74ull, 0x3f3923b619aab3f7ull, 0x3f43e1f3d01e8905ull},
    {0x3fa07ef9fc30c5d6ull, 0x3f973b1fa57eacb2ull, 0x3fa42cd7bcefa1a7ull},
    {0xbfcbd64b573a87e6ull, 0xbfc7177fdc95ebcdull, 0x3fd21585a2b3855aull},
    {0xbfb403a4f55f8e4bull, 0x3facf13feb4bcf31ull, 0x3fb8b2a7e4f9c99cull},
    {0xbfa4a7eafae09f98ull, 0xbf7e937c3eaf9c19ull, 0x3fa501ad5c643476ull},
    {0x3f4b7709a7b3dc99ull, 0x3f458e5ac6c2db75ull, 0x3f5174ff2cd0f279ull},
    {0xbf5ddf7e61437766ull, 0xbf4c74dbc26d10bcull, 0x3f608b4fb6d5a858ull},
    {0xbee829bbada51fe3ull, 0x3f16f32035983152ull, 0x3f1725c9d013d025ull},
    {0xbf0a6487fece6329ull, 0x3f20e97f56425114ull, 0x3f2227559e57c754ull},
};

// Correctly rounded a*b + c where the middle sum tl + ul needs round-to-odd: with round-to-nearest there the result is one
// ulp off (the plain a*b + c is too). Each expected value is float(Fraction(a) * Fraction(b) + Fraction(c)).
struct RtoPin {
  double a, b, c, want;
};
static const RtoPin kRtoPins[] = {
    {0x1.0fca3930b4aa8p+0, 0x1.153d732dbe6b1p+0, -0x1.9b14fb331c501p-57, 0x1.26570d59bc7e3p+0},
    {0x1.1d30aad288f3bp+0, 0x1.d4fb37fbfe551p+0, 0x1.c049f30179d55p-54, 0x1.053a6aaf46c4dp+1},
};

static void FusedDot() {
  int n = 0, plain_differs = 0;
  for (const auto& row : kFmaPins) {
    const double a = D(row[0]), b = D(row[1]), c = D(row[2]);
    const double got = SoftFma(a, b, c);
    Check(B(got) == row[3], "SoftFma pin %d: got %016llx want %016llx", n, U(B(got)), U(row[3]));
    volatile double prod = a * b;  // two roundings
    if (B(prod + c) != row[3]) ++plain_differs;
    ++n;
  }
  Check(plain_differs >= 8, "%d of %d pins differ from a*b + c", plain_differs, n);
  int r = 0;
  for (const auto& p : kRtoPins) {
    const double got = SoftFma(p.a, p.b, p.c);
    Check(B(got) == B(p.want), "SoftFma round-to-odd pin %d: got %016llx want %016llx", r, U(B(got)), U(B(p.want)));
    volatile double prod = p.a * p.b;
    Check(B(prod + p.c) != B(p.want), "round-to-odd pin %d is also off for a*b + c", r);
    ++r;
  }
  int m = 0;
  for (const auto& row : kNormPins) {
    const double v[3] = {0.0, D(row[0]), D(row[1])};
    const double got = std::sqrt(NpDotFused(v, v, 3));
    Check(B(got) == row[2], "norm pin %d: got %016llx want %016llx", m, U(B(got)), U(row[2]));
    ++m;
  }
  // special values keep the plain result
  Check(std::isnan(SoftFma(std::numeric_limits<double>::quiet_NaN(), 1.0, 1.0)), "NaN operand");
  Check(SoftFma(0.0, 5.0, 3.0) == 3.0, "zero operand");
  const double x1[2] = {2.0, 3.0}, y1[2] = {5.0, 7.0};
  Check(NpDotFused(x1, y1, 2) == 31.0, "NpDotFused 2*5 + 3*7");
  Check(NpDotFused(x1, y1, 0) == 0.0, "NpDotFused of nothing is 0.0");
  std::printf("fused_dot: %d fma pins (%d differ from a*b + c), %d round-to-odd pins, %d norm pins\n", n, plain_differs, r,
              m);
}

// X041 Task 4: num::NpDegrees pins from Interpreter E (CPython 3.12.1 + numpy 1.26.3, np.degrees(x) = x * (180.0 / NPY_PI)).
// Rows: {input_bits, want_bits, alt_bits} where alt = (x * 180.0) / pi; five rows differ in the last bit.
static void NpDegreesPins() {
  static constexpr uint64_t kRows[][3] = {
      {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull},  // +0.0
      {0x8000000000000000ull, 0x8000000000000000ull, 0x8000000000000000ull},  // -0.0
      {0x3ff0000000000000ull, 0x404ca5dc1a63c1f8ull, 0x404ca5dc1a63c1f8ull},  // 1.0
      {0xbff0000000000000ull, 0xc04ca5dc1a63c1f8ull, 0xc04ca5dc1a63c1f8ull},  // -1.0
      {0x400921fb54442d18ull, 0x4066800000000000ull, 0x4066800000000000ull},  // pi
      {0xc00921fb54442d18ull, 0xc066800000000000ull, 0xc066800000000000ull},  // -pi
      {0x3ff921fb54442d18ull, 0x4056800000000000ull, 0x4056800000000000ull},  // pi/2
      {0xbff921fb54442d18ull, 0xc056800000000000ull, 0xc056800000000000ull},  // -pi/2
      {0x3fb999999999999aull, 0x4016eb167b830194ull, 0x4016eb167b830193ull},  // 0.1 (differs from (x*180)/pi)
      {0xbfb999999999999aull, 0xc016eb167b830194ull, 0xc016eb167b830193ull},  // -0.1 (differs)
      {0x3fc999999999999aull, 0x4026eb167b830194ull, 0x4026eb167b830193ull},  // 0.2 (differs)
      {0x3fd3333333333333ull, 0x40313050dca2412eull, 0x40313050dca2412eull},  // 0.3
      {0x3fe0000000000000ull, 0x403ca5dc1a63c1f8ull, 0x403ca5dc1a63c1f8ull},  // 0.5
      {0x3fe6666666666666ull, 0x40440db3ac12a160ull, 0x40440db3ac12a160ull},  // 0.7
      {0x3ff3c0ca428c59fbull, 0x4051af12eadab474ull, 0x4051af12eadab474ull},  // 1.2345678901234567
      {0xc002c3f34cbdc1e9ull, 0xc060ccb8544c215bull, 0xc060ccb8544c215bull},  // -2.345678901234568
      {0x3ddb7cdfd9d7bdbbull, 0x3e389bbcd20626edull, 0x3e389bbcd20626ecull},  // 1e-10 (differs)
      {0xbddb7cdfd9d7bdbbull, 0xbe389bbcd20626edull, 0xbe389bbcd20626ecull},  // -1e-10 (differs)
      {0x4008000000000000ull, 0x40657c6513cad17aull, 0x40657c6513cad17aull},  // 3.0
      {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull},  // +inf
      {0xfff0000000000000ull, 0xfff0000000000000ull, 0xfff0000000000000ull},  // -inf
  };
  int diff_from_alt = 0;
  for (size_t i = 0; i < std::size(kRows); ++i) {
    const double x = D(kRows[i][0]);
    const uint64_t want = kRows[i][1], alt = kRows[i][2];
    Pin("NpDegrees", i, [&] {
      const uint64_t got = B(NpDegrees(x));
      Check(got == want, "NpDegrees pin %zu (0x%016llx): got 0x%016llx, want 0x%016llx", i, U(kRows[i][0]), U(got), U(want));
      if (alt != want) {
        ++diff_from_alt;
        Check(got != alt, "NpDegrees pin %zu: matched (x*180)/pi 0x%016llx instead of x*(180/pi)", i, U(alt));
      }
    });
  }
  Pin("NpDegrees NaN", 99, [&] {
    Check(std::isnan(NpDegrees(std::numeric_limits<double>::quiet_NaN())), "NpDegrees(NaN) is NaN");
  });
  Check(diff_from_alt >= 5, "NpDegrees: %d pins distinguish x*(180/pi) from (x*180)/pi", diff_from_alt);
  std::printf("np_degrees: %zu finite/inf pins (%d differ from (x*180)/pi) + NaN\n", std::size(kRows), diff_from_alt);
}

// X041 Task 5: num::PyTuple3Hash and num::PySetOrderTuple3 pins from Interpreter E (CPython 3.12.1,
// oracle_041/census/pins.json b3_unflip.py312_tuple3_hashes & py312_set_order_tuple3).
static void PySetOrderTuple3Pins() {
  using T3 = std::array<int64_t, 3>;
  struct HashRow {
    T3 t;
    int64_t want;
  };
  static constexpr HashRow kHashRows[] = {
      {{0, 0, 0}, 3010437511937009226LL},
      {{-1, -1, -1}, -6133384102531166807LL},
      {{1, -1, 0}, 426056430309831993LL},
      {{-1, 0, 1}, 5003556802939907908LL},
      {{0, 534, 264}, 3642753102754258215LL},
      {{20, 534, 264}, 6856490039666095565LL},
      {{-20, 534, 264}, 7401233276787798461LL},
      {{123456, -789012, 345678}, 4849146175658886454LL},
      {{-999, 0, 999}, -1664575267604501021LL},
      {{42, 42, 42}, -3136601766042112207LL},
      {{0, 1, 2}, 2187946392326065592LL},
      {{2, 1, 0}, 9037650559624857480LL},
  };
  for (size_t i = 0; i < std::size(kHashRows); ++i) {
    const auto& r = kHashRows[i];
    Pin("PyTuple3Hash", i, [&] {
      const int64_t got = PyTuple3Hash(r.t[0], r.t[1], r.t[2]);
      Check(got == r.want, "PyTuple3Hash(%lld, %lld, %lld): got %lld, want %lld", (long long)r.t[0], (long long)r.t[1],
            (long long)r.t[2], (long long)got, (long long)r.want);
    });
  }

  struct SetCase {
    const char* name;
    std::vector<T3> in;
    std::vector<T3> want;
  };
  const SetCase kSetCases[] = {
      {"vks_on_o_region_iter0",
       {{-20, 534, 264}, {-10, 518, 249}, {0, 534, 264},  {0, 534, 264},  {10, 518, 249},  {20, 534, 264},
        {-20, 534, 264}, {-57, 513, 245}, {-24, 516, 248}, {0, 519, 249}, {0, 534, 264},   {-10, 518, 249},
        {0, 519, 249},   {10, 518, 249},  {0, 534, 264},  {20, 534, 264}, {10, 518, 249},  {24, 516, 248},
        {24, 516, 248},  {57, 513, 245},  {20, 534, 264}, {-24, 516, 248}, {-10, 518, 249}, {-20, 534, 264}},
       {{-57, 513, 245}, {0, 534, 264},  {20, 534, 264},  {-10, 518, 249}, {-24, 516, 248},
        {24, 516, 248},  {0, 519, 249},  {57, 513, 245},  {10, 518, 249},  {-20, 534, 264}}},
      {"vks_on_o_nbr_center",
       {{10, 518, 249},  {0, 519, 249},   {10, 518, 249}, {20, 534, 264}, {-20, 534, 264}, {0, 548, 270},
        {0, 519, 249},   {-10, 518, 249}, {0, 548, 270},  {18, 548, 270}, {18, 548, 270},  {20, 534, 264},
        {-10, 518, 249}, {-20, 534, 264}},
       {{18, 548, 270}, {0, 548, 270}, {20, 534, 264}, {-10, 518, 249}, {0, 519, 249}, {10, 518, 249}, {-20, 534, 264}}},
      {"vks_on_o_nbr_pos20",
       {{57, 513, 245}, {24, 516, 248}, {10, 518, 249}, {0, 534, 264},  {10, 518, 249}, {24, 516, 248},
        {0, 534, 264},  {18, 548, 270}, {57, 513, 245}, {46, 536, 266}, {46, 536, 266}, {18, 548, 270}},
       {{18, 548, 270}, {0, 534, 264}, {46, 536, 266}, {24, 516, 248}, {57, 513, 245}, {10, 518, 249}}},
      {"vks_on_o_nbr_neg20",
       {{-57, 513, 245}, {-24, 516, 248}, {-10, 518, 249}, {-24, 516, 248}, {-46, 536, 266},
        {-18, 548, 270}, {-18, 548, 270}, {0, 548, 270},   {0, 548, 270},   {0, 534, 264},
        {-57, 513, 245}, {-46, 536, 266}, {-10, 518, 249}, {0, 534, 264}},
       {{-46, 536, 266}, {-57, 513, 245}, {0, 534, 264}, {0, 548, 270}, {-24, 516, 248}, {-10, 518, 249}, {-18, 548, 270}}},
      {"resized_28_tuples",
       {{-100, -200, -50}, {-83, -169, -37}, {-66, -138, -24}, {-49, -107, -11}, {-32, -76, 2},    {-15, -45, 15},
        {2, -14, 28},      {19, 17, 41},     {36, 48, 54},     {53, 79, 67},     {70, 110, 80},    {87, 141, 93},
        {104, 172, 106},   {121, 203, 119},  {138, 234, 132},  {155, 265, 145},  {172, 296, 158},  {189, 327, 171},
        {206, 358, 184},   {223, 389, 197},  {240, 420, 210},  {257, 451, 223},  {274, 482, 236},  {291, 513, 249},
        {308, 544, 262},   {-1, -1, -1},     {0, 534, 264},    {20, 534, 264}},
       {{-83, -169, -37},  {-49, -107, -11}, {189, 327, 171},  {-32, -76, 2},    {87, 141, 93},    {36, 48, 54},
        {206, 358, 184},   {104, 172, 106},  {274, 482, 236},  {223, 389, 197},  {0, 534, 264},    {-1, -1, -1},
        {291, 513, 249},   {53, 79, 67},     {121, 203, 119},  {240, 420, 210},  {20, 534, 264},   {138, 234, 132},
        {308, 544, 262},   {-15, -45, 15},   {257, 451, 223},  {155, 265, 145},  {2, -14, 28},     {172, 296, 158},
        {-66, -138, -24},  {-100, -200, -50}, {70, 110, 80},   {19, 17, 41}}},
      {"empty", {}, {}},
      {"duplicates_only", {{0, 534, 264}, {0, 534, 264}, {0, 534, 264}}, {{0, 534, 264}}},
  };
  for (size_t i = 0; i < std::size(kSetCases); ++i) {
    const auto& sc = kSetCases[i];
    Pin("PySetOrderTuple3", i, [&] {
      const auto got = PySetOrderTuple3(sc.in);
      Check(got.size() == sc.want.size(), "PySetOrderTuple3(%s): size %zu, want %zu", sc.name, got.size(), sc.want.size());
      for (size_t k = 0; k < got.size() && k < sc.want.size(); ++k) {
        Check(got[k] == sc.want[k], "PySetOrderTuple3(%s)[%zu]: got (%lld,%lld,%lld), want (%lld,%lld,%lld)", sc.name, k,
              (long long)got[k][0], (long long)got[k][1], (long long)got[k][2], (long long)sc.want[k][0],
              (long long)sc.want[k][1], (long long)sc.want[k][2]);
      }
    });
  }
  std::printf("py_set_order_tuple3: %zu hash pins + %zu set-order cases\n", std::size(kHashRows), std::size(kSetCases));
}

// X041 Task 6: num::Pcg64Uniform2Pi pinned to all 400 seed-5 bit patterns plus first 8 of seeds 0 and 42 from
// Interpreter E (numpy 1.26.3, oracle_041/census/pins.json pcg64).
static void Pcg64Seed5Pins() {
  static constexpr uint64_t kSeed5[400] = {
      0x40143b5fc692c668ull, 0x40144e46bb977c88ull, 0x4009e730c593edebull, 0x3ffcbb5d0bb11442ull,
      0x3fd5afd3945561c0ull, 0x4003452d40b2ded7ull, 0x40048837e2a04dddull, 0x3fd234cbdd33ded7ull,
      0x3fd39b4cae9d2a65ull, 0x40191cae4f103f29ull, 0x40106554b9df60c5ull, 0x3ff7935662273b5eull,
      0x4005dce3a49a9d4bull, 0x40187be56ce6f9aaull, 0x40168fa42fa5b5d7ull, 0x401537c4602e4289ull,
      0x4003b972eb34ca9full, 0x4008c833c44f1d5cull, 0x401101ce93d40a87ull, 0x3fd87341b93d79d0ull,
      0x400bed63fba18eb9ull, 0x3ffb4a0f05dc15caull, 0x40161ba8db8514c3ull, 0x3fd9d278e7e9fdd5ull,
      0x401111d7728a2dc3ull, 0x4015de22304168a5ull, 0x3ff6da40c2ddd6ccull, 0x4016814c31c6e6bbull,
      0x4015ebb091fe1fe9ull, 0x3fbdc8ec9869fb40ull, 0x4011c803796ee6dfull, 0x3f7edffdfbdbc073ull,
      0x40094d44e6650359ull, 0x4005f304047541ceull, 0x3ff46ee670a7d5dfull, 0x400055599fb10d50ull,
      0x4014432cbb1c17c1ull, 0x3fffd0301560c05full, 0x3fedf74acec2ff26ull, 0x40118e36a17367ceull,
      0x40068bd95ffb35fcull, 0x4014145cb31993dbull, 0x3ff7ad3bfecef6c1ull, 0x400012fa2de0b4f3ull,
      0x40141a6907e113d7ull, 0x40097cef2ed41501ull, 0x40097424cad2f899ull, 0x3ff7beacc30106f9ull,
      0x3fb761aca6109b63ull, 0x4017745875c405e1ull, 0x3fe1419cd2c9ebf5ull, 0x40153c3e5e2ec1c3ull,
      0x40027de03c8e6883ull, 0x4017e6dd50792285ull, 0x400413ca2929f146ull, 0x4017890d178446a1ull,
      0x400bf4a4c950472bull, 0x3ff8241af3df44a2ull, 0x4012a24b22a51466ull, 0x4010f302d8d41251ull,
      0x40113229f242afe2ull, 0x4007507995ae173bull, 0x3ff64e81fce041f6ull, 0x40101bcc13bacac3ull,
      0x3fe588184c48dffeull, 0x401165bed81d8a9full, 0x400ff02257fe185cull, 0x4002ecf30e7fac35ull,
      0x401411af4467390cull, 0x3ff3816cececd40cull, 0x4003a0693adf07a9ull, 0x40140de45e569543ull,
      0x40031ff1749bb7baull, 0x4011ed168cad6cb3ull, 0x400ec9db5424b288ull, 0x4017a662133785f9ull,
      0x4018ec6e0e285cd6ull, 0x4012301eac6ef6baull, 0x401454161862fdf8ull, 0x3feebc3f044075e1ull,
      0x4011eab912bffa7dull, 0x40154d998c505f4eull, 0x40042af5521b08b5ull, 0x400bcf3389ef66a0ull,
      0x40081a07e895da58ull, 0x4018171e97078e47ull, 0x3fffe57078b5379eull, 0x400436024f2604cfull,
      0x3f77abefa4e65d13ull, 0x40051eeb54978b0eull, 0x400fbd4bf940a206ull, 0x40177f85ca80f91cull,
      0x401736eb15475ca7ull, 0x4000745350dc0137ull, 0x4018da5054f9ad8cull, 0x3ff2ddfd1298e7a9ull,
      0x4014b0c9d8bd78ddull, 0x3fef9e6ff7279a88ull, 0x40045ccb7051b50dull, 0x3fdd8b9d7b3eeffeull,
      0x4015909b5914d22bull, 0x4014d478bf28f87dull, 0x3fec1b36e0fb3c4dull, 0x400a7ec972a7b82eull,
      0x3ff9f382bedfca8full, 0x4008b826d9e85990ull, 0x400bcea27b8a428cull, 0x3fe55d8139d89e99ull,
      0x4015b96068fe5409ull, 0x3ffc0482149aed52ull, 0x400679910bc92fb0ull, 0x3fd706698a326215ull,
      0x3f91a9a0ac959a79ull, 0x3ff39e9c77e9bf67ull, 0x40012ca9eee021e3ull, 0x40175376fe3e949bull,
      0x40165c7eddfd1d04ull, 0x40082711cdeaae8eull, 0x4006dbd52f2a2e8aull, 0x4010c36bcb8afe9cull,
      0x401595369faeabe8ull, 0x4000f454fdab55b8ull, 0x4013f25bd71b4c1cull, 0x40040e274618a67bull,
      0x400ddc438099334dull, 0x401288d95f65076bull, 0x400933723aea2503ull, 0x40115c704f321921ull,
      0x4011868091aab5f8ull, 0x3fa260af125dd7b5ull, 0x3fcf6b1a092aff9aull, 0x3fedf74736d028a8ull,
      0x3ff57a1925591d42ull, 0x3ff46dea92745b4full, 0x3fd3b0b2d4687ff3ull, 0x3ff5d623050d1170ull,
      0x400e34f8049c0642ull, 0x401644fdcdd1c2f2ull, 0x40019166f96cdb3bull, 0x40026ae2326c2f9cull,
      0x4004f29e0ee5ec6eull, 0x4011194e7e94d350ull, 0x4013bc70332c4299ull, 0x4017a61b6d17d320ull,
      0x4002e27e92946b75ull, 0x4011c35f516c66ceull, 0x40012c224c1ba80bull, 0x4014b59ccf4d7468ull,
      0x3ff72ff69e54f43eull, 0x4015e41619b83bcfull, 0x400963ad0c0d5e0aull, 0x40123ad9ab0074f0ull,
      0x400ae445457a5901ull, 0x3fffc7ad0ca3b009ull, 0x4008d8a8a73d75f0ull, 0x3fd4498d7ad923f0ull,
      0x3fd149d065a2d2f0ull, 0x400aa38c7a92a7b0ull, 0x4007fc4384afe026ull, 0x4014f063ee59ddfaull,
      0x3fc02efe6a35373aull, 0x400bfdf5e6eca618ull, 0x4008a9801743629full, 0x400e0f015e42ad1bull,
      0x40125618765e2645ull, 0x400a6057cf3ad3d5ull, 0x400c4d27c005b021ull, 0x4008b841cbe087d1ull,
      0x400eec7612062a24ull, 0x3ff8f1c8ad873d83ull, 0x400bc7026ab06eedull, 0x4010e61fe0a6c6a0ull,
      0x3ff33676eed12ca0ull, 0x4018e400f43aeec3ull, 0x4012c2b4e85beec5ull, 0x401802957d1a21e2ull,
      0x3ffd8cfb7bb19e06ull, 0x40064ad9a3994b69ull, 0x3ffa485d121f9a57ull, 0x3fd2c69ba75965dcull,
      0x3fbad31a2f27707bull, 0x3ff8ce48d088e47aull, 0x4015a558f069291dull, 0x3ff074d22b1fa83eull,
      0x40115504ec11eec2ull, 0x3ff91212fa3c348bull, 0x3fda5f59c68b9d78ull, 0x3ff359d1f388d554ull,
      0x401109c4065f8192ull, 0x4009374b325d9fe4ull, 0x400b98e951aa8423ull, 0x4006c74d285f71a7ull,
      0x3ffb949924f8bae1ull, 0x40088c0ac513b3c0ull, 0x40172f0065bf35d3ull, 0x3ff441a8a4bbf2c6ull,
      0x40126a65da786a7dull, 0x3ff93f0e1adb6c88ull, 0x3ff371bdc5732c4eull, 0x4000473b05915489ull,
      0x3fe2a7840d16b475ull, 0x4017822e5eb6ef67ull, 0x40025a87ed3741deull, 0x3ff1ad5874335e30ull,
      0x3ee1ec0e96381ef3ull, 0x3fd84ca1bcf1b530ull, 0x3ff59441175bb5fbull, 0x4004fe5a1a12c78full,
      0x400e3cfbd9408c09ull, 0x4018a7eedf2dfba7ull, 0x401661506a2bc2cfull, 0x3ff85aa224e8613aull,
      0x400ebd5780125e1bull, 0x4017292eee488a4cull, 0x3fe46da945d12e71ull, 0x401576def5226777ull,
      0x4003e89f8cb31168ull, 0x4013a55cd9f45466ull, 0x4000372b2b909087ull, 0x400f73c75b1c0d51ull,
      0x40097c42dd538de6ull, 0x3fe4fec0c882f0dbull, 0x4013188d85a54243ull, 0x4014aeceea0b2fd7ull,
      0x400847080cc403acull, 0x400380e71a7d1e5bull, 0x4017d024e4e843d1ull, 0x4002d09a4cc0c630ull,
      0x40161b738f295656ull, 0x40050a321512f273ull, 0x4002c66489cbaa91ull, 0x40022ad66e67fac1ull,
      0x3fd8205d1cd11387ull, 0x3ffbe10d2e71a529ull, 0x3ff711e23fbf2131ull, 0x3fd911f5ab62a578ull,
      0x400b38e2b0c2cc4cull, 0x40063a3a528e6eefull, 0x3fc4317db92ee20aull, 0x3fef59720dd0d545ull,
      0x401716f254c8a84full, 0x3feadce695c1cba6ull, 0x4002c3f951b92c7cull, 0x4017e5477b07203dull,
      0x3fe6caa3524e1e2cull, 0x400499a87649c2bbull, 0x4014225a0e9135f1ull, 0x3fbeb216cbaa8cb8ull,
      0x3fdb460f0301a8abull, 0x40175f2495add351ull, 0x4011325567b5a45cull, 0x3ffa3e0d96e77ff1ull,
      0x400823b35deaef82ull, 0x3ff906e79996719full, 0x40166def00a49df5ull, 0x4017df0beee0a51full,
      0x3fdc8fc599aae4f9ull, 0x400a57e5509422d6ull, 0x3ff28064d5339f24ull, 0x40045393704930d8ull,
      0x4012a0d51021dca6ull, 0x4011ed89ef608b04ull, 0x3ff3150f9dd17902ull, 0x4000b3bc6c0ea637ull,
      0x400560539994978cull, 0x40036ab45d8aa2aaull, 0x401124e365dbc8d3ull, 0x4013d04068321e2aull,
      0x4000dc4dce5dbe1full, 0x40062d8ef0a88902ull, 0x3fdb10854e267256ull, 0x4002700fa9f788b6ull,
      0x4017ccb5b5f4c842ull, 0x40093e022d6ff343ull, 0x400c01e80b40c18eull, 0x400e777c1d6e0360ull,
      0x400c8270a69f6435ull, 0x401437dbf7c61e97ull, 0x3ffa1870b7defb01ull, 0x3fffd3842c45ecb5ull,
      0x401649cdbbbeec42ull, 0x4009211839bd2d5full, 0x40181f93d02eddefull, 0x3febef9e27b68517ull,
      0x4013aed3fafaf7a8ull, 0x4007c6c0a5509c51ull, 0x4007d17c752e3532ull, 0x401624d2a4af44c5ull,
      0x3fea448b346ff32full, 0x4009dbe32b374400ull, 0x3ff917142168f6f4ull, 0x40013b829a9fa3deull,
      0x40148aa4143f89b5ull, 0x40040384d2f488a8ull, 0x4013b6e53344b2d3ull, 0x3fb5b28fc59c1327ull,
      0x40191db90a1393e2ull, 0x4018022aa2a28052ull, 0x40110d7611a8ff8dull, 0x3ff3c93632be05c3ull,
      0x4010820947621a9bull, 0x3ff31fa2138ddebfull, 0x4002c5133c61e031ull, 0x3fcc216e8ba442eeull,
      0x3fdc3dd72914c4d8ull, 0x3fefb701dd8b86d1ull, 0x3ff248369f17343eull, 0x401512904529dfa4ull,
      0x3ff888e72780e0acull, 0x4014bec5390226bbull, 0x3fa3eb56b2cae821ull, 0x3fd745eba3cfdfa3ull,
      0x3fd87c7150e2ee7dull, 0x40176a2adbd8103dull, 0x40148a48f76998f8ull, 0x3fb90f4b60c5a756ull,
      0x40176988818c869eull, 0x3ff6c6575ea4904eull, 0x3ffa9802cdf8b10cull, 0x400d5fde0a188d4full,
      0x3ff4956b7b4ceab1ull, 0x401880ace06266b1ull, 0x400268fcfde5b3a1ull, 0x400cb460bbbb08eaull,
      0x400cc6da1bf27702ull, 0x3ffc50bd63f8edb4ull, 0x4012765268043b7full, 0x4018f04a9d8fe8e7ull,
      0x400df10a994a23c9ull, 0x3fe0d6dc9b032afdull, 0x40144f046804c84bull, 0x4010c22164d42590ull,
      0x40089ef008cb087cull, 0x401071c79bd2f135ull, 0x3ffa4625bff37349ull, 0x3ffe8b1423115c1dull,
      0x4009e71b53617828ull, 0x3fdb83252b25e5c7ull, 0x400d8e2c9d477c19ull, 0x3ff255ea16da6e90ull,
      0x3ff985a407ba063aull, 0x40169e2ebe1371f3ull, 0x400d8cf7f9a50b77ull, 0x3ff88492e9f87a88ull,
      0x40119181e2684500ull, 0x40190c3d4ca07d62ull, 0x40168f12c283e51cull, 0x40141390e6be9d02ull,
      0x4000b767cc3003a2ull, 0x400d4f6e449e0226ull, 0x400d67990f33b426ull, 0x3fe1c9ef5f714548ull,
      0x401168c08dd718afull, 0x400a31a892ad4ba4ull, 0x400a3c55203d309dull, 0x4012879678475adbull,
      0x3fdf20f8e72c09a2ull, 0x3ff55f265a84da3full, 0x4018d357c8adc9cfull, 0x3ffe224bf4526fe5ull,
      0x3ff9a9778e6f8987ull, 0x3fdce1289d313c7eull, 0x3fff69130c2d9ffaull, 0x400c2c84d50b3c59ull,
      0x3fcf74845233907cull, 0x3ffd0e630a8e95e7ull, 0x3ff9c5cd4103a901ull, 0x3feef5fd6fdc1de0ull,
      0x4013e70a299d8d19ull, 0x40182f21652f6029ull, 0x4017028b8b2d4973ull, 0x40062851716f1ba6ull,
      0x3fdaacacea2a88aaull, 0x40018abb4efd394cull, 0x400a5de534b79a47ull, 0x40031d0f1338992cull,
      0x4012603ddc06b91cull, 0x4012ad48767c82caull, 0x401689227fd8288eull, 0x40079513ee7bf334ull,
      0x3ff7f8a32d712a61ull, 0x4016e6541d53dabeull, 0x4016399af8df76c5ull, 0x3fe97e50c7adca10ull,
      0x3ff540fca96782c2ull, 0x401096e11ed4f725ull, 0x4014a0e2d0117deeull, 0x401821c7a46215aaull,
      0x3fc0ff9c85c7b2e5ull, 0x3ff304d85b6a0bc9ull, 0x4005433f0032b803ull, 0x400bb0551ba8150full,
      0x40139065bd259acdull, 0x400bfbc7b92b8f00ull, 0x400a11c194588807ull, 0x3ff80dabf9e5beb9ull,
      0x401056f1c1b20a27ull, 0x400d45e0ce9dea18ull, 0x4017c4592657ce43ull, 0x3ff31383300a7bfbull,
  };
  static constexpr uint64_t kSeed0[8] = {
      0x401002332afaea2full, 0x3ffb1f360f9fd6f8ull, 0x3fd079f76badd9d6ull, 0x3fba95aa12b4c1c2ull,
      0x40147090dd8bf597ull, 0x4016f0a71959c4bbull, 0x400e7e2ac2356a97ull, 0x401255914bd568efull,
  };
  static constexpr uint64_t kSeed42[8] = {
      0x4013739e7d0677c8ull, 0x40060f78c4746b77ull, 0x401594340ed31b91ull, 0x401186da69b035aaull,
      0x3fe2ef7b927d6fb1ull, 0x40188522ebc012d0ull, 0x40132128b14aea77ull, 0x4013c185fd6a3f2bull,
  };
  auto check_seed = [](uint64_t seed, const uint64_t* want, size_t n) {
    Pin("Pcg64Uniform2Pi", static_cast<size_t>(seed), [&] {
      const std::vector<double> got = Pcg64Uniform2Pi(seed, n);
      Check(got.size() == n, "Pcg64Uniform2Pi(%llu, %zu): size %zu, want %zu", U(seed), n, got.size(), n);
      for (size_t i = 0; i < got.size() && i < n; ++i) {
        const uint64_t g = B(got[i]);
        Check(g == want[i], "Pcg64Uniform2Pi(%llu)[%zu]: got 0x%016llx, want 0x%016llx", U(seed), i, U(g), U(want[i]));
      }
    });
  };
  check_seed(5, kSeed5, std::size(kSeed5));
  check_seed(0, kSeed0, std::size(kSeed0));
  check_seed(42, kSeed42, std::size(kSeed42));
  Pin("Pcg64Uniform2Pi empty", 999, [&] { Check(Pcg64Uniform2Pi(5, 0).empty(), "Pcg64Uniform2Pi(5, 0) is empty"); });
  std::printf("pcg64_seed5_400: 400 seed-5 + 8 seed-0 + 8 seed-42 bit-exact pins\n");
}

// X042 Task 1: PyFloorMod, Hypot2, NpMedian1D, and NpInterpPeriodic360 bit-exact pins from Python / numpy.
static void X042NumPrimitives() {
  // PyFloorMod: exact CPython float_rem / numpy remainder on float64.
  static constexpr uint64_t kFloorModPins[][3] = {
      {0x0000000000000000ull, 0x4076800000000000ull, 0x0000000000000000ull},  // 0.0 % 360.0 = 0.0
      {0x8000000000000000ull, 0x4076800000000000ull, 0x0000000000000000ull},  // -0.0 % 360.0 = 0.0
      {0x0000000000000000ull, 0xc076800000000000ull, 0x8000000000000000ull},  // 0.0 % -360.0 = -0.0
      {0x8000000000000000ull, 0xc076800000000000ull, 0x8000000000000000ull},  // -0.0 % -360.0 = -0.0
      {0x4046c00000000000ull, 0x4076800000000000ull, 0x4046c00000000000ull},  // 45.5 % 360.0 = 45.5
      {0xc046c00000000000ull, 0x4076800000000000ull, 0x4073a80000000000ull},  // -45.5 % 360.0 = 314.5
      {0x4076800000000000ull, 0x4076800000000000ull, 0x0000000000000000ull},  // 360.0 % 360.0 = 0.0
      {0xc076800000000000ull, 0x4076800000000000ull, 0x0000000000000000ull},  // -360.0 % 360.0 = 0.0
      {0x4086aa0000000000ull, 0x4076800000000000ull, 0x4015000000000000ull},  // 725.25 % 360.0 = 5.25
      {0xc086aa0000000000ull, 0x4076800000000000ull, 0x40762c0000000000ull},  // -725.25 % 360.0 = 354.75
      {0xc066800000000000ull, 0x4076800000000000ull, 0x4066800000000000ull},  // -180.0 % 360.0 = 180.0
      {0x4066800000000000ull, 0x4076800000000000ull, 0x4066800000000000ull},  // 180.0 % 360.0 = 180.0
      {0x4016000000000000ull, 0x4008000000000000ull, 0x4004000000000000ull},  // 5.5 % 3.0 = 2.5
      {0xc016000000000000ull, 0x4008000000000000ull, 0x3fe0000000000000ull},  // -5.5 % 3.0 = 0.5
      {0x4016000000000000ull, 0xc008000000000000ull, 0xbfe0000000000000ull},  // 5.5 % -3.0 = -0.5
      {0xc016000000000000ull, 0xc008000000000000ull, 0xc004000000000000ull},  // -5.5 % -3.0 = -2.5
      {0xbc670ef54646d497ull, 0x3ff0000000000000ull, 0x3ff0000000000000ull},  // -1e-17 % 1.0 = 1.0
      {0xbc670ef54646d497ull, 0x4076800000000000ull, 0x4076800000000000ull},  // -1e-17 % 360.0 = 360.0
      {0x3c670ef54646d497ull, 0xbff0000000000000ull, 0xbff0000000000000ull},  // 1e-17 % -1.0 = -1.0
      {0x81a56e1fc2f8f359ull, 0x4076800000000000ull, 0x4076800000000000ull},  // -1e-300 % 360.0 = 360.0
      {0x4024000000000000ull, 0x3fd3333333333333ull, 0x3fb99999999999b4ull},  // 10.0 % 0.3
      {0xc024000000000000ull, 0x3fd3333333333333ull, 0x3fc999999999998cull},  // -10.0 % 0.3
      {0x4059000000000000ull, 0x3fd3333333333333ull, 0x3fb9999999999aa4ull},  // 100.0 % 0.3
      {0xbfb999999999999aull, 0x4076800000000000ull, 0x40767e6666666666ull},  // -0.1 % 360.0 = 359.9
      {0x3ff0000000000000ull, 0x7ff0000000000000ull, 0x3ff0000000000000ull},  // 1.0 % inf = 1.0
      {0xbff0000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull},  // -1.0 % inf = inf
      {0x3ff0000000000000ull, 0xfff0000000000000ull, 0xfff0000000000000ull},  // 1.0 % -inf = -inf
      {0xbff0000000000000ull, 0xfff0000000000000ull, 0xbff0000000000000ull},  // -1.0 % -inf = -1.0
  };
  for (size_t i = 0; i < std::size(kFloorModPins); ++i) {
    const double x = D(kFloorModPins[i][0]), m = D(kFloorModPins[i][1]);
    const uint64_t want = kFloorModPins[i][2];
    Pin("PyFloorMod", i, [&] {
      const uint64_t got = B(PyFloorMod(x, m));
      Check(got == want, "PyFloorMod(0x%016llx, 0x%016llx): got 0x%016llx, want 0x%016llx", U(B(x)), U(B(m)), U(got),
            U(want));
    });
  }
  Pin("PyFloorMod NaN/Inf", 99, [&] {
    Check(std::isnan(PyFloorMod(INFINITY, 360.0)), "PyFloorMod(inf, 360) is NaN");
    Check(std::isnan(PyFloorMod(-INFINITY, 360.0)), "PyFloorMod(-inf, 360) is NaN");
    Check(std::isnan(PyFloorMod(NAN, 360.0)), "PyFloorMod(nan, 360) is NaN");
    Check(std::isnan(PyFloorMod(1.0, NAN)), "PyFloorMod(1, nan) is NaN");
  });
  CheckThrows([] { (void)PyFloorMod(1.0, 0.0); }, "float modulo", "PyFloorMod(1, 0)");
  CheckThrows([] { (void)PyFloorMod(-1.0, -0.0); }, "float modulo", "PyFloorMod(-1, -0)");

  // Hypot2: std::sqrt(x * x + y * y) under kConvertMxcsr.
  static constexpr uint64_t kHypot2Pins[][3] = {
      {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull},
      {0x8000000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull},
      {0x4008000000000000ull, 0x4010000000000000ull, 0x4014000000000000ull},
      {0xc008000000000000ull, 0x4010000000000000ull, 0x4014000000000000ull},
      {0x3fb999999999999aull, 0x3fc999999999999aull, 0x3fcc9f25c5bfeddaull},
      {0xbfbf9add3739635full, 0x3fef9add3c0e56b8ull, 0x3fefd9d43deba0aeull},
      {0x3ddb7cdfd9d7bdbbull, 0x3ddb7cdfd9d7bdbbull, 0x3de36fd255a2213bull},
      {0x3ff3c0ca428c59fbull, 0xc002c3f34cbdc1e9ull, 0x400534b1b7b671fbull},
      {0x7ff0000000000000ull, 0x3ff0000000000000ull, 0x7ff0000000000000ull},
  };
  for (size_t i = 0; i < std::size(kHypot2Pins); ++i) {
    const double x = D(kHypot2Pins[i][0]), y = D(kHypot2Pins[i][1]);
    const uint64_t want = kHypot2Pins[i][2];
    Pin("Hypot2", i, [&] {
      const uint64_t got = B(Hypot2(x, y));
      Check(got == want, "Hypot2(0x%016llx, 0x%016llx): got 0x%016llx, want 0x%016llx", U(B(x)), U(B(y)), U(got),
            U(want));
    });
  }
  Pin("Hypot2 NaN", 99, [&] { Check(std::isnan(Hypot2(NAN, 1.0)), "Hypot2(nan, 1) is NaN"); });

  // NpMedian1D: numpy 1-D median.
  struct MedPin {
    const char* name;
    std::vector<uint64_t> v;
    uint64_t want;
  };
  const MedPin kMedPins[] = {
      {"single", {0x4045200000000000ull}, 0x4045200000000000ull},
      {"odd3", {0x4008000000000000ull, 0x3ff0000000000000ull, 0x4000000000000000ull}, 0x4000000000000000ull},
      {"odd5",
       {0x3fb999999999999aull, 0xbfd3333333333333ull, 0x3fe6666666666666ull, 0x3fc999999999999aull,
        0xbfe0000000000000ull},
       0x3fb999999999999aull},
      {"even2", {0x3ff0000000000000ull, 0x4000000000000000ull}, 0x3ff8000000000000ull},
      {"even4",
       {0x3fd3333333333333ull, 0x3fb999999999999aull, 0x3fd999999999999aull, 0x3fc999999999999aull},
       0x3fd0000000000000ull},
      {"even_neg0", {0x8000000000000000ull, 0x8000000000000000ull}, 0x0000000000000000ull},
      {"even_mix0", {0x8000000000000000ull, 0x0000000000000000ull}, 0x0000000000000000ull},
      {"odd_neg0", {0x8000000000000000ull}, 0x0000000000000000ull},
      {"nan_mid", {0x3ff0000000000000ull, 0x7ff8000000000000ull, 0x4008000000000000ull}, 0x7ff8000000000000ull},
      {"nan_first",
       {0x7ff8000000000000ull, 0x4000000000000000ull, 0x3ff0000000000000ull, 0x4010000000000000ull},
       0x7ff8000000000000ull},
      {"empty", {}, 0xfff8000000000000ull},
  };
  for (size_t i = 0; i < std::size(kMedPins); ++i) {
    const MedPin& p = kMedPins[i];
    std::vector<double> v;
    for (uint64_t b : p.v) v.push_back(D(b));
    Pin("NpMedian1D", i, [&] {
      const uint64_t got = B(NpMedian1D(v));
      Check(got == p.want, "NpMedian1D(%s): got 0x%016llx, want 0x%016llx", p.name, U(got), U(p.want));
    });
  }

  // NpInterpPeriodic360: numpy np.interp(x, xp, fp, period=360.0).
  struct InterpPerPin {
    const char* name;
    std::vector<uint64_t> x, xp, fp, want;
  };
  const InterpPerPin kInterpPerPins[] = {
      {"doc_example",
       {0xc066800000000000ull, 0xc065400000000000ull, 0xc067200000000000ull, 0x4067200000000000ull,
        0xc024000000000000ull, 0xc014000000000000ull, 0x0000000000000000ull, 0x4076d00000000000ull},
       {0x4067c00000000000ull, 0xc067c00000000000ull, 0x4075e00000000000ull, 0xc075e00000000000ull},
       {0x4014000000000000ull, 0x4024000000000000ull, 0x4008000000000000ull, 0x4010000000000000ull},
       {0x401e000000000000ull, 0x4014000000000000ull, 0x4021800000000000ull, 0x4019000000000000ull,
        0x4008000000000000ull, 0x400a000000000000ull, 0x400c000000000000ull, 0x400e000000000000ull}},
      {"wrap_180_unsorted",
       {0xc066800000000000ull, 0xc066700000000000ull, 0xc056800000000000ull, 0xbfb999999999999aull,
        0x0000000000000000ull, 0x3fb999999999999aull, 0x4056800000000000ull, 0x4066700000000000ull,
        0x4066800000000000ull, 0x4080e00000000000ull, 0xc080e00000000000ull},
       {0x4065400000000000ull, 0xc065400000000000ull, 0x0000000000000000ull, 0x4055400000000000ull,
        0xc055400000000000ull, 0xc024000000000000ull, 0x4024000000000000ull},
       {0x3fbeb851eb851eb8ull, 0x3fc70a3d70a3d70aull, 0x3fa999999999999aull, 0x3fb70a3d70a3d70aull,
        0x3fbc28f5c28f5c29ull, 0x3faeb851eb851eb8ull, 0x3fa47ae147ae147bull},
       {0x3fc3333333333333ull, 0x3fc3645a1cac0831ull, 0x3fbd36d06a039d37ull, 0x3fa9a6b50b0f27bfull,
        0x3fa999999999999aull, 0x3fa98c7e28240b78ull, 0x3fb77de44ab1177eull, 0x3fc3020c49ba5e35ull,
        0x3fc3333333333333ull, 0x3fc3333333333333ull, 0x3fc3333333333333ull}},
      {"single_point",
       {0xc066800000000000ull, 0x0000000000000000ull, 0x4056800000000000ull, 0x40767e6666666666ull},
       {0x4046800000000000ull},
       {0x4006000000000000ull},
       {0x4006000000000000ull, 0x4006000000000000ull, 0x4006000000000000ull, 0x4006000000000000ull}},
      {"with_nan_x",
       {0xc046800000000000ull, 0x7ff8000000000000ull, 0x4046800000000000ull},
       {0xc056800000000000ull, 0x0000000000000000ull, 0x4056800000000000ull},
       {0x3ff0000000000000ull, 0x4000000000000000ull, 0x4008000000000000ull},
       {0x3ff8000000000000ull, 0x7ff8000000000000ull, 0x4004000000000000ull}},
      {"empty_x",
       {},
       {0x0000000000000000ull, 0x4056800000000000ull, 0x4066800000000000ull},
       {0x3ff0000000000000ull, 0x4000000000000000ull, 0x4008000000000000ull},
       {}},
      {"dup_wrap_0_360",
       {0xc046800000000000ull, 0x0000000000000000ull, 0x4046800000000000ull, 0x4066800000000000ull,
        0x4073b00000000000ull, 0x4076800000000000ull},
       {0x0000000000000000ull, 0x4066800000000000ull, 0x4076800000000000ull},
       {0x3ff0000000000000ull, 0x4014000000000000ull, 0x4022000000000000ull},
       {0x4000000000000000ull, 0x4022000000000000ull, 0x4020000000000000ull, 0x4014000000000000ull,
        0x4000000000000000ull, 0x4022000000000000ull}},
      {"dup_wrap_360_0",
       {0xc046800000000000ull, 0x0000000000000000ull, 0x4046800000000000ull, 0x4066800000000000ull,
        0x4073b00000000000ull, 0x4076800000000000ull},
       {0x4076800000000000ull, 0x4066800000000000ull, 0x0000000000000000ull},
       {0x4022000000000000ull, 0x4014000000000000ull, 0x3ff0000000000000ull},
       {0x4020000000000000ull, 0x3ff0000000000000ull, 0x4000000000000000ull, 0x4014000000000000ull,
        0x4020000000000000ull, 0x3ff0000000000000ull}},
      {"xp_with_nan",
       {0x0000000000000000ull, 0x4046800000000000ull, 0x4056800000000000ull, 0x4066800000000000ull,
        0x4070e00000000000ull},
       {0x4056800000000000ull, 0x7ff8000000000000ull, 0x0000000000000000ull, 0x4066800000000000ull},
       {0x4000000000000000ull, 0x4058c00000000000ull, 0x3ff0000000000000ull, 0x4008000000000000ull},
       {0x3ff0000000000000ull, 0x3ff8000000000000ull, 0x4000000000000000ull, 0x4008000000000000ull,
        0x7ff8000000000000ull}},
      {"xp_with_pos_neg_inf",
       {0x0000000000000000ull, 0x4046800000000000ull, 0x4056800000000000ull, 0x4066800000000000ull,
        0x4070e00000000000ull},
       {0x7ff0000000000000ull, 0x4056800000000000ull, 0xfff0000000000000ull, 0x0000000000000000ull,
        0x4066800000000000ull},
       {0x4056000000000000ull, 0x4000000000000000ull, 0x4053400000000000ull, 0x3ff0000000000000ull,
        0x4008000000000000ull},
       {0x3ff0000000000000ull, 0x3ff8000000000000ull, 0x4000000000000000ull, 0x4008000000000000ull,
        0xfff8000000000000ull}},
  };
  for (size_t i = 0; i < std::size(kInterpPerPins); ++i) {
    const InterpPerPin& p = kInterpPerPins[i];
    std::vector<double> x, xp, fp;
    for (uint64_t b : p.x) x.push_back(D(b));
    for (uint64_t b : p.xp) xp.push_back(D(b));
    for (uint64_t b : p.fp) fp.push_back(D(b));
    Pin("NpInterpPeriodic360", i, [&] {
      const std::vector<double> got = NpInterpPeriodic360(x, xp, fp);
      Check(got.size() == p.want.size(), "NpInterpPeriodic360(%s): size %zu, want %zu", p.name, got.size(),
            p.want.size());
      for (size_t k = 0; k < got.size() && k < p.want.size(); ++k) {
        const uint64_t gb = B(got[k]), wb = p.want[k];
        const bool ok = (gb == wb) || (std::isnan(got[k]) && std::isnan(D(wb)));
        Check(ok, "NpInterpPeriodic360(%s)[%zu]: got 0x%016llx, want 0x%016llx", p.name, k, U(gb), U(wb));
      }
    });
  }
  {
    const double x1[1] = {0.0}, a2[2] = {0.0, 1.0}, b1[1] = {0.0};
    CheckThrows([&] { (void)NpInterpPeriodic360(x1, {}, {}); }, "array of sample points is empty",
                "NpInterpPeriodic360 empty xp");
    CheckThrows([&] { (void)NpInterpPeriodic360(x1, a2, b1); }, "fp and xp are not of the same length.",
                "NpInterpPeriodic360 length mismatch");
  }
  std::printf("x042_num_primitives: PyFloorMod(%zu) + Hypot2(%zu) + NpMedian1D(%zu) + NpInterpPeriodic360(%zu)\n",
              std::size(kFloorModPins), std::size(kHypot2Pins), std::size(kMedPins), std::size(kInterpPerPins));
}

template <typename F>
static void Group(const char* name, F&& f) {
  const int c0 = g_checks, f0 = g_failures;
  BeginGroup(name);
  f();
  EndGroup(name, c0, f0);
}

int main() {
  std::setvbuf(stdout, nullptr, _IONBF, 0);  // nothing printed is lost if a check crashes the process
  {
    FpEnvGuard guard;  // the pins were computed in the default environment, which is the one conversion runs in
    Group("num_pins_match_python", [] {
      PySumPins();
      FloorDivPins();
      RoundPins();
      PackPins();
      ReductionPins();
    });
    Group("exp_atan2_within_one_ulp", ExpAtan2);
    Group("contraction_probe_unfused", ContractionProbeUnfused);
    Group("fused_dot", FusedDot);
  }
  Group("fp_env_guard_restores", FpEnvGuardRestores);
  Group("run_under_convert_env", RunUnderConvertEnvCheck);
  Group("x040_argmax", X040Argmax);
  Group("x040_sin_cos", X040SinCos);
  Group("x040_interp", X040Interp);
  Group("x040_arange", X040Arange);
  Group("x040_round_decimals", X040RoundDecimals);
  {
    FpEnvGuard guard;
    Group("np_degrees", NpDegreesPins);
    Group("py_set_order_tuple3", PySetOrderTuple3Pins);
    Group("pcg64_seed5_400", Pcg64Seed5Pins);
    Group("x042_num_primitives", X042NumPrimitives);
  }
  std::printf("%s: %d checks, %d failures\n", g_failures ? "FAILED" : "PASSED", g_checks, g_failures);
  return g_failures ? 1 : 0;
}
