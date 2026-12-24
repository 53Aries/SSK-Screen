"""Boot a real kernel with /dev/fb0 and a multitouch panel, and run SSK Screen on it.

The rest of the tests use --headless; this one covers plat_linux.c: the framebuffer, touch and
blanking code that otherwise only runs on a printer. Dev only. VM folder: see docs/DEVELOPING.md.
    python vm_fb.py VMDIR SSK_BINARY OUTDIR [rotate]
"""
import json
import os
import re
import socket
import subprocess
import sys
import time

vm, program, out = map(os.path.abspath, sys.argv[1:4])
rotate = sys.argv[4] if len(sys.argv) > 4 else "0"
port = 7600 + int(rotate) // 90
tag = os.path.join(out, "vm%s" % rotate)
os.makedirs(out, exist_ok=True)

INIT = """#!/bin/busybox sh
/bin/busybox --install -s /usr/bin 2>/dev/null; export PATH=/usr/bin:/usr/sbin:/bin:/sbin
mount -t proc p /proc; mount -t sysfs s /sys; mount -t devtmpfs d /dev
for m in virtio_pci virtio_gpu virtio_input evdev virtio_net; do modprobe $m || echo "no module $m"; done
sleep 1
ip link set eth0 up; ip addr add 10.0.2.15/24 dev eth0
ls /dev/fb0 /dev/input/event*; cat /sys/class/graphics/fb0/virtual_size /sys/class/graphics/fb0/bits_per_pixel
printf 'rotate: %s\\nblank_after: 7\\n' > /ssk-screen.conf
# On tty1, as ssk-screen.service does
setsid -c /ssk-screen -c /ssk-screen.conf -m 10.0.2.2:%d </dev/tty1
echo "ssk-screen exited $?"; poweroff -f
""" % (rotate, port)


def cpio(files):
    """newc archive from {path: bytes or None for a folder}"""
    blob = b""
    for i, (name, data) in enumerate(list(files.items()) + [("TRAILER!!!", b"")]):
        mode = 0o040755 if data is None else 0o100755
        body, n = data or b"", name.encode() + b"\0"
        f = [i + 1, mode, 0, 0, 1, 0, len(body), 0, 0, 0, 0, len(n), 0]
        blob += b"070701" + b"".join(b"%08X" % x for x in f) + n
        blob += b"\0" * (-len(blob) % 4) + body
        blob += b"\0" * (-len(blob) % 4)
    return blob


mods = os.path.join(vm, "mods")
base = next(os.path.join(r, "") for r, _, f in os.walk(mods) if "modules.dep" in f)
kver = os.path.basename(base.rstrip("/"))
dep = {}
for line in open(base + "modules.dep"):
    k, _, v = line.partition(":")
    dep[k] = v.split()
want = set()
for m in ("virtio_pci", "virtio_gpu", "virtio_input", "evdev", "virtio_net"):
    for k in dep:
        if re.search(r"/%s\.ko(\.\w+)?$" % m.replace("_", "[-_]"), k):
            want |= {k, *dep[k]}
files = {"init": INIT.encode(), "ssk-screen": open(program, "rb").read()}
folders = set()
for k in sorted(want) + ["modules.dep", "modules.alias", "modules.builtin", "modules.symbols"]:
    path = "usr/lib/modules/%s/%s" % (kver, k)  # /lib is a link to usr/lib
    parts = path.split("/")[:-1]
    folders |= {"/".join(parts[:i]) for i in range(1, len(parts) + 1)}
    files[path] = open(base + k, "rb").read()
initrd = tag + ".initrd"
with open(initrd, "wb") as f:
    f.write(open(os.path.join(vm, "initramfs-lts"), "rb").read())
    f.write(b"\0" * (-f.tell() % 512))
    f.write(cpio({**{d: None for d in sorted(folders)}, **files}))

sim = subprocess.Popen([sys.executable, "-m", "sim", "--port", str(port), "--speed", "6"], stdin=subprocess.PIPE,
                       stdout=subprocess.DEVNULL, cwd=os.path.join(os.path.dirname(__file__), "..", "tools"))
root = os.path.join(vm, "root")
qmp_path = "/tmp/ssk-screen-qmp-%d" % port
if os.path.exists(qmp_path):
    os.unlink(qmp_path)
