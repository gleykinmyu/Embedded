#include <w25q16/w25q16.hpp>
#include <algorithm>
#include <array>

namespace w25q16 {
using io::Status;
using io::Transfer;
using timing::Timeout;
using Byte = std::uint8_t;

namespace {
namespace opcode {
constexpr Byte pageProgram = 0x02;
constexpr Byte readData = 0x03;
constexpr Byte readStatus = 0x05;
constexpr Byte writeEnable = 0x06;
constexpr Byte sectorErase = 0x20;
constexpr Byte readId = 0x9f;
}

constexpr std::array<Byte, 3> jedecId{0xef, 0x40, 0x15};
constexpr Byte busy = 0x01;
constexpr Byte wel = 0x02;
constexpr Byte erasedByte = 0xff;
constexpr std::size_t verifyBlockSize = 64;
constexpr misc::Millis readyPollMs = 1;
constexpr misc::Millis programPollMs = 1;
constexpr misc::Millis erasePollMs = 5;

constexpr auto command(Byte opcode, std::uint32_t addr) noexcept {
    return std::array<Byte, 4>{opcode, Byte(addr >> 16), Byte(addr >> 8), Byte(addr)};
}
}

Status Flash::begin(Timeout& timer, misc::Millis ms, bool probing) noexcept {
    if (!time_.millis || !time_.delayMs || ms > io::ITransfer::kMaxTimeout)
        return Status::InvalidArgument;
    if (!ms) return Status::Timeout;
    if (!probing && !identified_) return Status::NotReady;
    timer.start(time_.millis(), ms);
    return ready(timer, readyPollMs);
}

Status Flash::send(Timeout timer, io::ITransfer::Segments parts) noexcept {
    auto left = timer.remaining(time_.millis());
    if (!left) return Status::Timeout;
    auto s = spi_.transfer(parts, left);
    if (s != Status::Ok) return s;
    return timer.timedOut(time_.millis()) ? Status::Timeout : Status::Ok;
}

Status Flash::status(Timeout timer, Byte& flags) noexcept {
    const Byte op = opcode::readStatus;
    const Transfer parts[]{Transfer::write({&op, 1}), Transfer::read({&flags, 1})};
    return send(timer, parts);
}

Status Flash::ready(Timeout timer, misc::Millis interval, bool afterWrite) noexcept {
    for (;;) {
        Byte flags{};
        const auto s = status(timer, flags);
        if (s != Status::Ok) return s;
        if (!(flags & busy))
            return afterWrite && (flags & wel) ? Status::AccessDenied : Status::Ok;
        const auto left = timer.remaining(time_.millis());
        if (!left) return Status::Timeout;
        time_.delayMs(std::min(interval, left));
    }
}

Status Flash::probe(misc::Millis ms) noexcept {
    identified_ = false;
    Timeout timer;
    auto s = begin(timer, ms, true);
    if (s != Status::Ok) return s;
    const Byte op = opcode::readId;
    std::array<Byte, jedecId.size()> id{};
    const Transfer parts[]{Transfer::write({&op, 1}), Transfer::read(id)};
    s = send(timer, parts);
    if (s != Status::Ok) return s;
    identified_ = id == jedecId;
    return identified_ ? Status::Ok : Status::Unsupported;
}

Status Flash::readData(Timeout timer, std::uint32_t address, io::Bytes dst) noexcept {
    const auto cmd = command(opcode::readData, address);
    const Transfer parts[]{Transfer::write(cmd), Transfer::read(dst)};
    return send(timer, parts);
}

Status Flash::read(std::uint32_t address, io::Bytes dst, misc::Millis ms) noexcept {
    if (dst.empty()) return Status::InvalidArgument;
    if (address >= capacity || dst.size() > capacity - address) return Status::OutOfRange;
    Timeout timer;
    const auto s = begin(timer, ms);
    return s == Status::Ok ? readData(timer, address, dst) : s;
}

Status Flash::enable(Timeout timer) noexcept {
    const Byte op = opcode::writeEnable;
    const Transfer parts[]{Transfer::write({&op, 1})};
    auto s = send(timer, parts);
    if (s != Status::Ok) return s;
    Byte flags{};
    s = status(timer, flags);
    if (s != Status::Ok) return s;
    return (flags & (busy | wel)) == wel ? Status::Ok : Status::AccessDenied;
}

// An empty expected span denotes a whole erased sector.
Status Flash::verify(Timeout timer, std::uint32_t address, io::ConstBytes data) noexcept {
    Byte buffer[verifyBlockSize];
    const auto size = data.empty() ? sectorSize : data.size();
    for (std::size_t pos = 0; pos < size;) {
        const auto n = std::min<std::size_t>(size - pos, sizeof buffer);
        auto s = readData(timer, address + static_cast<std::uint32_t>(pos), {buffer, n});
        if (s != Status::Ok) return s;
        for (std::size_t i = 0; i < n; ++i)
            if (buffer[i] != (data.empty() ? erasedByte : data[pos + i])) return Status::DataError;
        pos += n;
    }
    return timer.timedOut(time_.millis()) ? Status::Timeout : Status::Ok;
}

Status Flash::programPage(std::uint32_t address, io::ConstBytes src, misc::Millis ms) noexcept {
    if (src.empty()) return Status::InvalidArgument;
    if (address >= capacity || src.size() > pageSize - address % pageSize)
        return Status::OutOfRange;
    Timeout timer;
    auto s = begin(timer, ms);
    if (s != Status::Ok) return s;
    s = enable(timer);
    if (s != Status::Ok) return s;
    const auto cmd = command(opcode::pageProgram, address);
    const Transfer parts[]{Transfer::write(cmd), Transfer::write(src)};
    s = send(timer, parts);
    if (s != Status::Ok) return s;
    s = ready(timer, programPollMs, true);
    return s == Status::Ok ? verify(timer, address, src) : s;
}

Status Flash::eraseSector(std::uint32_t address, misc::Millis ms) noexcept {
    if (address >= capacity) return Status::OutOfRange;
    if (address % sectorSize) return Status::InvalidArgument;
    Timeout timer;
    auto s = begin(timer, ms);
    if (s != Status::Ok) return s;
    s = enable(timer);
    if (s != Status::Ok) return s;
    const auto cmd = command(opcode::sectorErase, address);
    const Transfer parts[]{Transfer::write(cmd)};
    s = send(timer, parts);
    if (s != Status::Ok) return s;
    s = ready(timer, erasePollMs, true);
    return s == Status::Ok ? verify(timer, address, {}) : s;
}
} // namespace w25q16
