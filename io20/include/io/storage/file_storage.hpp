#pragma once
#include <io/fs/save.hpp>
#include "storage.hpp"
namespace io::storage {
template <class T, std::size_t N = 256> class FileStorage final : public IStorage<T> {
    fs::IVolume &_volume;
    fs::IFile &_file;
    ICodec<T> &_codec;
    fs::BackupPolicy _policy;
    fs::StaticPath<N> _name;
    fs::StaticPath<N + 4> _work;
    fs::SafeSave _save;
    fs::Status path(std::string_view name) {
        if (name == "/")
            return fs::Status::InvalidPath;
        // Reserve both suffixes even on case-insensitive volumes.
        if (name.size() >= 4) {
            auto ext = name.substr(name.size() - 4);
            if (ext[0] == '.') {
                auto match = [&](char a, char b, char c) {
                    return (ext[1] | 32) == a && (ext[2] | 32) == b && (ext[3] | 32) == c;
                };
                if (match('t', 'm', 'p') || match('b', 'a', 'k'))
                    return fs::Status::InvalidPath;
            }
        }
        return fs::SafeSave::makePath(_name, name, fs::SaveVersion::Original);
    }

  public:
    FileStorage(fs::IVolume &v, fs::IFile &f, ICodec<T> &codec, fs::BackupPolicy policy = fs::BackupPolicy::Keep)
        : _volume(v), _file(f), _codec(codec), _policy(policy), _save(f, _name, _work) {}
    Result<T> read(std::string_view name, T &dst) override {
        Result<T> r;
        r.file = path(name);
        if (r.file != fs::Status::Ok)
            return r;
        r.phase = Phase::Open;
        r.file = _file.open(_volume, _name.c_str(), fs::FileAccess::Read, fs::OpenMode::OpenExisting);
        if (r.file != fs::Status::Ok)
            return r;
        r.codec = _codec.decode(_file, dst, &r.diagnostic);
        auto close = _file.close();
        if (!r.codec) {
            r.phase = Phase::Decode;
            r.cleanup = close;
        } else if (close != fs::Status::Ok) {
            r.phase = Phase::Close;
            r.file = close;
        } else {
            r.phase = Phase::Done;
            r.status = Status::Loaded;
        }
        return r;
    }
    Result<T> write(std::string_view name, const T &src, WriteMode mode) override {
        Result<T> r;
        if (mode > WriteMode::Replace)
            return r;
        r.file = path(name);
        if (r.file != fs::Status::Ok)
            return r;
        r.phase = Phase::Begin;
        r.file = _save.begin(
            _volume, _name.c_str(),
            mode == WriteMode::CreateNew ? fs::OpenMode::CreateNew : fs::OpenMode::CreateAlways, _policy);
        if (r.file != fs::Status::Ok)
            return r;
        r.codec = _codec.encode(_save.writer(), src, &r.diagnostic);
        if (!r.codec) {
            r.phase = Phase::Encode;
            r.cleanup = _save.cancel();
            return r;
        }
        fs::SaveDetails details;
        r.file = _save.commit(details);
        const bool published = _save.published();
        r.sync = details.sync;
        r.cleanup = details.cleanup;
        if (published) {
            if (r.file == fs::Status::Ok) {
                r.status = Status::Saved;
                r.phase = Phase::Done;
            } else {
                r.status = Status::SavedWithWarning;
                r.phase = Phase::Cleanup;
            }
        } else {
            switch (details.phase) {
            case fs::SavePhase::Sync:
                r.phase = Phase::Sync;
                break;
            case fs::SavePhase::Close:
                r.phase = Phase::Close;
                break;
            case fs::SavePhase::Rotate:
                r.phase = Phase::Rotate;
                break;
            case fs::SavePhase::Publish:
                r.phase = Phase::Publish;
                break;
            case fs::SavePhase::Cleanup:
                r.phase = Phase::Cleanup;
                break;
            }
        }
        return r;
    }
};
} // namespace io::storage
