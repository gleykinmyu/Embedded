#include "tests/panel.hpp"
#include "v1/components.hpp"

using namespace nex::v1;

int main() {
  Panel panel;
  Ui ui;
  Application<> app(panel, ui, Panel::idle);
  Waveform plot(app, "s0", 5, 1);
  REQUIRE(app.start());
  until([&] { return app.pagePrepared(4); });
  REQUIRE(app.navigate(5) == Error::Ok);
  until([&] { return app.pagePrepared(5); });
  REQUIRE(app.setBrightness(60) == Error::Ok);
  auto level = app.readBrightness();
  REQUIRE(level && level.value == 60);
  for (unsigned sample : {10u, 40u, 90u, 50u})
    REQUIRE(plot.add(WaveChannel::Ch0, sample) == Error::Ok);
  until([&] { return panel.count("add 1,0,50") == 1; });
  REQUIRE(app.stop() == Error::Ok);
}
