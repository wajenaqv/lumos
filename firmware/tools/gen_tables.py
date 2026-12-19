# Writes firmware/main/fx_tables.c: distance and angle from the eclipse's centre for one
# quarter of the screen, and the two brightness curves. Run: python tools/gen_tables.py
import math, os
W, H = 120, 94   # quarter size: columns from the centre line, rows from the centre line
out = ['// Made by tools/gen_tables.py. Do not edit.', '#include "fx_tables.h"', '']
out.append('// distance from the centre in 1/16 pixel, [row][column], both counted from the centre outwards')
out.append('const uint16_t fx_dist[FX_QH][FX_QW] = {')
for y in range(H):
    out.append('  {' + ','.join(str(round(16 * math.hypot(x + .5, y + .5))) for x in range(W)) + '},')
out.append('};')
out.append('// angle within the quarter, 0 (along the row) .. 64 (along the column)')
out.append('const uint8_t fx_ang[FX_QH][FX_QW] = {')
for y in range(H):
    out.append('  {' + ','.join(str(round(math.atan2(y + .5, x + .5) / (math.pi / 2) * 64)) for x in range(W)) + '},')
out.append('};')
out.append('// the glow: 255 * exp(-0.5 * (k / 32)^2)')
out.append('const uint8_t fx_glow[128] = {' + ','.join(str(round(255 * math.exp(-0.5 * (k / 32) ** 2))) for k in range(128)) + '};')
out.append('// the white rim: 255 * exp(-0.54 * pixels), index in 1/16 pixel')
out.append('const uint8_t fx_rim[160] = {' + ','.join(str(round(255 * math.exp(-0.54 * k / 16))) for k in range(160)) + '};')
p = os.path.join(os.path.dirname(__file__), '..', 'main', 'fx_tables.c')
open(p, 'w', newline='\n').write('\n'.join(out) + '\n')
print('wrote', os.path.normpath(p), os.path.getsize(p), 'bytes of source')
