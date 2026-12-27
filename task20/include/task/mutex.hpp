#pragma once
#include "platform.hpp"
#ifdef TASK20_FREERTOS
#if configSUPPORT_STATIC_ALLOCATION != 1 || configUSE_MUTEXES != 1
#error "task::Mutex needs static allocation and mutexes"
#endif
#include <semphr.h>
#else
#include <mutex>
#endif
namespace task {
#ifdef TASK20_FREERTOS
class Mutex {
    StaticSemaphore_t _storage{};
    SemaphoreHandle_t _handle = xSemaphoreCreateMutexStatic(&_storage);

public:
    Mutex() { detail::require(_handle != nullptr); }
    Mutex(const Mutex&) = delete;
    Mutex& operator=(const Mutex&) = delete;
    ~Mutex() { vSemaphoreDelete(_handle); }
    void lock() {
        while (xSemaphoreTake(_handle, portMAX_DELAY) != pdTRUE) {
        }
    }
    void unlock() { detail::require(xSemaphoreGive(_handle) == pdTRUE); }
};
#else
using Mutex = std::mutex;
#endif
} // namespace task
