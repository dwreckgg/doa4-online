// Making the missing colour costume files at a lobby start. See doa4_colour_make.h.

#include "doa4_colour_make.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <exception>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <system_error>
#include <thread>
#include <utility>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#include "doa4_colour_costumes_internal.h"
#include "doa4_colourgen.h"
#include "doa4_gamefiles.h"
#include "doa4_utf8.h"

namespace doa4::colour_costumes {

static_assert(std::size(colourgen::kSources) == kSlotCount, "one source row for each colour slot");

namespace {

namespace fs = std::filesystem;

constexpr uint64_t kSpaceMargin = 65536;         // free bytes kept beyond the files of one call
constexpr std::chrono::hours kLeftoverAge{1};    // a temporary file older than this was left by a run that ended

enum class SlotState : uint8_t { kUndecided, kGood, kMade, kNotMade };

struct Work {
  std::array<SlotState, kSlotCount> state{};  // kUndecided until the slot's outcome is known
  std::array<std::string, kSlotCount> cause;  // of kNotMade
  std::array<std::optional<CheckedFile>, kSlotCount> checked;  // MakeReport::checked
  std::vector<std::string> other;             // notes that are not a slot's (the sweep, the folder, the manifest)
};

void NotMade(Work& w, size_t slot, std::string cause) {
  w.state[slot] = SlotState::kNotMade;
  w.cause[slot] = std::move(cause);
}

std::string SlotFile(const SlotDef& d) { return std::string(d.name) + ".tpr"; }

std::string Sha1Of(const std::vector<uint8_t>& bytes) {
  static const uint8_t kNone = 0;
  return gamefiles::Sha1Hex(bytes.empty() ? &kNone : bytes.data(), bytes.size());
}

// Whether `file` in the folder is the slot's good file; `checked` as in OpenChecked. The file is closed again before this
// returns.
bool Passes(const fs::path& folder, const SlotDef& d, const std::string& file, std::optional<CheckedFile>* checked) {
  std::string why;
  return OpenChecked(folder, d, file, checked, &why) != nullptr;
}

// The manifest's usable lines. No line for any slot when there is no manifest, when it is over the size limit, or when
// it cannot be read; *unreadable (may be null) tells the last case apart: manifest.txt is there, within the limit, and
// could not be opened or read (another program holds it, for example).
Parsed ReadManifest(const SlotTable& slots, const fs::path& folder, bool* unreadable) {
  if (unreadable) *unreadable = false;
  Parsed none{std::vector<std::string>(kSlotCount), std::vector<bool>(kSlotCount, false)};
  const fs::path path = folder / "manifest.txt";
  std::error_code ec;
  const fs::file_status status = fs::status(path, ec);
  if (status.type() == fs::file_type::not_found) return none;
  const uint64_t size = ec ? 0 : fs::file_size(path, ec);
  if (!ec && size > kManifestLimit) return none;
  std::string text;
  bool read = false;
  if (!ec) {
    std::ifstream in(path, std::ios::binary);
    if (in) {
      text.assign(size_t(size), '\0');
      read = size == 0 || bool(in.read(text.data(), std::streamsize(size)));
    }
  }
  if (!read) {
    if (unreadable) *unreadable = true;
    return none;
  }
  std::vector<std::string> ignored;
  return ParseManifest(slots, std::move(text), &ignored);
}

// The caller's tag with everything but digits and '-' dropped, so a temporary file's name cannot leave the folder.
std::string PlainTag(const std::string& tag) {
  std::string out;
  for (char c : tag) {
    if ((c >= '0' && c <= '9') || c == '-') out += c;
  }
  return out.empty() ? std::string("0") : out;
}

// Writes the bytes as `tmp` (flushed and closed), then renames it onto `target`. False with the system's text in
// *error, the temporary removed; *rename_refused: the bytes were written and only the rename failed.
bool WriteThenRename(const fs::path& tmp, const fs::path& target, const void* data, size_t size, std::string* error,
                     bool* rename_refused) {
  *rename_refused = false;
  std::error_code ec;
  bool written = false;
  {
    errno = 0;
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (out) {
      out.write(static_cast<const char*>(data), std::streamsize(size));
      out.flush();
      written = bool(out);
      out.close();
      written = written && !out.fail();
    }
    if (!written) *error = errno ? std::generic_category().message(errno) : std::string("the file could not be written");
  }
  if (written) {
    fs::rename(tmp, target, ec);
    if (!ec) return true;
    *error = ec.message();
    *rename_refused = true;
  }
  fs::remove(tmp, ec);
  return false;
}

// "<slot>.tpr.<anything>.tmp" for one of the slots, or "manifest.txt.<anything>.tmp": the names this module's own
// temporary files have.
bool SweepForm(const SlotTable& slots, const std::string& name) {
  static const std::string kEnd = ".tmp";
  const auto has = [&name](const std::string& start) {
    return name.size() >= start.size() + kEnd.size() && name.compare(0, start.size(), start) == 0 &&
           name.compare(name.size() - kEnd.size(), kEnd.size(), kEnd) == 0;
  };
  if (has("manifest.txt.")) return true;
  for (const SlotDef& d : slots) {
    if (has(std::string(d.name) + ".tpr.")) return true;
  }
  return false;
}

// Deletes the temporary files an ended run left: files of a sweep form written more than an hour ago. No other name
// is deleted, whatever its age; one that cannot be deleted stays for a later run.
void Sweep(const SlotTable& slots, const fs::path& folder, std::vector<std::string>* notes) {
  std::error_code ec;
  const fs::file_time_type now = fs::file_time_type::clock::now();
  std::vector<fs::path> old;
  for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
    std::string name;
    try {
      name = Utf8(it->path().filename());
    } catch (...) {
      continue;  // a name that is not text is not one of ours
    }
    if (!SweepForm(slots, name)) continue;
    std::error_code file_ec;
    if (!it->is_regular_file(file_ec) || file_ec) continue;
    const fs::file_time_type written = fs::last_write_time(it->path(), file_ec);
    if (file_ec) continue;
    if (now - written > kLeftoverAge) old.push_back(it->path());
  }
  if (ec) notes->push_back("sweep: " + ec.message());
  for (const fs::path& p : old) fs::remove(p, ec);
}

// One slot to make: its sources (checked; metal is null for a slot with one source), then the generator's result or the
// cause it gave.
struct Job {
  size_t slot = 0;
  std::shared_ptr<const std::vector<uint8_t>> source, metal;
  std::optional<std::vector<uint8_t>> made;
  std::string cause;
};

// The sources of one call: each archive opened once, each distinct source file read once and shared.
class Sources {
 public:
  Sources(const fs::path& game_root, const GuestBytes& guest) : game_root_(game_root), guest_(guest) {}

