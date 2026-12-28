#include "panel.hpp"
#include "nex/application.hpp"
using namespace nex;
struct Test : Config {
  static constexpr unsigned fifo = 1, events = 2, timeoutMs = 300, stallMs = 150,
                            retryMs = 8, heartbeatMs = 0, refreshMs = 10;
};
struct Fail : Test {
  static constexpr Mode mode = Mode::OnFailure;
  static constexpr unsigned heartbeatMs = 80, misses = 2;
};
struct Sink : Ui {
  std::atomic<int> boots{0};
  void onStartup() override { ++boots; }
  std::atomic<int> enters{0}, cancel{0}, events{0}, refresh{0};
  Number<> *field = nullptr;
  void onEnter(uint8_t p) override {
    if (field && p == 5)
      *field = 300;
    ++enters;
  }
  void onRefresh(uint8_t) override { ++refresh; }
  void onCancel() override { ++cancel; }
  void onEvent(const Event &e) override {
    if (e.kind == EventKind::UserComponent && e.component == 0 && e.length == 4 && e.bytes[3] == 255)
      ++events;
  }
};
using App = Application<Test>;
void lifecycle() {
  Panel panel;
  Sink ui;
  App app(panel, ui, Panel::idle);
  Number<> local(app, {"h0", "val", 5}), sys(app, {"sys0"}), b(app, {"bad"}),
      last(app, {"last"});
  ui.field = &local;
  TextData<16> text(app, {"t0", "txt", 4});
  local = 100;
  local = 200;
  sys = 9;
  sys.write(8);
  REQUIRE(sys.snapshot() == 9);
  panel.badMode = true;
  REQUIRE(app.start());
  until([&] { return panel.count("get bkcmd") >= 2; });
  REQUIRE(!app.ready());
  panel.badMode = false;
  until([&] { return ui.enters == 1; });
  panel.inject({102, 4});
  panel.inject({161, 6, 4, 0, 0, 255, 255, 255});
  until([&] { return ui.events == 1; });
  REQUIRE(ui.enters == 1);
  for (int i = 0; i < 10; ++i)
    sys.write(i);
  sys.write(100);
  REQUIRE(app.get(sys).value == 100);
  char s[] = "first";
  text.write(s);
  s[0] = 'X';
  text.write("second"_st);
  auto read = app.get(text);
  REQUIRE(read && View(read.value) == "second" &&
          panel.count("t0.txt=\"first\"") == 1);
  panel.hold = true;
  sys.write(11);
  until([&] { return panel.count("sys0=11"); });
  sys = 42;
  panel.hold = false;
  panel.inject({1});
  until([&] { return panel.count("sys0=42"); });
  REQUIRE(sys.snapshot() == 42);
  panel.hold = true;
  std::thread t([&] {
    auto r = app.get(sys);
    REQUIRE(r && r.value == 7);
  });
  until([&] { return panel.count("get sys0") == 2; });
  sys = 43;
  panel.hold = false;
  panel.inject({113, 7, 0, 0, 0});
  t.join();
  REQUIRE(sys.snapshot() == 43);
  until([&] { return sys.status() == State::Confirmed; });
  panel.hold = true;
  std::thread tr([&] {
    auto r = app.get(text);
    REQUIRE(r && View(r.value) == "old");
  });
  until([&] { return panel.count("get t0.txt") == 2; });
  text = "new";
  panel.hold = false;
  panel.inject({112, 'o', 'l', 'd'});
  tr.join();
  {
    const auto copy = text.snapshot();
    REQUIRE(copy.view() == "new");
  }
  int32_t a = 0, d = 0, e = 0, f = 0;
  REQUIRE(app.readAll(sys, a, sys, d, b, e, last, f) == Error::Panel);
  REQUIRE(app.statistics().panelCode == PanelStatus::Invalid_VarName_Attr);
  REQUIRE(!a && !d && !panel.count("get last"));
  panel.inject({136});
  until([&] { return ui.enters == 2; });
  REQUIRE(!panel.count("h0.val=200"));
  panel.inject({102, 5});
  until([&] {
    return local.status() == State::Confirmed && panel.count("h0.val=300");
  });
  REQUIRE(!panel.count("h0.val=200"));
  panel.hold = true;
  auto beforeLeave = app.statistics();
  std::thread l([&] { REQUIRE(app.get(local).error == Error::PageChanged); });
  until([&] { return panel.count("get h0.val"); });
  panel.inject({102, 4});
  panel.inject({113, 5, 0, 0, 0});
  l.join();
  REQUIRE(app.statistics().cancelled == beforeLeave.cancelled + 1);
  REQUIRE(app.statistics().errors == beforeLeave.errors);
  REQUIRE(local.snapshot() == 300);
  panel.hold = false;
  app.stop();
}
void faults() {
  Panel p;
  Sink u;
  App app(p, u, Panel::idle);
  Number<> n(app, {"sys0"});
  app.start();
  until([&] { return app.ready(); });
  p.hold = true;
  n.write(1);
  until([&] { return app.statistics().timeouts; });
  p.inject({1});
  p.hold = false;
  until([&] { return app.ready() && n.status() == State::Confirmed; });
  p.hold = true;
  n.write(2);
  until([&] { return p.count("sys0=2"); });
  std::this_thread::sleep_for(std::chrono::milliseconds(10));
  REQUIRE(n.status() == State::Pending);
  p.inject({1});
  until([&] { return n.status() == State::Confirmed; });
  p.budget = 5;
  app.command("sys0=1");
  until([&] { return app.statistics().timeouts == 2; });
  p.hold = false;
  p.budget = 10000;
  until([&] { return app.ready(); });
  app.command("sys1=2");
  until([&] {
    return p.count("sys1=2") && n.status() == State::Confirmed &&
           app.statistics().completed >= 6;
  });
  REQUIRE(!p.count("sys0=sys1=2"));
  p.drain = false;
  n.write(47);
  until([&] { return p.count("sys0=47"); });
  std::this_thread::sleep_for(std::chrono::milliseconds(25));
  REQUIRE(n.status() == State::Pending);
  p.drain = true;
  until([&] { return n.status() == State::Confirmed; });
  p.hold = true;
  REQUIRE(app.get(n).error == Error::Timeout);
  p.hold = false;
  until([&] { return app.ready() && n.status() == State::Confirmed; });
  p.hold = true;
  struct Job {
    App &a;
    Number<> &n;
    std::atomic<int> done{0};
  } job{app, n};
  auto work = [](void *x) {
    auto &j = *static_cast<Job *>(x);
    REQUIRE(!j.a.get(j.n));
    ++j.done;
  };
  REQUIRE(app.post(work, &job));
  until([&] { return p.count("get sys0") == 2; });
  std::thread workers[5];
  for (auto &w : workers)
    w = std::thread(work, &job);
  for (int i = 0; i < 10; ++i)
    p.inject({101, 4, 1, 1});
  until([&] { return app.statistics().losses; });
  p.opened = false;
  for (auto &w : workers)
    w.join();
  until([&] { return job.done == 6 && u.cancel; });
  p.hold = false;
  p.opened = true;
  until([&] { return app.ready(); });
  until([&] { return n.status() == State::Confirmed; });
  p.hold = true;
  std::thread r(work, &job);
  until([&] { return p.count("get sys0") == 3; });
  app.stop();
  r.join();
  REQUIRE(job.done == 7);
}
void heartbeat() {
  Panel p;
  Sink u;
  Application<Fail> app(p, u, Panel::idle);
  Number<> n(app, {"sys1"});
  app.start();
  until([&] { return app.ready(); });
  n.write(5);
  until([&] { return n.status() == State::Sent; });
  until([&] { return p.count("sendme") >= 2; });
  REQUIRE(u.enters == 1);
  p.silent = true;
  until([&] { return !app.ready(); });
  p.silent = false;
  until([&] { return u.enters == 2; });
  app.stop();
}
void startupEvents() {
  Panel p;
  Sink ui;
  App app(p, ui, Panel::idle);
  p.inject({0, 0, 0});
  p.inject({0x88});
  REQUIRE(app.start());
  until([&] { return app.ready() && ui.boots == 1; });
  auto first = app.statistics();
  REQUIRE(first.startups == 1 && first.readyFrames == 1);
  REQUIRE(!first.disconnects && !first.reconnects && !first.errors);
  p.inject({0});
  p.inject({0x70, 0, 0, 0, 0x88});
  until([&] { return app.statistics().rx >= first.rx + 2; });
  REQUIRE(app.statistics().startups == 1 && app.ready());
  p.inject({0, 0, 0});
  p.inject({0x88});
  until([&] { return app.statistics().reconnects == 1 && ui.boots == 2; });
  auto pair = app.statistics();
  REQUIRE(pair.bootSource == BootSource::Preamble && pair.bootLinkValid);
  REQUIRE(pair.disconnects == 1 && pair.startups == 2 && pair.readyFrames == 2);
  REQUIRE(!pair.errors && !pair.timeouts);
  p.silent = true;
  p.inject({0, 0, 0});
  until([&] { return app.statistics().syncTimeouts >= 2; });
  REQUIRE(app.statistics().disconnects == 2 && !app.ready());
  p.silent = false;
  p.inject({0x88});
  until([&] { return app.statistics().reconnects == 2; });
  auto restored = app.statistics();
  REQUIRE(restored.bootSource == BootSource::Preamble && restored.bootLinkValid);
  REQUIRE(restored.disconnects == 2 && restored.readyFrames == 3);
  REQUIRE(!restored.errors && !restored.timeouts && restored.syncAttempts >= 5);
  p.inject({0x88});
  until([&] { return app.statistics().reconnects == 3; });
  REQUIRE(app.statistics().startups == 3 && app.statistics().disconnects == 3);
  app.command("rest");
  until([&] { return p.count("rest"); });
  std::this_thread::sleep_for(std::chrono::milliseconds(Test::timeoutMs + 50));
  REQUIRE(!app.statistics().timeouts && app.statistics().disconnects == 3);
  p.inject({0, 0, 0});
  p.inject({0x88});
  until([&] { return app.statistics().reconnects == 4; });
  REQUIRE(!app.statistics().errors && !app.statistics().timeouts);
  app.stop();
  REQUIRE(app.statistics().disconnects == 4);
}
int main() {
  startupEvents();
  lifecycle();
  faults();
  heartbeat();
  printf("seed=731 app=%zu command=%zu event=%zu\n", sizeof(App),
         sizeof(Command), sizeof(Event));
}
