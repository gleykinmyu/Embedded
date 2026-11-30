/**
 * @file new_smcp/proto/hb/service.hpp
 * @brief HbService — выбор соединения HeartBeat по адресу собеседника.
 *
 * Два именованных Handler. Кадр уходит в тот, чей peer совпал с route.src.
 * Connect неизвестного собеседника занимает свободный Handler либо получает Busy.
 * Состояние соединения в службе не копируется.
 * Позже выбор контекста может перейти в ConnectionService.
 */

#pragma once

#include "comm/tx_job.hpp"
#include "smcp/new_smcp/proto/hb/handler.hpp"

namespace smcp::proto::hb {

template <typename Lower>
class HbService : public comm::ITxJobOwner {
    using Proto = HbProtocol<Lower, HbService>;
    using Link = Handler<Proto>;

public:
    static constexpr uint8_t kCapacity = 2;

    HbService(Proto& proto, const base::addr_t& self) noexcept
        : _proto(proto)
        , _self(self)
        , _a(proto, self)
        , _b(proto, self)
        , _busy(*this)
    {}

    ~HbService() { assert(!_busy.isBusy()); }

    [[nodiscard]] Link& a() noexcept { return _a; }
    [[nodiscard]] Link& b() noexcept { return _b; }

    /** Master. Слот выбирается по свободному Handler, повтор того же peer отклоняется. */
    bool open(base::addr_t peer, uint16_t conn, uint8_t periodMs, MISC::time_t now) noexcept
    {
        if (find(peer) != nullptr) {
            return false;
        }
        Link* slot = freeSlot();
        if (slot == nullptr) {
            return false;
        }
        return slot->open(peer, conn, periodMs, now);
    }

    void tick(MISC::time_t now) noexcept
    {
        _a.tick(now);
        _b.tick(now);
    }

    void onReceive(const base::Header& header, const Header& op, const Connect& body)
    {
        if (op.op != Op::Connect || header.route.dst != _self || body.periodMs == 0u) {
            return;
        }
        if (Link* live = find(header.route.src)) {
            if (!live->onConnect(header, body, _now) && live->role() == Role::Slave && live->phase() == Phase::Up) {
                sendBusy(header, body.conn);
            }
            return;
        }
        if (Link* slot = freeSlot()) {
            if (!slot->startSlave(header, body, _now)) {
                sendBusy(header, body.conn);
            }
            return;
        }
        sendBusy(header, body.conn);
    }

    void onReceive(const base::Header& header, const Header& op, const Conn& body)
    {
        Link* live = find(header.route.src);
        if (live == nullptr || header.route.dst != _self) {
            return;
        }
        switch (op.op) {
        case Op::ConnectAck:
            (void)live->onConnectAck(header, body, _now);
            break;
        case Op::Busy:
            (void)live->onBusy(header, body);
            break;
        case Op::Disconnect:
            (void)live->onDisconnect(header, body);
            break;
        case Op::DisconnectAck:
            (void)live->onDisconnectAck(header, body);
            break;
        default:
            break;
        }
    }

    void onReceive(const base::Header& header, const Header& op, const Ping& body)
    {
        Link* live = find(header.route.src);
        if (live == nullptr || header.route.dst != _self) {
            return;
        }
        if (op.op == Op::Ping) {
            (void)live->onPing(header, body, _now);
            return;
        }
        if (op.op == Op::Pong) {
            (void)live->onPong(header, body, _now);
        }
    }

    /** Момент для решений внутри текущего приёма. Ставит вызывающий. */
    void at(MISC::time_t now) noexcept { _now = now; }

private:
    void onTxReady(comm::TxJob& job) noexcept override
    {
        Header hdr{};
        hdr.op = Op::Busy;
        (void)_proto.send(job, _busyRoute, hdr, _busyConn);
    }

    void onTxDone(comm::TxJob&) noexcept override {}

    [[nodiscard]] Link* find(base::addr_t peer) noexcept
    {
        if (matches(_a, peer)) {
            return &_a;
        }
        if (matches(_b, peer)) {
            return &_b;
        }
        return nullptr;
    }

    [[nodiscard]] Link* freeSlot() noexcept
    {
        if (_a.phase() == Phase::Idle) {
            return &_a;
        }
        if (_b.phase() == Phase::Idle) {
            return &_b;
        }
        return nullptr;
    }

    static bool matches(const Link& link, base::addr_t peer) noexcept
    {
        return link.phase() != Phase::Idle && link.peer() == peer;
    }

    void sendBusy(const base::Header& header, const Conn& conn) noexcept
    {
        if (_busy.isBusy() || !_self.isUnicast()) {
            return;
        }
        _busyRoute = header.route.reverse();
        _busyConn = conn;
        (void)_proto.requestTx(_busy);
    }

    Proto& _proto;
    const base::addr_t& _self;
    Link _a;
    Link _b;
    comm::TxJob _busy;
    base::Route _busyRoute{};
    Conn _busyConn{};
    MISC::time_t _now = 0;
};

} // namespace smcp::proto::hb
