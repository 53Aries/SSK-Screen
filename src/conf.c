#include "conf.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char err[256];

static void copy(char *dst, size_t n, const char *src) { snprintf(dst, n, "%s", src); }

void conf_defaults(conf_t *c)
{
    memset(c, 0, sizeof *c);
    copy(c->host, sizeof c->host, "127.0.0.1");
    c->port = 7125;
    copy(c->framebuffer, sizeof c->framebuffer, "/dev/fb0");
    copy(c->touch, sizeof c->touch, "auto");
    copy(c->backlight, sizeof c->backlight, "auto");
    c->blank_after = 600;
    copy(c->chamber, sizeof c->chamber, "auto");
    c->extrude_mm = 25;
    c->extrude_speed = 5;
#ifndef _WIN32
    strcpy(c->nmcli, "nmcli");
#endif
    c->win_w = 800;
    c->win_h = 480;
}

const char *conf_address(conf_t *c, const char *text)
{
    const char *colon = strrchr(text, ':');
    size_t n = colon ? (size_t)(colon - text) : strlen(text);
    if (!n || n >= sizeof c->host) return "expected HOST or HOST:PORT";
    if (colon) {
        c->port = atoi(colon + 1);
        if (c->port < 1 || c->port > 65535) return "the port must be 1 to 65535";
    }
    memcpy(c->host, text, n);
    c->host[n] = 0;
    return NULL;
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

static bool truthy(const char *v) { return !strcmp(v, "yes") || !strcmp(v, "true") || !strcmp(v, "1") || !strcmp(v, "on"); }

static void copy_label(macro_t *q, const char *text)
{
    copy(q->label, sizeof q->label, text);
    size_t n = strlen(q->label);
    if (n == sizeof q->label - 1) { /* don't leave half of an accented letter at the end */
        while (n && (q->label[n - 1] & 0xC0) == 0x80) n--;
        if (n && (q->label[n - 1] & 0x80)) n--;
        q->label[n] = 0;
    }
}

/* LABEL, or LABEL | COMMAND, for the next extruder. Either may be left out. */
static const char *add_tool(conf_t *c, char *v)
{
    char *bar = strchr(v, '|');
    if (c->n_tools == MAX_TOOLS) return "too many tools, 8 is the most";
    macro_t *q = &c->tool[c->n_tools++];
    if (bar) {
        *bar = 0;
        bar = trim(bar + 1);
        if (strlen(bar) >= sizeof q->gcode) return "this tool line is too long; put it in a macro in printer.cfg";
        copy(q->gcode, sizeof q->gcode, bar);
    }
    copy_label(q, trim(v));
    return NULL;
}

/* NAME PARAMETERS, or LABEL | NAME PARAMETERS */
static const char *add_macro(conf_t *c, char *v)
{
    char *bar = strchr(v, '|'), *label = "";
    if (bar) { *bar = 0; label = trim(v); v = trim(bar + 1); }
    if (!strncmp(v, "gcode_macro ", 12)) v = trim(v + 12); /* copied from printer.cfg */
    if (!*v) return bar ? "expected 'macro: LABEL | NAME'" : NULL;
    if (c->n_macros == MAX_MACROS) return "too many macros, 48 is the most";
    macro_t *q = &c->macro[c->n_macros];
    if (strlen(v) >= sizeof q->gcode) return "this macro line is too long; put it in a macro of its own in printer.cfg";
    copy(q->gcode, sizeof q->gcode, v);
    copy_label(q, *label ? label : v);
    if (!*label) { /* CLEAN_NOZZLE is easier to read, and to break over two lines, as CLEAN NOZZLE */
        for (char *p = q->label; *p; p++) if (*p == '_') *p = ' ';
        memmove(q->label, trim(q->label), strlen(trim(q->label)) + 1);
    }
    c->n_macros++;
    return NULL;
}

const char *conf_load(conf_t *c, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        snprintf(err, sizeof err, "%s: %s", path, strerror(errno));
        return err;
    }
    char line[512];
    int no = 0;
    const char *bad = NULL;
    while (!bad && fgets(line, sizeof line, f)) {
        no++;
        char *s = trim(line);
        if (!*s || *s == '#' || *s == ';' || *s == '[') continue;
        char *v = strpbrk(s, ":=");
        if (!v) { bad = "expected 'name: value'"; break; }
        *v++ = 0;
        char *k = trim(s), *hash = strstr(v, " #");
        if (hash) *hash = 0;
        v = trim(v);
        if (!strcmp(k, "moonraker")) bad = conf_address(c, v);
        else if (!strcmp(k, "api_key")) copy(c->api_key, sizeof c->api_key, v);
        else if (!strcmp(k, "framebuffer")) copy(c->framebuffer, sizeof c->framebuffer, v);
        else if (!strcmp(k, "touch")) copy(c->touch, sizeof c->touch, v);
        else if (!strcmp(k, "backlight")) copy(c->backlight, sizeof c->backlight, v);
        else if (!strcmp(k, "rotate")) {
            c->rotate = atoi(v);
            if (c->rotate % 90 || c->rotate < 0 || c->rotate > 270) bad = "rotate must be 0, 90, 180 or 270";
        }
        else if (!strcmp(k, "touch_swap_xy")) c->swap_xy = truthy(v);
        else if (!strcmp(k, "touch_invert_x")) c->invert_x = truthy(v);
        else if (!strcmp(k, "touch_invert_y")) c->invert_y = truthy(v);
        else if (!strcmp(k, "blank_after")) c->blank_after = atoi(v);
        else if (!strcmp(k, "scale")) c->scale = (float)atof(v);
        else if (!strcmp(k, "extrude_length")) c->extrude_mm = atoi(v);
        else if (!strcmp(k, "extrude_speed")) c->extrude_speed = atoi(v);
        else if (!strcmp(k, "macro")) bad = add_macro(c, v);
        else if (!strcmp(k, "tool")) bad = add_tool(c, v);
        else if (!strcmp(k, "chamber")) copy(c->chamber, sizeof c->chamber, v);
        else if (!strcmp(k, "preset")) {} /* gone since 0.3.0, but old files still have it */
        else bad = "unknown setting";
    }
    fclose(f);
    if (!bad) return NULL;
    char why[128];
    copy(why, sizeof why, bad);
    snprintf(err, sizeof err, "%s line %d: %s", path, no, why);
    return err;
}
