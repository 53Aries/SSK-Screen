#!/bin/bash
# Memory, CPU time and wakeups of the real binary over 30 s, in five situations at once.
cd "$(dirname "$0")/.."
PY=${PY:-$HOME/ksalt-test/venv/bin/python} BIN=${BIN:-$PWD/dist/ssk-screen-linux-x86_64}; port=7500
printf 'blank_after: 1\n' > /tmp/ssk-screen-blank.conf
one() { # NAME SIMOPTS SSKOPTS STEPS
  local p=$((port++))
  (
    (cd tools && exec $PY -m sim --port $p $2 < <(sleep 60)) >/dev/null 2>&1 & s=$!; sleep 1
    $BIN --headless $3 -m 127.0.0.1:$p < <(printf "$4"; sleep 60) >/dev/null & w=$!
    sleep 6
    read -r u0 k0 < <(awk '{print $14, $15}' /proc/$w/stat); c0=$(awk '/^voluntary/{print $2}' /proc/$w/status)
    sleep 30
    read -r u1 k1 < <(awk '{print $14, $15}' /proc/$w/stat); c1=$(awk '/^voluntary/{print $2}' /proc/$w/status)
    awk -v n="$1" -v t=$((u1+k1-u0-k0)) -v hz=$(getconf CLK_TCK) -v c=$((c1-c0)) '
      /^VmHWM/{hwm=$2} /^VmRSS/{r=$2} /^RssAnon/{a=$2}
      END{printf "%-28s memory %.1f MB (own %.1f, peak %.1f)   cpu %.2f%% of one core   %.1f wakeups/s\n", n, r/1024, a/1024, hwm/1024, t/hz/30*100, c/30}' /proc/$w/status
    kill $w $s 2>/dev/null
  ) 2>/dev/null &
}
one "idle, Printer page" "" "" ""
one "printing, Filament page" "--print" "" "wait ~two_colour\ntap Filament\n"
one "list of 200 files" "" "" "wait Nozzle\ntap Print a file\nwait Many\ntap Many\n"
one "Wi-Fi page" "" "--nmcli $PWD/tools/sim/nmcli.py" "wait Nozzle\ntap Wi-Fi\n"
one "screen off" "" "-c /tmp/ssk-screen-blank.conf" ""
wait
