#include <mem/range_allocator.hpp>
#include <array>
#include <cstdio>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            std::printf("line %d: %s\n", __LINE__, #expr);                                         \
            return false;                                                                          \
        }                                                                                          \
    } while (false)

using mem::Growth;
using mem::RangeAllocator;
using R = mem::Range<>;
using Pool = RangeAllocator<int>;
static_assert(!std::is_copy_constructible_v<Pool>);
static_assert(std::is_same_v<decltype(std::declval<const Pool&>().view(0)), std::span<const int>>);

struct Snapshot {
    std::array<int, 10> data{};
    std::array<R, 3> ranges{};
};

bool snapshots() {
    Snapshot show;
    Pool a{show.data, show.ranges};
    CHECK(a.resize(0, 4) && a.resize(1, 4));
    a.view(0)[3] = 11;
    a.view(1)[0] = 22;
    Snapshot copy = show;
    Pool b{copy.data, copy.ranges};
    CHECK(!b.resize(0, 6, Growth::InPlaceOnly));
    CHECK(b.resize(0, 6));
    CHECK(b.view(0)[3] == 11 && b.view(1)[0] == 22 && b.available() == 0);
    b.view(1)[0] = 33;
    CHECK(a.view(1)[0] == 22 && a.view(0).size() == 4 && a.tailFree() == 2);
    CHECK(b.release(0) && b.release(0));
    CHECK(b.tailFree() == 0 && b.available() == 6);
    CHECK(b.resize(2, 6, Growth::InPlaceOnly) && b.view(1)[0] == 33);
    return true;
}

bool bounds() {
    Pool empty{{}, {}};
    CHECK(empty.valid() && empty.compact() && !empty.resize(0, 0));
    CHECK(empty.view(0).empty() && !empty.release(0));
    Snapshot s;
    {
        Pool a{s.data, s.ranges};
        CHECK(!a.resize(3, 1) && !a.resize(0, std::size_t(-1)));
    }
    for (R bad : {R{1, 0}, R{10, 1}, R{65535, 2}, R{2, 3}}) {
        s.ranges = {R{0, 3}, bad, R{}};
        const auto before = s;
        Pool a{s.data, s.ranges};
        CHECK(!a.valid() && !a.compact() && !a.resize(0, 2) && !a.release(1));
        CHECK(s.data == before.data && s.ranges == before.ranges);
        CHECK(a.view(0).empty() && a.view(1).empty() && std::as_const(a).view(0).empty());
        CHECK(a.used() == 0 && a.available() == 0 && a.tailFree() == 0);
    }
    std::array<mem::Range<std::uint8_t>, 2> r{};
    std::array<int, 256> data{};
    RangeAllocator<int, std::uint8_t> oversized{data, r};
    CHECK(!oversized.valid() && !oversized.resize(0, 1));
    RangeAllocator<int, std::uint8_t> small{std::span{data}.first(255), r};
    CHECK(small.resize(1, 254) && small.resize(0, 1));
    CHECK(!small.resize(0, 257) && small.tailFree() == 0);
    CHECK(small.release(1) && small.resize(0, 255) && small.valid());
    return true;
}

struct Item {
    int value{};
    Item& operator=(const Item&) = delete;
    Item& operator=(Item&& other) noexcept {
        value = std::exchange(other.value, -1);
        return *this;
    }
};

bool overlappingMoves() {
    std::array<Item, 10> data{};
    std::array<R, 2> ranges{R{4, 5}, R{1, 3}};
    RangeAllocator<Item> pool{data, ranges};
    for (int i = 0; i < 10; ++i)
        data[i].value = i;
    CHECK(pool.resize(1, 4));
    for (int i = 0; i < 5; ++i)
        CHECK(pool.view(0)[i].value == i + 4);
    for (int i = 0; i < 3; ++i)
        CHECK(pool.view(1)[i].value == i + 1);
    return true;
}

// Enumerate all disjoint placements, including holes and arbitrary descriptor order.
bool exhaustive() {
    constexpr std::size_t n = 6;
    using Data = std::array<int, n>;
    using Table = std::array<R, 3>;
    const Data original{11, 12, 13, 14, 15, 16};
    for (unsigned code = 0; code < (1u << (2 * n)); ++code) {
        Table layout{};
        bool contiguous = true;
        std::size_t used = 0;
        for (std::size_t i = 0; i < n; ++i) {
            const unsigned label = (code >> (2 * i)) & 3u;
            if (!label)
                continue;
            auto& r = layout[label - 1];
            if (!r.count)
                r.first = static_cast<std::uint16_t>(i);
            else if (r.end() != i)
                contiguous = false;
            ++r.count;
            ++used;
        }
        if (!contiguous)
            continue;

        for (std::size_t id = 0; id < layout.size(); ++id) {
            for (std::size_t size = 0; size <= n + 1; ++size) {
                for (auto mode : {Growth::AllowCompaction, Growth::InPlaceOnly}) {
                    auto data = original;
                    auto ranges = layout;
                    Pool pool{data, ranges};
                    CHECK(pool.valid() && pool.used() == used);
                    const bool ok = pool.resize(id, size, mode);
                    if (mode == Growth::AllowCompaction)
                        CHECK(ok == (size <= n - used + layout[id].count));
                    if (!ok) {
                        CHECK(data == original && ranges == layout);
                        continue;
                    }
                    CHECK(pool.valid() && pool.used() == used - layout[id].count + size);
                    if (mode == Growth::InPlaceOnly) {
                        for (std::size_t i = 0; i < layout.size(); ++i)
                            if (layout[i].count && ranges[i].count)
                                CHECK(ranges[i].first == layout[i].first);
                    }
                    for (int pass = 0; pass < 2; ++pass) {
                        if (pass)
                            CHECK(pool.compact() && pool.valid() &&
                                  pool.tailFree() == pool.available());
                        auto imported = ranges;
                        CHECK(Pool(data, imported).valid());
                        for (std::size_t i = 0; i < layout.size(); ++i) {
                            auto span = pool.view(i);
                            CHECK(span.size() == (i == id ? size : layout[i].count));
                            for (std::size_t j = 0; j < span.size() && j < layout[i].count; ++j)
                                CHECK(span[j] == original[layout[i].first + j]);
                        }
                    }
                }
            }
        }
    }
    return true;
}

int main() {
    return snapshots() && bounds() && overlappingMoves() && exhaustive() ? 0 : 1;
}
