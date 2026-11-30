/**
 * @file new_smcp/proto/hb/handler.hpp
 * @brief Handler — состояние одного соединения HeartBeat.
 *
 * Служба выбирает этот объект по адресу собеседника и передаёт ему уже
 * отобранный кадр. Фаза, conn, seq, таймеры и TxJob живут только здесь.
 *
 * Исходящий кадр — один TxJob и одно отложенное содержимое.
 * Отложенный Disconnect, DisconnectAck, Connect и ConnectAck не заменяется
 * Ping или Pong. _waitSeq становится seq только после того, как транспорт
 * принял Ping в send, а не в момент постановки в очередь.
 *
 * Маршрут копируется в начале операции. Поздняя смена адреса узла этот
 * кадр не переписывает.
 */

#pragma once

#include <cassert>

#include "comm/tx_job.hpp"
#include "ms_timer.hpp"
#include "smcp/new_smcp/proto/hb/protocol.hpp"

namespace smcp::proto::hb {

enum class Role : uint8_t { Master, Slave };

enum class Phase : uint8_t { Idle, Connecting, Up, Closing };

template <typename Proto>
class Handler : public comm::ITxJobOwner {
public:
    Handler(Proto& proto, const base::addr_t& self) noexcept
        : _proto(proto)
        , _self(self)
        , _tx(*this)
    {}

    ~Handler() { assert(!_tx.isBusy()); }

    [[nodiscard]] Phase phase() const noexcept { return _phase; }
    [[nodiscard]] Role role() const noexcept { return _role; }
    [[nodiscard]] base::addr_t peer() const noexcept { return _peer; }
    [[nodiscard]] uint16_t conn() const noexcept { return _conn; }
    [[nodiscard]] uint8_t periodMs() const noexcept { return _period; }
    [[nodiscard]] uint16_t lost() const noexcept { return _lost; }
    [[nodiscard]] uint16_t closedCount() const noexcept { return _closed; }
    [[nodiscard]] uint16_t busyCount() const noexcept { return _busy; }
    [[nodiscard]] bool txBusy() const noexcept { return _tx.isBusy(); }

    /**
     * Master, Idle. periodMs == 0 и не-unicast отклоняются, фаза не меняется.
     * Первый Ping — через один период после ConnectAck.
     */
    bool open(base::addr_t peer, uint16_t conn, uint8_t periodMs, MISC::time_t now) noexcept
    {
        if (_phase != Phase::Idle) {
            return false;
        }
        if (periodMs == 0u || !_self.isUnicast() || !peer.isUnicast() || peer == _self) {
            return false;
        }
        _role = Role::Master;
        _peer = peer;
        _conn = conn;
        _period = periodMs;
        _seq = 0;
        _waitSeq = 0;
        _pingOut = false;
        _route = base::Route{_peer, _self};
        if (!post(Op::Connect, conn, periodMs)) {
            idle();
            return false;
        }
        _phase = Phase::Connecting;
        armWatch(now);
        return true;
    }

    /** Новый slave-контекст. Служба уже выбрала этот свободный Handler. */
    bool startSlave(const base::Header& header, const Connect& body, MISC::time_t now) noexcept
    {
        if (_phase != Phase::Idle || body.periodMs == 0u || !toSelf(header)) {
            return false;
        }
        _role = Role::Slave;
        _peer = header.route.src;
        _conn = body.conn.conn;
        _period = body.periodMs;
        _route = base::Route{_peer, _self};
        if (!post(Op::ConnectAck, _conn, 0)) {
            idle();
            return false;
        }
        _phase = Phase::Up;
        armWatch(now);
        return true;
    }

    /** Локальное закрытие. Повтор в Closing ничего не шлёт ещё раз. */
    bool close(MISC::time_t now) noexcept
    {
        if (_phase == Phase::Idle) {
            return false;
        }
        if (_phase == Phase::Closing) {
            return true;
        }
        _phase = Phase::Closing;
        _nextPing.stop();
        if (!post(Op::Disconnect, _conn, 0)) {
            end(&_closed, true);
            return false;
        }
        armWatch(now);
        return true;
    }

