// Host test for the real-online wire codec (src/retail/rpo_wire.h, rpo_wire.cpp), the C++ twin of the Go server's
// server/internal/wire. Built and run by run_rpo_wire_test.bat. Writes no file, opens no socket.
//
// Oracles:
// - The vector file server/testdata/wire_vectors.json (written by the Go codec), through the generated
//   rpo_wire_vectors.inc: every message row decodes to the row's field values (compared as compact JSON in the
//   file's own key order, so a decoder that swaps two same-width fields or reads them in another order differs), and
//   encodes back to the row's bytes. The handshake's two frames are framed and unframed byte for byte.
// - Every other fixture is built byte by byte here (the W builder below, not the codec's writer), from WIRE.md's
//   widths; each bound has its last accepted value beside its first refused one, with every byte the refused length
//   promises present, so the only thing that can refuse it is the bound itself (a removed bound check then decodes).
//
// Wrong versions these fixtures exclude: two same-width fields swapped in a decoder or encoder (the vector rows carry
// distinct non-zero values); a bound off by one either way (each bound pinned on both sides); a decoder that ignores
// trailing bytes or accepts a short read (every vector with one byte added, every proper prefix); a u8-width count
// given a smaller bound (ROOM_LIST 26 and 255, n_views / n / n_boards 255 decode); a u8 enum checked for meaning
// (mode, reason, op, type, has_fp, verdict at 200 or 7 decode); text cleaned in the codec (REFUSE 0x07 / 0x7F kept);
// a Frame/Unframe that skips the seq, the len or the mac check, that treats an empty key as anything but the zero mac,
// or that special-cases REFUSE (type 3); an EncodeRecord that writes in insertion order or a DecodeRecord that lets a
// repeated key overwrite.

#include "../../src/retail/rpo_wire.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      std::fflush(stdout);                                        \
      ++g_failures;                                               \
    }                                                             \
  } while (0)
#define CHECK_MSG(cond, what)                                                       \
  do {                                                                              \
    ++g_checks;                                                                     \
    if (!(cond)) {                                                                  \
      std::printf("FAIL %s:%d: %s [%s]\n", __FILE__, __LINE__, #cond, (what));      \
      std::fflush(stdout);                                                          \
      ++g_failures;                                                                 \
    }                                                                               \
  } while (0)

struct MessageVector {
  const char* name;
  const char* side;
  int type;
  const char* hex;
  const char* fields;
  const char* extra;
};
struct FrameVector {
  const char* name;
  int dir;
  unsigned seq;
  int type;
  const char* key;
  const char* body;
  const char* frame;
};
#include "rpo_wire_vectors.inc"

using namespace doa4::rpo::wire;
using doa4::rp::meet::Record;

namespace {

using Span = std::span<const uint8_t>;

int Nibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

Bytes Hex(const char* s) {
  Bytes out;
  size_t n = std::strlen(s);
  if (n % 2 != 0) {
    std::printf("BROKEN TEST: odd hex literal %s\n", s);
    std::exit(2);
  }
  for (size_t i = 0; i < n; i += 2) {
    int hi = Nibble(s[i]), lo = Nibble(s[i + 1]);
    if (hi < 0 || lo < 0) {
      std::printf("BROKEN TEST: bad hex literal %s\n", s);
      std::exit(2);
    }
    out.push_back(static_cast<uint8_t>(hi * 16 + lo));
  }
  return out;
}

std::string ToHex(Span b) {
  static const char* d = "0123456789abcdef";
  std::string s;
  for (uint8_t c : b) {
    s += d[c >> 4];
    s += d[c & 15];
  }
  return s;
}

// ---- a byte builder of the test's own (WIRE.md widths, little-endian) ----
struct W {
  Bytes b;
  W& u8(uint32_t v) { b.push_back(static_cast<uint8_t>(v)); return *this; }
  W& u16(uint32_t v) { for (int i = 0; i < 2; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); return *this; }
  W& u32(uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); return *this; }
  W& u64(uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); return *this; }
  W& i64(int64_t v) { return u64(static_cast<uint64_t>(v)); }
  W& fill(size_t n, uint8_t v) { b.insert(b.end(), n, v); return *this; }
  W& raw(Span p) { b.insert(b.end(), p.begin(), p.end()); return *this; }
  W& text(std::string_view s) { b.insert(b.end(), s.begin(), s.end()); return *this; }
  W& str(std::string_view s) { return u8(static_cast<uint32_t>(s.size())).text(s); }  // strN with the length given
  W& str16(std::string_view s) { return u16(static_cast<uint32_t>(s.size())).text(s); }  // u16 len + bytes
  W& blob(size_t n, uint8_t v) { return u16(static_cast<uint32_t>(n)).fill(n, v); }    // blob16 of n bytes
  W& udp(uint8_t kind) { return u32(kMagicUdp).u8(1).u8(kind); }
  W& prop(uint16_t id, uint8_t op, uint8_t type) { return u16(id).u8(op).u8(type).fill(8, 0x5A); }
  W& props(size_t n) {
    u8(static_cast<uint32_t>(n));
    for (size_t i = 0; i < n; ++i) prop(static_cast<uint16_t>(i + 1), 1, 2);
    return *this;
  }
};

// ---- the decoded value as compact JSON, in WIRE.md's field order (the vector file's "fields") ----
std::string Q(std::string_view s) {
  std::string o = "\"";
  for (size_t i = 0; i < s.size();) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c == '"') { o += "\\\""; ++i; }
    else if (c == '\\') { o += "\\\\"; ++i; }
    else if (c == '\n') { o += "\\n"; ++i; }
    else if (c == '\r') { o += "\\r"; ++i; }
    else if (c == '\t') { o += "\\t"; ++i; }
    else if (c == '\b') { o += "\\b"; ++i; }
    else if (c == '\f') { o += "\\f"; ++i; }
    else if (c < 0x20) {
      char buf[8];
      std::snprintf(buf, sizeof buf, "\\u%04x", c);
      o += buf;
      ++i;
    } else if (c < 0x80) {
      o += static_cast<char>(c);
      ++i;
    } else {
      // Decode UTF-8 codepoint to match Python json.dumps(..., ensure_ascii=True).
      uint32_t cp = 0;
      size_t len = 0;
      if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
        unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
        if ((c1 & 0xC0) == 0x80) {
          cp = ((c & 0x1Fu) << 6) | (c1 & 0x3Fu);
          if (cp >= 0x80) len = 2;
        }
      } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
        unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
        unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
        if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80) {
          cp = ((c & 0x0Fu) << 12) | ((c1 & 0x3Fu) << 6) | (c2 & 0x3Fu);
          if (cp >= 0x800 && !(cp >= 0xD800 && cp <= 0xDFFF)) len = 3;
        }
      } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
        unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
        unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
        unsigned char c3 = static_cast<unsigned char>(s[i + 3]);
        if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80 && (c3 & 0xC0) == 0x80) {
          cp = ((c & 0x07u) << 18) | ((c1 & 0x3Fu) << 12) | ((c2 & 0x3Fu) << 6) | (c3 & 0x3Fu);
          if (cp >= 0x10000 && cp <= 0x10FFFF) len = 4;
        }
      }
      if (len == 0) {
        char buf[8];
        std::snprintf(buf, sizeof buf, "\\u%04x", c);
        o += buf;
        ++i;
      } else if (cp <= 0xFFFF) {
        char buf[8];
        std::snprintf(buf, sizeof buf, "\\u%04x", cp);
        o += buf;
        i += len;
      } else {
        uint32_t u = cp - 0x10000;
        char buf[16];
        std::snprintf(buf, sizeof buf, "\\u%04x\\u%04x", 0xD800 + (u >> 10), 0xDC00 + (u & 0x3FF));
        o += buf;
        i += len;
      }
    }
  }
  return o + "\"";
}
template <class T>
std::enable_if_t<std::is_integral_v<T>, std::string> J(T v) {
  return std::to_string(v);
}
std::string J(const std::string& s) { return Q(s); }
template <size_t N>
std::string J(const std::array<uint8_t, N>& a) { return Q(ToHex(a)); }
std::string J(const Bytes& b) { return Q(ToHex(b)); }

struct O {
  std::string s = "{";
  O& f(const char* k, const std::string& v) {
    if (s.size() > 1) s += ",";
    s += Q(k) + ":" + v;
    return *this;
  }
  std::string done() { return s + "}"; }
};
template <class T, class F>
std::string List(const std::vector<T>& v, F f) {
  std::string s = "[";
  for (size_t i = 0; i < v.size(); ++i) s += (i ? "," : "") + f(v[i]);
  return s + "]";
}

