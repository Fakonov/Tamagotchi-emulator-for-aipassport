/* tama_skin.h -- per-model 320x240 face background, baked into the 'roms'
 * partition at TAMA_SKIN_BASE and mmap'd on demand.  The live 32x16 matrix is
 * drawn on top of it by the canvas, so the skin is pure artwork (shell, bezel,
 * icon bands, decorative patterns) with a flat glass rectangle where the
 * segments go.
 */
#pragma once
#include <stdint.h>
#include "lvgl.h"

#define TAMA_SKIN_W     320
#define TAMA_SKIN_H     240
#define TAMA_SKIN_SIZE  (TAMA_SKIN_W * TAMA_SKIN_H * 2)
#define TAMA_SKIN_MAX   8

/* Maps the skin for model slot 0..7.  Returns 0 on success. */
int tama_skin_load(int index);

/* Descriptor for the currently mapped skin, or NULL when none is mapped. */
const lv_image_dsc_t *tama_skin_dsc(void);

/* RGB565 pixel from the mapped skin (glass base colour), 0x950D when unmapped. */
uint16_t tama_skin_pixel(int x, int y);
