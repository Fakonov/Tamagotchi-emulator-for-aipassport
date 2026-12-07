/* tama_models.h -- the eight E0C6200 Tamagotchi models this firmware carries.
 *
 * The table is keyed by (CRC32, byte length) of the ROM image: the slot header
 * already stores both, so a ROM dropped into any slot identifies itself.
 * P1 / P1J / P2 share the P1 face; the 16 KiB models each bring their own
 * 32x16 seg map (generated from the BrickEmuPy face SVGs) and their own skin
 * (a baked 320x240 background, see tama_skin.h).
 *
 * clock_hz is the ROM's OSC1 crystal: 1.6 MHz for the P1 family, 1.06 MHz for
 * the 16 KiB generation (see the BrickEmuPy .brick files).
 */
#pragma once
#include <stdint.h>
#include "tama_segmaps.h"

typedef struct {
    uint32_t crc;
    uint16_t len;
    const char *name;                 /* <= 11 chars, fits the slot header */
    uint32_t clock_hz;
    const uint16_t (*seg)[TAMA_LCD_W];
    uint8_t skin;                     /* index into the skin blob (0..7) */
} tama_model_t;

static const tama_model_t TAMA_MODELS[] = {
    { 0x5C864CB1u, 12288, "P1",        1600000u, TAMA_SEG_P1,        0 },
    { 0x15647A14u, 12288, "P1J",       1600000u, TAMA_SEG_P1,        1 },
    { 0x9F97539Eu, 12288, "P2",        1600000u, TAMA_SEG_P1,        2 },
    { 0x87BCB59Fu, 16384, "ANGEL",     1060000u, TAMA_SEG_ANGEL,     3 },
    { 0x647EA772u, 16384, "MORINO",    1060000u, TAMA_SEG_MORINO,    4 },
    { 0x85E4BEE9u, 16384, "MOTHRA",    1060000u, TAMA_SEG_MOTHRA,    5 },
    { 0xBAAE4199u, 16384, "UMINO",     1060000u, TAMA_SEG_UMINO,     6 },
    { 0xBBF6B4FEu, 16384, "GENJINTCH", 1060000u, TAMA_SEG_GENJINTCH, 7 },
};
#define TAMA_MODEL_COUNT ((int)(sizeof(TAMA_MODELS) / sizeof(TAMA_MODELS[0])))

/* Last-resort entry for a ROM whose CRC is not in the table (a patched dump,
 * a homebrew image).  P1 face + P1 skin, and the clock follows the length. */
static inline const tama_model_t *tama_model_unknown(uint32_t len)
{
    static const tama_model_t unk12 = { 0u, 0u, "ROM", 1600000u, TAMA_SEG_P1, 0 };
    static const tama_model_t unk16 = { 0u, 0u, "ROM", 1060000u, TAMA_SEG_ANGEL, 3 };
    return (len <= 12288u) ? &unk12 : &unk16;
}

static inline const tama_model_t *tama_model_lookup(uint32_t crc, uint32_t len)
{
    for (int i = 0; i < TAMA_MODEL_COUNT; i++) {
        if (TAMA_MODELS[i].crc == crc && TAMA_MODELS[i].len == (uint16_t)len)
            return &TAMA_MODELS[i];
    }
    return tama_model_unknown(len);
}
