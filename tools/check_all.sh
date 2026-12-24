#!/bin/bash
# Dev helper: every suite except vm_wifi.py and real_moonraker.py, at the same time (about 2 minutes). Run in WSL after tools/dev.sh.
# Pictures go to tests/out.
exec 2>&1; P=$(cd "$(dirname "$0")/.." && pwd); T=$HOME/ksalt-test; export PY=$T/venv/bin/python; cp -ru "$P/tests" "$P/tools" $T/tree/; cd $T/tree; B=$PWD/dist; R=$T/run/m; rm -rf $R; mkdir -p $R
O=$T/run/e2e bash tests/e2e.sh > $R/e2e.txt 2>&1 &
bash tests/unit.sh > $R/unit.txt 2>&1 &
O=$T/run/hh bash tests/real_hh.sh > $R/rhh.txt 2>&1 &
bash tests/measure.sh > $R/measure.txt 2>&1 &
( $PY -m ziglang cc -target x86_64-linux-musl -std=gnu11 -Isrc -Ivendor tests/test_model.c src/model.c src/conf.c vendor/cJSON.c -lm -o $T/tm && cd $T/hh && $T/tm $T/tree/tests/fixtures --commands | PYTHONPATH=. $PY $T/tree/tests/hh_commands.py ) > $R/hc.txt 2>&1 &
(for r in 0 90; do timeout 170 $PY tests/vm_fb.py $T/vm dist/ssk-screen-linux-x86_64 $T/run/vm $r 2>&1 | tail -1; done) > $R/vm.txt &
printf 'macro: CLEAN_NOZZLE\nmacro: Light on | LED_ON\nmacro: Light off | LED_OFF\nmacro: BLOBIFIER_SHAKE_BUCKET\nmacro: DRY_START TEMP=45 TIMER=300 GATES=1,2,3\n' > $R/few.conf
(cat $R/few.conf; for i in $(seq 18); do echo "macro: Macro number $i | LED_ON NR=$i"; done) > $R/many.conf
look() { # NAME PORT SIZE CONF BIN
  (cd tools; exec $PY -m sim --port $2 --speed 1 < <(sleep 40)) >/dev/null 2>&1 & s=$!; sleep 1
  printf "wait Nozzle\ntap Macros\ntap CLEAN NOZZLE\nwait Running CLEAN NOZZLE\nshot $R/$1.ppm\ngone Running CLEAN NOZZLE\nquit\n" | SSK_STEP_MS=20000 timeout 60 $5 --headless -c $R/$4.conf -m 127.0.0.1:$2 --size $3 > $R/$1.txt 2>&1 && echo "ok $1" || { echo "FAIL $1"; head -3 $R/$1.txt; }; kill $s
}
X=$B/ssk-screen-linux-x86_64 Q=$T/qemu/usr/bin
look mac-small 7711 480x320 few $X & look mac-tall 7712 480x800 few $X & look mac-many 7713 480x320 many $X & look mac-big 7717 800x480 few $X &
look a64 7714 800x480 few "$Q/qemu-aarch64 $B/ssk-screen-linux-arm64" & look a7 7715 800x480 few "$Q/qemu-arm $B/ssk-screen-linux-armv7" & look a6 7716 800x480 few "$Q/qemu-arm $B/ssk-screen-linux-armv6" &
wait; cat $R/unit.txt $R/e2e.txt $R/rhh.txt $R/measure.txt $R/vm.txt; grep -c ^ok $R/hc.txt; grep -v ^ok $R/hc.txt
$PY tests/ppm2png.py "$P/tests/out" $R/mac*.ppm $T/run/e2e/macros*.ppm
