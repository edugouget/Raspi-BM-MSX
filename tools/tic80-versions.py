#!/usr/bin/env python3
# MSXPi - gera runtime_versions.h (versoes das linguagens do TIC-80), como faz
# o cmake/runtime_versions.cmake do proprio TIC-80.   uso: tic80-versions.py ext/tic80
import re, sys

T = sys.argv[1]


def find(path, *rx):
    try:
        text = open(f"{T}/{path}", encoding="utf-8", errors="replace").read()
    except OSError:
        return None
    got = [re.search(r, text, re.M) for r in rx]
    return ".".join(g.group(1) for g in got) if all(got) else None


def name(prefix, v, suffix=""):
    return f"{prefix}{v}{suffix}" if v else "unknown"


lua = name("Lua ", find("vendor/lua/lua.h", r'LUA_VERSION_MAJOR\s+"(\d+)"', r'LUA_VERSION_MINOR\s+"(\d+)"', r'LUA_VERSION_RELEASE\s+"(\d+)"'))
v = {
    "LUA": lua,
    "MOON": name("MoonScript ", find("vendor/moonscript/README.txt", r"^MoonScript\s+([\d.]+)"), f" ({lua})"),
    "FENNEL": name("Fennel ", find("vendor/fennel/fennel.lua", r'^\s*local version = "([\d.]+)"'), f" ({lua})"),
    "JS": name("QuickJS-ng ", find("vendor/quickjs/quickjs.h", r"QJS_VERSION_MAJOR\s+(\d+)", r"QJS_VERSION_MINOR\s+(\d+)", r"QJS_VERSION_PATCH\s+(\d+)")),
    "SCHEME": name("s7 ", find("vendor/s7/s7.h", r'^#define S7_VERSION "([^"]+)"')),
    "SQUIRREL": name("", find("vendor/squirrel/include/squirrel.h", r'SQUIRREL_VERSION\s+.*?"([^"]+)"')),
    "WREN": name("Wren ", find("vendor/wren/src/include/wren.h", r'WREN_VERSION_STRING "([^"]+)"')),
    "WASM": name("wasm3 ", find("vendor/wasm3/source/wasm3.h", r'M3_VERSION\s+"([^"]+)"')),
    "JANET": name("Janet ", find("build/janet/janetconf.h", r'^#define JANET_VERSION\s+"([^"]+)"')),
    "PYTHON": name("pocketpy ", find("vendor/pocketpy/include/pocketpy/config.h", r'PK_VERSION\s+"([^"]+)"')),
}
print("#pragma once")
for k in "LUA RUBY JS MOON YUE FENNEL SCHEME SQUIRREL WREN WASM JANET PYTHON MINISCRIPT FORTH GRAVITY".split():
    print(f'#define TIC_RUNTIME_VERSION_{k} "{v.get(k, "unknown")}"')
