# STM32F407 SingleSlot UART comparison

Same F407 at 96 MHz, 115200 8N1 on PA9/10 via ST-Link VCP, USB FS CDC,
same signed 14,076-byte v3.2 payload, both host ports open. Both builds
use Cortex-M4 GCC -Os and LTO, 256/32-byte RX/TX queues and Compact
128-byte blocks. Reference a36e1fd used the removed UsartStream.

| Measurement | Reference | serial20 |
|---|---:|---:|
| Loader binary, bytes including padding | 21912 | 23988 |
| .data + .bss, bytes | 248 + 2836 | 248 + 2836 |
| Observed stack, bytes | 2480 | 2504 |
| Idle outside WFI | 1.20% | 1.30% |
| USB Begin through Finish, ms | 1442 | 1444 |
| USB Write, KiB/s | 19.86 | 19.77 |
| USB outside WFI | 94.96% | 94.66% |
| UART Begin through Finish, ms | 2858 | 2870 |
| UART Write, KiB/s | 6.56 | 6.53 |
| UART outside WFI | 61.59% | 62.83% |

For each port reset the target, request Info and sample idle for about a
second. Run five Begin, Write, Finish sequences and issue Abort between
sequences. Activate only after the final sample. Times are host medians,
excluding activation and USB enumeration. Rates count payload bytes during
Write only. The UART runs with serial20 ranged from 2.869 to 2.947 s.
Differences below 1% in these medians are small compared with host jitter.

Non-WFI fractions are one aggregate per five cycles, computed from SWD
snapshots of TIM2 elapsed and sleep deltas. They include Flash stalls and
debugger overhead. Stack was sampled before Activate by filling the top
16 KiB of SRAM with 0x55 at reset halt and counting from the first changed
byte to stack top. Both ports showed the same watermark within each build.
This includes local queues and is not a worst-case bound.

The serial20 image fits in the reserved 64 KiB. The extra 2076 bytes include
the broader IPort implementation. The retained driver needed no API changes.
Tests include dual-port ownership and recovery from framing errors using
dual_test.py --line-fault. The firmware binary SHA-256 is
0C3CC05E65AFF7C7BAF44E8D3825DB95C40F3EC7945338866E1F85AA1604CF94.
