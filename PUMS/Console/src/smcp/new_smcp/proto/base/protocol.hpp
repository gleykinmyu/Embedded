/**
 * @file new_smcp/proto/base/protocol.hpp
 * @brief BaseProtocol — собственный адрес и Base Header.
 *
 * Вышестоящий уровень передаёт TxJob, свой PDU и base::Params.
 * Proto берётся из Pdu::kId, src — из адреса этого объекта, dst — из peer.
 * Готовый Base Header снаружи не принимается.
 *
 * setAddress меняет только сохранённый адрес. Назначение, проверка конфликта
 * и остановка обмена принадлежат будущему NCP. Адрес можно сменять после
 * остановки старых логических операций и завершения их физических задач.
 * Глобальной остановки служб здесь нет.
 *
 * Обычная передача требует unicast-адрес узла. Probe с src=None сюда не
 * входит: для него не подменяется src обычного Params.
 *
 * Успешно прочитанный заголовок передаётся в Upper вместе с тем же Reader.
 * Фильтра по адресу нет: будущий контроль конфликта видит кадр до неё.
 */

#pragma once

#include <type_traits>

#include "bitsery/custom/serializer.hpp"
#include "comm/frame.hpp"
#include "comm/protocol.hpp"
#include "ms_timer.hpp"
#include "smcp/new_smcp/proto/base/header.hpp"

namespace smcp::proto {

template <typename Lower, typename Upper>
class BaseProtocol : public comm::Protocol<Lower, Upper> {
    using Link = comm::Protocol<Lower, Upper>;

public:
    BaseProtocol(Lower& lower, Upper& upper) noexcept
        : Link(lower, upper)
    {}

    [[nodiscard]] base::addr_t address() const noexcept { return _address; }

    /**
     * None или unicast. Broadcast и значение вне семи бит отклоняются.
     * Предусловие смены: старые операции остановлены, их TxJob завершены.
     */
    bool setAddress(base::addr_t address) noexcept
    {
        if (address != base::addr_t::kNone && !address.isUnicast()) {
            return false;
        }
        _address = address;
        return true;
    }

    /**
     * Собрать Base Header и отдать кадр вниз.
     * Pdu::kId обязан быть constexpr base::Proto, иначе программа не соберётся.
     * peer — unicast или Broadcast. src — текущий unicast-адрес узла.
     */
    template <typename Pdu>
    bool send(comm::TxJob& job, const Pdu& pdu, const base::Params& params)
    {
        static_assert(std::is_same_v<decltype(Pdu::kId), const base::Proto>, "PDU kId must be base::Proto");
        if (!_address.isUnicast()) {
            return false;
        }
        if (!params.peer.isUnicast() && !params.peer.isBroadcast()) {
            return false;
        }
        if (params.peer.isUnicast() && params.peer == _address) {
            return false;
        }
        base::Header hdr{};
        hdr.prio = params.prio;
        hdr.route.dst = params.peer;
        hdr.route.src = _address;
        hdr.proto = Pdu::kId;
        return this->lower().send(job, comm::Frame{hdr, pdu});
    }

    /**
     * Прочитать Base Header. При ошибке Reader верхний объект не вызывается.
     * now — момент Transport::tick, в котором пришёл кадр.
     */
    void onReceive(bitsery::custom::Reader& reader, MISC::time_t now)
    {
        base::Header header{};
        reader.object(header);
        if (reader.adapter().error() != bitsery::ReaderError::NoError) {
            return;
        }
        this->upper().onReceive(header, reader, now);
    }

private:
    base::addr_t _address = base::addr_t::kNone;
};

} // namespace smcp::proto
