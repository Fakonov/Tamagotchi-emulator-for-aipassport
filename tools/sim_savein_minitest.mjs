// sim_savein_minitest.mjs -- does SAVEIN accept *any* line after IMPORTREADY?
//
// Uploads P1 with ROMIN (a path already proven to work in the emulator), then
// starts SAVEIN and feeds the smallest possible block: header, one byte, end.
// The firmware must answer IMPORTBAD (blob too short / CRC wrong).  If it answers
// IMPORTTIMEOUT 0 instead, the transport between the host and the import loop is
// broken and no amount of blob formatting will help.
//
//   node tools\sim_savein_minitest.mjs
import { readFile } from 'node:fs/promises';
import { pathToFileURL } from 'node:url';
import path from 'node:path';

const SIM = '<workstation>/passport-sim/FoloToy-Passport-Simulator-main';
const FW = process.argv[2] || '<workspace>/tama-passport/docs/shots/sim_full.bin';
const ROMS = '<workstation>/Desktop/dsh sth/tama dg roms/tama roms';

const { initSync, WasmEmulator } = await import(pathToFileURL(path.join(SIM, 'public/wasm/pkg/esp_emu.js')).href);
const { AiPassportBoard } = await import(pathToFileURL(path.join(SIM, 'public/wasm/ai-passport-board.js')).href);

const firmware = await readFile(FW);
const wasm = initSync({ module: await readFile(path.join(SIM, 'public/wasm/pkg/esp_emu_bg.wasm')) });
const emulator = new WasmEmulator('esp32c3');
emulator.load_default_rom();
emulator.set_boot_from_rom(true);
emulator.set_wifi_config('Emulator Host Bridge', '');
emulator.load_firmware(firmware);
const board = new AiPassportBoard(wasm, { emulator, onFrame() {}, onAudio() {} });
board.releaseButtons();

const enc = new TextEncoder();
let log = '';
function pump(ms) {
  const target = emulator.cycles() + ms * 160e3;
  while (emulator.cycles() < target) { log += emulator.run_batch(100_000); board.drain(); }
}
function send(s) { emulator.uart_input(enc.encode(s + '\r\n')); }
function waitFor(re, ms) {
  const end = emulator.cycles() + ms * 160e3;
  while (emulator.cycles() < end) {
    pump(50);
    if (re.test(log)) return true;
  }
  return false;
}
function crc32(buf) {
  let c, crc = 0xFFFFFFFF;
  for (let n = 0; n < buf.length; n++) {
    c = (crc ^ buf[n]) & 0xFF;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
    crc = c ^ (crc >>> 8);
  }
  return (crc ^ 0xFFFFFFFF) >>> 0;
}

pump(4000);
send('ROMINFO');
waitFor(/ROMCUR/, 4000);

const buf = await readFile(path.join(ROMS, 'TamagotchiP1.bin'));
send(`ROMIN 0 ${buf.length} ${crc32(buf).toString(16)} P1`);
console.log('romin ready:', waitFor(/ROMREADY/, 10000));
for (let i = 0; i < buf.length; i += 40) {
  let s = '';
  for (let k = i; k < Math.min(i + 40, buf.length); k++) s += buf[k].toString(16).padStart(2, '0');
  send(s);
  pump(4);
}
send('ROMEND');
console.log('romin done :', waitFor(/ROMOK|ROMBAD/, 30000));
pump(800);

log = '';
send('SAVEIN');
console.log('import ready:', waitFor(/IMPORTREADY/, 10000));
pump(1200);

// smallest possible block: header + 1 byte + end
send('SAVEBEGIN P1 1');
pump(800);
const sawBegin = /import: begin/.test(log);
send('00');
pump(800);
send('SAVEEND');
const done = waitFor(/IMPORTBAD|IMPORTOK|IMPORTFAIL|IMPORTTIMEOUT/, 35000);

console.log('saw begin log:', sawBegin);
console.log('verdict      :', done);
console.log('--- tail ---');
console.log(log.slice(-800));

