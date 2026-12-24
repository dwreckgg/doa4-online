// The costume library. See doa4_library.h.

#include "doa4_library.h"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string_view>

#include "doa4_costumes.h"
#include "doa4_gamefiles.h"
#include "doa4_suits.h"
#include "doa4_suits_picks.h"

namespace doa4::library {

namespace {

constexpr std::string_view kIdentityPrefix = "doa4-costume 1\n";

int LowerHexDigit(char ch) {
  if (ch >= '0' && ch <= '9') return ch - '0';
  if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
  return -1;
}

// The 20 raw bytes of a 40-digit lower-case hex SHA-1; false for any other text.
bool RawSha1(const std::string& hex, std::vector<uint8_t>* out) {
  if (hex.size() != 40) return false;
  for (size_t i = 0; i < 40; i += 2) {
    const int high = LowerHexDigit(hex[i]);
    const int low = LowerHexDigit(hex[i + 1]);
    if (high < 0 || low < 0) return false;
    out->push_back(uint8_t(high << 4 | low));
  }
  return true;
}

uint16_t Be16(const GuestBytes& guest, uint32_t address) {
  return uint16_t(guest.Read(address) << 8 | guest.Read(address + 1));
}

constexpr std::string_view kLegacyFolder = "doax2_suits";
constexpr uint64_t kCharacters = 25;  // D4: char 0-24

std::vector<std::string_view> Words(std::string_view line) {
  std::vector<std::string_view> out;
  size_t i = 0;
  while (i < line.size()) {
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    const size_t start = i;
    while (i < line.size() && line[i] != ' ' && line[i] != '\t') ++i;
    if (i > start) out.push_back(line.substr(start, i - start));
  }
  return out;
}

// Plain decimal digits with a value in [0, max].
bool Number(std::string_view text, uint64_t max, uint64_t* out) {
  if (text.empty() || text.size() > 20) return false;
  for (char c : text) {
    if (c < '0' || c > '9') return false;
  }
  uint64_t value = 0;
  const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc() || end != text.data() + text.size() || value > max) return false;
  *out = value;
  return true;
}

bool Sha1Text(std::string_view text) {
  if (text.size() != 40) return false;
  for (char c : text) {
    if (LowerHexDigit(c) < 0) return false;
  }
  return true;
}

// D4's label: 1-32 of [A-Za-z0-9._-].
bool LabelText(std::string_view text) {
  if (text.empty() || text.size() > 32) return false;
  for (char c : text) {
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' ||
                    c == '_' || c == '-';
    if (!ok) return false;
  }
  return true;
}

std::string At(size_t line, const std::string& what) { return "line " + std::to_string(line) + ": " + what; }

std::string Quoted(std::string_view word) { return "'" + std::string(word) + "'"; }

}  // namespace

std::array<uint8_t, 20> Identity(const Costume& c) {
  std::vector<uint8_t> bytes(kIdentityPrefix.begin(), kIdentityPrefix.end());
  bytes.push_back(c.character);
  bytes.push_back(c.head);
  const File* files[] = {&c.body_tpr, c.body_cat ? &*c.body_cat : nullptr, c.part_tpr ? &*c.part_tpr : nullptr,
                         c.part_cat ? &*c.part_cat : nullptr};
  for (const File* file : files) {
    if (file && !RawSha1(file->sha1, &bytes)) return {};
  }
  const std::string digest = gamefiles::Sha1Hex(bytes.data(), bytes.size());
  std::vector<uint8_t> raw;
  std::array<uint8_t, 20> out{};
  if (!RawSha1(digest, &raw)) return out;
  std::copy(raw.begin(), raw.end(), out.begin());
  return out;
}

int RecordOf(const Outfit& o, int body, int row) { return row * o.underwear + body; }

RecordLook LookOf(const Outfit& o, int v) {
  if (o.underwear <= 0) return {};  // outside the parser's contract (U is 1 to kMaxUnderwear)
  return {v % o.underwear, v / o.underwear};
}

