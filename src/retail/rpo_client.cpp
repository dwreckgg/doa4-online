// Real online, milestone 1: the game's client of the server's request side. See rpo_client.h for the rules.
//
// Sockets live in this file only (plan Task 10): the Winsock branch under _WIN32 and a POSIX branch, behind the small
// set of functions in the anonymous namespace below (no socket type outside them). The socket is non-blocking and
// every wait is a select/poll slice of at most kSliceMs, so every socket call has a time limit and the thread sees
// Stop() within one slice.
#include "rpo_client.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0  // where it does not exist, SO_NOSIGPIPE is set on the socket instead
#endif
#endif

#include <algorithm>
#include <cstring>

#include "rpo_addr.h"  // review C2: ValidNumber, XuidOf (WIRE.md W3)

namespace doa4::rpo {

namespace {

using Clock = std::chrono::steady_clock;
constexpr int kSliceMs = 10;
constexpr size_t kMaxPostSeqs = 256;

// ---- sockets (the only platform code) ----
using Handle = uintptr_t;
#ifdef _WIN32
const Handle kBad = Handle(INVALID_SOCKET);
#else
const Handle kBad = ~Handle(0);
#endif

bool NetInit() {
#ifdef _WIN32
  WSADATA wsa;
  return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
#else
  return true;
#endif
}

void NetDone() {
#ifdef _WIN32
  WSACleanup();
#endif
}

void CloseSock(Handle h) {
  if (h == kBad) return;
#ifdef _WIN32
  closesocket(SOCKET(h));
#else
  close(int(h));
#endif
}

// IPv4 only (ruling R54e): a literal, else a name resolved to AF_INET. *addr in network order.
bool ResolveV4(const std::string& host, uint32_t* addr) {
  in_addr a{};
  if (inet_pton(AF_INET, host.c_str(), &a) == 1) {
    std::memcpy(addr, &a, 4);
    return true;
  }
  addrinfo hints{};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* res = nullptr;
  if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || res == nullptr) return false;
  bool ok = false;
  for (addrinfo* p = res; p != nullptr; p = p->ai_next) {
    if (p->ai_family == AF_INET && p->ai_addrlen >= sizeof(sockaddr_in)) {
      std::memcpy(addr, &reinterpret_cast<const sockaddr_in*>(p->ai_addr)->sin_addr, 4);
      ok = true;
      break;
    }
  }
  freeaddrinfo(res);
  return ok;
}

// Waits at most timeout_ms for the socket. Bit 1 readable, bit 2 writable, bit 4 error; 0 = nothing yet.
int WaitIo(Handle h, bool want_write, int timeout_ms) {
#ifdef _WIN32
  fd_set r, w, e;
  FD_ZERO(&r);
  FD_ZERO(&w);
  FD_ZERO(&e);
  FD_SET(SOCKET(h), &r);
  FD_SET(SOCKET(h), &e);
  if (want_write) FD_SET(SOCKET(h), &w);
  timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
  int n = select(0, &r, want_write ? &w : nullptr, &e, &tv);
  if (n == SOCKET_ERROR) return 4;
  if (n == 0) return 0;
  return (FD_ISSET(SOCKET(h), &r) ? 1 : 0) | (want_write && FD_ISSET(SOCKET(h), &w) ? 2 : 0) |
         (FD_ISSET(SOCKET(h), &e) ? 4 : 0);
#else
  pollfd p{int(h), short(POLLIN | (want_write ? POLLOUT : 0)), 0};
  int n = poll(&p, 1, timeout_ms);
  if (n < 0) return errno == EINTR ? 0 : 4;
  if (n == 0) return 0;
  return ((p.revents & (POLLIN | POLLHUP)) ? 1 : 0) | ((p.revents & POLLOUT) ? 2 : 0) |
         ((p.revents & (POLLERR | POLLNVAL)) ? 4 : 0);
#endif
}

bool WouldBlock() {
#ifdef _WIN32
  int e = WSAGetLastError();
  return e == WSAEWOULDBLOCK || e == WSAEINTR;
#else
  return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINTR;
#endif
}

enum class Io { kOk, kWouldBlock, kClosed };

Io RecvSome(Handle h, uint8_t* buf, size_t cap, size_t* got) {
  *got = 0;
#ifdef _WIN32
  int n = recv(SOCKET(h), reinterpret_cast<char*>(buf), int(cap), 0);
#else
  ssize_t n = recv(int(h), buf, cap, 0);
#endif
  if (n > 0) {
    *got = size_t(n);
    return Io::kOk;
  }
  if (n == 0) return Io::kClosed;
  return WouldBlock() ? Io::kWouldBlock : Io::kClosed;
}

Io SendSome(Handle h, const uint8_t* buf, size_t n, size_t* sent) {
  *sent = 0;
#ifdef _WIN32
  int k = send(SOCKET(h), reinterpret_cast<const char*>(buf), int(n), 0);
#else
  ssize_t k = send(int(h), buf, n, MSG_NOSIGNAL);
#endif
  if (k > 0) {
    *sent = size_t(k);
    return Io::kOk;
  }
  if (k == 0) return Io::kWouldBlock;
  return WouldBlock() ? Io::kWouldBlock : Io::kClosed;
}

// A non-blocking TCP connection to addr:port, given up at the deadline or on stop. kBad on failure.
// `slice` (Task 16a fix round 1) runs once per wait slice (the stats hand-overs).
Handle ConnectV4(uint32_t addr, uint16_t port, Clock::time_point deadline, const std::atomic<bool>& stop,
                 const std::function<void()>& slice) {
#ifdef _WIN32
  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == INVALID_SOCKET) return kBad;
  u_long on = 1;
  ioctlsocket(s, FIONBIO, &on);
  BOOL nd = TRUE;
  setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nd), sizeof nd);
  Handle h = Handle(s);
#else
  int s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s < 0) return kBad;
  fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
  int nd = 1;
  setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &nd, sizeof nd);
#ifdef SO_NOSIGPIPE
  int one = 1;
  setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
  Handle h = Handle(s);
#endif
  sockaddr_in a{};
  a.sin_family = AF_INET;
  std::memcpy(&a.sin_addr, &addr, 4);
  a.sin_port = htons(port);
#ifdef _WIN32
  int r = connect(s, reinterpret_cast<const sockaddr*>(&a), sizeof a);
  bool pending = r != 0 && WSAGetLastError() == WSAEWOULDBLOCK;
#else
  int r = connect(s, reinterpret_cast<const sockaddr*>(&a), sizeof a);
  bool pending = r != 0 && errno == EINPROGRESS;
#endif
  if (r == 0) return h;
  if (!pending) {
    CloseSock(h);
    return kBad;
  }
  while (!stop.load() && Clock::now() < deadline) {
    if (slice) slice();
    int ev = WaitIo(h, true, kSliceMs);
    if (ev == 0) continue;
    int err = 0;
#ifdef _WIN32
    int len = sizeof err;
    getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&err), &len);
#else
    socklen_t len = sizeof err;
    getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len);
#endif
    if ((ev & 4) || err != 0) break;
    if (ev & 2) return h;
  }
  CloseSock(h);
  return kBad;
}

