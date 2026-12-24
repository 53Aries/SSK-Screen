"""Dump real Happy Hare status payloads as test fixtures.

Run from a Happy-Hare checkout with its test requirements installed:
    PYTHONPATH=. python /path/to/hh_dump.py OUTDIR boxturtle ercf_vvd
"""
import json
import logging
import os
import sys

logging.getLogger().setLevel(logging.CRITICAL)
from test.hh import session  # noqa: E402  (Happy Hare's own harness)

out = sys.argv[1]
for prof in sys.argv[2:]:
    hh = session(prof)
    hh.boot(calibrate=True)
    for g in (0, 1):
        hh.place_filament(g, position=-40.0)
        hh.run_gcode("MMU_PRELOAD GATE=%d" % g)
    look = hh.printer.lookup_object
    data = {"mmu": look("mmu").get_status(0), "mmu_machine": look("mmu_machine").get_status(0)}
    with open(os.path.join(out, "hh4_%s.json" % prof), "w") as f:
        json.dump(data, f, default=str, indent=1)
    hh.close()
