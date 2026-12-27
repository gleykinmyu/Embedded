#include <nexEvent.hpp>
#include <serial/simulator.hpp>
#include <timing/timestamp.hpp>
#include <array>
#include <cstdio>

// Only Nextion::Event is linked, so its public dependencies must carry the clock configuration.
#ifdef EXPECT_TIMESTAMP_BYTES
static_assert(sizeof(timing::Timestamp) == EXPECT_TIMESTAMP_BYTES);
#endif

int main() {
    serial::Simulator uart;
    serial::BufferedPort<serial::Simulator, 16, 16> port(uart);
    if (port.open({.baud = 115200}) != io::Status::Ok)
        return 1;
    nex::AppUI<2> app(port, {320, 240}, {[]() noexcept -> std::uint32_t { return 0; }});
    app.requestCurrentPage();
    app.update();

    constexpr std::array<std::uint8_t, 9> query{'s', 'e', 'n', 'd', 'm', 'e', 0xff, 0xff, 0xff};
    std::size_t sent = 0;
    for (int tick = 0; tick < 32; ++tick) {
        if (uart.pending())
            port.irq();
        std::uint8_t byte;
        if (!uart.finish(byte))
            continue;
        if (sent == query.size() || byte != query[sent++])
            return 2;
    }
    if (sent != query.size() || !port.txIdle())
        return 3;
    std::puts("sendme + FF FF FF");
    return 0;
}
