#!/usr/bin/env node
/* Generates the 512x512 PS5 Volume Bridge media tile icon.
 * No dependencies; outputs upstream/source/fps_monitor/assets/volbridge_icon0.png */
'use strict';
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');

const W = 512, H = 512, SS = 2;
const SW = W * SS, SH = H * SS;
const buf = new Float32Array(SW * SH * 4); // premultiplied RGBA, 0..1

function blend(x, y, r, g, b, a) {
  if (x < 0 || y < 0 || x >= SW || y >= SH || a <= 0) return;
  const i = (y * SW + x) * 4;
  const ia = 1 - a;
  buf[i] = r * a + buf[i] * ia;
  buf[i + 1] = g * a + buf[i + 1] * ia;
  buf[i + 2] = b * a + buf[i + 2] * ia;
  buf[i + 3] = a + buf[i + 3] * ia;
}
function rgb(hex) {
  const n = parseInt(hex.slice(1), 16);
  return [((n >> 16) & 255) / 255, ((n >> 8) & 255) / 255, (n & 255) / 255];
}
function roundRect(x0, y0, x1, y1, rad, draw) {
  x0 *= SS; y0 *= SS; x1 *= SS; y1 *= SS; rad *= SS;
  const ix0 = Math.floor(x0), ix1 = Math.ceil(x1), iy0 = Math.floor(y0), iy1 = Math.ceil(y1);
  for (let y = iy0; y < iy1; y++) {
    for (let x = ix0; x < ix1; x++) {
      const px = x + 0.5, py = y + 0.5;
      const cx = Math.max(x0 + rad, Math.min(px, x1 - rad));
      const cy = Math.max(y0 + rad, Math.min(py, y1 - rad));
      const dx = px - cx, dy = py - cy;
      if (dx * dx + dy * dy <= rad * rad) {
        const t = (py - y0) / (y1 - y0);
        draw(px / SS, py / SS, t);
      }
    }
  }
}
function circle(cx, cy, rad, draw) {
  cx *= SS; cy *= SS; rad *= SS;
  const ix0 = Math.floor(cx - rad), ix1 = Math.ceil(cx + rad);
  const iy0 = Math.floor(cy - rad), iy1 = Math.ceil(cy + rad);
  for (let y = iy0; y < iy1; y++) {
    for (let x = ix0; x < ix1; x++) {
      const dx = x + 0.5 - cx, dy = y + 0.5 - cy;
      if (dx * dx + dy * dy <= rad * rad) draw(x, y);
    }
  }
}
function fillPercent(x, y, c, a) {
  blend(Math.floor(x * SS), Math.floor(y * SS), c[0], c[1], c[2], a);
}
function poly(points, c, a = 1) {
  const xs = points.map(p => p[0]), ys = points.map(p => p[1]);
  const x0 = Math.floor(Math.min(...xs) * SS), x1 = Math.ceil(Math.max(...xs) * SS);
  const y0 = Math.floor(Math.min(...ys) * SS), y1 = Math.ceil(Math.max(...ys) * SS);
  for (let y = y0; y < y1; y++) {
    for (let x = x0; x < x1; x++) {
      const px = (x + 0.5) / SS, py = (y + 0.5) / SS;
      let inside = false;
      for (let i = 0, j = points.length - 1; i < points.length; j = i++) {
        const xi = points[i][0], yi = points[i][1], xj = points[j][0], yj = points[j][1];
        if (((yi > py) !== (yj > py)) && (px < (xj - xi) * (py - yi) / (yj - yi) + xi)) inside = !inside;
      }
      if (inside) blend(x, y, c[0], c[1], c[2], a);
    }
  }
}
function rect(x0, y0, x1, y1, c, a = 1) {
  for (let y = Math.floor(y0 * SS); y < Math.ceil(y1 * SS); y++)
    for (let x = Math.floor(x0 * SS); x < Math.ceil(x1 * SS); x++)
      blend(x, y, c[0], c[1], c[2], a);
}

// Background rounded square with vertical gradient.
const top = rgb('#1b2b45'), bot = rgb('#0a1423');
roundRect(0, 0, 512, 512, 96, (x, y, t) => {
  const c = [0, 0, 0];
  for (let k = 0; k < 3; k++) c[k] = top[k] + (bot[k] - top[k]) * t;
  // subtle radial glow near the speaker
  const d = Math.hypot(x - 230, y - 256) / 330;
  const g = Math.max(0, 1 - d) * 0.12;
  blend(Math.floor(x * SS), Math.floor(y * SS), c[0] + 0.15 * g, c[1] + 0.35 * g, c[2] + 0.7 * g, 1);
});

