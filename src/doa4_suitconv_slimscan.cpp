// Suit slim copies, Task 5: the bind guard, the copy layout and the triangle scan (see doa4_suitconv_slim.h). Each
// function names the Python function it ports (slim_addon.py, lod_chain.py, convert.py, tpr.py in
// doax2_work/physics_spike/scripts; found by name, the line numbers move). Every SlimError text is built here exactly as
// the Python f-string builds it ({:#x} as 0x... lower case, ints in decimal, {d * 1000:.3f} as %.3f).
//
// Player-file bytes: every read is bounds-checked (be::Reader). Where Python slices, the slice is clamped the same way
// (idx[st:st + cnt], m[0x70:0x74], m[0x80:0xC0]); where Python raises, the port throws ConvertError naming the Python
// exception type. Vertex records are read from the data section as Python reads them (vb + v * stride + offset), so a
// vertex past its VBUF's size but inside the data section is read, as in Python, and one past the data end refuses.
// Where Python would loop forever (a parent chain that cycles through duplicated ids), the port refuses.

#include "doa4_suitconv_fp.h"

#include "doa4_suitconv_slim.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <tuple>
#include <unordered_map>

namespace doa4::suitconv::slim {

using be::Reader;
using tpr::Fourcc;
using tpr::MakeFourcc;

namespace {

constexpr Fourcc kVbuf = MakeFourcc("VBUF");
constexpr Fourcc kIbuf = MakeFourcc("IBUF");
constexpr uint32_t kNotTex = 0xFFFFFFFFu;  // slim_addon.NOT_TEX

// slim_addon.T1_SIDES: (forearm draw code after T1, hand, upper arm)
constexpr std::array<std::array<uint32_t, 3>, 2> kT1Sides = {{{0x9120, 0x9005, 0x9008}, {0x9121, 0x900B, 0x900E}}};

// convert.py CHANNEL_ALIAS (a copy: core.cpp's kChannelAlias has internal linkage), in sorted code order
struct Alias {
  uint32_t code;
  uint32_t alt;
};
constexpr Alias kChannelAlias[] = {{0x9004, 0x9120}, {0x900A, 0x9121}, {0x9103, 0x9003}, {0x9109, 0x9009}};

[[noreturn]] void Fail(const std::string& what) { throw ConvertError(what); }

std::span<const uint8_t> S(const Bytes& b) { return std::span<const uint8_t>(b.data(), b.size()); }

std::string Hex(int64_t v) {  // f'{v:#x}'
  char buf[32];
  if (v < 0) {
    std::snprintf(buf, sizeof buf, "-0x%llx", static_cast<unsigned long long>(-v));
  } else {
    std::snprintf(buf, sizeof buf, "0x%llx", static_cast<unsigned long long>(v));
  }
  return buf;
}
std::string Dec(int64_t v) { return std::to_string(v); }

// Python's list[i] for a non-negative or negative index (IndexError otherwise)
template <class T>
const T& At(const std::vector<T>& v, int64_t i) {
  const int64_t n = static_cast<int64_t>(v.size());
  if (i < 0) i += n;
  if (i < 0 || i >= n) Fail("IndexError: list index out of range");
  return v[static_cast<size_t>(i)];
}

// Python's max(iterable) over doubles: the first item, replaced by each later item that is greater (`>`)
template <size_t N>
double PyMax(const std::array<double, N>& v) {
  double m = v[0];
  for (size_t i = 1; i < N; ++i)
    if (v[i] > m) m = v[i];
  return m;
}

// slim_addon._world_t: node id -> world translation (a later node of the same id wins, as in a dict)
std::unordered_map<int64_t, std::array<double, 3>> WorldT(const std::vector<tpr::Node>& nodes) {
  const auto W = tpr::WorldMats(nodes);
  std::unordered_map<int64_t, std::array<double, 3>> out;
  for (size_t i = 0; i < nodes.size(); ++i) out[nodes[i].id] = {W[i][12], W[i][13], W[i][14]};
  return out;
}

// repr([x[0] for x in groups]): 'main', an int, or ('state', NN)
std::string KindsRepr(const std::vector<MapGroup>& groups) {
  std::string s = "[";
  for (size_t i = 0; i < groups.size(); ++i) {
    if (i) s += ", ";
    const MapGroup& g = groups[i];
    if (g.kind == MapGroup::Kind::kMain) {
      s += "'main'";
    } else if (g.kind == MapGroup::Kind::kState) {
      s += "('state', " + Dec(g.value) + ")";
    } else {
      s += Dec(g.value);
    }
  }
  return s + "]";
}

// slim_addon._elem(dc, usage): the first element of stream 0 with this usage and usage index 0, END excluded
const tpr::DeclElem* ElemOf(const tpr::Decl& dc, uint8_t usage) {
  for (size_t i = 0; i + 1 < dc.elems.size(); ++i) {
    const tpr::DeclElem& e = dc.elems[i];
    if (e.a == 0 && e.e == usage && e.f == 0) return &e;
  }
  return nullptr;
}

// Issue #24: per-vertex normals for a decl that has none (see the caller): the sum of the unit normals of the triangles
// each vertex is in (its meshes' strips, degenerate triangles skipped), normalised; a vertex whose sum is zero gets
// (0, 1, 0). Plain sequential double arithmetic in triangle order, so the result is the same on every PC.
std::unordered_map<uint16_t, std::array<double, 3>> DerivedNormals(const std::vector<size_t>& meshes,
                                                                   const tpr::ObjGeo& g, const std::vector<uint16_t>& idx,
                                                                   int64_t vb, int64_t stride, const Bytes& data,
                                                                   const tpr::DeclElem& ep) {
  std::unordered_map<uint16_t, std::array<double, 3>> sum;
  std::unordered_map<uint16_t, std::array<double, 3>> pos;
  const auto at = [&](uint16_t v) -> const std::array<double, 3>& {
    auto it = pos.find(v);
    if (it != pos.end()) return it->second;
    const tpr::ElemValue p = tpr::DecodeElem(S(data), vb + static_cast<int64_t>(v) * stride + ep.b, ep.c);
    if (p.n < 3) Fail("IndexError: tuple index out of range");
    return pos.emplace(v, std::array<double, 3>{p.v[0], p.v[1], p.v[2]}).first->second;
  };
  for (size_t mi : meshes) {
    const Reader rm(S(g.meshes[mi]));
    const uint64_t st = rm.U32(0x10), cnt = rm.U32(0x14);
    const uint64_t a = std::min<uint64_t>(st, idx.size()), b = std::min<uint64_t>(st + cnt, idx.size());
    const std::span<const uint16_t> run(idx.data() + a, b > a ? static_cast<size_t>(b - a) : 0);
    for (const auto& tri : core::StripTris(run)) {
      const auto p0 = at(tri[0]), p1 = at(tri[1]), p2 = at(tri[2]);
      const std::array<double, 3> e1{p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
      const std::array<double, 3> e2{p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
      std::array<double, 3> n{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2],
                              e1[0] * e2[1] - e1[1] * e2[0]};
      const double len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
      if (!(len > 0.0) || !std::isfinite(len)) continue;
      for (double& c : n) c /= len;
      for (uint16_t v : tri) {
        auto& acc = sum[v];
        for (int c = 0; c < 3; ++c) acc[c] += n[c];
      }
    }
  }
  for (auto& [v, n] : sum) {
    const double len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (len > 0.0 && std::isfinite(len)) {
      for (double& c : n) c /= len;
    } else {
      n = {0.0, 1.0, 0.0};
    }
  }
  return sum;
}

// slim_addon._heaviest(slots, ws): sum per bone over the palette slots (weight slots past the palette name no bone;
// plain sequential w.get(b, 0.0) + ws[k]), then max(sorted(w), key=w): the first maximum in ascending bone order.
int64_t Heaviest(const std::vector<int64_t>& slots, const tpr::ElemValue& ws) {
  std::vector<std::pair<int64_t, double>> w;  // few slots: a linear map
  for (size_t k = 0; k < slots.size(); ++k) {
    if (static_cast<int>(k) >= ws.n) continue;
    const int64_t b = slots[k];
    auto it = std::find_if(w.begin(), w.end(), [b](const auto& p) { return p.first == b; });
    if (it == w.end()) {
      w.emplace_back(b, 0.0 + ws.v[k]);
    } else {
      it->second = it->second + ws.v[k];
    }
  }
  if (w.empty()) Fail("ValueError: max() iterable argument is empty");
  std::sort(w.begin(), w.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  size_t best = 0;
  for (size_t i = 1; i < w.size(); ++i)
    if (w[i].second > w[best].second) best = i;
  return w[best].first;
}

// slim_addon._t1_objects(suit): the wrist-T1 forearm objects
std::vector<int64_t> T1Objects(const Suit& suit) {
  std::map<uint32_t, int64_t> code_obj;  // setdefault: the first row per code
  for (const auto& [c, i] : suit.main) code_obj.emplace(c, i);
  std::vector<int64_t> out;
  for (const auto& side : kT1Sides) {
    const auto fa = code_obj.find(side[0]);
    if (fa == code_obj.end() || !code_obj.count(side[1]) || !code_obj.count(side[2])) continue;
    const auto& pal = At(suit.info, fa->second).palette;
    if (pal.size() == 2 && pal[0] == code_obj[side[1]] && pal[1] == code_obj[side[2]]) out.push_back(fa->second);
  }
  return out;
}

// slim_addon._slot_bones(suit, oid, t1, neck): palette slot -> bone id; empty optional for no palette
std::optional<std::vector<int64_t>> SlotBones(const Suit& suit, int64_t oid, const std::vector<int64_t>& t1,
                                              std::optional<int64_t> neck) {
  const auto& pal = At(suit.info, oid).palette;
  if (pal.empty()) return std::nullopt;
  if (std::find(t1.begin(), t1.end(), oid) != t1.end()) return std::vector<int64_t>{oid, oid};  // rule T1
  if (neck && oid == *neck && pal.size() == 2 && pal[0] == pal[1]) return std::vector<int64_t>{oid, pal[1]};  // rule N2
  return std::vector<int64_t>(pal.begin(), pal.end());
}

Bytes SliceBytes(std::span<const uint8_t> m, uint64_t a, uint64_t b) {  // m[a:b], clamped
  const auto s = Reader(m).Slice(a, b);
  return Bytes(s.begin(), s.end());
}

}  // namespace

// ---------------------------------------------------------------- reference
// slim_addon.ref_groups
std::vector<MapGroup> RefGroups(const core::Model& ref) {
  const Bytes& cat = ref.Cat();
  std::optional<uint32_t> t2;
  for (const auto& [t, v] : tpr::CatDir(S(cat)))
    if (t == 2) t2 = v;  // dict(cat_dir(...)): the last value of a type wins
  if (!t2) Fail("KeyError: 2");
  return ParseMap(S(cat), *t2).first;
}

// convert.channel_map
std::map<uint32_t, int64_t> ChannelMap(const core::Model& ref) {
  const auto groups = RefGroups(ref);
  const auto& main = groups.at(0).items;
  std::unordered_map<int64_t, int64_t> depth;
  const int64_t n = static_cast<int64_t>(ref.hie.size());
  for (int64_t k = 0; k < n; ++k) {
    int64_t d = 0, j = k;
    while (ref.Hie(j).parent >= 0) {
      j = ref.Hie(j).parent;
      if (++d > n) Fail("RecursionError: the reference's Hie parent chain loops");  // Python: never ends
    }
    depth[ref.hie[static_cast<size_t>(k)].id] = d;
  }
  const auto depth_of = [&depth](int64_t nid) {
    const auto it = depth.find(nid);
    if (it == depth.end()) Fail("KeyError: " + Dec(nid));
    return it->second;
  };
  std::map<uint32_t, int64_t> out;
  for (const auto& [code, nid] : main) {
    // a channel on two nodes: the shallowest wins, then the lowest id
    const auto it = out.find(code);
    if (it == out.end() || std::make_pair(depth_of(nid), int64_t(nid)) < std::make_pair(depth_of(it->second), it->second))
      out[code] = nid;
  }
  for (const Alias& a : kChannelAlias)
    if (!out.count(a.code)) {
      const auto it = out.find(a.alt);
      if (it != out.end()) out[a.code] = it->second;
    }
  return out;
}

// ---------------------------------------------------------------- bind guard
// slim_addon.bind_guard
void BindGuard(const Suit& suit, const core::Model& ref) {
  const auto st = WorldT(suit.nodes), rt = WorldT(ref.hie);
  const auto groups = RefGroups(ref);
  for (const auto& [code, nid] : groups.at(0).items) {
    const auto s = st.find(nid);
    if (s == st.end())
      Fail(suit.name + ": reference node " + Dec(nid) + " (" + Hex(code) + ") missing from the suit");
    const auto r = rt.find(nid);
    if (r == rt.end()) Fail("KeyError: " + Dec(nid));
    std::array<double, 3> diff{};
    for (int a = 0; a < 3; ++a) diff[a] = std::fabs(s->second[a] - r->second[a]);
    const double d = PyMax(diff);
    if (d > 1e-5) {
      char mm[64];
      std::snprintf(mm, sizeof mm, "%.3f", d * 1000);
      Fail(suit.name + ": node " + Dec(nid) + " (" + Hex(code) + ") is " + mm + " mm from the reference bind");
    }
  }
}

// ---------------------------------------------------------------- frames
// lod_chain._frame
Frame FrameOf(const std::vector<double>& w) {
  if (w.size() < 15) Fail("IndexError: list index out of range");
  Frame f;
  f.R = {{{w[0], w[1], w[2]}, {w[4], w[5], w[6]}, {w[8], w[9], w[10]}}};
  std::array<double, 9> dev{};
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 3; ++c) dev[3 * r + c] = std::fabs(f.R[r][c] - (r == c ? 1.0 : 0.0));
  f.t = {w[12], w[13], w[14]};
  f.dev = PyMax(dev);
  return f;
}

// lod_chain._to_local
std::array<double, 3> ToLocal(const std::array<double, 3>& v, const Frame& f, bool direction) {
  std::array<double, 3> q = v;
  if (!direction)
    for (int a = 0; a < 3; ++a) q[a] = v[a] - f.t[a];
  if (f.dev < 1e-6) return q;
  std::array<double, 3> out{};
  for (int j = 0; j < 3; ++j) {
    num::PySum s;  // builtin sum() from the int 0
    for (int i = 0; i < 3; ++i) {
      const double prod = q[i] * f.R[j][i];
      s.Add(prod);
    }
    out[j] = s.Result();
  }
  return out;
}

// ---------------------------------------------------------------- layout
const CopyGroup& Layout::Of(int kind) const {
  if (kind == 2) return g2;
  if (kind == 4) return g4;
  Fail("KeyError: " + Dec(kind));
}

// slim_addon.Layout.__init__
Layout MakeLayout(const Suit& suit, const core::Model& ref) {
  const auto groups = RefGroups(ref);
  Layout lay;
  int64_t first = static_cast<int64_t>(suit.nodes.size());
  for (int kind : {2, 4}) {
    CopyGroup& cg = kind == 2 ? lay.g2 : lay.g4;
    const MapGroup* g = nullptr;
    int count = 0;
    for (size_t i = 1; i < groups.size(); ++i)
      if (groups[i].kind == MapGroup::Kind::kMarker && groups[i].value == kind) {
        if (!count) g = &groups[i];
        ++count;
      }
    if (count != 1)
      Fail(suit.name + ": reference has no single group " + Hex(kind) + " (" + KindsRepr(groups) + ")");
    cg.rows = g->items;
    std::set<int64_t> idset;
    for (const auto& [c, i] : cg.rows) idset.insert(i);
    cg.ids.assign(idset.begin(), idset.end());
    if (cg.ids.size() != cg.rows.size()) Fail(suit.name + ": a group-" + Hex(kind) + " node named twice in the reference");
    for (size_t k = 0; k < cg.ids.size(); ++k) cg.new_id[cg.ids[k]] = first + static_cast<int64_t>(k);
    first += static_cast<int64_t>(cg.ids.size());
  }
  for (size_t i = 1; i < groups.size(); ++i) lay.kinds.emplace_back(groups[i].kind, groups[i].value);
  lay.allnodes = suit.nodes;
  for (int kind : {2, 4}) {
    CopyGroup& cg = kind == 2 ? lay.g2 : lay.g4;
    const auto& nid = cg.new_id;
    for (int64_t old : cg.ids) {
      const int64_t* at = ref.id2node.Find(old);
      if (!at) Fail("KeyError: " + Dec(old));
      const tpr::Node& nd = ref.Hie(*at);
      int64_t par = -1;
      if (nd.parent >= 0) {
        const int64_t pid = ref.Hie(nd.parent).id;
        const auto p = nid.find(pid);
        if (p == nid.end())
          Fail(suit.name + ": group-" + Hex(kind) + " node " + Dec(old) + " has its parent " + Dec(pid) +
               " outside the group");
        par = p->second;  // appended in id order: Hie index = new id
      }
      std::vector<int64_t> ch;
      for (int64_t c : nd.children) {
        const int64_t cid = ref.Hie(c).id;
        const auto ci = nid.find(cid);
        if (ci != nid.end()) {
          ch.push_back(ci->second);
        } else if (kind == 4) {  // shadow_chain takes every child (its subtree is exactly the group)
          Fail(suit.name + ": shadow node " + Dec(old) + " has a child " + Dec(cid) + " outside the group");
        }
        // group 0x02: children outside the group are left out
      }
      tpr::Node out = nd;  // tpr.Node(nd.mat, nid[old], par, ch): the matrix kept, the tail empty
      out.id = nid.at(old);
      out.parent = par;
      out.children = std::move(ch);
      out.tail.clear();
      cg.nodes.push_back(std::move(out));
    }
    lay.allnodes.insert(lay.allnodes.end(), cg.nodes.begin(), cg.nodes.end());
  }
  const auto W = tpr::WorldMats(lay.allnodes);
  for (size_t k = 0; k < lay.allnodes.size(); ++k) lay.frame[lay.allnodes[k].id] = FrameOf(W[k]);
  // a channel on several copy nodes: the shallowest node, then the lowest id
  for (int kind : {2, 4}) {
    CopyGroup& cg = kind == 2 ? lay.g2 : lay.g4;
    std::map<int64_t, std::optional<int64_t>> par_of;
    for (const auto& nd : cg.nodes)
      par_of[nd.id] = nd.parent >= 0 ? std::optional<int64_t>(At(lay.allnodes, nd.parent).id) : std::nullopt;
    const int64_t limit = static_cast<int64_t>(cg.nodes.size());
    const auto depth = [&](int64_t n) {
      int64_t d = 0;
      for (;;) {
        const auto it = par_of.find(n);
        if (it == par_of.end()) Fail("KeyError: " + Dec(n));
        if (!it->second) return d;
        n = *it->second;
        if (++d > limit) Fail(suit.name + ": group-" + Hex(kind) + " parent chain loops");  // Python: never ends
      }
    };
    for (const auto& [c, i] : cg.rows) {
      const int64_t n = cg.new_id.at(i);
      const auto it = cg.node_of_code.find(c);
      if (it == cg.node_of_code.end() || std::make_pair(depth(n), n) < std::make_pair(depth(it->second), it->second))
        cg.node_of_code[c] = n;
    }
  }
  return lay;
}

// ---------------------------------------------------------------- scan
// slim_addon._scan
// Issue #24 (cri05): objects that belong only to a state group (0x60 NN) in the suit's own type-2 map and are not part
// of any hierarchy subtree holding a main-group channel are hidden cutscene/toggle props (e.g. Christie's cri05 obj 0,
// 8322 verts, parent -1, state 0x10). Scanning them bakes the hidden prop onto the root reflection/shadow node.
std::set<int64_t> StateOnlyObjects(const Suit& suit) {
  std::set<int64_t> state_ids;
  for (size_t gi = 1; gi < suit.groups.size(); ++gi) {
    const MapGroup& g = suit.groups[gi];
    if (g.kind != MapGroup::Kind::kState) continue;
    for (const auto& [code, id] : g.items) state_ids.insert(id);
  }
  if (state_ids.empty()) return {};
  std::set<int64_t> main_ids;
  for (const auto& [code, id] : suit.main) main_ids.insert(id);
  std::set<int64_t> in_main_tree;
  const size_t n = suit.nodes.size();
  for (size_t k = 0; k < n; ++k) {
    if (suit.nodes[k].parent >= 0) continue;
    std::vector<int64_t> stack = {static_cast<int64_t>(k)};
    std::vector<uint8_t> visited(n, 0);
    std::set<int64_t> sub;
    bool has_main = false;
    while (!stack.empty()) {
      const int64_t p = stack.back();
      stack.pop_back();
      if (p < 0 || static_cast<size_t>(p) >= n || visited[static_cast<size_t>(p)]) continue;
      visited[static_cast<size_t>(p)] = 1;
      const int64_t id = suit.nodes[static_cast<size_t>(p)].id;
      sub.insert(id);
      if (main_ids.count(id)) has_main = true;
      for (int64_t c : suit.nodes[static_cast<size_t>(p)].children) stack.push_back(c);
    }
    if (has_main) in_main_tree.insert(sub.begin(), sub.end());
  }
  std::set<int64_t> out;
  std::vector<uint8_t> visited_out(n, 0);
  for (size_t k = 0; k < n; ++k) {
    const int64_t id = suit.nodes[k].id;
    if (!state_ids.count(id) || in_main_tree.count(id)) continue;
    std::vector<int64_t> stack = {static_cast<int64_t>(k)};
    while (!stack.empty()) {
      const int64_t p = stack.back();
      stack.pop_back();
      if (p < 0 || static_cast<size_t>(p) >= n || visited_out[static_cast<size_t>(p)]) continue;
      visited_out[static_cast<size_t>(p)] = 1;
      const int64_t sid = suit.nodes[static_cast<size_t>(p)].id;
      if (in_main_tree.count(sid)) continue;
      out.insert(sid);
      for (int64_t c : suit.nodes[static_cast<size_t>(p)].children) stack.push_back(c);
    }
  }
  return out;
}

Scan ScanKind(const Suit& suit, const core::Model& ref, const Layout& lay, int kind) {
  const std::string& name = suit.name;
  const auto chan2id = ChannelMap(ref);
  std::unordered_map<int64_t, uint32_t> id2chan;  // the lowest code per node id
  for (const auto& [code, nid] : chan2id) id2chan.emplace(nid, code);
  std::unordered_map<int64_t, std::optional<int64_t>> parent;
  for (const auto& nd : suit.nodes) {
    std::optional<int64_t> p;
    if (nd.parent >= 0) {
      if (static_cast<uint64_t>(nd.parent) >= suit.nodes.size()) Fail("IndexError: list index out of range");
      p = suit.nodes[static_cast<size_t>(nd.parent)].id;
    }
    parent[nd.id] = p;
  }
  const auto& noc = lay.Of(kind).node_of_code;
  if (!noc.count(0x9002)) Fail(name + ": reference group " + Hex(kind) + " has no 0x9002 row");
  const int64_t root_node = noc.at(0x9002);
  const size_t walk_limit = suit.nodes.size() + 1;
  const auto target = [&](int64_t d) -> int64_t {
    std::optional<int64_t> cur = d;
    for (size_t steps = 0; cur; ++steps) {
      if (steps > walk_limit) Fail(name + ": the suit's parent chain from node " + Dec(d) + " loops");  // Python: never ends
      const auto c = id2chan.find(*cur);
      if (c != id2chan.end()) {
        const auto n = noc.find(c->second);
        if (n != noc.end()) return n->second;
      }
      const auto p = parent.find(*cur);
      cur = p == parent.end() ? std::nullopt : p->second;
    }
    return root_node;
  };
  const auto t1 = T1Objects(suit);
  std::optional<int64_t> neck;
  for (const auto& [c, i] : suit.main)
    if (c == 0x9101) {
      neck = i;
      break;
    }
  const auto own = WorldT(suit.nodes);
  std::vector<size_t> vbr = suit.x.OfType(kVbuf), ibr = suit.x.OfType(kIbuf);
  const Bytes& data = suit.x.data;
  const Reader rd(S(data));

  Scan out;
  // matkey -> dense id, then (node, matkey id) -> key id (kind 4: matkey id 0)
  using MatKey = std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, Bytes, Bytes>;
  std::map<MatKey, uint32_t> matkeys;
  std::vector<const MatKey*> matkey_of;  // matkey id -> its tuple (std::map nodes do not move)
  std::map<std::pair<int64_t, uint32_t>, uint32_t> key_ids;
  // per-decl vertex caches (Python's `cache`), stamped by decl so nothing is cleared between decls
  std::vector<uint32_t> vstamp(0x10000, 0), vcache(0x10000, 0), bstamp(0x10000, 0);
  std::vector<int64_t> bcache(0x10000, 0);
  uint32_t stamp = 0;
  std::vector<std::array<double, 3>> vpos, vnrm;
  std::vector<std::array<double, 2>> vuv;
  std::vector<std::pair<uint8_t, uint8_t>> vn;  // (nrm_n, uv_n) per vid
  uint32_t t = 0;

  const std::set<int64_t> state_only = StateOnlyObjects(suit);

  for (size_t oid = 0; oid < suit.geo.size(); ++oid) {
    if (state_only.count(static_cast<int64_t>(oid))) continue;
    const tpr::ObjGeo& g = suit.geo[oid];
    const tpr::ObjInfo& inf = At(suit.info, static_cast<int64_t>(oid));
    const auto jo = own.find(static_cast<int64_t>(oid));
    if (jo == own.end()) Fail(name + ": object " + Dec(static_cast<int64_t>(oid)) + " has no node of that id");
    const std::array<double, 3> j = jo->second;
    const auto slots = SlotBones(suit, static_cast<int64_t>(oid), t1, neck);
    for (size_t k = 0; k < g.decls.size(); ++k) {
      const tpr::Decl& dc = g.decls[k];
      std::vector<size_t> meshes;
      for (size_t mi = 0; mi < g.meshes.size(); ++mi)
        if (Reader(S(g.meshes[mi])).U32(8) == k) meshes.push_back(mi);
      if (meshes.empty()) continue;
      const int64_t vb = tpr::BufSpan(S(suit.x.res[At(vbr, dc.Vb())].blob)).first;
      const int64_t stride = dc.Stride();
      const int64_t ib0 = tpr::BufSpan(S(suit.x.res[At(ibr, dc.head[2])].blob)).first;
      if (static_cast<uint64_t>(ib0) > data.size()) Fail("struct.error: offset out of range for the data");
      const std::vector<uint16_t> idx = rd.U16s(ib0, dc.head[3]);
      const tpr::DeclElem *ep = ElemOf(dc, 0), *en = ElemOf(dc, 3), *eu = ElemOf(dc, 5), *ew = ElemOf(dc, 1);
      // Issue #24 (beyond the Python tool, which refuses such a decl): a kind-2 decl with a uv0 but no normal (Christie's
      // cutscene costume cri05, object 0 decl 1: position, vertex colour, uv0) gets each vertex's normal derived from
      // its triangles, so the costume still gets a reflection copy. Every input the Python tool accepts has a normal in
      // each decl and never reaches this, so the oracle's byte-for-byte outputs are unchanged.
      const std::unordered_map<uint16_t, std::array<double, 3>> derived =
          kind == 2 && !en && eu && ep ? DerivedNormals(meshes, g, idx, vb, stride, data, *ep)
                                       : std::unordered_map<uint16_t, std::array<double, 3>>{};
      ++stamp;
      const auto corner = [&](uint16_t v) -> uint32_t {
        if (vstamp[v] == stamp) return vcache[v];
        const int64_t o = vb + static_cast<int64_t>(v) * stride;
        if (!ep) Fail("TypeError: 'NoneType' object is not subscriptable");
        const tpr::ElemValue p = tpr::DecodeElem(S(data), o + ep->b, ep->c);
        if (p.n < 3) Fail("IndexError: tuple index out of range");
        std::array<double, 3> pos;
        for (int a = 0; a < 3; ++a) pos[a] = p.v[a] + j[a];
        std::array<double, 3> nrm{};
        std::array<double, 2> uv{};
        uint8_t nn = 0, un = 0;
        if (kind == 2) {
          if (!eu)
            Fail(name + ": object " + Dec(static_cast<int64_t>(oid)) + " decl " + Dec(static_cast<int64_t>(k)) +
                 " has no normal or uv0");
          const tpr::ElemValue eu_v = tpr::DecodeElem(S(data), o + eu->b, eu->c);
          un = static_cast<uint8_t>(std::min(eu_v.n, 2));
          if (en) {
            const tpr::ElemValue en_v = tpr::DecodeElem(S(data), o + en->b, en->c);
            nn = static_cast<uint8_t>(std::min(en_v.n, 3));
            for (int a = 0; a < nn; ++a) nrm[a] = en_v.v[a];
          } else {
            const auto dn = derived.find(v);
            nrm = dn != derived.end() ? dn->second : std::array<double, 3>{0.0, 1.0, 0.0};
            nn = 3;
          }
          for (int a = 0; a < un; ++a) uv[a] = eu_v.v[a];
        }
        const uint32_t vid = static_cast<uint32_t>(out.vid_src.size());
        out.vid_src.push_back({static_cast<uint32_t>(oid), static_cast<uint32_t>(k), v});
        vpos.push_back(pos);
        vnrm.push_back(nrm);
        vuv.push_back(uv);
        vn.emplace_back(nn, un);
        vstamp[v] = stamp;
        vcache[v] = vid;
        return vid;
      };
      const auto bone = [&](uint16_t v) -> int64_t {
        if (!slots || !ew) return static_cast<int64_t>(oid);
        if (bstamp[v] == stamp) return bcache[v];
        const tpr::ElemValue ws = tpr::DecodeElem(S(data), vb + static_cast<int64_t>(v) * stride + ew->b, ew->c);
        const int64_t b = Heaviest(*slots, ws);
        bstamp[v] = stamp;
        bcache[v] = b;
        return b;
      };
      for (size_t mi : meshes) {
        const Bytes& m = g.meshes[mi];
        const auto texs = tpr::MeshTextures(S(m));
        if (texs.empty()) Fail("IndexError: list index out of range");
        const uint32_t tex = texs[0].texture;
        if (mi >= inf.infos.size()) Fail("IndexError: list index out of range");
        const auto mf = Reader(S(inf.infos[mi])).U32s(0, 8);
        uint32_t mk = 0;
        if (kind == 2) {
          if (tex == kNotTex) continue;  // lod_chain.py: no stage-0 texture, not in the reflection
          if (mf[2] != 2 && mf[2] != 4 && mf[2] != 8)  // lod_chain.LOD_PASS = {2: 2, 4: 4, 8: 8}
            Fail(name + ": object " + Dec(static_cast<int64_t>(oid)) + " mesh " + Dec(static_cast<int64_t>(mi)) +
                 " draw pass " + Dec(mf[2]));
          MatKey key{tex, mf[2], mf[4], Reader(S(m)).U32(4), SliceBytes(S(m), 0x70, 0x74), SliceBytes(S(m), 0x80, 0xC0)};
          const auto it = matkeys.find(key);
          if (it == matkeys.end()) {
            mk = static_cast<uint32_t>(matkeys.size());
            matkey_of.push_back(&matkeys.emplace(std::move(key), mk).first->first);
          } else {
            mk = it->second;
          }
        }
        const Reader rm(S(m));
        const uint64_t st = rm.U32(0x10), cnt = rm.U32(0x14);
        const uint64_t a = std::min<uint64_t>(st, idx.size()), b = std::min<uint64_t>(st + cnt, idx.size());
        const std::span<const uint16_t> run(idx.data() + a, b > a ? static_cast<size_t>(b - a) : 0);
        for (const auto& tri : core::StripTris(run)) {
          const int64_t node = target(bone(tri[0]));
          const auto kk = std::make_pair(node, mk);
          auto ki = key_ids.find(kk);
          if (ki == key_ids.end()) {
            ki = key_ids.emplace(kk, static_cast<uint32_t>(out.keys.size())).first;
            ScanKey sk;
            sk.node = node;
            if (kind == 2) {
              const MatKey* mkp = matkey_of[mk];
              sk.tex = std::get<0>(*mkp);
              sk.pass = std::get<1>(*mkp);
              sk.flag = std::get<2>(*mkp);
              sk.word4 = std::get<3>(*mkp);
              sk.m70 = std::get<4>(*mkp);
              sk.m80 = std::get<5>(*mkp);
              sk.matsrc = m;  // matsrc[key] = m only when the key is new: the first mesh
            }
            out.keys.push_back(std::move(sk));
          }
          Tri tr;
          tr.key = ki->second;
          for (int ci = 0; ci < 3; ++ci) {
            const uint32_t vid = corner(tri[ci]);
            tr.vid[ci] = vid;
            tr.pos[ci] = vpos[vid];
            tr.payload[ci] = 3 * t + static_cast<uint32_t>(ci);
            ScanPayload pl;
            pl.vid = vid;
            pl.tri = t;
            pl.corner = static_cast<uint8_t>(ci);
            pl.nrm_n = vn[vid].first;
            pl.uv_n = vn[vid].second;
            pl.nrm = vnrm[vid];
            pl.uv = vuv[vid];
            out.payload.push_back(pl);
          }
          out.tris.push_back(tr);
          ++t;
        }
      }
    }
  }
  return out;
}

// ---------------------------------------------------------------- CopyMode::kSlimV2 scan (Level::kX043)
namespace {

constexpr double kV2JointBand = 0.032;
constexpr double kV2JointBand2 = kV2JointBand * kV2JointBand;
constexpr double kV2JointCap = 0.050;
constexpr double kV2JointCap2 = kV2JointCap * kV2JointCap;
constexpr double kV2CoverCell = 0.015;
constexpr double kV2MarginLo = 0.0002;
constexpr double kV2MarginHi = 0.018;
constexpr double kV2LatMax = 0.012;
constexpr double kV2LatMax2 = kV2LatMax * kV2LatMax;
constexpr double kV2TriDotMin = 0.25;
constexpr double kV2VertDotMin = 0.35;
constexpr double kV2BaryEps = 0.05;
constexpr double kV2TuckDist = 0.006;
constexpr double kV2CoordLimit = 1e6;
constexpr int64_t kV2MaxTriSpanCells = 64;
constexpr uint32_t kCellEmptyTex = 0xFFFFFFFFu;
constexpr uint32_t kCellMultiTex = 0xFFFFFFFEu;

std::array<double, 3> UnitNrm(const std::array<double, 3>& n, uint8_t nn) {
  if (nn < 3) return {0.0, 1.0, 0.0};
  const double len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  if (!(len > 1e-12) || !std::isfinite(len)) return {0.0, 1.0, 0.0};
  return {n[0] / len, n[1] / len, n[2] / len};
}

struct CellKey3 {
  int64_t x, y, z;
  bool operator==(const CellKey3& o) const { return x == o.x && y == o.y && z == o.z; }
};

struct CellKey3Hash {
  size_t operator()(const CellKey3& k) const {
    uint64_t h = static_cast<uint64_t>(k.x) * 0x9e3779b97f4a7c15ull;
    h ^= static_cast<uint64_t>(k.y) * 0xc2b2ae3d27d4eb4full;
    h ^= static_cast<uint64_t>(k.z) * 0x165667b19e3779f9ull;
    h ^= h >> 30;
    h *= 0xbf58476d1ce4e5b9ull;
    h ^= h >> 27;
    h *= 0x94d049bb133111ebull;
    h ^= h >> 31;
    return static_cast<size_t>(h);
  }
};

struct CoverCell {
  uint32_t tex_tag = kCellEmptyTex;
  std::vector<uint32_t> items;
  void Add(uint32_t idx, uint32_t tex) {
    if (tex_tag == kCellEmptyTex) {
      tex_tag = tex;
    } else if (tex_tag != tex) {
      tex_tag = kCellMultiTex;
    }
    items.push_back(idx);
  }
  bool HasOtherTex(uint32_t tex) const { return tex_tag != kCellEmptyTex && tex_tag != tex; }
};

bool SafeCellCoord(double v, int64_t* out) {
  if (!std::isfinite(v) || std::fabs(v) > kV2CoordLimit) return false;
  *out = static_cast<int64_t>(std::floor(v / kV2CoverCell));
  return true;
}

struct RawTriV2 {
  std::array<uint32_t, 3> uvid;
  uint32_t mk;
  uint32_t tex;
  uint32_t pass;
  const Bytes* mesh_ptr;
};

struct CoverTri {
  std::array<double, 3> p0, e1, e2, fn;
  uint32_t tex;
};

// Purely geometric covered-vertex detector (order-independent existential predicate): returns 1 for an opaque (pass 2)
// surface vertex when a different-texture opaque triangle or vertex sits 0.2..18 mm outward along +n_v.
std::vector<uint8_t> DetectCoveredV2(const std::vector<std::array<double, 3>>& uvpos,
                                     const std::vector<std::array<double, 3>>& uvnrm,
                                     const std::vector<uint32_t>& uvtex, const std::vector<uint32_t>& uvpass,
                                     const std::vector<RawTriV2>& raw_tris) {
  std::unordered_map<CellKey3, CoverCell, CellKey3Hash> tgrid;
  std::vector<CoverTri> tri_data;
  tri_data.reserve(raw_tris.size());
  for (const RawTriV2& rt : raw_tris) {
    if (rt.pass != 2) continue;
    const auto& p0 = uvpos[rt.uvid[0]];
    const auto& p1 = uvpos[rt.uvid[1]];
    const auto& p2 = uvpos[rt.uvid[2]];
    const std::array<double, 3> e1{p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
    const std::array<double, 3> e2{p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
    std::array<double, 3> fn{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2],
                             e1[0] * e2[1] - e1[1] * e2[0]};
    const double nl = std::sqrt(fn[0] * fn[0] + fn[1] * fn[1] + fn[2] * fn[2]);
    if (!(nl > 1e-12) || !std::isfinite(nl)) continue;
    fn = {fn[0] / nl, fn[1] / nl, fn[2] / nl};
    int64_t x0, x1, y0, y1, z0, z1;
    if (!SafeCellCoord(std::min({p0[0], p1[0], p2[0]}) - kV2MarginHi, &x0) ||
        !SafeCellCoord(std::max({p0[0], p1[0], p2[0]}) + kV2MarginHi, &x1) ||
        !SafeCellCoord(std::min({p0[1], p1[1], p2[1]}) - kV2MarginHi, &y0) ||
        !SafeCellCoord(std::max({p0[1], p1[1], p2[1]}) + kV2MarginHi, &y1) ||
        !SafeCellCoord(std::min({p0[2], p1[2], p2[2]}) - kV2MarginHi, &z0) ||
        !SafeCellCoord(std::max({p0[2], p1[2], p2[2]}) + kV2MarginHi, &z1))
      continue;
    if (x1 - x0 > kV2MaxTriSpanCells || y1 - y0 > kV2MaxTriSpanCells || z1 - z0 > kV2MaxTriSpanCells) continue;
    const uint32_t idx = static_cast<uint32_t>(tri_data.size());
    tri_data.push_back({p0, e1, e2, fn, rt.tex});
    for (int64_t cx = x0; cx <= x1; ++cx)
      for (int64_t cy = y0; cy <= y1; ++cy)
        for (int64_t cz = z0; cz <= z1; ++cz) tgrid[{cx, cy, cz}].Add(idx, rt.tex);
  }

  std::unordered_map<CellKey3, CoverCell, CellKey3Hash> vgrid;
  const size_t nu = uvpos.size();
  for (size_t i = 0; i < nu; ++i) {
    if (uvpass[i] != 2) continue;
    int64_t cx, cy, cz;
    if (!SafeCellCoord(uvpos[i][0], &cx) || !SafeCellCoord(uvpos[i][1], &cy) || !SafeCellCoord(uvpos[i][2], &cz))
      continue;
    vgrid[{cx, cy, cz}].Add(static_cast<uint32_t>(i), uvtex[i]);
  }

  std::vector<uint8_t> covered(nu, 0);
  for (size_t i = 0; i < nu; ++i) {
    if (uvpass[i] != 2) continue;
    const auto& p = uvpos[i];
    const auto& n = uvnrm[i];
    const uint32_t tx = uvtex[i];
    int64_t cx, cy, cz;
    if (!SafeCellCoord(p[0], &cx) || !SafeCellCoord(p[1], &cy) || !SafeCellCoord(p[2], &cz)) continue;
    bool hit = false;
    if (const auto it = tgrid.find({cx, cy, cz}); it != tgrid.end() && it->second.HasOtherTex(tx)) {
      for (uint32_t ti : it->second.items) {
        const CoverTri& tr = tri_data[ti];
        if (tr.tex == tx) continue;
        if (n[0] * tr.fn[0] + n[1] * tr.fn[1] + n[2] * tr.fn[2] <= kV2TriDotMin) continue;
        const double hx = n[1] * tr.e2[2] - n[2] * tr.e2[1];
        const double hy = n[2] * tr.e2[0] - n[0] * tr.e2[2];
        const double hz = n[0] * tr.e2[1] - n[1] * tr.e2[0];
        const double det = tr.e1[0] * hx + tr.e1[1] * hy + tr.e1[2] * hz;
        if (std::fabs(det) < 1e-12) continue;
        const double inv = 1.0 / det;
        const double sx = p[0] - tr.p0[0], sy = p[1] - tr.p0[1], sz = p[2] - tr.p0[2];
        const double u = (sx * hx + sy * hy + sz * hz) * inv;
        if (u < -kV2BaryEps || u > 1.0 + kV2BaryEps) continue;
        const double qx = sy * tr.e1[2] - sz * tr.e1[1];
        const double qy = sz * tr.e1[0] - sx * tr.e1[2];
        const double qz = sx * tr.e1[1] - sy * tr.e1[0];
        const double v = (n[0] * qx + n[1] * qy + n[2] * qz) * inv;
        if (v < -kV2BaryEps || u + v > 1.0 + kV2BaryEps) continue;
        const double t = (tr.e2[0] * qx + tr.e2[1] * qy + tr.e2[2] * qz) * inv;
        if (t >= kV2MarginLo && t <= kV2MarginHi) {
          hit = true;
          break;
        }
      }
    }
    if (!hit) {
      for (int64_t dx = -1; dx <= 1 && !hit; ++dx) {
        for (int64_t dy = -1; dy <= 1 && !hit; ++dy) {
          for (int64_t dz = -1; dz <= 1 && !hit; ++dz) {
            const auto it = vgrid.find({cx + dx, cy + dy, cz + dz});
            if (it == vgrid.end() || !it->second.HasOtherTex(tx)) continue;
            for (uint32_t j : it->second.items) {
              if (uvtex[j] == tx) continue;
              const auto& q = uvpos[j];
              const double rx = q[0] - p[0], ry = q[1] - p[1], rz = q[2] - p[2];
              const double d_along = rx * n[0] + ry * n[1] + rz * n[2];
              if (d_along < kV2MarginLo || d_along > kV2MarginHi) continue;
              const double lx = rx - d_along * n[0];
              const double ly = ry - d_along * n[1];
              const double lz = rz - d_along * n[2];
              if (lx * lx + ly * ly + lz * lz > kV2LatMax2) continue;
              const auto& nj = uvnrm[j];
              if (n[0] * nj[0] + n[1] * nj[1] + n[2] * nj[2] > kV2VertDotMin) {
                hit = true;
                break;
              }
            }
          }
        }
      }
    }
    covered[i] = hit ? 1 : 0;
  }
  return covered;
}

// Unmapped symmetric eyeball leaves parented directly to the primary torso (0x9000) and positioned well above the neck
// (0x9101): retail DOA4 body .tpr files carry two eye meshes driven at runtime by sub_8241D7F0 to track the separate
// head model. Retail playable Sec 2/4 copies always omit them; scanning them bakes floating eyeballs onto 0x9000.
std::set<int64_t> EyeballObjects(const Suit& suit, const std::map<uint32_t, int64_t>& chan2id,
                                 const std::unordered_map<int64_t, std::array<double, 3>>& own) {
  const auto chest_it = chan2id.find(0x9000);
  const auto neck_it = chan2id.find(0x9101);
  if (chest_it == chan2id.end() || neck_it == chan2id.end()) return {};
  const auto neck_pos = own.find(neck_it->second);
  if (neck_pos == own.end()) return {};
  const int64_t chest_id = chest_it->second;
  const double neck_y = neck_pos->second[1];

  std::set<int64_t> mapped;
  for (const auto& g : suit.groups)
    for (const auto& [code, id] : g.items) mapped.insert(id);

  std::vector<std::pair<int64_t, std::array<double, 3>>> cands;
  for (size_t k = 0; k < suit.nodes.size(); ++k) {
    const tpr::Node& nd = suit.nodes[k];
    if (mapped.count(nd.id) || !nd.children.empty() || nd.parent < 0) continue;
    if (static_cast<size_t>(nd.parent) >= suit.nodes.size()) continue;
    if (suit.nodes[static_cast<size_t>(nd.parent)].id != chest_id) continue;
    if (nd.id < 0 || static_cast<size_t>(nd.id) >= suit.info.size()) continue;
    if (!suit.info[static_cast<size_t>(nd.id)].palette.empty()) continue;
    const auto it = own.find(nd.id);
    if (it == own.end()) continue;
    const auto& wt = it->second;
    const double ax = std::fabs(wt[0]);
    if (ax >= 0.01 && ax <= 0.06 && wt[1] > neck_y + 0.05) cands.emplace_back(nd.id, wt);
  }
  std::set<int64_t> out;
  for (size_t i = 0; i < cands.size(); ++i) {
    for (size_t j = i + 1; j < cands.size(); ++j) {
      const auto& a = cands[i].second;
      const auto& b = cands[j].second;
      if (std::fabs(a[0] + b[0]) < 0.005 && std::fabs(a[1] - b[1]) < 0.005 && std::fabs(a[2] - b[2]) < 0.005) {
        out.insert(cands[i].first);
        out.insert(cands[j].first);
      }
    }
  }
  return out;
}


}  // namespace

ScanV2 ScanKindV2(const Suit& suit, const core::Model& ref, const Layout& lay, int kind) {
  const std::string& name = suit.name;
  const auto chan2id = ChannelMap(ref);
  std::unordered_map<int64_t, uint32_t> id2chan;
  for (const auto& [code, nid] : chan2id) id2chan.emplace(nid, code);
  std::unordered_map<int64_t, std::optional<int64_t>> parent;
  for (const auto& nd : suit.nodes) {
    std::optional<int64_t> p;
    if (nd.parent >= 0) {
      if (static_cast<uint64_t>(nd.parent) >= suit.nodes.size()) Fail("IndexError: list index out of range");
      p = suit.nodes[static_cast<size_t>(nd.parent)].id;
    }
    parent[nd.id] = p;
  }
  const auto& noc = lay.Of(kind).node_of_code;
  if (!noc.count(0x9002)) Fail(name + ": reference group " + Hex(kind) + " has no 0x9002 row");
  const int64_t root_node = noc.at(0x9002);
  const auto own = WorldT(suit.nodes);

  // Unmapped anatomical pivot nodes (e.g. hak03/hak08 upper-arm pivots 19/33) whose direct child carries a copy-group
  // channel (0x9008/0x900e) at the exact same world position inherit that channel so shoulder/forearm/elbow meshes
  // parented to or skinned against the pivot resolve to the limb instead of falling through to 0x9000 (chest).
  for (const auto& nd : suit.nodes) {
    if (id2chan.count(nd.id)) continue;
    const auto pit = own.find(nd.id);
    if (pit == own.end()) continue;
    uint32_t inherited = 0;
    for (int64_t cpos : nd.children) {
      if (cpos < 0 || static_cast<size_t>(cpos) >= suit.nodes.size()) continue;
      const int64_t cid = suit.nodes[static_cast<size_t>(cpos)].id;
      const auto cc = id2chan.find(cid);
      if (cc == id2chan.end() || !noc.count(cc->second)) continue;
      const auto cit = own.find(cid);
      if (cit == own.end()) continue;
      if (std::fabs(cit->second[0] - pit->second[0]) < 1e-3 && std::fabs(cit->second[1] - pit->second[1]) < 1e-3 &&
          std::fabs(cit->second[2] - pit->second[2]) < 1e-3) {
        if (inherited == 0 || cc->second < inherited) inherited = cc->second;
      }
    }
    if (inherited != 0) id2chan.emplace(nd.id, inherited);
  }


  const size_t walk_limit = suit.nodes.size() + 1;
  const auto target = [&](int64_t d) -> int64_t {
    std::optional<int64_t> cur = d;
    for (size_t steps = 0; cur; ++steps) {
      if (steps > walk_limit) Fail(name + ": the suit's parent chain from node " + Dec(d) + " loops");
      const auto c = id2chan.find(*cur);
      if (c != id2chan.end()) {
        const auto n = noc.find(c->second);
        if (n != noc.end()) return n->second;
        // Forearm skinning channels 0x9120/0x9121 always map to 0x9004/0x900a even when 0x9004/0x900a also appear in
        // suit.main on a separate sleeve-cuff object (hak03/hak08).
        if (c->second == 0x9120 && noc.count(0x9004)) return noc.at(0x9004);
        if (c->second == 0x9121 && noc.count(0x900a)) return noc.at(0x900a);
      }
      const auto p = parent.find(*cur);
      cur = p == parent.end() ? std::nullopt : p->second;
    }
    return root_node;
  };
  // Generalized Rule T1: match wrist-T1 forearm objects (0x9120/0x9121) even when pal[1] is an unmapped upper-arm pivot
  // node that resolves to 0x9008/0x900e via target().
  std::vector<int64_t> t1 = T1Objects(suit);
  {
    std::map<uint32_t, int64_t> code_obj;
    for (const auto& [c, i] : suit.main) code_obj.emplace(c, i);
    for (const auto& side : kT1Sides) {
      const auto fa = code_obj.find(side[0]);
      if (fa == code_obj.end() || !noc.count(side[1]) || !noc.count(side[2])) continue;
      if (std::find(t1.begin(), t1.end(), fa->second) != t1.end()) continue;
      const auto& pal = At(suit.info, fa->second).palette;
      if (pal.size() == 2 && target(pal[0]) == noc.at(side[1]) && target(pal[1]) == noc.at(side[2])) {
        t1.push_back(fa->second);
      }
    }
  }
  std::optional<int64_t> neck;
  for (const auto& [c, i] : suit.main)
    if (c == 0x9101) {
      neck = i;
      break;
    }
  // Secondary duplicate-0x9000 cloth skirt objects (e.g. hak03/hak08 obj 5) whose geometry sits below chest height and
  // extends well below the hips belong to 0x9002 (hips) in rigid-bone copies so the skirt stays with the pelvis/legs.
  std::set<int64_t> dup_chest_ids;
  if (const auto cit = chan2id.find(0x9000); cit != chan2id.end()) {
    for (const auto& [c, i] : suit.main)
      if (c == 0x9000 && static_cast<int64_t>(i) != cit->second) dup_chest_ids.insert(i);
  }
  const double chest_y = (chan2id.count(0x9000) && own.count(chan2id.at(0x9000))) ? own.at(chan2id.at(0x9000))[1] : 0.18;
  const double hips_y = (chan2id.count(0x9002) && own.count(chan2id.at(0x9002))) ? own.at(chan2id.at(0x9002))[1] : 0.0;
  const std::set<int64_t> eyeballs = EyeballObjects(suit, chan2id, own);

  // Adjacent parent/child copy nodes and the shared joint's world translation, derived directly from the copy group's
  // own rigid hierarchy (deterministic std::set/std::map order). Using the copy tree (rather than suit.nodes, where
  // shins parent to hips and forearms use alias channels) guarantees exact anatomical edges at every joint.
  std::set<int64_t> active_gids;
  for (const auto& [code, gid] : noc) active_gids.insert(gid);
  std::map<int64_t, int64_t> copy_parent;
  for (const auto& nd : lay.Of(kind).nodes) {
    if (nd.parent >= 0) copy_parent[nd.id] = At(lay.allnodes, nd.parent).id;
  }
  struct JointEdge {
    int64_t nb;
    std::array<double, 3> jpos;
  };
  std::map<int64_t, std::vector<JointEdge>> adj;
  const size_t copy_limit = lay.Of(kind).nodes.size() + 1;
  for (int64_t gid : active_gids) {
    const auto fr = lay.frame.find(gid);
    if (fr == lay.frame.end()) continue;
    const std::array<double, 3> jpos = fr->second.t;
    auto pit = copy_parent.find(gid);
    for (size_t steps = 0; pit != copy_parent.end() && steps <= copy_limit; ++steps) {
      const int64_t pgid = pit->second;
      if (pgid != gid && active_gids.count(pgid)) {
        adj[gid].push_back({pgid, jpos});
        adj[pgid].push_back({gid, jpos});
        break;
      }
      pit = copy_parent.find(pgid);
    }
  }

  std::vector<size_t> vbr = suit.x.OfType(kVbuf), ibr = suit.x.OfType(kIbuf);
  const Bytes& data = suit.x.data;
  const Reader rd(S(data));

  ScanV2 res;
  Scan& out = res.scan;
  using MatKey = std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, Bytes, Bytes>;
  std::map<MatKey, uint32_t> matkeys;
  std::vector<const MatKey*> matkey_of;

  std::vector<uint32_t> vstamp(0x10000, 0), vcache(0x10000, 0), bstamp(0x10000, 0);
  std::vector<int64_t> bcache(0x10000, 0);
  uint32_t stamp = 0;

  std::vector<std::array<double, 3>> vpos, vnrm, vnrm_unit;
  std::vector<std::array<double, 2>> vuv;
  std::vector<std::pair<uint8_t, uint8_t>> vn;
  std::vector<int64_t> vbone;

  // Per-(vid, tex, pass) surface vertices (uvid) for covered-vertex detection.
  std::vector<uint32_t> uv_vid, uv_tex, uv_pass;
  std::vector<std::array<double, 3>> uv_pos, uv_nrm_unit;
  std::vector<RawTriV2> raw_tris;

  const std::set<int64_t> state_only = StateOnlyObjects(suit);
  const int64_t hips_id = chan2id.count(0x9002) ? chan2id.at(0x9002) : -1;

  for (size_t oid = 0; oid < suit.geo.size(); ++oid) {
    if (state_only.count(static_cast<int64_t>(oid)) || eyeballs.count(static_cast<int64_t>(oid))) continue;
    const size_t vid_start = vpos.size();
    const tpr::ObjGeo& g = suit.geo[oid];
    const tpr::ObjInfo& inf = At(suit.info, static_cast<int64_t>(oid));
    const auto jo = own.find(static_cast<int64_t>(oid));
    if (jo == own.end()) Fail(name + ": object " + Dec(static_cast<int64_t>(oid)) + " has no node of that id");
    const std::array<double, 3> j = jo->second;
    const auto slots = SlotBones(suit, static_cast<int64_t>(oid), t1, neck);
    for (size_t k = 0; k < g.decls.size(); ++k) {
      const tpr::Decl& dc = g.decls[k];
      std::vector<size_t> meshes;
      for (size_t mi = 0; mi < g.meshes.size(); ++mi)
        if (Reader(S(g.meshes[mi])).U32(8) == k) meshes.push_back(mi);
      if (meshes.empty()) continue;
      const int64_t vb = tpr::BufSpan(S(suit.x.res[At(vbr, dc.Vb())].blob)).first;
      const int64_t stride = dc.Stride();
      const int64_t ib0 = tpr::BufSpan(S(suit.x.res[At(ibr, dc.head[2])].blob)).first;
      if (static_cast<uint64_t>(ib0) > data.size()) Fail("struct.error: offset out of range for the data");
      const std::vector<uint16_t> idx = rd.U16s(ib0, dc.head[3]);
      const tpr::DeclElem *ep = ElemOf(dc, 0), *en = ElemOf(dc, 3), *eu = ElemOf(dc, 5), *ew = ElemOf(dc, 1);
      const std::unordered_map<uint16_t, std::array<double, 3>> derived =
          kind == 2 && !en && eu && ep ? DerivedNormals(meshes, g, idx, vb, stride, data, *ep)
                                       : std::unordered_map<uint16_t, std::array<double, 3>>{};
      ++stamp;
      const auto bone_of = [&](uint16_t v) -> int64_t {
        if (!slots || !ew) return static_cast<int64_t>(oid);
        if (bstamp[v] == stamp) return bcache[v];
        const tpr::ElemValue ws = tpr::DecodeElem(S(data), vb + static_cast<int64_t>(v) * stride + ew->b, ew->c);
        const int64_t b = Heaviest(*slots, ws);
        bstamp[v] = stamp;
        bcache[v] = b;
        return b;
      };
      const auto corner = [&](uint16_t v) -> uint32_t {
        if (vstamp[v] == stamp) return vcache[v];
        const int64_t o = vb + static_cast<int64_t>(v) * stride;
        if (!ep) Fail("TypeError: 'NoneType' object is not subscriptable");
        const tpr::ElemValue p = tpr::DecodeElem(S(data), o + ep->b, ep->c);
        if (p.n < 3) Fail("IndexError: tuple index out of range");
        std::array<double, 3> pos;
        for (int a = 0; a < 3; ++a) pos[a] = p.v[a] + j[a];
        std::array<double, 3> nrm{};
        std::array<double, 2> uv{};
        uint8_t nn = 0, un = 0;
        if (kind == 2) {
          if (!eu)
            Fail(name + ": object " + Dec(static_cast<int64_t>(oid)) + " decl " + Dec(static_cast<int64_t>(k)) +
                 " has no normal or uv0");
          const tpr::ElemValue eu_v = tpr::DecodeElem(S(data), o + eu->b, eu->c);
          un = static_cast<uint8_t>(std::min(eu_v.n, 2));
          if (en) {
            const tpr::ElemValue en_v = tpr::DecodeElem(S(data), o + en->b, en->c);
            nn = static_cast<uint8_t>(std::min(en_v.n, 3));
            for (int a = 0; a < nn; ++a) nrm[a] = en_v.v[a];
          } else {
            const auto dn = derived.find(v);
            nrm = dn != derived.end() ? dn->second : std::array<double, 3>{0.0, 1.0, 0.0};
            nn = 3;
          }
          for (int a = 0; a < un; ++a) uv[a] = eu_v.v[a];
        }
        const uint32_t vid = static_cast<uint32_t>(out.vid_src.size());
        out.vid_src.push_back({static_cast<uint32_t>(oid), static_cast<uint32_t>(k), v});
        vpos.push_back(pos);
        vnrm.push_back(nrm);
        vnrm_unit.push_back(UnitNrm(nrm, nn));
        vuv.push_back(uv);
        vn.emplace_back(nn, un);
        vbone.push_back(bone_of(v));
        vstamp[v] = stamp;
        vcache[v] = vid;
        return vid;
      };
      std::map<std::tuple<uint16_t, uint32_t, uint32_t>, uint32_t> ucache;
      for (size_t mi : meshes) {
        const Bytes& m = g.meshes[mi];
        const auto texs = tpr::MeshTextures(S(m));
        if (texs.empty()) Fail("IndexError: list index out of range");
        const uint32_t tex = texs[0].texture;
        if (mi >= inf.infos.size()) Fail("IndexError: list index out of range");
        const auto mf = Reader(S(inf.infos[mi])).U32s(0, 8);
        uint32_t mk = 0;
        uint32_t lp = 2;
        if (kind == 2) {
          if (tex == kNotTex) continue;
          if (mf[2] != 2 && mf[2] != 4 && mf[2] != 8)
            Fail(name + ": object " + Dec(static_cast<int64_t>(oid)) + " mesh " + Dec(static_cast<int64_t>(mi)) +
                 " draw pass " + Dec(mf[2]));
          lp = mf[2];
          MatKey key{tex, mf[2], mf[4], Reader(S(m)).U32(4), SliceBytes(S(m), 0x70, 0x74), SliceBytes(S(m), 0x80, 0xC0)};
          const auto it = matkeys.find(key);
          if (it == matkeys.end()) {
            mk = static_cast<uint32_t>(matkeys.size());
            matkey_of.push_back(&matkeys.emplace(std::move(key), mk).first->first);
          } else {
            mk = it->second;
          }
        }
        const Reader rm(S(m));
        const uint64_t st = rm.U32(0x10), cnt = rm.U32(0x14);
        const uint64_t a = std::min<uint64_t>(st, idx.size()), b = std::min<uint64_t>(st + cnt, idx.size());
        const std::span<const uint16_t> run(idx.data() + a, b > a ? static_cast<size_t>(b - a) : 0);
        for (const auto& tri : core::StripTris(run)) {
          std::array<uint32_t, 3> uvids{};
          for (int ci = 0; ci < 3; ++ci) {
            const uint32_t vid = corner(tri[ci]);
            const auto uk = std::make_tuple(tri[ci], kind == 2 ? tex : 0u, kind == 2 ? lp : 2u);
            auto uit = ucache.find(uk);
            if (uit == ucache.end()) {
              const uint32_t uvid = static_cast<uint32_t>(uv_vid.size());
              uv_vid.push_back(vid);
              uv_tex.push_back(kind == 2 ? tex : 0u);
              uv_pass.push_back(kind == 2 ? lp : 2u);
              uv_pos.push_back(vpos[vid]);
              uv_nrm_unit.push_back(vnrm_unit[vid]);
              uit = ucache.emplace(uk, uvid).first;
            }
            uvids[ci] = uit->second;
          }
          raw_tris.push_back({uvids, mk, kind == 2 ? tex : 0u, kind == 2 ? lp : 2u, &m});
        }
      }
    }
    if (!slots && hips_id >= 0 && dup_chest_ids.count(static_cast<int64_t>(oid)) && vpos.size() > vid_start) {
      double min_y = vpos[vid_start][1], max_y = vpos[vid_start][1];
      for (size_t vi = vid_start + 1; vi < vpos.size(); ++vi) {
        if (vpos[vi][1] < min_y) min_y = vpos[vi][1];
        if (vpos[vi][1] > max_y) max_y = vpos[vi][1];
      }
      if (min_y < hips_y - 0.15 && max_y <= chest_y + 0.05) {
        for (size_t vi = vid_start; vi < vpos.size(); ++vi) vbone[vi] = hips_id;
      }
    }
  }

  std::vector<uint8_t> covered;
  std::vector<std::array<double, 3>> adj_pos = uv_pos;
  if (kind == 2) {
    covered = DetectCoveredV2(uv_pos, uv_nrm_unit, uv_tex, uv_pass, raw_tris);
    for (size_t i = 0; i < uv_pos.size(); ++i) {
      if (covered[i]) {
        adj_pos[i] = {uv_pos[i][0] - kV2TuckDist * uv_nrm_unit[i][0], uv_pos[i][1] - kV2TuckDist * uv_nrm_unit[i][1],
                      uv_pos[i][2] - kV2TuckDist * uv_nrm_unit[i][2]};
      }
    }
  } else {
    covered.assign(uv_pos.size(), 0);
  }

  std::map<std::pair<int64_t, uint32_t>, uint32_t> key_ids;
  std::vector<int64_t> tri_nodes;
  uint32_t t = 0;
  for (const RawTriV2& rt : raw_tris) {
    tri_nodes.clear();
    for (int ci = 0; ci < 3; ++ci) {
      const uint32_t vid = uv_vid[rt.uvid[ci]];
      const int64_t nd = target(vbone[vid]);
      if (std::find(tri_nodes.begin(), tri_nodes.end(), nd) == tri_nodes.end()) tri_nodes.push_back(nd);
    }
    const auto& p0 = uv_pos[rt.uvid[0]];
    const auto& p1 = uv_pos[rt.uvid[1]];
    const auto& p2 = uv_pos[rt.uvid[2]];
    const double cx = (p0[0] + p1[0] + p2[0]) / 3.0;
    const double cy = (p0[1] + p1[1] + p2[1]) / 3.0;
    const double cz = (p0[2] + p1[2] + p2[2]) / 3.0;
    const size_t base_n = tri_nodes.size();
    for (size_t ni = 0; ni < base_n; ++ni) {
      const auto ait = adj.find(tri_nodes[ni]);
      if (ait == adj.end()) continue;
      for (const JointEdge& edge : ait->second) {
        if (std::find(tri_nodes.begin(), tri_nodes.end(), edge.nb) != tri_nodes.end()) continue;
        const double cdx = cx - edge.jpos[0], cdy = cy - edge.jpos[1], cdz = cz - edge.jpos[2];
        if (cdx * cdx + cdy * cdy + cdz * cdz > kV2JointBand2) continue;
        bool within_cap = true;
        for (int ci = 0; ci < 3; ++ci) {
          const auto& p = uv_pos[rt.uvid[ci]];
          const double dx = p[0] - edge.jpos[0], dy = p[1] - edge.jpos[1], dz = p[2] - edge.jpos[2];
          if (dx * dx + dy * dy + dz * dz > kV2JointCap2) {
            within_cap = false;
            break;
          }
        }
        if (within_cap) tri_nodes.push_back(edge.nb);
      }
    }
    std::sort(tri_nodes.begin(), tri_nodes.end());
    for (int64_t nd : tri_nodes) {
      const auto kk = std::make_pair(nd, rt.mk);
      auto ki = key_ids.find(kk);
      if (ki == key_ids.end()) {
        ki = key_ids.emplace(kk, static_cast<uint32_t>(out.keys.size())).first;
        ScanKey sk;
        sk.node = nd;
        if (kind == 2) {
          const MatKey* mkp = matkey_of[rt.mk];
          sk.tex = std::get<0>(*mkp);
          sk.pass = std::get<1>(*mkp);
          sk.flag = std::get<2>(*mkp);
          sk.word4 = std::get<3>(*mkp);
          sk.m70 = std::get<4>(*mkp);
          sk.m80 = std::get<5>(*mkp);
          sk.matsrc = *rt.mesh_ptr;
        }
        out.keys.push_back(std::move(sk));
      }
      Tri tr;
      tr.key = ki->second;
      std::array<uint8_t, 3> lay_tri{};
      for (int ci = 0; ci < 3; ++ci) {
        const uint32_t uvid = rt.uvid[ci];
        const uint32_t vid = uv_vid[uvid];
        tr.vid[ci] = vid;
        tr.pos[ci] = adj_pos[uvid];
        tr.payload[ci] = 3 * t + static_cast<uint32_t>(ci);
        lay_tri[ci] = covered[uvid];
        ScanPayload pl;
        pl.vid = vid;
        pl.tri = t;
        pl.corner = static_cast<uint8_t>(ci);
        pl.nrm_n = vn[vid].first;
        pl.uv_n = vn[vid].second;
        pl.nrm = vnrm[vid];
        pl.uv = vuv[vid];
        out.payload.push_back(pl);
      }
      out.tris.push_back(tr);
      res.layers.push_back(lay_tri);
      ++t;
    }
  }
  return res;
}

}  // namespace doa4::suitconv::slim
