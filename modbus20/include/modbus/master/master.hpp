#pragma once
#include <nanomodbus.h>
#ifdef NMBS_CLIENT_DISABLED
#error "Enable MODBUS20_MASTER for the complete nanoMODBUS client/server build"
#endif
#include "fast.hpp"
#include <timing/timeout.hpp>
#include <stdint.h>
#include <string.h>

namespace modbus::master {
enum class Step : uint8_t { Pending, Ready, Error };
enum class Result : uint8_t {
    Idle,
    Pending,
    Ok,
    Exception,
    InvalidFrame,
    NoResponse,
    Transport,
    Cancelled,
    SentUnconfirmed
};
enum class Phase : uint8_t { Idle, Quiet, Send, Release, Receive, Fault };

// Link owns partial transfers, physical TX completion, direction and framing.
// After Fault the owner must recover the link and drain late bytes before rearm().
template<class Link, uint16_t Words = 16>
class Master {
    static_assert(Words >= 1 && Words <= 125, "FC03/04 limit");
    Link& link;
    nmbs_t nano{};
    uint8_t tx[9 + 2 * (Words < 123 ? Words : 123)]{};
    uint8_t rx[5 + 2 * Words < 8 ? 8 : 5 + 2 * Words]{};
    uint16_t data[Words]{};
    uint16_t txSize = 0, rxSize = 0, cursor = 0, base = 0, count = 0;
    uint8_t function = 0, address = 0;
    bool wrapped = false, replay = false, wrote = false, triedRead = false, initialized = false,
         started = false;
    Phase phase = Phase::Idle;
    Result outcome = Result::Idle;
    nmbs_error detail = NMBS_ERROR_NONE;
    timing::TimeoutUs deadline, quiet;
    uint32_t responseUs = 0, baud = 0, gapFloor = 0, margin = 0;
    uint8_t symbolBits = 11;
    uint32_t wireTime(uint16_t bytes) const {
        return (uint32_t(bytes) * symbolBits * 1000000UL + baud - 1) / baud;
    }
    void extendBudget(uint16_t reply, uint32_t arbitration = 0) {
        const auto receive = wireTime(reply) + arbitration + gapFloor;
        const auto send = wireTime(txSize);
        const uint32_t floor = (receive > send ? receive : send) + margin;
        if (responseUs < floor)
            responseUs = floor;
    }

