#pragma once
#include "../core/nexAttrLexemes.hpp"
#include "../core/nexMessages.hpp"
#include "../core/nexTransferProtocol.hpp"
#include <type_traits>

namespace nex {
using Attribute = nex::attr::Id;
using nex::BkCmd;
using nex::ComboExpandDirection;
using nex::ComboMarker;
using nex::HAlign;
using nex::NumFormat;
using nex::ScrollDirection;
using nex::ShowProgressBar;
using nex::TouchState;
using nex::VAlign;
using PanelStatus = nex::msg::Status::Code;

enum class GestureKind : uint8_t {
  ShortPress = 1,
  LongPress,
  LongRelease,
  Cancel
};
enum class EventKind : uint8_t {
  Gesture = 0xf1, // Internal only. Never accepted as a UART frame.
  None = 0,
  Touch = msg::evTouch::Header,
  Coordinates = uint8_t(msg::evTouchXY::Mode::Awake),
  SleepCoordinates = uint8_t(msg::evTouchXY::Mode::Sleep),
  User = msg::evUser::Header,
  UserComponent = msg::evUserComp::Header
};
enum class FileCrc : uint8_t {
  None = transfer::noCrc,
  Modbus = transfer::modbus,
  Crc32 = transfer::wordCrc
};
constexpr bool validCrc(FileCrc c) { return transfer::validCrc(uint8_t(c)); }
enum class MediaSource : uint8_t { Resource = 0, File = 1 };
enum class Playback : uint8_t { Stop = 0, Resume = 1, Pause = 2 };
enum class AudioChannel : uint8_t { First = 0, Second = 1 };
enum class WaveChannel : uint8_t { Ch0 = 0, Ch1 = 1, Ch2 = 2, Ch3 = 3 };

// Boundary for project-specific page/component enums. No stored type tags.
template <class E, bool = std::is_enum_v<E>>
struct ByteEnum : std::false_type {};
template <class E>
struct ByteEnum<E, true> : std::is_same<std::underlying_type_t<E>, uint8_t> {};
struct PageTag {};
struct ComponentTag {};
// Specialize for application enums to disallow swapping page and
// component.
template <class E> struct IdTag {
  using type = void;
};
template <class E, class Tag>
constexpr bool acceptsId = ByteEnum<E>::value &&
                           std::is_same_v<typename IdTag<E>::type, Tag>;
template <class Tag> class Identifier {
  uint8_t value;
  static void invalidIdentifier() {}

public:
  constexpr Identifier(uint8_t n) : value(n) {}
  // Wider literals are checked before conversion. Dynamic IDs must be bytes.
  template<class I> requires (std::is_integral_v<I> && !std::is_same_v<I, uint8_t>)
  consteval Identifier(I n) : value(static_cast<uint8_t>(n)) {
    if (n < 0 || n > 255) invalidIdentifier();
  }
  Identifier(bool) = delete;
  template <class E, std::enable_if_t<acceptsId<E, Tag>, int> = 0>
  constexpr Identifier(E n) : value(static_cast<uint8_t>(n)) {}
  constexpr operator uint8_t() const { return value; }
};
using PageId = Identifier<struct PageTag>;
using ComponentId = Identifier<struct ComponentTag>;

// Only registered, contiguous domains can be decoded from numeric replies.
template <class E> struct EnumMax;
template <> struct EnumMax<BkCmd> {
  static constexpr auto value = BkCmd::Always;
};
template <> struct EnumMax<HAlign> {
  static constexpr auto value = HAlign::Right;
};
template <> struct EnumMax<VAlign> {
  static constexpr auto value = VAlign::Bottom;
};
template <> struct EnumMax<ComboExpandDirection> {
  static constexpr auto value = ComboExpandDirection::Right;
};
template <> struct EnumMax<ComboMarker> {
  static constexpr auto value = ComboMarker::BgTriangle;
};
template <> struct EnumMax<NumFormat> {
  static constexpr auto value = NumFormat::Hex;
};
template <> struct EnumMax<ShowProgressBar> {
  static constexpr auto value = ShowProgressBar::Continuous;
};
template <> struct EnumMax<ScrollDirection> {
  static constexpr auto value = ScrollDirection::DownToUp;
};
template <> struct EnumMax<MediaSource> {
  static constexpr auto value = MediaSource::File;
};
template <> struct EnumMax<Playback> {
  static constexpr auto value = Playback::Pause;
};
template <class E> constexpr bool inDomain(uint32_t v) {
  return v <= uint32_t(EnumMax<E>::value);
}
} // namespace nex
