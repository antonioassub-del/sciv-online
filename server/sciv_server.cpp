// SCIV Online - matchmaking server for Soulcalibur IV (PC/ReXGlue).
//
// Implements the subset of the Xenia-WebServices API that the runtime uses:
//   GET    /                                   -> status + open sessions (text)
//   GET    /whoami                             -> {"address": "<client ip>"}
//   GET    /status                             -> players online + sessions (launcher)
//   POST   /players                            -> registers a player
//   POST   /title/{tid}/sessions               -> creates a session (host)
//   POST   /title/{tid}/sessions/search        -> searches open sessions
//   GET    /title/{tid}/sessions/{id}          -> session details
//   GET    /title/{tid}/sessions/{id}/details  -> same
//   POST   /title/{tid}/sessions/{id}/join     -> players join
//   POST   /title/{tid}/sessions/{id}/leave    -> players leave
//   POST   /title/{tid}/sessions/{id}/modify   -> changes flags/slots
//   POST   /title/{tid}/sessions/{id}/heartbeat-> keeps the session alive
//   DELETE /title/{tid}/sessions/{id}          -> deletes a session
//
// No database: everything lives in memory. Idle sessions expire.
// Usage: sciv-server [port]   (default 36000)

#ifdef _WIN32
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#define JSON_NOEXCEPTION
#include "json.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
typedef SOCKET sock_t;
#define CLOSESOCK closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <netinet/tcp.h>
#include <unistd.h>
typedef int sock_t;
#define INVALID_SOCKET (-1)
#define CLOSESOCK close
#endif

using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

static constexpr int kSessionTimeoutSec = 15 * 60;  // idle -> expires

enum Flags : uint32_t {
  HOST = 0x01,
  PRESENCE = 0x02,
  STATS = 0x04,
  MATCHMAKING = 0x08,
};

struct Player {
  std::string xuid, gamertag, host_address, mac_address;
  Clock::time_point last_seen = Clock::now();
};

static constexpr int kPlayerOnlineSec = 10 * 60;  // "online" = seen in the last 10 min

struct Session {
  std::string title_id, id, xuid, gamertag;
  std::string host_address, local_address, mac_address;
  uint32_t flags = 0, port = 0;
  uint32_t public_slots = 0, private_slots = 0;
  std::map<std::string, bool> members;  // xuid -> private?
  Clock::time_point last_activity = Clock::now();
  std::time_t created = std::time(nullptr);

  uint32_t FilledPublic() const {
    uint32_t n = 0;
    for (auto& m : members) n += !m.second;
    return std::min(n, public_slots);
  }
  uint32_t FilledPrivate() const {
    uint32_t n = 0;
    for (auto& m : members) n += m.second;
    return std::min(n, private_slots);
  }
  uint32_t OpenPublic() const { return public_slots - FilledPublic(); }
  uint32_t OpenPrivate() const { return private_slots - FilledPrivate(); }

  json ToJson() const {
    return json{{"id", id},
                {"xuid", xuid},
                {"gamertag", gamertag},
                {"flags", flags},
                {"hostAddress", host_address},
                {"localAddress", local_address},
                {"macAddress", mac_address},
                {"port", port},
                {"publicSlotsCount", public_slots},
                {"privateSlotsCount", private_slots},
                {"openPublicSlotsCount", OpenPublic()},
                {"openPrivateSlotsCount", OpenPrivate()},
                {"filledPublicSlotsCount", FilledPublic()},
                {"filledPrivateSlotsCount", FilledPrivate()}};
  }
};

static std::mutex g_mutex;
static std::map<std::string, Player> g_players;    // xuid -> player
static std::map<std::string, Session> g_sessions;  // title/id -> session

