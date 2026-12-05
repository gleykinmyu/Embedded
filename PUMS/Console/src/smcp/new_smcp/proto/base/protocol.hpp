/**
 * @file new_smcp/proto/base/protocol.hpp
 * @brief BaseProtocol — Base Header вокруг кадра нижнего слоя.
 *
 * Адреса, NCP и выбор верхнего протокола здесь не живут.
 * Успешно прочитанный заголовок передаётся в Upper как есть:
 * будущий контроль конфликта адреса смотрит кадр до фильтрации.
 * Верхний объект сам решает, кому отдать продолжение Reader.
 */

#pragma once

#include "bitsery/custom/serializer.hpp"
#include "comm/frame.hpp"
#include "comm/protocol.hpp"
#include "smcp/new_smcp/proto/base/header.hpp"

namespace smcp::proto {

template <typename Lower, typename Upper>
class BaseProtocol : public comm::Protocol<Lower, Upper> {
    using Base = comm::Protocol<Lower, Upper>;

public:
    BaseProtocol(Lower& lower, Upper& upper) noexcept
        : Base(lower, upper)
    {}

    /**
     * Собрать кадр и отдать его вниз в рамках уже выданного TxJob.
     * Header и Payload живут до возврата: транспорт сериализует синхронно.
     */
    template <typename Payload>
    bool send(comm::TxJob& job, const Payload& payload, const base::Header& header)
    {
        return this->lower().send(job, comm::Frame{header, payload});
    }

    /** Прочитать Base Header. При ошибке Reader верхний объект не вызывается. */
    void onReceive(bitsery::custom::Reader& reader)
    {
        base::Header header{};
        reader.object(header);
        if (reader.adapter().error() != bitsery::ReaderError::NoError) {
            return;
        }
        this->upper().onReceive(header, reader);
    }
};

} // namespace smcp::proto
