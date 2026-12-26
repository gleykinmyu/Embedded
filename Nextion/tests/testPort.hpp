#pragma once
#include "core/nexTransport.hpp"

// Common byte-level scripts for serial20. Not linked into firmware.
struct TestStream : nex::wire::Port {
  using Status = nex::wire::Status;
  virtual void mockClose() = 0;
  virtual bool mockOpen() const = 0;
  using R = io::Status;
  serial::Config cfg{};
  virtual size_t read(uint8_t *, size_t) = 0;
  virtual size_t write(const uint8_t *, size_t) = 0;
  virtual size_t availableForWrite() const = 0;
  virtual void purge() = 0;
  virtual void purgeOutput() = 0;
  virtual void flush() = 0;
  virtual bool open(uint32_t) = 0;
  virtual Status getStatus() = 0;
  virtual void clearErrors() = 0;
  io::Result<std::size_t> read(io::Bytes b) noexcept override {
    auto n = b.empty() ? 0 : read(b.data(), b.size());
    auto r = status().result();
    return {r != R::Ok ? r : n || b.empty() ? R::Ok : R::WouldBlock, n};
  }
  io::Result<std::size_t> write(io::ConstBytes b) noexcept override {
    auto n = b.empty() ? 0 : write(b.data(), b.size());
    return {n == b.size() ? R::Ok : R::WouldBlock, n};
  }
  R open(const serial::Config &c) noexcept override { return configure(c); }
  R configure(const serial::Config &c) noexcept override {
    if (!open(c.baud))
      return R::Unsupported;
    cfg = c;
    return R::Ok;
  }
  serial::Config config() const noexcept override { return cfg; }
  R close() noexcept override {
    mockClose();
    return R::Ok;
  }
  bool isOpen() const noexcept override { return mockOpen(); }
  size_t writable() const noexcept override { return availableForWrite(); }
  R discardRx() noexcept override {
    purge();
    return R::Ok;
  }
  R discardTx() noexcept override {
    purgeOutput();
    return R::Ok;
  }
  bool txIdle() const noexcept override { return true; }
  R sync() noexcept override { return txIdle() ? R::Ok : R::WouldBlock; }
  serial::Status status() const noexcept override {
    auto s = const_cast<TestStream *>(this)->getStatus();
    using E = serial::Error;
    return {s == Status::OK           ? E::None
            : s == Status::OverFlowRX ? E::RxOverflow
                                      : E::Framing};
  }
  serial::Status takeErrors() noexcept override {
    auto s = status();
    clearErrors();
    return s;
  }
};
