// ATmega328P link smoke test. No hardware I/O, flash programming or boot handoff.
#include <boot/heatshrink_update.hpp>
#include <stdlib.h>

// avr-libc does not provide the C++ deleting destructors' runtime hooks.
void operator delete(void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }

namespace {
using namespace boot;
struct Counter final : IFirmwareUpdate {
    uint32_t received{};
    Capabilities capabilities() const noexcept override { return {32768, 1}; }
    Status begin(ImageInfo) noexcept override {
        received = 0;
        return Status::Ok;
    }
    Status write(uint32_t pos, io::ConstBytes data) noexcept override {
        if (pos != received)
            return Status::OutOfRange;
        received += data.size();
        return Status::Ok;
    }
    Status finish() noexcept override { return received == 40 ? Status::Ok : Status::DataError; }
    Status activate() noexcept override { return Status::Ok; }
    void abort() noexcept override { received = 0; }
};
Counter sink;
HeatshrinkUpdate<8> decoder(sink);
UpdateManager<64, true> manager(decoder);
}

int main() {
    const uint8_t header[] = {'H','S','0','1',40,0,0,0,8,3};
    const uint8_t wire[] = {0xa0,0xd0,0x80,0x3c,0x03,0xc0,0x3c,0x03,0xc0,0x34};
    const uint8_t tag[12] = {1};
    const io::ConstBytes id{tag, sizeof tag};
    return manager.begin(1, {sizeof wire, {header, sizeof header}}, id) != Status::Ok ||
           manager.write(1, 0, {wire, 5}) != Status::Ok ||
           manager.resume(1, sizeof wire, id) != Status::Ok ||
           manager.write(1, 5, {wire + 5, 5}) != Status::Ok ||
           manager.finish(1) != Status::Ok || manager.activate(1) != Status::Ok;
}
