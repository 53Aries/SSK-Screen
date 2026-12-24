/* Checks the model against status captured from Happy Hare itself (tests/fixtures).
   With --commands it prints every script the screen can send, for tests/hh_commands.py. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "conf.h"
#include "model.h"

static int bad;
#define CHECK(x) do { if (!(x)) { bad++; printf("%s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

static cJSON *load(const char *dir, const char *name)
{
    char p[512];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "rb");
    if (!f) { printf("can't open %s\n", p); exit(1); }
    static char b[200000];
    b[fread(b, 1, sizeof b - 1, f)] = 0;
    fclose(f);
    cJSON *j = cJSON_Parse(b);
    if (!j) { printf("bad json %s\n", p); exit(1); }
    return j;
}

static void feed(model_t *m, const char *json)
{
    cJSON *j = cJSON_Parse(json);
    if (!j) { bad++; printf("test bug: %s\n", json); return; }
    model_apply(m, j);
    cJSON_Delete(j);
}

static const char *script(const model_t *m, mmu_cmd_t c, int g)
{
    static char t[160];
    mmu_script(m, c, g, t, sizeof t);
    return t;
}

static const char *pick(const char *names, const char *wanted)
{
    static char t[64];
    cJSON *j = cJSON_Parse(names);
    const char *c = model_pick_chamber(j, wanted);
    snprintf(t, sizeof t, "%s", c ? c : "-");
    cJSON_Delete(j);
    return t;
}

/* "Nozzle 210/215, Bed 60/60, ..." with every script for 40 degrees after it */
static const char *shown(const model_t *m)
{
    static char t[900];
    heater_t h[MAX_HEATERS];
    int n = model_heaters(m, h), k = 0;
    t[0] = 0;
    for (int i = 0; i < n; i++) {
        char s[160];
        heater_script(&h[i], 40, s, sizeof s);
        k += snprintf(t + k, sizeof t - (size_t)k, "%s%s %.0f/%.0f%s%s", i ? ", " : "", h[i].title, (double)h[i].now, (double)h[i].target,
                      h[i].kind == HEAT_SENSOR ? "" : " ", h[i].kind == HEAT_SENSOR ? "" : s);
    }
    return t;
}
#define SHOWS(want) do { const char *s_ = shown(&m); if (strcmp(s_, want)) { bad++; printf("%s:%d: shows %s\n", __FILE__, __LINE__, s_); } } while (0)

