// Runs the clock's light code (firmware/main/fx.c) on the PC and writes frames as raw RGB565,
// so the look can be checked without the clock. Build: build.cmd.
// Run: sim.exe out.raw [text files, two for each preset, as tools/text_layer.py writes them]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../main/fx.h"
#include "../../main/lcd.h"

static unsigned char fb[LCD_W * LCD_H * 2];
static size_t at;
static long long total;
bool lcd_try_lock(int ms) { (void)ms; return true; }
void lcd_unlock(void) {}
bool lcd_ready(void) { return true; }
void lcd_window(int x, int y, int w, int h) { if (x || y || w != LCD_W || h != LCD_H) { puts("bad window"); exit(1); } at = 0; }
void lcd_pixels(const uint8_t *d, size_t n) { if (at + n > sizeof fb) { puts("too many pixels"); exit(1); } memcpy(fb + at, d, n); at += n; total += n; }

// a text file is the payload of command 10: slot u8, x, y, w, h, colour (u16 each), then the picture
static void text_load(const char *path) {
  unsigned char b[11 + FX_TEXT_MAX];
  FILE *f = fopen(path, "rb");
  if (!f) { printf("no %s\n", path); exit(1); }
  size_t n = fread(b, 1, sizeof b, f);
  fclose(f);
  int slot = b[0], x = b[1] | b[2] << 8, y = b[3] | b[4] << 8, w = b[5] | b[6] << 8, h = b[7] | b[8] << 8;
  uint8_t *dst = fx_text_begin(slot, x, y, w, h, (uint16_t)(b[9] | b[10] << 8));
  if (!dst || n != 11 + (size_t)h * ((w + 1) / 2)) { printf("bad text %s\n", path); exit(1); }
  memcpy(dst, b + 11, n - 11);
  fx_text_end(slot);
}

int main(int argc, char **argv) {
  FILE *f = fopen(argc > 1 ? argv[1] : "out.raw", "wb");
  volatile bool on = true;
  uint32_t now = 1000;
  fx_init();
  // every preset: 12 s at 25 frames a second, a frame kept every 3 s (after the fade)
  for (int p = 0; p < FX_PRESETS; p++) {
    fx_preset(p);
    fx_text_clear(-1);
    for (int k = 0; k < 2; k++)
      if (argc > 2 + 2 * p + k) text_load(argv[2 + 2 * p + k]);
    for (int i = 0; i < 300; i++) {
      now += 40;
      fx_frame(now, &on);
      if (at != sizeof fb) { puts("short frame"); return 1; }
      if (i % 75 == 74) fwrite(fb, 1, sizeof fb, f);
    }
  }
  // both looks, odd time steps and extreme settings: looking for anything out of range
  for (int n = 0; n < 6000; n++) {
    fx_params_t q;
    for (unsigned k = 0; k < sizeof q; k++) ((unsigned char *)&q)[k] = (unsigned char)(rand() >> 3);
    q.on = (uint8_t)(1 + (n / 500) % 2);
    if (n % 3 == 0) fx_set(&q);
    now += (uint32_t)(rand() % 300);
    fx_frame(now, &on);
  }
  fclose(f);
  printf("ok, %lld bytes drawn\n", total);
  return 0;
}
