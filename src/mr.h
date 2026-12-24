/* A small Moonraker client: one websocket, JSON-RPC, and a subscription to only what is shown. */
#pragma once
#include <stdbool.h>
#include "conf.h"
#include "model.h"

void mr_init(const conf_t *c, model_t *m);
int mr_fd(bool *want_write);      /* -1 when there is nothing to wait for */
/* Do whatever can be done without blocking. Returns ms until it wants calling again, -1 for "only on fd" */
int mr_service(unsigned now_ms);
bool mr_changed(void);            /* the model changed since the last call */
const char *mr_notice(void);      /* an error to show once, or NULL */

void mr_gcode(const char *script);
void mr_call(const char *method, cJSON *params); /* params may be NULL and is freed; a failure becomes a notice */
/* Ask for something. A newer question replaces one that is still unanswered. result is NULL if it failed. */
typedef void (*mr_answer)(const cJSON *result, const char *error);
void mr_ask(const char *method, cJSON *params, mr_answer cb);
bool mr_files_changed(void);      /* a G-code file came or went since the last call */
int mr_pending(void);             /* scripts sent from here that have not finished */
