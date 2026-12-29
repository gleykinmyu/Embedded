#pragma once
#include "detail/buffer.hpp"

namespace mem {
template<class T, std::size_t N, class Mode = Local>
using BipBuffer = detail::Buffer<T, N, Mode, true>;
}
