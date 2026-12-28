# F407 SDIO SRAM probe

Dedicated 3.3 V STM32F407 bench with 128 KiB contiguous SRAM, HSI/PLL,
PC8..11 DAT0..3, PC12 CK, PD2 CMD, PD3 active-low CD. Verify board wiring
and isolate actuators first. The probe resets the CPU, replaces SRAM, runs
with interrupts disabled and leaves the CPU halted. Reset to boot the
original firmware when safe. No flash programming, file writes or formatting.

Configure tests/arm with the same toolchain and Cube inputs as the STM32F407
CI job. Build explicitly with `cmake --build build/arm --target sd_probe`.
From build/arm run OpenOCD with a confirmed ST-Link serial. Never select by
USB enumeration order. Use OpenOCD with the native st-link driver.

```sh
openocd -c "set SD_SERIAL <confirmed-24-hex-digit-serial>" -f ../../tests/arm/sd-readonly/probe.cfg
```

For the alternative bare-metal DMA probe build target `sd_dma_probe` with
ETL configured. Use a separate copy of probe.cfg with both occurrences of
probe.bin replaced by probe_dma.bin. This variant enables the three SD/DMA
vectors, waits actively and stages up to eight sectors at once. Its FAT
configuration remains read-only. The report layout is unchanged.

The first line contains the completion marker (0x600d, or 0xcdf0 for absent
media), DBGMCU ID and CD. Discard incomplete runs. Each subsequent row has
16 words in hex, in this order.

- Initialization status, initialization ms, sector count, CLKCR
- Read status, matching reads, mismatch flag, elapsed read ms
- FatFs mount result, filesystem type (0xff result means skipped)
- Failed phase, HAL error, SDIO STA, RESP1, elapsed failure ms, CMD13 polling flag

Each read compares sectors 0..7 to the first successful read in the same run.
This measures repeatability only. No absolute content oracle or hot-plug test.
Rows 1..4 select 1/4 bits at 4 MHz, then 1/4 bits at 24 MHz. Rows 5..14
repeat 1 bit at 24 MHz with separate initializations. The card stays powered.

## Observed on one board and one card

HAL 1.8.3, IDCODE 0x0009a413. See [raw rows](results.txt). The first run includes all 14 rows. Only the four matrix rows were retained from each of the next three runs. Counts below include recorded rows only.

| Bus | Reads matching | Time per 100 | FAT32 mounts |
| --- | --- | --- | --- |
| 1 bit, 4 MHz | 400/400 | 877 ms | 4/4 |
| 1 bit, 24 MHz | 1400/1400 | 183 ms | 14/14 |
| 4 bits, 4 MHz | first read failed in 4/4 runs | — | skipped |
| 4 bits, 24 MHz | 1 run passed, 3 failed at first read | 81 ms on success | 1/1 attempted |

In 4-bit mode ACMD6 returned success. On seven of eight starts the first read failed with HAL error
0x08 and STA 0x200 (STBITERR). A separate instrumented single-sector run
captured the same flag before HAL cleanup with all 512 bytes outstanding,
also at 400 kHz. In two additional 4-bit trials at 400 kHz and 4 MHz,
PC9/DAT1 sampled low 50/50 times before the read. Check DAT1 at both the
socket and MCU, compare with a second card and inspect all four start bits
on the same clock edge. The electrical cause remains open. This failure
does not establish the cause of historical hot insertion failures.
