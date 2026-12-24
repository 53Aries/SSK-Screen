/* The page that lists things to pick from: G-code files, or Wi-Fi networks. */
#pragma once
#include <stdbool.h>
#include "kit.h"
#include "model.h"

void list_build(obj *page, const model_t *m);
void list_open_files(void);
void list_open_wifi(void);
void list_close(void);   /* stop looking and give the memory back */
void list_update(void);
bool list_is_wifi(void);
