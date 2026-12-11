// SCIV Online Launcher - interface (Dear ImGui).
//
// Fica na pasta do jogo (ao lado do sciv.exe). Abas:
//   Jogar        - abre o jogo (e o servidor local, se marcado)
//   Online       - nome, servidor, jogadores online e partidas abertas
//   Atualizacoes - baixa a versao nova do GitHub e recompila
//   Personagens  - (em breve) compartilhar personagens criados
//   Co-op Torre  - (em breve) Tower of Lost Souls em dupla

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

// ---------------------------------------------------------------- cores
const ImVec4 kGold(0.93f, 0.76f, 0.38f, 1.0f);
const ImVec4 kGoldDim(0.66f, 0.53f, 0.27f, 1.0f);
const ImVec4 kRed(0.55f, 0.08f, 0.10f, 1.0f);
const ImVec4 kRedHover(0.70f, 0.12f, 0.14f, 1.0f);
const ImVec4 kGreen(0.35f, 0.80f, 0.40f, 1.0f);
const ImVec4 kGrey(0.60f, 0.60f, 0.62f, 1.0f);
const ImVec4 kWarn(0.95f, 0.65f, 0.25f, 1.0f);

std::string Trim(std::string s) {
  const char* ws = " \t\r\n\"";
  s.erase(0, s.find_first_not_of(ws));
  s.erase(s.find_last_not_of(ws) + 1);
  return s;
}

std::string Join(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  char last = a.back();
  return (last == '\\' || last == '/') ? a + b : a + "\\" + b;
}

// ---------------------------------------------------------------- sciv.toml
// Le/escreve so as chaves do online, mantendo o resto do arquivo.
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

// ---------------------------------------------------------------- estado
struct Player {
  std::string gamertag;
  int seconds = 0;
  bool hosting = false;
};
struct SessionRow {
  std::string host, address;
  int filled = 0, slots = 0;
};
struct ServerStatus {
  bool ok = false;
  int ms = 0;
  std::vector<Player> players;
  std::vector<SessionRow> sessions;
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

  // Atualizacao
  std::mutex upd_mutex;
  std::deque<std::string> upd_log;
  std::string upd_stage;
  std::atomic<bool> upd_running{false};
  std::atomic<float> upd_download{0.f};
  std::atomic<int> upd_result{-1};  // -1 nada, 0 ok, >0 erro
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
  g->game_installed = plat::FileExists(Join(g->game_dir, "sciv.exe"));
}

void SaveSettings() {
  std::string path = Join(g->game_dir, "sciv.toml");
  std::string toml = plat::ReadFile(path);
  toml = TomlSet(toml, "online_server", Trim(g->server));
  toml = TomlSet(toml, "online_gamertag", Trim(g->gamertag));
  g->save_msg = plat::WriteFile(path, toml) ? "Salvo." : "Erro ao salvar o sciv.toml.";
  g->settings_dirty = false;
}

// "owner/repo" a partir de https://github.com/owner/repo(.git)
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

// ---------------------------------------------------------------- servidor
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
  std::string exe = Join(g->game_dir, "sciv-server.exe");
  if (!plat::FileExists(exe)) return;
  g->server_proc = plat::Start("\"" + exe + "\" 36000", g->game_dir, true, false);
}

void StopLocalServer() {
  if (g->server_proc) g->server_proc->Kill();
  g->server_proc.reset();
}

bool GameRunning() { return g->game && g->game->Running(); }

void PlayGame() {
  if (GameRunning()) return;
  if (g->settings_dirty) SaveSettings();
  if (g->host_server) StartLocalServer();
  g->game = plat::Start("\"" + Join(g->game_dir, "sciv.exe") + "\"", g->game_dir, false, false);
}

