#define _GNU_SOURCE
#include "plat.h"
#include "headless.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static const conf_t *cf;
static screen_t scr;
static touch_cb on_touch;
static volatile sig_atomic_t quit;
static bool graphics_mode;
static char err[256];

static int fb = -1;
static uint8_t *map;
static size_t map_len;
static struct fb_var_screeninfo vi;
static struct fb_fix_screeninfo fi;

static int tfd = -1;
static unsigned t_scan;
static bool use_mt, slot_ok = true, down, was_down;
static int ax, ay;
static struct input_absinfo rx, ry;

unsigned plat_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (unsigned)(t.tv_sec * 1000ull + (unsigned long long)t.tv_nsec / 1000000);
}

static void on_signal(int s) { (void)s; quit = 1; }
bool plat_quit(void) { return quit || headless_done(); }

/* -- touch ---------------------------------------------------------------- */

static bool has_bit(const unsigned long *b, int n) { return b[n / (8 * sizeof(long))] >> (n % (8 * sizeof(long))) & 1; }

static bool try_touch(const char *path)
{
    int f = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (f < 0) return false;
    unsigned long abs[ABS_CNT / (8 * sizeof(long)) + 1] = {0}, key[KEY_CNT / (8 * sizeof(long)) + 1] = {0};
    ioctl(f, EVIOCGBIT(EV_ABS, sizeof abs), abs);
    ioctl(f, EVIOCGBIT(EV_KEY, sizeof key), key);
    /* The kernel reports the first finger as plain ABS_X/Y too; use that where it exists */
    bool st = has_bit(abs, ABS_X) && has_bit(abs, ABS_Y) && has_bit(key, BTN_TOUCH);
    bool mt = has_bit(abs, ABS_MT_POSITION_X) && has_bit(abs, ABS_MT_POSITION_Y);
    if (!st && !mt) { close(f); return false; }
    use_mt = !st;
    ioctl(f, EVIOCGABS(use_mt ? ABS_MT_POSITION_X : ABS_X), &rx);
    ioctl(f, EVIOCGABS(use_mt ? ABS_MT_POSITION_Y : ABS_Y), &ry);
    tfd = f;
    down = was_down = false;
    slot_ok = true;
    return true;
}

static void find_touch(void)
{
    t_scan = plat_ms();
    if (strcmp(cf->touch, "auto")) { try_touch(cf->touch); return; }
    for (int i = 0; i < 32 && tfd < 0; i++) {
        char p[32];
        snprintf(p, sizeof p, "/dev/input/event%d", i);
        try_touch(p);
    }
}

static int scale_axis(int v, const struct input_absinfo *r, int size, bool invert)
{
    int span = r->maximum - r->minimum;
    if (span <= 0) span = size - 1;
    long long p = (long long)(v - r->minimum) * (size - 1) / span;
    if (invert) p = size - 1 - p;
    return p < 0 ? 0 : p >= size ? size - 1 : (int)p;
}

static void report(void)
{
    if (!down && !was_down) return;
    /* With swapped axes the panel's x comes from the sensor's y */
    int x = cf->swap_xy ? scale_axis(ay, &ry, scr.w, cf->invert_x) : scale_axis(ax, &rx, scr.w, cf->invert_x);
    int y = cf->swap_xy ? scale_axis(ax, &rx, scr.h, cf->invert_y) : scale_axis(ay, &ry, scr.h, cf->invert_y);
    was_down = down;
    on_touch(x, y, down);
}

static void read_touch(void)
{
    struct input_event ev[64];
    for (;;) {
        ssize_t n = read(tfd, ev, sizeof ev);
        if (n <= 0) {
            if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
            close(tfd); /* unplugged: look for it again later */
            tfd = -1;
            down = false;
            report();
            return;
        }
        for (size_t i = 0; i < (size_t)n / sizeof *ev; i++) {
            int c = ev[i].code, v = ev[i].value;
            if (ev[i].type == EV_SYN && c == SYN_REPORT) report();
            else if (ev[i].type == EV_KEY && c == BTN_TOUCH && !use_mt) down = v != 0;
            else if (ev[i].type == EV_ABS && !use_mt) {
                if (c == ABS_X) ax = v;
                else if (c == ABS_Y) ay = v;
            }
            else if (ev[i].type == EV_ABS) {
                if (c == ABS_MT_SLOT) slot_ok = v == 0;
                else if (!slot_ok) continue;
                else if (c == ABS_MT_TRACKING_ID) down = v >= 0;
                else if (c == ABS_MT_POSITION_X) ax = v;
                else if (c == ABS_MT_POSITION_Y) ay = v;
            }
        }
    }
}

