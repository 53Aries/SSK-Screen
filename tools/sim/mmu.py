"""A Happy Hare v4 MMU: two 4-gate units, with the status fields and commands of the real driver.

Field names and types follow tests/fixtures/hh4_*.json, which were captured from Happy Hare itself.
"""

import time

UNKNOWN, BYPASS = -1, -2
EMPTY, AVAILABLE, BUFFERED = 0, 1, 2
UNLOADED, HOMED_GATE, START_BOWDEN, IN_BOWDEN, END_BOWDEN, HOMED_ENTRY = 0, 1, 2, 3, 4, 5
HOMED_EXTRUDER, EXTRUDER_ENTRY, HOMED_TS, IN_EXTRUDER, LOADED = 6, 7, 8, 9, 10
BOWDEN = 720.0

# colour, material, vendor, name, temp, spool id, grams left, grams when full, status
SPOOLS = [
    ("E4572E", "PLA", "Polymaker", "PolyTerra Lava Red", 210, 11, 742, 1000, AVAILABLE),
    ("F3EFE6", "PLA", "Polymaker", "PolyTerra Cotton White", 210, 12, 388, 1000, BUFFERED),
    ("17181A", "PLA", "Prusament", "Galaxy Black", 215, 13, 910, 1000, AVAILABLE),
    ("2E86AB", "PLA", "eSun", "PLA+ Blue", 215, 14, 96, 1000, AVAILABLE),
    ("F2B134", "PETG", "Overture", "PETG Yellow", 240, 15, 655, 1000, AVAILABLE),
    ("3FA34D", "PETG", "Overture", "PETG Green", 240, 16, 512, 1000, UNKNOWN),
    ("E4572E", "PLA", "Polymaker", "PolyTerra Lava Red", 210, 17, 1000, 1000, AVAILABLE),
    ("", "", "", "", 200, -1, -1, -1, EMPTY),
]
DRYING = {"PLA": [45, 300], "PLA+": [55, 300], "PETG": [60, 300], "TPU": [55, 300], "ABS": [70, 300],
          "ASA": [65, 300], "NYLON": [75, 600], "PC": [75, 600], "PVA": [75, 600]}


class MmuError(Exception):
    def __init__(self, reason, hint=""):
        super().__init__(reason)
        self.reason, self.hint = reason, hint


def rgb(color):
    c = color if len(color) >= 6 else "000000"
    return [round(int(c[i:i + 2], 16) / 255, 3) for i in (0, 2, 4)]


