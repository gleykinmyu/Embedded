#pragma once
#include <memory>
namespace task {
class Notify {
    void* _target = nullptr;
    void (*_call)(void*) noexcept = nullptr;

public:
    constexpr Notify() = default;
    // Copies of Notify borrow the same target. Keep it alive at a stable address.
    template<class T, void (T::*Method)() noexcept>
    static constexpr Notify bind(T& target) noexcept {
        Notify n;
        n._target = std::addressof(target);
        n._call = [](void* p) noexcept { (static_cast<T*>(p)->*Method)(); };
        return n;
    }
    void operator()() const noexcept {
        if (_call)
            _call(_target);
    }
};
} // namespace task
