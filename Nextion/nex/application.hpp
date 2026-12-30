#pragma once
#include "../core/nexMessages.hpp"
#include "../core/nexTimeout.hpp"
#include "gesture.hpp"
#include "system.hpp"
#include <optional>
namespace nex {
using Mode = BkCmd;
struct Config {
  static constexpr bool gestures = false;
  static constexpr uint32_t longPressMs = 800, gestureGraceMs = 20;
  static constexpr bool extendedTouch = false;
  using Service = void;
  static constexpr Mode mode = Mode::Always;
  static constexpr int firstPwmPin = 4; // Enhanced. Set to 6 for Intelligent.
  static constexpr unsigned fifo = 8, events = 8, burst = 8,
                            protocolStackWords = 1280, uiStackWords = 1280;
  // Времена в мс. Размеры стеков выше заданы в словах FreeRTOS.
  static constexpr unsigned heartbeatMs = 1000, timeoutMs = 300,
                            bootTimeoutMs = 5000, stallMs = 300, misses = 3,
                            refreshMs = 100, retryMs = 100, retryMaxMs = 5000,
                            baud = 250000;
  // Optional time limit for a full FIFO, separate from the response timer.
  static constexpr uint32_t fifoWaitMs = 0;
  static constexpr size_t ramLimit = 0;
  static constexpr bool reads = true, logging = false;
  static uint32_t now() { return os::now(); }
};
enum class BootSource : uint8_t { None, Preamble, Ready };
struct Statistics {
  uint32_t completed = 0, errors = 0, losses = 0, reconnects = 0, timeouts = 0,
           rx = 0, heartbeats = 0;
  size_t fifoPeak = 0, eventPeak = 0;
  Error last = Error::Ok;
  PanelStatus panelCode = PanelStatus::Unrecognized_Header;
  uint32_t cancelled = 0, fifoWaits = 0, maxFifoWaitMs = 0;
  uint32_t lastErrorMs = 0, lastDisconnectMs = 0, lastDowntimeMs = 0;
  uint32_t maxResponseMs = 0, uptimeMs = 0;
  uint32_t rxBytes = 0,
           txBytes =
               0; // Normal protocol, excluding exclusive service payloads.
  uint32_t disconnects = 0, syncAttempts = 0, syncTimeouts = 0;
  BootSource bootSource = BootSource::None;
  bool bootSyncValid = false, bootLinkValid = false;
  uint32_t startups = 0, readyFrames = 0;
  uint32_t retryMs = 0, peakRetryMs = 0, startupSyncMs = 0, startupLinkMs = 0;
};
struct Event {
  EventKind kind = EventKind::None;
  bool isPress() const { return isTouch(TouchState::Press); }
  bool isGesture(GestureKind k) const {
    return kind == EventKind::Gesture && length == 1 && bytes[0] == uint8_t(k);
  }
  bool isLongPress() const {
    return isTouch(TouchState::LongPress) || isGesture(GestureKind::LongPress);
  }
  bool isShortPress() const { return isGesture(GestureKind::ShortPress); }
  bool isLongRelease() const { return isGesture(GestureKind::LongRelease); }
  bool isCancelled() const { return isGesture(GestureKind::Cancel); }
  bool isRelease() const { return isTouch(TouchState::Release); }
  uint8_t page = Global, component = 0, length = 0;
  uint8_t bytes[RxFrame::MAX_PAYLOAD]{};
  uint32_t epoch = 0;
  void (*work)(void *) = nullptr;
  void *context = nullptr;
  bool matches(PageId p, ComponentId i) const {
    return page == p && component == i;
  }
  std::optional<TouchState> touchState() const {
    uint8_t raw;
    if (kind == EventKind::Touch && length == 1)
      raw = bytes[0];
    else if ((kind == EventKind::Coordinates ||
              kind == EventKind::SleepCoordinates) &&
             length == msg::payloadSize(msg::evTouchXY::Length))
      raw = bytes[length - 1];
    else
      return {};
    if (raw > uint8_t(kind == EventKind::Touch ? TouchState::LongPress
                                               : TouchState::Press))
      return {};
    return static_cast<TouchState>(raw);
  }
  bool isTouch(TouchState state) const {
    return kind == EventKind::Touch && length == 1 &&
           touchState() == state;
  }
};
template <unsigned N> struct TouchGroup {
  struct Key {
    uint8_t page, id;
  };
  Key keys[N];
  bool matches(const Event &e) const {
    if (e.kind != EventKind::Touch && e.kind != EventKind::Gesture &&
        e.kind != EventKind::UserComponent)
      return false;
    for (auto k : keys)
      if (e.matches(k.page, k.id))
        return true;
    return false;
  }
  bool pressed(const Event &e) const { return matches(e) && e.isPress(); }
  bool released(const Event &e) const { return matches(e) && e.isRelease(); }
  bool longPressed(const Event &e) const {
    return matches(e) && e.isLongPress();
  }
  bool shortPressed(const Event &e) const {
    return matches(e) && e.isShortPress();
  }
  bool longReleased(const Event &e) const {
    return matches(e) && e.isLongRelease();
  }
  bool cancelled(const Event &e) const { return matches(e) && e.isCancelled(); }
};
template <class... W> constexpr auto touchGroup(const W &...w) {
  static_assert(sizeof...(w) > 0, "Empty touch group");
  using G = TouchGroup<sizeof...(w)>;
  auto key = []<class T>(const T &widget) -> typename G::Key {
    // Preserve the same ID domains and range checks as Component.
    static_assert(std::is_convertible_v<decltype(widget.page), PageId> &&
                  std::is_convertible_v<decltype(widget.id), ComponentId>,
                  "Expected page and component IDs in that order");
    if constexpr (requires { T::kind; })
      return {PageId{T::page}, ComponentId{T::id}};
    else
      return {PageId{widget.page}, ComponentId{widget.id}};
  };
  G result{{key(w)...}};
  if constexpr ((requires { W::kind; } && ...)) {
    static_assert(
        [] {
          constexpr typename G::Key keys[] = {
              {PageId{W::page}, ComponentId{W::id}}...};
          for (unsigned i = 0; i < sizeof...(W); ++i) {
            if (keys[i].page != keys[0].page)
              return false;
            for (unsigned j = 0; j < i; ++j)
              if (keys[i].id == keys[j].id)
                return false;
          }
          return true;
        }(),
        "Touch group requires unique component IDs on one page");
  }
  return result;
}
struct Ui {
  // UI task, after a startup preamble. Wait for onReconnect before normal I/O.
  virtual void onSleepChanged(bool) {}
  virtual void onStartup() {}
  virtual void onEnter(uint8_t) {}
  virtual void onLeave(uint8_t) {}
  virtual void onReconnect(uint8_t) {}
  virtual void onDisconnect() {}
  virtual void onRefresh(uint8_t) {}
  virtual void onCancel() {}
  virtual void onEvent(const Event &) {}
};

template <class C = Config>
class Application final : public ext::Port, public SystemApi<Application<C>> {
  // A2 is a private synchronization echo, separate from project events A0/A1.
  static constexpr uint8_t MarkerHeader = 0xa2;
  static constexpr unsigned TokenBytes = 8;
  static constexpr uint8_t Ready = uint8_t(msg::evSystem::Code::NextionReady);
  static_assert(RxFrame::MAX_PAYLOAD >= TokenBytes,
                "v1 sync marker needs 8 RX bytes");
  static_assert(C::fifo && C::events && C::fifo < 65535,
                "queued and active writes must fit strictPending");
  static_assert(C::mode == Mode::OnFailure || C::mode == Mode::Always,
                "normal operation requires error responses");
  static_assert(C::burst && C::baud && C::misses);
  wire::Port &io;
  using Action = detail::Action;
  static constexpr bool enabledHold = C::gestures;
  static_assert(!enabledHold || !C::extendedTouch,
                "Choose MCU or HMI long press");
  static_assert(!enabledHold ||
                (C::longPressMs &&
                 C::gestureGraceMs <= UINT32_MAX - C::longPressMs));
  struct Empty {};
  struct HoldState : detail::Hold<C> {
    uint16_t token{};
  };
  [[no_unique_address]] std::conditional_t<enabledHold, HoldState, Empty> g;

