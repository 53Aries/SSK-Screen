#include "model.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const cJSON *get(const cJSON *o, const char *k) { return cJSON_GetObjectItemCaseSensitive(o, k); }

static void num(const cJSON *o, const char *k, float *out)
{
    const cJSON *v = get(o, k);
    if (cJSON_IsNumber(v)) *out = (float)v->valuedouble;
}

static void integer(const cJSON *o, const char *k, int *out)
{
    const cJSON *v = get(o, k);
    if (cJSON_IsNumber(v)) *out = v->valueint;
}

static void boolean(const cJSON *o, const char *k, bool *out)
{
    const cJSON *v = get(o, k);
    if (cJSON_IsBool(v)) *out = cJSON_IsTrue(v);
    else if (cJSON_IsNumber(v)) *out = v->valueint != 0;
}

static void text(const cJSON *o, const char *k, char *out, size_t n)
{
    const cJSON *v = get(o, k);
    if (cJSON_IsString(v)) snprintf(out, n, "%s", v->valuestring);
    else if (cJSON_IsNull(v)) out[0] = 0;
}

void model_reset(model_t *m)
{
    memset(m, 0, sizeof *m);
    m->mmu.gate = m->mmu.tool = m->mmu.pos = TG_UNKNOWN;
    m->mmu.enabled = m->mmu.homed = true;
    for (int i = 0; i < MAX_GATES; i++) {
        m->mmu.status[i] = GATE_UNKNOWN;
        m->mmu.color[i] = NO_COLOR;
        m->mmu.ttg[i] = (int8_t)i;
    }
}

void model_klippy(model_t *m, const char *state, const char *message)
{
    static const struct { const char *name; klippy_t k; } map[] = {
        {"ready", K_READY}, {"startup", K_STARTUP}, {"shutdown", K_SHUTDOWN},
        {"error", K_ERROR}, {"disconnected", K_DISCONNECTED}};
    m->klippy = K_UNKNOWN;
    for (size_t i = 0; i < sizeof map / sizeof *map; i++)
        if (!strcmp(state, map[i].name)) m->klippy = map[i].k;
    if (message) snprintf(m->message, sizeof m->message, "%s", message);
}

/* gate_color is a w3c name or RRGGBB[AA]; gate_color_rgb is the same colour already worked out,
   but it can't tell black from unset. So: is a colour set at all, then what is it. */
static void colors(mmu_t *u, const cJSON *o)
{
    const cJSON *names = get(o, "gate_color"), *rgb = get(o, "gate_color_rgb"), *v;
    int i = 0;
    cJSON_ArrayForEach(v, names) {
        if (i >= MAX_GATES) break;
        const char *s = cJSON_IsString(v) ? v->valuestring : "";
        if (*s == '#') s++;
        size_t len = strspn(s, "0123456789abcdefABCDEF");
        if (!*s) u->color[i] = NO_COLOR;
        else if (!s[len] && (len == 6 || len == 8)) {
            char hex[7] = {0};
            memcpy(hex, s, 6);
            u->color[i] = (uint32_t)strtoul(hex, NULL, 16);
        }
        else u->color[i] = 0x808080; /* a name: the rgb below replaces this */
        i++;
    }
    i = 0;
    cJSON_ArrayForEach(v, rgb) {
        if (i >= MAX_GATES) break;
        if (u->color[i] != NO_COLOR && cJSON_GetArraySize(v) == 3) {
            uint32_t c = 0;
            for (int k = 0; k < 3; k++) {
                double x = cJSON_GetArrayItem(v, k)->valuedouble;
                c = c << 8 | (uint32_t)lround(fmin(1, fmax(0, x)) * 255);
            }
            u->color[i] = c;
        }
        i++;
    }
}

static void bytes(const cJSON *o, const char *k, int8_t *out)
{
    const cJSON *v;
    int i = 0;
    cJSON_ArrayForEach(v, get(o, k)) {
        if (i >= MAX_GATES) break;
        if (cJSON_IsNumber(v)) out[i] = (int8_t)v->valueint;
        i++;
    }
}

