// Host-only UART fixture. Replace Panel with an opened serial::IPort on target.
#include "tests/panel.hpp"
#include "v1/components.hpp"

using namespace nex::v1;

struct Screen : Ui {
  std::atomic<bool> requested{false};
  void onEvent(const Event &event) override {
    if (event.matches(4, 2) && event.isRelease())
      requested = true;
  }
};

int main() {
  Panel panel;
  Screen screen;
  Application<> app(panel, screen, Panel::idle);
  Button<16> button(app, "b0", 4, 2);
  Text<24> label(app, "t0", 4, 3);
  ProgressBar progress(app, "j0", 4, 4);
  REQUIRE(app.start());
  until([&] { return app.pagePrepared(4); });
  REQUIRE(button.text.write("Start") == Error::Ok);
  panel.inject({0x65, 4, 2, 0}); // Simulated release from the HMI.
  until([&] { return screen.requested.load(); });
  REQUIRE(label.text.write("Running") == Error::Ok);
  REQUIRE(progress.value.write(65) == Error::Ok);
  const auto text = app.get(label.text);
  const auto value = app.get(progress.value);
  REQUIRE(text && text.value.view() == "Running");
  REQUIRE(value && value.value == 65);
  REQUIRE(app.stop() == Error::Ok);
}
