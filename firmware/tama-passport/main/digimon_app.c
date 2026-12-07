// main/digimon_app.c ???Digital Monster V1/V2/V3 on AI Passport (ESP32-C3)
//
// Real time needs ~151k instructions/s; measured 0.366 instructions per clock() call,
// so ~8300 clock() calls per 20 ms frame (0.027 us/call on x86 => ~0.2 ms/frame there).
// The 32x16 LCD is rendered into an LVGL canvas, scaled 10x (320x160).
// Long-press OK (>1.5 s) cycles V1 -> V2 -> V3; the choice is kept in NVS.

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_app_desc.h"
#include "soc/rtc.h"
#include "esp_clk_tree.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "lvgl.h"

#include "bsp_display.h"
#include "bsp_button.h"
#include "bsp_audio.h"
#include "bsp_battery.h"

#include "digimon_core.h"
#include "digimon_segmap.h"
#include "tama_models.h"
#include "digimon_icons.h"
#include "dg_rom_store.h"
#include "tama_skin.h"
#include "tama_icons.h"

#ifdef DG_SIM_UART0_INPUT
/* Simulator builds read the console from UART0: the wasm emulator models the
 * UART peripheral and nothing else, so the USB-Serial-JTAG console the device
 * uses is unreachable there (uart_input() lands on UART0 RX).  Real hardware
 * builds never define this -- UART0 TX is the backlight pin. */
#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "esp_rom_sys.h"
#include "esp_vfs_dev.h"
#endif

static const char *TAG = "tama";

// ---- ROMs live in the 'roms' data partition ------------------------------
/* Nothing is embedded any more: V1/V2/V3 arrive over the USB console (the PC
 * tool's ROM upload) and sit in their own flash partition, so a firmware update
 * no longer has to carry -- or overwrite -- game images, and a brand new board
 * honestly reports that it has nothing to run.  See dg_rom_store.h for the
 * slot layout.  s_rom_idx < 0 means "no ROM": the glass shows NO ROM and the
 * emulator is never stepped. */
static dg_rom_entry_t s_roms[DG_ROM_SLOTS];
static int s_rom_idx = -1;
static bool s_have_rom;
static const uint8_t *s_rom_ptr;      /* mapped (or copied) image of s_rom_idx */
static uint32_t s_rom_len;

/* Which of the eight models is loaded, and the 32x16 seg map it draws with.
 * Both change together in rom_load(); every panel is exactly 32x16, so the
 * renderer only ever has to swap the table, not the geometry. */
static const tama_model_t *s_model;
static const uint16_t (*s_seg)[TAMA_LCD_W] = TAMA_SEG_P1;


/* ---- glass geometry -------------------------------------------------------
 * Tamagotchi P1 (and the whole E0C6200 generation) is ONE 32x16 matrix on a
 * plain piece of glass.  The four icons printed on a P1 shell (food / light /
 * play / medicine) are not LCD segments and the ROM never drives anything
 * outside the matrix, so there is no icon band at all.
 *
 * Aspect is exactly 2:1, so at 320x240 the largest integer pitch that keeps
 * clear of the panel's 30 px corner mask is 9 -> 288x144: 16 px side strips,
 * 48 px above and below for the HUD.  Pitch 10 would be exactly 320 wide and
 * the corners would clip the outermost dots.
 */
#define DG_PITCH      6                          /* panel px per dot */
#define DG_BAND_H     0
#define DG_GAP_TOP    0
#define DG_GAP_BOT    0
/* Pixel grid over the 32x16 matrix.
 *
 * The matrix keeps its exact 192x96 footprint on the skin, but the canvas is one
 * pixel larger on the top/left (193x97 at 63,71) so there is a spare pixel there
 * to draw the CLOSING grid lines in -- without them the mesh had no frame on
 * those two sides (only the cells' bottom/right edges were closed).  The spare
 * pixel lands on the skin's own seam/highlight, and every dot stays a uniform
 * 5x5 inside its 6 px cell. */
#define DG_GRID_OX    1                          /* matrix origin inside canvas */
#define DG_GRID_OY    1
#define DG_GLASS_W    193
#define DG_GLASS_H    97
#define DG_SKIN_GX    63
#define DG_SKIN_GY    71
#define DG_SLOT_MAX   8                          /* 4 slots per band */

/* Sprites are 64x32 (an 8-column slot x a 4-row band) and carry the glass
 * colour as their background, so blitting them keeps the band seamless. */
#define DG_IMG_DSC(n,v) { \
    .header.magic = LV_IMAGE_HEADER_MAGIC, \
    .header.cf = LV_COLOR_FORMAT_RGB565, \
    .header.w = DG_SLOT_W, .header.h = DG_SLOT_H, \
    .data_size = sizeof(dg_slot_##n##_##v), .data = (const uint8_t *)dg_slot_##n##_##v }
static const lv_image_dsc_t dg_img_stat_o    = DG_IMG_DSC(stat,off);
static const lv_image_dsc_t dg_img_virus_o   = DG_IMG_DSC(virus,off);
static const lv_image_dsc_t dg_img_medic_o   = DG_IMG_DSC(medic,off);
static const lv_image_dsc_t dg_img_battle_o  = DG_IMG_DSC(battle,off);
static const lv_image_dsc_t dg_img_poop_o    = DG_IMG_DSC(poop,off);
static const lv_image_dsc_t dg_img_light_o   = DG_IMG_DSC(light,off);
static const lv_image_dsc_t dg_img_patch_o   = DG_IMG_DSC(patch,off);
static const lv_image_dsc_t dg_img_call_o    = DG_IMG_DSC(call,off);
static const lv_image_dsc_t dg_img_stat_f    = DG_IMG_DSC(stat,on);
static const lv_image_dsc_t dg_img_virus_f   = DG_IMG_DSC(virus,on);
static const lv_image_dsc_t dg_img_medic_f   = DG_IMG_DSC(medic,on);
static const lv_image_dsc_t dg_img_battle_f  = DG_IMG_DSC(battle,on);
static const lv_image_dsc_t dg_img_poop_f    = DG_IMG_DSC(poop,on);
static const lv_image_dsc_t dg_img_light_f   = DG_IMG_DSC(light,on);
static const lv_image_dsc_t dg_img_patch_f   = DG_IMG_DSC(patch,on);
static const lv_image_dsc_t dg_img_call_f    = DG_IMG_DSC(call,on);

static const lv_image_dsc_t *const ICON_OUTLINE[8] = {
    &dg_img_stat_o, &dg_img_virus_o, &dg_img_medic_o, &dg_img_battle_o,
    &dg_img_poop_o, &dg_img_light_o, &dg_img_patch_o, &dg_img_call_o,
};
static const lv_image_dsc_t *const ICON_FILLED[8] = {
    &dg_img_stat_f, &dg_img_virus_f, &dg_img_medic_f, &dg_img_battle_f,
    &dg_img_poop_f, &dg_img_light_f, &dg_img_patch_f, &dg_img_call_f,
};

/* name shown in the menu / HUD / log lines; "--" is the empty glass */
static const char *rom_name(int idx)
{
    if (idx < 0 || idx >= DG_ROM_SLOTS || !s_roms[idx].valid) return "--";
    /* the running slot shows the model the ROM identified as (P1 / ANGEL / ...);
     * every other slot shows the name the PC tool wrote into its header */
    if (idx == s_rom_idx && s_model) return s_model->name;
    return s_roms[idx].name;
}

/* The eight function icons are not decoration: each one is a real LCD segment
 * outside the 32x16 dot matrix, and the ROM itself drives it.  Measured on the
 * V1 ROM (probe_ui_state.c / probe_key_matrix.c):
 *   - mode 2..8 light the first seven in exactly this order (A cycles through
 *     them, B enters, C cancels), so we must NOT invent a cursor;
 *   - (0,0) lights when the egg hatches and stays on while the pet wants
 *     attention (the alert/call indicator).
 * Index order matches ICON_OUTLINE[]: status, virus, medic, battle, poop,
 * light, patch, call. */
static const uint8_t ICON_SEG[8][2] = {
    { 137, 3 }, { 155, 3 }, { 157, 3 }, { 159, 3 },
    { 22, 0 },  { 20, 0 },  { 18, 0 },  { 0, 0 },
};
static uint8_t s_icon_state = 0xFF;   /* last state logged; 0xFF = repaint */
static bool s_icon_stale = true;      /* the canvas was wiped, bands need a blit */

// ---- layout -------------------------------------------------------------
static int s_view_w = DG_GLASS_W;
static int s_view_h = DG_GLASS_H;
static lv_obj_t *s_canvas;
static lv_obj_t *s_skin_img;               /* 320x240 face artwork, bottom layer */
#define TAMA_ICON_MAX 10
#define ICON_TILE_INSET 3                          /* dark tile padding around the
                                                    * printed icon, in px */
static lv_obj_t *s_icon_img[TAMA_ICON_MAX];  /* white artwork inside the lit tile */
static lv_obj_t *s_icon_ink[TAMA_ICON_MAX];  /* printed icon: black glyph, always on */
static lv_obj_t *s_icon_bg[TAMA_ICON_MAX];   /* dark rounded tile behind it */
/* The skins are baked from the original SVG with the printed icons left in, so
 * the artwork already shows them.  1 = trust the skin, 0 = draw our own glyphs
 * (for skins generated with the icons blanked out). */
#define ICON_INK_ON_SKIN 1
static lv_image_dsc_t s_icon_dsc[TAMA_ICON_MAX];
static uint8_t s_icon_bits;                /* last lit mask (bit i = icon i) */
/* Firmware-side predator scheduler.  The ROM's own trigger is dead code:
 * RAM[0x49] has no incrementer outside event 8, and event 8 needs
 * RAM[0x09]==0xF which no instruction ever writes.  So the port runs the
 * event itself: every PRED_PERIOD_US of wall time the ? box is forced lit,
 * a shell knock clears it, and the same knock still feeds the ROM's pedal
 * loop in case it ever becomes reachable. */
#define PRED_PERIOD_US  (180 * 1000000LL)
/* Off by default: the ROM raises event 3 on its own (measured on hardware,
 * pev=0 in the 01:39 natural run), so the firmware clock only added a fake
 * trigger.  "PRED <sec>" arms it again for bench work. */
static int64_t s_pred_period_us = 0;               /* PRED <sec> retunes this */
static int64_t s_pred_next_us;
static int    s_pred_on;
static int    s_pred_events;

/* ---- forced "?" box (MORINO hands-on testing) -----------------------------
 * The predator alert is a rare event and the ROM redraws the icon band from
 * RAM[0x5C] every frame, so a single POKE only holds for one or two seconds.
 * QFORCE watches the mirrored VRAM byte and re-pokes the band control when the
 * box goes dark, which keeps the alert on screen long enough to tap the shell
 * and check the microphone chain end to end.  Off by default and never saved:
 * it is a test affordance, not game state. */
static int      s_qforce;
static uint32_t s_qforce_tick;

/* ---- long-press A -> A+C (time-set entry) ---------------------------------
 * The real unit leaves the clock display and enters the time-set fields with
 * A and C held together, which three physical keys can never produce.  Same
 * trick as the digimon firmware: time a plain A press, drop the A edge, inject
 * A+C, and let go the moment the ROM's own screen byte shows it took the combo
 * (AC_INJECT_US is only the upper bound when the ROM ignores us). */
#define AC_HOLD_US     1200000
#define AC_INJECT_US   3200000
#define AC_UI_MS       1500      /* SEND A+C row: how long the chord stays down */
/* Minimum hold before a VRAM change counts as "the ROM took the chord".  The
 * tombstone redraws its picture every 330 ms regardless of input, so the first
 * hash change arrives about 131 ms into the press -- well before the reset
 * check at 0x03A8 reads the key byte.  700 ms spans two full cycles. */
#define AC_MIN_HOLD_US 700000
/* A hold this long is a chord request even when the picture keeps moving --
 * every animated pet screen would otherwise never qualify. */
/* Removed: AC_FORCE_US.  An unconditional "held 2.5 s" path fired A+C on the
 * animated pet screens, and A+C there is the ROM's buzzer mute -- it looked
 * exactly like "this model has no sound".  The chord is reachable from the
 * menu (SEND A+C) and from the two gated cases in the key handler. */
static bool    s_a_armed;          /* an A press is being timed */
static int64_t s_a_press_us;
static uint32_t s_a_vram_hash;     /* matrix hash when A went down */
static bool    s_a_vram_seen;
/* B is the clock <-> pet toggle.  The ROM exposes no screen byte (see HANDOFF
 * 5.5) and the clock face keeps animating, so "the picture went still" cannot
 * gate the A+C chord there.  What is observable is the user's own intent: a long
 * A shortly after a B press means "I am looking at the clock, give me the
 * time-set screen".  This is the tama equivalent of digimon's `mode==1&&sub==0`
 * gate -- same idea (bottom out on the current screen), different evidence. */
static int64_t s_clock_hint_us;
#define CLOCK_HINT_US  (30000000)  /* 30 s after the B press: people look at the
                                    * clock, think for a bit, then hold A.  5 s
                                    * measured too short on the bench (a 5.7 s
                                    * gap already missed the window). */
/* Within the hint window the A press is withheld from the ROM so the chord is
 * clean; s_a_deferred says a press is currently swallowed. */
static bool    s_a_holdback, s_a_deferred;
/* A press is withheld so a hold can become A+C, but every millisecond of that
 * holdback is a millisecond the tap feels dead.  120 ms measured as "the button
 * is sticky" on the bench, 40 ms still felt late; the block is handled before
 * dg_step() now, so the tap can be handed over on the press frame itself.
 * 0 = the press is followed by the 150 ms tap pulse immediately; the chord
 * decision at 1.2 s is unchanged. */
#define AC_TAP_US      (0)
/* Tap pulse handed to the ROM when the holdback expires or the finger lifts.
 * 90 ms was one to three ISR scans; the ROM samples K0 at ~2 Hz on top of that,
 * so a pulse that short was occasionally missed entirely -- the "I pressed it
 * and nothing happened" report.  150 ms covers five ISR scans and still reads
 * as a short click to the ROM. */
#define A_TAP_PULSE_US (150000)
static bool    s_a_tapped;
/* Which screen the user is looking at, as far as the UI can tell: B flips the
 * clock <-> pet toggle, so flipping this on every B press tracks it.  A time
 * window was tried first and was useless -- the operator looks at the clock,
 * thinks, then holds A, and the window had always expired.  Being wrong costs
 * nothing: an A+C on the pet screen is a no-op (measured). */
static bool    s_clock_mode;
static bool    s_ac_active;        /* A+C is held under our control */
static int64_t s_ac_until_us;
static int64_t s_ac_start_us;      /* when the combo went down (for the log) */
static uint32_t s_ac_vram_base;    /* vram_hash() sampled when the combo went down */
static int32_t s_ac_last_ms;       /* how long the last combo actually stayed down */
static uint32_t vram_hash(void);   /* defined next to the icon code */
static void     icons_sample(uint8_t *bits_out);
/* console-injected key (KEY command): pressed now, released when it expires */
static int     s_inj_mask;
static int64_t s_inj_until_us;
/* Cold-boot time-set assist for the 12 KiB P1 family (see boot_assist_tick).
 * OFF by default: the firmware must not press keys on the player's behalf
 * (2026-12-06 decision).  The sequence stays behind the ASSIST console command
 * as a bench aid only. */
static int64_t s_rom_ready_us;       /* when the current ROM was mapped */
static uint8_t s_bootassist;         /* 0 = waiting, 1..n = sequence step, 0xFF = off */
static bool    s_bootassist_down;
static int64_t s_bootassist_us;
static bool    s_bootassist_armed;   /* only ASSIST sets this; never auto-arms */
/* Wall-clock pacing, INCREMENTAL: each frame asks for
 * "microseconds since the previous frame x 32768 / 1e6" ticks counted from the
 * current tick value.  An absolute anchor was tried first and broke the clock
 * outright -- once one frame fell behind, "time since boot" stayed ahead of the
 * tick counter, the catch-up guard tripped, it re-based, and the ROM simply
 * stopped advancing (measured: age frozen at 19493 for a whole minute). */
static int64_t s_pace_last_us;
static int64_t s_pace_frac;      /* leftover (microsecond x Hz) */
/* Frame budget probe -- see PERF in console_poll() and the accumulators at the
 * end of the dg_task loop.  Declared here because the console command prints
 * them and console_poll() sits above dg_task(). */
static uint32_t s_pf_frames, s_pf_total_us, s_pf_busy_us, s_pf_max_us;
static uint32_t s_pf_sim_us, s_pf_con_us, s_pf_over, s_pf_miss;
/* Redraws per window and the worst gap between two frame starts: a steady 20 ms
 * with a 60 ms hiccup every second looks like "juddery" even though the average is
 * fine, so both numbers are reported next to the averages. */
static uint32_t s_pf_paint, s_pf_gap_max;
static int64_t  s_pf_last_t0;
/* Autosaves that ran off the frame loop, and how long the flash write took.
 * Before the save moved to its own task, the commit froze the loop for 35-75 ms
 * once a minute on every model; "saves" at 0 with a non-zero saveavg means the
 * loop is still doing the write inline. */
static uint32_t s_pf_saves, s_pf_save_us;

/* Frame-loop RAM watch (WATCH command).  Sampling has to live in the frame
 * loop: dg_step() only advances there, so a blocking sampler would freeze the
 * very counter it is measuring. */
static int s_watch_addr = -1;
static int s_watch_left, s_watch_gap_ms, s_watch_n;
static int64_t s_watch_next_us;

/* DRIVE: poke an event index, then tap A and knock on the shell on a schedule,
 * all from the frame loop.  The ROM only samples its buttons from here, so the
 * whole sequence has to be time-sliced instead of slept through. */
static int s_drive_step = -1;
static int s_drive_event;
static int64_t s_drive_next_us;
static uint16_t s_glass_base = 0x950D;   /* RGB565, sampled from the skin */
static int s_view_x, s_view_y;          /* canvas origin on the panel */
#define FRAME_MS        20      /* 50 fps.  16 ms was tried (2026-11-11) and
                                 * measured worse: the loop then raced the LVGL
                                 * task (CONFIG_LV_DEF_REFR_PERIOD=20) and lost
                                 * the lock 9 times per 10 s instead of 0, with
                                 * the worst frame at 11 ms instead of 3.  Keep
                                 * the loop in step with LVGL's refresh period. */
/* Pace by physical time, not by a fixed step count: OSC1 runs at 32768 Hz no
 * matter which clock the CPU is on, and dg_step() burns 7 OSC1 ticks in slow
 * mode but only ~0.22 in fast mode. 20 ms therefore equals 655 ticks exactly.
 * (The old fixed 8300 steps/frame ran the game at roughly 2.7x speed.) */
#define OSC1_HZ         32768
#define TICKS_PER_FRAME (OSC1_HZ * FRAME_MS / 1000)
#define STEP_GUARD      40000
#define ROM_HOLD_US     1500000                 /* long-press OK to switch ROM */

/* ---- glass palette + shell colourways -------------------------------------
 * The glass (bands + matrix) is one fixed piece of hardware, so its three tones
 * do not depend on the shell: base, the 1 px inter-dot gap, and a lit dot.
 * The gap is what actually draws the grid; round 55 used a gap 24 sRGB steps
 * brighter than the base, which at this size read as wire mesh.  Tone 1 (+15)
 * is the default, see docs/icons/lcd_tone_compare.png for the 4x comparison.
 *
 * The shell is what changes between the 14 retail colourways
 * (ref/vpet_v1v2v3/colorways.png): V1 brown/grey + red/green/blue/
 * yellow, V2 black/white + clear-black/clear-white, V3 orange/purple + clear.
 * Only the surround and the HUD ink move, because the icon sprites are baked
 * against the glass colour and must stay shell-independent.
 * NOTE: the values above are 24-bit RGB888 for lv_color_hex(); the canvas
 * buffer is RGB565.  Mixing the two paints the bezel bright blue. */
#define DG_LCD_TONE 1
static const uint16_t GLASS_TONE[3][3] = {
    /*   base      gap       lit        (hex in the comment) */
    { 0x9D4E, 0xB611, 0x1902 },   /* 0  #9CAA73 #B5C28C #182010  round 55, +24 */
    { 0x950D, 0xA56F, 0x1922 },   /* 1  #93A06B #A2AF7B #1B2417  default,   +15 */
    { 0x8CCC, 0x952E, 0x1922 },   /* 2  #8C9A66 #96A473 #1B2417  deep,      +10 */
};
#define GLASS_BASE_888 0x93A06B       /* must stay in sync with tone 1 */

typedef struct {
    const char *name;
    uint32_t body;      /* shell plastic */
    uint32_t rim;       /* bezel ring   */
    uint32_t hi;        /* 1 px highlight on the rim */
    uint32_t well;      /* recess around the glass */
    uint32_t hud;       /* HUD ink on the shell */
} shell_t;

/* Order = the retail order of the colourway sheet, so "SHELL" in the menu
 * walks the same sequence as the reference photo. */
static const shell_t SHELLS[] = {
    { "BROWN",  0x8A5A3C, 0x6B422A, 0xA87652, 0x382418, 0xF2E6D6 },  /* V1 brown */
    { "GREY",   0x9AA0A2, 0x6E7476, 0xBFC4C6, 0x2A2E30, 0x1E2426 },  /* V1 grey */
    { "RED",    0xB4332C, 0x86231E, 0xD66255, 0x3A1412, 0xFBECE6 },  /* V1 red */
    { "GREEN",  0x3E7A46, 0x2B5932, 0x63A06B, 0x142A18, 0xEFF7EC },  /* V1 green */
    { "BLUE",   0x2F5C8F, 0x1F3F66, 0x5A8CC0, 0x111E33, 0xE8F1FA },  /* V1 blue */
    { "YELLOW", 0xD8B33C, 0xA88A24, 0xEFD76E, 0x3A2F0C, 0x2A2306 },  /* V1 yellow */
    { "BLACK",  0x2B2B2B, 0x141414, 0x555555, 0x0A0A0A, 0xD8D8D8 },  /* V2 black */
    { "WHITE",  0xEDEDE6, 0xC2C2B8, 0xFFFFFF, 0x2E2E2A, 0x22221F },  /* V2 white */
    { "CLEARB", 0x3A3A3E, 0x1E1E22, 0x6A6A70, 0x14141A, 0xE2E2E8 },  /* V2 clear-black */
    { "CLEARW", 0xDDDCD2, 0xB4B3A8, 0xF6F5EE, 0x2A2A26, 0x242420 },  /* V2 clear-white */
    { "ORANGE", 0xE0701C, 0xB0520F, 0xFF9A44, 0x3D1E06, 0x2B1604 },  /* V3 orange */
    { "PURPLE", 0x6B4C9A, 0x4A3270, 0x9077C4, 0x231636, 0xF0E9FA },  /* V3 purple */
    { "DARKGREY", 0x3C4143, 0x2A2E30, 0x5E6669, 0x171A1B, 0xD9D4C6 },/* V3 dark grey, default shell */
    { "CREAM",  0xE9E6D8, 0x6D7A52, 0x8A966C, 0x333A28, 0x4A523A },  /* V3 cream, cool-white LCD */
};
#define SHELL_COUNT ((int)(sizeof(SHELLS) / sizeof(SHELLS[0])))
#define SHELL_DEFAULT (SHELL_COUNT - 2)          /* DARKGREY */
static uint8_t s_shell = SHELL_DEFAULT;
#define PAPER_COLOR   SHELLS[s_shell].body
#define BEZEL_COLOR   SHELLS[s_shell].rim
#define BEZEL_HI      SHELLS[s_shell].hi
#define RECESS_COLOR  SHELLS[s_shell].well
#define HUD_COLOR     0x000000                    /* black ink on the skin */
#define HUD_STRONG    0x000000
/* ---- buzzer audio: 1-bit speaker on R4, rendered as a square wave ---- */
#define AUDIO_HZ     16000
#define AUDIO_SAMPLES (AUDIO_HZ * FRAME_MS / 1000)     /* 320 @ 20 ms */
typedef struct { int16_t pcm[AUDIO_SAMPLES]; } audio_block_t;

/* Scratch area for MIC: one quarter second of mono PCM at AUDIO_HZ.  Kept
 * static because the console command runs on the app task and must not touch
 * the heap while the emulator is mid-frame. */
static int16_t s_mic_buf[AUDIO_HZ / 4];

/* ---- knock detection (sound-sensor emulation) ---------------------------
 * The shell models sense a tap with a sound sensor wired in parallel with the
 * A line: on the real unit a knock IS a short A press (PROBE-tap-input.md).
 * The board has a microphone but no accelerometer, so the knock is detected
 * acoustically in its own task (bsp_audio_read() blocks for a whole block and
 * must never run in the frame loop) and handed to the frame loop as an event.
 * There dg_tap_burst() turns it into the A-line pulse the ROM actually sees.
 * Measured levels: silence peak 89-186, speech 254-610, a knock on the shell
 * 610-1051 in three ~60 ms bursts. */
#define KNOCK_BLOCK_SAMPLES (AUDIO_HZ / 50)     /* 320 = 20 ms @ 16 kHz */
#define KNOCK_DEBOUNCE_US   500000              /* one knock = one event */
static int16_t  s_tap_pcm[KNOCK_BLOCK_SAMPLES];
static volatile uint32_t s_knock_evt;           /* knocks waiting for the loop */
static volatile int s_knock_peak;               /* last block's absolute peak */
static volatile int s_knock_floor = 150;        /* adaptive noise floor */
static volatile uint32_t s_knock_blocks;
static int      s_knock_min = 900;              /* trigger threshold */
static int      s_knock_fire, s_knock_drop;     /* injected / line-busy */
static int      s_knock_self;                   /* blocks muted by our own speaker */
static int      s_knock_gate;                   /* 1 = this shell reads K0 bit3 */
static int      s_knock_gate_model = -1;        /* slot of that shell, 4 = Morino */
static int      s_knock_clear;                  /* predators settled by us */
static int64_t  s_knock_last_us;
/* K0-bit3 jitter.  Morino's knock check (0x0A44) samples port 0xF40 256 times
 * inside one ROM call and decodes the edge total as: 0 or >=112 edges = hit,
 * 1..111 = miss.  A perfectly steady line therefore also "hits" (every second
 * read of a constant high bit3 fakes an edge), so the quiet state has to carry
 * a faint room noise or tapping would not be required at all.  Model 1 is that
 * noise floor, model 2 is the knock.  The core generates the edges inside the
 * port read itself; a burst queued from a task cannot keep up with a 256-read
 * loop (measured: 4 of 15 rounds). */
#define KNOCK_JIT_US 1500000LL         /* entry->first sample is 629 ms, then 410 ms */
static int64_t  s_knock_jit_until_us;  /* knock deadline, 0 = none */
static int      s_knock_jit_state;     /* last model pushed to the core */
/* Per-model knock waveform.  Angel (0x0A42) and Morino (0x0A44) count edges
 * over 256 reads, so a knock has to flip the line on every read (mode 2) and
 * the idle state has to look like room noise (mode 1).  Umino (0x0AB5) instead
 * tests the level once (`and A,0x8; jp z`), so it needs the line held high
 * while the knock is active (mode 4) and held low otherwise (mode 3). */
static int      s_knock_knock_mode = 2;
static int      s_knock_idle_mode  = 1;
/* The ROM's own event/interaction byte.  0x031B (event 3) writes RAM[0x209]=D
 * on entry, 0x03CE (0x03CC) clears it, 0x03B9 (exit) clears it too, and the
 * scheduler at 0x0F1E reads the same cell.  Y is page 2 inside event 3
 * (0x0309 -> 0x00DC sets YP=2), so the real address is 0x209, not 0x009.
 * This is the only byte that means "the ROM is parked in the event-3 wait
 * loop and will read the key matrix on its next 546 ms turn". */
#define MOR_EVENT_BYTE 0x209
#define MOR_EVENT_WAIT 0x0D

/* Ring log for the predator chain.  The console is not attached while the
 * player is tapping, so KTAP/consume decisions have to be readable afterwards;
 * EVLOG prints the last 24 entries with a timestamp. */
#define EVLOG_N 64
static char    s_evlog[EVLOG_N][56];
static int64_t s_evlog_us[EVLOG_N];
static int     s_evlog_pos, s_evlog_cnt;
static void ev_add(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_evlog[s_evlog_pos], sizeof s_evlog[0], fmt, ap);
    va_end(ap);
    s_evlog_us[s_evlog_pos] = esp_timer_get_time();
    s_evlog_pos = (s_evlog_pos + 1) % EVLOG_N;
    if (s_evlog_cnt < EVLOG_N) s_evlog_cnt++;
}
static QueueHandle_t s_audio_q;
/* Last time a PCM block went to the speaker.  knock_task() ignores mic blocks
 * inside a 30 ms window after it, so the toy cannot hear itself. */
static volatile int64_t s_audio_busy_us;
static uint32_t s_phase_q32;      /* square-wave phase, 0..2^32 = one cycle */
/* Audio probes, read by the SOUND console command.  The buzzer only sounds for
 * a few milliseconds at a time, so sampling it from a console command almost
 * always lands on silence; these accumulate instead. */
static uint32_t s_snd_on_frames, s_snd_frames, s_snd_peak_f, s_snd_last_f;
static uint32_t s_snd_max_amp;

static uint16_t *s_canvas_buf;
/* The pixel grid is drawn over the face artwork instead of over a flat plate:
 * this holds the skin pixels under the matrix so lcd_paint() can restore them
 * before stamping ink and grid lines.  Copied once per skin load. */
static uint16_t *s_canvas_bg;
static uint8_t s_last_pic[DG_LCD_H][DG_LCD_W];   /* shadow, for dirty detection */
static bool s_pic_valid;
/* Copy of the raw VRAM bytes from the last lcd_sample() that found a change.
 * A 169-byte memcmp against it short-circuits the 512-cell scan on the ~98%
 * of frames where the ROM picture did not move. */
static uint8_t  s_vram_shadow[192];
static uint32_t s_vram_shadow_len;
/* rc2 rendering: the canvas is the matrix rectangle only, filled flat. */
static uint8_t s_dirty_r0, s_dirty_r1;
static bool s_dirty_full;
static lv_obj_t *s_canvas;
static QueueHandle_t s_key_q;
/* Frame task handle: on_button() gives it a notification so a press is
 * consumed immediately instead of waiting out the rest of the 20 ms slot. */
static TaskHandle_t  s_dg_task_handle;

/* ---- key latency probe --------------------------------------------------
 * Measures the firmware half of "the button feels sticky": from the BSP
 * callback to the moment the key level is handed to the emulated K0 port.
 * The ROM's own scan (27 ms, or 4 x 7.6 ms on Mothra/Genjintch) comes on top
 * and is not measurable here.  LAT reads and clears the window; the console
 * BTN command drives the same path as a real press. */
static volatile int64_t s_lat_edge_us;
static uint32_t s_lat_n, s_lat_sum_us, s_lat_max_us;

