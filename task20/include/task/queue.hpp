#pragma once
#include "notify.hpp"
#include "platform.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#ifdef TASK20_FREERTOS
#if configSUPPORT_STATIC_ALLOCATION != 1
#error "task::Queue needs static allocation"
#endif
#include <queue.h>
#else
#include "guard.hpp"
#include <cstring>
#endif

namespace task {
template<class T, std::size_t N>
class Queue {
    static_assert(N > 0 && std::is_trivially_copyable_v<T>);
    static_assert(N <= SIZE_MAX / sizeof(T));
    Notify _notify;
#ifdef TASK20_FREERTOS
    static_assert(static_cast<UBaseType_t>(N) == N &&
                  static_cast<UBaseType_t>(sizeof(T)) == sizeof(T));
    StaticQueue_t _storage{};
    std::uint8_t _bytes[N * sizeof(T)];
    QueueHandle_t _handle = xQueueCreateStatic(N, sizeof(T), _bytes, &_storage);
#else
    Mutex _mutex;
    std::byte _bytes[N][sizeof(T)];
    std::size_t _head = 0, _size = 0;
#endif
public:
    Queue() : Queue(Notify{}) {}
    explicit Queue(Notify notify) : _notify(notify) {
#ifdef TASK20_FREERTOS
        detail::require(_handle != nullptr);
#endif
    }
    Queue(const Queue&) = delete;
    Queue& operator=(const Queue&) = delete;
#ifdef TASK20_FREERTOS
    ~Queue() { vQueueDelete(_handle); }
#endif
    // Copies the payload. On success the producer invokes the notifier
    // after insertion, so the item may already have been consumed.
    bool push(const T& value) {
#ifdef TASK20_FREERTOS
        if (xQueueSend(_handle, std::addressof(value), 0) != pdTRUE)
            return false;
#else
        {
            Guard guard(_mutex);
            if (_size == N)
                return false;
            std::memcpy(_bytes[(_head + _size) % N], std::addressof(value), sizeof(T));
            ++_size;
        }
#endif
        _notify();
        return true;
    }
    bool pop(T& value) {
#ifdef TASK20_FREERTOS
        return xQueueReceive(_handle, std::addressof(value), 0) == pdTRUE;
#else
        Guard guard(_mutex);
        if (!_size)
            return false;
        std::memcpy(std::addressof(value), _bytes[_head], sizeof(T));
        _head = (_head + 1) % N;
        --_size;
        return true;
#endif
    }
};
} // namespace task
