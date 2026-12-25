// A fake of the real-online server's request side (WIRE.md W1) for host tests: a loopback TCP listener on
// 127.0.0.1:0 that speaks WIRE.md through rpo::wire and rpo::crypto, with one switch per fault, recording every
// frame it received. Plan Task 10 (ruling PR-G3); Tasks 12, 14 and 16 include it and extend it ADDITIVELY (add
// switches and helpers; keep every member other tests read).
//
// Contract (a hypothesis about server/internal/reqside/handshake.go and serve.go; differences are named):
// - Handshake as handshake.go: HELLO (zero mac, client seq 1) -> CHALLENGE (zero mac, server seq 1, signed with
//   the server seed over "D4RO-srv-v1" + HELLO body + eph + nonce) -> SIGNIN (key K, client seq 2) -> WELCOME (K,
//   server seq 2). A HELLO whose proto is not wire::kProto (3) gets REFUSE 5 (as Go). A bad SIGNIN signature gets REFUSE 4 (as Go).
//   REFUSE always carries the zero mac and the next seq of its direction (ledger R11).
//   DIFFERENT from Go: any build id is served (Go: REFUSE 1 for one not in its settings); the name is not checked
//   (Go: REFUSE 2 for a refused name) unless refuse_signin_code is set; no 5 s handshake limit; one connection at a
//   time (accepted in order; Go serves many and REPLACEs an older session of the same key).
// - Requests: by default each request type gets the reply type WIRE.md's table names (ACK status 0 for 16-20 and
//   30, an empty ROOM_LIST, ROOM_CREATED/ROOM_JOINED status 0 with a fixed token, an empty STATS, a BOARD for the
//   asked view), PING gets PONG, PONG and RTT_REPORT get nothing (as serve.go's dispatch). A test can replace the
//   handler. DIFFERENT from Go: no rate limit (Go answers ANY request over its rate with ACK status 7, whatever the
//   request's own reply type, PING included; RTT_REPORT over the rate gets no reply; only PONG is handled before the
//   rate: serve.go dispatch. AckRateNext() makes the fake treat the next frame that way), no idle close, no
//   server PING of its own unless SendFrame is called, a request body is not decoded (Go closes the connection on a
//   malformed body).
// - Fault helpers (any thread): SendFrame (next server seq, key K), SendBadMac, SendRaw, CloseConn (a close without
//   REPLACED), Replace (REPLACED then close, as Session.Replace).
// Windows only (Winsock), like every host runner (.bat).
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "../../src/retail/rpo_crypto.h"
#include "../../src/retail/rpo_wire.h"

namespace doa4::rpo::fake {

struct Received {
  int conn = 0;  // 1 = the first accepted connection
  uint8_t type = 0;
  uint32_t seq = 0;
  std::vector<uint8_t> body;
};

struct Reply {
  uint8_t type = 0;
  std::vector<uint8_t> body;
  uint32_t delay_ms = 0;  // sent this long after the request arrived
};

class FakeServer {
 public:
  // ---- switches (set before Start, or any time through the setters below) ----
  struct Options {
    crypto::Key32 server_seed{};          // signs CHALLENGE (its public key is server_public())
    bool challenge_other_key = false;     // sign CHALLENGE with another seed
    bool silent_after_hello = false;      // read HELLO, answer nothing
    uint8_t refuse_hello_code = 0;        // non-zero: REFUSE this code (seq 1) instead of CHALLENGE
    uint8_t refuse_signin_code = 0;       // non-zero: REFUSE this code (seq 2) instead of WELCOME
    uint8_t refuse_later_code = 0;        // non-zero: the same, on every connection after the first
    int refuse_later_exact = -1;          // 0..255: REFUSE exactly this code (0 included) after the first connection
    std::string refuse_text = "refused";  // the REFUSE text (any byte; rpo::wire's Encode keeps it)
    uint32_t number = 0x010203;           // WELCOME number on the first connection
    uint32_t number_later = 0;            // non-zero: WELCOME number on every later connection
    // Server limits Task 11 (additive, 0 = every earlier test's bytes): connections 1..refuse_first get REFUSE
    // refuse_first_code (seq 2, refuse_text) at SIGNIN; later connections follow the rules above
    int refuse_first = 0;
    uint8_t refuse_first_code = 0;
    // Review fix wave (C1, C2; additive, the defaults keep every earlier test's bytes):
    uint64_t welcome_xuid = 0;            // non-zero: WELCOME xuid in place of 0x0009000000000000 + number
    bool challenge_zero_sig = false;      // CHALLENGE sig = {01, 0 x 63} (R = the identity point, S = 0): the
                                          // forgery Monocypher accepts against the all-zero public key
    std::array<uint8_t, 16> udp_ticket{};
    uint16_t udp_port = 7400;
    uint8_t heartbeat_s = 5;
    std::vector<wire::View> views;
    // Release plan 3, item 6 (additive, off = every earlier test's bytes): a RELAY chan 1 (a round-trip probe) is answered
    // like the member it names would (RELAY chan 2 from it, the payload echoed)
    bool echo_relay_probes = false;
    // Server promos (additive; default zack_cash_pct = 100, empty items so all earlier tests stay green)
    wire::Promos promos;
    // Task 7: server-authoritative economy state (default loaded & migrated, valid minimal zlib blobs)
    wire::EconomyState economy_state = DefaultEconomyState();
    bool promo_claim_pushes_economy = false;
    // Friends, presence, invites, and room lookup (additive; defaults empty/Ok so earlier tests stay green)
    wire::FriendsState friends_state;
    std::vector<wire::FriendSearchHit> friend_search_hits;
    wire::FriendActionResult friend_action_result;
    wire::FriendInviteResult friend_invite_result;
    wire::RoomLookupResult room_lookup_result;
  };
  using Handler = std::function<std::vector<Reply>(const Received&)>;

  explicit FakeServer(Options o) : o_(std::move(o)) {}
  ~FakeServer() { Stop(); }

  crypto::Key32 server_public() const { return crypto::Ed25519Public(o_.server_seed); }

  bool Start() {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
    wsa_ = true;
    // Task 13 (additive): a UDP socket on the SAME port as the TCP listener (WIRE.md W2: the room side shares the
    // request side's port), both on 127.0.0.1; on a clash of the UDP bind (including Windows UDP excluded port blocks)
    // retry with strided candidates across the dynamic port range.
    for (int attempt = 0; attempt < 64; ++attempt) {
      ls_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
      if (ls_ == INVALID_SOCKET) return false;
      sockaddr_in a{};
      a.sin_family = AF_INET;
      a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // 127.0.0.1 only, never all interfaces
      if (attempt < 4) {
        a.sin_port = 0;
      } else {
        const uint32_t seed = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(this) >> 4);
        a.sin_port = htons(static_cast<uint16_t>(49152u + ((seed + static_cast<uint32_t>(attempt) * 137u) % 16000u)));
      }
      if (bind(ls_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || listen(ls_, 8) != 0) {
        closesocket(ls_), ls_ = INVALID_SOCKET;
        continue;
      }
      int len = sizeof a;
      if (getsockname(ls_, reinterpret_cast<sockaddr*>(&a), &len) != 0) {
        closesocket(ls_), ls_ = INVALID_SOCKET;
        continue;
      }
      port_ = ntohs(a.sin_port);
      us_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
      if (us_ == INVALID_SOCKET) {
        closesocket(ls_), ls_ = INVALID_SOCKET;
        return false;
      }
      if (bind(us_, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0) break;
      closesocket(us_), us_ = INVALID_SOCKET;
      closesocket(ls_), ls_ = INVALID_SOCKET;
    }
    if (us_ == INVALID_SOCKET) return false;
    thread_ = std::thread([this] { Loop(); });
    udp_thread_ = std::thread([this] { UdpLoop(); });
    return true;
  }

  void Stop() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    if (udp_thread_.joinable()) udp_thread_.join();
    if (ls_ != INVALID_SOCKET) closesocket(ls_), ls_ = INVALID_SOCKET;
    if (us_ != INVALID_SOCKET) closesocket(us_), us_ = INVALID_SOCKET;
    if (wsa_) WSACleanup(), wsa_ = false;
  }

