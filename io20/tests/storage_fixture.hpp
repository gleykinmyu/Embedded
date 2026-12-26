#pragma once
#include "host.hpp"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <io/storage/file_storage.hpp>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            std::fprintf(stderr, "check failed %d: %s\n", __LINE__, #x);                           \
            std::abort();                                                                          \
        }                                                                                          \
    } while (false)
namespace hostfs = std::filesystem;
struct Record {
    std::uint8_t bytes[2]{};
};
template <> struct io::CodecTraits<Record> {
    struct Diagnostic {
        int code{};
    };
};
namespace fixture {
using namespace io;
struct Codec final : ICodec<Record> {
    bool fail{};
    int reads{};
    CodecResult encode(IByteWriter &w, const Record &r, Diagnostic *d) noexcept override {
        auto t = w.write(ConstBytes(r.bytes, fail ? 1 : 2));
        d->code = fail ? 17 : 1;
        return {fail                ? CResult::InvalidValue
                : t.value == 2 && t ? CResult::Ok
                                    : CResult::StreamError,
                t.status, static_cast<StreamOffset>(t.value)};
    }
    CodecResult decode(IByteReader &r, Record &dst, Diagnostic *d) noexcept override {
        ++reads;
        auto t = r.read(dst.bytes);
        d->code = 2;
        return {t.value == 2 && t ? CResult::Ok : CResult::StreamError, t.status,
                static_cast<StreamOffset>(t.value)};
    }
};
struct Volume : io::fs::HostVolume {
    using io::fs::HostVolume::HostVolume;
    int moves{}, failAt{};
    bool rollback{}, noRemove{};
    io::fs::Status rename(const char *a, const char *b) noexcept override {
        if (++moves == failAt || (rollback && moves == 3))
            return io::fs::Status::IoError;
        return io::fs::HostVolume::rename(a, b);
    }
    io::fs::Status remove(const char *p) noexcept override {
        return noRemove ? io::fs::Status::AccessDenied : io::fs::HostVolume::remove(p);
    }
};
struct File : io::fs::HostFile {
    bool noSync{}, noClose{}, shortWrite{};
    Status sync() noexcept override { return noSync ? Status::NoSpace : io::fs::HostFile::sync(); }
    io::fs::Status close() noexcept override {
        auto e = io::fs::HostFile::close();
        return noClose ? io::fs::Status::Busy : e;
    }
    Result<std::size_t> write(ConstBytes b) noexcept override {
        return io::fs::HostFile::write(shortWrite ? b.first(1) : b);
    }
};
struct Temp {
    hostfs::path root =
        hostfs::temp_directory_path() / ("storage-" + std::to_string(GetCurrentProcessId()));
    Temp() { CHECK(hostfs::create_directory(root)); }
    ~Temp() { hostfs::remove_all(root); }
    std::string content(const char *p) {
        std::ifstream f(root / p, std::ios::binary);
        CHECK(f.good());
        return {std::istreambuf_iterator<char>(f), {}};
    }
};
} // namespace fixture
