#include "kit.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

int W, H, box_id;
bool tall;
float S;
const lv_font_t *f_small, *f_text, *f_big, *f_num;
obj *veil, *box;

int u(float px) { return (int)lroundf(px * S); }

void set(obj *l, const char *text)
{
    if (strcmp(lv_label_get_text(l), text)) lv_label_set_text(l, text);
}

void setf(obj *l, const char *fmt, ...)
{
    char t[300];
    va_list a;
    va_start(a, fmt);
    vsnprintf(t, sizeof t, fmt, a);
    va_end(a);
    set(l, t);
}

/* LVGL redraws on every style call, even one that changes nothing */
void bg(obj *o, uint32_t c)
{
    if (!lv_color_eq(lv_obj_get_style_bg_color(o, 0), lv_color_hex(c))) lv_obj_set_style_bg_color(o, lv_color_hex(c), 0);
}

void ink(obj *o, uint32_t c)
{
    if (!lv_color_eq(lv_obj_get_style_text_color(o, 0), lv_color_hex(c))) lv_obj_set_style_text_color(o, lv_color_hex(c), 0);
}

void show(obj *o, bool on)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == on) {
        if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

obj *plain(obj *parent)
{
    obj *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

obj *flex(obj *parent, lv_flex_flow_t flow, int gap)
{
    obj *o = plain(parent);
    lv_obj_set_flex_flow(o, flow);
    lv_obj_set_style_pad_row(o, u((float)gap), 0);
    lv_obj_set_style_pad_column(o, u((float)gap), 0);
    return o;
}

obj *panel(obj *parent, uint32_t color)
{
    obj *o = plain(parent);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_radius(o, u(8), 0);
    return o;
}

obj *label(obj *parent, const lv_font_t *f, uint32_t color, const char *text)
{
    obj *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    return l;
}

obj *tile_line(obj *parent, const lv_font_t *f, uint32_t color)
{
    obj *l = label(parent, f, color, "");
    lv_obj_set_size(l, lv_pct(96), lv_font_get_line_height(f));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    return l;
}

obj *button(obj *parent, const char *text, uint32_t color, lv_event_cb_t cb, intptr_t arg)
{
    obj *b = panel(parent, color);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(b, lv_color_hex(color == C_INK ? 0xC9C6C0 : color == C_STOP ? 0xE4594D : C_DOWN), LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)arg);
    if (text) {
        obj *l = label(b, f_text, color == C_INK ? C_BG : C_INK, text);
        lv_obj_set_width(l, lv_pct(96));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(l);
    }
    return b;
}

void grow(obj *o, int n) { lv_obj_set_flex_grow(o, (uint8_t)n); }
intptr_t arg(lv_event_t *e) { return (intptr_t)lv_event_get_user_data(e); }

void close_box(void)
{
    box_id++;
    show(veil, false);
    lv_obj_clean(box);
}

void on_close(lv_event_t *e) { (void)e; close_box(); }

void open_box(const char *title, const char *text, int w)
{
    box_id++;
    lv_obj_clean(box);
    int max = W - u(24);
    lv_obj_set_size(box, u((float)w) < max ? u((float)w) : max, LV_SIZE_CONTENT);
    if (title) label(box, f_big, C_INK, title);
    if (text) {
        obj *l = label(box, f_text, C_DIM, text);
        lv_obj_set_width(l, lv_pct(100));
    }
    show(veil, true);
    lv_obj_center(box);
}

obj *box_row(void)
{
    obj *r = flex(box, LV_FLEX_FLOW_ROW, 8);
    lv_obj_set_size(r, lv_pct(100), u(58));
    return r;
}

obj *row_button(obj *row, const char *text, uint32_t color, lv_event_cb_t cb, intptr_t a)
{
    obj *b = button(row, text, color, cb, a);
    lv_obj_set_height(b, lv_pct(100));
    grow(b, 1);
    return b;
}
