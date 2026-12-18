// MR-1 firmware: draws what the MR-1 plugin sends over USB (MR Link), landscape on the 400 x 1280 panel.
// No plugin, no data: NO SIGNAL. Once a second it prints a status line ("mr1: ..."), which is
// also how the plugin recognises the box. The NANO's USB-C is a CH343 chip on UART0, 2 Mbaud.
// The picture is drawn in 40-row strips in fast internal RAM; the PPA turns each strip
// straight into the hidden panel buffer, which is swapped in at the next refresh.
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_lcd_mipi_dsi.h"
#include "driver/ppa.h"
#include "driver/i2c_master.h"
#include "driver/uart.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "bsp/display.h"
#include "bsp/touch.h"
#include "bsp/esp32_p4_nano.h"
#include "mr/render.h"
#include "mr/wire.h"

#define PW 400    // panel width  (portrait)
#define PH 1280   // panel height
#define ROT PPA_SRM_ROTATION_ANGLE_270   // _90 turns it the other way up
static const char* TAG = "mr1";

// the RTA band centres (the plugin's measuring core defines them on the host side)
const float mr_rta_centres[MR_RTA_BANDS] = {
    20, 25, 31.5f, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630,
    800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000};

#ifndef MR1_DARK_S
#define MR1_DARK_S 300   // NO SIGNAL and no touch this long (seconds): backlight off until a packet or a touch
#endif

// The 7.9" panel's backlight is run by a small controller on the panel board (I2C 0x45), not by the
// board package's brightness call (register 0xAB does nothing on this panel). Off: register 0xAD = 0.
// On: the panel driver's own start-up writes again, so whatever off changed is put back.
static void panel_light(int on)
{
    i2c_master_dev_handle_t mcu = NULL;
    if (i2c_master_bus_add_device(bsp_i2c_get_handle(),
            &(i2c_device_config_t){.scl_speed_hz = 100000, .device_address = 0x45}, &mcu) != ESP_OK) return;
    static const uint8_t wake[][2] = {{0xc0, 1}, {0xc2, 1}, {0xac, 1}, {0xab, 0}, {0xaa, 1}, {0xad, 1}};
    if (on)
        for (int k = 0; k < 6; k++) i2c_master_transmit(mcu, wake[k], 2, 50);
    else
        i2c_master_transmit(mcu, (const uint8_t[]){0xad, 0}, 2, 50);
    i2c_master_bus_rm_device(mcu);
}

static volatile int box_wide;         // WIDE as the plugin last sent it: a tap then picks no window
static volatile int pet_on, pet_full; // Pip shown; on the whole screen (else its left half): touches there stay on the box
static volatile float summon_x, summon_y;   // the middle of those fingers, picture pixels
static volatile float summon;         // the three-finger hold toward Pip, 0..1 (toucher task)
typedef struct { int what, x, y, size; uint32_t ms; } pet_ev_t;   // what: an MR_PET_ touch, -1 show / hide Pip, PET_RAW a finger sample
enum { PET_RAW_DOWN = 100, PET_RAW_UP, UI_TOUCH, PET_SIDE };   // PET_SIDE: a sideways swipe on Pip's part, x = the knob's step   // UI_TOUCH: a gesture for mr_ui_touch, x = event, y = arg
static QueueHandle_t pet_q;           // toucher -> main loop: Pip's touches and the tap controls, applied with the rest of the UI
static volatile int64_t touched_us;   // last touch (toucher task), for the screen-off timer

