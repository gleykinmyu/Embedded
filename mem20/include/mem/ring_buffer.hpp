#pragma once
#include "detail/buffer.hpp"

namespace mem {
template<class T, std::size_t N, class Mode = Local>
using RingBuffer = detail::Buffer<T, N, Mode, false>;
}
