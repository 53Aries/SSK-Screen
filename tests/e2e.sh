#!/bin/bash
# End-to-end runs of the real binary against the simulator, all at once (about 50 s).
#   tests/e2e.sh [name...]    needs: aiohttp in $PY, and dist/ssk-screen-linux-x86_64
cd "$(dirname "$0")/.."
PY=${PY:-$HOME/ksalt-test/venv/bin/python} BIN=${BIN:-$PWD/dist/ssk-screen-linux-x86_64} O=${O:-$PWD/out/e2e}
rm -rf "$O"; mkdir -p "$O"
port=7300

# run NAME "sim options" "ssk-screen options" "what to type at the simulator, with sleeps" <steps
run() {
  local name=$1; [ -z "$ONLY" ] || [[ " $ONLY " = *" $name "* ]] || { port=$((port+1)); return; }
  local so=$2 wo=$3 kb=$4 p=$((port++)) steps; steps=$(cat); want="$want $name"
  (
    mkfifo "$O/$name.kb"; (cd tools && eval exec $PY -m sim --port $p "$so") < "$O/$name.kb" > "$O/$name.sim" 2>&1 & sim=$!
    exec 9> "$O/$name.kb"; (eval "$kb") >&9 & sleep 1
    timeout 50 $BIN --headless -m 127.0.0.1:$p $wo <<< "${steps//@O/$O/$name}" > "$O/$name.log" 2>&1; rc=$?
    trap '' PIPE  # the simulator may be gone already; set only now so that ssk-screen does not inherit it
    echo quit >&9 2>/dev/null; exec 9>&-; sleep 0.2; kill $sim 2>/dev/null
    if [ $rc = 0 ] && ! grep -q Traceback "$O/$name.sim"; then echo "ok    $name"; touch "$O/$name.ok"; else echo "FAIL  $name (status $rc)"; head -4 "$O/$name.log"; grep -A8 Traceback "$O/$name.sim" | tail -5; fi
  ) &
}
ONLY="$*"

run filament "--speed 6" "" "" <<'S'
wait Nozzle
tap Filament
wait ~toolhead is empty
tap 3
tap Load toolhead
wait ~loaded in the toolhead
tap 1
tap Load toolhead
wait ~T1, gate 1  ·  loaded
tap Load toolhead
wait Already loaded
tap Eject spool
wait Unload the toolhead first
tap Unload toolhead
wait ~toolhead is empty
tap 7
tap Eject spool
wait This gate is empty
tap Load spool
gone Empty
tap Eject spool
wait Empty
tap Bypass
tap Load toolhead
wait ~Bypass  ·  loaded
tap Unload toolhead
wait ~Bypass  ·  toolhead is empty
tap 5
tap Check gate
gone PETG ?
tap Recover
wait Where is the filament?
tap In the toolhead
wait ~loaded in the toolhead
quit
S

run jam "--speed 8" "" "echo jam; sleep 0.8; echo print" <<'S'
wait ~two_colour
wait Unlock
shot @O.ppm
wait ~To fix: free the filament
tap Filament
wait ~part way
tap Printer
tap Unlock
gone Unlock
tap Filament
tap 0
tap Load toolhead
wait ~T0, gate 0  ·  loaded
tap Printer
tap Resume
wait Pause
tap Pause
wait Resume
tap Cancel print
wait Cancel this print?
tap Keep printing
tap Resume
wait Pause
shot @O-run.ppm
tap Cancel print
wait Cancel this print?
tap Keep printing
quit
S

run shutdown "" "" "sleep 2.5; echo shutdown" <<'S'
wait Nozzle
wait Klipper has stopped
wait ~Timer too close
shot @O.ppm
tap Firmware restart
wait Klipper is not running
wait Nozzle
wait Ready
tap Stop
wait Klipper has stopped
quit
S

# The printer goes away, then a second simulator takes its place on the same port (and gets the final quit).
run reconnect "" "" 'sleep 3; echo quit; sleep 3; cd tools; exec $PY -m sim --speed 8 --port $p < $O/reconnect.kb > $O/reconnect.sim2 2>&1' <<'S'
wait Nozzle
wait Looking for the printer
shot @O.ppm
gone Looking for the printer
wait Nozzle
tap Filament
tap 3
tap Load toolhead
wait ~loaded in the toolhead
quit
S

# The line stays open but nothing answers: noticed after two silent spells of 15 s.
run frozen "" "" 'sleep 2; kill -STOP $sim; sleep 34; kill -CONT $sim' <<'S'
wait Nozzle
sleep 26000
wait Looking for the printer
gone Looking for the printer
wait Nozzle
wait Ready
quit
S

run move "--speed 8" "" "" <<'S'
wait Nozzle
tap Move
wait ~X not homed
tap  Y
wait Home the printer first
tap Home all
wait ~X 125.0    Y 125.0    Z 10.0
tap 50 mm
tap X 
wait ~X 175.0
sleep 200
tap 0.1 mm
tap Motors off
wait ~X not homed
quit
S

