/**
 * @file new_smcp/proto/arp/protocol.hpp
 * @brief ArpProtocol — формат Req и Rep.
 *
 * Состояние узла, сравнение имён и TxJob здесь не живут.
 * Отправка вызывается из onTxReady владельца задачи.
 * Разобранный кадр целиком передаётся в Upper::onReceive.
 */

#pragma once

#include "bitsery/custom/serializer.hpp"
#include "comm/frame.hpp"
#include "comm/protocol.hpp"
#include "smcp/new_smcp/proto/arp/header.hpp"

namespace smcp::proto::arp {

template <typename Lower, typename Upper>
class ArpProtocol : public comm::Protocol<Lower, Upper> {
    using Base = comm::Protocol<Lower, Upper>;

public:
    ArpProtocol(Lower& lower, Upper& upper) noexcept
        : Base(lower, upper)
    {}

    /**
     * Req или Rep. route — широковещательный, имя живо до возврата.
     * Вызов — из onTxReady этой задачи.
     */
    bool send(comm::TxJob& job, const base::Route& route, Op op, const Name& name)
    {
        if (!route.isBroadcast() || !known(op)) {
            return false;
        }
        base::Header header{};
        header.prio = base::Priority::Low;
        header.route = route;
        header.proto = base::Proto::Arp;
        Header arp{};
        arp.op = op;
        arp.name = name;
        return this->lower().send(job, arp, header);
    }

    /** Широковещательный кадр с известным Op и полным именем. */
    void onReceive(const base::Header& header, bitsery::custom::Reader& reader)
    {
        if (!header.route.isBroadcast()) {
            return;
        }
        Header arp{};
        reader.object(arp);
        if (reader.adapter().error() != bitsery::ReaderError::NoError || !known(arp.op)) {
            return;
        }
        this->upper().onReceive(header, arp);
    }

private:
    static bool known(Op op) noexcept { return op == Op::Req || op == Op::Rep; }
};

} // namespace smcp::proto::arp
