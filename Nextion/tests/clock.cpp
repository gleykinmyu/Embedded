#include "panel.hpp"
#include "nex/components.hpp"
using namespace nex;
struct Manual : Config {
  static constexpr unsigned timeoutMs = 50, stallMs = 25, retryMs = 10, heartbeatMs = 0;
  inline static std::atomic<uint32_t> tick{0xfffffff0};
  static uint32_t now() { return tick.load(); }
};
struct BackoffClock : Config {
  inline static std::atomic<uint32_t> tick{0xffffff80u};
  static uint32_t now() { return tick.load(); }
};
struct SilentPanel : Panel {
  std::atomic<bool> fault{false}, faultOnByte{false};
  Status getStatus() override { return fault ? Status::DataError : Status::OK; }
  void clearErrors() override { fault = false; }
  size_t read(uint8_t *p, size_t n) override {
    auto got = Panel::read(p, n);
    if (got && faultOnByte.exchange(false)) fault = true;
    return got;
  }
  std::atomic<unsigned> drainedMarkers{0};
  static bool idle(nex::wire::Port &io) {
    auto &p = static_cast<SilentPanel &>(io);
    std::lock_guard<std::mutex> lock(p.lock);
    if (!p.log.empty() && p.log.back().find("printh ") == 0)
      ++p.drainedMarkers;
    return true;
  }
};
enum class BootCase { Clean, Latched, Dialog };
void checkBackoff(BootCase mode) {
  SilentPanel panel;
  Ui ui;
  Application<BackoffClock> app(panel, ui, SilentPanel::idle);
  panel.silent = true;
  app.start();
  unsigned attempts = 0;
  for (unsigned delay : {100u, 200u, 400u, 800u, 1600u, 3200u, 5000u, 5000u}) {
    ++attempts;
    until([&] { return panel.drainedMarkers == attempts; });
    BackoffClock::tick += BackoffClock::timeoutMs;
    until([&] { return app.statistics().syncTimeouts == attempts; });
    REQUIRE(app.statistics().retryMs == delay);
    if (attempts == 8)
      break;
    BackoffClock::tick += delay - 1;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    REQUIRE(app.statistics().syncAttempts == attempts);
    ++BackoffClock::tick;
  }
  // No time elapses. A suffix in a real payload is not a startup.
  if (mode == BootCase::Dialog) {
    const auto rx = app.statistics().rx;
    panel.inject({0x71, 0xf2, 0, 0, 0});
    panel.inject({0x65, 0, 0, 0});
    panel.inject({0xa0, 3, 0, 0, 0});
    panel.inject({0xa1, 3, 0, 0, 0});
    panel.inject({0xf2, 1, 0, 0, 0});
    panel.inject({0xf2, 0, 0, 1});
    until([&] { return app.statistics().rx >= rx + 6; });
    REQUIRE(!app.statistics().startups && app.statistics().syncAttempts == 8);
  }
  // All five seconds of backoff remain.
  panel.silent = false;
  if (mode == BootCase::Dialog) {
    // Replay USART2 from the power cut during a modal dialog. The serial20
    // adapter counts and drops samples with FE/NE before delivering bytes.
    constexpr uint8_t bytes[]{0x8b,0x01,0xf2,0,0,0,255,255,255,0x88,255,255,255};
    constexpr uint8_t flags[]{6,6,0,0,0,0,0,0,0,0,0,0,0};
    std::lock_guard<std::mutex> guard(panel.lock);
    for (unsigned i = 0; i < sizeof bytes; ++i) {
      if (flags[i]) panel.fault = true;
      else panel.rx.push_back(bytes[i]);
    }
  } else if (mode == BootCase::Latched) {
    std::lock_guard<std::mutex> guard(panel.lock);
    panel.fault = panel.faultOnByte = true;
    panel.push({0, 0, 0});
    panel.push({0x88});
  } else {
    panel.inject({0, 0, 0});
  }
  until([&] { return app.ready(); });
  auto s = app.statistics();
  REQUIRE(s.syncAttempts == 9 && !s.retryMs && s.peakRetryMs == 5000);
  if (mode == BootCase::Dialog)
    fprintf(stderr, "dialog: START=%u READY=%u\n", unsigned(s.startups), unsigned(s.readyFrames));
  REQUIRE(s.bootSource == BootSource::Preamble && s.bootSyncValid && s.bootLinkValid);
  REQUIRE(s.startups == 1 && s.readyFrames == unsigned(mode != BootCase::Clean) && !s.startupSyncMs);
  REQUIRE(!s.errors && !s.timeouts && !s.disconnects && !s.reconnects);
  if (mode == BootCase::Dialog) {
    panel.inject({0xf2, 0, 0, 0});
    until([&] { return app.statistics().rx > s.rx; });
    REQUIRE(app.statistics().startups == 1 && app.ready());
  }
  panel.opened = false;
  until([&] { return !app.ready(); });
  REQUIRE(app.statistics().retryMs == 100);
  panel.opened = true;
  panel.inject({0x88});
  until([&] { return app.ready(); });
  REQUIRE(app.statistics().reconnects == 1 && !app.statistics().retryMs);
  auto ready = app.statistics();
  REQUIRE(ready.bootSource == BootSource::Ready && ready.bootSyncValid && ready.bootLinkValid);
  REQUIRE(!ready.startupSyncMs && !ready.startupLinkMs);
  app.resetStatistics();
  REQUIRE(app.statistics().bootSource == BootSource::None && !app.statistics().bootLinkValid);
  app.stop();
}
int main() {
  checkBackoff(BootCase::Dialog);
  checkBackoff(BootCase::Clean);
  checkBackoff(BootCase::Latched);
  Panel p;
  Ui ui;
  Application<Manual> app(p, ui, Panel::idle);
  Number<> n(app, {"sys0"});
  TextData<8> text(app, {"t0", "txt", 4});
  app.start();
  until([&] { return app.ready(); });
  auto base = app.statistics().rx;
  p.inject({160, 63, 0, 1}); // truncated length
  p.inject({0x24});
  p.hold = true;
  std::thread reader([&] { REQUIRE(app.get(n).error == Error::Timeout); });
  until([&] { return p.count("get sys0") == 1; });
  // Clock starts after physical completion, then crosses the 32-bit wrap.
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  Manual::tick += 49;
  REQUIRE(app.ready());
  Manual::tick += 1;
  until([&] { return !app.ready(); });
  reader.join();
  p.hold = false;
  p.inject({113, 7, 0, 0, 0});
  p.inject({1});
  Manual::tick += 10;
  until([&] { return app.ready(); });
  REQUIRE(app.statistics().rx > base);
  n.write(42);
  REQUIRE(app.get(n).value == 42);
  p.inject({0xa1, 1, 1});
  until([&] { return !app.ready(); });
  Manual::tick += 11;
  until([&] { return app.ready(); });
  p.inject({36});
  until([&] { return !app.ready(); });
  Manual::tick += 11;
  until([&] { return app.ready(); });
  app.command("bkcmd=0");
  REQUIRE(app.statistics().last == Error::Unsafe);
  text = "okay";
  text = View("a\0b", 3);
  {
    const auto copy = text.snapshot();
    REQUIRE(copy.view() == "okay");
  }
  text.write("too long");
  {
    const auto copy = text.snapshot();
    REQUIRE(copy.view() == "okay");
  }
  Descriptor<int32_t> invalid{{nullptr}};
  REQUIRE(app.get(invalid).error == Error::Invalid);
  app.stop();
}
