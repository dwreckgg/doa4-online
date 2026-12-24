// The colour-costume slots. See doa4_colour_costumes.h.

#include "doa4_colour_costumes.h"
#include "doa4_colour_costumes_internal.h"
#include "doa4_colour_make.h"

#include <algorithm>
#include <atomic>
#include <fstream>

#include "doa4_gamefiles.h"
#include "doa4_suits_manifest.h"
#include "doa4_utf8.h"

namespace doa4::colour_costumes {

namespace {

// Task 2's value table (ou_runs/colour_costumes/colours/values.txt), printed by a script from it; the two Halo 3 rows
// (Pink on base COS. 3, Orchid on base COS. 6) from colours_po/values.txt (Spartan pink/orchid plan, Task 3); two
// extra Alpha-152 variants (DOA5LR Cos 15 Light Blue, Cos 12 Fallen Angel) appended on avt.afs creature-placeholder
// entries 380-381; ten Christmas costumes on 382-391, made with the art pack (doa4_costume_art.h) on Spartan's COS. 1 and
// Alpha's. tpr_file = 914 + avt.afs entry (373-391).
constexpr SlotTable kSlots = {
    SlotDef{Slot::kAlphaRed, "alpha_red", 16, 1, 1287, 428, 427, 3758080, "caf01e0e2d9874c8f87f664ecfe3469ee864999e"},
    SlotDef{Slot::kAlphaBlue, "alpha_blue", 16, -1, 1288, 428, 427, 3758080, "c9c10d06da970a63460521eff34f0a3119b8e192"},
    SlotDef{Slot::kAlphaLilac, "alpha_lilac", 16, -1, 1289, 428, 427, 3758080, "624851c6b8ce5550fa169db4b0371e87a401f6b4"},
    SlotDef{Slot::kSpartanH3Pink, "spartan_h3_pink", 18, -1, 1290, 440, 439, 18741248, "21f76e0b9f91bf5bfa9b1a1bdaee328b36e77a45"},
    SlotDef{Slot::kSpartanH3Orchid, "spartan_h3_orchid", 18, -1, 1291, 446, 445, 18741248, "40b71311f008d6cd7b773502777033ad70c51f4c"},
    SlotDef{Slot::kSpartanH2Orange, "spartan_h2_orange", 18, -1, 1292, 438, 437, 18741248, "f9c779965c82b84bbc8b1320469327ac53a959e2"},
    SlotDef{Slot::kSpartanH2Cyan, "spartan_h2_cyan", 18, -1, 1293, 448, 447, 18741248, "9dde70ca7fc656da0e4026e6c2b0d9d9cc7c5c50"},
    SlotDef{Slot::kAlphaLightBlue, "alpha_light_blue", 16, -1, 1294, 428, 427, 3758080, "4c7ac74e90aa15962bb07c0b5f145e38374683f1"},
    SlotDef{Slot::kAlphaFallenAngel, "alpha_fallen_angel", 16, -1, 1295, 428, 427, 3758080, "42e1656dbf561f0e01e5c21f69550d8ff9cc2ffb"},
    SlotDef{Slot::kSpartanSanta, "spartan_santa", 18, -1, 1296, 436, 435, 19195904, "0d2cbd6916462f6fc2cd0ccdd4b5d7cd3dbb09ea"},
    SlotDef{Slot::kSpartanTree, "spartan_tree", 18, -1, 1297, 436, 435, 19101696, "fa6d637d384392184df434dc6398d41c913f7ff0"},
    SlotDef{Slot::kSpartanSweater, "spartan_sweater", 18, -1, 1298, 436, 435, 18741248, "6092727b3385becaaa7fd9e451751acbde29201e"},
    SlotDef{Slot::kSpartanNutcracker, "spartan_nutcracker", 18, -1, 1299, 436, 435, 18741248, "f4a453b4ebab74f96d1f8f4677cef05c005d4422"},
    SlotDef{Slot::kAlphaSanta, "alpha_santa", 16, -1, 1300, 428, 427, 3897344, "4ab1dc121401472b86aa0741c2d10e9ea0600f60"},
    SlotDef{Slot::kAlphaCandyCane, "alpha_candy_cane", 16, -1, 1301, 428, 427, 3758080, "9fd5d50f58dfeeda5db0b1342f94454aa87af3c2"},
    SlotDef{Slot::kAlphaEvergreen, "alpha_evergreen", 16, -1, 1302, 428, 427, 3758080, "2f2f1ea2154dc7a2a3e70abb4e318ad1a36e6892"},
    SlotDef{Slot::kAlphaSnowQueen, "alpha_snow_queen", 16, -1, 1303, 428, 427, 3758080, "12faf57f13a4e300b7624d645d0f4e36ff1a13cf"},
    SlotDef{Slot::kAlphaTreeLights, "alpha_tree_lights", 16, -1, 1304, 428, 427, 3758080, "751d9e3a4fe2e69a713742120f52295dc4db4f68"},
    SlotDef{Slot::kAlphaRudolph, "alpha_rudolph", 16, -1, 1305, 428, 427, 4503552, "7e317fafffb39366989ec7a776f72d276fb54732"},
};

}  // namespace

// Declared in doa4_colour_costumes_internal.h (EntrySource and FilledSource are defined there): ReadSmallFile,
// HashSource, SourcesHashed, Printable, ParseManifest, OpenChecked.

bool ReadSmallFile(const std::filesystem::path& path, uint64_t limit, std::string* out) {
  std::error_code ec;
  const uint64_t size = std::filesystem::file_size(path, ec);
  if (ec || size > limit) return false;
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  out->assign(size_t(size), '\0');
  return bool(in.read(out->data(), std::streamsize(size)));
}

namespace {
std::atomic<uint64_t> g_hashed{0};
}  // namespace
uint64_t SourcesHashed() { return g_hashed; }

std::string HashSource(const afs::Source& source) {
  ++g_hashed;
  gamefiles::Sha1 sha;
  std::vector<uint8_t> buffer(size_t(1) << 20);
  for (uint64_t at = 0; at < source.size();) {
    const size_t n = size_t(std::min<uint64_t>(buffer.size(), source.size() - at));
    if (!source.Read(at, buffer.data(), n)) return {};
    sha.Update(buffer.data(), n);
    at += n;
  }
  return sha.HexDigest();
}

namespace {

std::vector<std::string> Words(std::string_view line) {
  std::vector<std::string> words;
  size_t i = 0;
  while (i < line.size()) {
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    const size_t start = i;
    while (i < line.size() && line[i] != ' ' && line[i] != '\t') ++i;
    if (i > start) words.emplace_back(line.substr(start, i - start));
  }
  return words;
}

// A plain file name inside the folder: the suits' allow-list (letters, digits, '_', '.', '-'; not starting with '.'; at
// most 64 bytes), so no path, drive, stream or byte that does not convert to a path, and no ".." anywhere.
bool PlainFileName(const std::string& file) {
  return suits::SafeFileName(file) && file.find("..") == std::string::npos;
}

}  // namespace

// Text for a note: bytes outside printable ASCII as \xNN, so a log line never carries them raw. Every note that holds
// text from outside the program (a manifest line, a word of it, a file name, the folder's path) holds it through this.
std::string Printable(const std::string& text) {
  static const char kHex[] = "0123456789ABCDEF";
  std::string out;
  for (char c : text) {
    const uint8_t b = uint8_t(c);
    if (b >= 0x20 && b < 0x7F) {
      out += c;
    } else {
      out += "\\x";
      out += kHex[b >> 4];
      out += kHex[b & 15];
    }
  }
  return out;
}

// The manifest's file name per slot index (empty: no usable line); notes for the lines it ignores and the names it
// refuses. `refused[i]`: the slot's line named a path.
Parsed ParseManifest(const SlotTable& slots, std::string text, std::vector<std::string>* notes) {
  Parsed p{std::vector<std::string>(kSlotCount), std::vector<bool>(kSlotCount, false)};
  if (text.size() >= 3 && uint8_t(text[0]) == 0xEF && uint8_t(text[1]) == 0xBB && uint8_t(text[2]) == 0xBF) text.erase(0, 3);
  std::vector<size_t> seen_at(kSlotCount, 0);  // the line number that named the slot, 0 = none yet
  size_t number = 0;
  for (size_t start = 0; start < text.size();) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    std::string_view line(text.data() + start, end - start);
    start = end + 1;
    ++number;
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    const std::vector<std::string> words = Words(line);
    if (words.empty() || words[0][0] == '#') continue;
    const std::string at = "manifest line " + std::to_string(number);
    if (words.size() != 2) {
      notes->push_back(at + " ignored (not \"<slot> <file>\"): " + Printable(std::string(line)));
      continue;
    }
    size_t slot = kSlotCount;
    for (size_t i = 0; i < kSlotCount; ++i) {
      if (words[0] == slots[i].name) slot = i;
    }
    if (slot == kSlotCount) {
      notes->push_back(at + " ignored (no colour slot is called " + Printable(words[0]) + ")");
      continue;
    }
    if (seen_at[slot]) {
      notes->push_back(at + " ignored (" + words[0] + " is already named on line " + std::to_string(seen_at[slot]) + ")");
      continue;
    }
    seen_at[slot] = number;
    if (!PlainFileName(words[1])) {
      p.refused[slot] = true;
      notes->push_back(std::string(slots[slot].name) + ": the file name " + Printable(words[1]) +
                       " is not a plain file name in the folder (letters, digits, '_', '.', '-'); stand-in");
      continue;
    }
    p.file[slot] = words[1];
  }
  for (size_t i = 0; i < kSlotCount; ++i) {
    if (!seen_at[i]) notes->push_back(std::string(slots[i].name) + ": no manifest line; stand-in");
  }
  return p;
}

