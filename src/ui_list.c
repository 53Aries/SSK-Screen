#include "ui_list.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "files.h"
#include "mr.h"
#include "net.h"
#include "plat.h"
#include "ui.h"

#define ROWS 12

/* Rows are filled a screenful at a time, so a thousand files cost no more to draw than ten */
static const model_t *m;
static enum { CLOSED, FILES, WIFI } mode;
static int rows, top;
static obj *title_l, *act_b, *act_l, *note_l, *turn_b, *pager, *count_l, *up_b, *down_b;
static struct { obj *b, *icon, *name, *info; } row[ROWS];

static files_t files;
static char folder[400];   /* below gcodes, "" for the top */
static char picked[700];   /* path of the file being asked about */
static const char *file_note;
static char file_error[200];
static bool reload;
/* Some things are only true a little after NetworkManager says so: having an address, and being turned on */
static lv_timer_t *later_t;
static int tries;
static bool waking;
static obj *about_l;
static int about_box;

bool list_is_wifi(void) { return mode == WIFI; }

static int total(void) { return mode == FILES ? files.n : mode == WIFI && net.state == NET_READY ? net.n : 0; }

/* -- keyboard ----------------------------------------------------------------- */

static const char *const layers[3] = {
    "1234567890" "qwertyuiop" "asdfghjkl" "zxcvbnm",
    "1234567890" "QWERTYUIOP" "ASDFGHJKL" "ZXCVBNM",
    "!@#$%^&*()" "-_=+[]{}\\|" ";:'\"`~,.?" "<>/.-_@"};
static obj *key_l[36], *layer_l, *typed_l, *join_l;
static char typed[64];
static int layer;
static wifi_t joining;

