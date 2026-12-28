#include "nexSysVars.hpp"
#include "nexApplication.hpp"

namespace nex {

SysVarBase::SysVarBase(Application& app, const Literal& sysName, uint8_t routeTag) noexcept
    : name(sysName)
    , tag(routeTag)
    , _app(app)
{}

detail::AttributeRead SysVarBase::readRequest() const noexcept {
    return {target(), WireRoute::sysVar(), tag, detail::ReadKind::Numeric, _app};
}

void SysVarBase::reportInvalidValue() const noexcept {
    _app.reportStatus(appErrorFrom(Command::Status::InvalidFields), WireRoute::sysVar());
}

bool SysVarBase::enqueueBkcmd(BkCmd mode) const noexcept {
    const cmd::assign::Numeric command(target(), wire::toWire(mode));
    Transaction tx{command, WireRoute::sysVar(), tag, Transaction::Kind::Command, msg::kAwaitingNone};
    tx.revision = static_cast<uint32_t>(mode);
    return _app.enqueue(tx);
}

AttrRef SysVarBase::target() const noexcept {
    return AttrRef{kEmptyLiteral, name};
}

void SysVarBase::enqueueTransaction(
    const Command& cmd, Transaction::Kind kind, msg::Status::Mask awaiting_status) const noexcept {
    _app.enqueue(
        Transaction{cmd, WireRoute::sysVar(), tag, kind, awaiting_status});
}

void enqueueSysVarNumericAssign(Application& app, const Literal& sysName, int32_t value) noexcept {
    const AttrRef target{kEmptyLiteral, sysName};
    app.enqueue(Transaction{cmd::assign::Numeric(target, value), WireRoute::sysVar(), 0u,
        Transaction::Kind::Command, msg::kAwaitingNone});
}

} // namespace nex
