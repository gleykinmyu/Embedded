# STM32F407VG storage qualification record

Tested on 2026-12-31 with the [shared disk profile](USB_COMPOSITE.md),
USB FS CDC + MSC, SDIO DMA, W25Q16 and RAM. Both images ran from internal
Flash with LTO. Results apply to this board, card and Windows host.

## Reproduction

1. Build with `console20/bench/build.ps1 -Flash -Partitioned -SdWrite -Etl <include>`
   and the toolchain paths in the [bench guide](USB_COMPOSITE.md).
   Save existing firmware and data before flashing. Use disposable test
   media, including the reserved NOR window. Repeated writes consume erase cycles.
2. Check `disk list` and `sdio`. Match the serial number of the CDC port
   with the removable disk. Substitute the actual SD, NOR and RAM letters
   in that order. Close the terminal, Explorer windows and other volume users.
3. From `console20/bench/single` on Windows with Python and pySerial, run
   `python three_stress.py SERIAL DEF --idle-seconds 10800 --seconds 900 --gap-ms 0`.
   The probe validates a new uncached file before and after idle. Background
   SD activity invalidates the interval. The stress phase has no host pacing.
4. Require unchanged read/write counters during idle and an increased read
   count on resume. Reject increased retries, data mismatch, missing CDC
   replies, stalled workers or test failure. Run CHKDSK without repair on
   each volume and check `sdio` again. A failed run can leave probe files.

## Long idle on the original SDIO fix

Commit `5d6b513`, 53,816 bytes. SHA-256
`0E569EC846E6E200A15B7A3674D0924EF23B167E0FFFED5C8BA13ABED35E23CE`.
The original run used an uncached 4 KiB volume read instead of the 64 KiB
file probe. Counters stayed at 9,982 reads and 7,197 writes over 3 h 04 min
08 s. The first request added one read and eight sectors. Recovery attempts
remained at zero from the first sample through CHKDSK.

The subsequent 901.8 s run verified 772 SD, 769 NOR and 663 RAM write/read
pairs. CDC returned 1,637,901 valid replies with 1.005 ms p95 and 7.019 ms
maximum latency. All three filesystems passed CHKDSK.

## Regression after extracting UsbPartitionMap and the console adapter

54,008 bytes, SHA-256 verified by Flash readback
`B75EAD81CF18E92A0F6974175A68AE9B5F22B0335CD84AC12A3450A624DBB843`.
The 390 s probe exceeded the approximately 358 s SDIO timeout. SD counters
stayed at 975 reads and 23 writes. The verified 64 KiB read added 16 reads.
The 122.08 s unpaced run completed 103 SD, 96 NOR and 91 RAM write/read
pairs and 223,090 CDC replies (1.016 ms p95, 5.113 ms maximum).
No data mismatches or recovery attempts occurred. CHKDSK passed on all volumes.

After group eject, all three local mounts succeeded. Export was rejected
both with SD mounted and with only NOR and RAM mounted. After all unmounts,
one export returned all three healthy volumes to Windows without reset.
The three-hour soak above belongs to the earlier image.

## Coverage boundaries

The [host tests](tests/usb_composite.cpp) exercise the examples with a fake
USB stack. CTest runs them in separate processes because the controller
has one active configuration. Cases cover read-only publication, address
translation, MBR protection, cancellation, timeout wrap and eject. The
`io_format` test uses the bench FatFs configuration. The
[cross-build](../../.github/scripts/boot-cross.ps1) links the partitioned
firmware against Cube. [CI](../../.github/workflows/host.yml) does not run
hardware I/O. Repeat the physical test after changes to timing or USB service.

These measurements cover concurrent progress and data integrity under
contention. They do not establish endurance, safe removal during a write,
power-failure recovery or independent peak throughput for each medium.
