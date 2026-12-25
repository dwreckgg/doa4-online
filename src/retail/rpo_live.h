// Real online, milestone 1: the DOA ONLINE mode's start (plan Task 12; rulings R75-R78, PR-12a..i).
//
// Under DOA4_RP=online (rp_switch.h) the app calls rp::OnlineStart (rp_log.cpp) once from OnPostSetup right after
// SetUpSuits(), before any guest code; it calls AtPostSetup here when RunsAtPostSetup says so (kOnline, not a session
// process, rpo.log open). AtPostSetup:
// - first (Task 21, R256): when rpo_costume_gate.h RetailMaxCaptured() is false (the image's costume maxima were not
//   captured in OnPostLoadXexImage), kOffline with gate::kNoTablesText, before the identity is read: no client, no
//   carrier, Number() 0. Task 21 also: FinishCreate / FinishJoin returning 0 call gate::OnRoomEntered, and Report of a
//   delete, or of a non-host's leave, of the current sid calls gate::OnRoomLeft (rpo_costume_gate.h), and so does one of
//   the sid that turned the gate on after the current sid moved (Task 26 I1, P6-R32: a leave only when that sid was
//   joined, not hosted), as does
//   UndeliveredCreate for the success it undoes (fix round 1, R259: that success never put the game in a room).
// - loads or creates the identity file <user_data>/online/identity (rpo_identity.h). An error refuses the start
//   (kRefusedToStart): kUnreadable and kMalformed give "DOA ONLINE cannot start: the identity file <full path> cannot
//   be read. It was not changed.", kCannotCreate gives "DOA ONLINE cannot start: the identity file <full path> cannot
//   be created." (R75). The process then runs as the base build with the DOA ONLINE item blocked: LiftedFor is false
//   and every hook answers as the base build (Answers false), the lobby-code lobby works as in the base build
//   (BlocksLobby is false, release plan Task 3) and the Online tab shows the text.
// - starts the process's one rpo::Client (rpo_client.h) with ConfigFor(switch): the sign-in blocks for at most
//   ClientConfig::signin_wait_ms (4000), plus the resolve of a host NAME, which has no time limit (Task 10 deferred
//   minor 4; an IPv4 literal resolves at once). kOk: an online start (kOnline, empty text); the WELCOME's number is
//   written into the identity file when it differs from the file's (SaveIdentity; a failed save is logged, the start
//   stays online). kNoAnswer: kOffline with kNoAnswerText; kBadServer: kOffline with kBadServerText (review L4).
//   kRefused: kOffline with kRefusedPrefix + the
//   client's sanitised REFUSE text (whatever its code: the start follows SignIn::Result, never the code). A REFUSE
//   with code 3 (server full, too many new players) leaves the client retrying (rpo_client.h); on its WELCOME
//   (Client::room_now()) the number is saved into the identity file when it differs from the file's, and the tab
//   offers a restart (kRoomNowText, kRestartNowLabel; server limits Task 12, design 5.4b); the start, the hooks and
//   Report() stay offline. An empty host
//   (the built-in kServerHost: empty in the default build; the two-PC test build (DOA4_RPO_TEST_BUILD) and the
//   release build (DOA4_RPO_RELEASE) have the droplet's DNS name and key, rpo_config.h) is kNoAnswer with no
//   connection attempt (rpo_client.h).
// - logs one line through `log`: "start: online as <name> (player <number>)", "start: offline: <text>" or
//   "start: refused: <text>".
// - an online start only (Task 13, R91): starts the process's one room carrier (rpo_carrier.h) to the server's room
//   side at the TCP connection's address and port (Client::server_address, R89), from DOA4_RPO_UDP_PORT (default 7240),
//   with the sign-in's number and Client::udp_ticket(). A carrier that does not start logs its one line; the start
//   stays kOnline. An offline or refused start makes no carrier and sends no HELLO of the carrier.
//
// The answers for the hooks (rp_live.cpp, under kOnline only), fixed for the process once AtPostSetup returns:
//   Online()  the start was kOnline ("going online needs a restart": a later loss does not change it).
//   Number()  online: the WELCOME's number; otherwise the identity file's (0 = never signed in, or no identity).
//   Xuid()    online: the WELCOME's xuid; otherwise XuidOf(Number()), or the proof's copy-1 value
//             0x0009000000000001 (rp_rules.h Xuid(1)) when the identity never signed in.
//   Name()    the identity's name (SanitiseName'd by the load); empty when the start refused.
// Hook decisions (pure, with the start as an input): SigninStateFor (user 0: 2 online, 1 offline; other users and a
// start that does not answer: no value, the SDK's own), XuidFor, NameFor.
//
// No function here runs on the game's main thread except the getters, the pure decisions and (Task 14) the rooms' calls
// below, none of which blocks (no network, no disk: they move data to and from the client's and the carrier's queues);
// AtPostSetup runs before guest code. Portable: no OS call outside rpo_client.cpp / rpo_identity.cpp, except CutLog's
// std::filesystem and stdio.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rp_async.h"
#include "rp_meet.h"
#include "rp_session.h"
#include "rp_switch.h"
#include "rpo_catalog.h"
#include "rpo_client.h"
#include "rpo_conn_type.h"
#include "rpo_friends.h"
#include "rpo_identity.h"
#include "rpo_max_ping.h"
#include "rpo_net.h"
#include "rpo_board_hold.h"  // M1 B3: kBoardViews (kPrefetchViews)
#include "rpo_economy.h"     // Server-authoritative economy state and match outcome mapping
#include "rpo_promos.h"      // Server promos: PromoState, ShopDecision
#include "rpo_stats.h"  // Task 16b: the boards cache's types
#include "rpo_wire.h"

namespace doa4::rpo {
class Carrier;  // rpo_carrier.h (Task 5: MatchCarrier)
}  // namespace doa4::rpo

