#pragma once

#include <optional>
#include "nexMessages.hpp"
#include "nexTimeout.hpp"

#include "nexTransport.hpp"

namespace nex {
class Gateway;
struct Transaction;

namespace detail {
/** A service uses the same FIFO head and owns RX while it is active. */
class ServiceHooks {
public:
    enum class Outcome : uint8_t { Pending, Success, Timeout, Transport, Protocol };
    virtual ~ServiceHooks() = default;
    virtual bool blocked() const noexcept = 0;
    virtual bool accepts(const Transaction& tx) const noexcept = 0;
    virtual Outcome step(const Transaction& tx, Gateway& gateway, wire::Port& stream,
        std::uint32_t now, std::uint32_t timeout, std::optional<Message>& event) noexcept = 0;
    virtual void finish(const Transaction& tx, bool uncertain) noexcept = 0;
    virtual void resync() noexcept = 0;
};

} // namespace detail
} // namespace nex
