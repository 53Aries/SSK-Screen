"""The installer and Wi-Fi setup on a real Debian with the real NetworkManager and simulated radios.

    python vm_wifi.py 12 [13]     (images: see debvm.py)
"""
import os
import re
import subprocess
import sys
import time

from debvm import DEB, VM

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.dirname(HERE)
SHIFT, BACK = "\uEDDD", "\uEA2D"
PASSWORD = "Pa$34x z"

RADIOS = """(
set -e
modprobe mac80211_hwsim radios=4
ip netns add ap
for i in wlan1 wlan2 wlan3; do iw phy $(cat /sys/class/net/$i/phy80211/name) set netns name ap; done
)"""

NETWORKS = r"""(
set -e
n=0
for s in 'ssid2="Workshop"|wpa=2|wpa_key_mgmt=WPA-PSK|rsn_pairwise=CCMP|wpa_passphrase=%s' 'ssid2="Caf\xc3\xa9: upstairs"' \
         'ssid2="Modern"|wpa=2|wpa_key_mgmt=SAE|rsn_pairwise=CCMP|ieee80211w=2|sae_password=%s'; do
  n=$((n+1)); i=wlan$n
  printf "interface=$i\ndriver=nl80211\nutf8_ssid=1\nhw_mode=g\nchannel=$((n*5-4))\n$(echo "$s" | tr '|' '\n')\n" > /tmp/ap$n.conf
  ip netns exec ap ip addr add 192.168.5$n.1/24 dev $i
  ip netns exec ap ip link set $i up
  ip netns exec ap hostapd -B /tmp/ap$n.conf >/tmp/ap$n.log || { cat /tmp/ap$n.log; exit 1; }
  ip netns exec ap dnsmasq --port=0 --interface=$i --bind-interfaces --dhcp-range=192.168.5$n.10,192.168.5$n.50,1h --dhcp-option=3 --pid-file=/tmp/dns$n
done
)""".replace("%s", PASSWORD.replace("%", "%%"))


def keys(text):
    out = []
    for c in text:
        if c.isupper():
            out += [SHIFT, c]
        elif c == " ":
            out.append("Space")
        elif c.isalnum():
            out.append(c)
        else:
            out += ["#+=", c, "abc"]
    return "\n".join("tap " + k for k in out)