static void lat_note(void)
{
    const int64_t edge = s_lat_edge_us;
    if (!edge) return;
    s_lat_edge_us = 0;
    const int64_t d = esp_timer_get_time() - edge;
    if (d < 0 || d > 500000) return;      /* stale: not this press */
    s_lat_n++;
    s_lat_sum_us += (uint32_t)d;
    if ((uint32_t)d > s_lat_max_us) s_lat_max_us = (uint32_t)d;
}
static uint32_t s_frames;

#ifdef DG_SIM_UART0_INPUT
/* Pitch-7 stability counters (sim build only; release build compiles them
 * out so the shipped image stays byte-identical).  UART0 is the only console
 * the wasm emulator forwards. */
static uint32_t s_diag_redraws;
static uint32_t s_diag_render_us;
static uint32_t s_diag_render_max;
static uint32_t s_diag_heap_min;
#endif

/* minimum-hold shim for the emulated keys (see the drain loop in dg_task) */
static uint8_t s_key_mask;        /* mask of the key currently held down */
static int64_t s_key_down_us;     /* esp_timer timestamp of that press */
static uint8_t s_key_pending;     /* release waiting for the minimum hold */
static int64_t s_key_release_at;

/* Long-hold OK opens the settings menu: 3 s, and it fires *while the key is
 * still down* - no need to let go first.  s_ok_held_consumed then swallows the
 * release, otherwise that release would land in the menu, where a short C press
 * means "close", and the panel would flash open and shut. */
#define MENU_HOLD_US 1500000
static bool s_ok_down;
static bool s_ok_armed;           /* a real OK press is being timed */
static bool s_ok_held_consumed;   /* the hold already opened the menu */
static int64_t s_ok_press_us;
static uint8_t s_wake_mask;       /* key whose press woke the screen */

typedef struct { uint8_t mask; uint8_t down; } dg_key_ev_t;

/* P1 samples K0 at ~65 ms (measured on the ROM with probe_shot: five A presses
 * of 70 ms held / 70 ms released are all accepted, 60 ms / 40 ms loses one).
 * The floor only ever *extends* a short tap; 150 ms used to swallow every tap
 * faster than that, so quick A presses merged into one long hold and the icon
 * cursor advanced once instead of N times (same failure digimon fixed by going
 * 260 -> 50 ms, see docs/KEY-REPEAT-STUDY.md there). */
#define KEY_MIN_HOLD_US 70000

// ---- NVS ----------------------------------------------------------------
static void load_saved_rom(void)
{
    nvs_handle_t h;
    uint8_t v = 0xFF;
    if (nvs_open("tama", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, "rom", &v) != ESP_OK) v = 0xFF;
        nvs_close(h);
    }
    if (v < DG_ROM_SLOTS && s_roms[v].valid) {
        s_rom_idx = (int)v;
        return;
    }
    /* the remembered slot is gone (erased over USB, or this is a fresh board) */
    s_rom_idx = dg_rom_store_first();
}

static void save_rom_index(int idx)
{
    nvs_handle_t h;
    if (nvs_open("tama", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "rom", (uint8_t)idx);
        nvs_commit(h);
        nvs_close(h);
    }
}

/* ---- per-ROM save slots -------------------------------------------------
 * The toy itself has no storage, but the emulated machine is just registers
 * plus RAM, so a whole "pet" fits in ~1.3 KB. Each ROM version gets its own
 * slot, checked against a CRC of that ROM, so V1/V2/V3 never mix. Saves are
 * written every SAVE_INTERVAL_US and whenever something big happens (settings
 * menu, ROM switch), because the power key is hardware and cuts power without
 * telling the firmware. */
#define SAVE_MAGIC       0x31474744u          /* "DGG1" */
/* 60 s used to be fine when the write ran inline: the freeze was already there,
 * so a shorter interval only changed how often it happened.  Now that the write
 * runs in its own task the remaining cost is the flash erase itself (43.8 ms
 * measured), which stalls XIP no matter which task asked for it -- so the only
 * lever left is frequency.  180 s keeps "the cable was pulled" loss bounded
 * (a ROM switch and every menu exit still save immediately) while cutting the
 * visible hiccup to one every three minutes. */
#define SAVE_INTERVAL_US (180 * 1000 * 1000)
#define SAVE_BUF_SIZE    (4096)

typedef struct {
    uint32_t magic;
    uint32_t rom_crc;
    uint32_t state_size;
    uint32_t state_crc;
    uint32_t seq;
} save_hdr_t;

static uint8_t  s_save_buf[SAVE_BUF_SIZE];
static uint32_t s_rom_crc[DG_ROM_SLOTS];
static uint32_t s_save_seq;
static int64_t  s_last_save_us;

static uint32_t crc32_calc(const uint8_t *p, uint32_t n)
{
    return dg_crc32(p, n);
}

static void rom_crc_init(void)
{
    for (int i = 0; i < DG_ROM_SLOTS; i++) s_rom_crc[i] = s_roms[i].crc;
}

/* Pulls the slot table out of the partition layer into the RAM copy used by
 * the menu / HUD / save-slot checks. */
static void rom_table_load(void)
{
    for (int i = 0; i < DG_ROM_SLOTS; i++) dg_rom_store_get(i, &s_roms[i]);
}

static void switch_rom(int idx);      /* defined with the settings menu */
static void reset_save(int idx);      /* defined with the ROM slot list */
static void ui_rom_state(void);       /* defined with the HUD */
static void ui_rom_state_locked(void);/* same, for callers that hold the lock */
static void rom_activate(int idx);    /* defined with the console commands */
static int  con_getc(void);           /* defined with the console transport */

/* ---- game clock RAM map (1997 firmware, page-0 nibbles) -----------------
 * Reverse-engineered addresses (see dg_ram() in digimon_core.h).  RAM is
 * nibble organised, so every BCD number is split low/high across two adjacent
 * addresses -- reading only the low nibble is what made the first attempt at
 * this feature look like "seconds never move".
 *
 *   clock : 1A sec-lo  1B sec-hi  1C min-lo  1D min-hi  1E hour(1-12)  1F PM
 *   stage : 46 sec-lo  47 sec-hi  48 min-lo  49 min-hi  4A hr-lo  4B hr-hi
 *   next  : 4C min-lo  4D min-hi  4E hr-lo  4F hr-hi
 *
 * Two decoding traps, both read off the disassembly and confirmed on the unit:
 *
 *   - MINUTES ARE BCD, HOURS ARE NOT.  M(48-49) and M(4C-4D) are two decimal
 *     nibbles (23 min = 0x03,0x02), but M(4A-4B) and M(4E-4F) are a plain
 *     8-bit binary hour count split low/high (26 h = 4A=0xA, 4B=0x1).  BCD
 *     decoding the hour is correct only while it is below 16 and then drifts:
 *     at 0x1A (26 h) it reads 20 h, which is what made the toy look overdue.
 *   - next_evolution_at is FOUR nibbles.  Reading only 4E throws away the top
 *     half of the hour, so a 45-hour target (0x2D) displayed as 13 hours.
 *
 * The ROM does not evolve on "past due".  evolution_check at 0x0596 walks the
 * four nibbles of M(48-4B) against M(4C-4F) and only starts mode 9 when all
 * four are EQUAL; step over that minute and the evolution is lost for good.
 * Host probe (evo_probe.c): parked at next-2 it evolved 94 s later, parked at
 * next+5 it never did.  An hour byte of 0xFF in M(4E-4F) means "no further
 * evolution" (that is also how the ROM retires a target it missed).
 */
#define R_CLOCK_MIN_LO 0x01C
#define R_CLOCK_MIN_HI 0x01D
#define R_CLOCK_HOUR   0x01E
#define R_CLOCK_PM     0x01F
#define R_STAGE_MIN_LO 0x048
#define R_STAGE_MIN_HI 0x049
#define R_STAGE_HR_LO  0x04A
#define R_STAGE_HR_HI  0x04B
#define R_NEXT_MIN_LO  0x04C
#define R_NEXT_MIN_HI  0x04D
#define R_NEXT_HR_LO   0x04E
#define R_NEXT_HR_HI   0x04F
#define R_SPECIES_SLOT 0x00B
#define OSC1_PER_SEC   32768u

/* Pet age in seconds -- counted from OSC1 ticks, never from wall-clock time.
 *
 * The ROM keeps its own age in RAM and advances it only while the CPU is
 * running and awake, so a host timer drifts from what the toy reports.  Taking
 * deltas of dg_osc1_ticks() keeps the HUD and the ROM in step, counts the time
 * a SKIP really advanced, and survives the 32-bit wrap because only the
 * difference is used.
 *
 * Hatching is the species slot moving 0 -> 1: before that the counter belongs
 * to the previous pet.  The value is mirrored into NVS as "a<idx>" so a
 * reboot or a ROM switch keeps it; the CRC-keyed save carries the rest. */
static uint32_t s_pet_sec;
static uint32_t s_age_frac;
static uint32_t s_age_last_tick;
static uint8_t  s_last_species_slot;
static void age_reset(void);              /* defined after rom_load() */
static bool save_slot(int idx);           /* defined with the NVS save slots */
static lv_obj_t *s_skip_lbl;              /* "SKIP 2H" card while fast-forwarding */

static int ram_bcd(int lo, int hi)
{
    return dg_ram(hi) * 10 + dg_ram(lo);
}

/* 8-bit counter split low nibble / high nibble.  Counter-intuitive but real:
 * the stage and next-evolution HOURS are binary, only the minutes are BCD. */
static int ram_u8(int lo, int hi)
{
    return dg_ram(lo) | (dg_ram(hi) << 4);
}


/* minutes since this growth stage started / at which the next evolution fires */
static int stage_minutes_now(void)
{
    return ram_bcd(R_STAGE_MIN_LO, R_STAGE_MIN_HI) +
           ram_u8(R_STAGE_HR_LO, R_STAGE_HR_HI) * 60;
}

/* false once the ROM has retired the target (hour byte 0xFF) */
static bool stage_next_pending(void)
{
    return ram_u8(R_NEXT_HR_LO, R_NEXT_HR_HI) != 0xFF;
}

static int stage_minutes_next(void)
{
    return ram_bcd(R_NEXT_MIN_LO, R_NEXT_MIN_HI) +
           ram_u8(R_NEXT_HR_LO, R_NEXT_HR_HI) * 60;
}




/* Fast-forwards the pet by `minutes` of game time.
 *
 * This really executes those minutes instead of poking the clock registers.
 * Writing the stage clock forward does not work: the ROM only notices an
 * evolution when its own tick counters walk over next_evolution_at, so a
 * 0 -> 120 minute poke leaves the egg unhatched forever (measured in the host
 * probe and in the simulator).  The C3 runs the core ~55x real time, so the
 * cost is ~1.8 s per game minute: 5M = 9 s, 30M = 55 s, 2H = 3.5 min.
 *
 * Three things matter for the owner:
 *   - the result is written to NVS before returning, otherwise a power cycle
 *     silently throws the skipped time away (that was the "restart and nothing
 *     happened" report);
 *   - the key queue is polled inside the loop so C cancels instead of the toy
 *     looking dead for three minutes;
 *   - the label is updated a few times a second, which is what convinces the
 *     user it is working rather than hung. */
static void rom_skip_minutes(int minutes, const char *label)
{
    if (!s_have_rom || minutes <= 0) return;
    /* 24 h is the hard ceiling: the console path takes its argument straight
     * from atoi(), and total_ticks is a uint32 (1,966,080 ticks per game
     * minute), so anything past ~36 h used to wrap and either finish instantly
     * or hold the frame loop for tens of minutes.  The menu only offers 2 h. */
    #define SKIP_MAX_MINUTES (24 * 60)
    if (minutes > SKIP_MAX_MINUTES) minutes = SKIP_MAX_MINUTES;
    const uint32_t total_ticks = (uint32_t)((uint64_t)(uint32_t)minutes * 60u * OSC1_PER_SEC);

    /* Both entry points -- the SKIP TIME row and the console's `SKIP n` -- have
     * to show the same card.  The console path passed label=NULL and only
     * rewrote the (still hidden) label, so a 2 h skip ran with a frozen screen
     * and looked exactly like a crash. */
    char tag[24];
    if (!label) {
        snprintf(tag, sizeof tag, "SKIP %dM", minutes);
        label = tag;
    }
    if (s_skip_lbl && bsp_lvgl_lock(200)) {
        lv_label_set_text_fmt(s_skip_lbl, "%s\nC=STOP", label);
        lv_obj_remove_flag(s_skip_lbl, LV_OBJ_FLAG_HIDDEN);
        bsp_lvgl_unlock();
    }

    uint32_t start = dg_osc1_ticks();
    uint32_t target = start + total_ticks;
    long guard = 0;
    bool cancelled = false;
    int last_pct = -1;

    /* let LVGL actually paint the SKIP card before the core hogs the CPU */
    vTaskDelay(pdMS_TO_TICKS(120));

    int batch = 0;
    while ((int32_t)(dg_osc1_ticks() - target) < 0) {
        for (int i = 0; i < 8192; i++) { dg_step(); guard++; }
        batch++;

        dg_key_ev_t e;
        while (xQueueReceive(s_key_q, &e, 0) == pdTRUE) {
            if (e.mask == 1 && e.down) cancelled = true;   /* C cancels */
        }
        if (cancelled) break;

        /* Yield 1 ms out of every ~65k steps (~11 % of the CPU): enough for the
         * progress number to visibly tick over without dragging the skip out.
         * An earlier version yielded every 4096 steps and threw 95 % of the CPU
         * away, which is why a 2 h skip took over three minutes. */
        if ((batch & 7) == 0) {
            int pct = (int)(((uint64_t)(dg_osc1_ticks() - start) * 100u) / total_ticks);
            if (pct != last_pct && s_skip_lbl && bsp_lvgl_lock(20)) {
                last_pct = pct;
                lv_label_set_text_fmt(s_skip_lbl, "%s  %d%%\nC=STOP", label, pct);
                bsp_lvgl_unlock();
            }
            vTaskDelay(1);
        }
    }

    uint32_t done_ticks = dg_osc1_ticks() - start;
    s_pet_sec += done_ticks / OSC1_PER_SEC;   /* skipped time counts as owned time */
    s_age_last_tick = dg_osc1_ticks();        /* do not count it twice in age_tick */
    s_age_frac = 0;
    s_pic_valid = false;
    s_icon_state = 0xFF;
    s_icon_stale = true;
    /* Wall-clock pacing kept running while the skip held the loop: drop the
     * stale anchor so the next frame does not read the whole skip as one
     * (clamped) 200 ms stall and fast-forward another ~6.5k ticks. */
    s_pace_last_us = 0;
    s_pace_frac = 0;

    /* Commit right away: the autosave only runs every 60 s, and a toy that is
     * still busy skipping is exactly where the owner reaches for the power
     * switch.  Losing the skip here was the bug behind "rebooted, time did not
     * move". */
    save_slot(s_rom_idx);

    if (s_skip_lbl && bsp_lvgl_lock(200)) {
        lv_obj_add_flag(s_skip_lbl, LV_OBJ_FLAG_HIDDEN);
        bsp_lvgl_unlock();
    }

    ESP_LOGI(TAG, "skip %s: %s at %ld steps, stage %d/%d, age %lu s",
             cancelled ? "cancelled" : "done", label ? label : "-", guard,
             stage_minutes_now(), stage_minutes_next(), (unsigned long)s_pet_sec);
}


/* Maps slot idx and hands it to the core.  The core keeps the pointer, so the
 * mapping stays alive until the next slot is selected (dg_rom_store_map()
 * drops the previous one).  A slot whose image cannot be mapped reads as empty
 * rather than booting whatever happens to be in RAM. */
/* ---------------------------------------------------------- ROM patch -- */
/* The stock MORINO image never lets its own predator event (event 8 at
 * 0x03B8) run: the gate at 0x0F16 only raises it when RAM[0x09] holds 0xF,
 * and nothing in the image ever writes that byte -- the growth routine at
 * 0x0CD0 works on the VRAM page, not on RAM[0x09].  Verified on the device:
 * 70 s of wall time leaves RAM[0x09] untouched, and poking it by hand still
 * does not re-enter the gate because the gate sits on the pset 0x0F page.
 *
 * The patch rewrites the head of the gate so the raised flag is a byte the
 * firmware owns instead:
 *
 *   0F16: ld X,0x4B      (page 0x0F -> linear 0x14B)
 *   0F17: cp M(X),0x0
 *   0F18: jp z,0FF1      (not armed -> report "no event")
 *   0F19: ld M(X),0x0    (consume the trigger, one shot per write)
 *   0F1A: ld A,0x8       (event 8)
 *   0F1B: jp 0FEF        (hand it to the dispatcher)
 *
 * Everything past 0x0F1B is untouched, so event 8 itself still runs the
 * image's original handler: RAM[0x48]++ , the original beep, the original
 * sprite draw and the original RAM[0x5D] save/restore. */
static uint8_t *s_rom_patched;

static void rom_apply_patch(const uint8_t *src, uint32_t len)
{
    if (s_rom_patched) {
        free(s_rom_patched);
        s_rom_patched = NULL;
    }
    if (len < 0x2000u) return;                 /* not a 16 KiB board image */

    uint8_t *copy = (uint8_t *)malloc(len);
    if (!copy) {
        ESP_LOGW(TAG, "rom patch: out of memory, running stock image");
        return;
    }
    memcpy(copy, src, len);

    /* The gate at 0x0F16 is left alone: it still runs the stock
     * RAM[0x09]==0 / ==F checks that feed events 5 and 8. */
    /* 0x0F47 is `jp z,0F78`: the frame handler at 0x030F writes RAM[0x4A]=F on
     * every plain event-1 tick, so bit3 of 0x4A is set again before the next
     * frame and the predator probe at 0x0F78 is never reached.  Making the
     * branch unconditional sends every tick down 0x0F78; that block still
     * checks RAM[0x15]/0x140/0x141/0x149 against the image's own thresholds,
     * so event 6 only fires when the pet actually qualifies. */
    {
        const uint32_t a = 0x0F47u * 2u;
        if (a + 1u < len) {
            copy[a]     = 0x0Fu;            /* jp 0F78 (was jp z,0F78) */
            copy[a + 1] = 0x78u;
        }
    }
    s_rom_patched = copy;
    ESP_LOGI(TAG, "rom patch: event-8 gate unlocked at 0x0F16");
}

static bool rom_load(int idx)
{
    uint32_t len = 0;
    const uint8_t *p = dg_rom_store_map(idx, &len);
    if (!p || len == 0) {
        s_rom_ptr = NULL;
        s_rom_len = 0;
        return false;
    }
    s_rom_ptr = p;
    s_rom_len = len;
    uint32_t crc = dg_crc32(p, len);
    s_model = tama_model_lookup(crc, len);
    s_seg = s_model->seg;
    /* Only MORINO is patched: the gate layout above was read off that image.
     * DISABLED: the patch does make the image dispatch its own event 8 -- the
     * device showed RAM[0x148] flipping 0 -> F and RAM[0x14B] consumed back to
     * 0 -- but the image's sprite draw at 0x00F3 assumes the sub-state that
     * normally precedes a wild predator and paints the whole VRAM solid when
     * called from the idle frame loop.  Re-enable only after the sub-state
     * handshake (RAM[0x1E]/RAM[0x5D]/RAM[0xA0]) is understood. */
    const uint8_t *img = p;
    if (0 && s_model->name && strstr(s_model->name, "MORINO")) {
        rom_apply_patch(p, len);
        if (s_rom_patched) {
            img = s_rom_patched;
            s_rom_ptr = img;
        }
    }
    dg_init(img, len);
    dg_set_clock_hz(s_model->clock_hz);
    ESP_LOGI(TAG, "rom %s: %u B, crc %08lX, clock %lu Hz",
             s_model->name, (unsigned)len, (unsigned long)crc,
             (unsigned long)s_model->clock_hz);
    /* A freshly mapped ROM starts on the time-set screen; the assist window is
     * measured from here.  Whether the assist actually runs is decided by the
     * caller after it knows whether a save was restored (switch_rom /
     * rom_activate) -- see the note there. */
    s_rom_ready_us = esp_timer_get_time();
    /* Pacing re-anchors on the next frame (dg_init just zeroed the ticks). */
    s_pace_last_us = 0;
    s_pace_frac = 0;
    age_reset();
    s_pic_valid = false;
    s_icon_state = 0xFF;
    s_icon_stale = true;
    /* MORINO has the ? box (VRAM[137] bit0) that only lights for a predator
     * visit, so a knock there means "drive it off" and nothing else: gating on
     * the box removes every desk-bump false A.  The other seven ROMs have no
     * such field, and gating them would switch the knock off entirely, so they
     * stay ungated.  TAPG overrides this at runtime. */
    /* Which shells poll K0 bit3 for a knock:
     *   3 ANGEL  - 0x0A42, edge-count, same shape as Morino
     *   4 MORINO - 0x0A44, edge-count
     *   6 UMINO  - 0x0AB5, level test
     * Static: all three contain the sampler.  Dynamic (host core, 2026-12-06):
     * only Morino's runs.  60 minutes of ROM time on Angel left 0x0A17,
     * 0x0A42, 0x0EBE, 0x0EC3 and 0x0E9E at zero hits, and forcing the ROM's
     * own event bytes (0x209/0x218) did not make them reachable; Umino runs
     * 0x0A61 (jp nz,0AA9) 21943 times and never takes the branch.
     * The K0 interrupt handler masks the line on every model
     * (`and B,0x7` at 0x017A Angel / 0x017C Morino / 0x0DF2 Umino), so bit3
     * is not delivered through the input interrupt either.
     * Driving bit3 on Angel/Umino therefore feeds nothing and only perturbs
     * the "no key held" tests (cp M(X),0xF at 0x0745, cp M(X),0x0 at
     * 0x0910/0x0CC9/0x0FA2 on Angel).  Gate stays on Morino alone.
     * See docs/AUDIT-2026-12-06-KNOCK-REACHABILITY.md. */
    s_knock_gate = (idx == 3 || idx == 4 || idx == 6) ? 1 : 0;
    s_knock_gate_model = idx;      /* 4 = Morino: the unconditional path */
    s_knock_knock_mode = 2;   /* every read flips -> Y~0x80 -> 0x0A44 hits */
    s_knock_idle_mode  = 1;   /* quiet room -> Y~0x55 -> 0x0A44 misses */
    s_knock_jit_until_us = 0;
    s_knock_jit_state = s_knock_gate ? s_knock_idle_mode : 0;
    dg_knock_jitter(s_knock_jit_state);
    return true;
}

/* Play time follows the same rule as the save blob: keyed by ROM CRC so a ROM
 * carries its hours across a slot move.  "b%08x" vs the save's "r%08x". */
static void age_nvs_key(int idx, char *out, size_t n)
{
    if (idx < 0 || idx >= DG_ROM_SLOTS) { snprintf(out, n, "a%d", idx); return; }
    snprintf(out, n, "b%08x", (unsigned)s_rom_crc[idx]);
}

static void age_nvs_key_legacy(int idx, char *out, size_t n)
{
    snprintf(out, n, "a%d", idx);
}

/* Age counter accessors.
 *
 * age_reset() zeroes the counter and re-baselines the tick reference, which is
 * what a ROM switch and a fresh save both need: the 16 KiB models run a
 * different OSC1 divider, so a baseline captured under the previous ROM would
 * credit the new pet with minutes it never lived.  The counter is persisted
 * under the legacy "a<idx>" key; age_nvs_key_legacy() is the fallback when no
 * CRC-keyed value exists yet. */
static void age_reset(void)
{
    s_pet_sec = 0;
    s_age_frac = 0;
    s_age_last_tick = dg_osc1_ticks();
    s_last_species_slot = dg_ram(R_SPECIES_SLOT);
}

static void age_load(int idx)
{
    age_reset();
    if (idx < 0) return;
    nvs_handle_t h;
    if (nvs_open("tama", NVS_READONLY, &h) != ESP_OK) return;
    char key[16];
    uint32_t v = 0;
    age_nvs_key(idx, key, sizeof key);
    esp_err_t e = nvs_get_u32(h, key, &v);
    if (e != ESP_OK) {
        age_nvs_key_legacy(idx, key, sizeof key);
        e = nvs_get_u32(h, key, &v);
    }
    if (e == ESP_OK && v < 100000000ul) s_pet_sec = v;
    nvs_close(h);
}

static void age_save(int idx)
{
    if (idx < 0) return;
    nvs_handle_t h;
    if (nvs_open("tama", NVS_READWRITE, &h) != ESP_OK) return;
    char key[16];
    age_nvs_key(idx, key, sizeof key);
    nvs_set_u32(h, key, s_pet_sec);
    /* migrated: the slot-indexed key is dead weight from here on */
    age_nvs_key_legacy(idx, key, sizeof key);
    nvs_erase_key(h, key);
    nvs_commit(h);
    nvs_close(h);
}

/* Play time of any slot without disturbing the live counter: the active ROM
 * reads from RAM (it is fresher than NVS by up to one autosave), the others
 * straight out of their NVS key.  Used by the ROM slot list. */
static uint32_t age_peek(int idx)
{
    if (idx < 0 || idx >= DG_ROM_SLOTS) return 0;
    if (idx == s_rom_idx) return s_pet_sec;
    nvs_handle_t h;
    if (nvs_open("tama", NVS_READONLY, &h) != ESP_OK) return 0;
    char key[16];
    age_nvs_key(idx, key, sizeof key);
    uint32_t v = 0;
    esp_err_t e = nvs_get_u32(h, key, &v);
    if (e != ESP_OK) {
        age_nvs_key_legacy(idx, key, sizeof key);
        e = nvs_get_u32(h, key, &v);
    }
    if (e != ESP_OK || v >= 100000000ul) v = 0;
    nvs_close(h);
    return v;
}

/* 12H34M / 47M12S / 100H+ -- the shape the old AGE row used */
static void fmt_play_time(char *buf, size_t n, uint32_t sec)
{
    if (sec >= 100u * 3600u)
        snprintf(buf, n, "%uH+", (unsigned)(sec / 3600u));
    else if (sec >= 3600u)
        snprintf(buf, n, "%uH%02uM", (unsigned)(sec / 3600u), (unsigned)((sec / 60u) % 60u));
    else
        snprintf(buf, n, "%uM%02uS", (unsigned)(sec / 60u), (unsigned)(sec % 60u));
}

/* Advance the pet-age counter from OSC1 ticks.
 *
 * The 32-bit tick counter wraps every 36.4 h, so the delta is computed as
 * (uint32_t)(now - last) -- comparing "now > last" would freeze the age for
 * an hour after each wrap.  The remainder is carried in s_age_frac so a
 * 32768 Hz tick source still yields whole seconds.  s_age_last_tick is
 * re-baselined by age_reset(), never by this function. */
static void age_tick(void)
{
    if (!s_have_rom) return;
    uint8_t slot = dg_ram(R_SPECIES_SLOT);
    if (slot >= 1 && s_last_species_slot == 0) {
        s_pet_sec = 0;
        s_age_frac = 0;
        ESP_LOGI(TAG, "hatched: age counter starts at 0");
    }
    s_last_species_slot = slot;

    uint32_t now = dg_osc1_ticks();
    s_age_frac += now - s_age_last_tick;
    s_age_last_tick = now;
    if (s_age_frac >= OSC1_PER_SEC) {
        s_pet_sec += s_age_frac / OSC1_PER_SEC;
        s_age_frac %= OSC1_PER_SEC;
    }
}

/* Save keys are derived from the ROM's CRC32 instead of the slot index.
 *
 * Why: after the 8 -> 4 slot shuffle a save stayed behind on "s2" and whatever
 * ROM landed in slot 2 afterwards inherited it (same blob length, different
 * pet, and the exporter happily printed it under the new ROM's name).  Keying by
 * CRC makes export/import self-consistent no matter which slot a ROM sits in,
 * which is what "every ROM can export and import its save" actually requires.
 *
 * Keys are 9 chars ("r%08x"), well inside the 15-char NVS limit.  Read paths
 * fall back to the pre-V1.0 "s%u" key so a unit flashed before this change
 * keeps its pets; the first autosave writes the new key and drops the old one.
 */
static void slot_key(int idx, char *out, size_t n)
{
    if (idx < 0 || idx >= DG_ROM_SLOTS) { snprintf(out, n, "s%d", idx); return; }
    snprintf(out, n, "r%08x", (unsigned)s_rom_crc[idx]);
}

static void slot_key_legacy(int idx, char *out, size_t n)
{
    snprintf(out, n, "s%d", idx);
}

/* Reads the blob for slot idx: CRC key first, then the pre-1.0 slot key. */
static bool save_key_read(int idx, nvs_handle_t h, size_t *len)
{
    char key[16];
    slot_key(idx, key, sizeof key);
    esp_err_t e = nvs_get_blob(h, key, s_save_buf, len);
    if (e != ESP_OK) {
        slot_key_legacy(idx, key, sizeof key);
        *len = SAVE_BUF_SIZE;
        e = nvs_get_blob(h, key, s_save_buf, len);
    }
    return e == ESP_OK;
}

static bool save_slot(int idx)
{
    if (idx < 0 || idx >= DG_ROM_SLOTS || !s_roms[idx].valid) return false;
    save_hdr_t *hdr = (save_hdr_t *)s_save_buf;
    uint8_t *st = s_save_buf + sizeof(save_hdr_t);
    uint32_t size = dg_state_size();
    if (sizeof(save_hdr_t) + size > SAVE_BUF_SIZE) return false;

    dg_state_save(st);
    hdr->magic = SAVE_MAGIC;
    hdr->rom_crc = s_rom_crc[idx];
    hdr->state_size = size;
    hdr->state_crc = crc32_calc(st, size);
    hdr->seq = ++s_save_seq;

    nvs_handle_t h;
    if (nvs_open("tama", NVS_READWRITE, &h) != ESP_OK) return false;
    char key[16];
    slot_key(idx, key, sizeof key);
    esp_err_t e = nvs_set_blob(h, key, s_save_buf, sizeof(save_hdr_t) + size);
    if (e == ESP_OK) {
        char old[16];
        slot_key_legacy(idx, old, sizeof old);
        nvs_erase_key(h, old);            /* migrated to the CRC key */
        /* Play time rides in the same transaction.  It used to be a second
         * nvs_open + nvs_commit (age_save), which doubled the flash stall the
         * frame loop has to swallow on every autosave. */
        age_nvs_key(idx, old, sizeof old);
        nvs_set_u32(h, old, s_pet_sec);
        age_nvs_key_legacy(idx, old, sizeof old);
        nvs_erase_key(h, old);
        e = nvs_commit(h);
    }
    nvs_close(h);
    if (e == ESP_OK) {
        s_last_save_us = esp_timer_get_time();
        ESP_LOGI(TAG, "saved %s (%u B)", rom_name(idx), (unsigned)size);
    } else {
        ESP_LOGW(TAG, "save %s failed: %s", rom_name(idx), esp_err_to_name(e));
    }
    return e == ESP_OK;
}

