#!/bin/bash
# Dev helper: the pictures in the README, from the pretend printer, into docs/images. Run in WSL after tools/dev.sh.
P=$(cd "$(dirname "$0")/.." && pwd); T=$HOME/ksalt-test; PY=$T/venv/bin/python; cd "$T/tree"
R=$T/run/readme; rm -rf "$R"; mkdir -p "$R" "$P/docs/images"
printf 'macro: CLEAN_NOZZLE\nmacro: Light on | LED_ON\nmacro: Light off | LED_OFF\nmacro: Bed level | G29\nmacro: Dry PLA | DRY_START TEMP=45\nmacro: Purge line | PURGE\n' > "$R/c.conf"
heat() { printf 'tap %s\nwait Set\n' "$1"; for d in $2; do printf 'tap %s\n' "$d"; done; printf 'tap Set\nwait %s\n' "$(tr -d ' ' <<< "$2")°"; }
go() { # NAME PORT "sim options" "typed at the simulator" <steps
  export SSK_NMCLI=$R/$1.json SSK_STEP_MS=30000
  (cd "$P/tools"; exec $PY -m sim --port $2 $3 < <(eval "$4"; sleep 60)) >/dev/null 2>&1 & s=$!; sleep 1
  timeout 60 dist/ssk-screen-linux-x86_64 --headless --nmcli "$P/tools/sim/nmcli.py" -c "$R/c.conf" -m 127.0.0.1:$2 --size 800x480 > "$R/$1.txt" 2>&1 && echo "ok $1" || { echo "FAIL $1"; head -5 "$R/$1.txt"; }; kill $s
}
{ echo "wait MMU"; heat Nozzle "2 1 5"; heat Bed "6 0"; heat Chamber "4 5"; heat MMU "5 0"; printf "shot $R/printer.ppm\ntap Move\ntap Home all\nwait ~X 125\nshot $R/move.ppm\ntap Filament\ntap 3\ntap Load toolhead\nwait ~loaded in the toolhead\nsleep 300\nshot $R/filament.ppm\ntap Macros\nwait Light on\nshot $R/macros.ppm\ntap Printer\ntap Print a file\nwait Benchy.gcode\nsleep 1500\nshot $R/files.ppm\ntap Back\ntap Wi-Fi\nwait Garden shed\nsleep 500\nshot $R/wifi.ppm\nquit\n"; } | go main 7731 "--speed 8" "" &
printf "wait ~25%%\nshot $R/printing.ppm\nquit\n" | go print 7732 "--speed 8" "echo print" &
printf "wait Unlock\nsleep 500\nshot $R/paused.ppm\nquit\n" | go jam 7733 "--speed 8" "echo jam; sleep 0.8; echo print" &
{ printf 'wait T0 nozzle\ntap Tools\nwait In use\n'; heat T0 "2 1 5"; heat T2 "2 4 0"; printf "tap @448,203\nwait Switching\ngone Switching\nsleep 600\nshot $R/tools.ppm\nquit\n"; } | go tools 7734 "--speed 8 --no-mmu --extruders 6" "" &
wait; $PY tests/ppm2png.py "$P/docs/images" "$R"/*.ppm; ls -l "$P/docs/images"
