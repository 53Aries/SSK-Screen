/* What the screen knows about the printer, and the commands it can send. No I/O and no drawing. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cJSON.h"

#define MAX_GATES 64
#define NO_COLOR 0xFFFFFFFFu
#define MAX_SOURCES (MAX_GATES + 8) /* an MMU can have a heater per gate */
#define MAX_HEATERS 7               /* what fits on the Printer page */
#define MAX_TOOLS 8                 /* extruders */

enum { GATE_UNKNOWN = -1, GATE_EMPTY = 0, GATE_AVAILABLE = 1, GATE_BUFFERED = 2 };
enum { TG_UNKNOWN = -1, TG_BYPASS = -2 };
/* Happy Hare's filament_pos */
enum { POS_UNKNOWN = -1, POS_UNLOADED = 0, POS_END_BOWDEN = 4, POS_EXTRUDER = 6, POS_LOADED = 10 };

typedef enum { LINK_DOWN, LINK_REFUSED, LINK_UP } link_t;
typedef enum { K_UNKNOWN, K_STARTUP, K_READY, K_SHUTDOWN, K_ERROR, K_DISCONNECTED } klippy_t;
typedef enum { PR_IDLE, PR_PRINTING, PR_PAUSED, PR_COMPLETE, PR_CANCELLED, PR_ERROR } print_t;

typedef struct {
    bool present, enabled, homed, paused, locked, bypass;
    int gates, gate, tool, pos, bowden;
    char action[24];
    char reason[256], hint[256];
    int8_t status[MAX_GATES];
    uint32_t color[MAX_GATES];
    char material[MAX_GATES][12];
    int8_t ttg[MAX_GATES];
    bool crossload[MAX_GATES]; /* spools can be loaded and ejected here while another gate feeds the toolhead */
    uint32_t bypass_units;     /* one bit per unit */
} mmu_t;

/* A heater or sensor with a name of its own, as Klipper lists it: "heater_generic chamber" */
typedef struct {
    char obj[64];
    float now, target;
    int8_t unit; /* the MMU unit it belongs to, or -1 */
} source_t;

typedef struct {
    link_t link;
    klippy_t klippy;
    char message[256];
    struct { float now, target; } tool[MAX_TOOLS]; /* [extruder], [extruder1], ... */
    int n_tools, active;                           /* active: the extruder in use, or -1 */
    bool has_bed;
    float bed, bed_target;
    source_t source[MAX_SOURCES];
    int n_sources;
    char chamber[64]; /* which source is the chamber; "" = not known, "none" = don't show one */
    char homed[4];
    float pos[3];
    print_t print;
    char file[128];
    float progress, print_time;
    mmu_t mmu;
} model_t;

void model_reset(model_t *m);
/* Merge a status object from Moonraker (a query result or a notify_status_update) */
void model_apply(model_t *m, const cJSON *status);
void model_klippy(model_t *m, const char *state, const char *message);

bool model_homed(const model_t *m);
bool model_printing(const model_t *m); /* printing or paused */
bool mmu_idle(const model_t *m);       /* MMU is on and not in the middle of something */
int mmu_tool_for(const mmu_t *u, int gate);

/* The temperatures on the Printer page */
typedef enum { HEAT_NOZZLE, HEAT_BED, HEAT_NAMED, HEAT_MMU, HEAT_SENSOR /* can't be set */ } heat_t;
typedef struct {
    heat_t kind;
    char title[48];
    char name[64]; /* HEAT_NAMED: for HEATER= */
    int unit;      /* HEAT_MMU: the unit; HEAT_NOZZLE: the tool */
    float now, target;
} heater_t;
int model_heaters(const model_t *m, heater_t out[MAX_HEATERS]);
heater_t model_nozzle(const model_t *m, int tool);
void heater_script(const heater_t *h, int target, char *out, size_t n); /* 0 = off */
/* Which of Klipper's objects is the chamber. wanted is "auto", "none" or a name. NULL if there is none. */
const char *model_pick_chamber(const cJSON *names, const char *wanted);
bool is_heater(const char *obj);
int tool_index(const char *obj);       /* "extruder" is 0, "extruder3" is 3, anything else -1 */
bool nozzle_cold(const model_t *m);    /* too cold to move filament */

/* Each writes a gcode script for gate g (TG_BYPASS allowed where it makes sense) */
typedef enum {
    CMD_LOAD_TOOLHEAD, CMD_UNLOAD_TOOLHEAD, CMD_LOAD_SPOOL, CMD_EJECT_SPOOL, CMD_CHECK_GATE,
    CMD_MMU_HOME, CMD_RECOVER, CMD_SET_LOADED, CMD_SET_UNLOADED, CMD_UNLOCK, CMD_MMU_ENABLE,
} mmu_cmd_t;
/* Why the command can't be used now, or NULL if it can */
const char *mmu_blocked(const model_t *m, mmu_cmd_t cmd, int g);
void mmu_script(const model_t *m, mmu_cmd_t cmd, int g, char *out, size_t n);
