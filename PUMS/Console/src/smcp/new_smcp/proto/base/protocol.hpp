/**
 * @file new_smcp/proto/base/protocol.hpp
 * @brief BaseProtocol — сквозной сервис датаграмм SMCP: адрес, Base Header, выбор по Proto.
 *
 * Приём: Base Header, затем верхний по Proto с тем же Reader. Фильтра по адресу нет:
 * будущий пассивный контроль конфликта адреса (NCP) видит и чужие кадры.
 *
 * Готовность — линк поднят (по onLink транспорта), адрес unicast и передача разрешена.
 * Смену признака tick сообщает всем верхним (R15, R25); команды Control событий
 * не вызывают. Смена unicast-адреса при готовности — Down, затем Up: Up всегда
 * значит «готов с текущим адресом». Верхний, подключённый позже, читает isReady().
 *
 * Управление (адрес, запрет передачи) — отдельный тип Control (R17); сборщик узла
 * отдаёт его владельцу адреса. Порядок tick узла: транспорт, Base, протоколы (R28).
 */

#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "comm/contract.hpp"
#include "smcp/new_smcp/proto/ncp/header.hpp"
#include "comm/frame.hpp"
#include "comm/transport.hpp"
#include "comm/tx_channel.hpp"
#include "ms_timer.hpp"
#include "smcp/new_smcp/proto/base/header.hpp"
#include "smcp/new_smcp/proto/base/service.hpp"
#include "smcp/new_smcp/proto/can.hpp"

namespace smcp::proto {

static_assert(static_cast<uint8_t>(comm::Priority::Max)  == static_cast<uint8_t>(base::Priority::Max));
static_assert(static_cast<uint8_t>(comm::Priority::High) == static_cast<uint8_t>(base::Priority::High));
static_assert(static_cast<uint8_t>(comm::Priority::Mid)  == static_cast<uint8_t>(base::Priority::Mid));
static_assert(static_cast<uint8_t>(comm::Priority::Low)  == static_cast<uint8_t>(base::Priority::Low));

template <typename Lower>
class BaseProtocol : private comm::Proto<Lower> {
    static_assert(comm::IsService<Lower>::value, "BaseProtocol: lower is not a service");
    static_assert(Lower::kPayloadBits >= CanLimits::kFrameBits, "BaseProtocol: SMCP frame needs a CAN-sized frame");

public:
    using Meta = base::Meta;
    using Upper = comm::IProto<BaseProtocol>;
    using ProtoId = base::Proto;
    using Event = base::Event;
    using comm::Proto<Lower>::scheduler;
    static constexpr std::size_t kPayloadBits = base::kPayloadBits;
    static constexpr uint8_t kKeys = base::Header::kProtoMax + 1u;

    explicit BaseProtocol(Lower& lower) noexcept
        : comm::Proto<Lower>(lower)
    {}

    ~BaseProtocol()
    {
        for (const Upper* upper : _uppers) {
            assert(upper == nullptr);
            (void)upper;
        }
    }

    BaseProtocol(const BaseProtocol&) = delete;
    BaseProtocol& operator=(const BaseProtocol&) = delete;

    /** Сообщить смену готовности. После tick транспорта, до tick протоколов (R28). */
    void tick(MISC::time_t)
    {
        const bool ready = isReady();
        const bool moved = ready && _reportedReady && _address != _reportedAddress;
        if (ready == _reportedReady && !moved) {
            return;
        }
        if (_reportedReady) {
            report(base::Event::Down);
        }
        _reportedReady = ready;
        _reportedAddress = _address;
        if (ready) {
            report(base::Event::Up);
        }
    }

