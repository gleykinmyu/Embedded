#include <serial/simulator.hpp>
#include <mem/bip_buffer.hpp>
#include <cobs/codec.hpp>
#include <crc/iso_hdlc.hpp>
#ifdef __AVR__
#include <avr/interrupt.h>
#endif

// AVR freestanding GCC lacks the deleting destructor runtime. The probe
// owns the port on the stack. Any unexpected delete must trap.
void operator delete(void*) noexcept {
    __builtin_trap();
}
void operator delete(void*, std::size_t) noexcept {
    __builtin_trap();
}
static_assert(__cplusplus == 202002L);
using Byte = std::uint8_t;
mem::RingBuffer<Byte, 128, mem::Spsc> small;
mem::BipBuffer<Byte, 256, mem::Spsc> frames;
volatile Byte input = 42;
#ifdef __AVR__
bool checkBuffers(bool enabled) {
    if (enabled)
        sei();
    else
        cli();
    for (unsigned round = 0; round < 4; ++round) {
        for (unsigned i = 0; i < 128; ++i)
            if (!small.push(Byte(i)))
                return false;
        if (small.push(1))
            return false;
        for (unsigned i = 0; i < 128; ++i) {
            Byte v;
            if (!small.pop(v) || v != i)
                return false;
        }
        {
            auto r = frames.reserve(250);
            if (!r)
                return false;
            for (auto& b : r.bytes())
                b = 42;
            if (!r.commit(250) || !frames.consume(249))
                return false;
        }
        {
            auto r = frames.reserve(32);
            if (!r)
                return false;
            r.bytes()[0] = 55;
            if (!r.commit(1))
                return false;
        }
        Byte v;
        if (!frames.pop(v) || v != 42 || !frames.pop(v) || v != 55 || !frames.empty())
            return false;
        if (bool(SREG & _BV(SREG_I)) != enabled)
            return false;
    }
    return true;
}
#endif
int main() {
#ifdef __AVR__
    const auto saved = SREG;
    const bool passed = checkBuffers(false) && checkBuffers(true);
    SREG = saved;
    if (!passed)
        return 7;
#endif
    serial::Simulator hw;
    serial::BufferedPort<serial::Simulator, 256, 16> port(hw);
    if (port.open({}) != io::Status::Ok)
        return 1;
    Byte x = input;
    if (!small.push(x) || !small.pop(x))
        return 2;
    auto r = frames.reserve(8);
    if (!r)
        return 3;
    cobs::Encoder tx(r.bytes());
    if (tx.write(x) != cobs::Status::Ok)
        return 4;
    auto crc = crc::crc32IsoHdlc({&x, 1});
    for (unsigned i = 0; i < 4; ++i)
        if (tx.write(Byte(crc >> (8 * i))) != cobs::Status::Ok)
            return 5;
    auto frame = tx.finish();
    if (!frame || !r.commit(frame.value.size()))
        return 6;
    auto bytes = frames.peek();
    auto sent = port.write(bytes);
    port.irq();
    return !sent || !frames.consume(sent.value);
}
