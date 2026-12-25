// Real online, milestone 1: the game's client of the server's request side (WIRE.md W1, TCP; plan Task 10).
//
// One Client per process. Start() runs the sign-in (HELLO, CHALLENGE checked against the built-in server key,
// SIGNIN with has_fp 0 (plan D24), WELCOME or REFUSE) on the client's own thread and blocks the caller for at most
// ClientConfig::signin_wait_ms. After a good sign-in the thread keeps the connection: it sends the game's requests,
// matches replies to tickets by `req` (= the request frame's seq), keeps pushes (MEMBERS, ROOM_GONE), answers the
// server's PING with PONG, sends its own PING after keepalive_ms with no frame sent (WIRE.md W4) and, once per
// silence, after keepalive_ms with no frame received (ruling R74: reply-less Posts such as RTT_REPORT keep the send
// side busy while the server, which PINGs only when it has received nothing, stays quiet), and on a lost
// connection signs in again after reconnect_ms[0], [1], [2], then every reconnect_ms[3].
//
// Rules (plan Task 10, controller rulings in the task brief):
// - A failed FIRST sign-in (kNoAnswer, kRefused, kBadServer) ends the thread: this start is offline (design 7.4,
//   "going online needs a restart"), EXCEPT a REFUSE with code 3 (server full, too many new players; server limits
//   Task 11, design 5.4b): Start still returns the refusal at once, and the thread then retries on the reconnect
//   schedule until a WELCOME (room_now() holds its number, ClientConfig::on_room_now is called, the thread ends;
//   nothing of that sign-in is adopted: link() stays kDown, signins() 0, no udp ticket), a permanent code (1, 2, 4, 5:
//   last_refuse(), counted in errors), or Stop. QueueStatsWrite refuses and tickets fail meanwhile. The start stays
//   offline either way. An empty ClientConfig::host means "no built-in server": kNoAnswer at once, no
//   connection attempt, no thread. So does an all-zero ClientConfig::server_key (review C1: the zero key is "no key
//   given", and Ed25519 accepts a forged signature against it), with the line "no server key: this start is offline".
// - A WELCOME whose number is not rpo_addr.h ValidNumber, or whose xuid is not XuidOf(number) (WIRE.md W3), is
//   kBadServer (review C2): nothing of it is adopted.
// - link() is kReplaced exactly when a REPLACED frame (52) arrived; the thread then stops. A close without it is a
//   loss (kDown, then the reconnect schedule).
// - A re-sign-in whose WELCOME carries another number than the first sign-in's is refused: the connection is
//   closed, link() stays kDown, the number is not adopted, counters().errors rises and is logged, and the thread
//   stops retrying.
// - A REFUSE on a RE-sign-in with a permanent code (1 build not served, 2 name refused, 4 bad proof, 5 proto) stops
//   the retrying (rulings R71, R74): link() stays kDown, last_refuse() holds the code and the sanitised text,
//   counters().errors rises and is logged with the code. A REFUSE with any other code (3 server full, and 0 or 6-255,
//   which are not known to be permanent) and a bad CHALLENGE on a re-sign-in are failed attempts: the schedule goes
//   on. last_refuse() is the latest REFUSE since the latest accepted WELCOME: each accepted WELCOME clears it.
// - No frame from the server for recv_idle_ms (60 s, WIRE.md W4's idle limit; a live server answers our PING and
//   PINGs itself after 20 s with nothing received) is a loss: tickets fail and the reconnect schedule starts.
// - Seqs restart on each connection: a ticket from an earlier connection never removes a live ticket's seq mapping.
// - Tickets: Submit returns a ticket (0 when 64 tickets are held and not yet taken). A ticket fails (Take gives
//   kFailed) after request_limit_ms from its Submit, at a lost connection (queued or sent), when it was submitted
//   while the link was not up, when its body is refused before sending (an empty body for a type whose WIRE.md body
//   is not empty, a body the codec does not decode, a type that is not a request with a reply: counted in
//   encode_failures), and for an unknown or already taken ticket. A reply after the ticket failed is dropped.
//   A reply's type is the one WIRE.md's reply column names, or ACK for ANY request: the server answers a request
//   over its rate with ACK status 7 (reqside/serve.go dispatch).
// - A ticket replied or failed and not taken within 2 x request_limit_ms after it became so is dropped (ruling R70,
//   counters().tickets_expired; Take then gives kFailed), so a consumer that drops tickets cannot hold the 64 slots
//   for good. Expired tickets are dropped at the next Submit or Post.
// - Post sends a request without a ticket; its reply (if any) is dropped on arrival, a non-zero ACK status counted.
// - PING and PONG never reach the game.
// - REFUSE text: cut to 120 bytes, every byte outside 0x20-0x7E replaced by '?' (SanitiseRefuseText).
// - IPv4 only: host is an IPv4 literal or a name resolved to AF_INET.
// - Every socket call has a time limit; the socket is non-blocking and driven by select/poll on the client's
//   thread, which keeps reading while it has bytes to send (ruling R16). Stop() ends the thread within 1 s.
// - Locks: one mutex guards every member the game thread reads; Submit, Post, Take, Ready, TakeMembers,
//   TakeRoomGone and the getters hold it only to move data. The thread never holds it across a socket call.
// - The client never writes the identity file and never logs an address.
//
// Stats writes (plan Task 16a, ruling R125, PR-16a). ClientConfig::outbox (null = no stats sending) is the unsent file
// (rpo_unsent.h), filed and read by the client's thread only once Start runs. QueueStatsWrite(body) hands a
// STATS_WRITE body over (any thread; the body must decode as one): false with no outbox, once the client thread has
// ended (after REPLACED, a permanent REFUSE, a re-sign-in with another number, a failed first sign-in (and while the
// room-now retry after a code-3 refusal runs), Stop) or before
// it started, or for a body that does not decode (counted in encode_failures). The thread files every handed-over body
// (outbox->Append, outside mu_) at its next wake whatever the link state: a hand-over wakes the reconnect wait (the
// wait still lasts its full time), every 10 ms wait slice of a sign-in handshake files them (fix round 1, F2; the one
// exception is the resolve of a host NAME, a single blocking OS call), and the thread files what is left when it ends.
// An Append the outbox refuses (full) is counted in stats_full and logged (fix round 1, G2). While the link is up it sends the
// outbox's writes ONE AT A TIME, oldest first (All().front()), as its own frames (no ticket: kMaxTickets and Take are
// untouched), the next only after the previous got its ACK:
//   ACK 0 or 1        -> outbox->Acked(write_id), counted stats_acked;
//   ACK 2             -> outbox->Acked, counted stats_refused, one log line (D18: never resent);
//   ACK 7             -> the same write again after stats_retry_ms, counted stats_rate;
//   any other status  -> handled as 2 (a STATS_WRITE has no other WIRE.md answer; never resent for ever);
//   another reply type for its seq, or no ACK within request_limit_ms while the link is up -> the same write again;
//   a loss            -> from the oldest again after the next sign-in (the first sign-in too: an earlier run's records
//                        go first).
// A front record that does not decode as a STATS_WRITE (a file written by another version) is dropped from the outbox
// (Acked by its first 16 bytes), counted in encode_failures and logged. stats_sent counts every STATS_WRITE frame,
// stats_resent those whose write had been sent before by this client.
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "rpo_crypto.h"
#include "rpo_identity.h"
#include "rpo_wire.h"

