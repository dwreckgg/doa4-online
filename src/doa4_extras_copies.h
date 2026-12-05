// Extras copies (extras-copies plan, Task 8): the start-up builder. When the player has switched on Helena's opera
// dress or Kokoro's kimonos, the game calls Build once at start-up: it reads the three retail costumes out of the
// player's chrtwo.afs (through a callback), checks each file's SHA-1 against retail, runs the slim core
// (suitconv::slim::SlimCopies, slim mode, the costume as its own reference) to give it reflection and shadow copies,
// checks the size limits and returns the replacements for the archive overlay. A costume that cannot be built keeps its
// stand-in (the retail files) and one log line says why; the other costumes go on.
//
// Pure apart from ReadEntryFrom (Win32 file reads through afs::FileSource) and the SHA-1 (Windows CNG through
// gamefiles::Sha1), so the host test (tests/host/extras_copies_host_test.cpp) builds it.

#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "doa4_afs_overlay.h"
#include "doa4_colour_costumes.h"

namespace doa4::extras_copies {

struct Costume {
  const char* tweak_cvar;  // the box that selects it: "doa4_helena_opera", "doa4_kokoro_kimonos" or "doa4_christie_costume"
  const char* label;       // "hel03 (extras copy)": the first-read line's label (Task 9)
  const char* name;        // "hel03": the core's name argument, and the file names hel03.tpr / hel03.cat
  uint32_t tpr_entry, cat_entry;  // entries of `archive`
  const char* tpr_sha1;    // the retail files' SHA-1, lower-case hex
  const char* cat_sha1;
  uint32_t tpr_limit, cat_limit;  // a built file larger than its limit is refused (limit = size builds)
  bool chrthree = false;           // issue #24: the entries are chrthree.afs's (Christie's cri05), else chrtwo.afs's
};

// The game's table: hel03 16/17, hak03 46/47, hak08 56/57 (chrtwo.afs), in that order (SHA-1s and sizes from G0's
// g0_sha1.txt), then (issue #24) Christie's cutscene costume cri05, chrthree.afs 64/65.
std::span<const Costume> Costumes();

struct Built {
  std::vector<afs::Replacement> chrtwo;  // two per built chrtwo.afs costume (tpr entry, then cat entry), in table order
  std::vector<afs::Replacement> chrthree;  // the same for the chrthree.afs costumes (issue #24: Christie's)
  std::string sha1;                      // SHA-1 over tpr_1 cat_1 tpr_2 cat_2 ... of the INSTALLED costumes (chrtwo in
                                         // order, then chrthree in order), 40 lower-case hex; "" exactly when Empty()
  unsigned boxes_at_start = 0;           // bit 0 opera_on, bit 1 kimonos_on, bit 2 christie_on: the inputs
  bool Empty() const { return chrtwo.empty() && chrthree.empty(); }
  size_t Copies() const { return (chrtwo.size() + chrthree.size()) / 2; }  // built costumes installed
  std::vector<std::string> log;          // one line per selected costume (built or kept, with the reason), one per
                                         // table row with an unknown box, then "extras copies: <k> built of <n>
                                         // selected in <ms> ms" ("... selected (the copies could not be hashed;
                                         // none installed) in <ms> ms" when the hash failed: then Empty())
  unsigned selected = 0;  // costumes whose box was on (a table row with an unknown box is never counted): the closing
                          // line's <n>
  unsigned built = 0;     // costumes whose copies are in chrtwo or chrthree (== Copies()): the closing line's <k>,
                          // after the unhashed reset
};

// Reads entry `entry` of one archive (chrtwo.afs, or chrthree.afs for its reader) into *out: exactly the entry's
// TOC-size bytes. False when the archive or the entry cannot be read. Build also treats a throw as false, and puts a
// std::exception's text in the costume's line ("could not read <archive> entry N: <text>", <archive> being the
// costume's: chrtwo.afs or chrthree.afs).
using ReadEntry = std::function<bool(uint32_t entry, std::vector<uint8_t>* out)>;

// The SHA-1 of the installed replacements (a test seam): 40 lower-case hex chars, or anything else for "could not hash".
// It is given chrtwo then chrthree as one list.
using Hasher = std::function<std::string(const std::vector<afs::Replacement>& installed)>;

// Never throws. With neither box on, read_entry is never called. sha1 is computed at the end from chrtwo as installed
// (`hash`, empty = gamefiles::Sha1 over each replacement's bytes read back). Whatever the input and whatever fails
// (an allocation, the hash): sha1.empty() == chrtwo.empty(), sha1 is 40 hex chars when not empty, and the closing
// line's built count == built == chrtwo.size() / 2, and built <= selected (ledger X99: a match process refuses when
// built < selected, MustRefuseNotBuilt). When copies were built but their hash is not 40 hex chars (after one retry
// of a throw), nothing is installed: chrtwo is cleared and the closing line says so; the costumes' "built" lines stay.
// The boxes at start-up.
struct Boxes {
  bool opera = false, kimonos = false, christie = false;
};
// read_chrtwo reads chrtwo.afs, read_chrthree chrthree.afs (issue #24); each is called only for a selected costume of
// its archive. Every statement above about chrtwo holds for chrtwo and chrthree together (built == Copies()).
Built Build(const Boxes& boxes, const ReadEntry& read_chrtwo, const ReadEntry& read_chrthree,
            std::span<const Costume> table = Costumes(), const Hasher& hash = {});
// Before issue #24: chrtwo.afs only, Christie's box off.
inline Built Build(bool opera_on, bool kimonos_on, const ReadEntry& read_entry, std::span<const Costume> table = Costumes(),
                   const Hasher& hash = {}) {
  return Build(Boxes{opera_on, kimonos_on, false}, read_entry, ReadEntry{}, table, hash);
}

// A ReadEntry over an AFS archive: afs::ReadToc, then a read of exactly sizes[entry] bytes at offsets[entry]. The TOC
// is read on the first call (and only once). False for every call when the source is null, and for an entry past the
// count; when the TOC is refused, every call throws std::runtime_error with ReadToc's reason.
//
// Threads: the returned ReadEntry (from either function) is for ONE thread (its first-call state is not locked), and
// it keeps the archive open for as long as it lives (or any copy of it). Task 9 destroys it right after Build.
ReadEntry ReadEntryFromSource(std::shared_ptr<const afs::Source> archive);
// The same over a file. The file is opened on the first call, not here, so a Build with both boxes off never opens it.
// `open` is the opener (a test seam); empty = afs::FileSource::Open (read-only).
using Opener = std::function<std::shared_ptr<const afs::Source>(const std::filesystem::path&)>;
ReadEntry ReadEntryFrom(const std::filesystem::path& archive, Opener open = {});

// ---- The archive overlay's install order (Task 9; plan Amendment 2, "Retry order as a pure function") ----
// One overlay attempt: which optional entries were in its build (the swimsuits are in every attempt).
struct Attempt {
  bool extras = false;   // the copies' chrtwo.afs entries
  bool colours = false;  // the colour costumes' avt.afs entries
  bool operator==(const Attempt&) const = default;
};
struct InstallPlan {
  std::vector<Attempt> attempts;  // in the order made
  colour_costumes::InstallOutcome outcome = colour_costumes::InstallOutcome::kNotUsable;  // what the app acts on
};
// The order SetUpSuits' InstallSuitsAndColours follows (dead_or_alive_4_app.h; the app's wiring is checked by runs only):
// attempt X = {extras, colours} first, only when extras are present. If X builds and installs, that is the outcome
// colour_costumes::Decide(colours_usable, true, true, _) gives, and nothing else is tried. Otherwise the extras are
// dropped and the block of before Task 9 runs unchanged: only when suits are present or colours are usable, {colours}
// (or {} when colours are not usable); after a failure with colours, {} again when suits are present (with no suits
// that retry counts as done, "nothing else to install"); its outcome is Decide's. Neither block runs: kNotUsable. So an
// extras failure never yields kFailed on its own (Decide never sees it). results[i] is whether attempt i built and
// installed; an attempt past the end of `results` counts as failed.
InstallPlan InstallOrder(bool extras_present, bool colours_usable, bool suits_present, const std::vector<bool>& results);

// ---- The refusals (Task 9 fix wave 1 and Task 11 fix wave; the user's decisions, ledger X84 and X99) ----
// A match process (online, record, replay: colour_costumes::ProcessKind::kMatch) refuses at start in two cases; a lobby
// process never does (it keeps the stand-ins). (1) Copies were built (Built::chrtwo not empty) but not installed
// (attempt X failed, or the install never ran): its meta carries the copies' extras_copies key, written before the
// install, so it would claim files it does not draw. (2) A selected costume's copies were not built (Built::built <
// Built::selected: a read error, a retail SHA-1 mismatch, a size limit, an allocation, the hash failing twice): it draws
// the stand-in where another PC that built draws the copy, and two live PCs compare no meta. A replay compares the key
// with the recording's through MetaMismatch. (1) = match && built && !installed.
bool MustRefuseExtras(bool match_process, bool built, bool installed);
// (2) = match && built < selected.
bool MustRefuseNotBuilt(bool match_process, unsigned selected, unsigned built);
// Its one line: "extras copies: <selected - built> of <selected> selected costumes not built (see the
// [doa4][EXTRAS] lines); untick the extra-costume boxes (online: on the host) or check the game files, then restart"
// (decimal numbers). Precondition: built <= selected (Built's invariant; the callers ask only when MustRefuseNotBuilt
// holds, so built < selected).
std::string ExtrasNotBuiltMessage(unsigned selected, unsigned built);
// The refusal's one line: "extras copies: built but not installed (<error>); check the game files and the swimsuit
// import, then restart" (the colour refusal's closing words for a failed install, doa4_colour_make.cpp RefusalMessage).
// An empty error reads "the overlay install failed".
std::string ExtrasRefusalMessage(std::string_view error);

// ---- The Extras tab's restart note and "Restart now" button (Task 10; design section 3) ----
// Whether the tab shows "Restart now" under the note: a box is on now whose copies this run did not build because the
// box was off at start. at_start_bits = MenuHost::extras_copies_at_start (Built::boxes_at_start: bit 0 Helena's opera
// dress, bit 1 Kokoro's kimonos), negative (-1) while unknown: then false. Otherwise true exactly when
// (opera_now && bit 0 clear) || (kimonos_now && bit 1 clear) || (christie_now && bit 2 clear) (issue #24: Christie's
// costume gets copies too); higher bits are ignored. The other tweaks are not inputs. "At start" is the boxes the builder was ASKED for, not the copies installed: a box on
// at start whose copies failed on this PC would fail again after a restart (ledger X89).
bool ShowRestartButton(int at_start_bits, bool opera_now, bool kimonos_now, bool christie_now = false);
// The grey note under the extra-costume boxes, always shown: two lines, as the tab's other TextDisabled notes are
// split (each at most 68 characters, the longest kAntiAliasingNote line, so it does not widen the menu). Joined with
// one space they are the plan's Interfaces text.
inline constexpr std::array<const char*, 2> kRestartNote = {
    "Restart the game after switching on an extra costume (opera dress,",
    "kimonos, Christie), or its reflections and shadows will not show."};
inline constexpr const char* kRestartButton = "Restart now##extrascopies";

}  // namespace doa4::extras_copies
