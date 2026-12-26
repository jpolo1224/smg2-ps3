#!/usr/bin/env python3
"""loads.py <loads.bin> <elf> <objdump> [n] [KB of the second cache] [function]: what our own code had to wait for in memory on
a PS3, from the ring a TRACE_LOADS=1 build writes (tools/loads.pl), through a model of the caches: 32 KB for data (4 ways,
stores go through), 512 KB shared (8 ways), lines of 128 bytes. The game's own code is not in the ring; it shares both
caches, so ask with 256 KB as well. 40 cycles from the second cache, 450 from memory; code misses are not in it."""
import struct, subprocess, sys, bisect
from collections import defaultdict, OrderedDict
ring, elf, od = sys.argv[1:4]; N = int(sys.argv[4]) if len(sys.argv) > 4 else 40; KB = int(sys.argv[5]) if len(sys.argv) > 5 else 512; only = sys.argv[6] if len(sys.argv) > 6 else None
d = open(ring, 'rb').read(); at = struct.unpack_from('>I', d)[0]; d = d[4:]; d = d[at:] + d[:at]
nm = od.replace('objdump', 'nm'); syms = []; E = open(elf, 'rb').read()
sh, = struct.unpack_from('>Q', E, 40); size, count, names = struct.unpack_from('>3H', E, 58); S = [struct.unpack_from('>IIQQQQIIQQ', E, sh + i * size) for i in range(count)]; nt = S[names][4]
opd = next(s for s in S if E[nt + s[0]:].split(b'\0', 1)[0] == b'.opd')
for l in subprocess.run([nm, '-C', elf], stdout=subprocess.PIPE).stdout.decode('utf-8', 'replace').splitlines():
    f = l.split(None, 2)   # a function's name stands for its entry in .opd, which has the address of its code
    if len(f) == 3 and opd[3] <= int(f[0], 16) < opd[3] + opd[5]: syms.append((struct.unpack_from('>Q', E, opd[4] + int(f[0], 16) - opd[3])[0], f[2]))
syms.sort(); addr = [s[0] for s in syms]; name = lambda pc: syms[bisect.bisect_right(addr, pc) - 1][1].replace('(anonymous namespace)::', '').split('(')[0]
def data_names():
    v = []
    for l in subprocess.run([nm, '-C', '-S', elf], stdout=subprocess.PIPE).stdout.decode('utf-8', 'replace').splitlines():
        f = l.split(None, 3)
        if len(f) == 4 and f[2] in 'bBdDrR': v.append((int(f[0], 16), int(f[1], 16), f[3]))
    return sorted(v)
D = data_names(); da = [x[0] for x in D]
def what(a):
    i = bisect.bisect_right(da, a) - 1
    if i >= 0 and a < D[i][0] + D[i][1]: return D[i][2]
    return '%04X....' % (a >> 16)
class Cache:
    def __init__(s, size, ways): s.n = size // 128 // ways; s.w = ways; s.s = [OrderedDict() for _ in range(s.n)]
    def touch(s, line, make=True):
        q = s.s[line % s.n]
        if line in q: q.move_to_end(line); return True
        if make:
            if len(q) >= s.w: q.popitem(last=False)
            q[line] = 1
        return False
l1, l2 = Cache(32 << 10, 4), Cache(KB << 10, 8); e = [(a, p & 0xFFFFFF, p >> 24) if a != 0xFFFFFFFF else (a, 0, 0) for a, p in struct.iter_unpack('>2I', d)]
marks = [i for i, x in enumerate(e) if x[0] == 0xFFFFFFFF]
print(len(e), 'entries,', len(marks), 'pictures begin')
if len(marks) < 2: sys.exit('no whole picture in the ring')
warm = marks[len(marks) // 2] if len(marks) > 2 else marks[0]; end = marks[-1]; pics = sum(warm <= m < end for m in marks)
second, memory, place, stores = defaultdict(int), defaultdict(int), defaultdict(int), defaultdict(int); threads = defaultdict(int); ahead = defaultdict(int)
for i, (a, pc, th) in enumerate(e[:end]):
    if a == 0xFFFFFFFF or not pc: continue
    st = pc & 1; line = a >> 7; count = i >= warm
    if pc & 2:   # asked for ahead: taken to be there in time
        if not l1.touch(line) and not l2.touch(line) and count: ahead[pc & ~3] += 1
        continue
    if st:
        l1.touch(line, False)
        if not l2.touch(line) and count: stores[pc & ~1] += 1
    elif not l1.touch(line):
        if l2.touch(line):
            if count: second[pc & ~1] += 1
        elif count: memory[pc & ~1] += 1; place[(name(pc), what(a))] += 1; threads[th] += 1
print(f'asked for ahead and taken from memory: {sum(ahead.values()) / pics:.0f} a picture')
S, M, W = (sum(x.values()) / pics for x in (second, memory, stores))
print(f'{pics} pictures counted, second cache {KB} KB: a picture {S:.0f} loads from the second cache, {M:.0f} from memory (stores to lines not there {W:.0f}): about {(S * 40 + M * 450) / 3.2e6:.2f} ms; by thread', {hex(k): round(v / pics) for k, v in threads.items()})
f = defaultdict(lambda: [0, 0, 0])
for k, t in enumerate((second, memory, stores)):
    for pc, n in t.items(): f[name(pc)][k] += n / pics
for n, (s, m, w) in sorted(f.items(), key=lambda x: -(x[1][0] * 40 + x[1][1] * 450))[:N]: print(f'{s * 40 + m * 450:9.0f} cycles  second {s:6.0f}  memory {m:6.0f}  stores {w:6.0f}  {n}')
print('\nfrom memory, by what is read')
for (n, w), c in sorted(place.items(), key=lambda x: -x[1])[:N]: print(f'{c / pics:7.0f}  {n:34s} {w}')
if only:
    print()
    for pc, c in sorted(((p, c) for p, c in memory.items() if only in name(p)), key=lambda x: -x[1])[:20]: print(f'{c / pics:7.0f}  {pc:08X} {name(pc)}')
