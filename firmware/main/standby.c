// The standby screen: drawn a few rows at a time, each pixel = the frame's glow (from its distance
// to the frame's line, in a table) in the frame's colour at that angle, with the lettering laid
// over it. Drawn once a minute, so plain and simple beats fast here.
#include "standby.h"

#include <string.h>

#include "lcd.h"
#include "standby_font.h"

#define ROWS 4
#define INSET2 226  // the frame's line: 113 pixels from the centre, in half pixels (7 from the edge)

const standby_cfg_t standby_default = {
  .magic = STANDBY_MAGIC,
  .c1 = {255, 20, 40}, .c2 = {255, 60, 160},  // "Neon": red to pink
  .h24 = 1,
  .tz = "<+04>-4",
};

typedef struct { const sb_glyph_t *g; int x, y; uint16_t colour; } placed_t;  // y: the ink's top
static placed_t ink[24];
static int n_ink;
static uint16_t rows[ROWS][LCD_W];

static const sb_glyph_t *find(const sb_glyph_t *face, char c) {
  for (; face->ch; face++) if (face->ch == (uint8_t)c) return face;
  return NULL;
}

// lays out a string; colon_tight: the colon takes less room than a digit (the font is monospaced)
static int measure(const sb_glyph_t *face, const char *s, bool colon_tight, int *ink_l, int *ink_r) {
  int pen = 0, l = 1 << 20, r = -(1 << 20);
  for (; *s; s++) {
    const sb_glyph_t *g = find(face, *s);
    if (!g) continue;
    int adv = g->advance, shift = 0;
    if (colon_tight && *s == ':') { shift = -(adv * 19) / 100; adv = (adv * 62) / 100; }
    if (g->w) { if (pen + g->x + shift < l) l = pen + g->x + shift; if (pen + g->x + shift + g->w > r) r = pen + g->x + shift + g->w; }
    pen += adv;
  }
  *ink_l = l; *ink_r = r;
  return pen;
}

static void place(const sb_glyph_t *face, const char *s, int cx, int baseline, uint16_t colour, bool colon_tight) {
  int l, r;
  measure(face, s, colon_tight, &l, &r);
  int pen = cx - (l + r) / 2;  // centred on the ink, not on the advances
  for (; *s && n_ink < (int)(sizeof ink / sizeof ink[0]); s++) {
    const sb_glyph_t *g = find(face, *s);
    if (!g) continue;
    int adv = g->advance, shift = 0;
    if (colon_tight && *s == ':') { shift = -(adv * 19) / 100; adv = (adv * 62) / 100; }
    if (g->w) ink[n_ink++] = (placed_t){g, pen + g->x + shift, baseline - g->y, colour};
    pen += adv;
  }
}

static int ink_height(const sb_glyph_t *face, char c) { const sb_glyph_t *g = find(face, c); return g ? g->y : 0; }

static unsigned isqrt(unsigned v) {
  unsigned r = 0, b = 1u << 30;
  while (b > v) b >>= 2;
  for (; b; b >>= 2) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; }
  return r;
}

static inline uint16_t pack(int r, int g, int b) {  // RGB565, bytes swapped for the screen
  uint16_t v = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
  return (uint16_t)((v >> 8) | (v << 8));
}

static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

static void frame_row(int y, const standby_cfg_t *c, uint16_t *out) {
  const int dy = 2 * y + 1 - LCD_H;
  const int ady = dy < 0 ? -dy : dy;
  for (int x = 0; x < LCD_W; x++) {
    const int dx = 2 * x + 1 - LCD_W;
    const int adx = dx < 0 ? -dx : dx;
    int d = (adx > ady ? adx : ady) - INSET2;
    if (d < 0) d = -d;
    if (d >= 96) { out[x] = 0; continue; }
    const int lit = sb_glow[d], core = sb_core[d];
    // the colour goes round the centre: c1 -> c2 -> c1, a little turned (as the app paints it)
    const int r = (int)isqrt((unsigned)(dx * dx + dy * dy)) + 1;
    int k = 128 - (128 * (dx * 729 - dy * 685)) / (1000 * r);  // 0..256: 0.5 - 0.5 cos(angle + 0.12 turn)
    if (k < 0) k = 0;
    if (k > 256) k = 256;
    int ch[3];
    for (int i = 0; i < 3; i++) {
      int col = c->c1[i] + ((c->c2[i] - c->c1[i]) * k) / 256;
      int v = (col * lit) / 255 + core;
      ch[i] = v > 255 ? 255 : v;
    }
    const int t = BAYER[y & 3][x & 3];  // a fine dither, so the glow has no bands
    int R = ch[0] + (t >> 1), G = ch[1] + (t >> 2), B = ch[2] + (t >> 1);
    out[x] = pack(R > 255 ? 255 : R, G > 255 ? 255 : G, B > 255 ? 255 : B);
  }
}