static void kb_show(void)
{
    char t[72];
    for (int i = 0; i < 36; i++) {
        char k[2] = {layers[layer][i], 0};
        set(key_l[i], k);
    }
    set(layer_l, layer == 2 ? "abc" : "#+=");
    /* Show the end of what doesn't fit. Shown in full: it is easy to miss a key on a small screen. */
    const char *s = typed;
    int room = lv_obj_get_content_width(lv_obj_get_parent(typed_l)) - u(20);
    snprintf(t, sizeof t, "%s", s);
    for (lv_point_t p;;) {
        lv_text_get_size(&p, t, f_big, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (!*s || p.x <= room) break;
        snprintf(t, sizeof t, "\xE2\x80\xA6%s", ++s);
    }
    set(typed_l, t);
    plat_wipe(t, sizeof t);
    ink(join_l, strlen(typed) >= 8 ? C_BG : C_OFF);
}

static void kb_close(void)
{
    plat_wipe(typed, sizeof typed);
    close_box();
}

static void on_kb(lv_event_t *e)
{
    int k = (int)arg(e);
    size_t n = strlen(typed);
    if (k == 'x') { kb_close(); return; }
    if (k == 'j') {
        if (n < 8) { ui_toast("A Wi-Fi password has at least 8 characters"); return; }
        tries = 30;
        net_connect(&joining, typed);
        kb_close();
        return;
    }
    if (k == 's') layer = layer == 1 ? 0 : 1;
    else if (k == 'l') layer = layer == 2 ? 0 : 2;
    else if (k == '<') { if (n) typed[n - 1] = 0; }
    else if (n < sizeof typed - 1) {
        typed[n] = k == ' ' ? ' ' : layers[layer][k - 256];
        typed[n + 1] = 0;
        if (layer == 1) layer = 0; /* shift is for one letter */
    }
    kb_show();
}

static obj *key(obj *r, const char *text, uint32_t color, int k, int width)
{
    obj *b = row_button(r, text, color, on_kb, k);
    grow(b, width);
    lv_obj_set_style_text_font(lv_obj_get_child(b, 0), f_big, 0);
    if (color == C_DOWN) lv_obj_set_style_bg_color(b, lv_color_hex(0x5A5F63), LV_STATE_PRESSED);
    return lv_obj_get_child(b, 0);
}

static obj *kb_row(void)
{
    obj *r = flex(box, LV_FLEX_FLOW_ROW, 5);
    lv_obj_set_width(r, lv_pct(100));
    grow(r, 1);
    return r;
}

static void ask_password(const wifi_t *w)
{
    joining = *w;
    layer = 0;
    typed[0] = 0;
    open_box(NULL, NULL, 0);
    lv_obj_set_size(box, W, tall ? H * 6 / 10 : H);
    lv_obj_align(box, LV_ALIGN_BOTTOM_MID, 0, 0);
    obj *r = flex(box, LV_FLEX_FLOW_ROW, 8);
    lv_obj_set_size(r, lv_pct(100), u(44));
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    obj *l = label(r, f_text, C_DIM, "");
    setf(l, "Password for %s", w->ssid);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(l, lv_font_get_line_height(f_text));
    grow(l, 1);
    obj *b = button(r, "Cancel", C_DOWN, on_kb, 'x');
    lv_obj_set_size(b, u(120), lv_pct(100));
    obj *field = panel(box, C_BG);
    lv_obj_set_size(field, lv_pct(100), u(50));
    typed_l = label(field, f_big, C_INK, "");
    lv_obj_align(typed_l, LV_ALIGN_LEFT_MID, u(10), 0);
    lv_obj_set_style_border_side(typed_l, LV_BORDER_SIDE_RIGHT, 0); /* the cursor */
    lv_obj_set_style_border_width(typed_l, u(2), 0);
    lv_obj_set_style_border_color(typed_l, lv_color_hex(C_INK), 0);
    lv_obj_set_style_pad_right(typed_l, u(3), 0);

    int k = 0;
    for (int i = 0; i < 4; i++) {
        r = kb_row();
        if (i == 2) grow(plain(r), 1);
        if (i == 3) key(r, I_SHIFT, C_BG, 's', 3);
        for (int n = (const int[]){10, 10, 9, 7}[i]; n--; k++) key_l[k] = key(r, "", C_DOWN, 256 + k, 2);
        if (i == 2) grow(plain(r), 1);
        if (i == 3) key(r, I_BACK, C_BG, '<', 3);
    }
    r = kb_row();
    layer_l = key(r, "#+=", C_BG, 'l', 3);
    key(r, "Space", C_DOWN, ' ', 9);
    join_l = key(r, "Connect", C_INK, 'j', 5);
    lv_obj_update_layout(box);
    kb_show();
}

/* -- networks ----------------------------------------------------------------- */

static void on_join(lv_event_t *e) { (void)e; close_box(); tries = 30; net_connect(&joining, NULL); }
static void on_forget(lv_event_t *e) { (void)e; close_box(); net_forget(&joining); }

static void pick_network(const wifi_t *w)
{
    char t[200];
    if (*net.busy) return;
    if (!w->active && !*w->uuid) {
        if (w->enterprise) ui_toast("This network needs a user name. Set it up over SSH with nmtui");
        else if (w->open) { tries = 30; net_connect(w, NULL); }
        else ask_password(w);
        return;
    }
    joining = *w;
    if (w->active) snprintf(t, sizeof t, "Connected. This printer's address is %s", *net.ip ? net.ip : "not known yet");
    else snprintf(t, sizeof t, "The password is saved.");
    open_box(w->ssid, t, 520);
    obj *r = box_row();
    if (*w->uuid) row_button(r, "Forget", C_DOWN, on_forget, 0);
    row_button(r, "Close", C_DOWN, on_close, 0);
    if (!w->active) row_button(r, "Connect", C_INK, on_join, 0);
}

/* -- files -------------------------------------------------------------------- */

static void on_folder(const cJSON *result, const char *error)
{
    if (mode != FILES) return;
    if (!result) {
        files_free(&files);
        snprintf(file_error, sizeof file_error, "%s", error);
        file_note = file_error;
    }
    else {
        files_read(&files, result);
        file_note = *folder ? "This folder has no G-code files." : "There are no G-code files yet. Send one from your slicer, or upload it in Mainsail or Fluidd.";
    }
    list_update();
}

static void load_folder(void)
{
    char path[420];
    snprintf(path, sizeof path, "gcodes%s%s", *folder ? "/" : "", folder);
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "path", path);
    reload = false;
    mr_ask("server.files.get_directory", p, on_folder);
}