static void apply_mmu(mmu_t *u, const cJSON *o)
{
    integer(o, "num_gates", &u->gates);
    const cJSON *st = get(o, "gate_status");
    if (cJSON_IsArray(st)) u->gates = cJSON_GetArraySize(st);
    if (u->gates > MAX_GATES) u->gates = MAX_GATES;
    u->present = u->gates > 0;
    boolean(o, "enabled", &u->enabled);
    boolean(o, "is_homed", &u->homed);
    integer(o, "gate", &u->gate);
    integer(o, "tool", &u->tool);
    integer(o, "filament_pos", &u->pos);
    integer(o, "bowden_progress", &u->bowden);
    text(o, "action", u->action, sizeof u->action);
    text(o, "reason_for_pause", u->reason, sizeof u->reason);
    text(o, "pause_hint", u->hint, sizeof u->hint);
    char ps[24] = "";
    text(o, "print_state", ps, sizeof ps);
    if (*ps) {
        u->locked = !strcmp(ps, "pause_locked");
        u->paused = u->locked || !strcmp(ps, "paused");
    }
    bytes(o, "gate_status", u->status);
    bytes(o, "ttg_map", u->ttg);
    colors(u, o);
    const cJSON *v;
    int i = 0;
    cJSON_ArrayForEach(v, get(o, "gate_material")) {
        if (i >= MAX_GATES) break;
        snprintf(u->material[i++], sizeof u->material[0], "%s", cJSON_IsString(v) ? v->valuestring : "");
    }
}

/* -- heaters and sensors with names ----------------------------------------- */

static const char *const kinds[] = {"heater_generic ", "temperature_sensor ", "temperature_fan "}; /* best first */

static int kind_of(const char *obj)
{
    for (int i = 0; i < 3; i++) if (!strncmp(obj, kinds[i], strlen(kinds[i]))) return i;
    return -1;
}

bool is_heater(const char *obj) { return kind_of(obj) == 0; }

int tool_index(const char *obj)
{
    if (strncmp(obj, "extruder", 8)) return -1;
    const char *d = obj + 8;
    if (!*d) return 0;
    return *d >= '1' && *d < '0' + MAX_TOOLS && !d[1] ? *d - '0' : -1;
}

/* Klipper calls [heater_generic my box] "box" in commands */
static const char *last_word(const char *obj) { const char *s = strrchr(obj, ' '); return s ? s + 1 : obj; }

static void apply_sources(model_t *m, const cJSON *status)
{
    const cJSON *o;
    cJSON_ArrayForEach(o, status) {
        if (!o->string || kind_of(o->string) < 0) continue;
        source_t *s = m->source, *end = s + m->n_sources;
        while (s < end && strcmp(s->obj, o->string)) s++;
        if (s == end) {
            if (m->n_sources == MAX_SOURCES || strlen(o->string) >= sizeof s->obj) continue;
            m->n_sources++;
            strcpy(s->obj, o->string);
            s->unit = -1;
        }
        num(o, "temperature", &s->now);
        num(o, "target", &s->target);
    }
}

static void own_heater(model_t *m, const cJSON *name, int unit)
{
    if (!cJSON_IsString(name) || !*name->valuestring) return;
    for (source_t *s = m->source; s < m->source + m->n_sources; s++)
        if (is_heater(s->obj) && !strcmp(last_word(s->obj), last_word(name->valuestring))) s->unit = (int8_t)unit;
}

const char *model_pick_chamber(const cJSON *names, const char *wanted)
{
    static const char *const words[] = {"chamber", "enclosure", "cabinet"};
    if (!strcasecmp(wanted, "none")) return "none";
    bool automatic = !*wanted || !strcasecmp(wanted, "auto");
    const char *best = NULL;
    int best_rank = 99;
    const cJSON *v;
    cJSON_ArrayForEach(v, names) {
        const char *obj = cJSON_IsString(v) ? v->valuestring : "";
        int kind = kind_of(obj), rank = -1;
        if (kind < 0) continue;
        const char *name = obj + strlen(kinds[kind]);
        if (!automatic) rank = !strcasecmp(name, wanted) || !strcasecmp(obj, wanted) ? kind : -1;
        else for (int w = 0; w < 3 && rank < 0; w++) {
            size_t n = strlen(words[w]);
            if (!strcasecmp(name, words[w])) rank = kind * 2;
            else for (const char *p = name; *p && rank < 0; p++) if (!strncasecmp(p, words[w], n)) rank = kind * 2 + 1;
        }
        if (rank < 0 || rank > best_rank || (rank == best_rank && strlen(obj) >= strlen(best))) continue;
        best = obj;
        best_rank = rank;
    }
    return best;
}