std::string F(const Prop& p) {
  return O().f("prop_id", J(p.prop_id)).f("op", J(p.op)).f("type", J(p.type)).f("raw", J(p.raw)).done();
}
std::string Props(const std::vector<Prop>& v) { return List(v, [](const Prop& p) { return F(p); }); }
std::string F(const View& v) { return O().f("view_id", J(v.view_id)).f("props", Props(v.props)).done(); }
std::string Views(const std::vector<View>& v) { return List(v, [](const View& x) { return F(x); }); }
std::string F(const BoardRow& r) {
  return O().f("rank", J(r.rank)).f("xuid", J(r.xuid)).f("name", J(r.name)).f("props", Props(r.props)).done();
}
std::string F(const BoardPage& p) {
  return O()
      .f("view_id", J(p.view_id))
      .f("rating_prop", J(p.rating_prop))
      .f("total", J(p.total))
      .f("rows", List(p.rows, [](const BoardRow& r) { return F(r); }))
      .done();
}
std::string F(const Member& m) {
  return O()
      .f("number", J(m.number))
      .f("xuid", J(m.xuid))
      .f("name", J(m.name))
      .f("flags", J(m.flags))
      .f("ip", J(m.ip))
      .f("port", J(m.port))
      .done();
}
std::string F(const RoomEntry& e) {
  return O()
      .f("sid", J(e.sid))
      .f("host_number", J(e.host_number))
      .f("filled", J(e.filled))
      .f("total", J(e.total))
      .f("host_rtt_ms", J(e.host_rtt_ms))
      .f("verdict", J(e.verdict))
      .f("record", J(e.record))
      .f("qos", J(e.qos))
      .done();
}
std::string F(const Hello& m) {
  return O()
      .f("proto", J(m.proto))
      .f("build_id", J(m.build_id))
      .f("client_eph", J(m.client_eph))
      .f("client_nonce", J(m.client_nonce))
      .done();
}
std::string F(const Challenge& m) {
  return O().f("server_eph", J(m.server_eph)).f("server_nonce", J(m.server_nonce)).f("sig", J(m.sig)).done();
}
std::string F(const Refuse& m) { return O().f("code", J(m.code)).f("text", J(m.text)).done(); }
std::string F(const Signin& m) {
  return O()
      .f("pubkey", J(m.pubkey))
      .f("name", J(m.name))
      .f("has_fp", J(m.has_fp))
      .f("fp", J(m.fp))
      .f("sig", J(m.sig))
      .done();
}
std::string F(const Welcome& m) {
  return O()
      .f("number", J(m.number))
      .f("xuid", J(m.xuid))
      .f("udp_ticket", J(m.udp_ticket))
      .f("udp_port", J(m.udp_port))
      .f("heartbeat_s", J(m.heartbeat_s))
      .f("views", Views(m.views))
      .f("boards", List(m.boards, [](const BoardPage& p) { return F(p); }))
      .done();
}
std::string F(const Ack& m) { return O().f("req", J(m.req)).f("status", J(m.status)).done(); }
std::string F(const RoomCreate& m) {
  return O()
      .f("sid", J(m.sid))
      .f("public_slots", J(m.public_slots))
      .f("private_slots", J(m.private_slots))
      .f("has_token", J(m.has_token))
      .f("token", J(m.token))
      .f("record", J(m.record))
      .f("qos", J(m.qos))
      .done();
}
std::string F(const RoomCreated& m) {
  return O().f("req", J(m.req)).f("status", J(m.status)).f("token", J(m.token)).done();
}
std::string F(const RoomSearch& m) { return O().f("max", J(m.max)).done(); }
std::string F(const RoomList& m) {
  return O().f("req", J(m.req)).f("rooms", List(m.rooms, [](const RoomEntry& e) { return F(e); })).done();
}
std::string F(const RoomJoin& m) { return O().f("sid", J(m.sid)).done(); }
std::string F(const RoomJoined& m) {
  return O().f("req", J(m.req)).f("status", J(m.status)).f("token", J(m.token)).done();
}
std::string F(const RoomLeave& m) { return O().f("sid", J(m.sid)).done(); }
std::string F(const RoomDelete& m) { return O().f("sid", J(m.sid)).done(); }
std::string F(const RoomStart& m) { return O().f("sid", J(m.sid)).done(); }
std::string F(const RoomEnd& m) { return O().f("sid", J(m.sid)).done(); }
std::string F(const RoomHeartbeat& m) {
  return O().f("sid", J(m.sid)).f("filled", J(m.filled)).f("qos", J(m.qos)).done();
}
std::string F(const CatalogSet& m) { return O().f("catalog", J(m.catalog)).done(); }
std::string F(const RoomClaim& m) {
  return O()
      .f("sid", J(m.sid))
      .f("public_slots", J(m.public_slots))
      .f("private_slots", J(m.private_slots))
      .f("record", J(m.record))
      .f("qos", J(m.qos))
      .done();
}
std::string F(const StatsWrite& m) {
  return O().f("write_id", J(m.write_id)).f("xuid", J(m.xuid)).f("views", Views(m.views)).done();
}
std::string F(const StatsRead& m) {
  return O().f("xuid", J(m.xuid)).f("view_ids", List(m.view_ids, [](uint32_t v) { return J(v); })).done();
}
std::string F(const Stats& m) { return O().f("req", J(m.req)).f("views", Views(m.views)).done(); }
std::string F(const BoardRead& m) {
  return O()
      .f("view_id", J(m.view_id))
      .f("rating_prop", J(m.rating_prop))
      .f("mode", J(m.mode))
      .f("start_rank", J(m.start_rank))
      .f("xuid", J(m.xuid))
      .f("rows", J(m.rows))
      .done();
}
std::string F(const Board& m) { return O().f("req", J(m.req)).f("page", F(m.page)).done(); }
std::string F(const RttReport& m) { return O().f("server_rtt_ms", J(m.server_rtt_ms)).done(); }
std::string F(const Ping&) { return "{}"; }
std::string F(const Pong& m) { return O().f("req", J(m.req)).done(); }
std::string F(const Members& m) {
  return O()
      .f("sid", J(m.sid))
      .f("token", J(m.token))
      .f("verdict", J(m.verdict))
      .f("members", List(m.members, [](const Member& x) { return F(x); }))
      .done();
}
std::string F(const RoomGone& m) { return O().f("sid", J(m.sid)).f("reason", J(m.reason)).done(); }
std::string F(const Replaced&) { return "{}"; }
std::string F(const MemberCatalog& m) {
  return O().f("sid", J(m.sid)).f("number", J(m.number)).f("catalog", J(m.catalog)).done();
}
std::string F(const PromoList&) { return "{}"; }
std::string F(const PromoItem& it) {
  return O()
      .f("id", J(it.id))
      .f("flags", J(it.flags))
      .f("zack_cash", J(it.zack_cash))
      .f("lobby_id", J(it.lobby_id))
      .f("popup_text", J(it.popup_text))
      .f("nikki_grant_text", J(it.nikki_grant_text))
      .f("nikki_pick_text", J(it.nikki_pick_text))
      .done();
}
std::string F(const Promos& m) {
  return O()
      .f("zack_cash_pct", J(m.zack_cash_pct))
      .f("items", List(m.items, [](const PromoItem& it) { return F(it); }))
      .done();
}
std::string F(const PromoClaim& m) {
  return O().f("id", J(m.id)).f("stage", J(m.stage)).f("lobby_id", J(m.lobby_id)).done();
}
std::string F(const PromoPresentClaim& m) {
  return O().f("id", J(m.id)).f("owned_z", J(m.owned_z)).done();
}
std::string F(const MatchStart& m) {
  auto u64s = [](const std::vector<uint64_t>& v) { return List(v, [](uint64_t x) { return J(x); }); };
  return O()
      .f("sid", J(m.sid))
      .f("match_seq", J(m.match_seq))
      .f("track", J(m.track))
      .f("mode", J(m.mode))
      .f("rounds", J(m.rounds))
      .f("team_a", u64s(m.team_a))
      .f("team_b", u64s(m.team_b))
      .done();
}
std::string F(const MatchResult& m) {
  return O().f("sid", J(m.sid)).f("match_seq", J(m.match_seq)).f("outcome", J(m.outcome)).done();
}
std::string F(const MatchSettled& m) {
  return O()
      .f("sid", J(m.sid))
      .f("match_seq", J(m.match_seq))
      .f("track", J(m.track))
      .f("status", J(m.status))
      .f("new_gp", J(m.new_gp))
      .f("gp_delta", J(m.gp_delta))
      .f("new_cash", J(m.new_cash))
      .f("cash_delta", J(m.cash_delta))
      .done();
}
std::string F(const RoomBonusClaim& m) {
  return O().f("sid", J(m.sid)).f("track", J(m.track)).f("mode", J(m.mode)).f("rounds", J(m.rounds)).done();
}
std::string F(const EconomyGet&) { return "{}"; }
std::string F(const EconomyState& m) {
  return O()
      .f("req", J(m.req))
      .f("flags", J(m.flags))
      .f("reset_epoch", J(m.reset_epoch))
      .f("gp_0e", J(m.gp_0e))
      .f("gp_0f", J(m.gp_0f))
      .f("zack_cash", J(m.zack_cash))
      .f("playtime_sec", J(m.playtime_sec))
      .f("milestone_sec", J(m.milestone_sec))
      .f("owned_z", J(m.owned_z))
      .f("equip_z", J(m.equip_z))
      .done();
}
std::string F(const EconomyMigrate& m) {
  return O()
      .f("zack_cash", J(m.zack_cash))
      .f("playtime_sec", J(m.playtime_sec))
      .f("milestone_sec", J(m.milestone_sec))
      .f("owned_z", J(m.owned_z))
      .f("equip_z", J(m.equip_z))
      .done();
}
std::string F(const EconomyBuy& m) {
  return O().f("cost", J(m.cost)).f("is_free_starter", J(m.is_free_starter)).f("owned_z", J(m.owned_z)).done();
}
std::string F(const EconomyMilestone& m) { return O().f("owned_z", J(m.owned_z)).done(); }
std::string F(const EconomyEquip& m) { return O().f("equip_z", J(m.equip_z)).done(); }
std::string F(const FriendEntry& e) {
  return O()
      .f("number", J(e.number))
      .f("xuid", J(e.xuid))
      .f("name", J(e.name))
      .f("flags", J(e.flags))
      .f("activity", J(e.activity))
      .f("sid", J(e.sid))
      .f("pub_slots", J(e.pub_slots))
      .f("priv_slots", J(e.priv_slots))
      .f("filled_pub", J(e.filled_pub))
      .f("filled_priv", J(e.filled_priv))
      .f("effective_cap", J(e.effective_cap))
      .done();
}
std::string F(const FriendReqEntry& e) { return O().f("number", J(e.number)).f("name", J(e.name)).done(); }
std::string F(const FriendInviteEntry& e) {
  return O()
      .f("sid", J(e.sid))
      .f("inviter_number", J(e.inviter_number))
      .f("inviter_name", J(e.inviter_name))
      .f("pub_slots", J(e.pub_slots))
      .f("priv_slots", J(e.priv_slots))
      .f("filled_pub", J(e.filled_pub))
      .f("filled_priv", J(e.filled_priv))
      .f("effective_cap", J(e.effective_cap))
      .f("expires_s", J(e.expires_s))
      .done();
}
std::string F(const FriendSearchHit& h) {
  return O().f("number", J(h.number)).f("name", J(h.name)).f("relation", J(h.relation)).done();
}
std::string F(const FriendsSync&) { return "{}"; }
std::string F(const FriendsState& m) {
  return O()
      .f("req", J(m.req))
      .f("privacy_flags", J(m.privacy_flags))
      .f("friends", List(m.friends, [](const FriendEntry& e) { return F(e); }))
      .f("incoming", List(m.incoming, [](const FriendReqEntry& e) { return F(e); }))
      .f("outgoing", List(m.outgoing, [](const FriendReqEntry& e) { return F(e); }))
      .f("invites", List(m.invites, [](const FriendInviteEntry& e) { return F(e); }))
      .done();
}
std::string F(const FriendSearch& m) { return O().f("prefix", J(m.prefix)).done(); }
std::string F(const FriendSearchResult& m) {
  return O().f("req", J(m.req)).f("hits", List(m.hits, [](const FriendSearchHit& h) { return F(h); })).done();
}
std::string F(const FriendAction& m) {
  return O().f("op", J(m.op)).f("target_number", J(m.target_number)).f("target_name", J(m.target_name)).done();
}
std::string F(const FriendActionResult& m) {
  return O()
      .f("req", J(m.req))
      .f("status", J(m.status))
      .f("target_number", J(m.target_number))
      .f("target_name", J(m.target_name))
      .done();
}
std::string F(const PresenceSet& m) {
  return O().f("activity", J(m.activity)).f("privacy_flags", J(m.privacy_flags)).done();
}
std::string F(const FriendInvite& m) {
  return O().f("sid", J(m.sid)).f("target_number", J(m.target_number)).done();
}
std::string F(const FriendInviteResult& m) {
  return O().f("req", J(m.req)).f("status", J(m.status)).f("sent_count", J(m.sent_count)).done();
}
std::string F(const RoomLookup& m) { return O().f("sid", J(m.sid)).done(); }
std::string F(const RoomLookupResult& m) {
  return O()
      .f("req", J(m.req))
      .f("status", J(m.status))
      .f("flags", J(m.flags))
      .f("pub_slots", J(m.pub_slots))
      .f("priv_slots", J(m.priv_slots))
      .f("filled_pub", J(m.filled_pub))
      .f("filled_priv", J(m.filled_priv))
      .f("effective_cap", J(m.effective_cap))
      .f("room", m.room ? F(*m.room) : "null")
      .done();
}
std::string F(const FriendPresencePush& m) { return O().f("entry", F(m.entry)).done(); }
std::string F(const FriendEventPush& m) {
  return O().f("event", J(m.event)).f("number", J(m.number)).f("name", J(m.name)).done();
}
std::string F(const FriendInvitePush& m) { return O().f("invite", F(m.invite)).done(); }
std::string F(const ConnTypeSet& m) { return O().f("conn_type", J(m.conn_type)).done(); }
std::string F(const RoomProbeReq& m) { return O().f("sid", J(m.sid)).done(); }
std::string F(const RoomProbeGrant& m) {
  return O()
      .f("req", J(m.req))
      .f("status", J(m.status))
      .f("max_ping_ms", J(m.max_ping_ms))
      .f("host_number", J(m.host_number))
      .f("host_ip", J(m.host_ip))
      .f("host_port", J(m.host_port))
      .f("probe_token", J(m.probe_token))
      .done();
}
std::string F(const RoomJoinPing& m) {
  return O()
      .f("sid", J(m.sid))
      .f("probe_token", J(m.probe_token))
      .f("measured_rtt_ms", J(m.measured_rtt_ms))
      .f("path", J(m.path))
      .done();
}
std::string F(const RoomRejoin& m) { return O().f("sid", J(m.sid)).f("token", J(m.token)).done(); }
std::string F(const MatchStartEx& m) {
  auto u64s = [](const std::vector<uint64_t>& v) { return List(v, [](uint64_t x) { return J(x); }); };
  return O()
      .f("sid", J(m.sid))
      .f("match_seq", J(m.match_seq))
      .f("track", J(m.track))
      .f("mode", J(m.mode))
      .f("rounds", J(m.rounds))
      .f("team_a", u64s(m.team_a))
      .f("team_b", u64s(m.team_b))
      .f("flags", J(m.flags))
      .done();
}
std::string F(const Hello0& m) { return O().f("number", J(m.number)).done(); }
std::string F(const Cookie& m) { return O().f("cookie", J(m.cookie)).done(); }
std::string F(const Hello1& m) {
  return O().f("number", J(m.number)).f("cookie", J(m.cookie)).f("counter", J(m.counter)).f("mac", J(m.mac)).done();
}
std::string F(const HelloOk& m) {
  return O().f("counter", J(m.counter)).f("ip", J(m.ip)).f("port", J(m.port)).done();
}
std::string F(const UdpPing& m) {
  return O().f("number", J(m.number)).f("t_ms", J(m.t_ms)).f("mac", J(m.mac)).done();
}
std::string F(const UdpPong& m) { return O().f("t_ms", J(m.t_ms)).done(); }
template <class R>
std::string FRelay(const R& m) {
  return O()
      .f("token", J(m.token))
      .f("from", J(m.from))
      .f("to", J(m.to))
      .f("chan", J(m.chan))
      .f("payload", J(m.payload))
      .done();
}
std::string F(const Relay& m) { return FRelay(m); }
std::string F(const Direct& m) { return FRelay(m); }
std::string F(const PreProbe& m) {
  return O()
      .f("probe_token", J(m.probe_token))
      .f("from", J(m.from))
      .f("to", J(m.to))
      .f("id", J(m.id))
      .f("t_ms", J(m.t_ms))
      .f("peer_ip", J(m.peer_ip))
      .f("peer_port", J(m.peer_port))
      .done();
}
std::string F(const PrePong& m) {
  return O()
      .f("probe_token", J(m.probe_token))
      .f("from", J(m.from))
      .f("to", J(m.to))
      .f("id", J(m.id))
      .f("t_ms", J(m.t_ms))
      .done();
}

// One codec entry: decode bytes to (fields JSON, re-encoded bytes); false when the decoder refused.
struct Codec {
  bool tcp;
  int type;
  std::function<bool(Span, std::string*, Bytes*)> run;
  bool rest_is_payload;  // RELAY / DIRECT: a prefix of 31 bytes or more is itself a valid datagram
};
template <class T>
Codec Make(bool tcp, int type, std::optional<T> (*dec)(Span), bool rest = false) {
  return Codec{tcp, type,
               [dec](Span b, std::string* fields, Bytes* again) {
                 std::optional<T> m = dec(b);
                 if (!m) return false;
                 if (fields) *fields = F(*m);
                 if (again) *again = Encode(*m);
                 return true;
               },
               rest};
}

std::vector<Codec> Codecs() {
  return {
      Make<Hello>(true, kTypeHello, DecodeHello),
      Make<Challenge>(true, kTypeChallenge, DecodeChallenge),
      Make<Refuse>(true, kTypeRefuse, DecodeRefuse),
      Make<Signin>(true, kTypeSignin, DecodeSignin),
      Make<Welcome>(true, kTypeWelcome, DecodeWelcome),
      Make<Ack>(true, kTypeAck, DecodeAck),
      Make<RoomCreate>(true, kTypeRoomCreate, DecodeRoomCreate),
      Make<RoomCreated>(true, kTypeRoomCreated, DecodeRoomCreated),
      Make<RoomSearch>(true, kTypeRoomSearch, DecodeRoomSearch),
      Make<RoomList>(true, kTypeRoomList, DecodeRoomList),
      Make<RoomJoin>(true, kTypeRoomJoin, DecodeRoomJoin),
      Make<RoomJoined>(true, kTypeRoomJoined, DecodeRoomJoined),
      Make<RoomLeave>(true, kTypeRoomLeave, DecodeRoomLeave),
      Make<RoomDelete>(true, kTypeRoomDelete, DecodeRoomDelete),
      Make<RoomStart>(true, kTypeRoomStart, DecodeRoomStart),
      Make<RoomEnd>(true, kTypeRoomEnd, DecodeRoomEnd),
      Make<RoomHeartbeat>(true, kTypeRoomHeartbeat, DecodeRoomHeartbeat),
      Make<CatalogSet>(true, kTypeCatalogSet, DecodeCatalogSet),
      Make<RoomClaim>(true, kTypeRoomClaim, DecodeRoomClaim),
      Make<StatsWrite>(true, kTypeStatsWrite, DecodeStatsWrite),
      Make<StatsRead>(true, kTypeStatsRead, DecodeStatsRead),
      Make<Stats>(true, kTypeStats, DecodeStats),
      Make<BoardRead>(true, kTypeBoardRead, DecodeBoardRead),
      Make<Board>(true, kTypeBoard, DecodeBoard),
      Make<RttReport>(true, kTypeRttReport, DecodeRttReport),
      Make<Ping>(true, kTypePing, DecodePing),
      Make<Pong>(true, kTypePong, DecodePong),
      Make<Members>(true, kTypeMembers, DecodeMembers),
      Make<RoomGone>(true, kTypeRoomGone, DecodeRoomGone),
      Make<Replaced>(true, kTypeReplaced, DecodeReplaced),
      Make<MemberCatalog>(true, kTypeMemberCatalog, DecodeMemberCatalog),
      Make<PromoList>(true, kTypePromoList, DecodePromoList),
      Make<Promos>(true, kTypePromos, DecodePromos),
      Make<PromoClaim>(true, kTypePromoClaim, DecodePromoClaim),
      Make<PromoPresentClaim>(true, kTypePromoPresentClaim, DecodePromoPresentClaim),
      Make<MatchStart>(true, kTypeMatchStart, DecodeMatchStart),
      Make<MatchResult>(true, kTypeMatchResult, DecodeMatchResult),
      Make<MatchSettled>(true, kTypeMatchSettled, DecodeMatchSettled),
      Make<RoomBonusClaim>(true, kTypeRoomBonusClaim, DecodeRoomBonusClaim),
      Make<EconomyGet>(true, kTypeEconomyGet, DecodeEconomyGet),
      Make<EconomyState>(true, kTypeEconomyState, DecodeEconomyState),
      Make<EconomyMigrate>(true, kTypeEconomyMigrate, DecodeEconomyMigrate),
      Make<EconomyBuy>(true, kTypeEconomyBuy, DecodeEconomyBuy),
      Make<EconomyMilestone>(true, kTypeEconomyMilestone, DecodeEconomyMilestone),
      Make<EconomyEquip>(true, kTypeEconomyEquip, DecodeEconomyEquip),
      Make<FriendsSync>(true, kTypeFriendsSync, DecodeFriendsSync),
      Make<FriendsState>(true, kTypeFriendsState, DecodeFriendsState),
      Make<FriendSearch>(true, kTypeFriendSearch, DecodeFriendSearch),
      Make<FriendSearchResult>(true, kTypeFriendSearchResult, DecodeFriendSearchResult),
      Make<FriendAction>(true, kTypeFriendAction, DecodeFriendAction),
      Make<FriendActionResult>(true, kTypeFriendActionResult, DecodeFriendActionResult),
      Make<PresenceSet>(true, kTypePresenceSet, DecodePresenceSet),
      Make<FriendInvite>(true, kTypeFriendInvite, DecodeFriendInvite),
      Make<FriendInviteResult>(true, kTypeFriendInviteResult, DecodeFriendInviteResult),
      Make<RoomLookup>(true, kTypeRoomLookup, DecodeRoomLookup),
      Make<RoomLookupResult>(true, kTypeRoomLookupResult, DecodeRoomLookupResult),
      Make<FriendPresencePush>(true, kTypeFriendPresencePush, DecodeFriendPresencePush),
      Make<FriendEventPush>(true, kTypeFriendEventPush, DecodeFriendEventPush),
      Make<FriendInvitePush>(true, kTypeFriendInvitePush, DecodeFriendInvitePush),
      Make<ConnTypeSet>(true, kTypeConnTypeSet, DecodeConnTypeSet),
      Make<RoomProbeReq>(true, kTypeRoomProbeReq, DecodeRoomProbeReq),
      Make<RoomProbeGrant>(true, kTypeRoomProbeGrant, DecodeRoomProbeGrant),
      Make<RoomJoinPing>(true, kTypeRoomJoinPing, DecodeRoomJoinPing),
      Make<RoomRejoin>(true, kTypeRoomRejoin, DecodeRoomRejoin),
      Make<MatchStartEx>(true, kTypeMatchStartEx, DecodeMatchStartEx),
      Make<Hello0>(false, kKindHello0, DecodeHello0),
      Make<Cookie>(false, kKindCookie, DecodeCookie),
      Make<Hello1>(false, kKindHello1, DecodeHello1),
      Make<HelloOk>(false, kKindHelloOk, DecodeHelloOk),
      Make<UdpPing>(false, kKindPing, DecodeUdpPing),
      Make<UdpPong>(false, kKindPong, DecodeUdpPong),
      Make<Relay>(false, kKindRelay, DecodeRelay, true),
      Make<Direct>(false, kKindDirect, DecodeDirect, true),
      Make<PreProbe>(false, kKindPreProbe, DecodePreProbe),
      Make<PrePong>(false, kKindPrePong, DecodePrePong),
  };
}