namespace doa4::rpo::live {

enum class Start { kOnline, kOffline, kRefusedToStart };

struct StartReport {
  Start start = Start::kRefusedToStart;
  std::string text;  // what the player is shown; empty when online
  bool operator==(const StartReport&) const = default;
};

inline constexpr const char* kNoAnswerText =
    "DOA ONLINE is offline: the server did not answer. Restart the game to try again.";
inline constexpr const char* kRefusedPrefix = "DOA ONLINE is offline: ";
// Review L4: kBadServer (a CHALLENGE that does not verify under the key, or a protocol fault: a wrong DOA4_RPO_KEY or
// another server version) and kReplaced (this player signed in on another copy) each have their own text, no longer
// than kNoAnswerText, plain ASCII.
inline constexpr const char* kBadServerText =
    "DOA ONLINE is offline: wrong server key or version. Check the game's version.";
inline constexpr const char* kReplacedText =
    "DOA ONLINE is offline: you signed in on another copy of the game.";
// Server limits Task 12 (design 5.4b, texts approved by the user, U4): the Online tab's line after an offline start
// whose client got a room-now WELCOME, and its button's label.
inline constexpr const char* kRoomNowText = "DOA ONLINE has room for you now. Restart the game to play online.";
inline constexpr const char* kRestartNowLabel = "Restart now";
// The proof's copy-1 xuid (rp_rules.h Xuid(1) = 0x0009000000000000 + 1): Xuid() of an identity that never signed in.
inline constexpr uint64_t kNeverSignedInXuid = 0x0009000000000001ull;
// The time the start text is shown on screen after an offline start's sign-in UI call (NetOverlay).
inline constexpr uint32_t kNoticeMs = 8000;
// rpo.log is cut to its last kLogKeepBytes at each start.
inline constexpr uintmax_t kLogKeepBytes = 1024 * 1024;

// ---- pure ----
std::filesystem::path IdentityFile(const std::filesystem::path& user_data);  // <user_data>/online/identity
std::filesystem::path LogFile(const std::filesystem::path& user_data);       // <user_data>/online/rpo.log
// R199: opens a log the game keeps open (rpo.log, live_calls.log; rp_log.cpp) for append ("ab") or new ("wb"), shared
// for reading and not for writing, so another program (the run driver) can read it while the game holds it:
// _wfsopen(..., _SH_DENYWR) under _WIN32, as rp_hash.cpp's fight hash file; std::fopen elsewhere. nullptr when it
// cannot be opened.
FILE* OpenSharedLog(const std::filesystem::path& path, bool append);
// The start of a first sign-in's result (kOk: kOnline, ""; see the header comment).
StartReport ReportFor(const SignIn& signin);
// The refusal of an identity error (no value for kNone). `file` is shown as its full path.
std::optional<StartReport> IdentityRefusal(IdentityError error, const std::filesystem::path& file);
// The client's config from the switch: rpo_host, rpo_port, rpo_key, build id rpo_config.h kBuildId; every other field
// at the plan's defaults (signin_wait_ms 4000).
ClientConfig ConfigFor(const rp::Switch& sw);
// AtPostSetup runs: kOnline, not a session process, and rpo.log open.
bool RunsAtPostSetup(rp::Mode mode, bool session_process, bool log_open);
// The hooks answer (an online or an offline start); false before AtPostSetup and after a refused start.
bool Answers(std::optional<Start> start);
// rp::Lifted's rule: kOnline lifts once rpo.log is open AND the start answers; kLog and kOn once the log is open.
bool LiftedFor(rp::Mode mode, bool log_open, std::optional<Start> start);
// rp::live::BindRemapped's rule: true when the stand-in's address hook remaps NetDll_bind off privileged port 1000
// (DOA4_RP=on -> 127.0.0.1:7300+k, or DOA4_RP=online once the start answers -> 127.0.0.1:0).
bool BindRemappedFor(bool rp_on, bool rp_online, std::optional<Start> start);
// Release plan Task 3 (DV3): false for every start. Until then (Task 12) any start of the mode blocked the lobby-code
// lobby; the release starts DOA ONLINE by default, and the lobby-code mode is the private option beside it (D2): their
// ports do not clash (lobby UDP 7200-7215, np_rules.h; the mode's carrier UDP 7240, rp_switch.h, UPnP off), and inside a
// DOA ONLINE room the lobby refuses Host, Join and Start instead (np_online.h Providers::retail_room, the Online tab's
// In::retail_room). Kept as a named rule so its tests state the change: since release plan Task 3 it has no caller in
// the app (src has only this declaration and its definition); tests/host/rpo_live_start_host_test.cpp calls it.
bool BlocksLobby(std::optional<Start> start);
std::optional<uint32_t> SigninStateFor(uint32_t user, std::optional<Start> start);
std::optional<uint64_t> XuidFor(uint32_t user, std::optional<Start> start, uint64_t xuid);
std::optional<std::string> NameFor(uint32_t user, std::optional<Start> start, const std::string& name);

// The Online tab's DOA ONLINE line (rule 6 of the brief), drawn as its own line beside the lobby-code Host and Join,
// which stay (release plan Task 3, DV3; inside a DOA ONLINE room the lobby refuses Host, Join and Start). Empty: no
// line (no start: the tab as before). A refused or offline start: its report text, for the whole process, except an
// offline start whose client got a room-now WELCOME (rpo_client.h room_now()): kRoomNowText, for the rest of the
// process (server limits Task 12); and except an offline start whose client holds a permanent REFUSE
// (PermanentRefuseCode(last_refuse().code), e.g. the room-now retry refused for good): kRefusedPrefix + its text
// (server limits Task 14, ruling SL-T14f; the room-now line wins). An online
// start: while link() is kUp "DOA ONLINE: signed in as <name>" (REL-U5, the user's words; TabIn::number is not drawn);
// while it is kDown with last_refuse().code != 0 (a
// permanent REFUSE on a re-sign-in stopped the client) kRefusedPrefix + its text; while it is kReplaced kReplacedText
// (review L4); otherwise (kDown without a refusal) kNoAnswerText.
struct TabIn {
  std::optional<Start> start;
  std::string report_text;
  Client::Link link = Client::Link::kDown;
  Refusal last_refuse;
  std::string name;
  uint32_t number = 0;  // filled by TabLine(); not drawn since REL-U5, kept so the test shows it stays out of the line
  // Server limits Task 12: the process's client got a room-now WELCOME (Client::room_now() has a value); read only
  // for an offline start
  bool room_now = false;
};
std::string TabLineFor(const TabIn& in);
// Server limits Task 12 (design 5.4b): the tab shows kRoomNowText and the "Restart now" button: an offline start whose
// client got a room-now WELCOME (start kOffline && room_now; no start, kOnline and kRefusedToStart: false).
bool RestartOfferShown(const TabIn& in);

// The text shown for a given time (NetOverlay): Text(now) is the text while now < shown_at + for_ms, else empty.
class TimedText {
 public:
  void Show(std::string text, uint64_t now_ms, uint32_t for_ms);
  const std::string& Text(uint64_t now_ms) const;
  bool Up(uint64_t now_ms) const { return !Text(now_ms).empty(); }

