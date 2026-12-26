#!/bin/bash
# spu.sh <sound_spu.elf> [runs]: the SPU's sound program on a model of an SPU against the same source on this computer, mail by mail
R=$(cd "$(dirname "$0")/../.." && pwd); export E=$(cd "$(dirname "$1")" && pwd)/$(basename "$1") O=$R/out/dac; mkdir -p "$O"; cd "$R/tools/dac"
clang++ -std=c++17 -O2 -w -o "$O/spu" spu.cpp & clang++ -std=c++17 -O2 -Wno-parentheses -Ihost -idirafter "$R/ps3/src" -o "$O/ours" main.cpp -x c++ - <<< "#include \"$R/tools/dac/host/dac_memory.h\"
#define DAC_HOST
#include \"$R/ps3/src/dac.cpp\"" & wait
one() { python3 -I script.py $1 $O/s$1.in; $O/ours $O/s$1.in $O/s$1.a > $O/s$1.at 2>/dev/null; $O/spu $O/s$1.in $O/s$1.b $E > $O/s$1.bt 2> $O/s$1.err || echo "$1 stopped: $(tail -1 $O/s$1.err)"
  if cmp -s $O/s$1.a $O/s$1.b && cmp -s $O/s$1.at $O/s$1.bt; then echo same; [ $1 = 1 ] && cat $O/s1.err; rm -f $O/s$1.*; else echo "$1 differs"; fi; rm -f $O/s$1.a $O/s$1.b; }; export -f one
seq 1 ${2:-60} | xargs -P 8 -I{} bash -c 'one {}' | sort | uniq -c | sort -rn | head -12
