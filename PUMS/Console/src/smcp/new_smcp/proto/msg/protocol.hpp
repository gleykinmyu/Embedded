#pragma once

#include <cstring>
#include "comm/frame.hpp"
#include "comm/job.hpp"
#include "comm/proto.hpp"
#include "crc.hpp"
#include "smcp/new_smcp/proto/base/service.hpp"
#include "pdu.hpp"

namespace smcp::proto::msg {

using Address = base::addr_t;
using Error = Nack::Error;
using Status = comm::Job::Status;
using Time = MISC::time_t;

struct Meta {
    Address peer{};
    txn_t txn = 0;
    bool broadcast = false;
};

// Storage is lent until received() (including failure).
struct Buffer {
    uint8_t* data = nullptr;
    uint32_t capacity = 0;
};

struct Receiver {
    virtual Buffer acquire(Meta, uint32_t size) = 0;
    virtual void received(Meta, Buffer, uint32_t size, Error error) = 0;
protected:
    ~Receiver() = default;
};

template<class Base, size_t Capacity = 4>
class MessageProtocol : private comm::Proto<Base, base::Proto::Message> {
    static_assert(Capacity > 0 && Capacity <= 255);
    static_assert(Base::kPayloadBits >= Header::kBits + msg::kPayloadBits);
    using Parent = comm::Proto<Base, base::Proto::Message>;
    using Priority = comm::Priority;
    using Writer = bool (*)(MessageProtocol&, const void*, Header, Address, uintptr_t);

public:
    using Upper = comm::IProto<MessageProtocol>;
    using Meta = msg::Meta;
    using Event = base::Event;
    using ProtoId = uint8_t;
    using Parent::scheduler;
    static constexpr uint8_t kKeys = Header::kIdMax + 1;
    static constexpr size_t kPayloadBits = msg::kPayloadBits;
    static constexpr Time kRetry = 40, kGuard = 200, kIdle = 500;
    static constexpr unsigned kRetries = 3;

    struct Send : comm::Job {
        Error error{};
    private:
        friend class MessageProtocol;
        const void* data = nullptr;
        Writer write = nullptr;
        uint32_t size = 0;
        uint8_t app = 0;
    };

    explicit MessageProtocol(Base& base, Receiver* receiver = nullptr) noexcept
        : Parent(base), _receiver(receiver) {}

    bool ready() const noexcept { return !_stopped && this->_lower.isReady(); }

    txn_t open(Address peer) noexcept
    {
        if (!ready() || !peer.isUnicast() || peer == this->_lower.address()) return 0;
        const bool low = this->_lower.address() < peer;
        const auto first = low ? kTxnLowFirst : kTxnHighFirst;
        const unsigned count = low ? 31 : 32;
        for (unsigned i = 0; i < count; ++i) {
            const txn_t id = first + (_cursorId + i) % count;
            if (find(peer, id)) continue;
            if (!allocate({peer, id})) return 0;
            _cursorId = id - first + 1;
            return id;
        }
        return 0;
    }

    // Only persistent lvalues may be lent to an asynchronous operation.
    template<auto Id, class Pdu>
    [[nodiscard]] bool sendShort(Send& job, Meta to, Pdu& pdu) noexcept
    {
        static_assert(static_cast<size_t>(Id) < kKeys && comm::pduFitsKey<Pdu, Id>());
        auto* d = find(to.peer, to.txn);
        if (!to.txn || !d || d->sentShort || d->sentBlock || !start(*d, job)) return false;
        job.data = &pdu;
        job.app = static_cast<uint8_t>(Id);
        job.write = [](MessageProtocol& self, const void* data, Header header, Address peer, uintptr_t token) {
            return self.send({peer}, comm::Frame{header, *static_cast<const Pdu*>(data)}, token);
        };
        d->sentShort = true;
        return true;
    }

    bool close(Address peer, txn_t txn) noexcept
    {
        auto* d = find(peer, txn);
        if (!d || d->job || d->closed || d->rx.active) return false;
        retire(*d);
        return true;
    }

    bool cancel(Address peer, txn_t txn) noexcept
    {
        auto* d = find(peer, txn);
        if (!d || d->closed) return false;
        fail(*d, Error::Aborted);
        schedule();
        return true;
    }

