/**
 * @file new_smcp/proto/hb/protocol.hpp
 * @brief HbProtocol — протокол-лист HeartBeat над Base: пул соединений и ответы без контекста.
 *
 * Зависит от контракта Base, не от BaseProtocol (R5): порт
 * Base::Port<base::Proto::HeartBeat> — член протокола (R24), base::Meta, base::IUpper.
 * Службой не является: узел вызывает tick после tick Base (R28) и stop при разборке.
 *
 * Соединения — контексты Connection в пуле Capacity, адресуются по peer; на пару
 * адресов не больше одного. Указатели наружу не отдаются (R22). conn выдаёт протокол.
 *
 * connect и close ничего не возвращают (R2). Listener вызывается только из tick
 * протокола: onConnected после перехода в Up, onDisconnected после завершения.
 * Исключение — onAccept: он решает судьбу входящего Connect и вызывается из приёма
 * (внутри tick транспорта). Каждый начатый connect и каждый принятый входящий Connect
 * получают ровно один onDisconnected; onConnected между ними — если соединение
 * дошло до Up и оставалось в нём до tick протокола.
 *
 * Повторный connect к peer, у которого уже есть живое соединение (в любой фазе и роли),
 * ничего не меняет: ни conn, ни период, ни срок. Итог придёт один — у этого соединения.
 *
 * Встречный connect: если обе стороны начали соединение друг с другом, Master
 * остаётся у меньшего адреса. Сторона с большим адресом, получив Connect, пока
 * свой без ответа, становится Slave с conn собеседника; onAccept не вызывается —
 * соединение уже начато локально. Listener получает onConnected с ролью Slave.
 *
 * Отказ connect без слота ждёт tick в очереди глубины Refusals. Её переполнение
 * между двумя tick — ошибка вызывающего: assert, в Release итог теряется.
 *
 * Busy и DisconnectAck пишет один канал протокола из очереди kReplies: ответ не
 * занимает слот, а соединение, ответившее DisconnectAck, сразу свободно. Переполнение —
 * ответ теряется: собеседник завершит соединение по сроку (Lost или Closed).
 *
 * Down от Base завершает все соединения без Disconnect (LinkDown) и снимает ответы.
 * stop делает то же с причиной Stopped; входящие кадры после stop не читаются,
 * connect отвергается до start. Кадр, уже отданный драйверу, доотправляется.
 * Каналы живут в слотах постоянно; разборка узла начинается с закрытия транспорта (R28).
 */

#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>

#include "comm/tx_channel.hpp"
#include "mem/slot.hpp"
#include "ms_timer.hpp"
#include "smcp/new_smcp/proto/base/service.hpp"
#include "smcp/new_smcp/proto/hb/connection.hpp"
#include "smcp/new_smcp/proto/hb/pdu.hpp"

namespace smcp::proto::hb {

class IHbListener {
public:
    virtual void onConnected(base::addr_t peer, Role role) = 0;
    virtual void onDisconnected(base::addr_t peer, Reason why) = 0;

    /** Входящий Connect при свободном слоте. false — ответ Busy. Вызывается из приёма. */
    virtual bool onAccept(base::addr_t peer) = 0;

protected:
    ~IHbListener() = default;
};

template <typename Base, std::size_t Capacity, std::size_t Refusals = 4>
class HbProtocol : private base::IUpper {
    static_assert(Capacity > 0u && Capacity <= 255u, "HbProtocol: capacity");
    static_assert(Refusals > 0u && Refusals <= 255u, "HbProtocol: refusals");
    static_assert(Base::kPayloadBits >= kConnectBodyBits, "HbProtocol: Base frame too small");

    using Port = typename Base::template Port<base::Proto::HeartBeat>;
    using Slot = Connection<Port>;
    using Phase = typename Slot::Phase;

public:
    static constexpr uint8_t kRefusals = static_cast<uint8_t>(Refusals);
    static constexpr uint8_t kReplies = 4;

    HbProtocol(Base& base, IHbListener& listener) noexcept
        : _port(base, *this)
        , _listener(listener)
        , _slots(_port)
    {
        _replyCh.bind<HbProtocol, &HbProtocol::writeReply>(*this, comm::Priority::Max);
    }

    HbProtocol(const HbProtocol&) = delete;
    HbProtocol& operator=(const HbProtocol&) = delete;

