/**
 * @file new_smcp/proto/base/header.hpp
 * @brief Базовый заголовок и направление кадра.
 *
 * Base Header — 19 bits, MSB-first
 *
 *  18 17 16                10 9                  3 2     0
 * +-----+--------------------+--------------------+-------+
 * |Prio |        Dst         |        Src         | Proto |
 * +-----+--------------------+--------------------+-------+
 * |  2  |         7          |         7          |   3   |
 * +-----+--------------------+--------------------+-------+
 *
 * Route — 14 bits, MSB-first. Это Dst и Src в том же порядке.
 *
 *  13             7 6             0
 * +----------------+----------------+
 * |      Dst       |      Src       |
 * +----------------+----------------+
 * |       7        |       7        |
 * +----------------+----------------+
 *
 * Prio — меньшее значение выигрывает арбитраж.
 * 0x00 никто, 0x7F все. Proto 5–7 зарезервированы.
 * Потолок разрядности задан числом, а не последним именем enum.
 * Состояния адреса и соединения здесь не хранятся.
 */

#pragma once

#include <cstddef>
#include <cstdint>

#include "bitsery/custom/extensions.hpp"
#include "smcp/new_smcp/proto/can.hpp"

namespace smcp::proto::base {

struct addr_t {
    static constexpr size_t kBits = 7;
    static constexpr uint8_t kMax = static_cast<uint8_t>((1u << kBits) - 1u);

    uint8_t v = 0;

    static const addr_t kNone;
    static const addr_t kBroadcast;
    static const addr_t kConsoleMin;
    static const addr_t kConsoleMax;
    static const addr_t kServerMin;
    static const addr_t kServerMax;

    constexpr addr_t() = default;
    constexpr addr_t(uint8_t x) noexcept : v(x) {}

    [[nodiscard]] constexpr bool accepts(addr_t dst) const noexcept
    {
        return dst == *this || dst == kBroadcast;
    }

    [[nodiscard]] constexpr bool isBroadcast() const noexcept { return *this == kBroadcast; }

    /** 0x01…0x7E. 0x00, 0x7F и значения вне семи бит — не unicast. */
    [[nodiscard]] constexpr bool isUnicast() const noexcept
    {
        return v > kNone.v && v < kBroadcast.v;
    }

    [[nodiscard]] constexpr bool isConsole() const noexcept
    {
        return v >= kConsoleMin.v && v <= kConsoleMax.v;
    }

    [[nodiscard]] constexpr bool isServer() const noexcept
    {
        return v >= kServerMin.v && v <= kServerMax.v;
    }

    friend constexpr bool operator==(const addr_t& a, const addr_t& b) noexcept { return a.v == b.v; }
    friend constexpr bool operator!=(const addr_t& a, const addr_t& b) noexcept { return a.v != b.v; }
    friend constexpr bool operator<(const addr_t& a, const addr_t& b) noexcept { return a.v < b.v; }

    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::putBits<kBits>(s, v);
    }
};

inline constexpr addr_t addr_t::kNone{0x00u};
inline constexpr addr_t addr_t::kBroadcast{addr_t::kMax};
inline constexpr addr_t addr_t::kConsoleMin{0x01u};
inline constexpr addr_t addr_t::kConsoleMax{0x0Fu};
inline constexpr addr_t addr_t::kServerMin{0x10u};
inline constexpr addr_t addr_t::kServerMax{static_cast<uint8_t>(addr_t::kMax - 1u)};

static_assert(addr_t::kMax == 0x7Fu);
static_assert(addr_t::kServerMax.v == 0x7Eu);

/** Направление кадра: сначала получатель, затем источник. Это не соединение. */
struct Route {
    static constexpr size_t kBits = addr_t::kBits + addr_t::kBits;

    addr_t dst{};
    addr_t src{};

    [[nodiscard]] constexpr Route reverse() const noexcept
    {
        return {src, dst};
    }

    /** Оба конца — разные unicast-адреса. Служебный src=None сюда не входит. */
    [[nodiscard]] constexpr bool isUnicast() const noexcept
    {
        return src.isUnicast() && dst.isUnicast() && src != dst;
    }

    /** Источник — unicast, получатель — Broadcast. */
    [[nodiscard]] constexpr bool isBroadcast() const noexcept
    {
        return src.isUnicast() && dst.isBroadcast();
    }

    template <typename S>
    void serialize(S& s)
    {
        s.object(dst);
        s.object(src);
    }
};

static_assert(Route::kBits == 14u);
static_assert(Route{addr_t{0x10}, addr_t{0x01}}.isUnicast());
static_assert(Route{addr_t{0x10}, addr_t{0x01}}.reverse().dst == addr_t{0x01});
static_assert(Route{addr_t{0x10}, addr_t{0x01}}.reverse().src == addr_t{0x10});
static_assert(Route{addr_t{0x10}, addr_t{0x01}}.reverse().reverse().dst == addr_t{0x10});
static_assert(Route{addr_t{0x10}, addr_t{0x01}}.reverse().reverse().src == addr_t{0x01});
static_assert(!Route{addr_t{0x01}, addr_t{0x01}}.isUnicast());
static_assert(Route{addr_t::kBroadcast, addr_t{0x01}}.isBroadcast());
static_assert(!Route{addr_t::kBroadcast, addr_t{0x01}}.isUnicast());
static_assert(!Route{addr_t{0x10}, addr_t::kNone}.isUnicast());
static_assert(!Route{addr_t{0x10}, addr_t::kNone}.isBroadcast());
static_assert(!Route{addr_t{0x80}, addr_t{0x01}}.isUnicast());
static_assert(!Route{addr_t{0x10}, addr_t{0xFF}}.isBroadcast());

enum class Priority : uint8_t {
    Low = 3,
    Mid = 2,
    High = 1,
    Max = 0,
};

/**
 * Параметры передачи для BaseProtocol. Это не поля кадра и не Route.
 * peer — собеседник относительно локального узла: при передаче он становится dst.
 * Собственный адрес, Proto и направление кадра сюда не входят.
 */
struct Params {
    addr_t peer{};
    Priority prio = Priority::Low;
};

enum class Proto : uint8_t {
    Ncp = 0,
    Arp = 1,
    Fault = 2,
    HeartBeat = 3,
    Message = 4,
};

struct Header {
    static constexpr size_t kPrioBits = 2;
    static constexpr size_t kProtoBits = 3;
    static constexpr size_t kBits = kPrioBits + Route::kBits + kProtoBits;
    static constexpr uint8_t kProtoMax = static_cast<uint8_t>((1u << kProtoBits) - 1u);

    Priority prio = Priority::Low;
    Route route{};
    Proto proto = Proto::Ncp;

    template <typename S>
    void serialize(S& s)
    {
        bitsery::custom::putBits<kPrioBits>(s, prio);
        s.object(route);
        bitsery::custom::putBits<kProtoBits>(s, proto);
    }
};

static_assert(CanLimits::kFrameBits >= Header::kBits);
static_assert(Header::kBits == 19u);
static_assert(Header::kProtoMax == 7u);
static_assert(static_cast<uint8_t>(Proto::Message) < Header::kProtoMax);

inline constexpr size_t kPayloadBits = CanLimits::kFrameBits - Header::kBits;

static_assert(kPayloadBits == 74u);

} // namespace smcp::proto::base
