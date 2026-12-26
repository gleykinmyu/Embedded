#pragma once
#include <timing/timeout.hpp>

namespace nex {
// Source compatibility for existing users of the low-level protocol API.
using MsTimer = timing::Timeout;
} // namespace nex
