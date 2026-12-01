/**
 * Заголовки и PDU на одном MSB-first курсоре.
 * Байты и CAN ID заданы заранее. Round-trip их не заменяет.
 *
 * Первые 29 бит потока — CAN Extended ID. Незаписанный хвост ID равен нулю.
 * DLC считается только по битам после 29-го. Адаптер этого предела не знает.
 */

#include <cstdint>
#include <cstring>
#include <iostream>

#include "smcp/new_smcp/proto/arp/header.hpp"
#include "smcp/new_smcp/proto/base/header.hpp"
#include "smcp/new_smcp/proto/fault/header.hpp"
#include "smcp/new_smcp/proto/hb/pdu.hpp"
#include "smcp/new_smcp/proto/msg/header.hpp"
#include "smcp/new_smcp/proto/msg/pdu.hpp"
#include "smcp/new_smcp/proto/ncp/header.hpp"

namespace {

int g_fail = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::cerr << "FAIL " << what << "\n";
        ++g_fail;
    }
}

void expectBytes(const uint8_t* got, size_t n, const uint8_t* exp, const char* what)
{
    if (std::memcmp(got, exp, n) != 0) {
        std::cerr << "FAIL " << what << " bytes";
        for (size_t i = 0; i < n; ++i) {
            std::cerr << ' ' << std::hex << int(got[i]);
        }
        std::cerr << "\n";
        ++g_fail;
    }
}

/** Первые nbits потока, старший бит байта 0 — старший бит числа. */
uint32_t msbToInt(const uint8_t* bytes, size_t nbits)
{
    uint32_t value = 0;
    for (size_t i = 0; i < nbits; ++i) {
        const unsigned bit = (bytes[i / 8u] >> (7u - (i % 8u))) & 1u;
        value = (value << 1) | bit;
    }
    return value;
}

uint32_t bitsAt(const uint8_t* bytes, size_t start, size_t nbits)
{
    uint32_t value = 0;
    for (size_t i = 0; i < nbits; ++i) {
        const size_t bitIndex = start + i;
        const unsigned bit = (bytes[bitIndex / 8u] >> (7u - (bitIndex % 8u))) & 1u;
        value = (value << 1) | bit;
    }
    return value;
}

struct Written {
    bitsery::custom::msb::WriteError err = bitsery::custom::msb::WriteError::NoError;
    size_t bits = 0;
    size_t bytes = 0;
};

template <typename F>
Written writeWith(uint8_t* buf, size_t cap, F fn)
{
    bitsery::custom::Writer ser{bitsery::custom::msb::OutputAdapter<>{buf, cap}};
    fn(ser);
    return {ser.adapter().error(), ser.adapter().bitPos(), ser.adapter().writtenBytesCount()};
}

template <typename F>
Written measureWith(F fn)
{
    bitsery::custom::Measure ser{bitsery::custom::msb::MeasureAdapter<>{}};
    fn(ser);
    return {ser.adapter().error(), ser.adapter().bitPos(), ser.adapter().writtenBytesCount()};
}

void checkPair(const Written& got, const Written& measured, size_t bits, const char* what)
{
    check(got.err == bitsery::custom::msb::WriteError::NoError, what);
    check(got.bits == bits, what);
    check(got.bytes == (bits + 7u) / 8u, what);
    check(measured.err == got.err && measured.bits == got.bits && measured.bytes == got.bytes, what);
}

void expectId(const uint8_t* buf, uint32_t id, const char* what)
{
    check(msbToInt(buf, smcp::proto::CanLimits::kIdBits) == id, what);
}

template <typename F>
void readExact(const uint8_t* buf, size_t bytes, F fn, const char* what)
{
    bitsery::custom::Reader des{bitsery::custom::msb::InputAdapter<>{buf, bytes}};
    fn(des);
    des.adapter().align();
    check(des.adapter().error() == bitsery::ReaderError::NoError, what);
    check(des.adapter().isCompletedSuccessfully(), what);
}

smcp::proto::base::Header baseOf(smcp::proto::base::Proto proto, uint8_t dst, uint8_t src)
{
    smcp::proto::base::Header base{};
    base.prio = smcp::proto::base::Priority::Max;
    base.route = {smcp::proto::base::addr_t{dst}, smcp::proto::base::addr_t{src}};
    base.proto = proto;
    return base;
}

void testBaseLimits()
{
    using smcp::proto::base::Header;
    using smcp::proto::base::Priority;
    using smcp::proto::base::Proto;
    using smcp::proto::base::addr_t;

    Header hi{};
    hi.prio = Priority::Low;
    hi.route.dst = addr_t{0x7F};
    hi.route.src = addr_t{0x7F};
    hi.proto = Proto::Message;
    uint8_t buf[16]{};
    const auto got = writeWith(buf, sizeof buf, [&](auto& s) { s.object(hi); });
    const auto measured = measureWith([&](auto& s) { s.object(hi); });
    const uint8_t exp[] = {0xFF, 0xFF, 0x80};
    checkPair(got, measured, Header::kBits, "base max");
    expectBytes(buf, got.bytes, exp, "base max");
    expectId(buf, 0x1FFFF000u, "base max id");
    readExact(buf, got.bytes, [&](auto& s) {
        Header back{};
        s.object(back);
        check(back.prio == hi.prio && back.route.dst == hi.route.dst && back.route.src == hi.route.src && back.proto == hi.proto,
              "base max read");
    }, "base max done");

    Header lo = baseOf(Proto::Ncp, 0x00, 0x00);
    uint8_t zero[16]{};
    const auto z = writeWith(zero, sizeof zero, [&](auto& s) { s.object(lo); });
    const uint8_t zexp[] = {0x00, 0x00, 0x00};
    checkPair(z, measureWith([&](auto& s) { s.object(lo); }), Header::kBits, "base min");
    expectBytes(zero, z.bytes, zexp, "base min");

    Header bad = lo;
    bad.route.dst.v = 0x80;
    uint8_t dump[16];
    std::memset(dump, 0xFF, sizeof dump);
    const auto rejected = writeWith(dump, sizeof dump, [&](auto& s) { s.object(bad); });
    const auto rejectedM = measureWith([&](auto& s) { s.object(bad); });
    check(rejected.err == bitsery::custom::msb::WriteError::InvalidValue && rejected.bits == 2u, "dst 0x80");
    check(rejectedM.err == rejected.err && rejectedM.bits == rejected.bits, "dst measure");

    Header prio = lo;
    prio.prio = Priority{4};
    const auto badPrio = writeWith(dump, sizeof dump, [&](auto& s) { s.object(prio); });
    check(badPrio.err == bitsery::custom::msb::WriteError::InvalidValue && badPrio.bits == 0u, "prio 4");

    Header wide = lo;
    wide.proto = Proto{8};
    const auto badProto = writeWith(dump, sizeof dump, [&](auto& s) { s.object(wide); });
    check(badProto.err == bitsery::custom::msb::WriteError::InvalidValue && badProto.bits == 16u, "proto 8");

    Header reserved = baseOf(Proto{5}, 0x10, 0x01);
    uint8_t rbuf[16]{};
    const auto rok = writeWith(rbuf, sizeof rbuf, [&](auto& s) { s.object(reserved); });
    const uint8_t rexp[] = {0x08, 0x01, 0xA0};
    checkPair(rok, measureWith([&](auto& s) { s.object(reserved); }), Header::kBits, "proto 5");
    expectBytes(rbuf, rok.bytes, rexp, "proto 5");
    expectId(rbuf, 0x01003400u, "proto 5 id");
    readExact(rbuf, rok.bytes, [&](auto& s) {
        Header back{};
        s.object(back);
        check(back.proto == Proto{5}, "proto 5 read");
    }, "proto 5 done");

    uint8_t shortBuf[2]{};
    const auto overflow = writeWith(shortBuf, sizeof shortBuf, [&](auto& s) { s.object(lo); });
    check(overflow.err == bitsery::custom::msb::WriteError::BufferOverflow && overflow.bits != Header::kBits,
          "base short out");

    bitsery::custom::Reader cut{bitsery::custom::msb::InputAdapter<>{zero, 2}};
    Header cutBack{};
    cut.object(cutBack);
    check(cut.adapter().error() == bitsery::ReaderError::DataOverflow, "base short in");
    check(!cut.adapter().isCompletedSuccessfully(), "base no success");

    const addr_t none{0x00};
    const addr_t consoleLo{0x01};
    const addr_t consoleHi{0x0F};
    const addr_t serverLo{0x10};
    const addr_t serverHi{0x7E};
    const addr_t bcast{0x7F};
    const addr_t over{0x80};
    const addr_t top{0xFF};
    check(!none.isUnicast() && !none.isConsole() && !none.isServer() && !none.isBroadcast(), "addr 00");
    check(consoleLo.isUnicast() && consoleLo.isConsole() && !consoleLo.isServer(), "addr 01");
    check(consoleHi.isUnicast() && consoleHi.isConsole() && !consoleHi.isServer(), "addr 0F");
    check(serverLo.isUnicast() && serverLo.isServer() && !serverLo.isConsole(), "addr 10");
    check(serverHi.isUnicast() && serverHi.isServer() && !serverHi.isConsole(), "addr 7E");
    check(!bcast.isUnicast() && bcast.isBroadcast() && !bcast.isServer() && !bcast.isConsole(), "addr 7F");
    check(!over.isUnicast() && !over.isConsole() && !over.isServer() && !over.isBroadcast(), "addr 80");
    check(!top.isUnicast() && !top.isConsole() && !top.isServer(), "addr FF");
    check(consoleLo.accepts(consoleLo) && consoleLo.accepts(bcast) && !consoleLo.accepts(serverLo), "accepts");
}

