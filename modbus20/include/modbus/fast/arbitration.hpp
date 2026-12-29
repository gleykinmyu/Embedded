#pragma once
#include <timing/timeout.hpp>
#include <modbus/fast/device.hpp>

namespace modbus {
namespace fast {
enum class State : uint8_t { Idle, Waiting, Listening, Driving, Won, Lost, Late, Error };
enum class Line : uint8_t { Quiet, Active, Error };

// Optional dynamic binding. Static ports implement the same operations directly.
// One owner. begin() acquires the line and clears the latch. activity() consumes
// all completed peer symbols since the preceding boundary. No self echo.
// dominant() starts 0xff immediately. end() restores RX even on cancellation.
struct IArbitrationPort {
    virtual bool begin() noexcept = 0;
    virtual Line activity() noexcept = 0;
    virtual bool dominant() noexcept = 0;
    virtual void end() noexcept = 0;

protected:
    ~IArbitrationPort() = default;
};

// Compute once per UART profile, outside the time-critical loop.
class Schedule {
    uint32_t first_ = 0, whole_ = 0, fraction_ = 0, baud_ = 0, initialPhase_ = 0;
    uint16_t tolerance_ = 0, guard_ = 0;
    bool legacy_ = false;

public:
    bool configure(uint32_t baud, uint8_t symbolBits, bool legacy, uint16_t toleranceUs,
                   uint8_t stops = 0) noexcept {
        baud_ = 0;
        if (baud < 1200 || baud > 1000000 || symbolBits < 10 || symbolBits > 12)
            return false;
        if (stops > 2)
            return false;
        const auto timing = Arbitration::timing(baud, symbolBits, stops);
        const uint32_t window = legacy ? 20 : timing.slotBits;
        const uint32_t numerator = window * 1000000UL;
        whole_ = numerator / baud;
        fraction_ = numerator % baud;
        const uint32_t character = (symbolBits * 1000000UL + baud - 1) / baud;
        if (whole_ <= character + toleranceUs || toleranceUs >= character)
            return false;
        first_ = legacy ? (44000000UL + baud - 1) / baud : timing.firstUs;
        // Legacy rounds the combined preamble and slot time only once.
        initialPhase_ = legacy ? 44000000UL % baud : 0;
        // Keep the last slot boundary for loss detection. The response
        // follows one WB character later (two stop periods on the wire).
        const uint32_t bits = symbolBits + (stops == 1 || symbolBits == 10);
        guard_ = !legacy && (baud == 9600 || baud == 19200 || baud == 38400 ||
                             baud == 57600 || baud == 115200)
                     ? uint16_t(((bits * 1000000UL + 100000UL) + baud / 2) / baud + 4)
                     : 0;
        baud_ = baud;
        legacy_ = legacy;
        tolerance_ = toleranceUs;
        return true;
    }
    bool accepts(Arbitration a) const noexcept {
        return baud_ && a.legacy == legacy_ &&
               (a.bits == 32 || (a.bits == 12 && !legacy_ && a.key < 4096));
    }
    uint32_t first() const noexcept { return first_; }
    uint32_t initialPhase() const noexcept { return initialPhase_; }
    uint16_t responseGuard() const noexcept { return guard_; }
    uint16_t tolerance() const noexcept { return tolerance_; }
    // Increment ceil(i*window/baud) without division or accumulating roundoff.
    uint32_t advance(uint32_t& phase) const noexcept {
        uint32_t delta = whole_;
        if (!phase && fraction_)
            ++delta;
        phase += fraction_;
        if (phase > baud_)
            ++delta;
        if (phase >= baud_)
            phase -= baud_;
        return delta;
    }
};

template<class Port = IArbitrationPort>
class ArbitrationEngine {
    Port& port;
    const Schedule& schedule;
    timing::TimeoutUs timer{};
    Arbitration plan{};
    uint32_t next = 0, phase = 0;
    uint8_t slot = 0;
    State result = State::Idle;

    State finish(State s) noexcept {
        if (active())
            port.end();
        timer.stop();
        return result = s;
    }

public:
    // Both references must outlive the engine. Keep schedule fixed during a round.
    ArbitrationEngine(Port& p, const Schedule& s) noexcept : port(p), schedule(s) {}
    ArbitrationEngine(const ArbitrationEngine&) = delete;
    ArbitrationEngine& operator=(const ArbitrationEngine&) = delete;
    ~ArbitrationEngine() { cancel(); }
    bool active() const noexcept { return timer.isRunning(); }
    State state() const noexcept { return result; }
    uint32_t nextDeadline() const noexcept { return next; }
    uint16_t responseGuard() const noexcept { return schedule.responseGuard(); }
    uint8_t index() const noexcept { return slot; }
    void cancel() noexcept { finish(State::Idle); }

    // frameEnd is the timestamp of the last stop bit in the caller's micros domain.
    bool start(Arbitration a, uint32_t frameEnd) noexcept {
        if (active())
            return false;
        if (!schedule.accepts(a) || !port.begin()) {
            result = State::Error;
            return false;
        }
        plan = a;
        slot = 0;
        phase = schedule.initialPhase();
        next = frameEnd + schedule.first();
        timer.start(frameEnd, schedule.first());
        result = State::Waiting;
        return true;
    }
    State step(uint32_t now) noexcept {
        if (!timer.timedOut(now))
            return result;
        if (uint32_t(now - next) > schedule.tolerance())
            return finish(State::Late);
        const Line line = port.activity();
        if (line == Line::Error)
            return finish(State::Error);
        if (line == Line::Active && result != State::Driving)
            return finish(State::Lost);
        if (slot == plan.bits)
            return finish(State::Won);
        if (plan.dominant(slot)) {
            if (!port.dominant())
                return finish(State::Error);
            result = State::Driving;
        } else
            result = State::Listening;
        ++slot;
        const uint32_t delta = schedule.advance(phase);
        timer.start(next, delta);
        next += delta;
        return result;
    }
};
} // namespace fast
} // namespace modbus
