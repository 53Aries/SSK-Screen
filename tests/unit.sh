#!/bin/bash
# Builds and runs the unit tests (a few seconds). Undefined behaviour stops them.
cd "$(dirname "$0")/.."
ZIG=${ZIG:-$HOME/ksalt-test/venv/bin/python -m ziglang}; O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
t() { $ZIG cc -target x86_64-linux-musl -g -std=gnu11 -Wall -Wextra -DLV_CONF_INCLUDE_SIMPLE -Isrc -Ivendor -Ivendor/lvgl "tests/$1.c" "${@:2}" vendor/cJSON.c -lm -o "$O/$1" && "$O/$1" tests/fixtures; }
bad=0
t test_model src/model.c src/conf.c & a=$!
t test_lists src/files.c src/net.c & b=$!
wait $a || bad=1; wait $b || bad=1
exit $bad
