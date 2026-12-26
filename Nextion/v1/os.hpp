#pragma once
#include <cstddef>
#include <cstdint>
#ifdef NEX_FREERTOS
extern "C" {
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"
}
#else
#include <chrono>
#include <mutex>
#include <thread>
#endif
namespace nex::v1::os {
// Convert an extended tick count to the low 32 bits of milliseconds.
// Splitting at whole seconds avoids overflow in ticks * 1000.
template <uint32_t Hz> constexpr uint32_t tickMillis(uint64_t ticks) {
  static_assert(Hz > 0);
  if constexpr (1000u % Hz == 0)
    return uint32_t(ticks) * (1000u / Hz);
  return uint32_t(ticks / Hz) * 1000u + uint32_t((ticks % Hz) * 1000u / Hz);
}
#ifdef NEX_FREERTOS
class Mutex {
  StaticSemaphore_t storage{};
  SemaphoreHandle_t handle = xSemaphoreCreateMutexStatic(&storage);

public:
  void lock() {
    while (xSemaphoreTake(handle, portMAX_DELAY) != pdTRUE) {
    }
  }
  void unlock() { xSemaphoreGive(handle); }
};
inline void pause() { vTaskDelay(1); }
inline uint32_t now() {
  constexpr uint32_t hz = configTICK_RATE_HZ;
  if constexpr (sizeof(TickType_t) >= 4 && 1000u % hz == 0)
    return tickMillis<hz>(xTaskGetTickCount());
  // FreeRTOS snapshots both fields under the same critical section.
  TimeOut_t snapshot;
  vTaskSetTimeOutState(&snapshot);
  uint64_t ticks = snapshot.xTimeOnEntering;
  if constexpr (sizeof(TickType_t) < sizeof(ticks))
    ticks |= uint64_t(uint32_t(snapshot.xOverflowCount))
             << (8 * sizeof(TickType_t));
  return tickMillis<hz>(ticks);
}
template <size_t Words> class Task {
  StaticTask_t tcb{};
  StackType_t stack[Words]{};
  TaskHandle_t handle = nullptr;

public:
  bool start(TaskFunction_t fn, void *self, const char *name, int priority) {
    handle = xTaskCreateStatic(fn, name, Words, self, priority, stack, &tcb);
    return handle;
  }
  bool current() const {
    return handle && handle == xTaskGetCurrentTaskHandle();
  }
  void join() {
    if (handle) {
      vTaskDelete(handle);
      handle = nullptr;
    }
  }
  static void finish() {
    for (;;)
      vTaskSuspend(nullptr);
  }
  unsigned spare() const {
    return handle ? uxTaskGetStackHighWaterMark(handle) : 0;
  }
};
#else
using Mutex = std::mutex;
inline void pause() {
  std::this_thread::sleep_for(std::chrono::milliseconds(1));
}
inline uint32_t now() {
  return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now().time_since_epoch())
                      .count());
}
template <size_t> class Task {
  std::thread thread;
  inline static thread_local const Task *owner = nullptr;

public:
  bool start(void (*fn)(void *), void *self, const char *, int) {
    thread = std::thread([this, fn, self] {
      owner = this;
      fn(self);
      owner = nullptr;
    });
    return true;
  }
  bool current() const { return owner == this; }
  void join() {
    if (thread.joinable())
      thread.join();
  }
  static void finish() {}
  unsigned spare() const { return 0; }
};
#endif
struct Lock {
  Mutex &m;
  explicit Lock(Mutex &x) : m(x) { m.lock(); }
  ~Lock() { m.unlock(); }
  Lock(const Lock &) = delete;
};
template <class T, size_t N> struct Ring {
  static_assert(N > 0);
  T slots[N]{};
  size_t head = 0, count = 0, peak = 0;
  bool push(const T &v) {
    if (count == N)
      return false;
    slots[(head + count++) % N] = v;
    if (count > peak)
      peak = count;
    return true;
  }
  T pop() {
    T v = slots[head];
    slots[head] = T{};
    head = (head + 1) % N;
    --count;
    return v;
  }
};
} // namespace nex::v1::os
