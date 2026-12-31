#pragma once
#include <io/block.hpp>
#include <stm32f4xx_hal.h>

namespace stm32f4::sd {
enum class WidthPolicy : std::uint8_t { Configured, Automatic };
enum class BusWidth : std::uint8_t { Inactive, One = 1, Four = 4 };
enum class Phase : std::uint8_t { None, Initialize, ConfigureBus, Read, Write, Sync };
struct Failure {
    Phase phase{};
    io::Status status{};
    std::uint32_t halError{};
    std::uint32_t flags{};
    std::uint32_t response{};
    io::block::Address first{};
    std::uint32_t count{};
    misc::Millis elapsedMs{};
    bool pollingStatus{};
};

class Dma;
// Exclusive SDIO handle. Board provides clocks, pins, CD and MSP hooks.
// Cube's blocking init and internal commands may outlast the requested budget.
class Device final : public io::block::IBlockDevice {
public:
    explicit Device(SD_HandleTypeDef& handle, WidthPolicy policy = WidthPolicy::Configured) noexcept
        : handle_(handle), policy_(policy) {}
    Device(SD_HandleTypeDef&, WidthPolicy, Dma&) noexcept;
    [[nodiscard]] bool usesDma() const noexcept { return dma_ != nullptr; }
    [[nodiscard]] BusWidth busWidth() const noexcept { return width_; }
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    [[nodiscard]] io::block::State state() const noexcept override { return state_; }
    [[nodiscard]] io::Result<io::block::Layout> layout() const noexcept override;
    [[nodiscard]] io::Status initialize(misc::Millis) noexcept override;
    void deinitialize() noexcept override;
    [[nodiscard]] io::Status read(io::block::Address, io::Bytes, misc::Millis) noexcept override;
    [[nodiscard]] io::Status write(io::block::Address, io::ConstBytes,
                                   misc::Millis) noexcept override;
    [[nodiscard]] io::Status sync(misc::Millis) noexcept override;
    [[nodiscard]] const Failure& lastFailure() const noexcept { return failure_; }

private:
    friend class Dma;
    enum class Probe { None, Narrow, Wide };
    static io::Status classify(HAL_StatusTypeDef, std::uint32_t) noexcept;
    struct Operation {
        bool widthProbe{};
        Phase phase;
        misc::Millis start;
        timing::Timeout budget;
        io::block::Address first;
        std::uint32_t count;
        Operation(Phase p, misc::Millis timeout, io::block::Address address = 0,
                  std::uint32_t blocks = 0) noexcept
            : phase(p), start(HAL_GetTick()), budget(start, timeout), first(address),
              count(blocks) {}
        misc::Millis remaining() const noexcept { return budget.remaining(HAL_GetTick()); }
    };
    Dma* dma_{};
    io::Status (*runDma_)(Device&, Operation&, std::uint8_t*) noexcept {};
    io::Status startBus(Operation&, BusWidth) noexcept;
    io::Status selectWidth(Operation&) noexcept;
    io::Status transfer(Phase, io::block::Address, std::uint8_t*, std::size_t, misc::Millis,
                        Probe probe = Probe::None) noexcept;
    io::Status checkReady(const Operation&) noexcept;
    io::Status waitReady(const Operation&, void (*pause)() noexcept = nullptr) noexcept;
    io::Status fail(const Operation&, io::Status, bool polling = false) noexcept;
    SD_HandleTypeDef& handle_;
    io::block::State state_{io::block::State::Uninitialized};
    WidthPolicy policy_;
    BusWidth width_{BusWidth::Inactive};
    Failure failure_{};
};
} // namespace stm32f4::sd
