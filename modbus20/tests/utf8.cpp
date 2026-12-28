#include <modbus/bank.hpp>
#include <cassert>
#include <string_view>
using namespace modbus;
using namespace std::literals;
struct Caption : Utf8String<32> {};
struct Note : Utf8String<3> {};
struct Tiny : Utf8String<1> {};
struct Code : U16 {};
using Model = Bank<2, Holding<Code, Caption, Note>, Input<Tiny>>;
static_assert(Model::offset<Caption>() == 2 && Model::offset<Note>() == 34);
static_assert(Model::kHoldingRegs == 38 && Model::kInputRegs == 2);
static_assert(sizeof(Caption::Value) == 33);

int main() {
    Model b;
    AreaSpec areas[2]{};
    RegisterAccess r(areas, 2);
    assert(b.register_mb(r, {.holding=0, .input=100}) && r.freeze());
    assert(b.set<Tiny>(0, "A") && !b.set<Tiny>(0, "Я"));
    assert(b.get<Tiny>(0).c_str() == "A"sv);
    const char raw[] = {'A', 'B'};
    assert(b.set<Caption>(0, raw) && b.get<Caption>(0).c_str()=="AB"sv);
    char padded[8] = "OK";
    assert(b.set<Caption>(0, padded));
    const char* nullText = nullptr;
    assert(!b.set<Caption>(0, nullText));
    assert(!b.set<Caption>(0, "a\0b"));
    assert(b.get<Caption>(0).c_str()=="OK"sv);
    b.dirty().clear();
    assert(b.set<Caption>(0, "AБВ9"));
    auto snapshot = b.get<Caption>(0);
    uint16_t words[17]{};
    assert(r.holding(2, 16, words) == Result::Ok);
    assert(words[0]==0x41d0 && words[1]==0x91d0 && words[2]==0x9239 && !words[3]);
    assert(b.set<Caption>(1, "АБВГДЕЖЗИЙКЛМНОП"));
    for (auto bad : {"\x80"sv, "\xc0\x80"sv, "\xe0\x80\x80"sv, "\xed\xa0\x80"sv,
                     "\xf0\x8f\xbf\xbf"sv, "\xf4\x90\x80\x80"sv, "\xf5"sv,
                     "a\0b"sv, "1234567890123456789012345678901Я"sv})
        assert(!b.set_and_mark<Caption>(0, bad));
    words[0]=0x41d0;
    assert(r.writeHolding(2,1,words)==Result::IllegalValue);
    assert(r.writeHolding(3,1,words)==Result::IllegalAddress);
    assert(r.writeHolding(2,17,words)==Result::IllegalAddress);
    assert(r.writeHolding(1,2,words)==Result::IllegalAddress);
    assert(!b.dirty().any() && !b.get<Code>(1));
    assert(b.get<Caption>(0).c_str()=="AБВ9"sv);
    words[0]=0xd0af;
    assert(r.writeHolding(2,1,words)==Result::Ok && b.dirty().any());
    assert(snapshot.c_str()=="AБВ9"sv && b.get<Caption>(0).c_str()=="Я"sv);
    assert(b.get<Caption>(1).c_str()=="АБВГДЕЖЗИЙКЛМНОП"sv);
    assert(r.holding(2,16,words)==Result::Ok);
    for (unsigned i=1;i<16;++i) assert(!words[i]);
    assert(b.set_and_mark<Caption>(1, "€😀"));
    assert(b.get<Caption>(1).c_str()=="€😀"sv);
    words[0]=0x4142;
    words[1]=0x4344;
    assert(r.writeHolding(34,2,words)==Result::IllegalValue);
    words[1]=0x4300;
    assert(r.writeHolding(34,2,words)==Result::Ok && b.get<Note>(0).c_str()=="ABC"sv);
    assert(r.writeHolding(0,2,words)==Result::Ok && b.get<Code>(1)==0x4300);
    assert(b.set<Caption>(0, "") && !b.get<Caption>(0).text[0]);
}