  // The source file's bytes when it is there with `size` bytes; *missing or *differs otherwise.
  std::shared_ptr<const std::vector<uint8_t>> Get(uint16_t file, uint64_t size, const char* sha1, bool* missing,
                                                  bool* differs) {
    *missing = *differs = false;
    auto it = files_.find(file);
    if (it == files_.end()) it = files_.emplace(file, Find(file)).first;
    File& f = it->second;
    if (!f.archive) {
      *missing = true;
      return nullptr;
    }
    if (f.size != size) {
      *differs = true;
      return nullptr;
    }
    if (!f.bytes) {
      auto bytes = std::make_shared<std::vector<uint8_t>>(size_t(f.size));
      if (!f.archive->Read(f.offset, bytes->data(), bytes->size())) {
        f.archive = nullptr;
        *missing = true;
        return nullptr;
      }
      f.sha1 = Sha1Of(*bytes);
      f.bytes = std::move(bytes);
    }
    if (sha1 == nullptr || f.sha1 != sha1) {
      *differs = true;
      return nullptr;
    }
    return f.bytes;
  }

 private:
  struct GameArchive {
    std::shared_ptr<afs::FileSource> source;
    std::optional<afs::Toc> toc;
  };
  struct File {
    std::shared_ptr<afs::FileSource> archive;  // null: not found, cannot open, no such entry
    uint64_t offset = 0, size = 0;
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    std::string sha1;
  };
  File Find(uint16_t file) {
    const std::optional<costumes::FileLoc> loc = costumes::FileLocation(guest_, file);
    if (!loc) return {};
    auto it = archives_.find(loc->archive);
    if (it == archives_.end()) {
      GameArchive a;
      a.source = afs::FileSource::Open(game_root_ / loc->archive);
      std::string why;
      if (a.source) a.toc = afs::ReadToc(*a.source, &why);
      it = archives_.emplace(loc->archive, std::move(a)).first;
    }
    const GameArchive& a = it->second;
    if (!a.toc || loc->entry >= a.toc->count) return {};
    return File{a.source, a.toc->offsets[loc->entry], a.toc->sizes[loc->entry], nullptr, {}};
  }