// The slot's file, checked against the compiled-in size and SHA-1; null with *why.
std::shared_ptr<const afs::Source> OpenChecked(const std::filesystem::path& folder, const SlotDef& d,
                                               const std::string& file, std::optional<CheckedFile>* checked,
                                               std::string* why) {
  const std::filesystem::path path = folder / PathFromUtf8(file);
  // Before the open: a file that takes this one's place while it is checked has another time than the one kept here.
  std::error_code ec, open_ec;
  const std::filesystem::file_time_type time = std::filesystem::last_write_time(path, ec);
  std::shared_ptr<afs::FileSource> source = afs::FileSource::Open(path);
  if (!source) {
    *why = file + " is missing or in use";
    return nullptr;
  }
  if (source->size() != d.size) {
    *why = file + " is " + std::to_string(source->size()) + " bytes, not " + std::to_string(d.size);
    return nullptr;
  }
  // Not hashed again. The time is read once more, so it is the open file's and not that of one it replaced.
  if (!ec && *checked && (*checked)->name == file && (*checked)->time == time &&
      std::filesystem::last_write_time(path, open_ec) == time) {
    return source;
  }
  if (HashSource(*source) != d.sha1) {
    *why = file + " is not the approved file (SHA-1)";
    return nullptr;
  }
  if (!ec) *checked = CheckedFile{file, time};
  return source;
}

