"""Run every MMU script the screen can send through the real Happy Hare, and report refusals.

    cd Happy-Hare; test_model FIXTURES --commands | PYTHONPATH=. python hh_commands.py
"""
import logging
import sys

logging.getLogger().setLevel(logging.CRITICAL)
from test.hh import session  # noqa: E402

lines = [x.strip() for x in sys.stdin if x.strip()]
heat = [x for x in lines if x.startswith("MMU_HEATER")]
lines = [x for x in lines if x not in heat]
bad = 0

# The heater needs an MMU that has one. A refusal is only logged, so look at the heater itself.
hh = session("qidi")
hh.boot(calibrate=True)
heater = hh.printer.lookup_object("heater_generic unit0_heater")
for line, want in zip(heat + ["MMU_HEATER DRY=1", "MMU_HEATER UNIT=0 TEMP=50", heat[1]], (45, 0, 45, 50, 0)):
    hh.run_gcode(line)
    got, drying = heater.target_temp, hh.printer.lookup_object("mmu").get_status(0)["drying_state"]
    ok = got == want and (want or not any(x == "active" for x in drying))
    bad += not ok
    print("%-4s %-34s target=%s drying=%s" % ("ok" if ok else "BAD", line, got, drying))
hh.close()

hh = session("boxturtle")
hh.boot(calibrate=True)
for g in range(4):
    hh.place_filament(g, position=-40.0)
    hh.run_gcode("MMU_PRELOAD GATE=%d" % g)
hh.heat_extruder(220)
known = hh.gcode.get_command_help()
for line in lines:
    name = line.split()[0]
    if "BYPASS" in line:
        hh.run_gcode("MMU_UNLOAD")
    elif name == "MMU_SELECT":  # an earlier step ejected this spool
        hh.place_filament(1, position=-40.0)
        hh.run_gcode("MMU_PRELOAD GATE=1")
    before = len(hh.errors)
    try:
        hh.run_gcode(line)
        new = list(hh.errors[before:])
    except Exception as e:
        new = ["%s: %s" % (type(e).__name__, e)]
    st = hh.mmu.get_status(0)
    ok = name in known and not new
    bad += not ok
    print("%-4s %-34s gate=%s pos=%s %s" % ("ok" if ok else "BAD", line, st["gate"], st["filament_pos"], "; ".join(map(str, new))[:200]))
hh.close()
sys.exit(bad > 0)