  const fs::path& game_root_;
  const GuestBytes& guest_;
  std::map<std::string, GameArchive> archives_;
  std::map<uint16_t, File> files_;
};

void Body(const SlotTable& slots, const std::array<MakeDef, kSlotCount>& defs, const fs::path& folder,
          const fs::path& game_root, const GuestBytes& guest, const MakeOptions& opt, Work& w) {
  // Which slots are good, and which of those the manifest names. A slot is good when its usable line names a file that
  // passes, or when <slot>.tpr passes whatever its line says (then only the manifest is owed). A manifest that cannot
  // be read counts as no line here. Every file opened for this is closed again here.
  const Parsed first = ReadManifest(slots, folder, nullptr);
  size_t to_make = 0, unnamed = 0;
  for (size_t i = 0; i < kSlotCount; ++i) {
    const std::string own = SlotFile(slots[i]);
    const bool line = !first.file[i].empty();
    const bool by_line = line && Passes(folder, slots[i], first.file[i], &w.checked[i]);
    const bool good = by_line || ((!line || first.file[i] != own) && Passes(folder, slots[i], own, &w.checked[i]));
    if (good) w.state[i] = SlotState::kGood;
    to_make += good ? 0 : 1;
    unnamed += by_line ? 0 : 1;
  }
  if (to_make == 0 && unnamed == 0) return;  // every slot good and named: nothing is touched

  // The folder, then the temporary files an ended run left.
  {
    std::error_code ec, is_ec;
    fs::create_directories(folder, ec);
    if (!fs::is_directory(folder, is_ec)) {
      const std::string text = ec ? ec.message() : is_ec ? is_ec.message() : std::string("it is not a folder");
      for (size_t i = 0; i < kSlotCount; ++i) {
        if (w.state[i] != SlotState::kGood) NotMade(w, i, "cannot write: " + text);
      }
      w.other.push_back("folder: cannot create: " + text);
      return;
    }
  }
  Sweep(slots, folder, &w.other);

  // A notification: what it throws becomes a note and the making goes on.
  if (to_make > 0 && opt.on_start) {
    try {
      opt.on_start(to_make);
    } catch (const std::exception& e) {
      w.other.push_back(std::string("on_start: ") + e.what());
    } catch (...) {
      w.other.push_back("on_start: unknown exception");
    }
  }

  // On this thread, in table order: the space check, then the sources and their checks.
  std::vector<Job> jobs;
  if (to_make > 0) {
    const bool check_space = bool(opt.free_bytes);
    const uint64_t free_space = check_space ? opt.free_bytes(folder) : 0;  // read once a call
    uint64_t reserved = 0;  // the sizes of this call's earlier slots that passed their space check
    Sources sources(game_root, guest);
    for (size_t i = 0; i < kSlotCount; ++i) {
      if (w.state[i] == SlotState::kGood) continue;
      if (check_space && free_space < reserved + slots[i].size + kSpaceMargin) {
        NotMade(w, i, "no space");
        continue;
      }
      reserved += slots[i].size;
      bool missing = false, differs = false;
      const MakeDef& def = defs[i];
      std::shared_ptr<const std::vector<uint8_t>> source =
          sources.Get(def.source_file, def.source_size, def.source_sha1, &missing, &differs);
      std::shared_ptr<const std::vector<uint8_t>> metal;
      if (source && def.metal_sha1) metal = sources.Get(def.metal_file, def.metal_size, def.metal_sha1, &missing, &differs);
      if (missing || differs) {  // never passed to the generator
        // The metal is looked for only when the body is good.
        const std::string file = source ? std::to_string(def.metal_file) + " (metal)" : std::to_string(def.source_file);
        NotMade(w, i, "source " + file + (missing ? " missing" : " differs"));
        continue;
      }
      jobs.push_back(Job{i, std::move(source), std::move(metal), std::nullopt, {}});
    }
  }

  // The generator, on up to opt.threads workers (this thread is one of them). Nothing else runs on the others.
  if (!jobs.empty()) {
    const auto run = [&slots, &opt](Job& job) {
      try {
        std::string why;
        std::span<const uint8_t> metal;
        if (job.metal) metal = *job.metal;
        std::optional<std::vector<uint8_t>> made = opt.generate(slots[job.slot].name, *job.source, metal, &why);
        if (made) {
          job.made = std::move(made);
        } else {
          job.cause = "generator: " + why;
        }
      } catch (const std::exception& e) {
        job.cause = std::string("generator: ") + e.what();
      } catch (...) {
        job.cause = "generator: unknown exception";
      }
      job.source.reset();  // the last slot made from a file frees it
      job.metal.reset();
    };
    std::atomic<size_t> next{0};
    const auto worker = [&jobs, &next, &run] {
      for (size_t j; (j = next.fetch_add(1)) < jobs.size();) {
        try {
          run(jobs[j]);
        } catch (...) {  // what run's own handlers throw (no memory for a cause): the job is left without a result
        }
      }
    };
    struct Joined {
      std::vector<std::thread> threads;
      ~Joined() {
        for (std::thread& t : threads) t.join();
      }
    } joined;
    const size_t workers = std::min<size_t>(opt.threads, jobs.size());
    for (size_t t = 1; t < workers; ++t) {
      try {
        joined.threads.emplace_back(worker);
      } catch (...) {
        break;  // no more threads: the ones there are make the rest
      }
    }
    worker();
  }

  // Back on this thread, in table order: each result's size and SHA-1, then the write.
  const std::string tag = PlainTag(opt.temp_tag);
  for (Job& job : jobs) {
    const size_t i = job.slot;
    const SlotDef& d = slots[i];
    if (!job.made) {
      NotMade(w, i, job.cause.empty() ? std::string("generator: unknown exception") : job.cause);
      continue;
    }
    if (job.made->size() != d.size) {
      NotMade(w, i, "made file fails its check");
      continue;
    }
    if (Sha1Of(*job.made) != d.sha1) {
      NotMade(w, i, "made file fails its check");
      continue;
    }
    std::string error;
    bool rename_refused = false;
    const fs::path target = folder / PathFromUtf8(SlotFile(d));
    const fs::path tmp = folder / PathFromUtf8(SlotFile(d) + "." + tag + ".tmp");
    if (WriteThenRename(tmp, target, job.made->data(), job.made->size(), &error, &rename_refused)) {
      w.state[i] = SlotState::kMade;
    } else if (rename_refused && Passes(folder, d, SlotFile(d), &w.checked[i])) {
      w.state[i] = SlotState::kGood;  // another process made it meanwhile
    } else {
      NotMade(w, i, "cannot write: " + error);
    }
    job.made.reset();
  }

  // The manifest, read again just before it is replaced: one line per slot whose file is good on disk now. A usable
  // line that names a good file is kept (another process may have written it); any other slot's line names <slot>.tpr.
  // A manifest that is there and cannot be read now is NOT replaced: one built from "no lines" would drop every line
  // that names a good file under another name. A slot that counts as good or made and has no file that passes at this
  // moment gets no line, and a note.
  try {
    bool unreadable = false;
    const Parsed now = ReadManifest(slots, folder, &unreadable);
    const Parsed& lines = now;
    if (unreadable) {
      w.other.push_back(std::string(kManifestUnreadableNote));
      return;
    }
    std::string text = "# colour costume files, one \"<slot> <file>\" line each; the game makes a missing file again\n";
    std::vector<std::string> not_listed;
    for (size_t i = 0; i < kSlotCount; ++i) {
      const std::string own = SlotFile(slots[i]);
      std::string file;
      if (!lines.file[i].empty() && Passes(folder, slots[i], lines.file[i], &w.checked[i])) {
        file = lines.file[i];
      } else if (lines.file[i] != own && Passes(folder, slots[i], own, &w.checked[i])) {
        file = own;
      }
      if (!file.empty()) {
        text += std::string(slots[i].name) + " " + file + "\n";
      } else if (w.state[i] == SlotState::kGood || w.state[i] == SlotState::kMade) {
        not_listed.push_back(std::string("manifest: ") + slots[i].name + " not listed");
      }
    }
    for (std::string& note : not_listed) w.other.push_back(std::move(note));
    std::string error;
    bool rename_refused = false;
    if (!WriteThenRename(folder / PathFromUtf8("manifest.txt." + tag + ".tmp"), folder / "manifest.txt", text.data(),
                         text.size(), &error, &rename_refused)) {
      w.other.push_back("manifest: cannot write: " + error);
    }
  } catch (const std::exception& e) {
    w.other.push_back(std::string("manifest: cannot write: ") + e.what());
  } catch (...) {
    w.other.push_back("manifest: cannot write: unknown exception");
  }
}

}  // namespace

