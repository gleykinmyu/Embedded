#pragma once
#include "../service/nexServiceSession.hpp"
#include "../service/nexTftUpload.hpp"
#include "../core/nexTransaction.hpp"
#include "application.hpp"
#include <atomic>
#include <span>
namespace nex {
// One statically allocated adapter per simultaneous service caller.
// Construct with the same UART. Only Application's Protocol Task pumps it.
class Transfer final : public detail::Reply {
  wire::Port &uart;
  Gateway gateway;
  detail::ServiceSession session;
  Transaction tx;
  // One owned command. No FIFO or second Application is required.
  using Slot = detail::TransactionQueue;
  alignas(Slot::kMaxAlign) unsigned char storage[Slot::kMaxObjectSize];
  unsigned timeout;
  std::atomic_flag reserved = ATOMIC_FLAG_INIT;
  bool pending = false;

public:
  template<class C> explicit Transfer(nex::Application<C>& app, unsigned ms=500)
      : Transfer(app.io, ms) {}
  explicit Transfer(wire::Port &s, unsigned ms = 500)
      : uart(s), gateway(s), timeout(ms) {}
  enum class Kind {
    ReadEeprom,
    WriteEeprom,
    Wave,
    ReadFile,
    WriteFile,
    Upload
  };
  class Request {
    friend class Transfer;
    Kind kind{};
    const uint8_t *data{};
    uint8_t *destination{};
    uint32_t count{}, offset{};
    const char *quotedPath{};
    FileCrc crc = FileCrc::None;
    uint8_t component{}, channel{};
    nex::TftUpload *upload{};
    nex::TftUpload::Options options{};
    Request() = default;
    Request(Kind k, std::span<const uint8_t> buffer, size_t n)
        : kind(k), data(buffer.data()) {
      if (n == std::dynamic_extent) n = buffer.size();
      const bool query = k == Kind::ReadFile && !n;
      if (n > UINT32_MAX || buffer.size() < (query ? 4u : n))
        data = nullptr;
      else
        count = uint32_t(n);
    }
  public:
    Kind operation() const noexcept { return kind; }
  };

  // Views and quoted paths are borrowed until serviceOnPage returns.
  static Request readEeprom(uint32_t offset, std::span<uint8_t> data,
                            size_t count = std::dynamic_extent) {
    Request r(Kind::ReadEeprom, data, count);
    r.destination = data.data();
    r.offset = offset;
    return r;
  }
  static Request writeEeprom(uint32_t offset, std::span<const uint8_t> data,
                             size_t count = std::dynamic_extent) {
    Request r(Kind::WriteEeprom, data, count);
    r.offset = offset;
    return r;
  }
  static Request readFile(const char *path, std::span<uint8_t> data,
                          uint32_t offset = 0, size_t count = std::dynamic_extent,
                          FileCrc crc = FileCrc::None) {
    Request r(Kind::ReadFile, data, count);
    r.destination = data.data();
    r.offset = offset;
    r.quotedPath = path;
    r.crc = crc;
    return r;
  }
  static Request writeFile(const char *path, std::span<const uint8_t> data,
                           size_t count = std::dynamic_extent) {
    Request r(Kind::WriteFile, data, count);
    r.quotedPath = path;
    return r;
  }
  static Request wave(ComponentId component, WaveChannel channel,
                      std::span<const uint8_t> data) {
    Request r(Kind::Wave, data, data.size());
    r.component = component;
    r.channel = uint8_t(channel);
    return r;
  }
  static Request upload(nex::TftUpload &image, uint32_t size,
                        nex::TftUpload::Options options) {
    Request r;
    r.kind = Kind::Upload;
    r.count = size;
    r.upload = &image;
    r.options = options;
    return r;
  }

private:
  Request request{};
  template <class> friend class ::nex::Application;
  Error setup(wire::Port &s, Request r) {
    if (&s != &uart)
      return Error::Unsafe;
    const bool sizeQuery = r.kind == Kind::ReadFile && r.count == 0;
    if ((r.kind == Kind::Upload ? !r.upload : !r.data) ||
        (!r.count && !sizeQuery) || (sizeQuery && r.crc != FileCrc::None) ||
        (r.kind == Kind::ReadFile && !validCrc(r.crc)) ||
        (r.count && r.offset > UINT32_MAX - (r.count - 1)) ||
        ((r.kind == Kind::ReadFile || r.kind == Kind::WriteFile) &&
         !r.quotedPath) ||
        (r.kind == Kind::Wave && r.channel > unsigned(WaveChannel::Ch3)))
      return Error::Invalid;
    if (reserved.test_and_set())
      return Error::Busy;
    request = r;
    return Error::Ok;
  }
  void release() {
    request = {};
    reserved.clear();
  }
  bool begin() {
    auto &r = request;
    session.resync();
    if (!r.data && r.kind != Kind::Upload)
      return false;
    if ((r.kind == Kind::ReadFile || r.kind == Kind::WriteFile) &&
        !r.quotedPath)
      return false;
    auto queue = [&](const nex::Command &cmd, bool raw) {
      tx = nex::Transaction{cmd, 0u, 0u, 0u,
                          raw ? nex::Transaction::Kind::RawDataRx
                              : nex::Transaction::Kind::TransparentTx};
      if (raw)
        tx.bindRx(r.destination);
      else
        tx.bindTx(r.data);
      return session.accepts(tx) &&
             tx.emplace(storage, sizeof storage, Slot::kMaxAlign);
    };
    switch (r.kind) {
    case Kind::ReadEeprom:
      pending = queue(cmd::Eeprom::readT(r.offset, r.count), true);
      break;
    case Kind::WriteEeprom:
      pending = queue(cmd::Eeprom::writeT(r.offset, r.count), false);
      break;
    case Kind::Wave:
      pending =
          queue(cmd::WaveForm::addT(r.component, r.channel, r.count), false);
      break;
    case Kind::ReadFile:
      pending = queue(
          cmd::File::read(r.quotedPath, r.offset, r.count, uint8_t(r.crc)),
          true);
      break;
    case Kind::WriteFile:
      pending = queue(cmd::File::writeT(r.quotedPath, r.count), false);
      break;
    case Kind::Upload:
      pending = r.upload && r.upload->prepare(tx, r.count, r.options);
      break;
    }
    if (pending && !gateway.pushCommand(tx.command()))
      finish(true);
    return pending;
  }
  void finish(bool uncertain) noexcept {
    session.finish(tx, uncertain);
    if (tx.kind != Transaction::Kind::TftUpload)
      tx.command().destroyIn(storage);
    tx = {};
    gateway.cancelTransmit();
    gateway.resetReceive();
    pending = false;
  }
  Error pump(uint32_t now) {
    if (!pending) return Error::Unsafe;
    std::optional<Message> event;
    using Outcome = detail::ServiceHooks::Outcome;
    if (!gateway.transmit(now, timeout)) {
      finish(true);
      return Error::Unsafe;
    }
    auto status = session.step(tx, gateway, uart, now, timeout, event);
    if (status == Outcome::Pending) return Error::Busy;
    finish(status != Outcome::Success);
    if (status == Outcome::Success) return Error::Ok;
    return status == Outcome::Timeout ? Error::Timeout : Error::Unsafe;
  }
  void abort() {
    if (pending) finish(true);
  }
};
struct ServiceConfig : Config {
  using Service = Transfer;
};
} // namespace nex