  uint16_t port() const { return port_; }

  // ---- the UDP side (Task 13, additive; WIRE.md W2 through rpo::wire) ----
  // A hypothesis about server/internal/udpside: HELLO0 -> COOKIE (a fixed cookie; Go: mac16 of the address and a 30 s
  // slot); HELLO1 -> HELLO_OK when its mac checks under the latest WELCOME's ticket and its counter rose (Go also checks
  // the cookie); PING -> PONG after a HELLO_OK (Go: only from the registered endpoint, with a good mac); RELAY and the
  // rest are only recorded (Go forwards RELAY between members). No rate limit, no 45 s forgetting.
  std::vector<std::vector<uint8_t>> udp_received() const {
    std::lock_guard<std::mutex> l(mu_);
    return udp_got_;
  }
  size_t udp_count(uint8_t kind) const {
    std::lock_guard<std::mutex> l(mu_);
    size_t n = 0;
    for (const auto& d : udp_got_) n += d.size() >= 6 && d[5] == kind;
    return n;
  }

  // Match-wait Task 8a (additive): `d` as one datagram from the fake's UDP socket to the last UDP peer (the sender of
  // the last datagram the fake received). False before any peer is known or when the send failed. Any thread.
  bool SendUdp(const std::vector<uint8_t>& d) {
    sockaddr_in to{};
    {
      std::lock_guard<std::mutex> l(mu_);
      if (!udp_has_peer_) return false;
      to = udp_peer_;
    }
    return sendto(us_, reinterpret_cast<const char*>(d.data()), int(d.size()), 0,
                  reinterpret_cast<const sockaddr*>(&to), sizeof to) == int(d.size());
  }

  // ---- what the fake saw ----
  std::vector<Received> received() const {
    std::lock_guard<std::mutex> l(mu_);
    return got_;
  }
  size_t count_type(uint8_t type) const {
    std::lock_guard<std::mutex> l(mu_);
    size_t n = 0;
    for (const auto& r : got_) n += r.type == type;
    return n;
  }
  int connections() const { return conns_.load(); }     // connections accepted
  std::vector<std::chrono::steady_clock::time_point> accept_times() const {  // one per accepted connection
    std::lock_guard<std::mutex> l(mu_);
    return accepted_at_;
  }
  std::vector<std::chrono::steady_clock::time_point> end_times() const {  // one per ended connection (fake closed)
    std::lock_guard<std::mutex> l(mu_);
    return ended_at_;
  }
  int welcomes() const { return welcomes_.load(); }     // WELCOMEs sent
  int peer_closes() const { return peer_closes_.load(); }  // connections the client closed (EOF or error read)
  bool connected() const { return live_.load(); }       // a connection is being served
  uint32_t last_seq_sent() const { return send_seq_.load(); }