ProcessKind KindOf(bool session, std::string_view np_mode) {
  return (!session && np_mode.empty()) ? ProcessKind::kLobby : ProcessKind::kMatch;
}

// DOA2U fix 4 plan P8 (Task 6b) + DOA ONLINE custom costumes (Task 7).
bool LobbyCostumeRoute(ProcessKind kind, bool session, std::string_view np_mode, bool test_np, bool rpo_online) {
  return kind == ProcessKind::kLobby ||
         ((test_np || rpo_online) && !session && (np_mode == "record" || np_mode == "replay"));
}

bool ShouldMake(ProcessKind kind, bool launch_refused, bool folder_overridden) {
  return kind == ProcessKind::kLobby && !launch_refused && !folder_overridden;
}

bool RowsOn(ProcessKind kind, bool vanilla) { return !(kind == ProcessKind::kLobby && vanilla); }

TableRowsChoice ChooseTableRows(ProcessKind kind, bool vanilla, InstallOutcome outcome, bool test_unequal) {
  const bool rows_on = RowsOn(kind, vanilla);
  return {Installed(outcome) && rows_on && !test_unequal, rows_on};
}

bool MustRefuse(ProcessKind kind, InstallOutcome outcome) { return kind == ProcessKind::kMatch && !Installed(outcome); }

