#include <io/fs/save.hpp>
namespace io::fs {
namespace {
Status rotateOriginal(IVolume& volume, const char* original, const char* backup) noexcept {
    FileInfo info;
    auto status = volume.stat(original, info);
    if (status != Status::Ok)
        return status;
    if (info.type != FileType::File)
        return Status::InvalidPath;

    status = volume.stat(backup, info);
    if (status == Status::Ok) {
        if (info.type != FileType::File)
            return Status::AlreadyExists;
        status = volume.remove(backup);
        if (status != Status::Ok)
            return status;
    } else if (status != Status::NotFound) {
        return status;
    }
    return volume.rename(original, backup);
}
} // namespace

Status SafeSave::begin(IVolume& volume, const char* path, OpenMode mode,
                       BackupPolicy policy) noexcept {
    _published = false;
    if ((mode != OpenMode::CreateNew && mode != OpenMode::CreateAlways) ||
        policy > BackupPolicy::Keep || &_original == &_work)
        return Status::InvalidArgument;
    if (isActive() || _file.isOpen())
        return Status::Busy;
    if (!path)
        return Status::InvalidPath;
    auto status = makePath(_original, path, SaveVersion::Original);
    if (status != Status::Ok)
        return status;
    status = makePath(_work, _original.view(), SaveVersion::Backup);
    if (status != Status::Ok)
        return status;
    FileInfo info;
    status = volume.stat(_original.c_str(), info);
    _existing = status == Status::Ok;
    if (!_existing && status != Status::NotFound)
        return status;
    if (_existing && (mode == OpenMode::CreateNew || info.type != FileType::File))
        return Status::AlreadyExists;
    status = volume.stat(_work.c_str(), info);
    if (status == Status::Ok) {
        if (!_existing || info.type != FileType::File)
            return Status::AlreadyExists;
    } else if (status != Status::NotFound)
        return status;
    status =
        _file.open(volume, version(SaveVersion::Temporary), FileAccess::Write, OpenMode::CreateNew);
    if (status == Status::Ok) {
        _volume = &volume;
        _mode = mode;
        _policy = policy;
    }
    return status;
}

Status SafeSave::cancel() noexcept {
    if (!_volume)
        return Status::Ok;
    auto status = _file.isOpen() ? _file.close() : Status::Ok;
    auto cleanup = _volume->remove(version(SaveVersion::Temporary));
    _volume = nullptr;
    return status == Status::Ok ? cleanup : status;
}

Status SafeSave::commit() noexcept {
    SaveDetails details;
    return commit(details);
}

Status SafeSave::commit(SaveDetails& details) noexcept {
    details = {};
    if (!_volume)
        return Status::NotOpen;
    auto& volume = *_volume;
    details.sync = _file.sync();
    auto status = _file.close();
    if (details.sync != io::Status::Ok || status != Status::Ok) {
        details.cleanup = cancel();
        if (details.sync == io::Status::Ok) {
            details.phase = SavePhase::Close;
            return status;
        }
        if (status != Status::Ok)
            details.cleanup = status;
        return details.sync == io::Status::NoSpace ? Status::NoSpace : Status::IoError;
    }
    const auto original = _original.c_str();
    const bool rotate = _mode == OpenMode::CreateAlways && _existing;
    details.phase = SavePhase::Rotate;
    if (rotate) {
        status = rotateOriginal(volume, original, version(SaveVersion::Backup));
        if (status != Status::Ok) {
            details.cleanup = cancel();
            return status;
        }
    }
    details.phase = SavePhase::Publish;
    status = volume.rename(version(SaveVersion::Temporary), original);
    if (status != Status::Ok) {
        // If restoration fails, both surviving versions belong to recovery.
        if (rotate) {
            details.cleanup = volume.rename(version(SaveVersion::Backup), original);
            if (details.cleanup != Status::Ok) {
                _volume = nullptr;
                return status;
            }
        }
        details.cleanup = cancel();
        return status;
    }
    _volume = nullptr;
    _published = true;
    if (rotate && _policy == BackupPolicy::Remove) {
        details.phase = SavePhase::Cleanup;
        details.cleanup = volume.remove(version(SaveVersion::Backup));
    }
    return details.cleanup;
}
} // namespace io::fs
