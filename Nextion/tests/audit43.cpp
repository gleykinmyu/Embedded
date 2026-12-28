// Host regressions for scheduling, API boundaries and protocol recovery.
#include "panel.hpp"
#include "nex/components.hpp"
using namespace nex;

struct Fast : Config {
  static constexpr unsigned burst = 1, heartbeatMs = 0, timeoutMs = 1500;
};
using App = Application<Fast>;
static int failures;
static void check(bool ok, const char *label) {
  std::printf("%s %s\n", ok ? "PASS" : "FAIL", label);
  failures += !ok;
}

static void ordered(bool get) {
  Panel p;
  Ui ui;
  App a(p, ui, Panel::idle);
  Number<> n(a, {"sys0"});
  REQUIRE(a.start());
  until([&] { return a.pagePrepared(4); });
  p.hold = true;
  a.command("sys1=1");
  until([&] { return p.count("sys1=1"); });
  if (!get) {
    n.write(100);
    n = 200;
    p.hold = false;
    p.inject({1});
    until([&] { return a.statistics().completed >= 3; });
    Descriptor<int32_t> raw{{"sys0"}};
    auto r = a.get(raw);
    REQUIRE(r);
    std::printf("panel=%d mirror=%d confirmed=%d\n", int(r.value),
                int(n.snapshot()), n.status() == State::Confirmed);
    check(r.value == 200 && n.snapshot() == 200, "write then State");
  } else {
    n = 200;
    std::thread worker([&] { REQUIRE(a.get(n)); });
    until([&] { return a.fifoAvailable() < Fast::fifo; });
    p.hold = false;
    p.inject({1});
    worker.join();
    check(n.snapshot() == 200 && p.count("sys0=200"),
          "State then GET with burst=1");
  }
  a.stop();
}

static void pendingRead() {
  Panel p;
  Ui ui;
  Application<> a(p, ui, Panel::idle);
  Number<> n(a, {"sys0"});
  REQUIRE(a.start());
  until([&] { return a.pagePrepared(4); });
  p.hold = true;
  a.command("sys1=1");
  until([&] { return p.count("sys1=1"); });
  n = 200;
  std::thread worker([&] { REQUIRE(a.get(n)); });
  until([&] { return a.fifoAvailable() < Config::fifo; });
  p.hold = false;
  p.inject({1});
  worker.join();
  Descriptor<int32_t> raw{{"sys0"}};
  for (int i = 0; i < 3; i++)
    REQUIRE(a.get(raw));
  std::printf("mirror=%d sent=%zu\n", int(n.snapshot()), p.count("sys0=200"));
  check(n.snapshot() == 200 && p.count("sys0=200"),
        "pending State survives earlier wire GET");
  a.stop();
}

static void defaultBurst() {
  Panel p;
  Ui ui;
  Application<> a(p, ui, Panel::idle);
  Number<> n(a, {"sys0"});
  REQUIRE(a.start());
  until([&] { return a.pagePrepared(4); });
  p.hold = true;
  a.command("sys1=1");
  until([&] { return p.count("sys1=1"); });
  for (unsigned i = 1; i < Config::burst; i++)
    a.command("sys1=1");
  n.write(100);
  n = 200;
  p.hold = false;
  p.inject({1});
  until([&] { return a.statistics().completed >= Config::burst + 2; });
  Descriptor<int32_t> raw{{"sys0"}};
  auto r = a.get(raw);
  REQUIRE(r);
  std::printf("default panel=%d mirror=%d confirmed=%d\n", int(r.value),
              int(n.snapshot()), n.status() == State::Confirmed);
  check(r.value == 200 && n.snapshot() == 200,
        "default burst write then State");
  a.stop();
}