static heater_t *add(heater_t *out, int *n, heat_t kind, const char *title, float now, float target)
{
    static heater_t spare;
    heater_t *h = *n < MAX_HEATERS ? &out[(*n)++] : &spare;
    memset(h, 0, sizeof *h);
    h->kind = kind;
    snprintf(h->title, sizeof h->title, "%s", title);
    h->now = now;
    h->target = target;
    return h;
}

heater_t model_nozzle(const model_t *m, int tool)
{
    heater_t h = {.kind = HEAT_NOZZLE, .unit = tool, .now = m->tool[tool].now, .target = m->tool[tool].target};
    if (m->n_tools > 1) snprintf(h.title, sizeof h.title, "T%d nozzle", tool);
    else strcpy(h.title, "Nozzle");
    if (tool) snprintf(h.name, sizeof h.name, "extruder%d", tool);
    else strcpy(h.name, "extruder");
    return h;
}

int model_heaters(const model_t *m, heater_t out[MAX_HEATERS])
{
    int n = 0, loose = 0, units = 0;
    /* More than two nozzles are on the Tools page; here only the one in use */
    if (m->n_tools <= 2) while (n < m->n_tools) { out[n] = model_nozzle(m, n); n++; }
    else if (m->active >= 0 && m->active < m->n_tools) out[n++] = model_nozzle(m, m->active);
    if (m->has_bed) add(out, &n, HEAT_BED, "Bed", m->bed, m->bed_target);

    const source_t *end = m->source + m->n_sources, *c = NULL;
    for (const source_t *s = m->source; s < end; s++) {
        if (s->unit >= 0) continue;
        if (*m->chamber) { if (!strcmp(s->obj, m->chamber)) c = s; }
        else if (is_heater(s->obj)) { c = s; loose++; }
    }
    if (c && (*m->chamber || loose == 1)) {
        /* A single heater we can't place is still worth showing, under its own name */
        char title[24];
        snprintf(title, sizeof title, "%s", *m->chamber ? "Chamber" : strchr(c->obj, ' ') + 1);
        if (title[0] >= 'a' && title[0] <= 'z') title[0] = (char)(title[0] - 32);
        for (char *p = title; *p; p++) if (*p == '_') *p = ' ';
        heater_t *h = add(out, &n, is_heater(c->obj) ? HEAT_NAMED : HEAT_SENSOR, title, c->now, c->target);
        snprintf(h->name, sizeof h->name, "%s", last_word(c->obj));
    }

    for (const source_t *s = m->source; s < end; s++) if (s->unit >= 0) units |= 1 << s->unit;
    for (int u = 0; units >> u; u++) {
        if (!(units >> u & 1)) continue;
        /* With a heater per gate, show the hottest */
        float now = -1000, target = 0;
        for (const source_t *s = m->source; s < end; s++) {
            if (s->unit != u) continue;
            if (s->now > now) now = s->now;
            if (s->target > target) target = s->target;
        }
        char title[24] = "MMU";
        if (units & (units - 1)) snprintf(title, sizeof title, "MMU %d", u);
        add(out, &n, HEAT_MMU, title, now, target)->unit = u;
    }
    return n;
}

void heater_script(const heater_t *h, int target, char *out, size_t n)
{
    /* Happy Hare's own command: it knows the limit and keeps a drying cycle's bookkeeping right */
    if (h->kind == HEAT_MMU) {
        if (target) snprintf(out, n, "MMU_HEATER UNIT=%d TEMP=%d", h->unit, target);
        else snprintf(out, n, "MMU_HEATER UNIT=%d STOP=1", h->unit);
    }
    else snprintf(out, n, "SET_HEATER_TEMPERATURE HEATER=%s TARGET=%d",
                  h->kind == HEAT_BED ? "heater_bed" : h->name, target);
}

