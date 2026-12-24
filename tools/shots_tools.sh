#!/bin/bash
# Dev helper: pictures of printers with 2 to 8 extruders at several screen sizes, into tests/out (t-*.png). Run in WSL after tools/dev.sh.
P=$(cd "$(dirname "$0")/.." && pwd); T=$HOME/ksalt-test; export PY=$T/venv/bin/python; cd $T/tree
R=$T/run/m; mkdir -p $R; rm -f $R/t-*
look() { # NAME PORT SIZE N
  (cd tools; exec $PY -m sim --port $2 --no-mmu --extruders $4 --speed 6 < <(sleep 25)) >/dev/null 2>&1 & s=$!; sleep 1
  if [ $4 = 2 ]; then body="wait T1 nozzle\nshot $R/t-$1-1.ppm\ntap Move\nwait Use T1\nshot $R/t-$1-2.ppm\ntap Filament\nwait Use T1\nshot $R/t-$1-3.ppm\n"
  else body="wait T0 nozzle\nshot $R/t-$1-1.ppm\ntap Tools\nwait In use\ntap T1\ntap 2\ntap 1\ntap 0\ntap Set\nwait Set to 210°\nsleep 300\nshot $R/t-$1-2.ppm\n"; fi
  printf 'macro: A\n' > $R/one.conf
  printf "${body}quit\n" | timeout 30 dist/ssk-screen-linux-x86_64 --headless -c $R/one.conf -m 127.0.0.1:$2 --size $3 > $R/t-$1.txt 2>&1 && echo "ok $1" || { echo "FAIL $1"; head -20 $R/t-$1.txt; }; kill $s
}
look s2 7721 480x320 2 & look s6 7722 480x320 6 & look t8 7723 480x800 8 & look t2 7724 480x800 2 & look ts6 7727 320x480 6 & look b5 7726 1024x600 5 & look b6 7728 800x480 6 & wait
rm -f "$P"/tests/out/t-*; $PY tests/ppm2png.py "$P/tests/out" $R/t-*.ppm
