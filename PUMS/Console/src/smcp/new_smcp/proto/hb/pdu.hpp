/**
 * @file new_smcp/proto/hb/pdu.hpp
 * @brief HeartBeat — кадры соединения. Автомата и таймеров здесь нет.
 *
 * HeartBeat Header — 10 bits, MSB-first
 * Op 0–6 ниже. Op 7 зарезервирован: после Header полей нет.
 * Rsv при отправке — 0. При чтении значение отбрасывается и в объект не попадает.
 *
 * +-------+----------+
 * |  Op   | Reserved |
 * +-------+----------+
 * | 3 bit | 7 bits   |
 * +-------+----------+
 *
 *            CAN Extended ID (29 bits)
 * +--------------------+-------+----------+
 * | Base Header        | Op    | Reserved |
 * | 19 bits            | 3 bit | 7 bits   |
 * +--------------------+-------+----------+
 *
 * conn — uint16, байты little-endian. Он начинается с первого байта CAN Data
 * и в идентификатор не входит.
 *
 * Op = Connect (0). Header + Connect — 53 бита, CAN Data 24 бита, DLC 3
 *
 * +----------------+----------+
 * | conn           | periodMs |
 * | 16 bits, LE    | 8 bits   |
 * +----------------+----------+
 *
 * Op = ConnectAck (1), Busy (2), Disconnect (5), DisconnectAck (6).
 * Header + Conn — 45 бит, CAN Data 16 бит, DLC 2. Формат общий.
 *
 * +----------------+
 * | conn           |
 * | 16 bits, LE    |
 * +----------------+
 *
 * Op = Ping (3), Pong (4). Header + Ping — 53 бита, CAN Data 24 бита, DLC 3.
 *
 * +----------------+----------+
 * | conn           | seq      |
 * | 16 bits, LE    | 8 bits   |
 * +----------------+----------+
 *
 * Op 7 — 29 бит, DLC 0.
 *
 * periodMs — миллисекунды, предлагает master в Connect.
 * conn не меняется у повторного Connect и меняется у нового запроса.
 * seq Ping возвращается в Pong без изменения.
 * Предварительный период для будущих проверок — 25 мс.
 * Три пропущенных кадра — 75 мс; предел 100 мс оставляет запас на обслуживание.
 */

#pragma once

#include <cstddef>
#include <cstdint>

#include "bitsery/custom/extensions.hpp"
#include "smcp/new_smcp/proto/base/header.hpp"

namespace smcp::proto::hb {

inline constexpr uint8_t kDefaultPeriodMs = 25;
inline constexpr uint8_t kMissLimit = 3;

enum class Op : uint8_t {
    Connect = 0,
    ConnectAck = 1,
    Busy = 2,
    Ping = 3,
    Pong = 4,
    Disconnect = 5,
    DisconnectAck = 6,
};

struct Header {
    static constexpr size_t kOpBits = 3;
    static constexpr size_t kReservedBits = 7;
    static constexpr size_t kBits = kOpBits + kReservedBits;
    static constexpr uint8_t kOpMax = static_cast<uint8_t>((1u << kOpBits) - 1u);

    Op op = Op::Connect;

    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::putBits<kOpBits>(s, op);
        bitsery::custom::reservedBits<kReservedBits>(s);
    }
};

static_assert(Header::kBits == 10u);
static_assert(Header::kOpMax == 7u);
static_assert(static_cast<uint8_t>(Op::Connect) == 0u);
static_assert(static_cast<uint8_t>(Op::ConnectAck) == 1u);
static_assert(static_cast<uint8_t>(Op::Busy) == 2u);
static_assert(static_cast<uint8_t>(Op::Ping) == 3u);
static_assert(static_cast<uint8_t>(Op::Pong) == 4u);
static_assert(static_cast<uint8_t>(Op::Disconnect) == 5u);
static_assert(static_cast<uint8_t>(Op::DisconnectAck) == 6u);
static_assert(base::Header::kBits + Header::kBits == CanLimits::kIdBits);

/** Идентификатор соединения. Общее тело четырёх операций без дополнительных полей. */
struct Conn {
    static constexpr size_t kBits = 16;

    uint16_t conn = 0;

    template <typename S>
    void serialize(S& s)
    {
        s.value2b(conn);
    }
};

static_assert(Conn::kBits == 16u);

struct Connect {
    static constexpr size_t kPeriodBits = 8;
    static constexpr size_t kBits = Conn::kBits + kPeriodBits;

    Conn conn{};
    uint8_t periodMs = kDefaultPeriodMs;

    template <typename S>
    void serialize(S& s)
    {
        s.object(conn);
        s.value1b(periodMs);
    }
};

static_assert(Connect::kBits == 24u);

/** Проверка связи. Ping и Pong сериализуются этой структурой. */
struct Ping {
    static constexpr size_t kSeqBits = 8;
    static constexpr size_t kBits = Conn::kBits + kSeqBits;

    Conn conn{};
    uint8_t seq = 0;

    template <typename S>
    void serialize(S& s)
    {
        s.object(conn);
        s.value1b(seq);
    }
};

static_assert(Ping::kBits == 24u);

inline constexpr size_t kConnectBodyBits = Header::kBits + Connect::kBits;
inline constexpr size_t kConnBodyBits = Header::kBits + Conn::kBits;
inline constexpr size_t kPingBodyBits = Header::kBits + Ping::kBits;

static_assert(base::kPayloadBits >= kConnectBodyBits);
static_assert(kConnectBodyBits == 34u);
static_assert(kConnBodyBits == 26u);
static_assert(kPingBodyBits == 34u);
static_assert(kMissLimit == 3u);

inline constexpr size_t kConnectFrameBits = base::Header::kBits + kConnectBodyBits;
inline constexpr size_t kConnFrameBits = base::Header::kBits + kConnBodyBits;
inline constexpr size_t kPingFrameBits = base::Header::kBits + kPingBodyBits;
inline constexpr size_t kReservedFrameBits = base::Header::kBits + Header::kBits;

static_assert(kConnectFrameBits == 53u);
static_assert(kConnFrameBits == 45u);
static_assert(kPingFrameBits == 53u);
static_assert(kReservedFrameBits == CanLimits::kIdBits);
static_assert(CanLimits::dataBits(kConnectFrameBits) == Connect::kBits);
static_assert(CanLimits::dataBits(kConnFrameBits) == Conn::kBits);
static_assert(CanLimits::dataBits(kPingFrameBits) == Ping::kBits);
static_assert(CanLimits::dataBits(kReservedFrameBits) == 0u);
static_assert(CanLimits::dlc(kConnectFrameBits) == 3u);
static_assert(CanLimits::dlc(kConnFrameBits) == 2u);
static_assert(CanLimits::dlc(kPingFrameBits) == 3u);
static_assert(CanLimits::dlc(kReservedFrameBits) == 0u);

} // namespace smcp::proto::hb
