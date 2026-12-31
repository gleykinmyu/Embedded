# STM32F4 USB FS composite device

See the [storage integration guide](STORAGE.md) for reusable components and
the [bench record](STORAGE_TESTS.md) for idle and saturation measurements.

Link one USB target per firmware. Choose stm32f4_usb_composite for CDC ACM
and MSC or stm32f4_usb_cdc for CDC alone. Supply the board clock (48 MHz
USB), PA11/PA12, IRQ dispatch, descriptors, Cube HAL and device sources.
Compile Cube core, CDC, MSC and CompositeBuilder with the same public
definitions as the driver. See console20/bench/build.ps1 for CubeF4 1.28.3.

Initialize an io::block::IBlockDevice with 512-byte sectors before calling
stm32f4::UsbComposite::start() once. Keep the disk, composite instance and
optional gate context alive throughout USB operation. Use UsbCdcStream
as io::IByteStream and service USB recovery as in the CDC example.

start() exposes one LUN. start(&second, &third) exposes three independent block devices. The last two arguments are optional. Composite OTG_FS IRQ masks its own line and signals
the foreground. Call stm32f4_cdc_service() after consuming every USB
notification and while recovering, even when the serial port is closed.
The foreground dispatches one HAL IRQ pass and re-enables the line.
This serializes Cube EP0, CDC and MSC callbacks against reset and eject.
Standalone CDC keeps IRQ dispatch. Do not call the HAL handler separately.

The default storage backend remains synchronous. A slow sector delays the next USB pass and
console work. Tick and other interrupts remain enabled. The bridge requests
250 ms for reads and 2000 ms for writes. Use a bounded backend with exclusive
ownership. UsbComposite::Access::ReadOnly protects even writable devices
at both SCSI mode sense and storage write dispatch.
After a successful host eject, check event() in foreground and sync the disk
before consuming it. Discarded indicates a closed gate at eject. Neither
event permits further transfers on its own. After Ejected, unmount and
sync local volumes before reinsert(). Discarded requires restart.
Unplugging is not ejecting.

## F407 examples

- Run console20/bench/build.ps1 -Msc for the RAM console and ReadOnlyFat.
  Read README.TXT from EMBEDDED while requesting info over CDC.
- Add -Flash -Single Loader and provide the test key and ECC dependency
  for the SingleSlot example. ExchangeDisk uses sector 11 as scratch and
  reserves a 768 KiB application region. Never use this layout on a board
  with data in the scratch area. See console20/bench/single/composite_test.py.

## Real microSD, read-only by default

Build console20/bench/build.ps1 -Sd for RAM. This profile uses the existing
stm32f4::sd::Device with polling at 12 MHz and automatic bus width selection.
Connect SDIO D0..D3 to PC8..PC11, CLK to PC12 and CMD to PD2. Insert the
card before startup. The console reports SD unavailable if initialization
fails. Restart after media changes. There is no live card detection.
Never mount a second filesystem on the same medium while exporting it.

Windows test with an existing non-empty file up to 1 MiB on the SD volume:

    python console20/bench/single/sd_test.py SERIAL D:/example.txt --seconds 180

The test verifies unbuffered reads against a snapshot and checks concurrent
CDC info responses. It does not create or modify files on the card.
The SWD array sd_probe holds status plus one, last HAL error, flags,
sector count and active bus width. A failed wide probe can leave diagnostic
flags even when one-bit fallback succeeded.

F407VG RAM bench with LTO, 3,932,160 sectors, SDIO 12 MHz. The wide
probe timed out and the driver recovered on D0. Over 180 seconds the host
verified 32,075 uncached reads of one 2,156-byte FAT file and 209,971 CDC
replies with a maximum observed round trip of 4.79 ms. This exercises small
reads, not sequential throughput or writes. CDC also responded after eject
and with an injected initialization timeout.

### DMA and writable bench

The -SdDma profile uses the existing sd::Dma adapter. Pass -Etl
with the absolute ETL include directory. DMA2 stream 3 receives and stream 6
transmits on channel 4. SDIO and both DMA IRQs run at the same priority.
The adapter uses an aligned 512-byte SRAM buffer. Foreground waits with
stm32f4_wfi until a completion IRQ or the next 1 ms tick. CPU measurements
include both this wait and main loop sleep. USB dispatch remains synchronous,
so a busy SD card can still delay CDC replies.