static void enter_folder(void)
{
    files_free(&files);
    file_note = "Loading\xE2\x80\xA6";
    top = 0;
    load_folder();
    list_update();
}

static void on_about(const cJSON *result, const char *error)
{
    char t[300];
    (void)error; /* a file Moonraker hasn't read yet can still be printed */
    if (box_id != about_box) return;
    files_about(result, t, sizeof t);
    set(about_l, *t ? t : "The slicer left no details in this file.");
}

static void on_print(lv_event_t *e)
{
    (void)e;
    close_box();
    if (model_printing(m)) { ui_toast("A print is already running"); return; }
    if (mr_pending()) { ui_toast("Wait for the last command to finish"); return; }
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "filename", picked);
    mr_call("printer.print.start", p);
    ui_go(0);
    char t[300];
    const char *name = strrchr(picked, '/');
    snprintf(t, sizeof t, "Starting %s", name ? name + 1 : picked);
    ui_toast(t);
}

static void pick_file(const file_t *f)
{
    if (strlen(folder) + strlen(f->name) + 2 > (f->dir ? sizeof folder : sizeof picked)) { ui_toast("That name is too long"); return; }
    snprintf(picked, sizeof picked, "%s%s%s", folder, *folder ? "/" : "", f->name);
    if (f->dir) { snprintf(folder, sizeof folder, "%s", picked); enter_folder(); return; }
    open_box(NULL, NULL, 640);
    obj *l = label(box, f_big, C_INK, f->name);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_max_height(l, H / 2, 0);
    about_l = label(box, f_text, C_DIM, "Reading the file\xE2\x80\xA6");
    lv_obj_set_width(about_l, lv_pct(100));
    about_box = box_id;
    obj *r = box_row();
    row_button(r, "Back", C_DOWN, on_close, 0);
    row_button(r, "Print", C_INK, on_print, 0);
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "filename", picked);
    mr_ask("server.files.metadata", p, on_about);
}

static void say_date(char *t, size_t n, long long when)
{
    time_t now = time(NULL), w = (time_t)when;
    struct tm a = *localtime(&now), *b = localtime(&w);
    *t = 0;
    if (!when || !b) return;
    if (a.tm_year == b->tm_year && a.tm_yday == b->tm_yday) strftime(t, n, "Today %H:%M", b);
    else strftime(t, n, a.tm_year == b->tm_year ? "%d %b" : "%b %Y", b);
}

/* -- the page ------------------------------------------------------------------- */

static void on_row(lv_event_t *e)
{
    int i = top + (int)arg(e);
    if (i >= total()) return;
    if (mode == FILES) pick_file(&files.e[i]);
    else pick_network(&net.list[i]);
}

static void on_page(lv_event_t *e)
{
    int to = top + (int)arg(e) * rows;
    if (to < 0 || to >= total()) return;
    top = to;
    list_update();
}

static void on_back(lv_event_t *e)
{
    (void)e;
    if (mode == FILES && *folder) {
        char *cut = strrchr(folder, '/');
        *(cut ? cut : folder) = 0;
        enter_folder();
    }
    else ui_go(0);
}

static void on_again(lv_event_t *e)
{
    (void)e;
    if (mode == FILES) enter_folder();
    else if (!*net.busy) net_open();
}