// Decodes, re-encodes and decodes again: the second decode must give the first one's fields (a round trip through the
// codec's own writer, for fixtures built here rather than taken from the vector file).
template <class T>
bool RoundTrips(std::optional<T> (*dec)(Span), Span bytes) {
  std::optional<T> a = dec(bytes);
  if (!a) return false;
  Bytes again = Encode(*a);
  if (again.size() != bytes.size() || !std::equal(again.begin(), again.end(), bytes.begin())) return false;
  std::optional<T> b = dec(again);
  return b && F(*a) == F(*b);
}

template <class T>
bool EncodesAndBack(const T& m, std::optional<T> (*dec)(Span)) {
  Bytes b = Encode(m);
  if (b.empty()) return false;
  std::optional<T> d = dec(b);
  return d && F(*d) == F(m);
}

std::vector<Prop> NProps(size_t n) {
  std::vector<Prop> v(n);
  for (size_t i = 0; i < n; ++i) {
    v[i].prop_id = static_cast<uint16_t>(i + 1);
    v[i].op = 1;
    v[i].type = 2;
    v[i].raw.fill(0x5A);
  }
  return v;
}

// ---- sections ----

void VectorRows() {
  std::vector<Codec> codecs = Codecs();
  std::vector<int> seen_tcp(256, 0), seen_udp(256, 0);
  int rows = 0;
  for (const MessageVector& v : kMessageVectors) {
    ++rows;
    const bool tcp = std::strcmp(v.side, "tcp") == 0;
    const Codec* c = nullptr;
    for (const Codec& x : codecs)
      if (x.tcp == tcp && x.type == v.type) c = &x;
    CHECK_MSG(c != nullptr, v.name);
    if (!c) continue;
    (tcp ? seen_tcp : seen_udp)[v.type]++;
    const Bytes bytes = Hex(v.hex);
    std::string fields;
    Bytes again;
    const bool ok = c->run(bytes, &fields, &again);
    CHECK_MSG(ok, v.name);
    CHECK_MSG(ok && fields == v.fields, v.name);
    if (ok && fields != v.fields) std::printf("  decoded %s\n  vector  %s\n", fields.c_str(), v.fields);
    CHECK_MSG(ok && again == bytes, v.name);
    // one trailing byte: refused; RELAY / DIRECT have no trailing bytes (the payload is the rest of the datagram), so
    // there the byte is one more payload byte and comes back out of the encoder
    Bytes longer = bytes;
    longer.push_back(0);
    if (c->rest_is_payload) {
      Bytes again_longer;
      CHECK_MSG(c->run(longer, nullptr, &again_longer) && again_longer == longer, v.name);
    } else {
      CHECK_MSG(!c->run(longer, nullptr, nullptr), v.name);
    }
    // every proper prefix (a short read) is refused; RELAY / DIRECT: those shorter than their 31-byte header
    bool all_short_refused = true;
    const size_t limit = c->rest_is_payload ? std::min(bytes.size(), kRelayHeader) : bytes.size();
    for (size_t n = 0; n < limit; ++n)
      if (c->run(Span(bytes.data(), n), nullptr, nullptr)) all_short_refused = false;
    CHECK_MSG(all_short_refused, v.name);
  }
  CHECK(rows == 79);  // 80 entries in the file, the handshake entry is a frame row
  // every WIRE.md row has at least one vector
  for (const Codec& c : codecs) CHECK((c.tcp ? seen_tcp : seen_udp)[c.type] >= 1);
  CHECK(codecs.size() == 75);  // 65 W1 types + 10 W2 kinds
  CHECK(kProto == 3);
  CHECK(kMaxCatalog == 32768);
  CHECK(kMaxEconomyBlob == 16384);
  CHECK(kTypeCatalogSet == 21);
  CHECK(kTypeRoomClaim == 22);
  CHECK(kTypeMemberCatalog == 53);
  CHECK(kTypePromoList == 60);
  CHECK(kTypePromos == 61);
  CHECK(kTypePromoClaim == 62);
  CHECK(kTypePromoPresentClaim == 63);
  CHECK(kTypeMatchStart == 70);
  CHECK(kTypeMatchResult == 71);
  CHECK(kTypeMatchSettled == 72);
  CHECK(kTypeRoomBonusClaim == 73);
  CHECK(kTypeEconomyGet == 74);
  CHECK(kTypeEconomyState == 75);
  CHECK(kTypeEconomyMigrate == 76);
  CHECK(kTypeEconomyBuy == 77);
  CHECK(kTypeEconomyMilestone == 78);
  CHECK(kTypeEconomyEquip == 79);
  CHECK(kMatchOutcomeTeamAWin == 1u);
  CHECK(kMatchOutcomeTeamBWin == 2u);
  CHECK(kMatchOutcomeDraw == 3u);
  CHECK(kMatchOutcomeForfeitByOther == 4u);
  CHECK(kMatchOutcomeForfeitBySelf == 5u);
  CHECK(kMatchStatusSettled == 0u);
  CHECK(kMatchStatusConflict == 1u);
  CHECK(kMatchStatusTimeout == 2u);
  CHECK(kMatchStatusForfeit == 3u);
  CHECK(kEconomyFlagMigrated == 1u);
  CHECK(kEconomyFlagMigrationEligible == 2u);
  CHECK(kEconomyFlagForceClearNewBadges == 4u);
  CHECK(kPromoFlagPopupPending == 1u);
  CHECK(kPromoFlagLobbyPending == 2u);
  CHECK(kPromoFlagLobbyFallbackPick == 4u);
  CHECK(kPromoFlagPresentPending == 8u);
  CHECK(kMatchStartFlagUnrankedAlpha == 1u);
  CHECK(kMatchStartFlagsMask == 0x01u);
  CHECK(kPromoStagePopup == 1u);
  CHECK(kPromoStageLobby == 2u);
  CHECK(kMaxPromos == 8);
  CHECK(kMaxPromoIdLen == 32);
  CHECK(kMaxPromoTextLen == 512);
  CHECK(kMinZackCashPct == 100);
  CHECK(kMaxZackCashPct == 1000);
  CHECK(kMaxLobbyId == 10);
  CHECK(kTypeFriendsSync == 80);
  CHECK(kTypeFriendsState == 81);
  CHECK(kTypeFriendSearch == 82);
  CHECK(kTypeFriendSearchResult == 83);
  CHECK(kTypeFriendAction == 84);
  CHECK(kTypeFriendActionResult == 85);
  CHECK(kTypePresenceSet == 86);
  CHECK(kTypeFriendInvite == 87);
  CHECK(kTypeFriendInviteResult == 88);
  CHECK(kTypeRoomLookup == 89);
  CHECK(kTypeRoomLookupResult == 90);
  CHECK(kTypeFriendPresencePush == 91);
  CHECK(kTypeFriendEventPush == 92);
  CHECK(kTypeFriendInvitePush == 93);
  CHECK(kMaxFriends == 100);
  CHECK(kMaxFriendReqs == 50);
  CHECK(kMaxFriendInvites == 32);
  CHECK(kMaxFriendSearch == 20);
  CHECK(kFriendFlagOnline == 1u);
  CHECK(kFriendFlagInRoom == 2u);
  CHECK(kFriendFlagInMatch == 4u);
  CHECK(kFriendFlagSameBuild == 8u);
  CHECK(kFriendFlagInviteOnly == 16u);
  CHECK(kFriendFlagHasInvite == 32u);
  CHECK(kFriendRelationNone == 0u);
  CHECK(kFriendRelationFriend == 1u);
  CHECK(kFriendRelationOutgoing == 2u);
  CHECK(kFriendRelationIncoming == 3u);
  CHECK(kFriendActionReqByName == 1u);
  CHECK(kFriendActionReqByNum == 2u);
  CHECK(kFriendActionAccept == 3u);
  CHECK(kFriendActionDecline == 4u);
  CHECK(kFriendActionCancel == 5u);
  CHECK(kFriendActionRemove == 6u);
  CHECK(kFriendActionAcceptAll == 7u);
  CHECK(kFriendActionDeclineAll == 8u);
  CHECK(kFriendActionStatusOk == 0u);
  CHECK(kFriendActionStatusAutoAccepted == 1u);
  CHECK(kFriendActionStatusNotFound == 2u);
  CHECK(kFriendActionStatusSelf == 3u);
  CHECK(kFriendActionStatusAlreadyFriend == 4u);
  CHECK(kFriendActionStatusAlreadyRequested == 5u);
  CHECK(kFriendActionStatusListFull == 6u);
  CHECK(kFriendActionStatusTargetFull == 7u);
  CHECK(kFriendActionStatusTooManyPending == 8u);
  CHECK(kFriendActionStatusGone == 9u);
  CHECK(kFriendActionStatusInvalid == 10u);
  CHECK(kPrivacyAppearOffline == 1u);
  CHECK(kPrivacyInviteOnlyRooms == 2u);
  CHECK(kPrivacyPersistOptions == 4u);
  CHECK(kFriendInviteStatusOk == 0u);
  CHECK(kFriendInviteStatusNotInRoom == 1u);
  CHECK(kFriendInviteStatusRoomFull == 2u);
  CHECK(kFriendInviteStatusNotFriend == 3u);
  CHECK(kFriendInviteStatusOffline == 4u);
  CHECK(kFriendInviteStatusAlreadyInRoom == 5u);
  CHECK(kFriendInviteStatusCooldown == 6u);
  CHECK(kRoomLookupStatusOk == 0u);
  CHECK(kRoomLookupStatusNoRoom == 1u);
  CHECK(kRoomLookupStatusFull == 2u);
  CHECK(kRoomLookupStatusInviteOnly == 3u);
  CHECK(kRoomLookupStatusWrongBuild == 4u);
  CHECK(kLookupFlagHasRoom == 1u);
  CHECK(kLookupFlagHasInvite == 2u);
  CHECK(kLookupFlagInviteOnly == 4u);
  CHECK(kFriendEventReqReceived == 1u);
  CHECK(kFriendEventReqAccepted == 2u);
  CHECK(kFriendEventReqDeclined == 3u);
  CHECK(kFriendEventReqCancelled == 4u);
  CHECK(kFriendEventFriendRemoved == 5u);
  CHECK(kMemberFlagHost == 1u);
  CHECK(kMemberFlagConnMask == 0x06u);
  CHECK(kMemberFlagConnShift == 1u);
  CHECK(kConnUnknown == 0u);
  CHECK(kConnWired == 1u);
  CHECK(kConnWifi == 2u);
  CHECK(kStatusPingTooHigh == 11u);
  CHECK(kStatusProbeRequired == 12u);
  CHECK(kTypeConnTypeSet == 94);
  CHECK(kTypeRoomProbeReq == 96);
  CHECK(kTypeRoomProbeGrant == 97);
  CHECK(kTypeRoomJoinPing == 98);
  CHECK(kTypeRoomRejoin == 99);
  CHECK(kTypeMatchStartEx == 100);
  CHECK(kKindPreProbe == 9);
  CHECK(kKindPrePong == 10);
}

void FrameRows() {
  int rows = 0;
  for (const FrameVector& v : kFrameVectors) {
    ++rows;
    const Bytes key = Hex(v.key), body = Hex(v.body), frame = Hex(v.frame);
    CHECK_MSG(Frame(key, static_cast<uint8_t>(v.dir), static_cast<uint8_t>(v.type), v.seq, body) == frame, v.name);
    FrameError err = FrameError::kSeq;
    std::optional<FrameView> fv = Unframe(key, static_cast<uint8_t>(v.dir), v.seq, frame, &err);
    CHECK_MSG(fv.has_value() && err == FrameError::kNone, v.name);
    CHECK_MSG(fv && fv->type == v.type && fv->seq == v.seq, v.name);
    CHECK_MSG(fv && Bytes(fv->body.begin(), fv->body.end()) == body, v.name);
  }
  CHECK(rows == 2);
}

