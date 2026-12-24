#!/bin/bash
# Regenerates src/fonts from Barlow Semi Condensed (OFL) and Tabler Icons (MIT).
#   tools/fonts.sh FOLDER_WITH_BARLOW_WOFFS TABLER.ttf   (needs lv_font_conv on PATH)
set -e
cd "$(dirname "$0")/.."
B=$1/barlow-semi-condensed-latin T=$2
icons=0xeb0e,0xf22f,0xecc6,0xeac1,0xea25,0xea16,0xea19,0xea1f,0xea2d,0xea90,0xeaad,0xeb52,0xeb13,0xeddd,0xebef,0xeb40
# File and network names use accented letters: Latin-1 and Latin Extended-A
text=0x20-0x7E,0xA1-0xFF,0x2013,0x2026 more=0x100-0x130,0x132-0x151,0x154-0x17F
gen() { lv_font_conv --no-compress --bpp 4 --format lvgl --lv-include lvgl/lvgl.h "$@"; }
words() { gen --size $1 --font "$B-$2-normal.woff" -r $text --font "$B-ext-$2-normal.woff" -r $more ${3:+--font "$T" -r $icons} -o src/fonts/$4.c --lv-font-name $4; }
words 14 500 "" font_small &
words 18 600 y font_18 &
words 24 600 y font_24 &
words 32 600 y font_32 &
gen --size 44 --font "$B-600-normal.woff" --symbols '0123456789°%.-–' -o src/fonts/font_num_44.c --lv-font-name font_num_44 &
gen --size 60 --font "$B-600-normal.woff" --symbols '0123456789°%.-–' -o src/fonts/font_num_60.c --lv-font-name font_num_60 &
wait
