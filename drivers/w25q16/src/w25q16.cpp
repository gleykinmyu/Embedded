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

Status Flash::begin(Timeout& timer, misc::Millis timeoutMs, Operation operation) noexcept {
    if (!time_.millis || !time_.delayMs || timeoutMs > io::ITransfer::kMaxTimeout)
        return Status::InvalidArgument;
    if (!timeoutMs)
        return Status::Timeout;
    if (operation == Operation::Access && !identified_)
        return Status::NotReady;
    timer.start(time_.millis(), timeoutMs);
    return waitReady(timer, readyPollMs, WaitPhase::BeforeCommand);
}

Status Flash::send(Timeout timer, io::ITransfer::Segments parts) noexcept {
    const auto remainingMs = timer.remaining(time_.millis());
    if (!remainingMs)
        return Status::Timeout;
    const auto result = spi_.transfer(parts, remainingMs);
    if (result != Status::Ok)
        return result;
    return timer.timedOut(time_.millis()) ? Status::Timeout : Status::Ok;
}

Status Flash::readStatusRegister(Timeout timer, Byte& flags) noexcept {
    const Byte instruction = opcode::readStatus;
    const Transfer parts[]{Transfer::write({&instruction, 1}), Transfer::read({&flags, 1})};
    return send(timer, parts);
}

Status Flash::waitReady(Timeout timer, misc::Millis pollIntervalMs, WaitPhase phase) noexcept {
    for (;;) {
        Byte flags{};
        const auto result = readStatusRegister(timer, flags);
        if (result != Status::Ok)
            return result;
        if (!(flags & busy))
            return phase == WaitPhase::AfterWrite && (flags & wel) ? Status::AccessDenied
                                                                   : Status::Ok;
        const auto remainingMs = timer.remaining(time_.millis());
        if (!remainingMs)
            return Status::Timeout;
        time_.delayMs(std::min(pollIntervalMs, remainingMs));
    }
}

Status Flash::probe(misc::Millis timeoutMs) noexcept {
    identified_ = false;
    Timeout timer;
    auto result = begin(timer, timeoutMs, Operation::Probe);
    if (result != Status::Ok)
        return result;
    const Byte instruction = opcode::readId;
    std::array<Byte, jedecId.size()> id{};
    const Transfer parts[]{Transfer::write({&instruction, 1}), Transfer::read(id)};
    result = send(timer, parts);
    if (result != Status::Ok)
        return result;
    identified_ = id == jedecId;
    return identified_ ? Status::Ok : Status::Unsupported;
}

Status Flash::readData(Timeout timer, std::uint32_t address, io::Bytes dst) noexcept {
    const auto commandBytes = command(opcode::readData, address);
    const Transfer parts[]{Transfer::write(commandBytes), Transfer::read(dst)};
    return send(timer, parts);
}

Status Flash::read(std::uint32_t address, io::Bytes dst, misc::Millis timeoutMs) noexcept {
    if (dst.empty())
        return Status::InvalidArgument;
    if (address >= capacity || dst.size() > capacity - address)
        return Status::OutOfRange;
    Timeout timer;
    const auto result = begin(timer, timeoutMs, Operation::Access);
    return result == Status::Ok ? readData(timer, address, dst) : result;
}

Status Flash::enableWrite(Timeout timer) noexcept {
    const Byte instruction = opcode::writeEnable;
    const Transfer parts[]{Transfer::write({&instruction, 1})};
    auto result = send(timer, parts);
    if (result != Status::Ok)
        return result;
    Byte flags{};
    result = readStatusRegister(timer, flags);
    if (result != Status::Ok)
        return result;
    return (flags & (busy | wel)) == wel ? Status::Ok : Status::AccessDenied;
}

// An empty expected span denotes a whole erased sector.
Status Flash::verify(Timeout timer, std::uint32_t address, io::ConstBytes data) noexcept {
    Byte buffer[verifyBlockSize];
    const auto size = data.empty() ? sectorSize : data.size();
    for (std::size_t pos = 0; pos < size;) {
        const auto n = std::min<std::size_t>(size - pos, sizeof buffer);
        auto result = readData(timer, address + static_cast<std::uint32_t>(pos), {buffer, n});
        if (result != Status::Ok)
            return result;
        for (std::size_t i = 0; i < n; ++i)
            if (buffer[i] != (data.empty() ? erasedByte : data[pos + i]))
                return Status::DataError;
        pos += n;
    }
    return timer.timedOut(time_.millis()) ? Status::Timeout : Status::Ok;
}

Status Flash::programPage(std::uint32_t address, io::ConstBytes src,
                          misc::Millis timeoutMs) noexcept {
    if (src.empty())
        return Status::InvalidArgument;
    if (address >= capacity || src.size() > pageSize - address % pageSize)
        return Status::OutOfRange;
    Timeout timer;
    auto result = begin(timer, timeoutMs, Operation::Access);
    if (result != Status::Ok)
        return result;
    result = issueProgram(timer, address, src);
    if (result != Status::Ok)
        return result;
    result = waitReady(timer, programPollMs, WaitPhase::AfterWrite);
    return result == Status::Ok ? verify(timer, address, src) : result;
}

Status Flash::eraseSector(std::uint32_t address, misc::Millis timeoutMs) noexcept {
    if (address >= capacity)
        return Status::OutOfRange;
    if (address % sectorSize)
        return Status::InvalidArgument;
    Timeout timer;
    auto result = begin(timer, timeoutMs, Operation::Access);
    if (result != Status::Ok)
        return result;
    result = issueErase(timer, address);
    if (result != Status::Ok)
        return result;
    result = waitReady(timer, erasePollMs, WaitPhase::AfterWrite);
    return result == Status::Ok ? verify(timer, address, {}) : result;
}
Status Flash::issueProgram(Timeout timer, uint32_t address, io::ConstBytes src) noexcept {
    auto result = enableWrite(timer);
    if (result != Status::Ok)
        return result;
    const auto commandBytes = command(opcode::pageProgram, address);
    const Transfer parts[]{Transfer::write(commandBytes), Transfer::write(src)};
    return send(timer, parts);
}
Status Flash::issueErase(Timeout timer, uint32_t address) noexcept {
    auto result = enableWrite(timer);
    if (result != Status::Ok)
        return result;
    const auto commandBytes = command(opcode::sectorErase, address);
    const Transfer parts[]{Transfer::write(commandBytes)};
    return send(timer, parts);
}
Status Flash::ready(Timeout timer, bool afterWrite) noexcept {
    if (!identified_)
        return Status::NotReady;
    Byte flags{};
    auto s = readStatusRegister(timer, flags);
    if (s != Status::Ok)
        return s;
    if (flags & busy)
        return Status::WouldBlock;
    return afterWrite && (flags & wel) ? Status::AccessDenied : Status::Ok;
}
} // namespace w25q16
