#pragma once
#include <stdbool.h>
#include "conf.h"
#include "kit.h"
#include "model.h"

enum { P_PRINTER, P_MOVE, P_FILAMENT, P_MACROS, P_TOOLS, P_LIST /* files or networks */ };

void ui_init(const conf_t *c, const model_t *m);
void ui_update(void);              /* show what changed in the model */
void ui_go(int page);
void ui_toast(const char *text);
void ui_keypad(const heater_t *h); /* asks for a temperature */
void show_heat(const heater_t *h, obj *now, obj *set_to);
bool ui_wants_attention(void);     /* something just went wrong that should wake the screen */
