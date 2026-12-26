# script.py <seed> <out>: a sound program's day: tables, voices of every kind, reverbs, and frames mixed in turns
import random, struct, sys
r = random.Random(int(sys.argv[1])); o = bytearray(); B = 0x80000000
VP, TAB, AFC, RV, RING, ARAM, OUT = B + 0x10000, B + 0x40000, B + 0x41000, B + 0x42000, B + 0x50000, B + 0x100000, B + 0x80000
def mem(a, b): o.extend(b'M' + struct.pack('>2I', a, len(b)) + bytes(b))
def mail(m): o.extend(b'S' + struct.pack('>I', m & 0xffffffff))
def cmd(*w): mail(len(w)); [mail(x) for x in w]
w16 = lambda l: struct.pack('>%dH' % len(l), *[x & 0xffff for x in l])
wild = int(sys.argv[1]) % 4 == 3
taps = []
for i in range(64): a = i / 64; taps += [int(-2000 * a * (1 - a)), int(32767 * (1 - a)), int(32767 * a), int(-2000 * a * (1 - a))]
if wild: taps = [r.randrange(65536) for _ in range(256)]
import math
sine = [int(32767 * math.sin(i / 127 * math.pi / 2)) for i in range(128)]
mem(TAB, w16(taps + [r.randrange(65536) for _ in range(256)] + sine))
mem(AFC, w16([0, 0, 2048, 0, 0, 2048, 1024, 1024, 4096, -2048, 3584, -1536, 3072, -1024, 4608, -2560, 4200, -2248, 4800, -2300, 5120, -3072, 2048, -2048, 1024, -1024, -1024, 1024, -1024, 0, -2048, 0]))
mem(ARAM, bytes(r.randrange(256) for _ in range(0x30000)))
IDS = [0xD00, 0xD60, 0xF40, 0xCA0, 0xE80, 0xEE0, 0xC00, 0xC50, 0xDC0, 0xE20, 0x9A0, 0xFA0, 0xB00]
def voice(n):
    v = [r.randrange(65536) if wild else 0 for _ in range(0xC0)]
    src = r.choice([0, 1, 3, 4, 5, 5, 7, 8, 8, 9, 9, 9, 9, 10, 11, 12, 16, 16, 33, 33] + ([99] if wild else []))
    v[0] = int(r.random() < .95); v[1] = 0; v[2] = r.choice([r.randrange(0x400, 0x2000), 0x1000, r.randrange(1, 65536), r.randrange(0x3f00, 0x4100)])
    v[4] = 1; v[5] = 0; v[6] = int(r.random() < .05)
    for c in range(6): v[8 + 4 * c:11 + 4 * c] = [r.choice([0] + IDS + ([0x123] if wild else [])), r.randrange(-0x7fff if wild else 0, 0x7fff), r.choice([0, r.randrange(0x7fff)])]
    v[0x28] = r.randrange(128) << 8 | r.randrange(128); v[0x29:0x2c] = [r.randrange(0x7fff), r.randrange(0x7fff), r.randrange(0x7fff)]; v[0x2c] = int(r.random() < .5)
    v[0x30] = r.randrange(0x1000); length = r.choice([r.randrange(1, 0x100), r.randrange(0x100, 0x4000), r.randrange(1, 64) * 16]); loop = r.randrange(length)
    v[0x34], v[0x35] = 0, r.randrange(length) if src != 33 else 0
    if src == 33: v[0x34] = r.randrange(length)
    v[0x3a], v[0x3b] = 0, r.choice([length, r.randrange(1, 0x4000)])
    v[0x80] = src; v[0x81] = r.randrange(2); v[0x82], v[0x83] = r.randrange(65536), r.randrange(65536); v[0x84] = r.choice([0, 0x20]); v[0x85] = int(r.random() < .1)
    base = r.randrange(0, 0x8000) * 2; ab = base + (ARAM if src == 33 else 0)
    la = ARAM + 2 * r.randrange(0x4000) if src == 33 else loop
    v[0x88:0x8e] = [la >> 16, la & 0xffff, 0 if src != 33 else length, length, ab >> 16, ab & 0xffff]
    v[0xa4:0xa9] = r.choice([[0x7fff, 0, 0, 0, 0], [r.randrange(-20000, 20000) for _ in range(4)] + [0], [0x3000, 0x2000, 0x2800, -0x1000, r.choice([0, 0x40, 0x7f, 0x20])]])
    mem(VP + n * 0x180, w16(v))
def reverbs():
    l = []
    for k in range(4): l += [r.randrange(4), r.randrange(1, 9), (RING + k * 0x4000) >> 16, (RING + k * 0x4000) & 0xffff, r.choice([0, 0xD00, 0xE80, 0xDC8, 0x9A0]), r.randrange(0x6000), r.choice([0, 0xD60, 0xEE0, 0xE28, 0xDC0]), r.randrange(-0x6000, 0x6000)] + [r.randrange(-0x1800, 0x2000) for _ in range(8)]
    mem(RV, w16(l))
reverbs(); N = 64
for n in range(N): voice(n)
cmd(0x81000000 | N, VP, TAB, AFC, RV); cmd(0x8E000000, ARAM); cmd(0x8D000000, 0); cmd(0x80000000)
for f in range(12):
    if f % 4 == 3: reverbs()
    for n in range(N):
        if r.random() < .08: voice(n)
    k = r.randrange(1, 8); cmd(0x82000000 | k << 16 | r.choice([0x1000, 0x2000, 0x0800, r.randrange(65536)]), OUT + 0x4000 * (f & 1), OUT + 0x2000 + 0x4000 * (f & 1), 0, 0)
    if r.random() < .3: cmd(0x83000000)  # waits its turn
    for _ in range(k):
        for g in range(4): mail(0); mail(g << 16 | r.choice([0xffff, 0xffff, r.randrange(65536)]))
    mail(0xCDD10003)
open(sys.argv[2], 'wb').write(o)
