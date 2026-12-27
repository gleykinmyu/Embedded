#include "nexService.hpp"
#include "mockStream.hpp"
namespace nex::detail {
struct UploadAccess {
    static bool enqueue(TftUpload& upload, Application& app, uint32_t size, TftUpload::Options options) {
        Transaction tx;
        if (!upload.prepare(tx, size, options)) return false;
        if (app.enqueue(tx)) return true;
        upload.busy_ = false;
        return false;
    }
};
}
#include "nex/reader20.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        std::abort(); \
    } \
} while (false)

namespace {

std::uint32_t ticks = 0;
std::uint32_t clockMs() noexcept { return ticks; }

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
    CHECK(app.assumeBkcmdAfterSync(nex::BkCmd::Off));
    uint8_t data[9]{};
    nex::AppFileSystem files(app);
    files.file_read_t("\"sd0/log.txt\"", 0, data, sizeof(data), 1);
    app.update();
    stream.rx = {'1', '2', '3', '4'};
    app.update();
    CHECK(app.results.empty() && data[3] == '4');
    stream.rx = {'5', '6', '7', '8', '9', 0x37, 0x4b};
    app.update();
    CHECK(app.results.back() == App::Result::Success);
    CHECK(std::string(reinterpret_cast<const char*>(data), sizeof(data)) == "123456789");
}

