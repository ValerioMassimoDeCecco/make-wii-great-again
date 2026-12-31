"""Find bl/b callers of DSP-related guest functions and stores to SDA state offsets."""
import sys
sys.path.insert(0, r"C:\Users\Valerio\Desktop\make-wii-great-again\tools\scratch")
import guest_disasm as g
from capstone import Cs, CS_ARCH_PPC, CS_MODE_32, CS_MODE_BIG_ENDIAN
from capstone.ppc import PPC_OP_IMM, PPC_OP_MEM, PPC_OP_REG

segs = g.load_dol(g.DOL)
md = Cs(CS_ARCH_PPC, CS_MODE_32 | CS_MODE_BIG_ENDIAN)
md.detail = True
targets = {0x804B4FF0, 0x804B5114, 0x804B53FC, 0x804B36A8, 0x804E5AEC, 0x804E5358, 0x804E5408}
calls = {t: [] for t in targets}
stores = {}
offs = (-0x1158, -0x10d8, -0x10a8, -0x10b4, -0x10ac, -0x10b0, -0x10d4, -0x10a4, -0x10d0)
for base, blob in segs:
    if not (0x80000000 <= base < 0x81200000):
        continue
    for off in range(0, len(blob) - 3, 4):
        addr = base + off
        if addr < 0x80400000 or addr >= 0x80700000:
            continue
        ins = next(md.disasm(blob[off:off + 4], addr, count=1), None)
        if not ins:
            continue
        m = ins.mnemonic
        if m in ("bl", "b") and ins.operands and ins.operands[0].type == PPC_OP_IMM:
            t = ins.operands[0].imm & 0xFFFFFFFF
            if t in targets:
                calls[t].append((addr, m))
        if m.startswith("st") and len(ins.operands) >= 2:
            op1 = ins.operands[1]
            if op1.type == PPC_OP_MEM and op1.mem.base == 13:
                d = op1.mem.disp
                if d & 0x8000:
                    d -= 0x10000
                if d in offs:
                    stores.setdefault(d, []).append((addr, m, ins.op_str))
for t in sorted(targets):
    lst = calls[t]
    print(f"CALLS {t:#010x} total={len(lst)}: " + ", ".join(f"{a:#x}({m})" for a, m in lst[:24]))
for d in sorted(stores):
    lst = stores[d]
    print(f"STORES {d:#x} total={len(lst)}: " + "; ".join(f"{a:#x} {m} {o}" for a, m, o in lst[:16]))
