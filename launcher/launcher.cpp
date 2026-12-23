// SCIV Online Launcher - interface (Dear ImGui).
//
// Lives in the game folder (next to sciv.exe). Tabs:
//   Play         - starts the game (and the local server, if ticked)
//   Online       - name, server, players online and open matches
//   Updates      - downloads the new version from GitHub and rebuilds
//   Characters   - (coming soon) share created characters
//   Tower Co-op  - Tower of Lost Souls with a friend (two controllers / Parsec)

#include "launcher.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#include "imgui.h"
#include "platform.h"

#define JSON_NOEXCEPTION
#include "json.hpp"

using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

namespace {

// ---------------------------------------------------------------- colours
const ImVec4 kGold(0.93f, 0.76f, 0.38f, 1.0f);
const ImVec4 kGoldDim(0.66f, 0.53f, 0.27f, 1.0f);
const ImVec4 kRed(0.55f, 0.08f, 0.10f, 1.0f);
const ImVec4 kRedHover(0.70f, 0.12f, 0.14f, 1.0f);
const ImVec4 kGreen(0.35f, 0.80f, 0.40f, 1.0f);
const ImVec4 kGrey(0.60f, 0.60f, 0.62f, 1.0f);
const ImVec4 kWarn(0.95f, 0.65f, 0.25f, 1.0f);

// ---------------------------------------------------------------- platform names
#if defined(_WIN32)
constexpr const char* kGameExe = "sciv.exe";
constexpr const char* kServerExe = "sciv-server.exe";
constexpr const char* kInstaller = "INSTALL-SCIV-ONLINE.bat";
constexpr char kSep = '\\';
#else
constexpr const char* kGameExe = "sciv";
constexpr const char* kServerExe = "sciv-server";
constexpr const char* kInstaller = "install-sciv-online.sh";
constexpr char kSep = '/';
#endif

std::string Trim(std::string s) {
  const char* ws = " \t\r\n\"";
  s.erase(0, s.find_first_not_of(ws));
  s.erase(s.find_last_not_of(ws) + 1);
  return s;
}

std::string Join(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  char last = a.back();
  return (last == '\\' || last == '/') ? a + b : a + kSep + b;
}

// ---------------------------------------------------------------- sciv.toml
// Reads/writes only the online keys, keeping the rest of the file.
std::string TomlGet(const std::string& text, const std::string& key) {
  size_t pos = 0;
  while (pos < text.size()) {
    size_t end = text.find('\n', pos);
    if (end == std::string::npos) end = text.size();
    std::string line = Trim(text.substr(pos, end - pos));
    if (line.rfind(key, 0) == 0) {
      size_t eq = line.find('=');
      if (eq != std::string::npos && Trim(line.substr(key.size(), eq - key.size())).empty()) {
        return Trim(line.substr(eq + 1));
      }
    }
    pos = end + 1;
  }
  return {};
}

std::string TomlSet(const std::string& text, const std::string& key, const std::string& value) {
  std::string out;
  bool done = false;
  size_t pos = 0;
  const std::string newline = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
  while (pos < text.size()) {
    size_t end = text.find('\n', pos);
    if (end == std::string::npos) end = text.size();
    std::string raw = text.substr(pos, end - pos);
    if (!raw.empty() && raw.back() == '\r') raw.pop_back();
    std::string line = Trim(raw);
    bool match = false;
    if (line.rfind(key, 0) == 0) {
      size_t eq = line.find('=');
      match = eq != std::string::npos && Trim(line.substr(key.size(), eq - key.size())).empty();
    }
    if (match) {
      if (!done) out += key + " = \"" + value + "\"" + newline;
      done = true;
    } else {
      out += raw + newline;
    }
    pos = end + 1;
  }
  if (!done) out += key + " = \"" + value + "\"" + newline;
  return out;
}

// ---------------------------------------------------------------- state
struct Player {
  std::string gamertag;
  int seconds = 0;
  bool hosting = false;
};
struct SessionRow {
  std::string host, address;
  int filled = 0, slots = 0;
};
struct CoopRoom {
  int id = 0;
  std::string title, host, guest, floor, note, fighters;
  bool full = false;
};

struct ServerStatus {
  bool ok = false;
  int ms = 0;
  std::vector<Player> players;
  std::vector<SessionRow> sessions;
  std::vector<CoopRoom> rooms;
  Clock::time_point when{};
};

struct State {
  std::string game_dir, work_dir;
  bool game_installed = false;
  std::string installed_version, remote_version, repo_url;