void testNcp()
{
    using smcp::proto::base::Header;
    using smcp::proto::base::Proto;
    using smcp::proto::ncp::Op;
    using NcpHeader = smcp::proto::ncp::Header;

    Header probeBase = baseOf(Proto::Ncp, 0x10, 0x00);
    NcpHeader probe{};
    probe.op = Op::Probe;
    uint8_t buf[16]{};
    const auto got = writeWith(buf, sizeof buf, [&](auto& s) {
        s.object(probeBase);
        s.object(probe);
    });
    const uint8_t exp[] = {0x08, 0x00, 0x00};
    checkPair(got, measureWith([&](auto& s) {
                  s.object(probeBase);
                  s.object(probe);
              }),
              smcp::proto::ncp::kFrameBits, "ncp probe");
    check(smcp::proto::CanLimits::dlc(got.bits) == 0u, "ncp probe dlc");
    expectBytes(buf, got.bytes, exp, "ncp probe");
    expectId(buf, 0x01000000u, "ncp probe id");
    readExact(buf, got.bytes, [&](auto& s) {
        Header base{};
        NcpHeader back{};
        s.object(base);
        s.object(back);
        check(base.route.src.v == 0x00 && base.route.dst.v == 0x10 && back.op == Op::Probe, "ncp probe read");
    }, "ncp probe done");

    Header occBase = baseOf(Proto::Ncp, 0x7F, 0x10);
    NcpHeader occ{};
    occ.op = Op::Occupied;
    uint8_t obuf[16]{};
    const auto ogot = writeWith(obuf, sizeof obuf, [&](auto& s) {
        s.object(occBase);
        s.object(occ);
    });
    const uint8_t oexp[] = {0x3F, 0x90, 0x04};
    checkPair(ogot, measureWith([&](auto& s) {
                  s.object(occBase);
                  s.object(occ);
              }),
              smcp::proto::ncp::kFrameBits, "ncp occupied");
    expectBytes(obuf, ogot.bytes, oexp, "ncp occupied");
    expectId(obuf, 0x07F20080u, "ncp occupied id");
    readExact(obuf, ogot.bytes, [&](auto& s) {
        Header base{};
        NcpHeader back{};
        s.object(base);
        s.object(back);
        check(base.route.dst.isBroadcast() && base.route.src.v == 0x10 && back.op == Op::Occupied, "ncp occupied read");
    }, "ncp occupied done");

    NcpHeader reserved{};
    reserved.op = Op{7};
    uint8_t rbuf[16]{};
    const auto rok = writeWith(rbuf, sizeof rbuf, [&](auto& s) {
        s.object(probeBase);
        s.object(reserved);
    });
    check(rok.err == bitsery::custom::msb::WriteError::NoError && rok.bits == smcp::proto::ncp::kFrameBits,
          "ncp op 7");

    NcpHeader bad{};
    bad.op = Op{8};
    const auto rejected = writeWith(rbuf, sizeof rbuf, [&](auto& s) {
        s.object(probeBase);
        s.object(bad);
    });
    check(rejected.err == bitsery::custom::msb::WriteError::InvalidValue && rejected.bits == Header::kBits,
          "ncp op 8");

    bitsery::custom::Reader cut{bitsery::custom::msb::InputAdapter<>{buf, 2}};
    Header cutBase{};
    NcpHeader cutPdu{};
    cut.object(cutBase);
    cut.object(cutPdu);
    check(cut.adapter().error() == bitsery::ReaderError::DataOverflow, "ncp short in");
}

void fillName(smcp::proto::Name& name, const void* text, size_t n)
{
    std::memset(name.text, 0, smcp::proto::kNodeNameLen);
    std::memcpy(name.text, text, n);
}

void setStreamBits(uint8_t* bytes, size_t start, size_t nbits, uint32_t value)
{
    for (size_t i = 0; i < nbits; ++i) {
        const size_t bitIndex = start + i;
        const unsigned bit = (value >> (nbits - 1u - i)) & 1u;
        const uint8_t mask = static_cast<uint8_t>(1u << (7u - (bitIndex % 8u)));
        if (bit != 0u) {
            bytes[bitIndex / 8u] = static_cast<uint8_t>(bytes[bitIndex / 8u] | mask);
        } else {
            bytes[bitIndex / 8u] = static_cast<uint8_t>(bytes[bitIndex / 8u] & static_cast<uint8_t>(~mask));
        }
    }
}

void testArp()
{
    using smcp::proto::Name;
    using smcp::proto::arp::Op;
    using ArpHeader = smcp::proto::arp::Header;
    using smcp::proto::base::Header;
    using smcp::proto::base::Proto;

    Header base = baseOf(Proto::Arp, 0x7F, 0x01);
    ArpHeader arp{};
    arp.op = Op::Rep;
    fillName(arp.name, "NODE0001", 8);
    uint8_t buf[16]{};
    const auto got = writeWith(buf, sizeof buf, [&](auto& s) {
        s.object(base);
        s.object(arp);
    });
    const uint8_t exp[] = {0x3F, 0x81, 0x20, 0x22, 0x72, 0x7A, 0x22, 0x29, 0x81, 0x81, 0x81, 0x88};
    checkPair(got, measureWith([&](auto& s) {
                  s.object(base);
                  s.object(arp);
              }),
              smcp::proto::arp::kFrameBits, "arp rep");
    check(smcp::proto::CanLimits::dlc(got.bits) == 8u, "arp dlc");
    check(smcp::proto::CanLimits::dataBits(got.bits) == Name::kBits, "arp data bits");
    expectBytes(buf, got.bytes, exp, "arp rep");
    expectId(buf, 0x07F02404u, "arp id");
    check(bitsAt(buf, smcp::proto::base::Header::kBits, 8) == static_cast<uint32_t>(Op::Rep), "arp op");
    check(bitsAt(buf, smcp::proto::base::Header::kBits + 8u, 2) == 0u, "arp rsv");
    bool nameInData = true;
    for (size_t i = 0; i < smcp::proto::kNodeNameLen; ++i) {
        nameInData = nameInData
            && bitsAt(buf, smcp::proto::CanLimits::kIdBits + i * 8u, 8) == static_cast<uint8_t>(arp.name.text[i]);
    }
    check(nameInData, "arp name in data");
    readExact(buf, got.bytes, [&](auto& s) {
        Header backBase{};
        ArpHeader back{};
        s.object(backBase);
        s.object(back);
        check(backBase.route.dst.isBroadcast() && backBase.route.src.v == 0x01 && back.op == Op::Rep, "arp read");
        check(std::memcmp(back.name.text, "NODE0001", 8) == 0, "arp name");
    }, "arp done");

    ArpHeader req{};
    req.op = Op::Req;
    fillName(req.name, "AB", 2);
    uint8_t sbuf[16]{};
    const auto sgot = writeWith(sbuf, sizeof sbuf, [&](auto& s) {
        s.object(base);
        s.object(req);
    });
    check(sgot.bits == smcp::proto::arp::kFrameBits, "arp short name bits");
    expectId(sbuf, 0x07F02400u, "arp req id");
    readExact(sbuf, sgot.bytes, [&](auto& s) {
        Header backBase{};
        ArpHeader back{};
        s.object(backBase);
        s.object(back);
        check(back.op == Op::Req, "arp req");
        check(back.name.text[0] == 'A' && back.name.text[1] == 'B', "arp short chars");
        bool tail = true;
        for (size_t i = 2; i < smcp::proto::kNodeNameLen; ++i) {
            tail = tail && back.name.text[i] == '\0';
        }
        check(tail, "arp short pad");
    }, "arp short done");

    ArpHeader fullHead{};
    fullHead.op = Op::Rep;
    fillName(fullHead.name, "ABCDEFGH", 8);
    uint8_t fbuf[16]{};
    writeWith(fbuf, sizeof fbuf, [&](auto& s) {
        s.object(base);
        s.object(fullHead);
    });
    readExact(fbuf, (smcp::proto::arp::kFrameBits + 7u) / 8u, [&](auto& s) {
        Header backBase{};
        ArpHeader back{};
        s.object(backBase);
        s.object(back);
        check(std::memcmp(back.name.text, "ABCDEFGH", 8) == 0 && back.name.text[7] == 'H', "arp full name");
    }, "arp full done");

    ArpHeader lower = fullHead;
    fillName(lower.name, "ABCDEFGh", 8);
    uint8_t lbuf[16]{};
    writeWith(lbuf, sizeof lbuf, [&](auto& s) {
        s.object(base);
        s.object(lower);
    });
    check(std::memcmp(fbuf, lbuf, sizeof fbuf) != 0, "arp case");
    check(msbToInt(fbuf, smcp::proto::CanLimits::kIdBits) == msbToInt(lbuf, smcp::proto::CanLimits::kIdBits),
          "arp id ignores name");
    check(msbToInt(fbuf, smcp::proto::CanLimits::kIdBits) == msbToInt(buf, smcp::proto::CanLimits::kIdBits),
          "arp id same rep");

    ArpHeader other{};
    other.op = Op{2};
    const auto otherOp = writeWith(sbuf, sizeof sbuf, [&](auto& s) { s.object(other); });
    check(otherOp.err == bitsery::custom::msb::WriteError::NoError && otherOp.bits == ArpHeader::kBits, "arp op 2");

    for (uint32_t rsv = 1; rsv <= 3u; ++rsv) {
        uint8_t bad[16]{};
        std::memcpy(bad, buf, got.bytes);
        setStreamBits(bad, smcp::proto::base::Header::kBits + ArpHeader::kOpBits, ArpHeader::kReservedBits, rsv);
        Header backBase{};
        ArpHeader back{};
        readExact(bad, got.bytes, [&](auto& s) {
            s.object(backBase);
            s.object(back);
        }, "arp rsv read");
        check(back.op == Op::Rep && std::memcmp(back.name.text, arp.name.text, 8) == 0, "arp rsv fields");
        uint8_t again[16]{};
        const auto rewritten = writeWith(again, sizeof again, [&](auto& s) {
            s.object(backBase);
            s.object(back);
        });
        check(rewritten.bits == got.bits, "arp rsv rewrite");
        check(bitsAt(again, smcp::proto::base::Header::kBits + ArpHeader::kOpBits, ArpHeader::kReservedBits) == 0u,
              "arp rsv cleared");
        expectBytes(again, got.bytes, buf, "arp rsv rewrite bytes");
    }

    uint8_t tiny[11]{};
    const auto overflow = writeWith(tiny, sizeof tiny, [&](auto& s) {
        s.object(base);
        s.object(arp);
    });
    check(overflow.err == bitsery::custom::msb::WriteError::BufferOverflow, "arp short out");

    bitsery::custom::Reader cut{bitsery::custom::msb::InputAdapter<>{buf, 4}};
    Header cutBase{};
    ArpHeader cutHead{};
    cut.object(cutBase);
    cut.object(cutHead);
    check(cut.adapter().error() == bitsery::ReaderError::DataOverflow, "arp short in");
}

