#pragma once
#include <cstdint>
#include <variant>
#include "nexTypes.hpp"
#include "nexProtocol.hpp"

/**
 * Типы разобранных UART-кадров NIS: `msg::Status`, события **0x65**…, variant `Message`.
 * Парсинг — `Gateway::receive`; байты заголовка — поля `Header` / `Code`.
 */

namespace nex {
    namespace msg {

        /**
         * Ответ **status** — результат выполнения инструкции (байт кода 0x00…0x24 из протокола Nextion).
         */
        struct Status {
            /** Битовая маска кодов panel status (0x00…0x24); бит @a n = `1ull << code`. */
            using Mask = uint64_t;
            /** Длина кадра без `0xFF×3` (заголовок; NIS: 4 байта). */
            constexpr static uint16_t Length = 1;

            enum class Code : uint8_t {
                Invalid_Instruction = 0x00,
                Success        = 0x01,
                Invalid_CompId = 0x02,
                Invalid_PageId = 0x03,
                Invalid_PicId  = 0x04,
                Invalid_FontId = 0x05,
                Invalid_FileOperation = 0x06,
                Invalid_CRC    = 0x09,
                Invalid_BaudRate = 0x11,
                Invalid_Waveform_ID_Channel = 0x12,
                Invalid_VarName_Attr = 0x1A,
                Invalid_VarOperation = 0x1B,
                Failed_Assignment = 0x1C,
                Failed_Eeprom     = 0x1D,
                Invalid_QuantityOfParameters = 0x1E,
                Failed_IO_Operation     = 0x1F,
                Invalid_EscapeCharacter = 0x20,
                VarName_TooLong     = 0x23,
                Serial_Overflow     = 0x24,
                /** Синтетический отчёт MCU о завершении очередной команды (`tag_1`/`tag_2` — служебные поля). */
                AppError = 0xFB,
                Unrecognized_Header = 0xFF //Не существует в NIS
            };
            static constexpr uint8_t Success = uint8_t(Code::Success);
            static constexpr uint8_t Overflow = uint8_t(Code::Serial_Overflow);
            static constexpr bool isErrorHeader(uint8_t h) noexcept {
                return h <= Overflow && h != Success;
            }
            Code status = Code::Success;

            /** С шины — обычно не заполняются; зарезервированы для расширений MCU. */
            uint8_t tag_1 = 0u;
            uint16_t tag_2 = 0u;

            [[nodiscard]] constexpr bool isOK() const noexcept { return status == Code::Success; }

            [[nodiscard]] constexpr bool isAppError() const noexcept { return status == Code::AppError; }

            [[nodiscard]] static constexpr Mask maskBit(Code code) noexcept {
                const auto bit = static_cast<uint8_t>(code);
                return bit < 64u ? Mask{1} << bit : Mask{0};
            }

            /** Есть ли код `status` в битовой маске. */
            [[nodiscard]] constexpr bool codeInMask(Mask mask) const noexcept {
                if (mask == 0ull)
                    return false;
                return (mask & maskBit(status)) != 0ull;
            }
        };

        [[nodiscard]] constexpr bool operator==(const Status& a, const Status& b) noexcept
        {
            return a.status == b.status && a.tag_1 == b.tag_1 && a.tag_2 == b.tag_2;
        }

        [[nodiscard]] constexpr bool operator!=(const Status& a, const Status& b) noexcept
        {
            return !(a == b);
        }

        /** Ответ с числом (заголовок **0x71**, например после `get` числового атрибута). */
        struct getNumeric {
            constexpr static uint8_t Header = 0x71;
            /** Длина кадра без `0xFF×3` (заголовок + int32; NIS: 8 байт). */
            constexpr static uint16_t Length = 5;
            int32_t value;
        };

        /** Ответ со строкой (заголовок **0x70** — текстовое значение атрибута, длина не фиксирована). */
        struct getString {
            constexpr static uint8_t Header = 0x70;
            char chars[RxFrame::MAX_PAYLOAD + 1u]{};
            uint16_t length = 0;
        };

