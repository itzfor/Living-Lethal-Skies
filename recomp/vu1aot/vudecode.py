# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""VU1 microcode decoder + CFG builder shared by the AOT translator (mirrors ps2_vu1_*.cpp)."""
import struct

def u32(b, o): return struct.unpack_from('<I', b, o)[0]

UPPER_BC = {0x00:'ADDbc',0x04:'SUBbc',0x08:'MADDbc',0x0C:'MSUBbc',0x10:'MAXbc',0x14:'MINIbc',0x18:'MULbc'}
UPPER_OP = {0x1C:'MULq',0x1D:'MAXi',0x1E:'MULi',0x1F:'MINIi',0x20:'ADDq',0x21:'MADDq',0x22:'ADDi',0x23:'MADDi',
            0x24:'SUBq',0x25:'MSUBq',0x26:'SUBi',0x27:'MSUBi',0x28:'ADD',0x29:'MADD',0x2A:'MUL',0x2B:'MAX',
            0x2C:'SUB',0x2D:'MSUB',0x2E:'OPMSUB',0x2F:'MINI'}
UPPER_SP = {0x10:'ITOF0',0x11:'ITOF4',0x12:'ITOF12',0x13:'ITOF15',0x14:'FTOI0',0x15:'FTOI4',0x16:'FTOI12',0x17:'FTOI15',
            0x1C:'MULAq',0x1D:'ABS',0x1E:'MULAi',0x1F:'CLIP',0x20:'ADDAq',0x21:'MADDAq',0x22:'ADDAi',0x23:'MADDAi',
            0x24:'SUBAq',0x25:'MSUBAq',0x26:'SUBAi',0x27:'MSUBAi',0x28:'ADDA',0x29:'MADDA',0x2A:'MULA',0x2C:'SUBA',
            0x2D:'MSUBA',0x2E:'OPMULA',0x2F:'NOP',0x30:'NOP'}
UPPER_SP_BC = {0x00:'ADDAbc',0x04:'SUBAbc',0x08:'MADDAbc',0x0C:'MSUBAbc',0x18:'MULAbc'}

def upper_name(w):
    op = w & 0x3F
    if op < 0x1C:
        return UPPER_BC[op & 0x3C]
    if op < 0x30:
        return UPPER_OP[op]
    if op >= 0x3C:
        sp = (w & 3) | ((w >> 4) & 0x7C)
        if sp < 0x10 or 0x18 <= sp <= 0x1B:
            return UPPER_SP_BC[sp & 0x3C]
        return UPPER_SP.get(sp, 'RESERVED')
    return 'RESERVED'

LOWER_HI = {0x00:'LQ',0x01:'SQ',0x04:'ILW',0x05:'ISW',0x08:'IADDIU',0x09:'ISUBIU',0x10:'FCEQ',0x11:'FCSET',0x12:'FCAND',
            0x13:'FCOR',0x14:'FSEQ',0x15:'FSSET',0x16:'FSAND',0x17:'FSOR',0x18:'FMEQ',0x1A:'FMAND',0x1B:'FMOR',0x1C:'FCGET',
            0x20:'B',0x21:'BAL',0x24:'JR',0x25:'JALR',0x28:'IBEQ',0x29:'IBNE',0x2C:'IBLTZ',0x2D:'IBGTZ',0x2E:'IBLEZ',0x2F:'IBGEZ'}
LOWER_FN = {0x30:'IADD',0x31:'ISUB',0x32:'IADDI',0x34:'IAND',0x35:'IOR'}
LOWER_SP = {0x30:'MOVE',0x31:'MR32',0x34:'LQI',0x35:'SQI',0x36:'LQD',0x37:'SQD',0x38:'DIV',0x39:'SQRT',0x3A:'RSQRT',
            0x3B:'WAITQ',0x3C:'MTIR',0x3D:'MFIR',0x3E:'ILWR',0x3F:'ISWR',0x40:'RNEXT',0x41:'RGET',0x42:'RINIT',0x43:'RXOR',
            0x64:'MFP',0x68:'XTOP',0x69:'XITOP',0x6C:'XGKICK',0x70:'ESADD',0x71:'ERSADD',0x72:'ELENG',0x73:'ERLENG',
            0x74:'EATANxy',0x75:'EATANxz',0x76:'ESUM',0x78:'ESQRT',0x79:'ERSQRT',0x7A:'ERCPR',0x7B:'WAITP',0x7C:'ESIN',
            0x7D:'EATAN',0x7E:'EEXP'}

def lower_name(w):
    if w == 0 or w == 0x8000033C:
        return 'NOP'
    hi = (w >> 25) & 0x7F
    if hi in LOWER_HI:
        return LOWER_HI[hi]
    if hi == 0x40:
        fn = w & 0x3F
        if fn in LOWER_FN:
            return LOWER_FN[fn]
        if fn >= 0x3C:
            return LOWER_SP.get((w & 3) | ((w >> 4) & 0x7C), 'RESERVED')
    return 'RESERVED'

BRANCHES = {'B','BAL','JR','JALR','IBEQ','IBNE','IBLTZ','IBGTZ','IBLEZ','IBGEZ'}
COND_BR = {'IBEQ','IBNE','IBLTZ','IBGTZ','IBLEZ','IBGEZ'}

def imm11(w):
    v = w & 0x7FF
    return v - 0x800 if v & 0x400 else v

class Pair:
    def __init__(self, img, pc):
        self.pc = pc
        self.lo = u32(img, pc)
        self.hi = u32(img, pc + 4)
        self.ibit = bool(self.hi & 0x80000000)
        self.ebit = bool(self.hi & 0x40000000)
        self.dbit = bool(self.hi & 0x10000000)
        self.tbit = bool(self.hi & 0x08000000)
        self.up = upper_name(self.hi)
        self.low = 'IMM' if self.ibit else lower_name(self.lo)
    def branch_target(self):
        return (self.pc + 8 + imm11(self.lo) * 8) & 0x3FFF

def reachable(img, entries):
    """Walk code from entries. Returns (pcs set, jr_return_targets, problems)."""
    seen, work, rets, problems = set(), list(entries), set(), []
    while work:
        pc = work.pop()
        while pc not in seen:
            if pc + 8 > len(img):
                problems.append(('pc out of range', pc)); break
            seen.add(pc)
            p = Pair(img, pc)
            if p.up == 'RESERVED' or p.low == 'RESERVED':
                problems.append(('reserved', pc, hex(p.lo), hex(p.hi))); break
            if p.low in BRANCHES:
                ds = pc + 8
                if ds not in seen:
                    seen.add(ds)
                    d = Pair(img, ds)
                    if d.low in BRANCHES:
                        problems.append(('branch in delay slot', pc))
                    if d.ebit or p.ebit:
                        pass
                if p.low in ('BAL', 'JALR'):
                    rets.add(pc + 16)
                    work.append(pc + 16)
                if p.low in ('B', 'BAL') or p.low in COND_BR:
                    work.append(p.branch_target())
                if p.low in COND_BR:
                    work.append(pc + 16)
                break
            if p.ebit:
                seen.add(pc + 8)  # delay slot of the end bit
                break
            pc += 8
    return seen, rets, problems
