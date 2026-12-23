// SCIV Online Launcher - Linux / Steam Deck: window (SDL2 + OpenGL 3 + Dear ImGui),
// HTTP, processes. Build with -DSCIV_NO_SDL to compile only the system functions
// (used by the tests).

#include "platform.h"

#include <dirent.h>
#include <fcntl.h>
#include <netdb.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>

#if !defined(SCIV_NO_SDL)
#include <SDL.h>
#include <SDL_opengl.h>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl2.h"
#include "launcher.h"
#endif

namespace plat {

// ===== files

std::string ExeDir() {
  char buf[4096];
  ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  if (n <= 0) return ".";
  std::string p(buf, size_t(n));
  auto slash = p.rfind('/');
  return slash == std::string::npos ? "." : p.substr(0, slash);
}

bool FileExists(const std::string& path) {
  struct stat st {};
  return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool DirExists(const std::string& path) {
  struct stat st {};
  return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string ReadFile(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return {};
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

bool WriteFile(const std::string& path, const std::string& data) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) return false;
  f << data;
  return bool(f);
}

bool MakeDir(const std::string& path) {
  if (path.empty()) return false;
  std::string cur;
  for (size_t i = 0; i <= path.size(); ++i) {
    if (i == path.size() || path[i] == '/') {
      if (!cur.empty() && !DirExists(cur)) mkdir(cur.c_str(), 0755);
    }
    if (i < path.size()) cur += path[i];
  }
  return DirExists(path);
}

std::string FirstSubdir(const std::string& path) {
  DIR* d = opendir(path.c_str());
  if (!d) return {};
  std::string found;
  while (dirent* e = readdir(d)) {
    if (e->d_name[0] == '.') continue;
    std::string full = path + "/" + e->d_name;
    if (DirExists(full)) { found = full; break; }
  }
  closedir(d);
  return found;
}

// ===== text helpers

static std::string ShellQuote(const std::string& s) {
  std::string q = "'";
  for (char c : s) q += (c == '\'') ? std::string("'\\''") : std::string(1, c);
  return q + "'";
}

// ===== HTTP

// Plain http:// (the matchmaking server): a small socket client, no proxies.
static HttpResult HttpPlain(const std::string& hostport, const std::string& path, int timeout_ms) {
  HttpResult r;
  std::string host = hostport;
  int port = 80;
  if (auto c = hostport.rfind(':'); c != std::string::npos) {
    host = hostport.substr(0, c);
    port = std::atoi(hostport.c_str() + c + 1);
  }
  addrinfo hints{};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* res = nullptr;
  if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) return r;
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) { freeaddrinfo(res); return r; }
  timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  bool ok = connect(fd, res->ai_addr, res->ai_addrlen) == 0;
  freeaddrinfo(res);
  if (!ok) { close(fd); return r; }
  std::string req = "GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\nConnection: close\r\n\r\n";
  send(fd, req.data(), req.size(), MSG_NOSIGNAL);
  std::string resp;
  char buf[8192];
  ssize_t n;
  while ((n = recv(fd, buf, sizeof(buf), 0)) > 0) resp.append(buf, size_t(n));
  close(fd);
  if (auto sp = resp.find(' '); sp != std::string::npos) r.status = std::atoi(resp.c_str() + sp + 1);
  if (auto he = resp.find("\r\n\r\n"); he != std::string::npos) r.body = resp.substr(he + 4);
  return r;
}

