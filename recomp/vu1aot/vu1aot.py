# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""VU1 ahead-of-time translator: dumped VU1 micro-memory images -> native C++.

Semantics mirror ps2xRuntime/src/lib/vu/ps2_vu1_*.cpp (fast path): FMAC operands are
normalized, results are normalized per destination lane, VI writes are truncated to 16 bits.
Timing is static per basic block (scoreboard simulated at translation time, like microVU);
Q, P, MAC flags and CLIP flags keep their latencies against a cycle counter.

usage: python vu1aot.py <dumpdir> <out.cpp>
"""
import os
import struct
import sys
import collections

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from vudecode import Pair, BRANCHES, COND_BR, imm11  # noqa: E402

LANES = 'xyzw'


def lane_bit(c):
    return 1 << (3 - c)


def lanes_of(mask):
    return [c for c in range(4) if mask & lane_bit(c)]


def DEST(w): return (w >> 21) & 0xF
def FT(w): return (w >> 16) & 0x1F
def FS(w): return (w >> 11) & 0x1F
def FD(w): return (w >> 6) & 0x1F
def VIT(w): return (w >> 16) & 0xF
def VIS(w): return (w >> 11) & 0xF
def VID(w): return (w >> 6) & 0xF


def special(w):
    return (w & 3) | ((w >> 4) & 0x7C)


def image_hash(img):
    h = 1469598103934665603
    for b in img:
        h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def fnum(v):
    """C++ float literal for a Python float."""
    return repr(float(v)) + 'f'


# ---------------------------------------------------------------------------
# Usage (mirrors decodeUpperUsage / decodeLowerUsage) for static timing
# ---------------------------------------------------------------------------
class Usage:
    def __init__(self):
        self.vf_reads = []      # (reg, lanes)
        self.vf_write = None    # (reg, lanes, latency)
        self.vi_reads = set()
        self.vi_write = None    # (reg, latency)
        self.acc_read = 0
        self.acc_write = 0


MADD_LIKE = {0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x21, 0x23, 0x25, 0x27, 0x29, 0x2D, 0x2E}


def upper_usage(w):
    u = Usage()
    op = w & 0x3F
    dest, fs, ft, fd = DEST(w), FS(w), FT(w), FD(w)

    def rd(reg, lanes):
        if lanes:
            u.vf_reads.append((reg, lanes))

    if op <= 0x2F:
        rd(fs, dest)
        if fd and dest:
            u.vf_write = (fd, dest, 4)
        if op <= 0x1B:
            rd(ft, lane_bit(op & 3))
        elif op >= 0x28:
            rd(ft, 0xE if op == 0x2E else dest)
        if op in MADD_LIKE:
            u.acc_read = dest
        return u
    sp = special(w)
    writes_acc = sp <= 0x0F or 0x18 <= sp <= 0x1C or sp == 0x1E or 0x20 <= sp <= 0x2A or 0x2C <= sp <= 0x2E
    if writes_acc:
        rd(fs, dest)
        if sp <= 0x1B:
            rd(ft, lane_bit(sp & 3))
        elif 0x28 <= sp <= 0x2E:
            rd(ft, 0xE if sp == 0x2E else dest)
        u.acc_write = dest
        if 0x08 <= sp <= 0x0F or sp in (0x21, 0x23, 0x25, 0x27, 0x29, 0x2D):
            u.acc_read = dest
    elif 0x10 <= sp <= 0x17 or sp == 0x1D:
        rd(fs, dest)
        if ft and dest:
            u.vf_write = (ft, dest, 4)
    elif sp == 0x1F:
        rd(fs, 0xE)
        rd(ft, 0x1)
    return u


def lower_usage(p):
    u = Usage()
    if p.ibit or p.low == 'NOP':
        return u
    w = p.lo
    n = p.low
    vfT, vfS, viT, viS, viD, dest = FT(w), FS(w), VIT(w), VIS(w), VID(w), DEST(w)

    def rvi(r):
        if r:
            u.vi_reads.add(r)

    def wvi(r, lat):
        if r:
            u.vi_write = (r, lat)

    def rvf(reg, lanes):
        if lanes:
            u.vf_reads.append((reg, lanes))

    def wvf(reg, lanes, lat):
        if reg and lanes:
            u.vf_write = (reg, lanes, lat)

    comp = lambda: lane_bit((w >> 21) & 3)
    ftf = lambda: lane_bit((w >> 23) & 3)
    if n == 'LQ':
        rvi(viS); wvf(vfT, dest, 4)
    elif n == 'SQ':
        rvi(viT); rvf(vfS, dest)
    elif n == 'ILW':
        rvi(viS); wvi(viT, 4)
    elif n == 'ISW':
        rvi(viS); rvi(viT)
    elif n in ('IADDIU', 'ISUBIU'):
        rvi(viS); wvi(viT, 1)
    elif n in ('FCEQ', 'FCAND', 'FCOR'):
        wvi(1, 1)
    elif n in ('FSEQ', 'FSAND', 'FSOR', 'FCGET'):
        wvi(viT, 1)
    elif n in ('FMEQ', 'FMAND', 'FMOR'):
        rvi(viS); wvi(viT, 1)
    elif n == 'BAL':
        wvi(viT, 1)
    elif n == 'JR':
        rvi(viS)
    elif n == 'JALR':
        rvi(viS); wvi(viT, 1)
    elif n in ('IBEQ', 'IBNE'):
        rvi(viS); rvi(viT)
    elif n in ('IBLTZ', 'IBGTZ', 'IBLEZ', 'IBGEZ'):
        rvi(viS)
    elif n in ('IADD', 'ISUB', 'IAND', 'IOR'):
        rvi(viS); rvi(viT); wvi(viD, 1)
    elif n == 'IADDI':
        rvi(viS); wvi(viT, 1)
    elif n in ('MOVE', 'MR32'):
        rvf(vfS, 0xF if n == 'MR32' else dest); wvf(vfT, dest, 4)
    elif n in ('LQI', 'LQD'):
        rvi(viS); wvi(viS, 1); wvf(vfT, dest, 4)
    elif n in ('SQI', 'SQD'):
        rvi(viT); wvi(viT, 1); rvf(vfS, dest)
    elif n == 'DIV' or n == 'RSQRT':
        rvf(vfS, comp()); rvf(vfT, ftf())
    elif n == 'SQRT':
        rvf(vfT, ftf())
    elif n == 'MTIR':
        rvf(vfS, comp()); wvi(viT, 1)
    elif n == 'MFIR':
        rvi(viS); wvf(vfT, dest, 4)
    elif n == 'ILWR':
        rvi(viS); wvi(viT, 4)
    elif n == 'ISWR':
        rvi(viS); rvi(viT)
    elif n in ('RNEXT', 'RGET', 'MFP'):
        wvf(vfT, dest, 4)
    elif n in ('RINIT', 'RXOR'):
        rvf(vfS, comp())
    elif n in ('XTOP', 'XITOP'):
        wvi(viT, 1)
    elif n == 'XGKICK':
        rvi(viS)
    elif n in ('ESADD', 'ERSADD', 'ELENG', 'ERLENG'):
        rvf(vfS, 0xE)
    elif n == 'ESUM':
        rvf(vfS, 0xF)
    elif n in ('ESQRT', 'ERSQRT', 'ERCPR', 'ESIN', 'EATAN', 'EEXP'):
        rvf(vfS, comp())
    elif n == 'EATANxy':
        rvf(vfS, 0xC)
    elif n == 'EATANxz':
        rvf(vfS, 0xA)
    return u


# Lower ops whose VI write is visible to the *next* branch only as the old value.
DELAYS_BRANCH = {'IADDIU', 'ISUBIU', 'IADD', 'ISUB', 'IAND', 'IOR', 'IADDI', 'LQI', 'LQD', 'SQI', 'SQD', 'MTIR'}
FLAG_READS = {'FMEQ', 'FMAND', 'FMOR', 'FSEQ', 'FSAND', 'FSOR'}
FMAC_FLAG_UPPER = None  # computed per pair


def upper_writes_flags(p):
    """True if the upper op updates MAC/status (applyFmacDest*) with a non-zero dest."""
    w = p.hi
    op = w & 0x3F
    dest = DEST(w)
    if dest == 0:
        return False
    if op <= 0x2F:
        return not (0x10 <= op <= 0x17 or op in (0x1D, 0x1F, 0x2B, 0x2F))
    sp = special(w)
    return sp <= 0x0F or 0x18 <= sp <= 0x1C or sp == 0x1E or 0x20 <= sp <= 0x2A or 0x2C <= sp <= 0x2E


def upper_reads_q(p):
    w = p.hi
    op = w & 0x3F
    sel = special(w) if op >= 0x3C else op
    return sel in (0x1C, 0x20, 0x21, 0x24, 0x25)


# ---------------------------------------------------------------------------
# Program structure
# ---------------------------------------------------------------------------
class Program:
    def __init__(self, img, entries):
        self.img = img
        self.entries = sorted(entries)
        self.pairs = {}
        self.leaders = set(entries)
        self.ret_targets = set()
        self._walk()

    def P(self, pc):
        if pc not in self.pairs:
            self.pairs[pc] = Pair(self.img, pc)
        return self.pairs[pc]

    def _walk(self):
        seen = set()
        work = list(self.entries)
        while work:
            pc = work.pop()
            while pc not in seen:
                seen.add(pc)
                p = self.P(pc)
                assert p.up != 'RESERVED' and p.low != 'RESERVED', hex(pc)
                if p.low in BRANCHES or p.ebit:
                    ds = self.P(pc + 8)
                    assert ds.low not in BRANCHES, 'branch in delay slot at %x' % pc
                    if p.low in ('BAL', 'JALR'):
                        self.ret_targets.add(pc + 16)
                    succ = []
                    if p.low in ('B', 'BAL') or p.low in COND_BR:
                        succ.append(p.branch_target())
                    if p.low in COND_BR or p.low in ('BAL', 'JALR'):
                        succ.append(pc + 16)
                    if p.ebit and p.low not in BRANCHES:
                        succ = []
                    for s in succ:
                        self.leaders.add(s)
                        work.append(s)
                    break
                pc += 8
        self.leaders |= self.ret_targets
        # Build blocks: leader -> list of pcs, plus terminator info.
        self.blocks = {}
        for lead in sorted(self.leaders):
            pcs = []
            pc = lead
            while True:
                p = self.P(pc)
                pcs.append(pc)
                if p.low in BRANCHES or p.ebit:
                    pcs.append(pc + 8)
                    break
                pc += 8
                if pc in self.leaders:
                    break
            self.blocks[lead] = pcs

    def successors(self, lead):
        pcs = self.blocks[lead]
        last = pcs[-1]
        p = self.P(pcs[-2]) if len(pcs) >= 2 and (self.P(pcs[-2]).low in BRANCHES or self.P(pcs[-2]).ebit) else None
        if p is None:
            return [last + 8]
        if p.ebit:
            return []
        if p.low == 'B':
            return [p.branch_target()]
        if p.low == 'BAL':
            return [p.branch_target()]
        if p.low in COND_BR:
            return [p.branch_target(), p.pc + 16]
        return sorted(self.ret_targets)  # JR / JALR: any return target

    def predecessors(self):
        preds = collections.defaultdict(list)
        for lead in self.blocks:
            for s in self.successors(lead):
                if s in self.blocks:
                    preds[s].append(lead)
        return preds


# ---------------------------------------------------------------------------
# Static timing (scoreboard per block, entry state joined over predecessors)
# ---------------------------------------------------------------------------
def simulate_block(prog, lead, entry):
    """entry: dict key->remaining cycles. Returns (stalls per pc, exit dict)."""
    ready = dict(entry)  # key -> ready cycle relative to block start
    t = 0
    stalls = {}
    for pc in prog.blocks[lead]:
        p = prog.P(pc)
        uu, lu = upper_usage(p.hi), lower_usage(p)
        issue = t
        for u in (uu, lu):
            for reg, lanes in u.vf_reads:
                for c in lanes_of(lanes):
                    issue = max(issue, ready.get(('vf', reg, c), 0))
            for r in u.vi_reads:
                issue = max(issue, ready.get(('vi', r), 0))
            for c in lanes_of(u.acc_read):
                issue = max(issue, ready.get(('acc', c), 0))
        stalls[pc] = issue - t
        lw = lu.vf_write
        uw = uu.vf_write
        if lw and not (uw and uw[0] == lw[0]):
            for c in lanes_of(lw[1]):
                ready[('vf', lw[0], c)] = issue + lw[2]
        if uw:
            for c in lanes_of(uw[1]):
                ready[('vf', uw[0], c)] = issue + uw[2]
        if lu.vi_write:
            ready[('vi', lu.vi_write[0])] = issue + lu.vi_write[1]
        for c in lanes_of(uu.acc_write):
            ready[('acc', c)] = issue + 1
        t = issue + 1
    exit_state = {k: v - t for k, v in ready.items() if v - t > 0}
    return stalls, exit_state


def compute_timing(prog):
    preds = prog.predecessors()
    entry = {lead: {} for lead in prog.blocks}
    exits = {}
    stalls = {}
    changed = True
    rounds = 0
    while changed and rounds < 50:
        changed = False
        rounds += 1
        for lead in sorted(prog.blocks):
            e = {}
            for pr in preds.get(lead, []):
                for k, v in exits.get(pr, {}).items():
                    e[k] = max(e.get(k, 0), v)
            if lead in prog.entries:
                pass  # program entry: pipelines are flushed, join with empty state (no-op for max)
            if e != entry[lead] or lead not in exits:
                entry[lead] = e
                st, ex = simulate_block(prog, lead, e)
                stalls[lead] = st
                if ex != exits.get(lead):
                    exits[lead] = ex
                    changed = True
    return stalls


# ---------------------------------------------------------------------------
# MAC-flag liveness: which FMAC ops must publish flags
# ---------------------------------------------------------------------------
def compute_flag_needs(prog):
    preds = prog.predecessors()
    pos = {}
    for lead, pcs in prog.blocks.items():
        for i, pc in enumerate(pcs):
            pos.setdefault(pc, []).append((lead, i))
    needed = set()

    def walk_back(lead, idx, back, stop_at_first_fmac_any_distance):
        # iterative DFS over (block, index, back) states
        stack = [(lead, idx, back)]
        visited = set()
        while stack:
            lead, idx, back = stack.pop()
            key = (lead, idx, min(back, 4))
            if key in visited:
                continue
            visited.add(key)
            pcs = prog.blocks[lead]
            stop = False
            i = idx
            while i >= 0:
                p = prog.P(pcs[i])
                if upper_writes_flags(p):
                    needed.add(pcs[i])
                    if stop_at_first_fmac_any_distance or back >= 4:
                        stop = True
                        break
                back += 1
                i -= 1
            if stop:
                continue
            for pr in preds.get(lead, []):
                stack.append((pr, len(prog.blocks[pr]) - 1, back))

    for lead, pcs in prog.blocks.items():
        for i, pc in enumerate(pcs):
            p = prog.P(pc)
            if not p.ibit and p.low in FLAG_READS:
                # The read itself happens at issue; ops at distance 0 (same pair upper) are 0 back.
                # Same-pair upper executes before lower but its flags land 4 cycles later.
                walk_back(lead, i - 1, 1, False)
        # Program exit: last FMAC on every path is what the next program sees after the flush.
        last = prog.P(pcs[-2]) if len(pcs) >= 2 else None
        if last is not None and last.ebit:
            walk_back(lead, len(pcs) - 1, 0, True)
    return needed


# ---------------------------------------------------------------------------
# C++ emission
# ---------------------------------------------------------------------------
PROMOTE = True
TIMING_TOKENS = ('VU_', 'c.cyc', 'c.kick', 'vuDivAot', 'vuSqrtAot', 'vuRsqrtAot', 'vuQueuePAot', 'vu1Aot', 'Handoff', 'goto done')


def vstore(dst, vexpr, cl):
    imm = sum(1 << c for c in cl)
    if imm == 0xF:
        return '_mm_storeu_ps(%s, %s);' % (dst, vexpr)
    return '_mm_storeu_ps(%s, _mm_blend_ps(VL(%s), %s, 0x%X));' % (dst, dst, vexpr, imm)


class Emitter:
    def __init__(self, prog, name):
        self.prog = prog
        self.name = name
        self.out = []
        self.stalls = {}
        st = compute_timing(prog)
        for lead, d in st.items():
            for pc, s in d.items():
                self.stalls[(lead, pc)] = s
        self.flag_needed = compute_flag_needs(prog)

    def w(self, s):
        self.out.append(s)

    # -- upper -------------------------------------------------------------
    def emit_upper(self, p):
        """Returns (lines, writeback_lines). Computes into temps u0..u3 / acc temps."""
        w = p.hi
        op = w & 0x3F
        dest, fs, ft, fd = DEST(w), FS(w), FT(w), FD(w)
        L, WB = [], []
        self.up_write = None
        if p.up == 'NOP':
            return L, WB
        flags = upper_writes_flags(p) and p.pc in self.flag_needed
        vs = lambda c: 'N(st.vf[%d][%d])' % (fs, c)
        vt = lambda c: 'N(st.vf[%d][%d])' % (ft, c)
        acc = lambda c: 'N(st.acc[%d])' % c
        if upper_reads_q(p):
            L.append('VU_COMMITQ(c);')
        q = 'N(st.q)'
        i = 'N(st.i)'

        sp = special(w) if op >= 0x3C else None
        to_acc = False
        target = fd
        normalize = True
        exprs = {}
        name = p.up
        cl = lanes_of(dest)

        def bc_val(sel):
            return vt(sel & 3)

        if op < 0x1C:
            kind = op & 0x3C
            b = bc_val(op)
            L.append('const float bc = %s;' % b)
            for c in cl:
                exprs[c] = {0x00: '%s + bc', 0x04: '%s - bc', 0x08: None, 0x0C: None,
                            0x10: None, 0x14: None, 0x18: '%s * bc'}[kind]
                if kind == 0x08:
                    exprs[c] = '%s + %s * bc' % (acc(c), vs(c))
                elif kind == 0x0C:
                    exprs[c] = '%s - %s * bc' % (acc(c), vs(c))
                elif kind == 0x10:
                    exprs[c] = 'vmax(%s, bc)' % vs(c)
                elif kind == 0x14:
                    exprs[c] = 'vmin(%s, bc)' % vs(c)
                else:
                    exprs[c] = exprs[c] % vs(c)
            normalize = kind not in (0x10, 0x14)
        elif op < 0x30:
            T = {
                0x1C: lambda c: '%s * %s' % (vs(c), q),
                0x1D: lambda c: 'vmax(%s, %s)' % (vs(c), i),
                0x1E: lambda c: '%s * %s' % (vs(c), i),
                0x1F: lambda c: 'vmin(%s, %s)' % (vs(c), i),
                0x20: lambda c: '%s + %s' % (vs(c), q),
                0x21: lambda c: '%s + %s * %s' % (acc(c), vs(c), q),
                0x22: lambda c: '%s + %s' % (vs(c), i),
                0x23: lambda c: '%s + %s * %s' % (acc(c), vs(c), i),
                0x24: lambda c: '%s - %s' % (vs(c), q),
                0x25: lambda c: '%s - %s * %s' % (acc(c), vs(c), q),
                0x26: lambda c: '%s - %s' % (vs(c), i),
                0x27: lambda c: '%s - %s * %s' % (acc(c), vs(c), i),
                0x28: lambda c: '%s + %s' % (vs(c), vt(c)),
                0x29: lambda c: '%s + %s * %s' % (acc(c), vs(c), vt(c)),
                0x2A: lambda c: '%s * %s' % (vs(c), vt(c)),
                0x2B: lambda c: 'vmax(%s, %s)' % (vs(c), vt(c)),
                0x2C: lambda c: '%s - %s' % (vs(c), vt(c)),
                0x2D: lambda c: '%s - %s * %s' % (acc(c), vs(c), vt(c)),
                0x2E: lambda c: ['%s - %s * %s' % (acc(0), vs(1), vt(2)), '%s - %s * %s' % (acc(1), vs(2), vt(0)),
                                 '%s - %s * %s' % (acc(2), vs(0), vt(1)), '0.0f'][c],
                0x2F: lambda c: 'vmin(%s, %s)' % (vs(c), vt(c)),
            }[op]
            for c in cl:
                exprs[c] = T(c)
            normalize = op not in (0x1D, 0x1F, 0x2B, 0x2F)
        else:
            if sp <= 0x0F or 0x18 <= sp <= 0x1B:
                kind = sp & 0x3C
                L.append('const float bc = %s;' % bc_val(sp))
                for c in cl:
                    exprs[c] = {0x00: '%s + bc' % vs(c), 0x04: '%s - bc' % vs(c),
                                0x08: '%s + %s * bc' % (acc(c), vs(c)), 0x0C: '%s - %s * bc' % (acc(c), vs(c)),
                                0x18: '%s * bc' % vs(c)}[kind]
                to_acc = True
            elif 0x10 <= sp <= 0x13:
                div = {0x10: None, 0x11: '16.0f', 0x12: '4096.0f', 0x13: '32768.0f'}[sp]
                for c in cl:
                    e = 'static_cast<float>(bits_i(st.vf[%d][%d]))' % (fs, c)
                    exprs[c] = e if div is None else '%s / %s' % (e, div)
                target, normalize = ft, False
            elif 0x14 <= sp <= 0x17:
                scale = {0x14: '1.0f', 0x15: '16.0f', 0x16: '4096.0f', 0x17: '32768.0f'}[sp]
                for c in cl:
                    exprs[c] = 'i_bits(vuFloatToIntAot(%s, %s))' % (vs(c), scale)
                target, normalize = ft, False
            elif sp == 0x1D:
                for c in cl:
                    exprs[c] = 'std::fabs(%s)' % vs(c)
                target, normalize = ft, False
            elif sp == 0x1F:
                L.append('VU_CLIP(c, st.vf[%d], st.vf[%d]);' % (fs, ft))
                return L, WB
            elif sp in (0x2F, 0x30):
                return L, WB
            else:
                T = {
                    0x1C: lambda c: '%s * %s' % (vs(c), q),
                    0x1E: lambda c: '%s * %s' % (vs(c), i),
                    0x20: lambda c: '%s + %s' % (vs(c), q),
                    0x21: lambda c: '%s + %s * %s' % (acc(c), vs(c), q),
                    0x22: lambda c: '%s + %s' % (vs(c), i),
                    0x23: lambda c: '%s + %s * %s' % (acc(c), vs(c), i),
                    0x24: lambda c: '%s - %s' % (vs(c), q),
                    0x25: lambda c: '%s - %s * %s' % (acc(c), vs(c), q),
                    0x26: lambda c: '%s - %s' % (vs(c), i),
                    0x27: lambda c: '%s - %s * %s' % (acc(c), vs(c), i),
                    0x28: lambda c: '%s + %s' % (vs(c), vt(c)),
                    0x29: lambda c: '%s + %s * %s' % (acc(c), vs(c), vt(c)),
                    0x2A: lambda c: '%s * %s' % (vs(c), vt(c)),
                    0x2C: lambda c: '%s - %s' % (vs(c), vt(c)),
                    0x2D: lambda c: '%s - %s * %s' % (acc(c), vs(c), vt(c)),
                    0x2E: lambda c: ['%s * %s' % (vs(1), vt(2)), '%s * %s' % (vs(2), vt(0)),
                                     '%s * %s' % (vs(0), vt(1)), '0.0f'][c],
                }[sp]
                for c in cl:
                    exprs[c] = T(c)
                to_acc = True

        if not cl:
            return L, WB
        # Flag-producing ops use the SIMD form too: vuPushFlagsVec derives Z/S/O per lane from the result
        # vector, which equals R()'s flags under DAZ|FTZ (denormal results are already zero).
        simd = self.simd_upper(p, op, sp, fs, ft, cl)
        if simd is not None:
            L = [x for x in L if not x.startswith('const float bc = ')]  # scalar broadcast unused by SIMD form
            expr, norm, mask_w0 = simd
            if norm:
                expr = 'VN(%s)' % expr
            if mask_w0:
                expr = '_mm_and_ps(%s, _mm_castsi128_ps(_mm_set_epi32(0, -1, -1, -1)))' % expr
            L.append('const __m128 uv = %s;' % expr)
            if flags:
                L.append('VU_PUSHFLAGS_V(c, 0x%X, uv);' % dest)
            imm = sum(1 << c for c in cl)
            dst = 'st.acc' if to_acc else ('st.vf[%d]' % target if target != 0 else None)
            is_ftoi_v = sp is not None and 0x14 <= sp <= 0x17
            self.up_write = ('acc' if to_acc else target, imm == 0xF, not is_ftoi_v)
            if dst is not None:
                if imm == 0xF:
                    WB.append('_mm_storeu_ps(%s, uv);' % dst)
                else:
                    WB.append('_mm_storeu_ps(%s, _mm_blend_ps(VL(%s), uv, 0x%X));' % (dst, dst, imm))
            return L, WB
        if normalize:
            if flags:
                L.append('uint32_t lf0 = 0, lf1 = 0, lf2 = 0, lf3 = 0;')
            for c in cl:
                if flags:
                    L.append('const float u%d = R(%s, lf%d);' % (c, exprs[c], c))
                else:
                    L.append('const float u%d = RN(%s);' % (c, exprs[c]))
            if flags:
                L.append('VU_PUSHFLAGS(c, 0x%X, lf0, lf1, lf2, lf3);' % dest)
        else:
            for c in cl:
                L.append('const float u%d = %s;' % (c, exprs[c]))
        packed = '_mm_setr_ps(%s)' % ', '.join(('u%d' % c) if c in cl else '0.0f' for c in range(4))
        is_ftoi = sp is not None and 0x14 <= sp <= 0x17
        self.up_write = ('acc' if to_acc else target, len(cl) == 4, not is_ftoi)
        if to_acc:
            WB.append(vstore('st.acc', packed, cl))
        elif target != 0:
            WB.append(vstore('st.vf[%d]' % target, packed, cl))
        return L, WB

    def vsrc(self, r):
        # Registers holding a value produced by a normalizing op in this block need no operand normalization.
        if r == 0 or r in self.norm:
            return 'VL(st.vf[%d])' % r
        return 'VN(VL(st.vf[%d]))' % r

    def apply_write(self, wr):
        if not wr:
            return
        key, full, nrm = wr
        if key == 0:
            return
        if nrm and (full or key in self.norm):
            self.norm.add(key)
        else:
            self.norm.discard(key)

    def simd_upper(self, p, op, sp, fs, ft, cl):
        """4-lane form of the plain arithmetic upper ops: (expr, normalize_result, zero_w) or None."""
        S = self.vsrc(fs)
        T = self.vsrc(ft)
        A = 'VL(st.acc)' if 'acc' in self.norm else 'VN(VL(st.acc))'
        Q = '_mm_set1_ps(N(st.q))'
        I = '_mm_set1_ps(N(st.i))'
        bc = lambda sel: 'VBC(%s, %d)' % (T, sel & 3)
        add = lambda a, b: '_mm_add_ps(%s, %s)' % (a, b)
        sub = lambda a, b: '_mm_sub_ps(%s, %s)' % (a, b)
        mul = lambda a, b: '_mm_mul_ps(%s, %s)' % (a, b)
        mx = lambda a, b: '_mm_max_ps(%s, %s)' % (a, b)
        mn = lambda a, b: '_mm_min_ps(%s, %s)' % (a, b)
        # OPMULA/OPMSUB lanes: x = s.y*t.z, y = s.z*t.x, z = s.x*t.y
        Syzx = '_mm_shuffle_ps(%s, %s, _MM_SHUFFLE(3, 0, 2, 1))' % (S, S)
        Tzxy = '_mm_shuffle_ps(%s, %s, _MM_SHUFFLE(3, 1, 0, 2))' % (T, T)
        if op < 0x1C:
            kind, b = op & 0x3C, bc(op)
            return {0x00: (add(S, b), True, False), 0x04: (sub(S, b), True, False),
                    0x08: (add(A, mul(S, b)), True, False), 0x0C: (sub(A, mul(S, b)), True, False),
                    0x10: (mx(S, b), False, False), 0x14: (mn(S, b), False, False),
                    0x18: (mul(S, b), True, False)}[kind]
        if op < 0x30:
            return {
                0x1C: (mul(S, Q), True, False), 0x1D: (mx(S, I), False, False), 0x1E: (mul(S, I), True, False),
                0x1F: (mn(S, I), False, False), 0x20: (add(S, Q), True, False), 0x21: (add(A, mul(S, Q)), True, False),
                0x22: (add(S, I), True, False), 0x23: (add(A, mul(S, I)), True, False), 0x24: (sub(S, Q), True, False),
                0x25: (sub(A, mul(S, Q)), True, False), 0x26: (sub(S, I), True, False), 0x27: (sub(A, mul(S, I)), True, False),
                0x28: (add(S, T), True, False), 0x29: (add(A, mul(S, T)), True, False), 0x2A: (mul(S, T), True, False),
                0x2B: (mx(S, T), False, False), 0x2C: (sub(S, T), True, False), 0x2D: (sub(A, mul(S, T)), True, False),
                0x2E: (sub(A, mul(Syzx, Tzxy)), True, 3 in cl), 0x2F: (mn(S, T), False, False),
            }[op]
        if sp <= 0x0F or 0x18 <= sp <= 0x1B:
            kind, b = sp & 0x3C, bc(sp)
            return {0x00: (add(S, b), True, False), 0x04: (sub(S, b), True, False),
                    0x08: (add(A, mul(S, b)), True, False), 0x0C: (sub(A, mul(S, b)), True, False),
                    0x18: (mul(S, b), True, False)}[kind]
        table = {
            0x1C: mul(S, Q), 0x1E: mul(S, I), 0x20: add(S, Q), 0x21: add(A, mul(S, Q)), 0x22: add(S, I),
            0x23: add(A, mul(S, I)), 0x24: sub(S, Q), 0x25: sub(A, mul(S, Q)), 0x26: sub(S, I), 0x27: sub(A, mul(S, I)),
            0x28: add(S, T), 0x29: add(A, mul(S, T)), 0x2A: mul(S, T), 0x2C: sub(S, T), 0x2D: sub(A, mul(S, T)),
            0x2E: mul(Syzx, Tzxy),
        }
        if sp in table:
            return (table[sp], True, sp == 0x2E and 3 in cl)
        if sp is not None and 0x14 <= sp <= 0x17:
            scale = {0x14: '1.0f', 0x15: '16.0f', 0x16: '4096.0f', 0x17: '32768.0f'}[sp]
            return ('vuFtoiVec(%s, %s)' % (S, scale), False, False)
        return None  # ITOF/ABS/CLIP keep the scalar path

    # -- lower -------------------------------------------------------------
    def emit_lower(self, p, branch_ctx):
        """Returns lines. branch_ctx dict receives 'cond'/'target' for branch ops."""
        L = []
        self.lo_write = None
        if p.ibit or p.low == 'NOP':
            return L
        w = p.lo
        n = p.low
        vfT, vfS, viT, viS, viD, dest = FT(w), FS(w), VIT(w), VIS(w), VID(w), DEST(w)
        cl = lanes_of(dest)
        imm = imm11(w)
        uw = upper_usage(p.hi).vf_write
        lw = lower_usage(p).vf_write
        if uw and lw and uw[0] == lw[0] == vfT:
            vfT = 0  # whole lower VF write is discarded

        def setvi(r, expr):
            if r:
                L.append('st.vi[%d] = static_cast<int16_t>(%s);' % (r, expr))

        def addr_of(base_expr):
            return '((static_cast<uint32_t>(%s) * 16u) & 0x3FFFu)' % base_expr

        def bvi(r):
            return '0' if r == 0 else 'BVI(%d)' % r

        if n == 'LQ':
            L.append('{ const uint32_t a = %s;' % addr_of('static_cast<int32_t>(st.vi[%d] + (%d))' % (viS, imm)))
            if vfT:
                L.append('  ' + vstore('st.vf[%d]' % vfT, '_mm_loadu_ps(reinterpret_cast<const float *>(D + a))', cl))
                self.lo_write = (vfT, len(cl) == 4, False)
            L.append('}')
        elif n == 'SQ' or n == 'SQI' or n == 'SQD':
            base = viT
            if n == 'SQD':
                setvi(base, 'st.vi[%d] - 1' % base)
            if n == 'SQ':
                a = addr_of('static_cast<int32_t>(st.vi[%d] + (%d))' % (base, imm))
            else:
                a = addr_of('static_cast<uint16_t>(st.vi[%d])' % base)
            L.append('VU_KICKSYNC(c);')
            L.append('{ const uint32_t a = %s;' % a)
            L.append('  ' + vstore('reinterpret_cast<float *>(D + a)', 'VL(st.vf[%d])' % vfS, cl))
            L.append('}')
            if n == 'SQI':
                setvi(base, 'st.vi[%d] + 1' % base)
        elif n in ('LQI', 'LQD'):
            if n == 'LQD':
                setvi(viS, 'st.vi[%d] - 1' % viS)
            L.append('{ const uint32_t a = %s;' % addr_of('static_cast<uint16_t>(st.vi[%d])' % viS))
            if vfT:
                L.append('  ' + vstore('st.vf[%d]' % vfT, '_mm_loadu_ps(reinterpret_cast<const float *>(D + a))', cl))
                self.lo_write = (vfT, len(cl) == 4, False)
            L.append('}')
            if n == 'LQI':
                setvi(viS, 'st.vi[%d] + 1' % viS)
        elif n in ('ILW', 'ILWR'):
            comp = 0 if dest & 8 else 1 if dest & 4 else 2 if dest & 2 else 3
            if n == 'ILW':
                a = addr_of('static_cast<int32_t>(st.vi[%d] + (%d))' % (viS, imm))
            else:
                a = addr_of('static_cast<uint16_t>(st.vi[%d])' % viS)
            setvi(viT, 'static_cast<int16_t>(ldu(D, %s + %d) & 0xFFFFu)' % (a, comp * 4))
        elif n in ('ISW', 'ISWR'):
            if n == 'ISW':
                a = addr_of('static_cast<int32_t>(st.vi[%d] + (%d))' % (viS, imm))
            else:
                a = addr_of('static_cast<uint16_t>(st.vi[%d])' % viS)
            L.append('VU_KICKSYNC(c);')
            L.append('{ const uint32_t a = %s; const uint32_t v = static_cast<uint16_t>(st.vi[%d] & 0xFFFF);' % (a, viT))
            for c in cl:
                L.append('  stw(D, a + %d, v);' % (c * 4))
            L.append('}')
        elif n in ('IADDIU', 'ISUBIU'):
            im = (w & 0x7FF) | ((w >> 10) & 0x7800)
            im = im - 0x10000 if im & 0x8000 else im
            setvi(viT, 'st.vi[%d] %s (%d)' % (viS, '+' if n == 'IADDIU' else '-', im))
        elif n == 'IADDI':
            im = (w >> 6) & 0x1F
            im = im - 32 if im & 0x10 else im
            setvi(viT, 'st.vi[%d] + (%d)' % (viS, im))
        elif n in ('IADD', 'ISUB', 'IAND', 'IOR'):
            o = {'IADD': '+', 'ISUB': '-', 'IAND': '&', 'IOR': '|'}[n]
            setvi(viD, 'st.vi[%d] %s st.vi[%d]' % (viS, o, viT))
        elif n in ('FCEQ', 'FCAND', 'FCOR', 'FCGET'):
            L.append('VU_COMMITCLIP(c);')
            i24 = w & 0xFFFFFF
            if n == 'FCEQ':
                setvi(1, '((st.clip & 0xFFFFFFu) == 0x%Xu) ? 1 : 0' % i24)
            elif n == 'FCAND':
                setvi(1, '((st.clip & 0x%Xu) != 0u) ? 1 : 0' % i24)
            elif n == 'FCOR':
                setvi(1, '((st.clip | 0x%Xu) == 0xFFFFFFu) ? 1 : 0' % i24)
            else:
                setvi(viT, 'static_cast<int32_t>(st.clip & 0x0FFFu)')
        elif n == 'FCSET':
            L.append('VU_FCSET(c, 0x%Xu);' % (w & 0xFFFFFF))
        elif n in ('FMEQ', 'FMAND', 'FMOR'):
            L.append('VU_COMMITFLAGS(c);')
            if n == 'FMAND':
                setvi(viT, 'static_cast<int32_t>(st.mac & static_cast<uint32_t>(static_cast<uint16_t>(st.vi[%d])))' % viS)
            elif n == 'FMOR':
                setvi(viT, 'static_cast<int32_t>(st.mac | static_cast<uint32_t>(static_cast<uint16_t>(st.vi[%d])))' % viS)
            else:
                setvi(viT, '((st.mac & 0xFFFFu) == static_cast<uint32_t>(static_cast<uint16_t>(st.vi[%d]))) ? 1 : 0' % viS)
        elif n in ('FSEQ', 'FSAND', 'FSOR', 'FSSET'):
            raise NotImplementedError(n)
        elif n in ('B', 'BAL'):
            branch_ctx['cond'] = 'true'
            branch_ctx['target'] = p.branch_target()
            if n == 'BAL':
                setvi(viT, '%d' % ((p.pc + 16) // 8))
        elif n in ('JR', 'JALR'):
            L.append('jt = (static_cast<uint32_t>(static_cast<uint16_t>(%s)) * 8u) & 0x3FFFu;' % bvi(viS))
            branch_ctx['cond'] = 'true'
            branch_ctx['target'] = None
            if n == 'JALR':
                setvi(viT, '%d' % ((p.pc + 16) // 8))
        elif n in COND_BR:
            a = 'static_cast<int16_t>(%s)' % bvi(viS)
            if n in ('IBEQ', 'IBNE'):
                b = 'static_cast<int16_t>(%s)' % bvi(viT)
                cond = '%s %s %s' % (a, '==' if n == 'IBEQ' else '!=', b)
            else:
                cond = '%s %s 0' % (a, {'IBLTZ': '<', 'IBGTZ': '>', 'IBLEZ': '<=', 'IBGEZ': '>='}[n])
            L.append('tk = %s;' % cond)
            branch_ctx['cond'] = 'tk'
            branch_ctx['target'] = p.branch_target()
        elif n == 'MOVE':
            if vfT:
                L.append(vstore('st.vf[%d]' % vfT, 'VL(st.vf[%d])' % vfS, cl))
                self.lo_write = (vfT, len(cl) == 4, vfS == 0 or vfS in self.norm)
        elif n == 'MR32':
            if vfT:
                L.append('{ const __m128 s = VL(st.vf[%d]);' % vfS)
                L.append('  ' + vstore('st.vf[%d]' % vfT, '_mm_shuffle_ps(s, s, _MM_SHUFFLE(0, 3, 2, 1))', cl))
                self.lo_write = (vfT, len(cl) == 4, vfS == 0 or vfS in self.norm)
                L.append('}')
        elif n in ('DIV', 'SQRT', 'RSQRT'):
            fsf, ftf = (w >> 21) & 3, (w >> 23) & 3
            L.append('VU_FDIV_ISSUE(c);')
            if n == 'DIV':
                L.append('vuDivAot(c, N(st.vf[%d][%d]), N(st.vf[%d][%d]));' % (vfS, fsf, vfT, ftf))
            elif n == 'SQRT':
                L.append('vuSqrtAot(c, N(st.vf[%d][%d]));' % (vfT, ftf))
            else:
                L.append('vuRsqrtAot(c, N(st.vf[%d][%d]), N(st.vf[%d][%d]));' % (vfS, fsf, vfT, ftf))
        elif n == 'WAITQ':
            L.append('VU_WAITQ(c);')
        elif n == 'MTIR':
            comp = (w >> 21) & 3
            setvi(viT, 'static_cast<int16_t>(bits_u(st.vf[%d][%d]) & 0xFFFFu)' % (vfS, comp))
        elif n == 'MFIR':
            if vfT:
                L.append('{ const float v = i_bits(static_cast<int32_t>(static_cast<int16_t>(st.vi[%d] & 0xFFFF)));' % viS)
                L.append('  ' + vstore('st.vf[%d]' % vfT, '_mm_set1_ps(v)', cl))
                self.lo_write = (vfT, len(cl) == 4, False)
                L.append('}')
        elif n == 'MFP':
            L.append('VU_COMMITP(c);')
            if vfT:
                L.append(vstore('st.vf[%d]' % vfT, '_mm_set1_ps(st.p)', cl))
                self.lo_write = (vfT, len(cl) == 4, False)
        elif n in ('XTOP', 'XITOP'):
            setvi(viT, 'static_cast<int32_t>(st.%s & 0x3FFu)' % ('top' if n == 'XTOP' else 'itop'))
        elif n == 'XGKICK':
            L.append('vu1AotXgkick(*c.vu, static_cast<uint32_t>(static_cast<uint16_t>(st.vi[%d])), c.cyc); c.kickLive = true;' % viS)
        elif n in ('ESADD', 'ERSADD', 'ELENG', 'ERLENG', 'ESUM', 'ESQRT', 'ERSQRT', 'ERCPR', 'ESIN', 'EATAN',
                   'EEXP', 'EATANxy', 'EATANxz'):
            # Same formulas and latencies as ps2_vu1_lower.cpp.
            efu3 = {
                'ESADD': ('s', 11),
                'ERSADD': ('s != 0.0f ? 1.0f / s : s', 18),
                'ELENG': ('std::sqrt(s)', 18),
                'ERLENG': (None, 24),
            }
            if n not in efu3:
                raise NotImplementedError(n)
            L.append('VU_EFU_ISSUE(c);')
            L.append('{ const float x = N(st.vf[%d][0]), y = N(st.vf[%d][1]), z = N(st.vf[%d][2]);' % (vfS, vfS, vfS))
            if n == 'ERLENG':
                L.append('  const float len = std::sqrt(x * x + y * y + z * z);')
                L.append('  vuQueuePAot(c, len != 0.0f ? 1.0f / len : len, 24u); }')
            else:
                expr, lat = efu3[n]
                L.append('  const float s = x * x + y * y + z * z;')
                L.append('  vuQueuePAot(c, %s, %du); }' % (expr, lat))
        elif n == 'WAITP':
            L.append('VU_WAITP(c);')
        else:
            raise NotImplementedError(n)
        return L

    # -- pair / blocks -------------------------------------------------------
    def emit_pair(self, lead, pc, branch_ctx):
        p = self.prog.P(pc)
        assert not (p.dbit or p.tbit), 'D/T bit at %x' % pc
        stall = self.stalls.get((lead, pc), 0)
        self.w('  // %04x: %s / %s' % (pc, p.up, p.low))
        # Cycles are counted in self.pend and added to c.cyc only before code that reads the cycle counter
        # (pipeline macros, divider, kicks) and at block exits.
        self.pend += stall
        lower_lines = self.emit_lower(p, branch_ctx)
        # A lower-side stall (WAITQ/WAITP, FDIV or EFU busy) holds the whole pair: it must happen before the
        # upper reads Q or publishes flags, as in the interpreter's pair ready-cycle.
        PAIR_STALLS = ('VU_WAITQ(c);', 'VU_WAITP(c);', 'VU_FDIV_ISSUE(c);', 'VU_EFU_ISSUE(c);')
        lower_lines_all = list(lower_lines)
        pre_stalls = [s for s in lower_lines if s in PAIR_STALLS]
        lower_lines = [s for s in lower_lines if s not in PAIR_STALLS]
        ul, wb = self.emit_upper(p)
        body = '\n'.join(lower_lines_all + ul + wb)
        if any(tok in body for tok in TIMING_TOKENS):
            self.flush_cycles()
        self.w('  {')
        for s in pre_stalls:
            self.wp('    ' + s)
        for s in ul:
            self.wp('    ' + s)
        lu = lower_usage(p)
        old_vi = None
        if not p.ibit and lu.vi_write and p.low in DELAYS_BRANCH:
            old_vi = lu.vi_write[0]
            self.w('    const int32_t bkOld = st.vi[%d];' % old_vi)
        for s in lower_lines:
            self.wp('    ' + s)
        for s in wb:
            self.wp('    ' + s)
        if p.ibit:
            self.w('    st.i = N(f_bits(0x%08Xu));' % p.lo)
        uu = upper_usage(p.hi)
        upr = uu.vf_write[0] if uu.vf_write else 0
        lor = 0
        if lu.vf_write and lu.vf_write[0] != upr:
            lor = lu.vf_write[0]
        vir = lu.vi_write[0] if lu.vi_write else 0
        self.w('    VU_TRACE(c, 0x%x, %d, %d, %d, %d);' % (pc, upr, lor, vir, uu.acc_write))
        if old_vi:
            self.w('    bkR = %d; bkV = bkOld;' % old_vi)
        else:
            self.w('    bkR = 0;')
        self.w('  }')
        self.pend += 1
        self.apply_write(self.lo_write)
        self.apply_write(self.up_write)

    # ---- register promotion: VU registers live in __m128 locals within a block -------------------------
    def rname(self, key):
        return 'vacc' if key == 'acc' else 'v%d' % key

    def rmem(self, key):
        return 'st.acc' if key == 'acc' else 'st.vf[%d]' % key

    def flush_regs(self, keys=None):
        for k in sorted(self.dirty if keys is None else (self.dirty & set(keys)), key=str):
            self.w('    _mm_storeu_ps(%s, %s);' % (self.rmem(k), self.rname(k)))
            self.dirty.discard(k)

    def use_reg(self, k):
        self.decl.add(k)
        if k not in self.loaded:
            self.w('    %s = VL(%s);' % (self.rname(k), self.rmem(k)))
            self.loaded.add(k)
        return self.rname(k)

    def wp(self, line):
        import re
        if not PROMOTE:
            self.w(line)
            return
        if any(t in line for t in ('goto', 'return', 'vu1AotHandoff', 'vu1AotFinish')):
            self.flush_regs()
        # stores of a whole register value
        m = re.match(r'^(\s*)_mm_storeu_ps\((st\.vf\[(\d+)\]|st\.acc), (.*)\);$', line)
        target = None
        if m:
            target = 'acc' if m.group(2) == 'st.acc' else int(m.group(3))
            indent, expr = m.group(1), m.group(4)
        else:
            indent, expr = None, line
        # promoted loads
        def sub_load(mm):
            k = 'acc' if mm.group(1) == 'st.acc' else int(mm.group(2))
            return self.use_reg(k)
        expr = re.sub(r'VL\((st\.vf\[(\d+)\]|st\.acc)\)', sub_load, expr)
        # anything else touching a register goes through memory
        others = set()
        for mm in re.finditer(r'st\.vf\[(\d+)\]', expr):
            others.add(int(mm.group(1)))
        if 'st.acc' in expr:
            others.add('acc')
        if others:
            self.flush_regs(others)
        if target is not None and not others:
            self.decl.add(target)
            self.w('%s%s = %s;' % (indent, self.rname(target), expr))
            self.loaded.add(target)
            self.dirty.add(target)
            return
        if target is not None:
            self.w('%s_mm_storeu_ps(%s, %s);' % (indent, self.rmem(target), expr))
            others.add(target)
        else:
            self.w(expr)
        for k in others:
            self.loaded.discard(k)
            self.dirty.discard(k)

    def flush_cycles(self):
        if self.pend:
            self.w('  c.cyc += %d;' % self.pend)
            self.pend = 0

    def goto_pc(self, pc):
        pc &= 0x3FFF
        if pc in self.prog.blocks:
            return 'goto L_%04x;' % pc
        return '{ st.pc = 0x%xu; return vu1AotHandoff(c); }' % pc

    def emit_block(self, lead):
        pcs = self.prog.blocks[lead]
        self.norm = set()
        self.pend = 0
        self.loaded, self.dirty, self.decl = set(), set(), set()
        self.w(' L_%04x:' % lead)
        hook = getattr(self, 'hooks', {}).get(lead)
        if hook:
            self.w('  if (%s(c)) { st.pc = 0x%xu; goto done; }' % hook)
        self.block_start = len(self.out)
        self.emit_block_body(lead, pcs)
        if self.decl:
            names = ', '.join(self.rname(k) for k in sorted(self.decl, key=str))
            self.out.insert(self.block_start, '  { __m128 %s;' % names)
            self.w('  }')

    def emit_block_body(self, lead, pcs):
        last = self.prog.P(pcs[-2]) if len(pcs) >= 2 else None
        term = last is not None and (last.low in BRANCHES or last.ebit) and pcs[-1] == last.pc + 8
        body = pcs[:-2] if term else pcs
        for pc in body:
            self.emit_pair(lead, pc, {})
        if not term:
            self.flush_regs()
            self.flush_cycles()
            self.w('  ' + self.goto_pc(pcs[-1] + 8))
            return
        bc = {}
        self.emit_pair(lead, last.pc, bc)
        self.emit_pair(lead, last.pc + 8, {})
        self.flush_regs()
        self.flush_cycles()
        fall = (last.pc + 16) & 0x3FFF
        if last.ebit:
            if last.low in BRANCHES:
                if bc.get('target') is None:
                    self.w('  st.pc = jt; goto done;')
                else:
                    self.w('  st.pc = %s ? 0x%xu : 0x%xu; goto done;' % (bc['cond'], bc['target'], fall))
            else:
                self.w('  st.pc = 0x%xu; goto done;' % fall)
            return
        if bc.get('target') is None:
            self.w('  pc = jt; goto dispatch;')
        elif bc['cond'] == 'true':
            self.w('  ' + self.goto_pc(bc['target']))
        else:
            self.w('  if (tk) ' + self.goto_pc(bc['target']))
            self.w('  ' + self.goto_pc(fall))

    def emit_function(self):
        self.w('static int %s(VU1AotCtx &c, uint32_t pc)' % self.name)
        self.w('{')
        self.w('  VU1State &st = *c.st;')
        self.w('  uint8_t *const D = c.data;')
        self.w('  int32_t bkR = 0, bkV = 0;')
        self.w('  bool tk = false;')
        self.w('  uint32_t jt = 0;')
        self.w('  (void)tk; (void)jt; (void)bkV;')
        self.w(' dispatch:')
        self.w('  switch (pc)')
        self.w('  {')
        for lead in sorted(self.prog.blocks):
            self.w('  case 0x%x: goto L_%04x;' % (lead, lead))
        self.w('  default: st.pc = pc; return vu1AotHandoff(c);')
        self.w('  }')
        for lead in sorted(self.prog.blocks):
            self.emit_block(lead)
        self.w(' done:')
        self.w('  return vu1AotFinish(c);')
        self.w('}')
        return '\n'.join(self.out)


HEADER = """// Generated by recomp/vu1aot/vu1aot.py -- do not edit.
// Native translations of Lethal Skies VU1 microprograms.
#include "vu1_aot_rt.h"

