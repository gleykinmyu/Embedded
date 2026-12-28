#include "../bench/service.hpp"
#include "cdc.h"
#include <cdc_fixture.hpp>
#include <string>
static bool wakeOnWait, pendingIrq;
static unsigned waits, dispatches;
static void (*onIrq)();
void fake_wfi() {
    assert(primask && !basepri);
    ++waits;
    timer.CNT += 100;
    if (wakeOnWait)
        pendingIrq = true;
}
void fake_restore(uint32_t value) {
    primask = value;
    if (!primask && pendingIrq && enabled) {
        pendingIrq = false;
        OTG_FS_IRQHandler();
    }
}
void fake_dispatch() {
    assert(!primask && !basepri && enabled);
    ++dispatches;
    if (onIrq)
        onIrq();
}
static void sleepCases() {
    for (int consumed : {-1, 0, 2})
        for (bool toggle : {false, true}) {
            connect();
            uint8_t buf[8];
            if (consumed >= 0)
                packet("old");
            if (consumed > 0)
                assert(stream.read({buf, 2}).value == 2);
            auto old = stm32f4_cdc_epoch();
            HAL_PCD_SuspendCallback(nullptr);
            assert(stm32f4_cdc_epoch() != old && stream.sync() == Status::NotOpen);
            if (toggle)
                dtr(false);
            HAL_PCD_ResumeCallback(nullptr);
            HAL_PCD_ResumeCallback(nullptr);
            if (toggle)
                dtr(true);
            assert(stream.updateSession());
            assert(fake_arms == (consumed >= 0 ? 1 : 0));
            assert(stream.read(buf).status == Status::WouldBlock);
            packet("info\n");
            assert(stream.read(buf).value == 5 && !std::memcmp(buf, "info\n", 5));
            assert(fake_arms == (consumed >= 0 ? 2 : 1));
        }
    connect();
    packet("x");
    dtr(false);
    dtr(true);
    assert(fake_arms == 1 && !stm32f4_cdc_has_input());
    packet("");
    assert(fake_arms == 2);
}
static void failures() {
    uint8_t buf[65] = {1, 2, 3, 4};
    connect();
    fake_tx = HAL_ERROR;
    auto result = stream.write({buf, 4});
    assert(result.status == Status::IoError && result.value == 0);
    assert(stream.sync() == Status::IoError && !stream.readiness().writable);
    // Disconnection must span 300 ms even across tick wrap.
    fake_set_ms(UINT32_MAX - 100);
    stm32f4_cdc_service();
    fake_set_ms(HAL_GetTick() + 299);
    stm32f4_cdc_service();
    assert(!fake_resets && !enabled);
    SysTick_Handler();
    stm32f4_cdc_service();
    assert(fake_resets == 1 && enabled && stream.sync() == Status::NotOpen);
    connect();
    submit = USBD_BUSY;
    result = stream.write(buf);
    assert(result.status == Status::WouldBlock && !result.value);
    submit = USBD_OK;
    result = stream.write(buf);
    assert(result.status == Status::WouldBlock && result.value == 64);
    assert(!stream.readiness().writable && stream.sync() == Status::WouldBlock);
    assert(stream.write(buf).value == 0);
    complete();
    assert(stream.readiness().writable && stream.sync() == Status::Ok);
    assert(stream.write({buf, 1}).value == 1);
    HAL_PCD_SuspendCallback(nullptr);
    HAL_PCD_ResumeCallback(nullptr);
    assert(stream.sync() == Status::IoError);
    connect();
    submit = USBD_FAIL;
    assert(stream.write(buf).status == Status::IoError);
    connect();
    setTx = USBD_FAIL;
    assert(stream.write(buf).status == Status::IoError);
    connect();
    setRx = USBD_FAIL;
    assert(stm32f4_cdc_interface.Init() == USBD_FAIL && stream.sync() == Status::IoError);
    connect();
    fake_register = USBD_FAIL;
    stm32f4_cdc_start();
    assert(stream.sync() == Status::IoError);
    for (bool ll : {false, true}) {
        connect();
        packet("last");
        if (ll)
            fake_rx = HAL_ERROR;
        else
            rearm = USBD_FAIL;
        result = stream.read(buf);
        assert(result.status == Status::IoError && result.value == 4 &&
               !std::memcmp(buf, "last", 4));
    }
}
static void consoleRecovery() {
    connect();
    demo::Terminal terminal(demo::pums);
    const demo::View view{{}, 0, "bench"};
    packet("in");
    assert(terminal.poll(stream, view).rx == 2);
    auto epoch = stm32f4_cdc_epoch();
    packet("unused");
    HAL_PCD_SuspendCallback(nullptr);
    HAL_PCD_ResumeCallback(nullptr);
    assert(stm32f4_cdc_epoch() != epoch && !stm32f4_cdc_has_input());
    stream.updateSession();
    terminal.reset();
    packet("fo\n");
    assert(terminal.poll(stream, view).commands == 1);
    assert(std::string_view(reinterpret_cast<char*>(tx), length) == "ERR unknown\r\n.\r\n");
    complete();
    fake_tx = HAL_ERROR;
    packet("info\n");
    auto w = terminal.poll(stream, view);
    assert(w.failed && w.tx == 0 && terminal.stats().errors == 1 && terminal.stats().calls == 1);
    connect();
    stream.updateSession();
    terminal.reset();
    assert(!consoleReady(stream, terminal));
    packet("info\n");
    assert(terminal.poll(stream, view).commands == 1);
    assert(std::string_view(reinterpret_cast<char*>(tx), length) == "bench\r\n.\r\n");
    complete();
    assert(!consoleReady(stream, terminal));
    assert(terminal.stats().calls == 2);
}
static void scheduling() {
    connect();
    demo::Terminal terminal(demo::pums);
    std::string wire;
    packet("help\ninfo\n");
    unsigned polls = 0;
    for (unsigned tick = 0; tick < 10000; tick++) {
        if (consoleReady(stream, terminal)) {
            auto w = terminal.poll(stream, {{}, 0, "bench"});
            assert(!w.failed && w.rx + w.tx <= 32 && w.commands <= 2);
            ++polls;
        }
        if (tick % 1000 == 999 && storage->TxState) {
            wire.append(reinterpret_cast<char*>(tx), length);
            complete();
        }
    }
    assert(polls == 3 && terminal.stats().calls == 2);
    assert(wire == "help\r\ninfo\r\nstatus\r\nstats\r\ninput N\r\n.\r\nbench\r\n.\r\n");
}
static void interruptsAndSleep() {
    connect();
    priority_bits = 0;
    assert(!stm32f4_cdc_start() && !enabled);
    for (uint32_t mask : {0xf0u, 0xe0u}) {
        priority_bits = mask;
        assert(bench_irq_start() && stm32f4_cdc_configure_irq() && usb_priority == 0x80 &&
               basepri == 0);
    }
    basepri = 0x40;
    auto saved = stm32f4_cdc_lock();
    assert(basepri == 0x40);
    stm32f4_cdc_unlock(saved);
    assert(basepri == 0x40);
    basepri = 0;
    assert(!enabled);
    stm32f4_cdc_start();
    assert(enabled && clears);
    stm32f4_cdc_take_notification();
    auto count = dispatches;
    // No polling of HAL when the foreground checks recovery or sees only SysTick.
    for (unsigned i = 0; i < 100; ++i) {
        SysTick_Handler();
        assert(!stm32f4_cdc_service());
    }
    assert(dispatches == count);
    auto outer = stm32f4_cdc_lock();
    auto inner = stm32f4_cdc_lock();
    assert(basepri && !outer && inner == basepri);
    stm32f4_cdc_unlock(inner);
    assert(basepri == inner);
    stm32f4_cdc_unlock(outer);
    assert(!basepri);
    // IRQ before the final sleep check, then IRQ between that check and WFI.
    OTG_FS_IRQHandler();
    OTG_FS_IRQHandler();
    bench_wait();
    assert(waits == 0 && dispatches == count + 2);
    assert(stm32f4_cdc_take_notification() && !stm32f4_cdc_take_notification());
    auto slept = bench_metrics.sleep_us;
    timer.CNT = UINT32_MAX - 50;
    wakeOnWait = true;
    bench_wait();
    wakeOnWait = false;
    assert(bench_metrics.sleep_us - slept == 100 && bench_metrics.elapsed_us == 49);
    assert(!primask && waits == 1 && dispatches == count + 3 && stm32f4_cdc_take_notification());
    bench_wait();
    assert(waits == 2 && !stm32f4_cdc_take_notification());
}

