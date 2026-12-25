// src/net/np_rules.h - pure rules of the lobby (no SDK, no Windows). Join codes and the release-channel helpers are
// ported from DOA2U (join_code.c, release_channel.c at doa2u-release 6c35c7b); the rest is new.
// Every function that fills an out parameter leaves it as it was when it returns false. Nothing here reads past
// its input, throws on bad input or keeps state.
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "np_wire.h"

namespace doa4::np::rules {

// ---- Join codes (DOA2U join_code.c; R9) ----
// A code carries one IPv4 address:port as symbols of the URL-safe base64 alphabet (A-Z a-z 0-9 - _, case-sensitive),
// shuffled with a fixed key first (a 6-round Feistel network over its 36 or 48 bits) so the address cannot be read
// off the code. 6 payload symbols = address (32 bits) + port index (4 bits), the port being kPortBase + index; 8 =
// address + the full port (16 bits), for a router that rewrote the port outside that range. One CHECK SYMBOL follows
// the payload, so a code is 7 or 9 symbols: a position-weighted check in GF(2^6) (np_rules.cpp has the scheme and its
// proof) that refuses EVERY single-symbol substitution and EVERY adjacent swap of two different symbols, and almost
// every change of letter case (an upper-case code typed in lower case); the payload encoding is the one above.
inline constexpr uint16_t kPortBase = 7200;  // spec 5: DOA4's range 7200-7215
inline constexpr uint16_t kPorts = 16;
struct Endpoint {
  std::array<uint8_t, 4> ip{};
  uint16_t port = 0;
  bool operator==(const Endpoint&) const = default;
};
std::string MakeJoinCode(const Endpoint& ep);              // 7 symbols (port in 7200-7215) or 9; "" for port 0
// The code text of an already-packed value (join_code_text_of): ip << 4 | port index for 7 symbols (6 + check),
// ip << 16 | port for 9 (8 + check); "" for any other symbol count.
std::string JoinCodeTextOf(uint64_t packed, int symbols);
// a code (7 or 9 symbols, blanks anywhere ignored), "a.b.c.d" (port default_port) or "a.b.c.d:port" (surrounding
// blanks ignored). False for anything else - a wrong length, a symbol outside the alphabet, a failed check symbol,
// the address 0.0.0.0, port 0 (also a default_port of 0): the entry field then shows kBadCodeText.
bool ParseJoinCode(std::string_view text, Endpoint* out, uint16_t default_port = kPortBase);
// The entry field's text when ParseJoinCode refuses, exactly (ASCII apostrophe and hyphen).
inline constexpr const char* kBadCodeText = "That code doesn't look right - check it (capital letters matter)";
std::string EndpointText(const Endpoint& ep);              // "a.b.c.d:port" (logs; and the peer in the Connected line, R2-I3)

// ---- STUN (RFC 5389 binding) ----
std::array<uint8_t, 20> StunRequest(const std::array<uint8_t, 12>& transaction);
bool IsStun(std::span<const uint8_t> datagram);  // >= 20 bytes and the magic cookie 21 12 A4 42 at bytes 4..7
// The mapped address of a binding success with this transaction id: XOR-MAPPED-ADDRESS, else MAPPED-ADDRESS (IPv4).
// The message length in the header bounds the attributes; bytes after it are ignored. A cut message, a binding
// error or request, another transaction id, an attribute whose length passes the message's end, a stray attribute
// header, an address attribute too short for IPv4, and a mapped address of 0.0.0.0 or port 0 are refused. An IPv6
// address attribute is skipped.
bool StunMapped(std::span<const uint8_t> response, const std::array<uint8_t, 12>& transaction, Endpoint* mapped);
enum class Nat : uint8_t { kNoAnswer, kOneAnswer, kCone, kSymmetric };
Nat ClassifyNat(std::span<const Endpoint> answers);  // mapped endpoints, one per STUN server that answered
// The Online tab's note under "Your code", exactly:
//   kNoAnswer  "Local network only (no answer from the STUN servers)"
//   kOneAnswer "Public address found (one STUN server answered)"
//   kCone      "Public address found"
//   kSymmetric "Your network changes ports per destination (symmetric NAT): players outside it may not reach you"
const char* NatNote(Nat nat);
// The connect-timeout text (spec 7), shown after EVERY timeout. Final review R2-I2: the likely causes come first, then
// the ask to check the code (fix round 1), then the ask to swap roles (router advice), then the relay sentence
// (port = the port of the code the joiner typed):
//   "Could not reach the host. Check that the host allows the game in Windows Firewall (Private AND Public networks)
//    and has UPnP or NAT-PMP on the router, or forward UDP <port> to the host's PC. Also check the code you entered (capital
//    letters matter). If it still fails, swap: you host, and the other player joins with your code. If all of that
//    is in place, a direct connection is not possible between your networks; relay arrives with lobbies."
// with " (Your network changes ports per destination.)" appended when this side is kSymmetric.
std::string ConnectTimeoutText(Nat nat, uint16_t port);

// ---- Connect-failure cases (connect-failure sentences design): what the joiner's lobby heard in one attempt ----
enum class ConnectCase : uint8_t { kNone, kOtherPort, kReachNoAnswer, kOwnAddress };  // design A, B, C, D
struct ConnectHeard {
  bool other_port = false;   // B: a lobby datagram from the code's address on another port (not a LAN answer)
  bool reach_out = false;    // C: a Reach-out datagram (kPunch) from exactly `target` (the code's, or a move's port)
  bool own_address = false;  // D: the joiner's mapped address equals the code's (ports ignored)
};
// !lan_answer && from.ip == target.ip && from.port != target.port
bool HostOtherPort(const Endpoint& from, const Endpoint& target, bool lan_answer);
// ---- Neighbour ports (melee roadmap 5 part 4). The idea is from Melee Unlocked (Hero88go), mu-net-protocol
// section 3 step 3: a router that rewrites the host's port usually picks one next to it, so the joiner also punches
// the code's address on the ports beside the code's port. ----
// Writes port+1, port+2, port+3, port-1 in that order into (*out)[0..n), skipping any outside 1..65535 (the sums are
// taken in int, so 65535+1 and 0-1 are refused, never wrapped), and returns n (0..4). (*out)[n..4) is not written.
int NeighbourPorts(uint16_t port, std::array<uint16_t, 4>* out);
// The joiner moves to the port a punch answer came from (once):
// is_punch && !moved && code_public && !(self && from == *self) && HostOtherPort(from, code, lan_answer).
// self = the lobby's own endpoint: the STUN mapping, else 127.0.0.1 under loopback, else the LAN address (an answer
// from it is our own datagram, never the host).
bool MoveOnPunch(bool is_punch, const Endpoint& from, const Endpoint& code, const std::optional<Endpoint>& self,
                 bool lan_answer, bool code_public, bool moved);
// mapped holds a value && mapped->ip == target.ip (ports ignored)
bool OwnAddress(const std::optional<Endpoint>& mapped, const Endpoint& target);
// The early sentence of a case, exactly (port = the port of the code typed); "" for kNone:
//   kOtherPort     "The host's game answered from a different port than its code says: the host's router changes the
//                   port. The host can turn on UPnP or NAT-PMP or forward UDP <port> to their PC, or swap: you host,
//                   and the host joins with your code."
//   kReachNoAnswer "The host's game reaches you, but what your game sends does not reach the host: the host's router
//                   or firewall drops it. The host can allow the game in Windows Firewall (Private AND Public
//                   networks), turn on UPnP or NAT-PMP, or forward UDP <port> to their PC."
//                  with " (Your network changes ports per destination.)" appended when nat is kSymmetric (kOtherPort
//                  and kOwnAddress never get it)
//   kOwnAddress    "The code holds your own internet address: the host is on your network, or behind the same internet
//                   provider address as you. On the same network the game finds the host by itself; if it does not,
//                   both players allow the game in Windows Firewall (Private networks). On different networks behind
//                   one provider address, a direct connection is not possible; relay arrives with lobbies."
std::string ConnectCaseText(ConnectCase c, Nat nat, uint16_t port);
// First of B (other_port), C (reach_out), D (own_address) that is set; kNone when none.
ConnectCase FinalCase(const ConnectHeard& h);
// The 90 s end text: FinalCase kNone -> ConnectTimeoutText(nat, port) (case A, unchanged); otherwise
// "Could not reach the host. " + ConnectCaseText(FinalCase(h), nat, port).
std::string ConnectFailText(const ConnectHeard& h, Nat nat, uint16_t port);
// The log word: "none", "other_port", "reach_no_answer", "own_address".
const char* ConnectCaseName(ConnectCase c);
// Design case E (the host's screen: a joiner's Reach-out arrived but its answers never did), exactly.
inline constexpr const char* kUnansweredJoinerText =
    "A player reached you, but your game's answers did not reach them: a router or firewall on the way drops them. "
    "Try turning off your VPN if it is running, ask them to allow the game in Windows Firewall (Private AND "
    "Public networks); or swap who the host is and you join them with their code.";

// ---- Router advice: what the router did for the host's port ----
enum class RouterOutcome : uint8_t { kOff, kWorking, kOpened, kBehindRouter, kOtherAddress, kNotOpened };
// What opened the port (PCP / NAT-PMP plan Task 4): the same four values as upnp::Method, which the lobby maps to this
// (np_rules stays free of np_upnp). kNone = nothing opened it, or not known.
enum class RouterMethod : uint8_t { kNone, kUpnp, kPcp, kNatPmp };
struct RouterFacts {
  bool upnp_on = false;          // net::Config::upnp (off: the setting, a loopback socket)
  bool asked = false;            // the lobby called upnp::MapAsync (Lobby::Impl::upnp_started)
  bool opened = false;           // upnp::Result::state == kOk
  bool failed = false;           // upnp::Result::state == kFailed
  bool behind_router = false;    // upnp::Result::behind_router
  std::string router_ip;         // upnp::Result::external_ip ("" when unknown); a copy, never a view of a temporary
  std::optional<Endpoint> stun;  // net::Stats::mapped (fresh answers only)
  // Carried for the Router line (RouterLine's method and outside_port); RouterOf does not read them
  RouterMethod method = RouterMethod::kNone;  // upnp::Result::method
  uint16_t outside_port = 0;                  // upnp::Result::external_port (0 = unknown)
};
// False inside any of the 18 reserved blocks of miniupnpc's third_party/miniupnpc/src/addr_is_reserved.c (0/8, 10/8,
// 100.64/10, 127/8, 169.254/16, 172.16/12, 192.0.0/24, 192.0.2/24, 192.31.196/24, 192.52.193/24, 192.88.99/24,
// 192.168/16, 192.175.48/24, 198.18/15, 198.51.100/24, 203.0.113/24, 224/4, 240/4); true otherwise. The list is
// written out in np_rules.cpp (no miniupnpc include: np_rules stays SDK- and library-free).
bool IsPublicIpv4(const std::array<uint8_t, 4>& ip);
// True only when router_ip is a whole dotted IPv4 address (the text from position 0 to its end, nothing around it),
// stun holds a value, both addresses are public and they differ. Ports are ignored.
bool DifferentPublicAddress(std::string_view router_ip, const std::optional<Endpoint>& stun);
// First match wins: !upnp_on -> kOff; !asked -> kWorking; failed -> kNotOpened; opened && behind_router ->
// kBehindRouter; opened && DifferentPublicAddress(router_ip, stun) -> kOtherAddress; opened -> kOpened; else kWorking.
RouterOutcome RouterOf(const RouterFacts& f);
// The log word: "off", "working", "opened", "behind_router", "other_address", "not_opened".
const char* RouterName(RouterOutcome o);
// The Online tab's Router line, exactly (design 4.7; P = the port in decimal, Q = outside_port in decimal; no address
// ever). Q is shown only for kPcp and kNatPmp, and only when outside_port != 0 && outside_port != port (UPnP's outside
// port is the requested one, so UPnP never shows it):
//   kOff          "Router: UPnP / NAT-PMP is off (setting)"
//   kWorking      "Router: asking it to open UDP P..."
//   kOpened       method kUpnp "Router: opened UDP P (UPnP)", kPcp "Router: opened UDP P (PCP)", kNatPmp
//                 "Router: opened UDP P (NAT-PMP)", kNone "Router: opened UDP P"; with Q:
//                 "Router: opened UDP P as outside port Q (PCP)" / "Router: opened UDP P as outside port Q (NAT-PMP)"
//   kBehindRouter "Router: opened UDP P, but another router or your internet provider sits in front of it"
//   kOtherAddress "Router: opened UDP P, but the game's traffic may leave through another address"
//   kNotOpened    "Router: did not open UDP P"
std::string RouterLine(RouterOutcome o, uint16_t port, RouterMethod method, uint16_t outside_port);
// The host's hint while it waits for a joiner (final review R2-I2; router advice), port = the lobby's own:
//   kOff, kWorking, kOpened:
//     "Give the other player your code; they join with it. If they cannot connect: allow the game in Windows Firewall
//      (Private AND Public networks), and use UPnP or NAT-PMP on the router, or forward UDP <port> to this PC."
//   kBehindRouter:
//     "Your router opened the port, but another router or your internet provider sits in front of it, so players
//      outside cannot reach you. Let the other player host, or ask for their code and press Reach out."
//   kOtherAddress:
//     "Your game's traffic may leave through a different address than your router's (a VPN, or a second internet
//      connection). Turn the VPN off for the game, or let the other player host."
//   kNotOpened:
//     "Your router did not open the port. Turn on UPnP or NAT-PMP, forward UDP <port> to this PC, or let the other
//      player host / use Reach out."
std::string HostWaitingHint(uint16_t port, RouterOutcome o);

// ---- Input delay and pacing (spec 5) ----
// retail: no QoS -> 10; <= 33 ms -> 2; >= 266 ms -> 10; else
// floor((rtt*2997 + 199999) / 100000) (9 at 266, 10 from 267, so retail's own 10 at 266 is a jump); then clamped 1..8,
// which makes everything from 234 ms up 8. Here: < 0 (no measurement) -> 10; 0..33 -> 2; else the formula; clamped.
int DelayFromRtt(int rtt_ms);
// The Auto pick of a DOA ONLINE room match (release design item 7, the delay rule's A): extends the send-before-wait
// step table up to kRoomAutoDelayMax (10, the retail game's own maximum delay: rpo_match.h kStartDelayMax), while
// Direct Netplay (DelayFromRtt) and the shared Manual slider (kManualDelayMax) remain capped at 8 for GekkoNet.
// kRoomAutoOffset is the frames added so a match at Auto keeps full speed (match-wait Task 9 Step 4: 0).
inline constexpr int kRoomAutoOffset = 0;
inline constexpr int kRoomAutoDelayMax = 10;
int RoomAutoDelay(int rtt_ms, int offset = kRoomAutoOffset);
// The Manual input delay range of both online modes (DOA4 Online and DOA ONLINE rooms): 1-8.
inline constexpr int kManualDelayMin = 1;
inline constexpr int kManualDelayMax = 8;
// frames_ahead = gekko_frames_ahead() as GekkoNet gives it (averaged over 26 frames and already halved, backend.cpp:
// 1545-1562; controller ruling F5): 0 below 1.0, else min(1000, lround(frames_ahead * 16667 / 60)) - that frame
// count spread over 60 frames
int PacerExtraUs(float frames_ahead);
// Frame-period floor pacer for rollback sessions:
// Measuring elapsed wall time since the previous frame completed prevents both the 8-chunk audio queue and
// post-Alt+Tab catch-up bursts from running frames faster than 60 fps and swallowing pacer sleeps.
//  - Below kRbPacerMinAhead (0.5 frames ahead, and in menus as an anti-burst floor): kRbFrameFloorUs (15,500 us,
//    ~64.5 fps) so 60 / 59.94 Hz VSync never misses a vblank while still capping fast-forward catch-up bursts.
//  - At >= 0.5 frames ahead during active fights: kRbFrameUs (16,667 us) + min(2000, lround(frames_ahead * 500)),
//    smoothly pacing at 59.1..53.6 fps until frames_ahead settles back below 0.5 (works with vsync on or off).
inline constexpr int kRbFrameUs = 16667;
inline constexpr int kRbFrameFloorUs = 15500;
inline constexpr int kRbPacerMaxExtraUs = 2000;
inline constexpr float kRbPacerMinAhead = 0.5f;
int RbTargetFrameUs(float frames_ahead);
// Rollback-mode dynamic input delay outside active fights: rollback sessions switch to lockstep (window 0) in menus,
// character select, and victory screens, where a low fight delay (e.g. 1 frame at 120 ms RTT) would throttle menus to
// ~30 fps. Outside fights (and once all fight frames are confirmed), raise local delay to RTT-safe lockstep delay
// [base_delay, 8] with 1-frame downward hysteresis in *cur_menu_delay; drop immediately back to base_delay in fights.
uint8_t RollbackMenuDelay(uint8_t base_delay, bool fight_or_unconfirmed, float ping_ms, uint8_t* cur_menu_delay);
// The same for a rollback match in a DOA ONLINE room: how many ticks ahead of the tick being played this copy sends its own
// input. In the fight, and while a tick is unconfirmed: match_delay (0..10), and *cur = 0. Outside it at least what a
// scene that waits for the other copies needs at this ping (RoomAutoDelay of the p90 ping, up to 10): up at once, down
// only by more than one step. ping_ms < 0 (no measurement): *cur as it is, never below match_delay.
int RoomSceneLead(int match_delay, bool fight_or_unconfirmed, int ping_ms, int* cur);

// Rollback-mode Auto input delay from measured ping (RTT ms): accounts for ~15 ms lobby-to-fight RTT rise so both
// fast and slower/Proton peers hold a locked 60 fps while still saving 1-3 frames vs lockstep
// (0f <=30 ms, 1f <=55 ms, 2f <=100 ms, 3f <=155 ms, 4f <=180 ms, 5f <=215 ms, 6f <=250 ms, 7f >250 ms; 2f when
// unmeasured).
int RollbackDelayFromRtt(int rtt_ms);
// The largest ping for 0 frames. The intro, the breaks and the winner scene no longer set it: each copy sends further
// ahead there (RoomSceneLead; RollbackMenuDelay in a direct match). What is left is how far back a correction goes in the
// fight. Matches on 2026-12-25 at 0 frames: 60 in the fight and 2 frames at most at 16, 20, 24 and 28 ms of ping; 3 frames
// at 32 ms, and 59 to 60, beside a build on the same PC (1 frame at most with a delay of 1 at 24 ms).
inline constexpr int kRollbackZeroDelayMaxMs = 30;
// The same from a median and a p90 ping: 0 frames only when the p90 is inside the limit too (a negative one is not).
int RollbackDelayFromPing(int median_ms, int p90_ms);

// True when a rollback session should predict/roll back: in an active fight round (fight_state == 2) AND past the
// pre-fight CRI loading / intro phase (fight_phase >= 2; phase 1 still streams stage/character assets via CRI).
inline constexpr uint8_t kRbFightRoundState = 2;
inline constexpr uint8_t kRbFightPhaseActiveMin = 2;
bool RollbackFightActive(uint8_t fight_state, uint8_t fight_phase);

// Mid-fight CRI async file-load state (sub_82401CD8 / sub_82402600 / sub_824026E8):
//   0x830B5378  u8    async file queue busy flag (non-zero while a request is active)
//   0x830B537D  u8    async file queue slot 0 state (0xFF empty, 0xFE queued before open, 0 reading)
//   0x830B679C  be32  single async reader slot's open CRI ADXF handle pointer (0x835978A0.. or 0)
// CRI ADXF/ADXSTM/cvFs globals (0x835978A0+) live outside the savestate range, so mid-fight tier streaming
// (e.g. Temple stairs files 610/611) must run in lockstep and unwind any handle opened on a speculative frame.
inline constexpr uint32_t kAsyncFileQueueBusyAddr = 0x830B5378u;
inline constexpr uint32_t kAsyncFileSlot0StateAddr = 0x830B537Du;
inline constexpr uint32_t kAsyncReaderHandleAddr = 0x830B679Cu;
inline constexpr uint8_t kAsyncFileSlotEmpty = 0xFFu;
bool RollbackAsyncLoadActive(uint8_t queue_busy, uint8_t slot0_state, uint32_t adxf_handle, bool loader_pending);
bool RollbackPredictionAllowed(uint8_t fight_state, uint8_t fight_phase, bool async_load_active);
bool ShouldCloseSpeculativeAdxf(uint32_t pre_load_adxf, uint32_t post_load_adxf);
bool ShouldStepAdxfDuringHold(bool cri_ready, uint32_t adxf_handle);

// Normalizes analog pad axes before GekkoNet input comparison in rollback sessions using DOA4's exact Ghidra-verified
// deadzones (pad_mgr +0xD12..+0xD16: left thumb 7849, right thumb 8689, trigger 30) so resting stick drift never
// triggers false rollbacks. When snap_sticks is true (active fight), snaps outside-deadzone sticks to DOA4's exact
// 8-way octant (FUN_827755e8 tan(22.5 deg) / tan(67.5 deg) boundaries) and triggers >30 to 255.
inline constexpr int16_t kPadLeftThumbDeadzone = 7849;
inline constexpr int16_t kPadRightThumbDeadzone = 8689;
inline constexpr uint8_t kPadTriggerThreshold = 30;
void NormalizeRollbackPadAxes(uint8_t* lt, uint8_t* rt, int16_t* lx, int16_t* ly, int16_t* rx, int16_t* ry,
                              bool snap_sticks);

// Vibration in a private match. The game's users 0 and 1 are the two players' slots there, while this PC's pad is always
// its user 0. Returns the pad that gets the vibration the game sends to `user`, or -1 for none: the other player's, a port
// without a player, and every frame a rollback runs again (its last one is followed by the real frame's own).
int RumblePad(int user, int local_slot, bool resim);

// ---- Release channel (DOA2U release_channel.c) ----
// A tag is "<channel>-v<a.b.c>"; each number has at most 9 digits.
bool ParseVersion(std::string_view tag, std::array<int, 3>* out);  // "netplay-v1.2.3", "v1.2.3", "1.2.3"
int CompareVersions(std::string_view a, std::string_view b);       // <0, 0, >0; an unparsable tag sorts lowest
bool IsDevBuild(std::string_view tag);                             // a self-built game: an unparsable tag ("dev"); 0.3.0 is a release
struct ReleasePick {
  std::string tag;
  std::map<std::string, std::string> asset_urls;      // required assets (name -> browser_download_url)
  std::map<std::string, std::string> all_asset_urls;  // every valid asset of the picked release
};
// From GitHub's GET /repos/<owner>/<repo>/releases JSON (any order): the highest non-draft release whose tag is
// "<channel>-v<a.b.c>" and which has every required asset (by exact name). The pick's asset_urls holds exactly the
// required assets, each name -> its browser_download_url. The text must be a complete JSON array of releases;
// strings with escape sequences are not read (a release whose tag or required asset needs one is skipped).
bool PickRelease(std::string_view json, std::string_view channel, std::span<const std::string_view> required,
                 ReleasePick* out);
// Who is older, who updates, where. `theirs` may be "" (a game that sent no release tag); a tag that is not a
// version ("dev", a local build) is a self-built game. Tags of two channels (alpha-v0.3.0 / netplay-v1.0.9): the one on
// the retired "netplay" channel is the older game whatever its numbers, and both full tags are shown. The self-built and
// the same-version texts also name the Windows / native Linux pair, which never shares a build id (text only; neither
// side knows the other's platform).
// by_launcher (RecompLauncher, issue #27): the text is shown to THIS player and RecompLauncher updates their game, so the
// two remedies that tell this player to press Check for Updates (a self-built exe on this side; this side has the older
// release) name the launcher instead: "(update in RecompLauncher)" and "close the game and update it in RecompLauncher.".
// Every other text is the same either way. A text SENT to the other player (Judge's, for Welcome.text) passes false.
std::string MismatchAdvice(std::string_view mine, std::string_view theirs, bool by_launcher = false);

// ---- Handshake verdict (host side) ----
struct Identity { uint64_t build = 0; std::string release; std::string files; };  // build 0 = unreadable
struct Verdict { wire::Refusal refusal = wire::Refusal::kNone; std::string text; };
// busy -> kBusy; a build of 0 on either side -> kBuild ("One game could not read its own build - reinstall it from
// the newest release.") - an unreadable build agrees with nothing, itself included; builds differ -> kBuild with
// MismatchAdvice; a files text with no group at all on either side -> kFiles ("The game files could not be read on
// the host / the joiner / either side."); files differ -> kFiles naming the groups. MismatchAdvice is called as
// (host.release, joiner.release). The release tags are advice only: the same build and files under another tag agree.
Verdict Judge(const Identity& host, const Identity& joiner, bool host_busy);
// Names, sorted: a group whose value differs or is missing on one side, and every group whose value is "unreadable"
// or "missing" on either side (np_files: an unreadable or missing group agrees with nothing, itself included). A text is "name=value" lines: the name ends at
// the first '=', blank lines are skipped, a line without '=' is a group with an empty value. A name that appears
// twice in one text is not valid (np_files writes each group once); which value counts is unspecified.
std::vector<std::string> DifferingGroups(std::string_view files_a, std::string_view files_b);

// ---- Swimsuits in a session (spec "Online") ----
// mine, theirs: the two players' import checksums (suits::ImportChecksum), empty without an import. kNone: neither has one:
// today's session, nothing applied. kSame: the same import. kMixed: one has none, or they differ. A difference is never a
// refusal. The values travel in the hand-off (np_handoff.h).
enum class SuitSession : uint8_t { kNone = 0, kSame = 1, kMixed = 2 };
SuitSession SuitSessionOf(std::string_view mine, std::string_view theirs);
const char* SuitSessionName(SuitSession s);  // "none", "same", "mixed": the log's and the recording's word
// The lobby's status line, from this side: "Swimsuits: neither player", "Swimsuits: both", "Swimsuits: only you",
// "Swimsuits: only the other player", "Swimsuits: both, from different imports".
std::string SuitStatusText(std::string_view mine, std::string_view theirs);
// A session process knows the hand-off's state only.
std::string SuitStatusText(SuitSession s);

// Deterministic cross-OS release build identity key for official CI releases: returns
// "release\n<tag>\n<port_commit>\n<sdk_commit>\n" when tag is non-empty and not "dev" and both commits are
// 7..40 lowercase hex digits; otherwise returns empty (caller falls back to hashing local binary files).
std::string ReleaseBuildIdentityKey(std::string_view tag, std::string_view port_commit, std::string_view sdk_commit);

}  // namespace doa4::np::rules
