#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace modbus {
using std::size_t;
using std::uint8_t;
using std::uint16_t;
using std::uint32_t;

struct Addresses {
    static constexpr uint32_t none = 65536;
    uint32_t holding = none, input = none, discrete = none, coils = none;
};

enum class AreaType : uint8_t { Holding, Input, Discrete, Coils };
enum class RegisterLayout : uint8_t { Separate, Unified };
enum class Access : uint8_t { Read, Write };
enum class Result : uint8_t { Ok, IllegalAddress, IllegalValue, DeviceFailure };

using WriteSink = void (*)(void*, uint16_t offset, uint16_t count);
struct AreaSpec {
    AreaType type;
    uint16_t start;
    uint16_t count;
    void* mem;
    WriteSink sink = nullptr;
    void* ctx = nullptr;
    // Optional owner for transactional holding registers. Runs under the map lock.
    Result (*writeWords)(void*, uint16_t, uint16_t, const uint16_t*) = nullptr;
    // Read-only input provider. The offset is relative to this area.
    Result (*readWords)(void*, uint16_t, uint16_t, uint16_t*) = nullptr;
};

inline constexpr size_t bit_storage_bytes(size_t bits) noexcept {
    return bits / 8 + (bits % 8 != 0);
}

inline bool get_bit(const uint8_t* bits, size_t index) noexcept {
    return (bits[index / 8] & (1u << (index % 8))) != 0;
}

inline void set_bit(uint8_t* bits, size_t index, bool value) noexcept {
    const auto mask = static_cast<uint8_t>(1u << (index % 8));
    if (value)
        bits[index / 8] |= mask;
    else
        bits[index / 8] &= static_cast<uint8_t>(~mask);
}

// The lock and all registered storage must outlive the map. An empty LockRef
// is for a single owner. Multi-task users must also guard direct Bank access.
struct LockRef {
    void* ctx = nullptr;
    void (*acquire)(void*) = nullptr;
    void (*release)(void*) = nullptr;

    template<class Lock>
    static LockRef from(Lock& lock) {
        return {&lock, [](void* p) { static_cast<Lock*>(p)->lock(); },
                [](void* p) { static_cast<Lock*>(p)->unlock(); }};
    }
    bool valid() const { return bool(acquire) == bool(release); }
};

class RegGuard {
    LockRef ref_;

public:
    explicit RegGuard(LockRef ref) : ref_(ref) {
        if (ref_.valid() && ref_.acquire)
            ref_.acquire(ref_.ctx);
    }
    ~RegGuard() {
        if (ref_.valid() && ref_.release)
            ref_.release(ref_.ctx);
    }
    RegGuard(const RegGuard&) = delete;
    RegGuard& operator=(const RegGuard&) = delete;
};

// Register values are native words. Discrete and coil buffers are packed LSB first.
// Configure once before starting I/O. Each transaction must fit a single area.
class RegisterAccess {
public:
    using WriteHook = void (*)(void* ctx);

    RegisterAccess(AreaSpec* storage, size_t capacity, LockRef lock = {},
                   RegisterLayout layout = RegisterLayout::Separate)
        : areas_(storage), capacity_(capacity), lock_(lock), layout_(layout) {}
    RegisterAccess(const RegisterAccess&) = delete;
    RegisterAccess& operator=(const RegisterAccess&) = delete;

    [[nodiscard]] RegGuard lock() const { return RegGuard(lock_); }
    size_t size() const { return size_; }
    bool frozen() const { return frozen_; }
    bool freeze() {
        if (!size_ || !lock_.valid())
            return false;
        frozen_ = true;
        return true;
    }

    // Validation is all-or-nothing. Keep a gap between separate areas of
    // the same address space to prevent clients from coalescing across their boundary.
    bool add_areas(const AreaSpec* specs, size_t n) {
        if (!areas_ || !specs || !lock_.valid() || frozen_ || !n || n > capacity_ - size_)
            return false;
        for (size_t i = 0; i < n; ++i) {
            const auto& s = specs[i];
            if (s.type > AreaType::Coils || !s.count || (!s.mem && !s.readWords) ||
                (s.readWords && (s.type != AreaType::Input || s.mem || s.sink)) ||
                (s.writeWords && s.type != AreaType::Holding) ||
                uint32_t(s.start) + s.count > Addresses::none)
                return false;
            if constexpr (SIZE_MAX <= UINT16_MAX) {
                if ((s.type == AreaType::Holding || s.type == AreaType::Input) &&
                    s.count > SIZE_MAX / sizeof(uint16_t))
                    return false;
            }
            for (size_t j = 0; j < size_; ++j)
                if (conflict(s, areas_[j]))
                    return false;
            for (size_t j = 0; j < i; ++j)
                if (conflict(s, specs[j]))
                    return false;
        }
        for (size_t i = 0; i < n; ++i)
            areas_[size_++] = specs[i];
        return true;
    }

