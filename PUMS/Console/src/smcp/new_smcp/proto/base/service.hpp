/**
 * @file new_smcp/proto/base/service.hpp
 * @brief Контракт сервиса Base: метаданные, события (R5, R13, R25).
 *
 * Протоколы над Base зависят от этого контракта, а не от BaseProtocol.
 * Бюджет кадра — base::kPayloadBits из header.hpp.
 */

#pragma once

#include <cstdint>

#include "comm/proto.hpp"
#include "smcp/new_smcp/proto/base/header.hpp"

namespace smcp::proto::base {

/**
 * Передача: используется только peer — unicast или Broadcast.
 * Приём: peer = route.src; broadcast и forMe — признаки route.dst.
 * Base кадры по адресу не фильтрует: кадр не этому узлу приходит с forMe = false.
 */
struct Meta {
    addr_t peer;
    bool broadcast = false;
    bool forMe = true;
};

/** Up — передача возможна: линк поднят, адрес unicast, передача разрешена. Down — нет. */
enum class Event : uint8_t {
    Up,
    Down,
    OwnSource, // only delivered to NCP
};

} // namespace smcp::proto::base
