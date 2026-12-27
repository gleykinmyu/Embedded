#pragma once
#if defined(TASK20_DESKTOP) == defined(TASK20_FREERTOS)
#error "Select exactly one of TASK20_DESKTOP and TASK20_FREERTOS"
#endif
#ifdef TASK20_FREERTOS
#include <FreeRTOS.h>
#include <cstdlib>
namespace task::detail {
inline void require(bool ok) noexcept {
    if (!ok)
        std::abort();
}
} // namespace task::detail
#endif