run heat "--speed 8" "" "" <<'S'
wait Nozzle
tap Nozzle
wait Set
tap 9
tap 9
tap 9
tap Set
wait ~out of range
tap Nozzle
tap 2
tap 1
tap 5
tap Set
wait Set to 215°
wait 215°
tap Filament
tap Extrude
sleep 300
tap Printer
tap Nozzle
tap Off
wait Off, still hot
tap Chamber
wait Chamber temperature
tap 6
tap 0
tap Set
wait Set to 60°
tap MMU
wait MMU temperature
tap 9
tap 0
tap Set
wait ~maximum of 65
tap MMU
tap 4
tap 5
tap Set
wait Set to 45°
shot @O.ppm
tap MMU
tap Off
gone Set to 45°
wait Set to 60°
quit
S

# Other printers: a chamber sensor without a heater; an oddly named heater, found by itself or named in the settings
run sensor "--speed 8 --dryers 0 --chamber temperature_sensor\ Enclosure_Temp" "" "" <<'S'
wait Chamber
wait No heater
wait 31°
gone MMU
tap Chamber
wait ~no chamber heater
shot @O.ppm
quit
S
run oddname "--speed 8 --dryers 2 --chamber heater_generic\ hot_box" "" "" <<'S'
wait Hot box
wait MMU 0
tap MMU 1
wait MMU 1 temperature
tap 4
tap 0
tap Set
wait Set to 40°
shot @O.ppm
tap Hot box
tap 5
tap 0
tap Set
wait Set to 50°
quit
S
printf 'chamber: hot_box\npreset: PLA, 210, 60\n' > "$O/named.conf"
run named "--chamber heater_generic\ hot_box" "-c $O/named.conf -m 127.0.0.1:$port" "" <<'S'
wait Chamber
wait MMU
quit
S
printf 'chamber: nonsense\n' > "$O/wrong.conf"
run wrong "--chamber ''" "-c $O/wrong.conf -m 127.0.0.1:$port" "" <<'S'
wait ~called "nonsense"
wait Nozzle
gone Chamber
quit
S

cat > "$O/macros.conf" <<'C'
macro: CLEAN_NOZZLE
macro: Light on | LED_ON
macro: gcode_macro BROKEN
macro = Dry PLA | DRY_START TEMP=45 GATES=1,2
macro:
C
for i in $(seq 16); do echo "macro: Extra $i | LED_ON NR=$i"; done >> "$O/macros.conf"
run macros "" "-c $O/macros.conf -m 127.0.0.1:$port" "sleep 15; echo print" <<'S'
wait Nozzle
tap Macros
wait CLEAN NOZZLE
wait Light on
shot @O.ppm
tap CLEAN NOZZLE
wait Running CLEAN NOZZLE
shot @O-run.ppm
tap Light on
wait ~Wait for the last command
tap Filament
sleep 200
tap Macros
gone Running CLEAN NOZZLE
tap Light on
sleep 300
gone ~Running
tap BROKEN
wait ~Must home axis first
tap Dry PLA
wait ~Unknown command:"DRY_START"
swipe 400,300 400,40
sleep 600
tap Extra 16
sleep 200
wait Extra 16
tap Printer
wait ~two_colour
tap Macros
tap Extra 16
wait Run Extra 16?
shot @O-ask.ppm
tap Don't run
gone Run Extra 16?
tap Extra 16
tap Run
gone Run Extra 16?
quit
S

echo "blank_after: 2" > "$O/blank.conf"
run blank "" "-c $O/blank.conf -m 127.0.0.1:$port" "" <<'S'
wait Nozzle
sleep 2600
tap Move
sleep 300
wait Nozzle
tap Move
wait Home all
quit
S

echo "rotate: 90" > "$O/rot.conf"
run rotate "" "-c $O/rot.conf -m 127.0.0.1:$port --size 480x800" "" <<'S'
wait Nozzle
shot @O.ppm
quit
S

run files "--speed 6" "" "sleep 9; echo upload" <<'S'
wait Nozzle
tap Print a file
wait Benchy.gcode
wait Schlüsselanhänger groß.gcode
wait Drawer
gone .thumbs
gone readme.txt
shot @O.ppm
tap Many
wait 1 / 34
wait part_000.gcode
shot @O-many.ppm
tap @760,440
wait 2 / 34
wait part_006.gcode
tap @760,100
wait 1 / 34
tap Back
wait Benchy.gcode
tap Drawer
tap Small parts
wait clip.gcode
tap Back
wait divider.gcode
tap Back
tap Empty
wait ~no G-code files
tap Back
wait just_uploaded.gcode
tap just_uploaded.gcode
wait ~15 min  ·  1.5 m  ·  5 g  ·  PLA
shot @O-ask.ppm
tap Back
gone Print
tap Drawer
tap divider.gcode
wait ~2 h 10 min
tap Print
wait Pause
wait Drawer/divider.gcode
quit
S