static std::string Lower(std::string s) {
  for (auto& c : s) c = (char)tolower((unsigned char)c);
  return s;
}
static std::string Upper(std::string s) {
  for (auto& c : s) c = (char)toupper((unsigned char)c);
  return s;
}
static bool IsHex(const std::string& s, size_t len) {
  if (s.size() != len) return false;
  for (char c : s)
    if (!isxdigit((unsigned char)c)) return false;
  return true;
}
static std::string Str(const json& j, const char* k) {
  if (j.is_object() && j.contains(k) && j[k].is_string()) return j[k].get<std::string>();
  return {};
}
static uint32_t U32(const json& j, const char* k, uint32_t def = 0) {
  if (j.is_object() && j.contains(k) && j[k].is_number()) return j[k].get<uint32_t>();
  return def;
}
static std::vector<std::string> StrArray(const json& j, const char* k) {
  std::vector<std::string> out;
  if (j.is_object() && j.contains(k) && j[k].is_array())
    for (auto& v : j[k])
      if (v.is_string()) out.push_back(Upper(v.get<std::string>()));
  return out;
}

static void Log(const std::string& msg) {
  std::time_t t = std::time(nullptr);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%H:%M:%S", std::localtime(&t));
  std::printf("[%s] %s\n", buf, msg.c_str());
  std::fflush(stdout);
}

static void Seen(const std::string& xuid) {
  auto it = g_players.find(xuid);
  if (it != g_players.end()) it->second.last_seen = Clock::now();
}

static void ExpireSessions() {
  auto now = Clock::now();
  for (auto it = g_sessions.begin(); it != g_sessions.end();) {
    auto idle = std::chrono::duration_cast<std::chrono::seconds>(now - it->second.last_activity);
    if (idle.count() > kSessionTimeoutSec) {
      Log("Session expired: " + it->second.id);
      it = g_sessions.erase(it);
    } else {
      ++it;
    }
  }
}

struct Response {
  int status = 200;
  std::string body;
  std::string content_type = "application/json";
};

static Response JsonResp(int status, const json& j) { return {status, j.dump()}; }
static Response Error(int status, const std::string& msg) {
  Log("ERROR " + std::to_string(status) + ": " + msg);
  return JsonResp(status, json{{"statusCode", status}, {"message", msg}});
}

static std::vector<std::string> SplitPath(const std::string& path) {
  std::vector<std::string> parts;
  std::string cur;
  for (char c : path) {
    if (c == '?') break;
    if (c == '/') {
      if (!cur.empty()) parts.push_back(cur);
      cur.clear();
    } else {
      cur += c;
    }
  }
  if (!cur.empty()) parts.push_back(cur);
  return parts;
}

#if defined(MSG_NOSIGNAL)
static constexpr int kSendFlags = MSG_NOSIGNAL;
#else
static constexpr int kSendFlags = 0;
#endif
#include "coop_hub.h"

