#include "app.hpp"
#include "cdc_model.hpp"
#include <cassert>
#include <string>
#include <serial/simulator.hpp>
using namespace demo;
using namespace std::string_literals;
struct Rig {
    Terminal t{pums};
    CdcStream c;
    View v{{7, 100, 4, true}, 101, "A"};
    std::string wire;
    Work step(bool drain = true) {
        auto w = t.poll(c, v);
        assert(!w.failed && w.rx + w.tx <= 32 && w.commands <= 2);
        if (drain && c.used)
            c.complete(c.ticket, wire);
        return w;
    }
    void send(Text s) {
        assert(c.receive(s));
        for (int i = 0; i < 512; i++) {
            auto w = step();
            if (!w.rx && !w.tx && !c.used)
                return;
        }
        assert(false);
    }
    void close() {
        c.disconnect();
        t.reset();
        c.online = true;
    }
};
void lines() {
    Text cmd = "info\r\n";
    for (size_t i = 0; i <= cmd.size(); ++i) {
        Rig r;
        r.send(cmd.substr(0, i));
        r.send(cmd.substr(i));
        assert(r.wire == "A\r\n.\r\n" && r.t.stats().calls == 1);
    }
    Rig r;
    for (char ch : cmd)
        r.send({&ch, 1});
    r.send("\n  \r\n  infx\bo  \rno\ninfo 1\ninput   2\ninput 1 2\ninput 8\n");
    assert(
        r.wire ==
        "A\r\n.\r\nA\r\n.\r\nERR unknown\r\n.\r\nERR args\r\n.\r\n1\r\n.\r\nERR args\r\n.\r\nERR args\r\n.\r\n");
    r.wire.clear();
    r.send("info\0\b\ninf\xffo\ninfo\t\n"s);
    assert(r.wire == "ERR input\r\n.\r\nERR input\r\n.\r\nERR input\r\n.\r\n" &&
           r.t.stats().bad == 3);
    for (int n : {47, 48, 49}) {
        Rig q;
        q.send("info" + std::string(n - 4, ' '));
        q.send("\r\ninfo\n");
        assert(q.wire == (n == 49 ? "ERR long\r\n.\r\nA\r\n.\r\n" : "A\r\n.\r\nA\r\n.\r\n"));
        assert(q.t.stats().longLines == unsigned(n == 49));
    }
    Rig q;
    q.send(std::string(49, ' '));
    q.send("info\b\b\rinfo\n");
    assert(q.wire == "ERR long\r\n.\r\nA\r\n.\r\n" && q.t.stats().calls == 1);
    q.wire.clear();
    std::string big(252, 'z');
    q.v.product = big;
    q.send("info\n");
    assert(q.wire == "ERR space\r\n.\r\n" && q.t.stats().full == 1);
}
void flow() {
    Rig r;
    r.c.capacity = 1;
    r.c.zero = true;
    assert(r.c.receive("help\ninfo\n"));
    assert(r.step().tx == 0);
    r.c.zero = false;
    r.c.stall = true;
    for (int i = 0; i < 10000; i++)
        assert(!r.step().tx);
    assert(r.t.stats().calls == 1 && r.t.stats().blocked == 10001);
    r.c.stall = false;
    for (int i = 0; i < 500; i++)
        r.step(i % 7 == 0);
    assert(r.wire == "help\r\ninfo\r\nstatus\r\nstats\r\ninput N\r\n.\r\nA\r\n.\r\n" &&
           r.t.stats().calls == 2);
    Rig q;
    q.send("in");
    q.close();
    q.send("fo\n");
    assert(q.wire == "ERR unknown\r\n.\r\n");
    q.wire.clear();
    assert(q.c.receive("help\ninfo\n"));
    q.step(false);
    assert(q.c.sync() == io::Status::WouldBlock);
    auto old = q.c.ticket;
    q.close();
    assert(q.c.receive("info\n"));
    q.step(false);
    q.c.complete(old, q.wire);
    assert(q.c.used && q.wire.empty());
    q.c.complete(q.c.ticket, q.wire);
    q.step();
    assert(q.wire == "A\r\n.\r\n" && q.c.cancelled == 1 && q.c.late == 1 && q.t.stats().calls == 2);
    q.c.disconnect();
    assert(q.t.poll(q.c, q.v).failed && q.t.stats().errors == 1);
}
void load() {
    Rig r;
    r.t.event(9);
    r.step();
    assert(r.wire.empty());
    r.t.events(true);
    std::string expected;
    unsigned issued = 0;
    for (unsigned tick = 1; tick <= 20000; tick++) {
        r.v = {{tick, tick * 2, tick % 256, true}, tick * 2, "A"};
        if (r.c.receive("status\n"))
            ++issued;
        r.t.event(tick);
        auto w = r.step(tick > 5000 && tick % 5 == 0);
        if (w.commands) {
            assert(w.commands == 1);
            expected += "gen=" + std::to_string(tick) + " ms=" + std::to_string(tick * 2) +
                        " inputs=" + std::to_string(tick % 256) + "\r\n.\r\n";
        }
    }
    // Drain any queued request with the final sample.
    for (int i = 0; i < 100; i++)
        if (r.step().commands)
            expected += "gen=20000 ms=40000 inputs=32\r\n.\r\n";
    assert(issued > 100 && issued == r.t.stats().calls);
    assert(r.wire == expected + "! event 1\r\n" && r.t.stats().lost == 19999);
    r.wire.clear();
    r.v.now += 1001;
    r.send("status\n");
    r.v.sample.valid = false;
    r.send("status\n");
    assert(r.wire == "ERR stale\r\n.\r\nERR invalid\r\n.\r\n");
}
void uartError() {
    serial::Simulator hw;
    serial::BufferedPort<serial::Simulator, 4, 4> port(hw);
    assert(port.open({}) == io::Status::Ok);
    Terminal t(uart);
    for (char b : Text("info\n")) {
        hw.inject(b);
        port.irq();
    }
    assert(t.poll(port, {}).failed && t.stats().calls == 0 &&
           port.status().has(serial::Error::RxOverflow));
}
void boundaries() {
    Rig r;
    assert(r.c.receive("info\ninfo\ninfo\n"));
    assert(r.step().commands == 2); // second reply waits for the first slot
    r.t.events(true);
    r.t.event(17);
    for (int i = 0; i < 20; i++)
        r.step();
    assert(r.wire == "A\r\n.\r\nA\r\n.\r\nA\r\n.\r\n! event 17\r\n");
    Rig s;
    s.c.capacity = 1;
    assert(s.c.receive("help\n"));
    s.step();
    s.t.events(true);
    s.t.event(4);
    for (int i = 0; i < 64; i++)
        s.step();
    assert(s.wire == "help\r\ninfo\r\nstatus\r\nstats\r\ninput N\r\n.\r\n! event 4\r\n");
    Rig q;
    q.v.now = 20;
    q.v.sample.ms = UINT32_MAX - 9;
    q.send("status\n");
    assert(q.wire == "gen=7 ms=4294967286 inputs=4\r\n.\r\n");
    serial::Simulator hw;
    serial::BufferedPort<serial::Simulator, 32, 32> port(hw);
    assert(port.open({}) == io::Status::Ok);
    for (auto b : Text("info\ninfo\ninfo\n")) {
        hw.inject(b);
        port.irq();
    }
    Terminal t(uart);
    auto w = t.poll(port, r.v);
    assert(w.commands == 2 && w.rx == 10 && w.tx == 12);
}
int main() {
    boundaries();
    lines();
    flow();
    load();
    uartError();
}
