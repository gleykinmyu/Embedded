# Boot20 0.1.0-rc.2

Candidate for review. No change to Compact v1 or the existing device ABI.
Use the repository root with its sibling libraries. Update the Python client
and WB adapter together.

- The WB client waits for a successful subscription after connecting or
  reconnecting. A publish failure stops the operation. An ambiguous RPC
  is never resent by the MQTT adapter.
- The Compact client can retry a rejected Write twice when the acknowledgement
  reports DataError, Receiving and the same offset. A backend failure that
  releases the owner is terminal. Begin and Activate remain single attempts.
- ESP32 TinyUSB export refresh now signals a short no-medium interval
  before unit attention. Windows had retained an old result across a
  verify-only transfer. Reopen the read-only volume after a result change.
  The CDC connection and exchange volume stay configured.
- Root CMake host fixtures retain assertions in optimized builds, including
  file transfer and read-only FAT tests.
- Since rc.1 the tree includes the USB CDC naming compatibility aliases,
  optional ESP32 TinyUSB disks, file adapter and progress observer.

Clean Windows Release build with LLVM-MinGW passed 44 repository tests
and 13 standalone Boot20 tests, including nine recovery cases in one
Python test. The ATmega328P fixture linked with and without the observer.
The Cortex-M4 probe was compiled only. Neither result constitutes a
physical board test. Hardware acceptance remains scoped to the tested
Panel20 profile. The isolated CDC DataError observed before the client
fix still needs transport-level diagnosis.

## Historical baseline for 0.1.0-rc.1

Local candidate, 2026-12-30. Compact v1 wire format. Follow the [build and integration guide](README.md). The archive ships source and tests. It contains no device keys, signed images or toolchains.

## Scope and audit

| Area | Result |
|---|---|
| UpdateManager, UpdateOwner, Loader, SingleSlot | Reviewed serialized ownership, duplicate writes, failure cleanup, metadata commit and handoff. Tests cover interrupted programming and conflicting owners. The application owns timeout handling for a bare manager. |
| Compact, CompactChannel, Modbus | Verified framing, lost acknowledgements, missing blocks, mailbox padding, activation ACK drain and session expiry. Documented optional commands 9 and 10 and Info bits 3–6. |
| Resume | Enforced the complete 12-byte identifier before retaining it. Retention is in RAM for 90 seconds of stalled reception. No power-cycle recovery. |
| Heatshrink and zlib | Fixed final-token handling after bad padding or failed tail write when calling Heatshrink directly. Tests now cover both. Kept assertions active for optimized zlib tests. The zlib host fixture models the miniz API. |
| EspOtaAB | Reject a rollback setting explicitly set to zero as well as a missing setting. The application must schedule trial confirmation and reboot on failure. |
| Python clients and serial, socket, WB adapters | Validate successful command states before advancing. Handle a busy tagged Begin like a normal Begin. Bound stale RPC replies by a single deadline and stop the MQTT loop on disconnect errors. TCP loopback uses the Python socket client and a host bridge. |
| Integration | Shared CMake test definitions for standalone and full builds. Interop tests load the package directly without the console bench. Added a linked AVR fixture alongside compile probes. |

## Build evidence

| Target | Configuration | Result |
|---|---|---|
| ESP32-S3 | Panel20, capacity 64, signed OTA receiver, Resume, zlib, Heatshrink 512 | PlatformIO Flash 812149 B, static RAM 51664 B, binary 812560 B |
| ESP32 | Xtensa C++20 portable contract | Object compiled |
| STM32F407 | SingleSlot loader and app, LTO, disposable signing key | Loader 24108 B of 65536 B, app 14140 B, update 14256 B. Both vector checks passed. |
| ATmega328P | C++14 link fixture, 64-byte blocks, Resume, Heatshrink 256, counting sink | ELF text 4182 B, data 94 B, BSS 379 B. Flash 4276 B, static SRAM 473 B. No transport, flash driver or stack included. |
| ARM and AVR | Manager with and without Resume, decoder windows 256, 512 and 1024 | All profiles compiled. ARM manager 152/168 B, AVR 81/94 B. |

The full Embedded tree provides the cross checks under .github/scripts. The AVR fixture never writes hardware. Test packages from the STM32 build use an ephemeral key. Use a board-specific backend and provisioning process for deployments.

## Original rc.1 follow-up checklist

- Run the exact candidate on target hardware. This pass compiled the images and checked the running previous ESP32-S3 image through WB without flashing it.
- Recheck early consecutive USB updates and rollback. An earlier ESP32-S3 run reported a reset during a new transfer. A subsequent change removed a timer-task Flash read. The original cause remains unconfirmed.
- Verify a real AVR flash backend and its stack budget before claiming a deployable AVR loader. Compact and Modbus require C++20. The AVR C++14 profile covers the manager and Heatshrink only.
- Check platform-specific TCP handoff with the native SocketStream and the target network stack. A host loopback test alone does not cover that path.
- Confirm distribution permissions for the source package before public publication. No license grant is added by this candidate.
