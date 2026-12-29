#!/bin/bash
# pkg.sh: makes out/smg2-ps3.pkg from the linked program. Runs only on the machine that has the game (see package.py).
# Needs PSL1GHT's tools/geohot/include/{keys,oddkeys}.h in tools-local/sign.
set -euo pipefail
R=$(cd "$(dirname "$0")/.." && pwd); B=$R/tools-local/ppu/bin/powerpc64-ps3-elf; D=$R/build/pkg; ID=UP0001-SMG2PS301_00-0000000000000000
[ -d "$D" ] && mv "$D" "$(mktemp -d "${TMPDIR:-/tmp}/smg2-ps3-pkg-old.XXXXXX")/"
mkdir -p "$D/USRDIR"
"$B-strip" -o "$R/build/stripped.elf" "$R/out/EBOOT.BIN"
printf '\x66' | dd of="$R/build/stripped.elf" bs=1 seek=7 conv=notrunc 2>/dev/null # strip forgets which system it is for
cp "$R/art/ICON0.PNG" "$R/art/PIC1.PNG" "$D/"
python3 -I "$R/tools/sfo.py" "$D/PARAM.SFO" SMG2PS301 "Super Mario Galaxy 2"
cp "$R/out/ci/spu/vtx_spu.elf" "$R/out/ci/spu/sound_spu.elf" "$D/USRDIR/"
part() { printf '\n\n======== %s ========\n\n' "$1"; cat "$2"; }
{ echo "Super Mario Galaxy 2 for PlayStation 3. Source code: https://github.com/jpolo1224/smg2-ps3"
  part "This port, and the renderer of mkwps3 by rooklz (GPL-3.0)" "$R/LICENSE"
  part "The renderer's notices" "$R/ps3/gx/THIRD-PARTY-NOTICES.md"
  part "Reading texture packs (MIT)" "$R/ps3/src/LICENSE.packs"
  part "PS3 compatibility code" "$R/ps3/compat/LICENSE"
  part "Roboto, the letters of the settings (Apache License 2.0)" "$R/ps3/licenses/Roboto.txt"
  part "PSL1GHT and its RSX library" "$R/ps3/gx/src/librsx/LICENSE"; } > "$D/USRDIR/licenses.txt"
# nothing from the disc may ever ship as a file
if find "$D" -type f | sed "s|^$D/||" | grep -vxE 'ICON0.PNG|PIC1.PNG|PARAM.SFO|USRDIR/(vtx_spu.elf|sound_spu.elf|licenses.txt)'; then echo "a file that doesn't belong in the package"; exit 1; fi
python3 -I "$R/tools/package.py" "$R/build/stripped.elf" "$D" "$ID" "$R/tools-local/sign" "$R/out/smg2-ps3.pkg"
python3 -I "$R/tools/package.py" read "$R/out/smg2-ps3.pkg" "$R/tools-local/sign"
md5 "$R/out/smg2-ps3.pkg"