    /** Начать соединение ролью Master. Итог — Listener из tick. */
    void connect(base::addr_t peer, uint8_t periodMs = kDefaultPeriodMs) noexcept
    {
        if (findLive(peer) != nullptr) {
            return;
        }
        if (_stopped) {
            refuse(peer, Reason::Stopped);
        } else if (periodMs == 0u || !peer.isUnicast() || peer == _port.address()) {
            refuse(peer, Reason::Invalid);
        } else if (!_port.isReady()) {
            refuse(peer, Reason::LinkDown);
        } else if (Slot* slot = freeSlot()) {
            slot->open(Role::Master, peer, nextConn(), periodMs);
        } else {
            refuse(peer, Reason::NoSlot);
        }
    }

    /** Закрыть соединение с peer: Disconnect, затем DisconnectAck или срок. Нет соединения — ничего. */
    void close(base::addr_t peer) noexcept
    {
        if (Slot* slot = findLive(peer)) {
            slot->close();
        }
    }

    /** Таймеры соединений и доставка итогов. После tick Base (R28). */
    void tick(MISC::time_t now)
    {
        deliverRefusals();
        _slots.forEach([&](Slot& slot, uint8_t) {
            slot.tick(now);
            if (slot.takeUp()) {
                _listener.onConnected(slot.peer(), slot.role());
            }
            if (slot.phase() == Phase::Ended) {
                const base::addr_t peer = slot.peer();
                const Reason why = slot.why();
                slot.release();
                _listener.onDisconnected(peer, why);
            }
        });
    }

    /** Завершить соединения без Disconnect. onDisconnected(Stopped) — из ближайшего tick. */
    void stop() noexcept
    {
        _stopped = true;
        endAll(Reason::Stopped);
    }

    void start() noexcept { _stopped = false; }

    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return Capacity; }

    /** Свободные слоты. Завершённое соединение занимает слот до своего onDisconnected. */
    [[nodiscard]] std::size_t available() const noexcept
    {
        std::size_t free = 0;
        _slots.forEach([&](const Slot& slot, uint8_t) {
            if (slot.isFree()) {
                ++free;
            }
        });
        return free;
    }

    /** Есть живое соединение с peer (Connecting, Up или Closing). */
    [[nodiscard]] bool hasConnection(base::addr_t peer) const noexcept { return findLive(peer) != nullptr; }

    /** Автомат соединения в Up; onConnected мог ещё не прийти. */
    [[nodiscard]] bool isUp(base::addr_t peer) const noexcept
    {
        const Slot* slot = findLive(peer);
        return slot != nullptr && slot->phase() == Phase::Up;
    }

private:
    struct Refusal {
        base::addr_t peer{};
        Reason why = Reason::Closed;
    };

    struct Reply {
        Op op = Op::Busy;
        base::addr_t peer{};
        uint16_t conn = 0;
    };

    [[nodiscard]] Slot* findLive(base::addr_t peer) noexcept
    {
        return const_cast<Slot*>(static_cast<const HbProtocol*>(this)->findLive(peer));
    }

    [[nodiscard]] const Slot* findLive(base::addr_t peer) const noexcept
    {
        const Slot* found = nullptr;
        _slots.forEach([&](const Slot& slot, uint8_t) {
            if (slot.isLive() && slot.peer() == peer) {
                found = &slot;
                return true;
            }
            return false;
        });
        return found;
    }

    [[nodiscard]] Slot* freeSlot() noexcept
    {
        Slot* found = nullptr;
        _slots.forEach([&](Slot& slot, uint8_t) {
            if (slot.isFree()) {
                found = &slot;
                return true;
            }
            return false;
        });
        return found;
    }

    [[nodiscard]] uint16_t nextConn() noexcept { return _nextConn++; }

    void refuse(base::addr_t peer, Reason why) noexcept
    {
        assert(_refusalCount < kRefusals);
        if (_refusalCount == kRefusals) {
            return;
        }
        _refusals[_refusalCount++] = Refusal{peer, why};
    }

    /** Отказы, поставленные из callback-ов, ждут следующего tick. */
    void deliverRefusals()
    {
        Refusal batch[kRefusals];
        const uint8_t count = _refusalCount;
        for (uint8_t i = 0; i < count; ++i) {
            batch[i] = _refusals[i];
        }
        _refusalCount = 0;
        for (uint8_t i = 0; i < count; ++i) {
            _listener.onDisconnected(batch[i].peer, batch[i].why);
        }
    }

    void endAll(Reason why) noexcept
    {
        _slots.forEach([&](Slot& slot, uint8_t) { slot.end(why); });
        _replyCount = 0;
        _port.cancel(_replyCh);
    }