    static int32_t write(const uint8_t* src, uint16_t n, int32_t, void* arg) {
        auto& m = *static_cast<Master*>(arg);
        if (m.wrote || !n || n > sizeof(m.tx))
            return -1;
        m.wrote = true;
        if (m.replay) {
            // No UART access here. Verify identical arguments on the second pass.
            if (m.txSize != n || memcmp(src, m.tx, n))
                return -1;
        } else {
            memcpy(m.tx, src, n);
            m.txSize = n;
        }
        return n;
    }
    static int32_t read(uint8_t* dst, uint16_t n, int32_t, void* arg) {
        auto& m = *static_cast<Master*>(arg);
        if (!m.wrote)
            return -1;
        m.triedRead = true;
        if (!m.replay)
            return 0; // local short read, no blocking
        if (n > m.rxSize - m.cursor)
            return -1;
        memcpy(dst, m.rx + m.cursor, n);
        m.cursor += n;
        return n;
    }
    nmbs_error run(bool second) {
        replay = second;
        cursor = 0;
        wrote = triedRead = false;
        nmbs_set_destination_rtu_address(&nano, address);
        auto* bits = reinterpret_cast<uint8_t*>(data);
        if (function == 1)
            return nmbs_read_coils(&nano, base, count, bits);
        if (function == 2)
            return nmbs_read_discrete_inputs(&nano, base, count, bits);
        if (function == 5)
            return nmbs_write_single_coil(&nano, base, data[0] != 0);
        if (function == 6)
            return nmbs_write_single_register(&nano, base, data[0]);
        if (function == 15)
            return nmbs_write_multiple_coils(&nano, base, count, bits);
        if (function == 16)
            return nmbs_write_multiple_registers(&nano, base, count, data);
        if (function == 4)
            return nmbs_read_input_registers(&nano, base, count, data);
        return nmbs_read_holding_registers(&nano, base, count, data);
    }
    bool start(uint32_t now, uint32_t timeoutUs, uint32_t gapUs) {
        wrapped = false;
        started = false;
        rxSize = 0;
        detail = NMBS_ERROR_NONE;
        responseUs = timeoutUs;
        if (baud) {
            if (function == 0x46 || function == 0x60) {
                if (tx[2] == 0x18)
                    extendBudget(6 + (tx[7] + 7u) / 8);
                else {
                    const bool events = tx[2] == 0x10;
                    const modbus::fast::Arbitration plan{0, uint8_t(events ? 12 : 32), function == 0x60};
                    extendBudget(events ? sizeof(rx) : 10,
                                 plan.deadline(baud, plan.bits, symbolBits, 1) + wireTime(2));
                }
            } else if (function <= 4)
                extendBudget(5 + (function <= 2 ? (count + 7u) / 8 : 2u * count));
            else
                extendBudget(8);
        }
        quiet.start(now, gapUs < gapFloor ? gapFloor : gapUs);
        phase = Phase::Quiet;
        outcome = Result::Pending;
        return true;
    }
    bool startFast(uint32_t now, uint16_t size) {
        function = tx[1];
        address = tx[0];
        txSize = fast::seal(tx, size);
        return start(now, 100000, 1750);
    }
    Result finish(Result r, bool fault = false) {
        phase = fault ? Phase::Fault : Phase::Idle;
        return outcome = r;
    }

public:
    explicit Master(Link& l) : link(l) {
        nmbs_platform_conf cfg;
        nmbs_platform_conf_create(&cfg);
        cfg.transport = NMBS_TRANSPORT_RTU;
        cfg.arg = this;
        cfg.read = read;
        cfg.write = write;
        cfg.flush = [](nmbs_t*, void*) {}; // never discard a buffered reply
        initialized = nmbs_client_create(&nano, &cfg) == NMBS_ERROR_NONE;
    }
    // Opt-in timing floor for complete-frame links. Explicit timeouts
    // remain minimums. Include the link's end-of-frame detection delay.
    bool configureLine(uint32_t rate, uint8_t bits, uint32_t marginUs = 10000) {
        if (phase != Phase::Idle || rate < 1200 || rate > 1000000 ||
            bits < 10 || bits > 12 || marginUs > 10000000UL)
            return false;
        baud = rate;
        symbolBits = bits;
        margin = marginUs;
        gapFloor = (3500000UL * bits + rate - 1) / rate;
        if (rate > 19200 && gapFloor < 1750)
            gapFloor = 1750;
        return true;
    }
    Master(const Master&) = delete;
    Master& operator=(const Master&) = delete;
    bool busy() const { return phase != Phase::Idle && phase != Phase::Fault; }
    bool needsRecovery() const { return phase == Phase::Fault; }
    void rearm() {
        if (needsRecovery())
            phase = Phase::Idle;
    }
    Result result() const { return outcome; }
    nmbs_error protocolStatus() const { return detail; }
    bool uncertainWrite() const {
        return (function == 5 || function == 6 || function == 15 || function == 16 ||
                (function == 0x46 && tx[2] == 0x18)) &&
               started && outcome != Result::Ok && outcome != Result::Exception;
    }
    // Valid until the next accepted request. No publication on CRC/length failure.
    const uint16_t* values() const {
        return outcome == Result::Ok && (function == 3 || function == 4) ? data : nullptr;
    }
    bool matches(uint8_t id, uint8_t fc, uint16_t reg, uint16_t n) const {
        return !wrapped && outcome == Result::Ok && address == id && function == fc &&
               base == reg && count == n;
    }
    bool bit(uint16_t index, bool& value) const {
        if (outcome != Result::Ok || (function != 1 && function != 2) || index >= count)
            return false;
        value = (reinterpret_cast<const uint8_t*>(data)[index / 8] >> (index % 8)) & 1;
        return true;
    }
    bool discover(uint32_t now, bool first, bool legacy = false) {
        if (phase != Phase::Idle || sizeof(rx) < 10)
            return false;
        tx[0] = 253;
        tx[1] = legacy ? 0x60 : 0x46;
        tx[2] = first ? 1 : 2;
        return startFast(now, 3);
    }
    bool scanReply() const {
        return outcome == Result::Ok && (function == 0x46 || function == 0x60) &&
               (tx[2] == 1 || tx[2] == 2);
    }
    bool discovered(uint32_t& serial, uint8_t& id) const {
        if (outcome != Result::Ok || (function != 0x46 && function != 0x60) || rx[2] != 3)
            return false;
        serial = (uint32_t(fast::be(rx + 3)) << 16) | fast::be(rx + 5);
        id = rx[7];
        return true;
    }
    // Address 1 exists only inside the local nanoMODBUS replay.
    bool readSerial(uint32_t now, uint32_t serial, uint8_t fc, uint16_t reg, uint16_t n) {
        if ((fc != 3 && fc != 4) || sizeof(tx) < 14 || 11UL + 2UL * n > sizeof(rx) ||
            !submit(now, 1, fc, reg, n))
            return false;
        memmove(tx + 7, tx + 1, txSize - 3);
        tx[0] = 253;
        tx[1] = 0x46;
        tx[2] = 8;
        for (unsigned i = 0; i < 4; i++)
            tx[3 + i] = uint8_t(serial >> (24 - 8 * i));
        txSize = fast::seal(tx, txSize + 4);
        wrapped = true;
        if (baud)
            extendBudget(13 + 2u * n);
        return true;
    }
    bool subscribe(uint32_t now, uint8_t id, uint8_t type, uint16_t reg, uint8_t n,
                   uint8_t priority) {
        if (phase != Phase::Idle || !id || id > 247 || (type != 1 && type != 2 && type != 4) ||
            priority > 2 || !n || uint32_t(reg) + n > 65536UL || n + 10u > sizeof(tx) ||
            6 + (n + 7u) / 8 > sizeof(rx))
            return false;
        tx[0] = id;
        tx[1] = 0x46;
        tx[2] = 0x18;
        tx[3] = 4 + n;
        tx[4] = type;
        tx[5] = reg >> 8;
        tx[6] = uint8_t(reg);
        tx[7] = n;
        memset(tx + 8, priority, n);
        return startFast(now, 8 + n);
    }
    bool subscribed(uint8_t index) const {
        return outcome == Result::Ok && function == 0x46 && tx[2] == 0x18 && index < tx[7] &&
               ((rx[4 + index / 8] >> (index % 8)) & 1);
    }
    bool pollEvents(uint32_t now, Ack ack = {}, uint8_t first = 1) {
        if (phase != Phase::Idle || sizeof(rx) < 14 || !first || first > 247 || ack.id > 247 ||
            ack.flag > 1 || (!ack.id && ack.flag))
            return false;
        tx[0] = 253;
        tx[1] = 0x46;
        tx[2] = 0x10;
        tx[3] = first;
        tx[4] = uint8_t(sizeof(rx) - 8);
        tx[5] = ack.id;
        tx[6] = ack.flag;
        return startFast(now, 7);
    }
    const uint8_t* events() const {
        return outcome == Result::Ok && function == 0x46 && tx[2] == 0x10 ? rx : nullptr;
    }
    bool submit(uint32_t now, uint8_t id, uint8_t fc, uint16_t reg, uint16_t n,
                const uint16_t* src = nullptr, uint32_t timeoutUs = 100000, uint32_t gapUs = 1750) {
        return submitImpl(now, id, fc, reg, n, src, nullptr, timeoutUs, gapUs);
    }
    bool writeCoils(uint32_t now, uint8_t id, uint16_t reg, uint16_t n, const uint8_t* packed,
                    uint16_t bytes, uint32_t timeoutUs = 100000, uint32_t gapUs = 1750) {
        if (!packed || bytes < (uint32_t(n) + 7) / 8)
            return false;
        return submitImpl(now, id, 15, reg, n, nullptr, packed, timeoutUs, gapUs);
    }

private:
    static uint16_t unwrap(uint8_t* p, uint16_t n) {
        p[0] = 1;
        memmove(p + 1, p + 7, n - 9);
        return fast::seal(p, n - 8);
    }
    bool submitImpl(uint32_t now, uint8_t id, uint8_t fc, uint16_t reg, uint16_t n,
                    const uint16_t* src, const uint8_t* packed, uint32_t timeoutUs,
                    uint32_t gapUs) {
        if (!initialized || phase != Phase::Idle || id > 247 || (!id && fc <= 4) || !n ||
            uint32_t(reg) + n > 65536UL || !((fc >= 1 && fc <= 6) || fc == 15 || fc == 16) ||
            ((fc <= 2 || fc == 15) ? n > 16u * Words : n > Words) ||
            ((fc == 5 || fc == 6) && (n != 1 || !src)) || (fc == 5 && src[0] > 1) ||
            (fc == 15 && (!packed || n > 1968)) || (fc == 16 && (!src || n > 123)) || !timeoutUs ||
            timeoutUs > timing::TimeoutUs::kMaxDuration || gapUs > timing::TimeoutUs::kMaxDuration)
            return false;
        function = fc;
        address = id;
        base = reg;
        count = n;
        if (fc == 16 || fc == 6 || fc == 5)
            memmove(data, src, n * sizeof(uint16_t));
        if (fc == 15) {
            auto* b = reinterpret_cast<uint8_t*>(data);
            memmove(b, packed, (n + 7u) / 8);
            if (n % 8)
                b[n / 8] &= uint8_t((1u << (n % 8)) - 1);
        }
        started = false;
        txSize = rxSize = 0;
        detail = run(false);
        if (!wrote || !txSize ||
            (id ? (!triedRead || detail != NMBS_ERROR_TIMEOUT)
                : (triedRead || detail != NMBS_ERROR_NONE))) {
            finish(Result::InvalidFrame);
            return false;
        }
        return start(now, timeoutUs, gapUs);
    }

public:
    Result cancel() { return busy() ? finish(Result::Cancelled, started) : outcome; }
    // One transport operation per call. now and deadlines use wrapping microseconds.
    Result poll(uint32_t now) {
        if (!busy())
            return outcome;
        if (phase == Phase::Quiet) {
            if (quiet.timedOut(now)) {
                deadline.start(now, responseUs);
                phase = Phase::Send;
            }
            return outcome;
        }
        if (deadline.timedOut(now))
            return finish(phase == Phase::Receive ? Result::NoResponse : Result::Transport, true);
        if (phase == Phase::Send) {
            started = true;
            auto s = link.transmit(tx, txSize);
            if (s == Step::Error)
                return finish(Result::Transport, true);
            if (s == Step::Ready)
                phase = Phase::Release;
            return outcome;
        }
        if (phase == Phase::Release) {
            auto s = link.release();
            if (s == Step::Error)
                return finish(Result::Transport, true);
            if (s == Step::Ready) {
                if (!address)
                    return finish(Result::SentUnconfirmed);
                deadline.start(now, responseUs);
                phase = Phase::Receive;
            }
            return outcome;
        }
        auto s = link.receive(rx, sizeof(rx), rxSize);
        if (s == Step::Pending)
            return outcome;
        if (s == Step::Error)
            return finish(Result::Transport, true);
        if (rxSize < 5 || rxSize > sizeof(rx))
            return finish(Result::InvalidFrame, true);
        if (wrapped) {
            if (rxSize < 11 || rx[0] != 253 || rx[1] != 0x46 || rx[2] != 9 ||
                memcmp(tx + 3, rx + 3, 4) || fast::crc(rx, rxSize))
                return finish(Result::InvalidFrame, true);
            txSize = unwrap(tx, txSize);
            rxSize = unwrap(rx, rxSize);
        }
        if (function == 0x46 || function == 0x60) {
            if (function == 0x46 && tx[2] == 0x18 && rxSize == 5 && rx[0] == address &&
                rx[1] == 0xc6 && rx[2] > 0 && rx[2] <= 4 && !fast::crc(rx, rxSize)) {
                detail = static_cast<nmbs_error>(rx[2]);
                return finish(Result::Exception);
            }
            if (!fast::valid(tx, rx, rxSize))
                return finish(Result::InvalidFrame, true);
            return finish(Result::Ok);
        }
        // nanoMODBUS accepts any response bit count up to its global maximum.
        // Check against this request before decoding into the smaller buffer.
        if ((function == 1 || function == 2) && rx[1] == function &&
            (rx[2] != (count + 7u) / 8 || rxSize != 5u + rx[2]))
            return finish(Result::InvalidFrame, true);
        detail = run(true);
        if (!wrote || !triedRead || cursor != rxSize)
            return finish(Result::InvalidFrame, true);
        if (nmbs_error_is_exception(detail))
            return finish(Result::Exception);
        if (detail != NMBS_ERROR_NONE)
            return finish(Result::InvalidFrame, true);
        return finish(Result::Ok);
    }
};
} // namespace modbus::master
