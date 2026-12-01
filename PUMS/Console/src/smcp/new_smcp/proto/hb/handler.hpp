/**
 * @file new_smcp/proto/hb/handler.hpp
 * @brief Handler — одно соединение HeartBeat.
 *
 * Указатель на Handler действителен, пока find(peer) возвращает его:
 * логическое соединение ещё не освободило слот. В onConnected и
 * onDisconnected он действителен на время вызова. После того как слот
 * снова isAvailable и отдан новому соединению, старый указатель означает
 * уже другой контекст. Счётчика ссылок нет.
 *
 * Две задачи. Ctrl шлёт Connect, ConnectAck, Disconnect, DisconnectAck.
 * Beat шлёт Ping у Master и Pong у Slave: операция следует из роли.
 * Указатель задачи не сравнивается в общем switch: у каждой задачи свой владелец.
 *
 * Переходы:
 *
 * Phase       | Role   | Событие        | Условие            | Действие                    | Дальше
 * Idle        | —      | open           | isAvailable        | поставить Connect           | Connecting
 * Idle        | —      | startSlave     | isAvailable        | поставить ConnectAck        | Connecting
 * Connecting  | Master | ConnectAck     | тот же conn        | срок Ping, onConnected      | Up
 * Connecting  | Master | Busy           | тот же conn        | снять Queued, уведомить     | Idle, Busy
 * Connecting  | Master | тишина         | 3 периода          | снять Queued, уведомить     | Idle, Lost
 * Connecting  | Slave  | Ack принят TX  | send вернул true   | onConnected                 | Up
 * Connecting  | Master | close          | Connect ещё Queued | отменить Connect            | Idle, Closed
 * Up          | Master | период         | Beat свободен      | поставить Ping              | Up
 * Up          | Master | Pong           | seq принятого Ping | снять ожидание, обновить срок | Up
 * Up          | Master | повторный Pong | ожидание снято     | ничего                      | Up
 * Up          | Slave  | Ping           | тот же conn        | обновить срок, поставить Pong | Up
 * Up          | Slave  | Connect        | тот же conn        | повторить Ack, срок не двигать | Up
 * Up          | —      | тишина         | 3 периода          | снять Queued, уведомить     | Idle, Lost
 * *           | —      | Disconnect     | тот же conn        | отменить Beat, поставить Ack | Closing
 * Closing     | —      | DisconnectAck  | закрывали сами     | уведомить                   | Idle, Closed
 * Closing     | —      | свой Ack ушёл  | закрывал собеседник | уведомить                  | Idle, Closed
 * Closing     | —      | тишина         | Ack не пришёл      | уведомить                   | Idle, Closed
 * Closing     | —      | close          | уже закрываемся    | второй Disconnect не слать  | Closing
 */

#pragma once

#include <cassert>

#include "comm/tx_job.hpp"
#include "ms_timer.hpp"
#include "smcp/new_smcp/proto/hb/pdu.hpp"

namespace smcp::proto::hb {

enum class Role : uint8_t { Master, Slave };

enum class Phase : uint8_t { Idle, Connecting, Up, Closing };

/** Чем закончилось последнее соединение. None — его не было или оно идёт. */
enum class Stop : uint8_t { None, Lost, Closed, Busy };

template <typename Proto>
class Handler {
public:
    explicit Handler(Proto& proto) noexcept
        : _proto(proto)
        , _ctrl(*this)
        , _beat(*this)
    {}

    ~Handler() { assert(!_ctrl.job.isBusy() && !_beat.job.isBusy()); }

    [[nodiscard]] Phase phase() const noexcept { return _phase; }
    [[nodiscard]] Role role() const noexcept { return _role; }
    [[nodiscard]] base::addr_t peer() const noexcept { return _peer; }
    [[nodiscard]] uint16_t conn() const noexcept { return _conn; }
    [[nodiscard]] uint8_t periodMs() const noexcept { return _period; }
    [[nodiscard]] Stop reason() const noexcept { return _reason; }
    [[nodiscard]] bool txBusy() const noexcept { return _ctrl.job.isBusy() || _beat.job.isBusy(); }

    /** Логически Idle, задачи завершены, обязательного продолжения нет. */
    [[nodiscard]] bool isAvailable() const noexcept
    {
        return _phase == Phase::Idle && !txBusy() && !_ackAgain && !_pongDue;
    }

