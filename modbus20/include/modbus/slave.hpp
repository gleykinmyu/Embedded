#pragma once
#include <modbus/register_map.hpp>
#include <modbus/fast/arbitration.hpp>
#include <modbus/protocol/nano.hpp>
#include <modbus/transport/rtu.hpp>
#include <optional>
#include <type_traits>

namespace modbus {
struct Config {
    uint8_t address;
    uint32_t serialNumber = 0;
    uint32_t turnaroundUs = 0;
    uint32_t txTimeoutUs = 100000;
    bool wbDiscovery = false; // FC46 marker 6, low 28 bits must be unique
};
struct Statistics {
    uint32_t requests{}, responses{}, crcErrors{}, frameErrors{}, exceptions{}, ioErrors{};
    uint32_t eventPolls{}, eventPackets{}, subscriptions{}, arbitrationWon{}, arbitrationLost{};
    uint32_t arbitrationLate{}, maxLatenessUs{};
    uint32_t eventAcks{}, lastBadHeader{};
};
struct NoDiagnostics {};
struct NoFast {};
template<class Port>
class FastModbus {
    fast::Schedule modern, legacy;
    fast::ArbitrationEngine<Port> engine;
    fast::ArbitrationEngine<Port> discovery;
    fast::ArbitrationEngine<Port>* current = nullptr;
    uint16_t tolerance;
    bool valid;

public:
    FastModbus(Port& port, uint32_t baud, uint8_t symbolBits, uint16_t toleranceUs,
               uint8_t stops = 0)
        : engine(port, modern), discovery(port, legacy), tolerance(toleranceUs),
          valid(modern.configure(baud, symbolBits, false, toleranceUs, stops) &&
                legacy.configure(baud, symbolBits, true, toleranceUs)) {}
    bool ok() const { return valid; }
    io::Status reconfigure(serial::IPort& uart, const serial::Config& cfg, uint8_t bits) {
        if (engine.active() || discovery.active() || !uart.txIdle())
            return io::Status::WouldBlock;
        fast::Schedule a, b;
        if (!a.configure(cfg.baud, bits, false, tolerance,
                         cfg.stopBits == serial::StopBits::Two ? 2 : 1) ||
            !b.configure(cfg.baud, bits, true, tolerance))
            return io::Status::Unsupported;
        auto status = uart.configure(cfg);
        if (status == io::Status::Ok) {
            modern = a;
            legacy = b;
            valid = true;
        }
        return status;
    }
    bool start(fast::Arbitration plan, uint32_t end) {
        current = plan.legacy ? &discovery : &engine;
        return current->start(plan, end);
    }
    auto& active() { return *current; }
    void cancel() {
        if (current)
            current->cancel();
    }
};

// Single bus owner. Application tasks may update the model under map.lock().
// Use poll() with IFrameReceiver or fill workspace.rx and submit a complete ADU.
template<class Map, class Space, class Extension = NoFast, class Diagnostics = Statistics,
         class Backend = NanoBackend>
class Slave {
    static constexpr bool enabled = !std::is_same_v<Extension, NoFast>;
    static constexpr bool counters = std::is_same_v<Diagnostics, Statistics>;
    using Status = io::Status;
    enum class Phase : uint8_t { Idle, Arbitrating, Waiting, Writing, Returning };
    RtuLink link;
    Map& map;
    Space& workspace;
    Extension* ext = nullptr;
    [[no_unique_address]] std::conditional_t<enabled, std::optional<typename Map::Device>, NoFast>
        device;
    std::optional<Backend> backend;
    [[no_unique_address]] Diagnostics stats{};
    Config cfg{};
    Phase phase = Phase::Idle;
    timing::TimeoutUs budget;
    uint32_t deadline = 0;
    size_t length = 0;

