// Suit converter (X042 Stage 2): Lei Fang COS. 10 (vle_sk_h c0, rs5) retail kind-2 sheet + post-slim TrimUnderBand.
#include "doa4_suitconv_fp.h"

#include "doa4_suitconv_leisheet.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "doa4_suitconv_be.h"
#include "doa4_suitconv_num.h"
#include "doa4_suitconv_sheet.h"
#include "doa4_suitconv_sort.h"
#include "doa4_suitconv_tpr.h"

namespace doa4::suitconv::leisheet {

namespace {

using sheet::Vec3;

constexpr int kSheetBone = 2;
constexpr int kSheetObj = 7;
constexpr int kMapDecl = 1;
constexpr uint32_t kMapStride = 60;
constexpr size_t kNCols = 22;
constexpr size_t kNRows = 5;
constexpr size_t kSpareRows = 1;
constexpr double kRingGap = 0.004;
constexpr double kMeshTol = 1e-6;
constexpr double kNodeMargin = 0.001;
constexpr double kFitInset = 0.0002;
constexpr double kBound = 0.15;
constexpr double kD5Hinge = 0.0045;
constexpr double kClearLo = 0.012;
constexpr double kClearHi = 0.016;
constexpr double kTieMargin = 50e-6;
constexpr double kTrimMargin = 0.001;
constexpr double kTrimCoincide = 1e-6;
constexpr double kTrimLayerDeg = 2.0;
constexpr double kTrimLayerY = 0.002;
constexpr double kPi = 3.141592653589793;  // exact IEEE-754 numpy.pi

constexpr std::array<size_t, 5> kRowMap = {0, 2, 5, 7, 9};
constexpr std::array<std::array<int, 3>, 2> kThighs = {{{3, 6, 17}, {4, 12, 31}}};
constexpr std::array<std::pair<int, int>, 5> kUnder = {{{7, 0}, {7, 2}, {17, 0}, {31, 0}, {35, 0}}};

constexpr double kNaN() { return std::numeric_limits<double>::quiet_NaN(); }
constexpr double kInf() { return std::numeric_limits<double>::infinity(); }

// NumPy-style NaN-propagating min/max/hinge reductions.
double NpMin2(double a, double b) {
  if (std::isnan(a) || std::isnan(b)) return kNaN();
  return (b < a) ? b : a;
}
double NpMax2(double a, double b) {
  if (std::isnan(a) || std::isnan(b)) return kNaN();
  return (b > a) ? b : a;
}
double Hinge0(double x) { return std::isnan(x) ? kNaN() : (x > 0.0 ? x : 0.0); }
bool IsFiniteVec3(const Vec3& v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

Vec3 Add(const Vec3& a, const Vec3& b) { return Vec3{a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 Sub(const Vec3& a, const Vec3& b) { return Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double Norm1D(const Vec3& v) { return std::sqrt(num::NpDotFused(v.data(), v.data(), 3)); }
double NormRow3(const Vec3& v) {
  const double sq[3] = {v[0] * v[0], v[1] * v[1], v[2] * v[2]};
  return std::sqrt(num::NpSumLastAxis(std::span<const double>(sq, 3)));
}
double AzDeg(const Vec3& p) { return num::NpDegrees(num::Atan2(p[0], p[2])); }
double Wrap180(double d) { return num::PyFloorMod(d + 180.0, 360.0) - 180.0; }
double MaxAbs3(const Vec3& a, const Vec3& b) {
  return NpMax2(NpMax2(std::fabs(a[0] - b[0]), std::fabs(a[1] - b[1])), std::fabs(a[2] - b[2]));
}

Vec3 JointOf(const core::Model& m, int bone) {
  const auto cm = core::ChannelMapOf(m);
  const int64_t* nid = cm.out.Find(0x9000 + static_cast<int64_t>(bone));
  if (!nid) throw ConvertError("leisheet: bone channel missing");
  const Vec3* j = m.joint.Find(*nid);
  if (!j) throw ConvertError("leisheet: bone joint missing");
  return *j;
}

const sheet::BoneFrame& RequireFrame(const std::map<int, sheet::BoneFrame>& frames, int bone) {
  const auto it = frames.find(bone);
  if (it == frames.end()) throw ConvertError("leisheet: missing bone frame");
  return it->second;
}

bool IsIdentityRot(const std::array<Vec3, 3>& rot) {
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 3; ++c)
      if (rot[r][c] != (r == c ? 1.0 : 0.0)) return false;
  return true;
}

double FastPointStandoffId(std::span<const sheet::Shape> shapes, std::span<const Vec3> origins, const Vec3& p) {
  double best = 0.0;
  for (size_t i = 0; i < shapes.size(); ++i) {
    const double sd = sheet::ShapeSd(shapes[i].kind, shapes[i].params, Sub(p, origins[i]));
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

// --------------------------------------------------------------------------------------------------------- Step 2
// Extract 5x22 closed-loop strands from G1 MULTI_CLOTH (sheet_control.py lines 150-268).

struct ExtractedStrands {
  std::vector<std::vector<Vec3>> rows;   // [5][22]
  std::vector<std::vector<Vec3>> poffs;  // [5][22]
  std::vector<std::vector<std::array<int, 2>>> ids;  // [5][22] (strand, partner)
};

ExtractedStrands ExtractStrands(const sheet::G1ClothData& g1, const std::vector<Vec3>& P_decl1,
                                const sheet::Kind2Sheet& ref) {
  const size_t nn = g1.nodes.size();
  if (nn == 0) throw ConvertError("leisheet: G1 cloth has 0 nodes");

  std::vector<Vec3> mesh(nn, Vec3{kNaN(), kNaN(), kNaN()});
  for (size_t n = 0; n < nn; ++n) {
    if (g1.writes[n].empty()) continue;
    std::vector<double> flat;
    flat.reserve(g1.writes[n].size() * 3);
    for (const auto& [k, byte_off] : g1.writes[n]) {
      if (k != kMapDecl || byte_off < 0 || (static_cast<uint32_t>(byte_off) % kMapStride) != 0u)
        throw ConvertError("leisheet: G1 write is not a decl-1 vertex");
      const size_t vi = static_cast<size_t>(byte_off) / kMapStride;
      if (vi >= P_decl1.size()) throw ConvertError("leisheet: G1 write vertex index OOB");
      flat.push_back(P_decl1[vi][0]);
      flat.push_back(P_decl1[vi][1]);
      flat.push_back(P_decl1[vi][2]);
    }
    double mean3[3] = {0.0, 0.0, 0.0};
    num::NpMeanAxis0(flat, 3, std::span<double>(mean3, 3));
    mesh[n] = Vec3{mean3[0], mean3[1], mean3[2]};
  }

  // height_rings(nodes[:, 1], gap=0.004)
  std::vector<double> neg_y(nn);
  for (size_t i = 0; i < nn; ++i) neg_y[i] = -g1.nodes[i][1];
  const std::vector<int64_t> order = num::NpArgsort(neg_y);
  std::vector<std::vector<size_t>> rings;
  std::vector<size_t> cur = {static_cast<size_t>(order[0])};
  for (size_t i = 0; i + 1 < nn; ++i) {
    const size_t a = static_cast<size_t>(order[i]);
    const size_t b = static_cast<size_t>(order[i + 1]);
    if (g1.nodes[a][1] - g1.nodes[b][1] > kRingGap) {
      rings.push_back(std::move(cur));
      cur.clear();
    }
    cur.push_back(b);
  }
  rings.push_back(std::move(cur));

  std::vector<std::vector<size_t>> full;
  for (const auto& r : rings) {
    if (r.size() == 2 * kNCols) full.push_back(r);
  }
  if (full.size() != kNRows) throw ConvertError("leisheet: expected 5 full rings of 44 G1 nodes");

  // lei02 column sense and column 0 azimuth
  if (ref.anchor.size() < 2) throw ConvertError("leisheet: ref sheet needs >= 2 anchors");
  std::vector<double> aaz(ref.anchor.size());
  for (size_t c = 0; c < ref.anchor.size(); ++c) aaz[c] = AzDeg(ref.anchor[c]);
  std::vector<double> steps(ref.anchor.size() - 1);
  for (size_t c = 0; c + 1 < ref.anchor.size(); ++c) steps[c] = Wrap180(aaz[c + 1] - aaz[c]);
  const int sense = (num::NpMean1D(steps) < 0.0) ? -1 : 1;

  ExtractedStrands out;
  out.rows.assign(kNRows, std::vector<Vec3>(kNCols));
  out.poffs.assign(kNRows, std::vector<Vec3>(kNCols));
  out.ids.assign(kNRows, std::vector<std::array<int, 2>>(kNCols));

  struct Station {
    int strand = 0;
    int partner = 0;
    double az = 0.0;
    Vec3 pos{};
    Vec3 off{};
  };

  for (size_t ri = 0; ri < kNRows; ++ri) {
    const auto& ring = full[ri];
    const size_t m = ring.size();  // 44
    std::vector<Vec3> X(m);
    std::vector<double> A(m);
    for (size_t i = 0; i < m; ++i) {
      X[i] = mesh[ring[i]];
      if (!IsFiniteVec3(X[i]))
        throw ConvertError("leisheet: G1 ring node has no finite mesh position");
      A[i] = AzDeg(X[i]);
    }
    const std::vector<int64_t> o_raw = num::NpArgsort(A);
    std::vector<size_t> o(m);
    for (size_t i = 0; i < m; ++i) o[i] = static_cast<size_t>(o_raw[i]);

    std::vector<double> gaps(m);
    for (size_t i = 0; i + 1 < m; ++i) gaps[i] = A[o[i + 1]] - A[o[i]];
    gaps[m - 1] = (A[o[0]] + 360.0) - A[o[m - 1]];

    double max_even = gaps[0];
    double max_odd = gaps[1];
    for (size_t i = 2; i < m; i += 2) max_even = NpMax2(max_even, gaps[i]);
    for (size_t i = 3; i < m; i += 2) max_odd = NpMax2(max_odd, gaps[i]);
    const size_t par = (max_even < max_odd) ? 0u : 1u;

    std::vector<Station> st;
    st.reserve(kNCols);
    for (size_t j = 0; j < kNCols; ++j) {
      const size_t i0 = o[(par + 2 * j) % m];
      const size_t i1 = o[(par + 2 * j + 1) % m];
      const double r0 = num::Hypot2(X[i0][0], X[i0][2]);
      const double r1 = num::Hypot2(X[i1][0], X[i1][2]);
      const size_t sn = (r0 >= r1) ? i0 : i1;
      const size_t pn = (r0 >= r1) ? i1 : i0;
      st.push_back(Station{static_cast<int>(ring[sn]), static_cast<int>(ring[pn]), A[sn], X[sn], Sub(X[pn], X[sn])});
    }
    std::stable_sort(st.begin(), st.end(), [](const Station& a, const Station& b) {
      if (std::isnan(a.az)) return false;
      if (std::isnan(b.az)) return true;
      return a.az < b.az;
    });
    if (sense < 0) std::reverse(st.begin(), st.end());

    size_t c0 = 0;
    double best_d = std::fabs(Wrap180(st[0].az - aaz[0]));
    for (size_t j = 1; j < kNCols; ++j) {
      if (std::isnan(best_d)) break;
      const double d = std::fabs(Wrap180(st[j].az - aaz[0]));
      if (std::isnan(d) || d < best_d) {
        best_d = d;
        c0 = j;
      }
    }
    std::rotate(st.begin(), st.begin() + static_cast<std::ptrdiff_t>(c0), st.end());

    for (size_t c = 0; c < kNCols; ++c) {
      out.rows[ri][c] = st[c].pos;
      out.poffs[ri][c] = st[c].off;
      out.ids[ri][c] = {st[c].strand, st[c].partner};
    }
  }
  return out;
}

// --------------------------------------------------------------------------------------------------------- Step 3
// Fit 5 collision shapes (retail_sheet.py fit_lei10, lines 747-1117).

std::vector<int> FreeParamsForKind(uint8_t kind) {
  if (kind == 2) return {1, 2, 3, 4, 5};
  if (kind == 4 || kind == 7) return {0, 1, 2, 3, 4, 5};
  throw ConvertError("leisheet: unsupported shape kind in FreeParamsForKind");
}

double ComputeThighV4(const core::Model& ref_model, const std::vector<sheet::Shape>& ref_shapes,
                      const core::Model& suit_model) {
  if (ref_shapes.size() < 5) throw ConvertError("leisheet: ref sheet has fewer than 5 shapes");
  auto pair_dists = [](const core::Model& m) {
    std::array<double, 2> d{};
    const int bs[2] = {6, 12};
    for (int i = 0; i < 2; ++i) d[i] = Norm1D(Sub(JointOf(m, bs[i] + 1), JointOf(m, bs[i])));
    return d;
  };
  const auto d_ref = pair_dists(ref_model);
  const auto d_ours = pair_dists(suit_model);
  const std::array<double, 2> far = {
      NpMax2(ref_shapes[3].params[4], ref_shapes[3].params[5]),
      NpMax2(ref_shapes[4].params[4], ref_shapes[4].params[5]),
  };
  const double scale = num::NpMean1D(d_ours) / num::NpMean1D(d_ref);
  const double far_mean = num::NpMean1D(far);
  const int bs[2] = {6, 12};
  std::array<double, 2> v4_sides{};
  for (int i = 0; i < 2; ++i) {
    const double dy = JointOf(suit_model, bs[i] + 1)[1] - JointOf(suit_model, bs[i])[1];
    const double uy = dy / d_ours[i];
    v4_sides[i] = far_mean * scale * uy;
  }
  return num::NpMean1D(v4_sides);
}

std::vector<sheet::Shape> MakeLei10Start(const std::vector<sheet::Shape>& ref_shapes,
                                         const std::map<int, sheet::BoneFrame>& RF,
                                         const std::map<int, sheet::BoneFrame>& OF, double v4) {
  if (ref_shapes.size() < 5) throw ConvertError("leisheet: ref sheet has fewer than 5 shapes");
  std::vector<sheet::Shape> out(ref_shapes.begin(), ref_shapes.begin() + 3);
  struct ThInit {
    uint8_t bone;
    double x, z, r, hi;
  };
  std::array<ThInit, 2> th{};
  for (size_t ti = 0; ti < 2; ++ti) {
    const int k = kThighs[ti][0];
    const int bone = kThighs[ti][1];
    const auto& s = ref_shapes[static_cast<size_t>(k)];
    if (s.kind != 7) throw ConvertError("leisheet: ref thigh shape is not kind 7");
    const auto& rf = RequireFrame(RF, static_cast<int>(s.bone));
    const auto& of = RequireFrame(OF, bone);
    // Python: ends = [o + np.array([s.params[0], s.params[1], z]) @ R - oo for z in (s.params[4], s.params[5])]
    // Note: rf.rot == R.T, so (vec @ R)[r] == dot(vec, rf.rot[r]).
    auto make_end = [&](double z) -> Vec3 {
      const double vec[3] = {s.params[0], s.params[1], z};
      Vec3 rot_v{};
      for (int r = 0; r < 3; ++r) rot_v[r] = num::NpDotFused(vec, rf.rot[r].data(), 3);
      return Sub(Add(rf.origin, rot_v), of.origin);
    };
    const Vec3 e0 = make_end(s.params[4]);
    const Vec3 e1 = make_end(s.params[5]);
    const Vec3 c{(e0[0] + e1[0]) / 2.0, (e0[1] + e1[1]) / 2.0, (e0[2] + e1[2]) / 2.0};
    th[ti] = ThInit{static_cast<uint8_t>(bone), c[0], c[2], (s.params[2] + s.params[3]) / 2.0, NpMax2(e0[1], e1[1])};
  }
  const std::array<double, 2> his = {th[0].hi, th[1].hi};
  const double hi = num::NpMean1D(his);
  for (size_t ti = 0; ti < 2; ++ti) {
    out.push_back(sheet::Shape{th[ti].bone, 2, {1.0, th[ti].x, th[ti].z, th[ti].r, v4, hi}});
  }
  return out;
}

struct Lei10Ctx {
  const std::map<int, sheet::BoneFrame>& OF;
  std::array<Vec3, 5> origins{};
  const std::vector<std::vector<Vec3>>& rows;  // [5][22]
  std::array<std::vector<Vec3>, 2> skin;        // [0]=shape3 (obj17), [1]=shape4 (obj31)
  std::array<std::vector<Vec3>, 2> skin_local;  // skin - OF[bone].origin
  std::vector<std::vector<Vec3>> pieces;        // indexed parallel to kUnder
  std::vector<Vec3> edges;                      // 1980
  std::array<std::array<double, 8>, 5> target5f{};

  // Precomputed row az/rad/y for under_inside and thigh_below_hem
  std::array<std::vector<double>, 5> row_az;
  std::array<std::vector<double>, 5> row_y;
  std::array<std::vector<double>, 5> row_rad;
  // Precomputed per-piece under_inside data (independent of shapes!)
  struct UnderPieceData {
    std::vector<Vec3> pts;
    std::vector<double> rad;
    std::vector<int> sec;
    std::vector<int> row_j;
    std::vector<double> t_val;
    std::vector<double> rc_val;
  };
  std::vector<UnderPieceData> under_data;
  // Precomputed thigh_below_hem indices where P[:, 1] < hem
  std::array<std::vector<Vec3>, 2> thigh_low_local;
};

struct Margins {
  double node = 0.0;
  double clear = 0.0;
  double under = 0.0;
  double thigh_below = 0.0;
  double mirror = 0.0;
  double MinVal() const { return NpMin2(NpMin2(NpMin2(NpMin2(node, clear), under), thigh_below), mirror); }
};

Margins ComputeLei10Margins(std::span<const sheet::Shape> shapes, const Lei10Ctx& ctx) {
  Margins m;
  // 1. node: min over edges - kNodeMargin
  bool any_e = false;
  double emin = kInf();
  for (const auto& e : ctx.edges) {
    const double sd = FastPointStandoffId(shapes, ctx.origins, e);
    emin = any_e ? NpMin2(emin, sd) : sd;
    any_e = true;
  }
  m.node = emin - kNodeMargin;

  // 2. clear
  double clear = kInf();
  for (size_t ti = 0; ti < 2; ++ti) {
    const int k = kThighs[ti][0];
    const auto c = sheet::CapsuleClearanceAll(shapes[static_cast<size_t>(k)].params, ctx.skin_local[ti]);
    if (c.size() < 50) {
      clear = NpMin2(clear, -kInf());
    } else {
      double cm = c[0];
      for (size_t i = 1; i < c.size(); ++i) cm = NpMin2(cm, c[i]);
      clear = NpMin2(clear, NpMin2(cm - kClearLo, kClearHi - cm));
    }
  }
  m.clear = clear;

  // 3. under_inside
  bool any_u = false;
  double umin = kInf();
  for (const auto& ud : ctx.under_data) {
    for (size_t q = 0; q < ud.pts.size(); ++q) {
      const double sd = FastPointStandoffId(shapes, ctx.origins, ud.pts[q]);
      const int r_idx = (ud.t_val[q] < 0.5) ? ud.row_j[q] : (ud.row_j[q] + 1);
      const int sec = ud.sec[q];
      const double tg = (sec >= 0 && sec < 8) ? ctx.target5f[static_cast<size_t>(r_idx)][static_cast<size_t>(sec)]
                                              : kNaN();
      const double under_m = std::isnan(tg) ? -kInf() : ((ud.rc_val[q] - ud.rad[q]) - tg);
      const double mg = NpMax2(-sd, under_m);
      umin = any_u ? NpMin2(umin, mg) : mg;
      any_u = true;
    }
  }
  m.under = any_u ? umin : -kInf();

  // 4. thigh_below_hem
  bool any_tb = false;
  double tbmin = kInf();
  for (size_t ti = 0; ti < 2; ++ti) {
    const auto& sh = shapes[static_cast<size_t>(kThighs[ti][0])];
    for (const auto& lp : ctx.thigh_low_local[ti]) {
      if (lp[1] >= sh.params[4]) {
        const double sd = sheet::ShapeSd(sh.kind, sh.params, lp);
        const double mg = -sd;
        tbmin = any_tb ? NpMin2(tbmin, mg) : mg;
        any_tb = true;
      }
    }
  }
  m.thigh_below = any_tb ? tbmin : -kInf();

  // 5. mirror
  m.mirror = sheet::MirrorMargin(shapes[3], shapes[4]);
  return m;
}

std::vector<sheet::Shape> ResetInactive(const std::vector<sheet::Shape>& shapes,
                                        const std::vector<sheet::Shape>& start, const Lei10Ctx& ctx) {
  std::set<size_t> near;
  for (size_t r = 0; r < kNRows; ++r) {
    for (size_t c = 0; c < kNCols; ++c) {
      const Vec3& p = ctx.rows[r][c];
      size_t best_k = 0;
      double best_d = sheet::ShapeSd(shapes[0].kind, shapes[0].params, Sub(p, ctx.origins[0]));
      for (size_t k = 1; k < shapes.size(); ++k) {
        if (std::isnan(best_d)) break;
        const double d = sheet::ShapeSd(shapes[k].kind, shapes[k].params, Sub(p, ctx.origins[k]));
        if (std::isnan(d) || d < best_d) {
          best_d = d;
          best_k = k;
        }
      }
      near.insert(best_k);
    }
  }
  std::vector<sheet::Shape> cur = shapes;
  for (size_t k = 0; k < cur.size(); ++k) {
    if (near.count(k) || k == 3 || k == 4) continue;
    for (int j : FreeParamsForKind(cur[k].kind)) {
      if (cur[k].params[static_cast<size_t>(j)] == start[k].params[static_cast<size_t>(j)]) continue;
      std::vector<sheet::Shape> trial = cur;
      trial[k].params[static_cast<size_t>(j)] = start[k].params[static_cast<size_t>(j)];
      const Margins mg = ComputeLei10Margins(trial, ctx);
      if (mg.node >= 0.0 && mg.clear >= 0.0 && mg.under >= 0.0 && mg.thigh_below >= 0.0 && mg.mirror >= 0.0) {
        cur = std::move(trial);
      }
    }
  }
  return cur;
}

int AtStartCount(const std::vector<sheet::Shape>& shapes, const std::vector<sheet::Shape>& start) {
  int cnt = 0;
  for (size_t k = 0; k < start.size(); ++k) {
    for (int j : FreeParamsForKind(start[k].kind)) {
      if (shapes[k].params[static_cast<size_t>(j)] == start[k].params[static_cast<size_t>(j)]) ++cnt;
    }
  }
  return cnt;
}

std::vector<sheet::Shape> FitShapes5(const std::vector<sheet::Shape>& start, const Lei10Ctx& ctx, double d5_weight,
                                     double step_val) {
  // Flattened present nodes P and cell membership
  std::vector<Vec3> P;
  std::vector<int> rid;
  std::vector<int> sec;
  P.reserve(kNRows * kNCols);
  rid.reserve(kNRows * kNCols);
  sec.reserve(kNRows * kNCols);
  for (size_t r = 0; r < kNRows; ++r) {
    for (size_t c = 0; c < kNCols; ++c) {
      const Vec3& p = ctx.rows[r][c];
      if (std::isnan(p[0]) || std::isnan(p[1]) || std::isnan(p[2])) continue;
      P.push_back(p);
      rid.push_back(static_cast<int>(r));
      sec.push_back(sheet::SectorIndex(AzDeg(p)));
    }
  }
  struct Cell {
    size_t r;
    size_t i;
    std::vector<size_t> idxs;
  };
  std::vector<Cell> cells;
  for (size_t r = 0; r < kNRows; ++r) {
    for (size_t i = 0; i < 8; ++i) {
      if (std::isnan(ctx.target5f[r][i])) continue;
      Cell cell{r, i, {}};
      for (size_t pi = 0; pi < P.size(); ++pi) {
        if (rid[pi] == static_cast<int>(r) && sec[pi] == static_cast<int>(i)) cell.idxs.push_back(pi);
      }
      if (!cell.idxs.empty()) cells.push_back(std::move(cell));
    }
  }

  // Slots: THIGH_FREE = {3: (1,2,3,5), 4: (1,2,3,5)}, THIGH_TIES = {(4,5): (3,5)}
  std::vector<std::pair<size_t, size_t>> slots;
  for (size_t k = 0; k < start.size(); ++k) {
    std::vector<int> fp = (k == 3 || k == 4) ? std::vector<int>{1, 2, 3, 5} : FreeParamsForKind(start[k].kind);
    for (int j : fp) {
      if (k == 4 && j == 5) continue;  // tied to (3, 5)
      slots.emplace_back(k, static_cast<size_t>(j));
    }
  }
  std::vector<double> x0(slots.size());
  for (size_t si = 0; si < slots.size(); ++si) x0[si] = start[slots[si].first].params[slots[si].second];

  auto build = [&](std::span<const double> x) {
    std::vector<sheet::Shape> out = start;
    for (size_t si = 0; si < slots.size(); ++si) out[slots[si].first].params[slots[si].second] = x[si];
    out[4].params[5] = out[3].params[5];
    return out;
  };

  // Scratch buffers for zero-allocation cost evaluation
  std::vector<double> bound_sq(slots.size());
  std::vector<double> sd_P(P.size());
  std::vector<double> cell_buf;
  std::vector<double> diff(cells.size());
  std::vector<double> node_sq(ctx.edges.size());
  std::vector<double> clear_buf;

  auto cost = [&](std::span<const double> x) -> double {
    const auto shp = build(x);

    // bound
    for (size_t i = 0; i < slots.size(); ++i) {
      const double over = Hinge0(std::fabs(x[i] - x0[i]) - kBound);
      bound_sq[i] = over * over;
    }
    double t_bound = num::NpSum1D(bound_sq) * 1e6;
    for (const auto& sh : shp) {
      const auto& v = sh.params;
      if (sh.kind == 4) {
        num::PySum s;
        for (size_t j = 3; j < 6; ++j) {
          const double d = Hinge0(0.01 - v[j]);
          s.Add(d * d);
        }
        t_bound += s.Result() * 1e4;
      } else if (sh.kind == 2) {
        const double d3 = Hinge0(0.01 - v[3]);
        const double d45 = Hinge0((v[4] + 0.01) - v[5]);
        t_bound += (d3 * d3) * 1e4 + (d45 * d45) * 1e4;
      } else if (sh.kind == 7) {
        const double d2 = Hinge0(0.01 - v[2]);
        const double d3 = Hinge0(0.01 - v[3]);
        const double d45 = Hinge0((v[4] + 0.01) - v[5]);
        t_bound += ((d2 * d2 + d3 * d3) + d45 * d45) * 1e4;
      }
    }

    // sq & d5
    for (size_t pi = 0; pi < P.size(); ++pi) sd_P[pi] = FastPointStandoffId(shp, ctx.origins, P[pi]);
    for (size_t ci = 0; ci < cells.size(); ++ci) {
      const auto& cell = cells[ci];
      cell_buf.clear();
      cell_buf.reserve(cell.idxs.size());
      for (size_t idx : cell.idxs) cell_buf.push_back(sd_P[idx]);
      diff[ci] = num::NpMedian1D(cell_buf) - ctx.target5f[cell.r][cell.i];
    }
    num::PySum sq_sum, d5_sum;
    for (double d : diff) {
      sq_sum.Add(d * d);
      const double h = Hinge0(std::fabs(d) - kD5Hinge);
      d5_sum.Add(h * h);
    }
    const double t_sq = sq_sum.Result();
    const double t_d5 = d5_sum.Result() * d5_weight;

    // node (keep_out = edges)
    const double node_thresh = kNodeMargin + kFitInset;
    for (size_t ei = 0; ei < ctx.edges.size(); ++ei) {
      const double sq = FastPointStandoffId(shp, ctx.origins, ctx.edges[ei]);
      const double v = Hinge0(node_thresh - sq);
      node_sq[ei] = v * v;
    }
    const double t_node = num::NpSum1D(node_sq) * 1e6;

    // mirror ((3, 4),)
    num::PySum mir_sum;
    {
      const double d = Hinge0(kFitInset - sheet::MirrorMargin(shp[3], shp[4]));
      mir_sum.Add(d * d);
    }
    const double t_mirror = mir_sum.Result() * 1e6;

    // clear (k = 3, then k = 4)
    double t_clear = 0.0;
    const double lo = kClearLo + kFitInset;
    const double hi = kClearHi - kFitInset;
    const double mid = (lo + hi) / 2.0;
    for (size_t ti = 0; ti < 2; ++ti) {
      const auto& prm = shp[static_cast<size_t>(kThighs[ti][0])].params;
      clear_buf.clear();
      for (const auto& lp : ctx.skin_local[ti]) {
        if (lp[1] >= prm[4] && lp[1] <= prm[5]) {
          clear_buf.push_back(prm[3] - num::Hypot2(lp[0] - prm[1], lp[2] - prm[2]));
        }
      }
      if (clear_buf.size() < 50) {
        t_clear += 1.0 + static_cast<double>(50 - clear_buf.size()) * 1e-3;
        continue;
      }
      double cm = clear_buf[0];
      for (size_t i = 1; i < clear_buf.size(); ++i) cm = NpMin2(cm, clear_buf[i]);
      const double dmid = cm - mid;
      const double dlo = Hinge0(lo - cm);
      const double dhi = Hinge0(cm - hi);
      t_clear += (dmid * dmid) * 0.1 + (dlo * dlo + dhi * dhi) * 1e6;
    }

    // Python sum(t.values()) in dict insertion order: bound, sq, d5, node, mirror, clear
    num::PySum total;
    total.Add(t_bound);
    total.Add(t_sq);
    total.Add(t_d5);
    total.Add(t_node);
    total.Add(t_mirror);
    total.Add(t_clear);
    return total.Result();
  };

  std::vector<double> x = x0;
  const std::vector<double> step(x0.size(), step_val);
  for (int r = 0; r < 4; ++r) {
    auto res = sheet::NelderMead(cost, x, step, 3000, 1e-14);
    x = std::move(res.x);
  }
  return build(x);
}

std::vector<sheet::Shape> FitLei10Shapes(const core::Model& ref_model, const sheet::Kind2Sheet& ref,
                                         const std::vector<std::vector<Vec3>>& ref_rows,
                                         const std::map<int, sheet::BoneFrame>& RF, const core::Model& suit_model,
                                         const std::map<int, sheet::BoneFrame>& OF, const Vec3& H_ours,
                                         const std::vector<std::vector<Vec3>>& ours,
                                         const std::vector<Vec3>& edges) {
  const double v4 = ComputeThighV4(ref_model, ref.shapes, suit_model);
  const std::vector<sheet::Shape> start = MakeLei10Start(ref.shapes, RF, OF, v4);

  const auto target_all = sheet::StandoffTable(ref.shapes, ref_rows, RF);
  Lei10Ctx ctx{OF, {}, ours, {}, {}, {}, edges, {}};
  for (size_t k = 0; k < 5; ++k) {
    const auto& bf = RequireFrame(OF, static_cast<int>(start[k].bone));
    if (!IsIdentityRot(bf.rot)) throw ConvertError("leisheet: expected identity bone frame in suit model");
    ctx.origins[k] = bf.origin;
  }
  for (size_t r = 0; r < kNRows; ++r) {
    const size_t mr = kRowMap[r];
    if (mr >= target_all.size()) throw ConvertError("leisheet: ref sheet has too few rows for ROW_MAP");
    for (size_t i = 0; i < 8; ++i) {
      const double v = target_all[mr][i];
      ctx.target5f[r][i] = NpMax2(v, kNodeMargin);
    }
  }
  for (size_t ti = 0; ti < 2; ++ti) {
    ctx.skin[ti] = sheet::DeclPositions(suit_model, kThighs[ti][2], 0, H_ours);
    const Vec3& org = RequireFrame(OF, kThighs[ti][1]).origin;
    ctx.skin_local[ti].reserve(ctx.skin[ti].size());
    for (const auto& p : ctx.skin[ti]) ctx.skin_local[ti].push_back(Sub(p, org));
  }
  ctx.pieces.reserve(kUnder.size());
  for (const auto& [obj, decl] : kUnder) {
    ctx.pieces.push_back(sheet::DeclPositions(suit_model, obj, decl, H_ours));
  }

  // Precompute row_az, row_y, row_rad
  for (size_t r = 0; r < kNRows; ++r) {
    ctx.row_az[r].resize(kNCols);
    ctx.row_y[r].resize(kNCols);
    ctx.row_rad[r].resize(kNCols);
    for (size_t c = 0; c < kNCols; ++c) {
      ctx.row_az[r][c] = AzDeg(ours[r][c]);
      ctx.row_y[r][c] = ours[r][c][1];
      ctx.row_rad[r][c] = num::Hypot2(ours[r][c][0], ours[r][c][2]);
    }
  }

  // Precompute under_inside geometry (independent of shapes)
  ctx.under_data.resize(kUnder.size());
  for (size_t ui = 0; ui < kUnder.size(); ++ui) {
    const auto& P = ctx.pieces[ui];
    std::vector<double> paz(P.size());
    std::vector<double> prad(P.size());
    for (size_t i = 0; i < P.size(); ++i) {
      paz[i] = AzDeg(P[i]);
      prad[i] = num::Hypot2(P[i][0], P[i][2]);
    }
    std::array<std::vector<double>, 5> ry, rr;
    for (size_t r = 0; r < kNRows; ++r) {
      ry[r] = num::NpInterpPeriodic360(paz, ctx.row_az[r], ctx.row_y[r]);
      rr[r] = num::NpInterpPeriodic360(paz, ctx.row_az[r], ctx.row_rad[r]);
    }
    auto& ud = ctx.under_data[ui];
    for (size_t i = 0; i < P.size(); ++i) {
      const double y = P[i][1];
      if (!(y < ry[0][i] && y >= ry[kNRows - 1][i])) continue;
      int cnt = 0;
      for (size_t r = 0; r < kNRows; ++r)
        if (ry[r][i] >= y) ++cnt;
      const int j = std::max(0, std::min(static_cast<int>(kNRows) - 2, cnt - 1));
      const double t = (ry[static_cast<size_t>(j)][i] - y) /
                       (ry[static_cast<size_t>(j)][i] - ry[static_cast<size_t>(j + 1)][i]);
      const double rc = rr[static_cast<size_t>(j)][i] +
                        t * (rr[static_cast<size_t>(j + 1)][i] - rr[static_cast<size_t>(j)][i]);
      ud.pts.push_back(P[i]);
      ud.rad.push_back(prad[i]);
      ud.sec.push_back(sheet::SectorIndex(paz[i]));
      ud.row_j.push_back(j);
      ud.t_val.push_back(t);
      ud.rc_val.push_back(rc);
    }
  }

  // Precompute thigh_below_hem local points where P[:, 1] < hem
  for (size_t ti = 0; ti < 2; ++ti) {
    const auto& P = ctx.skin[ti];
    std::vector<double> paz(P.size());
    for (size_t i = 0; i < P.size(); ++i) paz[i] = AzDeg(P[i]);
    const auto hem = num::NpInterpPeriodic360(paz, ctx.row_az[kNRows - 1], ctx.row_y[kNRows - 1]);
    for (size_t i = 0; i < P.size(); ++i) {
      if (P[i][1] < hem[i]) ctx.thigh_low_local[ti].push_back(ctx.skin_local[ti][i]);
    }
  }

  // Starts A (d5=10, step=0.01) and B (d5=1, step=0.02)
  struct Alt {
    std::vector<sheet::Shape> shapes;
    double min_margin = 0.0;
  };
  const std::array<std::pair<double, double>, 2> kStarts = {{{10.0, 0.01}, {1.0, 0.02}}};
  std::array<Alt, 2> alts;
  for (size_t ai = 0; ai < 2; ++ai) {
    const auto fitted = FitShapes5(start, ctx, kStarts[ai].first, kStarts[ai].second);
    alts[ai].shapes = ResetInactive(fitted, start, ctx);
    alts[ai].min_margin = ComputeLei10Margins(alts[ai].shapes, ctx).MinVal();
  }

  // choose_start (ruling D5c)
  const double m0 = alts[0].min_margin;
  const double m1 = alts[1].min_margin;
  if (std::isnan(m0) && std::isnan(m1)) throw ConvertError("leisheet: FitLei10Shapes produced NaN margins");
  const double top = std::isnan(m0) ? m1 : (std::isnan(m1) ? m0 : NpMax2(m0, m1));
  size_t best_idx = 0;
  int best_at_start = -1;
  bool any_tied = false;
  for (size_t ai = 0; ai < 2; ++ai) {
    if (top - alts[ai].min_margin <= kTieMargin) {
      const int cnt = AtStartCount(alts[ai].shapes, start);
      if (!any_tied || cnt > best_at_start) {
        best_idx = ai;
        best_at_start = cnt;
        any_tied = true;
      }
    }
  }
  return alts[best_idx].shapes;
}

// --------------------------------------------------------------------------------------------------------- Step 4
// Fit 6th hip shape (fit_hip6_t5.py + s5_regions.py).

std::vector<Vec3> CollectHip6Targets(const core::Model& suit_model, std::span<const uint8_t> tpr_bytes,
                                     const Vec3& H_ours) {
  if (suit_model.geo.size() <= 7 || suit_model.geo[7].decls.size() <= 2)
    throw ConvertError("leisheet: suit model missing object 7 decl 2");
  const auto& g = suit_model.geo[7];
  const auto& dc = g.decls[2];
  const uint32_t nv = dc.head[5];
  const std::vector<Vec3> P_bik = sheet::DeclPositions(suit_model, 7, 2, H_ours);
  if (P_bik.size() != nv) throw ConvertError("leisheet: (7,2) vertex count mismatch");

  // Decode UVs: stream 0, usage 5 (TEXCOORD), index 0 (excluding end marker)
  const tpr::DeclElem* ue = nullptr;
  for (size_t ei = 0; ei + 1 < dc.elems.size(); ++ei) {
    const auto& e = dc.elems[ei];
    if (e.a == 0 && e.e == 5 && e.f == 0) {
      ue = &e;
      break;
    }
  }
  if (!ue) throw ConvertError("leisheet: (7,2) decl has no UV element");
  const uint32_t vb_idx = dc.Vb();
  if (vb_idx >= suit_model.vbs.size()) throw ConvertError("leisheet: (7,2) vb index OOB");
  const auto [vb_base, vb_sz] = tpr::BufSpan(suit_model.vbs[vb_idx]);
  (void)vb_sz;
  const uint32_t stride = dc.Stride();
  std::vector<std::array<double, 2>> uv(nv);
  for (uint32_t j = 0; j < nv; ++j) {
    const int64_t off = static_cast<int64_t>(vb_base) + static_cast<int64_t>(j) * static_cast<int64_t>(stride) +
                        static_cast<int64_t>(ue->b);
    const auto ev = tpr::DecodeElem(suit_model.x.data, off, ue->c);
    uv[j] = {ev.v[0], ev.v[1]};
  }

  // Assign per-vertex texture index from meshes of decl 2 (s4_pose.py lines 71-89)
  const uint32_t ib_idx = dc.head[2];
  const uint32_t ib_cnt = dc.head[3];
  if (ib_idx >= suit_model.ibs.size()) throw ConvertError("leisheet: (7,2) ib index OOB");
  const auto [ib_base, ib_sz] = tpr::BufSpan(suit_model.ibs[ib_idx]);
  (void)ib_sz;
  const be::Reader drd(suit_model.x.data);
  const std::vector<uint16_t> idx = drd.U16s(static_cast<int64_t>(ib_base), ib_cnt);
  std::vector<int> texv(nv, -1);
  for (const auto& mm : g.meshes) {
    if (core::U32(mm, 8) != 2u) continue;
    const uint32_t st = core::U32(mm, 0x10);
    const uint32_t cnt = core::U32(mm, 0x14);
    if (st > idx.size() || cnt > idx.size() - st) throw ConvertError("leisheet: (7,2) mesh index range OOB");
    const auto mtex = tpr::MeshTextures(mm);
    if (mtex.empty()) throw ConvertError("leisheet: (7,2) mesh has no texture");
    const int tx = static_cast<int>(mtex[0].texture);
    const auto tris = core::StripTris(std::span<const uint16_t>(idx.data() + st, cnt));
    for (const auto& t : tris) {
      for (int c = 0; c < 3; ++c) {
        if (t[c] >= nv) throw ConvertError("leisheet: (7,2) triangle index OOB");
        texv[t[c]] = tx;
      }
    }
  }

  // Decode Xenos DXT1 textures 18 and 20 and classify print vertices (s5_regions.py lines 35-45)
  std::vector<uint8_t> printv(nv, 0);
  for (int ti : {18, 20}) {
    const sheet::RgbImage img = sheet::DecodeXenosDxt1(tpr_bytes, ti);
    for (uint32_t j = 0; j < nv; ++j) {
      if (texv[j] != ti) continue;
      const auto px = sheet::SampleNearestTexel(img, uv[j][0], uv[j][1]);
      const int r = static_cast<int>(px[0]);
      const int gr = static_cast<int>(px[1]);
      const bool red = (r - gr) > 90;
      const bool green = gr > (r + 10);
      printv[j] = (red || green) ? 1u : 0u;
    }
  }
  size_t n_print = 0;
  for (uint8_t b : printv) n_print += b;
  if (n_print != 46u) {
    // Non-c0 colourways (e.g. vle_sk_h c1) share bit-identical (7, 2) 1457-vertex geometry with c0/c2,
    // but palette differences can trip extra edge texels past the c0 red/green threshold.
    static constexpr std::array<uint32_t, 46> kCanonicalPrint = {
        102, 103, 108, 158, 160, 161, 172, 181, 183, 191, 195, 215, 216, 218, 221, 223,
        224, 236, 237, 238, 250, 259, 295, 304, 309, 311, 331, 337, 356, 357, 373, 375,
        376, 385, 390, 391, 400, 421, 440, 568, 596, 598, 614, 643, 669, 676};
    bool superset = (nv == 1457u && n_print > 46u);
    for (uint32_t vi : kCanonicalPrint) superset = superset && (printv[vi] != 0u);
    if (!superset) throw ConvertError("leisheet: expected 46 bikini print vertices");
    std::fill(printv.begin(), printv.end(), uint8_t{0});
    for (uint32_t vi : kCanonicalPrint) printv[vi] = 1u;
  }

  // Target union: printv OR (|az| in [115, 165] AND y in [-0.005, +0.035])
  std::vector<Vec3> TP;
  TP.reserve(160);
  for (uint32_t j = 0; j < nv; ++j) {
    const double aaz = std::fabs(AzDeg(P_bik[j]));
    const bool band = (aaz >= 115.0 && aaz <= 165.0 && P_bik[j][1] >= -0.005 && P_bik[j][1] <= 0.035);
    if (band || printv[j]) TP.push_back(P_bik[j]);
  }
  if (TP.size() < 100u) throw ConvertError("leisheet: hip6 target count < 100");
  return TP;
}

sheet::Shape FitHip6Shape(const std::vector<sheet::Shape>& shapes5, const std::map<int, sheet::BoneFrame>& OF,
                          const std::vector<std::vector<Vec3>>& ours, const std::vector<Vec3>& anchor,
                          const std::vector<Vec3>& E, const std::vector<Vec3>& TP) {
  constexpr double kNeedT = 0.005;
  constexpr double kNeedE = 0.0012;
  constexpr double kTie = 0.0002;
  static constexpr std::array<double, 5> kStep = {0.01, 0.01, 0.02, 0.01, 0.01};
  static constexpr std::array<std::array<double, 5>, 4> kStarts = {{
      {0.015, -0.11, 0.10, 0.03, 0.03},
      {0.012, -0.10, 0.12, 0.04, 0.025},
      {0.012, -0.08, 0.11, 0.045, 0.05},
      {0.0017, -0.0451, 0.1373, 0.1332, 0.0941},
  }};

  // fit_hip6_t5.py reads `old` decoded from the .cat (float32-rounded params of shapes5).
  std::vector<sheet::Shape> old = shapes5;
  std::array<Vec3, 5> old_origins{};
  for (size_t k = 0; k < 5; ++k) {
    for (size_t j = 0; j < 6; ++j) old[k].params[j] = static_cast<double>(num::PackF32(old[k].params[j]));
    const auto& bf = RequireFrame(OF, static_cast<int>(old[k].bone));
    if (!IsIdentityRot(bf.rot)) throw ConvertError("leisheet: expected identity bone frame in FitHip6Shape");
    old_origins[k] = bf.origin;
  }

  // NA = flattened ours (110) + anchor (22) = 132
  std::vector<Vec3> NA;
  NA.reserve(kNRows * kNCols + kNCols);
  for (size_t r = 0; r < kNRows; ++r)
    for (size_t c = 0; c < kNCols; ++c) NA.push_back(ours[r][c]);
  for (const auto& a : anchor) NA.push_back(a);
  if (E.size() != 1980u || NA.size() != 132u)
    throw ConvertError("leisheet: expected 1980 edge samples and 132 nodes+anchors");

  // 1106 unit-sphere samples U
  const auto th_all = num::NpLinspace(0.0, kPi, 25);
  const auto ph_all = num::NpLinspace(-kPi, kPi, 49);
  std::vector<Vec3> U;
  U.reserve(23 * 48 + 2);
  for (size_t ai = 1; ai + 1 < th_all.size(); ++ai) {
    const double sa = num::Sin(th_all[ai]);
    const double ca = num::Cos(th_all[ai]);
    for (size_t bi = 0; bi + 1 < ph_all.size(); ++bi) {
      U.push_back(Vec3{sa * num::Cos(ph_all[bi]), ca, sa * num::Sin(ph_all[bi])});
    }
  }
  U.push_back(Vec3{0.0, 1.0, 0.0});
  U.push_back(Vec3{0.0, -1.0, 0.0});

  // Precompute old standoff on TP + C9 control
  std::vector<double> old_tp(TP.size());
  double t_old_max = -kInf();
  for (size_t i = 0; i < TP.size(); ++i) {
    old_tp[i] = FastPointStandoffId(old, old_origins, TP[i]);
    t_old_max = (i == 0) ? old_tp[i] : NpMax2(t_old_max, old_tp[i]);
  }
  if (!(t_old_max > 0.0)) throw ConvertError("leisheet: C9 control failed (old five already cover target)");

  auto mk = [](std::span<const double> x) -> sheet::Shape {
    return sheet::Shape{static_cast<uint8_t>(kSheetBone), 4,
                        {0.0, x[0], x[1], std::fabs(x[2]), std::fabs(x[3]), std::fabs(x[4])}};
  };

  struct HipTerms {
    double tmax = 0.0;
    double emin = 0.0;
    double reach = 0.0;
    double spread = 0.0;
    double front = -kInf();
  };

  std::vector<double> pos_o(U.size());
  auto eval_terms = [&](const sheet::Shape& s) -> HipTerms {
    HipTerms d;
    double tmax = -kInf();
    for (size_t i = 0; i < TP.size(); ++i) {
      const double sd6 = sheet::ShapeSd(4, s.params, TP[i]);
      const double v = NpMin2(old_tp[i], sd6);
      tmax = (i == 0) ? v : NpMax2(tmax, v);
    }
    d.tmax = tmax;

    bool any_e = false;
    double e_edge = kInf();
    for (const auto& p : E) {
      const double sd = sheet::ShapeSd(4, s.params, p);
      e_edge = any_e ? NpMin2(e_edge, sd) : sd;
      any_e = true;
    }
    bool any_na = false;
    double e_na = kInf();
    for (const auto& p : NA) {
      const double sd = sheet::ShapeSd(4, s.params, p);
      e_na = any_na ? NpMin2(e_na, sd) : sd;
      any_na = true;
    }
    d.emin = NpMin2(e_edge, e_na);

    double reach = -kInf();
    bool any_front = false;
    double front = -kInf();
    for (size_t i = 0; i < U.size(); ++i) {
      const Vec3 surf{s.params[0] + U[i][0] * s.params[3], s.params[1] + U[i][1] * s.params[4],
                      s.params[2] + U[i][2] * s.params[5]};
      const double oi = FastPointStandoffId(old, old_origins, surf);
      reach = (i == 0) ? oi : NpMax2(reach, oi);
      pos_o[i] = Hinge0(oi);
      const int sec = sheet::SectorIndex(AzDeg(surf));
      if (sec == 0 || sec == 1 || sec == 7) {
        front = any_front ? NpMax2(front, oi) : oi;
        any_front = true;
      }
    }
    d.reach = reach;
    d.spread = num::NpMean1D(pos_o);
    d.front = front;
    return d;
  };

  auto cost = [&](std::span<const double> x) -> double {
    const HipTerms d = eval_terms(mk(x));
    const double hT = Hinge0(d.tmax + kNeedT + 1e-6);
    const double hE = Hinge0(kNeedE - d.emin);
    const double hF = Hinge0(d.front);
    return (((Hinge0(d.reach) + 0.5 * d.spread) + 50.0 * hT) + 50.0 * hE) + 50.0 * hF;
  };

  struct Cand {
    sheet::Shape s;
    HipTerms d;
    bool feas = false;
  };
  std::vector<Cand> cands;
  cands.reserve(kStarts.size());
  for (const auto& x0_arr : kStarts) {
    std::vector<double> x(x0_arr.begin(), x0_arr.end());
    for (int pass = 0; pass < 3; ++pass) {
      auto res = sheet::NelderMead(cost, x, kStep, 3000, 1e-14);
      x = std::move(res.x);
    }
    const sheet::Shape s = mk(x);
    const HipTerms d = eval_terms(s);
    const bool feas = (d.tmax <= -kNeedT && d.emin >= kNeedE && d.front <= 0.0 && std::isfinite(d.reach) &&
                       std::isfinite(d.spread));
    cands.push_back(Cand{s, d, feas});
  }

  std::vector<size_t> feas_idx;
  for (size_t i = 0; i < cands.size(); ++i)
    if (cands[i].feas) feas_idx.push_back(i);
  if (feas_idx.empty()) throw ConvertError("leisheet: FitHip6Shape found no feasible start");

  double rmin = cands[feas_idx[0]].d.reach;
  for (size_t i : feas_idx) rmin = NpMin2(rmin, cands[i].d.reach);

  size_t chosen = feas_idx[0];
  bool set_chosen = false;
  for (size_t i : feas_idx) {
    if (cands[i].d.reach <= rmin + kTie) {
      if (!set_chosen || cands[i].d.spread < cands[chosen].d.spread) {
        chosen = i;
        set_chosen = true;
      }
    }
  }

  const sheet::Shape& s6 = cands[chosen].s;
  if (!(s6.kind == 4 && s6.bone == kSheetBone && s6.params[0] == 0.0 && s6.params[3] > 0.0 && s6.params[4] > 0.0 &&
        s6.params[5] > 0.0)) {
    throw ConvertError("leisheet: FitHip6Shape shape assertion failed");
  }

  // Float32-rounded C-T check (ruling T1-a: <= -0.005 + 1e-6)
  sheet::Shape s6f = s6;
  for (size_t j = 0; j < 6; ++j) s6f.params[j] = static_cast<double>(num::PackF32(s6.params[j]));
  const HipTerms d6f = eval_terms(s6f);
  if (!(d6f.tmax <= -kNeedT + 1e-6)) throw ConvertError("leisheet: FitHip6Shape float32 C-T assertion failed");

  return s6;
}

// --------------------------------------------------------------------------------------------------------- Step 6
// Post-slim TrimUnderBand (retail_sheet.py lines 1263-1541).

core::Bytes TrimUnderBand(std::span<const uint8_t> tpr_bytes, const std::vector<Vec3>& row1, const Vec3& H_ours,
                          const std::set<int64_t>& static_objs) {
  const std::pair<int, int> band{kSheetObj, kMapDecl};
  if (static_objs.count(band.first)) throw ConvertError("leisheet: band object is in static copy set");
  for (const auto& u : kUnder) {
    if (static_objs.count(u.first)) throw ConvertError("leisheet: under-piece object is in static copy set");
  }

  const tpr::Xpr x = tpr::Xpr::Parse(tpr_bytes);
  if (!x.hs) throw ConvertError("leisheet: XPR missing header size");
  const auto users = x.OfType(tpr::MakeFourcc("USER"));
  if (users.size() < 4) throw ConvertError("leisheet: XPR missing USER chunks");
  const auto geo = tpr::ParseMdlGeo(x.res[users[1]].blob);
  const auto hie = tpr::ParseHie(x.res[users[3]].blob);
  const auto W = tpr::WorldMats(hie);
  std::map<int64_t, Vec3> joint;
  for (size_t i = 0; i < hie.size(); ++i) joint[hie[i].id] = Vec3{W[i][12], W[i][13], W[i][14]};
  const auto vbs = x.OfType(tpr::MakeFourcc("VBUF"));
  const auto ibs = x.OfType(tpr::MakeFourcc("IBUF"));

  // Build ordered list of pieces: [band] + kUnder + every F3 piece (deduped in insertion order)
  std::vector<std::pair<int, int>> piece_order;
  std::set<std::pair<int, int>> piece_seen;
  auto add_piece = [&](std::pair<int, int> pc) {
    if (piece_seen.insert(pc).second) piece_order.push_back(pc);
  };
  add_piece(band);
  for (const auto& u : kUnder) add_piece(u);
  for (size_t o = 0; o < geo.size(); ++o) {
    for (size_t k = 0; k < geo[o].decls.size(); ++k) {
      const auto& dc = geo[o].decls[k];
      const tpr::DeclElem* pe = nullptr;
      for (const auto& e : dc.elems) {
        if (e.a == 0 && e.e == 0 && e.f == 0) {
          pe = &e;
          break;
        }
      }
      if (pe) {
        const auto* dt = tpr::DtFind(pe->c);
        if (dt && dt->name == "F3") add_piece({static_cast<int>(o), static_cast<int>(k)});
      }
    }
  }

  struct PieceData {
    std::pair<int, int> key{};
    std::vector<Vec3> P;
    std::vector<size_t> offs;
    Vec3 own{};
  };
  const be::Reader trd(tpr_bytes);
  std::vector<PieceData> pcs;
  std::map<std::pair<int, int>, size_t> pcs_idx;
  pcs.reserve(piece_order.size());
  for (const auto& pc : piece_order) {
    const int obj = pc.first;
    const int k = pc.second;
    if (obj < 0 || static_cast<size_t>(obj) >= geo.size() || k < 0 ||
        static_cast<size_t>(k) >= geo[static_cast<size_t>(obj)].decls.size()) {
      throw ConvertError("leisheet: TrimUnderBand piece out of range");
    }
    const auto& dc = geo[static_cast<size_t>(obj)].decls[static_cast<size_t>(k)];
    const tpr::DeclElem* pe = nullptr;
    for (const auto& e : dc.elems) {
      if (e.a == 0 && e.e == 0 && e.f == 0) {
        pe = &e;
        break;
      }
    }
    if (!pe) throw ConvertError("leisheet: TrimUnderBand decl has no position element");
    const auto* dt = tpr::DtFind(pe->c);
    if (!dt || dt->name != "F3") throw ConvertError("leisheet: TrimUnderBand position format is not F3 (W4)");

    const uint32_t vb_i = dc.Vb();
    if (vb_i >= vbs.size()) throw ConvertError("leisheet: TrimUnderBand vb index OOB");
    const auto [base, vb_sz] = tpr::BufSpan(x.res[vbs[vb_i]].blob);
    (void)vb_sz;
    const uint32_t nv = dc.head[5];
    const uint32_t stride = dc.Stride();
    const uint64_t data_base = 12ull + uint64_t(*x.hs) + uint64_t(base);
    if (nv > 0u) {
      if (stride == 0u) throw ConvertError("leisheet: TrimUnderBand decl has zero stride");
      if (data_base > tpr_bytes.size() || uint64_t(pe->b) > tpr_bytes.size() - data_base ||
          tpr_bytes.size() - data_base - uint64_t(pe->b) < 12u ||
          uint64_t(nv - 1u) > (tpr_bytes.size() - data_base - uint64_t(pe->b) - 12u) / uint64_t(stride)) {
        throw ConvertError("leisheet: TrimUnderBand vertex count exceeds TPR size");
      }
    }

    const auto jit = joint.find(static_cast<int64_t>(obj));
    const Vec3 jpos = (jit != joint.end()) ? jit->second : Vec3{0.0, 0.0, 0.0};
    const Vec3 own = Sub(jpos, H_ours);

    PieceData pd;
    pd.key = pc;
    pd.own = own;
    pd.P.resize(nv);
    pd.offs.resize(nv);
    for (uint32_t j = 0; j < nv; ++j) {
      const uint64_t off = data_base + uint64_t(j) * uint64_t(stride) + uint64_t(pe->b);
      if (off > tpr_bytes.size() || tpr_bytes.size() - off < 12u)
        throw ConvertError("leisheet: TrimUnderBand vertex position OOB");
      pd.offs[j] = static_cast<size_t>(off);
      const Vec3 raw{trd.F32(static_cast<int64_t>(off)), trd.F32(static_cast<int64_t>(off + 4)),
                     trd.F32(static_cast<int64_t>(off + 8))};
      pd.P[j] = Add(raw, own);
    }
    pcs_idx[pc] = pcs.size();
    pcs.push_back(std::move(pd));
  }

  // band_from_rows (W1)
  const auto& PB = pcs[pcs_idx.at(band)].P;
  std::vector<double> caz(row1.size()), r1y(row1.size());
  for (size_t c = 0; c < row1.size(); ++c) {
    caz[c] = AzDeg(row1[c]);
    r1y[c] = row1[c][1];
  }
  std::vector<double> pb_az(PB.size());
  for (size_t i = 0; i < PB.size(); ++i) pb_az[i] = AzDeg(PB[i]);
  const std::vector<double> ry = num::NpInterpPeriodic360(pb_az, caz, r1y);
  std::vector<uint8_t> mask(PB.size(), 0);
  bool any_mask = false;
  double lower = kInf();
  double top = -kInf();
  for (size_t i = 0; i < PB.size(); ++i) {
    if (PB[i][1] > ry[i] + kRingGap) {
      mask[i] = 1;
      lower = any_mask ? NpMin2(lower, PB[i][1]) : PB[i][1];
      top = any_mask ? NpMax2(top, PB[i][1]) : PB[i][1];
      any_mask = true;
    }
  }
  if (!any_mask) throw ConvertError("leisheet: no band vertex above row 1");

  // band_faces
  const auto& bdc = geo[static_cast<size_t>(band.first)].decls[static_cast<size_t>(band.second)];
  if (bdc.head[2] >= ibs.size()) throw ConvertError("leisheet: band ib index OOB");
  const auto [ib_base, ib_sz] = tpr::BufSpan(x.res[ibs[bdc.head[2]]].blob);
  (void)ib_sz;
  const uint64_t o0 = 12ull + uint64_t(*x.hs) + uint64_t(ib_base);
  std::vector<std::array<Vec3, 3>> F;
  for (const auto& mesh : geo[static_cast<size_t>(band.first)].meshes) {
    const auto w = tpr::MeshWords(mesh);
    if (w.size() < 6 || w[2] != static_cast<uint32_t>(band.second)) continue;
    const std::vector<uint16_t> idx = trd.U16s(static_cast<int64_t>(o0 + 2ull * uint64_t(w[4])), w[5]);
    const auto tris = core::StripTris(idx);
    for (const auto& t : tris) {
      if (t[0] >= PB.size() || t[1] >= PB.size() || t[2] >= PB.size())
        throw ConvertError("leisheet: band triangle index OOB");
      if (mask[t[0]] && mask[t[1]] && mask[t[2]]) F.push_back({PB[t[0]], PB[t[1]], PB[t[2]]});
    }
  }
  if (F.empty()) throw ConvertError("leisheet: no band faces");

  // Rule pass
  struct RuleMove {
    std::pair<int, int> piece;
    size_t v = 0;
    double nx = 0.0;
    double nz = 0.0;
  };
  std::vector<RuleMove> rule;
  for (const auto& piece : kUnder) {
    const auto& P = pcs[pcs_idx.at(piece)].P;
    for (size_t i = 0; i < P.size(); ++i) {
      const double y = P[i][1];
      if (!(y > lower) || (y > top)) continue;
      const auto hits = sheet::RayHits(std::span<const Vec3>(&P[i], 1), F);
      const double rh = hits[0];
      if (std::isnan(rh)) continue;
      const double r = num::Hypot2(P[i][0], P[i][2]);
      if (!(r > 0.0) || !(r > rh - kTrimMargin)) continue;
      const double s = (rh - kTrimMargin) / r;
      rule.push_back(RuleMove{piece, i, P[i][0] * s, P[i][2] * s});
    }
  }

  // T4-C1 coincidence closure
  using Key = std::pair<std::pair<int, int>, size_t>;
  struct Claim {
    double nx = 0.0;
    double nz = 0.0;
  };
  std::map<Key, Claim> claim;
  for (const auto& rm : rule) {
    if (claim.count({rm.piece, rm.v})) continue;
    const Vec3& q = pcs[pcs_idx.at(rm.piece)].P[rm.v];
    for (const auto& pd : pcs) {
      for (size_t j = 0; j < pd.P.size(); ++j) {
        if (MaxAbs3(pd.P[j], q) <= kTrimCoincide) {
          if (static_objs.count(static_cast<int64_t>(pd.key.first))) {
            continue;
          } else if (pd.key == band) {
            throw ConvertError("leisheet: TrimUnderBand C1 coincident partner is a band vertex");
          } else {
            claim.try_emplace({pd.key, j}, Claim{rm.nx, rm.nz});
          }
        }
      }
    }
  }

  // Patch x and z bytes in-place in tpr_out
  core::Bytes out(tpr_bytes.begin(), tpr_bytes.end());
  struct MovedRec {
    int obj = 0;
    int decl = 0;
    size_t v = 0;
    Vec3 old_xyz{};
    Vec3 new_xyz{};
  };
  std::vector<MovedRec> moved;
  moved.reserve(claim.size());
  for (const auto& [key, cl] : claim) {
    const auto& pd = pcs[pcs_idx.at(key.first)];
    const size_t vi = key.second;
    const double y = pd.P[vi][1];
    if (!(lower < y && y <= top + kTrimCoincide))
      throw ConvertError("leisheet: TrimUnderBand coincident vertex outside band height");
    const size_t o = pd.offs[vi];
    be::PackIntoU32(out, static_cast<int64_t>(o), std::bit_cast<uint32_t>(num::PackF32(cl.nx - pd.own[0])));
    be::PackIntoU32(out, static_cast<int64_t>(o + 8), std::bit_cast<uint32_t>(num::PackF32(cl.nz - pd.own[2])));
    const be::Reader ord(out);
    const Vec3 got{ord.F32(static_cast<int64_t>(o)) + pd.own[0], ord.F32(static_cast<int64_t>(o + 4)) + pd.own[1],
                   ord.F32(static_cast<int64_t>(o + 8)) + pd.own[2]};
    moved.push_back(MovedRec{key.first.first, key.first.second, vi, pd.P[vi], got});
  }
  std::sort(moved.begin(), moved.end(), [](const MovedRec& a, const MovedRec& b) {
    if (a.obj != b.obj) return a.obj < b.obj;
    if (a.decl != b.decl) return a.decl < b.decl;
    return a.v < b.v;
  });

  // Coincident before -> coincident after
  for (size_t a = 0; a < moved.size(); ++a) {
    for (size_t b = 0; b < moved.size(); ++b) {
      if (MaxAbs3(moved[b].old_xyz, moved[a].old_xyz) <= kTrimCoincide) {
        if (!(MaxAbs3(moved[b].new_xyz, moved[a].new_xyz) <= kTrimCoincide))
          throw ConvertError("leisheet: TrimUnderBand coincident vertices split");
      }
    }
  }

  // Layering flip assertion (ruling T4-I1b)
  std::map<std::pair<int, int>, std::vector<Vec3>> ends;
  for (const auto& u : kUnder) ends[u] = pcs[pcs_idx.at(u)].P;
  for (const auto& m : moved) {
    auto it = ends.find({m.obj, m.decl});
    if (it != ends.end()) it->second[m.v] = m.new_xyz;
  }
  for (const auto& m : moved) {
    const Vec3& q0 = m.old_xyz;
    const double r0 = num::Hypot2(q0[0], q0[2]);
    const double r1 = num::Hypot2(m.new_xyz[0], m.new_xyz[2]);
    const double az0 = AzDeg(q0);
    for (const auto& pc : kUnder) {
      if (pc.first == m.obj && pc.second == m.decl) continue;
      const auto& P0 = pcs[pcs_idx.at(pc)].P;
      const auto& P1 = ends.at(pc);
      for (size_t j = 0; j < P0.size(); ++j) {
        const double daz = std::fabs(Wrap180(AzDeg(P0[j]) - az0));
        if (daz < kTrimLayerDeg && std::fabs(P0[j][1] - q0[1]) < kTrimLayerY && MaxAbs3(P0[j], q0) > kTrimCoincide &&
            num::Hypot2(P0[j][0], P0[j][2]) < r0) {
          const double gap = r1 - num::Hypot2(P1[j][0], P1[j][2]);
          if (!(gap > 0.0)) throw ConvertError("leisheet: TrimUnderBand layering flip");
        }
      }
    }
  }
  return out;
}

}  // namespace

void Apply(core::Bytes* tpr_bytes, core::Bytes* cat_bytes, std::span<const uint8_t> ref_tpr,
           std::span<const uint8_t> ref_cat, std::span<const uint8_t> coeff_cat) {
  if (!tpr_bytes || !cat_bytes) throw ConvertError("leisheet::Apply: null tpr_bytes or cat_bytes");

  // 1. Decode ref (lei02) and coeff source (aya04), verify (ring, axis, flags) match
  const sheet::Kind2Sheet ref = sheet::DecodeSheet(ref_cat, 0);
  if (ref.ring != 0) throw ConvertError("leisheet::Apply: reference sheet has open rows");
  const sheet::Kind2Sheet csrc = sheet::DecodeSheet(coeff_cat, 0);
  if (csrc.ring != ref.ring || csrc.axis != ref.axis || csrc.flags != ref.flags)
    throw ConvertError("leisheet::Apply: coeff_cat (ring, axis, flags) does not match ref_cat");

  // Load models & frames
  const auto ref_cat_sp = std::make_shared<const core::Bytes>(ref_cat.begin(), ref_cat.end());
  const auto suit_cat_sp = std::make_shared<const core::Bytes>(cat_bytes->begin(), cat_bytes->end());
  const core::Model ref_model = core::LoadModel("lei_ref", ref_tpr, ref_cat_sp);
  const core::Model suit_model = core::LoadModel("lei_suit", *tpr_bytes, suit_cat_sp);

  const Vec3 H_ref = JointOf(ref_model, kSheetBone);
  const Vec3 H_ours = JointOf(suit_model, kSheetBone);
  const auto RF = sheet::SheetFrames(ref_model, kSheetBone, /*add_virtual_thighs=*/true);
  const auto OF = sheet::SheetFrames(suit_model, kSheetBone, /*add_virtual_thighs=*/false);
  const auto ref_rows = sheet::SheetMeshRows(ref_model, ref, H_ref);

  // 2. Extract 5x22 strands from G1 MULTI_CLOTH
  const sheet::G1ClothData g1 = sheet::ReadG1Cloth(*cat_bytes);
  if (g1.obj_id != kSheetObj) throw ConvertError("leisheet::Apply: G1 GRID_WRITE object != 7");
  uint32_t stride = 0;
  const std::vector<Vec3> P_decl1 = sheet::DeclPositions(suit_model, kSheetObj, kMapDecl, H_ours, &stride);
  if (stride != kMapStride) throw ConvertError("leisheet::Apply: object 7 decl 1 stride != 60");

  const ExtractedStrands ex = ExtractStrands(g1, P_decl1, ref);
  const sheet::DerivedGeometry d02 = sheet::DeriveClosed(ref_rows);
  const sheet::DerivedGeometry dus = sheet::DeriveClosed(ex.rows);
  for (size_t c = 0; c < kNCols; ++c) {
    if (std::isnan(dus.anchor[c][0]) || std::isnan(dus.anchor[c][1]) || std::isnan(dus.anchor[c][2]))
      throw ConvertError("leisheet::Apply: NaN derived anchor");
  }
  const std::vector<Vec3> edges = sheet::EdgePoints(ex.rows, dus.anchor);

  // 3. Fit 5 shapes
  const std::vector<sheet::Shape> shapes5 =
      FitLei10Shapes(ref_model, ref, ref_rows, RF, suit_model, OF, H_ours, ex.rows, edges);

  // 4. Fit 6th hip shape
  const std::vector<Vec3> TP = CollectHip6Targets(suit_model, *tpr_bytes, H_ours);
  const sheet::Shape s6 = FitHip6Shape(shapes5, OF, ex.rows, dus.anchor, edges, TP);
  std::vector<sheet::Shape> shapes6 = shapes5;
  shapes6.push_back(s6);

  // 5. Build kind-2 sheet & patch cat_out
  sheet::Kind2Sheet s;
  s.ring = ref.ring;
  s.axis = ref.axis;
  s.bone = static_cast<uint8_t>(kSheetBone);
  s.b3 = ref.b3;
  s.obj = static_cast<uint16_t>(g1.obj_id);
  s.cols = static_cast<uint8_t>(kNCols);
  s.segs = static_cast<uint8_t>(kNRows + kSpareRows);
  s.split = ref.split;
  s.raw9_11 = ref.raw9_11;
  s.flags = ref.flags;
  s.coeff = csrc.coeff;
  s.end_entry_8b = ref.end_entry_8b;

  s.lateral.resize(kNRows + kSpareRows);
  for (size_t r = 0; r < kNRows; ++r) {
    const size_t mr = kRowMap[r];
    if (mr >= ref.lateral.size() || mr >= d02.lateral.size())
      throw ConvertError("leisheet::Apply: ref lateral shorter than ROW_MAP");
    s.lateral[r] = (ref.lateral[mr] * dus.lateral[r]) / d02.lateral[mr];
  }
  for (size_t sr = 0; sr < kSpareRows; ++sr) s.lateral[kNRows + sr] = s.lateral[kNRows - 1];
  s.segment = dus.segment;
  s.angle.assign(kNCols, -1);
  s.anchor = dus.anchor;
  s.shapes = std::move(shapes6);

  // Column-major offset groups (132 groups, 220 members) + vertex map words (1149 words) + V5 mesh check
  s.offsets.reserve(kNCols * (kNRows + kSpareRows));
  for (size_t c = 0; c < kNCols; ++c) {
    for (size_t r = 0; r < kNRows + kSpareRows; ++r) {
      if (r >= kNRows) {
        s.offsets.emplace_back();  // spare row: terminator only
        continue;
      }
      std::vector<Vec3> grp;
      grp.reserve(2);
      for (int k = 0; k < 2; ++k) {
        const int node = ex.ids[r][c][static_cast<size_t>(k)];
        const Vec3 q = (k == 0) ? ex.rows[r][c] : Add(ex.rows[r][c], ex.poffs[r][c]);
        std::vector<uint32_t> vs;
        for (const auto& [dk, byte_off] : g1.writes[static_cast<size_t>(node)]) {
          if (dk != kMapDecl || byte_off < 0 || (static_cast<uint32_t>(byte_off) % kMapStride) != 0u)
            throw ConvertError("leisheet::Apply: G1 write not a decl-1 vertex");
          vs.push_back(static_cast<uint32_t>(byte_off) / kMapStride);
        }
        std::sort(vs.begin(), vs.end());
        if (vs.empty()) throw ConvertError("leisheet::Apply: G1 node writes no vertex (V4)");

        // V5 mesh check
        double spread = 0.0;
        double dist = 0.0;
        for (uint32_t vi : vs) {
          if (vi >= P_decl1.size()) throw ConvertError("leisheet::Apply: vertex index OOB");
          spread = NpMax2(spread, NormRow3(Sub(P_decl1[vi], P_decl1[vs[0]])));
          dist = NpMax2(dist, NormRow3(Sub(P_decl1[vi], q)));
        }
        if (!(spread <= kMeshTol) || !(dist <= kMeshTol)) throw ConvertError("leisheet::Apply: V5 mesh check failed");

        grp.push_back((k == 0) ? Vec3{0.0, 0.0, 0.0} : ex.poffs[r][c]);
        for (size_t i = 0; i < vs.size(); ++i) {
          const uint32_t w = (static_cast<uint32_t>(kMapDecl) << 24) | (vs[i] * kMapStride) |
                             (i + 1 < vs.size() ? 1u : 0u);
          s.map_words.push_back(w);
        }
      }
      s.offsets.push_back(std::move(grp));
    }
  }

  core::Bytes cat_out = *cat_bytes;
  sheet::PatchCatWithSheet(&cat_out, s);
  if (sheet::DecodeSheet(cat_out, 0).map_words != s.map_words)
    throw ConvertError("leisheet::Apply: written kind-2 sheet round-trip map mismatch");

  // 6. Post-slim TrimUnderBand
  const std::set<int64_t> static_objs = sheet::CopyObjects(*cat_bytes);
  core::Bytes tpr_out = TrimUnderBand(*tpr_bytes, ex.rows[0], H_ours, static_objs);

  *tpr_bytes = std::move(tpr_out);
  *cat_bytes = std::move(cat_out);
}

}  // namespace doa4::suitconv::leisheet