// A delayed reply to the second instruction of add + get dp.
struct Delayed : Panel {
  std::atomic<bool> split{false};
  bool leave = false;
  std::string packet;
  size_t write(const uint8_t *data, size_t count) override {
    std::lock_guard<std::mutex> g(lock);
    for (size_t i = 0; i < count; ++i) {
      packet.push_back(char(data[i]));
      if (packet.size() >= 3 &&
          packet.substr(packet.size() - 3) == std::string(3, char(255))) {
        execute(packet.substr(0, packet.size() - 3));
        packet.clear();
      }
    }
    return count;
  }
  void execute(std::string s) override {
    if (s == "add 2,0,1") {
      log.push_back(s);
      if (leave)
        push({0x66, 0});
      push({18});
    } else if (s == "get dp") {
      log.push_back(s);
      split = true;
    } else if (s == "get sys0" && split) {
      numeric(4); // delayed dp
      split = false;
      Panel::execute(s);
    } else
      Panel::execute(s);
  }
};
static void delayed(bool lost, bool leave = false) {
  Delayed p;
  p.leave = leave;
  p.vars["sys0"] = "42";
  Ui ui;
  App a(p, ui, Panel::idle);
  Waveform wave(a, "w", 4, 2);
  Descriptor<int32_t> raw{{"sys0"}};
  REQUIRE(a.start());
  until([&] { return a.pagePrepared(4); });
  wave.add(WaveChannel::Ch0, 1);
  Result<int32_t> r;
  std::thread reader([&] { r = a.get(raw); });
  until([&] { return p.split.load(); });
  if (!lost) {
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    REQUIRE(!p.count("get sys0"));
    std::lock_guard<std::mutex> l(p.lock);
    p.split = false;
    p.numeric(leave ? 0 : 4);
  }
  reader.join();
  REQUIRE(p.count("get dp") == 1);
  std::printf("get sys0=%d ok=%d\n", int(r.value), bool(r));
  if (lost)
    check(!r && !p.count("get sys0") && a.statistics().timeouts == 1,
          "lost dp forces recovery before next GET");
  else if (leave)
    check(r && r.value == 42 && !a.statistics().errors &&
              a.statistics().cancelled == 1,
          "old waveform target cancelled after confirmed page change");
  else
    check(r && r.value == 42 && a.statistics().last == Error::Panel,
          "delayed dp must not complete unrelated GET");
  a.stop();
}

static void cycles() {
  Panel p, q;
  Ui ui, other;
  App a(p, ui, Panel::idle), b(q, other, Panel::idle);
  Number<> x(a, {"sys0"}), y(b, {"sys0"});
  REQUIRE(b.start());
  until([&] { return b.pagePrepared(4); });
  for (int i = 1; i <= 10; i++) {
    REQUIRE(a.start());
    until([&] { return a.pagePrepared(4); });
    x.write(i);
    y.write(i + 100);
    auto r = a.get(x), s = b.get(y);
    REQUIRE(r && s && r.value == i && s.value == i + 100);
    a.stop();
    REQUIRE(!a.ready() && b.ready());
  }
  b.stop();
  check(true, "10 start/stop cycles with second application running");
}

static void partial() {
  Panel p;
  Ui ui;
  Application<> a(p, ui, Panel::idle);
  REQUIRE(a.start());
  until([&] { return a.pagePrepared(4); });
  auto before = a.statistics().rx;
  {
    std::lock_guard<std::mutex> g(p.lock);
    p.rx.push_back(0x70);
    p.rx.push_back('a');
    p.push({0, 0, 0});
  }
  until([&] { return a.statistics().rx > before; });
  auto s = a.statistics();
  check(s.startups == 1, "startup after truncated string without ready frame");
  a.stop();
}

struct Modal : Ui {
  App app;
  TextData<8> text{app, {"t0", "txt", 6}};
  Dialog<App, 8> dialog{app, text, 6};
  std::atomic<int> oldReplaced{0}, rejected{0}, accepted{0};
  explicit Modal(Panel &p) : app(p, *this, Panel::idle) {}
  static void first(void *ctx, Error e) {
    if (e == Error::Replaced)
      ++static_cast<Modal *>(ctx)->oldReplaced;
  }
  static void second(void *ctx, Error e) {
    auto &m = *static_cast<Modal *>(ctx);
    if (e == Error::Invalid)
      ++m.rejected;
    if (e == Error::Ok)
      ++m.accepted;
  }
};

static void modal() {
  Panel p;
  Modal m(p);
  REQUIRE(m.app.start());
  until([&] { return m.app.pagePrepared(4); });
  REQUIRE(m.app.post(
      [](void *ctx) {
        static_cast<Modal *>(ctx)->dialog.open("old", Modal::first, ctx);
      },
      &m));
  until([&] {
    return m.app.pagePrepared(6) && m.text.status() == State::Confirmed;
  });
  REQUIRE(m.app.post(
      [](void *ctx) {
        auto &d = static_cast<Modal *>(ctx)->dialog;
        d.open("too long", Modal::second, ctx);
        d.close();
      },
      &m));
  until([&] { return m.app.pagePrepared(4); });
  std::printf("replaced=%d invalid=%d ok=%d text=%s\n", m.oldReplaced.load(),
              m.rejected.load(), m.accepted.load(), m.text.snapshot().data);
  check(!m.oldReplaced && !m.accepted && m.rejected == 1,
        "invalid message must not replace dialog callback");
  m.app.stop();
}

