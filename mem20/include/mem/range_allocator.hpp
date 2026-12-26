#pragma once

#include "range.hpp"

#include <limits>
#include <span>
#include <utility>

namespace mem {

enum class Growth { AllowCompaction, InPlaceOnly };

// Both arrays are borrowed and must outlive this object. All T objects remain alive.
// Descriptor indices are stable. Reacquire views after any relocating operation.
template<class T, class Index = std::uint16_t>
class RangeAllocator {
    static_assert(std::is_nothrow_move_assignable_v<T>,
                  "Relocation requires non-throwing move assignment");

public:
    using RangeType = Range<Index>;

    // Validate imported descriptors once. Only this allocator may modify them afterwards.
    constexpr RangeAllocator(std::span<T> data, std::span<RangeType> ranges) noexcept
        : data_(data), ranges_(ranges), valid_(checkLayout()) {}

    RangeAllocator(const RangeAllocator&) = delete;
    RangeAllocator& operator=(const RangeAllocator&) = delete;

    [[nodiscard]] constexpr std::size_t capacity() const noexcept { return data_.size(); }

    [[nodiscard]] constexpr bool valid() const noexcept { return valid_; }

private:
    constexpr bool checkLayout() const noexcept
    {
        if (capacity() > std::numeric_limits<Index>::max())
            return false;
        for (std::size_t i = 0; i < ranges_.size(); ++i) {
            const auto& a = ranges_[i];
            if (!a.fits(capacity()) || (a.empty() && a.first != 0))
                return false;
            if (a.empty())
                continue;
            for (const auto& b : ranges_.first(i)) {
                if (!b.empty() && a.first < b.end() && b.first < a.end())
                    return false;
            }
        }
        return true;
    }

public:
    [[nodiscard]] constexpr std::size_t used() const noexcept
    {
        if (!valid_)
            return 0;
        std::size_t total = 0;
        for (const auto& r : ranges_)
            total += r.count;
        return total;
    }

    [[nodiscard]] constexpr std::size_t available() const noexcept { return valid_ ? capacity() - used() : 0; }

    [[nodiscard]] constexpr std::size_t tailFree() const noexcept
    {
        if (!valid_)
            return 0;
        std::size_t top = 0;
        for (const auto& r : ranges_)
            if (r.end() > top)
                top = r.end();
        return capacity() - top;
    }

    [[nodiscard]] constexpr std::span<T> view(std::size_t index) noexcept
    {
        return getView(data_, index);
    }

    [[nodiscard]] constexpr std::span<const T> view(std::size_t index) const noexcept
    {
        return getView(std::span<const T>{data_}, index);
    }

    [[nodiscard]] constexpr bool release(std::size_t index) noexcept
    {
        return resize(index, 0);
    }

    // Preflight all failures before the first write. New slots retain unspecified values.
    [[nodiscard]] constexpr bool resize(std::size_t index, std::size_t count,
                                         Growth growth = Growth::AllowCompaction) noexcept
    {
        if (index >= ranges_.size() || count > capacity() || !valid())
            return false;
        auto& target = ranges_[index];
        if (count <= target.count) {
            target = count ? RangeType{target.first, Index(count)} : RangeType{};
            return true;
        }

        const auto extra = count - target.count;
        if (extra > available())
            return false;

        // New allocations use the first fitting gap. Existing ranges grow to the right.
        std::size_t start = target.first;
        for (;;) {
            const auto* next = nextRange(target.empty() ? start : target.end());
            const auto limit = next ? next->first : capacity();
            if (count <= limit - start) {
                target = {Index(start), Index(count)};
                return true;
            }
            if (!target.empty() || !next)
                break;
            start = next->end();
        }
        if (growth == Growth::InPlaceOnly)
            return false;

        const auto top = pack();
        if (target.empty()) {
            target.first = Index(top);
        } else {
            // After packing, the suffix is contiguous. Move backwards to handle overlap.
            const auto split = target.end();
            for (auto i = top; i > split; --i)
                data_[i - 1 + extra] = std::move(data_[i - 1]);
            for (auto& r : ranges_)
                if (!r.empty() && r.first >= split)
                    r.first = Index(r.first + extra);
        }
        target.count = Index(count);
        return true;
    }

    [[nodiscard]] constexpr bool compact() noexcept
    {
        if (!valid())
            return false;
        pack();
        return true;
    }

private:
    template<class U>
    constexpr std::span<U> getView(std::span<U> data, std::size_t index) const noexcept
    {
        if (!valid_ || index >= ranges_.size())
            return {};
        const auto& r = ranges_[index];
        return r.empty() || !r.fits(capacity()) ? std::span<U>{} : data.subspan(r.first, r.count);
    }

    // Descriptors may be in any order. Find the next block without scratch storage.
    constexpr RangeType* nextRange(std::size_t from) noexcept
    {
        RangeType* next = nullptr;
        for (auto& r : ranges_)
            if (!r.empty() && r.first >= from && (!next || r.first < next->first))
                next = &r;
        return next;
    }

    constexpr std::size_t pack() noexcept
    {
        std::size_t dst = 0;
        while (auto* r = nextRange(dst)) {
            if (r->first != dst) {
                for (std::size_t i = 0; i < r->count; ++i)
                    data_[dst + i] = std::move(data_[r->first + i]);
                r->first = Index(dst);
            }
            dst += r->count;
        }
        return dst;
    }

    std::span<T> data_;
    std::span<RangeType> ranges_;
    const bool valid_;
};

} // namespace mem
