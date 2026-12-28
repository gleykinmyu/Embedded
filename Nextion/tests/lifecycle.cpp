#include "panel.hpp"
#include "nex/components.hpp"
using namespace nex;
struct Small : Config {
  static constexpr unsigned fifo = 1, events = 1, heartbeatMs = 0,
                            timeoutMs = 2000;
};
struct Bounded : Small {
  static constexpr unsigned fifoWaitMs = 30;
};
struct FailureOnly : Small {
  static constexpr Mode mode = Mode::OnFailure;
};

void restart() {
  Panel p;
  Ui ui;
  Application<Small> a(p, ui, Panel::idle);
  Number<> n(a, {"sys0"});
  Application<Small>::StopGuard guard(a);
  for (int i = 0; i < 100; i++) {
    if (i % 5 == 0) {
      p.close();
      REQUIRE(a.start());
      REQUIRE(!a.ready() && a.get(n).error == Error::Disconnected);
      REQUIRE(a.stop() == Error::Ok);
      p.open(250000);
    }
    REQUIRE(a.start() && !a.start());
    until([&] { return a.pagePrepared(4); });
    if (i)
      until([&] { return n.status() == State::Confirmed; });
    REQUIRE(n.write(i) == Error::Ok);
    auto r = a.get(n);
    REQUIRE(r && r.value == i);
    REQUIRE(a.stop() == Error::Ok && !a.ready());
  }
  REQUIRE(!a.statistics().errors && !a.statistics().timeouts);
}

void shutdown() {
  Panel p;
  Ui ui;
  Application<Small> a(p, ui, Panel::idle);
  Number<> n(a, {"sys0"});
  REQUIRE(a.start());
  until([&] { return a.ready(); });
  p.hold = true;
  std::thread active([&] { REQUIRE(a.get(n).error == Error::Stopped); });
  until([&] { return p.count("get sys0"); });
  std::thread queued([&] { REQUIRE(a.get(n).error == Error::Disconnected); });
  until([&] { return !a.fifoAvailable(); });
  std::thread waiting([&] { REQUIRE(n.write(42) == Error::Disconnected); });
  until([&] { return a.statistics().fifoWaits; });
  REQUIRE(a.stop() == Error::Ok);
  active.join();
  queued.join();
  waiting.join();
  p.hold = false;
  REQUIRE(a.start());
  until([&] { return a.pagePrepared(4); });
  REQUIRE(a.get(n) && !p.count("sys0=42"));
  REQUIRE(a.stop() == Error::Ok);
}

void callbacks() {
  Panel p;
  Ui ui;
  Application<Small> a(p, ui, Panel::idle);
  struct Gate {
    Application<Small> &app;
    std::atomic<bool> entered{false}, release{false}, ran{false};
  } gate{a};
  auto mark = [](void *ctx) { static_cast<Gate *>(ctx)->ran = true; };
  REQUIRE(!a.post(mark, &gate) && a.statistics().last == Error::Stopped);
  REQUIRE(a.start());
  until([&] { return a.pagePrepared(4); });
  REQUIRE(!a.post(nullptr) && a.statistics().last == Error::Invalid);
  REQUIRE(!a.postForPage(3, mark, &gate) && a.statistics().cancelled == 1);
  REQUIRE(a.post(
      [](void *ctx) {
        auto &g = *static_cast<Gate *>(ctx);
        REQUIRE(g.app.stop() == Error::Unsafe);
        g.entered = true;
        until([&] { return g.release.load(); });
      },
      &gate));
  until([&] { return gate.entered.load(); });
  REQUIRE(a.post(mark, &gate));
  REQUIRE(!a.post(mark, &gate) && a.statistics().last == Error::Overflow);
  std::atomic<bool> done{false};
  std::thread control([&] {
    REQUIRE(a.stop() == Error::Ok);
    done = true;
  });
  until([&] { return !a.ready(); });
  REQUIRE(!done);
  gate.release = true;
  control.join();
  REQUIRE(a.start());
  until([&] { return a.pagePrepared(4); });
  REQUIRE(a.stop() == Error::Ok && !gate.ran);
}

void bounded() {
  Panel p;
  Ui ui;
  Application<Bounded> a(p, ui, Panel::idle);
  Number<> n(a, {"sys0"});
  REQUIRE(a.start());
  until([&] { return a.ready(); });
  p.hold = true;
  REQUIRE(a.command("sys1=1") == Error::Ok);
  until([&] { return p.count("sys1=1"); });
  REQUIRE(a.navigate(2) == Error::Ok);
  REQUIRE(n.write(42) == Error::Busy);
  REQUIRE(a.statistics().maxFifoWaitMs >= Bounded::fifoWaitMs);
  REQUIRE(a.statistics().timeouts == 0 && n.snapshot() != 42);
  p.hold = false;
  p.inject({1});
  until([&] { return a.pagePrepared(2); });
  REQUIRE(a.stop() == Error::Ok && !p.count("sys0=42"));
}

