# F407 Composite CDC + virtual FAT12 bench

Opt-in -Msc profile. Use only on an isolated F407VG bench with a complete
backup and a free final 128 KiB sector. The IDs are experimental. The
application must fit 768 KiB from 0x08020000. Sector 11 (0x080E0000)
is dedicated scratch. Do not use on devices with other data there.

Build with console20/bench/build.ps1 -Flash -Single App -Msc, run
single/package.py on the output lto/flash/single directory once, then
build -Flash -Single Loader -Msc against that key. Supply -Bin, -Ecc,
-Cube and -OutputDir as for the CDC bench. Keep the resulting loader and
signed package together. Repackaging changes the public key.

The Cube FS CompositeBuilder uses CDC interfaces 0/1 grouped by IAD,
bulk EP1, notification IN EP2 and MSC interface 2 on bulk EP3. The
bootloader COM port speaks Compact, not the application text console.
The USB serial number comes from the MCU. USART1 remains a second Compact
channel. The application re-enumerates independently on launch.

## Storage and ownership

The 192-sector disk F407UPDATE is a volatile io::block::IBlockDevice.
Seven 512-byte metadata blocks and a 185-byte map live in RAM.
Unwritten data reads as zeros. Changed data goes to sequential 512-byte
slots, with readback before mapping, so out-of-order writes and replacements
work. A session allows 255 changed data-sector writes, including host
housekeeping. No garbage collection. A full log rejects new data. The
tagged sector is erased on the next boot, so this prototype incurs wear.
Flash programming runs synchronously in foreground USB service.
Single-bank Flash stalls can still delay interrupt handling. This is not a general-purpose filesystem.

Copy UPDATE.BIN to the root and eject. Only successful SCSI eject freezes
the volume. The foreground checks geometry, FAT copies, chain and payload
hash, then boot::FileUpdate submits the manifest and file to the shared
manager with ID 4. SingleSlot verifies the signature before erasing.
An active Compact transaction blocks MSC writes and suppresses installation
on eject. Reset to start a fresh disk session. The idle window is 60 seconds
unless a write occurred (including Windows housekeeping). The disk is not
persistent and formatting it is unsupported.

## Reproduction on Windows

From console20/bench, on a fresh verified removable F407UPDATE volume:

    python single/composite_test.py D DEVICE_SERIAL path/to/update.bin

The test writes TEST.BIN eight times and stages UPDATE.BIN during Compact
polling. Eject separately to install. Use the actual drive letter and serial.

Observed F407 hardware results with 14,196-byte package and 115200 setting:
339 CRC-checked replies during file operations, max observed RTT 6.69 ms.
CDC retained ownership at offset 128 after MSC eject and finished updating.
The signed manifest and installed application matched SWD readback.
Loader binary 33,216 bytes. Static RAM 8,080 bytes vs 101,972 before.
The old application and loader were restored and the full backup matched.
