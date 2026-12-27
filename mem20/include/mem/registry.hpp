#pragma once

#include "detail/visit.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>

namespace mem {

// Numeric values are also used in Nextion diagnostics.
enum class RegStatus : std::uint8_t {
    Ok = 0,
    OutOfRange = 1,
    Occupied = 2,
    NoFreeSlot = 3,
    Duplicate = 4,
    NotFound = 5
};

[[nodiscard]] constexpr const char* cstr(RegStatus status) noexcept {
    switch (status) {
    case RegStatus::Ok:
        return "Ok";
    case RegStatus::OutOfRange:
        return "OutOfRange";
    case RegStatus::Occupied:
        return "Occupied";
    case RegStatus::NoFreeSlot:
        return "NoFreeSlot";
    case RegStatus::Duplicate:
        return "Duplicate";
    case RegStatus::NotFound:
        return "NotFound";
    }
    return "?";
}

template<class T>
class IRegistrar {
public:
    virtual RegStatus registerAuto(T& object) noexcept = 0;

protected:
    ~IRegistrar() = default;
};

namespace detail {
template<class T, std::size_t N>
struct RegistryStorage {
    std::array<T*, N> slots{};
};

} // namespace detail

// Exclusively borrows the pointer table. Objects are owned by the caller.
template<class T>
class IRegistry : public IRegistrar<T> {
public:
    using value_type = T;
    using size_type = std::size_t;

protected:
    explicit IRegistry(std::span<T*> storage) noexcept : storage_(storage) {
        for (auto& slot : storage_)
            slot = nullptr;
    }

    // Objects may already have been destroyed. Only explicit clear() touches them.
    ~IRegistry() = default;

public:
    IRegistry(const IRegistry&) = delete;
    IRegistry& operator=(const IRegistry&) = delete;

    [[nodiscard]] size_type capacity() const noexcept { return storage_.size(); }
    [[nodiscard]] size_type size() const noexcept { return size_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }
    [[nodiscard]] bool full() const noexcept { return size_ == capacity(); }

    [[nodiscard]] RegStatus regStatus() const noexcept { return status_; }
    [[nodiscard]] bool isOk() const noexcept { return status_ == RegStatus::Ok; }
    void resetStatus() noexcept {
        if (valid_)
            status_ = RegStatus::Ok;
    }

    [[nodiscard]] T* tryAt(size_type index) noexcept {
        return index < capacity() ? storage_[index] : nullptr;
    }
    [[nodiscard]] const T* tryAt(size_type index) const noexcept {
        return index < capacity() ? storage_[index] : nullptr;
    }

    [[nodiscard]] size_type indexOf(const T& object) const noexcept {
        for (size_type i = 0; i < capacity(); ++i)
            if (storage_[i] == std::addressof(object))
                return i;
        return capacity();
    }

    [[nodiscard]] bool contains(const T& object) const noexcept {
        return indexOf(object) != capacity();
    }

    RegStatus registerAuto(T& object) noexcept final {
        if (!valid_)
            return RegStatus::OutOfRange;
        auto free = capacity();
        for (size_type i = 0; i < capacity(); ++i) {
            if (storage_[i] == std::addressof(object))
                return RegStatus::Ok;
            if (!storage_[i] && free == capacity())
                free = i;
        }
        return free == capacity() ? note(RegStatus::NoFreeSlot) : insert(free, object);
    }

    RegStatus registerAtIndex(size_type index, T& object) noexcept {
        if (index >= capacity())
            return note(RegStatus::OutOfRange);
        const auto previous = indexOf(object);
        if (previous == index)
            return RegStatus::Ok;
        if (previous != capacity())
            return note(RegStatus::Duplicate);
        if (storage_[index])
            return note(RegStatus::Occupied);
        return insert(index, object);
    }

    bool unregister(T& object) noexcept { return unregisterAtIndex(indexOf(object)); }

    bool unregisterAtIndex(size_type index) noexcept {
        auto* object = tryAt(index);
        if (!object)
            return false;
        storage_[index] = nullptr;
        --size_;
        onSlotChanged(*object, capacity());
        return true;
    }

    void clear() noexcept {
        for (size_type i = 0; i < capacity() && !empty(); ++i)
            unregisterAtIndex(i);
    }

