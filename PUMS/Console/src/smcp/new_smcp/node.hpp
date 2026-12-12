#pragma once

#include <cstddef>

#include "ms_timer.hpp"
#include "proto/ncp/protocol.hpp"
#include "proto/fault/protocol.hpp"
#include "proto/msg/protocol.hpp"
#include "smcp/new_smcp/proto/arp/protocol.hpp"
#include "smcp/new_smcp/proto/base/protocol.hpp"
#include "smcp/new_smcp/proto/hb/protocol.hpp"

namespace smcp::proto {

template <typename Transport, std::size_t HbCapacity = 4, std::size_t Dialogs = 4>
class Node {
public:
    using Base = BaseProtocol<Transport>;
    using Ncp = ncp::NcpProtocol<Base>;
    using Fault = fault::FaultProtocol<Base>;
    using Message = msg::MessageProtocol<Base, Dialogs>;
    using Arp = arp::ArpProtocol<Base>;
    using Heart = hb::HbProtocol<Base, HbCapacity>;

    Node(Transport& transport, const Name& localName, arp::IArpListener& arpListener, hb::IHbListener& hbListener,
         MISC::time_t arpTimeoutMs, fault::Listener* errors = nullptr,
         msg::Receiver* receiver = nullptr, bool announce = false) noexcept
        : _transport(transport)
        , _announce(announce)
        , base(transport)
        , ncp(base)
        , fault(base, localName, errors)
        , message(base, receiver)
        , arp(base, localName, arpListener, arpTimeoutMs)
        , heart(base, hbListener)
    {}

    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    void tick(MISC::time_t now)
    {
        if (_busy) return;
        _busy = true;
        _transport.tick(now);
        ncp.tick(now);
        base.tick(now);
        if (_announce && !_ready && base.isReady()) arp.announce();
        _ready = base.isReady();
        arp.tick(now);
        heart.tick(now);
        message.tick(now);
        _busy = false;
    }

    void stop() noexcept
    {
        ncp.stop();
        fault.stop();
        message.stop();
        arp.stop();
        heart.stop();
    }

private:
    Transport& _transport;
    bool _announce, _ready = false, _busy = false;

public:
    Base base;
    Ncp ncp;
    Fault fault;
    Message message;
    Arp arp;
    Heart heart;
};

} // namespace smcp::proto
