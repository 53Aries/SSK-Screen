"""A Moonraker look-alike with a Klipper printer and an 8-gate Happy Hare MMU behind it.

    python -m sim [--port 7125] [--speed 1] [--no-mmu] [--extruders 4]     (run from the tools folder)

While it runs, type: print, jam, runout, upload, shutdown, quit
"""

import argparse
import asyncio
import json
import random
import re
import shlex
import sys
import threading
import time

from aiohttp import WSMsgType, web

from .mmu import SPOOLS, Mmu, MmuError

DAY = 86400
# path: (days old, minutes, metres, grams, material per tool)
FILES = {
    "two_colour_vase_PLA_1h12m.gcode": (0, 72, 34.2, 102, "PLA;PLA"),
    "Benchy.gcode": (0.1, 41, 4.1, 12, "PLA"),
    "Schl\u00fcsselanh\u00e4nger gro\u00df.gcode": (2, 25, 2.2, 7, "PETG"),
    "a_really_long_name_that_a_slicer_made_from_the_plate_0.2mm_PLA_MK4_with_supports_and_brim_v17.gcode": (3, 640, 210, 626, '["PLA","PETG","PLA","PVA"]'),
    "bracket \"left\" 40%.gcode": (9, 95, 12, 36, "ABS"),
    "no_details.gcode": (400, 0, 0, 0, ""),
    "readme.txt": (1, 0, 0, 0, ""),
    "Drawer/divider.gcode": (5, 130, 18, 54, "PLA"),
    "Drawer/Small parts/clip.gcode": (6, 9, 0.8, 2, "PLA"),
    "Empty/": None,
    ".thumbs/x.gcode": (1, 1, 1, 1, "PLA"),
    **{"Many/part_%03d.gcode" % i: (10 + i, 10 + i, 3, 9, "PLA") for i in range(200)},
}

RATES = {"extruder": (9.0, 0.5), "heater_bed": (3.0, 0.15)}  # degrees/s up, down


class GcodeError(Exception):
    pass


