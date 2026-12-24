// Suit converter (X040 Task 7a): the chain port. See doa4_suitconv_chains.h. Line cites are the frozen snapshot's
// physics_spike/scripts/chain_port.py.

#include "doa4_suitconv_fp.h"

#include "doa4_suitconv_chains.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <tuple>

#include "doa4_suitconv_be.h"
#include "doa4_suitconv_num.h"
#include "doa4_suitconv_sort.h"

namespace doa4::suitconv::chains {

namespace c = core;
using c::Vec3;

namespace {

constexpr int kKind = 1;
constexpr int64_t kRec = 0x68;

std::string Hex(uint64_t v) {
  char b[24];
  std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v));
  return b;
}

uint8_t At(std::span<const uint8_t> d, int64_t o) {
  if (o < 0 || static_cast<uint64_t>(o) >= d.size()) c::Fail("IndexError: index out of range");
  return d[static_cast<size_t>(o)];
}
// _u32(d, o) = struct.unpack_from('>I', d, o)[0]
uint32_t U32(std::span<const uint8_t> d, int64_t o) {
  if (o < 0 || static_cast<uint64_t>(o) + 4 > d.size()) c::Fail("struct.error: unpack_from requires a buffer of 4 bytes");
  const uint8_t* p = d.data() + o;
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
// one '>f' word as the Python float it unpacks to
double F32(std::span<const uint8_t> d, int64_t o) { return static_cast<double>(std::bit_cast<float>(U32(d, o))); }
std::vector<uint8_t> Slice(std::span<const uint8_t> d, int64_t o, int64_t n) {
  if (o < 0 || static_cast<uint64_t>(o + n) > d.size()) c::Fail("IndexError: chain block past the end of the .cat");
  return std::vector<uint8_t>(d.begin() + o, d.begin() + o + n);
}
void PutU32(std::vector<uint8_t>& b, size_t o, uint64_t v) {
  if (v > 0xFFFFFFFFull) c::Fail("struct.error: argument out of range");
  if (o + 4 > b.size()) c::Fail("struct.error: pack_into requires a buffer of 4 bytes");
  b[o] = uint8_t(v >> 24), b[o + 1] = uint8_t(v >> 16), b[o + 2] = uint8_t(v >> 8), b[o + 3] = uint8_t(v);
}
void PutF32(std::vector<uint8_t>& b, size_t o, double v) { PutU32(b, o, std::bit_cast<uint32_t>(num::PackF32(v))); }
void AddU32(std::vector<uint8_t>& b, uint64_t v) {
  b.resize(b.size() + 4);
  PutU32(b, b.size() - 4, v);
}
void AddF32(std::vector<uint8_t>& b, double v) { AddU32(b, std::bit_cast<uint32_t>(num::PackF32(v))); }
void Pad16(std::vector<uint8_t>& b) { b.resize(b.size() + (16 - b.size() % 16) % 16, 0); }

// DOAX2_BONE: bone type -> DOAX2 body id (chain_port.py:232)
const int64_t* DoaxBone(int64_t bone) {
  static constexpr int64_t kIds[15] = {0, 1, 2, -1, -1, -1, 14, -1, 18, -1, -1, -1, 33, -1, 37};
  return bone >= 0 && bone < 15 && kIds[bone] >= 0 ? &kIds[bone] : nullptr;
}
int64_t DoaxBoneAt(int64_t bone) {
  const int64_t* id = DoaxBone(bone);
  if (!id) c::Fail("KeyError: " + std::to_string(bone));
  return *id;
}

// Python's int() of an ASCII token (no sign or space handling beyond int's: the fix table holds digits only).
int64_t PyInt(const std::string& s) {
  if (s.empty() || s.find_first_not_of("0123456789") != std::string::npos)
    c::Fail("ValueError: invalid literal for int() with base 10: '" + s + "'");
  return std::stoll(s);
}

// a.port_chains: "" (the bare flag) = 'all' = None; else {int(v) for v in s.split(',') if v}
std::optional<std::set<int64_t>> ParseOnly(const char* only) {
  if (!only || !*only) return std::nullopt;
  std::set<int64_t> out;
  std::string s(only), cur;
  for (size_t i = 0; i <= s.size(); ++i) {
    if (i == s.size() || s[i] == ',') {
      if (!cur.empty()) out.insert(PyInt(cur));
      cur.clear();
    } else {
      cur += s[i];
    }
  }
  return out;
}

const tpr::Decl& DeclAt(const std::vector<tpr::ObjGeo>& geo, int64_t o, int64_t k) {
  if (o < 0 || static_cast<size_t>(o) >= geo.size() || k < 0 || static_cast<size_t>(k) >= geo[o].decls.size())
    c::Fail("IndexError: list index out of range");
  return geo[o].decls[k];
}
// p.decl_src.stride: the part's source decl in its own model
uint32_t SrcStride(const c::Part& p) {
  if (!p.model) c::Fail("AttributeError: 'NoneType' object has no attribute 'decl_src'");
  return DeclAt(p.model->geo, p.obj_id, p.decl_index).Stride();
}

// _translation(p) (:218-229): raises when the part moved by more than a translation (spread of verts - srcv >= 0.5 mm).
// The mean it returns feeds the report only, so it is not computed. A NaN anywhere makes numpy's spread NaN: no raise.
void Translation(const c::Part& p) {
  const size_t n = std::min(p.verts.size(), p.srcv.size());
  if (n == 0) c::Fail("ValueError: zero-size array to reduction operation maximum which has no identity");
  double spread = 0.0;
  bool nan = false;
  for (int k = 0; k < 3; ++k) {
    double lo = 0.0, hi = 0.0;
    for (size_t i = 0; i < n; ++i) {
      const double d = p.verts[i].pos[k] - p.srcv[i].pos[k];
      if (std::isnan(d)) nan = true;
      if (i == 0 || d < lo) lo = d;
      if (i == 0 || d > hi) hi = d;
    }
    spread = std::max(spread, hi - lo);
  }
  if (!nan && spread >= 0.0005)
    c::Fail("AssertionError: ('rule T1: the accessory moved by more than a translation', " + c::ReprD(spread) + ")");
}

// _jac (:235-237) is chains::Jac in doa4_suitconv_chains.h (X040 Task 8: shared with rule H3, one definition).

// _cap_point(k, axial, a1, a2) (:252-255)
Vec3 CapPoint(int64_t k, double axial, double a1, double a2) {
  return k == 0 ? Vec3{axial, a2, a1} : (k == 1 ? Vec3{a1, axial, a2} : Vec3{a1, a2, axial});
}

void AddShape(std::vector<uint8_t>& out, int bone, int typ, const std::array<double, 6>& vals) {
  out.push_back(static_cast<uint8_t>(bone));
  out.push_back(static_cast<uint8_t>(typ));
  out.push_back(0);
  out.push_back(0);
  for (double v : vals) AddF32(out, v);
}

// Retarget one collision shape (types 1..4) on a standard DOAX2 bone into the DOA4 bone's frame.
std::array<double, 6> PortStandardShape(int bone, int typ, const std::array<double, 6>& a, const c::Model& body,
                                        const c::Maps& maps, const c::PyDict<int64_t, Vec3>& bind4,
                                        const c::PyDict<int64_t, int64_t>& chan2id) {
  const int64_t did = DoaxBoneAt(bone);
  const c::RetargetMap& f = maps.At(did);
  const Vec3 o2 = body.joint.At(did);
  const Vec3 o4 = bind4.At(chan2id.At(0x9000 + bone));
  if (typ == 3 || typ == 4) {  // _shape_model: centre + origin, radii
    const Vec3 rad = typ == 3 ? Vec3{a[3], a[3], a[3]} : Vec3{a[3], a[4], a[5]};
    const Vec3 g{a[0] + o2[0], a[1] + o2[1], a[2] + o2[2]};
    const std::array<Vec3, 3> J = Jac(f, g);
    const Vec3 c4 = f(g);
    double sq[9], cn[3];
    for (int r = 0; r < 3; ++r)
      for (int k = 0; k < 3; ++k) sq[3 * r + k] = J[r][k] * J[r][k];
    num::NpSumAxis0(sq, 3, cn);  // np.linalg.norm(J, axis=0) = sqrt(add.reduce(J*J, axis=0))
    Vec3 r4;
    for (int k = 0; k < 3; ++k) r4[k] = rad[k] * std::sqrt(cn[k]);
    if (typ == 3) {
      const double m = num::NpMean1D(r4);
      r4 = {m, m, m};
    }
    const Vec3 loc{c4[0] - o4[0], c4[1] - o4[1], c4[2] - o4[2]};
    return typ == 3 ? std::array<double, 6>{loc[0], loc[1], loc[2], r4[0], 0.0, 0.0}
                    : std::array<double, 6>{loc[0], loc[1], loc[2], r4[0], r4[1], r4[2]};
  }
  if (typ == 1) {  // axis-aligned box: [x0, x1, y0, y1, z0, z1]
    bool box_ok = true;
    for (double v : a) box_ok = box_ok && std::isfinite(v);
    box_ok = box_ok && a[0] <= a[1] && a[2] <= a[3] && a[4] <= a[5];
    c::Assert(box_ok, "('rule T1: invalid box collider bounds', " + c::ReprD(a[0]) + ", " + c::ReprD(a[1]) + ", " +
                          c::ReprD(a[2]) + ", " + c::ReprD(a[3]) + ", " + c::ReprD(a[4]) + ", " + c::ReprD(a[5]) +
                          ")");
    const Vec3 cen{(a[0] + a[1]) * 0.5, (a[2] + a[3]) * 0.5, (a[4] + a[5]) * 0.5};
    const Vec3 h{(a[1] - a[0]) * 0.5, (a[3] - a[2]) * 0.5, (a[5] - a[4]) * 0.5};
    const Vec3 g{cen[0] + o2[0], cen[1] + o2[1], cen[2] + o2[2]};
    const std::array<Vec3, 3> J = Jac(f, g);
    const Vec3 c4 = f(g);
    double sq[9], cn[3];
    for (int r = 0; r < 3; ++r)
      for (int k = 0; k < 3; ++k) sq[3 * r + k] = J[r][k] * J[r][k];
    num::NpSumAxis0(sq, 3, cn);  // np.linalg.norm(J, axis=0) = sqrt(add.reduce(J*J, axis=0))
    Vec3 h4;
    for (int k = 0; k < 3; ++k) h4[k] = h[k] * std::sqrt(cn[k]);
    const Vec3 loc{c4[0] - o4[0], c4[1] - o4[1], c4[2] - o4[2]};
    return std::array<double, 6>{loc[0] - h4[0], loc[0] + h4[0], loc[1] - h4[1], loc[1] + h4[1], loc[2] - h4[2],
                                 loc[2] + h4[2]};
  }
  // assert typ == 2 and int(a[0]) in (0, 1, 2) (:247); int() truncates toward zero
  bool ok = typ == 2;
  int64_t k = 0;
  if (ok) {
    if (!std::isfinite(a[0])) c::Fail("ValueError: cannot convert float NaN or infinity to integer");
    k = static_cast<int64_t>(a[0]);
    ok = k == 0 || k == 1 || k == 2;
  }
  c::Assert(ok, "('rule T1: shape type not ported', " + std::to_string(typ) + ", " + c::ReprD(a[0]) + ")");
  const Vec3 c0 = CapPoint(k, a[4], a[1], a[2]), c1 = CapPoint(k, a[5], a[1], a[2]);
  const Vec3 g0{c0[0] + o2[0], c0[1] + o2[1], c0[2] + o2[2]}, g1{c1[0] + o2[0], c1[1] + o2[1], c1[2] + o2[2]};
  const int kx = static_cast<int>(k);
  int oth[2], m = 0;
  for (int i = 0; i < 3; ++i)
    if (i != kx) oth[m++] = i;
  const Vec3 e0 = f(g0), e1 = f(g1);
  const std::array<Vec3, 3> J = Jac(f, Vec3{(g0[0] + g1[0]) / 2, (g0[1] + g1[1]) / 2, (g0[2] + g1[2]) / 2});
  double n[2];
  for (int t = 0; t < 2; ++t) {
    const double col[3] = {J[0][oth[t]], J[1][oth[t]], J[2][oth[t]]};
    n[t] = std::sqrt(num::NpDotFused(col, col, 3));  // np.linalg.norm of a 1-D vector: sqrt(x.dot(x))
  }
  const double r4 = a[3] * ((n[0] + n[1]) / 2);
  const double dx = e1[oth[0]] - e0[oth[0]], dy = e1[oth[1]] - e0[oth[1]];
  const double tilt = std::sqrt(dx * dx + dy * dy);  // np.hypot, an assert input only
  c::Assert(tilt < 0.01, "('rule T1: a ported capsule tilts', " + c::ReprD(tilt) + ")");
  Vec3 m0{(e0[0] + e1[0]) / 2, (e0[1] + e1[1]) / 2, (e0[2] + e1[2]) / 2}, m1 = m0;
  m0[kx] = e0[kx];  // (np.array(f(g[0])))[kx]: the same call as e0
  m1[kx] = e1[kx];
  const Vec3 l0{m0[0] - o4[0], m0[1] - o4[1], m0[2] - o4[2]}, l1{m1[0] - o4[0], m1[1] - o4[1], m1[2] - o4[2]};
  const double a1 = kx == 0 ? l0[2] : l0[0], a2 = kx == 0 ? l0[1] : (kx == 1 ? l0[2] : l0[1]);
  return {static_cast<double>(kx), a1, a2, r4, l0[kx], l1[kx]};
}

// port_shapes(...) (:294-333) without its report: each shape through the retarget map of its bone, radii by the map's
// local stretch, in the DOA4 bone's frame; the list ends with a 0x1C-byte entry whose type byte is 0xFF.
std::vector<uint8_t> PortShapes(const std::vector<std::vector<uint8_t>>& entries, const c::Model& body, const c::Maps& maps,
                                const c::PyDict<int64_t, Vec3>& bind4, const c::PyDict<int64_t, int64_t>& chan2id) {
  std::vector<uint8_t> out;
  for (const std::vector<uint8_t>& ent : entries) {
    const int bone = ent.at(0);
    const int typ = ent.at(1);
    std::array<double, 6> a;
    for (int i = 0; i < 6; ++i) a[i] = F32(ent, 4 + 4 * i);
    AddShape(out, bone, typ, PortStandardShape(bone, typ, a, body, maps, bind4, chan2id));
  }
  out.push_back(0);
  out.push_back(0xFF);
  out.resize(out.size() + 0x1A, 0);
  return out;
}

// Virtual thigh frame (bone 0x82 = R thigh 6->7, 0x86 = L thigh 12->13), matching sheet::SheetFrames.
struct VThighFrame {
  Vec3 origin{};
  Vec3 x{1.0, 0.0, 0.0};
  Vec3 y{};
  Vec3 z{};
};

VThighFrame MakeVThighFrame(const Vec3& hip, const Vec3& knee) {
  const Vec3 d{knee[0] - hip[0], knee[1] - hip[1], knee[2] - hip[2]};
  const double n = std::sqrt(num::NpDotFused(d.data(), d.data(), 3));
  c::Assert(n > 0.0 && std::isfinite(n), "rule T1: degenerate virtual thigh axis");
  VThighFrame f;
  f.origin = hip;
  f.z = {d[0] / n, d[1] / n, d[2] / n};
  f.y = {f.z[1] * f.x[2] - f.z[2] * f.x[1], f.z[2] * f.x[0] - f.z[0] * f.x[2], f.z[0] * f.x[1] - f.z[1] * f.x[0]};
  return f;
}

Vec3 VThighLocalToWorld(const VThighFrame& f, double lx, double ly, double lz) {
  const double xz = num::NpDotFused(f.x.data(), f.z.data(), 3);
  const double yy = num::NpDotFused(f.y.data(), f.y.data(), 3);
  c::Assert(yy > 1e-12 && std::isfinite(yy), "rule T1: degenerate virtual thigh basis");
  const double a = (lx - xz * lz) / yy;
  const double b = ly / yy;
  const double cc = (lz - xz * lx) / yy;
  return {f.origin[0] + a * f.x[0] + b * f.y[0] + cc * f.z[0],
          f.origin[1] + a * f.x[1] + b * f.y[1] + cc * f.z[1],
          f.origin[2] + a * f.x[2] + b * f.y[2] + cc * f.z[2]};
}

Vec3 VThighWorldToLocal(const VThighFrame& f, const Vec3& p) {
  const Vec3 d{p[0] - f.origin[0], p[1] - f.origin[1], p[2] - f.origin[2]};
  return {num::NpDotFused(d.data(), f.x.data(), 3), num::NpDotFused(d.data(), f.y.data(), 3),
          num::NpDotFused(d.data(), f.z.data(), 3)};
}

std::vector<sheet::Shape> PortSheetShapes(const std::vector<sheet::Shape>& in_shapes, const c::Model& body,
                                          const c::Maps& maps, const c::PyDict<int64_t, Vec3>& bind4,
                                          const c::PyDict<int64_t, int64_t>& chan2id, double thigh_margin) {
  bool has_rear_glute = false;
  for (const sheet::Shape& s : in_shapes) {
    if ((s.bone == 130 || s.bone == 134) && s.kind == 7 && s.params[1] < 0.0) {
      has_rear_glute = true;
      break;
    }
  }
  std::vector<sheet::Shape> out;
  out.reserve(in_shapes.size());
  for (const sheet::Shape& sh : in_shapes) {
    if (sh.bone == 23) {
      // DOAX2 waist/abdomen ellipsoid (body id 40): port onto DOA4 pelvis (bone 2) when the waist joint/map exists,
      // otherwise drop (DOA4 retail kind-2 sheet bone tables have no bone 23).
      if (sh.kind != 4 || !body.joint.Contains(40) || !maps.maps.Contains(40) || !chan2id.Contains(0x9002)) continue;
      const c::RetargetMap& f = maps.At(40);
      const Vec3 o2 = body.joint.At(40);
      const Vec3 o4 = bind4.At(chan2id.At(0x9002));
      const Vec3 rad{sh.params[3], sh.params[4], sh.params[5]};
      const Vec3 g{sh.params[0] + o2[0], sh.params[1] + o2[1], sh.params[2] + o2[2]};
      const std::array<Vec3, 3> J = Jac(f, g);
      const Vec3 c4 = f(g);
      double sq[9], cn[3];
      for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 3; ++k) sq[3 * r + k] = J[r][k] * J[r][k];
      num::NpSumAxis0(sq, 3, cn);
      Vec3 r4;
      for (int k = 0; k < 3; ++k) r4[k] = rad[k] * std::sqrt(cn[k]);
      sheet::Shape ns;
      ns.bone = 2;
      ns.kind = 4;
      ns.params = {c4[0] - o4[0], c4[1] - o4[1], c4[2] - o4[2], r4[0], r4[1], r4[2]};
      out.push_back(ns);
      continue;
    }
    if ((sh.bone == 130 || sh.bone == 134) && sh.kind == 7) {
      const bool right = (sh.bone == 130);
      const int64_t hip_did = right ? 14 : 33;
      const int64_t knee_did = right ? 17 : 36;
      const int64_t hip_code = right ? 0x9006 : 0x900C;
      const int64_t knee_code = right ? 0x9007 : 0x900D;
      const VThighFrame vf2 = MakeVThighFrame(body.joint.At(hip_did), body.joint.At(knee_did));
      const VThighFrame vf4 = MakeVThighFrame(bind4.At(chan2id.At(hip_code)), bind4.At(chan2id.At(knee_code)));
      const c::RetargetMap& f = maps.At(hip_did);
      // kind 7 (tapered-Z capsule): [lx, ly, r0, r1, z0, z1] matching sheet::ShapeSd.
      const Vec3 g0 = VThighLocalToWorld(vf2, sh.params[0], sh.params[1], sh.params[4]);
      const Vec3 g1 = VThighLocalToWorld(vf2, sh.params[0], sh.params[1], sh.params[5]);
      const Vec3 l0 = VThighWorldToLocal(vf4, f(g0));
      const Vec3 l1 = VThighWorldToLocal(vf4, f(g1));
      const double yn = std::sqrt(num::NpDotFused(vf2.y.data(), vf2.y.data(), 3));
      const Vec3 yu{vf2.y[0] / yn, vf2.y[1] / yn, vf2.y[2] / yn};
      auto radius_scale = [&](const Vec3& gp) {
        const std::array<Vec3, 3> J = Jac(f, gp);
        Vec3 jx{}, jy{};
        for (int r = 0; r < 3; ++r) {
          jx[r] = num::NpDotFused(J[r].data(), vf2.x.data(), 3);
          jy[r] = num::NpDotFused(J[r].data(), yu.data(), 3);
        }
        const double nx = std::sqrt(num::NpDotFused(jx.data(), jx.data(), 3));
        const double ny = std::sqrt(num::NpDotFused(jy.data(), jy.data(), 3));
        return (nx + ny) * 0.5;
      };
      // Center DOAX2's forward-shifted main thigh capsules (ly > 0, r0 >= 0.08) on the bone axis (ly = 0, matching
      // retail DOA4 kas01 +0.001) and add 8 mm radial margin so both front and back thighs have 13..23 mm clearance
      // while tapering inward (r1 <= r0 * 0.94) to keep the lower skirt hem swinging freely. Preserve rear glute
      // capsules (ly <= 0 or small radius, e.g. vks_hn_d) at their retargeted center and radii.
      const bool main_thigh = sh.params[1] > 0.0 && sh.params[2] >= 0.08;
      sheet::Shape ns;
      ns.bone = sh.bone;
      ns.kind = 7;
      if (main_thigh) {
        if (has_rear_glute) {
          // Sheer low-rise wrap skirt with rear glute capsules (vks_hn_d): avoid +8 mm upper-hip bloat and start the
          // main thigh capsule below the hip shelf (z0 >= 0.080, ly = +0.004, r1 <= r0 * 0.92) so the upper hip
          // drapes naturally (~5 mm off skin instead of a 38 mm boxy shelf) while keeping full front/back thigh
          // clearance (skin_max = -3.3 mm).
          const double r0 = sh.params[2] * radius_scale(g0);
          const double r1 = std::min(sh.params[3] * radius_scale(g1), r0 * 0.92);
          const double z0 = std::max(l0[2], 0.080);
          ns.params = {(l0[0] + l1[0]) * 0.5, 0.004, r0, r1, z0, l1[2]};
        } else {
          const double r0 = sh.params[2] * radius_scale(g0) + thigh_margin;
          const double r1 = std::min(sh.params[3] * radius_scale(g1), r0 * 0.94);
          ns.params = {(l0[0] + l1[0]) * 0.5, 0.0, r0, r1, l0[2], l1[2]};
        }
      } else {
        const double r0 = sh.params[2] * radius_scale(g0);
        const double r1 = sh.params[3] * radius_scale(g1);
        ns.params = {(l0[0] + l1[0]) * 0.5, (l0[1] + l1[1]) * 0.5, r0, r1, l0[2], l1[2]};
      }
      out.push_back(ns);
      continue;
    }
    sheet::Shape ns;
    ns.bone = sh.bone;
    ns.kind = sh.kind;
    ns.params = PortStandardShape(sh.bone, sh.kind, sh.params, body, maps, bind4, chan2id);
    // Add the same +8 mm radial margin to standard bone-6/12 vertical thigh capsules (e.g. vht_sk_b, vle_on_f)
    // as kind-7 virtual thigh capsules above so DOA4's front thigh skin stays 4..6 mm inside the skirt collider.
    if ((ns.bone == 6 || ns.bone == 12) && ns.kind == 2 && ns.params[0] == 1.0) {
      ns.params[3] += thigh_margin;
    }
    out.push_back(ns);
  }
  return out;
}

