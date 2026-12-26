#!/usr/bin/env python3
# ppe_own.py <blocks-N.bin> <game.elf> <objdump> [n] [function]: about how many cycles of a PS3's processor each function of
# OURS costs a picture (tools/ppe.py has the model and does the same for the game's code). The program has to be made with
# COUNT_BLOCKS=1: the counters it carries (tools/blocks.pl) are left out of the sum. With a function: its blocks; with "why": who waits for what.
import sys, struct, subprocess, collections, bisect
sys.argv, args = [sys.argv[0]], sys.argv[1:]
import importlib.util, os
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'ppe.py')).read(); src = src[src.index("F, V, CR"):src.index("tot = collections.Counter()")]; exec(src)
d = open(args[0], 'rb').read(); pics = struct.unpack('>f', d[:4])[0]; cnt = struct.unpack('>%dI' % (len(d) // 4 - 1), d[4:]); N = int(args[3]) if len(args) > 3 else 45; only = args[4] if len(args) > 4 else None
e = open(args[1], 'rb').read(); shoff = struct.unpack('>Q', e[40:48])[0]; shn = struct.unpack('>H', e[60:62])[0]; secs = [struct.unpack('>IIQQQQIIQQ', e[shoff + 64 * i:shoff + 64 * i + 64]) for i in range(shn)]
def at_(a, n):       # the file's bytes at an address
    for x in secs:
        if x[1] == 1 and x[2] & 2 and x[3] <= a < x[3] + x[5]: return e[x[4] + a - x[3]:x[4] + a - x[3] + n]
syms = {}; start = 0; code_ = [(x[3], x[3] + x[5]) for x in secs if x[1] == 1 and x[2] & 5 == 4]
for x in secs:
    if x[1] != 2: continue
    st = secs[x[6]]
    for o in range(x[4], x[4] + x[5], 24):
        n, info, other, shndx, v, size = struct.unpack('>IBBHQQ', e[o:o + 24]); name = e[st[4] + n:e.index(b'\0', st[4] + n)].decode()
        if name == '__start_blkcnt': start = v
        if (info & 15) != 2 and not (name and name[0] == '.' and (info & 15) == 0 and name[1:2] != 'L'): continue
        if not any(a <= v < b for a, b in code_):
            q = at_(v, 8)
            if not q: continue
            v = struct.unpack('>Q', q)[0]       # through its descriptor
        if name: syms[v] = name.lstrip('.')
f_ = subprocess.run(['c++filt'], input='\n'.join(syms.values()), capture_output=True, text=True).stdout.split('\n'); syms = sorted(zip(syms, f_)); sa = [q[0] for q in syms]
OUT = collections.defaultdict(lambda: [0.0, 0.0, 0.0]); why = collections.Counter(); blocks = []; total = 0; ins = 0
WHO = collections.defaultdict(collections.Counter); cur = ['']
def model(ws, f):
    ready = [0] * 128; ver = [0] * 32; now = 0; unit = ''; two = 0; last = {}; w8 = collections.Counter()
    for w in ws:
        S, R, lat, u, mem, more, reason = dec(w)
        if two or u == unit or unit == 'b': now += 1; two = 0
        else: two = 1
        t1 = now; r_ = 0
        for r in S:
            if ready[r] > now: now = ready[r]; two = 0; r_ = r
        if now > t1: w8['float result' if 32 <= r_ < 64 else 'vector result' if 64 <= r_ < 96 else 'other result'] += now - t1
        if mem:
            kind, base, off, size = mem; key = (base, ver[base] if isinstance(base, int) else (ver[base[0]], ver[base[1]]))
            if kind == 's':
                for q in range(off & ~3, off + size, 4): last[key, q >> 2] = now
            else:
                s = max([last.get((key, q >> 2), -99) for q in range(off & ~3, off + size, 4)])
                if now - s < 40: w8['load of a new store'] += s + 40 - now; now = s + 40; two = 0
        if more: now += more; two = 0; w8[reason] += more
        for r in R:
            ready[r] = now + lat
            if r < 32: ver[r] += 1
        unit = u
    for k, v in w8.items(): why[k] += v * f; WHO[k][cur[0]] += v * f
    return now + 1
for s in secs:
    if s[1] != 1 or s[2] & 5 != 4: continue
    code = struct.unpack('>%dI' % (s[5] // 4), e[s[4]:s[4] + s[5] // 4 * 4]); base = s[3]; marks = []
    for i in range(len(code) - 8):
        if code[i] == 0xF961FEC0 and code[i + 1] == 0xF981FEB8 and code[i + 7] == 0xE961FEC0:
            hi = code[i + 2] & 0xFFFF; lo = code[i + 3] & 0xFFFF; a = (hi << 16) + lo - ((lo & 0x8000) << 1); marks.append((i, (a - start) // 4))
    for q, (i, c) in enumerate(marks):
        f = cnt[c] / pics if 0 <= c < len(cnt) else 0
        if not f: continue
        end = marks[q + 1][0] if q + 1 < len(marks) else len(code); a = base + 4 * i; j = bisect.bisect_right(sa, a) - 1
        if j + 1 < len(sa): end = min(end, (sa[bisect.bisect_right(sa, a)] - base) // 4) if bisect.bisect_right(sa, a) < len(sa) else end
        cur[0] = syms[j][1]; ws = code[i + 8:end]; cy = model(ws, f) * f; n = len(ws) * f; o = OUT[syms[j][1]]; o[0] += cy; o[1] += n; o[2] = max(o[2], f); total += cy; ins += n; blocks.append((cy, f, a, end - i - 8, syms[j][1]))
print('%.0f instructions, about %.0f cycles a picture = %.1f ms of a PS3, without waits for memory' % (ins, total, total / 3.2e6))
for r, n in why.most_common(): print('%10.0f %5.1f%%  %s' % (n, 100 * n / total, r))
if only == 'why':
    for k in WHO: print(k + ': ' + ', '.join('%s %.0fK' % (q[:28], v / 1000) for q, v in WHO[k].most_common(16)))
elif only:
    for cy, f, a, n, s in sorted((b for b in blocks if only in b[4]), key=lambda b: -b[0])[:N]: print('%08X %9.0f cycles %8.0f times %4d instructions  %s' % (a, cy, f, n, s[:50]))
else:
    for s, (cy, n, f) in sorted(OUT.items(), key=lambda x: -x[1][0])[:N]: print('%9.0f cycles %5.1f%% %9.0f instructions, most run block %8.0f times  %s' % (cy, 100 * cy / total, n, f, s[:90]))
