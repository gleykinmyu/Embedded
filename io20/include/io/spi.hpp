#pragma once
#include "transfer.hpp"

namespace io {

// One CS assertion across all segments. Reads clock out the device's
// configured dummy byte. Writes discard incoming bytes.
class ISpiDevice : public ITransfer {
public:
    [[nodiscard]] Status exchange(ConstBytes src, Bytes dst, misc::Millis timeoutMs) noexcept {
        return transfer({Transfer::exchange(src, dst)}, timeoutMs);
    }
    [[nodiscard]] Status exchange(Bytes inPlace, misc::Millis timeoutMs) noexcept {
        return exchange(inPlace, inPlace, timeoutMs);
    }
};

} // namespace io
