#!/bin/bash
# build.sh: our code for the PS3, as objects. The game's code is not here: it is added on the builder's own computer
# (tools/game_object.sh, tools/link.sh).
set -o pipefail
export R=$(cd "$(dirname "$0")/.." && pwd); export O=$R/build; mkdir -p "$O/o"
export CXX="$PS3DEV/ppu/bin/ppu-g++" AS="$PS3DEV/ppu/bin/ppu-gcc" I="-I$PSL1GHT/ppu/include -I$PSL1GHT/ppu/include/rsx -I$PS3DEV/ppu/include -I$PS3DEV/portlibs/ppu/include"
{ ls "$R"/ps3/src/*.cpp "$R"/ps3/src/*.S "$R"/ps3/compat/*.c; find "$R/ps3/gx/src" -name '*.c'; } > "$O/part"
# COUNT_BLOCKS=1: every block of our code counts how often it runs (tools/blocks.pl), for measuring
# TRACE_LOADS=1: every load and store notes its address (tools/loads.pl), for the model of the caches
gcc() { if [ -n "$COUNT_BLOCKS$TRACE_LOADS" ]; then local a=() x; for x; do [ "$x" = -c ] && x=-S; [ "$x" = "$o" ] && x=$o.s; a+=("$x"); done
    "${a[@]}" && perl "$R/tools/$([ -n "$TRACE_LOADS" ] && echo loads || echo blocks).pl" < "$o.s" > "$o.k.s" && $AS -mcpu=cell -maltivec -c "$o.k.s" -o "$o"; else "$@"; fi; }
export -f gcc
[ -n "$TRACE_LOADS" ] && export I="$I -DTRACE_LOADS"
one() { n=${1##*/ps3/}; o=$O/o/${n//\//_}.o
  case $1 in
    *.S) $AS -mcpu=cell -Wa,-mregnames -c "$1" -o "$o" 2> "$o.err";;
    */ps3/gx/*) case "$1" in *gx_render.c|*vertex_loader.c) V="-fno-tree-vectorize -fno-tree-slp-vectorize";; *) V=;; esac; gcc $AS $V -std=gnu11 -mcpu=cell -mhard-float -maltivec -mabi=altivec -O3 -fcommon -fno-strict-aliasing -D__PS3__ -DNDEBUG -DLOG_LEVEL_COMPILED=3 -I"$R/ps3/gx" $I -w -c "$1" -o "$o" 2> "$o.err";;
    *.c) gcc $AS -O2 -mcpu=cell -w -include $R/ps3/compat/ps3compat.h -I"$R/ps3/compat" $I -c "$1" -o "$o" 2> "$o.err";;
    *) gcc $CXX -std=gnu++20 -O2 -g1 -w -mcpu=cell -maltivec -mabi=altivec -fno-strict-aliasing -fwrapv -ffp-contract=off -ffunction-sections -fdata-sections -DNDEBUG -D__PS3__ -I"$R/ps3/src" -I"$R/ps3/compat" $I -c "$1" -o "$o" 2> "$o.err";;
  esac && echo "OK $n" || { echo "FAIL $n"; grep -m12 -E "rror:" "$o.err" || tail -n 12 "$o.err"; }; }
export -f one
# (No -mminimal-toc: our addresses fit into the one table, and with it every small function stores a register only to load it
# again at once, which a PS3 waits 40 cycles for.)
xargs -P "$(nproc)" -I{} bash -c 'one {}' < "$O/part" | tee "$O/result" | grep -v ^OK
echo "$(grep -c ^OK "$O/result") of $(wc -l < "$O/part") files"
! grep -q ^FAIL "$O/result"
