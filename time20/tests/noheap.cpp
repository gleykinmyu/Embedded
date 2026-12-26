// Test-only ABI hooks for the deleting destructors. Never link into an application.
#include <cstddef>

void operator delete(void*) noexcept
{
    __builtin_trap();
}

void operator delete(void*, std::size_t) noexcept
{
    __builtin_trap();
}
