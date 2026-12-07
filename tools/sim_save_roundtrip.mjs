// sim_save_roundtrip.mjs -- prove the save export/import round trip without a device.
//
// The wasm emulator runs the very same firmware image (the build_sim.ps1 variant,
// which routes the console to UART0).  For every ROM it uploads the image with
// ROMIN, lets the 60 s autosave fire so NVS holds a real blob, then SAVEOUT ->
// parse -> SAVEIN and requires IMPORTOK.  That covers "every ROM can export and
// import its own save" end to end, including the NVS key scheme.
//
//   node tools\sim_save_roundtrip.mjs
import { readFile } from 'node:fs/promises';
import { pathToFileURL } from 'node:url';
import path from 'node:path';

const SIM = '<workstation>/passport-sim/FoloToy-Passport-Simulator-main';
const FW = process.argv[2] || '<workspace>/tama-passport/docs/shots/sim_full.bin';
const ROMS = '<workstation>/Desktop/dsh sth/tama dg roms/tama roms';
const SLOTS = [
  { slot: 0, name: 'P1', file: 'TamagotchiP1.bin' },
  { slot: 1, name: 'P2', file: 'TamagotchiP2.bin' },
  { slot: 2, name: 'ANGEL', file: 'TamagotchiAngel.bin' },
];
const CYCLES_PER_MS = 160e3;   // esp32c3 runs at 160 MHz in the emulator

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

function pump(ms) {
  const target = emulator.cycles() + ms * CYCLES_PER_MS;
  let out = '';
  while (emulator.cycles() < target) {
    out += emulator.run_batch(100_000);
    board.drain();
  }
  return out;
}

let log = '';
const enc = new TextEncoder();
// uart_input wants a Uint8Array; a JS string is silently turned into an empty
// buffer by the wasm-bindgen shim, which looks exactly like a dead console.
function send(line) { emulator.uart_input(enc.encode(line + '\r\n')); }

function waitFor(re, timeoutMs = 20000) {
  const end = emulator.cycles() + timeoutMs * CYCLES_PER_MS;
  while (emulator.cycles() < end) {
    const chunk = pump(50);
    log += chunk;
    if (re.test(log)) return true;
    log = log.slice(-20000);         // keep enough tail to hold a whole SAVEOUT block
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

function hexLines(buf, per = 16) {
  const out = [];
  for (let i = 0; i < buf.length; i += per) {
    let s = '';
    for (let k = i; k < Math.min(i + per, buf.length); k++) s += buf[k].toString(16).padStart(2, '0');
    out.push(s);
  }
  return out;
}

pump(3000);                            // boot the firmware
send('ROMINFO');
waitFor(/ROMCUR/, 4000);

const report = [];
for (const entry of SLOTS) {
  const buf = await readFile(path.join(ROMS, entry.file));
  const crc = crc32(buf).toString(16).padStart(8, '0');
  log = '';

  // ---- upload the ROM ----------------------------------------------------
  send(`ROMIN ${entry.slot} ${buf.length} ${crc} ${entry.name}`);
  if (!waitFor(/ROMREADY/, 10000)) { report.push({ ...entry, stage: 'romin-ready', ok: false }); continue; }
  for (const line of hexLines(buf)) { send(line); pump(4); }
  send('ROMEND');
  if (!waitFor(/ROMOK|ROMBAD/, 30000)) { report.push({ ...entry, stage: 'romin', ok: false }); continue; }
  pump(1500);

  // ---- let the autosave write a blob ------------------------------------
  pump(62000);                         // SAVE_INTERVAL_US is 60 s
  log = '';
  send('SAVEOUT');
  waitFor(/SAVEEND|SAVEEMPTY|SAVEMISMATCH/, 15000);

  const begin = log.match(/SAVEBEGIN\s+(\S+)\s+(\d+)\s+([0-9a-f]{8})/);  if (!begin) {
    const why = (log.match(/SAVE[A-Z]+.*/) || ['no SAVEBEGIN'])[0].trim();
    report.push({ ...entry, stage: 'export', ok: false, note: why });
    continue;
  }
  const declared = Number(begin[2]);
  const after = log.slice(log.indexOf(begin[0]) + begin[0].length);
  const hex = [];
  for (const raw of after.split(/\r?\n/)) {
    const t = raw.trim();
    if (/^SAVEEND/.test(t)) break;
    if (/^[0-9a-f]+$/.test(t) && t.length % 2 === 0) hex.push(t);
  }
  const bytes = hex.reduce((n, l) => n + l.length / 2, 0);

  // ---- feed it back ------------------------------------------------------
  // Let the export's 42 lines drain first: feeding SAVEIN while the console is
  // still pushing hex overflows the RX FIFO and the header line is what gets
  // dropped, which looks exactly like a broken parser.
  pump(2500);
  log = '';
  send('SAVEIN');
  const ready = waitFor(/IMPORTREADY/, 12000);
  let beginSeen = false;
  if (ready) {
    pump(800);
    // Probe first: does the device even see the header line?
    send(begin[0]);
    pump(800);
    beginSeen = /import: begin/.test(log);
    for (const line of hex) { send(line); pump(40); }
    send('SAVEEND');
  }
  const verdict = ready ? waitFor(/IMPORTOK|IMPORTBAD|IMPORTFAIL/, 30000) : false;
  const result = (log.match(/IMPORT(OK|BAD|FAIL)[^\r\n]*/) || ['none'])[0].trim();
  if (!ready || !verdict) {
    console.log(`[diag ${entry.name}] ready=${ready} begin=${beginSeen} verdict=${verdict}`);
    console.log(log.slice(-1200));
  }

  report.push({
    ...entry,
    stage: 'roundtrip',
    bytes: `${bytes}/${declared}`,
    state_crc: begin[3],
    result,
    ok: verdict && /IMPORTOK/.test(log),
  });
  pump(500);
}

console.log('\n=== save round trip (wasm emulator) ===');
for (const r of report) {
  console.log(`${r.name.padEnd(6)} slot ${r.slot}  ${r.ok ? 'OK  ' : 'FAIL'}  ` +
    `${r.stage}  ${r.bytes || ''} ${r.state_crc || ''} ${r.result || r.note || ''}`);
}
const bad = report.filter(r => !r.ok).length;
console.log(`\n${report.length - bad}/${report.length} ROMs round-tripped`);
process.exit(bad ? 1 : 0);