std::string RefusalMessage(InstallOutcome outcome, bool colours_usable, const std::vector<std::string>& load_notes,
                           std::string_view error, std::string_view retry_error, bool test_unusable) {
  // An install that failed without a text still has a cause to name.
  const std::string first = error.empty() ? std::string("the overlay install failed") : std::string(error);
  // Why the colour slots are not usable: Load's LAST note (it returns right after the note that says so; the notes
  // before it say why a stand-in was needed).
  const std::string not_usable = load_notes.empty() ? std::string("the colour slots were not loaded") : load_notes.back();
  std::string cause;
  if (test_unusable) {
    cause = "test switch DOA4_COLOURS_TEST_UNUSABLE";
  } else {
    switch (outcome) {
      case InstallOutcome::kInstalled:
        break;  // never asked for: nothing was refused
      case InstallOutcome::kNotUsable:
        cause = not_usable;
        break;
      case InstallOutcome::kDropped:
        cause = first;
        break;
      case InstallOutcome::kFailed:
        if (!colours_usable) {  // no second try was made: the colour cause, then what failed
          cause = not_usable;
          cause += " / ";
          cause += first;
        } else {
          cause = first;
          if (!retry_error.empty()) {
            cause += " / ";
            cause += retry_error;
          }
        }
        break;
    }
  }
  // What repairs it. Slots that are not usable come from the game file their stand-ins are read from. A build or an
  // install that failed (kDropped, kFailed) can come from a swimsuit archive too, so that remedy names no one file.
  const bool install_failed =
      !test_unusable && (outcome == InstallOutcome::kDropped || outcome == InstallOutcome::kFailed);
  std::string message = "colour costumes: this PC cannot build the 0.3.8 costume tables: ";
  message += cause;
  message += install_failed ? "; check the game files and the swimsuit import, then restart"
                            : "; check the game files (chrthree.afs) and restart";
  return message;
}