void checkPanelFileCrc() {
    MockStream stream;
    stream.writeBudget = 200;
    App app(stream);
    CHECK(app.assumeBkcmdAfterSync(nex::BkCmd::Off));
    uint8_t data[193]{};
    nex::AppFileSystem files(app);
    files.file_read_t("\"ram/nx43a9.bin\"", 30, data, sizeof(data), 10);
    app.update();
    for (unsigned i = 30; i < 223; ++i)
        stream.rx.push_back(uint8_t((i * 73) ^ (i >> 4)));
    // Actual NX4827P043_011C trailer for this slice.
    stream.rx.insert(stream.rx.end(), {0x7d, 0x16, 0x0b, 0xe2});
    for (unsigned i = 0; i < 16 && app.results.empty(); ++i)
        app.update();
    CHECK(app.results == std::vector<App::Result>{App::Result::Success});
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

void checkTransferDeadlinePhases() {
    using Result = App::Result;
    const uint8_t sample = 42;
    for (bool stallWrite : {false, true}) {
        MockStream stream;
        stream.writeBudget = 200;
        App app(stream);
        nex::AppEeprom(app).write_t(0, &sample, 1);
        app.update();
        stream.rx = {0xfe, 0xff, 0xff, 0xff};
        app.update();
        if (stallWrite)
            stream.writeBudget = 0;
        app.update();
        ticks += 21;
        app.update();
        CHECK(app.results.size() == 1);
        CHECK(app.results[0] == (stallWrite ? Result::TxError : Result::Timeout));
    }

    MockStream stream;
    stream.writeBudget = 200;
    App app(stream);
    CHECK(app.assumeBkcmdAfterSync(nex::BkCmd::Off));
    uint8_t data[2]{};
    nex::AppEeprom(app).read_t(0, data, sizeof(data));
    app.update();
    stream.rx = {sample};
    app.update();
    CHECK(data[0] == sample && app.results.empty());
    ticks += 21;
    app.update();
    CHECK(app.results == std::vector<Result>{Result::Timeout});
}

void checkFilePackets(bool separateAck) {
    MockStream stream;
    stream.writeBudget = 9000;
    App app(stream);
    nex::AppFileSystem files(app);
    std::vector<uint8_t> data(4097, 0x42);
    files.file_write_t("\"ram/file.bin\"", data.data(), static_cast<uint32_t>(data.size()));
    app.update();
    const auto preamble = stream.tx.size();
    stream.rx = {0xfe, 0xff, 0xff, 0xff};
    app.update();
    app.update();
    CHECK(stream.tx.size() == preamble + 12);
    CHECK(stream.tx[preamble] == 0x3a && stream.tx[preamble + 11] == 0x10);
    app.update();
    CHECK(stream.tx.size() == preamble + 12 + 4096);
    stream.rx = {0x05};
    app.update();
    app.update();
    const auto second = preamble + 12 + 4096;
    CHECK(stream.tx[second + 8] == 1 && stream.tx[second + 10] == 1);
    if (separateAck)
        stream.rx = {0x05, 0xfd, 0xff, 0xff, 0xff};
    else {
        stream.rx = {0xfd, 0xff};
        app.update();
        CHECK(app.results.empty());
        stream.rx = {0xff, 0xff};
    }
    app.update();
    CHECK(app.results.back() == App::Result::Success);
}

class Image final : public nex::TftSource {
public:
    bool waiting = false;
    bool wouldBlock() const noexcept override { return waiting; }
    std::size_t read(uint8_t* out, std::size_t capacity) noexcept override {
        if (waiting)
            return 0;
        const auto length = std::min<std::size_t>(capacity, 37);
        for (std::size_t i = 0; i < length; ++i)
            out[i] = static_cast<uint8_t>(consumed++);
        return length;
    }
    std::size_t consumed = 0;
};

void connectReply(MockStream& stream, const std::string& model) {
    const std::string reply = "comok 1,38024-0," + model + ",99,61488,SERIAL,16777216";
    stream.rx.insert(stream.rx.end(), reply.begin(), reply.end());
    stream.rx.insert(stream.rx.end(), {0xff, 0xff, 0xff});
}

nex::TftUpload::BaudResult setBaud(void* context, uint32_t baud) noexcept {
    static_cast<std::vector<uint32_t>*>(context)->push_back(baud);
    return nex::TftUpload::BaudResult::Ready;
}

struct ShortReader final : io::IByteReader {
    Image& image;
    explicit ShortReader(Image& source) : image(source) {}
    io::Result<std::size_t> read(io::Bytes out) noexcept override {
        const auto n = image.read(out.data(), out.size());
        return {image.waiting ? io::Status::WouldBlock :
                image.consumed == 4099 ? io::Status::EndOfStream : io::Status::Ok, n};
    }
};
void checkUpload() {
    MockStream stream;
    stream.writeBudget = 10000;
    App app(stream);
    Image image;
    ShortReader reader(image);
    nex::ReaderSource source(reader);
    nex::TftUpload upload(source);
    std::vector<uint32_t> speeds;
    CHECK(nex::detail::UploadAccess::enqueue(upload, app, 4099, {"NX4024T032_011R", 9600, 115200, 200, setBaud, &speeds}));
    CHECK(!nex::detail::UploadAccess::enqueue(upload, app, 1, {}));
    app.requestCurrentPage();
    app.update();
    connectReply(stream, "NX4024T032_011R");
    app.update();
    app.update();
    CHECK(speeds == std::vector<uint32_t>{115200});
    const std::string wire(stream.tx.begin(), stream.tx.end());
    CHECK(wire.find("connect") != std::string::npos);
    CHECK(wire.find("whmi-wri 4099,115200,0") != std::string::npos);
    const auto headerSize = stream.tx.size();
    stream.rx = {0x05};
    image.waiting = true;
    app.update();
    app.update();
    CHECK(image.consumed == 0 && upload.busy());
    image.waiting = false;
    for (unsigned i = 0; i < 160; ++i)
        app.update();
    CHECK(image.consumed == 4096 && upload.acknowledged() == 0 && upload.busy());
    CHECK(stream.tx.size() == headerSize + 4096);
    stream.rx = {0x05};
    for (unsigned i = 0; i < 5; ++i)
        app.update();
    CHECK(image.consumed == 4099 && upload.acknowledged() == 4096);
    CHECK(stream.tx.size() == headerSize + 4099);
    for (unsigned i=0; i<4099; ++i)
        CHECK(stream.tx[headerSize+i] == uint8_t(i));
    stream.rx = {0x05};
    app.update();
    app.update();
    CHECK((speeds == std::vector<uint32_t>{115200, 9600}));
    stream.rx = {0x88, 0xff, 0xff, 0xff};
    app.update();
    CHECK(upload.acknowledged() == 4099 && !upload.busy());
    CHECK(app.results == std::vector<App::Result>{App::Result::Success});
    app.update();
    CHECK(app.results.back() == App::Result::Sent);
}

void checkStreamTimeout() {
    MockStream stream;
    stream.writeBudget = 300;
    App app(stream);
    Image image;
    image.waiting = true;
    nex::TftUpload upload(image);
    nex::TftUpload::Options options{"NX4827P043_011C", 250000, 250000};
    options.probeOnly = true;
    CHECK(nex::detail::UploadAccess::enqueue(upload, app, 4096, options));
    app.update();
    connectReply(stream, options.expectedModel);
    app.update();
    CHECK(!upload.busy() && app.results.back() == App::Result::Success);
    CHECK(std::string(stream.tx.begin(), stream.tx.end()).find("whmi-wri") == std::string::npos);
    CHECK(app.resumeServicesAfterSync());
    options.probeOnly = false;
    CHECK(nex::detail::UploadAccess::enqueue(upload, app, 4096, options));
    app.update();
    connectReply(stream, options.expectedModel);
    app.update();
    app.update();
    stream.rx = {0x05};
    app.update();
    app.update();
    ticks += 21;
    app.update();
    CHECK(!upload.busy() && app.results.back() == App::Result::Timeout);
    CHECK(upload.acknowledged() == 0);
}

void checkUploadRejection() {
    MockStream stream;
    stream.writeBudget = 300;
    App app(stream);
    Image image;
    nex::TftUpload upload(image);
    const nex::TftUpload::Options options{"NX4024T032_011R", 9600, 9600};
    CHECK(nex::detail::UploadAccess::enqueue(upload, app, 16, options));
    app.update();
    connectReply(stream, "NX3224T024");
    app.update();
    CHECK(app.results.back() == App::Result::PanelError && !upload.busy());
    const std::string wire(stream.tx.begin(), stream.tx.end());
    CHECK(wire.find("whmi-wri") == std::string::npos && image.consumed == 0);
    CHECK(app.resumeServicesAfterSync());
    CHECK(nex::detail::UploadAccess::enqueue(upload, app, 16, options));
    app.update();
    ticks += 20;
    app.update();
    CHECK(app.results.back() == App::Result::Timeout && !upload.busy());
}

} // namespace

int main() {
    checkTransparent();
    checkRaw();
    checkPanelFileCrc();
    checkRecovery();
    checkTransferDeadlinePhases();
    checkFilePackets(true);
    checkFilePackets(false);
    checkUpload();
    checkUploadRejection();
    checkStreamTimeout();
}