class Mmu:
    def __init__(self, printer, dryers=1):
        self.p, self.dryers = printer, dryers
        self.fault = None            # set from the demo page: what the next move runs into
        n = self.n = len(SPOOLS)
        cols = list(zip(*SPOOLS))
        self.s = {
            "enabled": True, "kalico": 0, "num_gates": n, "is_homed": True, "print_state": "ready", "unit": 0,
            "tool": 0, "gate": 0, "active_filament": {}, "num_toolchanges": 0, "last_tool": -1, "next_tool": -1,
            "slicer_purge": -1, "toolchange_purge_volume": 0.0, "last_toolchange": "Unknown", "operation": "",
            "filament": "Unloaded", "filament_position": 0.0, "filament_position_live": 0.0, "homing": None,
            "config_changes": {"mmu_parameters": {"drying_data": DRYING}},
            "filament_pos": UNLOADED, "filament_direction": -1, "pending_spool_id": -1,
            "tool_extrusion_multipliers": [1.0] * n, "tool_speed_multipliers": [1.0] * n, "action": "Idle",
            "sync_drive": False, "sync_mode": 0, "hotend_off_time": None, "idle_timeout_time": None,
            "reason_for_pause": "", "pause_hint": "", "spoolman_support": "readonly", "bowden_progress": -1,
            "encoder": {"encoder_pos": 0.0, "detection_length": 10.0, "min_headroom": 7.4, "headroom": 9.1,
                        "desired_headroom": 5.0, "detection_mode": 2, "enabled": True, "flow_rate": 97},
            "runout": False, "is_paused": False, "is_locked": False, "is_in_print": False, "has_bypass": True,
            "sync_feedback_state": "neutral", "sync_feedback_enabled": True, "sync_feedback_bias_raw": 0.0,
            "sync_feedback_bias_modelled": 0.0, "sync_feedback_flow_rate": 98.0,
            "flowguard": {"trigger": "", "reason": "", "level": 0.0, "max_clog": 0.0, "max_tangle": 0.0,
                          "active": False, "enabled": True},
            "ttg_map": list(range(n)), "endless_spool_groups": [0, 1, 2, 3, 4, 5, 0, 7],
            "endless_spool_enabled": 1, "endless_spool": 1,
            "gate_status": list(cols[8]), "gate_filament_name": list(cols[3]), "gate_material": list(cols[1]),
            "gate_vendor": list(cols[2]), "gate_color": list(cols[0]), "gate_temperature": list(cols[4]),
            "gate_spool_id": list(cols[5]), "gate_speed_override": [100] * n, "gate_spool_rfid": [""] * n,
            "gate_remaining_weight": list(cols[6]), "gate_initial_weight": list(cols[7]),
            "gate_color_rgb": [rgb(c) for c in cols[0]], "slicer_color_rgb": [[0.0] * 3] * n,
            "slicer_tool_map": {"tools": {}, "referenced_tools": [], "initial_tool": None, "purge_volumes": [],
                                "total_toolchanges": None, "skip_automap": False},
            "extruder_name": "extruder", "extruder_filament_remaining": 2.0, "selector": {"has_bypass": True},
            "sensors": {}, "espooler": ["off"] * n, "drying_state": [""] * n, "drying": [None, None], "fans": [],
        }
        self.machine = {
            "happy_hare_version": "4.3.0", "num_units": 2, "num_gates": n,
            "unit_0": self._unit("unit0", 0, True, dryers > 0), "unit_1": self._unit("unit1", 4, False, dryers > 1)}
        self.defaults = {k: list(self.s[k]) for k in ("ttg_map", "endless_spool_groups")}
        self.sync()

    @staticmethod
    def _unit(name, first, bypass, dryer):
        u = {"name": name, "display_name": "BoxTurtle-%d" % (first // 4), "vendor": "BoxTurtle", "version": "1.0",
                "num_gates": 4, "first_gate": first, "selector_type": "VirtualSelector", "is_homed": True,
                "has_bypass": bypass, "can_crossload": True, "multi_gear": True, "filament_buffer": True}
        if dryer:
            u.update(environment_sensor="temperature_sensor %s_env" % name, filament_heater="heater_generic %s_dryer" % name)
        return u

    # -- state ----------------------------------------------------------------
    def sync(self):
        """Derive the fields the driver derives"""
        s, g, pos = self.s, self.s["gate"], self.s["filament_pos"]
        s["filament"] = "Loaded" if pos == LOADED else "Unloaded" if pos == UNLOADED else "Unknown"
        s["is_paused"] = s["is_locked"] = s["print_state"] in ("pause_locked", "paused")
        s["is_in_print"] = s["print_state"] in ("printing", "pause_locked", "paused")
        s["sync_drive"] = pos == LOADED and s["print_state"] == "printing"
        s["unit"] = 0 if g < 0 else g // 4
        if g >= 0:
            s["active_filament"] = {
                "filament_name": s["gate_filament_name"][g], "material": s["gate_material"][g],
                "vendor": s["gate_vendor"][g], "color": s["gate_color"][g], "td": None,
                "spool_id": s["gate_spool_id"][g], "temperature": s["gate_temperature"][g]}
        else:
            s["active_filament"] = {}
        have = g >= 0 and s["gate_status"][g] > 0
        s["sensors"] = {
            "mmu_entry": have, "mmu_exit": have and pos >= HOMED_GATE,
            "extruder": pos >= HOMED_ENTRY, "toolhead": pos >= HOMED_TS,
            "filament_compression": False, "filament_tension": False,
            "filament_proportional": True, "encoder": START_BOWDEN <= pos}

    def set(self, **kw):
        self.s.update(kw)
        self.sync()

    def snapshot(self):
        return dict(self.s, sensors=dict(self.s["sensors"]), encoder=dict(self.s["encoder"]),
                    flowguard=dict(self.s["flowguard"]), drying=list(self.s["drying"]))

    def tool_for(self, gate):
        ttg = self.s["ttg_map"]
        if 0 <= self.s["tool"] < self.n and ttg[self.s["tool"]] == gate:
            return self.s["tool"]
        return ttg.index(gate) if gate in ttg else UNKNOWN

    def tick(self, now, dt, rnd):
        s = self.s
        if s["print_state"] == "printing" and s["filament_pos"] == LOADED:
            bias = max(-1.0, min(1.0, s["sync_feedback_bias_modelled"] + rnd.uniform(-0.12, 0.12)))
            s["sync_feedback_bias_modelled"] = s["sync_feedback_bias_raw"] = round(bias * 0.97, 2)
            s["sync_feedback_state"] = "tension" if bias < -0.5 else "compressed" if bias > 0.5 else "neutral"
            s["encoder"]["headroom"] = round(max(4.5, min(10, s["encoder"]["headroom"] + rnd.uniform(-0.5, 0.5))), 1)
            level = s["flowguard"]["level"] * 0.9 + rnd.uniform(-0.04, 0.04)
            s["flowguard"].update(level=round(level, 2), active=True)
            g = s["gate"]
            if g >= 0 and s["gate_remaining_weight"][g] > 0:
                w = list(s["gate_remaining_weight"])
                w[g] = round(max(0, w[g] - 0.02 * dt), 2)
                s["gate_remaining_weight"] = w
        elif s["flowguard"]["active"]:
            s["flowguard"]["active"] = False
        if s["hotend_off_time"] and now > s["hotend_off_time"]:
            s["hotend_off_time"] = None
            self.p.obj["extruder"]["target"] = 0.0
        for i, d in enumerate(s["drying"]):
            if d and now > d["end_time"]:
                self._stop_drying(i)
                self.p.respond("// MMU: Drying cycle finished on unit %d" % i)

    # -- filament moves ---------------------------------------------------------
    async def _act(self, action, seconds, **kw):
        self.set(action=action, **kw)
        await self.p.sleep(seconds)

    async def load(self):
        s, g = self.s, self.s["gate"]
        if g == UNKNOWN:
            raise MmuError("No gate is selected", "select a gate first")
        if s["filament_pos"] == LOADED:
            return
        if g != BYPASS:
            if s["gate_status"][g] == EMPTY:
                raise MmuError("Gate %d is empty" % g, "insert filament in gate %d and preload it" % g)
            await self._act("Loading", 0.6, filament_pos=HOMED_GATE, filament_direction=1)
            self.set(filament_pos=START_BOWDEN, espooler=self._espool(g, "assist"))
            jam = self.fault == "jam"
            for i in range(1, 21):
                if jam and i == 13:
                    self.fault = None
                    self.set(action="Idle", bowden_progress=-1, filament_pos=IN_BOWDEN, espooler=["off"] * self.n)
                    raise MmuError("Failed to load bowden: encoder saw 402.1mm of the 720.0mm move on gate %d" % g,
                                   "free the filament in the bowden tube, then reload the tool and RESUME")
                await self._act("Loading", 0.16, filament_pos=IN_BOWDEN, bowden_progress=i * 5,
                                filament_position=round(BOWDEN * i / 20, 1),
                                filament_position_live=round(BOWDEN * i / 20, 1))
            await self._act("Loading", 0.3, filament_pos=END_BOWDEN, bowden_progress=-1)
            await self._act("Loading", 0.5, filament_pos=HOMED_ENTRY)
        need = s["gate_temperature"][g] if g >= 0 else 200
        if self.p.obj["extruder"]["temperature"] < need - 5:
            self.set(action="Heating")
            self.p.obj["extruder"]["target"] = float(max(need, self.p.obj["extruder"]["target"]))
            await self.p.wait_hot("extruder")
        for pos, t in ((HOMED_EXTRUDER, .4), (EXTRUDER_ENTRY, .4), (HOMED_TS, .5), (IN_EXTRUDER, .6)):
            await self._act("Loading Ext", t, filament_pos=pos, filament_position=round(BOWDEN + pos * 6, 1))
        self.set(filament_pos=LOADED, filament_direction=0)
        await self._act("Purging", 1.2)
        gs = list(s["gate_status"])
        if g >= 0 and gs[g] == UNKNOWN:
            gs[g] = AVAILABLE
        self.set(action="Idle", espooler=["off"] * self.n, gate_status=gs)

    async def unload(self):
        s, g = self.s, self.s["gate"]
        if s["filament_pos"] == UNLOADED:
            return
        if s["filament_pos"] >= HOMED_EXTRUDER:
            if self.p.obj["extruder"]["temperature"] < 180:
                self.set(action="Heating")
                self.p.obj["extruder"]["target"] = float(s["gate_temperature"][g] if g >= 0 else 200)
                await self.p.wait_hot("extruder")
            await self._act("Forming Tip", 1.0, filament_direction=-1)
            for pos, t in ((IN_EXTRUDER, .4), (EXTRUDER_ENTRY, .4), (END_BOWDEN, .4)):
                await self._act("Exiting Ext", t, filament_pos=pos)
        if g != BYPASS:
            self.set(espooler=self._espool(g, "rewind"))
            for i in range(1, 13):
                await self._act("Unloading", 0.16, filament_pos=IN_BOWDEN, bowden_progress=round(i * 100 / 12),
                                filament_position=round(BOWDEN * (1 - i / 12), 1),
                                filament_position_live=round(BOWDEN * (1 - i / 12), 1))
            await self._act("Unloading", 0.3, filament_pos=HOMED_GATE, bowden_progress=-1)
        self.set(filament_pos=UNLOADED, action="Idle", filament_position=0.0, filament_position_live=0.0,
                 filament_direction=0, espooler=["off"] * self.n)

    def _espool(self, gate, op):
        return [op if i == gate else "off" for i in range(self.n)]

    async def select(self, gate, tool=None):
        if self.s["filament_pos"] != UNLOADED and gate != self.s["gate"]:
            raise MmuError("Can't select another gate: filament is loaded", "unload first")
        if gate != self.s["gate"]:
            await self._act("Selecting", 0.4)
        t = BYPASS if gate == BYPASS else self.tool_for(gate) if tool is None else tool
        self.set(gate=gate, tool=t, action="Idle")

    async def change(self, tool, gate=None):
        s = self.s
        if gate is None:
            gate = s["ttg_map"][tool]
        if s["tool"] == tool and s["gate"] == gate and s["filament_pos"] == LOADED:
            return
        gate = self._usable(gate)
        prev = s["tool"]
        self.set(next_tool=tool, last_tool=prev, last_toolchange="T%s > T%d" % (prev if prev >= 0 else "?", tool),
                 operation="toolchange")
        try:
            await self.unload()
            await self.select(gate, tool)
            await self.load()
            self.set(num_toolchanges=s["num_toolchanges"] + (s["print_state"] == "printing"))
        finally:
            self.set(next_tool=UNKNOWN, operation="")

    def _usable(self, gate):
        """Follow the endless spool group past empty gates, as the driver does"""
        s = self.s
        if s["gate_status"][gate] != EMPTY or not s["endless_spool_enabled"]:
            return gate
        group = s["endless_spool_groups"][gate]
        for i in range(1, self.n):
            g = (gate + i) % self.n
            if s["endless_spool_groups"][g] == group and s["gate_status"][g] != EMPTY:
                self.p.respond("// MMU: EndlessSpool: using gate %d instead of empty gate %d" % (g, gate))
                return g
        return gate

    async def runout(self):
        s, g = self.s, self.s["gate"]
        if g < 0:
            return
        gs, w = list(s["gate_status"]), list(s["gate_remaining_weight"])
        gs[g], w[g] = EMPTY, 0
        self.set(runout=True, operation="runout", gate_status=gs, gate_remaining_weight=w)
        self.p.respond("// MMU: Runout detected on gate %d" % g)
        try:
            new = self._usable(g)
            if new == g:
                raise MmuError("Runout detected on gate %d and no other gate in its EndlessSpool group has filament" % g,
                               "load a new spool in gate %d, then reload the tool and RESUME" % g)
            ttg = [new if x == g else x for x in s["ttg_map"]]
            await self.unload()
            self.set(ttg_map=ttg)
            await self.select(new, self.s["tool"])
            await self.load()
        finally:
            self.set(runout=False, operation="")

    def pause(self, err):
        """What the driver does on an error: lock, report, and open its dialog"""
        self.set(action="Idle", bowden_progress=-1)
        if not self.p.printing():
            self.p.respond("!! " + err.reason)
            return False
        self.p.pause_job()
        self.set(print_state="pause_locked", reason_for_pause=err.reason, pause_hint=err.hint,
                 hotend_off_time=round(self.p.now() + 600, 1), idle_timeout_time=round(self.p.now() + 36000, 1))
        self.p.respond("!! MMU issue detected. " + err.reason)
        for line in ("begin Happy Hare Pause Notice", "text " + err.reason, "text Fix: " + (err.hint or "press RESUME"),
                     "footer_button RESUME|RESUME|warning", "footer_button UNLOCK|MMU_UNLOCK|primary", "show"):
            self.p.respond("// action:prompt_" + line)
        return True

    def resumed(self):
        if self.s["is_paused"]:
            self.set(print_state="printing", reason_for_pause="", pause_hint="", hotend_off_time=None,
                     idle_timeout_time=None)
            self.p.respond("// action:prompt_end")

    def _stop_drying(self, unit):
        d, st = list(self.s["drying"]), list(self.s["drying_state"])
        d[unit] = None
        st[unit * 4:unit * 4 + 4] = [""] * 4
        self.p.obj["heater_generic unit%d_dryer" % unit]["target"] = 0.0
        self.set(drying=d, drying_state=st)

    # -- commands ---------------------------------------------------------------
    async def command(self, name, a):
        """Run one MMU_ command. Returns False if this isn't one."""
        fn = getattr(self, "cmd_" + name, None)
        if fn is None:
            return False
        if not self.s["enabled"] and name != "MMU":
            raise MmuError("MMU is disabled. Use MMU ENABLE=1 first")
        await fn(a)
        self.sync()
        return True

    def _gate(self, a, key="GATE"):
        if key not in a:
            return None
        g = int(a[key])
        if not 0 <= g < self.n:
            raise MmuError("%s %d doesn't exist" % (key.title(), g))
        return g

    async def cmd_MMU(self, a):
        self.set(enabled=bool(int(a.get("ENABLE", 1))))

    async def cmd_MMU_CHANGE_TOOL(self, a):
        if "TOOL" in a:
            await self.change(self._gate(a, "TOOL"))
        else:
            g = self._gate(a)
            t = self.tool_for(g)
            if t < 0:
                raise MmuError("No tool is mapped to gate %d" % g)
            await self.change(t, g)

    async def cmd_MMU_LOAD(self, a):
        await self.load()

    async def cmd_MMU_UNLOAD(self, a):
        await self.unload()

    async def cmd_MMU_EJECT(self, a):
        g = self._gate(a)
        g = self.s["gate"] if g is None else g
        if g == self.s["gate"]:
            await self.unload()
        await self._act("Unloading", 1.0)
        if g >= 0:
            st = list(self.s["gate_status"])
            st[g] = EMPTY
            self.set(gate_status=st)
        self.set(action="Idle")

    async def cmd_MMU_PRELOAD(self, a):
        g = self._gate(a)
        g = self.s["gate"] if g is None else g
        await self._act("Preload", 2.0)
        st = list(self.s["gate_status"])
        st[g] = AVAILABLE
        self.set(gate_status=st, action="Idle")

    async def cmd_MMU_SELECT(self, a):
        if int(a.get("BYPASS", 0)):
            await self.select(BYPASS)
        elif "TOOL" in a:
            t = self._gate(a, "TOOL")
            await self.select(self.s["ttg_map"][t], t)
        elif "GATE" in a:
            await self.select(self._gate(a))
        else:
            raise MmuError("Must specify TOOL, GATE or BYPASS")

    async def cmd_MMU_SELECT_BYPASS(self, a):
        await self.select(BYPASS)

    async def cmd_MMU_CHECK_GATE(self, a):
        gates = range(self.n) if int(a.get("ALL", 0)) else [self._gate(a) if "GATE" in a else self.s["gate"]]
        if self.s["filament_pos"] != UNLOADED:
            await self.unload()
        for g in gates:
            await self._act("Checking", 0.6, gate=g, tool=self.tool_for(g))
            st = list(self.s["gate_status"])
            if st[g] == UNKNOWN:
                st[g] = AVAILABLE
            self.set(gate_status=st)
        self.set(action="Idle")

    async def cmd_MMU_HOME(self, a):
        await self._act("Homing", 1.2, is_homed=False)
        self.set(is_homed=True, action="Idle", gate=self.s["ttg_map"][0], tool=0)

    async def cmd_MMU_GATE_MAP(self, a):
        g = self._gate(a)
        s = self.s
        gates = [g] if g is not None else [int(x) for x in a.get("GATES", "").split(",") if x]
        fields = {"NAME": ("gate_filament_name", str), "MATERIAL": ("gate_material", str), "COLOR": ("gate_color", str),
                  "VENDOR": ("gate_vendor", str), "TEMP": ("gate_temperature", int), "SPOOLID": ("gate_spool_id", int),
                  "SPEED": ("gate_speed_override", int), "AVAILABLE": ("gate_status", int)}
        for g in gates:
            for key, (name, kind) in fields.items():
                if key in a:
                    s[name] = [kind(a[key]) if i == g else v for i, v in enumerate(s[name])]
            if int(a.get("SPOOLID", -1)) > 0:
                spool = self.p.spoolman.get(int(a["SPOOLID"]))
                if spool:
                    f = spool["filament"]
                    for name, v in (("gate_color", f["color_hex"]), ("gate_material", f["material"]),
                                    ("gate_filament_name", f["name"]), ("gate_vendor", f["vendor"]["name"]),
                                    ("gate_temperature", f["settings_extruder_temp"]),
                                    ("gate_remaining_weight", spool["remaining_weight"]),
                                    ("gate_initial_weight", 1000)):
                        s[name] = [v if i == g else x for i, x in enumerate(s[name])]
        s["gate_color_rgb"] = [rgb(c) for c in s["gate_color"]]

    async def cmd_MMU_TTG_MAP(self, a):
        s = self.s
        if int(a.get("RESET", 0)):
            s["ttg_map"] = list(self.defaults["ttg_map"])
        elif "MAP" in a:
            m = [int(x) for x in a["MAP"].split(",")]
            if len(m) != self.n or not all(0 <= x < self.n for x in m):
                raise MmuError("The number of map values (%d) is not the same as number of gates (%d)" % (len(m), self.n))
            s["ttg_map"] = m
        elif "TOOL" in a:
            t, g = self._gate(a, "TOOL"), self._gate(a)
            s["ttg_map"] = [g if i == t else x for i, x in enumerate(s["ttg_map"])]

    async def cmd_MMU_ENDLESS_SPOOL(self, a):
        s = self.s
        if "ENABLE" in a:
            s["endless_spool_enabled"] = s["endless_spool"] = int(a["ENABLE"])
        if int(a.get("RESET", 0)):
            s["endless_spool_groups"] = list(self.defaults["endless_spool_groups"])
        elif "GROUPS" in a:
            g = [int(x) for x in a["GROUPS"].split(",")]
            if len(g) != self.n:
                raise MmuError("The number of group values (%d) is not the same as number of gates (%d)" % (len(g), self.n))
            s["endless_spool_groups"] = g

    async def cmd_MMU_RECOVER(self, a):
        await self._act("Checking", 0.8)
        kw = {"action": "Idle"}
        if int(a.get("BYPASS", 0)):
            kw.update(tool=BYPASS, gate=BYPASS)
        if "TOOL" in a:
            kw["tool"] = int(a["TOOL"])
            kw["gate"] = self.s["ttg_map"][kw["tool"]] if kw["tool"] >= 0 else kw["tool"]
        if "GATE" in a:
            kw["gate"] = int(a["GATE"])
        if "LOADED" in a:
            kw["filament_pos"] = LOADED if int(a["LOADED"]) else UNLOADED
        elif not a and self.s["filament_pos"] not in (UNLOADED, LOADED):
            kw["filament_pos"] = IN_BOWDEN
        self.set(**kw)

    async def cmd_MMU_RESET(self, a):
        if not int(a.get("CONFIRM", 0)):
            self.p.respond("// You must re-run and add 'CONFIRM=1' to reset all state back to default")
            return
        await self.cmd_MMU_TTG_MAP({"RESET": 1})
        await self.cmd_MMU_ENDLESS_SPOOL({"RESET": 1})
        self.set(gate_status=[UNKNOWN] * self.n, gate=0, tool=0, filament_pos=UNLOADED)

    async def cmd_MMU_UNLOCK(self, a):
        if self.s["print_state"] == "pause_locked":
            g = self.s["gate"]
            self.p.obj["extruder"]["target"] = float(self.s["gate_temperature"][g] if g >= 0 else 210)
            self.set(print_state="paused", hotend_off_time=None)
            self.p.respond("// action:prompt_end")

    async def cmd_MMU_PAUSE(self, a):
        self.pause(MmuError(a.get("MSG", "MMU_PAUSE macro was directly called"), "press RESUME when ready"))

    async def cmd_MMU_HEATER(self, a):
        unit = int(a.get("UNIT", self.s["unit"]))
        if unit >= self.dryers:
            raise MmuError("No MMU heater configured on unit%d" % unit)
        if float(a.get("TEMP", 0)) > 65:
            raise MmuError("Error on 'MMU_HEATER': TEMP must have maximum of 65.0")
        if int(a.get("STOP", 0)) or a.get("DRY") == "0":
            self._stop_drying(unit)
        elif "TEMP" in a and not int(a.get("DRY", 0)):
            self.p.obj["heater_generic unit%d_dryer" % unit]["target"] = float(a["TEMP"])
        elif int(a.get("DRY", 0)):
            mats = [DRYING[m] for m in self.s["gate_material"][unit * 4:unit * 4 + 4] if m in DRYING] or [[45, 300]]
            temp = float(a.get("TEMP", min(m[0] for m in mats)))
            mins = int(a.get("TIMER", max(m[1] for m in mats)))
            d, st = list(self.s["drying"]), list(self.s["drying_state"])
            now = round(self.p.now(), 1)
            d[unit] = {"temp": temp, "time": mins, "humidity_target": float(a.get("HUMIDITY", 10)),
                       "start_time": now, "end_time": now + mins * 60, "rotate": bool(int(a.get("ROTATE", 0)))}
            st[unit * 4:unit * 4 + 4] = ["active"] * 4
            self.p.obj["heater_generic unit%d_dryer" % unit]["target"] = temp
            self.set(drying=d, drying_state=st)

    async def cmd_MMU_SYNC_GEAR_MOTOR(self, a):
        self.s["sync_mode"] = 3 if int(a.get("SYNC", 1)) else 0

    async def cmd_MMU_FLOWGUARD(self, a):
        if "ENABLE" in a:
            self.s["flowguard"]["enabled"] = bool(int(a["ENABLE"]))

    async def cmd_MMU_SYNC_FEEDBACK(self, a):
        if "ENABLE" in a:
            self.s["sync_feedback_enabled"] = bool(int(a["ENABLE"]))

    async def cmd_MMU_SPOOLMAN(self, a):
        self.p.respond("// MMU: Gate map refreshed from Spoolman")

    async def _note(self, text):
        for line in text.split("\n"):
            self.p.respond("// " + line)

    async def cmd_MMU_STATUS(self, a):
        s = self.s
        await self._note("MMU: Happy Hare v4.3.0 (simulated)\nT%d on gate %d, filament %s\nTool map: %s" % (
            s["tool"], s["gate"], s["filament"].lower(), ", ".join("T%d>%d" % x for x in enumerate(s["ttg_map"]))))

    async def cmd_MMU_STATS(self, a):
        await self._note("MMU Statistics:\n%d swaps completed\nAverage load 9.8s, unload 6.1s" % self.s["num_toolchanges"])

    async def cmd_MMU_SENSORS(self, a):
        await self._note("\n".join("%s: %s" % (k, "detected" if v else "empty") for k, v in self.s["sensors"].items()))

    async def _quiet(self, a):
        await self.p.sleep(0.2)

    cmd_MMU_MOTORS_OFF = cmd_MMU_LED = cmd_MMU_ESPOOLER = cmd_MMU_GRIP = cmd_MMU_RELEASE = _quiet
    cmd_MMU_TEST_GRIP = cmd_MMU_FAN = _quiet


def clock():
    return time.monotonic()
