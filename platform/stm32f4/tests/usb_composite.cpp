#include "../../../console20/bench/storage/partitioned.hpp"
#include "usbd_msc_data.h"
#include <io/ram_disk.hpp>
#include <stm32f4/usb_composite.hpp>
#include "usbd_msc.h"
#include <cassert>

using io::Status;
using namespace io::block;

struct Disk final : IBlockDevice {
    unsigned reads{}, writes{};
    State state() const noexcept override { return State::Ready; }
    io::Result<Layout> layout() const noexcept override { return {Status::Ok, {512, 8}}; }
    Status initialize(misc::Millis) noexcept override { return Status::Ok; }
    void deinitialize() noexcept override {}
    Status sync(misc::Millis) noexcept override { return Status::Ok; }
    Status read(Address a, io::Bytes data, misc::Millis timeout) noexcept override {
        assert(!exceptionNumber && timeout && a == 6 && data.size() == 1024);
        ++reads;
        return Status::Ok;
    }
    Status write(Address, io::ConstBytes, misc::Millis) noexcept override {
        ++writes;
        return Status::Ok;
    }
};
extern "C" bool stm32f4_cdc_start() {
    return true;
}

extern "C" bool stm32f4_msc_pending();
extern "C" bool stm32f4_msc_inflight();
extern "C" void stm32f4_msc_cancel();
extern "C" int stm32f4_msc_poll();

static void asyncTest() {
    using Usb = stm32f4::UsbComposite;
    Disk disk;
    struct Fake {
        bool write{}, discarded{};
        Status result{Status::WouldBlock};
    } fake;
    Usb::Async backend{&fake,
                       [](void* ctx, bool write, uint32_t first, io::Bytes data) noexcept {
                           assert(!exceptionNumber && first == 0 && data.size() == 4096);
                           static_cast<Fake*>(ctx)->write = write;
                           return Status::Ok;
                       },
                       [](void* ctx, bool discard) noexcept {
                           auto& f = *static_cast<Fake*>(ctx);
                           f.discarded = discard;
                           return f.result;
                       }};
    auto& storage = stm32f4_msc_storage;
    Usb usb(disk, Usb::Access::Native, backend);
    assert(usb.start() == Status::Ok);
    uint8_t bytes[4096]{};
    assert(storage.read(0, bytes, 0, 8) == 0 && !fake.write);
    assert(stm32f4_msc_pending() && stm32f4_msc_poll() == 0);
    assert(storage.write(0, bytes, 0, 8) != 0);
    stm32f4_msc_cancel();
    assert(!stm32f4_msc_pending() && stm32f4_msc_inflight());
    assert(stm32f4_msc_poll() == 0 && fake.discarded);
    fake.result = Status::Ok;
    assert(stm32f4_msc_poll() == 0 && !stm32f4_msc_inflight());
    assert(storage.write(0, bytes, 0, 8) == 0 && fake.write);
    fake.result = Status::Timeout;
    assert(stm32f4_msc_poll() < 0 && !usb.dirty());
    assert(storage.write(0, bytes, 0, 8) == 0);
    fake.result = Status::WouldBlock;
    assert(stm32f4_msc_poll() == 0 && !usb.dirty());
    fake.result = Status::Ok;
    assert(stm32f4_msc_poll() == 1 && usb.dirty() && !fake.discarded);
    assert(stm32f4_msc_poll() == 0 && !disk.reads && !disk.writes);
    USBD_MSC_BOT_HandleTypeDef bot{};
    USBD_HandleTypeDef controller{{nullptr, &bot}};
    bot.cbw.CB[0] = 0x1b;
    bot.cbw.CB[4] = 2;
    bot.scsi_medium_state = 1;
    stm32f4_msc_in_complete(&controller);
    assert(!bot.scsi_medium_state && storage.ready(0) != 0);
    assert(usb.reinsert() && storage.ready(0) == 0);
}

