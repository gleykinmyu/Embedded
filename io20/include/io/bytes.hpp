#pragma once
#if defined(__AVR__) && (__cplusplus < 202002L || !__has_include(<span>))
#include <stddef.h>
#include <stdint.h>
namespace io {
// Minimal borrowed view for avr-libc and the freestanding update manager.
template<class T> class ByteView {
    T* ptr_;
    size_t size_;
public:
    constexpr ByteView(T* ptr=nullptr,size_t n=0):ptr_(ptr),size_(n){}
    constexpr T* data() const { return ptr_; }
    constexpr size_t size() const { return size_; }
    constexpr bool empty() const { return !size_; }
};
using ConstBytes=ByteView<const uint8_t>;
using Bytes=ByteView<uint8_t>;
}
#else
#include <cstdint>
#include <span>

namespace io {
using Bytes = std::span<std::uint8_t>;
using ConstBytes = std::span<const std::uint8_t>;
} // namespace io
#endif
