#pragma once

#include "core/nexMessages.hpp"
#include "core/nexTimeout.hpp"

namespace nex::detail {

/** Чтение занимает голову общей FIFO от начала передачи до результата. */
class RequestHooks {
public:
    enum class Reply : uint8_t { Unmatched, Value, PanelError };

    virtual ~RequestHooks() = default;
    [[nodiscard]] virtual bool blocked() const noexcept = 0;
    virtual void finish(bool replyMayArriveLater) noexcept = 0;
    virtual void resync() noexcept = 0;
    [[nodiscard]] virtual bool pollDeadline(std::uint32_t now, std::uint32_t timeout) noexcept = 0;
    [[nodiscard]] virtual Reply classify(const Message& message, bool text,
        msg::Status::Mask allowedStatus) const noexcept = 0;
};

} // namespace nex::detail
