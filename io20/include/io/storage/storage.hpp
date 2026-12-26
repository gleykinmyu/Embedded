#pragma once
#include <io/codec.hpp>
#include <io/fs/fs.hpp>

namespace io::storage {
enum class WriteMode : std::uint8_t { CreateNew, Replace };
enum class Status : std::uint8_t { Failed, Loaded, Saved, SavedWithWarning };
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

// T selects codec diagnostics. The caller owns the document buffer.
// A cleanup warning still represents a published write.
template <class T> struct [[nodiscard]] Result {
    Status status = Status::Failed;
    Phase phase = Phase::Prepare;
    fs::Status file = fs::Status::InvalidArgument;
    fs::Status cleanup = fs::Status::Ok;
    io::Status sync = io::Status::Ok;
    CodecResult codec{};
    typename CodecTraits<T>::Diagnostic diagnostic{};
    [[nodiscard]] constexpr bool published() const noexcept {
        return status == Status::Saved || status == Status::SavedWithWarning;
    }
};

template <class T> class IStorage : private io::detail::Fixed {
  public:
    virtual Result<T> read(std::string_view, T &) = 0;
    virtual Result<T> write(std::string_view, const T &, WriteMode) = 0;

  protected:
    ~IStorage() = default;
};

// Borrowed inputs and destination must outlive execute().
template <class T> class Operation final : private io::detail::Fixed {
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
    [[nodiscard]] Result<T> execute() const {
        if (!_storage)
            return {};
        if (_destination)
            return _storage->read(_name, *_destination);
        return _storage->write(_name, *_source, _mode);
    }
};
} // namespace io::storage
