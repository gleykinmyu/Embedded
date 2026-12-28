#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include "../nexConfig.hpp"

/** Кадры UART до семантики NIS: `RxFrame` / `TxFrame`, терминатор `0xFF×3` (NIS §16). */

namespace nex {

    /** Физический уровень кадра: байт-терминатор и массив `0xFF×3` (NIS §16). */
    namespace Physical {
        static constexpr uint8_t TERM_BYTE = 0xFF;
        static constexpr uint16_t TERM_COUNT = 3;
        /** Суффикс инструкции Nextion: 0xFF×3 (NIS §16). */
        inline constexpr uint8_t FRAME_TERMINATORS[TERM_COUNT] = { TERM_BYTE, TERM_BYTE, TERM_BYTE };
    }

    /**
     * **R**eceive **frame** — один принятый кадр от дисплея.
     * `length` — заголовок + payload, без `0xFF×3`.
     */
    struct RxFrame {
        static_assert(NEX_RX_MAX_PAYLOAD >= 5u && NEX_RX_MAX_PAYLOAD <= 65533u,
            "NEX_RX_MAX_PAYLOAD must fit RxFrame and the largest fixed reply");
        static constexpr uint16_t MAX_PAYLOAD = NEX_RX_MAX_PAYLOAD;
        uint8_t header = 0;
        uint8_t payload[MAX_PAYLOAD] = {};
        uint16_t length = 0;
    };

    /**
     * **T**ransmit **frame** — буфер исходящего кадра к дисплею.
     * `length` — только полезная нагрузка (`serialize` ≤ `MAX_PAYLOAD`); `TxFramer` дописывает `0xFF×3`.
     */
    struct TxFrame {
        static_assert(NEX_TX_MAX_PAYLOAD >= 64 && NEX_TX_MAX_PAYLOAD <= 65532);
        static constexpr uint16_t MAX_PAYLOAD = NEX_TX_MAX_PAYLOAD;
        uint8_t payload[MAX_PAYLOAD + Physical::TERM_COUNT]{};
        uint16_t length = 0;
    };

} // namespace nex