    bool open(base::addr_t peer, uint16_t connId, uint8_t periodMs, MISC::time_t now) noexcept
    {
        if (!isAvailable() || periodMs == 0u || !peer.isUnicast()) {
            return false;
        }
        begin(Role::Master, peer, connId, periodMs);
        if (!arm(Ctrl::Connect)) {
            idle();
            return false;
        }
        _phase = Phase::Connecting;
        _told = true;
        armWatch(now);
        return true;
    }

    /** Slave остаётся Connecting, пока транспорт не примет ConnectAck. */
    bool startSlave(base::addr_t peer, const Connect& body, MISC::time_t now) noexcept
    {
        if (!isAvailable() || body.periodMs == 0u || !peer.isUnicast()) {
            return false;
        }
        begin(Role::Slave, peer, body.conn.conn, body.periodMs);
        if (!arm(Ctrl::ConnectAck)) {
            idle();
            return false;
        }
        _phase = Phase::Connecting;
        armWatch(now);
        return true;
    }

    bool close(MISC::time_t now) noexcept
    {
        if (_phase == Phase::Idle) {
            return false;
        }
        if (_phase == Phase::Closing) {
            return true;
        }
        _localClose = true;
        _phase = Phase::Closing;
        _pongDue = false;
        _ackAgain = false;
        _expect = false;
        cancelBeat();
        if (_ctrl.job.status() == comm::Job::Status::Queued
            && (_ctrl.kind == Ctrl::Connect || _ctrl.kind == Ctrl::ConnectAck)) {
            _ctrl.kind = Ctrl::None;
            (void)_proto.cancelTx(_ctrl.job);
            finish(Stop::Closed);
            return true;
        }
        if (!_ctrl.job.isBusy() && !arm(Ctrl::Disconnect)) {
            finish(Stop::Closed);
            return true;
        }
        armWatch(now);
        return true;
    }

    /** Остановка протокола. Новых кадров не ставит. Active доотправляется. */
    void release() noexcept
    {
        const bool live = _phase != Phase::Idle;
        _pongDue = false;
        _ackAgain = false;
        _expect = false;
        _localClose = false;
        _nextPing.stop();
        _deadline.stop();
        if (_beat.job.status() == comm::Job::Status::Queued) {
            (void)_proto.cancelTx(_beat.job);
        }
        if (_ctrl.job.status() == comm::Job::Status::Queued) {
            _ctrl.kind = Ctrl::None;
            (void)_proto.cancelTx(_ctrl.job);
        }
        _phase = Phase::Idle;
        if (live) {
            _reason = Stop::Closed;
            tell(Stop::Closed);
        }
    }

    void tick(MISC::time_t now) noexcept
    {
        if (_phase == Phase::Idle) {
            return;
        }
        if (_deadline.isRunning() && _deadline.timedOut(now)) {
            finish(_phase == Phase::Closing ? Stop::Closed : Stop::Lost);
            return;
        }
        if (_phase == Phase::Up && _role == Role::Master && _nextPing.isRunning() && _nextPing.timedOut(now)) {
            (void)armPing();
            _nextPing.start(now, _period);
        }
        if (_phase == Phase::Up && _role == Role::Slave && _pongDue && !_beat.job.isBusy()) {
            (void)armPong(_echo);
        }
    }

    /** Тот же conn. Срок тишины не двигается. */
    bool onConnect(const Connect& body) noexcept
    {
        if (_role != Role::Slave || body.periodMs == 0u || body.conn.conn != _conn) {
            return false;
        }
        if (_phase != Phase::Connecting && _phase != Phase::Up) {
            return false;
        }
        if (_phase == Phase::Up) {
            if (_ctrl.job.status() == comm::Job::Status::Active) {
                _ackAgain = true;
            } else if (!_ctrl.job.isBusy()) {
                (void)arm(Ctrl::ConnectAck);
            }
        }
        return true;
    }

    bool onConnectAck(const Conn& body, MISC::time_t now) noexcept
    {
        if (_phase != Phase::Connecting || _role != Role::Master || body.conn != _conn) {
            return false;
        }
        _phase = Phase::Up;
        armWatch(now);
        _nextPing.start(now, _period);
        _proto.connected(*this);
        return true;
    }

    bool onBusy(const Conn& body) noexcept
    {
        if (_phase != Phase::Connecting || body.conn != _conn) {
            return false;
        }
        finish(Stop::Busy);
        return true;
    }

    bool onPing(const Ping& body, MISC::time_t now) noexcept
    {
        if (_phase != Phase::Up || _role != Role::Slave || body.conn.conn != _conn) {
            return false;
        }
        armWatch(now);
        notePong(body.seq);
        return true;
    }

