#!/bin/bash
# check.sh <Faceship's source> [runs]: our sound program and Faceship's on the same input, mail by mail
set -e
R=$(cd "$(dirname "$0")/../.." && pwd); O=$R/out/dac; mkdir -p "$O"; cd "$R/tools/dac"
clang++ -std=c++17 -O2 -Wall -Wno-parentheses -fsanitize=undefined,address -fno-sanitize-recover -Ihost -idirafter "$R/ps3/src" -o "$O/ours" main.cpp -x c++ - <<< "#include \"$R/tools/dac/host/dac_memory.h\"
#define DAC_HOST
#include \"$R/ps3/src/dac.cpp\"" 
sed "s|DAC/mod.rs|$1/crates/audio/src/dac/mod.rs|" ref.rs > "$O/ref.rs"
rustc --edition 2024 -O --crate-type rlib --crate-name sb4_runtime -o "$O/libsb4_runtime.rlib" runtime.rs 2> "$O/rust.txt" || { cat "$O/rust.txt"; exit 1; }
rustc --edition 2024 -O -A warnings --extern sb4_runtime="$O/libsb4_runtime.rlib" -o "$O/ref" "$O/ref.rs"
export O; seq 1 ${2:-200} | xargs -P 6 -n 1 bash one.sh > "$O/result"
sort "$O/result" | uniq -c | sort -rn | head
