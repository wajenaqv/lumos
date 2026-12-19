// The standby screen's lettering and frame glow; made by tools/gen_standby.py.
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
  uint8_t ch, w, h;
  int8_t x, y;      // from the pen to the ink's left; from the baseline up to the ink's top
  uint8_t advance;
  const uint8_t *a;  // h rows of (w + 1) / 2 bytes, 16 levels a pixel, the left one in the high half
} sb_glyph_t;

extern const sb_glyph_t sb_big[];    // 64 px, digits and ':'
extern const sb_glyph_t sb_small[];  // 19 px, what dates need
extern const uint8_t sb_glow[96];    // the frame's light at a distance from its line, in half pixels
extern const uint8_t sb_core[96];    // the white in the line itself
