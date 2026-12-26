#include <mem/array.hpp>

constexpr auto squares = mem::makeArray<4>([](std::size_t i) noexcept { return i * i; });
static_assert(squares == std::array<std::size_t, 4>{0, 1, 4, 9});
static_assert(noexcept(mem::makeArray<1>([](std::size_t) noexcept { return 1; })));

struct Channel {
    int& live;
    std::size_t index;
    const Channel* self;

    Channel(int& count, std::size_t i) : live(count), index(i), self(this) { ++live; }
    Channel(const Channel&) = delete;
    Channel(Channel&&) = delete;
    ~Channel() { --live; }
};

struct Owner {
    int& live;
    std::array<Channel, 3> channels;

    explicit Owner(int& count)
        : live(count), channels(mem::makeArray<3>([this](std::size_t i) {
              return Channel{live, i};
          }))
    {}
};

int main()
{
    int live = 0;
    const auto empty = mem::makeArray<0>([&](std::size_t i) { return Channel{live, i}; });
    if (!empty.empty() || live != 0)
        return 1;
    {
        Owner owner{live};
        if (live != 3)
            return 2;
        for (std::size_t i = 0; i < owner.channels.size(); ++i) {
            auto& c = owner.channels[i];
            if (c.index != i || c.self != &c || &c.live != &live)
                return 3;
        }
    }
    if (live != 0)
        return 4;

    int next = 0;
    auto ordered = mem::makeArray<3>([&](std::size_t) { return ++next; });
    return ordered == std::array<int, 3>{1, 2, 3} ? 0 : 5;
}
