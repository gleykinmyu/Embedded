#pragma once
#include <modbus/slave.hpp>
#include <array>
#include <string_view>
#include <cstdio>

namespace modbus {
struct WbVersion {
    uint8_t major{}, minor{}, patch{};
    int8_t suffix{}; // negative rc, zero release, positive wb
    constexpr uint32_t packed() const {
        return uint32_t(major) << 24 | uint32_t(minor) << 16 | uint32_t(patch) << 8 |
               uint8_t(suffix < 0 ? -1 - int(suffix) : int(suffix) + 128);
    }
};
struct WbIdentity {
    std::string_view model;
    std::string_view signature;
    uint32_t serial;
    WbVersion firmware;
    std::string_view build{};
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
    uint16_t line[3]{}, address{}, uptime[2]{}, model[45]{}, firmware[22]{}, signature[12]{},
        numeric[8]{};
    Settings pending{};
    bool ready = false, attached = false, changed = false;
    static void pack(uint16_t* dst, size_t words, std::string_view s) {
        for (size_t i = 0; i < words; ++i) {
            auto ch = [&](size_t j) { return j < s.size() ? uint8_t(s[j]) : uint8_t(0); };
            dst[i] = uint16_t(ch(2 * i)) << 8 | ch(2 * i + 1);
        }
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
    uint32_t serialNumber() const { return uint32_t(firmware[20]) << 16 | firmware[21]; }
    void setUptime(uint32_t seconds) {
        uptime[0] = uint16_t(seconds >> 16);
        uptime[1] = uint16_t(seconds);
    }
    bool init(WbIdentity id, Settings s) {
        if (attached || !s.valid() || id.model.empty() || id.model.size() > 40 ||
            id.signature.empty() || id.signature.size() > 24 || id.build.size() > 50)
            return false;
        pack(model, 20, id.model);
        pack(model + 20, 25, id.build);
        pack(signature, 12, id.signature);
        auto v = id.firmware;
        char text[32];
        int n = std::snprintf(text, sizeof text, "%u.%u.%u", unsigned(v.major), unsigned(v.minor),
                              unsigned(v.patch));
        if (n < 0 || size_t(n) >= sizeof text)
            return false;
        if (v.suffix)
            std::snprintf(text + n, sizeof text - size_t(n), "%s%d", v.suffix < 0 ? "-rc" : "+wb",
                          v.suffix < 0 ? -int(v.suffix) : int(v.suffix));
        pack(firmware, 16, text);
        for (unsigned i = 0; i < 4; ++i)
            firmware[16 + i] = uint16_t(id.serialExtension >> (48 - 16 * i));
        firmware[20] = uint16_t(id.serial >> 16);
        firmware[21] = uint16_t(id.serial);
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
            {AreaType::Input, 200, 45, model},
            {AreaType::Input, 250, 22, firmware},
            {AreaType::Input, 290, 12, signature},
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