void testFault()
{
    using smcp::proto::Name;
    using smcp::proto::base::Header;
    using smcp::proto::base::Proto;
    using FaultHeader = smcp::proto::fault::Header;

    Header base = baseOf(Proto::Fault, 0x7F, 0x01);
    FaultHeader fault{};
    fault.detail = 0xAB;
    Name name{};
    fillName(name, "FAULT01", 7);
    uint8_t buf[16]{};
    const auto got = writeWith(buf, sizeof buf, [&](auto& s) {
        s.object(base);
        s.object(fault);
        s.object(name);
    });
    const uint8_t exp[] = {0x3F, 0x81, 0x55, 0x62, 0x32, 0x0A, 0xAA, 0x62, 0xA1, 0x81, 0x88, 0x00};
    checkPair(got, measureWith([&](auto& s) {
                  s.object(base);
                  s.object(fault);
                  s.object(name);
              }),
              smcp::proto::fault::kFrameBits, "fault");
    check(smcp::proto::CanLimits::dlc(got.bits) == 8u, "fault dlc");
    check(smcp::proto::CanLimits::dataBits(got.bits) == Name::kBits, "fault data bits");
    expectBytes(buf, got.bytes, exp, "fault");
    expectId(buf, 0x07F02AACu, "fault id");
    check(bitsAt(buf, smcp::proto::base::Header::kBits, 8) == 0xABu, "fault detail");
    check(bitsAt(buf, smcp::proto::base::Header::kBits + 8u, 2) == 0u, "fault rsv");
    bool nameInData = true;
    for (size_t i = 0; i < smcp::proto::kNodeNameLen; ++i) {
        nameInData = nameInData
            && bitsAt(buf, smcp::proto::CanLimits::kIdBits + i * 8u, 8) == static_cast<uint8_t>(name.text[i]);
    }
    check(nameInData, "fault name in data");
    readExact(buf, got.bytes, [&](auto& s) {
        Header backBase{};
        FaultHeader back{};
        Name backName{};
        s.object(backBase);
        s.object(back);
        s.object(backName);
        check(backBase.proto == Proto::Fault && back.detail == 0xAB, "fault read");
        check(std::memcmp(backName.text, "FAULT01", 7) == 0 && backName.text[7] == '\0', "fault name");
    }, "fault done");

    Name other{};
    fillName(other, "FAULT02", 7);
    uint8_t obuf[16]{};
    writeWith(obuf, sizeof obuf, [&](auto& s) {
        s.object(base);
        s.object(fault);
        s.object(other);
    });
    check(msbToInt(buf, smcp::proto::CanLimits::kIdBits) == msbToInt(obuf, smcp::proto::CanLimits::kIdBits),
          "fault id ignores name");
    check(std::memcmp(buf, obuf, got.bytes) != 0, "fault name changes data");

    for (uint32_t rsv = 1; rsv <= 3u; ++rsv) {
        uint8_t bad[16]{};
        std::memcpy(bad, buf, got.bytes);
        setStreamBits(bad, smcp::proto::base::Header::kBits + FaultHeader::kDetailBits, FaultHeader::kReservedBits, rsv);
        Header backBase{};
        FaultHeader back{};
        Name backName{};
        readExact(bad, got.bytes, [&](auto& s) {
            s.object(backBase);
            s.object(back);
            s.object(backName);
        }, "fault rsv read");
        check(back.detail == 0xAB && std::memcmp(backName.text, name.text, 8) == 0, "fault rsv fields");
        uint8_t again[16]{};
        const auto rewritten = writeWith(again, sizeof again, [&](auto& s) {
            s.object(backBase);
            s.object(back);
            s.object(backName);
        });
        check(rewritten.bits == got.bits, "fault rsv rewrite");
        check(bitsAt(again, smcp::proto::base::Header::kBits + FaultHeader::kDetailBits, FaultHeader::kReservedBits) == 0u,
              "fault rsv cleared");
        expectBytes(again, got.bytes, buf, "fault rsv rewrite bytes");
    }

    bitsery::custom::Reader cut{bitsery::custom::msb::InputAdapter<>{buf, 3}};
    Header cutBase{};
    FaultHeader cutHead{};
    Name cutName{};
    cut.object(cutBase);
    cut.object(cutHead);
    cut.object(cutName);
    check(cut.adapter().error() == bitsery::ReaderError::DataOverflow, "fault short in");
}