  // ---- switches and the request handler, any time ----
  void set_handler(Handler h) {
    std::lock_guard<std::mutex> l(mu_);
    handler_ = std::move(h);
  }
  // The next frame from the client is over the rate, as Go's dispatch (serve.go): only PONG is handled before the
  // rate; any request, PING included, gets ACK status 7 (req = its seq); an RTT_REPORT over the rate gets no reply.
  void AckRateNext() { ack_rate_next_ = true; }
  void set_number_later(uint32_t n) {
    std::lock_guard<std::mutex> l(mu_);
    o_.number_later = n;
  }
  void set_silent_after_hello(bool silent) {  // Task 16a fix 1 (additive): read at each new connection's HELLO
    std::lock_guard<std::mutex> l(mu_);
    o_.silent_after_hello = silent;
  }
  void set_refuse_later_code(uint8_t code) {  // read at each new connection's sign-in
    std::lock_guard<std::mutex> l(mu_);
    o_.refuse_later_code = code;
  }
  void set_refuse_first(int n, uint8_t code) {  // Task 11 (additive): read at each new connection's sign-in
    std::lock_guard<std::mutex> l(mu_);
    o_.refuse_first = n;
    o_.refuse_first_code = code;
  }
  void set_refuse_text(std::string t) {  // server limits Task 14 (additive): read at each new connection's HELLO copy
    std::lock_guard<std::mutex> l(mu_);
    o_.refuse_text = std::move(t);
  }
  static wire::EconomyState DefaultEconomyState() {
    static constexpr uint8_t kOwnedZ[] = {
        0x78, 0x9c, 0xed, 0xda, 0xb1, 0x0d, 0x00, 0x30, 0x0c, 0xc3, 0x30, 0x17, 0xe8, 0xe1, 0x39, 0x3d,
        0xe8, 0x0d, 0x1e, 0xba, 0x90, 0xbb, 0x3e, 0xd0, 0x4d, 0x4e, 0x3a, 0x53, 0xf6, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x40, 0xfe, 0x7a, 0xf3, 0xc0, 0x02, 0xc3, 0x09, 0x00, 0x87};
    static constexpr uint8_t kEquipZ[] = {
        0x78, 0x9c, 0xc5, 0xd6, 0x53, 0x13, 0x10, 0x08, 0x00, 0x04, 0xe0, 0xdc, 0xe5, 0xba, 0x6c, 0xdb,
        0xb6, 0x6d, 0xe3, 0xb2, 0x6d, 0xdb, 0xb6, 0x7d, 0x17, 0xee, 0xb2, 0xeb, 0xb2, 0x6d, 0xdb, 0xb6,
        0x6d, 0x4c, 0x6f, 0x5f, 0xbf, 0xa0, 0x9d, 0xd9, 0x99, 0xef, 0x79, 0x9f, 0x36, 0x40, 0x8c, 0x00,
        0xbf, 0x24, 0x20, 0x0e, 0x84, 0x03, 0xe3, 0x20, 0x38, 0x28, 0x0e, 0x86, 0x83, 0xe3, 0x3f, 0x70,
        0x08, 0x1c, 0x12, 0x87, 0xc2, 0xa1, 0x71, 0x18, 0x1c, 0x16, 0x87, 0xc3, 0xe1, 0x71, 0x04, 0xfc,
        0x27, 0x8e, 0x88, 0x23, 0xe1, 0xc8, 0x38, 0x0a, 0x8e, 0x8a, 0xa3, 0xe1, 0xe8, 0xd8, 0xe9, 0x62,
        0xe2, 0x58, 0x38, 0x36, 0x8e, 0x83, 0xe3, 0xe2, 0x78, 0x38, 0x3e, 0x4e, 0x80, 0x13, 0xe2, 0x44,
        0x38, 0x31, 0x4e, 0x82, 0x93, 0xe2, 0x64, 0x38, 0x39, 0x4e, 0x81, 0x53, 0xe2, 0x54, 0x38, 0x35,
        0x4e, 0x83, 0xd3, 0xe2, 0x74, 0x38, 0x3d, 0xce, 0x80, 0x33, 0xe2, 0x4c, 0x38, 0x33, 0xce, 0x82,
        0xb3, 0xe2, 0x6c, 0x38, 0x3b, 0xce, 0x81, 0x73, 0xe2, 0x5c, 0x38, 0x37, 0xce, 0x83, 0xf3, 0xe2,
        0x7c, 0x38, 0x3f, 0x2e, 0x80, 0x0b, 0xe2, 0x42, 0xb8, 0x30, 0x2e, 0x82, 0x8b, 0xe2, 0x62, 0xb8,
        0x38, 0x2e, 0x81, 0x4b, 0xe2, 0x52, 0xb8, 0x34, 0x2e, 0x83, 0xcb, 0xe2, 0x72, 0xb8, 0x3c, 0xae,
        0x80, 0x2b, 0xe2, 0x4a, 0xb8, 0x32, 0xae, 0x82, 0xab, 0xe2, 0x6a, 0xf8, 0x2f, 0x5c, 0x1d, 0xd7,
        0xc0, 0x35, 0x71, 0x2d, 0x5c, 0x1b, 0xd7, 0xc1, 0x75, 0x71, 0x3d, 0x5c, 0x1f, 0x37, 0xc0, 0x0d,
        0x71, 0x23, 0xdc, 0x18, 0x37, 0xc1, 0x4d, 0x71, 0x33, 0xdc, 0x1c, 0xb7, 0xc0, 0x2d, 0x71, 0x2b,
        0xdc, 0x1a, 0xb7, 0xc1, 0x6d, 0x71, 0x3b, 0xdc, 0x1e, 0x77, 0xc0, 0x1d, 0x71, 0x27, 0xdc, 0x19,
        0x77, 0xc1, 0x5d, 0x71, 0x37, 0xdc, 0x1d, 0xf7, 0xc0, 0x3d, 0x71, 0x2f, 0xdc, 0x1b, 0xf7, 0xc1,
        0x7d, 0x71, 0x3f, 0xdc, 0x1f, 0x0f, 0xc0, 0x03, 0xf1, 0x20, 0x3c, 0x18, 0x0f, 0xc1, 0x43, 0xf1,
        0x30, 0x3c, 0x1c, 0x8f, 0xc0, 0x23, 0xf1, 0x28, 0x3c, 0x1a, 0x8f, 0xc1, 0x63, 0xf1, 0x38, 0x3c,
        0x1e, 0x4f, 0xc0, 0x13, 0xf1, 0x24, 0x3c, 0x19, 0x4f, 0xc1, 0x53, 0xf1, 0x34, 0x3c, 0x1d, 0xcf,
        0xc0, 0x33, 0xf1, 0xdf, 0xf8, 0x1f, 0x3c, 0x0b, 0xcf, 0xc6, 0x73, 0xf0, 0x5c, 0xfc, 0x2f, 0xfe,
        0x0f, 0xcf, 0xc3, 0xf3, 0xf1, 0x02, 0xbc, 0x10, 0x2f, 0xc2, 0x8b, 0xf1, 0x12, 0xbc, 0x14, 0x2f,
        0xc3, 0xcb, 0xf1, 0x0a, 0xbc, 0x12, 0xaf, 0xc2, 0xab, 0xf1, 0x1a, 0xfc, 0x3f, 0x5e, 0x8b, 0xd7,
        0xe1, 0xf5, 0x78, 0x03, 0xde, 0x88, 0x37, 0xe1, 0xcd, 0x78, 0x0b, 0xde, 0x8a, 0xb7, 0xe1, 0xed,
        0x78, 0x07, 0xde, 0x89, 0x77, 0xe1, 0xdd, 0x78, 0x0f, 0xde, 0x8b, 0xf7, 0xe1, 0xfd, 0xf8, 0x00,
        0x3e, 0x88, 0x0f, 0xe1, 0xc3, 0xf8, 0x08, 0x3e, 0x8a, 0x8f, 0xe1, 0xe3, 0xf8, 0x04, 0x3e, 0x89,
        0x4f, 0xe1, 0xd3, 0xf8, 0x0c, 0x3e, 0x8b, 0xcf, 0xe1, 0xf3, 0xf8, 0x02, 0xbe, 0x88, 0x2f, 0xe1,
        0xcb, 0xf8, 0x0a, 0xbe, 0x8a, 0xaf, 0xe1, 0xeb, 0xf8, 0x06, 0xbe, 0x89, 0x6f, 0xe1, 0xdb, 0xf8,
        0x0e, 0xbe, 0x8b, 0xef, 0xe1, 0xfb, 0xf8, 0x01, 0x7e, 0x88, 0x1f, 0xe1, 0xc7, 0xf8, 0x09, 0x7e,
        0x8a, 0x9f, 0xe1, 0xe7, 0xf8, 0x05, 0x7e, 0x89, 0x5f, 0xe1, 0xd7, 0xf8, 0x0d, 0x7e, 0x8b, 0xdf,
        0xe1, 0xf7, 0xf8, 0x03, 0xfe, 0x88, 0x3f, 0xe1, 0xcf, 0xf8, 0x0b, 0xfe, 0x8a, 0xbf, 0x61, 0xf3,
        0xf3, 0x93, 0x7f, 0xff, 0xfe, 0x7b, 0xfa, 0x03, 0x0c, 0x63, 0xba, 0x69};
    wire::EconomyState st;
    st.flags = wire::kEconomyFlagMigrated;
    st.gp_0e = 10000;
    st.gp_0f = 10000;
    st.zack_cash = 10000;
    st.owned_z.assign(kOwnedZ, kOwnedZ + sizeof(kOwnedZ));
    st.equip_z.assign(kEquipZ, kEquipZ + sizeof(kEquipZ));
    return st;
  }

  void set_promos(wire::Promos p) {
    std::lock_guard<std::mutex> l(mu_);
    o_.promos = std::move(p);
  }
  void set_economy_state(wire::EconomyState st) {
    std::lock_guard<std::mutex> l(mu_);
    o_.economy_state = std::move(st);
  }
  wire::EconomyState economy_state() const {
    std::lock_guard<std::mutex> l(mu_);
    return o_.economy_state;
  }
  void set_promo_claim_pushes_economy(bool on) {
    std::lock_guard<std::mutex> l(mu_);
    o_.promo_claim_pushes_economy = on;
  }
  void set_friends_state(wire::FriendsState st) {
    std::lock_guard<std::mutex> l(mu_);
    o_.friends_state = std::move(st);
  }
  void set_friend_search_hits(std::vector<wire::FriendSearchHit> hits) {
    std::lock_guard<std::mutex> l(mu_);
    o_.friend_search_hits = std::move(hits);
  }
  void set_friend_action_result(wire::FriendActionResult res) {
    std::lock_guard<std::mutex> l(mu_);
    o_.friend_action_result = std::move(res);
  }
  void set_friend_invite_result(wire::FriendInviteResult res) {
    std::lock_guard<std::mutex> l(mu_);
    o_.friend_invite_result = std::move(res);
  }
  void set_room_lookup_result(wire::RoomLookupResult res) {
    std::lock_guard<std::mutex> l(mu_);
    o_.room_lookup_result = std::move(res);
  }
  std::vector<wire::PromoClaim> promo_claims() const {
    std::lock_guard<std::mutex> l(mu_);
    std::vector<wire::PromoClaim> out;
    for (const auto& r : got_) {
      if (r.type == wire::kTypePromoClaim) {
        if (auto c = wire::DecodePromoClaim(r.body)) out.push_back(std::move(*c));
      }
    }
    return out;
  }
  std::vector<wire::PromoPresentClaim> promo_present_claims() const {
    std::lock_guard<std::mutex> l(mu_);
    std::vector<wire::PromoPresentClaim> out;
    for (const auto& r : got_) {
      if (r.type == wire::kTypePromoPresentClaim) {
        if (auto c = wire::DecodePromoPresentClaim(r.body)) out.push_back(std::move(*c));
      }
    }
    return out;
  }

