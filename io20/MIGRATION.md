# Migrating io20 consumers

## Removable block devices

Include `<io/removable.hpp>` and wrap a dedicated device with
`io::block::RemovableDevice media(disk, generation);` before binding it.
The board supplies `std::uint32_t generation() noexcept`. Zero means absent.
A new insertion gets a new nonzero number, even if the CID did not change.
Latch short disconnects on the board. Once observed, an invalidated session
cannot become usable by a simple level change. Remount from the owning task.
This wrapper cannot cancel an in-flight hardware operation or invalidate
filesystem caches on its own. Process removal events even while idle.

## Device transactions and timeouts

Link `io20` for the configured SPI and I2C contracts. With manual include
paths add `io20/include`, `misc20/include` and `time20/include`. The latter
provides the common limit used by `ITransfer::kMaxTimeout`.

Audit callers that pass `UINT32_MAX` or durations above `0x3fffffff` ms.
Transactions reject these values before bus access. A direct timer start
clamps them. Zero permits immediate completion only. See the
[transaction contract](TRANSFERS.md) and [timeout migration notes](../README.md#millisecond-timeouts).

## Byte streams and io::Result

Link the existing CMake targets as before. Direct include-path builds using
io20, config20, serial20 or Nextion also need `misc20/include`. Rebuild every
consumer and adapter together. The virtual return types changed.

| Previous API | Current API |
| --- | --- |
| io::SResult | io::Status |
| io::TResult | io::Result<std::size_t> |
| io::SvResult | io::Result<io::StreamOffset> |
| transfer.result, offset.result | transfer.status, offset.status |
| transfer.count | transfer.value |
| offset.value | offset.value |

Include `<io/status.hpp>` for the status and result alone or `<io/stream.hpp>`
for byte streams. Initialize both fields, for example
`io::Result<std::size_t> r{io::Status::WouldBlock, 0};`.
The explicit bool conversion checks only for Ok. A short read can contain
valid bytes alongside EndOfStream. A short write can report WouldBlock.
Advance by the transferred count before deciding whether to retry.

```cpp
#include <io/stream.hpp>

io::Status sendStep(io::IByteWriter& port, io::ConstBytes& pending) noexcept {
    if (pending.empty()) return io::Status::Ok;
    const auto r = port.write(pending);
    if (r.value > pending.size()) return io::Status::DataError;
    pending = pending.subspan(r.value);
    if (!r) return r.status;
    return r.value ? io::Status::Ok : io::Status::WouldBlock;
}
```

Keep pending alive and retry only its remaining suffix when the port is
writable. An empty suffix means all bytes have been accepted. Delivery can
still require a separate flush or sync.

Qualify io::Status when also using config::Status or serial::Status.
The serial port's diagnostic structure retains its result() method.
CodecResult, filesystem results, browser ranges and storage diagnostics keep
their own field names. Avoid global replacements of count or result.

## Filesystem interfaces

Rebuild all file implementations and consumers together. The CMake targets
`io20` and `io20_storage` keep their names. Replace includes and qualify the
filesystem types explicitly.

| Previous include | Current include | Selected types |
| --- | --- | --- |
| io/fs.hpp | io/fs/fs.hpp | io::fs::IVolume, io::fs::IFile, io::fs::IDirectory |
| io/path.hpp | io/fs/path.hpp | io::fs::Path, io::fs::StaticPath |
| io/browser.hpp | io/fs/browser.hpp | io::fs::FileBrowser, io::fs::ExtensionFilter |
| io/save.hpp | io/fs/save.hpp | io::fs::SafeSave, io::fs::BackupPolicy |

Host and FatFs adapter headers stay in their existing directories. Their
classes now live in `io::fs` too. If your code imports `io` and uses
`namespace fs = std::filesystem;`, qualify both namespaces or rename the
local alias to `hostfs`.

- Replace `io::FResult` with `io::fs::Status` for mount, open, close,
  resize, directory operations and publication.
- File read, write, seek, tell, size and sync retain the stream contract.
  For instance, `file.sync()` returns `io::Status` and `file.close()`
  returns `io::fs::Status`.
- `io::fs::SaveDetails::sync` carries a stream status. Its cleanup field
  carries a filesystem status. Keep both when reporting a failure.
- The browser keeps the result, count, range and hasMore fields on the
  corresponding records.

The file format, backup policy and IO_OFFSET_BITS setting are unchanged.

## Document storage and config20

Use `<io/storage/storage.hpp>` for contracts and
`<io/storage/file_storage.hpp>` for the file-backed implementation.
Keep the CMake targets and rebuild callers, job callbacks and concrete stores.

| Previous name | Current name |
| --- | --- |
| io::Outcome | io::storage::Status |
| io::Phase | io::storage::Phase |
| io::WriteMode | io::storage::WriteMode |
| io::StorageResult<T> | io::storage::Result<T> |
| io::StorageOperation<T> | io::storage::Operation<T> |
| io::IStorage<T> | io::storage::IStorage<T> |
| io::FileStorage<T, N> | io::storage::FileStorage<T, N> |
| result.outcome | result.status |

A default storage result starts at Failed and Prepare. The result stores
diagnostics selected by T. Keep the document, store and path alive until the
operation finishes. Only use the destination after a Loaded result.

Check published() for writes. Saved and SavedWithWarning both mean the new
document was published. On a cleanup warning, report the diagnostic and
avoid repeating the write. The file and cleanup fields carry io::fs::Status,
sync carries io::Status, and codec and diagnostic preserve format details.

Pass the result to ConfigManager::complete once on the owning thread.
After a load, check for conflicts before applying the staged document and
call accept with the installed revision. Discard the staged data if rejected.

## Block devices and FatFs R0.12c

Include `io/block.hpp` for the independent device contract. Addresses are
logical block indices. A nonempty byte span must cover an integral number
of blocks. The driver must validate the range and accept byte-aligned buffers.
Read and write borrow the span until return. A failed write may be partial.

To use the passive adapter, compile `io20/adapters/fatfs/diskio.cpp` once
with the same FatFs headers and ffconf.h as ff.c. Omit it if the application
already provides disk_*. The adapter supports one physical disk per table
index. The FatFs configuration determines the logical volume mapping.

```cpp
#include "diskio.hpp"
#include "fat.hpp"
#include <array>

extern io::block::IBlockDevice& card; // Application-owned slot
const std::array disks{io::fatfs::Disk{card, 500}};
io::fs::FatVolume volume{0};

// Once at startup, after constructing the devices
io::Status configure() {
    return io::fatfs::bind(disks);
}

// On insertion, only after a successful bind and teardown of the old volume
bool connectCard() {
    if (card.initialize(2000) != io::Status::Ok)
        return false;
    if (volume.mount() == io::fs::Status::Ok)
        return true;
    card.deinitialize();
    return false;
}
```

Keep the table and devices alive for the entire session. Serialize all calls.
A second bind returns AccessDenied. Each read, write and CTRL_SYNC receives
its own timeout in milliseconds. The adapter forwards multi-sector requests
intact. GET_BLOCK_SIZE reports one sector when erase geometry is unknown.
Use a compatible logical sector size and disable optional TRIM.

The owner handles card detection. Both disk_status and disk_initialize only
inspect local state and layout. Neither starts hardware nor retries an error.
For planned shutdown, stop new requests, flush and close files, verify sync,
unmount and then deinitialize. After removal or fault, block stale requests
and invalidate the old volume before reusing the slot. Never flush stale data
to a replacement card. The table stays bound across media changes.

The host fixture in `io20/tests/ram.cpp` supplies two 4 MiB devices and
exercises the same adapter with the real FatFs implementation.

## Formatting a bound block device

Use io::fs::FatVolume::format(options, workspace) after io::fatfs::bind
and device initialization. The logical drive index selects the device.
The caller owns the workspace (at least one sector, disjoint from media)
and serializes all FatFs calls, including mount and format. Release USB
and other owners first. Use one binding per non-overlapping device.
The adapter refuses mounted drive indices even through another FatVolume.
Direct FatFs calls outside this adapter are outside that guard.

FormatOptions selects Auto (FAT12/16/32), Fat12Or16, Fat32 or optional
ExFat. clusterBytes defaults to automatic. Labels accept up to 11 ASCII
uppercase letters, digits, underscores or hyphens. Set Disk::eraseBlocks
to a power of two in logical sectors, e.g. 8 for 4 KiB NOR with 512-byte
blocks. Default 1 indicates unknown geometry.

The default creates a filesystem at block zero. createMbr replaces the
partition table. To limit the operation to an existing region, bind a
bounded block-device view with createMbr false. Formatting requires
_USE_MKFS, writable FatFs and _MULTI_PARTITION=0. Labels require
_USE_LABEL and exFAT requires _FS_EXFAT. The adapter mounts the new
volume, checks any requested label, unmounts and synchronizes the device.
This is a quick format. It does not erase all data or provide rollback.
