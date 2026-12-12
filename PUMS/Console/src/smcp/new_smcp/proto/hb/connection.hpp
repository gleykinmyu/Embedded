#pragma once

#include <cassert>
#include <cstdint>

#include "comm/tx_channel.hpp"
#include "ms_timer.hpp"
#include "smcp/new_smcp/proto/base/service.hpp"
#include "smcp/new_smcp/proto/hb/pdu.hpp"

namespace smcp::proto::hb {

/** Роль принадлежит соединению: Master начал его и шлёт Ping. */
enum class Role : uint8_t { Master, Slave };

/** Причина onDisconnected. */
enum class Reason : uint8_t {
    Closed,     ///< закрыто локально: DisconnectAck, встречный Disconnect или срок ожидания
    PeerClosed, ///< собеседник прислал Disconnect
    Lost,       ///< kMissLimit периодов тишины
    Busy,       ///< собеседник ответил Busy
    Invalid,    ///< connect: periodMs = 0, peer не unicast или свой адрес
    NoSlot,     ///< connect: нет свободного слота
    LinkDown,   ///< connect при неготовом Base или Down от Base
    Stopped,    ///< протокол остановлен
};

class Connection {
public:
    enum class Phase : uint8_t { Free, Connecting, Up, Closing, Ended };

    Connection() = default;

    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    [[nodiscard]] Phase phase() const noexcept { return _phase; }
    [[nodiscard]] bool isFree() const noexcept { return _phase == Phase::Free; }
    [[nodiscard]] bool isLive() const noexcept
    {
        return _phase == Phase::Connecting || _phase == Phase::Up || _phase == Phase::Closing;
    }
    [[nodiscard]] Role role() const noexcept { return _role; }
    [[nodiscard]] base::addr_t peer() const noexcept { return _peer; }
    [[nodiscard]] uint16_t conn() const noexcept { return _conn; }
    [[nodiscard]] Reason why() const noexcept { return _why; }

    void open(Role role, base::addr_t peer, uint16_t conn, uint8_t periodMs) noexcept
    {
        assert(_phase == Phase::Free && periodMs != 0u);
        _role = role;
        _peer = peer;
        _conn = conn;
        _period = periodMs;
        _seq = 0;
        _expectSeq = 0;
        _echo = 0;
        _expecting = false;
        _reportedUp = false;
        _deadline.stop();
        _nextPing.stop();
        _phase = Phase::Connecting;
        _ctrl = true;
    }

    void close() noexcept
    {
        if (_phase != Phase::Connecting && _phase != Phase::Up) {
            return;
        }
        _phase = Phase::Closing;
        _expecting = false;
        _nextPing.stop();
        _deadline.stop();
        _beat = false;
        _ctrl = true;
    }

    /** Завершить без кадров. Кадр, уже отданный драйверу, доотправляется. */
    void end(Reason why) noexcept
    {
        if (!isLive()) {
            return;
        }
        _phase = Phase::Ended;
        _why = why;
        _deadline.stop();
        _nextPing.stop();
        _ctrl = false;
        _beat = false;
    }

    void release() noexcept
    {
        assert(_phase == Phase::Ended);
        _phase = Phase::Free;
    }

    /**
     * true один раз после перехода в Up. Соединение, ушедшее из Up до tick,
     * onConnected не получает: Listener видит только onDisconnected.
     */
    [[nodiscard]] bool takeUp() noexcept
    {
        if (_reportedUp || _phase != Phase::Up) {
            return false;
        }
        _reportedUp = true;
        return true;
    }

    void tick(MISC::time_t now) noexcept
    {
        if (!isLive()) {
            return;
        }
        if (!_deadline.isRunning()) {
            armWatch(now);
        }
        if (_deadline.timedOut(now)) {
            end(_phase == Phase::Closing ? Reason::Closed : Reason::Lost);
            return;
        }
        if (_phase == Phase::Up && _role == Role::Master && _nextPing.timedOut(now)) {
            _nextPing.start(now, _period);
            _beat = true;
        }
    }

    /**
     * Встречный Connect, пока свой ещё без ответа: соединение становится Slave
     * с conn и периодом собеседника. Срок взводит ближайший tick.
     */
    void yield(uint16_t conn, uint8_t periodMs) noexcept
    {
        assert(_phase == Phase::Connecting && _role == Role::Master && periodMs != 0u);
        _role = Role::Slave;
        _conn = conn;
        _period = periodMs;
        _deadline.stop();
        _ctrl = true;
    }