# A name with quotes, spaces and accents reaches Klipper unharmed, and a file that vanished says so
run names "--speed 6" "" "" <<'S'
wait Nozzle
tap Print a file
wait Drawer
tap @760,440
wait 2 / 2
tap bracket "left" 40%.gcode
wait ~ABS
tap Print
wait Pause
wait bracket "left" 40%.gcode
tap Cancel print
tap Cancel print
wait Print a file
tap Print a file
wait Drawer
tap @760,440
tap no_details.gcode
wait ~left no details
tap Print
wait Pause
quit
S

export SSK_NMCLI="$O/nmcli.json"
nm="--nmcli $PWD/tools/sim/nmcli.py"
run wifi "" "$nm" "" <<'S'
wait Nozzle
tap Wi-Fi
wait Not connected
wait Garden shed
shot @O.ppm
tap Office
wait ~needs a user name
tap Workshop
wait Password for Workshop
tap w
tap r
tap o
tap n
tap g
tap p
tap a
tap Connect
wait ~at least 8 characters
tap s
tap s
shot @O-keys.ppm
tap Connect
wait ~Connecting to Workshop
wait ~accept that password
wait Not connected
wait 82%
quit
S

# Joining, the saved list, forgetting; every kind of key; and Wi-Fi while there is no printer
export SSK_NMCLI="$O/nmcli2.json"
run wifi2 "" "$nm" "sleep 11; echo shutdown" <<'S'
wait Nozzle
tap Wi-Fi
wait Café: upstairs
tap Café: upstairs
tap 
tap P
tap a
tap #+=
tap $
tap @
tap abc
tap 
tap 
tap 
tap 3
tap 4
tap x
tap Space
tap z
wait Pa$34x z
tap Connect
wait ~Connected to Café: upstairs
wait Café: upstairs  ·  192.168.7.42
wait ~Connected  61%
tap Guest
wait ~Connected to Guest
wait Guest  ·  192.168.7.42
wait ~Saved  61%
tap Café: upstairs
wait ~password is saved
tap Forget
gone ~Saved
tap Guest
wait ~address is 192.168.7.42
tap Forget
wait Not connected
wait Klipper has stopped
quit
S
run nommu "--no-mmu" "" "" <<'S'
wait Nozzle
tap Filament
wait ~No MMU found
tap Extrude
wait Heat the nozzle first
shot @O.ppm
quit
S
# Two extruders: both nozzles on the Printer page, the switch on the Move and Filament pages
run idex "--no-mmu --extruders 2 --speed 4" "" "" <<'S'
wait T0 nozzle
wait T1 nozzle
gone Tools
shot @O-1.ppm
tap T1 nozzle
wait T1 nozzle temperature
tap 2
tap 1
tap 0
tap Set
wait Set to 210°
tap Move
wait T0 in use
tap Use T1
wait Switching to T1
wait T1 in use
wait Use T0
shot @O-2.ppm
tap Use T0
wait T0 in use
tap Filament
wait These buttons move the filament of T0
tap Extrude
wait Heat the T0 nozzle first
sleep 5200
tap Use T1
wait T1 in use
wait These buttons move the filament of T1
tap Extrude
sleep 300
gone ~first
shot @O-3.ppm
tap Printer
wait 210°
shot @O-4.ppm
quit
S

# Eight: a page of their own. With names, own commands, and an extruder whose macro doesn't exist
printf 'tool: Black\ntool: White | PICK_TOOL TOOL=1\ntool:\ntool: | NOT_THERE\n' > "$O/tools.conf"
run tools "--no-mmu --extruders 8 --speed 4" "-c $O/tools.conf" "sleep 14; echo print" <<'S'
wait Black nozzle
gone White nozzle
tap Tools
wait White
wait T7
wait In use
shot @O-1.ppm
tap T2
wait T2 nozzle temperature
tap 1
tap 9
tap 0
tap Set
wait Set to 190°
tap @361,203
wait Switching
gone Switching
tap Printer
wait White nozzle
tap Tools
tap @708,203
wait Unknown command:"NOT_THERE"
sleep 5200
tap @708,438
wait Switching
shot @O-2.ppm
gone Switching
tap Printer
wait T7 nozzle
wait ~two_colour
tap Tools
tap @708,203
wait Not during a print
quit
S

# With an MMU, T0 and T1 are its own tools
run idex-mmu "--extruders 2" "" "" <<'S'
wait T1 nozzle
tap Move
tap Use T1
wait ~MMU's own tools
shot @O.ppm
tap Filament
wait ~toolhead is empty
gone Use T1
quit
S
wait
# A scenario that never reported counts as failed.
bad=0; for n in $want; do [ -e "$O/$n.ok" ] || { echo "NOT OK: $n"; bad=1; }; done
[ -n "$want" ] || { echo "no such scenario"; bad=1; }
exit $bad
