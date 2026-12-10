/**
 * @file comm/upper.hpp
 * @brief comm::IUpper — общий минимум интерфейса вверх (ARCHITECTURE.md, R25).
 *
 * Сервис объявляет свой тип Meta и свой интерфейс вверх: наследник IUpper<Meta>
 * с событиями этого сервиса или сам IUpper<Meta>, если событий нет.
 * Reader стоит на первом бите заголовка верхнего; читать его можно только
 * до возврата из onReceive. Ошибку чтения слой проверяет сам и дальше не передаёт.
 */

#pragma once

#include "bitsery/custom/serializer.hpp"
#include "ms_timer.hpp"

namespace comm {

using Reader = bitsery::custom::Reader;

template <class Meta>
class IUpper {
public:
    virtual void onReceive(const Meta& meta, Reader& reader, MISC::time_t now) = 0;

protected:
    IUpper() = default;
    ~IUpper() = default;
    IUpper(const IUpper&) = default;
    IUpper& operator=(const IUpper&) = default;
};

} // namespace comm