void Frames() {
  const Bytes key = Hex(kFrameVectors[0].key);  // the handshake's K
  const Bytes body = Hex("0102030405");
  const Bytes good = Frame(key, kDirClient, kTypeAck, 7, body);
  CHECK(good.size() == 4 + 21 + body.size());
  FrameError err = FrameError::kNone;
  CHECK(Unframe(key, kDirClient, 7, good, &err).has_value() && err == FrameError::kNone);

  if (good.size() == 4 + 21 + body.size()) {  // a flipped mac bit, and a flipped body bit (no index past a short frame)
    Bytes b = good;
    b.back() ^= 0x01;
    CHECK(!Unframe(key, kDirClient, 7, b, &err) && err == FrameError::kMac);
    Bytes c = good;
    c[9] ^= 0x80;
    CHECK(!Unframe(key, kDirClient, 7, c, &err) && err == FrameError::kMac);
  }
  // seq one too high, seq repeated (the receiver wants 8 next and gets 7 again)
  CHECK(!Unframe(key, kDirClient, 6, good, &err) && err == FrameError::kSeq);
  CHECK(!Unframe(key, kDirClient, 8, good, &err) && err == FrameError::kSeq);
  // the other direction's mac, another key, the zero mac in place of a keyed one
  CHECK(!Unframe(key, kDirServer, 7, good, &err) && err == FrameError::kMac);
  {
    Bytes other = key;
    other[0] ^= 1;
    CHECK(!Unframe(other, kDirClient, 7, good, &err) && err == FrameError::kMac);
  }
  CHECK(!Unframe({}, kDirClient, 7, good, &err) && err == FrameError::kMac);
  {  // len 65536 and len 4 (with the bytes they promise), len 20 (one below the overhead)
    W w;
    w.u32(65536).u8(kTypePing).u32(1).fill(65536 - 5, 0);
    CHECK(!Unframe({}, kDirClient, 1, w.b, &err) && err == FrameError::kLen);
    W w4;
    w4.u32(4).u8(kTypePing).u32(1).b.resize(8);
    CHECK(!Unframe({}, kDirClient, 1, w4.b, &err) && err == FrameError::kLen);
    W w20;
    w20.u32(20).u8(kTypePing).u32(1).fill(15, 0);
    CHECK(!Unframe({}, kDirClient, 1, w20.b, &err) && err == FrameError::kLen);
  }
  if (good.size() == 4 + 21 + body.size()) {  // len that disagrees with the bytes given: one more, one less; under 4
    Bytes more = good;
    more.push_back(0);
    CHECK(!Unframe(key, kDirClient, 7, more, &err) && err == FrameError::kLen);
    Bytes less(good.begin(), good.end() - 1);
    CHECK(!Unframe(key, kDirClient, 7, less, &err) && err == FrameError::kLen);
    CHECK(!Unframe(key, kDirClient, 7, Span(good.data(), 3), &err) && err == FrameError::kShort);
    CHECK(!Unframe(key, kDirClient, 7, Span(), &err) && err == FrameError::kShort);
  }
  {  // the largest frame (len 65535) is made and read; one body byte more is not made
    Bytes big(kMaxFrameBody, 0x33);
    Bytes f = Frame(key, kDirServer, kTypeStats, 3, big);
    CHECK(f.size() == 4 + 65535);
    std::optional<FrameView> fv = Unframe(key, kDirServer, 3, f, &err);
    CHECK(fv && fv->body.size() == kMaxFrameBody && err == FrameError::kNone);
    Bytes over(kMaxFrameBody + 1, 0x33);
    CHECK(Frame(key, kDirServer, kTypeStats, 3, over).empty());
  }
  {  // empty key = 16 zero mac bytes; REFUSE (type 3) is not special: with a key it carries a real mac
    Bytes z = Frame({}, kDirServer, kTypeRefuse, 2, body);
    Bytes k = Frame(key, kDirServer, kTypeRefuse, 2, body);
    const bool sizes = z.size() == 4 + 21 + body.size() && k.size() == z.size();
    CHECK(sizes);
    bool zero = sizes;
    for (size_t i = 16; sizes && i > 0; --i) zero = zero && z[z.size() - i] == 0;
    CHECK(zero);
    CHECK(Unframe({}, kDirServer, 2, z, &err).has_value() && err == FrameError::kNone);
    CHECK(sizes && k != z && Bytes(k.begin(), k.end() - 16) == Bytes(z.begin(), z.end() - 16));
    CHECK(!Unframe(key, kDirServer, 2, z, &err) && err == FrameError::kMac);
    CHECK(!Unframe({}, kDirServer, 2, k, &err) && err == FrameError::kMac);
  }
  // a null error pointer is allowed
  CHECK(Unframe(key, kDirClient, 7, good, nullptr).has_value());
  CHECK(!Unframe(key, kDirClient, 8, good, nullptr).has_value());
}

