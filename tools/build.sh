#!/bin/bash
# build.sh: our code for the PS3, as objects. The game's code is not here: it is added on the builder's own computer
# (tools/game_object.sh, tools/link.sh).
set -o pipefail
export R=$(cd "$(dirname "$0")/.." && pwd); export O=$R/build; mkdir -p "$O/o"
export CXX="$PS3DEV/ppu/bin/ppu-g++" AS="$PS3DEV/ppu/bin/ppu-gcc" I="-I$PSL1GHT/ppu/include -I$PSL1GHT/ppu/include/rsx -I$PS3DEV/ppu/include"
{ ls "$R"/ps3/src/*.cpp "$R"/ps3/src/*.S "$R"/ps3/compat/*.c; find "$R/ps3/gx/src" -name '*.c'; } > "$O/part"
one() { n=${1##*/ps3/}; o=$O/o/${n//\//_}.o
  case $1 in
    *.S) $AS -mcpu=cell -Wa,-mregnames -c "$1" -o "$o" 2> "$o.err";;
    */ps3/gx/*) $AS -std=gnu11 -mcpu=cell -mhard-float -maltivec -mabi=altivec -mminimal-toc -O3 -fcommon -fno-strict-aliasing -D__PS3__ -DNDEBUG -DLOG_LEVEL_COMPILED=3 -I"$R/ps3/gx" $I -w -c "$1" -o "$o" 2> "$o.err";;
    *.c) $AS -O2 -mcpu=cell -w -include $R/ps3/compat/ps3compat.h -I"$R/ps3/compat" $I -c "$1" -o "$o" 2> "$o.err";;
    *) $CXX -std=gnu++20 -O2 -g1 -w -mcpu=cell -maltivec -mabi=altivec -mminimal-toc -fno-strict-aliasing -fwrapv -ffp-contract=off -ffunction-sections -fdata-sections -DNDEBUG -D__PS3__ -I"$R/ps3/src" -I"$R/ps3/compat" $I -c "$1" -o "$o" 2> "$o.err";;
  esac && echo "OK $n" || { echo "FAIL $n"; grep -m12 -E "rror:" "$o.err" || tail -n 12 "$o.err"; }; }
export -f one
xargs -P "$(nproc)" -I{} bash -c 'one {}' < "$O/part" | tee "$O/result" | grep -v ^OK
echo "$(grep -c ^OK "$O/result") of $(wc -l < "$O/part") files"
! grep -q ^FAIL "$O/result"
