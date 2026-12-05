/**
 * @file new_smcp/proto/can.hpp
 * @brief Битовый бюджет классического CAN. Это ограничение формата, не драйвер.
 *
 * Кадр — 93 бита, сумма пределов, а не буфер, до которого поля дополняют.
 *
 * +---------------------------+---------------------------+
 * | CAN Extended ID           | CAN Data                  |
 * +---------------------------+---------------------------+
 * | 29 bit                    | до 64 bit, DLC 0–8        |
 * +---------------------------+---------------------------+
 *
 * DLC считает только биты после 29-го. Неполный последний байт занимает целый DLC.
 * Это не выравнивание между полями протокола.
 */

#pragma once

#include <cstddef>

namespace smcp::proto {

struct CanLimits {
    static constexpr size_t kIdBits = 29;
    static constexpr size_t kDataMax = 8;
    static constexpr size_t kDataBits = kDataMax * 8;
    static constexpr size_t kFrameBits = kIdBits + kDataBits;

    /** Биты, которые попадают в CAN Data. Всё, что левее, остаётся в ID. */
    [[nodiscard]] static constexpr size_t dataBits(size_t frameBits) noexcept
    {
        return frameBits > kIdBits ? frameBits - kIdBits : 0u;
    }

    /**
     * DLC, которым кадр занимает шину. Хвост последнего байта может быть короче
     * восьми бит: это граница CAN Data, а не вставленное между полями выравнивание.
     */
    [[nodiscard]] static constexpr size_t dlc(size_t frameBits) noexcept
    {
        return (dataBits(frameBits) + 7u) / 8u;
    }
};

static_assert(CanLimits::kFrameBits == 93u);
static_assert(CanLimits::dlc(0u) == 0u);
static_assert(CanLimits::dlc(CanLimits::kIdBits) == 0u);
static_assert(CanLimits::dlc(CanLimits::kFrameBits) == CanLimits::kDataMax);

} // namespace smcp::proto
