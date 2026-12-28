#pragma once
#include "status.hpp"
#include "nex/components.hpp"
#ifdef NEX_SUITE_HMI
#include "Suite43.generated.hpp"
#endif
#include "nex/service.hpp"
#ifdef SUITE_43
#include "nex/binding.hpp"
#endif
namespace suite {
using namespace nex;
struct Profile : ServiceConfig {
  static constexpr int firstPwmPin = 6;
#ifdef SUITE_COMPACT
  static constexpr unsigned protocolStackWords = 768, uiStackWords = 768;
#endif
  static constexpr size_t ramLimit = 20000;
  static constexpr unsigned fifo = 10, events = 10;
};
using Runtime = Application<Profile>;
enum class Page : uint8_t {
  Home = 0,
  Graphics = 1,
  Ordering = 2,
  Strings = 3,
  Reads = 4,
  Events = 5,
  Dialogs = 6,
  Modal = 7,
  Recovery = 8,
  Stress = 9,
  Quiet = 10,
  Controls = 11,
  Numbers = 12,
  Lists = 13,
  Codes = 14
};
enum class Signal : uint8_t { PageEvent = 7, UserEvent = 42, Timer = 85 };
enum class Control : uint8_t {
  Page = 0,
  Run = 3,
  Tile = 5,
  Ten = 5,
  Hundred = 6,
  Thousand = 7,
  Transfer = 6,
  QuietWave = 1,
  Slider = 5,
  Graph = 6,
  Sample = 5,
  Message = 4,
  Check = 5,
  Radio = 6,
  Toggle = 7,
  Dual = 8,
  Bar = 5,
  Meter = 6,
  Num = 7,
  Decimal = 8,
  Choice = 5,
  Select = 6,
  Qr = 5,
  Timer = 6
};
} // namespace suite
template <> struct nex::IdTag<suite::Page> {
  using type = nex::PageTag;
};
template <> struct nex::IdTag<suite::Control> {
  using type = nex::ComponentTag;
};
namespace suite {
struct Suite final : Ui {
  Runtime app;
  Transfer transfer;
  Number<> a{app, {"sys0"}}, b{app, {"sys1"}};
#ifdef NEX_SUITE_HMI
  Slider<> slider{app, nex::hmi::Graphics::level};
  Waveform graph{app, nex::hmi::Graphics::wave};
  Text<16> sample{app, nex::hmi::Strings::sample};
#else
  Slider<> slider{app, "level", Page::Graphics, Control::Slider};
  Waveform graph{app, "wave", Page::Graphics, Control::Graph};
  Text<16> sample{app, "sample", Page::Strings, Control::Sample};
#endif
  Button<12> tile{app, "tile", Page::Events, Control::Tile};
  Text<64> message{app, "message", Page::Modal, Control::Message};
  Dialog<Runtime, 64> dialog{app, message.text, Page::Modal};
  os::Mutex guard;
  uint8_t pending = Global;
  bool busy = false;
  unsigned cycles = 10, entered = 0, received = 0, answered = 0, replaced = 0;
#ifdef SUITE_43
  Point position{35, 110};
#ifdef NEX_SUITE_HMI
  Checkbox check{app, nex::hmi::Controls::check1};
  Radio radio{app, nex::hmi::Controls::radio1};
  ToggleSwitch toggle{app, nex::hmi::Controls::sw1};
  DualStateButton<16> dual{app, nex::hmi::Controls::dual};
  ProgressBar bar{app, nex::hmi::Numbers::bar};
  Gauge<> meter{app, nex::hmi::Numbers::meter};
  Numeric<> num{app, nex::hmi::Numbers::num};
  XFloat<> decimal{app, nex::hmi::Numbers::decimal};
  ComboBox<> choice{app, nex::hmi::Lists::choice};
  TextSelect<> select{app, nex::hmi::Lists::select1};
  QRCode<31> qr{app, nex::hmi::Codes::qr1};
  Timer timer{app, nex::hmi::Codes::tm0};
#else
  Checkbox check{app, "check1", Page::Controls, Control::Check};
  Radio radio{app, "radio1", Page::Controls, Control::Radio};
  ToggleSwitch toggle{app, "sw1", Page::Controls, Control::Toggle};
  DualStateButton<16> dual{app, "dual", Page::Controls, Control::Dual};
  ProgressBar bar{app, "bar", Page::Numbers, Control::Bar};
  Gauge<> meter{app, "meter", Page::Numbers, Control::Meter};
  Numeric<> num{app, "num", Page::Numbers, Control::Num};
  XFloat<> decimal{app, "decimal", Page::Numbers, Control::Decimal};
  ComboBox<> choice{app, "choice", Page::Lists, Control::Choice};
  TextSelect<> select{app, "select1", Page::Lists, Control::Select};
  QRCode<31> qr{app, "qr1", Page::Codes, Control::Qr};
  Timer timer{app, "tm0", Page::Codes, Control::Timer};
#endif
  bool timerReceived = false;
  unsigned passes = 0, total = 0;
  static decltype(ProgressBar::value) &progress(Suite &s) {
    return s.bar.value;
  }
  // Demo state belongs to the UI task. The automatic suite never starts it.
  uint8_t demo = Global, paused = Global;
  int phase = 0, level = 73;
  int percent() const { return level; }
  static int triangle(int t) {
    t %= 200;
    return t <= 100 ? t : 200 - t;
  }
  void setDemo(uint8_t p, bool start) {
    demo = start ? p : Global;
    if (start && paused != p)
      phase = p == uint8_t(Page::Graphics) ? 100 : 72;
    paused = start ? Global : p;
    // The panel font uses ISO-8859-5.
    Text<0>(app, "run", p).text.write(
        start ? "\xc1\xe2\xde\xdf" : "\xb7\xd0\xdf\xe3\xe1\xe2\xd8\xe2\xec");
    status(p, start ? "PASS   /   RUN" : "PASS   /   STOP");
  }
  template <Page Target> static void beginDemo(void *context) {
    auto &s = *static_cast<Suite *>(context);
    if (s.app.pagePrepared(Target))
      s.setDemo(uint8_t(Target), true);
  }
  void onLeave(uint8_t) override { demo = paused = Global; }
  void animate(uint8_t p) {
    // Never accumulate old frames behind a slow panel. Leave room for
    // navigation and touch responses even during sustained drawing.
    if (p == uint8_t(Page::Graphics) && app.fifoAvailable() < Profile::fifo)
      return;
    phase = (phase + 4) % 200;
    int n = triangle(phase);
    if (p == uint8_t(Page::Graphics)) {
      slider.value = n;
      graph.add(WaveChannel::Ch0, 5 + triangle(2 * (phase + 198)));
      graph.add(WaveChannel::Ch0, 5 + triangle(2 * phase));
      Canvas canvas(app, Page::Graphics);
      canvas.fill({12, 125}, 201, 34, {4521});
      auto x = int16_t(12 + 2 * n);
      canvas.line({x, 125}, {x, 158}, {65535});
    } else if (p == uint8_t(Page::Numbers)) {
      level = n;
      meter.value = n * 360 / 100;
      num.value = n * 10;
      decimal.value = n * 99;
    }
  }
  using Bindings = BindingMap<Binding<&Suite::progress, &Suite::percent>>;
  void timerEvent(const Event &e) {
    if (e.length == 1 && e.bytes[0] == uint8_t(Signal::Timer)) {
      os::Lock l(guard);
      timerReceived = true;
    }
  }
#else
  Point position{50, 195};
#endif
  void (*output)(const char *);
  Runtime::StopGuard stopBeforeFields{app};
  Suite(serial::IPort &port, void (*log)(const char *))
      : app(port, *this), transfer(app, 7000), output(log) {}
  Suite(nex::wire::Port &port, bool (*idle)(nex::wire::Port &),
        void (*log)(const char *))
      : app(port, *this, idle), transfer(port, 7000), output(log) {}
  void status(PageId p, View s) {
    Text<0>(app, "status", p).text.write(s);
  }
  void onEnter(uint8_t p) override {
#ifdef SUITE_43
    if (p == uint8_t(Page::Numbers))
      level = 73;
#endif
    {
      os::Lock l(guard);
      ++entered;
    }
    if (p != uint8_t(Page::Quiet))
      status(p, "Connected");
    if (p == uint8_t(Page::Events))
      tile.setPosition(position);
  }
  uint32_t next = 0;
  void onRefresh(uint8_t p) override {
#ifdef SUITE_43
    if (demo == p)
      animate(p);
    if (p == uint8_t(Page::Numbers))
      Bindings::refresh(*this);
#endif
    if ((p != uint8_t(Page::Home) && p != uint8_t(Page::Recovery)) ||
        int32_t(os::now() - next) < 0)
      return;
    next = os::now() + 2000;
    auto s = app.statistics();
    ext::Wire w;
#ifdef SUITE_43
    if (p == uint8_t(Page::Recovery)) {
      ext::Wire detail;
      detail.add("START ")
          .number(s.startups)
          .add("  READY ")
          .number(s.readyFrames)
          .add("  SYNC ")
          .number(s.syncAttempts)
          .add("  SYNC TO ")
          .number(s.syncTimeouts);
      Text<0>(app, "help", p).text.write(detail.view());
      status(p, w.add("ERR ")
                    .number(s.errors)
                    .add("  TO ")
                    .number(s.timeouts)
                    .add("  DOWN ")
                    .number(s.disconnects)
                    .add("  UP ")
                    .number(s.reconnects)
                    .add("  HB ")
                    .number(s.heartbeats)
                    .view());
      return;
    }
    {
      os::Lock l(guard);
      if (total)
        w.add("PASS ").number(passes).add("/").number(total).add("    ");
    }
    status(p, w.add("RX ")
                  .number(s.rx)
                  .add("    ERR ")
                  .number(s.errors)
                  .add("    HB ")
                  .number(s.heartbeats)
                  .view());
#else
    status(p, w.add("Ready   RX ")
                  .number(s.rx)
                  .add("   Errors ")
                  .number(s.errors)
                  .add("   Heartbeat ")
                  .number(s.heartbeats)
                  .view());
#endif
  }
  void onDisconnect() override { dialog.close(Error::Disconnected); }
  static void result(void *x, Error e) {
    auto &self = *static_cast<Suite *>(x);
    os::Lock l(self.guard);
    if (e == Error::Replaced)
      ++self.replaced;
    if (e == Error::Ok)
      ++self.answered;
  }
  static void open(void *x) {
    auto &s = *static_cast<Suite *>(x);
    s.dialog.open("First", result, x);
    s.dialog.update("Updated");
    s.dialog.open("Replacement. Press OK.", result, x);
  }
  static void close(void *x) { static_cast<Suite *>(x)->dialog.close(); }
  void onEvent(const Event &e) override {
#ifdef SUITE_43
    if (EventMap<Route<EventKind::UserComponent, Page::Codes, Control::Page,
                       &Suite::timerEvent>>::dispatch(*this, e))
      return;
#endif
    if (e.kind == EventKind::UserComponent && tile.matches(e) &&
        e.length == 4) {
      // The panel has already moved the tile. Replay only on page entry.
      position = Point::fromDrag(e.bytes);
      ext::Wire w;
      w.add("Tile x=").number(position.x).add(" y=").number(position.y);
      status(Page::Events, w.view());
      return;
    }
    if (e.kind == EventKind::User || e.kind == EventKind::UserComponent) {
      os::Lock l(guard);
      if (e.length == 1 && e.kind == EventKind::User &&
          e.bytes[0] == uint8_t(Signal::UserEvent))
        received |= 1;
      if (e.matches(Page::Events, Control::Page) && e.length == 1 &&
          e.bytes[0] == uint8_t(Signal::PageEvent))
        received |= 2;
      return;
    }
    if (!e.isRelease())
      return;
    if (e.page == uint8_t(Page::Modal)) {
      dialog.close();
      return;
    }
    if (e.page == uint8_t(Page::Stress) &&
        e.component >= uint8_t(Control::Ten) &&
        e.component <= uint8_t(Control::Thousand)) {
      unsigned n = e.component == uint8_t(Control::Ten)       ? 10
                   : e.component == uint8_t(Control::Hundred) ? 100
                                                              : 1000;
      {
        os::Lock l(guard);
        cycles = n;
      }
      ext::Wire w;
      status(Page::Stress, w.number(n).add(" cycles selected").view());
      return;
    }
    if (e.matches(Page::Recovery, Control::Transfer)) {
      os::Lock l(guard);
      if (!busy)
        pending = uint8_t(Page::Quiet);
      return;
    }
    if (e.component == uint8_t(Control::Run)) {
#ifdef SUITE_43
      if (demo == e.page || paused == e.page) {
        setDemo(e.page, paused == e.page);
        return;
      }
#endif
      os::Lock l(guard);
      if (!busy)
        pending = e.page;
    }
  }
  struct WaitResult {
    Error error;
    operator bool() const { return error == Error::Ok; }
  };
  // Worker only. Every line fits the fixed ext::Wire payload, even at UINT32_MAX.
  WaitResult failed(View stage, Error error, uint32_t since) {
    const auto elapsed = os::now() - since;
    const auto d = app.protocolSnapshot();
    const auto &s = d.stats;
    const auto &f = d.failure;
    ext::Wire w;
    w.add("{\"stage\":\"").add(stage).add("\",\"elapsedMs\":").number(elapsed)
        .add(",\"error\":").number(int(error)).add(",\"online\":").number(d.online)
        .add(",\"page\":").number(d.page).add(",\"prepared\":").number(d.prepared)
        .add(",\"phase\":").number(d.phase).add(",\"running\":").number(d.running).add("}\r\n");
    output(w.bytes);
    w = {};
    w.add("{\"last\":").number(int(s.last)).add(",\"panelCode\":").number(int(s.panelCode))
        .add(",\"disconnects\":").number(s.disconnects).add(",\"syncAttempts\":").number(s.syncAttempts)
        .add(",\"timeouts\":").number(s.timeouts).add("}\r\n");
    output(w.bytes);
    w = {};
    w.add("{\"lastErrorMs\":").number(s.lastErrorMs).add(",\"lastDisconnectMs\":").number(s.lastDisconnectMs)
        .add(",\"rxBytes\":").number(s.rxBytes).add(",\"txBytes\":").number(s.txBytes).add("}\r\n");
    output(w.bytes);
    w = {};
    w.add("{\"dropCause\":").number(int(f.cause)).add(",\"dropPhase\":").number(f.phase)
        .add(",\"dropPage\":").number(f.page).add(",\"dropPrepared\":").number(f.prepared)
        .add(",\"waiting\":").number(f.waiting).add(",\"expect\":").number(f.expect).add("}\r\n");
    output(w.bytes);
    return {error};
  }
  template <class F> WaitResult wait(F f, unsigned ms = 4000) {
    auto start = os::now();
    while (!f()) {
      if (!app.ready())
        return failed("wait", Error::Disconnected, start);
      if (os::now() - start >= ms)
        return failed("wait", Error::Timeout, start);
      os::pause();
    }
    return {Error::Ok};
  }
  WaitResult go(uint8_t id) {
    if (app.currentPage() != id) {
      const auto start = os::now();
      const auto e = app.navigate(id);
      if (e != Error::Ok)
        return failed("navigate", e, start);
    }
    return wait([&] { return app.pagePrepared(id); });
  }
  bool report(int id, int expected, int actual, Error error = Error::Ok) {
    bool ok = expected == actual && error == Error::Ok;
#ifdef SUITE_43
    {
      os::Lock l(guard);
      ++total;
      if (ok)
        ++passes;
    }
#endif
    ext::Wire w;
    w.add("{\"id\":")
        .number(id)
        .add(",\"expected\":")
        .number(expected)
        .add(",\"actual\":")
        .number(actual)
        .add(",\"status\":\"")
        .add(ok ? "PASS" : "FAIL")
        .add("\",\"reason\":\"")
        .add(ok                   ? ""
             : error == Error::Ok ? "mismatch"
                                  : "protocol")
        .add("\",\"error\":")
        .number(int(error))
        .add("}\r\n");
    output(w.bytes);
    return ok;
  }
  // Worker only. get/readAll block touch, callbacks and refresh in UI.
  // FIFO space and preceding commands add to the response deadline.
  bool run(int id, bool automatic) {
    if (id < 0 || id >= Global) return false;
    if (auto result = go(id); !result)
      return report(id, id, app.currentPage(), result.error);
    bool ok = false;
    switch (Page(id)) {
    case Page::Graphics: {
      slider.setBackground(Color{1032});
      slider.value.write(150);
      auto r = app.get(slider.value);
      Canvas canvas(app, Page::Graphics);
#ifdef SUITE_43
      canvas.fill({12, 125}, 201, 34, {4521});
      canvas.line({18, 151}, {205, 132}, {18200});
      suite::drawStatus(canvas, "Canvas  /  Waveform", 176, 480);
#else
      canvas.line({30, 260}, {310, 260}, {65535});
      suite::drawStatus(canvas, "Canvas / Waveform");
#endif
      graph.clear();
      for (int i = 0; i < 24; i++)
#ifdef SUITE_43
        graph.add(WaveChannel::Ch0, i * 4);
#else
        graph.add(WaveChannel::Ch0, i * 8);
#endif
      ok = report(id, 100, r.value, r.error);
      break;
    }
    case Page::Ordering: {
      a = 100;
      a = 200;
      if (auto result = wait([&] { return a.status() == State::Confirmed; }); !result)
        return report(id, 200, -1, result.error);
      auto initial = app.get(a);
      a.write(100);
      auto first = app.get(a);
      a.write(101);
      auto last = app.get(a);
      ok = report(id, 3,
                  (initial && initial.value == 200) +
                      (first && first.value == 100) +
                      (last && last.value == 101));
      break;
    }
    case Page::Strings: {
      char external[] = "123456789012345";
      sample.text = "Ready"_st;
      sample.text.write("first");
      auto x = app.get(sample.text);
      sample.text.write(external);
      external[0] = 'X';
      auto y = app.get(sample.text);
      ok = report(id, 2,
                  (x && View(x.value) == "first") +
                      (y && View(y.value) == "123456789012345"));
      break;
    }
    case Page::Reads: {
      a.write(42);
      b.write(17);
      int32_t x = 0, y = 0;
      auto e = app.readAll(a, x, b, y);
      ok = report(id, 4217, x * 100 + y, e);
      break;
    }
    case Page::Events: {
      if (automatic) {
        {
          os::Lock l(guard);
          received = 0;
        }
        app.command("click run,0", Page::Events);
      }
      auto receivedAll = wait([&] {
        os::Lock l(guard);
        return received == 3;
      });
      unsigned value;
      {
        os::Lock l(guard);
        value = received;
        received = 0;
        if (pending == 5)
          pending = Global;
      }
      ok = report(id, 3, value, receivedAll.error);
      break;
    }
    case Page::Dialogs: {
      {
        os::Lock l(guard);
        answered = replaced = 0;
      }
      if (!app.post(open, this))
        return report(id, 7, app.currentPage(), Error::Busy);
      if (auto result = wait([&] {
            return app.currentPage() == uint8_t(Page::Modal) &&
                   message.text.status() == State::Confirmed;
          }); !result)
        return report(id, 7, app.currentPage(), result.error);
      if (automatic)
        app.post(close, this);
      auto returned = wait([&] { return app.pagePrepared(Page::Dialogs); },
                           automatic ? 4000 : 30000);
      unsigned value;
      {
        os::Lock l(guard);
        value = answered + replaced * 10;
      }
      ok = report(id, 11, value, returned.error);
      break;
    }
    case Page::Recovery: {
      auto r = app.readAckMode();
      auto prev = app.statistics().heartbeats;
      auto ping =
          wait([&] { return app.statistics().heartbeats > prev; }, 4500);
      ok = report(id, int(BkCmd::Always), int(r.value),
                  ping ? r.error : ping.error);
      break;
    }
    case Page::Quiet: {
      // quiet has no timers or touch scripts. Read its page number before raw
      // mode.
      auto current = app.readPageId();
      if (!current || current.value != uint8_t(Page::Quiet))
        return report(id, id, current.value, current.error);
      uint8_t ramp[128];
      for (unsigned i = 0; i < 128; ++i)
        ramp[i] = i + 10;
      auto request = Transfer::wave(Control::QuietWave, WaveChannel::Ch0, ramp);
      auto error = app.serviceOnPage(transfer, request, Page::Quiet);
      if (error != Error::Ok)
        return report(id, 128, 0, error);
      auto started = os::now();
      while (!app.ready() && os::now() - started < 4000)
        os::pause();
      if (!app.ready())
        return report(id, 128, 0, Error::Timeout);
      ok = report(id, 128, 128);
      auto hold = os::now();
      while (os::now() - hold < 500)
        os::pause();
      return go(uint8_t(Page::Recovery)) && ok;
    }
#ifdef SUITE_43
    case Page::Controls: {
      check.checked.write(true);
      radio.checked.write(true);
      toggle.checked.write(true);
      dual.checked.write(true);
      bool x = false, y = false, z = false, q = false;
      auto err = app.readAll(check.checked, x, radio.checked, y, toggle.checked,
                             z, dual.checked, q);
      ok = report(id, 4, x + y + z + q, err);
      break;
    }
    case Page::Numbers: {
      if (auto result = wait([&] { return bar.value.status() == State::Confirmed; }); !result)
        return report(id, 73, 0, result.error);
      meter.value.write(135);
      num.value.write(407);
      decimal.value.write(1234);
      uint8_t x = 0;
      uint16_t y = 0;
      int32_t z = 0, q = 0;
      auto err = app.readAll(bar.value, x, meter.value, y, num.value, z,
                             decimal.value, q);
      ok =
          report(id, 4, (x == 73) + (y == 135) + (z == 407) + (q == 1234), err);
      break;
    }
    case Page::Lists: {
      choice.value.write(1);
      select.value.write(2);
      uint16_t x = 0, y = 0;
      auto err = app.readAll(choice.value, x, select.value, y);
      ok = report(id, 12, x * 10 + y, err);
      break;
    }
    case Page::Codes: {
      qr.text.write("NX4827P043");
      auto code = app.get(qr.text);
      {
        os::Lock l(guard);
        timerReceived = false;
      }
      timer.setPeriodMs(200);
      timer.setEnabled(true);
      auto fired = wait([&] {
        os::Lock l(guard);
        return timerReceived;
      });
      ok = report(id, 2, (code && View(code.value) == "NX4827P043") + fired,
                  fired ? code.error : fired.error);
      break;
    }
#endif
    case Page::Stress: {
      unsigned n;
      {
        os::Lock l(guard);
        n = cycles;
      }
      unsigned i = 0;
      for (; i < n && app.ready(); i++) {
        a.write(i);
        auto r = app.get(a);
        if (!r || r.value != int(i))
          break;
      }
      ok = report(id, n, i);
      break;
    }
    default: // No standalone scenario for this page.
      break;
    }
    status(static_cast<uint8_t>(id), ok ? "PASS" : "FAIL - see USART1");
#ifdef SUITE_43
    if (ok && !automatic && id == uint8_t(Page::Graphics))
      app.post(beginDemo<Page::Graphics>, this);
    if (ok && !automatic && id == uint8_t(Page::Numbers))
      app.post(beginDemo<Page::Numbers>, this);
#endif
    return ok;
  }
  bool execute(int id) {
    auto start = os::now();
    if (auto result = wait([&] { return app.pagePrepared(app.currentPage()); }); !result)
      return report(id, id, app.currentPage(), result.error);
    {
      os::Lock l(guard);
      busy = true;
#ifdef SUITE_43
      if (id == uint8_t(Page::Home)) {
        total = 0;
        passes = 0;
      }
#endif
    }
    auto initial = app.statistics();
    bool success = true;
    if (id == uint8_t(Page::Home)) {
#ifdef SUITE_43
      for (Page i : {Page::Graphics, Page::Ordering, Page::Strings, Page::Reads,
                     Page::Events, Page::Dialogs, Page::Recovery, Page::Stress,
                     Page::Controls, Page::Numbers, Page::Lists, Page::Codes}) {
#else
      for (Page i :
           {Page::Graphics, Page::Ordering, Page::Strings, Page::Reads,
            Page::Events, Page::Dialogs, Page::Recovery, Page::Stress}) {
#endif
        if (!run(uint8_t(i), true))
          success = false;
        if (!app.ready())
          break;
      }
      if (app.ready()) {
        success = go(uint8_t(Page::Home)) && success;
      }
    } else
      success = run(id, false);
    auto s = app.statistics();
    ext::Wire w;
    w.add("{\"ms\":")
        .number(os::now() - start)
        .add(",\"ops\":")
        .number(s.completed)
        .add(",\"errors\":")
        .number(s.errors)
        .add(",\"fifo\":")
        .number(s.fifoPeak)
        .add(",\"events\":")
        .number(s.eventPeak)
        .add(",\"ioFreeWords\":")
        .number(app.protocolSpare())
        .add(",\"uiFreeWords\":")
        .number(app.uiSpare())
        .add("}\r\n");
    output(w.bytes);
#ifdef NEX_FREERTOS
    ext::Wire stack;
    stack.add("{\"workerFreeWords\":")
        .number(uxTaskGetStackHighWaterMark(nullptr))
        .add("}\r\n");
    output(stack.bytes);
#endif
    {
      os::Lock l(guard);
      busy = false;
    }
    const auto end = app.statistics();
    return success && app.ready() && end.errors == initial.errors &&
           end.timeouts == initial.timeouts &&
           end.disconnects == initial.disconnects;
  }
  void poll() {
    uint8_t id;
    {
      os::Lock l(guard);
      id = pending;
      pending = Global;
    }
    if (id != Global)
      execute(id);
  }
};
} // namespace suite
