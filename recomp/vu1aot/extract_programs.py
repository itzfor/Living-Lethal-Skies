# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Extract every VU1 microprogram stored in SLUS_203.86 and compute its complete entry set statically.

The game uploads each VU1 program with a chain of VIF MPG packets starting at micro address 0.
Bytes above a program's end are leftovers from earlier programs and are never executed, so a program
is identified by its own bytes only (see vu1_aot.cpp, program lookup).

Entry points of a program are:
  * jump-table slots: 'B' pairs (upper NOP) in the first 0x200 bytes (targets come from VU data);
  * resume points: the pair after an E-bit pair's delay slot (MSCNT continues there).
Every recorded runtime entry so far (117 of 117) is one of the two.

Usage: python extract_programs.py <SLUS_203.86> <out_dir>
Writes prog_<elfoff>.bin (16 KB, zero beyond the program) and programs.txt (off end fnv entries...).
"""
import os, struct, sys
sys.path.insert(0, os.path.dirname(__file__))
from vudecode import Pair

MPG = 0x4A
SCAN_LO, SCAN_HI = 0x1b4000, 0x1de000   # the microcode block in the ELF


def fnv(b):
    h = 1469598103934665603
    for x in b:
        h = ((h ^ x) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def programs(elf):
    pk = []
    for off in range(SCAN_LO, SCAN_HI, 4):
        w = struct.unpack_from('<I', elf, off)[0]
        if (w >> 24) & 0x7F != MPG:
            continue
        num = (w >> 16) & 0xFF or 256
        addr = (w & 0xFFFF) * 8
        if addr + num * 8 <= 0x4000:
            pk.append((off, addr, num))
    out = []
    for off, addr, num in pk:
        if addr == 0:
            out.append([off, bytearray(0x4000), 0])
        if out:
            p = out[-1]
            p[1][addr:addr + num * 8] = elf[off + 4:off + 4 + num * 8]
            p[2] = max(p[2], addr + num * 8)
    return [(o, bytes(img), end) for o, img, end in out]


def static_entries(img, end):
    from vu1aot import Program, BRANCHES
    entries = {0}
    for pc in range(0, min(0x200, end), 8):
        tp = Pair(img, pc)
        if not tp.ibit and tp.low == 'B' and tp.up == 'NOP':
            entries.add(pc)
    while True:
        prog = Program(img, entries)
        new = {pc + 16 for pc, p in prog.pairs.items() if p.ebit and pc + 16 < end} - entries
        if not new:
            return sorted(entries), prog
        entries |= new


def main():
    elf = open(sys.argv[1], 'rb').read()
    out = sys.argv[2]
    os.makedirs(out, exist_ok=True)
    lines = []
    for off, img, end in programs(elf):
        ents, prog = static_entries(img, end)
        reach = max(prog.pairs) + 8
        assert reach <= end, 'program 0x%x reaches 0x%x past its end 0x%x' % (off, reach, end)
        open(os.path.join(out, 'prog_%06x.bin' % off), 'wb').write(img)
        lines.append('%06x %04x %016x %s' % (off, end, fnv(img[:end]), ' '.join('%04x' % e for e in ents)))
        print('prog 0x%06x end 0x%04x entries %3d pairs %4d' % (off, end, len(ents), len(prog.pairs)))
    open(os.path.join(out, 'programs.txt'), 'w').write('\n'.join(lines) + '\n')


if __name__ == '__main__':
    main()
