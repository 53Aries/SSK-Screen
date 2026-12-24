#!/bin/bash
# Drives the real Happy Hare controller (its own simulator) from the real screen program.
#   HH=path/to/Happy-Hare PY=python-with-its-test-requirements tests/real_hh.sh
cd "$(dirname "$0")/.."
HH=${HH:-$HOME/ksalt-test/hh} PY=${PY:-$HOME/ksalt-test/venv/bin/python} BIN=${BIN:-$PWD/dist/ssk-screen-linux-x86_64}
O=${O:-$PWD/out/hh}; mkdir -p "$O"; port=7450
one() { # NAME PROFILE <steps
  local p=$((port++)) steps; steps=$(cat)
  (
    cd "$HH"; mkfifo "$O/$1.in" 2>/dev/null; exec 9<> "$O/$1.in"
    # Its web API is only served from a terminal, so give it one
    script -qfc "$PY -m test.console --profile $2 --seed 1797 --serve $p --realtime 0.05 --plain --no-log" /dev/null < "$O/$1.in" > "$O/$1.console" 2>&1 & c=$!
    for _ in $(seq 60); do (exec 3<> /dev/tcp/127.0.0.1/$p) 2>/dev/null && break; sleep 0.25; done
    timeout 45 "$BIN" --headless -m 127.0.0.1:$p <<< "${steps//@O/$O/$1}" > "$O/$1.log" 2>&1 && echo "ok    real Happy Hare: $1" || { echo "FAIL  real Happy Hare: $1"; head -3 "$O/$1.log"; tail -5 "$O/$1.console" | cut -c1-300; }
    kill $c 2>/dev/null; rm -f "$O/$1.in"
  ) &
}
one boxturtle boxturtle <<'S'
wait Nozzle
tap Filament
wait ~toolhead is empty
shot @O-1.ppm
texts
tap 2
tap Load toolhead
wait ~gate 2  ·  loaded in the toolhead
shot @O-2.ppm
tap 0
tap Load toolhead
wait ~gate 0  ·  loaded in the toolhead
tap Unload toolhead
wait ~toolhead is empty
tap 2
tap Eject spool
wait Empty
shot @O-3.ppm
tap Recover
tap Check the sensors
wait ~toolhead is empty
quit
S
one qidi qidi <<'S'
wait Nozzle
wait MMU
tap MMU
wait MMU temperature
tap 4
tap 5
tap Set
wait Set to 45°
shot @O-1.ppm
tap MMU
tap 9
tap 0
tap Set
wait ~maximum of 65
wait Set to 45°
tap MMU
tap Off
gone Set to 45°
quit
S
one two-units ercf_vvd <<'S'
wait Nozzle
tap Filament
wait 0
shot @O-1.ppm
swipe 400,250 400,100
sleep 700
wait Bypass
shot @O-2.ppm
tap 11
sleep 100
shot @O-3.ppm
quit
S
wait
