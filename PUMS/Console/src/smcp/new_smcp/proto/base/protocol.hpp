/**
 * @file new_smcp/proto/base/protocol.hpp
 * @brief BaseProtocol — сквозной сервис датаграмм SMCP: адрес, Base Header, выбор по Proto.
 *
 * Сервис: Meta = base::Meta, Upper = base::IUpper, kPayloadBits = 74 (R14).
 * Верхний подключается портом Port<Proto> (R24). Своей очереди нет: канал
 * верхнего уходит в порт транспорта (R9), приоритет Base Header — приоритет канала (R11).
 *
 * Недопустимая передача — свой адрес не unicast, передача запрещена, peer не unicast
 * и не Broadcast, peer равен своему адресу — до транспорта не доходит: по R27 это
 * «нечего отправлять», канал возвращается в Idle без Done. Состояние могло смениться
 * между request и Write, поэтому это не нарушение контракта.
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
class BaseProtocol : private comm::ILinkUpper {
    static_assert(comm::IsService<Lower>::value, "BaseProtocol: lower is not a service");
    static_assert(std::is_same_v<typename Lower::Upper, comm::ILinkUpper>, "BaseProtocol: lower is not a transport");
    static_assert(Lower::kPayloadBits >= CanLimits::kFrameBits, "BaseProtocol: SMCP frame needs a CAN-sized frame");

public:
    using Meta = base::Meta;
    using Upper = base::IUpper;
    static constexpr std::size_t kPayloadBits = base::kPayloadBits;
    static constexpr uint8_t kKeys = base::Header::kProtoMax + 1u;

    explicit BaseProtocol(Lower& lower) noexcept
        : _lower(lower, *this)
    {}

    ~BaseProtocol()
    {
        for (const base::IUpper* upper : _uppers) {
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

    template <base::Proto Key>
    class Port {
        static constexpr uint8_t kIndex = static_cast<uint8_t>(Key);
        static_assert(kIndex <= base::Header::kProtoMax, "BaseProtocol::Port: proto");

    public:
        Port(BaseProtocol& base, base::IUpper& upper) noexcept
            : _base(base)
        {
            _base.attach(kIndex, upper);
        }

        ~Port() { _base.detach(kIndex); }

        Port(const Port&) = delete;
        Port& operator=(const Port&) = delete;

        void request(comm::TxChannel& ch) noexcept { _base._lower.request(ch); }
        void cancel(comm::TxChannel& ch) noexcept { _base._lower.cancel(ch); }

        /** Только внутри Write по выданному разрешению (R27). Недопустимый peer — кадр не уходит. */
        template <typename Pdu>
        void send(comm::TxGrant& grant, const base::Meta& meta, const Pdu& pdu) noexcept
        {
            static_assert(comm::pduFitsKey<Pdu, Key>(), "BaseProtocol::Port: PDU belongs to another proto");
            if (!_base.admits(meta.peer)) {
                return;
            }
            base::Header hdr{};
            hdr.prio = static_cast<base::Priority>(static_cast<uint8_t>(grant.priority()));
            hdr.route.dst = meta.peer;
            hdr.route.src = _base._address;
            hdr.proto = Key;
            const comm::Frame frame{hdr, pdu};
            _base._lower.send(grant, frame);
        }

        [[nodiscard]] base::addr_t address() const noexcept { return _base._address; }

        /** Текущий признак готовности; событие о его смене придёт из tick. */
        [[nodiscard]] bool isReady() const noexcept { return _base.isReady(); }

    private:
        BaseProtocol& _base;
    };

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
    [[nodiscard]] bool isReady() const noexcept { return _linkUp && _address.isUnicast() && _txEnabled; }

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

    void attach(uint8_t index, base::IUpper& upper) noexcept
    {
        assert(_uppers[index] == nullptr);
        _uppers[index] = &upper;
    }

    void detach(uint8_t index) noexcept { _uppers[index] = nullptr; }

    void report(base::Event event)
    {
        for (base::IUpper* upper : _uppers) {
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
        base::IUpper* upper = _uppers[static_cast<uint8_t>(hdr.proto)];
        if (upper == nullptr) {
            return;
        }
        const base::addr_t dst = hdr.route.dst;
        const bool broadcast = dst.isBroadcast();
        const bool forMe = broadcast || (_address.isUnicast() && dst == _address);
        upper->onReceive(base::Meta{hdr.route.src, broadcast, forMe}, reader, now);
    }

    /** Приходит изнутри tick транспорта; верхним сообщает только tick Base. */
    void onLink(comm::LinkEvent event) override { _linkUp = event == comm::LinkEvent::Up; }

    typename Lower::Port _lower;
    base::IUpper* _uppers[kKeys]{};
    base::addr_t _address = base::addr_t::kNone;
    bool _txEnabled = true;
    bool _linkUp = false;
    bool _reportedReady = false;
    base::addr_t _reportedAddress = base::addr_t::kNone;
};

} // namespace smcp::proto
