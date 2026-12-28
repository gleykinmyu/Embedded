#pragma once
#include <modbus/protocol/nano_core.hpp>
#include <modbus/register_access.hpp>

namespace modbus {
class NanoBackend : public NanoCore {
    static nmbs_error result(Result r) {
        switch (r) {
        case Result::Ok:
            return NMBS_ERROR_NONE;
        case Result::IllegalAddress:
            return NMBS_EXCEPTION_ILLEGAL_DATA_ADDRESS;
        case Result::IllegalValue:
            return NMBS_EXCEPTION_ILLEGAL_DATA_VALUE;
        default:
            return NMBS_EXCEPTION_SERVER_DEVICE_FAILURE;
        }
    }
    static RegisterAccess& regs(void* ctx) { return *static_cast<RegisterAccess*>(ctx); }

    static nmbs_callbacks setup(RegisterAccess& model) {
        nmbs_callbacks cb;
        nmbs_callbacks_create(&cb);
        cb.arg = &model;
        cb.read_holding_registers = [](uint16_t a, uint16_t n, uint16_t* v, uint8_t, void* c) {
            return result(regs(c).holding(a, n, v, Access::Read));
        };
        cb.read_input_registers = [](uint16_t a, uint16_t n, uint16_t* v, uint8_t, void* c) {
            return result(regs(c).input(a, n, v));
        };
        cb.read_discrete_inputs = [](uint16_t a, uint16_t n, uint8_t* v, uint8_t, void* c) {
            return result(regs(c).discrete(a, n, v));
        };
        cb.read_coils = [](uint16_t a, uint16_t n, uint8_t* v, uint8_t, void* c) {
            return result(regs(c).coils(a, n, v, Access::Read));
        };
        cb.write_single_register = [](uint16_t a, uint16_t v, uint8_t, void* c) {
            return result(regs(c).writeHolding(a, 1, &v));
        };
        cb.write_single_coil = [](uint16_t a, bool v, uint8_t, void* c) {
            uint8_t bit = v;
            return result(regs(c).writeCoils(a, 1, &bit));
        };
        cb.write_multiple_registers = [](uint16_t a, uint16_t n, const uint16_t* v, uint8_t,
                                         void* c) { return result(regs(c).writeHolding(a, n, v)); };
        cb.write_multiple_coils = [](uint16_t a, uint16_t n, const uint8_t* v, uint8_t, void* c) {
            return result(regs(c).writeCoils(a, n, v));
        };

        return cb;
    }

public:
    NanoBackend(RegisterAccess& model, uint8_t id) : NanoCore(id, setup(model)) {}
    static uint16_t dispatch(void* ctx, const uint8_t* q, uint16_t n, uint8_t* out, uint16_t cap) {
        return ctx ? static_cast<NanoBackend*>(ctx)->process(q, n, out, cap) : 0;
    }
};
} // namespace modbus
