# boot20

Current candidate [0.1.0-rc.2](RELEASE.md). The source package includes the
Boot20 headers, Python tools, tests and the required sibling headers. The F407
bench links below refer to the full Embedded repository.

From the extracted source root, use CMake 3.16+, a C++20 compiler and Python 3.
Install optional heatshrink2==0.15.0 to exercise compressor interop.

```sh
cmake -S boot20 -B build -DBOOT20_TESTS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

For integration keep the sibling directories together. Use
`add_subdirectory(boot20)` and link `Boot20::boot20` in a standalone project,
or link the existing `boot20` target in Embedded. Optional host dependencies
are pyserial for serial connections, cryptography for ESP signatures and
paho-mqtt 2.x for WB RPC. The TCP and raw clients use the Python standard library.

See [file updates](FILE_UPDATE.md) and [optional progress and LED feedback](INDICATOR.md).

## Reusing Compact v1 over different links

Share one UpdateManager across channels for a given IFirmwareUpdate backend.
Assign each channel a distinct nonzero owner and serialize all operations.
SingleSlot handles firmware policy. Panel20 supplies a separate ProjectAB
backend for display data. Keep flash layout and image verification in the backend.

For USB CDC, UART or TCP, wrap the byte stream in io::IByteStream and run
CompactChannel. Reset it on disconnect. For Modbus, include
`<boot/modbus.hpp>` and provide modbus20 RegisterAccess with two free areas.

```cpp
boot::UpdateManager<192> manager(backend);
boot::ModbusAdapter<192> bus(manager, 1);
// In initialization, check bus.bind(regs, 8200, 8330).
// After each ADU and on idle ticks, outside the register lock:
if (bus.poll(clock_ms, txOk)) handoff();
```

Use a monotonic millisecond clock. Report whether the response actually
drained. Activate handoff waits for the reply read and drain or the channel
timeout. Reserve one master for updates. All clients on this adapter share
one owner. Ownership does not authenticate a remote client.

Write a single complete Compact frame with FC16 at the request base. Pack
the first byte in the high octet, pad an odd final byte with zero. The maximum
block is 237 bytes (123 registers including framing). Read the cached reply
with FC04 at the response base before issuing the next command. Info takes
11 registers, other replies take 6 with a trailing pad byte. Check Compact
status even if FC16 succeeded.

Add `boot20/tools` to PYTHONPATH. With a bus implementing
`write(address, words)` and `read(address, count) -> bytes` in wire order,
a signed SingleSlot package can use the same client on each link.

```python
from boot20.client import update_single_slot
from boot20.modbus import ModbusPort
from boot20.serial_port import SerialPort
from boot20.socket_port import SocketPort

