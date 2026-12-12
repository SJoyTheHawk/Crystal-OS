/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "lvgl.h"
#include <stdlib.h>

#if LV_COLOR_DEPTH != 16 || LV_COLOR_16_SWAP != 0
#error "Crystal OS app icons require RGB565 with LV_COLOR_16_SWAP disabled"
#endif

static uint8_t pixels[72 * 72 * LV_IMG_PX_SIZE_ALPHA_BYTE];

const lv_img_dsc_t bubstal_ops_icon = {
    .header = {
        .cf = LV_IMG_CF_TRUE_COLOR_ALPHA,
        .always_zero = 0,
        .reserved = 0,
        .w = 72,
        .h = 72,
    },
    .data_size = sizeof(pixels),
    .data = pixels,
};

void bubstal_ops_icon_prepare(void)
{
    static bool ready = false;
    if (ready) {
        return;
    }
    lv_img_dsc_t img = bubstal_ops_icon;
    for (int y = 0; y < 72; ++y) {
        for (int x = 0; x < 72; ++x) {
            uint32_t hex = 0x101826;
            // Browser window chrome
            if (y >= 12 && y <= 59 && x >= 10 && x <= 61) {
                const bool border = (x <= 12 || x >= 59 || y <= 14 || y >= 57);
                if (border) {
                    hex = 0x38bdf8;
                } else if (y <= 23) {
                    hex = 0x1e293b;
                    if (y >= 17 && y <= 20) {
                        if (x >= 16 && x <= 19) hex = 0xf87171;
                        else if (x >= 22 && x <= 25) hex = 0xfbbf24;
                        else if (x >= 28 && x <= 31) hex = 0x34d399;
                    }
                } else {
                    hex = 0x0f172a;
                    // Play / stream chevron inside viewport
                    const int cx = x - 30;
                    const int cy = abs(y - 40);
                    if (cx >= 0 && cx <= 14 && cy <= (14 - cx) * 2 / 3) {
                        hex = 0x22d3ee;
                    }
                }
            }
            lv_img_buf_set_px_color(&img, x, y, lv_color_hex(hex));
            lv_img_buf_set_px_alpha(&img, x, y, 255);
        }
    }
    ready = true;
}
