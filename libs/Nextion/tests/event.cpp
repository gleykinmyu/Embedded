#include "nexEvent.hpp"

#include <type_traits>
#include <utility>

template<class App, class = void>
struct HasGet : std::false_type {};

template<class App>
struct HasGet<App, std::void_t<decltype(std::declval<App&>().get(std::declval<nex::SysVar<uint32_t>&>()))>>
    : std::true_type {};

static_assert(!HasGet<nex::Application>::value);
static_assert(!HasGet<nex::AppUI<2>>::value);

class Stream final : public BIF::IByteStream {
public:
    std::size_t write(const uint8_t*, std::size_t size) override { bytes += size; return size; }
    std::size_t read(uint8_t*, std::size_t) override { return 0; }
    std::size_t available() const override { return 0; }
    std::size_t availableForWrite() const override { return 512; }
    bool open(uint32_t) override { return true; }
    void close() override {}
    bool isOpen() override { return true; }
    void flush() override {}
    void purge() override {}
    void purgeOutput() override {}
    Status getStatus() override { return Status::OK; }
    void clearErrors() override {}
    std::size_t bytes = 0;
};

int main() {
    Stream stream;
    nex::AppUI<2> app(stream, {320, 240}, {[]() noexcept -> MISC::time_t { return 0; }});
    app.requestCurrentPage();
    app.update();
    return stream.bytes == 9 ? 0 : 1;
}
