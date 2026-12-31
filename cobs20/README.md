# Classic COBS

Add Embedded as a CMake subdirectory and link `cobs20`. This C++20 header
depends on `misc20` for the result type. No OS, driver, heap or exceptions
are needed. Each wire frame is the encoded body followed by one zero.

```cmake
add_subdirectory(third_party/Embedded EXCLUDE_FROM_ALL)
target_link_libraries(controller PRIVATE cobs20)
```

## Sending

```cpp
#include <cobs/codec.hpp>

constexpr auto bound = cobs::maxFrameSize(256);
static_assert(bound && bound.value == 259);
std::array<std::uint8_t, bound.value> wire{};
auto result = cobs::encodeFrame(payload, wire);
if (result)
    send_now(cobs::Input(wire).first(result.value));
else
    report(result.status);
```

Keep the wire buffer alive and unchanged until the sender finishes.
Input and output spans must not overlap. `encode` and `decode` operate on
bodies without a delimiter. `encodeFrame` includes the delimiter in the
returned length. Each batch operation returns `misc::Result<std::size_t, Status>`.
On failure the length is zero and the destination remains unchanged.
`Malformed` takes precedence over `NoSpace` for invalid bodies.

`maxEncodedSize(n)` and `maxFrameSize(n)` return the same result type.
They check `n + n / 254 + 1` and `n + n / 254 + 2` before adding.
An unrepresentable bound yields `Overflow`. A smaller buffer succeeds
when the actual encoding fits. A short buffer yields `NoSpace`.

| Payload (hex) | Wire (hex) |
|---|---|
| empty | 01 00 |
| 00 | 01 01 00 |
| 11 00 22 | 02 11 02 22 00 |
| 11 22 00 | 03 11 22 01 00 |
| 254 copies of AB | FF (AB Г— 254) 01 00 |

Every full run of 254 nonzero bytes emits FF and starts a new block.
The encoder always closes the last block, including an empty one.
Both decoders also accept a final full FF block without the optional 01.
FF never inserts a zero. A following payload zero at the end of such a run
needs two 01 codes before the delimiter.

## Building a frame in place from separate fields

```cpp
cobs::Result makeFrame(cobs::Output wire, std::uint8_t type, cobs::Input body) {
    cobs::Encoder tx(wire);
    if (tx.write(type) == cobs::Status::Ok)
        (void)tx.write(body);
    return tx.finish();
}
```

Each write accepts a byte or a span disjoint from the destination. It updates
the caller's scratch space immediately. Code positions are backfilled when
blocks close. finish() now returns a length including the delimiter.
Publish only the first result.value bytes on success. NoSpace is sticky
and returns zero length even if the scratch prefix changed. Repeating
finish returns the same length. Writes after success return Finished.
Use reset() only while the original output is still writable.

Encoder accepts one span, two output spans or a mem::SplitSpan<uint8_t>.
write() and both decoder feed() methods also accept split input. consumed
covers both parts up to the first event. See the [UART example](../serial20/README.md)
and [boundary tests](tests/split.cpp). The decoder still needs a payload buffer.

## Receiving

```cpp
cobs::Receiver<256> rx; // persistent, one per line

void onData(cobs::Input chunk) {
    while (!chunk.empty()) {
        auto event = rx.feed(chunk);
        chunk = chunk.subspan(event.consumed);
        if (event.status == cobs::Status::Frame)
            consume_now(event.payload);
        else if (event.status != cobs::Status::NeedMore)
            count_error(event.status);
    }
}
```

For externally placed storage replace the receiver declaration with

```cpp
std::array<std::uint8_t, 256> storage{};
cobs::Decoder rx(storage);
```

Keep storage alive and disjoint from input chunks. Decoder and Receiver
share the same state machine. Receiver owns its array while Decoder borrows
a span. Neither allocates a second array. Each call consumes at least
one byte on nonempty input. It stops at the first event or returns `NeedMore`
after consuming the entire span. Empty input consumes zero. Pass the two
contiguous regions of a wrapping ring in order. A frame view borrows the
receiver until its next feed, reset, discard or destruction. Copy it before
handing it to an asynchronous consumer.

- Bare delimiters are ignored. `01 00` yields a valid empty frame.
- A delimiter inside unfinished literal data yields `Malformed` and ends that frame.
- The first decoded byte beyond capacity yields one `TooLarge`. Continue
  feeding the remainder. The receiver skips through the next delimiter.
- Use `reset()` at a known boundary. After known byte loss, DMA interruption
  or ring overrun use `discardUntilDelimiter()` to suppress the damaged tail.
  An implicit zero is delayed until the next code arrives.

COBS alone cannot reliably detect changed bytes or missing separators.
For example, joining two bodies can produce a different valid message.
The codec sets no transport, addressing, timing or session policy.

## Stream integration and memory

Both codecs use spans of std::uint8_t. The input and output types match
io::ConstBytes and io::Bytes exactly. See the [stream test](tests/stream.cpp)
for two frames split across reads. Process the valid prefix of a short read
even when it ends with EndOfStream. Preserve the unsent suffix after a
partial write. Only the integration test links io20.

Buffer functions use caller storage and constant scratch space. On Cortex-M4F
Receiver<260> occupies 268 bytes including its single 260-byte array. It
decodes directly into that array without saving the encoded frame. A caller
using read() supplies a separate chunk of any convenient size. For 256 data
bytes and a four-byte CRC, TX can use a 260-byte source plus a disjoint
263-byte wire buffer. Encoder can skip the 260-byte staging array when fields are already available separately. These are application buffers, separate from UART rings.

## Optional CRC

