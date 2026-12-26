#pragma once
#include <cstdint>
#include <misc/result.hpp>

namespace io {
enum class Status : std::uint8_t {
    Ok,
    EndOfStream,
    WouldBlock,
    Timeout,
    NotOpen,
    NotReady,
    InvalidArgument,
    OutOfRange,
    AccessDenied,
    NoSpace,
    IoError,
    DataError,
    Overflow,
    Unsupported
};

template<class T>
using Result = misc::Result<T, Status>;
} // namespace io
