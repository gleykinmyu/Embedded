#pragma once
#include "transfer.hpp"

namespace io {

// Bound address. Adjacent segments in the same direction are contiguous;
// a direction change uses a repeated START. STOP ends the transaction.
class II2cDevice : public ITransfer {
private:
    Status doTransfer(Segments segments, misc::Millis timeoutMs) noexcept final {
        for (const auto& segment : segments)
            if (segment.isExchange())
                return Status::Unsupported;
        return doI2cTransfer(segments, timeoutMs);
    }
    virtual Status doI2cTransfer(Segments segments, misc::Millis timeoutMs) noexcept = 0;
};

} // namespace io