const SlotTable& Slots() { return kSlots; }

std::filesystem::path ColourFolder(const std::filesystem::path& user_data, std::string_view override_utf8) {
  std::filesystem::path folder = user_data / "colour_costumes";
  if (!override_utf8.empty()) {
    // A toml value that is not UTF-8 cannot name a folder: the default is read (the start-up line names it).
    try {
      folder = PathFromUtf8(override_utf8);
    } catch (...) {
    }
  }
  std::error_code ec;
  const std::filesystem::path absolute = std::filesystem::absolute(folder, ec);
  return ec ? folder : absolute;
}

InstallOutcome Decide(bool usable, bool build_ok, bool install_ok, bool retry_ok) {
  const bool first_ok = build_ok && install_ok;
  if (!usable) return first_ok ? InstallOutcome::kNotUsable : InstallOutcome::kFailed;
  if (first_ok) return InstallOutcome::kInstalled;
  return retry_ok ? InstallOutcome::kDropped : InstallOutcome::kFailed;
}

bool Installed(InstallOutcome outcome) { return outcome == InstallOutcome::kInstalled; }

std::string Status::Summary() const {
  if (slots.empty()) return "colour costumes: off";
  if (!usable) return "colour costumes: not installed (see the notes)";
  size_t stand_ins = 0;
  for (const LoadedSlot& l : slots) stand_ins += l.stand_in ? 1 : 0;
  return "colour costumes: " + std::to_string(slots.size()) + " slots, " + std::to_string(slots.size() - stand_ins) +
         " from files, " + std::to_string(stand_ins) + " stand-ins";
}