// Decode-side bounds, each at its last accepted value and its first refused one (Task 2 Step 1's list and R6).
void DecodeBounds() {
  const std::array<uint8_t, 32> eph{};
  const auto hello = [&](size_t n) { return W().u32(kMagicTcp).u16(1).str(std::string(n, 'b')).raw(eph).fill(16, 1).b; };
  CHECK(RoundTrips(DecodeHello, hello(32)));
  CHECK(!DecodeHello(hello(33)));
  {  // HELLO's magic
    Bytes b = hello(4);
    b[0] ^= 1;
    CHECK(!DecodeHello(b));
  }
  const auto refuse = [&](size_t n) { return W().u8(2).str(std::string(n, 't')).b; };
  CHECK(RoundTrips(DecodeRefuse, refuse(120)));
  CHECK(!DecodeRefuse(refuse(121)));
  {  // any text byte decodes, unchanged (0x07, 0x7F, a high byte)
    Bytes b = W().u8(2).u8(5).u8('a').u8(0x07).u8(0x7F).u8(0xC3).u8('z').b;
    std::optional<Refuse> r = DecodeRefuse(b);
    CHECK(r && r->code == 2 && r->text == std::string("a\x07\x7F\xC3z", 5));
  }
  const auto signin = [&](size_t n, uint8_t has_fp) {
    return W().fill(32, 3).str(std::string(n, 'N')).u8(has_fp).fill(32, 4).fill(64, 5).b;
  };
  CHECK(RoundTrips(DecodeSignin, signin(15, 0)));
  CHECK(!DecodeSignin(signin(16, 0)));
  CHECK(RoundTrips(DecodeSignin, signin(1, 200)));  // has_fp: any value decodes (R6)

  // n_props 64 / 65 in a VIEW (STATS) and in a BOARDPAGE row (BOARD)
  const auto stats = [&](size_t props) { return W().u32(9).u8(1).u32(77).props(props).b; };
  CHECK(RoundTrips(DecodeStats, stats(64)));
  CHECK(!DecodeStats(stats(65)));
  const auto board_row = [&](size_t props, size_t name) {
    return W().u32(9).u32(5).u16(6).u32(100).u8(1).u32(1).u64(2).str(std::string(name, 'R')).props(props).b;
  };
  CHECK(RoundTrips(DecodeBoard, board_row(64, 15)));
  CHECK(!DecodeBoard(board_row(65, 15)));
  CHECK(!DecodeBoard(board_row(1, 16)));  // a BOARDPAGE row's name of 16 bytes
  // BOARDPAGE rows 10 / 11
  const auto board_rows = [&](size_t rows) {
    W w;
    w.u32(9).u32(5).u16(6).u32(100).u8(static_cast<uint32_t>(rows));
    for (size_t i = 0; i < rows; ++i) w.u32(static_cast<uint32_t>(i + 1)).u64(i + 10).str("Row").props(1);
    return w.b;
  };
  CHECK(RoundTrips(DecodeBoard, board_rows(10)));
  CHECK(!DecodeBoard(board_rows(11)));
  CHECK(RoundTrips(DecodeBoard, board_rows(0)));
  // op and type: any value decodes (R6)
  CHECK(RoundTrips(DecodeStats, W().u32(9).u8(1).u32(77).u8(1).u16(3).u8(200).u8(201).fill(8, 1).b));

  // u8-width counts: 255 decodes (n_views in STATS, STATS_WRITE, WELCOME; STATS_READ n; n_boards)
  {
    W s;
    s.u32(9).u8(255);
    for (int i = 0; i < 255; ++i) s.u32(static_cast<uint32_t>(i)).u8(0);
    CHECK(RoundTrips(DecodeStats, s.b));
    W sw;
    sw.fill(16, 7).u64(99).u8(255);
    for (int i = 0; i < 255; ++i) sw.u32(static_cast<uint32_t>(i)).u8(0);
    CHECK(RoundTrips(DecodeStatsWrite, sw.b));
    W sr;
    sr.u64(99).u8(255);
    for (int i = 0; i < 255; ++i) sr.u32(static_cast<uint32_t>(i * 3));
    CHECK(RoundTrips(DecodeStatsRead, sr.b));
    W wl;
    wl.u32(1).u64(2).fill(16, 3).u16(7400).u8(20).u8(255);
    for (int i = 0; i < 255; ++i) wl.u32(static_cast<uint32_t>(i)).u8(0);
    wl.u8(255);
    for (int i = 0; i < 255; ++i) wl.u32(static_cast<uint32_t>(i)).u16(1).u32(0).u8(0);
    std::optional<Welcome> w = DecodeWelcome(wl.b);
    CHECK(w && w->views.size() == 255 && w->boards.size() == 255);
    CHECK(RoundTrips(DecodeWelcome, wl.b));
  }

  // ROOM_SEARCH max 1..25
  CHECK(RoundTrips(DecodeRoomSearch, W().u8(1).b));
  CHECK(RoundTrips(DecodeRoomSearch, W().u8(25).b));
  CHECK(!DecodeRoomSearch(W().u8(26).b));
  CHECK(!DecodeRoomSearch(W().u8(0).b));
  // BOARD_READ rows 1..10, mode any value
  const auto board_read = [&](uint8_t mode, uint8_t rows) {
    return W().u32(1).u16(2).u8(mode).u32(3).u64(4).u8(rows).b;
  };
  CHECK(RoundTrips(DecodeBoardRead, board_read(200, 10)));
  CHECK(RoundTrips(DecodeBoardRead, board_read(0, 1)));
  CHECK(!DecodeBoardRead(board_read(0, 11)));
  CHECK(!DecodeBoardRead(board_read(0, 0)));

  // ROOM_CREATE: record 8192 / 8193, qos 4096 / 4097, has_token rule (R9 M3)
  const auto create = [&](uint8_t has_token, uint8_t token_byte, size_t record, size_t qos) {
    return W().fill(8, 1).u8(2).u8(3).u8(has_token).fill(16, token_byte).blob(record, 0x61).blob(qos, 0x62).b;
  };
  CHECK(RoundTrips(DecodeRoomCreate, create(1, 9, 8192, 4096)));
  CHECK(!DecodeRoomCreate(create(1, 9, 8193, 4096)));
  CHECK(!DecodeRoomCreate(create(1, 9, 8192, 4097)));
  CHECK(RoundTrips(DecodeRoomCreate, create(0, 0, 0, 0)));
  CHECK(!DecodeRoomCreate(create(2, 9, 1, 1)));
  CHECK(!DecodeRoomCreate(create(0, 9, 1, 1)));
  {
    Bytes b = create(0, 0, 1, 1);
    b[8 + 3 + 15] = 1;  // the token's last byte only
    CHECK(!DecodeRoomCreate(b));
  }

  // ROOM_LIST: count 26 and 255 decode (the game cuts to 25 later), entry record / qos bounds, verdict any value
  const auto list = [&](size_t count, size_t record, size_t qos) {
    W w;
    w.u32(5).u8(static_cast<uint32_t>(count));
    for (size_t i = 0; i < count; ++i)
      w.fill(8, static_cast<uint8_t>(i)).u32(static_cast<uint32_t>(i + 100)).u8(1).u8(2).u16(30).u8(7).blob(record, 1).blob(qos, 2);
    return w.b;
  };
  {
    std::optional<RoomList> l = DecodeRoomList(list(26, 3, 2));
    CHECK(l && l->rooms.size() == 26);
    CHECK(RoundTrips(DecodeRoomList, list(26, 3, 2)));
    CHECK(RoundTrips(DecodeRoomList, list(255, 0, 0)));
    CHECK(RoundTrips(DecodeRoomList, list(0, 0, 0)));
    CHECK(RoundTrips(DecodeRoomList, list(1, 8192, 4096)));
    CHECK(!DecodeRoomList(list(1, 8193, 0)));
    CHECK(!DecodeRoomList(list(1, 0, 4097)));
  }
  // ROOM_HEARTBEAT qos 4096 / 4097
  CHECK(RoundTrips(DecodeRoomHeartbeat, W().fill(8, 1).u8(2).blob(4096, 3).b));
  CHECK(!DecodeRoomHeartbeat(W().fill(8, 1).u8(2).blob(4097, 3).b));

  // CATALOG_SET: 0 bytes, non-empty, exact kMaxCatalog (32768), kMaxCatalog + 1 (32769) refused,
  // truncated length/body, trailing byte.
  CHECK(RoundTrips(DecodeCatalogSet, W().blob(0, 0).b));
  CHECK(RoundTrips(DecodeCatalogSet, W().blob(5, 0x42).b));
  CHECK(RoundTrips(DecodeCatalogSet, W().blob(kMaxCatalog, 0x5A).b));
  CHECK(!DecodeCatalogSet(W().blob(kMaxCatalog + 1, 0x5A).b));
  CHECK(!DecodeCatalogSet({}));
  CHECK(!DecodeCatalogSet(W().u8(0).b));
  CHECK(!DecodeCatalogSet(W().u16(4).fill(3, 0x11).b));
  CHECK(!DecodeCatalogSet(W().blob(2, 0x22).u8(0).b));

  // MEMBER_CATALOG: 0 bytes, non-empty, exact kMaxCatalog (32768), kMaxCatalog + 1 (32769) refused,
  // truncated sid/number/length/body, trailing byte.
  CHECK(RoundTrips(DecodeMemberCatalog, W().fill(8, 1).u32(77).blob(0, 0).b));
  CHECK(RoundTrips(DecodeMemberCatalog, W().fill(8, 2).u32(88).blob(6, 0x33).b));
  {
    const Bytes max_mc = W().fill(8, 3).u32(99).blob(kMaxCatalog, 0x6B).b;
    CHECK(max_mc.size() == 8 + 4 + 2 + kMaxCatalog && max_mc.size() <= kMaxFrameBody);
    CHECK(RoundTrips(DecodeMemberCatalog, max_mc));
  }
  CHECK(!DecodeMemberCatalog(W().fill(8, 3).u32(99).blob(kMaxCatalog + 1, 0x6B).b));
  {
    const Bytes good = W().fill(8, 4).u32(0x11223344).blob(4, 0xAB).b;
    for (size_t n = 0; n < good.size(); ++n) {
      CHECK(!DecodeMemberCatalog(Span(good.data(), n)));
    }
    Bytes trailing = good;
    trailing.push_back(0);
    CHECK(!DecodeMemberCatalog(trailing));
  }

  // MEMBERS count 1..16, names 15 / 16, verdict 7 decodes and is "sets differ"
  const auto members = [&](size_t count, uint8_t verdict, size_t name) {
    W w;
    w.fill(8, 1).fill(16, 2).u8(verdict).u8(static_cast<uint32_t>(count));
    for (size_t i = 0; i < count; ++i)
      w.u32(static_cast<uint32_t>(i + 1)).u64(i + 50).str(std::string(name, 'M')).u8(i == 0 ? 1 : 0).fill(4, 9).u16(4000);
    return w.b;
  };
  CHECK(RoundTrips(DecodeMembers, members(16, 1, 15)));
  CHECK(RoundTrips(DecodeMembers, members(1, 1, 0)));
  CHECK(!DecodeMembers(members(17, 1, 1)));
  CHECK(!DecodeMembers(members(0, 1, 1)));
  CHECK(!DecodeMembers(members(2, 1, 16)));
  {
    std::optional<Members> m7 = DecodeMembers(members(2, 7, 3));
    CHECK(m7 && m7->verdict == 7 && !m7->SameSet());
    std::optional<Members> m1 = DecodeMembers(members(2, 1, 3));
    CHECK(m1 && m1->SameSet());
    std::optional<Members> m2 = DecodeMembers(members(2, 2, 3));
    CHECK(m2 && !m2->SameSet());
  }
  // ROOM_GONE reason: any value
  CHECK(RoundTrips(DecodeRoomGone, W().fill(8, 1).u8(200).b));

  // PROMO_LIST: empty body accepted, any trailing byte refused.
  CHECK(RoundTrips(DecodePromoList, {}));
  CHECK(!DecodePromoList(W().u8(0).b));

  // PROMOS: zack_cash_pct [100, 1000], count [0, 8], id 1..32 [a-z0-9_-], flags bits 0..2,
  // lobby_id [0, 10], text fields 0..512 valid UTF-8, strict no trailing bytes / truncation.
  {
    const auto promos_item = [](W& w, std::string_view id, uint8_t flags, uint32_t cash, uint8_t lobby,
                                std::string_view popup, std::string_view grant, std::string_view pick) {
      w.str(id).u8(flags).u32(cash).u8(lobby).str16(popup).str16(grant).str16(pick);
    };
    const auto promos_one = [&](uint16_t pct, std::string_view id, uint8_t flags, uint32_t cash, uint8_t lobby,
                                std::string_view popup, std::string_view grant, std::string_view pick) {
      W w;
      w.u16(pct).u8(1);
      promos_item(w, id, flags, cash, lobby, popup, grant, pick);
      return w.b;
    };
    // Empty items, min/max zack_cash_pct
    CHECK(RoundTrips(DecodePromos, W().u16(100).u8(0).b));
    CHECK(RoundTrips(DecodePromos, W().u16(1000).u8(0).b));
    CHECK(!DecodePromos(W().u16(99).u8(0).b));
    CHECK(!DecodePromos(W().u16(1001).u8(0).b));
    CHECK(!DecodePromos(W().u16(0).u8(0).b));
    // Count 8 accepted, 9 refused
    {
      W w8;
      w8.u16(150).u8(8);
      for (int i = 0; i < 8; ++i)
        promos_item(w8, "promo_" + std::to_string(i), 0x07, 1000u + i, static_cast<uint8_t>(i), "p", "g", "k");
      CHECK(RoundTrips(DecodePromos, w8.b));
      W w9;
      w9.u16(150).u8(9);
      for (int i = 0; i < 9; ++i)
        promos_item(w9, "promo_" + std::to_string(i), 0x07, 1000u + i, 0, "p", "g", "k");
      CHECK(!DecodePromos(w9.b));
    }
    // Promo id: 1 and 32 bytes [a-z0-9_-] accepted; 0, 33, uppercase, space, slash, high byte refused
    CHECK(RoundTrips(DecodePromos, promos_one(100, "a", 0, 0, 0, "", "", "")));
    CHECK(RoundTrips(DecodePromos, promos_one(100, "a0_-" + std::string(28, 'z'), 7, 500, 10, "", "", "")));
    CHECK(!DecodePromos(promos_one(100, "", 0, 0, 0, "", "", "")));
    CHECK(!DecodePromos(promos_one(100, std::string(33, 'a'), 0, 0, 0, "", "", "")));
    CHECK(!DecodePromos(promos_one(100, "Holiday", 0, 0, 0, "", "", "")));
    CHECK(!DecodePromos(promos_one(100, "bad id", 0, 0, 0, "", "", "")));
    CHECK(!DecodePromos(promos_one(100, "bad/id", 0, 0, 0, "", "", "")));
    CHECK(!DecodePromos(promos_one(100, std::string("a\x80", 2), 0, 0, 0, "", "", "")));
    // Flags: 0..15 (bits 0..3) accepted; unknown bits 0x10, 0x80, 0xFF refused
    for (uint8_t fl = 0; fl <= 0x0F; ++fl) {
      CHECK(RoundTrips(DecodePromos, promos_one(100, "ok", fl, 0, 0, "", "", "")));
    }
    CHECK(!DecodePromos(promos_one(100, "ok", 0x10, 0, 0, "", "", "")));
    CHECK(!DecodePromos(promos_one(100, "ok", 0x80, 0, 0, "", "", "")));
    CHECK(!DecodePromos(promos_one(100, "ok", 0xFF, 0, 0, "", "", "")));
    // lobby_id: 0..10 accepted; 11 and 255 refused
    CHECK(RoundTrips(DecodePromos, promos_one(100, "ok", 0, 0, 0, "", "", "")));
    CHECK(RoundTrips(DecodePromos, promos_one(100, "ok", 0, 0, 10, "", "", "")));
    CHECK(!DecodePromos(promos_one(100, "ok", 0, 0, 11, "", "", "")));
    CHECK(!DecodePromos(promos_one(100, "ok", 0, 0, 255, "", "", "")));
    // Text bounds: 512 accepted, 513 refused for each of the 3 text fields
    const std::string t512(512, 'x');
    const std::string t513(513, 'x');
    CHECK(RoundTrips(DecodePromos, promos_one(100, "ok", 0, 0, 0, t512, t512, t512)));
    CHECK(!DecodePromos(promos_one(100, "ok", 0, 0, 0, t513, "", "")));
    CHECK(!DecodePromos(promos_one(100, "ok", 0, 0, 0, "", t513, "")));
    CHECK(!DecodePromos(promos_one(100, "ok", 0, 0, 0, "", "", t513)));
    // Valid multi-byte UTF-8 (2-byte, 3-byte em-dash, 4-byte emoji) accepted
    const std::string utf8_ok = "caf\xC3\xA9 \xE2\x80\x94 \xF0\x9F\x8E\x89";
    CHECK(RoundTrips(DecodePromos, promos_one(200, "utf8-ok", 3, 999, 5, utf8_ok, utf8_ok, utf8_ok)));
    // Invalid UTF-8 sequences refused in each text field
    const std::vector<std::string> bad_utf8 = {
        std::string("\x80", 1),                  // lone continuation
        std::string("\xC2", 1),                  // truncated 2-byte
        std::string("\xC0\xAF", 2),              // overlong 2-byte
        std::string("\xE0\x80\xAF", 3),          // overlong 3-byte
        std::string("\xED\xA0\x80", 3),          // UTF-16 surrogate U+D800
        std::string("\xF4\x90\x80\x80", 4),      // > U+10FFFF
        std::string("\xFF", 1),                  // invalid lead byte
    };
    for (const std::string& bad : bad_utf8) {
      CHECK(!DecodePromos(promos_one(100, "ok", 0, 0, 0, bad, "", "")));
      CHECK(!DecodePromos(promos_one(100, "ok", 0, 0, 0, "", bad, "")));
      CHECK(!DecodePromos(promos_one(100, "ok", 0, 0, 0, "", "", bad)));
    }
    // Truncation and trailing byte
    const Bytes good_promos = promos_one(150, "winter_2026", 5, 25000, 3, "hi", "grant", "pick");
    for (size_t n = 0; n < good_promos.size(); ++n) {
      CHECK(!DecodePromos(Span(good_promos.data(), n)));
    }
    Bytes trailing = good_promos;
    trailing.push_back(0);
    CHECK(!DecodePromos(trailing));
  }

  // PROMO_CLAIM: id 1..32 [a-z0-9_-], stage in {1, 2}, lobby_id in 0..10, strict no trailing bytes / truncation.
  {
    CHECK(RoundTrips(DecodePromoClaim, W().str("a").u8(kPromoStagePopup).u8(0).b));
    CHECK(RoundTrips(DecodePromoClaim, W().str(std::string(32, 'z')).u8(kPromoStageLobby).u8(kMaxLobbyId).b));
    CHECK(!DecodePromoClaim(W().str("").u8(1).u8(0).b));
    CHECK(!DecodePromoClaim(W().str(std::string(33, 'a')).u8(1).u8(0).b));
    CHECK(!DecodePromoClaim(W().str("Bad").u8(1).u8(0).b));
    CHECK(!DecodePromoClaim(W().str("bad id").u8(1).u8(0).b));
    CHECK(!DecodePromoClaim(W().str("ok").u8(0).u8(0).b));
    CHECK(!DecodePromoClaim(W().str("ok").u8(3).u8(0).b));
    CHECK(!DecodePromoClaim(W().str("ok").u8(255).u8(0).b));
    CHECK(!DecodePromoClaim(W().str("ok").u8(2).u8(11).b));
    CHECK(!DecodePromoClaim(W().str("ok").u8(2).u8(255).b));
    const Bytes good_claim = W().str("holiday-2026").u8(2).u8(7).b;
    for (size_t n = 0; n < good_claim.size(); ++n) {
      CHECK(!DecodePromoClaim(Span(good_claim.data(), n)));
    }
    Bytes trailing = good_claim;
    trailing.push_back(0);
    CHECK(!DecodePromoClaim(trailing));
  }

  // PROMO_PRESENT_CLAIM: id 1..32 [a-z0-9_-], blob16(16384) owned_z (empty allowed for silent claim).
  {
    CHECK(RoundTrips(DecodePromoPresentClaim, W().str("a").blob(0, 0).b));
    CHECK(RoundTrips(DecodePromoPresentClaim, W().str("holiday-2026").blob(16, 0xA5).b));
    CHECK(RoundTrips(DecodePromoPresentClaim, W().str(std::string(32, 'z')).blob(kMaxEconomyBlob, 0x5A).b));
    CHECK(!DecodePromoPresentClaim(W().str("").blob(0, 0).b));
    CHECK(!DecodePromoPresentClaim(W().str(std::string(33, 'a')).blob(0, 0).b));
    CHECK(!DecodePromoPresentClaim(W().str("Holiday").blob(0, 0).b));
    CHECK(!DecodePromoPresentClaim(W().str("bad id").blob(0, 0).b));
    CHECK(!DecodePromoPresentClaim(W().str("ok").blob(kMaxEconomyBlob + 1, 0x5A).b));
    const Bytes good_present = W().str("holiday-2026").blob(8, 0x33).b;
    for (size_t n = 0; n < good_present.size(); ++n) {
      CHECK(!DecodePromoPresentClaim(Span(good_present.data(), n)));
    }
    Bytes trailing = good_present;
    trailing.push_back(0);
    CHECK(!DecodePromoPresentClaim(trailing));
  }

  // Proto 3 match attestation & economy decode bounds.
  {
    const auto match_start = [](size_t na, size_t nb) {
      W w;
      w.fill(8, 0x11).u32(42).u8(1).u8(2).u8(3).u8(static_cast<uint32_t>(na));
      for (size_t i = 0; i < na; ++i) w.u64(0x100 + i);
      w.u8(static_cast<uint32_t>(nb));
      for (size_t i = 0; i < nb; ++i) w.u64(0x200 + i);
      return w.b;
    };
    CHECK(RoundTrips(DecodeMatchStart, match_start(1, 1)));
    CHECK(RoundTrips(DecodeMatchStart, match_start(2, 2)));
    CHECK(!DecodeMatchStart(match_start(0, 1)));
    CHECK(!DecodeMatchStart(match_start(3, 1)));
    CHECK(!DecodeMatchStart(match_start(1, 0)));
    CHECK(!DecodeMatchStart(match_start(1, 3)));
    Bytes ms_trailing = match_start(1, 1);
    ms_trailing.push_back(0);
    CHECK(!DecodeMatchStart(ms_trailing));

    CHECK(RoundTrips(DecodeMatchResult, W().fill(8, 2).u32(7).u8(200).b));
    CHECK(RoundTrips(DecodeMatchSettled, W().fill(8, 3).u32(0).u8(1).u8(200).i64(9850).i64(-150).u64(12000).u64(0).b));
    CHECK(RoundTrips(DecodeRoomBonusClaim, W().fill(8, 4).u8(1).u8(1).u8(3).b));
    CHECK(RoundTrips(DecodeEconomyGet, {}));
    CHECK(!DecodeEconomyGet(W().u8(0).b));

    const auto econ_state = [](size_t owned, size_t equip) {
      return W().u32(9).u8(7).u32(2).i64(9900).i64(12500).u64(50000).u64(3600).u64(1800)
          .blob(owned, 0xAA).blob(equip, 0xBB).b;
    };
    CHECK(RoundTrips(DecodeEconomyState, econ_state(0, 0)));
    CHECK(RoundTrips(DecodeEconomyState, econ_state(kMaxEconomyBlob, kMaxEconomyBlob)));
    CHECK(!DecodeEconomyState(econ_state(kMaxEconomyBlob + 1, 0)));
    CHECK(!DecodeEconomyState(econ_state(0, kMaxEconomyBlob + 1)));

    const auto econ_mig = [](size_t owned, size_t equip) {
      return W().u64(50000).u64(3600).u64(1800).blob(owned, 0x11).blob(equip, 0x22).b;
    };
    CHECK(RoundTrips(DecodeEconomyMigrate, econ_mig(kMaxEconomyBlob, kMaxEconomyBlob)));
    CHECK(!DecodeEconomyMigrate(econ_mig(kMaxEconomyBlob + 1, 0)));
    CHECK(!DecodeEconomyMigrate(econ_mig(0, kMaxEconomyBlob + 1)));

    CHECK(RoundTrips(DecodeEconomyBuy, W().u64(500).u8(1).blob(kMaxEconomyBlob, 0x33).b));
    CHECK(!DecodeEconomyBuy(W().u64(500).u8(1).blob(kMaxEconomyBlob + 1, 0x33).b));
    CHECK(RoundTrips(DecodeEconomyMilestone, W().blob(kMaxEconomyBlob, 0x44).b));
    CHECK(!DecodeEconomyMilestone(W().blob(kMaxEconomyBlob + 1, 0x44).b));
    CHECK(RoundTrips(DecodeEconomyEquip, W().blob(kMaxEconomyBlob, 0x55).b));
    CHECK(!DecodeEconomyEquip(W().blob(kMaxEconomyBlob + 1, 0x55).b));
  }

  // Friends, presence, invites & room lookup (types 80..93) decode bounds.
  {
    CHECK(RoundTrips(DecodeFriendsSync, {}));
    CHECK(!DecodeFriendsSync(W().u8(0).b));

    const auto friends_state = [](size_t nf, size_t nin, size_t nout, size_t ninv, size_t name_len) {
      W w;
      w.u32(7).u8(kPrivacyAppearOffline).u8(static_cast<uint32_t>(nf));
      for (size_t i = 0; i < nf; ++i)
        w.u32(static_cast<uint32_t>(i + 1))
            .u64(0x9000000000000ULL + i)
            .str(std::string(name_len, 'F'))
            .u8(kFriendFlagOnline)
            .u8(1)
            .fill(8, 0)
            .u8(0).u8(0).u8(0).u8(0).u8(0);
      w.u8(static_cast<uint32_t>(nin));
      for (size_t i = 0; i < nin; ++i) w.u32(static_cast<uint32_t>(i + 1)).str(std::string(name_len, 'I'));
      w.u8(static_cast<uint32_t>(nout));
      for (size_t i = 0; i < nout; ++i) w.u32(static_cast<uint32_t>(i + 1)).str(std::string(name_len, 'O'));
      w.u8(static_cast<uint32_t>(ninv));
      for (size_t i = 0; i < ninv; ++i)
        w.fill(8, static_cast<uint8_t>(i + 1))
            .u32(static_cast<uint32_t>(i + 1))
            .str(std::string(name_len, 'V'))
            .u8(2).u8(2).u8(1).u8(0).u8(4).u16(120);
      return w.b;
    };
    CHECK(RoundTrips(DecodeFriendsState, friends_state(0, 0, 0, 0, 1)));
    CHECK(RoundTrips(DecodeFriendsState, friends_state(kMaxFriends, 0, 0, 0, 15)));
    CHECK(!DecodeFriendsState(friends_state(kMaxFriends + 1, 0, 0, 0, 1)));
    CHECK(RoundTrips(DecodeFriendsState, friends_state(0, kMaxFriendReqs, 0, 0, 15)));
    CHECK(!DecodeFriendsState(friends_state(0, kMaxFriendReqs + 1, 0, 0, 1)));
    CHECK(RoundTrips(DecodeFriendsState, friends_state(0, 0, kMaxFriendReqs, 0, 15)));
    CHECK(!DecodeFriendsState(friends_state(0, 0, kMaxFriendReqs + 1, 0, 1)));
    CHECK(RoundTrips(DecodeFriendsState, friends_state(0, 0, 0, kMaxFriendInvites, 15)));
    CHECK(!DecodeFriendsState(friends_state(0, 0, 0, kMaxFriendInvites + 1, 1)));
    CHECK(!DecodeFriendsState(friends_state(1, 0, 0, 0, 16)));
    CHECK(!DecodeFriendsState(friends_state(0, 1, 0, 0, 16)));
    CHECK(!DecodeFriendsState(friends_state(0, 0, 1, 0, 16)));
    CHECK(!DecodeFriendsState(friends_state(0, 0, 0, 1, 16)));

    CHECK(RoundTrips(DecodeFriendSearch, W().str(std::string(15, 'S')).b));
    CHECK(!DecodeFriendSearch(W().str(std::string(16, 'S')).b));

    const auto search_res = [](size_t count, size_t name_len) {
      W w;
      w.u32(9).u8(static_cast<uint32_t>(count));
      for (size_t i = 0; i < count; ++i)
        w.u32(static_cast<uint32_t>(i + 1)).str(std::string(name_len, 'H')).u8(kFriendRelationFriend);
      return w.b;
    };
    CHECK(RoundTrips(DecodeFriendSearchResult, search_res(kMaxFriendSearch, 15)));
    CHECK(!DecodeFriendSearchResult(search_res(kMaxFriendSearch + 1, 1)));
    CHECK(!DecodeFriendSearchResult(search_res(1, 16)));

    CHECK(RoundTrips(DecodeFriendAction, W().u8(kFriendActionReqByName).u32(5).str(std::string(15, 'A')).b));
    CHECK(!DecodeFriendAction(W().u8(kFriendActionReqByName).u32(5).str(std::string(16, 'A')).b));
    CHECK(RoundTrips(DecodeFriendActionResult, W().u32(6).u8(kFriendActionStatusOk).u32(5).str(std::string(15, 'A')).b));
    CHECK(!DecodeFriendActionResult(W().u32(6).u8(kFriendActionStatusOk).u32(5).str(std::string(16, 'A')).b));
    CHECK(RoundTrips(DecodePresenceSet, W().u8(10).u8(kPrivacyPersistOptions).b));
    CHECK(RoundTrips(DecodeFriendInvite, W().fill(8, 0x22).u32(42).b));
    CHECK(RoundTrips(DecodeFriendInviteResult, W().u32(8).u8(kFriendInviteStatusOk).u8(2).b));
    CHECK(RoundTrips(DecodeRoomLookup, W().fill(8, 0x33).b));

    // RoomLookupResult: with room, without room, HasRoom mismatch, record/qos bounds.
    const auto lookup_res = [](uint8_t flags, bool include_room, size_t rec, size_t qos) {
      W w;
      w.u32(12).u8(kRoomLookupStatusOk).u8(flags).u8(2).u8(2).u8(1).u8(1).u8(4);
      if (include_room) w.fill(8, 0x44).u32(7).u8(2).u8(4).u16(35).u8(1).blob(rec, 0x55).blob(qos, 0x66);
      return w.b;
    };
    CHECK(RoundTrips(DecodeRoomLookupResult, lookup_res(kLookupFlagHasRoom, true, kMaxRecord, kMaxQos)));
    CHECK(RoundTrips(DecodeRoomLookupResult, lookup_res(kLookupFlagInviteOnly, false, 0, 0)));
    CHECK(!DecodeRoomLookupResult(lookup_res(kLookupFlagHasRoom, false, 0, 0)));
    CHECK(!DecodeRoomLookupResult(lookup_res(0, true, 1, 1)));
    CHECK(!DecodeRoomLookupResult(lookup_res(kLookupFlagHasRoom, true, kMaxRecord + 1, 0)));
    CHECK(!DecodeRoomLookupResult(lookup_res(kLookupFlagHasRoom, true, 0, kMaxQos + 1)));

    CHECK(RoundTrips(DecodeFriendPresencePush,
                     W().u32(1).u64(2).str(std::string(15, 'P')).u8(1).u8(2).fill(8, 3).u8(2).u8(2).u8(1).u8(0).u8(4).b));
    CHECK(!DecodeFriendPresencePush(
        W().u32(1).u64(2).str(std::string(16, 'P')).u8(1).u8(2).fill(8, 3).u8(2).u8(2).u8(1).u8(0).u8(4).b));
    CHECK(RoundTrips(DecodeFriendEventPush, W().u8(kFriendEventReqReceived).u32(7).str(std::string(15, 'E')).b));
    CHECK(!DecodeFriendEventPush(W().u8(kFriendEventReqReceived).u32(7).str(std::string(16, 'E')).b));
    CHECK(RoundTrips(DecodeFriendInvitePush,
                     W().fill(8, 5).u32(7).str(std::string(15, 'V')).u8(2).u8(2).u8(1).u8(0).u8(4).u16(300).b));
    CHECK(!DecodeFriendInvitePush(
        W().fill(8, 5).u32(7).str(std::string(16, 'V')).u8(2).u8(2).u8(1).u8(0).u8(4).u16(300).b));
  }

  // W2: header magic, version, kind; HELLO0 / HELLO1 padding zero and the exact size; RELAY payload 1210 / 1211
  CHECK(RoundTrips(DecodeHello0, W().udp(kKindHello0).u32(77).fill(54, 0).b));
  {
    Bytes b = W().udp(kKindHello0).u32(77).fill(54, 0).b;
    b[63] = 1;
    CHECK(!DecodeHello0(b));
    Bytes v = W().udp(kKindHello0).u32(77).fill(54, 0).b;
    v[4] = 2;  // ver
    CHECK(!DecodeHello0(v));
    Bytes m = W().udp(kKindHello0).u32(77).fill(54, 0).b;
    m[3] ^= 1;  // magic
    CHECK(!DecodeHello0(m));
    CHECK(!DecodeHello0(W().udp(kKindHello1).u32(77).fill(54, 0).b));  // another kind
    CHECK(!DecodeCookie(W().udp(kKindHello0).fill(16, 1).b));
  }
  {
    Bytes h1 = W().udp(kKindHello1).u32(77).fill(16, 1).u32(5).fill(16, 2).fill(18, 0).b;
    CHECK(h1.size() == kHelloSize);
    CHECK(RoundTrips(DecodeHello1, h1));
    h1[50] = 1;
    CHECK(!DecodeHello1(h1));
  }
  const auto relay = [&](uint8_t kind, uint8_t chan, size_t n) {
    return W().udp(kind).fill(16, 4).u32(1).u32(2).u8(chan).fill(n, 0x77).b;
  };
  CHECK(RoundTrips(DecodeRelay, relay(kKindRelay, 0, 1210)));
  CHECK(!DecodeRelay(relay(kKindRelay, 0, 1211)));
  CHECK(RoundTrips(DecodeDirect, relay(kKindDirect, 0, 1210)));
  CHECK(!DecodeDirect(relay(kKindDirect, 0, 1211)));
  CHECK(!DecodeRelay(relay(kKindDirect, 0, 5)));
  {  // the channel rule (decoding takes any chan; PayloadFits judges)
    std::optional<Relay> r0 = DecodeRelay(relay(kKindRelay, 0, 1));
    std::optional<Relay> r00 = DecodeRelay(relay(kKindRelay, 0, 0));
    std::optional<Relay> r1 = DecodeRelay(relay(kKindRelay, 1, 8));
    std::optional<Relay> r19 = DecodeRelay(relay(kKindRelay, 1, 9));
    std::optional<Relay> r2 = DecodeRelay(relay(kKindRelay, 2, 8));
    std::optional<Relay> r27 = DecodeRelay(relay(kKindRelay, 2, 7));
    std::optional<Relay> r3 = DecodeRelay(relay(kKindRelay, 3, 8));
    std::optional<Relay> rmax = DecodeRelay(relay(kKindRelay, 0, 1210));
    CHECK(r0 && r0->PayloadFits());
    CHECK(r00 && !r00->PayloadFits());
    CHECK(r1 && r1->PayloadFits());
    CHECK(r19 && !r19->PayloadFits());
    CHECK(r2 && r2->PayloadFits());
    CHECK(r27 && !r27->PayloadFits());
    CHECK(r3 && !r3->PayloadFits());
    CHECK(rmax && rmax->PayloadFits());
    std::optional<Direct> d1 = DecodeDirect(relay(kKindDirect, 1, 8));
    std::optional<Direct> d19 = DecodeDirect(relay(kKindDirect, 1, 9));
    CHECK(d1 && d1->PayloadFits());
    CHECK(d19 && !d19->PayloadFits());
  }

  // Connection type, pre-join ping probe, room rejoin (types 94, 96..99, UDP kinds 9..10) & Member.Flags conn bits.
  {
    const auto check_short_and_trailing = [](auto dec, const Bytes& good) {
      for (size_t n = 0; n < good.size(); ++n) CHECK(!dec(Span(good.data(), n)));
      Bytes trailing = good;
      trailing.push_back(0);
      CHECK(!dec(trailing));
    };

    // Member.Flags conn bits: 0x01 | (2 << 1) = 0x05.
    const uint8_t flags = static_cast<uint8_t>(kMemberFlagHost | (kConnWifi << kMemberFlagConnShift));
    CHECK(flags == 0x05u);
    const Bytes mf_wire = W().fill(8, 1).fill(16, 2).u8(1).u8(1)
                              .u32(7).u64(0x9000000000007ULL).str("Hw").u8(flags).fill(4, 1).u16(5000).b;
    std::optional<Members> mf = DecodeMembers(mf_wire);
    CHECK(mf && mf->members.size() == 1 && mf->members[0].flags == 0x05u);
    CHECK(mf && (mf->members[0].flags & kMemberFlagHost) != 0);
    CHECK(mf && ((mf->members[0].flags & kMemberFlagConnMask) >> kMemberFlagConnShift) == kConnWifi);

    for (uint8_t ct = 0; ct <= 2; ++ct) {
      const Bytes b = W().u8(ct).b;
      CHECK(RoundTrips(DecodeConnTypeSet, b));
      check_short_and_trailing(DecodeConnTypeSet, b);
    }
    CHECK(!DecodeConnTypeSet(W().u8(3).b));
    CHECK(!DecodeConnTypeSet(W().u8(255).b));

    const Bytes req_b = W().fill(8, 0xA1).b;
    CHECK(RoundTrips(DecodeRoomProbeReq, req_b));
    check_short_and_trailing(DecodeRoomProbeReq, req_b);

    const Bytes grant_b = W().u32(11).u8(200).u16(150).u32(42).fill(4, 9).u16(7777).fill(16, 0xB2).b;
    CHECK(RoundTrips(DecodeRoomProbeGrant, grant_b));
    check_short_and_trailing(DecodeRoomProbeGrant, grant_b);

    for (uint8_t path = 0; path <= 2; ++path) {
      const Bytes b = W().fill(8, 0xC1).fill(16, 0xC2).u16(85).u8(path).b;
      CHECK(RoundTrips(DecodeRoomJoinPing, b));
      check_short_and_trailing(DecodeRoomJoinPing, b);
    }
    CHECK(!DecodeRoomJoinPing(W().fill(8, 0xC1).fill(16, 0xC2).u16(85).u8(3).b));
    CHECK(!DecodeRoomJoinPing(W().fill(8, 0xC1).fill(16, 0xC2).u16(85).u8(255).b));

    const Bytes rejoin_b = W().fill(8, 0xD1).fill(16, 0xD2).b;
    CHECK(RoundTrips(DecodeRoomRejoin, rejoin_b));
    check_short_and_trailing(DecodeRoomRejoin, rejoin_b);

    const Bytes pp = W().udp(kKindPreProbe).fill(16, 0x11).u32(1).u32(2).u32(3).u32(4).fill(4, 5).u16(6000).b;
    CHECK(pp.size() == 44);
    CHECK(RoundTrips(DecodePreProbe, pp));
    check_short_and_trailing(DecodePreProbe, pp);
    {
      Bytes bad_magic = pp;
      bad_magic[0] ^= 1;
      CHECK(!DecodePreProbe(bad_magic));
      Bytes bad_ver = pp;
      bad_ver[4] = 2;
      CHECK(!DecodePreProbe(bad_ver));
      Bytes bad_kind = pp;
      bad_kind[5] = kKindPrePong;
      CHECK(!DecodePreProbe(bad_kind));
    }

    const Bytes pn = W().udp(kKindPrePong).fill(16, 0x22).u32(2).u32(1).u32(3).u32(5).b;
    CHECK(pn.size() == 38);
    CHECK(RoundTrips(DecodePrePong, pn));
    check_short_and_trailing(DecodePrePong, pn);
    {
      Bytes bad_magic = pn;
      bad_magic[0] ^= 1;
      CHECK(!DecodePrePong(bad_magic));
      Bytes bad_ver = pn;
      bad_ver[4] = 2;
      CHECK(!DecodePrePong(bad_ver));
      Bytes bad_kind = pn;
      bad_kind[5] = kKindPreProbe;
      CHECK(!DecodePrePong(bad_kind));
    }
  }

  // MATCH_START_EX (type 100): same team_a/team_b rules as MATCH_START + trailing u8 flags (bit 0 only).
  {
    const auto match_start_ex = [](size_t na, size_t nb, uint8_t flags, uint8_t track = 0, uint8_t mode = 1,
                                   uint8_t rounds = 3) {
      W w;
      w.fill(8, 0x22).u32(77).u8(track).u8(mode).u8(rounds).u8(static_cast<uint32_t>(na));
      for (size_t i = 0; i < na; ++i) w.u64(0x100 + i);
      w.u8(static_cast<uint32_t>(nb));
      for (size_t i = 0; i < nb; ++i) w.u64(0x200 + i);
      w.u8(flags);
      return w.b;
    };
    CHECK(RoundTrips(DecodeMatchStartEx, match_start_ex(1, 1, 0)));
    CHECK(RoundTrips(DecodeMatchStartEx, match_start_ex(2, 2, kMatchStartFlagUnrankedAlpha)));
    CHECK(RoundTrips(DecodeMatchStartEx, match_start_ex(1, 1, 0, 200, 201, 202)));
    CHECK(!DecodeMatchStartEx(match_start_ex(0, 1, 0)));
    CHECK(!DecodeMatchStartEx(match_start_ex(3, 1, 0)));
    CHECK(!DecodeMatchStartEx(match_start_ex(1, 0, 0)));
    CHECK(!DecodeMatchStartEx(match_start_ex(1, 3, 0)));
    CHECK(!DecodeMatchStartEx(match_start_ex(1, 1, 0x02)));
    CHECK(!DecodeMatchStartEx(match_start_ex(1, 1, 0x80)));
    CHECK(!DecodeMatchStartEx(match_start_ex(1, 1, 0xFF)));
    const Bytes good_ex = match_start_ex(1, 1, kMatchStartFlagUnrankedAlpha);
    for (size_t n = 0; n < good_ex.size(); ++n) {
      CHECK(!DecodeMatchStartEx(Span(good_ex.data(), n)));
    }
    Bytes trailing = good_ex;
    trailing.push_back(0);
    CHECK(!DecodeMatchStartEx(trailing));
  }
}