    base::addr_t address() const noexcept { return _address; }
    bool linkUp() const noexcept { return _linkUp; }
    bool isReady() const noexcept { return _linkUp && _address.isUnicast() && _txEnabled; }

private:
    template<class Service, typename Service::ProtoId> friend class comm::Proto;
    template<ProtoId Key, class Pdu>
    bool transmitPdu(comm::TxToken token, const Meta& meta, const Pdu& pdu) noexcept
    {
        static_assert(static_cast<uint8_t>(Key) < kKeys);

        base::Header hdr{};
        hdr.prio = static_cast<base::Priority>(scheduler().priority());
        hdr.route.dst = meta.peer;
        hdr.route.src = _address;
        hdr.proto = Key;
        if constexpr (Key == ProtoId::Ncp) {
            static_assert(std::is_same_v<Pdu, ncp::Header>);
            if (!_linkUp || !_address.isUnicast()) return false;
            if (pdu.op == ncp::Op::Probe && !_txEnabled) {
                hdr.route = {_address, base::addr_t::kNone};
            } else if (pdu.op == ncp::Op::Occupied && _txEnabled) {
                hdr.route.dst = base::addr_t::kBroadcast;
            } else return false;
        } else if (!admits(meta.peer)) return false;
        return this->forward(token, {}, comm::Frame{hdr, pdu});
    }

public:
    /** Часть управления (R17). Команды меняют состояние; события — из следующего tick. */
    class Control {
    public:
        explicit Control(BaseProtocol& base) noexcept
            : _base(base)
        {}

        Control(const Control&) = delete;
        Control& operator=(const Control&) = delete;

        /** None или unicast; иначе false и адрес не меняется. */
        bool setAddress(base::addr_t address) noexcept
        {
            if (address != base::addr_t::kNone && !address.isUnicast()) {
                return false;
            }
            _base._address = address;
            return true;
        }

        void enableTx() noexcept { _base._txEnabled = true; }
        void disableTx() noexcept { _base._txEnabled = false; }

    private:
        BaseProtocol& _base;
    };

private:

    [[nodiscard]] bool admits(base::addr_t peer) const noexcept
    {
        if (!_address.isUnicast() || !_txEnabled) {
            return false;
        }
        if (peer.isBroadcast()) {
            return true;
        }
        return peer.isUnicast() && peer != _address;
    }

    void attach(ProtoId id, Upper& upper) noexcept
    {
        const auto index = static_cast<uint8_t>(id);
        assert(index < kKeys);
        assert(_uppers[index] == nullptr);
        _uppers[index] = &upper;
    }

    void detach(ProtoId id) noexcept { _uppers[static_cast<uint8_t>(id)] = nullptr; }

    void report(base::Event event)
    {
        for (Upper* upper : _uppers) {
            if (upper != nullptr) {
                upper->onEvent(event);
            }
        }
    }

    void onReceive(const comm::LinkMeta&, comm::Reader& reader, MISC::time_t now) override
    {
        base::Header hdr{};
        reader.object(hdr);
        if (reader.adapter().error() != bitsery::ReaderError::NoError) {
            return;
        }
        auto* ncp = _uppers[static_cast<uint8_t>(ProtoId::Ncp)];
        if (ncp && _address.isUnicast() && hdr.route.src == _address) {
            ncp->onEvent(Event::OwnSource);
            return;
        }
        if (ncp && hdr.proto != ProtoId::Ncp && !isReady()) return;
        Upper* upper = _uppers[static_cast<uint8_t>(hdr.proto)];
        if (upper == nullptr) {
            return;
        }
        const base::addr_t dst = hdr.route.dst;
        const bool broadcast = dst.isBroadcast();
        const bool forMe = broadcast || (_address.isUnicast() && dst == _address);
        upper->onReceive(base::Meta{hdr.route.src, broadcast, forMe}, reader, now);
    }

    /** Приходит изнутри tick транспорта; верхним сообщает только tick Base. */
    void onEvent(comm::LinkEvent event) override { _linkUp = event == comm::LinkEvent::Up; }

    Upper* _uppers[kKeys]{};
    base::addr_t _address = base::addr_t::kNone;
    bool _txEnabled = true;
    bool _linkUp = false;
    bool _reportedReady = false;
    base::addr_t _reportedAddress = base::addr_t::kNone;
};

} // namespace smcp::proto
