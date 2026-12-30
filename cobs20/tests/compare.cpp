// Compile twice with -Os. Both paths send 8 header bytes and 248 data
// bytes plus CRC32, and receive arbitrary chunks up to a 260-byte message.
#include <cobs/codec.hpp>
#include <crc/iso_hdlc.hpp>

namespace {
std::uint8_t wire[cobs::maxFrameSize(260).value];
#ifdef COBS_BATCH
std::uint8_t message[260];
#endif
#if defined(COBS_BATCH) || defined(COBS_OWNED_RX)
cobs::Receiver<260> rx;
#else
std::uint8_t decoded[260];
constinit cobs::Decoder rx(decoded);
#endif
} // namespace

extern "C" const std::uint8_t* frameData() {
    return wire;
}
extern "C" std::size_t sendFrame(const std::uint8_t* header, const std::uint8_t* data) {
#ifdef COBS_BATCH
    for (unsigned i = 0; i < 8; ++i)
        message[i] = header[i];
    for (unsigned i = 0; i < 248; ++i)
        message[i + 8] = data[i];
    const auto sum = crc::crc32IsoHdlc({message, 256});
    for (unsigned i = 0; i < 4; ++i)
        message[256 + i] = static_cast<std::uint8_t>(sum >> (8 * i));
    return cobs::encodeFrame(message, wire).value;
#else
    cobs::Encoder tx(wire);
    crc::Crc32IsoHdlc crc;
    for (auto part : {cobs::Input(header, 8), cobs::Input(data, 248)}) {
        if (tx.write(part) != cobs::Status::Ok)
            return 0;
        crc.update(part);
    }
    const auto sum = crc.value();
    for (unsigned i = 0; i < 4; ++i)
        if (tx.write(static_cast<std::uint8_t>(sum >> (8 * i))) != cobs::Status::Ok)
            return 0;
    return tx.finish().value.size();
#endif
}
cobs::Event receiveChunk(cobs::Input chunk) {
    return rx.feed(chunk);
}
