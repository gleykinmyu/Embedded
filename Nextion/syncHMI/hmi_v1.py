"""Typed, instance-free descriptions of Nextion Editor objects."""
import json

KINDS = {
    0: "Waveform", 1: "Slider", 2: "Gmov", 3: "Video", 4: "Audio", 5: "TouchCap",
    51: "Timer", 53: "DualStateButton", 54: "Numeric", 55: "ScrollText",
    56: "Checkbox", 57: "Radio", 58: "QRCode", 59: "XFloat", 60: "ExternalPicture",
    61: "ComboBox", 62: "SlidingText", 63: "FileStream", 65: "FileBrowser",
    66: "DataRecord", 67: "ToggleSwitch", 68: "TextSelect", 98: "Button",
    106: "ProgressBar", 109: "Hotspot", 112: "Picture", 113: "CropPicture",
    116: "Text", 122: "Gauge",
}
FIELDS = ("x", "y", "w", "h", "font", "sta", "mode", "format", "dir")
EVENTS = {"press": 2, "release": 1}


def kind(a):
    if a["type"] == 52:
        return {0: "NumericVar", 1: "StringVar"}.get(a.get("sta"), "Unknown")
    return KINDS.get(a["type"], "Unknown")


def unique(base, used):
    name = base
    n = 2
    while name in used:
        name = base.rstrip("_") + "_" + str(n)
        n += 1
    used.add(name)
    return name


def validate(hmi, page_name):
    catalog = {}
    pages = set()
    for index, page in enumerate(hmi.pages):
        name = page_name(page)
        if index >= 255 or not name or name in pages:
            raise ValueError(f"duplicate or invalid page {index} {name!r}")
        pages.add(name)
        ids = set()
        for c in page.components:
            a = c.rawData["att"]
            if a["type"] == 121:
                continue
            i, obj = a.get("id"), a.get("objname")
            path = f"{name}.{obj}"
            if not isinstance(i, int) or not 1 <= i <= 255 or i in ids:
                raise ValueError(f"{path}: duplicate or invalid component id {i}")
            if not obj or path in catalog or any(ord(ch) < 32 for ch in obj):
                raise ValueError(f"{path!r}: duplicate or invalid name")
            ids.add(i)
            if a.get("sendkey", -1) not in (-1, 0, 1, 2, 3) or a.get("vscope", -1) not in (-1, 0, 1):
                raise ValueError(f"{path}: invalid sendkey or vscope")
            if a.get("txt_maxl", 0) < 0 or a.get("minval", 0) > a.get("maxval", 2147483647):
                raise ValueError(f"{path}: invalid text length or range")
            catalog[path] = (index, a)
    return catalog


def check_contract(catalog, path, warnings):
    def pairs(items):
        obj = {}
        for k, v in items:
            if k in obj:
                raise ValueError(f"duplicate contract key {k}")
            obj[k] = v
        return obj

    contract = json.loads(path.read_text(encoding="utf-8-sig"), object_pairs_hook=pairs)
    if not isinstance(contract, dict) or not contract:
        raise ValueError("expected a nonempty object keyed by page.component")
    errors = []
    for key, spec in contract.items():
        if key not in catalog:
            errors.append(f"{key}: missing component")
            continue
        page, a = catalog[key]
        actual = {k: a.get(k) for k in (*FIELDS, "id", "minval", "maxval", "vscope", "txt_maxl")}
        actual.update(type=kind(a), page_id=page)
        if not isinstance(spec, dict) or not spec:
            raise ValueError(f"{key}: expected nonempty field list")
        for field, expected in spec.items():
            label = f"{key}.{field}"
            if field in EVENTS:
                if type(expected) is not bool:
                    raise ValueError(f"{label}: expected boolean")
                send = a.get("sendkey", -1)
                if send < 0 or bool(send & EVENTS[field]) != expected:
                    warnings.append(f"{label}: expected {expected}, Editor sendkey={send}")
            elif field == "text_bytes":
                length = a.get("txt_maxl")
                if type(expected) is not int or length is None or expected <= length:
                    errors.append(f"{label}: capacity {expected}, txt_maxl={length}, need space for NUL")
            elif field not in actual:
                errors.append(f"{label}: unknown contract field")
            elif actual[field] is None or type(expected) != type(actual[field]) or expected != actual[field]:
                errors.append(f"{label}: expected {expected}, got {actual[field]}")
    if errors:
        raise ValueError("\n".join(errors))


def render(hmi, namespace, screen, digest, symbol, literal, page_name, warnings, fonts=None):
    # Symbols can differ from the wire names. IDs are the actual Editor IDs.
    out = ['#include "v1/hmi.hpp"']
    if fonts:
        out.append('#include "syncHMI/nexHmiSync.hpp"')
    out += [f"// HMI SHA-256 {digest}", f"namespace {namespace} {{",
            f"inline constexpr unsigned width = {screen[0]}, height = {screen[1]};",
            f"inline constexpr unsigned pageCount = {len(hmi.pages)};",
            "enum class Page : uint8_t {"]
    reserved = {"Page", "Font", "Id", "kFonts", "width", "height", "pageCount"}
    names = []
    for i, page in enumerate(hmi.pages):
        raw = page_name(page)
        name = unique(symbol(raw[:1].upper() + raw[1:], fallback=f"Pg{i}"), reserved)
        names.append(name)
        out.append(f"  {name} = {i},")
    out.append("};")
    tags = [("Page", "Page")]
    for i, page in enumerate(hmi.pages):
        name = names[i]
        used = {"Id", "Page", "page", "name", name}
        widgets = []
        for c in page.components:
            a = c.rawData["att"]
            if a["type"] == 121:
                continue
            raw = a["objname"]
            sym = unique(symbol(raw, fallback=f"widget{a['id']}"), used)
            if sym != raw:
                warnings.append(f"{page_name(page)}.{raw} -> {name}::{sym}")
            widgets.append((a["id"], sym, a))
        widgets.sort()
        out += [f"struct {name} {{", f"  static constexpr Page page = Page::{name};",
                f"  static constexpr const char *name = {literal(page_name(page))};",
                "  enum class Id : uint8_t {"]
        out.extend(f"    {sym} = {j}," for j, sym, _ in widgets)
        out.append("  };")
        for _, sym, a in widgets:
            k = kind(a)
            if k == "Unknown":
                warnings.append(f"{name}.{sym}: unknown Editor type {a['type']}")
            meta = ", ".join(str(a.get(key, -1)) for key in ("txt_maxl", "minval", "maxval"))
            values = ", ".join(str(a.get(key, -1)) for key in FIELDS)
            out += [f"  inline static constexpr ::nex::v1::HmiWidget<::nex::v1::HmiKind::{k},",
                    f"      page, Id::{sym}, {meta}> {sym}{{",
                    f"      {literal(a['objname'])}, {a['type']}, ::nex::v1::HmiScope({a.get('vscope', -1)}),",
                    f"      ::nex::v1::HmiTouch({a.get('sendkey', -1)}), {values}}};"]
        out.append("};")
        tags.append((name + "::Id", "Component"))
    if fonts:
        out += [fonts]
    out += [f"}} // namespace {namespace}", "namespace nex::v1 {"]
    for typ, tag in tags:
        out.append(f"template <> struct IdTag<::{namespace}::{typ}> {{ using type = {tag}Tag; }};")
    out.append("} // namespace nex::v1")
    return "\n".join(out)