  char server[128] = "127.0.0.1:36000";
  char gamertag[32] = "";
  bool host_server = false;
  bool settings_dirty = false;
  std::string save_msg;

  std::unique_ptr<plat::Process> game, server_proc;

  std::mutex status_mutex;
  ServerStatus status;
  std::atomic<bool> quit{false};
  std::thread poller;

  // Update
  std::mutex upd_mutex;
  std::deque<std::string> upd_log;
  std::string upd_stage;
  std::atomic<bool> upd_running{false};
  std::atomic<float> upd_download{0.f};
  std::atomic<int> upd_result{-1};  // -1 none, 0 ok, >0 error
  std::thread upd_thread;
  bool checking = false;
  std::string check_msg;

  LauncherFonts fonts;
};

State* g = nullptr;

void LoadSettings() {
  std::string toml = plat::ReadFile(Join(g->game_dir, "sciv.toml"));
  std::string server = TomlGet(toml, "online_server");
  std::string tag = TomlGet(toml, "online_gamertag");
  if (!server.empty()) std::snprintf(g->server, sizeof(g->server), "%s", server.c_str());
  std::snprintf(g->gamertag, sizeof(g->gamertag), "%s", tag.c_str());
  g->installed_version = Trim(plat::ReadFile(Join(g->work_dir, "installed-version.txt")));
  g->repo_url = Trim(plat::ReadFile(Join(g->work_dir, "repo-url.txt")));
  g->game_installed = plat::FileExists(Join(g->game_dir, kGameExe));
}

void SaveSettings() {
  std::string path = Join(g->game_dir, "sciv.toml");
  std::string toml = plat::ReadFile(path);
  toml = TomlSet(toml, "online_server", Trim(g->server));
  toml = TomlSet(toml, "online_gamertag", Trim(g->gamertag));
  g->save_msg = plat::WriteFile(path, toml) ? "Saved." : "Could not save sciv.toml.";
  g->settings_dirty = false;
}

// "owner/repo" from https://github.com/owner/repo(.git)
std::string RepoSlug() {
  std::string u = g->repo_url;
  const std::string host = "github.com/";
  size_t p = u.find(host);
  if (p == std::string::npos) return {};
  u = u.substr(p + host.size());
  if (u.size() > 4 && u.compare(u.size() - 4, 4, ".git") == 0) u.resize(u.size() - 4);
  while (!u.empty() && u.back() == '/') u.pop_back();
  return u;
}

// ---------------------------------------------------------------- server
void PollLoop() {
  while (!g->quit) {
    std::string server;
    {
      std::lock_guard<std::mutex> lock(g->status_mutex);
      server = Trim(g->server);
    }
    ServerStatus st;
    plat::HttpResult r = plat::HttpGet("http://" + server + "/status", 2500);
    st.ok = r.status == 200;
    st.ms = r.ms;
    st.when = Clock::now();
    if (st.ok) {
      json j = json::parse(r.body, nullptr, false);
      if (j.is_object() && j.contains("players") && j["players"].is_array()) {
        for (auto& p : j["players"]) {
          if (!p.is_object()) continue;
          Player pl;
          pl.gamertag = p.value("gamertag", std::string("?"));
          pl.seconds = p.value("lastSeenSeconds", 0);
          pl.hosting = p.value("hosting", false);
          st.players.push_back(pl);
        }
      }
      if (j.is_object() && j.contains("sessions") && j["sessions"].is_array()) {
        for (auto& s : j["sessions"]) {
          if (!s.is_object()) continue;
          SessionRow row;
          row.host = s.value("gamertag", std::string("?"));
          row.address = s.value("hostAddress", std::string());
          row.slots = s.value("publicSlotsCount", 0);
          row.filled = s.value("filledPublicSlotsCount", 0);
          st.sessions.push_back(row);
        }
      }
    }
    // Open Tower co-op rooms (older servers answer 404: no rooms then).
    if (st.ok) {
      plat::HttpResult c = plat::HttpGet("http://" + server + "/coop", 2500);
      json j = c.status == 200 ? json::parse(c.body, nullptr, false) : json();
      if (j.is_object() && j.contains("rooms") && j["rooms"].is_array()) {
        for (auto& o : j["rooms"]) {
          if (!o.is_object()) continue;
          CoopRoom room;
          room.id = o.value("id", 0);
          room.title = o.value("title", std::string());
          room.host = o.value("host", std::string("?"));
          room.guest = o.value("guest", std::string());
          room.floor = o.value("floor", std::string());
          room.note = o.value("note", std::string());
          room.full = o.value("full", false);
          if (o.contains("fighters") && o["fighters"].is_array())
            for (auto& f : o["fighters"])
              if (f.is_string()) room.fighters += (room.fighters.empty() ? "" : "  +  ") + f.get<std::string>();
          st.rooms.push_back(room);
        }
      }
    }
    {
      std::lock_guard<std::mutex> lock(g->status_mutex);
      g->status = st;
    }
    for (int i = 0; i < 40 && !g->quit; i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

bool LocalServerRunning() { return g->server_proc && g->server_proc->Running(); }

void StartLocalServer() {
  if (LocalServerRunning()) return;
  std::string exe = Join(g->game_dir, kServerExe);
  if (!plat::FileExists(exe)) return;
  g->server_proc = plat::Start("\"" + exe + "\" 36000", g->game_dir, true, false);
}

void StopLocalServer() {
  if (g->server_proc) g->server_proc->Kill();
  g->server_proc.reset();
}

bool GameRunning() { return g->game && g->game->Running(); }

void PlayGame(bool coop = false, bool lobby = false, int join_room = 0) {
  if (GameRunning()) return;
  if (g->settings_dirty) SaveSettings();
  if (g->host_server && !coop) StartLocalServer();
  // The game reads SCIV_COOP at start: Tower co-op already on.
  plat::SetEnv("SCIV_COOP", coop ? "1" : "");
  // Online Tower co-op: open the lobby, or go straight into a room.
  plat::SetEnv("SCIV_COOP_LOBBY", lobby ? "1" : "");
  plat::SetEnv("SCIV_COOP_JOIN", join_room ? std::to_string(join_room) : "");
  g->game = plat::Start("\"" + Join(g->game_dir, kGameExe) + "\"", g->game_dir, false, false);
  for (const char* v : {"SCIV_COOP", "SCIV_COOP_LOBBY", "SCIV_COOP_JOIN"}) plat::SetEnv(v, "");
}

// ---------------------------------------------------------------- update
void UpdLog(const std::string& line) {
  std::lock_guard<std::mutex> lock(g->upd_mutex);
  g->upd_log.push_back(line);
  while (g->upd_log.size() > 400) g->upd_log.pop_front();
  if (line.rfind("[", 0) == 0 && line.find("/4]") != std::string::npos) g->upd_stage = line;
}

void CheckUpdate() {
  g->checking = true;
  std::string slug = RepoSlug();
  if (slug.empty()) {
    g->check_msg = "Repository not configured (_sciv_online/repo-url.txt).";
    g->checking = false;
    return;
  }
  plat::HttpResult r =
      plat::HttpGet("https://raw.githubusercontent.com/" + slug + "/main/VERSION.txt", 6000);
  if (r.status == 200) {
    g->remote_version = Trim(r.body);
    g->check_msg = g->remote_version == g->installed_version ? "You already have the latest version."
                                                             : "A new version is available!";
  } else {
    g->check_msg = "Could not reach GitHub (status " + std::to_string(r.status) + ").";
  }
  g->checking = false;
}

void UpdateThread() {
  g->upd_result = -1;
  std::string slug = RepoSlug();
  std::string zip = Join(g->work_dir, "update.zip");
  std::string dir = Join(g->work_dir, "update");
  plat::MakeDir(g->work_dir);

  UpdLog("[1/4] Downloading the new version from GitHub...");
  g->upd_download = 0.f;
  if (!plat::HttpDownload("https://codeload.github.com/" + slug + "/zip/refs/heads/main", zip,
                          &g->upd_download)) {
    UpdLog("ERROR: could not download " + slug);
    g->upd_result = 1;
    g->upd_running = false;
    return;
  }
#if defined(_WIN32)
  plat::RunAndWait("cmd /c rmdir /s /q \"" + dir + "\"", g->work_dir);
  const std::string extract = "tar -xf \"" + zip + "\" -C \"" + dir + "\"";
#else
  plat::RunAndWait("rm -rf \"" + dir + "\"", g->work_dir);
  // GNU tar cannot read .zip: use bsdtar, unzip or python, whichever exists.
  const std::string extract = "bsdtar -xf \"" + zip + "\" -C \"" + dir + "\" 2>/dev/null || unzip -q -o \"" +
                              zip + "\" -d \"" + dir + "\" 2>/dev/null || python3 -m zipfile -e \"" + zip +
                              "\" \"" + dir + "\"";
#endif
  plat::MakeDir(dir);
  if (plat::RunAndWait(extract, g->work_dir) != 0) {
    UpdLog("ERROR: could not extract the update.");
    g->upd_result = 2;
    g->upd_running = false;
    return;
  }
  std::string repo = plat::FirstSubdir(dir);
  std::string bat = Join(Join(repo, "installer"), kInstaller);
  if (repo.empty() || !plat::FileExists(bat)) {
    UpdLog("ERROR: the downloaded package has no installer.");
    g->upd_result = 3;
    g->upd_running = false;
    return;
  }

  UpdLog("Rebuilding with the new version (this can take a few minutes)...");
  plat::SetEnv("SCIV_GAME", g->game_dir);
  plat::SetEnv("SCIV_SERVER", Trim(g->server));
  plat::SetEnv("SCIV_GAMERTAG", Trim(g->gamertag));
  plat::SetEnv("SCIV_NOPAUSE", "1");
  #if defined(_WIN32)
  auto proc = plat::Start("cmd /c \"\"" + bat + "\"\"", repo, true, true);
#else
  auto proc = plat::Start("bash \"" + bat + "\"", repo, true, true);
#endif
  if (!proc) {
    UpdLog("ERROR: could not run the installer.");
    g->upd_result = 4;
    g->upd_running = false;
    return;
  }
  std::string line;
  while (proc->Running() || proc->PopLine(line)) {
    while (proc->PopLine(line)) UpdLog(line);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  int code = proc->ExitCode();
  g->installed_version = Trim(plat::ReadFile(Join(g->work_dir, "installed-version.txt")));
  g->game_installed = plat::FileExists(Join(g->game_dir, kGameExe));
  UpdLog(code == 0 ? "Updated! Close and reopen the launcher."
                   : "FAILED (code " + std::to_string(code) + "). See _sciv_online\\install.log");
  g->upd_result = code == 0 ? 0 : 5;
  g->upd_running = false;
}

void StartUpdate() {
  if (g->upd_running) return;
  if (g->upd_thread.joinable()) g->upd_thread.join();
  {
    std::lock_guard<std::mutex> lock(g->upd_mutex);
    g->upd_log.clear();
    g->upd_stage.clear();
  }
  g->upd_running = true;
  g->upd_thread = std::thread(UpdateThread);
}

// ---------------------------------------------------------------- UI helpers
bool BigButton(const char* label, ImVec2 size, bool enabled = true) {
  ImGui::BeginDisabled(!enabled);
  ImGui::PushStyleColor(ImGuiCol_Button, kRed);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kRedHover);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, kGoldDim);
  ImGui::PushFont(g->fonts.bold, 0.0f);
  bool pressed = ImGui::Button(label, size);
  ImGui::PopFont();
  ImGui::PopStyleColor(3);
  ImGui::EndDisabled();
  return pressed;
}

void SectionTitle(const char* text) {
  ImGui::PushFont(g->fonts.bold, 0.0f);
  ImGui::TextColored(kGold, "%s", text);
  ImGui::PopFont();
  ImGui::Separator();
  ImGui::Spacing();
}

void StatusDot(bool ok) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  float r = ImGui::GetTextLineHeight() * 0.3f;
  ImGui::GetWindowDrawList()->AddCircleFilled(
      ImVec2(p.x + r, p.y + ImGui::GetTextLineHeight() * 0.5f), r,
      ImGui::GetColorU32(ok ? kGreen : ImVec4(0.8f, 0.2f, 0.2f, 1.f)));
  ImGui::Dummy(ImVec2(r * 2.5f, ImGui::GetTextLineHeight()));
  ImGui::SameLine();
}

ServerStatus StatusCopy() {
  std::lock_guard<std::mutex> lock(g->status_mutex);
  return g->status;
}

// ---------------------------------------------------------------- tabs
void TabPlay() {
  ImGui::Spacing();
  if (!g->game_installed) {
    ImGui::TextColored(kWarn, "The game is not installed in this folder yet.");
    ImGui::TextWrapped("Run the installer (installer/%s) and pick this folder: %s", kInstaller,
                       g->game_dir.c_str());
    return;
  }
  float w = ImGui::GetContentRegionAvail().x;
  bool running = GameRunning();
  if (BigButton(running ? "GAME RUNNING" : "PLAY", ImVec2(w, 90), !running)) PlayGame();
  ImGui::Spacing();
  if (ImGui::Checkbox("Host the matchmaking server on this PC", &g->host_server)) {
    if (g->host_server) {
      StartLocalServer();
      // This PC's game uses the local server.
      std::lock_guard<std::mutex> lock(g->status_mutex);
      if (std::strncmp(g->server, "127.0.0.1", 9) != 0) {
        std::snprintf(g->server, sizeof(g->server), "127.0.0.1:36000");
        g->settings_dirty = true;
      }
    } else {
      StopLocalServer();
    }
  }
  ImGui::SameLine();
  if (LocalServerRunning()) {
    ImGui::TextColored(kGreen, "(server running)");
  } else if (g->host_server && !plat::FileExists(Join(g->game_dir, kServerExe))) {
    ImGui::TextColored(kWarn, "(%s not found in this folder)", kServerExe);
  } else if (g->host_server) {
    ImGui::TextColored(kWarn, "(did not start - is port 36000 already in use?)");
  } else {
    ImGui::TextColored(kGrey, "(off)");
  }
  if (LocalServerRunning()) {
    ImGui::TextColored(kGrey,
                       "Friends on the same network use this PC's IP:36000. Over the internet, "
                       "forward TCP port 36000 on your router.");
  }
  ImGui::Spacing();
  SectionTitle("How to play online");
  ImGui::BulletText("In the game: Xbox LIVE -> Player Match.");
  ImGui::BulletText("Create match: wait for someone to join your lobby.");
  ImGui::BulletText("Search match: the open matches on the server show up in the list.");
  ImGui::BulletText("Your name and the server are set in the Online tab.");
  ImGui::Spacing();
  ServerStatus st = StatusCopy();
  StatusDot(st.ok);
  if (st.ok) {
    ImGui::Text("Server %s: %d online, %d open match(es), %d ms", g->server,
                (int)st.players.size(), (int)st.sessions.size(), st.ms);
  } else {
    ImGui::TextColored(kGrey, "Server %s is offline", g->server);
  }
}

void TabOnline() {
  ImGui::Spacing();
  SectionTitle("Your account");
  ImGui::SetNextItemWidth(320);
  if (ImGui::InputText("Your online name", g->gamertag, sizeof(g->gamertag))) {
    g->settings_dirty = true;
  }
  ImGui::SameLine();
  ImGui::TextColored(kGrey, "(empty = your Windows user name)");
  ImGui::SetNextItemWidth(320);
  {
    std::lock_guard<std::mutex> lock(g->status_mutex);
    if (ImGui::InputText("Server (address:port)", g->server, sizeof(g->server))) {
      g->settings_dirty = true;
    }
  }
  if (ImGui::Button("Save")) SaveSettings();
  ImGui::SameLine();
  if (ImGui::Button("Use this PC (127.0.0.1)")) {
    std::lock_guard<std::mutex> lock(g->status_mutex);
    std::snprintf(g->server, sizeof(g->server), "127.0.0.1:36000");
    g->settings_dirty = true;
  }
  if (!g->save_msg.empty()) {
    ImGui::SameLine();
    ImGui::TextColored(kGrey, "%s", g->save_msg.c_str());
  }
  if (g->settings_dirty) ImGui::TextColored(kWarn, "Unsaved changes.");

  ImGui::Spacing();
  ServerStatus st = StatusCopy();
  SectionTitle("Server");
  StatusDot(st.ok);
  if (st.ok) {
    ImGui::Text("Connected - %d ms", st.ms);
  } else {
    ImGui::TextColored(kGrey, "No response from %s", g->server);
  }

  ImGui::Spacing();
  ImGui::Columns(2, "online_cols", false);
  ImGui::TextColored(kGold, "Players online (%d)", (int)st.players.size());
  if (ImGui::BeginTable("players", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
    ImGui::TableSetupColumn("Name");
    ImGui::TableSetupColumn("Status");
    ImGui::TableHeadersRow();
    for (auto& p : st.players) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(p.gamertag.c_str());
      ImGui::TableNextColumn();
      if (p.hosting) {
        ImGui::TextColored(kGreen, "waiting for opponent");
      } else {
        ImGui::TextColored(kGrey, p.seconds < 90 ? "online" : "away");
      }
    }
    ImGui::EndTable();
  }
  ImGui::NextColumn();
  ImGui::TextColored(kGold, "Open matches (%d)", (int)st.sessions.size());
  if (ImGui::BeginTable("sessions", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
    ImGui::TableSetupColumn("Host");
    ImGui::TableSetupColumn("Players");
    ImGui::TableHeadersRow();
    for (auto& s : st.sessions) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(s.host.c_str());
      ImGui::TableNextColumn();
      ImGui::Text("%d / %d", s.filled, s.slots);
    }
    ImGui::EndTable();
  }
  ImGui::Columns(1);
  ImGui::Spacing();
  ImGui::TextColored(kGrey, "To join a match: Play -> Xbox LIVE -> Player Match -> search.");
}

void TabUpdates() {
  ImGui::Spacing();
  SectionTitle("Version");
  ImGui::Text("Installed: %s", g->installed_version.empty() ? "(unknown)" : g->installed_version.c_str());
  if (!g->remote_version.empty()) ImGui::Text("On GitHub: %s", g->remote_version.c_str());
  ImGui::Text("Repository: %s", g->repo_url.empty() ? "(not configured)" : g->repo_url.c_str());
  ImGui::Spacing();
  ImGui::BeginDisabled(g->checking || g->upd_running);
  if (ImGui::Button("Check for updates")) {
    std::thread(CheckUpdate).detach();
  }
  ImGui::EndDisabled();
  if (!g->check_msg.empty()) {
    ImGui::SameLine();
    ImGui::TextColored(kGrey, "%s", g->check_msg.c_str());
  }
  ImGui::Spacing();
  bool can_update = !g->upd_running && !GameRunning() && !RepoSlug().empty();
  if (BigButton(g->upd_running ? "UPDATING..." : "UPDATE AND REBUILD", ImVec2(360, 50),
                can_update)) {
    StartUpdate();
  }
  if (GameRunning()) ImGui::TextColored(kWarn, "Close the game to update.");
  ImGui::Spacing();

  std::lock_guard<std::mutex> lock(g->upd_mutex);
  if (g->upd_running || !g->upd_log.empty()) {
    if (!g->upd_stage.empty()) ImGui::TextColored(kGold, "%s", g->upd_stage.c_str());
    float d = g->upd_download;
    if (g->upd_running && d > 0.f && d < 1.f) ImGui::ProgressBar(d, ImVec2(-FLT_MIN, 0), "Downloading");
    if (g->upd_running && (d <= 0.f || d >= 1.f)) {
      ImGui::ProgressBar(-1.0f * (float)ImGui::GetTime(), ImVec2(-FLT_MIN, 0), "Working...");
    }
    ImGui::BeginChild("updlog", ImVec2(0, 0), ImGuiChildFlags_Borders);
    for (auto& l : g->upd_log) ImGui::TextUnformatted(l.c_str());
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 5) ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
  }
}

void TabCoop() {
  ImGui::Spacing();
  if (!g->game_installed) {
    ImGui::TextColored(kWarn, "The game is not installed in this folder yet.");
    return;
  }
  ImGui::TextWrapped("Climb the Tower of Lost Souls with a friend: each player controls one of the "
                     "fighters in your team. When the player in control presses the switch button "
                     "(RB), the fighter that comes in belongs to the other player.");
  ImGui::Spacing();

  const bool running = GameRunning();
  const float w = ImGui::GetContentRegionAvail().x;

  SectionTitle("Online");
  ServerStatus st = StatusCopy();
  StatusDot(st.ok);
  if (st.ok) ImGui::Text("Server online, %d open tower(s)", (int)st.rooms.size());
  else ImGui::Text("Server offline: check the address in the Online tab");
  for (auto& r : st.rooms) {
    ImGui::PushID(r.id);
    const float bw = 110;
    ImGui::Separator();
    ImGui::BeginGroup();
    ImGui::TextUnformatted(r.title.c_str());
    if (!r.fighters.empty()) ImGui::TextUnformatted(r.fighters.c_str());
    std::string sub = "Host: " + r.host;
    if (!r.floor.empty()) sub += "   Floor: " + r.floor;
    if (r.full) sub += "   Partner: " + r.guest;
    ImGui::TextColored(kGrey, "%s", sub.c_str());
    if (!r.note.empty()) ImGui::TextColored(kGrey, "%s", r.note.c_str());
    ImGui::EndGroup();
    ImGui::SameLine(ImGui::GetContentRegionMax().x - bw);
    ImGui::BeginDisabled(running || r.full);
    if (ImGui::Button(r.full ? "Full" : "Join", ImVec2(bw, 0))) PlayGame(false, false, r.id);
    ImGui::EndDisabled();
    ImGui::PopID();
  }
  ImGui::Spacing();
  if (BigButton(running ? "GAME RUNNING" : "PLAY AND OPEN THE LOBBY", ImVec2(w, 64), !running)) PlayGame(false, true);
  ImGui::BulletText("F2 (or L3 + R3) opens the lobby at any time in the game, F1 writes in the chat.");
  ImGui::BulletText("The host opens a room and enters the Tower. The partner sees the host's game and plays in it.");
  ImGui::BulletText("The host's upload matters: 8 Mbit/s or more is best. Quality adjusts by itself.");
  ImGui::Spacing();

  SectionTitle("Two controllers on this PC");
  static double last_check = -10;
  static bool pad[2] = {};
  if (ImGui::GetTime() - last_check > 1.0) {
    last_check = ImGui::GetTime();
    pad[0] = plat::ControllerConnected(0);
    pad[1] = plat::ControllerConnected(1);
  }
  for (int i = 0; i < 2; ++i) {
    StatusDot(pad[i]);
    ImGui::Text("Controller %d: %s", i + 1, pad[i] ? "connected" : "not found");
  }
  ImGui::BeginDisabled(running);
  if (ImGui::Button("Play local co-op", ImVec2(220, 40))) PlayGame(true);
  ImGui::EndDisabled();
  ImGui::Spacing();

  SectionTitle("How to play");
  ImGui::BulletText("Go to Tower of Lost Souls and pick a team of 2 or 3 fighters.");
  ImGui::BulletText("Player 1 (the host) starts with the first fighter.");
  ImGui::BulletText("The 1st fighter is player 1's, the 2nd is the partner's. RB switches, and the turn follows the fighter.");
  ImGui::BulletText("RB does nothing? The number by the blue gauge (bottom left) is how many switches are left: let it refill.");
  ImGui::BulletText("F11 swaps the control by hand if it ever gets out of step.");
  ImGui::TextColored(kGrey, "Keep the switch button on RB (the game's default) in the game options.");
}

void TabComingSoon(const char* title, const char* text) {
  ImGui::Spacing();
  SectionTitle(title);
  ImGui::TextWrapped("%s", text);
  ImGui::Spacing();
  ImGui::TextColored(kGrey, "In development.");
}

void ApplyTheme() {
  ImGuiStyle& s = ImGui::GetStyle();
  s.WindowRounding = 0.f;
  s.FrameRounding = 4.f;
  s.TabRounding = 4.f;
  s.FramePadding = ImVec2(10, 6);
  s.ItemSpacing = ImVec2(10, 8);
  ImVec4* c = s.Colors;
  c[ImGuiCol_WindowBg] = ImVec4(0.06f, 0.05f, 0.07f, 1.f);
  c[ImGuiCol_ChildBg] = ImVec4(0.09f, 0.08f, 0.10f, 1.f);
  c[ImGuiCol_Text] = ImVec4(0.92f, 0.90f, 0.86f, 1.f);
  c[ImGuiCol_Separator] = kGoldDim;
  c[ImGuiCol_Tab] = ImVec4(0.18f, 0.06f, 0.07f, 1.f);
  c[ImGuiCol_TabHovered] = kRedHover;
  c[ImGuiCol_TabSelected] = kRed;
  c[ImGuiCol_FrameBg] = ImVec4(0.15f, 0.13f, 0.15f, 1.f);
  c[ImGuiCol_FrameBgHovered] = ImVec4(0.22f, 0.18f, 0.20f, 1.f);
  c[ImGuiCol_Button] = ImVec4(0.25f, 0.10f, 0.11f, 1.f);
  c[ImGuiCol_ButtonHovered] = kRedHover;
  c[ImGuiCol_ButtonActive] = kGoldDim;
  c[ImGuiCol_CheckMark] = kGold;
  c[ImGuiCol_Header] = ImVec4(0.25f, 0.10f, 0.11f, 1.f);
  c[ImGuiCol_TableHeaderBg] = ImVec4(0.18f, 0.06f, 0.07f, 1.f);
  c[ImGuiCol_TableRowBgAlt] = ImVec4(1.f, 1.f, 1.f, 0.03f);
  c[ImGuiCol_PlotHistogram] = kGold;
}

}  // namespace

