#!/bin/bash
# Dev helper: screenshots of every page at a few screen sizes, into tests/out.
P=$(cd "$(dirname "$0")/.." && pwd); T=$HOME/ksalt-test; O=$T/tree/out; rm -rf "$O"; mkdir -p "$O" "$P/tests/out"
one() {
  port=$1 size=$4$2 extra=$3; export SSK_NMCLI=$O/nmcli$1.json
  (cd "$P/tools" && exec "$T/venv/bin/python" -m sim --port $port --speed 6 $extra < <(sleep 40)) > "$O/sim$port.log" 2>&1 & local S=$!
  sleep 1
  { printf 'wait Nozzle\nshot %s/%s-1idle.ppm\ntap Nozzle\nwait Set\nshot %s/%s-2keypad.ppm\ntap 2\ntap 2\ntap 0\ntap Set\ntap Move\ntap Home all\nsleep 700\nshot %s/%s-3move.ppm\ntap Filament\n' $O $size $O $size $O $size
    [ "$extra" = --no-mmu ] || printf 'wait Load toolhead\ntap 3\ntap Load toolhead\nsleep 500\nshot %s/%s-4loading.ppm\nwait In toolhead\ntap Eject spool\nsleep 150\nshot %s/%s-5toast.ppm\ntap Recover\nsleep 100\nshot %s/%s-6recover.ppm\ntap Close\nsleep 5200\n' $O $size $O $size $O $size
    printf 'sleep 100\nshot %s/%s-7end.ppm\n' $O $size
    printf 'tap Printer\ntap Print a file\nwait Benchy.gcode\nshot %s/%s-8files.ppm\ntap Benchy.gcode\nwait ~41 min\nshot %s/%s-9ask.ppm\ntap Back\nsleep 100\ntap Back\ntap Wi-Fi\nwait Garden shed\nshot %s/%s-Awifi.ppm\ntap Workshop\ntap w\ntap 7\nshot %s/%s-Bkeys.ppm\nquit\n' $O $size $O $size $O $size $O $size; } | timeout 38 "$T/tree/dist/ssk-screen-linux-x86_64" --headless --nmcli "$P/tools/sim/nmcli.py" -m 127.0.0.1:$port --size $2 | sed "s/^/$size: /"
  kill $S 2>/dev/null
}
one 7211 800x480 & one 7212 480x320 & one 7213 1024x600 & one 7214 480x800 & one 7215 801x480 --no-mmu & one 7216 480x320 "--dryers 2" five- & one 7217 480x800 "--dryers 2" five- & one 7218 800x480 "--dryers 2" five- &
wait
python3 "$P/tests/ppm2png.py" "$P/tests/out" "$O"/*.ppm; ls "$P/tests/out" | wc -l
