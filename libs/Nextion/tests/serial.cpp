#include "linux/nexPosixSerial.hpp"
#include "nexEvent.hpp"

#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#define CHECK(condition) do { if (!(condition)) std::abort(); } while (false)

int main() {
    const int master = ::posix_openpt(O_RDWR | O_NOCTTY);
    CHECK(master >= 0 && ::grantpt(master) == 0 && ::unlockpt(master) == 0);
    nex::linuxio::Serial serial(::ptsname(master));
    CHECK(serial.open(250000));
    CHECK(serial.setBaud(115200) && serial.availableForWrite() == 1);

    nex::Application app(serial, {320, 240},
        {nex::linuxio::steadyClockMs, 100, nex::linuxio::idleOneMillisecond});
    app.requestCurrentPage();
    app.update();

    uint8_t outgoing[32]{};
    pollfd ready{master, POLLIN, 0};
    CHECK(::poll(&ready, 1, 1000) == 1);
    CHECK(::read(master, outgoing, sizeof(outgoing)) == 9);
    CHECK(outgoing[0] == 's' && outgoing[8] == 0xff);
    CHECK(serial.drain(100));

    const uint8_t part[]{0x66, 3};
    const uint8_t end[]{0xff, 0xff, 0xff};
    CHECK(::write(master, part, sizeof(part)) == sizeof(part));
    CHECK(serial.waitReadable(100));
    app.update();
    CHECK(app.currentPage() == 0xff);
    CHECK(::write(master, end, sizeof(end)) == sizeof(end));
    CHECK(serial.waitReadable(100));
    app.update();
    CHECK(app.currentPage() == 3);
    CHECK(serial.read(outgoing, sizeof(outgoing)) == 0 && serial.isOpen());
    CHECK(::write(master, part, sizeof(part)) == sizeof(part));
    CHECK(serial.waitReadable(100));
    serial.purge();
    CHECK(serial.available() == 0);
    ::close(master);
    CHECK(!serial.isOpen() && serial.lastError() == EIO);
}
