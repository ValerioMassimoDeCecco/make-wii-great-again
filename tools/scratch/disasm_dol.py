"""Scratch: disassemble a range of a PowerPC DOL at virtual addresses."""
import sys
import struct
from capstone import Cs, CS_ARCH_PPC, CS_MODE_32, CS_MODE_BIG_ENDIAN

def load_dol(path):
    data = open(path, 'rb').read()
    secs = []
    for i in range(7):
        off, = struct.unpack_from('>I', data, i * 4)
        addr, = struct.unpack_from('>I', data, 0x48 + i * 4)
        sz, = struct.unpack_from('>I', data, 0x90 + i * 4)
        if sz:
            secs.append((addr, sz, data[off:off + sz]))
    for i in range(11):
        off, = struct.unpack_from('>I', data, 0x1C + i * 4)
        addr, = struct.unpack_from('>I', data, 0x64 + i * 4)
        sz, = struct.unpack_from('>I', data, 0xAC + i * 4)
        if sz:
            secs.append((addr, sz, data[off:off + sz]))
    return secs, data

def read_bytes(secs, addr, n):
    for base, sz, blob in secs:
        if base <= addr < base + sz:
            end = min(base + sz, addr + n)
            return blob[addr - base:end - base]
    return None

def main():
    dol = sys.argv[1]
    start = int(sys.argv[2], 16)
    length = int(sys.argv[3], 16) if len(sys.argv) > 3 else 0x100
    secs, _ = load_dol(dol)
    blob = read_bytes(secs, start, length)
    if blob is None:
        print('indirizzo non mappato')
        return
    md = Cs(CS_ARCH_PPC, CS_MODE_32 | CS_MODE_BIG_ENDIAN)
    md.detail = False
    for insn in md.disasm(blob, start):
        print(f'{insn.address:08X}: {insn.bytes.hex():>8}  {insn.mnemonic:<10} {insn.op_str}')

if __name__ == '__main__':
    main()