  Ui &ui;
  void invalidate() {
    if constexpr (enabledHold) {
      g.clear();
      ++g.token;
    }
  }
  bool (*drained)(wire::Port &);
  os::Task<C::protocolStackWords> protocol;
  os::Task<C::uiStackWords> display;
  os::Ring<detail::RuntimeCommand, C::fifo> fifo;
  os::Ring<Event, C::events> events;
  Statistics stats{};
  bool running = false, online = false, prepared = false, lost = false,
       protocolDone = true, uiDone = true, asleep = false;
  uint8_t page = Global;
  uint32_t epoch = 0, generation = 0, callbackEpoch = 0;
  bool currentRoute(uint8_t p) const override {
    return p == Global || !running || !display.current() ||
           callbackEpoch == epoch;
  }
  detail::Mirror *cursor = nullptr;
  unsigned consecutive = 0, missed = 0;
  RxFramer parser;
  enum class Phase {
    Retry,
    Wake,
    Boundary,
    Quiet,
    Marker,
    ModeSet,
    Verify,
    Page,
    Idle,
    Operation,
    Ping,
    ServiceMode,
    ServiceCheck,
    ServicePage,
    Binary,
    CancelBinary,
    Quarantine
  };
  Phase phase = Phase::Retry;
  // Preserve the last online failure across retries, before clearing page/phase.
  struct LinkFailure {
    Error cause = Error::Ok;
    uint8_t phase = 0, page = Global, expect = 0;
    bool waiting = false, prepared = false;
  } lastFailure{};
  detail::RuntimeCommand active{};
  ext::Wire tx{};
  size_t offset = 0;
  bool waiting = false;
  uint32_t progress = 0, sent = 0, lastRx = 0, attempt = 0, drainMs = 0;
  char token[TokenBytes]{};
  bool recovering = false, startupPending = false;
  uint32_t startupAt = 0, startedAt = 0, lostAt = 0;
  bool waveFence = false;
  Error waveError = Error::Ok;
  bool measuringBoot = false, firstProbe = false;
  uint32_t drainTimeoutMs() const {
    // Allow the last drain tick, then expire on the next one.
    constexpr auto limit = timing::Timeout::kMaxDuration;
    if (C::stallMs >= limit || drainMs >= limit - C::stallMs)
      return limit;
    return C::stallMs + drainMs + 1u;
  }
  // Both public readers hold mutex. Avoid recursively taking it.
  void refreshStatistics() {
    stats.uptimeMs = C::now() - startedAt;
    stats.fifoPeak = fifo.peak;
    stats.eventPeak = events.peak;
  }
  void note(Error e) {
    if (e == Error::Ok || e == Error::Sent || e == Error::Disconnected ||
        e == Error::Stopped)
      return;
    // Navigation cancels work for the old page. Preserve PageChanged for
    // callers, but distinguish these cancellations from communication errors.
    if (e == Error::PageChanged) {
      ++stats.cancelled;
      return;
    }
    stats.last = e;
    stats.lastErrorMs = C::now() - startedAt;
    if (e == Error::Timeout) {
      if (online)
        ++stats.timeouts;
      else
        ++stats.syncTimeouts;
    } else
      ++stats.errors;
    if constexpr (C::logging)
      C::log(e);
  }
  bool stale(const detail::RuntimeCommand &c) const {
    return c.page != Global && (page != c.page || epoch != c.epoch);
  }
  // A page event can overtake an in-flight write. Only a missing local
  // target on a confirmed obsolete route is a navigation cancellation.
  Error panelFailure(uint8_t header) const {
    const auto code = PanelStatus(header);
    if (stale(active) && (code == PanelStatus::Invalid_CompId ||
                          code == PanelStatus::Invalid_VarName_Attr ||
                          code == PanelStatus::Invalid_Waveform_ID_Channel))
      return Error::PageChanged;
    return Error::Panel;
  }
  void complete(detail::RuntimeCommand &c, Error e, const RxFrame *f = nullptr) {
    detail::Mirror *m = c.mirror;
    if (m && c.strict)
      --m->strictPending;
    if (m && f && c.expect) {
      // Return the panel value, but never erase an unsent or newer State.
      if (!m->receive(*f, c.revision == m->revision))
        e = Error::Invalid;
    } else if (m && c.revision == m->revision) {
      m->state = e == Error::Ok     ? State::Confirmed
                 : e == Error::Sent ? State::Sent
                                    : State::Invalid;
    }
    if (c.reply) {
      if (f)
        c.reply->frame = *f;
      c.reply->error = e;
    }
    c = {};
    ++stats.completed;
    note(e);
  }
  void disconnect(Error e, uint32_t now, bool boot = false) {
    invalidate();
    if (online && e != Error::Ok && e != Error::Stopped)
      lastFailure = {e, uint8_t(phase), page, active.expect, waiting, prepared};
    bool unsafe = phase == Phase::Quarantine ||
                  ((phase == Phase::Binary || phase == Phase::CancelBinary) &&
                   e != Error::Ok);
    if constexpr (!std::is_void_v<typename C::Service>) {
      if ((phase == Phase::Binary || phase == Phase::CancelBinary) && unsafe)
        static_cast<typename C::Service *>(active.reply)->abort();
    }
    if (phase == Phase::Operation || phase == Phase::ServiceMode ||
        phase == Phase::ServiceCheck || phase == Phase::ServicePage ||
        phase == Phase::Binary || phase == Phase::CancelBinary)
      complete(active, e);
    else
      note(e);
    while (fifo.count) {
      auto c = fifo.pop();
      complete(c, Error::Disconnected);
    }
    if (boot || unsafe || e == Error::Stopped) {
      stats.retryMs = 0;
    } else {
      // Increase the pause only after a failed sync. Saturate before doubling.
      constexpr uint32_t limit =
          C::retryMaxMs < C::retryMs ? C::retryMs : C::retryMaxMs;
      auto &delay = stats.retryMs;
      delay = online || !delay    ? C::retryMs
              : delay > limit / 2 ? limit
                                  : delay * 2;
      if (delay > stats.peakRetryMs)
        stats.peakRetryMs = delay;
    }
    if (online) {
      // A successful exclusive transfer also re-syncs the protocol, but
      // involves no loss of the physical link.
      if (e != Error::Ok && e != Error::Stopped) {
        ++stats.disconnects;
        lostAt = now;
        stats.lastDisconnectMs = now - startedAt;
        recovering = true;
      }
      for (auto *m = head; m; m = m->next)
        if (m->known) {
          m->state = State::Invalid;
          ++m->revision;
        }
      ++generation;
      ++epoch;
      online = false;
      prepared = false;
      page = Global;
    }
    parser.reset();
    phase = unsafe ? Phase::Quarantine : Phase::Retry;
    progress = now;
    waiting = false;
  }
  void selectPage(uint8_t p, uint32_t now) {
    if (page == p && online)
      return;
    invalidate();
    bool reconnect = !online;
    stats.retryMs = 0;
    if (measuringBoot) {
      stats.bootLinkValid = true;
      stats.startupLinkMs = now - startupAt;
      measuringBoot = false;
    }
    if (reconnect && recovering) {
      ++stats.reconnects;
      stats.lastDowntimeMs = now - lostAt;
      recovering = false;
    }
    online = true;
    page = p;
    ++epoch;
    prepared = false;
    for (auto *m = head; m; m = m->next)
      if (m->path.page == p || (reconnect && m->path.page == Global))
        m->restore();
  }
  void emit(const RxFrame &f) {
    Event e;
    e.kind = EventKind(f.header);
    e.epoch = epoch;
    const auto *p = f.payload;
    size_t n = msg::payloadSize(f.length);
    if (f.header == msg::evTouch::Header ||
        f.header == msg::evUserComp::Header) {
      if (f.header == msg::evUserComp::Header) {
        ++p;
        --n;
      }
      e.page = p[0];
      e.component = p[1];
      p += msg::evUserComp::RouteLength;
      n -= msg::evUserComp::RouteLength;
      if (e.page != page)
        return;
    } else if (f.header == msg::evUser::Header) {
      ++p;
      --n;
    }
    e.length = uint8_t(n);
    std::memcpy(e.bytes, p, n);
    if constexpr (enabledHold) {
      if (f.header == msg::evTouch::Header) {
        auto k = (!lost && !asleep && online)
                     ? g.input(e.component, *p, C::now())
                     : Action::None;
        stamp(e, k);
      }
    }
    enqueue(e);
  }
  // Private queue metadata follows the one-byte Touch payload. Extract and
  // erase before invoking user code. Timed Long uses the same queue format.
  struct PendingGesture {
    Action action{};
    uint8_t origin{};
    uint16_t token{};
  };
  static PendingGesture extract(Event &e) {
    PendingGesture pending{};
    std::memcpy(&pending, e.bytes + 1, sizeof pending);
    std::memset(e.bytes + 1, 0, sizeof pending);
    return pending;
  }
  void stamp(Event &e, Action k) {
    const PendingGesture pending{k, g.origin, g.token};
    static_assert(sizeof(e.bytes) >= 1 + sizeof pending);
    std::memcpy(e.bytes + 1, &pending, sizeof pending);
  }
  void notifyHold(Action k) {
    if (k == Action::None)
      return;
    Event e{};
    e.page = page;
    e.epoch = epoch;
    e.component = g.origin;
    e.length = 1;
    stamp(e, k);
    enqueue(e);
  }
  void dispatchGesture(Event &e, PendingGesture pending, GestureKind k) {
    {
      os::Lock lock(mutex);
      if (!running || lost || asleep || !online || epoch != e.epoch ||
          pending.token != g.token)
        return;
    }
    e.kind = EventKind::Gesture;
    e.component = pending.origin;
    e.bytes[0] = uint8_t(k);
    ui.onEvent(e);
  }
  void enqueue(const Event &e) {
    if (!events.push(e)) {
      invalidate();
      lost = true;
      ++stats.losses;
      note(Error::Overflow);
    }
  }
  void send(Phase next, const ext::Wire &w, uint32_t now) {
    phase = next;
    tx = w;
    offset = 0;
    progress = now;
    waiting = false;
    for (auto byte : Physical::FRAME_TERMINATORS)
      tx.bytes[tx.used++] = char(byte);
    drainMs = (11000u * tx.used + C::baud - 1) / C::baud + 1;
  }
  void beginSync(uint32_t now) {
    if (firstProbe) {
      stats.bootSyncValid = true;
      stats.startupSyncMs = now - startupAt;
      firstProbe = false;
    }
    ++stats.syncAttempts;
    // Poison an incomplete ASCII instruction before its terminator.
    send(Phase::Boundary, ext::Wire{}.add("~"), now);
  }
  void marker(uint32_t now) {
    ++attempt;
    ext::Wire w;
    w.add(nis::verb::printh);
    constexpr char hex[] = "0123456789ABCDEF";
    auto argument = [&](uint8_t byte) {
      const char b[] = {' ', hex[byte >> 4], hex[byte & 15]};
      w.add({b, sizeof b});
    };
    argument(MarkerHeader);
    for (unsigned i = 0; i < TokenBytes; ++i)
      argument(token[i] = hex[(attempt >> (4 * i)) & 15]);
    for (auto byte : Physical::FRAME_TERMINATORS)
      argument(byte);
    send(Phase::Marker, w, now);
  }
  static bool isSample(View v) {
    constexpr View verb{nis::verb::add, sizeof(nis::verb::add) - 1};
    return v.size() > verb.size() && v[verb.size()] == ' ' &&
           v.substr(0, verb.size()) == verb;
  }
  static ext::Wire ackMode(BkCmd mode) {
    // All defined modes are single digits. Keep 64-bit division out of minimal.
    static_assert(unsigned(BkCmd::Always) < 10);
    const char suffix[] = {'=', char('0' + unsigned(mode))};
    return ext::Wire{}.add(nis::var::bkcmd).add({suffix, sizeof suffix});
  }
  bool hasStartupSuffix(const RxFrame &f) const {
    constexpr auto n = msg::evSystem::StartupLength;
    if (f.length <= n)
      return false;
    // NUL cannot occur in a text reply. During backoff also allow one
    // unrecognized noise byte directly before the three startup zeros.
    // Never reinterpret fixed-size or length-prefixed binary frames.
    if (f.header != msg::getString::Header &&
        (phase != Phase::Retry || f.length != n + 1 ||
         f.header == msg::evUser::Header || f.header == msg::evUserComp::Header ||
         msg::frameLength(f.header) != msg::kVariableLength))
      return false;
    for (unsigned i = 0; i < n; ++i)
      if (f.payload[f.length - 2 - i] != msg::evSystem::StartupByte)
        return false;
    return true;
  }
  // Keep navigation active until sendme has completed. No scheduler pass
  // between the page instruction and the query, even with a one-slot FIFO.
  void finishWrite(Error result, uint32_t now, const RxFrame *f = nullptr) {
    if (active.kind == detail::RuntimeCommand::Kind::Navigate) {
      if (result == Error::Panel)
        note(result);
      active.expect = msg::evPage::Header;
      send(Phase::Operation, ext::Wire{}.add(nis::verb::sendme), now);
      return;
    }
    complete(active, result, f);
    phase = Phase::Idle;
  }
  void frame(const RxFrame &f, uint32_t now) {
    ++stats.rx;
    lastRx = now;
    auto h = f.header;
    if (msg::Status::isErrorHeader(h) && f.length == msg::Status::Length &&
        online)
      stats.panelCode = PanelStatus(h);
    const bool startup = msg::evSystem::startup(h, f.length) || hasStartupSuffix(f);
    if (startup || h == Ready) {
      asleep = false;
      if (startup) {
        ++stats.startups;
        startupPending = true;
      } else
        ++stats.readyFrames;
      // READY can be the only frame. Keep the first timestamp for a pair.
      if (startup || !measuringBoot) {
        startupAt = now;
        measuringBoot = firstProbe = true;
        stats.bootSource = startup ? BootSource::Preamble : BootSource::Ready;
        stats.bootSyncValid = stats.bootLinkValid = false;
        stats.startupSyncMs = stats.startupLinkMs = 0;
      }
      if (phase == Phase::Operation && active.expect == Ready) {
        complete(active, Error::Ok);
        phase = Phase::Idle;
      }
      if (phase != Phase::Retry)
        disconnect(Error::Disconnected, now, true);
      // Either startup frame bypasses backoff, including a preamble without 88.
      stats.retryMs = 0;
      progress = now;
      return;
    }
    if (h == uint8_t(msg::evSystem::Code::AutoWakeFromSleep) && asleep) {
      asleep = false;
      stats.retryMs = 0;
      return;
    }
    if (h == uint8_t(msg::evSystem::Code::AutoEnteredSleepMode) &&
        (online || phase == Phase::Retry)) {
      if (phase == Phase::Operation && active.wire.view() == nis::sleep) {
        complete(active, Error::Sent);
        phase = Phase::Idle;
      }
      if (online)
        disconnect(phase == Phase::Idle || phase == Phase::Ping
                       ? Error::Ok
                       : Error::Disconnected,
                   now, true);
      asleep = true;
      return;
    }
    if (phase == Phase::Retry)
      return;
    // Any unsolicited traffic during entry invalidates the quiet-page contract.
    if constexpr (!std::is_void_v<typename C::Service>) {
      if ((phase == Phase::ServiceMode || phase == Phase::ServiceCheck ||
           phase == Phase::ServicePage) &&
          h != msg::Status::Success &&
          !(h == msg::getNumeric::Header && phase != Phase::ServiceMode &&
            waiting)) {
        disconnect(Error::Unsafe, now);
        return;
      }
    }
    const auto kind = EventKind(h);
    if (online &&
        (kind == EventKind::Touch || kind == EventKind::User ||
         kind == EventKind::UserComponent || kind == EventKind::Coordinates ||
         kind == EventKind::SleepCoordinates)) {
      emit(f);
      return;
    }
    if (h == msg::evPage::Header && online) {
      selectPage(f.payload[0], now);
      if (phase == Phase::Operation && active.expect == msg::evPage::Header &&
          waiting) {
        complete(active, Error::Ok);
        phase = Phase::Idle;
      }
      if (phase == Phase::Ping && waiting) {
        ++stats.heartbeats;
        missed = 0;
        phase = Phase::Idle;
      }
      return;
    }
    if (h == msg::Status::Overflow) {
      disconnect(Error::Overflow, now);
      return;
    }
    if (msg::Status::isErrorHeader(h) && online && C::mode == Mode::OnFailure &&
        phase != Phase::Operation) {
      note(Error::Panel);
      return;
    }
    // An error for add can arrive before the trailing get dp has drained.
    // Keep the slot until its numeric reply or a full timeout/resync.
    if (phase == Phase::Operation && waveFence &&
        msg::Status::isErrorHeader(h)) {
      if (waveError != Error::Panel)
        waveError = panelFailure(h);
      return;
    }
    // In error-only mode a rejected page can report its status while
    // sendme is still draining. Keep waiting for the actual page number.
    if (phase == Phase::Operation && active.kind == detail::RuntimeCommand::Kind::Navigate &&
        active.expect && msg::Status::isErrorHeader(h)) {
      note(Error::Panel);
      return;
    }
    if (!waiting)
      return;
    if constexpr (!std::is_void_v<typename C::Service>) {
      if (phase == Phase::ServiceCheck && h == msg::getNumeric::Header) {
        uint32_t mode = 1;
        decode(f, mode);
        if (mode != unsigned(BkCmd::Off) || io.available()) {
          disconnect(Error::Unsafe, now);
          return;
        }
        send(Phase::ServicePage,
             ext::Wire{}.instruction(nis::verb::get).add(nis::var::dp), now);
        return;
      }
      if (phase == Phase::ServicePage && h == msg::getNumeric::Header) {
        uint32_t actual = Global;
        decode(f, actual);
        auto *service = static_cast<typename C::Service *>(active.reply);
        if (active.revision || actual != active.page || stale(active) || io.available() ||
            !service->begin()) {
          disconnect(Error::Unsafe, now);
          return;
        }
        phase = Phase::Binary;
        auto outcome = service->pump(now);
        if (outcome != Error::Busy)
          disconnect(outcome, now);
        return;
      }
    }
    if (phase == Phase::Marker && h == MarkerHeader &&
        f.length == 1 + sizeof token &&
        !std::memcmp(f.payload, token, sizeof token)) {
      send(Phase::ModeSet, ackMode(BkCmd(C::mode)), now);
    } else if (phase == Phase::Verify && h == msg::getNumeric::Header) {
      uint32_t v = 0;
      decode(f, v);
      if (v != unsigned(C::mode)) {
        disconnect(Error::Panel, now);
        return;
      }
      send(Phase::Page, ext::Wire{}.add(nis::verb::sendme), now);
    } else if (phase == Phase::Page && h == msg::evPage::Header) {
      selectPage(f.payload[0], now);
      missed = 0;
      phase = Phase::Idle;
    } else if (phase == Phase::Operation) {
      if (msg::Status::isErrorHeader(h)) {
        finishWrite(panelFailure(h), now);
      } else if (h == (active.expect ? active.expect : msg::Status::Success)) {
        if (now - sent > stats.maxResponseMs)
          stats.maxResponseMs = now - sent;
        if (waveFence && waveError != Error::Ok)
          finishWrite(waveError, now);
        else if (stale(active))
          finishWrite(Error::PageChanged, now);
        else
          finishWrite(Error::Ok, now, &f);
      }
    }
  }
  bool takeState() {
    if (!head)
      return false;
    if (!cursor)
      cursor = head;
    auto *start = cursor;
    do {
      auto *m = cursor;
      cursor = m->next ? m->next : head;
      if (m->dirty && !m->strictPending &&
          (m->path.page == Global || (prepared && m->path.page == page))) {
        active = {};
        active.wire = m->encode();
        active.page = m->path.page;
        active.epoch = epoch;
        active.revision = m->revision;
        active.mirror = m;
        m->dirty = false;
        consecutive = 0;
        return true;
      }
    } while (cursor != start);
    return false;
  }
  void schedule(uint32_t now) {
    if (C::heartbeatMs && now - lastRx >= C::heartbeatMs) {
      send(Phase::Ping, ext::Wire{}.add(nis::verb::sendme), now);
      return;
    }
    const bool stateSelected =
        (!fifo.count || consecutive >= C::burst) && takeState();
    if (!stateSelected) {
      if (!fifo.count)
        return;
      active = fifo.pop();
      if (stale(active)) {
        complete(active, Error::PageChanged);
        return;
      }
      if (consecutive < C::burst)
        ++consecutive;
    }
    if constexpr (!std::is_void_v<typename C::Service>) {
      if (active.kind == detail::RuntimeCommand::Kind::Service) {
        if (active.revision) {
          complete(active, Error::Unsafe);
          return;
        }
        send(Phase::ServiceMode, active.wire, now);
        return;
      }
    }
    waveFence = false;
    waveError = Error::Ok;
    // NX4827P043 can omit the success ACK for waveform samples even at
    // bkcmd=3. A following numeric reply also works on panels that send ACK.
    if (C::mode != Mode::OnFailure && !active.expect &&
        isSample(active.wire.view())) {
      active.wire.separator().instruction(nis::verb::get).add(nis::var::dp);
      if (!active.wire.valid) {
        complete(active, Error::Invalid);
        return;
      }
      active.expect = msg::getNumeric::Header;
      waveFence = true;
    }
    send(Phase::Operation, active.wire, now);
  }
  void advance(uint32_t now) {
    if constexpr (!std::is_void_v<typename C::Service>) {
      if (phase == Phase::Quarantine)
        return;
      if (phase == Phase::CancelBinary) {
        disconnect(Error::Unsafe, now);
        return;
      }
      if (phase == Phase::Binary) {
        auto outcome = static_cast<typename C::Service *>(active.reply)->pump(now);
        if (outcome != Error::Busy)
          disconnect(outcome, now);
        return;
      }
    }
    if (phase == Phase::Retry) {
      if (!io.isOpen())
        return;
      // Drain stale replies, but keep startup notifications even in backoff.
      for (unsigned i = 0; i < 256; ++i) {
        uint8_t b;
        const auto rx = wire::read(io, &b, 1);
        // serial20 drops bad UART samples before buffering. A latched
        // fault can accompany a valid byte already popped from the FIFO.
        // In backoff only, discard partial framing but keep that byte.
        if (rx.failed()) {
          wire::clear(io);
          parser.reset();
        }
        if (!rx.count)
          break;
        ++stats.rxBytes;
        if (parser.appendByte(b, C::extendedTouch))
          frame(parser.frame, now);
        if (parser.takeError() != RxFramer::Error::None)
          parser.reset();
      }
      if (!asleep && timing::Timeout{progress, stats.retryMs}.timedOut(now)) {
        wire::clear(io);
        beginSync(now);
      }
      return;
    }
    if (!io.isOpen() || wire::status(io) != wire::Status::OK) {
      disconnect(Error::Disconnected, now);
      return;
    }
    if (phase != Phase::Idle && !waiting && offset == tx.used) {
      if (drained ? drained(io) : timing::Timeout{progress, drainMs}.timedOut(now)) {
        waiting = true;
        sent = now;
        switch (phase) {
        case Phase::Wake:
          beginSync(now);
          break;
        case Phase::Boundary:
          send(Phase::Quiet, ackMode(BkCmd::OnFailure), now);
          break;
        case Phase::Quiet:
          marker(now);
          break;
        case Phase::ServiceMode:
          send(Phase::ServiceCheck,
               ext::Wire{}.instruction(nis::verb::get).add(nis::var::bkcmd), now);
          break;
        case Phase::ModeSet:
          send(Phase::Verify,
               ext::Wire{}.instruction(nis::verb::get).add(nis::var::bkcmd), now);
          break;
        case Phase::Operation:
          if (active.wire.view() == nis::sleep) {
            complete(active, Error::Sent);
            phase = Phase::Idle;
            disconnect(Error::Ok, now, true);
            asleep = true;
            return;
          }
          if (!active.expect && C::mode == Mode::OnFailure) {
            finishWrite(stale(active) ? Error::PageChanged : Error::Sent, now);
          }
          break;
        default:
          break;
        }
      } else if (timing::Timeout{progress, drainTimeoutMs()}.timedOut(now)) {
        disconnect(Error::Timeout, now);
        return;
      } else
        return;
    }
    for (unsigned i = 0; i < 256; i++) {
      uint8_t b;
      const auto rx = wire::read(io, &b, 1);
      if (rx.failed()) {
        disconnect(Error::Disconnected, now);
        return;
      }
      if (!rx.count)
        break;
      ++stats.rxBytes;
      if (parser.appendByte(b, C::extendedTouch))
        frame(parser.frame, now);
      if (phase == Phase::Retry || phase == Phase::Binary ||
          phase == Phase::Quarantine)
        return;
      if (parser.takeError() != RxFramer::Error::None) {
        disconnect(Error::Invalid, now);
        return;
      }
    }
    if (phase == Phase::Idle)
      schedule(now);
    if (phase == Phase::Idle)
      return;
    if (waiting) {
      const bool restarting =
          phase == Phase::Operation && active.expect == Ready;
      const auto responseMs = restarting ? C::bootTimeoutMs : C::timeoutMs;
      if (timing::Timeout{sent, responseMs}.timedOut(now)) {
        if (phase == Phase::Ping && ++missed < C::misses) {
          lastRx = now;
          phase = Phase::Idle;
          note(Error::Timeout);
        } else
          disconnect(Error::Timeout, now);
      }
      return;
    }
    if (phase == Phase::Operation && !offset && stale(active)) {
      complete(active, Error::PageChanged);
      phase = Phase::Idle;
      return;
    }
    if (offset < tx.used) {
      const auto result = wire::write(
          io, reinterpret_cast<const uint8_t *>(tx.bytes) + offset, tx.used - offset);
      const auto n = result.count;
      if (result.failed()) {
        stats.txBytes += uint32_t(n);
        disconnect(Error::Disconnected, now);
        return;
      }
      if (n) {
        stats.txBytes += uint32_t(n);
        offset += n;
        progress = now;
      } else if (timing::Timeout{progress, C::stallMs}.timedOut(now))
        disconnect(Error::Timeout, now);
    }
  }

