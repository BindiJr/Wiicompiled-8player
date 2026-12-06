"""Lists the game functions that read the race scenario's local player count (Racedata +0x26).

    python -I Launcher/Scan-LocalCount.py <BuildWorkspace>/generated/base_translation_sources.bin [MAP.txt]

Why: the 8-player mode makes racers 5-8 "local" while that count stays 4, so game code that sizes a
buffer by the count and fills it per local kart can write past it (docs/8-player/44-technical-audit.md
A2). The full list as of Dec 6, 2026, with a verdict for each function, is docs/8-player/46-localcount-inventory.md.
Rerun this after the translator or the game data changes, and compare with that list.

The translated sources bundle ("MKWSRC01", translator/src/Translator.Core/Build/TranslationSourceBundle.cs)
holds one C++ file per guest function, named by USA address. In them Racedata* comes from
Racedata::sInstance (USA 0x809B8F68), written `rX = 0x809C0000u; rY = MemoryInline::FlatRead32((rX + -28824))`,
and the count is `MemoryInline::FlatRead8((rY + 38))` (or `+ 6` off the race scenario, Racedata + 32). Small
getters are inlined, so their callers show the read themselves. Registers are followed in text order,
which only approximates control flow: the output is candidates for a person to read.

Not found by this: functions handed the scenario as an argument (no sInstance load), and fixed
4-entry arrays indexed by local player number without reading the count.
"""
import os
import re
import struct
import sys

ASSIGN = re.compile(r"^\s*(r\d+|f\d+) = (.*);")
HI = re.compile(r"^0x809C0000u$")
INSTANCE = re.compile(r"MemoryInline::FlatRead32\(\((r\d+) \+ -28824\)\)")
ADD32 = re.compile(r"^\((r\d+) \+ 32\)$")
READ8 = re.compile(r"MemoryInline::FlatRead8\(\((r\d+) \+ (38|6)\)\)")


def functions(bundle_path):
    """Yields (USA address, source text) for each function in the bundle."""
    with open(bundle_path, "rb") as f:
        if f.read(8) != b"MKWSRC01":
            raise SystemExit(f"{bundle_path}: not a translation source bundle")
        _version, count = struct.unpack("<ii", f.read(8))
        for _ in range(count):
            _entry, path_len = struct.unpack("<Ii", f.read(8))
            path = f.read(path_len).decode("utf-8")
            (source_len,) = struct.unpack("<i", f.read(4))
            f.read(32)  # SHA-256 of the source
            source = f.read(source_len).decode("utf-8", errors="replace")
            name = os.path.basename(path)
            if name.startswith("func_") and name.endswith(".cpp"):
                yield name[5:13], source


def scan(source):
    """Line numbers (1-based) of LocalCount reads in one function."""
    hi, racedata, scenario = set(), set(), set()
    found = []
    for i, line in enumerate(source.splitlines()):
        m = ASSIGN.match(line)
        if not m:
            continue
        reg, expr = m.group(1), m.group(2)
        r = READ8.search(expr)
        if r and ((r.group(2) == "38" and r.group(1) in racedata) or (r.group(2) == "6" and r.group(1) in scenario)):
            found.append(i + 1)
        im, am = INSTANCE.search(expr), ADD32.match(expr)
        is_hi = bool(HI.match(expr))
        is_racedata = bool(im and im.group(1) in hi)
        is_scenario = bool(am and am.group(1) in racedata)
        for s in (hi, racedata, scenario):
            s.discard(reg)
        if is_hi:
            hi.add(reg)
        if is_racedata:
            racedata.add(reg)
        if is_scenario:
            scenario.add(reg)
    return found


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    names = {}
    if len(sys.argv) > 2:
        with open(sys.argv[2], encoding="utf-8", errors="replace") as f:
            for line in f:
                parts = line.split(None, 1)
                if len(parts) == 2 and len(parts[0]) == 8:
                    names[parts[0].upper()] = parts[1].strip()
    total = 0
    for address, source in functions(sys.argv[1]):
        lines = scan(source)
        if lines:
            total += 1
            print(f"{address}\t{','.join(map(str, lines))}\t{names.get(address.upper(), '?')}")
    print(f"{total} functions read the local player count", file=sys.stderr)


if __name__ == "__main__":
    main()
