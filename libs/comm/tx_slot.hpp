/**
 * @file comm/tx_slot.hpp
 * @brief comm::TxSlot — аппаратный слот драйвера: буфер кадра и ссылка на канал.
 *
 * Buffer принадлежит слоту. Канал не принадлежит: его хранит отправитель.
 * release снимает только связь с каналом, не аппаратный ресурс.
 * Занятость слота — это channel != nullptr.
 */

#pragma once

namespace comm {

class TxChannel;

template <typename Buffer>
struct TxSlot {
    TxChannel* channel = nullptr;
    Buffer buffer{};

    [[nodiscard]] bool isBusy() const noexcept { return channel != nullptr; }

    TxChannel* release() noexcept
    {
        TxChannel* result = channel;
        channel = nullptr;
        return result;
    }
};

} // namespace comm
