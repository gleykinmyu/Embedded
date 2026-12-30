// Compile only. Inspect symbols and stack usage without linking platform code.
#include <cobs/codec.hpp>
#include <crc/iso_hdlc.hpp>
using Rx = cobs::Receiver<256>;
extern const unsigned char receiverSize[sizeof(Rx)] = {};
cobs::Result packFrame(cobs::Input in, cobs::Output out) noexcept {
    return cobs::encodeFrame(in, out);
}
cobs::Result unpackBody(cobs::Input in, cobs::Output out) noexcept {
    return cobs::decode(in, out);
}
cobs::Event receive(Rx& rx, cobs::Input in) noexcept {
    return rx.feed(in);
}
std::uint32_t checksum(cobs::Input in) noexcept {
    return crc::crc32IsoHdlc(in);
}
