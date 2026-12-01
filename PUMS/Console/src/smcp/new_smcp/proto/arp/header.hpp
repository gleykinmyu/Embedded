/**
 * @file new_smcp/proto/arp/header.hpp
 * @brief ARP — Req и Rep. Оба кадра широковещательные, формат один.
 *
 * ARP Header — 74 bits, MSB-first.
 * Req (0) и Rep (1). Значения Op 2–255 зарезервированы, раскладка та же.
 * Rsv при отправке — 0. При чтении значение отбрасывается и в объект не попадает.
 * Имя — поле того же Header, общее Name.
 *
 * +--------+------+------------------+
 * |   Op   | Rsv  | Name[8]          |
 * +--------+------+------------------+
 * |  8 bit | 2 bit| 64 bits          |
 * +--------+------+------------------+
 *
 * Кадр — Base и этот Header. 19 + 10 + 64 = 93 бита, CAN Data 64 бита, DLC 8.
 *
 *            CAN Extended ID (29 bits)
 * +--------------------+----------+--------+
 * | Base Header        | Op       | Rsv    |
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
 * Адрес узла читается из route.src.
 * Отсутствие ответа не означает, что имени нет в сети.
 */

#pragma once

#include <cstddef>
#include <cstdint>

#include "bitsery/custom/extensions.hpp"
#include "smcp/new_smcp/proto/base/header.hpp"
#include "smcp/new_smcp/proto/name.hpp"

namespace smcp::proto::arp {

enum class Op : uint8_t {
    Req = 0,
    Rep = 1,
};

struct Header {
    static constexpr size_t kOpBits = 8;
    static constexpr size_t kReservedBits = 2;
    /** Op и Rsv. Эта часть вместе с Base заполняет CAN ID. */
    static constexpr size_t kPrefixBits = kOpBits + kReservedBits;
    static constexpr size_t kBits = kPrefixBits + Name::kBits;
    static constexpr auto kId = base::Proto::Arp;

    Op op = Op::Req;
    Name name{};

    template <typename S>
    void serialize(S& s)
    {
        s.value1b(op);
        bitsery::custom::reservedBits<kReservedBits>(s);
        s.object(name);
    }
};

static_assert(Header::kPrefixBits == 10u);
static_assert(Header::kBits == 74u);
static_assert(base::Header::kBits + Header::kPrefixBits == CanLimits::kIdBits);

inline constexpr size_t kBits = Header::kBits;
inline constexpr size_t kFrameBits = base::Header::kBits + kBits;

static_assert(kBits == 74u);
static_assert(kBits == base::kPayloadBits);
static_assert(kFrameBits == 93u);
static_assert(kFrameBits == CanLimits::kFrameBits);
static_assert(CanLimits::dataBits(kFrameBits) == Name::kBits);
static_assert(CanLimits::dlc(kFrameBits) == 8u);

} // namespace smcp::proto::arp
