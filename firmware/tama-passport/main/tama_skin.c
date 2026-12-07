/* tama_skin.c -- mmap one 320x240 RGB565 face from the 'roms' partition.
 *
 * Layout inside the partition (see tools/mk_full_bin.py):
 *   0x000000 .. 0x03FFFF   8 ROM slots (32 KiB each) -- ROMs
 *   0x4C0000 .. 0x5EBFFF   8 skins (153,600 B each) -- artwork
 * Putting the skins here instead of the app partition keeps the 2 MB app image
 * at ~836 KB and lets a future skin be updated without reflashing the app.
 */
#include "tama_skin.h"

#include <stdbool.h>
#include "esp_partition.h"
#include "esp_log.h"

static const char *TAG = "tama_skin";

#define SKIN_BASE   0x40000u

static const uint8_t *s_ptr;
static esp_partition_mmap_handle_t s_handle;
static bool s_mapped;
static lv_image_dsc_t s_dsc;

int tama_skin_load(int index)
{
    if (index < 0 || index >= TAMA_SKIN_MAX) return -1;

    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "roms");
    if (!part) { ESP_LOGW(TAG, "no roms partition"); return -2; }

    uint32_t off = SKIN_BASE + (uint32_t)index * TAMA_SKIN_SIZE;
    if (off + TAMA_SKIN_SIZE > part->size) {
        ESP_LOGW(TAG, "skin %d outside partition (%u > %u)", index,
                 (unsigned)(off + TAMA_SKIN_SIZE), (unsigned)part->size);
        return -3;
    }

    if (s_mapped) {
        esp_partition_munmap(s_handle);
        s_mapped = false;
        s_ptr = NULL;
    }

    const void *ptr = NULL;
    esp_err_t e = esp_partition_mmap(part, off, TAMA_SKIN_SIZE,
                                     ESP_PARTITION_MMAP_DATA, &ptr, &s_handle);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "skin %d mmap failed: %s", index, esp_err_to_name(e));
        return -4;
    }
    s_ptr = (const uint8_t *)ptr;
    s_mapped = true;

    s_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    s_dsc.header.w = TAMA_SKIN_W;
    s_dsc.header.h = TAMA_SKIN_H;
    s_dsc.header.stride = TAMA_SKIN_W * 2;
    s_dsc.data_size = TAMA_SKIN_SIZE;
    s_dsc.data = s_ptr;
    s_dsc.reserved = NULL;

    ESP_LOGI(TAG, "skin %d @0x%06X (%u B)", index, (unsigned)off, (unsigned)TAMA_SKIN_SIZE);
    return 0;
}

const lv_image_dsc_t *tama_skin_dsc(void)
{
    return s_mapped ? &s_dsc : NULL;
}

uint16_t tama_skin_pixel(int x, int y)
{
    if (!s_mapped || !s_ptr) return 0x950D;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= TAMA_SKIN_W) x = TAMA_SKIN_W - 1;
    if (y >= TAMA_SKIN_H) y = TAMA_SKIN_H - 1;
    const uint16_t *p = (const uint16_t *)s_ptr;
    return p[y * TAMA_SKIN_W + x];
}
