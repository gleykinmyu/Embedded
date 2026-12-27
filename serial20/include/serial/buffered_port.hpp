#pragma once
#include "port.hpp"
#include <atomic>
#include <concepts>

namespace serial {
struct Sample {
    bool present{};
    uint8_t byte{};
    Error errors{};
};
// apply must leave the running port intact on failure. lock restores the
// previous mask via unlock.
template<class H>
concept UartHardware = requires(H& h, const Config& c, uint32_t key, uint8_t b) {
    { h.lock() } noexcept -> std::same_as<uint32_t>;
    { h.unlock(key) } noexcept -> std::same_as<void>;
    { h.apply(c) } noexcept -> std::same_as<io::Status>;
    { h.stop() } noexcept -> std::same_as<void>;
    { h.txIdle() } noexcept -> std::same_as<bool>;
    { h.txReady() } noexcept -> std::same_as<bool>;
    { h.txInterrupt(true) } noexcept -> std::same_as<void>;
    { h.send(b) } noexcept -> std::same_as<void>;
    { h.receive() } noexcept -> std::same_as<Sample>;
};
struct Diagnostics {};
struct NoDiagnostics {};
namespace detail {
template<class H>
struct Guard {
    H& hw;
    uint32_t key;
    explicit Guard(H& h) noexcept : hw(h), key(hw.lock()) {}
    ~Guard() { hw.unlock(key); }
    Guard(const Guard&) = delete;
};
// Two laps distinguish full from empty without losing a cell.
template<size_t N>
class Ring {
    static_assert(N > 0 && N <= UINT32_MAX / 2);
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    std::array<uint8_t, N> bytes;
    std::atomic<uint32_t> head{}, tail{};
    static constexpr bool power = (N & (N - 1)) == 0;
    static uint32_t slot(uint32_t p) noexcept {
        if constexpr (power)
            return p & (N - 1);
        else
            return p < N ? p : p - N;
    }
    static uint32_t next(uint32_t p) noexcept {
        if constexpr (power)
            return p + 1;
        else
            return p + 1 == 2 * N ? 0 : p + 1;
    }
    static uint32_t distance(uint32_t h, uint32_t t) noexcept {
        if constexpr (power)
            return t - h;
        else
            return t >= h ? t - h : t + 2 * N - h;
    }

public:
    size_t size() const noexcept {
        return distance(head.load(std::memory_order_acquire), tail.load(std::memory_order_acquire));
    }
    bool push(uint8_t x) noexcept {
        auto t = tail.load(std::memory_order_relaxed);
        if (distance(head.load(std::memory_order_acquire), t) == N)
            return false;
        bytes[slot(t)] = x;
        tail.store(next(t), std::memory_order_release);
        return true;
    }
    bool pop(uint8_t& x) noexcept {
        auto h = head.load(std::memory_order_relaxed);
        if (h == tail.load(std::memory_order_acquire))
            return false;
        x = bytes[slot(h)];
        head.store(next(h), std::memory_order_release);
        return true;
    }
    void clear() noexcept {
        head.store(tail.load(std::memory_order_relaxed), std::memory_order_relaxed);
    }
};
template<class P, class D>
struct Counters {
    static_assert(std::same_as<D, NoDiagnostics>);
};
template<class P>
struct Counters<P, Diagnostics> : IDiagnostics {
protected:
    Statistics stats{};

public:
    Statistics statistics() const noexcept final {
        Guard g(static_cast<const P*>(this)->hw);
        return stats;
    }
    void resetStatistics() noexcept final {
        Guard g(static_cast<P*>(this)->hw);
        stats = {};
    }
};
} // namespace detail
template<UartHardware H, size_t Rx, size_t Tx, class D = NoDiagnostics>
class BufferedPort final : public IPort, public detail::Counters<BufferedPort<H, Rx, Tx, D>, D> {
    friend struct detail::Counters<BufferedPort, D>;
    static constexpr bool measured = std::same_as<D, Diagnostics>;
    H& hw;
    detail::Ring<Rx> rx;
    detail::Ring<Tx> tx;
    Config cfg{};
    Status faults{};
    bool opened = false;
    void account(Error e) noexcept {
        faults.flags |= e;
        if constexpr (measured) {
            auto& s = this->stats;
            Status f{e};
            s.parityErrors += f.has(Error::Parity);
            s.framingErrors += f.has(Error::Framing);
            s.noiseErrors += f.has(Error::Noise);
            s.overrunErrors += f.has(Error::Overrun);
            s.rxOverflows += f.has(Error::RxOverflow);
            s.hardwareErrors += f.has(Error::Hardware);
        }
    }

public:
    explicit BufferedPort(H& driver) noexcept : hw(driver) {}
    ~BufferedPort() override {
        if (opened) {
            detail::Guard g(hw);
            hw.stop();
        }
    }
    bool isOpen() const noexcept override { return opened; }
    Config config() const noexcept override { return cfg; }
    io::Status open(const Config& c) noexcept override {
        if (opened)
            return io::Status::NotReady;
        if (!c.valid())
            return io::Status::InvalidArgument;
        detail::Guard g(hw);
        auto r = hw.apply(c);
        if (r == io::Status::Ok) {
            cfg = c;
            opened = true;
            faults = {};
        }
        return r;
    }
    io::Status configure(const Config& c) noexcept override {
        if (!opened)
            return io::Status::NotOpen;
        if (!c.valid())
            return io::Status::InvalidArgument;
        detail::Guard g(hw);
        if (tx.size() || !hw.txIdle())
            return io::Status::WouldBlock;
        auto r = hw.apply(c);
        if (r == io::Status::Ok)
            cfg = c;
        return r;
    }
    io::Status close() noexcept override {
        if (!opened)
            return io::Status::NotOpen;
        detail::Guard g(hw);
        if (tx.size() || !hw.txIdle())
            return io::Status::WouldBlock;
        hw.stop();
        opened = false;
        rx.clear();
        return io::Status::Ok;
    }
    size_t available() const noexcept override { return opened ? rx.size() : 0; }
    size_t writable() const noexcept override { return opened ? Tx - tx.size() : 0; }
    Status status() const noexcept override {
        detail::Guard g(hw);
        return faults;
    }
    Status takeErrors() noexcept override {
        detail::Guard g(hw);
        auto old = faults;
        faults = {};
        return old;
    }
    io::Result<std::size_t> read(io::Bytes b) noexcept override {
        if (!opened)
            return {io::Status::NotOpen, 0};
        const size_t limit = std::min(b.size(), Rx);
        size_t n = 0;
        while (n < limit && rx.pop(b[n]))
            ++n;
        auto r = status().result();
        return {r != io::Status::Ok ? r
                : n || b.empty()    ? io::Status::Ok
                                    : io::Status::WouldBlock,
                n};
    }
    io::Result<std::size_t> write(io::ConstBytes b) noexcept override {
        if (!opened)
            return {io::Status::NotOpen, 0};
        const size_t limit = std::min(b.size(), Tx);
        size_t n = 0;
        while (n < limit) {
            if (cfg.dataBits == DataBits::Seven && b[n] > 127)
                break;
            if (!tx.push(b[n]))
                break;
            ++n;
        }
        if (n) {
            detail::Guard g(hw);
            if constexpr (measured)
                this->stats.txPeak = std::max(this->stats.txPeak, uint32_t(tx.size()));
            hw.txInterrupt(true);
        }
        if (n < limit && cfg.dataBits == DataBits::Seven && b[n] > 127)
            return {io::Status::InvalidArgument, n};
        return {n == b.size() ? io::Status::Ok : io::Status::WouldBlock, n};
    }
    bool txIdle() const noexcept override {
        detail::Guard g(hw);
        return opened && !tx.size() && hw.txIdle();
    }
    io::Status sync() noexcept override {
        return !opened ? io::Status::NotOpen : txIdle() ? io::Status::Ok : io::Status::WouldBlock;
    }
    io::Status discardRx() noexcept override {
        if (!opened)
            return io::Status::NotOpen;
        detail::Guard g(hw);
        rx.clear();
        account(hw.receive().errors);
        return io::Status::Ok;
    }
    io::Status discardTx() noexcept override {
        if (!opened)
            return io::Status::NotOpen;
        detail::Guard g(hw);
        hw.txInterrupt(false);
        tx.clear();
        return io::Status::Ok;
    }
    // Bounded IRQ work. Only this handler consumes TX and produces RX.
    void irq() noexcept { (void)irqErrors(); }
    Error irqErrors() noexcept {
        if (!opened)
            return Error::None;
        auto s = hw.receive();
        if (s.present && s.errors == Error::None) {
            if (!rx.push(s.byte))
                s.errors |= Error::RxOverflow;
            else if constexpr (measured) {
                ++this->stats.rxBytes;
                this->stats.rxPeak = std::max(this->stats.rxPeak, uint32_t(rx.size()));
            }
        }
        if (s.errors != Error::None)
            account(s.errors);
        if (hw.txReady()) {
            uint8_t b;
            if (tx.pop(b)) {
                hw.send(b);
                if constexpr (measured)
                    ++this->stats.txBytes;
            } else
                hw.txInterrupt(false);
        }
        return s.errors;
    }
};
} // namespace serial
