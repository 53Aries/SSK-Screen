#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "conf.h"
#include "lvgl/lvgl.h"
#include "model.h"
#include "mr.h"
#include "plat.h"
#include "ui.h"
#ifndef _WIN32
#include "headless.h"
#endif

#define TOUCH_MS 16

static conf_t conf;
static model_t model;
static screen_t scr;
static lv_display_t *disp;
static lv_indev_t *indev;
static uint8_t *turned; /* the rotated copy of what is being drawn */

static struct { int x, y; bool down; } finger;
static unsigned t_touch;
static bool dark, swallow;

static uint32_t tick(void) { return plat_ms(); }

static void set_dark(bool on)
{
    if (dark == on) return;
    dark = on;
    plat_blank(on);
    if (!on) {
        ui_update();
        lv_obj_invalidate(lv_screen_active());
        lv_obj_invalidate(lv_layer_top());
    }
}

static void on_touch(int x, int y, bool down)
{
    t_touch = plat_ms();
    /* The touch that wakes the screen must not also press what happens to be under it */
    if (dark && down) { swallow = true; set_dark(false); }
    if (swallow) { if (!down) swallow = false; return; }
    finger.x = x;
    finger.y = y;
    finger.down = down;
    lv_indev_read(indev);
}

static void read_finger(lv_indev_t *i, lv_indev_data_t *d)
{
    (void)i;
    d->point.x = finger.x;
    d->point.y = finger.y;
    d->state = finger.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    lv_color_format_t cf = lv_display_get_color_format(d);
    lv_display_rotation_t rot = lv_display_get_rotation(d);
    int w = lv_area_get_width(a), h = lv_area_get_height(a);
    int stride = (int)lv_draw_buf_width_to_stride((uint32_t)w, cf);
    lv_area_t t = *a;
    if (rot != LV_DISPLAY_ROTATION_0) {
        lv_display_rotate_area(d, &t);
        int tw = lv_area_get_width(&t);
        int ts = (int)lv_draw_buf_width_to_stride((uint32_t)tw, cf);
        lv_draw_sw_rotate(px, turned, w, h, stride, ts, rot, cf);
        px = turned;
        stride = ts;
    }
    plat_flush(t.x1, t.y1, lv_area_get_width(&t), lv_area_get_height(&t), px, stride);
    lv_display_flush_ready(d);
}

static void usage(void)
{
    puts("SSK Screen " VERSION " (Super Simple Klipper Screen): a small touchscreen for Klipper with Happy Hare MMUs\n\n"
         "  -c FILE            settings (see ssk-screen.conf)\n"
         "  -m HOST[:PORT]     Moonraker's address, overriding the settings\n"
         "  --size WxH         window size on a PC (default 800x480)\n"
#ifndef _WIN32
         "  --headless         no screen; read test steps from stdin (see src/headless.h)\n"
#endif
         "  --nmcli PROGRAM    what sets up Wi-Fi (default nmcli on Linux, nothing on a PC)\n"
         "  --version");
}

static int die(const char *why)
{
    fprintf(stderr, "ssk-screen: %s\n", why);
    return 2;
}

int main(int argc, char **argv)
{
    const char *address = NULL, *e;
    conf_defaults(&conf);
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "-c") && v) { if ((e = conf_load(&conf, v))) return die(e); i++; }
        else if (!strcmp(a, "-m") && v) { address = v; i++; }
        else if (!strcmp(a, "--size") && v && sscanf(v, "%dx%d", &conf.win_w, &conf.win_h) == 2
                 && conf.win_w >= 240 && conf.win_h >= 240 && conf.win_w <= 4096 && conf.win_h <= 4096) i++;
        else if (!strcmp(a, "--nmcli") && v) { snprintf(conf.nmcli, sizeof conf.nmcli, "%s", v); i++; }
#ifndef _WIN32
        else if (!strcmp(a, "--headless")) conf.headless = true;
#endif
        else if (!strcmp(a, "--version")) { puts(VERSION); return 0; }
        else { usage(); return !strcmp(a, "-h") || !strcmp(a, "--help") ? 0 : 2; }
    }
    if (address && (e = conf_address(&conf, address))) return die(e);
    if ((e = plat_init(&conf, &scr, on_touch))) return die(e);

    lv_init();
    lv_tick_set_cb(tick);
    disp = lv_display_create(scr.w, scr.h);
    lv_display_set_color_format(disp, scr.rgb565 ? LV_COLOR_FORMAT_RGB565 : LV_COLOR_FORMAT_XRGB8888);
    /* A tenth of the screen at a time is enough, and keeps memory small */
    size_t size = (size_t)(scr.w > scr.h ? scr.w : scr.h) * (size_t)(scr.h / 10 + 8) * (scr.rgb565 ? 2 : 4);
    void *draw;
    if (!(draw = lv_malloc(size)) || (conf.rotate && !(turned = lv_malloc(size)))) return die("out of memory");
    lv_display_set_buffers(disp, draw, NULL, (uint32_t)size, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush);
    lv_display_set_rotation(disp, (lv_display_rotation_t)(conf.rotate / 90));
    indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_finger);
    lv_indev_set_mode(indev, LV_INDEV_MODE_EVENT);

    model_reset(&model);
    mr_init(&conf, &model);
    ui_init(&conf, &model);
    t_touch = plat_ms();

    while (!plat_quit()) {
        unsigned now = plat_ms();
        int wait = mr_service(now);
        if (mr_changed()) {
            if (ui_wants_attention()) { t_touch = now; set_dark(false); }
            if (!dark) ui_update();
        }
        const char *n = mr_notice();
        if (n) { t_touch = now; set_dark(false); ui_toast(n); }

        if (!dark) {
            /* LVGL only needs to see the finger while it is down, or a scroll is still gliding */
            if (finger.down || now - t_touch < 600) {
                lv_indev_read(indev);
                wait = wait < 0 || wait > TOUCH_MS ? TOUCH_MS : wait;
            }
            uint32_t next = lv_timer_handler();
            if (next != LV_NO_TIMER_READY && (wait < 0 || next < (uint32_t)wait)) wait = (int)next;
            if (conf.blank_after > 0) {
                unsigned idle = now - t_touch, limit = (unsigned)conf.blank_after * 1000;
                if (idle >= limit) set_dark(true);
                else if (wait < 0 || limit - idle < (unsigned)wait) wait = (int)(limit - idle);
            }
        }
        bool want_write;
        int fd = mr_fd(&want_write);
        plat_wait(fd, want_write, wait);
    }
    plat_close();
#ifndef _WIN32
    if (conf.headless) return headless_status();
#endif
    return 0;
}
