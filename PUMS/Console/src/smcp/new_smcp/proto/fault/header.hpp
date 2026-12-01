/**
 * @file new_smcp/proto/fault/header.hpp
 * @brief Fault — одно широковещательное сообщение о сетевой ошибке.
 *
 * Fault Header — 10 bits, MSB-first
 * detail — код сетевой ошибки. Других вариантов кадра нет.
 * Rsv при отправке — 0. При чтении значение отбрасывается и в объект не попадает.
 *
 * +----------+------+
 * |  Detail  | Rsv  |
 * +----------+------+
 * |  8 bit   | 2 bit|
 * +----------+------+
 *
 * Кадр — Header и Name. 19 + 10 + 64 = 93 бита, CAN Data 64 бита, DLC 8.
 *
 *            CAN Extended ID (29 bits)
 * +--------------------+----------+--------+
 * | Base Header        | Detail   | Rsv    |
 * | 19 bits            | 8 bits   | 2 bits |
 * +--------------------+----------+--------+
 *
 *             CAN Data (64 bits)
 * +----------------------------------------+
 * | Name[8]                                |
 * | 64 bits                                |
 * +----------------------------------------+
 *
 * Имя начинается сразу после 29-го бита и от CAN ID не зависит.
 * Реакцию на код выбирает получатель. Общего закрытия всех соединений нет.
 */

#pragma once

#include <cstddef>
#include <cstdint>

#include "bitsery/custom/extensions.hpp"
#include "smcp/new_smcp/proto/base/header.hpp"
#include "smcp/new_smcp/proto/name.hpp"

namespace smcp::proto::fault {

struct Header {
    static constexpr size_t kDetailBits = 8;
    static constexpr size_t kReservedBits = 2;
    static constexpr size_t kBits = kDetailBits + kReservedBits;
    static constexpr auto kId = base::Proto::Fault;

    uint8_t detail = 0;

    template <typename S>
    void serialize(S& s)
    {
        s.value1b(detail);
        bitsery::custom::reservedBits<kReservedBits>(s);
    }
};

static_assert(Header::kBits == 10u);
static_assert(base::Header::kBits + Header::kBits == CanLimits::kIdBits);

inline constexpr size_t kBits = Header::kBits + Name::kBits;
inline constexpr size_t kFrameBits = base::Header::kBits + kBits;

static_assert(kBits == 74u);
static_assert(kBits == base::kPayloadBits);
static_assert(kFrameBits == 93u);
static_assert(kFrameBits == CanLimits::kFrameBits);
static_assert(CanLimits::dataBits(kFrameBits) == Name::kBits);
static_assert(CanLimits::dlc(kFrameBits) == 8u);

} // namespace smcp::proto::fault
