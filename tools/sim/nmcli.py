#!/usr/bin/env python3
"""Answers like NetworkManager's nmcli, about networks that don't exist. Changes nothing on this computer.

The password of every network is anything but "wrongpass". State: $SSK_NMCLI, or a file in the temp folder.
"""
import json
import os
import sys
import tempfile
import time

PATH = os.environ.get("SSK_NMCLI") or os.path.join(tempfile.gettempdir(), "ssk-screen-nmcli.json")
NEAR = [("Workshop", 82, "WPA2"), ("Workshop", 44, "WPA2"), ("Caf\u00e9: upstairs", 61, "WPA1 WPA2"), ("Guest", 55, ""),
        ("Office", 47, "WPA2 802.1X"), ("", 40, "WPA2"), ("Neighbour 5G", 23, "WPA3")]
FAR = [("Garden shed", 18, "WPA2")] + [("Net %d" % i, 10 - i, "WPA2") for i in range(5)]


def esc(s):
    return s.replace("\\", "\\\\").replace(":", "\\:")


def die(code, text):
    print("Error: " + text)
    sys.exit(code)


def main():
    a = [x for x in sys.argv[1:] if x not in ("-t", "--ask")]
    ask = "--ask" in sys.argv
    for opt in ("-f", "-w"):
        if opt in a:
            i = a.index(opt)
            del a[i:i + 2]
    try:
        s = json.load(open(PATH, encoding="utf-8"))
    except (OSError, ValueError):
        s = {"on": True, "active": None, "saved": {}, "seen": False}
    cmd, code = " ".join(a), 0
    if cmd == "device show":
        state = "20 (unavailable)" if not s["on"] else "100 (connected)" if s["active"] else "30 (disconnected)"
        print("GENERAL.DEVICE:eth0\nGENERAL.TYPE:ethernet\nGENERAL.STATE:20 (unavailable)\n")
        print("GENERAL.DEVICE:wlan0\nGENERAL.TYPE:wifi\nGENERAL.STATE:" + state)
        if s["active"]:
            print("IP4.ADDRESS[1]:192.168.7.42/24")
        print("\nGENERAL.DEVICE:lo\nGENERAL.TYPE:loopback\nGENERAL.STATE:100 (connected (externally))\nIP4.ADDRESS[1]:127.0.0.1/8")
    elif cmd == "connection show":
        print("11111111-0000-0000-0000-000000000000:802-3-ethernet")
        for uuid in s["saved"]:
            print(uuid + ":802-11-wireless")
    elif cmd.startswith("connection show "):
        print("\n\n".join("connection.uuid:%s\n802-11-wireless.ssid:%s" % (u, esc(s["saved"][u])) for u in a[2:]))
    elif cmd.startswith("device wifi list"):
        if a[-1] == "yes":
            time.sleep(1.2)
            s["seen"] = True
        for ssid, signal, sec in NEAR + (FAR if s["seen"] else []):
            print("%s:%d:%s:%s" % ("*" if s["active"] == ssid and signal != 44 else " ", signal, sec, esc(ssid)))
    elif cmd.startswith("device wifi connect "):
        ssid, sec = a[3], {n: k for n, _, k in NEAR + FAR}.get(a[3])
        password = sys.stdin.readline().strip() if ask else ""
        time.sleep(1)
        if sec is None:
            die(10, "No network with SSID '%s' found." % ssid)
        uuid = "22222222-0000-0000-0000-%012d" % (len(s["saved"]) + 1)
        s["saved"][uuid] = ssid
        if sec and password in ("", "wrongpass"):
            json.dump(s, open(PATH, "w", encoding="utf-8"))
            die(4, "Connection activation failed: Secrets were required, but not provided.")
        s["active"] = ssid
        print("Device 'wlan0' successfully activated with '%s'." % uuid)
    elif cmd.startswith("connection up uuid "):
        time.sleep(1)
        s["active"] = s["saved"][a[3]]
    elif cmd.startswith("connection delete uuid "):
        if s["saved"].pop(a[3]) == s["active"]:
            s["active"] = None
    elif cmd == "radio wifi on":
        s["on"] = True
    else:
        die(2, "argument '%s' not understood." % cmd)
    json.dump(s, open(PATH, "w", encoding="utf-8"))
    sys.exit(code)


if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8")
main()
