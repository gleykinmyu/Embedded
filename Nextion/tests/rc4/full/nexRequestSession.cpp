#include "nexRequestSession.hpp"

namespace nex::detail {

void RequestSession::finish(bool replyMayArriveLater) noexcept {
    deadline_.stop();
    blocked_ = blocked_ || replyMayArriveLater;
}

void RequestSession::resync() noexcept {
    deadline_.stop();
    blocked_ = false;
}

bool RequestSession::pollDeadline(std::uint32_t now, std::uint32_t timeout) noexcept {
    deadline_.startOnce(now, timeout);
    return deadline_.timedOut(now);
}

RequestHooks::Reply RequestSession::classify(
    const Message& message, bool text, msg::Status::Mask allowedStatus) const noexcept {
    if (blocked_)
        return Reply::Unmatched;
    if (const auto* status = std::get_if<msg::Status>(&message)) {
        if (!status->isOK() && status->status != msg::Status::Code::Serial_Overflow
            && status->codeInMask(allowedStatus))
            return Reply::PanelError;
        return Reply::Unmatched;
    }
    const bool matches = text ? std::holds_alternative<msg::getString>(message)
                              : std::holds_alternative<msg::getNumeric>(message);
    return matches ? Reply::Value : Reply::Unmatched;
}

} // namespace nex::detail