sheet::Kind2Sheet BuildOneSheet(const SheetEntry& e, const std::vector<std::optional<c::Object>>& objects,
                                const std::vector<tpr::ObjGeo>& geos, const c::PyDict<int64_t, Vec3>& bind4,
                                const c::PyDict<int64_t, int64_t>& chan2id, const c::Model& body,
                                const c::Maps& maps, const SheetTuning& tuning) {
  if (e.oid < 0 || static_cast<size_t>(e.oid) >= objects.size() || !objects[e.oid])
    c::Fail("TypeError: 'NoneType' object is not subscriptable");
  const c::Object& ob = *objects[e.oid];
  c::Assert(ob.pal.empty(), "('rule T1: sheet target object is not rigid', " + std::to_string(e.oid) + ")");
  c::Assert(e.oid >= 0 && e.oid <= 0xFFFF, "('rule T1: sheet object id out of range', " + std::to_string(e.oid) + ")");

  // Resolve live decl indices in objects[e.oid]->ps and verify writable decls.
  std::vector<std::tuple<int64_t, int64_t, const c::Part*, uint64_t, uint64_t>> live;
  for (const auto& [k_src, pp] : e.kmap) {
    const auto it = std::find(ob.ps.begin(), ob.ps.end(), pp);
    c::Assert(it != ob.ps.end(), "('rule T1: sheet part missing from object', " + std::to_string(e.oid) + ")");
    const int64_t kk = it - ob.ps.begin();
    c::Assert(kk >= 0 && kk < 128, "('rule T1: sheet decl out of range', " + std::to_string(kk) + ")");
    const tpr::Decl& dc = DeclAt(geos, e.oid, kk);
    c::Assert(dc.head[8] == 1, "('rule T1: sheet decl is not writable', " + std::to_string(e.oid) + ", " +
                                   std::to_string(kk) + ")");
    const uint64_t sstride = SrcStride(*pp);
    if (sstride == 0) c::Fail("ZeroDivisionError: integer modulo by zero");
    live.emplace_back(k_src, kk, pp, sstride, dc.Stride());
  }

  sheet::Kind2Sheet out = e.s;
  out.obj = static_cast<uint16_t>(e.oid);
  // Rewrite map_words and record per-run vertex references for computing DOA4 rows.
  std::vector<std::vector<std::pair<const c::Part*, uint64_t>>> runs;
  std::vector<std::pair<const c::Part*, uint64_t>> cur_run;
  out.map_words.clear();
  out.map_words.reserve(e.s.map_words.size());
  for (uint32_t w : e.s.map_words) {
    if (w == 0xFFFFFFFFu) {
      out.map_words.push_back(w);
      break;
    }
    const int64_t ks = (w >> 24) & 0x7F;
    const uint32_t cont = w & 1u;
    const uint64_t off = w & 0xFFFFFEu;
    const auto it = std::find_if(live.begin(), live.end(), [&](const auto& t) { return std::get<0>(t) == ks; });
    if (it == live.end()) c::Fail("KeyError: " + std::to_string(ks));
    const auto [k_src_, kk, pp, sstride, dstride] = *it;
    (void)k_src_;
    c::Assert(off % sstride == 0, "('rule T1: sheet map word not at a vertex start', '" + Hex(w) + "')");
    const uint64_t vi = off / sstride;
    c::Assert(vi < pp->verts.size(), "('rule T1: sheet map vertex out of range', " + std::to_string(vi) + ")");
    const uint64_t doff = vi * dstride;
    c::Assert(doff <= 0xFFFFFEu && (doff & 1u) == 0, "('rule T1: sheet map byte offset invalid', " + std::to_string(doff) + ")");
    out.map_words.push_back((static_cast<uint32_t>(kk) << 24) | static_cast<uint32_t>(doff) | cont);
    cur_run.emplace_back(pp, vi);
    if (cont == 0u) {
      runs.push_back(std::move(cur_run));
      cur_run.clear();
    }
  }
  c::Assert(cur_run.empty(), "rule T1: sheet vertex map ends inside a run");

  // Reconstruct converted DOA4 (and source DOAX2, when srcv is populated) mesh rows in the sheet bone's frame.
  const size_t cols = out.cols, segs = out.segs, ng = cols * segs;
  const Vec3 H = bind4.At(e.frame);
  const int64_t did = DoaxBoneAt(out.bone);
  const bool have_srcv = body.joint.Contains(did) && [&]() {
    for (const auto& [k_src_, kk_, pp, ss_, ds_] : live) {
      (void)k_src_;
      (void)kk_;
      (void)ss_;
      (void)ds_;
      if (!pp->has_srcv || pp->srcv.size() != pp->verts.size()) return false;
    }
    return true;
  }();
  const Vec3 o2 = have_srcv ? body.joint.At(did) : Vec3{0.0, 0.0, 0.0};
  std::vector<std::vector<Vec3>> rows(segs, std::vector<Vec3>(cols));
  std::vector<std::vector<Vec3>> src_rows(segs, std::vector<Vec3>(cols));
  const bool has_off = !out.offsets.empty();
  c::Assert(!has_off || out.offsets.size() == ng, "rule T1: sheet offsets size != cols * segs");
  size_t mem_cursor = 0;
  for (size_t gi = 0; gi < ng; ++gi) {
    const size_t col = gi / segs, row = gi % segs;
    std::vector<std::pair<size_t, Vec3>> picks;
    if (has_off) {
      const auto& grp = out.offsets[gi];
      const size_t base_m = mem_cursor;
      for (const Vec3& ov : grp) {
        if (ov[0] == 0.0 && ov[1] == 0.0 && ov[2] == 0.0) picks.emplace_back(mem_cursor, Vec3{0.0, 0.0, 0.0});
        ++mem_cursor;
      }
      if (picks.empty()) {
        for (size_t mi = 0; mi < grp.size(); ++mi) picks.emplace_back(base_m + mi, grp[mi]);
      }
    } else {
      picks.emplace_back(gi, Vec3{0.0, 0.0, 0.0});
    }
    std::vector<double> flat, src_flat;
    for (const auto& [mi, ov] : picks) {
      c::Assert(mi < runs.size(), "rule T1: sheet member index past vertex map");
      for (const auto& [pp, vi] : runs[mi]) {
        const Vec3& pos = pp->verts[vi].pos;
        flat.push_back(pos[0] - H[0] - ov[0]);
        flat.push_back(pos[1] - H[1] - ov[1]);
        flat.push_back(pos[2] - H[2] - ov[2]);
        if (have_srcv) {
          const Vec3& spos = pp->srcv[vi].pos;
          src_flat.push_back(spos[0] - o2[0] - ov[0]);
          src_flat.push_back(spos[1] - o2[1] - ov[1]);
          src_flat.push_back(spos[2] - o2[2] - ov[2]);
        }
      }
    }
    c::Assert(!flat.empty(), "rule T1: sheet node has no mapped vertices");
    double mean3[3] = {0.0, 0.0, 0.0};
    num::NpMeanAxis0(flat, 3, std::span<double>(mean3, 3));
    c::Assert(std::isfinite(mean3[0]) && std::isfinite(mean3[1]) && std::isfinite(mean3[2]),
              "rule T1: non-finite sheet mesh row position");
    rows[row][col] = {mean3[0], mean3[1], mean3[2]};
    if (have_srcv) {
      double smean3[3] = {0.0, 0.0, 0.0};
      num::NpMeanAxis0(src_flat, 3, std::span<double>(smean3, 3));
      src_rows[row][col] = {smean3[0], smean3[1], smean3[2]};
    }
  }

  // Recompute non-zero pleat/fold offsets directly from the converted DOA4 vertices so bind-pose (node + offset) matches
  // the retargeted mesh exactly (0.000 mm) instead of keeping unscaled DOAX2 offset vectors.
  if (has_off) {
    size_t mc = 0;
    for (size_t gi = 0; gi < ng; ++gi) {
      const size_t col = gi / segs, row = gi % segs;
      auto& grp = out.offsets[gi];
      for (Vec3& ov : grp) {
        const size_t mi = mc++;
        if (ov[0] == 0.0 && ov[1] == 0.0 && ov[2] == 0.0) continue;
        c::Assert(mi < runs.size(), "rule T1: sheet member index past vertex map");
        std::vector<double> flat;
        for (const auto& [pp, vi] : runs[mi]) {
          const Vec3& pos = pp->verts[vi].pos;
          flat.push_back(pos[0] - H[0]);
          flat.push_back(pos[1] - H[1]);
          flat.push_back(pos[2] - H[2]);
        }
        if (flat.empty()) continue;
        double m3[3] = {0.0, 0.0, 0.0};
        num::NpMeanAxis0(flat, 3, std::span<double>(m3, 3));
        c::Assert(std::isfinite(m3[0]) && std::isfinite(m3[1]) && std::isfinite(m3[2]),
                  "rule T1: non-finite recomputed sheet offset");
        ov = {m3[0] - rows[row][col][0], m3[1] - rows[row][col][1], m3[2] - rows[row][col][2]};
      }
    }
  }

  const sheet::DerivedGeometry dg = (out.ring == 0) ? sheet::DeriveClosed(rows) : sheet::DeriveOpen(rows);
  std::optional<sheet::DerivedGeometry> src_dg;
  if (have_srcv) src_dg = (out.ring == 0) ? sheet::DeriveClosed(src_rows) : sheet::DeriveOpen(src_rows);
  if (!out.lateral.empty()) {
    for (size_t r = 0; r < out.lateral.size(); ++r) {
      double v = dg.lateral[r];
      if (src_dg && src_dg->lateral[r] > 1e-9 && e.s.lateral[r] > 0.0) {
        v = e.s.lateral[r] * (dg.lateral[r] / src_dg->lateral[r]);
      }
      // Retail DOA4 closed-ring pleated skirts (e.g., kas01) keep lateral ~96-98% of max rest chord so the ring
      // does not cinch drum-tight and pleats can sway and flare fluidly under movement load.
      if (!tuning.authored && out.ring == 0 && out.bone == 2) v = std::max(v, dg.lateral[r] * 0.98);
      c::Assert(std::isfinite(v), "rule T1: non-finite derived sheet lateral");
      out.lateral[r] = v;
    }
  }
  if (!tuning.authored && out.ring == 0 && out.bone == 2 && (!out.offsets.empty() || (out.coeff[2] >= 0.4 && out.coeff[0] >= 0.01))) {
    // Match retail DOA4 pleated/flowy skirt fluidity (kas01 radial flare 0.020, slightly livelier inertia & per-frame
    // step), while preserving fitted tight mini-skirts (coeff[2] < 0.4, e.g. vht_sk_b) and sheer chiffon wrap skirts
    // (offsets empty and coeff[0] < 0.01, e.g. vks_hn_d).
    if (out.coeff[2] < 0.55) out.coeff[2] = 0.55;
    if (out.coeff[4] < 0.020) out.coeff[4] = 0.020;
    if (out.coeff[9] < 0.012) out.coeff[9] = 0.012;
  }
  if (out.ring != 0 && out.bone == 0) {
    // Open back-collar flap: remove DOAX2's outward radial flare (0.015) and strengthen downward drape
    // (matching retail DOA4 bone-0 open sheets) so the collar lies flat on the upper back underneath character hair.
    out.coeff[1] = 0.015;
    out.coeff[4] = 0.0;
    out.coeff[5] = 0.025;
  }
  if (!out.segment.empty()) {
    for (size_t col = 0; col < out.segment.size(); ++col) {
      double v = dg.segment[col];
      if (e.s.segment[col] == 99.0) {
        v = 99.0;
      } else if (src_dg && src_dg->segment[col] > 1e-9 && e.s.segment[col] > 0.0) {
        v = e.s.segment[col] * (dg.segment[col] / src_dg->segment[col]);
      }
      c::Assert(std::isfinite(v), "rule T1: non-finite derived sheet segment");
      out.segment[col] = v;
    }
  }
  if (!out.anchor.empty()) {
    for (size_t col = 0; col < out.anchor.size(); ++col) {
      Vec3 a = dg.anchor[col];
      if (have_srcv) {
        // Match DOAX2's authored anchor (which lies on the unmapped top-ring seam vertex) to its converted DOA4 vertex,
        // falling back to retargeting through maps.At(did) if no source vertex lies within 1 mm.
        const Vec3 anc_x2{e.s.anchor[col][0] + o2[0], e.s.anchor[col][1] + o2[1], e.s.anchor[col][2] + o2[2]};
        double best_d2 = 1e-6;
        for (const auto& [k_src_, kk_, pp, ss_, ds_] : live) {
          (void)k_src_;
          (void)kk_;
          (void)ss_;
          (void)ds_;
          for (size_t vi = 0; vi < pp->srcv.size(); ++vi) {
            const Vec3& sp = pp->srcv[vi].pos;
            const double dx = sp[0] - anc_x2[0], dy = sp[1] - anc_x2[1], dz = sp[2] - anc_x2[2];
            const double d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < best_d2) best_d2 = d2;
          }
        }
        std::vector<double> hit;
        if (best_d2 < 1e-6) {
          const double tol = std::sqrt(best_d2) + 1e-5;
          const double tol2 = tol * tol;
          for (const auto& [k_src_, kk_, pp, ss_, ds_] : live) {
            (void)k_src_;
            (void)kk_;
            (void)ss_;
            (void)ds_;
            for (size_t vi = 0; vi < pp->srcv.size(); ++vi) {
              const Vec3& sp = pp->srcv[vi].pos;
              const double dx = sp[0] - anc_x2[0], dy = sp[1] - anc_x2[1], dz = sp[2] - anc_x2[2];
              if (dx * dx + dy * dy + dz * dz <= tol2) {
                const Vec3& dp = pp->verts[vi].pos;
                hit.push_back(dp[0] - H[0]);
                hit.push_back(dp[1] - H[1]);
                hit.push_back(dp[2] - H[2]);
              }
            }
          }
        }
        if (!hit.empty()) {
          double m3[3] = {0.0, 0.0, 0.0};
          num::NpMeanAxis0(hit, 3, std::span<double>(m3, 3));
          a = {m3[0], m3[1], m3[2]};
        } else if (maps.maps.Contains(did)) {
          const Vec3 c4 = maps.At(did)(anc_x2);
          a = {c4[0] - H[0], c4[1] - H[1], c4[2] - H[2]};
        }
      }
      c::Assert(std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]),
                "rule T1: non-finite derived sheet anchor");
      out.anchor[col] = a;
    }
  }

  out.shapes = PortSheetShapes(out.shapes, body, maps, bind4, chan2id, tuning.thigh_margin ? 0.008 : 0.0);
  if (out.ring != 0 && out.bone == 0 && !rows.empty() && !out.anchor.empty()) {
    // Replace DOAX2's oversized horizontal bone-0 X-axis back capsule (which props the collar flap 16..48 mm off the
    // upper back and slices through character hair such as Hitomi's korAA) with a bone-0 ellipsoid (kind 4) fitted
    // tightly to the converted upper-back shirt and shoulder geometry (+1.5 mm standoff).
    size_t target_idx = out.shapes.size();
    for (size_t i = 0; i < out.shapes.size(); ++i) {
      if (out.shapes[i].bone == 0 && out.shapes[i].kind == 2 && out.shapes[i].params[0] == 0.0) {
        target_idx = i;
        break;
      }
    }
    if (target_idx < out.shapes.size()) {
      const size_t mid = out.cols / 2;
      const double y_anc = out.anchor[mid][1];
      const double y_r1 = rows[0][mid][1];
      const double y_lo = rows[rows.size() - 1][mid][1];
      const double span_y = y_anc - y_lo;
      double max_x = 0.0;
      for (const Vec3& a : out.anchor) max_x = std::max(max_x, std::fabs(a[0]));
      for (const auto& row : rows)
        for (const Vec3& p : row) max_x = std::max(max_x, std::fabs(p[0]));
      if (span_y > 0.01 && max_x > 0.01) {
        const double cy = y_r1;
        const double cz = -0.020;
        const double rx = max_x * 1.55;
        const double ry = span_y * 1.80;
        constexpr double kMargin = 0.0015;
        std::vector<const c::Part*> collar_parts;
        collar_parts.reserve(e.kmap.size());
        for (const auto& [k_src_, pp] : e.kmap) {
          (void)k_src_;
          collar_parts.push_back(pp);
        }
        std::vector<int64_t> scan_oids = {e.oid};
        for (int64_t code : {int64_t(0x9108), int64_t(0x910E)}) {
          if (const int64_t* oid = chan2id.Find(code)) {
            if (*oid != e.oid) scan_oids.push_back(*oid);
          }
        }
        double rz = 0.0;
        bool any = false;
        for (int64_t oid : scan_oids) {
          if (oid < 0 || static_cast<size_t>(oid) >= objects.size() || !objects[static_cast<size_t>(oid)]) continue;
          const c::Object& ob = *objects[static_cast<size_t>(oid)];
          for (const c::Part* p : ob.ps) {
            if (std::find(collar_parts.begin(), collar_parts.end(), p) != collar_parts.end()) continue;
            for (const c::Vert& v : p->verts) {
              const double lx = v.pos[0] - H[0];
              const double ly = v.pos[1] - H[1];
              const double lz = v.pos[2] - H[2];
              if (lz >= -0.02 || std::fabs(lx) > max_x + 0.005) continue;
              if (ly < y_lo || ly > y_anc - 0.015) continue;
              const double ux = lx / rx;
              const double uy = (ly - cy) / ry;
              const double u = ux * ux + uy * uy;
              if (u >= 0.90) continue;
              const double need = (cz - (lz - kMargin)) / std::sqrt(1.0 - u);
              if (need > rz) {
                rz = need;
                any = true;
              }
            }
          }
        }
        if (any && rz > 0.02 && std::isfinite(rz)) {
          sheet::Shape ellip;
          ellip.bone = 0;
          ellip.kind = 4;
          ellip.params = {0.0, cy, cz, rx, ry, rz};
          out.shapes[target_idx] = ellip;
        }
      }
    }
  }
  return out;
}

