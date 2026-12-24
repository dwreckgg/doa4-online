// The colour costumes, in every process of the build (lobby, online session, record, replay; which process makes the
// files, puts the rows in its tables or must refuse to run is decided in doa4_colour_make.h): the compiled-in slots of
// Alpha-152 (red takes over COS. 2's list entry, the others are appended) and Spartan-458 (all appended), nine colours
// and ten Christmas costumes, each a body .tpr served in an avt.afs creature-placeholder entry in a match process; a
// lobby process lists them in the costume library instead (LibraryEntries, Held: appended chrone.afs entries, costume
// limit plan Task 11).
// This module is the one place that knows the slots: the slot table, loading their files from a private folder (a
// stand-in per slot that fails), the overlay replacements, the costume-table rows for costumes::Apply, the first-read
// labels and Alpha's colour rows. "Bytes for slot X, or a stand-in": the upstream step later swaps only the
// source of the bytes.
//
// The tables are FIXED: every slot is listed and gets a record whatever the folder holds. A slot whose file is missing or
// wrong is served its stand-in (Alpha: her retail entry 22, file 427; Spartan: the retail tpr of the slot it was built
// on), so it still loads. What a record holds never depends on whether a file could be made: two PCs build the same
// tables. The manifest names files only; each slot's size and SHA-1 are compiled in, so a hand-edited manifest cannot
// approve a wrong file. A stand-in is served as long as the slot's file: an entry that is shorter in the game's archive
// gets zeros after its own bytes; one that is longer counts as not readable, for it would be loaded cut off. A slot whose
// stand-in cannot be read shows the first slot of its character, in table order, whose own file is good and no longer than
// this one, with zeros after it in the same way (sound for Spartan too: her five bodies fit each of her five .cat files).
// Only when there is none, nothing is installed (`usable` false): a record naming an entry that is not overlaid would load
// another character's file.
//
// Manifest (manifest.txt in the folder): one line per slot, "<slot name> <file name>", the two separated by spaces or
// tabs. Lines end in LF or CR LF; a UTF-8 byte-order mark at the start is skipped; blank lines and lines starting with '#'
// are skipped. A slot with no line, or whose file name is not a plain name (suits::SafeFileName: letters, digits, '_', '.',
// '-', not starting with '.', at most 64 bytes; and no ".."), gets its stand-in (one note each). A slot whose tpr_file has
// no place in the game's file table installs nothing (usable false, one note). A
// line that is not two words, names an unknown slot, or repeats a slot is ignored (one note each; a repeat keeps the
// first line).

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "doa4_afs_overlay.h"
#include "doa4_costumes.h"
#include "doa4_guest.h"
#include "doa4_library.h"
#include "doa4_library_layout.h"