Link both `cobs20` and `crc20` for the [tested example](examples/checked.cpp).
It computes [CRC-32/ISO-HDLC](../crc20/README.md) over the original payload,
appends four little-endian bytes, then frames the combined message.
The receiver checks for at least four bytes and verifies the checksum
before exposing the payload to the application. For a 256-byte payload use
`Receiver<260>` and `maxFrameSize(260)`. Check a dynamic payload length
against `SIZE_MAX - 4` before adding the trailer.

Payload `11 00 22` gives checksum `37C551B1` and wire bytes
`02 11 02 22 B1 51 C5 37 00`. This example does not change the COBS API.

## Verification

Run from the Embedded root. For the full host suite supply the project's
ETL include directory. COBS and CRC alone do not require ETL.

```sh
for mode in Debug Release; do
  cmake -S . -B build/$mode -G Ninja -DCMAKE_BUILD_TYPE=$mode -DEMBEDDED_HOST_TESTS=ON -DEMBEDDED_ETL_INCLUDE="$ETL_INCLUDE"
  cmake --build build/$mode
  ctest --test-dir build/$mode --output-on-failure
done
inc="-Imem20/include -Iio20/include -Icobs20/include -Imisc20/include -Icrc20/include"
for src in cobs20/tests/stream.cpp cobs20/tests/codec.cpp crc20/tests/iso_hdlc.cpp cobs20/examples/checked.cpp; do
  clang++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all $inc "$src" -o build/san && ./build/san || exit 1
done
clang++ -std=c++20 -O3 -DNDEBUG $inc cobs20/tests/bench.cpp cobs20/tests/probe.cpp -o build/bench
./build/bench
flags="-std=c++20 -Os -fno-exceptions -fno-rtti -fstack-usage"
arm-none-eabi-g++ $flags $inc -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard -c cobs20/tests/probe.cpp -o build/arm.o
xtensa-esp32-elf-g++ $flags $inc -c cobs20/tests/probe.cpp -o build/esp.o
arm-none-eabi-nm -S build/arm.o
xtensa-esp32-elf-nm -S build/esp.o
cat build/arm.su build/esp.su
```

Checks stay active with NDEBUG. Fixed vectors, all two-way splits, an
independent next-code-index decoder and 100000 xorshift32 cases (seed
`0xc0b52026`) cover valid frames, random chunk sizes and changed bytes.
A mutation may leave a valid message. The oracle checks the actual result.

Local PASS on Windows x64 with LLVM-MinGW 23.1.6, 30/30 tests in both builds
and all four sanitizer executables. Host Receiver<256> size was 272 bytes.
Median of three runs, 200000 calls each, input bytes 00 through FF,
separate translation units without LTO, in ns per call.

| encodeFrame | decode | feed (whole frame) | CRC32 |
|---:|---:|---:|---:|
| 107.3 | 76.4 | 241.9 | 866.8 |

Object compilation PASS. Sizes in bytes. The receiverSize symbol measures
the instance. Each stack column is a compiler-reported static wrapper
frame, excluding caller buffers, interrupts and surrounding tasks.

| Target | Receiver<256> | packFrame | unpackBody | receive | checksum |
|---|---:|---:|---:|---:|---:|
| Cortex-M4F GCC 14.3.1 | 264 | 40 | 40 | 32 | 24 |
| ESP32 Xtensa GCC 13.2.0 | 264 | 64 | 64 | 64 | 48 |

Neither probe object had undefined symbols, including allocation calls.
The host tests use dynamic containers for test data only.
SKIP on-device timings and physical link tests. No hardware was connected.

## Comparing the two paths on Cortex-M4F

[compare.cpp](tests/compare.cpp) takes an 8-byte header and 248 data bytes.
The batch sender stages 256 bytes plus four CRC bytes. The incremental
sender updates CRC separately and writes fields directly to the wire buffer.
Both return the frame size and expose the same 263-byte destination.
RX accepts variable chunks. No UART, application inputs or linker startup
are included. GCC 14.3.1, Thumb, -Os, no LTO. Sizes in bytes.

| TX / RX | text | data | bss | Flash estimate | static RAM | TX stack | RX stack |
|---|---:|---:|---:|---:|---:|---:|---:|
| Batch / Receiver (6f1f22b) | 388 | 0 | 792 | 388 | 792 | 16 | 32 |
| Batch / Receiver (current) | 396 | 0 | 792 | 396 | 792 | 16 | 32 |
| Encoder / Receiver | 786 | 0 | 532 | 786 | 532 | 128 | 32 |
| Encoder / Decoder | 766 | 16 | 523 | 782 | 539 | 128 | 32 |

Flash uses text + initialized data. RAM uses data + bss, before final
link alignment. Stack comes from .su and call sites. At -Os sendFrame
uses 112 bytes and calls Encoder::write with a 16-byte frame. The nested take()
uses zero additional stack. Both incremental variants eliminate one 256-byte copy
and the temporary CRC trailer storage. If a complete message is already
available, batch encoding needs no staging copy. Moving RX storage outside
the object by itself saves no RAM.

Use the flags and inc variables from Verification. Run from the repository root.

```sh
mkdir -p build/base/cobs
git show 6f1f22b:cobs20/include/cobs/codec.hpp > build/base/cobs/codec.hpp
compare() {
  name=$1
  shift
  arm-none-eabi-g++ $flags -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard "$@" $inc -c cobs20/tests/compare.cpp -o build/$name.o
  arm-none-eabi-size build/$name.o
  arm-none-eabi-objdump -drC build/$name.o > build/$name.asm
  cat build/$name.su
}
compare baseline -Ibuild/base -DCOBS_BATCH
compare batch -DCOBS_BATCH
compare owned -DCOBS_OWNED_RX
compare external
```
