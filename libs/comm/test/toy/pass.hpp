/**
 * @file comm/test/toy/pass.hpp
 * @brief Игрушечный сквозной слой адресации поверх транспорта (модель Base, R24).
 *
 * Заголовок 16 бит: key:4, dst:4, src:4, резерв:4. dst = 0xF — широковещательный.
 * Своей очереди нет: канал верхнего уходит планировщику транспорта (R9).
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

template <typename Lower>
class Pass : private comm::Proto<Lower> {
    static_assert(comm::IsService<Lower>::value, "Pass: lower is not a service");

public:
    using Meta = PassMeta;
    using Upper = comm::IProto<Pass>;
    using ProtoId = PassKey;
    using Event = comm::LinkEvent;
    using comm::Proto<Lower>::scheduler;
    static constexpr std::size_t kHeaderBits = 16;
    static_assert(Lower::kPayloadBits > kHeaderBits, "Pass: lower frame too small");
    static constexpr std::size_t kPayloadBits = Lower::kPayloadBits - kHeaderBits;
    static constexpr uint8_t kKeys = 16;

    Pass(Lower& lower, addr_t addr) noexcept
        : comm::Proto<Lower>(lower)
        , _addr(addr)
    {
        assert(addr < kBroadcast);
    }

    Pass(const Pass&) = delete;
    Pass& operator=(const Pass&) = delete;

    [[nodiscard]] addr_t address() const noexcept { return _addr; }

    bool isUp() const noexcept { return this->_lower.isUp(); }

private:
    template<class Service, typename Service::ProtoId> friend class comm::Proto;
    template<ProtoId Key, class Pdu>
    bool transmitPdu(comm::TxToken token, const Meta& meta, const Pdu& pdu) noexcept
    {
        static_assert(static_cast<uint8_t>(Key) < kKeys);
        const PassHeader hdr{Key, meta.broadcast ? kBroadcast : meta.peer, _addr};
        return this->forward(token, {}, comm::Frame{hdr, pdu});
    }

    void attach(ProtoId id, Upper& upper) noexcept
    {
        const auto index = static_cast<uint8_t>(id);
        assert(index < kKeys);
        assert(_uppers[index] == nullptr);
        _uppers[index] = &upper;
    }

    void detach(ProtoId id) noexcept { _uppers[static_cast<uint8_t>(id)] = nullptr; }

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
        Upper* upper = _uppers[static_cast<uint8_t>(hdr.key)];
        if (upper == nullptr) {
            return;
        }
        upper->onReceive(PassMeta{hdr.src, hdr.dst == kBroadcast}, reader, now);
    }

    void onEvent(comm::LinkEvent event) override
    {
        for (Upper* upper : _uppers) {
            if (upper != nullptr) {
                upper->onEvent(event);
            }
        }
    }

    addr_t _addr;
    Upper* _uppers[kKeys]{};
};

} // namespace toy