 private:
  std::string text_;
  uint64_t until_ms_ = 0;
};

// ======== The player name field (plan Task 17; rulings R169-R172) ========
//
// The Online tab (src/doa4_online_tab.cpp, the UI thread) draws, while NameFieldShown(Started()), a `Gamertag` field
// whose Save calls SetPendingName, and shows NameSetText of the result for kNoticeMs. A new gamertag is used from the
// next start: Name(), the client's copy of the identity and every line that names the player keep the start's name.
//
// SetPendingName(typed), in this order (server limits plan Task 10): (1) !TypedName(typed) -> kInvalid, nothing touched
// (case kept, no upper-casing and no SanitiseName: a typed name is saved byte for byte or refused); (2) Started() empty
// or kRefusedToStart -> kCannotSave, nothing touched (design :425: an unreadable identity file is never overwritten);
// (3) under a leaf mutex, the identity file of this start is READ (rpo_identity.h ReadIdentity: a missing file is never
// created) -> kCannotSave when it does not load; (4) the read identity with only its name changed to `typed` is saved
// (SaveIdentity) -> false: kCannotSave, PendingName unchanged; true: PendingName() becomes the saved name, kSaved. It
// reads and writes the disk on the calling thread.
// PendingName(): "" before a start and after a refused one; the start's name until a kSaved; then the last saved name.
// It never reads the file.
enum class NameSet { kSaved, kInvalid, kCannotSave };
std::string PendingName();
NameSet SetPendingName(std::string_view typed);
// The field is drawn: an online or an offline start (a name the server refused makes an offline start whose fix is a
// new name); not before a start, not after a refused one.
bool NameFieldShown(std::optional<Start> started);
// kSaved "Name saved.", kInvalid "Use 1 to 15 letters, numbers and single spaces, starting with a letter.", kCannotSave
// "The name could not be saved: the identity file cannot be written."
std::string NameSetText(NameSet result);

// Cuts `file` to its last `keep` bytes, from the first line start inside them (a file of `keep` bytes or fewer, or a
// missing one, is left as it is). The new content is written to a sibling temp file and renamed over the file. False
// (with `why`) when the file cannot be read or rewritten; the file is then unchanged.
bool CutLog(const std::filesystem::path& file, uintmax_t keep, std::string* why);

// ---- the process's start (AtPostSetup once; the getters from any thread) ----
StartReport AtPostSetup(const rp::Switch& sw, const std::filesystem::path& user_data, Log log);
std::optional<Start> Started();  // no value until AtPostSetup returned
const StartReport& Report();
bool Online();
uint32_t Number();
uint64_t Xuid();
const std::string& Name();
// The process's client after the start (TabLine reads link() and last_refuse()); nullptr before AtPostSetup.
const Client* ProcessClient();
std::string TabLine();  // TabLineFor over the process's state
// Server limits Task 12: RestartOfferShown over the process's state (as TabLine builds it); false before a start. The
// Online tab draws the "Restart now" button while it is true.
bool RestartOffer();

// The notice: the stand-in's sign-in UI answer of an offline start calls NoteSigninUi (a guest thread); the app's UI
// tick calls TakeNotice, which gives the report text once per such call (true) and nothing otherwise.
void NoteSigninUi();
bool TakeNotice(std::string* text);

// TEST SEAM (tests/host/rpo_live_start_host_test.cpp only): stops the carrier and the client and returns every process
// value to its initial state (the carrier port of SetCarrierPortForTest stays). No other thread may use this file then.
void ResetForTest();
// The room carrier (Task 13): running = an online start made one and its Start succeeded (Task 14 refuses room
// create/join otherwise). CarrierSigninsAtStart = Client::signins() as read just BEFORE the carrier's ticket (F4): Task
// 14's OnFrame calls SetTicket when signins() rises above it. Both false / 0 before a start.
bool CarrierRunning();
// The bound UDP port of a running non-loopback carrier (0 when not running or when connected to a 127.x test server).
uint16_t CarrierPublicPort();
uint32_t CarrierSigninsAtStart();

// TEST SEAM (Task 13 F7(d)): later online starts give the carrier a server port of 0, so Carrier::Start fails (its one
// log line; the start stays kOnline; no carrier runs). Never called in the game.
void SetCarrierFailForTest(bool fail);

// TEST SEAM (Task 13): the first UDP port the carrier of later online starts tries, in place of DOA4_RPO_UDP_PORT (whose
// switch accepts only 1024-65535): host tests pass 0 (any free port) so they never bind 7240. Never called in the game.
void SetCarrierPortForTest(uint16_t first_port);

// ======== Rooms through the server (plan Task 14; design 7.3, 7.5, 8, 9; WIRE.md W1 types 9-20, 40, 50, 51) ========
//
// rp_live.cpp calls these under kOnline only. None blocks: each takes the rooms mutex and moves data; while it is held
// only the client's and the carrier's own short-locked methods are called (they queue data and set an event, and none
// takes the rooms mutex, State::mu or the request queue's lock). Begin* run on the guest
// thread that starts the request (rp_live.cpp LaterHook); Ready on the frame step under the request queue's lock
// (rp_async.h TakeDue): it reads the client's state only (Client::Ready, the client's mutex), never the rooms mutex;
// Finish*, OnFrame and HeldUntil on the frame step; Report, CurrentSid and GamePort on any guest thread.
//
// The clock: one seam (SetClockForTest, default rp::async::NowMs); OnFrame gets the same clock's value from its caller.
// Every comparison on it is by signed 32-bit difference (wrap-safe).
//
// Held requests (create, search, join). Begin* submit the request (rpo_client.h Submit) and return its client ticket,
// or 0 = refuse the game's request now (no client; for create and join no running carrier, R91; a body the codec
// refuses; the client's 64 tickets taken). rp_live.cpp adds the game's request with held = the ticket and held_until_ms
// = HeldUntil(ticket) = the clock at the Begin + kHoldMs. TakeDue hands it to the frame step when Ready(ticket) or at
// that limit; the frame step calls the matching Finish*: a reply of the expected type with status 0 is success (0, or
// the rooms for a search); ANY other reply (an ACK of any status, ACK 7 included; a ROOM_CREATED or ROOM_JOINED with a
// non-zero status), a failed ticket, a malformed reply, or no reply yet (the limit) gives kRefusedResult = rp::async::
// kRefused (0x80004005) for every type. A ticket finished with no reply yet is kept as ABANDONED and Taken at every
// OnFrame until the client stops saying pending, or until the clock reaches its Begin + kExpireMs (8000, the client's
// request_limit_ms), whichever first: a reply taken before that is LATE (a successful ROOM_CREATED is answered with a
// ROOM_DELETE for its sid through Post, counted late_deleted; ruling R104: a successful ROOM_JOINED with a ROOM_LEAVE
// for its sid, counted late_left, so no ghost member stays in the room; any other late reply is dropped, counted
// late_dropped); a
// reply taken after it is EXPIRED (dropped, counted expired, no ROOM_DELETE). Abandon(ticket) does the same for a held
// request the game will never finish (a cancel, a newer start on its overlapped, a refused add). Each held request,
// when it is finished or abandoned, writes one log line:
//   rooms: held <create|search|join> <ms from Begin> max gap <ms>
// (max gap: the largest stretch of this clock without an OnFrame while it was held).
//
// The game's room. The current sid is set at BeginCreate and BeginJoin and cleared by a failed Finish, an Abandon of that
// request, and Report of a leave or a delete. After FinishCreate succeeds the game HOSTS that sid; after FinishJoin
// succeeds it is a MEMBER. Report(type, sid) posts ROOM_LEAVE / ROOM_DELETE / ROOM_START / ROOM_END (types 16-19) for a
// non-zero sid (fire and forget, Post); a delete of the current sid, or a leave of it by a NON-host, also clears the
// carrier's room (Carrier::ClearRoom), the MEMBERS cache, hosting, membership and the re-join. Ruling R105: a leave
// while HOSTING the sid is the host's report that a member left (the proof's game sends 0x000B0013 only then): it is
// posted and changes nothing here (the host goes on hosting and heartbeating; the next MEMBERS updates the room).
// Ruling R106: the last delete or non-host leave posted is posted ONCE more at the next sign-in rise (Client::Post drops
// a request while the link is down), when it is younger than kRepostMs and the game is not in that room now (an
// unneeded repeat is answered status 3 by the server); a host's leave is never re-posted.
// Ruling R107: UndeliveredCreate(ticket) is called by the frame step when a held create or join whose Finish succeeded
// was NOT delivered to the game (cancelled, superseded, its overlapped not writable): the room is left as a late
// success is (ROOM_DELETE for a create, ROOM_LEAVE for a join) and the local room ends.
//
// OnFrame(now_ms), in this order:
//  1. the gap of every held request;
//  2. Client::signins() rising over the last value seen (the first seen is CarrierSigninsAtStart(), F4): SetTicket(
//     udp_ticket()) on the running carrier; when the game is a MEMBER (not hosting) of a sid, the re-join starts; and
//     the last end-of-room report is posted once more (R106);
//  3. every MEMBERS push: names through SanitiseName first; a MEMBERS whose sid is the current sid replaces the cache,
//     takes the room's token and goes to Carrier::SetRoom; any other is dropped and counted (members_dropped);
//  4. every ROOM_GONE push: one log line "rooms: room gone <low 4 bytes of the sid, hex> reason <n>" and a counter; the
//     room, its cache and the carrier's room are kept (D20; a host learns of expiry from its heartbeat's ACK 3). Review
//     L1: a reason 1 (expired) for the current sid while a MEMBER (not hosting) starts the re-join (step 6), so the
//     member joins the room its host re-creates; reason 2 (the host deleted it) and another sid's start nothing;
//  5. while HOSTING: ROOM_HEARTBEAT {sid, filled = the entries of the cached MEMBERS (1 with none, PR-14c), qos = the
//     hosted room's QoS data (Task 15: KeepHostedQos below; empty only while none was kept)} through Submit whenever
//     kHeartbeatMs have passed since the last (or since FinishCreate), and at once when the kept data differs from the
//     data the last heartbeat (or the create) carried (the kHeartbeatMs then count from it); its reply, Taken at later
//     OnFrames: ACK status 3 = the room is gone: ROOM_CREATE again through Post with the same sid, slots, record and QoS
//     data, has_token 1 and the room's current token (Review Focus 4); ACK 7 and every other answer: nothing (the next
//     heartbeat is the retry);
//  6. the re-join (D20, PR-14a): while active and no ROOM_JOIN of it is outstanding, ROOM_JOIN {current sid} through
//     Submit when kRejoinMs have passed since its last (at once when it starts); a ROOM_JOINED with status 0 or 5 (in
//     a room already, rooms.go StatusInRoom) or 4 (full) stops it; any other answer (status 3, ACK 7, 2, a failed
//     ticket) leaves it active;
//  7. the abandoned tickets (above);
//  8. RTT_REPORT {ServerRttMs} through Post when rpo_ping.h RttReportDue says so on this clock; nothing while the carrier
//     has no value;
//  9. (Task 16b) the ranking boards' fetch, outside the rooms mutex ("Ranking boards through the server", below).
//
// Search results (design section 8 row 4, R66 M2): the ROOM_LIST is cut to its first kMaxRooms (25) entries (the rest
// counted rooms_cut); each record passes DecodeRecord, rp_meet's record rules (RecordFollowsMeetRules) and
// rp::session::FromRecord(kPlayer), and its `host` key must be the entry's host_number; a record failing any of these is
// dropped whole and counted (rooms_dropped). WIRE.md's ROOM_LIST carries no name field and the proof's session record
// holds none, so no ROOM_LIST name reaches the game or a log. The kept entries' host_number, host_rtt_ms and QoS data
// are kept by sid until the next search (LastRoomList); FinishJoin's success copies the joined sid's entry, kept until
// that room ends (Task 15's QosDataFor and PingFor, below).
//
// What one hostile frame can hold here (#0884): a ROOM_LIST allocates at most one frame (65535 bytes) of entries, cut to
// 25, kept until the next search; a MEMBERS at most 16 members (the codec's bound), one cached per sid; a ROOM_GONE one
// log line; a status changes only the request it answers. The abandoned list holds at most the client's 64 tickets, each
// for at most kExpireMs.
inline constexpr uint32_t kHoldMs = 5000;
inline constexpr uint32_t kProbeHoldExtraMs = 2000;
inline constexpr uint32_t kExpireMs = 8000;  // = ClientConfig::request_limit_ms
inline constexpr uint32_t kHeartbeatMs = 5000;
inline constexpr uint32_t kRejoinMs = 5000;
inline constexpr uint32_t kRepostMs = 30000;  // R106: an end-of-room report this young is posted again after a sign-in
inline constexpr uint32_t kClaimRetryMs = 150;
inline constexpr uint32_t kClaimRetryWindowMs = 1500;
inline constexpr size_t kMaxRooms = 25;  // ROOM_SEARCH max, and the cut of a ROOM_LIST
inline constexpr uint32_t kRefusedResult = 0x80004005;  // = rp::async::kRefused (X_E_FAIL)

uint32_t BeginCreate(uint64_t sid, const rp::meet::Record& record, std::span<const uint8_t> qos, uint8_t pub,
                     uint8_t priv);
uint32_t BeginClaim(uint64_t sid, uint64_t fallback_sid, const rp::meet::Record& record, std::span<const uint8_t> qos,
                    uint8_t pub, uint8_t priv);
uint32_t BeginSearch();
uint32_t BeginJoin(uint64_t sid);
uint32_t HeldUntil(uint32_t ticket);  // the held request's limit (its Begin + kHoldMs); 0 for an unknown ticket
bool Ready(uint32_t ticket);          // = Client::Ready (or claim gate for ROOM_CLAIM; never takes Rooms::mu)
uint32_t FinishCreate(uint32_t ticket);
uint32_t FinishClaim(uint32_t ticket);
// `result` (when given) gets 0 or kRefusedResult: an empty list is also a refusal's answer (deviation: the brief's
// signature has no result for the search; this out-parameter is additive).
std::vector<rp::meet::Entry> FinishSearch(uint32_t ticket, uint32_t* result = nullptr);
uint32_t FinishJoin(uint32_t ticket);
void Abandon(uint32_t ticket);
void Report(uint8_t type, uint64_t sid);
void UndeliveredCreate(uint32_t ticket);  // R107 (above); a ticket that did not finish with success: nothing
void OnFrame(uint32_t now_ms);

// The game's XSessionCreate under kOnline (rp_live.cpp: Begin at the call, Finish on the frame step). With the host bit:
// BeginCreate(SessionId(random_id), SessionRecord(Number(), create, nonce, settings) (the host a player number), no QoS
// data (the game's listen in the create's completion gives it, Task 15: KeepHostedQos and the next heartbeat), the
// create's slot counts each capped at 255); without it (a joiner's create): BeginJoin(the sid
// of the info the game filled in, `joined`; 0 when it could not be read). FinishGameCreate finishes either.
struct CreateCall {
  uint32_t ticket = 0;
  bool host = false;
  uint64_t sid = 0, nonce = 0;
  uint64_t claim_orig_sid = 0;
  bool left_previous = false;
};
CreateCall BeginGameCreate(const rp::session::CreateRequest& create, std::optional<uint64_t> joined,
                           const rp::session::Settings& settings, uint64_t random_id, uint64_t nonce,
                           std::optional<uint64_t> claim_sid = std::nullopt);
std::optional<CreateCall> GameCreate(uint32_t ticket);  // a ticket of BeginGameCreate not yet finished
uint32_t FinishGameCreate(uint32_t ticket);

// The XGI messages rp_live.cpp reports (Report's type): 0x000B0011 delete, 0x000B0013 leave, 0x000B0014 start,
// 0x000B0015 end (sdk-ro xgi_app.cpp; leave per the proof's read, task-7-calls-read.md:278); no value for any other.
std::optional<uint8_t> ReportTypeFor(uint32_t message);
uint64_t CurrentSid();  // 0 = none (a session id always has its top byte 0x80)

// Match-wait plan Task 5 (ruling P5-6), for rpo_match_hooks.cpp's frame-top wait (the frame step's thread); its
// scheduler hook (Task 8a) calls MatchCarrier too:
// MatchCarrier = the process carrier while it runs, else nullptr. InRoom = Online() && CurrentSid() != 0 &&
// MatchCarrier() != nullptr. SetMatchRepeats stores clamp(k, 0, 4) (initially 4), which the carrier of an online start
// reads as CarrierConfig::repeats; this file names no cvar (host runners link it), the hook file passes the cvar's value
// every frame.
Carrier* MatchCarrier();
bool InRoom();
void SetMatchRepeats(int k);
// Match-wait plan Task 7: the guard of GamePort's Recv (rpo_match.h GameMayTake). SetMatchBlock gives the host address
// of the game's netmatch block (at least match::kNetmatchReadSize bytes, readable for the process's life);
// rpo_match_hooks.cpp calls it every frame. The guard is OFF until it was called: Recv then hands every datagram on (a
// host runner that never calls it sees Recv as before). NonmemberInputs: the datagrams Recv refused, process-wide,
// never reset but by ResetForTest; it includes malformed ones from members, illegal start controls and ready words from
// anyone (Task 7b), and a real fighter's late inputs after the game clears its table's ids (sub_8242F060), so a small
// number at a match's end is not an attack. MatchGuardOn: false until Recv first judged a datagram against the block,
// then true for good (ResetForTest, host tests only, puts all of this back to its start, and SetMatchRepeats' value to
// 4; Task 8a m6). The block also turns on Send's keeping of the end notice (KeepEndNotice; ResendEnd below).
// All three on any thread.
void SetMatchBlock(const uint8_t* netmatch);
uint32_t NonmemberInputs();
bool MatchGuardOn();
bool Hosting();
// True while a held ROOM_CLAIM originating from `sid` is still in flight (kClaiming, kWaitRetry, or kFallback).
bool ClaimingSid(uint64_t sid);
// Release plan Task 3 (DV4; rulings T3-R1, S2): the hook runs once each time the current sid moves from 0 to non-zero,
// at BeginCreate and BeginJoin (a pending room counts as a room, the definition the Online tab's retail_room uses:
// CurrentSid() != 0); not for a Begin while another non-zero sid is current, nor for a second Begin of the current sid;
// again after the room ended. It runs on the thread that called Begin*, after the rooms mutex is released (it may call
// CurrentSid()). Stored behind its own mutex, copied under it and called outside every lock; an empty function clears
// it (the app clears it at shutdown, its hook captures the app). Clearing it stops new copies only: no new copy of the
// hook is taken after this point; a copy already taken on a guest thread may still post once (final review M2).
void SetRoomStartedHook(std::function<void()> hook);

// R81/R83(b): whether a deferred answer may ask again (rp_async.h Retry): never for a held request (its Finish decides
// it, once); otherwise when the message asks and its retries are below rp::async::kMaxRetries.
bool MayAskAgain(const rp::async::Request& r, bool message_asks);

// R84 (Task 14's two xuid readers in rp_live.cpp): this copy's own xuid: Xuid() under kOnline, rp::Xuid(index) else.
uint64_t OwnXuid(bool online, int copy_index);
// rp_live.cpp OwnUser: a request is this copy's user's when its xuid is OwnXuid, or, with xuid 0, user 0.
bool IsOwnUser(uint32_t user_index, uint64_t xuid, bool online, int copy_index);

// The room carrier as the game's socket sees it (rpo_net.h CarrierPort): Send/Recv through the process carrier
// (false with none), IsMember from the cached MEMBERS of the current sid (our own number left out), Self() = Number().
// With the test switch DOA4_RPO_SIM_DROP_END_ACKS=1 (rp_switch.h; off by default, never read in the release build) Send
// loses some end acknowledgements (match-wait Task 8b; rpo_match.h EndAckDropper, over SetClockForTest's clock): it
// returns true for such a one without handing it to the carrier, and logs "test: end ack dropped".
// Send also keeps a copy of the lead's end notice of the match that is ending now (ResendEnd below); it hands every
// datagram on unchanged, kept or not.
// Recv skips the datagrams the match guard refuses (SetMatchBlock above) and returns the next one: of the whole ring, or, while
// an InputsOnly (below) lives on the calling thread, of that match's plain inputs only.
net::CarrierPort& GamePort();

// Match-wait plan Task 8a: while an InputsOnly lives on this thread, GamePort().Recv takes from
// Carrier::RecvInputForGame(match_id), through the same guard (an input it refuses is gone, as on the normal route, and
// counts in NonmemberInputs; the next one is asked for); without one, from RecvForGame. Not shared between threads
// (thread_local in rpo_live.cpp: the take does not yield). Nothing nests today; an inner one on the same thread changes
// nothing and does not end the outer one.
class InputsOnly {
 public:
  explicit InputsOnly(uint64_t match_id);
  ~InputsOnly();
  InputsOnly(const InputsOnly&) = delete;
  InputsOnly& operator=(const InputsOnly&) = delete;

