// Look-up tables for the eclipse (made by tools/gen_tables.py); they live in flash.
#pragma once
#include <stdint.h>
#define FX_QW 120
#define FX_QH 94
extern const uint16_t fx_dist[FX_QH][FX_QW];
extern const uint8_t fx_ang[FX_QH][FX_QW];
extern const uint8_t fx_glow[128];
extern const uint8_t fx_rim[160];
