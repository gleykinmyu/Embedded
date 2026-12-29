#include "fixture.hpp"
#include <boot/modbus.hpp>
#include <iostream>
#include <string>

using namespace boot;
using modbus::Result;
int main() {
    Flash flash;
    Auth auth;
    SingleSlot slot(flash, auth);
    UpdateManager<> manager(slot);
    ModbusAdapter<> bus(manager, 1);
    modbus::AreaSpec areas[2]{};
    modbus::RegisterAccess regs(areas, 2);
    assert(bus.bind(regs, 8200, 8330) && regs.freeze());
    uint32_t now = 0;
    auto clock = [&] { return now; };
    uint16_t words[123]{};
    assert(regs.input(8330, 6, words) == Result::IllegalAddress);
    assert(regs.writeHolding(8200, 4, words) == Result::IllegalValue);
    assert(regs.writeHolding(8201, 5, words) == Result::IllegalValue);
    // Simulate expiry of a Modbus owner and ownership by another adapter.
    std::array<uint8_t, 135> bytes{42};
    auto m = make(bytes);
    assert(manager.begin(1, {135, m}) == Status::Ok);
    now = 15000;
    assert(!bus.poll(clock) && manager.progress().state == State::Idle);
    assert(manager.begin(2, {135, m}) == Status::Ok);
    bus.reset();
    assert(manager.owns(2) && manager.cancel(2) == Status::Ok);
    // Python drives real register callbacks, one line per FC16 or FC04.
    char op;
    unsigned addr;
    std::string arg;
    while (std::cin >> op >> addr >> arg) {
        if (op == 'W') {
            assert(arg.size() % 4 == 0 && arg.size() <= sizeof(words) * 2);
            for (size_t i = 0; i < arg.size() / 4; ++i)
                words[i] = uint16_t(std::stoul(arg.substr(4 * i, 4), nullptr, 16));
            assert(regs.writeHolding(addr, arg.size() / 4, words) == Result::Ok);
            assert(!bus.poll(clock));
            if (manager.owns(1))
                assert(manager.begin(2, {135, m}) == Status::AccessDenied);
            std::cout << "OK" << std::endl;
        } else {
            unsigned n = std::stoul(arg);
            assert(n <= 11 && regs.input(addr, n, words) == Result::Ok);
            bool activated = manager.progress().state == State::Activated;
            if (activated) {
                assert(!bus.poll(clock, false)); // failed ACK drain; read again
                assert(regs.input(addr, n, words) == Result::Ok);
            }
            assert(bus.poll(clock) == activated);
            for (unsigned i = 0; i < n; ++i)
                std::printf("%04x", unsigned(words[i]));
            puts("");
            std::fflush(stdout);
        }
    }
    return !(slot.bootable() && manager.progress().state == State::Activated);
}
