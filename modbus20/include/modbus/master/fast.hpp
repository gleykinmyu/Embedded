#pragma once
#include <modbus/fast/device.hpp>

namespace modbus::master {
struct Ack {
    uint8_t id = 0, flag = 0;
};
struct Event {
    uint8_t type;
    uint16_t address;
    const uint8_t* bytes;
    uint8_t size;
    // Supported event values use little-endian Fast payloads.
    bool value(uint16_t& out) const {
        if ((type == 1 || type == 2) && size == 1 && bytes[0] <= 1) {
            out = bytes[0];
            return true;
        }
        if (type == 4 && size == 2) {
            out = uint16_t(bytes[0]) | (uint16_t(bytes[1]) << 8);
            return true;
        }
        return false;
    }
};
namespace fast {
using modbus::fast::be;
using modbus::fast::crc;
using modbus::fast::seal;
inline bool valid(const uint8_t* tx, const uint8_t* p, uint16_t n) {
    if (n < 5 || p[1] != tx[1] || crc(p, n))
        return false;
    if (tx[2] == 1 || tx[2] == 2)
        return p[0] == 253 &&
               ((p[2] == 4 && n == 5) || (p[2] == 3 && n == 10 && p[7] >= 1 && p[7] <= 247));
    if (tx[2] == 0x18) {
        uint8_t maskBytes = (tx[7] + 7u) / 8;
        return p[0] == tx[0] && p[2] == 0x18 && n == 6u + maskBytes && p[3] == maskBytes;
    }
    if (p[2] == 0x12)
        return p[0] == 253 && n == 5;
    if (p[2] != 0x11 || p[0] < tx[3] || p[0] > 247 || n < 12 || p[3] > 1 || !p[4] ||
        p[5] != n - 8 || p[5] > tx[4])
        return false;
    unsigned records = 0;
    for (unsigned i = 6; i < n - 2u;) {
        if (i + 4 > n - 2u || i + 4 + p[i] > n - 2u)
            return false;
        const auto type = p[i + 1];
        if (((type == 1 || type == 2) && (p[i] != 1 || p[i + 4] > 1)) || (type == 4 && p[i] != 2) ||
            (type == 15 && p[i] != 0))
            return false;
        i += 4 + p[i];
        ++records;
    }
    return records <= p[4];
}

// Optional link framing for a complete capture including arbitration.
// Accept FF or a single low data bit per slot only. Keep valid() strict
// for applications that already supply bare ADUs.
inline bool stripArbitration(const uint8_t* tx, uint8_t* frame, uint16_t& size,
                             unsigned consumed = 0) {
    if (tx[0] != 253 || (tx[1] != 0x46 && tx[1] != 0x60))
        return false;
    const unsigned limit = tx[2] == 1 || tx[2] == 2 ? 32 :
                           tx[1] == 0x46 && tx[2] == 0x10 ? 12 : 0;
    if (!limit || consumed > limit)
        return false;
    for (unsigned i = 0; i <= limit - consumed && i + 5 <= size; ++i) {
        if (valid(tx, frame + i, uint16_t(size - i))) {
            size -= i;
            if (i)
                memmove(frame, frame + i, size);
            return true;
        }
        const uint8_t low = uint8_t(~frame[i]);
        if (low & (low - 1))
            break;
    }
    return false;
}
} // namespace fast

// Explicit commit: save ACK only after the application accepts the whole batch.
// One outstanding snapshot on this dedicated test bus. Retries can change total.
template<unsigned Capacity>
class Inbox {
    uint8_t payload[Capacity]{};
    uint8_t length = 0;
    Ack pending{};

public:
    enum class Delivery { Invalid, Empty, Fresh, Duplicate, Full };
    Ack ack() const { return pending; }
    void reset() {
        pending = {};
        length = 0;
    }
    template<class M, class Consumer>
    Delivery accept(const M& master, Consumer&& consume) {
        auto p = master.events();
        if (!p)
            return Delivery::Invalid;
        if (p[2] == 0x12) {
            reset();
            return Delivery::Empty;
        }
        if (p[5] > Capacity)
            return Delivery::Full;
        if (pending.id == p[0] && pending.flag == p[3] && length == p[5] &&
            !memcmp(payload, p + 6, length))
            return Delivery::Duplicate;
        // Consumer processes an already validated range synchronously.
        if (!consume(p[0], p + 6, p[5]))
            return Delivery::Full;
        length = p[5];
        memcpy(payload, p + 6, length);
        pending = {p[0], p[3]};
        return Delivery::Fresh;
    }
};
template<class Fn>
void forEachEvent(const uint8_t* records, uint8_t size, Fn fn) {
    for (unsigned i = 0; i + 4 <= size && i + 4 + records[i] <= size; i += 4 + records[i])
        fn(Event{records[i + 1], fast::be(records + i + 2), records + i + 4, records[i]});
}
} // namespace modbus::master
