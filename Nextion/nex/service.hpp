#pragma once
#include "../service/nexServiceSession.hpp"
#include "../service/nexTftUpload.hpp"
#include "../core/nexTransaction.hpp"
#include "application.hpp"
#include <atomic>
namespace nex {
// One statically allocated adapter per simultaneous service caller.
// Construct with the same UART. Only Application's Protocol Task pumps it.
class Transfer final : public Reply {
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
  struct Request {
    Kind kind;
    uint8_t *data;
    uint32_t count;
    uint32_t offset = 0;
    const char *quotedPath = nullptr;
    FileCrc crc = FileCrc::None;
    uint8_t component = 0, channel = 0;
    nex::TftUpload *upload = nullptr;
    nex::TftUpload::Options options{};
    uint32_t capacity =
        0; // Zero retains the legacy caller-sized pointer contract.
  };

  template <size_t N>
  static Request readEeprom(uint32_t offset, uint8_t (&data)[N],
                            uint32_t count = N) {
    Request r{Kind::ReadEeprom, data, count, offset};
    r.capacity = N;
    return r;
  }
  template <size_t N>
  static Request writeEeprom(uint32_t offset, uint8_t (&data)[N],
                             uint32_t count = N) {
    Request r{Kind::WriteEeprom, data, count, offset};
    r.capacity = N;
    return r;
  }
  template <size_t N>
  static Request readFile(const char *path, uint8_t (&data)[N],
                          uint32_t offset = 0, uint32_t count = N,
                          FileCrc crc = FileCrc::None) {
    Request r{Kind::ReadFile, data, count, offset, path, crc};
    r.capacity = N;
    return r;
  }
  template <size_t N>
  static Request readFile(const char *path, uint8_t (&data)[N], uint32_t offset,
                          uint32_t count, unsigned crc) {
    return readFile(path, data, offset, count,
                    crc <= 255 ? FileCrc(crc) : FileCrc(255));
  }
  template <size_t N>
  static Request writeFile(const char *path, uint8_t (&data)[N],
                           uint32_t count = N) {
    Request r{Kind::WriteFile, data, count, 0, path};
    r.capacity = N;
    return r;
  }
  template <size_t N>
  static Request wave(ComponentId component, WaveChannel channel,
                      uint8_t (&data)[N]) {
    return wave(component, uint8_t(channel), data);
  }
  template <size_t N>
  static Request wave(ComponentId component, uint8_t channel,
                      uint8_t (&data)[N]) {
    Request r{Kind::Wave, data, N};
    r.component = component;
    r.channel = channel;
    r.capacity = N;
    return r;
  }
  static Request upload(nex::TftUpload &image, uint32_t size,
                        nex::TftUpload::Options options) {
    Request r{Kind::Upload, nullptr, size};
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
        (r.capacity && r.capacity < (sizeQuery ? 4u : r.count)) ||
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
        tx.bindRx(r.data);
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
  Error pump() {
    if (!pending) return Error::Unsafe;
    std::optional<Message> event;
    using Outcome = detail::ServiceHooks::Outcome;
    const auto now = os::now();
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
