#pragma once
#include "../app.hpp"
#include "bench.h"
#include <stm32f4/usb_cdc.hpp>

#ifdef BENCH_DISK_SERVICE
#include <storage/commands.hpp>
inline storage::Commands* diskCommands{};
#endif

#ifdef BENCH_RAM_DISK
struct SdTraffic {
    uint32_t width{}, reads{}, sectors{}, writes{}, retries{}, next{}, first{}, run{}, longest{},
        base{};
    void record(bool write, uint32_t address, uint32_t count) noexcept {
        if (write) {
            ++writes;
            run = 0;
            return;
        }
        ++reads;
        sectors += count;
        if (!run || address != next) {
            first = address;
            run = 0;
        }
        next = address + count;
        run += count;
        if (run > longest) {
            longest = run;
            base = first;
        }
    }
};
inline SdTraffic traffic;
#endif

// Drain the current response before consuming another command.
inline bool consoleReady(const stm32f4::UsbCdcStream& stream,
                         const demo::Terminal& terminal) noexcept {
    const auto state = stream.readiness();
    return state.writable && (state.readable || terminal.outputPending());
}

// One foreground pass per wakeup. Never parse or format in the IRQ.
class BenchService {
#ifdef BENCH_SD
    static void cpu(svc::Reply& r, svc::Text, const demo::View&, const svc::Counters&,
                    demo::Table) noexcept {
        r.field("us=", bench_metrics.elapsed_us);
        r.field(" sleep=", bench_metrics.sleep_us);
        r.field(" irq=", bench_metrics.usb_irqs);
#ifdef BENCH_SD_DMA
        r.field(" dma=", 1);
#else
        r.field(" dma=", 0);
#endif
    }
    static constexpr demo::Entry commands[] = {
        demo::commands[0],
        demo::commands[1],
        demo::commands[2],
        demo::commands[3],
        demo::commands[4],
        {"cpu", "", false, cpu},
#ifdef BENCH_RAM_DISK
        {"sdio", "", false,
         [](svc::Reply& r, svc::Text, const demo::View&, const svc::Counters&,
            demo::Table) noexcept {
             r.field("width=", traffic.width);
             r.field(" reads=", traffic.reads);
             r.field(" sectors=", traffic.sectors);
             r.field(" writes=", traffic.writes);
             r.field(" retries=", traffic.retries);
             r.field(" base=", traffic.base);
             r.field(" longest=", traffic.longest);
         }},
#endif
#ifdef BENCH_DISK_SERVICE
        {"disk", " list|info|mount|unmount|format|export", true,
         [](svc::Reply& r, svc::Text arg, const demo::View&, const svc::Counters&,
            demo::Table) noexcept {
             if (stm32f4_msc_inflight())
                 return r.add("ERR busy");
             diskCommands->run(r, arg);
         },
         true},
#endif
    };
    demo::Terminal terminal{commands};
#else
    demo::Terminal terminal{demo::pums};
#endif
    stm32f4::UsbCdcStream stream;
    demo::Snapshot copy{};
    bool recovering{}, retry{};

public:
    void step(svc::Text identity) noexcept {
        const auto now = HAL_GetTick();
        if (!copy.valid || now - copy.ms >= 10)
            copy = {copy.generation + 1, now, 4, true};

        const bool notified = stm32f4_cdc_take_notification();
        if (!notified && !recovering && !retry) {
#ifdef BENCH_SD_ASYNC
            if (!stm32f4_msc_inflight())
#endif
                return;
        }
        retry = false;
        recovering = stm32f4_cdc_service();
        if (recovering)
            return;
#ifdef BENCH_SD_ASYNC
        // Composite changes CDC slots only in foreground. Skip CDC locks
        // for MSC-only wakeups until the terminal has something to process.
        if (!stm32f4_cdc_has_input() && !terminal.outputPending())
            return;
#endif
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
