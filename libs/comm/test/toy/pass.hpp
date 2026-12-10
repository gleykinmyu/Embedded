/**
 * @file comm/test/toy/pass.hpp
 * @brief Игрушечный сквозной слой адресации поверх транспорта (модель Base, R24).
 *
 * Заголовок 16 бит: key:4, dst:4, src:4, резерв:4. dst = 0xF — широковещательный.
 * Своей очереди нет: канал верхнего уходит в порт транспорта (R9).
 * Принятое раздаётся верхнему по ключу; кадр не мне отбрасывается.
 * Событие линка передаётся всем верхним (R15).
 */

#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "bitsery/custom/extensions.hpp"
#include "comm/comm.hpp"

namespace toy {

using addr_t = uint8_t;
inline constexpr addr_t kBroadcast = 0xF;

enum class PassKey : uint8_t {
    Msg = 1,
    Echo = 2,
};

struct PassMeta {
    addr_t peer = 0;
    bool broadcast = false;
};

struct PassHeader {
    PassKey key = PassKey::Msg;
    addr_t dst = 0;
    addr_t src = 0;

    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::putBits<4>(s, key);
        bitsery::custom::putBits<4>(s, dst);
        bitsery::custom::putBits<4>(s, src);
        bitsery::custom::reservedBits<4>(s);
    }
};

class IPassUpper : public comm::IUpper<PassMeta> {
public:
    virtual void onLink(comm::LinkEvent event) = 0;

protected:
    ~IPassUpper() = default;
};

template <typename Lower>
class Pass : private comm::ILinkUpper {
    static_assert(comm::IsService<Lower>::value, "Pass: lower is not a service");

public:
    using Meta = PassMeta;
    using Upper = IPassUpper;
    static constexpr std::size_t kHeaderBits = 16;
    static_assert(Lower::kPayloadBits > kHeaderBits, "Pass: lower frame too small");
    static constexpr std::size_t kPayloadBits = Lower::kPayloadBits - kHeaderBits;
    static constexpr uint8_t kKeys = 16;

    Pass(Lower& lower, addr_t addr) noexcept
        : _lower(lower, *this)
        , _addr(addr)
    {
        assert(addr < kBroadcast);
    }

    Pass(const Pass&) = delete;
    Pass& operator=(const Pass&) = delete;

    [[nodiscard]] addr_t address() const noexcept { return _addr; }

    template <PassKey Key>
    class Port {
        static constexpr uint8_t kIndex = static_cast<uint8_t>(Key);
        static_assert(kIndex < kKeys, "Pass::Port: key");

    public:
        Port(Pass& pass, IPassUpper& upper) noexcept
            : _pass(pass)
        {
            _pass.attach(kIndex, upper);
        }

        ~Port() { _pass.detach(kIndex); }

        Port(const Port&) = delete;
        Port& operator=(const Port&) = delete;

        void request(comm::TxChannel& ch) noexcept { _pass._lower.request(ch); }
        void cancel(comm::TxChannel& ch) noexcept { _pass._lower.cancel(ch); }

        /** Только внутри Write по выданному разрешению (R27). */
        template <typename Pdu>
        void send(comm::TxGrant& grant, const PassMeta& meta, const Pdu& pdu) noexcept
        {
            static_assert(comm::pduFitsKey<Pdu, Key>(), "Pass::Port: PDU belongs to another key");
            const PassHeader hdr{Key, meta.broadcast ? kBroadcast : meta.peer, _pass._addr};
            const comm::Frame frame{hdr, pdu};
            _pass._lower.send(grant, frame);
        }

        [[nodiscard]] bool isUp() const noexcept { return _pass._lower.isUp(); }
        [[nodiscard]] addr_t address() const noexcept { return _pass._addr; }

    private:
        Pass& _pass;
    };

private:
    void attach(uint8_t index, IPassUpper& upper) noexcept
    {
        assert(_uppers[index] == nullptr);
        _uppers[index] = &upper;
    }

    void detach(uint8_t index) noexcept { _uppers[index] = nullptr; }

    void onReceive(const comm::LinkMeta&, comm::Reader& reader, MISC::time_t now) override
    {
        PassHeader hdr{};
        reader.object(hdr);
        if (reader.adapter().error() != bitsery::ReaderError::NoError) {
            return;
        }
        if (hdr.dst != _addr && hdr.dst != kBroadcast) {
            return;
        }
        IPassUpper* upper = _uppers[static_cast<uint8_t>(hdr.key)];
        if (upper == nullptr) {
            return;
        }
        upper->onReceive(PassMeta{hdr.src, hdr.dst == kBroadcast}, reader, now);
    }

    void onLink(comm::LinkEvent event) override
    {
        for (IPassUpper* upper : _uppers) {
            if (upper != nullptr) {
                upper->onLink(event);
            }
        }
    }

    typename Lower::Port _lower;
    addr_t _addr;
    IPassUpper* _uppers[kKeys]{};
};

} // namespace toy