void testHeartBeat()
{
    using BaseHeader = smcp::proto::base::Header;
    using smcp::proto::base::Proto;
    using smcp::proto::hb::Conn;
    using smcp::proto::hb::Connect;
    using HbHeader = smcp::proto::hb::Header;
    using smcp::proto::hb::Op;
    using smcp::proto::hb::Ping;

    check(smcp::proto::hb::kDefaultPeriodMs == 25u && smcp::proto::hb::kMissLimit == 3u, "hb period");

    BaseHeader toSlave = baseOf(Proto::HeartBeat, 0x10, 0x01);
    BaseHeader toMaster = toSlave;
    toMaster.route = toSlave.route.reverse();
    HbHeader connectHead{};
    connectHead.op = Op::Connect;
    Connect connect{};
    connect.conn.conn = 7;
    connect.periodMs = 25;
    uint8_t buf[16]{};
    const auto got = writeWith(buf, sizeof buf, [&](auto& s) {
        s.object(toSlave);
        s.object(connectHead);
        s.object(connect);
    });
    const uint8_t exp[] = {0x08, 0x01, 0x60, 0x00, 0x38, 0x00, 0xC8};
    checkPair(got, measureWith([&](auto& s) {
                  s.object(toSlave);
                  s.object(connectHead);
                  s.object(connect);
              }),
              smcp::proto::hb::kConnectFrameBits, "hb connect");
    check(smcp::proto::CanLimits::dlc(got.bits) == 3u, "hb connect dlc");
    expectBytes(buf, got.bytes, exp, "hb connect");
    expectId(buf, 0x01002C00u, "hb connect id");
    check(bitsAt(buf, BaseHeader::kBits, HbHeader::kOpBits) == static_cast<uint32_t>(Op::Connect), "hb op");
    check(bitsAt(buf, BaseHeader::kBits + HbHeader::kOpBits, HbHeader::kReservedBits) == 0u, "hb rsv");
    check(bitsAt(buf, smcp::proto::CanLimits::kIdBits, 8) == 0x07u, "hb conn lo");
    check(bitsAt(buf, smcp::proto::CanLimits::kIdBits + 8u, 8) == 0x00u, "hb conn hi");
    check(bitsAt(buf, smcp::proto::CanLimits::kIdBits + 16u, 8) == 25u, "hb period");
    readExact(buf, got.bytes, [&](auto& s) {
        BaseHeader base{};
        HbHeader backHead{};
        Connect back{};
        s.object(base);
        s.object(backHead);
        s.object(back);
        check(backHead.op == Op::Connect && back.conn.conn == 7 && back.periodMs == 25, "hb connect read");
    }, "hb connect done");

    check(toMaster.route.dst == toSlave.route.src && toMaster.route.src == toSlave.route.dst, "hb reverse");
    HbHeader pongHead{};
    pongHead.op = Op::Pong;
    Ping pong{};
    pong.conn.conn = 7;
    pong.seq = 9;
    uint8_t pbuf[16]{};
    const auto pgot = writeWith(pbuf, sizeof pbuf, [&](auto& s) {
        s.object(toMaster);
        s.object(pongHead);
        s.object(pong);
    });
    const uint8_t pexp[] = {0x00, 0x90, 0x70, 0x00, 0x38, 0x00, 0x48};
    checkPair(pgot, measureWith([&](auto& s) {
                  s.object(toMaster);
                  s.object(pongHead);
                  s.object(pong);
              }),
              smcp::proto::hb::kPingFrameBits, "hb pong");
    check(smcp::proto::CanLimits::dlc(pgot.bits) == 3u, "hb pong dlc");
    expectBytes(pbuf, pgot.bytes, pexp, "hb pong");
    expectId(pbuf, 0x00120E00u, "hb pong id");
    check(bitsAt(pbuf, smcp::proto::CanLimits::kIdBits, 8) == 0x07u, "hb pong conn lo");
    check(bitsAt(pbuf, smcp::proto::CanLimits::kIdBits + 8u, 8) == 0x00u, "hb pong conn hi");
    check(bitsAt(pbuf, smcp::proto::CanLimits::kIdBits + 16u, 8) == 9u, "hb pong seq");
    readExact(pbuf, pgot.bytes, [&](auto& s) {
        BaseHeader base{};
        HbHeader backHead{};
        Ping back{};
        s.object(base);
        s.object(backHead);
        s.object(back);
        check(backHead.op == Op::Pong && back.conn.conn == 7 && back.seq == 9, "hb pong read");
    }, "hb pong done");

    HbHeader pingHead{};
    pingHead.op = Op::Ping;
    Ping ping{};
    ping.conn.conn = 7;
    ping.seq = 9;
    uint8_t ibuf[16]{};
    const auto igot = writeWith(ibuf, sizeof ibuf, [&](auto& s) {
        s.object(toSlave);
        s.object(pingHead);
        s.object(ping);
    });
    const uint8_t iexp[] = {0x08, 0x01, 0x6C, 0x00, 0x38, 0x00, 0x48};
    checkPair(igot, measureWith([&](auto& s) {
                  s.object(toSlave);
                  s.object(pingHead);
                  s.object(ping);
              }),
              smcp::proto::hb::kPingFrameBits, "hb ping");
    expectBytes(ibuf, igot.bytes, iexp, "hb ping");
    expectId(ibuf, 0x01002D80u, "hb ping id");

    HbHeader busyHead{};
    busyHead.op = Op::Busy;
    Conn busy{};
    busy.conn = 7;
    uint8_t bbuf[16]{};
    const auto bgot = writeWith(bbuf, sizeof bbuf, [&](auto& s) {
        s.object(toMaster);
        s.object(busyHead);
        s.object(busy);
    });
    const uint8_t bexp[] = {0x00, 0x90, 0x68, 0x00, 0x38, 0x00};
    checkPair(bgot, measureWith([&](auto& s) {
                  s.object(toMaster);
                  s.object(busyHead);
                  s.object(busy);
              }),
              smcp::proto::hb::kConnFrameBits, "hb busy");
    check(smcp::proto::CanLimits::dlc(bgot.bits) == 2u, "hb busy dlc");
    expectBytes(bbuf, bgot.bytes, bexp, "hb busy");
    expectId(bbuf, 0x00120D00u, "hb busy id");
    readExact(bbuf, bgot.bytes, [&](auto& s) {
        BaseHeader base{};
        HbHeader backHead{};
        Conn back{};
        s.object(base);
        s.object(backHead);
        s.object(back);
        check(backHead.op == Op::Busy && back.conn == 7, "hb busy read");
    }, "hb busy done");

    auto roundConn = [&](Op op, BaseHeader hdr, const uint8_t* exp, size_t n, uint32_t id, const char* what) {
        HbHeader head{};
        head.op = op;
        Conn body{};
        body.conn = 4;
        uint8_t local[16]{};
        const auto w = writeWith(local, sizeof local, [&](auto& s) {
            s.object(hdr);
            s.object(head);
            s.object(body);
        });
        check(w.bits == smcp::proto::hb::kConnFrameBits && smcp::proto::CanLimits::dlc(w.bits) == 2u, what);
        expectBytes(local, n, exp, what);
        expectId(local, id, what);
        readExact(local, w.bytes, [&](auto& s) {
            BaseHeader base{};
            HbHeader backHead{};
            Conn back{};
            s.object(base);
            s.object(backHead);
            s.object(back);
            check(backHead.op == op && back.conn == 4, what);
        }, what);
    };
    const uint8_t cack[] = {0x00, 0x90, 0x64, 0x00, 0x20, 0x00};
    const uint8_t disc[] = {0x08, 0x01, 0x74, 0x00, 0x20, 0x00};
    const uint8_t dack[] = {0x00, 0x90, 0x78, 0x00, 0x20, 0x00};
    roundConn(Op::ConnectAck, toMaster, cack, 6, 0x00120C80u, "hb cack");
    roundConn(Op::Disconnect, toSlave, disc, 6, 0x01002E80u, "hb disc");
    roundConn(Op::DisconnectAck, toMaster, dack, 6, 0x00120F00u, "hb dack");

    Connect changed = connect;
    changed.conn.conn = 65535;
    changed.periodMs = 1;
    uint8_t cbuf[16]{};
    const auto cgot = writeWith(cbuf, sizeof cbuf, [&](auto& s) {
        s.object(toSlave);
        s.object(connectHead);
        s.object(changed);
    });
    check(cgot.bits == smcp::proto::hb::kConnectFrameBits, "hb connect other");
    check(msbToInt(cbuf, smcp::proto::CanLimits::kIdBits) == msbToInt(buf, smcp::proto::CanLimits::kIdBits),
          "hb id ignores payload");
    check(std::memcmp(cbuf, buf, got.bytes) != 0, "hb payload changes");

    Ping otherPing = ping;
    otherPing.conn.conn = 1;
    otherPing.seq = 2;
    uint8_t qbuf[16]{};
    writeWith(qbuf, sizeof qbuf, [&](auto& s) {
        s.object(toSlave);
        s.object(pingHead);
        s.object(otherPing);
    });
    check(msbToInt(qbuf, smcp::proto::CanLimits::kIdBits) == msbToInt(ibuf, smcp::proto::CanLimits::kIdBits),
          "hb ping id ignores payload");

    const uint16_t edges[] = {0u, 255u, 256u, 65535u};
    const uint8_t edgeLo[] = {0x00u, 0xFFu, 0x00u, 0xFFu};
    const uint8_t edgeHi[] = {0x00u, 0x00u, 0x01u, 0xFFu};
    for (size_t i = 0; i < 4u; ++i) {
        Conn body{};
        body.conn = edges[i];
        uint8_t alone[4]{};
        const auto aloneGot = writeWith(alone, sizeof alone, [&](auto& s) { s.object(body); });
        const uint8_t aloneExp[] = {edgeLo[i], edgeHi[i]};
        check(aloneGot.bits == Conn::kBits, "hb conn alone");
        expectBytes(alone, 2, aloneExp, "hb conn le");
        uint8_t edge[16]{};
        const auto edgeGot = writeWith(edge, sizeof edge, [&](auto& s) {
            s.object(toMaster);
            s.object(busyHead);
            s.object(body);
        });
        check(edgeGot.bits == smcp::proto::hb::kConnFrameBits && smcp::proto::CanLimits::dlc(edgeGot.bits) == 2u,
              "hb conn edge");
        expectId(edge, 0x00120D00u, "hb conn edge id");
        check(bitsAt(edge, smcp::proto::CanLimits::kIdBits, 8) == edgeLo[i], "hb conn edge lo");
        check(bitsAt(edge, smcp::proto::CanLimits::kIdBits + 8u, 8) == edgeHi[i], "hb conn edge hi");
        readExact(edge, edgeGot.bytes, [&](auto& s) {
            BaseHeader base{};
            HbHeader backHead{};
            Conn back{};
            s.object(base);
            s.object(backHead);
            s.object(back);
            check(back.conn == edges[i] && backHead.op == Op::Busy, "hb conn edge read");
        }, "hb conn edge done");
    }

    const uint32_t dirtyReserved[] = {1u, 127u};
    for (uint32_t rsv : dirtyReserved) {
        uint8_t bad[16]{};
        std::memcpy(bad, buf, got.bytes);
        setStreamBits(bad, BaseHeader::kBits + HbHeader::kOpBits, HbHeader::kReservedBits, rsv);
        BaseHeader backBase{};
        HbHeader backHead{};
        Connect back{};
        readExact(bad, got.bytes, [&](auto& s) {
            s.object(backBase);
            s.object(backHead);
            s.object(back);
        }, "hb rsv read");
        check(backHead.op == Op::Connect && back.conn.conn == 7 && back.periodMs == 25, "hb rsv fields");
        uint8_t again[16]{};
        const auto rewritten = writeWith(again, sizeof again, [&](auto& s) {
            s.object(backBase);
            s.object(backHead);
            s.object(back);
        });
        check(rewritten.bits == got.bits, "hb rsv rewrite");
        check(bitsAt(again, BaseHeader::kBits + HbHeader::kOpBits, HbHeader::kReservedBits) == 0u, "hb rsv cleared");
        expectBytes(again, got.bytes, buf, "hb rsv rewrite bytes");
    }

    HbHeader reserved{};
    reserved.op = Op{7};
    uint8_t rbuf[16]{};
    const auto rok = writeWith(rbuf, sizeof rbuf, [&](auto& s) {
        s.object(toSlave);
        s.object(reserved);
    });
    const uint8_t rexp[] = {0x08, 0x01, 0x7C, 0x00};
    check(rok.err == bitsery::custom::msb::WriteError::NoError && rok.bits == smcp::proto::hb::kReservedFrameBits,
          "hb op 7");
    expectBytes(rbuf, rok.bytes, rexp, "hb op 7");
    expectId(rbuf, 0x01002F80u, "hb op 7 id");

    HbHeader bad{};
    bad.op = Op{8};
    const auto rejected = writeWith(rbuf, sizeof rbuf, [&](auto& s) {
        s.object(toSlave);
        s.object(bad);
    });
    check(rejected.err == bitsery::custom::msb::WriteError::InvalidValue && rejected.bits == BaseHeader::kBits,
          "hb op 8");

    uint8_t tiny[4]{};
    const auto overflow = writeWith(tiny, sizeof tiny, [&](auto& s) {
        s.object(toSlave);
        s.object(connectHead);
        s.object(connect);
    });
    check(overflow.err == bitsery::custom::msb::WriteError::BufferOverflow, "hb short out");

    bitsery::custom::Reader cut{bitsery::custom::msb::InputAdapter<>{buf, 4}};
    BaseHeader cutBase{};
    HbHeader cutHead{};
    Connect cutConnect{};
    cut.object(cutBase);
    cut.object(cutHead);
    cut.object(cutConnect);
    check(cut.adapter().error() == bitsery::ReaderError::DataOverflow, "hb short in");
}

