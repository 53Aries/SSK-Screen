#pragma once
#include <stdbool.h>
#include "model.h"

#define VERSION "0.6.0"
#define MAX_MACROS 48

typedef struct { char label[40], gcode[200]; } macro_t;

typedef struct {
    char host[128];
    int port;
    char api_key[80];

    char framebuffer[64];
    char touch[64];      /* "auto" or /dev/input/eventN */
    char backlight[64];  /* "auto", "none" or a name in /sys/class/backlight */
    int rotate;          /* 0, 90, 180, 270 */
    bool swap_xy, invert_x, invert_y;
    int blank_after;     /* seconds, 0 = never */
    float scale;         /* 0 = pick from the resolution */

    char chamber[64];    /* "auto", "none" or the name of a heater or sensor */
    macro_t macro[MAX_MACROS]; /* buttons on the Macros page, in this order */
    int n_macros;
    macro_t tool[MAX_TOOLS]; /* a name and a command for each extruder; empty = T0, T1, ... */
    int n_tools;
    int extrude_mm, extrude_speed; /* mm, mm/s */

    /* Test and desktop options, from the command line only */
    int win_w, win_h;
    bool headless;
    char nmcli[300];     /* what sets up Wi-Fi: "program" or "program|first argument"; empty = not here */
} conf_t;

void conf_defaults(conf_t *c);
/* Returns NULL, or a message for the person who wrote the file */
const char *conf_load(conf_t *c, const char *path);
const char *conf_address(conf_t *c, const char *text);
