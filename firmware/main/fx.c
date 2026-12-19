// Lumos light. Whole numbers only: the ESP32-C2 has no floating-point unit.
//
// Both looks are drawn the same way: what can be worked out once a frame goes into small tables,
// so that a pixel is a couple of table look-ups, a multiply and a store.
//
// Eclipse: a pixel's distance and angle from the ring's centre come from tables in flash
// (fx_tables.c). Per frame, for each of 256 angles: how wide the glow is there (it flickers like
// a corona) and which colour. A pixel is then: how far from the rim, in glow widths -> brightness;
// brightness and angle -> colour. Rows below the floor show the rows above it again, squeezed,
// dimmer and rippling.
//
// Fluted: behind the glass there is one glossy wave; each pane shows its own piece of it. All
// that depends on the column (where the crest is, how sharp, how bright) is worked out once a
// frame; a pixel is index = (row - crest) * sharpness, colour = palette[brightness][index].
#include "fx.h"

#include <string.h>

// The eclipse needs 34 KB of tables, and the stock firmware's update page takes only about 650 KB:
// it is left out of the clock's build (the Lumos app draws its own screens). Build with
// FX_WITH_ECLIPSE=1 (the PC test rig does) to have it.
#ifndef FX_WITH_ECLIPSE
#define FX_WITH_ECLIPSE 0
#endif
#if FX_WITH_ECLIPSE
#include "fx_tables.h"
#endif
#include "lcd.h"

#define ROWS 4  // rows sent to the screen at a time

// ---- fluted ----
#define N_IDX 128     // steps down the colour profile
#define LEVELS 32     // brightness steps
#define CREST 28      // the profile index of the crest
#define FLOOR_Y 208   // the mirror starts here
#define LENS 141      // how much of the scene one pane shows: 0.55 pane widths, so the crest steps at each pane edge
static const uint8_t stop_at[8] = {0, 18, CREST, 36, 58, 84, 108, N_IDX - 1};  // black, col[0..5], black
static const uint32_t RATE[6] = {558346, 730144, 257698, 214748, 343597, 171799};  // 0.13 0.17 0.06 0.05 0.08 0.04 Hz, as a 32-bit phase step per ms
static const uint16_t JIT[12] = {1311, 64021, 2200, 63100, 900, 65000, 2900, 62500, 400, 1800, 64500, 2500};  // each pane's own small shift
static const uint8_t LDITHER[4] = {0, 8, 4, 12};

// ---- eclipse ----
#define E_CX 120      // the centre lies between columns 119 and 120,
#define E_CY 94       // and between rows 93 and 94
// (the rim's radius comes with the look: `base`, in half pixels)
#define E_FLOOR 178   // the mirror starts here
#define E_MIXES 16    // steps between the ring's two colours
#define E_STEPS 192   // brightness steps: 0..127 the colour coming up, then on to the white-hot rim
#if FX_WITH_ECLIPSE
static const uint32_t ERATE[4] = {614180, 957778, 274878, 1503238};  // 0.143 0.223 0.064 0.35 Hz
#endif

static const uint8_t BAYER[4][4] = {{0, 128, 32, 160}, {192, 64, 224, 96}, {48, 176, 16, 144}, {240, 112, 208, 80}};

