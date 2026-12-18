#pragma once

#include <cassert>
#include <cstdint>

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

    void pingDone(uint8_t seq) noexcept
    {
        if (_expectSeq == seq) _inFlight = false;
    }

    bool pending() const noexcept { return _ctrl || _beat; }
    bool beatDue() const noexcept { return _beat && (!_ctrl || _preferBeat); }
    uint8_t period() const noexcept { return _period; }
    uint8_t sequence() const noexcept { return _role == Role::Master ? _seq : _echo; }

    // Only advance the ping sequence once the driver has accepted the frame.
    void accepted(Op op) noexcept
    {
        if (op == Op::Ping) {
            _expectSeq = _seq++;
            _inFlight = true;
            _expecting = true;
        }
        if (op == Op::Ping || op == Op::Pong) {
            _beat = false;
            _preferBeat = false;
        } else {
            _ctrl = false;
            _preferBeat = true;
        }
    }

    void open(Role role, base::addr_t peer, uint16_t conn, uint8_t periodMs) noexcept
    {
        assert(_phase == Phase::Free && periodMs != 0u);
        _role = role;
        _peer = peer;
        _conn = conn;
        _period = periodMs;
        _preferBeat = false;
        _seq = 0;
        _inFlight = false;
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
        if (expire(now)) return;
        if (_phase == Phase::Up && _role == Role::Master && _nextPing.timedOut(now)) {
            _nextPing.start(now, _period);
            _beat = !_inFlight;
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
        if (expire(now)) return;
        if (_phase != Phase::Connecting || _role != Role::Master || conn != _conn) {
            return;
        }
        _ctrl = false;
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
        if (expire(now)) return;
        if (_role != Role::Slave || body.conn.conn != _conn
            || (_phase != Phase::Connecting && _phase != Phase::Up)) {
            return;
        }
        if (_phase == Phase::Up) {
            const auto delta = static_cast<uint8_t>(body.seq - _echo);
            if (!delta) _beat = true; // re-echo a duplicate without refreshing liveness
            if (!delta || delta >= 128) return;
        }
        _phase = Phase::Up;
        armWatch(now);
        _echo = body.seq;
        _beat = true;
    }

    void onPong(const Ping& body, MISC::time_t now) noexcept
    {
        if (expire(now)) return;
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
    // RX precedes the protocol tick: an expired connection must not be revived.
    bool expire(MISC::time_t now) noexcept
    {
        if (!isLive() || !_deadline.timedOut(now)) return false;
        end(_phase == Phase::Closing ? Reason::Closed : Reason::Lost);
        return true;
    }

    void armWatch(MISC::time_t now) noexcept
    {
        _deadline.start(now, static_cast<MISC::time_t>(_period) * static_cast<MISC::time_t>(kMissLimit));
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
    bool _inFlight = false;
    bool _expecting = false;
    bool _reportedUp = false;
};

} // namespace smcp::proto::hb