    void tick(Time now) noexcept
    {
        _now = now;
        for (auto& d : _pool) {
            if (!d.key.peer.isUnicast() && !d.key.peer.isBroadcast()) continue;
            if (d.life.timedOut(now)) {
                if (d.closed) d = {};
                else if (d.job || d.rx.active) fail(d, Error::Timeout);
                else retire(d);
            } else if (d.job && !d.token && d.retry.timedOut(now)) {
                retry(d);
            }
        }
        _jobs.tick();
        schedule();
    }

    void stop() noexcept
    {
        _stopped = true;
        clear();
    }

private:
    template<class, auto> friend class comm::Proto;
    void attach(ProtoId id, Upper& upper) noexcept
    {
        assert(!_uppers[id]);
        _uppers[id] = &upper;
    }
    void detach(ProtoId id) noexcept { _uppers[id] = nullptr; }

    template<auto Id, class Pdu>
    bool transmitPdu(comm::TxToken token, Meta meta, const Pdu& pdu) noexcept
    {
        if (!ready() || meta.txn) return false;
        const Header h{0, Type::AppMsg, static_cast<uint8_t>(Id)};
        return this->forward(token, {meta.broadcast ? Address::kBroadcast : meta.peer}, comm::Frame{h, pdu});
    }

    struct Jobs : comm::JobList<Send> {
        using comm::JobList<Send>::start;
        using comm::JobList<Send>::finish;
    };

    enum class Reply : uint8_t { None, Ack, Prefix, Reject };
    struct Receive {
        bool active = false;
    };
    struct Dialog {
        Meta key{};
        Send* job = nullptr;
        uintptr_t token = 0;
        MISC::MsTimer life{}, retry{};
        Receive rx{};
        Reply reply{};
        Error reason{};
        uint8_t retries = 0;
        bool pending = false, awaiting = false, closed = false;
        bool sentShort = false, gotShort = false, sentBlock = false;
    };

    Dialog* find(Address peer, txn_t id) noexcept
    {
        for (auto& d : _pool)
            if (d.key.peer == peer && d.key.txn == id && peer != Address::kNone) return &d;
        return nullptr;
    }

    Dialog* allocate(Meta key) noexcept
    {
        for (auto& d : _pool) {
            if (d.key.peer != Address::kNone) continue;
            d.key = key;
            d.life.start(_now, kIdle);
            return &d;
        }
        return nullptr;
    }

    bool start(Dialog& d, Send& job) noexcept
    {
        if (!ready() || d.closed || d.job || d.token || job.isBusy()) return false;
        if (!_jobs.submit(job)) return false;
        _jobs.start(job);
        job.error = {};
        d.job = &job;
        d.retries = 0;
        d.pending = true;
        d.life.start(_now, kIdle);
        schedule();
        return true;
    }

    void finish(Dialog& d, Error error = {}) noexcept
    {
        if (!d.job) return;
        d.job->error = error;
        const auto status = error == Error{} ? Status::Ok : error == Error::Timeout ? Status::Timeout :
                            error == Error::Aborted ? Status::Aborted : Status::Failed;
        _jobs.finish(*d.job, status);
        d.job = nullptr;
        d.retry.stop();
        d.pending = d.awaiting = false;
        d.life.start(_now, kIdle);
    }

    void retire(Dialog& d) noexcept
    {
        d.closed = true;
        d.life.start(_now, kGuard);
    }

    void fail(Dialog& d, Error error, bool notify = true) noexcept
    {
        finish(d, error);
        d.reason = error;
        d.reply = d.key.txn && notify ? Reply::Reject : Reply::None;
        retire(d);
    }

    void clear() noexcept
    {
        this->cancel();
        for (auto& d : _pool) {
            if (d.key.peer == Address::kNone) continue;
            fail(d, Error::Aborted, false);
        }
    }

    void onEvent(Event event) override
    {
        if (event == Event::Down) clear();
        for (auto* u : _uppers) if (u) u->onEvent(event);
    }

    void retry(Dialog& d) noexcept
    {
        d.retry.stop();
        if (++d.retries > kRetries) {
            fail(d, Error::Timeout);
            return;
        }
        d.pending = true;
    }

