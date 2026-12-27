#include "testPort.hpp"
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

class Stream final : public TestStream {
public:
    std::size_t write(const uint8_t*, std::size_t size) override { bytes += size; return size; }
    std::size_t read(uint8_t*, std::size_t) override { return 0; }
    std::size_t available() const noexcept override { return 0; }
    std::size_t availableForWrite() const override { return 512; }
    bool open(uint32_t) override { return true; }
    void mockClose() override {}
    bool mockOpen() const override { return true; }
    void flush() override {}
    void purge() override {}
    void purgeOutput() override {}
    Status getStatus() override { return Status::OK; }
    void clearErrors() override {}
    std::size_t bytes = 0;
};

int main() {
    nex::detail::Queue<char, 3> queue;
    char value{};
    if (queue.pop(value) || !queue.push('a') || !queue.push('b') ||
        !queue.push('c') || queue.push('d') || queue.space() != 0) return 2;
    if (!queue.pop(value) || value != 'a' || !queue.push('d')) return 3;
    decltype(queue)::Linear runs[2]{};
    if (queue.peekLinear(runs) != 2 || runs[0].n != 2 || runs[1].n != 1 ||
        runs[0].data[0] != 'b' || runs[0].data[1] != 'c' || runs[1].data[0] != 'd') return 4;
    queue.drop(4);
    if (!queue.empty() || queue.peekLinear(runs)) return 5;

    static_assert(std::is_same_v<nex::MsTimer, timing::Timeout>);
    nex::MsTimer timer;
    timer.start(UINT32_MAX - 1, 2);
    timer.startOnce(0, 50);
    if (timer.timedOut(UINT32_MAX) || !timer.timedOut(0) || !timer.timedOut(1)) return 6;
    timer.stop();
    if (timer.timedOut(2)) return 7;

    // Only remove acknowledged text. Retry the wrapped segment unchanged.
    nex::detail::Queue<char, 1> single;
    if (!single.push('a') || single.push('b') || !single.pop(value) ||
        value != 'a' || !single.empty()) return 8;
    nex::detail::Queue<char, 3> retry;
    for (char c : {'a', 'b', 'c'}) if (!retry.push(c)) return 9;
    retry.drop(2);
    if (!retry.push('d') || !retry.push('e')) return 10;
    if (retry.peekLinear(runs) != 2) return 11;
    retry.drop(runs[0].n);
    if (retry.peekLinear(runs) != 1 || runs[0].n != 2 ||
        runs[0].data[0] != 'd' || runs[0].data[1] != 'e') return 12;
    static_assert(sizeof(nex::MsTimer) == sizeof(std::uint32_t));
    timer.start(UINT32_MAX - 1, 5);
    if (timer.timedOut(2) || !timer.timedOut(3) || !timer.timedOut(3 + nex::MsTimer::kMaxDuration)) return 13;
    timer.start(42, 0);
    if (!timer.timedOut(42)) return 14;

    Stream stream;
    nex::AppUI<2> app(stream, {320, 240}, {[]() noexcept -> std::uint32_t { return 0; }});
    app.requestCurrentPage();
    app.update();
    return stream.bytes == 9 ? 0 : 1;
}