#if FX_WITH_ECLIPSE
static const fx_params_t presets[FX_PRESETS] = {
  {FX_ECLIPSE, 9, 32, 128, 128, 255, 0, 0, 15, 124, {{90, 130, 255}, {255, 255, 255}, {255, 200, 160}}},
  {FX_ECLIPSE, 9, 38, 128, 128, 255, 0, 0, 15, 124, {{255, 150, 50}, {255, 250, 235}, {255, 230, 170}}},
  {FX_ECLIPSE, 9, 64, 150, 128, 255, 0, 0, 15, 124, {{40, 170, 200}, {240, 252, 255}, {190, 240, 255}}},
  {FX_ECLIPSE, 9, 11, 100, 128, 115, 0, 0, 30, 124, {{40, 55, 150}, {170, 170, 220}, {110, 110, 180}}},
  {FX_ECLIPSE, 9, 51, 128, 128, 255, 12, 150, 6, 124, {{255, 40, 30}, {255, 235, 225}, {255, 150, 90}}},
};
#else
static const fx_params_t presets[FX_PRESETS] = {  // fluted glass: calm, amber, pink, night, on air
  {1, 9, 32, 128, 128, 255, 0, 0, 15, 105, {{20, 50, 160}, {255, 255, 255}, {90, 110, 255}, {130, 90, 230}, {250, 180, 140}, {20, 26, 90}}},
  {1, 9, 44, 140, 128, 255, 0, 0, 15, 105, {{150, 50, 10}, {255, 255, 255}, {255, 170, 60}, {255, 120, 20}, {255, 220, 150}, {90, 30, 10}}},
  {1, 9, 40, 128, 128, 255, 0, 0, 15, 105, {{140, 20, 90}, {255, 255, 255}, {255, 110, 170}, {200, 60, 200}, {255, 190, 170}, {70, 16, 90}}},
  {1, 9, 10, 100, 90, 150, 0, 0, 30, 120, {{6, 10, 40}, {120, 120, 180}, {40, 50, 130}, {30, 30, 100}, {70, 60, 120}, {6, 8, 36}}},
  {1, 9, 40, 110, 128, 255, 12, 150, 6, 105, {{160, 0, 0}, {255, 230, 220}, {255, 40, 30}, {220, 0, 20}, {255, 120, 60}, {80, 0, 0}}},
};
#endif

static int16_t sinlut[256];
static uint16_t pal[LEVELS * N_IDX];  // RGB565 with the bytes already swapped for the screen; both looks use it
_Static_assert(LEVELS * N_IDX >= E_MIXES * E_STEPS, "the eclipse's colours fit in the shared table");
static uint16_t rows[ROWS][LCD_W];
static int32_t acc[LCD_W], sc[LCD_W], off[LCD_W];
static uint8_t lvl[LCD_W], lvr[LCD_W];  // fluted: each column's brightness step, and its mirror's
static uint8_t col_pane[LCD_W], col_edge[LCD_W];
static int16_t col_u[LCD_W];
static uint8_t tab_panes;
#if FX_WITH_ECLIPSE
static uint16_t tmp[LCD_W];
static uint32_t e_k[256];    // eclipse, per angle: glow widths per 1/16 pixel, times 65536
static uint16_t e_mix[256];  // eclipse, per angle: where that angle's colours start in pal
static int32_t e_r, e_dither;  // eclipse: the rim's radius in 1/16 pixel; how many brightness steps to dither over
static uint32_t eph[4];
#endif

static fx_params_t tgt;
static int32_t cur_col[6][3], cur_amp, cur_sharp, cur_bright, cur_base, cur_speed, cur_depth;  // 8.8 fixed point
static uint32_t ph[7];
static uint32_t last_ms, fps_ms, fps_n;
static bool started, pal_dirty;
static uint8_t pal_style;
static volatile uint32_t look_seq;  // odd while fx_set is writing `pending`
static uint32_t look_taken;
static fx_params_t pending;
volatile uint16_t fx_fps_x10;

typedef struct {
  uint8_t on;
  int16_t x, y, w, h;
  uint16_t colour;
  uint8_t a[FX_TEXT_MAX];
} text_t;
static text_t texts[FX_TEXTS];

// sine of a 16-bit phase (65536 = a full turn), -32767..32767
static inline int32_t isin(uint32_t phase) {
  phase &= 0xFFFF;
  int32_t a = sinlut[phase >> 8], b = sinlut[((phase >> 8) + 1) & 255];
  return a + (((b - a) * (int32_t)(phase & 255)) >> 8);
}

static inline uint16_t rgb_swapped(int r, int g, int b) {
  uint16_t v = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
  return (uint16_t)((v >> 8) | (v << 8));
}

// ---------- text over the light ----------

uint8_t *fx_text_begin(int slot, int x, int y, int w, int h, uint16_t colour) {
  if (slot < 0 || slot >= FX_TEXTS) return NULL;
  text_t *t = &texts[slot];
  if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > LCD_W || y + h > LCD_H) return NULL;
  if (h * ((w + 1) >> 1) > FX_TEXT_MAX) return NULL;
  t->on = 0;  // off until fx_text_end: the picture is about to be overwritten
  t->x = (int16_t)x; t->y = (int16_t)y; t->w = (int16_t)w; t->h = (int16_t)h; t->colour = colour;
  return t->a;
}

void fx_text_end(int slot) {
  if (slot >= 0 && slot < FX_TEXTS && texts[slot].w > 0) texts[slot].on = 1;
}

