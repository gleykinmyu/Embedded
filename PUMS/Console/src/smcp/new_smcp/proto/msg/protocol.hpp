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
        if (to.broadcast || !to.txn || !d || d->sentShort || d->sentBlock || !start(*d, job)) return false;
        job.data = &pdu;
        job.app = static_cast<uint8_t>(Id);
        job.write = [](MessageProtocol& self, const void* data, Header header, Address peer, uintptr_t token) {
            return self.send({peer}, comm::Frame{header, *static_cast<const Pdu*>(data)}, token);
        };
        d->sentShort = true;
        return true;
    }

    [[nodiscard]] bool sendBlock(Send& job, Meta key, const uint8_t* data, uint32_t size) noexcept
    {
        if ((key.broadcast && !key.peer.isBroadcast()) || !ready() || job.isBusy() || !seg::fits(size) || (size && !data)) return false;
        const bool broadcast = key.peer.isBroadcast() && !key.txn;
        auto* d = find(key.peer, key.txn);
        if (broadcast && !d) d = allocate({Address::kBroadcast, 0, true});
        if ((!broadcast && !key.txn) || !d || d->sentBlock || !start(*d, job)) return false;
        job.data = data;
        job.write = nullptr;
        job.size = size;
        d->sentBlock = true;
        d->tx = {};
        if (d->guard.isRunning() && !d->guard.timedOut(_now)) d->pending = false;
        schedule();
        return true;
    }

    void setWindow(uint16_t size) noexcept
    {
        _window = size;
        for (auto& d : _pool)
            if (d.rx.active && d.key.txn) d.reply = Reply::Prefix;
        schedule();
    }

    bool close(Address peer, txn_t txn) noexcept
    {
        auto* d = find(peer, txn);
        if (!txn || !d || d->job || d->closed || d->rx.active) return false;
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
            if (d.key.peer == Address::kNone) continue;
            if (d.guard.timedOut(now)) {
                d.guard.stop();
                if (d.job) d.pending = true;
            }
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
    template<class Service, typename Service::ProtoId> friend class comm::Proto;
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
        Buffer buffer{};
        uint32_t size = 0;
        MISC::Crc32 crc{};
        uint16_t next = 1;
        bool active = false, delivered = false;
    };

    struct Transmit {
        MISC::Crc32 crc{};
        uint32_t limit = 0;
        uint16_t prefix = 0, next = 0, highest = 0;
        bool end = false;
    };
    struct Dialog {
        Meta key{};
        Send* job = nullptr;
        uintptr_t token = 0;
        MISC::MsTimer life{}, retry{};
        MISC::MsTimer guard{};
        Receive rx{};
        Transmit tx{};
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
        if (error == Error{} && d.job->write) d.guard.start(_now, kGuard);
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
        if (d.rx.active) release(d, error);
        if (!d.key.txn) d = {};
    }

    void release(Dialog& d, Error error)
    {
        d.rx.active = false;
        const auto buffer = d.rx.buffer;
        d.rx.buffer = {};
        _receiver->received(d.key, buffer, d.rx.size, error);
    }

    void clear() noexcept
    {
        comm::TxChannel::cancel();
        for (auto* u : _uppers) if (u) u->cancel();
        _busy = {};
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
        if (!d.job->write && !d.tx.end) {
            // Repeating Begin probes a lost or closed window without sending Data.
            d.tx.next = d.tx.prefix < d.tx.limit ? d.tx.prefix : 0;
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
        if (_busy.txn) this->require(Priority::High);
        else if (data) this->require(Priority::Mid);
        else comm::TxChannel::cancel();
    }

    void onWrite(Time now) override
    {
        _now = now;
        const bool control = scheduler().priority() == Priority::High;
        // A single reserved refusal never overwrites a dialog's pending response.
        if (control && _busy.txn && _refusalTurn) {
            writeBusy();
            schedule();
            return;
        }
        auto& next = control ? _control : _data;
        for (size_t i = 0; i < Capacity; ++i) {
            auto& d = _pool[next];
            next = (next + 1u) % Capacity;
            if (control) {
                if (d.reply == Reply::None) continue;
                if (writeReply(d)) d.reply = Reply::None;
                _refusalTurn = true;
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
            schedule();
            return;
        }
        if (control && _busy.txn) writeBusy();
        schedule();
    }

    void writeBusy() noexcept
    {
        const Header h{_busy.txn, Type::CtrlMsg, static_cast<uint8_t>(CtrlId::Nack)};
        const Nack nack{Error::Busy};
        if (this->send({_busy.peer}, comm::Frame{h, nack})) _busy = {};
        _refusalTurn = false;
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
        if (d.reply == Reply::Prefix) {
            const ack::SegAck prefix{d.rx.next, _window};
            return control(d, CtrlId::Ack, comm::Frame{ack::Header{ack::Type::SegAck}, prefix});
        }
        return control(d, CtrlId::Ack, ack::Header{});
    }

    bool writeData(Dialog& d, uintptr_t token) noexcept
    {
        const auto& job = *d.job;
        if (!job.write) return writeSegment(d, token);
        const Header h{d.key.txn, Type::AppMsg, job.app};
        if (!job.write(*this, job.data, h, d.key.peer, token)) return false;
        d.awaiting = true;
        return true;
    }

    static uint32_t length(uint32_t size, uint16_t number) noexcept
    {
        const auto left = size - 6u * (number - 1u);
        return left < 6 ? left : 6;
    }

    bool writeSegment(Dialog& d, uintptr_t token) noexcept
    {
        auto& tx = d.tx;
        const auto size = d.job->size;
        const auto write = [&](uint16_t number, const auto& body) {
            return control(d, CtrlId::Seg, comm::Frame{seg::Header{number}, body}, token);
        };
        if (tx.end || tx.next > seg::dataCount(size)) {
            if (!write(seg::Header::kEnd, seg::End{tx.crc.value()})) return false;
            tx.end = d.awaiting = true;
        } else if (!tx.next) {
            if (!write(0, seg::Begin{size})) return false;
            if (!d.key.txn) tx.next = 1;
        } else {
            seg::Data body{};
            const auto count = length(size, tx.next);
            std::memcpy(body.data, static_cast<const uint8_t*>(d.job->data) + (tx.next - 1u) * 6u, count);
            if (!write(tx.next, body)) return false;
            if (tx.next > tx.highest) {
                tx.crc.update(body.data, count);
                tx.highest = tx.next;
            }
            ++tx.next;
        }
        return true;
    }

    void prefix(Dialog& d, ack::SegAck a)
    {
        auto& tx = d.tx;
        if (d.job->write || tx.end || !a.nextSeg || a.nextSeg < tx.prefix ||
            a.nextSeg > tx.highest + 1u || !d.retry.isRunning()) return;
        if (a.nextSeg > tx.prefix) {
            d.retries = 0;
            d.retry.start(_now, kRetry);
        }
        tx.prefix = a.nextSeg;
        tx.limit = ack::windowEnd(a.nextSeg, a.windowSize);
        if (tx.next < tx.prefix) tx.next = tx.prefix;
        const auto count = seg::dataCount(d.job->size);
        d.pending = tx.prefix > count || (tx.next <= count && tx.next < tx.limit);
    }

    void onDone(uintptr_t token, comm::TxResult result) override
    {
        if (!token) return;
        for (auto& d : _pool) {
            if (d.token != token) continue;
            d.token = 0;
            if (d.job && !d.key.txn) {
                if (result == comm::TxResult::NotSent || d.tx.end) {
                    finish(d, result == comm::TxResult::Sent ? Error{} : Error::Aborted);
                    d = {};
                } else d.pending = true;
            } else if (d.job && result == comm::TxResult::NotSent) {
                retry(d);
            } else if (d.job && !d.job->write && !d.tx.end && d.tx.next &&
                       d.tx.next <= seg::dataCount(d.job->size) && d.tx.next < d.tx.limit) {
                d.pending = true;
            }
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

    void segment(Dialog& d, comm::Reader& reader)
    {
        seg::Header h{};
        if (!read(reader, h)) return fail(d, Error::Protocol);
        auto& rx = d.rx;
        if (rx.delivered) {
            if (h.seg == seg::Header::kEnd) d.reply = Reply::Ack;
            return;
        }
        if (!h.seg) {
            seg::Begin begin{};
            if (!read(reader, begin) || !seg::fits(begin.size)) return fail(d, Error::Protocol);
            if (!rx.active) {
                if (!_receiver) return fail(d, Error::NotSupported);
                rx.size = begin.size;
                rx.buffer = _receiver->acquire(d.key, rx.size);
                rx.active = true;
                if (rx.size > rx.buffer.capacity || (rx.size && !rx.buffer.data))
                    return fail(d, Error::Overflow);
            } else if (begin.size != rx.size) return fail(d, Error::Protocol);
        } else if (!rx.active) {
            return fail(d, Error::Protocol);
        } else if (h.seg == seg::Header::kEnd) {
            seg::End end{};
            if (!read(reader, end) || rx.next != seg::dataCount(rx.size) + 1u)
                return fail(d, Error::Protocol);
            if (end.crc != rx.crc.value()) return fail(d, Error::Crc);
            rx.delivered = true;
            if (d.key.txn) d.reply = Reply::Ack;
            release(d, {});
            if (!d.key.txn) d = {};
            return;
        } else {
            seg::Data data{};
            if (!read(reader, data) || h.seg > seg::dataCount(rx.size)) return fail(d, Error::Protocol);
            if (h.seg == rx.next && (_window || !d.key.txn)) {
                const auto n = length(rx.size, h.seg);
                std::memcpy(rx.buffer.data + (h.seg - 1u) * 6u, data.data, n);
                rx.crc.update(data.data, n);
                ++rx.next;
            }
        }
        d.life.start(_now, kIdle);
        if (d.key.txn) d.reply = Reply::Prefix;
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
        if (!d && data && (!h.txn || ownsTxn({this->_lower.address(), meta.peer}, h.txn))) {
            d = allocate(key);
            if (!d && h.txn && !_busy.txn) {
                _busy = key;
                schedule();
            }
        }
        if (!d) return;
        if (d->closed) {
            if (data && d->reason == Error{}) {
                if (h.type == Type::AppMsg && d->gotShort) d->reply = Reply::Ack;
                if (h.type == Type::CtrlMsg && d->rx.delivered) {
                    seg::Header segmentHeader{};
                    if (read(reader, segmentHeader) && segmentHeader.seg == seg::Header::kEnd)
                        d->reply = Reply::Ack;
                }
                schedule();
            }
            return;
        }
        if (h.type == Type::AppMsg) {
            if (!_uppers[h.id]) fail(*d, Error::NotSupported);
            else {
                const bool first = !d->gotShort;
                d->gotShort = true;
                if (!d->rx.active) d->reply = Reply::Ack;
                if (first) {
                    d->life.start(now, kIdle);
                    _uppers[h.id]->onReceive(key, reader, now);
                    if (reader.adapter().error() != bitsery::ReaderError::NoError)
                        fail(*d, Error::Protocol);
                }
            }
        } else if (id == CtrlId::Seg) {
            segment(*d, reader);
        } else if (id == CtrlId::Nack && h.txn) {
            Nack nack{};
            if (read(reader, nack) && nack.error >= Error::NotSupported && nack.error <= Error::Aborted)
                fail(*d, nack.error, false);
        } else if (id == CtrlId::Ack && h.txn && d->job) {
            ack::Header a{};
            if (!read(reader, a)) return;
            if (a.type == ack::Type::Ack && d->awaiting) finish(*d);
            if (a.type == ack::Type::SegAck) {
                ack::SegAck body{};
                if (read(reader, body)) prefix(*d, body);
            }
        }
        schedule();
    }

    Upper* _uppers[kKeys]{};
    Dialog _pool[Capacity]{};
    Jobs _jobs;
    Receiver* _receiver;
    Meta _busy{};
    bool _refusalTurn = false;
    uint16_t _window = 4;
    uintptr_t _serial = 0;
    Time _now = 0;
    uint8_t _cursorId = 0, _control = 0, _data = 0;
    bool _stopped = false;
};

} // namespace smcp::proto::msg
