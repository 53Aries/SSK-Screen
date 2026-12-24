#include "ui_tools.h"
#include <math.h>
#include "mr.h"
#include "ui.h"

static const conf_t *cf;
static const model_t *m;
static obj *rack;
static struct { obj *title, *now, *set, *pick; } tile[MAX_TOOLS];
static struct { obj *row, *b[2]; } pair[2];
static int n_pairs, built, picking = -1;

bool tools_paged(void) { return m->n_tools > 2; }

const char *tool_label(int t)
{
    static char name[8];
    if (t >= 0 && t < cf->n_tools && *cf->tool[t].label) return cf->tool[t].label;
    lv_snprintf(name, sizeof name, "T%d", t);
    return name;
}

void tool_title(heater_t *h)
{
    if (h->kind == HEAT_NOZZLE && m->n_tools > 1) lv_snprintf(h->title, sizeof h->title, "%s nozzle", tool_label(h->unit));
}

static void on_pick(lv_event_t *e)
{
    int t = (int)arg(e);
    const char *own = t < cf->n_tools ? cf->tool[t].gcode : "";
    /* The print, also when it is only paused, goes on with the tool it had */
    if (model_printing(m)) { ui_toast("Not during a print"); return; }
    if (mr_pending()) { ui_toast("Wait for the last command to finish"); return; }
    if (m->mmu.present && !*own) {
        ui_toast("T0 and T1 are the MMU's own tools here. Add \"tool:\" lines to ssk-screen.conf");
        return;
    }
    char g[8];
    lv_snprintf(g, sizeof g, "T%d", t);
    picking = t;
    /* Also for the tool in use: that makes a tool changer pick it up again */
    mr_gcode(*own ? own : g);
    ui_update();
}

static void on_heat(lv_event_t *e)
{
    heater_t h = model_nozzle(m, (int)arg(e));
    tool_title(&h);
    ui_keypad(&h);
}

void tools_build(obj *page, const conf_t *c, const model_t *model)
{
    cf = c;
    m = model;
    rack = flex(page, LV_FLEX_FLOW_COLUMN, 10);
    lv_obj_set_width(rack, lv_pct(100));
    grow(rack, 1);
}

void tools_pair(obj *page)
{
    obj *row = pair[n_pairs].row = flex(page, LV_FLEX_FLOW_ROW, 8);
    lv_obj_set_size(row, lv_pct(100), u(52));
    lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 2; i++) pair[n_pairs].b[i] = row_button(row, "", C_PANEL, on_pick, i);
    n_pairs++;
}

static void build_tiles(void)
{
    int n = built = m->n_tools, per = tall ? 2 : n <= 4 ? n : (n + 1) / 2;
    bool small = !tall && per > 3;
    lv_obj_clean(rack);
    obj *row = NULL;
    for (int i = 0; i < n; i++) {
        if (i % per == 0) {
            row = flex(rack, LV_FLEX_FLOW_ROW, 10);
            lv_obj_set_width(row, lv_pct(100));
            grow(row, 1);
        }
        obj *t = panel(row, C_PANEL);
        lv_obj_set_height(t, lv_pct(100));
        grow(t, 1);
        lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
        obj *h = button(t, NULL, C_PANEL, on_heat, i);
        lv_obj_set_width(h, lv_pct(100));
        grow(h, 1);
        lv_obj_set_flex_flow(h, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(h, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        tile[i].title = tile_line(h, f_text, C_INK);
        tile[i].now = tile_line(h, small || (tall && n > 6) ? f_big : f_num, C_INK);
        tile[i].set = tile_line(h, small ? f_small : f_text, C_DIM);
        obj *foot = plain(t);
        lv_obj_set_size(foot, lv_pct(100), u(small ? 60 : 64));
        lv_obj_set_style_pad_all(foot, u(6), 0);
        tile[i].pick = button(foot, "", C_DOWN, on_pick, i);
        lv_obj_set_size(tile[i].pick, lv_pct(100), lv_pct(100));
    }
    for (int i = n; i % per; i++) grow(plain(row), 1); /* keep the last row's tiles as wide as the others */
}

static void paint(obj *b, int t, uint32_t idle)
{
    bool busy = picking == t, on = !busy && picking < 0 && m->active == t;
    uint32_t c = on ? C_INK : busy ? C_OFF : idle;
    bg(b, c);
    ink(lv_obj_get_child(b, 0), on ? C_BG : (mr_pending() || model_printing(m)) && !busy ? C_OFF : C_INK);
}

void tools_update(bool visible)
{
    if (!mr_pending()) picking = -1;
    bool two = m->n_tools == 2;
    for (int i = 0; i < n_pairs; i++) {
        /* The second one is on the Filament page, where an MMU needs the room */
        show(pair[i].row, two && !(i && m->mmu.present));
        for (int t = 0; two && t < 2; t++) {
            setf(lv_obj_get_child(pair[i].b[t], 0), picking == t ? "Switching to %s" : picking < 0 && m->active == t ? "%s in use" : "Use %s", tool_label(t));
            paint(pair[i].b[t], t, C_PANEL);
        }
    }
    if (!visible) return;
    if (built != m->n_tools) build_tiles();
    for (int t = 0; t < built; t++) {
        heater_t h = model_nozzle(m, t);
        set(tile[t].title, tool_label(t));
        show_heat(&h, tile[t].now, tile[t].set);
        set(lv_obj_get_child(tile[t].pick, 0), picking == t ? "Switching" : picking < 0 && m->active == t ? "In use" : "Select");
        paint(tile[t].pick, t, C_DOWN);
    }
}