// Encode-side bounds (PR-8b): at the bound a non-empty body that decodes back; past it an EMPTY vector.
void EncodeBounds() {
  {
    Hello h;
    h.proto = 1;
    h.build_id = std::string(32, 'b');
    CHECK(EncodesAndBack(h, DecodeHello));
    h.build_id += 'b';
    CHECK(Encode(h).empty());
  }
  {
    Refuse r;
    r.code = 1;
    r.text = std::string(120, 't');
    CHECK(EncodesAndBack(r, DecodeRefuse));
    r.text += 't';
    CHECK(Encode(r).empty());
    r.text = std::string("bell\x07", 5);  // the length bound only: any byte is encoded (see rpo_wire.h)
    CHECK(EncodesAndBack(r, DecodeRefuse));
  }
  {
    Signin s;
    s.name = std::string(15, 'n');
    CHECK(EncodesAndBack(s, DecodeSignin));
    s.name += 'n';
    CHECK(Encode(s).empty());
  }
  {
    Welcome w;
    w.views.resize(255);
    w.boards.resize(255);
    CHECK(EncodesAndBack(w, DecodeWelcome));
    w.views.resize(256);
    CHECK(Encode(w).empty());
    w.views.resize(1);
    w.boards.resize(256);
    CHECK(Encode(w).empty());
    w.boards.resize(1);
    w.boards[0].rows.resize(10);
    CHECK(EncodesAndBack(w, DecodeWelcome));
    w.boards[0].rows.resize(11);
    CHECK(Encode(w).empty());
    w.boards[0].rows.resize(1);
    w.views[0].props = NProps(64);
    CHECK(EncodesAndBack(w, DecodeWelcome));
    w.views[0].props = NProps(65);
    CHECK(Encode(w).empty());
  }
  {
    RoomCreate c;
    c.has_token = 1;
    c.token.fill(3);
    c.record.assign(8192, 1);
    c.qos.assign(4096, 2);
    CHECK(EncodesAndBack(c, DecodeRoomCreate));
    c.record.assign(8193, 1);
    CHECK(Encode(c).empty());
    c.record.assign(1, 1);
    c.qos.assign(4097, 2);
    CHECK(Encode(c).empty());
    c.qos.assign(1, 2);
    c.has_token = 2;
    CHECK(Encode(c).empty());
    c.has_token = 0;  // with a non-zero token
    CHECK(Encode(c).empty());
    c.token.fill(0);
    CHECK(EncodesAndBack(c, DecodeRoomCreate));
  }
  {
    RoomSearch s;
    s.max = 25;
    CHECK(EncodesAndBack(s, DecodeRoomSearch));
    s.max = 1;
    CHECK(EncodesAndBack(s, DecodeRoomSearch));
    s.max = 26;
    CHECK(Encode(s).empty());
    s.max = 0;
    CHECK(Encode(s).empty());
  }
  {
    RoomList l;
    l.rooms.resize(255);
    CHECK(EncodesAndBack(l, DecodeRoomList));
    l.rooms.resize(256);
    CHECK(Encode(l).empty());
    l.rooms.resize(1);
    l.rooms[0].record.assign(8192, 1);
    l.rooms[0].qos.assign(4096, 1);
    CHECK(EncodesAndBack(l, DecodeRoomList));
    l.rooms[0].record.assign(8193, 1);
    CHECK(Encode(l).empty());
    l.rooms[0].record.clear();
    l.rooms[0].qos.assign(4097, 1);
    CHECK(Encode(l).empty());
  }
  {
    RoomHeartbeat h;
    h.qos.assign(4096, 1);
    CHECK(EncodesAndBack(h, DecodeRoomHeartbeat));
    h.qos.assign(4097, 1);
    CHECK(Encode(h).empty());
  }
  {
    CatalogSet cs;
    CHECK(Encode(cs) == W().u16(0).b);
    CHECK(EncodesAndBack(cs, DecodeCatalogSet));
    cs.catalog = {0x01, 0x02, 0x03};
    std::optional<CatalogSet> dec_cs = DecodeCatalogSet(Encode(cs));
    CHECK(dec_cs.has_value() && *dec_cs == cs);
    cs.catalog.assign(kMaxCatalog, 0x7E);
    CHECK(EncodesAndBack(cs, DecodeCatalogSet));
    cs.catalog.assign(kMaxCatalog + 1, 0x7E);
    CHECK(Encode(cs).empty());
  }
  {
    MemberCatalog mc;
    mc.sid = {1, 2, 3, 4, 5, 6, 7, 8};
    mc.number = 0x01020304;
    CHECK(Encode(mc).size() == 8 + 4 + 2);
    CHECK(EncodesAndBack(mc, DecodeMemberCatalog));
    mc.catalog = {0xAA, 0xBB, 0xCC};
    std::optional<MemberCatalog> dec_mc = DecodeMemberCatalog(Encode(mc));
    CHECK(dec_mc.has_value() && *dec_mc == mc);
    mc.catalog.assign(kMaxCatalog, 0x55);
    Bytes enc_max = Encode(mc);
    CHECK(enc_max.size() == 8 + 4 + 2 + kMaxCatalog && enc_max.size() <= kMaxFrameBody);
    CHECK(EncodesAndBack(mc, DecodeMemberCatalog));
    mc.catalog.assign(kMaxCatalog + 1, 0x55);
    CHECK(Encode(mc).empty());
  }
  {
    StatsWrite s;
    s.views.resize(255);
    CHECK(EncodesAndBack(s, DecodeStatsWrite));
    s.views.resize(256);
    CHECK(Encode(s).empty());
    s.views.resize(1);
    s.views[0].props = NProps(64);
    CHECK(EncodesAndBack(s, DecodeStatsWrite));
    s.views[0].props = NProps(65);
    CHECK(Encode(s).empty());
  }
  {
    StatsRead r;
    r.view_ids.assign(255, 4);
    CHECK(EncodesAndBack(r, DecodeStatsRead));
    r.view_ids.assign(256, 4);
    CHECK(Encode(r).empty());
  }
  {
    Stats s;
    s.views.resize(255);
    CHECK(EncodesAndBack(s, DecodeStats));
    s.views.resize(256);
    CHECK(Encode(s).empty());
    s.views.resize(1);
    s.views[0].props = NProps(65);
    CHECK(Encode(s).empty());
  }
  {
    BoardRead r;
    r.rows = 10;
    CHECK(EncodesAndBack(r, DecodeBoardRead));
    r.rows = 1;
    CHECK(EncodesAndBack(r, DecodeBoardRead));
    r.rows = 11;
    CHECK(Encode(r).empty());
    r.rows = 0;
    CHECK(Encode(r).empty());
  }
  {
    Board b;
    b.page.rows.resize(10);
    b.page.rows[0].name = std::string(15, 'r');
    b.page.rows[1].props = NProps(64);
    CHECK(EncodesAndBack(b, DecodeBoard));
    b.page.rows.resize(11);
    CHECK(Encode(b).empty());
    b.page.rows.resize(1);
    b.page.rows[0].name = std::string(16, 'r');
    CHECK(Encode(b).empty());
    b.page.rows[0].name = "r";
    b.page.rows[0].props = NProps(65);
    CHECK(Encode(b).empty());
  }
  {
    Members m;
    m.verdict = 1;
    m.members.resize(16);
    m.members[0].name = std::string(15, 'm');
    CHECK(EncodesAndBack(m, DecodeMembers));
    m.members.resize(17);
    CHECK(Encode(m).empty());
    m.members.clear();
    CHECK(Encode(m).empty());
    m.members.resize(1);
    m.members[0].name = std::string(16, 'm');
    CHECK(Encode(m).empty());
  }
  {
    Relay r;
    r.payload.assign(1210, 1);
    CHECK(EncodesAndBack(r, DecodeRelay));
    r.payload.assign(1211, 1);
    CHECK(Encode(r).empty());
    Direct d;
    d.payload.assign(1210, 1);
    CHECK(EncodesAndBack(d, DecodeDirect));
    d.payload.assign(1211, 1);
    CHECK(Encode(d).empty());
  }
  {  // the three empty bodies and the fixed sizes of W2
    CHECK(Encode(Ping{}).empty() && DecodePing({}).has_value());
    CHECK(Encode(Replaced{}).empty() && DecodeReplaced({}).has_value());
    CHECK(Encode(PromoList{}).empty() && DecodePromoList({}).has_value());
    CHECK(Encode(Hello0{}).size() == kHelloSize && Encode(Hello1{}).size() == kHelloSize);
  }
  {  // PROMOS encode bounds
    Promos p;
    p.zack_cash_pct = kMinZackCashPct;
    CHECK(EncodesAndBack(p, DecodePromos));
    p.zack_cash_pct = kMaxZackCashPct;
    CHECK(EncodesAndBack(p, DecodePromos));
    p.zack_cash_pct = 99;
    CHECK(Encode(p).empty());
    p.zack_cash_pct = 1001;
    CHECK(Encode(p).empty());

    p.zack_cash_pct = 150;
    PromoItem good_item;
    good_item.id = "holiday-2026";
    good_item.flags =
        kPromoFlagPopupPending | kPromoFlagLobbyPending | kPromoFlagLobbyFallbackPick | kPromoFlagPresentPending;
    good_item.zack_cash = 10000;
    good_item.lobby_id = kMaxLobbyId;
    good_item.popup_text = std::string(kMaxPromoTextLen, 'a');
    good_item.nikki_grant_text = "grant";
    good_item.nikki_pick_text = "pick";
    p.items.assign(kMaxPromos, good_item);
    CHECK(EncodesAndBack(p, DecodePromos));
    p.items.push_back(good_item);  // 9 items
    CHECK(Encode(p).empty());

    p.items = {good_item};
    p.items[0].id = "";
    CHECK(Encode(p).empty());
    p.items[0].id = std::string(kMaxPromoIdLen + 1, 'a');
    CHECK(Encode(p).empty());
    p.items[0].id = "UPPER";
    CHECK(Encode(p).empty());
    p.items[0].id = "ok_1";
    p.items[0].flags = kPromoFlagPresentPending;
    CHECK(EncodesAndBack(p, DecodePromos));
    p.items[0].flags = 0x10;
    CHECK(Encode(p).empty());
    p.items[0].flags = 0x01;
    p.items[0].lobby_id = kMaxLobbyId + 1;
    CHECK(Encode(p).empty());
    p.items[0].lobby_id = 0;
    p.items[0].popup_text = std::string(kMaxPromoTextLen + 1, 'a');
    CHECK(Encode(p).empty());
    p.items[0].popup_text = std::string("\xFF", 1);
    CHECK(Encode(p).empty());
    p.items[0].popup_text = "ok";
    p.items[0].nikki_grant_text = std::string("\xED\xA0\x80", 3);
    CHECK(Encode(p).empty());
    p.items[0].nikki_grant_text = "ok";
    p.items[0].nikki_pick_text = std::string(kMaxPromoTextLen + 1, 'b');
    CHECK(Encode(p).empty());
    p.items[0].nikki_pick_text = std::string("\xC0\xAF", 2);
    CHECK(Encode(p).empty());
    p.items[0].nikki_pick_text = "ok";
    CHECK(EncodesAndBack(p, DecodePromos));
  }
  {  // PROMO_CLAIM encode bounds
    PromoClaim def{"holiday-2026", kPromoStagePopup};
    CHECK(def.lobby_id == 0);
    CHECK(EncodesAndBack(def, DecodePromoClaim));
    PromoClaim c{"holiday-2026", kPromoStageLobby, kMaxLobbyId};
    CHECK(EncodesAndBack(c, DecodePromoClaim));
    c.lobby_id = kMaxLobbyId + 1;
    CHECK(Encode(c).empty());
    c.lobby_id = 0;
    c.stage = kPromoStageLobby;
    CHECK(EncodesAndBack(c, DecodePromoClaim));
    c.stage = 0;
    CHECK(Encode(c).empty());
    c.stage = 3;
    CHECK(Encode(c).empty());
    c.stage = kPromoStagePopup;
    c.id = "";
    CHECK(Encode(c).empty());
    c.id = std::string(kMaxPromoIdLen + 1, 'a');
    CHECK(Encode(c).empty());
    c.id = "Bad_Id";
    CHECK(Encode(c).empty());
  }
  {  // PROMO_PRESENT_CLAIM encode bounds
    PromoPresentClaim empty{"holiday-2026", {}};
    CHECK(EncodesAndBack(empty, DecodePromoPresentClaim));
    PromoPresentClaim p{"holiday-2026", Bytes(kMaxEconomyBlob, 0x42)};
    CHECK(EncodesAndBack(p, DecodePromoPresentClaim));
    p.owned_z.assign(kMaxEconomyBlob + 1, 0x42);
    CHECK(Encode(p).empty());
    p.owned_z.clear();
    p.id = "";
    CHECK(Encode(p).empty());
    p.id = std::string(kMaxPromoIdLen + 1, 'a');
    CHECK(Encode(p).empty());
    p.id = "Bad_Id";
    CHECK(Encode(p).empty());
  }
  {  // Proto 3 match attestation & economy encode bounds
    MatchStart ms;
    ms.sid = {1, 2, 3, 4, 5, 6, 7, 8};
    ms.match_seq = 9;
    ms.track = 1;
    ms.mode = 1;
    ms.rounds = 3;
    ms.team_a = {101, 102};
    ms.team_b = {201};
    CHECK(EncodesAndBack(ms, DecodeMatchStart));
    ms.team_a.clear();
    CHECK(Encode(ms).empty());
    ms.team_a = {101, 102, 103};
    CHECK(Encode(ms).empty());
    ms.team_a = {101};
    ms.team_b.clear();
    CHECK(Encode(ms).empty());
    ms.team_b = {201, 202, 203};
    CHECK(Encode(ms).empty());

    MatchResult mr{{1, 2, 3, 4, 5, 6, 7, 8}, 5, kMatchOutcomeForfeitBySelf};
    CHECK(EncodesAndBack(mr, DecodeMatchResult));
    MatchSettled mset{{1, 2, 3, 4, 5, 6, 7, 8}, 5, 1, kMatchStatusForfeit, 9550, -450, 10000, 0};
    CHECK(EncodesAndBack(mset, DecodeMatchSettled));
    RoomBonusClaim rbc{{1, 2, 3, 4, 5, 6, 7, 8}, 1, 1, 3};
    CHECK(EncodesAndBack(rbc, DecodeRoomBonusClaim));
    CHECK(Encode(EconomyGet{}).empty() && DecodeEconomyGet({}).has_value());

    EconomyState es;
    es.req = 7;
    es.flags = kEconomyFlagMigrated | kEconomyFlagForceClearNewBadges;
    es.reset_epoch = 1;
    es.gp_0e = 9800;
    es.gp_0f = 12345;
    es.zack_cash = 50000;
    es.playtime_sec = 7200;
    es.milestone_sec = 3600;
    es.owned_z.assign(kMaxEconomyBlob, 0x1A);
    es.equip_z.assign(kMaxEconomyBlob, 0x2B);
    CHECK(EncodesAndBack(es, DecodeEconomyState));
    es.owned_z.assign(kMaxEconomyBlob + 1, 0x1A);
    CHECK(Encode(es).empty());
    es.owned_z.clear();
    es.equip_z.assign(kMaxEconomyBlob + 1, 0x2B);
    CHECK(Encode(es).empty());

    EconomyMigrate em{1000, 2000, 1000, Bytes(kMaxEconomyBlob, 1), Bytes(kMaxEconomyBlob, 2)};
    CHECK(EncodesAndBack(em, DecodeEconomyMigrate));
    em.owned_z.assign(kMaxEconomyBlob + 1, 1);
    CHECK(Encode(em).empty());
    em.owned_z.clear();
    em.equip_z.assign(kMaxEconomyBlob + 1, 2);
    CHECK(Encode(em).empty());

    EconomyBuy eb{500, 0, Bytes(kMaxEconomyBlob, 3)};
    CHECK(EncodesAndBack(eb, DecodeEconomyBuy));
    eb.owned_z.assign(kMaxEconomyBlob + 1, 3);
    CHECK(Encode(eb).empty());

    EconomyMilestone ems{Bytes(kMaxEconomyBlob, 4)};
    CHECK(EncodesAndBack(ems, DecodeEconomyMilestone));
    ems.owned_z.assign(kMaxEconomyBlob + 1, 4);
    CHECK(Encode(ems).empty());

    EconomyEquip eeq{Bytes(kMaxEconomyBlob, 5)};
    CHECK(EncodesAndBack(eeq, DecodeEconomyEquip));
    eeq.equip_z.assign(kMaxEconomyBlob + 1, 5);
    CHECK(Encode(eeq).empty());
  }
  {  // Friends, presence, invites & room lookup (types 80..93) encode bounds
    CHECK(Encode(FriendsSync{}).empty() && DecodeFriendsSync({}).has_value());

    FriendsState fs;
    fs.req = 1;
    fs.friends.resize(kMaxFriends);
    fs.incoming.resize(kMaxFriendReqs);
    fs.outgoing.resize(kMaxFriendReqs);
    fs.invites.resize(kMaxFriendInvites);
    CHECK(EncodesAndBack(fs, DecodeFriendsState));
    fs.friends.resize(kMaxFriends + 1);
    CHECK(Encode(fs).empty());
    fs.friends.clear();
    fs.incoming.resize(kMaxFriendReqs + 1);
    CHECK(Encode(fs).empty());
    fs.incoming.clear();
    fs.outgoing.resize(kMaxFriendReqs + 1);
    CHECK(Encode(fs).empty());
    fs.outgoing.clear();
    fs.invites.resize(kMaxFriendInvites + 1);
    CHECK(Encode(fs).empty());
    fs.invites.resize(1);
    fs.invites[0].inviter_name = std::string(16, 'v');
    CHECK(Encode(fs).empty());

    FriendSearch fsearch{std::string(15, 's')};
    CHECK(EncodesAndBack(fsearch, DecodeFriendSearch));
    fsearch.prefix = std::string(16, 's');
    CHECK(Encode(fsearch).empty());

    FriendSearchResult fsr;
    fsr.req = 2;
    fsr.hits.resize(kMaxFriendSearch);
    fsr.hits[0].name = std::string(15, 'h');
    CHECK(EncodesAndBack(fsr, DecodeFriendSearchResult));
    fsr.hits.resize(kMaxFriendSearch + 1);
    CHECK(Encode(fsr).empty());
    fsr.hits.resize(1);
    fsr.hits[0].name = std::string(16, 'h');
    CHECK(Encode(fsr).empty());

    FriendAction fa{kFriendActionReqByName, 7, std::string(15, 'a')};
    CHECK(EncodesAndBack(fa, DecodeFriendAction));
    fa.target_name = std::string(16, 'a');
    CHECK(Encode(fa).empty());

    FriendActionResult far{3, kFriendActionStatusOk, 7, std::string(15, 'a')};
    CHECK(EncodesAndBack(far, DecodeFriendActionResult));
    far.target_name = std::string(16, 'a');
    CHECK(Encode(far).empty());

    CHECK(EncodesAndBack(PresenceSet{9, kPrivacyAppearOffline}, DecodePresenceSet));
    CHECK(EncodesAndBack(FriendInvite{{1, 2, 3, 4, 5, 6, 7, 8}, 99}, DecodeFriendInvite));
    CHECK(EncodesAndBack(FriendInviteResult{4, kFriendInviteStatusOk, 2}, DecodeFriendInviteResult));
    CHECK(EncodesAndBack(RoomLookup{{1, 2, 3, 4, 5, 6, 7, 8}}, DecodeRoomLookup));

    RoomLookupResult rlr;
    rlr.req = 5;
    rlr.status = kRoomLookupStatusOk;
    rlr.flags = kLookupFlagHasRoom | kLookupFlagHasInvite;
    rlr.pub_slots = 2;
    rlr.priv_slots = 2;
    rlr.filled_pub = 2;
    rlr.filled_priv = 1;
    rlr.effective_cap = 4;
    CHECK(Encode(rlr).empty());  // HasRoom set without room
    rlr.room = RoomEntry{{1, 2, 3, 4, 5, 6, 7, 8}, 10, 3, 4, 25, 1, Bytes(kMaxRecord, 1), Bytes(kMaxQos, 2)};
    CHECK(EncodesAndBack(rlr, DecodeRoomLookupResult));
    rlr.room->record.assign(kMaxRecord + 1, 1);
    CHECK(Encode(rlr).empty());
    rlr.room->record.clear();
    rlr.room->qos.assign(kMaxQos + 1, 2);
    CHECK(Encode(rlr).empty());
    rlr.room->qos.clear();
    rlr.flags = kLookupFlagInviteOnly;  // HasRoom clear with room present
    CHECK(Encode(rlr).empty());
    rlr.room.reset();
    CHECK(EncodesAndBack(rlr, DecodeRoomLookupResult));

    FriendPresencePush fpp;
    fpp.entry.name = std::string(15, 'p');
    CHECK(EncodesAndBack(fpp, DecodeFriendPresencePush));
    fpp.entry.name = std::string(16, 'p');
    CHECK(Encode(fpp).empty());

    FriendEventPush fep{kFriendEventReqAccepted, 11, std::string(15, 'e')};
    CHECK(EncodesAndBack(fep, DecodeFriendEventPush));
    fep.name = std::string(16, 'e');
    CHECK(Encode(fep).empty());

    FriendInvitePush fip;
    fip.invite.inviter_name = std::string(15, 'i');
    CHECK(EncodesAndBack(fip, DecodeFriendInvitePush));
    fip.invite.inviter_name = std::string(16, 'i');
    CHECK(Encode(fip).empty());
  }
  {  // Connection type, pre-join ping probe, and room rejoin encode bounds
    CHECK(EncodesAndBack(ConnTypeSet{kConnUnknown}, DecodeConnTypeSet));
    CHECK(EncodesAndBack(ConnTypeSet{kConnWired}, DecodeConnTypeSet));
    CHECK(EncodesAndBack(ConnTypeSet{kConnWifi}, DecodeConnTypeSet));
    CHECK(Encode(ConnTypeSet{3}).empty());
    CHECK(Encode(ConnTypeSet{255}).empty());

    CHECK(EncodesAndBack(RoomProbeReq{{1, 2, 3, 4, 5, 6, 7, 8}}, DecodeRoomProbeReq));
    CHECK(EncodesAndBack(
        RoomProbeGrant{7, kStatusProbeRequired, 150, 42, {203, 0, 113, 5}, 9000, {1, 2, 3}}, DecodeRoomProbeGrant));

    RoomJoinPing jp{{1, 2, 3, 4, 5, 6, 7, 8}, {9, 8, 7}, 88, 2};
    CHECK(EncodesAndBack(jp, DecodeRoomJoinPing));
    jp.path = 0;
    CHECK(EncodesAndBack(jp, DecodeRoomJoinPing));
    jp.path = 1;
    CHECK(EncodesAndBack(jp, DecodeRoomJoinPing));
    jp.path = 3;
    CHECK(Encode(jp).empty());
    jp.path = 255;
    CHECK(Encode(jp).empty());

    CHECK(EncodesAndBack(RoomRejoin{{1, 2, 3, 4, 5, 6, 7, 8}, {4, 5, 6}}, DecodeRoomRejoin));

    PreProbe pp{{1, 2, 3}, 10, 20, 30, 40, {192, 0, 2, 1}, 5000};
    CHECK(Encode(pp).size() == 44);
    CHECK(EncodesAndBack(pp, DecodePreProbe));

    PrePong pn{{4, 5, 6}, 20, 10, 30, 41};
    CHECK(Encode(pn).size() == 38);
    CHECK(EncodesAndBack(pn, DecodePrePong));

    MatchStartEx ex;
    ex.sid = {1, 2, 3, 4, 5, 6, 7, 8};
    ex.match_seq = 9;
    ex.track = 0;
    ex.mode = 1;
    ex.rounds = 3;
    ex.team_a = {101, 102};
    ex.team_b = {201};
    ex.flags = 0;
    CHECK(EncodesAndBack(ex, DecodeMatchStartEx));
    ex.flags = kMatchStartFlagUnrankedAlpha;
    CHECK(EncodesAndBack(ex, DecodeMatchStartEx));
    ex.flags = 0x02;
    CHECK(Encode(ex).empty());
    ex.flags = 0xFF;
    CHECK(Encode(ex).empty());
    ex.flags = 0;
    ex.team_a.clear();
    CHECK(Encode(ex).empty());
    ex.team_a = {101, 102, 103};
    CHECK(Encode(ex).empty());
    ex.team_a = {101};
    ex.team_b.clear();
    CHECK(Encode(ex).empty());
    ex.team_b = {201, 202, 203};
    CHECK(Encode(ex).empty());
  }
}

