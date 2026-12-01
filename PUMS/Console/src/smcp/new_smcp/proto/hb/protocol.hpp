/**
 * @file new_smcp/proto/hb/protocol.hpp
 * @brief HbProtocol — обмен HeartBeat и его соединения.
 *
 * Протокол владеет слотами Handler и одним ответом Busy.
 * Handler — контекст соединения, не служба. ServiceManager вызывает tick
 * только у протокола, и тот один раз обходит занятые слоты.
 *
 * connect возвращает невладеющий указатель. Он указывает на этот слот,
 * пока тот не отдан следующему соединению. Успех connect не значит,
 * что соединение уже Up: Master ждёт ConnectAck, затем приходит onConnected.
 * Slave вызывает onConnected, когда транспорт принял ConnectAck.
 * onDisconnected приходит при Busy, потере, закрытии и остановке,
 * если указатель уже был отдан наружу или onConnected уже случился.
 *
 * Busy не занимает слот соединения. Пока его задача занята, следующие
 * отказы не ставятся в очередь: остаётся один ответ.
 *
 * Входящий кадр сначала выбирает один Handler по peer. Ping и прочие
 * кадры сами контекст не создают.
 */

#pragma once

#include <cassert>
#include <cstddef>
#include <type_traits>

#include "bitsery/custom/serializer.hpp"
#include "comm/iservice.hpp"
#include "comm/protocol.hpp"
#include "mem/slot.hpp"
#include "smcp/new_smcp/proto/hb/handler.hpp"

namespace smcp::proto::hb {

template <typename T>
struct IsPdu : std::false_type {};

template <>
struct IsPdu<ConnectPdu> : std::true_type {};
template <>
struct IsPdu<ConnectAckPdu> : std::true_type {};
template <>
struct IsPdu<BusyPdu> : std::true_type {};
template <>
struct IsPdu<PingPdu> : std::true_type {};
template <>
struct IsPdu<PongPdu> : std::true_type {};
template <>
struct IsPdu<DisconnectPdu> : std::true_type {};
template <>
struct IsPdu<DisconnectAckPdu> : std::true_type {};

template <typename Lower, typename Upper, std::size_t Capacity>
class HbProtocol : public comm::Protocol<Lower, Upper>, public comm::IService {
    using Link = comm::Protocol<Lower, Upper>;
    using Self = HbProtocol;
    static_assert(Capacity > 0u && Capacity <= 255u, "HbProtocol capacity");

public:
    using Handler = hb::Handler<Self>;

    HbProtocol(comm::ServiceManager& manager, Lower& lower, Upper& upper) noexcept
        : Link(lower, upper)
        , comm::IService(&manager)
        , _slots{*this}
        , _busy(*this)
    {}

    ~HbProtocol() override { assert(!_busy.job.isBusy()); }

    const char* name() const noexcept override { return "heartbeat"; }

    [[nodiscard]] std::size_t capacity() const noexcept { return Capacity; }

    [[nodiscard]] std::size_t available() const noexcept
    {
        std::size_t free = 0;
        _slots.forEach([&](const Handler& slot, uint8_t) {
            if (slot.isAvailable()) {
                ++free;
            }
        });
        return free;
    }

    /**
     * Начать соединение со стороны Master.
     * nullptr — нет слота, параметры отвергнуты или Connect не поставлен.
     */
    Handler* connect(base::addr_t peer, uint16_t conn, uint8_t periodMs, MISC::time_t now) noexcept
    {
        if (!this->isRunning() || periodMs == 0u || !selfAddress().isUnicast() || !peer.isUnicast()
            || peer == selfAddress() || find(peer) != nullptr) {
            return nullptr;
        }
        Handler* slot = freeSlot();
        if (slot == nullptr || !slot->open(peer, conn, periodMs, now)) {
            return nullptr;
        }
        return slot;
    }

    [[nodiscard]] Handler* find(base::addr_t peer) noexcept { return findSlot<Handler>(peer); }
    [[nodiscard]] const Handler* find(base::addr_t peer) const noexcept { return findSlot<const Handler>(peer); }

    void tick(MISC::time_t now) noexcept override
    {
        _slots.forEach([&](Handler& slot, uint8_t) { slot.tick(now); });
    }

    void stop() noexcept override
    {
        comm::IService::stop();
        _slots.forEach([&](Handler& slot, uint8_t) { slot.release(); });
        if (_busy.job.status() == comm::Job::Status::Queued) {
            (void)this->cancelTx(_busy.job);
        }
    }

    template <typename Pdu>
    bool send(comm::TxJob& job, const Pdu& pdu, base::addr_t peer)
    {
        static_assert(IsPdu<Pdu>::value, "HbProtocol accepts only HeartBeat PDUs");
        if (!peer.isUnicast()) {
            return false;
        }
        return this->lower().send(job, pdu, base::Params{peer, base::Priority::Max});
    }