/* -- helper programs ------------------------------------------------------- */

static struct { pid_t pid; int fd; char *out; size_t len, cap; unsigned t0, limit; enough_cb enough; run_cb done; } run = {.fd = -1};

bool plat_run(const char *const argv[], const char *input, unsigned limit_ms, enough_cb enough, run_cb done)
{
    int in[2], out[2];
    if (run.pid) return false;
    if (pipe2(in, O_CLOEXEC)) return false;
    if (pipe2(out, O_CLOEXEC)) { close(in[0]); close(in[1]); return false; }
    /* The input is a line at most, so it fits in the pipe and can be written before anyone reads */
    if (input && write(in[1], input, strlen(input)) < 0) {}
    pid_t pid = fork();
    if (pid == 0) {
        dup2(in[0], 0);
        dup2(out[1], 1);
        dup2(out[1], 2);
        signal(SIGPIPE, SIG_DFL);
        setenv("LC_ALL", "C.UTF-8", 1); /* messages in English, names left as they are */
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    close(in[0]);
    close(in[1]);
    close(out[1]);
    if (pid < 0) { close(out[0]); return false; }
    fcntl(out[0], F_SETFL, O_NONBLOCK);
    run.pid = pid;
    run.fd = out[0];
    run.len = 0;
    run.t0 = plat_ms();
    run.limit = limit_ms;
    run.enough = enough;
    run.done = done;
    return true;
}

static int run_end(bool kill_it)
{
    int st = 0;
    if (kill_it) kill(run.pid, SIGKILL);
    while (waitpid(run.pid, &st, 0) < 0 && errno == EINTR) {}
    close(run.fd);
    run.fd = -1;
    run.pid = 0;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

void plat_run_stop(void)
{
    if (!run.pid) return;
    run_end(true);
    free(run.out);
    run.out = NULL;
    run.cap = 0;
}

static void run_service(void)
{
    bool over = false, late = plat_ms() - run.t0 >= run.limit;
    while (!over) {
        if (run.cap < run.len + 2048) {
            char *q = run.cap < 262144 ? realloc(run.out, run.cap + 8192) : NULL;
            if (!q) { late = true; break; }
            run.out = q;
            run.cap += 8192;
        }
        ssize_t n = read(run.fd, run.out + run.len, run.cap - run.len - 1);
        if (n > 0) run.len += (size_t)n;
        else if (n < 0 && (errno == EAGAIN || errno == EINTR)) break;
        else over = true;
    }
    bool enough = false;
    if (!over && run.enough && run.len) { run.out[run.len] = 0; enough = run.enough(run.out); }
    if (!over && !late && !enough) return;
    int st = run_end(!over);
    /* done may start the next program, so let go of this one first */
    char *out = run.out;
    if (out) out[run.len] = 0;
    run.out = NULL;
    run.cap = 0;
    char none[1] = "";
    run.done(over ? st : enough ? PLAT_ENOUGH : PLAT_TIMEOUT, out ? out : none);
    free(out);
}

/* -- display -------------------------------------------------------------- */

static bool write_file(const char *path, const char *text)
{
    int f = open(path, O_WRONLY | O_CLOEXEC);
    if (f < 0) return false;
    bool ok = write(f, text, strlen(text)) > 0;
    close(f);
    return ok;
}

void plat_blank(bool off)
{
    if (cf->headless) return;
    if (off) memset(map, 0, map_len);
    ioctl(fb, FBIOBLANK, off ? FB_BLANK_POWERDOWN : FB_BLANK_UNBLANK);
    if (!strcmp(cf->backlight, "none")) return;
    DIR *d = opendir("/sys/class/backlight");
    if (!d) return;
    for (struct dirent *e; (e = readdir(d));) {
        if (e->d_name[0] == '.' || (strcmp(cf->backlight, "auto") && strcmp(cf->backlight, e->d_name))) continue;
        char p[320];
        snprintf(p, sizeof p, "/sys/class/backlight/%s/bl_power", e->d_name);
        write_file(p, off ? "4" : "0");
    }
    closedir(d);
}

void plat_flush(int x, int y, int w, int h, const uint8_t *px, int stride)
{
    if (cf->headless) { headless_flush(x, y, w, h, px, stride); return; }
    int bpp = scr.rgb565 ? 2 : 4;
    uint8_t *dst = map + (size_t)(y + (int)vi.yoffset) * fi.line_length + (size_t)(x + (int)vi.xoffset) * (size_t)bpp;
    for (int r = 0; r < h; r++, dst += fi.line_length, px += stride) {
        if (!scr.swap_rb || bpp == 2) { memcpy(dst, px, (size_t)(w * bpp)); continue; }
        for (int i = 0; i < w; i++) {
            uint32_t p = ((const uint32_t *)(const void *)px)[i];
            ((uint32_t *)(void *)dst)[i] = (p & 0xFF00FF00u) | (p >> 16 & 0xFF) | (p & 0xFF) << 16;
        }
    }
}

static const char *open_fb(void)
{
    fb = open(cf->framebuffer, O_RDWR | O_CLOEXEC);
    if (fb < 0) {
        snprintf(err, sizeof err, "can't open %s: %s%s", cf->framebuffer, strerror(errno),
                 errno == EACCES ? " (is this user in the 'video' group?)" : "");
        return err;
    }
    if (ioctl(fb, FBIOGET_VSCREENINFO, &vi) || ioctl(fb, FBIOGET_FSCREENINFO, &fi)) {
        snprintf(err, sizeof err, "%s is not a framebuffer: %s", cf->framebuffer, strerror(errno));
        return err;
    }
    if (vi.bits_per_pixel != 16 && vi.bits_per_pixel != 32) {
        snprintf(err, sizeof err, "%s uses %u bits per pixel; only 16 and 32 work", cf->framebuffer, vi.bits_per_pixel);
        return err;
    }
    map_len = fi.smem_len ? fi.smem_len : fi.line_length * vi.yres_virtual;
    map = mmap(NULL, map_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    if (map == MAP_FAILED) {
        snprintf(err, sizeof err, "can't map %s: %s", cf->framebuffer, strerror(errno));
        return err;
    }
    scr = (screen_t){(int)vi.xres, (int)vi.yres, vi.bits_per_pixel == 16, vi.red.offset == 0};
    /* Stop the text console from drawing over us, if we were given one */
    graphics_mode = isatty(0) && ioctl(0, KDSETMODE, KD_GRAPHICS) == 0;
    ioctl(fb, FBIOBLANK, FB_BLANK_UNBLANK);
    memset(map, 0, map_len);
    return NULL;
}

const char *plat_init(const conf_t *c, screen_t *s, touch_cb cb)
{
    cf = c;
    on_touch = cb;
    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa = {.sa_handler = on_signal}; /* no SA_RESTART: poll() must wake up */
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    if (c->headless) {
        scr = (screen_t){c->win_w, c->win_h, false, false};
        headless_init(&scr, cb);
    }
    else {
        const char *e = open_fb();
        if (e) return e;
        find_touch();
        if (tfd < 0) fprintf(stderr, "ssk-screen: no touch screen found yet; still looking\n");
    }
    *s = scr;
    return NULL;
}

void plat_wait(int sock, bool want_write, int ms)
{
    struct pollfd p[3] = {{.fd = sock, .events = (short)(POLLIN | (want_write ? POLLOUT : 0))}, {.fd = -1, .events = POLLIN},
                          {.fd = run.fd, .events = POLLIN}};
    if (run.pid) {
        unsigned spent = plat_ms() - run.t0;
        int left = spent < run.limit ? (int)(run.limit - spent) : 0;
        if (ms < 0 || left < ms) ms = left;
    }
    if (cf->headless) {
        int limit = headless_timeout();
        if (limit >= 0 && (ms < 0 || limit < ms)) ms = limit;
        p[1].fd = headless_fd();
    }
    else {
        if (tfd < 0) {
            unsigned since = plat_ms() - t_scan;
            if (since >= 3000) { find_touch(); since = 0; }
            if (tfd < 0 && (ms < 0 || (int)(3000 - since) < ms)) ms = (int)(3000 - since);
        }
        p[1].fd = tfd;
    }
    int n = poll(p, 3, ms);
    if (cf->headless) headless_step(n > 0 && p[1].revents);
    else if (n > 0 && p[1].revents) read_touch();
    if (run.pid && ((n > 0 && p[2].revents) || plat_ms() - run.t0 >= run.limit)) run_service();
}

void plat_close(void)
{
    plat_run_stop();
    if (cf->headless) return;
    if (map && map != MAP_FAILED) memset(map, 0, map_len);
    if (graphics_mode) ioctl(0, KDSETMODE, KD_TEXT);
}
