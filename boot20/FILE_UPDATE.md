# Frozen files as a Boot20 transport

`boot::FileUpdate<Manager, Cursor>` is a pull adapter for the same
UpdateManager used by Compact and Modbus. Keep all manager calls on the
same task. Assign a unique, nonzero owner. The cursor must return a
borrowed prefix of at most the requested size and advance once per
`take(limit)`. Keep the volume frozen until the adapter returns a
terminal result. It retries WouldBlock with the same span. A short read
with no data before the declared end aborts the transaction. Call step
with a positive block budget. On successful activation hand off to the
platform reboot path. The adapter does not poll the filesystem or retain
an offline resume session.

The ESP32-S3 example uses two USB mass-storage logical units. LUN 0 is
always read-only. The optional LUN 1 is a RAM block device with single
owner handoff after the completion of SCSI START STOP UNIT with LoEj set
and Start clear. SYNCHRONIZE CACHE and writes alone never activate.
The USB task stops serving LUN 1 before publishing the atomic eject flag.
The consumer may then inspect the volume or reformat it and call
`remountExchange()`. Format only while the volume is offline.

`io::block::FatInbox` formats a caller-owned 4608-sector buffer. It uses
the fixed geometry of ReadOnlyFat with a smaller declared sector count.
It inspects only two caller-specified short names at the root. It checks
geometry, both FAT copies, the exact chain length and end marker. Long
names, deleted entries and other files are ignored. There is no general
filesystem mount. Treat every byte as untrusted. Validate the content
using the selected backend, even after the chain passes validation.

For EspOtaAB the exchange file contains the 104-byte metadata produced
by boot20.esp_ota.metadata followed by the unchanged application image.
`esp32::completeOtaFile` checks SHA-256 before opening an OTA destination.
EspOtaAB still verifies the signature against its configured key, family,
profile and actual length, and verifies the resulting image before selection.
The metadata and image remain in the frozen volume throughout the operation.