void Records() {
  {  // the map's (sorted) order, written byte by byte
    Record r;
    r["b"] = "22";
    r["a"] = "";
    const Bytes want = W().u16(2).u8(1).text("a").u16(0).u8(1).text("b").u16(2).text("22").b;
    CHECK(EncodeRecord(r) == want);
    std::optional<Record> d = DecodeRecord(want);
    CHECK(d && *d == r);
  }
  {  // an empty value and a 4000-byte value round-trip
    Record r;
    r["empty"] = "";
    r["big"] = std::string(4000, 'v');
    r["host"] = "1";
    Bytes b = EncodeRecord(r);
    CHECK(!b.empty());
    std::optional<Record> d = DecodeRecord(b);
    CHECK(d && *d == r);
  }
  {  // an empty record is 2 bytes, never an empty vector
    Bytes b = EncodeRecord(Record{});
    CHECK(b == W().u16(0).b);
    std::optional<Record> d = DecodeRecord(b);
    CHECK(d && d->empty());
  }
  // 8192 bytes in all / 8193: one pair, key "k", value 8192-6 / 8193-6 bytes
  {
    Record r;
    r["k"] = std::string(8192 - 6, 'x');
    Bytes b = EncodeRecord(r);
    CHECK(b.size() == 8192);
    std::optional<Record> d = DecodeRecord(b);
    CHECK(d && *d == r);
    r["k"] += 'x';
    CHECK(EncodeRecord(r).empty());
    const Bytes hand = W().u16(1).u8(1).text("k").u16(8193 - 6).fill(8193 - 6, 'x').b;
    CHECK(hand.size() == 8193);
    CHECK(!DecodeRecord(hand));
  }
  // 64 pairs / 65
  {
    Record r;
    for (int i = 0; i < 64; ++i) r["k" + std::to_string(100 + i)] = "v";
    Bytes b = EncodeRecord(r);
    CHECK(!b.empty());
    std::optional<Record> d = DecodeRecord(b);
    CHECK(d && *d == r);
    r["k999"] = "v";
    CHECK(EncodeRecord(r).empty());
    W w;
    w.u16(65);
    for (int i = 0; i < 65; ++i) w.u8(4).text("k" + std::to_string(100 + i)).u16(1).text("v");
    CHECK(!DecodeRecord(w.b));
  }
  // a repeated key, a key over 255 bytes, short and trailing input
  {
    const Bytes rep = W().u16(2).u8(1).text("a").u16(1).text("1").u8(1).text("a").u16(1).text("2").b;
    CHECK(!DecodeRecord(rep));
    Record r;
    r[std::string(255, 'k')] = "v";
    std::optional<Record> d255 = DecodeRecord(EncodeRecord(r));
    CHECK(d255 && *d255 == r);
    r.clear();
    r[std::string(256, 'k')] = "v";
    CHECK(EncodeRecord(r).empty());
    const Bytes good = W().u16(1).u8(1).text("a").u16(2).text("xy").b;
    CHECK(DecodeRecord(good).has_value());
    Bytes longer = good;
    longer.push_back(0);
    CHECK(!DecodeRecord(longer));
    bool all_short_refused = true;
    for (size_t n = 0; n < good.size(); ++n)
      if (DecodeRecord(Span(good.data(), n))) all_short_refused = false;
    CHECK(all_short_refused);
  }
}

}  // namespace