    template<bool Const>
    class Iterator {
        friend class IRegistry;
        using Owner = std::conditional_t<Const, const IRegistry, IRegistry>;
        Owner* owner_{};
        size_type index_{};

        void skip() noexcept {
            while (index_ < owner_->capacity() && !owner_->tryAt(index_))
                ++index_;
        }

        Iterator(Owner& owner, size_type i) noexcept : owner_(std::addressof(owner)), index_(i) {
            skip();
        }

    public:
        using iterator_category = std::forward_iterator_tag;
        using difference_type = std::ptrdiff_t;
        using value_type = T;
        using reference = std::conditional_t<Const, const T&, T&>;
        using pointer = std::conditional_t<Const, const T*, T*>;

        Iterator() noexcept = default;
        reference operator*() const noexcept { return *owner_->tryAt(index_); }
        pointer operator->() const noexcept { return owner_->tryAt(index_); }
        Iterator& operator++() noexcept {
            ++index_;
            skip();
            return *this;
        }
        Iterator operator++(int) noexcept {
            auto old = *this;
            ++*this;
            return old;
        }
        bool operator==(const Iterator&) const = default;
        [[nodiscard]] size_type index() const noexcept { return index_; }
    };

    using iterator = Iterator<false>;
    using const_iterator = Iterator<true>;
    iterator begin() noexcept { return {*this, 0}; }
    iterator end() noexcept { return {*this, capacity()}; }
    const_iterator begin() const noexcept { return {*this, 0}; }
    const_iterator end() const noexcept { return {*this, capacity()}; }

    template<class Fn>
    void forEach(Fn&& fn) {
        visit<false>(*this, fn);
    }
    template<class Fn>
    void forEach(Fn&& fn) const {
        visit<false>(*this, fn);
    }
    template<class Fn>
    void forEachIndexed(Fn&& fn) {
        visit<true>(*this, fn);
    }
    template<class Fn>
    void forEachIndexed(Fn&& fn) const {
        visit<true>(*this, fn);
    }

protected:
    // capacity() denotes removal. Hooks must not re-enter the registry.
    virtual void onSlotChanged(T&, size_type) noexcept {}

    RegStatus note(RegStatus status) noexcept {
        if (isOk())
            status_ = status;
        return status;
    }

    // Invalid configuration is permanent. Never clear a rejected external table.
    IRegistry(std::span<T*> storage, bool valid) noexcept
        : IRegistry(valid ? storage : std::span<T*>{}) {
        valid_ = valid;
        if (!valid)
            note(RegStatus::OutOfRange);
    }

    RegStatus swapSlots(size_type from, size_type to) noexcept {
        if (from >= capacity() || to >= capacity())
            return note(RegStatus::OutOfRange);
        if (!storage_[from])
            return note(RegStatus::NotFound);
        if (from != to) {
            std::swap(storage_[from], storage_[to]);
            onSlotChanged(*storage_[to], to);
            if (storage_[from])
                onSlotChanged(*storage_[from], from);
        }
        return RegStatus::Ok;
    }

private:
    RegStatus insert(size_type index, T& object) noexcept {
        storage_[index] = std::addressof(object);
        ++size_;
        onSlotChanged(object, index);
        return RegStatus::Ok;
    }

    template<bool Indexed, class Self, class Fn>
    static void visit(Self& self, Fn& fn) {
        for (auto it = self.begin(); it != self.end(); ++it) {
            if constexpr (Indexed) {
                if (detail::visit(fn, *it, it.index()))
                    break;
            } else if (detail::visit(fn, *it)) {
                break;
            }
        }
    }

    std::span<T*> storage_;
    size_type size_{};
    RegStatus status_{};
    bool valid_{true};
};

template<class T>
class Registry final : public IRegistry<T> {
public:
    explicit Registry(std::span<T*> storage) noexcept : IRegistry<T>(storage) {}
};

// The storage base must be constructed before IRegistry clears its table.
template<class T, std::size_t N>
class StaticRegistry final : private detail::RegistryStorage<T, N>, public IRegistry<T> {
public:
    StaticRegistry() noexcept : IRegistry<T>(this->slots) {}
};

} // namespace mem
