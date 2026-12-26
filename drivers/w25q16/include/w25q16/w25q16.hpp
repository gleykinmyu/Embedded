#pragma once
#include <io/spi.hpp>
#include <timing/timeout.hpp>

namespace w25q16 {
// One owner. Probe after power-up or replacement before using the device.
class Flash {
public:
    static constexpr std::uint32_t capacity = 2u * 1024 * 1024;
    static constexpr std::uint32_t pageSize = 256;
    static constexpr std::uint32_t sectorSize = 4096;
    Flash(io::ISpiDevice& spi, misc::TimeFunctions time) noexcept : spi_(spi), time_(time) {}
    [[nodiscard]] io::Status probe(misc::Millis ms) noexcept;
    [[nodiscard]] io::Status read(std::uint32_t address, io::Bytes dst, misc::Millis ms) noexcept;
    [[nodiscard]] io::Status programPage(std::uint32_t address, io::ConstBytes src,
                                          misc::Millis ms) noexcept;
    [[nodiscard]] io::Status eraseSector(std::uint32_t address, misc::Millis ms) noexcept;
private:
    io::ISpiDevice& spi_;
    misc::TimeFunctions time_;
    bool identified_ = false;
    io::Status begin(timing::Timeout& timer, misc::Millis ms, bool probing = false) noexcept;
    io::Status send(timing::Timeout timer, io::ITransfer::Segments parts) noexcept;
    io::Status status(timing::Timeout timer, std::uint8_t& flags) noexcept;
    io::Status ready(timing::Timeout timer, misc::Millis interval, bool afterWrite = false) noexcept;
    io::Status enable(timing::Timeout timer) noexcept;
    io::Status readData(timing::Timeout timer, std::uint32_t address, io::Bytes dst) noexcept;
    io::Status verify(timing::Timeout timer, std::uint32_t address, io::ConstBytes data) noexcept;
};
} // namespace w25q16
