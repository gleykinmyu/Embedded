#pragma once
#include "testPort.hpp"
#include "mockStream.hpp"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#define REQUIRE(x)                                                             \
  do {                                                                         \
    if (!(x)) {                                                                \
      fprintf(stderr, "line %d: %s\n", __LINE__, #x);                          \
      std::abort();                                                            \
    }                                                                          \
  } while (0)
template <class F> void until(F f) {
  for (int i = 0; i < 3000; ++i) {
    if (f())
      return;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  REQUIRE(false);
}
// Independent panel. Only bytes cross the driver boundary.
struct Panel : TestStream {
  mutable std::mutex lock;
  std::string partial;
  std::deque<uint8_t> rx;
  std::map<std::string, std::string> vars;
  std::vector<std::string> log;
  std::atomic<bool> opened{true}, hold{false}, silent{false}, badMode{false},
      drain{true};
  std::atomic<int> budget{10000000}, page{4};
  int mode = 1;
  unsigned seed = 731;
  void push(std::initializer_list<uint8_t> b) {
    rx.insert(rx.end(), b);
    rx.insert(rx.end(), 3, 255);
  }
  void inject(std::initializer_list<uint8_t> b) {
    std::lock_guard<std::mutex> g(lock);
    push(b);
  }
  void numeric(int n) {
    push(
        {113, uint8_t(n), uint8_t(n >> 8), uint8_t(n >> 16), uint8_t(n >> 24)});
  }
  size_t count(std::string cmd) {
    std::lock_guard<std::mutex> g(lock);
    size_t n = 0;
    for (auto &s : log)
      n += s == cmd;
    return n;
  }
  virtual void execute(std::string s) {
    log.push_back(s);
    if (silent)
      return;
    if (s.rfind("printh ", 0) == 0) {
      for (size_t i = 7; i < s.size(); i += 3)
        rx.push_back(
            uint8_t(std::strtoul(s.substr(i, 2).c_str(), nullptr, 16)));
      return;
    }
    if (s == "get dp") {
      numeric(page.load());
      return;
    }
    if (s == "get bkcmd") {
      numeric(badMode ? 0 : mode);
      return;
    }
    if (s == "sendme") {
      push({102, uint8_t(page.load())});
      return;
    }
    if (s.rfind("bkcmd=", 0) == 0)
      mode = s.back() - 48;
    else if (hold)
      return;
    else if (s.rfind("page ", 0) == 0)
      page = std::atoi(s.c_str() + 5);
    else if (s.rfind("get ", 0) == 0) {
      auto name = s.substr(4);
      if (name == "bad") {
        push({26});
        return;
      }
      auto v = vars[name];
      if (v.size() >= 2 && v[0] == '"') {
        rx.push_back(112);
        rx.insert(rx.end(), v.begin() + 1, v.end() - 1);
        rx.insert(rx.end(), 3, 255);
      } else
        numeric(std::atoi(v.c_str()));
      return;
    } else if (s.find('=') != s.npos)
      vars[s.substr(0, s.find('='))] = s.substr(s.find('=') + 1);
    if (mode == 3)
      push({1});
  }
  size_t write(const uint8_t *p, size_t n) override {
    std::lock_guard<std::mutex> g(lock);
    seed = 1664525 * seed + 1013904223;
    n = std::min({n, size_t(budget.load()), size_t(1 + seed % 20)});
    budget -= int(n);
    partial.append(reinterpret_cast<const char *>(p), n);
    // A waveform sample and the following page probe can share a UART write.
    for (;;) {
      const auto end = partial.find("\xff\xff\xff");
      if (end == std::string::npos)
        break;
      auto command = partial.substr(0, end);
      partial.erase(0, end + 3);
      execute(command);
    }
    return n;
  }
  size_t read(uint8_t *p, size_t) override {
    std::lock_guard<std::mutex> g(lock);
    if (rx.empty())
      return 0;
    *p = rx.front();
    rx.pop_front();
    return 1;
  }
  size_t available() const noexcept override {
    std::lock_guard<std::mutex> g(lock);
    return rx.size();
  }
  size_t availableForWrite() const override { return 20; }
  void purge() override {}
  void purgeOutput() override {}
  void flush() override {}
  bool open(uint32_t) override { return opened = true; }
  void mockClose() override { opened = false; }
  bool mockOpen() const override { return opened; }
  Status getStatus() override { return Status::OK; }
  void clearErrors() override {}
  static bool idle(nex::wire::Port &s) {
    return static_cast<Panel &>(s).drain;
  }
};