    /** Повторный Connect с тем же conn. Срок не двигается. */
    void onConnect() noexcept
    {
        if (_role == Role::Slave && (_phase == Phase::Connecting || _phase == Phase::Up)) {
            _ctrl = true;
        }
    }

    void onConnectAck(uint16_t conn, MISC::time_t now) noexcept
    {
        if (_phase != Phase::Connecting || _role != Role::Master || conn != _conn) {
            return;
        }
        _phase = Phase::Up;
        armWatch(now);
        _nextPing.start(now, _period);
    }

    void onBusy(uint16_t conn) noexcept
    {
        if (_phase == Phase::Connecting && _role == Role::Master && conn == _conn) {
            end(Reason::Busy);
        }
    }

    void onPing(const Ping& body, MISC::time_t now) noexcept
    {
        if (_role != Role::Slave || body.conn.conn != _conn
            || (_phase != Phase::Connecting && _phase != Phase::Up)) {
            return;
        }
        _phase = Phase::Up;
        armWatch(now);
        _echo = body.seq;
        _beat = true;
    }

    void onPong(const Ping& body, MISC::time_t now) noexcept
    {
        if (_phase != Phase::Up || _role != Role::Master || body.conn.conn != _conn) {
            return;
        }
        if (!_expecting || body.seq != _expectSeq) {
            return;
        }
        _expecting = false;
        armWatch(now);
    }

    /** true — Disconnect этого соединения: протокол отвечает DisconnectAck. */
    [[nodiscard]] bool onDisconnect(uint16_t conn) noexcept
    {
        if (!isLive() || conn != _conn) {
            return false;
        }
        end(_phase == Phase::Closing ? Reason::Closed : Reason::PeerClosed);
        return true;
    }

    void onDisconnectAck(uint16_t conn) noexcept
    {
        if (_phase == Phase::Closing && conn == _conn) {
            end(Reason::Closed);
        }
    }

private:
    void armWatch(MISC::time_t now) noexcept
    {
        _deadline.start(now, static_cast<MISC::time_t>(_period) * static_cast<MISC::time_t>(kMissLimit));
    }

public:
    bool pending() const noexcept { return _ctrl || _beat; }

    template<class Send>
    void write(Send send) noexcept
    {
        if (_beat && (!_ctrl || _preferBeat)) {
            _beat = !writeBeat(send);
            _preferBeat = false;
        } else {
            _ctrl = !writeCtrl(send);
            _preferBeat = true;
        }
    }

private:
    template<class Send>
    bool writeCtrl(Send send) noexcept
    {
        switch (_phase) {
        case Phase::Connecting:
            if (_role == Role::Master) {
                ConnectPdu pdu{};
                pdu.body.conn.conn = _conn;
                pdu.body.periodMs = _period;
                return send(pdu);
            }
            [[fallthrough]];
        case Phase::Up:
            if (_role == Role::Slave) {
                ConnectAckPdu pdu{};
                pdu.body.conn = _conn;
                return send(pdu);
            }
            return true;
        case Phase::Closing: {
            DisconnectPdu pdu{};
            pdu.body.conn = _conn;
            return send(pdu);
        }
        case Phase::Free:
        case Phase::Ended:
            return true;
        }
        return true;
    }

    template<class Send>
    bool writeBeat(Send send) noexcept
    {
        if (_phase != Phase::Up) {
            return true;
        }
        if (_role == Role::Slave) {
            PongPdu pdu{};
            pdu.body.conn.conn = _conn;
            pdu.body.seq = _echo;
            return send(pdu);
        }
        PingPdu pdu{};
        pdu.body.conn.conn = _conn;
        pdu.body.seq = _seq;
        if (!send(pdu)) return false;
        _expectSeq = _seq;
        _expecting = true;
        _seq = static_cast<uint8_t>(_seq + 1u);
        return true;
    }

    bool _ctrl = false;
    bool _beat = false;
    bool _preferBeat = false;
    MISC::MsTimer _deadline{};
    MISC::MsTimer _nextPing{};
    base::addr_t _peer{};
    uint16_t _conn = 0;
    uint8_t _period = kDefaultPeriodMs;
    uint8_t _seq = 0;
    uint8_t _expectSeq = 0;
    uint8_t _echo = 0;
    Phase _phase = Phase::Free;
    Role _role = Role::Slave;
    Reason _why = Reason::Closed;
    bool _expecting = false;
    bool _reportedUp = false;
};

} // namespace smcp::proto::hb
