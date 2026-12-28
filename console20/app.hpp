#pragma once
#include <console/console.hpp>
namespace demo {
using namespace svc;
struct Snapshot {
    uint32_t generation, ms, inputs;
    bool valid;
};
struct View {
    Snapshot sample;
    uint32_t now;
    Text product;
};
using Entry = Command<View>;
using Table = std::span<const Entry>;
using Terminal = Console<View>;
inline void help(Reply& r, Text, const View&, const Counters&, Table t) noexcept {
    bool first = true;
    for (auto& e : t) {
        if (!first)
            r.add("\r\n");
        first = false;
        r.add(e.name);
        r.add(e.usage);
    }
}
inline void info(Reply& r, Text, const View& v, const Counters&, Table) noexcept {
    r.add(v.product);
}
inline bool fresh(Reply& r, const View& v) noexcept {
    if (!v.sample.valid) {
        r.add("ERR invalid");
        return false;
    }
    if (v.now - v.sample.ms > 1000) {
        r.add("ERR stale");
        return false;
    }
    return true;
}
inline void status(Reply& r, Text, const View& v, const Counters&, Table) noexcept {
    if (!fresh(r, v))
        return;
    r.field("gen=", v.sample.generation);
    r.field(" ms=", v.sample.ms);
    r.field(" inputs=", v.sample.inputs);
}
inline void stats(Reply& r, Text, const View&, const Counters& c, Table) noexcept {
    r.field("calls=", c.calls);
    r.field(" bad=", c.bad);
    r.field(" long=", c.longLines);
    r.field(" full=", c.full);
    r.field(" lost=", c.lost);
    r.field(" errors=", c.errors);
    r.field(" peak=", c.peak);
    r.field(" line=", c.linePeak);
    r.field(" blocked=", c.blocked);
    r.field(" aborted=", c.aborted);
}
inline void input(Reply& r, Text arg, const View& v, const Counters&, Table) noexcept {
    if (arg.size() != 1 || arg[0] < '0' || arg[0] > '7') {
        r.add("ERR args");
        return;
    }
    if (fresh(r, v))
        r.number((v.sample.inputs >> (arg[0] - '0')) & 1u);
}
inline constexpr Entry commands[] = {{"help", "", false, help},
                                     {"info", "", false, info},
                                     {"status", "", false, status},
                                     {"stats", "", false, stats},
                                     {"input", " N", true, input}};
inline constexpr Table uart = Table(commands).first(4), pums = commands;
}
