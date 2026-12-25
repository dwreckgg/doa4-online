// Real online, milestone 1: the game's wire codec (rpo_wire.h; WIRE.md; the Go server's server/internal/wire).
#include "rpo_wire.h"

#include <algorithm>
#include <utility>

#include "rpo_crypto.h"

namespace doa4::rpo::wire {
namespace {

// Builds a message. A value past a bound clears `ok`; the public Encode then returns an empty vector.
struct Writer {
  Bytes b;
  bool ok = true;

  void u8(uint8_t v) { b.push_back(v); }
  void u16(uint16_t v) {
    for (int i = 0; i < 2; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
  }
  void u32(uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
  }
  void u64(uint64_t v) {
    for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
  }
  void i64(int64_t v) { u64(static_cast<uint64_t>(v)); }
  void raw(std::span<const uint8_t> p) { b.insert(b.end(), p.begin(), p.end()); }
  // strN: one length byte then the bytes.
  void str(const std::string& s, size_t max) {
    if (s.size() > max) {
      ok = false;
      return;
    }
    u8(static_cast<uint8_t>(s.size()));
    b.insert(b.end(), s.begin(), s.end());
  }
  // blob16(N): u16 length then the bytes.
  void blob16(const Bytes& p, size_t max) {
    if (p.size() > max) {
      ok = false;
      return;
    }
    u16(static_cast<uint16_t>(p.size()));
    raw(p);
  }
  // A u8 count that must lie in [min, max].
  void count(size_t n, size_t min, size_t max) {
    if (n < min || n > max) {
      ok = false;
      return;
    }
    u8(static_cast<uint8_t>(n));
  }
  Bytes done() { return ok ? std::move(b) : Bytes{}; }
};

// Reads a message; the first failure sticks and every later read gives zero.
struct Reader {
  std::span<const uint8_t> b;
  size_t off = 0;
  bool ok = true;

  explicit Reader(std::span<const uint8_t> bytes) : b(bytes) {}

