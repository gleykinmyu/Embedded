/**
 * @file new_smcp/proto/ncp/header.hpp
 * @brief NCP — проверка собственного адреса. Только формат кадра.
 *
 * NCP Header — 3 bits, MSB-first
 * Probe (0) и Occupied (1). Значения 2–7 зарезервированы, формат тот же.
 *
 *  2     0
 * +-------+
 * |  Op   |
 * +-------+
 * | 3 bit |
 * +-------+
 *
 * Кадр — 22 бита, DLC 0. После Op полей нет.
 * Семь младших бит CAN Extended ID протокол не занимает.
 *
 *            CAN Extended ID (29 bits), занято 22
 * <----------------------------------------------->
 * +-------------------+--------+------------------+
 * | Base Header       | Op     | 7 бит ID свободны|
 * | 19 bits           | 3 bits |                  |
 * +-------------------+--------+------------------+
 *
 * CAN Data нет.
 *
 * Адрес живёт в Base. Probe: route.src = None, route.dst = проверяемый адрес.
 * Occupied: route.src = держатель, route.dst = Broadcast.
 * Такой Probe не является unicast-маршрутом.
 * Молчание сети не доказывает, что адрес свободен. Одинаковые Probe
 * не содержат признака, по которому можно выбрать победителя.
 */

#pragma once

#include <cstddef>
#include <cstdint>

#include "bitsery/custom/extensions.hpp"
#include "smcp/new_smcp/proto/base/header.hpp"

namespace smcp::proto::ncp {

enum class Op : uint8_t {
    Probe = 0,
    Occupied = 1,
};

struct Header {
    static constexpr size_t kOpBits = 3;
    static constexpr size_t kBits = kOpBits;
    static constexpr uint8_t kOpMax = static_cast<uint8_t>((1u << kOpBits) - 1u);
    static constexpr auto kId = base::Proto::Ncp;

    Op op = Op::Probe;

    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::putBits<kOpBits>(s, op);
    }
};

static_assert(base::kPayloadBits >= Header::kBits);
static_assert(Header::kBits == 3u);
static_assert(Header::kOpMax == 7u);

inline constexpr size_t kFrameBits = base::Header::kBits + Header::kBits;

static_assert(kFrameBits == 22u);
static_assert(kFrameBits <= CanLimits::kIdBits);
static_assert(CanLimits::dlc(kFrameBits) == 0u);

} // namespace smcp::proto::ncp