 private:
  bool owner_ = false;
};

// Match-wait plan Task 8b Part 2, for rpo_match_hooks.cpp's OnFrameTop (any thread): the lead's kept end notice
// (rpo_match.h EndKeep). GamePort's Send keeps it when a match block is set (SetMatchBlock), the datagram is an end
// notice and the block reads state 2 with the datagram's id (rpo_match.h IsEndNotice, IsCurrentEndNotice), whether or not
// the carrier takes it. ResendEnd: the notice kept for match_id to each kept destination, through Carrier::SendFromGame
// (not through Send: it is not kept again and the drop switch does not see it); returns how many of them SendFromGame
// took (members), 0 with no carrier or nothing kept for that id. ClearEnd forgets it.
int ResendEnd(uint64_t match_id);
void ClearEnd();

// The latest MEMBERS of the current sid (names sanitised), for Task 15; no value with none.
std::optional<wire::Members> CurrentMembers();
// Release plan 3, item 6 (the Online tab's ping lines): this copy's ping to each OTHER member of the current room, in the
// MEMBERS order, our own Number() left out; empty with no MEMBERS (no room, or a create/join still pending). `ms` is the
// carrier's median round trip on the path in use (Carrier::PingMs; none until 3 answers), capped at kMaxPingMs; no
// server-sum fall-back (PingFor's kServerSum): a member with no median has no ping. With a ping seam set
// (SetPingsForTest) the carrier is not read. Any thread (the UI thread once per drawn frame): it writes no log line,
// takes the rooms mutex (CurrentMembers), then the seam's, then the carrier's, each released before the next.
struct RoomPing {
  uint32_t number = 0;
  std::string name;  // sanitised (MEMBERS)
  std::optional<uint32_t> ms;
  std::optional<uint32_t> delay_ms;  // jitter-aware p90 RTT on the path in use (same as ms when seamed)
  bool operator==(const RoomPing&) const = default;
};
std::vector<RoomPing> RoomPings();
struct ListedRoom {
  uint32_t host_number = 0;
  uint16_t host_rtt_ms = 0;
  std::vector<uint8_t> qos;
  uint8_t total = 0;
  uint16_t max_ping_ms = 0;       // what a join here must measure against; 0 = join without a probe
  uint16_t room_max_ping_ms = 0;  // the room's own Max Ping (an invited friend joins without a probe, the room keeps its cap)
  bool invited = false;           // listed by a lookup with an invitation (Friends menu), which the store then forgets
  bool alpha152 = false;          // true when the room record advertises rpo_alpha152="1"
};
std::map<uint64_t, ListedRoom> LastRoomList();  // the kept entries of the latest ROOM_LIST, by sid

// ======== QoS under online (plan Task 15; design G6, 7.3, 7.5; rulings R110-R117) ========
//
// rp_live.cpp calls these under kOnline only, from the QoS listen and lookup hooks (synchronous, on the calling guest
// thread). None blocks: each takes the rooms mutex only to copy or set state; PingFor then calls the carrier's
// short-locked getters (Carrier::PingMs, ServerRttMs: the carrier's mutex only) with no lock of this file held, and
// writes its log line after that. None takes State::mu, the request queue's lock or the client's mutex.
//
// The listen (design 7.3 "stores the host's data locally and queues it for the server; answers 0"): HostedSid() is the
// current sid while this copy HOSTS it (after FinishCreate's success; no value while the create is held, for a member,
// and with no room): the `hosted` of rp::net::ListenDecision, so a joiner's listen on the host's sid keeps nothing (I2).
// KeepHostedQos(sid, data) replaces the hosted room's QoS data when `sid` is still the hosted sid and the data holds 1
// to wire::kMaxQos (4096) bytes; false otherwise, nothing changed. That data rides every ROOM_HEARTBEAT and the ACK 3
// re-create (OnFrame step 5), and a kept datum that differs from the last one sent makes the next OnFrame send the
// heartbeat at once.
//
// The lookup's data (R110): QosDataFor(sid), in order: (a) sid is the current sid and this copy HOSTS it: the kept data
// (none while none was kept); (b) sid is the current sid, this copy is a MEMBER, and FinishJoin's success copied the
// sid's entry of the then latest ROOM_LIST (the MEMBERS-time cache: host_number, host_rtt_ms, QoS data; kept until the
// room ends, so a later search does not drop it): that copy's data; (c) LastRoomList()'s entry for the sid; (d) none.
// An empty data is none at every step. Never pending.
//
// The ping (design 7.5, R112): PingFor(xnaddr), number = rpo_addr.h NumberOfXnAddr(xnaddr), in order: (a) kMeasured:
// the carrier's median round trip to that member (PingMs: the window of the path in use, direct or relay, Phase 6);
// (b) kServerSum: own
// ServerRttMs() plus the host_rtt_ms of the first listing whose host_number is the number (the joined copy, then
// LastRoomList() in sid order), only when own RTT has a value and that host_rtt_ms is not 0 (0 = the host never
// reported, R21); (c) kFixed: kFixedPingMs. An XNADDR that is no player's, our own number, or a member with neither:
// (kFixedPingMs, kFixed). Every ms is capped at 65535 (the XNQOSINFO's u16 rtt fields). Each call writes ONE rpo.log line
// (R116), outside every lock:
//   qos: ping <number in decimal|?> <ms> <measured|sum|fixed>
// and a fixed line names why (fix round 1, R119): " unknown" (no number from the XNADDR), " self" (our own number),
// " not-listed" (no listing names the number), " host-rtt-0" (the listing's host_rtt_ms is 0), " no-own-rtt" (own RTT has
// no value), checked in that order.
//
// What one hostile frame can make the game see (#0884): a ROOM_LIST entry's host_rtt_ms (u16) makes a searcher's ping
// for that host up to 65535 ms (the sum saturates), kept until the next search, or until that room ends when it was
// copied at a join; its qos (at most 4096 bytes per entry by the codec, 25 entries kept) reaches the game in the
// lookup's system-heap block (rp_net.h QosBlockSize: at most 64 consoles x (24 + 4096) bytes + 8), which the game frees
// with XNetQosRelease.
inline constexpr uint32_t kFixedPingMs = 150;
inline constexpr uint32_t kMaxPingMs = 65535;
inline constexpr uint32_t kRecentPeerRttTtlMs = 10u * 60u * 1000u;
inline constexpr size_t kRecentPeerRttCap = 64u;
struct PingAnswer {
  uint32_t ms = kFixedPingMs;
  enum class Source { kMeasured, kRecent, kServerSum, kFixed } source = Source::kFixed;
  bool operator==(const PingAnswer&) const = default;
};
const char* SourceText(PingAnswer::Source source);  // "measured", "recent", "sum", "fixed"
PingAnswer PingFor(std::span<const uint8_t, 36> xnaddr);
// Silent live measured RTT lookup (from Carrier::PingMs or test seam) for per-frame in-place XNQOS refresh.
std::optional<uint32_t> LivePingFor(uint32_t number);
std::optional<std::vector<uint8_t>> QosDataFor(uint64_t sid);
std::optional<uint64_t> HostedSid();
bool KeepHostedQos(uint64_t sid, std::span<const uint8_t> data);

// TEST SEAM (R115; never called in the game): PingFor's two carrier values from these functions in place of the process
// carrier's PingMs(number) and ServerRttMs(); an empty pair restores the process carrier (the initial state). ResetForTest
// leaves it as it is (as SetClockForTest's clock).
void SetPingsForTest(std::function<std::optional<uint32_t>(uint32_t)> member_ping,
                     std::function<std::optional<uint32_t>()> server_rtt);

struct RoomCounters {
  uint32_t late_deleted = 0, late_left = 0, late_dropped = 0, expired = 0;
  uint32_t rooms_cut = 0, rooms_dropped = 0;
  uint32_t members_dropped = 0, rooms_gone = 0;
  uint32_t catalogs_dropped = 0, catalogs_bad = 0;
  uint32_t heartbeats = 0, recreates = 0, rejoins = 0, rtt_reports = 0, set_tickets = 0;
  uint32_t reposts = 0, undelivered = 0;  // R106, R107
  uint32_t claims = 0, claim_retries = 0, claim_fallbacks = 0;
};
RoomCounters Counters();

// Custom costumes (spec §5.1-5.2): thread-safe local catalog index + room-scoped decoded remote peer catalogs.
// SetLocalCatalogIndex stores the local index and encoded bytes (passed to ClientConfig::initial_catalog at
// AtPostSetup, and pushed live via Client::SetLocalCatalog if a live online client exists). LocalCatalogIndex returns
// nullptr until SetLocalCatalogIndex is called. MemberCatalogCopy and AnyRemoteOutfits read the current room's
// decoded peer catalogs (cleared on room exit / sid switch, pruned when MEMBERS drops a departed member).
void SetLocalCatalogIndex(catalog::LocalIndex index, std::vector<uint8_t> encoded);
std::shared_ptr<const catalog::LocalIndex> LocalCatalogIndex();
std::optional<catalog::Catalog> MemberCatalogCopy(uint32_t number);
bool AnyRemoteOutfits();

// The 8 bytes of a session id on the wire: the XNKID the game sees, big-endian; and back.
wire::Sid SidBytes(uint64_t sid);
uint64_t SidValue(const wire::Sid& sid);
// rp_meet.h's record rules (keys 1-32 of a-z 0-9 _, none starting with _, values 0-8192 bytes 0x20-0x7E, at most 64
// keys): rp_meet.cpp CheckRecord's rule, which that file keeps private.
bool RecordFollowsMeetRules(const rp::meet::Record& record);

// TEST SEAMS (never called in the game): the clock of the rooms (default rp::async::NowMs; an empty function restores
// it), and the client's reconnect schedule for later online starts (default ClientConfig's).
void SetClockForTest(std::function<uint32_t()> now_ms);
void SetReconnectForTest(std::optional<std::array<uint32_t, 4>> reconnect_ms);

// ======== Stats through the server (plan Task 16a; design 7.4, 7.7, section 9; rulings R121-R133) ========
//
// AtPostSetup (identity loaded, any start that answers) makes the process's unsent file (rpo_unsent.h) at
// UnsentFile(user_data) and Loads it BEFORE Client::Start (no other thread exists then), logs
//   stats: <n> unsent write(s) from an earlier run
// and gives it to the client as ClientConfig::outbox (the client sends its records first at the first sign-in). An
// online start then seeds the process's rows (rpo_stats.h Views) from the WELCOME's views before it returns, so the
// game's start-up reads are answered from them; an offline start seeds nothing (every read "no row", design 7.4). A
// refused start makes no file. rp_live.cpp calls the two functions below under kOnline only; neither blocks (Views'
// leaf mutex, the client's mutex to hand a body over).
//
// StatsWrite(xuid, views): ONE game write (XSessionWriteStats: its header's one xuid and every view record the proof's
// stats::ViewRecord made and NotStoredWhy passed, in the game's order; R133). Decisions (settled item 6, R127, R129):
//   xuid != Xuid()            -> rpo_stats.h detail::Stop (a debug assert); release: dropped (no row changes, nothing
//                                sent), counted other_xuid, logged "stats: write dropped: it names another player (xuid
//                                <16 hex>)"; kOtherXuid.
//   not Online() (an offline start; also a refused one) -> applied to the rows only, never queued, counted
//                                offline_not_sent, logged "stats: write not sent (offline start)"; kOfflineStart.
//   Client::QueueStatsWrite false (the client thread ended) -> applied, counted client_ended, logged "stats: write not
//                                kept (client ended)"; kClientEnded.
//   otherwise                 -> applied (Views::Apply), the wire write handed to the client, counted queued, logged
//                                "stats: write queued (<n> view(s))"; kQueued.
// The game's answer does not depend on the outcome (R127, D9: success two frames later, as today); no line says a write
// was stored. A write whose properties the wire cannot carry adds one line "stats: <n> propert(y|ies) left out (no
// wire form)".
// StatsRead(id, view): id == Xuid() -> the row (no value = "no row"); any other id -> no value, counted other_reads, one
// line "stats: read of another player (xuid <16 hex>): no row" (R128).
//
// What one hostile WELCOME or ACK can make the game keep or do (#0884): the rows hold at most the WELCOME's 255 views x
// 64 props (one frame: about 5400 props), for the process; an ACK changes only the write in flight (an ACK 2 drops it
// for good, an ACK 7 delays its resend by ClientConfig::stats_retry_ms); the unsent file holds at most 256 of the game's
// own writes; resends are one write at a time.
std::filesystem::path UnsentFile(const std::filesystem::path& user_data);  // <user_data>/online/unsent_stats.bin
enum class WriteFate { kQueued, kOtherXuid, kOfflineStart, kClientEnded };
struct WriteOutcome {
  WriteFate fate = WriteFate::kQueued;
  std::string reason;  // empty for kQueued; else "another player", "offline start", "client ended"
};
WriteOutcome StatsWrite(uint64_t xuid, const std::vector<std::pair<uint32_t, rp::meet::Record>>& views);
std::optional<rp::meet::Record> StatsRead(uint64_t id, uint32_t view);
struct StatsCounters {
  uint32_t queued = 0, other_xuid = 0, offline_not_sent = 0, client_ended = 0, other_reads = 0;
};
StatsCounters StatsCount();

// ======== Ranking boards through the server (plan Task 16, part 16b; design 7.3, 7.7, section 9; R145-R153, R156) ====
//
// BoardFor(type, pivot, rows, views): rp_live.cpp's stats enumerator create, under kOnline only, on the calling guest
// thread inside the game's synchronous call (design 7.3 :214-215: no network, no disk): it calls only the process's
// rpo_stats.h Boards (Get, Held, Want; a leaf mutex) and the log sink. The answer: the fresh page to build the results
// from (rp_enum.h BuildPageResults over rpo_stats.h GuestRows), or no value = the proof's own-row page, today's answer
// (design section 9). In order: not Online() "offline"; no client "no client"; rpo_stats.h AskFor's reasons; no fresh
// page: Want(key) and "missing" (none held) or "stale" (held but stale); a fresh page with no row "missing" (never
// answered as 0 rows; not fetched again until it is stale, R156). The clock is the rooms' (SetClockForTest). Each call
// writes ONE rpo.log line:
//   boards: create view 0x<8 hex> type <n> rows <n> -> page (<rows> rows, total <n>)
//   boards: create view 0x<8 hex> type <n> rows <n> -> own row (<reason>)
// (view 0 when no spec was given). Since the game reads the results at the create (rp_enum.h), a page fetched after a
// missing or stale answer reaches only the game's next create of that key (plan :403 "the next ask gets the real one").
// M1 B3: under online a create BoardFor gives no page for may instead wait on rp_live.cpp's hold list (BoardWait below).
//
// The fetch (OnFrame step 9, on the frame step, after step 8 and outside the rooms mutex: it needs no room state and
// must not hold that lock across the client's calls more than the rooms need): (a) Take on EVERY live board ticket
// (CARRY: any reply may be ACK 7): a BOARD (type 34) that decodes is Put under its ticket's key and the key is Done; an
// ACK of any status, kFailed, another type, a BOARD that does not decode or a Put that drops the page drops that want
// (Done, counted, one line "boards: fetch of view 0x<8 hex> dropped (<ack <n>|failed|type <n>|malformed|mismatch|
// rank 0>)", the last two Put's own reasons, fix round 1);
// nothing is resent by itself (the game's next create of the key wants it again); (b) a rise of Client::signins() over
// the last value this step saw (the first OnFrame after an online start sees the start's sign-in; then every
// re-sign-in): Want the player's own mode-1 pages, rows 10, of every board view the two board screens use
// (kPrefetchViews = board_hold::kBoardViews, 21 views; D11, widened by M1 B3, R314, G5); (c) while fewer than
// kMaxBoardFetches tickets are live, NextWant(Now()) goes out as BOARD_READ through Submit (a Submit of 0 drops that
// want: Done, counted, one line "... dropped (no ticket)"). A drop is Done(key, true) (Boards' kFailed, read by the
// board holds), a Put Done(key, false) (M1 B3). Taking first frees a slot for this frame's send; the
// prefetch before the sends lets the first frame after a sign-in send at once. The fetch's own mutex is held across
// these steps; it calls the client (short-locked) and Boards (a leaf), and neither calls back.
// StatsWrite (above): an own write (any fate but kOtherXuid) marks the pages of each view it names stale
// (Boards::MarkStale; R149). Fix round 1 (R158, F1; rpo_stats.h "OWN WRITES AND THE SERVER'S ORDER"): a write handed to
// the client is first Boards::WriteQueued for each VIEW of the wire write (a refused hand-over: WriteAcked at once);
// the client's outbox is the unsent file wrapped by this file (AtPostSetup), whose Acked(write_id), called by the
// client thread for ACK 0, 1 or 2, calls WriteAcked for each view of the record with that write_id before passing the
// call on; the records an earlier run left in the file are WriteQueued at the start. BoardsPendingWrites(view) reads
// the count. Fix round 2 (R163, N1/N2): the wrapper keeps the count equal to the outbox's records by comparing them
// before and after each Append and Acked (rpo_live.cpp WatchedOutbox): adopted records are counted when they appear,
// a body that does not land and a record that leaves without an ACK end theirs, and a record never counted is never
// ended. Fix round 2 (R164, D1): a wanted key of a view with a write pending is held by Boards::NextWant until the
// count reaches 0, so OnFrame step 9 (c) sends it at the first frame after the write's ACK.
uint32_t BoardsPendingWrites(uint32_t view);
inline constexpr size_t kMaxBoardFetches = 2;
inline constexpr std::array<uint32_t, 29> kPrefetchViews = board_hold::kBoardViews;  // M1 B3, R314 + TA Tag All Stages + Popularity/Strength
std::optional<wire::BoardPage> BoardFor(uint32_t type, uint64_t pivot, uint32_t rows,
                                        const std::vector<rp::stats::View>& views);
struct BoardCounters {
  uint32_t sent = 0, pages = 0, dropped = 0, prefetches = 0;
  uint32_t test_delayed = 0;  // M1 B3 (R328): pages held back by the test switch's delay (step 9 (a))
};
BoardCounters BoardCount();
stats::BoardsCounters BoardsCacheCount();

// ======== The board holds' reads (M1 B3, R314; rp_live.cpp keeps the hold list, rpo_board_hold.h decides) ========
//
// BoardWait(key): what Decide reads for one hold, from the process's Boards (a leaf mutex) at Now(): fresh = Get(key,
// Now()) AS IS (a fresh page of no row is kept, unlike BoardFor, which answers it as the own row: Decide's rows 5 and 6
// need it), fate = Fate(key), sent_ms = SentAt(key), client_up = BoardFor's "a client" test (P().client, "own row (no
// client)"). No log line, no Want, no counter: rp_live.cpp calls it every frame for each claimed hold, with no lock of
// its own held. BoardWantFirst(key): Boards::WantFirst (no line). BoardNow(): the rooms' clock (SetClockForTest) that
// BoardWait reads; ONE CLOCK: every began_ms and every now the hold code hands to Decide comes from it.
board_hold::BoardState BoardWait(const stats::BoardKey& key);
stats::WantResult BoardWantFirst(const stats::BoardKey& key);
uint32_t BoardNow();
// The test switch DOA4_RPO_BOARD_TEST (R328), read by rp_live.cpp's Install under online (np_session.h TestSwitch;
// empty when not allowed) and handed here; this file never calls TestSwitch (no host runner links np_session.cpp):
//   delay:<ms> (decimal 1-60000): each BOARD page that step 9 (a) takes is kept and Put (and Done(key, false)) at the
//                                 first step 9 at or after its arrival + ms (counted test_delayed at the arrival)
//   fail                          each BOARD reply becomes a drop: Done(key, true), the drop line with "test fail"
//   anything else, or empty       off (pages held by an earlier delay are Put at the next step 9)
// One line per call: "boards: test switch delay <ms> ms", "boards: test switch fail", or, for a value that is set but
// not understood, "boards: test switch \"<value>\" not understood (off)"; none for an empty value. A line made before
// the log exists (Install runs before AtPostSetup) is written by the next step 9. ResetForTest turns it off.
void SetBoardTest(std::string_view value);

// Post-match ready-up peer signaling (0xFFB2 on chan 0; rpo_ready.h): SendReadyPacket routes a
// datagram to the room member identified by `to_xuid`; SetReadyPacketSink receives incoming 0xFFB2
// payloads from the carrier I/O thread.
bool SendReadyPacket(uint64_t to_xuid, std::span<const uint8_t> bytes);
void SetReadyPacketSink(std::function<void(uint32_t from, std::span<const uint8_t> payload)> sink);

// Lobby rollback capability signaling (0xFFB3 on chan 0; rpo_rollback.h): advertises this peer's
// rollback window (0..8) to other room members and reads each remote member's advertised window.
void SetLocalRollbackWindow(uint8_t window);
uint8_t LocalRollbackWindow();
uint8_t PeerRollbackWindow(uint32_t number);
void BroadcastRbCap(std::span<const uint8_t> bytes);

// The in-match desync check (0xFFB4 on chan 0; rpo_desync.h). OnFightRow: a confirmed tick of the running fight, on the
// guest thread (rp_hash.h's row sink, rpo_match_hooks.cpp). Every kEveryTicks-th one goes to the other fighters and is
// compared with theirs. Copies that differ: one line "desync: out of sync with ..." and one notice on the screen a match;
// nothing else happens to the match. A copy that only watches neither sends nor compares.
void OnFightRow(uint64_t match_id, uint32_t tick, uint64_t side0, uint64_t side1, uint64_t random);

// Lobby datagrams and rollback (rpo_match.h LobbyReplay, "10."): called by rpo_rollback_runtime.cpp at every frame head of
// a fight under rollback, after a savestate load, and when no rollback runs. GamePort's Recv notes what the game takes and
// gives what a load undid once more, before anything new (not under an InputsOnly).
void LobbyReplayHead(uint32_t tick);
std::vector<uint8_t> LobbyReplayRewind(uint32_t cut_tick);  // the types given again
void LobbyReplayOff();

// Server promos: thread-safe accessors over PromoState populated via ClientConfig::on_promos and reset on
// ResetForTest() / AtPostSetup(). CompletePromoPopup and CompletePromoLobby mark the stage claimed locally and
// dispatch ClaimPromo through the live client (outside the promos mutex).
uint16_t ZackCashPct();
std::optional<wire::PromoItem> NextPendingPromoPopup();
void CompletePromoPopup(const std::string& id);
promos::ShopDecision DecideShopPromo(uint32_t owned_lobby_mask);
void CompletePromoLobby(std::string_view promo_id, uint8_t lobby_id = 0);
bool SyncCompletePromoLobby(std::string_view promo_id, uint8_t picked_lobby_id);
std::optional<economy::State> SyncCompletePromoPresent(std::string_view promo_id, std::vector<uint8_t> owned_z);
void CompletePromoPresentSilent(std::string_view promo_id);

// Server-authoritative economy & match attestation (kProto = 3).
struct EconomySnapshot {
  economy::State state;
  uint64_t revision = 0;
};
std::optional<economy::State> CurrentEconomy();
std::optional<EconomySnapshot> CurrentEconomySnapshot();
bool NeedsEconomyHydration();
void MarkEconomyHydrated(uint32_t epoch);
bool MarkEconomyHydratedRevision(uint32_t epoch, uint64_t revision);
bool NeedsEconomyMigration();
bool IsEconomyMigrationPending();
bool SubmitEconomyMigration(const wire::EconomyMigrate& msg);
std::optional<economy::State> SyncEconomyBuy(const wire::EconomyBuy& msg);
std::optional<economy::State> SyncEconomyMilestone(const wire::EconomyMilestone& msg);
bool SendEconomyEquip(const wire::EconomyEquip& msg);
bool SendMatchStart(const wire::MatchStart& msg);
bool SendMatchStartEx(const wire::MatchStartEx& msg);
bool SendMatchResult(const wire::MatchResult& msg);
bool SendRoomBonusClaim(const wire::RoomBonusClaim& msg);
std::optional<wire::MatchSettled> TakePendingMatchSettled();
std::optional<std::array<uint8_t, 8>> CurrentRoomSid();

// Friends, Rich Presence & Invites (types 80..93; rpo_friends.h).
struct RoomMemberQuickAdd {
  uint32_t number = 0;
  uint64_t xuid = 0;
  std::string name;
  uint8_t relation = 0;
};
friends::Snapshot FriendsSnapshot();
std::vector<RoomMemberQuickAdd> CurrentRoomNonFriends();
bool CurrentRoomHasOpenSlot();
bool InOnlineMatch();
bool IsFriendXuid(uint64_t xuid);
bool InvitedTo(uint64_t sid);  // an invitation to that lobby is held and has not run out
void SetFriendNoticePrefs(bool notices_on, bool online_notices_on);
std::string CurrentFriendToast();
void ShowToast(std::string text);  // queues text for the same on-screen toast (any thread)
void PollFriends();
void FriendsSearch(std::string_view prefix);
void FriendsAction(uint8_t op, uint32_t target_number, std::string_view target_name);
void FriendsInvite(uint32_t target_number, std::string_view target_name = "");
void FriendsDismissInvite(uint64_t sid);
void FriendsSetPrivacy(bool appear_offline, bool invite_only_rooms);
void FriendsBeginJoin(uint64_t sid, uint64_t inviter_xuid, bool in_p2p_session,
                      std::function<void()> on_ready_close_menu);
void SetLocalPresenceContext(uint32_t context_id, uint32_t value);
void SetP2pSessionActive(bool active);
void SetLiveNotifyReady(bool ready);
bool TakeInviteAcceptedNotify();
bool TakePendingInviteInfo(std::array<uint8_t, friends::kXInviteInfoSize>* out);
bool PeekPendingInviteRoom(uint64_t sid, wire::RoomEntry* out);

// Connection type (Feature 1): returns the cached conn type for xuid from the current room's MEMBERS flags
// (or the locally detected conn type for our own XUID before MEMBERS arrives); kUnknown otherwise.
ConnType ConnTypeOfXuid(uint64_t xuid);

// Create-lobby Max Ping setting (Feature 3): sanitized to {0, 50, 100, 150, 200}.
void SetCreateMaxPing(uint16_t ms);
uint16_t CreateMaxPing();

// Create-lobby & current-room Alpha-152 flag (default false; never persisted across lobbies).
void SetCreateAlpha152(bool enabled);
bool CreateAlpha152();
bool CurrentRoomAlpha152();
bool RoomHasAlpha152(uint64_t sid_be);

// Suppresses online STATS_WRITE forwarding while ending an unranked Alpha-152 match.
void SetSuppressStatsWrite(bool suppress);
bool SuppressStatsWrite();

// One-shot reason of the latest refused join, latched by FinishJoin for the statuses 4 (no slot free) and 11 (ping
// too high) only. The next join, search or lobby of the player's own drops one nobody took; so does a lost connection.
std::optional<JoinRefusal> TakeJoinRefusal();

// TEST SEAM: overrides OS outbound interface detection for later online starts. ResetForTest leaves it as it is.
void SetConnTypeDetectorForTest(std::function<ConnType(uint32_t ipv4_host_order, uint16_t port)> fn);

}  // namespace doa4::rpo::live
