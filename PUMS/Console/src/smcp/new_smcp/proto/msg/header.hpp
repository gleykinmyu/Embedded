/**
 * @file new_smcp/proto/msg/header.hpp
 * @brief Заголовок Message. Вместе с Base это весь CAN Extended ID.
 *
 * Message Header — 10 bits, MSB-first
 *
 *  9           4 3  2     0
 * +-------------+-+-------+
 * |     txn     |T|  id   |
 * +-------------+-+-------+
 * |    6 bit    |1| 3 bit |
 * +-------------+-+-------+
 *
 * T = 0 — служебный кадр, id — его CtrlId.
 * T = 1 — кадр вышестоящего протокола, id задаёт тот протокол.
 * Message значения прикладных id не определяет. id 0–7.
 *
 *            CAN Extended ID (29 bits), занято 29
 * <---------------------------------------------->
 * +-------------------+--------------------------+
 * | Base Header       | Message Header           |
 * | 19 bits           | 10 bits                  |
 * +-------------------+--------------------------+
 *
 * CAN Data — тело выбранного варианта, до 64 бит, DLC 0–8.
 * Формат тела задаёт type и id. От DLC разбор не зависит.
 * MessageProtocol вкладывает Header и тело в Frame под ключом base::Proto::Message.
 * Этот заголовок сам по себе таким PDU не является.
 *
 * txn = 0 — сообщение вне транзакции, транспортного подтверждения нет.
 * Меньший адрес пары начинает txn = 1…kTxnMax/2.
 * Больший адрес начинает txn = kTxnMax/2+1…kTxnMax.
 * Диапазон называет инициатора диалога, а не отправителя данного кадра.
 * Ответ разворачивает Route и сохраняет txn исходного диалога.
 */

#pragma once

#include <cstddef>
#include <cstdint>

#include "bitsery/custom/extensions.hpp"
#include "smcp/new_smcp/proto/base/header.hpp"

namespace smcp::proto::msg {

using txn_t = uint8_t;

enum class Type : uint8_t {
    CtrlMsg = 0x00,
    AppMsg = 0x01,
};

struct Header {
    static constexpr size_t kTxnBits = 6;
    static constexpr size_t kTypeBits = 1;
    static constexpr size_t kIdBits = 3;
    static constexpr size_t kBits = kTxnBits + kTypeBits + kIdBits;
    static constexpr uint8_t kIdMax = static_cast<uint8_t>((1u << kIdBits) - 1u);

    txn_t txn = 0;
    Type type = Type::CtrlMsg;
    uint8_t id = 0;

    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::putBits<kTxnBits>(s, txn);
        bitsery::custom::putBits<kTypeBits>(s, type);
        bitsery::custom::putBits<kIdBits>(s, id);
    }
};

static_assert(base::kPayloadBits >= Header::kBits);
static_assert(Header::kBits == 10u);
static_assert(Header::kIdMax == 7u);

/** Base и Message Header. Это весь CAN Extended ID. */
inline constexpr size_t kPrefixBits = base::Header::kBits + Header::kBits;

/** Тело любого Message PDU: CAN Data, не хвост идентификатора. */
inline constexpr size_t kPayloadBits = CanLimits::kDataBits;

static_assert(kPrefixBits == CanLimits::kIdBits);
static_assert(kPayloadBits == 64u);
static_assert(kPrefixBits + kPayloadBits == CanLimits::kFrameBits);

inline constexpr txn_t kTxnMax = static_cast<txn_t>((1u << Header::kTxnBits) - 1u);
inline constexpr txn_t kTxnNone = 0;
inline constexpr txn_t kTxnLowFirst = 1;
inline constexpr txn_t kTxnLowLast = kTxnMax / 2;
inline constexpr txn_t kTxnHighFirst = static_cast<txn_t>(kTxnLowLast + 1u);
inline constexpr txn_t kTxnHighLast = kTxnMax;

static_assert(kTxnMax == 0x3Fu);
static_assert(kTxnLowLast == 31u);
static_assert(kTxnHighFirst == 32u);
static_assert(kTxnHighLast == kTxnMax);

/**
 * true, если txn входит в диапазон route.src относительно route.dst.
 * Ответный кадр несёт route.reverse() и тот же txn.
 */
[[nodiscard]] constexpr bool ownsTxn(base::Route route, txn_t txn) noexcept
{
    if (!route.isUnicast() || txn < kTxnLowFirst || txn > kTxnHighLast) {
        return false;
    }
    return (txn <= kTxnLowLast) == (route.src < route.dst);
}

static_assert(ownsTxn(base::Route{base::addr_t{0x10}, base::addr_t{0x01}}, kTxnLowFirst));
static_assert(ownsTxn(base::Route{base::addr_t{0x10}, base::addr_t{0x01}}, kTxnLowLast));
static_assert(!ownsTxn(base::Route{base::addr_t{0x10}, base::addr_t{0x01}}, kTxnHighFirst));
static_assert(!ownsTxn(base::Route{base::addr_t{0x10}, base::addr_t{0x01}}, kTxnNone));
static_assert(!ownsTxn(base::Route{base::addr_t{0x10}, base::addr_t{0x01}}, static_cast<txn_t>(kTxnMax + 1u)));
static_assert(!ownsTxn(base::Route{base::addr_t{0x10}, base::addr_t{0x01}}, txn_t{255}));
static_assert(ownsTxn(base::Route{base::addr_t{0x10}, base::addr_t{0x01}}.reverse(), kTxnHighFirst));
static_assert(ownsTxn(base::Route{base::addr_t{0x10}, base::addr_t{0x01}}.reverse(), kTxnMax));
static_assert(!ownsTxn(base::Route{base::addr_t{0x10}, base::addr_t{0x01}}.reverse(), kTxnLowFirst));
static_assert(!ownsTxn(base::Route{base::addr_t{0x01}, base::addr_t{0x01}}, kTxnLowFirst));
static_assert(!ownsTxn(base::Route{base::addr_t::kBroadcast, base::addr_t{0x01}}, kTxnLowFirst));
static_assert(!ownsTxn(base::Route{base::addr_t{0x10}, base::addr_t{0x80}}, kTxnLowFirst));

} // namespace smcp::proto::msg
