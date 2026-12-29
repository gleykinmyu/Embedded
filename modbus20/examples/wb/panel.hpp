#pragma once
#include <algorithm>
#include <array>
#include <modbus/wirenboard.hpp>
namespace wb {
using namespace modbus;
struct MapVersion : U16 {};
struct BootId : U32<> {};
struct Enabled : U16 {};
struct Color : U16 {};
struct Text : Utf8String<32> {};
struct Clicks : U16 {};
struct Pressed : Bit {};

inline constexpr unsigned count = 6;
inline constexpr uint16_t version = 5;
inline constexpr auto codes = WirenBoardBank::rates;
using Info = Bank<1, Holding<>, Input<MapVersion, BootId>>;
using Buttons =
    Bank<count, Holding<Enabled, Color>, Input<Event<Clicks>>, Discrete<Event<Pressed>>>;
using Labels = Bank<count, Holding<Text>>;
using Settings = WirenBoardBank;
using Map = UnifiedMap<Info, Buttons, Labels, Settings>;
inline constexpr Addresses infoBase{.input = 0};
inline constexpr Addresses buttonBase{.holding = 20, .input = 500, .discrete = 0};
inline constexpr Addresses labelBase{.holding = 1000};
inline constexpr uint16_t rateAddress = Settings::baudRegister;
struct Model {
    Info info;
    Buttons buttons;
    Labels labels;
    Settings service;
    Map map;
    bool init(uint16_t initial = 1152) {
        if (std::find(codes.begin(), codes.end(), initial) == codes.end())
            return false;
        info.set<MapVersion>(0, version);
        if (!service.init({"LVGLPanelTeaching-r6", "p20-teach6", 0x0d005ca8, {0, 1, 0, -1}, "test"},
                          {initial, 0, 2, 17}))
            return false;
        return map.add(info, infoBase) && map.add(buttons, buttonBase) &&
               map.add(labels, labelBase) && map.add(service, {});
    }
};
} // namespace wb