  const uint8_t* take(size_t n) {
    if (!ok) return nullptr;
    if (n > b.size() - off) {
      ok = false;
      return nullptr;
    }
    const uint8_t* p = b.data() + off;
    off += n;
    return p;
  }
  uint64_t le(size_t n) {
    const uint8_t* p = take(n);
    if (!p) return 0;
    uint64_t v = 0;
    for (size_t i = 0; i < n; ++i) v |= static_cast<uint64_t>(p[i]) << (8 * i);
    return v;
  }
  uint8_t u8() { return static_cast<uint8_t>(le(1)); }
  uint16_t u16() { return static_cast<uint16_t>(le(2)); }
  uint32_t u32() { return static_cast<uint32_t>(le(4)); }
  uint64_t u64() { return le(8); }
  int64_t i64() { return static_cast<int64_t>(u64()); }
  template <size_t N>
  void fixed(std::array<uint8_t, N>* out) {
    const uint8_t* p = take(N);
    if (p) std::copy(p, p + N, out->begin());
  }
  void fail() { ok = false; }
  std::string str(size_t max) {
    size_t n = u8();
    if (!ok) return {};
    if (n > max) {
      fail();
      return {};
    }
    const uint8_t* p = take(n);
    return p ? std::string(reinterpret_cast<const char*>(p), n) : std::string();
  }
  Bytes blob16(size_t max) {
    size_t n = u16();
    if (!ok) return {};
    if (n > max) {
      fail();
      return {};
    }
    const uint8_t* p = take(n);
    return p ? Bytes(p, p + n) : Bytes();
  }
  size_t count(size_t min, size_t max) {
    size_t n = u8();
    if (!ok) return 0;
    if (n < min || n > max) {
      fail();
      return 0;
    }
    return n;
  }
  Bytes rest() {
    const size_t n = b.size() - off;
    const uint8_t* p = take(n);
    return p ? Bytes(p, p + n) : Bytes();
  }
  // True when every read succeeded and no byte is left.
  bool done() const { return ok && off == b.size(); }
};

template <class T, class F>
std::optional<T> DecodeWith(std::span<const uint8_t> bytes, F f) {
  Reader r(bytes);
  T m{};
  f(r, m);
  if (!r.done()) return std::nullopt;
  return m;
}

template <size_t N>
bool AllZero(const std::array<uint8_t, N>& a) {
  uint8_t acc = 0;
  for (uint8_t c : a) acc |= c;
  return acc == 0;
}

constexpr uint8_t kPromoFlagsMask = kPromoFlagPopupPending | kPromoFlagLobbyPending |
                                    kPromoFlagLobbyFallbackPick | kPromoFlagPresentPending;

bool IsPromoIdByte(uint8_t c) {
  return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

bool ValidUtf8(std::span<const uint8_t> s) {
  size_t i = 0;
  const size_t n = s.size();
  while (i < n) {
    const uint8_t c = s[i];
    if (c < 0x80) {
      ++i;
    } else if (c >= 0xC2 && c <= 0xDF) {
      if (i + 1 >= n || (s[i + 1] & 0xC0) != 0x80) return false;
      i += 2;
    } else if (c == 0xE0) {
      if (i + 2 >= n || s[i + 1] < 0xA0 || s[i + 1] > 0xBF || (s[i + 2] & 0xC0) != 0x80) return false;
      i += 3;
    } else if ((c >= 0xE1 && c <= 0xEC) || c == 0xEE || c == 0xEF) {
      if (i + 2 >= n || (s[i + 1] & 0xC0) != 0x80 || (s[i + 2] & 0xC0) != 0x80) return false;
      i += 3;
    } else if (c == 0xED) {
      if (i + 2 >= n || s[i + 1] < 0x80 || s[i + 1] > 0x9F || (s[i + 2] & 0xC0) != 0x80) return false;
      i += 3;
    } else if (c == 0xF0) {
      if (i + 3 >= n || s[i + 1] < 0x90 || s[i + 1] > 0xBF || (s[i + 2] & 0xC0) != 0x80 ||
          (s[i + 3] & 0xC0) != 0x80)
        return false;
      i += 4;
    } else if (c >= 0xF1 && c <= 0xF3) {
      if (i + 3 >= n || (s[i + 1] & 0xC0) != 0x80 || (s[i + 2] & 0xC0) != 0x80 || (s[i + 3] & 0xC0) != 0x80)
        return false;
      i += 4;
    } else if (c == 0xF4) {
      if (i + 3 >= n || s[i + 1] < 0x80 || s[i + 1] > 0x8F || (s[i + 2] & 0xC0) != 0x80 ||
          (s[i + 3] & 0xC0) != 0x80)
        return false;
      i += 4;
    } else {
      return false;
    }
  }
  return true;
}

void WritePromoId(Writer& w, const std::string& s) {
  if (s.empty() || s.size() > kMaxPromoIdLen) {
    w.ok = false;
    return;
  }
  for (char ch : s) {
    if (!IsPromoIdByte(static_cast<uint8_t>(ch))) {
      w.ok = false;
      return;
    }
  }
  w.u8(static_cast<uint8_t>(s.size()));
  w.b.insert(w.b.end(), s.begin(), s.end());
}

std::string ReadPromoId(Reader& r) {
  const size_t n = r.u8();
  if (!r.ok) return {};
  if (n < 1 || n > kMaxPromoIdLen) {
    r.fail();
    return {};
  }
  const uint8_t* p = r.take(n);
  if (!p) return {};
  for (size_t i = 0; i < n; ++i) {
    if (!IsPromoIdByte(p[i])) {
      r.fail();
      return {};
    }
  }
  return std::string(reinterpret_cast<const char*>(p), n);
}

void WritePromoText(Writer& w, const std::string& s) {
  if (s.size() > kMaxPromoTextLen) {
    w.ok = false;
    return;
  }
  if (!ValidUtf8(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(s.data()), s.size()))) {
    w.ok = false;
    return;
  }
  w.u16(static_cast<uint16_t>(s.size()));
  w.b.insert(w.b.end(), s.begin(), s.end());
}

std::string ReadPromoText(Reader& r) {
  const size_t n = r.u16();
  if (!r.ok) return {};
  if (n > kMaxPromoTextLen) {
    r.fail();
    return {};
  }
  const uint8_t* p = r.take(n);
  if (!p) return {};
  if (!ValidUtf8(std::span<const uint8_t>(p, n))) {
    r.fail();
    return {};
  }
  return std::string(reinterpret_cast<const char*>(p), n);
}

// ---- shared pieces ----
void WriteProps(Writer& w, const std::vector<Prop>& ps) {
  w.count(ps.size(), 0, kMaxProps);
  for (const Prop& p : ps) {
    w.u16(p.prop_id);
    w.u8(p.op);
    w.u8(p.type);
    w.raw(p.raw);
  }
}
std::vector<Prop> ReadProps(Reader& r) {
  size_t n = r.count(0, kMaxProps);
  std::vector<Prop> ps(n);
  for (Prop& p : ps) {
    p.prop_id = r.u16();
    p.op = r.u8();
    p.type = r.u8();
    r.fixed(&p.raw);
  }
  return ps;
}
void WriteViews(Writer& w, const std::vector<View>& vs) {
  w.count(vs.size(), 0, kMaxU8Count);
  for (const View& v : vs) {
    w.u32(v.view_id);
    WriteProps(w, v.props);
  }
}
std::vector<View> ReadViews(Reader& r) {
  size_t n = r.count(0, kMaxU8Count);
  std::vector<View> vs;
  for (size_t i = 0; i < n && r.ok; ++i) {
    View v;
    v.view_id = r.u32();
    v.props = ReadProps(r);
    vs.push_back(std::move(v));
  }
  return vs;
}
void WriteBoardPage(Writer& w, const BoardPage& p) {
  w.u32(p.view_id);
  w.u16(p.rating_prop);
  w.u32(p.total);
  w.count(p.rows.size(), 0, kMaxBoardRows);
  for (const BoardRow& row : p.rows) {
    w.u32(row.rank);
    w.u64(row.xuid);
    w.str(row.name, kMaxName);
    WriteProps(w, row.props);
  }
}
BoardPage ReadBoardPage(Reader& r) {
  BoardPage p;
  p.view_id = r.u32();
  p.rating_prop = r.u16();
  p.total = r.u32();
  size_t n = r.count(0, kMaxBoardRows);
  for (size_t i = 0; i < n && r.ok; ++i) {
    BoardRow row;
    row.rank = r.u32();
    row.xuid = r.u64();
    row.name = r.str(kMaxName);
    row.props = ReadProps(r);
    p.rows.push_back(std::move(row));
  }
  return p;
}

void WriteTeamXuids(Writer& w, const std::vector<uint64_t>& xs) {
  w.count(xs.size(), 1, kMaxTeamPlayers);
  for (uint64_t x : xs) w.u64(x);
}
std::vector<uint64_t> ReadTeamXuids(Reader& r) {
  const size_t n = r.count(1, kMaxTeamPlayers);
  std::vector<uint64_t> xs;
  xs.reserve(n);
  for (size_t i = 0; i < n && r.ok; ++i) xs.push_back(r.u64());
  return xs;
}

void WriteRoomEntry(Writer& w, const RoomEntry& e) {
  w.raw(e.sid);
  w.u32(e.host_number);
  w.u8(e.filled);
  w.u8(e.total);
  w.u16(e.host_rtt_ms);
  w.u8(e.verdict);
  w.blob16(e.record, kMaxRecord);
  w.blob16(e.qos, kMaxQos);
}
RoomEntry ReadRoomEntry(Reader& r) {
  RoomEntry e;
  r.fixed(&e.sid);
  e.host_number = r.u32();
  e.filled = r.u8();
  e.total = r.u8();
  e.host_rtt_ms = r.u16();
  e.verdict = r.u8();
  e.record = r.blob16(kMaxRecord);
  e.qos = r.blob16(kMaxQos);
  return e;
}

void WriteFriendEntry(Writer& w, const FriendEntry& e) {
  w.u32(e.number);
  w.u64(e.xuid);
  w.str(e.name, kMaxName);
  w.u8(e.flags);
  w.u8(e.activity);
  w.raw(e.sid);
  w.u8(e.pub_slots);
  w.u8(e.priv_slots);
  w.u8(e.filled_pub);
  w.u8(e.filled_priv);
  w.u8(e.effective_cap);
}
FriendEntry ReadFriendEntry(Reader& r) {
  FriendEntry e;
  e.number = r.u32();
  e.xuid = r.u64();
  e.name = r.str(kMaxName);
  e.flags = r.u8();
  e.activity = r.u8();
  r.fixed(&e.sid);
  e.pub_slots = r.u8();
  e.priv_slots = r.u8();
  e.filled_pub = r.u8();
  e.filled_priv = r.u8();
  e.effective_cap = r.u8();
  return e;
}

void WriteFriendReqs(Writer& w, const std::vector<FriendReqEntry>& rs) {
  w.count(rs.size(), 0, kMaxFriendReqs);
  for (const FriendReqEntry& e : rs) {
    w.u32(e.number);
    w.str(e.name, kMaxName);
  }
}
std::vector<FriendReqEntry> ReadFriendReqs(Reader& r) {
  const size_t n = r.count(0, kMaxFriendReqs);
  std::vector<FriendReqEntry> rs;
  rs.reserve(n);
  for (size_t i = 0; i < n && r.ok; ++i) {
    FriendReqEntry e;
    e.number = r.u32();
    e.name = r.str(kMaxName);
    rs.push_back(std::move(e));
  }
  return rs;
}

void WriteFriendInviteEntry(Writer& w, const FriendInviteEntry& e) {
  w.raw(e.sid);
  w.u32(e.inviter_number);
  w.str(e.inviter_name, kMaxName);
  w.u8(e.pub_slots);
  w.u8(e.priv_slots);
  w.u8(e.filled_pub);
  w.u8(e.filled_priv);
  w.u8(e.effective_cap);
  w.u16(e.expires_s);
}
FriendInviteEntry ReadFriendInviteEntry(Reader& r) {
  FriendInviteEntry e;
  r.fixed(&e.sid);
  e.inviter_number = r.u32();
  e.inviter_name = r.str(kMaxName);
  e.pub_slots = r.u8();
  e.priv_slots = r.u8();
  e.filled_pub = r.u8();
  e.filled_priv = r.u8();
  e.effective_cap = r.u8();
  e.expires_s = r.u16();
  return e;
}

// ---- W2 header, padding, relay body ----
void WriteUdpHeader(Writer& w, uint8_t kind) {
  w.u32(kMagicUdp);
  w.u8(kUdpVersion);
  w.u8(kind);
}
void ReadUdpHeader(Reader& r, uint8_t kind) {
  uint32_t magic = r.u32();
  uint8_t ver = r.u8();
  uint8_t k = r.u8();
  if (r.ok && (magic != kMagicUdp || ver != kUdpVersion || k != kind)) r.fail();
}
void Pad(Writer& w) {
  while (w.b.size() < kHelloSize) w.b.push_back(0);
}
void ReadPad(Reader& r, size_t n) {
  const uint8_t* p = r.take(n);
  if (!p) return;
  for (size_t i = 0; i < n; ++i)
    if (p[i] != 0) {
      r.fail();
      return;
    }
}
template <class R>
Bytes EncodeRelayLike(const R& m, uint8_t kind) {
  Writer w;
  WriteUdpHeader(w, kind);
  w.raw(m.token);
  w.u32(m.from);
  w.u32(m.to);
  w.u8(m.chan);
  if (m.payload.size() > kMaxGamePayload) return {};
  w.raw(m.payload);
  return w.done();
}
template <class R>
std::optional<R> DecodeRelayLike(std::span<const uint8_t> b, uint8_t kind) {
  return DecodeWith<R>(b, [kind](Reader& r, R& m) {
    ReadUdpHeader(r, kind);
    r.fixed(&m.token);
    m.from = r.u32();
    m.to = r.u32();
    m.chan = r.u8();
    if (r.ok && r.b.size() - r.off > kMaxGamePayload) r.fail();
    m.payload = r.rest();
  });
}
bool PayloadFitsChan(uint8_t chan, size_t n) {
  switch (chan) {
    case 0:
      return n >= 1 && n <= kMaxGamePayload;
    case 1:
    case 2:
      return n == kProbePayload;
    default:
      return false;
  }
}

std::array<uint8_t, 16> FrameMac(std::span<const uint8_t> key, uint8_t dir, uint8_t type, uint32_t seq,
                                 std::span<const uint8_t> body) {
  std::array<uint8_t, 16> mac{};
  if (key.empty()) return mac;  // the handshake's zero mac
  Bytes msg;
  msg.reserve(6 + body.size());
  msg.push_back(dir);
  for (int i = 0; i < 4; ++i) msg.push_back(static_cast<uint8_t>(seq >> (8 * i)));
  msg.push_back(type);
  msg.insert(msg.end(), body.begin(), body.end());
  return crypto::Mac16(key, msg);
}

}  // namespace

bool Relay::PayloadFits() const { return PayloadFitsChan(chan, payload.size()); }
bool Direct::PayloadFits() const { return PayloadFitsChan(chan, payload.size()); }

// ---- W1 handshake ----
Bytes Encode(const Hello& m) {
  Writer w;
  w.u32(kMagicTcp);
  w.u16(m.proto);
  w.str(m.build_id, kMaxBuildId);
  w.raw(m.client_eph);
  w.raw(m.client_nonce);
  return w.done();
}
std::optional<Hello> DecodeHello(std::span<const uint8_t> b) {
  return DecodeWith<Hello>(b, [](Reader& r, Hello& m) {
    uint32_t magic = r.u32();
    if (r.ok && magic != kMagicTcp) r.fail();
    m.proto = r.u16();
    m.build_id = r.str(kMaxBuildId);
    r.fixed(&m.client_eph);
    r.fixed(&m.client_nonce);
  });
}

Bytes Encode(const Challenge& m) {
  Writer w;
  w.raw(m.server_eph);
  w.raw(m.server_nonce);
  w.raw(m.sig);
  return w.done();
}
std::optional<Challenge> DecodeChallenge(std::span<const uint8_t> b) {
  return DecodeWith<Challenge>(b, [](Reader& r, Challenge& m) {
    r.fixed(&m.server_eph);
    r.fixed(&m.server_nonce);
    r.fixed(&m.sig);
  });
}

Bytes Encode(const Refuse& m) {
  Writer w;
  w.u8(m.code);
  w.str(m.text, kMaxRefuseText);
  return w.done();
}
std::optional<Refuse> DecodeRefuse(std::span<const uint8_t> b) {
  return DecodeWith<Refuse>(b, [](Reader& r, Refuse& m) {
    m.code = r.u8();
    m.text = r.str(kMaxRefuseText);
  });
}

Bytes Encode(const Signin& m) {
  Writer w;
  w.raw(m.pubkey);
  w.str(m.name, kMaxName);
  w.u8(m.has_fp);
  w.raw(m.fp);
  w.raw(m.sig);
  return w.done();
}
std::optional<Signin> DecodeSignin(std::span<const uint8_t> b) {
  return DecodeWith<Signin>(b, [](Reader& r, Signin& m) {
    r.fixed(&m.pubkey);
    m.name = r.str(kMaxName);
    m.has_fp = r.u8();
    r.fixed(&m.fp);
    r.fixed(&m.sig);
  });
}

Bytes Encode(const Welcome& m) {
  Writer w;
  w.u32(m.number);
  w.u64(m.xuid);
  w.raw(m.udp_ticket);
  w.u16(m.udp_port);
  w.u8(m.heartbeat_s);
  WriteViews(w, m.views);
  w.count(m.boards.size(), 0, kMaxU8Count);
  for (const BoardPage& p : m.boards) WriteBoardPage(w, p);
  return w.done();
}
std::optional<Welcome> DecodeWelcome(std::span<const uint8_t> b) {
  return DecodeWith<Welcome>(b, [](Reader& r, Welcome& m) {
    m.number = r.u32();
    m.xuid = r.u64();
    r.fixed(&m.udp_ticket);
    m.udp_port = r.u16();
    m.heartbeat_s = r.u8();
    m.views = ReadViews(r);
    size_t n = r.count(0, kMaxU8Count);
    for (size_t i = 0; i < n && r.ok; ++i) m.boards.push_back(ReadBoardPage(r));
  });
}

// ---- W1 requests and replies ----
Bytes Encode(const Ack& m) {
  Writer w;
  w.u32(m.req);
  w.u8(m.status);
  return w.done();
}
std::optional<Ack> DecodeAck(std::span<const uint8_t> b) {
  return DecodeWith<Ack>(b, [](Reader& r, Ack& m) {
    m.req = r.u32();
    m.status = r.u8();
  });
}

Bytes Encode(const RoomCreate& m) {
  if (m.has_token > 1 || (m.has_token == 0 && !AllZero(m.token))) return {};
  Writer w;
  w.raw(m.sid);
  w.u8(m.public_slots);
  w.u8(m.private_slots);
  w.u8(m.has_token);
  w.raw(m.token);
  w.blob16(m.record, kMaxRecord);
  w.blob16(m.qos, kMaxQos);
  return w.done();
}
std::optional<RoomCreate> DecodeRoomCreate(std::span<const uint8_t> b) {
  return DecodeWith<RoomCreate>(b, [](Reader& r, RoomCreate& m) {
    r.fixed(&m.sid);
    m.public_slots = r.u8();
    m.private_slots = r.u8();
    m.has_token = r.u8();
    r.fixed(&m.token);
    if (r.ok && (m.has_token > 1 || (m.has_token == 0 && !AllZero(m.token)))) r.fail();
    m.record = r.blob16(kMaxRecord);
    m.qos = r.blob16(kMaxQos);
  });
}

Bytes Encode(const RoomCreated& m) {
  Writer w;
  w.u32(m.req);
  w.u8(m.status);
  w.raw(m.token);
  return w.done();
}
std::optional<RoomCreated> DecodeRoomCreated(std::span<const uint8_t> b) {
  return DecodeWith<RoomCreated>(b, [](Reader& r, RoomCreated& m) {
    m.req = r.u32();
    m.status = r.u8();
    r.fixed(&m.token);
  });
}

Bytes Encode(const RoomSearch& m) {
  Writer w;
  w.count(m.max, 1, kMaxSearchRooms);
  return w.done();
}
std::optional<RoomSearch> DecodeRoomSearch(std::span<const uint8_t> b) {
  return DecodeWith<RoomSearch>(
      b, [](Reader& r, RoomSearch& m) { m.max = static_cast<uint8_t>(r.count(1, kMaxSearchRooms)); });
}

Bytes Encode(const RoomList& m) {
  Writer w;
  w.u32(m.req);
  w.count(m.rooms.size(), 0, kMaxU8Count);
  for (const RoomEntry& e : m.rooms) WriteRoomEntry(w, e);
  return w.done();
}
std::optional<RoomList> DecodeRoomList(std::span<const uint8_t> b) {
  return DecodeWith<RoomList>(b, [](Reader& r, RoomList& m) {
    m.req = r.u32();
    size_t n = r.count(0, kMaxU8Count);
    for (size_t i = 0; i < n && r.ok; ++i) m.rooms.push_back(ReadRoomEntry(r));
  });
}

#define RPO_SID_ONLY(T)                                                                          \
  Bytes Encode(const T& m) {                                                                     \
    Writer w;                                                                                    \
    w.raw(m.sid);                                                                                \
    return w.done();                                                                             \
  }                                                                                              \
  std::optional<T> Decode##T(std::span<const uint8_t> b) {                                       \
    return DecodeWith<T>(b, [](Reader& r, T& m) { r.fixed(&m.sid); });                           \
  }
RPO_SID_ONLY(RoomJoin)
RPO_SID_ONLY(RoomLeave)
RPO_SID_ONLY(RoomDelete)
RPO_SID_ONLY(RoomStart)
RPO_SID_ONLY(RoomEnd)
#undef RPO_SID_ONLY

Bytes Encode(const RoomJoined& m) {
  Writer w;
  w.u32(m.req);
  w.u8(m.status);
  w.raw(m.token);
  return w.done();
}
std::optional<RoomJoined> DecodeRoomJoined(std::span<const uint8_t> b) {
  return DecodeWith<RoomJoined>(b, [](Reader& r, RoomJoined& m) {
    m.req = r.u32();
    m.status = r.u8();
    r.fixed(&m.token);
  });
}

Bytes Encode(const RoomHeartbeat& m) {
  Writer w;
  w.raw(m.sid);
  w.u8(m.filled);
  w.blob16(m.qos, kMaxQos);
  return w.done();
}
std::optional<RoomHeartbeat> DecodeRoomHeartbeat(std::span<const uint8_t> b) {
  return DecodeWith<RoomHeartbeat>(b, [](Reader& r, RoomHeartbeat& m) {
    r.fixed(&m.sid);
    m.filled = r.u8();
    m.qos = r.blob16(kMaxQos);
  });
}

Bytes Encode(const CatalogSet& m) {
  Writer w;
  w.blob16(m.catalog, kMaxCatalog);
  return w.done();
}
std::optional<CatalogSet> DecodeCatalogSet(std::span<const uint8_t> b) {
  return DecodeWith<CatalogSet>(b, [](Reader& r, CatalogSet& m) { m.catalog = r.blob16(kMaxCatalog); });
}

Bytes Encode(const RoomClaim& m) {
  Writer w;
  w.raw(m.sid);
  w.u8(m.public_slots);
  w.u8(m.private_slots);
  w.blob16(m.record, kMaxRecord);
  w.blob16(m.qos, kMaxQos);
  return w.done();
}
std::optional<RoomClaim> DecodeRoomClaim(std::span<const uint8_t> b) {
  return DecodeWith<RoomClaim>(b, [](Reader& r, RoomClaim& m) {
    r.fixed(&m.sid);
    m.public_slots = r.u8();
    m.private_slots = r.u8();
    m.record = r.blob16(kMaxRecord);
    m.qos = r.blob16(kMaxQos);
  });
}

Bytes Encode(const StatsWrite& m) {
  Writer w;
  w.raw(m.write_id);
  w.u64(m.xuid);
  WriteViews(w, m.views);
  return w.done();
}
std::optional<StatsWrite> DecodeStatsWrite(std::span<const uint8_t> b) {
  return DecodeWith<StatsWrite>(b, [](Reader& r, StatsWrite& m) {
    r.fixed(&m.write_id);
    m.xuid = r.u64();
    m.views = ReadViews(r);
  });
}

Bytes Encode(const StatsRead& m) {
  Writer w;
  w.u64(m.xuid);
  w.count(m.view_ids.size(), 0, kMaxU8Count);
  for (uint32_t v : m.view_ids) w.u32(v);
  return w.done();
}
std::optional<StatsRead> DecodeStatsRead(std::span<const uint8_t> b) {
  return DecodeWith<StatsRead>(b, [](Reader& r, StatsRead& m) {
    m.xuid = r.u64();
    size_t n = r.count(0, kMaxU8Count);
    for (size_t i = 0; i < n && r.ok; ++i) m.view_ids.push_back(r.u32());
  });
}

Bytes Encode(const Stats& m) {
  Writer w;
  w.u32(m.req);
  WriteViews(w, m.views);
  return w.done();
}
std::optional<Stats> DecodeStats(std::span<const uint8_t> b) {
  return DecodeWith<Stats>(b, [](Reader& r, Stats& m) {
    m.req = r.u32();
    m.views = ReadViews(r);
  });
}

Bytes Encode(const BoardRead& m) {
  Writer w;
  w.u32(m.view_id);
  w.u16(m.rating_prop);
  w.u8(m.mode);
  w.u32(m.start_rank);
  w.u64(m.xuid);
  w.count(m.rows, 1, kMaxBoardRows);
  return w.done();
}
std::optional<BoardRead> DecodeBoardRead(std::span<const uint8_t> b) {
  return DecodeWith<BoardRead>(b, [](Reader& r, BoardRead& m) {
    m.view_id = r.u32();
    m.rating_prop = r.u16();
    m.mode = r.u8();
    m.start_rank = r.u32();
    m.xuid = r.u64();
    m.rows = static_cast<uint8_t>(r.count(1, kMaxBoardRows));
  });
}

Bytes Encode(const Board& m) {
  Writer w;
  w.u32(m.req);
  WriteBoardPage(w, m.page);
  return w.done();
}
std::optional<Board> DecodeBoard(std::span<const uint8_t> b) {
  return DecodeWith<Board>(b, [](Reader& r, Board& m) {
    m.req = r.u32();
    m.page = ReadBoardPage(r);
  });
}

Bytes Encode(const RttReport& m) {
  Writer w;
  w.u16(m.server_rtt_ms);
  return w.done();
}
std::optional<RttReport> DecodeRttReport(std::span<const uint8_t> b) {
  return DecodeWith<RttReport>(b, [](Reader& r, RttReport& m) { m.server_rtt_ms = r.u16(); });
}

Bytes Encode(const Ping&) { return {}; }
std::optional<Ping> DecodePing(std::span<const uint8_t> b) {
  return DecodeWith<Ping>(b, [](Reader&, Ping&) {});
}

Bytes Encode(const Pong& m) {
  Writer w;
  w.u32(m.req);
  return w.done();
}
std::optional<Pong> DecodePong(std::span<const uint8_t> b) {
  return DecodeWith<Pong>(b, [](Reader& r, Pong& m) { m.req = r.u32(); });
}

Bytes Encode(const Members& m) {
  Writer w;
  w.raw(m.sid);
  w.raw(m.token);
  w.u8(m.verdict);
  w.count(m.members.size(), 1, kMaxMembers);
  for (const Member& e : m.members) {
    w.u32(e.number);
    w.u64(e.xuid);
    w.str(e.name, kMaxName);
    w.u8(e.flags);
    w.raw(e.ip);
    w.u16(e.port);
  }
  return w.done();
}
std::optional<Members> DecodeMembers(std::span<const uint8_t> b) {
  return DecodeWith<Members>(b, [](Reader& r, Members& m) {
    r.fixed(&m.sid);
    r.fixed(&m.token);
    m.verdict = r.u8();
    size_t n = r.count(1, kMaxMembers);
    for (size_t i = 0; i < n && r.ok; ++i) {
      Member e;
      e.number = r.u32();
      e.xuid = r.u64();
      e.name = r.str(kMaxName);
      e.flags = r.u8();
      r.fixed(&e.ip);
      e.port = r.u16();
      m.members.push_back(std::move(e));
    }
  });
}

Bytes Encode(const RoomGone& m) {
  Writer w;
  w.raw(m.sid);
  w.u8(m.reason);
  return w.done();
}
std::optional<RoomGone> DecodeRoomGone(std::span<const uint8_t> b) {
  return DecodeWith<RoomGone>(b, [](Reader& r, RoomGone& m) {
    r.fixed(&m.sid);
    m.reason = r.u8();
  });
}

Bytes Encode(const Replaced&) { return {}; }
std::optional<Replaced> DecodeReplaced(std::span<const uint8_t> b) {
  return DecodeWith<Replaced>(b, [](Reader&, Replaced&) {});
}

Bytes Encode(const MemberCatalog& m) {
  Writer w;
  w.raw(m.sid);
  w.u32(m.number);
  w.blob16(m.catalog, kMaxCatalog);
  return w.done();
}
std::optional<MemberCatalog> DecodeMemberCatalog(std::span<const uint8_t> b) {
  return DecodeWith<MemberCatalog>(b, [](Reader& r, MemberCatalog& m) {
    r.fixed(&m.sid);
    m.number = r.u32();
    m.catalog = r.blob16(kMaxCatalog);
  });
}

Bytes Encode(const PromoList&) { return {}; }
std::optional<PromoList> DecodePromoList(std::span<const uint8_t> b) {
  return DecodeWith<PromoList>(b, [](Reader&, PromoList&) {});
}

Bytes Encode(const Promos& m) {
  if (m.zack_cash_pct < kMinZackCashPct || m.zack_cash_pct > kMaxZackCashPct) return {};
  Writer w;
  w.u16(m.zack_cash_pct);
  w.count(m.items.size(), 0, kMaxPromos);
  for (const PromoItem& it : m.items) {
    WritePromoId(w, it.id);
    if ((it.flags & ~kPromoFlagsMask) != 0) return {};
    w.u8(it.flags);
    w.u32(it.zack_cash);
    if (it.lobby_id > kMaxLobbyId) return {};
    w.u8(it.lobby_id);
    WritePromoText(w, it.popup_text);
    WritePromoText(w, it.nikki_grant_text);
    WritePromoText(w, it.nikki_pick_text);
  }
  return w.done();
}
std::optional<Promos> DecodePromos(std::span<const uint8_t> b) {
  return DecodeWith<Promos>(b, [](Reader& r, Promos& m) {
    m.zack_cash_pct = r.u16();
    if (r.ok && (m.zack_cash_pct < kMinZackCashPct || m.zack_cash_pct > kMaxZackCashPct)) r.fail();
    const size_t n = r.count(0, kMaxPromos);
    for (size_t i = 0; i < n && r.ok; ++i) {
      PromoItem it;
      it.id = ReadPromoId(r);
      it.flags = r.u8();
      if (r.ok && (it.flags & ~kPromoFlagsMask) != 0) r.fail();
      it.zack_cash = r.u32();
      it.lobby_id = r.u8();
      if (r.ok && it.lobby_id > kMaxLobbyId) r.fail();
      it.popup_text = ReadPromoText(r);
      it.nikki_grant_text = ReadPromoText(r);
      it.nikki_pick_text = ReadPromoText(r);
      m.items.push_back(std::move(it));
    }
  });
}

Bytes Encode(const PromoClaim& m) {
  if ((m.stage != kPromoStagePopup && m.stage != kPromoStageLobby) || m.lobby_id > kMaxLobbyId) return {};
  Writer w;
  WritePromoId(w, m.id);
  w.u8(m.stage);
  w.u8(m.lobby_id);
  return w.done();
}
std::optional<PromoClaim> DecodePromoClaim(std::span<const uint8_t> b) {
  return DecodeWith<PromoClaim>(b, [](Reader& r, PromoClaim& m) {
    m.id = ReadPromoId(r);
    m.stage = r.u8();
    if (r.ok && m.stage != kPromoStagePopup && m.stage != kPromoStageLobby) r.fail();
    m.lobby_id = r.u8();
    if (r.ok && m.lobby_id > kMaxLobbyId) r.fail();
  });
}

Bytes Encode(const PromoPresentClaim& m) {
  Writer w;
  WritePromoId(w, m.id);
  w.blob16(m.owned_z, kMaxEconomyBlob);
  return w.done();
}
std::optional<PromoPresentClaim> DecodePromoPresentClaim(std::span<const uint8_t> b) {
  return DecodeWith<PromoPresentClaim>(b, [](Reader& r, PromoPresentClaim& m) {
    m.id = ReadPromoId(r);
    m.owned_z = r.blob16(kMaxEconomyBlob);
  });
}

// ---- match attestation & economy (proto 3) ----
Bytes Encode(const MatchStart& m) {
  Writer w;
  w.raw(m.sid);
  w.u32(m.match_seq);
  w.u8(m.track);
  w.u8(m.mode);
  w.u8(m.rounds);
  WriteTeamXuids(w, m.team_a);
  WriteTeamXuids(w, m.team_b);
  return w.done();
}
std::optional<MatchStart> DecodeMatchStart(std::span<const uint8_t> b) {
  return DecodeWith<MatchStart>(b, [](Reader& r, MatchStart& m) {
    r.fixed(&m.sid);
    m.match_seq = r.u32();
    m.track = r.u8();
    m.mode = r.u8();
    m.rounds = r.u8();
    m.team_a = ReadTeamXuids(r);
    m.team_b = ReadTeamXuids(r);
  });
}

Bytes Encode(const MatchResult& m) {
  Writer w;
  w.raw(m.sid);
  w.u32(m.match_seq);
  w.u8(m.outcome);
  return w.done();
}
std::optional<MatchResult> DecodeMatchResult(std::span<const uint8_t> b) {
  return DecodeWith<MatchResult>(b, [](Reader& r, MatchResult& m) {
    r.fixed(&m.sid);
    m.match_seq = r.u32();
    m.outcome = r.u8();
  });
}

Bytes Encode(const MatchSettled& m) {
  Writer w;
  w.raw(m.sid);
  w.u32(m.match_seq);
  w.u8(m.track);
  w.u8(m.status);
  w.i64(m.new_gp);
  w.i64(m.gp_delta);
  w.u64(m.new_cash);
  w.u64(m.cash_delta);
  return w.done();
}
std::optional<MatchSettled> DecodeMatchSettled(std::span<const uint8_t> b) {
  return DecodeWith<MatchSettled>(b, [](Reader& r, MatchSettled& m) {
    r.fixed(&m.sid);
    m.match_seq = r.u32();
    m.track = r.u8();
    m.status = r.u8();
    m.new_gp = r.i64();
    m.gp_delta = r.i64();
    m.new_cash = r.u64();
    m.cash_delta = r.u64();
  });
}

Bytes Encode(const RoomBonusClaim& m) {
  Writer w;
  w.raw(m.sid);
  w.u8(m.track);
  w.u8(m.mode);
  w.u8(m.rounds);
  return w.done();
}
std::optional<RoomBonusClaim> DecodeRoomBonusClaim(std::span<const uint8_t> b) {
  return DecodeWith<RoomBonusClaim>(b, [](Reader& r, RoomBonusClaim& m) {
    r.fixed(&m.sid);
    m.track = r.u8();
    m.mode = r.u8();
    m.rounds = r.u8();
  });
}

Bytes Encode(const EconomyGet&) { return {}; }
std::optional<EconomyGet> DecodeEconomyGet(std::span<const uint8_t> b) {
  return DecodeWith<EconomyGet>(b, [](Reader&, EconomyGet&) {});
}

Bytes Encode(const EconomyState& m) {
  Writer w;
  w.u32(m.req);
  w.u8(m.flags);
  w.u32(m.reset_epoch);
  w.i64(m.gp_0e);
  w.i64(m.gp_0f);
  w.u64(m.zack_cash);
  w.u64(m.playtime_sec);
  w.u64(m.milestone_sec);
  w.blob16(m.owned_z, kMaxEconomyBlob);
  w.blob16(m.equip_z, kMaxEconomyBlob);
  return w.done();
}
std::optional<EconomyState> DecodeEconomyState(std::span<const uint8_t> b) {
  return DecodeWith<EconomyState>(b, [](Reader& r, EconomyState& m) {
    m.req = r.u32();
    m.flags = r.u8();
    m.reset_epoch = r.u32();
    m.gp_0e = r.i64();
    m.gp_0f = r.i64();
    m.zack_cash = r.u64();
    m.playtime_sec = r.u64();
    m.milestone_sec = r.u64();
    m.owned_z = r.blob16(kMaxEconomyBlob);
    m.equip_z = r.blob16(kMaxEconomyBlob);
  });
}

Bytes Encode(const EconomyMigrate& m) {
  Writer w;
  w.u64(m.zack_cash);
  w.u64(m.playtime_sec);
  w.u64(m.milestone_sec);
  w.blob16(m.owned_z, kMaxEconomyBlob);
  w.blob16(m.equip_z, kMaxEconomyBlob);
  return w.done();
}
std::optional<EconomyMigrate> DecodeEconomyMigrate(std::span<const uint8_t> b) {
  return DecodeWith<EconomyMigrate>(b, [](Reader& r, EconomyMigrate& m) {
    m.zack_cash = r.u64();
    m.playtime_sec = r.u64();
    m.milestone_sec = r.u64();
    m.owned_z = r.blob16(kMaxEconomyBlob);
    m.equip_z = r.blob16(kMaxEconomyBlob);
  });
}

Bytes Encode(const EconomyBuy& m) {
  Writer w;
  w.u64(m.cost);
  w.u8(m.is_free_starter);
  w.blob16(m.owned_z, kMaxEconomyBlob);
  return w.done();
}
std::optional<EconomyBuy> DecodeEconomyBuy(std::span<const uint8_t> b) {
  return DecodeWith<EconomyBuy>(b, [](Reader& r, EconomyBuy& m) {
    m.cost = r.u64();
    m.is_free_starter = r.u8();
    m.owned_z = r.blob16(kMaxEconomyBlob);
  });
}

Bytes Encode(const EconomyMilestone& m) {
  Writer w;
  w.blob16(m.owned_z, kMaxEconomyBlob);
  return w.done();
}
std::optional<EconomyMilestone> DecodeEconomyMilestone(std::span<const uint8_t> b) {
  return DecodeWith<EconomyMilestone>(b, [](Reader& r, EconomyMilestone& m) {
    m.owned_z = r.blob16(kMaxEconomyBlob);
  });
}

Bytes Encode(const EconomyEquip& m) {
  Writer w;
  w.blob16(m.equip_z, kMaxEconomyBlob);
  return w.done();
}
std::optional<EconomyEquip> DecodeEconomyEquip(std::span<const uint8_t> b) {
  return DecodeWith<EconomyEquip>(b, [](Reader& r, EconomyEquip& m) {
    m.equip_z = r.blob16(kMaxEconomyBlob);
  });
}

// ---- friends, presence, invites & room lookup (types 80..93) ----
Bytes Encode(const FriendsSync&) { return {}; }
std::optional<FriendsSync> DecodeFriendsSync(std::span<const uint8_t> b) {
  return DecodeWith<FriendsSync>(b, [](Reader&, FriendsSync&) {});
}

Bytes Encode(const FriendsState& m) {
  Writer w;
  w.u32(m.req);
  w.u8(m.privacy_flags);
  w.count(m.friends.size(), 0, kMaxFriends);
  for (const FriendEntry& e : m.friends) WriteFriendEntry(w, e);
  WriteFriendReqs(w, m.incoming);
  WriteFriendReqs(w, m.outgoing);
  w.count(m.invites.size(), 0, kMaxFriendInvites);
  for (const FriendInviteEntry& e : m.invites) WriteFriendInviteEntry(w, e);
  return w.done();
}
std::optional<FriendsState> DecodeFriendsState(std::span<const uint8_t> b) {
  return DecodeWith<FriendsState>(b, [](Reader& r, FriendsState& m) {
    m.req = r.u32();
    m.privacy_flags = r.u8();
    const size_t nf = r.count(0, kMaxFriends);
    m.friends.reserve(nf);
    for (size_t i = 0; i < nf && r.ok; ++i) m.friends.push_back(ReadFriendEntry(r));
    m.incoming = ReadFriendReqs(r);
    m.outgoing = ReadFriendReqs(r);
    const size_t ninv = r.count(0, kMaxFriendInvites);
    m.invites.reserve(ninv);
    for (size_t i = 0; i < ninv && r.ok; ++i) m.invites.push_back(ReadFriendInviteEntry(r));
  });
}

Bytes Encode(const FriendSearch& m) {
  Writer w;
  w.str(m.prefix, kMaxName);
  return w.done();
}
std::optional<FriendSearch> DecodeFriendSearch(std::span<const uint8_t> b) {
  return DecodeWith<FriendSearch>(b, [](Reader& r, FriendSearch& m) { m.prefix = r.str(kMaxName); });
}

Bytes Encode(const FriendSearchResult& m) {
  Writer w;
  w.u32(m.req);
  w.count(m.hits.size(), 0, kMaxFriendSearch);
  for (const FriendSearchHit& h : m.hits) {
    w.u32(h.number);
    w.str(h.name, kMaxName);
    w.u8(h.relation);
  }
  return w.done();
}
std::optional<FriendSearchResult> DecodeFriendSearchResult(std::span<const uint8_t> b) {
  return DecodeWith<FriendSearchResult>(b, [](Reader& r, FriendSearchResult& m) {
    m.req = r.u32();
    const size_t n = r.count(0, kMaxFriendSearch);
    m.hits.reserve(n);
    for (size_t i = 0; i < n && r.ok; ++i) {
      FriendSearchHit h;
      h.number = r.u32();
      h.name = r.str(kMaxName);
      h.relation = r.u8();
      m.hits.push_back(std::move(h));
    }
  });
}

Bytes Encode(const FriendAction& m) {
  Writer w;
  w.u8(m.op);
  w.u32(m.target_number);
  w.str(m.target_name, kMaxName);
  return w.done();
}
std::optional<FriendAction> DecodeFriendAction(std::span<const uint8_t> b) {
  return DecodeWith<FriendAction>(b, [](Reader& r, FriendAction& m) {
    m.op = r.u8();
    m.target_number = r.u32();
    m.target_name = r.str(kMaxName);
  });
}

Bytes Encode(const FriendActionResult& m) {
  Writer w;
  w.u32(m.req);
  w.u8(m.status);
  w.u32(m.target_number);
  w.str(m.target_name, kMaxName);
  return w.done();
}
std::optional<FriendActionResult> DecodeFriendActionResult(std::span<const uint8_t> b) {
  return DecodeWith<FriendActionResult>(b, [](Reader& r, FriendActionResult& m) {
    m.req = r.u32();
    m.status = r.u8();
    m.target_number = r.u32();
    m.target_name = r.str(kMaxName);
  });
}

Bytes Encode(const PresenceSet& m) {
  Writer w;
  w.u8(m.activity);
  w.u8(m.privacy_flags);
  return w.done();
}
std::optional<PresenceSet> DecodePresenceSet(std::span<const uint8_t> b) {
  return DecodeWith<PresenceSet>(b, [](Reader& r, PresenceSet& m) {
    m.activity = r.u8();
    m.privacy_flags = r.u8();
  });
}

Bytes Encode(const FriendInvite& m) {
  Writer w;
  w.raw(m.sid);
  w.u32(m.target_number);
  return w.done();
}
std::optional<FriendInvite> DecodeFriendInvite(std::span<const uint8_t> b) {
  return DecodeWith<FriendInvite>(b, [](Reader& r, FriendInvite& m) {
    r.fixed(&m.sid);
    m.target_number = r.u32();
  });
}

Bytes Encode(const FriendInviteResult& m) {
  Writer w;
  w.u32(m.req);
  w.u8(m.status);
  w.u8(m.sent_count);
  return w.done();
}
std::optional<FriendInviteResult> DecodeFriendInviteResult(std::span<const uint8_t> b) {
  return DecodeWith<FriendInviteResult>(b, [](Reader& r, FriendInviteResult& m) {
    m.req = r.u32();
    m.status = r.u8();
    m.sent_count = r.u8();
  });
}

Bytes Encode(const RoomLookup& m) {
  Writer w;
  w.raw(m.sid);
  return w.done();
}
std::optional<RoomLookup> DecodeRoomLookup(std::span<const uint8_t> b) {
  return DecodeWith<RoomLookup>(b, [](Reader& r, RoomLookup& m) { r.fixed(&m.sid); });
}

Bytes Encode(const RoomLookupResult& m) {
  const bool has_room = (m.flags & kLookupFlagHasRoom) != 0;
  if (has_room != m.room.has_value()) return {};
  Writer w;
  w.u32(m.req);
  w.u8(m.status);
  w.u8(m.flags);
  w.u8(m.pub_slots);
  w.u8(m.priv_slots);
  w.u8(m.filled_pub);
  w.u8(m.filled_priv);
  w.u8(m.effective_cap);
  if (m.room) WriteRoomEntry(w, *m.room);
  return w.done();
}
std::optional<RoomLookupResult> DecodeRoomLookupResult(std::span<const uint8_t> b) {
  return DecodeWith<RoomLookupResult>(b, [](Reader& r, RoomLookupResult& m) {
    m.req = r.u32();
    m.status = r.u8();
    m.flags = r.u8();
    m.pub_slots = r.u8();
    m.priv_slots = r.u8();
    m.filled_pub = r.u8();
    m.filled_priv = r.u8();
    m.effective_cap = r.u8();
    if (r.ok && (m.flags & kLookupFlagHasRoom) != 0) {
      RoomEntry e = ReadRoomEntry(r);
      if (r.ok) m.room = std::move(e);
    }
  });
}

Bytes Encode(const FriendPresencePush& m) {
  Writer w;
  WriteFriendEntry(w, m.entry);
  return w.done();
}
std::optional<FriendPresencePush> DecodeFriendPresencePush(std::span<const uint8_t> b) {
  return DecodeWith<FriendPresencePush>(b, [](Reader& r, FriendPresencePush& m) { m.entry = ReadFriendEntry(r); });
}

Bytes Encode(const FriendEventPush& m) {
  Writer w;
  w.u8(m.event);
  w.u32(m.number);
  w.str(m.name, kMaxName);
  return w.done();
}
std::optional<FriendEventPush> DecodeFriendEventPush(std::span<const uint8_t> b) {
  return DecodeWith<FriendEventPush>(b, [](Reader& r, FriendEventPush& m) {
    m.event = r.u8();
    m.number = r.u32();
    m.name = r.str(kMaxName);
  });
}

Bytes Encode(const FriendInvitePush& m) {
  Writer w;
  WriteFriendInviteEntry(w, m.invite);
  return w.done();
}
std::optional<FriendInvitePush> DecodeFriendInvitePush(std::span<const uint8_t> b) {
  return DecodeWith<FriendInvitePush>(b, [](Reader& r, FriendInvitePush& m) { m.invite = ReadFriendInviteEntry(r); });
}

// ---- connection type, pre-join ping probe & room rejoin (types 94, 96..99) ----
Bytes Encode(const ConnTypeSet& m) {
  if (m.conn_type > kConnWifi) return {};
  Writer w;
  w.u8(m.conn_type);
  return w.done();
}
std::optional<ConnTypeSet> DecodeConnTypeSet(std::span<const uint8_t> b) {
  return DecodeWith<ConnTypeSet>(b, [](Reader& r, ConnTypeSet& m) {
    m.conn_type = r.u8();
    if (r.ok && m.conn_type > kConnWifi) r.fail();
  });
}

Bytes Encode(const RoomProbeReq& m) {
  Writer w;
  w.raw(m.sid);
  return w.done();
}
std::optional<RoomProbeReq> DecodeRoomProbeReq(std::span<const uint8_t> b) {
  return DecodeWith<RoomProbeReq>(b, [](Reader& r, RoomProbeReq& m) { r.fixed(&m.sid); });
}

Bytes Encode(const RoomProbeGrant& m) {
  Writer w;
  w.u32(m.req);
  w.u8(m.status);
  w.u16(m.max_ping_ms);
  w.u32(m.host_number);
  w.raw(m.host_ip);
  w.u16(m.host_port);
  w.raw(m.probe_token);
  return w.done();
}
std::optional<RoomProbeGrant> DecodeRoomProbeGrant(std::span<const uint8_t> b) {
  return DecodeWith<RoomProbeGrant>(b, [](Reader& r, RoomProbeGrant& m) {
    m.req = r.u32();
    m.status = r.u8();
    m.max_ping_ms = r.u16();
    m.host_number = r.u32();
    r.fixed(&m.host_ip);
    m.host_port = r.u16();
    r.fixed(&m.probe_token);
  });
}

Bytes Encode(const RoomJoinPing& m) {
  if (m.path > 2) return {};
  Writer w;
  w.raw(m.sid);
  w.raw(m.probe_token);
  w.u16(m.measured_rtt_ms);
  w.u8(m.path);
  return w.done();
}
std::optional<RoomJoinPing> DecodeRoomJoinPing(std::span<const uint8_t> b) {
  return DecodeWith<RoomJoinPing>(b, [](Reader& r, RoomJoinPing& m) {
    r.fixed(&m.sid);
    r.fixed(&m.probe_token);
    m.measured_rtt_ms = r.u16();
    m.path = r.u8();
    if (r.ok && m.path > 2) r.fail();
  });
}

Bytes Encode(const RoomRejoin& m) {
  Writer w;
  w.raw(m.sid);
  w.raw(m.token);
  return w.done();
}
std::optional<RoomRejoin> DecodeRoomRejoin(std::span<const uint8_t> b) {
  return DecodeWith<RoomRejoin>(b, [](Reader& r, RoomRejoin& m) {
    r.fixed(&m.sid);
    r.fixed(&m.token);
  });
}

Bytes Encode(const MatchStartEx& m) {
  if ((m.flags & ~kMatchStartFlagsMask) != 0) return {};
  Writer w;
  w.raw(m.sid);
  w.u32(m.match_seq);
  w.u8(m.track);
  w.u8(m.mode);
  w.u8(m.rounds);
  WriteTeamXuids(w, m.team_a);
  WriteTeamXuids(w, m.team_b);
  w.u8(m.flags);
  return w.done();
}
std::optional<MatchStartEx> DecodeMatchStartEx(std::span<const uint8_t> b) {
  return DecodeWith<MatchStartEx>(b, [](Reader& r, MatchStartEx& m) {
    r.fixed(&m.sid);
    m.match_seq = r.u32();
    m.track = r.u8();
    m.mode = r.u8();
    m.rounds = r.u8();
    m.team_a = ReadTeamXuids(r);
    m.team_b = ReadTeamXuids(r);
    m.flags = r.u8();
    if (r.ok && (m.flags & ~kMatchStartFlagsMask) != 0) r.fail();
  });
}

// ---- W2 ----
Bytes Encode(const Hello0& m) {
  Writer w;
  WriteUdpHeader(w, kKindHello0);
  w.u32(m.number);
  Pad(w);
  return w.done();
}
std::optional<Hello0> DecodeHello0(std::span<const uint8_t> b) {
  return DecodeWith<Hello0>(b, [](Reader& r, Hello0& m) {
    ReadUdpHeader(r, kKindHello0);
    m.number = r.u32();
    ReadPad(r, kHelloSize - kUdpHeader - 4);
  });
}

Bytes Encode(const Cookie& m) {
  Writer w;
  WriteUdpHeader(w, kKindCookie);
  w.raw(m.cookie);
  return w.done();
}
std::optional<Cookie> DecodeCookie(std::span<const uint8_t> b) {
  return DecodeWith<Cookie>(b, [](Reader& r, Cookie& m) {
    ReadUdpHeader(r, kKindCookie);
    r.fixed(&m.cookie);
  });
}

Bytes Encode(const Hello1& m) {
  Writer w;
  WriteUdpHeader(w, kKindHello1);
  w.u32(m.number);
  w.raw(m.cookie);
  w.u32(m.counter);
  w.raw(m.mac);
  Pad(w);
  return w.done();
}
std::optional<Hello1> DecodeHello1(std::span<const uint8_t> b) {
  return DecodeWith<Hello1>(b, [](Reader& r, Hello1& m) {
    ReadUdpHeader(r, kKindHello1);
    m.number = r.u32();
    r.fixed(&m.cookie);
    m.counter = r.u32();
    r.fixed(&m.mac);
    ReadPad(r, kHelloSize - kUdpHeader - 4 - 16 - 4 - 16);
  });
}

Bytes Encode(const HelloOk& m) {
  Writer w;
  WriteUdpHeader(w, kKindHelloOk);
  w.u32(m.counter);
  w.raw(m.ip);
  w.u16(m.port);
  return w.done();
}
std::optional<HelloOk> DecodeHelloOk(std::span<const uint8_t> b) {
  return DecodeWith<HelloOk>(b, [](Reader& r, HelloOk& m) {
    ReadUdpHeader(r, kKindHelloOk);
    m.counter = r.u32();
    r.fixed(&m.ip);
    m.port = r.u16();
  });
}

Bytes Encode(const UdpPing& m) {
  Writer w;
  WriteUdpHeader(w, kKindPing);
  w.u32(m.number);
  w.u32(m.t_ms);
  w.raw(m.mac);
  return w.done();
}
std::optional<UdpPing> DecodeUdpPing(std::span<const uint8_t> b) {
  return DecodeWith<UdpPing>(b, [](Reader& r, UdpPing& m) {
    ReadUdpHeader(r, kKindPing);
    m.number = r.u32();
    m.t_ms = r.u32();
    r.fixed(&m.mac);
  });
}

Bytes Encode(const UdpPong& m) {
  Writer w;
  WriteUdpHeader(w, kKindPong);
  w.u32(m.t_ms);
  return w.done();
}
std::optional<UdpPong> DecodeUdpPong(std::span<const uint8_t> b) {
  return DecodeWith<UdpPong>(b, [](Reader& r, UdpPong& m) {
    ReadUdpHeader(r, kKindPong);
    m.t_ms = r.u32();
  });
}

Bytes Encode(const Relay& m) { return EncodeRelayLike(m, kKindRelay); }
Bytes Encode(const Direct& m) { return EncodeRelayLike(m, kKindDirect); }
std::optional<Relay> DecodeRelay(std::span<const uint8_t> b) { return DecodeRelayLike<Relay>(b, kKindRelay); }
std::optional<Direct> DecodeDirect(std::span<const uint8_t> b) { return DecodeRelayLike<Direct>(b, kKindDirect); }

Bytes Encode(const PreProbe& m) {
  Writer w;
  WriteUdpHeader(w, kKindPreProbe);
  w.raw(m.probe_token);
  w.u32(m.from);
  w.u32(m.to);
  w.u32(m.id);
  w.u32(m.t_ms);
  w.raw(m.peer_ip);
  w.u16(m.peer_port);
  return w.done();
}
std::optional<PreProbe> DecodePreProbe(std::span<const uint8_t> b) {
  return DecodeWith<PreProbe>(b, [](Reader& r, PreProbe& m) {
    ReadUdpHeader(r, kKindPreProbe);
    r.fixed(&m.probe_token);
    m.from = r.u32();
    m.to = r.u32();
    m.id = r.u32();
    m.t_ms = r.u32();
    r.fixed(&m.peer_ip);
    m.peer_port = r.u16();
  });
}

Bytes Encode(const PrePong& m) {
  Writer w;
  WriteUdpHeader(w, kKindPrePong);
  w.raw(m.probe_token);
  w.u32(m.from);
  w.u32(m.to);
  w.u32(m.id);
  w.u32(m.t_ms);
  return w.done();
}
std::optional<PrePong> DecodePrePong(std::span<const uint8_t> b) {
  return DecodeWith<PrePong>(b, [](Reader& r, PrePong& m) {
    ReadUdpHeader(r, kKindPrePong);
    r.fixed(&m.probe_token);
    m.from = r.u32();
    m.to = r.u32();
    m.id = r.u32();
    m.t_ms = r.u32();
  });
}

// ---- W1 frames ----
Bytes Frame(std::span<const uint8_t> key, uint8_t dir, uint8_t type, uint32_t seq, std::span<const uint8_t> body) {
  if (body.size() > kMaxFrameBody) return {};
  Writer w;
  w.u32(static_cast<uint32_t>(kFrameOverhead + body.size()));
  w.u8(type);
  w.u32(seq);
  w.raw(body);
  w.raw(FrameMac(key, dir, type, seq, body));
  return w.done();
}

std::optional<FrameView> Unframe(std::span<const uint8_t> key, uint8_t dir, uint32_t want_seq,
                                 std::span<const uint8_t> bytes, FrameError* error) {
  FrameError dummy;
  FrameError& err = error ? *error : dummy;
  if (bytes.size() < 4) {
    err = FrameError::kShort;
    return std::nullopt;
  }
  const uint32_t len = static_cast<uint32_t>(bytes[0]) | static_cast<uint32_t>(bytes[1]) << 8 |
                       static_cast<uint32_t>(bytes[2]) << 16 | static_cast<uint32_t>(bytes[3]) << 24;
  if (len < kFrameOverhead || len > kMaxFrame || bytes.size() - 4 != len) {
    err = FrameError::kLen;
    return std::nullopt;
  }
  FrameView v;
  v.type = bytes[4];
  v.seq = static_cast<uint32_t>(bytes[5]) | static_cast<uint32_t>(bytes[6]) << 8 |
          static_cast<uint32_t>(bytes[7]) << 16 | static_cast<uint32_t>(bytes[8]) << 24;
  v.body = bytes.subspan(9, len - kFrameOverhead);
  const std::array<uint8_t, 16> want = FrameMac(key, dir, v.type, v.seq, v.body);
  uint8_t diff = 0;
  for (size_t i = 0; i < 16; ++i) diff |= static_cast<uint8_t>(want[i] ^ bytes[bytes.size() - 16 + i]);
  if (diff != 0) {
    err = FrameError::kMac;
    return std::nullopt;
  }
  if (v.seq != want_seq) {
    err = FrameError::kSeq;
    return std::nullopt;
  }
  err = FrameError::kNone;
  return v;
}

// ---- rp::meet::Record as a blob ----
Bytes EncodeRecord(const rp::meet::Record& record) {
  if (record.size() > kMaxRecordPairs) return {};
  Writer w;
  w.u16(static_cast<uint16_t>(record.size()));
  for (const auto& [key, value] : record) {
    if (key.size() > 255 || value.size() > kMaxRecord) return {};
    w.u8(static_cast<uint8_t>(key.size()));
    w.b.insert(w.b.end(), key.begin(), key.end());
    w.u16(static_cast<uint16_t>(value.size()));
    w.b.insert(w.b.end(), value.begin(), value.end());
    if (w.b.size() > kMaxRecord) return {};
  }
  return w.done();
}

std::optional<rp::meet::Record> DecodeRecord(std::span<const uint8_t> bytes) {
  if (bytes.size() > kMaxRecord) return std::nullopt;
  Reader r(bytes);
  rp::meet::Record out;
  const size_t n = r.u16();
  if (!r.ok || n > kMaxRecordPairs) return std::nullopt;
  for (size_t i = 0; i < n; ++i) {
    const size_t klen = r.u8();
    const uint8_t* k = r.take(klen);
    const size_t vlen = r.u16();
    const uint8_t* v = r.take(vlen);
    if (!r.ok) return std::nullopt;
    std::string key(reinterpret_cast<const char*>(k), klen);
    if (out.count(key) != 0) return std::nullopt;  // a repeated key
    out.emplace(std::move(key), std::string(reinterpret_cast<const char*>(v), vlen));
  }
  if (!r.done()) return std::nullopt;
  return out;
}

}  // namespace doa4::rpo::wire
