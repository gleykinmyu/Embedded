// ELF probes, never flash. The emulator supplies USART2 registers.
#include "stm32f4.hpp"
#include <io/codec.hpp>
#include <mem/id_registry.hpp>
#include <stm32f4xx.h>
#include <timing/software_clock.hpp>
using namespace serial;
volatile unsigned input = 1, result;
#if PROFILE == 1
// Suite43 queue baseline, usable capacity 511 bytes.
struct Old {
    uint8_t bytes[512];
    volatile unsigned head = 0, tail = 0;
    bool push(uint8_t b) {
        if (((tail - head) & 511) == 511)
            return false;
        bytes[tail] = b;
        __DMB();
        tail = (tail + 1) & 511;
        return true;
    }
    bool pop(uint8_t& b) {
        if (head == tail)
            return false;
        b = bytes[head];
        __DMB();
        head = (head + 1) & 511;
        return true;
    }
} q;
#elif PROFILE == 2 || PROFILE == 5
#if PROFILE == 5
mem::RingBuffer<uint8_t, 512, mem::Spsc> q;
#else
mem::RingBuffer<uint8_t, 511, mem::Spsc> q;
#endif
#elif PROFILE >= 3
Stm32F4 hw(*USART2, 16000000);
#if PROFILE == 4
using Policy = Diagnostics;
#else
using Policy = NoDiagnostics;
#endif
BufferedPort<Stm32F4, 512, 512, Policy> port(hw);
#endif
extern "C" __attribute__((noinline)) unsigned start_port() {
#if PROFILE == 3 || PROFILE == 4 || PROFILE == 6
    return unsigned(port.open({.baud = 250000}));
#else
    return 0;
#endif
}
extern "C" __attribute__((noinline)) unsigned step(unsigned v) {
#if PROFILE == 1 || PROFILE == 2 || PROFILE == 5
    uint8_t out = 0;
    return q.push(uint8_t(v)) && q.pop(out) ? out : 999;
#elif PROFILE >= 3
    uint8_t b = uint8_t(v);
    auto w = port.write({&b, 1});
    port.irq();
    auto r = port.read({&b, 1});
    return w.value && r.value && r.status == io::Status::Ok ? b : 999;
#else
    return v;
#endif
}
#if PROFILE == 6
extern "C" __attribute__((noinline)) unsigned control(unsigned op) {
    switch (op) {
    case 0:
        return unsigned(port.setBaud(500000) == io::Status::WouldBlock);
    case 1:
        return unsigned(port.setBaud(500000) == io::Status::Ok);
    case 2:
        return unsigned(port.configure({.dataBits = DataBits::Seven}) == io::Status::Unsupported);
    case 3:
        return unsigned(
            port.configure({.baud = 250000, .dataBits = DataBits::Seven, .parity = Parity::Even}) ==
            io::Status::Ok);
    case 4:
        port.irq();
        return unsigned(port.takeErrors().flags);
    case 5:
        return unsigned(port.close() == io::Status::Ok);
    case 6: {
        uint8_t b = 0xff;
        return unsigned(port.write({&b, 1}).status == io::Status::InvalidArgument);
    }
    default:
        return 0;
    }
}
#endif
int main() {
#if PROFILE == 6
    result = control(input);
#endif
    result = start_port();
    result = step(input);
#if PROFILE == 4
    result = port.statistics().rxBytes;
#endif
}