static Response Handle(const std::string& method, const std::string& path,
                       const std::string& body, const std::string& client_ip) {
  std::lock_guard<std::mutex> lock(g_mutex);
  ExpireSessions();

  auto parts = SplitPath(path);
  json req = body.empty() ? json::object() : json::parse(body, nullptr, false);
  if (req.is_discarded()) return Error(400, "invalid JSON");

  // GET / -> status
  if (parts.empty() && method == "GET") {
    std::ostringstream ss;
    ss << "SCIV Online - matchmaking server\n\n";
    ss << "Registered players: " << g_players.size() << "\n";
    ss << "Open sessions: " << g_sessions.size() << "\n\n";
    for (auto& [k, s] : g_sessions) {
      // No IP addresses here: this page is public.
      ss << "  host=" << s.gamertag << "  flags=0x" << std::hex << s.flags << std::dec
         << "  public slots "
         << s.FilledPublic() << "/" << s.public_slots << "\n";
    }
    Response r{200, ss.str(), "text/plain; charset=utf-8"};
    return r;
  }

  // GET /status  (launcher: who is online and open matches)
  if (parts.size() == 1 && parts[0] == "status" && method == "GET") {
    auto now = Clock::now();
    json players = json::array();
    for (auto& [x, p] : g_players) {
      auto ago = std::chrono::duration_cast<std::chrono::seconds>(now - p.last_seen).count();
      if (ago > kPlayerOnlineSec) continue;
      bool hosting = false;
      for (auto& [k, s] : g_sessions) hosting |= (s.xuid == x);
      players.push_back(json{{"gamertag", p.gamertag}, {"xuid", p.xuid},
                             {"lastSeenSeconds", ago}, {"hosting", hosting}});
    }
    // Public list: no IP addresses or ports. The game only receives the host
    // address through session search, at the moment it joins a match.
    json sessions = json::array();
    for (auto& [k, s] : g_sessions)
      sessions.push_back(json{{"gamertag", s.gamertag},
                              {"publicSlotsCount", s.public_slots},
                              {"filledPublicSlotsCount", s.FilledPublic()}});
    return JsonResp(200, json{{"server", "SCIV Online"},
                              {"players", players},
                              {"sessions", sessions}});
  }

  // GET /coop  (launcher: open Tower co-op rooms)
  if (parts.size() == 1 && parts[0] == "coop" && method == "GET") {
    return {200, json{{"rooms", coop::Rooms()}}.dump(-1, ' ', false, json::error_handler_t::replace)};
  }

  // GET /whoami
  if (parts.size() == 1 && parts[0] == "whoami" && method == "GET") {
    return JsonResp(200, json{{"address", client_ip}});
  }

  // POST /players
  if (parts.size() == 1 && parts[0] == "players" && method == "POST") {
    Player p;
    p.xuid = Upper(Str(req, "xuid"));
    p.gamertag = Str(req, "gamertag");
    p.host_address = Str(req, "hostAddress");
    p.mac_address = Upper(Str(req, "macAddress"));
    if (!IsHex(p.xuid, 16)) return Error(400, "invalid xuid: " + p.xuid);
    if (p.host_address.empty()) p.host_address = client_ip;
    p.last_seen = Clock::now();
    g_players[p.xuid] = p;
    Log("Player registered: " + p.gamertag + " xuid=" + p.xuid + " ip=" + p.host_address);
    return JsonResp(201, json::object());
  }

  // /title/{tid}/sessions...
  if (parts.size() >= 3 && parts[0] == "title" && parts[2] == "sessions") {
    const std::string tid = Upper(parts[1]);

    // POST /title/{tid}/sessions  (create)
    if (parts.size() == 3 && method == "POST") {
      Session s;
      s.title_id = tid;
      s.id = Lower(Str(req, "sessionId"));
      s.xuid = Upper(Str(req, "xuid"));
      s.flags = U32(req, "flags");
      s.host_address = Str(req, "hostAddress");
      s.local_address = Str(req, "localAddress");
      s.mac_address = Upper(Str(req, "macAddress"));
      s.port = U32(req, "port");
      s.public_slots = U32(req, "publicSlotsCount");
      s.private_slots = U32(req, "privateSlotsCount");
      if (!IsHex(s.id, 16)) return Error(400, "invalid sessionId: " + s.id);

      if (!(s.flags & HOST)) {
        // Client "creating" its local copy of a session it is about to join: nothing to do.
        Log("Client preparing to join session " + s.id);
        return JsonResp(201, json::object());
      }

      auto pit = g_players.find(s.xuid);
      if (pit == g_players.end()) return Error(403, "Player not registered: " + s.xuid);
      s.gamertag = pit->second.gamertag;
      if (s.host_address.empty()) s.host_address = client_ip;

      // One session per host: removes older sessions from the same xuid (e.g. game closed without deleting).
      for (auto it = g_sessions.begin(); it != g_sessions.end();) {
        if (it->second.xuid == s.xuid && it->second.title_id == tid) {
          Log("Removing old session from the same host: " + it->second.id);
          it = g_sessions.erase(it);
        } else {
          ++it;
        }
      }

      Seen(s.xuid);
      g_sessions[tid + "/" + s.id] = s;
      Log("Session created: " + s.id + " host=" + s.gamertag + " " + s.host_address + ":" +
          std::to_string(s.port) + " slots=" + std::to_string(s.public_slots) + "+" +
          std::to_string(s.private_slots));
      return JsonResp(201, json::object());
    }

    // POST /title/{tid}/sessions/search
    if (parts.size() == 4 && parts[3] == "search" && method == "POST") {
      const std::string searcher = Upper(Str(req, "searcher_xuid"));
      Seen(searcher);
      const uint32_t max_results = U32(req, "resultsCount", 20);
      const uint32_t num_users = U32(req, "numUsers", 1);
      json arr = json::array();
      for (auto& [k, s] : g_sessions) {
        if (s.title_id != tid) continue;
        if (!searcher.empty() && s.xuid == searcher) continue;
        if (!(s.flags & MATCHMAKING)) continue;
        if (s.public_slots == 0) continue;
        if (s.OpenPublic() < std::max<uint32_t>(num_users, 1) && s.OpenPrivate() < num_users)
          continue;
        arr.push_back(s.ToJson());
        if (arr.size() >= max_results) break;
      }
      Log("Search by " + (searcher.empty() ? std::string("?") : searcher) + ": " +
          std::to_string(arr.size()) + " session(s)");
      return JsonResp(201, arr);
    }

    if (parts.size() >= 4) {
      const std::string key = tid + "/" + Lower(parts[3]);
      auto it = g_sessions.find(key);

      // GET /title/{tid}/sessions/{id}[/details]
      if (method == "GET" && (parts.size() == 4 || (parts.size() == 5 && parts[4] == "details"))) {
        if (it == g_sessions.end()) return Error(404, "Session not found: " + parts[3]);
        return JsonResp(200, it->second.ToJson());
      }

      // DELETE /title/{tid}/sessions/{id}
      if (method == "DELETE" && parts.size() == 4) {
        if (it != g_sessions.end()) {
          Log("Session deleted: " + it->second.id);
          g_sessions.erase(it);
        }
        return JsonResp(200, json::object());
      }

      if (method == "POST" && parts.size() == 5) {
        const std::string action = parts[4];
        if (it == g_sessions.end()) return Error(404, "Session not found: " + parts[3]);
        Session& s = it->second;
        s.last_activity = Clock::now();
        Seen(s.xuid);

        if (action == "join" || action == "prejoin") {
          auto xuids = StrArray(req, "xuids");
          std::vector<bool> priv;
          if (req.contains("privateSlots") && req["privateSlots"].is_array())
            for (auto& v : req["privateSlots"]) priv.push_back(v.is_boolean() && v.get<bool>());
          if (action == "join") {
            for (size_t i = 0; i < xuids.size(); i++) {
              s.members[xuids[i]] = i < priv.size() ? priv[i] : false;
              Log("Joined session " + s.id + ": " + xuids[i]);
            }
          }
          return JsonResp(201, json::object());
        }
        if (action == "leave") {
          for (auto& x : StrArray(req, "xuids")) {
            s.members.erase(x);
            Log("Left session " + s.id + ": " + x);
          }
          return JsonResp(201, json::object());
        }
        if (action == "modify") {
          s.flags = U32(req, "flags", s.flags);
          s.public_slots = U32(req, "publicSlotsCount", s.public_slots);
          s.private_slots = U32(req, "privateSlotsCount", s.private_slots);
          Log("Session modified: " + s.id);
          return JsonResp(201, json::object());
        }
        if (action == "heartbeat") {
          return JsonResp(201, json::object());
        }
      }
    }
  }

  return Error(404, "Unknown route: " + method + " " + path);
}

