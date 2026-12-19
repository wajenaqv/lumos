// Lumos light, drawn by the clock itself. Two looks:
//  - eclipse: a glowing ring round a dark disc, mirrored in a floor below it;
//  - fluted:  a liquid-chrome wave seen through fluted glass.
// Text (the PC draws it and sends it as a small picture of see-through levels) can lie over either.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FX_FLUTED 1
#define FX_ECLIPSE 2

// One look. The PC sends these 28 bytes as they are (command 8); the clock eases from the look
// it has to the new one.
typedef struct {
  uint8_t on;           // 0: the PC draws the screen itself. FX_FLUTED or FX_ECLIPSE: show that light
  uint8_t panes;        // fluted: glass panes across the screen, 1..12
  uint8_t speed;        // 32 = normal, 0 = still
  uint8_t amp;          // fluted: how far the wave swings. eclipse: how much the ring flickers. 128 = normal
  uint8_t sharp;        // 128 = normal; lower is softer and wider
  uint8_t bright;       // 0..255
  uint8_t pulse_rate;   // brightness pulse, in steps of 0.05 Hz; 0: none
  uint8_t pulse_depth;  // 0..255
  uint8_t fade;         // time to ease into this look, in steps of 0.1 s
  uint8_t base;         // fluted: where the crest rests, 0 (top) .. 255 (bottom). eclipse: the ring's radius in half pixels, 40..160
  // RGB. fluted: halo above the crest, the crest's highlight, then four bands going down.
  // eclipse: the ring's first colour, its white-hot rim, its second colour; the rest unused.
  uint8_t col[6][3];
} fx_params_t;
_Static_assert(sizeof(fx_params_t) == 28, "fx_params_t is sent as 28 bytes");

#define FX_PRESETS 5  // eclipses: 0 calm, 1 warm, 2 rain, 3 night, 4 on air

void fx_init(void);
void fx_set(const fx_params_t *p);
void fx_preset(int n);
// Draws one frame if `*active` is still set once the screen is free. now_ms: any steady clock.
void fx_frame(uint32_t now_ms, const volatile bool *active);
extern volatile uint16_t fx_fps_x10;  // frames a second, times 10, over the last second or so

// Text over the light: two pictures of 16 see-through levels (4 bits a pixel, the left pixel in
// the high half of each byte, each row starting on a new byte), drawn in one colour.
// Call these with the screen locked (lcd_lock), so no frame is being drawn meanwhile.
#define FX_TEXTS 2
#define FX_TEXT_MAX 2048  // bytes in one picture
// NULL if it doesn't fit; else where to put h * ((w + 1) / 2) bytes, followed by fx_text_end.
uint8_t *fx_text_begin(int slot, int x, int y, int w, int h, uint16_t colour);
void fx_text_end(int slot);
void fx_text_clear(int slot);  // slot < 0: all
