#!/bin/bash
# Dev helper: build from a copy on the Linux disk (much faster than /mnt/d), then copy dist back.
set -e
SRC=$(cd "$(dirname "$0")/.." && pwd); W=$HOME/ksalt-test/tree
mkdir -p "$W" "$SRC/dist"
cp -ru "$SRC/src" "$SRC/vendor" "$SRC/tools" "$SRC/tests" "$W/"
export ZIG="$HOME/ksalt-test/venv/bin/python -m ziglang" OBJ=$HOME/ksalt-test/build
cd "$W" && bash tools/build.sh "$@" && {
  # Windows won't overwrite a program that is running, but it can be moved aside
  rm -f "$SRC"/dist/old-ssk-screen*.exe 2>/dev/null || true
  if [ dist/ssk-screen.exe -nt "$SRC/dist/ssk-screen.exe" ] && [ -e "$SRC/dist/ssk-screen.exe" ]; then mv "$SRC/dist/ssk-screen.exe" "$SRC/dist/old-ssk-screen-$$.exe"; fi
  cp -u dist/ssk-screen* "$SRC/dist/"
  rm -f "$SRC"/dist/old-ssk-screen*.exe 2>/dev/null || true
}