  void runProtocol() {
    for (;;) {
      {
        os::Lock l(mutex);
        if (!running) {
          disconnect(Error::Stopped, C::now());
          protocolDone = true;
          break;
        }
        advance(C::now());
        if constexpr (enabledHold) {
          if (asleep || !online || lost) {
            if (g.active)
              invalidate();
          } else if (g.active && !g.fired && !parser.pending() &&
                     !io.available())
            notifyHold(g.poll(C::now()));
        }
      }
      os::pause();
    }
    protocol.finish();
  }
  void runUi() {
    uint32_t seen = 0, session = 0, last = 0;
    bool wasAsleep = false;
    uint8_t current = Global;
    for (;;) {
      uint8_t p;
      uint32_t version, gen;
      Event e;
      bool cancel, stop, startup, sleepingNow;
      {
        os::Lock l(mutex);
        sleepingNow = asleep;
        stop = !running;
        startup = startupPending;
        startupPending = false;
        p = stop ? Global : page;
        version = epoch;
        gen = generation;
        callbackEpoch = version;
        cancel = lost;
        lost = false;
        if (cancel) {
          auto n = events.count;
          while (n--) {
            auto item = events.pop();
            if (item.work)
              events.push(item);
          }
        }
        if (!stop && events.count && version == seen && !cancel)
          e = events.pop();
      }
      if (!stop && wasAsleep != sleepingNow) {
        wasAsleep = sleepingNow;
        ui.onSleepChanged(sleepingNow);
      }
      if (startup && !stop)
        ui.onStartup();
      if (cancel) {
        ui.onCancel();
        if (current != Global)
          ui.onRefresh(current);
      }
      if (stop || gen != session || version != seen) {
        if (current != Global) {
          ui.onCancel();
          ui.onLeave(current);
        }
        if (gen != session || stop) {
          ui.onDisconnect();
          session = gen;
        }
        if (stop)
          break;
        if (p != Global) {
          if (current == Global || gen != uiGeneration)
            ui.onReconnect(p);
          uiGeneration = gen;
          {
            os::Lock l(mutex);
            if (version != epoch) {
              current = Global;
              continue;
            }
          }
          ui.onEnter(p);
          {
            os::Lock l(mutex);
            if (version != epoch) {
              current = p;
              seen = version;
              continue;
            }
          }
          ui.onRefresh(p);
          last = C::now();
          os::Lock l(mutex);
          if (epoch == version)
            prepared = true;
        }
        current = p;
        seen = version;
      } else {
        if (e.work) {
          if (e.page == Global || (e.page == p && e.epoch == version))
            e.work(e.context);
          else
            reject(Error::PageChanged);
        } else if (e.epoch == version && p != Global) {
          if constexpr (enabledHold) {
            if (e.page == p && e.length == 1 &&
                (e.kind == EventKind::Touch || e.kind == EventKind::None)) {
              auto pending = extract(e);
              if (e.kind == EventKind::Touch)
                ui.onEvent(e);
              switch (pending.action) {
              case Action::Pair:
                dispatchGesture(e, pending, GestureKind::LongPress);
                [[fallthrough]];
              case Action::End:
                dispatchGesture(e, pending, GestureKind::LongRelease);
                break;
              case Action::Short:
                dispatchGesture(e, pending, GestureKind::ShortPress);
                break;
              case Action::Long:
                dispatchGesture(e, pending, GestureKind::LongPress);
                break;
              case Action::Cancel:
                dispatchGesture(e, pending, GestureKind::Cancel);
                break;
              case Action::None:
                break;
              }
            } else if (e.kind != EventKind::None)
              ui.onEvent(e);
          } else if (e.kind != EventKind::None)
            ui.onEvent(e);
        }
        if (p != Global && C::refreshMs && C::now() - last >= C::refreshMs) {
          last = C::now();
          ui.onRefresh(p);
        }
      }
      os::pause();
    }
    {
      os::Lock l(mutex);
      uiDone = true;
    }
    display.finish();
  }
  uint32_t uiGeneration = 0;

public:
  Application(wire::Port &stream, Ui &sink,
              bool (*idle)(wire::Port &)
              )
      : io(stream), ui(sink), drained(idle) {
    static_assert(!C::ramLimit || sizeof(Application) <= C::ramLimit,
                  "Nextion RAM budget");
  }
  Application(wire::Port &port, Ui &sink) : Application(port, sink, wire::idle) {}
  friend class Transfer;
  ~Application() { stop(); }
  // Invalidate pending classifications before changing the logical target.
  // No synthetic Cancel is posted. Physical events remain observable.
  void cancelGesture()
    requires(enabledHold)
  {
    os::Lock lock(mutex);
    invalidate();
  }
  bool start() {
    os::Lock l(mutex);
    if (running || !uiDone || !protocolDone)
      return false;
    // Keep mirror registrations, generation, token sequence, statistics and
    // binary quarantine. Discard transient notifications from the old run.
    invalidate();
    asleep = recovering = startupPending = lost = false;
    consecutive = missed = 0;
    cursor = nullptr;
    running = true;
    progress = startedAt = C::now();
    stats.retryMs = 0;
    measuringBoot = firstProbe = false;
    protocolDone = !protocol.start(
        [](void *p) { static_cast<Application *>(p)->runProtocol(); }, this,
        "nexIO", 3);
    uiDone =
        !display.start([](void *p) { static_cast<Application *>(p)->runUi(); },
                       this, "nexUI", 2);
    running = !protocolDone && !uiDone;
    return running;
  }
  // Control task only. Keep all registered objects alive until both tasks exit.
  Error stop() {
    // Protocol callbacks may already hold mutex.
    if (protocol.current())
      return Error::Unsafe;
    if (display.current()) {
      reject(Error::Unsafe);
      return Error::Unsafe;
    }
    {
      os::Lock l(mutex);
      running = false;
    }
    for (;;) {
      {
        os::Lock l(mutex);
        if (protocolDone && uiDone) {
          events.count = 0;
          break;
        }
      }
      os::pause();
    }
    protocol.join();
    display.join();
    return Error::Ok;
  }
  // Construct last, after UI fields and workers. All producers must
  // finish before this guard is destroyed on the control task.
  class StopGuard {
    Application &app;