static void foregroundOnly() {
    connect();
    BenchService service;
    auto initial = bench_metrics.polls;
    for (unsigned i = 0; i < 1000; ++i) {
        SysTick_Handler();
        service.step("v3");
    }
    assert(bench_metrics.polls == initial);
    // OUT has 64 bytes and no second interrupt. The first pass consumes 32.
    onIrq = []() { packet(std::string(59, '\n') + "info\n"); };
    OTG_FS_IRQHandler();
    onIrq = nullptr;
    assert(!storage->TxState && stm32f4_cdc_has_input());
    service.step("v3");
    assert(!storage->TxState && stm32f4_cdc_has_input());
    service.step("v3");
    // The terminator consumes the last byte of the second budget.
    assert(!storage->TxState && !stm32f4_cdc_has_input());
    service.step("v3");
    assert(storage->TxState && !stm32f4_cdc_has_input());
    assert(bench_metrics.polls - initial == 3);
    assert(std::string_view(reinterpret_cast<char*>(tx), length) == "v3\r\n.\r\n");
    onIrq = complete;
    OTG_FS_IRQHandler();
    onIrq = nullptr;
    service.step("v3");
    assert(!storage->TxState && !stm32f4_cdc_take_notification());

    onIrq = []() { packet("help\n"); };
    OTG_FS_IRQHandler();
    onIrq = nullptr;
    service.step("v3");
    auto beforeWait = bench_metrics.polls;
    std::string response(reinterpret_cast<char*>(tx), length);
    assert(storage->TxState && !stm32f4_cdc_take_notification());
    for (int i = 0; i < 10000; i++) {
        SysTick_Handler();
        service.step("v3");
    }
    assert(storage->TxState && !stm32f4_cdc_take_notification());
    onIrq = complete;
    OTG_FS_IRQHandler();
    onIrq = nullptr;
    service.step("v3");
    assert(storage->TxState);
    assert(bench_metrics.polls == beforeWait + 1);
    response.append(reinterpret_cast<char*>(tx), length);
    assert(response == "help\r\ninfo\r\nstatus\r\nstats\r\ninput N\r\n.\r\n");
    complete();
}
static void sessionDuringFormatting() {
    connect();
    static constexpr demo::Entry commands[] = {{"swap", "", false,
                                                [](svc::Reply& r, svc::Text, const demo::View&,
                                                   const svc::Counters&, demo::Table) noexcept {
                                                    assert(!basepri && !primask);
                                                    onIrq = []() {
                                                        dtr(false);
                                                        dtr(true);
                                                        packet("info\n");
                                                    };
                                                    OTG_FS_IRQHandler();
                                                    onIrq = nullptr;
                                                    r.add("old");
                                                }},
                                               {"info", "", false, demo::info}};
    demo::Terminal terminal(commands);
    packet("swap\n");
    const demo::View view{{}, 0, "new"};
    auto work = terminal.poll(stream, view);
    assert(!work.tx && !storage->TxState && stm32f4_cdc_has_input());
    assert(stream.updateSession());
    terminal.reset();
    assert(terminal.poll(stream, view).commands == 1);
    assert(std::string_view(reinterpret_cast<char*>(tx), length) == "new\r\n.\r\n");
    complete();
}
static void earlyCompletion() {
    connect();
    uint8_t data[3] = {1, 2, 3};
    completeOnSubmit = true;
    for (unsigned i = 0; i < 1000; ++i) {
        auto result = stream.write(data);
        assert(result.status == Status::Ok && result.value == 3);
        assert(stream.sync() == Status::Ok && stream.readiness().writable);
    }
    completeOnSubmit = false;
}
int main() {
    earlyCompletion();
    sleepCases();
    failures();
    scheduling();
    consoleRecovery();
    interruptsAndSleep();
    foregroundOnly();
    sessionDuringFormatting();
}
