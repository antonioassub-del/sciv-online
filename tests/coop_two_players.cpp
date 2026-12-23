// End-to-end test of the Tower co-op: starts two clients against a running
// server (argv[1] = host:port), opens a room, joins it, and sends real video,
// audio, controller, rumble and chat both ways.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "codec.h"
#include "coop_client.h"
using namespace sciv::coop;
static int fails = 0;
#define CHECK(x) do { bool ok_ = (x); printf("%s  %s\n", ok_ ? "ok  " : "FAIL", #x); fails += !ok_; } while (0)
template <class F> static bool Wait(F f, double s = 5) {
  for (double t = Now(); Now() - t < s;) { if (f()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
  return false;
}
int main(int argc, char** argv) {
  const std::string server = argc > 1 ? argv[1] : "127.0.0.1:36000";
  const int W = 1280, H = 720;
  Client a, b, c;
  a.Start(server, "Host\x01 One"); b.Start(server, "Guest"); c.Start(server, "Third");
  CHECK(Wait([&] { return a.GetState().connected && b.GetState().connected && c.GetState().connected; }));
  CHECK(a.GetState().name == "Host One");
  b.Chat("hello lobby");
  CHECK(Wait([&] { auto s = a.GetState(); return !s.chat.empty() && s.chat.back().text == "hello lobby" && !s.chat.back().room; }));
  Room r; r.title = "Floor 60"; r.fighters = {"Siegfried", "Ivy", "", "Created: Kratos"}; r.floor = "60F"; r.note = "acentuação ção";
  a.Create(r);
  CHECK(Wait([&] { return b.GetState().rooms.size() == 1; }));
  auto room = b.GetState().rooms[0];
  CHECK(room.fighters.size() == 3 && room.fighters[1] == "Ivy" && room.note == "acentuação ção");
  b.Join(room.id);
  CHECK(Wait([&] { return b.Watching() && a.Hosting(); }));
  CHECK(Wait([&] { return c.GetState().rooms.size() == 1 && c.GetState().rooms[0].full; }));
  c.Join(room.id);
  CHECK(Wait([&] { auto s = c.GetState(); return !s.chat.empty() && s.chat.back().text == "That room is full."; }));
  a.Chat("in the room");
  CHECK(Wait([&] { return b.GetState().chat.back().text == "in the room" && b.GetState().chat.back().room; }));
  CHECK(c.GetState().chat.back().text != "in the room");

  // controller: every sample arrives in order, quick taps are not lost
  for (int i = 0; i < 30; ++i) { Pad p; p.buttons = i % 2 ? 0x0200 : 0; p.lx = int16_t(-i * 1000); b.SendPad(p); std::this_thread::sleep_for(std::chrono::milliseconds(16));
    if (i == 0) std::this_thread::sleep_for(std::chrono::milliseconds(30)); }
  int taps = 0; Pad last; bool prev = false;
  for (int i = 0; i < 40; ++i) { a.PopPad(&last); bool d = last.buttons & 0x200; taps += d && !prev; prev = d; }
  printf("      taps seen after a 30-sample pile-up: %d\n", taps);
  CHECK(taps >= 1 && last.lx == -29000);
  std::this_thread::sleep_for(std::chrono::milliseconds(1100)); a.PopPad(&last);
  CHECK(last == Pad{});
  b.SendPad({}, true); CHECK(Wait([&] { return a.TakeSwap(); }));
  a.SendRumble(0x1234, 0xABCD); uint16_t l = 0, rr = 0;
  CHECK(Wait([&] { return b.TakeRumble(&l, &rr); }) && l == 0x1234 && rr == 0xABCD);
  CHECK(Wait([&] { return b.GetState().ping_ms >= 0; }, 4));

  // audio: 1 kHz tone
  AdpcmEncoder ae; std::vector<float> s(1024 * 2); double err = 0; int n = 0;
  for (int k = 0; k < 20; ++k) {
    for (int i = 0; i < 1024; ++i) s[i * 2] = s[i * 2 + 1] = 0.5f * std::sin((k * 1024 + i) * 6.2831853f * 1000 / 48000);
    a.SendAudio(ae.Encode(s.data(), 1024)); std::string p;
    if (!Wait([&] { return b.PopAudio(&p); })) break;
    auto d = AdpcmDecode(p); if (d.size() != s.size()) break;
    if (k) for (size_t i = 0; i < d.size(); ++i) err += (d[i] - s[i]) * (d[i] - s[i]), ++n;
  }
  printf("      audio rms error %.4f\n", std::sqrt(err / std::max(n, 1)));
  CHECK(n == 19 * 2048 && std::sqrt(err / n) < 0.03);
  CHECK(AdpcmDecode("abc").empty());

  // video
  FILE* f = argc > 2 ? fopen(argv[2], "rb") : nullptr;
  std::vector<uint8_t> yuv(W * H * 3 / 2), rgba(W * H * 4), back(W * H * 4);
  CoopEncoder* e = CoopEncoderCreate(W, H); CoopDecoder* d = nullptr;
  int sent = 0; std::atomic<int> got{0}; std::atomic<bool> end{false}; std::vector<double> t_sent(400); double lat = 0, worst = 0, conv = 0;
  std::thread rx([&] { std::string v; while (!end) { if (!b.PopVideo(&v)) continue; if (!d) d = CoopDecoderCreate(); const uint8_t* y; int w, h;
    if (CoopDecode(d, (const uint8_t*)v.data() + 1, v.size() - 1, &y, &w, &h) == 1) { double q = Now(); I420ToRgba(y, w, h, back.data()); conv += Now() - q; double x = Now() - t_sent[got]; lat += x; worst = std::max(worst, x); ++got; } } });
  for (int i = 0; i < 180; ++i) {
    double t0 = Now(); t_sent[i] = t0;
    if (f && fread(yuv.data(), 1, yuv.size(), f) == yuv.size()) {} else for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) yuv[y * W + x] = uint8_t(x + y + i * 3);
    I420ToRgba(yuv.data(), W, H, rgba.data()); t_sent[i] = Now();
    RgbxToI420(rgba.data(), W, H, W * 4, yuv.data(), W, H);
    const uint8_t* o; int sz; bool key = a.TakeKeyRequest() || i == 0;
    if (!CoopEncode(e, yuv.data(), key, 6000000 / 8 / 60, &o, &sz)) { ++fails; break; }
    a.SendVideo(o, sz, key); ++sent;
    double left = 1.0 / 60 - (Now() - t0); if (left > 0) std::this_thread::sleep_for(std::chrono::duration<double>(left));
  }
  Wait([&] { return got == sent; }, 3); end = true; rx.join();
  printf("      video sent %d shown %d  latency avg %.1f ms worst %.1f ms  yuv->rgb %.2f ms\n", sent, got.load(), lat / std::max(1, got.load()) * 1000, worst * 1000, conv / std::max(1, got.load()) * 1000);
  CHECK(sent == 180 && got == sent);
  double diff = 0; for (size_t i = 0; i < rgba.size(); ++i) diff += std::abs(int(rgba[i]) - int(back[i]));
  printf("      last picture mean difference %.2f / 255\n", diff / rgba.size()); CHECK(diff / rgba.size() < 8);
  // damaged data must not crash the decoder
  for (int i = 0; i < 300; ++i) { std::string j(size_t(rand() % 3000 + 1), 0); for (auto& ch : j) ch = char(rand()); if (i % 2) j.replace(0, std::min<size_t>(j.size(), 5), std::string("\0\0\0\1\x41", 5)); const uint8_t* y; int w, h;
    if (CoopDecode(d, (const uint8_t*)j.data(), j.size(), &y, &w, &h) < 0) { CoopDecoderDestroy(d); d = CoopDecoderCreate(); } }
  CHECK(true);

  // a player who waits alone stays connected (used to drop after 20 s)
  if (argc > 3) {
    a.Leave(); Wait([&] { return !a.GetState().in_room; }); a.Create(r); CHECK(Wait([&] { return a.GetState().in_room; }));
    const size_t lines = a.GetState().chat.size();
    std::this_thread::sleep_for(std::chrono::seconds(45));
    CHECK(a.GetState().in_room && c.GetState().connected && a.GetState().chat.size() == lines);
  }
  a.Leave(); CHECK(Wait([&] { return !b.Watching() && !a.Hosting() && b.GetState().rooms.empty(); }));
  a.Create(r); Wait([&] { return b.GetState().rooms.size() == 1; }); b.Join(b.GetState().rooms[0].id); Wait([&] { return a.Hosting(); });
  a.Kick(); CHECK(Wait([&] { return !b.Watching() && !a.Hosting(); }) && a.GetState().in_room);
  b.Join(a.GetState().room.id); Wait([&] { return a.Hosting(); }); a.Stop();
  CHECK(Wait([&] { return !b.Watching() && b.GetState().rooms.empty(); }));
  b.Stop(); c.Stop(); printf(fails ? "%d FAILED\n" : "ALL OK\n", fails); return fails != 0;
}