static void partitionTest() {
    static uint8_t media[128 * 512], nor[768 * 512], ram[160 * 512];
    RamDisk a(media), b(nor), c(ram);
    assert(a.initialize(0) == Status::Ok && b.initialize(0) == Status::Ok &&
           c.initialize(0) == Status::Ok);
    storage::Partitioned group(a, {}, b, {}, c, 42);
    assert(group.initialize(500) == Status::Unsupported);
    media[510] = 85;
    media[511] = 170;
    media[450] = 12;
    media[454] = 63;
    media[458] = 65;
    media[466] = 1;
    assert(group.initialize(500) == Status::Unsupported);
    media[466] = 0;
    assert(group.initialize(500) == Status::Ok);
    uint8_t data[1024]{};
    assert(group.read(0, data, 100) == Status::Ok && data[466] == 1 && data[482] == 1 &&
           media[466] == 0 && data[440] == 42 && !media[440]);
    assert(group.write(0, data, 100) == Status::AccessDenied);
    assert(group.write(127, data, 100) == Status::AccessDenied);
    assert(group.write(2047, data, 100) == Status::AccessDenied);
    assert(group.write(4096 + 159, data, 100) == Status::OutOfRange);
    assert(group.write(UINT32_MAX, data, 100) == Status::OutOfRange);
    auto backend = group.backend();
    for (auto start : {63u, 2048u, 4096u}) {
        data[0] = uint8_t(start / 2048 + 1);
        assert(backend.begin(backend.context, true, start, io::Bytes{data, sizeof data}) ==
               Status::Ok);
        assert(group.sync(500) == Status::WouldBlock);
        assert(backend.poll(backend.context, false) == Status::Ok);
    }
    assert(media[63 * 512] == 1 && nor[0] == 2 && ram[0] == 3);
    assert(group.read(2047, data, 100) == Status::Ok && data[0] == 0 && data[512] == 2);
}
int main(int argc, char**) {
    partitionTest();
    if (argc > 1) {
        asyncTest();
        return 0;
    }
    using Usb = stm32f4::UsbComposite;
    auto& storage = stm32f4_msc_storage;
    assert(storage.ready(0) != 0);
    Disk disk;
    Usb usb(disk, Usb::Access::ReadOnly);
    Disk second;
    Usb logs(second);
    assert(usb.start(&usb) == Status::InvalidArgument);
    uint8_t memory[1024]{};
    RamDisk ram(memory);
    Usb tmp(ram);
    assert(usb.start(&logs, &logs) == Status::InvalidArgument);
    assert(usb.start(&logs, &tmp) == Status::NotReady);
    assert(ram.initialize(0) == Status::Ok);
    assert(usb.start(&logs, &tmp) == Status::Ok && storage.maxLun() == 2);
    uint8_t test[512]{42};
    assert(storage.write(2, test, 1, 1) == 0 && memory[512] == 42);
    test[0] = 0;
    assert(storage.read(2, test, 1, 1) == 0 && test[0] == 42);
    assert(storage.write(2, test, 2, 1) != 0);
    assert(ram.read(UINT32_MAX, test, 0) == Status::OutOfRange);
    assert(ram.write(0, {test, 511}, 0) == Status::InvalidArgument);

    assert(storage.ready(3) != 0 && storage.ready(255) != 0);
    uint8_t data[1024]{};
    assert(storage.ready(0) == 0 && storage.protectedMedia(0));
    assert(storage.write(0, data, 0, 1) != 0 && !disk.writes && !usb.dirty());
    exceptionNumber = 83;
    assert(storage.read(0, data, 6, 2) != 0 && !disk.reads);
    exceptionNumber = 0;
    assert(storage.read(0, data, 7, 2) != 0);
    assert(storage.read(0, data, 6, 2) == 0 && disk.reads == 1);
    USBD_MSC_BOT_HandleTypeDef bot{};
    USBD_HandleTypeDef controller{{nullptr, &bot}};
    bot.cbw.CB[0] = 0x1b;
    bot.cbw.CB[4] = 2;
    stm32f4_msc_in_complete(&controller);
    assert(usb.event() == Usb::Event::Ejected);
    assert(storage.ready(2) == 0);
    bot.cbw.bLUN = 2;
    stm32f4_msc_in_complete(&controller);
    assert(storage.ready(2) != 0 && storage.ready(1) == 0);
    MSC_Mode_Sense6_data[2] = 0x81;
    assert(!storage.protectedMedia(2) && MSC_Mode_Sense6_data[2] == 1);
    assert(storage.write(2, data, 0, 1) != 0 && storage.protectedMedia(255));
    assert(tmp.reinsert() && !tmp.reinsert() && storage.ready(2) == 0 && !tmp.dirty());
    assert(storage.write(1, data, 0, 2) == 0 && second.writes == 1 && logs.dirty() && !usb.dirty());
    assert(storage.read(0, data, 6, 2) != 0 && disk.reads == 1);
}