// Speaker body (white) and cone.
const white = rgb('#f3f8ff');
rect(122, 222, 180, 290, white);
// Soften the speaker body corners with round caps.
for (let i = 0; i < 4; i++) {
  circle(122 + (i & 1) * 58, 222 + (i >> 1) * 68, 8, (x, y) => blend(x, y, white[0], white[1], white[2], 1));
}
poly([[166, 226], [264, 154], [264, 358], [166, 286]], white);
// Round the cone corners.
circle(166, 226, 7, (x, y) => blend(x, y, white[0], white[1], white[2], 1));
circle(166, 286, 7, (x, y) => blend(x, y, white[0], white[1], white[2], 1));
circle(264, 154, 8, (x, y) => blend(x, y, white[0], white[1], white[2], 1));
circle(264, 358, 8, (x, y) => blend(x, y, white[0], white[1], white[2], 1));

// Sound waves: thick arcs with round caps.
function wave(radius, a0, a1, width, color) {
  const steps = Math.ceil((a1 - a0) * radius / 1.2);
  for (let i = 0; i <= steps; i++) {
    const ang = a0 + (a1 - a0) * i / steps;
    const cx = 270 + Math.cos(ang) * radius;
    const cy = 256 + Math.sin(ang) * radius;
    circle(cx, cy, width / 2, (x, y) => blend(x, y, color[0], color[1], color[2], 1));
  }
}
const wave1 = rgb('#4f9cf9'), wave2 = rgb('#63b7ff'), wave3 = rgb('#9ad6ff');
wave(74, -0.72, 0.72, 20, wave1);
wave(122, -0.68, 0.68, 20, wave2);
wave(170, -0.62, 0.62, 20, wave3);

// Downsample 2x2 with alpha weighting, then write PNG.
const out = Buffer.alloc(W * H * 4);
for (let y = 0; y < H; y++) {
  for (let x = 0; x < W; x++) {
    let a = 0, r = 0, g = 0, b = 0;
    for (let sy = 0; sy < SS; sy++) for (let sx = 0; sx < SS; sx++) {
      const i = ((y * SS + sy) * SW + (x * SS + sx)) * 4;
      const pa = buf[i + 3];
      a += pa; r += buf[i]; g += buf[i + 1]; b += buf[i + 2];
    }
    const o = (y * W + x) * 4;
    const avgA = a / (SS * SS);
    out[o + 3] = Math.round(Math.max(0, Math.min(1, avgA)) * 255);
    if (a > 0) {
      out[o] = Math.round(Math.max(0, Math.min(1, r / a)) * 255);
      out[o + 1] = Math.round(Math.max(0, Math.min(1, g / a)) * 255);
      out[o + 2] = Math.round(Math.max(0, Math.min(1, b / a)) * 255);
    }
  }
}
function crc32(data) {
  let c, crc = 0xffffffff;
  for (let n = 0; n < data.length; n++) {
    c = (crc ^ data[n]) & 0xff;
    for (let k = 0; k < 8; k++) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
    crc = (crc >>> 8) ^ c;
  }
  return (crc ^ 0xffffffff) >>> 0;
}
function chunk(type, data) {
  const len = Buffer.alloc(4); len.writeUInt32BE(data.length, 0);
  const td = Buffer.concat([Buffer.from(type, 'ascii'), data]);
  const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(td), 0);
  return Buffer.concat([len, td, crc]);
}
const ihdr = Buffer.alloc(13);
ihdr.writeUInt32BE(W, 0); ihdr.writeUInt32BE(H, 4); ihdr[8] = 8; ihdr[9] = 6;
const raw = Buffer.alloc(H * (1 + W * 4));
for (let y = 0; y < H; y++) {
  raw[y * (1 + W * 4)] = 0;
  out.copy(raw, y * (1 + W * 4) + 1, y * W * 4, (y + 1) * W * 4);
}
const png = Buffer.concat([
  Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]),
  chunk('IHDR', ihdr),
  chunk('IDAT', zlib.deflateSync(raw, { level: 9 })),
  chunk('IEND', Buffer.alloc(0)),
]);
const dest = path.join(__dirname, '..', 'upstream', 'source', 'fps_monitor', 'assets', 'volbridge_icon0.png');
fs.mkdirSync(path.dirname(dest), { recursive: true });
fs.writeFileSync(dest, png);
console.log('wrote', dest, png.length, 'bytes');
