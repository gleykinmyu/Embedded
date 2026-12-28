#include <cobs/codec.hpp>
#include <crc/iso_hdlc.hpp>
#include <io/stream.hpp>
#include <algorithm>
#include <cstdlib>
#include <type_traits>

static_assert(std::is_same_v<cobs::Input, io::ConstBytes>);
static_assert(std::is_same_v<cobs::Output, io::Bytes>);

int main() {
    constexpr std::array<std::uint8_t, 3> data{0x11, 0, 0x22};
    std::array<std::uint8_t, 5> wire{};
    auto encoded = cobs::encodeFrame(data, wire);
    if (!encoded || encoded.value != wire.size())
        std::abort();

    std::array<std::uint8_t, 10> storage{};
    io::MemoryStream memory(storage, 0);
    io::IByteStream& port = memory;
    for (int i = 0; i < 2; ++i) {
        auto sent = port.write(wire);
        if (!sent || sent.value != wire.size())
            std::abort();
    }
    if (memory.seek(0) != io::Status::Ok)
        std::abort();

    cobs::Receiver<data.size()> rx;
    std::array<std::uint8_t, 4> buffer{};
    unsigned frames = 0;
    for (;;) {
        const auto read = port.read(buffer);
        // The last read returns EndOfStream together with two valid bytes.
        auto chunk = io::ConstBytes(buffer).first(read.value);
        while (!chunk.empty()) {
            auto event = rx.feed(chunk);
            chunk = chunk.subspan(event.consumed);
            if (event.status == cobs::Status::NeedMore)
                continue;
            if (event.status != cobs::Status::Frame || !std::ranges::equal(event.payload, data) ||
                crc::crc32IsoHdlc(event.payload) != 0x37c551b1u)
                std::abort();
            ++frames;
        }
        if (read.status == io::Status::EndOfStream)
            break;
        if (!read || !read.value)
            std::abort();
    }
    if (frames != 2)
        std::abort();
}