void LauncherInit(const LauncherFonts& fonts) {
  g = new State();
  g->fonts = fonts;
  g->game_dir = plat::ExeDir();
  g->work_dir = Join(g->game_dir, "_sciv_online");
  LoadSettings();
  ApplyTheme();
  g->poller = std::thread(PollLoop);
}

void LauncherShutdown() {
  if (!g) return;
  g->quit = true;
  if (g->poller.joinable()) g->poller.join();
  if (g->upd_thread.joinable()) g->upd_thread.detach();
  StopLocalServer();
}

void LauncherFrame() {
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->WorkPos);
  ImGui::SetNextWindowSize(vp->WorkSize);
  ImGui::Begin("SCIV Online", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);

  // Header
  ImGui::PushFont(g->fonts.title, 0.0f);
  ImGui::TextColored(kGold, "SOULCALIBUR IV");
  ImGui::PopFont();
  ImGui::SameLine();
  ImGui::PushFont(g->fonts.bold, 0.0f);
  ImGui::TextColored(kRedHover, " ONLINE");
  ImGui::PopFont();
  {
    ServerStatus st = StatusCopy();
    std::string who = g->gamertag[0] ? std::string(g->gamertag) : std::string("(Windows name)");
    float right = ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;
    std::string txt = who + "  |  " + (st.ok ? std::to_string(st.players.size()) + " online"
                                              : std::string("server offline"));
    ImGui::SameLine(right - ImGui::CalcTextSize(txt.c_str()).x - 30);
    StatusDot(st.ok);
    ImGui::TextUnformatted(txt.c_str());
  }
  ImGui::Spacing();

  if (ImGui::BeginTabBar("tabs")) {
    if (ImGui::BeginTabItem("  Play  ")) {
      TabPlay();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("  Online  ")) {
      TabOnline();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("  Updates  ")) {
      TabUpdates();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("  Characters  ")) {
      TabComingSoon("Share characters",
                    "Upload your created characters to the server and download other players' "
                    "ones. Only characters whose items you already own in your game are shown.");
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("  Tower Co-op  ")) {
      TabCoop();
      ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
  }
  ImGui::End();
}
