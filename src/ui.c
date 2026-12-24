#include "ui.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl/lvgl.h"
#include "mr.h"
#include "net.h"
#include "files.h"
#include "kit.h"
#include "ui_list.h"
#include "ui_macros.h"
#include "ui_tools.h"

static const conf_t *cf;
static const model_t *m;

static obj *pages[P_LIST + 1], *tabs[P_LIST]; /* the list has no tab, nor do the macros if there are none; Tools may be hidden */
static int page;

static heater_t heaters[MAX_HEATERS];
static int n_heaters = -1;
static struct { obj *tile, *title, *now, *set; } heat[MAX_HEATERS];
static obj *heat_box, *idle_box, *job_box, *state_l, *file_l, *job_l, *bar, *bar_fill, *reason_l, *pause_b, *pause_l, *unlock_b;
static obj *pos_l, *step_b[4];
static int step = 2;
static const float steps[4] = {0.1f, 1, 10, 50};

static obj *rack, *path_box, *path_fill, *mmu_title;
static struct { obj *tile, *spool, *name, *sub; } gate_w[MAX_GATES + 1]; /* the last one is the bypass */
static int built_gates = -1, sel = TG_UNKNOWN;
static bool built_bypass;
static obj *act_b[8], *gcode_row;

static obj *cover, *cover_t, *cover_m, *cover_b, *cover_w; /* no printer to control */
static obj *toast_o, *toast_l;
static lv_timer_t *toast_t;

static void toast_hide(lv_timer_t *t) { show(toast_o, false); lv_timer_pause(t); }

void ui_toast(const char *text)
{
    /* The printer page is about to show this one, with the way to fix it */
    if (model_printing(m) && !strncmp(text, "MMU issue detected. ", 20)) return;
    set(toast_l, text);
    show(toast_o, true);
    lv_timer_reset(toast_t);
    lv_timer_resume(toast_t);
}

static void gcodef(const char *fmt, ...)
{
    char t[300];
    va_list a;
    va_start(a, fmt);
    vsnprintf(t, sizeof t, fmt, a);
    va_end(a);
    mr_gcode(t);
}

/* -- dialogs ---------------------------------------------------------------- */

/* Temperature keypad */
static heater_t kp_heater;
static int kp_value;
static bool kp_fresh;
static obj *kp_l;

static void kp_apply(int t)
{
    char g[160];
    heater_script(&kp_heater, t, g, sizeof g);
    mr_gcode(g);
    close_box();
}

static void on_key(lv_event_t *e)
{
    int k = (int)arg(e);
    if (k == 'k') { kp_apply(kp_value); return; }
    if (k == 'o') { kp_apply(0); return; }
    if (k == '<') kp_value = kp_fresh ? 0 : kp_value / 10;
    else {
        int v = (kp_fresh ? 0 : kp_value) * 10 + k;
        if (v <= 999) kp_value = v;
    }
    kp_fresh = false;
    setf(kp_l, "%d\xC2\xB0", kp_value);
}

