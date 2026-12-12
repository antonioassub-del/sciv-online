// SCIV Online Launcher - Windows: window (Direct3D 11 + Dear ImGui), HTTP, processes.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <winhttp.h>
#include <d3d11.h>

#include <chrono>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "launcher.h"
#include "platform.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "dwmapi.lib")

// ============================================================== text
static std::wstring W(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
  return w;
}
static std::string U(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
  return s;
}
// cmd output comes in the console code page (OEM).
static std::string OemToUtf8(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_OEMCP, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_OEMCP, 0, s.data(), (int)s.size(), w.data(), n);
  return U(w);
}

namespace plat {

// ============================================================== files
std::string ExeDir() {
  wchar_t buf[MAX_PATH * 2];
  DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
  std::wstring p(buf, n);
  size_t slash = p.find_last_of(L"\\/");
  return U(slash == std::wstring::npos ? p : p.substr(0, slash));
}

bool FileExists(const std::string& path) {
  DWORD a = GetFileAttributesW(W(path).c_str());
  return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool DirExists(const std::string& path) {
  DWORD a = GetFileAttributesW(W(path).c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

std::string ReadFile(const std::string& path) {
  HANDLE h = CreateFileW(W(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return {};
  std::string data;
  char buf[65536];
  DWORD read = 0;
  while (::ReadFile(h, buf, sizeof(buf), &read, nullptr) && read) data.append(buf, read);
  CloseHandle(h);
  return data;
}

bool WriteFile(const std::string& path, const std::string& data) {
  HANDLE h = CreateFileW(W(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  BOOL ok = ::WriteFile(h, data.data(), (DWORD)data.size(), &written, nullptr);
  CloseHandle(h);
  return ok && written == data.size();
}

bool MakeDir(const std::string& path) {
  return CreateDirectoryW(W(path).c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

std::string FirstSubdir(const std::string& path) {
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(W(path + "\\*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return {};
  std::string found;
  do {
    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wcscmp(fd.cFileName, L".") != 0 &&
        wcscmp(fd.cFileName, L"..") != 0) {
      found = path + "\\" + U(fd.cFileName);
      break;
    }
  } while (FindNextFileW(h, &fd));
  FindClose(h);
  return found;
}

// ============================================================== HTTP
struct Url {
  bool https = false;
  std::wstring host, path;
  INTERNET_PORT port = 80;
};

static bool ParseUrl(const std::string& url, Url& out) {
  std::string rest;
  if (url.rfind("https://", 0) == 0) {
    out.https = true;
    out.port = 443;
    rest = url.substr(8);
  } else if (url.rfind("http://", 0) == 0) {
    rest = url.substr(7);
  } else {
    return false;
  }
  size_t slash = rest.find('/');
  std::string hostport = slash == std::string::npos ? rest : rest.substr(0, slash);
  std::string path = slash == std::string::npos ? "/" : rest.substr(slash);
  size_t colon = hostport.rfind(':');
  if (colon != std::string::npos) {
    out.port = (INTERNET_PORT)std::atoi(hostport.c_str() + colon + 1);
    hostport = hostport.substr(0, colon);
  }
  out.host = W(hostport);
  out.path = W(path);
  return !out.host.empty();
}

// Does a GET; calls on_data for each chunk received. Returns the status.
template <typename F>
static int HttpRequest(const std::string& url, int timeout_ms, uint64_t* total_len, F on_data) {
  Url u;
  if (!ParseUrl(url, u)) return 0;
  int status = 0;
  // Matchmaking server (http): skip proxy lookup, which makes every request slow.
  HINTERNET session = WinHttpOpen(L"SCIV-Online-Launcher/1.0",
                                  u.https ? WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
                                          : WINHTTP_ACCESS_TYPE_NO_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) return 0;
  WinHttpSetTimeouts(session, timeout_ms, timeout_ms, timeout_ms, timeout_ms);
  HINTERNET connect = WinHttpConnect(session, u.host.c_str(), u.port, 0);
  HINTERNET req = nullptr;
  if (connect) {
    req = WinHttpOpenRequest(connect, L"GET", u.path.c_str(), nullptr, WINHTTP_NO_REFERER,
                             WINHTTP_DEFAULT_ACCEPT_TYPES, u.https ? WINHTTP_FLAG_SECURE : 0);
  }
  if (req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0,
                                0, 0) &&
      WinHttpReceiveResponse(req, nullptr)) {
    DWORD code = 0, size = sizeof(code);
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
    status = (int)code;
    if (total_len) {
      wchar_t lenbuf[32] = {};
      DWORD lensize = sizeof(lenbuf);
      *total_len = 0;
      if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                              lenbuf, &lensize, WINHTTP_NO_HEADER_INDEX)) {
        *total_len = _wcstoui64(lenbuf, nullptr, 10);
      }
    }
    std::string chunk;
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(req, &avail) && avail) {
      chunk.resize(avail);
      DWORD read = 0;
      if (!WinHttpReadData(req, chunk.data(), avail, &read) || !read) break;
      if (!on_data(chunk.data(), (size_t)read)) break;
    }
  }
  if (req) WinHttpCloseHandle(req);
  if (connect) WinHttpCloseHandle(connect);
  WinHttpCloseHandle(session);
  return status;
}

HttpResult HttpGet(const std::string& url, int timeout_ms) {
  HttpResult r;
  auto t0 = std::chrono::steady_clock::now();
  r.status = HttpRequest(url, timeout_ms, nullptr, [&](const char* d, size_t n) {
    r.body.append(d, n);
    return r.body.size() < (8u << 20);
  });
  r.ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now() - t0)
             .count();
  return r;
}

bool HttpDownload(const std::string& url, const std::string& path, std::atomic<float>* progress) {
  HANDLE h = CreateFileW(W(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  uint64_t total = 0, got = 0;
  bool write_ok = true;
  int status = HttpRequest(url, 30000, &total, [&](const char* d, size_t n) {
    DWORD written = 0;
    write_ok = ::WriteFile(h, d, (DWORD)n, &written, nullptr) && written == n;
    got += n;
    if (progress) *progress = total ? (float)((double)got / (double)total) : 0.5f;
    return write_ok;
  });
  CloseHandle(h);
  if (progress) *progress = 1.f;
  return status == 200 && write_ok && got > 0;
}

// ============================================================== processes
class WinProcess : public Process {
 public:
  WinProcess(HANDLE proc, HANDLE out_read) : proc_(proc), out_(out_read) {
    if (out_) reader_ = std::thread([this] { ReadLoop(); });
  }
  ~WinProcess() override {
    if (reader_.joinable()) reader_.detach();
    if (proc_) CloseHandle(proc_);
  }
  bool Running() override { return proc_ && WaitForSingleObject(proc_, 0) == WAIT_TIMEOUT; }
  int ExitCode() override {
    DWORD code = 0;
    if (proc_) GetExitCodeProcess(proc_, &code);
    return (int)code;
  }
  void Kill() override {
    if (Running()) TerminateProcess(proc_, 1);
  }
  bool PopLine(std::string& line) override {
    std::lock_guard<std::mutex> lock(m_);
    if (lines_.empty()) return false;
    line = std::move(lines_.front());
    lines_.pop_front();
    return true;
  }

 private:
  void ReadLoop() {
    std::string pending;
    char buf[4096];
    DWORD read = 0;
    while (::ReadFile(out_, buf, sizeof(buf), &read, nullptr) && read) {
      pending.append(buf, read);
      size_t nl;
      while ((nl = pending.find('\n')) != std::string::npos) {
        std::string line = pending.substr(0, nl);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        Push(OemToUtf8(line));
        pending.erase(0, nl + 1);
      }
    }
    if (!pending.empty()) Push(OemToUtf8(pending));
    CloseHandle(out_);
  }
  void Push(std::string s) {
    std::lock_guard<std::mutex> lock(m_);
    lines_.push_back(std::move(s));
  }
  HANDLE proc_ = nullptr;
  HANDLE out_ = nullptr;
  std::thread reader_;
  std::mutex m_;
  std::deque<std::string> lines_;
};

std::unique_ptr<Process> Start(const std::string& cmdline, const std::string& workdir, bool hidden,
                               bool capture) {
  STARTUPINFOW si = {};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi = {};
  HANDLE out_read = nullptr, out_write = nullptr;
  if (capture) {
    SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
    if (!CreatePipe(&out_read, &out_write, &sa, 0)) return nullptr;
    SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);
    si.dwFlags |= STARTF_USESTDHANDLES;
    si.hStdOutput = out_write;
    si.hStdError = out_write;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  }
  std::wstring cmd = W(cmdline);
  std::wstring dir = W(workdir);
  DWORD flags = hidden ? CREATE_NO_WINDOW : 0;
  BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, capture ? TRUE : FALSE, flags,
                           nullptr, dir.empty() ? nullptr : dir.c_str(), &si, &pi);
  if (out_write) CloseHandle(out_write);
  if (!ok) {
    if (out_read) CloseHandle(out_read);
    return nullptr;
  }
  CloseHandle(pi.hThread);
  return std::make_unique<WinProcess>(pi.hProcess, out_read);
}

int RunAndWait(const std::string& cmdline, const std::string& workdir) {
  auto p = Start(cmdline, workdir, true, false);
  if (!p) return -1;
  while (p->Running()) Sleep(50);
  return p->ExitCode();
}

void SetEnv(const std::string& name, const std::string& value) {
  SetEnvironmentVariableW(W(name).c_str(), value.empty() ? nullptr : W(value).c_str());
}

bool ControllerConnected(int index) {
  // XInput loaded on demand, so the launcher still opens on PCs without it.
  using GetStateFn = DWORD(WINAPI*)(DWORD, void*);
  static GetStateFn get_state = [] {
    for (const wchar_t* dll : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"}) {
      if (HMODULE m = LoadLibraryW(dll)) {
        if (auto f = reinterpret_cast<GetStateFn>(GetProcAddress(m, "XInputGetState"))) return f;
      }
    }
    return GetStateFn(nullptr);
  }();
  if (!get_state || index < 0 || index > 3) return false;
  unsigned char state[16] = {};  // XINPUT_STATE
  return get_state(DWORD(index), state) == ERROR_SUCCESS;
}

void OpenUrl(const std::string& url) {
  ShellExecuteW(nullptr, L"open", W(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void OpenFolder(const std::string& path) {
  ShellExecuteW(nullptr, L"explore", W(path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

}  // namespace plat

// ============================================================== D3D11 window
static ID3D11Device* g_device = nullptr;
static ID3D11DeviceContext* g_context = nullptr;
static IDXGISwapChain* g_swapchain = nullptr;
static bool g_occluded = false;
static UINT g_resize_w = 0, g_resize_h = 0;
static ID3D11RenderTargetView* g_rtv = nullptr;

static void CreateRenderTarget() {
  ID3D11Texture2D* back = nullptr;
  g_swapchain->GetBuffer(0, IID_PPV_ARGS(&back));
  g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
  back->Release();
}
static void CleanupRenderTarget() {
  if (g_rtv) {
    g_rtv->Release();
    g_rtv = nullptr;
  }
}
static bool CreateDeviceD3D(HWND hwnd) {
  DXGI_SWAP_CHAIN_DESC sd = {};
  sd.BufferCount = 2;
  sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  sd.BufferDesc.RefreshRate.Numerator = 60;
  sd.BufferDesc.RefreshRate.Denominator = 1;
  sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sd.OutputWindow = hwnd;
  sd.SampleDesc.Count = 1;
  sd.Windowed = TRUE;
  sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
  D3D_FEATURE_LEVEL level;
  const D3D_FEATURE_LEVEL levels[2] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
  HRESULT res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels,
                                              2, D3D11_SDK_VERSION, &sd, &g_swapchain, &g_device,
                                              &level, &g_context);
  if (res == DXGI_ERROR_UNSUPPORTED) {
    res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2,
                                        D3D11_SDK_VERSION, &sd, &g_swapchain, &g_device, &level,
                                        &g_context);
  }
  if (res != S_OK) return false;
  CreateRenderTarget();
  return true;
}
static void CleanupDeviceD3D() {
  CleanupRenderTarget();
  if (g_swapchain) g_swapchain->Release();
  if (g_context) g_context->Release();
  if (g_device) g_device->Release();
  g_swapchain = nullptr;
  g_context = nullptr;
  g_device = nullptr;
}

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static LRESULT WINAPI WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam)) return true;
  switch (msg) {
    case WM_SIZE:
      if (wparam == SIZE_MINIMIZED) return 0;
      g_resize_w = (UINT)LOWORD(lparam);
      g_resize_h = (UINT)HIWORD(lparam);
      return 0;
    case WM_SYSCOMMAND:
      if ((wparam & 0xfff0) == SC_KEYMENU) return 0;
      break;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static ImFont* LoadFont(const char* const* candidates, float size) {
  ImGuiIO& io = ImGui::GetIO();
  for (int i = 0; candidates[i]; i++) {
    if (plat::FileExists(candidates[i])) return io.Fonts->AddFontFromFileTTF(candidates[i], size);
  }
  return io.Fonts->AddFontDefault();
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
  // A previous update may have left the old launcher renamed.
  DeleteFileW(W(plat::ExeDir() + "\\SCIV-Online.old.exe").c_str());

  ImGui_ImplWin32_EnableDpiAwareness();
  float scale = ImGui_ImplWin32_GetDpiScaleForMonitor(
      MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));

  WNDCLASSEXW wc = {sizeof(wc), CS_CLASSDC, WndProc, 0L, 0L, inst, nullptr, nullptr, nullptr,
                    nullptr, L"SCIVOnlineLauncher", nullptr};
  wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                               GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
  wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                 GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
  RegisterClassExW(&wc);
  HWND hwnd = CreateWindowW(wc.lpszClassName, L"Soulcalibur IV Online", WS_OVERLAPPEDWINDOW, 100,
                            100, (int)(1100 * scale), (int)(720 * scale), nullptr, nullptr, inst,
                            nullptr);
  if (!CreateDeviceD3D(hwnd)) {
    CleanupDeviceD3D();
    UnregisterClassW(wc.lpszClassName, inst);
    MessageBoxW(nullptr, L"Could not start Direct3D 11.", L"SCIV Online", MB_ICONERROR);
    return 1;
  }
  ShowWindow(hwnd, SW_SHOWDEFAULT);
  UpdateWindow(hwnd);

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  ImGui::StyleColorsDark();
  ImGuiStyle& style = ImGui::GetStyle();
  style.ScaleAllSizes(scale);
  style.FontScaleDpi = scale;
  ImGui_ImplWin32_Init(hwnd);
  ImGui_ImplDX11_Init(g_device, g_context);

  const char* regular[] = {"C:\\Windows\\Fonts\\segoeui.ttf", "C:\\Windows\\Fonts\\arial.ttf", nullptr};
  const char* bold[] = {"C:\\Windows\\Fonts\\segoeuib.ttf", "C:\\Windows\\Fonts\\arialbd.ttf", nullptr};
  const char* title[] = {"C:\\Windows\\Fonts\\georgiab.ttf", "C:\\Windows\\Fonts\\timesbd.ttf",
                         "C:\\Windows\\Fonts\\segoeuib.ttf", nullptr};
  LauncherFonts fonts;
  fonts.regular = LoadFont(regular, 18.0f);
  fonts.bold = LoadFont(bold, 22.0f);
  fonts.title = LoadFont(title, 38.0f);
  LauncherInit(fonts);

  bool done = false;
  while (!done) {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
      if (msg.message == WM_QUIT) done = true;
    }
    if (done) break;
    if (g_occluded && g_swapchain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) {
      Sleep(20);
      continue;
    }
    g_occluded = false;
    if (g_resize_w && g_resize_h) {
      CleanupRenderTarget();
      g_swapchain->ResizeBuffers(0, g_resize_w, g_resize_h, DXGI_FORMAT_UNKNOWN, 0);
      g_resize_w = g_resize_h = 0;
      CreateRenderTarget();
    }
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    LauncherFrame();
    ImGui::Render();
    const float clear[4] = {0.06f, 0.05f, 0.07f, 1.f};
    g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
    g_context->ClearRenderTargetView(g_rtv, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    HRESULT hr = g_swapchain->Present(1, 0);
    g_occluded = (hr == DXGI_STATUS_OCCLUDED);
  }

  LauncherShutdown();
  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImGui::DestroyContext();
  CleanupDeviceD3D();
  DestroyWindow(hwnd);
  UnregisterClassW(wc.lpszClassName, inst);
  return 0;
}
