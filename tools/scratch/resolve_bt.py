"""Scratch: resolve [BT] RVA frames from native_runtime.log to Game_Native symbols.

Usage: python resolve_bt.py <exe> <log>
Reads llvm-nm -C --defined-only --numeric-sort from the exe (preferred base 0x140000000).
"""
import bisect
import pathlib
import re
import subprocess
import sys

PREF_BASE = 0x140000000
sym_re = re.compile(r"^([0-9a-fA-F]+)\s+([TtWwIi])\s+(.*)$")


def load_syms(exe):
    out = subprocess.run(["llvm-nm", "-C", "--defined-only", "--numeric-sort", str(exe)],
                         capture_output=True, text=True, errors="ignore").stdout
    addrs, names = [], []
    for line in out.splitlines():
        m = sym_re.match(line.strip())
        if not m:
            continue
        va = int(m.group(1), 16)
        addrs.append(va)
        names.append(m.group(3))
    return addrs, names


def resolve(addrs, names, va):
    i = bisect.bisect_right(addrs, va) - 1
    if i < 0:
        return f"{va:#x} (?)"
    return f"{names[i]}+{va - addrs[i]:#x}"


def main():
    exe = pathlib.Path(sys.argv[1])
    log = pathlib.Path(sys.argv[2])
    addrs, names = load_syms(exe)
    print("symbols:", len(addrs))
    lines = log.read_text(encoding="utf-8", errors="ignore").splitlines()
    idx = [i for i, l in enumerate(lines) if l.startswith("[WARN] Branch indiretto") or l.startswith("[BT]")]
    for i in idx:
        l = lines[i]
        if l.startswith("[WARN]"):
            print(l[:200])
            continue
        if l.startswith("[BT]"):
            frames = l.split()[1:]
            print(f"[BT] line {i}:")
            for n, f in enumerate(frames):
                rva = int(f, 16)
                va = PREF_BASE + rva
                print(f"   #{n} rva={rva:#x} {resolve(addrs, names, va)}")
        else:
            print(l[:300])
    # also print REG/STK lines directly after first WARN
    for i, l in enumerate(lines):
        if l.startswith("[REG]") or l.startswith("[STK]"):
            print(l[:300])


if __name__ == "__main__":
    main()