        /**
         * Событие касания по **comp**onent — страница, id компонента, press/release (кадр **0x65**).
         */
        struct evTouch {
            constexpr static uint8_t Header = 0x65;
            /** Длина кадра без `0xFF×3` (заголовок + page, id, event; NIS: 7 байт). */
            constexpr static uint16_t Length = 4;
            WireRoute route;
            TouchState state;
        };

        /**
         * Координаты касания по UART (NIS §7.21–7.22, `sendxy`): заголовок **0x67** (awake) или **0x68** (sleep).
         */
        struct evTouchXY {
            enum class Mode : uint8_t {
                Awake = 0x67,
                Sleep = 0x68,
            };
            /** Длина кадра без `0xFF×3` (заголовок + X, Y, event; NIS: 9 байт). */
            constexpr static uint16_t Length = 6;
            Mode mode;
            WirePoint pos{};
            TouchState state;
        };

        /** Смена страницы на дисплее (заголовок **0x66**, индекс страницы). */
        struct evPage {
            constexpr static uint8_t Header = 0x66;
            /** Длина кадра без `0xFF×3` (заголовок + page; NIS: 5 байт). */
            constexpr static uint16_t Length = 2;
            uint8_t page = 0u;
        };

        /** Системное событие дисплея (сон, готовность, SD-обновление и т.д.). */
        struct evSystem {
            enum class Code : uint8_t {
                AutoEnteredSleepMode = 0x86,
                AutoWakeFromSleep = 0x87,
                NextionReady = 0x88,
                StartMicroSdUpgrade = 0x89,
                StartupPreamble = 0xFA //Не существует в NIS
            };
            /** Длина кадра без `0xFF×3` для `0x86`…`0x89` (заголовок; NIS: 4 байта). */
            constexpr static uint16_t Length = 1;
            /** Кадр startup `0x00 0x00 0x00` без `0xFF×3` (NIS: 6 байт). */
            constexpr static uint8_t StartupByte = 0;
            constexpr static uint16_t StartupLength = 3;
            static constexpr bool startup(uint8_t h, uint16_t length) noexcept {
                return h == StartupByte && length == StartupLength;
            }
            Code code;
        };

        /**
         * Transparent Data Mode (NIS §1.16) и служебные события сессии приложения.
         * Коды `0xFD` / `0xFE` — заголовки кадров с дисплея; диапазон `0x01`…`0x7F` — внутренние (MCU).
         */
        struct evTransparent {
            enum class Code : uint8_t {
                // --- внутренние (MCU, не из `TranslateMessage`) ---
                // (добавлять по мере необходимости, например очередь / таймаут / отмена)

                /** NIS §1.16 — дисплей принял блок сырых данных. */
                BlockComplete = 0xFD,
                /** NIS §1.16 — дисплей готов принять блок сырых данных. */
                ReadyToReceive = 0xFE,
            };

            /** Длина кадра без `0xFF×3` (заголовок; NIS: 4 байта). */
            constexpr static uint16_t Length = 1;
            Code code;
        };

        struct UserPayload {
            static constexpr std::size_t Capacity =
                RxFrame::MAX_PAYLOAD <= 256u ? RxFrame::MAX_PAYLOAD - 1u : 255u;
            uint8_t length = 0;
            uint8_t data[Capacity]{};
        };

        struct evUser : UserPayload {
            static constexpr uint8_t Header = 0xa0u;
        };

        struct evUserComp : UserPayload {
            static constexpr uint8_t Header = 0xa1u;
            static constexpr uint8_t RouteLength = 2u;
            WireRoute route{};
        };

        /** Нет фиксированной длины кадра (`0x70` и неизвестный заголовок). */
        constexpr uint16_t kVariableLength = 0xFFFFu;

        [[nodiscard]] constexpr uint16_t payloadSize(uint16_t frameLen) noexcept {
            return (frameLen > 0u) ? static_cast<uint16_t>(frameLen - 1u) : 0u;
        }

