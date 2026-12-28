# boot20

Link boot20 and include <boot/loader.hpp>. Select the policy at compile time.

```cpp
boot::SingleSlot policy(flash, auth);
boot::Loader loader(policy);
```

Only SingleSlot is implemented. Other policies must implement Strategy.
Call poll with an io::IByteReader and reset on timeout or session change.
One call consumes up to 64 bytes. Erase and verification can block.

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
U requests HEADER. After signature verification and erase, DATA requests
the payload. OK indicates verified installation. G starts the validated app.
Timeout after 15 seconds of inactivity or session change requires a new U.

Host test boot_single_slot models 503 byte-operation boundaries including both
endpoints with a test verifier. Real USB timing during erase, power interruption
and handoff still require bench verification.