static void on_later(lv_timer_t *t)
{
    (void)t;
    if (--tries > 0) { net_address(); return; }
    if (waking) ui_toast("Still off. On a Raspberry Pi, set the Wi-Fi country first: sudo raspi-config");
    waking = false;
    list_update();
}

static void on_turn(lv_event_t *e)
{
    (void)e;
    if (*net.busy) return;
    waking = true;
    tries = 8;
    net_turn_on();
}

void list_open_files(void)
{
    mode = FILES;
    folder[0] = 0;
    mr_files_changed();
    enter_folder();
}

void list_open_wifi(void)
{
    mode = WIFI;
    tries = 30;
    waking = false;
    top = 0;
    net.state = NET_LOADING;
    net.n = 0;
    net_open();
    ui_update();
}

void list_close(void)
{
    if (mode == WIFI) net_close();
    lv_timer_pause(later_t);
    files_free(&files);
    mode = CLOSED;
}

static const char *wifi_note(void)
{
    switch (net.state) {
    case NET_LOADING: return "Looking for networks\xE2\x80\xA6";
    case NET_NOT_HERE: return "Wi-Fi is set up on the printer's own screen, not from this PC.";
    case NET_NO_MANAGER: return "This needs NetworkManager, which isn't running on this computer.";
    case NET_NO_ADAPTER: return "No Wi-Fi adapter was found.";
    case NET_UNMANAGED: return "Something other than NetworkManager controls the Wi-Fi adapter, so it can't be set up here.";
    case NET_OFF: return waking ? "Turning Wi-Fi on\xE2\x80\xA6" : "Wi-Fi is turned off.";
    default: if (net.denied) return "This screen may not search for networks. Run install/install.sh again.";
        return net.searching ? "Looking for networks\xE2\x80\xA6" : "No networks found.";
    }
}

static void fill(int k, int i)
{
    const char *info = "", *name;
    char t[60];
    if (mode == FILES) {
        name = files.e[i].name;
        if (!files.e[i].dir) { say_date(t, sizeof t, files.e[i].modified); info = t; }
        show(row[k].icon, files.e[i].dir);
        ink(row[k].name, C_INK);
    }
    else {
        const wifi_t *w = &net.list[i];
        name = w->ssid;
        snprintf(t, sizeof t, "%s%d%%", w->active ? "Connected  " : *w->uuid ? "Saved  " : w->open ? "Open  " : "", w->signal);
        info = t;
        show(row[k].icon, false);
    }
    set(row[k].name, name);
    set(row[k].info, info);
}

void list_update(void)
{
    if (mode == CLOSED) return;
    if (mode == FILES) {
        if (mr_files_changed()) reload = true;
        /* Only one question to Moonraker is open at a time; a dialog may still be waiting for its answer */
        if (reload && lv_obj_has_flag(veil, LV_OBJ_FLAG_HIDDEN)) load_folder();
        setf(title_l, "%s", *folder ? folder : "Print a file");
    }
    else if (*net.busy) set(title_l, net.busy);
    else if (*net.ssid) setf(title_l, "%s  \xC2\xB7  %s", net.ssid, *net.ip ? net.ip : "waiting for an address");
    else if (*net.cable_ip) setf(title_l, "Network cable  \xC2\xB7  %s", net.cable_ip);
    else set(title_l, net.state == NET_READY ? "Not connected" : "Wi-Fi");

    if (net.state != NET_OFF) waking = false;
    bool wait = waking || (net.state == NET_READY && *net.ssid && !*net.ip);
    if (mode == WIFI && wait && tries > 0 && !net.searching && !*net.busy) lv_timer_resume(later_t);
    else lv_timer_pause(later_t);

    int n = total();
    while (top && top >= n) top = top > rows ? top - rows : 0;
    for (int k = 0; k < rows; k++) {
        show(row[k].b, top + k < n);
        if (top + k < n) fill(k, top + k);
    }
    show(note_l, !n);
    if (!n) set(note_l, mode == FILES ? file_note : wifi_note());
    show(turn_b, mode == WIFI && net.state == NET_OFF && !*net.busy && !waking);
    ink(act_l, mode == WIFI && (net.searching || *net.busy) ? C_OFF : C_INK);
    show(pager, n > rows);
    if (n > rows) {
        setf(count_l, "%d / %d", top / rows + 1, (n + rows - 1) / rows);
        ink(lv_obj_get_child(up_b, 0), top ? C_INK : C_OFF);
        ink(lv_obj_get_child(down_b, 0), top + rows < n ? C_INK : C_OFF);
    }
}

