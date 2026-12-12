/**
 * @file comm/test/toy/msg.hpp
 * @brief Игрушечный терминирующий слой: подтверждения и повторы (ARCHITECTURE.md, R9, R12, R21–R23).
 *
 * Заголовок 8 бит: type:2, key:2, seq:4.
 *   Dgram — датаграмма верхнего: его канал проходит слой насквозь, как сквозной.
 *   Data  — попытка операции Send; seq = txn операции.
 *   Ack   — подтверждение Data, имеет приоритет над Data.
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



class Send;

/** Источник данных операции: пишет PDU попытки по разрешению слоя. */
class ISendSource {
public:
    virtual void onWrite(Send& op) = 0;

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
class Msg : private comm::Proto<Lower, PassKey::Msg> {
public:
    using Meta = MsgMeta;
    using Upper = comm::IProto<Msg>;
    using ProtoId = uint8_t;
    using Event = comm::LinkEvent;
    using comm::Proto<Lower, PassKey::Msg>::scheduler;
    static constexpr std::size_t kHeaderBits = 8;
    static_assert(Lower::kPayloadBits > kHeaderBits, "Msg: lower frame too small");
    static constexpr std::size_t kPayloadBits = Lower::kPayloadBits - kHeaderBits;
    static constexpr uint8_t kKeys = 4;

    Msg(Lower& lower, MISC::time_t ackTimeoutMs) noexcept
        : comm::Proto<Lower, PassKey::Msg>(lower)
        , _ops(ackTimeoutMs)
    {
    }

    Msg(const Msg&) = delete;
    Msg& operator=(const Msg&) = delete;

    /** Таймауты, повторы и доставка итогов операций. */
    void tick(MISC::time_t now) noexcept
    {
        _ops.tick(now);
        kick();
    }

    void cancel(Send& op) noexcept { (void)_ops.cancel(op); }

private:
    template<class Service, typename Service::ProtoId> friend class comm::Proto;
    template<uint8_t Key, class Pdu>
    bool transmitPdu(comm::TxToken token, const Meta& meta, const Pdu& pdu) noexcept
    {
        static_assert(Key < kKeys);
        const MsgHeader hdr{MsgType::Dgram, Key, 0};
        return this->forward(token, {meta.peer, meta.broadcast}, comm::Frame{hdr, pdu});
    }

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

    void attach(uint8_t key, Upper& upper) noexcept
    {
        assert(_uppers[key] == nullptr);
        _uppers[key] = &upper;
    }

    void detach(uint8_t key) noexcept { _uppers[key] = nullptr; }

public:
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
        if (!this->_lower.isUp()) {
            op._error = Send::Error::LinkDown;
            _ops.finish(op, Send::Status::Failed);
            return;
        }
        kick();
    }

private:
    void kick() noexcept
    {
        if (_ackDue) this->require(comm::Priority::High);
        else if (_ops.nextQueued() && !_ops.hasActive()) this->require(comm::Priority::Mid);
        else comm::TxChannel::cancel();
    }

    void onWrite(MISC::time_t now) override
    {
        if (scheduler().priority() == comm::Priority::High) writeAck();
        else writeData(now);
        kick();
    }

    void writeData(MISC::time_t now) noexcept
    {
        if (_ops.hasActive()) {
            return;
        }
        while (Send* op = _ops.nextQueued()) {
            _attempt = op;
            _written = false;
            _accepted = false;
            op->source->onWrite(*op);
            _attempt = nullptr;
            if (_written) {
                if (_accepted) _ops.start(*op, now);
                return;
            }
            op->_error = Send::Error::NoData;
            _ops.finish(*op, Send::Status::Failed);
        }
    }

public:
    template <typename Pdu>
    void sendAttempt(Send& op, const Pdu& pdu) noexcept
    {
        const bool valid = &op == _attempt && !_written;
        assert(valid);
        if (!valid) {
            return;
        }
        const MsgHeader hdr{MsgType::Data, op._key, op.txn};
        const comm::Frame frame{hdr, pdu};
        _written = true;
        _accepted = this->send({op.peer, false}, frame);
    }

private:
    void writeAck() noexcept
    {
        if (!_ackDue) {
            return;
        }
        static const Empty kEmpty{};
        const MsgHeader hdr{MsgType::Ack, _ackKey, _ackSeq};
        const comm::Frame frame{hdr, kEmpty};
        _ackDue = !this->send({_ackPeer, false}, frame);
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
            kick();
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
        if (Upper* upper = _uppers[key]) {
            upper->onReceive(meta, reader, now);
        }
    }

    void onEvent(comm::LinkEvent event) override
    {
        if (event == comm::LinkEvent::Down) {
            _ops.abortAll();
            comm::TxChannel::cancel();
            _ackDue = false;
            _haveLast = false;
        }
    }

    Ops _ops;
    Upper* _uppers[kKeys]{};
    Send* _attempt = nullptr;
    bool _written = false;
    bool _accepted = false;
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