int main() {
  VectorRows();
  FrameRows();
  Frames();
  DecodeBounds();
  EncodeBounds();
  Records();
  {
    // RoomClaim empty round-trip and record/qos upper bounds.
    RoomClaim m;
    m.sid = {1, 2, 3, 4, 5, 6, 7, 8};
    m.public_slots = 4;
    m.private_slots = 2;
    CHECK(EncodesAndBack(m, DecodeRoomClaim));
    RoomClaim max_m = m;
    max_m.record.assign(kMaxRecord, 0x2A);
    max_m.qos.assign(kMaxQos, 0x3B);
    CHECK(EncodesAndBack(max_m, DecodeRoomClaim));
    RoomClaim bad_rec = m;
    bad_rec.record.assign(kMaxRecord + 1, 0x2A);
    CHECK(Encode(bad_rec).empty());
    Bytes bad_rec_wire = W().raw(m.sid).u8(4).u8(2).u16(kMaxRecord + 1).fill(kMaxRecord + 1, 0x2A).u16(0).b;
    CHECK(!DecodeRoomClaim(bad_rec_wire));
    RoomClaim bad_qos = m;
    bad_qos.qos.assign(kMaxQos + 1, 0x3B);
    CHECK(Encode(bad_qos).empty());
    Bytes bad_qos_wire = W().raw(m.sid).u8(4).u8(2).u16(0).u16(kMaxQos + 1).fill(kMaxQos + 1, 0x3B).b;
    CHECK(!DecodeRoomClaim(bad_qos_wire));
  }
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}
