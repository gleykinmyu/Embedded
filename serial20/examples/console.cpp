#include <array>
#include <serial/simulator.hpp>
int main() {
  serial::Simulator uart;
  serial::BufferedPort<serial::Simulator, 16, 4> port(uart);
  if (port.open({.baud = 250000}) != io::SResult::Ok)
    return 1;
  constexpr std::array<uint8_t, 6> message{'h', 'e', 'l', 'l', 'o', '!'};
  io::ConstBytes remaining = message;
  size_t seen = 0;
  for (unsigned tick = 0; tick < 30; ++tick) {
    if (!remaining.empty()) {
      auto r = port.write(remaining);
      remaining = remaining.subspan(r.count);
      if (!r && r.result != io::SResult::WouldBlock)
        return 2;
    }
    if (uart.pending())
      port.irq();
    uint8_t sent;
    if (uart.finish(sent))
      uart.inject(sent);
    if (uart.pending())
      port.irq();
    uint8_t byte;
    auto r = port.read({&byte, 1});
    if (!r && r.result != io::SResult::WouldBlock)
      return 3;
    if (r.count && (seen >= message.size() || byte != message[seen++]))
      return 4;
    if (seen == message.size() && port.txIdle())
      return port.close() == io::SResult::Ok ? 0 : 5;
  }
  return 6;
}