void fx_text_clear(int slot) {
  for (int i = 0; i < FX_TEXTS; i++)
    if (slot < 0 || slot == i) texts[i].on = 0;
}

static void overlay(int y, uint16_t *r) {
  for (int s = 0; s < FX_TEXTS; s++) {
    const text_t *t = &texts[s];
    if (!t->on || y < t->y || y >= t->y + t->h) continue;
    const uint8_t *row = t->a + (y - t->y) * ((t->w + 1) >> 1);
    const int tr = t->colour >> 11, tg = (t->colour >> 5) & 63, tb = t->colour & 31;
    for (int i = 0; i < t->w; i++) {
      const int al = ((row[i >> 1] >> ((i & 1) ? 0 : 4)) & 15) * 17;  // 0..255
      if (!al) continue;
      uint16_t v = r[t->x + i];
      v = (uint16_t)((v >> 8) | (v << 8));
      int cr = v >> 11, cg = (v >> 5) & 63, cb = v & 31;
      cr += ((tr - cr) * al + 128) >> 8;
      cg += ((tg - cg) * al + 128) >> 8;
      cb += ((tb - cb) * al + 128) >> 8;
      v = (uint16_t)((cr << 11) | (cg << 5) | cb);
      r[t->x + i] = (uint16_t)((v >> 8) | (v << 8));
    }
  }
}

// ---------- fluted ----------

static void tables(int n) {
  tab_panes = (uint8_t)n;
  for (int x = 0; x < LCD_W; x++) {
    int t = x * n, u = ((t % LCD_W) * 256) / LCD_W;  // u: 0..255 across the pane
    col_pane[x] = (uint8_t)(t / LCD_W);
    col_u[x] = (int16_t)(u - 128);
    int e = 184 + ((72 * isin((uint32_t)u << 7)) >> 15);  // panes dim towards their edges
    if (n > 1 && (t % LCD_W) < n) e = e * 5 / 8;          // a hairline where two panes meet
    col_edge[x] = (uint8_t)(e > 255 ? 255 : e);
  }
}

static void pal_fluted(void) {
  for (int s = 0; s < 7; s++) {
    int a = stop_at[s], b = stop_at[s + 1];
    for (int i = a; i <= b; i++) {
      int t = ((i - a) * 256) / (b - a);
      int c[3];
      for (int k = 0; k < 3; k++) {
        int32_t from = s == 0 ? 0 : cur_col[s - 1][k], to = s == 6 ? 0 : cur_col[s][k];
        c[k] = (from + (((to - from) * t) >> 8)) >> 8;
        if (c[k] < 0) c[k] = 0;
        if (c[k] > 255) c[k] = 255;
      }
      for (int l = 0; l < LEVELS; l++)  // * l / 31
        pal[l * N_IDX + i] = rgb_swapped((c[0] * l * 2115) >> 16, (c[1] * l * 2115) >> 16, (c[2] * l * 2115) >> 16);
    }
  }
  for (int l = 0; l < LEVELS; l++) pal[l * N_IDX] = pal[l * N_IDX + N_IDX - 1] = 0;
}

