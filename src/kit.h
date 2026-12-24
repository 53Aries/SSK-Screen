/* Building blocks for everything that is drawn: colours, fonts, labels, buttons and the dialog box. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl/lvgl.h"

/* The only strong colours on the screen are filament, heat and trouble */
#define C_BG    0x1A1B1C
#define C_PANEL 0x2B2D2F
#define C_DOWN  0x43474A
#define C_INK   0xF3F1ED
#define C_DIM   0xA4A7AA
#define C_OFF   0x6B6F73
#define C_HOT   0xFF8F52
#define C_STOP  0xC43A2F

#define I_PRINTER "\xEE\xAC\x8E"
#define I_MOVE    "\xEF\x88\xAF"
#define I_STOP    "\xEE\xB3\x86"
#define I_HOME    "\xEE\xAB\x81"
#define I_UP      "\xEE\xA8\xA5"
#define I_DOWN    "\xEE\xA8\x96"
#define I_LEFT    "\xEE\xA8\x99"
#define I_RIGHT   "\xEE\xA8\x9F"
#define I_BACK    "\xEE\xA8\xAD"
#define I_SPOOL   "\xEE\xAA\x90"
#define I_FOLDER  "\xEE\xAA\xAD"
#define I_WIFI    "\xEE\xAD\x92"
#define I_REFRESH "\xEE\xAC\x93"
#define I_MACRO   "\xEE\xAF\xAF"
#define I_TOOL    "\xEE\xAD\x80"
#define I_SHIFT   "\xEE\xB7\x9D"

typedef lv_obj_t obj;
extern int W, H;      /* the screen */
extern bool tall;
extern float S;       /* 1 on an 800x480 screen */
extern const lv_font_t *f_small, *f_text, *f_big, *f_num;
extern obj *veil, *box; /* the dialog */
extern int box_id;    /* changes whenever the dialog opens or closes */

int u(float px);
void set(obj *l, const char *text);
void setf(obj *l, const char *fmt, ...);
void bg(obj *o, uint32_t c);
void ink(obj *o, uint32_t c);
void show(obj *o, bool on);
obj *plain(obj *parent);
obj *flex(obj *parent, lv_flex_flow_t flow, int gap);
obj *panel(obj *parent, uint32_t color);
obj *label(obj *parent, const lv_font_t *f, uint32_t color, const char *text);
obj *tile_line(obj *parent, const lv_font_t *f, uint32_t color); /* one centred line, cut off if too long */
obj *button(obj *parent, const char *text, uint32_t color, lv_event_cb_t cb, intptr_t arg);
void grow(obj *o, int n);
intptr_t arg(lv_event_t *e);
void close_box(void);
void on_close(lv_event_t *e);
void open_box(const char *title, const char *text, int w);
obj *box_row(void);
obj *row_button(obj *row, const char *text, uint32_t color, lv_event_cb_t cb, intptr_t a);
