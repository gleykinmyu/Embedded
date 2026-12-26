#include <io/fs/save.hpp>
namespace io::fs {
using F = Status;
using V = SaveVersion;
F SafeSave::begin(IVolume &v, const char *p, OpenMode m, BackupPolicy policy) noexcept {
    _published = false;
    if ((m != OpenMode::CreateNew && m != OpenMode::CreateAlways) || policy > BackupPolicy::Keep ||
        &_original == &_work)
        return F::InvalidArgument;
    if (isActive() || _file.isOpen())
        return F::Busy;
    if (!p)
        return F::InvalidPath;
    auto e = makePath(_original, p, V::Original);
    if (e != F::Ok)
        return e;
    e = makePath(_work, _original.view(), V::Backup);
    if (e != F::Ok)
        return e;
    FileInfo info;
    e = v.stat(_original.c_str(), info);
    _existing = e == F::Ok;
    if (!_existing && e != F::NotFound)
        return e;
    if (_existing && (m == OpenMode::CreateNew || info.type != FileType::File))
        return F::AlreadyExists;
    e = v.stat(_work.c_str(), info);
    if (e == F::Ok) {
        if (!_existing || info.type != FileType::File)
            return F::AlreadyExists;
    } else if (e != F::NotFound)
        return e;
    e = _file.open(v, version(V::Temporary), FileAccess::Write, OpenMode::CreateNew);
    if (e == F::Ok) {
        _volume = &v;
        _mode = m;
        _policy = policy;
    }
    return e;
}
F SafeSave::cancel() noexcept {
    if (!_volume)
        return F::Ok;
    auto e = _file.isOpen() ? _file.close() : F::Ok;
    auto cleanup = _volume->remove(version(V::Temporary));
    _volume = nullptr;
    return e == F::Ok ? cleanup : e;
}
F SafeSave::commit() noexcept {
    SaveDetails details;
    return commit(details);
}
F SafeSave::commit(SaveDetails &details) noexcept {
    details = {};
    if (!_volume)
        return F::NotOpen;
    auto &v = *_volume;
    auto sync = details.sync = _file.sync();
    auto e = _file.close();
    if (sync != io::Status::Ok || e != F::Ok) {
        details.cleanup = cancel();
        if (sync == io::Status::Ok) {
            details.phase = SavePhase::Close;
            return e;
        }
        if (e != F::Ok)
            details.cleanup = e;
        return sync == io::Status::NoSpace ? F::NoSpace : F::IoError;
    }
    const auto original = _original.c_str();
    bool rotate = _mode == OpenMode::CreateAlways && _existing;
    details.phase = SavePhase::Rotate;
    if (rotate) {
        FileInfo info;
        e = v.stat(original, info);
        if (e == F::Ok && info.type != FileType::File)
            e = F::InvalidPath;
        if (e == F::Ok) {
            auto bak = version(V::Backup);
            e = v.stat(bak, info);
            if (e == F::Ok)
                e = info.type == FileType::File ? v.remove(bak) : F::AlreadyExists;
            else if (e == F::NotFound)
                e = F::Ok;
            if (e == F::Ok)
                e = v.rename(original, bak);
        }
        if (e != F::Ok) {
            details.cleanup = cancel();
            return e;
        }
    }
    details.phase = SavePhase::Publish;
    e = v.rename(version(V::Temporary), original);
    if (e != F::Ok) {
        // If restoration fails, both surviving versions belong to recovery.
        if (rotate && (details.cleanup = v.rename(version(V::Backup), original)) != F::Ok)
            _volume = nullptr;
        else
            details.cleanup = cancel();
        return e;
    }
    _volume = nullptr;
    _published = true;
    if (rotate && _policy == BackupPolicy::Remove) {
        details.phase = SavePhase::Cleanup;
        details.cleanup = v.remove(version(V::Backup));
    }
    return details.cleanup;
}
} // namespace io::fs