// ---------------------------------------------------------------- atualizacao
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
    g->check_msg = "Repositorio nao configurado (_sciv_online\\repo-url.txt).";
    g->checking = false;
    return;
  }
  plat::HttpResult r =
      plat::HttpGet("https://raw.githubusercontent.com/" + slug + "/main/VERSION.txt", 6000);
  if (r.status == 200) {
    g->remote_version = Trim(r.body);
    g->check_msg = g->remote_version == g->installed_version ? "Voce ja tem a versao mais nova."
                                                             : "Tem versao nova!";
  } else {
    g->check_msg = "Nao consegui falar com o GitHub (status " + std::to_string(r.status) + ").";
  }
  g->checking = false;
}

void UpdateThread() {
  g->upd_result = -1;
  std::string slug = RepoSlug();
  std::string zip = Join(g->work_dir, "atualizacao.zip");
  std::string dir = Join(g->work_dir, "atualizacao");
  plat::MakeDir(g->work_dir);

  UpdLog("[1/4] Baixando a versao nova do GitHub...");
  g->upd_download = 0.f;
  if (!plat::HttpDownload("https://codeload.github.com/" + slug + "/zip/refs/heads/main", zip,
                          &g->upd_download)) {
    UpdLog("ERRO: nao consegui baixar " + slug);
    g->upd_result = 1;
    g->upd_running = false;
    return;
  }
  plat::RunAndWait("cmd /c rmdir /s /q \"" + dir + "\"", g->work_dir);
  plat::MakeDir(dir);
  if (plat::RunAndWait("tar -xf \"" + zip + "\" -C \"" + dir + "\"", g->work_dir) != 0) {
    UpdLog("ERRO: nao consegui extrair a atualizacao.");
    g->upd_result = 2;
    g->upd_running = false;
    return;
  }
  std::string repo = plat::FirstSubdir(dir);
  std::string bat = Join(Join(repo, "instalador"), "INSTALAR-SCIV-ONLINE.bat");
  if (repo.empty() || !plat::FileExists(bat)) {
    UpdLog("ERRO: o pacote baixado nao tem o instalador.");
    g->upd_result = 3;
    g->upd_running = false;
    return;
  }

  UpdLog("Recompilando com a versao nova (pode levar alguns minutos)...");
  plat::SetEnv("SCIV_GAME", g->game_dir);
  plat::SetEnv("SCIV_SERVER", Trim(g->server));
  plat::SetEnv("SCIV_GAMERTAG", Trim(g->gamertag));
  plat::SetEnv("SCIV_NOPAUSE", "1");
  auto proc = plat::Start("cmd /c \"\"" + bat + "\"\"", repo, true, true);
  if (!proc) {
    UpdLog("ERRO: nao consegui rodar o instalador.");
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
  g->game_installed = plat::FileExists(Join(g->game_dir, "sciv.exe"));
  UpdLog(code == 0 ? "Atualizado! Feche e abra o launcher de novo."
                   : "FALHOU (codigo " + std::to_string(code) + "). Veja _sciv_online\\instalacao.log");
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

// ---------------------------------------------------------------- abas
void TabPlay() {
  ImGui::Spacing();
  if (!g->game_installed) {
    ImGui::TextColored(kWarn, "O jogo ainda nao foi instalado nesta pasta.");
    ImGui::TextWrapped("Rode o instalador (instalador\\INSTALAR-SCIV-ONLINE.bat) e escolha esta pasta: %s",
                       g->game_dir.c_str());
    return;
  }
  float w = ImGui::GetContentRegionAvail().x;
  bool running = GameRunning();
  if (BigButton(running ? "JOGO ABERTO" : "JOGAR", ImVec2(w, 90), !running)) PlayGame();
  ImGui::Spacing();
  if (ImGui::Checkbox("Hospedar o servidor de partidas neste PC", &g->host_server)) {
    if (g->host_server) {
      StartLocalServer();
      // O jogo deste PC usa o servidor local.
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
    ImGui::TextColored(kGreen, "(servidor rodando)");
  } else if (g->host_server && !plat::FileExists(Join(g->game_dir, "sciv-server.exe"))) {
    ImGui::TextColored(kWarn, "(sciv-server.exe nao encontrado nesta pasta)");
  } else if (g->host_server) {
    ImGui::TextColored(kWarn, "(nao iniciou - a porta 36000 ja esta em uso?)");
  } else {
    ImGui::TextColored(kGrey, "(desligado)");
  }
  if (LocalServerRunning()) {
    ImGui::TextColored(kGrey,
                       "Amigos na mesma rede usam o IP deste PC:36000. Pela internet, libere a "
                       "porta TCP 36000 no roteador.");
  }
  ImGui::Spacing();
  SectionTitle("Como jogar online");
  ImGui::BulletText("No jogo: Xbox LIVE -> Player Match.");
  ImGui::BulletText("Criar partida: espere alguem entrar no seu lobby.");
  ImGui::BulletText("Buscar partida: as partidas abertas no servidor aparecem na lista.");
  ImGui::BulletText("Seu nome e o servidor ficam na aba Online.");
  ImGui::Spacing();
  ServerStatus st = StatusCopy();
  StatusDot(st.ok);
  if (st.ok) {
    ImGui::Text("Servidor %s: %d online, %d partida(s) aberta(s), %d ms", g->server,
                (int)st.players.size(), (int)st.sessions.size(), st.ms);
  } else {
    ImGui::TextColored(kGrey, "Servidor %s fora do ar", g->server);
  }
}

void TabOnline() {
  ImGui::Spacing();
  SectionTitle("Sua conta");
  ImGui::SetNextItemWidth(320);
  if (ImGui::InputText("Seu nome no online", g->gamertag, sizeof(g->gamertag))) {
    g->settings_dirty = true;
  }
  ImGui::SameLine();
  ImGui::TextColored(kGrey, "(vazio = nome do usuario do Windows)");
  ImGui::SetNextItemWidth(320);
  {
    std::lock_guard<std::mutex> lock(g->status_mutex);
    if (ImGui::InputText("Servidor (endereco:porta)", g->server, sizeof(g->server))) {
      g->settings_dirty = true;
    }
  }
  if (ImGui::Button("Salvar")) SaveSettings();
  ImGui::SameLine();
  if (ImGui::Button("Usar este PC (127.0.0.1)")) {
    std::lock_guard<std::mutex> lock(g->status_mutex);
    std::snprintf(g->server, sizeof(g->server), "127.0.0.1:36000");
    g->settings_dirty = true;
  }
  if (!g->save_msg.empty()) {
    ImGui::SameLine();
    ImGui::TextColored(kGrey, "%s", g->save_msg.c_str());
  }
  if (g->settings_dirty) ImGui::TextColored(kWarn, "Alteracoes nao salvas.");

  ImGui::Spacing();
  ServerStatus st = StatusCopy();
  SectionTitle("Servidor");
  StatusDot(st.ok);
  if (st.ok) {
    ImGui::Text("Conectado - %d ms", st.ms);
  } else {
    ImGui::TextColored(kGrey, "Sem resposta de %s", g->server);
  }

  ImGui::Spacing();
  ImGui::Columns(2, "online_cols", false);
  ImGui::TextColored(kGold, "Jogadores online (%d)", (int)st.players.size());
  if (ImGui::BeginTable("players", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
    ImGui::TableSetupColumn("Nome");
    ImGui::TableSetupColumn("Status");
    ImGui::TableHeadersRow();
    for (auto& p : st.players) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(p.gamertag.c_str());
      ImGui::TableNextColumn();
      if (p.hosting) {
        ImGui::TextColored(kGreen, "esperando oponente");
      } else {
        ImGui::TextColored(kGrey, p.seconds < 90 ? "online" : "ausente");
      }
    }
    ImGui::EndTable();
  }
  ImGui::NextColumn();
  ImGui::TextColored(kGold, "Partidas abertas (%d)", (int)st.sessions.size());
  if (ImGui::BeginTable("sessions", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
    ImGui::TableSetupColumn("Host");
    ImGui::TableSetupColumn("Jogadores");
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
  ImGui::TextColored(kGrey, "Para entrar numa partida: Jogar -> Xbox LIVE -> Player Match -> buscar.");
}

void TabUpdates() {
  ImGui::Spacing();
  SectionTitle("Versao");
  ImGui::Text("Instalada: %s", g->installed_version.empty() ? "(desconhecida)" : g->installed_version.c_str());
  if (!g->remote_version.empty()) ImGui::Text("No GitHub: %s", g->remote_version.c_str());
  ImGui::Text("Repositorio: %s", g->repo_url.empty() ? "(nao configurado)" : g->repo_url.c_str());
  ImGui::Spacing();
  ImGui::BeginDisabled(g->checking || g->upd_running);
  if (ImGui::Button("Procurar atualizacao")) {
    std::thread(CheckUpdate).detach();
  }
  ImGui::EndDisabled();
  if (!g->check_msg.empty()) {
    ImGui::SameLine();
    ImGui::TextColored(kGrey, "%s", g->check_msg.c_str());
  }
  ImGui::Spacing();
  bool can_update = !g->upd_running && !GameRunning() && !RepoSlug().empty();
  if (BigButton(g->upd_running ? "ATUALIZANDO..." : "ATUALIZAR E RECOMPILAR", ImVec2(360, 50),
                can_update)) {
    StartUpdate();
  }
  if (GameRunning()) ImGui::TextColored(kWarn, "Feche o jogo para atualizar.");
  ImGui::Spacing();

  std::lock_guard<std::mutex> lock(g->upd_mutex);
  if (g->upd_running || !g->upd_log.empty()) {
    if (!g->upd_stage.empty()) ImGui::TextColored(kGold, "%s", g->upd_stage.c_str());
    float d = g->upd_download;
    if (g->upd_running && d > 0.f && d < 1.f) ImGui::ProgressBar(d, ImVec2(-FLT_MIN, 0), "Baixando");
    if (g->upd_running && (d <= 0.f || d >= 1.f)) {
      ImGui::ProgressBar(-1.0f * (float)ImGui::GetTime(), ImVec2(-FLT_MIN, 0), "Trabalhando...");
    }
    ImGui::BeginChild("updlog", ImVec2(0, 0), ImGuiChildFlags_Borders);
    for (auto& l : g->upd_log) ImGui::TextUnformatted(l.c_str());
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 5) ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
  }
}

void TabComingSoon(const char* title, const char* text) {
  ImGui::Spacing();
  SectionTitle(title);
  ImGui::TextWrapped("%s", text);
  ImGui::Spacing();
  ImGui::TextColored(kGrey, "Em desenvolvimento.");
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

  // Cabecalho
  ImGui::PushFont(g->fonts.title, 0.0f);
  ImGui::TextColored(kGold, "SOULCALIBUR IV");
  ImGui::PopFont();
  ImGui::SameLine();
  ImGui::PushFont(g->fonts.bold, 0.0f);
  ImGui::TextColored(kRedHover, " ONLINE");
  ImGui::PopFont();
  {
    ServerStatus st = StatusCopy();
    std::string who = g->gamertag[0] ? std::string(g->gamertag) : std::string("(nome do Windows)");
    float right = ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;
    std::string txt = who + "  |  " + (st.ok ? std::to_string(st.players.size()) + " online"
                                              : std::string("servidor fora do ar"));
    ImGui::SameLine(right - ImGui::CalcTextSize(txt.c_str()).x - 30);
    StatusDot(st.ok);
    ImGui::TextUnformatted(txt.c_str());
  }
  ImGui::Spacing();

  if (ImGui::BeginTabBar("tabs")) {
    if (ImGui::BeginTabItem("  Jogar  ")) {
      TabPlay();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("  Online  ")) {
      TabOnline();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("  Atualizacoes  ")) {
      TabUpdates();
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("  Personagens  ")) {
      TabComingSoon("Compartilhar personagens",
                    "Envie os seus personagens criados para o servidor e baixe os dos outros "
                    "jogadores. So aparecem os personagens cujos itens voce ja tem no seu jogo.");
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("  Co-op Torre  ")) {
      TabComingSoon("Tower of Lost Souls em dupla",
                    "Suba a Torre das Almas Perdidas com um amigo online: cada um controla um dos "
                    "lutadores da troca (switch).");
      ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
  }
  ImGui::End();
}
