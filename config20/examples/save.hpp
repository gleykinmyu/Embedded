#pragma once
#include <config/manager.hpp>
#include <io/storage/file_storage.hpp>
#include <job/job.hpp>

namespace config_example {
struct Data {
    std::uint8_t value{};
};
struct Source {
    Data current;
    std::uint64_t version{};
    auto revision() const { return version; }
    auto snapshot(Data& dst) const {
        dst = current;
        return version;
    }
};
struct Codec final : io::ICodec<Data> {
    io::CodecResult encode(io::IByteWriter& w, const Data& src, Diagnostic*) noexcept override {
        auto t = w.write({&src.value, 1});
        return {t && t.value == 1 ? io::CResult::Ok : io::CResult::StreamError, t.status,
                static_cast<io::StreamOffset>(t.value)};
    }
    io::CodecResult decode(io::IByteReader& r, Data& dst, Diagnostic*) noexcept override {
        auto t = r.read({&dst.value, 1});
        return {t && t.value == 1 ? io::CResult::Ok : io::CResult::StreamError, t.status,
                static_cast<io::StreamOffset>(t.value)};
    }
};
struct Document {
    using Job = job::Job<io::storage::Operation<Data>>;
    using Status = config::Status;
    Data buffer;
    config::ConfigManager<Data, Source> manager;
    Status status{};
    void completed(const io::storage::Result<Data>& result) {
        status = manager.complete(result);
        // UI handles Failed and SavedWithWarning separately. Load still needs
        // accept.
    }
    Job task;
    Document(const Source& source, job::IJobQueue& in, job::IJobQueue& out)
        : manager(source, buffer),
          task(manager.operation(), in, out,
               Job::Callback::create<Document, &Document::completed>(*this)) {}
    bool submit(io::storage::IStorage<Data>& store) {
        status = manager.named() ? manager.prepareSave() : manager.prepareSaveAs(store, "/data");
        if (status != Status::Ok)
            return false;
        if (task.submit())
            return true;
        status = manager.cancelPreparation();
        return false;
    }
    Status load(io::storage::IStorage<Data>& store) {
        auto prepared = manager.prepareLoad(store, "/data");
        if (prepared == Status::Ok)
            completed(manager.operation().execute());
        return prepared == Status::Ok ? status : prepared;
    }
};
} // namespace config_example
