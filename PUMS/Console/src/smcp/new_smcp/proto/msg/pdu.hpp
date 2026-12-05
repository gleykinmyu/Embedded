/**
 * @file new_smcp/proto/msg/pdu.hpp
 * @brief Служебные варианты Message. Разновидность задаёт поле, а не DLC.
 *
 * Base 19 + Message Header 10 = 29 бит. Это весь CAN Extended ID.
 * Тело начинается с первого байта CAN Data. Между полями выравнивания нет.
 *
 * CtrlId: Ack 0, Nack 1, Seg 2. Значения 3–7 зарезервированы.
 *
 * Ack Header — 8 bits. Целый байт, не битовое поле шириной 1.
 *
 * +--------+
 * |  Type  |
 * +--------+
 * |  8 bit |
 * +--------+
 *
 * Type = Ack (0). После заголовка полей нет.
 * Кадр 37 бит, CAN Data 8 бит, DLC 1.
 *
 *            CAN Extended ID (29 bits)
 * <------------------------------------------>
 * +-------------------+----------------------+
 * | Base Header       | Message Header       |
 * | 19 bits           | txn, type=0, id=0    |
 * +-------------------+----------------------+
 *
 *                 CAN Data, 8 бит, DLC 1
 * <------------------------------------------>
 * +-------------------+
 * | Type = Ack        |
 * | 8 bits            |
 * +-------------------+
 *
 * Type = SegAck (1). nextSeg и windowSize — uint16, байты little-endian.
 * Кадр 69 бит, CAN Data 40 бит, DLC 5. 40 бит занимают пять байт целиком.
 *
 * +--------+----------------+----------------+
 * |  Type  | nextSeg        | windowSize     |
 * +--------+----------------+----------------+
 * |  8 bit | 16 bit, LE     | 16 bit, LE     |
 * +--------+----------------+----------------+
 *
 * windowEnd считает конец окна в uint32: сумма uint16 может не поместиться.
 * windowSize = 0 не разрешает следующие Data.
 * Обычный Ack завершает одну передачу. Прикладную операцию он не подтверждает.
 *
 * Nack — 8 bits. Кадр 37 бит, CAN Data 8 бит, DLC 1.
 * Раскладка CAN та же, что у обычного Ack: id = 1, в Data один байт кода.
 * Значение 0 зарезервировано и кодом ошибки не является.
 * Принудительное завершение диалога — Error::Aborted. Ответа на Nack нет.
 *
 * +---------+
 * |  Error  |
 * +---------+
 * |  8 bit  |
 * +---------+
 *
 * Seg Header — 16 bits, uint16 little-endian.
 * 0x0000 Begin, 0x0001…0xFFFE Data, 0xFFFF End.
 * Отдельных идентификаторов у Begin, Data и End нет.
 *
 * +------------------+
 * | Segment number   |
 * +------------------+
 * | 16 bit, LE       |
 * +------------------+
 *
 * Begin. size — точный размер блока, uint32 little-endian.
 * Кадр 77 бит, CAN Data 48 бит, DLC 6.
 *
 *            CAN Extended ID (29 bits)
 * <------------------------------------------>
 * +-------------------+----------------------+
 * | Base Header       | Message Header       |
 * | 19 bits           | txn, type=0, id=2    |
 * +-------------------+----------------------+
 *
 *                 CAN Data, 48 бит, DLC 6
 * <------------------------------------------>
 * +-------------------+----------------------+
 * | Segment number    | size                 |
 * | 16 bit, LE        | 32 bit, LE           |
 * | 0x0000            |                      |
 * +-------------------+----------------------+
 *
 * Data. Шесть байт, длина в поток не пишется. Хвост последнего Data — нули.
 * Кадр 93 бита, CAN Data 64 бита, DLC 8.
 *
 * +-------------------+----------------------+
 * | Segment number    | Data[6]              |
 * | 16 bit, LE        | 48 bit               |
 * | 0x0001…0xFFFE     |                      |
 * +-------------------+----------------------+
 *
 * End. crc — CRC32 полезного блока, uint32 little-endian.
 * Кадр 77 бит, CAN Data 48 бит, DLC 6. Поля длины нет.
 * Нули дополнения последнего Data в CRC не входят.
 *
 * +-------------------+----------------------+
 * | Segment number    | crc                  |
 * | 16 bit, LE        | 32 bit, LE           |
 * | 0xFFFF            |                      |
 * +-------------------+----------------------+
 *
 * AppMsg. Тело задаёт вышестоящий протокол: 0–64 бита, кадр 29–93 бита, DLC 0–8.
 * В этом файле формата прикладного тела нет.
 */

#pragma once

#include <cstddef>
#include <cstdint>

#include "bitsery/custom/extensions.hpp"
#include "smcp/new_smcp/proto/msg/header.hpp"

namespace smcp::proto::msg {

enum class CtrlId : uint8_t {
    Ack = 0,
    Nack = 1,
    Seg = 2,
};

static_assert(static_cast<uint8_t>(CtrlId::Seg) <= Header::kIdMax);

namespace ack {

enum class Type : uint8_t {
    Ack = 0,
    SegAck = 1,
};

struct Header {
    static constexpr CtrlId kId = CtrlId::Ack;
    static constexpr size_t kTypeBits = 8;
    static constexpr size_t kBits = kTypeBits;