void testMessage()
{
    using BaseHeader = smcp::proto::base::Header;
    using smcp::proto::base::Proto;
    using smcp::proto::msg::CtrlId;
    using MsgHeader = smcp::proto::msg::Header;
    using smcp::proto::msg::kTxnMax;
    using smcp::proto::msg::Nack;
    using smcp::proto::msg::Type;
    namespace ack = smcp::proto::msg::ack;
    namespace seg = smcp::proto::msg::seg;

    BaseHeader base = baseOf(Proto::Message, 0x10, 0x01);
    MsgHeader msg{};
    msg.txn = 0x15;
    msg.type = Type::CtrlMsg;
    msg.id = static_cast<uint8_t>(CtrlId::Ack);
    ack::Header ackType{};
    ack::Ack ackBody{};
    uint8_t buf[16]{};
    const auto got = writeWith(buf, sizeof buf, [&](auto& s) {
        s.object(base);
        s.object(msg);
        s.object(ackType);
        s.object(ackBody);
    });
    const uint8_t exp[] = {0x08, 0x01, 0x8A, 0x80, 0x00};
    checkPair(got, measureWith([&](auto& s) {
                  s.object(base);
                  s.object(msg);
                  s.object(ackType);
                  s.object(ackBody);
              }),
              smcp::proto::msg::kAckFrameBits, "ack");
    check(smcp::proto::CanLimits::dlc(got.bits) == 1u, "ack dlc");
    expectBytes(buf, got.bytes, exp, "ack");
    expectId(buf, 0x01003150u, "ack id");
    check(bitsAt(buf, smcp::proto::CanLimits::kIdBits, 8) == static_cast<uint32_t>(ack::Type::Ack), "ack type byte");
    readExact(buf, got.bytes, [&](auto& s) {
        BaseHeader backBase{};
        MsgHeader backMsg{};
        ack::Header backType{};
        ack::Ack back{};
        s.object(backBase);
        s.object(backMsg);
        s.object(backType);
        s.object(back);
        check(backMsg.txn == 0x15 && backMsg.type == Type::CtrlMsg && backMsg.id == 0, "ack read");
        check(backType.type == ack::Type::Ack, "ack kind");
    }, "ack done");

    msg.id = static_cast<uint8_t>(CtrlId::Nack);
    Nack nack{};
    nack.error = Nack::Error::Timeout;
    const Nack::Error errors[] = {
        Nack::Error::NotSupported,
        Nack::Error::Busy,
        Nack::Error::Timeout,
        Nack::Error::Overflow,
        Nack::Error::Crc,
        Nack::Error::Protocol,
        Nack::Error::Aborted,
    };
    for (Nack::Error code : errors) {
        nack.error = code;
        uint8_t nbuf[16]{};
        const auto ngot = writeWith(nbuf, sizeof nbuf, [&](auto& s) {
            s.object(base);
            s.object(msg);
            s.object(nack);
        });
        check(ngot.err == bitsery::custom::msb::WriteError::NoError && ngot.bits == smcp::proto::msg::kNackFrameBits,
              "nack bits");
        check(smcp::proto::CanLimits::dlc(ngot.bits) == 1u, "nack dlc");
        expectId(nbuf, 0x01003151u, "nack id");
        check(bitsAt(nbuf, smcp::proto::CanLimits::kIdBits, 8) == static_cast<uint32_t>(code), "nack code");
        readExact(nbuf, ngot.bytes, [&](auto& s) {
            BaseHeader backBase{};
            MsgHeader backMsg{};
            Nack back{};
            s.object(backBase);
            s.object(backMsg);
            s.object(back);
            check(back.error == code && backMsg.id == static_cast<uint8_t>(CtrlId::Nack), "nack read");
        }, "nack done");
    }
    nack.error = Nack::Error::Timeout;
    uint8_t nbuf[16]{};
    const auto ngot = writeWith(nbuf, sizeof nbuf, [&](auto& s) {
        s.object(base);
        s.object(msg);
        s.object(nack);
    });
    const uint8_t nexp[] = {0x08, 0x01, 0x8A, 0x88, 0x18};
    expectBytes(nbuf, ngot.bytes, nexp, "nack timeout");
    nack.error = Nack::Error::Aborted;
    const auto aborted = writeWith(nbuf, sizeof nbuf, [&](auto& s) {
        s.object(base);
        s.object(msg);
        s.object(nack);
    });
    const uint8_t aerr[] = {0x08, 0x01, 0x8A, 0x88, 0x38};
    check(aborted.bits == smcp::proto::msg::kNackFrameBits, "nack aborted bits");
    expectBytes(nbuf, aborted.bytes, aerr, "nack aborted");
    nack.error = Nack::Error{0};
    uint8_t zbuf[16]{};
    const auto reservedError = writeWith(zbuf, sizeof zbuf, [&](auto& s) { s.object(nack); });
    check(reservedError.bits == Nack::kBits && bitsAt(zbuf, 0, 8) == 0u, "nack zero");
    readExact(zbuf, reservedError.bytes, [&](auto& s) {
        Nack back{};
        s.object(back);
        check(back.error == Nack::Error{0}, "nack zero read");
    }, "nack zero done");

    msg.id = static_cast<uint8_t>(CtrlId::Ack);
    ackType.type = ack::Type::SegAck;
    ack::SegAck window{};
    window.nextSeg = 4;
    window.windowSize = 3;
    uint8_t wbuf[16]{};
    const auto wgot = writeWith(wbuf, sizeof wbuf, [&](auto& s) {
        s.object(base);
        s.object(msg);
        s.object(ackType);
        s.object(window);
    });
    const uint8_t wexp[] = {0x08, 0x01, 0x8A, 0x80, 0x08, 0x20, 0x00, 0x18, 0x00};
    check(wgot.bits == smcp::proto::msg::kSegAckFrameBits && smcp::proto::CanLimits::dlc(wgot.bits) == 5u, "segack");
    expectBytes(wbuf, wgot.bytes, wexp, "segack");
    expectId(wbuf, 0x01003150u, "segack id");
    check(bitsAt(wbuf, smcp::proto::CanLimits::kIdBits, 8) == static_cast<uint32_t>(ack::Type::SegAck), "segack type");
    readExact(wbuf, wgot.bytes, [&](auto& s) {
        BaseHeader backBase{};
        MsgHeader backMsg{};
        ack::Header backType{};
        ack::SegAck back{};
        s.object(backBase);
        s.object(backMsg);
        s.object(backType);
        s.object(back);
        check(backType.type == ack::Type::SegAck && back.nextSeg == 4 && back.windowSize == 3, "segack read");
        check(backMsg.id == static_cast<uint8_t>(ack::Header::kId), "segack ctrl");
    }, "segack done");

    window.windowSize = 0;
    uint8_t zwin[16]{};
    const auto zgot = writeWith(zwin, sizeof zwin, [&](auto& s) {
        s.object(base);
        s.object(msg);
        s.object(ackType);
        s.object(window);
    });
    const uint8_t zexp[] = {0x08, 0x01, 0x8A, 0x80, 0x08, 0x20, 0x00, 0x00, 0x00};
    check(zgot.bits == smcp::proto::msg::kSegAckFrameBits, "segack zero");
    expectBytes(zwin, zgot.bytes, zexp, "segack zero");
    readExact(zwin, zgot.bytes, [&](auto& s) {
        BaseHeader backBase{};
        MsgHeader backMsg{};
        ack::Header backType{};
        ack::SegAck back{};
        s.object(backBase);
        s.object(backMsg);
        s.object(backType);
        s.object(back);
        check(back.windowSize == 0 && back.nextSeg == 4 && backType.type == ack::Type::SegAck, "segack zero read");
    }, "segack zero done");

    window.nextSeg = 2;
    window.windowSize = 8;
    uint8_t wide[16]{};
    const auto wideGot = writeWith(wide, sizeof wide, [&](auto& s) {
        s.object(base);
        s.object(msg);
        s.object(ackType);
        s.object(window);
    });
    const uint8_t wideExp[] = {0x08, 0x01, 0x8A, 0x80, 0x08, 0x10, 0x00, 0x40, 0x00};
    expectBytes(wide, wideGot.bytes, wideExp, "segack 2/8");
    ackType.type = ack::Type{2};
    uint8_t reservedType[4]{};
    const auto typeGot = writeWith(reservedType, sizeof reservedType, [&](auto& s) { s.object(ackType); });
    check(typeGot.bits == ack::Header::kBits && reservedType[0] == 2u, "ack type 2");

    for (uint8_t id = 0; id <= MsgHeader::kIdMax; ++id) {
        MsgHeader sample{};
        sample.txn = 0x15;
        sample.type = Type::CtrlMsg;
        sample.id = id;
        uint8_t ibuf[8]{};
        const auto igot = writeWith(ibuf, sizeof ibuf, [&](auto& s) {
            s.object(base);
            s.object(sample);
        });
        check(igot.bits == smcp::proto::msg::kPrefixBits, "id bits");
        expectId(ibuf, 0x01003150u | id, "id value");
    }

    MsgHeader app{};
    app.txn = kTxnMax;
    app.type = Type::AppMsg;
    app.id = 0;
    uint8_t abuf[16]{};
    const auto agot = writeWith(abuf, sizeof abuf, [&](auto& s) {
        s.object(base);
        s.object(app);
    });
    const uint8_t aexp[] = {0x08, 0x01, 0x9F, 0xC0};
    check(agot.bits == smcp::proto::msg::kPrefixBits, "app");
    expectBytes(abuf, agot.bytes, aexp, "app");
    expectId(abuf, 0x010033F8u, "app id");
    app.id = 5;
    const auto appId = writeWith(abuf, sizeof abuf, [&](auto& s) {
        s.object(base);
        s.object(app);
    });
    const uint8_t appExp[] = {0x08, 0x01, 0x9F, 0xE8};
    check(appId.bits == smcp::proto::msg::kPrefixBits, "app id 5");
    expectBytes(abuf, appId.bytes, appExp, "app id 5");
    expectId(abuf, 0x010033FDu, "app id 5 can");
    readExact(abuf, appId.bytes, [&](auto& s) {
        BaseHeader backBase{};
        MsgHeader backMsg{};
        s.object(backBase);
        s.object(backMsg);
        check(backMsg.type == Type::AppMsg && backMsg.id == 5 && backMsg.txn == kTxnMax, "app read");
    }, "app done");

    MsgHeader top{};
    top.txn = kTxnMax;
    top.type = Type::CtrlMsg;
    top.id = 7;
    uint8_t tbuf[16]{};
    const auto tgot = writeWith(tbuf, sizeof tbuf, [&](auto& s) {
        s.object(base);
        s.object(top);
    });
    const uint8_t texp[] = {0x08, 0x01, 0x9F, 0xB8};
    check(tgot.bits == smcp::proto::msg::kPrefixBits, "ctrl 7");
    expectBytes(tbuf, tgot.bytes, texp, "ctrl 7");
    expectId(tbuf, 0x010033F7u, "ctrl 7 id");
    readExact(tbuf, tgot.bytes, [&](auto& s) {
        BaseHeader backBase{};
        MsgHeader backMsg{};
        s.object(backBase);
        s.object(backMsg);
        check(backMsg.id == 7 && backMsg.txn == 0x3F && backMsg.type == Type::CtrlMsg, "ctrl 7 read");
    }, "ctrl 7 done");

    top.id = 8;
    const auto badId = writeWith(tbuf, sizeof tbuf, [&](auto& s) {
        s.object(base);
        s.object(top);
    });
    check(badId.err == bitsery::custom::msb::WriteError::InvalidValue && badId.bits == 26u, "id 8");

    MsgHeader badType{};
    badType.type = Type{2};
    const auto bad = writeWith(buf, sizeof buf, [&](auto& s) {
        s.object(base);
        s.object(badType);
    });
    check(bad.err == bitsery::custom::msb::WriteError::InvalidValue && bad.bits == 25u, "type 2");

    MsgHeader badTxn{};
    badTxn.txn = 64;
    const auto badN = writeWith(buf, sizeof buf, [&](auto& s) {
        s.object(base);
        s.object(badTxn);
    });
    check(badN.err == bitsery::custom::msb::WriteError::InvalidValue && badN.bits == smcp::proto::base::Header::kBits,
          "txn 64");

    uint8_t tiny[3]{};
    const auto overflow = writeWith(tiny, sizeof tiny, [&](auto& s) {
        s.object(base);
        s.object(msg);
    });
    check(overflow.err == bitsery::custom::msb::WriteError::BufferOverflow && overflow.bits != 29u, "msg short out");

    bitsery::custom::Reader cutAck{bitsery::custom::msb::InputAdapter<>{buf, 4}};
    BaseHeader cutAckBase{};
    MsgHeader cutAckMsg{};
    ack::Header cutAckType{};
    cutAck.object(cutAckBase);
    cutAck.object(cutAckMsg);
    cutAck.object(cutAckType);
    check(cutAck.adapter().error() == bitsery::ReaderError::DataOverflow, "ack short in");

    msg.id = static_cast<uint8_t>(CtrlId::Seg);
    seg::Header segHdr{};
    segHdr.seg = 1;
    seg::Data data{};
    const uint8_t raw[] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    std::memcpy(data.data, raw, sizeof raw);
    uint8_t dbuf[16]{};
    const auto dgot = writeWith(dbuf, sizeof dbuf, [&](auto& s) {
        s.object(base);
        s.object(msg);
        s.object(segHdr);
        s.object(data);
    });
    const uint8_t dexp[] = {0x08, 0x01, 0x8A, 0x90, 0x08, 0x00, 0x89, 0x11, 0x9A, 0x22, 0xAB, 0x30};
    check(dgot.bits == seg::kDataFrameBits && smcp::proto::CanLimits::dlc(dgot.bits) == 8u, "seg data");
    expectBytes(dbuf, dgot.bytes, dexp, "seg data");
    expectId(dbuf, 0x01003152u, "seg data id");
    readExact(dbuf, dgot.bytes, [&](auto& s) {
        BaseHeader backBase{};
        MsgHeader backMsg{};
        seg::Header backSeg{};
        seg::Data back{};
        s.object(backBase);
        s.object(backMsg);
        s.object(backSeg);
        s.object(back);
        check(backSeg.seg == 1 && !backSeg.isBegin() && !backSeg.isEnd(), "seg index");
        check(std::memcmp(back.data, raw, 6) == 0, "seg payload");
    }, "seg data done");

    uint8_t alone[8]{};
    const auto aloneGot = writeWith(alone, sizeof alone, [&](auto& s) { s.object(data); });
    check(aloneGot.bits == 48u && aloneGot.bytes == 6u, "seg data alone");
    expectBytes(alone, 6, raw, "seg data alone");

    MsgHeader beginMsg{};
    beginMsg.txn = 0;
    beginMsg.type = Type::CtrlMsg;
    beginMsg.id = static_cast<uint8_t>(CtrlId::Seg);
    seg::Header beginSeg{};
    seg::Begin begin{};
    begin.size = 4;
    uint8_t bbuf[16]{};
    const auto bgot = writeWith(bbuf, sizeof bbuf, [&](auto& s) {
        s.object(base);
        s.object(beginMsg);
        s.object(beginSeg);
        s.object(begin);
    });
    const uint8_t bexp[] = {0x08, 0x01, 0x80, 0x10, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00};
    check(bgot.bits == seg::kBeginFrameBits && smcp::proto::CanLimits::dlc(bgot.bits) == 6u, "seg begin");
    expectBytes(bbuf, bgot.bytes, bexp, "seg begin");
    expectId(bbuf, 0x01003002u, "seg begin id");
    readExact(bbuf, bgot.bytes, [&](auto& s) {
        BaseHeader backBase{};
        MsgHeader backMsg{};
        seg::Header backSeg{};
        seg::Begin back{};
        s.object(backBase);
        s.object(backMsg);
        s.object(backSeg);
        s.object(back);
        check(backSeg.isBegin() && back.size == 4u && backMsg.txn == 0, "seg begin read");
    }, "seg begin done");

    begin.size = seg::kMessageSizeMax;
    uint8_t mbuf[16]{};
    const auto mgot = writeWith(mbuf, sizeof mbuf, [&](auto& s) {
        s.object(base);
        s.object(beginMsg);
        s.object(beginSeg);
        s.object(begin);
    });
    check(mgot.bits == seg::kBeginFrameBits, "seg begin max");
    readExact(mbuf, mgot.bytes, [&](auto& s) {
        BaseHeader backBase{};
        MsgHeader backMsg{};
        seg::Header backSeg{};
        seg::Begin back{};
        s.object(backBase);
        s.object(backMsg);
        s.object(backSeg);
        s.object(back);
        check(back.size == seg::kMessageSizeMax, "seg begin max read");
    }, "seg begin max done");

    seg::Header endSeg{};
    endSeg.seg = seg::Header::kEnd;
    seg::End end{};
    end.crc = 0xA1B2C3D4u;
    uint8_t ebuf[16]{};
    const auto egot = writeWith(ebuf, sizeof ebuf, [&](auto& s) {
        s.object(base);
        s.object(msg);
        s.object(endSeg);
        s.object(end);
    });
    const uint8_t eexp[] = {0x08, 0x01, 0x8A, 0x97, 0xFF, 0xFE, 0xA6, 0x1D, 0x95, 0x08};
    check(egot.bits == seg::kEndFrameBits && smcp::proto::CanLimits::dlc(egot.bits) == 6u, "seg end");
    expectBytes(ebuf, egot.bytes, eexp, "seg end");
    readExact(ebuf, egot.bytes, [&](auto& s) {
        BaseHeader backBase{};
        MsgHeader backMsg{};
        seg::Header backSeg{};
        seg::End back{};
        s.object(backBase);
        s.object(backMsg);
        s.object(backSeg);
        s.object(back);
        check(backSeg.isEnd() && back.crc == 0xA1B2C3D4u, "seg end read");
    }, "seg end done");

    uint8_t endAlone[8]{};
    const auto endBits = writeWith(endAlone, sizeof endAlone, [&](auto& s) { s.object(end); });
    check(endBits.bits == 32u, "seg end alone");

    bitsery::custom::Reader cut{bitsery::custom::msb::InputAdapter<>{bbuf, 4}};
    BaseHeader cutBase{};
    MsgHeader cutMsg{};
    seg::Header cutSeg{};
    seg::Begin cutBegin{};
    cut.object(cutBase);
    cut.object(cutMsg);
    cut.object(cutSeg);
    cut.object(cutBegin);
    check(cut.adapter().error() == bitsery::ReaderError::DataOverflow, "seg short in");
}

