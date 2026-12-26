#pragma once

#include "registry.hpp"

#include <concepts>
#include <limits>

namespace mem {

namespace detail {
template<class Id, std::integral I>
constexpr bool fitsId(I id) noexcept
{
    if constexpr (std::is_signed_v<I>)
        if (id < 0)
            return false;
    return std::uintmax_t(id) <= std::numeric_limits<Id>::max();
}
} // namespace detail

template<class T, class Id>
class IIdRegistrar {
public:
    // Check wider integer arguments before conversion, even through the interface.
    template<std::integral I>
    RegStatus registerAt(I id, T& object) noexcept
    {
        if (!detail::fitsId<Id>(id))
            return invalidId();
        return registerChecked(static_cast<Id>(id), object);
    }

protected:
    virtual RegStatus registerChecked(Id id, T& object) noexcept = 0;
    virtual RegStatus invalidId() noexcept { return RegStatus::OutOfRange; }
    ~IIdRegistrar() = default;
};

template<class T, class Id = std::uint8_t, Id First = 0,
         Id NoId = std::numeric_limits<Id>::max()>
class IIdRegistry : public IRegistry<T>, public IIdRegistrar<T, Id> {
    static_assert(std::unsigned_integral<Id> && !std::same_as<Id, bool>);

public:
    using id_type = Id;
    static constexpr Id kFirstId = First;
    static constexpr Id kNoId = NoId;
    // The reserved ID is never inside the contiguous interval, even at full capacity.
    static constexpr std::uintmax_t kMaxCapacity = NoId >= First
        ? std::uintmax_t(NoId) - First
        : std::uintmax_t(std::numeric_limits<Id>::max()) - First + 1;

protected:
    explicit IIdRegistry(std::span<T*> storage) noexcept
        : IRegistry<T>(storage, storage.size() <= kMaxCapacity) {}

    ~IIdRegistry() = default;

public:
    [[nodiscard]] bool idInRange(std::integral auto id) const noexcept
    {
        if (!detail::fitsId<Id>(id))
            return false;
        const auto value = static_cast<Id>(id);
        return value >= First && static_cast<Id>(value - First) < this->capacity();
    }

    bool unregisterAt(std::integral auto id) noexcept
    {
        return this->unregisterAtIndex(indexOfId(id));
    }

    [[nodiscard]] T* get(std::integral auto id) noexcept { return this->tryAt(indexOfId(id)); }
    [[nodiscard]] const T* get(std::integral auto id) const noexcept { return this->tryAt(indexOfId(id)); }

    [[nodiscard]] Id find(const T& object) const noexcept
    {
        return idOf(this->indexOf(object));
    }

    RegStatus rebind(std::integral auto oldId, std::integral auto newId) noexcept
    {
        return this->swapSlots(indexOfId(oldId), indexOfId(newId));
    }

    template<class Fn>
    void forEachId(Fn&& fn)
    {
        this->forEachIndexed([&](T& object, std::size_t index) {
            return fn(object, idOf(index));
        });
    }

    template<class Fn>
    void forEachId(Fn&& fn) const
    {
        this->forEachIndexed([&](const T& object, std::size_t index) {
            return fn(object, idOf(index));
        });
    }

private:
    [[nodiscard]] std::size_t indexOfId(std::integral auto id) const noexcept
    {
        return idInRange(id) ? std::size_t(id - First) : this->capacity();
    }

    [[nodiscard]] Id idOf(std::size_t index) const noexcept
    {
        return index == this->capacity() ? NoId : static_cast<Id>(First + index);
    }

    RegStatus registerChecked(Id id, T& object) noexcept final
    {
        return this->registerAtIndex(indexOfId(id), object);
    }

    RegStatus invalidId() noexcept final { return this->note(RegStatus::OutOfRange); }

    void onSlotChanged(T& object, std::size_t index) noexcept final
    {
        using Setter = void (T::*)(Id) noexcept;
        static_assert(requires { static_cast<Setter>(&T::setId); },
                      "Expected exactly void setId(Id) noexcept");
        (object.*static_cast<Setter>(&T::setId))(idOf(index));
    }
};

template<class T, class Id = std::uint8_t, Id First = 0,
         Id NoId = std::numeric_limits<Id>::max()>
class IdRegistry final : public IIdRegistry<T, Id, First, NoId> {
public:
    explicit IdRegistry(std::span<T*> storage) noexcept
        : IIdRegistry<T, Id, First, NoId>(storage) {}
};

template<class T, std::size_t N, class Id = std::uint8_t, Id First = 0,
         Id NoId = std::numeric_limits<Id>::max()>
class StaticIdRegistry final : private detail::RegistryStorage<T, N>,
                               public IIdRegistry<T, Id, First, NoId> {
    using Base = IIdRegistry<T, Id, First, NoId>;
    static_assert(N <= Base::kMaxCapacity, "ID interval exceeds the usable range");

public:
    StaticIdRegistry() noexcept : Base(this->slots) {}
};

} // namespace mem
