#include "core/nexGateway.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace nex {
void TranslateMessage(const RxFrame &, Message &);
}
using namespace nex;
static unsigned seed, iteration, accepted, errors;
static unsigned draw() {
  seed ^= seed << 13;
  seed ^= seed >> 17;
  seed ^= seed << 5;
  return seed;
}
static void require(bool condition, int line) {
  if (!condition) {
    std::fprintf(stderr, "line=%d iteration=%u state=%u\n", line, iteration,
                 seed);
    std::abort();
  }
}
#define CHECK(x) require((x), __LINE__)
struct Guarded {
  uint64_t left = 123456789;
  RxFramer parser;
  uint64_t right = 987654321;
  bool feed(uint8_t v) {
    bool ok = parser.appendByte(v);
    auto &f = parser.frame;
    CHECK(left == 123456789 && right == 987654321 &&
          f.length <= sizeof(f.payload) + 1);
    if (parser.takeError() != RxFramer::Error::None)
      ++errors;
    if (ok) {
      CHECK(f.length && !parser.pending());
      if (f.header == 0xa0 || f.header == 0xa1) {
        CHECK(f.length == 2u + f.payload[0]);
        if (f.header == 0xa1)
          CHECK(f.payload[0] >= 2);
      }
      if (f.header == 0x71)
        CHECK(f.length == 5);
      if (f.header == 0x65)
        CHECK(f.length == 4 && f.payload[2] <= 1);
      if (f.header == 0)
        CHECK(f.length == 1 ||
              (f.length == 3 && !f.payload[0] && !f.payload[1]));
      Message decoded{};
      TranslateMessage(f, decoded);
      ++accepted;
    }
    return ok;
  }
};
int main(int argc, char **argv) {
  seed = argc > 1 ? unsigned(std::strtoul(argv[1], nullptr, 0)) : 731;
  auto initial = seed;
  Guarded g;
  for (unsigned h : {0xa0u, 0xa1u})
    for (unsigned n = 0; n < 256; n++) {
      g.parser.reset();
      CHECK(!g.feed(h) && !g.feed(n));
      for (unsigned i = 0; i < n; i++)
        CHECK(!g.feed(255));
      CHECK(!g.feed(255) && !g.feed(255));
      CHECK(g.feed(255) == (n < RxFrame::MAX_PAYLOAD && (h == 0xa0 || n >= 2)));
    }
  for (unsigned n : {RxFrame::MAX_PAYLOAD - 1u, RxFrame::MAX_PAYLOAD + 0u,
                     RxFrame::MAX_PAYLOAD + 1u}) {
    g.parser.reset();
    g.feed(0x70);
    for (unsigned i = 0; i < n; i++)
      CHECK(!g.feed('A'));
    CHECK(!g.feed(255) && !g.feed(255));
    CHECK(g.feed(255) == (n <= RxFrame::MAX_PAYLOAD));
  }
  constexpr uint8_t special[] = {0,    0,    0x65, 0x66, 0x70, 0x71,
                                 0x88, 0xa0, 0xa1, 0xff, 0xff, 0xff};
  for (iteration = 0; iteration < 2000000; iteration++) {
    auto n = draw() % 80;
    for (unsigned i = 0; i < n; i++) {
      auto x = draw();
      g.feed((x & 1) ? uint8_t(x >> 8) : special[(x >> 8) % sizeof(special)]);
    }
    // A0/A1 may still need the length byte, 255 payload bytes and 3 FF.
    for (int i = 0; i < 1 + 255 + 3 && g.parser.pending(); i++)
      g.feed(255);
    CHECK(!g.parser.pending());
    uint32_t bits = draw();
    CHECK(!g.feed(0x71));
    for (unsigned i = 0; i < 4; i++)
      CHECK(!g.feed(uint8_t(bits >> (8 * i))));
    CHECK(!g.feed(255) && !g.feed(255) && g.feed(255));
    auto &f = g.parser.frame;
    CHECK(f.header == 0x71 && f.length == 5);
    for (unsigned i = 0; i < 4; i++)
      CHECK(f.payload[i] == uint8_t(bits >> (8 * i)));
  }
  std::printf("PASS seed=%u streams=%u accepted=%u detected_errors=%u\n",
              initial, iteration, accepted, errors);
}