Add -SdWrite to either -Sd or -SdDma only with a disposable or backed-up
card. This exports the entire card writable to Windows, including partition
and filesystem metadata. The firmware must not mount it locally. Eject the
volume before resetting or swapping firmware. Both profiles expose a cpu
console command with cumulative TIM2 microseconds, sleep microseconds, USB
IRQ count and the DMA flag.

Use console20/bench/single/sd_bench.py on Windows with pyserial. Supply the
USB serial number and drive letter. The test checks the device identity,
creates a unique 4 MiB file, flushes it, and compares unbuffered reads while
sending info requests. Save the printed token. Eject, reconnect, then repeat
with --verify TOKEN to verify the entire file again and remove only that
test file. Use the same --mib value for both steps. An interrupted test
may leave the file on the card.

#### F407 SDIO comparison

Medians of three 4 MiB sequential file transfers per profile on the same
31,268,536,320-byte FAT32 card, 4-bit SDIO at 12 MHz, 96 MHz core, LTO.
The host issued approximately 49 info requests/s and used unbuffered
64 KiB operations. Write timing includes flushing. TIM2 activity is
100 * (1 - sleep delta / elapsed delta) with WFI overhead counted as sleep.
Each file was compared immediately and again by the other profile after
eject and re-enumeration. Do not halt via SWD during SD transfers.

| Operation | Polling KiB/s | DMA KiB/s | Polling active | DMA active |
| --- | ---: | ---: | ---: | ---: |
| Read | 563.4 | 552.6 | 44.30% | 19.48% |
| Write | 269.3 | 266.1 | 76.32% | 72.18% |

Maximum CDC round trip during writes was 43.50 ms with polling and 48.82 ms
with DMA. The DMA buffer and setup increased static RAM by 716 bytes and
the RAM image by 3,980 bytes. Completion still polls card readiness after
data transfer. These results characterize this card and host only.

### Asynchronous SD profile

Use -SdAsync -Etl <absolute-include-directory> for the RAM bench, adding
-SdWrite only for intentional write tests. The switch implies -SdDma.
Compile all Cube and application units with MSC_MEDIA_PACKET=4096. The
DMA workspace is also 4096 bytes. FS bulk packets remain 64 bytes.

UsbComposite::Async admits one request at a time. Its begin callback must
copy outgoing data into independent storage. The LL bridge holds the next
MSC transfer, including the final CSW and CBW receive, until poll confirms
completion. A bus reset invalidates those continuations. The backend drains
with discard=true and must never copy to an invalidated USB buffer. A late
storage error forces USB recovery without acknowledging a successful write.

Dma::begin starts one bounded multi-sector operation. Dma::poll checks the
IRQ result and issues at most one CMD13 per tick until ready or timeout.
The application retains exclusive ownership and keeps the storage alive.
Service notifications from USB and DMA plus the 1 ms tick while
stm32f4_msc_inflight() is true. The foreground may sleep between events.
This is single-flight scheduling, not overlapping two SD operations.

#### Comparison against the original synchronous DMA build

Same board, card, CPU, LTO and transfer procedure as above. Three new runs
per profile, each using a fresh 4 MiB file and approximately 49 CDC replies
per second. Columns are medians of the three per-run values, except max
which is the worst observed round trip across all three runs.

| Operation | Profile | KiB/s | CPU | CDC p95 ms | CDC max ms |
| --- | --- | ---: | ---: | ---: | ---: |
| Read | DMA 512 B | 554.2 | 19.51% | 0.92 | 4.90 |
| Read | Async 4 KiB | 699.5 | 17.46% | 0.57 | 2.17 |
| Write | DMA 512 B | 266.5 | 72.08% | 3.16 | 45.39 |
| Write | Async 4 KiB | 550.0 | 27.17% | 0.83 | 4.80 |

Static RAM (data + BSS) increased from 4,990 to 12,178 bytes. The RAM image
grew from 30,410 to 31,690 bytes. Stack usage is excluded. In an additional
16 MiB run with --hz 200 the console returned 5,725 replies during writes
and 4,405 during reads. Maximum observed latency was 4.17 ms. These
measurements are specific to this host/card and do not bound latency.

## Sleep during SWD debugging

