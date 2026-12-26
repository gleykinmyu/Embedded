#include "examples/suite/src/board.hpp"
#include "panel.hpp"
#include "v1/application.hpp"
using namespace nex::v1;

// Direction names are relative to the MCU. A broken wire never blocks TXE.
struct Cable : Panel {
  std::atomic<bool> cutRx{false}, cutTx{false};
  size_t write(const uint8_t *p, size_t n) override {
    return cutTx ? n : Panel::write(p, n);
  }
  size_t read(uint8_t *p, size_t n) override {
    if (!cutRx)
      return Panel::read(p, n);
    while (Panel::read(p, n)) {
    }
    return 0;
  }
};
struct Profile : Config {
  static constexpr unsigned timeoutMs = 250, retryMs = 70, heartbeatMs = 0, fifo = 3;
};
struct Sink : Ui {
  std::atomic<unsigned> touches{0};
  void onEvent(const Event &e) override {
    if (e.kind == EventKind::Touch)
      ++touches;
  }
};
void sever(bool tx) {
  Cable p;
  Sink ui;
  Application<Profile> app(p, ui, Panel::idle);
  Number<> n(app, {"sys0"});
  REQUIRE(app.start());
  until([&] { return app.pagePrepared(4); });
  REQUIRE(n.write(21) == Error::Ok);
  REQUIRE(app.get(n).value == 21);
  p.cutTx = tx;
  p.cutRx = !tx;
  p.inject({0x65, 4, 1, 1});
  REQUIRE(n.write(42) == Error::Ok);
  auto queued = app.get(n);
  REQUIRE(queued.error == Error::Disconnected);
  REQUIRE(n.status() != State::Confirmed && !app.ready());
  REQUIRE(app.statistics().timeouts == 1);
  REQUIRE(p.count("sys0=42") == size_t(!tx));
  REQUIRE(ui.touches == unsigned(tx));
  until([&] { return app.statistics().syncTimeouts >= 1; });
  REQUIRE(!app.ready());
  p.cutRx = p.cutTx = false;
  until([&] { return app.pagePrepared(4) && n.status() == State::Confirmed; });
  auto result = app.get(n);
  REQUIRE(result && result.value == 42);
  auto stats = app.statistics();
  REQUIRE(stats.disconnects == 1 && stats.reconnects == 1 && !stats.losses);
  app.stop();
  printf("PASS MCU %s open, no false ACK, restored 42\n", tx ? "TX" : "RX");
}
static void faults() {
  board::Serial port;
  USART2->SR = USART_SR_TC;
  auto &link = port.link;
  constexpr unsigned capacity = 512;
  REQUIRE(nex::wire::open(link, 115200) && USART2->BRR == 139);
  REQUIRE(!nex::wire::open(link, 0) && !nex::wire::open(link, 2000000));
  REQUIRE(nex::wire::open(link, board::baud) && USART2->BRR == 64);

  USART2->SR = USART_SR_RXNE | USART_SR_ORE | USART_SR_NE;
  port.interrupt();
  USART2->SR = USART_SR_RXNE | USART_SR_FE | USART_SR_PE;
  port.interrupt();
  REQUIRE(!link.available());
  nex::wire::clear(link);
  auto d = port.diagnostics();
  REQUIRE(d.ore == 1 && d.fe == 1 && d.ne == 1 && d.pe == 1 && !d.overflow);
  REQUIRE(d.lastFlags == 3 && d.lastMs == 456);
  USART2->SR = USART_SR_RXNE;
  for (unsigned i = 0; i <= capacity; i++)
    port.interrupt();
  d = port.diagnostics(true);
  REQUIRE(link.available() == capacity && d.overflow == 1 && !d.lastFlags);
  REQUIRE(nex::wire::status(link) == nex::wire::Status::OverFlowRX);
  d = port.diagnostics();
  REQUIRE(!d.ore && !d.fe && !d.ne && !d.pe && !d.overflow && !d.lastMs);
  printf("PASS simulated F407 flags, RX overflow, snapshot and reset\n");
}
static void clockDividers() {
  for (bool pll : {false, true}) {
    SystemCoreClock = pll ? 168000000U : 16000000U;
    RCC->CFGR = pll ? 0x940aU : 0U; // RCC_CFGR read from both bench runs
    USART2->SR = USART_SR_TC;
    board::setup();
    REQUIRE(USART1->BRR == (pll ? 336U : 64U));
    board::Serial port;
    auto &link = port.link;
    REQUIRE(nex::wire::open(link, board::baud));
    REQUIRE(USART2->BRR == (pll ? 168U : 64U));
  }
  SystemCoreClock = 16000000U;
  RCC->CFGR = 0;
  uart1 = uart2 = {};
}

int main() {
  clockDividers();
  faults();
  sever(false);
  sever(true);
  Cable p;
  Sink ui;
  Application<Profile> app(p, ui, Panel::idle);
  Number<> n(app, {"sys0"});
  REQUIRE(app.start());
  until([&] { return app.pagePrepared(4); });
  std::atomic<bool> stop{false};
  std::thread worker([&] {
    int i = 0;
    while (!stop) {
      REQUIRE(n.write(++i) == Error::Ok);
      auto v = app.get(n);
      REQUIRE(v && v.value == i);
    }
  });
  until([&] { return p.count("get sys0") > 0; });
  for (int i = 0; i < 30; ++i) {
    uint8_t target = i % 2 ? 4 : 5;
    REQUIRE(app.navigate(target) == Error::Ok);
    until([&] { return app.pagePrepared(target); });
  }
  stop = true;
  worker.join();
  auto s = app.statistics();
  REQUIRE(!s.errors && !s.timeouts && !s.disconnects && !s.losses);
  app.stop();
  printf("PASS 30 page switches, %zu verified reads\n", p.count("get sys0"));
}