// Resolve the tdpack sub-pack base offset at .cat +8. Single-copy suits (cnt <= 1) or callers without keep read at
// t + 0x50. Multi-copy suits (cnt > 1, e.g. 5-copy universal DOAX2 suits) store one sub-pack per body size at
// t + U32(t + 0x30 + 4*ci) in the exact same slot order as sec2 entry 0x01000200's per-copy (bone, obj_id) tables.
int64_t TdpackBase(std::span<const uint8_t> cat, const std::optional<std::set<int64_t>>& keep) {
  const int64_t t = U32(cat, 8);
  c::Assert(t != 0 && static_cast<uint64_t>(t) + 6 <= cat.size() && std::memcmp(cat.data() + t, "tdpack", 6) == 0,
            "no tdpack at .cat +8");
  if (!keep || keep->empty() || static_cast<uint64_t>(t) + 0x34 > cat.size()) return t + 0x50;
  const uint32_t cnt = U32(cat, t + 0x18);
  if (cnt <= 1 || static_cast<uint64_t>(t) + 0x30 + 4ull * cnt > cat.size()) return t + 0x50;
  const int64_t sec2 = U32(cat, 4);
  if (sec2 == 0 || static_cast<uint64_t>(sec2) + 8 > cat.size()) return t + 0x50;
  int64_t tab_off = -1;
  for (int64_t o = sec2; static_cast<uint64_t>(o) + 8 <= cat.size(); o += 8) {
    const uint32_t ty = U32(cat, o);
    if (ty == 0) break;
    if (ty == 0x01000200u) {
      tab_off = U32(cat, o + 4);
      break;
    }
  }
  if (tab_off < 0 || static_cast<uint64_t>(tab_off) + 4ull * cnt > cat.size()) return t + 0x50;
  int64_t best_ci = -1;
  size_t best_hits = 0;
  bool tied = false;
  for (uint32_t ci = 0; ci < cnt; ++ci) {
    const int64_t ptr = U32(cat, tab_off + 4ll * ci);
    size_t hits = 0;
    for (int64_t q = ptr; static_cast<uint64_t>(q) + 8 <= cat.size(); q += 8) {
      const uint32_t bone = U32(cat, q);
      if (bone == 0xFFFFFFFFu) break;
      const uint32_t oid = U32(cat, q + 4);
      if (oid == 0xFFFFFFFFu) break;
      if (keep->count(static_cast<int64_t>(oid))) ++hits;
    }
    if (hits > best_hits) {
      best_hits = hits;
      best_ci = static_cast<int64_t>(ci);
      tied = false;
    } else if (hits > 0 && hits == best_hits) {
      tied = true;
    }
  }
  c::Assert(best_ci >= 0 && !tied, "rule T1: multi-copy tdpack slot did not uniquely match keep");
  const uint32_t sub = U32(cat, t + 0x30 + 4ll * best_ci);
  c::Assert(sub >= 0x50 && static_cast<uint64_t>(t) + sub < cat.size(), "rule T1: multi-copy tdpack sub-pack OOB");
  return t + static_cast<int64_t>(sub);
}

}  // namespace