static void owner() {
  Panel p, q;
  Ui first, second;
  App a(p, first, Panel::idle), b(q, second, Panel::idle);
  TextData<0> raw(a, {"t0", "txt"});
  TextData<16> mirrored(a, {"t0", "txt"});
  q.vars["t0.txt"] = "\"other\"";
  REQUIRE(b.start());
  until([&] { return b.pagePrepared(4); });
  auto r = b.get(raw);
  check(!b.get(mirrored), "reject wrong owner with mirrored text");
  check(!r && !q.count("get t0.txt"), "reject wrong owner with TextData<0>");
  b.stop();
}

static void bounds() {
  Panel p;
  Ui ui;
  App a(p, ui, Panel::idle);
  Number<int32_t, 0, 100> n(a, {"sys0"});
  p.vars["sys0"] = "300";
  REQUIRE(a.start());
  until([&] { return a.pagePrepared(4); });
  auto result = a.get(n);
  std::printf("bounded read=%d mirror=%d\n", int(result.value),
              int(n.snapshot()));
  check(result.error == Error::Invalid && n.snapshot() <= 100,
        "bounded mirror after out-of-range GET");
  a.stop();
}

static void api() {
  Panel p;
  Ui ui;
  App app(p, ui, Panel::idle);
  Button<> button(app, "b", 4);
  Number<> n(app, {"sys0"});
  REQUIRE(n.write(8) == Error::Disconnected);
  REQUIRE(app.start());
  until([&] { return app.pagePrepared(4); });
  REQUIRE(app.statistics().rxBytes && app.statistics().txBytes);
  REQUIRE(button.setPosition({-12, 8}) == Error::Ok);
  REQUIRE(app.get(button.x()).value == -12);
  REQUIRE(app.command("bkcmd=0") == Error::Unsafe);
  REQUIRE(app.navigate(Global) == Error::Invalid);
  REQUIRE(!app.postForPage(3, [](void *) {}));
  struct Work {
    std::atomic<bool> active{false}, release{false}, wrong{false};
  } work;
  REQUIRE(app.post(
      [](void *ctx) {
        auto &w = *static_cast<Work *>(ctx);
        w.active = true;
        until([&] { return w.release.load(); });
      },
      &work));
  until([&] { return work.active.load(); });
  REQUIRE(app.postForPage(
      4, [](void *ctx) { static_cast<Work *>(ctx)->wrong = true; }, &work));
  REQUIRE(app.navigate(3) == Error::Ok);
  until([&] { return app.currentPage() == 3; });
  work.release = true;
  until([&] { return app.statistics().cancelled >= 2; });
  REQUIRE(!work.wrong);
  app.resetStatistics();
  REQUIRE(!app.statistics().errors && !app.statistics().cancelled &&
          app.ready());
  p.hold = true;
  n.write(1);
  until([&] { return p.count("sys0=1"); });
  for (unsigned i = 0; i < Fast::fifo; i++)
    n.write(i + 2);
  std::thread writer([&] { REQUIRE(n.write(77) == Error::Ok); });
  until([&] { return app.statistics().fifoWaits == 1; });
  std::this_thread::sleep_for(std::chrono::milliseconds(25));
  p.hold = false;
  p.inject({1});
  writer.join();
  REQUIRE(app.statistics().maxFifoWaitMs > 0);
  REQUIRE(app.get(n).value == 77);
  struct Control {
    App &app;
    std::atomic<bool> checked{false};
  } control{app};
  REQUIRE(app.post(
      [](void *p) {
        auto &c = *static_cast<Control *>(p);
        REQUIRE(c.app.stop() == Error::Unsafe);
        c.checked = true;
      },
      &control));
  until([&] { return control.checked.load(); });
  {
    App::StopGuard guard(app);
  }
  REQUIRE(!app.ready());
  check(true, "temporary descriptor, scoped post, admission errors and FIFO "
              "statistics");
}

int main() {
  api();
  ordered(false);
  ordered(true);
  defaultBurst();
  pendingRead();
  delayed(false);
  delayed(false, true);
  delayed(true);
  bounds();
  cycles();
  partial();
  modal();
  owner();
  return failures ? 1 : 0;
}
