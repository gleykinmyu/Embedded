#pragma once
#include <stdint.h>
#include <string.h>
#ifdef __AVR__
#include <util/crc16.h>
#endif

namespace modbus {
namespace fast {
inline uint16_t be(const uint8_t* p) {
    return (uint16_t(p[0]) << 8) | p[1];
}
inline uint16_t crc(const uint8_t* p, uint16_t n, uint16_t v = 0xffff) {
    while (n--) {
#ifdef __AVR__
        v = _crc16_update(v, *p++);
#else
        v ^= *p++;
        for (uint8_t i = 0; i < 8; i++)
            v = (v >> 1) ^ ((v & 1) ? 0xa001 : 0);
#endif
    }
    return v;
}
inline uint16_t seal(uint8_t* p, uint16_t n) {
    uint16_t c = crc(p, n);
    p[n] = uint8_t(c);
    p[n + 1] = uint8_t(c >> 8);
    return n + 2;
}
// Timings relative to the end of the last stop bit. Use absolute deadlines.
struct Arbitration {
    uint32_t key;
    uint8_t bits;
    bool legacy;
    bool dominant(uint8_t slot) const {
        return slot < bits && !(key & (uint32_t(1) << (bits - 1 - slot)));
    }
    // WB-MR6C 1.28.1, measured from the last stop bit at 8N2. Other
    // rates retain the protocol minimum. Legacy FC60 is independent.
    struct Timing {
        uint32_t firstUs, slotBits;
    };
    static Timing timing(uint32_t baud, uint8_t symbol, uint8_t stops = 0) {
        if (!stops)
            stops = symbol == 10 ? 1 : 2; // 11 defaults to 8N2, pass 1 for 8E1/8O1
        const uint32_t extra = stops == 1 ? (1000000UL + baud / 2) / baud : 0;
        switch (baud) {
        case 9600: return {3670u + extra, 13};
        case 19200: return {1840u + extra, 16};
        case 38400: return {1339u + extra, 16};
        case 57600: return {1172u + extra, 16};
        case 115200: return {1005u + extra, 20};
        default:
            const uint32_t start = (3500000UL * symbol + baud - 1) / baud;
            const uint32_t floor = 800 + (12000000UL + baud - 1) / baud;
            return {start > floor ? start : floor, uint32_t(12 + (baud + 19999UL) / 20000UL)};
        }
    }
    uint32_t deadline(uint32_t baud, uint8_t slot, uint8_t symbol = 11, uint8_t stops = 0) const {
        if (legacy)
            return ((44UL + 20UL * slot) * 1000000UL + baud - 1) / baud;
        const auto t = timing(baud, symbol, stops);
        return t.firstUs + (slot * t.slotBits * 1000000UL + baud - 1) / baud;
    }
};
struct Reply {
    uint16_t length;
    Arbitration arb;
};
// Return PDU length, including FC. Respect capacity before any write.
typedef uint16_t (*Pdu)(void*, const uint8_t*, uint16_t, uint8_t*, uint16_t);

// Common RTU path. PDU callbacks consume a complete request; they never own UART state.
// A broadcast write is executed exactly once and its local acknowledgement is discarded.
// Set crcVerified only if the caller checked the CRC of this exact ADU.
inline Reply standard(uint8_t id, const uint8_t* q, uint16_t size, uint8_t* out, Pdu pdu, void* ctx,
                      size_t capacity = 256, bool crcVerified = false) {
    if (!id || id > 247 || !pdu || !q || size < 4 || size > 256 || (q[0] && q[0] != id) ||
        (!crcVerified && crc(q, size)))
        return {};
    if (!q[0]) {
        if (q[1] == 5 || q[1] == 6 || q[1] == 15 || q[1] == 16) {
            uint8_t ignore[5];
            pdu(ctx, q + 1, size - 3, ignore, sizeof(ignore));
        }
        return {};
    }
    if (!out || capacity < 5)
        return {};
    const uint16_t limit = capacity < 256 ? uint16_t(capacity - 3) : 253;
    const uint16_t count = pdu(ctx, q + 1, size - 3, out + 1, limit);
    if (count < 2 || count > limit)
        return {};
    out[0] = id;
    return {seal(out, count + 1), {}};
}

template<unsigned N, unsigned Width = 2>
class Device {
    static_assert(N > 0 && N <= 127 && Width >= 1 && Width <= 8, "invalid event storage");
    struct Slot {
        uint16_t addr;
        uint8_t type, len, priority;
        bool pending, sent;
        uint8_t value[Width], snapshot[Width];
    };
    Slot slots[N];
    uint8_t id, used, flag;
    uint32_t serial;
    bool scanned;
    Slot* find(uint8_t type, uint16_t addr) {
        for (unsigned i = 0; i < used; i++)
            if (slots[i].type == type && slots[i].addr == addr)
                return &slots[i];
        return 0;
    }
    bool configure(const uint8_t* q, uint16_t n, uint8_t* out, size_t capacity) {
        if (n < 9 || q[3] != n - 4)
            return false;
        unsigned required = 6;
        for (unsigned k = 4; k < n;) {
            if (k + 4 > n || !q[k + 3] || k + 4 + q[k + 3] > n)
                return false;
            required += (q[k + 3] + 7u) / 8;
            k += 4 + q[k + 3];
        }
        if (q[0] && required > capacity)
            return false;
        unsigned pos = 4;
        for (unsigned k = 4; k < n;) {
            uint32_t base = be(q + k + 1);
            unsigned count = q[k + 3];
            for (unsigned j = 0; j < count; j++) {
                if (q[0] && !(j % 8))
                    out[pos++] = 0;
                Slot* s = base + j <= 65535 ? find(q[k], uint16_t(base + j)) : 0;
                if (!s)
                    continue;
                uint8_t mode = q[k + 4 + j];
                if (mode <= 2)
                    s->priority = mode;
                if (!s->priority)
                    s->pending = s->sent = false;
                else if (q[0])
                    out[pos - 1] |= uint8_t(1u << (j % 8));
            }
            k += 4 + count;
        }
        if (q[0])
            out[3] = uint8_t(pos - 4);
        return true;
    }
    Reply events(const uint8_t* q, uint8_t* out, size_t capacity) {
        uint8_t priority = 0, total = 0;
        bool normal = false;
        bool retry = false;
        bool ack = q[5] == id && q[6] == flag;
        bool acknowledged = false;
        const auto end = slots + used;
        for (auto it = slots; it != end; ++it) {
            Slot& s = *it;
            if (ack && s.sent) {
                s.sent = false;
                acknowledged = true;
            }
            retry |= s.sent;
            total += s.sent + s.pending;
            if (s.sent || s.pending) {
                normal |= s.priority == 1;
                if (s.priority > priority)
                    priority = s.priority;
            }
        }
        if (acknowledged)
            flag ^= 1;
        if (id < q[3])
            return {};
        uint16_t marker = priority == 2 ? 8 : priority == 1 ? 9 : 15;
        Arbitration a = {uint32_t((marker << 8) | id), 12, false};
        if (!total) {
            out[2] = 0x12;
            return {seal(out, 3), a};
        }
        if (capacity < 8)
            return {};
        out[0] = id;
        out[2] = 0x11;
        out[3] = flag;
        unsigned pos = 6, limit = 6 + (q[4] > 248 ? 248 : q[4]);
        if (limit > capacity - 2)
            limit = unsigned(capacity - 2);
        uint8_t *record = out + pos;
        for (int p = priority; p >= (normal ? 1 : 2); p--)
            for (auto it = slots; it != end; ++it) {
                Slot& s = *it;
                if (s.priority != p || !(retry ? s.sent : s.pending))
                    continue;
                if (pos + 4 + s.len > limit) {
                    // A shortened retry must never let one ACK clear omitted entries.
                    if (retry)
                        return {};
                    continue;
                }
                *record++ = s.len;
                *record++ = s.type;
                *record++ = uint8_t(s.addr >> 8);
                *record++ = uint8_t(s.addr);
                const auto *src = retry ? s.snapshot : s.value;
                if constexpr (Width <= 2) {
                    if (s.len) // Boot notification has no payload.
                        *record++ = src[0];
                    if constexpr (Width == 2)
                        if (s.len == 2)
                            *record++ = src[1];
                } else {
                    memcpy(record, src, s.len);
                    record += s.len;
                }
                pos += 4 + s.len;
            }
        out[4] = total;
        out[5] = uint8_t(pos - 6);
        return {seal(out, pos), a};
    }

public:
    Device(uint8_t uid, uint32_t sn)
        : slots{}, id(uid), used(1), flag(1), serial(sn), scanned(false) {
        slots[0].type = 15;
        slots[0].priority = 1;
        slots[0].pending = true;
    }
    // Toggles once when an ACK retires a nonempty sent snapshot.
    uint8_t eventFlag() const noexcept { return flag; }
    bool setAddress(uint8_t address) {
        if (!address || address > 247)
            return false;
        id = address;
        scanned = false;
        return true;
    }
    bool bind(uint8_t type, uint16_t addr, uint8_t width) {
        if (used >= N || !width || width > Width || !type || type > 4 || find(type, addr))
            return false;
        Slot& s = slots[used++];
        s.type = type;
        s.addr = addr;
        s.len = width;
        return true;
    }
    bool changeAt(unsigned index, const uint8_t* value, unsigned length) {
        if (index >= unsigned(used - 1) || !value)
            return false;
        Slot& s = slots[1 + index];
        if (!s.priority || s.len != length)
            return false;
        memcpy(s.value, value, length);
        s.pending = true;
        return true;
    }
    bool changeAt(unsigned index, uint16_t value) {
        if (index >= unsigned(used - 1))
            return false;
        Slot& s = slots[1 + index]; // slot 0 is the boot notification
        if (!s.priority || s.len > 2)
            return false;
        s.value[0] = uint8_t(value);
        if (Width >= 2 && s.len == 2)
            s.value[1] = uint8_t(value >> 8);
        s.pending = true;
        return true;
    }
    // Separate RX and TX buffers. Single owner between handle() and sent().
    Reply handle(const uint8_t* q, uint16_t size, uint8_t* out, Pdu pdu, void* ctx,
                 size_t capacity = 256, bool crcVerified = false) {
        if (!q || size < 4 || size > 256 || !id || id > 247)
            return {};
        if (q[1] != 0x46 && q[1] != 0x60)
            return standard(id, q, size, out, pdu, ctx, capacity, crcVerified);
        if (size < 5 || (!crcVerified && crc(q, size)))
            return {};
        const uint16_t n = size - 2;
        if (q[1] == 0x46 && q[2] == 0x18 && !q[0]) {
            configure(q, n, nullptr, 0);
            return {};
        }
        if (!out || capacity < 5)
            return {};
        if (capacity > 256)
            capacity = 256;
        out[0] = q[0];
        out[1] = q[1];
        out[2] = q[2];
        if (q[1] == 0x46 && q[2] == 0x18 && q[0] == id) {
            if (!configure(q, n, out, capacity))
                return {};
            return {seal(out, 4 + out[3]), {}};
        }
        if (q[0] != 253)
            return {};
        if (q[1] == 0x46 && q[2] == 0x10 && n == 7)
            return events(q, out, capacity);
        if ((q[2] == 1 || q[2] == 2) && n == 3) {
            if (q[2] == 1)
                scanned = false;
            out[2] = scanned ? 4 : 3;
            if (!scanned) {
                if (capacity < 10)
                    return {};
                for (int i = 0; i < 4; i++)
                    out[3 + i] = uint8_t(serial >> (24 - 8 * i));
                out[7] = id;
            }
            return {seal(out, scanned ? 3 : 8),
                    {uint32_t(serial | (scanned ? 0xf0000000UL : 0UL)), 32, q[1] == 0x60}};
        }
        if (!pdu || q[2] != 8 || n < 8 || capacity < 11 ||
            ((uint32_t(be(q + 3)) << 16) | be(q + 5)) != serial)
            return {};
        memcpy(out + 3, q + 3, 4);
        out[2] = 9;
        const uint16_t limit = uint16_t(capacity - 9);
        const uint16_t count = pdu(ctx, q + 7, n - 7, out + 7, limit);
        if (count < 2 || count > limit)
            return {};
        return {seal(out, 7 + count), {}};
    }
    // Commit only the winning packet after TX completion.
    void sent(const uint8_t* out, uint16_t n) {
        if (!out || n < 5 || n > 256 || (out[1] != 0x46 && out[1] != 0x60) || crc(out, n))
            return;
        if (out[0] == 253 && out[2] == 3 && n == 10 && out[7] == id)
            scanned = true;
        if (n < 8 || out[0] != id || out[1] != 0x46 || out[2] != 0x11 || out[3] != flag ||
            out[5] != n - 8)
            return;
        // Validate the whole record list before committing any snapshot.
        for (unsigned k = 6; k < unsigned(n - 2); k += 4 + out[k]) {
            if (k + 4 > unsigned(n - 2))
                return;
            Slot* s = find(out[k + 1], be(out + k + 2));
            if (!s || s->len != out[k] || k + 4 + s->len > unsigned(n - 2))
                return;
        }
        for (unsigned k = 6; k < unsigned(n - 2); k += 4 + out[k]) {
            Slot& s = *find(out[k + 1], be(out + k + 2));
            if (s.sent)
                continue;
            memcpy(s.snapshot, out + k + 4, s.len);
            s.pending = memcmp(s.value, s.snapshot, s.len) != 0;
            s.sent = true;
        }
    }
};
} // namespace fast
} // namespace modbus