    bool onPong(const Ping& body, MISC::time_t now) noexcept
    {
        if (_phase != Phase::Up || _role != Role::Master || body.conn.conn != _conn) {
            return true;
        }
        if (!_expect || body.seq != _expectSeq) {
            return true;
        }
        _expect = false;
        armWatch(now);
        return true;
    }

    bool onDisconnect(const Conn& body) noexcept
    {
        if (_phase == Phase::Idle || body.conn != _conn) {
            return false;
        }
        _localClose = false;
        _ackAgain = false;
        _phase = Phase::Closing;
        _pongDue = false;
        _expect = false;
        cancelBeat();
        if (!_ctrl.job.isBusy() && !arm(Ctrl::DisconnectAck)) {
            finish(Stop::Closed);
        }
        return true;
    }

    bool onDisconnectAck(const Conn& body) noexcept
    {
        if (_phase != Phase::Closing || !_localClose || body.conn != _conn) {
            return false;
        }
        finish(Stop::Closed);
        return true;
    }

private:
    enum class Ctrl : uint8_t { None, Connect, ConnectAck, Disconnect, DisconnectAck };

    struct CtrlJob : comm::ITxJobOwner {
        Handler& self;
        comm::TxJob job;
        Ctrl kind = Ctrl::None;

        explicit CtrlJob(Handler& owner) noexcept
            : self(owner)
            , job(*this)
        {}

        void onTxReady(comm::TxJob& tx) noexcept override { self.sendCtrl(tx); }
        void onTxDone(comm::TxJob& tx) noexcept override { self.doneCtrl(tx); }
    };

    struct BeatJob : comm::ITxJobOwner {
        Handler& self;
        comm::TxJob job;

        explicit BeatJob(Handler& owner) noexcept
            : self(owner)
            , job(*this)
        {}

        void onTxReady(comm::TxJob& tx) noexcept override { self.sendBeat(tx); }
        void onTxDone(comm::TxJob&) noexcept override { self.doneBeat(); }
    };

    void sendCtrl(comm::TxJob& job) noexcept
    {
        const bool sent = emit(job, _ctrl.kind);
        if (sent && _role == Role::Slave && _phase == Phase::Connecting && _ctrl.kind == Ctrl::ConnectAck) {
            _phase = Phase::Up;
            _told = true;
            _proto.connected(*this);
        }
    }

    void doneCtrl(comm::TxJob& job) noexcept
    {
        const Ctrl sent = _ctrl.kind;
        _ctrl.kind = Ctrl::None;
        if (_phase == Phase::Idle) {
            return;
        }
        if (job.status() != comm::Job::Status::Ok) {
            finish(_phase == Phase::Connecting ? Stop::Lost : Stop::Closed);
            return;
        }
        if (_phase == Phase::Closing && !_localClose && sent != Ctrl::DisconnectAck) {
            if (!arm(Ctrl::DisconnectAck)) {
                finish(Stop::Closed);
            }
            return;
        }
        if (_phase == Phase::Closing && _localClose && (sent == Ctrl::Connect || sent == Ctrl::ConnectAck)) {
            if (!arm(Ctrl::Disconnect)) {
                finish(Stop::Closed);
            }
            return;
        }
        if (_ackAgain && _phase == Phase::Up) {
            _ackAgain = false;
            (void)arm(Ctrl::ConnectAck);
            return;
        }
        if (sent == Ctrl::DisconnectAck && _phase == Phase::Closing && !_localClose) {
            finish(Stop::Closed);
        }
    }

    void sendBeat(comm::TxJob& job) noexcept
    {
        if (_role == Role::Master) {
            PingPdu pdu{};
            pdu.body.conn.conn = _conn;
            pdu.body.seq = _seq;
            if (_proto.send(job, pdu, _peer)) {
                _expect = true;
                _expectSeq = _seq;
                _seq = static_cast<uint8_t>(_seq + 1u);
            }
            return;
        }
        PongPdu pdu{};
        pdu.body.conn.conn = _conn;
        pdu.body.seq = _echo;
        (void)_proto.send(job, pdu, _peer);
    }

    void doneBeat() noexcept
    {
        if (_phase == Phase::Up && _role == Role::Slave && _pongDue) {
            (void)armPong(_echo);
        }
    }

