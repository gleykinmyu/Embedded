#include <mem/poly_span.hpp>

#include <algorithm>
#include <ranges>
#include <mem/algorithm.hpp>
#include <mem/array.hpp>

struct Base {
    int value{};
    virtual int read() const noexcept = 0;
};

struct Other {
    virtual int tag() const { return 42; }
    int pad{};
};

struct Derived : Other, Base {
    explicit Derived(int n) { value = n; }
    Derived(const Derived&) = delete;
    Derived(Derived&&) = delete;
    int read() const noexcept override { return value + 10; }
};

struct Virtual : virtual Base {
    int read() const noexcept override { return value; }
};

struct Private : private Base {
    int read() const noexcept override { return 0; }
};
struct Left : Base {};
struct Right : Base {};
struct Ambiguous : Left, Right {
    int read() const noexcept override { return 0; }
};

using View = mem::PolySpan<Base>;
using ReadOnly = mem::PolySpan<const Base>;
using Bank = std::array<Derived, 3>;

static_assert(std::is_trivially_copyable_v<View>);
static_assert(std::is_convertible_v<Bank&, View>);
static_assert(std::is_convertible_v<const Bank&, ReadOnly>);
static_assert(std::is_convertible_v<View, ReadOnly>);
static_assert(!std::is_convertible_v<ReadOnly, View>);
static_assert(!std::is_constructible_v<View, const Bank&>);
static_assert(!std::is_constructible_v<View, std::span<const Derived>>);
static_assert(!std::is_constructible_v<ReadOnly, Bank&&>);
static_assert(!std::is_constructible_v<View, Bank&&>);
static_assert(!std::is_constructible_v<View, std::span<Other>>);
static_assert(!std::is_constructible_v<View, std::span<Private>>);
static_assert(!std::is_constructible_v<View, std::span<Ambiguous>>);
static_assert(std::is_same_v<decltype(ReadOnly{}[0]), const Base&>);
static_assert(std::ranges::forward_range<View>);
static_assert(std::ranges::forward_range<ReadOnly>);
static_assert(!std::ranges::contiguous_range<View>);

int main()
{
    View empty;
    std::array<Derived, 0> none{};
    if (!empty.empty() || empty.begin() != empty.end() || empty.tryAt(0) || !View{none}.empty())
        return 1;

    auto bank = mem::makeArray<3>([](std::size_t i) { return Derived{int(i)}; });
    const View view = bank;
    if (view.size() != 3 || view.tryAt(3) || view.tryAt(std::size_t(-1)))
        return 2;
    for (std::size_t i = 0; i < bank.size(); ++i) {
        if (view.tryAt(i) != static_cast<Base*>(&bank[i]) || view[i].read() != int(i) + 10)
            return 3;
    }
    for (Base& b : view)
        b.value *= 2;

    ReadOnly read = view;
    auto it = View{bank}.begin();
    if ((it++)->read() != 10 || it->read() != 12 || read[2].read() != 14)
        return 4;
    const Bank& source = bank;
    ReadOnly direct = source;
    if (std::ranges::find(direct, 2, &Base::value) != ++direct.begin())
        return 5;
    View tail = std::span{bank}.subspan(1);
    if (mem::tryAt(tail, 0) != &bank[1] || mem::tryAt(read, 3))
        return 6;
    if (mem::findIndex(view, [](const Base& b) { return b.value == 4; }) != 2)
        return 7;
    mem::forEachIndexed(tail, [](Base& b, std::size_t i) { b.value += int(i); });
    if (!mem::forEachSelected(view, std::bitset<3>{5}, [](Base& b, std::size_t) { ++b.value; })
        || bank[0].value != 1 || bank[1].value != 2 || bank[2].value != 6)
        return 8;

    Virtual objects[2]{};
    View virtualView = objects;
    virtualView[1].value = 17;
    if (virtualView.tryAt(1) != static_cast<Base*>(&objects[1]) || objects[1].read() != 17)
        return 9;
    return 0;
}