// ---------------------------------------------------------------- read_doax2 (:37-80)
std::vector<Chain> ReadDoax2(std::span<const uint8_t> cat, const std::optional<std::set<int64_t>>& keep) {
  const int64_t base = TdpackBase(cat, keep);
  std::vector<Chain> out;
  int64_t o = base;
  while (At(cat, o) != 0xFF) {
    const int kind = At(cat, o);
    const int64_t off = U32(cat, o + 4);
    o += 8;
    if (kind != kKind) continue;
    const int64_t r = base + off;
    Chain ch;
    ch.joints = At(cat, r);
    ch.bone = At(cat, r + 1);
    int64_t blk[5];
    for (int i = 0; i < 5; ++i) blk[i] = base + U32(cat, r + 0x48 + 4 * i);
    const int64_t A = blk[0], B = blk[1], C = blk[2], D = blk[3];
    const uint32_t target = U32(cat, B);
    // A chain without vertex lists names its object in the high half: the game swings the whole object about its node.
    // One joint only (vco_cs_j's sleeve ribbons); Prep gives it vertex lists.
    ch.node_target = ch.joints == 1 && (target & 0xFFFFu) == 0 && (target >> 16) < 0x1000u && U32(cat, r + 0x50) == 0 &&
                     U32(cat, r + 0x54) == 0;
    c::Assert(ch.node_target || (target >> 16) == 0xFFFF || (target >> 16) == 0xFFFE,
              "('chain target word', '" + Hex(target) + "')");
    std::vector<std::array<uint8_t, 16>> cur;
    int64_t p = C;
    while (!ch.node_target && static_cast<int>(ch.blocks.size()) < ch.joints) {
      const std::vector<uint8_t> v = Slice(cat, p, 16);
      p += 16;
      if (std::fabs(F32(v, 0) - 999.0) < 1e-3) {
        ch.blocks.push_back(cur);
        cur.clear();
      } else {
        std::array<uint8_t, 16> w;
        std::copy(v.begin(), v.end(), w.begin());
        cur.push_back(w);
      }
    }
    size_t n = 0;
    for (const auto& b : ch.blocks) n += b.size();
    p = D;
    while (ch.words.size() < n) {
      uint32_t w = U32(cat, p);
      p += 4;
      c::Assert(w != 0xFFFFFFFFu, "D list ends early");
      std::vector<uint32_t> grp{w & ~1u};
      while (w & 1) {
        w = U32(cat, p);
        p += 4;
        grp.push_back(w & ~1u);
      }
      ch.words.push_back(std::move(grp));
    }
    int64_t q = A;
    while (At(cat, q + 1) != 0xFF) {
      ch.shapes.push_back(Slice(cat, q, 0x1C));
      q += 0x1C;
    }
    ch.rec = Slice(cat, r, kRec);
    ch.record = r - base;
    ch.obj = ch.node_target ? (target >> 16) : (target & 0x0FFF);
    ch.shape_list = A - base;
    out.push_back(std::move(ch));
  }
  return out;
}

std::vector<sheet::Kind2Sheet> ReadDoax2Sheets(std::span<const uint8_t> cat,
                                               const std::optional<std::set<int64_t>>& keep) {
  const uint32_t base = be::CheckU32(static_cast<uint64_t>(TdpackBase(cat, keep)));
  size_t count = 0;
  for (int64_t o = base; At(cat, o) != 0xFF; o += 8) {
    if (At(cat, o) == 2) ++count;
  }
  std::vector<sheet::Kind2Sheet> out;
  out.reserve(count);
  for (size_t i = 0; i < count; ++i) out.push_back(sheet::DecodeSheetAt(cat, base, i));
  return out;
}

// ---------------------------------------------------------------- seams
Vec3 GroupKeyOf(const Vec3& unit) {
  return {num::NpRoundDecimals(unit[0], 3), num::NpRoundDecimals(unit[1], 3), num::NpRoundDecimals(unit[2], 3)};
}

Vec3 AnchorSum(const c::Blend& blend, const c::Maps& maps, const Vec3& piv0) {
  Vec3 acc{0.0, 0.0, 0.0};  // Python's sum starts at the int 0: 0 + x is +0.0 + x
  for (const auto& [bb, wt] : blend) {
    const Vec3 m = maps.At(bb)(piv0);
    for (int k = 0; k < 3; ++k) acc[k] = acc[k] + wt * m[k];
  }
  return acc;
}

void WriteRecordHeader(std::vector<uint8_t>& rec, const Vec3& piv, bool rest_pull) {
  for (int k = 0; k < 3; ++k) PutF32(rec, 0x14 + 4 * k, piv[k]);
  if (rest_pull)  // C4: --chain-rest-pull (:436-437)
    for (int k = 0; k < 3; ++k) PutF32(rec, 0x24 + 4 * k, kRestPull[k]);
}

// ---------------------------------------------------------------- rule H2 (convert.py:1672-1704)
std::pair<Vec3, Vec3> BoxOf(std::span<const Vec3> P, const Vec3& origin) {
  // P = np.array(P) + np.array(origin); P.min(0), P.max(0): min / max of each shifted coordinate (no reduction order
  // matters; a NaN coordinate would propagate in numpy and fails the shape assert either way)
  if (P.empty()) c::Fail("ValueError: zero-size array to reduction operation minimum which has no identity");
  Vec3 lo{}, hi{};
  for (size_t i = 0; i < P.size(); ++i)
    for (int q = 0; q < 3; ++q) {
      const double x = P[i][q] + origin[q];
      if (i == 0 || std::isnan(x) || (!std::isnan(lo[q]) && x < lo[q])) lo[q] = x;
      if (i == 0 || std::isnan(x) || (!std::isnan(hi[q]) && x > hi[q])) hi[q] = x;
    }
  return {lo, hi};
}

std::pair<Vec3, Vec3> HeadBox(const c::Model& m, const Vec3& origin, size_t obj_index) {
  if (obj_index >= m.geo.size()) c::Fail("IndexError: list index out of range");
  std::vector<Vec3> P;
  const be::Reader r(m.x.data);
  for (const tpr::Decl& dc : m.geo[obj_index].decls) {  // every decl of object `obj_index`
    const tpr::DeclElem* pe = nullptr;
    for (const auto& e : dc.elems)
      if (e.a == 0 && e.e == 0 && e.f == 0) {
        pe = &e;
        break;
      }
    if (!pe) c::Fail("IndexError: list index out of range");
    if (dc.Vb() >= m.vbs.size()) c::Fail("IndexError: list index out of range");  // m.vbs[dc.vb] (a u32: never negative)
    const auto [base, sz] = tpr::BufSpan(m.vbs[dc.Vb()]);
    (void)sz;
    for (uint32_t j = 0; j < dc.head[5]; ++j) {
      const int64_t o = int64_t(base) + int64_t(j) * dc.Stride() + pe->b;
      P.push_back(Vec3{r.F32(o), r.F32(o + 4), r.F32(o + 8)});
    }
  }
  if (P.empty()) c::Fail("ValueError: zero-size array to reduction operation minimum which has no identity");
  return BoxOf(P, origin);
}

Vec3 HeadTranslation(const std::pair<Vec3, Vec3>& h2, const std::pair<Vec3, Vec3>& h4) {
  const auto& [lo2, hi2] = h2;
  const auto& [lo4, hi4] = h4;
  // assert np.abs((hi4 - lo4) - (hi2 - lo2)).max() < 0.001 (a NaN fails: NaN < x is false, and max propagates it)
  bool ok = true;
  for (int q = 0; q < 3; ++q) ok = ok && std::fabs((hi4[q] - lo4[q]) - (hi2[q] - lo2[q])) < 0.001;
  if (!ok) {
    char b[200];
    std::snprintf(b, sizeof b, "('rule H2: the two heads differ in shape', [%.17g, %.17g, %.17g], [%.17g, %.17g, %.17g])",
                  hi2[0] - lo2[0], hi2[1] - lo2[1], hi2[2] - lo2[2], hi4[0] - lo4[0], hi4[1] - lo4[1], hi4[2] - lo4[2]);
    c::Assert(false, b);
  }
  // T_head = (lo4 + hi4) / 2 - (lo2 + hi2) / 2, elementwise float64
  Vec3 T;
  for (int q = 0; q < 3; ++q) T[q] = (lo4[q] + hi4[q]) / 2 - (lo2[q] + hi2[q]) / 2;
  return T;
}

