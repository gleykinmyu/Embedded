#pragma once
#include "codec.hpp"
#include "fs/fs.hpp"

namespace io {
enum class WriteMode : std::uint8_t { CreateNew, Replace };
enum class Outcome : std::uint8_t { Failed, Loaded, Saved, SavedWithWarning };
enum class Phase : std::uint8_t {
    Prepare,
    Open,
    Decode,
    Close,
    Begin,
    Encode,
    Sync,
    Rotate,
    Publish,
    Cleanup,
    Done
};

template <class T> struct [[nodiscard]] StorageResult {
    Outcome outcome = Outcome::Failed;
    Phase phase = Phase::Prepare;
    fs::Status file = fs::Status::InvalidArgument;
    fs::Status cleanup = fs::Status::Ok;
    Status sync = Status::Ok;
    CodecResult codec{};
    typename CodecTraits<T>::Diagnostic diagnostic{};
    [[nodiscard]] bool published() const noexcept {
        return outcome == Outcome::Saved || outcome == Outcome::SavedWithWarning;
    }
};

template <class T> class IStorage : private detail::Fixed {
  public:
    virtual StorageResult<T> read(std::string_view, T &) = 0;
    virtual StorageResult<T> write(std::string_view, const T &, WriteMode) = 0;

  protected:
    ~IStorage() = default;
};

template <class T> class StorageOperation final : private detail::Fixed {
    IStorage<T> *_storage{};
    std::string_view _name;
    T *_destination{};
    const T *_source{};
    WriteMode _mode{};

  public:
    void reset() {
        _storage = nullptr;
        _name = {};
        _destination = nullptr;
        _source = nullptr;
    }
    void prepareRead(IStorage<T> &s, std::string_view name, T &dst) {
        reset();
        _storage = &s;
        _name = name;
        _destination = &dst;
    }
    void prepareWrite(IStorage<T> &s, std::string_view name, const T &src, WriteMode mode) {
        reset();
        _storage = &s;
        _name = name;
        _source = &src;
        _mode = mode;
    }
    void prepareWrite(IStorage<T> &, std::string_view, const T &&, WriteMode) = delete;
    [[nodiscard]] StorageResult<T> execute() const {
        if (!_storage)
            return {};
        if (_destination)
            return _storage->read(_name, *_destination);
        return _storage->write(_name, *_source, _mode);
    }
};
} // namespace io