void model_apply(model_t *m, const cJSON *status)
{
    const cJSON *o, *v;
    apply_sources(m, status);
    cJSON_ArrayForEach(o, status) {
        int t = o->string ? tool_index(o->string) : -1;
        if (t < 0) continue;
        if (t >= m->n_tools) m->n_tools = t + 1; /* Klipper allows no gaps in the numbers */
        num(o, "temperature", &m->tool[t].now);
        num(o, "target", &m->tool[t].target);
    }
    if ((o = get(status, "heater_bed"))) {
        m->has_bed = true;
        num(o, "temperature", &m->bed);
        num(o, "target", &m->bed_target);
    }
    if ((o = get(status, "toolhead"))) {
        text(o, "homed_axes", m->homed, sizeof m->homed);
        if (cJSON_IsString(v = get(o, "extruder"))) m->active = tool_index(v->valuestring);
    }
    if ((o = get(status, "gcode_move")) && cJSON_GetArraySize(v = get(o, "gcode_position")) >= 3)
        for (int i = 0; i < 3; i++) m->pos[i] = (float)cJSON_GetArrayItem(v, i)->valuedouble;
    if ((o = get(status, "webhooks")) && cJSON_IsString(v = get(o, "state"))) {
        const cJSON *msg = get(o, "state_message");
        model_klippy(m, v->valuestring, cJSON_IsString(msg) ? msg->valuestring : NULL);
    }
    if ((o = get(status, "virtual_sdcard"))) num(o, "progress", &m->progress);
    if ((o = get(status, "print_stats"))) {
        num(o, "print_duration", &m->print_time);
        text(o, "filename", m->file, sizeof m->file);
        if (cJSON_IsString(v = get(o, "state"))) {
            const char *s = v->valuestring;
            m->print = !strcmp(s, "printing") ? PR_PRINTING : !strcmp(s, "paused") ? PR_PAUSED
                     : !strcmp(s, "complete") ? PR_COMPLETE : !strcmp(s, "cancelled") ? PR_CANCELLED
                     : !strcmp(s, "error") ? PR_ERROR : PR_IDLE;
        }
    }
    if ((o = get(status, "mmu"))) {
        apply_mmu(&m->mmu, o);
        /* v4 always reports true here; the units below say whether there really is one */
        if (!get(status, "mmu_machine")) {
            const cJSON *only_v3 = get(o, "has_bypass");
            if (only_v3 && !m->mmu.bypass && !get(o, "sync_mode")) m->mmu.bypass = cJSON_IsTrue(only_v3);
        }
    }
    if ((o = get(status, "mmu_machine"))) {
        /* An update has only the units that changed */
        cJSON_ArrayForEach(v, o) {
            int unit = -1;
            if (!cJSON_IsObject(v) || !v->string || sscanf(v->string, "unit_%d", &unit) != 1 || unit < 0 || unit > 15) continue;
            if (cJSON_IsTrue(get(v, "has_bypass"))) m->mmu.bypass_units |= 1u << unit;
            else m->mmu.bypass_units &= ~(1u << unit);
            own_heater(m, get(v, "filament_heater"), unit);
            const cJSON *h;
            cJSON_ArrayForEach(h, get(v, "filament_heaters")) own_heater(m, h, unit);
            int first = -1, count = 0;
            integer(v, "first_gate", &first);
            integer(v, "num_gates", &count);
            for (int g = first; first >= 0 && g < first + count && g < MAX_GATES; g++)
                m->mmu.crossload[g] = cJSON_IsTrue(get(v, "can_crossload"));
        }
        m->mmu.bypass = m->mmu.bypass_units != 0;
    }
}

bool model_homed(const model_t *m) { return strchr(m->homed, 'x') && strchr(m->homed, 'y') && strchr(m->homed, 'z'); }
bool model_printing(const model_t *m) { return m->print == PR_PRINTING || m->print == PR_PAUSED; }
bool nozzle_cold(const model_t *m)
{
    /* An extruder this screen doesn't know: Klipper refuses to push cold filament by itself */
    if (m->active < 0 && m->n_tools) return false;
    return !m->n_tools || m->tool[m->active].now < 170;
}
bool mmu_idle(const model_t *m) { return m->mmu.enabled && (!m->mmu.action[0] || !strcmp(m->mmu.action, "Idle")); }

int mmu_tool_for(const mmu_t *u, int gate)
{
    if (gate < 0) return gate;
    if (u->tool >= 0 && u->tool < u->gates && u->ttg[u->tool] == gate) return u->tool;
    for (int t = 0; t < u->gates; t++)
        if (u->ttg[t] == gate) return t;
    return TG_UNKNOWN;
}