static void test_heaters(const char *dir)
{
    static model_t m;
    /* The names on a Qidi Q2 with a Qidi Box */
    static const char q2[] = "[\"mcu\",\"heaters\",\"extruder\",\"heater_bed\",\"temperature_sensor unit0_Env\",\"heater_generic unit0_heater\","
        "\"temperature_sensor unit0_heater_temp_a\",\"heater_fan unit0_heater_fan_a\",\"temperature_sensor Chamber_Thermal_Protection_Sensor\","
        "\"heater_generic chamber\",\"controller_fan chamber_fan\",\"fan_generic chamber_circulation_fan\",\"temperature_sensor Host\",\"mmu\",\"mmu_machine\"]";
    CHECK(!strcmp(pick(q2, "auto"), "heater_generic chamber"));
    CHECK(!strcmp(pick(q2, "chamber_thermal_protection_sensor"), "temperature_sensor Chamber_Thermal_Protection_Sensor"));
    CHECK(!strcmp(pick(q2, "heater_generic chamber"), "heater_generic chamber"));
    CHECK(!strcmp(pick(q2, "none"), "none") && !strcmp(pick(q2, "chamber_fan"), "-"));
    CHECK(!strcmp(pick("[\"temperature_fan chamber\",\"temperature_sensor My Enclosure\"]", "auto"), "temperature_sensor My Enclosure"));
    CHECK(!strcmp(pick("[\"heater_generic chamber_2\",\"heater_generic Chamber\",\"temperature_sensor chamber\"]", "auto"), "heater_generic Chamber"));
    CHECK(!strcmp(pick("[\"heater_generic hot_box\",3,null,\"temperature_sensor\"]", "auto"), "-"));
    CHECK(!strcmp(pick("[]", "auto"), "-") && !strcmp(pick("null", "x"), "-"));

    /* Which heater is the MMU's comes from Happy Hare, whatever order things arrive in */
    cJSON *j = load(dir, "hh4_qidi.json");
    model_reset(&m);
    strcpy(m.chamber, "heater_generic chamber");
    model_apply(&m, j);
    SHOWS("");
    model_reset(&m);
    strcpy(m.chamber, "heater_generic chamber");
    cJSON_AddItemToObject(j, "extruder", cJSON_Parse("{\"temperature\":25.9,\"target\":0}"));
    cJSON_AddItemToObject(j, "heater_bed", cJSON_Parse("{\"temperature\":29.2,\"target\":60}"));
    cJSON_AddItemToObject(j, "heater_generic unit0_heater", cJSON_Parse("{\"temperature\":31.8,\"target\":0}"));
    cJSON_AddItemToObject(j, "heater_generic chamber", cJSON_Parse("{\"temperature\":24.9,\"target\":0}"));
    model_apply(&m, j);
    SHOWS("Nozzle 26/0 SET_HEATER_TEMPERATURE HEATER=extruder TARGET=40, Bed 29/60 SET_HEATER_TEMPERATURE HEATER=heater_bed TARGET=40, "
          "Chamber 25/0 SET_HEATER_TEMPERATURE HEATER=chamber TARGET=40, MMU 32/0 MMU_HEATER UNIT=0 TEMP=40");
    /* No name to go by: the only heater left over keeps its own name; two of them can't be told apart */
    m.has_bed = false;
    m.n_tools = 0;
    m.chamber[0] = 0;
    m.source[0].unit = -1;
    SHOWS("");
    m.source[0].unit = 0;
    strcpy(m.source[1].obj, "heater_generic hot_box");
    SHOWS("Hot box 25/0 SET_HEATER_TEMPERATURE HEATER=hot_box TARGET=40, MMU 32/0 MMU_HEATER UNIT=0 TEMP=40");
    strcpy(m.chamber, "none");
    SHOWS("MMU 32/0 MMU_HEATER UNIT=0 TEMP=40");
    cJSON_Delete(j);

    model_reset(&m);
    strcpy(m.chamber, "temperature_sensor chamber");
    feed(&m, "{\"temperature_sensor chamber\":{\"temperature\":38.2}}");
    SHOWS("Chamber 38/0");
    feed(&m, "{\"temperature_sensor chamber\":{\"temperature\":null},\"heater_generic a\":3,\"heater_generic \":null}");
    SHOWS("Chamber 38/0");

    /* A heater per gate: one tile with the hottest */
    j = load(dir, "hh4_emu.json");
    model_reset(&m);
    feed(&m, "{\"heater_generic unit0_heater0\":{\"temperature\":30,\"target\":0},\"heater_generic unit0_heater1\":{\"temperature\":44,\"target\":45}}");
    model_apply(&m, j);
    SHOWS("MMU 44/45 MMU_HEATER UNIT=0 TEMP=40");
    cJSON_Delete(j);

    /* Two units with heaters; and an update about one unit leaves the other's bypass alone */
    model_reset(&m);
    feed(&m, "{\"heater_generic a\":{\"temperature\":30,\"target\":0},\"heater_generic b\":{\"temperature\":31,\"target\":0},\"mmu\":{\"gate_status\":[1,1]},"
             "\"mmu_machine\":{\"num_units\":2,\"unit_0\":{\"has_bypass\":true,\"filament_heater\":\"heater_generic a\"},\"unit_1\":{\"has_bypass\":false,\"filament_heater\":\"b\"}}}");
    SHOWS("MMU 0 30/0 MMU_HEATER UNIT=0 TEMP=40, MMU 1 31/0 MMU_HEATER UNIT=1 TEMP=40");
    feed(&m, "{\"mmu_machine\":{\"unit_1\":{\"has_bypass\":false,\"is_homed\":true}}}");
    CHECK(m.mmu.bypass);
}