void testSegmentLengths()
{
    auto bitsOf = [](auto& obj) {
        const auto w = measureWith([&](auto& s) { s.object(obj); });
        check(w.err == bitsery::custom::msb::WriteError::NoError, "measure");
        return w.bits;
    };
    smcp::proto::base::Header base{};
    smcp::proto::ncp::Header ncp{};
    smcp::proto::arp::Header arp{};
    smcp::proto::fault::Header fault{};
    smcp::proto::Name nodeName{};
    smcp::proto::hb::Header hb{};
    smcp::proto::hb::Connect connect{};
    smcp::proto::hb::Conn conn{};
    smcp::proto::hb::Ping ping{};
    smcp::proto::msg::Header msg{};
    smcp::proto::msg::ack::Header ackHead{};
    smcp::proto::msg::ack::Ack ack{};
    smcp::proto::msg::ack::SegAck segAck{};
    smcp::proto::msg::Nack nack{};
    smcp::proto::msg::seg::Header seg{};
    smcp::proto::msg::seg::Begin begin{};
    smcp::proto::msg::seg::Data data{};
    smcp::proto::msg::seg::End end{};
    check(bitsOf(base) == smcp::proto::base::Header::kBits, "base bits");
    check(bitsOf(ncp) == smcp::proto::ncp::Header::kBits, "ncp bits");
    check(bitsOf(arp) == smcp::proto::arp::Header::kBits, "arp bits");
    check(bitsOf(fault) == smcp::proto::fault::Header::kBits, "fault bits");
    check(bitsOf(nodeName) == smcp::proto::Name::kBits, "name bits");
    const auto faultAll = measureWith([&](auto& s) {
        s.object(fault);
        s.object(nodeName);
    });
    check(faultAll.bits == smcp::proto::fault::kBits, "fault sum");
    check(bitsOf(hb) == smcp::proto::hb::Header::kBits, "hb head bits");
    check(bitsOf(connect) == smcp::proto::hb::Connect::kBits, "hb connect bits");
    check(bitsOf(conn) == smcp::proto::hb::Conn::kBits, "hb conn bits");
    check(bitsOf(ping) == smcp::proto::hb::Ping::kBits, "hb ping bits");
    const auto connectAll = measureWith([&](auto& s) {
        smcp::proto::hb::Header head{};
        s.object(head);
        s.object(connect);
    });
    const auto connAll = measureWith([&](auto& s) {
        smcp::proto::hb::Header head{};
        head.op = smcp::proto::hb::Op::Busy;
        s.object(head);
        s.object(conn);
    });
    const auto pingAll = measureWith([&](auto& s) {
        smcp::proto::hb::Header head{};
        head.op = smcp::proto::hb::Op::Ping;
        s.object(head);
        s.object(ping);
    });
    check(connectAll.bits == smcp::proto::hb::kConnectBodyBits, "hb connect sum");
    check(connAll.bits == smcp::proto::hb::kConnBodyBits, "hb conn sum");
    check(pingAll.bits == smcp::proto::hb::kPingBodyBits, "hb ping sum");
    check(bitsOf(msg) == smcp::proto::msg::Header::kBits, "msg bits");
    check(bitsOf(ackHead) == smcp::proto::msg::ack::Header::kBits, "ack head bits");
    check(bitsOf(ack) == smcp::proto::msg::ack::Ack::kBits, "ack bits");
    check(bitsOf(segAck) == smcp::proto::msg::ack::SegAck::kBits, "segack bits");
    check(bitsOf(nack) == smcp::proto::msg::Nack::kBits, "nack bits");
    check(bitsOf(seg) == smcp::proto::msg::seg::Header::kBits, "seg bits");
    check(bitsOf(begin) == smcp::proto::msg::seg::Begin::kBits, "begin bits");
    check(bitsOf(data) == smcp::proto::msg::seg::Data::kBits, "data bits");
    check(bitsOf(end) == smcp::proto::msg::seg::End::kBits, "end bits");

    using smcp::proto::msg::seg::dataCount;
    using smcp::proto::msg::seg::fits;
    using smcp::proto::msg::seg::kMessageSizeMax;
    using smcp::proto::msg::seg::kCountMax;
    using smcp::proto::msg::seg::kDataMax;
    using smcp::proto::msg::seg::lastLen;
    using smcp::proto::msg::seg::messageSize;
    using smcp::proto::msg::seg::padBytes;

    check(fits(0) && dataCount(0) == 0 && lastLen(0) == 0 && padBytes(0) == 0, "empty");
    check(messageSize(0, 0) == 0, "empty restore");
    check(dataCount(1) == 1 && lastLen(1) == 1 && padBytes(1) == 5, "one byte");
    check(dataCount(6) == 1 && lastLen(6) == 6 && padBytes(6) == 0, "one full");
    check(dataCount(7) == 2 && lastLen(7) == 1 && padBytes(7) == 5, "two segs");
    check(dataCount(kMessageSizeMax) == kCountMax, "max count");
    check(lastLen(kMessageSizeMax) == kDataMax && padBytes(kMessageSizeMax) == 0, "max full");
    check(!fits(kMessageSizeMax + 1u) && dataCount(kMessageSizeMax + 1u) == 0, "over max");
    check(dataCount(0xFFFFFFFFu) == 0 && lastLen(0xFFFFFFFFu) == 0, "uint32 max");
    check(messageSize(kCountMax + 1u, 6u) == 0 && messageSize(1u, 0u) == 0, "bad restore");

    bool all = true;
    for (uint32_t n = 0; n <= kMessageSizeMax; ++n) {
        const uint32_t count = dataCount(n);
        const uint32_t last = lastLen(n);
        const uint32_t pad = padBytes(n);
        if (!fits(n) || count > kCountMax) {
            all = false;
            break;
        }
        if (count == 0) {
            all = n == 0 && last == 0 && pad == 0 && messageSize(0, 0) == 0;
        } else {
            all = last >= 1 && last <= kDataMax && pad == kDataMax - last
                && count <= 0xFFFEu && messageSize(count, last) == n;
        }
        if (!all) {
            break;
        }
    }
    check(all, "every length");
}