        [[nodiscard]] constexpr uint16_t frameLength(uint8_t header) noexcept {
            switch (header) {
            case getNumeric::Header:
                return getNumeric::Length;
            case getString::Header:
                return kVariableLength;
            case evTouch::Header:
                return evTouch::Length;
            case static_cast<uint8_t>(evTouchXY::Mode::Awake):
            case static_cast<uint8_t>(evTouchXY::Mode::Sleep):
                return evTouchXY::Length;
            case evPage::Header:
                return evPage::Length;
            case static_cast<uint8_t>(evSystem::Code::AutoEnteredSleepMode):
            case static_cast<uint8_t>(evSystem::Code::AutoWakeFromSleep):
            case static_cast<uint8_t>(evSystem::Code::NextionReady):
            case static_cast<uint8_t>(evSystem::Code::StartMicroSdUpgrade):
                return evSystem::Length;
            case static_cast<uint8_t>(evTransparent::Code::BlockComplete):
            case static_cast<uint8_t>(evTransparent::Code::ReadyToReceive):
                return evTransparent::Length;
            default:
                if (header <= Status::Overflow)
                    return Status::Length;
                return kVariableLength;
            }
        }

        /** Закрытие MCU `MsgBox` по кнопке (внутреннее, не с UART). */
        struct evMsgBox {
            enum class Action : uint8_t {
                None = 0,
                Ok = 0x02,
                Yes = 0x03,
                No = 0x04,
                Cancel = 0x05,
            };

            /** Зарезервирован для `MsgBox::showError` (прочие `tag` — код вызывающего). */
            static constexpr uint8_t kTagError = 0xFFu;

            WireRoute route;
            uint8_t tag = 0u;
            Action action = Action::None;
        };

    } // namespace msg

    /** Разобранное входящее сообщение дисплея — один из типов в `msg::`. */
    using Message = std::variant<msg::Status,
        msg::getNumeric,
        msg::getString,
        msg::evTouch,
        msg::evTouchXY,
        msg::evPage,
        msg::evSystem,
        msg::evTransparent,
        msg::evMsgBox,
        msg::evUser,
        msg::evUserComp>;

inline const char* cstr(msg::Status::Code c) noexcept {
    switch (c) {
    case msg::Status::Code::Invalid_Instruction: return "Invalid_Instruction";
    case msg::Status::Code::Success: return "Success";
    case msg::Status::Code::Invalid_CompId: return "Invalid_CompId";
    case msg::Status::Code::Invalid_PageId: return "Invalid_PageId";
    case msg::Status::Code::Invalid_PicId: return "Invalid_PicId";
    case msg::Status::Code::Invalid_FontId: return "Invalid_FontId";
    case msg::Status::Code::Invalid_FileOperation: return "Invalid_FileOperation";
    case msg::Status::Code::Invalid_CRC: return "Invalid_CRC";
    case msg::Status::Code::Invalid_BaudRate: return "Invalid_BaudRate";
    case msg::Status::Code::Invalid_Waveform_ID_Channel: return "Invalid_Waveform_ID_Channel";
    case msg::Status::Code::Invalid_VarName_Attr: return "Invalid_VarName_Attr";
    case msg::Status::Code::Invalid_VarOperation: return "Invalid_VarOperation";
    case msg::Status::Code::Failed_Assignment: return "Failed_Assignment";
    case msg::Status::Code::Failed_Eeprom: return "Failed_Eeprom";
    case msg::Status::Code::Invalid_QuantityOfParameters: return "Invalid_QuantityOfParameters";
    case msg::Status::Code::Failed_IO_Operation: return "Failed_IO_Operation";
    case msg::Status::Code::Invalid_EscapeCharacter: return "Invalid_EscapeCharacter";
    case msg::Status::Code::VarName_TooLong: return "VarName_TooLong";
    case msg::Status::Code::Serial_Overflow: return "Serial_Overflow";
    case msg::Status::Code::AppError: return "AppError";
    case msg::Status::Code::Unrecognized_Header: return "Unrecognized_Header";
    default: return "?";
    }
}

} // namespace nex