namespace doa4::rpo {

using Log = std::function<void(const std::string&)>;

// The unsent stats writes as the client uses them (rpo_unsent.h Unsent implements it). Called on the client's thread
// only (after Start), never with the client's mutex held.
class StatsOutbox {
 public:
  virtual ~StatsOutbox() = default;
  virtual bool Append(std::span<const uint8_t> body) = 0;              // false: not kept (full or not a body)
  virtual void Acked(std::span<const uint8_t, 16> write_id) = 0;      // removes the oldest record with that write_id
  virtual std::vector<std::vector<uint8_t>> All() const = 0;          // every record, oldest first
};

struct ClientConfig {
  std::string host;  // IPv4 literal or a name resolved to IPv4; empty = no built-in server
  uint16_t port = 0;
  crypto::Key32 server_key{};  // the server's Ed25519 public key (verifies CHALLENGE)
  std::string build_id;
  uint32_t signin_wait_ms = 4000;
  uint32_t request_limit_ms = 8000;
  // Timing seams (ruling PR-G5); the defaults are the plan's values.
  uint32_t keepalive_ms = 20000;  // WIRE.md W4: PING after this long with no frame sent, or none received (R74)
  std::array<uint32_t, 4> reconnect_ms = {1000, 2000, 4000, 8000};  // the last one repeats
  uint32_t recv_idle_ms = 60000;  // WIRE.md W4: no frame from the server this long = a loss
  // Task 16a (R125): the unsent stats writes (null = no stats sending) and the wait before a write answered ACK 7 is
  // sent again.
  StatsOutbox* outbox = nullptr;
  uint32_t stats_retry_ms = 1000;
  // Server limits Task 11 (design 5.4b): called with the number of the WELCOME the room-now retry got (see the header
  // comment: after a first sign-in refused with code 3). Called at most once, on the client's thread, after the
  // room-now connection is closed, with no lock of the client held. Empty = none.
  std::function<void(uint32_t number)> on_room_now;
  // Custom costumes (kProto = 2): opaque local catalog bytes (<= wire::kMaxCatalog) uploaded via CATALOG_SET right
  // after WELCOME on initial sign-in and every reconnect. Empty = nothing uploaded until SetLocalCatalog is called.
  std::vector<uint8_t> initial_catalog;
  // Server promos: optional callback invoked on the client thread (with no client lock held) whenever a PROMOS reply
  // is decoded.
  std::function<void(const wire::Promos&)> on_promos;
  // Economy state (kProto = 3): optional callback invoked on the client thread (with no client lock held) whenever a
  // valid ECONOMY_STATE reply or push is decoded.
  std::function<void(const wire::EconomyState&)> on_economy_state;
  // Match attestation / room bonus (kProto = 3): optional callback invoked on the client thread (with no client lock
  // held) whenever an unsolicited MATCH_SETTLED frame is decoded. When unset, frames queue for TakeMatchSettled().
  std::function<void(const wire::MatchSettled&)> on_match_settled;
  // Friends, presence, and invites (types 80..93): optional callbacks invoked on the client thread (with no client
  // lock held). When on_friends_state is set, FRIENDS_SYNC is sent automatically right after WELCOME on initial
  // sign-in and every reconnect.
  std::function<void(const wire::FriendsState&)> on_friends_state;
  std::function<void(const wire::FriendPresencePush&)> on_friend_presence;
  std::function<void(const wire::FriendEventPush&)> on_friend_event;
  std::function<void(const wire::FriendInvitePush&)> on_friend_invite;
  // Connection type (kProto = 3): optional detector called on the client thread (outside mu_) right after each
  // accepted TCP WELCOME with the server's IPv4 address (host order) and port; returns wire::kConnUnknown..kConnWifi.
  // When set, CONN_TYPE_SET (type 94) is posted automatically after WELCOME on initial sign-in and every reconnect.
  std::function<uint8_t(uint32_t ipv4_host_order, uint16_t port)> detect_conn_type;
};

struct Refusal {  // the latest REFUSE (code 0 and an empty text = none)
  uint8_t code = 0;
  std::string text;  // sanitised
};

// The REFUSE codes that stop the client's retrying (1 build, 2 name, 4 proof, 5 proto).
bool PermanentRefuseCode(uint8_t rc);

struct SignIn {
  enum class Result { kOk, kNoAnswer, kRefused, kBadServer } result = Result::kNoAnswer;
  uint8_t refuse_code = 0;
  std::string refuse_text;  // sanitised
  uint32_t number = 0;
  uint64_t xuid = 0;
  std::array<uint8_t, 16> udp_ticket{};
  uint16_t udp_port = 0;
  std::vector<wire::View> views;
};

struct ClientCounters {
  uint32_t losses = 0;           // signed-in connections lost (closed, bad frame, bad mac/seq/len, malformed body)
  uint32_t errors = 0;           // counted errors (a re-sign-in WELCOME with another number; a permanent REFUSE
                                 // code 1, 2, 4 or 5 on a re-sign-in, or on the room-now retry)
  uint32_t encode_failures = 0;  // requests refused before sending (see the header comment)
  uint32_t post_replies = 0;     // replies to Posts (dropped)
  uint32_t post_nonzero = 0;     // of those, an ACK whose status is not 0
  uint32_t pings_sent = 0;       // keep-alive PINGs
  uint32_t pongs_received = 0;   // PONGs (never handed to the game)
  uint32_t pongs_sent = 0;       // answers to the server's PING
  uint32_t late_replies = 0;     // replies whose ticket had failed or is unknown (dropped)
  uint32_t push_drops = 0;       // pushes dropped because 16 were unread
  uint32_t signin_attempts = 0;  // sign-in attempts after a loss, or after a first sign-in refused with code 3
  uint32_t tickets_expired = 0;  // tickets replied or failed and not taken in time (R70)
  uint32_t idle_losses = 0;      // of the losses, those from recv_idle_ms with no frame
  // Task 16a: stats writes (see the header comment)
  uint32_t stats_sent = 0;     // STATS_WRITE frames sent
  uint32_t stats_acked = 0;    // ACK 0 or 1
  uint32_t stats_refused = 0;  // ACK 2 (or a status WIRE.md does not give a STATS_WRITE): dropped for good
  uint32_t stats_rate = 0;     // ACK 7
  uint32_t stats_resent = 0;   // of the sent, writes this client had sent before
  uint32_t stats_full = 0;     // fix round 1 (G2): hand-overs the outbox refused (Append false: full)
};

// WIRE.md W1 REFUSE text as shown: at most 120 bytes, bytes outside 0x20-0x7E become '?'.
std::string SanitiseRefuseText(std::string_view text);

class Client {
 public:
  enum class Poll { kWaiting, kReply, kFailed };
  enum class Link { kUp, kDown, kReplaced };