// ---- little helpers ----
uint32_t Le32(const uint8_t* p) {
  return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

bool IsReplyType(uint8_t t) {
  return t == wire::kTypeAck || t == wire::kTypeRoomCreated || t == wire::kTypeRoomList ||
         t == wire::kTypeRoomJoined || t == wire::kTypeStats || t == wire::kTypeBoard ||
         t == wire::kTypeEconomyState || t == wire::kTypeFriendsState ||
         t == wire::kTypeFriendSearchResult || t == wire::kTypeFriendActionResult ||
         t == wire::kTypeFriendInviteResult || t == wire::kTypeRoomLookupResult ||
         t == wire::kTypeRoomProbeGrant;
}

// A server reply's body decodes as its type says (WIRE.md: a malformed message closes the connection).
bool ReplyDecodes(uint8_t t, std::span<const uint8_t> b) {
  switch (t) {
    case wire::kTypeAck: return wire::DecodeAck(b).has_value();
    case wire::kTypeRoomCreated: return wire::DecodeRoomCreated(b).has_value();
    case wire::kTypeRoomList: return wire::DecodeRoomList(b).has_value();
    case wire::kTypeRoomJoined: return wire::DecodeRoomJoined(b).has_value();
    case wire::kTypeStats: return wire::DecodeStats(b).has_value();
    case wire::kTypeBoard: return wire::DecodeBoard(b).has_value();
    case wire::kTypeEconomyState: return wire::DecodeEconomyState(b).has_value();
    case wire::kTypeFriendsState: return wire::DecodeFriendsState(b).has_value();
    case wire::kTypeFriendSearchResult: return wire::DecodeFriendSearchResult(b).has_value();
    case wire::kTypeFriendActionResult: return wire::DecodeFriendActionResult(b).has_value();
    case wire::kTypeFriendInviteResult: return wire::DecodeFriendInviteResult(b).has_value();
    case wire::kTypeRoomLookupResult: return wire::DecodeRoomLookupResult(b).has_value();
    case wire::kTypeRoomProbeGrant: return wire::DecodeRoomProbeGrant(b).has_value();
    default: return false;
  }
}

// A request body the game hands over decodes as its type says (item 13: an empty body for a type whose WIRE.md
// body is not empty is refused here too; no request type a game sends has an empty body). `post` allows
// RTT_REPORT, which has no reply.
bool RequestDecodes(uint8_t t, std::span<const uint8_t> b, bool post) {
  switch (t) {
    case wire::kTypeRoomCreate: return wire::DecodeRoomCreate(b).has_value();
    case wire::kTypeRoomSearch: return wire::DecodeRoomSearch(b).has_value();
    case wire::kTypeRoomJoin: return wire::DecodeRoomJoin(b).has_value();
    case wire::kTypeRoomLeave: return wire::DecodeRoomLeave(b).has_value();
    case wire::kTypeRoomDelete: return wire::DecodeRoomDelete(b).has_value();
    case wire::kTypeRoomStart: return wire::DecodeRoomStart(b).has_value();
    case wire::kTypeRoomEnd: return wire::DecodeRoomEnd(b).has_value();
    case wire::kTypeRoomHeartbeat: return wire::DecodeRoomHeartbeat(b).has_value();
    case wire::kTypeCatalogSet: return wire::DecodeCatalogSet(b).has_value();
    case wire::kTypeRoomClaim: return wire::DecodeRoomClaim(b).has_value();
    case wire::kTypeStatsWrite: return wire::DecodeStatsWrite(b).has_value();
    case wire::kTypeStatsRead: return wire::DecodeStatsRead(b).has_value();
    case wire::kTypeBoardRead: return wire::DecodeBoardRead(b).has_value();
    case wire::kTypeRttReport: return post && wire::DecodeRttReport(b).has_value();
    case wire::kTypePromoList: return post && wire::DecodePromoList(b).has_value();
    case wire::kTypePromoClaim: return wire::DecodePromoClaim(b).has_value();
    case wire::kTypePromoPresentClaim: return wire::DecodePromoPresentClaim(b).has_value();
    case wire::kTypeMatchStart: return wire::DecodeMatchStart(b).has_value();
    case wire::kTypeMatchStartEx: return wire::DecodeMatchStartEx(b).has_value();
    case wire::kTypeMatchResult: return wire::DecodeMatchResult(b).has_value();
    case wire::kTypeRoomBonusClaim: return wire::DecodeRoomBonusClaim(b).has_value();
    case wire::kTypeEconomyGet: return wire::DecodeEconomyGet(b).has_value();
    case wire::kTypeEconomyMigrate: return wire::DecodeEconomyMigrate(b).has_value();
    case wire::kTypeEconomyBuy: return wire::DecodeEconomyBuy(b).has_value();
    case wire::kTypeEconomyMilestone: return wire::DecodeEconomyMilestone(b).has_value();
    case wire::kTypeEconomyEquip: return wire::DecodeEconomyEquip(b).has_value();
    case wire::kTypeFriendsSync: return wire::DecodeFriendsSync(b).has_value();
    case wire::kTypeFriendSearch: return wire::DecodeFriendSearch(b).has_value();
    case wire::kTypeFriendAction: return wire::DecodeFriendAction(b).has_value();
    case wire::kTypePresenceSet: return wire::DecodePresenceSet(b).has_value();
    case wire::kTypeFriendInvite: return wire::DecodeFriendInvite(b).has_value();
    case wire::kTypeRoomLookup: return wire::DecodeRoomLookup(b).has_value();
    case wire::kTypeConnTypeSet: return wire::DecodeConnTypeSet(b).has_value();
    case wire::kTypeRoomProbeReq: return wire::DecodeRoomProbeReq(b).has_value();
    case wire::kTypeRoomJoinPing: return wire::DecodeRoomJoinPing(b).has_value();
    case wire::kTypeRoomRejoin: return wire::DecodeRoomRejoin(b).has_value();
    default: return false;
  }
}

// WIRE.md W1: types whose valid body is empty (PING, REPLACED, PROMO_LIST, ECONOMY_GET, FRIENDS_SYNC). An empty Encode
// result is framed only for these.
bool EmptyBodyType(uint8_t t) {
  return t == wire::kTypePing || t == wire::kTypeReplaced || t == wire::kTypePromoList ||
         t == wire::kTypeEconomyGet || t == wire::kTypeFriendsSync;
}

const char* ResultName(SignIn::Result r) {
  switch (r) {
    case SignIn::Result::kOk: return "ok";
    case SignIn::Result::kNoAnswer: return "no answer";
    case SignIn::Result::kRefused: return "refused";
    case SignIn::Result::kBadServer: return "bad server";
  }
  return "?";
}

}  // namespace

// R71/R74: a permanent REFUSE code (1 build, 2 name, 4 proof, 5 proto) stops the retrying (a re-sign-in, and the
// room-now retry of server limits Task 11); any other code (3 full, 0, 6-255: not known to be permanent) is a failed
// attempt and the schedule goes on.
bool PermanentRefuseCode(uint8_t rc) { return rc == 1 || rc == 2 || rc == 4 || rc == 5; }

std::string SanitiseRefuseText(std::string_view text) {
  std::string out(text.substr(0, std::min(text.size(), wire::kMaxRefuseText)));
  for (char& c : out) {
    unsigned char u = static_cast<unsigned char>(c);
    if (u < 0x20 || u > 0x7E) c = '?';
  }
  return out;
}

// One connection: the socket, the session key and both seqs, the bytes read but not yet used, the bytes to send.
struct Client::Conn {
  Handle sock = kBad;
  std::array<uint8_t, 32> key{};
  bool keyed = false;
  uint32_t send_seq = 0;  // last client seq framed
  uint32_t recv_seq = 0;  // last server seq accepted
  std::vector<uint8_t> in = std::vector<uint8_t>(4 + wire::kMaxFrame);
  size_t have = 0;
  std::vector<uint8_t> out;  // framed, not yet sent
  Clock::time_point last_queued{};
  uint32_t ping_seq = 0;  // seq of our latest keep-alive PING
  Clock::time_point last_recv{};  // the last whole frame from the server (recv_idle_ms)
  Clock::time_point pinged_for{};  // last_recv as it was at our latest PING (one receive-silence PING per silence)
  void Close() {
    CloseSock(sock);
    sock = kBad;
  }
};

