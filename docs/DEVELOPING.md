# Developing SSK Screen

    src/model.*       printer state from Moonraker's JSON, and every MMU command; no I/O
    src/mr.*          the Moonraker websocket client; subscribes only to fields the screen shows
    src/files.*       a folder of G-code files, sorted and described; no I/O
    src/net.*         Wi-Fi, by running NetworkManager's nmcli one step at a time
    src/ui.*          the Printer, Move and Filament pages, and dialogs (LVGL)
    src/ui_list.*     the page of files or networks, and the keyboard
    src/ui_tools.*    printers with more than one extruder: the Tools page and the two switch buttons
    src/ui_macros.*   the page of macros from ssk-screen.conf
    src/kit.*         colours, fonts and building blocks for both
    src/plat_*.c      framebuffer and touch on Linux, a window on Windows
    src/headless.*    runs the real program from a list of steps, for tests
    src/lv_conf.h     LVGL with everything unused turned off
    vendor/           LVGL 9.4.0 (trimmed) and cJSON
    tools/sim/        the pretend printer (needs aiohttp) and a pretend nmcli

## Build

`tools/build.sh [target...]` cross-compiles with zig (`pip install ziglang`), so nothing is built on the printer.
On this PC `tools/dev.sh` does it inside WSL, from a copy in `~/ksalt-test/tree`, and puts the result in `dist/`.
`tools/fonts.sh` regenerates the fonts; a new icon or character has to be added to its lists first.

## Keep it light

* The main loop sleeps in `poll()`. Don't add timers that run when nothing is happening.
* Every field in `subscribe()` (`src/mr.c`) causes a message whenever it changes. Add only what is shown.
* `nmcli` runs only while the Wi-Fi page is open, and the file list is fetched only when it is shown. Keep it that way.
* LVGL redraws on every style or text call, even one that changes nothing. Go through `set`, `bg`, `ink` and `show`.

`tests/measure.sh` reports memory, CPU and wakeups.

## Tests (run in WSL)

`e2e.sh`, `real_hh.sh` and `measure.sh` need pipes and a path without spaces, so run them in `~/ksalt-test/tree`, where
`tools/dev.sh` puts a copy, with `O` set to a folder outside it.

`tools/check_all.sh` does that and runs everything below at once except the last two. `tools/shots_tools.sh` takes pictures with
2 to 8 extruders, and `tools/sheet.py` puts pictures on one sheet. `tools/readme_shots.sh` makes the pictures in the README.

| Command | Checks |
|---|---|
| `tests/unit.sh` | state and commands against status captured from Happy Hare 4.3; file lists against real Moonraker replies; every step of joining Wi-Fi |
| `tests/hh_commands.py` | the real Happy Hare accepts every command the screen can send |
| `tests/e2e.sh` | 22 scenarios against the pretend printer (`--extruders N`, `--no-mmu`, ... choose what it is) |
| `tests/real_hh.sh` | the screen driving the real Happy Hare controller in its own simulator |
| `tests/vm_fb.py VMDIR BIN OUT ROTATE` | framebuffer, touch, blanking and rotation on a real kernel in QEMU |
| `tests/vm_wifi.py 12 13` | `install.sh` and `--remove`, and joining WPA2, WPA3 and open networks through the real NetworkManager, on Debian 12 and 13 |
| `tests/real_moonraker.py SOURCE OUT` | the real Moonraker's replies about files; rewrites the fixture |

`vm_wifi.py` needs `debian-1{2,3}-nocloud-amd64.qcow2` from cloud.debian.org in `~/ksalt-test/deb`, prepared once with
`tests/debvm.py prepare 12` (and 13).

The VM folder is `~/ksalt-test/vm`: QEMU from `apt-get download` unpacked into `root/`, Alpine's netboot `vmlinuz-lts`
and `initramfs-lts`, and its `modloop-lts` unpacked into `mods/`.