static void fluted(uint32_t dt, int32_t g) {
  if (tgt.panes != tab_panes) tables(tgt.panes);
  uint32_t sp = (uint32_t)(cur_speed >> 8);
  for (int k = 0; k < 6; k++) ph[k] += (uint32_t)(((uint64_t)dt * sp * RATE[k]) >> 5);

  const int n = tab_panes;
  int32_t centre[12], soft[12], envp[12];
  for (int p = 0; p < n; p++) {
    centre[p] = ((2 * p + 1) * 65536) / (2 * n) + (int16_t)JIT[p];
    soft[p] = 256 + ((150 * isin((ph[5] >> 16) + p * 9973u)) >> 15);
    envp[p] = (600 * isin((ph[4] >> 16) + p * 17389u)) >> 15;
  }
  const int32_t amp_px = ((cur_amp >> 8) * 34) >> 7;
  const int32_t base_q8 = ((cur_base >> 8) * LCD_H);  // pixels * 256
  const int32_t sc_base = 80 + (((cur_sharp >> 8) * 11) >> 3);
  const uint32_t p0 = ph[0] >> 16, p1 = ph[1] >> 16, p2 = ph[2] >> 16, p3 = ph[3] >> 16;

  for (int x = 0; x < LCD_W; x++) {
    const int p = col_pane[x];
    const int32_t s = centre[p] + (col_u[x] * LENS) / n;  // where in the scene this column looks
    const int32_t w = isin(((s * 205) >> 8) + p0) * 256 + isin(((s * 384) >> 8) - p1) * 115 + isin(((s * 84) >> 8) + p2) * 205;
    const int32_t crest = base_q8 + (((w >> 4) * amp_px) >> 11);
    const int32_t scx = (sc_base * soft[p]) >> 8;
    sc[x] = scx;
    off[x] = CREST * 256 - (int32_t)(((int64_t)crest * scx) >> 8);
    int32_t env = 3000 + ((1900 * isin(((s * 154) >> 8) + p3)) >> 15) + envp[p];
    if (env < 0) env = 0;
    if (env > 4096) env = 4096;
    const int32_t lv = (((env * col_edge[x]) >> 8) * g) >> 8;       // 0..4064
    int l = (int)(((lv * 496) >> 12) + LDITHER[x & 3]) >> 4;       // 0..31
    if (l > LEVELS - 1) l = LEVELS - 1;
    lvl[x] = (uint8_t)l;
    lvr[x] = (uint8_t)((l * 3) >> 3);
    acc[x] = off[x];
  }

  lcd_window(0, 0, LCD_W, LCD_H);
  for (int y = 0; y < LCD_H; y++) {
    uint16_t *r = rows[y % ROWS];
    const uint8_t *d = BAYER[y & 3];
    if (y < FLOOR_Y) {
      for (int x = 0; x < LCD_W; x++) {
        int32_t i = (acc[x] + d[x & 3]) >> 8;
        if ((uint32_t)i >= N_IDX) i = 0;
        r[x] = pal[lvl[x] * N_IDX + i];
        acc[x] += sc[x];
      }
    } else {  // the mirror: the rows above the floor, squeezed and dimmer
      const int32_t yy = FLOOR_Y - 2 * (y - FLOOR_Y);
      for (int x = 0; x < LCD_W; x++) {
        int32_t i = (off[x] + yy * sc[x] + d[x & 3]) >> 8;
        if ((uint32_t)i >= N_IDX) i = 0;
        r[x] = pal[lvr[x] * N_IDX + i];
      }
    }
    overlay(y, r);
    if (y % ROWS == ROWS - 1) lcd_pixels((const uint8_t *)rows, sizeof rows);
  }
}

#if FX_WITH_ECLIPSE
// ---------- eclipse ----------

static void pal_eclipse(void) {
  for (int m = 0; m < E_MIXES; m++) {
    int base[3], core[3];
    for (int k = 0; k < 3; k++) {
      base[k] = ((cur_col[2][k] * (E_MIXES - 1 - m) + cur_col[0][k] * m) / (E_MIXES - 1)) >> 8;
      core[k] = cur_col[1][k] >> 8;
    }
    uint16_t *p = &pal[m * E_STEPS];
    for (int j = 0; j < 128; j++)  // * j / 127
      p[j] = rgb_swapped((base[0] * j * 129) >> 14, (base[1] * j * 129) >> 14, (base[2] * j * 129) >> 14);
    for (int j = 128; j < E_STEPS; j++) {
      const int t = j - 127;  // 1..64
      p[j] = rgb_swapped(base[0] + (((core[0] - base[0]) * t) >> 6), base[1] + (((core[1] - base[1]) * t) >> 6),
                         base[2] + (((core[2] - base[2]) * t) >> 6));
    }
    p[0] = 0;
  }
}

