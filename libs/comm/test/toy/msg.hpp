/**
 * @file comm/test/toy/msg.hpp
 * @brief Игрушечный терминирующий слой: подтверждения и повторы (ARCHITECTURE.md, R9, R12, R21–R23).
 *
 * Заголовок 8 бит: type:2, key:2, seq:4.
 *   Dgram — датаграмма верхнего: его канал проходит слой насквозь, как сквозной.
 *   Data  — попытка операции Send; seq = txn операции.
 *   Ack   — подтверждение Data, пишет свой канал слоя.
 *
 * Операция Send принадлежит инициатору (R22). Слой держит очередь операций и свой канал
 * данных в нижнем. Получив разрешение, слой вызывает ISendSource::onWrite головной операции;
 * источник пишет PDU заново из своих данных на каждой попытке. Источник ничего не написал —
 * операция Failed (NoData), а то же разрешение получает следующая операция: слот не теряется.
 * Одна операция в полёте (stop-and-wait). Итог — по Ack или по исчерпанию повторов;
 * итог кадра нижнего (Sent / NotSent) состояние не меняет (R12).
 * Падение линка снимает все операции (Aborted); верхним событие не передаётся (R15).
 */

#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>

#include "bitsery/custom/extensions.hpp"
#include "comm/comm.hpp"
#include "pass.hpp"

namespace toy {

enum class MsgType : uint8_t {
    Dgram = 0,
    Data = 1,
    Ack = 2,
};

struct MsgMeta {
    addr_t peer = 0;
    bool broadcast = false;
    /** Пришло как Data, а не Dgram. Только для приёма. */
    bool reliable = false;
};

struct MsgHeader {
    MsgType type = MsgType::Dgram;
    uint8_t key = 0;
    uint8_t seq = 0;

    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::putBits<2>(s, type);
        bitsery::custom::putBits<2>(s, key);
        bitsery::custom::putBits<4>(s, seq);
    }
};

struct Empty {
    template <typename S>
    void serialize(S&)
    {}
};

using IMsgUpper = comm::IUpper<MsgMeta>;

class Send;

/** Источник данных операции: пишет PDU попытки по разрешению слоя. */
class ISendSource {
public:
    virtual void onWrite(Send& op, comm::TxGrant& grant) = 0;

protected:
    ~ISendSource() = default;
};

/** Надёжная передача одного PDU. Итог — Job::owner; причина Failed — error(). */
class Send : public comm::JobNet {
public:
    enum class Error : uint8_t {
        None,
        NoData,   ///< источник ничего не написал
        LinkDown, ///< линк лежал при постановке
    };

    ISendSource* source = nullptr;
    addr_t peer = 0;

    [[nodiscard]] Error error() const noexcept { return _error; }

private:
    template <typename>
    friend class Msg;

    uint8_t _key = 0;
    Error _error = Error::None;
};

template <typename Lower>
class Msg : private IPassUpper {
public:
    using Meta = MsgMeta;
    using Upper = IMsgUpper;
    static constexpr std::size_t kHeaderBits = 8;
    static_assert(Lower::kPayloadBits > kHeaderBits, "Msg: lower frame too small");
    static constexpr std::size_t kPayloadBits = Lower::kPayloadBits - kHeaderBits;
    static constexpr uint8_t kKeys = 4;

    Msg(Lower& lower, MISC::time_t ackTimeoutMs) noexcept
        : _lower(lower, *this)
        , _ops(ackTimeoutMs)
    {
        _dataCh.bind<Msg, &Msg::writeData>(*this, comm::Priority::Mid);
        _ackCh.bind<Msg, &Msg::writeAck>(*this, comm::Priority::High);
    }

    Msg(const Msg&) = delete;
    Msg& operator=(const Msg&) = delete;

    /** Таймауты, повторы и доставка итогов операций. */
    void tick(MISC::time_t now) noexcept
    {
        _ops.tick(now);
        kick();
    }

    template <uint8_t Key>
    class Port {
        static_assert(Key < kKeys, "Msg::Port: key");

    public:
        Port(Msg& msg, IMsgUpper& upper) noexcept
            : _msg(msg)
        {
            _msg.attach(Key, upper);
        }

        ~Port() { _msg.detach(Key); }

        Port(const Port&) = delete;
        Port& operator=(const Port&) = delete;

        /** Канал датаграмм верхнего: насквозь в нижний (R9). */
        void request(comm::TxChannel& ch) noexcept { _msg._lower.request(ch); }
        void cancel(comm::TxChannel& ch) noexcept { _msg._lower.cancel(ch); }

        /** Датаграмма: только внутри Write своего канала (R27). */
        template <typename Pdu>
        void send(comm::TxGrant& grant, const MsgMeta& meta, const Pdu& pdu) noexcept
        {
            const MsgHeader hdr{MsgType::Dgram, Key, 0};
            const comm::Frame frame{hdr, pdu};
            _msg._lower.send(grant, PassMeta{meta.peer, meta.broadcast}, frame);
        }

        /** Поставить операцию. Ничего не возвращает: итог — onDone, не раньше tick (R2). */
        void submit(Send& op) noexcept { _msg.submit(Key, op); }

        /** Снять операцию: Aborted на ближайшем tick. */
        void cancel(Send& op) noexcept { (void)_msg._ops.cancel(op); }

