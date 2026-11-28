/**
 * @file comm/tx_slot.hpp
 * @brief comm::TxSlot — физический кадр и ссылка на TxJob.
 *
 * Buffer принадлежит слоту. TxJob не принадлежит: его хранит инициатор до onTxDone.
 * release снимает только связь с задачей, не аппаратный ресурс.
 * Занятость слота — это job != nullptr.
 */

#pragma once

namespace comm {

class TxJob;

template <typename Buffer>
struct TxSlot {
    TxJob* job = nullptr;
    Buffer buffer{};

    [[nodiscard]] bool isBusy() const noexcept { return job != nullptr; }

    TxJob* release() noexcept
    {
        TxJob * result = job;
        job = nullptr;
        return result;
    }
};

} // namespace comm
