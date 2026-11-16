// Generates the web app PNG icons (192 & 512 px) with no dependencies: white helmet on orange.
import { deflateSync } from 'node:zlib'
import { writeFileSync, mkdirSync } from 'node:fs'
import { join, dirname } from 'node:path'
import { fileURLToPath } from 'node:url'

const OUT = join(dirname(fileURLToPath(import.meta.url)), '..', 'public', 'icons')
mkdirSync(OUT, { recursive: true })

const CRC_TABLE = Array.from({ length: 256 }, (_, n) => {
  let c = n
  for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1
  return c >>> 0
})
function crc32 (buf) {
  let c = 0xffffffff
  for (const b of buf) c = CRC_TABLE[(c ^ b) & 0xff] ^ (c >>> 8)
  return (c ^ 0xffffffff) >>> 0
}
function chunk (type, data) {
  const len = Buffer.alloc(4); len.writeUInt32BE(data.length)
  const td = Buffer.concat([Buffer.from(type), data])
  const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(td))
  return Buffer.concat([len, td, crc])
}

function makeIcon (size) {
  const px = Buffer.alloc(size * (size * 4 + 1))
  const orange = [232, 115, 12], white = [255, 255, 255], dark = [40, 30, 20]
  const cx = size / 2, s = size / 192
  for (let y = 0; y < size; y++) {
    px[y * (size * 4 + 1)] = 0
    for (let x = 0; x < size; x++) {
      let c = orange
      const dx = x - cx, dy = y - 112 * s
      // Helmet dome (half ellipse)
      if (dy <= 0 && (dx * dx) / (58 * s) ** 2 + (dy * dy) / (54 * s) ** 2 <= 1) c = white
      // Helmet brim
      if (y >= 112 * s && y <= 126 * s && Math.abs(dx) <= 74 * s) c = white
      // Dome centre ridge
      if (Math.abs(dx) <= 6 * s && dy <= -6 * s && dy >= -54 * s && (dx * dx) / (58 * s) ** 2 + (dy * dy) / (54 * s) ** 2 <= 1) c = dark
      // Pulse wave underneath
      const wy = 150 * s
      const t = (x - 40 * s) / s
      let pulseY = wy
      if (t > 40 && t < 50) pulseY = wy - (t - 40) * 2.2 * s
      else if (t >= 50 && t < 62) pulseY = wy - 22 * s + (t - 50) * 3.6 * s
      else if (t >= 62 && t < 70) pulseY = wy + 21 * s - (t - 62) * 2.6 * s
      if (x >= 40 * s && x <= 152 * s && Math.abs(y - pulseY) <= 4 * s) c = white
      const i = y * (size * 4 + 1) + 1 + x * 4
      px[i] = c[0]; px[i + 1] = c[1]; px[i + 2] = c[2]; px[i + 3] = 255
    }
  }
  const ihdr = Buffer.alloc(13)
  ihdr.writeUInt32BE(size, 0); ihdr.writeUInt32BE(size, 4)
  ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0
  return Buffer.concat([
    Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
    chunk('IHDR', ihdr), chunk('IDAT', deflateSync(px)), chunk('IEND', Buffer.alloc(0))
  ])
}

for (const size of [192, 512]) {
  writeFileSync(join(OUT, `icon-${size}.png`), makeIcon(size))
  console.log(`icon-${size}.png created`)
}
