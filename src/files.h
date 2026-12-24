/* A folder of G-code files as Moonraker describes it. No I/O and no drawing. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "cJSON.h"

typedef struct { char *name; long long modified; bool dir; } file_t;
typedef struct { file_t *e; int n; } files_t;

/* From a server.files.get_directory reply: folders by name, then what Klipper can print, newest first */
void files_read(files_t *f, const cJSON *result);
void files_free(files_t *f);
/* "1 h 12 min · 34.2 m · 102 g · PLA" from a server.files.metadata reply; empty if it says nothing */
void files_about(const cJSON *meta, char *out, size_t n);
void say_duration(char *t, size_t n, float seconds);