void ApplyHeadFit(std::vector<c::Part*>& parts, const c::Model& suit, const Vec3& T) {
  for (c::Part* p : parts) {
    // if p.model is not suit or p.native is not None or not getattr(p, 'srcv', None): continue
    if (p->model != &suit || p->native || !p->has_srcv || p->srcv.empty()) continue;
    // all(all(b in HEAD_IDS for b, wt in bl if wt > 1e-4) for _mp, bl in p.srcv), HEAD_IDS = {1, 8, 27}
    bool head = true;
    for (size_t i = 0; head && i < p->srcv.size(); ++i)
      for (const auto& [b, wt] : p->srcv[i].blend)
        if (wt > 1e-4 && b != 1 && b != 8 && b != 27) {
          head = false;
          break;
        }
    if (!head) continue;
    // p.verts = [(srcv pos + T_head, w, r) for ...]: zip would stop at the shorter list; the two have one entry per vertex
    c::Assert(p->srcv.size() == p->verts.size(), "head_fit: srcv and verts differ in length");
    for (size_t i = 0; i < p->verts.size(); ++i)
      for (int q = 0; q < 3; ++q) p->verts[i].pos[q] = p->srcv[i].pos[q] + T[q];
    p->head_T = T;
  }
}

// ---------------------------------------------------------------- TEST ONLY: ReadDoa4Chains
std::vector<ChainRecord> ReadDoa4Chains(std::span<const uint8_t> sec) {
  std::vector<ChainRecord> out;
  for (int64_t o = 0; At(sec, o) != 0xFF; o += 8) {
    if (At(sec, o) != kKind) continue;
    const int64_t r = U32(sec, o + 4);
    ChainRecord cr;
    cr.joints = At(sec, r);
    cr.bone = At(sec, r + 1);
    cr.pivot = {F32(sec, r + 0x14), F32(sec, r + 0x18), F32(sec, r + 0x1C)};
    const int64_t A = U32(sec, r + 0x48), B = U32(sec, r + 0x4C), C = U32(sec, r + 0x50), D = U32(sec, r + 0x54);
    cr.target = U32(sec, B);
    for (int64_t q = A; At(sec, q + 1) != 0xFF; q += 0x1C) cr.shapes.push_back(Slice(sec, q, 0x1C));
    std::vector<std::array<uint8_t, 16>> cur;
    for (int64_t p = C; static_cast<int>(cr.blocks.size()) < cr.joints; p += 16) {
      const std::vector<uint8_t> v = Slice(sec, p, 16);
      if (std::fabs(F32(v, 0) - 999.0) < 1e-3) {
        cr.blocks.push_back(cur);
        cur.clear();
      } else {
        std::array<uint8_t, 16> w;
        std::copy(v.begin(), v.end(), w.begin());
        cur.push_back(w);
      }
    }
    for (int64_t p = D; U32(sec, p) != 0xFFFFFFFFu; p += 4) cr.words.push_back(U32(sec, p));
    out.push_back(std::move(cr));
  }
  return out;
}

// The vertex lists of a chain that swings a whole object (Chain::node_target): one joint block with every vertex of the
// object, in the frame the vertex chains use, whose origin is the segment's lower end (rec +4 is its length) and whose +y
// points back to the pivot. Vertices at the same place share a group, as in the authored lists.
static void AddNodeTargetLists(Chain& ch, const c::Model& suit, const c::Model& body) {
  c::Assert(ch.obj >= 0 && static_cast<size_t>(ch.obj) < suit.geo.size() && suit.joint.Contains(ch.obj),
            "('rule T1: chain node without an object', " + std::to_string(ch.obj) + ")");
  const Vec3 own = suit.joint.At(ch.obj), bj = body.joint.At(DoaxBoneAt(ch.bone));
  const Vec3 piv{F32(ch.rec, 0x14) + bj[0], F32(ch.rec, 0x18) + bj[1], F32(ch.rec, 0x1C) + bj[2]};
  const double len = F32(ch.rec, 4);
  const std::span<const uint8_t> data(suit.x.data);
  std::map<std::array<uint32_t, 3>, size_t> at;  // the position's bits -> its group
  std::vector<std::array<uint8_t, 16>> block;
  const auto& decls = suit.geo[static_cast<size_t>(ch.obj)].decls;
  for (size_t k = 0; k < decls.size(); ++k) {
    const tpr::Decl& dc = decls[k];
    if (dc.head[5] <= 1) continue;
    const tpr::DeclElem* pe = nullptr;
    for (size_t i = 0; i + 1 < dc.elems.size() && !pe; ++i)
      if (dc.elems[i].a == 0 && dc.elems[i].e == 0 && dc.elems[i].f == 0) pe = &dc.elems[i];
    c::Assert(pe && dc.Vb() < suit.vbs.size() && k < 0x80, "('rule T1: chain node decl', " + std::to_string(k) + ")");
    const int64_t base = tpr::BufSpan(suit.vbs[dc.Vb()]).first;
    for (uint32_t j = 0; j < dc.head[5]; ++j) {
      const int64_t o = base + int64_t(j) * dc.Stride() + pe->b;
      const uint64_t off = uint64_t(j) * dc.Stride();
      c::Assert(off <= 0xFFFFFEu && (off & 1u) == 0, "('rule T1: chain node vertex offset', " + std::to_string(off) + ")");
      const uint32_t word = static_cast<uint32_t>((k << 24) | off);
      const auto [it, fresh] = at.try_emplace({U32(data, o), U32(data, o + 4), U32(data, o + 8)}, ch.words.size());
      if (!fresh) {
        ch.words[it->second].push_back(word);
        continue;
      }
      ch.words.push_back({word});
      std::vector<uint8_t> v;
      AddF32(v, F32(data, o) + own[0] - piv[0]);
      AddF32(v, F32(data, o + 4) + own[1] - piv[1] + len);
      AddF32(v, F32(data, o + 8) + own[2] - piv[2]);
      AddF32(v, 0.0);
      std::array<uint8_t, 16> rec;
      std::copy(v.begin(), v.end(), rec.begin());
      block.push_back(rec);
    }
  }
  c::Assert(!block.empty(), "('rule T1: chain node object has no vertices', " + std::to_string(ch.obj) + ")");
  ch.blocks = {std::move(block)};
}

// ---------------------------------------------------------------- prep (:83-206)
std::optional<Plan> Prep(const c::Model& suit, std::vector<std::optional<c::Object>>& objects, const char* only,
                         const c::Maps& maps, const c::PyDict<int64_t, int64_t>& chan2id, const c::Model& body,
                         bool head_on_neck, const std::optional<std::set<int64_t>>& keep) {
  if (!suit.cat || U32(*suit.cat, 8) == 0) return std::nullopt;
  std::vector<Chain> chains = ReadDoax2(*suit.cat, keep);
  if (chains.empty()) return std::nullopt;
  const std::optional<std::set<int64_t>> sel = ParseOnly(only);
  if (sel) std::erase_if(chains, [&](const Chain& ch) { return !sel->count(ch.obj); });
  c::Assert(!chains.empty(), "('rule T1: no chain on the chosen objects', " + std::string(only ? only : "") + ")");
  auto obj = [&](int64_t oid) -> c::Object& {
    if (oid < 0 || static_cast<size_t>(oid) >= objects.size() || !objects[oid])
      c::Fail("TypeError: 'NoneType' object is not subscriptable");
    return *objects[oid];
  };
  Plan plan;
  for (Chain& ch : chains) {
    if (ch.node_target) AddNodeTargetLists(ch, suit, body);
    // Vertex-anchored kind-1 chains (rec[0x44] bit 31 set, e.g. sailor-uniform neckerchiefs): runtime sub_82338668
    // reads the live pivot vertex from object rec[2], decl ((w44 >> 24) & 0x7F), byte offset (w44 & 0xFFFFFF).
    // Resolve the DOAX2 anchor part, verify it lands on a rigid object, mark it writable, and use its converted
    // vertex position as the pivot anchor.
    const uint32_t w44 = U32(ch.rec, 0x44);
    if (w44 & 0x80000000u) {
      const int64_t anc_obj = ch.rec.at(2);
      const int64_t anc_decl = (w44 >> 24) & 0x7F;
      const uint64_t anc_off = w44 & 0xFFFFFFu;
      std::vector<std::pair<int64_t, c::Part*>> ahit;
      for (size_t aoid = 0; aoid < objects.size(); ++aoid) {
        if (!objects[aoid]) continue;
        for (c::Part* ap : objects[aoid]->ps) {
          if (ap->model == &suit && ap->obj_id == anc_obj && ap->decl_index == anc_decl)
            ahit.emplace_back(static_cast<int64_t>(aoid), ap);
        }
      }
      c::Assert(ahit.size() == 1, "('rule T1: chain anchor part not unique', " + std::to_string(ch.obj) + ", " +
                                      std::to_string(anc_obj) + ", " + std::to_string(anc_decl) + ", " +
                                      std::to_string(ahit.size()) + ")");
      const auto [aoid, ap] = ahit[0];
      c::Assert(aoid >= 0 && aoid < 256 && obj(aoid).pal.empty(),
                "('rule T1: chain anchor object is not rigid', " + std::to_string(aoid) + ")");
      const uint64_t anc_src_stride = SrcStride(*ap);
      if (anc_src_stride == 0) c::Fail("ZeroDivisionError: integer modulo by zero");
      c::Assert(anc_off % anc_src_stride == 0, "('rule T1: chain anchor not at a vertex start', '" + Hex(w44) + "')");
      const uint64_t anc_vi = anc_off / anc_src_stride;
      c::Assert(anc_vi < ap->verts.size(), "('rule T1: chain anchor vertex out of range', " + std::to_string(anc_vi) +
                                               ", " + std::to_string(ap->verts.size()) + ")");
      ap->writable = true;
      ch.anchor = Chain::Anchor{aoid, anc_vi, ap};
    }
    std::set<int64_t> ks;
    for (const auto& grp : ch.words) ks.insert((grp[0] >> 24) & 0x7F);
    std::vector<std::tuple<int64_t, int64_t, int64_t, c::Part*>> kmap;  // (k_src, oid, k, part), ascending k_src
    for (int64_t k_src : ks) {
      std::vector<std::tuple<int64_t, int64_t, c::Part*>> hit;
      for (size_t oid = 0; oid < objects.size(); ++oid) {
        if (!objects[oid]) continue;
        for (size_t k = 0; k < objects[oid]->ps.size(); ++k) {
          c::Part* p_ = objects[oid]->ps[k];
          if (p_->model == &suit && p_->obj_id == ch.obj && p_->decl_index == k_src && p_->attach)
            hit.emplace_back(static_cast<int64_t>(oid), static_cast<int64_t>(k), p_);
        }
      }
      c::Assert(hit.size() == 1, "('chain target: expected one rule-A1 part', " + std::to_string(ch.obj) + ", " +
                                     std::to_string(k_src) + ", " + std::to_string(hit.size()) + ")");
      auto [oid, k, p] = hit[0];
      const int64_t* neck_ = chan2id.Find(0x9101);
      bool head_ok = head_on_neck && ch.bone == 1 && !chan2id.Contains(0x9001) && neck_ && oid == *neck_;
      for (size_t i = 0; head_ok && i < p->verts.size(); ++i) {
        const auto& w = p->verts[i].w4.items();
        head_ok = w.size() == 1 && w[0].first == oid && w[0].second == 1.0;
      }
      if (!obj(oid).pal.empty() && !head_ok) {
        // a chain part in a skinned object moves to the rigid object of the chain's bone, weighted to it alone (:106-121)
        const int64_t hips = chan2id.At(0x9000 + ch.bone);
        c::Assert(hips >= 0 && static_cast<size_t>(hips) < objects.size() && objects[hips] && objects[hips]->pal.empty(),
                  "('rule T1: the chain bone object is not rigid', " + std::to_string(hips) + ")");
        auto& from = obj(oid).ps;
        from.erase(std::find(from.begin(), from.end(), p));
        objects[hips]->ps.push_back(p);
        for (c::Vert& v : p->verts) {
          c::Weights w;
          w.Put(hips, 1.0);
          v.w4 = w;
        }
        p->owner = hips;
        p->h4.reset();
        oid = hips;
        k = static_cast<int64_t>(objects[hips]->ps.size()) - 1;
      }
      p->writable = true;
      if (!p->chain_rigid) {
        // the part keeps its DOAX2 shape, its local origin at the A1 map's image of the pivot (:123-151); the
        // _rigid_fit assert (:139-148) is dropped (X040-R18: SVD, report-free check of DOAX2's data, no byte)
        const Vec3 j = suit.joint.At(ch.obj), sh = p->attach->shift;
        const Vec3 js{j[0] + sh[0], j[1] + sh[1], j[2] + sh[2]};
        Vec3 anchor{};
        if (ch.anchor) {
          anchor = ch.anchor->part->verts[ch.anchor->vi].pos;
        } else {
          const Vec3 bj = body.joint.At(DoaxBoneAt(ch.bone));
          const Vec3 piv0{F32(ch.rec, 0x14) + bj[0], F32(ch.rec, 0x18) + bj[1], F32(ch.rec, 0x1C) + bj[2]};
          // rule H2 (:135-138): a head piece follows the head part, not the torso map
          anchor = p->head_T ? Vec3{piv0[0] + (*p->head_T)[0], piv0[1] + (*p->head_T)[1], piv0[2] + (*p->head_T)[2]}
                             : AnchorSum(p->attach->blend, maps, piv0);
        }
        c::Assert(p->srcv.size() == p->verts.size(), "chains: srcv and verts differ in length");
        for (size_t i = 0; i < p->verts.size(); ++i) {
          const Vec3& s = p->srcv[i].pos;
          for (int q = 0; q < 3; ++q) p->verts[i].pos[q] = anchor[q] + (s[q] - js[q]);
        }
        p->chain_rigid = true;
        p->chain_anchor = anchor;
      }
      kmap.emplace_back(k_src, oid, k, p);
    }
    for (const auto& e : kmap)
      c::Assert(std::get<1>(e) == std::get<1>(kmap[0]),
                "('rule T1: a chain over parts in different objects', " + std::to_string(ch.obj) + ")");
    const auto [k_src0, oid, k, p] = kmap.at(0);
    for (const auto& [ks_, o_, kk, pp] : kmap) ch.kmap.push_back({ks_, {kk, pp}});
    ch.frame = chan2id.Contains(0x9000 + ch.bone) ? chan2id.At(0x9000 + ch.bone) : chan2id.At(0x9101);
    if (ch.anchor) {
      c::Assert(ch.anchor->oid == ch.frame, "('rule T1: chain anchor object differs from chain frame', " +
                                                std::to_string(ch.anchor->oid) + ", " + std::to_string(ch.frame) + ")");
    }
    ch.head_ok = !obj(oid).pal.empty();
    plan.push_back(PlanEntry{std::move(ch), oid, k, p});
  }
  // seams (:162-202): other parts' vertices that coincided with a chain part in DOAX2 (< 0.5 mm, by their DOAX2
  // positions) take its new position; a part without FLOAT16_4 weights also takes its object's full weight
  std::set<const c::Part*> chain_ids, done;
  for (const PlanEntry& e : plan)
    for (const auto& kv : e.c.kmap) chain_ids.insert(kv.second.second);
  for (const PlanEntry& e : plan) {
    if (!done.insert(e.p).second) continue;
    const size_t ns = e.p->srcv.size();
    std::vector<double> d2(ns);
    for (std::optional<c::Object>& ob : objects) {
      if (!ob) continue;
      for (c::Part* q : ob->ps) {
        if (q->native || chain_ids.count(q) || !q->has_srcv || q->srcv.empty()) continue;
        for (size_t j = 0; j < q->srcv.size(); ++j) {
          const Vec3& Q = q->srcv[j].pos;
          for (size_t i = 0; i < ns; ++i) {
            const Vec3& S = e.p->srcv[i].pos;
            const double sq[3] = {(Q[0] - S[0]) * (Q[0] - S[0]), (Q[1] - S[1]) * (Q[1] - S[1]), (Q[2] - S[2]) * (Q[2] - S[2])};
            d2[i] = num::NpSumLastAxis(sq);
          }
          const int64_t jn = num::NpArgmin(d2);
          if (!(std::sqrt(d2[jn]) < 0.0005)) continue;
          c::Vert& v = q->verts.at(j);
          v.pos = e.p->verts.at(jn).pos;
          if (!q->h4) {
            c::Weights w;
            w.Put(e.oid, 1.0);
            v.w4 = w;
          }
        }
      }
    }
  }
  return plan;
}

