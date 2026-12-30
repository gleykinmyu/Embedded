"""A positive control prevents a missing include/compiler from counting as rejection."""
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
args = [sys.argv[1] if len(sys.argv) > 1 else "g++", "-std=c++20", "-x", "c++",
        "-fsyntax-only", "-I.", "-I../mem20/include", "-I../time20/include",
        "-I../serial20/include", "-I../io20/include", "-I../misc20/include", "-"]
base = '#include "nex.hpp"\nusing namespace nex;\n'
cases = {
    "group ID overflow": "struct D{static constexpr int kind=0,page=5,id=256;}; auto a=touchGroup(D{});",
    "swapped group IDs": "struct D{ComponentId page; PageId id;}; auto a=touchGroup(D{2,1});",
    "unregistered group ID": "struct D{uint8_t page; Align id;}; auto a=touchGroup(D{1,Align::Center});",
    "zero threshold": "struct C:Config{static constexpr bool gestures=true;static constexpr unsigned longPressMs=0;};static_assert(sizeof(Application<C>));",
    "empty group": "auto a=touchGroup();",
    "duplicate component": "struct D{static constexpr int page=0,id=1,kind=0;}; auto a=touchGroup(D{},D{});",
    "mixed pages": "template<int P> struct D{static constexpr int page=P,id=P,kind=0;}; auto a=touchGroup(D<0>{},D<1>{});",
    "two recognizers": "struct C:Config{static constexpr bool gestures=true,extendedTouch=true;};static_assert(sizeof(Application<C>));",
    "unregistered ID": "enum class X:uint8_t{A}; PageId p=X::A;",
    "alignment as ID": "ComponentId c=Align::Center;",
    "wide ID": "PageId p=256;",
    "negative ID": "PageId p=-1;",
    "dynamic wide ID": "PageId f(int n){return n;}",
    "numeric wave": "void f(Waveform&w){ w.add(0,1); }",
    "numeric transfer": "void f(){uint8_t b[2]{}; Transfer::wave(1,256,b);}",
    "numeric CRC": "void f(){uint8_t b[2]{}; Transfer::readFile(nullptr,b,0,1,10);}",
    "empty request": "Transfer::Request r{};",
    "immutable RX": "void f(){const uint8_t b[2]{};Transfer::readEeprom(0,b);}",
    "internal submit": "void f(Application<>&a, detail::RuntimeCommand&c){a.submit(c);}",
    "internal reject": "void f(Application<>&a){a.reject(Error::Ok);}",
    "boolean service": "void f(Application<ServiceConfig>&a,Transfer&t,Transfer::Request r){a.service(t,r,true);}",
    "boolean read": "bool f(Application<>&a,Number<>&n){return a.get(n);}",
    "valid": "void f(Button<16, Image>& b){ b.setBackground(Image{2}); }",
    "wrong checkbox": "void f(ext::Port&p, HmiWidget<HmiKind::Radio,0,1,-1,-1,-1> d){ Checkbox box{p,d}; }",
    "wrong radio": "void f(ext::Port&p, HmiWidget<HmiKind::ToggleSwitch,0,1,-1,-1,-1> d){ Radio r{p,d}; }",
    "wrong switch": "void f(ext::Port&p, HmiWidget<HmiKind::Checkbox,0,1,-1,-1,-1> d){ ToggleSwitch s{p,d}; }",
    "temporary conversion": "View f(TextData<8>& t){return t.snapshot();}",
    "temporary view": "void f(TextData<8>& t){ (void)t.snapshot().view(); }",
    "wrong background": "void f(Button<16, Image>& b){ b.setBackground(Color{2}); }",
    "range": "void f(){ (void)sizeof(Number<uint8_t,0,256>); }",
    "event": "struct S{void bad(int);}; void f(S&s,Event&e){Route<EventKind::Touch,2,3,&S::bad>::call(s,e);}",
    "no public GET": "struct C:Config{static constexpr bool reads=false;}; void f(Application<C>&a,Number<>&n){a.get(n);}",
    "page GET disabled": "struct C:Config{static constexpr bool reads=false;}; void f(Application<C>&a){a.readPageId();}",
    "ack GET disabled": "struct C:Config{static constexpr bool reads=false;}; void f(Application<C>&a){a.readAckMode();}",
    "silent mode": "struct C:Config{static constexpr auto mode=BkCmd::Off;}; static_assert(sizeof(Application<C>) > 0);",
    "success only": "struct C:Config{static constexpr auto mode=BkCmd::OnSuccess;}; static_assert(sizeof(Application<C>) > 0);",
    "RAM": "struct C:Config{static constexpr size_t ramLimit=1;}; void f(nex::wire::Port&s,Ui&u){Application<C>a(s,u);}",
}
for size in (7, 8):
    result = subprocess.run(args, input=f"#define NEX_RX_MAX_PAYLOAD {size}u\n" + base +
                            "static_assert(sizeof(Application<>) > 0);", text=True, capture_output=True, cwd=root)
    if (result.returncode == 0) != (size == 8) or (size == 7 and "v1 sync marker" not in result.stderr):
        sys.exit(f"RX size {size} failed " + result.stderr)
    print("PASS RX size", size)
diagnostics = {
    "duplicate component": "unique component IDs",
    "mixed pages": "unique component IDs",
    "two recognizers": "Choose MCU or HMI",
    "wrong checkbox": "Checkbox",
    "wrong radio": "Radio",
    "wrong switch": "ToggleSwitch",
    "temporary conversion": "deleted",
    "temporary view": "deleted",
    "wrong background": "Image",
    "range": "static assertion",
    "event": "is_invocable",
    "no public GET": "public reads disabled",
    "page GET disabled": "public reads disabled",
    "ack GET disabled": "public reads disabled",
    "silent mode": "normal operation requires error responses",
    "success only": "normal operation requires error responses",
    "RAM": "Nextion RAM budget",
}
for title, code in cases.items():
    result = subprocess.run(args, input=base + code, text=True, capture_output=True, cwd=root)
    if (result.returncode == 0) != (title == "valid"):
        sys.exit(title + " failed " + result.stderr)
    if title in diagnostics and diagnostics[title] not in result.stderr:
        sys.exit(f"{title} rejected for unexpected reason: {result.stderr}")
    print("PASS", title)

# CMake enforces the language level, direct header users need the same guard.
old = [arg if arg != "-std=c++20" else "-std=c++17" for arg in args]
result = subprocess.run(old, input='#include "core/nexTransport.hpp"\n',
                        text=True, capture_output=True, cwd=root)
if not result.returncode or "Nextion requires C++20" not in result.stderr:
    sys.exit("C++17 must fail with migration guidance")
print("PASS C++17 rejected")
