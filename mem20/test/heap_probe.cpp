// Compile without a test runner, startup code or I/O. Keep the concrete vtables
// and calls through both interfaces visible to the object-file symbol checker.
#include <mem/algorithm.hpp>
#include <mem/array.hpp>
#include <mem/bip_buffer.hpp>
#include <mem/ring_buffer.hpp>
#include <mem/id_registry.hpp>
#include <mem/intrusive_list.hpp>
#include <mem/poly_span.hpp>
#include <mem/range_allocator.hpp>

struct Item : mem::ListNode {
    std::uint8_t id{};
    void setId(std::uint8_t value) noexcept { id = value; }
};

template class mem::IRegistry<Item>;
template class mem::Registry<Item>;
template class mem::StaticRegistry<Item, 8>;
template class mem::IIdRegistry<Item>;
template class mem::IdRegistry<Item>;
template class mem::StaticIdRegistry<Item, 8>;
template class mem::IntrusiveList<Item>;
template class mem::RangeAllocator<int>;

int registerItem(mem::IRegistry<Item>& registry, Item& item) {
    const auto result = registry.registerAuto(item);
    registry.clear();
    return static_cast<int>(result);
}

extern "C" int mem20_probe(Item& item, std::size_t i) {
    std::array<Item*, 8> slots{};
    mem::Registry<Item> plain{slots};
    int result = registerItem(plain, item);
    mem::StaticIdRegistry<Item, 8> numbered;
    result += registerItem(numbered, item);
    auto items = mem::makeArray<8>([](std::size_t) { return Item{}; });
    mem::PolySpan<mem::ListNode> nodes{items};
    return result + int(mem::tryAt(nodes, i) != nullptr);
}

template class mem::detail::Buffer<std::uint8_t, 32, mem::Spsc, false>;
template class mem::detail::Buffer<std::uint8_t, 64, mem::Spsc, true>;
