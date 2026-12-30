# F407 RAM disk experiment

Opt-in build on top of 276712c. Dedicated MSC loader, normal CDC application.
The loader reuses the Cube FS low level driver and bench-only ST demo IDs.
No concurrent CDC or UART update in this build. No SD writes.

Use the existing build.ps1 toolchain and micro-ecc parameters. From console20/bench,
build -Flash -Single App -Msc, run python single/package.py on the resulting
lto/flash/single directory once, then build -Flash -Single Loader -Msc
in the same output tree. Packaging replaces the key. Keep the matched pair.
Back up all Flash before installing the loader via SWD on the isolated F407VG.

Copy update.bin as UPDATE.BIN to the root of F407UPDATE. Eject the volume.
The successful START STOP UNIT eject status phase freezes the medium.
The foreground checks both FAT copies, the bounded chain and payload SHA-256,
then FileUpdate owner 4 feeds the common manager. SingleSlot checks the
signed manifest before erase and verifies stored bytes before launch.

The 192-sector FAT12 disk has 185 data sectors (94,720 bytes before OS files).
Only the fixed layout and short root name are supported. Do not reformat.
The disk is volatile. A reset discards staged bytes. Any write including
Windows metadata suppresses the 60 s idle boot. Eject to leave the disk.
An invalid package falls back to a valid installed image, otherwise resets
to MSC. There is no host-visible result file. This is a bench prototype.

Hardware results on Windows, STM32F407VG, 3.24 V, 8 MHz HSE

- Loader 25,492 bytes, .data + .bss 101,972 bytes.
- Modified final byte in a 14,196-byte package. Eject returned to recovery.
  SWD confirmed unchanged metadata sector and first application sector.
- Valid package copied and read back. Same two sectors unchanged before eject.
  After eject COM9 reported v3.2-MSC. SWD matched the complete 116-byte
  manifest and all 14,080 application bytes to the signed package.
- Reinstalled v3.2 through MSC with its matching key, restored the original
  loader via SWD and compared the entire 1 MiB to the original backup.
