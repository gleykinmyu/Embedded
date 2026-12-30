#pragma once
#include "../app.hpp"
#include "bench.h"
#include <stm32f4/usb_cdc.hpp>

// Drain the current response before consuming another command.
inline bool consoleReady(const stm32f4::UsbCdcStream& stream,
                         const demo::Terminal& terminal) noexcept {
    const auto state = stream.readiness();
    return state.writable && (state.readable || terminal.outputPending());
}

// One foreground pass per wakeup. Never parse or format in the IRQ.
class BenchService {
    demo::Terminal terminal{demo::pums};
    stm32f4::UsbCdcStream stream;
    demo::Snapshot copy{};
    bool recovering{}, retry{};

public:
    void step(svc::Text identity) noexcept {
        const auto now = HAL_GetTick();
        if (!copy.valid || now - copy.ms >= 10)
            copy = {copy.generation + 1, now, 4, true};

        const bool notified = stm32f4_cdc_take_notification();
        if (!notified && !recovering && !retry)
            return;
        retry = false;
        recovering = stm32f4_cdc_service();
        if (recovering)
            return;
        if (stream.updateSession())
            terminal.reset();
        if (!consoleReady(stream, terminal))
            return;
        bench_poll_count();
        auto work = terminal.poll(stream, {copy, now, identity});
        if (!work.failed && consoleReady(stream, terminal)) {
            // Budget exhausted with unread data: no new OUT will arrive.
            // Unexpected BUSY with no transfer: retry at the next tick.
            if (work.rx || work.tx)
                stm32f4_cdc_notify();
            else
                retry = true;
        }
    }
};
