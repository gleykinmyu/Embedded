#include "nexService.hpp"
#include "mockStream.hpp"

#include <cstdlib>
#include <string>

#define CHECK(condition) do { if (!(condition)) std::abort(); } while (false)

namespace {

MISC::time_t ticks = 0;
MISC::time_t clockMs() noexcept { return ticks; }

class App final : public nex::ServiceApp<nex::Application> {
public:
    explicit App(MockStream& stream) : ServiceApp(stream, {320, 240}, {clockMs, 20}) {}
    void onCompletion(const Completion& completion) noexcept override { results.push_back(completion.result); }
    std::vector<Result> results;
};

void checkTransparent() {
    MockStream stream;
    stream.writeBudget = 200;
    App app(stream);
    nex::AppEeprom eeprom(app);
    const uint8_t bytes[]{0x00, 0xff, 0xff, 0xff, 0x05};
    eeprom.write_t(0, bytes, sizeof(bytes));
    app.requestCurrentPage();
    app.update();
    const auto preamble = stream.tx.size();
    CHECK(std::string(stream.tx.begin(), stream.tx.end()) == "wept 0,5\xff\xff\xff");
    stream.rx = {0xfe, 0xff, 0xff, 0xff};
    app.update();
    CHECK(stream.tx.size() == preamble);
    stream.writeBudget = 2;
    app.update();
    CHECK(stream.tx.size() == preamble + 2);
    stream.writeBudget = 200;
    app.update();
    CHECK(stream.tx.size() == preamble + sizeof(bytes) && app.results.empty());
    CHECK(std::equal(std::begin(bytes), std::end(bytes), stream.tx.begin() + preamble));
    stream.rx = {0xfd, 0xff, 0xff, 0xff};
    app.update();
    CHECK(app.results == std::vector<App::Result>{App::Result::Success});
    app.update();
    CHECK(app.results.back() == App::Result::Sent);
}

void checkRaw() {
    MockStream stream;
    stream.writeBudget = 200;
    App app(stream);
    app.bkcmd = nex::BkCmd::Off;
    app.update();
    uint8_t data[9]{};
    nex::AppFileSystem files(app);
    files.file_read_t("\"sd0/log.txt\"", 0, data, sizeof(data), 1);
    app.update();
    stream.rx = {'1', '2', '3', '4'};
    app.update();
    CHECK(app.results.size() == 1 && data[3] == '4');
    stream.rx = {'5', '6', '7', '8', '9', 0x37, 0x4b};
    app.update();
    CHECK(app.results.back() == App::Result::Success);
    CHECK(std::string(reinterpret_cast<const char*>(data), sizeof(data)) == "123456789");
}

void checkRecovery() {
    MockStream stream;
    stream.writeBudget = 200;
    App app(stream);
    nex::AppEeprom eeprom(app);
    const uint8_t byte = 42;
    eeprom.write_t(0, &byte, 1);
    app.requestCurrentPage();
    app.update();
    const auto preamble = stream.tx.size();
    ticks += 20;
    app.update();
    CHECK(app.results.back() == App::Result::Timeout);
    app.update();
    CHECK(stream.tx.size() == preamble);
    CHECK(app.resumeServicesAfterSync());
    app.update();
    CHECK(app.results.back() == App::Result::Sent);

    eeprom.write_t(0, &byte, 1);
    app.update();
    CHECK(app.cancelService());
    app.update();
    CHECK(app.results.back() == App::Result::Cancelled);
}

} // namespace

int main() {
    checkTransparent();
    checkRaw();
    checkRecovery();
}