    // Called after a successful bus write and after unlocking. Configure before I/O.
    void set_write_hook(WriteHook hook, void* ctx) {
        hook_ = hook;
        hookCtx_ = ctx;
    }

    Result holding(uint16_t a, uint16_t n, uint16_t* dst, Access mode = Access::Read) {
        return mode == Access::Write ? writeHolding(a, n, dst) : read(AreaType::Holding, a, n, dst);
    }
    Result input(uint16_t a, uint16_t n, uint16_t* dst) { return read(AreaType::Input, a, n, dst); }
    Result discrete(uint16_t a, uint16_t n, uint8_t* dst) {
        return read(AreaType::Discrete, a, n, dst);
    }
    Result coils(uint16_t a, uint16_t n, uint8_t* dst, Access mode = Access::Read) {
        return mode == Access::Write ? writeCoils(a, n, dst) : read(AreaType::Coils, a, n, dst);
    }
    Result writeHolding(uint16_t a, uint16_t n, const uint16_t* src) {
        return write(AreaType::Holding, a, n, src);
    }
    Result writeCoils(uint16_t a, uint16_t n, const uint8_t* src) {
        return write(AreaType::Coils, a, n, src);
    }

private:
    bool sameSpace(AreaType a, AreaType b) const noexcept {
        return a == b ||
               (layout_ == RegisterLayout::Unified && a <= AreaType::Input && b <= AreaType::Input);
    }
    bool conflict(const AreaSpec& a, const AreaSpec& b) const noexcept {
        return sameSpace(a.type, b.type) && uint32_t(a.start) + a.count >= b.start &&
               uint32_t(b.start) + b.count >= a.start;
    }
    const AreaSpec* find(AreaType type, uint16_t a, uint16_t n, bool reading = false) const {
        for (size_t i = 0; i < size_; ++i) {
            const auto& s = areas_[i];
            if ((reading ? sameSpace(s.type, type) : s.type == type) && a >= s.start &&
                uint32_t(a) + n <= uint32_t(s.start) + s.count)
                return &s;
        }
        return nullptr;
    }

    template<class T>
    Result read(AreaType type, uint16_t a, uint16_t n, T* dst) {
        if (!n)
            return Result::IllegalAddress;
        if (!dst)
            return Result::DeviceFailure;
        const auto* s = find(type, a, n, true);
        if (!s)
            return Result::IllegalAddress;
        const auto off = size_t(a - s->start);
        const auto* mem = static_cast<const T*>(s->mem);
        auto guard = lock();
        if constexpr (sizeof(T) == 1) {
            std::memset(dst, 0, bit_storage_bytes(n));
            for (size_t i = 0; i < n; ++i)
                set_bit(dst, i, get_bit(mem, off + i));
        } else {
            if (s->readWords)
                return s->readWords(s->ctx, uint16_t(off), n, dst);
            std::memmove(dst, mem + off, sizeof(T) * n);
        }
        return Result::Ok;
    }

    template<class T>
    Result write(AreaType type, uint16_t a, uint16_t n, const T* src) {
        if (!n)
            return Result::IllegalAddress;
        if (!src)
            return Result::DeviceFailure;
        const auto* s = find(type, a, n);
        if (!s)
            return Result::IllegalAddress;
        const auto off = uint16_t(a - s->start);
        auto* mem = static_cast<T*>(s->mem);
        {
            auto guard = lock();
            if constexpr (sizeof(T) == 1) {
                for (size_t i = 0; i < n; ++i)
                    set_bit(mem, off + i, get_bit(src, i));
            } else {
                if (s->writeWords) {
                    auto result = s->writeWords(s->ctx, off, n, src);
                    if (result != Result::Ok)
                        return result;
                } else
                    std::memmove(mem + off, src, sizeof(T) * n);
            }
            if (s->sink)
                s->sink(s->ctx, off, n);
        }
        if (hook_)
            hook_(hookCtx_);
        return Result::Ok;
    }

    AreaSpec* areas_;
    size_t capacity_;
    size_t size_ = 0;
    LockRef lock_;
    const RegisterLayout layout_;
    WriteHook hook_ = nullptr;
    void* hookCtx_ = nullptr;
    bool frozen_ = false;
};
} // namespace modbus
