/* Runs the real program without a screen, driven by lines on stdin:
     tap TEXT      tap the visible label with this text (or 'tap @X,Y')
     swipe X,Y X,Y
     wait TEXT     until TEXT is visible, at most 8 s
     gone TEXT     until TEXT is no longer visible, at most 8 s
     sleep MS
     shot FILE     write the screen as a PPM image
     texts         print every visible label
     quit
   A failed step prints 'FAIL ...' and ends the run with status 1. */
#pragma once
#include "plat.h"

void headless_init(const screen_t *s, touch_cb cb);
void headless_flush(int x, int y, int w, int h, const uint8_t *px, int stride);
int headless_fd(void);
int headless_timeout(void);
void headless_step(bool readable);
bool headless_done(void);
int headless_status(void);