    void onReceive(const base::Header& header, bitsery::custom::Reader& reader, MISC::time_t now)
    {
        if (!header.route.isUnicast()) {
            return;
        }
        hb::Header op{};
        reader.object(op);
        if (reader.adapter().error() != bitsery::ReaderError::NoError) {
            return;
        }
        switch (op.op) {
        case Op::Connect:
            readConnect(header, reader, now);
            break;
        case Op::Ping:
        case Op::Pong:
            readPing(header, op, reader, now);
            break;
        case Op::ConnectAck:
        case Op::Busy:
        case Op::Disconnect:
        case Op::DisconnectAck:
            readConn(header, op, reader, now);
            break;
        default:
            break;
        }
    }

private:
    friend class hb::Handler<Self>;

    struct Busy : comm::ITxJobOwner {
        Self& host;
        comm::TxJob job;
        base::addr_t peer{};
        Conn conn{};

        explicit Busy(Self& owner) noexcept
            : host(owner)
            , job(*this)
        {}

        void onTxReady(comm::TxJob& tx) noexcept override
        {
            BusyPdu pdu{};
            pdu.body = conn;
            (void)host.send(tx, pdu, peer);
        }

        void onTxDone(comm::TxJob&) noexcept override {}
    };

    void connected(Handler& handler) { this->upper().onConnected(handler); }

    void disconnected(Handler& handler, Stop why) { this->upper().onDisconnected(handler, why); }

    [[nodiscard]] base::addr_t selfAddress() noexcept { return this->lower().address(); }

    template <typename Slot>
    [[nodiscard]] Slot* findSlot(base::addr_t peer) const noexcept
    {
        Slot* found = nullptr;
        _slots.forEach([&](const Handler& slot, uint8_t) {
            if (found == nullptr && !slot.isAvailable() && slot.peer() == peer) {
                found = const_cast<Slot*>(static_cast<const Slot*>(&slot));
            }
        });
        return found;
    }

    [[nodiscard]] Handler* freeSlot() noexcept
    {
        Handler* found = nullptr;
        _slots.forEach([&](Handler& slot, uint8_t) {
            if (found == nullptr && slot.isAvailable()) {
                found = &slot;
            }
        });
        return found;
    }

    void readConnect(const base::Header& header, bitsery::custom::Reader& reader, MISC::time_t now)
    {
        Connect body{};
        reader.object(body);
        if (reader.adapter().error() != bitsery::ReaderError::NoError) {
            return;
        }
        if (!this->isRunning() || header.route.dst != selfAddress() || body.periodMs == 0u) {
            return;
        }
        if (Handler* live = find(header.route.src)) {
            if (!live->onConnect(body) && live->role() == Role::Slave && live->phase() == Phase::Up) {
                sendBusy(header.route.src, body.conn);
            }
            return;
        }
        if (Handler* slot = freeSlot()) {
            if (!slot->startSlave(header.route.src, body, now)) {
                sendBusy(header.route.src, body.conn);
            }
            return;
        }
        sendBusy(header.route.src, body.conn);
    }

    void readConn(const base::Header& header, const hb::Header& op, bitsery::custom::Reader& reader, MISC::time_t now)
    {
        Conn body{};
        reader.object(body);
        if (reader.adapter().error() != bitsery::ReaderError::NoError || header.route.dst != selfAddress()) {
            return;
        }
        Handler* live = find(header.route.src);
        if (live == nullptr) {
            return;
        }
        switch (op.op) {
        case Op::ConnectAck:
            (void)live->onConnectAck(body, now);
            break;
        case Op::Busy:
            (void)live->onBusy(body);
            break;
        case Op::Disconnect:
            (void)live->onDisconnect(body);
            break;
        case Op::DisconnectAck:
            (void)live->onDisconnectAck(body);
            break;
        default:
            break;
        }
    }

    void readPing(const base::Header& header, const hb::Header& op, bitsery::custom::Reader& reader, MISC::time_t now)
    {
        Ping body{};
        reader.object(body);
        if (reader.adapter().error() != bitsery::ReaderError::NoError || !this->isRunning()
            || header.route.dst != selfAddress()) {
            return;
        }
        Handler* live = find(header.route.src);
        if (live == nullptr) {
            return;
        }
        if (op.op == Op::Ping) {
            (void)live->onPing(body, now);
            return;
        }
        (void)live->onPong(body, now);
    }

    void sendBusy(base::addr_t peer, const Conn& conn) noexcept
    {
        if (!this->isRunning() || _busy.job.isBusy() || !selfAddress().isUnicast() || !peer.isUnicast()) {
            return;
        }
        _busy.peer = peer;
        _busy.conn = conn;
        (void)this->requestTx(_busy.job);
    }

    static constexpr uint8_t kSlots = static_cast<uint8_t>(Capacity);

    mem::Store<Handler, uint8_t, kSlots> _slots;
    Busy _busy;
};

} // namespace smcp::proto::hb
