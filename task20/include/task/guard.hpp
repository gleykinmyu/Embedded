#pragma once
#include "mutex.hpp"
namespace task {
class Guard {
    Mutex& _mutex;

public:
    explicit Guard(Mutex& mutex) : _mutex(mutex) { _mutex.lock(); }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
    ~Guard() { _mutex.unlock(); }
};
} // namespace task
