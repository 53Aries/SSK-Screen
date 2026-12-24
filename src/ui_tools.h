/* Printers with more than one extruder. Two of them share the Printer page and a pair of buttons on the Move and
   Filament pages; more get a page of their own. */
#pragma once
#include "conf.h"
#include "kit.h"
#include "model.h"

void tools_build(obj *page, const conf_t *c, const model_t *m);
void tools_pair(obj *page);        /* the two buttons, hidden until needed */
void tools_update(bool visible);   /* the page (if visible) and the pairs */
bool tools_paged(void);            /* is there a Tools page? */
const char *tool_label(int tool);  /* "T1", or its name from the settings */
void tool_title(heater_t *h);      /* gives a nozzle that name */