    bool emit(comm::TxJob& job, Ctrl kind) noexcept
    {
        if (kind == Ctrl::Connect) {
            ConnectPdu pdu{};
            pdu.body.conn.conn = _conn;
            pdu.body.periodMs = _period;
            return _proto.send(job, pdu, _peer);
        }
        if (kind == Ctrl::ConnectAck) {
            ConnectAckPdu pdu{};
            pdu.body.conn = _conn;
            return _proto.send(job, pdu, _peer);
        }
        if (kind == Ctrl::Disconnect) {
            DisconnectPdu pdu{};
            pdu.body.conn = _conn;
            return _proto.send(job, pdu, _peer);
        }
        if (kind == Ctrl::DisconnectAck) {
            DisconnectAckPdu pdu{};
            pdu.body.conn = _conn;
            return _proto.send(job, pdu, _peer);
        }
        return false;
    }

    bool arm(Ctrl kind) noexcept
    {
        if (_ctrl.job.status() == comm::Job::Status::Queued) {
            _ctrl.kind = kind;
            return true;
        }
        if (_ctrl.job.isBusy()) {
            return false;
        }
        _ctrl.kind = kind;
        if (!_proto.requestTx(_ctrl.job)) {
            _ctrl.kind = Ctrl::None;
            return false;
        }
        return true;
    }

    bool armPing() noexcept
    {
        if (_beat.job.isBusy() || _phase != Phase::Up || _role != Role::Master) {
            return false;
        }
        return _proto.requestTx(_beat.job);
    }

    bool armPong(uint8_t seq) noexcept
    {
        _echo = seq;
        _pongDue = false;
        if (_beat.job.isBusy()) {
            _pongDue = true;
            return false;
        }
        if (!_proto.requestTx(_beat.job)) {
            _pongDue = true;
            return false;
        }
        return true;
    }

    void notePong(uint8_t seq) noexcept
    {
        _echo = seq;
        if (_beat.job.status() == comm::Job::Status::Active) {
            _pongDue = true;
            return;
        }
        if (_beat.job.status() == comm::Job::Status::Queued) {
            return;
        }
        (void)armPong(seq);
    }

    void cancelBeat() noexcept
    {
        _nextPing.stop();
        _pongDue = false;
        if (_beat.job.status() == comm::Job::Status::Queued) {
            (void)_proto.cancelTx(_beat.job);
        }
    }

    void begin(Role who, base::addr_t peer, uint16_t connId, uint8_t periodMs) noexcept
    {
        _role = who;
        _peer = peer;
        _conn = connId;
        _period = periodMs;
        _seq = 0;
        _expect = false;
        _pongDue = false;
        _ackAgain = false;
        _localClose = false;
        _told = false;
        _reason = Stop::None;
        _ctrl.kind = Ctrl::None;
    }

    void armWatch(MISC::time_t now) noexcept
    {
        const MISC::time_t window = static_cast<MISC::time_t>(_period) * static_cast<MISC::time_t>(kMissLimit);
        _deadline.start(now, window);
    }

    void finish(Stop why) noexcept
    {
        _phase = Phase::Idle;
        _reason = why;
        _localClose = false;
        _ackAgain = false;
        _deadline.stop();
        cancelBeat();
        if (_ctrl.job.status() == comm::Job::Status::Queued) {
            _ctrl.kind = Ctrl::None;
            (void)_proto.cancelTx(_ctrl.job);
        }
        tell(why);
    }

    void tell(Stop why) noexcept
    {
        if (!_told) {
            return;
        }
        _told = false;
        _proto.disconnected(*this, why);
    }

    void idle() noexcept
    {
        _phase = Phase::Idle;
        _deadline.stop();
        _nextPing.stop();
        _expect = false;
        _pongDue = false;
        _ackAgain = false;
        _told = false;
        _ctrl.kind = Ctrl::None;
    }

    Proto& _proto;
    CtrlJob _ctrl;
    BeatJob _beat;
    base::addr_t _peer{};
    Role _role = Role::Slave;
    Phase _phase = Phase::Idle;
    Stop _reason = Stop::None;
    uint16_t _conn = 0;
    uint8_t _period = kDefaultPeriodMs;
    uint8_t _seq = 0;
    uint8_t _expectSeq = 0;
    uint8_t _echo = 0;
    bool _expect = false;
    bool _pongDue = false;
    bool _ackAgain = false;
    bool _localClose = false;
    bool _told = false;
    MISC::MsTimer _deadline{};
    MISC::MsTimer _nextPing{};
};

} // namespace smcp::proto::hb