  public:
    explicit StopGuard(Application &owner) : app(owner) {}
    StopGuard(const StopGuard &) = delete;
    ~StopGuard() { app.stop(); }
  };
  static constexpr int firstPwmPin = C::firstPwmPin;
  bool sleeping() {
    os::Lock l(mutex);
    return running && asleep;
  }
  Error sleep() { return command(nis::sleep); }
  Error wake() {
    os::Lock l(mutex);
    if (!running || !io.isOpen())
      return Error::Disconnected;
    if (phase != Phase::Retry)
      return Error::Busy;
    asleep = false;
    wire::clear(io);
    send(Phase::Wake, ext::Wire{}.add(nis::wake), C::now());
    return Error::Ok;
  }
  bool ready() {
    os::Lock l(mutex);
    return running && online;
  }
  bool pagePrepared(PageId id) {
    os::Lock l(mutex);
    return running && online && page == id && prepared;
  }
  uint8_t currentPage() {
    os::Lock l(mutex);
    return page;
  }
  // Snapshot for optional UI drawing. Does not reserve FIFO entries.
  size_t fifoAvailable() {
    os::Lock l(mutex);
    return C::fifo - fifo.count;
  }
  struct ProtocolSnapshot {
    Statistics stats;
    LinkFailure failure;
    uint8_t page, phase;
    bool running, online, prepared;
  };
  ProtocolSnapshot protocolSnapshot() {
    os::Lock l(mutex);
    refreshStatistics();
    return {stats, lastFailure, page, uint8_t(phase), running, online, prepared};
  }
  Statistics statistics() {
    os::Lock l(mutex);
    refreshStatistics();
    return stats;
  }
  void resetStatistics() {
    os::Lock l(mutex);
    const auto delay = stats.retryMs;
    stats = {};
    measuringBoot = firstProbe = false;
    lastFailure = {};
    stats.retryMs = stats.peakRetryMs = delay;
    fifo.peak = fifo.count;
    events.peak = events.count;
  }
  unsigned protocolSpare() { return protocol.spare(); }
  unsigned uiSpare() { return display.spare(); }
private:
  void reject(Error e) override {
    os::Lock l(mutex);
    note(e);
  }
  Error submit(detail::RuntimeCommand &c, const void *value = nullptr) override {
    os::Lock l(mutex);
    bool blocked = false;
    uint32_t since = 0;
    auto finishWait = [&] {
      if (!blocked)
        return;
      const auto elapsed = C::now() - since;
      if (elapsed > stats.maxFifoWaitMs)
        stats.maxFifoWaitMs = elapsed;
    };
    auto fail = [&](Error e) {
      finishWait();
      note(e);
      return e;
    };
    if (!c.wire.valid || !c.wire.used ||
        c.wire.view().find(char(Physical::TERM_BYTE)) != View::npos)
      return fail(Error::Invalid);
    if (!running || !online)
      return fail(Error::Disconnected);
    if (protocol.current())
      return fail(Error::Unsafe);
    auto session = generation;
    if (c.kind != detail::RuntimeCommand::Kind::Service)
      c.epoch = epoch;
    for (;;) {
      if (!running || !online || session != generation)
        return fail(Error::Disconnected);
      if (phase == Phase::ServiceMode || phase == Phase::ServiceCheck ||
          phase == Phase::ServicePage || phase == Phase::Binary ||
          phase == Phase::CancelBinary)
        return fail(Error::Busy);
      if (stale(c) || !currentRoute(c.page))
        return fail(Error::PageChanged);
      if constexpr (C::fifoWaitMs != 0) {
        if (blocked && timing::Timeout{since, C::fifoWaitMs}.timedOut(C::now()))
          return fail(Error::Busy);
      }
      if (fifo.count < C::fifo)
        break;
      if (!blocked) {
        blocked = true;
        ++stats.fifoWaits;
        since = C::now();
      }
      mutex.unlock();
      os::pause();
      mutex.lock();
    }
    finishWait();
    if (c.mirror) {
      auto &m = *c.mirror;
      if (value) {
        c.strict = true;
        ++m.strictPending;
        m.store(value);
        m.state = State::Pending;
        m.dirty = false;
      }
      c.revision = m.revision;
    }
    fifo.push(c);
    return Error::Ok;
  }
public:
  template <class S = typename C::Service>
  Error serviceOnPage(S &transfer, typename S::Request request,
                      PageId quietPage) {
    static_assert(std::is_same_v<S, typename C::Service>);
    detail::RuntimeCommand c;
    {
      os::Lock lock(mutex);
      if (quietPage == Global || !online || page != quietPage ||
          !currentRoute(page)) {
        note(Error::Unsafe);
        return Error::Unsafe;
      }
      c.page = page;
      c.epoch = epoch;
      c.kind = detail::RuntimeCommand::Kind::Service; // Service pins the page epoch before setup.
    }
    auto setup = transfer.setup(io, request);
    if (setup != Error::Ok) {
      reject(setup);
      return setup;
    }
    detail::Reply &response = transfer;
    response = {};
    c.reply = &response;
    c.wire = ackMode(BkCmd::Off);
    auto e = submit(c);
    if (e != Error::Ok) {
      transfer.release();
      return e;
    }
    for (;;) {
      {
        os::Lock l(mutex);
        if (response.error != Error::Busy) {
          auto result = response.error;
          transfer.release();
          return result;
        }
      }
      os::pause();
    }
  }
  void cancelTransfer() {
    os::Lock l(mutex);
    // Service commands have no mirror. Their revision is the cancellation flag.
    // The protocol task owns completion and must retain the caller's buffers
    // until the handshake has drained or the binary transfer has been aborted.
    for (size_t i = 0; i < fifo.count; ++i) {
      auto &c = fifo.slots[(fifo.head + i) % C::fifo];
      if (c.kind == detail::RuntimeCommand::Kind::Service) c.revision = 1;
    }
    if (phase == Phase::ServiceMode || phase == Phase::ServiceCheck ||
        phase == Phase::ServicePage)
      active.revision = 1;
    if (phase == Phase::Binary)
      phase = Phase::CancelBinary;
  }
  void panelResetConfirmed() {
    os::Lock l(mutex);
    if (phase == Phase::Quarantine) {
      phase = Phase::Retry;
      stats.retryMs = 0;
      progress = C::now();
    }
  }
  // A single ordinary instruction. Mode changes and binary operations require
  // controlled transitions. This is not an input sanitizer for untrusted NIS.
  Error command(View v, PageId p = Global) {
    auto first = v.find_first_not_of(" \t");
    if (first == View::npos) {
      reject(Error::Invalid);
      return Error::Invalid;
    }
    v.remove_prefix(first);
    if (v == nis::wake)
      return wake();
    auto verb = v.substr(0, v.find_first_of(" =\t"));
    if ((verb == nis::var::sleep && v != nis::sleep) || verb == nis::var::addr)
      return Error::Unsafe;
    for (View reserved :
         {nis::verb::wept, nis::verb::rept, nis::verb::rdfile,
          nis::verb::twfile, nis::verb::addt, nis::verb::whmi_wri,
          nis::var::bkcmd, nis::var::recmod, nis::var::baud, nis::var::bauds,
          nis::verb::get, nis::verb::printh}) {
      if (verb == reserved) {
        reject(Error::Unsafe);
        return Error::Unsafe;
      }
    }
    detail::RuntimeCommand c;
    c.page = p;
    c.wire.add(v);
    if (v == nis::verb::sendme)
      c.expect = msg::evPage::Header;
    if (v == nis::verb::rest)
      c.expect =
          Ready; // The startup sequence replaces an ordinary command ACK.
    return submit(c);
  }
  Error navigate(PageId p) {
    if (p == Global) {
      reject(Error::Invalid);
      return Error::Invalid;
    }
    detail::RuntimeCommand c;
    c.kind = detail::RuntimeCommand::Kind::Navigate;
    c.wire.instruction(nis::verb::page).number(p);
    return submit(c);
  }
  bool post(void (*fn)(void *), void *arg = nullptr) {
    return postForPage(Global, fn, arg);
  }
  bool postForPage(PageId p, void (*fn)(void *), void *arg = nullptr) {
    os::Lock l(mutex);
    if (!fn) {
      note(Error::Invalid);
      return false;
    }
    if (!running) {
      stats.last = Error::Stopped;
      stats.lastErrorMs = C::now() - startedAt;
      return false;
    }
    if (p != Global && (!online || p != page || !currentRoute(p))) {
      note(Error::PageChanged);
      return false;
    }
    Event e;
    e.page = p;
    e.epoch = epoch;
    e.work = fn;
    e.context = arg;
    if (!events.push(e)) {
      note(Error::Overflow);
      return false;
    }
    return true;
  }
  // get/readAll block UI events, callbacks and refresh. FIFO wait adds to the
  // response timeout. Use an application worker. Never wait from Protocol Task.
  template <class T> Result<T> get(Descriptor<T> &&a) { return get(a); }
  template <class A> Result<typename A::Type> get(A &a) {
    static_assert(C::reads, "public reads disabled");
    if (protocol.current())
      return {{}, Error::Unsafe};
    using T = typename A::Type;
    Result<T> result;
    detail::Reply r;
    detail::RuntimeCommand c;
    if constexpr (std::is_base_of_v<detail::Mirror, A>) {
      if (&a.port != this)
        return result;
      c.mirror = &a;
    } else if constexpr (std::is_same_v<A, TextData<0>>) {
      if (!a.belongsTo(*this))
        return result;
    }
    c.page = a.path.page;
    c.expect = (std::is_integral_v<T> || std::is_enum_v<T>)
                   ? msg::getNumeric::Header
                   : msg::getString::Header;
    c.reply = &r;
    c.wire.instruction(nis::verb::get).path(a.path);
    result.error = submit(c);
    if (result.error != Error::Ok)
      return result;
    for (;;) {
      {
        os::Lock l(mutex);
        if (r.error != Error::Busy)
          break;
      }
      os::pause();
    }
    result.error = r.error;
    if (result && !decode(r.frame, result.value))
      result.error = Error::Invalid;
    return result;
  }
  template <class A, class... Rest>
  Error readAll(A &a, typename A::Type &out, Rest &...rest) {
    auto r = get(a);
    if (!r)
      return r.error;
    if constexpr (sizeof...(rest)) {
      auto e = readAll(rest...);
      if (e != Error::Ok)
        return e;
    }
    out = r.value;
    return Error::Ok;
  }
};
} // namespace nex
