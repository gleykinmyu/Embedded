#include "panel.hpp"
#include "examples/suite/suite.hpp"

using namespace nex::v1;
static std::string output;
static void record(const char *line) {
  REQUIRE(line[0] == '{');
  output += line;
  REQUIRE(output.ends_with("}\r\n"));
}

int main() {
  String<8> name;
  REQUIRE(name.assign("abcde"));
  REQUIRE(name.assign(name.view().substr(1)));
  REQUIRE(name.view() == "bcde");
  Panel p;
  suite::Suite bench(p, Panel::idle, record);
  REQUIRE(bench.go(12).error == Error::Disconnected);
  REQUIRE(output.find("\"stage\":\"navigate\"") != std::string::npos);
  REQUIRE(bench.app.start());
  until([&]{ return bench.app.pagePrepared(4); });
  output.clear();
  REQUIRE(bench.wait([] { return false; }, 5).error == Error::Timeout);
  REQUIRE(output.find("\"online\":1") != std::string::npos);
  REQUIRE(bench.app.ready());
  REQUIRE(bench.go(Global).error == Error::Invalid);
  REQUIRE(bench.go(11));
  until([&]{ return bench.app.fifoAvailable() == suite::Profile::fifo; });
  output.clear();
  p.silent = true;
  REQUIRE(bench.go(12).error == Error::Disconnected);
  auto state = bench.app.protocolSnapshot();
  REQUIRE(state.stats.uptimeMs > 0 && state.stats.fifoPeak > 0);
  REQUIRE(state.failure.cause == Error::Timeout && state.failure.page == 11);
  REQUIRE(state.stats.disconnects == 1 && state.stats.timeouts == 1);
  REQUIRE(output.find("\"page\":255") != std::string::npos);
  REQUIRE(output.find("\"dropCause\":4") != std::string::npos);
  p.silent = false;
  until([&]{ return bench.app.ready(); });
  REQUIRE(bench.app.protocolSnapshot().failure.cause == Error::Timeout);
  bench.app.resetStatistics();
  REQUIRE(bench.app.protocolSnapshot().failure.cause == Error::Ok);
  REQUIRE(bench.app.stop() == Error::Ok);
}
