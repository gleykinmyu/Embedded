#pragma once
#include "host.hpp"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <io/file_storage.hpp>
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            std::fprintf(stderr, "check failed %d: %s\n", __LINE__, #x);                           \
            std::abort();                                                                          \
        }                                                                                          \
    } while (false)
namespace fs = std::filesystem;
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
                : t.count == 2 && t ? CResult::Ok
                                    : CResult::StreamError,
                t.result, static_cast<StreamOffset>(t.count)};
    }
    CodecResult decode(IByteReader &r, Record &dst, Diagnostic *d) noexcept override {
        ++reads;
        auto t = r.read(dst.bytes);
        d->code = 2;
        return {t.count == 2 && t ? CResult::Ok : CResult::StreamError, t.result,
                static_cast<StreamOffset>(t.count)};
    }
};
struct Volume : HostVolume {
    using HostVolume::HostVolume;
    int moves{}, failAt{};
    bool rollback{}, noRemove{};
    FResult rename(const char *a, const char *b) noexcept override {
        if (++moves == failAt || (rollback && moves == 3))
            return FResult::IoError;
        return HostVolume::rename(a, b);
    }
    FResult remove(const char *p) noexcept override {
        return noRemove ? FResult::AccessDenied : HostVolume::remove(p);
    }
};
struct File : HostFile {
    bool noSync{}, noClose{}, shortWrite{};
    SResult sync() noexcept override { return noSync ? SResult::NoSpace : HostFile::sync(); }
    FResult close() noexcept override {
        auto e = HostFile::close();
        return noClose ? FResult::Busy : e;
    }
    TResult write(ConstBytes b) noexcept override {
        return HostFile::write(shortWrite ? b.first(1) : b);
    }
};
struct Temp {
    fs::path root =
        fs::temp_directory_path() / ("storage-" + std::to_string(GetCurrentProcessId()));
    Temp() { CHECK(fs::create_directory(root)); }
    ~Temp() { fs::remove_all(root); }
    std::string content(const char *p) {
        std::ifstream f(root / p, std::ios::binary);
        CHECK(f.good());
        return {std::istreambuf_iterator<char>(f), {}};
    }
};
} // namespace fixture
