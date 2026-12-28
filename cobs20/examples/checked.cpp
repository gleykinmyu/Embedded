#include <cobs/codec.hpp>
#include <crc/iso_hdlc.hpp>
#include <algorithm>
#include <cstdlib>

// Example policy only. Reserve four bytes at the end of the sender's message.
namespace {
using B = std::uint8_t;
constexpr std::size_t crcBytes = 4;

auto trailer(cobs::Input payload) {
    auto sum = crc::crc32IsoHdlc(payload);
    return std::array{B(sum & 255), B((sum >> 8) & 255), B((sum >> 16) & 255), B(sum >> 24)};
}
cobs::Result send(cobs::Output message, cobs::Output wire) {
    if (message.size() < crcBytes)
        return {cobs::Status::NoSpace, 0};
    auto crc = trailer(message.first(message.size() - crcBytes));
    std::ranges::copy(crc, message.last(crcBytes).begin());
    return cobs::encodeFrame(message, wire);
}
bool valid(cobs::Input message) {
    if (message.size() < crcBytes)
        return false;
    auto data = message.first(message.size() - crcBytes);
    return std::ranges::equal(trailer(data), message.last(crcBytes));
}
} // namespace

int main() {
    std::array<B, 3 + crcBytes> message{B{0x11}, B{}, B{0x22}};
    std::array<B, cobs::maxFrameSize(message.size()).value> wire{};
    auto r = send(message, wire);
    constexpr std::array expected{B{2},    B{0x11}, B{6},    B{0x22}, B{0xb1},
                                  B{0x51}, B{0xc5}, B{0x37}, B{}};
    if (!r || r.value != expected.size() || wire != expected)
        std::abort();
    cobs::Receiver<3 + crcBytes> rx;
    auto e = rx.feed(wire);
    if (e.status != cobs::Status::Frame || !valid(e.payload))
        std::abort();
    auto payload = e.payload.first(e.payload.size() - crcBytes);
    if (!std::ranges::equal(payload, cobs::Input(message).first(3)))
        std::abort();

    // Substituting a nonzero byte preserves framing but changes the checksum.
    wire[1] ^= B{1};
    e = rx.feed(wire);
    if (e.status != cobs::Status::Frame || valid(e.payload))
        std::abort();
    if (valid({}) || !valid(std::array<B, 4>{}))
        std::abort();
}
