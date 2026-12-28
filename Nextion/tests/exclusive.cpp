#include "panel.hpp"
#include "nex/files.hpp"
using namespace nex;
struct BinaryPanel final : Panel {
  size_t remaining = 0;
  std::atomic<bool> blockPayload{false}, stalled{false};
  bool upload = false, file = false;
  std::vector<uint8_t> captured;
  void execute(std::string s) override {
    if (s == "wept 0,5" || s == "addt 1,0,5" || s.rfind("twfile ", 0) == 0) {
      REQUIRE(mode == 0);
      file = s[0] == 't';
      upload = false;
      remaining = file ? 17 : 5;
      captured.clear();
      push({254});
      return;
    }
    if (s.size() >= 7 && s.substr(s.size() - 7) == "connect") {
      const std::string answer =
          "comok 1,38024-0,NX8048P050_011,99,61488,SERIAL,16777216";
      rx.insert(rx.end(), answer.begin(), answer.end());
      push({});
      return;
    }
    if (s == "whmi-wri 5,250000,0") {
      upload = true;
      file = false;
      remaining = 5;
      captured.clear();
      rx.push_back(5);
      return;
    }
    Panel::execute(s);
  }
  size_t write(const uint8_t *bytes, size_t n) override {
    if (!remaining)
      return Panel::write(bytes, n);
    std::lock_guard<std::mutex> g(lock);
    if (blockPayload) {
      stalled = true;
      return 0;
    }
    REQUIRE(n <= remaining);
    n = std::min(n, size_t(3));
    captured.insert(captured.end(), bytes, bytes + n);
    remaining -= n;
    if (!remaining) {
      if (file || upload)
        rx.push_back(5);
      push({uint8_t(upload ? 136 : 253)});
    }
    return n;
  }
};
struct Image final : nex::TftSource {
  size_t read(uint8_t *out, size_t n) noexcept override {
    std::memset(out, 42, n);
    return n;
  }
};
void binary() {
  BinaryPanel p;
  Ui ui;
  Application<ServiceConfig> app(p, ui, Panel::idle);
  Transfer t(p, 600);
  uint8_t bytes[] = {0, 255, 255, 255, 5};
  app.start();
  for (auto kind : {Transfer::Kind::WriteEeprom, Transfer::Kind::Wave,
                    Transfer::Kind::WriteFile, Transfer::Kind::Upload}) {
    until([&] { return app.ready(); });
    Image source;
    nex::TftUpload upload(source);
    auto r = kind == Transfer::Kind::Upload
        ? Transfer::upload(upload, 5, {"NX8048P050_011", 250000, 250000})
        : kind == Transfer::Kind::Wave ? Transfer::wave(1, WaveChannel::Ch0, bytes)
        : kind == Transfer::Kind::WriteFile ? Transfer::writeFile("\"ram/sample.bin\"", bytes)
        : Transfer::writeEeprom(0, bytes);
    if (kind == Transfer::Kind::WriteFile) {
      Files fs(app, 4);
      REQUIRE(fs.write(t, "ram/sample.bin", bytes) == Error::Ok);
    } else
      REQUIRE(app.serviceOnPage(t, r, app.currentPage()) == Error::Ok);
    if (kind == Transfer::Kind::Upload) {
      REQUIRE(upload.acknowledged() == 5 &&
              p.captured == std::vector<uint8_t>(5, 42));
    } else {
      REQUIRE(p.captured.size() ==
              (kind == Transfer::Kind::WriteFile ? 17 : 5));
      REQUIRE(std::equal(bytes, bytes + 5, p.captured.end() - 5));
    }
  }
  app.stop();
}
void stopBinary() {
  for (auto kind : {Transfer::Kind::WriteEeprom, Transfer::Kind::WriteFile,
                    Transfer::Kind::Upload}) {
    BinaryPanel p;
    Ui ui;
    Application<ServiceConfig> app(p, ui, Panel::idle);
    Transfer transfer(p, 2000);
    Image image;
    nex::TftUpload upload(image);
    uint8_t bytes[5]{};
    auto request = kind == Transfer::Kind::Upload
        ? Transfer::upload(upload, 5, {"NX8048P050_011", 250000, 250000})
        : kind == Transfer::Kind::Wave ? Transfer::wave(1, WaveChannel::Ch0, bytes)
        : kind == Transfer::Kind::WriteFile ? Transfer::writeFile("\"ram/sample.bin\"", bytes)
        : Transfer::writeEeprom(0, bytes);
    REQUIRE(app.start());
    until([&] { return app.pagePrepared(4); });
    p.blockPayload = true;
    std::thread caller([&] {
      REQUIRE(app.serviceOnPage(transfer, request, 4) == Error::Stopped);
    });
    until([&] { return p.stalled.load(); });
    REQUIRE(app.stop() == Error::Ok);
    caller.join();
    auto sent = p.count("bkcmd=2");
    REQUIRE(app.start());
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    REQUIRE(!app.ready() && p.count("bkcmd=2") == sent);
    // Emulate an external reset, including abandoned binary framing.
    {
      std::lock_guard<std::mutex> g(p.lock);
      p.remaining = 0;
      p.blockPayload = false;
      p.rx.clear();
      p.partial.clear();
      p.mode = 1;
    }
    app.panelResetConfirmed();
    until([&] { return app.pagePrepared(4); });
    REQUIRE(app.serviceOnPage(transfer, Transfer::writeEeprom(0, bytes), app.currentPage()) ==
            Error::Ok);
    REQUIRE(app.stop() == Error::Ok);
  }
}
// Hold the quiet-mode handshake until cancellation is recorded.
void cancelBeforePayload() {
  struct Gate : Panel {
    std::atomic<bool> gated{false};
    void execute(std::string s) override {
      if (s == "get bkcmd" && mode == 0) {
        gated = true;
        return;
      }
      Panel::execute(s);
    }
  } p;
  Ui ui;
  Application<ServiceConfig> app(p, ui, Panel::idle);
  Transfer transfer(app);
  std::array<uint8_t, 8> data{};
  REQUIRE(app.start());
  until([&] { return app.pagePrepared(4); });
  std::thread caller([&] {
    REQUIRE(app.serviceOnPage(transfer, Transfer::readEeprom(0, data), 4) == Error::Unsafe);
  });
  until([&] { return p.gated.load(); });
  app.cancelTransfer();
  { std::lock_guard<std::mutex> guard(p.lock); p.numeric(0); }
  caller.join();
  REQUIRE(!p.count("rept 0,8"));
  until([&] { return app.ready(); });
  REQUIRE(app.stop() == Error::Ok);
}
#include "embedded20.inc"
int main() {
  cancelBeforePayload();
  embedded20();
  binary();
  stopBinary();
  Panel p;
  Ui ui;
  Application<ServiceConfig> app(p, ui, Panel::idle);
  Transfer transfer(p, 200);
  uint8_t data[9]{};
  auto read = Transfer::readEeprom(0, std::span{data}.first<5>());
  app.start();
  until([&] { return app.ready(); });
  REQUIRE(app.serviceOnPage(transfer, read, Global) == Error::Unsafe);
  REQUIRE(app.serviceOnPage(transfer, read, 3) == Error::Unsafe);
  REQUIRE(app.serviceOnPage(transfer, Transfer::readEeprom(0, data, 10), 4) ==
          Error::Invalid);
  uint8_t tiny[3]{};
  REQUIRE(app.serviceOnPage(transfer,
                            Transfer::readFile("\"ram/f\"", tiny, 0, 0),
                            4) == Error::Invalid);
  REQUIRE(!p.count("bkcmd=0"));
  p.page = 5; // Display changed page without sendme.
  REQUIRE(app.serviceOnPage(transfer, read, 4) == Error::Unsafe);
  REQUIRE(!p.count("rept 0,5"));
  p.page = 4;
  until([&] { return app.pagePrepared(4); });
  auto syncCount = p.count("bkcmd=3");
  std::thread worker(
      [&] { REQUIRE(app.serviceOnPage(transfer, read, app.currentPage()) == Error::Ok); });
  until([&] { return p.count("rept 0,5"); });
  REQUIRE(app.serviceOnPage(transfer, read, 4) == Error::Busy);
  p.inject({0, 1});
  worker.join();
  REQUIRE(data[1] == 1 && data[4] == 255);
  until([&] { return app.ready(); });
  REQUIRE(p.count("bkcmd=3") == syncCount + 1);
  REQUIRE(app.serviceOnPage(transfer, read, app.currentPage()) == Error::Timeout);
  auto before = p.count("bkcmd=2");
  std::this_thread::sleep_for(std::chrono::milliseconds(400));
  REQUIRE(!app.ready() && p.count("bkcmd=2") == before);
  app.panelResetConfirmed();
  until([&] { return app.ready(); });
  Files fs(app, 4);
  std::thread size([&] {
    auto n = fs.size(transfer, "sd0/log.txt");
    REQUIRE(n && n.value == 4097);
  });
  until([&] { return p.count("rdfile \"sd0/log.txt\",0,0,0"); });
  {
    std::lock_guard<std::mutex> g(p.lock);
    p.rx.insert(p.rx.end(), {1, 16, 0, 0});
  }
  size.join();
  until([&] { return app.ready(); });
  std::thread partial([&] {
    REQUIRE(fs.read(transfer, "sd0/log.txt", data, 0, 1, FileCrc(2)) == Error::Invalid);
    REQUIRE(fs.read(transfer, "sd0/log.txt", data, 4094, 3) == Error::Ok);
  });
  until([&] { return p.count("rdfile \"sd0/log.txt\",4094,3,0"); });
  {
    std::lock_guard<std::mutex> g(p.lock);
    p.rx.insert(p.rx.end(), {255, 255, 255});
  }
  partial.join();
  REQUIRE(data[0] == 255 && data[1] == 255 && data[2] == 255);
  until([&] { return app.ready(); });
  std::thread crc([&] {
    REQUIRE(fs.read(transfer, "sd0/log.txt", data, 0, 9, FileCrc::Modbus) == Error::Unsafe);
  });
  until([&] { return p.count("rdfile \"sd0/log.txt\",0,9,1"); });
  {
    std::lock_guard<std::mutex> g(p.lock);
    p.rx.insert(p.rx.end(),
                {'1', '2', '3', '4', '5', '6', '7', '8', '9', 0, 0});
  }
  crc.join();
  REQUIRE(!app.ready());
  app.panelResetConfirmed();
  until([&] { return app.ready(); });
  std::thread cancel(
      [&] { REQUIRE(app.serviceOnPage(transfer, read, app.currentPage()) == Error::Unsafe); });
  until([&] { return p.count("rept 0,5") == 3; });
  app.cancelTransfer();
  cancel.join();
  REQUIRE(!app.ready());
  app.stop();
}
