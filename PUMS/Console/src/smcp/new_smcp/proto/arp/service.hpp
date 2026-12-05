/**
 * @file new_smcp/proto/arp/service.hpp
 * @brief ArpService — ответ на своё имя и один поиск.
 *
 * Протокол только приносит кадр. Решение, таймер и TxJob живут здесь.
 * Rep широковещательный: пока задача ответа Queued, повторный Req того же
 * имени нового кадра не добавляет. Если Rep уже Active, один повтор
 * ставится после onTxDone.
 * Входящий Rep и завершает поиск с тем же именем, и уведомляет получателя:
 * запрошенный и незапрошенный Rep на проводе не различаются.
 *
 * Одновременно ищется одно имя. Адрес в кадре — снимок на момент постановки
 * задачи, а не значение Identity в onTxReady.
 */

#pragma once

#include <cassert>
#include <cstring>

#include "comm/tx_job.hpp"
#include "ms_timer.hpp"
#include "smcp/new_smcp/proto/arp/protocol.hpp"

namespace smcp::proto::arp {

/** Имя и адрес, которыми отвечает узел. Владелец — снаружи службы. */
struct Identity {
    base::addr_t address{};
    Name name{};
};

template <typename Lower, typename Upper>
class ArpService : public comm::ITxJobOwner {
    using Proto = ArpProtocol<Lower, ArpService>;

public:
    ArpService(Proto& proto, const Identity& self, Upper& upper) noexcept
        : _proto(proto)
        , _self(self)
        , _upper(upper)
        , _reqJob(*this)
        , _repJob(*this)
    {}

    ~ArpService() { assert(!_reqJob.isBusy() && !_repJob.isBusy()); }

    [[nodiscard]] bool seeking() const noexcept { return _seeking; }
    [[nodiscard]] bool repBusy() const noexcept { return _repJob.isBusy(); }

    /** Ждать Rep с этим именем не дольше timeout мс. Второй поиск не ставится. */
    bool resolve(const Name& name, MISC::time_t now, MISC::time_t timeout) noexcept
    {
        if (_seeking || timeout == 0u || !_self.address.isUnicast()) {
            return false;
        }
        _query = name;
        _seeking = true;
        _timer.start(now, timeout);
        if (_reqJob.isBusy()) {
            return true;
        }
        _reqName = name;
        _reqRoute = base::Route{base::addr_t::kBroadcast, _self.address};
        (void)_proto.requestTx(_reqJob);
        return true;
    }

    void tick(MISC::time_t now) noexcept
    {
        if (!_seeking || !_timer.timedOut(now)) {
            return;
        }
        _seeking = false;
        _timer.stop();
        if (_reqJob.status() == comm::Job::Status::Queued) {
            (void)_proto.cancelTx(_reqJob);
        }
        _upper.onResolveTimeout(_query);
    }

    void onReceive(const base::Header& header, const Header& arp)
    {
        if (arp.op == Op::Req) {
            replyTo(arp.name);
            return;
        }
        if (_seeking && same(arp.name, _query)) {
            _seeking = false;
            _timer.stop();
        }
        _upper.onResolved(header.route.src, arp.name);
    }

private:
    void onTxReady(comm::TxJob& job) noexcept override
    {
        if (&job == &_reqJob) {
            (void)_proto.send(job, _reqRoute, Op::Req, _reqName);
            return;
        }
        if (&job == &_repJob) {
            (void)_proto.send(job, _repRoute, Op::Rep, _repName);
        }
    }

    void onTxDone(comm::TxJob& job) noexcept override
    {
        if (&job == &_repJob && _repAgain) {
            _repAgain = false;
            armRep();
        }
    }

    void replyTo(const Name& name) noexcept
    {
        if (!_self.address.isUnicast() || !same(name, _self.name)) {
            return;
        }
        if (_repJob.isBusy()) {
            if (_repJob.status() == comm::Job::Status::Active) {
                _repAgain = true;
            }
            return;
        }
        armRep();
    }

    void armRep() noexcept
    {
        _repName = _self.name;
        _repRoute = base::Route{base::addr_t::kBroadcast, _self.address};
        if (!_proto.requestTx(_repJob)) {
            _repAgain = false;
        }
    }

    static bool same(const Name& a, const Name& b) noexcept
    {
        return std::memcmp(a.text, b.text, kNodeNameLen) == 0;
    }

    Proto& _proto;
    const Identity& _self;
    Upper& _upper;
    comm::TxJob _reqJob;
    comm::TxJob _repJob;
    Name _reqName{};
    Name _repName{};
    Name _query{};
    base::Route _reqRoute{};
    base::Route _repRoute{};
    MISC::MsTimer _timer{};
    bool _seeking = false;
    bool _repAgain = false;
};

} // namespace smcp::proto::arp