# Choose one link per update.
update_single_slot(ModbusPort(bus, 8200, 8330), package)
# with SerialPort(port_name) as port:
#     update_single_slot(port, package)
# update_single_slot(SocketPort(connected_socket), package)
```

The caller owns network setup, authentication, timeouts and socket cleanup.
Use a trusted isolated bus or an authenticated secured connection. SocketPort
accepts a connected TCP or TLS socket. Reconnect after a stream error and
check device state before starting another update. The host tests exercise
loopback TCP, Modbus and direct Compact with the C++ SingleSlot fixture.

## Cumulative Modbus acknowledgements

The default ModbusPort reads every Compact acknowledgement. For an exclusive
master using this register adapter, `ModbusPort(bus, 8200, 8330, write_window=16)`
checks each FC16 echo and reads the Compact reply after every 16 writes and
the last partial group. The slave processes each request before another ADU.
It enforces contiguous offsets, validates every frame and caches the last
reply. The host compares the cumulative offset before continuing. An error
may surface up to 15 writes later. Restart from zero after expiry or abort.
All other commands use individual acknowledgements. Do not enable this for
streams or devices requiring a read to consume each response.

The client uses the block size advertised by Info. Select a frame timeout
suited to the actual serial link. WB Wire defaults to 20 ms, the Panel20 OTA
tool uses 3 ms on its 115200 8N2 link. Keep the response timeout separate.

## Coordinating background work

`manager.busy()` and `manager.activeOwner()` are atomic advisory reads. Values
are zero when idle and otherwise the caller-assigned transport ID. For example,
pause camera polling and reject new control requests from HTTP handlers while
busy. Keep transport pumping, watchdogs, safety interlocks and release events
alive. A browser or external bus master must also stop its own traffic. The
device cannot reclaim bandwidth already consumed on the wire.

Only these owner reads and `owns(id)` are safe across tasks. Serialize all
commands and progress queries. A snapshot cannot cancel in-flight work. For
strict exclusion, drain queued operations under application control before
erasing. The flag is raised before backend Begin, so even a rejected request
can set it briefly. Failure of Begin, abort, disconnect and Close release it.
A verified session remains busy until Close, activation or expiry. Activate
keeps ownership until reset. A normal channel expires after 15 seconds (90 while receiving a tagged stream)
without a state or offset change, including while Info and Progress are polled.
Direct users of UpdateManager must implement their own disconnect timeout.

`Slave::submit(frame, true)` validates RTU address and CRC, replies with
exception 06 for a direct request and silently skips broadcasts. Apply the
gate selectively, excluding the update registers and necessary telemetry.

## Small targets

The AVR profile builds UpdateManager alone with avr-libc and C++14.
A borrowed byte view replaces std::span on AVR. Owner reads and writes use
ATOMIC_RESTORESTATE so an ISR can read a 32-bit ID without tearing. The
critical section excludes all Flash operations. On ATmega328P the manager
with a 64-byte retry buffer takes 81 bytes of SRAM. Storage, transport and
stack are extra. Compact and the generic Modbus adapter still require C++20.
The cross build compiles these on Cortex-M4. See tests/cross_manager.cpp.
The single cached block lets a duplicate write be acknowledged after a lost
reply only if its exact bytes and position match the last accepted block.

## Optional in-memory Resume

Use `UpdateManager<Block, true>` with matching `CompactChannel<Block, true>`
or `ModbusAdapter<Block, true>`. Default is false. The Python client opts in
separately with `Client.upload(..., resume=True)`. Repeat the same call on a
new connection to the same physical receiver through the same adapter.
Use `on_resume(offset, total)` to display the accepted wire position. Keep
the transfer options, compressor version and payload identical.

Compact Info flag 0x40 indicates support. On idle, BeginTagged (9) carries
the wire size and a 12-byte stream identifier followed by the usual metadata.
Allow space for both the identifier and any compression prefix within
max(116, Block). While Receiving, Resume (10) carries the same size and
only the identifier. Success returns the current wire offset. The client
checks that offset against Info and resumes at a block boundary or EOF.
The identifier is the first 12 bytes of SHA-256 over LE32 board, LE32 original
size, LE32 identity length, identity bytes, ASCII codec name and wire payload.
Identity defaults to the original metadata. For nondeterministic signatures
use resume_identity with the stable signed header. The identifier prevents
accidental mismatches. It provides no authentication. The original authorized
backend session remains responsible for image verification.

Only advancing writes keep the receiving session alive after BeginTagged.
CompactChannel aborts it after 90 seconds without progress. Untagged transfers
and verified sessions keep the normal 15-second deadline. An owner retains
the channel, flash handle and decoder RAM until completion, expiry, abort
or hard reset. The adapter must keep polling even when the host goes away.
Transport errors that reset the adapter and MCU reboots discard the session.
If idle on the next invocation, the client starts a new upload from zero.
No post-Finish or activation replay. A bare UpdateManager requires its own
timeout handling. The AVR cross probe measures this manager only.

## Recovering a Compact transfer

A missing Write ACK can be retried with exactly the same block. This is
independent of session recovery. A valid Write ACK with AccessDenied, Idle
and zero offset raises `SessionLost` with the requested wire offset. It does
not identify the cause of the disconnect.

`Client.upload(..., restart_on_loss=True, on_restart=callback)` optionally
starts one new transaction from byte zero on that error. Info must still be
idle at offset zero and match the initial version, block size, board, capacity
and flags. The callback receives the exception before the new Begin.
The original metadata and stream are reused. This requires an open transport
and a backend that tolerates reinitialization. Leave this disabled (default)
for single-slot targets unless erasing and rewriting is appropriate. Info
identifies a device profile, not a unique physical unit. Never switch the
connection during an update. No restart follows an ambiguous Begin or Activate,
a busy receiver, a malformed ACK or a checksum failure.

`SerialPort(..., on_noise=callback)` optionally passes bytes skipped before
the Compact marker to a diagnostic consumer in fragments. Keep the callback
nonblocking. Do not log arbitrary UART output from an untrusted device.

## Optional streaming compression

`Client.upload(..., compress=True)` requires bit 3 of Compact Info flags.
The generic Client.upload defaults to raw for compatibility with project data.
Firmware loaders (update_single_slot and Panel20 OTA) default to compression='auto'.
Use compression='none', 'zlib' or 'heatshrink' to override. The legacy boolean
options are still accepted by Client.upload when compression is omitted.

Auto compares raw with the supported streams that fit the metadata limit,
including the 8 or 10 byte codec prefix in the cost. It prefers raw on a
tie, then zlib. It skips Heatshrink if heatshrink2 is unavailable. Pass
on_selected(codec, original_bytes, payload_bytes) to Client.upload for a
notification before Begin. No mode retries another codec after Begin.
For explicitly requested compression the sender
rejects an unsupported target, oversized metadata or non-shrinking data before
Begin. Use this option only for the image family supported by the target.

Begin carries the compressed byte count. The metadata prefix is ASCII ZL01
and a little-endian uint32 original size, followed by the original backend
metadata. The payload is one RFC 1950 zlib stream with a 32 KiB DEFLATE
window. Offsets, progress and duplicate checks use compressed bytes. The
inner backend receives the original metadata, length and uncompressed bytes.
The application signature and final digest still cover the original image.
A reconnect requires starting from byte zero.

To enable this on a miniz target, include `boot/zlib_update.hpp` explicitly.
Route ZL01 to `ZlibUpdate<Memory>` wrapped around a sequential, synchronous
backend and advertise `caps.zlib` in the router. Keep UpdateManager outside
the wrapper so replayed blocks never advance the dictionary twice. Memory
provides static reserve(size_t) and release(void*) for a suitably aligned
workspace. A failed write aborts the session. The wrapper requires a complete
stream, matching Adler-32 and exact input and output lengths. No workspace
is retained after Finish or abort. Trust the backend to authorize the original
image before flash writes and verify it before activation.

Panel20 uses ESP32-S3 ROM miniz and allocates the workspace in PSRAM.
The default AVR and STM32 profiles omit this header, allocator and codec.
The Compact flag is optional and defaults to false.

## ESP-IDF EspOtaAB

Include `<boot/esp_ota_ab.hpp>` only in ESP-IDF applications with app_update,
mbedtls, otadata, two OTA partitions and a bootloader built with
CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE. Supply a persistent 65-byte uncompressed
P-256 public point, family ID, profile ID and maximum image size. A standalone
backend advertises its family as board ID. A router can multiplex project and
firmware by metadata prefix while sharing one UpdateManager.

The host helper `boot20.esp_ota.metadata` signs the 104-byte Begin format.
Signatures bind family, profile, whole-file SHA-256 and image length. The
device verifies authorization before erase, writes sequentially to the next
OTA partition, runs esp_ota_end, and compares SHA-256 from mapped flash.
Only Activate calls esp_ota_set_boot_partition. An unconfirmed app must reset
on failure. Arm a trial watchdog at startup and call confirm only after the
application passes its checks. Old authorized releases are still replayable.
This application-level verifier does not enable Secure Boot or burn eFuses.

`<boot/socket_stream.hpp>` wraps a borrowed connected nonblocking BSD socket
on ESP-IDF or POSIX. The host half-closes after reading the activation ACK.
The application provides network access control, timeouts and cleanup.

## Core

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
block size, board ID (u32), capacity (u32) and flags. Bits 0, 1 and 2 indicate
confirmation, rollback and commit on Finish. Bit 3 enables zlib, bits 4–5
select the Heatshrink profile, and bit 6 enables Resume.
States 0-3 mean idle, receiving, verified and activated. Status 0-8 means OK,
retry, not ready, invalid argument, range, denied, data error, unsupported
and other failure respectively.

|Command|Argument|Payload|
|---|---|---|
|1 Info|0|empty|
|2 Begin|image size|backend metadata, 116 bytes for SingleSlot|
|3 Write|byte offset|1-128 bytes by default|
|4 Progress|0|empty|
|5 Finish|0|empty|
|6 Activate|0|empty|
|7 Abort|0|empty, receiving owner only|
|8 Close|0|empty, verified owner only|
|9 BeginTagged|wire size|12-byte identifier then Begin metadata|
|10 Resume|wire size|12-byte identifier of the retained stream|

An exact repeat of the last accepted write is acknowledged without programming.
The Python client repeats a Write at most twice on a CRC rejection only
when the reply still indicates Receiving at the original offset. It does
not replay a failed backend write after the manager goes idle. The WB
adapter waits for its MQTT reply subscription on each connection.
Conflicting or out-of-order writes return the expected offset. Do not retry
Begin blindly. Compact searches for A5 in invalid headers. A valid header
reserves its entire payload, even when it contains A5. CompactChannel
discards a partial frame after a 250 ms gap and keeps the session until
15 seconds without progress (90 for tagged reception). The caller supplies a millisecond clock and
serializes step() calls. Activate prepares handoff only
after Finish. Drain and sync the reply before resetting or jumping. On
SingleSlot, Finish already publishes the image for the next reset. Abort
cannot restore an erased app. After Finish it returns NotReady.
Close releases a verified session without launching or undoing the commit.
Idle describes transport ownership only. Reset boots the committed image.
Activated is terminal. No second erase is allowed during ACK drain.
The F407 waits for sync(), or resets into verified boot after 15 seconds
if the ACK cannot drain. A lost Activate response does not imply cancellation. CRC protects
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
Sectors 0–3 reserve 64 KiB for the loader, sector 4 reserves 64 KiB for metadata,
and sectors 5–11 hold 896 KiB starting at 0x08020000. Writes are bounded in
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

### F407 after channel and Flash changes

Five installs per link of the same 14,076-byte payload with both ports open.
Median Begin through Finish was 994 ms over USB and 2,412 ms over UART.
Write throughput was 55.56 and 8.32 KiB/s. Aggregate non-WFI time was
92.92% and 60.46%, including Flash stalls. Idle was 1.7%. The loader
image used 24,564 bytes, static RAM 3,084 bytes and observed stack 2,536
bytes (not a worst-case bound). The board uses aligned word programming
under the same supply assumptions as its sector erase, and individual bytes
for unaligned prefixes and tails. Verified mixed block sizes, a partial
frame timeout, noise, Close and reset on both ports. USB close immediately
after sending Activate without reading its ACK returned to v3.2.

CI builds a disposable F407 application and loader pair in a separate
directory. The ESP32 job compiles only the common interface and Compact
channel. It does not exercise ESP-IDF OTA or claim AVR compatibility.

## Optional Heatshrink OTA

Install `heatshrink2==0.15.0` on the sender for `Client.upload(..., heatshrink=True)`.
Select at most one codec per transfer. Compact Info
flags bits 4–5 select a fixed (window bits, lookahead bits) pair for the target.
Zero disables Heatshrink. Values 1, 2 and 3 mean (8,3), (9,3) and (10,4).
Begin carries the compressed size. Prefix the backend metadata with ASCII
HS01, the original uint32 length in little endian and the two unsigned bytes
for window bits and lookahead bits. The signed metadata must still fit after
adding these ten bytes. Use a single MSB-first stream with zero padding.

Include `boot/heatshrink_update.hpp` and route HS01 to `HeatshrinkUpdate<W>`
with W equal to the selected window bits. Advertise W − 7 in caps.heatshrink.
Keep UpdateManager outside the decoder for duplicate handling and abort on
write failure. The synchronous backend must accept sequential writes of
2^W bytes and a possible short tail. The decoder reuses its zero-initialized
history as the output buffer and requires no allocator. There is no stream
checksum. Always verify the original image in the backend before activation.
The cross builds report object section sizes for each profile. The BSS probe
is sizeof(decoder) and excludes stack, update manager and flash backend.