console = open(tag + ".console", "wb")
fast = os.access("/dev/kvm", os.W_OK)
qemu = subprocess.Popen(
    [root + "/usr/bin/qemu-system-x86_64", "-L", root + "/usr/share/qemu", "-L", root + "/usr/share/seabios",
     "-m", "512", "-nodefaults", "-no-reboot", "-display", "none", "-serial", "stdio", "-vga", "none",
     *(["-enable-kvm", "-cpu", "host"] if fast else ["-cpu", "max"]),
     "-kernel", os.path.join(vm, "vmlinuz-lts"), "-initrd", initrd, "-append", "console=ttyS0 quiet rdinit=/init",
     "-device", "virtio-gpu-pci,xres=800,yres=480,id=gpu", "-device", "virtio-multitouch-pci",
     "-netdev", "user,id=n", "-device", "virtio-net-pci,netdev=n,romfile=", "-qmp", "unix:%s,server,nowait" % qmp_path],
    env={**os.environ, "LD_LIBRARY_PATH": root + "/usr/lib/x86_64-linux-gnu",
         "QEMU_MODULE_DIR": root + "/usr/lib/x86_64-linux-gnu/qemu"}, stdout=console, stderr=console,
    stdin=subprocess.DEVNULL)


def finish(code, why=""):
    qemu.kill()
    sim.kill()
    os.unlink(initrd)
    print(("ok    " if not code else "FAIL  ") + "framebuffer VM, rotate %s %s" % (rotate, why))
    if code:
        print(open(tag + ".console", errors="replace").read()[-1500:])
    sys.exit(code)


s = socket.socket(socket.AF_UNIX)
for _ in range(50):
    try:
        s.connect(qmp_path)
        break
    except OSError:
        time.sleep(0.1)
        if qemu.poll() is not None:
            finish(1, "qemu did not start")
io = s.makefile("rw")
io.readline()


def qmp(cmd, **a):
    io.write(json.dumps({"execute": cmd, "arguments": a}) + "\n")
    io.flush()
    while True:
        r = json.loads(io.readline())
        if "return" in r:
            return r["return"]
        if "error" in r:
            finish(1, str(r["error"]))


qmp("qmp_capabilities")


def tap(x, y):
    """x, y on the panel, 800x480"""
    def pos():
        return [{"type": "mtt", "data": {"type": "data", "slot": 0, "tracking-id": 1, "axis": a, "value": v}}
                for a, v in (("x", x * 32767 // 799), ("y", y * 32767 // 479))]
    qmp("input-send-event", events=[{"type": "mtt", "data": {"type": "begin", "slot": 0, "tracking-id": 1, "axis": "x", "value": 0}}, *pos()])
    time.sleep(0.12)
    qmp("input-send-event", events=[{"type": "mtt", "data": {"type": "end", "slot": 0, "tracking-id": -1, "axis": "x", "value": 0}}])


def grab(name):
    path = "%s-%s.ppm" % (tag, name)
    qmp("screendump", filename=path)
    with open(path, "rb") as f:
        f.readline()
        size = f.readline().split()
        f.readline()
        return tuple(map(int, size)), f.read()


def bright(px):
    return sum(1 for i in range(0, len(px), 97) if px[i] > 200)


# Wait for the first real frame
for _ in range(120):
    time.sleep(0.5)
    size, first = grab("1")
    if size == (800, 480) and bright(first) > 20:
        break
    if qemu.poll() is not None:
        finish(1, "the VM stopped")
else:
    finish(1, "nothing was drawn")
time.sleep(1.5)
_, first = grab("1")
# The Filament tab, in panel coordinates for each rotation (at 90 the page is 480 wide, 800 tall)
tap(*{"0": (48, 298), "180": (799 - 48, 479 - 298), "90": (774, 180), "270": (25, 299)}[rotate])
time.sleep(1)
_, second = grab("2")
if any(first[:60]) and len(set(first[:60])) > 3 or not any(first[:3]):
    finish(1, "the text console shows through")
if first == second:
    finish(1, "touch did nothing")
time.sleep(8)
_, dark = grab("3")
if bright(dark) > 40:  # QEMU writes 'Display output is not active' when the panel is off
    finish(1, "the screen did not blank")
tap(400, 240)
time.sleep(1)
_, woke = grab("4")
if bright(woke) < 20:
    finish(1, "the screen did not wake")
finish(0, "(kvm)" if fast else "(emulated)")