  // ---- Task 14 (additive, PR-G3): room scripting, any thread. Only the default answer path (no handler set) reads
  // it, and with nothing scripted that path is DefaultReply as before. The statuses a test scripts are the Go server's:
  // rooms.go Create returns 5 (:201), 2 (:205, :210, :223), 0 (:250); Join 5 (:294), 3 (:299), 2 (:303), 4 (:307), 0
  // (:314); Heartbeat 3 (:406), 6 (:409), 0 (:415); reqside/serve.go:800 answers ANY request over the rate with ACK 7.
  // The fake sends a scripted status with the reply type WIRE.md names (Go: reqside sends the same types).
  // The next request of `request_type` is answered with `status` in its own reply type (ROOM_CREATED, ROOM_JOINED,
  // or an ACK for 16-20 and 30); queued per type, one per request.
  void AnswerNext(uint8_t request_type, uint8_t status) {
    std::lock_guard<std::mutex> l(mu_);
    script_.push_back({request_type, status, false});
  }
  // The next request of `request_type` is answered with an ACK of `status` (7: over the rate), whatever its reply type.
  void AckNext(uint8_t request_type, uint8_t status) {
    std::lock_guard<std::mutex> l(mu_);
    script_.push_back({request_type, status, true});
  }
  // Replies of `reply_type` are kept back (not sent) until ReleaseReplies(reply_type) queues them on the connection.
  // A held reply names the seq of the connection it answered: release it on that connection only.
  void HoldReplies(uint8_t reply_type) {
    std::lock_guard<std::mutex> l(mu_);
    hold_types_.push_back(reply_type);
  }
  void ReleaseReplies(uint8_t reply_type) {
    std::lock_guard<std::mutex> l(mu_);
    hold_types_.erase(std::remove(hold_types_.begin(), hold_types_.end(), reply_type), hold_types_.end());
    for (auto it = held_.begin(); it != held_.end();) {
      if (it->type == reply_type) {
        cmds_.push_back({Cmd::kFrame, it->type, std::move(it->body)});
        it = held_.erase(it);
      } else {
        ++it;
      }
    }
  }
  size_t held_count(uint8_t reply_type) const {
    std::lock_guard<std::mutex> l(mu_);
    size_t n = 0;
    for (const auto& h : held_) n += h.type == reply_type;
    return n;
  }
  void PushMembers(const wire::Members& m) { SendFrame(wire::kTypeMembers, wire::Encode(m)); }
  void PushMemberCatalog(const wire::MemberCatalog& mc) { SendFrame(wire::kTypeMemberCatalog, wire::Encode(mc)); }
  void PushRoomGone(const wire::Sid& sid, uint8_t reason) {
    SendFrame(wire::kTypeRoomGone, wire::Encode(wire::RoomGone{sid, reason}));
  }
  void PushEconomyState(const wire::EconomyState& st) {
    SendFrame(wire::kTypeEconomyState, wire::Encode(st));
  }
  void PushMatchSettled(const wire::MatchSettled& ms) {
    SendFrame(wire::kTypeMatchSettled, wire::Encode(ms));
  }
  void PushFriendsState(const wire::FriendsState& st) {
    SendFrame(wire::kTypeFriendsState, wire::Encode(st));
  }
  void PushFriendPresence(const wire::FriendPresencePush& p) {
    SendFrame(wire::kTypeFriendPresencePush, wire::Encode(p));
  }
  void PushFriendEvent(const wire::FriendEventPush& e) {
    SendFrame(wire::kTypeFriendEventPush, wire::Encode(e));
  }
  void PushFriendInvite(const wire::FriendInvitePush& inv) {
    SendFrame(wire::kTypeFriendInvitePush, wire::Encode(inv));
  }
  // M1 session identity round (R298, additive; default off, so every earlier test is unchanged): the server's in-room
  // rule (server/internal/rooms/rooms.go:196, :216-220, cause "in_room"). When on, the default answer path remembers
  // the sid of a room it answered ROOM_CREATED or ROOM_JOINED with status 0, forgets it on a ROOM_DELETE whose decoded
  // sid matches and on a matching ROOM_LEAVE of a JOINED room (a host's ROOM_LEAVE changes nothing: Go Leave,
  // rooms.go:345-365), and answers a ROOM_CREATE received while it remembers one with ROOM_CREATED status 5.
  // DIFFERENT from Go: one room at most is remembered (the last success), a ROOM_JOIN is not refused for being in a
  // room, and a room's other members (a host's delete returning them) are not modelled.
  void set_in_room_rule(bool on) {
    std::lock_guard<std::mutex> l(mu_);
    in_room_rule_ = on;
    if (!on) in_room_.reset();
  }
  // The type of every frame received() holds (the handshake's included), in receive order.
  std::vector<uint8_t> received_types() const {
    std::lock_guard<std::mutex> l(mu_);
    std::vector<uint8_t> out;
    for (const auto& r : got_) out.push_back(r.type);
    return out;
  }
  // Every request of one type the fake received, in order (decode the bodies with rpo::wire).
  std::vector<Received> received_of(uint8_t type) const {
    std::lock_guard<std::mutex> l(mu_);
    std::vector<Received> out;
    for (const auto& r : got_) {
      if (r.type == type) out.push_back(r);
    }
    return out;
  }

  // ---- faults, any thread; they act on the connection being served (after its WELCOME) ----
  void SendFrame(uint8_t type, std::vector<uint8_t> body) { Push({Cmd::kFrame, type, std::move(body)}); }
  void SendBadMac(uint8_t type, std::vector<uint8_t> body) { Push({Cmd::kBadMac, type, std::move(body)}); }
  void SendRaw(std::vector<uint8_t> bytes) { Push({Cmd::kRaw, 0, std::move(bytes)}); }
  void CloseConn() { Push({Cmd::kClose, 0, {}}); }
  void Replace() { Push({Cmd::kReplace, 0, {}}); }

