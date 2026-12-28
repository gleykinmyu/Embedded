#pragma once
#include "../app.hpp"
#include "cdc_stream.hpp"

// One foreground pass per wakeup. Never parse or format in the IRQ.
class BenchService {
    demo::Terminal terminal{demo::pums};
    CdcStream stream;
    demo::Snapshot copy{};
    bool recovering{}, retry{};

public:
    void step(svc::Text identity) noexcept {
        const auto now = HAL_GetTick();
        if (!copy.valid || now - copy.ms >= 10)
            copy = {copy.generation + 1, now, 4, true};

        const bool notified = usb_take_notification();
        if (!notified && !recovering && !retry)
            return;
        retry = false;
        recovering = usb_service();
        if (recovering)
            return;
        if (stream.updateSession())
            terminal.reset();
        if (!stream.ready(terminal.outputPending()))
            return;
        bench_poll_count();
        auto work = terminal.poll(stream, {copy, now, identity});
        if (!work.failed && stream.ready(terminal.outputPending())) {
            // Budget exhausted with unread data: no new OUT will arrive.
            // Unexpected BUSY with no transfer: retry at the next tick.
            if (work.rx || work.tx)
                usb_notify();
            else
                retry = true;
        }
    }
};
