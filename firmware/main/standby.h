// The clock's own screen for when no PC is there: the time and the date in a glowing square
// frame, matching the Lumos app's look.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

typedef struct {
  uint32_t magic;
  uint8_t c1[3], c2[3];  // the frame's two colours, RGB; it runs from one to the other and back round the screen
  uint8_t h24;           // 1: 21:45; 0: 9:45
  uint8_t pad;
  char tz[40];           // POSIX time zone, e.g. "<+04>-4" for Dubai
} standby_cfg_t;
#define STANDBY_MAGIC 0x5B0C0001

extern const standby_cfg_t standby_default;
// Draws the whole screen for this time. Lock the screen (lcd_lock) around it.
void standby_draw(const struct tm *t, const standby_cfg_t *c);
