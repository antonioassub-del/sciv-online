// SCIV Online - Tower co-op hub: rooms, chat and relay.
//
// Runs on the same port as the matchmaking API. The game opens one TCP
// connection, sends the line "SCIVCOOP/1\n" and then exchanges packets:
//
//   u32 length (little endian, payload only) | u8 type | payload
//
//   type 1  JSON message (lobby, rooms, chat)
//   type 2  video, 3 audio, 4 controller, 5 rumble, 6 ping, 7 pong
//           -> relayed as they are to the other player of the room
//
// Players never see each other's IP address: everything goes through here.
// Included by sciv_server.cpp (needs its socket headers, json and Log()).
#pragma once

#include <condition_variable>
#include <deque>
#include <memory>

namespace coop {

constexpr const char* kMagic = "SCIVCOOP/1\n";
constexpr size_t kMaxPacket = 2u << 20;
constexpr size_t kMaxVideoQueue = 512 * 1024;       // above this, video is dropped
constexpr size_t kMaxQueue = 8u << 20;              // above this, the player is dropped
constexpr size_t kMaxBytesPerSecond = 4u << 20;     // 32 Mbit/s: far above our best picture
constexpr size_t kMaxConns = 400, kMaxRooms = 200;

enum Type : uint8_t { kJson = 1, kVideo, kAudio, kPad, kRumble, kPing, kPong };

struct Conn {
  sock_t s;
  int id = 0;
  std::string name;
  int room = 0;
  bool host = false;
  // chat rate limit
  double tokens = 6;
  Clock::time_point token_time = Clock::now();
  // outgoing queue (own lock)
  std::mutex m;
  std::condition_variable cv;
  std::deque<std::string> q;
  size_t qbytes = 0;
  bool closed = false;
  bool wait_key = false;  // video dropped: skip until the next key frame
};
using ConnPtr = std::shared_ptr<Conn>;

struct Room {
  int id = 0;
  std::string title, note, floor;
  std::vector<std::string> fighters;
  ConnPtr host, guest;
};

static std::mutex g_mx;  // conns, rooms and the fields of Conn above the queue
static std::map<int, ConnPtr> g_conns;
static std::map<int, Room> g_rooms;
static int g_next = 1;

static std::string Clean(const std::string& in, size_t max) {
  std::string o;
  for (unsigned char c : in) {
    if (c < 0x20 || c == 0x7F) continue;
    if (o.size() >= max) break;
    o += char(c);
  }
  while (!o.empty() && o.back() == ' ') o.pop_back();
  // do not cut a UTF-8 character in half
  size_t i = o.size();
  while (i > 0 && (static_cast<unsigned char>(o[i - 1]) & 0xC0) == 0x80) --i;
  if (i > 0) {
    unsigned char lead = static_cast<unsigned char>(o[i - 1]);
    size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    if (o.size() - (i - 1) < need) o.resize(i - 1);
  }
  return o;
}

static std::string Pack(uint8_t type, const std::string& p) {
  std::string o(5, '\0');
  uint32_t n = uint32_t(p.size());
  for (int i = 0; i < 4; ++i) o[i] = char(n >> (8 * i));
  o[4] = char(type);
  return o + p;
}

// Returns false when video had to be dropped (slow connection).
static bool Send(const ConnPtr& c, uint8_t type, const std::string& payload) {
  if (!c) return true;
  bool ok = true;
  {
    std::lock_guard<std::mutex> lk(c->m);
    if (c->closed) return true;
    if (type == kVideo) {
      const bool key = !payload.empty() && payload[0] == 1;
      if (c->wait_key && !key) return false;
      if (c->qbytes > kMaxVideoQueue) {
        c->wait_key = true;
        return false;
      }
      c->wait_key = false;
    }
    if (c->qbytes > kMaxQueue) {
      c->closed = true;
      ok = true;
    } else {
      c->q.push_back(Pack(type, payload));
      c->qbytes += c->q.back().size();
    }
  }
  c->cv.notify_one();
  return ok;
}
static void SendJson(const ConnPtr& c, const json& j) {
  Send(c, kJson, j.dump(-1, ' ', false, json::error_handler_t::replace));
}

static json RoomJson(const Room& r) {
  return json{{"id", r.id},           {"title", r.title},       {"note", r.note},
              {"floor", r.floor},     {"fighters", r.fighters}, {"host", r.host ? r.host->name : ""},
              {"guest", r.guest ? r.guest->name : ""},          {"full", r.guest != nullptr}};
}
// g_mx held
static json RoomsLocked() {
  json a = json::array();
  for (auto& [id, r] : g_rooms) a.push_back(RoomJson(r));
  return a;
}
static json Rooms() {
  std::lock_guard<std::mutex> lk(g_mx);
  return RoomsLocked();
}
static void BroadcastLobby() {
  json j{{"ev", "rooms"}, {"rooms", RoomsLocked()}, {"online", g_conns.size()}};
  for (auto& [id, c] : g_conns) SendJson(c, j);
}
static void SendRoom(const Room& r) {
  json j{{"ev", "room"}, {"room", RoomJson(r)}};
  SendJson(r.host, j);
  SendJson(r.guest, j);
}
static void LeaveLocked(const ConnPtr& c, const std::string& why) {
  auto it = g_rooms.find(c->room);
  c->room = 0;
  if (it == g_rooms.end()) return;
  Room& r = it->second;
  if (r.host == c) {
    if (r.guest) {
      r.guest->room = 0;
      SendJson(r.guest, json{{"ev", "left"}, {"reason", "The host closed the room."}});
    }
    g_rooms.erase(it);
  } else if (r.guest == c) {
    r.guest.reset();
    SendJson(r.host, json{{"ev", "info"}, {"text", c->name + " left the room."}});
    SendRoom(r);
  }
  c->host = false;
  SendJson(c, json{{"ev", "left"}, {"reason", why}});
}

static void ReadRoomFields(const json& j, Room& r) {
  r.title = Clean(Str(j, "title"), 48);
  if (r.title.empty()) r.title = r.host->name + "'s tower";
  r.note = Clean(Str(j, "note"), 120);
  r.floor = Clean(Str(j, "floor"), 24);
  r.fighters.clear();
  if (!j.contains("fighters") || !j["fighters"].is_array()) return;
  for (auto& f : j["fighters"]) {
    std::string n = f.is_string() ? Clean(f.get<std::string>(), 32) : std::string();
    if (!n.empty() && r.fighters.size() < 4) r.fighters.push_back(n);
  }
}

static void OnJson(const ConnPtr& c, const std::string& payload) {
  json j = json::parse(payload, nullptr, false);
  if (j.is_discarded() || !j.is_object()) return;
  const std::string op = Str(j, "op");
  std::lock_guard<std::mutex> lk(g_mx);
  if (op == "hello") {
    c->name = Clean(Str(j, "name"), 24);
    if (c->name.empty()) c->name = "Player " + std::to_string(c->id);
    SendJson(c, json{{"ev", "welcome"}, {"name", c->name}, {"id", c->id}});
    BroadcastLobby();
    return;
  }
  if (c->name.empty()) return;  // hello first
  if (op == "create") {
    if (c->room) LeaveLocked(c, "");
    if (g_rooms.size() >= kMaxRooms) {
      SendJson(c, json{{"ev", "error"}, {"text", "The server is full."}});
      return;
    }
    Room r;
    r.id = g_next++;
    r.host = c;
    ReadRoomFields(j, r);
    c->room = r.id;
    c->host = true;
    SendJson(c, json{{"ev", "joined"}, {"host", true}, {"room", RoomJson(r)}});
    g_rooms[r.id] = r;
    Log("[co-op] " + c->name + " opened a room");
    BroadcastLobby();
  } else if (op == "update") {
    auto it = g_rooms.find(c->room);
    if (it == g_rooms.end() || it->second.host != c) return;
    ReadRoomFields(j, it->second);
    SendRoom(it->second);
    BroadcastLobby();
  } else if (op == "join") {
    int id = j.contains("room") && j["room"].is_number_integer() ? j["room"].get<int>() : 0;
    auto it = g_rooms.find(id);
    if (it == g_rooms.end()) {
      SendJson(c, json{{"ev", "error"}, {"text", "That room is gone."}});
      return;
    }
    if (it->second.host == c || it->second.guest == c) return;
    if (it->second.guest) {
      SendJson(c, json{{"ev", "error"}, {"text", "That room is full."}});
      return;
    }
    if (c->room) LeaveLocked(c, "");
    // leaving our own room does not touch this one, but look it up again
    it = g_rooms.find(id);
    if (it == g_rooms.end()) return;
    Room& r = it->second;
    r.guest = c;
    c->room = id;
    c->host = false;
    {
      std::lock_guard<std::mutex> q(c->m);
      c->wait_key = true;
    }
    SendJson(c, json{{"ev", "joined"}, {"host", false}, {"room", RoomJson(r)}});
    SendRoom(r);
    SendJson(r.host, json{{"ev", "needkey"}});
    Log("[co-op] " + c->name + " joined " + r.host->name);
    BroadcastLobby();
  } else if (op == "leave") {
    LeaveLocked(c, "");
    BroadcastLobby();
  } else if (op == "kick") {
    auto it = g_rooms.find(c->room);
    if (it == g_rooms.end() || it->second.host != c || !it->second.guest) return;
    LeaveLocked(ConnPtr(it->second.guest), "The host removed you from the room.");
    BroadcastLobby();
  } else if (op == "chat") {
    auto now = Clock::now();
    c->tokens = std::min(6.0, c->tokens + std::chrono::duration<double>(now - c->token_time).count());
    c->token_time = now;
    if (c->tokens < 1) {
      SendJson(c, json{{"ev", "error"}, {"text", "Slow down a little."}});
      return;
    }
    c->tokens -= 1;
    std::string text = Clean(Str(j, "text"), 240);
    if (text.empty()) return;
    auto it = g_rooms.find(c->room);
    const bool in_room = it != g_rooms.end();
    json m{{"ev", "chat"}, {"from", c->name}, {"text", text}, {"scope", in_room ? "room" : "lobby"}};
    if (in_room) {
      SendJson(it->second.host, m);
      SendJson(it->second.guest, m);
    } else {
      for (auto& [id, o] : g_conns)
        if (!o->room) SendJson(o, m);
    }
  }
}

static void Relay(const ConnPtr& c, uint8_t type, const std::string& payload) {
  std::lock_guard<std::mutex> lk(g_mx);
  auto it = g_rooms.find(c->room);
  // Nobody on the other side: answer the ping ourselves, so that a player who
  // waits alone still hears from the server (and does not think it is gone).
  if (type == kPing && (it == g_rooms.end() || !it->second.guest)) {
    Send(c, kPong, payload);
    return;
  }
  if (it == g_rooms.end()) return;
  Room& r = it->second;
  const bool from_host = r.host == c;
  // Only the host sends video, audio and rumble; only the guest sends its pad.
  if (from_host ? type == kPad : (type == kVideo || type == kAudio || type == kRumble)) return;
  const ConnPtr& to = from_host ? r.guest : r.host;
  if (to && !Send(to, type, payload)) SendJson(c, json{{"ev", "needkey"}, {"slow", true}});
}

static void Writer(ConnPtr c) {
  for (;;) {
    std::string out;
    {
      std::unique_lock<std::mutex> lk(c->m);
      c->cv.wait(lk, [&] { return c->closed || !c->q.empty(); });
      if (c->closed) break;
      out = std::move(c->q.front());
      c->q.pop_front();
    }
    size_t sent = 0;
    while (sent < out.size()) {
      int n = send(c->s, out.data() + sent, int(out.size() - sent), kSendFlags);
      if (n <= 0) break;
      sent += n;
    }
    std::lock_guard<std::mutex> lk(c->m);
    c->qbytes -= out.size();
    if (sent < out.size()) c->closed = true;
    if (c->closed) break;
  }
  shutdown(c->s, 2);  // wakes the reader up
}

// Takes over a connection that started with kMagic. `data` = bytes already read.
static void Serve(sock_t s, std::string data) {
  data.erase(0, std::strlen(kMagic));
  auto c = std::make_shared<Conn>();
  c->s = s;
  int one = 1;
  setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof(one));
  int sndbuf = 128 * 1024;  // small: a slow player shows up in our queue quickly
  setsockopt(s, SOL_SOCKET, SO_SNDBUF, (const char*)&sndbuf, sizeof(sndbuf));
#ifdef _WIN32
  DWORD tv = 20000;
#else
  timeval tv{20, 0};
#endif
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
  {
    std::lock_guard<std::mutex> lk(g_mx);
    if (g_conns.size() >= kMaxConns) {
      CLOSESOCK(s);
      return;
    }
    c->id = g_next++;
    g_conns[c->id] = c;
  }
  std::thread writer(Writer, c);
  std::vector<char> buf(64 * 1024);
  bool ok = true;
  size_t second_bytes = 0;
  auto second = Clock::now();
  while (ok) {
    size_t off = 0;
    while (data.size() - off >= 5) {
      uint32_t n = 0;
      for (int i = 0; i < 4; ++i) n |= uint32_t(uint8_t(data[off + i])) << (8 * i);
      if (n > kMaxPacket) {
        ok = false;
        break;
      }
      if (data.size() - off < 5 + size_t(n)) break;
      uint8_t type = uint8_t(data[off + 4]);
      std::string payload = data.substr(off + 5, n);
      off += 5 + size_t(n);
      if (type == kJson) {
        if (payload.size() <= 4096) OnJson(c, payload);
      } else if (type >= kVideo && type <= kPong) {
        Relay(c, type, payload);
      }
    }
    data.erase(0, off);
    if (!ok) break;
    int n = recv(s, buf.data(), int(buf.size()), 0);
    if (n <= 0) break;
    data.append(buf.data(), size_t(n));
    second_bytes += size_t(n);
    if (Clock::now() - second >= std::chrono::seconds(1)) {
      if (second_bytes > 3 * kMaxBytesPerSecond) break;  // some slack for bursts
      second_bytes = 0;
      second = Clock::now();
    }
  }
  {
    std::lock_guard<std::mutex> lk(g_mx);
    LeaveLocked(c, "");
    g_conns.erase(c->id);
    BroadcastLobby();
  }
  {
    std::lock_guard<std::mutex> lk(c->m);
    c->closed = true;
  }
  c->cv.notify_one();
  shutdown(s, 2);
  writer.join();
  CLOSESOCK(s);
}

}  // namespace coop
