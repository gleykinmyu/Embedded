#include <crc/iso_hdlc.hpp>
#include <array>
#include <cstdlib>

int main() {
    using B = std::uint8_t;
    constexpr std::array digits{B{0x31}, B{0x32}, B{0x33}, B{0x34}, B{0x35},
                                B{0x36}, B{0x37}, B{0x38}, B{0x39}};
    static_assert(crc::crc32IsoHdlc({}) == 0);
    static_assert(crc::crc32IsoHdlc(digits) == 0xcbf43926u);
    static_assert(crc::crc32IsoHdlc(std::array<B, 254>{}) == 0x5ec98d30u);
    std::array<B, 256> data{};
    for (unsigned i = 0; i < data.size(); ++i)
        data[i] = B(i);
    crc::Crc32IsoHdlc crc;
    for (std::size_t n = 0; n <= data.size(); ++n) {
        crc.reset();
        auto input = std::span(data);
        crc.update(input.first(n));
        if (crc.value() != crc::crc32IsoHdlc(input.first(n)))
            std::abort();
        crc.update({});
        crc.update(input.subspan(n));
        if (crc.value() != 0x29058c73u)
            std::abort();
    }
}
