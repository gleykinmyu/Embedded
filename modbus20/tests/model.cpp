#ifdef NDEBUG
#undef NDEBUG
#endif
#include <modbus/bank.hpp>
#include <cassert>

namespace {
using namespace modbus;

struct Speed : I16 {};
struct Energy : U32<> {};
struct Offset : I32<WordOrder::LowFirst> {};
struct Voltage : F32<> {};
struct Config : Registers<3> {};
struct Header : BlockField<3> {};
struct Reading : I16 {};
struct Counter : U16 {};
struct Sensor : U16 {};
struct Alarm : Bit {};
struct Button : Bit {};
struct Enabled : Bit {};

using Model = Bank<3, Holding<Speed, Energy, Offset, Voltage, Config, Header>,
                   Input<Sensor, Event<Reading, Deadband<5>>, Event<Counter, Manual>>,
                   Discrete<Alarm, Event<Button>>, Coils<Enabled>>;
static_assert(Model::kAreaCount == 4 && Model::kEventCount == 9);
static_assert(Model::offset<Energy>() == 3 && Model::offset<Config>() == 21);
static_assert(Model::offset<Header>() == 30 && Model::kHoldingRegs == 33);
static_assert(Model::eventOffset<Counter>() == 3 && Model::eventOffset<Button>() == 6);

struct Lock {
    unsigned depth = 0, hooks = 0;
    void lock() {
        assert(!depth);
        ++depth;
    }
    void unlock() {
        assert(depth == 1);
        --depth;
    }
    static void written(void* p) {
        auto& lock = *static_cast<Lock*>(p);
        assert(!lock.depth);
        ++lock.hooks;
    }
};

void access() {
    AreaSpec table[4]{};
    Lock mutex;
    RegisterAccess regs(table, 4, LockRef::from(mutex));
    Model bank;
    assert(!bank.register_mb(regs, {.holding = 0, .input = 0, .discrete = 0, .coils = 65534}));
    assert(!regs.size());
    assert(bank.register_mb(regs, {.holding = 0, .input = 0, .discrete = 0, .coils = 65533}));
    regs.set_write_hook(&Lock::written, &mutex);
    assert(regs.size() == 4 && regs.freeze());
    assert(!bank.register_mb(regs, 100, 100, 100, 100));

    {
        auto guard = regs.lock();
        assert(mutex.depth == 1);
        bank.set<Speed>(0, -2);
        bank.set<Energy>(0, 0x12345678u);
        bank.set<Offset>(0, -2);
        bank.set<Voltage>(0, -1.5f);
        const uint16_t data[3] = {1, 2, 3};
        bank.set<Config>(1, data);
        bank.set<Header>(2, 55);
        assert(bank.get<Speed>(0) == -2 && bank.get<Voltage>(0) == -1.5f);
        assert(bank.get<Offset>(0) == -2 && bank.get<Energy>(0) == 0x12345678u);
        assert(bank.get<Config>(1)[2] == 3 && bank.get<Header>(2) == 55);
    }
    uint16_t words[33]{};
    assert(regs.holding(0, 33, words) == Result::Ok);
    assert(words[0] == 0xfffe && words[3] == 0x1234 && words[4] == 0x5678);
    assert(words[9] == 0xfffe && words[10] == 0xffff);
    assert(words[15] == 0xbfc0 && words[16] == 0 && words[26] == 3 && words[32] == 55);
    assert(regs.holding(0, 1, nullptr) == Result::DeviceFailure);
    assert(regs.input(0, 0, words) == Result::IllegalAddress);
    bank.dirty().clear();
    const uint16_t update[] = {0xabcd, 0x7654};
    assert(regs.writeHolding(32, 2, update) == Result::IllegalAddress);
    assert(bank.get<Header>(2) == 55 && !bank.dirty().any() && !mutex.hooks);
    assert(regs.writeHolding(4, 2, update) == Result::Ok);
    assert(bank.get<Energy>(0) == 0x1234abcd && bank.get<Energy>(1) == 0x76540000);
    unsigned mask = 0;
    bank.dirty().take([&](size_t i) { mask |= 1u << i; });
    assert(mask == 3 && mutex.hooks == 1);
    assert(regs.writeHolding(30, 2, update) == Result::Ok);
    mask = 0;
    bank.dirty().take([&](size_t i) { mask |= 1u << i; });
    assert(mask == 7 && mutex.hooks == 2);

    const uint8_t on = 1;
    assert(regs.writeCoils(65535, 1, &on) == Result::Ok && mutex.hooks == 3);
    assert(bank.get<Enabled>(2));
    uint8_t result = 255;
    assert(regs.coils(65533, 3, &result) == Result::Ok && result == 4);
    assert(regs.writeCoils(65535, 2, &on) == Result::IllegalAddress);
    bank.set<Alarm>(2, true);
    bank.set<Button>(0, true);
    assert(regs.discrete(1, 4, &result) == Result::Ok && result == 6);
    assert(!mutex.depth && mutex.hooks == 3);
}

void events() {
    Model bank;
    bank.dirty().clear();
    unsigned descriptors = 0;
    Model::describe({.input = 100, .discrete = 20},
                    [&](int type, uint32_t addr, size_t n, int bytes) {
                        assert(n == 3);
                        if (descriptors < 2)
                            assert(type == 4 && bytes == 2 && addr == 103 + descriptors * 3);
                        else
                            assert(type == 2 && bytes == 1 && addr == 23);
                        ++descriptors;
                    });
    assert(descriptors == 3);
    auto empty = [](size_t, uint16_t) { assert(false); };
    bank.set<Reading>(0, -12);
    bank.clearChanges();
    bank.set<Reading>(0, -10);
    bank.set<Reading>(0, -8);
    bank.set<Counter>(0, 10);
    bank.set<Button>(0, false);
    bank.drain(empty);
    bank.set<Reading>(0, -7);
    bank.set<Reading>(0, -6);
    bank.touch<Counter>(0);
    bank.set<Counter>(0, 20);
    bank.set<Button>(2, true);
    bank.set<Button>(2, true);
    assert(!bank.dirty().any());
    size_t count = 0;
    bank.drain([&](size_t i, uint16_t v) {
        assert((i == 0 && v == uint16_t(-6)) || (i == 3 && v == 20) || (i == 8 && v == 1));
        ++count;
    });
    assert(count == 3);
    bank.set<Reading>(0, -2);
    bank.drain(empty);
    bank.set_and_mark<Button>(1, true);
    assert(bank.dirty().any());
    bank.drain([](size_t index, uint16_t value) { assert(index == 7 && value == 1); });
    bank.drain(empty);
    bank.reset_for_test();
    bank.drain(empty);
    assert(!bank.get<Button>(1) && !bank.dirty().any());
}

void unifiedAccess() {
    Lock mutex;
    AreaSpec table[4]{};
    RegisterAccess regs(table, 4, LockRef::from(mutex), RegisterLayout::Unified);
    regs.set_write_hook(&Lock::written, &mutex);
    auto provider = [](void* ctx, uint16_t off, uint16_t n, uint16_t* dst) {
        assert(static_cast<Lock*>(ctx)->depth == 1 && n == 1);
        if (!off)
            return Result::DeviceFailure;
        *dst = off;
        return Result::Ok;
    };
    AreaSpec computed{AreaType::Input, 65534, 2, nullptr, nullptr, &mutex, nullptr, provider};
    uint16_t word = 42;
    auto invalid = computed;
    invalid.mem = &word;
    assert(!regs.add_areas(&invalid, 1));
    invalid = computed;
    invalid.type = AreaType::Holding;
    assert(!regs.add_areas(&invalid, 1));
    assert(regs.add_areas(&computed, 1));
    AreaSpec adjacent{AreaType::Holding, 65533, 1, &word};
    assert(!regs.add_areas(&adjacent, 1) && regs.size() == 1);
    uint8_t coil = 0, discrete = 1, bit = 0;
    const AreaSpec extra[] = {{AreaType::Holding, 65532, 1, &word},
                              {AreaType::Coils, 65535, 1, &coil},
                              {AreaType::Discrete, 65535, 1, &discrete}};
    assert(regs.add_areas(extra, 3) && regs.freeze());
    uint16_t out[2]{};
    assert(regs.input(65532, 1, out) == Result::Ok && out[0] == 42);
    assert(regs.holding(65534, 1, out) == Result::DeviceFailure && !mutex.depth);
    assert(regs.holding(65535, 1, out) == Result::Ok && out[0] == 1 && !mutex.depth);
    assert(regs.input(65535, 2, out) == Result::IllegalAddress);
    assert(regs.writeHolding(65535, 1, out) == Result::IllegalAddress && !mutex.hooks);
    assert(regs.coils(65535, 1, &bit) == Result::Ok && !bit);
    assert(regs.discrete(65535, 1, &bit) == Result::Ok && bit == 1);
    assert(regs.writeHolding(65532, 1, out) == Result::Ok && word == 1 && mutex.hooks == 1);
}

void bounds() {
    Bank<1, Holding<Speed>> single;
    AreaSpec data[3]{};
    RegisterAccess regs(data, 3);
    assert(!single.register_mb(regs, Addresses{.holding = 65536}));
    assert(single.register_mb(regs, Addresses{.holding = 65535}));
    uint16_t v = 1;
    assert(regs.writeHolding(65535, 1, &v) == Result::Ok && single.get<Speed>(0) == 1);
    const AreaSpec bad[] = {{AreaType::Input, 0, 1, &v}, {AreaType::Holding, 65535, 1, &v}};
    assert(!regs.add_areas(bad, 2) && regs.size() == 1);
    assert(!regs.add_areas(bad, SIZE_MAX));
    assert(regs.freeze() && !regs.add_areas(bad, 1));

    Bank<35, Holding<>, Input<Event<Counter>>> many;
    many.dirty().clear();
    many.dirty().mark_range(31, SIZE_MAX);
    size_t idx = 31;
    many.dirty().take([&](size_t i) {
        assert(i == idx);
        ++idx;
    });
    assert(idx == 35);
    many.set<Counter>(34, 77);
    many.drain([&](size_t i, uint16_t x) {
        assert(i == 34 && x == 77);
        ++idx;
    });
    assert(idx == 36);
}
} // namespace

int main() {
    access();
    unifiedAccess();
    events();
    bounds();
}
