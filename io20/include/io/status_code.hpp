#pragma once
#include <stdint.h>

namespace io {
enum class Status : uint8_t {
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
} // namespace io