  // The default answer to one request (WIRE.md W1's reply column; serve.go's dispatch for PING/PONG/RTT_REPORT).
  static std::vector<Reply> DefaultReply(const Received& r) {
    wire::Token tok{};
    tok[0] = 0x77;
    switch (r.type) {
      case wire::kTypeRoomCreate: return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 0, tok})}};
      case wire::kTypeRoomSearch: return {{wire::kTypeRoomList, wire::Encode(wire::RoomList{r.seq, {}})}};
      case wire::kTypeRoomJoin: return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, 0, tok})}};
      case wire::kTypeRoomLeave:
      case wire::kTypeRoomDelete:
      case wire::kTypeRoomStart:
      case wire::kTypeRoomEnd:
      case wire::kTypeRoomHeartbeat:
      case wire::kTypeCatalogSet:
      case wire::kTypeStatsWrite:
      case wire::kTypePromoClaim:
      case wire::kTypePromoPresentClaim:
      case wire::kTypeMatchStart:
      case wire::kTypeMatchStartEx:
      case wire::kTypeMatchResult:
      case wire::kTypeRoomBonusClaim:
      case wire::kTypeEconomyEquip:
      case wire::kTypePresenceSet:
      case wire::kTypeConnTypeSet: return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 0})}};
      case wire::kTypeRoomProbeReq:
        return {{wire::kTypeRoomProbeGrant, wire::Encode(wire::RoomProbeGrant{r.seq, 0, 0, 0, {}, 0, {}})}};
      case wire::kTypeRoomJoinPing:
      case wire::kTypeRoomRejoin:
        return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, 0, tok})}};
      case wire::kTypeEconomyGet:
      case wire::kTypeEconomyMigrate:
      case wire::kTypeEconomyBuy:
      case wire::kTypeEconomyMilestone: {
        wire::EconomyState st = DefaultEconomyState();
        st.req = r.seq;
        return {{wire::kTypeEconomyState, wire::Encode(st)}};
      }
      case wire::kTypeFriendsSync: {
        wire::FriendsState st;
        st.req = r.seq;
        return {{wire::kTypeFriendsState, wire::Encode(st)}};
      }
      case wire::kTypeFriendSearch: {
        wire::FriendSearchResult res;
        res.req = r.seq;
        return {{wire::kTypeFriendSearchResult, wire::Encode(res)}};
      }
      case wire::kTypeFriendAction: {
        wire::FriendActionResult res;
        res.req = r.seq;
        if (auto a = wire::DecodeFriendAction(r.body)) {
          res.target_number = a->target_number;
          res.target_name = a->target_name;
        }
        return {{wire::kTypeFriendActionResult, wire::Encode(res)}};
      }
      case wire::kTypeFriendInvite: {
        wire::FriendInviteResult res;
        res.req = r.seq;
        return {{wire::kTypeFriendInviteResult, wire::Encode(res)}};
      }
      case wire::kTypeRoomLookup: {
        wire::RoomLookupResult res;
        res.req = r.seq;
        return {{wire::kTypeRoomLookupResult, wire::Encode(res)}};
      }
      case wire::kTypePromoList: return {{wire::kTypePromos, wire::Encode(wire::Promos{})}};
      case wire::kTypeStatsRead: return {{wire::kTypeStats, wire::Encode(wire::Stats{r.seq, {}})}};
      case wire::kTypeBoardRead: {
        wire::Board b;
        b.req = r.seq;
        if (auto q = wire::DecodeBoardRead(r.body)) b.page.view_id = q->view_id, b.page.rating_prop = q->rating_prop;
        return {{wire::kTypeBoard, wire::Encode(b)}};
      }
      case wire::kTypePing: return {{wire::kTypePong, wire::Encode(wire::Pong{r.seq})}};
      default: return {};  // PONG, RTT_REPORT: no reply
    }
  }

  static void PutLe32(std::vector<uint8_t>* b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b->push_back(uint8_t(v >> (8 * i)));
  }

 private:
  enum class Cmd { kFrame, kBadMac, kRaw, kClose, kReplace };
  struct Command {
    Cmd cmd;
    uint8_t type;
    std::vector<uint8_t> body;
  };
  struct Pending {
    std::chrono::steady_clock::time_point due;
    uint8_t type;
    std::vector<uint8_t> body;
  };

  void Push(Command c) {
    std::lock_guard<std::mutex> l(mu_);
    cmds_.push_back(std::move(c));
  }

  static void SetNonBlocking(SOCKET s) {
    u_long on = 1;
    ioctlsocket(s, FIONBIO, &on);
  }

  // Sends every byte (the fake's frames are small; loopback buffers take them).
  static bool SendAll(SOCKET s, std::span<const uint8_t> b) {
    size_t off = 0;
    auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (off < b.size()) {
      int n = send(s, reinterpret_cast<const char*>(b.data() + off), int(b.size() - off), 0);
      if (n > 0) {
        off += size_t(n);
        continue;
      }
      if (n == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK && std::chrono::steady_clock::now() < give_up) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        continue;
      }
      return false;
    }
    return true;
  }

  // One whole frame from the connection into *frame; false on close, error, stop or a len out of 21..65535.
  bool ReadFrame(SOCKET s, std::vector<uint8_t>* frame, bool* closed_by_peer) {
    *closed_by_peer = false;
    frame->clear();
    size_t need = 4;
    while (!stop_) {
      if (frame->size() == 4 && need == 4) {
        uint32_t len = uint32_t((*frame)[0]) | uint32_t((*frame)[1]) << 8 | uint32_t((*frame)[2]) << 16 |
                       uint32_t((*frame)[3]) << 24;
        if (len < wire::kFrameOverhead || len > wire::kMaxFrame) return false;
        need = 4 + len;
      }
      if (frame->size() == need && need > 4) return true;
      if (!RunCommands(s)) return false;  // faults may act while the fake waits for a frame
      SendDue(s);
      uint8_t buf[4096];
      size_t want = std::min(sizeof buf, need - frame->size());
      int n = recv(s, reinterpret_cast<char*>(buf), int(want), 0);
      if (n > 0) {
        frame->insert(frame->end(), buf, buf + n);
        continue;
      }
      if (n == 0 || WSAGetLastError() != WSAEWOULDBLOCK) {
        *closed_by_peer = true;
        return false;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
  }

  bool Out(SOCKET s, uint8_t type, std::span<const uint8_t> body, bool zero_mac = false, bool bad_mac = false) {
    uint32_t seq = send_seq_.load() + 1;
    std::span<const uint8_t> key = zero_mac ? std::span<const uint8_t>() : std::span<const uint8_t>(key_);
    std::vector<uint8_t> f = wire::Frame(key, wire::kDirServer, type, seq, body);
    if (f.empty()) return false;
    if (bad_mac) f.back() ^= 0x01;
    send_seq_ = seq;
    return SendAll(s, f);
  }

  // Runs the queued fault commands; false when the connection is to end.
  bool RunCommands(SOCKET s) {
    if (!signed_in_) return true;
    std::deque<Command> cmds;
    {
      std::lock_guard<std::mutex> l(mu_);
      cmds.swap(cmds_);
    }
    for (auto& c : cmds) {
      switch (c.cmd) {
        case Cmd::kFrame: Out(s, c.type, c.body); break;
        case Cmd::kBadMac: Out(s, c.type, c.body, false, true); break;
        case Cmd::kRaw: SendAll(s, c.body); break;
        case Cmd::kClose: return false;
        case Cmd::kReplace: Out(s, wire::kTypeReplaced, {}); return false;
      }
    }
    return true;
  }

  void SendDue(SOCKET s) {
    // every reply that is due, in queue order (a short delay never waits behind a longer one)
    auto now = std::chrono::steady_clock::now();
    for (auto it = pending_.begin(); it != pending_.end();) {
      if (it->due <= now) {
        Out(s, it->type, it->body);
        it = pending_.erase(it);
      } else {
        ++it;
      }
    }
  }

  void Record(int conn, uint8_t type, uint32_t seq, std::span<const uint8_t> body) {
    std::lock_guard<std::mutex> l(mu_);
    got_.push_back({conn, type, seq, std::vector<uint8_t>(body.begin(), body.end())});
  }

  void Loop() {
    SetNonBlocking(ls_);
    while (!stop_) {
      SOCKET s = accept(ls_, nullptr, nullptr);
      if (s == INVALID_SOCKET) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        continue;
      }
      SetNonBlocking(s);
      {
        std::lock_guard<std::mutex> l(mu_);
        accepted_at_.push_back(std::chrono::steady_clock::now());
      }
      int conn = ++conns_;
      live_ = true;
      Serve(s, conn);
      closesocket(s);
      live_ = false;
      signed_in_ = false;
      pending_.clear();
      std::lock_guard<std::mutex> l(mu_);
      ended_at_.push_back(std::chrono::steady_clock::now());
      cmds_.clear();
      held_.clear();
    }
  }

  void Serve(SOCKET s, int conn) {
    send_seq_ = 0;
    key_.fill(0);
    bool peer = false;
    std::vector<uint8_t> f;
    // HELLO
    if (!ReadFrame(s, &f, &peer)) return Ended(peer);
    wire::FrameError fe;
    auto hv = wire::Unframe({}, wire::kDirClient, 1, f, &fe);
    if (!hv) return;
    Record(conn, hv->type, hv->seq, hv->body);
    std::vector<uint8_t> hello_body(hv->body.begin(), hv->body.end());
    auto hello = wire::DecodeHello(hello_body);
    if (hv->type != wire::kTypeHello || !hello) return;
    Options o;
    {
      std::lock_guard<std::mutex> l(mu_);
      o = o_;
    }
    if (o.silent_after_hello) {
      while (ReadFrame(s, &f, &peer)) Record(conn, f.size() > 4 ? f[4] : 0, 0, {});
      return Ended(peer);
    }
    if (hello->proto != wire::kProto || o.refuse_hello_code != 0) {
      uint8_t code = hello->proto != wire::kProto ? 5 : o.refuse_hello_code;
      Out(s, wire::kTypeRefuse, wire::Encode(wire::Refuse{code, o.refuse_text}), true);
      return;
    }
    // CHALLENGE
    crypto::Key32 eph{};
    wire::Challenge ch;
    crypto::OsRandom(eph);
    crypto::OsRandom(ch.server_nonce);
    ch.server_eph = crypto::X25519Public(eph);
    std::vector<uint8_t> msg{'D', '4', 'R', 'O', '-', 's', 'r', 'v', '-', 'v', '1'};
    msg.insert(msg.end(), hello_body.begin(), hello_body.end());
    msg.insert(msg.end(), ch.server_eph.begin(), ch.server_eph.end());
    msg.insert(msg.end(), ch.server_nonce.begin(), ch.server_nonce.end());
    crypto::Key32 signer = o.server_seed;
    if (o.challenge_other_key) signer[0] ^= 0x5A;
    ch.sig = crypto::Ed25519Sign(signer, msg);
    if (o.challenge_zero_sig) {
      ch.sig = {};
      ch.sig[0] = 0x01;
    }
    std::vector<uint8_t> ch_body = wire::Encode(ch);
    crypto::Key32 shared{};
    if (!crypto::X25519Shared(eph, hello->client_eph, &shared)) return;
    std::vector<uint8_t> t_in = hello_body;
    t_in.insert(t_in.end(), ch_body.begin(), ch_body.end());
    crypto::Hash64 t = crypto::Sha512(t_in);
    std::vector<uint8_t> k_in(shared.begin(), shared.end());
    k_in.insert(k_in.end(), t.begin(), t.end());
    crypto::Hash64 kh = crypto::Sha512(k_in);
    if (!Out(s, wire::kTypeChallenge, ch_body, true)) return;
    std::copy(kh.begin(), kh.begin() + 32, key_.begin());
    // SIGNIN
    if (!ReadFrame(s, &f, &peer)) return Ended(peer);
    auto sv = wire::Unframe(key_, wire::kDirClient, 2, f, &fe);
    if (!sv) {
      Record(conn, f.size() > 4 ? f[4] : 0, 0, {});  // recorded as seen, though refused
      return;
    }
    Record(conn, sv->type, sv->seq, sv->body);
    auto si = wire::DecodeSignin(sv->body);
    if (sv->type != wire::kTypeSignin || !si) return;
    std::vector<uint8_t> smsg{'D', '4', 'R', 'O', '-', 'c', 'l', 'i', '-', 'v', '1'};
    smsg.insert(smsg.end(), t.begin(), t.end());
    if (!crypto::Ed25519Verify(si->pubkey, smsg, si->sig)) {
      Out(s, wire::kTypeRefuse, wire::Encode(wire::Refuse{4, "The sign-in proof did not check out."}), true);
      return;
    }
    if (conn <= o.refuse_first) {  // Server limits Task 11: connections 1..refuse_first, before the rules below
      Out(s, wire::kTypeRefuse, wire::Encode(wire::Refuse{o.refuse_first_code, o.refuse_text}), true);
      return;
    }
    uint8_t refuse = o.refuse_signin_code != 0 ? o.refuse_signin_code : (conn > 1 ? o.refuse_later_code : 0);
    bool refuse_exact = refuse == 0 && conn > 1 && o.refuse_later_exact >= 0 && o.refuse_later_exact <= 255;
    if (refuse_exact) refuse = uint8_t(o.refuse_later_exact);
    if (refuse != 0 || refuse_exact) {
      Out(s, wire::kTypeRefuse, wire::Encode(wire::Refuse{refuse, o.refuse_text}), true);
      return;
    }
    wire::Welcome w;
    w.number = (conn > 1 && o.number_later != 0) ? o.number_later : o.number;
    w.xuid = o.welcome_xuid != 0 ? o.welcome_xuid : 0x0009000000000000ull + w.number;
    w.udp_ticket = o.udp_ticket;
    w.udp_ticket[15] = uint8_t(conn);  // each sign-in's ticket differs
    w.udp_port = o.udp_port;
    w.heartbeat_s = o.heartbeat_s;
    w.views = o.views;
    {
      std::lock_guard<std::mutex> l(mu_);
      udp_ticket_ = w.udp_ticket;  // the UDP side checks HELLO1 macs under the latest WELCOME's ticket
      udp_number_ = w.number;
    }
    ++welcomes_;
    if (!Out(s, wire::kTypeWelcome, wire::Encode(w))) return;
    signed_in_ = true;
    // requests
    uint32_t want = 3;
    while (!stop_) {
      if (!ReadFrame(s, &f, &peer)) return Ended(peer);
      auto rv = wire::Unframe(key_, wire::kDirClient, want, f, &fe);
      if (!rv) return;  // as Go: a wrong mac, seq or len closes with no reply
      ++want;
      Received r{conn, rv->type, rv->seq, std::vector<uint8_t>(rv->body.begin(), rv->body.end())};
      {
        std::lock_guard<std::mutex> l(mu_);
        got_.push_back(r);
      }
      Handler h;
      {
        std::lock_guard<std::mutex> l(mu_);
        h = handler_;
      }
      std::vector<Reply> replies;
      if (r.type != wire::kTypePong && ack_rate_next_.exchange(false)) {  // over the rate (serve.go dispatch)
        if (r.type != wire::kTypeRttReport) replies = {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 7})}};
      } else {
        replies = h ? h(r) : Scripted(r);
      }
      auto now = std::chrono::steady_clock::now();
      for (auto& rep : replies) {
        if (rep.type == 0) return;  // a handler's "close the connection now"
        if (!h && Holds(rep.type)) {  // Task 14: kept back until ReleaseReplies
          std::lock_guard<std::mutex> l(mu_);
          held_.push_back({now, rep.type, std::move(rep.body)});
          continue;
        }
        pending_.push_back({now + std::chrono::milliseconds(rep.delay_ms), rep.type, std::move(rep.body)});
      }
      SendDue(s);
    }
  }

  void Ended(bool by_peer) {
    if (by_peer) ++peer_closes_;
  }

  // Task 14: the default answer with the room script applied (no script: DefaultReply). M1 session identity round
  // (R298, additive): with the in-room rule on, that answer goes through InRoomRuled first.
  std::vector<Reply> Scripted(const Received& r) {
    bool rule = false;
    {
      std::lock_guard<std::mutex> l(mu_);
      rule = in_room_rule_;
    }
    return rule ? InRoomRuled(r) : ScriptedReply(r);
  }
  // The in-room rule (set_in_room_rule). A ROOM_CREATE while a room is remembered: ROOM_CREATED status 5, the script
  // not consulted (Go checks in_room first, rooms.go:216-220). Otherwise the scripted answer; a ROOM_CREATED or
  // ROOM_JOINED with status 0 in it makes the fake remember that request's sid (hosted or joined).
  std::vector<Reply> InRoomRuled(const Received& r) {
    if (r.type == wire::kTypeRoomLeave || r.type == wire::kTypeRoomDelete) {
      std::optional<wire::Sid> sid;
      if (r.type == wire::kTypeRoomLeave) {
        if (auto m = wire::DecodeRoomLeave(r.body)) sid = m->sid;
      } else if (auto m = wire::DecodeRoomDelete(r.body)) {
        sid = m->sid;
      }
      std::lock_guard<std::mutex> l(mu_);
      // a host's ROOM_LEAVE changes nothing (Go Leave, rooms.go:345-365); a delete by either takes it out
      if (sid && in_room_ && *in_room_ == *sid && (r.type == wire::kTypeRoomDelete || !in_room_host_)) in_room_.reset();
    }
    if (r.type == wire::kTypeRoomCreate) {
      std::lock_guard<std::mutex> l(mu_);
      if (in_room_) return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, 5, wire::Token{}})}};
    }
    std::vector<Reply> replies = ScriptedReply(r);
    for (const auto& rep : replies) {
      std::optional<wire::Sid> sid;
      bool host = false;
      if (rep.type == wire::kTypeRoomCreated && r.type == wire::kTypeRoomCreate) {
        const auto c = wire::DecodeRoomCreated(rep.body);
        const auto q = wire::DecodeRoomCreate(r.body);
        if (c && c->status == 0 && q) sid = q->sid, host = true;
      } else if (rep.type == wire::kTypeRoomJoined && r.type == wire::kTypeRoomJoin) {
        const auto c = wire::DecodeRoomJoined(rep.body);
        const auto q = wire::DecodeRoomJoin(r.body);
        if (c && c->status == 0 && q) sid = q->sid;
      }
      if (sid) {
        std::lock_guard<std::mutex> l(mu_);
        in_room_ = *sid;
        in_room_host_ = host;
      }
    }
    return replies;
  }
  std::vector<Reply> ScriptedReply(const Received& r) {
    std::optional<ScriptStep> step;
    {
      std::lock_guard<std::mutex> l(mu_);
      for (auto it = script_.begin(); it != script_.end(); ++it) {
        if (it->request_type == r.type) {
          step = *it;
          script_.erase(it);
          break;
        }
      }
    }
    if (!step) {
      if (r.type == wire::kTypePromoList) {
        wire::Promos p;
        {
          std::lock_guard<std::mutex> l(mu_);
          p = o_.promos;
        }
        return {{wire::kTypePromos, wire::Encode(p)}};
      }
      if (r.type == wire::kTypePromoClaim) {
        auto c = wire::DecodePromoClaim(r.body);
        if (!c) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        bool push = false;
        wire::EconomyState push_st;
        {
          std::lock_guard<std::mutex> l(mu_);
          push = o_.promo_claim_pushes_economy;
          if (push) {
            push_st = o_.economy_state;
            push_st.req = 0;
          }
        }
        std::vector<Reply> out = {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 0})}};
        if (push) out.push_back({wire::kTypeEconomyState, wire::Encode(push_st)});
        return out;
      }
      if (r.type == wire::kTypePromoPresentClaim) {
        auto c = wire::DecodePromoPresentClaim(r.body);
        if (!c) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        wire::EconomyState push_st;
        {
          std::lock_guard<std::mutex> l(mu_);
          if (!c->owned_z.empty()) {
            o_.economy_state.owned_z = c->owned_z;
          }
          push_st = o_.economy_state;
          push_st.req = 0;
        }
        return {
            {wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 0})},
            {wire::kTypeEconomyState, wire::Encode(push_st)},
        };
      }
      if (r.type == wire::kTypeEconomyGet) {
        wire::EconomyState st;
        {
          std::lock_guard<std::mutex> l(mu_);
          st = o_.economy_state;
        }
        st.req = r.seq;
        return {{wire::kTypeEconomyState, wire::Encode(st)}};
      }
      if (r.type == wire::kTypeEconomyMigrate) {
        auto m = wire::DecodeEconomyMigrate(r.body);
        if (!m) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        std::lock_guard<std::mutex> l(mu_);
        if ((o_.economy_state.flags & wire::kEconomyFlagMigrated) != 0u) {
          return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 1})}};
        }
        o_.economy_state.flags = static_cast<uint8_t>((o_.economy_state.flags & ~wire::kEconomyFlagMigrationEligible) |
                                                      wire::kEconomyFlagMigrated);
        o_.economy_state.zack_cash = m->zack_cash;
        o_.economy_state.playtime_sec = m->playtime_sec;
        o_.economy_state.milestone_sec = m->milestone_sec;
        o_.economy_state.owned_z = m->owned_z;
        o_.economy_state.equip_z = m->equip_z;
        wire::EconomyState st = o_.economy_state;
        st.req = r.seq;
        return {{wire::kTypeEconomyState, wire::Encode(st)}};
      }
      if (r.type == wire::kTypeEconomyBuy) {
        auto b = wire::DecodeEconomyBuy(r.body);
        if (!b) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        std::lock_guard<std::mutex> l(mu_);
        if (b->is_free_starter == 0 && o_.economy_state.zack_cash < b->cost) {
          return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        }
        if (b->is_free_starter == 0) o_.economy_state.zack_cash -= b->cost;
        o_.economy_state.owned_z = b->owned_z;
        wire::EconomyState st = o_.economy_state;
        st.req = r.seq;
        return {{wire::kTypeEconomyState, wire::Encode(st)}};
      }
      if (r.type == wire::kTypeEconomyMilestone) {
        auto m = wire::DecodeEconomyMilestone(r.body);
        if (!m) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        std::lock_guard<std::mutex> l(mu_);
        o_.economy_state.owned_z = m->owned_z;
        wire::EconomyState st = o_.economy_state;
        st.req = r.seq;
        return {{wire::kTypeEconomyState, wire::Encode(st)}};
      }
      if (r.type == wire::kTypeEconomyEquip) {
        auto e = wire::DecodeEconomyEquip(r.body);
        if (!e) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        std::lock_guard<std::mutex> l(mu_);
        o_.economy_state.equip_z = e->equip_z;
        return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 0})}};
      }
      if (r.type == wire::kTypeFriendsSync) {
        if (!wire::DecodeFriendsSync(r.body)) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        wire::FriendsState st;
        {
          std::lock_guard<std::mutex> l(mu_);
          st = o_.friends_state;
        }
        st.req = r.seq;
        return {{wire::kTypeFriendsState, wire::Encode(st)}};
      }
      if (r.type == wire::kTypeFriendSearch) {
        if (!wire::DecodeFriendSearch(r.body)) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        wire::FriendSearchResult res;
        res.req = r.seq;
        {
          std::lock_guard<std::mutex> l(mu_);
          res.hits = o_.friend_search_hits;
        }
        return {{wire::kTypeFriendSearchResult, wire::Encode(res)}};
      }
      if (r.type == wire::kTypeFriendAction) {
        auto a = wire::DecodeFriendAction(r.body);
        if (!a) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        wire::FriendActionResult res;
        {
          std::lock_guard<std::mutex> l(mu_);
          res = o_.friend_action_result;
        }
        res.req = r.seq;
        if (res.target_number == 0) res.target_number = a->target_number;
        if (res.target_name.empty()) res.target_name = a->target_name;
        return {{wire::kTypeFriendActionResult, wire::Encode(res)}};
      }
      if (r.type == wire::kTypePresenceSet) {
        if (!wire::DecodePresenceSet(r.body)) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 0})}};
      }
      if (r.type == wire::kTypeConnTypeSet) {
        if (!wire::DecodeConnTypeSet(r.body)) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 0})}};
      }
      if (r.type == wire::kTypeRoomProbeReq) {
        if (!wire::DecodeRoomProbeReq(r.body)) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        return {{wire::kTypeRoomProbeGrant, wire::Encode(wire::RoomProbeGrant{r.seq, 0, 0, 0, {}, 0, {}})}};
      }
      if (r.type == wire::kTypeRoomJoinPing) {
        if (!wire::DecodeRoomJoinPing(r.body)) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        wire::Token tok{};
        tok[0] = 0x77;
        return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, 0, tok})}};
      }
      if (r.type == wire::kTypeRoomRejoin) {
        if (!wire::DecodeRoomRejoin(r.body)) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        wire::Token tok{};
        tok[0] = 0x77;
        return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, 0, tok})}};
      }
      if (r.type == wire::kTypeFriendInvite) {
        if (!wire::DecodeFriendInvite(r.body)) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        wire::FriendInviteResult res;
        {
          std::lock_guard<std::mutex> l(mu_);
          res = o_.friend_invite_result;
        }
        res.req = r.seq;
        return {{wire::kTypeFriendInviteResult, wire::Encode(res)}};
      }
      if (r.type == wire::kTypeRoomLookup) {
        if (!wire::DecodeRoomLookup(r.body)) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, 2})}};
        wire::RoomLookupResult res;
        {
          std::lock_guard<std::mutex> l(mu_);
          res = o_.room_lookup_result;
        }
        res.req = r.seq;
        return {{wire::kTypeRoomLookupResult, wire::Encode(res)}};
      }
      return DefaultReply(r);
    }
    if (step->ack) return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, step->status})}};
    wire::Token tok{};
    tok[0] = 0x77;
    switch (r.type) {
      case wire::kTypeRoomCreate:
        return {{wire::kTypeRoomCreated, wire::Encode(wire::RoomCreated{r.seq, step->status, tok})}};
      case wire::kTypeRoomJoin:
      case wire::kTypeRoomJoinPing:
      case wire::kTypeRoomRejoin:
        return {{wire::kTypeRoomJoined, wire::Encode(wire::RoomJoined{r.seq, step->status, tok})}};
      case wire::kTypeRoomProbeReq:
        return {{wire::kTypeRoomProbeGrant, wire::Encode(wire::RoomProbeGrant{r.seq, step->status, 0, 0, {}, 0, {}})}};
      case wire::kTypeFriendAction:
        return {{wire::kTypeFriendActionResult, wire::Encode(wire::FriendActionResult{r.seq, step->status, 0, {}})}};
      case wire::kTypeFriendInvite:
        return {{wire::kTypeFriendInviteResult, wire::Encode(wire::FriendInviteResult{r.seq, step->status, 0})}};
      case wire::kTypeRoomLookup:
        return {{wire::kTypeRoomLookupResult, wire::Encode(wire::RoomLookupResult{r.seq, step->status})}};
      default:
        return {{wire::kTypeAck, wire::Encode(wire::Ack{r.seq, step->status})}};
    }
  }
  bool Holds(uint8_t type) const {
    std::lock_guard<std::mutex> l(mu_);
    return std::find(hold_types_.begin(), hold_types_.end(), type) != hold_types_.end();
  }

  static void PutLe32To(std::vector<uint8_t>* b, uint32_t v) { PutLe32(b, v); }

  void UdpLoop() {
    uint32_t last_counter = 0;
    bool ok = false;
    std::array<uint8_t, 16> cookie{};
    cookie.fill(0x6B);
    while (!stop_) {
      fd_set r;
      FD_ZERO(&r);
      FD_SET(us_, &r);
      timeval tv{0, 20000};
      if (select(0, &r, nullptr, nullptr, &tv) != 1) continue;
      char buf[2048];
      sockaddr_in from{};
      int fl = sizeof from;
      int n = recvfrom(us_, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &fl);
      if (n <= 0) continue;
      std::vector<uint8_t> d(buf, buf + n);
      std::array<uint8_t, 16> ticket;
      uint32_t number;
      {
        std::lock_guard<std::mutex> l(mu_);
        udp_got_.push_back(d);
        udp_peer_ = from;  // Task 8a: SendUdp's address
        udp_has_peer_ = true;
        ticket = udp_ticket_;
        number = udp_number_;
      }
      std::vector<uint8_t> reply;
      if (auto h0 = wire::DecodeHello0(d)) {
        reply = wire::Encode(wire::Cookie{cookie});
      } else if (auto h1 = wire::DecodeHello1(d)) {
        std::vector<uint8_t> m{'u', 'd', 'p', '-', 'h', 'e', 'l', 'l', 'o'};
        PutLe32To(&m, h1->number);
        m.insert(m.end(), h1->cookie.begin(), h1->cookie.end());
        PutLe32To(&m, h1->counter);
        if (h1->number == number && h1->counter > last_counter && crypto::Mac16(ticket, m) == h1->mac) {
          last_counter = h1->counter;
          ok = true;
          wire::HelloOk o;
          o.counter = h1->counter;
          std::memcpy(o.ip.data(), &from.sin_addr, 4);
          o.port = ntohs(from.sin_port);
          reply = wire::Encode(o);
        }
      } else if (auto pg = wire::DecodeUdpPing(d)) {
        if (ok) reply = wire::Encode(wire::UdpPong{pg->t_ms});
      } else if (auto relay = wire::DecodeRelay(d); relay && o_.echo_relay_probes && relay->chan == 1) {
        wire::Relay echo;
        echo.token = relay->token;
        echo.from = relay->to;
        echo.to = relay->from;
        echo.chan = 2;
        echo.payload = relay->payload;
        reply = wire::Encode(echo);
      }
      if (!reply.empty())
        sendto(us_, reinterpret_cast<const char*>(reply.data()), int(reply.size()), 0,
               reinterpret_cast<const sockaddr*>(&from), sizeof from);
    }
  }

  Options o_;
  SOCKET ls_ = INVALID_SOCKET;
  bool wsa_ = false;
  uint16_t port_ = 0;
  std::thread thread_;
  std::atomic<bool> stop_{false};
  std::atomic<int> conns_{0}, welcomes_{0}, peer_closes_{0};
  std::atomic<bool> live_{false}, signed_in_{false}, ack_rate_next_{false};
  std::atomic<uint32_t> send_seq_{0};
  crypto::Key32 key_{};  // the fake thread's own
  std::deque<Pending> pending_;  // the fake thread's own
  mutable std::mutex mu_;
  std::vector<Received> got_;
  std::vector<std::chrono::steady_clock::time_point> accepted_at_;
  std::vector<std::chrono::steady_clock::time_point> ended_at_;
  std::deque<Command> cmds_;
  Handler handler_;
  // Task 13: the UDP side
  SOCKET us_ = INVALID_SOCKET;
  std::thread udp_thread_;
  std::vector<std::vector<uint8_t>> udp_got_;  // under mu_
  std::array<uint8_t, 16> udp_ticket_{};       // under mu_
  uint32_t udp_number_ = 0;                    // under mu_
  sockaddr_in udp_peer_{};                     // under mu_ (Task 8a: SendUdp)
  bool udp_has_peer_ = false;                  // under mu_
  // Task 14: the room script (under mu_)
  struct ScriptStep {
    uint8_t request_type = 0;
    uint8_t status = 0;
    bool ack = false;
  };
  std::deque<ScriptStep> script_;
  std::vector<uint8_t> hold_types_;
  std::deque<Pending> held_;
  // M1 session identity round (R298): the in-room rule (under mu_)
  bool in_room_rule_ = false;
  std::optional<wire::Sid> in_room_;
  bool in_room_host_ = false;
};

}  // namespace doa4::rpo::fake