def run(release):
    t0, port = time.time(), 7650 + int(release)
    share = "%s/share%s.tar" % (DEB, release)
    subprocess.check_call(["tar", "cf", share, "-C", TOP, "dist/ssk-screen-linux-x86_64", "install", "ssk-screen.conf"])
    os.truncate(share, (os.path.getsize(share) + 511) // 512 * 512)
    sim = subprocess.Popen([os.path.expanduser("~/ksalt-test/venv/bin/python"), "-m", "sim", "--port", str(port)],
                           stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, cwd=TOP + "/tools")
    vm = VM("%s/deb%s.qcow2" % (DEB, release), "wifi" + release, share, std=release != "12")

    def step(what):
        print("%s  %4d s  %s" % (release, time.time() - t0, what), flush=True)

    def screen(steps, check=True):
        """The real program, as the service runs it: the same user and limits, and nobody logged in"""
        vm.sh("cat > /tmp/steps <<'EOF'\n%s\nquit\nEOF" % steps)
        out = vm.sh("systemd-run -q --wait --pipe -p User=pi -p NoNewPrivileges=yes -p ProtectSystem=strict -p ProtectHome=read-only "
                    "-p MemoryMax=64M -E SSK_STEP_MS=60000 /usr/local/bin/ssk-screen --headless -m 10.0.2.2:%d < /tmp/steps" % port, 400, check=False)
        if "FAIL" in out or vm.code:
            print(out, vm.sh("nmcli -f ALL dev wifi list; nmcli con show; journalctl -u NetworkManager -n 40 --no-pager", check=False))
            raise SystemExit("FAIL  Debian %s" % release)
    try:
        vm.login()
        vm.sh("mkdir -p /home/pi/ssk-screen /home/pi/printer_data/config && tar xf /dev/vdb -C /home/pi/ssk-screen && chown -R pi: /home/pi")
        vm.sh(RADIOS, 120)
        vm.sh("printf '[Service]\\nExecStart=/bin/sleep 999999\\n[Install]\\nWantedBy=multi-user.target\\n' > /etc/systemd/system/KlipperScreen.service; systemctl daemon-reload; systemctl enable --now KlipperScreen")
        step("booted: " + vm.sh("nmcli --version").strip())

        vm.sh("install -m 755 /home/pi/ssk-screen/dist/ssk-screen-linux-x86_64 /usr/local/bin/ssk-screen")
        # Before any network is on the air: NetworkManager searches by itself too, and what it found would be shown
        screen("wait Nozzle\ntap Wi-Fi\nwait ~may not search for networks")
        vm.sh(NETWORKS, 120)
        # A search that began before the networks were on the air finds nothing
        vm.sh("(for _ in $(seq 30); do [ $(nmcli -t -f SSID device wifi list --rescan yes | grep -cE 'Workshop|upstairs|Modern') = 3 ] && exit 0; sleep 1; done; exit 1)", 120)
        screen("wait Nozzle\ntap Wi-Fi\nwait Caf\u00e9: upstairs\ntap Caf\u00e9: upstairs\nwait ~may not change the network")
        step("ok    refused, with the reason, before the installer gave permission")

        # As if it was installed under its old name
        vm.sh("printf '[Service]\\nExecStart=/bin/sleep 999999\\n[Install]\\nWantedBy=multi-user.target\\n' > /etc/systemd/system/warren.service; touch /usr/local/bin/warren /etc/udev/rules.d/60-warren-backlight.rules; "
              "(cat /home/pi/ssk-screen/ssk-screen.conf; echo 'macro: OLD_SETTINGS') > /home/pi/printer_data/config/warren.conf; chown pi: /home/pi/printer_data/config/warren.conf; systemctl daemon-reload; systemctl enable --now warren")
        out = vm.sh("su - pi -c 'cd ssk-screen && bash install/install.sh'", 200)
        assert vm.sh("systemctl is-active warren", check=False).strip() == "inactive"
        assert not vm.sh("find /etc /usr/local -name '*warren*'").strip()
        assert "OLD_SETTINGS" in vm.sh("cat /home/pi/printer_data/config/ssk-screen.conf")
        assert "SSK Screen is running" in out and "Turning KlipperScreen off" in out, out
        vm.sh("sed -i 's/^moonraker:.*/moonraker: 10.0.2.2:%d/' /home/pi/printer_data/config/ssk-screen.conf; systemctl restart ssk-screen" % port)
        assert vm.sh("systemctl is-active KlipperScreen", check=False).strip() == "inactive"
        assert vm.sh("stat -c %U /proc/$(systemctl show -p MainPID --value ssk-screen)").strip() == "pi"
        step("ok    installed, runs as pi, KlipperScreen is off")

        screen("wait Nozzle\ntap Wi-Fi\nwait Workshop\ntap Workshop\n" + keys("wrong password") + "\ntap Connect\nwait ~accept that password\nsleep 8000\nwait Not connected\nwait Workshop")
        assert "Workshop" not in vm.sh("nmcli -t -f NAME con show"), "the failed profile was kept"
        step("ok    wrong password: said so, and nothing was kept")

        screen("wait Nozzle\ntap Wi-Fi\nwait Modern\ntap Modern\n" + keys("wrong password") + "\ntap Connect\nwait ~Check the password\nsleep 8000\nwait Not connected\nwait Modern")
        assert "Modern" not in vm.sh("nmcli -t -f NAME con show"), "the failed profile was kept"
        step("ok    wrong WPA3 password: said so, and nothing was kept")

        screen("wait Nozzle\ntap Wi-Fi\nwait Workshop\ntap Workshop\n" + keys(PASSWORD) + "\ntap Connect\nwait ~Connected to Workshop\nwait ~Workshop  \u00b7  192.168.51.\nshot /dev/null")
        assert "192.168.51." in vm.sh("ip -4 addr show wlan0")
        vm.sh("ping -c 2 -I wlan0 192.168.51.1")
        step("ok    joined with a password; traffic flows")

        screen("wait Nozzle\ntap Wi-Fi\nwait Caf\u00e9: upstairs\ntap Caf\u00e9: upstairs\nwait ~Connected to Caf\u00e9: upstairs\nwait ~Caf\u00e9: upstairs  \u00b7  192.168.52.\n"
               "wait ~Saved\ntap Workshop\nwait ~password is saved\ntap Connect\nwait ~Connected to Workshop\nwait ~Workshop  \u00b7  192.168.51.")
        step("ok    joined an open network, then went back to the saved one")

        screen("wait Nozzle\ntap Wi-Fi\nwait Modern\ntap Modern\n" + keys(PASSWORD) + "\ntap Connect\nwait ~Connected to Modern\nwait ~Modern  \u00b7  192.168.53.\n"
               "tap Modern\nwait ~address is 192.168.53.\ntap Forget\ngone ~Modern  \u00b7  192\nsleep 6000\nwait Modern")
        assert "Modern" not in vm.sh("nmcli -t -f NAME con show")
        step("ok    joined a WPA3 network and forgot it")

        vm.sh("nmcli radio wifi off")
        screen("wait Nozzle\ntap Wi-Fi\nwait Wi-Fi is turned off.\ntap Turn on\nwait Workshop")
        step("ok    turned Wi-Fi back on")

        vm.con.sendall(b"systemctl reboot\n")
        vm.login()
        def states():
            return vm.sh("systemctl is-active ssk-screen getty@tty1 KlipperScreen; systemctl show ssk-screen -p NRestarts --value", check=False).split()[-4:]
        for _ in range(20):
            time.sleep(1)
            if states()[0] == "active":
                break
        time.sleep(4)
        assert states() == ["active", "inactive", "inactive", "0"], states()
        step("ok    after a restart it has the screen to itself")
        vm.qmp("screendump", filename="%s/wifi%s.ppm" % (DEB, release))
        vm.sh("systemctl is-active ssk-screen")
        out = vm.sh("su - pi -c 'cd ssk-screen && bash install/install.sh --remove'", 100)
        assert "KlipperScreen is back" in out, out
        left = vm.sh("ls /usr/local/bin/ssk-screen /etc/polkit-1/rules.d/60-ssk-screen.rules /etc/udev/rules.d/60-ssk-screen* /etc/systemd/system/ssk-screen.service", check=False)
        assert left.count("No such file") == 4, left
        assert vm.sh("systemctl is-active KlipperScreen").strip() == "active"
        step("ok    removed; KlipperScreen is back")
        print("ok    Debian %s" % release)
    finally:
        sim.kill()
        vm.close()


if len(sys.argv) > 2:
    ps = [subprocess.Popen([sys.executable, __file__, r]) for r in sys.argv[1:]]
    sys.exit(max(p.wait() for p in ps))
run(sys.argv[1])
