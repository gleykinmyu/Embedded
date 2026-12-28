#pragma once
#ifdef NDEBUG
#error "Virtual bus tests require assertions enabled"
#endif
#include <modbus/fast/arbitration.hpp>
#include <serial/simulator.hpp>
#include <algorithm>
#include <cassert>
#include <deque>
#include <queue>
#include <random>
#include <vector>

namespace lab {
using namespace modbus::fast;
using Bytes = std::vector<uint8_t>;
inline Bytes frame(Bytes bytes) {
    auto n = bytes.size();
    bytes.resize(n + 2);
    seal(bytes.data(), uint16_t(n));
    return bytes;
}

// The wire carries completed dominant symbols. Simultaneous 0xff drivers
// are legal. Independent response frames from multiple winners are not.
struct Wire {
    uint32_t elapsed = 0, character = 0;
    struct Pulse {
        uint32_t completion;
        unsigned sender;
    };
    std::vector<Pulse> pulses;
};
struct Port final : IArbitrationPort {
    Wire& wire;
    unsigned id;
    size_t cursor = 0;
    bool owned = false, fault = false, txFault = false;
    unsigned releases = 0;
    Port(Wire& w, unsigned i) : wire(w), id(i) {}
    bool begin() noexcept override {
        if (owned)
            return false;
        owned = true;
        cursor = wire.pulses.size();
        return true;
    }
    Line activity() noexcept override {
        assert(owned);
        if (fault)
            return Line::Error;
        bool seen = false;
        while (cursor < wire.pulses.size() && wire.pulses[cursor].completion <= wire.elapsed) {
            seen |= wire.pulses[cursor++].sender != id;
        }
        return seen ? Line::Active : Line::Quiet;
    }
    bool dominant() noexcept override {
        assert(owned);
        if (txFault)
            return false;
        wire.pulses.push_back({wire.elapsed + wire.character, id});
        return true;
    }
    void end() noexcept override {
        assert(owned);
        owned = false;
        ++releases;
    }
};

struct Node {
    uint8_t id;
    uint32_t sn;
    Device<2> device;
    Port line;
    ArbitrationEngine<Port> engine;
    serial::Simulator hw;
    serial::BufferedPort<serial::Simulator, 32, 2> uart{hw};
    uint8_t out[256]{};
    Reply reply{};
    Node(Wire& w, const Schedule& s, uint8_t address, uint32_t serial, serial::Config cfg)
        : id(address), sn(serial), device(id, sn), line(w, id), engine(line, s) {
        assert(uart.open(cfg) == io::Status::Ok);
        assert(device.bind(4, 100, 2));
    }
    void request(const Bytes& q) {
        for (auto b : q) {
            hw.inject(b);
            uart.irq();
        }
        uint8_t rx[256];
        auto r = uart.read(io::Bytes(rx, q.size()));
        assert(r && r.value == q.size());
        reply = device.handle(rx, uint16_t(r.value), out, nullptr, nullptr);
    }
    Bytes send() {
        Bytes result;
        for (unsigned i = 0; i < reply.length; ++i) {
            auto w = uart.write(io::ConstBytes(out + i, 1));
            assert(w && w.value == 1);
            uart.irq();
            uint8_t b;
            assert(hw.finish(b));
            result.push_back(b);
        }
        assert(uart.sync() == io::Status::Ok && uart.txIdle());
        assert(crc(result.data(), reply.length) == 0);
        device.sent(out, reply.length);
        return result;
    }
};

struct VirtualBus {
    Wire wire;
    Schedule schedule;
    serial::Config cfg{};
    std::deque<Node> nodes;
    std::mt19937 rng{0x5a17};
    unsigned rounds = 0, collisions = 0, winners = 0, late = 0, losses = 0, failures = 0;
    uint32_t epoch = UINT32_MAX - 1100;
    explicit VirtualBus(uint32_t baud = 115200) {
        cfg.baud = baud;
        cfg.stopBits = serial::StopBits::Two;
        wire.character = (11000000UL + baud - 1) / baud;
    }
    Node& add(uint8_t id, uint32_t sn) { return nodes.emplace_back(wire, schedule, id, sn, cfg); }
    Bytes broadcast(const Bytes& q, unsigned jitter = 0, int delayed = -1, unsigned delaySlot = 0) {
        assert(q.size() >= 3 && q.size() <= 32);
        assert(schedule.configure(cfg.baud, 11, q[1] == 0x60, 12));
        wire.elapsed = 0;
        wire.pulses.clear();
        ++rounds;
        winners = 0;
        using Wake = std::pair<uint32_t, unsigned>;
        std::priority_queue<Wake, std::vector<Wake>, std::greater<Wake>> queue;
        auto wake = [&](unsigned i) {
            auto& n = nodes[i];
            auto t = uint32_t(n.engine.nextDeadline() - epoch);
            assert(t == n.reply.arb.deadline(cfg.baud, n.engine.index()));
            t += rng() % (jitter + 1);
            if (n.id == delayed && n.engine.index() == delaySlot)
                t += 25;
            queue.emplace(t, i);
        };
        for (unsigned i = 0; i < nodes.size(); ++i) {
            auto& n = nodes[i];
            n.request(q);
            if (n.reply.length && n.reply.arb.bits) {
                assert(n.engine.start(n.reply.arb, epoch));
                wake(i);
            }
        }
        Node* winner = nullptr;
        while (!queue.empty()) {
            auto [t, i] = queue.top();
            queue.pop();
            wire.elapsed = t;
            auto& e = nodes[i].engine;
            auto state = e.step(epoch + t);
            if (e.active())
                wake(i);
            else if (state == State::Won) {
                ++winners;
                winner = &nodes[i];
            } else if (state == State::Lost)
                ++losses;
            else if (state == State::Late)
                ++late;
            else
                ++failures;
        }
        for (auto& n : nodes)
            assert(!n.line.owned);
        epoch += wire.elapsed + 50000;
        if (winners > 1)
            ++collisions;
        return winners == 1 ? winner->send() : Bytes{};
    }
};
} // namespace lab
