#include <mem/registry.hpp>

#include <algorithm>
#include <cstdio>
#include <ranges>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            std::printf("line %d: %s\n", __LINE__, #expr);                                         \
            return 1;                                                                              \
        }                                                                                          \
    } while (false)

struct Page {
    int id;
    Page* operator&() = delete;
};

using Reg = mem::Registry<Page>;
using S = mem::RegStatus;
static_assert(std::is_final_v<Reg> && std::is_final_v<mem::StaticRegistry<Page, 2>>);
static_assert(!std::is_destructible_v<mem::IRegistry<Page>>);
static_assert(!std::has_virtual_destructor_v<Reg>);
static_assert(std::ranges::forward_range<Reg>);
static_assert(std::ranges::forward_range<const Reg>);
static_assert(!std::is_copy_constructible_v<Reg> && !std::is_move_constructible_v<Reg>);
static_assert(std::is_same_v<decltype(std::declval<const Reg&>().tryAt(0)), const Page*>);
static_assert(int(S::Ok) == 0 && int(S::Occupied) == 2 && int(S::NotFound) == 5);

int main() {
    Page a{10}, b{20}, c{30}, d{40};
    std::array<Page*, 3> slots{std::addressof(a)};
    Reg reg{slots};
    mem::IRegistrar<Page>& registrar = reg;
    CHECK(reg.empty() && !reg.full() && reg.capacity() == 3 && !slots[0]);
    CHECK(reg.indexOf(a) == 3 && !reg.contains(a) && !reg.tryAt(3));
    CHECK(reg.registerAtIndex(2, a) == S::Ok);
    CHECK(registrar.registerAuto(a) == S::Ok && reg.size() == 1);
    CHECK(reg.registerAtIndex(2, b) == S::Occupied);
    CHECK(reg.registerAtIndex(1, a) == S::Duplicate);
    CHECK(reg.registerAtIndex(3, b) == S::OutOfRange);
    CHECK(reg.regStatus() == S::Occupied && reg.size() == 1);
    reg.resetStatus();
    CHECK(reg.isOk() && registrar.registerAuto(b) == S::Ok);
    CHECK(reg.tryAt(0) == std::addressof(b) && reg.indexOf(a) == 2);

    int sum = 0;
    std::as_const(reg).forEachIndexed([&](const Page& p, std::size_t i) { sum += p.id + int(i); });
    CHECK(sum == 32);
    auto it = std::ranges::find(reg, 10, &Page::id);
    CHECK(it != reg.end() && it.index() == 2 && it->id == 10);
    int calls = 0;
    reg.forEach([&](Page&) {
        ++calls;
        return true;
    });
    CHECK(calls == 1);
    CHECK(reg.registerAuto(c) == S::Ok && reg.full());
    CHECK(reg.registerAuto(a) == S::Ok && reg.registerAuto(d) == S::NoFreeSlot);
    CHECK(reg.unregister(b) && !reg.unregister(b) && !reg.unregisterAtIndex(3));
    CHECK(reg.registerAuto(d) == S::Ok && reg.indexOf(d) == 0);
    reg.clear();
    CHECK(reg.empty() && reg.begin() == reg.end() && reg.regStatus() == S::NoFreeSlot);

    mem::StaticRegistry<Page, 1> one;
    mem::IRegistry<Page>& base = one;
    CHECK(base.registerAuto(a) == S::Ok && base.tryAt(0) == std::addressof(a));
    mem::StaticRegistry<Page, 0> zero;
    CHECK(zero.empty() && zero.full() && zero.registerAuto(a) == S::NoFreeSlot);
    return 0;
}
