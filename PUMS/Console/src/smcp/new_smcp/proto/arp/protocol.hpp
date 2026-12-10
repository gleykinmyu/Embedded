/**
 * @file new_smcp/proto/arp/protocol.hpp
 * @brief ArpProtocol — лист над Base: поиск имени (Resolve) и ответ своим именем.
 *
 * Зависит от контракта Base (R5): порт Port<Proto::Arp>, base::Meta, события Up / Down.
 * Имя узла хранится ссылкой: им владеет узел, оно живёт дольше протокола.
 * Оба канала — Low (README); итог кадра состояние не меняет (R12), Done не привязан.
 *
 * Поиск — операция инициатора (R22), поисков сколько угодно. Канал Req за одну запись
 * пишет Req головного незапрошенного поиска и тем же кадром запрашивает остальные
 * незапрошенные поиски этого имени. Остались другие — канал запрашивается снова.
 * Срок идёт от записи Req (TxGrant::now): очередь Low может задержать кадр,
 * а ждать ответа на неотправленный запрос бессмысленно. Повторов Req нет.
 * Base отказал в записи Req — поиск Failed(NoAddress), разрешение получает следующий.
 *
 * Принимаются только широковещательные кадры с unicast-отправителем; Op 2–255,
 * битые кадры и пустое имя (все нули) отбрасываются. Rep завершает все ждущие
 * поиски имени, запрошенные и нет, и отдельно сообщается Listener-у.
 * Req своего имени запрашивает канал Rep; повторы склеивает канал (R21).
 * Пустое локальное имя — узел без имени: на Req не отвечает.
 *
 * Итоги поисков — только из tick (R2, R23). Base Down: поиски Failed(NoAddress),
 * незаписанные кадры снимаются. stop: поиски Failed(Stopped), каналы сняты,
 * приём и команды больше не действуют; кадр у транспорта доотправляется.
 * Порядок tick узла: транспорт, Base, ARP (R28). Разборка — сначала закрыть транспорт.
 */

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
class ArpProtocol : private base::IUpper {
    static_assert(comm::IsService<Base>::value, "ArpProtocol: Base is not a service");
    static_assert(std::is_same_v<typename Base::Meta, base::Meta>, "ArpProtocol: Base meta");
    static_assert(std::is_same_v<typename Base::Upper, base::IUpper>, "ArpProtocol: Base upper");
    static_assert(Base::kPayloadBits >= kBits, "ArpProtocol: ARP PDU does not fit");

public:
    /** timeoutMs — срок ожидания Rep от записи Req, общий для всех поисков; не 0. */
    ArpProtocol(Base& base, const Name& localName, IArpListener& listener, MISC::time_t timeoutMs) noexcept
        : _port(base, *this)
        , _name(localName)
        , _listener(listener)
        , _ops(timeoutMs)
    {
        assert(timeoutMs != 0u);
        _reqCh.bind<ArpProtocol, &ArpProtocol::writeReq>(*this, comm::Priority::Low);
        _repCh.bind<ArpProtocol, &ArpProtocol::writeRep>(*this, comm::Priority::Low);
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
        if (!_port.isReady()) {
            fail(op, Resolve::Error::NoAddress);
            return;
        }
        _port.request(_reqCh);
    }

    /** Снять поиск: Aborted на ближайшем tick. Свободная или чужая операция — ничего. */
    void cancel(Resolve& op) noexcept { (void)_ops.cancel(op); }

    /** Rep своим именем без запроса (например, когда NCP перешёл в Ready). */
    void announce() noexcept
    {
        if (!_stopped) {
            _port.request(_repCh);
        }
    }

    /** Таймауты поисков и доставка итогов. После tick Base (R28). */
    void tick(MISC::time_t now) noexcept { _ops.tick(now); }

    /** Окончательно: поиски Failed(Stopped) на tick, каналы сняты. */
    void stop() noexcept
    {
        _stopped = true;
        failAll(Resolve::Error::Stopped);
        _port.cancel(_reqCh);
        _port.cancel(_repCh);
    }

private:
    using Port = typename Base::template Port<base::Proto::Arp>;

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

    void send(comm::TxGrant& grant, Op op, const Name& name) noexcept
    {
        Header pdu{};
        pdu.op = op;
        pdu.name = name;
        _port.send(grant, base::Meta{base::addr_t::kBroadcast}, pdu);
    }

    void writeReq(comm::TxGrant& grant) noexcept
    {
        while (Resolve* op = _ops.nextQueued()) {
            send(grant, Op::Req, op->name);
            if (!grant.used()) {
                fail(*op, Resolve::Error::NoAddress);
                continue;
            }
            _ops.start(*op, grant.now());
            const Name& name = op->name;
            _ops.forEachQueued([&](Resolve& same) {
                if (sameName(same.name, name)) {
                    _ops.start(same, grant.now());
                }
                return false;
            });
            break;
        }
        if (_ops.nextQueued() != nullptr) {
            _port.request(_reqCh);
        }
    }

    void writeRep(comm::TxGrant& grant) noexcept
    {
        if (!isEmpty(_name)) {
            send(grant, Op::Rep, _name);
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
            if (sameName(pdu.name, _name) && _port.isReady()) {
                _port.request(_repCh);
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
        _listener.onRep(name, peer);
    }

    void onEvent(base::Event event) override
    {
        if (event != base::Event::Down) {
            return;
        }
        failAll(Resolve::Error::NoAddress);
        _port.cancel(_reqCh);
        _port.cancel(_repCh);
    }

    Port _port;
    const Name& _name;
    IArpListener& _listener;
    Ops _ops;
    comm::TxChannel _reqCh;
    comm::TxChannel _repCh;
    bool _stopped = false;
};

} // namespace smcp::proto::arp
