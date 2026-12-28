#pragma once

#include "core/nexRequestHooks.hpp"

namespace nex::detail {

/** Контекст единственного ожидаемого значения. Элемент операции хранит общая FIFO. */
class RequestSession final : public RequestHooks {
public:
    [[nodiscard]] bool blocked() const noexcept override { return blocked_; }
    void finish(bool replyMayArriveLater) noexcept override;
    void resync() noexcept override;
    [[nodiscard]] bool pollDeadline(std::uint32_t now, std::uint32_t timeout) noexcept override;
    [[nodiscard]] Reply classify(const Message& message, bool text,
        msg::Status::Mask allowedStatus) const noexcept override;

private:
    timing::Timeout deadline_{};
    bool blocked_ = false;
};

} // namespace nex::detail