static void test_tools(void)
{
    static model_t m;
    CHECK(tool_index("extruder") == 0 && tool_index("extruder7") == 7);
    CHECK(tool_index("extruder8") == -1 && tool_index("extruder10") == -1 && tool_index("extruder0") == -1);
    CHECK(tool_index("extruder_stepper belt") == -1 && tool_index("tmc2209 extruder") == -1 && tool_index("extrude") == -1);

    /* IDEX: both nozzles, whichever is in use */
    model_reset(&m);
    CHECK(nozzle_cold(&m));
    feed(&m, "{\"extruder1\":{\"temperature\":200,\"target\":210},\"extruder\":{\"temperature\":25,\"target\":0},"
             "\"toolhead\":{\"homed_axes\":\"\",\"extruder\":\"extruder\"},\"extruder_stepper x\":{\"temperature\":1}}");
    SHOWS("T0 nozzle 25/0 SET_HEATER_TEMPERATURE HEATER=extruder TARGET=40, T1 nozzle 200/210 SET_HEATER_TEMPERATURE HEATER=extruder1 TARGET=40");
    CHECK(m.active == 0 && nozzle_cold(&m));
    feed(&m, "{\"toolhead\":{\"extruder\":\"extruder1\"}}");
    CHECK(m.active == 1 && !nozzle_cold(&m) && m.n_tools == 2);
    feed(&m, "{\"toolhead\":{\"homed_axes\":\"xy\"}}");
    CHECK(m.active == 1);

    /* More: only the one in use is on the Printer page */
    feed(&m, "{\"extruder2\":{\"temperature\":30,\"target\":0},\"extruder7\":{\"temperature\":31,\"target\":0}}");
    CHECK(m.n_tools == 8);
    SHOWS("T1 nozzle 200/210 SET_HEATER_TEMPERATURE HEATER=extruder1 TARGET=40");
    /* A ninth: nothing to show or check, and nothing to trip over */
    feed(&m, "{\"extruder8\":{\"temperature\":30},\"toolhead\":{\"extruder\":\"extruder8\"}}");
    SHOWS("");
    CHECK(m.active == -1 && m.n_tools == 8 && !nozzle_cold(&m));
}

