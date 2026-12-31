# CRC-32/ISO-HDLC

Link the header-only C++20 target `crc20`. The portable bitwise implementation
uses one 32-bit state, no lookup table, no allocation and no hardware peripheral.

```cpp
#include <crc/iso_hdlc.hpp>

auto sum = crc::crc32IsoHdlc(bytes); // std::span<const std::uint8_t>
crc::Crc32IsoHdlc running;
running.update(bytes.first(split));
auto prefix = running.value(); // non-destructive
running.update(bytes.subspan(split));
auto whole = running.value(); // same as sum
running.reset();
```

Width 32, polynomial `04C11DB7`, reflected form `EDB88320`, RefIn and
RefOut true, init and xorout `FFFFFFFF`. Empty input gives zero.
ASCII `123456789` gives `CBF43926`. Reproduce the independent test values with
`python -c "import zlib; print([hex(zlib.crc32(x)) for x in (bytes(range(256)), bytes(254), b'123456789')])"`.

The caller chooses the protected fields and serialization. See the
[checked COBS example](../cobs20/examples/checked.cpp) for a little-endian
trailer. CRC detects accidental corruption and provides no authentication.
See [test commands and measurements](../cobs20/README.md#verification).

## Split input

Link crc20 or add mem20/include alongside crc20/include. Pass a
`mem::SplitSpan<std::uint8_t>` or its read-only equivalent to
`crc::crc32IsoHdlc` or the incremental update method. The two parts
are processed in order with no intermediate finalization or copy.
