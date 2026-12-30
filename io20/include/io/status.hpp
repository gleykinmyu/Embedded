#pragma once
#include <cstdint>
#include "status_code.hpp"
#include <misc/result.hpp>

namespace io {
template<class T>
using Result = misc::Result<T, Status>;
} // namespace io