void list_build(obj *p, const model_t *model)
{
    m = model;
    later_t = lv_timer_create(on_later, 2000, NULL);
    lv_timer_pause(later_t);
    obj *head = flex(p, LV_FLEX_FLOW_ROW, 10);
    lv_obj_set_size(head, lv_pct(100), u(52));
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    obj *b = button(head, "Back", C_PANEL, on_back, 0);
    lv_obj_set_size(b, u(100), lv_pct(100));
    title_l = label(head, f_text, C_INK, "");
    lv_label_set_long_mode(title_l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(title_l, lv_font_get_line_height(f_text));
    grow(title_l, 1);
    act_b = button(head, I_REFRESH, C_PANEL, on_again, 0);
    lv_obj_set_size(act_b, u(72), lv_pct(100));
    act_l = lv_obj_get_child(act_b, 0);
    /* The smallest font has no icons */
    const lv_font_t *f_icon = f_text == &font_small ? f_big : f_text;
    lv_obj_set_style_text_font(act_l, f_icon, 0);

    obj *mid = flex(p, LV_FLEX_FLOW_ROW, 10);
    lv_obj_set_width(mid, lv_pct(100));
    grow(mid, 1);
    obj *list = flex(mid, LV_FLEX_FLOW_COLUMN, 6);
    lv_obj_set_height(list, lv_pct(100));
    grow(list, 1);
    /* Everything but the rows, at the 800x480 scale: page padding, header and gap */
    int room = H - (tall ? u(84) : 0) - 2 * u(10) - u(52) - u(10) + u(6);
    rows = room / (u(56) + u(6));
    if (rows > ROWS) rows = ROWS;
    int height = room / rows - u(6);
    for (int k = 0; k < rows; k++) {
        row[k].b = b = button(list, NULL, C_PANEL, on_row, k);
        lv_obj_set_size(b, lv_pct(100), height);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_hor(b, u(14), 0);
        lv_obj_set_style_pad_column(b, u(10), 0);
        row[k].icon = label(b, f_icon, C_DIM, I_FOLDER);
        row[k].name = label(b, f_text, C_INK, "");
        lv_label_set_long_mode(row[k].name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(row[k].name, lv_font_get_line_height(f_text));
        grow(row[k].name, 1);
        row[k].info = label(b, f_small, C_DIM, "");
    }
    note_l = label(list, f_text, C_DIM, "");
    lv_obj_set_width(note_l, lv_pct(100));
    turn_b = button(list, "Turn on", C_INK, on_turn, 0);
    lv_obj_set_size(turn_b, u(200), u(58));

    pager = flex(mid, LV_FLEX_FLOW_COLUMN, 8);
    lv_obj_set_size(pager, u(72), lv_pct(100));
    lv_obj_set_flex_align(pager, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    up_b = button(pager, I_UP, C_PANEL, on_page, -1);
    count_l = label(pager, f_small, C_DIM, "");
    down_b = button(pager, I_DOWN, C_PANEL, on_page, 1);
    lv_obj_set_style_text_font(lv_obj_get_child(up_b, 0), f_icon, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(down_b, 0), f_icon, 0);
    lv_obj_set_width(up_b, lv_pct(100));
    lv_obj_set_width(down_b, lv_pct(100));
    grow(up_b, 1);
    grow(down_b, 1);
}