        /** Попытка операции: только внутри ISendSource::onWrite этой операции. */
        template <typename Pdu>
        void send(comm::TxGrant& grant, Send& op, const Pdu& pdu) noexcept
        {
            _msg.sendAttempt(grant, op, pdu);
        }

    private:
        Msg& _msg;
    };

private:
    struct Ops : comm::JobListNet<Send> {
        using comm::JobListNet<Send>::JobListNet;
        using comm::JobListNet<Send>::start;
        using comm::JobList<Send>::finish;
        using comm::JobList<Send>::nextQueued;
        using comm::JobList<Send>::findActive;

        [[nodiscard]] bool hasActive() noexcept
        {
            return findActive([](const Send&) { return true; }) != nullptr;
        }
    };

    void attach(uint8_t key, IMsgUpper& upper) noexcept
    {
        assert(_uppers[key] == nullptr);
        _uppers[key] = &upper;
    }

    void detach(uint8_t key) noexcept { _uppers[key] = nullptr; }

    void submit(uint8_t key, Send& op) noexcept
    {
        assert(!op.isBusy());
        assert(op.source != nullptr);
        assert(op.retries <= Ops::kMaxRetries);
        op._key = key;
        op._error = Send::Error::None;
        op.txn = _nextSeq;
        _nextSeq = static_cast<uint8_t>((_nextSeq + 1u) & 0x0Fu);
        if (!_ops.submit(op)) {
            return;
        }
        if (!_lower.isUp()) {
            op._error = Send::Error::LinkDown;
            _ops.finish(op, Send::Status::Failed);
            return;
        }
        kick();
    }

    void kick() noexcept
    {
        if (_ops.nextQueued() != nullptr && !_ops.hasActive()) {
            _lower.request(_dataCh);
        }
    }

    void writeData(comm::TxGrant& grant) noexcept
    {
        if (_ops.hasActive()) {
            return;
        }
        while (Send* op = _ops.nextQueued()) {
            _attempt = op;
            _attemptGrant = &grant;
            op->source->onWrite(*op, grant);
            _attempt = nullptr;
            _attemptGrant = nullptr;
            if (grant.used()) {
                _ops.start(*op, grant.now());
                return;
            }
            op->_error = Send::Error::NoData;
            _ops.finish(*op, Send::Status::Failed);
        }
    }

    template <typename Pdu>
    void sendAttempt(comm::TxGrant& grant, Send& op, const Pdu& pdu) noexcept
    {
        const bool valid = &op == _attempt && &grant == _attemptGrant;
        assert(valid);
        if (!valid) {
            return;
        }
        const MsgHeader hdr{MsgType::Data, op._key, op.txn};
        const comm::Frame frame{hdr, pdu};
        _lower.send(grant, PassMeta{op.peer, false}, frame);
    }

    void writeAck(comm::TxGrant& grant) noexcept
    {
        if (!_ackDue) {
            return;
        }
        _ackDue = false;
        static const Empty kEmpty{};
        const MsgHeader hdr{MsgType::Ack, _ackKey, _ackSeq};
        const comm::Frame frame{hdr, kEmpty};
        _lower.send(grant, PassMeta{_ackPeer, false}, frame);
    }

    void onReceive(const PassMeta& meta, comm::Reader& reader, MISC::time_t now) override
    {
        MsgHeader hdr{};
        reader.object(hdr);
        if (reader.adapter().error() != bitsery::ReaderError::NoError) {
            return;
        }
        switch (hdr.type) {
        case MsgType::Dgram:
            deliver(hdr.key, MsgMeta{meta.peer, meta.broadcast, false}, reader, now);
            break;
        case MsgType::Data:
            if (meta.broadcast) {
                return;
            }
            if (!(_haveLast && _lastPeer == meta.peer && _lastSeq == hdr.seq)) {
                _haveLast = true;
                _lastPeer = meta.peer;
                _lastSeq = hdr.seq;
                deliver(hdr.key, MsgMeta{meta.peer, false, true}, reader, now);
            }
            _ackPeer = meta.peer;
            _ackKey = hdr.key;
            _ackSeq = hdr.seq;
            _ackDue = true;
            _lower.request(_ackCh);
            break;
        case MsgType::Ack:
            if (Send* op = _ops.findTxn(hdr.seq)) {
                if (op->peer == meta.peer && op->_key == hdr.key) {
                    _ops.finish(*op, Send::Status::Ok);
                    kick();
                }
            }
            break;
        }
    }

    void deliver(uint8_t key, const MsgMeta& meta, comm::Reader& reader, MISC::time_t now)
    {
        if (IMsgUpper* upper = _uppers[key]) {
            upper->onReceive(meta, reader, now);
        }
    }

    void onLink(comm::LinkEvent event) override
    {
        if (event == comm::LinkEvent::Down) {
            _ops.abortAll();
            _ackDue = false;
            _haveLast = false;
        }
    }

    typename Lower::template Port<PassKey::Msg> _lower;
    Ops _ops;
    comm::TxChannel _dataCh;
    comm::TxChannel _ackCh;
    IMsgUpper* _uppers[kKeys]{};
    Send* _attempt = nullptr;
    comm::TxGrant* _attemptGrant = nullptr;
    uint8_t _nextSeq = 0;
    addr_t _ackPeer = 0;
    uint8_t _ackKey = 0;
    uint8_t _ackSeq = 0;
    bool _ackDue = false;
    addr_t _lastPeer = 0;
    uint8_t _lastSeq = 0;
    bool _haveLast = false;
};

} // namespace toy
