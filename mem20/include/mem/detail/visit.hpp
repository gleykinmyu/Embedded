#pragma once

#include <type_traits>
#include <utility>

namespace mem::detail {

// A void callback continues. A bool callback returns true to stop.
template<class Fn, class... Args>
constexpr bool visit(Fn& fn, Args&&... args)
{
    using Result = decltype(fn(std::forward<Args>(args)...));
    static_assert(std::is_void_v<Result> || std::is_same_v<Result, bool>,
                  "Traversal callbacks must return void or bool (true stops iteration)");
    if constexpr (std::is_same_v<Result, bool>)
        return fn(std::forward<Args>(args)...);
    else {
        fn(std::forward<Args>(args)...);
        return false;
    }
}

} // namespace mem::detail