namespace {

enum class Rf { kOk, kTimeout, kClosed, kBadLen, kStopped };

// Moves bytes from the socket into c->in until one whole frame is there or the deadline passes. The frame's len is
// bounded (21..65535, as Go's ReadFrame) before any more of it is read. On kOk *n is the frame's size (len + 4).
template <typename ConnT>
Rf ReadFrameInto(ConnT* c, Clock::time_point deadline, const std::atomic<bool>& stop, size_t* n,
                 const std::function<void()>& slice) {
  while (true) {
    if (slice) slice();  // Task 16a fix round 1: once per wait slice
    if (c->have >= 4) {
      uint32_t len = Le32(c->in.data());
      if (len < wire::kFrameOverhead || len > wire::kMaxFrame) return Rf::kBadLen;
      if (c->have >= 4 + size_t(len)) {
        *n = 4 + size_t(len);
        return Rf::kOk;
      }
    }
    if (stop.load()) return Rf::kStopped;
    auto now = Clock::now();
    if (now >= deadline) return Rf::kTimeout;
    int left = int(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
    int ev = WaitIo(c->sock, false, std::clamp(left, 1, kSliceMs));
    if (ev == 0) continue;
    size_t got = 0;
    Io io = RecvSome(c->sock, c->in.data() + c->have, c->in.size() - c->have, &got);
    if (io == Io::kClosed) return Rf::kClosed;
    c->have += got;
  }
}

template <typename ConnT>
void Consume(ConnT* c, size_t n) {
  std::memmove(c->in.data(), c->in.data() + n, c->have - n);
  c->have -= n;
}

// Sends every byte before the deadline (handshake frames only: the server reads nothing else from us meanwhile).
template <typename ConnT>
bool SendAll(ConnT* c, std::span<const uint8_t> b, Clock::time_point deadline, const std::atomic<bool>& stop,
             const std::function<void()>& slice) {
  size_t off = 0;
  while (off < b.size()) {
    if (slice) slice();  // Task 16a fix round 1: once per wait slice
    if (stop.load() || Clock::now() >= deadline) return false;
    size_t sent = 0;
    Io io = SendSome(c->sock, b.data() + off, b.size() - off, &sent);
    if (io == Io::kClosed) return false;
    off += sent;
    if (io == Io::kWouldBlock) WaitIo(c->sock, true, kSliceMs);
  }
  return true;
}

}  // namespace

// ---- the game's side ----

Client::~Client() { Stop(); }

void Client::Say(const std::string& line) const {
  if (log_) log_("rpo client: " + line);
}

SignIn Client::Start(const ClientConfig& config, const Identity& identity, Log log) {
  auto t0 = Clock::now();
  {
    std::lock_guard<std::mutex> l(mu_);
    if (started_) return SignIn{};
    started_ = true;
  }
  cfg_ = config;
  id_ = identity;
  log_ = std::move(log);
  if (cfg_.initial_catalog.size() > wire::kMaxCatalog) {
    {
      std::lock_guard<std::mutex> l(mu_);
      ++counters_.encode_failures;
    }
    Say("error: initial catalog over limit (" + std::to_string(cfg_.initial_catalog.size()) + " bytes): ignored");
    cfg_.initial_catalog.clear();
  } else if (!cfg_.initial_catalog.empty()) {
    std::lock_guard<std::mutex> l(mu_);
    if (!has_local_catalog_) {
      local_catalog_ = cfg_.initial_catalog;
      has_local_catalog_ = true;
    }
  }
  if (cfg_.host.empty()) {
    Say("no built-in server: this start is offline");
    return SignIn{};
  }
  if (cfg_.server_key == crypto::Key32{}) {  // review C1: the zero key is "no key", never a pinned one
    Say("no server key: this start is offline");
    return SignIn{};
  }
  if (!NetInit()) {
    Say("sockets could not start: this start is offline");
    return SignIn{};
  }
  net_ = true;
  start_deadline_ = t0 + std::chrono::milliseconds(cfg_.signin_wait_ms);
  {
    std::lock_guard<std::mutex> l(mu_);
    thread_running_ = true;
  }
  thread_ = std::thread([this] { Run(); });
  std::unique_lock<std::mutex> l(mu_);
  cv_.wait_until(l, start_deadline_, [&] { return first_.has_value(); });
  if (!first_.has_value()) {
    gave_up_ = true;
    stop_ = true;
    l.unlock();
    cv_.notify_all();
    Say("sign-in: no answer in time: this start is offline");
    return SignIn{};
  }
  SignIn r = *first_;
  const bool retrying = retry_first_;  // Task 11: set with first_; the room-now retry runs on (Stop joins it)
  l.unlock();
  // the thread ends after a failed first sign-in, except a REFUSE with code 3 (the room-now retry)
  if (r.result != SignIn::Result::kOk && !retrying && thread_.joinable()) thread_.join();
  return r;
}

void Client::Stop() {
  {
    std::lock_guard<std::mutex> l(mu_);
    stop_ = true;
    FailWaitingLocked();
  }
  cv_.notify_all();
  sync_cv_.notify_all();
  if (thread_.joinable()) thread_.join();
  {
    std::lock_guard<std::mutex> l(mu_);
    FailWaitingLocked();
    out_.clear();
    if (link_ == Link::kUp) link_ = Link::kDown;
  }
  if (net_) {  // after the join: no socket left; outside the lock
    NetDone();
    net_ = false;
  }
}

uint32_t Client::Enqueue(uint8_t type, std::vector<uint8_t> body, bool post) {
  bool valid = RequestDecodes(type, body, post);
  auto now = Clock::now();
  std::lock_guard<std::mutex> l(mu_);
  ExpireLocked(now);
  if (!valid) ++counters_.encode_failures;
  if (post) {
    if (valid && link_ == Link::kUp && !stop_) out_.push_back({0, 0, type, std::move(body)});
    return 0;
  }
  if (tickets_.size() >= kMaxTickets) return 0;
  uint32_t t = next_ticket_++;
  if (next_ticket_ == 0) next_ticket_ = 1;
  Ticket& k = tickets_[t];
  k.deadline = now + std::chrono::milliseconds(cfg_.request_limit_ms);
  k.type = type;
  if (!valid || link_ != Link::kUp || stop_) {
    k.state = TState::kFailed;
    k.ready_at = now;
    return t;
  }
  out_.push_back({t, 0, type, std::move(body)});
  return t;
}

bool Client::SendEncodedPost(uint8_t type, std::vector<uint8_t> body) {
  const bool valid = (EmptyBodyType(type) || !body.empty()) && RequestDecodes(type, body, true);
  std::lock_guard<std::mutex> l(mu_);
  if (!valid) {
    ++counters_.encode_failures;
    return false;
  }
  if (link_ != Link::kUp || stop_) return false;
  out_.push_back({0, 0, type, std::move(body)});
  return true;
}

std::optional<std::shared_ptr<Client::SyncWait>> Client::SyncRoundTrip(uint8_t type, std::vector<uint8_t> body,
                                                                       std::chrono::milliseconds timeout) {
  const bool valid = !body.empty() && RequestDecodes(type, body, false);
  std::unique_lock<std::mutex> l(mu_);
  if (!valid) {
    ++counters_.encode_failures;
    return std::nullopt;
  }
  if (link_ != Link::kUp || stop_) return std::nullopt;
  auto slot = std::make_shared<SyncWait>();
  slot->type = type;
  uint32_t sid = next_sync_id_++;
  while (sid == 0 || sync_waits_.count(sid) != 0) {
    sid = next_sync_id_++;
  }
  if (next_sync_id_ == 0) next_sync_id_ = 1;
  sync_waits_[sid] = slot;
  out_.push_back({0, sid, type, std::move(body)});
  const auto wait_for = std::max(timeout, std::chrono::milliseconds::zero());
  sync_cv_.wait_until(l, Clock::now() + wait_for, [&] { return slot->done || stop_.load(); });
  sync_waits_.erase(sid);
  if (slot->seq != 0) {
    auto it = seq_to_sync_.find(slot->seq);
    if (it != seq_to_sync_.end() && it->second == sid) seq_to_sync_.erase(it);
  }
  if (!slot->done || !slot->ok) return std::nullopt;
  return slot;
}

uint32_t Client::Submit(uint8_t type, std::vector<uint8_t> body) {
  // A request with a reply: RTT_REPORT has none, so it is a Post only.
  if (type == wire::kTypeRttReport) {
    auto now = Clock::now();
    std::lock_guard<std::mutex> l(mu_);
    ExpireLocked(now);
    ++counters_.encode_failures;
    if (tickets_.size() >= kMaxTickets) return 0;
    uint32_t t = next_ticket_++;
    if (next_ticket_ == 0) next_ticket_ = 1;
    Ticket& k = tickets_[t];
    k.state = TState::kFailed;
    k.deadline = now + std::chrono::milliseconds(cfg_.request_limit_ms);
    k.ready_at = now;
    return t;
  }
  return Enqueue(type, std::move(body), false);
}

void Client::Post(uint8_t type, std::vector<uint8_t> body) { Enqueue(type, std::move(body), true); }

void Client::SetLocalCatalog(std::vector<uint8_t> bytes) {
  if (bytes.size() > wire::kMaxCatalog) {
    {
      std::lock_guard<std::mutex> l(mu_);
      ++counters_.encode_failures;
    }
    Say("error: local catalog over limit (" + std::to_string(bytes.size()) + " bytes): ignored");
    return;
  }
  std::vector<uint8_t> wire_body = wire::Encode(wire::CatalogSet{bytes});
  std::lock_guard<std::mutex> l(mu_);
  local_catalog_ = std::move(bytes);
  has_local_catalog_ = true;
  if (link_ == Link::kUp && !stop_ && !wire_body.empty()) {
    out_.push_back({0, 0, wire::kTypeCatalogSet, std::move(wire_body)});
  }
}

void Client::ClaimPromo(std::string_view id, uint8_t stage, uint8_t lobby_id) {
  std::vector<uint8_t> body = wire::Encode(wire::PromoClaim{std::string(id), stage, lobby_id});
  if (body.empty()) return;
  std::lock_guard<std::mutex> l(mu_);
  for (const auto& p : pending_promo_claims_) {
    if (p.id == id && p.stage == stage && p.lobby_id == lobby_id) return;
  }
  pending_promo_claims_.push_back(PendingPromoClaim{std::string(id), stage, lobby_id, std::move(body), 0, {}});
}

void Client::SendPromoClaim(std::string_view id, uint8_t stage, uint8_t lobby_id) {
  ClaimPromo(id, stage, lobby_id);
}

bool Client::SyncPromoClaim(std::string_view id, uint8_t stage, uint8_t lobby_id, std::chrono::milliseconds timeout) {
  std::vector<uint8_t> body = wire::Encode(wire::PromoClaim{std::string(id), stage, lobby_id});
  return SyncRoundTrip(wire::kTypePromoClaim, std::move(body), timeout).has_value();
}

bool Client::SendPromoPresentClaim(const wire::PromoPresentClaim& msg, std::chrono::milliseconds timeout) {
  return SyncRoundTrip(wire::kTypePromoPresentClaim, wire::Encode(msg), timeout).has_value();
}

bool Client::PostPromoPresentClaim(const wire::PromoPresentClaim& msg) {
  return SendEncodedPost(wire::kTypePromoPresentClaim, wire::Encode(msg));
}

bool Client::SendMatchStart(const wire::MatchStart& msg) {
  return SendEncodedPost(wire::kTypeMatchStart, wire::Encode(msg));
}

bool Client::SendMatchStartEx(const wire::MatchStartEx& msg) {
  return SendEncodedPost(wire::kTypeMatchStartEx, wire::Encode(msg));
}

bool Client::SendMatchResult(const wire::MatchResult& msg) {
  return SendEncodedPost(wire::kTypeMatchResult, wire::Encode(msg));
}

bool Client::SendRoomBonusClaim(const wire::RoomBonusClaim& msg) {
  return SendEncodedPost(wire::kTypeRoomBonusClaim, wire::Encode(msg));
}

bool Client::SendEconomyMigrate(const wire::EconomyMigrate& msg) {
  return SendEncodedPost(wire::kTypeEconomyMigrate, wire::Encode(msg));
}

bool Client::SendEconomyEquip(const wire::EconomyEquip& msg) {
  return SendEncodedPost(wire::kTypeEconomyEquip, wire::Encode(msg));
}

bool Client::SendRttReport(const wire::RttReport& msg) {
  if (link() != Link::kUp) return false;
  return SendEncodedPost(wire::kTypeRttReport, wire::Encode(msg));
}

std::optional<wire::EconomyState> Client::SyncEconomyBuy(const wire::EconomyBuy& msg,
                                                         std::chrono::milliseconds timeout) {
  auto slot = SyncRoundTrip(wire::kTypeEconomyBuy, wire::Encode(msg), timeout);
  if (!slot) return std::nullopt;
  return (*slot)->economy;
}

std::optional<wire::EconomyState> Client::SyncEconomyMilestone(const wire::EconomyMilestone& msg,
                                                               std::chrono::milliseconds timeout) {
  auto slot = SyncRoundTrip(wire::kTypeEconomyMilestone, wire::Encode(msg), timeout);
  if (!slot) return std::nullopt;
  return (*slot)->economy;
}

bool Client::QueueStatsWrite(std::vector<uint8_t> body) {
  const bool valid = wire::DecodeStatsWrite(body).has_value();
  {
    std::lock_guard<std::mutex> l(mu_);
    if (!valid) {
      ++counters_.encode_failures;
      return false;
    }
    if (!cfg_.outbox || !thread_running_ || stop_ || retry_first_) return false;  // Task 11: the retry is offline
    stats_in_.push_back(std::move(body));
  }
  cv_.notify_all();  // wakes the reconnect wait (the thread files the body at once)
  return true;
}

// ---- Task 16a: stats writes, the client's thread only ----

// Every handed-over body to the outbox, oldest first; the outbox is called with mu_ free.
void Client::FileHandOvers() {
  std::deque<std::vector<uint8_t>> in;
  {
    std::lock_guard<std::mutex> l(mu_);
    in.swap(stats_in_);
  }
  if (!cfg_.outbox) return;
  uint32_t refused = 0;
  for (const auto& b : in) refused += cfg_.outbox->Append(b) ? 0 : 1;
  if (refused == 0) return;
  {
    std::lock_guard<std::mutex> l(mu_);
    counters_.stats_full += refused;  // fix round 1 (G2)
  }
  Say("error: " + std::to_string(refused) + " stats write(s) not kept: the unsent list is full");
}

// Sends the oldest write when none is in flight and it is due (after an ACK 7: stats_due_). A front record that does
// not decode is dropped by its first 16 bytes.
void Client::StatsStep(Conn* c) {
  if (!cfg_.outbox) return;
  const auto now = Clock::now();
  if (stats_inflight_) {
    if (now - stats_sent_at_ < std::chrono::milliseconds(cfg_.request_limit_ms)) return;
    stats_inflight_ = false;  // no ACK in time: the same write again below
  }
  if (now < stats_due_) return;
  while (true) {
    const std::vector<std::vector<uint8_t>> all = cfg_.outbox->All();
    if (all.empty()) return;
    const std::vector<uint8_t>& front = all.front();
    std::array<uint8_t, 16> id{};
    std::copy(front.begin(), front.begin() + std::min<size_t>(16, front.size()), id.begin());
    if (!wire::DecodeStatsWrite(front).has_value()) {
      {
        std::lock_guard<std::mutex> l(mu_);
        ++counters_.encode_failures;
      }
      Say("error: an unsent record is not a stats write: dropped");
      if (front.size() < 16) return;  // cannot be named; Unsent never holds one (its kMinBody)
      cfg_.outbox->Acked(id);
      stats_front_sent_ = false;
      continue;
    }
    if (id != stats_front_id_) {
      stats_front_id_ = id;
      stats_front_sent_ = false;
    }
    const uint32_t seq = c->send_seq + 1;
    if (!QueueFrame(c, wire::kTypeStatsWrite, front)) return;
    stats_inflight_ = true;
    stats_seq_ = seq;
    stats_sent_at_ = now;
    std::lock_guard<std::mutex> l(mu_);
    ++counters_.stats_sent;
    if (stats_front_sent_) ++counters_.stats_resent;
    stats_front_sent_ = true;
    return;
  }
}

// A reply whose req is the write in flight. ACK 0/1: done; 2 (and any status WIRE.md does not give a STATS_WRITE):
// refused for good; 7: the same write after stats_retry_ms; another type: the same write again at once.
bool Client::StatsAck(uint8_t type, std::span<const uint8_t> body) {
  if (!stats_inflight_ || body.size() < 4 || Le32(body.data()) != stats_seq_) return false;
  stats_inflight_ = false;
  if (type != wire::kTypeAck) {
    std::lock_guard<std::mutex> l(mu_);
    ++counters_.late_replies;
    return true;
  }
  const uint8_t status = body[4];
  if (status == 7) {
    stats_due_ = Clock::now() + std::chrono::milliseconds(cfg_.stats_retry_ms);
    std::lock_guard<std::mutex> l(mu_);
    ++counters_.stats_rate;
    return true;
  }
  if (cfg_.outbox) cfg_.outbox->Acked(stats_front_id_);
  stats_front_sent_ = false;
  if (status == 0 || status == 1) {
    std::lock_guard<std::mutex> l(mu_);
    ++counters_.stats_acked;
    return true;
  }
  {
    std::lock_guard<std::mutex> l(mu_);
    ++counters_.stats_refused;
  }
  Say("error: stats write refused by the server (status " + std::to_string(status) + "): dropped, never resent");
  return true;
}

// The thread ends: QueueStatsWrite is false from here on; the bodies handed over before are filed (outside mu_).
void Client::EndThread() {
  {
    std::lock_guard<std::mutex> l(mu_);
    thread_running_ = false;
  }
  FileHandOvers();
}

Client::Poll Client::Take(uint32_t ticket, uint8_t* type, std::vector<uint8_t>* body) {
  std::lock_guard<std::mutex> l(mu_);
  auto it = tickets_.find(ticket);
  if (it == tickets_.end()) return Poll::kFailed;
  Ticket& k = it->second;
  if ((k.state == TState::kQueued || k.state == TState::kSent) && Clock::now() < k.deadline) return Poll::kWaiting;
  Poll p = Poll::kFailed;
  if (k.state == TState::kReply) {
    if (type) *type = k.type;
    if (body) *body = std::move(k.body);
    p = Poll::kReply;
  }
  EraseSeqLocked(ticket, k.seq);
  tickets_.erase(it);
  return p;
}

// Seqs restart on each connection: a ticket from an earlier one may share its seq with a live ticket on this one, so
// the mapping is erased only while it still points to this ticket. Under mu_.
void Client::EraseSeqLocked(uint32_t ticket, uint32_t seq) {
  if (seq == 0) return;
  auto st = seq_to_ticket_.find(seq);
  if (st != seq_to_ticket_.end() && st->second == ticket) seq_to_ticket_.erase(st);
}

bool Client::Ready(uint32_t ticket) const {
  std::lock_guard<std::mutex> l(mu_);
  auto it = tickets_.find(ticket);
  if (it == tickets_.end()) return true;
  const Ticket& k = it->second;
  return k.state == TState::kReply || k.state == TState::kFailed || Clock::now() >= k.deadline;
}

std::optional<uint8_t> Client::PeekReplyStatus(uint32_t ticket, uint8_t* out_type) const {
  std::lock_guard<std::mutex> l(mu_);
  auto it = tickets_.find(ticket);
  if (it == tickets_.end()) return std::nullopt;
  const Ticket& k = it->second;
  if (k.state != TState::kReply) return std::nullopt;
  if (k.type == wire::kTypeRoomJoined) {
    const auto m = wire::DecodeRoomJoined(k.body);
    if (!m) return std::nullopt;
    if (out_type) *out_type = k.type;
    return m->status;
  }
  if (k.type == wire::kTypeAck) {
    const auto m = wire::DecodeAck(k.body);
    if (!m) return std::nullopt;
    if (out_type) *out_type = k.type;
    return m->status;
  }
  return std::nullopt;
}

bool Client::TakeMembers(wire::Members* out) {
  std::lock_guard<std::mutex> l(mu_);
  if (members_.empty()) return false;
  *out = std::move(members_.front());
  members_.pop_front();
  return true;
}

bool Client::TakeMemberCatalog(wire::MemberCatalog* out) {
  std::lock_guard<std::mutex> l(mu_);
  if (member_catalogs_.empty()) return false;
  *out = std::move(member_catalogs_.front());
  member_catalogs_.pop_front();
  return true;
}

bool Client::TakeRoomGone(wire::RoomGone* out) {
  std::lock_guard<std::mutex> l(mu_);
  if (gone_.empty()) return false;
  *out = gone_.front();
  gone_.pop_front();
  return true;
}

bool Client::TakeMatchSettled(wire::MatchSettled* out) {
  if (!out) return false;
  std::lock_guard<std::mutex> l(mu_);
  if (match_settled_.empty()) return false;
  *out = match_settled_.front();
  match_settled_.pop_front();
  return true;
}

Client::Link Client::link() const {
  std::lock_guard<std::mutex> l(mu_);
  return link_;
}

uint32_t Client::signins() const {
  std::lock_guard<std::mutex> l(mu_);
  return signins_;
}

std::array<uint8_t, 16> Client::udp_ticket() const {
  std::lock_guard<std::mutex> l(mu_);
  return udp_ticket_;
}

bool Client::server_address(std::array<uint8_t, 4>* ip, uint16_t* port) const {
  std::lock_guard<std::mutex> l(mu_);
  if (!has_server_address_) return false;
  if (ip) *ip = server_ip_;
  if (port) *port = server_port_;
  return true;
}

ClientCounters Client::counters() const {
  std::lock_guard<std::mutex> l(mu_);
  return counters_;
}

Refusal Client::last_refuse() const {
  std::lock_guard<std::mutex> l(mu_);
  return last_refuse_;
}

std::optional<uint32_t> Client::room_now() const {
  std::lock_guard<std::mutex> l(mu_);
  return room_now_;
}

// R70: a ticket replied or failed (or past its limit, which is when it failed) and not taken within
// 2 x request_limit_ms after that is dropped and counted, so its slot frees. Under mu_.
void Client::ExpireLocked(Clock::time_point now) {
  const auto keep = 2 * std::chrono::milliseconds(cfg_.request_limit_ms);
  for (auto it = tickets_.begin(); it != tickets_.end();) {
    const Ticket& k = it->second;
    bool ready = k.state == TState::kReply || k.state == TState::kFailed;
    Clock::time_point since = ready ? k.ready_at : k.deadline;
    if ((ready || now >= k.deadline) && now - since >= keep) {
      EraseSeqLocked(it->first, k.seq);
      ++counters_.tickets_expired;
      it = tickets_.erase(it);
    } else {
      ++it;
    }
  }
}

bool Client::ThreadRunning() const {
  std::lock_guard<std::mutex> l(mu_);
  return thread_running_;
}

// Every ticket not yet answered fails (a loss, Stop); queued requests are dropped with them. Under mu_.
void Client::FailWaitingLocked() {
  auto now = Clock::now();
  for (auto& [t, k] : tickets_) {
    if (k.state == TState::kQueued || k.state == TState::kSent) {
      // a ticket already past its limit failed then, not now (R70 expiry counts from then)
      k.ready_at = now < k.deadline ? now : k.deadline;
      k.state = TState::kFailed;
    }
  }
  seq_to_ticket_.clear();
  post_seqs_.clear();
  out_.clear();
  for (auto& [sid, slot] : sync_waits_) {
    slot->ok = false;
    slot->done = true;
  }
  sync_waits_.clear();
  seq_to_sync_.clear();
  sync_cv_.notify_all();
  for (auto& p : pending_promo_claims_) {
    p.inflight_seq = 0;
    p.due_at = {};
  }
}

void Client::QueueAutoRequestsLocked() {
  if (cfg_.detect_conn_type) {
    std::vector<uint8_t> ct_body = wire::Encode(wire::ConnTypeSet{local_conn_type_});
    if (!ct_body.empty()) out_.push_back({0, 0, wire::kTypeConnTypeSet, std::move(ct_body)});
  }
  if (has_local_catalog_) {
    std::vector<uint8_t> wire_body = wire::Encode(wire::CatalogSet{local_catalog_});
    if (!wire_body.empty()) out_.push_back({0, 0, wire::kTypeCatalogSet, std::move(wire_body)});
  }
  out_.push_back({0, 0, wire::kTypePromoList, {}});
  out_.push_back({0, 0, wire::kTypeEconomyGet, {}});
  if (cfg_.on_friends_state) {
    out_.push_back({0, 0, wire::kTypeFriendsSync, {}});
  }
}

// ---- the client thread ----

SignIn Client::Handshake(Conn* c, Clock::time_point deadline) {
  SignIn r;  // kNoAnswer
  uint32_t addr = 0;
  // Fix round 1 (F2, R135): every wait slice of the handshake files the game's stats hand-overs (the protocol and its
  // deadlines are unchanged). The resolve of a host NAME is one blocking OS call and cannot be sliced.
  const std::function<void()> slice = [this] { FileHandOvers(); };
  slice();
  if (!ResolveV4(cfg_.host, &addr)) return r;
  c->sock = ConnectV4(addr, cfg_.port, deadline, stop_, slice);
  if (c->sock == kBad) return r;
  {  // R89: the room carrier's server address is this connection's
    std::lock_guard<std::mutex> l(mu_);
    std::memcpy(server_ip_.data(), &addr, 4);
    server_port_ = cfg_.port;
    has_server_address_ = true;
  }
  c->have = 0;
  c->out.clear();
  c->keyed = false;

  // HELLO (client seq 1, zero mac)
  crypto::Key32 eph{};
  wire::Hello hello;
  hello.proto = wire::kProto;
  hello.build_id = cfg_.build_id;
  if (!crypto::OsRandom(eph) || !crypto::OsRandom(hello.client_nonce)) return r;
  hello.client_eph = crypto::X25519Public(eph);
  std::vector<uint8_t> hello_body = wire::Encode(hello);
  if (hello_body.empty()) {
    std::lock_guard<std::mutex> l(mu_);
    ++counters_.encode_failures;
    return r;
  }
  std::vector<uint8_t> f = wire::Frame({}, wire::kDirClient, wire::kTypeHello, 1, hello_body);
  if (f.empty() || !SendAll(c, f, deadline, stop_, slice)) return r;
  c->send_seq = 1;

  // CHALLENGE or REFUSE (server seq 1, zero mac)
  size_t n = 0;
  Rf rf = ReadFrameInto(c, deadline, stop_, &n, slice);
  if (rf == Rf::kBadLen) return SignIn{SignIn::Result::kBadServer};
  if (rf != Rf::kOk) return r;
  wire::FrameError fe = wire::FrameError::kNone;
  std::vector<uint8_t> frame(c->in.begin(), c->in.begin() + n);
  Consume(c, n);
  auto fv = wire::Unframe({}, wire::kDirServer, 1, frame, &fe);
  if (!fv) return SignIn{SignIn::Result::kBadServer};
  if (fv->type == wire::kTypeRefuse) {
    auto rv = wire::DecodeRefuse(fv->body);
    if (!rv) return SignIn{SignIn::Result::kBadServer};
    SignIn x{SignIn::Result::kRefused};
    x.refuse_code = rv->code;
    x.refuse_text = SanitiseRefuseText(rv->text);
    return x;
  }
  if (fv->type != wire::kTypeChallenge) return SignIn{SignIn::Result::kBadServer};
  std::vector<uint8_t> ch_body(fv->body.begin(), fv->body.end());
  auto ch = wire::DecodeChallenge(ch_body);
  if (!ch) return SignIn{SignIn::Result::kBadServer};
  static constexpr char kSrv[] = "D4RO-srv-v1";
  std::vector<uint8_t> msg(kSrv, kSrv + sizeof kSrv - 1);
  msg.insert(msg.end(), hello_body.begin(), hello_body.end());
  msg.insert(msg.end(), ch->server_eph.begin(), ch->server_eph.end());
  msg.insert(msg.end(), ch->server_nonce.begin(), ch->server_nonce.end());
  if (!crypto::Ed25519Verify(cfg_.server_key, msg, ch->sig)) return SignIn{SignIn::Result::kBadServer};
  crypto::Key32 shared{};
  if (!crypto::X25519Shared(eph, ch->server_eph, &shared)) return SignIn{SignIn::Result::kBadServer};
  std::vector<uint8_t> t_in = hello_body;
  t_in.insert(t_in.end(), ch_body.begin(), ch_body.end());
  crypto::Hash64 t = crypto::Sha512(t_in);
  std::vector<uint8_t> k_in(shared.begin(), shared.end());
  k_in.insert(k_in.end(), t.begin(), t.end());
  crypto::Hash64 kh = crypto::Sha512(k_in);
  std::copy(kh.begin(), kh.begin() + 32, c->key.begin());
  c->keyed = true;

  // SIGNIN (client seq 2, key K): has_fp 0 and a zero fp (plan D24)
  wire::Signin si;
  si.pubkey = crypto::Ed25519Public(id_.seed);
  si.name = id_.name;
  si.has_fp = 0;
  static constexpr char kCli[] = "D4RO-cli-v1";
  std::vector<uint8_t> smsg(kCli, kCli + sizeof kCli - 1);
  smsg.insert(smsg.end(), t.begin(), t.end());
  si.sig = crypto::Ed25519Sign(id_.seed, smsg);
  std::vector<uint8_t> si_body = wire::Encode(si);
  if (si_body.empty()) {
    std::lock_guard<std::mutex> l(mu_);
    ++counters_.encode_failures;
    return r;
  }
  f = wire::Frame(c->key, wire::kDirClient, wire::kTypeSignin, 2, si_body);
  if (f.empty() || !SendAll(c, f, deadline, stop_, slice)) return r;
  c->send_seq = 2;

  // WELCOME (server seq 2, key K) or REFUSE (server seq 2, zero mac: ledger R11)
  rf = ReadFrameInto(c, deadline, stop_, &n, slice);
  if (rf == Rf::kBadLen) return SignIn{SignIn::Result::kBadServer};
  if (rf != Rf::kOk) return r;
  frame.assign(c->in.begin(), c->in.begin() + n);
  Consume(c, n);
  if (frame[4] == wire::kTypeRefuse) {
    fv = wire::Unframe({}, wire::kDirServer, 2, frame, &fe);
    auto rv = fv ? wire::DecodeRefuse(fv->body) : std::nullopt;
    if (!rv) return SignIn{SignIn::Result::kBadServer};
    SignIn x{SignIn::Result::kRefused};
    x.refuse_code = rv->code;
    x.refuse_text = SanitiseRefuseText(rv->text);
    return x;
  }
  fv = wire::Unframe(c->key, wire::kDirServer, 2, frame, &fe);
  if (!fv || fv->type != wire::kTypeWelcome) return SignIn{SignIn::Result::kBadServer};
  auto w = wire::DecodeWelcome(fv->body);
  if (!w) return SignIn{SignIn::Result::kBadServer};
  // review C2: the number and xuid follow WIRE.md W3 (the server never issues another), or nothing is adopted
  if (!ValidNumber(w->number) || w->xuid != XuidOf(w->number)) return SignIn{SignIn::Result::kBadServer};
  c->recv_seq = 2;
  c->last_queued = Clock::now();
  c->last_recv = c->last_queued;
  SignIn ok{SignIn::Result::kOk};
  ok.number = w->number;
  ok.xuid = w->xuid;
  ok.udp_ticket = w->udp_ticket;
  ok.udp_port = w->udp_port;
  ok.views = std::move(w->views);
  return ok;
}

bool Client::QueueFrame(Conn* c, uint8_t type, std::span<const uint8_t> body) {
  if (body.empty() && !EmptyBodyType(type)) return false;  // item 13: never frame an encode failure
  std::vector<uint8_t> f = wire::Frame(c->key, wire::kDirClient, type, c->send_seq + 1, body);
  if (f.empty()) return false;
  ++c->send_seq;
  c->out.insert(c->out.end(), f.begin(), f.end());
  c->last_queued = Clock::now();
  return true;
}

// One whole frame from the server after the sign-in. False: the connection is to be closed (*end says why).
bool Client::HandleFrame(Conn* c, std::span<const uint8_t> bytes, End* end) {
  *end = End::kLost;
  wire::FrameError fe = wire::FrameError::kNone;
  auto fv = wire::Unframe(c->key, wire::kDirServer, c->recv_seq + 1, bytes, &fe);
  if (!fv) {
    Say(fe == wire::FrameError::kMac ? "bad frame from the server (mac): connection closed"
                                     : "bad frame from the server (seq or len): connection closed");
    return false;
  }
  ++c->recv_seq;
  const uint8_t type = fv->type;
  std::span<const uint8_t> body = fv->body;
  if (IsReplyType(type)) {
    if (!ReplyDecodes(type, body)) {
      Say("malformed reply from the server: connection closed");
      return false;
    }
    if (StatsAck(type, body)) return true;  // Task 16a: the stats write in flight (the outbox is called with mu_ free)
    std::optional<wire::EconomyState> es;
    if (type == wire::kTypeEconomyState) {
      es = wire::DecodeEconomyState(body);
      if (es && cfg_.on_economy_state) cfg_.on_economy_state(*es);  // outside mu_
      if (es && es->req == 0) return true;  // unsolicited push (e.g. after PROMO_CLAIM)
    }
    uint32_t req = Le32(body.data());
    if (type == wire::kTypeFriendsState && req == 0) {
      auto fs = wire::DecodeFriendsState(body);
      if (fs && cfg_.on_friends_state) cfg_.on_friends_state(*fs);  // outside mu_
      return true;
    }
    bool dispatch_friends_state = false;
    {
      std::lock_guard<std::mutex> l(mu_);
      auto ss = seq_to_sync_.find(req);
      if (ss != seq_to_sync_.end()) {
        const uint32_t sid = ss->second;
        seq_to_sync_.erase(ss);
        auto sw = sync_waits_.find(sid);
        if (sw != sync_waits_.end()) {
          auto& slot = sw->second;
          if (es && (slot->type == wire::kTypeEconomyBuy || slot->type == wire::kTypeEconomyMilestone)) {
            slot->economy = std::move(*es);
            slot->ok = true;
            slot->done = true;
          } else if (type == wire::kTypeAck &&
                     (slot->type == wire::kTypePromoClaim || slot->type == wire::kTypePromoPresentClaim)) {
            slot->ok = (body[4] == 0);
            slot->done = true;
            ++counters_.post_replies;
            if (body[4] != 0) ++counters_.post_nonzero;
          } else if (type == wire::kTypeAck &&
                     (slot->type == wire::kTypeEconomyBuy || slot->type == wire::kTypeEconomyMilestone)) {
            slot->ok = false;
            slot->done = true;
            ++counters_.post_replies;
            if (body[4] != 0) ++counters_.post_nonzero;
          } else {
            slot->ok = false;
            slot->done = true;
            ++counters_.late_replies;
          }
          sync_cv_.notify_all();
          return true;
        }
        ++counters_.late_replies;
        return true;
      }
      auto st = seq_to_ticket_.find(req);
      if (st != seq_to_ticket_.end()) {
        auto it = tickets_.find(st->second);
        seq_to_ticket_.erase(st);
        if (it != tickets_.end() && it->second.state == TState::kSent && Clock::now() < it->second.deadline) {
          it->second.state = TState::kReply;
          it->second.ready_at = Clock::now();
          it->second.type = type;
          it->second.body.assign(body.begin(), body.end());
          return true;
        }
        ++counters_.late_replies;
        return true;
      }
      auto pc = std::find_if(pending_promo_claims_.begin(), pending_promo_claims_.end(),
                             [req](const PendingPromoClaim& p) { return p.inflight_seq == req; });
      if (pc != pending_promo_claims_.end()) {
        if (type == wire::kTypeAck && (body[4] == 0 || body[4] == 2)) {
          pending_promo_claims_.erase(pc);
        } else {
          pc->inflight_seq = 0;
          pc->due_at = Clock::now() + std::chrono::milliseconds(cfg_.stats_retry_ms);
        }
        ++counters_.post_replies;
        if (type == wire::kTypeAck && body[4] != 0) ++counters_.post_nonzero;
        return true;
      }
      auto ps = std::find(post_seqs_.begin(), post_seqs_.end(), req);
      if (ps != post_seqs_.end()) {
        post_seqs_.erase(ps);
        ++counters_.post_replies;
        if (type == wire::kTypeAck && body[4] != 0) ++counters_.post_nonzero;
        if (type == wire::kTypeFriendsState) {
          dispatch_friends_state = true;
        } else {
          return true;
        }
      } else {
        ++counters_.late_replies;
        return true;
      }
    }
    if (dispatch_friends_state && cfg_.on_friends_state) {
      if (auto fs = wire::DecodeFriendsState(body)) cfg_.on_friends_state(*fs);  // outside mu_
    }
    return true;
  }
  switch (type) {
    case wire::kTypePong: {
      auto p = wire::DecodePong(body);
      if (!p) return false;
      std::lock_guard<std::mutex> l(mu_);
      ++counters_.pongs_received;  // never handed to the game
      return true;
    }
    case wire::kTypePing: {
      if (!wire::DecodePing(body)) return false;
      std::vector<uint8_t> pong = wire::Encode(wire::Pong{fv->seq});
      if (!QueueFrame(c, wire::kTypePong, pong)) return false;
      std::lock_guard<std::mutex> l(mu_);
      ++counters_.pongs_sent;
      return true;
    }
    case wire::kTypeMembers: {
      auto m = wire::DecodeMembers(body);
      if (!m) return false;
      std::lock_guard<std::mutex> l(mu_);
      members_.push_back(std::move(*m));
      if (members_.size() > kMaxPushes) members_.pop_front(), ++counters_.push_drops;
      return true;
    }
    case wire::kTypeMemberCatalog: {
      auto mc = wire::DecodeMemberCatalog(body);
      if (!mc) return false;
      std::lock_guard<std::mutex> l(mu_);
      member_catalogs_.push_back(std::move(*mc));
      if (member_catalogs_.size() > kMaxCatalogPushes) member_catalogs_.pop_front(), ++counters_.push_drops;
      return true;
    }
    case wire::kTypeRoomGone: {
      auto g = wire::DecodeRoomGone(body);
      if (!g) return false;
      std::lock_guard<std::mutex> l(mu_);
      gone_.push_back(*g);
      if (gone_.size() > kMaxPushes) gone_.pop_front(), ++counters_.push_drops;
      return true;
    }
    case wire::kTypeReplaced:
      if (!wire::DecodeReplaced(body)) return false;
      *end = End::kReplaced;
      return false;
    case wire::kTypePromos: {
      auto p = wire::DecodePromos(body);
      if (!p) {
        Say("malformed PROMOS from the server: connection closed");
        return false;
      }
      if (cfg_.on_promos) cfg_.on_promos(*p);
      return true;
    }
    case wire::kTypeMatchSettled: {
      auto ms = wire::DecodeMatchSettled(body);
      if (!ms) {
        Say("malformed MATCH_SETTLED from the server: connection closed");
        return false;
      }
      if (cfg_.on_match_settled) {
        cfg_.on_match_settled(*ms);
      } else {
        std::lock_guard<std::mutex> l(mu_);
        match_settled_.push_back(*ms);
        if (match_settled_.size() > kMaxPushes) match_settled_.pop_front(), ++counters_.push_drops;
      }
      return true;
    }
    case wire::kTypeFriendPresencePush: {
      auto fp = wire::DecodeFriendPresencePush(body);
      if (!fp) {
        Say("malformed FRIEND_PRESENCE_PUSH from the server: connection closed");
        return false;
      }
      if (cfg_.on_friend_presence) cfg_.on_friend_presence(*fp);
      return true;
    }
    case wire::kTypeFriendEventPush: {
      auto fe = wire::DecodeFriendEventPush(body);
      if (!fe) {
        Say("malformed FRIEND_EVENT_PUSH from the server: connection closed");
        return false;
      }
      if (cfg_.on_friend_event) cfg_.on_friend_event(*fe);
      return true;
    }
    case wire::kTypeFriendInvitePush: {
      auto fi = wire::DecodeFriendInvitePush(body);
      if (!fi) {
        Say("malformed FRIEND_INVITE_PUSH from the server: connection closed");
        return false;
      }
      if (cfg_.on_friend_invite) cfg_.on_friend_invite(*fi);
      return true;
    }
    default:
      Say("unexpected frame type from the server: connection closed");
      return false;
  }
}

Client::End Client::Serve(Conn* c) {
  std::vector<uint8_t> frame;
  while (true) {
    if (stop_.load()) return End::kStop;
    // Durable promo claims: send any un-ACKed claims due now before draining out_ (so on reconnect they go before
    // PROMO_LIST).
    struct DueClaim {
      std::string id;
      uint8_t stage = 0;
      uint8_t lobby_id = 0;
      std::vector<uint8_t> body;
    };
    std::vector<DueClaim> due_claims;
    {
      const auto now = Clock::now();
      std::lock_guard<std::mutex> l(mu_);
      for (const auto& p : pending_promo_claims_) {
        if (p.inflight_seq == 0 && now >= p.due_at) {
          due_claims.push_back(DueClaim{p.id, p.stage, p.lobby_id, p.body});
        }
      }
    }
    for (const auto& dc : due_claims) {
      const uint32_t seq = c->send_seq + 1;
      if (!QueueFrame(c, wire::kTypePromoClaim, dc.body)) {
        std::lock_guard<std::mutex> l(mu_);
        ++counters_.encode_failures;
        continue;
      }
      std::lock_guard<std::mutex> l(mu_);
      for (auto& p : pending_promo_claims_) {
        if (p.id == dc.id && p.stage == dc.stage && p.lobby_id == dc.lobby_id && p.inflight_seq == 0) {
          p.inflight_seq = seq;
          break;
        }
      }
    }
    // requests: moved out under the lock, framed outside it, their seqs recorded under it again
    std::deque<Out> batch;
    {
      std::lock_guard<std::mutex> l(mu_);
      batch.swap(out_);
    }
    for (auto& o : batch) {
      bool alive = true;
      if (o.ticket != 0) {
        std::lock_guard<std::mutex> l(mu_);
        auto it = tickets_.find(o.ticket);
        alive = it != tickets_.end() && it->second.state == TState::kQueued && Clock::now() < it->second.deadline;
      } else if (o.sync_id != 0) {
        std::lock_guard<std::mutex> l(mu_);
        alive = sync_waits_.find(o.sync_id) != sync_waits_.end() && !stop_.load();
      }
      if (!alive) continue;  // taken, timed out, failed or past its limit: never sent late
      uint32_t seq = c->send_seq + 1;
      bool framed = QueueFrame(c, o.type, o.body);
      std::lock_guard<std::mutex> l(mu_);
      auto it = o.ticket != 0 ? tickets_.find(o.ticket) : tickets_.end();  // never recreated if taken meanwhile
      auto sw = o.sync_id != 0 ? sync_waits_.find(o.sync_id) : sync_waits_.end();
      if (!framed) {
        ++counters_.encode_failures;
        if (it != tickets_.end()) it->second.state = TState::kFailed, it->second.ready_at = Clock::now();
        if (sw != sync_waits_.end()) {
          sw->second->ok = false;
          sw->second->done = true;
          sync_cv_.notify_all();
        }
        continue;
      }
      if (o.ticket != 0) {
        if (it == tickets_.end()) continue;
        it->second.state = TState::kSent;
        it->second.seq = seq;
        seq_to_ticket_[seq] = o.ticket;
      } else if (o.sync_id != 0) {
        if (sw == sync_waits_.end()) continue;
        sw->second->seq = seq;
        seq_to_sync_[seq] = o.sync_id;
      } else if (o.type != wire::kTypeRttReport) {
        post_seqs_.push_back(seq);
        if (post_seqs_.size() > kMaxPostSeqs) post_seqs_.pop_front();
      }
    }
    // Task 16a: the game's stats writes to the outbox, then the oldest one out when none is in flight
    FileHandOvers();
    StatsStep(c);
    // keep-alive (WIRE.md W4): PING after keepalive_ms with no frame sent, and (ruling R74) once per receive-silence
    // after keepalive_ms with no frame received: Go PINGs only when IT has received nothing, and a client that keeps
    // Posting reply-less RTT_REPORTs is never send-silent, so without this nothing would come back and the idle bound
    // below would drop a live connection. Any reply to our PING (PONG, or ACK 7 over the rate) refreshes last_recv.
    auto now = Clock::now();
    const auto keepalive = std::chrono::milliseconds(cfg_.keepalive_ms);
    bool send_quiet = c->out.empty() && now - c->last_queued >= keepalive;
    bool recv_quiet = now - c->last_recv >= keepalive && c->pinged_for != c->last_recv;
    if (send_quiet || recv_quiet) {
      if (!QueueFrame(c, wire::kTypePing, wire::Encode(wire::Ping{}))) return End::kLost;
      c->ping_seq = c->send_seq;
      c->pinged_for = c->last_recv;
      std::lock_guard<std::mutex> l(mu_);
      ++counters_.pings_sent;
    }
    // receive-idle bound (WIRE.md W4): a live server sends something (at least its PING or our PONG) well inside it
    if (now - c->last_recv >= std::chrono::milliseconds(cfg_.recv_idle_ms)) {
      Say("no frame from the server within the idle limit: connection closed");
      std::lock_guard<std::mutex> l(mu_);
      ++counters_.idle_losses;
      return End::kLost;
    }
    // one slice: read whatever came, send what can go (reading never waits on a send: ruling R16)
    int ev = WaitIo(c->sock, !c->out.empty(), kSliceMs);
    if (ev & 4) return End::kLost;
    if (ev & 2) {
      size_t sent = 0;
      if (SendSome(c->sock, c->out.data(), c->out.size(), &sent) == Io::kClosed) return End::kLost;
      c->out.erase(c->out.begin(), c->out.begin() + sent);
    }
    if (ev & 1) {
      size_t got = 0;
      Io io = RecvSome(c->sock, c->in.data() + c->have, c->in.size() - c->have, &got);
      if (io == Io::kClosed) {
        Say("the server closed the connection");
        return End::kLost;
      }
      c->have += got;
    }
    // every whole frame buffered (also bytes that came in behind WELCOME); len bounded before the rest is awaited
    while (c->have >= 4) {
      uint32_t len = Le32(c->in.data());
      if (len < wire::kFrameOverhead || len > wire::kMaxFrame) {
        Say("bad frame from the server (len): connection closed");
        return End::kLost;
      }
      size_t need = 4 + size_t(len);
      if (c->have < need) break;
      frame.assign(c->in.begin(), c->in.begin() + need);
      Consume(c, need);
      End end = End::kLost;
      c->last_recv = Clock::now();
      if (!HandleFrame(c, frame, &end)) return end;
    }
  }
}

// The reconnect schedule's wait before attempt `attempt` (reconnect_ms[0], [1], [2], then [3] for every later one): the
// whole wait; a stats hand-over wakes it to be filed (Task 16a) and the wait goes on to its end. Counts the attempt.
// False: Stop was asked (no attempt). Shared by the re-sign-in loop and the room-now retry (Task 11).
bool Client::ReconnectWait(size_t attempt) {
  uint32_t wait_ms = cfg_.reconnect_ms[std::min(attempt, cfg_.reconnect_ms.size() - 1)];
  const auto until = Clock::now() + std::chrono::milliseconds(wait_ms);
  while (true) {
    std::unique_lock<std::mutex> l(mu_);
    cv_.wait_until(l, until, [&] { return stop_.load() || !stats_in_.empty(); });
    if (stop_.load()) return false;
    if (!stats_in_.empty()) {
      l.unlock();
      FileHandOvers();
      continue;
    }
    ++counters_.signin_attempts;
    return true;
  }
}

// Server limits Task 11 (design 5.4b): the first sign-in was refused with code 3 (server full, too many new players).
// Signs in again on the reconnect schedule until a WELCOME (room_now_, the log line, on_room_now; nothing of it is
// adopted: link_, signins_, first_number_, udp_ticket_ untouched, the connection closed, the start stays offline), a
// permanent REFUSE or Stop. The caller ends the thread.
void Client::RoomNowRetry() {
  for (size_t attempt = 0;; ++attempt) {
    if (!ReconnectWait(attempt)) return;  // Stop
    Conn n;
    SignIn s = Handshake(&n, Clock::now() + std::chrono::milliseconds(cfg_.signin_wait_ms));
    if (stop_.load()) {  // a WELCOME seen after Stop is dropped; a callback already past this check still runs, and
                         // Stop waits for it
      n.Close();
      return;
    }
    if (s.result == SignIn::Result::kOk) {  // Handshake made a bad number or xuid kBadServer: a ValidNumber here
      n.Close();
      {
        std::lock_guard<std::mutex> l(mu_);
        room_now_ = s.number;
        last_refuse_ = {};  // R74: a refusal shows only while it is current
      }
      Say("room for you now (player " + std::to_string(s.number) + "): restart to play online");
      if (cfg_.on_room_now) cfg_.on_room_now(s.number);  // no lock held
      return;
    }
    n.Close();
    if (s.result == SignIn::Result::kRefused) {
      const bool permanent = PermanentRefuseCode(s.refuse_code);
      {
        std::lock_guard<std::mutex> l(mu_);
        last_refuse_ = {s.refuse_code, s.refuse_text};
        if (permanent) ++counters_.errors;
      }
      if (permanent) {
        Say("error: sign-in refused with code " + std::to_string(s.refuse_code) + ": the client stops");
        return;
      }
    }
    Say(std::string("room-now retry: ") + ResultName(s.result));  // code 3 or another code, no answer, bad server
  }
}

void Client::Run() {
  Conn c;
  SignIn r = Handshake(&c, start_deadline_);
  auto detect_conn = [&]() -> uint8_t {
    if (!cfg_.detect_conn_type) return wire::kConnUnknown;
    std::array<uint8_t, 4> ip{};
    uint16_t port = 0;
    {
      std::lock_guard<std::mutex> l(mu_);
      ip = server_ip_;
      port = server_port_;
    }
    const uint32_t ipv4_host =
        (uint32_t(ip[0]) << 24) | (uint32_t(ip[1]) << 16) | (uint32_t(ip[2]) << 8) | uint32_t(ip[3]);
    const uint8_t v = cfg_.detect_conn_type(ipv4_host, port);
    return v <= wire::kConnWifi ? v : wire::kConnUnknown;
  };
  const uint8_t init_conn_type = (r.result == SignIn::Result::kOk) ? detect_conn() : wire::kConnUnknown;
  bool keep = false;
  bool retry = false;
  {
    std::lock_guard<std::mutex> l(mu_);
    if (!gave_up_ && !stop_) {
      first_ = r;
      if (r.result == SignIn::Result::kRefused) last_refuse_ = {r.refuse_code, r.refuse_text};
      // Task 11 (design 5.4b): server full or too many new players: the room-now retry (published with first_)
      if (r.result == SignIn::Result::kRefused && r.refuse_code == 3) retry_first_ = true;
      retry = retry_first_;
      if (r.result == SignIn::Result::kOk) {
        keep = true;
        link_ = Link::kUp;
        signins_ = 1;
        first_number_ = r.number;
        udp_ticket_ = r.udp_ticket;
        last_refuse_ = {};  // R74: cleared at each accepted WELCOME
        if (cfg_.detect_conn_type) local_conn_type_ = init_conn_type;
        QueueAutoRequestsLocked();
      }
    }
  }
  cv_.notify_all();
  if (!keep) {
    c.Close();
    Say(std::string("sign-in: ") + ResultName(r.result) + ": this start is offline");
    if (retry) {
      Say("sign-in refused with code 3: retrying until the server has room");
      RoomNowRetry();
    }
    EndThread();
    return;
  }
  Say("signed in");
  while (true) {
    End end = Serve(&c);
    c.Close();
    {
      std::lock_guard<std::mutex> l(mu_);
      FailWaitingLocked();
      if (end == End::kReplaced) {
        link_ = Link::kReplaced;
      } else {
        link_ = Link::kDown;
        if (end == End::kLost) ++counters_.losses;
      }
    }
    if (end == End::kReplaced) Say("signed in elsewhere (REPLACED): the client stops");
    // Task 16a: a write in flight is sent again from the oldest after the next sign-in
    stats_inflight_ = false;
    stats_due_ = {};
    if (end != End::kLost) break;
    // reconnect: 1 s, 2 s, 4 s, then every 8 s (the seams' values), signing in again with the same identity
    bool back = false;
    bool give_up = false;
    for (size_t attempt = 0; !stop_.load(); ++attempt) {
      if (!ReconnectWait(attempt)) break;  // Stop
      Conn n;
      SignIn s = Handshake(&n, Clock::now() + std::chrono::milliseconds(cfg_.signin_wait_ms));
      if (s.result != SignIn::Result::kOk) {
        n.Close();
        // R71/R74: a permanent REFUSE stops the retrying; any other code is a failed attempt (PermanentRefuseCode)
        bool permanent = s.result == SignIn::Result::kRefused && PermanentRefuseCode(s.refuse_code);
        if (s.result == SignIn::Result::kRefused) {
          std::lock_guard<std::mutex> l(mu_);
          last_refuse_ = {s.refuse_code, s.refuse_text};
          if (permanent) ++counters_.errors;
        }
        if (permanent) {
          Say("error: re-sign-in refused with code " + std::to_string(s.refuse_code) + ": the client stops");
          give_up = true;  // stop retrying; link stays kDown
          break;
        }
        Say(std::string("re-sign-in: ") + ResultName(s.result));
        continue;
      }
      const uint8_t re_conn_type = detect_conn();
      bool same;
      {
        std::lock_guard<std::mutex> l(mu_);
        same = s.number == first_number_;
        if (same) {
          link_ = Link::kUp;
          ++signins_;
          udp_ticket_ = s.udp_ticket;
          last_refuse_ = {};  // R74: a refusal shows only while it is current
          if (cfg_.detect_conn_type) local_conn_type_ = re_conn_type;
          QueueAutoRequestsLocked();
        } else {
          ++counters_.errors;
        }
      }
      if (!same) {
        n.Close();
        Say("error: the server gave another player number on a re-sign-in; refused, the client stops");
        give_up = true;
        break;
      }
      Say("signed in again");
      c = std::move(n);
      back = true;
      break;
    }
    if (!back || give_up) break;
  }
  c.Close();
  EndThread();
}

}  // namespace doa4::rpo