  static constexpr size_t kMaxTickets = 64;
  static constexpr size_t kMaxPushes = 16;
  static constexpr size_t kMaxCatalogPushes = 64;

  Client() = default;
  ~Client();
  Client(const Client&) = delete;
  Client& operator=(const Client&) = delete;

  SignIn Start(const ClientConfig& config, const Identity& identity, Log log);
  void Stop();

  uint32_t Submit(uint8_t type, std::vector<uint8_t> body);
  void Post(uint8_t type, std::vector<uint8_t> body);
  Poll Take(uint32_t ticket, uint8_t* type, std::vector<uint8_t>* body);
  bool Ready(uint32_t ticket) const;
  // Non-destructive status peek for a settled kTypeRoomJoined or kTypeAck reply (std::nullopt if waiting, failed,
  // expired, missing, or another reply type). Optionally outputs the reply wire type in `*out_type`.
  std::optional<uint8_t> PeekReplyStatus(uint32_t ticket, uint8_t* out_type = nullptr) const;
  bool TakeMembers(wire::Members* out);
  bool TakeMemberCatalog(wire::MemberCatalog* out);
  bool TakeRoomGone(wire::RoomGone* out);
  bool TakeMatchSettled(wire::MatchSettled* out);
  // Custom costumes: updates the stored opaque local catalog (<= wire::kMaxCatalog; larger inputs increment
  // encode_failures and leave the stored catalog unchanged). Sends CATALOG_SET immediately when link() == kUp, and
  // uploads it right after WELCOME on every reconnect.
  void SetLocalCatalog(std::vector<uint8_t> bytes);
  // Server promos: encodes wire::PromoClaim{id, stage, lobby_id} and tracks it for durable delivery (deduplicated by
  // (id, stage, lobby_id)). Sent when link() == kUp and resent after WELCOME / reconnect before PROMO_LIST until
  // acknowledged with ACK StatusOk (0) or StatusInvalid (2). Does nothing if encoding fails (empty body).
  void ClaimPromo(std::string_view id, uint8_t stage, uint8_t lobby_id = 0);
  void SendPromoClaim(std::string_view id, uint8_t stage, uint8_t lobby_id = 0);
  bool SyncPromoClaim(std::string_view id, uint8_t stage, uint8_t lobby_id,
                      std::chrono::milliseconds timeout = std::chrono::milliseconds(3000));
  bool SendPromoPresentClaim(const wire::PromoPresentClaim& msg,
                             std::chrono::milliseconds timeout = std::chrono::milliseconds(3000));
  bool PostPromoPresentClaim(const wire::PromoPresentClaim& msg);
  // Match attestation and server-authoritative economy (kProto = 3).
  bool SendMatchStart(const wire::MatchStart& msg);
  bool SendMatchStartEx(const wire::MatchStartEx& msg);
  bool SendMatchResult(const wire::MatchResult& msg);
  bool SendRoomBonusClaim(const wire::RoomBonusClaim& msg);
  bool SendEconomyMigrate(const wire::EconomyMigrate& msg);
  bool SendEconomyEquip(const wire::EconomyEquip& msg);
  bool SendRttReport(const wire::RttReport& msg);
  std::optional<wire::EconomyState> SyncEconomyBuy(
      const wire::EconomyBuy& msg, std::chrono::milliseconds timeout = std::chrono::milliseconds(3000));
  std::optional<wire::EconomyState> SyncEconomyMilestone(
      const wire::EconomyMilestone& msg, std::chrono::milliseconds timeout = std::chrono::milliseconds(3000));
  // Task 16a: hands a STATS_WRITE body to the client's thread (see the header comment).
  bool QueueStatsWrite(std::vector<uint8_t> body);

