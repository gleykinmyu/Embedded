// ATmega328P, 16 MHz. USART0, 19200 8N2, automatic-direction transceiver with no echo.
// Dedicated polling loop. Neither the application nor an ISR may also consume UDR0.
#include <avr/io.h>
#include <modbus/fast/arbitration.hpp>
#include <modbus/protocol/nano_core.hpp>

namespace {
namespace fast = modbus::fast;
constexpr uint32_t baud = 19200;
constexpr uint8_t address = 17;
constexpr uint16_t input = 100;
constexpr uint32_t serialNumber = 0x0d000011UL;
static_assert(F_CPU == 16000000UL, "This example uses Timer1 at 2 MHz");
constexpr uint16_t divider = (F_CPU + 8 * baud) / (16 * baud) - 1;
constexpr uint16_t gapUs = (38500000UL + baud - 1) / baud;

// Poll at least once per 32.768 ms, including during a long discovery round.
uint32_t micros() {
    static uint16_t last;
    static uint32_t elapsed;
    const uint16_t now = TCNT1;
    const uint16_t delta = now - last;
    elapsed += delta >> 1;
    last = now - (delta & 1);
    return elapsed;
}

constexpr uint8_t rxErrors = _BV(FE0) | _BV(DOR0) | _BV(UPE0);
struct AvrPort {
    bool begin() noexcept { return (UCSR0A & _BV(UDRE0)) != 0; }
    fast::Line activity() noexcept {
        const uint8_t flags = UCSR0A;
        if (!(flags & _BV(RXC0)))
            return fast::Line::Quiet;
        const auto value = UDR0;
        return !(flags & rxErrors) && value == 0xff ? fast::Line::Active : fast::Line::Error;
    }
    bool dominant() noexcept {
        if (!(UCSR0A & _BV(UDRE0)))
            return false;
        UDR0 = 0xff;
        return true;
    }
    void end() noexcept {}
};

void send(const uint8_t* response, uint16_t length) {
    while (length--) {
        while (!(UCSR0A & _BV(UDRE0)))
            micros();
        UDR0 = *response++;
        UCSR0A = _BV(TXC0);
    }
    while (!(UCSR0A & _BV(TXC0)))
        micros();
}

uint16_t value;
nmbs_error readInput(uint16_t addr, uint16_t count, uint16_t* out, uint8_t, void*) {
    if (addr != input || count != 1)
        return NMBS_EXCEPTION_ILLEGAL_DATA_ADDRESS;
    *out = value;
    return NMBS_ERROR_NONE;
}
fast::Device<2> device(address, serialNumber);
fast::Schedule modern, legacy;
AvrPort port;
uint8_t request[64], response[64];

void reply(modbus::NanoCore& core, uint16_t bytes, uint32_t end) {
    const auto result = device.handle(request, bytes, response, modbus::NanoCore::dispatch, &core,
                                      sizeof(response));
    if (!result.length)
        return;
    if (result.arb.bits) {
        fast::ArbitrationEngine<AvrPort> engine(port, result.arb.legacy ? legacy : modern);
        if (!engine.start(result.arb, end))
            return;
        while (engine.active())
            engine.step(micros());
        if (engine.state() != fast::State::Won)
            return;
    }
    send(response, result.length);
    device.sent(response, result.length);
}
} // namespace

int main() {
    nmbs_callbacks callbacks;
    nmbs_callbacks_create(&callbacks);
    callbacks.read_input_registers = readInput;
    static modbus::NanoCore core(address, callbacks);
    if (!core.ok() || !device.bind(4, input, 2) || !modern.configure(baud, 11, false, 40) ||
        !legacy.configure(baud, 11, true, 40))
        return 1;
    TCCR1B = _BV(CS11);
    UCSR0A = 0;
    UBRR0 = divider;
    UCSR0C = _BV(USBS0) | _BV(UCSZ01) | _BV(UCSZ00);
    UCSR0B = _BV(RXEN0) | _BV(TXEN0);
    PORTB |= _BV(PB0);
    uint16_t bytes = 0;
    uint32_t end = 0;
    bool damaged = false;
    for (;;) {
        const auto now = micros();
        const auto pin = uint16_t(!(PINB & _BV(PB0)));
        if (pin != value) {
            value = pin;
            device.changeAt(0, value);
        }
        const uint8_t flags = UCSR0A;
        if (flags & _BV(RXC0)) {
            const uint8_t b = UDR0;
            // RXC follows sampling of the first stop bit. Estimate the end of stop bit two.
            end = now + (1500000UL + baud - 1) / baud;
            if (bytes == sizeof(request) || (flags & rxErrors))
                damaged = true;
            else
                request[bytes++] = b;
        } else if (bytes || damaged) {
            // Only event polls and scans need preparation before the first arbitration slot.
            const bool fastPoll = bytes >= 3 && request[0] == 253 &&
                                  (request[1] == 0x46 || request[1] == 0x60) &&
                                  (request[2] == 1 || request[2] == 2 || request[2] == 0x10);
            if (int32_t(now - end) < (fastPoll && !damaged ? 1500 : gapUs))
                continue;
            if (!damaged)
                reply(core, bytes, end);
            bytes = 0;
            damaged = false;
        }
    }
}