    void reply(Op op, base::addr_t peer, uint16_t conn) noexcept
    {
        if (_replyCount == kReplies) {
            return;
        }
        _replies[_replyCount++] = Reply{op, peer, conn};
        _port.request(_replyCh);
    }

    void writeReply(comm::TxGrant& grant) noexcept
    {
        if (_replyCount == 0u) {
            return;
        }
        const Reply head = _replies[0];
        for (uint8_t i = 1; i < _replyCount; ++i) {
            _replies[i - 1u] = _replies[i];
        }
        --_replyCount;
        if (_replyCount != 0u) {
            _port.request(_replyCh);
        }
        Conn body{};
        body.conn = head.conn;
        const base::Meta meta{head.peer};
        if (head.op == Op::Busy) {
            BusyPdu pdu{};
            pdu.body = body;
            _port.send(grant, meta, pdu);
        } else {
            DisconnectAckPdu pdu{};
            pdu.body = body;
            _port.send(grant, meta, pdu);
        }
    }

    void onEvent(base::Event event) override
    {
        if (event == base::Event::Down) {
            endAll(Reason::LinkDown);
        }
    }

    void onReceive(const base::Meta& meta, comm::Reader& reader, MISC::time_t now) override
    {
        if (_stopped || !meta.forMe || meta.broadcast || !meta.peer.isUnicast()) {
            return;
        }
        Header hdr{};
        reader.object(hdr);
        if (reader.adapter().error() != bitsery::ReaderError::NoError) {
            return;
        }
        switch (hdr.op) {
        case Op::Connect: {
            Connect body{};
            reader.object(body);
            if (reader.adapter().error() == bitsery::ReaderError::NoError) {
                readConnect(meta.peer, body);
            }
            break;
        }
        case Op::Ping:
        case Op::Pong: {
            Ping body{};
            reader.object(body);
            Slot* slot = findLive(meta.peer);
            if (reader.adapter().error() != bitsery::ReaderError::NoError || slot == nullptr) {
                break;
            }
            if (hdr.op == Op::Ping) {
                slot->onPing(body, now);
            } else {
                slot->onPong(body, now);
            }
            break;
        }
        case Op::ConnectAck:
        case Op::Busy:
        case Op::Disconnect:
        case Op::DisconnectAck: {
            Conn body{};
            reader.object(body);
            if (reader.adapter().error() == bitsery::ReaderError::NoError) {
                readConn(meta.peer, hdr.op, body.conn, now);
            }
            break;
        }
        default:
            break;
        }
    }

    void readConnect(base::addr_t peer, const Connect& body)
    {
        if (body.periodMs == 0u || !_port.isReady()) {
            return;
        }
        if (Slot* live = findLive(peer)) {
            if (live->role() == Role::Master) {
                if (live->phase() == Phase::Connecting && peer < _port.address()) {
                    live->yield(body.conn.conn, body.periodMs);
                }
                return;
            }
            if (live->conn() == body.conn.conn) {
                live->onConnect();
            } else if (live->phase() == Phase::Up) {
                reply(Op::Busy, peer, body.conn.conn);
            }
            return;
        }
        if (freeSlot() == nullptr || !_listener.onAccept(peer)) {
            reply(Op::Busy, peer, body.conn.conn);
            return;
        }
        if (_stopped || findLive(peer) != nullptr) {
            return;
        }
        if (Slot* slot = freeSlot()) {
            slot->open(Role::Slave, peer, body.conn.conn, body.periodMs);
        } else {
            reply(Op::Busy, peer, body.conn.conn);
        }
    }

    void readConn(base::addr_t peer, Op op, uint16_t conn, MISC::time_t now)
    {
        Slot* slot = findLive(peer);
        if (slot == nullptr) {
            return;
        }
        switch (op) {
        case Op::ConnectAck:
            slot->onConnectAck(conn, now);
            break;
        case Op::Busy:
            slot->onBusy(conn);
            break;
        case Op::Disconnect:
            if (slot->onDisconnect(conn)) {
                reply(Op::DisconnectAck, peer, conn);
            }
            break;
        case Op::DisconnectAck:
            slot->onDisconnectAck(conn);
            break;
        default:
            break;
        }
    }

    Port _port;
    IHbListener& _listener;
    mem::Store<Slot, uint8_t, static_cast<uint8_t>(Capacity)> _slots;
    comm::TxChannel _replyCh;
    Refusal _refusals[kRefusals]{};
    Reply _replies[kReplies]{};
    uint8_t _refusalCount = 0;
    uint8_t _replyCount = 0;
    uint16_t _nextConn = 1;
    bool _stopped = false;
};

} // namespace smcp::proto::hb