HttpResult HttpGet(const std::string& url, int timeout_ms) {
  auto t0 = std::chrono::steady_clock::now();
  HttpResult r;
  if (url.rfind("http://", 0) == 0) {
    std::string rest = url.substr(7);
    auto slash = rest.find('/');
    r = HttpPlain(rest.substr(0, slash), slash == std::string::npos ? "/" : rest.substr(slash), timeout_ms);
  } else {
    // https (GitHub): curl, which every distro and SteamOS ship.
    std::string cmd = "curl -sL --max-time " + std::to_string(std::max(1, timeout_ms / 1000)) +
                      " -w '\\n%{http_code}' " + ShellQuote(url) + " 2>/dev/null";
    if (FILE* p = popen(cmd.c_str(), "r")) {
      char buf[8192];
      size_t n;
      while ((n = fread(buf, 1, sizeof(buf), p)) > 0) r.body.append(buf, n);
      pclose(p);
      auto nl = r.body.rfind('\n');
      if (nl != std::string::npos) {
        r.status = std::atoi(r.body.c_str() + nl + 1);
        r.body.resize(nl);
      }
    }
  }
  r.ms = int(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
  return r;
}

bool HttpDownload(const std::string& url, const std::string& path, std::atomic<float>* progress) {
  if (progress) *progress = 0.f;
  // Total size first (for the progress bar), then download in the background
  // while we watch the file grow.
  long long total = 0;
  {
    std::string cmd = "curl -sLI " + ShellQuote(url) + " 2>/dev/null";
    if (FILE* p = popen(cmd.c_str(), "r")) {
      char line[1024];
      while (fgets(line, sizeof(line), p)) {
        if (strncasecmp(line, "content-length:", 15) == 0) total = std::atoll(line + 15);
      }
      pclose(p);
    }
  }
  std::string cmd = "curl -sfL -o " + ShellQuote(path) + " " + ShellQuote(url);
  std::atomic<int> rc{-1};
  std::thread t([&] { rc = std::system(cmd.c_str()); });
  while (rc.load() == -1) {
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    if (progress && total > 0) {
      struct stat st {};
      if (stat(path.c_str(), &st) == 0) *progress = std::min(0.99f, float(st.st_size) / float(total));
    }
  }
  t.join();
  if (progress) *progress = 1.f;
  return rc.load() == 0 && FileExists(path);
}

// ===== processes

namespace {
class PosixProcess : public Process {
 public:
  PosixProcess(pid_t pid, int out_fd) : pid_(pid), fd_(out_fd) {
    if (fd_ >= 0) reader_ = std::thread([this] { Read(); });
  }
  ~PosixProcess() override {
    if (reader_.joinable()) reader_.join();
    if (fd_ >= 0) close(fd_);
  }
  bool Running() override {
    if (done_) return fd_ >= 0 && !eof_.load();  // still draining output
    int status = 0;
    pid_t r = waitpid(pid_, &status, WNOHANG);
    if (r == pid_) {
      done_ = true;
      code_ = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
      return fd_ >= 0 && !eof_.load();
    }
    if (r < 0) { done_ = true; return false; }
    return true;
  }
  int ExitCode() override { Running(); return code_; }
  void Kill() override {
    if (!done_) kill(-pid_, SIGTERM);  // the whole process group
  }
  // (a grandchild that keeps the pipe open would keep Running() true; the
  // installer and the game do not do that)
  bool PopLine(std::string& line) override {
    std::lock_guard<std::mutex> lk(mu_);
    if (lines_.empty()) return false;
    line = std::move(lines_.front());
    lines_.pop_front();
    return true;
  }

 private:
  void Read() {
    std::string pending;
    char buf[4096];
    ssize_t n;
    while ((n = read(fd_, buf, sizeof(buf))) > 0) {
      pending.append(buf, size_t(n));
      size_t nl;
      while ((nl = pending.find('\n')) != std::string::npos) {
        std::string l = pending.substr(0, nl);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        std::lock_guard<std::mutex> lk(mu_);
        lines_.push_back(std::move(l));
        pending.erase(0, nl + 1);
      }
    }
    if (!pending.empty()) {
      std::lock_guard<std::mutex> lk(mu_);
      lines_.push_back(pending);
    }
    eof_ = true;
  }
  pid_t pid_;
  int fd_;
  bool done_ = false;
  std::atomic<bool> eof_{false};
  int code_ = -1;
  std::thread reader_;
  std::mutex mu_;
  std::deque<std::string> lines_;
};
}  // namespace

std::unique_ptr<Process> Start(const std::string& cmdline, const std::string& workdir, bool /*hidden*/,
                               bool capture) {
  int pipefd[2] = {-1, -1};
  if (capture && pipe(pipefd) != 0) return nullptr;
  pid_t pid = fork();
  if (pid < 0) {
    if (capture) { close(pipefd[0]); close(pipefd[1]); }
    return nullptr;
  }
  if (pid == 0) {
    setpgid(0, 0);
    if (!workdir.empty() && chdir(workdir.c_str()) != 0) _exit(127);
    if (capture) {
      dup2(pipefd[1], STDOUT_FILENO);
      dup2(pipefd[1], STDERR_FILENO);
      close(pipefd[0]);
      close(pipefd[1]);
    } else {
      int devnull = open("/dev/null", O_RDWR);
      if (devnull >= 0) { dup2(devnull, STDIN_FILENO); }
    }
    execl("/bin/sh", "sh", "-c", cmdline.c_str(), static_cast<char*>(nullptr));
    _exit(127);
  }
  if (capture) close(pipefd[1]);
  return std::make_unique<PosixProcess>(pid, capture ? pipefd[0] : -1);
}

int RunAndWait(const std::string& cmdline, const std::string& workdir) {
  auto p = Start(cmdline + " >/dev/null 2>&1", workdir, true, false);
  if (!p) return -1;
  while (p->Running()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  return p->ExitCode();
}

void SetEnv(const std::string& name, const std::string& value) {
  if (value.empty()) unsetenv(name.c_str());
  else setenv(name.c_str(), value.c_str(), 1);
}

bool ControllerConnected(int index) {
#if !defined(SCIV_NO_SDL)
  int found = 0;
  for (int i = 0; i < SDL_NumJoysticks(); ++i) {
    if (SDL_IsGameController(i)) {
      if (found == index) return true;
      ++found;
    }
  }
#endif
  (void)index;
  return false;
}

static void Detached(const std::string& cmd) {
  std::string full = "(" + cmd + ") >/dev/null 2>&1 &";
  int rc = std::system(full.c_str());
  (void)rc;
}

void OpenUrl(const std::string& url) { Detached("xdg-open " + ShellQuote(url)); }
void OpenFolder(const std::string& path) { Detached("xdg-open " + ShellQuote(path)); }

}  // namespace plat

#if !defined(SCIV_NO_SDL)

static ImFont* LoadFont(const char* const* candidates, float size) {
  ImGuiIO& io = ImGui::GetIO();
  for (int i = 0; candidates[i]; i++) {
    if (plat::FileExists(candidates[i])) return io.Fonts->AddFontFromFileTTF(candidates[i], size);
  }
  return io.Fonts->AddFontDefault();
}

int main(int, char**) {
  // The game (sciv) loads librexruntime.so from its own folder: children inherit this.
  {
    std::string lp = plat::ExeDir();
    if (const char* old = std::getenv("LD_LIBRARY_PATH"); old && *old) lp += std::string(":") + old;
    setenv("LD_LIBRARY_PATH", lp.c_str(), 1);
  }
  // Steam Deck in Game Mode: let SDL see the controller even when unfocused.
  SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER | SDL_INIT_GAMECONTROLLER) != 0) {
    std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
    return 1;
  }
  const char* glsl_version = "#version 130";
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
  SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

  // 1100x720 fits the Steam Deck screen (1280x800); gamescope makes it fullscreen in Game Mode.
  auto flags = SDL_WindowFlags(SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
  SDL_Window* window = SDL_CreateWindow("Soulcalibur IV Online", SDL_WINDOWPOS_CENTERED,
                                        SDL_WINDOWPOS_CENTERED, 1100, 720, flags);
  if (!window) {
    std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
    return 1;
  }
  SDL_GLContext gl = SDL_GL_CreateContext(window);
  SDL_GL_MakeCurrent(window, gl);
  SDL_GL_SetSwapInterval(1);

  // Controllers that are already plugged in (for the Tower Co-op tab).
  for (int i = 0; i < SDL_NumJoysticks(); ++i)
    if (SDL_IsGameController(i)) SDL_GameControllerOpen(i);

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
  ImGui::StyleColorsDark();
  ImGui_ImplSDL2_InitForOpenGL(window, gl);
  ImGui_ImplOpenGL3_Init(glsl_version);

  const char* regular[] = {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                           "/usr/share/fonts/TTF/DejaVuSans.ttf",
                           "/usr/share/fonts/noto/NotoSans-Regular.ttf",
                           "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
                           "/usr/share/fonts/liberation/LiberationSans-Regular.ttf", nullptr};
  const char* bold[] = {"/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
                        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
                        "/usr/share/fonts/noto/NotoSans-Bold.ttf",
                        "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",
                        "/usr/share/fonts/liberation/LiberationSans-Bold.ttf", nullptr};
  const char* title[] = {"/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf",
                         "/usr/share/fonts/TTF/DejaVuSerif-Bold.ttf",
                         "/usr/share/fonts/noto/NotoSerif-Bold.ttf",
                         "/usr/share/fonts/truetype/noto/NotoSerif-Bold.ttf", nullptr};
  LauncherFonts fonts;
  fonts.regular = LoadFont(regular, 18.0f);
  fonts.bold = LoadFont(bold, 22.0f);
  fonts.title = LoadFont(title, 38.0f);
  LauncherInit(fonts);

  bool done = false;
  while (!done) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
      ImGui_ImplSDL2_ProcessEvent(&ev);
      if (ev.type == SDL_QUIT) done = true;
      if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_CLOSE &&
          ev.window.windowID == SDL_GetWindowID(window))
        done = true;
      if (ev.type == SDL_CONTROLLERDEVICEADDED) SDL_GameControllerOpen(ev.cdevice.which);
    }
    if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
      SDL_Delay(20);
      continue;
    }
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();
    LauncherFrame();
    ImGui::Render();
    glViewport(0, 0, int(io.DisplaySize.x * io.DisplayFramebufferScale.x),
               int(io.DisplaySize.y * io.DisplayFramebufferScale.y));
    glClearColor(0.06f, 0.05f, 0.07f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    SDL_GL_SwapWindow(window);
  }

  LauncherShutdown();
  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplSDL2_Shutdown();
  ImGui::DestroyContext();
  SDL_GL_DeleteContext(gl);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}

#endif  // !SCIV_NO_SDL
