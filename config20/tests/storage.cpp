#include <config/manager.hpp>
#include <type_traits>

namespace {
namespace storage = io::storage;
using Status = storage::Status;
using Phase = storage::Phase;
using Document = unsigned;
using Result = storage::Result<Document>;

static_assert(Result{}.status == Status::Failed && !Result{}.published());
static_assert(std::is_same_v<decltype(Result::file), io::fs::Status>);
static_assert(std::is_same_v<decltype(Result::cleanup), io::fs::Status>);
static_assert(std::is_same_v<decltype(Result::sync), io::Status>);

struct Source {
    unsigned version = 1;
    Document current = 42;
    unsigned revision() const { return version; }
    unsigned snapshot(Document& dst) const {
        dst = current;
        return version;
    }
};

struct Store final : storage::IStorage<Document> {
    unsigned writes = 0;
    bool failRead = true;
    Result read(std::string_view, Document& dst) override {
        dst = 73; // A failed decode may already have touched the staging buffer.
        Result r;
        r.file = io::fs::Status::Ok;
        r.phase = failRead ? Phase::Decode : Phase::Done;
        if (failRead)
            r.codec.result = io::CResult::InvalidFormat;
        else
            r.status = Status::Loaded;
        return r;
    }
    Result write(std::string_view, const Document&, storage::WriteMode) override {
        ++writes;
        Result r;
        r.status = Status::SavedWithWarning;
        r.phase = Phase::Cleanup;
        r.file = r.cleanup = io::fs::Status::AccessDenied;
        return r;
    }
};
} // namespace

int main() {
    using C = config::Status;
    Store store;
    Source source;
    Document staging{};
    config::ConfigManager<Document, Source, 16> manager(source, staging);
    if (manager.prepareSaveAs(store, "/a") != C::Ok)
        return 1;
    const auto warning = manager.operation().execute();
    if (!warning.published() || manager.complete(warning) != C::SavedWithWarning)
        return 2;
    if (manager.busy() || manager.modified() || manager.path() != "/a")
        return 3;
    if (manager.complete(warning) != C::InvalidState || store.writes != 1)
        return 4;

    if (manager.prepareLoad(store, "/b") != C::Ok)
        return 5;
    if (manager.complete(manager.operation().execute()) != C::Failed)
        return 6;
    if (manager.buffer() || manager.busy() || manager.path() != "/a" || source.current != 42)
        return 7;

    store.failRead = false;
    if (manager.prepareLoad(store, "/b") != C::Ok)
        return 8;
    const auto loaded = manager.operation().execute();
    if (loaded.published() || manager.complete(loaded) != C::Ok)
        return 9;
    if (!manager.buffer() || *manager.buffer() != 73 || manager.path() != "/a")
        return 10;
    source.current = *manager.buffer();
    if (manager.accept(++source.version) != C::Ok || manager.path() != "/b")
        return 11;
    if (manager.accept(source.version) != C::InvalidState || manager.buffer())
        return 12;
    return 0;
}
