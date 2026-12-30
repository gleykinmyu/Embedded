#include <cassert>
#include <cstdio>
#include <serial/buffered_port.hpp>
#include <thread>
template<unsigned N>
void test() {
    mem::RingBuffer<uint8_t, N, mem::Spsc> q;
    for (unsigned j = 0; j < 100; ++j) {
        for (unsigned i = 0; i < N; i++)
            assert(q.push(uint8_t(i + j)));
        assert(!q.push(0) && q.size() == N);
        uint8_t x;
        for (unsigned i = 0; i < N; i++)
            assert(q.pop(x) && x == uint8_t(i + j));
        assert(!q.pop(x));
    }
    constexpr unsigned total = 1000000;
    std::thread producer([&] {
        for (unsigned i = 0; i < total; ++i)
            while (!q.push(uint8_t(i)))
                std::this_thread::yield();
    });
    for (unsigned i = 0; i < total; ++i) {
        uint8_t v;
        while (!q.pop(v))
            std::this_thread::yield();
        assert(v == uint8_t(i));
    }
    producer.join();
    assert(q.size() == 0);
}
int main() {
    test<31>();
    test<512>();
    puts("PASS 2000000 SPSC transfers");
}
