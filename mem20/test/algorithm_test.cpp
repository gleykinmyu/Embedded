#include <mem/algorithm.hpp>
#include <type_traits>

template<class T>
concept CanBorrow = requires(T&& t) { mem::tryAt(std::forward<T>(t), 0); };

static_assert(!CanBorrow<std::array<int, 4>>);
static_assert(CanBorrow<std::span<int>>);
constexpr std::array<int, 4> values{2, 3, 3, 4};
static_assert(std::is_same_v<decltype(mem::tryAt(values, 0)), const int*>);
static_assert(mem::tryAt(values, 0) == values.data());
static_assert(mem::tryAt(values, 4) == nullptr);
static_assert(mem::tryAt(values, std::size_t(-1)) == nullptr);
static_assert(mem::findIndex(values, [](int n) { return n == 3; }) == 1);
static_assert(mem::findIndex(values, [](int n) { return n == 5; }) == values.size());

int main() {
    std::array<int, 4> data{};
    mem::forEachIndexed(data, [](int& n, std::size_t i) { n = int(i); });
    std::span<int> view{data};
    if (mem::tryAt(view, 3) != &data[3] || mem::tryAt(view.subspan(1), 0) != &data[1])
        return 1;

    int calls = 0;
    if (mem::forEachSelected(view, std::bitset<2>{3}, [&](int&, std::size_t) { ++calls; }) ||
        calls != 0)
        return 2;
    if (!mem::forEachSelected(data, std::bitset<4>{9},
                              [&](int& n, std::size_t i) {
                                  n += int(i) + 1;
                                  ++calls;
                              }) ||
        calls != 2 || data != std::array<int, 4>{1, 1, 2, 7})
        return 3;

    const std::array<int, 0> empty{};
    auto count = [&](const int&, std::size_t) { ++calls; };
    mem::forEachIndexed(empty, count);
    if (!mem::forEachSelected(empty, std::bitset<0>{}, count) || mem::tryAt(empty, 0) ||
        mem::findIndex(empty, [](int) { return true; }) != 0)
        return 4;
    if (!mem::forEachSelected(values, std::bitset<4>{}, count) || calls != 2)
        return 5;

    calls = 0;
    mem::forEachIndexed(values, [&](int, std::size_t i) {
        ++calls;
        return i == 1;
    });
    if (calls != 2)
        return 7;
    calls = 0;
    if (!mem::forEachSelected(values, std::bitset<4>{14},
                              [&](int, std::size_t i) {
                                  ++calls;
                                  return i == 1;
                              }) ||
        calls != 1)
        return 8;

    int raw[]{1, 2};
    mem::forEachIndexed(std::span{raw}.subspan(1), [](int& n, std::size_t) { n = 9; });
    return raw[0] == 1 && raw[1] == 9 ? 0 : 6;
}
