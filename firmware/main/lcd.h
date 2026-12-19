// Minimal ST7789 240x240 driver whose pins can be changed while running, because the
// clock's screen wiring isn't known yet.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LCD_W 240
#define LCD_H 240

typedef struct {
  int8_t sck, mosi, dc, rst, cs, bl;  // GPIO numbers; rst, cs and bl may be -1 (not connected)
  uint8_t bl_active_low;              // 1: backlight is on when the pin is low
  uint8_t spi_mode;                   // 0 or 3 (3 is usual when the panel's CS is tied to ground)
  uint8_t invert;                     // colour inversion (IPS panels usually want 1)
  uint8_t rotation;                   // 0..3
  uint8_t mhz;                        // SPI clock in MHz
} lcd_pins_t;

#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define BLACK 0x0000
#define WHITE 0xFFFF
#define RED 0xF800
#define GREEN 0x07E0
#define BLUE 0x001F
#define YELLOW 0xFFE0
#define CYAN 0x07FF
#define ORANGE 0xFD20

bool lcd_pin_ok(int pin, bool optional);
const char *lcd_check(const lcd_pins_t *p);  // NULL if usable, else what's wrong
bool lcd_init(const lcd_pins_t *p);          // (re)starts the screen on these pins
bool lcd_ready(void);
void lcd_backlight(uint8_t level);           // 0..255
void lcd_set_invert(bool on);
void lcd_set_rotation(uint8_t r);

void lcd_lock(void);
bool lcd_try_lock(int ms);  // false: still busy after that long
void lcd_unlock(void);
// call these between lcd_lock() and lcd_unlock()
void lcd_window(int x, int y, int w, int h);
void lcd_pixels(const uint8_t *data, size_t bytes);  // RGB565, high byte first
void lcd_fill(int x, int y, int w, int h, uint16_t colour);
void lcd_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, int scale);
