#pragma once
#include <io/stream.hpp>
#include <cerrno>
#ifdef ESP_PLATFORM
#include <lwip/sockets.h>
#else
#include <sys/socket.h>
#endif

namespace boot {
// One borrowed, connected nonblocking socket. The application owns accept,
// authorization and close. The client half-closes after reading Activate.
class SocketStream final : public io::IByteStream {
    int fd_;
    static io::Result<std::size_t> result(int n) noexcept {
        if (n > 0)
            return {io::Status::Ok, std::size_t(n)};
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
            return {io::Status::WouldBlock, 0};
        return {n == 0 ? io::Status::EndOfStream : io::Status::IoError, 0};
    }

public:
    explicit SocketStream(int fd) : fd_(fd) {}
    io::Result<std::size_t> read(io::Bytes bytes) noexcept override {
        return result(::recv(fd_, bytes.data(), bytes.size(), MSG_DONTWAIT));
    }
    io::Result<std::size_t> write(io::ConstBytes bytes) noexcept override {
#ifdef MSG_NOSIGNAL
        constexpr int flags = MSG_DONTWAIT | MSG_NOSIGNAL;
#else
        constexpr int flags = MSG_DONTWAIT;
#endif
        return result(::send(fd_, bytes.data(), bytes.size(), flags));
    }
    io::Status sync() noexcept override {
        uint8_t b;
        return ::recv(fd_, &b, 1, MSG_DONTWAIT | MSG_PEEK) == 0 ? io::Status::Ok
                                                                : io::Status::WouldBlock;
    }
};
}