namespace doa4::colour_costumes {

enum class Slot : uint8_t {
  kAlphaRed,
  kAlphaBlue,
  kAlphaLilac,
  kSpartanH3Pink,
  kSpartanH3Orchid,
  kSpartanH2Orange,
  kSpartanH2Cyan,
  kAlphaLightBlue,
  kAlphaFallenAngel,
  kSpartanSanta,
  kSpartanTree,
  kSpartanSweater,
  kSpartanNutcracker,
  kAlphaSanta,
  kAlphaCandyCane,
  kAlphaEvergreen,
  kAlphaSnowQueen,
  kAlphaTreeLights,
  kAlphaRudolph,
};
inline constexpr size_t kSlotCount = 19;
inline constexpr uint64_t kManifestLimit = 64 * 1024;

struct SlotDef {
  Slot slot;
  const char* name;        // manifest key and file stem: "alpha_red", ..., "alpha_rudolph"
  uint8_t character;       // 16 (Alpha-152) or 18 (Spartan-458)
  int replaces;            // costume number (0-based) whose list entry it takes over, or -1 = appended
  uint16_t tpr_file;       // the global file number of its avt.afs entry (914 + entry)
  uint16_t cat_file;       // Alpha: 428; Spartan: the built-on slot's retail cat
  uint16_t stand_in_file;  // Alpha: 427 (her entry 22); Spartan: the built-on slot's retail tpr
  uint64_t size;           // the approved file's size
  const char* sha1;        // the approved file's SHA-1, lower-case hex
};
using SlotTable = std::array<SlotDef, kSlotCount>;

// In the order they were added; a row never moves and none is taken out. Each character's rows in this order are her
// costumes in the list: Alpha COS. 2 (red, replacing costume 1) to 12, Spartan COS. 8 to 15.
const SlotTable& Slots();

// The colour folder (plan D1): `override_utf8` (the toml's doa4_colour_costumes_dir) when it is not empty, else
// <user data>/colour_costumes; made absolute, so the start-up line names the folder that was really read.
std::filesystem::path ColourFolder(const std::filesystem::path& user_data, std::string_view override_utf8);

// What start-up does with the overlays (SetUpSuits, plan Task 5 step 3 and F10). The colour entries go into the same build
// as the swimsuits; if that build or its install fails while they are in it, they are dropped and the swimsuits are built
// and installed again without them.
enum class InstallOutcome : uint8_t {
  kInstalled,  // the colour entries are overlaid (with the swimsuits): their costume rows go to costumes::Apply
  kDropped,    // the try with them failed, the one without them worked: swimsuits as usual, no colour rows
  kNotUsable,  // no colour entries were in the build (not loaded, or not usable): swimsuits as usual, no colour rows
  kFailed,     // nothing was installed: the swimsuits fail as before (ImportStatus::Fail), no colour rows
};
// usable: the colour entries were in the first build (Status::usable). build_ok, install_ok: that build and its install
// (install_ok is read only when build_ok). retry_ok: the build and install without the colours (read only when usable and
// the first try failed; true when there was nothing left to install).
InstallOutcome Decide(bool usable, bool build_ok, bool install_ok, bool retry_ok);
// Whether the colour costume rows may go to costumes::Apply: only when their entries were installed.
bool Installed(InstallOutcome outcome);

struct LoadedSlot {
  const SlotDef* def = nullptr;
  std::shared_ptr<const afs::Source> tpr;  // the slot's file, or what stands in for it; null only when !usable
  bool stand_in = false;                   // not its own file: its stand-in entry, or another slot's file
};
struct Status {
  // Every slot has bytes, as many as its size: its own file, its stand-in, or a file lent by another slot of its character.
  // Then the slots may be installed.
  bool usable = false;
  std::vector<LoadedSlot> slots;   // the table's order (empty for a Status that was never loaded)
  std::vector<std::string> notes;  // one line per grain that degraded
  std::string Summary() const;
};

struct MakeReport;  // doa4_colour_make.h

// Reads `folder` (manifest.txt and the files it names) against Slots(); stand-ins are read from the game folder's
// archives, found through `guest`'s file table (costumes::FileLocation). Files stay open without write sharing.
// `made`: what MakeMissing returned just before for the same slots and folder; a file it checked (MakeReport::checked)
// whose name, size and write time are still the same is not hashed again. nullptr: every file is hashed.
Status Load(const std::filesystem::path& folder, const std::filesystem::path& game_root, const GuestBytes& guest,
            const MakeReport* made = nullptr);
// The same against another slot table (host tests: synthetic sizes and SHA-1s). LoadedSlot::def points into `slots`,
// which must outlive the Status.
Status Load(const SlotTable& slots, const std::filesystem::path& folder, const std::filesystem::path& game_root,
            const GuestBytes& guest, const MakeReport* made = nullptr);

// The overlay replacements, by archive name ("avt.afs"): one per distinct entry, holding the bytes of the first slot that
// names it. Empty unless s.usable.
std::map<std::string, std::vector<afs::Replacement>> Replacements(const Status& s, const GuestBytes& guest);
// The costume-table rows for costumes::Apply, in the table's order: {character, tpr_file, cat_file, replaces,
// "colour <name>"}. Empty unless s.usable.
std::vector<costumes::Extra> TableExtras(const Status& s);
// Per archive, per entry: "colour <name>" (a shared entry: its first slot's name). Empty unless s.usable.
std::map<std::string, std::map<uint32_t, std::string>> EntryLabels(const Status& s, const GuestBytes& guest);

// A LOBBY process (costume limit plan Task 11, design 5.2): the slots are built-in entries of the costume library
// (library::Order's `builtin`), served from appended chrone.afs entries; avt.afs is not replaced. A match process keeps
// Replacements, TableExtras and EntryLabels above (ruling C1).
// LibraryEntries: one Entry per slot, in the table's order; none unless s.usable. Every entry is held (ruling C90: a slot
// whose file is missing or wrong stays listed and serves its stand-in); replaces and retail_cat (= cat_file) from its
// SlotDef. Its costume: the slot's character, head 0, label "colour <name>", source empty, body_tpr {"<name>.tpr", size,
// sha1} from the SlotDef, no other file, and library::Identity of that (the compiled-in SHA-1, also for a slot served by
// its stand-in).
std::vector<library::Entry> LibraryEntries(const Status& s);
// The sources Layout::AppendedEntries reads: one Checked per entry of LibraryEntries(s) (the same costume, so the two pair
// by identity), body_tpr = LoadedSlot::tpr (the slot's file, or its stand-in), no other source. None unless s.usable.
std::vector<library::Checked> Held(const Status& s);
// The colour outcome of a lobby process (ruling C92): kNotUsable when no slot was given to Order (not usable, vanilla, or
// the test switch DOA4_COLOURS_TEST_UNEQUAL); kInstalled when the library is installed with at least one slot in its list;
// else kDropped (the slots went with the library). MustRefuse never refuses a lobby.
InstallOutcome LobbyOutcome(size_t slots_given, size_t slots_listed, bool library_installed);
// For each Applied of costumes::Apply over `rows`, the index of the row it came from (rows.size() when none). Apply goes
// through the characters in ascending order and through each one's rows in their order, leaving out the refused ones, so
// the match walks each character's rows from after her last match (labels may repeat).
std::vector<size_t> AppliedRows(const std::vector<costumes::Extra>& rows, const std::vector<costumes::Applied>& applied);

// Alpha's body RefractColor and outline tint per slot.
struct AlphaRow {
  float refract[4];
  float outline[4];
};
AlphaRow AlphaVanilla();                         // the game's own: (0.9, 1, 1, 0.4) / (0.1, 0.4, 0.3, 10)
std::optional<AlphaRow> AlphaRowFor(Slot slot);  // every Alpha slot; nullopt for Spartan's
// The slot whose teleport light (colourgen::AlphaRecipeFor) an Alpha slot uses: the five colours their own, Santa and
// Candy Cane alpha_red's, Snow Queen alpha_light_blue's. nullptr: the game's own light (the others, and Spartan's).
const char* LightSlotFor(Slot slot);

}  // namespace doa4::colour_costumes