// apply a packet from the plugin: its screen settings, then the frame
static int apply(mr_ui_t* ui, const mr_wire_ui_t* w, const mr_frame_t* f, float dt)
{
    static int last_reset = -1;
    const uint8_t was[] = {ui->mode[0], ui->mode[1], ui->sel, ui->wide, ui->target, ui->tune_ref, ui->hold, ui->scope_span, ui->scope_zoom};
    ui->mode[0] = w->mode[0] % MR_MODE_COUNT;
    ui->mode[1] = w->mode[1] % MR_MODE_COUNT;
    ui->sel = w->sel & 1;
    ui->wide = w->wide & 1;
    box_wide = ui->wide;
    ui->target = (w->target & 15) % MR_TARGET_COUNT;
    ui->tune_ref = (w->target >> 4) % MR_TUNE_REFS;
    ui->hold = w->hold & 1;
    ui->scope_span = (w->scope & 15) % MR_SCOPE_SPANS;
    ui->scope_zoom = (w->scope >> 4) % MR_SCOPE_ZOOMS;
    mr_pet_clock(&ui->pet, w->unix_s);   // the box has no clock: the plugin's is Pip's
    const uint8_t now[] = {ui->mode[0], ui->mode[1], ui->sel, ui->wide, ui->target, ui->tune_ref, ui->hold, ui->scope_span, ui->scope_zoom};
    if (memcmp(was, now, sizeof now)) ui->quiet_s = 0;   // a setting changed on the plugin: full brightness again
    if (last_reset >= 0 && w->reset_count != last_reset) {   // RESET on the plugin: start the history over
        ui->hist_pos = ui->hist_fill = 0;
        ui->pk_hold[0] = ui->pk_hold[1] = MR_DB_NONE;
    }
    last_reset = w->reset_count;
    return mr_ui_tick(ui, f, dt);
}

#define SH 40                                   // strip height (rows); MR_H must be a multiple
static esp_lcd_panel_handle_t panel;
static ppa_client_handle_t ppa;
static ppa_srm_oper_config_t op;
static uint16_t* strip[2];
static void* fbs[2];
static QueueHandle_t free_q, ready_q;
static SemaphoreHandle_t vsync;
static volatile int64_t t_ppa;
static volatile int shown;
static int top_left;                            // 1: the PPA puts landscape row 0 at portrait column 0

typedef struct { int idx, y0; } job_t;

static bool IRAM_ATTR on_refresh(esp_lcd_panel_handle_t p, esp_lcd_dpi_panel_event_data_t* e, void* arg)
{
    BaseType_t woke = pdFALSE;
    xSemaphoreGiveFromISR(vsync, &woke);
    return woke == pdTRUE;
}

