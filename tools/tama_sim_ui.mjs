// tama_sim_ui.mjs -- boots the tama firmware in the FoloToy wasm simulator,
// photographs the glass and the clock-set flow, and saves every shot already
// rotated to the way the panel is mounted (320x240 landscape).
//
//   node tools/tama_sim_ui.mjs <firmware-full.bin> <outDir> [seconds]
//
// The simulator framebuffer is 240x320 portrait; rotating it clockwise gives
// exactly what the eye sees on the toy (BSP_LCD_ROTATED_90 = swap_xy + mirror_x).

import { readFile, writeFile, mkdir } from 'node:fs/promises';
import { deflateSync } from 'node:zlib';
import { pathToFileURL } from 'node:url';
import path from 'node:path';

const SIM = '<workstation>/passport-sim/FoloToy-Passport-Simulator-main';
const { initSync, WasmEmulator } = await import(pathToFileURL(path.join(SIM, 'public/wasm/pkg/esp_emu.js')).href);
const { AiPassportBoard } = await import(pathToFileURL(path.join(SIM, 'public/wasm/ai-passport-board.js')).href);

const fwPath = process.argv[2];
const outDir = process.argv[3] || '.';
await mkdir(outDir, { recursive: true });

const firmware = await readFile(fwPath);
const wasm = initSync({ module: await readFile(path.join(SIM, 'public/wasm/pkg/esp_emu_bg.wasm')) });
const emulator = new WasmEmulator('esp32c3');
emulator.load_default_rom();
emulator.set_boot_from_rom(true);
emulator.set_wifi_config('Emulator Host Bridge', '');
emulator.load_firmware(firmware);

let frames = 0;
const board = new AiPassportBoard(wasm, { emulator, onFrame() { frames++; }, onAudio() {} });
board.releaseButtons();

/* ---- PNG ---------------------------------------------------------------- */
function crc32b(buf) {
  let c, crc = 0xFFFFFFFF;
  for (let n = 0; n < buf.length; n++) {
    c = (crc ^ buf[n]) & 0xFF;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
    crc = c ^ (crc >>> 8);
  }
  return (crc ^ 0xFFFFFFFF) >>> 0;
}
function chunk(type, data) {
  const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
  const td = Buffer.concat([Buffer.from(type, 'ascii'), data]);
  const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32b(td));
  return Buffer.concat([len, td, crc]);
}
function encodePng(rgba, w, h) {
  const raw = Buffer.alloc((w * 4 + 1) * h);
  for (let y = 0; y < h; y++) {
    raw[y * (w * 4 + 1)] = 0;
    Buffer.from(rgba.buffer, rgba.byteOffset + y * w * 4, w * 4).copy(raw, y * (w * 4 + 1) + 1);
  }
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4);
  ihdr[8] = 8; ihdr[9] = 6;
  return Buffer.concat([
    Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]),
    chunk('IHDR', ihdr), chunk('IDAT', deflateSync(raw, { level: 6 })), chunk('IEND', Buffer.alloc(0)),
  ]);
}
const SW = 240, SH = 320, DW = 320, DH = 240;
function rotateCW(src) {
  const out = new Uint8Array(DW * DH * 4);
  for (let y = 0; y < DH; y++) {
    for (let x = 0; x < DW; x++) {
      const sx = y, sy = SH - 1 - x;
      const s = (sy * SW + sx) * 4, d = (y * DW + x) * 4;
      out[d] = src[s]; out[d + 1] = src[s + 1]; out[d + 2] = src[s + 2]; out[d + 3] = 255;
    }
  }
  return out;
}

const shots = [];
async function shot(tag) {
  const png = encodePng(rotateCW(board.display.framebuffer), DW, DH);
  const file = path.join(outDir, `${tag}.png`);
  await writeFile(file, png);
  shots.push(tag);
  console.log(`[shot] ${tag}  t=${(emulator.cycles() / 160e6).toFixed(1)}s`);
}

/* ---- emulation ---------------------------------------------------------- */
let uartBuf = '';
const lines = [];
function drain() {
  let nl;
  while ((nl = uartBuf.indexOf('\n')) >= 0) {
    const line = uartBuf.slice(0, nl).replace(/\r$/, '');
    uartBuf = uartBuf.slice(nl + 1);
    if (!line.trim()) continue;
    lines.push(line);
    if (/tama|rom |NO ROM/.test(line)) console.log('  [uart] ' + line);
  }
}
function runUntil(seconds) {
  const target = seconds * 160e6;
  while (emulator.cycles() < target) {
    const u = emulator.run_batch(200_000);
    if (u) { uartBuf += u; drain(); }
    board.drain();
  }
}
async function press(name, hold = 0.4, gap = 0.4) {
  board.setButton(name, true);
  runUntil(emulator.cycles() / 160e6 + hold);
  board.setButton(name, false);
  runUntil(emulator.cycles() / 160e6 + gap);
}

/* ---- scenario -----------------------------------------------------------
 * P1 key map (firmware): A(mask 4)=UP, B(mask 2)=DOWN, C(mask 1)=OK.
 * A P1 boots to the egg; B opens SET TIME, A advances the blinking field,
 * B moves to the next field, B again confirms and the egg starts to hatch.
 */
runUntil(2.5);
await shot('00_boot');
if (process.argv[4] === 'boot') {
  console.log('boot-only run, stopping');
  process.exit(0);
}

await press('DOWN', 0.5, 0.6);       // B: enter clock set
await shot('01_settime');

for (let i = 0; i < 3; i++) await press('UP', 0.3, 0.3);   // A: advance hour
await shot('02_hour');

await press('DOWN', 0.3, 0.4);       // B: next field (minutes)
await press('UP', 0.3, 0.3);         // A: advance minutes
await shot('03_minute');

await press('DOWN', 0.3, 0.6);       // B: confirm
await shot('04_confirmed');

await press('UP', 0.4, 0.5);         // A: first icon press
await shot('05_after_a');

// settings panel: long OK (>3 s) opens it from inside the game
await press('OK', 3.4, 0.8);
await shot('06_menu');
await press('UP', 0.3, 0.3);         // A: cursor SKIP TIME -> PLAY TIME
await press('UP', 0.3, 0.3);         // A: PLAY TIME -> ROM
await shot('07_menu_rom_row');
await press('DOWN', 0.3, 0.6);       // open the slot list
await shot('08_rom_list');
await press('UP', 0.3, 0.3);         // A: slot 0 -> 1
await shot('10_slot1');
await press('DOWN', 0.4, 1.5);       // B: boot slot 1
await shot('11_booted_slot1');

await press('OK', 0.3, 0.6);         // C: back
await press('OK', 0.3, 0.6);         // C: close
await shot('09_closed');
console.log('\nshots: ' + shots.join(', '));
const interesting = lines.filter((l) => /rom |clock|panel|NO ROM|hatch/.test(l));
console.log(interesting.slice(-15).join('\n'));

