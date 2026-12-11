// Two "games" on the same PC: both think they use game port 5000.
// The online module's port translation must deliver the packets correctly.
#include <arpa/inet.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include "src/kernel/xam/sciv_online.h"
std::string& FLAGS_online_local_ip_storage_();
std::string& FLAGS_online_server_storage_();
int32_t& FLAGS_online_instance_storage_();
namespace on = rex::kernel::xam::online;
int main(int argc, char** argv) {
  int inst = atoi(argv[1]);
  FLAGS_online_instance_storage_() = inst;
  FLAGS_online_local_ip_storage_() = "127.0.0.1";
  FLAGS_online_server_storage_() = "127.0.0.1:1";  // no server
  on::OnlineXuid();  // builds the identity
  const uint16_t game_port = 5000;
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  timeval tv{3, 0};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  sockaddr_in me{};
  me.sin_family = AF_INET;
  me.sin_addr.s_addr = htonl(INADDR_ANY);
  me.sin_port = htons(on::ToHostBindPort(game_port));
  assert(bind(fd, (sockaddr*)&me, sizeof(me)) == 0);
  uint32_t ip;
  inet_pton(AF_INET, "127.0.0.1", &ip);
  auto send_to = [&](const char* msg) {
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = ip;
    to.sin_port = htons(on::ToHostSendPort(ip, game_port));
    sendto(fd, msg, strlen(msg), 0, (sockaddr*)&to, sizeof(to));
    printf("[inst %d] sent '%s' to the game at 127.0.0.1:%u (real port %u)\n", inst, msg,
           game_port, ntohs(to.sin_port));
  };
  auto recv_one = [&]() {
    char buf[64] = {};
    sockaddr_in from{};
    socklen_t fl = sizeof(from);
    int n = recvfrom(fd, buf, sizeof(buf) - 1, 0, (sockaddr*)&from, &fl);
    assert(n > 0);
    uint16_t gp = on::ToGuestRecvPort(from.sin_addr.s_addr, ntohs(from.sin_port));
    printf("[inst %d] received '%s' from real port %u -> game sees port %u\n", inst, buf,
           ntohs(from.sin_port), gp);
    assert(gp == game_port);
  };
  if (inst == 1) {
    send_to("hello from game 2");
    recv_one();
  } else {
    recv_one();
    send_to("reply from game 1");
  }
  printf("[inst %d] OK\n", inst);
}
