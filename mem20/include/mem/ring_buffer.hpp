#pragma once
#include "detail/buffer_index.hpp"
#include "split_span.hpp"
#include <array>

namespace mem {
// Fixed storage. Only the producer touches pending and publishes tail.
// Only the consumer publishes head. clear() requires both endpoints idle.
template<class T, std::size_t N, class Mode = Local>
class RingBuffer {
    using Size = std::size_t;
    static_assert(N > 0 && N <= SIZE_MAX / 2 && N <= UINT32_MAX / 2);
    static_assert(std::is_trivially_copyable_v<T> && std::is_nothrow_default_constructible_v<T> &&
                  std::is_nothrow_copy_assignable_v<T>);
    using Index = std::conditional_t<sizeof(Size) == 2,
                                     std::conditional_t<(N <= 128), std::uint8_t, std::uint16_t>,
                                     std::uint32_t>;
    std::array<T, N> data;
    detail::BufferIndex<Index, Mode> head, tail;
    bool pending = false;

    // Two laps distinguish full from empty without sacrificing a cell.
    static constexpr bool masked = (N & (N - 1)) == 0;
    static constexpr Size offset(Index i) noexcept {
        if constexpr (masked)
            return i & (N - 1);
        return i < N ? i : i - N;
    }
    static constexpr Index advance(Index i, Size n) noexcept {
        if constexpr (masked)
            return Index((i + n) & (2 * N - 1));
        const Size left = 2 * N - i;
        return Index(n >= left ? n - left : i + n);
    }
    static constexpr Size distance(Index h, Index t) noexcept {
        if constexpr (masked)
            return Size(t - h) & (2 * N - 1);
        return t >= h ? t - h : 2 * N - (h - t);
    }
    template<class U>
    static SplitSpan<U> view(U* p, Index start, Size count) noexcept {
        const auto pos = offset(start);
        const Size first = count < N - pos ? count : N - pos;
        return SplitSpan<U>({p + pos, first}, {p, count - first});
    }

public:
    RingBuffer() noexcept = default;
    RingBuffer(const RingBuffer&) = delete;
    RingBuffer& operator=(const RingBuffer&) = delete;
    class Reservation {
        friend class RingBuffer;
        RingBuffer* owner = nullptr;
        Size length = 0;
        Index origin = 0;
        Reservation(RingBuffer& q, Size n) noexcept {
            if (!n || n > N || q.pending)
                return;
            auto t = q.tail.load();
            if (n > N - distance(q.head.load(), t))
                return;
            q.pending = true;
            owner = &q;
            length = n;
            origin = t;
        }

    public:
        Reservation(const Reservation&) = delete;
        Reservation& operator=(const Reservation&) = delete;
        ~Reservation() noexcept { cancel(); }
        explicit operator bool() const noexcept { return owner != nullptr; }
        [[nodiscard]] Size size() const noexcept { return length; }
        [[nodiscard]] SplitSpan<T> span() const& noexcept {
            return owner ? view(owner->data.data(), origin, length) : SplitSpan<T>{};
        }
        void span() const&& = delete;
        void cancel() noexcept {
            if (owner)
                owner->pending = false;
            owner = nullptr;
            length = 0;
        }
        [[nodiscard]] bool commit(Size n) noexcept {
            if (!owner || n > length)
                return false;
            if (n)
                owner->tail.store(advance(origin, n));
            cancel();
            return true;
        }
    };
    static constexpr Size capacity() noexcept { return N; }
    [[nodiscard]] Size size() const noexcept { return distance(head.load(), tail.load()); }
    [[nodiscard]] bool empty() const noexcept { return head.load() == tail.load(); }
    [[nodiscard]] bool reserved() const noexcept { return pending; }
    [[nodiscard]] Reservation reserve(Size n) & noexcept { return Reservation(*this, n); }
    [[nodiscard]] SplitSpan<const T> peek() const& noexcept {
        auto h = head.load();
        return view(data.data(), h, distance(h, tail.load()));
    }
    void peek() const&& = delete;
    [[nodiscard]] bool consume(Size n) noexcept {
        auto h = head.load();
        if (n > distance(h, tail.load()))
            return false;
        if (n)
            head.store(advance(h, n));
        return true;
    }
    [[nodiscard]] bool push(const T& x) noexcept {
        if (pending)
            return false;
        auto t = tail.load();
        if (distance(head.load(), t) == N)
            return false;
        data[offset(t)] = x;
        tail.store(advance(t, 1));
        return true;
    }
    [[nodiscard]] bool pop(T& x) noexcept {
        auto h = head.load();
        if (h == tail.load())
            return false;
        x = data[offset(h)];
        head.store(advance(h, 1));
        return true;
    }
    Size write(std::span<const T> src) noexcept {
        Size n = 0;
        while (n < src.size() && push(src[n]))
            ++n;
        return n;
    }
    Size read(std::span<T> dst) noexcept {
        Size n = 0;
        while (n < dst.size() && pop(dst[n]))
            ++n;
        return n;
    }
    bool clear() noexcept {
        if (pending)
            return false;
        head.store(0);
        tail.store(0);
        return true;
    }
};
} // namespace mem