Status Load(const std::filesystem::path& folder, const std::filesystem::path& game_root, const GuestBytes& guest,
            const MakeReport* made) {
  return Load(Slots(), folder, game_root, guest, made);
}

Status Load(const SlotTable& slots, const std::filesystem::path& folder, const std::filesystem::path& game_root,
            const GuestBytes& guest, const MakeReport* made) {
  Status status;
  for (const SlotDef& d : slots) status.slots.push_back(LoadedSlot{&d, nullptr, true});

  // Every slot's entry must have a place to be overlaid: a record naming an entry that is not overlaid would load another
  // character's file, so one without a place installs nothing.
  for (const SlotDef& d : slots) {
    if (!costumes::FileLocation(guest, d.tpr_file)) {
      status.notes.push_back(std::string(d.name) + ": its file " + std::to_string(d.tpr_file) +
                             " has no place in the game's file table; no colour slot is installed");
      return status;  // usable stays false
    }
  }

  // The files: every slot whose file passes is served from it; the others keep stand_in = true.
  std::error_code ec;
  std::string text;
  if (!std::filesystem::is_directory(folder, ec)) {
    status.notes.push_back("the colour folder " + Printable(Utf8(folder)) + " is missing; every slot shows its stand-in");
  } else if (!ReadSmallFile(folder / "manifest.txt", kManifestLimit, &text)) {
    status.notes.push_back("manifest.txt in " + Printable(Utf8(folder)) + " is missing, unreadable or over " +
                           std::to_string(kManifestLimit) + " bytes; every slot shows its stand-in");
  } else {
    const Parsed parsed = ParseManifest(slots, std::move(text), &status.notes);
    for (size_t i = 0; i < kSlotCount; ++i) {
      if (parsed.file[i].empty()) continue;
      std::string why;
      std::optional<CheckedFile> checked;
      if (made) checked = made->checked[i];
      std::shared_ptr<const afs::Source> source = OpenChecked(folder, slots[i], parsed.file[i], &checked, &why);
      if (!source) {
        status.notes.push_back(std::string(slots[i].name) + ": " + why + "; stand-in");
        continue;
      }
      status.slots[i].tpr = std::move(source);
      status.slots[i].stand_in = false;
    }
  }

  // The stand-ins, from the game folder's archives (each opened once). A slot whose stand-in cannot be served shows the
  // file of another one of its character; with none that is good and short enough, nothing is installed.
  struct GameArchive {
    std::shared_ptr<afs::FileSource> source;
    std::optional<afs::Toc> toc;
    std::string why;
  };
  std::map<std::string, GameArchive> archives;
  for (LoadedSlot& l : status.slots) {
    if (!l.stand_in) continue;
    const SlotDef& d = *l.def;
    const std::optional<costumes::FileLoc> loc = costumes::FileLocation(guest, d.stand_in_file);
    std::string why;
    if (!loc) {
      why = "file " + std::to_string(d.stand_in_file) + " has no place in the game's file table";
    } else {
      auto it = archives.find(loc->archive);
      if (it == archives.end()) {
        GameArchive a;
        a.source = afs::FileSource::Open(game_root / loc->archive);
        if (!a.source) {
          a.why = "cannot open it in the game folder";
        } else {
          a.toc = afs::ReadToc(*a.source, &a.why);
        }
        it = archives.emplace(loc->archive, std::move(a)).first;
      }
      const GameArchive& a = it->second;
      if (!a.toc) {
        why = std::string(loc->archive) + ": " + a.why;
      } else if (loc->entry >= a.toc->count) {
        why = std::string(loc->archive) + " has " + std::to_string(a.toc->count) + " entries, no entry " +
              std::to_string(loc->entry);
      } else if (a.toc->sizes[loc->entry] > d.size) {
        // The slot's record has the size of its file: a longer stand-in would be loaded cut off (ruling G13).
        why = "its stand-in is " + std::to_string(a.toc->sizes[loc->entry]) + " bytes, more than " + std::to_string(d.size);
      } else {
        l.tpr = Filled(
            std::make_shared<EntrySource>(a.source, a.toc->offsets[loc->entry], a.toc->sizes[loc->entry]), d.size);
      }
    }
    if (!why.empty()) {
      const std::string note = std::string(d.name) + ": its stand-in (file " + std::to_string(d.stand_in_file) +
                               ") cannot be read: " + why;
      // The first in table order that has its own checked file. `l` stays a stand-in, so it lends that file to no other.
      const auto lender = std::find_if(status.slots.begin(), status.slots.end(), [&](const LoadedSlot& o) {
        return !o.stand_in && o.def->character == d.character && o.tpr->size() <= d.size;
      });
      if (lender == status.slots.end()) {
        status.notes.push_back(note + "; no colour slot is installed");
        status.usable = false;
        return status;
      }
      l.tpr = Filled(lender->tpr, d.size);
      status.notes.push_back(note + "; it shows " + lender->def->name);
    }
  }
  status.usable = true;
  return status;
}

