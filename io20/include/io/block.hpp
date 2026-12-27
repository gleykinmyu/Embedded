#pragma once
#include "bytes.hpp"
#include "status.hpp"
#include <misc/time.hpp>
#include <timing/timeout.hpp>

namespace io::block {

using Address = std::uint32_t;
enum class State : std::uint8_t { Uninitialized, Ready, ReadOnly, Fault };

struct Layout {
    std::uint32_t blockSize; // Bytes per logical block.
    std::uint32_t blockCount;

    [[nodiscard]] constexpr std::uint64_t capacity() const noexcept {
        return std::uint64_t{blockSize} * blockCount;
    }
};

// One owner serializes calls and invalidates the device on media change.
// State and layout are local queries. Layout is stable while initialized.
class IBlockDevice {
public:
    static constexpr misc::Millis kMaxTimeout = timing::Timeout::kMaxDuration;
    virtual ~IBlockDevice() = default;
    [[nodiscard]] virtual State state() const noexcept = 0;
    [[nodiscard]] virtual Result<Layout> layout() const noexcept = 0;

    // One finite budget per call. Zero permits immediate completion only.
    [[nodiscard]] virtual Status initialize(misc::Millis timeoutMs) noexcept = 0;
    // Invalidate without flushing. Call sync before a planned shutdown.
    virtual void deinitialize() noexcept = 0;

    // Borrow the buffer until return. Transfer whole blocks starting at first.
    // Failure may leave partial progress. AccessDenied means write protection.
    [[nodiscard]] virtual Status read(Address first, Bytes buffer,
                                      misc::Millis timeoutMs) noexcept = 0;
    [[nodiscard]] virtual Status write(Address first, ConstBytes buffer,
                                       misc::Millis timeoutMs) noexcept = 0;
    [[nodiscard]] virtual Status sync(misc::Millis timeoutMs) noexcept = 0;
};

} // namespace io::block