std::optional<SheetPlan> PrepSheets(const c::Model& suit, std::vector<std::optional<c::Object>>& objects,
                                    const c::PyDict<int64_t, int64_t>& chan2id, const c::Model* body,
                                    const c::Maps* maps, const c::PyDict<int64_t, Vec3>* bind4,
                                    const std::optional<std::set<int64_t>>& keep) {
  if (!suit.cat || U32(*suit.cat, 8) == 0) return std::nullopt;
  std::vector<sheet::Kind2Sheet> sheets = ReadDoax2Sheets(*suit.cat, keep);
  if (sheets.empty()) return std::nullopt;
  auto obj = [&](int64_t oid) -> c::Object& {
    if (oid < 0 || static_cast<size_t>(oid) >= objects.size() || !objects[oid])
      c::Fail("TypeError: 'NoneType' object is not subscriptable");
    return *objects[oid];
  };
  SheetPlan plan;
  plan.reserve(sheets.size());
  for (sheet::Kind2Sheet& s : sheets) {
    std::set<int64_t> ks;
    for (uint32_t w : s.map_words) {
      if (w == 0xFFFFFFFFu) break;
      ks.insert((w >> 24) & 0x7F);
    }
    c::Assert(!ks.empty(), "('rule T1: kind-2 sheet has no mapped decls', " + std::to_string(s.obj) + ")");
    const int64_t frame = chan2id.At(0x9000 + static_cast<int64_t>(s.bone));
    c::Assert(frame >= 0 && static_cast<size_t>(frame) < objects.size() && objects[frame] && objects[frame]->pal.empty(),
              "('rule T1: the sheet bone object is not rigid', " + std::to_string(frame) + ")");
    std::vector<std::tuple<int64_t, int64_t, c::Part*>> kmap;
    for (int64_t k_src : ks) {
      std::vector<std::pair<int64_t, c::Part*>> hit;
      for (size_t oid = 0; oid < objects.size(); ++oid) {
        if (!objects[oid]) continue;
        for (c::Part* p_ : objects[oid]->ps) {
          if (p_->model == &suit && p_->obj_id == s.obj && p_->decl_index == k_src)
            hit.emplace_back(static_cast<int64_t>(oid), p_);
        }
      }
      c::Assert(hit.size() == 1, "('sheet target: expected one converted part', " + std::to_string(s.obj) + ", " +
                                     std::to_string(k_src) + ", " + std::to_string(hit.size()) + ")");
      auto [oid, p] = hit[0];
      if (!obj(oid).pal.empty()) {
        // Move skinned accessory sheet parts (e.g., Christie's sailor collar back flap) onto the rigid sheet bone object.
        // Re-map raw local vertices from the sheet's DOAX2 bone frame when body/maps are available, fixing accessories
        // whose Hie matrix doubled their parent bone offset (e.g., Christie Obj 39 mat_y=+0.243 under chest wy=+0.243).
        if (body && maps && p->attach && p->has_srcv && !p->srcv.empty() && p->srcv.size() == p->verts.size()) {
          const int64_t did = DoaxBoneAt(s.bone);
          if (suit.joint.Contains(p->obj_id) && body->joint.Contains(did) && maps->maps.Contains(did)) {
            const Vec3 j_suit = suit.joint.At(p->obj_id);
            const Vec3 j_body = body->joint.At(did);
            const Vec3 sh = p->attach->shift;
            const c::RetargetMap& f = maps->At(did);
            for (size_t i = 0; i < p->verts.size(); ++i) {
              const Vec3 v_local{p->srcv[i].pos[0] - j_suit[0] - sh[0], p->srcv[i].pos[1] - j_suit[1] - sh[1],
                                 p->srcv[i].pos[2] - j_suit[2] - sh[2]};
              const Vec3 g{v_local[0] + j_body[0], v_local[1] + j_body[1], v_local[2] + j_body[2]};
              p->srcv[i].pos = g;
              p->verts[i].pos = f(g);
            }
          }
        }
        auto& from = obj(oid).ps;
        from.erase(std::find(from.begin(), from.end(), p));
        objects[frame]->ps.push_back(p);
        for (c::Vert& v : p->verts) {
          c::Weights w;
          w.Put(frame, 1.0);
          v.w4 = w;
        }
        p->owner = frame;
        p->h4.reset();
        oid = frame;
      }
      p->writable = true;
      p->bust.reset();  // one writer per decl: the cloth sheet owns these vertices
      kmap.emplace_back(k_src, oid, p);
    }
    const int64_t oid0 = std::get<1>(kmap[0]);
    for (const auto& e : kmap)
      c::Assert(std::get<1>(e) == oid0,
                "('rule T1: a kind-2 sheet over parts in different objects', " + std::to_string(s.obj) + ")");
    c::Assert(obj(oid0).pal.empty(), "('rule T1: kind-2 sheet target object is not rigid', " + std::to_string(oid0) + ")");
    SheetEntry se;
    se.s = std::move(s);
    se.oid = oid0;
    se.frame = frame;
    for (const auto& [k_src_, o_, pp] : kmap) se.kmap.emplace_back(k_src_, pp);

    // Fix DOAX2 pleated skirt inner-fold z-fighting & glossy crease specular (e.g., col 7 at 0.48 mm depth + pow 50.0):
    // 1. Ensure every pleat-fold inner vertex (O) is tucked behind its adjacent outer panel (Z) by >= 2.8..4.3 mm,
    //    moving both outer-panel and fold-wall vertices identically so the mesh stays 0.000 mm watertight.
    // 2. Replace the glossy pow=50.0 crease-wall material with matte cloth (pow=3.0, low specular) and recompute
    //    crease-wall normals on tucked pleats so they tuck cleanly into shadow instead of flashing white.
    if (se.s.ring == 0 && !se.s.offsets.empty() && bind4 && bind4->Contains(frame)) {
      const size_t cols = se.s.cols, segs = se.s.segs, ng = cols * segs;
      if (cols >= 3 && segs >= 2 && se.s.offsets.size() == ng) {
        std::vector<std::vector<std::pair<c::Part*, size_t>>> runs;
        std::vector<std::pair<c::Part*, size_t>> cur_run;
        bool map_ok = true;
        for (uint32_t w : se.s.map_words) {
          if (w == 0xFFFFFFFFu) break;
          const int64_t ks = (w >> 24) & 0x7F;
          const uint32_t cont = w & 1u;
          const uint64_t off = w & 0xFFFFFEu;
          const auto it = std::find_if(se.kmap.begin(), se.kmap.end(), [&](const auto& kv) { return kv.first == ks; });
          if (it == se.kmap.end()) {
            map_ok = false;
            break;
          }
          c::Part* pp = it->second;
          const uint64_t ss = SrcStride(*pp);
          if (ss == 0 || (off % ss) != 0 || (off / ss) >= pp->verts.size()) {
            map_ok = false;
            break;
          }
          cur_run.emplace_back(pp, static_cast<size_t>(off / ss));
          if (cont == 0u) {
            runs.push_back(std::move(cur_run));
            cur_run.clear();
          }
        }
        if (map_ok && cur_run.empty()) {
          const Vec3 H = bind4->At(frame);
          const size_t kNoRun = static_cast<size_t>(-1);
          std::vector<size_t> z_run(ng, kNoRun), o_run(ng, kNoRun);
          std::vector<Vec3> z_pos(ng), o_pos(ng);
          std::set<std::pair<c::Part*, size_t>> o_verts;
          size_t mc = 0;
          for (size_t gi = 0; gi < ng && map_ok; ++gi) {
            for (const Vec3& ov : se.s.offsets[gi]) {
              if (mc >= runs.size()) {
                map_ok = false;
                break;
              }
              const bool is_zero = (ov[0] == 0.0 && ov[1] == 0.0 && ov[2] == 0.0);
              if (is_zero && z_run[gi] == kNoRun) {
                z_run[gi] = mc;
              } else if (!is_zero && o_run[gi] == kNoRun) {
                o_run[gi] = mc;
                for (const auto& pv : runs[mc]) o_verts.insert(pv);
              }
              ++mc;
            }
          }
          auto run_mean_loc = [&](size_t ri) -> Vec3 {
            std::vector<double> flat;
            flat.reserve(runs[ri].size() * 3);
            for (const auto& [pp, vi] : runs[ri]) {
              const Vec3& pos = pp->verts[vi].pos;
              flat.push_back(pos[0] - H[0]);
              flat.push_back(pos[1] - H[1]);
              flat.push_back(pos[2] - H[2]);
            }
            double m3[3] = {0.0, 0.0, 0.0};
            num::NpMeanAxis0(flat, 3, std::span<double>(m3, 3));
            return {m3[0], m3[1], m3[2]};
          };
          auto unit3 = [](const Vec3& v) -> Vec3 {
            const double l = std::sqrt(num::NpDotFused(v.data(), v.data(), 3));
            return (l > 1e-12 && std::isfinite(l)) ? Vec3{v[0] / l, v[1] / l, v[2] / l} : Vec3{0.0, 0.0, 0.0};
          };
          auto cross3 = [](const Vec3& a, const Vec3& b) -> Vec3 {
            return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
          };
          if (map_ok) {
            for (size_t gi = 0; gi < ng; ++gi) {
              if (z_run[gi] != kNoRun) z_pos[gi] = run_mean_loc(z_run[gi]);
              if (o_run[gi] != kNoRun) o_pos[gi] = run_mean_loc(o_run[gi]);
            }
            std::vector<uint8_t> tucked(ng, 0);
            for (size_t col = 0; col < cols; ++col) {
              const size_t col_l = (col + cols - 1) % cols;
              const size_t col_r = (col + 1) % cols;
              for (size_t r = 0; r < segs; ++r) {
                const size_t gi = col * segs + r;
                if (z_run[gi] == kNoRun || o_run[gi] == kNoRun) continue;
                const size_t gi_l = col_l * segs + r;
                const size_t gi_r = col_r * segs + r;
                const size_t gi_up = col * segs + (r > 0 ? r - 1 : 1);
                if (z_run[gi_l] == kNoRun || z_run[gi_r] == kNoRun || z_run[gi_up] == kNoRun) continue;
                const Vec3& pz = z_pos[gi];
                const double rl = std::sqrt(pz[0] * pz[0] + pz[2] * pz[2]);
                if (!(rl > 1e-6)) continue;
                const Vec3 rad{pz[0] / rl, 0.0, pz[2] / rl};
                Vec3 ov{o_pos[gi][0] - pz[0], o_pos[gi][1] - pz[1], o_pos[gi][2] - pz[2]};
                const double min_depth = 0.0028 + 0.0003 * static_cast<double>(r);
                Vec3 shift{0.0, 0.0, 0.0};
                const double inw = -(ov[0] * rad[0] + ov[2] * rad[2]);
                if (inw < min_depth) {
                  const double d = min_depth - inw;
                  shift[0] -= d * rad[0];
                  shift[2] -= d * rad[2];
                  ov[0] -= d * rad[0];
                  ov[2] -= d * rad[2];
                }
                const Vec3& pL = z_pos[gi_l];
                const Vec3& pR = z_pos[gi_r];
                const Vec3& pUp = z_pos[gi_up];
                const Vec3 eL{pz[0] - pL[0], pz[1] - pL[1], pz[2] - pL[2]};
                const Vec3 eR{pR[0] - pz[0], pR[1] - pz[1], pR[2] - pz[2]};
                const Vec3 uL{pUp[0] - pL[0], pUp[1] - pL[1], pUp[2] - pL[2]};
                const Vec3 uR{pUp[0] - pz[0], pUp[1] - pz[1], pUp[2] - pz[2]};
                Vec3 nL = unit3(cross3(eL, uL));
                if (num::NpDotFused(nL.data(), rad.data(), 3) < 0.0) nL = {-nL[0], -nL[1], -nL[2]};
                Vec3 nR = unit3(cross3(eR, uR));
                if (num::NpDotFused(nR.data(), rad.data(), 3) < 0.0) nR = {-nR[0], -nR[1], -nR[2]};
                const Vec3 dL = unit3({pL[0] - pz[0], pL[1] - pz[1], pL[2] - pz[2]});
                const Vec3 dR = unit3({pR[0] - pz[0], pR[1] - pz[1], pR[2] - pz[2]});
                const Vec3& n_own =
                    (num::NpDotFused(ov.data(), dL.data(), 3) > num::NpDotFused(ov.data(), dR.data(), 3)) ? nL : nR;
                const double d_own = -num::NpDotFused(ov.data(), n_own.data(), 3);
                if (d_own < min_depth) {
                  const double d = min_depth - d_own;
                  for (int c_i = 0; c_i < 3; ++c_i) {
                    shift[c_i] -= d * n_own[c_i];
                    ov[c_i] -= d * n_own[c_i];
                  }
                }
                if (std::sqrt(num::NpDotFused(shift.data(), shift.data(), 3)) > 1e-6) {
                  tucked[gi] = 1;
                  for (int c_i = 0; c_i < 3; ++c_i) o_pos[gi][c_i] += shift[c_i];
                  for (const auto& [pp, vi] : runs[o_run[gi]]) {
                    for (int c_i = 0; c_i < 3; ++c_i) pp->verts[vi].pos[c_i] += shift[c_i];
                  }
                }
              }
            }
            // Identify glossy pleat-fold crease mesh(es) (pow >= 20.0 overlapping O vertices), switch to matte cloth,
            // and update crease-wall vertex normals on tucked pleats.
            std::set<std::pair<c::Part*, size_t>> crease_verts;
            for (const auto& [k_src_, pp] : se.kmap) {
              (void)k_src_;
              for (c::Bytes& m : pp->meshes) {
                if (m.size() < 0xB4) continue;
                const uint32_t start = U32(m, 0x10), count = U32(m, 0x14);
                const double spow = F32(m, 0xB0);
                if (!(spow >= 20.0)) continue;
                bool hits_o = false;
                std::vector<size_t> mverts;
                mverts.reserve(count);
                for (uint32_t k = 0; k < count; ++k) {
                  const size_t io = (static_cast<size_t>(start) + k) * 2;
                  if (io + 2 > pp->ib.size()) break;
                  const uint16_t vi = static_cast<uint16_t>((uint32_t(pp->ib[io]) << 8) | pp->ib[io + 1]);
                  if (vi == 0xFFFFu) continue;
                  mverts.push_back(vi);
                  if (o_verts.count({pp, vi})) hits_o = true;
                }
                if (!hits_o) continue;
                // Matte dark cloth crease: pow 50.0 -> 3.0, low specular 0.08.
                PutF32(m, 0xA0, 0.08);
                PutF32(m, 0xA4, 0.08);
                PutF32(m, 0xA8, 0.08);
                PutF32(m, 0xB0, 3.0);
                for (size_t vi : mverts) crease_verts.insert({pp, vi});
              }
            }
            if (!crease_verts.empty()) {
              for (size_t col = 0; col < cols; ++col) {
                for (size_t r = 0; r < segs; ++r) {
                  const size_t gi = col * segs + r;
                  if (!tucked[gi]) continue;
                  const size_t gi_nb = col * segs + (r + 1 < segs ? r + 1 : r - 1);
                  if (z_run[gi_nb] == kNoRun) continue;
                  const Vec3 e_ov{o_pos[gi][0] - z_pos[gi][0], o_pos[gi][1] - z_pos[gi][1],
                                  o_pos[gi][2] - z_pos[gi][2]};
                  const Vec3 e_dn = (r + 1 < segs)
                                        ? Vec3{z_pos[gi_nb][0] - z_pos[gi][0], z_pos[gi_nb][1] - z_pos[gi][1],
                                               z_pos[gi_nb][2] - z_pos[gi][2]}
                                        : Vec3{z_pos[gi][0] - z_pos[gi_nb][0], z_pos[gi][1] - z_pos[gi_nb][1],
                                               z_pos[gi][2] - z_pos[gi_nb][2]};
                  const Vec3 nn0 = unit3(cross3(e_ov, e_dn));
                  if (std::sqrt(num::NpDotFused(nn0.data(), nn0.data(), 3)) < 0.5) continue;
                  for (size_t ri : {z_run[gi], o_run[gi]}) {
                    for (const auto& [pp, vi] : runs[ri]) {
                      if (!crease_verts.count({pp, vi})) continue;
                      int nrm_off = -1, tan_off = -1, cur_off = 0;
                      for (size_t ki = 0; ki < pp->kept.size() && ki < pp->raw_lens.size(); ++ki) {
                        if (pp->kept[ki].usage == 3 && pp->kept[ki].ui == 0 && pp->raw_lens[ki] == 12)
                          nrm_off = cur_off;
                        if (pp->kept[ki].usage == 6 && pp->kept[ki].ui == 0 && pp->raw_lens[ki] == 12)
                          tan_off = cur_off;
                        cur_off += pp->raw_lens[ki];
                      }
                      if (nrm_off < 0) continue;
                      const size_t base_r = vi * static_cast<size_t>(pp->raw_stride);
                      const size_t no = base_r + static_cast<size_t>(nrm_off);
                      if (no + 12 > pp->raws.size()) continue;
                      const Vec3 old_n{F32(pp->raws, static_cast<int64_t>(no)),
                                       F32(pp->raws, static_cast<int64_t>(no + 4)),
                                       F32(pp->raws, static_cast<int64_t>(no + 8))};
                      Vec3 nn = nn0;
                      if (num::NpDotFused(nn.data(), old_n.data(), 3) < 0.0) nn = {-nn[0], -nn[1], -nn[2]};
                      PutF32(pp->raws, no, nn[0]);
                      PutF32(pp->raws, no + 4, nn[1]);
                      PutF32(pp->raws, no + 8, nn[2]);
                      if (tan_off >= 0) {
                        const size_t to = base_r + static_cast<size_t>(tan_off);
                        if (to + 12 <= pp->raws.size()) {
                          const Vec3 old_t{F32(pp->raws, static_cast<int64_t>(to)),
                                           F32(pp->raws, static_cast<int64_t>(to + 4)),
                                           F32(pp->raws, static_cast<int64_t>(to + 8))};
                          const double dtn = num::NpDotFused(old_t.data(), nn.data(), 3);
                          const Vec3 nt = unit3({old_t[0] - dtn * nn[0], old_t[1] - dtn * nn[1], old_t[2] - dtn * nn[2]});
                          if (std::sqrt(num::NpDotFused(nt.data(), nt.data(), 3)) > 0.5) {
                            PutF32(pp->raws, to, nt[0]);
                            PutF32(pp->raws, to + 4, nt[1]);
                            PutF32(pp->raws, to + 8, nt[2]);
                          }
                        }
                      }
                    }
                  }
                }
              }
            }
          }
        }
      }
    }

    plan.push_back(std::move(se));
  }
  return plan;
}