/* ---- off-loop autosave ---------------------------------------------------
 * nvs_set_blob + nvs_commit erase a flash sector.  Measured on this board the
 * commit freezes the caller for 35-75 ms, and because the rolling autosave ran
 * inline in dg_task that freeze hit the frame loop, the key queue and the LCD
 * once per SAVE_INTERVAL_US -- on all eight models (PERF showed max == gap and
 * matched the commit, while busy never went above 2.5 ms).  That is the
 * "stutters now and then" symptom; the emulator itself is not slow.
 *
 * The snapshot is cheap: one dg_state_save() memcpy plus a CRC32 over 1.3 KB.
 * So the frame loop takes the snapshot and a low-priority task does the flash
 * write.  Anything that must be durable before it returns -- ROMBOOT, SAVEOUT,
 * the menu's RESET SAVE row -- keeps calling save_slot() inline.
 *
 * s_save_snap is deliberately a separate buffer from s_save_buf: the export and
 * import paths both use s_save_buf, and neither may scribble on a snapshot that
 * is still waiting for the flash write.  s_save_pending allows one in flight;
 * a second request is dropped rather than queued, because the next autosave
 * comes around in a minute anyway and the newest state is the one worth keeping.
 */
#define SAVE_SNAP_SIZE (4096)
static uint8_t   s_save_snap[SAVE_SNAP_SIZE];
static SemaphoreHandle_t s_save_sig;
static volatile bool s_save_pending;
static int       s_save_snap_idx;

static bool save_snapshot(int idx)
{
    if (idx < 0 || idx >= DG_ROM_SLOTS || !s_roms[idx].valid) return false;
    if (!s_save_sig) return false;                 /* no worker: caller must use save_slot() */
    if (s_save_pending) return false;              /* one already in flight */
    save_hdr_t *hdr = (save_hdr_t *)s_save_snap;
    uint8_t *st = s_save_snap + sizeof(save_hdr_t);
    const uint32_t size = dg_state_size();
    if (sizeof(save_hdr_t) + size > SAVE_SNAP_SIZE) return false;

    dg_state_save(st);
    hdr->magic = SAVE_MAGIC;
    hdr->rom_crc = s_rom_crc[idx];
    hdr->state_size = size;
    hdr->state_crc = crc32_calc(st, size);
    hdr->seq = s_save_seq + 1;                     /* committed by save_task */
    s_save_snap_idx = idx;
    s_save_pending = true;
    if (s_save_sig) xSemaphoreGive(s_save_sig);
    return true;
}

static void save_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (xSemaphoreTake(s_save_sig, portMAX_DELAY) != pdTRUE) continue;
        if (!s_save_pending) continue;
        const int idx = s_save_snap_idx;
        const save_hdr_t *hdr = (const save_hdr_t *)s_save_snap;
        const uint32_t size = hdr->state_size;
        const uint32_t seq = hdr->seq;
        const int64_t t0 = esp_timer_get_time();

        nvs_handle_t h;
        esp_err_t e = nvs_open("tama", NVS_READWRITE, &h);
        if (e == ESP_OK) {
            char key[16];
            slot_key(idx, key, sizeof key);
            e = nvs_set_blob(h, key, s_save_snap, sizeof(save_hdr_t) + size);
            if (e == ESP_OK) {
                char old[16];
                slot_key_legacy(idx, old, sizeof old);
                nvs_erase_key(h, old);             /* migrated to the CRC key */
                age_nvs_key(idx, old, sizeof old);
                nvs_set_u32(h, old, s_pet_sec);    /* play time rides along */
                age_nvs_key_legacy(idx, old, sizeof old);
                nvs_erase_key(h, old);
                e = nvs_commit(h);
            }
            nvs_close(h);
        }
        const uint32_t dur = (uint32_t)(esp_timer_get_time() - t0);
        s_pf_saves++;
        s_pf_save_us += dur;
        if (e == ESP_OK) {
            s_save_seq = seq;
            ESP_LOGI(TAG, "saved %s (%u B) off-loop in %lu us",
                     rom_name(idx), (unsigned)size, (unsigned long)dur);
        } else {
            ESP_LOGW(TAG, "save %s failed: %s", rom_name(idx), esp_err_to_name(e));
        }
        s_save_pending = false;
    }
}

static bool load_slot(int idx)
{
    if (idx < 0 || idx >= DG_ROM_SLOTS || !s_roms[idx].valid) return false;
    nvs_handle_t h;
    if (nvs_open("tama", NVS_READONLY, &h) != ESP_OK) return false;
    size_t len = sizeof(s_save_buf);
    if (!save_key_read(idx, h, &len)) { nvs_close(h); return false; }
    nvs_close(h);
    if (len < sizeof(save_hdr_t)) return false;

    const save_hdr_t *hdr = (const save_hdr_t *)s_save_buf;
    const uint8_t *st = s_save_buf + sizeof(save_hdr_t);
    if (hdr->magic != SAVE_MAGIC) return false;
    if (hdr->rom_crc != s_rom_crc[idx]) return false;      /* other ROM version */
    if (hdr->state_size != dg_state_size()) return false;  /* core changed */
    if (len != sizeof(save_hdr_t) + hdr->state_size) return false;
    if (hdr->state_crc != crc32_calc(st, hdr->state_size)) return false;
    if (dg_state_load(st, hdr->state_size) != 0) return false;

    if (hdr->seq > s_save_seq) s_save_seq = hdr->seq;
    s_last_save_us = esp_timer_get_time();
    age_load(idx);
    ESP_LOGI(TAG, "restored %s (seq %u)", rom_name(idx), (unsigned)hdr->seq);
    return true;
}

// ---- buttons ------------------------------------------------------------
static void on_button(bsp_btn_t btn, bsp_btn_ev_t ev, void *user)
{
    (void)user;
    /* UP = A (cycles the function icons, and adjusts hours in the clock screen)
     * DOWN = B (enters the highlighted function)
     * OK = C (cancels / back)
     * Verified against the ROM: mask 4 turns mode 0 into 2..8 step by step,
     * mask 2 sets submode 1 (enter) and toggles the clock screen, mask 1 backs
     * out.  Every event is forwarded -- the ROM owns the whole interaction. */
    uint8_t mask = btn == BSP_BTN_UP ? 4 : (btn == BSP_BTN_DOWN ? 2 : 1);

    /* The BSP also reports CLICK / DOUBLE / LONG.  Treating those as releases
     * (as the old `ev == PRESS ? 1 : 0` did) cut every long press short at the
     * driver's 500 ms long-press timer, which is why holding OK could never
     * reach the 1.2 s menu threshold.  Only the raw edges matter here. */
    if (ev != BSP_BTN_PRESS && ev != BSP_BTN_RELEASE) return;

    dg_key_ev_t e = { mask, (uint8_t)(ev == BSP_BTN_PRESS ? 1 : 0) };
    if (ev == BSP_BTN_PRESS) s_lat_edge_us = esp_timer_get_time();
    xQueueSend(s_key_q, &e, 0);
    /* Pull the frame task out of its wait so the press is consumed in this
     * slot instead of the next one.  Safe from the button timer task: the
     * notification only wakes dg_task, the queue carries the data. */
    if (s_dg_task_handle) xTaskNotifyGive(s_dg_task_handle);
}

// ---- rendering ----------------------------------------------------------
/* Returns 1 if anything was redrawn. Digimon's LCD is segment driven and only
 * changes a few times per second, so repainting the whole glass every frame
 * would eat the whole 20 ms budget on a single-core C3 (that showed up as a
 * task watchdog reset on the first hardware run). Compare against a 512-byte
 * shadow and touch the canvas only on a real change.
 *
 * The canvas covers the glass opening printed on the skin (192x96); the 32x16
 * matrix is drawn inside it at an integer pitch with a bare-glass gutter all
 * around, so the dots never sit on the bezel's inner shadow. */

/* ---- firmware-side predator ---------------------------------------------
 * The ROM's own predator chain cannot fire on real silicon.  0x0F16 only
 * reaches the 0x49/0x3C comparison when RAM[0x09]==0, but that path enters
 * 0x0F25, takes 0x0F26 jp nz,0F40 -> 0x0F78 -> 0x0F79 jp c,0F7C and returns
 * from 0x0FA5 to 0x0FA7 before 0x0F8A is ever read.  RAM[0x09]==0xF takes
 * 0x0F23 ld A,0x8 / 0x0F24 jp 0FEF, i.e. event 8, and returns.  The two
 * states are mutually exclusive, so 0x0F8A is dead code.
 * RAM[0x4B] is not the flag either: 0x09EE writes 0x05 because 0x09ED does
 * ld X,0x05 first.
 * So the port keeps its own "a predator is out there" flag and lets the knock
 * handler clear it.  The flag is surfaced two ways, both without touching the
 * dot matrix: the ? box lights up (icons bit4), and GATE/KNOCK report
 * pred/pev/fire/clear counters.  Nothing is drawn on top of the ROM's own
 * picture, so what you see on the glass is exactly what the ROM put there. */

/* Compares VRAM against the shadow and works out which dot-rows changed.
 * Deliberately free of LVGL so the caller can run it *outside* the LVGL lock:
 * at 50 fps the old code grabbed the mutex every frame even when nothing had
 * moved, which is the contention the digimon audit flagged.  Returns false when
 * the picture is identical (the overwhelmingly common case for an egg). */
static bool lcd_sample(void)
{
    const uint8_t *v = dg_vram();
    const uint32_t vlen = dg_vram_len();
    bool changed = !s_pic_valid;
    int r0 = DG_LCD_H, r1 = -1;

    /* Fast path: the 169-byte VRAM is identical to the previous frame in ~98%
     * of frames (PERF paint=457 of 24 441), so a short memcmp skips the whole
     * 32x16 table scan.  A model swap or the first frame sets s_pic_valid=false
     * and falls through to the full scan. */
    if (s_pic_valid && vlen == s_vram_shadow_len &&
        vlen <= sizeof s_vram_shadow && memcmp(v, s_vram_shadow, vlen) == 0) {
        return false;
    }
    if (vlen <= sizeof s_vram_shadow) {
        memcpy(s_vram_shadow, v, vlen);
        s_vram_shadow_len = vlen;
    }

    for (int r = 0; r < DG_LCD_H; r++) {
        for (int c = 0; c < DG_LCD_W; c++) {
            uint16_t cell = s_seg[r][c];
            uint8_t byte = (uint8_t)(cell & 0xFF);
            uint8_t bit  = (uint8_t)(cell >> 8);
            uint8_t on = (byte < vlen) && ((v[byte] >> bit) & 1u) ? 1u : 0u;
            if (on != s_last_pic[r][c]) {
                s_last_pic[r][c] = on;
                changed = true;
                if (r < r0) r0 = r;
                if (r > r1) r1 = r;
            }
        }
    }

    if (!changed) return false;
    if (!s_pic_valid || r1 < r0) {          /* first paint / model swap */
        s_dirty_full = true;
        s_dirty_r0 = 0;
        s_dirty_r1 = DG_LCD_H - 1;
    } else {
        s_dirty_full = false;
        s_dirty_r0 = (uint8_t)r0;
        s_dirty_r1 = (uint8_t)r1;
    }
    s_pic_valid = true;
    return true;
}

/* Grid line tone: a darkened copy of the glass (a fixed grey reads as graph
 * paper).  The line is 1 px and cannot get thinner, so it is also dithered
 * (every other pixel along the line) -- that halves the apparent contrast and
 * reads as a hairline instead of a gutter. */
#define DG_GRID_N       32
#define DG_GRID_DITHER  0
static inline uint16_t darken565(uint16_t c)
{
    uint16_t r5 = (uint16_t)(((c >> 11) & 0x1F) * (DG_GRID_N - 1) / DG_GRID_N);
    uint16_t g6 = (uint16_t)(((c >> 5) & 0x3F) * (DG_GRID_N - 1) / DG_GRID_N);
    uint16_t b5 = (uint16_t)((c & 0x1F) * (DG_GRID_N - 1) / DG_GRID_N);
    return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}

static inline int grid_px(int x, int y)
{
#if DG_GRID_DITHER
    return ((x ^ y) & 1) == 0;
#else
    (void)x; (void)y;
    return 1;
#endif
}

/* Repaints the dirty band and invalidates only its rectangle.  Caller holds the
 * LVGL lock and must have run lcd_sample() first.
 *
 * The pixel grid is a closed box over the matrix: every 6x6 cell is 5 px of ink
 * plus its own line on the right/bottom, and the canvas' one spare pixel on the
 * top/left carries the two closing lines.  The wipe always covers the whole
 * canvas width (and, on a full repaint, the spare margin too) -- missing that is
 * what left the boot-time dark line along y=71.
 */
static void lcd_paint(void)
{
    const uint16_t base = s_glass_base;
    const uint16_t gap = darken565(base);
    const uint16_t lit = GLASS_TONE[DG_LCD_TONE][2];

    const int r0 = s_dirty_full ? 0 : s_dirty_r0;
    const int r1 = s_dirty_full ? DG_LCD_H - 1 : s_dirty_r1;
    const int gw = DG_GRID_OX + DG_LCD_W * DG_PITCH;      /* 193 */
    const int gh = DG_GRID_OY + DG_LCD_H * DG_PITCH;      /* 97 */
    int y_top, y_bot;

    if (s_dirty_full) {
        y_top = 0;                       /* include the spare top row */
        y_bot = gh;
    } else {
        y_top = DG_GRID_OY + r0 * DG_PITCH;
        y_bot = DG_GRID_OY + (r1 + 1) * DG_PITCH;
    }
    for (int y = y_top; y < y_bot; y++) {
        uint16_t *dst = &s_canvas_buf[y * s_view_w];
        const uint16_t *bg = s_canvas_bg ? &s_canvas_bg[y * s_view_w] : NULL;
        for (int x = 0; x < gw; x++) dst[x] = bg ? bg[x] : base;
    }

    for (int r = r0; r <= r1; r++) {
        const int y0 = DG_GRID_OY + r * DG_PITCH;
        for (int c = 0; c < DG_LCD_W; c++) {
            const int x0 = DG_GRID_OX + c * DG_PITCH;
            const int xe = x0 + DG_PITCH - 1;
            const uint16_t ink = s_last_pic[r][c] ? lit : base;
            const uint16_t *bgrow = s_canvas_bg ? &s_canvas_bg[y0 * s_view_w] : NULL;
            for (int y = y0; y < y0 + DG_PITCH - 1; y++) {
                uint16_t *dst = &s_canvas_buf[y * s_view_w];
                const uint16_t *bgp = bgrow ? &s_canvas_bg[y * s_view_w] : NULL;
                for (int x = x0; x < x0 + DG_PITCH - 1; x++)
                    dst[x] = s_last_pic[r][c] ? ink : (bgp ? bgp[x] : base);
                if (grid_px(xe, y)) dst[xe] = gap;
            }
            uint16_t *bot = &s_canvas_buf[(y0 + DG_PITCH - 1) * s_view_w];
            for (int x = x0; x < x0 + DG_PITCH; x++)
                if (grid_px(x, y0 + DG_PITCH - 1)) bot[x] = gap;
        }
    }

    /* closing lines: top across the full width, left down the full height */
    if (s_dirty_full) {
        uint16_t *top = &s_canvas_buf[0];
        for (int x = 0; x < gw; x++) if (grid_px(x, 0)) top[x] = gap;
    }
    for (int y = y_top; y < y_bot; y++) {
        if (y >= gh) break;
        if (grid_px(0, y)) s_canvas_buf[y * s_view_w] = gap;
    }

    s_icon_stale = true;
    lv_area_t area = { s_view_x, s_view_y + y_top,
                       s_view_x + s_view_w - 1, s_view_y + y_bot - 1 };
    lv_obj_invalidate_area(s_canvas, &area);
}

/* Kept for the first paint and for callers that already hold the lock. */
static int render_lcd(void)
{
    if (!lcd_sample()) return 0;
#ifdef DG_SIM_UART0_INPUT
    int64_t diag_t0 = esp_timer_get_time();
#endif
    lcd_paint();
#ifdef DG_SIM_UART0_INPUT
    {
        uint32_t dt = (uint32_t)(esp_timer_get_time() - diag_t0);
        s_diag_redraws++;
        s_diag_render_us += dt;
        if (dt > s_diag_render_max) s_diag_render_max = dt;
    }
#endif
    return 1;
}

/* ---- function-icon band --------------------------------------------------
 * Eight LCD segments sit on the same glass, outside the 32x16 matrix, and the
 * ROM drives them.  Painting them from VRAM is all the UI we need: the ROM
 * decides which icon is highlighted (mode 2..8) and when the alert icon lights,
 * so no firmware-side cursor exists and nothing has to be suppressed while the
 * egg has not hatched.  Only eight bit lookups run per frame, and the canvas is
 * touched only when one of them flips.
 *
 * The sprites are slot-sized (8 columns x 4 dot-rows) with the glass colour
 * baked in, so they are blitted straight into the glass canvas - the band is
 * part of the LCD, not a row of widgets sitting on the shell. */
static uint8_t icon_bits(void)
{
    const uint8_t *v = dg_vram();
    const uint32_t len = dg_vram_len();
    uint8_t state = 0;
    for (int i = 0; i < 8; i++) {
        uint8_t byte = ICON_SEG[i][0];
        uint8_t bit = ICON_SEG[i][1];
        if (byte < len && ((v[byte] >> bit) & 1u)) state |= (uint8_t)(1u << i);
    }
    return state;
}

static void blit_slot(const lv_image_dsc_t *img, int x, int y)
{
    const uint16_t *src = (const uint16_t *)img->data;
    for (int r = 0; r < DG_SLOT_H; r++) {
        int dy = y + r;
        if (dy < 0 || dy >= s_view_h) continue;
        uint16_t *dst = &s_canvas_buf[dy * s_view_w + x];
        const uint16_t *s = &src[r * DG_SLOT_W];
        for (int c = 0; c < DG_SLOT_W; c++) {
            int dx = x + c;
            if (dx >= 0 && dx < s_view_w) dst[c] = s[c];
        }
    }
}

static void __attribute__((unused)) render_icons(void)
{
    /* Tamagotchi has no LCD icon band.  A P1 shell prints food / light / play /
     * medicine, but those are paint on the plastic, not segments: the ROM only
     * ever writes the 32x16 matrix.  The caller skips this function; the body
     * stays so the sprite tables keep their only reference (and so a future
     * Digimon-style build can put the band back). */
    return;
    uint8_t state = icon_bits();
    if (!s_icon_stale && state == s_icon_state) return;

    const int slot_w = DG_GLASS_W / 4;          /* 8 columns = 56 px at pitch 7 */
    for (int i = 0; i < 8; i++) {
        int col = i & 3, row = i >> 2;
        int x = col * slot_w;
        int y = row ? DG_GLASS_H - DG_BAND_H : 0;
        blit_slot((state >> i) & 1u ? ICON_FILLED[i] : ICON_OUTLINE[i], x, y);
    }
    s_icon_stale = false;
    lv_obj_invalidate(s_canvas);

    /* Text-mode acceptance check for hardware runs: bit i = icon i lit,
     * plus the ROM's own UI state so the log can be read without a camera.
     * Only on a real state change - the bands are re-blitted every time the
     * matrix repaints, and logging each of those buried the console. */
    if (state != s_icon_state) {
        s_icon_state = state;
        ESP_LOGI(TAG, "icons=%02X mode=%X sub=%X",
                 state, dg_ram(0x009), dg_ram(0x00A));
    }
}

/* ---- settings menu ------------------------------------------------------
 * Hold OK (MENU_HOLD_US) in the game to open it; inside, a short C press closes
 * it again, so there is no EXIT row any more.  The power key is a hardware
 * latch that is not wired to the MCU, so it cannot be used here at all.
 *   A (UP)     move the yellow cursor
 *   B (DOWN)   change the value / run the action / open the ROM sub-list
 *   C (OK)     close the menu (BACK inside the ROM sub-list)
 * While it is open the ROM receives no key events.
 *
 * Seven rows, time first: SKIP TIME, PLAY TIME, then the settings proper.
 * SAVE OUT / SAVE IN are gone on purpose -- saving belongs to the PC tool
 * (tools/digimon_studio.html drives SAVEOUT / SAVEIN), and duplicating a 25 s
 * blocking import on a 240 px panel was never a good idea.  The console
 * commands themselves are untouched. */
#define MENU_ROWS 7
enum { M_SKIP, M_PLAY, M_ROM, M_BRIGHT, M_VOL, M_AUTO, M_CLOCK };

/* Build identity.  V1.0 froze the scope to P1 / P2 / ANGEL.  V1.1 reopens it:
 * all eight E0C6200 models run from real ROM slots (DG_ROM_SLOTS 8), the icon
 * band is driven straight from the ROM's VRAM instead of a firmware simulation,
 * the face artwork shows through the matrix, and A+C finally resets a dead pet.
 * V1.1.2 is the save-import hardening ported from digimon v2.1.7: every failure
 * path now logs and answers instead of dropping into a bare timeout.
 * V1.1.3 is the digimon cross-check pass: sdkconfig.defaults rebuilt so a fresh
 * tree keeps 8 MB flash and -O2, LVGL pool guards around both panels, and a MEM
 * command that prints the pool / heap headroom.
 * V1.1.4 is the responsiveness pass: the rolling autosave moved off the frame
 * loop (its NVS commit froze the picture for 35-75 ms once a minute on all eight
 * models), the A-key holdback dropped from 120 ms to 40 ms with a 150 ms tap
 * pulse so a click lands inside one ROM key scan, and PERF reports saves/saveavg. */
/* Version string has exactly one source: version.txt -> esp_app_desc.
 * There used to be a hand-written literal here that said "V1.1.4" and stopped
 * being maintained, so a V1.2.4 image showed "SETTINGS V1.1.4" in the panel
 * and "tama-passport V1.1.4" in the boot log.  Both now read the descriptor.
 * (A CMake-injected macro was tried first; add_compile_definitions() did not
 * reach the main component, so the fallback "dev" shipped instead.) */

/* SKIP TIME: consumed when the panel closes, never persisted */
static const uint8_t SKIP_MINUTES[] = { 0, 5, 30, 60, 120 };
static const char *const SKIP_TEXT[] = { "OFF", "5M/9S", "30M/38S", "1H/75S", "2H/150S" };
#define SKIP_COUNT ((int)(sizeof SKIP_MINUTES / sizeof SKIP_MINUTES[0]))
static uint8_t s_skip_idx;

/* PLAY TIME reset is two-step: the first B only arms it, so a stray press
 * while scrolling down the list cannot wipe the counter. */
static bool s_play_reset_armed;

static lv_obj_t *s_menu;
static lv_obj_t *s_menu_row[MENU_ROWS];
static lv_obj_t *s_menu_val[MENU_ROWS];
static bool s_menu_open;
static int s_menu_sel;
/* Held-key repeat inside the menu: one row per press is fine for a two-item
 * list but miserable for eight ROM slots, so A (and the value rows' B) repeat
 * after MENU_REPEAT_DELAY_US and then every MENU_REPEAT_US. */
#define MENU_REPEAT_DELAY_US 400000
#define MENU_REPEAT_US        90000
static uint8_t s_menu_key_mask;      /* A or B currently held (0 = none) */
static int64_t s_menu_key_us;        /* when it went down */
static int64_t s_menu_rep_us;        /* last repeat it produced */

/* second level: every ROM slot with the play time stored next to its save */
/* second level: every ROM slot with the play time stored next to its save,
 * plus one danger row at the bottom that wipes a save after two confirmations */
#define ROM_MENU_ROWS (DG_ROM_SLOTS + 1)
#define ROM_RESET_ROW DG_ROM_SLOTS
static lv_obj_t *s_rom_menu;
static lv_obj_t *s_rom_row[ROM_MENU_ROWS];
static lv_obj_t *s_rom_lbl[ROM_MENU_ROWS];
static lv_obj_t *s_rom_time[ROM_MENU_ROWS];
static bool s_rom_menu_open;
static int s_rom_sel;              /* 0..7 = slot, DG_ROM_SLOTS = reset row */
static int s_rom_confirm;          /* 0 idle, 1 = SURE?, 2 = REALLY? */
static uint8_t s_bright = 100;      /* 20..100 % */
static uint8_t s_vol = 20;          /* 0..100 %, default 20 */
/* Background artwork zoom in percent (100 = 1:1).  Scales ONLY the skin image:
 * the matrix canvas keeps its coordinates and its size, so the picture in the
 * glass never changes size.  The printed icons and their lit tiles are firmware
 * objects standing at skin coordinates, so they have to ride the same transform
 * or the petals drift away from the icons sitting on them (icons_layout()). */
static uint8_t s_bg_zoom = 100;
static int16_t s_icon_dx, s_icon_dy;    /* ICONX / ICONY: pixel nudge, skin px */
static uint8_t s_icon_zoom;             /* ICONZ: 0 = follow ZOOM, else 50..200 */
static const tama_icon_t *s_icon_tbl;   /* live slot geometry (icons_setup) */
static uint16_t s_auto_sec;         /* screen-off timeout, 0 = never */
static bool s_screen_off;
static int64_t s_last_key_us;

static const uint8_t BRIGHT_STEPS[] = { 20, 30, 40, 50, 60, 70, 80, 90, 100 };
static const uint8_t VOL_STEPS[]    = { 0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100 };
static const uint16_t AUTO_STEPS[]  = { 0, 15, 30, 60, 120, 300 };

#define MENU_YELLOW 0xFFD928

static uint8_t next_u8(const uint8_t *steps, int n, uint8_t cur)
{
    for (int i = 0; i < n; i++) if (steps[i] == cur) return steps[(i + 1) % n];
    return steps[0];
}

static uint16_t next_u16(const uint16_t *steps, int n, uint16_t cur)
{
    for (int i = 0; i < n; i++) if (steps[i] == cur) return steps[(i + 1) % n];
    return steps[0];
}