    Type type = Type::Ack;

    template <typename S>
    void serialize(S& s)
    {
        s.value1b(type);
    }
};

static_assert(Header::kBits == 8u);
static_assert(Header::kBits <= kPayloadBits);

/** Успешное завершение одной передачи. Прикладную операцию не подтверждает. */
struct Ack {
    static constexpr size_t kBits = 0;

    template <typename S>
    void serialize(S&)
    {
    }
};

static_assert(Ack::kBits == 0u);

/**
 * Принятый префикс блока и окно дальше.
 * Разрешены Data с номерами nextSeg … nextSeg+windowSize-1.
 * Номера меньше nextSeg уже приняты. windowSize = 0 окно не открывает.
 */
struct SegAck {
    static constexpr size_t kNextBits = 16;
    static constexpr size_t kWindowBits = 16;
    static constexpr size_t kBits = kNextBits + kWindowBits;

    uint16_t nextSeg = 0;
    uint16_t windowSize = 0;

    template <typename S>
    void serialize(S& s)
    {
        s.value2b(nextSeg);
        s.value2b(windowSize);
    }
};

static_assert(SegAck::kBits == 32u);
static_assert(Header::kBits + SegAck::kBits == 40u);
static_assert(Header::kBits + SegAck::kBits <= kPayloadBits);

/** Конец окна, не включая его. Сумма не считается в uint16. */
[[nodiscard]] constexpr uint32_t windowEnd(uint16_t nextSeg, uint16_t windowSize) noexcept
{
    return uint32_t{nextSeg} + windowSize;
}

static_assert(windowEnd(4u, 3u) == 7u);
static_assert(windowEnd(4u, 0u) == 4u);
static_assert(windowEnd(0xFFFFu, 1u) == 0x10000u);

} // namespace ack

inline constexpr size_t kAckFrameBits = kPrefixBits + ack::Header::kBits + ack::Ack::kBits;
inline constexpr size_t kSegAckFrameBits = kPrefixBits + ack::Header::kBits + ack::SegAck::kBits;

static_assert(kAckFrameBits == 37u);
static_assert(kSegAckFrameBits == 69u);
static_assert(CanLimits::dlc(kAckFrameBits) == 1u);
static_assert(CanLimits::dlc(kSegAckFrameBits) == 5u);

struct Nack {
    static constexpr CtrlId kId = CtrlId::Nack;
    static constexpr size_t kErrorBits = 8;
    static constexpr size_t kBits = kErrorBits;

    /** Транспортный отказ. Прикладные ошибки сюда не входят. */
    enum class Error : uint8_t {
        NotSupported = 1,
        Busy,
        Timeout,
        Overflow,
        Crc,
        Protocol,
        Aborted,
    };

    Error error = Error::NotSupported;

    template <typename S>
    void serialize(S& s)
    {
        s.value1b(error);
    }
};

static_assert(static_cast<uint8_t>(Nack::Error::NotSupported) == 1u);
static_assert(static_cast<uint8_t>(Nack::Error::Busy) == 2u);
static_assert(static_cast<uint8_t>(Nack::Error::Timeout) == 3u);
static_assert(static_cast<uint8_t>(Nack::Error::Overflow) == 4u);
static_assert(static_cast<uint8_t>(Nack::Error::Crc) == 5u);
static_assert(static_cast<uint8_t>(Nack::Error::Protocol) == 6u);
static_assert(static_cast<uint8_t>(Nack::Error::Aborted) == 7u);
static_assert(Nack::kBits == 8u);
static_assert(Nack::kBits <= kPayloadBits);

inline constexpr size_t kNackFrameBits = kPrefixBits + Nack::kBits;

static_assert(kNackFrameBits == 37u);
static_assert(CanLimits::dlc(kNackFrameBits) == 1u);

namespace seg {

struct Header {
    static constexpr CtrlId kId = CtrlId::Seg;
    static constexpr size_t kNumberBits = 16;
    static constexpr size_t kBits = kNumberBits;
    static constexpr uint16_t kBegin = 0x0000;
    static constexpr uint16_t kEnd = 0xFFFF;

    uint16_t seg = kBegin;

    [[nodiscard]] bool isBegin() const noexcept { return seg == kBegin; }
    [[nodiscard]] bool isEnd() const noexcept { return seg == kEnd; }

    template <typename S>
    void serialize(S& s)
    {
        s.value2b(seg);
    }
};

static_assert(smcp::proto::msg::kPayloadBits >= Header::kBits);

inline constexpr size_t kPayloadBits = smcp::proto::msg::kPayloadBits - Header::kBits;

static_assert(kPayloadBits == 48u);
static_assert(kPayloadBits % 8u == 0u);

inline constexpr size_t kDataMax = kPayloadBits / 8u;

static_assert(kDataMax == 6u);

struct Begin {
    static constexpr size_t kSizeBits = 32;
    static constexpr size_t kBits = kSizeBits;

