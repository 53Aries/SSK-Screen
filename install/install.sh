#!/bin/bash
# Installs SSK Screen on the printer's computer:   bash install/install.sh
# Nothing is compiled and no packages are added. Undo it with: bash install/install.sh --remove
set -euo pipefail
cd "$(dirname "$0")/.."
UNIT=/etc/systemd/system/ssk-screen.service
UDEV=/etc/udev/rules.d/60-ssk-screen-backlight.rules
RULES=/etc/polkit-1/rules.d/60-ssk-screen.rules
PKLA=/etc/polkit-1/localauthority/50-local.d/60-ssk-screen.pkla
CONF_DIR=$HOME/printer_data/config; [ -d "$CONF_DIR" ] || CONF_DIR=$HOME

[ "$(id -u)" != 0 ] || { echo "Run this as your normal user, not with sudo. It asks when it needs to."; exit 1; }

if [ "${1:-}" = --remove ]; then
  sudo systemctl disable --now ssk-screen 2>/dev/null || true
  sudo rm -f "$UNIT" "$UDEV" "$RULES" "$PKLA" /usr/local/bin/ssk-screen
  sudo systemctl daemon-reload
  if systemctl cat KlipperScreen.service >/dev/null 2>&1; then
    sudo systemctl enable --now KlipperScreen && echo "KlipperScreen is back."
  fi
  echo "SSK Screen is removed. Your settings are still in $CONF_DIR/ssk-screen.conf"
  exit 0
fi

# The kernel can be 64-bit under a 32-bit system, so ask the system which programs it runs
case "$(dpkg --print-architecture 2>/dev/null || uname -m)" in
  arm64|aarch64) bin=dist/ssk-screen-linux-arm64 ;;
  armhf|armv7l|armv6l) case "$(uname -m)" in armv6l) bin=dist/ssk-screen-linux-armv6 ;; *) bin=dist/ssk-screen-linux-armv7 ;; esac ;;
  amd64|x86_64) bin=dist/ssk-screen-linux-x86_64 ;;
  *) echo "There is no build for this processor ($(uname -m))."; exit 1 ;;
esac
[ -f "$bin" ] || { echo "$bin is missing. Copy the whole folder, including dist."; exit 1; }

if [ ! -e /dev/fb0 ]; then
  echo "There is no /dev/fb0. SSK Screen draws straight to the framebuffer, so the screen has to work as a"
  echo "text console first. Check its wiring and driver, then run this again."
  exit 1
fi

# Before 0.5.0 this was called Warren. Two programs can't share the screen, so take over from it.
if [ -e /etc/systemd/system/warren.service ]; then
  echo "Replacing Warren, the old name of this program."
  sudo systemctl disable --now warren 2>/dev/null || true
  sudo rm -f /etc/systemd/system/warren.service /etc/udev/rules.d/60-warren-backlight.rules /usr/local/bin/warren \
    /etc/polkit-1/rules.d/60-warren.rules /etc/polkit-1/localauthority/50-local.d/60-warren.pkla
  [ -f "$CONF_DIR/ssk-screen.conf" ] || [ ! -f "$CONF_DIR/warren.conf" ] || cp "$CONF_DIR/warren.conf" "$CONF_DIR/ssk-screen.conf"
fi

[ -f "$CONF_DIR/ssk-screen.conf" ] || cp ssk-screen.conf "$CONF_DIR/ssk-screen.conf"
sudo install -m 755 "$bin" /usr/local/bin/ssk-screen
sudo usermod -aG video,input,tty "$USER"
echo 'SUBSYSTEM=="backlight", RUN+="/bin/chgrp video /sys/class/backlight/%k/bl_power", RUN+="/bin/chmod g+w /sys/class/backlight/%k/bl_power"' |
  sudo tee "$UDEV" >/dev/null
sudo udevadm control --reload && sudo udevadm trigger --subsystem-match=backlight || true

# Without someone logged in at the printer, NetworkManager refuses to change anything unless this user is allowed to
if systemctl is-active --quiet NetworkManager; then
  nm=org.freedesktop.NetworkManager
  actions="$nm.network-control $nm.wifi.scan $nm.enable-disable-wifi $nm.settings.modify.system $nm.settings.modify.own"
  if [ -d "${RULES%/*}" ]; then
    printf 'polkit.addRule(function(action, subject) {\n    if (subject.user == "%s" && "%s".split(" ").indexOf(action.id) >= 0) return polkit.Result.YES;\n});\n' \
      "$USER" "$actions" | sudo tee "$RULES" >/dev/null
    sudo chmod 644 "$RULES"
  elif [ -d /etc/polkit-1/localauthority ]; then # Debian 11 and older
    sudo mkdir -p "${PKLA%/*}"
    printf '[SSK Screen]\nIdentity=unix-user:%s\nAction=%s\nResultAny=yes\n' "$USER" "${actions// /;}" | sudo tee "$PKLA" >/dev/null
  fi
else
  echo "Note: this system doesn't use NetworkManager, so Wi-Fi can't be set up from the screen. The rest works."
fi

sed -e "s|@USER@|$USER|" -e "s|@CONF@|$CONF_DIR/ssk-screen.conf|" install/ssk-screen.service | sudo tee "$UNIT" >/dev/null
sudo systemctl daemon-reload

# Two programs can't share the screen. KlipperScreen stays installed; --remove turns it back on.
if systemctl is-enabled KlipperScreen >/dev/null 2>&1; then
  echo "Turning KlipperScreen off (it stays installed)."
  sudo systemctl disable --now KlipperScreen
fi
sudo systemctl enable ssk-screen
sudo systemctl restart ssk-screen
sleep 2
if systemctl is-active --quiet ssk-screen; then
  echo "SSK Screen is running. Settings: $CONF_DIR/ssk-screen.conf"
else
  echo "SSK Screen did not start:"; sudo journalctl -u ssk-screen -n 10 --no-pager; exit 1
fi
