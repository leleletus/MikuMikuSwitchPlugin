#!/bin/bash
# Builds the plugin for one console. Needs devkitPro's devkitA64 and Python 3 (with lz4, for the Switch 2).
#   ./build.sh switch1                    Atmosphere: hooks set as the game starts                 -> out/switch1/{subsdk9,main.npdm}
#   GAME_EXEFS=DIR ./build.sh switch2     nx2-flow: hooks made beforehand (the game's code can't be written there)
#                                                                                                  -> out/switch2/{subsdk9,<build id>.ips}
#   GAME_EXEFS=DIR ./build.sh record      nx2-flow: changes nothing and writes in the log every hook and patch the plugin would make
# DIR: the unpacked exefs of your own game, version 1.0.6 (main, subsdk0..., sdk).
set -euo pipefail
cd "$(dirname "$0")"; ROOT=$PWD; MODE="${1:-}"
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
case "$MODE" in
    switch1) FLAGS="" ;;
    switch2) LIST="${2:-tools/hooks_main.json}"; FLAGS="-DEXL_STATIC_HOOKS${MMSP_HOOKTRACE:+ -DMMSP_HOOKTRACE}${MMSP_TEST_NOCARD:+ -DMMSP_TEST_NOCARD}${MMSP_TEST_SONGS:+ -DMMSP_TEST_SONGS}" ;;
    record) LIST=tools/hooks_record.json; FLAGS="-DEXL_STATIC_HOOKS -DEXL_RECORD" ;;
    *) sed -n '2,7s/^# \{0,1\}//p' "$0"; exit 1 ;;
esac
OUT="$ROOT/out/$MODE"; rm -f source/program/exl_static.s
if [ "$MODE" != switch1 ]; then
    : "${GAME_EXEFS:?the folder of the exefs of your own game, version 1.0.6}"; export GAME_EXEFS
    python3 tools/static_hooks_rec.py gen "$LIST" "$GAME_EXEFS" source/program/exl_static.s
fi
FLAGS="$FLAGS -ffile-prefix-map=$ROOT=."   # (no folder of the computer in the result)
# (everything again only when the kind of build changes)
[ "$(cat .build_mode 2>/dev/null || true)" = "$MODE $FLAGS" ] || { make clean > /dev/null 2>&1 || true; echo "$MODE $FLAGS" > .build_mode; }
make -j"${JOBS:-$(nproc)}" MMSP_CFLAGS="$FLAGS" > build.log 2>&1 || { tail -30 build.log; exit 1; }
rm -rf "$OUT"; mkdir -p "$OUT"; cp deploy/subsdk9 "$OUT/"
if [ "$MODE" = switch1 ]; then cp deploy/main.npdm "$OUT/"
else
    ELF=$(ls ./*.elf | head -1)
    python3 tools/static_hooks_rec.py ips "$LIST" "$GAME_EXEFS" "$ELF" "$OUT/subsdk9" "$OUT/exefs_patches/x"
    python3 tools/check_nx2.py "$OUT"   # (what nx2-flow's loader would take)
    mv "$OUT"/exefs_patches/x/*.ips "$OUT/"; rm -r "$OUT/exefs_patches"
fi
sha256sum "$OUT"/*
