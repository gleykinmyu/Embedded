#pragma once
#include "../core/nexTimeout.hpp"
#include "../core/nexTransferProtocol.hpp"
#include "model.hpp"
namespace nex {
struct PanelInfo {
  uint32_t baud = 0, touch = 0, display = 0, address = 0, firmware = 0, mcu = 0,
           flashBytes = 0;
  String<40> model{};
  String<40> serial{};
  // Model family letter only. Firmware support must be verified separately.
  char series() const {
    auto s = model.view();
    return s.size() > 6 && s.substr(0, 2) == "NX" ? s[6] : '?';
  }
};
inline Result<PanelInfo> parsePanelInfo(View s, uint32_t baud) {
  if (!baud || s.substr(0, transfer::connection.size()) != transfer::connection)
    return {};
  s.remove_prefix(transfer::connection.size());
  for (unsigned char c : s)
    if (c < 33 || c > 126)
      return {};
  View f[7];
  for (unsigned i = 0; i < 6; i++) {
    auto p = s.find(',');
    if (!p || p == View::npos)
      return {};
    f[i] = s.substr(0, p);
    s.remove_prefix(p + 1);
  }
  if (s.find(',') != View::npos)
    return {};
  f[6] = s.substr(0, s.find('-'));
  auto decimal = [](View v, uint32_t &n) {
    if (v.empty())
      return false;
    for (char c : v) {
      if (c < '0' || c > '9' || n > (UINT32_MAX - unsigned(c - '0')) / 10)
        return false;
      n = 10 * n + unsigned(c - '0');
    }
    return true;
  };
  PanelInfo info;
  info.baud = baud;
  auto dash = f[1].find('-');
  if (!decimal(f[0], info.touch) ||
      !decimal(f[1].substr(0, dash), info.display) ||
      (dash != View::npos && (!decimal(f[1].substr(dash + 1), info.address) ||
                              info.address > 65535)) ||
      !info.model.assign(f[2]) || !decimal(f[3], info.firmware) ||
      !decimal(f[4], info.mcu) || !info.serial.assign(f[5]) ||
      !decimal(f[6], info.flashBytes) || !info.flashBytes)
    return {};
  return {info, Error::Ok};
}
// Exclusive, before Application::start(). open(rate) must configure the UART.
template <size_t N>
Result<PanelInfo> discover(wire::Port &io, uint32_t original,
                           const uint32_t (&rates)[N],
                           uint32_t timeoutMs = 650) {
  if (!original || !timeoutMs)
    return {};
  for (auto rate : rates)
    if (!rate)
      return {};
  bool probed = false;
  for (auto rate : rates) {
    if (io.isOpen() && !wire::discardTx(io))
      return {{}, Error::Disconnected};
    if (!wire::open(io, rate))
      continue;
    wire::clear(io);
    if (!wire::discardRx(io))
      break;
    constexpr auto &query = transfer::probe;
    const timing::Timeout timer{os::now(), timeoutMs};
    size_t pos = 0, used = 0;
    constexpr size_t replyCapacity = 160;
    char line[replyCapacity];
    unsigned ff = 0;
    bool invalid = false, failed = false;
    while (!timer.timedOut(os::now())) {
      if (!io.isOpen()) {
        failed = true;
        break;
      }
      if (pos < query.size()) {
        auto sent = wire::write(io, query.data() + pos, query.size() - pos);
        if (sent.failed()) {
          failed = true;
          break;
        }
        pos += sent.count;
      }
      for (unsigned budget = 256; budget; --budget) {
        uint8_t b;
        auto rx = wire::read(io, &b, 1);
        if (rx.failed()) {
          failed = true;
          break;
        }
        if (!rx.count)
          break;
        if (b == Physical::TERM_BYTE) {
          if (++ff < Physical::TERM_COUNT)
            continue;
          if (!invalid && pos == query.size() &&
              wire::status(io) == wire::Status::OK) {
            auto result = parsePanelInfo({line, used}, rate);
            if (result)
              return result;
          }
          used = ff = 0;
          invalid = false;
        } else {
          if (ff || used == sizeof line)
            invalid = true;
          ff = 0;
          if (!invalid)
            line[used++] = char(b);
        }
      }
      if (failed)
        break;
      os::pause();
    }
    // Backpressure can consume the deadline even before the probe is sent.
    probed |= !failed;
  }
  if ((io.isOpen() && !wire::discardTx(io)) || !wire::open(io, original))
    return {{}, Error::Disconnected};
  wire::clear(io);
  if (!wire::discardRx(io))
    return {{}, Error::Disconnected};
  return {{}, probed ? Error::Timeout : Error::Disconnected};
}
inline Result<PanelInfo> panelInfo(wire::Port &io, uint32_t rate,
                                   uint32_t timeoutMs = 650) {
  const uint32_t rates[] = {rate};
  return discover(io, rate, rates, timeoutMs);
}
inline Result<PanelInfo> discover(wire::Port &io, uint32_t original) {
  constexpr uint32_t rates[] = {9600,   115200, 250000, 19200,  31250,
                                38400,  57600,  230400, 256000, 512000,
                                921600, 4800,   2400};
  return discover(io, original, rates);
}
// Pre-start only. Preserve parity, word length and flow control.
template <size_t N>
Result<PanelInfo> discover(serial::IPort &port, const uint32_t (&rates)[N],
                           uint32_t timeoutMs = 650) {
  if (!port.isOpen() || !port.txIdle()) return {};
  return discover(port, port.config().baud, rates, timeoutMs);
}
inline Result<PanelInfo> discover(serial::IPort &port) {
  if (!port.isOpen() || !port.txIdle()) return {};
  return discover(port, port.config().baud);
}
} // namespace nex
