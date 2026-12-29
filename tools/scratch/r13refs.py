"""Scratch: list D-form loads/stores with given r13 displacement(s) in NFS main DOL."""
import sys, struct
sys.path.insert(0, 'tools/scratch')
from disasm_dol import load_dol, read_bytes

dol = sys.argv[1]
offs = [int(x, 16) & 0xFFFF for x in sys.argv[2:]]
secs, _ = load_dol(dol)
ops = {32:'lwz',33:'lwzu',34:'lbz',35:'lbzu',36:'stw',37:'stwu',38:'stb',39:'stbu',40:'lhz',41:'lhzu',42:'lha',43:'lhau',44:'sth',45:'sthu',46:'lmw',47:'stmw'}
for base, sz, blob in secs:
    if base < 0x80004000 or base >= 0x80800000:
        continue
    for off in range(0, len(blob) - 3, 4):
        w, = struct.unpack_from('>I', blob, off)
        op = w >> 26
        if op in ops:
            ra = (w >> 16) & 31
            if ra == 13:
                d = w & 0xFFFF
                if d in offs:
                    rt = (w >> 21) & 31
                    a = base + off
                    # signed display
                    sd = d - 0x10000 if d & 0x8000 else d
                    print(f"{a:08X}: {ops[op]:5s} r{rt}, {sd}(r13)  [{sd:+d}]")
