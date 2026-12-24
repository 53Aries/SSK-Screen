#include "headless.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "lvgl/lvgl.h"

static unsigned limit = 8000; /* $SSK_STEP_MS, for slow virtual machines */

static screen_t scr;
static touch_cb touch;
static uint32_t *px;
static char buf[4096], arg[256];
static size_t len;
static bool done, eof;
static int status;
static enum { RUN, SLEEP, WAIT, GONE, RELEASE, SETTLE, SWIPE } mode;
static unsigned t0, delay;
static int tx, ty, sx, sy;

void headless_init(const screen_t *s, touch_cb cb)
{
    scr = *s;
    touch = cb;
    px = calloc((size_t)(s->w * s->h), 4);
    if (getenv("SSK_STEP_MS")) limit = (unsigned)atoi(getenv("SSK_STEP_MS"));
}

void headless_flush(int x, int y, int w, int h, const uint8_t *p, int stride)
{
    for (int r = 0; r < h; r++) memcpy(px + (y + r) * scr.w + x, p + r * stride, (size_t)w * 4);
}

static void fail(const char *why, const char *what)
{
    printf("FAIL %s: %s\n", why, what);
    status = 1;
    done = true;
}

/* Visible means: no hidden ancestor, on the screen, and nothing drawn over its middle */
static lv_obj_t *find(lv_obj_t *o, const char *text, bool print)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return NULL;
    if (lv_obj_check_type(o, &lv_label_class)) {
        const char *s = lv_label_get_text(o);
        if (print) { if (*s) printf("  %s\n", s); }
        else if (!strcmp(s, text) || (strlen(text) > 1 && text[0] == '~' && strstr(s, text + 1))) {
            lv_area_t a;
            lv_obj_get_coords(o, &a);
            lv_point_t p = {(a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2};
            for (lv_obj_t *q = lv_obj_get_parent(o); q; q = lv_obj_get_parent(q)) {
                lv_obj_get_coords(q, &a);
                if (p.x < a.x1 || p.x > a.x2 || p.y < a.y1 || p.y > a.y2) return NULL;
            }
            return o;
        }
    }
    /* Later children are on top */
    for (int i = (int)lv_obj_get_child_count(o) - 1; i >= 0; i--) {
        lv_obj_t *f = find(lv_obj_get_child(o, i), text, print);
        if (f) return f;
    }
    return NULL;
}

static lv_obj_t *look(const char *text)
{
    lv_obj_t *o = find(lv_layer_top(), text, false);
    if (o || !(o = find(lv_screen_active(), text, false))) return o;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    lv_point_t p = {(a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2};
    return lv_indev_search_obj(lv_layer_top(), &p) ? NULL : o; /* a dialog is in front of it */
}

static void shot(const char *file)
{
    lv_refr_now(NULL);
    FILE *f = fopen(file, "wb");
    if (!f) { fail("can't write", file); return; }
    fprintf(f, "P6\n%d %d\n255\n", scr.w, scr.h);
    for (int i = 0; i < scr.w * scr.h; i++) {
        uint8_t c[3] = {(uint8_t)(px[i] >> 16), (uint8_t)(px[i] >> 8), (uint8_t)px[i]};
        fwrite(c, 1, 3, f);
    }
    fclose(f);
}

static void command(char *line)
{
    char *a = strchr(line, ' ');
    if (a) *a++ = 0;
    snprintf(arg, sizeof arg, "%s", a ? a : "");
    t0 = plat_ms();
    if (!strcmp(line, "sleep")) { mode = SLEEP; delay = (unsigned)atoi(arg); }
    else if (!strcmp(line, "wait")) mode = WAIT;
    else if (!strcmp(line, "gone")) mode = GONE;
    else if (!strcmp(line, "shot")) shot(arg);
    else if (!strcmp(line, "texts")) { find(lv_screen_active(), "", true); find(lv_layer_top(), "", true); fflush(stdout); }
    else if (!strcmp(line, "quit")) done = true;
    else if (!strcmp(line, "swipe") && sscanf(arg, "%d,%d %d,%d", &sx, &sy, &tx, &ty) == 4) {
        touch(sx, sy, true);
        mode = SWIPE;
    }
    else if (!strcmp(line, "tap")) {
        if (sscanf(arg, "@%d,%d", &tx, &ty) != 2) {
            lv_obj_update_layout(lv_screen_active());
            lv_obj_t *o = look(arg);
            if (!o) { fail("nothing to tap", arg); return; }
            lv_area_t c;
            lv_obj_get_coords(o, &c);
            tx = (c.x1 + c.x2) / 2;
            ty = (c.y1 + c.y2) / 2;
        }
        touch(tx, ty, true);
        mode = RELEASE;
    }
    else if (*line && *line != '#') fail("unknown command", line);
}

int headless_fd(void) { return mode == RUN && !eof ? 0 : -1; }
int headless_timeout(void) { return mode == RUN ? (memchr(buf, '\n', len) ? 0 : eof ? 0 : -1) : 20; }
bool headless_done(void) { return done; }
int headless_status(void) { return status; }

void headless_step(bool readable)
{
    unsigned dt = plat_ms() - t0;
    if (mode == SWIPE) {
        int k = dt > 200 ? 200 : (int)dt;
        touch(sx + (tx - sx) * k / 200, sy + (ty - sy) * k / 200, true);
        if (dt >= 260) { touch(tx, ty, false); mode = SETTLE; t0 = plat_ms(); }
        return;
    }
    if (mode == RELEASE && dt >= 60) { touch(tx, ty, false); mode = SETTLE; t0 = plat_ms(); return; }
    if (mode == SETTLE && dt >= 60) mode = RUN;
    if (mode == SLEEP && dt >= delay) mode = RUN;
    if (mode == WAIT || mode == GONE) {
        if (!!look(arg) == (mode == WAIT)) mode = RUN;
        else if (dt > limit) {
            fail(mode == WAIT ? "never appeared" : "still there", arg);
            find(lv_screen_active(), "", true);
            find(lv_layer_top(), "", true);
        }
    }
    if (mode != RUN || done) return;
    if (readable && len < sizeof buf - 1) {
        ssize_t n = read(0, buf + len, sizeof buf - 1 - len);
        if (n <= 0) eof = true;
        else len += (size_t)n;
    }
    char *nl = memchr(buf, '\n', len);
    if (!nl) { if (eof) done = true; return; }
    *nl = 0;
    char line[512];
    snprintf(line, sizeof line, "%s", buf);
    len -= (size_t)(nl + 1 - buf);
    memmove(buf, nl + 1, len);
    command(line);
}
