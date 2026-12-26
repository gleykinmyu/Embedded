#include "../../tests/testPort.hpp"
#ifdef _WIN32
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <sys/socket.h>
#endif
#include "suite.hpp"
#include <cstdio>
#include <cstdlib>
struct Sim : TestStream {
#ifdef _WIN32
  SOCKET fd;
#else
  int fd;
#endif
  bool online = false;
  bool trace = false;
  bool connectLocal(int port) {
#ifdef _WIN32
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data))
      return false;
#endif
    fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)))
      return false;
#ifdef _WIN32
    u_long flag = 1;
    ioctlsocket(fd, FIONBIO, &flag);
#else
    fcntl(fd, F_SETFL, O_NONBLOCK);
#endif
    return online = true;
  }
  size_t write(const uint8_t *p, size_t n) override {
    if (trace)
      fprintf(stderr, "\nTX %.*s\n", int(n > 3 ? n - 3 : n),
              reinterpret_cast<const char *>(p));
    int k = send(fd, reinterpret_cast<const char *>(p), int(n), 0);
    return k > 0 ? k : 0;
  }
  size_t read(uint8_t *p, size_t n) override {
    int k = recv(fd, reinterpret_cast<char *>(p), int(n), 0);
    if (k == 0)
      online = false;
    if (trace && k > 0)
      fprintf(stderr, "%02x ", *p);
    return k > 0 ? k : 0;
  }
  size_t available() const noexcept override {
    char b;
    return recv(fd, &b, 1, MSG_PEEK) > 0 ? 1 : 0;
  }
  size_t availableForWrite() const override { return 256; }
  void purge() override {}
  void purgeOutput() override {}
  void flush() override {}
  bool open(uint32_t) override { return online; }
  void mockClose() override { online = false; }
  bool mockOpen() const override { return online; }
  Status getStatus() override { return Status::OK; }
  void clearErrors() override {}
};
// Simulator only. Never put writes of persistent defaults in the hardware loop.
static bool checkBrightness(suite::Runtime &app) {
  using namespace nex::v1;
  auto check = [&](int current, int saved) {
    auto a = app.readBrightness();
    auto b = app.readBrightnessDefault();
    std::printf("dim=%d dims=%d\n", int(a.value), int(b.value));
    return a && b && a.value == current && b.value == saved;
  };
  return check(100, 100) && app.setBrightness(70) == Error::Ok &&
         check(70, 100) && app.setBrightnessDefault(35) == Error::Ok &&
         check(35, 35) && app.setBrightness(100) == Error::Ok &&
         check(100, 35) && app.setBrightnessDefault(100) == Error::Ok &&
         check(100, 100);
}
static bool checkCanvas(suite::Runtime &app) {
  using namespace nex::v1;
  auto pg = app.currentPage();
  Canvas canvas(app, pg);
  auto errors = app.statistics().errors;
  if (canvas.clear({0}) != Error::Ok ||
      canvas.rectangle({2, 2}, {120, 90}, {65535}) != Error::Ok ||
      canvas.circle({50, 45}, 25, {2016}) != Error::Ok ||
      canvas.circle({50, 45}, 12, {31}, true) != Error::Ok ||
      canvas.bordered({150, 10}, 120, 40, {0}, {65535}, 2) != Error::Ok ||
      canvas.text({152, 12}, 116, 36, "NEXTION") != Error::Ok)
    return false;
  auto result = app.readBrightness();
  std::printf("Canvas errors=%u\n", unsigned(app.statistics().errors - errors));
  return result && app.statistics().errors == errors;
}
static bool checkTypes(suite::Suite &s) {
  using namespace nex::v1;
  using suite::Page;
  auto &app = s.app;
  const auto errors = app.statistics().errors;
  auto open = [&](Page page) {
    return app.navigate(page) == Error::Ok &&
           s.wait([&] { return app.pagePrepared(page); });
  };
  auto check = [&](Error sent, auto d, auto expected) {
    auto r = app.get(d);
    std::printf("%s.%s expected=%d got=%d sent=%d read=%d\n", d.path.object,
                d.path.property, int(expected), int(r.value), int(sent),
                int(r.error));
    return sent == Error::Ok && r && r.value == expected;
  };
  if (!open(Page::Strings))
    return false;
  bool ok = check(s.sample.setHorizontalAlignment(HAlign::Right),
                  s.sample.horizontalAlignment(), HAlign::Right);
  ok &= check(s.sample.setVerticalAlignment(VAlign::Top), s.sample.verticalAlignment(),
              VAlign::Top);
#ifdef SUITE_43
  if (!open(Page::Numbers))
    return false;
  ok &= check(s.num.setFormat(NumFormat::Hex), s.num.format(), NumFormat::Hex);
  if (!open(Page::Lists))
    return false;
  ok &= check(s.choice.setDirection(ComboExpandDirection::Down),
              s.choice.direction(), ComboExpandDirection::Down);
  ok &= check(s.choice.setMarker(ComboMarker::Triangle), s.choice.marker(),
              ComboMarker::Triangle);
#endif
  return ok && app.statistics().errors == errors;
}
int main(int argc, char **argv) {
  Sim p;
  const bool brightness = argc > 2 && nex::v1::View(argv[2]) == "--brightness";
  const bool canvas = argc > 2 && nex::v1::View(argv[2]) == "--canvas";
  const bool types = argc > 2 && nex::v1::View(argv[2]) == "--types";
  p.trace = argc > 2 && !types && !brightness && !canvas;
  if (argc < 2 || !p.connectLocal(std::atoi(argv[1])))
    return 2;
  suite::Suite bench(p, nullptr, [](const char *s) {
    std::fputs(s, stdout);
    std::fflush(stdout);
  });
  bench.app.start();
  auto start = nex::v1::os::now();
  while (!bench.app.ready() && nex::v1::os::now() - start < 4000)
    nex::v1::os::pause();
  bool ok = bench.app.ready() &&
            (types        ? checkTypes(bench)
             : canvas     ? checkCanvas(bench.app)
             : brightness ? checkBrightness(bench.app)
                          : bench.execute(0) && bench.execute(10));
  bench.app.stop();
  return ok ? 0 : 1;
}
