// sim_probe.mjs -- boot the sim firmware and dump what the console says.
//   node tools\sim_probe.mjs [seconds]
import { readFile } from 'node:fs/promises';
import { pathToFileURL } from 'node:url';
import path from 'node:path';

const SIM = '<workstation>/passport-sim/FoloToy-Passport-Simulator-main';
const FW = process.argv[3] || '<workspace>/tama-passport/firmware/tama-passport/build-sim/FoloToy-AI-Passport.bin';
const secs = Number(process.argv[2] || 8);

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

let out = '';
const target = emulator.cycles() + secs * 160e6;
while (emulator.cycles() < target) {
  out += emulator.run_batch(100_000);
  board.drain();
}
console.log(`--- ${secs}s, ${out.length} chars ---`);
console.log(out.slice(0, 4000));
console.log('--- tail ---');
console.log(out.slice(-1500));

// try one command and see if it answers
// uart_input takes a Uint8Array -- a plain string silently becomes an empty
// buffer, which is why the first probe looked like a dead console.
emulator.uart_input(new TextEncoder().encode('ROMINFO\r\n'));
let out2 = '';
const t2 = emulator.cycles() + 3 * 160e6;
while (emulator.cycles() < t2) { out2 += emulator.run_batch(100_000); board.drain(); }
console.log('--- after ROMINFO ---');
console.log(out2.slice(-1200));

