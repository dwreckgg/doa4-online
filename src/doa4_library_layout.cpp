#include "doa4_library_layout.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <optional>
#include <utility>

#include "doa4_file_rows.h"
#include "doa4_utf8.h"

namespace doa4::library {

namespace {

constexpr uint16_t kNone = 0xFFFF;
constexpr uint32_t kFirstNumber = 1640;
constexpr uint32_t kLastNumber = 0xFFFE;  // 65535 is "no file"

// "<source>/<label>", or "<label>" when the source is empty (the shape of Loaded::skipped).
std::string Name(const Costume& c) { return c.source.empty() ? c.label : c.source + "/" + c.label; }

bool AllZero(const std::array<uint8_t, 20>& id) {
  return std::all_of(id.begin(), id.end(), [](uint8_t b) { return b == 0; });
}

// D5: a colour slot is the costume with one file (no body cat).
bool IsColourSlot(const Costume& c) { return !c.body_cat; }

// A format 2 part's numbering key: its source, character and id (a part line belongs to one source and character).
std::string PartKey(const Outfit& o, const PartRef& p) {
  return o.source + "\n" + std::to_string(o.character) + "\n" + p.id;
}

// D2's mixed outfit (Task 11c): R >= 2 rows, one that can resolve to a part (part, or retail: Order cannot see the head
// list) and one that can resolve to none (none, or retail on a list too short for it). A colour_rows outfit shares one
// head across all R colour bodies, so it is never mixed.
bool Mixed(const Outfit& o) {
  if (o.colour_rows) return false;
  if (o.parts.size() < 2) return false;
  bool part = false, none = false;
  for (const PartRef& p : o.parts) {
    part = part || (p.kind == PartRef::Kind::kPart || p.kind == PartRef::Kind::kRetail);
    none = none || (p.kind == PartRef::Kind::kNone || p.kind == PartRef::Kind::kWhole || p.kind == PartRef::Kind::kRetail);
  }
  return part && none;
}

// An outfit as a list entry's identity set: character, label, source, identity; body 0's pair as its body files (so it is
// never read as a colour slot), no part files.
Entry OutfitEntry(const CheckedOutfit& c) {
  Entry e;
  e.costume.character = uint8_t(c.outfit.character);
  e.costume.head = kOwnHead;
  e.costume.label = c.outfit.label;
  e.costume.source = c.outfit.source;
  if (!c.outfit.bodies.empty()) {
    e.costume.body_tpr = c.outfit.bodies[0].tpr;
    e.costume.body_cat = c.outfit.bodies[0].cat;
  }
  e.costume.identity = c.outfit.identity;
  e.outfit = c.outfit;
  e.held = true;
  return e;
}

}  // namespace

uint64_t Layout::NumberCount() const { return uses.empty() ? 4 * uint64_t(list.size()) : uint64_t(uses.size()); }

std::vector<uint8_t> Layout::SecondTable(uint8_t archive, uint32_t first_entry) const {
  const uint64_t rows = NumberCount();
  if (rows == 0 || uint64_t(first_entry) + rows > 65536) return {};
  std::vector<uint8_t> out;
  out.reserve(size_t(rows) * 4);
  for (uint64_t i = 0; i < rows; ++i) {
    const std::vector<uint8_t> row = file_rows::RowBytes(archive, uint16_t(first_entry + i));
    out.insert(out.end(), row.begin(), row.end());
  }
  return out;
}

std::vector<afs::Appended> Layout::AppendedEntries(const std::vector<Checked>& held,
                                                   const std::vector<CheckedOutfit>& held_outfits) const {
  std::vector<afs::Appended> out(static_cast<size_t>(NumberCount()));
  // Each use's list entry k, its file j (0 body tpr, 1 body cat, 2 part tpr, 3 part cat; an outfit's 4-5 its no-part pair)
  // and the body or row index.
  std::vector<Use> all = uses;
  if (all.empty()) {
    for (size_t k = 0; k < list.size(); ++k) {
      for (uint8_t j = 0; j < 4; ++j) all.push_back({k, j, 0});
    }
  }
  for (size_t i = 0; i < all.size(); ++i) {
    const Use& u = all[i];
    const Entry& e = list[u.k];
    if (!e.held) continue;
    if (e.outfit) {
      const auto match = std::find_if(held_outfits.begin(), held_outfits.end(), [&](const CheckedOutfit& c) {
        return c.outfit.identity == e.costume.identity;
      });
      if (match == held_outfits.end()) continue;  // a placeholder
      // Files 0-1 and a mixed outfit's no-part pair 4-5 (Task 11c: body u's own sources again) read the bodies.
      const bool body = u.file < 2 || u.file == 4 || u.file == 5;
      const std::vector<HeldPair>& pairs = body ? match->bodies : match->parts;
      if (size_t(u.index) >= pairs.size()) continue;
      out[i].data = (u.file % 2 == 0) ? pairs[size_t(u.index)].tpr : pairs[size_t(u.index)].cat;
      continue;
    }
    const auto match = std::find_if(held.begin(), held.end(),
                                    [&](const Checked& c) { return c.costume.identity == e.costume.identity; });
    if (match == held.end()) continue;  // a placeholder; MarkEmptySlots marks it
    if (u.file == 0) {
      out[i].data = match->body_tpr;
    } else if (!IsColourSlot(e.costume) && u.file == 1) {
      out[i].data = match->body_cat;
    } else if (!IsColourSlot(e.costume) && e.costume.head == kOwnHead && u.file == 2) {
      out[i].data = match->part_tpr;
    } else if (!IsColourSlot(e.costume) && e.costume.head == kOwnHead && u.file == 3) {
      out[i].data = match->part_cat;
    }
  }
  return out;
}

std::vector<costumes::Extra> Layout::TableRows(const std::function<std::vector<HeadPair>(uint32_t)>& heads) const {
  std::vector<costumes::Extra> out;
  out.reserve(list.size());
  for (size_t k = 0; k < list.size(); ++k) {
    const Entry& e = list[k];
    costumes::Extra x;
    x.character = e.costume.character;
    x.label = e.costume.label;
    x.key = e.costume.source.empty() ? std::string() : e.costume.source + "/" + e.costume.label;
    if (e.outfit) {
      const Outfit& o = *e.outfit;
      const std::vector<HeadPair> pairs = heads ? heads(e.costume.character) : std::vector<HeadPair>{};
      if (o.colour_rows) {
        x.key = Doax2GroupKey(e.costume.character, o.label);
        const size_t r_count = std::min(e.body_numbers.size(), o.parts.size());
        for (size_t r = 0; r < r_count; ++r) {
          HeadPair part{kNone, kNone};
          if (o.parts[r].kind == PartRef::Kind::kPart && r < e.row_numbers.size()) {
            part = e.row_numbers[r];
          } else if (o.parts[r].kind == PartRef::Kind::kRetail && o.parts[r].retail < pairs.size()) {
            part = pairs[o.parts[r].retail];
          }
          const HeadPair body = e.body_numbers[r];
          x.records.push_back({body.first, body.second, part.first, part.second});
        }
      } else {
        const size_t u_count = e.body_numbers.size();
        for (size_t v = 0; v < u_count * o.parts.size(); ++v) {
          const size_t u = v % u_count, r = v / u_count;  // v = r * U + u (R2 Q1)
          if (o.parts[r].kind == PartRef::Kind::kWhole && r < e.row_numbers.size()) {
            x.records.push_back({e.row_numbers[r].first, e.row_numbers[r].second, kNone, kNone});
            continue;
          }
          HeadPair part{kNone, kNone};
          if (o.parts[r].kind == PartRef::Kind::kPart && r < e.row_numbers.size()) {
            part = e.row_numbers[r];
          } else if (o.parts[r].kind == PartRef::Kind::kRetail && o.parts[r].retail < pairs.size()) {
            part = pairs[o.parts[r].retail];
          }
          // Task 11c: in a mixed outfit a record with no part takes body u's no-part pair (the loader's flags-0 path,
          // sub_823FE150 :51-88, would otherwise keep the previous record's part on).
          const bool no_part = part.first == kNone && part.second == kNone;
          const HeadPair body = no_part && u < e.no_part_numbers.size() ? e.no_part_numbers[u] : e.body_numbers[u];
          x.records.push_back({body.first, body.second, part.first, part.second});
        }
      }
      x.replaces = -1;
      if (!x.records.empty()) {
        x.body_tpr = x.records[0].body_tpr;
        x.body_cat = x.records[0].body_cat;
        x.part_tpr = x.records[0].part_tpr;
        x.part_cat = x.records[0].part_cat;
      }
      out.push_back(std::move(x));
      continue;
    }
    x.body_tpr = uint16_t(FileNumber(k, 0));
    if (IsColourSlot(e.costume)) {
      x.body_cat = e.retail_cat;
      x.part_tpr = x.part_cat = kNone;
      x.replaces = e.replaces;
    } else {
      x.body_cat = uint16_t(FileNumber(k, 1));
      x.replaces = -1;
      if (e.costume.head == kOwnHead) {
        x.part_tpr = uint16_t(FileNumber(k, 2));
        x.part_cat = uint16_t(FileNumber(k, 3));
      } else {
        const std::vector<HeadPair> pairs = heads ? heads(e.costume.character) : std::vector<HeadPair>{};
        if (e.costume.head < pairs.size()) {
          x.part_tpr = pairs[e.costume.head].first;
          x.part_cat = pairs[e.costume.head].second;
        } else {  // an empty head list (index 0), or an index Load refuses
          x.part_tpr = x.part_cat = kNone;
        }
      }
    }
    out.push_back(std::move(x));
  }
  return out;
}

Layout Order(const std::vector<Entry>& builtin, const std::vector<Checked>& loaded, const std::vector<CheckedOutfit>& outfits) {
  std::vector<Entry> all;
  all.reserve(builtin.size() + loaded.size() + outfits.size());
  all.insert(all.end(), builtin.begin(), builtin.end());
  // Design 6 (DOA2U Task 6, ruling Q6.1) + DOA3 Task 6: builtin -> doa2u -> doa3 -> doax2_suits -> format 1 -> other outfits.
  for (const CheckedOutfit& c : outfits) {
    if (IsDoa2uSource(c.outfit.source)) all.push_back(OutfitEntry(c));
  }
  for (const CheckedOutfit& c : outfits) {
    if (IsDoa3Source(c.outfit.source)) all.push_back(OutfitEntry(c));
  }
  for (const CheckedOutfit& c : outfits) {
    if (IsDoax2SuitsSource(c.outfit.source)) all.push_back(OutfitEntry(c));
  }
  for (const Checked& c : loaded) {
    Entry e;
    e.costume = c.costume;
    e.held = true;
    e.replaces = -1;
    e.retail_cat = kNone;
    all.push_back(std::move(e));
  }
  for (const CheckedOutfit& c : outfits) {
    if (!IsDoa2uSource(c.outfit.source) && !IsDoa3Source(c.outfit.source) && !IsDoax2SuitsSource(c.outfit.source)) {
      all.push_back(OutfitEntry(c));
    }
  }
  // D1: characters ascending; stable, so builtin stays before doa2u, doa2u before doa3, doa3 before loaded, loaded
  // before the other outfits, and each keeps its own order inside a character.
  std::stable_sort(all.begin(), all.end(),
                   [](const Entry& a, const Entry& b) { return a.costume.character < b.costume.character; });

  Layout out;
  std::map<std::array<uint8_t, 20>, size_t> listed;  // identity -> its index in out.list
  std::map<std::string, HeadPair> part_numbers;      // PartKey -> its numbers, from its first listed use
  const auto next = [&]() { return kFirstNumber + uint32_t(out.uses.size()); };
  for (Entry& e : all) {
    const std::string name = Name(e.costume);
    if (AllZero(e.costume.identity)) {
      out.refused.push_back(name + ": its identity could not be computed");
      continue;
    }
    if (const auto it = listed.find(e.costume.identity); it != listed.end()) {
      out.refused.push_back(name + ": the same costume as " + Name(out.list[it->second].costume));
      continue;
    }
    const size_t k = out.list.size();
    if (!e.outfit) {
      if (next() + 3 > kLastNumber) {  // D2's 4 numbers
        out.refused.push_back(name + ": no file number left");
        continue;
      }
      out.first.push_back(next());
      for (uint8_t j = 0; j < 4; ++j) out.uses.push_back({k, j, 0});
      listed.emplace(e.costume.identity, k);
      out.list.push_back(std::move(e));
      continue;
    }
    // An outfit: 2 numbers per distinct body (`body default`, or any body with body u's bytes, reuses that body's), 2 per
    // part at its first use by a listed outfit, none for a part already numbered; none for none and retail rows. A mixed
    // outfit (Task 11c) gives each distinct body 2 more, its no-part pair, right after its own. A refused outfit takes none.
    const Outfit& o = *e.outfit;
    const bool mixed = Mixed(o);
    std::vector<int> body_from(o.bodies.size(), -1);  // the earlier body whose numbers body u reuses, or -1
    uint32_t needed = 0;
    for (size_t u = 0; u < o.bodies.size(); ++u) {
      for (size_t w = 0; w < u && body_from[u] < 0; ++w) {
        if (body_from[w] < 0 && o.bodies[w].tpr.sha1 == o.bodies[u].tpr.sha1 && o.bodies[w].cat.sha1 == o.bodies[u].cat.sha1) {
          body_from[u] = int(w);
        }
      }
      if (body_from[u] < 0) needed += mixed ? 4 : 2;
    }
    for (const PartRef& p : o.parts) {
      if ((p.kind == PartRef::Kind::kPart || p.kind == PartRef::Kind::kWhole) && !part_numbers.count(PartKey(o, p))) {
        needed += 2;
      }
    }
    if (next() + needed - 1 > kLastNumber) {
      out.refused.push_back(name + ": no file number left");
      continue;
    }
    out.first.push_back(next());
    for (size_t u = 0; u < o.bodies.size(); ++u) {
      if (body_from[u] >= 0) {
        e.body_numbers.push_back(e.body_numbers[size_t(body_from[u])]);
        if (mixed) e.no_part_numbers.push_back(e.no_part_numbers[size_t(body_from[u])]);
        continue;
      }
      e.body_numbers.push_back({uint16_t(next()), uint16_t(next() + 1)});
      out.uses.push_back({k, 0, int(u)});
      out.uses.push_back({k, 1, int(u)});
      if (!mixed) continue;
      e.no_part_numbers.push_back({uint16_t(next()), uint16_t(next() + 1)});
      out.uses.push_back({k, 4, int(u)});
      out.uses.push_back({k, 5, int(u)});
    }
    for (size_t r = 0; r < o.parts.size(); ++r) {
      const PartRef& p = o.parts[r];
      if (p.kind != PartRef::Kind::kPart && p.kind != PartRef::Kind::kWhole) {
        e.row_numbers.push_back({kNone, kNone});
        continue;
      }
      const std::string key = PartKey(o, p);
      if (const auto it = part_numbers.find(key); it != part_numbers.end()) {
        e.row_numbers.push_back(it->second);
        continue;
      }
      const HeadPair pair{uint16_t(next()), uint16_t(next() + 1)};
      out.uses.push_back({k, 2, int(r)});
      out.uses.push_back({k, 3, int(r)});
      part_numbers.emplace(key, pair);
      e.row_numbers.push_back(pair);
    }
    listed.emplace(e.costume.identity, k);
    out.list.push_back(std::move(e));
  }
  return out;
}

// ---- DOA2U Task 6 ----

bool IsDoa2uSource(std::string_view source) { return source == "doa2u"; }

bool IsDoa3Source(std::string_view source) { return source == "doa3"; }

std::set<std::string> Layout::YieldingKeys() const {
  std::set<std::string> out;
  for (const Entry& e : list) {
    if (e.outfit && (IsDoa2uSource(e.costume.source) || IsDoa3Source(e.costume.source))) {
      out.insert(e.costume.source + "/" + e.costume.label);
    }
  }
  return out;
}

std::string Layout::UseLabel(size_t i) const {
  if (i >= NumberCount()) return {};
  const Use u = uses.empty() ? Use{i / 4, uint8_t(i % 4), 0} : uses[i];
  if (u.k >= list.size()) return {};
  const Entry& e = list[u.k];
  const std::string name = Name(e.costume);
  static constexpr const char* kParts[4] = {"body tpr", "body cat", "part tpr", "part cat"};
  if (!e.outfit) return name + " " + kParts[u.file % 4];
  const char* half = u.file % 2 == 0 ? "tpr" : "cat";
  if (u.file < 2) return name + " body " + std::to_string(u.index) + " " + half;
  if (u.file == 4 || u.file == 5) return name + " body " + std::to_string(u.index) + " no-part " + half;  // Task 11c
  const std::vector<PartRef>& parts = e.outfit->parts;
  const std::string id = size_t(u.index) < parts.size() ? parts[size_t(u.index)].id : std::string("?");
  return name + " part " + id + " " + half;
}

std::string Layout::GrowRefusal(uint32_t entries) const {
  return "chrone.afs has " + std::to_string(entries) + " entries; " + std::to_string(NumberCount()) +
         " more would pass 65536";
}

std::string Layout::OutfitLine(size_t k) const {
  if (k >= list.size() || !list[k].outfit) return {};
  const Entry& e = list[k];
  uint32_t low = 0, high = 0;
  bool any = false;
  for (size_t i = 0; i < uses.size(); ++i) {
    if (uses[i].k != k) continue;
    const uint32_t n = kFirstNumber + uint32_t(i);
    low = any ? std::min(low, n) : n;
    high = any ? std::max(high, n) : n;
    any = true;
  }
  char character[8];
  std::snprintf(character, sizeof character, "%#x", unsigned(e.costume.character));  // fmt's {:#x}: 0x0, 0x3, 0x18
  return "k " + std::to_string(k) + ": " + Name(e.costume) + " charId " + character + " outfit U" +
         std::to_string(e.outfit->underwear) + " R" + std::to_string(e.outfit->parts.size()) + " files " +
         std::to_string(low) + "-" + std::to_string(high);
}

std::string Layout::Format2Line(size_t outfits_loaded) const {
  if (outfits_loaded == 0) return {};
  size_t listed = 0;
  for (const Entry& e : list) listed += e.outfit ? 1 : 0;
  return "format 2: " + std::to_string(outfits_loaded) + " outfits loaded, " + std::to_string(listed) + " listed";
}

namespace {

// A role (doa4_library.cpp kRoles, the parser's list) to its PackageFiles field; false for a role with no field.
bool SetRole(doa2u::PackageFiles* f, const std::string& role, const std::filesystem::path& path) {
  if (role == "surface") {
    f->surface = path;
  } else if (role == "arm-roll") {
    f->arm_roll = path;
  } else if (role == "chains") {
    f->chains = path;
  } else if (role == "head-chains") {
    f->head_chains = path;
  } else if (role == "grids") {
    f->grids = path;
  } else if (role == "accessories") {
    f->accessories = path;
  } else if (role == "materials") {
    f->materials = path;
  } else if (role == "eyes") {
    f->eyes = path;
  } else if (role == "neck") {
    f->neck = path;
  } else {
    return false;
  }
  return true;
}

}  // namespace

Layout::PackageList Layout::Packages(const std::filesystem::path& user_data, const std::vector<costumes::Extra>& rows,
                                     const std::map<std::string, std::string>& refused, bool library_installed,
                                     bool offline_suit_rows) const {
  PackageList out;
  if (!library_installed || !offline_suit_rows) return out;  // Apply's own gate: nothing installs without the library
  for (size_t k = 0; k < list.size() && k < rows.size(); ++k) {
    const Entry& e = list[k];
    if (!e.outfit) continue;
    const std::string& key = rows[k].key;
    if (refused.count(key)) continue;
    // The source folder as Load opened it (Load reads <user data>/costumes/<folder> and names it with its UTF-8 name).
    const std::filesystem::path folder = user_data / "costumes" / PathFromUtf8(e.costume.source);
    std::vector<doa2u::PackageFiles> mine;
    std::set<std::string> models;
    std::string why;
    for (const PackageRef& p : e.outfit->packages) {
      if (p.roles.empty() || !models.insert(p.model.name).second) continue;  // no package, or a model named again
      doa2u::PackageFiles f;
      f.name = key + " " + p.model.name;
      for (const auto& [role, file] : p.roles) {
        if (!SetRole(&f, role, folder / PathFromUtf8(file.name)) && why.empty()) {
          why = "package role \"" + role + "\" has no runtime field";
        }
      }
      mine.push_back(std::move(f));
    }
    if (!why.empty()) {
      out.refused.emplace(key, why);
      continue;
    }
    for (doa2u::PackageFiles& f : mine) {
      out.files.push_back(std::move(f));
      out.keys.push_back(key);
    }
  }
  return out;
}

std::map<std::string, std::string> PackageRefusals(const Layout::PackageList& list, const doa2u::InstallResult& result) {
  std::map<std::string, std::string> out = list.refused;
  for (const auto& [name, why] : result.refused) {
    for (size_t i = 0; i < list.files.size() && i < list.keys.size(); ++i) {
      if (list.files[i].name == name) out.emplace(list.keys[i], why);
    }
  }
  return out;
}

std::string PackageCountLine(const doa2u::InstallResult& result) {
  return std::to_string(result.loaded) + " packages installed, " + std::to_string(result.refused.size()) + " refused";
}

std::vector<costumes::SplitRecord> Layout::SplitRecords(const std::vector<costumes::Extra>& rows) const {
  const auto file = [](const File& f) { return costumes::SplitFile{f.name, f.size}; };
  const auto has_part = [](uint16_t tpr, uint16_t cat) { return tpr != kNone || cat != kNone; };
  std::vector<costumes::SplitRecord> out;
  for (size_t k = 0; k < list.size() && k < rows.size(); ++k) {
    const Entry& e = list[k];
    if (!e.outfit && IsColourSlot(e.costume)) continue;
    const costumes::Extra& x = rows[k];
    costumes::SplitRecord r;
    r.key = x.key;
    r.character = e.costume.character;
    if (e.outfit) {
      const Outfit& o = *e.outfit;
      for (const FilePair& b : o.bodies) r.bodies.push_back({file(b.tpr), file(b.cat)});
      const size_t u_count = o.colour_rows ? 1u : std::max<size_t>(o.bodies.size(), 1);
      for (size_t row = 0; row < o.parts.size(); ++row) {
        if (o.parts[row].kind == PartRef::Kind::kWhole) {
          r.bodies.push_back({file(o.parts[row].files.tpr), file(o.parts[row].files.cat)});
          r.without_part = true;
          continue;
        }
        const size_t v = row * u_count;  // the row's first record (v = r * U + u)
        const bool part = v < x.records.size() && has_part(x.records[v].part_tpr, x.records[v].part_cat);
        if (!part) {
          r.without_part = true;
        } else if (o.parts[row].kind == PartRef::Kind::kPart) {
          r.parts.push_back({file(o.parts[row].files.tpr), file(o.parts[row].files.cat)});
          r.outfit_part = true;
        } else {
          r.retail_part = true;
        }
      }
    } else {
      const Costume& c = e.costume;
      r.bodies.push_back({file(c.body_tpr), c.body_cat ? file(*c.body_cat) : costumes::SplitFile{}});
      if (!has_part(x.part_tpr, x.part_cat)) {
        r.without_part = true;
      } else if (c.head == kOwnHead && c.part_tpr && c.part_cat) {
        r.parts.push_back({file(*c.part_tpr), file(*c.part_cat)});
      } else {
        r.retail_part = true;
      }
    }
    out.push_back(std::move(r));
  }
  return out;
}

}  // namespace doa4::library
