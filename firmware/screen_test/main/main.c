// MR-1 screen test: proves ribbon, 5 V and LCD type are right.
// Pick the panel in menuconfig: Board Support Package(ESP32-P4) > Display > Select LCD type
//   > "Waveshare 7.9inch DSI LCD Display (ESP32-P4 rev 3.x only)"
#include "bsp/esp-bsp.h"
#include "lvgl.h"

void app_main(void)
{
    bsp_display_start();
    bsp_display_backlight_on();

    bsp_display_lock(0);
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);

    // three colour bars: if all three show, every data lane works
    const uint32_t col[] = {0xff4400, 0x2e6b46, 0x3070ff};
    for (int i = 0; i < 3; i++) {
        lv_obj_t *bar = lv_obj_create(scr);
        lv_obj_set_size(bar, lv_pct(30), lv_pct(30));
        lv_obj_align(bar, LV_ALIGN_TOP_LEFT, lv_pct(3 + i * 32), lv_pct(10));
        lv_obj_set_style_bg_color(bar, lv_color_hex(col[i]), 0);
        lv_obj_set_style_border_width(bar, 0, 0);
    }
    lv_obj_t *label = lv_label_create(scr);
    lv_label_set_text(label, "MR-1 screen test");
    lv_obj_set_style_text_color(label, lv_color_hex(0xffffff), 0);
    lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, -20);
    bsp_display_unlock();
}