uint64_t FreeBytesFrom(const std::filesystem::space_info& info, const std::error_code& ec) {
  if (ec || info.available == static_cast<std::uintmax_t>(-1)) return UINT64_MAX;
  return info.available;
}

bool IsPassingNote(std::string_view note) { return note == kManifestUnreadableNote; }

const std::array<MakeDef, kSlotCount>& MakeDefs() {
  static const std::array<MakeDef, kSlotCount> kDefs = [] {
    std::array<MakeDef, kSlotCount> defs{};
    for (size_t i = 0; i < kSlotCount; ++i) {
      const colourgen::SourceDef& s = colourgen::kSources[i];
      defs[i] = MakeDef{s.slot, s.file, s.size, s.sha1, s.metal_file, s.metal_size, s.metal_sha1};
    }
    return defs;
  }();
  return kDefs;
}

MakeReport MakeMissing(const SlotTable& slots, const std::array<MakeDef, kSlotCount>& defs,
                       const std::filesystem::path& folder, const std::filesystem::path& game_root,
                       const GuestBytes& guest, const MakeOptions& opt) {
  const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
  MakeReport report;
  Work w;
  // Nothing escapes: whatever is thrown outside a slot's own work ends the call with the report so far.
  try {
    Body(slots, defs, folder, game_root, guest, opt, w);
  } catch (const std::exception& e) {
    try {
      w.other.push_back(std::string("stopped: ") + e.what());
    } catch (...) {
    }
  } catch (...) {
    try {
      w.other.push_back("stopped: unknown exception");
    } catch (...) {
    }
  }
  for (size_t i = 0; i < kSlotCount; ++i) {
    if (w.state[i] == SlotState::kGood) {
      ++report.good;
    } else if (w.state[i] == SlotState::kMade) {
      ++report.made;
    } else {
      ++report.not_made;
    }
  }
  report.checked = std::move(w.checked);
  try {
    // One note per slot not made, in the table's order whatever the workers' order was; then the others. Text from
    // outside the program (system text, the generator's reason, an exception's) goes through Printable.
    for (size_t i = 0; i < kSlotCount; ++i) {
      if (w.state[i] == SlotState::kGood || w.state[i] == SlotState::kMade) continue;
      const std::string cause = w.cause[i].empty() ? std::string("not attempted: the call stopped first") : w.cause[i];
      report.notes.push_back(Printable(std::string(slots[i].name) + ": " + cause));
    }
    for (const std::string& note : w.other) report.notes.push_back(Printable(note));
  } catch (...) {
  }
  report.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  return report;
}

std::string MakeTempTag() {
  static std::atomic<long long> last{0};
  long long ticks = static_cast<long long>(std::chrono::steady_clock::now().time_since_epoch().count());
  long long seen = last.load();
  do {
    if (ticks <= seen) ticks = seen + 1;  // two calls inside one clock tick still differ
  } while (!last.compare_exchange_weak(seen, ticks));
#if defined(_WIN32)
  const long long pid = _getpid();
#else
  const long long pid = getpid();
#endif
  return std::to_string(pid) + "-" + std::to_string(ticks);
}

}  // namespace doa4::colour_costumes
