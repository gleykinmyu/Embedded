/**
 * @file new_smcp/proto/arp/resolve.hpp
 * @brief arp::Resolve — операция поиска имени и IArpListener — Rep без инициатора (R22).
 *
 * Resolve принадлежит инициатору. Вход — name, итог — Job::owner->onDone:
 *   Ok      — address() = route.src принятого Rep;
 *   Timeout — Rep не пришёл за срок протокола от записи Req;
 *   Failed  — причина в error();
 *   Aborted — cancel.
 * Пока операция занята, name не менять.
 */

#pragma once

#include <cstdint>

#include "comm/timed_job.hpp"
#include "smcp/new_smcp/proto/base/header.hpp"
#include "smcp/new_smcp/proto/name.hpp"

namespace smcp::proto::arp {

class Resolve : public comm::TimedJob {
public:
    enum class Error : uint8_t {
        None,
        NoAddress, ///< Base не готов при постановке или записи Req, либо ушёл в Down
        Stopped,   ///< протокол остановлен
    };

    Name name{};

    /** Адрес владельца имени. Имеет смысл только при Ok. */
    [[nodiscard]] base::addr_t address() const noexcept { return _address; }
    [[nodiscard]] Error error() const noexcept { return _error; }

private:
    template <typename>
    friend class ArpProtocol;

    base::addr_t _address = base::addr_t::kNone;
    Error _error = Error::None;
};

/**
 * Listener протокола: каждый корректный Rep, запрошенный или нет.
 * Вызывается из приёма, то есть изнутри tick транспорта.
 */
class IArpListener {
public:
    virtual void onRep(const Name& name, base::addr_t address) = 0;

protected:
    ~IArpListener() = default;
};

} // namespace smcp::proto::arp
