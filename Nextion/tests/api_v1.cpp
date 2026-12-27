// Source compatibility checks for the frozen v1 application interface.
// No UART or linked firmware is needed.
#include "v1/components.hpp"
#include <type_traits>
#include <utility>

namespace {
using namespace nex::v1;
using App = Application<>;
static_assert(std::is_convertible_v<const String<8>&, View>);
static_assert(!std::is_convertible_v<String<8>&&, View>);
static_assert(std::is_same_v<nex::wire::Port, serial::IPort>);
static_assert(std::is_constructible_v<App, serial::IPort &, Ui &>);
using Work = void (*)(void *);

// Every supported leaf must accept exactly its own Editor descriptor.
// Include Unknown in the rejected inputs. No panel, UART or object storage.
template <HmiKind K> using Widget = HmiWidget<K, 0, 1, 15, 0, 100>;
template <class T, HmiKind Expected, size_t... I>
constexpr bool exactBinding(std::index_sequence<I...>) {
  return ((std::is_constructible_v<T, Port &, const Widget<HmiKind(I)> &> ==
           (Expected == HmiKind(I))) && ...);
}
template <class T, HmiKind K>
constexpr bool exact = exactBinding<T, K>(
    std::make_index_sequence<size_t(HmiKind::Unknown) + 1>{});

static_assert(exact<Waveform, HmiKind::Waveform>);
static_assert(exact<Slider<>, HmiKind::Slider>);
static_assert(exact<Gmov, HmiKind::Gmov>);
static_assert(exact<Video, HmiKind::Video>);
static_assert(exact<Audio<>, HmiKind::Audio>);
static_assert(exact<TouchCap, HmiKind::TouchCap>);
static_assert(exact<Timer, HmiKind::Timer>);
static_assert(exact<NumericVar, HmiKind::NumericVar>);
static_assert(exact<StringVar<32>, HmiKind::StringVar>);
static_assert(exact<DualStateButton<>, HmiKind::DualStateButton>);
static_assert(exact<Numeric<>, HmiKind::Numeric>);
static_assert(exact<ScrollText<32>, HmiKind::ScrollText>);
static_assert(exact<Checkbox, HmiKind::Checkbox>);
static_assert(exact<Radio, HmiKind::Radio>);
static_assert(exact<QRCode<32>, HmiKind::QRCode>);
static_assert(exact<XFloat<>, HmiKind::XFloat>);
static_assert(exact<ExternalPicture<>, HmiKind::ExternalPicture>);
static_assert(exact<ComboBox<>, HmiKind::ComboBox>);
static_assert(exact<SlidingText<32>, HmiKind::SlidingText>);
static_assert(exact<FileStream, HmiKind::FileStream>);
static_assert(exact<FileBrowser<>, HmiKind::FileBrowser>);
static_assert(exact<DataRecord<>, HmiKind::DataRecord>);
static_assert(exact<ToggleSwitch, HmiKind::ToggleSwitch>);
static_assert(exact<TextSelect<>, HmiKind::TextSelect>);
static_assert(exact<Button<>, HmiKind::Button>);
static_assert(exact<ProgressBar, HmiKind::ProgressBar>);
static_assert(exact<Hotspot, HmiKind::Hotspot>);
static_assert(exact<Picture, HmiKind::Picture>);
static_assert(exact<CropPicture, HmiKind::CropPicture>);
static_assert(exact<Text<>, HmiKind::Text>);
static_assert(exact<Gauge<>, HmiKind::Gauge>);

template <class Leaf, class Base>
constexpr bool lightweightLeaf =
    std::is_base_of_v<Base, Leaf> && !std::is_same_v<Base, Leaf> &&
    sizeof(Leaf) == sizeof(Base) && alignof(Leaf) == alignof(Base) &&
    std::is_constructible_v<Leaf, Port &, const char *, PageId, ComponentId>;
static_assert(lightweightLeaf<Checkbox, Selection>);
static_assert(lightweightLeaf<Radio, Selection>);
static_assert(lightweightLeaf<ToggleSwitch, Selection>);
static_assert(lightweightLeaf<Hotspot, TouchArea>);
static_assert(lightweightLeaf<Gmov, MediaComponent>);
static_assert(lightweightLeaf<TouchCap, Component>);
static_assert(std::is_same_v<decltype(std::declval<const TouchCap &>().value()),
                             Descriptor<int32_t>>);

struct Callbacks final : Ui {
  void onStartup() override {}
  void onEnter(uint8_t) override {}
  void onLeave(uint8_t) override {}
  void onRefresh(uint8_t) override {}
  void onReconnect(uint8_t) override {}
  void onDisconnect() override {}
  void onSleepChanged(bool) override {}
  void onCancel() override {}
  void onEvent(const Event &) override {}
};

static_assert(std::is_constructible_v<App, nex::wire::Port &, Callbacks &>);
static_assert(std::is_constructible_v<App::StopGuard, App &>);
static_assert(std::is_same_v<decltype(&App::start), bool (App::*)()>);
static_assert(std::is_same_v<decltype(&App::stop), Error (App::*)()>);
static_assert(std::is_same_v<decltype(&App::navigate), Error (App::*)(PageId)>);
static_assert(
    std::is_same_v<decltype(&App::post), bool (App::*)(Work, void *)>);
static_assert(std::is_same_v<decltype(&App::postForPage),
                             bool (App::*)(PageId, Work, void *)>);
static_assert(
    std::is_same_v<decltype(&App::statistics), Statistics (App::*)()>);
static_assert(std::is_same_v<decltype(Event::kind), EventKind>);
static_assert(std::is_same_v<decltype(Statistics::panelCode), PanelStatus>);
static_assert(std::is_same_v<decltype(Point::x), int16_t> &&
              std::is_same_v<decltype(Point::y), int16_t>);
static_assert(Config::fifoWaitMs == 0 && Config::reads &&
              Config::mode == BkCmd::Always);

using Level = decltype(std::declval<Slider<> &>().value);
static_assert(
    std::is_same_v<decltype(std::declval<App &>().get(std::declval<Level &>())),
                   Result<uint16_t>>);
static_assert(
    std::is_same_v<decltype(std::declval<Level &>().write(0)), Error>);
static_assert(
    std::is_same_v<decltype(std::declval<Level &>().snapshot()), uint16_t>);
static_assert(std::is_same_v<decltype(std::declval<Numeric<> &>().format()),
                             Descriptor<NumFormat>>);
static_assert(std::is_same_v<decltype(std::declval<App &>().readBrightness()),
                             Result<int32_t>>);
static_assert(std::is_same_v<decltype(std::declval<App &>().readAudioState(
                                 AudioChannel::First)),
                             Result<Playback>>);
} // namespace
