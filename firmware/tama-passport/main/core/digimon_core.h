/*
 * digimon_core.h -- Epson E0C6S48 (E0C6200) emulator core, C99.
 *
 * Portable: no dynamic allocation, no external libraries, safe for both
 * xtensa (ESP32) and x86 hosts.
 */

#ifndef DIGIMON_CORE_H
#define DIGIMON_CORE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Load a ROM image and reset the CPU.  The pointer is kept (not copied):
 * rom must stay valid for the lifetime of the core.  The reference model
 * wraps ROM accesses modulo rom_len, so 16 KiB images are fine. */
void dg_init(const uint8_t *rom, uint32_t rom_len);

/* Same as the reference _reset(): registers + prescalers + buzzer/envelope.
 * Does not clear the instruction counter nor the PTIMER prescaler (matching
 * the Python reference). */
void dg_reset(void);

/* Execute exactly one instruction (one call == one reference clock()).
 * Returns the consumed CPU cycles. */
int dg_step(void);

/* 169-byte view: 0..159 VRAM, 160..163 P0-P3 latches, 164..168 R0-R4.
 * NOTE: like the reference get_VRAM(), when the LCD driver is forced off or
 * on (or the CPU is held in reset) the model reports only 160 bytes; use
 * dg_vram_len() to know how many of the 169 bytes are valid. */
const uint8_t *dg_vram(void);

/* 160 or 169: number of valid bytes in the buffer returned by dg_vram(). */
uint32_t dg_vram_len(void);

/* 13-bit program counter. */
uint16_t dg_pc(void);

/* Number of instructions executed since dg_init(). */
uint32_t dg_instr_count(void);

/* mask: 4 = top button, 2 = centre button, 1 = bottom button (K0 bits). */
void dg_set_button(uint8_t mask, int pressed);

/* Knock / tap emulation.  Angel, Morino and Ocean sense a tap on the shell
 * with a sensor wired in parallel with a button line, so a knock reaches the
 * ROM as a short press -- no fourth input line exists (PROBE-tap-input.md).
 * dg_tap_burst(n) queues n short pulses on the line selected by
 * dg_tap_set_mask() (default 4 = A); they are timed inside dg_step() against
 * the OSC1 clock, so the pulse is game-time, not frame-time. */
void dg_tap_burst(int pulses);
void dg_tap_knock(int pulses);
void dg_tap_set_mask(uint8_t mask);
int  dg_tap_active(void);
void dg_tap_cancel(void);

/* Shell-knock jitter on K0 bit3, generated inside the port read itself.
 * The Morino knock check (0x0A44) samples port 0xF40 256 times in a tight
 * loop; a burst queued from outside dg_step() cannot produce an edge on every
 * read, so this drives the line from within dg_io_get():
 *   mode 0 = off (bit3 follows dg_set_button / the tap pulse train)
 *   mode 1 = quiet room  (flip every 3rd read -> Y~0x55 -> 0x0A44 says "miss")
 *   mode 2 = shell tap   (flip every read     -> Y~0x80 -> 0x0A44 says "hit")
 * Modes are latched: switching resets the phase.  Only the port read is
 * affected, so button mask 8 still works when the jitter is off. */
void dg_knock_jitter(int mode);
int  dg_knock_jitter_on(void);

/* Event-3 guard (Morino).  While on, writes to RAM[0x20]/[0x21] are swallowed
 * and a pending "dispatch event 4" write to RAM[0x5C] is redirected to event 3,
 * so the shell-tap wait loop survives the scheduler's 0x0F9E priority check.
 * Turn it on only while RAM[0x209]==0xD and always give it a deadline. */
void dg_event3_guard(int on);
int  dg_event3_guard_on(void);

/* Auto-response hook, used to catch the MORINO predator without a human
 * standing by: arm it, and the first time VRAM[137] bit0 (the ? box) goes
 * high the core fires one A burst by itself and disarms.  The check runs
 * inside dg_step() so it also works while SKIP is blocking the frame loop.
 * mode 2 does the same but only freezes a machine snapshot, no injection --
 * AUTOHR restores it so a human can tap the shell by hand. */
void dg_tap_auto(int mode);
int  dg_tap_hits(void);
int  dg_tap_auto_on(void);
int  dg_tap_snap_ready(void);
int  dg_tap_restore(void);
void dg_tap_snap_clear(void);

/* Swap the ROM image without reinitialising the CPU state. */
void dg_set_rom_ptr(const uint8_t *rom);
void dg_set_rom_len(uint32_t rom_len);

/* Buzzer state for the host audio mixer: frequency in Hz (0 when silent)
 * and a 0..1 amplitude multiplier derived from the envelope. */
double dg_sound_freq(void);
int    dg_sound_active(void);
double dg_sound_amp(void);
/* Diagnostics only: how many times the ROM pulled the buzzer on / released it,
 * and the last value it wrote to R4.  Used to tell "the ROM never touched the
 * buzzer" apart from "the ROM buzzed but the audio path lost it". */
uint32_t dg_sound_on_count(void);
uint32_t dg_sound_off_count(void);
uint8_t  dg_sound_last_r4(void);
void     dg_sound_counters_reset(void);

/* CPU clock in Hz (OSC1 / 32 divider).  Default is the digimon 1.06 MHz;
 * Tamagotchi P1/P2 run at 1.6 MHz, the 16 KiB models at 1.06 MHz.
 * Call after dg_init(): dg_init() resets the divider to the last value set. */
void dg_set_clock_hz(uint32_t hz);

/* 时间加速（SKIP TIME 用）：mult>1 时每条指令消耗更多 OSC1 时间 */
void dg_set_osc1_speed(int mult);
int  dg_get_osc1_speed(void);

/* Free-running 32768 Hz tick counter and current clock source, used by the
 * firmware to pace emulation by real time. */
uint32_t dg_osc1_ticks(void);
int      dg_cpu_fast_mode(void);

/* K0 interrupt latch, for input-path testing. */
int dg_ik0_pending(void);

/* Small debug accessors. */
uint16_t dg_npc(void);
uint16_t dg_sp(void);
uint8_t  dg_flags(void);
/* out[0..7] = A, B, IX, IY, SP, PC, NPC, F */
void     dg_dbg_state(uint16_t *out);

/* Direct RAM peek: page-0 nibbles, all documented in appendix-ram.md:
 * mode@0x009 / submode@0x00A / species_slot@0x00B / overlay_icon@0x00C /
 * menu_index@0x015 / call_timer@0x040 -- the UI state the ROM keeps. */
/* State size for save/restore: one struct memcpy, no pointers inside. */
uint32_t dg_state_size(void);
void     dg_state_save(uint8_t *dst);
int      dg_state_load(const uint8_t *src, uint32_t len);
uint8_t dg_ram(int addr);
void    dg_ram_write(int addr, uint8_t value);

#ifdef __cplusplus
}
#endif

#endif /* DIGIMON_CORE_H */



