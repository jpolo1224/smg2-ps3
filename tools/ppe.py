#!/usr/bin/env python3
# ppe.py <profile-N.bin> <code.bin> <map.bin> [n]: about how many cycles of a PS3's processor each function of the game costs a
# picture. The profile (debug/profile-N.bin of a counting build) says how often 16 instructions in a row ran; here our
# rewritten code goes through a simple model of the processor: two instructions a cycle in order, results that are ready
# later, a load of what was stored just before, microcode, jumps through the count register. Caches are not in it.
import os, sys, struct, bisect, collections
P, C, M = sys.argv[1:4]; N = int(sys.argv[4]) if len(sys.argv) > 4 else 40
d = open(P, 'rb').read(); pics = struct.unpack('>f', d[:4])[0]; prof = struct.unpack('>%dI' % (len(d) // 4 - 1), d[4:])
c = open(C, 'rb').read(); code = struct.unpack('>%dI' % (len(c) // 4), c); m = open(M, 'rb').read(); m = struct.unpack('>%dI' % (len(m) // 4), m); at, host = m[0::2], m[1::2]
import os as os_; words = open(os_.path.join(os_.path.dirname(M), 'words.bin'), 'rb').read(); words = struct.unpack('>%dI' % (len(words) // 4), words)
F, V, CR, CTR, LR, XER = 32, 64, 96, 104, 105, 106
LOAD = {32: 4, 33: 4, 34: 1, 35: 1, 40: 2, 41: 2, 42: 2, 43: 2}; STORE = {36: 4, 37: 4, 38: 1, 39: 1, 44: 2, 45: 2}
XLOAD = {23: 4, 55: 4, 87: 1, 119: 1, 279: 2, 311: 2, 343: 2, 21: 8, 534: 4, 790: 2, 20: 4, 341: 4}; XSTORE = {151: 4, 183: 4, 215: 1, 247: 1, 407: 2, 439: 2, 149: 8, 662: 4, 918: 2, 150: 4}
def dec(w):
    """sources, results, delay of the results, unit, memory (kind, base, offset, size), more cycles, reason"""
    op = w >> 26; D = w >> 21 & 31; A = w >> 16 & 31; B = w >> 11 & 31; c = w >> 6 & 31; x = w >> 1 & 1023; rc = w & 1; im = (w & 0xFFFF) - ((w & 0x8000) << 1); a0 = [A] if A else []
    if op in (14, 15): return a0, [D], 2, 'i', None, 0, 0
    if op in (24, 25, 26, 27, 28, 29): return [D], [A] + ([CR] if op > 27 else []), 2, 'i', None, 0, 0
    if op in (10, 11): return [A], [CR + (D >> 2)], 2, 'i', None, 0, 0
    if op == 7: return [A], [D], 6, 'i', None, 0, 0
    if op in (8, 12, 13): return [A], [D, XER] + ([CR] if op == 13 else []), 2, 'i', None, 0, 0
    if op in (20, 21, 23, 30): v = op == 23 or op == 30 and (w >> 1 & 15) >= 8; return [D] + ([B] if v else []) + ([A] if op == 20 else []), [A] + ([CR] if rc else []), 2, 'i', None, 11 if v or rc else 0, 'microcode'
    if op in LOAD or op in (58,): return a0, [D] + ([A] if op & 1 and op != 58 else []), 2, 'm', ('l', A, (im & ~3) if op == 58 else im, LOAD.get(op, 8)), 11 if op in (42, 43) or op == 58 and w & 3 == 2 else 0, 'microcode'
    if op in STORE or op == 62: return a0 + [D], [A] if op in (37, 39, 45) or op == 62 and w & 1 else [], 2, 'm', ('s', A, (im & ~3) if op == 62 else im, STORE.get(op, 8)), 0, 0
    if op in (48, 49, 50, 51): return a0, [F + D] + ([A] if op & 1 else []), 2, 'm', ('l', A, im, 4 if op < 50 else 8), 0, 0
    if op in (52, 53, 54, 55): return a0 + [F + D], [A] if op & 1 else [], 2, 'm', ('s', A, im, 4 if op < 54 else 8), 0, 0
    if op in (46, 47): return a0, [], 2, 'm', None, 11 + 32 - D, 'microcode'
    if op == 18: return [], [LR] if w & 1 else [], 1, 'b', None, 0, 0
    if op == 16: return [CR + (A >> 2)], [], 1, 'b', None, 0, 0
    if op == 19:
        if x == 16: return [LR] + ([] if D & 16 else [CR + (A >> 2)]), [], 1, 'b', None, 0, 0
        if x == 528: return [CTR], [LR] if w & 1 else [], 1, 'b', None, 20, 'jump'
        return [CR + (A >> 2), CR + (B >> 2)], [CR + (D >> 2)], 2, 'i', None, 0, 0
    if op == 59: return [F + A, F + B, F + c], [F + D], 74 if x & 31 == 18 else 10, 'f', None, 0, 0
    if op == 63:
        y = x & 31
        if x in (0, 32): return [F + A, F + B], [CR + (D >> 2)], 1 + 9, 'f', None, 0, 0
        if x in (583,): return [], [F + D], 10, 'f', None, 0, 0
        if x in (12, 14, 15, 814, 815, 846, 40, 72, 136, 264): return [F + B], [F + D], 10, 'f', None, 0, 0
        return [F + A, F + B] + ([F + c] if y in (23, 25, 28, 29, 30, 31) else []), [F + D], 74 if y == 18 else 84 if y == 22 else 10, 'f', None, 0, 0
    if op == 4:
        y = x & 31 if w >> 5 & 1 else -1
        return [V + A, V + B] + ([V + c] if y >= 0 else []), [V + D], 12 if w & 63 in (46, 47) or x in (5, 37) else 4, 'f', None, 0, 0
    if op == 31:
        if x in (103, 7, 39, 71, 6, 38): return a0 + [B], [V + D], 3, 'm', ('l', (A, B), 0, 16) if x in (103, 7, 39, 71) else None, 0, 0
        if x in (231, 135, 167, 199): return a0 + [B, V + D], [], 2, 'm', ('s', (A, B), 0, 16), 0, 0
        if x in XLOAD: return a0 + [B], [D] + ([A] if x in (55, 119, 311) else []), 2, 'm', ('l', (A, B), 0, XLOAD[x]), 11 if x in (343, 341) else 0, 'microcode'
        if x in XSTORE: return a0 + [B, D], [A] if x in (183, 247, 439) else [], 2, 'm', ('s', (A, B), 0, XSTORE[x]), 0, 0
        if x in (535, 599, 567, 631): return a0 + [B], [F + D], 2, 'm', ('l', (A, B), 0, 4 if x < 599 and x != 567 else 8), 0, 0
        if x in (663, 727, 983): return a0 + [B, F + D], [], 2, 'm', ('s', (A, B), 0, 8 if x == 727 else 4), 0, 0
        if x in (0, 32): return [A, B], [CR + (D >> 2)], 2, 'i', None, 0, 0
        if x == 19: return [CR + i for i in range(8)], [D], 2 if w >> 20 & 1 else 34, 'i', None, 0, 0
        if x == 144: return [D], [CR + i for i in range(8) if w >> 12 & 0x80 >> i], 2, 'i', None, 0, 0
        if x == 339: return [{8: LR, 9: CTR, 1: XER}.get(A, XER)], [D], 3, 'i', None, 0, 0
        if x == 467: return [D], [{8: LR, 9: CTR, 1: XER}.get(A, XER)], 2, 'i', None, 0, 0
        if x in (24, 536, 792, 27, 539, 794): return [D, B], [A] + ([CR] if rc else []), 2, 'i', None, 11, 'microcode'
        if x in (824, 826, 827, 922, 954, 986, 26, 58): return [D], [A] + ([CR] if rc else []), 2, 'i', None, 11 if rc else 0, 'microcode'
        if x in (28, 60, 444, 316, 412, 476, 284, 124): return [D, B], [A] + ([CR] if rc else []), 2, 'i', None, 0, 0
        y = x & 511
        if y in (235, 75, 11, 233, 73, 9): return [A, B], [D], 9 if y not in (233, 73, 9) else 15, 'i', None, 11 if rc else 0, 'microcode'
        if y in (491, 459, 489, 457): return [A, B], [D], 38, 'i', None, 38, 'division'
        return a0 + [B], [D], 2, 'i', None, 0, 0
    return [], [], 1, 'i', None, 0, 0
tot = collections.Counter(); why = collections.Counter(); byb = {}; fn = {}
lead = [h & 1 for h in host]; host = [h // 4 for h in host]; K = len(at)
# a block's count was added where the block begins; blocks that begin in the same 64 bytes share theirs
size = collections.Counter(); begin = []; b = 0
for k in range(K):
    if lead[k] or k and at[k] != at[k - 1] + 4: b = k
    begin.append(b)
    if at[b] < 0x80663000: size[(at[b] - 0x80004000) >> 6] += 1
freq = [0.0] * K
for k in range(K):
    if at[begin[k]] < 0x80663000: q = (at[begin[k]] - 0x80004000) >> 6; freq[k] = prof[q] / size[q] / pics if prof[q] else 0.0
lhs = collections.Counter(); ins = 0; k = 0; per = {}
# functions of ours stand in for these (game::FAST, own.S): the game's own code behind them never runs
import re
R_ = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), ''); g_ = open(R_ + 'ps3/src/game_image.h').read(); i_ = g_.index('FAST[] = {')
OURS = {int(x, 16) for x in re.findall(r'0x([0-9A-Fa-f]{8})', g_[i_:g_.index('};', i_)])} | {int(x, 16) for x in re.findall(r'^\s*\{0x([0-9A-Fa-f]{8})', open(R_ + 'tools/lift/own.inc').read(), re.M)}
gone = []
while k < K:
    if at[k] in OURS:
        gone.append((at[k], freq[k])); k += 1
        while k < K and not (lead[k] and struct.unpack('>I', c[4 * (host[k] - 1):4 * host[k]])[0] in (0x4E800020, 0x4E800420)): k += 1
        continue
    if not freq[k]: k += 1; continue
    ready = [0] * 128; ver = [0] * 32; now = 0; unit = ''; two = 0; last = {}; res = {}
    while k < K and freq[k] and (at[k] not in OURS):
        w8 = freq[k]; end = host[k] + words[k]; was = now
        for h in range(host[k], end):
            if h >= host[k] + 2 and code[h - 2] == 0x409E000C: break  # the way that is hardly ever taken: another target than the usual one
            S, R, lat, u, mem, more, reason = dec(code[h]); ins += w8; t0 = now
            if two or u == unit or unit == 'b': now += 1; two = 0
            else: two = 1
            t1 = now
            for r in S:
                if ready[r] > now: now = ready[r]; two = 0; res['r'] = r
            if now > t1: why['float result' if 32 <= res['r'] < 64 else 'vector result' if 64 <= res['r'] < 96 else 'other result'] += (now - t1) * w8
            if mem:
                kind, base, off, size_ = mem; key = (base, ver[base] if isinstance(base, int) else (ver[base[0]], ver[base[1]]))
                if kind == 's':
                    for q in range(off & ~3, off + size_, 4): last[key, q >> 2] = now
                else:
                    s = max([last.get((key, q >> 2), -99) for q in range(off & ~3, off + size_, 4)])
                    if now - s < 40: why['load of a new store'] += (s + 40 - now) * w8; lhs[at[k]] += (s + 40 - now) * w8; now = s + 40; two = 0
            if more: now += more; two = 0; why[reason] += more * w8
            for r in R:
                ready[r] = now + lat
                if r < 32: ver[r] += 1
            unit = u
        per[k] = (now - was) * w8; tot['c'] += per[k]; k += 1
print('ours in their place, times a picture: ' + ', '.join('%08X %.0f' % e for e in sorted(gone, key=lambda e: -e[1])[:20]))
print('%.0f instructions of ours, about %.0f cycles a picture = %.1f ms of a PS3, without waits for memory' % (ins, tot['c'], tot['c'] / 3.2e6))
for r, n in why.most_common(): print('%10.0f %5.1f%%  %s' % (n, 100 * n / tot['c'], r))
starts = sorted({int(l.split('0x')[1][:8], 16) for l in open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'out/dis.txt')) if '\tbl ' in l or ' bl  ' in l})
for k, v in per.items():
    a = at[k]; j = bisect.bisect_right(starts, a) - 1; s = starts[j] if j >= 0 else a; g = fn.setdefault(s, [0, 0]); g[0] += v; g[1] += freq[k]
if len(sys.argv) > 6:       # one function, instruction by instruction: from to
    a, b = int(sys.argv[5], 16), int(sys.argv[6], 16)
    for k in range(bisect.bisect_left(at, a), bisect.bisect_left(at, b)): print('%08X %8.0f times %6.1f cycles %3d of ours' % (at[k], freq[k], per[k] / freq[k] if k in per else 0, (host[k + 1] if k + 1 < K else 0) - host[k]))
    sys.exit()
if N == 0:      # by the kind of the game's instruction: all of its cycles, and those spent on loads of new stores
    G = {int(l[:8], 16): l[10:].split() for l in open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'out/dis.txt')) if l[8:9] == ':'}
    skip = [(0x80560070, 0x805603DC), (0x803E0B34, 0x803E0EA0), (0x80004000, 0x80004104), (0x80376BB4, 0x80376DFC), (0x80548D8C, 0x80548E58), (0x80548EA8, 0x80548FA0), (0x80549174, 0x80549218), (0x8053D3E4, 0x8053D4C8)]
    kc = collections.Counter(); kl = collections.Counter(); kn = collections.Counter()
    for k, v in per.items():
        if any(a <= at[k] < b for a, b in skip): continue
        g = G.get(at[k], ['?']); w = g[0] + (' fifo' if 'r2' not in g[-1] and '-32768(' in g[-1] else ''); kc[w] += v; kl[w] += lhs[at[k]]; kn[w] += freq[k]
    print('left: %.0f' % sum(kc.values()))
    for w, v in kc.most_common(45): print('%-16s %9.0f cycles %9.0f of them for new stores %9.0f times' % (w, v, kl[w], kn[w]))
    sys.exit()
for s, (v, n) in sorted(fn.items(), key=lambda e: -e[1][0])[:N]: print('%08X %9.0f cycles %5.1f%%  %8.0f instructions, %.1f each' % (s, v, 100 * v / tot['c'], n, v / n))
