#!/bin/bash
# Cross-compiles SSK Screen with zig, so nobody needs a compiler on the printer.
#   tools/build.sh [target...]     targets: linux-x86_64 linux-arm64 linux-armv7 linux-armv6 windows
# Needs python with the 'ziglang' package: ZIG="path/to/python -m ziglang"
set -euo pipefail
cd "$(dirname "$0")/.."
ZIG=${ZIG:-python3 -m ziglang}
OBJ=${OBJ:-build}
JOBS=${JOBS:-$(( $(nproc) > 2 ? $(nproc) - 2 : 1 ))}
targets=("$@"); [ $# -gt 0 ] || targets=(linux-x86_64 linux-arm64 linux-armv7 linux-armv6 windows)
mkdir -p dist

for t in "${targets[@]}"; do
  plat="src/plat_linux.c src/headless.c" libs= extra=
  case $t in
    linux-x86_64) triple=x86_64-linux-musl ;;
    linux-arm64)  triple=aarch64-linux-musl ;;
    linux-armv7)  triple=arm-linux-musleabihf extra=-mcpu=cortex_a7 ;;
    linux-armv6)  triple=arm-linux-musleabihf extra=-mcpu=arm1176jzf_s ;;
    windows)      triple=x86_64-windows-gnu plat=src/plat_win.c libs="-lws2_32 -lgdi32 -luser32" ;;
    *) echo "unknown target $t" >&2; exit 2 ;;
  esac
  flags="-target $triple $extra -Os -g0 -std=gnu11 -ffunction-sections -fdata-sections -DLV_CONF_INCLUDE_SIMPLE -Isrc -Ivendor -Ivendor/lvgl"
  out=$OBJ/$t; mkdir -p "$out"
  lib=$out/liblvgl.a
  if [ ! -f "$lib" ] || [ src/lv_conf.h -nt "$lib" ]; then
    rm -rf "$out/lv"; mkdir -p "$out/lv"
    find vendor/lvgl/src -name '*.c' | nl -ba -w1 -s' ' |
      xargs -P "$JOBS" -L 8 bash -c 'while [ $# -gt 1 ]; do '"$ZIG"' cc '"$flags"' -w -c "$2" -o "'"$out"'/lv/$1.o" || exit 255; shift 2; done' _
    $ZIG ar rcs "$lib" "$out"/lv/*.o
  fi
  exe=dist/ssk-screen-$t; [ "$t" = windows ] && exe=dist/ssk-screen.exe
  $ZIG cc $flags -Wall -Wextra -Wno-unused-parameter src/main.c src/conf.c src/model.c src/mr.c src/files.c src/net.c src/kit.c src/ui.c src/ui_list.c src/ui_macros.c src/ui_tools.c $plat \
    src/fonts/*.c vendor/cJSON.c "$lib" -Wl,--gc-sections -s -lm $libs -o "$exe"
  rm -f dist/*.pdb
  ls -l "$exe" | awk '{printf "%s  %.1f MB\n", $NF, $5/1048576}'
done