  Link link() const;
  uint32_t signins() const;
  std::array<uint8_t, 16> udp_ticket() const;
  // The IPv4 address (a.b.c.d, network order) and port of the latest successful TCP connect, set at each one; false
  // before any. The room carrier sends to the same address and port (WIRE.md W2; ruling R89): no second lookup.
  bool server_address(std::array<uint8_t, 4>* ip, uint16_t* port) const;
  ClientCounters counters() const;
  // The latest REFUSE (first sign-in or re-sign-in) since the latest accepted WELCOME, which clears it (code 0 and an
  // empty text = none; a REFUSE carrying code 0 keeps its text).
  Refusal last_refuse() const;
  // Server limits Task 11: the number of a WELCOME the room-now retry (after a first sign-in refused with code 3) got;
  // nullopt otherwise. Nothing of that sign-in is adopted: the start stays offline.
  std::optional<uint32_t> room_now() const;
  bool ThreadRunning() const;  // for tests: the client thread has started and not yet ended

 private:
  using Clock = std::chrono::steady_clock;
  struct Conn;
  enum class End { kStop, kLost, kReplaced };
  enum class TState { kQueued, kSent, kReply, kFailed };
  struct Ticket {
    TState state = TState::kQueued;
    Clock::time_point deadline{};
    Clock::time_point ready_at{};  // when it became kReply or kFailed (R70 expiry)
    uint32_t seq = 0;  // the request frame's seq once sent
    uint8_t type = 0;  // request type, then reply type
    std::vector<uint8_t> body;
  };
  struct Out {
    uint32_t ticket = 0;   // 0 = a Post or SyncWait
    uint32_t sync_id = 0;  // non-zero = synchronous bounded waiter key in sync_waits_
    uint8_t type = 0;
    std::vector<uint8_t> body;
  };
  struct PendingPromoClaim {
    std::string id;
    uint8_t stage = 0;
    uint8_t lobby_id = 0;
    std::vector<uint8_t> body;
    uint32_t inflight_seq = 0;  // 0 = not yet sent on the current connection
    Clock::time_point due_at{};
  };
  struct SyncWait {
    uint8_t type = 0;
    uint32_t seq = 0;
    bool done = false;
    bool ok = false;
    std::optional<wire::EconomyState> economy;
  };

