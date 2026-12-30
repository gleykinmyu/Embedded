# Compact v1 on STM32F407, USB CDC

SingleSlot, 96 MHz, 14,076-byte signed bench application v3.2, 128-byte blocks.
Loader image 21,028 bytes, .data + .bss 3,080 bytes. A 16 KiB SRAM
watermark showed 1,928 bytes touched from stack top through the failed
digest test. This is a sample, not a worst-case bound.

The previous loop never consumed the CDC notification and skipped WFI.
TIM2 elapsed and sleep deltas with SWD snapshots gave these non-WFI fractions.
Flash stalls count as busy. The snapshots include debugger overhead.

| Workload | Before | After |
|---|---:|---:|
| Idle after failed digest, open CDC | 100% | 0.70% |
| 20,000 identical last-block retries | 100% | 61.67% |
| Five Begin to Finish cycles including erase | unmeasured | 93.32% |

Eight consecutive installs after the fix took 734–735 ms for Begin,
707–719 ms for Write (19.1–19.4 KiB/s), and 16–17 ms for Finish plus
its repeat. About 1.46 s per image excluding activation and re-enumeration.
The retry run took 14.36 s and did not rewrite the image.

Checked invalid signature, frame CRC, image digest, fragmented frame,
conflicting repeat, gap, premature Finish and Activate, Abort, timeout
after 16 s, CDC close/reopen, reset during transfer and full restart.
Incomplete image stayed in recovery past the five-second launch window.
Activate and subsequent reset both produced the v3.2 info reply.
Full SWD readback matched the loader binary and the original last 960 KiB.
No physical power cut. ST-Link VCP opened but no UART path was confirmed.
