/**
 * @file new_smcp/proto/arp/protocol.hpp
 * @brief ArpProtocol — формат ARP и один поиск имени.
 *
 * Локальный адрес читается из Base. Имя задаёт владелец и живёт дольше протокола.
 * Resolve и Reply — внутренние операции со своими TxJob, не службы.
 * Любой корректный Rep завершает поиск с тем же именем и отдельно уведомляет Upper:
 * запрошенный и незапрошенный Rep на проводе не различаются.
 * Повторный Req своего имени не добавляет кадр, пока Rep ещё Queued.
 * Если Rep уже Active, один повтор ставится после onTxDone.
 * Поиск принимается только когда Req поставлен в транспорт.
 */

#pragma once

#include <cassert>
#include <cstring>

#include "bitsery/custom/serializer.hpp"
#include "comm/iservice.hpp"
#include "comm/protocol.hpp"
#include "ms_timer.hpp"
#include "smcp/new_smcp/proto/arp/header.hpp"

namespace smcp::proto::arp {

template <typename Lower, typename Upper>
class ArpProtocol : public comm::Protocol<Lower, Upper>, public comm::IService {
    using Link = comm::Protocol<Lower, Upper>;

public:
    ArpProtocol(comm::ServiceManager& manager, Lower& lower, Upper& upper, const Name& localName) noexcept
        : Link(lower, upper)
        , comm::IService(&manager)
        , _name(localName)
        , _resolve(*this)
        , _reply(*this)
    {}

    ~ArpProtocol() override { assert(!_resolve.job.isBusy() && !_reply.job.isBusy()); }

    const char* name() const noexcept override { return "arp"; }

    [[nodiscard]] bool isResolving() const noexcept { return _resolve.active; }

    /**
     * Ждать Rep не дольше timeout мс.
     * Второй поиск, нулевой срок, не-unicast адрес и занятый Req отклоняются.
     */
    bool resolve(const Name& query, MISC::time_t now, MISC::time_t timeout) noexcept
    {
        return _resolve.start(query, now, timeout);
    }

    void tick(MISC::time_t now) noexcept override { _resolve.tick(now); }

    void stop() noexcept override
    {
        comm::IService::stop();
        _resolve.stop();
        _reply.stop();
    }

    void onReceive(const base::Header& header, bitsery::custom::Reader& reader, MISC::time_t)
    {
        if (!header.route.isBroadcast()) {
            return;
        }
        Header arp{};
        reader.object(arp);
        if (reader.adapter().error() != bitsery::ReaderError::NoError || !known(arp.op)) {
            return;
        }
        if (!this->isRunning()) {
            return;
        }
        if (arp.op == Op::Req) {
            _reply.onRequest(arp.name);
            return;
        }
        _resolve.onReply(arp.name);
        this->upper().onResolved(header.route.src, arp.name);
    }

private:
    struct Resolve : comm::ITxJobOwner {
        ArpProtocol& host;
        comm::TxJob job;
        Name query{};
        Name pending{};
        MISC::MsTimer timer{};
        bool active = false;

        explicit Resolve(ArpProtocol& owner) noexcept
            : host(owner)
            , job(*this)
        {}

        bool start(const Name& name, MISC::time_t now, MISC::time_t timeout) noexcept
        {
            if (!host.isRunning() || active || timeout == 0u || !host.selfAddress().isUnicast() || job.isBusy()) {
                return false;
            }
            query = name;
            pending = name;
            active = true;
            timer.start(now, timeout);
            if (!host.requestTx(job)) {
                active = false;
                timer.stop();
                return false;
            }
            return true;
        }

        void tick(MISC::time_t now) noexcept
        {
            if (!active || !timer.timedOut(now)) {
                return;
            }
            active = false;
            timer.stop();
            cancel();
            host.upper().onResolveTimeout(query);
        }

        void onReply(const Name& name) noexcept
        {
            if (!active || std::memcmp(name.text, query.text, kNodeNameLen) != 0) {
                return;
            }
            active = false;
            timer.stop();
            cancel();
        }

        void stop() noexcept
        {
            active = false;
            timer.stop();
            cancel();
        }

        void onTxReady(comm::TxJob& tx) noexcept override { host.emit(tx, Op::Req, pending); }

        void onTxDone(comm::TxJob&) noexcept override {}

        void cancel() noexcept
        {
            if (job.status() == comm::Job::Status::Queued) {
                (void)host.cancelTx(job);
            }
        }
    };

    struct Reply : comm::ITxJobOwner {
        ArpProtocol& host;
        comm::TxJob job;
        Name pending{};
        bool again = false;

        explicit Reply(ArpProtocol& owner) noexcept
            : host(owner)
            , job(*this)
        {}

        void onRequest(const Name& name) noexcept
        {
            if (!host.selfAddress().isUnicast() || std::memcmp(name.text, host._name.text, kNodeNameLen) != 0) {
                return;
            }
            if (job.isBusy()) {
                if (job.status() == comm::Job::Status::Active) {
                    again = true;
                }
                return;
            }
            arm();
        }

        void stop() noexcept
        {
            again = false;
            if (job.status() == comm::Job::Status::Queued) {
                (void)host.cancelTx(job);
            }
        }

        void onTxReady(comm::TxJob& tx) noexcept override { host.emit(tx, Op::Rep, pending); }

        void onTxDone(comm::TxJob&) noexcept override
        {
            if (again && host.isRunning()) {
                again = false;
                arm();
            }
        }

        void arm() noexcept
        {
            if (!host.isRunning()) {
                return;
            }
            pending = host._name;
            if (!host.requestTx(job)) {
                again = false;
            }
        }
    };

    void emit(comm::TxJob& job, Op op, const Name& name)
    {
        Header pdu{};
        pdu.op = op;
        pdu.name = name;
        (void)this->lower().send(job, pdu, base::Params{base::addr_t::kBroadcast, base::Priority::Low});
    }

    [[nodiscard]] base::addr_t selfAddress() noexcept { return this->lower().address(); }

    static bool known(Op op) noexcept { return op == Op::Req || op == Op::Rep; }

    const Name& _name;
    Resolve _resolve;
    Reply _reply;
};

} // namespace smcp::proto::arp
