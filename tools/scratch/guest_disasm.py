"""Disassemble PowerPC (Wii DOL) around one or more addresses.

Usage: python guest_disasm.py <main.dol> <hexaddr> [bytes=128]
Prints nearest generated-function (recompiled_game_*.cpp) and PPC instructions.
"""
import glob
import struct
import sys

from capstone import Cs, CS_ARCH_PPC, CS_MODE_32, CS_MODE_BIG_ENDIAN

DOL = r"C:\Users\Valerio\AppData\Local\Temp\opencode\nfs_analysis\main.dol"


def load_dol(path):
    data = open(path, "rb").read()
    text_off = struct.unpack_from(">7I", data, 0)
    data_off = struct.unpack_from(">11I", data, 0x1C)
    text_addr = struct.unpack_from(">7I", data, 0x48)
    data_addr = struct.unpack_from(">11I", data, 0x64)
    segs = []
    for i in range(7):
        if text_off[i] and text_addr[i]:
            segs.append((text_addr[i], data[text_off[i]:text_off[i + 1]]))
    data_end = struct.unpack_from(">I", data, 0x90)[0]
    for i in range(11):
        off = data_off[i]
        end = data_off[i + 1] if i + 10 < 11 else None
        if i == 10:
            end = data_end
        if off and data_addr[i]:
            segs.append((data_addr[i], data[off:end]))
    return segs


def read_mem(segs, addr, n):
    for base, blob in segs:
        if base <= addr < base + len(blob):
            off = addr - base
            return blob[off:off + n]
    return None


def generated_functions():
    fs = glob.glob(r"C:\Users\Valerio\Desktop\make-wii-great-again\recompiled_game_*.cpp")
    addrs = []
    for p in fs:
        with open(p, encoding="utf-8", errors="replace") as f:
            for line in f:
                if line.startswith("// Function at 0x"):
                    addrs.append((int(line.split("0x")[1].strip(), 16), p.split("\\")[-1]))
    addrs.sort()
    return addrs


def main():
    dol = sys.argv[1] if len(sys.argv) > 1 else DOL
    addr = int(sys.argv[2], 16)
    nbytes = int(sys.argv[3]) if len(sys.argv) > 3 else 128
    segs = load_dol(dol)
    funcs = generated_functions()
    fn = None
    for a, p in funcs:
        if a <= addr:
            fn = (a, p)
        else:
            break
    print(f"addr={addr:#010x} gen_func={fn[0]:#010x} ({fn[1]})" if fn else f"addr={addr:#010x} no gen_func")
    start = addr & ~3
    blob = read_mem(segs, start, nbytes + (addr - start))
    if blob is None:
        print("address not in DOL segments")
        return
    blob = blob[addr - start:]
    md = Cs(CS_ARCH_PPC, CS_MODE_32 | CS_MODE_BIG_ENDIAN)
    md.detail = False
    for ins in md.disasm(blob, addr & ~3):
        print(f"0x{ins.address:08X}: {ins.bytes.hex():8s} {ins.mnemonic:10s} {ins.op_str}")


if __name__ == "__main__":
    main()