std::map<std::string, std::vector<afs::Replacement>> Replacements(const Status& s, const GuestBytes& guest) {
  std::map<std::string, std::vector<afs::Replacement>> out;
  if (!s.usable) return out;
  for (const LoadedSlot& l : s.slots) {
    const std::optional<costumes::FileLoc> loc = costumes::FileLocation(guest, l.def->tpr_file);
    if (!loc) return {};
    std::vector<afs::Replacement>& list = out[loc->archive];
    const bool taken = std::any_of(list.begin(), list.end(), [&](const afs::Replacement& r) { return r.entry == loc->entry; });
    if (!taken) list.push_back({loc->entry, l.tpr});
  }
  return out;
}

std::vector<costumes::Extra> TableExtras(const Status& s) {
  std::vector<costumes::Extra> out;
  if (!s.usable) return out;
  for (const LoadedSlot& l : s.slots) {
    const SlotDef& d = *l.def;
    out.push_back(costumes::Extra{d.character, d.tpr_file, d.cat_file, d.replaces, std::string("colour ") + d.name});
  }
  return out;
}

std::map<std::string, std::map<uint32_t, std::string>> EntryLabels(const Status& s, const GuestBytes& guest) {
  std::map<std::string, std::map<uint32_t, std::string>> out;
  if (!s.usable) return out;
  for (const LoadedSlot& l : s.slots) {
    if (const std::optional<costumes::FileLoc> loc = costumes::FileLocation(guest, l.def->tpr_file)) {
      out[loc->archive].emplace(loc->entry, std::string("colour ") + l.def->name);  // emplace: a shared entry keeps its first
    }
  }
  return out;
}

namespace {

// A slot as a library costume (ruling C90): the form Task 6 pinned for a colour slot (character, head 0, the body tpr's
// compiled-in name, size and SHA-1, no other file), so its identity is the approved file's whatever bytes serve it.
library::Costume SlotCostume(const SlotDef& d) {
  library::Costume c;
  c.character = d.character;
  c.head = 0;
  c.label = std::string("colour ") + d.name;
  c.body_tpr = library::File{std::string(d.name) + ".tpr", d.size, d.sha1};
  c.identity = library::Identity(c);
  return c;
}

}  // namespace

std::vector<library::Entry> LibraryEntries(const Status& s) {
  std::vector<library::Entry> out;
  if (!s.usable) return out;
  for (const LoadedSlot& l : s.slots) {
    library::Entry e;
    e.costume = SlotCostume(*l.def);
    e.held = true;  // its file or its stand-in serves it (C90)
    e.replaces = l.def->replaces;
    e.retail_cat = l.def->cat_file;
    out.push_back(std::move(e));
  }
  return out;
}

std::vector<library::Checked> Held(const Status& s) {
  std::vector<library::Checked> out;
  if (!s.usable) return out;
  for (const LoadedSlot& l : s.slots) {
    library::Checked c;
    c.costume = SlotCostume(*l.def);
    c.body_tpr = l.tpr;
    out.push_back(std::move(c));
  }
  return out;
}

InstallOutcome LobbyOutcome(size_t slots_given, size_t slots_listed, bool library_installed) {
  if (slots_given == 0) return InstallOutcome::kNotUsable;
  return library_installed && slots_listed > 0 ? InstallOutcome::kInstalled : InstallOutcome::kDropped;
}

