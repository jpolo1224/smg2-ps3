#!/bin/bash
# same.sh [commit] [runs]: the sound program as it is now against an earlier one of ours, mail by mail; and the PS3's way of
# doing eight samples at once against plain sums
set -e
R=$(cd "$(dirname "$0")/../.." && pwd); export O=$R/out/dac; mkdir -p "$O"; cd "$R/tools/dac"; F="-std=c++17 -O2 -Wno-parentheses -Ihost -idirafter $R/ps3/src"
sed -n '/^#ifndef DAC_VMX_TEST/,$p' ../../ps3/src/dac_vec.h | sed -e '1,/^inline V16 v_ld(/{/^inline V16 v_ld(/!d;}' -e 's/^#endif//' -e 's/int16_t\* const\*/B16* const*/g; s/const int16_t\*/const B16*/g; s/int16_t\* p/B16* p/g; s/int16_t\* out/B16* out/g; s/int16_t t\[8\]/B16 t[8]/; s/int32_t t\[4\]/B32 t[4]/g' > "$O/vec.inc"
clang++ $F -w -o "$O/vec" vec.cpp & P=$!
H="#include \"$R/tools/dac/host/dac_memory.h\"
#define DAC_HOST"
clang++ $F -fsanitize=undefined,address -fno-sanitize-recover -o "$O/ours" main.cpp -x c++ - <<< "$H
#include \"$R/ps3/src/dac.cpp\"" & Q=$!
git -C "$R" show ${1:-5026b36}:ps3/src/dac.cpp > "$O/before.inc"
clang++ $F -o "$O/ref" main.cpp -x c++ - <<< "$H
#include \"$O/before.inc\""; wait $P $Q
"$O/vec" 300000
seq 1 ${2:-200} | xargs -P 6 -n 1 bash one.sh > "$O/result"; sort "$O/result" | uniq -c | sort -rn | head
