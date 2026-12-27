#include <io/i2c.hpp>
#include <io/spi.hpp>
#include <timing/timeout.hpp>
#include <array>
#include <type_traits>

namespace {
using io::Status;
using io::Transfer;
using Byte = std::uint8_t;
static_assert(std::is_trivially_copyable_v<Transfer>);
static_assert(sizeof(Transfer) == 2 * sizeof(Byte*) + sizeof(std::size_t));
static_assert(sizeof(io::II2cDevice) == sizeof(io::ITransfer));
static_assert(sizeof(io::ISpiDevice) == sizeof(io::ITransfer));
constexpr Byte command[]{0x03, 0x12, 0x30, 0x00};
static_assert(Transfer::write(command).isWrite());
static_assert(Transfer::write(command).valid());
static_assert(!Transfer::read({}).valid());
static_assert(Transfer::write(command).size() == 4);
static_assert(Transfer::write(command).rx().empty());

struct Spi final : io::ISpiDevice {
    std::array<Byte, 16> wire{};
    unsigned calls{}, selected{}, released{}, bytes{};
    misc::Millis now = UINT32_MAX - 2;
    misc::Millis budget{};
    bool busy = false;
    Status doTransfer(Segments parts, misc::Millis ms) noexcept override {
        ++calls;
        budget = ms;
        auto capacity = wire.size();
        for (auto part : parts) {
            if (part.size() > capacity)
                return Status::OutOfRange;
            capacity -= part.size();
        }
        if (!ms)
            return Status::Timeout;
        timing::Timeout timer;
        timer.start(now, ms);
        if (busy)
            ++now; // One tick spent acquiring the shared bus.
        if (timer.timedOut(now))
            return Status::Timeout;
        ++selected;
        struct Release {
            unsigned& count;
            ~Release() { ++count; }
        } release{released};
        bytes = 0;
        for (auto part : parts) {
            for (std::size_t i = 0; i < part.size(); ++i) {
                if (timer.timedOut(now))
                    return Status::Timeout;
                wire[bytes] = part.isRead() ? 0xff : part.tx()[i];
                if (!part.isWrite())
                    part.rx()[i] = Byte(0xa0 + bytes);
                ++bytes;
                ++now;
            }
        }
        return Status::Ok;
    }
};

struct I2c final : io::II2cDevice {
    unsigned calls{}, starts{}, stops{};
    Byte reg{};
    Status doI2cTransfer(Segments parts, misc::Millis ms) noexcept override {
        ++calls;
        if (!ms)
            return Status::Timeout;
        bool read = parts.front().isRead();
        ++starts;
        for (auto part : parts) {
            if (part.isRead() != read) {
                read = part.isRead();
                ++starts;
            }
            for (auto b : part.tx())
                reg = b;
            for (auto& b : part.rx())
                b = reg++;
        }
        ++stops;
        return Status::Ok;
    }
};
} // namespace

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr))                                                                               \
            return __LINE__;                                                                       \
    } while (false)
int main() {
    Spi spi;
    io::ITransfer& device = spi;
    Byte dst[3]{};
    Byte work[]{1, 2, 3, 4};
    const auto write = Transfer::write(command);
    const auto read = Transfer::read(dst);
    CHECK(read.isRead() && read.tx().empty() && read.rx().size() == 3);
    CHECK(device.transfer({}, 20) == Status::InvalidArgument);
    CHECK(spi.write({}, 20) == Status::InvalidArgument);
    CHECK(spi.transfer({write, Transfer::read({})}, 20) == Status::InvalidArgument);
    CHECK(spi.exchange(command, dst, 20) == Status::InvalidArgument);
    CHECK(spi.exchange(dst, work, 20) == Status::InvalidArgument);
    CHECK(spi.exchange({work, 3}, {work + 1, 3}, 20) == Status::InvalidArgument);
    CHECK(spi.exchange({work + 1, 3}, {work, 3}, 20) == Status::InvalidArgument);
    static_assert(io::ITransfer::kMaxTimeout == timing::Timeout::kMaxDuration);
    CHECK(spi.read(dst, io::ITransfer::kMaxTimeout + 1) == Status::InvalidArgument);
    CHECK(spi.read(dst, UINT32_MAX) == Status::InvalidArgument);
    CHECK(spi.read(dst, 0x80000000u) == Status::InvalidArgument);
    CHECK(!spi.calls && !spi.selected);
    CHECK(spi.write(command, 0) == Status::Timeout && !spi.selected);
    CHECK(device.writeRead(command, dst, 20) == Status::Ok);
    CHECK(spi.calls == 2 && spi.selected == 1 && spi.released == 1 && spi.bytes == 7);
    CHECK(spi.budget == 20 && dst[0] == 0xa4 && dst[2] == 0xa6);
    for (unsigned i = 0; i < 7; ++i)
        CHECK(spi.wire[i] == (i < 4 ? command[i] : 0xff));

    CHECK(spi.exchange(work, 10) == Status::Ok);
    CHECK(spi.wire[0] == 1 && spi.wire[3] == 4 && work[0] == 0xa0 && work[3] == 0xa3);
    CHECK(spi.exchange(command, work, 20) == Status::Ok && spi.wire[0] == 3);
    CHECK(spi.read(dst, io::ITransfer::kMaxTimeout) == Status::Ok);
    CHECK(spi.budget == io::ITransfer::kMaxTimeout);
    const std::array parts{write, read};
    spi.busy = true;
    CHECK(spi.transfer(parts, 6) == Status::Timeout);
    CHECK(spi.bytes == 5 && spi.selected == spi.released);
    const auto before = spi.selected;
    CHECK(spi.transfer(parts, 1) == Status::Timeout && spi.selected == before);
    Byte oversized[16]{};
    CHECK(spi.writeRead(command, oversized, 20) == Status::OutOfRange && spi.selected == before);

    I2c bus;
    io::ITransfer& sensor = bus;
    const auto duplex = Transfer::exchange(command, work);
    CHECK(duplex.isExchange() && !duplex.isWrite() && !duplex.isRead());
    CHECK(sensor.transfer({write, duplex}, 10) == Status::Unsupported);
    CHECK(!bus.calls && !bus.starts);
    CHECK(sensor.transfer({write, read}, 0) == Status::Timeout);
    CHECK(bus.calls == 1 && !bus.starts && !bus.stops);
    Byte reg = 0x10;
    CHECK(sensor.transfer(
              {Transfer::write({&reg, 1}), Transfer::read({dst, 1}), Transfer::read({dst + 1, 2})},
              10) == Status::Ok);
    CHECK(bus.calls == 2 && bus.starts == 2 && bus.stops == 1);
    CHECK(dst[0] == 0x10 && dst[2] == 0x12);
    CHECK(sensor.writeRead({&reg, 1}, dst, 10) == Status::Ok);
    CHECK(bus.starts == 4 && bus.stops == 2);
    return 0;
}
