// SCIV Online Launcher - platform layer (Windows in platform_win32.cpp).
#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace plat {

// Paths are UTF-8.
std::string ExeDir();
bool FileExists(const std::string& path);
bool DirExists(const std::string& path);
std::string ReadFile(const std::string& path);
bool WriteFile(const std::string& path, const std::string& data);
bool MakeDir(const std::string& path);
std::string FirstSubdir(const std::string& path);  // "" if none

struct HttpResult {
  int status = 0;  // 0 = no connection
  std::string body;
  int ms = 0;      // request time
};
// url: http://host:porta/caminho ou https://host/caminho
HttpResult HttpGet(const std::string& url, int timeout_ms = 3000);
bool HttpDownload(const std::string& url, const std::string& path, std::atomic<float>* progress);

// Processes
class Process {
 public:
  virtual ~Process() = default;
  virtual bool Running() = 0;
  virtual int ExitCode() = 0;  // valid when !Running()
  virtual void Kill() = 0;
  // Output lines (stdout+stderr) if capture=true. Returns false if there is no new line.
  virtual bool PopLine(std::string& line) = 0;
};
std::unique_ptr<Process> Start(const std::string& cmdline, const std::string& workdir,
                               bool hidden, bool capture);
int RunAndWait(const std::string& cmdline, const std::string& workdir);  // hidden
void SetEnv(const std::string& name, const std::string& value);  // empty value removes it
// Is XInput controller 0..3 plugged in?
bool ControllerConnected(int index);
void OpenUrl(const std::string& url);
void OpenFolder(const std::string& path);

}  // namespace plat
