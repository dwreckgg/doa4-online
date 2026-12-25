// doa4_suits_hooks.h
// Guards for the swimsuit costumes (spec section 6), two test switches and (real online) the 24th select cell's switch.

#pragma once

#include <cstdint>
#include <functional>

#include "doa4_costumes.h"
#include "doa4_guest.h"
#include "doa4_select_window.h"
#include "doa4_suits_labels.h"

namespace doa4::suits {

// The load-request guard's state: the record counts it compares against and the empty-slot marks.
// Called from OnPostSetup before any guest code runs (first with the image's counts, again with
// the final state after the suits are added). The state is copied into non-atomic storage, which
// is safe only because no guest code runs yet: do not call this at run time.
void InstallGuards(const costumes::GuardState& state);

// How many costume records the INSTALLED guard state marks as empty slots (the sum over all
// characters), read back from the state the hook uses: the start-up log line reports this, so a
// state that was never installed shows as 0.
uint32_t InstalledEmptySlots();
// The installed guard state (null before InstallGuards runs), for read-only consumers such as CPU random costume picking.
const costumes::GuardState* InstalledGuardState();

// How many shell-pass ("fur") draws were skipped because the costume's .cat had no type-6 block.
uint64_t FurPassesSkipped();

// The costume-select labels past COS. 10 (doa4_suits_labels.h): the guest address of the extended
// sheet-6 sprite table that labels::ExtendTable installed (records 197..203 = COS. 11..17). Non-zero,
// the costume list drawer sub_82528190 runs inside a labels::ListingScope and the resolver hook
// rewrites ids 133..139 to 197..203; 0, the default, leaves both untouched. Called from OnPostSetup
// before any guest code runs. `records`: how many records the table has (204 in a match process, 254 in a lobby).
void InstallLabelTable(uint32_t table, uint32_t records);
// The installed table (0 = none), read back for the start-up log.
uint32_t InstalledLabelTable();

// The costume list as a 13-row window (costume limit plan Task 13, ruling C112; doa4_select_window.h): from this call
// on, the hook on sub_82528190 draws every list with our copy of the drawer (doa4_select_drawer.cpp) instead of the
// original. Called from SetUpLabels before any guest code runs (with `random_slot = true` in offline/DOA ONLINE
// lobbies and `random_slot = false` in Direct-IP match/record/replay runs). `ink`: the digit cells' ink extents when
// they were composed and installed, else null.
void InstallSelectWindow(const labels::DigitInk* ink, bool random_slot = true);
// True when the 13-row select window is installed with the per-character RANDOM row enabled (and !np::Online()).
bool SelectWindowRandomSlot();
// What a row of the window is made of, from the installed state and the sheet-6 pointer word `pointer_word` (as the
// drawer reads it): the button + digits with the lobby table still named by the word and the digit ink, the blank cell
// with that table but no ink, the game's own label ids otherwise.
select_window::Mode WindowMode(uint32_t pointer_word);

// Which girls have suits in the tables (costumes::CountSuits of Apply's result), for the select screen's count copy.
// Called from OnPostSetup before any guest code runs; all zero, the default, leaves the copy as the game fills it.
void InstallSuitCounts(const costumes::SuitCounts& counts);
// The installed counts, read back from the hook's state for the start-up log.
costumes::SuitCounts InstalledSuitCounts();

// The costume library's test switch DOA4_LIBRARY_TEST_FORCE (costume limit plan Task 10, D8): per charId the model that
// every load request for her loads instead of the one asked (her first held library costume's model), 255 = none. The
// load-request hook sub_823FE870 rewrites the request's model (r5) before the guard decides, so the guard still checks
// the forced model. Called once, in a lobby process only, from OnPostSetup before any guest code runs; never called, no
// request is changed.
void InstallLibraryForce(const std::array<uint8_t, costumes::kCharCount>& models);

// The byte that makes the 24th select cell reachable (0 in the image, 1 with Alpha-152 applied at load or in an
// Alpha-152 online room).
inline constexpr uint32_t kSelectSwitch = 0x821B52A7;
// Unlock parity plan Task 2 (real online) + dynamic Alpha-152 rooms: how the select hooks and room-alpha callback
// write that byte (a read-only page of the image). Installed unconditionally at boot with the offline Alpha-152
// baseline (`offline_alpha152`) so SyncSelectSwitch restores the offline setting when leaving a room.
void InstallSelectSwitchWriter(std::function<bool(uint8_t)> writer, bool offline_alpha152 = true);
// Writes `value` (0 or 1) to kSelectSwitch through the installed writer; returns false if no writer is installed.
bool WriteSelectSwitch(uint8_t value);

// DOA ONLINE custom costumes (Task 5): registers doa4::doa2u_select's remote-peer Dims provider using the live guest
// memory reader so shared select (Tag, Winner Stays, etc.) runs DOA2U second lists for remote peers even when the local
// PC has zero local DOA2U outfits installed. Called once at startup after SetUpExtras().
void InstallRpoRemoteDimsProvider(const GuestBytes& guest);

}  // namespace doa4::suits
