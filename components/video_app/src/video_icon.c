/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "lvgl.h"
#include <stdlib.h>
// Full-bleed artwork: Crystal's shared launcher/switcher mask owns rounding.
// Insetting a square background leaves its corners inside that outer mask.
static uint8_t pixels[48 * 48 * LV_IMG_PX_SIZE_ALPHA_BYTE];
const lv_img_dsc_t crystal_video_icon = {
    .header = {.cf = LV_IMG_CF_TRUE_COLOR_ALPHA, .w = 48, .h = 48},
    .data_size = sizeof(pixels), .data = pixels
};
void crystal_video_icon_prepare(void) {
    static bool ready;
    if (ready) return;
    lv_img_dsc_t image = crystal_video_icon;
    for (int y = 0; y < 48; ++y) for (int x = 0; x < 48; ++x) {
        const bool triangle = x >= 18 && x <= 33 && abs(y - 24) <= (33 - x) * 2 / 3;
        lv_img_buf_set_px_color(&image, x, y, lv_color_hex(triangle ? 0xffffff : 0x087bdb));
        lv_img_buf_set_px_alpha(&image, x, y, 255);
    }
    ready = true;
}