  void Run();
  bool ReconnectWait(size_t attempt);  // the reconnect schedule's wait before an attempt; false: Stop (no attempt)
  void RoomNowRetry();                 // Task 11: after a first sign-in refused with code 3 (the caller ends it)
  SignIn Handshake(Conn* c, Clock::time_point deadline);
  End Serve(Conn* c);
  bool HandleFrame(Conn* c, std::span<const uint8_t> frame, End* end);
  bool QueueFrame(Conn* c, uint8_t type, std::span<const uint8_t> body);
  void FailWaitingLocked();
  void QueueAutoRequestsLocked();
  void ExpireLocked(Clock::time_point now);
  void EraseSeqLocked(uint32_t ticket, uint32_t seq);
  void Say(const std::string& line) const;
  uint32_t Enqueue(uint8_t type, std::vector<uint8_t> body, bool post);
  bool SendEncodedPost(uint8_t type, std::vector<uint8_t> body);
  std::optional<std::shared_ptr<SyncWait>> SyncRoundTrip(uint8_t type, std::vector<uint8_t> body,
                                                         std::chrono::milliseconds timeout);
  // Task 16a, the client's thread only (no lock: only that thread reads or writes the stats_* members below)
  void FileHandOvers();                       // moves stats_in_ to the outbox (outside mu_)
  void StatsStep(Conn* c);                     // sends the oldest write when none is in flight and it is due
  bool StatsAck(uint8_t type, std::span<const uint8_t> body);  // a reply to the write in flight; false: not it
  void EndThread();                            // thread_running_ false (under mu_), then the hand-overs left are filed