    Status release() {
        auto status = link.cancel();
        phase = status == Status::Ok ? Phase::Idle : Phase::Returning;
        if constexpr (counters)
            if (status != Status::Ok && status != Status::WouldBlock)
                ++stats.ioErrors;
        return status;
    }
    Status fail(Status error) {
        if constexpr (counters)
            ++stats.ioErrors;
        cancel();
        return error;
    }
    fast::Reply dispatch(io::ConstBytes q) {
        auto& b = *backend;
        if constexpr (enabled) {
            if (q.size() >= 5 && q[1] == 0x46 && (q[2] == 0x10 || q[2] == 0x18)) {
                map.drain(*device);
                if constexpr (counters)
                    if (q[0] == 253 && q[2] == 0x10)
                        ++stats.eventPolls;
            }
            constexpr bool trackAck = counters && requires { device->eventFlag(); };
            [[maybe_unused]] uint8_t before{};
            if constexpr (trackAck)
                before = device->eventFlag();
            auto reply = device->handle(q.data(), uint16_t(q.size()), workspace.tx.data(),
                                        Backend::dispatch, &b, workspace.tx.size(), true);
            if constexpr (trackAck)
                if (before != device->eventFlag())
                    ++stats.eventAcks;
            return reply;
        } else {
            return fast::standard(cfg.address, q.data(), uint16_t(q.size()), workspace.tx.data(),
                                  Backend::dispatch, &b, workspace.tx.size(), true);
        }
    }

public:
    Slave(RtuTransport t, Map& m, Space& w)
        requires std::is_same_v<Extension, NoFast>
        : link(t), map(m), workspace(w) {}
    Slave(RtuTransport t, Map& m, Space& w, Extension& f)
        requires(!std::is_same_v<Extension, NoFast>)
        : link(t), map(m), workspace(w), ext(&f) {}
    ~Slave() { cancel(); }
    bool begin(Config config) {
        // Scanned nodes use the 0xf....... key range. On a shared line
        // the remaining 28 bits must also be unique among participants.
        if constexpr (enabled)
            if (config.serialNumber >= (config.wbDiscovery ? 0x10000000UL : 0xf0000000UL))
                return false;
        if (backend || !link.valid() || !config.address || config.address > 247 ||
            !config.txTimeoutUs || config.txTimeoutUs > timing::TimeoutUs::kMaxDuration ||
            config.turnaroundUs >= config.txTimeoutUs || !map.freeze())
            return false;
        cfg = config;
        if constexpr (enabled) {
            if (!ext->ok() || workspace.tx.size() < 14 || workspace.rx.size() < 11)
                return false;
            device.emplace(cfg.address, cfg.serialNumber);
            if (!map.bind(*device)) {
                device.reset();
                return false;
            }
        }
        backend.emplace(map.access(), cfg.address);
        if (!backend->ok()) {
            backend.reset();
            return false;
        }
        return true;
    }
    bool busy() const { return phase != Phase::Idle; }
    // Optional idle-time work for slow targets. Keep the regular drain on
    // dispatch for changes arriving after this call. Single polling owner.
    bool stageEvents() requires(enabled) {
        if (!backend || busy())
            return false;
        map.drain(*device);
        return true;
    }
    // The PDU bridge uses a private virtual RTU address. The outer dispatcher
    // owns wire addresses. Preserve subscriptions and pending snapshots.
    bool setAddress(uint8_t address) {
        if (!backend || busy() || !address || address > 247)
            return false;
        if constexpr (enabled)
            device->setAddress(address);
        cfg.address = address;
        return true;
    }
    uint32_t nextDeadline() const {
        if constexpr (enabled)
            if (phase == Phase::Arbitrating)
                return ext->active().nextDeadline();
        return deadline;
    }
    const Backend& protocol() const { return *backend; }
    const Diagnostics& statistics() const { return stats; }
    void resetStatistics() { stats = {}; }
    void cancel() {
        if constexpr (enabled)
            if (phase == Phase::Arbitrating)
                ext->cancel();
        phase = Phase::Idle;
        budget.stop();
        length = 0;
        release();
    }
    // A paused application may reject work while keeping the RTU bus responsive.
    Status submit(FrameInfo frame, bool deviceBusy = false) {
        if (!backend || busy())
            return Status::NotReady;
        if (frame.size < 4 || frame.size > workspace.rx.size()) {
            if constexpr (counters)
                ++stats.frameErrors;
            return Status::DataError;
        }
        io::ConstBytes q(workspace.rx.data(), frame.size);
        if (fast::crc(q.data(), uint16_t(frame.size))) {
            if constexpr (counters) {
                ++stats.crcErrors;
                stats.lastBadHeader = (uint32_t(frame.size) << 16) | fast::be(q.data());
            }
            return Status::DataError;
        }
        if constexpr (counters)
            ++stats.requests;
        fast::Reply r{};
        if (deviceBusy) {
            if (q[0] != cfg.address)
                return Status::Ok;
            if (workspace.tx.size() < 5)
                return fail(Status::Overflow);
            auto* out = workspace.tx.data();
            out[0] = q[0];
            out[1] = q[1] | 0x80;
            out[2] = 6; // Server Device Busy
            r.length = fast::seal(out, 3);
        } else {
            r = dispatch(q);
        }
        if (!r.length)
            return Status::Ok;
        if (r.length > workspace.tx.size())
            return fail(Status::Overflow);
        length = r.length;
        if constexpr (enabled) {
            if (r.arb.bits) {
                if (cfg.wbDiscovery && r.arb.bits == 32 && !r.arb.legacy && workspace.tx[2] == 3)
                    r.arb.key |= 0x60000000UL;
                if (!ext->start(r.arb, frame.end))
                    return fail(Status::IoError);
                phase = Phase::Arbitrating;
                return Status::WouldBlock;
            }
        }
        deadline = frame.end + cfg.turnaroundUs;
        phase = Phase::Waiting;
        budget.start(frame.end, cfg.txTimeoutUs);
        return Status::WouldBlock;
    }

