// Diagnostic probe for the pre-v1 API. Run separately from acceptance tests.
#include "mockStream.hpp"
#include "nexFull.hpp"
#include <cstdio>
#include <string>
static std::uint32_t ticks;
static std::uint32_t now() noexcept { return ticks; }
struct Probe : nex::FullApplication {
  Probe(MockStream &s) : nex::FullApplication(s, {320, 240}, {now, 20}) {}
  unsigned success = 0;
  void onCompletion(const Completion &c) noexcept override {
    success += c.result == Result::Success;
  }
};
int main() {
  for (int i = 0; i < 4; ++i) {
    MockStream s;
    s.writeBudget = 512;
    Probe app(s);
    if (!i) {
      for (int j = 0; j < 10; ++j)
        app.requestCurrentPage();
      printf("pump=%d\n", int(app.pumpUntilIdle()));
    }
    if (i == 1) {
      app.assumeBkcmdAfterSync(nex::BkCmd::Always);
      app.sys[0] = 1;
      app.sys[1] = 2;
      app.update();
      ticks += 21;
      app.update();
      app.update();
      s.rx = {1, 255, 255, 255};
      app.update();
      printf("late success=%u\n", app.success);
    }
    if (i == 2) {
      s.writeBudget = 5;
      app.sys[0] = 1;
      app.sys[1] = 2;
      app.update();
      ticks += 1000;
      app.update();
      s.writeBudget = 512;
      app.update();
      printf("joined=%d\n",
             int(std::string(s.tx.begin(), s.tx.end()).find("sys0=sys1=2") !=
                 std::string::npos));
    }
    if (i == 3) {
      (void)app.requestRead(app.sys[0]);
      app.update();
      app.sys[0] = 42;
      s.rx = {0x71, 7, 0, 0, 0, 255, 255, 255};
      app.update();
      printf("mirror=%u\n", unsigned(app.sys[0]));
    }
  }
}
