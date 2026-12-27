#include <mem/id_registry.hpp>

#include <cstdio>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            std::printf("line %d: %s\n", __LINE__, #expr);                                         \
            return 1;                                                                              \
        }                                                                                          \
    } while (false)

struct Widget {
    using Registry = mem::IIdRegistry<Widget, std::uint8_t, 1, 0>;
    std::uint8_t id{};

private:
    friend Registry;
    void setId(std::uint8_t value) noexcept { id = value; }
};

using S = mem::RegStatus;
using Reg = mem::IdRegistry<Widget, std::uint8_t, 1, 0>;
static_assert(!std::is_destructible_v<Widget::Registry>);
static_assert(std::is_final_v<Reg> && !std::has_virtual_destructor_v<Reg>);
using Static = mem::StaticIdRegistry<Widget, 4, std::uint8_t, 1, 0>;
static_assert(Reg::kMaxCapacity == 255);
static_assert(mem::IdRegistry<Widget, std::uint8_t, 10, 255>::kMaxCapacity == 245);
static_assert(mem::IdRegistry<Widget, std::uint8_t, 10, 0>::kMaxCapacity == 246);
static_assert(!std::is_move_constructible_v<Static>);
static_assert(std::is_same_v<decltype(std::declval<const Reg&>().get(0)), const Widget*>);

struct Section {
    std::uint8_t id = 255;
    void setId(std::uint8_t value) noexcept { id = value; }
};

struct Wide {
    std::uint64_t id{};
    void setId(std::uint64_t value) noexcept { id = value; }
};

int main() {
    Widget a, b, c;
    Static reg;
    Widget::Registry& numbered = reg;
    mem::IRegistry<Widget>& base = numbered;
    mem::IRegistrar<Widget>& automatic = reg;
    mem::IIdRegistrar<Widget, std::uint8_t>& explicitId = reg;
    CHECK(base.registerAuto(a) == S::Ok && a.id == 1);
    CHECK(base.registerAtIndex(3, b) == S::Ok && b.id == 4);
    CHECK(base.tryAt(3) == reg.get(4) && reg.find(b) == 4);
    CHECK(explicitId.registerAt(4, b) == S::Ok && reg.size() == 2);
    CHECK(reg.registerAt(0, c) == S::OutOfRange && reg.registerAt(4, c) == S::Occupied);
    CHECK(reg.registerAt(2, b) == S::Duplicate && b.id == 4 && reg.find(c) == 0);
    CHECK(reg.rebind(1, 0) == S::OutOfRange && reg.rebind(2, 1) == S::NotFound);
    CHECK(reg.rebind(1, 1) == S::Ok && reg.get(1) == &a && !c.id);
    CHECK(reg.rebind(1, 3) == S::Ok && a.id == 3 && !reg.get(1));
    CHECK(reg.rebind(3, 4) == S::Ok && a.id == 4 && b.id == 3);
    CHECK(reg.size() == 2 && reg.get(3) == &b && base.tryAt(3) == &a);
    CHECK(base.regStatus() == S::OutOfRange);
    base.resetStatus();
    CHECK(explicitId.registerAt(257, c) == S::OutOfRange && reg.regStatus() == S::OutOfRange);
    CHECK(reg.registerAt(-253, c) == S::OutOfRange && !reg.get(259));
    CHECK(!reg.unregisterAt(259) && reg.rebind(259, 1) == S::OutOfRange);

    int sum = 0;
    std::as_const(reg).forEachId([&](const Widget& w, std::uint8_t id) { sum += w.id + id; });
    CHECK(sum == 14);
    reg.forEachId([&](Widget&, std::uint8_t id) {
        sum += id;
        return true;
    });
    CHECK(sum == 17);
    CHECK(base.unregisterAtIndex(2) && b.id == 0);
    CHECK(automatic.registerAuto(b) == S::Ok && b.id == 1);
    CHECK(base.unregister(b) && b.id == 0);
    CHECK(explicitId.registerAt(2, c) == S::Ok && c.id == 2);
    CHECK(reg.unregisterAt(2) && !c.id);
    base.clear();
    CHECK(!a.id && !b.id && !c.id && reg.empty());

    std::array<Widget*, 255> slots{};
    Reg external{slots};
    CHECK(external.registerAt(255, a) == S::Ok && a.id == 255 && external.tryAt(254) == &a);
    CHECK(!external.idInRange(256) && external.get(255) == &a);
    external.clear();
    std::array<Widget*, 256> bad{&b};
    Reg rejected{bad};
    rejected.resetStatus();
    CHECK(rejected.capacity() == 0 && !rejected.isOk() && bad[0] == &b);
    CHECK(rejected.registerAuto(a) == S::OutOfRange && !a.id);

    Section section;
    mem::StaticIdRegistry<Section, 2> sections;
    CHECK(sections.registerAuto(section) == S::Ok && section.id == 0);
    CHECK(sections.registerAt(256u, section) == S::OutOfRange);
    CHECK(sections.get(0) == &section && sections.unregister(section) && section.id == 255);
    Wide w;
    mem::StaticIdRegistry<Wide, 2, std::uint64_t, UINT64_MAX - 1, 0> wide;
    CHECK(wide.registerAt(UINT64_MAX, w) == S::Ok && w.id == UINT64_MAX);
    CHECK(!wide.idInRange(-1) && !wide.get(-1) && !std::as_const(wide).get(-1));
    CHECK(!wide.unregisterAt(-1) && wide.registerAt(-1, w) == S::OutOfRange);
    CHECK(wide.rebind(-1, UINT64_MAX - 1) == S::OutOfRange);
    CHECK(wide.rebind(UINT64_MAX, -2) == S::OutOfRange);
    CHECK(wide.get(UINT64_MAX) == &w && w.id == UINT64_MAX);
    CHECK(wide.unregisterAt(UINT64_MAX) && w.id == 0);
    return 0;
}
