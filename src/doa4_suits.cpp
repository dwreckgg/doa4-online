// The import loader. See doa4_suits.h.

#include "doa4_suits.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <fstream>
#include <mutex>
#include <optional>
#include <thread>

#include "doa4_costumes.h"
#include "doa4_gamefiles.h"
#include "doa4_suits_extra.h"
#include "doa4_suits_picks.h"
#include "doa4_utf8.h"

namespace doa4::suits {

bool ReadSmallFile(const std::filesystem::path& path, uint64_t limit, std::string* out) {
  std::error_code ec;
  const uint64_t size = std::filesystem::file_size(path, ec);
  // file_size returns (uintmax_t)-1 when it fails, so the size test alone refuses that too; `ec`
  // says so outright (a redundant pair: dropping either leaves every check green).
  if (ec || size > limit) return false;
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  out->assign(size_t(size), '\0');
  return bool(in.read(out->data(), std::streamsize(size)));
}

std::string HashSource(const afs::Source& source) {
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

std::shared_ptr<const afs::Source> OpenChecked(const std::filesystem::path& folder, const SuitFile& f,
                                               std::string* why, const SuitPack* pack) {
  std::shared_ptr<const afs::Source> source = pack ? pack->Find(f.name) : nullptr;
  if (!source) source = afs::FileSource::Open(folder / PathFromUtf8(f.name));
  if (!source) {
    *why = f.name + " is missing or in use";
    return nullptr;
  }
  if (source->size() != f.size) {
    *why = f.name + " is " + std::to_string(source->size()) + " bytes, the manifest says " +
           std::to_string(f.size);
    return nullptr;
  }
  if (HashSource(*source) != f.sha1) {
    *why = f.name + " does not match its checksum";
    return nullptr;
  }
  return source;
}

void RunAll(size_t n, const std::function<void(size_t)>& fn, int workers) {
  if (workers <= 0) workers = std::clamp(int(std::thread::hardware_concurrency()) - 1, 1, 8);
  std::atomic<size_t> next{0};
  std::atomic<bool> stop{false};
  std::mutex mu;
  std::exception_ptr first;
  const auto work = [&] {
    while (!stop) {
      const size_t i = next++;
      if (i >= n) return;
      try {
        fn(i);
      } catch (...) {
        const std::lock_guard<std::mutex> lock(mu);
        if (!first) first = std::current_exception();
        stop = true;
      }
    }
  };
  const size_t helpers = std::min(size_t(workers), n) - (n ? 1 : 0);
  std::vector<std::thread> threads;
  threads.reserve(helpers);
  try {
    for (size_t t = 0; t < helpers; ++t) threads.emplace_back(work);
  } catch (...) {  // no more threads (or no memory for one): the ones there are, and this one, do it all
  }
  work();
  for (std::thread& t : threads) t.join();
  if (first) std::rethrow_exception(first);
}

std::vector<CheckedFile> OpenCheckedAll(const std::filesystem::path& folder, const std::vector<SuitFile>& files,
                                        const SuitPack* pack) {
  std::vector<CheckedFile> out(files.size());
  RunAll(files.size(), [&](size_t i) { out[i].source = OpenChecked(folder, files[i], &out[i].why, pack); });
  return out;
}

Slot ClassifySlot(const afs::Source& archive, const afs::Toc& toc, uint32_t entry) {
  if (toc.sizes[entry] != kPlaceholderSize) return Slot::kWrongSize;
  uint8_t bytes[kPlaceholderSize];
  if (!archive.Read(toc.offsets[entry], bytes, sizeof bytes)) return Slot::kHoldsData;
  for (uint8_t b : bytes) {
    if (b != kPlaceholderByte) return Slot::kHoldsData;
  }
  return Slot::kEmpty;
}

namespace {

Slot ClassifyOverlaySlot(const afs::Overlay& overlay, uint32_t entry) {
  if (overlay.entry_size(entry) != kPlaceholderSize) return Slot::kWrongSize;
  uint8_t bytes[kPlaceholderSize];
  if (!overlay.Read(overlay.entry_offset(entry), bytes, sizeof bytes)) return Slot::kHoldsData;
  for (uint8_t b : bytes) {
    if (b != kPlaceholderByte) return Slot::kHoldsData;
  }
  return Slot::kEmpty;
}

}  // namespace

std::string ImportStatus::Summary() const {
  if (!folder) return "DOAX2 swimsuits: none imported";
  if (!problem.empty()) return "DOAX2 swimsuits: none loaded (" + problem + ")";
  std::string text = "DOAX2 swimsuits: " + std::to_string(suits.size()) + " loaded";
  if (!skipped.empty()) text += ", " + std::to_string(skipped.size()) + " skipped";
  return text;
}

void ImportStatus::Fail(const std::string& why) {
  problem = why;
  suits.clear();
}

ImportStatus LoadImport(const std::filesystem::path& folder, const std::filesystem::path& game_root,
                        const GuestBytes& guest, bool suit_split_override) {
  ImportStatus status;
  status.path = folder;
  std::error_code ec;
  if (!std::filesystem::is_directory(folder, ec)) return status;
  status.folder = true;
  std::string text;
  if (!ReadSmallFile(folder / "manifest.txt", kManifestLimit, &text)) {
    status.problem = "manifest.txt is missing or unreadable";
    return status;
  }
  const ParseResult parsed = ParseManifest(text);
  if (!parsed.manifest) {
    status.problem = "manifest.txt: " + parsed.error;
    return status;
  }
  const std::string canonical = FormatManifest(*parsed.manifest);
  status.fingerprint = gamefiles::Sha1Hex(canonical.data(), canonical.size());
  status.converter = parsed.manifest->converter;  // here, not after the suit checks: a manifest whose suits all fail still reports it

  // The shared storage of an import that has one (doa4_suit_pack.h); an older import's files are loose.
  std::string pack_problem;
  const std::shared_ptr<const SuitPack> pack = SuitPack::Open(folder, &pack_problem);
  if (!pack_problem.empty()) {
    status.problem = pack_problem;
    return status;
  }

  // Each game archive is opened once for the whole import: its TOC, and the open file the slot
  // contents are read through. Released when LoadImport returns.
  struct GameArchive {
    std::shared_ptr<afs::FileSource> source;
    std::optional<afs::Toc> toc;
  };
  std::map<std::string, GameArchive> archives;
  auto archive_of = [&](const std::string& name) -> const GameArchive* {
    auto it = archives.find(name);
    if (it == archives.end()) {
      GameArchive archive;
      archive.source = afs::FileSource::Open(game_root / name);
      if (archive.source) archive.toc = afs::ReadToc(*archive.source, nullptr);
      it = archives.emplace(name, std::move(archive)).first;
    }
    return it->second.toc ? &it->second : nullptr;
  };

  // The tables and the slots first, suit by suit; then the files of the suits that passed, all at once.
  const std::vector<Suit>& all = parsed.manifest->suits;
  std::vector<std::string> reasons;  // one for each suit, empty: passed so far
  std::vector<SuitFile> files;       // tpr, cat of each suit that passed, in order
  for (const Suit& s : all) {
    std::string why = costumes::CheckSuit(guest, s, suit_split_override);
    // An extra suit's files are no entries of the game's archives: no slot to check.
    const bool extra_suit = extra::IsExtraPair(s.body_tpr, s.body_cat);
    for (uint32_t file : {uint32_t(s.body_tpr), uint32_t(s.body_cat)}) {
      if (!why.empty() || extra_suit) break;
      // CheckSuit has just refused any suit whose body files are neither an extra pair nor in a character
      // archive, so `loc` is set here (it asks FileLocation about these same two numbers).
      const std::optional<costumes::FileLoc> loc = costumes::FileLocation(guest, file);
      const GameArchive* archive = archive_of(loc->archive);
      if (!archive) {
        why = std::string(loc->archive) + " is missing or not an AFS archive";
      } else if (loc->entry >= archive->toc->count) {
        why = "file " + std::to_string(file) + " is entry " + std::to_string(loc->entry) + " of " +
              loc->archive + ", which has " + std::to_string(archive->toc->count);
      } else {
        const std::string not_empty = "file " + std::to_string(file) + " (entry " +
                                      std::to_string(loc->entry) + " of " + loc->archive +
                                      ") is not an empty costume slot (";
        switch (ClassifySlot(*archive->source, *archive->toc, loc->entry)) {
          case Slot::kEmpty:
            break;
          case Slot::kWrongSize:
            why = not_empty + std::to_string(archive->toc->sizes[loc->entry]) + " bytes)";
            break;
          case Slot::kHoldsData:
            why = not_empty + "it holds data)";
            break;
        }
      }
    }
    if (why.empty()) {
      files.push_back(s.tpr);
      files.push_back(s.cat);
    }
    reasons.push_back(std::move(why));
  }
  std::vector<CheckedFile> opened = OpenCheckedAll(folder, files, pack.get());
  size_t at = 0;
  for (size_t i = 0; i < all.size(); ++i) {
    std::string why = std::move(reasons[i]);
    LoadedSuit loaded{all[i], nullptr, nullptr};
    if (why.empty()) {
      CheckedFile &tpr = opened[at], &cat = opened[at + 1];
      at += 2;
      why = !tpr.why.empty() ? tpr.why : cat.why;  // the tpr's reason first
      loaded.tpr = std::move(tpr.source);
      loaded.cat = std::move(cat.source);
    }
    if (!why.empty()) {
      status.skipped.push_back(all[i].Label() + ": " + why);
      continue;
    }
    status.suits.push_back(std::move(loaded));
  }
  return status;
}

std::map<std::string, std::shared_ptr<const afs::Overlay>> BuildOverlays(
    const ImportStatus& status, const std::filesystem::path& game_root, const GuestBytes& guest,
    std::string* error, const std::map<std::string, std::vector<afs::Replacement>>& extra, bool extra_block) {
  std::map<std::string, std::vector<afs::Replacement>> by_archive;
  std::map<std::string, std::map<uint32_t, std::string>> suit_entries;  // what names each suit entry, for a collision
  std::vector<afs::Appended> block(extra_block ? extra::kFiles : 0);  // the extra block's entries, by file number
  for (const LoadedSuit& l : status.suits) {
    if (l.suit.body_tpr >= extra::kFirst || l.suit.body_cat >= extra::kFirst) {  // never looked up in a file table
      if (!extra::IsExtraPair(l.suit.body_tpr, l.suit.body_cat)) {
        *error = l.suit.Label() + ": its files are not character archive files";
        return {};
      }
      if (!extra_block) {
        *error = l.suit.Label() + ": an extra swimsuit needs the extra block";
        return {};
      }
      // no collision check of its own: ParseManifest refuses a body file used twice (doa4_suits_manifest.cpp), so no two
      // loaded suits write one slot here (final review C M9)
      block[l.suit.body_tpr - extra::kFirst].data = l.tpr;
      block[l.suit.body_cat - extra::kFirst].data = l.cat;
      continue;
    }
    const auto tpr = costumes::FileLocation(guest, l.suit.body_tpr);
    const auto cat = costumes::FileLocation(guest, l.suit.body_cat);
    if (!tpr || !cat) {
      *error = l.suit.Label() + ": its files are not character archive files";
      return {};
    }
    by_archive[tpr->archive].push_back({tpr->entry, l.tpr});
    by_archive[cat->archive].push_back({cat->entry, l.cat});
    suit_entries[tpr->archive].emplace(tpr->entry, l.suit.Label() + " (tpr)");
    suit_entries[cat->archive].emplace(cat->entry, l.suit.Label() + " (cat)");
  }
  // The extra entries: no empty-slot check (real files), but never an entry a suit names.
  for (const auto& [name, replacements] : extra) {
    const auto suits_here = suit_entries.find(name);
    for (const afs::Replacement& r : replacements) {
      if (suits_here == suit_entries.end()) break;
      const auto named = suits_here->second.find(r.entry);
      if (named != suits_here->second.end()) {
        *error = name + " entry " + std::to_string(r.entry) + " is both the swimsuit " + named->second +
                 " and another start-up replacement";
        return {};
      }
    }
  }
  // Which replacements of an archive are suits' (rechecked below) and which are extra (not): the suits' come first.
  std::map<std::string, size_t> suit_count;
  for (const auto& [name, replacements] : by_archive) suit_count[name] = replacements.size();
  for (const auto& [name, replacements] : extra) {
    if (replacements.empty()) continue;
    std::vector<afs::Replacement>& list = by_archive[name];
    list.insert(list.end(), replacements.begin(), replacements.end());
  }
  if (extra_block) by_archive[extra::kArchive];  // an overlay even when nothing in it is replaced
  std::map<std::string, std::shared_ptr<const afs::Overlay>> out;
  for (auto& [name, replacements] : by_archive) {
    std::shared_ptr<afs::FileSource> original = afs::FileSource::Open(game_root / name);
    if (!original) {
      *error = "cannot open " + name + " in the game folder";
      return {};
    }
    // LoadImport read this archive in an earlier open; this is the open the overlay will serve
    // from (and nobody can write to it now), so what is about to be replaced is checked again.
    std::string why;
    const std::optional<afs::Toc> toc = afs::ReadToc(*original, &why);
    if (!toc) {
      *error = name + ": " + why;
      return {};
    }
    std::vector<afs::Appended> appended;
    if (extra_block && name == extra::kArchive) {
      if (toc->count != extra::kRetailEntries) {
        *error = name + " has " + std::to_string(toc->count) + " entries, the extra swimsuits need " +
                 std::to_string(extra::kRetailEntries);
        return {};
      }
      appended = std::move(block);
    }
    const size_t suits_here = suit_count.count(name) ? suit_count.at(name) : 0;
    for (size_t i = 0; i < suits_here; ++i) {
      const afs::Replacement& r = replacements[i];
      if (r.entry >= toc->count || ClassifySlot(*original, *toc, r.entry) != Slot::kEmpty) {
        *error = name + " changed since the import was checked (entry " + std::to_string(r.entry) + ")";
        return {};
      }
    }
    std::shared_ptr<const afs::Overlay> overlay =
        afs::Overlay::Build(original, std::move(replacements), std::move(appended), &why);
    if (!overlay) {
      *error = name + ": " + why;
      return {};
    }
    out.emplace(name, std::move(overlay));
  }
  return out;
}

std::map<std::string, std::map<uint32_t, std::string>> EntryLabels(const ImportStatus& status,
                                                                   const GuestBytes& guest) {
  std::map<std::string, std::map<uint32_t, std::string>> out;
  for (const LoadedSuit& l : status.suits) {
    if (const auto t = costumes::FileLocation(guest, l.suit.body_tpr)) {
      out[t->archive][t->entry] = l.suit.Label() + " (tpr)";
    }
    if (const auto c = costumes::FileLocation(guest, l.suit.body_cat)) {
      out[c->archive][c->entry] = l.suit.Label() + " (cat)";
    }
  }
  return out;
}

std::vector<Suit> SuitsOf(const ImportStatus& status) {
  std::vector<Suit> out;
  for (const LoadedSuit& l : status.suits) out.push_back(l.suit);
  return out;
}

std::string ImportChecksum(const ImportStatus& status) {
  std::vector<std::string> lines;
  for (const LoadedSuit& l : status.suits) {
    if (IsPick(l.suit)) lines.push_back(FormatSuitLine(l.suit));
  }
  if (lines.empty()) return {};
  std::sort(lines.begin(), lines.end());
  std::string text;
  for (const std::string& line : lines) text += line;
  return gamefiles::Sha1Hex(text.data(), text.size());
}

std::vector<LoadedSuit> SessionFiles(const ImportStatus& status) {
  std::vector<LoadedSuit> out;
  for (const LoadedSuit& l : status.suits) {
    if (IsPick(l.suit)) out.push_back(l);
  }
  return out;
}

size_t ExtraSuitsHeld(const ImportStatus& status) {
  size_t held = 0;
  for (const LoadedSuit& l : status.suits) {
    if (extra::IsExtraPair(l.suit.body_tpr, l.suit.body_cat)) ++held;
  }
  return held;
}

bool AnyExtraSuit(const ImportStatus& status) { return ExtraSuitsHeld(status) > 0; }

std::string MarkEmptySlots(costumes::GuardState* state, const GuestBytes& guest,
                           const std::filesystem::path& game_root,
                           const std::map<std::string, std::shared_ptr<const afs::Overlay>>& overlays) {
  state->empty_slot = {};
  // Each archive the models need is looked up once: an active overlay is classified directly via its
  // 64-bit entry table (bypassing the 32-bit TOC, which wraps past 4 GiB); otherwise the game
  // folder's archive is opened once and its TOC read once. A failure is remembered too, so the note
  // names an unreadable archive once and not once per model.
  struct View {
    const afs::Overlay* overlay = nullptr;
    std::shared_ptr<afs::FileSource> own;
    std::optional<afs::Toc> toc;
    bool ready() const { return overlay != nullptr || toc.has_value(); }
  };
  std::map<std::string, View> views;
  std::vector<std::string> notes;
  const auto view_of = [&](const char* archive) -> const View* {
    auto it = views.find(archive);
    if (it == views.end()) {
      View v;
      std::string why;
      const auto overlay = overlays.find(archive);
      if (overlay != overlays.end() && overlay->second) {
        v.overlay = overlay->second.get();
      } else {
        v.own = afs::FileSource::Open(game_root / archive);
        if (!v.own) {
          why = "cannot be opened in the game folder";
        } else {
          v.toc = afs::ReadToc(*v.own, &why);
        }
        if (!v.toc) notes.push_back(std::string(archive) + ": " + why);
      }
      it = views.emplace(archive, std::move(v)).first;
    }
    return it->second.ready() ? &it->second : nullptr;
  };
  for (uint32_t c = 0; c < costumes::kCharCount; ++c) {
    const uint32_t count = std::min<uint32_t>(state->records[c], 256);
    // The CURRENT record block: after costumes::Apply it is her appended copy on the heap.
    const uint32_t records = guest.ReadBe32(costumes::kModelTable + 8 * c + 4);
    if (count == 0 || records == 0) continue;
    for (uint32_t m = 0; m < count; ++m) {
      const uint32_t r = records + 8 * m;
      const uint32_t files[2] = {uint32_t(guest.Read(r)) << 8 | guest.Read(r + 1),
                                 uint32_t(guest.Read(r + 2)) << 8 | guest.Read(r + 3)};
      for (const uint32_t file : files) {
        const std::optional<costumes::FileLoc> loc = costumes::FileLocation(guest, file);
        if (!loc) continue;
        const View* view = view_of(loc->archive);
        if (!view) continue;
        Slot slot;
        if (view->overlay) {
          if (loc->entry >= view->overlay->entry_count()) continue;
          slot = ClassifyOverlaySlot(*view->overlay, loc->entry);
        } else {
          if (loc->entry >= view->toc->count) continue;
          slot = ClassifySlot(*view->own, *view->toc, loc->entry);
        }
        if (slot == Slot::kEmpty) {
          state->empty_slot[c].insert(m);
          break;
        }
      }
    }
  }
  std::string out;
  for (const std::string& note : notes) out += (out.empty() ? "" : "; ") + note;
  return out;
}

}  // namespace doa4::suits