    Status poll() {
        if (!backend)
            return Status::NotReady;
        if (phase == Phase::Returning)
            return release();
        if (!busy()) {
            auto f = link.receive(workspace.rx);
            if (!f) {
                if (f.status != Status::WouldBlock && counters) {
                    if constexpr (counters)
                        ++stats.frameErrors;
                }
                return f.status;
            }
            return submit(f.value);
        }
        auto now = link.now();
        if constexpr (enabled) {
            if (phase == Phase::Arbitrating) {
                auto& a = ext->active();
                auto target = a.nextDeadline();
                if (int32_t(now - target) < 0)
                    return Status::WouldBlock;
                auto state = a.step(now);
                if constexpr (counters)
                    if (now - target > stats.maxLatenessUs)
                        stats.maxLatenessUs = now - target;
                if (a.active())
                    return Status::WouldBlock;
                if (state == fast::State::Lost || state == fast::State::Late) {
                    // In either case peers can finish the round on the same RX line.
                    const bool late = state == fast::State::Late;
                    if constexpr (counters) {
                        if (late)
                            ++stats.arbitrationLate;
                        else
                            ++stats.arbitrationLost;
                    }
                    const auto kind = workspace.tx[1] == 0x60 ? ArbitrationKind::LegacyDiscovery :
                        workspace.tx[2] == 0x11 || workspace.tx[2] == 0x12 ?
                            ArbitrationKind::Events : ArbitrationKind::Discovery;
                    link.arbitrationLost(now, kind);
                    cancel();
                    return late ? Status::Timeout : Status::Ok;
                }
                if (state != fast::State::Won)
                    return fail(Status::IoError);
                if constexpr (counters)
                    ++stats.arbitrationWon;
                budget.start(now, cfg.txTimeoutUs);
                deadline = target;
                if constexpr (requires { a.responseGuard(); })
                    deadline += a.responseGuard();
                phase = Phase::Waiting;
            }
        }
        if (budget.timedOut(now))
            return fail(Status::Timeout);
        if (phase == Phase::Waiting && int32_t(now - deadline) < 0)
            return Status::WouldBlock;
        phase = Phase::Writing;
        io::ConstBytes response(workspace.tx.data(), length);
        auto status = link.transmit(response);
        if (status == Status::WouldBlock)
            return status;
        if (status != Status::Ok)
            return fail(status);
        if constexpr (enabled)
            device->sent(response.data(), uint16_t(length));
        if constexpr (counters) {
            ++stats.responses;
            stats.exceptions += bool(response[1] & 0x80);
            stats.eventPackets += response[1] == 0x46 && response[2] == 0x11;
            stats.subscriptions += response[1] == 0x46 && response[2] == 0x18;
        }
        phase = Phase::Idle;
        budget.stop();
        length = 0;
        return release();
    }
};
template<class M, class W>
Slave(RtuTransport, M&, W&) -> Slave<M, W>;
template<class M, class W, class F>
Slave(RtuTransport, M&, W&, F&) -> Slave<M, W, F>;
} // namespace modbus
