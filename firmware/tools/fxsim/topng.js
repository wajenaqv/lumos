// raw RGB565 frames (240x240, high byte first) -> one PNG sheet.  bun topng.js out.raw sheet.png [columns]
import { deflateSync, crc32 } from "node:zlib";
const [src, dst, colsArg] = process.argv.slice(2);
const raw = new Uint8Array(await Bun.file(src).arrayBuffer());
const W = 240, H = 240, n = raw.length / (W * H * 2), cols = Number(colsArg ?? 7), only = process.argv[5] !== undefined ? Number(process.argv[5]) : -1, rowsN = Math.ceil(n / cols), G = 6;
const SW = cols * (W + G) + G, SH = rowsN * (H + G) + G;
const img = Buffer.alloc(SH * (SW * 3 + 1), 40);
for (let y = 0; y < SH; y++) img[y * (SW * 3 + 1)] = 0;
for (let f = 0; f < n; f++) {
  const ox = G + (f % cols) * (W + G), oy = G + Math.floor(f / cols) * (H + G);
  for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) {
    const i = (f * W * H + y * W + x) * 2, v = (raw[i] << 8) | raw[i + 1];
    const o = (oy + y) * (SW * 3 + 1) + 1 + (ox + x) * 3;
    img[o] = ((v >> 11) * 255 / 31) | 0; img[o + 1] = (((v >> 5) & 63) * 255 / 63) | 0; img[o + 2] = ((v & 31) * 255 / 31) | 0;
  }
}
const chunk = (t, d) => { const b = Buffer.alloc(12 + d.length); b.writeUInt32BE(d.length, 0); b.write(t, 4); d.copy(b, 8); b.writeUInt32BE(crc32(b.subarray(4, 8 + d.length)) >>> 0, 8 + d.length); return b; };
const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(SW, 0); ihdr.writeUInt32BE(SH, 4); ihdr[8] = 8; ihdr[9] = 2;
await Bun.write(dst, Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk("IHDR", ihdr), chunk("IDAT", deflateSync(img)), chunk("IEND", Buffer.alloc(0))]));
console.log(`${n} frames -> ${dst} ${SW}x${SH}`);
