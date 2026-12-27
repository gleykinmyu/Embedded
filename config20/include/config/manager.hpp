#pragma once
#include <array>
#include <io/storage/storage.hpp>
#include <utility>
namespace config {
enum class State { Idle, Pending, ReadyToApply };
enum class Operation { None, Save, SaveAs, Load, Template, New, Copy };
enum class Status {
    Ok,
    Busy,
    NeedSaveAs,
    InvalidName,
    InvalidState,
    Failed,
    SavedWithWarning,
    Conflict
};

template<class T, class Source, std::size_t N = 256>
class ConfigManager final {
    static_assert(N > 0);
    using Storage = io::storage::IStorage<T>;
    struct Binding {
        Storage* storage{};
        std::array<char, N> name{};
        std::size_t size{};
        std::string_view path() const { return {name.data(), size}; }
    };

public:
    using RevisionValue = std::remove_cvref_t<decltype(std::declval<const Source&>().revision())>;
    ConfigManager(const Source& source, T& buffer)
        : _source(source), _buffer(buffer), _base(source.revision()) {}
    ConfigManager(const ConfigManager&) = delete;
    ConfigManager& operator=(const ConfigManager&) = delete;
    [[nodiscard]] bool busy() const { return _state != State::Idle; }
    [[nodiscard]] bool named() const { return _current.storage != nullptr; }
    [[nodiscard]] bool modified() const { return _inherited || _source.revision() != _base; }
    [[nodiscard]] bool conflict() const {
        return _state == State::ReadyToApply && _source.revision() != _revision;
    }
    [[nodiscard]] State state() const { return _state; }
    [[nodiscard]] Operation operationType() const { return _type; }
    [[nodiscard]] std::string_view path() const { return _current.path(); }
    [[nodiscard]] const io::storage::Operation<T>& operation() const { return _operation; }
    [[nodiscard]] const T* buffer() const {
        return _state == State::ReadyToApply ? &_buffer : nullptr;
    }
    [[nodiscard]] const RevisionValue* expectedRevision() const {
        return _state == State::ReadyToApply ? &_revision : nullptr;
    }
    // Вызывать после установки проверенной конфигурации, до новых правок.
    [[nodiscard]] Status restore(Storage* s, std::string_view name, bool dirty) {
        if (busy())
            return Status::Busy;
        if ((s != nullptr) != !name.empty() || name.size() >= N || name.find('\0') != name.npos)
            return Status::InvalidName;
        if (s)
            std::char_traits<char>::move(_current.name.data(), name.data(), name.size());
        _current.name[name.size()] = 0;
        _current.size = name.size();
        _current.storage = s;
        _base = _source.revision();
        _inherited = dirty;
        return Status::Ok;
    }
    [[nodiscard]] Status prepareSave() {
        if (busy())
            return Status::Busy;
        if (!named())
            return Status::NeedSaveAs;
        return prepare(Operation::Save, *_current.storage, path(), io::storage::WriteMode::Replace);
    }
    [[nodiscard]] Status
    prepareSaveAs(Storage& s, std::string_view name,
                  io::storage::WriteMode mode = io::storage::WriteMode::CreateNew) {
        return prepare(Operation::SaveAs, s, name, mode);
    }
    [[nodiscard]] Status prepareLoad(Storage& s, std::string_view name) {
        return prepare(Operation::Load, s, name);
    }
    [[nodiscard]] Status prepareTemplate(Storage& s, std::string_view name) {
        return prepare(Operation::Template, s, name);
    }
    template<class Fill>
    [[nodiscard]] Status prepareNew(Fill&& fill) {
        if (busy())
            return Status::Busy;
        start(Operation::New);
        _revision = _source.revision();
        if (!fill(_buffer))
            return reset(Status::Failed);
        return ready();
    }
    [[nodiscard]] Status prepareCopy() {
        if (busy())
            return Status::Busy;
        start(Operation::Copy);
        _revision = _source.snapshot(_buffer);
        _copyDirty = _inherited || _revision != _base;
        return ready();
    }
    [[nodiscard]] Status cancelPreparation() {
        if (!pendingIO())
            return Status::InvalidState;
        return reset(Status::Ok);
    }
    [[nodiscard]] Status complete(const io::storage::Result<T>& result) {
        if (!pendingIO())
            return Status::InvalidState;
        if (result.status == io::storage::Status::Failed)
            return reset(Status::Failed);
        if (writing()) {
            if (!result.published())
                return Status::InvalidState;
            _base = _revision;
            _inherited = false;
            if (_type == Operation::SaveAs)
                _current = _candidate;
            return reset(result.status == io::storage::Status::SavedWithWarning
                             ? Status::SavedWithWarning
                             : Status::Ok);
        }
        if (result.status != io::storage::Status::Loaded)
            return Status::InvalidState;
        return ready();
    }
    [[nodiscard]] Status accept(RevisionValue installed) {
        if (_state != State::ReadyToApply)
            return Status::InvalidState;
        if (_type == Operation::Load)
            _current = _candidate;
        else {
            _current.storage = nullptr;
            _current.size = 0;
        }
        _base = installed;
        _inherited = _type == Operation::Copy && _copyDirty;
        return reset(Status::Ok);
    }
    [[nodiscard]] Status discard() {
        if (_state != State::ReadyToApply)
            return Status::InvalidState;
        return reset(Status::Ok);
    }

private:
    const Source& _source;
    T& _buffer;
    io::storage::Operation<T> _operation;
    Binding _current, _candidate;
    RevisionValue _base, _revision{_base};
    State _state = State::Idle;
    Operation _type = Operation::None;
    bool _inherited{}, _copyDirty{};
    bool writing() const { return _type == Operation::Save || _type == Operation::SaveAs; }
    bool pendingIO() const {
        return _state == State::Pending && _type != Operation::New && _type != Operation::Copy;
    }
    void start(Operation type) {
        _state = State::Pending;
        _type = type;
    }
    Status reset(Status status) {
        _operation.reset();
        _state = State::Idle;
        _type = Operation::None;
        _candidate.storage = nullptr;
        return status;
    }
    Status ready() {
        _operation.reset();
        _state = State::ReadyToApply;
        return conflict() ? Status::Conflict : Status::Ok;
    }
    Status prepare(Operation type, Storage& storage, std::string_view name,
                   io::storage::WriteMode mode = io::storage::WriteMode::CreateNew) {
        if (busy())
            return Status::Busy;
        if (name.empty() || name.size() >= N || name.find('\0') != name.npos)
            return Status::InvalidName;
        start(type);
        _candidate.storage = &storage;
        _candidate.size = name.size();
        std::char_traits<char>::copy(_candidate.name.data(), name.data(), name.size());
        _candidate.name[name.size()] = 0;
        if (writing()) {
            _revision = _source.snapshot(_buffer);
            _operation.prepareWrite(storage, _candidate.path(), _buffer, mode);
        } else {
            _revision = _source.revision();
            _operation.prepareRead(storage, _candidate.path(), _buffer);
        }
        return Status::Ok;
    }
};
} // namespace config
