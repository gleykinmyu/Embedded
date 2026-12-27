// Included after the binary panel fixture.
#include "nex/reader20.hpp"
#include "nex/discovery.hpp"
#include <io/buffer.hpp>
#include <mem/algorithm.hpp>
#include <serial/simulator.hpp>
struct TestPort final : serial::IPort {
  BinaryPanel panel;
  serial::Config settings{.baud = 115200};
  unsigned changes = 0;
  using R = io::Status;
  R open(const serial::Config &c) noexcept override { return configure(c); }
  R configure(const serial::Config &c) noexcept override {
    ++changes;
    if (changes == 1)
      return R::WouldBlock;
    settings = c;
    return R::Ok;
  }
  serial::Config config() const noexcept override { return settings; }
  bool isOpen() const noexcept override { return panel.opened; }
  R close() noexcept override {
    panel.close();
    return R::Ok;
  }
  size_t writable() const noexcept override { return 3; }
  size_t available() const noexcept override { return panel.available(); }
  R discardRx() noexcept override { return R::Ok; }
  R discardTx() noexcept override { return R::Ok; }
  bool txIdle() const noexcept override { return panel.drain; }
  R sync() noexcept override { return txIdle() ? R::Ok : R::WouldBlock; }
  serial::Status status() const noexcept override { return {}; }
  serial::Status takeErrors() noexcept override { return {}; }
  io::Result<std::size_t> write(io::ConstBytes b) noexcept override {
    auto n = panel.write(b.data(), std::min<size_t>(3, b.size()));
    return {n == b.size() ? R::Ok : R::WouldBlock, n};
  }
  io::Result<std::size_t> read(io::Bytes b) noexcept override {
    auto n = b.empty() ? 0 : panel.read(b.data(), b.size());
    return {n ? R::Ok : R::WouldBlock, n};
  }
};
// Result errors need not be latched in status(). Never accept a corrupt
// final byte and never replay the prefix after a short write.
struct FaultPort final : Panel {
  io::Result<std::size_t> reply{io::Status::Ok, 0};
  uint8_t first{};
  io::Result<std::size_t> write(io::ConstBytes b) noexcept override {
    first = b.front();
    return reply;
  }
  io::Result<std::size_t> read(io::Bytes b) noexcept override {
    b.front() = 0x05;
    return reply;
  }
};
static void embedded20() {
  {
    FaultPort fault;
    using R = io::Status;
    using T = nex::TxFramer;
    T tx;
    uint8_t data[] = {10, 20, 30};
    REQUIRE(tx.beginRaw(data, 3));
    fault.reply = {R::WouldBlock, 2};
    REQUIRE(tx.tick(fault) == T::Status::WaitTxSpace && tx.totalWritten() == 2);
    fault.reply = {R::DataError, 1};
    REQUIRE(tx.tick(fault) == T::Status::Closed && fault.first == 30);
    REQUIRE(tx.totalWritten() == 3);
    REQUIRE(nex::wire::read(fault, data, 1).failed());
    constexpr uint32_t rates[] = {9600, 250000};
    REQUIRE(discover(fault, 115200, rates, 50).error == Error::Disconnected);
    REQUIRE(fault.config().baud == 115200);
    fault.reply = {R::Ok, 2};
    REQUIRE(nex::wire::read(fault, data, 1).failed());
    REQUIRE(nex::wire::write(fault, data, 1).failed());
    fault.reply = {R::WouldBlock, 0};
    REQUIRE(!nex::wire::read(fault, data, 1).failed());
    REQUIRE(panelInfo(fault, 115200, 20).error == Error::Timeout);
  }
  serial::Simulator hw;
  serial::BufferedPort<serial::Simulator, 2, 2> port(hw);
  REQUIRE(port.open({.baud = 250000}) == io::Status::Ok);
  hw.inject(1, serial::Error::Framing);
  port.irq();
  REQUIRE(nex::wire::status(port) == nex::wire::Status::DataError);
  nex::wire::clear(port);
  REQUIRE(nex::wire::status(port) == nex::wire::Status::OK);
  uint8_t bytes[] = {42, 0, 255, 255, 7};
  REQUIRE(port.write(bytes).value == 2 && !port.txIdle());
  REQUIRE(port.discardTx() == io::Status::Ok);
  REQUIRE(port.txIdle());
  for (bool buffered : {false, true}) {
    TestPort wire;
    Ui ui;
    Application<ServiceConfig> app(wire, ui);
    Transfer transfer(app, 600);
    io::MemoryStream raw{io::ConstBytes(bytes)};
    io::StaticBufferedReader<3> cache(raw);
    ReaderSource source(buffered ? static_cast<io::IByteReader &>(cache)
                                 : static_cast<io::IByteReader &>(raw));
    nex::TftUpload image(source);
    auto req = Transfer::upload(image, 5,
                                uploadOptions(wire, "NX8048P050_011", 250000));
    REQUIRE(app.start());
    until([&] { return app.ready(); });
    REQUIRE(app.serviceOnPage(transfer, req, app.currentPage()) == Error::Ok);
    REQUIRE(image.acknowledged() == 5);
    REQUIRE(app.stop() == Error::Ok);
    REQUIRE(wire.settings.baud == 115200 && wire.changes == 3);
    REQUIRE(wire.panel.captured == std::vector<uint8_t>(bytes, bytes + 5));
  }
}
