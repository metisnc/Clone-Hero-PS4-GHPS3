#!/usr/bin/env bash
# Compile le GH Dongle Tester en .pkg (TITLE_ID GHDT00001, n'ecrase pas Clone Hero).
# Prerequis : OO_PS4_TOOLCHAIN (OpenOrbis), clang, ld.lld, python3.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
TC="${OO_PS4_TOOLCHAIN:?OO_PS4_TOOLCHAIN non defini}"
OUT="$HERE/build"
PKG_ROOT="$OUT/pkg_root"
TITLE_ID="GHDT00001"
CONTENT_ID="IV0000-${TITLE_ID}_00-GHDONGLETESTER00"
VER="01.00"

rm -rf "$OUT"
mkdir -p "$PKG_ROOT/sce_sys" "$PKG_ROOT/sce_module"

echo "=== Compilation ==="
clang --target=x86_64-pc-freebsd12-elf -std=c11 -fPIC -O2 -Wall -Wno-unused-function \
    -isysroot "$TC" -isystem "$TC/include" -I"$ROOT" \
    -c "$HERE/main.c" -o "$OUT/main.o"

echo "=== Edition des liens ==="
ld.lld -m elf_x86_64 -pie --script "$TC/link.x" --eh-frame-hdr \
    -o "$OUT/tester.elf" -L"$TC/lib" "$TC/lib/crt1.o" "$OUT/main.o" \
    -lc -lkernel -lSceVideoOut -lSceUserService -lSceSystemService -lSceSysmodule

"$TC/bin/linux/create-fself" -in="$OUT/tester.elf" -out="$OUT/tester.oelf" \
    --eboot "$PKG_ROOT/eboot.bin" --paid 0x3800000000000011

for mod in libc.prx libSceFios2.prx; do
    src="$(find "$TC" -name "$mod" | head -n 1)"
    cp -f "$src" "$PKG_ROOT/sce_module/$mod"
done
cp -f "$ROOT/icon0.png" "$PKG_ROOT/sce_sys/icon0.png"

echo "=== param.sfo ==="
PKG_TOOL="$TC/bin/linux/PkgTool.Core"
SFO="$PKG_ROOT/sce_sys/param.sfo"
"$PKG_TOOL" sfo_new "$SFO"
"$PKG_TOOL" sfo_setentry "$SFO" APP_TYPE --type Integer --maxsize 4 --value 1
"$PKG_TOOL" sfo_setentry "$SFO" APP_VER --type Utf8 --maxsize 8 --value "$VER"
"$PKG_TOOL" sfo_setentry "$SFO" ATTRIBUTE --type Integer --maxsize 4 --value 0
"$PKG_TOOL" sfo_setentry "$SFO" CATEGORY --type Utf8 --maxsize 4 --value "gd"
"$PKG_TOOL" sfo_setentry "$SFO" CONTENT_ID --type Utf8 --maxsize 48 --value "$CONTENT_ID"
"$PKG_TOOL" sfo_setentry "$SFO" DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
"$PKG_TOOL" sfo_setentry "$SFO" SYSTEM_VER --type Integer --maxsize 4 --value 0
"$PKG_TOOL" sfo_setentry "$SFO" TITLE --type Utf8 --maxsize 128 --value "GH Dongle Tester"
"$PKG_TOOL" sfo_setentry "$SFO" TITLE_ID --type Utf8 --maxsize 12 --value "$TITLE_ID"
"$PKG_TOOL" sfo_setentry "$SFO" VERSION --type Utf8 --maxsize 8 --value "$VER"

echo "=== PKG ==="
python3 - "$PKG_ROOT" "$OUT/tester.gp4" "$CONTENT_ID" << 'EOF'
import os, sys
root, gp4, cid = sys.argv[1:4]
files, dirs = [], set()
for d, _, names in os.walk(root):
    for n in sorted(names):
        full = os.path.abspath(os.path.join(d, n))
        rel = os.path.relpath(full, root).replace("\\", "/")
        files.append(f'    <file targ_path="{rel}" orig_path="{full}"/>')
        if "/" in rel:
            dirs.add(rel.split("/")[0])
dir_xml = "\n".join(f'    <dir targ_name="{d}"/>' for d in sorted(dirs))
open(gp4, "w").write(f'''<?xml version="1.0" encoding="utf-8" standalone="yes"?>
<psproject fmt="gp4" version="1000">
  <volume>
    <volume_type>pkg_ps4_app</volume_type>
    <volume_id>PS4VOLUME</volume_id>
    <volume_ts>2026-01-01 00:00:00</volume_ts>
    <package content_id="{cid}" passcode="00000000000000000000000000000000" storage_type="digital50" app_type="full"/>
    <chunk_info chunk_count="1" scenario_count="1">
      <chunks><chunk id="0" layer_no="0" label="Chunk #0"/></chunks>
      <scenarios default_id="0"><scenario id="0" type="sp" initial_chunk_count="1" label="Scenario #0">0</scenario></scenarios>
    </chunk_info>
  </volume>
  <files img_no="0">
{chr(10).join(files)}
  </files>
  <rootdir>
{dir_xml}
  </rootdir>
</psproject>
''')
EOF
"$PKG_TOOL" pkg_build "$OUT/tester.gp4" "$OUT"
mv -f "$OUT/$CONTENT_ID.pkg" "$OUT/gh_dongle_tester.pkg"
ls -la "$OUT/gh_dongle_tester.pkg"