    void schedule() noexcept
    {
        bool data = false;
        for (const auto& d : _pool) {
            if (d.reply != Reply::None) {
                this->require(Priority::High);
                return;
            }
            data |= d.pending && !d.token;
        }
        if (data) this->require(Priority::Mid);
        else this->cancel();
    }

    void onWrite(Time now) override
    {
        _now = now;
        const bool control = scheduler().priority() == Priority::High;
        auto& next = control ? _control : _data;
        for (size_t i = 0; i < Capacity; ++i) {
            auto& d = _pool[next];
            next = (next + 1u) % Capacity;
            if (control) {
                if (d.reply == Reply::None) continue;
                if (writeReply(d)) d.reply = Reply::None;
            } else {
                if (!d.pending || d.token) continue;
                if (!++_serial) ++_serial;
                if (writeData(d, _serial)) {
                    d.pending = false;
                    d.token = _serial;
                    d.life.start(now, kIdle);
                    d.retry.start(now, kRetry);
                }
            }
            break;
        }
        schedule();
    }

    template<class Body>
    bool control(const Dialog& d, CtrlId id, const Body& body, uintptr_t token = 0) noexcept
    {
        const Header h{d.key.txn, Type::CtrlMsg, static_cast<uint8_t>(id)};
        return this->send({d.key.peer}, comm::Frame{h, body}, token);
    }

    bool writeReply(Dialog& d) noexcept
    {
        if (d.reply == Reply::Reject) return control(d, CtrlId::Nack, Nack{d.reason});
        return control(d, CtrlId::Ack, ack::Header{});
    }

    bool writeData(Dialog& d, uintptr_t token) noexcept
    {
        const auto& job = *d.job;
        const Header h{d.key.txn, Type::AppMsg, job.app};
        if (!job.write(*this, job.data, h, d.key.peer, token)) return false;
        d.awaiting = true;
        return true;
    }

    void onDone(uintptr_t token, comm::TxResult result) override
    {
        if (!token) return;
        for (auto& d : _pool) {
            if (d.token != token) continue;
            d.token = 0;
            if (d.job && result == comm::TxResult::NotSent) retry(d);
            schedule();
            return;
        }
    }

    template<class T>
    static bool read(comm::Reader& reader, T& body)
    {
        reader.object(body);
        return reader.adapter().error() == bitsery::ReaderError::NoError;
    }

    void onReceive(const base::Meta& meta, comm::Reader& reader, Time now) override
    {
        _now = now;
        Header h{};
        if (!ready() || !meta.forMe || !meta.peer.isUnicast() || !read(reader, h) ||
            (meta.broadcast && h.txn)) return;
        Meta key{meta.peer, h.txn, meta.broadcast};
        if (!h.txn && h.type == Type::AppMsg) {
            if (auto* u = _uppers[h.id]) u->onReceive(key, reader, now);
            return;
        }
        if (!h.txn && !meta.broadcast) return;
        auto* d = find(meta.peer, h.txn);
        const auto id = static_cast<CtrlId>(h.id);
        const bool data = h.type == Type::AppMsg || id == CtrlId::Seg;
        if (!d && data && (!h.txn || ownsTxn({this->_lower.address(), meta.peer}, h.txn)))
            d = allocate(key);
        if (!d || d->closed) return;
        if (h.type == Type::AppMsg) {
            if (!_uppers[h.id]) fail(*d, Error::NotSupported);
            else {
                const bool first = !d->gotShort;
                d->gotShort = true;
                d->reply = Reply::Ack;
                if (first) _uppers[h.id]->onReceive(key, reader, now);
            }
        } else if (id == CtrlId::Nack && h.txn) {
            Nack nack{};
            if (read(reader, nack) && nack.error >= Error::NotSupported && nack.error <= Error::Aborted)
                fail(*d, nack.error, false);
        } else if (id == CtrlId::Ack && h.txn && d->job) {
            ack::Header a{};
            if (read(reader, a) && a.type == ack::Type::Ack && d->awaiting) finish(*d);
        }
        schedule();
    }

    Upper* _uppers[kKeys]{};
    Dialog _pool[Capacity]{};
    Jobs _jobs;
    Receiver* _receiver;
    uintptr_t _serial = 0;
    Time _now = 0;
    uint8_t _cursorId = 0, _control = 0, _data = 0;
    bool _stopped = false;
};

} // namespace smcp::proto::msg