static const char* StatusText(int s) {
  switch (s) {
    case 200: return "OK";
    case 201: return "Created";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    default: return "Error";
  }
}

// Connections open per address, so that one computer cannot use up the server.
// Loopback is not limited: it is the owner, or a proxy in front of us.
constexpr int kMaxPerIp = 24, kMaxClients = 1000;
static std::mutex g_open_mutex;
static std::map<std::string, int> g_open;
static int g_open_total = 0;
struct OpenSlot {
  std::string ip;
  bool ok = false;
  explicit OpenSlot(const std::string& addr) : ip(addr) {
    std::lock_guard<std::mutex> lk(g_open_mutex);
    int& n = g_open[ip];
    ok = g_open_total < kMaxClients && (n < kMaxPerIp || ip == "127.0.0.1");
    ++n;
    ++g_open_total;
  }
  ~OpenSlot() {
    std::lock_guard<std::mutex> lk(g_open_mutex);
    --g_open_total;
    if (--g_open[ip] == 0) g_open.erase(ip);
  }
};

static void ServeClient(sock_t c, std::string client_ip) {
  const OpenSlot slot(client_ip);
  if (!slot.ok) {
    CLOSESOCK(c);
    return;
  }
#ifdef _WIN32
  DWORD tv = 10000;
#else
  timeval tv{10, 0};
#endif
  setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
  setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof(tv));
  std::string data;
  char buf[4096];
  size_t header_end = std::string::npos;
  size_t content_length = 0;
  // Reads headers + body (Content-Length).
  while (true) {
    int n = recv(c, buf, sizeof(buf), 0);
    if (n <= 0) break;
    data.append(buf, n);
    // Tower co-op: a persistent connection from the game, not HTTP.
    if (data.rfind(coop::kMagic, 0) == 0) {
      coop::Serve(c, std::move(data));
      return;
    }
    if (header_end == std::string::npos) {
      header_end = data.find("\r\n\r\n");
      if (header_end != std::string::npos) {
        std::string headers = Lower(data.substr(0, header_end));
        auto p = headers.find("content-length:");
        if (p != std::string::npos) content_length = std::strtoul(headers.c_str() + p + 15, nullptr, 10);
      }
    }
    if (header_end != std::string::npos && data.size() >= header_end + 4 + content_length) break;
    if (data.size() > (1 << 20)) break;
  }
  if (header_end == std::string::npos) {
    CLOSESOCK(c);
    return;
  }
  std::istringstream first(data.substr(0, data.find("\r\n")));
  std::string method, path;
  first >> method >> path;
  std::string body = data.substr(header_end + 4, content_length);

  // Behind a proxy/tunnel on this machine: honours X-Forwarded-For. From anybody
  // else it would let a player register with somebody else's address.
  if (client_ip == "127.0.0.1") {
    std::string headers = data.substr(0, header_end);
    std::string lh = Lower(headers);
    auto p = lh.find("x-forwarded-for:");
    if (p != std::string::npos) {
      auto e = lh.find("\r\n", p);
      std::string v = headers.substr(p + 16, e - (p + 16));
      v = v.substr(0, v.find(','));
      v.erase(0, v.find_first_not_of(" \t"));
      v.erase(v.find_last_not_of(" \t") + 1);
      if (!v.empty()) client_ip = v;
    }
  }

  Response r = Handle(method, path, body, client_ip);
  if (path != "/whoami") Log(client_ip + " " + method + " " + path + " -> " + std::to_string(r.status));

  std::string out = "HTTP/1.1 " + std::to_string(r.status) + " " + StatusText(r.status) + "\r\n" +
                    "Content-Type: " + r.content_type + "\r\n" +
                    "Content-Length: " + std::to_string(r.body.size()) + "\r\n" +
                    "Connection: close\r\n\r\n" + r.body;
  size_t sent = 0;
  while (sent < out.size()) {
    int n = send(c, out.data() + sent, (int)(out.size() - sent), kSendFlags);
    if (n <= 0) break;
    sent += n;
  }
  CLOSESOCK(c);
}

int main(int argc, char** argv) {
  int port = argc > 1 ? std::atoi(argv[1]) : 36000;
#ifdef _WIN32
  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
  sock_t s = socket(AF_INET, SOCK_STREAM, 0);
  int yes = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons((uint16_t)port);
  if (bind(s, (sockaddr*)&addr, sizeof(addr)) != 0) {
    std::printf("ERROR: could not use port %d (already in use?)\n", port);
    return 1;
  }
  listen(s, 64);
  Log("SCIV Online - server running on port " + std::to_string(port));
  Log("Open in the browser: http://127.0.0.1:" + std::to_string(port) + "/");

  while (true) {
    sockaddr_in caddr{};
#ifdef _WIN32
    int clen = sizeof(caddr);
#else
    socklen_t clen = sizeof(caddr);
#endif
    sock_t c = accept(s, (sockaddr*)&caddr, &clen);
    if (c == INVALID_SOCKET) continue;
    char ip[64] = {};
    inet_ntop(AF_INET, &caddr.sin_addr, ip, sizeof(ip));
    std::thread(ServeClient, c, std::string(ip)).detach();
  }
}
