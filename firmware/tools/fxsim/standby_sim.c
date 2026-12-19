// Runs the clock's standby screen (firmware/main/standby.c) on the PC: writes a few screens as
// raw RGB565 frames. Build: build.cmd. Run: standby_sim.exe out.raw
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../main/lcd.h"
#include "../../main/standby.h"

static unsigned char fb[LCD_W * LCD_H * 2];
static size_t at;
void lcd_window(int x, int y, int w, int h) { if (x || y || w != LCD_W || h != LCD_H) { puts("bad window"); exit(1); } at = 0; }
void lcd_pixels(const uint8_t *d, size_t n) { if (at + n > sizeof fb) { puts("too many pixels"); exit(1); } memcpy(fb + at, d, n); at += n; }

int main(int argc, char **argv) {
  FILE *f = fopen(argc > 1 ? argv[1] : "standby.raw", "wb");
  struct { int h, m, wd, md, mo, h24; } shots[] = {{21, 45, 5, 19, 11, 1}, {9, 7, 1, 3, 8, 1}, {0, 0, 0, 1, 0, 1}, {21, 45, 5, 19, 11, 0}, {11, 11, 3, 31, 4, 0}, {18, 58, 6, 28, 1, 1}};
  for (unsigned i = 0; i < sizeof shots / sizeof shots[0]; i++) {
    struct tm t = {0};
    t.tm_hour = shots[i].h; t.tm_min = shots[i].m; t.tm_wday = shots[i].wd; t.tm_mday = shots[i].md; t.tm_mon = shots[i].mo;
    standby_cfg_t c = standby_default;
    c.h24 = (uint8_t)shots[i].h24;
    if (i == 5) { memcpy(c.c1, (uint8_t[]){40, 100, 255}, 3); memcpy(c.c2, (uint8_t[]){255, 130, 60}, 3); }
    at = 0;
    standby_draw(&t, &c);
    if (at != sizeof fb) { puts("short frame"); return 1; }
    fwrite(fb, 1, sizeof fb, f);
  }
  // every minute of a day, every weekday and month: looking for anything out of range
  for (int m = 0; m < 24 * 60; m++) {
    struct tm t = {0};
    t.tm_hour = m / 60; t.tm_min = m % 60; t.tm_wday = m % 7; t.tm_mday = 1 + m % 31; t.tm_mon = m % 12;
    standby_cfg_t c = standby_default; c.h24 = (uint8_t)(m & 1);
    at = 0; standby_draw(&t, &c);
    if (at != sizeof fb) { puts("short frame"); return 1; }
  }
  fclose(f);
  puts("ok");
  return 0;
}