void ui_keypad(const heater_t *h)
{
    kp_heater = *h;
    if (kp_heater.kind == HEAT_SENSOR) { ui_toast("This printer has no chamber heater to set"); return; }
    if (kp_heater.kind == HEAT_MMU && !m->mmu.enabled) { ui_toast("The MMU is turned off"); return; }
    kp_value = (int)lroundf(kp_heater.target);
    kp_fresh = true;
    open_box(NULL, NULL, 380);
    obj *head = flex(box, LV_FLEX_FLOW_ROW, 8);
    lv_obj_set_size(head, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    setf(label(head, f_text, C_DIM, ""), "%s temperature", kp_heater.title);
    kp_l = label(head, f_num, C_INK, "");
    setf(kp_l, "%d\xC2\xB0", kp_value);
    static const char *const keys[4][3] = {{"1", "2", "3"}, {"4", "5", "6"}, {"7", "8", "9"}, {I_BACK, "0", "Off"}};
    int avail = H - u(24) - u(12) * 2 - lv_font_get_line_height(f_num) - u(8) * 5;
    int kh = avail / 5 < u(58) ? avail / 5 : u(58);
    for (int r = 0; r < 4; r++) {
        obj *row = box_row();
        lv_obj_set_height(row, kh);
        for (int c = 0; c < 3; c++) {
            const char *t = keys[r][c];
            obj *b = row_button(row, t, C_DOWN, on_key, r < 3 ? t[0] - '0' : c == 0 ? '<' : c == 1 ? 0 : 'o');
            lv_obj_set_style_text_font(lv_obj_get_child(b, 0), f_big, 0);
            lv_obj_set_style_bg_color(b, lv_color_hex(0x5A5F63), LV_STATE_PRESSED);
        }
    }
    obj *row = box_row();
    lv_obj_set_height(row, kh);
    row_button(row, "Cancel", C_DOWN, on_close, 0);
    row_button(row, "Set", C_INK, on_key, 'k');
}

static void on_heat(lv_event_t *e) { ui_keypad(&heaters[arg(e)]); }

static void on_cancel_yes(lv_event_t *e) { (void)e; close_box(); mr_call("printer.print.cancel", NULL); }

static void on_cancel(lv_event_t *e)
{
    (void)e;
    open_box("Cancel this print?", "It can't be continued afterwards.", 440);
    obj *r = box_row();
    row_button(r, "Keep printing", C_DOWN, on_close, 0);
    row_button(r, "Cancel print", C_STOP, on_cancel_yes, 0);
}

static void run_mmu(mmu_cmd_t cmd, int g)
{
    const char *why = cmd <= CMD_CHECK_GATE && mr_pending() ? "Wait for the last command to finish" : mmu_blocked(m, cmd, g);
    if (why) { ui_toast(why); return; }
    char t[160];
    mmu_script(m, cmd, g, t, sizeof t);
    mr_gcode(t);
}

static void on_recover_pick(lv_event_t *e) { close_box(); run_mmu((mmu_cmd_t)arg(e), sel); }

static void on_recover(lv_event_t *e)
{
    (void)e;
    if (!m->mmu.enabled) {
        open_box("The MMU is turned off", NULL, 440);
        obj *r = box_row();
        row_button(r, "Close", C_DOWN, on_close, 0);
        row_button(r, "Turn on", C_INK, on_recover_pick, CMD_MMU_ENABLE);
        return;
    }
    open_box("Where is the filament?", "Use this when the MMU has lost track. Nothing is loaded or unloaded.", 520);
    obj *r = box_row();
    row_button(r, "Check the sensors", C_INK, on_recover_pick, CMD_RECOVER);
    r = box_row();
    row_button(r, "In the toolhead", C_DOWN, on_recover_pick, CMD_SET_LOADED);
    row_button(r, "Back in its gate", C_DOWN, on_recover_pick, CMD_SET_UNLOADED);
    r = box_row();
    row_button(r, "Home the MMU", C_DOWN, on_recover_pick, CMD_MMU_HOME);
    row_button(r, "Close", C_DOWN, on_close, 0);
}

/* -- printer page ----------------------------------------------------------- */

static void on_pause(lv_event_t *e)
{
    (void)e;
    if (m->print == PR_PAUSED && m->mmu.present && !mmu_idle(m)) ui_toast("The MMU is busy");
    else mr_call(m->print == PR_PAUSED ? "printer.print.resume" : "printer.print.pause", NULL);
}

static void on_files(lv_event_t *e) { (void)e; ui_go(P_LIST); list_open_files(); }
static void on_wifi(lv_event_t *e) { (void)e; ui_go(P_LIST); list_open_wifi(); }
static void on_unlock(lv_event_t *e) { (void)e; run_mmu(CMD_UNLOCK, sel); }

static void mark(obj *tile, bool on)
{
    int ring = on ? u(3) : 0;
    if (lv_obj_get_style_outline_width(tile, 0) != ring) lv_obj_set_style_outline_width(tile, ring, 0);
}

/* An outline drawn inwards: unlike a border it doesn't push the contents around */
static void markable(obj *tile)
{
    lv_obj_set_style_outline_color(tile, lv_color_hex(C_INK), 0);
    lv_obj_set_style_outline_pad(tile, -u(3), 0);
}

/* One tile per heater the printer turns out to have */
static void build_heaters(void)
{
    lv_obj_clean(heat_box);
    int per = tall && n_heaters > 3 ? (n_heaters + 1) / 2 : n_heaters;
    const lv_font_t *big = per < 5 ? f_num : f_num == &font_num_60 ? &font_num_44 : f_big;
    const lv_font_t *small = per < 5 ? f_text : f_small;
    obj *row = NULL;
    for (int i = 0; i < n_heaters; i++) {
        if (i % per == 0) {
            row = flex(heat_box, LV_FLEX_FLOW_ROW, 10);
            lv_obj_set_width(row, lv_pct(100));
            grow(row, 1);
        }
        obj *t = heat[i].tile = button(row, NULL, C_PANEL, on_heat, i);
        markable(t);
        lv_obj_set_height(t, lv_pct(100));
        grow(t, 1);
        lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(t, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(t, u(4), 0);
        heat[i].title = tile_line(t, small, C_DIM);
        heat[i].now = tile_line(t, big, C_INK);
        heat[i].set = tile_line(t, small, C_DIM);
    }
}

static void build_printer(obj *p)
{
    heat_box = flex(p, LV_FLEX_FLOW_COLUMN, 10);
    lv_obj_set_width(heat_box, lv_pct(100));
    grow(heat_box, 5);

    idle_box = flex(p, LV_FLEX_FLOW_COLUMN, 10);
    lv_obj_set_width(idle_box, lv_pct(100));
    grow(idle_box, 4);
    obj *row = flex(idle_box, LV_FLEX_FLOW_ROW, 10);
    lv_obj_set_width(row, lv_pct(100));
    grow(row, 1);
    grow(row_button(row, "Print a file", C_INK, on_files, 0), 3);
    row_button(row, "Wi-Fi", C_PANEL, on_wifi, 0);
    state_l = label(idle_box, f_text, C_DIM, "");
    lv_obj_set_width(state_l, lv_pct(100));
    lv_label_set_long_mode(state_l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(state_l, lv_font_get_line_height(f_text));

    job_box = flex(p, LV_FLEX_FLOW_COLUMN, 8);
    lv_obj_set_width(job_box, lv_pct(100));
    grow(job_box, 6);
    file_l = label(job_box, f_big, C_INK, "");
    lv_obj_set_width(file_l, lv_pct(100));
    lv_obj_set_height(file_l, lv_font_get_line_height(f_big));
    lv_label_set_long_mode(file_l, LV_LABEL_LONG_MODE_DOTS);
    bar = panel(job_box, C_PANEL);
    lv_obj_set_size(bar, lv_pct(100), u(14));
    bar_fill = panel(bar, C_INK);
    lv_obj_set_size(bar_fill, 0, lv_pct(100));
    job_l = label(job_box, f_text, C_DIM, "");
    reason_l = label(job_box, f_text, C_HOT, "");
    lv_obj_set_width(reason_l, lv_pct(100));
    grow(reason_l, 1);
    row = flex(job_box, LV_FLEX_FLOW_ROW, 10);
    lv_obj_set_size(row, lv_pct(100), u(64));
    unlock_b = row_button(row, "Unlock", C_INK, on_unlock, 0);
    pause_b = row_button(row, "Pause", C_PANEL, on_pause, 0);
    pause_l = lv_obj_get_child(pause_b, 0);
    row_button(row, "Cancel print", C_PANEL, on_cancel, 0);
}

void show_heat(const heater_t *h, obj *now, obj *set_to)
{
    setf(now, "%d\xC2\xB0", (int)lroundf(h->now));
    ink(now, h->target > 0 || h->now > 50 ? C_HOT : C_INK);
    if (h->target > 0) setf(set_to, "Set to %d\xC2\xB0", (int)lroundf(h->target));
    else set(set_to, h->kind == HEAT_SENSOR ? "No heater" : h->now > 50 ? "Off, still hot" : "Off");
}

static void update_printer(void)
{
    int n = model_heaters(m, heaters);
    if (n != n_heaters) { n_heaters = n; build_heaters(); }
    for (int i = 0; i < n; i++) {
        heater_t *h = &heaters[i];
        tool_title(h);
        set(heat[i].title, h->title);
        show_heat(h, heat[i].now, heat[i].set);
        mark(heat[i].tile, m->n_tools == 2 && h->kind == HEAT_NOZZLE && h->unit == m->active);
    }
    bool job = model_printing(m);
    show(idle_box, !job);
    show(job_box, job);
    if (!job) {
        if (lv_obj_get_style_flex_grow(heat_box, 0) != 5) grow(heat_box, 5);
        const char *how = m->print == PR_COMPLETE ? "Finished" : m->print == PR_CANCELLED ? "Cancelled"
                        : m->print == PR_ERROR ? "Stopped with an error" : NULL;
        if (how && *m->file) setf(state_l, "%s: %s", how, m->file);
        else set(state_l, "Ready");
        return;
    }
    set(file_l, m->file);
    int pct = (int)(m->progress * 100);
    if (lv_obj_get_style_width(bar_fill, 0) != lv_pct(pct)) lv_obj_set_width(bar_fill, lv_pct(pct));
    char left[40] = "", spent[40];
    say_duration(spent, sizeof spent, m->print_time);
    if (m->progress > 0.03f && m->print_time > 120) say_duration(left, sizeof left, m->print_time / m->progress * (1 - m->progress));
    setf(job_l, *left ? "%d%%  \xC2\xB7  %s so far  \xC2\xB7  about %s left" : "%d%%  \xC2\xB7  %s so far", pct, spent, left);

    const mmu_t *mu = &m->mmu;
    bool stuck = mu->present && mu->paused;
    if (stuck && *mu->hint) setf(reason_l, "%s\nTo fix: %s", mu->reason, mu->hint);
    else set(reason_l, stuck ? (*mu->reason ? mu->reason : "The MMU paused the print") : m->print == PR_PAUSED ? "Paused" : "");
    /* Happy Hare explains what to do; make room for all of it */
    int share = !stuck ? 5 : tall ? 4 : 3;
    if (lv_obj_get_style_flex_grow(heat_box, 0) != share) grow(heat_box, share);
    const lv_font_t *f = strlen(lv_label_get_text(reason_l)) > 200 ? f_small : f_text;
    if (lv_obj_get_style_text_font(reason_l, 0) != f) lv_obj_set_style_text_font(reason_l, f, 0);
    show(unlock_b, stuck && mu->locked);
    set(pause_l, m->print == PR_PAUSED ? "Resume" : "Pause");
}

/* -- move page -------------------------------------------------------------- */

static bool may_move(void)
{
    if (m->print != PR_PRINTING) return true;
    ui_toast("Pause the print first");
    return false;
}

static void on_jog(lv_event_t *e)
{
    int k = (int)arg(e), axis = k >> 1;
    float d = steps[step] * (k & 1 ? -1 : 1);
    if (!may_move()) return;
    if (!strchr(m->homed, "xyz"[axis])) { ui_toast("Home the printer first"); return; }
    /* Saved and restored so a paused print keeps its own positioning mode */
    gcodef("SAVE_GCODE_STATE NAME=_ssk_screen\nG91\nG1 %c%.1f F%d\nRESTORE_GCODE_STATE NAME=_ssk_screen",
           "XYZ"[axis], (double)d, axis == 2 ? 600 : 6000);
}

static void on_home(lv_event_t *e)
{
    static const char *const how[] = {"G28", "G28 X Y", "G28 Z"};
    if (m->print == PR_PAUSED) ui_toast("Homing would ruin the paused print");
    else if (may_move()) mr_gcode(how[arg(e)]);
}

static void on_motors(lv_event_t *e)
{
    (void)e;
    if (model_printing(m)) ui_toast("Not during a print");
    else mr_gcode("M84");
}

static void on_step(lv_event_t *e)
{
    step = (int)arg(e);
    for (int i = 0; i < 4; i++) {
        bg(step_b[i], i == step ? C_INK : C_PANEL);
        ink(lv_obj_get_child(step_b[i], 0), i == step ? C_BG : C_INK);
    }
}

static void build_move(obj *p)
{
    obj *top = flex(p, LV_FLEX_FLOW_ROW, 10);
    lv_obj_set_width(top, lv_pct(100));
    grow(top, 1);
    static const struct { const char *t; int k; } pad[3][3] = {
        {{NULL, 0}, {I_UP " Y", 2}, {NULL, 0}},
        {{I_LEFT " X", 1}, {I_HOME, -1}, {"X " I_RIGHT, 0}},
        {{NULL, 0}, {I_DOWN " Y", 3}, {NULL, 0}}};
    obj *xy = flex(top, LV_FLEX_FLOW_COLUMN, 8);
    lv_obj_set_height(xy, lv_pct(100));
    grow(xy, 3);
    for (int r = 0; r < 3; r++) {
        obj *row = flex(xy, LV_FLEX_FLOW_ROW, 8);
        lv_obj_set_width(row, lv_pct(100));
        grow(row, 1);
        for (int c = 0; c < 3; c++) {
            obj *b;
            if (!pad[r][c].t) b = plain(row);
            else if (pad[r][c].k < 0) b = button(row, pad[r][c].t, C_PANEL, on_home, 1);
            else b = button(row, pad[r][c].t, C_PANEL, on_jog, pad[r][c].k);
            if (pad[r][c].t) lv_obj_set_style_text_font(lv_obj_get_child(b, 0), f_big, 0);
            lv_obj_set_height(b, lv_pct(100));
            grow(b, 1);
        }
    }
    obj *z = flex(top, LV_FLEX_FLOW_COLUMN, 8);
    lv_obj_set_height(z, lv_pct(100));
    grow(z, 1);
    static const struct { const char *t; int k; } zs[3] = {{I_UP " Z", 4}, {I_HOME, -1}, {I_DOWN " Z", 5}};
    for (int i = 0; i < 3; i++) {
        obj *b = button(z, zs[i].t, C_PANEL, zs[i].k < 0 ? on_home : on_jog, zs[i].k < 0 ? 2 : zs[i].k);
        lv_obj_set_style_text_font(lv_obj_get_child(b, 0), f_big, 0);
        lv_obj_set_width(b, lv_pct(100));
        grow(b, 1);
    }

    obj *row = flex(p, LV_FLEX_FLOW_ROW, 8);
    lv_obj_set_size(row, lv_pct(100), u(52));
    static const char *const names[] = {"0.1 mm", "1 mm", "10 mm", "50 mm"};
    for (int i = 0; i < 4; i++) step_b[i] = row_button(row, names[i], i == step ? C_INK : C_PANEL, on_step, i);
    row = flex(p, LV_FLEX_FLOW_ROW, 8);
    lv_obj_set_size(row, lv_pct(100), u(52));
    row_button(row, "Home all", C_PANEL, on_home, 0);
    row_button(row, "Motors off", C_PANEL, on_motors, 0);
    tools_pair(p);
    pos_l = label(p, f_text, C_DIM, "");
}

static void update_move(void)
{
    char t[3][24];
    for (int i = 0; i < 3; i++) {
        if (strchr(m->homed, "xyz"[i])) snprintf(t[i], sizeof t[i], "%c %.1f", "XYZ"[i], (double)m->pos[i]);
        else snprintf(t[i], sizeof t[i], "%c not homed", "XYZ"[i]);
    }
    setf(pos_l, "%s    %s    %s", t[0], t[1], t[2]);
}

/* -- filament page ---------------------------------------------------------- */

static int slot(int g) { return g == TG_BYPASS ? MAX_GATES : g; }

static void on_gate(lv_event_t *e) { sel = (int)arg(e); ui_update(); }

static void on_action(lv_event_t *e)
{
    int a = (int)arg(e);
    if (a == 7) { on_recover(e); return; }
    if (a < 5) { run_mmu((mmu_cmd_t)a, sel); return; }
    if (!may_move()) return;
    if (nozzle_cold(m)) {
        char t[80];
        lv_snprintf(t, sizeof t, m->n_tools > 1 ? "Heat the %s nozzle first" : "Heat the nozzle first", tool_label(m->active));
        ui_toast(t);
        return;
    }
    if (mr_pending()) { ui_toast("Wait for the last command to finish"); return; }
    gcodef("SAVE_GCODE_STATE NAME=_ssk_screen\nM83\nG1 E%d F%d\nRESTORE_GCODE_STATE NAME=_ssk_screen",
           a == 5 ? cf->extrude_mm : -cf->extrude_mm, cf->extrude_speed * 60);
}

static void make_gate(int g, int w, int h)
{
    int i = slot(g);
    obj *t = gate_w[i].tile = button(rack, NULL, C_PANEL, on_gate, g);
    lv_obj_set_size(t, w, h);
    markable(t);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(t, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(t, u(7), 0);
    lv_obj_set_style_pad_row(t, u(2), 0);
    gate_w[i].spool = panel(t, C_BG);
    lv_obj_set_width(gate_w[i].spool, lv_pct(100));
    lv_obj_set_style_radius(gate_w[i].spool, u(5), 0);
    lv_obj_set_style_border_color(gate_w[i].spool, lv_color_hex(C_OFF), 0);
    grow(gate_w[i].spool, 1);
    gate_w[i].name = label(gate_w[i].spool, f_big, C_INK, "");
    lv_obj_center(gate_w[i].name);
    gate_w[i].sub = label(t, f_small, C_DIM, "");
    lv_obj_set_width(gate_w[i].sub, lv_pct(100));
    lv_obj_set_height(gate_w[i].sub, lv_font_get_line_height(f_small));
    lv_obj_set_style_text_align(gate_w[i].sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(gate_w[i].sub, LV_LABEL_LONG_MODE_CLIP);
}

static void build_rack(void)
{
    const mmu_t *mu = &m->mmu;
    built_gates = mu->gates;
    built_bypass = mu->bypass;
    lv_obj_clean(rack);
    memset(gate_w, 0, sizeof gate_w);
    lv_obj_update_layout(rack);
    int n = mu->gates + mu->bypass, gap = u(8);
    int per = n <= (tall ? 4 : 6) ? n : tall ? 4 : n <= 8 ? 4 : n <= 10 ? 5 : 6;
    int rows = (n + per - 1) / per, seen = rows > 2 ? 2 : rows;
    int w = (lv_obj_get_content_width(rack) - gap * (per - 1)) / per;
    int h = (lv_obj_get_content_height(rack) - gap * (seen - 1)) / seen;
    /* Leave part of the next row in view, so it is clear that there is more */
    if (rows > 2) h = h * 9 / 10;
    for (int g = 0; g < mu->gates; g++) make_gate(g, w, h);
    if (mu->bypass) make_gate(TG_BYPASS, w, h);
    if (sel == TG_UNKNOWN || sel >= mu->gates) sel = mu->gate == TG_UNKNOWN ? 0 : mu->gate;
}

static void build_filament(obj *p)
{
    mmu_title = label(p, f_text, C_DIM, "");
    lv_obj_set_width(mmu_title, lv_pct(100));
    lv_obj_set_height(mmu_title, lv_font_get_line_height(f_text));
    lv_label_set_long_mode(mmu_title, LV_LABEL_LONG_MODE_DOTS);
    tools_pair(p);
    rack = flex(p, LV_FLEX_FLOW_ROW_WRAP, 8);
    lv_obj_set_width(rack, lv_pct(100));
    grow(rack, 1);
    lv_obj_add_flag(rack, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(rack, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_scroll_dir(rack, LV_DIR_VER);

    path_box = plain(p);
    lv_obj_set_size(path_box, lv_pct(100), u(12) + u(4) + lv_font_get_line_height(f_small));
    obj *track = panel(path_box, C_PANEL);
    lv_obj_set_size(track, lv_pct(100), u(12));
    lv_obj_set_style_border_color(track, lv_color_hex(C_OFF), 0);
    path_fill = panel(track, C_INK);
    lv_obj_set_size(path_fill, 0, lv_pct(100));
    static const struct { const char *t; lv_align_t a; int pct; } marks[] = {
        {"Gate", LV_ALIGN_BOTTOM_LEFT, 0}, {"Bowden tube", LV_ALIGN_BOTTOM_LEFT, 28},
        {"Extruder", LV_ALIGN_BOTTOM_LEFT, 64}, {"Nozzle", LV_ALIGN_BOTTOM_RIGHT, 0}};
    for (int i = 0; i < 4; i++) {
        obj *l = label(path_box, f_small, C_DIM, marks[i].t);
        lv_obj_align(l, marks[i].a, lv_pct(marks[i].pct), 0);
    }

    static const char *const names[8] = {"Load toolhead", "Unload toolhead", "Load spool", "Eject spool", "Check gate",
                                         "Extrude", "Retract", "Recover"};
    static const int order[2][4] = {{0, 1, 5, 6}, {2, 3, 4, 7}};
    for (int r = 0; r < 2; r++) {
        obj *row = flex(p, LV_FLEX_FLOW_ROW, 8);
        lv_obj_set_size(row, lv_pct(100), u(62));
        if (r) gcode_row = row;
        for (int c = 0; c < 4; c++) act_b[order[r][c]] = row_button(row, names[order[r][c]], C_PANEL, on_action, order[r][c]);
    }
}

static int luma(uint32_t c) { return (int)((c >> 16 & 255) * 3 + (c >> 8 & 255) * 6 + (c & 255)) / 10; }

static void gate_tile(int g)
{
    const mmu_t *mu = &m->mmu;
    int i = slot(g);
    if (!gate_w[i].tile) return;
    bool bypass = g == TG_BYPASS, empty = !bypass && mu->status[g] == GATE_EMPTY;
    bool here = mu->gate == g && mu->pos != POS_UNLOADED;
    uint32_t c = bypass || empty ? NO_COLOR : mu->color[g];
    uint32_t face = c == NO_COLOR ? (empty ? C_BG : 0x55595D) : c;
    bg(gate_w[i].spool, face);
    /* Very dark filament needs an edge to be told from the panel */
    int edge = c != NO_COLOR && luma(c) < 60 ? 1 : 0;
    if (lv_obj_get_style_border_width(gate_w[i].spool, 0) != edge) lv_obj_set_style_border_width(gate_w[i].spool, edge, 0);
    mark(gate_w[i].tile, g == sel);
    if (bypass) set(gate_w[i].name, "Bypass");
    else setf(gate_w[i].name, "%d", g);
    ink(gate_w[i].name, empty ? C_OFF : luma(face) > 140 ? C_BG : C_INK);
    if (here) set(gate_w[i].sub, mu->pos == POS_LOADED ? "In toolhead" : "In use");
    else if (bypass) set(gate_w[i].sub, "External");
    else if (empty) set(gate_w[i].sub, "Empty");
    else setf(gate_w[i].sub, "%s%s", mu->material[g][0] ? mu->material[g] : "Filament", mu->status[g] == GATE_UNKNOWN ? " ?" : "");
    ink(gate_w[i].sub, here ? C_INK : C_DIM);
}

static void update_filament(void)
{
    const mmu_t *mu = &m->mmu;
    bool cold = nozzle_cold(m) || m->print == PR_PRINTING || mr_pending();
    for (int a = 5; a <= 6; a++) ink(lv_obj_get_child(act_b[a], 0), cold ? C_OFF : C_INK);
    show(rack, mu->present);
    show(path_box, mu->present);
    show(gcode_row, mu->present);
    show(act_b[0], mu->present);
    show(act_b[1], mu->present);
    /* LVGL leaves a gap for hidden buttons that come first */
    if ((lv_obj_get_index(act_b[0]) == 0) != mu->present) for (int a = 0; a < 2; a++) lv_obj_move_to_index(act_b[a], mu->present ? a : 3);
    if (!mu->present) {
        if (m->n_tools > 1 && m->active >= 0) setf(mmu_title, "These buttons move the filament of %s", tool_label(m->active));
        else set(mmu_title, "No MMU found. These buttons move filament with the extruder.");
        return;
    }
    if (built_gates != mu->gates || built_bypass != mu->bypass) build_rack();
    for (int g = 0; g < mu->gates; g++) gate_tile(g);
    gate_tile(TG_BYPASS);

    static int followed = TG_UNKNOWN;
    if (mu->gate != followed) { /* the MMU moved to another gate: follow it */
        followed = mu->gate;
        if (mu->gate != TG_UNKNOWN && sel != mu->gate) { int old = sel; sel = mu->gate; gate_tile(old); gate_tile(sel); }
    }

    char what[48];
    if (mu->gate == TG_BYPASS) snprintf(what, sizeof what, "Bypass");
    else if (mu->gate < 0) snprintf(what, sizeof what, "No gate selected");
    else if (mu->tool >= 0) snprintf(what, sizeof what, "T%d, gate %d", mu->tool, mu->gate);
    else snprintf(what, sizeof what, "Gate %d", mu->gate);
    if (!mu->enabled) set(mmu_title, "The MMU is turned off");
    else if (!mmu_idle(m)) {
        if (mu->bowden >= 0 && mu->bowden <= 100) setf(mmu_title, "%s  \xC2\xB7  %s %d%%", what, mu->action, mu->bowden);
        else setf(mmu_title, "%s  \xC2\xB7  %s", what, mu->action);
    }
    else setf(mmu_title, "%s  \xC2\xB7  %s", what, mu->pos == POS_LOADED ? "loaded in the toolhead"
              : mu->pos == POS_UNLOADED ? "toolhead is empty" : mu->pos == POS_UNKNOWN ? "filament position unknown"
              : "filament is part way, use Recover or Unload");
    ink(mmu_title, mu->pos == POS_UNLOADED || mu->pos == POS_LOADED || !mmu_idle(m) ? C_DIM : C_HOT);

    int pct = mu->pos <= 0 ? 0 : mu->pos == 3 && mu->bowden >= 0 ? 10 + mu->bowden / 2 : (const int[]){0, 6, 10, 35, 60, 66, 70, 76, 84, 92, 100}[mu->pos > 10 ? 10 : mu->pos];
    if (lv_obj_get_style_width(path_fill, 0) != lv_pct(pct)) lv_obj_set_width(path_fill, lv_pct(pct));
    uint32_t c = mu->gate >= 0 && mu->gate < mu->gates && mu->color[mu->gate] != NO_COLOR ? mu->color[mu->gate] : C_INK;
    bg(path_fill, c);
    obj *track = lv_obj_get_parent(path_fill);
    int edge = luma(c) < 60;
    if (lv_obj_get_style_border_width(track, 0) != edge) lv_obj_set_style_border_width(track, edge, 0);

    for (int a = 0; a <= CMD_CHECK_GATE; a++)
        ink(lv_obj_get_child(act_b[a], 0), mr_pending() || mmu_blocked(m, (mmu_cmd_t)a, sel) ? C_OFF : C_INK);
}

/* -- frame ------------------------------------------------------------------ */

void ui_go(int n)
{
    if (page == P_LIST) list_close();
    page = n;
    for (int i = 0; i < P_LIST; i++) {
        bool on = i == n || (i == P_PRINTER && n == P_LIST); /* the list belongs to the Printer page */
        show(pages[i], i == n);
        if (!tabs[i]) continue;
        bg(tabs[i], on ? C_PANEL : C_BG);
        for (int k = 0; k < 2; k++) ink(lv_obj_get_child(tabs[i], k), on ? C_INK : C_DIM);
    }
    show(pages[P_LIST], n == P_LIST);
    ui_update();
}

static void on_tab(lv_event_t *e) { ui_go((int)arg(e)); }
static void on_stop(lv_event_t *e) { (void)e; mr_call("printer.emergency_stop", NULL); }
static void on_restart(lv_event_t *e) { mr_call(arg(e) ? "printer.firmware_restart" : "printer.restart", NULL); }

static obj *rail_button(obj *rail, const char *icon, const char *text, uint32_t color, lv_event_cb_t cb, intptr_t a)
{
    obj *b = button(rail, NULL, color, cb, a);
    lv_obj_set_size(b, tall ? LV_SIZE_CONTENT : lv_pct(100), tall ? lv_pct(100) : LV_SIZE_CONTENT);
    grow(b, 1);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    label(b, f_big, C_INK, icon);
    label(b, f_small, C_INK, text);
    return b;
}

static obj *full(uint32_t color, lv_opa_t opa)
{
    obj *o = plain(lv_layer_top());
    lv_obj_set_size(o, W, H);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    return o;
}

void ui_init(const conf_t *c, const model_t *model)
{
    cf = c;
    m = model;
    W = lv_display_get_horizontal_resolution(NULL);
    H = lv_display_get_vertical_resolution(NULL);
    tall = H > W;
    float a = (float)(tall ? H : W) / 800, b = (float)(tall ? W : H) / 480;
    S = c->scale > 0 ? c->scale : a < b ? a : b;
    if (S < 0.55f) S = 0.55f;
    f_small = S < 0.85f ? &font_small : S < 1.4f ? &font_18 : &font_24;
    f_text = S < 0.85f ? &font_18 : S < 1.25f ? &font_24 : &font_32;
    if (S < 0.7f) f_text = &font_small;
    f_big = S < 0.7f ? &font_18 : S < 0.85f ? &font_24 : &font_32;
    f_num = S < 0.7f ? &font_num_44 : &font_num_60;

    obj *root = lv_screen_active();
    lv_obj_remove_style_all(root);
    lv_obj_set_style_bg_color(root, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(root, tall ? LV_FLEX_FLOW_COLUMN_REVERSE : LV_FLEX_FLOW_ROW);

    obj *rail = flex(root, tall ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN, 6);
    lv_obj_set_size(rail, tall ? lv_pct(100) : u(96), tall ? u(84) : lv_pct(100));
    lv_obj_set_style_pad_all(rail, u(6), 0);
    tabs[0] = rail_button(rail, I_PRINTER, "Printer", C_BG, on_tab, 0);
    tabs[1] = rail_button(rail, I_MOVE, "Move", C_BG, on_tab, 1);
    tabs[P_TOOLS] = rail_button(rail, I_TOOL, "Tools", C_BG, on_tab, P_TOOLS);
    lv_obj_add_flag(tabs[P_TOOLS], LV_OBJ_FLAG_HIDDEN);
    tabs[2] = rail_button(rail, I_SPOOL, "Filament", C_BG, on_tab, 2);
    if (cf->n_macros) tabs[P_MACROS] = rail_button(rail, I_MACRO, "Macros", C_BG, on_tab, P_MACROS);
    rail_button(rail, I_STOP, "Stop", C_STOP, on_stop, 0);

    obj *body = plain(root);
    lv_obj_set_size(body, lv_pct(100), lv_pct(100));
    grow(body, 1);
    for (int i = 0; i <= P_LIST; i++) {
        pages[i] = flex(body, LV_FLEX_FLOW_COLUMN, 10);
        lv_obj_set_size(pages[i], lv_pct(100), lv_pct(100));
        lv_obj_set_style_pad_all(pages[i], u(10), 0);
    }
    tools_build(pages[P_TOOLS], cf, m);
    build_printer(pages[0]);
    build_move(pages[1]);
    build_filament(pages[2]);
    macros_build(pages[P_MACROS], cf, m);
    list_build(pages[P_LIST], m);
    net_init(cf, list_update, ui_toast);

    cover = full(C_BG, LV_OPA_COVER);
    lv_obj_set_flex_flow(cover, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(cover, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(cover, u(24), 0);
    lv_obj_set_style_pad_row(cover, u(14), 0);
    cover_t = label(cover, f_big, C_INK, "");
    cover_m = label(cover, f_text, C_DIM, "");
    lv_obj_set_width(cover_m, lv_pct(100));
    lv_obj_set_style_max_height(cover_m, lv_pct(62), 0);
    lv_obj_set_style_text_align(cover_m, LV_TEXT_ALIGN_CENTER, 0);
    cover_b = flex(cover, LV_FLEX_FLOW_ROW, 10);
    lv_obj_set_size(cover_b, lv_pct(100), u(64));
    row_button(cover_b, "Firmware restart", C_INK, on_restart, 1);
    row_button(cover_b, "Restart Klipper", C_PANEL, on_restart, 0);
    cover_w = button(cover, "Wi-Fi", C_PANEL, on_wifi, 0); /* no network can be the reason for being here */
    lv_obj_set_size(cover_w, u(200), u(58));

    veil = full(0, LV_OPA_60);
    box = panel(veil, C_PANEL);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(box, u(12), 0);
    lv_obj_set_style_pad_row(box, u(8), 0);

    toast_o = panel(lv_layer_top(), C_INK);
    lv_obj_add_flag(toast_o, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_width(toast_o, W - u(32));
    lv_obj_set_height(toast_o, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(toast_o, u(12), 0);
    lv_obj_align(toast_o, LV_ALIGN_TOP_MID, 0, u(12));
    toast_l = label(toast_o, f_text, C_BG, "");
    lv_obj_set_width(toast_l, lv_pct(100));
    lv_obj_set_style_text_align(toast_l, LV_TEXT_ALIGN_CENTER, 0);
    toast_t = lv_timer_create(toast_hide, 5000, NULL);
    lv_timer_pause(toast_t);
    ui_go(0);
}

void ui_update(void)
{
    const char *title = NULL, *text = m->message;
    static char where[200];
    bool buttons = false;
    bool ready = m->link == LINK_UP && m->klippy == K_READY;
    macros_update(page == P_MACROS && ready);
    if (ready) {
        show(tabs[P_TOOLS], tools_paged());
        if (page == P_TOOLS && !tools_paged()) { ui_go(0); return; }
        tools_update(page == P_TOOLS);
    }
    if (m->link == LINK_REFUSED) {
        title = "Moonraker refused the connection";
        text = "Set api_key in ssk-screen.conf, or add this computer to trusted_clients in moonraker.conf.";
    }
    else if (m->link == LINK_DOWN) {
        title = "Looking for the printer";
        snprintf(where, sizeof where, "Moonraker isn't answering at %s:%d", cf->host, cf->port);
        text = where;
    }
    else if (m->klippy == K_SHUTDOWN) { title = "Klipper has stopped"; buttons = true; }
    else if (m->klippy == K_ERROR) { title = "Klipper has a problem"; buttons = true; }
    else if (m->klippy == K_DISCONNECTED) title = "Klipper is not running";
    else if (m->klippy != K_READY) { title = "Klipper is starting"; text = ""; }
    /* Wi-Fi can be set up without a printer */
    if (title && !(page == P_LIST && list_is_wifi())) {
        if (page == P_LIST) { ui_go(0); return; } /* a list of files means nothing now */
        if (!lv_obj_has_flag(veil, LV_OBJ_FLAG_HIDDEN)) close_box();
        set(cover_t, title);
        set(cover_m, text);
        show(cover_b, buttons);
        show(cover_w, !buttons);
        show(cover, true);
        return;
    }
    show(cover, false);
    if (page == P_LIST) { list_update(); return; }
    if (page == 0) update_printer();
    else if (page == 1) update_move();
    else if (page == P_FILAMENT) update_filament();
}

bool ui_wants_attention(void)
{
    static bool paused, stopped;
    bool p = m->mmu.paused, s = m->link == LINK_UP && (m->klippy == K_SHUTDOWN || m->klippy == K_ERROR);
    bool yes = (p && !paused) || (s && !stopped);
    /* Leave the network page too: it is allowed to hide what follows */
    if ((p && !paused) || (s && !stopped && page == P_LIST)) ui_go(0);
    paused = p;
    stopped = s;
    return yes;
}