template <class Profile> void producers() {
  Panel p;
  Ui ui;
  Application<Profile> a(p, ui, Panel::idle);
  REQUIRE(a.start());
  until([&] { return a.pagePrepared(4); });
  auto pages = [&](int base) {
    for (int i = 0; i < 16; i++)
      REQUIRE(a.navigate(uint8_t(base + i)) == Error::Ok);
  };
  std::thread left(pages, 10), right(pages, 40);
  for (int i = 0; i < 16; i++)
    REQUIRE(a.command("sys1=2") == Error::Ok);
  left.join();
  right.join();
  auto result = a.get(Descriptor<int32_t>{{"sys1"}});
  REQUIRE(result && result.value == 2);
  REQUIRE(a.stop() == Error::Ok);
  int next[] = {10, 40};
  for (size_t i = 0; i < p.log.size(); ++i) {
    auto &cmd = p.log[i];
    if (cmd.rfind("page ", 0) != 0)
      continue;
    int page = std::stoi(cmd.substr(5));
    REQUIRE(page == next[page >= 40]++);
    REQUIRE(i + 1 < p.log.size() && p.log[i + 1] == "sendme");
  }
  REQUIRE(next[0] == 26 && next[1] == 56 && p.count("sys1=2") == 16);
  REQUIRE(!a.statistics().errors);
}
template <class Profile> void rejectedPage() {
  struct Reject : Panel {
    void execute(std::string s) override {
      if (s == "page 99") {
        log.push_back(s);
        push({3});
      } else
        Panel::execute(s);
    }
  } p;
  Ui ui;
  Application<Profile> a(p, ui, Panel::idle);
  REQUIRE(a.start());
  until([&] { return a.pagePrepared(4); });
  REQUIRE(a.navigate(99) == Error::Ok);
  auto dp = a.readPageId();
  REQUIRE(dp && dp.value == 4 && p.count("sendme") == 2);
  auto stats = a.statistics();
  REQUIRE(stats.errors == 1 && stats.last == Error::Panel && !stats.timeouts);
  REQUIRE(a.stop() == Error::Ok);
}
void pageRace() {
  Panel p;
  Ui ui;
  Application<Small> a(p, ui, Panel::idle);
  REQUIRE(a.start());
  until([&] { return a.pagePrepared(4); });
  p.hold = true;
  auto send = [&](uint8_t from, uint8_t to, uint8_t error, Error expected) {
    auto previous = p.count("get level.val");
    std::thread reply([&] {
      until([&] { return p.count("get level.val") > previous; });
      if (from != to) {
        p.page = to;
        p.inject({0x66, to});
      }
      p.inject({error});
    });
    auto r = a.get(Descriptor<int32_t>{{"level", Attribute::Value, from}});
    reply.join();
    REQUIRE(r.error == expected);
  };
  send(4, 5, 0x1a, Error::PageChanged);
  REQUIRE(a.statistics().errors == 0 && a.statistics().cancelled == 1);
  send(5, 5, 0x1a, Error::Panel);
  send(5, 6, 0x00, Error::Panel);
  REQUIRE(a.statistics().errors == 2);
  REQUIRE(a.command("level.val=76", 6) == Error::Ok);
  until([&] { return p.count("level.val=76"); });
  p.inject({0x66, 0});
  p.inject({0x1a});
  until([&] { return a.statistics().cancelled == 2; });
  REQUIRE(a.statistics().errors == 2 && a.currentPage() == 0);
  REQUIRE(a.stop() == Error::Ok);
}
void reconnect() {
  Panel p;
  Ui ui;
  Application<Small> a(p, ui, Panel::idle);
  Number<> n(a, {"sys0"});
  REQUIRE(a.start());
  until([&] { return a.pagePrepared(4); });
  n = 77;
  until([&] { return n.status() == State::Confirmed; });
  for (unsigned i = 1; i <= 50; ++i) {
    p.close();
    until([&] { return !a.ready(); });
    p.open(250000);
    until([&] { return a.pagePrepared(4) && n.status() == State::Confirmed; });
    auto s = a.statistics();
    REQUIRE(s.disconnects == i && s.reconnects == i && !s.losses);
  }
  REQUIRE(p.count("sys0=77") == 51);
  REQUIRE(a.stop() == Error::Ok);
}
int main() {
  static_assert(os::tickMillis<100>(123) == 1230);
  static_assert(os::tickMillis<128>(128) == 1000);
  static_assert(os::tickMillis<1024>(1024) == 1000);
  static_assert(os::tickMillis<2000>(3) == 1);
  constexpr uint64_t wrap = uint64_t(1) << 32;
  static_assert(os::tickMillis<1000>(wrap) == 0);
  static_assert(os::tickMillis<1024>(wrap) - os::tickMillis<1024>(wrap - 1) ==
                1);
  static_assert(os::tickMillis<333>(wrap + 333) - os::tickMillis<333>(wrap) ==
                1000);
  pageRace();
  restart();
  for (int i = 0; i < 50; ++i)
    shutdown();
  reconnect();
  rejectedPage<Small>();
  rejectedPage<FailureOnly>();
  callbacks();
  bounded();
  producers<Small>();
  producers<FailureOnly>();
}
