/**
 * @file new_smcp/proto/hb/protocol.hpp
 * @brief HbProtocol — формат кадров HeartBeat.
 *
 * Один объект обслуживает сколько угодно соединений и не хранит ни одного.
 * Тело выбирается по Op. Неизвестный Op и усечённый кадр до Upper не доходят.
 * periodMs == 0 и чужой conn — решение службы, не проверка формата.
 * Маршрут кадра HeartBeat — unicast.
 */

#pragma once

#include "bitsery/custom/serializer.hpp"
#include "comm/frame.hpp"
#include "comm/protocol.hpp"
#include "smcp/new_smcp/proto/hb/pdu.hpp"

namespace smcp::proto::hb {

template <typename Lower, typename Upper>
class HbProtocol : public comm::Protocol<Lower, Upper> {
    using Link = comm::Protocol<Lower, Upper>;

public:
    HbProtocol(Lower& lower, Upper& upper) noexcept
        : Link(lower, upper)
    {}

    /** Connect. Вызов — из onTxReady. hdr.op обязан быть Connect. */
    bool send(comm::TxJob& job, const base::Route& route, const Header& hdr, const Connect& body)
    {
        if (hdr.op != Op::Connect) {
            return false;
        }
        return emit(job, route, hdr, body);
    }

    /** ConnectAck, Busy, Disconnect, DisconnectAck. */
    bool send(comm::TxJob& job, const base::Route& route, const Header& hdr, const Conn& body)
    {
        if (!connOp(hdr.op)) {
            return false;
        }
        return emit(job, route, hdr, body);
    }

    /** Ping или Pong. */
    bool send(comm::TxJob& job, const base::Route& route, const Header& hdr, const Ping& body)
    {
        if (hdr.op != Op::Ping && hdr.op != Op::Pong) {
            return false;
        }
        return emit(job, route, hdr, body);
    }

    /**
     * Верх получает перегрузку onReceive(base, hb::Header, тело).
     * Тело — Connect, Conn или Ping, по значению Op.
     */
    void onReceive(const base::Header& header, bitsery::custom::Reader& reader)
    {
        if (!header.route.isUnicast()) {
            return;
        }
        Header op{};
        reader.object(op);
        if (reader.adapter().error() != bitsery::ReaderError::NoError) {
            return;
        }
        switch (op.op) {
        case Op::Connect:
            readConnect(header, op, reader);
            break;
        case Op::Ping:
        case Op::Pong:
            readPing(header, op, reader);
            break;
        case Op::ConnectAck:
        case Op::Busy:
        case Op::Disconnect:
        case Op::DisconnectAck:
            readConn(header, op, reader);
            break;
        default:
            break;
        }
    }

private:
    template <typename Body>
    bool emit(comm::TxJob& job, const base::Route& route, const Header& hdr, const Body& body)
    {
        if (!route.isUnicast()) {
            return false;
        }
        base::Header base{};
        base.prio = base::Priority::Max;
        base.route = route;
        base.proto = base::Proto::HeartBeat;
        return this->lower().send(job, comm::Frame{hdr, body}, base);
    }

    void readConnect(const base::Header& header, const Header& op, bitsery::custom::Reader& reader)
    {
        Connect body{};
        reader.object(body);
        if (reader.adapter().error() != bitsery::ReaderError::NoError) {
            return;
        }
        this->upper().onReceive(header, op, body);
    }

    void readConn(const base::Header& header, const Header& op, bitsery::custom::Reader& reader)
    {
        Conn body{};
        reader.object(body);
        if (reader.adapter().error() != bitsery::ReaderError::NoError) {
            return;
        }
        this->upper().onReceive(header, op, body);
    }

    void readPing(const base::Header& header, const Header& op, bitsery::custom::Reader& reader)
    {
        Ping body{};
        reader.object(body);
        if (reader.adapter().error() != bitsery::ReaderError::NoError) {
            return;
        }
        this->upper().onReceive(header, op, body);
    }

    static bool connOp(Op op) noexcept
    {
        return op == Op::ConnectAck || op == Op::Busy || op == Op::Disconnect || op == Op::DisconnectAck;
    }
};

} // namespace smcp::proto::hb
