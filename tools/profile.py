#!/usr/bin/env python3
"""profile.py <profile-*.bin> [listing] [how many]: where the game's instructions of a picture go, by function (a program
made with LIFT_COUNT=1 writes the files, see ps3/src/runtime.cpp). Functions begin where a bl leads, or behind a blr."""
import re, struct, sys, bisect
d = open(sys.argv[1], 'rb').read(); pictures = struct.unpack('>f', d[:4])[0]; n = struct.unpack('>%dI' % (len(d) // 4 - 1), d[4:])
starts = set(); inside = []
if len(sys.argv) > 2:
    for l in open(sys.argv[2]):
        m = re.match(r'([0-9a-f]{8}):\s+(\S+)\s*(.*)', l)
        if not m: continue
        a = int(m[1], 16)
        if m[2] == 'bl': starts.add(int(re.search(r'0x([0-9a-f]+)', m[3])[1], 16))
        if m[2] == 'stwu' and m[3].startswith('r1,-'): starts.add(a)
S = sorted(starts); by = {}
for i, v in enumerate(n):
    if not v: continue
    a = 0x80004000 + 64 * i
    k = bisect.bisect_right(S, a + 32) - 1; f = S[k] if k >= 0 else a
    by.setdefault(f, [0, 0]); by[f][0] += v
whole = sum(n); print('%.0f pictures, %.0f instructions each' % (pictures, whole / pictures)); so_far = 0
for f, (v, _) in sorted(by.items(), key=lambda x: -x[1][0])[:int(sys.argv[3]) if len(sys.argv) > 3 else 40]:
    so_far += v; print('%08X %8.0f  %5.2f%%  %5.1f%%' % (f, v / pictures, 100 * v / whole, 100 * so_far / whole))