#define BVI(r) (bkR == (r) ? bkV : st.vi[(r)])
"""


def main():
    d, out_path = sys.argv[1], sys.argv[2]
    entries = collections.defaultdict(set)
    for line in open(os.path.join(d, 'entries.txt')):
        h, pc = line.split()
        entries[h].add(int(pc, 16))
    parts = [HEADER]
    table = []
    stats = []
    for fh in sorted(entries):
        img = open(os.path.join(d, 'vu1img_%s.bin' % fh), 'rb').read()
        # Jump tables: microprograms JR into a table of 'B' pairs at the start of micro memory
        # (targets come from VU data, so they are invisible statically). Add every table slot.
        for pc in range(0, 0x200, 8):
            tp = Pair(img, pc)
            if not tp.ibit and tp.low == 'B' and tp.up == 'NOP':
                entries[fh].add(pc)
        prog = Program(img, entries[fh])
        h = image_hash(img)
        assert h == int(fh, 16), fh
        name = 'vu1aot_%016x' % h
        em = Emitter(prog, name)
        parts.append(em.emit_function())
        table.append((h, name))
        stats.append('%s: %d blocks, %d pairs, %d flag-publishing FMACs' % (
            name, len(prog.blocks), len(prog.pairs), len(em.flag_needed)))
    parts.append('const VU1AotEntry g_vu1AotTable[] = {')
    for h, name in table:
        parts.append('    {0x%016xull, &%s},' % (h, name))
    parts.append('};')
    parts.append('const size_t g_vu1AotCount = sizeof(g_vu1AotTable) / sizeof(g_vu1AotTable[0]);')
    with open(out_path, 'w', newline='\n') as f:
        f.write('\n\n'.join(parts) + '\n')
    print('\n'.join(stats))


# Hooks the hand-tuned functions carried: (program ELF offset) -> {block pc: (hook, exit pc)}.
# The hook runs at the block start; when it returns true the block's work was done elsewhere (GPU).
PROGRAM_HOOKS = {
    '1c246c': {0x2378: ('vu1AotTryFast746c', 0x2518)},
    '1ca53c': {0x2760: ('vu1AotTryFast746cHdr', 0x2918), 0x2a30: ('vu1AotTryFast746c', 0x2be8)},
    '1cdc3c': {0x0860: ('vu1AotTryFast59f7', 0x0af0)},
}


def globalize_regs(fn):
    """Keep VU registers in function-wide locals instead of VU1State.

    VU memory stores go through a byte pointer, so the compiler had to assume they could overwrite
    st.vf/st.vi and reloaded them after every store; block-local promotion also stored and reloaded every
    register at each block edge. Locals are not address-taken, so they cannot alias VU memory. They are
    loaded once at entry and written back before every exit and hook call (hooks only read VU state).
    """
    import re
    head, sep, body = fn.partition(' dispatch:\n')
    assert sep
    lines = body.split('\n')
    out = []
    vf_w, vi_w = set(), set()
    acc_w = i_w = False
    store_re = re.compile(r'^(\s*)_mm_storeu_ps\((st\.vf\[(\d+)\]|st\.acc), (.*)\);\s*$')
    for ln in lines:
        m = store_re.match(ln)
        if m:
            if m.group(2) == 'st.acc':
                acc_w = True
                ln = '%sRACC = %s;' % (m.group(1), m.group(4))
            else:
                vf_w.add(int(m.group(3)))
                ln = '%sR_%s = %s;' % (m.group(1), m.group(3), m.group(4))
        out.append(ln)
    body = '\n'.join(out)
    body = re.sub(r'VL\(st\.vf\[(\d+)\]\)', r'R_\1', body)
    body = re.sub(r'VL\(st\.acc\)', 'RACC', body)
    body = re.sub(r'VU_CLIP\(c, st\.vf\[(\d+)\], st\.vf\[(\d+)\]\)', r'VU_CLIPV(c, R_\1, R_\2)', body)
    body = re.sub(r'st\.vf\[(\d+)\]\[(\d)\]', r'VFL(R_\1, \2)', body)
    body = re.sub(r'st\.acc\[(\d)\]', r'VFL(RACC, \1)', body)
    body = re.sub(r'BVI\((\d+)\)', r'(bkR == \1 ? bkV : I_\1)', body)
    for m in re.finditer(r'st\.vi\[(\d+)\] = ', body):
        vi_w.add(int(m.group(1)))
    body = re.sub(r'st\.vi\[(\d+)\]', r'I_\1', body)
    if re.search(r'\bst\.i = ', body):
        i_w = True
    body = re.sub(r'\bst\.i\b(?!top)', 'RI', body)
    assert 'st.vf' not in body and 'st.acc' not in body and 'st.vi' not in body, 'unconverted register access'
    vf_r = sorted(set(int(x) for x in re.findall(r'\bR_(\d+)\b', body)))
    vi_r = sorted(set(int(x) for x in re.findall(r'\bI_(\d+)\b', body)))
    use_acc = 'RACC' in body
    use_i = re.search(r'\bRI\b', body) is not None
    pre = ['  __m128 R_%d = VL(st.vf[%d]);' % (k, k) for k in vf_r]
    pre += ['  int32_t I_%d = st.vi[%d];' % (k, k) for k in vi_r]
    if use_acc:
        pre.append('  __m128 RACC = VL(st.acc);')
    if use_i:
        pre.append('  float RI = st.i;')
    sync = ['_mm_storeu_ps(st.vf[%d], R_%d);' % (k, k) for k in sorted(vf_w)]
    sync += ['st.vi[%d] = I_%d;' % (k, k) for k in sorted(vi_w) if k != 0]
    if acc_w:
        sync.append('_mm_storeu_ps(st.acc, RACC);')
    if i_w:
        sync.append('st.i = RI;')
    sync_s = ' '.join(sync)
    body = body.replace('return vu1AotHandoff(c);', '{ %s return vu1AotHandoff(c); }' % sync_s)
    body = body.replace('return vu1AotFinish(c);', '{ %s return vu1AotFinish(c); }' % sync_s)
    body = re.sub(r'if \((vu1AotTry\w+)\(c\)\) \{ st\.pc = (0x[0-9a-f]+u); goto done; \}',
                  lambda m: '{ %s if (%s(c)) { st.pc = %s; return vu1AotFinish(c); } }' % (sync_s, m.group(1), m.group(2)), body)
    return head + '\n'.join(pre) + '\n' + sep + body


GLOBAL_REGS = True


def main_programs():
    """vu1aot.py --programs <prog_dir> <out.inc> [vudump_dir]

    Translates every program extracted by extract_programs.py, with its complete static entry set (plus any
    runtime-observed entries from vudump whose image runs the same program). Emits vu1aot_p<elfoff> functions
    and g_vu1AotProgTable, keyed by the FNV-1a of the program's own bytes [0, end). The runtime uses these
    for any image the whole-image table does not know, and when a whole-image function hands off.
    """
    prog_dir, out_path = sys.argv[2], sys.argv[3]
    dump_dir = sys.argv[4] if len(sys.argv) > 4 else None
    observed = collections.defaultdict(set)
    dumps = {}
    if dump_dir and os.path.exists(os.path.join(dump_dir, 'entries.txt')):
        for line in open(os.path.join(dump_dir, 'entries.txt')):
            h, pc = line.split()
            observed[h].add(int(pc, 16))
            p = os.path.join(dump_dir, 'vu1img_%s.bin' % h)
            if h not in dumps and os.path.exists(p):
                dumps[h] = open(p, 'rb').read()
    parts = ['// Generated by recomp/vu1aot/vu1aot.py --programs -- do not edit.',
             '// One translation per VU1 program in SLUS_203.86 (see recomp/vu1aot/extract_programs.py).',
             '// Included at the end of vu1_aot_generated.cpp.']
    # Hand-tuned whole-image functions (vu1_aot_generated.cpp, with GPU and SIMD hooks) run the same program
    # bytes as their dumped image: prefer the one with the most entries, keep the generic one as the fallback.
    import re
    gen_path = os.path.join(os.path.dirname(os.path.abspath(out_path)), 'vu1_aot_generated.cpp')
    tuned = {}
    if os.path.exists(gen_path):
        gsrc = open(gen_path).read()
        for m in re.finditer(r'static int vu1aot_([0-9a-f]{16})\(VU1AotCtx &c, uint32_t pc\)\n\{(.*?)\n  default:', gsrc, re.S):
            tuned[m.group(1)] = m.group(2).count('case 0x')
    table, stats = [], []
    for line in open(os.path.join(prog_dir, 'programs.txt')):
        f = line.split()
        off, end, h = f[0], int(f[1], 16), int(f[2], 16)
        img = open(os.path.join(prog_dir, 'prog_%s.bin' % off), 'rb').read()
        entries = set(int(e, 16) for e in f[3:])
        entries.add(0x8)
        for t in [e for e in entries if e < 0x200]:
            entries.add(t + 16)
        for dh, dimg in dumps.items():
            if dimg[:end] == img[:end]:
                entries |= observed[dh]
        entries = {e for e in entries if e < end and Pair(img, e).up != 'RESERVED' and Pair(img, e).low != 'RESERVED'}
        hooks = PROGRAM_HOOKS.get(off, {})
        prog = Program(img, entries | set(hooks))
        assert max(prog.pairs) + 8 <= end, off
        name = 'vu1aot_p%s' % off
        em = Emitter(prog, name)
        em.hooks = hooks
        fn = em.emit_function()
        if GLOBAL_REGS:
            fn = globalize_regs(fn)
        parts.append(fn)
        cands = [dh for dh, dimg in dumps.items() if dh in tuned and dimg[:end] == img[:end]]
        pref = ('vu1aot_%s' % max(cands, key=lambda k: (tuned[k], k))) if cands else name
        legacy = pref
        pref = name  # the generic translation now carries the hooks and is faster; legacy kept for PS2X_VU_PROG=legacy
        table.append((end, h, legacy, name))
        stats.append('%s: end 0x%04x, %d entries, %d blocks, %d pairs, runs %s' % (
            name, end, len(entries), len(prog.blocks), len(prog.pairs), pref))
    parts.append('const VU1AotProgEntry g_vu1AotProgTable[] = {')
    for end, h, pref, name in table:
        parts.append('    {0x%04xu, 0x%016xull, &%s, &%s},' % (end, h, pref, name))
    parts.append('};')
    parts.append('const size_t g_vu1AotProgCount = sizeof(g_vu1AotProgTable) / sizeof(g_vu1AotProgTable[0]);')
    with open(out_path, 'w', newline='\n') as fo:
        fo.write('\n\n'.join(parts) + '\n')
    print('\n'.join(stats))


if __name__ == '__main__':
    if len(sys.argv) > 1 and sys.argv[1] == '--programs':
        main_programs()
    else:
        main()