// One row of the eclipse: dyi rows from the centre line, above it or below.
static void eclipse_row(int dyi, bool above, int32_t gain, const uint8_t *d, uint16_t *out) {
  const uint16_t *dist = fx_dist[dyi];
  const uint8_t *ang = fx_ang[dyi];
  for (int x = 0; x < LCD_W; x++) {
    const bool left = x < E_CX;
    const int dxi = left ? E_CX - 1 - x : x - E_CX;
    const uint8_t a = ang[dxi];
    // the angle all the way round, 256 to the turn, clockwise from the right as the screen shows it
    const uint8_t th = above ? (left ? (uint8_t)(128 + a) : (uint8_t)(256 - a)) : (left ? (uint8_t)(128 - a) : a);
    const int32_t e = (int32_t)dist[dxi] - e_r;
    uint32_t k = ((uint32_t)(e < 0 ? -e : e) * e_k[th]) >> 16;
    if (e < 0) k = (k * 957) >> 8;  // the glow falls away much faster inside the rim
    int32_t ew = e - 16;
    if (ew < 0) ew = -ew;
    uint32_t j = (k < 128 ? (uint32_t)(fx_glow[k] >> 1) : 0u) + (ew < 160 ? (uint32_t)(fx_rim[ew] >> 2) : 0u);  // 0..190
    if (!j) { out[x] = 0; continue; }
    // The screen has far fewer shades of a colour than there are brightness steps, so the glow
    // would show as bands: dither over a whole shade (not in the white-hot rim, which has enough).
    j *= (uint32_t)gain;
    j = (j + d[x & 3] * (uint32_t)(j < (112u << 8) ? e_dither : 1)) >> 8;
    out[x] = pal[e_mix[th] + j];
  }
}

static void eclipse(uint32_t dt, int32_t g) {
  uint32_t sp = (uint32_t)(cur_speed >> 8);
  for (int k = 0; k < 4; k++) eph[k] += (uint32_t)(((uint64_t)dt * sp * ERATE[k]) >> 5);
  const uint32_t p0 = eph[0] >> 16, p1 = eph[1] >> 16, p2 = eph[2] >> 16, p3 = eph[3] >> 16;
  const int32_t amp = cur_amp >> 8;
  int32_t sharp = cur_sharp >> 8;
  if (sharp < 32) sharp = 32;
  e_r = (cur_base >> 8) * 8;
  if (e_r < 320) e_r = 320;    // 20 pixels
  if (e_r > 1280) e_r = 1280;  // 80 pixels
  int32_t top = 127;           // the strongest channel of the ring's two colours
  for (int k = 0; k < 3; k++) {
    if ((cur_col[0][k] >> 8) > top) top = cur_col[0][k] >> 8;
    if ((cur_col[2][k] >> 8) > top) top = cur_col[2][k] >> 8;
  }
  e_dither = 1016 / top;       // brightness steps to one shade of the screen's 32: 4..8

  for (uint32_t th = 0; th < 256; th++) {
    // the glow's width at this angle, in pixels * 256: 7.2, give or take a flicker of two waves
    int32_t fl = (1229 * isin(th * 768u + p0) + 794 * isin(th * 1280u - p1)) >> 15;
    int32_t w = 1843 + ((fl * amp) >> 7);
    if (w < 742) w = 742;
    w = (w * 128) / sharp;
    if (w < 512) w = 512;
    if (w > 8192) w = 8192;
    e_k[th] = 33554432u / (uint32_t)w;  // 2 * 65536 * 256 / w: a glow width is 32 steps of fx_glow
    int32_t m = (8 * 32768 + 15 * (isin(th * 512u + p2) >> 1)) >> 15;
    if (m < 0) m = 0;
    if (m > E_MIXES - 1) m = E_MIXES - 1;
    e_mix[th] = (uint16_t)(m * E_STEPS);
  }

  const int32_t g256 = g + (g >> 7);  // 0..256
  lcd_window(0, 0, LCD_W, LCD_H);
  for (int y = 0; y < LCD_H; y++) {
    uint16_t *r = rows[y % ROWS];
    const uint8_t *d = BAYER[y & 3];
    if (y < E_FLOOR) {
      eclipse_row(y < E_CY ? E_CY - 1 - y : y - E_CY, y < E_CY, g256, d, r);
    } else {  // the mirror: the rows above the floor again, squeezed, dimmer and rippling
      const int below = y - E_FLOOR;
      const int ys = E_FLOOR - ((below * 435) >> 8);
      const int32_t gain = (g256 * (128 - ((below * 246) >> 8))) >> 8;
      const int shift = (int)((isin((uint32_t)y * 2900u + p3) * below) >> 19);
      eclipse_row(ys < E_CY ? E_CY - 1 - ys : ys - E_CY, ys < E_CY, gain, d, tmp);
      for (int x = 0; x < LCD_W; x++) {
        const int xs = x + shift;
        r[x] = (unsigned)xs < LCD_W ? tmp[xs] : 0;
      }
    }
    overlay(y, r);
    if (y % ROWS == ROWS - 1) lcd_pixels((const uint8_t *)rows, sizeof rows);
  }
}

#endif