static void save_ui_settings(void)
{
    nvs_handle_t h;
    if (nvs_open("tama", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "bright", s_bright);
        nvs_set_u8(h, "vol", s_vol);
        nvs_set_u16(h, "auto", s_auto_sec);
        nvs_set_u8(h, "shell", s_shell);
        nvs_set_u8(h, "bgz", s_bg_zoom);
        nvs_set_i16(h, "icx", s_icon_dx);
        nvs_set_i16(h, "icy", s_icon_dy);
        nvs_set_u8(h, "icz", s_icon_zoom);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void load_ui_settings(void)
{
    nvs_handle_t h;
    uint8_t v8;
    uint16_t v16;
    int16_t v16s;
    if (nvs_open("tama", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_u8(h, "bright", &v8) == ESP_OK && v8 >= 20 && v8 <= 100) s_bright = v8;
    if (nvs_get_u8(h, "vol", &v8) == ESP_OK && v8 <= 100) s_vol = v8;
    if (nvs_get_u16(h, "auto", &v16) == ESP_OK) s_auto_sec = v16;
    if (nvs_get_u8(h, "shell", &v8) == ESP_OK && v8 < SHELL_COUNT) s_shell = v8;
    if (nvs_get_u8(h, "bgz", &v8) == ESP_OK && v8 >= 100 && v8 <= 200) s_bg_zoom = v8;
    if (nvs_get_i16(h, "icx", &v16s) == ESP_OK && v16s >= -64 && v16s <= 64) s_icon_dx = v16s;
    if (nvs_get_i16(h, "icy", &v16s) == ESP_OK && v16s >= -64 && v16s <= 64) s_icon_dy = v16s;
    if (nvs_get_u8(h, "icz", &v8) == ESP_OK && (v8 == 0 || (v8 >= 50 && v8 <= 200))) s_icon_zoom = v8;
    nvs_close(h);
}

/* ---- icon layer geometry -------------------------------------------------
 * The printed icons are LVGL objects at skin coordinates instead of pixels
 * baked into the artwork -- that is what lets the shell scale while they stay
 * put.  "Stay put" only looks right at ZOOM 100 though: the flowers they sit on
 * belong to the skin and move outwards as it scales, so past ~110 an icon ends
 * up half a petal off.  icons_layout() feeds every slot the same mapping
 * lv_image_set_scale() uses on the skin (an image scales around its own centre,
 * so the fixed point is the artwork centre 160,120) and adds ICONX/ICONY as a
 * plain pixel nudge for the last millimetre.  ICONZ pins the icon layer to its
 * own zoom instead of following ZOOM.  Caller holds the LVGL lock. */
#define DG_SKIN_CX (TAMA_SKIN_W / 2)
#define DG_SKIN_CY (TAMA_SKIN_H / 2)

static int icon_zoom_pct(void)
{
    return s_icon_zoom ? (int)s_icon_zoom : (int)s_bg_zoom;
}

static void icons_layout(void)
{
    if (!s_icon_tbl) return;
    const int z = icon_zoom_pct();
    const int inset = (ICON_TILE_INSET * z + 50) / 100;
    const uint32_t iscale = (uint32_t)((256 * z) / 100);

    for (int i = 0; i < TAMA_ICON_MAX; i++) {
        const tama_icon_t *t = &s_icon_tbl[i];
        if (!s_icon_bg[i] || t->w == 0 || !t->bits) continue;
        /* slot centre in skin px -> panel px */
        const int cx = DG_SKIN_CX + ((t->x * 2 + (int)t->w - 2 * DG_SKIN_CX) * z) / 200 + s_icon_dx;
        const int cy = DG_SKIN_CY + ((t->y * 2 + (int)t->h - 2 * DG_SKIN_CY) * z) / 200 + s_icon_dy;
        const int w_s = ((int)t->w * z + 50) / 100;
        const int h_s = ((int)t->h * z + 50) / 100;
        const int bw = w_s + 2 * inset;
        const int bh = h_s + 2 * inset;

        /* printed glyph: keeping the object centre on the mapped slot centre is
         * enough, the widget itself scales around that centre */
        lv_obj_set_pos(s_icon_ink[i], cx - (int)t->w / 2, cy - (int)t->h / 2);
        lv_image_set_scale(s_icon_ink[i], iscale);

        /* lit tile: the box grows, the knocked-out glyph inside grows with it,
         * and both stay centred on the same point */
        lv_obj_set_size(s_icon_bg[i], bw, bh);
        lv_obj_set_pos(s_icon_bg[i], cx - bw / 2, cy - bh / 2);
        lv_obj_set_style_radius(s_icon_bg[i], (5 * z + 50) / 100, 0);
        lv_obj_set_pos(s_icon_img[i], (bw - (int)t->w) / 2, (bh - (int)t->h) / 2);
        lv_image_set_scale(s_icon_img[i], iscale);
    }
}

/* Same, for the console commands: they run outside the LVGL lock. */
static void icons_layout_sync(void)
{
    if (bsp_lvgl_lock(200)) {
        icons_layout();
        bsp_lvgl_unlock();
    }
}

/* Scales the skin image around its centre (the panel centre).  The 32x16 canvas
 * is a separate object at a fixed position, so the game picture keeps its size
 * and place while the shell/bezel grows; the icons follow the artwork through
 * icons_layout().  Caller does not need the LVGL lock. */
static void apply_bg_zoom(void)
{
    if (!s_skin_img) return;
    if (bsp_lvgl_lock(200)) {
        lv_image_set_scale(s_skin_img, (uint32_t)((256u * s_bg_zoom) / 100u));
        lv_image_set_antialias(s_skin_img, true);
        lv_obj_invalidate(s_skin_img);
        icons_layout();
        bsp_lvgl_unlock();
    }
}

/* ---- power: the core drops to 80 MHz while the panel is dark ------------ */
static portMUX_TYPE s_pwr_mux = portMUX_INITIALIZER_UNLOCKED;

static void dg_cpu_set(int mhz)
{
    rtc_cpu_freq_config_t cfg;
    if (!rtc_clk_cpu_freq_mhz_to_config((uint32_t)mhz, &cfg)) {
        ESP_LOGW(TAG, "cpu %d MHz is not a supported step", mhz);
        return;
    }
    portENTER_CRITICAL(&s_pwr_mux);
    rtc_clk_cpu_freq_set_config(&cfg);
    portEXIT_CRITICAL(&s_pwr_mux);
}

static void screen_set(bool off)
{
    s_screen_off = off;
    bsp_display_backlight(off ? 0 : s_bright);
    s_last_key_us = esp_timer_get_time();
    /* Power: both 160 and 80 MHz are PLL-sourced on the C3 and APB stays at
     * 80 MHz for both, so the LCD SPI, the I2S clocks and the USB-Serial-JTAG
     * peripheral are untouched -- only the core slows down.  ROM time comes
     * from dg_osc1_ticks(), never from the CPU clock, so the pet keeps ageing
     * at exactly the same rate while the panel is dark. */
    if (off) {
        s_wake_mask = 0;
        dg_cpu_set(80);
    } else {
        dg_cpu_set(160);
        /* Nothing was painted while the panel was dark: force a full repaint
         * on the next frame, icon band included. */
        s_pic_valid = false;
        s_vram_shadow_len = 0;
        s_icon_bits = 0xFF;
    }
    ESP_LOGI(TAG, "screen %s (cpu %d MHz)", off ? "off" : "on", off ? 80 : 160);
}

/* ---- save slot export / import over the USB console ---------------------
 * Export prints the slot as hex between SAVEBEGIN/SAVEEND lines; import reads
 * the same thing back.  Both go through the same USB cable the logs use, so a
 * backup is a copy-paste on the PC side. */
static char s_hexbuf[80];

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* Protocol replies go out through here instead of bare con_printf().  On hardware
 * that is just stdout (USB-Serial-JTAG).  In the simulator build it is
 * esp_rom_printf: the wasm emulator forwards UART0 TX only for polling writes,
 * not for the UART driver's interrupt path, so con_printf() would vanish there and
 * the verification script would have nothing to assert on. */
static void con_printf(const char *fmt, ...)
{
    /* 192 was enough for DUMP but silently truncated the longer STATE line
     * (~220 chars) in the middle of age=... -- keep headroom. */
    char buf[384];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
#ifdef DG_SIM_UART0_INPUT
    esp_rom_printf("%s", buf);
#else
    fputs(buf, stdout);
    fflush(stdout);
#endif
}

/* ---- screenshot over the console -----------------------------------------
 * There is no framebuffer to read back: the display renders in 40-line strips
 * (single 320x40 partial buffer, no PSRAM), so a whole-screen snapshot would
 * need 153 KB that this target does not have.  Instead the shot is rebuilt from
 * the strips LVGL already hands to the panel: `SHOT` arms a hook on
 * LV_FLUSH_START, forces a full-screen invalidate, and every flushed strip is
 * streamed as run-length hex with its coordinates.  The host script
 * (tools/tama_shot.py) pastes the strips back together into a PNG.
 *
 * Data at FLUSH_START is still native RGB565: esp_lvgl_port swaps the bytes in
 * its own flush callback, which runs after this event. */
static volatile uint8_t s_shot_left;
#define SHOT_STRIPS 8            /* 240 / 40 lines = 6, leave headroom */
/* While a shot is being streamed the renderer must not touch the canvas: the
 * pet animates every second, and a second invalidation mid-capture would flush a
 * later frame into the middle of the strips, which reads as a torn line. */
static volatile bool s_shot_freeze;
static int64_t s_shot_freeze_us;

static void shot_flush_cb(lv_event_t *e)
{
    if (!s_shot_left) return;
    lv_display_t *disp = lv_event_get_target(e);
    const lv_area_t *area = (const lv_area_t *)lv_event_get_param(e);
    lv_draw_buf_t *buf = disp ? lv_display_get_buf_active(disp) : NULL;
    if (!area || !buf || !buf->data) return;

    const int w = (int)lv_area_get_width(area);
    const int h = (int)lv_area_get_height(area);
    if (w <= 0 || h <= 0) return;
    if (buf->header.stride < (uint32_t)w * 2) return;

    s_shot_left--;
    con_printf("STRIP %d %d %d %d\n", (int)area->x1, (int)area->y1, w, h);
    const uint8_t *base = buf->data;
    const uint32_t stride = buf->header.stride;
    for (int y = 0; y < h; y++) {
        const uint16_t *row = (const uint16_t *)(base + (uint32_t)y * stride);
        int x = 0, col = 0;
        while (x < w) {
            const uint16_t c = row[x];
            int run = 1;
            while (x + run < w && row[x + run] == c && run < 0xFFFF) run++;
            con_printf("%04X%04X", (unsigned)run, (unsigned)c);
            x += run;
            if (++col == 8) { con_printf("\n"); col = 0; }
        }
        if (col) con_printf("\n");
    }
    con_printf("STRIPEND\n");

    /* the bottom strip is the last one: let the renderer run again */
    if (area->y2 >= lv_display_get_vertical_resolution(disp) - 1) s_shot_freeze = false;
}

static void save_export(int idx)
{
    if (idx < 0 || idx >= DG_ROM_SLOTS) { con_printf("SAVEBAD %d\n", idx); fflush(stdout); return; }
    if (!s_roms[idx].valid) { con_printf("SAVEEMPTY %d\n", idx); fflush(stdout); return; }

    nvs_handle_t h;
    size_t len = sizeof(s_save_buf);
    if (nvs_open("tama", NVS_READONLY, &h) != ESP_OK) {
        con_printf("SAVEBAD nvs\n");
        fflush(stdout);
        return;
    }
    bool got = save_key_read(idx, h, &len);
    nvs_close(h);
    if (!got) {
        ESP_LOGW(TAG, "export: no slot for %s", rom_name(idx));
        con_printf("SAVEEMPTY %s\n", rom_name(idx));
        fflush(stdout);
        return;
    }

    /* Refuse to hand out a blob that belongs to another ROM: that is exactly what
     * the old slot-indexed keys did after the 8 -> 4 slot shuffle, and a
     * mislabelled export silently poisons the PC-side backups. */
    const save_hdr_t *hdr = (const save_hdr_t *)s_save_buf;
    if (len < sizeof(save_hdr_t) || hdr->magic != SAVE_MAGIC ||
        hdr->rom_crc != s_rom_crc[idx] ||
        len != sizeof(save_hdr_t) + hdr->state_size) {
        con_printf("SAVEMISMATCH %s blobcrc=%08x romcrc=%08x len=%u\n",
                   rom_name(idx),
                   (unsigned)(len >= sizeof(save_hdr_t) && hdr->magic == SAVE_MAGIC
                              ? hdr->rom_crc : 0u),
                   (unsigned)s_rom_crc[idx], (unsigned)len);
        fflush(stdout);
        return;
    }

    /* Trailing state_crc lets the host verify the hex block without knowing the
     * core's state layout (the SAVEIN side checks it again anyway). */
    con_printf("SAVEBEGIN %s %u %08x\n", rom_name(idx), (unsigned)len,
               (unsigned)hdr->state_crc);
    for (size_t i = 0; i < len; i += 32) {
        size_t n = len - i;
        if (n > 32) n = 32;
        for (size_t k = 0; k < n; k++) {
            static const char hx[] = "0123456789abcdef";
            s_hexbuf[k * 2] = hx[(s_save_buf[i + k] >> 4) & 0xF];
            s_hexbuf[k * 2 + 1] = hx[s_save_buf[i + k] & 0xF];
        }
        s_hexbuf[n * 2] = 0;
        con_printf("%s\n", s_hexbuf);
    }
    con_printf("SAVEEND\n");
    fflush(stdout);
}

/* returns 1 on success; waits up to wait_ms for the whole blob */
static int save_import(int idx, int wait_ms)
{
    static char line[128];
    size_t got = 0;
    bool started = false;
    bool early_end = false;     /* SAVEEND arrived before any usable payload */
    int dbg_stray = 0;          /* first lines that arrive before SAVEBEGIN */
    /* The buffer is static, so the tail of a previous import stays in it and
     * every new line gets appended behind that leftover -- which made the second
     * SAVEIN of a boot (P2, ANGEL) never match SAVEBEGIN and time out, while the
     * first one (P1) worked.  Start from an empty line every time. */
    line[0] = 0;
    int64_t deadline = esp_timer_get_time() + (int64_t)wait_ms * 1000;

    if (idx < 0 || idx >= DG_ROM_SLOTS || !s_roms[idx].valid) {
        ESP_LOGW(TAG, "import: no ROM loaded, nothing to restore into");
        con_printf("IMPORTBAD\n");
        fflush(stdout);
        return 0;
    }

    ESP_LOGI(TAG, "import: send SAVEBEGIN/hash/SAVEEND for %s", rom_name(idx));
    con_printf("IMPORTREADY %s\n", rom_name(idx));
    fflush(stdout);

    while (esp_timer_get_time() < deadline) {
        int c = con_getc();
        if (c < 0) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
        if (c == '\r') continue;
        if (c == '\n') {
            if (line[0] == 0) continue;
            if (strncmp(line, "SAVEBEGIN", 9) == 0) {
                started = true;
                got = 0;
                ESP_LOGI(TAG, "import: begin (%s)", line);
            } else if (strncmp(line, "SAVEEND", 7) == 0) {
                if (!started || got < sizeof(save_hdr_t)) {
                    /* Nothing usable arrived before SAVEEND: normally the
                     * SAVEBEGIN line or the hex payload was eaten on the wire.
                     * The old silent break surfaced only as IMPORTTIMEOUT and
                     * sent everyone chasing "corrupt save" for an afternoon. */
                    ESP_LOGW(TAG, "import: SAVEEND with no data (started=%d got=%u)",
                             (int)started, (unsigned)got);
                    early_end = true;
                    break;
                }
                const save_hdr_t *hdr = (const save_hdr_t *)s_save_buf;
                const uint8_t *st = s_save_buf + sizeof(save_hdr_t);
                bool ok = hdr->magic == SAVE_MAGIC &&
                          hdr->rom_crc == s_rom_crc[idx] &&
                          hdr->state_size == dg_state_size() &&
                          got == sizeof(save_hdr_t) + hdr->state_size &&
                          hdr->state_crc == crc32_calc(st, hdr->state_size);
                if (!ok) {
                    ESP_LOGW(TAG, "import: blob rejected (%u bytes)", (unsigned)got);
                    con_printf("IMPORTBAD\n");
                    fflush(stdout);
                    return 0;
                }
                nvs_handle_t h;
                esp_err_t e = nvs_open("tama", NVS_READWRITE, &h);
                if (e != ESP_OK) {
                    /* Previously a silent `return 0`, which left the studio
                     * page waiting for its result timeout and told the user
                     * nothing at all. */
                    ESP_LOGE(TAG, "import: nvs_open failed: %s", esp_err_to_name(e));
                    con_printf("IMPORTFAIL\n");
                    fflush(stdout);
                    return 0;
                }
                char key[16];
                slot_key(idx, key, sizeof key);
                /* Overwriting a 1324 B blob in one go needs 42 free entries on
                 * top of the old copy, and a nearly full 24 KB NVS partition
                 * cannot always find them.  Only drop the old span when that
                 * is actually what failed: erasing first would throw away a
                 * good save on an unrelated error. */
                e = nvs_set_blob(h, key, s_save_buf, got);
                if (e == ESP_ERR_NVS_NOT_ENOUGH_SPACE || e == ESP_ERR_NVS_NO_FREE_PAGES) {
                    esp_err_t erased = nvs_erase_key(h, key);
                    if (erased != ESP_OK && erased != ESP_ERR_NVS_NOT_FOUND) {
                        ESP_LOGW(TAG, "import: nvs_erase_key(%s) = %s",
                                 key, esp_err_to_name(erased));
                    }
                    e = nvs_set_blob(h, key, s_save_buf, got);
                }
                if (e == ESP_OK) e = nvs_commit(h);
                nvs_close(h);
                if (e != ESP_OK) {
                    ESP_LOGW(TAG, "import: nvs write failed: %s", esp_err_to_name(e));
                    con_printf("IMPORTFAIL\n");
                    fflush(stdout);
                    return 0;
                }
                rom_load(idx);
                s_pic_valid = false;
                s_icon_state = 0xFF;
                s_icon_stale = true;
                if (!load_slot(idx)) {
                    /* The blob is in NVS and will be picked up on the next boot
                     * or ROM switch, but this RAM image is still the freshly
                     * initialised one.  Say so rather than reporting success. */
                    ESP_LOGE(TAG, "import: blob stored, but restoring it into RAM failed");
                }
                ESP_LOGI(TAG, "import: %s restored from console", rom_name(idx));
                con_printf("IMPORTOK %s\n", rom_name(idx));
                fflush(stdout);
                return 1;
            } else if (started) {                /* A log line from another task can land in the middle of the
                 * blob (the 60 s autosave is the usual offender).  Skip lines
                 * that are not pure even-length hex instead of truncating the
                 * blob, so one stray line does not poison the whole transfer;
                 * the CRC check at SAVEEND still guards the result. */
                size_t llen = strlen(line);
                bool hexline = (llen > 0) && (llen % 2) == 0;
                for (size_t k = 0; hexline && k < llen; k++) {
                    if (hex_nibble(line[k]) < 0) hexline = false;
                }
                if (hexline) {
                    for (size_t k = 0; k < llen; k += 2) {
                        int hi = hex_nibble(line[k]), lo = hex_nibble(line[k + 1]);
                        if (got < sizeof(s_save_buf)) {
                            s_save_buf[got++] = (uint8_t)((hi << 4) | lo);
                        }
                    }
                } else {
                    ESP_LOGW(TAG, "import: skipped non-hex line (%u chars)",
                             (unsigned)llen);
                }
            } else if (dbg_stray < 4) {
                /* Nothing has started yet and this is not the header: say what
                 * actually arrived.  "0 bytes in" alone cannot tell a lost first
                 * byte from a transport that never delivered anything. */
                dbg_stray++;
                ESP_LOGW(TAG, "import: stray line [%s]", line);
            }
            line[0] = 0;
            continue;
        }
        size_t l = strlen(line);
        if (l + 1 < sizeof line) { line[l] = (char)c; line[l + 1] = 0; }
    }
    /* Report how much actually arrived: "timeout" alone sends the next session
     * chasing the serial port for an hour when the real answer is one lost
     * SAVEBEGIN line or a truncated blob. */
    if (!early_end) {
        ESP_LOGW(TAG, "import: timed out (%ums, started=%d got=%u)",
                 wait_ms, (int)started, (unsigned)got);
    }
    con_printf("IMPORTTIMEOUT %u\n", (unsigned)got);
    fflush(stdout);
    return 0;
}

/* ---- console transport ---------------------------------------------------
 * On hardware the console is the USB-Serial-JTAG peripheral, which is what
 * fgetc(stdin) reaches.  Simulator builds rebind stdio to the UART0 driver in
 * digimon_app_start() instead: the wasm emulator has no USB-Serial-JTAG model,
 * and uart_input() lands on UART0 RX.  That macro is only ever defined for
 * verification builds -- on the real board UART0 TX is the backlight pin. */
static int con_getc(void)
{
    return fgetc(stdin);
}

/* ---- ROM images over the USB console ------------------------------------
 * These are the commands the PC tool (tools/digimon_studio.html) speaks:
 *
 *   ROMINFO                          ask what is in the partition
 *   ROMIN <slot> <len> [crc] [name]  -> ROMREADY, hex lines, ROMEND
 *                                    -> ROMOK <slot> <len> <crc> | ROMBAD <why>
 *   ROMOUT <slot>                    -> ROMBEGIN, hex lines, ROMEND
 *   ROMDEL <slot>                    -> ROMDELETED <slot>
 *   ROMBOOT <slot>                   -> run that slot now
 *
 * The data is streamed into flash in 512 B chunks and the slot header is only
 * published after the CRC matches, so unplugging the cable mid-transfer leaves
 * the previous image bootable instead of bricking the slot. */
#define ROM_CHUNK_BYTES 512
static uint8_t s_rom_chunk[ROM_CHUNK_BYTES];

static void rom_info_print(void)
{
    con_printf("ROMSLOTS %d\n", DG_ROM_SLOTS);
    for (int i = 0; i < DG_ROM_SLOTS; i++) {
        dg_rom_entry_t e;
        if (dg_rom_store_get(i, &e)) {
            con_printf("ROMSLOT %d %s %u %08x %s\n", i, e.name, (unsigned)e.len,
                   (unsigned)e.crc, i == s_rom_idx ? "ACTIVE" : "-");
        } else {
            con_printf("ROMSLOT %d - 0 00000000 %s\n", i, i == s_rom_idx ? "ACTIVE" : "-");
        }
    }
    con_printf("ROMCUR %d %s\n", s_rom_idx, rom_name(s_rom_idx));
    fflush(stdout);
}

static void rom_export(int idx)
{
    dg_rom_entry_t e;
    if (!dg_rom_store_get(idx, &e)) {
        con_printf("ROMEMPTY %d\n", idx);
        fflush(stdout);
        return;
    }
    con_printf("ROMBEGIN %d %u %08x %s\n", idx, (unsigned)e.len, (unsigned)e.crc, e.name);
    uint8_t row[32];
    for (uint32_t off = 0; off < e.len; off += sizeof row) {
        uint32_t n = e.len - off;
        if (n > sizeof row) n = sizeof row;
        if (dg_rom_store_read(idx, off, row, n) != ESP_OK) break;
        static const char hx[] = "0123456789abcdef";
        for (uint32_t k = 0; k < n; k++) {
            s_hexbuf[k * 2] = hx[(row[k] >> 4) & 0xF];
            s_hexbuf[k * 2 + 1] = hx[row[k] & 0xF];
        }
        s_hexbuf[n * 2] = 0;
        con_printf("%s\n", s_hexbuf);
    }
    con_printf("ROMEND\n");
    fflush(stdout);
}

static void rom_activate(int idx)
{
    bool ok = (idx >= 0 && idx < DG_ROM_SLOTS && s_roms[idx].valid);
    if (ok) {
        /* park the pet of the slot we are leaving, unless we are overwriting it */
        if (s_have_rom && idx != s_rom_idx) save_slot(s_rom_idx);
        s_rom_idx = idx;
        s_have_rom = rom_load(idx);
        if (s_have_rom) {
            save_rom_index(idx);
            bool restored = load_slot(idx);   /* rejected when the image changed */
            /* Same rule as switch_rom: the time-set assist belongs to an empty
             * save only, never to a pet that was just restored. */
            s_bootassist = restored ? 0xFF : 0;
            s_bootassist_down = false;
            s_bootassist_armed = false;
            s_rom_ready_us = esp_timer_get_time();
        } else {
            s_rom_idx = -1;
        }
    } else {
        s_have_rom = false;
        s_rom_idx = -1;
    }
    s_pic_valid = false;
    s_icon_state = 0xFF;
    s_icon_stale = true;
    ui_rom_state();
}

static void rom_import_cmd(char *args)
{
    int idx = -1;
    unsigned long len = 0;
    unsigned long crc = 0;
    char name[DG_ROM_NAME_LEN];
    memset(name, 0, sizeof name);

    int nf = sscanf(args, "%d %lu %lx %11s", &idx, &len, &crc, name);
    if (nf < 2 || idx < 0 || idx >= DG_ROM_SLOTS || len == 0 || len > DG_ROM_MAX_LEN) {
        con_printf("ROMBAD args\n");
        fflush(stdout);
        return;
    }
    esp_err_t e = dg_rom_store_begin_write(idx, (uint32_t)len);
    if (e != ESP_OK) {
        con_printf("ROMBAD begin %s\n", esp_err_to_name(e));
        fflush(stdout);
        return;
    }
    con_printf("ROMREADY %d %lu\n", idx, len);
    fflush(stdout);

    static char line[96];
    size_t ln = 0;
    uint32_t got = 0;
    size_t clen = 0;
    int64_t deadline = esp_timer_get_time() + 60000 * 1000;

    for (;;) {
        if (esp_timer_get_time() >= deadline) {
            dg_rom_store_abort_write();
            con_printf("ROMBAD timeout %u\n", (unsigned)got);
            fflush(stdout);
            return;
        }
        int c = con_getc();
        if (c < 0) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
        if (c == '\r') continue;
        if (c != '\n') {
            if (ln + 1 < sizeof line) line[ln++] = (char)c;
            continue;
        }
        line[ln] = 0;
        ln = 0;
        if (line[0] == 0) continue;
        if (strncmp(line, "ROMEND", 6) == 0) break;

        size_t ll = strlen(line);
        bool hexline = (ll > 0) && (ll % 2) == 0;
        for (size_t k = 0; hexline && k < ll; k++) {
            if (hex_nibble(line[k]) < 0) hexline = false;
        }
        if (!hexline) continue;             /* a log line slipped in: ignore it */

        if (got + ll / 2 > len) {
            dg_rom_store_abort_write();
            con_printf("ROMBAD long %u\n", (unsigned)(got + ll / 2));
            fflush(stdout);
            return;
        }
        for (size_t k = 0; k < ll; k += 2) {
            s_rom_chunk[clen++] = (uint8_t)((hex_nibble(line[k]) << 4) | hex_nibble(line[k + 1]));
            got++;
            if (clen == sizeof s_rom_chunk) {
                if (dg_rom_store_write_chunk(s_rom_chunk, (uint32_t)clen) != ESP_OK) {
                    dg_rom_store_abort_write();
                    con_printf("ROMBAD write %u\n", (unsigned)got);
                    fflush(stdout);
                    return;
                }
                clen = 0;
            }
        }
    }
    if (clen && dg_rom_store_write_chunk(s_rom_chunk, (uint32_t)clen) != ESP_OK) {
        dg_rom_store_abort_write();
        con_printf("ROMBAD write %u\n", (unsigned)got);
        fflush(stdout);
        return;
    }
    if (got != len) {
        dg_rom_store_abort_write();
        con_printf("ROMBAD size %u/%lu\n", (unsigned)got, len);
        fflush(stdout);
        return;
    }

    uint32_t real = 0;
    e = dg_rom_store_commit_write(name, (uint32_t)crc, &real);
    if (e != ESP_OK) {
        con_printf("ROMBAD %s\n", esp_err_to_name(e));
        fflush(stdout);
        return;
    }
    rom_table_load();
    rom_crc_init();
    rom_activate(idx);
    ESP_LOGI(TAG, "ROMIN slot %d: %s, %lu B, crc %08x", idx, rom_name(idx), len, (unsigned)real);
    con_printf("ROMOK %d %lu %08x\n", idx, len, (unsigned)real);
    fflush(stdout);
}

static void rom_delete_cmd(int idx)
{
    if (idx < 0 || idx >= DG_ROM_SLOTS) {
        con_printf("ROMBAD args\n");
        fflush(stdout);
        return;
    }
    esp_err_t e = dg_rom_store_erase(idx);
    if (e != ESP_OK) {
        con_printf("ROMBAD %s\n", esp_err_to_name(e));
        fflush(stdout);
        return;
    }
    rom_table_load();
    rom_crc_init();
    if (idx == s_rom_idx) rom_activate(dg_rom_store_first());
    ESP_LOGI(TAG, "slot %d erased", idx);
    con_printf("ROMDELETED %d\n", idx);
    fflush(stdout);
}

static void rom_boot_cmd(int idx)
{
    if (idx < 0 || idx >= DG_ROM_SLOTS || !s_roms[idx].valid) {
        con_printf("ROMBOOT NONE\n");
        fflush(stdout);
        return;
    }
    if (idx != s_rom_idx) switch_rom(idx);
    con_printf("ROMBOOT %d %s\n", idx, rom_name(idx));
    fflush(stdout);
}

/* ---- settings panel, driven from the console -----------------------------
 * The three physical keys are the only way in for a user, but a bench session
 * needs to reach every row without fingers: MENU toggles the panel, SEL picks a
 * row, ACT is the same call the B key makes.  Declared here because the console
 * poller sits above the panel code. */
static void menu_set_open(bool open);
static void menu_refresh(void);
static void menu_key(uint8_t mask, bool repeat);
/* battery percentage as the HUD shows it; defined with the battery HUD below */
static int batt_soc(void);

/* ---- cold-boot time-set assist (P1 / P2) --------------------------------
 * A P1 or P2 started from an empty save never finishes the hand-held unit's
 * power-on time-set.  It parks on the time-set screen with the egg drawn and
 * stays there forever -- M(0x009) is 0, jumping the clock 5 or 120 minutes does
 * nothing, and the egg never hatches.  A save restored from before the wipe has
 * M(0x009)=1 and behaves normally, which is why this looked like a save bug.
 *
 * The probe shows the fix: run A A B A B (the real unit's hour/minute confirm
 * sequence) and the same ROM lands in M(0x009)=1 with a hatching egg.  On the
 * device the same five keys reach the "SET" screen and stop there, so the
 * sequence continues with C (finish setting) and B (clock -> pet).  Measured on
 * hardware: after that the clock runs and the egg hatches on schedule.
 * So the firmware plays the whole thing once, 2.5 s after a ROM is mapped, and
 * only while M(0x009) is still 0 -- a unit that already has a pet is untouched.
 *
 * It is deliberately limited to the 12 KiB images: ANGEL (16 KiB) has its own
 * boot flow and does not need it. */
static void boot_assist_tick(void)
{
    static const uint8_t seq[] = { 4, 4, 2, 4, 2, 1, 2 };   /* A A B A B C B */
    const int n = (int)sizeof seq;

    /* Disarmed by default: an empty P1 stays on the time-set screen and the
     * player sets the clock.  Only ASSIST turns this on (bench aid). */
    if (!s_bootassist_armed) return;
    if (!s_have_rom || s_bootassist == 0xFF) return;
    if (s_rom_len > 12288) { s_bootassist = 0xFF; return; }

    const int64_t now = esp_timer_get_time();
    if (s_bootassist == 0) {
        if (now - s_rom_ready_us < 2500000) return;
        if (dg_ram(0x009) != 0) { s_bootassist = 0xFF; return; }   /* already alive */
        ESP_LOGI(TAG, "cold boot: playing the time-set sequence (M004=%X)", dg_ram(0x004));
        s_bootassist = 1;
        s_bootassist_us = now;
        return;
    }
    if (s_bootassist_down) {
        /* 180 ms hold.  esp_timer_get_time() counts microseconds, so this has to be
         * 180000: with a bare 180 the whole sequence finished in 2 ms and the ROM
         * (>=50 ms per press) never saw a single key.  120 ms was still marginal
         * for the C step on hardware. */
        if (now - s_bootassist_us < 180000) return;
        dg_set_button(seq[s_bootassist - 1], 0);
        s_bootassist_down = false;
        s_bootassist_us = now;
        s_bootassist++;
        return;
    }
    if (now - s_bootassist_us < 400000) return;
    if (s_bootassist - 1 >= n) {
        s_bootassist = 0xFF;
        ESP_LOGI(TAG, "time-set sequence done, M009=%X M004=%X",
                 dg_ram(0x009), dg_ram(0x004));
        return;
    }
    dg_set_button(seq[s_bootassist - 1], 1);
    s_bootassist_down = true;
    s_bootassist_us = now;
}

/* ---- A+C injection -------------------------------------------------------
 * The Passport has three keys; several ROM screens want A and C held together,
 * which no finger combination can produce.  So the firmware presses both and
 * lets go on its own: the frame loop releases the chord the moment the ROM's
 * screen byte changes, or at the deadline if the ROM ignores it.  Reachable
 * from the settings panel (SEND A+C) and from the console (AC <ms>). */
/* ---- toast: a two-line hint that fades out on its own --------------------
 * A+C means two different things to these ROMs depending on the screen: on the
 * egg / tombstone it starts a new game, on any live pet it toggles the buzzer
 * mute, and on the clock face it commits the time.  The same chord can quietly
 * mute a pet for good, so every injection announces itself. */
static lv_obj_t *s_toast;
static int64_t s_toast_until_us;
static int64_t s_ab_until_us;      /* console AB: release both keys at this time */

static void toast_build(lv_obj_t *parent)
{
    s_toast = lv_label_create(parent);
    lv_label_set_text(s_toast, "A+C SENT\nMUTE / SET TIME");
    lv_obj_set_style_text_color(s_toast, lv_color_hex(0xFBF9F0), 0);
    lv_obj_set_style_text_align(s_toast, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_color(s_toast, lv_color_hex(0x1B2417), 0);
    lv_obj_set_style_bg_opa(s_toast, LV_OPA_90, 0);
    lv_obj_set_style_pad_all(s_toast, 5, 0);
    lv_obj_set_style_radius(s_toast, 6, 0);
    lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -6);
    lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
}

static void toast_show(void)
{
    if (!s_toast) { ESP_LOGW(TAG, "toast: no label"); return; }
    if (!bsp_lvgl_lock(200)) { ESP_LOGW(TAG, "toast: no lvgl lock"); return; }
    lv_obj_remove_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_toast);
    bsp_lvgl_unlock();
    s_toast_until_us = esp_timer_get_time() + 3000000;   /* 3 s */
    ESP_LOGI(TAG, "toast: shown for 3 s");
}

static void toast_tick(void)
{
    if (!s_toast || s_toast_until_us == 0) return;
    if (esp_timer_get_time() < s_toast_until_us) return;
    s_toast_until_us = 0;
    if (!bsp_lvgl_lock(50)) return;
    lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
    bsp_lvgl_unlock();
}

static void ac_inject(uint32_t ms)
{
    if (!s_have_rom) return;
    dg_set_button(4, 0);                    /* drop a plain A before the chord */
    dg_set_button(5, 1);
    s_ac_active = true;
    s_ac_start_us = esp_timer_get_time();
    s_ac_vram_base = vram_hash();
    s_ac_until_us = s_ac_start_us + (int64_t)ms * 1000;
    toast_show();
    ESP_LOGI(TAG, "A+C injected (%lu ms)", (unsigned long)ms);
}

/* ---- console commands ---------------------------------------------------
 * SAVEOUT / SAVEIN / PET typed into the USB console do the same thing as the
 * SAVE OUT / SAVE IN menu rows.  Handy for scripted backups, and it is how the
 * save round trip gets tested without touching the buttons. */
static int console_poll(void)
{
    static char line[64];
    static size_t n;
    int got = 0;
    for (int i = 0; i < 32; i++) {
        int c = con_getc();
        if (c < 0) break;
        got++;
        if (c == '\r') continue;
        if (c == '\n') {
            if (strncmp(line, "ROMINFO", 7) == 0) {
                rom_info_print();
            } else if (strncmp(line, "ROMIN ", 6) == 0) {
                rom_import_cmd(line + 6);
            } else if (strncmp(line, "ROMOUT ", 7) == 0) {
                rom_export(atoi(line + 7));
            } else if (strncmp(line, "ROMDEL ", 7) == 0) {
                rom_delete_cmd(atoi(line + 7));
            } else if (strncmp(line, "ROMBOOT ", 8) == 0) {
                rom_boot_cmd(atoi(line + 8));
            } else if (strncmp(line, "SAVE", 4) == 0 && (line[4] == 0 || line[4] == ' ')) {
                /* SAVE: commit the current machine state to NVS right now.
                 * Used after AUTOHR so the hand-test moment survives a reset. */
                const bool queued = save_snapshot(s_rom_idx);
                con_printf("SAVE %s slot=%d\n", queued ? "queued" : "busy", s_rom_idx);
                fflush(stdout);
            } else if (strncmp(line, "SAVEOUT", 7) == 0) {
                save_slot(s_rom_idx);
                save_export(s_rom_idx);
            } else if (strncmp(line, "SAVEIN", 6) == 0) {
                save_import(s_rom_idx, 30000);
            } else if (strncmp(line, "SKIP ", 5) == 0) {
                /* same jump as the SKIP TIME menu row; handy for scripted checks
                 * now that a skip really executes the game time */
                rom_skip_minutes(atoi(line + 5), NULL);
            } else if (strncmp(line, "MIC", 3) == 0) {
                /* MIC <ms>: pull mono PCM from the codec ADC and print peak and
                 * mean amplitude.  The board has no accelerometer, so a knock on
                 * the shell can only be sensed acoustically; this tells us
                 * whether the on-board microphone hears one at all. */
                int ms = atoi(line + 3);
                if (ms <= 0) ms = 200;
                size_t want = (size_t)ms * (AUDIO_HZ / 1000) * 2u;
                if (want > sizeof(s_mic_buf)) want = sizeof(s_mic_buf);
                if (bsp_audio_read(s_mic_buf, want) == ESP_OK) {
                    int peak = 0;
                    long long acc = 0;
                    size_t n = want / 2u;
                    for (size_t i = 0; i < n; i++) {
                        int v = s_mic_buf[i];
                        if (v < 0) v = -v;
                        if (v > peak) peak = v;
                        acc += v;
                    }
                    con_printf("MIC %ums n=%u peak=%d mean=%d\n", ms,
                               (unsigned)n, peak,
                               n ? (int)(acc / (long long)n) : 0);
                    /* Per-20 ms peaks above the noise floor, so a single knock
                     * shows up as one line instead of being averaged away. */
                    const size_t seg = AUDIO_HZ / 50u;
                    for (size_t i = 0; i + seg <= n; i += seg) {
                        int sp = 0;
                        for (size_t j = i; j < i + seg; j++) {
                            int v = s_mic_buf[j];
                            if (v < 0) v = -v;
                            if (v > sp) sp = v;
                        }
                        if (sp > 300) {
                            con_printf("  t=%ums peak=%d\n",
                                       (unsigned)(i * 1000u / AUDIO_HZ), sp);
                        }
                    }
                } else {
                    con_printf("MICFAIL\n");
                }
                fflush(stdout);
            } else if (strncmp(line, "AUTOHR", 6) == 0) {
                /* AUTOHR: put the machine back to the instant the ? box lit,
                 * so a human can tap the shell and watch the predator leave. */
                const int r = dg_tap_restore();
                con_printf("AUTOHR %s hits=%d ?box=%d\n",
                           r == 0 ? "restored" : "no-snap", dg_tap_hits(),
                           (dg_vram() && dg_vram_len() > 137) ? (dg_vram()[137] & 1) : -1);
                fflush(stdout);
            } else if (strncmp(line, "AUTOH", 5) == 0) {
                /* AUTOH [0|1|2]: arm the core-side auto hook.  While armed,
                 * the first step that sees the ? box lit (VRAM[137] bit0)
                 * fires once and disarms:
                 *   1 = inject one A burst (bench proof of the drive-away path)
                 *   2 = freeze a machine snapshot only, no injection (AUTOHR
                 *       brings it back for a hand test of the shell sensor)
                 * The check runs inside dg_step(), so it also catches the
                 * predator during a blocking SKIP, which the frame-loop
                 * consumer cannot do.  Bench tool only: the product keeps the
                 * sensor path. */
                const char *p = line + 5;
                while (*p == ' ') p++;
                if (*p) dg_tap_auto(atoi(p));
                con_printf("AUTOH mode=%d hits=%d snap=%d ?box=%d\n", dg_tap_auto_on(),
                           dg_tap_hits(), dg_tap_snap_ready(),
                           (dg_vram() && dg_vram_len() > 137) ? (dg_vram()[137] & 1) : -1);
                fflush(stdout);
            } else if (strncmp(line, "TAPM ", 5) == 0) {
                /* TAPM <mask>: which K0 line a knock drives (4 = A, default).
                 * The sensor's line is not proven on hardware yet -- see
                 * PROBE-tap-input 4.3: try A, B and C inside a live predator
                 * event and keep whichever one makes the ? box go out. */
                int m = atoi(line + 5);
                if (m > 0 && m < 16) dg_tap_set_mask((uint8_t)m);
                con_printf("TAPM %d\n", (m > 0 && m < 16) ? m : 4);
                fflush(stdout);
            } else if (strncmp(line, "TAPG ", 5) == 0) {
                /* TAPG <0|1>: 1 = a knock only presses A while the ? box is
                 * lit (VRAM[137] bit0).  Off by default: on the real toy the
                 * sound sensor is wired in parallel with A, so a knock lands
                 * anywhere.  On keeps stray desk bumps from driving the menu. */
                int v = atoi(line + 5);
                s_knock_gate = v ? 1 : 0;
                con_printf("TAPG %d ?box=%d\n", s_knock_gate,
                           (dg_vram() && dg_vram_len() > 137) ? (dg_vram()[137] & 1) : -1);
                fflush(stdout);
            } else if (strncmp(line, "TAP", 3) == 0) {
                /* TAP [count]: queue count knock pulses and return.  This used
                 * to vTaskDelay() between the low and high halves, which froze
                 * dg_step(): the ROM was not executing while the line was low,
                 * so the command looked like it worked and did nothing.  The
                 * edges are now timed inside dg_step() against OSC1. */
                int count = 0;
                if (sscanf(line + 3, "%d", &count) < 1) count = 1;
                if (count <= 0) count = 1;
                if (count > 16) count = 16;
                dg_tap_burst(count);
                con_printf("TAP %d queued\n", count);
                fflush(stdout);
            } else if (strncmp(line, "KNOCK", 5) == 0) {
                /* KNOCK: detector state -- events waiting, injected/rejected,
                 * blocks muted by our own speaker, the last 20 ms block's peak
                 * and the tracked noise floor.  `KNOCK 1` queues one synthetic
                 * event so the consume path can be exercised without a real
                 * knuckle (TAP injects K0 directly and never reaches it). */
                if (line[5] == ' ' && line[6] == '1') {
                    if (s_knock_evt < 4) s_knock_evt++;
                    con_printf("KNOCK evt=%u queued\n", (unsigned)s_knock_evt);
                    fflush(stdout);
                } else {
                    con_printf("KNOCK evt=%u fire=%d drop=%d self=%d gate=%d peak=%d floor=%d "
                               "blocks=%u min=%d tap_active=%d clear=%d\n",
                               (unsigned)s_knock_evt, s_knock_fire, s_knock_drop,
                               s_knock_self, s_knock_gate, s_knock_peak, s_knock_floor,
                               (unsigned)s_knock_blocks,
                               s_knock_min, dg_tap_active(), s_knock_clear);
                    fflush(stdout);
                }
            } else if (strncmp(line, "KJT", 3) == 0) {
                /* KJT        report the K0-bit3 jitter state
                 * KJT <0..2> force a model (0 off, 1 quiet room, 2 knock) */
                int m = -1;
                if (sscanf(line + 3, "%d", &m) == 1 && m >= 0 && m <= 2) {
                    s_knock_jit_until_us = 0;
                    s_knock_jit_state = m;
                    dg_knock_jitter(m);
                }
                con_printf("KJT mode=%d core=%d left=%dms ram80=%X\n",
                           s_knock_jit_state, dg_knock_jitter_on(),
                           s_knock_jit_until_us
                               ? (int)((s_knock_jit_until_us - esp_timer_get_time()) / 1000)
                               : -1,
                           dg_ram(0x80));
                fflush(stdout);
            } else if (strncmp(line, "EVLOG", 5) == 0) {
                /* EVLOG: last 24 predator-chain entries, oldest first. */
                int n = s_evlog_cnt;
                int start = (s_evlog_pos - n + EVLOG_N) % EVLOG_N;
                for (int i = 0; i < n; i++) {
                    int k = (start + i) % EVLOG_N;
                    con_printf("EV %8lldms %s\n",
                               (long long)(s_evlog_us[k] / 1000), s_evlog[k]);
                }
                con_printf("EVLOG %d\n", n);
                fflush(stdout);
            } else if (strncmp(line, "PRED", 4) == 0) {
                /* PRED        report the firmware predator clock
                 * PRED <sec>  retune the period (0 = clock off).  Bench hook:
                 * waiting three minutes per trial is not workable. */
                int sec = -1;
                if (line[4] == ' ' && sscanf(line + 4, "%d", &sec) == 1 &&
                    sec >= 0 && sec <= 86400) {
                    s_pred_period_us = (int64_t)sec * 1000000LL;
                    s_pred_on = 0;
                    s_pred_next_us = sec ? esp_timer_get_time() + s_pred_period_us : 0;
                }
                con_printf("PRED period=%ds on=%d ev=%d left=%ds off=%d\n",
                           (int)(s_pred_period_us / 1000000LL), s_pred_on, s_pred_events,
                           s_pred_next_us
                               ? (int)((s_pred_next_us - esp_timer_get_time()) / 1000000LL)
                               : -999,
                           (int)s_screen_off);
                fflush(stdout);
            } else if (strncmp(line, "KTH ", 4) == 0) {
                /* KTH <peak>: trigger threshold for bench calibration. */
                int v = atoi(line + 4);
                if (v >= 100 && v <= 4000) s_knock_min = v;
                con_printf("KTH %d\n", s_knock_min);
                fflush(stdout);
            } else if (strncmp(line, "PEEK ", 5) == 0) {
                /* Sample one RAM cell repeatedly: PEEK <addr> <count> <gap_ms>.
                 * An E0C6200 RAM cell is 4 bits wide, so every value printed here
                 * is 0..15; multi-byte counters are a run of adjacent cells. */
                unsigned a = 0;
                int n = 1, gap = 0;
                if (sscanf(line + 5, "%x %d %d", &a, &n, &gap) < 1) {
                    con_printf("PEEKBAD\n");
                    fflush(stdout);
                } else {
                    if (n < 1) n = 1;
                    if (n > 240) n = 240;
                    if (gap < 0) gap = 0;
                    unsigned base = a & 0x3FFu;
                    for (int i = 0; i < n; i++) {
                        con_printf("PEEK %03X %d %X\n", base, i, dg_ram((int)base));
                        fflush(stdout);
                        if (gap > 0 && i + 1 < n) vTaskDelay(pdMS_TO_TICKS(gap));
                    }
                }
            } else if (strncmp(line, "BENCH", 5) == 0) {
                /* BENCH <n>: raw dg_step throughput with no rendering around it.
                 * Lets us tell "the core is slow" apart from "the skip loop is
                 * slow", which is a thirty-fold difference on the 16K ROMs. */
                int n = atoi(line + 5);
                if (n < 1) n = 100000;
                if (n > 4000000) n = 4000000;
                if (!s_have_rom) {
                    con_printf("BENCH no rom\n");
                } else {
                    uint32_t t0 = dg_osc1_ticks();
                    int64_t us0 = esp_timer_get_time();
                    for (int i = 0; i < n; i++) dg_step();
                    int64_t us1 = esp_timer_get_time();
                    double sps = (double)n * 1000000.0 / (double)(us1 - us0);
                    con_printf("BENCH %d steps in %lld us (%.0f steps/s) ticks %u\n",
                               n, (long long)(us1 - us0), sps,
                               (unsigned)(dg_osc1_ticks() - t0));
                }
                fflush(stdout);
            } else if (strncmp(line, "DRIVE ", 6) == 0) {
                /* DRIVE <event>: inject event, tap A, knock, report the icon band. */
                int n = atoi(line + 6);
                s_drive_event = n & 0x0F;
                s_drive_step = 0;
                s_drive_next_us = esp_timer_get_time();
                con_printf("DRIVE armed %d\n", s_drive_event);
                fflush(stdout);
            } else if (strncmp(line, "WATCH ", 6) == 0) {
                /* WATCH <addr> <count> <gap_ms>: sample one RAM cell from the
                 * frame loop instead of blocking here (see the frame-loop hook). */
                unsigned a = 0;
                int n = 0, gap = 1000;
                if (sscanf(line + 6, "%x %d %d", &a, &n, &gap) < 2 || n < 1) {
                    con_printf("WATCHBAD\n");
                } else {
                    if (n > 600) n = 600;
                    if (gap < 10) gap = 10;
                    s_watch_addr = (int)(a & 0x3FFu);
                    s_watch_left = n;
                    s_watch_gap_ms = gap;
                    s_watch_n = 0;
                    s_watch_next_us = esp_timer_get_time();
                    con_printf("WATCH %03X n=%d gap=%dms\n", (unsigned)s_watch_addr, n, gap);
                }
                fflush(stdout);
            } else if (strncmp(line, "POKE ", 5) == 0) {
                /* POKE <addr> <value>: write one 4-bit RAM cell. The ROM clears
                 * most of these every frame, so poke and read back in the same
                 * breath (GATE / PEEK) to see what actually landed. */
                unsigned a = 0, v = 0;
                if (sscanf(line + 5, "%x %x", &a, &v) != 2) {
                    con_printf("POKEBAD\n");
                } else {
                    dg_ram_write((int)(a & 0x3FFu), (uint8_t)(v & 0x0Fu));
                    con_printf("POKE %03X = %X\n", a & 0x3FFu, v & 0x0Fu);
                }
                fflush(stdout);
            } else if (strncmp(line, "GATE", 4) == 0) {
                /* what the icon band is reading right now, on one line */
                uint8_t bits = 0;
                if (s_have_rom) icons_sample(&bits);
                con_printf("GATE icons=%02X painted=%02X "
                           "M003=%X M211=%X M004=%X M009=%X ac=%d a_armed=%d "
                           "off=%d pred=%d pev=%d pleft=%d\n",
                           bits, (unsigned)s_icon_bits, dg_ram(0x003), dg_ram(0x211),
                           dg_ram(0x004), dg_ram(0x009),
                           (int)s_ac_active, (int)s_a_armed,
                           (int)s_screen_off, s_pred_on, s_pred_events,
                           s_pred_next_us
                               ? (int)((s_pred_next_us - esp_timer_get_time()) / 1000000LL)
                               : -999);
                fflush(stdout);
            } else if (strncmp(line, "QFORCE", 6) == 0) {
                /* Keep the MORINO '?' box lit for hands-on tap testing.
                 * QFORCE        -> report
                 * QFORCE 1 / 0  -> on / off */
                int on = -1;
                if (line[6] == ' ') sscanf(line + 6, "%d", &on);
                if (on == 0 || on == 1) s_qforce = on;
                const bool lit = (dg_vram_len() > 137) && (dg_vram()[137] & 1);
                con_printf("QFORCE %d ?box=%d\n", s_qforce, (int)lit);
                fflush(stdout);
            } else if (strncmp(line, "KEY ", 4) == 0) {
                /* KEY <mask> <ms>: inject an emulated key press over the console,
                 * so the gate can be exercised without touching the unit.
                 * mask 4 = A, 2 = B, 1 = C, 5 = A+C.  Bit 3 (mask 8) is the
                 * fourth K0 line, which no button occupies: on the shell models
                 * that is where the tap/vibration switch sits, so allow 1..15
                 * and let a script pulse it the same way. */
                int mask = 0, ms = 200;
                if (sscanf(line + 4, "%d %d", &mask, &ms) >= 1 && mask > 0 && mask < 16) {
                    if (s_inj_mask) dg_set_button((uint8_t)s_inj_mask, 0);
                    dg_set_button((uint8_t)mask, 1);
                    s_inj_mask = mask;
                    s_inj_until_us = esp_timer_get_time() + (int64_t)ms * 1000;
                    con_printf("KEY %d %dms\n", mask, ms);
                } else {
                    con_printf("KEYBAD\n");
                }
                fflush(stdout);
            } else if (strncmp(line, "AC ", 3) == 0 || strcmp(line, "AC") == 0) {
                /* AC <ms>: press A+C for ms milliseconds (default 1500).
                 * The space matters: a bare strncmp("AC",2) swallowed "ACT". */
                int ms = atoi(line + 2);
                if (ms <= 0) ms = 1500;
                if (ms > 10000) ms = 10000;
                ac_inject((uint32_t)ms);
                con_printf("AC %dms ac=%d\n", ms, (int)s_ac_active);
                fflush(stdout);
            } else if (strncmp(line, "AB ", 3) == 0) {
                /* AB <ms>: press A+B for ms.  ANGEL is the one model in the set
                 * whose tombstone chord is not A+C, so this exists to test it. */
                int ms = atoi(line + 3);
                if (ms <= 0) ms = 1500;
                if (ms > 10000) ms = 10000;
                dg_set_button(4, 0);
                dg_set_button(6, 1);            /* mask 6 = A(4) | B(2) */
                s_ab_until_us = esp_timer_get_time() + (int64_t)ms * 1000;
                con_printf("AB %dms\n", ms);
                fflush(stdout);
            } else if (strncmp(line, "BTN ", 4) == 0) {
                /* BTN <A|B|C> <1|0>: inject a press/release into the firmware's
                 * own key path.  KEY only reaches the ROM, so the long-press
                 * logic, the menu and the A+C chord can only be exercised here. */
                char which = 0;
                int down = 0;
                if (sscanf(line + 4, "%c %d", &which, &down) >= 1) {
                    bsp_btn_t btn = (which == 'A' || which == 'a') ? BSP_BTN_UP
                                  : (which == 'B' || which == 'b') ? BSP_BTN_DOWN
                                  : BSP_BTN_OK;
                    on_button(btn, down ? BSP_BTN_PRESS : BSP_BTN_RELEASE, NULL);
                    con_printf("BTN %c %d\n", which, down);
                } else {
                    con_printf("BTNBAD (BTN A|B|C 1|0)\n");
                }
                fflush(stdout);
            } else if (strncmp(line, "SOUND", 5) == 0) {
                /* SOUND: cumulative audio probe.  Prints the counters and then
                 * clears them, so "SOUND, wait, SOUND" brackets a window. */
                con_printf("SOUND frames=%lu on=%lu peak=%lu last=%lu amp100=%lu | r4=%02X zon=%lu zoff=%lu\n",
                           (unsigned long)s_snd_frames, (unsigned long)s_snd_on_frames,
                           (unsigned long)s_snd_peak_f, (unsigned long)s_snd_last_f,
                           (unsigned long)s_snd_max_amp,
                           dg_sound_last_r4(), (unsigned long)dg_sound_on_count(),
                           (unsigned long)dg_sound_off_count());
                s_snd_frames = s_snd_on_frames = s_snd_peak_f = s_snd_last_f = s_snd_max_amp = 0;
                dg_sound_counters_reset();
                fflush(stdout);
            } else if (strncmp(line, "TICK", 4) == 0) {
                /* Pacing probe: raw OSC1 ticks vs the wall clock, so the host can
                 * compute the rate exactly.  "age" only moves in whole seconds,
                 * which is +/-0.7 % noise on a two-minute window. */
                con_printf("TICK %lu %lld\n", (unsigned long)dg_osc1_ticks(),
                           (long long)esp_timer_get_time());
                fflush(stdout);
            } else if (strncmp(line, "LAT", 3) == 0 && (line[3] == 0 || line[3] == ' ')) {
                /* firmware-side key latency: BSP callback -> K0 level */
                con_printf("LAT n=%lu avg=%lu max=%lu us\n",
                           (unsigned long)s_lat_n,
                           (unsigned long)(s_lat_n ? s_lat_sum_us / s_lat_n : 0),
                           (unsigned long)s_lat_max_us);
                fflush(stdout);
                s_lat_n = s_lat_sum_us = s_lat_max_us = 0;
            } else if (strncmp(line, "PERF", 4) == 0) {
                uint32_t n = s_pf_frames ? s_pf_frames : 1;
                con_printf("PERF frames=%lu total=%lu busy=%lu max=%lu over=%lu "
                           "sim=%lu con=%lu miss=%lu paint=%lu gap=%lu saves=%lu saveavg=%lu\n",
                           (unsigned long)s_pf_frames,
                           (unsigned long)(s_pf_total_us / n),
                           (unsigned long)(s_pf_busy_us / n),
                           (unsigned long)s_pf_max_us,
                           (unsigned long)s_pf_over,
                           (unsigned long)(s_pf_sim_us / n),
                           (unsigned long)(s_pf_con_us / n),
                           (unsigned long)s_pf_miss,
                           (unsigned long)s_pf_paint,
                           (unsigned long)s_pf_gap_max,
                           (unsigned long)s_pf_saves,
                           (unsigned long)(s_pf_saves ? s_pf_save_us / s_pf_saves : 0));
                s_pf_frames = s_pf_total_us = s_pf_busy_us = s_pf_max_us = 0;
                s_pf_sim_us = s_pf_con_us = s_pf_over = s_pf_miss = 0;
                s_pf_paint = s_pf_gap_max = 0;
                s_pf_saves = s_pf_save_us = 0;
                fflush(stdout);
            } else if (strncmp(line, "MEM", 3) == 0) {
                /* The two budgets that decide whether a panel can be built at
                 * all: LVGL's own pool and the heap underneath it.  Read-only
                 * and deliberately unlocked -- the worst case is a torn
                 * snapshot, and taking the LVGL lock from the console task here
                 * would deadlock against menu_set_open(). */
                lv_mem_monitor_t m;
                lv_mem_monitor(&m);
                if (m.total_size == 0) {
                    /* clib malloc: no LVGL pool, widgets live on the heap.
                     * NOTE: no early return here -- console_poll() clears `line`
                     * after the dispatch chain and a return would leave the text
                     * in place, gluing the next command onto it ("MEMROMINFO"
                     * still matches the MEM prefix). */
                    con_printf("MEM lvgl=n/a (clib malloc) | heap free=%uKB largest=%uKB min=%uKB\n",
                               (unsigned)(esp_get_free_heap_size() / 1024u),
                               (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) / 1024u),
                               (unsigned)(esp_get_minimum_free_heap_size() / 1024u));
                } else {
                    con_printf("MEM lvgl used=%uKB/%uKB pct=%u biggest=%uKB max=%uKB frag=%u%% "
                               "| heap free=%uKB largest=%uKB min=%uKB\n",
                               (unsigned)((m.total_size - m.free_size) / 1024u),
                               (unsigned)(m.total_size / 1024u),
                               (unsigned)m.used_pct,
                               (unsigned)(m.free_biggest_size / 1024u),
                               (unsigned)(m.max_used / 1024u),
                               (unsigned)m.frag_pct,
                               (unsigned)(esp_get_free_heap_size() / 1024u),
                               (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) / 1024u),
                               (unsigned)(esp_get_minimum_free_heap_size() / 1024u));
                }
                fflush(stdout);
            } else if (strncmp(line, "ASSIST", 6) == 0) {
                /* Bench aid only: the automatic cold-boot assist is disarmed
                 * (2026-12-06).  ASSIST explicitly arms the sequence for one
                 * run so the old probe workflow still works. */
                s_bootassist_armed = true;
                s_bootassist = 0;
                s_bootassist_down = false;
                s_rom_ready_us = esp_timer_get_time() - 3000000;
                con_printf("ASSIST armed (M009=%X)\n", dg_ram(0x009));
                fflush(stdout);
            } else if (strncmp(line, "BATT", 4) == 0) {
                /* The PC tool's status panel: STATE carries the pet, not the
                 * gauge.  -1 means the fuel gauge did not answer. */
                con_printf("BATT %d\n", batt_soc());
                fflush(stdout);
            } else if (strncmp(line, "MENU", 4) == 0) {
                /* MENU: toggle the settings panel (bench shortcut for the 3 s C) */
                menu_set_open(!s_menu_open);
                con_printf("MENU %s\n", s_menu_open ? "open" : "closed");
                fflush(stdout);
            } else if (strncmp(line, "SEL ", 4) == 0) {
                /* SEL <row>: move the highlight, 0 = SKIP TIME */
                int v = atoi(line + 4);
                if (v >= 0 && v < MENU_ROWS) {
                    s_menu_sel = v;
                    if (bsp_lvgl_lock(100)) { menu_refresh(); bsp_lvgl_unlock(); }
                    con_printf("SEL %d\n", v);
                } else {
                    con_printf("SELBAD (0..%d)\n", MENU_ROWS - 1);
                }
                fflush(stdout);
            } else if (strncmp(line, "ACT", 3) == 0) {
                /* ACT: what a B press does on the highlighted row */
                if (!s_menu_open) {
                    con_printf("ACTBAD (menu closed)\n");
                } else {
                    menu_key(2, false);
                    con_printf("ACT\n");
                }
                fflush(stdout);
            } else if (strncmp(line, "STATE", 5) == 0) {
                /* One line with every evolution input, for the PC tool's care
                 * page.  Kept separate from DUMP so old scripts keep working.
                 *
                 * weight vs basew (round 65): M(68-69) is the *species base*
                 * weight that 0C17 writes at evolution (Betamon = 20 g), NOT
                 * what the toy shows.  The number on the status page is the
                 * current weight, two BCD digits at M(56) units / M(57) tens
                 * -- proved on the unit by feeding once (+1 g) and by a
                 * nibble-by-nibble screen-causality sweep (probe_causal.c).
                 * Keeping both: basew is the useful "this species weighs 20"
                 * anchor, weight is what the user sees. */
                int sn = stage_minutes_next();
                bool pend = stage_next_pending();
                char nxt2[16];
                if (pend) snprintf(nxt2, sizeof nxt2, "%d:%02d", sn / 60, sn % 60);
                else      snprintf(nxt2, sizeof nxt2, "none");
                con_printf("STATE slot=%X mode=%X sub=%X care=%d train=%d over=%d sleep=%d "
                           "hunger=%d strength=%d weight=%d basew=%d protein=%d doses=%d poop=%d "
                           "injured=%d injc=%d injh=%d win=%d bouts=%d energy=%d "
                           "stage=%d:%02d next=%s left=%d age=%lu\n",
                           dg_ram(0x00B), dg_ram(0x009), dg_ram(0x00A),
                           dg_ram(0x031), ram_u8(0x034, 0x035), dg_ram(0x032), dg_ram(0x033),
                           dg_ram(0x03E), dg_ram(0x03D),
                           ram_bcd(0x056, 0x057), ram_bcd(0x068, 0x069),
                           dg_ram(0x03C), dg_ram(0x062), dg_ram(0x007),
                           dg_ram(0x005) & 1, ram_bcd(0x036, 0x037), ram_bcd(0x03A, 0x03B),
                           dg_ram(0x098), dg_ram(0x099), ram_bcd(0x08C, 0x08D),
                           stage_minutes_now() / 60, stage_minutes_now() % 60, nxt2,
                           pend ? sn - stage_minutes_now() : -1,
                           (unsigned long)s_pet_sec);
                fflush(stdout);
            } else if (strncmp(line, "RAM", 3) == 0) {
                /* nibble dump 0x000-0x2FF, 16 per line, one hex digit each */
                for (int base = 0; base < 0x300; base += 16) {
                    char row[20];
                    for (int j = 0; j < 16; j++)
                        row[j] = "0123456789ABCDEF"[dg_ram(base + j) & 0xF];
                    row[16] = 0;
                    con_printf("RAM %02X %s\n", base, row);
                }
                con_printf("RAMEND\n");
                fflush(stdout);
            } else if (strncmp(line, "AGES", 4) == 0) {
                /* play time of every slot, for the PC tool's ROM page */
                con_printf("AGES");
                for (int i = 0; i < DG_ROM_SLOTS; i++)
                    con_printf(" %d=%lu", i, (unsigned long)age_peek(i));
                con_printf("\n");
                fflush(stdout);
            } else if (strncmp(line, "SAVEDEL ", 8) == 0) {
                int idx = atoi(line + 8);
                if (idx < 0 || idx >= DG_ROM_SLOTS) {
                    con_printf("SAVEDELBAD\n");
                } else {
                    reset_save(idx);
                    con_printf("SAVEDEL ok %d\n", idx);
                }
                fflush(stdout);
            } else if (strncmp(line, "DUMP", 4) == 0) {
                /* evolution inputs, straight out of page 0 (see appendix-ram).
                 * stage/next are printed as h:mm decoded the ROM's way (BCD
                 * minutes, binary hours) -- the old version showed 26:23 as
                 * 20:23 and dropped the top half of the next-evolution hour,
                 * which is what made a perfectly healthy pet look overdue. */
                char nxt[16];
                if (stage_next_pending())
                    snprintf(nxt, sizeof nxt, "%d:%02d",
                             stage_minutes_next() / 60, stage_minutes_next() % 60);
                else
                    snprintf(nxt, sizeof nxt, "none");
                con_printf("DUMP slot=%X mode=%X sub=%X care=%X train=%X%X over=%X sleep=%X win=%X bouts=%X hurt=%X stage=%d:%02d next=%s left=%dmin age=%lu\n",
                           dg_ram(0x00B), dg_ram(0x009), dg_ram(0x00A),
                           dg_ram(0x031), dg_ram(0x035), dg_ram(0x034),
                           dg_ram(0x032), dg_ram(0x033), dg_ram(0x098), dg_ram(0x099),
                           dg_ram(0x005),
                           stage_minutes_now() / 60, stage_minutes_now() % 60, nxt,
                           stage_next_pending() ? stage_minutes_next() - stage_minutes_now() : -1,
                           (unsigned long)s_pet_sec);
                con_printf("RAW 46..4F = %X %X %X %X %X %X %X %X %X %X   76=%X 7F=%X\n",
                           dg_ram(0x46), dg_ram(0x47), dg_ram(0x48), dg_ram(0x49),
                           dg_ram(0x4A), dg_ram(0x4B), dg_ram(0x4C), dg_ram(0x4D),
                           dg_ram(0x4E), dg_ram(0x4F), dg_ram(0x76), dg_ram(0x7F));
            } else if (strncmp(line, "VREG", 4) == 0) {
                /* raw LCD view: the 160 matrix bytes plus the nine latch
                 * registers, so a ROM that parks its icon state outside the
                 * matrix can still be read without guessing. */
                const uint8_t *v = dg_vram();
                uint32_t n = dg_vram_len();
                con_printf("VREG len=%lu\n", (unsigned long)n);
                for (uint32_t base = 0; base < n; base += 32) {
                    char buf[3 * 32 + 4];
                    int p = 0;
                    for (uint32_t i = base; i < n && i < base + 32; i++)
                        p += snprintf(buf + p, sizeof buf - (size_t)p, "%02X ", v[i]);
                    con_printf("V %03lu: %s\n", (unsigned long)base, buf);
                }
            } else if (strncmp(line, "ZOOM", 4) == 0) {
                /* ZOOM <100..200>: background artwork scale in percent */
                int pct = atoi(line + 4);
                if (pct >= 100 && pct <= 200) {
                    s_bg_zoom = (uint8_t)pct;
                    apply_bg_zoom();
                    save_ui_settings();
                    con_printf("ZOOM %d%% (icons %d%%)\n", pct, icon_zoom_pct());
                } else {
                    con_printf("ZOOMBAD (100..200)\n");
                }
                fflush(stdout);
            } else if (strncmp(line, "ICONX ", 6) == 0 || strncmp(line, "ICONY ", 6) == 0) {
                /* ICONX/ICONY <px>: nudge the icon layer inside the artwork,
                 * -64..64, for the last millimetre of alignment */
                const bool axis_x = (line[4] == 'X');
                int v = atoi(line + 6);
                if (v < -64 || v > 64) {
                    con_printf("ICON%sBAD (-64..64)\n", axis_x ? "X" : "Y");
                } else {
                    if (axis_x) s_icon_dx = (int16_t)v;
                    else        s_icon_dy = (int16_t)v;
                    icons_layout_sync();
                    save_ui_settings();
                    con_printf("ICON%s %d zoom=%d%%\n", axis_x ? "X" : "Y", v,
                               icon_zoom_pct());
                }
                fflush(stdout);
            } else if (strncmp(line, "ICONZ", 5) == 0) {
                /* ICONZ <50..200> pins the icon layer; AUTO makes it follow ZOOM */
                const char *arg = line + 5;
                while (*arg == ' ') arg++;
                if (strncmp(arg, "AUTO", 4) == 0) {
                    s_icon_zoom = 0;
                    icons_layout_sync();
                    save_ui_settings();
                    con_printf("ICONZ AUTO (%d%%)\n", icon_zoom_pct());
                } else {
                    int v = atoi(arg);
                    if (v >= 50 && v <= 200) {
                        s_icon_zoom = (uint8_t)v;
                        icons_layout_sync();
                        save_ui_settings();
                        con_printf("ICONZ %d%%\n", v);
                    } else {
                        con_printf("ICONZBAD (50..200|AUTO)\n");
                    }
                }
                fflush(stdout);
            } else if (strncmp(line, "SHOT", 4) == 0) {
                /* arm the strip hook, freeze the renderer for one whole-screen
                 * repaint, and let go once the bottom strip has gone out */
                s_shot_left = SHOT_STRIPS;
                s_shot_freeze = true;
                s_shot_freeze_us = esp_timer_get_time();
                if (bsp_lvgl_lock(200)) {
                    lv_obj_invalidate(lv_screen_active());
                    bsp_lvgl_unlock();
                }
                con_printf("SHOT armed (%d strips)\n", SHOT_STRIPS);
            } else if (strncmp(line, "PET", 3) == 0) {
                ESP_LOGI(TAG, "pet mode=%X sub=%X slot=%X seq=%u",
                         dg_ram(0x009), dg_ram(0x00A), dg_ram(0x00B), (unsigned)s_save_seq);
            }
            n = 0;
            line[0] = 0;
            continue;
        }
        if (n + 1 < sizeof line) { line[n++] = (char)c; line[n] = 0; }
    }
    return got;
}

