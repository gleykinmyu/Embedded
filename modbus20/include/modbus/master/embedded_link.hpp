#pragma once
#include "master.hpp"
#include <modbus/transport/rtu.hpp>

namespace modbus::master {
class EmbeddedLink {
    modbus::RtuLink link;
    static Step convert(io::Status s) {
        return s == io::Status::Ok           ? Step::Ready
               : s == io::Status::WouldBlock ? Step::Pending
                                             : Step::Error;
    }

public:
    explicit EmbeddedLink(modbus::RtuTransport t) : link(t) {}
    Step transmit(const uint8_t* data, uint16_t n) { return convert(link.transmit({data, n})); }
    Step release() { return convert(link.cancel()); }
    Step receive(uint8_t* data, uint16_t cap, uint16_t& n) {
        auto r = link.receive({data, cap});
        if (!r)
            return convert(r.status);
        if (r.value.size > cap)
            return Step::Error;
        n = uint16_t(r.value.size);
        return Step::Ready;
    }
};
} // namespace modbus::master