// ---------- shared ----------

// moves cur a part of the way to target; true while it is still moving
static bool ease(int32_t *cur, int32_t target, int32_t a) {
  int32_t d = target - *cur;
  if (!d) return false;
  int32_t step = (d * a) >> 8;
  if (!step) step = d > 0 ? 1 : -1;
  *cur += step;
  return true;
}

void fx_init(void) {
  for (int p = 0; p < 256; p++) {  // Bhaskara's sine: within 0.2 % of the real one
    uint32_t h = (uint32_t)p & 127, n = h * (128 - h);
    int32_t s = (int32_t)((16u * n * 32767u) / (81920u - 4u * n));
    sinlut[p] = (int16_t)(p < 128 ? s : -s);
  }
  tgt = presets[0];
  for (int i = 0; i < 6; i++)
    for (int k = 0; k < 3; k++) cur_col[i][k] = tgt.col[i][k] << 8;
  cur_amp = tgt.amp << 8;
  cur_sharp = tgt.sharp << 8;
  cur_bright = 0;  // the light comes up from black
  cur_base = tgt.base << 8;
  cur_speed = tgt.speed << 8;
  cur_depth = 0;
  tables(tgt.panes);
  pal_dirty = true;
}

// May be called from another task than the one that draws: the look is picked up at the next frame.
void fx_set(const fx_params_t *p) {
  look_seq++;
  pending = *p;
  look_seq++;
}

void fx_preset(int n) {
  if (n < 0 || n >= FX_PRESETS) n = 0;
  fx_set(&presets[n]);
}

void fx_frame(uint32_t now, const volatile bool *active) {
  if (!lcd_try_lock(500)) return;
  if (!*active || !lcd_ready()) { lcd_unlock(); started = false; return; }

  uint32_t seq = look_seq;
  if (seq != look_taken && !(seq & 1)) {
    fx_params_t p = pending;
    if (look_seq == seq) {  // not written to while we copied it (if it was, it comes next frame)
      look_taken = seq;
      if (p.panes < 1) p.panes = 1;
      if (p.panes > 12) p.panes = 12;
      if (p.on != FX_FLUTED) p.on = FX_WITH_ECLIPSE ? FX_ECLIPSE : FX_FLUTED;
      tgt = p;
    }
  }

  uint32_t dt = started ? now - last_ms : 0;
  if (dt > 100) dt = 100;
  last_ms = now;
  if (!started) { started = true; fps_ms = now; fps_n = 0; }

  // ease towards the look that was asked for
  int32_t a = (int32_t)((dt * 768) / (tgt.fade * 100u + 1));  // about 95 % of the way in the fade time
  if (a > 256) a = 256;
  if (a < 1 && dt) a = 1;
  if (dt) {
    for (int i = 0; i < 6; i++)
      for (int k = 0; k < 3; k++)
        if (ease(&cur_col[i][k], tgt.col[i][k] << 8, a)) pal_dirty = true;
    ease(&cur_amp, tgt.amp << 8, a);
    ease(&cur_sharp, tgt.sharp << 8, a);
    ease(&cur_bright, tgt.bright << 8, a);
    ease(&cur_base, tgt.base << 8, a);
    ease(&cur_speed, tgt.speed << 8, a);
    ease(&cur_depth, tgt.pulse_depth << 8, a);
  }
  if (pal_dirty || pal_style != tgt.on) {
#if FX_WITH_ECLIPSE
    if (tgt.on == FX_FLUTED) pal_fluted(); else pal_eclipse();
#else
    pal_fluted();
#endif
    pal_style = tgt.on;
    pal_dirty = false;
  }

  ph[6] += (uint32_t)((uint64_t)dt * tgt.pulse_rate * 214748u);
  int32_t g = cur_bright >> 8;
  int32_t depth = cur_depth >> 8;
  if (depth) g = (g * (256 - ((depth * (32767 - isin(ph[6] >> 16))) >> 16))) >> 8;

#if FX_WITH_ECLIPSE
  if (tgt.on == FX_FLUTED) fluted(dt, g); else eclipse(dt, g);
#else
  fluted(dt, g);
#endif
  lcd_unlock();

  fps_n++;
  if (now - fps_ms >= 1000) {
    fx_fps_x10 = (uint16_t)((fps_n * 10000u) / (now - fps_ms));
    fps_ms = now;
    fps_n = 0;
  }
}