    /**
     * Срок тишины и период Ping. Вызывать после приёма этого шага,
     * чтобы пришедший кадр успел сдвинуть срок.
     */
    void tick(MISC::time_t now) noexcept
    {
        if (_phase == Phase::Idle) {
            return;
        }
        if (_deadline.isRunning() && _deadline.timedOut(now)) {
            if (_phase == Phase::Closing) {
                end(&_closed, true);
            } else {
                end(&_lost, true);
            }
            return;
        }
        if (_phase == Phase::Up && _role == Role::Master && _nextPing.isRunning() && _nextPing.timedOut(now)) {
            if (post(Op::Ping, _conn, _seq)) {
                _seq = static_cast<uint8_t>(_seq + 1u);
            }
            _nextPing.start(now, _period);
        }
    }

    /** Повторный Connect того же conn. Новый conn сюда не принимается. */
    bool onConnect(const base::Header& header, const Connect& body, MISC::time_t now) noexcept
    {
        if (body.periodMs == 0u || !mine(header, body.conn.conn)) {
            return false;
        }
        if (_role != Role::Slave || _phase != Phase::Up) {
            return false;
        }
        armWatch(now);
        (void)post(Op::ConnectAck, _conn, 0);
        return true;
    }

    bool onConnectAck(const base::Header& header, const Conn& body, MISC::time_t now) noexcept
    {
        if (_phase != Phase::Connecting || !mine(header, body.conn)) {
            return false;
        }
        _phase = Phase::Up;
        armWatch(now);
        _nextPing.start(now, _period);
        return true;
    }

    bool onBusy(const base::Header& header, const Conn& body) noexcept
    {
        if (_phase != Phase::Connecting || !mine(header, body.conn)) {
            return false;
        }
        end(&_busy, true);
        return true;
    }

    bool onPing(const base::Header& header, const Ping& body, MISC::time_t now) noexcept
    {
        if (_phase != Phase::Up || _role != Role::Slave || !mine(header, body.conn.conn)) {
            return false;
        }
        armWatch(now);
        (void)post(Op::Pong, _conn, body.seq);
        return true;
    }

    bool onPong(const base::Header& header, const Ping& body, MISC::time_t now) noexcept
    {
        if (_phase != Phase::Up || _role != Role::Master || !mine(header, body.conn.conn)) {
            return false;
        }
        if (!_pingOut || body.seq != _waitSeq) {
            return true;
        }
        armWatch(now);
        return true;
    }

    bool onDisconnect(const base::Header& header, const Conn& body) noexcept
    {
        if (_phase == Phase::Idle || !mine(header, body.conn)) {
            return false;
        }
        end(&_closed, true);
        (void)post(Op::DisconnectAck, _conn, 0);
        return true;
    }

    bool onDisconnectAck(const base::Header& header, const Conn& body) noexcept
    {
        if (_phase != Phase::Closing || !mine(header, body.conn)) {
            return false;
        }
        end(&_closed, true);
        return true;
    }

private:
    struct Pending {
        bool valid = false;
        Op op = Op::Connect;
        uint16_t conn = 0;
        uint8_t extra = 0;
    };

    void onTxReady(comm::TxJob& job) noexcept override
    {
        if (!_armed.valid) {
            return;
        }
        Header hdr{};
        hdr.op = _armed.op;
        switch (_armed.op) {
        case Op::Connect: {
            Connect body{};
            body.conn.conn = _armed.conn;
            body.periodMs = _armed.extra;
            (void)_proto.send(job, _route, hdr, body);
            break;
        }
        case Op::Ping: {
            Ping body{};
            body.conn.conn = _armed.conn;
            body.seq = _armed.extra;
            if (_proto.send(job, _route, hdr, body)) {
                _waitSeq = _armed.extra;
                _pingOut = true;
            }
            break;
        }
        case Op::Pong: {
            Ping body{};
            body.conn.conn = _armed.conn;
            body.seq = _armed.extra;
            (void)_proto.send(job, _route, hdr, body);
            break;
        }
        default: {
            Conn body{};
            body.conn = _armed.conn;
            (void)_proto.send(job, _route, hdr, body);
            break;
        }
        }
    }