constexpr bool replyKeepsTxn()
{
    const smcp::proto::base::Route request{smcp::proto::base::addr_t{0x10}, smcp::proto::base::addr_t{0x01}};
    smcp::proto::msg::Header dialog{};
    dialog.txn = 1;
    const smcp::proto::base::Route reply = request.reverse();
    const smcp::proto::msg::txn_t txn = dialog.txn;
    return txn == 1 && dialog.txn == txn && reply.dst == request.src && reply.src == request.dst
        && smcp::proto::msg::ownsTxn(request, txn) && !smcp::proto::msg::ownsTxn(reply, txn);
}

void testRoute()
{
    using smcp::proto::base::Header;
    using smcp::proto::base::Proto;
    using smcp::proto::base::Route;
    using smcp::proto::base::addr_t;
    using smcp::proto::msg::ownsTxn;
    using smcp::proto::msg::txn_t;

    static_assert(Route::kBits == 14u);
    static_assert(replyKeepsTxn());
    check(replyKeepsTxn(), "reply keeps txn");

    Route made{addr_t{0x10}, addr_t{0x01}};
    check(made.dst.v == 0x10 && made.src.v == 0x01, "route aggregate");
    check(made.isUnicast() && !made.isBroadcast(), "route unicast");
    const Route turned = made.reverse();
    const Route turnedBack = turned.reverse();
    check(turned.dst == made.src && turned.src == made.dst, "route reverse");
    check(turnedBack.dst == made.dst && turnedBack.src == made.src, "route double reverse");

    uint8_t buf[8]{};
    const auto got = writeWith(buf, sizeof buf, [&](auto& s) { s.object(made); });
    const uint8_t exp[] = {0x20, 0x04};
    checkPair(got, measureWith([&](auto& s) { s.object(made); }), Route::kBits, "route bits");
    expectBytes(buf, got.bytes, exp, "route bytes");
    readExact(buf, got.bytes, [&](auto& s) {
        Route back{};
        s.object(back);
        check(back.dst == made.dst && back.src == made.src, "route read");
    }, "route done");

    Header hdr = baseOf(Proto::Message, 0x10, 0x01);
    uint8_t hbuf[8]{};
    const auto hgot = writeWith(hbuf, sizeof hbuf, [&](auto& s) { s.object(hdr); });
    const uint8_t hexp[] = {0x08, 0x01, 0x80};
    check(hgot.bits == Header::kBits, "route in header");
    expectBytes(hbuf, hgot.bytes, hexp, "route in header");

    check(!Route{addr_t{0x01}, addr_t{0x01}}.isUnicast(), "route same");
    check(Route{addr_t::kBroadcast, addr_t{0x01}}.isBroadcast(), "route broadcast");
    check(!Route{addr_t::kBroadcast, addr_t::kNone}.isBroadcast(), "route none src");
    check(!Route{addr_t{0x10}, addr_t::kNone}.isUnicast(), "ncp probe route");
    check(!Route{addr_t{0x10}, addr_t::kNone}.isBroadcast(), "ncp probe not broadcast");
    check(Route{addr_t::kBroadcast, addr_t{0x10}}.isBroadcast(), "ncp occupied route");
    check(!Route{addr_t{0x80}, addr_t{0x01}}.isUnicast(), "route dst 80");
    check(!Route{addr_t{0x01}, addr_t{0xFF}}.isUnicast(), "route src ff");
    check(!Route{addr_t{0xFF}, addr_t{0x80}}.isBroadcast(), "route both wide");

    const txn_t edges[] = {0, 1, 31, 32, 63, 64, 255};
    const bool lowOwns[] = {false, true, true, false, false, false, false};
    const bool highOwns[] = {false, false, false, true, true, false, false};
    for (size_t i = 0; i < 7u; ++i) {
        check(ownsTxn(made, edges[i]) == lowOwns[i], "owns low");
        check(ownsTxn(turned, edges[i]) == highOwns[i], "owns high");
    }
}

} // namespace

