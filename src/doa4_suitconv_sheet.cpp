// Suit converter (X042 Stage 2): shared DOA4 native kind-2 retail cloth sheet core, deterministic Gao-Han Nelder-Mead
// optimizer, geometric standoff/raycast helpers, G1 cloth reader, and Xenos tiled DXT1 decoder.
#include "doa4_suitconv_fp.h"

#include "doa4_suitconv_sheet.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "doa4_suitconv_be.h"
#include "doa4_suitconv_num.h"
#include "doa4_suitconv_sort.h"
#include "doa4_suitconv_tpr.h"

namespace doa4::suitconv::sheet {

namespace {

constexpr size_t kRecSize = 0x60;
constexpr size_t kPtrAt = 0x38;
constexpr size_t kShapeSize = 28;
constexpr uint32_t kMapStop = 0xFFFFFFFFu;
constexpr uint32_t kTerm999Bits = 0x4479C000u;  // float32(999.0f)
constexpr double kTau = 6.283185307179586;      // exact IEEE-754 2*pi == CPython math.tau

constexpr double kNaN() { return std::numeric_limits<double>::quiet_NaN(); }

bool IsPresent(const Vec3& p) { return !std::isnan(p[0]) && !std::isnan(p[1]) && !std::isnan(p[2]); }

Vec3 Add(const Vec3& a, const Vec3& b) { return Vec3{a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 Sub(const Vec3& a, const Vec3& b) { return Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 Cross(const Vec3& a, const Vec3& b) {
  return Vec3{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

// 1-D np.linalg.norm(v) -> sqrt(NpDotFused(v, v, 3))
double Norm1D(const Vec3& v) { return std::sqrt(num::NpDotFused(v.data(), v.data(), 3)); }

// Row-wise np.linalg.norm(A, axis=1) -> sqrt(NpSumLastAxis(x^2, y^2, z^2)) (unfused)
double NormRow3(const Vec3& v) {
  const double sq[3] = {v[0] * v[0], v[1] * v[1], v[2] * v[2]};
  return std::sqrt(num::NpSumLastAxis(std::span<const double>(sq, 3)));
}

// (d @ rot)[j] where rot columns are bone axes in sheet frame (rot == R.T in retail_sheet.py).
Vec3 TransformToLocal(const Vec3& d, const std::array<Vec3, 3>& rot) {
  Vec3 out{};
  for (int j = 0; j < 3; ++j) {
    const double col[3] = {rot[0][j], rot[1][j], rot[2][j]};
    out[j] = num::NpDotFused(d.data(), col, 3);
  }
  return out;
}

uint32_t XenosTiledBlock(uint32_t x, uint32_t y, uint32_t w, uint32_t log_bpp) {
  const uint32_t aw = (w + 31u) & ~31u;
  const uint32_t macro = ((x >> 5) + (y >> 5) * (aw >> 5)) << (log_bpp + 7u);
  const uint32_t micro = ((x & 7u) + ((y & 6u) << 2)) << log_bpp;
  const uint32_t off = macro + ((micro & ~15u) << 1) + (micro & 15u) + ((y & 8u) << (3u + log_bpp)) + ((y & 1u) << 4);
  return (((off & ~511u) << 3) + ((off & 448u) << 2) + (off & 63u) + ((y & 16u) << 7) +
          (((((y & 8u) >> 2) + (x >> 3)) & 3u) << 6)) >>
         log_bpp;
}

std::array<double, 3> Unpack565(uint16_t c) {
  const int r = static_cast<int>((c >> 11) & 31u) * 255 / 31;
  const int g = static_cast<int>((c >> 5) & 63u) * 255 / 63;
  const int b = static_cast<int>(c & 31u) * 255 / 31;
  return {static_cast<double>(r), static_cast<double>(g), static_cast<double>(b)};
}

std::vector<std::vector<uint32_t>> MapRuns(std::span<const uint32_t> words) {
  std::vector<std::vector<uint32_t>> runs;
  std::vector<uint32_t> cur;
  for (uint32_t w : words) {
    if (w == kMapStop) break;
    cur.push_back(w);
    if ((w & 1u) == 0u) {
      runs.push_back(std::move(cur));
      cur.clear();
    }
  }
  if (!cur.empty()) throw ConvertError("vertex map ends inside a run");
  return runs;
}

// Exact scalar port of NumPy 2.x (X86_V3 / x86-simd-sort AVX2 4-lane) bitonic argsort for n <= 64.
// Needed because Nelder-Mead on inactive parameters produces tied Fv simplex vertices, and NumPy 2.x's
// default np.argsort(Fv) uses x86-simd-sort's 4-lane bitonic sorting network on X86_V3 hosts.
struct KvPair {
  double key;
  size_t idx;
};
using Lane4 = std::array<KvPair, 4>;

std::pair<KvPair, KvPair> CoexPair(KvPair a, KvPair b) {
  return (b.key < a.key) ? std::make_pair(b, a) : std::make_pair(a, b);
}

void Coex4(const Lane4& a, const Lane4& b, Lane4& lo, Lane4& hi) {
  for (size_t i = 0; i < 4; ++i) {
    if (b[i].key < a[i].key) {
      lo[i] = b[i];
      hi[i] = a[i];
    } else {
      lo[i] = a[i];
      hi[i] = b[i];
    }
  }
}

Lane4 SortLane4(const Lane4& r) {
  auto [a0, a1] = CoexPair(r[0], r[1]);
  auto [a2, a3] = CoexPair(r[2], r[3]);
  auto [b0, b3] = CoexPair(a0, a3);
  auto [b1, b2] = CoexPair(a1, a2);
  auto [c0, c1] = CoexPair(b0, b1);
  auto [c2, c3] = CoexPair(b2, b3);
  return Lane4{c0, c1, c2, c3};
}

Lane4 MergeLane4(const Lane4& r) {
  auto [a0, a2] = CoexPair(r[0], r[2]);
  auto [a1, a3] = CoexPair(r[1], r[3]);
  auto [b0, b1] = CoexPair(a0, a1);
  auto [b2, b3] = CoexPair(a2, a3);
  return Lane4{b0, b1, b2, b3};
}

void BitonicMergeK(Lane4* regs, size_t k) {
  if (k == 1) {
    regs[0] = MergeLane4(regs[0]);
    return;
  }
  const size_t h = k / 2;
  for (size_t i = 0; i < h; ++i) {
    Lane4 lo{}, hi{};
    Coex4(regs[i], regs[h + i], lo, hi);
    regs[i] = lo;
    regs[h + i] = hi;
  }
  BitonicMergeK(regs, h);
  BitonicMergeK(regs + h, h);
}

void BitonicSortK(Lane4* regs, size_t k) {
  if (k == 1) {
    regs[0] = SortLane4(regs[0]);
    return;
  }
  const size_t h = k / 2;
  BitonicSortK(regs, h);
  BitonicSortK(regs + h, h);
  for (size_t i = 0; i < h; ++i) {
    const Lane4& rsrc = regs[k - 1 - i];
    const Lane4 rrev{rsrc[3], rsrc[2], rsrc[1], rsrc[0]};
    Lane4 lo{}, hi{};
    Coex4(regs[i], rrev, lo, hi);
    regs[i] = lo;
    regs[k - 1 - i] = Lane4{hi[3], hi[2], hi[1], hi[0]};
  }
  BitonicMergeK(regs, h);
  BitonicMergeK(regs + h, h);
}

void ArgsortSimdBitonic(std::span<const double> v, std::vector<size_t>& out_ord, std::vector<KvPair>& fin,
                        std::vector<size_t>& nans) {
  const size_t len = v.size();
  out_ord.clear();
  out_ord.reserve(len);
  if (len > 64u) {
    const auto ord = num::NpArgsort(v);
    for (int64_t idx : ord) out_ord.push_back(static_cast<size_t>(idx));
    return;
  }
  fin.clear();
  nans.clear();
  for (size_t i = 0; i < len; ++i) {
    if (std::isnan(v[i])) {
      nans.push_back(i);
    } else {
      fin.push_back(KvPair{v[i], i});
    }
  }
  if (fin.size() <= 1u) {
    for (const auto& p : fin) out_ord.push_back(p.idx);
    for (size_t ni : nans) out_ord.push_back(ni);
    return;
  }
  size_t m = 4u;
  while (m < fin.size()) m *= 2u;
  const size_t nregs = m / 4u;
  std::array<Lane4, 16> regs{};
  const double inf = std::numeric_limits<double>::infinity();
  for (size_t i = 0; i < m; ++i) {
    regs[i / 4u][i % 4u] = (i < fin.size()) ? fin[i] : KvPair{inf, static_cast<size_t>(-1)};
  }
  BitonicSortK(regs.data(), nregs);
  for (size_t i = 0; i < fin.size(); ++i) out_ord.push_back(regs[i / 4u][i % 4u].idx);
  for (size_t ni : nans) out_ord.push_back(ni);
}

}  // namespace

Kind2Sheet DecodeSheet(std::span<const uint8_t> cat, size_t entry_index) {
  if (cat.size() < 12) throw ConvertError("DecodeSheet: .cat truncated before header +8");
  const be::Reader rd(cat);
  const uint32_t base = rd.U32(8);
  if (base == 0) throw ConvertError("DecodeSheet: missing or OOB +8 section");
  return DecodeSheetAt(cat, base, entry_index);
}

Kind2Sheet DecodeSheetAt(std::span<const uint8_t> cat, uint32_t base, size_t entry_index) {
  const be::Reader rd(cat);
  if (base >= cat.size()) throw ConvertError("DecodeSheet: missing or OOB +8 section");

  // Walk the +8 directory until kind == 0xFF
  std::vector<uint32_t> ents;
  std::array<uint8_t, 8> end_entry{};
  uint64_t p = base;
  while (true) {
    if (p > cat.size() || cat.size() - p < 8) throw ConvertError("DecodeSheet: directory runs past end of file");
    if (cat[p] == 0xFF) {
      std::memcpy(end_entry.data(), cat.data() + p, 8);
      break;
    }
    if (cat[p] == 2) ents.push_back(rd.U32(static_cast<int64_t>(p + 4)));
    p += 8;
  }

  if (entry_index >= ents.size()) throw ConvertError("DecodeSheet: kind-2 entry index out of range");

  const uint64_t o = uint64_t(base) + uint64_t(ents[entry_index]);
  if (o > cat.size() || cat.size() - o < kRecSize) throw ConvertError("DecodeSheet: record runs past end of file");

  Kind2Sheet s;
  s.ring = rd.U8(static_cast<int64_t>(o + 0));
  s.axis = rd.U8(static_cast<int64_t>(o + 1));
  s.bone = rd.U8(static_cast<int64_t>(o + 2));
  s.b3 = rd.U8(static_cast<int64_t>(o + 3));
  s.obj = rd.U16(static_cast<int64_t>(o + 4));
  s.cols = rd.U8(static_cast<int64_t>(o + 6));
  s.segs = rd.U8(static_cast<int64_t>(o + 7));
  s.split = rd.U8(static_cast<int64_t>(o + 8));
  s.raw9_11 = {rd.U8(static_cast<int64_t>(o + 9)), rd.U8(static_cast<int64_t>(o + 10)),
               rd.U8(static_cast<int64_t>(o + 11))};
  s.flags = rd.U32(static_cast<int64_t>(o + 12));
  for (size_t i = 0; i < 10; ++i) s.coeff[i] = rd.F32(static_cast<int64_t>(o + 16 + 4 * i));

  std::array<uint32_t, 10> ptr{};
  for (size_t i = 0; i < 10; ++i) ptr[i] = rd.U32(static_cast<int64_t>(o + kPtrAt + 4 * i));

  if (ptr[7] != 0) throw ConvertError("DecodeSheet: unsupported list: vertex anchors");
  if (ptr[8] != 0) throw ConvertError("DecodeSheet: unsupported list: angular constraint");
  if (ptr[4] == 0) throw ConvertError("DecodeSheet: sheet without a vertex map");

  auto at = [&](size_t idx, uint64_t need) -> uint64_t {
    const uint64_t a = uint64_t(base) + uint64_t(ptr[idx]);
    if (a > cat.size() || cat.size() - a < need) throw ConvertError("DecodeSheet: list runs past end of file");
    return a;
  };

  if (ptr[0] != 0) {
    const uint64_t a = at(0, 4ull * s.segs);
    s.lateral.resize(s.segs);
    for (size_t i = 0; i < s.segs; ++i) s.lateral[i] = rd.F32(static_cast<int64_t>(a + 4 * i));
  }
  if (ptr[1] != 0) {
    const uint64_t a = at(1, 4ull * s.cols);
    s.segment.resize(s.cols);
    for (size_t i = 0; i < s.cols; ++i) s.segment[i] = rd.F32(static_cast<int64_t>(a + 4 * i));
  }
  if (ptr[2] != 0) {
    const uint64_t a = at(2, 4ull * s.cols);
    s.angle.resize(s.cols);
    for (size_t i = 0; i < s.cols; ++i) s.angle[i] = static_cast<int32_t>(rd.U32(static_cast<int64_t>(a + 4 * i)));
  }
  if (ptr[3] != 0) {
    const uint64_t a = at(3, 16ull * s.cols);
    s.anchor.resize(s.cols);
    for (size_t c = 0; c < s.cols; ++c) {
      const uint64_t ao = a + 16ull * c;
      const double x = rd.F32(static_cast<int64_t>(ao));
      const double y = rd.F32(static_cast<int64_t>(ao + 4));
      const double z = rd.F32(static_cast<int64_t>(ao + 8));
      const uint32_t ww = rd.U32(static_cast<int64_t>(ao + 12));
      if (ww != 0u) throw ConvertError("DecodeSheet: anchor has non-zero w");
      s.anchor[c] = Vec3{x, y, z};
    }
  }

  size_t total_members = 0;
  if (ptr[9] != 0) {
    uint64_t q = at(9, 16);
    const size_t ng = size_t(s.cols) * size_t(s.segs);
    s.offsets.resize(ng);
    for (size_t col = 0; col < s.cols; ++col) {
      for (size_t row = 0; row < s.segs; ++row) {
        auto& g = s.offsets[col * s.segs + row];
        while (true) {
          if (q > cat.size() || cat.size() - q < 16)
            throw ConvertError("DecodeSheet: offset groups run past end of file");
          const uint32_t wx = rd.U32(static_cast<int64_t>(q));
          const uint32_t wy = rd.U32(static_cast<int64_t>(q + 4));
          const uint32_t wz = rd.U32(static_cast<int64_t>(q + 8));
          const uint32_t ww = rd.U32(static_cast<int64_t>(q + 12));
          q += 16;
          if (wx == kTerm999Bits && wy == kTerm999Bits && wz == kTerm999Bits && ww == 0u) break;
          const double x = static_cast<double>(std::bit_cast<float>(wx));
          const double y = static_cast<double>(std::bit_cast<float>(wy));
          const double z = static_cast<double>(std::bit_cast<float>(wz));
          if (x == 999.0) throw ConvertError("DecodeSheet: offset block with x 999.0 is not terminator");
          if (ww != 0u) throw ConvertError("DecodeSheet: offset member has non-zero w");
          g.push_back(Vec3{x, y, z});
          ++total_members;
        }
      }
    }
  }

  const size_t nmem = (ptr[9] != 0) ? total_members : size_t(s.cols) * size_t(s.segs);
  {
    uint64_t q = at(4, 4);
    for (size_t mi = 0; mi < nmem; ++mi) {
      bool stop = false;
      while (true) {
        if (q > cat.size() || cat.size() - q < 4) throw ConvertError("DecodeSheet: vertex map runs past end of file");
        const uint32_t w = rd.U32(static_cast<int64_t>(q));
        q += 4;
        s.map_words.push_back(w);
        if (w == kMapStop) {
          stop = true;
          break;
        }
        if ((w & 1u) == 0u) break;
      }
      if (stop) break;
    }
  }

  if (ptr[5] != 0) {
    uint64_t q = at(5, 4);
    while (true) {
      if (q > cat.size() || cat.size() - q < 4)
        throw ConvertError("DecodeSheet: collision list runs past end of file");
      if (cat[q + 1] == 0xFF) {
        if (cat[q] != 0 || cat[q + 2] != 0 || cat[q + 3] != 0)
          throw ConvertError("DecodeSheet: bad collision terminator");
        break;
      }
      if (cat.size() - q < kShapeSize) throw ConvertError("DecodeSheet: collision list runs past end of file");
      if (cat[q + 2] != 0 || cat[q + 3] != 0) throw ConvertError("DecodeSheet: shape reserved bytes non-zero");
      Shape sh;
      sh.bone = cat[q];
      sh.kind = cat[q + 1];
      for (size_t k = 0; k < 6; ++k) sh.params[k] = rd.F32(static_cast<int64_t>(q + 4 + 4 * k));
      s.shapes.push_back(sh);
      q += kShapeSize;
    }
  }

  s.end_entry_8b = end_entry;
  return s;
}

core::Bytes EncodeSheet(const Kind2Sheet& s, uint32_t base) {
  if ((base % 4u) != 0u) throw ConvertError("EncodeSheet: base is not 4-byte aligned");
  if (!s.lateral.empty() && s.lateral.size() != s.segs) throw ConvertError("EncodeSheet: lateral size != segs");
  if (!s.segment.empty() && s.segment.size() != s.cols) throw ConvertError("EncodeSheet: segment size != cols");
  if (!s.angle.empty() && s.angle.size() != s.cols) throw ConvertError("EncodeSheet: angle size != cols");
  if (!s.anchor.empty() && s.anchor.size() != s.cols) throw ConvertError("EncodeSheet: anchor size != cols");
  if (s.map_words.empty()) throw ConvertError("EncodeSheet: empty vertex map");

  size_t nmem = 0;
  if (!s.offsets.empty()) {
    if (s.offsets.size() != size_t(s.cols) * size_t(s.segs))
      throw ConvertError("EncodeSheet: offset groups need one group per node");
    for (const auto& g : s.offsets) {
      for (const auto& v : g) {
        if (v[0] >= 999.0) throw ConvertError("EncodeSheet: offset member has x >= 999.0");
        ++nmem;
      }
    }
  } else {
    nmem = size_t(s.cols) * size_t(s.segs);
  }

  auto stop_it = std::find(s.map_words.begin(), s.map_words.end(), kMapStop);
  if (stop_it != s.map_words.end()) {
    if (stop_it + 1 != s.map_words.end()) throw ConvertError("EncodeSheet: words after map stop word");
  } else {
    size_t runs = 0;
    for (uint32_t w : s.map_words)
      if ((w & 1u) == 0u) ++runs;
    if (runs != nmem || (s.map_words.back() & 1u) != 0u)
      throw ConvertError("EncodeSheet: map run count does not match members");
  }

  for (const auto& sh : s.shapes) {
    if (sh.kind == 0xFF) throw ConvertError("EncodeSheet: bad shape kind 0xFF");
  }

  be::Writer w;
  w.U8(s.ring);
  w.U8(s.axis);
  w.U8(s.bone);
  w.U8(s.b3);
  w.U16(s.obj);
  w.U8(s.cols);
  w.U8(s.segs);
  w.U8(s.split);
  w.U8(s.raw9_11[0]);
  w.U8(s.raw9_11[1]);
  w.U8(s.raw9_11[2]);
  w.U32(s.flags);
  for (double c : s.coeff) w.F32(c);
  w.Zeros(40);  // 10 u32 pointers at +0x38, patched below

  std::array<uint32_t, 10> ptrs{};
  auto put = [&](size_t idx, std::span<const uint8_t> data) {
    const size_t pad = (16u - (w.size() % 16u)) % 16u;
    w.Zeros(pad);
    ptrs[idx] = be::CheckU32(uint64_t(base) + uint64_t(w.size()));
    w.Bytes(data);
  };

  if (!s.anchor.empty()) {
    be::Writer lw;
    for (const auto& v : s.anchor) {
      lw.F32(v[0]);
      lw.F32(v[1]);
      lw.F32(v[2]);
      lw.F32(0.0);
    }
    put(3, lw.bytes());
  }
  if (!s.offsets.empty()) {
    be::Writer lw;
    for (const auto& g : s.offsets) {
      for (const auto& v : g) {
        lw.F32(v[0]);
        lw.F32(v[1]);
        lw.F32(v[2]);
        lw.F32(0.0);
      }
      lw.F32(999.0);
      lw.F32(999.0);
      lw.F32(999.0);
      lw.F32(0.0);
    }
    put(9, lw.bytes());
  }
  {
    be::Writer lw;
    for (uint32_t mw : s.map_words) lw.U32(mw);
    put(4, lw.bytes());
  }
  if (!s.lateral.empty()) {
    be::Writer lw;
    for (double v : s.lateral) lw.F32(v);
    put(0, lw.bytes());
  }
  if (!s.segment.empty()) {
    be::Writer lw;
    for (double v : s.segment) lw.F32(v);
    put(1, lw.bytes());
  }
  if (!s.angle.empty()) {
    be::Writer lw;
    for (int32_t v : s.angle) lw.U32(static_cast<uint32_t>(v));
    put(2, lw.bytes());
  }
  if (!s.shapes.empty()) {
    be::Writer lw;
    for (const auto& sh : s.shapes) {
      lw.U8(sh.bone);
      lw.U8(sh.kind);
      lw.U8(0);
      lw.U8(0);
      for (double p : sh.params) lw.F32(p);
    }
    lw.U8(0);
    lw.U8(0xFF);
    lw.U8(0);
    lw.U8(0);
    put(5, lw.bytes());
  }

  core::Bytes out = w.Take();
  for (size_t i = 0; i < 10; ++i) be::PackIntoU32(out, static_cast<int64_t>(kPtrAt + 4 * i), ptrs[i]);
  return out;
}

void PatchCatWithSheet(core::Bytes* cat, const Kind2Sheet& s) {
  if (!cat) throw ConvertError("PatchCatWithSheet: null cat");
  if (cat->size() < 0x18) throw ConvertError("PatchCatWithSheet: .cat truncated before header +0x18");
  if (s.end_entry_8b[0] != 0xFF) throw ConvertError("PatchCatWithSheet: end_entry_8b[0] != 0xFF");

  const be::Reader rd(*cat);
  if (rd.U32(8) != 0u) throw ConvertError("PatchCatWithSheet: suit .cat header +8 is non-zero");

  const uint32_t mc = rd.U32(0x14);
  if (mc == 0 || mc > cat->size() || cat->size() - mc < 0x20)
    throw ConvertError("PatchCatWithSheet: missing or OOB MULTI_CLOTH chunk");
  static constexpr char kMcMagic[12] = {'M', 'U', 'L', 'T', 'I', '_', 'C', 'L', 'O', 'T', 'H', '\0'};
  if (std::memcmp(cat->data() + mc, kMcMagic, 12) != 0)
    throw ConvertError("PatchCatWithSheet: bad MULTI_CLOTH magic");
  const uint64_t cf = uint64_t(mc) + 0x18;
  const uint32_t table_rel = rd.U32(static_cast<int64_t>(uint64_t(mc) + 0x1C));
  const uint64_t te = uint64_t(mc) + uint64_t(table_rel);
  if (cf > cat->size() || cat->size() - cf < 4 || te > cat->size() || cat->size() - te < 4)
    throw ConvertError("PatchCatWithSheet: MULTI_CLOTH count or table entry OOB");
  const uint32_t count = rd.U32(static_cast<int64_t>(cf));
  if (count != 1u) throw ConvertError("PatchCatWithSheet: MULTI_CLOTH count != 1");

  const core::Bytes rec = EncodeSheet(s, 0x10);

  be::Writer sw;
  sw.U8(2);
  sw.U8(0);
  sw.U8(0);
  sw.U8(0);
  sw.U32(0x10);
  sw.Bytes(s.end_entry_8b);
  sw.Bytes(rec);
  const size_t sec_pad = (16u - (sw.size() % 16u)) % 16u;
  sw.Zeros(sec_pad);
  const core::Bytes section = sw.Take();

  const size_t sec_at = (cat->size() + 15u) / 16u * 16u;
  const uint32_t sec_at_u32 = be::CheckU32(sec_at);

  core::Bytes out = *cat;
  out.resize(sec_at, 0);
  out.insert(out.end(), section.begin(), section.end());
  be::PackIntoU32(out, 8, sec_at_u32);
  be::PackIntoU32(out, static_cast<int64_t>(cf), 0);
  be::PackIntoU32(out, static_cast<int64_t>(te), 0);
  *cat = std::move(out);
}

std::map<int, BoneFrame> SheetFrames(const core::Model& m, int sheet_bone, bool add_virtual_thighs) {
  const auto cm = core::ChannelMapOf(m);
  auto joint_of = [&](int b) -> Vec3 {
    const int64_t code = 0x9000 + b;
    const int64_t* nid = cm.out.Find(code);
    if (!nid) throw ConvertError("SheetFrames: bone channel missing");
    const Vec3* j = m.joint.Find(*nid);
    if (!j) throw ConvertError("SheetFrames: bone joint missing");
    return *j;
  };

  const Vec3 H = joint_of(sheet_bone);
  const std::array<Vec3, 3> kEye = {{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}}};

  std::map<int, BoneFrame> out;
  for (int b : {0, 2, 6, 12}) out[b] = BoneFrame{Sub(joint_of(b), H), kEye};
  if (out.find(sheet_bone) == out.end()) out[sheet_bone] = BoneFrame{Vec3{0.0, 0.0, 0.0}, kEye};

  if (add_virtual_thighs) {
    const std::array<std::array<int, 3>, 2> vspecs = {{{0x82, 6, 7}, {0x86, 12, 13}}};
    for (const auto& sp : vspecs) {
      const Vec3 jb = joint_of(sp[1]);
      const Vec3 jk = joint_of(sp[2]);
      const Vec3 d = Sub(jk, jb);
      const double n = Norm1D(d);
      if (!(n > 0.0)) throw ConvertError("SheetFrames: degenerate virtual thigh axis");
      const Vec3 z{d[0] / n, d[1] / n, d[2] / n};
      const Vec3 x{1.0, 0.0, 0.0};
      const Vec3 y = Cross(z, x);
      BoneFrame bf;
      bf.origin = Sub(jb, H);
      for (int r = 0; r < 3; ++r) {
        bf.rot[r][0] = x[r];
        bf.rot[r][1] = y[r];
        bf.rot[r][2] = z[r];
      }
      out[sp[0]] = bf;
    }
  }
  return out;
}

std::vector<Vec3> DeclPositions(const core::Model& m, int obj_id, int decl_id, const Vec3& H, uint32_t* out_stride) {
  if (obj_id < 0 || static_cast<size_t>(obj_id) >= m.geo.size())
    throw ConvertError("DeclPositions: obj_id out of range");
  const auto& g = m.geo[static_cast<size_t>(obj_id)];
  if (decl_id < 0 || static_cast<size_t>(decl_id) >= g.decls.size())
    throw ConvertError("DeclPositions: decl_id out of range");
  const auto& dc = g.decls[static_cast<size_t>(decl_id)];

  const uint32_t vb_idx = dc.Vb();
  if (vb_idx >= m.vbs.size()) throw ConvertError("DeclPositions: vb index out of range");
  const auto [base, vb_sz] = tpr::BufSpan(m.vbs[vb_idx]);
  (void)vb_sz;
  const uint32_t stride = dc.Stride();
  if (out_stride) *out_stride = stride;

  const tpr::DeclElem* pe = nullptr;
  for (const auto& e : dc.elems) {
    if (e.a == 0 && e.e == 0 && e.f == 0) {
      pe = &e;
      break;
    }
  }
  if (!pe) throw ConvertError("DeclPositions: decl has no position element");

  const Vec3* own_ptr = m.joint.Find(static_cast<int64_t>(obj_id));
  const Vec3 own = own_ptr ? *own_ptr : Vec3{0.0, 0.0, 0.0};

  const uint32_t nv = dc.head[5];
  if (nv > 0 && (stride == 0 || nv > m.x.data.size() / stride + 1))
    throw ConvertError("DeclPositions: vertex count exceeds buffer");

  std::vector<Vec3> out(nv);
  for (uint32_t j = 0; j < nv; ++j) {
    const int64_t off = static_cast<int64_t>(base) + static_cast<int64_t>(j) * static_cast<int64_t>(stride) +
                        static_cast<int64_t>(pe->b);
    const auto ev = tpr::DecodeElem(m.x.data, off, pe->c);
    out[j] = Vec3{(ev.v[0] + own[0]) - H[0], (ev.v[1] + own[1]) - H[1], (ev.v[2] + own[2]) - H[2]};
  }
  return out;
}

std::vector<std::vector<Vec3>> SheetMeshRows(const core::Model& m, const Kind2Sheet& s, const Vec3& H) {
  const size_t cols = s.cols;
  const size_t segs = s.segs;
  const size_t ng = cols * segs;
  const bool has_off = !s.offsets.empty();
  if (has_off && s.offsets.size() != ng) throw ConvertError("SheetMeshRows: offsets size != cols * segs");

  const auto runs = MapRuns(s.map_words);
  std::map<int, std::pair<std::vector<Vec3>, uint32_t>> cache;

  std::vector<std::vector<Vec3>> rows(segs, std::vector<Vec3>(cols, Vec3{kNaN(), kNaN(), kNaN()}));

  size_t mem_cursor = 0;
  for (size_t gi = 0; gi < ng; ++gi) {
    const size_t c = gi / segs;
    const size_t r0 = gi % segs;

    std::vector<size_t> zero_members;
    if (has_off) {
      const auto& g = s.offsets[gi];
      for (const auto& off : g) {
        if (off[0] == 0.0 && off[1] == 0.0 && off[2] == 0.0) zero_members.push_back(mem_cursor);
        ++mem_cursor;
      }
    } else {
      zero_members.push_back(gi);
    }

    if (zero_members.empty()) continue;

    std::vector<double> flat_pts;
    for (size_t mi : zero_members) {
      if (mi >= runs.size()) continue;
      for (uint32_t w : runs[mi]) {
        if (w == kMapStop) throw ConvertError("SheetMeshRows: unexpected map stop word");
        const int k = static_cast<int>(w >> 24);
        const uint32_t byte_off = w & 0xFFFFFEu;
        auto it = cache.find(k);
        if (it == cache.end()) {
          uint32_t st = 0;
          auto P = DeclPositions(m, static_cast<int>(s.obj), k, H, &st);
          it = cache.emplace(k, std::make_pair(std::move(P), st)).first;
        }
        const auto& [P, st] = it->second;
        if (st == 0 || (byte_off % st) != 0u || (byte_off / st) >= P.size())
          throw ConvertError("SheetMeshRows: map word is not a vertex of decl");
        const Vec3& pt = P[byte_off / st];
        flat_pts.push_back(pt[0]);
        flat_pts.push_back(pt[1]);
        flat_pts.push_back(pt[2]);
      }
    }
    if (flat_pts.empty()) continue;
    double mean3[3] = {0.0, 0.0, 0.0};
    num::NpMeanAxis0(flat_pts, 3, std::span<double>(mean3, 3));
    rows[r0][c] = Vec3{mean3[0], mean3[1], mean3[2]};
  }
  return rows;
}

std::vector<std::vector<Vec3>> SheetBindPoints(const core::Model& m, const Kind2Sheet& s) {
  if (s.ring != 0) throw ConvertError("SheetBindPoints: open ring not supported (closed rings only)");
  if (s.cols == 0) throw ConvertError("SheetBindPoints: sheet has 0 columns");
  if (s.anchor.size() != s.cols) throw ConvertError("SheetBindPoints: missing or mismatched anchor list");
  if (!s.segment.empty() && s.segment.size() != s.cols) throw ConvertError("SheetBindPoints: segment size != cols");
  if (!s.lateral.empty() && s.lateral.size() != s.segs) throw ConvertError("SheetBindPoints: lateral size != segs");
  if (!s.angle.empty() && s.angle.size() != s.cols) throw ConvertError("SheetBindPoints: angle size != cols");

  const auto cm = core::ChannelMapOf(m);
  if (!cm.out.Contains(0x9000 + static_cast<int64_t>(s.bone)))
    throw ConvertError("SheetBindPoints: sheet bone has no channel in model");

  const size_t cols = s.cols;
  const size_t segs = s.segs;
  const double length = s.coeff[0];
  const double gravity = s.coeff[1];
  const double retention = s.coeff[3];
  const double radial = s.coeff[4];
  const double axial = s.coeff[5];
  const double decay = s.coeff[6];
  const double align = s.coeff[7];

  std::vector<double> seglen(cols, length);
  if (!s.segment.empty()) {
    for (size_t c = 0; c < cols; ++c) seglen[c] = (s.segment[c] == 99.0) ? length : s.segment[c];
  }
  std::vector<double> lateral(segs, length);
  if (!s.lateral.empty()) lateral = s.lateral;

  std::vector<Vec3> bias(cols);
  for (size_t c = 0; c < cols; ++c) {
    int64_t a = !s.angle.empty() ? static_cast<int64_t>(s.angle[c]) : -1;
    if (a == -1) {
      const Vec3& p = s.anchor[c];
      const double y_arg = (s.axis == 0) ? p[1] : ((s.axis == 1) ? p[2] : p[1]);
      const double x_arg = (s.axis == 0) ? p[2] : ((s.axis == 1) ? p[0] : p[0]);
      const double raw_ang = num::Atan2(y_arg, x_arg) * 65536.0 / kTau;
      if (!std::isfinite(raw_ang)) throw ConvertError("SheetBindPoints: non-finite anchor angle");
      a = static_cast<int64_t>(std::trunc(raw_ang));
    } else if (s.axis != 0) {
      a += 0x4000;
    }
    const double ang = static_cast<double>(a) * kTau / 65536.0;
    const double sn = num::Sin(ang) * radial;
    const double cs = num::Cos(ang) * radial;
    if (s.axis == 0) {
      bias[c] = Vec3{-axial, sn, cs};
    } else if (s.axis == 1) {
      bias[c] = Vec3{cs, -axial, sn};
    } else {
      bias[c] = Vec3{cs, sn, -axial};
    }
  }

  double vel = -gravity * 0.5;
  if (0.0 <= retention && retention < 1.0) vel = vel / (1.0 - retention);

  std::vector<Vec3> anchors = s.anchor;
  std::vector<std::vector<Vec3>> nodes(segs + 1, std::vector<Vec3>(cols));
  std::vector<Vec3> prev;
  bool has_prev = false;

  for (size_t r = 0; r < segs; ++r) {
    std::vector<Vec3> dirs(cols);
    for (size_t c = 0; c < cols; ++c) {
      Vec3 v{bias[c][0], bias[c][1] + vel, bias[c][2]};
      const Vec3& prior = has_prev ? prev[c] : bias[c];
      for (int k = 0; k < 3; ++k) v[k] = (prior[k] - v[k]) * align + v[k];
      const double nv = Norm1D(v);
      if (nv == 0.0 || !std::isfinite(nv)) throw ConvertError("SheetBindPoints: degenerate direction vector");
      for (int k = 0; k < 3; ++k) v[k] = (v[k] / nv) * seglen[c];
      for (int k = 0; k < 3; ++k) bias[c][k] = bias[c][k] * decay;
      dirs[c] = v;
    }

    for (size_t c = 0; c < cols; ++c) {
      const size_t a_idx = (c == 0) ? (cols - 1) : (c - 1);
      const size_t b_idx = c;
      const Vec3 A = Add(anchors[a_idx], dirs[a_idx]);
      const Vec3 B = Add(anchors[b_idx], dirs[b_idx]);
      const Vec3 dl = Sub(B, A);
      const double mag = Norm1D(dl);
      const double L = lateral[r];
      if ((s.flags & 16u) != 0u || mag > L) {
        if (mag == 0.0 || !std::isfinite(mag)) throw ConvertError("SheetBindPoints: degenerate lateral span");
        const double f = ((mag - L) * 0.5) / mag;
        for (int k = 0; k < 3; ++k) {
          dirs[b_idx][k] = dirs[b_idx][k] - dl[k] * f;
          dirs[a_idx][k] = dirs[a_idx][k] + dl[k] * f;
        }
      }
    }

    for (size_t c = 0; c < cols; ++c) {
      nodes[r][c] = anchors[c];
      anchors[c] = Add(anchors[c], dirs[c]);
    }
    prev = std::move(dirs);
    has_prev = true;
  }

  for (size_t c = 0; c < cols; ++c) nodes[segs][c] = anchors[c];
  return nodes;
}

namespace {
DerivedGeometry DeriveGrid(const std::vector<std::vector<Vec3>>& rows, bool closed) {
  if (rows.size() < 2 || rows[0].size() < 2)
    throw ConvertError("DeriveClosed: rows must have n_rows >= 2 and cols >= 2");
  const size_t n = rows.size();
  const size_t cols = rows[0].size();
  for (size_t r = 1; r < n; ++r) {
    if (rows[r].size() != cols) throw ConvertError("DeriveClosed: jagged rows");
  }

  DerivedGeometry out;
  out.segment.assign(cols, kNaN());
  for (size_t c = 0; c < cols; ++c) {
    num::PySum s;
    size_t cnt = 0;
    for (size_t r = 0; r + 1 < n; ++r) {
      if (IsPresent(rows[r][c]) && IsPresent(rows[r + 1][c])) {
        s.Add(Norm1D(Sub(rows[r + 1][c], rows[r][c])));
        ++cnt;
      }
    }
    if (cnt > 0) out.segment[c] = s.Result() / static_cast<double>(cnt);
  }

  std::vector<std::pair<size_t, size_t>> pairs;
  pairs.reserve(cols);
  for (size_t c = 0; c + 1 < cols; ++c) pairs.emplace_back(c, c + 1);
  if (closed && cols > 2) pairs.emplace_back(cols - 1, 0);

  out.lateral.assign(n, kNaN());
  for (size_t r = 0; r < n; ++r) {
    bool any = false;
    double mx = 0.0;
    for (const auto& [a, b] : pairs) {
      if (IsPresent(rows[r][a]) && IsPresent(rows[r][b])) {
        const double d = Norm1D(Sub(rows[r][b], rows[r][a]));
        if (!any || d > mx) {
          mx = d;
          any = true;
        }
      }
    }
    if (any) out.lateral[r] = mx;
  }

  out.anchor.assign(cols, Vec3{kNaN(), kNaN(), kNaN()});
  for (size_t c = 0; c < cols; ++c) {
    if (IsPresent(rows[0][c]) && IsPresent(rows[1][c]) && !std::isnan(out.segment[c])) {
      const Vec3 v = Sub(rows[0][c], rows[1][c]);
      const double L = Norm1D(v);
      if (L > 0.0) {
        for (int k = 0; k < 3; ++k) out.anchor[c][k] = rows[0][c][k] + (out.segment[c] * v[k]) / L;
      }
    }
  }
  return out;
}
}  // namespace

DerivedGeometry DeriveClosed(const std::vector<std::vector<Vec3>>& rows) { return DeriveGrid(rows, true); }

DerivedGeometry DeriveOpen(const std::vector<std::vector<Vec3>>& rows) { return DeriveGrid(rows, false); }

std::vector<Vec3> EdgePoints(const std::vector<std::vector<Vec3>>& rows, const std::vector<Vec3>& anchor) {
  if (rows.empty() || rows[0].empty()) throw ConvertError("EdgePoints: empty rows");
  const size_t n = rows.size();
  const size_t cols = rows[0].size();
  for (size_t r = 1; r < n; ++r) {
    if (rows[r].size() != cols) throw ConvertError("EdgePoints: jagged rows");
  }
  if (anchor.size() != cols) throw ConvertError("EdgePoints: anchor size != cols");

  const std::vector<double> t = num::NpLinspace(0.0, 1.0, 9);
  std::vector<Vec3> out;
  out.reserve(n * cols * 9 * 2);

  for (size_t r = 0; r < n; ++r) {
    for (size_t c = 0; c < cols; ++c) {
      const Vec3& a = rows[r][c];
      const Vec3& b = rows[r][(c + 1) % cols];
      for (double ti : t) {
        const Vec3 p{a[0] + ti * (b[0] - a[0]), a[1] + ti * (b[1] - a[1]), a[2] + ti * (b[2] - a[2])};
        if (IsPresent(p)) out.push_back(p);
      }
    }
  }
  for (size_t c = 0; c < cols; ++c) {
    Vec3 top = anchor[c];
    for (size_t r = 0; r < n; ++r) {
      const Vec3& bot = rows[r][c];
      for (double ti : t) {
        const Vec3 p{top[0] + ti * (bot[0] - top[0]), top[1] + ti * (bot[1] - top[1]),
                     top[2] + ti * (bot[2] - top[2])};
        if (IsPresent(p)) out.push_back(p);
      }
      top = bot;
    }
  }
  return out;
}

double ShapeSd(uint8_t kind, const std::array<double, 6>& v, const Vec3& L) {
  if (kind == 4) {
    const Vec3 q{L[0] - v[0], L[1] - v[1], L[2] - v[2]};
    const Vec3 qr{q[0] / v[3], q[1] / v[4], q[2] / v[5]};
    const Vec3 qr2{q[0] / (v[3] * v[3]), q[1] / (v[4] * v[4]), q[2] / (v[5] * v[5])};
    const double k0 = NormRow3(qr);
    const double k1 = NormRow3(qr2);
    const double denom = std::isnan(k1) ? k1 : (k1 > 1e-12 ? k1 : 1e-12);
    return k0 * (k0 - 1.0) / denom;
  }
  double d = 0.0;
  double ax = 0.0;
  double lo = 0.0;
  double hi = 0.0;
  double r = 0.0;
  if (kind == 2) {
    const int a = (v[0] >= 0.0 && v[0] < 2.0) ? static_cast<int>(std::trunc(v[0])) : 2;
    const int c0 = (a == 0) ? 2 : 0;
    const int c1 = (a == 0) ? 1 : ((a == 1) ? 2 : 1);
    d = num::Hypot2(L[c0] - v[1], L[c1] - v[2]);
    ax = L[a];
    lo = v[4];
    hi = v[5];
    r = v[3];
  } else if (kind == 7) {
    d = num::Hypot2(L[0] - v[0], L[1] - v[1]);
    ax = L[2];
    lo = v[4];
    hi = v[5];
    r = (ax < lo) ? v[2] : ((ax > hi) ? v[3] : (v[2] + (v[3] - v[2]) * (ax - lo) / (hi - lo)));
  } else {
    throw ConvertError("ShapeSd: unsupported shape kind (supported: 2, 4, 7)");
  }
  const double e = (ax > hi) ? (ax - hi) : ((ax < lo) ? (ax - lo) : 0.0);
  return num::Hypot2(d, e) - r;
}

double PointStandoff(std::span<const Shape> shapes, const std::map<int, BoneFrame>& frames, const Vec3& p) {
  if (shapes.empty()) throw ConvertError("PointStandoff: empty shapes");
  double best = 0.0;
  for (size_t i = 0; i < shapes.size(); ++i) {
    const auto& sh = shapes[i];
    const auto it = frames.find(static_cast<int>(sh.bone));
    if (it == frames.end()) throw ConvertError("PointStandoff: missing bone frame");
    const Vec3 local = TransformToLocal(Sub(p, it->second.origin), it->second.rot);
    const double sd = ShapeSd(sh.kind, sh.params, local);
    if (i == 0) {
      best = sd;
    } else if (std::isnan(best) || std::isnan(sd)) {
      best = kNaN();
    } else if (sd < best) {
      best = sd;
    }
  }
  return best;
}

int SectorIndex(double az_deg) {
  static constexpr std::array<std::pair<double, double>, 8> kSectors = {{
      {-25.0, 25.0},
      {25.0, 65.0},
      {65.0, 115.0},
      {115.0, 155.0},
      {155.0, 205.0},
      {-155.0, -115.0},
      {-115.0, -65.0},
      {-65.0, -25.0},
  }};
  int out = -1;
  for (int i = 0; i < 8; ++i) {
    const double lo = kSectors[static_cast<size_t>(i)].first;
    const double hi = kSectors[static_cast<size_t>(i)].second;
    if ((az_deg >= lo && az_deg < hi) || (az_deg + 360.0 >= lo && az_deg + 360.0 < hi)) out = i;
  }
  return out;
}

std::vector<std::array<double, 8>> StandoffTable(std::span<const Shape> shapes,
                                                 const std::vector<std::vector<Vec3>>& rows,
                                                 const std::map<int, BoneFrame>& frames) {
  std::vector<std::array<double, 8>> T(rows.size());
  for (size_t r = 0; r < rows.size(); ++r) {
    T[r].fill(kNaN());
    std::array<std::vector<double>, 8> buckets;
    for (const auto& p : rows[r]) {
      if (!IsPresent(p)) continue;
      const double sd = PointStandoff(shapes, frames, p);
      const int sec = SectorIndex(num::NpDegrees(num::Atan2(p[0], p[2])));
      if (sec >= 0 && sec < 8) buckets[static_cast<size_t>(sec)].push_back(sd);
    }
    for (size_t i = 0; i < 8; ++i) {
      if (!buckets[i].empty()) T[r][i] = num::NpMedian1D(std::move(buckets[i]));
    }
  }
  return T;
}

double MirrorMargin(const Shape& a, const Shape& b) {
  const double m0 = 0.002 - std::fabs(a.params[3] - b.params[3]);
  const double m1 = 0.003 - std::fabs(a.params[1] + b.params[1]);
  const double m2 = 0.003 - std::fabs(a.params[2] - b.params[2]);
  return std::min({m0, m1, m2});
}

std::vector<double> CapsuleClearanceAll(const std::array<double, 6>& params, std::span<const Vec3> local_pts) {
  std::vector<double> out;
  for (const auto& p : local_pts) {
    if (p[1] >= params[4] && p[1] <= params[5]) {
      out.push_back(params[3] - num::Hypot2(p[0] - params[1], p[2] - params[2]));
    }
  }
  return out;
}

double CapsuleClearance(const std::array<double, 6>& params, std::span<const Vec3> local_pts) {
  bool any = false;
  double mn = kNaN();
  for (const auto& p : local_pts) {
    if (p[1] >= params[4] && p[1] <= params[5]) {
      const double c = params[3] - num::Hypot2(p[0] - params[1], p[2] - params[2]);
      if (!any) {
        mn = c;
        any = true;
      } else if (std::isnan(mn) || std::isnan(c)) {
        mn = kNaN();
      } else if (c < mn) {
        mn = c;
      }
    }
  }
  return mn;
}

std::vector<double> RayHits(std::span<const Vec3> pts, std::span<const std::array<Vec3, 3>> tris) {
  std::vector<double> out(pts.size(), kNaN());
  if (tris.empty()) return out;

  for (size_t pi = 0; pi < pts.size(); ++pi) {
    const Vec3& p = pts[pi];
    const double r = num::Hypot2(p[0], p[2]);
    if (r == 0.0 || std::isnan(r)) continue;

    const Vec3 d{p[0] / r, 0.0, p[2] / r};
    const Vec3 o{0.0, p[1], 0.0};

    bool any_hit = false;
    double best = 0.0;
    for (const auto& tri : tris) {
      const Vec3& A = tri[0];
      const Vec3 e1 = Sub(tri[1], A);
      const Vec3 e2 = Sub(tri[2], A);
      const Vec3 h = Cross(d, e2);
      const double ah_terms[3] = {e1[0] * h[0], e1[1] * h[1], e1[2] * h[2]};
      const double a = num::NpSumLastAxis(std::span<const double>(ah_terms, 3));
      if (!(std::fabs(a) > 1e-15)) continue;
      const double f = 1.0 / a;
      const Vec3 s = Sub(o, A);
      const double sh_terms[3] = {s[0] * h[0], s[1] * h[1], s[2] * h[2]};
      const double u = f * num::NpSumLastAxis(std::span<const double>(sh_terms, 3));
      const Vec3 q = Cross(s, e1);
      const double v = f * num::NpDotFused(q.data(), d.data(), 3);
      const double eq_terms[3] = {e2[0] * q[0], e2[1] * q[1], e2[2] * q[2]};
      const double t = f * num::NpSumLastAxis(std::span<const double>(eq_terms, 3));
      if (u >= 0.0 && v >= 0.0 && (u + v) <= 1.0 && t > 0.0) {
        if (!any_hit || t > best) {
          best = t;
          any_hit = true;
        }
      }
    }
    if (any_hit) out[pi] = best;
  }
  return out;
}

NmResult NelderMead(const std::function<double(std::span<const double>)>& fn, std::span<const double> x0,
                    std::span<const double> step, int max_iters, double ftol) {
  const size_t n = x0.size();
  if (n == 0 || step.size() != n) throw ConvertError("NelderMead: empty x0 or step size mismatch");

  const double a = 1.0;
  const double g = 1.0 + 2.0 / static_cast<double>(n);
  const double rho = 0.75 - 1.0 / static_cast<double>(2 * n);
  const double sig = 1.0 - 1.0 / static_cast<double>(n);

  std::vector<std::vector<double>> X(n + 1, std::vector<double>(x0.begin(), x0.end()));
  for (size_t i = 0; i < n; ++i) X[i + 1][i] += step[i];

  std::vector<double> Fv(n + 1);
  for (size_t i = 0; i <= n; ++i) Fv[i] = fn(X[i]);
  int ev = static_cast<int>(n) + 1;

  std::vector<size_t> order(n + 1);
  std::vector<KvPair> sort_fin;
  std::vector<size_t> sort_nans;
  sort_fin.reserve(n + 1);
  std::vector<std::vector<double>> X_sorted(n + 1);
  std::vector<double> F_sorted(n + 1);
  std::vector<double> flat_c(n * n);
  std::vector<double> c(n);
  std::vector<double> xr(n);
  std::vector<double> xe(n);
  std::vector<double> xc(n);

  for (int iter = 0; iter < max_iters; ++iter) {
    ArgsortSimdBitonic(Fv, order, sort_fin, sort_nans);
    for (size_t i = 0; i <= n; ++i) {
      const size_t idx = order[i];
      X_sorted[i] = std::move(X[idx]);
      F_sorted[i] = Fv[idx];
    }
    X.swap(X_sorted);
    Fv.swap(F_sorted);

    if (std::fabs(Fv[n] - Fv[0]) <= ftol) break;

    for (size_t i = 0; i < n; ++i) {
      std::copy(X[i].begin(), X[i].end(), flat_c.begin() + static_cast<std::ptrdiff_t>(i * n));
    }
    num::NpMeanAxis0(flat_c, n, c);

    for (size_t j = 0; j < n; ++j) xr[j] = c[j] + a * (c[j] - X[n][j]);
    const double fr = fn(xr);
    ++ev;

    if (fr < Fv[0]) {
      for (size_t j = 0; j < n; ++j) xe[j] = c[j] + g * (xr[j] - c[j]);
      const double fe = fn(xe);
      ++ev;
      if (fe < fr) {
        X[n] = xe;
        Fv[n] = fe;
      } else {
        X[n] = xr;
        Fv[n] = fr;
      }
    } else if (fr < Fv[n - 1]) {
      X[n] = xr;
      Fv[n] = fr;
    } else {
      const auto& ref_pt = (fr < Fv[n]) ? xr : X[n];
      for (size_t j = 0; j < n; ++j) xc[j] = c[j] + rho * (ref_pt[j] - c[j]);
      const double fc = fn(xc);
      ++ev;
      const double mval = (Fv[n] < fr) ? Fv[n] : fr;  // Python min(fr, Fv[-1])
      if (fc < mval) {
        X[n] = xc;
        Fv[n] = fc;
      } else {
        for (size_t i = 1; i <= n; ++i) {
          for (size_t j = 0; j < n; ++j) X[i][j] = X[0][j] + sig * (X[i][j] - X[0][j]);
          Fv[i] = fn(X[i]);
        }
        ev += static_cast<int>(n);
      }
    }
  }

  size_t best = 0;
  for (size_t i = 0; i <= n; ++i) {
    if (std::isnan(Fv[i])) {
      best = i;
      break;
    }
    if (Fv[i] < Fv[best]) best = i;
  }
  return NmResult{std::move(X[best]), Fv[best], ev};
}

RgbImage DecodeXenosDxt1(std::span<const uint8_t> tpr_bytes, int tex_index) {
  const tpr::Xpr x = tpr::Xpr::Parse(tpr_bytes);
  const auto tx2d = x.OfType(tpr::MakeFourcc("TX2D"));
  if (tex_index < 0 || static_cast<size_t>(tex_index) >= tx2d.size())
    throw ConvertError("DecodeXenosDxt1: tex_index out of range");
  if ((tpr::TexFc(x.res[tx2d[static_cast<size_t>(tex_index)]].blob)[1] & 0x3Fu) != 18u)
    throw ConvertError("DecodeXenosDxt1: texture format is not Xenos DXT1 (18)");
  return DecodeXenosRgb(x, tex_index);
}

RgbImage DecodeXenosRgb(const tpr::Xpr& x, int tex_index) {
  const auto tx2d = x.OfType(tpr::MakeFourcc("TX2D"));
  if (tex_index < 0 || static_cast<size_t>(tex_index) >= tx2d.size())
    throw ConvertError("DecodeXenosRgb: tex_index out of range");

  const auto& desc = x.res[tx2d[static_cast<size_t>(tex_index)]].blob;
  const auto fc = tpr::TexFc(desc);
  const uint32_t fmt = fc[1] & 0x3Fu;
  const int W = static_cast<int>((fc[2] & 0x1FFFu) + 1u);
  const int H = static_cast<int>(((fc[2] >> 13) & 0x1FFFu) + 1u);
  if (fmt == 6u) {  // 8_8_8_8, tiled, 8-in-32 endian (the only layout the suits use); fc[3] picks each channel's byte
    if ((fc[0] >> 31) == 0u || ((fc[1] >> 6) & 3u) != 2u)
      throw ConvertError("DecodeXenosRgb: 8_8_8_8 texture is not tiled 8-in-32");
    const uint64_t at = tpr::TexAddrs(desc).first;
    RgbImage img;
    img.w = W;
    img.h = H;
    img.rgb.assign(static_cast<size_t>(W) * static_cast<size_t>(H) * 3u, 0);
    for (uint32_t py = 0; py < static_cast<uint32_t>(H); ++py)
      for (uint32_t px = 0; px < static_cast<uint32_t>(W); ++px) {
        const uint64_t o = at + uint64_t(XenosTiledBlock(px, py, static_cast<uint32_t>(W), 2u)) * 4u;
        if (o > x.data.size() || x.data.size() - o < 4u)
          throw ConvertError("DecodeXenosRgb: texel reads past data section");
        for (uint32_t ch = 0; ch < 3u; ++ch) {
          const uint32_t sel = (fc[3] >> (1u + 3u * ch)) & 7u;
          const uint8_t v = sel <= 3u ? x.data[static_cast<size_t>(o) + (3u - sel)] : (sel == 5u ? 255u : 0u);
          img.rgb[(size_t(py) * static_cast<size_t>(W) + px) * 3u + ch] = v;
        }
      }
    return img;
  }
  if (fmt != 18u && fmt != 19u && fmt != 20u)
    throw ConvertError("DecodeXenosRgb: texture format is not DXT1, DXT2/3, DXT4/5 or 8_8_8_8");
  const bool dxt1 = fmt == 18u;
  const uint32_t block = dxt1 ? 8u : 16u;  // DXT3/5: 8 alpha bytes, then a colour block that is always four-colour
  if (W <= 0 || H <= 0 || (W % 4) != 0 || (H % 4) != 0)
    throw ConvertError("DecodeXenosDxt1: dimensions not positive multiples of 4");

  const auto [base, mip] = tpr::TexAddrs(desc);
  (void)mip;
  if (base > x.data.size()) throw ConvertError("DecodeXenosDxt1: texture base OOB");

  const uint32_t bw = static_cast<uint32_t>(W / 4);
  const uint32_t bh = static_cast<uint32_t>(H / 4);
  if (static_cast<uint64_t>(x.data.size() - base) < static_cast<uint64_t>(bw) * static_cast<uint64_t>(bh) * block)
    throw ConvertError("DecodeXenosDxt1: texture data truncated for dimensions");

  RgbImage img;
  img.w = W;
  img.h = H;
  img.rgb.assign(static_cast<size_t>(W) * static_cast<size_t>(H) * 3u, 0);

  for (uint32_t by = 0; by < bh; ++by) {
    for (uint32_t bx = 0; bx < bw; ++bx) {
      const uint64_t o =
          uint64_t(base) + uint64_t(XenosTiledBlock(bx, by, bw, dxt1 ? 3u : 4u)) * block + (block - 8u);
      if (o > x.data.size() || x.data.size() - o < 8u)
        throw ConvertError("DecodeXenosDxt1: tiled block reads past data section");
      uint8_t b[8];
      for (int i = 0; i < 8; ++i) b[i] = x.data[static_cast<size_t>(o) + static_cast<size_t>(i ^ 1)];

      const uint16_t c0 = static_cast<uint16_t>(uint32_t(b[0]) | (uint32_t(b[1]) << 8));
      const uint16_t c1 = static_cast<uint16_t>(uint32_t(b[2]) | (uint32_t(b[3]) << 8));
      const uint32_t bits =
          uint32_t(b[4]) | (uint32_t(b[5]) << 8) | (uint32_t(b[6]) << 16) | (uint32_t(b[7]) << 24);

      const auto p0 = Unpack565(c0);
      const auto p1 = Unpack565(c1);
      std::array<std::array<uint8_t, 3>, 4> pal{};
      for (int c = 0; c < 3; ++c) {
        pal[0][c] = static_cast<uint8_t>(p0[c]);
        pal[1][c] = static_cast<uint8_t>(p1[c]);
      }
      if (c0 > c1 || !dxt1) {
        for (int c = 0; c < 3; ++c) {
          pal[2][c] = static_cast<uint8_t>((2.0 * p0[c] + p1[c]) / 3.0);
          pal[3][c] = static_cast<uint8_t>((p0[c] + 2.0 * p1[c]) / 3.0);
        }
      } else {
        for (int c = 0; c < 3; ++c) {
          pal[2][c] = static_cast<uint8_t>((p0[c] + p1[c]) / 2.0);
          pal[3][c] = 0;
        }
      }

      for (uint32_t k = 0; k < 16u; ++k) {
        const uint32_t idx = (bits >> (2u * k)) & 3u;
        const size_t px = size_t(bx) * 4u + (k % 4u);
        const size_t py = size_t(by) * 4u + (k / 4u);
        const size_t dst = (py * static_cast<size_t>(W) + px) * 3u;
        img.rgb[dst + 0] = pal[idx][0];
        img.rgb[dst + 1] = pal[idx][1];
        img.rgb[dst + 2] = pal[idx][2];
      }
    }
  }
  return img;
}

namespace {

using Rgb = std::array<int, 3>;
using Ends = std::array<int, 6>;  // two 565 colours: r0 g0 b0 r1 g1 b1

struct Dxt1Block {
  uint16_t c0 = 0, c1 = 0;
  uint32_t bits = 0;
  int64_t err = 0;
};

// The best indices for two 565 end colours, with the larger one first (the four-colour form; equal ends use index 0 only).
Dxt1Block FitDxt1(const std::array<Rgb, 16>& px, const Ends& e) {
  uint16_t c0 = static_cast<uint16_t>((e[0] << 11) | (e[1] << 5) | e[2]);
  uint16_t c1 = static_cast<uint16_t>((e[3] << 11) | (e[4] << 5) | e[5]);
  if (c0 < c1) std::swap(c0, c1);
  std::array<Rgb, 4> pal{};
  const auto wide = [](uint16_t c) {
    const int r = c >> 11, g = (c >> 5) & 63, b = c & 31;
    return Rgb{(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)};
  };
  pal[0] = wide(c0);
  pal[1] = wide(c1);
  for (int ch = 0; ch < 3; ++ch) {
    pal[2][ch] = (2 * pal[0][ch] + pal[1][ch]) / 3;
    pal[3][ch] = (pal[0][ch] + 2 * pal[1][ch]) / 3;
  }
  Dxt1Block out{c0, c1, 0, 0};
  const uint32_t n = c0 == c1 ? 1u : 4u;
  for (uint32_t k = 0; k < 16u; ++k) {
    int64_t best = 0;
    uint32_t at = 0;
    for (uint32_t i = 0; i < n; ++i) {
      int64_t d = 0;
      for (int ch = 0; ch < 3; ++ch) d += int64_t(px[k][ch] - pal[i][ch]) * (px[k][ch] - pal[i][ch]);
      if (i == 0 || d < best) {
        best = d;
        at = i;
      }
    }
    out.err += best;
    out.bits |= at << (2u * k);
  }
  return out;
}

// One 4 x 4 block: from the two texels farthest apart and from the corners of the block's colour box, step one end colour
// by one 565 unit at a time while that lowers the squared error; the better of the two ends wins (a tie keeps the first).
Dxt1Block EncodeDxt1Block(const std::array<Rgb, 16>& px) {
  static constexpr int kTop[3] = {31, 63, 31};
  size_t a = 0, b = 0;
  int span = -1;
  Rgb lo = px[0], hi = px[0];
  for (size_t i = 0; i < 16; ++i) {
    for (int ch = 0; ch < 3; ++ch) {
      lo[ch] = std::min(lo[ch], px[i][ch]);
      hi[ch] = std::max(hi[ch], px[i][ch]);
    }
    for (size_t j = i; j < 16; ++j) {
      int d = 0;
      for (int ch = 0; ch < 3; ++ch) d += (px[i][ch] - px[j][ch]) * (px[i][ch] - px[j][ch]);
      if (d > span) {
        span = d;
        a = i;
        b = j;
      }
    }
  }
  Dxt1Block best;
  bool have = false;
  for (int start = 0; start < 2; ++start) {
    const Rgb& p = start == 0 ? px[a] : hi;
    const Rgb& q = start == 0 ? px[b] : lo;
    Ends e{};
    for (int ch = 0; ch < 3; ++ch) {
      e[ch] = (p[ch] * kTop[ch] + 127) / 255;
      e[ch + 3] = (q[ch] * kTop[ch] + 127) / 255;
    }
    Dxt1Block now = FitDxt1(px, e);
    for (int round = 0; round < 64 && now.err > 0; ++round) {
      Ends next = e;
      Dxt1Block step = now;
      for (int i = 0; i < 6; ++i)
        for (int d = -1; d <= 1; d += 2) {
          Ends t = e;
          t[i] += d;
          if (t[i] < 0 || t[i] > kTop[i % 3]) continue;
          const Dxt1Block f = FitDxt1(px, t);
          if (f.err < step.err) {
            step = f;
            next = t;
          }
        }
      if (step.err >= now.err) break;
      now = step;
      e = next;
    }
    if (!have || now.err < best.err) best = now;
    have = true;
  }
  return best;
}

}  // namespace

void PackLargeRgba(std::vector<core::TexSpan>& textures) {
  for (core::TexSpan& t : textures) {
    const auto fc = tpr::TexFc(t.desc);
    const uint32_t w = (fc[2] & 0x1FFFu) + 1u, h = ((fc[2] >> 13) & 0x1FFFu) + 1u;
    if ((fc[1] & 0x3Fu) != 6u || uint64_t(w) * h < (uint64_t(1) << 20)) continue;
    // tiled, 8-in-32 endian, the A R G B byte order of DOAX2's files, one level, whole 32 x 32 tiles
    if ((fc[0] >> 31) == 0u || (fc[1] & 0xFFFu) != 0x086u || fc[3] != 0xC14u || t.mip != 0u || w % 128u != 0u || h % 128u != 0u)
      throw ConvertError("PackLargeRgba: a texture layout the suits do not use");
    if (t.span.size() < size_t(w) * h * 4u) throw ConvertError("PackLargeRgba: texture data truncated for dimensions");
    const uint32_t bw = w / 4u, bh = h / 4u;
    std::vector<uint8_t> out(size_t(bw) * bh * 8u, 0);
    for (uint32_t by = 0; by < bh; ++by)
      for (uint32_t bx = 0; bx < bw; ++bx) {
        std::array<Rgb, 16> px{};
        for (uint32_t k = 0; k < 16u; ++k) {
          const size_t o = size_t(XenosTiledBlock(bx * 4u + (k & 3u), by * 4u + (k >> 2), w, 2u)) * 4u;
          if (t.span[o] != 255u) throw ConvertError("PackLargeRgba: a see-through texel");
          for (size_t ch = 0; ch < 3; ++ch) px[k][ch] = t.span[o + 1u + ch];
        }
        const Dxt1Block b = EncodeDxt1Block(px);
        const uint8_t le[8] = {uint8_t(b.c0), uint8_t(b.c0 >> 8), uint8_t(b.c1), uint8_t(b.c1 >> 8),
                               uint8_t(b.bits), uint8_t(b.bits >> 8), uint8_t(b.bits >> 16), uint8_t(b.bits >> 24)};
        const size_t o = size_t(XenosTiledBlock(bx, by, bw, 3u)) * 8u;
        for (size_t i = 0; i < 8; ++i) out[o + (i ^ 1u)] = le[i];
      }
    // DXT1, 8-in-16 endian, its own channel order; the base is BuildTpr's to write
    const size_t at = t.desc.size() - 24u;
    const auto put = [&](size_t word, uint32_t v) {
      for (size_t i = 0; i < 4; ++i) t.desc[at + 4u * word + i] = uint8_t(v >> (24u - 8u * i));
    };
    put(1, (fc[1] & 0xFFFFF000u) | 0x052u);
    put(3, 0xD10u);
    t.span = std::move(out);
  }
}

std::array<uint8_t, 3> SampleNearestTexel(const RgbImage& img, double u, double v) {
  if (img.w <= 0 || img.h <= 0 || img.rgb.size() != static_cast<size_t>(img.w) * static_cast<size_t>(img.h) * 3u)
    throw ConvertError("SampleNearestTexel: invalid image dimensions");
  const double uu = num::PyFloorMod(u, 1.0);
  const double vv = num::PyFloorMod(v, 1.0);
  if (std::isnan(uu) || std::isnan(vv)) throw ConvertError("SampleNearestTexel: non-finite UV");
  const int ix = std::clamp(static_cast<int>(uu * static_cast<double>(img.w)), 0, img.w - 1);
  const int iy = std::clamp(static_cast<int>(vv * static_cast<double>(img.h)), 0, img.h - 1);
  const size_t off = (static_cast<size_t>(iy) * static_cast<size_t>(img.w) + static_cast<size_t>(ix)) * 3u;
  return {img.rgb[off + 0], img.rgb[off + 1], img.rgb[off + 2]};
}

std::set<int64_t> CopyObjects(std::span<const uint8_t> cat) {
  const auto dir = tpr::CatDir(cat);
  std::optional<uint32_t> t2_off;
  for (const auto& [typ, val] : dir) {
    if (typ == 2) t2_off = val;
  }
  if (!t2_off) throw ConvertError("CopyObjects: missing type-2 directory entry");
  const auto [groups, end_off] = tpr::ParseT2(cat, *t2_off);
  (void)end_off;
  std::set<int64_t> out;
  for (const auto& g : groups) {
    if (g.kind == tpr::T2Group::Kind::kMarker && (g.value == 2 || g.value == 4)) {
      for (const auto& [code, oid] : g.items) {
        (void)code;
        out.insert(static_cast<int64_t>(oid));
      }
    }
  }
  return out;
}

G1ClothData ReadG1Cloth(std::span<const uint8_t> cat) {
  if (cat.size() < 0x18) throw ConvertError("ReadG1Cloth: .cat truncated");
  const be::Reader rd(cat);
  const uint32_t mc = rd.U32(0x14);
  if (mc == 0 || mc > cat.size() || cat.size() - mc < 0x20)
    throw ConvertError("ReadG1Cloth: missing or OOB MULTI_CLOTH chunk");
  static constexpr char kMcMagic[12] = {'M', 'U', 'L', 'T', 'I', '_', 'C', 'L', 'O', 'T', 'H', '\0'};
  if (std::memcmp(cat.data() + mc, kMcMagic, 12) != 0) throw ConvertError("ReadG1Cloth: bad MULTI_CLOTH magic");

  const uint32_t count = rd.U32(static_cast<int64_t>(uint64_t(mc) + 0x18));
  if (count < 1u) throw ConvertError("ReadG1Cloth: MULTI_CLOTH has 0 entries");
  const uint32_t table_rel = rd.U32(static_cast<int64_t>(uint64_t(mc) + 0x1C));
  const uint64_t table_at = uint64_t(mc) + uint64_t(table_rel);
  if (table_at > cat.size() || cat.size() - table_at < 4) throw ConvertError("ReadG1Cloth: MULTI_CLOTH table OOB");

  const uint32_t c_rel = rd.U32(static_cast<int64_t>(table_at));
  if (c_rel == 0) throw ConvertError("ReadG1Cloth: MULTI_CLOTH entry 0 is null");
  const uint64_t c = uint64_t(mc) + uint64_t(c_rel);
  if (c > cat.size() || cat.size() - c < 0x38) throw ConvertError("ReadG1Cloth: CLOTH_DATA OOB");
  static constexpr char kCdMagic[10] = {'C', 'L', 'O', 'T', 'H', '_', 'D', 'A', 'T', 'A'};
  if (std::memcmp(cat.data() + c, kCdMagic, 10) != 0) throw ConvertError("ReadG1Cloth: bad CLOTH_DATA magic");

  const uint64_t gd = c + uint64_t(rd.U32(static_cast<int64_t>(c + 0x24)));
  if (gd > cat.size() || cat.size() - gd < 0x30) throw ConvertError("ReadG1Cloth: GRID_DATA OOB");
  const uint32_t no = rd.U32(static_cast<int64_t>(gd + 0x20));
  const uint32_t nn = rd.U32(static_cast<int64_t>(gd + 0x24));
  const uint32_t fo = rd.U32(static_cast<int64_t>(gd + 0x28));
  const uint32_t fc = rd.U32(static_cast<int64_t>(gd + 0x2C));
  if (no != 0x40u) throw ConvertError("ReadG1Cloth: unexpected GRID_DATA node offset");
  if (no > cat.size() - gd || nn > (cat.size() - gd - no) / 48u)
    throw ConvertError("ReadG1Cloth: GRID_DATA nodes OOB");

  G1ClothData out;
  out.nodes.resize(nn);
  for (uint32_t i = 0; i < nn; ++i) {
    const uint64_t off = gd + no + 48ull * i;
    out.nodes[i] = Vec3{rd.F32(static_cast<int64_t>(off)), rd.F32(static_cast<int64_t>(off + 4)),
                        rd.F32(static_cast<int64_t>(off + 8))};
  }

  if (fo > cat.size() - gd || fc > (cat.size() - gd - fo) / 16u)
    throw ConvertError("ReadG1Cloth: GRID_DATA faces OOB");
  out.faces.resize(fc);
  for (uint32_t z = 0; z < fc; ++z) {
    for (int q = 0; q < 3; ++q) {
      const uint32_t raw_off = rd.U32(static_cast<int64_t>(gd + fo + 16ull * z + 4ull + 4ull * q));
      if (raw_off < no || ((raw_off - no) % 48u) != 0u)
        throw ConvertError("ReadG1Cloth: face node offset misaligned");
      const uint32_t ni = (raw_off - no) / 48u;
      if (ni >= nn) throw ConvertError("ReadG1Cloth: face node index out of range");
      out.faces[z][static_cast<size_t>(q)] = static_cast<int>(ni);
    }
  }

  const uint64_t gw = c + uint64_t(rd.U32(static_cast<int64_t>(c + 0x30)));
  if (gw > cat.size() || cat.size() - gw < 0x20) throw ConvertError("ReadG1Cloth: GRID_WRITE OOB");
  out.obj_id = static_cast<int>(rd.U32(static_cast<int64_t>(gw + 0x18)));
  uint64_t q = gw + uint64_t(rd.U32(static_cast<int64_t>(gw + 0x1C)));
  out.writes.resize(nn);
  int cur = -1;
  while (true) {
    if (q > cat.size() || cat.size() - q < 4) throw ConvertError("ReadG1Cloth: GRID_WRITE truncated");
    const uint32_t w = rd.U32(static_cast<int64_t>(q));
    q += 4;
    if (w == kMapStop) break;
    if ((w & 0x80000000u) != 0u) {
      const uint32_t nid = w & 0x7FFFFFFFu;
      if (nid >= nn) throw ConvertError("ReadG1Cloth: GRID_WRITE node index out of range");
      cur = static_cast<int>(nid);
    } else {
      if (cur < 0) throw ConvertError("ReadG1Cloth: GRID_WRITE entry before node header");
      out.writes[static_cast<size_t>(cur)].emplace_back(static_cast<int>(w >> 24),
                                                        static_cast<int>(w & 0xFFFFFFu));
    }
  }
  return out;
}

}  // namespace doa4::suitconv::sheet
