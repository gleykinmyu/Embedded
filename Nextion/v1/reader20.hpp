#pragma once
#include "../service/nexTftUpload.hpp"
#include <serial/port.hpp>

namespace nex::v1 {
// The caller owns the reader, supplies an exact image length and keeps both
// alive.
class ReaderSource final : public nex::TftSource {
  io::IByteReader &source;
  io::SResult last = io::SResult::Ok;

public:
  explicit ReaderSource(io::IByteReader &in) noexcept : source(in) {}
  size_t read(uint8_t *out, size_t capacity) noexcept override {
    if (last == io::SResult::EndOfStream)
      return 0;
    const auto r = source.read({out, capacity});
    last = r.result;
    if (r.count > capacity) {
      last = io::SResult::DataError;
      return 0;
    }
    if (!r && last != io::SResult::WouldBlock &&
        last != io::SResult::EndOfStream)
      return 0;
    if (!r.count && r)
      last = io::SResult::WouldBlock;
    return r.count;
  }
  bool wouldBlock() const noexcept override {
    return last == io::SResult::WouldBlock;
  }
  io::SResult status() const noexcept { return last; }
  void reset() noexcept { last = io::SResult::Ok; }
};
inline nex::TftUpload::Options
uploadOptions(serial::IPort &port, const char *model, uint32_t baud) noexcept {
  nex::TftUpload::Options opts{model, port.config().baud, baud};
  opts.baudContext = &port;
  opts.changeBaud = [](void *ptr, uint32_t rate) noexcept {
    using B = nex::TftUpload::BaudResult;
    auto &p = *static_cast<serial::IPort *>(ptr);
    auto r = p.setBaud(rate);
    return r == io::SResult::Ok           ? B::Ready
           : r == io::SResult::WouldBlock ? B::Pending
                                          : B::Failed;
  };
  return opts;
}
} // namespace nex::v1