void testTypedHeartBeat()
{
    using smcp::proto::base::Header;
    using smcp::proto::base::Proto;
    using smcp::proto::hb::BusyPdu;
    using smcp::proto::hb::ConnectAckPdu;
    using smcp::proto::hb::ConnectPdu;
    using smcp::proto::hb::DisconnectAckPdu;
    using smcp::proto::hb::DisconnectPdu;
    using smcp::proto::hb::PingPdu;
    using smcp::proto::hb::PongPdu;

    auto checkPdu = [&](auto& pdu, Header base, const uint8_t* exp, size_t n, size_t frameBits, const char* what) {
        uint8_t buf[16]{};
        const auto got = writeWith(buf, sizeof buf, [&](auto& s) {
            s.object(base);
            s.object(pdu);
        });
        checkPair(got, measureWith([&](auto& s) {
                      s.object(base);
                      s.object(pdu);
                  }),
                  frameBits, what);
        check(got.bytes == n, what);
        expectBytes(buf, got.bytes, exp, what);
        check(bitsAt(buf, smcp::proto::base::Header::kBits + 3u, 7) == 0u, what);
    };

    ConnectPdu connect{};
    connect.body.conn.conn = 7;
    connect.body.periodMs = 25;
    const uint8_t connectExp[] = {0x08, 0x01, 0x60, 0x00, 0x38, 0x00, 0xC8};
    checkPdu(connect, baseOf(Proto::HeartBeat, 0x10, 0x01), connectExp, sizeof connectExp, smcp::proto::hb::kConnectFrameBits,
             "typed connect");

    PingPdu ping{};
    ping.body.conn.conn = 7;
    ping.body.seq = 9;
    const uint8_t pingExp[] = {0x08, 0x01, 0x6C, 0x00, 0x38, 0x00, 0x48};
    checkPdu(ping, baseOf(Proto::HeartBeat, 0x10, 0x01), pingExp, sizeof pingExp, smcp::proto::hb::kPingFrameBits, "typed ping");

    PongPdu pong{};
    pong.body.conn.conn = 7;
    pong.body.seq = 9;
    const uint8_t pongExp[] = {0x00, 0x90, 0x70, 0x00, 0x38, 0x00, 0x48};
    checkPdu(pong, baseOf(Proto::HeartBeat, 0x01, 0x10), pongExp, sizeof pongExp, smcp::proto::hb::kPingFrameBits, "typed pong");

    ConnectAckPdu ack{};
    ack.body.conn = 4;
    const uint8_t ackExp[] = {0x00, 0x90, 0x64, 0x00, 0x20, 0x00};
    checkPdu(ack, baseOf(Proto::HeartBeat, 0x01, 0x10), ackExp, sizeof ackExp, smcp::proto::hb::kConnFrameBits, "typed ack");

    BusyPdu busy{};
    busy.body.conn = 7;
    const uint8_t busyExp[] = {0x00, 0x90, 0x68, 0x00, 0x38, 0x00};
    checkPdu(busy, baseOf(Proto::HeartBeat, 0x01, 0x10), busyExp, sizeof busyExp, smcp::proto::hb::kConnFrameBits, "typed busy");

    DisconnectPdu disc{};
    disc.body.conn = 4;
    const uint8_t discExp[] = {0x08, 0x01, 0x74, 0x00, 0x20, 0x00};
    checkPdu(disc, baseOf(Proto::HeartBeat, 0x10, 0x01), discExp, sizeof discExp, smcp::proto::hb::kConnFrameBits, "typed disc");

    DisconnectAckPdu dack{};
    dack.body.conn = 4;
    const uint8_t dackExp[] = {0x00, 0x90, 0x78, 0x00, 0x20, 0x00};
    checkPdu(dack, baseOf(Proto::HeartBeat, 0x01, 0x10), dackExp, sizeof dackExp, smcp::proto::hb::kConnFrameBits, "typed dack");

    uint8_t wire[16]{};
    const auto pingWrite = writeWith(wire, sizeof wire, [&](auto& s) { s.object(ping); });
    PongPdu foreign{};
    bitsery::custom::Reader reader{bitsery::custom::msb::InputAdapter<>{wire, pingWrite.bytes}};
    reader.object(foreign);
    check(reader.adapter().error() == bitsery::ReaderError::InvalidData, "pong rejects ping op");
    check(foreign.body.seq == 0, "rejected pdu keeps its body");
    static_assert(sizeof(PingPdu) == sizeof(smcp::proto::hb::Ping), "pdu stores only the body");
}

int main()
{
    testRoute();
    testBaseLimits();
    testNcp();
    testArp();
    testFault();
    testHeartBeat();
    testTypedHeartBeat();
    testMessage();
    testSegmentLengths();
    if (g_fail != 0) {
        std::cerr << g_fail << " failed\n";
        return 1;
    }
    std::cout << "OK headers\n";
    return 0;
}
