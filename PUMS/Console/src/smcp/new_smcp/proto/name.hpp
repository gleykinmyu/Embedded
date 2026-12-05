/**
 * @file new_smcp/proto/name.hpp
 * @brief Общее имя узла для ARP и Fault.
 *
 * Name — 64 bits. Байты идут в порядке массива.
 *
 * +------+------+------+------+------+------+------+------+
 * |  [0] |  [1] |  [2] |  [3] |  [4] |  [5] |  [6] |  [7] |
 * +------+------+------+------+------+------+------+------+
 * | 8 bit| 8 bit| 8 bit| 8 bit| 8 bit| 8 bit| 8 bit| 8 bit|
 * +------+------+------+------+------+------+------+------+
 *
 * В кадре ARP и Fault эти 64 бита — целиком CAN Data.
 * Сравнение регистрозависимое. Короткое имя дополняется нулями.
 * Имя полной длины завершающий ноль не обязано содержать. Это не C-строка.
 */

#pragma once

#include <cstddef>

namespace smcp::proto {

inline constexpr size_t kNodeNameLen = 8;

struct Name {
    static constexpr size_t kBits = kNodeNameLen * 8u;

    char text[kNodeNameLen]{};

    template <typename S>
    void serialize(S& s)
    {
        s.container1b(text);
    }
};

static_assert(Name::kBits == 64u);

} // namespace smcp::proto
