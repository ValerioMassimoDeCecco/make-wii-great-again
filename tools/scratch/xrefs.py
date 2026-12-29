"""Scratch: find direct branch targets and references to addresses in NFS main DOL."""
import sys, struct
sys.path.insert(0, 'tools/scratch')
from disasm_dol import load_dol, read_bytes

dol = sys.argv[1]
targets = [int(x, 16) for x in sys.argv[2:]]
secs, _ = load_dol(dol)
for base, sz, blob in secs:
    if base < 0x80004000 or base >= 0x80800000:
        continue
    for off in range(0, len(blob) - 3, 4):
        w, = struct.unpack_from('>I', blob, off)
        op = w >> 26
        a = base + off
        if op == 18:  # b
            li = w & 0x03FFFFFC
            if li & 0x02000000: li -= 0x04000000
            tgt = a + li
            if tgt in targets:
                print(f"{a:08X}: b   {tgt:08X}")
        elif op == 16:  # bc
            li = w & 0x0000FFFC
            if li & 0x8000: li -= 0x10000
            tgt = a + li
            if tgt in targets:
                print(f"{a:08X}: bc  {tgt:08X} bo={(w>>21)&31} bi={(w>>16)&31}")
        elif op == 15:  # addis lis
            simm = w & 0xFFFF
            if simm & 0x8000: simm -= 0x10000
            rt = (w >> 21) & 31
            ra = (w >> 16) & 31
            # lis rD, hi  -> track pairs later; just report if hi matches target hi
            for t in targets:
                if (simm << 16) & 0xFFFF0000 == (t & 0xFFFF0000) and ra == 0:
                    print(f"{a:08X}: lis r{rt}, {simm & 0xFFFF:04X} (cand {t:08X})")
        elif op == 14:  # addi li
            simm = w & 0xFFFF
            if simm & 0x8000: simm -= 0x10000
            ra = (w >> 16) & 31
            rt = (w >> 21) & 31
            for t in targets:
                lo = t & 0xFFFF
                if lo & 0x8000: lo -= 0x10000
                if ra != 0 and simm == lo:
                    print(f"{a:08X}: addi r{rt}, r{ra}, {simm} (lo cand {t:08X})")
