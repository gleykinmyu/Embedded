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
    "internal submit": "void f(Application<>&a, RuntimeCommand&c){a.submit(c);}",
    "internal reject": "void f(Application<>&a){a.reject(Error::Ok);}",
    "boolean service": "void f(Application<ServiceConfig>&a,Transfer&t,Transfer::Request r){a.service(t,r,true);}",
    "boolean read": "bool f(Application<>&a,Number<>&n){return a.get(n);}",
    "valid": "void f(Button<16, Image>& b){ b.setBackground(Image{2}); }",
    "wrong checkbox": "void f(Port&p, HmiWidget<HmiKind::Radio,0,1,-1,-1,-1> d){ Checkbox box{p,d}; }",
    "wrong radio": "void f(Port&p, HmiWidget<HmiKind::ToggleSwitch,0,1,-1,-1,-1> d){ Radio r{p,d}; }",
    "wrong switch": "void f(Port&p, HmiWidget<HmiKind::Checkbox,0,1,-1,-1,-1> d){ ToggleSwitch s{p,d}; }",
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