// ---------------------------------------------------------------- build (:358-448)
std::vector<uint8_t> BuildSection(const Plan* chains, const SheetPlan* sheets,
                                  const std::vector<std::optional<c::Object>>& objects,
                                  const std::vector<tpr::ObjGeo>& geos, const c::PyDict<int64_t, Vec3>& bind4,
                                  const c::PyDict<int64_t, int64_t>& chan2id, const c::Model& body,
                                  const c::Maps& maps, bool rest_pull, const SheetTuning& tuning) {
  const size_t n_chains = chains ? chains->size() : 0;
  const size_t n_sheets = sheets ? sheets->size() : 0;
  struct Key {
    Vec3 side;
    int64_t shape_list;
    int bone;
    int64_t frame;
    bool operator==(const Key& o) const {  // a tuple of floats as a dict key: by value (-0.0 == 0.0, NaN never equal)
      return side[0] == o.side[0] && side[1] == o.side[1] && side[2] == o.side[2] && shape_list == o.shape_list &&
             bone == o.bone && frame == o.frame;
    }
  };
  struct Rec {
    const PlanEntry* e;
    Vec3 piv;
    std::vector<std::vector<uint64_t>> words;
    size_t key;
    std::optional<std::pair<uint8_t, uint32_t>> anchor_out;
  };
  std::vector<Key> keys;
  std::vector<size_t> key_first;  // the first record of each key (its shape list is ported)
  std::vector<Rec> recs;
  if (chains) {
    for (const PlanEntry& e : *chains) {
      const Chain& ch = e.c;
      c::Assert(DoaxBone(ch.bone) != nullptr,
                "('rule T1: chain bone without a DOAX2 body id', " + std::to_string(ch.bone) + ")");
      const int64_t hips_oid = ch.frame;
      if (e.oid < 0 || static_cast<size_t>(e.oid) >= objects.size() || !objects[e.oid])
        c::Fail("TypeError: 'NoneType' object is not subscriptable");
      const c::Object& ob = *objects[e.oid];
      for (const auto& [ks, kp] : ch.kmap) {
        const auto it = std::find(ob.ps.begin(), ob.ps.end(), kp.second);
        c::Assert((ob.pal.empty() || ch.head_ok) && it != ob.ps.end() && it - ob.ps.begin() == kp.first,
                  "('rule T1: chain target not a rigid object part', " + std::to_string(e.oid) + ", " +
                      std::to_string(kp.first) + ")");
      }
      Translation(*e.p);
      for (const auto& kv : ch.kmap) Translation(*kv.second.second);
      std::optional<std::pair<uint8_t, uint32_t>> anchor_out;
      if (ch.anchor) {
        const int64_t aoid = ch.anchor->oid;
        c::Assert(aoid >= 0 && aoid < 256 && static_cast<size_t>(aoid) < objects.size() && objects[aoid] &&
                      objects[aoid]->pal.empty(),
                  "('rule T1: chain anchor object is not rigid', " + std::to_string(aoid) + ")");
        const auto& aps = objects[aoid]->ps;
        const auto ait = std::find(aps.begin(), aps.end(), ch.anchor->part);
        c::Assert(ait != aps.end(), "('rule T1: chain anchor part missing from object', " + std::to_string(aoid) + ")");
        const int64_t akk = ait - aps.begin();
        c::Assert(akk >= 0 && akk < 128, "('rule T1: chain anchor decl out of range', " + std::to_string(akk) + ")");
        const tpr::Decl& adecl = DeclAt(geos, aoid, akk);
        c::Assert(adecl.head[8] == 1, "('rule T1: chain anchor decl is not writable', " + std::to_string(aoid) + ", " +
                                          std::to_string(akk) + ")");
        const uint64_t astride = adecl.Stride();
        const uint64_t aoff = ch.anchor->vi * astride;
        c::Assert(aoff <= 0xFFFFFFu && (aoff & 3u) == 0,
                  "('rule T1: chain anchor byte offset invalid', " + std::to_string(aoff) + ")");
        anchor_out = {static_cast<uint8_t>(aoid),
                      static_cast<uint32_t>(0x80000000u | (static_cast<uint64_t>(akk) << 24) | aoff)};
      }
      const Vec3 piv_m = ch.anchor ? ch.anchor->part->verts[ch.anchor->vi].pos : e.p->chain_anchor;
      const Vec3 b4 = bind4.At(hips_oid);
      const Vec3 piv{piv_m[0] - b4[0], piv_m[1] - b4[1], piv_m[2] - b4[2]};
      Rec rec{&e, piv, {}, 0, anchor_out};
      for (const auto& grp : ch.words) {
        std::vector<uint64_t> nw;
        for (uint32_t w : grp) {
          const int64_t ks = (w >> 24) & 0x7F;
          const auto it = std::find_if(ch.kmap.begin(), ch.kmap.end(), [&](const auto& kv) { return kv.first == ks; });
          if (it == ch.kmap.end()) c::Fail("KeyError: " + std::to_string(ks));
          const int64_t kk = it->second.first;
          const c::Part& pp = *it->second.second;
          const uint64_t stride = DeclAt(geos, e.oid, kk).Stride();
          const uint64_t src_stride = SrcStride(pp);
          const uint64_t off = w & 0xFFFFFF;
          if (src_stride == 0) c::Fail("ZeroDivisionError: integer modulo by zero");
          c::Assert(off % src_stride == 0, "('D word not at a vertex start', '" + Hex(w) + "')");
          const uint64_t vi = off / src_stride;
          c::Assert(vi < pp.verts.size(), "assert vi < len(pp.verts)");
          nw.push_back((static_cast<uint64_t>(kk) << 24) | (vi * stride));
        }
        rec.words.push_back(std::move(nw));
      }
      // the shape-list key (:386-389): side = np.round(u / norm(u), 3), u = (piv_m - bind4[frame]) * [1, 0, 1]
      const Vec3 u{(piv_m[0] - b4[0]) * 1.0, (piv_m[1] - b4[1]) * 0.0, (piv_m[2] - b4[2]) * 1.0};
      const double norm = std::sqrt(num::NpDotFused(u.data(), u.data(), 3));
      const Key key{GroupKeyOf(Vec3{u[0] / norm, u[1] / norm, u[2] / norm}), ch.shape_list, ch.bone, ch.frame};
      size_t ki = 0;
      while (ki < keys.size() && !(keys[ki] == key)) ++ki;
      if (ki == keys.size()) {
        keys.push_back(key);
        key_first.push_back(recs.size());
      }
      rec.key = ki;
      recs.push_back(std::move(rec));
    }
  }
  std::vector<std::vector<uint8_t>> shapes;
  for (size_t ki = 0; ki < keys.size(); ++ki)
    shapes.push_back(PortShapes(recs[key_first[ki]].e->c.shapes, body, maps, bind4, chan2id));

  std::vector<sheet::Kind2Sheet> built_sheets;
  if (sheets) {
    built_sheets.reserve(sheets->size());
    for (const SheetEntry& se : *sheets)
      built_sheets.push_back(BuildOneSheet(se, objects, geos, bind4, chan2id, body, maps, tuning));
  }

  const size_t n_total = n_chains + n_sheets;
  std::vector<uint8_t> sec(8 * n_total + 8, 0);
  Pad16(sec);
  std::vector<size_t> rec_at, list_at;
  for (size_t i = 0; i < recs.size(); ++i) {
    rec_at.push_back(sec.size());
    sec.resize(sec.size() + kRec, 0);
    Pad16(sec);
  }
  for (const std::vector<uint8_t>& ent : shapes) {
    list_at.push_back(sec.size());
    sec.insert(sec.end(), ent.begin(), ent.end());
    Pad16(sec);
  }
  for (size_t i = 0; i < recs.size(); ++i) {
    const Rec& r = recs[i];
    const Chain& ch = r.e->c;
    const size_t b_at = sec.size();
    AddU32(sec, 0xFFFE0000u | (static_cast<uint64_t>(r.e->oid) & 0x0FFF));
    Pad16(sec);
    const size_t c_at = sec.size();
    for (const auto& blk : ch.blocks) {
      for (const auto& v : blk) sec.insert(sec.end(), v.begin(), v.end());  // struct.pack('>4f', *v): the same bits
      for (double x : {999.0, 0.0, 0.0, 0.0}) AddF32(sec, x);
    }
    const size_t d_at = sec.size();
    for (const auto& grp : r.words)
      for (size_t j = 0; j < grp.size(); ++j) AddU32(sec, grp[j] | (j + 1 < grp.size() ? 1u : 0u));
    const size_t e_at = sec.size();
    AddU32(sec, 0xFFFFFFFFu);
    AddU32(sec, 0);
    Pad16(sec);
    std::vector<uint8_t> rec = ch.rec;
    WriteRecordHeader(rec, r.piv, rest_pull);
    if (r.anchor_out) {
      rec[2] = r.anchor_out->first;
      PutU32(rec, 0x44, r.anchor_out->second);
    }
    const size_t ptr[7] = {list_at[r.key], b_at, c_at, d_at, e_at, 0, 0};
    for (int q = 0; q < 7; ++q) PutU32(rec, 0x48 + 4 * q, ptr[q]);
    std::copy(rec.begin(), rec.end(), sec.begin() + rec_at[i]);
    sec[8 * i] = kKind;
    sec[8 * i + 1] = sec[8 * i + 2] = sec[8 * i + 3] = 0;
    PutU32(sec, 8 * i + 4, rec_at[i]);
  }
  for (size_t si = 0; si < built_sheets.size(); ++si) {
    Pad16(sec);
    const uint32_t off = be::CheckU32(sec.size());
    const c::Bytes blob = sheet::EncodeSheet(built_sheets[si], off);
    sec.insert(sec.end(), blob.begin(), blob.end());
    Pad16(sec);
    const size_t dir_i = n_chains + si;
    sec[8 * dir_i] = 2;
    sec[8 * dir_i + 1] = sec[8 * dir_i + 2] = sec[8 * dir_i + 3] = 0;
    PutU32(sec, 8 * dir_i + 4, off);
  }
  sec[8 * n_total] = 0xFF;
  return sec;
}

