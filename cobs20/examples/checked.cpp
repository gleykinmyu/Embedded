#include <cobs/codec.hpp>
#include <crc/iso_hdlc.hpp>
#include <algorithm>
#include <cstdlib>

// The header and payload can come from separate objects.
namespace {
using B = std::uint8_t;
constexpr std::size_t crcBytes = 4;

auto trailer(cobs::Input payload) {
    auto sum = crc::crc32IsoHdlc(payload);
    return std::array{B(sum & 255), B((sum >> 8) & 255), B((sum >> 16) & 255), B(sum >> 24)};
}
cobs::FrameResult send(cobs::Input header, cobs::Input payload, cobs::Output wire) noexcept {
    cobs::Encoder tx(wire);
    crc::Crc32IsoHdlc crc;
    for (auto part : {header, payload}) {
        if (tx.write(part) != cobs::Status::Ok)
            return tx.finish();
        crc.update(part);
    }
    const auto sum = crc.value();
    for (unsigned shift = 0; shift < 32; shift += 8)
        if (tx.write(static_cast<B>(sum >> shift)) != cobs::Status::Ok)
            break;
    return tx.finish();
}
bool valid(cobs::Input message) {
    if (message.size() < crcBytes)
        return false;
    auto data = message.first(message.size() - crcBytes);
    return std::ranges::equal(trailer(data), message.last(crcBytes));
}
} // namespace

int main() {
    std::array<B, 3> message{B{0x11}, B{}, B{0x22}};
    std::array<B, cobs::maxFrameSize(message.size() + crcBytes).value> wire{};
    auto r = send(cobs::Input(message).first(1), cobs::Input(message).subspan(1), wire);
    constexpr std::array expected{B{2},    B{0x11}, B{6},    B{0x22}, B{0xb1},
                                  B{0x51}, B{0xc5}, B{0x37}, B{}};
    if (!r || r.value.size() != expected.size() || wire != expected)
        std::abort();
    std::array<B, 3 + crcBytes> storage{};
    cobs::Decoder rx(storage);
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
