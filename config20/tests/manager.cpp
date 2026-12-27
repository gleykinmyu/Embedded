#include "../../io20/tests/storage_fixture.hpp"
#include <config/manager.hpp>
#include <job/job.hpp>
#include <mutex>
using namespace fixture;
using namespace config;
using enum config::Status;
struct Source {
    std::uint64_t rev = 41;
    Record data{{65, 66}};
    auto revision() const { return rev; }
    auto snapshot(Record& dst) const {
        dst = data;
        return rev;
    }
    void edit() {
        ++rev;
        ++data.bytes[0];
    }
};
using Manager = ConfigManager<Record, Source, 16>;
struct Slot final : job::IJobQueue {
    job::IJob* ptr{};
    bool tryPush(job::IJob& j) override {
        if (ptr)
            return false;
        ptr = &j;
        return true;
    }
    job::IJob* pop() { return std::exchange(ptr, nullptr); }
};
struct Owner {
    Manager& m;
    Slot input, done;
    using Job = job::Job<io::storage::Operation<Record>>;
    Job task{m.operation(), input, done, Job::Callback::create<Owner, &Owner::receive>(*this)};
    explicit Owner(Manager& manager) : m(manager) {}
    void receive(const io::storage::Result<Record>& r) {
        CHECK(task.busy() && m.complete(r) == Ok);
    }
};
int main() {
    Temp dir;
    hostfs::create_directory(dir.root / "second");
    Volume a(dir.root.c_str()), b((dir.root / "second").c_str());
    CHECK(a.mount() == io::fs::Status::Ok && b.mount() == io::fs::Status::Ok);
    File f;
    Codec codec;
    io::storage::FileStorage<Record> one(a, f, codec, io::fs::BackupPolicy::Remove),
        two(b, f, codec, io::fs::BackupPolicy::Remove);
    Source source;
    Record buffer;
    Manager m(source, buffer);
    for (bool named : {false, true})
        for (bool dirty : {false, true}) {
            Source src;
            Manager restored(src, buffer);
            src.edit();
            CHECK(restored.restore(named ? &one : nullptr, named ? "file" : "", dirty) == Ok);
            CHECK(restored.restore(nullptr, "bad", false) == InvalidName);
            CHECK(restored.restore(&one, "", false) == InvalidName);
            CHECK(restored.named() == named && restored.modified() == dirty);
            CHECK(restored.prepareCopy() == Ok);
            CHECK(restored.restore(nullptr, "", false) == Busy);
            CHECK(restored.discard() == Ok);
            src.edit();
            CHECK(restored.modified());
        }
    Owner o(m);
    auto run = [&] { return m.complete(m.operation().execute()); };
    CHECK(!m.named() && !m.modified() && m.prepareSave() == NeedSaveAs);
    CHECK(m.accept(0) == InvalidState && m.discard() == InvalidState &&
          m.cancelPreparation() == InvalidState);
    CHECK(run() == InvalidState && !m.buffer());
    CHECK(m.prepareLoad(one, "") == InvalidName &&
          m.prepareLoad(one, "/123456789012345") == InvalidName);
    CHECK(m.prepareSaveAs(one, "/a") == Ok && m.busy() && !m.buffer());
    CHECK(m.prepareLoad(two, "/b") == Busy && m.accept(0) == InvalidState &&
          m.discard() == InvalidState);
    source.edit();
    CHECK(run() == Ok && m.path() == "/a" && m.modified() && dir.content("a") == "AB");
    CHECK(m.prepareSave() == Ok && run() == Ok && !m.modified());
    a.noRemove = true;
    CHECK(m.prepareSave() == Ok);
    source.edit();
    CHECK(run() == SavedWithWarning && m.modified() && dir.content("a") == "BB");
    a.noRemove = false;
    hostfs::remove(dir.root / "a.bak");
    CHECK(m.prepareSave() == Ok && run() == Ok && !m.modified());
    CHECK(m.prepareSave() == Ok);
    a.noRemove = true;
    CHECK(run() == SavedWithWarning && !m.modified());
    a.noRemove = false;
    source.edit();
    CHECK(m.prepareSaveAs(two, "/b") == Ok);
    f.noSync = true;
    CHECK(run() == Failed && m.path() == "/a" && m.modified());
    f.noSync = false;
    CHECK(m.prepareSave() == Ok && run() == Ok && dir.content("a") == "DB");
    std::string name = "/b";
    CHECK(m.prepareSaveAs(two, name) == Ok);
    name[1] = 'z';
    CHECK(run() == Ok && m.path() == "/b");
    source.edit();
    CHECK(m.prepareSave() == Ok && run() == Ok && dir.content("second/b") == "EB" &&
          dir.content("a") == "DB");
    CHECK(m.prepareLoad(one, "/a") == Ok);
    source.edit();
    CHECK(run() == Conflict && m.conflict() && m.path() == "/b" && m.buffer() == &buffer);
    auto reads = codec.reads;
    CHECK(m.prepareSave() == Busy && m.prepareCopy() == Busy &&
          m.cancelPreparation() == InvalidState && run() == InvalidState);
    std::mutex mutex;
    auto apply = [&](std::uint64_t expected, bool allow) {
        std::lock_guard guard(mutex);
        if (source.rev != expected || !allow)
            return false;
        source.data = *m.buffer();
        return m.accept(++source.rev) == Ok;
    };
    CHECK(!apply(*m.expectedRevision(), true) && m.buffer()->bytes[0] == 'D');
    auto confirmed = source.rev;
    source.edit();
    CHECK(!apply(confirmed, true) && !apply(source.rev, false));
    CHECK(apply(source.rev, true) && codec.reads == reads && m.path() == "/a" && !m.modified() &&
          !m.expectedRevision());
    CHECK(m.prepareLoad(two, "/b") == Ok && run() == Ok && m.discard() == Ok && m.path() == "/a" &&
          !m.buffer());
    CHECK(m.prepareNew([](Record& r) {
        r = {};
        return false;
    }) == Failed &&
          !m.buffer() && m.path() == "/a");
    CHECK(m.prepareCopy() == Ok && m.discard() == Ok && m.path() == "/a");
    CHECK(m.prepareLoad(two, "/b") == Ok);
    o.input.ptr = &o.task;
    CHECK(!o.task.submit() && m.cancelPreparation() == Ok && m.path() == "/a");
    o.input.ptr = nullptr;
    CHECK(m.prepareLoad(two, "/b") == Ok && o.task.submit());
    o.input.pop()->run();
    o.done.pop()->finish();
    CHECK(!o.task.busy() && m.busy() && m.buffer() && m.discard() == Ok);
    for (int i = 0; i < 5; ++i) {
        if (i == 1)
            source.edit();
        if (i < 2)
            CHECK(m.prepareCopy() == Ok);
        else if (i == 2)
            CHECK(m.prepareTemplate(two, "/b") == Ok && run() == Ok);
        else
            CHECK(m.prepareNew([&](Record& r) {
                r = {{static_cast<uint8_t>(i), 0}};
                return true;
            }) == Ok);
        CHECK(m.named() && m.buffer());
        source.data = *m.buffer();
        CHECK(m.accept(source.rev) == Ok && !m.named() && m.modified() == (i == 1));
        CHECK(m.prepareSave() == NeedSaveAs);
        source.edit();
        CHECK(m.modified() && m.prepareSaveAs(one, "/n" + std::to_string(i)) == Ok && run() == Ok &&
              !m.modified());
        CHECK(dir.content("second/b") == "EB");
    }
    CHECK(a.unmount() == io::fs::Status::Ok && b.unmount() == io::fs::Status::Ok);
}