/* caller must hold the LVGL lock */
static void menu_refresh(void)
{
    if (!s_menu) return;
    char buf[20];

    lv_label_set_text(s_menu_val[M_SKIP], SKIP_TEXT[s_skip_idx]);

    if (s_play_reset_armed) {
        lv_label_set_text(s_menu_val[M_PLAY], "RESET? B");   /* second B wipes */
    } else {
        fmt_play_time(buf, sizeof buf, s_pet_sec);
        lv_label_set_text(s_menu_val[M_PLAY], buf);
    }

    /* the trailing '>' is the hint that B opens a sub-list */
    snprintf(buf, sizeof buf, "%s >", rom_name(s_rom_idx));
    lv_label_set_text(s_menu_val[M_ROM], buf);

    /* SEND A+C has no value to show: it is a one-shot chord, so the right-hand
     * slot carries the "press B" hint instead */
    lv_label_set_text(s_menu_val[M_CLOCK], "B");

    snprintf(buf, sizeof buf, "%u%%", (unsigned)s_bright);
    lv_label_set_text(s_menu_val[M_BRIGHT], buf);
    snprintf(buf, sizeof buf, "%u%%", (unsigned)s_vol);
    lv_label_set_text(s_menu_val[M_VOL], buf);
    if (s_auto_sec == 0) {
        lv_label_set_text(s_menu_val[M_AUTO], "NEVER");
    } else if (s_auto_sec < 60) {
        snprintf(buf, sizeof buf, "%uS", (unsigned)s_auto_sec);
        lv_label_set_text(s_menu_val[M_AUTO], buf);
    } else {
        snprintf(buf, sizeof buf, "%uM", (unsigned)(s_auto_sec / 60));
        lv_label_set_text(s_menu_val[M_AUTO], buf);
    }

    for (int i = 0; i < MENU_ROWS; i++) {
        /* yellow bar + dark text for the selected row: at 240 px wide a subtle
         * shade was impossible to read */
        bool sel = (i == s_menu_sel);
        lv_obj_set_style_bg_color(s_menu_row[i], lv_color_hex(MENU_YELLOW), 0);
        lv_obj_set_style_bg_opa(s_menu_row[i], sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(s_menu_row[i], lv_color_hex(0x17202A), 0);
    }
}

/* Wipes one slot's save blob and its play-time key.  If that slot is the one
 * currently running, the core is reset too, so the toy drops back to a fresh
 * egg: the ROM clears its own page-0 RAM during init (0x0113), which is the
 * same path a cold boot takes.  Nothing here touches the ROM image itself --
 * the slot stays available, only the save is gone. */
static void reset_save(int idx)
{
    if (idx < 0 || idx >= DG_ROM_SLOTS) return;

    nvs_handle_t h;
    if (nvs_open("tama", NVS_READWRITE, &h) == ESP_OK) {
        char key[16];
        slot_key(idx, key, sizeof key);
        nvs_erase_key(h, key);
        slot_key_legacy(idx, key, sizeof key);
        nvs_erase_key(h, key);          /* both generations of the key */
        age_nvs_key(idx, key, sizeof key);
        nvs_erase_key(h, key);
        age_nvs_key_legacy(idx, key, sizeof key);
        nvs_erase_key(h, key);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "save reset: slot %d (%s)", idx, rom_name(idx));

    if (idx == s_rom_idx) {
        dg_reset();
        age_reset();
        /* a wiped save means the next frames look like a cold boot again */
        s_bootassist = 0;
        s_bootassist_down = false;
        s_bootassist_armed = false;
        s_rom_ready_us = esp_timer_get_time();
        s_last_species_slot = 0;
        s_pic_valid = false;
        s_icon_state = 0xFF;
        s_icon_stale = true;
        ESP_LOGI(TAG, "live core reset, back to the egg");
    }
}

/* Second level: one row per ROM slot.  Left column = index + name (the active
 * slot gets a '*'), right column = the play time stored beside that slot's
 * save.  Empty slots are dimmed and inert.  The settings list underneath is
 * hidden while this is up, otherwise its text shows through the 90 % panel. */
static void menu_rom_refresh(void)
{
    if (!s_rom_menu) return;
    char left[28], right[12];

    for (int i = 0; i < DG_ROM_SLOTS; i++) {
        bool valid = s_roms[i].valid;
        if (valid) {
            snprintf(left, sizeof left, "%d %s%s", i, (i == s_rom_idx) ? "*" : " ", rom_name(i));
            fmt_play_time(right, sizeof right, age_peek(i));
        } else {
            snprintf(left, sizeof left, "%d  --", i);
            snprintf(right, sizeof right, "--");
        }
        lv_label_set_text(s_rom_lbl[i], left);
        lv_label_set_text(s_rom_time[i], right);
        lv_obj_set_style_text_color(s_rom_row[i], lv_color_hex(0x17202A), 0);
        lv_obj_set_style_text_opa(s_rom_row[i], valid ? LV_OPA_COVER : LV_OPA_40, 0);
    }

    /* Danger row.  It always targets the ACTIVE slot (s_rom_idx), never the
     * row the cursor happens to pass on its way down: with only A to move, a
     * cursor-following target would be whatever slot sits just above this row.
     * "Reset the current save" therefore means exactly what it says -- to wipe
     * another slot, boot it first, then reset. */
    int tgt = s_rom_idx;
    bool can = (tgt >= 0 && tgt < DG_ROM_SLOTS && s_roms[tgt].valid);
    if (!can)
        snprintf(left, sizeof left, "RESET SAVE");
    else if (s_rom_confirm == 0)
        snprintf(left, sizeof left, "RESET SAVE %s", rom_name(tgt));
    else if (s_rom_confirm == 1)
        snprintf(left, sizeof left, "SURE?  %s", rom_name(tgt));
    else
        snprintf(left, sizeof left, "REALLY? %s", rom_name(tgt));
    lv_label_set_text(s_rom_lbl[ROM_RESET_ROW], left);
    lv_label_set_text(s_rom_time[ROM_RESET_ROW], can ? "B x3" : "--");
    lv_obj_set_style_text_opa(s_rom_row[ROM_RESET_ROW], can ? LV_OPA_COVER : LV_OPA_40, 0);
    lv_obj_set_style_text_color(s_rom_row[ROM_RESET_ROW],
                                lv_color_hex(s_rom_confirm ? 0x8A1F14 : 0xB23A2E), 0);

    for (int i = 0; i < ROM_MENU_ROWS; i++) {
        bool sel = (i == s_rom_sel);
        lv_obj_set_style_bg_color(s_rom_row[i], lv_color_hex(MENU_YELLOW), 0);
        lv_obj_set_style_bg_opa(s_rom_row[i], sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        if (sel)                                /* dark text on the yellow bar */
            lv_obj_set_style_text_color(s_rom_row[i], lv_color_hex(0x17202A), 0);
    }
}

#define MENU_W      306          /* both panels: 7 px of shell on each side */
#define MENU_H      208
#define MENU_RADIUS 10

/* LVGL takes every widget out of its own pool (CONFIG_LV_MEM_SIZE_KILOBYTES).
 * The ROM panel alone is nine rows of three widgets, which is the shape that
 * exhausted digimon's 32 KB pool in round 92: lv_obj_create() returned NULL and
 * the next lv_obj_set_* on it faulted, with nothing in the log to say why.  This
 * build has 64 KB, but the row count doubled when DG_ROM_SLOTS went 4 -> 8, so
 * the headroom is measured instead of assumed.  Caller holds the LVGL lock. */
static void lvgl_pool_note(const char *tag)
{
    lv_mem_monitor_t m;
    lv_mem_monitor(&m);
    if (m.total_size == 0) {
        /* CONFIG_LV_USE_CLIB_MALLOC: widgets come straight from the heap, so
         * there is no pool to report -- the MEM line's heap figures are the
         * budget that matters. */
        ESP_LOGI(TAG, "lvgl[%s] pool=n/a (clib malloc), heap is the budget", tag);
        return;
    }
    ESP_LOGI(TAG, "lvgl[%s] used=%uKB/%uKB %u%% biggest=%uKB max=%uKB frag=%u%%",
             tag,
             (unsigned)((m.total_size - m.free_size) / 1024u),
             (unsigned)(m.total_size / 1024u),
             (unsigned)m.used_pct,
             (unsigned)(m.free_biggest_size / 1024u),
             (unsigned)(m.max_used / 1024u),
             (unsigned)m.frag_pct);
}

/* 1 px hairline under a panel title.  It is the only decoration the panels get,
 * and it is what stops the row list from reading as if it floats inside the
 * border (the digimon audit found the default theme was supplying that line,
 * and that trimming the theme flattened every panel until it was restored by
 * hand -- here it is explicit, so the look survives any LVGL trim). */
static void menu_rule(lv_obj_t *parent)
{
    lv_obj_t *rule = lv_obj_create(parent);
    lv_obj_set_size(rule, MENU_W - 28, 1);
    lv_obj_set_pos(rule, 13, 20);
    lv_obj_set_style_bg_color(rule, lv_color_hex(0x2C3324), 0);
    lv_obj_set_style_bg_opa(rule, LV_OPA_30, 0);
    lv_obj_set_style_border_width(rule, 0, 0);
    lv_obj_set_style_radius(rule, 0, 0);
    lv_obj_set_style_pad_all(rule, 0, 0);
    lv_obj_remove_flag(rule, LV_OBJ_FLAG_SCROLLABLE);
}

static void menu_rom_build(lv_obj_t *parent)
{
    s_rom_menu = lv_obj_create(parent);
    if (!s_rom_menu) {
        ESP_LOGE(TAG, "rom menu: LVGL pool exhausted, panel skipped (see MEM)");
        return;
    }
    lv_obj_set_size(s_rom_menu, MENU_W, MENU_H);
    lv_obj_align(s_rom_menu, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(s_rom_menu, lv_color_hex(0xFBF9F0), 0);
    lv_obj_set_style_bg_opa(s_rom_menu, LV_OPA_90, 0);
    lv_obj_set_style_border_color(s_rom_menu, lv_color_hex(0x2C3324), 0);
    lv_obj_set_style_border_width(s_rom_menu, 2, 0);
    lv_obj_set_style_radius(s_rom_menu, MENU_RADIUS, 0);
    lv_obj_set_style_pad_all(s_rom_menu, 4, 0);
    lv_obj_set_style_shadow_width(s_rom_menu, 16, 0);
    lv_obj_set_style_shadow_opa(s_rom_menu, LV_OPA_30, 0);
    lv_obj_remove_flag(s_rom_menu, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_rom_menu, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *title = lv_label_create(s_rom_menu);
    lv_label_set_text(title, "ROM SLOTS");
    lv_obj_set_style_text_color(title, lv_color_hex(0x252C1F), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, -1);
    menu_rule(s_rom_menu);

    for (int i = 0; i < ROM_MENU_ROWS; i++) {
        lv_obj_t *row = lv_obj_create(s_rom_menu);
        if (!row) {
            ESP_LOGE(TAG, "rom menu: pool exhausted at row %d of %d", i, ROM_MENU_ROWS);
            break;
        }
        /* 18 px rows at 19 px pitch: eight slots plus the danger row fit the
         * panel with room to spare under the rule. */
        lv_obj_set_size(row, MENU_W - 20, 18);
        lv_obj_set_pos(row, 10, 26 + i * 19);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_radius(row, 5, 0);
        lv_obj_set_style_pad_all(row, 1, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        s_rom_row[i] = row;

        lv_obj_t *lbl = lv_label_create(row);
        lv_label_set_text(lbl, "");
        lv_obj_set_style_text_color(lbl, lv_color_hex(0x252C1F), 0);
        lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 3, 0);
        s_rom_lbl[i] = lbl;

        lv_obj_t *t = lv_label_create(row);
        lv_label_set_text(t, "");
        lv_obj_set_style_text_color(t, lv_color_hex(0x252C1F), 0);
        lv_obj_align(t, LV_ALIGN_RIGHT_MID, -3, 0);
        s_rom_time[i] = t;
    }
    lvgl_pool_note("rom panel");
}

static void menu_build(lv_obj_t *parent)
{
    s_menu = lv_obj_create(parent);
    if (!s_menu) {
        ESP_LOGE(TAG, "settings menu: LVGL pool exhausted, panel skipped (see MEM)");
        return;
    }
    lv_obj_set_size(s_menu, MENU_W, MENU_H);
    lv_obj_align(s_menu, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(s_menu, lv_color_hex(0xFBF9F0), 0);
    /* Semi-transparent: LVGL blends this against the glass canvas below, so the
     * pet stays faintly visible while the panel is open.  90 % keeps the dark
     * text readable over the green glass; go lower and the labels wash out. */
    lv_obj_set_style_bg_opa(s_menu, LV_OPA_90, 0);
    lv_obj_set_style_border_color(s_menu, lv_color_hex(0x2C3324), 0);
    lv_obj_set_style_border_width(s_menu, 2, 0);
    lv_obj_set_style_radius(s_menu, MENU_RADIUS, 0);
    lv_obj_set_style_pad_all(s_menu, 4, 0);
    lv_obj_set_style_shadow_width(s_menu, 16, 0);
    lv_obj_set_style_shadow_opa(s_menu, LV_OPA_30, 0);
    lv_obj_remove_flag(s_menu, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_menu, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *title = lv_label_create(s_menu);
    {
        char title_buf[64];
        snprintf(title_buf, sizeof title_buf, "SETTINGS V%s",
                 esp_app_get_description()->version);
        lv_label_set_text(title, title_buf);
    }
    lv_obj_set_style_text_color(title, lv_color_hex(0x252C1F), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, -1);
    menu_rule(s_menu);                     /* hairline under the title */

    static const char *names[MENU_ROWS] = {
        "SKIP TIME", "PLAY TIME", "ROM", "BRIGHT", "VOLUME", "AUTO OFF", "SEND A+C"
    };
    for (int i = 0; i < MENU_ROWS; i++) {
        lv_obj_t *row = lv_obj_create(s_menu);
        if (!row) {
            ESP_LOGE(TAG, "settings menu: pool exhausted at row %d of %d", i, MENU_ROWS);
            break;
        }
        /* 22 px rows at a 24 px pitch: six rows breathe, and the highlighted
         * bar is thick enough to read as a selection at arm's length. */
        lv_obj_set_size(row, MENU_W - 20, 22);
        lv_obj_set_pos(row, 10, 28 + i * 24);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_radius(row, 6, 0);
        lv_obj_set_style_pad_all(row, 2, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        s_menu_row[i] = row;

        lv_obj_t *name = lv_label_create(row);
        lv_label_set_text(name, names[i]);
        lv_obj_set_style_text_color(name, lv_color_hex(0x252C1F), 0);
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 4, 0);

        lv_obj_t *val = lv_label_create(row);
        lv_label_set_text(val, "-");
        lv_obj_set_style_text_color(val, lv_color_hex(0x252C1F), 0);
        lv_obj_align(val, LV_ALIGN_RIGHT_MID, -4, 0);
        s_menu_val[i] = val;
    }

    /* second level lives on top of the list; it stays hidden until B lands on
     * the ROM row */
    menu_rom_build(parent);
    lvgl_pool_note("settings");
}

static void menu_set_open(bool open)
{
    s_menu_open = open;
    s_menu_key_mask = 0;                /* a held key never survives the panel */
    if (!open) {
        s_play_reset_armed = false;     /* an armed wipe never survives closing */
        s_rom_menu_open = false;
        s_rom_confirm = 0;
    }
    if (bsp_lvgl_lock(100)) {
        if (open) {
            menu_refresh();
            lv_obj_remove_flag(s_menu, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_menu, LV_OBJ_FLAG_HIDDEN);
            if (s_rom_menu) lv_obj_add_flag(s_rom_menu, LV_OBJ_FLAG_HIDDEN);
        }
        bsp_lvgl_unlock();
    }
    s_pic_valid = false;                 /* repaint the pet when it closes */
    ESP_LOGI(TAG, "menu %s", open ? "open" : "closed");

    /* SKIP TIME is a one-shot action: the amount is picked with B, and the jump
     * runs the moment the panel closes.  Doing it here (not in menu_key) means
     * the amount is never applied twice and an abandoned menu changes nothing. */
    if (!open && s_skip_idx > 0) {
        int idx = s_skip_idx;
        int minutes = SKIP_MINUTES[idx];
        char label[16];
        snprintf(label, sizeof label, "SKIP %s", SKIP_TEXT[idx]);
        s_skip_idx = 0;
        ESP_LOGI(TAG, "skip %d min on menu close", minutes);
        /* rom_skip_minutes() now owns the card: it shows before the busy loop
         * and hides after, so the menu path and the console path look identical */
        rom_skip_minutes(minutes, label);
    }

    /* Persist once per menu session instead of on every keypress: cycling the
     * colourway used to commit NVS a dozen times in a row, which stalls the
     * game loop for ~100 ms each time and wears the flash for nothing.
     * Deferred until after the skip: the commit stalls flash for ~100 ms, and
     * doing it between hiding the panel and showing the SKIP card made the
     * panel look like it closed in slow motion. */
    if (!open) save_ui_settings();
}

static void switch_rom(int idx);   /* defined below */
static void apply_shell(void);     /* defined below */

/* Keys inside the menu:
 *   A (UP,   mask 4)  next row
 *   B (DOWN, mask 2)  change the value / run the action / open the ROM list
 *   C (OK,   mask 1)  close the menu; inside the ROM list it is BACK
 *
 * Every LVGL call here has to be under bsp_lvgl_lock(): apply_shell() used to
 * be called straight from the key path, racing the esp_lvgl_port task.  That
 * corrupted the heap after a handful of SHELL changes and froze the toy --
 * which is why it only died after cycling the colourway for a while. */
static void menu_key(uint8_t mask, bool repeat)
{
    /* Held-key repeats are a navigation aid, never an action: C never repeats,
     * and the two rows whose B is destructive or expensive (PLAY TIME's
     * two-step wipe, ROM's list switch) ignore repeats so a long press cannot
     * arm-and-wipe or boot slot after slot. */
    if (repeat && mask == 1) return;

    /* ---- second level: the ROM slot list -------------------------------
     * A walks all eight slots, B boots the highlighted one, C goes back to the
     * settings list instead of closing everything.  Empty slots are listed
     * (the owner asked for the full picture) but are inert. */
    if (s_rom_menu_open) {
        if (repeat && mask != 4) return;      /* only A scrolls this list */
        /* C: first press only cancels a pending wipe; a second one leaves */
        if (mask == 1) {
            if (s_rom_confirm > 0) {
                s_rom_confirm = 0;
                if (bsp_lvgl_lock(100)) { menu_rom_refresh(); bsp_lvgl_unlock(); }
                return;
            }
            s_rom_menu_open = false;
            if (bsp_lvgl_lock(100)) {
                lv_obj_add_flag(s_rom_menu, LV_OBJ_FLAG_HIDDEN);
                lv_obj_remove_flag(s_menu, LV_OBJ_FLAG_HIDDEN);   /* list back */
                menu_refresh();
                bsp_lvgl_unlock();
            }
            return;
        }

        if (mask == 4) {                      /* A: move, cancels a pending wipe */
            s_rom_sel = (s_rom_sel + 1) % ROM_MENU_ROWS;
            s_rom_confirm = 0;
            if (bsp_lvgl_lock(100)) { menu_rom_refresh(); bsp_lvgl_unlock(); }
            return;
        }

        if (mask == 2) {
            /* danger row: B once -> SURE?, twice -> REALLY?, third press wipes */
            if (s_rom_sel == ROM_RESET_ROW) {
                int tgt = s_rom_idx;
                bool can = (tgt >= 0 && tgt < DG_ROM_SLOTS && s_roms[tgt].valid);
                if (can) {
                    if (s_rom_confirm < 2) {
                        s_rom_confirm++;
                    } else {
                        s_rom_confirm = 0;
                        reset_save(tgt);
                    }
                }
                if (bsp_lvgl_lock(100)) { menu_rom_refresh(); bsp_lvgl_unlock(); }
                return;
            }
            /* a slot row: boot it */
            if (s_rom_sel >= 0 && s_roms[s_rom_sel].valid && s_rom_sel != s_rom_idx) {
                switch_rom(s_rom_sel);
                s_rom_menu_open = false;
                s_rom_confirm = 0;
                if (bsp_lvgl_lock(100)) {
                    lv_obj_add_flag(s_rom_menu, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_remove_flag(s_menu, LV_OBJ_FLAG_HIDDEN);
                    menu_refresh();
                    bsp_lvgl_unlock();
                }
            }
        }
        return;
    }

    if (mask == 1) {                      /* C: close */
        menu_set_open(false);
        return;
    }

    bool shell_changed = false;
    if (mask == 4) {                      /* A: next row */
        s_menu_sel = (s_menu_sel + 1) % MENU_ROWS;
        s_play_reset_armed = false;       /* walking away cancels a pending wipe */
    } else {                              /* B: change the value / act */
        /* repeats only cycle values; see the guard at the top */
        if (repeat && (s_menu_sel == M_PLAY || s_menu_sel == M_ROM)) return;
        switch (s_menu_sel) {
        case M_SKIP:
            /* only picks the amount; the jump happens when the panel closes */
            s_skip_idx = (uint8_t)((s_skip_idx + 1) % SKIP_COUNT);
            break;
        case M_PLAY:
            if (!s_play_reset_armed) {
                s_play_reset_armed = true;      /* first B only arms the wipe */
            } else {
                s_pet_sec = 0;
                s_age_frac = 0;
                s_age_last_tick = dg_osc1_ticks();
                age_save(s_rom_idx);
                s_play_reset_armed = false;
                ESP_LOGI(TAG, "play time reset to 0");
            }
            break;
        case M_ROM:
            s_rom_sel = (s_rom_idx >= 0) ? s_rom_idx : 0;
            s_rom_confirm = 0;
            s_rom_menu_open = true;
            if (bsp_lvgl_lock(100)) {
                menu_rom_refresh();
                /* hide the settings list, otherwise it reads through the
                 * semi-transparent slot panel and the whole thing looks dirty */
                lv_obj_add_flag(s_menu, LV_OBJ_FLAG_HIDDEN);
                lv_obj_remove_flag(s_rom_menu, LV_OBJ_FLAG_HIDDEN);
                bsp_lvgl_unlock();
            }
            return;
        case M_CLOCK:
            /* The ROMs want A and C together to reach the time-set screen, and
             * three keys cannot produce that chord.  Hand it to the ROM and get
             * the panel out of the way so the ROM actually sees it. */
            menu_set_open(false);
            ac_inject(AC_UI_MS);
            return;
        case M_BRIGHT:
            s_bright = next_u8(BRIGHT_STEPS, (int)sizeof BRIGHT_STEPS, s_bright);
            bsp_display_backlight(s_bright);
            break;        case M_VOL:
            s_vol = next_u8(VOL_STEPS, (int)sizeof VOL_STEPS, s_vol);
            bsp_audio_set_volume(s_vol);
            break;
        case M_AUTO:
            s_auto_sec = next_u16(AUTO_STEPS, (int)(sizeof AUTO_STEPS / sizeof AUTO_STEPS[0]), s_auto_sec);
            break;
        default:
            break;                               /* no EXIT row: C closes */
        }
    }

    if (bsp_lvgl_lock(100)) {
        if (shell_changed) apply_shell();
        menu_refresh();
        bsp_lvgl_unlock();
    }
}

/* ---- battery HUD --------------------------------------------------------
 * CW2017 reports SOC directly (0..100, -1 when the gauge does not answer), so
 * the HUD is nothing but a version tag and a percentage, refreshed every
 * BATT_REFRESH_US.
 *
 * No battery glyph: the bar duplicated the number and ate the only strip the
 * glass layout leaves free.  Both labels now sit in the bottom-right corner, on
 * the shell below the glass, flush to the right edge.  The glass was lifted 6 px
 * (s_view_y) so that band does not collide with the bezel, and the right edge
 * stops at -16 px because the panel's 30 px rounded-corner mask starts shaving
 * text past x = 310. */
#define BATT_REFRESH_US (30 * 1000 * 1000)
#define HUD_RIGHT_MARGIN 16
#define HUD_BOTTOM_MARGIN 4
static lv_obj_t *s_ver_lbl;
static lv_obj_t *s_pct_lbl;
static lv_obj_t *s_scr, *s_rim, *s_well;
static int64_t s_batt_next_us;
static int s_soc = -1;
static int batt_soc(void) { return s_soc; }

/* Repaint every shell-coloured part after the colourway changes.  The glass
 * itself is untouched on purpose: its three tones belong to the LCD, not to
 * the plastic, and the icon sprites are baked against the glass colour. */
static void apply_shell(void)
{
    if (!s_scr) return;
    const shell_t *sh = &SHELLS[s_shell];
    lv_obj_set_style_bg_color(s_scr, lv_color_hex(sh->body), 0);
    if (s_rim) {
        lv_obj_set_style_bg_color(s_rim, lv_color_hex(sh->rim), 0);
        lv_obj_set_style_border_color(s_rim, lv_color_hex(sh->hi), 0);
    }
    if (s_well) lv_obj_set_style_bg_color(s_well, lv_color_hex(sh->well), 0);
    if (s_ver_lbl) lv_obj_set_style_text_color(s_ver_lbl, lv_color_hex(HUD_COLOR), 0);
    if (s_pct_lbl) lv_obj_set_style_text_color(s_pct_lbl, lv_color_hex(HUD_COLOR), 0);
}

static void battery_ui_build(lv_obj_t *scr)
{
    /* "82%" is pinned to the corner; "V1" hangs off its left edge, so the pair
     * re-flows by itself when the number goes from two to three digits. */
    s_pct_lbl = lv_label_create(scr);
    lv_label_set_text(s_pct_lbl, "--");
    lv_obj_set_style_text_font(s_pct_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_pct_lbl, lv_color_hex(HUD_STRONG), 0);
    lv_obj_align(s_pct_lbl, LV_ALIGN_BOTTOM_RIGHT, -HUD_RIGHT_MARGIN, -HUD_BOTTOM_MARGIN);

    s_ver_lbl = lv_label_create(scr);
    lv_label_set_text(s_ver_lbl, "V1");
    lv_obj_set_style_text_font(s_ver_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_ver_lbl, lv_color_hex(HUD_COLOR), 0);
    lv_obj_align_to(s_ver_lbl, s_pct_lbl, LV_ALIGN_OUT_LEFT_BOTTOM, -6, 0);
}

/* ---- NO ROM overlay ------------------------------------------------------
 * A board that has never been given a game image is a perfectly normal state
 * now that ROMs are uploaded instead of embedded (and a wiped 'roms' partition
 * gets here too).  Say so on the glass instead of showing an empty matrix that
 * looks like a dead toy: dark ink on the glass base, same tone as a lit dot, so
 * it reads as printing on the panel rather than as a UI popup.  The hint line
 * names the console command the PC tool sends, which is the only way out. */
static lv_obj_t *s_norom_lbl;
static lv_obj_t *s_norom_sub;

/* A skip really executes the game time (see rom_skip_minutes), which can take
 * a couple of minutes at the 2 h setting.  The panel has already closed by
 * then, so without this card the toy would just look frozen. */
static void skip_build(lv_obj_t *scr)
{
    s_skip_lbl = lv_label_create(scr);
    lv_label_set_text(s_skip_lbl, "SKIP");
    lv_obj_set_style_text_font(s_skip_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_skip_lbl, lv_color_hex(0x1B2417), 0);
    lv_obj_set_style_bg_color(s_skip_lbl, lv_color_hex(0xEDE9DA), 0);
    lv_obj_set_style_bg_opa(s_skip_lbl, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_skip_lbl, lv_color_hex(0x2C3324), 0);
    lv_obj_set_style_border_width(s_skip_lbl, 2, 0);
    lv_obj_set_style_pad_all(s_skip_lbl, 10, 0);
    lv_obj_set_style_radius(s_skip_lbl, 8, 0);
    lv_obj_align(s_skip_lbl, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(s_skip_lbl, LV_OBJ_FLAG_HIDDEN);
}

static void norom_build(lv_obj_t *scr)
{
    s_norom_lbl = lv_label_create(scr);
    lv_label_set_text(s_norom_lbl, "NO ROM");
    lv_obj_set_style_text_font(s_norom_lbl, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_norom_lbl, lv_color_hex(0x1B2417), 0);
    lv_obj_align_to(s_norom_lbl, s_canvas, LV_ALIGN_CENTER, 0, -12);
    lv_obj_add_flag(s_norom_lbl, LV_OBJ_FLAG_HIDDEN);

    s_norom_sub = lv_label_create(scr);
    lv_label_set_text(s_norom_sub, "SEND ROM VIA USB");
    lv_obj_set_style_text_font(s_norom_sub, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_norom_sub, lv_color_hex(0x2C3A20), 0);
    lv_obj_align_to(s_norom_sub, s_norom_lbl, LV_ALIGN_OUT_BOTTOM_MID, 0, 6);
    lv_obj_add_flag(s_norom_sub, LV_OBJ_FLAG_HIDDEN);
}

/* the version tag rides on the percentage's left edge, so it is re-aligned
 * whenever the number changes width (82% -> 100%) */
static void hud_reflow(void)
{
    if (s_ver_lbl && s_pct_lbl) {
        lv_obj_align_to(s_ver_lbl, s_pct_lbl, LV_ALIGN_OUT_LEFT_BOTTOM, -6, 0);
    }
}
/* caller must hold the LVGL lock */
static void hud_set_soc(int soc)
{
    if (!s_pct_lbl) return;
    char buf[8];
    if (soc < 0) {
        s_soc = -1;          /* gauge offline: BATT must report -1, not a stale value */
        snprintf(buf, sizeof buf, "--");
    } else {
        if (soc > 100) soc = 100;
        s_soc = soc;
        snprintf(buf, sizeof buf, "%d%%", soc);
    }
    lv_label_set_text(s_pct_lbl, buf);
    hud_reflow();
}

/* Hardware reads belong outside the LVGL lock: the fuel gauge is an I2C
 * transaction and holding the mutex across it stalls the render task.  The
 * frame loop samples bsp_battery_soc() before taking the lock and only hands the
 * number to hud_set_soc() inside it. */
static void battery_sample_schedule(void)
{
    s_batt_next_us = esp_timer_get_time() + BATT_REFRESH_US;
}

static lv_obj_t *build_ui(void)
{
    lv_obj_t *scr = lv_screen_active();
    s_scr = scr;
    lv_obj_set_style_bg_color(scr, lv_color_hex(PAPER_COLOR), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    lv_display_t *disp = lv_display_get_default();
    int dw = disp ? (int)lv_display_get_horizontal_resolution(disp) : 320;
    int dh = disp ? (int)lv_display_get_vertical_resolution(disp) : 240;

    /* Glass geometry is fixed by the measurement (see DG_GLASS_* above): 256 x
     * 231 at pitch 8 on a 320x240 panel, so it lands at x = 32, y = 4 and the
     * two 32 px side strips carry the HUD. */
    s_view_w = DG_GLASS_W;
    s_view_h = DG_GLASS_H;
    s_view_x = DG_SKIN_GX;
    s_view_y = DG_SKIN_GY;
    ESP_LOGI(TAG, "panel %dx%d, pitch %d, matrix %dx%d at (%d,%d)",
             dw, dh, DG_PITCH, s_view_w, s_view_h, s_view_x, s_view_y);

    /* 1. the model's face artwork fills the panel; its own bezel, shell and
     *    icon bands replace the old three-ring colourway frame entirely. */
    s_skin_img = lv_image_create(scr);
    lv_obj_set_pos(s_skin_img, 0, 0);
    lv_obj_remove_flag(s_skin_img, LV_OBJ_FLAG_SCROLLABLE);
    if (tama_skin_dsc()) lv_image_set_src(s_skin_img, tama_skin_dsc());
    apply_bg_zoom();

    /* 2. the live 32x16 matrix sits in the flat rectangle the skin leaves open */
    s_canvas = lv_canvas_create(scr);
    lv_canvas_set_buffer(s_canvas, s_canvas_buf, s_view_w, s_view_h, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_canvas, s_view_x, s_view_y);
    lv_obj_remove_flag(s_canvas, LV_OBJ_FLAG_SCROLLABLE);

    /* 3. the eight icon segments: digimon's final scheme -- unlit is the black
     *    artwork already painted on the skin, lit is a dark tile with the
     *    artwork knocked out.  Both colours follow the model instead of being
     *    hardcoded: the tile is the glass ink tone and the knocked-out glyph is
     *    the glass base, so a lit segment reads as "this piece of LCD is on",
     *    not as a white sticker sitting on the shell (icons_restyle()).
     *    The tile hugs the printed icon (3 px inset, radius 5). */
    for (int i = 0; i < TAMA_ICON_MAX; i++) {
        /* printed (unlit) icon, under the lit tile: the artwork is no longer
         * baked into the skin, so the firmware paints it -- that is what lets
         * the background scale without dragging the icons along */
        s_icon_ink[i] = lv_image_create(scr);
        lv_obj_remove_flag(s_icon_ink[i], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_image_recolor(s_icon_ink[i], lv_color_hex(0x000000), 0);
        lv_obj_set_style_image_recolor_opa(s_icon_ink[i], LV_OPA_COVER, 0);
        lv_obj_add_flag(s_icon_ink[i], LV_OBJ_FLAG_HIDDEN);

        s_icon_bg[i] = lv_obj_create(scr);
        if (!s_icon_bg[i]) {
            /* 2 x TAMA_ICON_MAX tiles come out of the same pool the panels use;
             * skipping the rest leaves a hole in the band instead of faulting on
             * the next lv_obj_set_* against NULL. */
            ESP_LOGE(TAG, "icon band: pool exhausted at tile %d of %d", i, TAMA_ICON_MAX);
            break;
        }
        lv_obj_remove_flag(s_icon_bg[i], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_radius(s_icon_bg[i], 5, 0);
        lv_obj_set_style_bg_color(s_icon_bg[i], lv_color_hex(0x1B2417), 0);
        lv_obj_set_style_bg_opa(s_icon_bg[i], LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(s_icon_bg[i], 0, 0);
        lv_obj_set_style_pad_all(s_icon_bg[i], 0, 0);
        lv_obj_add_flag(s_icon_bg[i], LV_OBJ_FLAG_HIDDEN);

        s_icon_img[i] = lv_image_create(s_icon_bg[i]);
        lv_obj_remove_flag(s_icon_img[i], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_image_recolor(s_icon_img[i], lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_image_recolor_opa(s_icon_img[i], LV_OPA_COVER, 0);
        lv_obj_set_pos(s_icon_img[i], ICON_TILE_INSET, ICON_TILE_INSET);
    }

    battery_ui_build(scr);
    norom_build(scr);
    skip_build(scr);
    apply_shell();
    ui_rom_state_locked();    /* first paint: NO ROM unless a slot was found */
    menu_build(scr);          /* last child: always on top of the pet */
    toast_build(scr);         /* above the menu so a chord from the menu shows */

    /* console screenshots (see shot_flush_cb): hook every flushed strip */
    {
        lv_display_t *d = lv_display_get_default();
        if (d) lv_display_add_event_cb(d, shot_flush_cb, LV_EVENT_FLUSH_START, NULL);
    }
    return scr;
}

// ---- ROM switching ------------------------------------------------------
/* Only a real press reaches the emulated keypad: with no ROM loaded there is
 * nothing to receive it, and dg_set_button() on an uninitialised core would
 * just poke dead RAM. */
static void rom_key(uint8_t mask, int down)
{
    if (s_have_rom && down) lat_note();
    if (s_have_rom) dg_set_button(mask, (int)down);
}

/* Wipes the glass back to bare tone.  Dropping to NO ROM used to leave the last
 * frame of the pet on the canvas, because render_lcd() stops running and nothing
 * repaints: the "NO ROM" label then sat on top of a frozen game screen. */
static void glass_blank(void)
{
    if (!s_canvas_buf) return;
    for (int i = 0; i < DG_GLASS_W * DG_GLASS_H; i++) {
        s_canvas_buf[i] = s_glass_base;
    }
    s_pic_valid = false;
    if (s_canvas) lv_obj_invalidate(s_canvas);
}

/* Points the eight icon images at the current model's masks.  Caller holds the
 * LVGL lock.  Models whose face SVG has fewer than eight icon groups keep the
 * missing slots blank (w == 0). */
static void icons_setup(int skin)
{
    const tama_icon_t *tbl = TAMA_ICONS[skin & 7];
    s_icon_tbl = tbl;         /* geometry the layout pass reads */
    for (int i = 0; i < TAMA_ICON_MAX; i++) {
        if (!s_icon_bg[i]) continue;
        if (tbl[i].w == 0 || !tbl[i].bits) {
            lv_obj_add_flag(s_icon_bg[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        s_icon_dsc[i].header.magic = LV_IMAGE_HEADER_MAGIC;
        s_icon_dsc[i].header.cf = LV_COLOR_FORMAT_A8;
        s_icon_dsc[i].header.w = tbl[i].w;
        s_icon_dsc[i].header.h = tbl[i].h;
        s_icon_dsc[i].header.stride = tbl[i].w;   /* A8: one byte per pixel */
        s_icon_dsc[i].data_size = (uint32_t)tbl[i].w * tbl[i].h;
        s_icon_dsc[i].data = tbl[i].bits;
        s_icon_dsc[i].reserved = NULL;
        lv_image_set_src(s_icon_img[i], &s_icon_dsc[i]);

        lv_image_set_src(s_icon_ink[i], &s_icon_dsc[i]);
        /* The skin now carries the printed glyphs from the original artwork, so
         * this layer must stay dark: drawing it too would double every icon and
         * thicken it by the anti-aliased rim.  It is still wired up so a skin
         * without printed icons can flip it back on. */
        if (!ICON_INK_ON_SKIN) lv_obj_remove_flag(s_icon_ink[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_icon_bg[i], LV_OBJ_FLAG_HIDDEN);   /* lit by icons_apply */
    }
    /* positions and sizes come from the layout pass: it is the one place that
     * knows about ZOOM / ICONX / ICONY / ICONZ */
    icons_layout();
    s_icon_bits = 0xFF;      /* force a refresh on the next frame */
    s_a_armed = false;
    if (s_ac_active) { dg_set_button(5, 0); s_ac_active = false; }
}

/* FNV-1a over the visible matrix.  Cheap enough to run per frame, and it is the
 * simplest honest answer to "did the ROM react to this key?" -- which is what
 * decides the long-A chord now (see the key loop). */
static uint32_t vram_hash(void)
{
    const uint8_t *v = dg_vram();
    uint32_t n = dg_vram_len();
    if (n > 160) n = 160;
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; i++) { h ^= v[i]; h *= 16777619u; }
    return h;
}

/* Works out what the icon band should show, without touching LVGL.
 *   *bits_out        -> bit i set = icon i lit, straight from the ROM's VRAM
 * The caller only takes the LVGL lock when the answer differs from what is
 * already painted, so a steady picture costs zero LVGL traffic. */
static void icons_sample(uint8_t *bits_out)
{
    *bits_out = 0;
    if (!s_have_rom || !s_model) return;

    const tama_icon_t *tbl = TAMA_ICONS[s_model->skin & 7];
    const uint8_t *v = dg_vram();
    const uint32_t len = dg_vram_len();
    uint8_t bits = 0;
    for (int i = 0; i < TAMA_ICON_MAX; i++) {
        if (tbl[i].w == 0 || !tbl[i].bits) continue;
        if (tbl[i].byte < len && ((v[tbl[i].byte] >> tbl[i].bit) & 1u))
            bits |= (uint8_t)(1u << i);
    }
    if (s_pred_on) bits |= (uint8_t)(1u << 4);   /* ? box: our own event */
    *bits_out = bits;
}

/* Shows/hides the lit tiles and the printed glyph underneath.  Caller holds the
 * lock and passes the value icons_sample() just produced.  Only repaints on a
 * real change -- touching eight LVGL objects on every 50 fps frame made the lit
 * tile flicker. */
static void icons_apply(uint8_t bits)
{
    if (bits == s_icon_bits) return;
    s_icon_bits = bits;
    for (int i = 0; i < TAMA_ICON_MAX; i++) {
        if (!s_icon_bg[i]) continue;
        const bool on = (bits & (1u << i)) != 0;
        if (on) lv_obj_remove_flag(s_icon_bg[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_icon_bg[i], LV_OBJ_FLAG_HIDDEN);
        if (s_icon_ink[i] && !ICON_INK_ON_SKIN) {
            if (on) lv_obj_add_flag(s_icon_ink[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_remove_flag(s_icon_ink[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

/* RGB565 -> 0xRRGGBB, for the few places that must hand a colour to LVGL. */
static uint32_t c565_to_888(uint16_t v)
{
    uint32_t r = (v >> 11) & 0x1F, g = (v >> 5) & 0x3F, b = v & 0x1F;
    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);
    return (r << 16) | (g << 8) | b;
}

/* Lit segment colours follow the model: the tile is the glass ink tone and the
 * knocked-out glyph is the glass base sampled from that model's own skin, so a
 * lit P2 icon reads like P2's LCD instead of a generic black box with a white
 * sticker inside.  Called after every skin swap (caller holds the lock). */
static void icons_restyle(void)
{
    uint32_t tile = c565_to_888(GLASS_TONE[DG_LCD_TONE][2]);
    uint32_t ink  = c565_to_888(s_glass_base);
    for (int i = 0; i < TAMA_ICON_MAX; i++) {
        if (!s_icon_bg[i]) continue;
        lv_obj_set_style_bg_color(s_icon_bg[i], lv_color_hex(tile), 0);
        if (s_icon_img[i])
            lv_obj_set_style_image_recolor(s_icon_img[i], lv_color_hex(ink), 0);
    }
}

/* Re-syncs the HUD tag, the face artwork and the NO ROM overlay.  Caller holds
 * the LVGL lock. */
static void ui_rom_state_locked(void)
{
    /* 1. swap in the model's artwork (P1 face when nothing is loaded) */
    if (s_skin_img) {
        int sk = (s_have_rom && s_model) ? s_model->skin : 0;
        if (tama_skin_load(sk) == 0 && tama_skin_dsc()) {
            lv_image_set_src(s_skin_img, tama_skin_dsc());
            /* the matrix area is flat glass: take its exact tint from the
             * artwork (sampled inside the matrix, not the icon bands) */
            s_glass_base = tama_skin_pixel(DG_SKIN_GX + 4, DG_SKIN_GY + 4);
            /* cache the artwork under the matrix so lcd_paint() can draw ink on
             * top of the real glass instead of a flat plate */
            if (s_canvas_bg) {
                for (int y = 0; y < DG_GLASS_H; y++)
                    for (int x = 0; x < DG_GLASS_W; x++)
                        s_canvas_bg[y * s_view_w + x] =
                            tama_skin_pixel(DG_SKIN_GX + x, DG_SKIN_GY + y);
            }
            icons_setup(sk);
            icons_restyle();     /* tile + glyph follow this model's glass */
            s_pic_valid = false;
        }
    }
    if (s_ver_lbl) {
        lv_label_set_text(s_ver_lbl, s_have_rom ? rom_name(s_rom_idx) : "--");
        hud_reflow();
    }
    if (!s_norom_lbl) return;
    if (s_have_rom) {
        lv_obj_add_flag(s_norom_lbl, LV_OBJ_FLAG_HIDDEN);
        if (s_norom_sub) lv_obj_add_flag(s_norom_sub, LV_OBJ_FLAG_HIDDEN);
    } else {
        glass_blank();                       /* no leftover pet behind the text */
        s_icon_stale = true;                 /* bands get re-blitted unlit */
        lv_obj_remove_flag(s_norom_lbl, LV_OBJ_FLAG_HIDDEN);
        if (s_norom_sub) lv_obj_remove_flag(s_norom_sub, LV_OBJ_FLAG_HIDDEN);
    }
}

static void ui_rom_state(void)
{
    if (!bsp_lvgl_lock(100)) return;
    ui_rom_state_locked();
    bsp_lvgl_unlock();
}

static void switch_rom(int idx)
{
    if (idx < 0 || idx >= DG_ROM_SLOTS || idx == s_rom_idx) return;
    save_slot(s_rom_idx);                 /* park the current pet in its slot */
    s_rom_idx = idx;

    if (!s_roms[idx].valid) {             /* erased over USB: nothing to run */
        s_have_rom = false;
        s_rom_ptr = NULL;
        s_rom_len = 0;
        ESP_LOGI(TAG, "ROM -> none (slot %d empty)", idx);
    } else {
        s_have_rom = rom_load(idx);
        if (s_have_rom) {
            save_rom_index(idx);
            bool restored = load_slot(idx);
            /* The time-set assist is only for a ROM that starts from an EMPTY
             * save.  M(0x009) is 0 on this ROM no matter what the pet is doing,
             * so the old "is it still 0?" test fired after every restore too and
             * the firmware pressed A A B A B C B into a perfectly good pet. */
            s_bootassist = restored ? 0xFF : 0;
            s_bootassist_down = false;
            s_bootassist_armed = false;
            s_rom_ready_us = esp_timer_get_time();
            ESP_LOGI(TAG, "ROM -> %s (%u bytes)%s", rom_name(idx), (unsigned)s_rom_len,
                     restored ? ", save restored" : ", empty save");
        } else {
            ESP_LOGE(TAG, "ROM -> %s: image unreadable, showing NO ROM", rom_name(idx));
        }
    }
    s_pic_valid = false;
    s_icon_state = 0xFF;
    s_icon_stale = true;
    ui_rom_state();
}

// ---- main loop ----------------------------------------------------------
/* Reads one 20 ms block at a time and only records events: the actual pulse
 * into the core is fired from the frame loop, because dg_set_button() must
 * not race dg_step().  bsp_audio_read() blocks until the block is full, so
 * this task sleeps ~20 ms per iteration and costs no CPU. */
static void knock_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (bsp_audio_read(s_tap_pcm, sizeof s_tap_pcm) != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(100));   /* codec asleep or gone */
            continue;
        }
        int peak = 0;
        int loud = 0;                       /* samples above 400: width test */
        for (size_t i = 0; i < KNOCK_BLOCK_SAMPLES; i++) {
            int v = s_tap_pcm[i];
            if (v < 0) v = -v;
            if (v > peak) peak = v;
            if (v > 400) loud++;
        }
        s_knock_peak = peak;
        s_knock_blocks++;
        /* Track the floor downwards only.  The old guard (`peak < floor*2`)
         * also let a block just above the floor push it UP: floor 76 climbed
         * 76 -> 99 -> 105 -> 131 -> 152 over 25 s of near-silence and slowly
         * ate the headroom the 3x test depends on. */
        if (peak < s_knock_floor) {
            int f = s_knock_floor + (peak - s_knock_floor) / 16;
            if (f < 40) f = 40;
            s_knock_floor = f;
        }
        int64_t now = esp_timer_get_time();
        /* A knock and the toy's own beeper share one codec: the speaker is
         * 3 cm from the mic, so a sound effect lands at knock level.  Drop
         * every block that overlaps audio output, otherwise the ROM's own
         * sound re-triggers the "tap" and presses A on its own. */
        if (now < s_audio_busy_us) {
            s_knock_self++;
            continue;
        }
        /* Width test: a knuckle on the shell rings for ~5 ms, which is 30..60
         * samples of the 320 in a block.  A single ADC spike or a key click
         * only trips one or two samples, and those used to fire the event
         * (KNOCK read fire=18 over 12 s of silence).  Three loud samples is
         * already above a lone transient and sits far under a real knock --
         * the measured knock peaked at 920 while room tone measures 125. */
        if (peak >= s_knock_min && peak >= s_knock_floor * 3 && loud >= 3 &&
            now - s_knock_last_us >= KNOCK_DEBOUNCE_US) {
            s_knock_last_us = now;
            if (s_knock_evt < 4) s_knock_evt++;
            ev_add("TAP peak=%d loud=%d", peak, loud);
            con_printf("KTAP peak=%d floor=%d loud=%d\n", peak, s_knock_floor, loud);
            fflush(stdout);
        }
    }
}

static void audio_task(void *arg)
{
    (void)arg;
    audio_block_t b;
    for (;;) {
        if (xQueueReceive(s_audio_q, &b, portMAX_DELAY) == pdTRUE) {
            int peak = 0;
            for (size_t i = 0; i < sizeof b.pcm / sizeof b.pcm[0]; i++) {
                int v = b.pcm[i];
                if (v < 0) v = -v;
                if (v > peak) peak = v;
            }
            bsp_audio_write(b.pcm, sizeof(b.pcm));
            /* Only a block that actually makes noise can deafen the mic: the
             * queue carries silence every frame (fill_audio() runs even when
             * the ROM is quiet), and muting on those made the detector blind
             * for the whole session -- measured self=273 of 273 blocks. */
            if (peak >= 200) s_audio_busy_us = esp_timer_get_time() + 30000;
        }
    }
}

static void fill_audio(audio_block_t *b)
{
    double f = dg_sound_freq();
    double amp = dg_sound_amp();
    s_snd_frames++;
    s_snd_last_f = (uint32_t)f;
    if ((uint32_t)(amp * 100.0) > s_snd_max_amp) s_snd_max_amp = (uint32_t)(amp * 100.0);
    if (f >= 20.0 && amp > 0.0) {
        s_snd_on_frames++;
        if ((uint32_t)f > s_snd_peak_f) s_snd_peak_f = (uint32_t)f;
    }
    if (f < 20.0 || amp <= 0.0) {
        memset(b->pcm, 0, sizeof(b->pcm));
        return;
    }
    /* Fixed point phase: the C3 has no FPU and 320 double adds per frame cost
     * more than the emulated tick budget (the core was converted to int32 for
     * the same reason).  Nyquist clamp keeps one cycle under 2^32 units. */
    if (f > (double)AUDIO_HZ * 0.5) f = (double)AUDIO_HZ * 0.5;
    if (amp > 1.0) amp = 1.0;
    const uint32_t step = (uint32_t)((f / (double)AUDIO_HZ) * 4294967296.0);
    const int16_t level = (int16_t)(9000.0 * amp);
    for (int i = 0; i < AUDIO_SAMPLES; i++) {
        s_phase_q32 += step;
        b->pcm[i] = ((s_phase_q32 >> 31) == 0) ? level : (int16_t)(-level);
    }
}

/* ---- frame budget probe --------------------------------------------------
 * The counters themselves live with the other console-visible state (s_pf_*
 * near the top); the loop below only accumulates them. */
static void dg_task(void *arg)
{
    (void)arg;
    s_dg_task_handle = xTaskGetCurrentTaskHandle();
    ESP_LOGI(TAG, "task entered, free heap=%u", (unsigned)esp_get_free_heap_size());
    if (!s_have_rom) {
        ESP_LOGW(TAG, "no ROM in the 'roms' partition: glass shows NO ROM until one is uploaded");
    } else {
        int64_t t0 = esp_timer_get_time();
        uint32_t tick_target = dg_osc1_ticks() + TICKS_PER_FRAME;
        int guard = 0;
        while ((int32_t)(dg_osc1_ticks() - tick_target) < 0 && guard++ < STEP_GUARD) {
            dg_step();
        }
        ESP_LOGI(TAG, "first frame (%d ticks, fastmode=%d) took %lld us",
                 TICKS_PER_FRAME, dg_cpu_fast_mode(), (long long)(esp_timer_get_time() - t0));
        t0 = esp_timer_get_time();
        if (bsp_lvgl_lock(100)) { (void)render_lcd(); bsp_lvgl_unlock(); }
        ESP_LOGI(TAG, "first render took %lld us", (long long)(esp_timer_get_time() - t0));
        for (int r = 0; r < DG_LCD_H; r++) {
            char line[DG_LCD_W + 1];
            for (int c = 0; c < DG_LCD_W; c++) line[c] = s_last_pic[r][c] ? '#' : '.';
            line[DG_LCD_W] = 0;
            ESP_LOGI(TAG, "lcd %s", line);
        }
    }
    TickType_t next = xTaskGetTickCount();
    for (;;) {
        const int64_t pf_t0 = esp_timer_get_time();
        /* Keys are consumed BEFORE the emulator runs.  The old order ran the
         * whole frame worth of dg_step() first and only then wrote the key into
         * K0, so every press waited one extra frame (20 ms) before the ROM could
         * see it.  Moving the block up makes a press land in the same frame. */
        /* Forward keys. The ROM samples K0 at ~2 Hz and needs the key held for
         * at least ~120 ms (measured), so a release that arrives sooner is
         * deferred: the emulated key stays down until KEY_MIN_HOLD_US has
         * passed. Everything else -- what A/B/C do, when the icon row is
         * active, which icon is highlighted -- is decided by the ROM. */
        dg_key_ev_t e;
        while (xQueueReceive(s_key_q, &e, 0) == pdTRUE) {
            int64_t now_us = esp_timer_get_time();
            s_last_key_us = now_us;

            /* A dark screen swallows the key that wakes it -- both edges.
             * Only the press was dropped before, so the release came through
             * with a stale s_ok_press_us and "held" looked like 1.2 s+; a short
             * tap on OK therefore woke the screen AND opened the settings. */
            if (s_screen_off) {
                if (e.down) {
                    screen_set(false);
                    s_wake_mask = e.mask;
                }
                continue;
            }
            if (s_wake_mask) {
                if (e.mask == s_wake_mask) {
                    if (!e.down) s_wake_mask = 0;
                    continue;
                }
                s_wake_mask = 0;         /* another key arrived first */
            }

            /* OK: hold it in the game to open the menu (the hold fires from the
             * periodic check below, not from the release); inside the menu a
             * press closes it again (see menu_key: A next row, B change value,
             * C close). */
            if (e.mask == 1) {
                if (e.down) {
                    s_ok_down = true;
                    s_ok_armed = true;
                    s_ok_held_consumed = false;
                    s_ok_press_us = now_us;
                } else {
                    int64_t held = now_us - s_ok_press_us;
                    s_ok_down = false;
                    bool consumed = s_ok_held_consumed;
                    bool armed = s_ok_armed;
                    s_ok_armed = false;
                    s_ok_held_consumed = false;
                    if (consumed) continue;  /* this hold already opened the menu */
                    if (!armed) continue;    /* release of a press nobody timed */
                    /* fallback: if the loop never got a chance to see the hold
                     * expire, still honour a long hold on release */
                    if (!s_menu_open && held >= MENU_HOLD_US) {
                        rom_key(1, 0);
                        s_key_pending = 0;
                        menu_set_open(true);
                        continue;
                    }
                    if (s_menu_open) {
                        menu_key(1, false);
                        continue;
                    }
                }
            }

            if (s_menu_open) {
                if (e.mask != 1) {
                    if (e.down) {
                        menu_key(e.mask, false);
                        s_menu_key_mask = e.mask;
                        s_menu_key_us = now_us;
                        s_menu_rep_us = now_us;
                    } else if (s_menu_key_mask == e.mask) {
                        s_menu_key_mask = 0;      /* released: stop repeating */
                    }
                }
                s_key_pending = 0;
                continue;
            }

            /* B toggles clock <-> pet: track the screen, the long-A gate keys
             * off it (inside the menu B is "change value" and must not flip). */
            if (e.down && e.mask == 2 && !s_menu_open) {
                s_clock_hint_us = now_us;
                s_clock_mode = !s_clock_mode;
            }
            /* Long A -> A+C, armed on every model; the gate lives in the frame
             * loop (clock hint / static picture), see below. */
            if (e.down && e.mask == 4 && s_have_rom) {
                s_a_armed = true;
                s_a_press_us = now_us;
                s_a_vram_hash = vram_hash();
                s_a_vram_seen = true;
                s_a_holdback = true;
            }
            if (e.down) {
                /* A new press supersedes any deferred release: if it is a
                 * different key, let the old one go now; if it is the same
                 * key, the press simply continues. */
                if (s_key_pending && s_key_pending != e.mask) {
                    rom_key(s_key_pending, 0);
                }
                s_key_pending = 0;
                s_key_release_at = 0;
                /* A press is withheld from the ROM on every screen: the ROM
                 * answers a held A (icon select), which both steals the gesture
                 * and leaves the chord landing on a moved-on screen.  A tap is
                 * replayed on release, a hold becomes A+C.  B/C are untouched. */
                if (e.mask == 4) {
                    s_a_holdback = true;
                    s_a_deferred = true;
                    s_a_tapped = false;
                    s_key_mask = 0;
                    s_key_down_us = now_us;
                } else {
                    rom_key(e.mask, 1);
                    s_key_mask = e.mask;
                    s_key_down_us = now_us;
                }
            } else {
                int64_t earliest = (e.mask == s_key_mask)
                                 ? s_key_down_us + KEY_MIN_HOLD_US : 0;
                if (e.mask == 4) s_a_armed = false;   /* released before the chord */
                if (e.mask == 4 && s_a_deferred) {
                    /* swallowed press coming back up: if no click has been handed
                     * over yet this was a tap, so replay it now */
                    int64_t held = now_us - s_a_press_us;
                    s_a_deferred = false;
                    s_a_holdback = false;
                    if (!s_a_tapped && held < AC_HOLD_US) {
                        dg_set_button(4, 1);
                        s_inj_mask = 4;
                        s_inj_until_us = now_us + A_TAP_PULSE_US;
                    }
                    s_a_tapped = false;
                } else if (now_us >= earliest) {
                    rom_key(e.mask, 0);
                } else {
                    s_key_pending = e.mask;
                    s_key_release_at = earliest;
                }
            }
        }
        if (s_key_pending && esp_timer_get_time() >= s_key_release_at) {
            rom_key(s_key_pending, 0);
            s_key_pending = 0;
            s_key_release_at = 0;
        }
        /* release a console-injected key once its hold time is up */
        if (s_inj_mask && esp_timer_get_time() >= s_inj_until_us) {
            if (s_have_rom) dg_set_button((uint8_t)s_inj_mask, 0);
            s_inj_mask = 0;
        }

        /* A detected knock becomes the short A-line pulse the real sound sensor
         * would produce.  It stands down while the firmware already owns that
         * line -- the A holdback, the replayed tap, the A+C chord and the
         * console/DRIVE pulses all write the whole K0 mask, so mixing a knock
         * into any of them would release somebody else's press. */
        /* Firmware-side predator clock: the ROM's own trigger never fires,
         * so the port raises the event itself.  ? box lights, first knock
         * retires it, and the ROM still gets its pedal burst in case the
         * real loop becomes reachable later. */
        if (s_have_rom && s_pred_period_us > 0) {
            const int64_t now = esp_timer_get_time();
            /* The clock must keep running while the backlight is off: the old
             * version only armed itself on a lit screen, so an idle unit that
             * blanked before the period elapsed never armed at all and the ?
             * box never lit.  Arm on load, then count wall time; only the
             * raise itself waits for a screen the player can see. */
            if (!s_pred_next_us) {
                /* First visit comes early so a freshly flashed unit shows the
                 * gameplay within half a minute; PRED n then paces it. */
                const int64_t first = (s_pred_period_us > 30000000LL)
                                          ? 30000000LL : s_pred_period_us;
                s_pred_next_us = now + first;
            }
            else if (!s_pred_on && now >= s_pred_next_us) {
                /* The predator must never interrupt the egg.  RAM[0x5D] is the
                 * sprite the ROM is drawing: 0 = egg (and the tombstone), 1+
                 * = a live pet.  RAM[0x09] cannot be used for this -- it is the
                 * event/mode byte and reads 0 both on the egg and on an idle
                 * live pet (measured on hardware).  A rejected visit retries
                 * soon instead of burning a whole period. */
                if (!s_menu_open && !s_screen_off && dg_ram(0x5D) != 0) {
                    s_pred_on = 1;
                    s_pred_events++;
                    /* Ask the ROM for its own event 3 (0x031B): it paints the
                     * predator and sits in its wait loop until A/B.  Writing
                     * 0x5C is the same hand-off the ROM's own 0x0FEF uses, so
                     * the picture and the wait are native; only the trigger is
                     * ours.  Skipped when the byte already carries an event. */
                    /* Sensor discipline: the firmware may not queue the ROM's
                     * event for it.  0x5C is left to the ROM's own scheduler;
                     * the encounter is timed by the ROM, not by PRED. */
                    ev_add("PRED 5D=%X 5C=%X (observe only)", dg_ram(0x5D), dg_ram(0x5C));
                    s_pred_next_us = now + s_pred_period_us;
                } else {
                    s_pred_next_us = now + 30000000LL;   /* egg: look again soon */
                }
            }
        }
        /* ? box === LCD segment 4 === VRAM[22] bit0 (ICON_SEG above).  The
         * previous test sampled VRAM[137] bit0, which is the status icon
         * segment, not the alert box -- so the gate almost never matched and
         * the ROM was never handed a key.
         * Sampled every loop turn rather than only when a knock is queued:
         * the ROM repaints that segment each frame and it drops for the odd
         * frame, so the 3-sample history has to span real frames. */
        {
            /* Both values below were computed every frame and never read: the
             * ?-box history (s_qbox_hist) had no consumer left after the knock
             * gate moved to RAM[0x209], and ev3_wait was thrown away by the
             * `(void)` right underneath.  Dropping the block also removes one
             * 169-byte dg_vram() copy per frame. */
        }
        if (s_knock_evt) {
            const bool ev3_wait = (dg_ram(MOR_EVENT_BYTE) == MOR_EVENT_WAIT);
            /* 0x031B parks in 0x0327..0x0332 and is the only path that reaches
             * 0x03CC: 0x032A callz 0018 reads K0, 0x032B fan B,0x6, 0x032D jp
             * nz,03CC.  The key press is the player's.  A knock that arrives on
             * any other screen is simply not read by the ROM -- exactly what a
             * real sound sensor does when nobody is playing the pedal game. */
            const bool a_busy = s_a_deferred || s_ac_active || s_inj_mask == 4 ||
                                s_key_mask == 4 || s_key_pending == 4 ||
                                s_drive_step >= 0 || dg_tap_active();
            if (!s_have_rom || s_screen_off || s_menu_open) {
                s_knock_evt = 0;               /* nobody is playing */
            } else if (a_busy) {
                s_knock_evt--;
                s_knock_drop++;
            } else {
                s_knock_evt--;
                s_knock_fire++;
                ev_add("KNOCK 5D=%X 209=%X 80=%X ev3=%d",
                       dg_ram(0x5D), dg_ram(MOR_EVENT_BYTE), dg_ram(0x80),
                       ev3_wait ? 1 : 0);
                /* The knock is nothing but an edge train on K0 bit3: no key,
                 * no RAM write, no event queue.  0x0A44 samples that line 256
                 * times inside one 0x03CC round (~410 ms of ROM time) and
                 * passes only at 112+ rising edges, so the line has to stay
                 * saturated for a whole sampling window.  One detected knock
                 * therefore holds mode 2 for KNOCK_JIT_US. */
                /* Angel / Umino only read bit3 while an event is running:
                 * both dispatch tables test RAM[0x209] first (Angel 0x0E89,
                 * 0C83; the sampler itself sits behind 0x0E8D).  Driving the
                 * line outside an event does nothing except flip the "no key
                 * held" tests, so those two shells get an extra gate on the
                 * event byte.  Morino keeps the unconditional path it was
                 * verified with (15 rounds on hardware). */
                const bool ev_live = (dg_ram(0x209) != 0);
                if (s_knock_gate && (s_knock_gate_model == 4 || ev_live)) {
                    s_knock_jit_until_us = esp_timer_get_time() + KNOCK_JIT_US;
                    if (s_knock_jit_state != s_knock_knock_mode) {
                        dg_knock_jitter(s_knock_knock_mode);
                        s_knock_jit_state = s_knock_knock_mode;
                    }
                    con_printf("KJIT knock -> mode%d %lldms 209=%X 80=%X 5D=%X 5C=%X\n",
                               s_knock_knock_mode, (long long)(KNOCK_JIT_US / 1000),
                               dg_ram(MOR_EVENT_BYTE), dg_ram(0x80),
                               dg_ram(0x5D), dg_ram(0x5C));
                }
            }
        }
        /* Knock over: back to the quiet-room model (or off for ROMs that do
         * not poll bit3 at all). */
        if (s_knock_gate && s_knock_jit_state == s_knock_knock_mode &&
            esp_timer_get_time() >= s_knock_jit_until_us) {
            s_knock_jit_state = s_knock_idle_mode;
            dg_knock_jitter(s_knock_jit_state);
            con_printf("KJIT back to mode%d 80=%X 41=%X\n", s_knock_jit_state,
                       dg_ram(0x80), dg_ram(0x41));
        }

        /* Held A with no click handed over yet: give the ROM the tap at AC_TAP_US
         * so the icon feedback is not lost, then let the chord fire at 1.2 s. */
        if (s_a_armed && s_a_deferred && !s_a_tapped &&
            (esp_timer_get_time() - s_a_press_us) >= AC_TAP_US) {
            s_a_tapped = true;
            lat_note();
            dg_set_button(4, 1);
            s_inj_mask = 4;
            s_inj_until_us = esp_timer_get_time() + A_TAP_PULSE_US;
        }

        /* Long A -> A+C.  Two gates, either one suffices:
         *   1) a B press in the last CLOCK_HINT_US -- B is the clock/pet toggle,
         *      so the user is (or just was) looking at the clock.  Measured on
         *      hardware: the clock face animates, so gate 2 alone never fires
         *      there, and that is exactly the screen this chord is for.
         *   2) the matrix has not moved since A went down -- covers the pet/egg
         *      screens that ignore A entirely.
         * Everywhere else A stays a plain key.
         *
         * Regression note: rc5 shipped without these two tests (the hash was
         * taken but never compared), so a 1.2 s A hold injected A+C on *every*
         * screen, including the pet screen where the ROM answers A with the
         * icon cursor.  Restored here; s_a_vram_hash/s_a_vram_seen were dead. */
        const bool a_held = s_a_armed &&
                            (esp_timer_get_time() - s_a_press_us) >= AC_HOLD_US;
        /* A long A hold always fires A+C.  On a live pet screen A+C is the
         * ROM's buzzer mute, which used to look like "this model has no sound".
         * That is acceptable now that every injection raises the toast naming
         * both meanings -- a second hold undoes the mute. */
        if (a_held && !s_menu_open && !s_screen_off && s_have_rom) {
            s_a_armed = false;
            s_a_deferred = false;
            s_a_holdback = false;
            s_a_tapped = false;
            s_clock_mode = false;              /* one chord per visit to the clock */
            rom_key(4, 0);                     /* drop the A edge first */
            s_key_pending = 0;
            s_key_release_at = 0;
            /* The physical release must not reach the ROM afterwards: it would
             * be a second A edge, and on P1 that cancels the time-set screen the
             * chord just opened (measured: the screen fell back to the pet). */
            s_key_mask = 0;
            ac_inject(AC_UI_MS);               /* the chord, with the usual release */
        }
        /* Let go as soon as the ROM reacts, instead of pinning A+C for the whole
         * window; the deadline stays as the fallback for "the ROM ignored us".
         * The reaction is the matrix changing: there is no screen byte to ask
         * (see HANDOFF 5.5), and a hash is the same evidence the chord gate uses.
         *
         * But the tombstone keeps blitting the same picture every 330 ms, so a
         * hash change on its own is not proof: the redraw lands ~131 ms before
         * the reset check, and releasing on it means the ROM never sees 0x5 at
         * 0x03A8.  Hold past two full cycles before believing the picture. */
        if (s_ac_active) {
            uint32_t h_now = s_have_rom ? vram_hash() : s_ac_vram_base;
            int64_t held_us = esp_timer_get_time() - s_ac_start_us;
            bool landed = (held_us >= AC_MIN_HOLD_US) && (h_now != s_ac_vram_base);
            if (landed || esp_timer_get_time() >= s_ac_until_us) {
                int64_t started = s_ac_start_us;
                s_ac_last_ms = (int32_t)((esp_timer_get_time() - started) / 1000);
                dg_set_button(5, 0);
                s_ac_active = false;
                ESP_LOGI(TAG, "A+C released (%s, vram %08lx->%08lx, held %ld ms)",
                         landed ? "picture changed" : "deadline",
                         (unsigned long)s_ac_vram_base, (unsigned long)h_now,
                         (long)s_ac_last_ms);
            }
        }

        /* Hold OK in the game for MENU_HOLD_US -> open the settings right away,
         * while the finger is still on the key.  The ROM had the C press
         * forwarded already, so let it go now: that is what the old
         * "release-opens" path did too. */
        if (s_ok_down && s_ok_armed && !s_menu_open && !s_screen_off &&
            (esp_timer_get_time() - s_ok_press_us) >= MENU_HOLD_US) {
            s_ok_armed = false;
            s_ok_held_consumed = true;
            rom_key(1, 0);
            s_key_pending = 0;
            s_key_release_at = 0;
            menu_set_open(true);
        }

        /* Held A / B inside the menu repeats: 400 ms before the first repeat,
         * then every 90 ms.  Menu repeats never run the destructive rows (see
         * menu_key), so holding B cannot wipe a save or boot slot after slot. */
        if (s_menu_open && s_menu_key_mask) {
            int64_t now_us = esp_timer_get_time();
            if (now_us - s_menu_key_us >= MENU_REPEAT_DELAY_US &&
                now_us - s_menu_rep_us >= MENU_REPEAT_US) {
                s_menu_rep_us = now_us;
                menu_key(s_menu_key_mask, true);
            }
        }

        const int64_t pf_step0 = esp_timer_get_time();
        if (s_have_rom) {
            /* ROM time follows the WALL CLOCK, not the frame count: "+655 ticks
             * per frame" truncated 655.36 and let the step loop overshoot by a
             * few ticks, which together ran the clock 0.9 % fast on hardware
             * (62 game seconds in 61.45 s of wall time).  Counting from the
             * previous frame keeps the fraction exact and cannot accumulate a
             * backlog, because the target is always "now + this frame's share". */
            const int64_t now_us = esp_timer_get_time();
            if (!s_pace_last_us) s_pace_last_us = now_us;
            int64_t dt_us = now_us - s_pace_last_us;
            s_pace_last_us = now_us;
            if (dt_us > 200000) dt_us = 200000;    /* a stall (SKIP/flash): skip it */
            if (dt_us < 0) dt_us = 0;
            s_pace_frac += dt_us * (int64_t)OSC1_HZ;
            int64_t ticks64 = s_pace_frac / 1000000;
            s_pace_frac -= ticks64 * 1000000;
            /* The payback below can push the fraction negative; clamp instead of
             * letting a cast to uint32_t wrap into a huge catch-up target. */
            if (ticks64 < 0) ticks64 = 0;
            if (ticks64 > 4000) ticks64 = 4000;
            const uint32_t ticks = (uint32_t)ticks64;

            const uint32_t want = dg_osc1_ticks() + ticks;
            int guard = 0;
            while ((int32_t)(dg_osc1_ticks() - want) < 0 && guard++ < STEP_GUARD) {
                dg_step();
            }
            /* The loop can only stop on an instruction boundary, so it overshoots
             * by up to a few ticks (~3 on average = +0.5 % if left alone).  Pay
             * that back out of the fraction instead of letting it ride along. */
            int32_t over = (int32_t)(dg_osc1_ticks() - want);
            if (over > 0 && over < 512) s_pace_frac -= (int64_t)over * 1000000;
            age_tick();          /* hatch detection + age bookkeeping */

            /* QFORCE: re-poke the icon-band control when the '?' box fell dark.
             * Checked a few times per frame at most, and only writes the cell
             * the ROM itself clears, so a normal run never notices it. */
            if (s_qforce && ((++s_qforce_tick & 15u) == 0u)) {
                if (dg_vram_len() > 137 && !(dg_vram()[137] & 1)) dg_ram_write(0x5C, 3);
            }
        }
        const int64_t pf_sim = esp_timer_get_time();

        /* The console stays readable while the panel is open: closing it here
         * meant that "MENU" (open the panel) locked the port out, so the next
         * command -- the one that picks a row -- was never read, the USB FIFO
         * filled up and the host's write blocked.  Every command does its own
         * gating instead. */
        {
            /* fgetc() on an idle USB-Serial-JTAG costs ~150 us per call even
             * when there is nothing to read.  Poll every frame while data is
             * flowing (ROMIN needs the throughput) and only every 5th frame
             * once the line has gone quiet. */
            static uint32_t con_idle;
            if (con_idle == 0) {
                const int64_t c0 = esp_timer_get_time();
                const int got = console_poll();
                s_pf_con_us += (uint32_t)(esp_timer_get_time() - c0);
                con_idle = (got > 0) ? 0 : 1;
            } else if (++con_idle >= 2) {
                con_idle = 0;
            }
        }
        boot_assist_tick();

        /* idle timeout -> backlight off; any key brings it back */
        if (!s_screen_off && s_auto_sec > 0 &&
            (esp_timer_get_time() - s_last_key_us) >= (int64_t)s_auto_sec * 1000000) {
            ESP_LOGI(TAG, "auto screen off after %us", (unsigned)s_auto_sec);
            screen_set(true);
        }

        /* rolling autosave: the hardware power key cuts power silently.
         * Only the snapshot is taken here; save_task does the flash write, so
         * the frame loop never eats the 35-75 ms commit.  The clock only moves
         * forward when a snapshot was actually handed over: a dropped request
         * (one already in flight, or no worker yet) costs one bracket and one
         * memcpy, which is cheaper than losing the save for a minute. */
        if (s_have_rom && esp_timer_get_time() - s_last_save_us >= SAVE_INTERVAL_US) {
            if (save_snapshot(s_rom_idx)) s_last_save_us = esp_timer_get_time();
        }

        /* Non-blocking RAM watch.  A console command cannot sleep while sampling
         * a ROM counter: dg_step() only runs from this loop, so any vTaskDelay
         * inside console_poll freezes the emulator and the counter stops moving.
         * The watch state is advanced here instead, once per frame. */
        if (s_watch_addr >= 0 && esp_timer_get_time() >= s_watch_next_us) {
            con_printf("W %03X %d %X\n", (unsigned)s_watch_addr, s_watch_n,
                       dg_ram(s_watch_addr));
            fflush(stdout);
            s_watch_n++;
            if (s_watch_n >= s_watch_left) {
                s_watch_addr = -1;
            } else {
                s_watch_next_us = esp_timer_get_time() + (int64_t)s_watch_gap_ms * 1000;
            }
        }

        /* DRIVE state machine: fire the event, then answer it the way a player
         * would (tap A to pick the icon, then knock). */
        if (s_drive_step >= 0 && esp_timer_get_time() >= s_drive_next_us) {
            int64_t now = esp_timer_get_time();
            uint8_t ib = 0;
            if (s_have_rom) icons_sample(&ib);
            switch (s_drive_step) {
                case 0:
                    dg_ram_write(0x5C, (uint8_t)(s_drive_event & 0x0F));
                    con_printf("DRIVE fire %d\n", s_drive_event);
                    fflush(stdout);
                    s_drive_step = 1;
                    s_drive_next_us = now + 150000;
                    break;
                case 1:
                    con_printf("DRIVE before A icons=%02X M004=%X M009=%X\n", ib,
                               dg_ram(0x004), dg_ram(0x009));
                    fflush(stdout);
                    dg_set_button(4, 1);
                    s_drive_step = 2;
                    s_drive_next_us = now + 80000;
                    break;
                case 2:
                    dg_set_button(4, 0);
                    s_drive_step = 3;
                    s_drive_next_us = now + 250000;
                    break;
                case 3:
                    con_printf("DRIVE after A icons=%02X M004=%X M009=%X\n", ib,
                               dg_ram(0x004), dg_ram(0x009));
                    fflush(stdout);
                    dg_set_button(4, 1);
                    s_drive_step = 4;
                    s_drive_next_us = now + 80000;
                    break;
                case 4:
                    dg_set_button(4, 0);
                    s_drive_step = 5;
                    s_drive_next_us = now + 200000;
                    break;
                default:
                    con_printf("DRIVE settle icons=%02X M004=%X M009=%X M211=%X\n",
                               ib, dg_ram(0x004), dg_ram(0x009), dg_ram(0x211));
                    fflush(stdout);
                    s_drive_step = -1;
                    break;
            }
        }

        if (s_audio_q) {
            audio_block_t b;
            if (s_have_rom && !s_screen_off) {
                fill_audio(&b);
            } else {
                memset(&b, 0, sizeof b);       /* silence: nothing is running */
            }
            xQueueSend(s_audio_q, &b, 0);
        }

        /* Sample first, lock second: the picture and the icon bytes are plain
         * RAM reads, so 90 % of frames need no LVGL mutex at all (digimon's
         * audit counted "grab the lock every frame even when nothing moved" as
         * the avoidable half of its render cost).  Only a real change, a due
         * battery poll or a model swap enters the lock. */
        if (s_shot_freeze) {
            /* a shot is streaming: leave the canvas alone so all strips belong
             * to the same frame; the flush hook clears this on the last strip */
            if (esp_timer_get_time() - s_shot_freeze_us > 2000000) {
                s_shot_freeze = false;
                s_shot_left = 0;
            }
        } else {
        bool lcd_dirty = s_have_rom && lcd_sample();
        uint8_t icon_new = 0;
        if (s_have_rom) icons_sample(&icon_new);
        bool icon_dirty = s_have_rom && icon_new != s_icon_bits;
        bool batt_due = esp_timer_get_time() >= s_batt_next_us;
        /* Sample the gauge outside the lock; -2 means "not due, do not touch". */
        const int batt_now = batt_due ? bsp_battery_soc() : -2;

        if (lcd_dirty || icon_dirty || batt_due) {
            if (bsp_lvgl_lock(10)) {
                if (lcd_dirty) { lcd_paint(); s_pf_paint++; }
                if (icon_dirty) icons_apply(icon_new);
                if (batt_due) { hud_set_soc(batt_now); battery_sample_schedule(); }
                bsp_lvgl_unlock();
            } else if (lcd_dirty) {
                /* Lock lost: the shadow is already updated, so make the next
                 * frame repaint instead of silently leaving stale pixels. */
                s_pic_valid = false;
                s_pf_miss++;
            }
        }
        }   /* !s_shot_freeze */
        if (s_ab_until_us && esp_timer_get_time() >= s_ab_until_us) {
            s_ab_until_us = 0;
            dg_set_button(6, 0);
        }
        toast_tick();

        /* If this frame already overran its budget, resync instead of letting
         * the wait below return immediately for every following frame (that
         * degrades into a busy loop and trips the task watchdog).  The delta is
         * signed on purpose: next is a future deadline now, so the unsigned
         * form would look "late" every single frame and pin the loop at 1 ms. */
        {
            TickType_t now_t = xTaskGetTickCount();
            if ((int32_t)(now_t - next) > (int32_t)pdMS_TO_TICKS(FRAME_MS * 2)) {
                next = now_t;
            }
        }
        {
            const uint32_t busy = (uint32_t)(esp_timer_get_time() - pf_t0);
            if (s_pf_last_t0) {
                const uint32_t gap = (uint32_t)(pf_t0 - s_pf_last_t0);
                if (gap > s_pf_gap_max) s_pf_gap_max = gap;
            }
            s_pf_last_t0 = pf_t0;
            s_pf_frames++;
            s_pf_busy_us += busy;
            s_pf_total_us += busy + (uint32_t)(FRAME_MS * 1000);
            if (busy > s_pf_max_us) s_pf_max_us = busy;
            if (busy > (uint32_t)(FRAME_MS * 1000)) s_pf_over++;
            s_pf_sim_us += (uint32_t)(pf_sim - pf_step0);
        }
        /* Wait for the next slot OR for a key, whichever comes first.  A key
         * only wakes the loop early: the frame cadence itself is unchanged
         * (next += FRAME_MS every pass), so ROM time is still driven by the
         * wall clock and the emulator cannot run faster than 50 Hz on average.
         * This is what turns the old 0-20 ms "wait for the next frame" into a
         * sub-millisecond hand-off. */
        {
            TickType_t now_t = xTaskGetTickCount();
            TickType_t remain = (next > now_t) ? (TickType_t)(next - now_t) : 1;
            (void)ulTaskNotifyTake(pdTRUE, remain);
            next += pdMS_TO_TICKS(FRAME_MS);
        }

        if (++s_frames % 250 == 0) {          /* every 5 s at 50 fps */
            if (s_have_rom) {
                ESP_LOGI(TAG, "alive frame=%u pc=%u instr=%u",
                         s_frames, dg_pc(), dg_instr_count());
            } else {
                ESP_LOGI(TAG, "alive frame=%u (no rom)", s_frames);
            }
#ifdef DG_SIM_UART0_INPUT
            {
                uint32_t free_now = heap_caps_get_free_size(MALLOC_CAP_8BIT);
                if (free_now < s_diag_heap_min) s_diag_heap_min = free_now;
                esp_rom_printf("DIAG frame=%u redraw=%u avg_us=%u max_us=%u "
                               "free=%u largest=%u minfree=%u\n",
                               (unsigned)s_frames, (unsigned)s_diag_redraws,
                               (unsigned)(s_diag_redraws ? s_diag_render_us / s_diag_redraws : 0),
                               (unsigned)s_diag_render_max,
                               (unsigned)free_now,
                               (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                               (unsigned)s_diag_heap_min);
            }
#endif
        }
    }
}

esp_err_t digimon_app_start(void)
{
    ESP_LOGI(TAG, "tama-passport %s (slots=%d)",
             esp_app_get_description()->version, DG_ROM_SLOTS);
    esp_err_t nerr = nvs_flash_init();
    if (nerr == ESP_ERR_NVS_NO_FREE_PAGES || nerr == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nerr = nvs_flash_init();
    }
    if (nerr != ESP_OK) ESP_LOGW(TAG, "nvs init: %s", esp_err_to_name(nerr));

#ifdef DG_SIM_UART0_INPUT
    /* Simulator verification build only: the console arrives on UART0 because
     * the wasm emulator has no USB-Serial-JTAG.  Never in a device build --
     * UART0 TX is the backlight pin. */
    {
        const uart_config_t ucfg = {
            .baud_rate = 115200,
            .data_bits = UART_DATA_8_BITS,
            .parity = UART_PARITY_DISABLE,
            .stop_bits = UART_STOP_BITS_1,
            .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
            .source_clk = UART_SCLK_DEFAULT,
        };
        uart_driver_install(UART_NUM_0, 4096, 0, 0, NULL, 0);
        uart_param_config(UART_NUM_0, &ucfg);
        /* stdio follows the UART: the emulator only forwards UART0, so this is
         * also what makes the firmware's own log lines readable in a simulator
         * run (on the board they go to USB-Serial-JTAG). */
        uart_vfs_dev_use_driver(UART_NUM_0);
        uart_vfs_dev_port_set_rx_line_endings(UART_NUM_0, ESP_LINE_ENDINGS_LF);
        uart_vfs_dev_port_set_tx_line_endings(UART_NUM_0, ESP_LINE_ENDINGS_LF);
    }
#endif

    esp_err_t rerr = dg_rom_store_init();
    if (rerr != ESP_OK) {
        ESP_LOGE(TAG, "rom partition unusable (%s): running with NO ROM", esp_err_to_name(rerr));
    }
    rom_table_load();
    load_saved_rom();
    rom_crc_init();
    load_ui_settings();
    s_last_key_us = esp_timer_get_time();

#ifdef DG_SIM_UART0_INPUT
    esp_rom_printf("DIAG prealloc request=%u free=%u largest=%u\n",
                   (unsigned)(DG_GLASS_W * DG_GLASS_H * sizeof(uint16_t)),
                   (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                   (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
#endif
    s_canvas_buf = heap_caps_malloc(DG_GLASS_W * DG_GLASS_H * sizeof(uint16_t), MALLOC_CAP_8BIT);
    if (!s_canvas_buf) {
        ESP_LOGE(TAG, "no memory for glass canvas (%u bytes)",
                 (unsigned)(DG_GLASS_W * DG_GLASS_H * sizeof(uint16_t)));
        return ESP_ERR_NO_MEM;
    }
    s_canvas_bg = heap_caps_malloc(DG_GLASS_W * DG_GLASS_H * sizeof(uint16_t), MALLOC_CAP_8BIT);
    if (!s_canvas_bg) {
        ESP_LOGW(TAG, "no memory for skin backdrop, falling back to flat glass");
    }
#ifdef DG_SIM_UART0_INPUT
    s_diag_heap_min = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    esp_rom_printf("DIAG alloc canvas=%u pitch=%d glass=%dx%d free=%u largest=%u\n",
                   (unsigned)(DG_GLASS_W * DG_GLASS_H * sizeof(uint16_t)), DG_PITCH,
                   DG_GLASS_W, DG_GLASS_H,
                   (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                   (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
#endif
    for (int i = 0; i < DG_GLASS_W * DG_GLASS_H; i++) {
        s_canvas_buf[i] = s_glass_base;
    }

    s_last_save_us = esp_timer_get_time();
    if (s_rom_idx >= 0) {
        s_have_rom = rom_load(s_rom_idx);
        if (s_have_rom) {
            ESP_LOGI(TAG, "ROM %s (slot %d), %u bytes, %u state bytes",
                     rom_name(s_rom_idx), s_rom_idx, (unsigned)s_rom_len,
                     (unsigned)dg_state_size());
            if (load_slot(s_rom_idx)) {
                s_pic_valid = false;          /* repaint whatever the pet left on screen */
                /* A restored pet must never get the cold-boot key sequence.  On
                 * the P1 the M(0x009) gate happens to be 1 for a live pet, but
                 * the ROM is not obliged to keep that; switch_rom() already
                 * decides from load_slot()'s answer, do the same here. */
                s_bootassist = 0xFF;
                s_bootassist_down = false;
                s_bootassist_armed = false;
            } else {
                s_bootassist = 0;             /* empty save: cold boot, player sets the clock */
                s_bootassist_down = false;
                s_bootassist_armed = false;
                ESP_LOGI(TAG, "no save for %s, starting fresh", rom_name(s_rom_idx));
            }
        } else {
            ESP_LOGE(TAG, "slot %d unreadable, falling back to NO ROM", s_rom_idx);
            s_rom_idx = -1;
        }
    }
    if (!s_have_rom) {
        ESP_LOGW(TAG, "no ROM uploaded: glass shows NO ROM (send ROMIN from the PC tool)");
    }

    s_key_q = xQueueCreate(16, sizeof(dg_key_ev_t));
    if (!s_key_q) return ESP_ERR_NO_MEM;

    esp_err_t err = bsp_button_init(on_button, NULL);
    if (err != ESP_OK) ESP_LOGE(TAG, "button init: %s", esp_err_to_name(err));

    if (bsp_lvgl_lock(1000)) {
        build_ui();               /* also paints NO ROM vs. the HUD tag */
        bsp_lvgl_unlock();
    }
    bsp_display_backlight(s_bright);

    if (bsp_audio_set_format(AUDIO_HZ, 16, 1) == ESP_OK) {
        bsp_audio_set_volume(s_vol);
        s_audio_q = xQueueCreate(3, sizeof(audio_block_t));
        if (s_audio_q) {
            xTaskCreate(audio_task, "dg_audio", 3072, NULL, 4, NULL);
            /* Same codec, RX side: blocked inside bsp_audio_read() ~20 ms per
             * loop, so it costs no CPU.  Below the emulator (5) and the audio
             * feeder (4), above the save worker (2). */
            xTaskCreate(knock_task, "dg_knock", 3072, NULL, 3, NULL);
        }
    } else {
        ESP_LOGW(TAG, "audio unavailable, running silent");
    }

    BaseType_t created = xTaskCreate(dg_task, "digimon", 4096, NULL, 5, NULL);
    /* Priority 2: below the emulator (5) and the audio feeder (4), so it only
     * runs while both are blocked in their own delay.  Creating it before the
     * key queue would leave save_snapshot() without a worker for the first
     * minute, which is exactly when the first autosave wants to fire. */
    s_save_sig = xSemaphoreCreateBinary();
    if (s_save_sig) {
        if (xTaskCreate(save_task, "dg_save", 3072, NULL, 2, NULL) != pdPASS) {
            vSemaphoreDelete(s_save_sig);
            s_save_sig = NULL;
            ESP_LOGW(TAG, "save worker not created: autosave falls back to inline writes");
        }
    }
    ESP_LOGI(TAG, "started, task create=%d free heap=%u",
             (int)created, (unsigned)esp_get_free_heap_size());
    return ESP_OK;
}




























