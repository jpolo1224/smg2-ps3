#!/usr/bin/env python3
# disc_sums.py <folder of the extracted disc> > ps3/src/disc_sums.inc: a check number for every file of the disc, in the order of the
# disc's own list (its folders have 0; the first one, which is the list's root, stands for the main program)
import struct, sys, os
from multiprocessing import Pool
R = sys.argv[1]; l = open(R + '/sys/fst.bin', 'rb').read(); n = struct.unpack_from('>I', l, 8)[0]
def check(p):  # import.cpp has the same
    h = 0xCBF29CE484222325; M = (1 << 64) - 1
    with open(p, 'rb') as f:
        while True:
            b = f.read(1 << 20)
            if not b: break
            b += bytes(-len(b) % 8)
            for w in struct.unpack('>%dQ' % (len(b) // 8), b): h = ((h ^ w) * 0x100000001B3) & M
    return (h >> 32 ^ h) & 0xFFFFFFFF
if __name__ == '__main__':
    where = [R + '/sys/main.dol']; inside = [(n, R + '/files')]
    for i in range(1, n):
        a, _, s = struct.unpack_from('>III', l, 12 * i)
        while len(inside) > 1 and i >= inside[-1][0]: inside.pop()
        k = 12 * n + (a & 0xFFFFFF); p = inside[-1][1] + '/' + l[k:l.index(0, k)].decode('latin1')
        if a >> 24: inside.append((s, p)); where.append(None)
        else: assert os.path.getsize(p) == s, p; where.append(p)
    with Pool(4) as pool: v = iter(pool.map(check, [p for p in where if p], 1))
    v = [next(v) if p else 0 for p in where]
    print('// made by tools/disc_sums.py from the US disc'); print('const uint32_t SUMS[%d] = {' % n)
    for i in range(0, n, 12): print('    ' + ' '.join('0x%08X,' % x for x in v[i:i + 12]))
    print('};')
