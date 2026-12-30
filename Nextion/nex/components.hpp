#pragma once
#include "application.hpp"
#include "hmi.hpp"
namespace nex {
struct Point {
  int16_t x, y;
  // Two little-endian, signed 16-bit values sent by "prints ...,2".
  static constexpr Point fromDrag(const uint8_t *bytes) {
    auto axis = [](const uint8_t *p) {
      const int32_t word = p[0] | (int32_t(p[1]) << 8);
      return int16_t(word >= 0x8000 ? word - 0x10000 : word);
    };
    return {axis(bytes), axis(bytes + 2)};
  }
};
struct Color {
  uint16_t value;
};
struct Image {
  uint16_t value;
};
struct Crop {
  uint16_t value;
};
enum class Align : uint8_t { Start = 0, Center = 1, End = 2 };
struct Component {
  ext::Port &port;
  const char *name;
  uint8_t page, id;
  Component(ext::Port &p, const char *n, PageId pg, ComponentId i = 0)
      : port(p), name(n), page(pg), id(i) {}
  constexpr ext::Path key(Attribute a) const { return {name, a, page}; }
  bool matches(const Event &e) const { return e.matches(page, id); }
  bool pressed(const Event &e) const {
    return matches(e) && e.isTouch(TouchState::Press);
  }
  bool shortPressed(const Event &e) const {
    return matches(e) && e.isShortPress();
  }
  bool longReleased(const Event &e) const {
    return matches(e) && e.isLongRelease();
  }
  bool cancelled(const Event &e) const { return matches(e) && e.isCancelled(); }
  bool longPressed(const Event &e) const {
    return matches(e) && e.isLongPress();
  }
  bool released(const Event &e) const {
    return matches(e) && e.isTouch(TouchState::Release);
  }
  ext::Path key(const char *s) const { return {name, s, page}; }

protected:
  Error send(ext::Wire w) {
    detail::RuntimeCommand c;
    c.wire = w;
    c.page = page;
    return port.submit(c);
  }
  Error set(Attribute a, int32_t n) {
    // Resolve constant keys before calling the shared wire encoder.
    return attr::isValid(a) ? set(attr::literal(a).data, n) : Error::Invalid;
  }
  template <class E> Error setEnum(Attribute a, E value) {
    return inDomain<E>(uint32_t(value)) ? set(a, int(value)) : Error::Invalid;
  }
  Error set(const char *s, int32_t n) {
    return send(ext::Wire{}.path(key(s)).add("=").number(n));
  }
};
struct TouchArea : Component {
  using Component::Component;
  Error setTouchEnabled(bool on) {
    return send(
        ext::Wire{}.instruction(nis::verb::tsw).add(name).add(",").number(on));
  }
  Descriptor<int16_t> x() const { return {key(Attribute::X)}; }
  Descriptor<int16_t> y() const { return {key(Attribute::Y)}; }
  Descriptor<uint16_t> width() const { return {key(Attribute::Width)}; }
  Descriptor<uint16_t> height() const { return {key(Attribute::Height)}; }
  Error setPosition(Point p) {
    if (auto err = set(Attribute::X, p.x); err != Error::Ok)
      return err;
    return set(Attribute::Y, p.y);
  }
};
struct Drawable : TouchArea {
  Drawable(ext::Port &p, const char *name, PageId page, ComponentId id = 0)
      : TouchArea(p, name, page, id) {}
  Error setVisible(bool on) {
    return send(
        ext::Wire{}.instruction(nis::verb::vis).add(name).add(",").number(on));
  }
};
template <class S> struct Styled : Drawable {
  static_assert(std::is_same_v<S, Color> || std::is_same_v<S, Image> ||
                std::is_same_v<S, Crop>);
  using Drawable::Drawable;
  Error setBackground(S s) {
    return set(std::is_same_v<S, Color>  ? Attribute::Background
               : std::is_same_v<S, Crop> ? Attribute::CropPicture
                                         : Attribute::Picture,
               s.value);
  }
};
template <class S> struct Printable : Styled<S> {
  using Styled<S>::Styled;
  Error setForeground(Color c) {
    return this->set(Attribute::Foreground, c.value);
  }
  Error setFont(uint8_t n) { return this->set(Attribute::Font, n); }
  Error setHorizontalAlignment(HAlign a) {
    return this->setEnum(Attribute::Horizontal, a);
  }
  Error setVerticalAlignment(VAlign a) {
    return this->setEnum(Attribute::Vertical, a);
  }
  Descriptor<HAlign> horizontalAlignment() const {
    return {this->key(Attribute::Horizontal)};
  }
  Descriptor<VAlign> verticalAlignment() const {
    return {this->key(Attribute::Vertical)};
  }
  Error setHorizontalAlignment(Align a) {
    return setHorizontalAlignment(HAlign(a));
  }
  Error setVerticalAlignment(Align a) {
    return setVerticalAlignment(VAlign(a));
  }
};
template <class S> struct Multiline : Printable<S> {
  using Printable<S>::Printable;
  Error setWrap(bool on) { return this->set(Attribute::Wrap, on); }
  Error setSpacing(uint8_t x, uint8_t y) {
    if (auto err = this->set(Attribute::Spax, x); err != Error::Ok)
      return err;
    return this->set(Attribute::Spay, y);
  }
};
template <size_t N = 32, class S = Color> struct Text : Multiline<S> {
  using Multiline<S>::Multiline;
  Text(ext::Port &p, hmi_detail::HmiBinding<HmiKind::Text, N> w)
      : Text(p, w.name, w.page, w.id) {}
  TextData<N> text{this->port, this->key(Attribute::Text)};
  Error setPasswordMode(bool enabled) {
    return this->set(Attribute::Password, enabled);
  }
};
template <size_t N = 32, class S = Color> struct Button : Text<N, S> {
  Button(ext::Port &p, const char *name, PageId page, ComponentId id = 0)
      : Text<N, S>(p, name, page, id) {}
  Button(ext::Port &p, hmi_detail::HmiBinding<HmiKind::Button, N> w)
      : Button(p, w.name, w.page, w.id) {}
  Error setPressedTextColor(Color c) {
    return this->set(Attribute::PressedForeground, c.value);
  }
};
template <size_t N = 32, class S = Color>
struct DualStateButton : Button<N, S> {
  DualStateButton(ext::Port &p, const char *name, PageId page, ComponentId id = 0)
      : Button<N, S>(p, name, page, id) {}
  DualStateButton(ext::Port &p, hmi_detail::HmiBinding<HmiKind::DualStateButton, N> w)
      : DualStateButton(p, w.name, w.page, w.id) {}
  Number<bool> checked{this->port, this->key(Attribute::Value)};
};
template <class S = Color, int Max = 100, Policy P = Policy::Clamp>
struct Slider : Styled<S> {
  using Styled<S>::Styled;
  Slider(ext::Port &p, hmi_detail::HmiBinding<HmiKind::Slider, 0, Max> w)
      : Slider(p, w.name, w.page, w.id) {}
  Number<uint16_t, 0, Max, P> value{this->port, this->key(Attribute::Value)};
};
template <class S = Color> struct ListSelect : Printable<S> {
  using Printable<S>::Printable;
  Number<uint16_t> value{this->port, this->key(Attribute::Value)};
  Error setItems(View v) {
    return this->send(
        ext::Wire{}.path(this->key(Attribute::Path)).add("=").quoted(v));
  }
};
template <class S = Color> struct ComboBox : ListSelect<S> {
  using ListSelect<S>::ListSelect;
  ComboBox(ext::Port &p, hmi_detail::HmiBinding<HmiKind::ComboBox> w)
      : ComboBox(p, w.name, w.page, w.id) {}
  Error setDirection(ComboExpandDirection d) {
    return this->setEnum(Attribute::Direction, d);
  }
  Error setMarker(ComboMarker m) { return this->setEnum(Attribute::Mode, m); }
  Descriptor<ComboExpandDirection> direction() const {
    return {this->key(Attribute::Direction)};
  }
  Descriptor<ComboMarker> marker() const {
    return {this->key(Attribute::Mode)};
  }
  Number<bool> opened{this->port, this->key(Attribute::Down)};
};
template <class S = Color> struct TextSelect : ListSelect<S> {
  using ListSelect<S>::ListSelect;
  TextSelect(ext::Port &p, hmi_detail::HmiBinding<HmiKind::TextSelect> w)
      : TextSelect(p, w.name, w.page, w.id) {}
  Error setSelectedTextColor(Color c) {
    return this->set(Attribute::Pco2, c.value);
  }
  Error setLineColor(Color c) { return this->set(Attribute::Pco1, c.value); }
};
struct Selection : Drawable {
  using Drawable::Drawable;
  Number<bool> checked{port, key(Attribute::Value)};
};
struct Checkbox : Selection {
  using Selection::Selection;
  Checkbox(ext::Port &p, hmi_detail::HmiBinding<HmiKind::Checkbox> w)
      : Selection(p, w.name, w.page, w.id) {}
};
struct Radio : Selection {
  using Selection::Selection;
  Radio(ext::Port &p, hmi_detail::HmiBinding<HmiKind::Radio> w)
      : Selection(p, w.name, w.page, w.id) {}
};
struct ToggleSwitch : Selection {
  using Selection::Selection;
  ToggleSwitch(ext::Port &p, hmi_detail::HmiBinding<HmiKind::ToggleSwitch> w)
      : Selection(p, w.name, w.page, w.id) {}
};
struct Hotspot : TouchArea {
  using TouchArea::TouchArea;
  Hotspot(ext::Port &p, hmi_detail::HmiBinding<HmiKind::Hotspot> w)
      : TouchArea(p, w.name, w.page, w.id) {}
};
struct TouchCap : Component {
  using Component::Component;
  TouchCap(ext::Port &p, hmi_detail::HmiBinding<HmiKind::TouchCap> w)
      : Component(p, w.name, w.page, w.id) {}
  Descriptor<int32_t> value() const { return {key(Attribute::Value)}; }
};
struct NumericVar : Component {
  using Component::Component;
  NumericVar(ext::Port &p, hmi_detail::HmiBinding<HmiKind::NumericVar> w)
      : NumericVar(p, w.name, w.page, w.id) {}
  Number<> value{port, key(Attribute::Value)};
};
template <size_t N> struct StringVar : Component {
  using Component::Component;
  StringVar(ext::Port &p, hmi_detail::HmiBinding<HmiKind::StringVar, N> w)
      : StringVar(p, w.name, w.page, w.id) {}
  TextData<N> text{port, key(Attribute::Text)};
};
template <class S = Color> struct Numeric : Printable<S> {
  using Printable<S>::Printable;
  Numeric(ext::Port &p, hmi_detail::HmiBinding<HmiKind::Numeric> w)
      : Numeric(p, w.name, w.page, w.id) {}
  Number<> value{this->port, this->key(Attribute::Value)};
  Error setFormat(NumFormat format) {
    return this->setEnum(Attribute::Format, format);
  }
  Descriptor<NumFormat> format() const {
    return {this->key(Attribute::Format)};
  }
  Error setDigits(uint8_t n) { return this->set(Attribute::Lenth, n); }
};
template <class S = Color> struct XFloat : Numeric<S> {
  XFloat(ext::Port &p, const char *name, PageId page, ComponentId id = 0)
      : Numeric<S>(p, name, page, id) {}
  XFloat(ext::Port &p, hmi_detail::HmiBinding<HmiKind::XFloat> w)
      : XFloat(p, w.name, w.page, w.id) {}
  Error setPrecision(uint8_t before, uint8_t after) {
    if (auto err = this->set(Attribute::Vvs0, before); err != Error::Ok)
      return err;
    return this->set(Attribute::Vvs1, after);
  }
};
struct ProgressBar : Drawable {
  using Drawable::Drawable;
  ProgressBar(ext::Port &p, hmi_detail::HmiBinding<HmiKind::ProgressBar> w)
      : ProgressBar(p, w.name, w.page, w.id) {}
  Number<uint8_t, 0, 100, Policy::Clamp> value{port, key(Attribute::Value)};
};
template <class S = Color> struct Gauge : Styled<S> {
  using Styled<S>::Styled;
  Gauge(ext::Port &p, hmi_detail::HmiBinding<HmiKind::Gauge> w)
      : Gauge(p, w.name, w.page, w.id) {}
  Number<uint16_t, 0, 360, Policy::Clamp> value{this->port,
                                                this->key(Attribute::Value)};
};
struct Timer : Component {
  using Component::Component;
  Timer(ext::Port &p, hmi_detail::HmiBinding<HmiKind::Timer> w)
      : Timer(p, w.name, w.page, w.id) {}
  static constexpr unsigned MinPeriodMs = 50, MaxPeriodMs = 65535;
  Error setPeriodMs(unsigned n) {
    if (n < MinPeriodMs || n > MaxPeriodMs) {
      port.reject(Error::Invalid);
      return Error::Invalid;
    }
    return set(Attribute::Time, n);
  }
  Error setEnabled(bool on) { return set(Attribute::Enabled, on); }
};
struct Picture : Drawable {
  using Drawable::Drawable;
  Picture(ext::Port &p, hmi_detail::HmiBinding<HmiKind::Picture> w)
      : Picture(p, w.name, w.page, w.id) {}
  Error setImage(Image i) { return set(Attribute::Picture, i.value); }
};
struct CropPicture : Drawable {
  using Drawable::Drawable;
  CropPicture(ext::Port &p, hmi_detail::HmiBinding<HmiKind::CropPicture> w)
      : CropPicture(p, w.name, w.page, w.id) {}
  Error setImage(Crop i) { return set(Attribute::CropPicture, i.value); }
};
template <size_t N> struct QRCode : Styled<Color> {
  using Styled<Color>::Styled;
  QRCode(ext::Port &p, hmi_detail::HmiBinding<HmiKind::QRCode, N> w)
      : QRCode(p, w.name, w.page, w.id) {}
  TextData<N> text{port, key(Attribute::Text)};
  Error setForeground(Color c) { return set(Attribute::Foreground, c.value); }
  Error setSpacing(uint8_t n) { return set(Attribute::Dis, n); }
};
template <size_t N, class S = Color> struct SlidingText : Text<N, S> {
  SlidingText(ext::Port &p, const char *name, PageId page, ComponentId id = 0)
      : Text<N, S>(p, name, page, id) {}
  SlidingText(ext::Port &p, hmi_detail::HmiBinding<HmiKind::SlidingText, N> w)
      : SlidingText(p, w.name, w.page, w.id) {}
  Error setShowProgressBar(ShowProgressBar mode) {
    return this->setEnum(Attribute::Left, mode);
  }
  Descriptor<ShowProgressBar> progressMode() const {
    return {this->key(Attribute::Left)};
  }
  // The panel can return a negative val_y even when maxval_y is zero.
  Number<int32_t> offset{this->port, this->key(Attribute::ValY)};
  Descriptor<uint16_t> maximum() { return {this->key(Attribute::MaxvalY)}; }
};
template <size_t N, class S = Color> struct ScrollText : Text<N, S> {
  ScrollText(ext::Port &p, const char *name, PageId page, ComponentId id = 0)
      : Text<N, S>(p, name, page, id) {}
  ScrollText(ext::Port &p, hmi_detail::HmiBinding<HmiKind::ScrollText, N> w)
      : ScrollText(p, w.name, w.page, w.id) {}
  Error setScrollDirection(ScrollDirection d) {
    return this->setEnum(Attribute::Direction, d);
  }
  Descriptor<ScrollDirection> direction() const {
    return {this->key(Attribute::Direction)};
  }
  Error scroll(ScrollDirection d, uint8_t step, uint16_t period) {
    if (auto err = setScrollDirection(d); err != Error::Ok)
      return err;
    if (auto err = this->set(Attribute::Dis, step); err != Error::Ok)
      return err;
    return this->set(Attribute::Time, period);
  }
  Error setEnabled(bool on) { return this->set(Attribute::Enabled, on); }
};
struct Waveform : Drawable {
  using Drawable::Drawable;
  Waveform(ext::Port &p, hmi_detail::HmiBinding<HmiKind::Waveform> w)
      : Waveform(p, w.name, w.page, w.id) {}
  static constexpr unsigned LastChannel = unsigned(WaveChannel::Ch3),
                            MaxSample = 255, AllChannels = 255;
  Error add(WaveChannel channel, unsigned n) {
    if (unsigned(channel) > LastChannel || n > MaxSample) {
      port.reject(Error::Invalid);
      return Error::Invalid;
    }
    return send(ext::Wire{}
                    .instruction(nis::verb::add)
                    .number(id)
                    .add(",")
                    .number(unsigned(channel))
                    .add(",")
                    .number(n));
  }
  Error clear(WaveChannel channel) {
    if (unsigned(channel) > LastChannel)
      return Error::Invalid;
    return send(ext::Wire{}
                    .instruction(nis::verb::cle)
                    .number(id)
                    .add(",")
                    .number(unsigned(channel)));
  }
  Error clear() {
    return send(ext::Wire{}
                    .instruction(nis::verb::cle)
                    .number(id)
                    .add(",")
                    .number(AllChannels));
  }
};
enum class Background { Crop = 0, Solid = 1, Picture = 2, Transparent = 3 };
struct TextStyle {
  uint16_t font = 0;
  Color foreground{65535};
  HAlign horizontal = HAlign::Center;
  VAlign vertical = VAlign::Center;
  Background background = Background::Transparent;
  uint16_t fill = 0; // RGB565 or picture index, according to background
};
struct Canvas : Component {
private:
  static ext::Wire &point(ext::Wire &w, Point p) {
    return w.number(p.x).add(",").number(p.y).add(",");
  }
  static ext::Wire &box(ext::Wire &w, Point p, uint16_t width, uint16_t height) {
    if (!width || !height)
      w.valid = false;
    return point(w, p).number(width).add(",").number(height).add(",");
  }

public:
  Error clear(Color c) {
    return send(ext::Wire{}.instruction(nis::verb::cls).number(c.value));
  }
  Error picture(Point p, Image image) {
    ext::Wire w;
    return send(point(w.instruction(nis::verb::pic), p).number(image.value));
  }
  Error crop(Point p, uint16_t width, uint16_t height, Image image) {
    ext::Wire w;
    return send(box(w.instruction(nis::verb::picq), p, width, height)
                    .number(image.value));
  }
  Error copy(Point dest, uint16_t width, uint16_t height, Point src,
             Image image) {
    ext::Wire w;
    return send(
        point(box(w.instruction(nis::verb::xpic), dest, width, height), src)
            .number(image.value));
  }
  Error circle(Point p, uint16_t radius, Color c, bool filled = false) {
    ext::Wire w;
    return send(
        point(w.instruction(filled ? nis::verb::cirs : nis::verb::cir), p)
            .number(radius)
            .add(",")
            .number(c.value));
  }
  Error rectangle(Point a, Point b, Color c) {
    ext::Wire w;
    return send(point(point(w.instruction(nis::verb::draw),
                            {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y}),
                      {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y})
                    .number(c.value));
  }
  Error bordered(Point p, uint16_t width, uint16_t height, Color inside,
                 Color border, uint16_t thickness = 1) {
    if (!width || !height || 2u * thickness > width || 2u * thickness > height)
      return Error::Invalid;
    if (!thickness)
      return fill(p, width, height, inside);
    if (2u * thickness == width || 2u * thickness == height)
      return fill(p, width, height, border);
    if (p.x + thickness > INT16_MAX || p.y + thickness > INT16_MAX)
      return Error::Invalid;
    auto e = fill(p, width, height, border);
    return e == Error::Ok
               ? fill({int16_t(p.x + thickness), int16_t(p.y + thickness)},
                      width - 2 * thickness, height - 2 * thickness, inside)
               : e;
  }
  Error text(Point p, uint16_t width, uint16_t height, View value,
             TextStyle style = {}) {
    if (unsigned(style.horizontal) > 2 || unsigned(style.vertical) > 2 ||
        unsigned(style.background) > 3)
      return Error::Invalid;
    ext::Wire w;
    return send(box(w.instruction(nis::verb::xstr), p, width, height)
                    .number(style.font)
                    .add(",")
                    .number(style.foreground.value)
                    .add(",")
                    .number(style.fill)
                    .add(",")
                    .number(int(style.horizontal))
                    .add(",")
                    .number(int(style.vertical))
                    .add(",")
                    .number(int(style.background))
                    .add(",")
                    .quoted(value));
  }
  Error characterSpacing(uint16_t pixels) {
    return send(ext::Wire{}.add(nis::var::spax).add("=").number(pixels));
  }
  Error lineSpacing(uint16_t pixels) {
    return send(ext::Wire{}.add(nis::var::spay).add("=").number(pixels));
  }
  Error touchColor(Color c) {
    return send(ext::Wire{}.add(nis::var::thc).add("=").number(c.value));
  }
  Error drawOnTouch(bool on) {
    return send(ext::Wire{}.add(nis::var::thdra).add("=").number(on));
  }

