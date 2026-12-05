#include "nexPosixSerial.hpp"

#include <asm/termbits.h>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace nex::linuxio {

void Serial::fail(int error) const noexcept {
    lastError_ = error;
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

bool Serial::open(uint32_t baud) {
    close();
    lastError_ = 0;
    if (path_ == nullptr || baud == 0u) {
        lastError_ = EINVAL;
        return false;
    }
    fd_ = ::open(path_, O_RDWR | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
    if (fd_ < 0) {
        lastError_ = errno;
        return false;
    }
    if (setBaud(baud))
        return true;
    close();
    return false;
}

bool Serial::setBaud(uint32_t baud) noexcept {
    if (fd_ < 0 || baud == 0u) {
        lastError_ = fd_ < 0 ? EBADF : EINVAL;
        return false;
    }
    termios2 config{};
    if (::ioctl(fd_, TCGETS2, &config) < 0) {
        lastError_ = errno;
        return false;
    }
    config.c_iflag = 0;
    config.c_oflag = 0;
    config.c_lflag = 0;
    config.c_cflag = BOTHER | CS8 | CREAD | CLOCAL;
    config.c_ispeed = baud;
    config.c_ospeed = baud;
    config.c_cc[VMIN] = 0;
    config.c_cc[VTIME] = 0;
    if (::ioctl(fd_, TCSETS2, &config) < 0) {
        lastError_ = errno;
        return false;
    }
    return true;
}

void Serial::close() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

short Serial::ready(short events, int timeoutMs) const noexcept {
    if (fd_ < 0)
        return 0;
    pollfd descriptor{fd_, events, 0};
    const int result = ::poll(&descriptor, 1, timeoutMs);
    if (result < 0 && errno != EINTR)
        fail(errno);
    if (result <= 0)
        return 0;
    if ((descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
        fail(EIO);
        return 0;
    }
    return descriptor.revents;
}

bool Serial::isOpen() {
    (void)ready(0, 0);
    return fd_ >= 0;
}

size_t Serial::write(const uint8_t* data, size_t size) {
    if (fd_ < 0 || size == 0)
        return 0;
    const auto sent = ::write(fd_, data, size);
    if (sent >= 0)
        return static_cast<size_t>(sent);
    if (errno != EAGAIN && errno != EINTR)
        fail(errno);
    return 0;
}

size_t Serial::read(uint8_t* data, size_t size) {
    if (fd_ < 0 || size == 0)
        return 0;
    const auto received = ::read(fd_, data, size);
    if (received >= 0)
        return static_cast<size_t>(received);
    if (errno != EAGAIN && errno != EINTR)
        fail(errno);
    return 0;
}

size_t Serial::available() const {
    if ((ready(POLLIN, 0) & POLLIN) == 0)
        return 0;
    int count = 0;
    if (::ioctl(fd_, FIONREAD, &count) < 0) {
        if (errno != EINTR)
            fail(errno);
        return 0;
    }
    return count > 0 ? static_cast<size_t>(count) : 0;
}

size_t Serial::availableForWrite() const {
    return (ready(POLLOUT, 0) & POLLOUT) != 0 ? 1u : 0u;
}

bool Serial::waitReadable(int timeoutMs) const noexcept {
    return timeoutMs >= 0 && (ready(POLLIN, timeoutMs) & POLLIN) != 0;
}

void Serial::purgeQueue(int direction) noexcept {
    if (fd_ >= 0 && ::ioctl(fd_, TCFLSH, direction) < 0 && errno != EINTR)
        fail(errno);
}

void Serial::purge() { purgeQueue(TCIFLUSH); }
void Serial::purgeOutput() { purgeQueue(TCOFLUSH); }
void Serial::flush() { (void)drain(20); }

bool Serial::drain(unsigned timeoutMs) noexcept {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (isOpen()) {
        int count = 0;
        if (::ioctl(fd_, TIOCOUTQ, &count) < 0) {
            if (errno != EINTR) {
                fail(errno);
                return false;
            }
        } else if (count == 0) {
            return true;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            lastError_ = ETIMEDOUT;
            return false;
        }
        idleOneMillisecond();
    }
    return false;
}

uint32_t steadyClockMs() noexcept {
    return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

void idleOneMillisecond() noexcept {
    (void)::poll(nullptr, 0, 1);
}

} // namespace nex::linuxio