    uint32_t size = 0;

    template <typename S>
    void serialize(S& s)
    {
        s.value4b(size);
    }
};

struct Data {
    static constexpr size_t kBits = kDataMax * 8u;

    uint8_t data[kDataMax]{};

    template <typename S>
    void serialize(S& s)
    {
        s.container1b(data);
    }
};

struct End {
    static constexpr size_t kCrcBits = 32;
    static constexpr size_t kBits = kCrcBits;

    uint32_t crc = 0;

    template <typename S>
    void serialize(S& s)
    {
        s.value4b(crc);
    }
};

static_assert(Begin::kBits <= kPayloadBits);
static_assert(Data::kBits == kPayloadBits);
static_assert(End::kBits <= kPayloadBits);

inline constexpr uint32_t kCountMax = static_cast<uint32_t>(Header::kEnd) - 1u;
inline constexpr uint32_t kMessageSizeMax = kCountMax * static_cast<uint32_t>(kDataMax);

static_assert(kCountMax == 65534u);
static_assert(kMessageSizeMax == 393204u);
static_assert(static_cast<uint64_t>(kCountMax) * kDataMax == kMessageSizeMax);

/** Блок помещается в 0x0001…0xFFFE пакетов Data. Ноль — пустой блок, он помещается. */
[[nodiscard]] constexpr bool fits(uint32_t size) noexcept
{
    return size <= kMessageSizeMax;
}

/**
 * Число пакетов Data. Begin и End в это число не входят.
 * 0 означает пустой блок только вместе с fits(size). Иначе размер отвергнут.
 */
[[nodiscard]] constexpr uint32_t dataCount(uint32_t size) noexcept
{
    if (size == 0u || size > kMessageSizeMax) {
        return 0u;
    }
    return static_cast<uint32_t>((static_cast<uint64_t>(size) + (kDataMax - 1u)) / kDataMax);
}

/** Действительные байты последнего Data. 0, если Data нет или размер не помещается. */
[[nodiscard]] constexpr uint32_t lastLen(uint32_t size) noexcept
{
    if (size == 0u || size > kMessageSizeMax) {
        return 0u;
    }
    return (size - 1u) % static_cast<uint32_t>(kDataMax) + 1u;
}

/** Нули в конце последнего Data. Полный последний пакет даёт 0. */
[[nodiscard]] constexpr uint32_t padBytes(uint32_t size) noexcept
{
    if (size == 0u || size > kMessageSizeMax) {
        return 0u;
    }
    return static_cast<uint32_t>(kDataMax) - lastLen(size);
}

/** Длина сообщения по числу Data и длине последнего. Вне диапазона — 0. */
[[nodiscard]] constexpr uint32_t messageSize(uint32_t count, uint32_t last) noexcept
{
    if (count == 0u) {
        return 0u;
    }
    if (count > kCountMax || last == 0u || last > kDataMax) {
        return 0u;
    }
    return static_cast<uint32_t>((static_cast<uint64_t>(count) - 1u) * kDataMax + last);
}

static_assert(dataCount(0u) == 0u && fits(0u));
static_assert(dataCount(1u) == 1u && lastLen(1u) == 1u && padBytes(1u) == 5u);
static_assert(dataCount(6u) == 1u && lastLen(6u) == 6u && padBytes(6u) == 0u);
static_assert(dataCount(7u) == 2u && lastLen(7u) == 1u);
static_assert(dataCount(kMessageSizeMax) == kCountMax);
static_assert(lastLen(kMessageSizeMax) == kDataMax);
static_assert(!fits(kMessageSizeMax + 1u));
static_assert(dataCount(kMessageSizeMax + 1u) == 0u);
static_assert(dataCount(0xFFFFFFFFu) == 0u);
static_assert(messageSize(kCountMax, static_cast<uint32_t>(kDataMax)) == kMessageSizeMax);
static_assert(messageSize(kCountMax + 1u, 6u) == 0u);
static_assert(messageSize(1u, 0u) == 0u);

inline constexpr size_t kBeginFrameBits = kPrefixBits + Header::kBits + Begin::kBits;
inline constexpr size_t kDataFrameBits = kPrefixBits + Header::kBits + Data::kBits;
inline constexpr size_t kEndFrameBits = kPrefixBits + Header::kBits + End::kBits;

static_assert(kBeginFrameBits == 77u);
static_assert(kDataFrameBits == CanLimits::kFrameBits);
static_assert(kEndFrameBits == 77u);
static_assert(CanLimits::dataBits(kBeginFrameBits) == 48u);
static_assert(CanLimits::dataBits(kDataFrameBits) == 64u);
static_assert(CanLimits::dataBits(kEndFrameBits) == 48u);
static_assert(CanLimits::dlc(kBeginFrameBits) == 6u);
static_assert(CanLimits::dlc(kDataFrameBits) == 8u);
static_assert(CanLimits::dlc(kEndFrameBits) == 6u);

} // namespace seg

} // namespace smcp::proto::msg