// Turn a tiny picture once to learn where the PPA puts landscape row 0 for ROT.
static void probe_rotation(void)
{
    enum { W = 16, H = 8 };
    uint16_t* in = heap_caps_aligned_calloc(64, 1, 256 * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    uint16_t* out = heap_caps_aligned_calloc(64, 1, 256 * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    in[0] = 0xFFFF;                              // marker at landscape (0, 0)
    ppa_srm_oper_config_t t = {
        .in = {.buffer = in, .pic_w = W, .pic_h = H, .block_w = W, .block_h = H, .srm_cm = PPA_SRM_COLOR_MODE_RGB565},
        .out = {.buffer = out, .buffer_size = 256 * 2, .pic_w = H, .pic_h = W, .srm_cm = PPA_SRM_COLOR_MODE_RGB565},
        .rotation_angle = ROT, .scale_x = 1, .scale_y = 1, .mode = PPA_TRANS_MODE_BLOCKING,
    };
    ESP_ERROR_CHECK(ppa_do_scale_rotate_mirror(ppa, &t));
    int at = -1;
    for (int k = 0; k < W * H; k++) if (out[k] == 0xFFFF) at = k;
    assert(at >= 0);
    top_left = at % H == 0;                       // marker landed in portrait column 0
    ESP_LOGI(TAG, "PPA rotation probe: marker at column %d row %d", at % H, at / H);
    heap_caps_free(in);
    heap_caps_free(out);
}

static void presenter(void* arg)
{
    int back = 1;
    job_t j;
    for (;;) {
        xQueueReceive(ready_q, &j, portMAX_DELAY);
        int64_t a = esp_timer_get_time();
        op.in.buffer = strip[j.idx];
        op.out.buffer = fbs[back];
        op.out.block_offset_x = top_left ? j.y0 : MR_H - SH - j.y0;
        ESP_ERROR_CHECK(ppa_do_scale_rotate_mirror(ppa, &op));
        t_ppa += esp_timer_get_time() - a;
        xQueueSend(free_q, &j.idx, portMAX_DELAY);    // strip can be drawn again
        if (j.y0 + SH < MR_H) continue;
        xSemaphoreTake(vsync, 0);                     // forget an old refresh
        esp_lcd_panel_draw_bitmap(panel, 0, 0, PW, PH, fbs[back]);   // own buffer: swaps it in, no copy
        xSemaphoreTake(vsync, portMAX_DELAY);         // the old buffer is off screen now
        back ^= 1;
        shown++;
    }
}

// GT911 on the screen's I2C (GPIO7/8 through the DSI cable). Gestures (mr_touch_feed) go to the
// plugin as text lines, "mr1 ui: <event> <arg>"; the plugin applies them and sends the new settings back.
// The chip reports 0..4095 on both axes, x running right-to-left along the picture and y
// bottom-to-top (four corner taps, 5 Dec).
static int touch_x = -1, touch_y = -1;   // last press, picture pixels (toucher task only)

static void toucher(void* arg)
{
    esp_lcd_touch_handle_t tp = arg;
    esp_lcd_touch_point_data_t pt[5];
    static mr_touch_t g;
    printf("touch: polling\n");
    for (;;) {
        uint8_t n = 0;
        const esp_err_t r = esp_lcd_touch_read_data(tp);
        static int errs;
        if (r == ESP_OK) esp_lcd_touch_get_data(tp, pt, &n, 5);
        else if (errs++ < 3) printf("touch: read failed: %s\n", esp_err_to_name(r));
        const uint32_t ms = (uint32_t)(esp_timer_get_time() / 1000);
        if (n) {
            touched_us = esp_timer_get_time();
            touch_x = (4095 - pt[0].x) * (MR_W - 1) / 4095;
            touch_y = (4095 - pt[0].y) * (MR_H - 1) / 4095;
        }
        // every sample of a finger that lands on Pip's part goes to Pip too: stroking (petting) or hitting
        static int raw;
        if (n && !g.down) raw = pet_on && (pet_full || touch_x < MR_W / 2);
        if (raw && (n || g.down)) {
            pet_ev_t pe = {n ? PET_RAW_DOWN : PET_RAW_UP, touch_x, touch_y, n ? pt[0].strength : 0, ms};
            xQueueSend(pet_q, &pe, 0);
        }
        mr_touch_ev_t ev[3];
        // a gesture that starts on Pip is Pip's: taps there always count (so WIDE off), and it never reaches the plugin
        const int pip = pet_on && g.down && (pet_full || g.x0 < MR_W / 2);
        const int k = mr_touch_feed(&g, ms, n, touch_x, touch_y, pip ? 0 : box_wide, ev);
        const float charge = mr_touch_charge(&g, ms);
        if (charge > 0) {   // kept after it ends: the burst is there too
            float sx = 0, sy = 0;
            for (int i = 0; i < n; i++) sx += pt[i].x, sy += pt[i].y;
            summon_x = (4095 - sx / n) * (MR_W - 1) / 4095;
            summon_y = (4095 - sy / n) * (MR_H - 1) / 4095;
        }
        summon = charge;
        for (int i = 0; i < k; i++) {
            pet_ev_t pe = {-2, g.x0, g.y0, 0, ms};
            if (ev[i].ev == MR_EV_PET) pe.what = -1;
            else if (!pip) { pe = (pet_ev_t){UI_TOUCH, ev[i].ev, ev[i].arg, 0, ms}; xQueueSend(pet_q, &pe, 0); continue; }   // tap controls, then the plugin
            else if (ev[i].ev == MR_EV_TAP) pe.what = MR_PET_TAP;
            else if (ev[i].ev == MR_EV_KEY_DOWN && ev[i].arg == MR_KEY_WIDE) pe.what = MR_PET_DOUBLE;
            else if (ev[i].ev == MR_EV_PUSH) pe.what = g.y < g.y0 ? MR_PET_SWIPE_UP : MR_PET_SWIPE_DOWN;
            else if (ev[i].ev == MR_EV_TURN) pe.what = PET_SIDE, pe.x = ev[i].arg;
            if (pe.what != -2) xQueueSend(pet_q, &pe, 0);   // HOLD, RESET: nothing on Pip
        }
        vTaskDelay(pdMS_TO_TICKS(10));   // as fast as the chip reports
    }
}

// Pip lives in flash between power-offs (NVS, namespace "mr1", key "pip")
static void pet_load(mr_pet_t* p)
{
    esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        r = nvs_flash_init();
    }
    nvs_handle_t h;
    if (r != ESP_OK || nvs_open("mr1", NVS_READONLY, &h) != ESP_OK) return;   // nothing saved yet: an egg
    mr_pet_save_t s;
    memset(&s, 0, sizeof s);
    size_t n = sizeof s;   // an older save is shorter: what it lacks stays zero
    if (nvs_get_blob(h, "pip", &s, &n) == ESP_OK && n >= offsetof(mr_pet_save_t, bond)) mr_pet_load(p, &s);
    nvs_close(h);
}

static void pet_save(const mr_pet_t* p)
{
    nvs_handle_t h;
    if (nvs_open("mr1", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_blob(h, "pip", &p->s, sizeof p->s) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}

void app_main(void)
{
    pet_q = xQueueCreate(64, sizeof(pet_ev_t));   // finger samples at 100 a second, drained every frame
    bsp_display_config_t cfg = {0};
    esp_lcd_panel_io_handle_t io;
    ESP_ERROR_CHECK(bsp_display_new(&cfg, &panel, &io));
    esp_lcd_panel_disp_on_off(panel, true);
    bsp_display_backlight_on();
    esp_lcd_touch_handle_t tp = NULL;
    if (bsp_touch_new(NULL, &tp) == ESP_OK) xTaskCreatePinnedToCore(toucher, "touch", 3072, tp, 3, NULL, 0);
    else ESP_LOGW(TAG, "no GT911 on I2C: touch off");   // the meter still runs

    for (int k = 0; k < 2; k++)
        strip[k] = heap_caps_aligned_alloc(64, MR_W * SH * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    assert(strip[0] && strip[1]);
    ESP_ERROR_CHECK(esp_lcd_dpi_panel_get_frame_buffer(panel, 2, &fbs[0], &fbs[1]));
    ESP_ERROR_CHECK(ppa_register_client(&(ppa_client_config_t){.oper_type = PPA_OPERATION_SRM}, &ppa));
    probe_rotation();
    op = (ppa_srm_oper_config_t){
        .in = {.pic_w = MR_W, .pic_h = SH, .block_w = MR_W, .block_h = SH, .srm_cm = PPA_SRM_COLOR_MODE_RGB565},
        .out = {.buffer_size = PW * PH * 2, .pic_w = PW, .pic_h = PH, .srm_cm = PPA_SRM_COLOR_MODE_RGB565},
        .rotation_angle = ROT, .scale_x = 1, .scale_y = 1, .mode = PPA_TRANS_MODE_BLOCKING,
    };
    vsync = xSemaphoreCreateBinary();
    ESP_ERROR_CHECK(esp_lcd_dpi_panel_register_event_callbacks(panel,
        &(esp_lcd_dpi_panel_event_callbacks_t){.on_refresh_done = on_refresh}, NULL));
    free_q = xQueueCreate(2, sizeof(int));
    ready_q = xQueueCreate(2, sizeof(job_t));
    for (int k = 0; k < 2; k++) xQueueSend(free_q, &k, 0);
    xTaskCreatePinnedToCore(presenter, "present", 4096, NULL, 6, NULL, 1);

    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, 16384, 0, 0, NULL, 0));   // RX buffer: ~10 packets
    static mr_wire_rx_t rx;
    static mr_wire_ui_t wui;
    static uint8_t chunk[2048];

    static mr_ui_t ui;
    static mr_frame_t f;
    mr_ui_init(&ui);
    ui.dim_on = 1;
    pet_load(&ui.pet);
    int64_t start = esp_timer_get_time(), last = start, log_t = start, t_rx = 0, t_draw = 0, t_render = 0;
    int frames = 0, packets = 0, dark = 0;
    int64_t saved_us = start;
    int64_t alive_us = start;   // last packet, or boot
    for (;;) {
        int64_t now = esp_timer_get_time();
        float dt = (now - last) / 1e6f;
        last = now;

        // everything the plugin sent since the last frame; only the newest packet is shown,
        // but each one ticks the UI so the history keeps its pace
        int fresh = 0, n, act = 0;
        ui.summon = summon;
        ui.sum_x = summon_x, ui.sum_y = summon_y;
        while ((n = uart_read_bytes(UART_NUM_0, chunk, sizeof chunk, 0)) > 0) {
            const uint8_t* p = chunk;
            size_t left = (size_t)n;
            while (mr_wire_feed(&rx, &p, &left, &wui, &f)) {
                act |= apply(&ui, &wui, &f, fresh ? 0.0f : dt);
                fresh++;
            }
        }
        if (!fresh) act |= mr_ui_tick(&ui, NULL, dt);   // nothing new: goes to NO SIGNAL after 0.2 s
        if (act & MR_ACT_RESET_INTEGRATED) printf("mr1 ui: %d %d\n", MR_EV_KEY_DOWN, MR_KEY_RESET);   // the RESET button, held
        packets += fresh;

        // Pip: its touches from the toucher, then a save when something changed (or once a minute while it lives)
        pet_ev_t pe;
        while (xQueueReceive(pet_q, &pe, 0) == pdTRUE) {
            if (pe.what == UI_TOUCH) {   // the plugin owns the settings: it applies these and sends them back
                mr_touch_ev_t set[3];
                for (int i = 0, k = mr_ui_touch(&ui, pe.x, pe.y, set); i < k; i++) printf("mr1 ui: %d %d\n", set[i].ev, set[i].arg);
            } else if (pe.what == PET_RAW_DOWN || pe.what == PET_RAW_UP) mr_pet_finger(&ui.pet, pe.what == PET_RAW_DOWN, pe.x, pe.y, pe.size, pe.ms);
            else if (pe.what == PET_SIDE) { if (mr_pet_side(&ui.pet)) printf("mr1 ui: %d %d\n", MR_EV_TURN, pe.x); }
            else if (pe.what < 0) mr_ui_pet_toggle(&ui);
            else mr_pet_touch(&ui.pet, pe.what, pe.x, pe.y);
            ui.quiet_s = 0;   // a touch: full brightness again
            touched_us = now;
        }
        const mr_pet_t* pp = &ui.pet;
        pet_on = pp->on;
        pet_full = mr_pet_full(pp);
        if (pp->now_s && (pp->dirty ? now - saved_us > 2000000 : now - saved_us > 60000000)) {   // NVS spreads the wear
            pet_save(pp);
            ui.pet.dirty = 0;
            saved_us = now;
        }

        // studio off (no plugin for MR1_DARK_S, nobody touching): backlight off, drawing paused
        if (fresh) alive_us = now;
        const int64_t idle = now - (touched_us > alive_us ? touched_us : alive_us);
        if (!dark && idle > (int64_t)MR1_DARK_S * 1000000) {
            dark = 1;
            panel_light(0);
        } else if (dark && idle < 1000000) {
            dark = 0;
            panel_light(1);   // the picture under it is a frame old for one refresh
        }
        if (dark) {
            vTaskDelay(pdMS_TO_TICKS(50));   // still reading packets and touches, 20 times a second
            if (now - log_t > 1000000) {
                printf("mr1: dark  bad %lu  NO SIGNAL\n", (unsigned long)rx.bad);   // keeps the plugin recognising the box
                fflush(stdout);
                log_t = now;
            }
            continue;
        }
        int64_t s1 = esp_timer_get_time();
        for (int y0 = 0; y0 < MR_H; y0 += SH) {
            job_t j = {.y0 = y0};
            xQueueReceive(free_q, &j.idx, portMAX_DELAY);
            int64_t r0 = esp_timer_get_time();
            mr_render_rows(&ui, (uint8_t*)strip[j.idx], y0, y0 + SH);
            t_render += esp_timer_get_time() - r0;
            xQueueSend(ready_q, &j, portMAX_DELAY);
        }
        int64_t e = esp_timer_get_time();
        t_rx += s1 - now; t_draw += e - s1; frames++;
        vTaskDelay(1);   // let the idle task run, or the task watchdog fires

        if (e - log_t > 1000000) {
            // draw: the whole frame, waits for free strips included; render: the drawing alone (budget 14.1 ms at 70.8 fps)
            printf("mr1: %.1f fps  %.1f packets/s  bad %lu  rx %lld us  draw %lld us  render %lld us  stack free %u  %s\n",
                shown * 1e6 / (e - log_t), packets * 1e6 / (e - log_t), (unsigned long)rx.bad,
                t_rx / frames, t_draw / frames, t_render / frames, (unsigned)uxTaskGetStackHighWaterMark(NULL), ui.stale_s > 0.2f ? "NO SIGNAL" : "live");
            fflush(stdout);
            frames = 0; shown = 0; packets = 0; t_rx = t_draw = t_render = 0; t_ppa = 0; log_t = e;
        }
    }
}
