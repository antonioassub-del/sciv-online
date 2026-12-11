// Simulates Soulcalibur IV calling the online module functions the way the game
// does: the host creates a session and joins it; another "PC" searches, prepares
// to join and resolves the host address. Runs as two separate processes (one per "PC").
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include <rex/cvar.h>
#include <rex/system/kernel_state.h>
#include <rex/types.h>

#include "src/kernel/xam/sciv_online.h"

std::string& FLAGS_online_server_storage_();
std::string& FLAGS_online_gamertag_storage_();
std::string& FLAGS_online_local_ip_storage_();

namespace on = rex::kernel::xam::online;

static uint8_t* G(uint32_t a) { return REX_KERNEL_MEMORY()->TranslateVirtual<uint8_t*>(a); }
static void W32(uint32_t a, uint32_t v) { *reinterpret_cast<rex::be<uint32_t>*>(G(a)) = v; }
static void W64(uint32_t a, uint64_t v) { *reinterpret_cast<rex::be<uint64_t>*>(G(a)) = v; }
static uint32_t R32(uint32_t a) { return *reinterpret_cast<rex::be<uint32_t>*>(G(a)); }
static uint64_t R64(uint32_t a) { return *reinterpret_cast<rex::be<uint64_t>*>(G(a)); }
static uint32_t Alloc(uint32_t n) {
  uint32_t a = REX_KERNEL_MEMORY()->SystemHeapAlloc(n);
  std::memset(G(a), 0, n);
  return a;
}
static std::string Ip(uint32_t guest_addr) {
  uint8_t* b = G(guest_addr);
  char s[32];
  std::snprintf(s, sizeof(s), "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
  return s;
}
static uint32_t Msg(uint32_t message, uint32_t buf, uint32_t len) {
  uint32_t r = 0xFFFFFFFF;
  bool handled = on::HandleXgiMessage(message, buf, len, &r);
  assert(handled);
  return r;
}

static uint32_t NewSession(uint32_t flags, uint32_t info_ptr, uint32_t nonce_ptr) {
  uint32_t handle = on::CreateSessionHandle();
  uint32_t obj = on::SessionObjectFromHandle(handle);
  assert(obj);
  uint32_t c = Alloc(0x1C);  // XGI_SESSION_CREATE
  W32(c + 0, obj);
  W32(c + 4, flags);
  W32(c + 8, 3);   // public slots
  W32(c + 12, 1);  // private slots
  W32(c + 16, 0);  // user_index
  W32(c + 20, info_ptr);
  W32(c + 24, nonce_ptr);
  uint32_t r = Msg(0x000B0010, c, 0x1C);
  std::printf("  XSessionCreate(flags=%08X) -> %08X\n", flags, r);
  assert(r == 0);
  return obj;
}

static void JoinLocal(uint32_t obj) {
  uint32_t idx = Alloc(4), priv = Alloc(4);
  W32(idx, 0);
  W32(priv, 0);
  uint32_t m = Alloc(0x14);  // XGI_SESSION_MANAGE
  W32(m + 0, obj);
  W32(m + 4, 1);
  W32(m + 8, 0);
  W32(m + 12, idx);
  W32(m + 16, priv);
  uint32_t r = Msg(0x000B0012, m, 0x14);
  std::printf("  XSessionJoinLocal -> %08X\n", r);
  assert(r == 0);
}

static void Details(uint32_t obj) {
  uint32_t size_ptr = Alloc(4);
  W32(size_ptr, 0x80 + 4 * 0x10);
  uint32_t out = Alloc(0x80 + 4 * 0x10);
  uint32_t d = Alloc(0x18);
  W32(d + 0, obj);
  W32(d + 4, size_ptr);
  W32(d + 8, out);
  uint32_t r = Msg(0x000B001D, d, 0x18);
  std::printf("  XSessionGetDetails -> %08X | flags=%08X pub_slots=%u/%u members=%u xuid0=%016llX "
              "members_ptr ok=%d\n",
              r, R32(out + 0x0C), R32(out + 0x18), R32(out + 0x10), R32(out + 0x20),
              (unsigned long long)R64(out + 0x80), R32(out + 0x7C) == out + 0x80);
  assert(r == 0 && R32(out + 0x20) == 1);
}

int main(int argc, char** argv) {
  std::string role = argv[1];
  FLAGS_online_server_storage_() = argv[2];
  FLAGS_online_gamertag_storage_() = argv[3];
  FLAGS_online_local_ip_storage_() = argv[4];
  on::EnsureStarted();
  std::printf("[%s] xuid online = %016llX\n", role.c_str(), (unsigned long long)on::OnlineXuid());

  if (role == "host") {
    uint32_t xn = Alloc(0x24);
    uint32_t st = on::FillOwnXnAddr(G(xn));
    std::printf("  XNetGetTitleXnAddr -> %02X ina=%s online=%s\n", st, Ip(xn).c_str(),
                Ip(xn + 4).c_str());
    uint32_t info = Alloc(0x3C), nonce = Alloc(8);
    uint32_t obj = NewSession(0x2F, info, nonce);  // SCIV flags: HOST|PRESENCE|STATS|MATCHMAKING|PEER
    std::printf("  sessionID=%016llX host ina=%s\n", (unsigned long long)R64(info),
                Ip(info + 8).c_str());
    assert((R64(info) >> 56) == 0x80);
    JoinLocal(obj);
    Details(obj);
    std::printf("  [host] waiting 4s with the session open...\n");
    std::fflush(stdout);
    std::this_thread::sleep_for(std::chrono::seconds(4));
    uint32_t del = Alloc(0x10);
    W32(del, obj);
    uint32_t r = Msg(0x000B0011, del, 0x10);
    std::printf("  XSessionDelete -> %08X\n", r);
    assert(r == 0);
  } else {
    // Search (XSessionSearchEx), same as in the game log: proc 1, 20 results, 9 props, 2 ctx.
    const uint32_t results_size = 26528;
    uint32_t results = Alloc(results_size);
    uint32_t s = Alloc(0x24);
    W32(s + 0, 1);
    W32(s + 4, 0);
    W32(s + 8, 20);
    *reinterpret_cast<rex::be<uint16_t>*>(G(s + 12)) = 9;
    *reinterpret_cast<rex::be<uint16_t>*>(G(s + 14)) = 2;
    W32(s + 24, results_size);
    W32(s + 28, results);
    W32(s + 32, 1);
    uint32_t r = Msg(0x000B001C, s, 0x24);
    uint32_t count = R32(results), arr = R32(results + 4);
    std::printf("  XSessionSearchEx -> %08X, %u result(s), array at +%u\n", r, count,
                arr - results);
    assert(r == 0 && count == 1 && arr == results + 8);
    uint32_t res0 = arr;  // XSESSION_SEARCHRESULT
    std::printf("  result: session=%016llX host ina=%s online=%s free slots=%u filled=%u\n",
                (unsigned long long)R64(res0), Ip(res0 + 8).c_str(), Ip(res0 + 12).c_str(),
                R32(res0 + 0x3C), R32(res0 + 0x44));
    // Address used to send packets to the host.
    uint32_t inaddr = Alloc(4);
    uint32_t ip = on::XnAddrToInAddr(G(res0 + 8));
    std::memcpy(G(inaddr), &ip, 4);
    std::printf("  XNetXnAddrToInAddr(host) -> %s\n", Ip(inaddr).c_str());
    // Client creates its local copy of the session from the result's XSESSION_INFO.
    uint32_t info = Alloc(0x3C), nonce = Alloc(8);
    std::memcpy(G(info), G(res0), 0x3C);
    uint32_t obj = NewSession(0x2E, info, nonce);  // no HOST
    JoinLocal(obj);
    // Add the host as a remote member (the game does this after talking to the host).
    std::printf("  [client] ok\n");
    std::this_thread::sleep_for(std::chrono::seconds(5));
    // After the host deleted it: search must come back empty.
    std::memset(G(results), 0, results_size);
    Msg(0x000B001C, s, 0x24);
    std::printf("  Search after the host left: %u result(s)\n", R32(results));
    assert(R32(results) == 0);
  }
  std::printf("[%s] TEST OK\n", role.c_str());
  return 0;
}