static void ink_row(int y, uint16_t *out) {
  for (int i = 0; i < n_ink; i++) {
    const placed_t *p = &ink[i];
    if (y < p->y || y >= p->y + p->g->h) continue;
    const uint8_t *row = p->g->a + (y - p->y) * ((p->g->w + 1) >> 1);
    const int tr = p->colour >> 11, tg = (p->colour >> 5) & 63, tb = p->colour & 31;
    for (int j = 0; j < p->g->w; j++) {
      const int x = p->x + j;
      if ((unsigned)x >= LCD_W) continue;
      const int al = ((row[j >> 1] >> ((j & 1) ? 0 : 4)) & 15) * 17;
      if (!al) continue;
      uint16_t v = out[x];
      v = (uint16_t)((v >> 8) | (v << 8));
      int cr = v >> 11, cg = (v >> 5) & 63, cb = v & 31;
      cr += ((tr - cr) * al + 128) >> 8;
      cg += ((tg - cg) * al + 128) >> 8;
      cb += ((tb - cb) * al + 128) >> 8;
      v = (uint16_t)((cr << 11) | (cg << 5) | cb);
      out[x] = (uint16_t)((v >> 8) | (v << 8));
    }
  }
}

static const char *DAYS[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
static const char *MONTHS[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

void standby_draw(const struct tm *t, const standby_cfg_t *c) {
  char time_s[8], date_s[16];
  int h = t->tm_hour;
  if (!c->h24) { h %= 12; if (!h) h = 12; }
  if (c->h24) { time_s[0] = (char)('0' + h / 10); time_s[1] = (char)('0' + h % 10); time_s[2] = ':'; time_s[3] = (char)('0' + t->tm_min / 10); time_s[4] = (char)('0' + t->tm_min % 10); time_s[5] = 0; }
  else { int k = 0; if (h >= 10) time_s[k++] = (char)('0' + h / 10); time_s[k++] = (char)('0' + h % 10); time_s[k++] = ':'; time_s[k++] = (char)('0' + t->tm_min / 10); time_s[k++] = (char)('0' + t->tm_min % 10); time_s[k] = 0; }
  int wd = t->tm_wday, mo = t->tm_mon, md = t->tm_mday;
  if (wd < 0 || wd > 6) wd = 0;
  if (mo < 0 || mo > 11) mo = 0;
  if (md < 1 || md > 31) md = 1;
  date_s[0] = 0;
  strcat(date_s, DAYS[wd]);
  strcat(date_s, " ");
  if (md >= 10) { char d2[2] = {(char)('0' + md / 10), 0}; strcat(date_s, d2); }
  { char d1[2] = {(char)('0' + md % 10), 0}; strcat(date_s, d1); }
  strcat(date_s, " ");
  strcat(date_s, MONTHS[mo]);

  // the time and the date as one block, its middle a little above the screen's (optically centred)
  const int big_h = ink_height(sb_big, '0'), small_h = ink_height(sb_small, '0'), gap = 24;
  const int top = 117 - (big_h + gap + small_h) / 2;
  n_ink = 0;
  place(sb_big, time_s, 120, top + big_h, 0xF79F /* 245,246,250 */, true);
  place(sb_small, date_s, 120, top + big_h + gap + small_h, 0x94F5 /* 150,156,170 */, false);

  lcd_window(0, 0, LCD_W, LCD_H);
  for (int y = 0; y < LCD_H; y++) {
    uint16_t *r = rows[y % ROWS];
    frame_row(y, c, r);
    ink_row(y, r);
    if (y % ROWS == ROWS - 1) lcd_pixels((const uint8_t *)rows, sizeof rows);
  }
}
