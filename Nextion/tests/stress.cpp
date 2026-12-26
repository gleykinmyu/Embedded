#include "testPort.hpp"
#include "v1/components.hpp"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>
using namespace nex::v1;
static std::atomic<unsigned> allocations{0};
#ifndef NEX_SANITIZED
void *operator new(size_t n) {
  ++allocations;
  if (auto *p = std::malloc(n))
    return p;
  throw std::bad_alloc();
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, size_t) noexcept { std::free(p); }
void *operator new[](size_t n) { return ::operator new(n); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete[](void *p, size_t) noexcept { std::free(p); }
#endif
// Single protocol owner. No dynamic containers or formatting in the device.
struct Device : TestStream {
  uint8_t rx[64]{};
  size_t pos = 0, len = 0;
  int mode = 3, values[3]{};
  std::atomic<bool> restart{false};
  std::atomic<unsigned> serviced[2]{};
  void end() {
    for (int i = 0; i < 3; i++)
      rx[len++] = 255;
  }
  size_t write(const uint8_t *p, size_t n) override {
    View s(reinterpret_cast<const char *>(p), n - 3);
    if (s.substr(0, 7) == "printh ") {
      rx[len++] = 162;
      for (size_t i = 10; i < 34; i += 3) {
        char b[3] = {s[i], s[i + 1], 0};
        rx[len++] = uint8_t(std::strtol(b, nullptr, 16));
      }
    } else if (s == "sendme") {
      rx[len++] = 102;
      rx[len++] = 4;
    } else if (s.substr(0, 4) == "get ") {
      rx[len++] = 113;
      unsigned v = s == "get bkcmd" ? mode : values[s[7] - 48];
      for (int i = 0; i < 4; ++i)
        rx[len++] = uint8_t(v >> (8 * i));
    } else {
      if (s.substr(0, 6) == "bkcmd=")
        mode = s[6] - 48;
      if (s.substr(0, 3) == "sys") {
        auto index = s[3] - 48;
        values[index] = 0;
        for (auto c : s.substr(5))
          values[index] = values[index] * 10 + c - 48;
        if (index < 2)
          ++serviced[index];
      }
      if (mode != 3)
        return n;
      rx[len++] = 1;
    }
    end();
    return n;
  }
  size_t read(uint8_t *p, size_t) override {
    if (pos == len) {
      pos = len = 0;
      if (!restart.exchange(false))
        return 0;
      rx[len++] = 136;
      end();
    }
    *p = rx[pos++];
    return 1;
  }
  size_t available() const noexcept override { return len - pos; }
  size_t availableForWrite() const override { return 163; }
  void purge() override {}
  void purgeOutput() override {}
  void flush() override {}
  bool open(uint32_t) override { return true; }
  void mockClose() override {}
  bool mockOpen() const override { return true; }
  Status getStatus() override { return Status::OK; }
  void clearErrors() override {}
};
struct Observer : Ui {
  std::atomic<unsigned> posts{0};
};
int main(int argc, char **argv) {
  unsigned ms = argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 2000;
  Device d;
  Observer ui;
  Application<> app(d, ui, [](nex::wire::Port &) { return true; });
  Number<> x(app, {"sys0"}), y(app, {"sys1"}), z(app, {"sys2"});
  std::atomic<bool> done{false}, go{false};
  std::atomic<unsigned> reads{0}, invalid{0};
  std::thread producer([&] {
    while (!go)
      os::pause();
    unsigned i = 0;
    while (!done) {
      x = ++i;
      y = i;
      os::pause();
    }
  });
  std::thread writer([&] {
    while (!go)
      os::pause();
    while (!done) {
      if (app.ready())
        app.command("dim=70");
      else
        os::pause();
    }
  });
  std::thread reader([&] {
    while (!go)
      os::pause();
    int i = 0;
    while (!done) {
      if (!app.ready()) {
        os::pause();
        continue;
      }
      auto session = app.statistics().reconnects;
      z.write(++i);
      auto r = app.get(z);
      if (r) {
        ++reads;
        if (r.value != i && session == app.statistics().reconnects)
          ++invalid;
      }
    }
  });
  app.start();
  while (!app.ready())
    os::pause();
  auto start = os::now(), before = allocations.load();
  go = true;
  unsigned restart = ms / 2;
  while (os::now() - start < ms) {
    if (os::now() - start > restart) {
      d.restart = true;
      restart = ms;
    }
    app.post([](void *p) { ++static_cast<Observer *>(p)->posts; }, &ui);
    os::pause();
  }
  done = true;
  reader.join();
  writer.join();
  producer.join();
  unsigned heap = allocations - before;
  auto s = app.statistics();
  app.stop();
  printf("ms=%u completed=%u fifo=%zu events=%zu reads=%u stale=%u posts=%u "
         "heap=%u state=%u,%u reconnects=%u timeouts=%u losses=%u errors=%u\n",
         os::now() - start, s.completed, s.fifoPeak, s.eventPeak, reads.load(),
         invalid.load(), ui.posts.load(), heap, d.serviced[0].load(),
         d.serviced[1].load(), s.reconnects, s.timeouts, s.losses, s.errors);
  return heap || invalid || !reads || !d.serviced[0] || !d.serviced[1] ||
         s.reconnects != 1 || s.disconnects != 1 || s.timeouts || !ui.posts;
}
