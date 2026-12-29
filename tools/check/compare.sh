#!/bin/bash
# compare.sh: a stage that compares by red takes the part its operands name, not always the register's red
cd "$(dirname "$0")/../.."; mkdir -p out/check; D=ps3/gx/src
clang -std=gnu11 -w -O1 -DGX_HOST -include stddef.h -I$D -I$D/core/gx -I$D/common -I$D/video/rsx -o out/check/compare tools/check/compare.c ${1:-$D/video/rsx/tev_program.c} $D/core/gx/gx_state.c $D/core/gx/bp.c tools/check/state_rest.c -Wl,-undefined,dynamic_lookup && out/check/compare
