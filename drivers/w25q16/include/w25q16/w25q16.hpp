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
    [[nodiscard]] io::Status probe(misc::Millis timeoutMs) noexcept;
    [[nodiscard]] io::Status read(std::uint32_t address, io::Bytes dst,
                                  misc::Millis timeoutMs) noexcept;
    [[nodiscard]] io::Status programPage(std::uint32_t address, io::ConstBytes src,
                                         misc::Millis timeoutMs) noexcept;
    [[nodiscard]] io::Status eraseSector(std::uint32_t address, misc::Millis timeoutMs) noexcept;

private:
    friend class Async;
    io::Status issueProgram(timing::Timeout, std::uint32_t, io::ConstBytes) noexcept;
    io::Status issueErase(timing::Timeout, std::uint32_t) noexcept;
    io::Status ready(timing::Timeout, bool afterWrite) noexcept;
    io::ISpiDevice& spi_;
    misc::TimeFunctions time_;
    bool identified_ = false;

    enum class Operation { Probe, Access };
    enum class WaitPhase { BeforeCommand, AfterWrite };

    io::Status begin(timing::Timeout& timer, misc::Millis timeoutMs, Operation operation) noexcept;
    io::Status send(timing::Timeout timer, io::ITransfer::Segments parts) noexcept;
    io::Status readStatusRegister(timing::Timeout timer, std::uint8_t& flags) noexcept;
    io::Status waitReady(timing::Timeout timer, misc::Millis pollIntervalMs,
                         WaitPhase phase) noexcept;
    io::Status enableWrite(timing::Timeout timer) noexcept;
    io::Status readData(timing::Timeout timer, std::uint32_t address, io::Bytes dst) noexcept;
    io::Status verify(timing::Timeout timer, std::uint32_t address, io::ConstBytes data) noexcept;
};
} // namespace w25q16