See [ST ES0182, section 2.2.5](https://www.st.com/resource/en/errata_sheet/dm00037591.pdf#page=10).
With debug sleep or stop enabled, disabled prefetch, nonzero Flash wait
states and a word-aligned WFI/WFE, wakeup may execute unintended instructions.
The bench uses [stm32f4_wfi](include/stm32f4/sleep.h) for both the idle
loop and startup error paths. Keep the three NOPs in the same assembly
statement. The Flash build checks the linked instructions and binary bytes.
Apply this workaround in application sleep code when integrating the driver.

On F407 with GCC 14.3 LTO the original WFI was at 0x08005EA4. With
FLASH_ACR=3 and DBGMCU_CR=7 the fault frame showed PC=0x08005EAC,
CFSR=0x8200 and BFAR=0x41C10824. The TIM2 counter load used a corrupted
base register. The same image with DBGMCU_CR=0 resumed normally.
The fixed image retains the WFI address and works with DBGMCU_CR=7.

For an extended Windows test, pass --seconds 600 to composite_test.py
with a freshly enumerated F407UPDATE volume. The test writes test data,
compares uncached 4 KiB reads while validating CDC replies, and copies
the package at the end. Eject separately to request installation.

### F407 sleep regression run before foreground USB dispatch

GCC 14.3, LTO enabled, 33,536-byte SingleSlot composite loader,
DBGMCU_CR=7. The 600-second read phase used 128,483 uncached reads of
4 KiB each. CDC validated 1,841,756 replies during file operations
(maximum observed host round trip 14.02 ms). A concurrent five-minute
USART1 run validated 113,260 Compact status replies. At the final SWD
sample CFSR and HFSR were zero. Disk eject installed the test application.

Ten further resets with debug sleep enabled passed the disk and CDC test
with --seconds 2 per reset. Eject during an active CDC installation left
ownership with CDC and the installation completed.

## Shared Windows disk with three partitions

Build `console20/bench/build.ps1 -Flash -Partitioned -SdWrite -Etl <include>`.
This includes the disk service and requires Windows support for multiple
partitions on removable media. Use this profile for simultaneous transfers.
The original -DiskService profile keeps independent eject per LUN.

With -Partitioned, the host sees a single USB mass storage disk with three
partitions. Its virtual MBR preserves the existing SD FAT32 partition at the
original offset. The 384 KiB NOR window and the 80 KiB RAM volume start on
1 MiB boundaries beyond the physical SD. The disk signature derives from
the SD CID. Reads of padding return zeros. Raw writes to the partition
table, gaps and across partition boundaries are rejected. No physical
partition table is updated by this mapping. Do not repartition in Windows.
If a drive is missing or the SD lacks one supported primary MBR FAT32
partition, startup falls back to the separate LUN profiles.

Eject the entire device before local service. All three partitions share
one ownership state. Unmount every local filesystem before calling
`disk export sd` (any target re-exports the whole group). Do not reset
without ejecting. Local SD formatting still replaces the physical MBR.
The three_mount.py single-volume eject test refuses this shared mode.

One BOT command is active at a time. The shared host queue removes the
observed inter-LUN starvation. A slow command can still delay the next
one. Write completion waits for NOR verification. The console can run
during erase and page programming. All NOR profiles now use this worker.

For unpaced Windows load, close other applications using the COM port.
Run from console20/bench/single, substituting the actual serial and letters.

    python three_stress.py SERIAL DEF --gap-ms 0 --seconds 600

This mode runs CDC continuously and overwrites, flushes and verifies
128 KiB SD, 16 KiB NOR and 16 KiB RAM per cycle. It rotates NOR writes
through 16 slots (reserve 256 KiB on LOGS). Use test media, as the test
consumes flash erase cycles. Files are created exclusively and removed
only after verification. Each worker records its maximum verification gap.

### Unpaced shared-disk result on STM32F407VG

The initial shared-disk run lasted 602.02 seconds. SD completed 524
write/read pairs, LOGS 518 and RAMDISK 456. Maximum intervals between
successful checks were 2.017, 1.503 and 2.094 seconds respectively.
All files matched after close and reopen. The monitor received 1,097,978
valid CDC replies, with 1.022 ms p95 and 8.907 ms maximum latency. TIM2
measured 71.64% awake time, including CPU work and synchronous SPI
transfers. There were no SD recovery attempts. CHKDSK returned zero
for all three partitions. This test measures progress under contention,
not independent parallel I/O or the peak bandwidth of each device.

The final build (53,816-byte binary) also passed a 181.83 s unpaced
run after a group eject, local mount, rejection of export while mounted,
unmount and re-export. SD, NOR and RAM completed 157, 150 and 136 pairs.
CDC returned 337,569 correct replies (1.001 ms p95, 6.923 ms max).
All three CHKDSK runs passed again. The first prototype without a disk ID
had failed enumeration when Windows attempted to write sector zero.
The synthesized signature avoids writing the physical MBR.

### SDIO idle regression on STM32F407VG

    python three_stress.py SERIAL DEF --idle-seconds 390 --gap-ms 0 --seconds 120

Keep Explorer and other volume users closed. The probe writes and reads
a fresh 64 KiB file without caching, checks for unchanged SD counters
during idle, then verifies the file again before starting the load.
If background I/O interrupts the interval, repeat the test. Failed probes
leave their Ixxxxxx.BIN file for inspection.

On the old firmware a completed DMA read left DCTRL=0x93, DCOUNT=4096
and STA=0x82000 (RXACT and RXFIFOE). Cube's DMA receive completion
rewrites DCTRL to clear DMAEN while preserving DTEN. Clearing the
interrupt mask and flags alone left the receiver running. At 12 MHz
the 0xffffffff-cycle data timer expires after about 358 seconds.
With SD counters unchanged, STA became 0x8 (DTIMEOUT). The next
4 KiB read at LBA 63 triggered recovery within one millisecond.
The driver now disables the data path before clearing completion flags.
After a read, DCTRL and STA should both remain zero through idle.

## F407VG dual storage bench

Build with -Flash -SpiDisk -SdWrite -Etl <absolute-include-directory>.
The image starts at 0x08000000 and replaces the existing boot firmware.
SD uses asynchronous SDIO DMA. SPI1 on PB3..5 and active-low PA15
selects a W25Q16 on this board. Reserve [0x140000, 0x1A0000) explicitly
before using this profile on another board. Back up both chips first.

For initial setup only, add -ProvisionNor. It checks the entire region
for erased bytes before writing FAT12 metadata and publishes sector zero
last. Reflash without this flag for normal use. The normal build checks
the OEM marker, geometry and signature and skips unrecognized NOR media.
Omit -SdWrite for read-only USB access to both media.

Partition maps 512-byte blocks onto 4 KiB erase sectors with one 4 KiB
scratch buffer. The synchronous partition API can delay its caller during erase.
Writes are neither atomic nor wear levelled. Use a snapshot or hand over
exclusive filesystem ownership before exporting live application logs.

Bench with LTO, 35,956-byte image. Concurrent 4 MiB SD and 64 KiB NOR
files verified after reset and again after inversion and reset. During
overwrite the host measured SD 553 and NOR 32.7 KiB/s including flush.
Unbuffered reads measured 696 and 218 KiB/s. CDC peak reached 125 ms
during verification and cleanup. Windows read-only CHKDSK passed on NOR.
SD had one lost 32 KiB chain with no pre-test baseline. Repeat on a
known-clean card before drawing filesystem integrity conclusions.

## F407VG three-drive profile

Build console20/bench/build.ps1 -Flash -RamDisk -SdWrite -Etl <absolute-include-directory>.
Use MSC_BOT_MAX_LUN=3 consistently across all Cube and application files.
The bench exports available devices in SD, NOR, RAM order. Identify media
by their volume labels and geometry since missing devices shift LUNs.
The RAM device borrows 80 KiB of SRAM. The board builds a fresh FAT12
filesystem on reset, separately from the io::block::RamDisk driver.
Always eject all mounted volumes before resetting. RAM files are temporary.

This profile uses 12 MHz SDIO DMA. It compares sector zero in narrow
and wide mode before selecting four data lines, with one-bit fallback.
USB logical sectors remain 512 bytes. Cube can submit up to eight sectors
per DMA operation. After
a failed read the bench tries one restart and checks CID and sector count
before resubmission. Discarded requests and writes are never replayed.
A persistent failure requires a reset. The other profiles retain their
existing SD bus width, packet size and error policy.

### Measuring Windows mount latency

Use the disk service profile. The sdio command reports initial bus width,
read requests, sectors read, write requests and recovery attempts, plus the
start LBA and length of the longest sequence of adjacent reads since boot.
The counters refer to storage callbacks, not Windows file operations.

Windows with Python and pyserial, from console20/bench/single. Replace
SERIAL with the full CDC serial and DEF with the SD, NOR and RAM letters.
Close open SD files first. The mount test ejects and re-exports SD. It
does not format a volume. The stress test creates exclusive temporary
files, flushes writes and compares unbuffered reads. Leave 128 KiB on SD
and 16 KiB each on the two other volumes available for test payloads.

    python three_mount.py SERIAL DEF --cycles 4
    python three_mount.py SERIAL DEF --gap-ms 50
    python three_stress.py SERIAL DEF --seconds 900

On the bench the FAT32 partition begins at LBA 63, followed by 32 reserved
sectors and a 7,456-sector FAT. The longest observed read started at 95 and
covered 7,464 sectors. One typical Windows mount read 7,503 sectors in
944 requests. From successful export to root listing the older 6 MHz
one-bit, single-sector profile took 11.28-11.29 s (three trials). With
the new profile three of four trials took 5.38-5.41 s. One took 10.80 s
and read 15,108 sectors. Two further quiet re-exports after the stress tests (one second
offline before export) each took 10.82 s with 15,107 sectors read.
The service image with LTO uses 51,276 bytes
of Flash and 98,512 bytes of static SRAM, including the RAM disk.


All three LUNs share one Bulk-Only Transport endpoint pair. Commands are
serialized and Windows decides which LUN is served next. On this host,
continuous uncached 16 KiB reads from both other LUNs prevented further SD
reads from reaching the board. SD opened in 75.95 s when that load stopped
at 65 s. With a 50 ms gap between reads per peer it opened in 19.49 and
19.52 s, including two FAT scans. These measurements reproduce the symptom
under load, not the exact historical workload. Firmware cannot schedule
a request the host has not sent. For applications that control the PC,
open the SD root before starting other transfers and bound outstanding
work on the other drives. The benchmark gap applies only to its workers.
Use --gap-ms 0 to reproduce saturation. The stress test reports a gap
longer than 30 seconds as a failure even when the file contents match.

### Concurrent verification on F407VG

A 900 s diagnostic run deliberately varied NOR load. Without gaps,
SD completed no cycles for over 90 s while NOR and RAM made progress.
Pausing only the test NOR reader for 2 s allowed four SD cycles. All
payloads ultimately matched, but this run failed the latency criterion.

In a separate 601 s run with 50 ms peer gaps, SD completed 743 writes
and 743 reads, NOR 38 writes and 2,974 reads, RAM 1,860 of each. Longest
intervals between verified reads were 2.005, 1.284 and 1.232 seconds
respectively. The CDC monitor checked 33,983 replies (7.78 ms p95,
225.97 ms maximum). TIM2 awake fraction was 42.58%. No SD recovery
occurred. Windows CHKDSK returned 0 on all three volumes after cleanup.

## Optional FatFs maintenance console

Build console20/bench/build.ps1 -Flash -DiskService -SdWrite -Etl <absolute-include-directory>.
This opt-in profile includes the three drives and CDC. It formats only
volatile RAM automatically at startup. SD and the 384 KiB NOR window
are never formatted at boot. Keep the service port on a trusted bench.
The confirmation token prevents accidental erasure and provides no authentication.

| Command | Behavior |
| --- | --- |
| disk list | Show availability, ownership and geometry |
| disk info flash | Show one device (sd, flash or ram) |
| disk mount ram | Mount an ejected device locally with FatFs |
| disk unmount ram | Release the local filesystem |
| disk export ram | Return an unmounted drive to USB without resetting the MCU |
| disk format ram auto | Show the required confirmation without writing |
| disk format ram auto ERASE-ram | Replace the filesystem on the RAM device |

Use the same lower-case target twice. No drive letter is accepted.
The SD target replaces the entire partition table with one new partition
labelled SDCARD. NOR is limited to its existing block-device window (LOGS).
RAMDISK and LOGS have a boot sector at block zero. The available types
are auto, fat (FAT12/16), and fat32. This profile disables exfat.

Back up data before formatting. Eject the target through the host OS
and verify offline with disk info. An open host volume blocks local
mount and format. Unmount any local filesystem before formatting.
Formatting runs synchronously in the foreground and may delay USB traffic.
Keep other drives idle. Do not reset or disconnect during the operation.
An error after writing begins can leave an incomplete filesystem.
After OK, use disk mount and disk unmount to check local access.
Use disk export with the same target to let Windows rediscover the
volume. A reset recreates RAMDISK. The bridge clears the shared MODE
SENSE(6) protection bit before each query because CubeF4 1.28.3 clears
the MODE SENSE(10) buffer instead. Eject and DMA busy states still
block transfers independently of the write-protection policy.

Host test io_format exercises the parser and real FatFs on memory devices,
including FAT12, FAT16 and FAT32. For the 61,071,360-sector SD model
only the metadata prefix is backed by memory. This test does not cover
USB enumeration, SDIO timing or NOR power-loss behavior.