    void onTxDone(comm::TxJob&) noexcept override
    {
        _armed.valid = false;
        if (!_next.valid) {
            return;
        }
        if (_phase == Phase::Idle && _next.op != Op::DisconnectAck) {
            _next.valid = false;
            return;
        }
        const Pending next = _next;
        _next.valid = false;
        (void)enqueue(next);
    }

    bool post(Op op, uint16_t conn, uint8_t extra) noexcept
    {
        Pending pending{};
        pending.valid = true;
        pending.op = op;
        pending.conn = conn;
        pending.extra = extra;
        if (_armed.valid || _tx.isBusy()) {
            if (_next.valid && rank(op) < rank(_next.op)) {
                return false;
            }
            _next = pending;
            return true;
        }
        return enqueue(pending);
    }

    bool enqueue(const Pending& pending) noexcept
    {
        _armed = pending;
        _armed.valid = true;
        if (!_proto.requestTx(_tx)) {
            _armed.valid = false;
            return false;
        }
        return true;
    }

    void armWatch(MISC::time_t now) noexcept
    {
        const MISC::time_t window =
            static_cast<MISC::time_t>(_period) * static_cast<MISC::time_t>(kMissLimit);
        _deadline.start(now, window);
    }

    /** @a dropTx снимает ещё не начатую передачу. Уже Active кадр доотправляется. */
    void end(uint16_t* counter, bool dropTx) noexcept
    {
        _phase = Phase::Idle;
        _deadline.stop();
        _nextPing.stop();
        _pingOut = false;
        if (dropTx) {
            _next.valid = false;
            if (_tx.status() == comm::Job::Status::Queued) {
                (void)_proto.cancelTx(_tx);
            }
        }
        if (counter != nullptr) {
            ++*counter;
        }
    }

    void idle() noexcept
    {
        _phase = Phase::Idle;
        _deadline.stop();
        _nextPing.stop();
        _pingOut = false;
        _armed.valid = false;
        _next.valid = false;
    }

    [[nodiscard]] bool toSelf(const base::Header& header) const noexcept
    {
        return header.route.isUnicast() && header.route.dst == _self;
    }

    [[nodiscard]] bool mine(const base::Header& header, uint16_t conn) const noexcept
    {
        return toSelf(header) && header.route.src == _peer && conn == _conn;
    }

    static int rank(Op op) noexcept
    {
        switch (op) {
        case Op::Disconnect:
        case Op::DisconnectAck:
            return 3;
        case Op::Connect:
        case Op::ConnectAck:
            return 2;
        case Op::Pong:
            return 1;
        case Op::Ping:
            return 0;
        default:
            return 0;
        }
    }

    Proto& _proto;
    const base::addr_t& _self;
    comm::TxJob _tx;
    base::Route _route{};
    base::addr_t _peer{};
    Role _role = Role::Slave;
    Phase _phase = Phase::Idle;
    uint16_t _conn = 0;
    uint8_t _period = kDefaultPeriodMs;
    uint8_t _seq = 0;
    uint8_t _waitSeq = 0;
    bool _pingOut = false;
    uint16_t _lost = 0;
    uint16_t _closed = 0;
    uint16_t _busy = 0;
    Pending _armed{};
    Pending _next{};
    MISC::MsTimer _deadline{};
    MISC::MsTimer _nextPing{};
};

} // namespace smcp::proto::hb
