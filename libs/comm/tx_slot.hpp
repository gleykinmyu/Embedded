#pragma once

#include "comm/tx_channel.hpp"

namespace comm {

template <typename Buffer>
struct TxSlot {
    TxToken token{};
    Buffer buffer{};

    [[nodiscard]] bool isBusy() const noexcept { return token.channel != nullptr; }

    TxToken release() noexcept
    {
        TxToken result = token;
        token = {};
        return result;
    }
};

} // namespace comm
