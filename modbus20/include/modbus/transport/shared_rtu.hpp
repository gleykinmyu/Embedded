#pragma once
#include <modbus/fast/device.hpp>
#include <modbus/transport/rtu.hpp>

namespace modbus {
namespace detail {

// Track other stations' traffic without doing a frame-sized CRC pass
// while the next request may already be arriving.
struct ForeignRx {
    uint16_t crc = 0xffff;
    bool tracking = false;
    bool complete = false;

    bool verified() const { return tracking && crc == 0; }

    void append(const uint8_t* p, uint16_t n, uint8_t local, bool error) {
        complete = false;
        if (n == 1) {
            tracking = p[0] && p[0] <= 247 && p[0] != local;
            crc = 0xffff;
        }
        if (error || n > 256)
            tracking = false;
        if (!tracking)
            return;
        crc = fast::crc(p + n - 1, 1, crc);
        if (crc || n < 5)
            return;
        // Only shorten the gap for known response lengths. Other frames
        // must wait for the normal RTU boundary.
        switch (p[1]) {
        case 3:
        case 4:
            complete = p[2] && !(p[2] & 1) && n == 5u + p[2];
            break;
        case 6:
        case 16:
            complete = n == 8;
            break;
        }
    }
};

// After losing an event or discovery poll, the UART may still see dominant
// symbols before the winner's ADU. Never expose a request behind a prefix.
struct FastRx {
    uint8_t remaining = 0;
    uint32_t since = 0;
    uint32_t window = 0;

    ArbitrationKind kind = ArbitrationKind::Events;

    void start(uint32_t now, ArbitrationKind mode = ArbitrationKind::Events) {
        kind = mode;
        remaining = mode == ArbitrationKind::Events ? 11 : 31;
        since = now;
    }

    uint16_t finish(uint8_t* p, uint16_t n, uint8_t local, uint32_t first) {
        if (!remaining)
            return n;
        const auto limit = remaining;
        remaining = 0;
        if (first - since > window)
            return n;
        uint16_t k = 0;
        while (k < n && k < limit && p[k] == 0xff)
            ++k;
        // Recessive slots can exceed an RTU gap. Keep the remaining symbol
        // budget across such gaps, but never carry it into another poll.
        if (k == n) {
            remaining = limit - k;
            return 0;
        }
        if (!k || n - k < 5)
            return n;
        const auto* q = p + k;
        const auto len = n - k;
        if (kind == ArbitrationKind::Events) {
            const bool empty = len == 5 && q[0] == 253 && q[2] == 0x12;
            const bool events = len >= 8 && q[0] && q[0] <= 247 && q[0] != local && q[2] == 0x11 &&
                                len == int(8 + q[5]);
            if (q[1] != 0x46 || !(empty || events))
                return n;
        } else {
            const uint8_t fc = kind == ArbitrationKind::LegacyDiscovery ? 0x60 : 0x46;
            if (q[0] != 253 || q[1] != fc || !((q[2] == 3 && len == 10) || (q[2] == 4 && len == 5)))
                return n;
        }
        // Leave both CRC bytes intact for the normal slave CRC check.
        memmove(p, q, n - k);
        return n - k;
    }
};

} // namespace detail

// Byte-at-a-time RTU on a shared bus. Use the same workspace until the
// boundary. The caller supplies timestamps in microseconds, including wrap.
class SharedRtuReceiver {
    FrameReceiver frames;
    detail::FastRx prefix;
    detail::ForeignRx foreign;
    uint32_t first{}, end{}, gap{}, symbol{}, early{}, tail{}, eventDelay{};
    uint32_t windows[3]{};
    uint16_t count{};
    bool dropping{};
    uint32_t skipped{};

public:
    bool configure(uint32_t baud, uint8_t bits, uint32_t tailUs = 0,
                   bool fastEventBoundary = false) {
        if (baud < 1200 || baud > 115200 || bits < 10 || bits > 12)
            return false;
        reset();
        gap = (3500000UL * bits + baud - 1) / baud;
        symbol = (1000000UL * bits + baud - 1) / baud;
        tail = tailUs;
        const fast::Arbitration plan{0, 12, false};
        windows[0] = plan.deadline(baud, 12, bits);
        windows[1] = plan.deadline(baud, 32, bits);
        windows[2] = fast::Arbitration{0, 32, true}.deadline(baud, 32, bits);
        early = baud >= 38400 ? 300 : plan.deadline(baud, 0, bits) / 2;
        // Optional for slow CPUs on a fixed-format FC46 event poll.
        // Wait at least 1.5 character times, including RX completion jitter.
        eventDelay = fastEventBoundary && baud == 115200 ? 2 * symbol : early;
        return true;
    }
    uint32_t gapUs() const { return gap; }
    bool pending() const { return count != 0; }
    uint32_t foreignFrames() const { return skipped; }
    void reset() {
        frames.reset();
        prefix.remaining = 0;
        count = 0;
        dropping = false;
    }
    void arbitrationLost(uint32_t now, ArbitrationKind kind) {
        prefix.window = windows[kind == ArbitrationKind::Events      ? 0
                                : kind == ArbitrationKind::Discovery ? 1
                                                                     : 2];
        prefix.start(now, kind);
    }

    void push(io::Bytes b, uint8_t x, uint32_t now, uint8_t local, bool error = false) {
        if (!count)
            first = now;
        end = now;
        if (count < 257)
            ++count;
        if (error || count > b.size() || count > 256) {
            dropping = true;
            frames.invalidate();
        }
        if (!dropping) {
            (void)frames.append(b, {&x, 1}, false, end);
            foreign.append(b.data(), count, local, false);
        }
    }

    io::Result<FrameInfo> idle(io::Bytes b, uint32_t now, uint8_t local) {
        constexpr auto wait = io::Status::WouldBlock;
        if (!count)
            return {wait, {}};
        uint32_t delay = gap;
        if (!dropping && b.size() >= count) {
            if (foreign.complete)
                delay = symbol;
            else if (count == 5 && b[0] == 253 && (b[1] == 70 || b[1] == 96) &&
                     (b[2] == 1 || b[2] == 2))
                delay = b[1] == 96 ? early / 2 : early;
            else if (count == 9 && b[0] == 253 && b[1] == 70 && b[2] == 16)
                delay = eventDelay;
        }
        if (now - end < delay + tail)
            return {wait, {}};
        count = 0;
        dropping = false;
        auto frame = frames.append(b, {}, true, end + tail);
        if (!frame) {
            prefix.remaining = 0;
            return frame;
        }
        if (frame.value.size >= 4 && foreign.verified()) {
            prefix.remaining = 0;
            ++skipped;
            return {wait, {}};
        }
        frame.value.size = prefix.finish(b.data(), frame.value.size, local, first);
        if (!frame.value.size)
            return {wait, {}};
        // An excluded slave can still receive its ACK in this poll. Deliver
        // the request intact and observe all slots without counting a loss.
        if (frame.value.size == 9 && b[0] == 253 && b[1] == 0x46 && b[2] == 0x10 && b[3] > local &&
            b[3] <= 247 && !fast::crc(b.data(), 9)) {
            // Passive timestamps are taken after UART reception. Allow one
            // symbol for RX completion and one for peer and polling jitter.
            prefix.window = windows[0] + 2 * symbol;
            prefix.start(frame.value.end);
            prefix.remaining = 12;
        }
        return frame;
    }
};
} // namespace modbus
