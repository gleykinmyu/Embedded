#include "fat.hpp"
#include <cassert>
#include <io/buffer.hpp>
#include <io/fs/save.hpp>
using namespace io;
using F = io::fs::Status;
using S = Status;
using M = io::fs::OpenMode;
using A = io::fs::FileAccess;
void snapshotRam();
namespace {
enum class Fault { None, Stat, Both, Open, Write, Sync, Close, Rotate, Publish, Rollback, Remove };
struct Volume : io::fs::FatVolume {
    explicit Volume(int id = 0) : io::fs::FatVolume(id) {}
    int cut{};
    Fault fault{};
    int calls{};
    F stat(const char* p, io::fs::FileInfo& i) noexcept override {
        return fault == Fault::Stat ? F::IoError : io::fs::FatVolume::stat(p, i);
    }
    F rename(const char* p, const char* q) noexcept override {
        ++calls;
        if ((fault == Fault::Rotate && calls == 1) || (fault == Fault::Publish && calls == 2) ||
            (fault == Fault::Rollback && calls >= 2))
            return F::IoError;
        if (cut == 1 && calls == 1)
            snapshotRam();
        auto result = io::fs::FatVolume::rename(p, q);
        if (cut == calls + 1)
            snapshotRam();
        return result;
    }
    F remove(const char* p) noexcept override {
        return fault == Fault::Remove ? F::IoError : io::fs::FatVolume::remove(p);
    }
};
struct File : io::fs::FatFile {
    int closes{};
    Fault fault{};
    F open(io::fs::IVolume& v, const char* p, A a, M m) noexcept override {
        return fault == Fault::Open ? F::IoError : io::fs::FatFile::open(v, p, a, m);
    }
    Result<std::size_t> write(ConstBytes b) noexcept override {
        if (fault != Fault::Write)
            return io::fs::FatFile::write(b);
        auto r = io::fs::FatFile::write(b.first(1));
        return {S::NoSpace, r.value};
    }
    S sync() noexcept override {
        return fault == Fault::Both || fault == Fault::Sync ? S::IoError : io::fs::FatFile::sync();
    }
    F close() noexcept override {
        ++closes;
        auto e = io::fs::FatFile::close();
        if (fault == Fault::Both)
            return F::Busy;
        return fault == Fault::Close ? F::IoError : e;
    }
};
constexpr auto kOriginal = "/s", kTmp = "/s.tmp", kBackup = "/s.bak";
void put(Volume& v, const char* p, uint8_t n) {
    io::fs::FatFile f;
    assert(f.open(v, p, A::Write, M::CreateNew) == F::Ok);
    assert(f.write({&n, 1}).value == 1 && f.close() == F::Ok);
}
void expect(Volume& v, const char* p, int n) {
    io::fs::FatFile f;
    auto e = f.open(v, p, A::Read);
    if (!n) {
        assert(e == F::NotFound);
        return;
    }
    uint8_t b[3]{};
    assert(e == F::Ok);
    auto r = f.read(b);
    assert(r.status == S::EndOfStream && b[0] == n && r.value == (n == 2 ? 2u : 1u) &&
           (n != 2 || b[1] == 3));
}
} // namespace
void testFaults() {
    Volume v;
    File f;
    io::fs::StaticSafeSave<32> s(f);
    uint8_t b[]{2, 3};
    assert(v.mount() == F::Ok);
    assert(s.begin(v, kOriginal, M::OpenAlways) == F::InvalidArgument);
    io::fs::StaticSafeSave<6> small(f);
    assert(small.begin(v, kOriginal, M::CreateNew) == F::NoSpace);
    for (auto failure :
         {Fault::Both, Fault::Stat, Fault::Open, Fault::Write, Fault::Sync, Fault::Close,
          Fault::Rotate, Fault::Publish, Fault::Rollback, Fault::Remove}) {
        put(v, kOriginal, 1);
        if (failure == Fault::Remove)
            put(v, kBackup, 4);
        v.calls = 0;
        f.closes = 0;
        f.fault = failure;
        v.fault = failure == Fault::Stat ? Fault::None : failure;
        auto e = s.begin(v, kOriginal, M::CreateAlways);
        if (failure == Fault::Open)
            assert(e == F::IoError);
        else {
            assert(e == F::Ok);
            StaticBufferedWriter<8> out(s.writer());
            assert(out.write(b).value == 2);
            if (failure == Fault::Write) {
                assert(out.flush() == S::NoSpace && out.pending() == 1);
                out.discard();
                assert(s.cancel() == F::Ok);
            } else {
                assert(out.flush() == S::Ok);
                v.fault = failure;
                auto result = s.commit();
                assert(result == F::IoError);
                assert(f.closes == 1);
            }
        }
        assert(!s.published() && !s.isActive() && s.cancel() == F::Ok);
        v.fault = f.fault = Fault::None;
        assert(v.unmount() == F::Ok && v.mount() == F::Ok);
        bool lost = failure == Fault::Rollback;
        expect(v, kOriginal, lost ? 0 : 1);
        expect(v, kBackup, lost ? 1 : failure == Fault::Remove ? 4 : 0);
        expect(v, kTmp, lost ? 2 : failure == Fault::Remove ? 2 : 0);
        if (lost || failure == Fault::Remove) {
            assert(s.begin(v, kOriginal, M::CreateAlways) == F::AlreadyExists);
            assert(v.remove(kTmp) == F::Ok);
            if (lost)
                assert(s.begin(v, kOriginal, M::CreateAlways) == F::AlreadyExists);
            assert(v.remove(kBackup) == F::Ok);
        }
        if (!lost)
            assert(v.remove(kOriginal) == F::Ok);
    }
    assert(s.begin(v, kOriginal, M::CreateNew) == F::Ok);
    put(v, kOriginal, 5);
    assert(s.commit() == F::AlreadyExists);
    expect(v, kOriginal, 5);
    expect(v, kTmp, 0);
    expect(v, kBackup, 0);
    assert(s.begin(v, kOriginal, M::CreateNew) == F::AlreadyExists);
    for (auto fault : {Fault::Remove, Fault::None}) {
        assert(s.begin(v, kOriginal, M::CreateAlways, io::fs::BackupPolicy::Remove) == F::Ok);
        assert(s.writer().write(b).value == 2);
        v.fault = fault;
        assert(s.commit() == (fault == Fault::None ? F::Ok : F::IoError));
        assert(s.published());
        expect(v, kOriginal, 2);
        expect(v, kBackup, fault == Fault::None ? 0 : 5);
        expect(v, kTmp, 0);
        v.fault = Fault::None;
    }
    assert(v.remove(kOriginal) == F::Ok);
    put(v, kTmp, 7);
    assert(s.begin(v, kOriginal, M::CreateNew) == F::AlreadyExists);
    expect(v, kTmp, 7);
    assert(v.remove(kTmp) == F::Ok);
    for (int cut : {1, 2, 3}) {
        put(v, kOriginal, 1);
        v.calls = 0;
        v.cut = cut;
        assert(s.begin(v, kOriginal, M::CreateAlways, io::fs::BackupPolicy::Remove) == F::Ok);
        assert(s.writer().write(b).value == 2 && s.commit() == F::Ok);
        Volume restart(1);
        assert(restart.mount() == F::Ok);
        expect(restart, kOriginal, cut == 1 ? 1 : cut == 2 ? 0 : 2);
        expect(restart, kBackup, cut == 1 ? 0 : 1);
        expect(restart, kTmp, cut == 3 ? 0 : 2);
        assert(restart.unmount() == F::Ok && v.remove(kOriginal) == F::Ok);
    }
    assert(v.unmount() == F::Ok);
}