  // the client's thread only
  bool stats_inflight_ = false;
  uint32_t stats_seq_ = 0;
  Clock::time_point stats_sent_at_{};
  Clock::time_point stats_due_{};          // ACK 7: not before this
  std::array<uint8_t, 16> stats_front_id_{};
  bool stats_front_sent_ = false;          // the front write was sent before by this client (a resend counts)

  ClientConfig cfg_;
  Identity id_;
  Log log_;
  Clock::time_point start_deadline_{};
  bool net_ = false;
  std::thread thread_;
  std::atomic<bool> stop_{false};

  mutable std::mutex mu_;  // guards everything below
  std::condition_variable cv_;
  std::condition_variable sync_cv_;
  bool started_ = false;
  bool gave_up_ = false;  // Start returned kNoAnswer at its deadline
  bool thread_running_ = false;
  std::optional<SignIn> first_;
  bool retry_first_ = false;          // Task 11: set with first_ when it is a REFUSE with code 3; never cleared
  std::optional<uint32_t> room_now_;  // Task 11: the room-now retry's WELCOME number
  Link link_ = Link::kDown;
  uint32_t signins_ = 0;
  uint32_t first_number_ = 0;
  std::array<uint8_t, 16> udp_ticket_{};
  bool has_server_address_ = false;
  std::array<uint8_t, 4> server_ip_{};
  uint16_t server_port_ = 0;
  Refusal last_refuse_;
  ClientCounters counters_;
  uint32_t next_ticket_ = 1;
  std::map<uint32_t, Ticket> tickets_;
  std::map<uint32_t, uint32_t> seq_to_ticket_;
  std::deque<uint32_t> post_seqs_;  // seqs of Posts that get a reply (at most kMaxPostSeqs kept)
  std::deque<Out> out_;
  std::deque<wire::Members> members_;
  std::deque<wire::MemberCatalog> member_catalogs_;
  std::deque<wire::RoomGone> gone_;
  std::deque<wire::MatchSettled> match_settled_;
  std::deque<std::vector<uint8_t>> stats_in_;  // Task 16a: bodies handed over by QueueStatsWrite, not yet filed
  std::vector<uint8_t> local_catalog_;
  bool has_local_catalog_ = false;
  uint8_t local_conn_type_ = wire::kConnUnknown;
  std::vector<PendingPromoClaim> pending_promo_claims_;
  uint32_t next_sync_id_ = 1;
  std::map<uint32_t, std::shared_ptr<SyncWait>> sync_waits_;
  std::map<uint32_t, uint32_t> seq_to_sync_;
};

}  // namespace doa4::rpo
