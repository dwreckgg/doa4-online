// Suit converter (X040 Task 8): rule H3, Lei Fang's hair shapes. See doa4_suitconv_hair.h. Line numbers are the frozen
// snapshot's hair_port.py.

#include "doa4_suitconv_fp.h"

#include "doa4_suitconv_hair.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include "doa4_suitconv_be.h"
#include "doa4_suitconv_chains.h"
#include "doa4_suitconv_num.h"

namespace doa4::suitconv::hair {

namespace c = core;

namespace {

bool IsArm(int64_t bone) { return bone == 4 || bone == 8 || bone == 10 || bone == 14; }  // ARM (:28)
bool IsSolid(int64_t t) { return t == 1 || t == 2 || t == 4; }                         // SOLID (:29)

uint32_t U32(std::span<const uint8_t> d, int64_t o) { return be::Reader(d).U32(o); }
int32_t I32(std::span<const uint8_t> d, int64_t o) { return static_cast<int32_t>(U32(d, o)); }
double F32(std::span<const uint8_t> d, int64_t o) { return static_cast<double>(std::bit_cast<float>(U32(d, o))); }
Vec3 F3(std::span<const uint8_t> d, int64_t o) { return {F32(d, o), F32(d, o + 4), F32(d, o + 8)}; }
// struct.pack_into('>f', r, o, x) / ('>3f', ...): PackF32 refuses a finite value that overflows float32, as struct does
void PutF(std::vector<uint8_t>& r, int64_t o, double x) {
  be::PackIntoU32(r, o, std::bit_cast<uint32_t>(num::PackF32(x)));
}
void Put3F(std::vector<uint8_t>& r, int64_t o, const Vec3& v) {
  for (int k = 0; k < 3; ++k) PutF(r, o + 4 * k, v[k]);
}
std::vector<uint8_t> Bytes(std::span<const uint8_t> s) { return std::vector<uint8_t>(s.begin(), s.end()); }
// bytes[a:b].split(b'\0')[0] (decode('latin1') is byte for byte)
std::string CStr(std::span<const uint8_t> s) {
  const auto z = std::find(s.begin(), s.end(), uint8_t(0));
  return std::string(s.begin(), z);
}

// _chain(d, at0) (:36-47), its record bytes in chain order (no caller uses the offsets). The slice clamps at the end of d.
std::vector<std::vector<uint8_t>> Chain(std::span<const uint8_t> d, int64_t at0) {
  const be::Reader rd(d);
  std::vector<std::vector<uint8_t>> out;
  int64_t at = at0;
  int k = 0;
  while (true) {
    const int64_t size = rd.U32(at + 0xC);
    out.push_back(Bytes(rd.Slice(static_cast<uint64_t>(at), static_cast<uint64_t>(at + size))));
    ++k;
    const int64_t nxt = rd.U32(at + 8);
    c::Assert(k < 200, "hair port: chain does not end");
    if (!nxt) return out;
    at = at0 + nxt;
  }
}

// _map_record(rec, maps, node_of, body, o4_of) (:67-104) with its lookups in Python's order: node_of[bone], maps[did],
// body.joint[did], o4_of(bone). Its callers pass solid records only (rebuild filters them); a None there would be
// Python's TypeError at m[0].
std::vector<uint8_t> MapVia(std::span<const uint8_t> rec, const Context& ctx) {
  const int32_t t = I32(rec, 0), bone = I32(rec, 4);
  if (!IsSolid(t)) c::Fail("TypeError: 'NoneType' object is not subscriptable");
  const auto it = ctx.node_of.find(bone);
  if (it == ctx.node_of.end()) c::Fail("KeyError: " + std::to_string(bone));
  const int64_t did = it->second;
  const RetargetFn f = ctx.map_of(did);
  const Vec3 o2 = ctx.joint(did);
  const Vec3 o4 = ctx.o4_of(bone);
  return *MapRecord(rec, f, o2, o4);
}

}  // namespace

std::map<int64_t, int64_t> NodeOf(const std::map<int64_t, int64_t>& role) {
  std::map<int64_t, int64_t> node_of;
  std::string repr;  // the assert text's dict, in insertion order (here: role's order)
  for (const auto& [did, code] : role) {
    const int64_t b = code - 0x9000;
    if ((b == 0 || IsArm(b)) && !node_of.count(b)) {
      node_of[b] = did;
      repr += (repr.empty() ? "" : ", ") + std::to_string(b) + ": " + std::to_string(did);
    }
  }
  const auto z = node_of.find(0);
  c::Assert(z != node_of.end() && z->second == 0, "('rule H3: DOAX2 chest node', {" + repr + "})");
  return node_of;
}

int64_t O4Channel(const c::PyDict<int64_t, int64_t>& chan2id, int64_t bone) {
  const int64_t code = 0x9000 + bone;
  if (const int64_t* v = chan2id.Find(code)) return *v;
  for (const auto& [k, alts] : c::ChannelAliasTable()) {
    if (k != code) continue;
    for (int64_t a : alts)
      if (const int64_t* v = chan2id.Find(a)) return *v;
  }
  c::Fail("StopIteration");
}

std::optional<std::vector<uint8_t>> MapRecord(std::span<const uint8_t> rec, const RetargetFn& f, const Vec3& o2,
                                              const Vec3& o4) {
  std::vector<uint8_t> r = Bytes(rec);
  const int32_t t = I32(r, 0);
  (void)I32(r, 4);  // struct.unpack_from('>ii', r, 0) reads both words
  if (!IsSolid(t)) return std::nullopt;
  const Vec3 a0 = F3(r, 0x30);
  const Vec3 A{a0[0] + o2[0], a0[1] + o2[1], a0[2] + o2[2]};
  if (t == 1) {  // capsule (:78-89)
    const Vec3 d = F3(r, 0x40);
    const Vec3 B{A[0] + d[0], A[1] + d[1], A[2] + d[2]};
    const Vec3 A4 = f(A), B4 = f(B);
    const auto J = chains::Jac(f, Vec3{(A[0] + B[0]) / 2, (A[1] + B[1]) / 2, (A[2] + B[2]) / 2});
    const double ad[3] = {std::fabs(B[0] - A[0]), std::fabs(B[1] - A[1]), std::fabs(B[2] - A[2])};
    const size_t ax = num::NpArgmax(std::span<const double>(ad, 3));
    int oth[2], m = 0;
    for (int i = 0; i < 3; ++i)
      if (static_cast<size_t>(i) != ax) oth[m++] = i;
    const double rad = F32(r, 0x4C);
    double n[2];
    for (int q = 0; q < 2; ++q) {
      const double col[3] = {J[0][oth[q]], J[1][oth[q]], J[2][oth[q]]};
      n[q] = std::sqrt(num::NpDotFused(col, col, 3));  // np.linalg.norm of a 1-D vector: sqrt(x.dot(x))
    }
    const double r4 = rad * ((n[0] + n[1]) / 2);
    Put3F(r, 0x30, {A4[0] - o4[0], A4[1] - o4[1], A4[2] - o4[2]});
    Put3F(r, 0x40, {B4[0] - A4[0], B4[1] - A4[1], B4[2] - A4[2]});
    PutF(r, 0x4C, r4);
    return r;
  }
  const auto J = chains::Jac(f, A);
  double sq[9], cn[3];
  for (int row = 0; row < 3; ++row)
    for (int k = 0; k < 3; ++k) sq[3 * row + k] = J[row][k] * J[row][k];
  num::NpSumAxis0(sq, 3, cn);  // np.linalg.norm(J, axis=0) = sqrt(add.reduce(J*J, axis=0))
  const Vec3 norm{std::sqrt(cn[0]), std::sqrt(cn[1]), std::sqrt(cn[2])};
  if (t == 2) {  // sphere (:90-96): rad * mean(norm), the mean first
    const double rad = F32(r, 0x3C);
    const double r4 = rad * num::NpMean1D(norm);
    const Vec3 fa = f(A);
    Put3F(r, 0x30, {fa[0] - o4[0], fa[1] - o4[1], fa[2] - o4[2]});
    PutF(r, 0x3C, r4);
    return r;
  }
  // ellipsoid (:97-103)
  const Vec3 half = F3(r, 0x40);
  const Vec3 h4{half[0] * norm[0], half[1] * norm[1], half[2] * norm[2]};
  const Vec3 fa = f(A);
  Put3F(r, 0x30, {fa[0] - o4[0], fa[1] - o4[1], fa[2] - o4[2]});
  Put3F(r, 0x40, h4);
  return r;
}

std::vector<uint8_t> Link(const std::vector<KindRec>& recs, bool first_group_link) {
  std::vector<int64_t> offs;
  int64_t at = 0;
  for (const auto& [rec, k] : recs) {
    offs.push_back(at);
    at += static_cast<int64_t>(rec.size());
  }
  int64_t first_arm = 0;
  for (size_t i = 0; i < recs.size(); ++i)
    if (recs[i].second == Kind::kArm) {
      first_arm = offs[i];
      break;
    }
  std::vector<int64_t> bound_at;  // `_u32(r, 0x14) and recs[i][1] == 'arm'`: the word is read for every record
  for (size_t i = 0; i < recs.size(); ++i)
    if (U32(recs[i].first, 0x14) && recs[i].second == Kind::kArm) bound_at.push_back(offs[i]);
  std::vector<uint8_t> out;
  for (size_t i = 0; i < recs.size(); ++i) {
    std::vector<uint8_t> r = recs[i].first;
    const uint32_t sz = U32(r, 0xC);
    c::Assert(sz == r.size(),
              "('hair port: record size field', " + std::to_string(sz) + ", " + std::to_string(r.size()) + ")");
    be::PackIntoU32(r, 8, i + 1 < recs.size() ? offs[i + 1] : 0);
    be::PackIntoU32(r, 0x1C, i);
    if (recs[i].second == Kind::kHead) {
      be::PackIntoU32(r, 0x18, first_group_link ? first_arm : 0);
    } else if (U32(r, 0x14)) {
      int64_t later = 0;
      for (int64_t o : bound_at)
        if (o > offs[i]) {
          later = o;
          break;
        }
      be::PackIntoU32(r, 0x18, later);
    }
    out.insert(out.end(), r.begin(), r.end());
  }
  return out;
}

std::map<std::string, std::vector<std::vector<uint8_t>>> Doax2Cloths(std::span<const uint8_t> cat) {
  static const char kMc[] = "MULTI_CLOTH";
  const auto hit = std::search(cat.begin(), cat.end(), kMc, kMc + 11);
  c::Assert(hit != cat.end(), "hair port: the DOAX2 head has no MULTI_CLOTH");
  const int64_t mc = hit - cat.begin();
  const be::Reader rd(cat);
  std::map<std::string, std::vector<std::vector<uint8_t>>> out;
  const int64_t n = rd.U32(mc + 0x18);
  for (int64_t ci = 0; ci < n; ++ci) {
    const int64_t cl = mc + rd.U32(mc + rd.U32(mc + 0x1C) + 4 * ci);
    const int64_t no = cl + rd.U32(cl + 0x14);
    const std::string nm = CStr(rd.Slice(static_cast<uint64_t>(no), static_cast<uint64_t>(no + 16)));
    out[nm] = Chain(cat, cl + rd.U32(cl + 0x38));
  }
  return out;
}

std::vector<uint8_t> RebuildSpares(std::span<const uint8_t> spare, std::span<const uint8_t> x2_cat, std::string_view prefix,
                                   const Context& ctx) {
  const be::Reader sp(spare);
  const auto magic = sp.Slice(0, 11);
  if (magic.size() != 11 || std::memcmp(magic.data(), "SPARE_CHUNK", 11) != 0) throw ConvertError("AssertionError");
  const int64_t count = sp.U32(0x1C), table = sp.U32(0x20);
  const int64_t first = sp.U32(table);
  const auto cloths = Doax2Cloths(x2_cat);
  std::vector<std::vector<uint8_t>> blocks;
  for (int64_t i = 0; i < count; ++i) {
    const int64_t b = sp.U32(table + 4 * i);
    c::Assert(sp.U32(b + 0x10) == 0x90 && sp.U32(b + 0x28) == 0x90, "hair port: block header layout");
    const std::string name = CStr(sp.Slice(static_cast<uint64_t>(b + 0x40), static_cast<uint64_t>(b + 0x60)));
    const std::vector<std::vector<uint8_t>> old = Chain(spare, b + 0x90);
    const int64_t end = i + 1 < count ? static_cast<int64_t>(sp.U32(table + 4 * (i + 1))) : static_cast<int64_t>(spare.size());
    c::Assert(b + 0x90 + static_cast<int64_t>(sp.U32(b + 0x24)) == end, "hair port: blocks are not back to back");
    std::string key(prefix);  // prefix + name.replace('hair_', '', 1)
    {
      std::string nm = name;
      const size_t at = nm.find("hair_");
      if (at != std::string::npos) nm.erase(at, 5);
      key += nm;
    }
    const auto src = cloths.find(key);
    if (src == cloths.end()) {  // no DOAX2 cloth: the block kept
      blocks.push_back(Bytes(sp.Slice(static_cast<uint64_t>(b), static_cast<uint64_t>(b + 0x90 + sp.U32(b + 0x24)))));
      continue;
    }
    const std::vector<uint8_t>& head = old.at(0);
    c::Assert(I32(head, 0) == 8 && U32(head, 0x14) == 1,
              "hair port: DOA4 block does not open with a type-8 culling record");
    std::vector<KindRec> recs{{head, Kind::kHead}};
    for (const std::vector<uint8_t>& r : src->second) {
      const int32_t t = I32(r, 0), bone = I32(r, 4);
      if (bone == 0 && IsSolid(t) && !U32(r, 0x14)) recs.push_back({MapVia(r, ctx), Kind::kChest});
    }
    // the union (:159-170): the DOA4 block's own non-bound bone-0 solids, its non-bound bone-0 type-8 records, its arm solids
    std::vector<const std::vector<uint8_t>*> own_chest, planes, own_arm;
    for (size_t k = 1; k < old.size(); ++k)
      if (IsSolid(I32(old[k], 0)) && I32(old[k], 4) == 0 && !U32(old[k], 0x14)) own_chest.push_back(&old[k]);
    for (size_t k = 1; k < old.size(); ++k)
      if (I32(old[k], 0) == 8 && I32(old[k], 4) == 0 && !U32(old[k], 0x14)) planes.push_back(&old[k]);
    for (size_t k = 1; k < old.size(); ++k)
      if (IsArm(I32(old[k], 4))) own_arm.push_back(&old[k]);
    bool kinds = true;
    for (const auto* r : own_arm) kinds = kinds && IsSolid(I32(*r, 0)) && !U32(*r, 0x14);
    c::Assert(kinds, "hair port: DOA4 arm record kinds");
    for (const auto* r : own_chest) recs.push_back({*r, Kind::kChest});
    for (const auto* r : planes) recs.push_back({*r, Kind::kPlane});
    for (const auto* r : own_arm) recs.push_back({*r, Kind::kArm});
    int n_arm = 0;
    for (const std::vector<uint8_t>& r : src->second) {
      const int32_t t = I32(r, 0), bone = I32(r, 4);
      if (IsArm(bone)) {
        c::Assert(IsSolid(t), "('hair port: arm record of type', " + std::to_string(t) + ")");
        recs.push_back({MapVia(r, ctx), Kind::kArm});
        ++n_arm;
      }
    }
    const std::vector<uint8_t> chain = Link(recs, n_arm > 0);
    std::vector<uint8_t> blk = Bytes(sp.Slice(static_cast<uint64_t>(b), static_cast<uint64_t>(b + 0x90)));
    be::PackIntoU32(blk, 0x24, chain.size());
    blk.insert(blk.end(), chain.begin(), chain.end());
    blocks.push_back(std::move(blk));
  }
  std::vector<uint8_t> out = Bytes(sp.Slice(0, static_cast<uint64_t>(first)));
  std::vector<int64_t> offs;
  for (const auto& blk : blocks) {
    offs.push_back(static_cast<int64_t>(out.size()));
    out.insert(out.end(), blk.begin(), blk.end());
  }
  for (size_t i = 0; i < offs.size(); ++i) be::PackIntoU32(out, table + 4 * static_cast<int64_t>(i), offs[i]);
  return out;
}

std::vector<uint8_t> ExpandSailorBackSpares(std::span<const uint8_t> spare) {
  const be::Reader sp(spare);
  const auto magic = sp.Slice(0, 11);
  if (magic.size() != 11 || std::memcmp(magic.data(), "SPARE_CHUNK", 11) != 0) throw ConvertError("AssertionError");
  const int64_t count = sp.U32(0x1C), table = sp.U32(0x20);
  const int64_t first = sp.U32(table);
  std::vector<std::vector<uint8_t>> blocks;
  blocks.reserve(static_cast<size_t>(count));
  for (int64_t i = 0; i < count; ++i) {
    const int64_t b = sp.U32(table + 4 * i);
    c::Assert(sp.U32(b + 0x10) == 0x90 && sp.U32(b + 0x28) == 0x90, "hair port: block header layout");
    const int64_t end = i + 1 < count ? static_cast<int64_t>(sp.U32(table + 4 * (i + 1))) : static_cast<int64_t>(spare.size());
    c::Assert(b + 0x90 + static_cast<int64_t>(sp.U32(b + 0x24)) == end, "hair port: blocks are not back to back");
    std::vector<std::vector<uint8_t>> recs = Chain(spare, b + 0x90);
    if (!recs.empty() && I32(recs[0], 0) == 8 && I32(recs[0], 4) == 0 && U32(recs[0], 0x14) == 1) {
      // Enlarge the bone-0 bounding sphere so collar and lower-back colliders are never culled in forward-lean stances.
      Put3F(recs[0], 0x30, {0.0, 0.14, 0.0});
      PutF(recs[0], 0x60, 0.25);
    }
    std::optional<std::vector<uint8_t>> lower_back;
    for (size_t k = 1; k < recs.size(); ++k) {
      // The one on the spine only: Kokoro's and Lei Fang's shoulder ellipsoids lie behind the chest joint too and stay.
      const auto at_x = F3(recs[k], 0x30)[0];
      if (!lower_back && I32(recs[k], 0) == 4 && I32(recs[k], 4) == 0 && !U32(recs[k], 0x14) &&
          F3(recs[k], 0x30)[2] < 0.0 && at_x > -0.01 && at_x < 0.01) {
        // Upper-back bone-0 ellipsoid: expand to clear the sailor collar flap with margin.
        Put3F(recs[k], 0x30, {0.0, 0.192, -0.035});
        Put3F(recs[k], 0x40, {0.168, 0.148, 0.105});
        // Clone for lower-back torso ellipsoid (matching retail kas01's appended 5th bone-0 ellipsoid).
        std::vector<uint8_t> lb = recs[k];
        be::PackIntoU32(lb, 0x14, 0);
        be::PackIntoU32(lb, 0x18, 0);
        Put3F(lb, 0x30, {0.0, 0.030, -0.020});
        Put3F(lb, 0x40, {0.145, 0.135, 0.100});
        lower_back = std::move(lb);
      }
    }
    if (lower_back) recs.push_back(std::move(*lower_back));
    // Relink next (+0x08), ordinal (+0x1C), and head group link (+0x18 -> first arm record, matching retail kas01).
    std::vector<int64_t> roffs(recs.size(), 0);
    int64_t at = 0;
    int64_t first_arm = 0;
    for (size_t k = 0; k < recs.size(); ++k) {
      roffs[k] = at;
      if (k > 0 && first_arm == 0 && IsArm(I32(recs[k], 4))) first_arm = at;
      at += static_cast<int64_t>(recs[k].size());
    }
    std::vector<uint8_t> chain;
    chain.reserve(static_cast<size_t>(at));
    for (size_t k = 0; k < recs.size(); ++k) {
      std::vector<uint8_t>& r = recs[k];
      be::PackIntoU32(r, 8, k + 1 < recs.size() ? roffs[k + 1] : 0);
      be::PackIntoU32(r, 0x1C, static_cast<int64_t>(k));
      if (k == 0 && I32(r, 0) == 8 && U32(r, 0x14) == 1) be::PackIntoU32(r, 0x18, first_arm);
      chain.insert(chain.end(), r.begin(), r.end());
    }
    std::vector<uint8_t> blk = Bytes(sp.Slice(static_cast<uint64_t>(b), static_cast<uint64_t>(b + 0x90)));
    be::PackIntoU32(blk, 0x24, chain.size());
    blk.insert(blk.end(), chain.begin(), chain.end());
    blocks.push_back(std::move(blk));
  }
  std::vector<uint8_t> out = Bytes(sp.Slice(0, static_cast<uint64_t>(first)));
  std::vector<int64_t> offs;
  for (const auto& blk : blocks) {
    offs.push_back(static_cast<int64_t>(out.size()));
    out.insert(out.end(), blk.begin(), blk.end());
  }
  for (size_t i = 0; i < offs.size(); ++i) be::PackIntoU32(out, table + 4 * static_cast<int64_t>(i), offs[i]);
  return out;
}

std::vector<uint8_t> ExpandFrontChestSpares(std::span<const uint8_t> spare) {
  const be::Reader sp(spare);
  const auto magic = sp.Slice(0, 11);
  if (magic.size() != 11 || std::memcmp(magic.data(), "SPARE_CHUNK", 11) != 0) throw ConvertError("AssertionError");
  std::vector<uint8_t> out = Bytes(spare);
  const int64_t count = sp.U32(0x1C), table = sp.U32(0x20);
  for (int64_t i = 0; i < count; ++i) {
    const int64_t b = sp.U32(table + 4 * i);
    const int64_t base = b + 0x90;
    int64_t at = base;
    for (int k = 0; k < 200; ++k) {
      const int32_t t = I32(out, at), bone = I32(out, at + 4);
      const uint32_t bound = U32(out, at + 0x14);
      if (t == 4 && bone == 0 && !bound) {
        const Vec3 cc = F3(out, at + 0x30);
        const Vec3 hh = F3(out, at + 0x40);
        if (std::fabs(cc[0]) < 1e-4 && cc[1] >= 0.20 && cc[1] <= 0.26 && cc[2] < -0.01 && hh[0] >= 0.13) {
          Put3F(out, at + 0x30, {cc[0], cc[1], -0.008});
          Put3F(out, at + 0x40, {hh[0], std::max(hh[1], 0.072), std::max(hh[2], 0.106)});
        }
      }
      const int64_t nxt = U32(out, at + 8);
      if (!nxt) break;
      at = base + nxt;
    }
  }
  return out;
}

}  // namespace doa4::suitconv::hair
