/**
 * @file new_smcp/node.hpp
 * @brief smcp::proto::Node — сборка стека SMCP над транспортом: Base, ARP, HeartBeat.
 *
 * Узел владеет протоколами по значению и строится снизу вверх (R16); транспорт и
 * Listener-ы принадлежат приложению и живут дольше узла. Предварительных объявлений
 * типов нет: вниз — шаблоны, вверх — интерфейсы (R20).
 *
 * Шаг — tick(now): транспорт, Base, ARP, HeartBeat (R28).
 * Управление адресом (Control) узел отдаёт наружу: позже его заберёт NCP (R17).
 * Разборка: stop(), затем приложение закрывает транспорт, затем уничтожает узел —
 * каналы в полёте получают итог до уничтожения своих владельцев (R28).
 */

#pragma once

#include <cstddef>

#include "ms_timer.hpp"
#include "smcp/new_smcp/proto/arp/protocol.hpp"
#include "smcp/new_smcp/proto/base/protocol.hpp"
#include "smcp/new_smcp/proto/hb/protocol.hpp"

namespace smcp::proto {

template <typename Transport, std::size_t HbCapacity = 4>
class Node {
public:
    using Base = BaseProtocol<Transport>;
    using Arp = arp::ArpProtocol<Base>;
    using Heart = hb::HbProtocol<Base, HbCapacity>;

    Node(Transport& transport, const Name& localName, arp::IArpListener& arpListener, hb::IHbListener& hbListener,
         MISC::time_t arpTimeoutMs) noexcept
        : _transport(transport)
        , base(transport)
        , control(base)
        , arp(base, localName, arpListener, arpTimeoutMs)
        , heart(base, hbListener)
    {}

    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    void tick(MISC::time_t now)
    {
        _transport.tick(now);
        base.tick(now);
        arp.tick(now);
        heart.tick(now);
    }

    void stop() noexcept
    {
        arp.stop();
        heart.stop();
    }

private:
    Transport& _transport;

public:
    Base base;
    typename Base::Control control;
    Arp arp;
    Heart heart;
};

} // namespace smcp::proto