std::vector<size_t> AppliedRows(const std::vector<costumes::Extra>& rows, const std::vector<costumes::Applied>& applied) {
  std::vector<size_t> out;
  out.reserve(applied.size());
  std::map<uint8_t, size_t> next;  // per character: the first row after her last match
  for (const costumes::Applied& a : applied) {
    size_t i = next[a.character];
    // By key (DOA2U Task 4, ruling Q4.8): a row's KeyOf ("<source>/<label>", a colour slot's label) against the Applied's
    // key, or its label when it carries none.
    const std::string& key = a.key.empty() ? a.label : a.key;
    while (i < rows.size() && !(rows[i].character == a.character && costumes::KeyOf(rows[i]) == key)) ++i;
    if (i < rows.size()) next[a.character] = i + 1;
    out.push_back(i);
  }
  return out;
}

AlphaRow AlphaVanilla() { return {{0.9f, 1.0f, 1.0f, 0.4f}, {0.1f, 0.4f, 0.3f, 10.0f}}; }

std::optional<AlphaRow> AlphaRowFor(Slot slot) {
  // Task 2's ledger: the launchers' DOA4_ALPHA_PATCH values (RefractColor 0x8357EE30, outline tint 0x82F6A330); blue's
  // outline is the launcher's (0.04, 0.07, 0.4, 10), not the parent design's first row.
  switch (slot) {
    case Slot::kAlphaRed:
      return AlphaRow{{1.4f, 0.1f, 0.35f, 0.4f}, {0.4f, 0.03f, 0.1f, 10.0f}};
    case Slot::kAlphaBlue:
      return AlphaRow{{0.26f, 0.43f, 2.55f, 0.4f}, {0.04f, 0.07f, 0.4f, 10.0f}};
    case Slot::kAlphaLilac:
      return AlphaRow{{1.0f, 0.6f, 2.4f, 0.4f}, {0.11f, 0.065f, 0.4f, 10.0f}};
    case Slot::kAlphaLightBlue:
      return AlphaRow{{0.55f, 1.25f, 2.35f, 0.4f}, {0.14f, 0.30f, 0.48f, 10.0f}};
    case Slot::kAlphaFallenAngel:
      return AlphaRow{{0.18f, 0.03f, 0.32f, 0.4f}, {0.32f, 0.16f, 0.55f, 10.0f}};
    // The Christmas costumes, as the user settled them in the try-out. The tree lights change colour: this is the first.
    case Slot::kAlphaSanta:
      return AlphaRow{{1.10f, 0.16f, 0.18f, 0.4f}, {0.80f, 0.78f, 0.80f, 10.0f}};
    case Slot::kAlphaCandyCane:
      return AlphaRow{{2.05f, 1.75f, 1.80f, 0.4f}, {0.95f, 0.05f, 0.09f, 10.0f}};
    case Slot::kAlphaEvergreen:
      return AlphaRow{{0.15f, 0.82f, 0.28f, 0.4f}, {0.90f, 0.50f, 0.05f, 10.0f}};
    case Slot::kAlphaSnowQueen:
      return AlphaRow{{1.10f, 1.75f, 2.45f, 0.4f}, {0.42f, 0.58f, 0.78f, 10.0f}};
    case Slot::kAlphaTreeLights:
      return AlphaRow{{1.15f, 0.15f, 0.17f, 0.4f}, {0.90f, 0.12f, 0.12f, 10.0f}};
    case Slot::kAlphaRudolph:
      return AlphaRow{{0.50f, 0.29f, 0.14f, 0.4f}, {0.95f, 0.64f, 0.30f, 10.0f}};
    default:
      return std::nullopt;
  }
}

const char* LightSlotFor(Slot slot) {
  switch (slot) {
    case Slot::kAlphaRed:
    case Slot::kAlphaSanta:
    case Slot::kAlphaCandyCane:
      return "alpha_red";
    case Slot::kAlphaBlue:
      return "alpha_blue";
    case Slot::kAlphaLilac:
      return "alpha_lilac";
    case Slot::kAlphaLightBlue:
    case Slot::kAlphaSnowQueen:
      return "alpha_light_blue";
    case Slot::kAlphaFallenAngel:
      return "alpha_fallen_angel";
    default:
      return nullptr;
  }
}

}  // namespace doa4::colour_costumes
