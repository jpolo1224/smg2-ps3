#!/bin/bash
# own.sh <folder with powerpc64-ps3-elf-as>: own.S as words for the converter (own.inc), which then needs no assembler
cd "$(dirname "$0")"; T=$(mktemp -d); "$1/powerpc64-ps3-elf-as" -a64 -mregnames -maltivec -mcell -o $T/o own.S || exit 1
"$1/powerpc64-ps3-elf-objcopy" -O binary -j .text $T/o $T/b; "$1/powerpc64-ps3-elf-nm" -n $T/o > $T/n
python3 -I - $T <<'P' > own.inc
import struct, sys, re
t = sys.argv[1]; b = open(t + '/b', 'rb').read(); at = {'length': 0x805C8B60, 'distance': 0x805C8C10, 'root': 0x80007B60, 'turned_root': 0x8000D7A0, 'direction': 0x805C8AC0, 'search': 0x80635620, 'compare': 0x8063E0E4}
n = [(int(l.split()[0], 16), l.split()[2]) for l in open(t + '/n')]; n.sort()
print('// made of own.S by own.sh')
for (a, x), (e, _) in zip(n, n[1:]): print('{0x%08Xu, {%s}},  // %s' % (at[x], ', '.join('0x%08Xu' % w for w in struct.unpack('>%dI' % ((e - a) // 4), b[a:e])), x))
P
rm -r $T