int main(int argc, char **argv)
{
    static model_t m;
    const char *dir = argv[1];
    if (argc > 2) {
        model_reset(&m);
        feed(&m, "{\"mmu\":{\"gate_status\":[1,1,1,1],\"ttg_map\":[0,1,2,3],\"gate\":0,\"tool\":0,\"filament_pos\":0}}");
        for (int c = 0; c <= CMD_MMU_ENABLE; c++) printf("%s\n", script(&m, (mmu_cmd_t)c, 1));
        m.mmu.ttg[1] = 0;
        printf("%s\n", script(&m, CMD_LOAD_TOOLHEAD, 1));
        printf("%s\n", script(&m, CMD_LOAD_TOOLHEAD, TG_BYPASS));
        m.mmu.gate = TG_BYPASS;
        printf("%s\n", script(&m, CMD_UNLOAD_TOOLHEAD, TG_BYPASS));
        heater_t h = {.kind = HEAT_MMU};
        char t[160];
        heater_script(&h, 45, t, sizeof t); printf("%s\n", t);
        heater_script(&h, 0, t, sizeof t); printf("%s\n", t);
        return 0;
    }

    /* A real 4-gate Box Turtle: gates 0 and 1 have filament */
    cJSON *j = load(dir, "hh4_boxturtle.json");
    model_reset(&m);
    model_apply(&m, j);
    CHECK(m.mmu.present && m.mmu.enabled && m.mmu.gates == 4);
    CHECK(m.mmu.status[0] == GATE_AVAILABLE && m.mmu.status[2] == GATE_EMPTY);
    CHECK(m.mmu.color[0] == NO_COLOR);
    CHECK(!m.mmu.bypass); /* v4 says has_bypass on the MMU even when no unit has one */
    CHECK(m.mmu.crossload[3] && !m.mmu.crossload[4]);
    CHECK(mmu_idle(&m) && m.mmu.pos == POS_UNLOADED && !m.mmu.paused);
    CHECK(!mmu_blocked(&m, CMD_LOAD_TOOLHEAD, 0));
    CHECK(mmu_blocked(&m, CMD_LOAD_TOOLHEAD, 2));
    CHECK(mmu_blocked(&m, CMD_UNLOAD_TOOLHEAD, 0));
    CHECK(!mmu_blocked(&m, CMD_LOAD_SPOOL, 2));
    cJSON_Delete(j);

    /* Two units, 13 gates, a tool map where tools and gates differ */
    j = load(dir, "hh4_ercf_vvd.json");
    model_reset(&m);
    model_apply(&m, j);
    CHECK(m.mmu.gates == 13 && m.mmu.bypass);
    CHECK(!m.mmu.crossload[0] && m.mmu.crossload[9]);
    CHECK(mmu_tool_for(&m.mmu, 1) == 0 && mmu_tool_for(&m.mmu, 0) == 1);
    CHECK(mmu_tool_for(&m.mmu, 7) == TG_UNKNOWN);
    CHECK(!strcmp(script(&m, CMD_LOAD_TOOLHEAD, 1), "MMU_CHANGE_TOOL TOOL=0 QUIET=1"));
    CHECK(!strcmp(script(&m, CMD_LOAD_TOOLHEAD, 7), "MMU_SELECT GATE=7\nMMU_LOAD"));
    m.mmu.pos = POS_LOADED;
    CHECK(!strcmp(script(&m, CMD_LOAD_TOOLHEAD, 7), "MMU_UNLOAD\nMMU_SELECT GATE=7\nMMU_LOAD"));
    CHECK(mmu_blocked(&m, CMD_LOAD_SPOOL, 2));   /* one shared drive: must be unloaded first */
    CHECK(!mmu_blocked(&m, CMD_LOAD_SPOOL, 10)); /* its own drive */
    cJSON_Delete(j);

    static const char *const others[] = {"hh4_qidi.json", "hh4_emu.json"};
    for (int i = 0; i < 2; i++) {
        j = load(dir, others[i]);
        model_reset(&m);
        model_apply(&m, j);
        CHECK(m.mmu.present && m.mmu.gates > 0);
        cJSON_Delete(j);
    }

    /* v3 has no mmu_machine in old releases and reports the bypass directly */
    model_reset(&m);
    feed(&m, "{\"mmu\":{\"gate_status\":[1,0],\"has_bypass\":true,\"gate_color\":[\"red\",\"112233ff\"],"
             "\"gate_color_rgb\":[[1.0,0,0],[0.067,0.133,0.2]],\"gate_material\":[\"PLA\",\"\"]}}");
    CHECK(m.mmu.bypass && m.mmu.gates == 2);
    CHECK(m.mmu.color[0] == 0xFF0000 && m.mmu.color[1] == 0x112233);
    CHECK(!strcmp(m.mmu.material[0], "PLA"));

    /* Updates carry only what changed */
    feed(&m, "{\"mmu\":{\"action\":\"Loading\"}}");
    CHECK(m.mmu.gates == 2 && !mmu_idle(&m) && mmu_blocked(&m, CMD_CHECK_GATE, 0));
    feed(&m, "{\"mmu\":{\"action\":\"Idle\",\"print_state\":\"pause_locked\",\"reason_for_pause\":\"jam\",\"pause_hint\":null}}");
    CHECK(m.mmu.paused && m.mmu.locked && !strcmp(m.mmu.reason, "jam") && !mmu_blocked(&m, CMD_UNLOCK, 0));
    feed(&m, "{\"mmu\":{\"print_state\":\"printing\"},\"print_stats\":{\"state\":\"printing\",\"filename\":\"a.gcode\"}}");
    CHECK(!m.mmu.paused && model_printing(&m) && mmu_blocked(&m, CMD_LOAD_TOOLHEAD, 0));

    /* Nothing Moonraker might send should crash it */
    model_reset(&m);
    feed(&m, "{\"mmu\":{\"gate_status\":null,\"gate_color\":[null,3],\"gate_color_rgb\":[[1],null],\"gate\":null,\"ttg_map\":{}},"
             "\"gcode_move\":{\"gcode_position\":[1]},\"extruder\":{\"temperature\":null},\"toolhead\":{\"homed_axes\":null},"
             "\"webhooks\":{\"state\":5},\"mmu_machine\":{\"unit_0\":{\"first_gate\":60,\"num_gates\":99,\"can_crossload\":true}}}");
    CHECK(!m.mmu.present && !model_homed(&m));

    test_heaters(dir);
    test_tools();

    conf_t c;
    conf_defaults(&c);
    CHECK(!strcmp(c.chamber, "auto"));
    CHECK(c.n_macros == 0);
    const char *file = "test_model.conf";
    FILE *f = fopen(file, "w");
    fputs("macro: CLEAN_NOZZLE\nmacro: _HOME_X\nmacro: Dry | DRY_START TEMP=45 GATES=1,2 # note\nmacro:\nmacro = [x\npreset: PLA, 1, 2\n"
          "macro: \xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9 | A\n", f);
    fclose(f);
    CHECK(!conf_load(&c, file) && c.n_macros == 5);
    CHECK(!strcmp(c.macro[0].label, "CLEAN NOZZLE") && !strcmp(c.macro[0].gcode, "CLEAN_NOZZLE"));
    CHECK(!strcmp(c.macro[1].label, "HOME X") && !strcmp(c.macro[1].gcode, "_HOME_X"));
    CHECK(!strcmp(c.macro[2].label, "Dry") && !strcmp(c.macro[2].gcode, "DRY_START TEMP=45 GATES=1,2"));
    CHECK(strlen(c.macro[4].label) == 38 && !strcmp(c.macro[4].gcode, "A"));
    f = fopen(file, "w");
    for (int i = 0; i < 49; i++) fputs("macro: A\n", f);
    fclose(f);
    conf_defaults(&c);
    CHECK(conf_load(&c, file) && strstr(conf_load(&c, file), "too many") && c.n_macros == MAX_MACROS);
    f = fopen(file, "w");
    fputs("tool: Left | PICK_LEFT NOW=1\ntool:\ntool: | B # note\ntool: Fine\n", f);
    fclose(f);
    conf_defaults(&c);
    CHECK(!conf_load(&c, file) && c.n_tools == 4 && c.n_macros == 0);
    CHECK(!strcmp(c.tool[0].label, "Left") && !strcmp(c.tool[0].gcode, "PICK_LEFT NOW=1"));
    CHECK(!*c.tool[1].label && !*c.tool[1].gcode && !*c.tool[2].label && !strcmp(c.tool[2].gcode, "B"));
    CHECK(!strcmp(c.tool[3].label, "Fine") && !*c.tool[3].gcode);
    f = fopen(file, "w");
    for (int i = 0; i < 9; i++) fputs("tool: A\n", f);
    fclose(f);
    conf_defaults(&c);
    CHECK(conf_load(&c, file) && c.n_tools == MAX_TOOLS);
    remove(file);
    CHECK(!conf_address(&c, "10.0.0.5:7130") && c.port == 7130 && !strcmp(c.host, "10.0.0.5"));
    CHECK(conf_address(&c, ":7125") && conf_address(&c, "a:99999"));

    puts(bad ? "model: FAILED" : "model: ok");
    return bad != 0;
}
