#include <modbus/slave.hpp>
#include <serial/simulator.hpp>
#include <cassert>
#include <cstdio>

using namespace modbus;
struct Enabled : U16 {};
struct Color : U16 {};
struct Label : Utf8String<32> {};
struct Clicks : U16 {};
struct Pressed : Bit {};
using Buttons =
    Bank<6, Holding<Enabled, Color, Label>, Input<Event<Clicks>>, Discrete<Event<Pressed>>>;
using Map = StaticMap<Buttons>;
static_assert(Map::eventCount == 12 && Map::areaCount == 3);

// This single-node example drives the clock explicitly. The board adapter
// supplies a real activity latch and the physical 0xff symbol instead.
struct Line {
    bool begin() noexcept { return true; }
    fast::Line activity() noexcept { return fast::Line::Quiet; }
    bool dominant() noexcept { return true; }
    void end() noexcept {}
};
static uint32_t now;
static uint32_t micros() noexcept {
    return now;
}

int main() {
    Buttons buttons;
    if (!buttons.set<Label>(0, "Start"))
        return 7;
    Map registers;
    if (!registers.add(buttons, {.holding = 0, .input = 100, .discrete = 0}))
        return 1;
    serial::Simulator hw;
    serial::BufferedPort<serial::Simulator, 32, 32> uart(hw);
    if (uart.open({.baud = 115200, .stopBits = serial::StopBits::Two}) != io::Status::Ok)
        return 2;
    Workspace<> workspace;
    Line line;
    FastModbus fastBus(line, 115200, 11, 12);
    Slave slave(RtuTransport{uart, micros}, registers, workspace, fastBus);
    if (!slave.begin({.address = 17, .serialNumber = 0x0d005ca8}))
        return 3;

    registers.update([&] {
        buttons.set<Pressed>(0, true);
        buttons.set<Clicks>(0, 1);
    });
    // A real UART receiver would supply this frame and its end timestamp.
    workspace.rx = {17, 4, 0, 100, 0, 1};
    auto size = fast::seal(workspace.rx.data(), 6);
    if (slave.submit({size, now}) != io::Status::WouldBlock)
        return 4;
    uint8_t response[7]{};
    size_t n = 0;
    while (slave.busy()) {
        ++now;
        slave.poll();
        uart.irq();
        uint8_t byte;
        if (hw.finish(byte)) {
            if (n == sizeof(response))
                return 5;
            response[n++] = byte;
        }
    }
    if (n != 7 || fast::crc(response, 7) || fast::be(response + 3) != 1)
        return 6;
    std::printf("Map %zu, workspace %zu, slave %zu, fast %zu bytes\n", sizeof(registers),
                sizeof(workspace), sizeof(slave), sizeof(fastBus));
}