class Printer:
    def __init__(self, speed=1.0, mmu=True, chamber="heater_generic chamber", dryers=1, extruders=1):
        self.speed, self.rnd, self.t0 = speed, random.Random(1), time.monotonic()
        self.clients, self.lock, self.log = {}, asyncio.Lock(), []
        self.spoolman = {}
        self.state = {}
        heater = {"temperature": 23.0, "target": 0.0, "power": 0.0}
        self.obj = {
            "webhooks": {"state": "ready", "state_message": "Printer is ready"},
            **{"extruder%s" % (i or ""): dict(heater) for i in range(extruders)}, "heater_bed": dict(heater),
            "toolhead": {"homed_axes": "", "extruder": "extruder", "position": [0.0] * 4, "max_velocity": 300.0},
            "gcode_move": {"gcode_position": [0.0] * 4, "absolute_coordinates": True, "speed_factor": 1.0},
            "virtual_sdcard": {"progress": 0.0, "is_active": False},
            "print_stats": {"state": "standby", "filename": "", "print_duration": 0.0, "message": ""},
            "configfile": {"settings": {}}, "gcode": {},
        }
        if chamber:
            self.obj[chamber] = dict(heater) if chamber.startswith("heater") else {"temperature": 31.0}
        if mmu:
            self.obj.update({"heater_generic unit%d_dryer" % i: dict(heater) for i in range(dryers)})
        self.mmu = Mmu(self, dryers) if mmu else None
        self.job, self.extruders = None, extruders
        self.files = dict(FILES)

    # -- what the MMU needs -----------------------------------------------------
    def now(self):
        return time.monotonic() - self.t0 + 100

    async def sleep(self, seconds):
        await asyncio.sleep(seconds / self.speed)
        if self.obj["webhooks"]["state"] != "ready":
            raise GcodeError("Printer is shut down")

    async def wait_hot(self, name):
        while self.obj[name]["temperature"] < self.obj[name]["target"] - 2:
            await self.sleep(0.2)

    def respond(self, line):
        self.log.append(line)
        self.notify("notify_gcode_response", [line])

    def printing(self):
        return self.obj["print_stats"]["state"] in ("printing", "paused")

    def pause_job(self):
        self.obj["print_stats"]["state"] = "paused"

    # -- simulation -------------------------------------------------------------
    def status(self):
        s = dict(self.obj)
        if self.mmu:
            s["mmu"], s["mmu_machine"] = self.mmu.snapshot(), self.mmu.machine
        return s

    async def run(self):
        last, sent = time.monotonic(), 0
        while True:
            await asyncio.sleep(0.05)
            now = time.monotonic()
            dt, last = (now - last) * self.speed, now
            if self.obj["webhooks"]["state"] == "ready":
                for name, h in self.obj.items():
                    if "temperature" not in h:
                        continue
                    up, down = RATES.get(name.rstrip("0123456789"), (1.0, 0.1))
                    t, goal = h["temperature"], h.get("target", 31.0) or 23.0
                    t = min(goal, t + up * dt) if t < goal else max(goal, t - down * dt * (4 if self.speed > 1 else 1))
                    h["temperature"] = round(t + self.rnd.uniform(-0.06, 0.06), 2)
                if self.mmu:
                    self.mmu.tick(self.now(), dt, self.rnd)
            if now - sent >= 0.25:
                sent = now
                self.push()

    def push(self):
        full = self.status()
        for ws, (want, before) in list(self.clients.items()):
            diff = {}
            for name, fields in want.items():
                cur = full.get(name)
                if cur is None:
                    continue
                for k, v in cur.items():
                    if (fields is None or k in fields) and before.get((name, k), before) != (enc := json.dumps(v)):
                        before[(name, k)] = enc
                        diff.setdefault(name, {})[k] = v
            if diff:
                self.send(ws, {"jsonrpc": "2.0", "method": "notify_status_update", "params": [diff, self.now()]})

    @staticmethod
    def send(ws, data):
        if not ws.closed:
            asyncio.ensure_future(Printer._send(ws, json.dumps(data)))

    @staticmethod
    async def _send(ws, text):
        try:
            await ws.send_str(text)
        except ConnectionResetError:
            pass  # the screen just left

    def notify(self, method, params=()):
        for ws in list(self.clients):
            self.send(ws, {"jsonrpc": "2.0", "method": method, "params": list(params)})

    def folder(self, path):
        root, _, sub = path.partition("/")
        pre = sub + "/" if sub else ""
        inside = {k[len(pre):]: v for k, v in self.files.items() if k.startswith(pre)}
        if root != "gcodes" or (sub and not inside):
            raise GcodeError("Directory does not exist (%s)" % path)
        now = time.time()
        return {"dirs": [{"dirname": d, "modified": now, "size": 4096, "permissions": "rw"}
                         for d in sorted({k.split("/")[0] for k in inside if "/" in k})],
                "files": [{"filename": k, "modified": now - v[0] * DAY, "size": 123456, "permissions": "rw"}
                          for k, v in inside.items() if k and "/" not in k],
                "disk_usage": {"total": 1, "used": 1, "free": 0}, "root_info": {"name": "gcodes", "permissions": "rw"}}

    def metadata(self, name):
        if not self.files.get(name) or not self.files[name][1]:
            raise GcodeError("Metadata not available for <%s>" % name)
        _, minutes, metres, grams, kinds = self.files[name]
        return {"filename": name, "estimated_time": minutes * 60, "filament_total": metres * 1000.0,
                "filament_weight_total": grams, "filament_type": kinds, "slicer": "OrcaSlicer"}

    async def print_job(self, name="two_colour_vase_PLA_1h12m.gcode"):
        ps, sd = self.obj["print_stats"], self.obj["virtual_sdcard"]
        ps.update(state="printing", filename=name, print_duration=0.0)
        sd.update(progress=0.0, is_active=True)
        self.obj["toolhead"]["homed_axes"] = "xyz"
        self.obj["extruder"]["target"], self.obj["heater_bed"]["target"] = 215.0, 60.0
        if self.mmu:
            self.mmu.set(print_state="printing")
        try:
            await self.wait_hot("extruder")
            tool = 0
            for i in range(1, 401):
                while ps["state"] == "paused":
                    await asyncio.sleep(0.1)
                if self.mmu and i % 40 == 1:
                    try:
                        await self.mmu.change(tool)
                    except MmuError as e:
                        self.mmu.pause(e)
                    tool = 1 - tool
                elif not self.mmu and self.extruders > 1 and i % 40 == 0:
                    await self.pick(i // 40 % self.extruders)
                await self.sleep(1)
                ps["print_duration"] = round(ps["print_duration"] + 11, 1)
                sd["progress"] = i / 400
            ps["state"] = "complete"
        except (GcodeError, asyncio.CancelledError):
            ps["state"] = "cancelled"
        sd["is_active"] = False
        self.job = None
        if self.mmu:
            self.mmu.set(print_state="ready", reason_for_pause="", pause_hint="", action="Idle", bowden_progress=-1,
                         next_tool=-1, hotend_off_time=None)

    def fault(self, name):
        if name == "print" and not self.job:
            self.job = asyncio.ensure_future(self.print_job())
        elif name == "upload":
            self.files["just_uploaded.gcode"] = (-0.0001, 15, 1.5, 5, "PLA")
            self.notify("notify_filelist_changed", [{"action": "create_file", "item": {"root": "gcodes", "path": "just_uploaded.gcode"}}])
        elif name == "jam" and self.mmu:
            self.mmu.fault = "jam"
        elif name == "runout" and self.mmu:
            async def go():
                try:
                    await self.mmu.runout()
                except MmuError as e:
                    self.mmu.pause(e)
            asyncio.ensure_future(go())
        elif name == "shutdown":
            self.shutdown("MCU 'mcu' shutdown: Timer too close\nThis often indicates the host computer is overloaded.")
        else:
            return False
        return True

    def shutdown(self, why):
        self.obj["webhooks"].update(state="shutdown", state_message=why)
        self.obj["toolhead"]["homed_axes"] = ""
        if self.job:
            self.job.cancel()
        self.notify("notify_klippy_shutdown")

    async def restart(self):
        self.notify("notify_klippy_disconnected")
        self.obj["webhooks"].update(state="startup", state_message="Printer is not ready")
        self.clients = {ws: ({}, {}) for ws in self.clients}
        await asyncio.sleep(2)
        for h in self.obj.values():
            if "target" in h:
                h["target"] = 0.0
        self.obj["print_stats"]["state"] = "standby"
        self.obj["webhooks"].update(state="ready", state_message="Printer is ready")
        self.notify("notify_klippy_ready")

    # -- gcode ------------------------------------------------------------------
    async def script(self, text):
        async with self.lock:
            for line in filter(None, (x.split(";")[0].strip() for x in text.split("\n"))):
                if self.obj["webhooks"]["state"] != "ready":
                    raise GcodeError("Printer is not ready")
                try:
                    await self.line(line)
                except (GcodeError, MmuError) as e:
                    if isinstance(e, MmuError) and self.mmu.pause(e):
                        continue  # a paused MMU is not a failed command
                    if not isinstance(e, MmuError):
                        self.respond("!! " + str(e))
                    raise GcodeError(str(e))

    async def line(self, line):
        name, _, rest = line.partition(" ")
        name = name.upper()
        m = re.fullmatch(r"T(\d+)", name)
        if m and not self.mmu and int(m[1]) < self.extruders:
            return await self.pick(int(m[1]))
        if m and self.mmu:
            name, rest = "MMU_CHANGE_TOOL", "TOOL=" + m[1]
        if re.fullmatch(r"[GM]\d+", name):
            a = {w[0].upper(): w[1:] for w in rest.split()}
        else:
            a = {k.upper(): v for k, _, v in (w.partition("=") for w in shlex.split(rest))}
        if self.mmu and name.startswith("MMU"):
            if await self.mmu.command(name, a):
                return
        fn = getattr(self, "g_" + name, None)
        if not fn:  # like Klipper: a note, not an error
            self.respond('// Unknown command:"%s"' % name)
            return
        await fn(a)

    async def pick(self, i):
        await self.sleep(2)
        self.obj["toolhead"]["extruder"] = "extruder%s" % (i or "")

    async def g_PICK_TOOL(self, a):
        await self.pick(int(a["TOOL"]))

    def _target(self, heater, t, top):
        if t > top:
            raise GcodeError("Requested temperature (%.1f) out of range (0.0:%.1f)" % (t, top))
        self.obj[heater]["target"] = t

    async def g_SET_HEATER_TEMPERATURE(self, a):
        name = a.get("HEATER", "")
        h = name if name == "heater_bed" or (name.startswith("extruder") and name in self.obj) else next(
            (o for o in self.obj if o.startswith("heater_generic ") and o.split()[-1] == name), None)
        if not h:
            raise GcodeError("The value '%s' is not valid for HEATER" % name)
        self._target(h, float(a.get("TARGET", 0)), 300.0 if h.startswith("extruder") else {"heater_bed": 120.0}.get(h, 70.0))

    async def g_CLEAN_NOZZLE(self, a):
        await self.sleep(6)

    async def g_LED_ON(self, a):
        self.respond("// light on " + json.dumps(a))

    async def g_BROKEN(self, a):
        raise GcodeError("Must home axis first")

    async def g_G28(self, a):
        axes = [x for x in "xyz" if x.upper() in a] or list("xyz")
        await self.sleep(0.8 * len(axes))
        th = self.obj["toolhead"]
        th["homed_axes"] = "".join(x for x in "xyz" if x in axes or x in th["homed_axes"])
        p = list(self.obj["gcode_move"]["gcode_position"])
        for x in axes:
            p["xyz".index(x)] = {"x": 125.0, "y": 125.0, "z": 10.0}[x]
        self.obj["gcode_move"]["gcode_position"] = p

    async def g_G91(self, a):
        self.state["rel"] = True

    async def g_G90(self, a):
        self.state["rel"] = False

    async def g_M83(self, a):
        pass

    async def g_SAVE_GCODE_STATE(self, a):
        self.state["saved"] = self.state.get("rel", False)

    async def g_RESTORE_GCODE_STATE(self, a):
        self.state["rel"] = self.state.pop("saved", False)

    async def g_G1(self, a):
        if "E" in a:
            if self.obj[self.obj["toolhead"]["extruder"]]["temperature"] < 170:
                raise GcodeError("Extrude below minimum temp\nSee the 'min_extrude_temp' config option for details")
            await self.sleep(abs(float(a["E"])) / (float(a.get("F", 300)) / 60))
            return
        p = list(self.obj["gcode_move"]["gcode_position"])
        for i, x in enumerate("XYZ"):
            if x in a:
                if x.lower() not in self.obj["toolhead"]["homed_axes"]:
                    raise GcodeError("Must home axis first")
                p[i] = round((p[i] if self.state.get("rel") else 0) + float(a[x]), 3)
                if not 0 <= p[i] <= 250:
                    raise GcodeError("Move out of range: %.3f %.3f %.3f [0.000]" % tuple(p[:3]))
        self.obj["gcode_move"]["gcode_position"] = p

    async def g_M84(self, a):
        self.obj["toolhead"]["homed_axes"] = ""

    async def g_RESUME(self, a):
        if self.obj["print_stats"]["state"] == "paused":
            if self.mmu:
                self.mmu.resumed()
            self.obj["print_stats"]["state"] = "printing"

    async def g_PAUSE(self, a):
        if self.obj["print_stats"]["state"] == "printing":
            self.pause_job()

    async def g_CANCEL_PRINT(self, a):
        if self.job:
            self.job.cancel()

    # -- Moonraker ----------------------------------------------------------------
    async def call(self, ws, method, p):
        st = self.obj["webhooks"]
        if method == "server.connection.identify":
            return {"connection_id": id(ws) & 0xFFFFFF}
        if method == "server.info":
            return {"klippy_connected": True, "klippy_state": st["state"], "components": [], "warnings": []}
        if method == "printer.info":
            return {"state": st["state"], "state_message": st["state_message"], "hostname": "sim"}
        if method == "printer.objects.list":
            return {"objects": list(self.status())}
        if method in ("printer.objects.subscribe", "printer.objects.query"):
            full, want = self.status(), p.get("objects", {})
            out = {n: {k: v for k, v in full[n].items() if f is None or k in f} for n, f in want.items() if n in full}
            if method.endswith("subscribe"):
                self.clients[ws] = (want, {(n, k): json.dumps(v) for n, o in out.items() for k, v in o.items()})
            return {"eventtime": self.now(), "status": out}
        if method == "printer.gcode.script":
            await self.script(p.get("script", ""))
            return "ok"
        if method in ("printer.print.pause", "printer.print.resume", "printer.print.cancel"):
            await self.script({"pause": "PAUSE", "resume": "RESUME", "cancel": "CANCEL_PRINT"}[method.split(".")[-1]])
            return "ok"
        if method == "server.files.get_directory":
            return self.folder(p.get("path", "gcodes"))
        if method == "server.files.metadata":
            return self.metadata(p["filename"])
        if method == "printer.print.start":
            if self.printing():
                raise GcodeError("SD busy")
            if not self.files.get(p["filename"]):
                raise GcodeError("Unable to open file")
            self.job = asyncio.ensure_future(self.print_job(p["filename"]))
            return "ok"
        if method == "printer.emergency_stop":
            self.shutdown("Shutdown due to webhooks request")
            return "ok"
        if method in ("printer.firmware_restart", "printer.restart"):
            asyncio.ensure_future(self.restart())
            return "ok"
        if method == "sim.fault":
            return "ok" if self.fault(p.get("name")) else "unknown"
        if method == "sim.log":
            return self.log
        raise LookupError("Method not found")

    async def websocket(self, request):
        ws = web.WebSocketResponse(heartbeat=30)
        await ws.prepare(request)
        self.clients[ws] = ({}, {})

        async def answer(req):
            r = {"jsonrpc": "2.0", "id": req.get("id")}
            try:
                r["result"] = await self.call(ws, req.get("method"), req.get("params") or {})
            except LookupError as e:
                r["error"] = {"code": -32601, "message": str(e)}
            except Exception as e:
                r["error"] = {"code": 400, "message": str(e)}
            self.send(ws, r)

        try:
            async for msg in ws:
                if msg.type == WSMsgType.TEXT:
                    asyncio.ensure_future(answer(json.loads(msg.data)))
        except ConnectionResetError:
            pass  # the screen just left
        finally:
            self.clients.pop(ws, None)
        return ws


async def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=7125)
    ap.add_argument("--speed", type=float, default=1.0, help="how much faster than real time")
    ap.add_argument("--no-mmu", action="store_true")
    ap.add_argument("--chamber", default="heater_generic chamber", help="the chamber's heater or sensor, or empty")
    ap.add_argument("--dryers", type=int, default=1, help="how many of the two MMU units have a heater")
    ap.add_argument("--extruders", type=int, default=1, help="more than one makes it an IDEX or a tool changer")
    ap.add_argument("--print", action="store_true", help="start with a print running")
    args = ap.parse_args()
    p = Printer(args.speed, not args.no_mmu, args.chamber, args.dryers, args.extruders)
    app = web.Application()
    app.router.add_get("/websocket", p.websocket)
    runner = web.AppRunner(app)
    await runner.setup()
    # Only this computer can reach it
    await web.TCPSite(runner, "127.0.0.1", args.port).start()
    print("Pretend printer on 127.0.0.1:%d. Type print, jam, runout, upload, shutdown or quit." % args.port, flush=True)
    stop, loop = asyncio.Event(), asyncio.get_running_loop()

    def keyboard():
        for line in sys.stdin:
            word = line.strip()
            if word == "quit":
                loop.call_soon_threadsafe(stop.set)
                return
            if word:
                loop.call_soon_threadsafe(lambda w=word: p.fault(w) or print("Unknown:", w, flush=True))

    threading.Thread(target=keyboard, daemon=True).start()
    if args.print:
        p.fault("print")
    task = asyncio.ensure_future(p.run())
    await stop.wait()
    task.cancel()
    # Hang up first: cleanup() would otherwise wait a minute for the screens to leave
    for ws in list(p.clients):
        await ws.close()
    await runner.cleanup()


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
