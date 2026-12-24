#include "ui_macros.h"
#include <string.h>
#include "mr.h"
#include "ui.h"

static const conf_t *cf;
static const model_t *m;
static obj *rack, *state_l, *button_o[MAX_MACROS];
static int running = -1;
static bool built;

static void run(int i)
{
    running = i;
    mr_gcode(cf->macro[i].gcode);
    ui_update();
}

static void on_yes(lv_event_t *e) { close_box(); run((int)arg(e)); }

static void on_macro(lv_event_t *e)
{
    int i = (int)arg(e);
    if (mr_pending()) { ui_toast("Wait for the last command to finish"); return; }
    if (!model_printing(m)) { run(i); return; }
    char title[64];
    lv_snprintf(title, sizeof title, "Run %s?", cf->macro[i].label);
    open_box(title, m->print == PR_PAUSED ? "A print is paused. Moving or changing heat can ruin it."
                                          : "A print is running. Moving or changing heat can ruin it.", 480);
    obj *r = box_row();
    row_button(r, "Don't run", C_DOWN, on_close, 0);
    row_button(r, "Run", C_INK, on_yes, i);
}

void macros_build(obj *p, const conf_t *c, const model_t *model)
{
    cf = c;
    m = model;
    rack = flex(p, LV_FLEX_FLOW_ROW_WRAP, 10);
    lv_obj_set_width(rack, lv_pct(100));
    grow(rack, 1);
    lv_obj_add_flag(rack, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(rack, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_scroll_dir(rack, LV_DIR_VER);
    state_l = label(p, f_text, C_DIM, "");
    lv_obj_set_size(state_l, lv_pct(100), lv_font_get_line_height(f_text));
    lv_label_set_long_mode(state_l, LV_LABEL_LONG_MODE_DOTS);
}

/* The sizes are only known once the page is on the screen */
static void build_buttons(void)
{
    built = true;
    lv_obj_update_layout(rack);
    int per = tall ? 2 : 3, fit = tall ? 6 : 4, gap = u(10), rows = (cf->n_macros + per - 1) / per;
    int w = (lv_obj_get_content_width(rack) - gap * (per - 1)) / per;
    int h = (lv_obj_get_content_height(rack) - gap * (fit - 1)) / fit;
    /* Leave part of the next row in view, so it is clear that there is more */
    if (rows > fit) h = h * 9 / 10;
    for (int i = 0; i < cf->n_macros; i++) {
        obj *b = button_o[i] = button(rack, cf->macro[i].label, C_PANEL, on_macro, i);
        lv_obj_set_size(b, w, h);
        if (strlen(cf->macro[i].label) > 24) lv_obj_set_style_text_font(lv_obj_get_child(b, 0), f_small, 0);
    }
}

void macros_update(bool visible)
{
    bool busy = mr_pending() > 0;
    if (!busy) running = -1;
    if (!visible) return;
    if (!built) build_buttons();
    for (int i = 0; i < cf->n_macros; i++) {
        bg(button_o[i], i == running ? C_DOWN : C_PANEL);
        ink(lv_obj_get_child(button_o[i], 0), busy && i != running ? C_OFF : C_INK);
    }
    if (running >= 0) setf(state_l, "Running %s", cf->macro[running].label);
    else set(state_l, busy ? "The printer is busy with the last command" : "");
}
