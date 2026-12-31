# STM32F4 storage over USB

Use one read-only LUN to inspect a prepared disk. Use one LUN with three
partitions for concurrent Windows access to SD, NOR and RAM. Choose separate
LUNs when each device needs independent eject. All configurations share
the USB bulk transport. A long storage command can delay the next command.

## Component boundaries

| Role | Code | What the application supplies |
| --- | --- | --- |
| CDC | [UsbCdcStream](USB_CDC.md) implements `io::IByteStream` | Session handling and foreground service |
| Storage | [IBlockDevice](../../io20/include/io/block.hpp) | One owner, whole blocks, a finite timeout per call |
| SD | [sd::Device and sd::Dma](README.md) | SDIO clock and pins, exclusive streams, IRQ callbacks and aligned DMA SRAM |
| SPI NOR | [w25q16::Partition and Async](../../drivers/w25q16/README.md) | Exclusive erase-aligned window, SPI device, workspace and monotonic clock |
| RAM | [RamDisk](../../io20/include/io/ram_disk.hpp) | Persistent buffer for the session, in multiples of 512 bytes |
| USB | [UsbComposite](USB_COMPOSITE.md) and [UsbPartitionMap](include/stm32f4/usb_partition_map.hpp) | Device lifetimes, access policy and event loop |
| Local FAT | [FatVolume](../../io20/adapters/fatfs/fat.hpp) and [disk binding](../../io20/adapters/fatfs/diskio.hpp) | FatFs configuration, binding table and exclusive local ownership |

The map implements the block contract and exposes a USB-specific async
backend. It has no console, FatFs, HAL or board dependency in its implementation.
The physical device objects, callbacks and clock must outlive the export.
Never share a live backing buffer between devices. The map rejects repeated
device objects but cannot detect overlapping backing storage.

## Bring-up

Link `stm32f4_usb_composite` and supply the Cube sources and definitions in
[USB configuration](USB_COMPOSITE.md). The target exports the map header.
Link `stm32f4_sd_dma` with ETL for DMA, `stm32f4_io` and `w25q16` for the
STM32 SPI implementation and W25Q16. The RAM driver is header-only in `io20`.
The controller clock, pin assignments, interrupt routing and SD recovery
policy stay in the application. See [board setup](../../console20/bench/main.cpp)
and [DMA wiring](../../console20/bench/sd_dma_board.cpp).

The [two small examples](examples/usb_storage.hpp) compile in the host tests.
Choose one per controller. For a prepared 512-byte block device, construct
`example::ReadOnlyExport view(disk)` and check `view.start()`. For the shared
profile, the following objects belong in long-lived application storage.

```cpp
stm32f4::UsbPartitionMap map(sd, sdAsync, flash, flashAsync, ram, diskId, HAL_GetTick);
stm32f4::UsbComposite usb(map, stm32f4::UsbComposite::Access::Native, map.backend());
auto status = map.initialize(1000);
if (status == io::Status::Ok)
    status = usb.start();
```

Check the result before entering service. All three devices must be ready.
Use a stable, unique nonzero disk ID. The map accepts one primary FAT32
partition in MBR slot 1 (type 0x0B or 0x0C). Provide small FAT12 volumes
with boot sectors at block zero for NOR and RAM. The map advertises type
0x01 for both and does not inspect or format their filesystems. The bench
uses 384 KiB and 80 KiB respectively. Raw MBR writes, gap writes and writes
crossing partition boundaries are denied. The application decides what to
do if initialization fails. Only the bench implements a separate-LUN fallback.

Pass paired begin/poll callbacks for each async device or an empty pair for
synchronous access. Begin must copy writes before returning success.
Poll until completion, including during USB reset with discard set. During
discard the worker must stop delivering reads and finish accepted NOR writes.
Keep servicing `stm32f4_cdc_service()` on USB and DMA notifications and
timeout ticks even with CDC closed. See the [foreground loop](../../console20/bench/service.hpp).
Synchronous fallback paths, including reads spanning regions, can block
foreground service. The clock callback supplies wrapping milliseconds for
one shared timeout across a read or sync. Zero remaining permits immediate
work only. Drain all requests before deinitializing or replacing media.

## Local use and formatting

1. While USB owns a disk, keep local files closed and FatFs unmounted.
   This also applies to a read-only export of a changing log.
2. Eject through the host, wait for `Event::Ejected` and sync the backing
   devices. A cable disconnect or bus reset alone does not grant ownership.
3. Bind FatFs to the physical devices in drive order. Mount only after
   release. For the shared profile, eject and release all three together.
4. Close files and unmount every local volume. Sync, rebuild the map with
   `initialize()`, then check `usb.reinsert()`. On failure keep the group
   offline and diagnose the failing operation.

The optional [disk commands](../../console20/adapters/fatfs/storage/commands.hpp)
require `console20`, include paths `console20/adapters/fatfs`,
`io20/adapters/fatfs`, `third_party/FatFs` and the application's `ffconf.h`.
Compile the two adapter sources `diskio.cpp` and `fat.cpp` with FatFs.
See the [tested configuration](../../console20/bench/storage/ffconf.h) and
[build script](../../console20/bench/build.ps1). Keep the bound disks, ordered
targets and scratch space alive. Pass the arguments after `disk` to
`storage::Commands::run`. Supply release and publish callbacks that check
ownership for the entire group.

Formatting requires an unmounted writable target. It can destroy the SD
partition table. The [confirmation token](USB_COMPOSITE.md) prevents mistakes
but provides no authentication. Restrict the service interface in a product.
RAM contents are volatile. NOR erase/program verification provides no
power-loss atomicity or wear levelling. Keep an independent backup.

See [hardware results and CI coverage](STORAGE_TESTS.md).
