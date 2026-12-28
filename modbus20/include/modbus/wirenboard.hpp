#pragma once
#include <modbus/slave.hpp>
#include <array>
#include <string_view>
#include <cstdio>
#ifdef __AVR__
#include <avr/pgmspace.h>
#define MODBUS_WB_FLASH(literal) modbus::WbText::flash(PSTR(literal), sizeof(literal) - 1)
#else
#define MODBUS_WB_FLASH(literal) modbus::WbText(literal)
#endif

namespace modbus {
struct WbVersion {
    uint8_t major{}, minor{}, patch{};
    int8_t suffix{}; // negative rc, zero release, positive wb
    constexpr uint32_t packed() const {
        return uint32_t(major) << 24 | uint32_t(minor) << 16 | uint32_t(patch) << 8 |
               uint8_t(suffix < 0 ? -1 - int(suffix) : int(suffix) + 128);
    }
};
// Non-owning. Keep the text alive for the lifetime of the registered bank.
class WbText {
    const char* data_ = nullptr;
    size_t size_ = 0;
#ifdef __AVR__
    bool flash_ = false;
#endif
public:
    constexpr WbText() = default;
    constexpr WbText(std::string_view s) : data_(s.data()), size_(s.size()) {}
    template<size_t N>
    constexpr WbText(const char (&s)[N]) : data_(s) {
        while (size_ < N && s[size_] != '\0')
            ++size_;
    }
#ifdef __AVR__
    static WbText flash(const char* p, size_t n) {
        WbText text;
        text.data_ = p;
        text.size_ = n;
        text.flash_ = true;
        return text;
    }
#endif
    uint8_t at(size_t i) const {
        if (i >= size_)
            return 0;
#ifdef __AVR__
        if (flash_)
            return pgm_read_byte(data_ + i);
#endif
        return uint8_t(data_[i]);
    }
    bool fits(size_t limit, bool optional = false) const {
        if (size_ > limit || (!optional && !size_))
            return false;
        for (size_t i = 0; i < size_; ++i)
            if (at(i) < 32 || at(i) > 126)
                return false;
        return true;
    }
};
struct WbIdentity {
    WbText model;
    WbText signature;
    uint32_t serial;
    WbVersion firmware;
    WbText build{};
    uint64_t serialExtension{};
};

// Fixed, disjoint WB service ranges. Register the complete set in one transaction.
// One bus owner. The memory visible to FC03 always reflects applied settings.
class WirenBoardBank {
public:
    static constexpr size_t kAreaCount = 7, kEventCount = 0;
    static constexpr uint16_t baudRegister = 110, addressRegister = 128, uptimeRegister = 104;
    static constexpr std::array<uint16_t, 8> rates{12, 24, 48, 96, 192, 384, 576, 1152};
    struct Settings {
        uint16_t baud = 1152, parity = 0, stops = 2, address = 17;
        bool valid() const {
            for (auto code : rates)
                if (code == baud)
                    return parity <= 2 && (stops == 1 || stops == 2) && address >= 1 &&
                           address <= 247;
            return false;
        }
        serial::Config config() const {
            return {.baud = uint32_t(baud) * 100u,
                    .parity = parity == 1   ? serial::Parity::Odd
                              : parity == 2 ? serial::Parity::Even
                                            : serial::Parity::None,
                    .stopBits = stops == 1 ? serial::StopBits::One : serial::StopBits::Two};
        }
        uint8_t bits() const { return uint8_t(9 + stops + (parity != 0)); }
        bool operator==(const Settings&) const = default;
    };

private:
    uint16_t line[3]{}, address{}, uptime[2]{}, numbers[6]{}, numeric[8]{};
    WbText model, build, signature;
    char firmware[17]{};
    Settings pending{};
    bool ready = false, attached = false, changed = false;
    // WB String uses the low byte of each register, unlike application String8.
    template<unsigned Base>
    static Result readIdentity(void* ctx, uint16_t off, uint16_t n, uint16_t* dst) {
        auto& self = *static_cast<WirenBoardBank*>(ctx);
        for (unsigned j = 0; j < n; ++j) {
            unsigned i = off + j;
            if constexpr (Base == 200)
                dst[j] = i < 20 ? self.model.at(i) : self.build.at(i - 20);
            else if constexpr (Base == 250)
                dst[j] = i < 16 ? uint8_t(self.firmware[i]) : self.numbers[i - 16];
            else
                dst[j] = self.signature.at(i);
        }
        return Result::Ok;
    }
    void commit(Settings s) {
        line[0] = s.baud;
        line[1] = s.parity;
        line[2] = s.stops;
        address = s.address;
        changed = false;
    }
    Result stage(Settings s) {
        if (changed)
            return Result::DeviceFailure;
        if (!s.valid())
            return Result::IllegalValue;
        pending = s;
        changed = !(s == settings());
        return Result::Ok;
    }
    static Result configure(void* p, uint16_t offset, uint16_t count, const uint16_t* data) {
        auto& self = *static_cast<WirenBoardBank*>(p);
        auto s = self.settings();
        for (unsigned i = 0; i < count; ++i) {
            switch (offset + i) {
            case 0:
                s.baud = data[i];
                break;
            case 1:
                s.parity = data[i];
                break;
            case 2:
                s.stops = data[i];
                break;
            default:
                return Result::IllegalAddress;
            }
        }
        return self.stage(s);
    }
    static Result changeId(void* p, uint16_t, uint16_t, const uint16_t* data) {
        auto& self = *static_cast<WirenBoardBank*>(p);
        auto s = self.settings();
        s.address = data[0];
        return self.stage(s);
    }

public:
    WirenBoardBank() = default;
    WirenBoardBank(const WirenBoardBank&) = delete;
    WirenBoardBank& operator=(const WirenBoardBank&) = delete;
    Settings settings() const { return {line[0], line[1], line[2], address}; }
    uint32_t serialNumber() const { return uint32_t(numbers[4]) << 16 | numbers[5]; }
    void setUptime(uint32_t seconds) {
        uptime[0] = uint16_t(seconds >> 16);
        uptime[1] = uint16_t(seconds);
    }
    bool init(WbIdentity id, Settings s) {
        if (attached || !s.valid() || !id.model.fits(20) || !id.signature.fits(12) ||
            !id.build.fits(25, true))
            return false;
        auto v = id.firmware;
        char text[17]{};
        int n = std::snprintf(text, sizeof text, "%u.%u.%u", unsigned(v.major), unsigned(v.minor),
                              unsigned(v.patch));
        if (n < 0 || size_t(n) >= sizeof text)
            return false;
        if (v.suffix) {
            const size_t remaining = sizeof text - size_t(n);
            const int written =
                std::snprintf(text + n, remaining, "%s%d", v.suffix < 0 ? "-rc" : "+wb",
                              v.suffix < 0 ? -int(v.suffix) : int(v.suffix));
            if (written < 0 || size_t(written) >= remaining)
                return false;
        }
        model = id.model;
        build = id.build;
        signature = id.signature;
        std::memcpy(firmware, text, sizeof text);
        for (unsigned i = 0; i < 4; ++i)
            numbers[i] = uint16_t(id.serialExtension >> (48 - 16 * i));
        numbers[4] = uint16_t(id.serial >> 16);
        numbers[5] = uint16_t(id.serial);
        numeric[0] = v.major;
        numeric[1] = v.minor;
        numeric[2] = v.patch;
        numeric[3] = uint16_t(v.suffix);
        numeric[4] = numeric[7] = uint16_t(v.packed());
        numeric[5] = numeric[6] = uint16_t(v.packed() >> 16);
        commit(s);
        ready = true;
        return true;
    }
    bool register_mb(RegisterAccess& regs, Addresses a) {
        if (!ready || attached || a.holding != Addresses::none || a.input != Addresses::none ||
            a.coils != Addresses::none || a.discrete != Addresses::none)
            return false;
        AreaSpec specs[] = {
            {AreaType::Holding, baudRegister, 3, line, nullptr, this, configure},
            {AreaType::Holding, addressRegister, 1, &address, nullptr, this, changeId},
            {AreaType::Input, uptimeRegister, 2, uptime},
            {AreaType::Input, 200, 45, nullptr, nullptr, this, nullptr, readIdentity<200>},
            {AreaType::Input, 250, 22, nullptr, nullptr, this, nullptr, readIdentity<250>},
            {AreaType::Input, 290, 12, nullptr, nullptr, this, nullptr, readIdentity<290>},
            {AreaType::Input, 320, 8, numeric}};
        static_assert(std::size(specs) == kAreaCount);
        attached = regs.add_areas(specs, kAreaCount);
        return attached;
    }
    bool awaitingApply() const { return changed; }
    // Call from the owning task after sync and DE release. Retry WouldBlock
    // before dispatching any other ADU. Serial and ID writes are disjoint.
    template<class SlaveType, class Port>
    io::Status finish(SlaveType& slave, serial::IPort& uart, FastModbus<Port>& fastBus,
                      io::Status status) {
        using S = io::Status;
        if (!changed)
            return status;
        if (slave.busy() || status == S::WouldBlock)
            return S::WouldBlock;
        if (status == S::Ok) {
            if (!uart.txIdle())
                return S::WouldBlock;
            if (pending.address != address) {
                if (!slave.setAddress(uint8_t(pending.address)))
                    status = S::InvalidArgument;
            } else {
                status = fastBus.reconfigure(uart, pending.config(), pending.bits());
            }
        }
        if (status == S::Ok)
            commit(pending);
        else if (status != S::WouldBlock)
            changed = false;
        return status;
    }
};
} // namespace modbus
