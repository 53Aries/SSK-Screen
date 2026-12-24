/* What differs between a printer's framebuffer, a desktop window and a test run. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "conf.h"

typedef struct {
    int w, h;       /* of the panel, before rotation */
    bool rgb565;    /* else XRGB8888 */
    bool swap_rb;
} screen_t;

/* Called for every change, so a tap is never lost between two frames */
typedef void (*touch_cb)(int x, int y, bool down);

const char *plat_init(const conf_t *c, screen_t *s, touch_cb cb); /* NULL or an error message */
void plat_flush(int x, int y, int w, int h, const uint8_t *px, int stride);
void plat_blank(bool off);
/* Sleep until the socket or the touch screen has something, or for ms (-1 = no limit) */
void plat_wait(int sock, bool want_write, int ms);
/* Runs a program (argv ends with NULL) without waiting for it, one at a time. done gets its exit status and
   everything it printed; it is called from plat_wait(). False if one is already running.
   enough (may be NULL) sees the output so far, and can end the program early by returning true. */
#define PLAT_TIMEOUT (-2)
#define PLAT_ENOUGH (-3)
typedef void (*run_cb)(int status, char *out);
typedef bool (*enough_cb)(const char *out);
bool plat_run(const char *const argv[], const char *input, unsigned limit_ms, enough_cb enough, run_cb done);
void plat_run_stop(void); /* done will not be called */
static inline void plat_wipe(void *p, size_t n) { for (volatile char *c = p; n--;) *c++ = 0; }

unsigned plat_ms(void);
bool plat_quit(void);
void plat_close(void);
