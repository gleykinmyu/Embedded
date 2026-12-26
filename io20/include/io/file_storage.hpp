#pragma once
#include "save.hpp"
#include "storage.hpp"
namespace io {
template <class T, std::size_t N = 256> class FileStorage final : public IStorage<T> {
    IVolume &_volume;
    IFile &_file;
    ICodec<T> &_codec;
    BackupPolicy _policy;
    StaticPath<N> _name;
    StaticPath<N + 4> _work;
    SafeSave _save;
    FResult path(std::string_view name) {
        if (name == "/")
            return FResult::InvalidPath;
        // Reserve both suffixes even on case-insensitive volumes.
        if (name.size() >= 4) {
            auto ext = name.substr(name.size() - 4);
            if (ext[0] == '.') {
                auto match = [&](char a, char b, char c) {
                    return (ext[1] | 32) == a && (ext[2] | 32) == b && (ext[3] | 32) == c;
                };
                if (match('t', 'm', 'p') || match('b', 'a', 'k'))
                    return FResult::InvalidPath;
            }
        }
        return SafeSave::makePath(_name, name, SaveVersion::Original);
    }

  public:
    FileStorage(IVolume &v, IFile &f, ICodec<T> &codec, BackupPolicy policy = BackupPolicy::Keep)
        : _volume(v), _file(f), _codec(codec), _policy(policy), _save(f, _name, _work) {}
    StorageResult<T> read(std::string_view name, T &dst) override {
        StorageResult<T> r;
        r.file = path(name);
        if (r.file != FResult::Ok)
            return r;
        r.phase = Phase::Open;
        r.file = _file.open(_volume, _name.c_str(), FileAccess::Read, OpenMode::OpenExisting);
        if (r.file != FResult::Ok)
            return r;
        r.codec = _codec.decode(_file, dst, &r.diagnostic);
        auto close = _file.close();
        if (!r.codec) {
            r.phase = Phase::Decode;
            r.cleanup = close;
        } else if (close != FResult::Ok) {
            r.phase = Phase::Close;
            r.file = close;
        } else {
            r.phase = Phase::Done;
            r.outcome = Outcome::Loaded;
        }
        return r;
    }
    StorageResult<T> write(std::string_view name, const T &src, WriteMode mode) override {
        StorageResult<T> r;
        if (mode > WriteMode::Replace)
            return r;
        r.file = path(name);
        if (r.file != FResult::Ok)
            return r;
        r.phase = Phase::Begin;
        r.file = _save.begin(
            _volume, _name.c_str(),
            mode == WriteMode::CreateNew ? OpenMode::CreateNew : OpenMode::CreateAlways, _policy);
        if (r.file != FResult::Ok)
            return r;
        r.codec = _codec.encode(_save.writer(), src, &r.diagnostic);
        if (!r.codec) {
            r.phase = Phase::Encode;
            r.cleanup = _save.cancel();
            return r;
        }
        SaveDetails details;
        r.file = _save.commit(details);
        const bool published = _save.published();
        r.sync = details.sync;
        r.cleanup = details.cleanup;
        if (published) {
            if (r.file == FResult::Ok) {
                r.outcome = Outcome::Saved;
                r.phase = Phase::Done;
            } else {
                r.outcome = Outcome::SavedWithWarning;
                r.phase = Phase::Cleanup;
            }
        } else {
            switch (details.phase) {
            case SavePhase::Sync:
                r.phase = Phase::Sync;
                break;
            case SavePhase::Close:
                r.phase = Phase::Close;
                break;
            case SavePhase::Rotate:
                r.phase = Phase::Rotate;
                break;
            case SavePhase::Publish:
                r.phase = Phase::Publish;
                break;
            case SavePhase::Cleanup:
                r.phase = Phase::Cleanup;
                break;
            }
        }
        return r;
    }
};
} // namespace io
