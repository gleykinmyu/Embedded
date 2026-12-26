#pragma once


#include "testPort.hpp"
#include <algorithm>
#include <deque>
#include <vector>

class MockStream final : public TestStream {
public:
    std::deque<uint8_t> rx;
    std::vector<uint8_t> tx;
    std::size_t writeBudget = 0;
    bool opened = true;
    Status status = Status::OK;

    std::size_t write(const uint8_t* data, std::size_t size) override {
        const auto count = opened ? std::min(size, writeBudget) : 0;
        tx.insert(tx.end(), data, data + count);
        writeBudget -= count;
        return count;
    }
    std::size_t read(uint8_t* data, std::size_t size) override {
        const auto count = opened ? std::min(size, rx.size()) : 0;
        for (std::size_t i = 0; i < count; ++i) {
            data[i] = rx.front();
            rx.pop_front();
        }
        return count;
    }
    std::size_t available() const noexcept override { return rx.size(); }
    std::size_t availableForWrite() const override { return writeBudget; }
    void purge() override { rx.clear(); }
    void purgeOutput() override {}
    void flush() override {}
    bool open(uint32_t baud) override { return opened = baud != 0; }
    void mockClose() override { opened = false; }
    bool mockOpen() const override { return opened; }
    Status getStatus() override { return status; }
    void clearErrors() override { status = Status::OK; }
};
