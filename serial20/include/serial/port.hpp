#pragma once
#include <io/stream.hpp>
namespace serial {
using std::size_t;
using std::uint32_t;
using std::uint8_t;

enum class DataBits : uint8_t { Seven = 7, Eight = 8 };
enum class Parity : uint8_t { None, Even, Odd };
enum class StopBits : uint8_t { One, OneAndHalf, Two };
enum class FlowControl : uint8_t { None, Rts, Cts, RtsCts };
struct Config {
    uint32_t baud = 115200;
    DataBits dataBits = DataBits::Eight;
    Parity parity = Parity::None;
    StopBits stopBits = StopBits::One;
    FlowControl flowControl = FlowControl::None;
    constexpr bool valid() const noexcept {
        return baud && (dataBits == DataBits::Seven || dataBits == DataBits::Eight) &&
               parity <= Parity::Odd && stopBits <= StopBits::Two &&
               flowControl <= FlowControl::RtsCts;
    }
    bool operator==(const Config&) const = default;
};
enum class Error : uint8_t {
    None = 0,
    Parity = 1,
    Framing = 2,
    Noise = 4,
    Overrun = 8,
    RxOverflow = 16,
    Hardware = 32
};
constexpr Error operator|(Error a, Error b) noexcept {
    return Error(uint8_t(a) | uint8_t(b));
}
constexpr Error& operator|=(Error& a, Error b) noexcept {
    return a = a | b;
}
struct Status {
    Error flags{};
    constexpr bool has(Error e) const noexcept { return (uint8_t(flags) & uint8_t(e)) != 0; }
    constexpr io::Status result() const noexcept {
        if (has(Error::Hardware))
            return io::Status::IoError;
        if (has(Error::RxOverflow | Error::Overrun))
            return io::Status::Overflow;
        return flags == Error::None ? io::Status::Ok : io::Status::DataError;
    }
};
struct Statistics {
    uint32_t rxBytes{}, txBytes{}, parityErrors{}, framingErrors{}, noiseErrors{}, overrunErrors{},
        rxOverflows{}, hardwareErrors{}, rxPeak{}, txPeak{};
};
struct IDiagnostics {
    virtual ~IDiagnostics() = default;
    virtual Statistics statistics() const noexcept = 0;
    virtual void resetStatistics() noexcept = 0;
};
struct IPort : io::IByteStream {
    virtual io::Status open(const Config&) noexcept = 0;
    virtual io::Status close() noexcept = 0;
    virtual bool isOpen() const noexcept = 0;
    virtual Config config() const noexcept = 0;
    virtual io::Status configure(const Config&) noexcept = 0;
    io::Status setBaud(uint32_t baud) noexcept {
        auto c = config();
        c.baud = baud;
        return configure(c);
    }
    virtual size_t available() const noexcept = 0;
    virtual size_t writable() const noexcept = 0;
    virtual io::Status discardRx() noexcept = 0;
    virtual io::Status discardTx() noexcept = 0;
    virtual bool txIdle() const noexcept = 0;
    virtual Status status() const noexcept = 0;
    virtual Status takeErrors() noexcept = 0;
};
struct IBreakControl {
    virtual ~IBreakControl() = default;
    virtual io::Status startBreak(uint32_t breakUs, uint32_t markUs) noexcept = 0;
};
enum class Direction : uint8_t { Receive, Transmit };
struct IDirectionControl {
    virtual ~IDirectionControl() = default;
    virtual io::Status setDirection(Direction) noexcept = 0;
};
} // namespace serial
