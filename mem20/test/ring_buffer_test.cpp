#ifdef NDEBUG
#undef NDEBUG
#endif
#include <mem/ring_buffer.hpp>
#include <cassert>
#include <deque>
#include <thread>

template<class Q>
void model() {
    Q q;
    static_assert(!std::is_copy_constructible_v<Q>);
    static_assert(!std::is_copy_constructible_v<typename Q::Reservation>);
    constexpr auto n = Q::capacity();
    assert(!q.reserve(0) && !q.reserve(n + 1));
    {
        auto r = q.reserve(n);
        assert(r && !q.reserve(1) && !q.clear() && !q.push(1));
        assert(!r.commit(n + 1) && q.empty());
    }
    {
        auto r = q.reserve(n);
        assert(r.commit(0) && !r && !r.commit(0));
    }
    std::deque<unsigned> ref;
    std::uint32_t seed = 0x122543;
    auto random = [&]() {
        seed = seed * 1664525u + 1013904223u;
        return seed >> 8;
    };
    for (unsigned i = 0; i < 50000; ++i) {
        assert(q.size() == ref.size() && q.empty() == ref.empty());
        if (random() % 2) {
            auto count = 1 + random() % n;
            auto r = q.reserve(count);
            if (!r) {
                assert(count > n - q.size());
                continue;
            }
            assert(r.span().size() == count && count <= n - ref.size());
            auto dst = r.span();
            for (unsigned j = 0; j < count; ++j)
                dst[j] = random();
            assert(q.size() == ref.size());
            if (random() % 8 == 0)
                continue;
            auto used = random() % (count + 1);
            for (unsigned j = 0; j < used; ++j)
                ref.push_back(dst[j]);
            assert(r.commit(used) && !r.commit(used) && r.span().empty());
        } else {
            auto s = q.peek();
            assert(s.size() == ref.size() && !q.consume(s.size() + 1));
            for (unsigned j = 0; j < s.size(); ++j)
                assert(s[j] == ref[j]);
            auto used = random() % (s.size() + 1);
            assert(q.consume(used));
            while (used--)
                ref.pop_front();
        }
    }
    assert(q.clear() && q.empty());
}
template<class Q>
void concurrent() {
    Q q;
    constexpr unsigned total = 500000;
    std::thread producer([&] {
        for (unsigned i = 0; i < total;) {
            unsigned n = 1 + i % 11;
            if (n > total - i)
                n = total - i;
            auto r = q.reserve(n);
            if (!r) {
                // Interleave scalar and reserved writes.
                if (q.push(i))
                    ++i;
                continue;
            }
            auto dst = r.span();
            for (unsigned j = 0; j < n; j++)
                dst[j] = i++;
            assert(r.commit(n));
        }
    });
    for (unsigned i = 0; i < total;) {
        auto s = q.peek();
        for (unsigned j = 0; j < s.size(); j++)
            assert(s[j] == i++);
        assert(q.consume(s.size()));
    }
    producer.join();
    assert(q.empty());
}
int main() {
    model<mem::RingBuffer<unsigned, 257>>();
    model<mem::RingBuffer<unsigned, 1>>();
    model<mem::RingBuffer<unsigned, 31, mem::Spsc>>();
    model<mem::RingBuffer<unsigned, 32, mem::Spsc>>();
    concurrent<mem::RingBuffer<unsigned, 128, mem::Spsc>>();
    concurrent<mem::RingBuffer<unsigned, 31, mem::Spsc>>();
    mem::RingBuffer<unsigned, 8> q;
    unsigned a[]{1, 2, 3, 4, 5, 6};
    assert(q.write(a) == 6 && q.consume(4));
    auto old = q.peek();
    {
        auto r = q.reserve(4);
        assert(r);
        r.cancel();
    }
    assert(q.size() == 2);
    {
        auto r = q.reserve(4);
        assert(r);
        auto parts = r.span();
        assert(parts.first().size() == 2 && parts.second().size() == 2);
        parts[0] = 7;
        parts[1] = 8;
        parts[2] = 9;
        assert(q.size() == 2 && r.size() == 4 && q.reserved());
        assert(old[0] == 5 && old[1] == 6 && q.consume(2));
        assert(r.commit(3) && !q.reserved());
    }
    unsigned out[8]{};
    assert(q.peek().second().size() == 1 && q.consume(2));
    assert(q.read(out) == 1 && out[0] == 9);
    assert(q.reserve(8));
    mem::RingBuffer<unsigned, 8> ring;
    assert(ring.write(a) == 6 && ring.consume(4) && ring.reserve(4));
    assert(ring.write(a) == 6 && ring.read(out) == 8 && out[0] == 5 && out[7] == 6);
}
