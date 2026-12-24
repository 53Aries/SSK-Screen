# SSK Screen

Super Simple Klipper Screen: a small touchscreen program for Klipper printers with a [Happy Hare](https://github.com/moggieuk/Happy-Hare) MMU.
It does the basics and stays out of the way of the print: one file of about 0.5 MB that draws straight to the
screen. No X11, GTK, Python or browser runs on the printer.

![The Printer page](docs/images/printer.png)

More pictures [below](#pictures).

| Page | What you can do |
|---|---|
| **Printer** | Pick a G-code file and print it. See and set the nozzle, bed, chamber and MMU heater temperatures. Set up Wi-Fi. During a print: progress, pause, resume, cancel. If the MMU pauses: what went wrong, how to fix it, unlock. |
| **Move** | Home, jog X/Y/Z, motors off. |
| **Filament** | See every gate. Load or unload the toolhead, load a spool into a gate or eject it, check a gate, extrude, retract, recover the MMU's state. The bypass works too, if you have one. |
| **Tools** | Only with more than two extruders, up to eight: see and set each nozzle, and choose the one to use. |
| **Macros** | Your own buttons, chosen in `ssk-screen.conf`. The page is hidden until there is at least one. |

**Stop** is on every page and acts at once, without asking. If Klipper stops, the screen says why and offers a restart.

Left out on purpose: deleting or previewing files, console, bed mesh, updates, tool maps, Spoolman. Use Mainsail or
Fluidd for those.

**Temperatures:** tap one to set it or turn it off. Only what your printer has is shown.

* **Chamber:** found by itself if the heater or sensor in `printer.cfg` has "chamber", "enclosure" or "cabinet" in its name.
  Otherwise put its name in `ssk-screen.conf`, e.g. `chamber: hot_box`. If the printer has just one other heater, it is shown
  under its own name even without that. A sensor without a heater is shown but can't be set.
* **MMU:** Happy Hare says which heater is its own. It is set with `MMU_HEATER`, so Happy Hare's `heater_max_temp` applies,
  and "Off" also ends a drying cycle. A temperature set here stays on until you turn it off. With several units each gets
  its own tile; with a heater per gate the tile shows the hottest.

**More than one extruder (IDEX, tool changers):** found by itself. With two, both nozzles are on the Printer page, the one
in use has an outline, and the Move and Filament pages have buttons to switch. With three to eight you get the Tools page,
and the Printer page shows the nozzle in use. Extrude and Retract always move the one in use.

Choosing a tool runs the macro `T0`, `T1`... from your `printer.cfg`, the same ones your slicer uses, because only your
printer knows how to park and swap. It isn't possible during a print, not even a paused one. To give the tools names, or to
use other commands, add a line per extruder to `ssk-screen.conf`, starting with T0:

    tool: Left
    tool: Right | PICK_RIGHT

If the printer also has a Happy Hare MMU the command is needed, because `T0` and `T1` are then the MMU's own tools.

**Macros:** add one line per button to `ssk-screen.conf`, in the order you want them, then restart SSK Screen:

    macro: CLEAN_NOZZLE
    macro: Light on | LED_ON
    macro: Dry PLA | DRY_START TEMP=45 TIMER=300

The part before `|` is the text on the button; without it the button shows the macro's name. Any G-code command works, not
only macros. A tap runs it at once; during a print the screen asks first. If Klipper doesn't know the name, the screen says so.

**Files:** folders come first, then the newest files. A file asks before it prints and shows the time and filament the
slicer worked out. Files you upload while the list is open appear by themselves.

**Wi-Fi:** pick a network and type its password. A network you joined before keeps its password until you forget it.
The page also shows the printer's address, for opening Mainsail or Fluidd. It uses NetworkManager, which Raspberry Pi OS
has since version 12 (Bookworm). Hidden networks, and networks that ask for a user name, need `nmtui` over SSH.

## Pictures

| During a print | Filament page with an 8-gate MMU |
|:---:|:---:|
| ![During a print](docs/images/printing.png) | ![Filament page with an 8-gate MMU](docs/images/filament.png) |
| **The MMU paused: why, and how to fix it** | **Pick a file to print** |
| ![The MMU paused: why, and how to fix it](docs/images/paused.png) | ![Pick a file to print](docs/images/files.png) |
| **Move** | **Your own macro buttons** |
| ![Move](docs/images/move.png) | ![Your own macro buttons](docs/images/macros.png) |
| **Tools, with more than two extruders** | **Wi-Fi setup** |
| ![Tools, with more than two extruders](docs/images/tools.png) | ![Wi-Fi setup](docs/images/wifi.png) |

## Try it on a PC

Run `try-it.cmd`. It opens the screen in a window, plus a pretend printer you can type faults into
(`print`, `jam`, `runout`, `upload`, `shutdown`). Its Wi-Fi networks are pretend too (the password "wrongpass" is refused). `try-it.cmd --extruders 4` pretends to be
a printer with four extruders (2 to 8) and no MMU. `try-it.cmd 192.168.1.50` connects to a real printer instead; its buttons
really move that printer. Moonraker must trust the PC (`trusted_clients`), as it does for Mainsail.

## Install on the printer

You need a screen that shows the text console (`/dev/fb0`) and a touch panel Linux knows. On the printer, over SSH and
while nothing is printing:

    git clone --depth 1 https://github.com/53Aries/SSK-Screen ~/ssk-screen
    cd ~/ssk-screen
    bash install/install.sh

It picks the right build (32 or 64-bit ARM, or x86), adds a service, lets your user change Wi-Fi and turns KlipperScreen off without removing it.
`bash install/install.sh --remove` puts KlipperScreen back.

Settings are in `~/printer_data/config/ssk-screen.conf`, so you can edit them from Mainsail. After a change:
`sudo systemctl restart ssk-screen`.

## If something is wrong

`sudo journalctl -u ssk-screen -n 20` shows why it didn't start.

* **Touches land in the wrong place:** set `rotate`, then if needed `touch_swap_xy`, `touch_invert_x` or `touch_invert_y`.
* **Moonraker refused the connection:** add an `api_key`, or add this computer to `trusted_clients`.
* **"This screen may not change the network":** run `bash install/install.sh` again; it gives your user that permission.
* **Wi-Fi stays turned off on a Raspberry Pi:** set the Wi-Fi country with `sudo raspi-config` (Localisation Options).
* **Nothing on the screen but the service runs:** the screen may be another framebuffer, e.g. `framebuffer: /dev/fb1`.

Building and testing: [docs/DEVELOPING.md](docs/DEVELOPING.md).

## License

[GPL-3.0](LICENSE). It includes LVGL, cJSON and Tabler Icons (MIT) and the Barlow font (OFL), which keep their own licenses.
