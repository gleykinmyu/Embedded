#pragma once
#include <stm32f4/usb_partition_map.hpp>

namespace example {
// Keep the selected export and all referenced devices alive for the USB session.
// Configure Cube and IRQ dispatch before start(). Service USB in foreground.
struct ReadOnlyExport {
    stm32f4::UsbComposite usb;
    explicit ReadOnlyExport(io::block::IBlockDevice& disk)
        : usb(disk, stm32f4::UsbComposite::Access::ReadOnly) {}
    [[nodiscard]] io::Status start() { return usb.start(); }
};

// Ready media only. The application supplies both async adapters and owns
// the exclusive handoff between local FatFs and USB.
struct SharedExport {
    using Usb = stm32f4::UsbComposite;
    using Disk = io::block::IBlockDevice;
    stm32f4::UsbPartitionMap map;
    Usb usb;

    SharedExport(Disk& sd, Usb::Async sdIo, Disk& flash, Usb::Async flashIo, Disk& ram,
                 uint32_t diskId, uint32_t (*millis)())
        : map(sd, sdIo, flash, flashIo, ram, diskId, millis),
          usb(map, Usb::Access::Native, map.backend()) {}

    [[nodiscard]] io::Status start() {
        const auto status = map.initialize(1000);
        return status == io::Status::Ok ? usb.start() : status;
    }
};
} // namespace example
