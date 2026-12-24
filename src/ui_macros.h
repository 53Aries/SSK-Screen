/* The page of macros chosen in ssk-screen.conf. */
#pragma once
#include "kit.h"
#include "conf.h"
#include "model.h"

void macros_build(obj *page, const conf_t *c, const model_t *m);
void macros_update(bool visible); /* call it for every change, also while another page is shown */
