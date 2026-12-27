#include "storage_fixture.hpp"
using namespace fixture;
namespace storage = io::storage;
using storage::Phase;
int main() {
    Temp dir;
    Volume v(dir.root.c_str());
    File f;
    Codec c;
    Record old{{65, 66}}, fresh{{67, 68}}, dst{};
    storage::FileStorage<Record, 4> store(v, f, c, io::fs::BackupPolicy::Remove);
    storage::Operation<Record> op;
    CHECK(op.execute().status == storage::Status::Failed);
    CHECK(v.mount() == io::fs::Status::Ok);
    op.prepareWrite(store, "/ab", old, storage::WriteMode::CreateNew);
    CHECK(op.execute().status == storage::Status::Saved);
    auto exists = op.execute();
    CHECK(!exists.published() && exists.file == io::fs::Status::AlreadyExists);
    CHECK(store.read("/abc", dst).file == io::fs::Status::NoSpace);
    CHECK(store.read({"/a\0", 3}, dst).file == io::fs::Status::InvalidPath);
    CHECK(store.read("/a.TmP", dst).file == io::fs::Status::InvalidPath);
    CHECK(store.read("/a.BaK", dst).file == io::fs::Status::InvalidPath);
    CHECK(store.read("/.tmp", dst).file == io::fs::Status::InvalidPath);
    CHECK(store.read("/a.tmpx", dst).file == io::fs::Status::NoSpace);
    CHECK(store.read("/x", dst).phase == Phase::Open);
    op.prepareRead(store, std::string_view("/abc", 3), dst);
    CHECK(op.execute().status == storage::Status::Loaded && dst.bytes[0] == 65);
    auto write = [&] {
        v.moves = 0;
        return store.write("/ab", fresh, storage::WriteMode::Replace);
    };
    auto intact = [&] {
        CHECK(dir.content("ab") == "AB" && !hostfs::exists(dir.root / "ab.tmp") &&
              !hostfs::exists(dir.root / "ab.bak"));
        CHECK(op.execute().status == storage::Status::Loaded);
    };
    c.fail = true;
    f.noClose = true;
    auto saved = write();
    CHECK(!saved.published() && saved.phase == Phase::Encode &&
          saved.cleanup == io::fs::Status::Busy && saved.codec.offset == 1);
    f.noClose = c.fail = false;
    intact();
    CHECK(saved.diagnostic.code == 17);
    for (auto phase : {Phase::Encode, Phase::Sync, Phase::Close, Phase::Rotate, Phase::Publish}) {
        f.shortWrite = phase == Phase::Encode;
        f.noSync = phase == Phase::Sync;
        f.noClose = phase == Phase::Close;
        v.failAt = phase == Phase::Rotate ? 1 : phase == Phase::Publish ? 2 : 0;
        auto r = write();
        CHECK(r.status == storage::Status::Failed && !r.published() && r.phase == phase);
        if (f.shortWrite)
            CHECK(r.codec.result == CResult::StreamError && r.codec.offset == 1);
        if (f.noSync)
            CHECK(r.sync == Status::NoSpace && r.file == io::fs::Status::NoSpace);
        if (f.noClose)
            CHECK(op.execute().phase == Phase::Close && r.file == io::fs::Status::Busy);
        f.shortWrite = f.noSync = f.noClose = false;
        intact();
    }
    v.rollback = true;
    auto failed = write();
    CHECK(!failed.published() && failed.cleanup == io::fs::Status::IoError &&
          dir.content("ab.tmp") == "CD" && dir.content("ab.bak") == "AB");
    CHECK(write().file == io::fs::Status::AlreadyExists);
    hostfs::rename(dir.root / "ab.bak", dir.root / "ab");
    CHECK(write().file == io::fs::Status::AlreadyExists);
    hostfs::remove(dir.root / "ab.tmp");
    v.rollback = false;
    v.failAt = 0;
    intact();
    v.noRemove = true;
    c.fail = true;
    CHECK(write().cleanup == io::fs::Status::AccessDenied && dir.content("ab.tmp") == "C");
    hostfs::remove(dir.root / "ab.tmp");
    c.fail = false;
    auto warning = write();
    CHECK(warning.status == storage::Status::SavedWithWarning && warning.published() &&
          warning.phase == Phase::Cleanup && warning.cleanup == io::fs::Status::AccessDenied);
    CHECK(dir.content("ab") == "CD" && dir.content("ab.bak") == "AB");
    v.noRemove = false;
    storage::FileStorage<Record, 4> keep(v, f, c);
    CHECK(keep.write("/ab", old, storage::WriteMode::Replace).published() &&
          dir.content("ab.bak") == "CD");
    hostfs::resize_file(dir.root / "ab", 1);
    f.noClose = true;
    auto bad = op.execute();
    CHECK(bad.phase == Phase::Decode && bad.codec.offset == 1 &&
          bad.cleanup == io::fs::Status::Busy);
    f.noClose = false;
    CHECK(write().published() && op.execute().status == storage::Status::Loaded &&
          dst.bytes[0] == 67);
    CHECK(v.unmount() == io::fs::Status::Ok);
}
