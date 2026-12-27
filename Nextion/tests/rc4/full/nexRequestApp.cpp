#include "nexRequestApp.hpp"

namespace nex {

bool Application::resumeReadsAfterSync() noexcept {
    if (_session.hasQueued() || !_gateway.isTxIdle() || !_stream.isOpen())
        return false;
    auto* const requests = requestHooks();
    if (requests == nullptr)
        return false;
    _gateway.resetReceive();
    requests->resync();
    _statusMayBePending = false;
    return true;
}

bool Application::requestAttribute(const detail::AttributeRead& request) noexcept {
    if (&request.owner != this || (request.component && !request.component->canAccess()))
        return false;
    const bool numeric = request.kind == detail::ReadKind::Numeric;
    const cmd::Get command = numeric ? cmd::Get::numeric(request.target) : cmd::Get::string(request.target);
    const auto kind = numeric ? Transaction::Kind::GetNumeric : Transaction::Kind::GetString;
    Transaction tx{command, request.route, request.tag, kind};
    if (request.mirror) {
        tx.bindMirror(*request.mirror);
        tx.revision = request.mirror->revision;
    }
    return submit(tx);
}

} // namespace nex
