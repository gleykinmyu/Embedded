# Migrating byte streams to io::Result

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
