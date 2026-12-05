/**
 * @file comm/flag_guard.hpp
 * @brief comm::FlagGuard — однопоточный признак захвата для std::lock_guard.
 *
 * Это не mutex. FlagGuard не защищает от другого потока и от ISR:
 * lock/unlock только ставят булев признак повторного входа.
 * Временем захвата управляет std::lock_guard, не сам FlagGuard.
 */

#pragma once

#include <cassert>

namespace comm {

class FlagGuard {
public:
    FlagGuard() noexcept = default;

    FlagGuard(const FlagGuard&) = delete;
    FlagGuard& operator=(const FlagGuard&) = delete;

    [[nodiscard]] bool locked() const noexcept { return _locked; }

    void lock() noexcept
    {
        assert(!_locked);
        _locked = true;
    }

    void unlock() noexcept
    {
        assert(_locked);
        _locked = false;
    }

private:
    bool _locked = false;
};

} // namespace comm
