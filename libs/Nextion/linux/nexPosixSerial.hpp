#pragma once

#include "ibyte_stream.hpp"

namespace nex::linuxio {

/** Nonblocking Linux tty. The device path must remain valid for this object's lifetime. */
class Serial final : public BIF::IByteStream {
public:
    explicit Serial(const char* path) noexcept : path_(path) {}
    ~Serial() override { close(); }
    Serial(const Serial&) = delete;
    Serial& operator=(const Serial&) = delete;

    bool open(uint32_t baud) override;
    void close() override;
    bool isOpen() override;
    size_t write(const uint8_t* data, size_t size) override;
    size_t read(uint8_t* data, size_t size) override;
    size_t available() const override;
    size_t availableForWrite() const override;
    void purge() override;
    void purgeOutput() override;
    void flush() override;
    Status getStatus() override { return Status::OK; }
    void clearErrors() override { lastError_ = 0; }

    bool setBaud(uint32_t baud) noexcept;
    bool drain(unsigned timeoutMs) noexcept;
    bool waitReadable(int timeoutMs) const noexcept;
    [[nodiscard]] int lastError() const noexcept { return lastError_; }

private:
    short ready(short events, int timeoutMs) const noexcept;
    void purgeQueue(int direction) noexcept;
    void fail(int error) const noexcept;

    const char* path_;
    mutable int fd_ = -1;
    mutable int lastError_ = 0;
};

uint32_t steadyClockMs() noexcept;
void idleOneMillisecond() noexcept;

} // namespace nex::linuxio