std::vector<uint8_t> Build(const Plan& plan, const std::vector<std::optional<c::Object>>& objects,
                           const std::vector<tpr::ObjGeo>& geos, const c::PyDict<int64_t, Vec3>& bind4,
                           const c::PyDict<int64_t, int64_t>& chan2id, const c::Model& body, const c::Maps& maps,
                           bool rest_pull) {
  return BuildSection(&plan, nullptr, objects, geos, bind4, chan2id, body, maps, rest_pull);
}

// ---------------------------------------------------------------- merge (:451-481)
std::vector<uint8_t> MergeHead(std::span<const uint8_t> head, std::span<const uint8_t> chain,
                               std::span<const uint8_t> ref_cat) {
  std::vector<uint8_t> h(head.begin(), head.end());
  const size_t L = h.size() + (16 - h.size() % 16) % 16;
  h.resize(L, 0);
  std::vector<uint8_t> cs(chain.begin(), chain.end());
  std::vector<std::pair<uint8_t, uint64_t>> ents;
  for (int64_t o = 0; At(cs, o) != 0xFF; o += 8) ents.emplace_back(cs[o], U32(cs, o + 4));
  for (const auto& [k, off] : ents) {
    if (k == 1) {
      for (uint64_t f = 0x48; f < 0x5C; f += 4) PutU32(cs, off + f, uint64_t(U32(cs, off + f)) + L);
    } else if (k == 2) {
      for (uint64_t f = 0x38; f < 0x60; f += 4) {
        const uint32_t p = U32(cs, off + f);
        if (p != 0) PutU32(cs, off + f, uint64_t(p) + L);
      }
    } else {
      c::Fail("AssertionError: ('rule T1: unexpected physics entry kind in MergeHead', " + std::to_string(k) + ")");
    }
  }
  int64_t q = 0;
  while (At(h, q) != 0xFF) q += 8;
  // the directory area = the reference's whole directory (prep_head_physics keeps that size, zero-padded)
  const int64_t b = U32(ref_cat, 8);
  int64_t n = 0;
  while (At(ref_cat, b + 8 * n) != 0xFF) ++n;
  const int64_t area = 8 * (n + 1), free = area - (q + 8);
  bool pad_zero = free >= 0 && static_cast<uint64_t>(area) <= h.size();
  for (int64_t i = q + 8; pad_zero && i < area; ++i) pad_zero = h[i] == 0;
  c::Assert(pad_zero, "('rule T1: the head directory padding is not empty', " + std::to_string(q) + ", " +
                          std::to_string(area) + ")");
  c::Assert(free / 8 >= static_cast<int64_t>(ents.size()), "('rule T1: no room in the head section directory', " +
                                                               std::to_string(free / 8) + ", " + std::to_string(ents.size()) + ")");
  for (size_t i = 0; i < ents.size(); ++i) {
    const size_t at = static_cast<size_t>(q) + 8 * i;
    h.at(at) = ents[i].first;
    h.at(at + 1) = h.at(at + 2) = h.at(at + 3) = 0;
    PutU32(h, at + 4, ents[i].second + L);
  }
  h.at(static_cast<size_t>(q) + 8 * ents.size()) = 0xFF;
  h.insert(h.end(), cs.begin(), cs.end());
  return h;
}

bool HasCollarSheet(const SheetPlan& plan) {
  for (const SheetEntry& se : plan) {
    if (se.s.ring != 0 && se.s.bone == 0) return true;
  }
  return false;
}

void CullCoveredSleeveSkin(std::vector<std::optional<c::Object>>& objects,
                           const c::PyDict<int64_t, int64_t>& chan2id, const c::Model& body, const c::Model& suit) {
  constexpr double kNeckKeepX = 0.085;
  constexpr double kCuffOverlap = 0.020;
  constexpr std::array<std::pair<int64_t, int64_t>, 2> kPairs = {{{0x9108, 0x9008}, {0x910E, 0x900E}}};
  for (const auto& [sh_code, arm_code] : kPairs) {
    const int64_t* sh_oid = chan2id.Find(sh_code);
    const int64_t* arm_oid = chan2id.Find(arm_code);
    if (!sh_oid || !arm_oid) continue;
    if (*sh_oid < 0 || static_cast<size_t>(*sh_oid) >= objects.size() || !objects[static_cast<size_t>(*sh_oid)])
      continue;
    if (*arm_oid < 0 || static_cast<size_t>(*arm_oid) >= objects.size() || !objects[static_cast<size_t>(*arm_oid)])
      continue;
    c::Object& sh_ob = *objects[static_cast<size_t>(*sh_oid)];
    const c::Object& arm_ob = *objects[static_cast<size_t>(*arm_oid)];

    // Verify the shoulder has suit sleeve geometry and find the sleeve cuff / upper-arm skin boundary.
    bool has_sh_suit = false;
    double sh_cuff_x = 0.0;
    for (const c::Part* p : sh_ob.ps) {
      if (p->model == &suit && !p->verts.empty()) {
        has_sh_suit = true;
        for (const c::Vert& v : p->verts) sh_cuff_x = std::max(sh_cuff_x, std::fabs(v.pos[0]));
      }
    }
    if (!has_sh_suit) continue;

    double arm_seam_x = 1e9, cuff_x = 0.0;
    for (const c::Part* p : arm_ob.ps) {
      if (p->model == &body) {
        for (const c::Vert& v : p->verts) arm_seam_x = std::min(arm_seam_x, std::fabs(v.pos[0]));
      } else if (p->model == &suit) {
        for (const c::Vert& v : p->verts) cuff_x = std::max(cuff_x, std::fabs(v.pos[0]));
      }
    }
    if (cuff_x <= 0.0) cuff_x = sh_cuff_x;
    if (arm_seam_x > 1e8 || cuff_x <= 0.0) continue;
    const double arm_keep_x = std::min(arm_seam_x, cuff_x) - kCuffOverlap;
    if (arm_keep_x <= kNeckKeepX) continue;

    for (c::Part* p : sh_ob.ps) {
      if (p->model != &body || p->native || p->ib.empty() || p->icount == 0) continue;
      if (p->ib.size() != static_cast<size_t>(p->icount) * 2) continue;
      const std::vector<uint16_t> idx = be::Reader(std::span<const uint8_t>(p->ib.data(), p->ib.size())).U16s(0, p->icount);
      std::vector<uint16_t> out;
      std::vector<tpr::Bytes> meshes;
      meshes.reserve(p->meshes.size());
      size_t kept = 0;
      for (const tpr::Bytes& m : p->meshes) {
        const size_t at = out.size();
        const uint32_t st = U32(m, 0x10), cnt = U32(m, 0x14);
        const size_t lo = std::min<size_t>(st, idx.size());
        const size_t hi = std::min<size_t>(static_cast<uint64_t>(st) + cnt, idx.size());
        std::vector<uint16_t> run;
        for (size_t k = lo; k < hi; ++k) {
          const uint16_t vi = idx[k];
          if (vi == 0xFFFF) {
            run.clear();
            continue;
          }
          run.push_back(vi);
          if (run.size() >= 3) {
            const uint16_t a = run[run.size() - 3], b = run[run.size() - 2], c = run[run.size() - 1];
            if (a == b || b == c || a == c) continue;
            if (a >= p->verts.size() || b >= p->verts.size() || c >= p->verts.size()) continue;
            const double xa = std::fabs(p->verts[a].pos[0]);
            const double xb = std::fabs(p->verts[b].pos[0]);
            const double xc = std::fabs(p->verts[c].pos[0]);
            const double x_min = std::min({xa, xb, xc});
            const double x_max = std::max({xa, xb, xc});
            if (x_min < kNeckKeepX || x_max >= arm_keep_x) {
              const std::array<uint16_t, 3> tri =
                  (run.size() % 2) ? std::array<uint16_t, 3>{a, b, c} : std::array<uint16_t, 3>{b, a, c};
              out.insert(out.end(), {tri[0], tri[1], tri[2], uint16_t(0xFFFF)});
              ++kept;
            }
          }
        }
        if (out.size() == at) out.insert(out.end(), {uint16_t(0), uint16_t(0), uint16_t(0), uint16_t(0xFFFF)});
        meshes.push_back(tpr::MeshPatch(m, std::nullopt, std::nullopt, at, out.size() - at));
      }
      if (kept == 0) continue;
      tpr::Bytes ib;
      ib.reserve(out.size() * 2);
      for (uint16_t vi : out) {
        ib.push_back(static_cast<uint8_t>(vi >> 8));
        ib.push_back(static_cast<uint8_t>(vi));
      }
      p->ib = std::move(ib);
      p->icount = static_cast<uint32_t>(out.size());
      p->meshes = std::move(meshes);
    }
  }
}

}  // namespace doa4::suitconv::chains
