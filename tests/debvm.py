"""A Debian virtual machine driven over its serial console. Dev only; used by vm_wifi.py.

    python debvm.py prepare 12      once: turns the downloaded cloud image into deb12.qcow2 with NetworkManager etc.
"""
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import time

HOME = os.path.expanduser("~/ksalt-test")
ROOT = HOME + "/vm/root"
DEB = HOME + "/deb"


class VM:
    def __init__(self, disk, tag, share=None, keep=False, std=False):
        self.tag, self.buf, self.touching = tag, b"", False
        self.sock, self.qmp_path = "/tmp/ssk-screen-%s.con" % tag, "/tmp/ssk-screen-%s.qmp" % tag
        for p in (self.sock, self.qmp_path):
            if os.path.exists(p):
                os.unlink(p)
        self.log = open("%s/%s.log" % (DEB, tag), "wb")
        fast = os.access("/dev/kvm", os.W_OK)
        extra = ["-drive", "file=%s,format=raw,if=virtio,readonly=on" % share] if share else []
        self.p = subprocess.Popen(
            [ROOT + "/usr/bin/qemu-system-x86_64", "-L", ROOT + "/usr/share/qemu", "-L", ROOT + "/usr/share/seabios",
             "-m", "1024", "-smp", "2", "-nodefaults", "-display", "none",
             # Debian 13's boot menu hangs without a standard video card
             *(["-vga", "std"] if std else ["-vga", "none", "-device", "virtio-gpu-pci,xres=800,yres=480,id=gpu"]),
             *(["-enable-kvm", "-cpu", "host"] if fast else ["-accel", "tcg,thread=multi", "-cpu", "max"]),
             "-drive", "file=%s,if=virtio,snapshot=%s" % (disk, "off" if keep else "on"), *extra,
             "-device", "virtio-multitouch-pci",
             "-netdev", "user,id=n", "-device", "virtio-net-pci,netdev=n,romfile=",
             "-serial", "unix:%s,server,nowait" % self.sock, "-qmp", "unix:%s,server,nowait" % self.qmp_path],
            env={**os.environ, "LD_LIBRARY_PATH": ROOT + "/usr/lib/x86_64-linux-gnu",
                 "QEMU_MODULE_DIR": ROOT + "/usr/lib/x86_64-linux-gnu/qemu"}, stdin=subprocess.DEVNULL)
        self.con = self._connect(self.sock)
        self.q = self._connect(self.qmp_path)
        self.qf = self.q.makefile("rw")
        self.qf.readline()
        self.qmp("qmp_capabilities")

    def _connect(self, path):
        for _ in range(100):
            try:
                s = socket.socket(socket.AF_UNIX)
                s.connect(path)
                return s
            except OSError:
                time.sleep(0.1)
        raise SystemExit("qemu did not start")

    def until(self, pattern, limit):
        end = time.time() + limit
        while not (m := re.search(pattern, self.buf)):
            self.con.settimeout(max(0.1, end - time.time()))
            try:
                d = self.con.recv(65536)
            except socket.timeout:
                d = b""
            if not d:
                raise SystemExit("%s: waited %d s for %r; the end was:\n%s" % (self.tag, limit, pattern, self.buf[-1500:].decode(errors="replace")))
            self.log.write(d)
            self.log.flush()
            self.buf += d
        self.found = m
        out, self.buf = self.buf[:m.start()], self.buf[m.end():]
        return out

    def login(self, limit=400):
        while True:  # Debian 13 asks questions on its first start; skip them all
            self.until(rb"login: |Press any key|root password[^:]*: |empty to skip[^:]*: ", limit)
            if self.found.group(0) == b"login: ":
                break
            self.con.sendall(b"root\n" if b"root password" in self.found.group(0) else b"\n")
        self.con.sendall(b"root\n")
        self.until(rb"[#] |Password: ", 120)
        if b"Pass" in self.found.group(0):
            self.con.sendall(b"root\n")
            self.until(rb"[#] ", 120)
        self.con.sendall(b"stty -echo cols 500; export PS1= PS2= PAGER=cat LC_ALL=C.UTF-8; bind 'set enable-bracketed-paste off'; dmesg -n 1\n")
        time.sleep(2)

    def sh(self, cmd, limit=60, check=True):
        n = str(time.time_ns())
        self.con.sendall(("{ %s\n} 2>&1; echo \"<$?-%s>\"\n" % (cmd, n)).encode())
        out = self.until(rb"<(\d+)-%s>" % n.encode(), limit)
        code = self.code = int(self.found.group(1))
        text = out.decode(errors="replace").replace("\r", "")
        if check and code:
            raise SystemExit("%s: '%s' gave %d:\n%s" % (self.tag, cmd, code, text[-3000:]))
        return text

    def qmp(self, cmd, **a):
        self.qf.write(json.dumps({"execute": cmd, "arguments": a}) + "\n")
        self.qf.flush()
        while "return" not in (r := json.loads(self.qf.readline())):
            if "error" in r:
                raise SystemExit(str(r))
        return r["return"]

    def close(self):
        self.p.terminate()
        self.p.wait()


def prepare(release):
    src, dst = "%s/debian-%s-nocloud-amd64.qcow2" % (DEB, release), "%s/deb%s.qcow2" % (DEB, release)
    shutil.copy(src, dst + ".tmp")
    vm = VM(dst + ".tmp", "prep" + release, keep=True, std=release != "12")
    vm.login()
    vm.sh("for i in $(seq 60); do getent hosts deb.debian.org && break; sleep 2; done", 200)
    vm.sh("apt-get update -q", 600)
    vm.sh("DEBIAN_FRONTEND=noninteractive apt-get install -yq --no-install-recommends network-manager wpasupplicant hostapd dnsmasq-base iw sudo polkitd", 1500)
    vm.sh("useradd -m -s /bin/bash -G sudo pi; echo 'pi ALL=(ALL) NOPASSWD:ALL' > /etc/sudoers.d/pi")
    vm.sh("nmcli --version; ls /dev/fb0; modinfo -n mac80211_hwsim; systemctl disable hostapd; sync", check=False)
    vm.con.sendall(b"sync; systemctl poweroff -ff\n")
    vm.p.wait(180)
    os.rename(dst + ".tmp", dst)
    print("ok    prepared", dst)


if __name__ == "__main__":
    prepare(sys.argv[2])
