#pragma once
#include "nexNis.hpp"
#include "nexProtocol.hpp"
#include <array>
#include <string_view>

namespace nex::transfer {
template <size_t N>
constexpr std::string_view literal(const char (&s)[N]) {
  return {s, N - 1};
}
inline constexpr auto connection = literal("comok ");
// Discovery sends both delimiters. TxFramer appends the last one for TFT.
inline constexpr auto probe = [] {
  std::array<uint8_t, 2 * Physical::TERM_COUNT + sizeof(nis::verb::connect) - 1>
      data{};
  unsigned i = 0;
  for (auto b : Physical::FRAME_TERMINATORS)
    data[i++] = b;
  for (auto c : literal(nis::verb::connect))
    data[i++] = c;
  for (auto b : Physical::FRAME_TERMINATORS)
    data[i++] = b;
  return data;
}();
inline constexpr uint8_t ack = 0x05;
inline constexpr uint32_t uploadBlock = 4096, fileBlock = 4096;
inline constexpr uint32_t transparentLimit = 1024;
inline constexpr uint32_t noCrc = 0, modbus = 1, wordCrc = 10;
constexpr bool validCrc(uint32_t mode) {
  return mode == noCrc || mode == modbus || mode == wordCrc;
}
} // namespace nex::transfer