const char *mmu_blocked(const model_t *m, mmu_cmd_t cmd, int g)
{
    const mmu_t *u = &m->mmu;
    if (cmd == CMD_MMU_ENABLE) return u->enabled ? "The MMU is already on" : NULL;
    if (!u->enabled) return "The MMU is turned off";
    if (!mmu_idle(m)) return "The MMU is busy";
    if (cmd == CMD_UNLOCK) return u->locked ? NULL : "Nothing to unlock";
    if (m->print == PR_PRINTING) return "Pause the print first";

    bool real = g >= 0 && g < u->gates, loaded = u->pos != POS_UNLOADED;
    bool in_use = loaded && !(real && u->crossload[g] && g != u->gate);
    switch (cmd) {
    case CMD_LOAD_TOOLHEAD:
        if (!real && g != TG_BYPASS) return "Pick a gate";
        if (u->pos == POS_UNKNOWN) return "Filament position is unknown. Use Recover";
        if (g == u->gate && u->pos == POS_LOADED) return "Already loaded";
        if (g == TG_BYPASS && loaded && u->gate != TG_BYPASS) return "Unload the toolhead first";
        if (real && u->status[g] == GATE_EMPTY) return "This gate is empty";
        return NULL;
    case CMD_UNLOAD_TOOLHEAD:
        return loaded ? NULL : "The toolhead is empty";
    case CMD_LOAD_SPOOL:
        if (!real) return "Pick a gate";
        return in_use ? "Unload the toolhead first" : NULL;
    case CMD_EJECT_SPOOL:
        if (!real) return "Pick a gate";
        if (in_use) return "Unload the toolhead first";
        return u->status[g] == GATE_EMPTY ? "This gate is empty" : NULL;
    case CMD_CHECK_GATE:
        if (!real) return "Pick a gate";
        return loaded ? "Unload the toolhead first" : NULL;
    default:
        return NULL;
    }
}

void mmu_script(const model_t *m, mmu_cmd_t cmd, int g, char *out, size_t n)
{
    const mmu_t *u = &m->mmu;
    int tool = mmu_tool_for(u, g);
    switch (cmd) {
    case CMD_LOAD_TOOLHEAD:
        if (g == TG_BYPASS) snprintf(out, n, "%sMMU_LOAD EXTRUDER_ONLY=1", u->gate == TG_BYPASS ? "" : "MMU_SELECT BYPASS=1\n");
        /* MMU_CHANGE_TOOL unloads whatever is in the way. It needs a tool, and with an edited
           tool map a gate may have none: then do the same steps by gate. */
        else if (tool >= 0) snprintf(out, n, "MMU_CHANGE_TOOL TOOL=%d QUIET=1", tool);
        else snprintf(out, n, "%sMMU_SELECT GATE=%d\nMMU_LOAD", u->pos != POS_UNLOADED ? "MMU_UNLOAD\n" : "", g);
        break;
    case CMD_UNLOAD_TOOLHEAD:
        snprintf(out, n, u->gate == TG_BYPASS ? "MMU_UNLOAD EXTRUDER_ONLY=1" : "MMU_UNLOAD");
        break;
    case CMD_LOAD_SPOOL: snprintf(out, n, "MMU_PRELOAD GATE=%d", g); break;
    case CMD_EJECT_SPOOL: snprintf(out, n, "MMU_EJECT GATE=%d", g); break;
    case CMD_CHECK_GATE: snprintf(out, n, "MMU_CHECK_GATE GATE=%d", g); break;
    case CMD_MMU_HOME: snprintf(out, n, "MMU_HOME"); break;
    case CMD_RECOVER: snprintf(out, n, "MMU_RECOVER"); break;
    case CMD_SET_LOADED: snprintf(out, n, "MMU_RECOVER LOADED=1"); break;
    case CMD_SET_UNLOADED: snprintf(out, n, "MMU_RECOVER LOADED=0"); break;
    case CMD_UNLOCK: snprintf(out, n, "MMU_UNLOCK"); break;
    case CMD_MMU_ENABLE: snprintf(out, n, "MMU ENABLE=1"); break;
    }
}