  Canvas(ext::Port &p, PageId pg) : Component(p, "", pg) {}
  Error fill(Point p, uint16_t w, uint16_t h, Color c) {
    return send(ext::Wire{}
                    .instruction(nis::verb::fill)
                    .number(p.x)
                    .add(",")
                    .number(p.y)
                    .add(",")
                    .number(w)
                    .add(",")
                    .number(h)
                    .add(",")
                    .number(c.value));
  }
  Error line(Point a, Point b, Color c) {
    return send(ext::Wire{}
                    .instruction(nis::verb::line)
                    .number(a.x)
                    .add(",")
                    .number(a.y)
                    .add(",")
                    .number(b.x)
                    .add(",")
                    .number(b.y)
                    .add(",")
                    .number(c.value));
  }
};
template <auto Code, auto Page, auto Id, auto Method> struct Route {
  static_assert(std::is_same_v<decltype(Code), EventKind> ||
                std::is_integral_v<decltype(Code)>);
  static_assert(uint64_t(Code) <= 255 && uint64_t(Page) <= 255 &&
                uint64_t(Id) <= 255);
  template <class T> static bool call(T &t, const Event &e) {
    static_assert(
        std::is_invocable_r_v<void, decltype(Method), T &, const Event &>);
    if (e.kind != EventKind(Code) || !e.matches(Page, Id))
      return false;
    (t.*Method)(e);
    return true;
  }
};
template <class... R> struct EventMap {
  template <class T> static bool dispatch(T &t, const Event &e) {
    return (R::call(t, e) || ...);
  }
};
template <class App, size_t N> class Dialog {
public:
  using Callback = void (*)(void *, Error);

private:
  App &app;
  TextData<N> &text;
  uint8_t target, back = Global, returning = Global;
  Callback done = nullptr;
  void *ctx = nullptr;

public:
  Dialog(App &a, TextData<N> &t, PageId p) : app(a), text(t), target(p) {}
  Error update(View s) { return text.assign(s); }
  Error open(View s, Callback cb, void *x) {
    if (!app.ready()) {
      if (cb)
        cb(x, Error::Disconnected);
      return Error::Disconnected;
    }
    auto err = update(s);
    if (err != Error::Ok) {
      if (cb)
        cb(x, err);
      return err;
    }
    auto old = done;
    auto context = ctx;
    bool first = back == Global;
    if (first)
      back = returning != Global ? returning : app.currentPage();
    done = cb;
    ctx = x;
    if (first && app.currentPage() != target) {
      err = app.navigate(target);
      if (err != Error::Ok) {
        close(err);
        return err;
      }
    }
    if (old)
      old(context, Error::Replaced);
    return Error::Ok;
  }
  Error close(Error e = Error::Ok) {
    if (back == Global)
      return Error::Invalid;
    if (e == Error::Ok) {
      if (!app.pagePrepared(target))
        return Error::Busy;
      const auto visible = text.status();
      if (visible != State::Confirmed && visible != State::Sent)
        return Error::Busy;
    }
    auto page = back;
    back = Global;
    auto cb = done;
    auto x = ctx;
    done = nullptr;
    ctx = nullptr;
    returning = page;
    if (cb)
      cb(x, e);
    returning = Global;
    if (back == Global && e == Error::Ok)
      return app.navigate(page);
    return e;
  }
};

template <size_t N = 96> struct Audio : Component {
  using Component::Component;
  Audio(ext::Port &p, hmi_detail::HmiBinding<HmiKind::Audio> w)
      : Audio(p, w.name, w.page, w.id) {}
  TextData<N> source{port, key(Attribute::Vid)};
  Descriptor<MediaSource> sourceType() { return {key(Attribute::Source)}; }
  Descriptor<uint32_t> elapsed() { return {key(Attribute::Time)}; }
  Descriptor<uint32_t> duration() { return {key(Attribute::Duration)}; }
  Error seek(uint32_t ms) {
    return ms > INT32_MAX ? Error::Invalid : set(Attribute::Time, ms);
  }
  Error setPlayback(Playback state) {
    return setEnum(Attribute::Enabled, state);
  }
  Descriptor<Playback> playbackState() const {
    return {key(Attribute::Enabled)};
  }
  Error setEnabled(bool on) { return set(Attribute::Enabled, on); }
  Error setLooping(bool on) { return set(Attribute::Loop, on); }
  // Прямая запись tim. Для перехода с проверкой диапазона используйте seek.
  Error setTimingMs(uint32_t ms) { return set(Attribute::Time, ms); }
};
struct FileStream : Component {
  using Component::Component;
  FileStream(ext::Port &p, hmi_detail::HmiBinding<HmiKind::FileStream> w)
      : FileStream(p, w.name, w.page, w.id) {}
  Number<> value{port, key(Attribute::Value)};
  Descriptor<uint32_t> size() { return {key(Attribute::Quantity)}; }
  Descriptor<bool> enabled() { return {key(Attribute::Enabled)}; }
  Error open(View path) {
    return send(
        ext::Wire{}.instruction(nis::verb::open).add(name).add(",").quoted(path));
  }
  Error find(View path) {
    return send(
        ext::Wire{}.instruction(nis::verb::find).add(name).add(",").quoted(path));
  }
  Error close() { return send(ext::Wire{}.instruction(nis::verb::close).add(name)); }
  Error read(uint32_t offset, uint32_t n) {
    return send(ext::Wire{}
                    .instruction(nis::verb::read)
                    .add(name)
                    .add(",")
                    .number(offset)
                    .add(",")
                    .number(n));
  }
  Error write(uint32_t n) {
    return send(
        ext::Wire{}.instruction(nis::verb::write).add(name).add(",").number(n));
  }
};
template <size_t N = 96> struct ExternalPicture : Drawable {
  using Drawable::Drawable;
  ExternalPicture(ext::Port &p, hmi_detail::HmiBinding<HmiKind::ExternalPicture> w)
      : ExternalPicture(p, w.name, w.page, w.id) {}
  TextData<N> path{port, key(Attribute::Path)};
};
struct MediaComponent : Drawable {
  using Drawable::Drawable;
  Error setVideoId(uint32_t n) { return set(Attribute::Vid, n); }
  Error setPlayback(Playback state) {
    return setEnum(Attribute::Enabled, state);
  }
  Descriptor<Playback> playbackState() const {
    return {key(Attribute::Enabled)};
  }
  Error setEnabled(bool on) { return set(Attribute::Enabled, on); }
  Error setLooping(bool on) { return set(Attribute::Loop, on); }
  Error setStep(uint16_t step) { return set(Attribute::Dis, step); }
  // Прямая запись tim. Для перехода с проверкой диапазона используйте seek.
  Error setTimingMs(uint32_t ms) { return set(Attribute::Time, ms); }
  Descriptor<uint32_t> elapsed() { return {key(Attribute::Time)}; }
  Descriptor<uint32_t> duration() { return {key(Attribute::Duration)}; }
  Error seek(uint32_t ms) {
    return ms > INT32_MAX ? Error::Invalid : set(Attribute::Time, ms);
  }
  Descriptor<uint32_t> count() { return {key(Attribute::Quantity)}; }
};
struct Gmov : MediaComponent {
  using MediaComponent::MediaComponent;
  Gmov(ext::Port &p, hmi_detail::HmiBinding<HmiKind::Gmov> w)
      : MediaComponent(p, w.name, w.page, w.id) {}
};
struct Video : MediaComponent {
  Video(ext::Port &p, const char *name, PageId page, ComponentId id = 0)
      : MediaComponent(p, name, page, id) {}
  Video(ext::Port &p, hmi_detail::HmiBinding<HmiKind::Video> w)
      : Video(p, w.name, w.page, w.id) {}
  Descriptor<MediaSource> sourceType() { return {key(Attribute::Source)}; }
  Error setPath(View s) {
    return send(ext::Wire{}.path(key(Attribute::Vid)).add("=").quoted(s));
  }
};
template <class S = Color, size_t N = 96> struct DataFile : Printable<S> {
  using Printable<S>::Printable;
  TextData<N> text{this->port, this->key(Attribute::Text)};
  Number<uint16_t> horizontal{this->port, this->key(Attribute::ValX)},
      vertical{this->port, this->key(Attribute::ValY)},
      left{this->port, this->key(Attribute::Left)};
  Number<uint8_t> channel{this->port, this->key(Attribute::Ch)};
  Descriptor<uint16_t> count() { return {this->key(Attribute::Quantity)}; }
  Error setLimit(Point p) {
    if (auto err = this->set(Attribute::MaxvalX, p.x); err != Error::Ok)
      return err;
    return this->set(Attribute::MaxvalY, p.y);
  }
  Error setSpacing(uint16_t n) { return this->set(Attribute::Spax, n); }
};
template <class S = Color, size_t N = 96> struct DataRecord : DataFile<S, N> {
  using DataFile<S, N>::DataFile;
  DataRecord(ext::Port &p, hmi_detail::HmiBinding<HmiKind::DataRecord> w)
      : DataRecord(p, w.name, w.page, w.id) {}
  TextData<N> path{this->port, this->key(Attribute::Path)};
  Descriptor<int32_t> selected() { return {this->key(Attribute::Value)}; }
  Descriptor<int32_t> maximum() { return {this->key(Attribute::Maxval)}; }
  Descriptor<uint32_t> length() { return {this->key(Attribute::Lenth)}; }
  Error setLength(uint16_t n) { return this->set(Attribute::Lenth, n); }
  Error setColumns(uint8_t n) { return this->set(Attribute::Mode, n); }
  Error setWidths(View s) {
    return this->send(
        ext::Wire{}.path(this->key(Attribute::Format)).add("=").quoted(s));
  }
  Error setHeaders(View s) {
    return this->send(
        ext::Wire{}.path(this->key(Attribute::Direction)).add("=").quoted(s));
  }
};
template <class S = Color, size_t N = 96> struct FileBrowser : DataFile<S, N> {
  using DataFile<S, N>::DataFile;
  FileBrowser(ext::Port &p, hmi_detail::HmiBinding<HmiKind::FileBrowser> w)
      : FileBrowser(p, w.name, w.page, w.id) {}
  TextData<N> folder{this->port, this->key(Attribute::Direction)},
      filter{this->port, this->key(Attribute::Filter)};
  Number<> value{this->port, this->key(Attribute::Value)};
  Descriptor<uint8_t> panelState() { return {this->key(Attribute::Psta)}; }
  Descriptor<uint32_t> capacity() { return {this->key(Attribute::Buffsize)}; }
  Descriptor<uint8_t> warning() { return {this->key(Attribute::Fwarning)}; }
  Error setLineSpacing(uint8_t n) { return this->set(Attribute::Spay, n); }
  Error setScrollStep(int n) {
    return this->set(Attribute::Dis, n < 2 ? 2 : n > 50 ? 50 : n);
  }
  Error setSelectionColors(Color bg, Color fg) {
    if (auto err = this->set(Attribute::Bco2, bg.value); err != Error::Ok)
      return err;
    return this->set(Attribute::Pco2, fg.value);
  }
};
} // namespace nex
