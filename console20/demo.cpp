#include "app.hpp"
#include "cdc_model.hpp"
#include <serial/simulator.hpp>
#include <cassert>
#include <cstdio>
#include <string>
int main() {
    using namespace demo;
    Terminal usb(pums), other(uart);
    CdcStream c;
    serial::Simulator hw;
    serial::BufferedPort<serial::Simulator, 32, 4> port(hw);
    assert(port.open({}) == io::Status::Ok);
    assert(c.receive("help\r\ninfo\rstatus\ninput 2\rstats\n"));
    for (auto ch : Text("info\ninput 2\n")) {
        hw.inject(ch);
        port.irq();
    }
    std::string a, b;
    for (unsigned i = 0; i < 512; ++i) {
        usb.poll(c, {{7, 100, 4, true}, 101, "PUMS"});
        other.poll(port, {{}, 0, "UART"});
        if (c.used)
            c.complete(c.ticket, a);
        if (hw.pending())
            port.irq();
        uint8_t byte;
        if (hw.finish(byte))
            b += char(byte);
    }
    assert(b == "UART\r\n.\r\nERR unknown\r\n.\r\n");
    assert(a.starts_with(
        "help\r\ninfo\r\nstatus\r\nstats\r\ninput N\r\n.\r\nPUMS\r\n.\r\ngen=7 ms=100 inputs=4\r\n.\r\n1\r\n.\r\ncalls=5 "));
    assert(port.close() == io::Status::Ok);
    printf("Console=%zu View=%zu CDC=%zu UART=%zu Table=%zu\nUSB\n%sUART\n%s", sizeof usb,
           sizeof(View), sizeof c, sizeof port, sizeof commands, a.c_str(), b.c_str());
}
