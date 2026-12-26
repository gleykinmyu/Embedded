#pragma once
#include <type_traits>
#include <utility>

namespace misc {

// The operation defines which values remain meaningful on failure
// (for example, the number of bytes already transferred).
template<class T, class StatusT>
struct [[nodiscard]] Result {
    static_assert(std::is_enum_v<StatusT>);

    StatusT status;
    T value;

    constexpr Result(StatusT s, T v) noexcept(std::is_nothrow_move_constructible_v<T>)
        : status{s}, value(std::move(v)) {}

    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return status == StatusT::Ok;
    }
};

} // namespace misc
