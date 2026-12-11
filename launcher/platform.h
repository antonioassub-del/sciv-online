// SCIV Online Launcher - camada do sistema (Windows em platform_win32.cpp).
#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace plat {

// Caminhos em UTF-8.
std::string ExeDir();
bool FileExists(const std::string& path);
bool DirExists(const std::string& path);
std::string ReadFile(const std::string& path);
bool WriteFile(const std::string& path, const std::string& data);
bool MakeDir(const std::string& path);
std::string FirstSubdir(const std::string& path);  // "" se nao houver

struct HttpResult {
  int status = 0;  // 0 = sem conexao
  std::string body;
  int ms = 0;      // tempo da requisicao
};
// url: http://host:porta/caminho ou https://host/caminho
HttpResult HttpGet(const std::string& url, int timeout_ms = 3000);
bool HttpDownload(const std::string& url, const std::string& path, std::atomic<float>* progress);

// Processos
class Process {
 public:
  virtual ~Process() = default;
  virtual bool Running() = 0;
  virtual int ExitCode() = 0;  // valido quando !Running()
  virtual void Kill() = 0;
  // Linhas da saida (stdout+stderr) se capture=true. Retorna false se nao ha linha nova.
  virtual bool PopLine(std::string& line) = 0;
};
std::unique_ptr<Process> Start(const std::string& cmdline, const std::string& workdir,
                               bool hidden, bool capture);
int RunAndWait(const std::string& cmdline, const std::string& workdir);  // oculto
void SetEnv(const std::string& name, const std::string& value);
void OpenUrl(const std::string& url);
void OpenFolder(const std::string& path);

}  // namespace plat
