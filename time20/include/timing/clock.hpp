#pragma once

#include <timing/timestamp.hpp>

namespace timing {

class IClock {
public:
    virtual ~IClock() = default;
    [[nodiscard]] virtual Timestamp now() const noexcept = 0;
};

class IAdjustableClock : public IClock {
public:
    [[nodiscard]] virtual bool set(Timestamp timestamp) noexcept = 0;
};

class NullClock final : public IClock {
public:
    [[nodiscard]] Timestamp now() const noexcept override { return kUnknownTime; }
};

} // namespace timing
