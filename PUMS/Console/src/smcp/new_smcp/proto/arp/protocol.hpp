#pragma once

#include <cassert>
#include <cstring>
#include <type_traits>

#include "comm/contract.hpp"
#include "comm/timed_job.hpp"
#include "comm/tx_channel.hpp"
#include "ms_timer.hpp"
#include "smcp/new_smcp/proto/arp/header.hpp"
#include "smcp/new_smcp/proto/arp/resolve.hpp"
#include "smcp/new_smcp/proto/base/service.hpp"

namespace smcp::proto::arp {

template <typename Base>
class ArpProtocol : private comm::Proto<Base, Header::kId> {
    static_assert(comm::IsService<Base>::value, "ArpProtocol: Base is not a service");
    static_assert(std::is_same_v<typename Base::Meta, base::Meta>, "ArpProtocol: Base meta");
    static_assert(Base::kPayloadBits >= kBits, "ArpProtocol: ARP PDU does not fit");

public:
    /** timeoutMs — срок ожидания Rep от записи Req, общий для всех поисков; не 0. */
    ArpProtocol(Base& base, const Name& localName, IArpListener& listener, MISC::time_t timeoutMs) noexcept
        : comm::Proto<Base, Header::kId>(base)
        , _name(localName)
        , _listener(listener)
        , _ops(timeoutMs)
    {
        assert(timeoutMs != 0u);
    }

    ArpProtocol(const ArpProtocol&) = delete;
    ArpProtocol& operator=(const ArpProtocol&) = delete;

    /** Найти op.name. Итог — op.owner->onDone, не раньше tick. Занятая операция — assert. */
    void resolve(Resolve& op) noexcept
    {
        assert(!op.isBusy());
        if (!_ops.submit(op)) {
            return;
        }
        op._address = base::addr_t::kNone;
        op._error = Resolve::Error::None;
        if (_stopped) {
            fail(op, Resolve::Error::Stopped);
            return;
        }
        if (!this->_lower.isReady()) {
            fail(op, Resolve::Error::NoAddress);
            return;
        }
        this->require(comm::Priority::Low);
    }

    /** Снять поиск: Aborted на ближайшем tick. Свободная или чужая операция — ничего. */
    void cancel(Resolve& op) noexcept
    {
        (void)_ops.cancel(op);
        schedule();
    }

    /** Rep своим именем без запроса (например, когда NCP перешёл в Ready). */
    void announce() noexcept
    {
        if (!_stopped) {
            _reply = true;
            this->require(comm::Priority::Low);
        }
    }

    /** Таймауты поисков и доставка итогов. После tick Base (R28). */
    void tick(MISC::time_t now) noexcept { _ops.tick(now); }

    /** Окончательно: поиски Failed(Stopped) на tick, запрос передачи снят. */
    void stop() noexcept
    {
        _stopped = true;
        failAll(Resolve::Error::Stopped);
        _reply = false;
        comm::TxChannel::cancel();
    }

private:
    struct Ops : comm::TimedJobList<Resolve> {
        using comm::TimedJobList<Resolve>::TimedJobList;
        using comm::TimedJobList<Resolve>::start;
        using comm::JobList<Resolve>::finish;
        using comm::JobList<Resolve>::nextQueued;
        using comm::JobList<Resolve>::forEachQueued;
        using comm::JobList<Resolve>::forEachActive;
    };

    [[nodiscard]] static bool sameName(const Name& a, const Name& b) noexcept
    {
        return std::memcmp(a.text, b.text, kNodeNameLen) == 0;
    }

    [[nodiscard]] static bool isEmpty(const Name& name) noexcept
    {
        static const Name kEmpty{};
        return sameName(name, kEmpty);
    }

    void fail(Resolve& op, Resolve::Error error) noexcept
    {
        op._error = error;
        _ops.finish(op, Resolve::Status::Failed);
    }

    void failAll(Resolve::Error error) noexcept
    {
        while (Resolve* op = _ops.nextQueued()) {
            fail(*op, error);
        }
        _ops.forEachActive([&](Resolve& op) {
            fail(op, error);
            return false;
        });
    }

    bool broadcast(Op op, const Name& name) noexcept
    {
        Header pdu{};
        pdu.op = op;
        pdu.name = name;
        return this->send(base::Meta{base::addr_t::kBroadcast}, pdu);
    }

    void schedule() noexcept
    {
        if (_reply || _ops.nextQueued()) this->require(comm::Priority::Low);
        else comm::TxChannel::cancel();
    }

    void onWrite(MISC::time_t now) noexcept override
    {
        if (_reply && (_preferReply || !_ops.nextQueued())) {
            _reply = !isEmpty(_name) && this->_lower.isReady() && !broadcast(Op::Rep, _name);
            _preferReply = false;
        } else {
            writeReq(now);
            _preferReply = true;
        }
        schedule();
    }

    void writeReq(MISC::time_t now) noexcept
    {
        while (Resolve* op = _ops.nextQueued()) {
            if (!broadcast(Op::Req, op->name)) {
                if (this->_lower.isReady()) return;
                fail(*op, Resolve::Error::NoAddress);
                continue;
            }
            _ops.start(*op, now);
            const Name& name = op->name;
            _ops.forEachQueued([&](Resolve& same) {
                if (sameName(same.name, name)) {
                    _ops.start(same, now);
                }
                return false;
            });
            break;
        }
    }

    void onReceive(const base::Meta& meta, comm::Reader& reader, MISC::time_t) override
    {
        if (_stopped || !meta.broadcast || !meta.peer.isUnicast()) {
            return;
        }
        Header pdu{};
        reader.object(pdu);
        if (reader.adapter().error() != bitsery::ReaderError::NoError || isEmpty(pdu.name)) {
            return;
        }
        switch (pdu.op) {
        case Op::Req:
            if (sameName(pdu.name, _name) && this->_lower.isReady()) {
                _reply = true;
                this->require(comm::Priority::Low);
            }
            break;
        case Op::Rep:
            onRep(pdu.name, meta.peer);
            break;
        default:
            break;
        }
    }

    void onRep(const Name& name, base::addr_t peer) noexcept
    {
        const auto match = [&](const Resolve& op) { return sameName(op.name, name); };
        const auto found = [&](Resolve& op) {
            op._address = peer;
            _ops.finish(op, Resolve::Status::Ok);
        };
        _ops.forEachQueued([&](Resolve& op) {
            if (match(op)) {
                found(op);
            }
            return false;
        });
        _ops.forEachActive([&](Resolve& op) {
            if (match(op)) {
                found(op);
            }
            return false;
        });
        schedule();
        _listener.onRep(name, peer);
    }

    void onEvent(base::Event event) override
    {
        if (event != base::Event::Down) {
            return;
        }
        failAll(Resolve::Error::NoAddress);
        _reply = false;
        comm::TxChannel::cancel();
    }

    const Name& _name;
    IArpListener& _listener;
    Ops _ops;
    bool _reply = false;
    bool _preferReply = true;
    bool _stopped = false;
};

} // namespace smcp::proto::arp
