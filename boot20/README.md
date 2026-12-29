# boot20

Link the boot20 interface target. The application owns storage, verifier,
stream and timeout clock. Use one manager per backend and serialize calls.

```cpp
#include <boot/compact.hpp>
#include <boot/single_slot.hpp>

boot::SingleSlot slot(flash, auth);
boot::UpdateManager<> manager(slot);
boot::Compact<> usb(manager, 1);
boot::Compact<> uart(manager, 2);
```

[IFirmwareUpdate](include/boot/update.hpp) separates platform operations from
framing. Begin takes a 32-bit size and backend-specific metadata. The caller
supplies unique nonzero session IDs. Only one adapter may update at once.
Call poll(stream) for each active adapter and reset it on session loss and
inactivity timeout. A single call reads or writes a bounded prefix. Flash
operations in SingleSlot are synchronous and can block. State advances only
on success. WouldBlock means retry. A failed write or finish releases the
session. Confirm is a local application operation, unsupported on SingleSlot.
Loader<Strategy> in loader.hpp remains available for the old stream reader.
Never use both consumers on the same backend at once.

## Compact v1

Stop and wait. All integers are little-endian. Frame fields are A5, command
byte, 32-bit argument, byte count, payload, CRC16-CCITT (1021 hex, initial
FFFF, no reflection or final XOR). CRC covers everything before it. Responses
set command bit 7 and report the next expected offset in the argument.
The payload starts with status and state. Info adds protocol version, maximum
block size, board ID (u32), capacity (u32) and flags (confirmation, rollback).
States 0–3 mean idle, receiving, verified and activated. Status 0–8 means OK,
retry, not ready, invalid argument, range, denied, data error, unsupported
and other failure respectively.

|Command|Argument|Payload|
|---|---|---|
|1 Info|0|empty|
|2 Begin|image size|backend metadata, 116 bytes for SingleSlot|
|3 Write|byte offset|1–128 bytes by default|
|4 Progress|0|empty|
|5 Finish|0|empty|
|6 Activate|0|empty|
|7 Abort|0|empty|

An exact repeat of the last accepted write is acknowledged without programming.
Conflicting or out-of-order writes return the expected offset. Do not retry
Begin blindly. Reconnect after framing loss. Activate prepares handoff only
after Finish. Drain and sync the reply before resetting or jumping. On
SingleSlot, Finish already publishes the image for the next reset. Abort
cannot restore an erased app or unpublish committed metadata. CRC protects
the frame against transmission errors, not unauthorized access.

The 116-byte manifest contains five LE32 fields (magic 0x31544f42, board,
base, length, nonzero version), SHA-256 of the application and a 64-byte
P-256 signature (big-endian r and s) over the first 52 bytes using SHA-256.
A valid signed header authorizes erasure. After metadata erase the old app
is unavailable. The loader checks stored data and programs magic last.
Always call bootable before handoff. Retry from the beginning on failure.
No rollback or replay protection is provided.

## F407 bench

[Example](../console20/bench/single/loader.cpp) for 1 MiB Flash at 3.3 V.
Sectors 0â€“3 reserve 64 KiB for the loader, sector 4 reserves 64 KiB for metadata,
and sectors 5â€“11 hold 896 KiB starting at 0x08020000. Writes are bounded in
software. No hardware write protection or option bytes are configured.
Back up the full device and check sector ownership before any installation.

Use the [trial build dependencies](../console20/bench/update/README.md) and
Python cryptography. Offline build from console20/bench follows.

```powershell
./build.ps1 -Flash -Single App
$dir = '../../../console-cdc/lto/flash/single'
python single/package.py $dir
./build.ps1 -Flash -Single Loader
```

Keep bench.bin (loader) and update.bin together. Packaging uses an ephemeral
key. Repackaging requires rebuilding and replacing the loader too.
The first installation replaces the existing application at 0x08000000.
With a valid application the loader waits five seconds before launch.
Otherwise it waits indefinitely. During this window use
python single/package.py $dir --serial $UsbSerial to install the package.
Compact v1 is the default. Use --legacy only with the previous U/G loader.
Timeout after 15 seconds of inactivity or session change requires a new transfer.
The previous hardware results in results-f407.md cover U/G only.
Run CTest with EMBEDDED_HOST_TESTS=ON and -R boot_ for the 503 interruption
boundaries, Compact and Python/C++ interoperability (Python 3 required).

## F407 dual transport bench

The SingleSlot loader listens on USB FS CDC and USART1 (PA9 TX, PA10 RX,
115200 8N1, PCLK2 48 MHz). The loader uses the
[serial20 STM32F4 adapter](../serial20/adapters/stm32f4.hpp) and
[BufferedPort](../serial20/include/serial/buffered_port.hpp) with 256-byte
RX and 32-byte TX rings, without diagnostics. The board owns clocks, pins,
NVIC and wakeups. The loader acknowledges latched serial errors and discards
the damaged UART session. USB ownership is independent.
The application still provides its console over USB only. Start the client
within five seconds of reset when a valid application is present.

From console20/bench use one of these commands with the matching signed package.
The serial number identifies either the board USB device or the ST-Link VCP.
The UART selector currently matches ST-Link VID 0483 PID 3752.

    python single/package.py DIR --serial USB_SERIAL
    python single/package.py DIR --uart --serial STLINK_SERIAL

Both channels share one manager and one Flash backend. Each has a separate
Compact parser, owner ID and 15 s inactivity timer. The first accepted Begin
owns the session. Progress is public. The peer cannot write, finish, activate
or abort. Closing the USB session resets only that channel. A UART cable
disconnect is detected by inactivity. After interruption restart from zero.
Use stop-and-wait. Flash operations can stall IRQ handling on F407. An
unsolicited frame during erase may be lost. Query status before restarting.

### Destructive dual-port bench test

Use only on the development board with a backup and matching signed image.
This test erases the application several times, then installs it via UART.
A failed test may leave the board waiting in the loader.

    python single/dual_test.py DIR/update.bin --usb USB_SERIAL --probe STLINK_SERIAL

Use --line-fault to send a zero at half baud during each ownership test.
A framing error must leave a USB owner at the same offset, release a UART
owner and allow fresh requests on both channels.

See [the serial20 migration measurements](results-serial20-f407.md).
