#pragma once
#include <modbus/fast/device.hpp>
#include <nanomodbus.h>

namespace modbus {

// nanoMODBUS remains the RTU parser and server. This adapter presents the
// selected PDU as a virtual RTU frame without a second 256-byte staging area.
// The source and destination are borrowed only during synchronous process().
class NanoCore {
    nmbs_t server{};
    const uint8_t* request = nullptr;
    uint8_t* response = nullptr;
    uint16_t size = 0, pos = 0, checksum = 0, written = 0, capacity = 0;
    uint8_t id;
    bool ready = false;

    static int32_t read(uint8_t* dst, uint16_t n, int32_t, void* ctx) {
        auto& b = *static_cast<NanoCore*>(ctx);
        uint16_t copied = 0;
        if (n && !b.pos) {
            dst[copied++] = b.id;
            ++b.pos;
        }
        if (copied < n && b.pos <= b.size) {
            auto count = uint16_t(b.size + 1 - b.pos);
            if (count > n - copied)
                count = n - copied;
            memcpy(dst + copied, b.request + (b.pos - 1), count);
            b.pos += count;
            copied += count;
        }
        while (copied < n && b.pos < b.size + 3) {
            dst[copied++] = uint8_t(b.checksum >> (b.pos == b.size + 1 ? 0 : 8));
            ++b.pos;
        }
        return copied;
    }
    static int32_t write(const uint8_t* src, uint16_t n, int32_t, void* ctx) {
        auto& b = *static_cast<NanoCore*>(ctx);
        if (b.written || b.pos != b.size + 3 || n < 5 || n - 3 > b.capacity || src[0] != b.id ||
            (src[1] & 127) != b.request[0] || fast::crc(src, n))
            return -1;
        b.written = n - 3;
        memcpy(b.response, src + 1, b.written);
        return n;
    }

public:
    uint32_t calls = 0, failures = 0;
    NanoCore(const NanoCore&) = delete;
    NanoCore& operator=(const NanoCore&) = delete;
    NanoCore(uint8_t uid, nmbs_callbacks callbacks) : id(uid) {
        if (!id || id > 247)
            return;
        nmbs_platform_conf p;
        nmbs_platform_conf_create(&p);
        p.transport = NMBS_TRANSPORT_RTU;
        p.read = read;
        p.write = write;
        p.arg = this;
        p.flush = [](nmbs_t*, void* ctx) {
            auto& b = *static_cast<NanoCore*>(ctx);
            b.pos = b.size + 3;
        };
        ready = nmbs_server_create(&server, id, &p, &callbacks) == NMBS_ERROR_NONE;
    }
    bool ok() const { return ready; }
    static uint16_t dispatch(void* ctx, const uint8_t* q, uint16_t n, uint8_t* out, uint16_t cap) {
        return ctx ? static_cast<NanoCore*>(ctx)->process(q, n, out, cap) : 0;
    }
    uint16_t process(const uint8_t* q, uint16_t n, uint8_t* out, uint16_t cap) {
        if (!ready || !q || !out || !n || n > 253 || cap < 2)
            return 0;
        const uint8_t fc = q[0];
        auto exception = [&](uint8_t code) -> uint16_t {
            out[0] = fc | 128;
            out[1] = code;
            return 2;
        };
        // Check the entire frame before giving a handler permission to write.
        // A valid inner CRC followed by trailing bytes must not commit a prefix.
        if (fc >= 1 && fc <= 6) {
            if (n != 5)
                return exception(3);
            if (fc <= 4) {
                uint32_t qty = fast::be(q + 3);
                if (2 + (fc <= 2 ? (qty + 7) / 8 : qty * 2) > cap)
                    return exception(3);
            } else if (cap < 5)
                return exception(3);
        } else if (fc == 15 || fc == 16) {
            if (n < 6 || n != 6u + q[5] || cap < 5 || q[5] > 246)
                return exception(3);
        } else
            return exception(1);
        pos = written = 0;
        request = q;
        response = out;
        size = n;
        capacity = cap;
        checksum = fast::crc(q, n, fast::crc(&id, 1));
        ++calls;
        const auto err = nmbs_server_poll(&server);
        request = nullptr;
        response = nullptr;
        if (err != NMBS_ERROR_NONE || pos != size + 3 || !written) {
            ++failures;
            return 0;
        }
        return written;
    }
};
} // namespace modbus