std::array<uint8_t, 20> Identity(const Outfit& o) {
  std::string text = "doa4-outfit-2\n";
  if (o.colour_rows) text += "colour-rows\n";
  text += "character " + std::to_string(o.character) + "\nunderwear " + std::to_string(o.underwear) + "\nrows " +
          std::to_string(o.parts.size()) + "\n";
  bool good = true;
  const auto sha = [&](const File& f) {
    good = good && Sha1Text(f.sha1);
    return f.sha1;
  };
  for (const FilePair& b : o.bodies) text += "body " + sha(b.tpr) + " " + sha(b.cat) + "\n";
  for (const PartRef& p : o.parts) {
    switch (p.kind) {
      case PartRef::Kind::kPart:
        text += "row " + sha(p.files.tpr) + " " + sha(p.files.cat) + "\n";
        break;
      case PartRef::Kind::kWhole:
        text += "whole " + sha(p.files.tpr) + " " + sha(p.files.cat) + "\n";
        break;
      case PartRef::Kind::kNone:
        text += "row none\n";
        break;
      case PartRef::Kind::kRetail:
        text += "row retail:" + std::to_string(p.retail) + "\n";
        break;
    }
  }
  for (const PackageRef& p : o.packages) {
    std::vector<std::pair<std::string, File>> roles = p.roles;
    std::sort(roles.begin(), roles.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    text += "package";
    if (roles.empty()) text += " -";
    for (const auto& [role, file] : roles) text += " " + role + "=" + sha(file);
    text += "\n";
  }
  std::array<uint8_t, 20> out{};
  if (!good) return out;
  std::vector<uint8_t> raw;
  if (!RawSha1(gamefiles::Sha1Hex(reinterpret_cast<const uint8_t*>(text.data()), text.size()), &raw)) return out;
  std::copy(raw.begin(), raw.end(), out.begin());
  return out;
}

std::vector<HeadPair> RetailHeads(const GuestBytes& guest, uint32_t character,
                                  const std::function<bool(uint32_t file)>& is_placeholder) {
  std::vector<HeadPair> heads;
  const uint32_t count = costumes::RecordCount(guest, character);
  if (count == 0) return heads;
  const uint32_t block = guest.ReadBe32(costumes::kModelTable + 8 * character + 4);
  for (uint32_t m = 0; m < count; ++m) {
    const uint32_t record = block + 8 * m;
    const HeadPair pair{Be16(guest, record + 4), Be16(guest, record + 6)};
    if (pair == HeadPair(0xFFFF, 0xFFFF)) continue;
    if (is_placeholder && is_placeholder(Be16(guest, record))) continue;
    if (std::find(heads.begin(), heads.end(), pair) == heads.end()) heads.push_back(pair);
  }
  return heads;
}

namespace {

// Format 2's row name: 1-24 of [A-Z0-9_].
bool RowNameText(std::string_view text) {
  if (text.empty() || text.size() > 24) return false;
  for (char c : text) {
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
  }
  return true;
}

constexpr std::string_view kRoles[] = {"surface", "arm-roll", "chains",    "head-chains",
                                       "grids",   "accessories", "materials", "eyes", "neck"};

// The format 2 lines after the header, one call per line, then Finish. Each returns "" or the error ("line N: ...").
class Format2 {
 public:
  explicit Format2(ParseResult* out) : out_(*out) {}

  std::string Line(size_t n, const std::vector<std::string_view>& w) {
    if (open_ && w[0] != "body") return Short();
    if (w[0] == "file") return FileLine(n, w);
    if (w[0] == "part") return PartLine(n, w, false);
    if (w[0] == "whole") return PartLine(n, w, true);
    if (w[0] == "outfit") return OutfitLine(n, w);
    if (w[0] == "body") return BodyLine(n, w);
    if (w[0] == "package") return PackageLine(n, w);
    return At(n, "unknown line " + Quoted(w[0]));
  }

  std::string Finish() {
    if (open_) return Short();
    std::vector<const Package*> by_line;
    for (const auto& [name, p] : packages_) by_line.push_back(&p);
    std::sort(by_line.begin(), by_line.end(), [](const Package* a, const Package* b) { return a->line < b->line; });
    for (const Package* p : by_line) {
      if (!model_tprs_.count(p->ref.model.name)) {
        return At(p->line, "package model " + Quoted(p->ref.model.name) + " is not the tpr of a body or part line");
      }
    }
    for (Part& part : out_.parts) part.package = PackageOf(part.files.tpr);
    for (Outfit& o : out_.outfits) {
      for (const FilePair& b : o.bodies) o.packages.push_back(PackageOf(b.tpr));
      for (const PartRef& p : o.parts) {
        if (p.kind == PartRef::Kind::kPart || p.kind == PartRef::Kind::kWhole) {
          o.packages.push_back(PackageOf(p.files.tpr));
        }
      }
    }
    return {};
  }

 private:
  struct Declared {
    File file;
    size_t line = 0;
  };
  struct Package {
    PackageRef ref;
    size_t line = 0;
  };

  // The declared file `name`, or null with *why set.
  const File* Find(size_t n, std::string_view name, std::string* why) const {
    const auto it = files_.find(std::string(name));
    if (it == files_.end()) {
      *why = At(n, "file " + Quoted(name) + " has no file line");
      return nullptr;
    }
    return &it->second.file;
  }

  // The open outfit has fewer body lines than its U: named at the outfit's line.
  std::string Short() const {
    const Outfit& o = out_.outfits.back();
    return At(outfit_line_, "outfit " + Quoted(o.label) + " needs " + std::to_string(o.underwear) +
                                " body lines, it has " + std::to_string(o.bodies.size()));
  }

  PackageRef PackageOf(const File& model) const {
    const auto it = packages_.find(model.name);
    return it == packages_.end() ? PackageRef{model, {}} : it->second.ref;
  }

  std::string FileLine(size_t n, const std::vector<std::string_view>& w) {
    if (w.size() != 4) return At(n, "a file line has 4 words, this one has " + std::to_string(w.size()));
    uint64_t size = 0;
    if (!suits::SafeFileName(w[1])) return At(n, "bad file name " + Quoted(w[1]));
    if (!Number(w[2], UINT64_MAX, &size)) return At(n, "bad size " + Quoted(w[2]));
    if (!Sha1Text(w[3])) return At(n, "bad sha1 " + Quoted(w[3]));
    const std::string name(w[1]);
    const auto it = files_.find(name);
    if (it != files_.end()) {
      return At(n, "file " + Quoted(name) + " is declared twice (first on line " + std::to_string(it->second.line) + ")");
    }
    files_.emplace(name, Declared{File{name, size, std::string(w[3])}, n});
    return {};
  }

  std::string PartLine(size_t n, const std::vector<std::string_view>& w, bool whole) {
    if (w.size() != 6) return At(n, "a part line has 6 words, this one has " + std::to_string(w.size()));
    uint64_t v = 0;
    if (!Number(w[1], kCharacters - 1, &v)) return At(n, "bad character " + Quoted(w[1]));
    if (!LabelText(w[2])) return At(n, "bad part id " + Quoted(w[2]));
    if (w[2] == "none") return At(n, "part id 'none' is reserved");
    std::string why;
    const File* tpr = Find(n, w[3], &why);
    if (!tpr) return why;
    const File* cat = Find(n, w[4], &why);
    if (!cat) return why;
    if (!RowNameText(w[5])) return At(n, "bad row name " + Quoted(w[5]));
    const auto key = std::make_pair(int(v), std::string(w[2]));
    const auto it = part_lines_.find(key);
    if (it != part_lines_.end()) {
      return At(n, "part " + Quoted(w[2]) + " of character " + std::to_string(v) + " is declared twice (first on line " +
                       std::to_string(it->second.first) + ")");
    }
    part_lines_.emplace(key, std::make_pair(n, out_.parts.size()));
    model_tprs_.insert(tpr->name);
    out_.parts.push_back(Part{int(v), std::string(w[2]), FilePair{*tpr, *cat}, std::string(w[5]), {}, whole});
    return {};
  }

  std::string OutfitLine(size_t n, const std::vector<std::string_view>& w) {
    if (w.size() != 5) return At(n, "an outfit line has 5 words, this one has " + std::to_string(w.size()));
    Outfit o;
    uint64_t v = 0;
    if (!Number(w[1], kCharacters - 1, &v)) return At(n, "bad character " + Quoted(w[1]));
    o.character = int(v);
    if (!LabelText(w[2])) return At(n, "bad label " + Quoted(w[2]));
    o.label = std::string(w[2]);
    if (const auto it = outfit_labels_.find(o.label); it != outfit_labels_.end()) {
      return At(n, "outfit " + Quoted(w[2]) + " is declared twice (first on line " + std::to_string(it->second) + ")");
    }
    outfit_labels_.emplace(o.label, n);
    if (!Number(w[3], kMaxUnderwear, &v) || v == 0) return At(n, "bad underwear count " + Quoted(w[3]));
    o.underwear = int(v);
    std::vector<std::string_view> entries;
    for (std::string_view list = w[4];;) {
      const size_t comma = list.find(',');
      entries.push_back(list.substr(0, comma));
      if (comma == std::string_view::npos) break;
      list.remove_prefix(comma + 1);
    }
    for (std::string_view e : entries) {
      if (e.empty()) return At(n, "bad parts list " + Quoted(w[4]));
    }
    if (entries.size() > size_t(kMaxRows)) {
      return At(n, "a parts list has 1 to " + std::to_string(kMaxRows) + " entries, this one has " +
                       std::to_string(entries.size()));
    }
    for (std::string_view e : entries) {
      PartRef ref;
      if (e == "none") {
        ref.kind = PartRef::Kind::kNone;
        ref.row_name = o.character == kLeon ? "NO_GLASSES" : "ORIGINAL";
      } else if (e.substr(0, 7) == "retail:") {
        if (!Number(e.substr(7), kOwnHead - 1, &v)) return At(n, "bad retail head " + Quoted(e));
        ref.kind = PartRef::Kind::kRetail;
        ref.retail = uint8_t(v);
      } else {
        const auto it = part_lines_.find(std::make_pair(o.character, std::string(e)));
        if (it == part_lines_.end()) {
          return At(n, Quoted(e) + " is not a part of character " + std::to_string(o.character) + " in this source");
        }
        const Part& part = out_.parts[it->second.second];
        ref.kind = part.whole ? PartRef::Kind::kWhole : PartRef::Kind::kPart;
        ref.id = part.id;
        ref.files = part.files;
        ref.row_name = part.row_name;
      }
      for (const PartRef& had : o.parts) {
        if (had.kind == ref.kind && had.id == ref.id && had.retail == ref.retail) {
          return At(n, "parts list entry " + Quoted(e) + " is named twice");
        }
      }
      o.parts.push_back(std::move(ref));
    }
    out_.outfits.push_back(std::move(o));
    open_ = true;
    outfit_line_ = n;
    return {};
  }

  std::string BodyLine(size_t n, const std::vector<std::string_view>& w) {
    if (!open_) return At(n, "a body line that no outfit asked for");
    Outfit& o = out_.outfits.back();
    if (w.size() == 2 && w[1] == "default") {
      if (o.bodies.empty()) return At(n, "body default cannot be the first body");
      o.bodies.push_back(o.bodies[0]);
    } else if (w.size() == 3) {
      std::string why;
      const File* tpr = Find(n, w[1], &why);
      if (!tpr) return why;
      const File* cat = Find(n, w[2], &why);
      if (!cat) return why;
      model_tprs_.insert(tpr->name);
      o.bodies.push_back(FilePair{*tpr, *cat});
    } else {
      return At(n, "a body line has 3 words, or 2 for body default; this one has " + std::to_string(w.size()));
    }
    open_ = int(o.bodies.size()) < o.underwear;
    return {};
  }

  std::string PackageLine(size_t n, const std::vector<std::string_view>& w) {
    if (w.size() < 3) return At(n, "a package line has at least 3 words, this one has " + std::to_string(w.size()));
    std::string why;
    const File* model = Find(n, w[1], &why);
    if (!model) return why;
    const auto it = packages_.find(model->name);
    if (it != packages_.end()) {
      return At(n, "file " + Quoted(model->name) + " already has a package (line " + std::to_string(it->second.line) + ")");
    }
    Package p{PackageRef{*model, {}}, n};
    for (size_t k = 2; k < w.size(); ++k) {
      const size_t eq = w[k].find('=');
      if (eq == std::string_view::npos || eq == 0 || eq + 1 == w[k].size()) {
        return At(n, "bad package entry " + Quoted(w[k]));
      }
      const std::string_view role = w[k].substr(0, eq);
      if (std::find(std::begin(kRoles), std::end(kRoles), role) == std::end(kRoles)) {
        return At(n, "unknown package role " + Quoted(role));
      }
      for (const auto& have : p.ref.roles) {
        if (have.first == role) return At(n, "package role " + Quoted(role) + " named twice");
      }
      const File* file = Find(n, w[k].substr(eq + 1), &why);
      if (!file) return why;
      p.ref.roles.emplace_back(std::string(role), *file);
    }
    std::sort(p.ref.roles.begin(), p.ref.roles.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (std::none_of(p.ref.roles.begin(), p.ref.roles.end(), [](const auto& r) { return r.first == "surface"; })) {
      return At(n, "a package needs a surface file");
    }
    packages_.emplace(model->name, std::move(p));
    return {};
  }

  ParseResult& out_;
  std::map<std::string, Declared> files_;
  std::map<std::pair<int, std::string>, std::pair<size_t, size_t>> part_lines_;  // (character, id) -> (line, index)
  std::map<std::string, Package> packages_;                                     // model tpr name -> its package
  std::set<std::string> model_tprs_;  // the tprs of every body and part line
  bool open_ = false;                 // the last outfit still takes body lines
  size_t outfit_line_ = 0;
  std::map<std::string, size_t> outfit_labels_;  // label -> its outfit line (refusals are keyed by source/label)
};

}  // namespace

ParseResult ParseLibraryManifest(std::string_view text) {
  if (text.size() >= 3 && uint8_t(text[0]) == 0xEF && uint8_t(text[1]) == 0xBB && uint8_t(text[2]) == 0xBF) {
    text.remove_prefix(3);
  }
  const auto fail = [](const std::string& why) {
    ParseResult failed;
    failed.error = why;
    return failed;
  };
  ParseResult result;
  bool header = false;
  std::optional<Format2> v2;
  size_t line_no = 0;
  while (!text.empty()) {
    const size_t nl = text.find('\n');
    std::string_view line = text.substr(0, nl);
    text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
    ++line_no;
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    const std::vector<std::string_view> w = Words(line);
    if (w.empty() || w[0][0] == '#') continue;
    if (!header) {
      if (w.size() == 2 && w[0] == "doa4-costumes" && w[1] == "2") {
        v2.emplace(&result);
      } else if (w.size() != 2 || w[0] != "doa4-costumes" || w[1] != "1") {
        return fail(At(line_no, "not a doa4-costumes 1 manifest"));
      }
      header = true;
      continue;
    }
    if (v2) {
      const std::string why = v2->Line(line_no, w);
      if (!why.empty()) return fail(why);
      continue;
    }
    if (w[0] != "costume") return fail(At(line_no, "unknown line " + Quoted(w[0])));
    if (w.size() != 10 && w.size() != 16) {
      return fail(At(line_no, "a costume line has 10 or 16 words, this one has " + std::to_string(w.size())));
    }
    Costume c;
    uint64_t v = 0;
    if (!Number(w[1], kCharacters - 1, &v)) return fail(At(line_no, "bad character " + Quoted(w[1])));
    c.character = uint8_t(v);
    if (w[2] == "own") {
      c.head = kOwnHead;
    } else if (Number(w[2], kOwnHead - 1, &v)) {
      c.head = uint8_t(v);
    } else {
      return fail(At(line_no, "bad head " + Quoted(w[2])));
    }
    const size_t words = c.head == kOwnHead ? 16 : 10;
    if (w.size() != words) {
      return fail(At(line_no, "a costume with head " + std::string(w[2]) + " has " + std::to_string(words) +
                                  " words, this one has " + std::to_string(w.size())));
    }
    if (!LabelText(w[3])) return fail(At(line_no, "bad label " + Quoted(w[3])));
    c.label = std::string(w[3]);
    File files[4];
    for (size_t k = 0; 4 + 3 * k < words; ++k) {
      const size_t at = 4 + 3 * k;
      if (!suits::SafeFileName(w[at])) return fail(At(line_no, "bad file name " + Quoted(w[at])));
      if (!Number(w[at + 1], UINT64_MAX, &v)) return fail(At(line_no, "bad size " + Quoted(w[at + 1])));
      if (!Sha1Text(w[at + 2])) return fail(At(line_no, "bad sha1 " + Quoted(w[at + 2])));
      files[k] = File{std::string(w[at]), v, std::string(w[at + 2])};
    }
    c.body_tpr = files[0];
    c.body_cat = files[1];
    if (c.head == kOwnHead) {
      c.part_tpr = files[2];
      c.part_cat = files[3];
    }
    result.costumes.push_back(std::move(c));
  }
  if (!header) return fail("empty manifest");
  if (v2) {
    const std::string why = v2->Finish();
    if (!why.empty()) return fail(why);
  }
  return result;
}

bool IsDoax2SuitsSource(std::string_view source) { return source == kLegacyFolder; }

std::string Doax2GroupKey(uint8_t character, std::string_view design) {
  return std::string(kLegacyFolder) + "/c" + std::to_string(character) + "/" + std::string(design);
}

ParseResult FromSuitsManifest(const suits::Manifest& m, const std::function<std::vector<HeadPair>(uint32_t)>& heads) {
  ParseResult result;
  for (const suits::Suit& s : m.suits) {
    Costume c;
    c.character = s.character;
    c.label = s.Label();
    c.source = std::string(kLegacyFolder);
    c.body_tpr = File{s.tpr.name, s.tpr.size, s.tpr.sha1};
    c.body_cat = File{s.cat.name, s.cat.size, s.cat.sha1};
    const std::vector<HeadPair> list = heads(s.character);
    if (s.part_tpr == suits::kNoPart && s.part_cat == suits::kNoPart) {
      if (!list.empty()) {
        return ParseResult{{}, c.label + ": names no head part, but she has " + std::to_string(list.size())};
      }
      c.head = 0;
    } else {
      const auto it = std::find(list.begin(), list.end(), HeadPair(s.part_tpr, s.part_cat));
      if (it == list.end() || it - list.begin() >= kOwnHead) {
        return ParseResult{{}, c.label + ": not one of her head parts"};
      }
      c.head = uint8_t(it - list.begin());
    }
    result.costumes.push_back(std::move(c));
  }
  return result;
}

namespace {

// C18: 22 and 23 share one BSS byte as their costume list.
std::string CheckCharacter(uint32_t character) {
  if (character == 22 || character == 23) return "character " + std::to_string(character) + " takes no costumes";
  return {};
}

}  // namespace

// A source folder's name as UTF-8 text, by a conversion that cannot fail or throw (path::u8string can throw on Windows
// for a name holding an unpaired UTF-16 surrogate, which NTFS allows). Windows: the UTF-16 name converted here, each
// unpaired surrogate becoming '?'. Elsewhere: the name's bytes as they are. Then each byte below 0x20 and 0x7F becomes
// '?', so a skip line carries no control byte. '?' is not a suits::SafeFileName character, so a name that needed any
// replacement is never a safe one.
std::string SourceName(const std::filesystem::path& name) {
  std::string out;
#if defined(_WIN32)
  const std::wstring& w = name.native();
  for (size_t i = 0; i < w.size(); ++i) {
    uint32_t c = uint16_t(w[i]);
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < w.size() && uint16_t(w[i + 1]) >= 0xDC00 && uint16_t(w[i + 1]) <= 0xDFFF) {
      c = 0x10000 + ((c - 0xD800) << 10) + (uint16_t(w[i + 1]) - 0xDC00);
      ++i;
    } else if (c >= 0xD800 && c <= 0xDFFF) {
      out += '?';
      continue;
    }
    if (c < 0x80) {
      out += char(c);
    } else if (c < 0x800) {
      out += char(0xC0 | c >> 6);
      out += char(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
      out += char(0xE0 | c >> 12);
      out += char(0x80 | (c >> 6 & 0x3F));
      out += char(0x80 | (c & 0x3F));
    } else {
      out += char(0xF0 | c >> 18);
      out += char(0x80 | (c >> 12 & 0x3F));
      out += char(0x80 | (c >> 6 & 0x3F));
      out += char(0x80 | (c & 0x3F));
    }
  }
#else
  out = name.native();
#endif
  for (char& ch : out) {
    if (uint8_t(ch) < 0x20 || uint8_t(ch) == 0x7F) ch = '?';
  }
  return out;
}

namespace {

// A source folder's manifest.txt as text; false with *why set when there is none or it cannot be read.
bool ReadManifest(const std::filesystem::path& folder, std::string* text, std::string* why) {
  const std::filesystem::path path = folder / "manifest.txt";
  std::error_code ec;
  if (std::filesystem::status(path, ec).type() == std::filesystem::file_type::not_found) {
    *why = "no manifest.txt";
    return false;
  }
  const uint64_t size = std::filesystem::file_size(path, ec);
  if (!ec && size > suits::kManifestLimit) {
    *why = "manifest.txt is over 1 MiB";
    return false;
  }
  if (!suits::ReadSmallFile(path, suits::kManifestLimit, text)) {
    *why = "manifest.txt is unreadable";
    return false;
  }
  return true;
}

// A model file's bytes: not shorter than 16 bytes and not an empty slot's (16 of 0x77); "" when they pass.
std::string ModelBytes(const File& f, const afs::Source& source) {
  if (source.size() < suits::kPlaceholderSize) {
    return f.name + " is shorter than " + std::to_string(suits::kPlaceholderSize) + " bytes";
  }
  if (source.size() == suits::kPlaceholderSize) {
    // Refused also when the bytes cannot be read back: then they are not shown to be anything else.
    uint8_t bytes[suits::kPlaceholderSize];
    const bool read = source.Read(0, bytes, sizeof bytes);
    if (!read || std::all_of(std::begin(bytes), std::end(bytes), [](uint8_t b) { return b == suits::kPlaceholderByte; })) {
      return f.name + " is an empty slot's bytes";
    }
  }
  return {};
}

// C45's checks in their order; "" and *out filled (identity set, files held) when every one passes.
std::string CheckCostume(const std::filesystem::path& folder, const Costume& costume,
                         const std::function<std::vector<HeadPair>(uint32_t)>& heads, Checked* out) {
  std::string why = CheckCharacter(costume.character);
  if (!why.empty()) return why;
  if (costume.head != kOwnHead) {
    const size_t count = heads(costume.character).size();
    if (costume.head >= count && !(costume.head == 0 && count == 0)) {
      return "head " + std::to_string(costume.head) + " is not one of her " + std::to_string(count) + " head parts";
    }
  }
  const File* files[4] = {&costume.body_tpr, costume.body_cat ? &*costume.body_cat : nullptr,
                          costume.part_tpr ? &*costume.part_tpr : nullptr,
                          costume.part_cat ? &*costume.part_cat : nullptr};
  for (const File* f : files) {
    if (f && f->size >= afs::kEntryLimit) return f->name + " is above " + std::to_string(afs::kEntryLimit - 1) + " bytes";
  }
  std::shared_ptr<const afs::Source>* held[4] = {&out->body_tpr, &out->body_cat, &out->part_tpr, &out->part_cat};
  for (size_t i = 0; i < 4; ++i) {
    const File* f = files[i];
    if (!f) continue;
    std::shared_ptr<const afs::Source> source = suits::OpenChecked(folder, suits::SuitFile{f->name, f->size, f->sha1}, &why);
    if (!source) return why;
    why = ModelBytes(*f, *source);
    if (!why.empty()) return why;
    *held[i] = std::move(source);
  }
  out->costume = costume;
  out->costume.identity = Identity(costume);
  if (out->costume.identity == std::array<uint8_t, 20>{}) return "its identity could not be computed";
  return {};
}

// Format 2: each file of a source opened and checked (suits::OpenChecked: size and SHA-1) once: by OpenAhead, else at its
// first use.
struct Opened {
  std::shared_ptr<const afs::Source> source;  // null when the check failed
  std::string why;
};
using OpenCache = std::map<std::string, Opened>;

const Opened& OpenOnce(const std::filesystem::path& folder, const File& f, OpenCache* cache) {
  auto it = cache->find(f.name);
  if (it == cache->end()) {
    Opened o;
    o.source = suits::OpenChecked(folder, suits::SuitFile{f.name, f.size, f.sha1}, &o.why);
    it = cache->emplace(f.name, std::move(o)).first;
  }
  return it->second;
}

// Every file CheckOutfit can ask OpenOnce for, opened and checked at once on several threads (suits::OpenCheckedAll), so that
// OpenOnce finds it there. An outfit's refusal stays CheckOutfit's own: a file at or above the size limit is not opened here
// (a model file that size refuses its outfit before any open, a package role file is left to OpenOnce), and what an outfit
// refused earlier names is read for nothing.
void OpenAhead(const std::filesystem::path& folder, const std::vector<Outfit>& outfits, OpenCache* cache) {
  std::vector<suits::SuitFile> files;
  std::set<std::string> named;
  const auto add = [&](const File& f) {
    if (f.size < afs::kEntryLimit && named.insert(f.name).second) files.push_back(suits::SuitFile{f.name, f.size, f.sha1});
  };
  for (const Outfit& o : outfits) {
    for (const FilePair& b : o.bodies) {
      add(b.tpr);
      add(b.cat);
    }
    for (const PartRef& p : o.parts) {
      if (p.kind != PartRef::Kind::kPart && p.kind != PartRef::Kind::kWhole) continue;
      add(p.files.tpr);
      add(p.files.cat);
    }
    for (const PackageRef& p : o.packages) {
      for (const auto& role : p.roles) add(role.second);
    }
  }
  std::vector<suits::CheckedFile> opened = suits::OpenCheckedAll(folder, files);
  for (size_t i = 0; i < files.size(); ++i) {
    cache->emplace(files[i].name, Opened{std::move(opened[i].source), std::move(opened[i].why)});
  }
}

// A format 2 outfit's checks in their order, the first failure naming it: character (22 and 23 take none), each retail
// row (an index below the size of heads(character), or 0 when that list is empty), each model file's manifest size
// (below afs::kEntryLimit; bodies in body order, then part rows in row order, tpr before cat), then each model file in
// that order (OpenOnce, then ModelBytes), then each package role file (OpenOnce), then its identity (not all zero).
std::string CheckOutfit(const std::filesystem::path& folder, const Outfit& outfit,
                        const std::function<std::vector<HeadPair>(uint32_t)>& heads, OpenCache* cache,
                        CheckedOutfit* out) {
  std::string why = CheckCharacter(uint32_t(outfit.character));
  if (!why.empty()) return why;
  std::optional<size_t> count;  // her head parts, asked once
  for (const PartRef& p : outfit.parts) {
    if (p.kind != PartRef::Kind::kRetail) continue;
    if (!count) count = heads(uint32_t(outfit.character)).size();
    if (p.retail >= *count && !(p.retail == 0 && *count == 0)) {
      return "retail:" + std::to_string(p.retail) + " is not one of her " + std::to_string(*count) + " head parts";
    }
  }
  std::vector<const FilePair*> models;  // bodies, then part rows (null for none and retail rows)
  for (const FilePair& b : outfit.bodies) models.push_back(&b);
  for (const PartRef& p : outfit.parts) {
    models.push_back((p.kind == PartRef::Kind::kPart || p.kind == PartRef::Kind::kWhole) ? &p.files : nullptr);
  }
  for (const FilePair* m : models) {
    for (const File* f : {m ? &m->tpr : nullptr, m ? &m->cat : nullptr}) {
      if (f && f->size >= afs::kEntryLimit) return f->name + " is above " + std::to_string(afs::kEntryLimit - 1) + " bytes";
    }
  }
  std::vector<HeldPair> held;
  for (const FilePair* m : models) {
    HeldPair pair;
    if (m) {
      for (const auto& [f, slot] : {std::make_pair(&m->tpr, &pair.tpr), std::make_pair(&m->cat, &pair.cat)}) {
        const Opened& o = OpenOnce(folder, *f, cache);
        if (!o.source) return o.why;
        why = ModelBytes(*f, *o.source);
        if (!why.empty()) return why;
        *slot = o.source;
      }
    }
    held.push_back(std::move(pair));
  }
  for (const PackageRef& p : outfit.packages) {
    for (const auto& role : p.roles) {
      const Opened& o = OpenOnce(folder, role.second, cache);
      if (!o.source) return o.why;
      out->package_files.push_back(o.source);
    }
  }
  out->bodies.assign(held.begin(), held.begin() + ptrdiff_t(outfit.bodies.size()));
  out->parts.assign(held.begin() + ptrdiff_t(outfit.bodies.size()), held.end());
  out->outfit = outfit;
  out->outfit.identity = Identity(outfit);
  if (out->outfit.identity == std::array<uint8_t, 20>{}) return "its identity could not be computed";
  return {};
}

}  // namespace

Loaded Load(const std::filesystem::path& user_data, const std::function<std::vector<HeadPair>(uint32_t)>& heads) {
  Loaded loaded;
  const auto check = [&](const std::filesystem::path& folder, const Costume& costume) {
    Checked checked;
    const std::string why = CheckCostume(folder, costume, heads, &checked);
    if (why.empty()) {
      loaded.costumes.push_back(std::move(checked));
    } else {
      loaded.skipped.push_back(costume.source + "/" + costume.label + ": " + why);
    }
  };
  std::error_code ec;

  // The legacy folder: validate each suit individually, then group accepted suits by (character, design)
  // in first-seen design order into colour_rows outfits (colours sorted ascending), then put her animal suit, Chinese
  // dress and sailor uniform last (picks::ListClassOf). An old import's copies of another girl's suits are left out.
  const std::string legacy_name(kLegacyFolder);
  const std::filesystem::path legacy = user_data / legacy_name;
  if (std::filesystem::is_directory(legacy, ec)) {
    std::string text, why;
    if (ReadManifest(legacy, &text, &why)) {
      const suits::ParseResult parsed = suits::ParseManifest(text);
      std::string pack_problem;
      const std::shared_ptr<const suits::SuitPack> pack = suits::SuitPack::Open(legacy, &pack_problem);
      if (!parsed.manifest) {
        why = parsed.error;
      } else if (!pack_problem.empty()) {
        why = pack_problem;
      } else {
        struct AcceptedSuit {
          int colour = 0;
          FilePair files;
          HeldPair held;
          PartRef part;
        };
        struct SuitGroup {
          uint8_t character = 0;
          std::string design;
          std::vector<AcceptedSuit> members;
        };
        std::vector<SuitGroup> groups;
        std::map<std::pair<uint8_t, std::string>, size_t> group_index;

        // Every file the checks below can come to, opened and checked at once on several threads: tpr and cat of each suit
        // that is still offered and whose files are below the size limit. A suit refused before its files keeps its reason.
        std::vector<suits::SuitFile> ahead;
        std::vector<size_t> ahead_at;  // for each suit, where its tpr is in `ahead` (its cat follows)
        for (const suits::Suit& s : parsed.manifest->suits) {
          ahead_at.push_back(ahead.size());
          if (suits::picks::IsRetired(s.character, s.design, s.colour)) continue;
          if (s.tpr.size >= afs::kEntryLimit || s.cat.size >= afs::kEntryLimit) continue;
          ahead.push_back(s.tpr);
          ahead.push_back(s.cat);
        }
        std::vector<suits::CheckedFile> opened = suits::OpenCheckedAll(legacy, ahead, pack.get());

        for (size_t suit_index = 0; suit_index < parsed.manifest->suits.size(); ++suit_index) {
          const suits::Suit& s = parsed.manifest->suits[suit_index];
          const std::string key = s.Key();
          if (suits::picks::IsRetired(s.character, s.design, s.colour)) {
            loaded.skipped.push_back(legacy_name + "/" + key + ": another girl's suit, no longer offered");
            continue;
          }
          const std::string character = CheckCharacter(s.character);  // C45: the character before the head
          if (!character.empty()) {
            loaded.skipped.push_back(legacy_name + "/" + key + ": " + character);
            continue;
          }
          PartRef part;
          const std::vector<HeadPair> list = heads(s.character);
          if (s.part_tpr == suits::kNoPart && s.part_cat == suits::kNoPart) {
            if (!list.empty()) {
              loaded.skipped.push_back(legacy_name + "/" + key + ": names no head part, but she has " +
                                       std::to_string(list.size()));
              continue;
            }
            part.kind = PartRef::Kind::kNone;
          } else {
            const auto it = std::find(list.begin(), list.end(), HeadPair(s.part_tpr, s.part_cat));
            if (it == list.end() || it - list.begin() >= kOwnHead) {
              loaded.skipped.push_back(legacy_name + "/" + key + ": not one of her head parts");
              continue;
            }
            part.kind = PartRef::Kind::kRetail;
            part.retail = uint8_t(it - list.begin());
          }
          const File tpr{s.tpr.name, s.tpr.size, s.tpr.sha1};
          const File cat{s.cat.name, s.cat.size, s.cat.sha1};
          if (tpr.size >= afs::kEntryLimit) {
            loaded.skipped.push_back(legacy_name + "/" + key + ": " + tpr.name + " is above " +
                                     std::to_string(afs::kEntryLimit - 1) + " bytes");
            continue;
          }
          if (cat.size >= afs::kEntryLimit) {
            loaded.skipped.push_back(legacy_name + "/" + key + ": " + cat.name + " is above " +
                                     std::to_string(afs::kEntryLimit - 1) + " bytes");
            continue;
          }
          suits::CheckedFile &open_tpr = opened[ahead_at[suit_index]], &open_cat = opened[ahead_at[suit_index] + 1];
          std::shared_ptr<const afs::Source> held_tpr = std::move(open_tpr.source);
          if (!held_tpr) {
            loaded.skipped.push_back(legacy_name + "/" + key + ": " + open_tpr.why);
            continue;
          }
          std::string file_err = ModelBytes(tpr, *held_tpr);
          if (!file_err.empty()) {
            loaded.skipped.push_back(legacy_name + "/" + key + ": " + file_err);
            continue;
          }
          std::shared_ptr<const afs::Source> held_cat = std::move(open_cat.source);
          if (!held_cat) {
            loaded.skipped.push_back(legacy_name + "/" + key + ": " + open_cat.why);
            continue;
          }
          file_err = ModelBytes(cat, *held_cat);
          if (!file_err.empty()) {
            loaded.skipped.push_back(legacy_name + "/" + key + ": " + file_err);
            continue;
          }
          const auto gk = std::make_pair(s.character, s.design);
          auto it = group_index.find(gk);
          if (it == group_index.end()) {
            it = group_index.emplace(gk, groups.size()).first;
            groups.push_back(SuitGroup{s.character, s.design, {}});
          }
          groups[it->second].members.push_back(
              AcceptedSuit{s.colour, FilePair{tpr, cat}, HeldPair{std::move(held_tpr), std::move(held_cat)}, part});
        }

        std::stable_sort(groups.begin(), groups.end(), [](const SuitGroup& a, const SuitGroup& b) {
          return suits::picks::ListClassOf(a.design) < suits::picks::ListClassOf(b.design);
        });
        for (SuitGroup& g : groups) {
          std::stable_sort(g.members.begin(), g.members.end(),
                           [](const AcceptedSuit& a, const AcceptedSuit& b) { return a.colour < b.colour; });
          if (g.members.size() > size_t(kMaxRows)) {
            loaded.skipped.push_back(Doax2GroupKey(g.character, g.design) + ": has " +
                                     std::to_string(g.members.size()) + " colours, max is " + std::to_string(kMaxRows));
            continue;
          }
          const PartRef& shared_part = g.members[0].part;
          bool mixed_heads = false;
          for (size_t i = 1; i < g.members.size(); ++i) {
            if (g.members[i].part.kind != shared_part.kind || g.members[i].part.retail != shared_part.retail) {
              mixed_heads = true;
              break;
            }
          }
          if (mixed_heads) {
            loaded.skipped.push_back(Doax2GroupKey(g.character, g.design) + ": colours do not share one head part");
            continue;
          }
          CheckedOutfit checked;
          checked.outfit.character = int(g.character);
          checked.outfit.label = g.design;
          checked.outfit.source = legacy_name;
          checked.outfit.underwear = 1;
          checked.outfit.colour_rows = true;
          checked.outfit.bodies.reserve(g.members.size());
          checked.outfit.parts.assign(g.members.size(), shared_part);
          checked.bodies.reserve(g.members.size());
          checked.parts.resize(g.members.size());
          for (AcceptedSuit& m : g.members) {
            checked.outfit.bodies.push_back(std::move(m.files));
            checked.bodies.push_back(std::move(m.held));
          }
          checked.outfit.identity = Identity(checked.outfit);
          if (checked.outfit.identity == std::array<uint8_t, 20>{}) {
            loaded.skipped.push_back(Doax2GroupKey(g.character, g.design) + ": its identity could not be computed");
            continue;
          }
          loaded.outfits.push_back(std::move(checked));
        }
      }
    }
    if (!why.empty()) loaded.skipped.push_back(legacy_name + ": " + why);
  }

  // The library sources, by the bytes of their UTF-8 names (char_traits<char> compares as unsigned char).
  const std::filesystem::path root = user_data / "costumes";
  if (!std::filesystem::is_directory(root, ec)) return loaded;
  std::vector<std::pair<std::string, std::filesystem::path>> sources;
  for (std::filesystem::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
    sources.emplace_back(SourceName(it->path().filename()), it->path());
  }
  std::sort(sources.begin(), sources.end());
  for (const auto& [name, folder] : sources) {
    std::string text, why;
    if (!std::filesystem::is_directory(folder, ec)) {
      why = "not a folder";
    } else if (!suits::SafeFileName(name)) {
      why = "unsafe folder name";
    } else if (ReadManifest(folder, &text, &why)) {
      const ParseResult parsed = ParseLibraryManifest(text);
      why = parsed.error;
      for (Costume costume : parsed.costumes) {
        costume.source = name;
        check(folder, costume);
      }
      OpenCache opened;  // format 2: this source's files, each checked once
      OpenAhead(folder, parsed.outfits, &opened);
      for (Outfit outfit : parsed.outfits) {
        outfit.source = name;
        CheckedOutfit checked;
        const std::string refused = CheckOutfit(folder, outfit, heads, &opened, &checked);
        if (refused.empty()) {
          loaded.outfits.push_back(std::move(checked));
        } else {
          loaded.skipped.push_back(name + "/" + outfit.label + ": " + refused);
        }
      }
    }
    if (!why.empty()) loaded.skipped.push_back(name + ": " + why);
  }
  return loaded;
}

}  // namespace doa4::library
