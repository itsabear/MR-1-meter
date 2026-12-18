/* MR-1 screens. See mr/render.h. Pure C99: runs in the plugin simulator and on the ESP32-P4. */
#include "mr/render.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ palette */
typedef struct { uint8_t r, g, b; } rgb_t;
static const rgb_t C_BG = {0, 0, 0};
static const rgb_t C_WHITE = {0xF4, 0xF4, 0xF0};
static const rgb_t C_GREY = {0x8A, 0x8A, 0x85};
static const rgb_t C_ORANGE = {0xFF, 0x44, 0x00};
static const rgb_t C_BAR = {0xDC, 0xDC, 0xD8};   /* white at 90 %, drawn opaque: covered pixels need no mixing */

/* ------------------------------------------------------------------ settings */
static const char* const k_modes[MR_MODE_COUNT] = {"LOUD", "RTA", "PHASE", "PEAK", "VU", "NODES", "HISTORY", "SCOPE", "TUNE"};
extern const int mr_logo_w, mr_logo_h;
extern const uint8_t mr_logo[];

static const char* const k_targets[MR_TARGET_COUNT] = {"STREAMING", "APPLE", "CLUB", "BROADCAST"};
static const float k_target_lufs[MR_TARGET_COUNT] = {-14.0f, -16.0f, -8.0f, -23.0f};

static const float k_span_s[MR_SCOPE_SPANS] = {0.002f, 0.005f, 0.010f, 0.020f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f};
static const char* const k_span_names[MR_SCOPE_SPANS] = {"WAVE 2 MS", "WAVE 5 MS", "WAVE 10 MS", "WAVE 20 MS",
    "STREAM 0.5 S", "STREAM 1 S", "STREAM 2 S", "STREAM 4 S", "STREAM 8 S"};
static const char* const k_zoom_names[MR_SCOPE_ZOOMS] = {"AUTO", "X1", "X2", "X4", "X8", "X16"};
enum { SCOPE_WAVE_SPANS = 4 };   /* the first four durations draw WAVE, the rest STREAM */

const char* mr_scope_span_name(int s) { return (s >= 0 && s < MR_SCOPE_SPANS) ? k_span_names[s] : "?"; }
const char* mr_scope_zoom_name(int z) { return (z >= 0 && z < MR_SCOPE_ZOOMS) ? k_zoom_names[z] : "?"; }
const char* mr_mode_name(int m) { return (m >= 0 && m < MR_MODE_COUNT) ? k_modes[m] : "?"; }
const char* mr_target_name(int t) { return (t >= 0 && t < MR_TARGET_COUNT) ? k_targets[t] : "?"; }
float mr_target_lufs(int t) { return (t >= 0 && t < MR_TARGET_COUNT) ? k_target_lufs[t] : -14.0f; }
static const float k_tune_refs[MR_TUNE_REFS] = {440.0f, 441.0f, 442.0f, 432.0f};
float mr_tune_ref_hz(int r) { return (r >= 0 && r < MR_TUNE_REFS) ? k_tune_refs[r] : 440.0f; }

/* ------------------------------------------------------------------ UI state */
void mr_ui_init(mr_ui_t* ui) {
    memset(ui, 0, sizeof *ui);
    ui->mode[0] = MR_MODE_LOUD;
    ui->mode[1] = MR_MODE_RTA;
    ui->reset_held_s = -1.0f;
    ui->press_s = -1.0f;
    ui->sum_flash = 9.0f;
    ui->stale_s = 99.0f;
    ui->gonio_gain = 1.0f;
    ui->scope_span = 2;   /* WAVE 10 MS */
    for (int i = 0; i < MR_RTA_BANDS; ++i) ui->rta[i] = -120.0f;
    ui->pk_hold[0] = ui->pk_hold[1] = MR_DB_NONE;
    mr_pet_init(&ui->pet);
}

int mr_ui_event(mr_ui_t* ui, int ev, int arg) {
    ui->quiet_s = 0;   /* any touch: full brightness again */
    switch (ev) {
    case MR_EV_KEY_DOWN:
        switch (arg) {
        case MR_KEY_A: ui->sel = 0; break;
        case MR_KEY_B: ui->sel = 1; break;
        case MR_KEY_WIDE: ui->wide = !ui->wide; break;
        case MR_KEY_HOLD: ui->hold = !ui->hold; break;
        case MR_KEY_RESET: ui->reset_held_s = 0.0f; ui->reset_fired = 0; break;
        }
        break;
    case MR_EV_KEY_UP:
        if (arg == MR_KEY_RESET) ui->reset_held_s = -1.0f;
        break;
    case MR_EV_TURN: {
        int m = ui->mode[ui->sel] + (arg < 0 ? -1 : 1);
        ui->mode[ui->sel] = (uint8_t)((m + MR_MODE_COUNT) % MR_MODE_COUNT);
        break;
    }
    case MR_EV_PUSH:   /* on the tuner the target means nothing: the same swipe picks its A */
        if (ui->mode[ui->sel] == MR_MODE_TUNE) ui->tune_ref = (uint8_t)((ui->tune_ref + 1) % MR_TUNE_REFS);
        else ui->target = (uint8_t)((ui->target + 1) % MR_TARGET_COUNT);
        break;
    case MR_EV_SPAN: {   /* stops at the ends: past 8 s does not wrap round to 2 ms */
        const int s = ui->scope_span + (arg < 0 ? -1 : 1);
        if (s >= 0 && s < MR_SCOPE_SPANS) ui->scope_span = (uint8_t)s;
        break;
    }
    case MR_EV_ZOOM: {
        const int z = ui->scope_zoom + (arg < 0 ? -1 : 1);
        if (z >= 0 && z < MR_SCOPE_ZOOMS) ui->scope_zoom = (uint8_t)z;
        break;
    }
    case MR_EV_SET: {   /* from a list: out-of-range values are ignored */
        const int v = arg & 0xFF, what = arg >> 8;
        if ((what == MR_SET_MODE_A || what == MR_SET_MODE_B) && v < MR_MODE_COUNT) ui->mode[what - MR_SET_MODE_A] = (uint8_t)v;
        else if (what == MR_SET_TARGET && v < MR_TARGET_COUNT) ui->target = (uint8_t)v;
        else if (what == MR_SET_REF && v < MR_TUNE_REFS) ui->tune_ref = (uint8_t)v;
        else if (what == MR_SET_SPAN && v < MR_SCOPE_SPANS) ui->scope_span = (uint8_t)v;
        else if (what == MR_SET_ZOOM && v < MR_SCOPE_ZOOMS) ui->scope_zoom = (uint8_t)v;
        break;
    }
    }
    return MR_ACT_NONE;
}

static void hist_clear(mr_ui_t* ui) { ui->hist_pos = ui->hist_fill = 0; }


/* ---- calling Pip: three fingers held, the screen shakes harder and dots swirl in for 2 s, then a burst */
static float sum_rand(mr_ui_t* ui) {
    ui->sum_rng = ui->sum_rng * 1664525u + 1013904223u;
    return (float)(ui->sum_rng >> 8) / 16777216.0f;
}
static void sum_where(const mr_ui_t* ui, float* tx, float* ty, float* sx) {   /* where Pip stands; dots orbit wider sideways */
    *tx = ui->sum_full ? 620.0f : 320.0f;
    *ty = ui->sum_full ? 190.0f : 150.0f;
    *sx = ui->sum_full ? 1.4f : 1.0f;
}
static void sum_tick(mr_ui_t* ui, float dt) {
    const float h = ui->summon * 2.0f, p = h > 0.3f ? (h - 0.3f) / 1.7f : 0.0f, e = p * p;   /* nothing for 0.3 s: a stray touch shows nothing */
    if (ui->summon > 0) {
        ui->sum_p = p;
        ui->sum_full = (uint8_t)(ui->pet.on ? mr_pet_full(&ui->pet) : ui->wide);
    } else ui->sum_p = fmaxf(0.0f, ui->sum_p - dt * 2.5f);   /* let go: it settles in under half a second */
    ui->sum_kick = fmaxf(0.0f, ui->sum_kick - dt * 5.0f);
    if (ui->sum_flash < 9.0f) ui->sum_flash += dt;
    float tx, ty, sx;
    sum_where(ui, &tx, &ty, &sx);
    float n = ui->summon > 0 && p > 0 ? (12.0f + 300.0f * e) * dt : 0.0f;   /* more dots, faster, as it builds */
    for (int i = 0; i < MR_SUM_DOTS; ++i) {
        __typeof__(ui->sum_dot[0])* d = &ui->sum_dot[i];
        if (d->life < d->max) {
            d->life += dt;
            if (d->out) {
                d->x += d->vx * dt, d->y += d->vy * dt;
                d->vx *= 0.94f, d->vy *= 0.94f;
            } else {
                d->a += d->spin * dt;
                d->r *= powf(0.18f - 0.12f * p, dt);   /* spiral in, tighter as it builds */
                d->x = tx + cosf(d->a) * d->r * sx, d->y = ty + sinf(d->a) * d->r * 0.7f;
            }
        } else if (n > 0 && sum_rand(ui) < n) {
            n -= 1.0f;
            d->a = sum_rand(ui) * 6.2832f;
            d->r = 120.0f + sum_rand(ui) * (ui->sum_full ? 520.0f : 260.0f);
            d->spin = (sum_rand(ui) < 0.5f ? -1.0f : 1.0f) * (0.6f + 2.4f * p);
            d->life = 0, d->max = 0.7f + 0.6f * sum_rand(ui);
            d->white = sum_rand(ui) < 0.25f, d->out = 0;
            d->sz = 2.0f + 2.5f * (0.5f + p) * sum_rand(ui);
            d->x = tx + cosf(d->a) * d->r * sx, d->y = ty + sinf(d->a) * d->r * 0.7f;
        }
    }
    const float ow = ui->pet.on ? 1.0f - (ui->pet.t - ui->pet.hit_t) / 0.3f : 0.0f;   /* Pip hit: the screen jolts */
    const float amp = 7.0f * ui->sum_p * ui->sum_p + 14.0f * ui->sum_kick * ui->sum_kick + (ow > 0 ? 12.0f * ow * ow : 0.0f);
    ui->sum_dx = (int8_t)lroundf((sum_rand(ui) * 2 - 1) * amp);
    ui->sum_dy = (int8_t)lroundf((sum_rand(ui) * 2 - 1) * amp * 0.6f);
}

void mr_ui_pet_toggle(mr_ui_t* ui) {
    if (ui->pet.on) ui->sum_full = (uint8_t)mr_pet_full(&ui->pet);   /* going: the burst is where it was */
    mr_pet_toggle(&ui->pet);
    if (ui->pet.on) {
        ui->pet.wide = ui->wide;   /* one meter had the screen: Pip takes it all; two: the left half */
        ui->sum_full = (uint8_t)mr_pet_full(&ui->pet);
    }
    ui->sum_p = 0, ui->sum_kick = 1.0f, ui->sum_flash = 0;
    float tx, ty, sx;
    sum_where(ui, &tx, &ty, &sx);
    for (int i = 0; i < MR_SUM_DOTS; ++i) {   /* every dot flies out: those in the air, and new ones from the middle */
        __typeof__(ui->sum_dot[0])* d = &ui->sum_dot[i];
        if (d->life >= d->max) {
            const float a = sum_rand(ui) * 6.2832f, v = 300.0f + 900.0f * sum_rand(ui);
            d->x = tx, d->y = ty, d->vx = cosf(a) * v, d->vy = sinf(a) * v * 0.7f;
            d->white = sum_rand(ui) < 0.4f, d->sz = 2.0f + 3.0f * sum_rand(ui);
        } else {
            d->vx = (d->x - tx) * 3.0f + (sum_rand(ui) - 0.5f) * 600.0f;
            d->vy = (d->y - ty) * 3.0f + (sum_rand(ui) - 0.5f) * 400.0f;
        }
        d->out = 1, d->life = 0, d->max = 0.4f + 0.5f * sum_rand(ui);
    }
}

int mr_ui_tick(mr_ui_t* ui, const mr_frame_t* fresh, float dt) {
    int act = MR_ACT_NONE;
    ui->clock_s += dt;
    ui->quiet_s += dt;   /* cleared by sound (below) and by any event */
    if (ui->reset_flash_s > 0) ui->reset_flash_s -= dt;

    if (ui->reset_held_s >= 0.0f) {
        ui->reset_held_s += dt;
        if (ui->reset_held_s >= 0.5f && !ui->reset_fired) {
            ui->reset_fired = 1;
            ui->reset_flash_s = 0.35f;
            ui->pk_hold[0] = ui->pk_hold[1] = MR_DB_NONE;
            hist_clear(ui);
            act = MR_ACT_RESET_INTEGRATED;
        }
    }
    if (ui->menu_s > 0 && (ui->menu_s -= dt) <= 0) ui->menu = MR_MENU_NONE;   /* tap controls left alone: they go */
    if (ui->bar_s > 0) ui->bar_s -= dt;
    if (ui->press_s >= 0.0f) {   /* the RESET button held: fires once at 0.5 s, like the key */
        const float was = ui->press_s;
        ui->press_s += dt;
        ui->bar_s = 4.0f;
        if (was < 0.5f && ui->press_s >= 0.5f) {
            ui->reset_flash_s = 0.35f;
            ui->pk_hold[0] = ui->pk_hold[1] = MR_DB_NONE;
            hist_clear(ui);
            act = MR_ACT_RESET_INTEGRATED;
        }
    }

    {   /* Pip lives on whether shown or not; the studio, as it hears it */
        const int live = ui->have_frame && ui->stale_s <= 0.2f;
        const int clip = fresh && (fresh->tp_l > 0.0f || fresh->tp_r > 0.0f);
        const int in_tune = ui->pet.on && !ui->pet.wide && live && ui->mode[ui->sel] == MR_MODE_TUNE && ui->tune_lock;
        ui->pet.link = (uint8_t)live;
        mr_pet_tick(&ui->pet, dt, live && ui->f.lufs_m > -40.0f, clip, in_tune, ui->dim_on && live && ui->quiet_s > MR_DIM_S);
    }
    if (dt > 0) sum_tick(ui, dt);

    /* the vernier moves every tick, at the screen's rate: the cents through a 0.12 s low-pass, then a critically
       damped spring (glides, never overshoots). Green once within 1 cent for 0.5 s, until past 1.5. */
    if (!ui->hold && ui->f.tune_state == 1) {
        const float h = dt < 0.05f ? dt : 0.05f, W = 11.0f;
        ui->tune_meas += (ui->f.tune_cents - ui->tune_meas) * fminf(1.0f, h / 0.12f);
        ui->tune_v += (W * W * (ui->tune_meas - ui->tune_d) - 2.0f * W * ui->tune_v) * h;
        ui->tune_d += ui->tune_v * h;
        ui->tune_in_s = fabsf(ui->tune_d) <= 1.0f ? ui->tune_in_s + h : 0.0f;
        if (ui->tune_in_s >= 0.5f) ui->tune_lock = 1;
        if (fabsf(ui->tune_d) > 1.5f) ui->tune_lock = 0;
        if ((ui->tune_shown_t += h) > 0.12f) {   /* the number: steps of 0.1, and no flicker between two */
            ui->tune_shown_t = 0;
            if (fabsf(ui->tune_d - ui->tune_shown) > 0.07f) ui->tune_shown = roundf(ui->tune_d * 10.0f) / 10.0f;
        }
    } else if (ui->f.tune_state != 1) {
        ui->tune_lock = 0;
        ui->tune_v = 0;
        ui->tune_in_s = 0;
    }

    if (!fresh) {
        ui->stale_s += dt;
        return act;
    }
    if (fmaxf(fresh->peak_l, fresh->peak_r) >= -70.0f || ui->stale_s > 0.2f) ui->quiet_s = 0;   /* sound, or back from NO SIGNAL */
    ui->stale_s = 0;
    if (ui->hold && ui->have_frame) return act;   /* frozen: keep showing the last frame */

    memcpy(ui->gonio_prev, ui->f.gonio, sizeof ui->gonio_prev);
    ui->gonio_prev_count = ui->have_frame ? ui->f.gonio_count : 0;
    if (fresh->tune_state == 1 && (ui->f.tune_state != 1 || ui->f.tune_midi != fresh->tune_midi)) {   /* a new note: no glide from the last */
        ui->tune_meas = ui->tune_d = ui->tune_shown = fresh->tune_cents;
        ui->tune_v = ui->tune_in_s = 0;
        ui->tune_lock = 0;
    }
    ui->f = *fresh;
    ui->num_t -= dt;
    if (!ui->have_frame || ui->num_t <= 0) { ui->n = *fresh; ui->num_t = 1.0f / MR_NUM_HZ; }
    ui->have_frame = 1;

    /* scope WAVE AUTO: zoom so the newest span fills 80 % of the height. The loudest point is held and falls 6 dB
       a second, and the zoom glides to it (out in 0.08 s, in over 0.5 s): a drum hit doesn't make it pump */
    {
        const float secs = k_span_s[ui->scope_span % MR_SCOPE_SPANS];
        int n = (int)(secs * (fresh->scope_hz > 0 ? fresh->scope_hz : 24000.0f) * 2.0f);   /* twice: the trigger moves it back */
        if (n > MR_SCOPE_POINTS) n = MR_SCOPE_POINTS;
        int pk = 1;
        for (int i = MR_SCOPE_POINTS - n; i < MR_SCOPE_POINTS; ++i) {
            const int a = fresh->scope[i] < 0 ? -fresh->scope[i] : fresh->scope[i];
            if (a > pk) pk = a;
        }
        const int sh = fresh->scope_shift > 4 ? 4 : fresh->scope_shift;
        const float lvl = (float)pk / (127.0f * (float)(1 << sh));   /* full scale = 1 */
        ui->scope_pk = fmaxf(lvl, ui->scope_pk * powf(0.5f, dt));
        const float want = fminf(16.0f, fmaxf(1.0f, 0.8f / fmaxf(ui->scope_pk, 1e-4f)));   /* tops out at X16 */
        if (ui->scope_z < 1.0f) ui->scope_z = want;
        ui->scope_z *= powf(want / ui->scope_z, fminf(1.0f, dt / (want < ui->scope_z ? 0.08f : 0.5f)));
    }

    /* scope STREAM history: this frame's slices on the end */
    for (int s = 0; s < MR_WAVE_SLICES; ++s) {
        memcpy(ui->wave_hist[ui->wave_pos], fresh->wave[s], sizeof ui->wave_hist[0]);
        ui->wave_pos = (ui->wave_pos + 1) % MR_WAVE_HIST;
        if (ui->wave_fill < MR_WAVE_HIST) ui->wave_fill++;
    }

    /* short-term history, one bar every 0.2 s */
    ui->hist_t += dt;
    if (ui->hist_t >= 0.2f) {
        ui->hist_t = 0;
        ui->hist[ui->hist_pos] = fresh->lufs_s;
        ui->hist_pos = (ui->hist_pos + 1) % MR_HIST;
        if (ui->hist_fill < MR_HIST) ui->hist_fill++;
    }
    /* RTA display ballistics: instant rise, 24 dB/s fall */
    for (int b = 0; b < MR_RTA_BANDS; ++b) {
        float v = fresh->rta[b];
        if (v > ui->rta[b]) ui->rta[b] = v;
        else ui->rta[b] = fmaxf(v, ui->rta[b] - 24.0f * dt);
    }
    /* peak hold: 2 s, then 20 dB/s */
    const float pk[2] = {fresh->peak_l, fresh->peak_r};
    for (int c = 0; c < 2; ++c) {
        if (pk[c] >= ui->pk_hold[c]) { ui->pk_hold[c] = pk[c]; ui->pk_hold_t[c] = 0; }
        else if ((ui->pk_hold_t[c] += dt) > 2.0f) ui->pk_hold[c] -= 20.0f * dt;
    }
    /* goniometer auto gain */
    int mx = 1;
    for (int i = 0; i < fresh->gonio_count && i < MR_GONIO_POINTS; ++i) {
        int a = fresh->gonio[i][0] < 0 ? -fresh->gonio[i][0] : fresh->gonio[i][0];
        int b = fresh->gonio[i][1] < 0 ? -fresh->gonio[i][1] : fresh->gonio[i][1];
        if (a > mx) mx = a;
        if (b > mx) mx = b;
    }
    float want = 0.85f * 127.0f / (float)mx;
    if (want > 8.0f) want = 8.0f;
    ui->gonio_gain += (want - ui->gonio_gain) * (want < ui->gonio_gain ? 0.5f : 0.05f);
    return act;
}

void mr_ui_leds(const mr_ui_t* ui, uint8_t on[MR_KEY_COUNT]) {
    on[MR_KEY_A] = ui->sel == 0;
    on[MR_KEY_B] = ui->sel == 1;
    on[MR_KEY_WIDE] = ui->wide != 0;
    on[MR_KEY_HOLD] = ui->hold ? (fmodf(ui->clock_s, 1.2f) < 0.6f) : 0;
    on[MR_KEY_RESET] = (ui->reset_held_s >= 0.0f && !ui->reset_fired) || ui->reset_flash_s > 0;
}

/* ------------------------------------------------------------------ drawing primitives */
/* Pixel format: RGB888 (3 bytes) by default; build with MR_RGB565 for 16-bit pixels,
   the panel's own format on the ESP32-P4 (a third less memory traffic per frame). */
#ifdef MR_RGB565
typedef uint16_t px_t;
#define MR_BPP 2
static px_t pack_raw(rgb_t c) { return (px_t)(((c.r & 0xF8) << 8) | ((c.g & 0xFC) << 3) | (c.b >> 3)); }
#define PUT(p, k) (*(p)++ = (k))
#else
typedef rgb_t px_t;
#define MR_BPP 3
static px_t pack_raw(rgb_t c) { return c; }
#define PUT(p, k) (*(p)++ = (k).r, *(p)++ = (k).g, *(p)++ = (k).b)
#endif
static int dim_sh;   /* 2 while the box is quiet: every colour drawn at a quarter brightness, at no cost */
static rgb_t dimmed(rgb_t c) { return (rgb_t){(uint8_t)(c.r >> dim_sh), (uint8_t)(c.g >> dim_sh), (uint8_t)(c.b >> dim_sh)}; }
static px_t pack(rgb_t c) { return pack_raw(dimmed(c)); }
static uint8_t* fb;              /* points at row clip_y0 of the picture */
static int clip_y0, clip_y1 = MR_H;   /* rows being drawn (a strip, or the whole picture) */
static unsigned frame_no;   /* counts pictures: a new one starts when row 0 is drawn */

static void fill(int x, int y, int w, int h, rgb_t c) {
    if (x < 0) { w += x; x = 0; }
    if (y < clip_y0) { h -= clip_y0 - y; y = clip_y0; }
    if (x + w > MR_W) w = MR_W - x;
    if (y + h > clip_y1) h = clip_y1 - y;
    if (w <= 0 || h <= 0) return;
    if (!(c.r | c.g | c.b)) {   /* black: one memset per row (the whole-frame clear, mostly) */
        for (int j = y; j < y + h; ++j) memset(fb + ((size_t)(j - clip_y0) * MR_W + x) * MR_BPP, 0, (size_t)w * MR_BPP);
        return;
    }
    /* dot-matrix screen texture: every 4th row and column is darker (x 0.62).
       Applied here, as pixels are drawn, so no extra pass over the whole frame. */
    const px_t k = pack(c), d = pack((rgb_t){(uint8_t)(c.r * 0.62f), (uint8_t)(c.g * 0.62f), (uint8_t)(c.b * 0.62f)});
#ifdef MR_RGB565
    /* 4 pixels per 64-bit store: columns where i % 4 == 0 get the dark colour */
    const uint64_t dd = d * 0x0001000100010001ull, pat = d | (uint64_t)k << 16 | (uint64_t)k << 32 | (uint64_t)k << 48;
    for (int j = y; j < y + h; ++j) {
        uint16_t* p = (uint16_t*)fb + (size_t)(j - clip_y0) * MR_W + x;
        const int rowLine = (j & 3) == 0;
        int i = x;
        for (; i < x + w && (i & 3); ++i) *p++ = rowLine ? d : k;   /* until 8-byte aligned */
        for (uint64_t* q = (uint64_t*)p, v = rowLine ? dd : pat; i + 4 <= x + w; i += 4, p += 4) *q++ = v;
        for (; i < x + w; ++i) *p++ = rowLine || (i & 3) == 0 ? d : k;
    }
    return;
#endif
    for (int j = y; j < y + h; ++j) {
#ifdef MR_RGB565
        uint16_t* p = (uint16_t*)fb + (size_t)(j - clip_y0) * MR_W + x;
#else
        uint8_t* p = fb + ((size_t)(j - clip_y0) * MR_W + x) * 3;
#endif
        const int rowLine = (j & 3) == 0;
        for (int i = x; i < x + w; ++i) {
            if (rowLine || (i & 3) == 0) PUT(p, d); else PUT(p, k);
        }
    }
}

/* ---- smooth graphics (concept 2: the type is dots, every graphic is smooth and thin) ---- */
/* one pixel, already clipped by the caller */
static void put_px(int x, int y, px_t k) {
#ifdef MR_RGB565
    ((uint16_t*)fb)[(size_t)(y - clip_y0) * MR_W + x] = k;
#else
    uint8_t* p = fb + ((size_t)(y - clip_y0) * MR_W + x) * 3;
    PUT(p, k);
#endif
}

/* mix c into the pixel at (x, y) by a (0..1); RGB565 gets a 4x4 ordered dither so faint fades don't band */
static void blend(int x, int y, rgb_t c, float a) {
    if (x < 0 || x >= MR_W || y < clip_y0 || y >= clip_y1 || a <= 0.0f) return;
    c = dimmed(c);   /* the pixel under it is already dimmed */
#ifdef MR_RGB565
    if (a >= 1.0f) { ((uint16_t*)fb)[(size_t)(y - clip_y0) * MR_W + x] = pack_raw(c); return; }   /* covered: no mixing */
    static const int8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    uint16_t* p = (uint16_t*)fb + (size_t)(y - clip_y0) * MR_W + x;
    const int r0 = (*p >> 8) & 0xF8, g0 = (*p >> 3) & 0xFC, b0 = (*p << 3) & 0xF8;
    const float t = (float)bayer[y & 3][x & 3] / 16.0f - 0.47f;   /* -0.47 .. +0.47 of one level */
    int r = (int)(r0 + (c.r - r0) * a + t * 8), g = (int)(g0 + (c.g - g0) * a + t * 4), b = (int)(b0 + (c.b - b0) * a + t * 8);
    r = r < 0 ? 0 : r > 255 ? 255 : r;
    g = g < 0 ? 0 : g > 255 ? 255 : g;
    b = b < 0 ? 0 : b > 255 ? 255 : b;
    *p = pack_raw((rgb_t){(uint8_t)r, (uint8_t)g, (uint8_t)b});
#else
    if (a > 1.0f) a = 1.0f;
    uint8_t* p = fb + ((size_t)(y - clip_y0) * MR_W + x) * 3;
    p[0] = (uint8_t)(p[0] + (c.r - p[0]) * a);
    p[1] = (uint8_t)(p[1] + (c.g - p[1]) * a);
    p[2] = (uint8_t)(p[2] + (c.b - p[2]) * a);
#endif
}

/* a value graph: n values spread over x0..x1 (Catmull-Rom between them), drawn as a smooth line
   `thick` px wide at opacity `op`, over a fade from `fade` opacity at its highest point to 0 at y1.
   `cut`: values past lo..hi leave the window (cut off at its edges, like a zoomed scope) instead of riding along them */
static float graph_y(const float* v, int n, float u, int y0, int y1, float lo, float hi, int cut) {
    int i = (int)u;
    if (i > n - 2) i = n - 2;
    const float t = u - (float)i;
    const float p0 = v[i > 0 ? i - 1 : 0], p1 = v[i], p2 = v[i + 1], p3 = v[i + 2 < n ? i + 2 : n - 1];
    float val = p1 + 0.5f * t * (p2 - p0 + t * (2 * p0 - 5 * p1 + 4 * p2 - p3 + t * (3 * (p1 - p2) + p3 - p0)));
    if (!cut && val < lo) val = lo;
    if (!cut && val > hi) val = hi;
    return (float)y1 - (val - lo) / (hi - lo) * (float)(y1 - y0);
}

static void graph(const float* v, int n, int x0, int x1, int y0, int y1, float lo, float hi,
                  float thick, float op, float fade, rgb_t c, int cut) {
    if (n < 2 || y1 <= clip_y0 || y0 - 2 >= clip_y1) return;   /* not in this strip */
    const float step = (float)(x1 - x0) / (float)(n - 1);
    /* the curve at each column edge, worked out once per frame (not per strip): the spline is the costly part on the box.
       A frame draws at most 4 curves (two RTA windows), each with its own slot. */
    static struct { const float* v; int x0, x1; unsigned frame; float top; float ye[MR_W + 1]; } cache[4];
    int k = 0;
    while (k < 3 && cache[k].frame == frame_no && !(cache[k].v == v && cache[k].x0 == x0 && cache[k].x1 == x1)) ++k;
    float* ye = cache[k].ye;
    if (cache[k].frame != frame_no || cache[k].v != v || cache[k].x0 != x0 || cache[k].x1 != x1) {
        float t = (float)y1;
        for (int i = x0; i <= x1; ++i) {
            ye[i - x0] = graph_y(v, n, (float)(i - x0) / step, y0, y1, lo, hi, cut);
            if (ye[i - x0] < t) t = ye[i - x0] > (float)y0 ? ye[i - x0] : (float)y0;
        }
        cache[k].v = v; cache[k].x0 = x0; cache[k].x1 = x1; cache[k].frame = frame_no; cache[k].top = t;
    }
    const float top = cache[k].top;
    /* the fade sits on black, so each row's colour (4 dither phases) is worked out once, not mixed per pixel.
       Static, not on the stack: the box's main task has little to spare. */
    static px_t ramp[MR_H][4];
    const int fa = y0 > clip_y0 ? y0 : clip_y0, fb_ = y1 < clip_y1 ? y1 : clip_y1;   /* fade rows in this strip */
    for (int j = fa; j < fb_; ++j)
        for (int q = 0; q < 4; ++q) {
            const float a = fade * ((float)y1 - (float)j) / ((float)y1 - top);
#ifdef MR_RGB565
            static const int8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
            const float t = (float)bayer[j & 3][q] / 16.0f - 0.47f;
            const int r = (int)(c.r * a + t * 8), g = (int)(c.g * a + t * 4), bl = (int)(c.b * a + t * 8);
            ramp[j][q] = pack((rgb_t){(uint8_t)(r < 0 ? 0 : r), (uint8_t)(g < 0 ? 0 : g), (uint8_t)(bl < 0 ? 0 : bl)});
#else
            ramp[j][q] = pack((rgb_t){(uint8_t)(c.r * a), (uint8_t)(c.g * a), (uint8_t)(c.b * a)});
#endif
        }
    for (int i = x0; i < x1; ++i) {
        /* this column covers the line from its left edge to its right edge, plus half the thickness */
        const float yl = ye[i - x0], yr = ye[i - x0 + 1];
        const float a = fminf(yl, yr) - 0.5f * thick, b = fmaxf(yl, yr) + 0.5f * thick;
        if (cut && (b < (float)y0 || a >= (float)y1)) continue;   /* all of this column is off the window */
        const int y_ = cut && y0 > clip_y0 ? y0 : clip_y0;
        const int ja = (int)a > y_ ? (int)a : y_, jb = (int)b < clip_y1 - 1 ? (int)b : clip_y1 - 1;
        for (int j = ja; j <= jb && j < y1; ++j) {   /* coverage of [a, b] in pixel row j, this strip only */
            const float lo_ = (float)j > a ? (float)j : a, hi_ = (float)(j + 1) < b ? (float)(j + 1) : b;
            blend(i, j, c, (hi_ - lo_) * op);
        }
        if (fade > 0)
            for (int j = (int)b + 1 > fa ? (int)b + 1 : fa; j < fb_; ++j) put_px(i, j, ramp[j][i & 3]);
    }
}

/* a faint 1 px guide (c at opacity a) written straight onto the black background: no per-pixel mixing.
   Draw guides first; whatever is drawn later covers them. */
static void faint(int x, int y, int w, int h, rgb_t c, float a) {
    const px_t k = pack((rgb_t){(uint8_t)(c.r * a), (uint8_t)(c.g * a), (uint8_t)(c.b * a)});
    for (int j = y > clip_y0 ? y : clip_y0; j < y + h && j < clip_y1; ++j)
        for (int i = x > 0 ? x : 0; i < x + w && i < MR_W; ++i) put_px(i, j, k);
}

/* anti-aliased coverage of a pixel whose centre is `dist` from the middle of a stroke `half` wide each side */
static float cover(float dist, float half) {
    const float a = half + 0.5f - dist;
    return a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
}

/* a straight stroke `w` px wide with round ends; each row only visits the pixels near the stroke */
static void seg(float x0, float y0, float x1, float y1, float w, float op, rgb_t c) {
    const float h = 0.5f * w, ex = x1 - x0, ey = y1 - y0, len2 = ex * ex + ey * ey;
    if (fabsf(ex) < 1e-3f || fabsf(ey) < 1e-3f) {   /* upright or level (columns, bars, guides): the box's hot path */
        const int up = fabsf(ex) < 1e-3f;
        const float lo = up ? fminf(y0, y1) : fminf(x0, x1), hi = up ? fmaxf(y0, y1) : fmaxf(x0, x1), at = up ? x0 : y0;
        int ia = (int)floorf((up ? at : lo) - h - 1), ib = (int)ceilf((up ? at : hi) + h + 1);
        int ja = (int)floorf((up ? lo : at) - h - 1), jb = (int)ceilf((up ? hi : at) + h + 1);
        if (ia < 0) ia = 0;
        if (ib > MR_W - 1) ib = MR_W - 1;
        if (ja < clip_y0) ja = clip_y0;
        if (jb > clip_y1 - 1) jb = clip_y1 - 1;
        const px_t k = pack(c);
        float cv[32];   /* upright: coverage per column, the same on every body row */
        if (up && ib - ia >= 32) ib = ia + 31;   /* shortcut: upright strokes wider than ~28 px are cut, none is */
        if (up) for (int i = ia; i <= ib; ++i) cv[i - ia] = cover(fabsf((float)i + 0.5f - at), h) * op;
        for (int j = ja; j <= jb; ++j) {
            const float rowa = up ? 0.0f : cover(fabsf((float)j + 0.5f - at), h) * op;   /* level: one coverage per row */
            if (!up && rowa <= 0.0f) continue;
            for (int i = ia; i <= ib; ++i) {
                const float along = up ? (float)j + 0.5f : (float)i + 0.5f;
                const float past = along < lo ? lo - along : along > hi ? along - hi : 0.0f;
                float a;
                if (past > 0) {   /* beyond an end: the round cap */
                    const float across = fabsf((up ? (float)i : (float)j) + 0.5f - at);
                    a = cover(sqrtf(past * past + across * across), h) * op;
                } else a = up ? cv[i - ia] : rowa;
                if (a >= 1.0f) put_px(i, j, k);
                else if (a > 0.0f) blend(i, j, c, a);
            }
        }
        return;
    }
    int ja = (int)floorf(fminf(y0, y1) - h - 1), jb = (int)ceilf(fmaxf(y0, y1) + h + 1);
    if (ja < clip_y0) ja = clip_y0;
    if (jb > clip_y1 - 1) jb = clip_y1 - 1;
    for (int j = ja; j <= jb; ++j) {
        const float py = (float)j + 0.5f;
        float xa, xb;   /* x range of the stroke's band in this row */
        if (fabsf(ey) < 1e-3f) { xa = fminf(x0, x1); xb = fmaxf(x0, x1); }
        else {
            float ta = (py - h - 1 - y0) / ey, tb = (py + h + 1 - y0) / ey;
            if (ta > tb) { const float t = ta; ta = tb; tb = t; }
            ta = ta < 0 ? 0 : ta > 1 ? 1 : ta;
            tb = tb < 0 ? 0 : tb > 1 ? 1 : tb;
            xa = fminf(x0 + ex * ta, x0 + ex * tb);
            xb = fmaxf(x0 + ex * ta, x0 + ex * tb);
        }
        for (int i = (int)floorf(xa - h - 1); i <= (int)ceilf(xb + h + 1); ++i) {
            const float px = (float)i + 0.5f;
            float t = len2 > 0 ? ((px - x0) * ex + (py - y0) * ey) / len2 : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            const float dx = px - (x0 + ex * t), dy = py - (y0 + ey * t);
            blend(i, j, c, cover(sqrtf(dx * dx + dy * dy), h) * op);
        }
    }
}

/* an arc of radius r about (cx, cy), from angle a0 to a1 (radians from straight up, clockwise, a1 - a0 < pi),
   `w` px wide with square ends; each row only visits the ring */
static void arc(float cx, float cy, float r, float a0, float a1, float w, float op, rgb_t c) {
    const float h = 0.5f * w, ro = r + h + 1, ri = r - h - 1;
    const float u0x = sinf(a0), u0y = -cosf(a0), u1x = sinf(a1), u1y = -cosf(a1);
    /* rows the arc reaches: its ends, plus the top/bottom of the circle if it passes them */
    float ytop = fminf(cy + u0y * r, cy + u1y * r), ybot = fmaxf(cy + u0y * r, cy + u1y * r);
    if (a0 <= 0.0f && a1 >= 0.0f) ytop = cy - r;
    if (a0 <= 3.14159265f && a1 >= 3.14159265f) ybot = cy + r;
    int ja = (int)floorf(ytop - h - 1), jb = (int)ceilf(ybot + h + 1);
    if (ja < clip_y0) ja = clip_y0;
    if (jb > clip_y1 - 1) jb = clip_y1 - 1;
    for (int j = ja; j <= jb; ++j) {
        const float dy = (float)j + 0.5f - cy;
        if (fabsf(dy) > ro) continue;
        const float xo = sqrtf(ro * ro - dy * dy), xi = fabsf(dy) < ri ? sqrtf(ri * ri - dy * dy) : 0.0f;
        int done = -(1 << 30);   /* where there is no hole (top and bottom rows) the halves meet: no pixel twice */
        for (int side = -1; side <= 1; side += 2) {
            const float s0 = side < 0 ? cx - xo : cx + xi, s1 = side < 0 ? cx - xi : cx + xo;
            int i = (int)floorf(s0);
            if (i <= done) i = done + 1;
            for (; i <= (int)ceilf(s1); done = i++) {
                const float dx = (float)i + 0.5f - cx;
                if (u0x * dy - u0y * dx < 0 || dx * u1y - dy * u1x < 0) continue;   /* outside a0 .. a1 */
                blend(i, j, c, cover(fabsf(sqrtf(dx * dx + dy * dy) - r), h) * op);
            }
        }
    }
}

/* one font dot: a small square up to pitch 5, a round dot above (the TE dot-matrix look) */
static void dot(int x, int y, int p, rgb_t c) {
    if (y + p <= clip_y0 || y >= clip_y1) return;   /* outside the strip: skip the circle maths */
    if (p <= 5) {
        int d = p <= 2 ? p : p - 1;
        fill(x, y, d, d, c);
        return;
    }
    float r = p * 0.36f, cx = x + p * 0.4f, cy = y + p * 0.4f;
    int x0 = (int)(cx - r), x1 = (int)(cx + r + 1), y0 = (int)(cy - r), y1 = (int)(cy + r + 1);
    for (int j = y0; j <= y1; ++j) {   /* one span per row: a circle row is contiguous */
        int a = -1, e = -1;
        for (int i = x0; i <= x1; ++i) {
            float dx = i + 0.5f - cx, dy = j + 0.5f - cy;
            if (dx * dx + dy * dy <= r * r) { if (a < 0) a = i; e = i; }
        }
        if (a >= 0) fill(a, j, e - a + 1, 1, c);
    }
}

enum { AL_LEFT, AL_RIGHT, AL_CENTER };

static int text_width(const char* s, int p) {
    int n = (int)strlen(s);
    return n ? n * 6 * p - p : 0;
}

/* dot-matrix text: every font dot is a square of (pitch - gap) pixels */
static void text(int x, int y, const char* s, int p, rgb_t c, int align) {
    int w = text_width(s, p);
    if (align == AL_RIGHT) x -= w;
    else if (align == AL_CENTER) x -= w / 2;
    for (; *s; ++s, x += 6 * p) {
        int ch = (unsigned char)*s;
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        if (ch < 32 || ch > 95) ch = '?';
        const uint8_t* g = mr_font5x7[ch - 32];
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 5; ++col)
                if (g[row] & (0x10 >> col)) dot(x + col * p, y + row * p, p, c);
    }
}

/* dot text turned 45 degrees, rising to the right like chart labels, its END at (ax, ay) (top right).
   Each font dot is a small smooth splat at its turned position, `p` px apart along the text. */
static void text_diag(float ax, float ay, const char* s, float p, rgb_t c) {
    const float ux = 0.7071f, uy = -0.7071f, vx = 0.7071f, vy = 0.7071f;   /* along the text, and down a glyph */
    const float len = (float)strlen(s) * 6.0f * p - p;
    const float sx = ax - ux * len - vx * 3.5f * p, sy = ay - uy * len - vy * 3.5f * p;   /* middle of the glyphs on the anchor */
    if (sy - len - 8 * p > (float)clip_y1 || sy + 8 * p < (float)clip_y0) return;   /* not in this strip */
    for (int k = 0; *s; ++s, ++k) {
        int ch = (unsigned char)*s;
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        if (ch < 32 || ch > 95) ch = '?';
        const uint8_t* g = mr_font5x7[ch - 32];
        const float gtop = sy + ((float)k * 6.0f + 4.0f) * p * uy, gbot = sy + (float)k * 6.0f * p * uy + 6.0f * p * vy;
        if (gtop > (float)clip_y1 || gbot + 1 < (float)clip_y0) continue;   /* this glyph is not in this strip */
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 5; ++col) {
                if (!(g[row] & (0x10 >> col))) continue;
                const float gx = ((float)k * 6.0f + (float)col) * p, gy = (float)row * p;
                const float px = sx + gx * ux + gy * vx, py = sy + gx * uy + gy * vy;
                const int ix = (int)floorf(px), iy = (int)floorf(py);
                if (iy + 1 < clip_y0 || iy >= clip_y1) continue;   /* not in this strip */
                const float fx = px - (float)ix, fy = py - (float)iy;   /* share the dot over 4 pixels */
                blend(ix, iy, c, (1 - fx) * (1 - fy));
                blend(ix + 1, iy, c, fx * (1 - fy));
                blend(ix, iy + 1, c, (1 - fx) * fy);
                blend(ix + 1, iy + 1, c, fx * fy);
            }
    }
}

static void fmt_db(char* out, int n, float v, int dec) {
    if (v <= -69.95f) { snprintf(out, (size_t)n, "-.-"); return; }
    snprintf(out, (size_t)n, dec == 0 ? "%+.0f" : (dec == 2 ? "%+.2f" : "%+.1f"), (double)v);
}

/* a small triangle of dots after a word you can tap (pitch 3, on a text line at y): down, or up while its list is open */
static void tri(int x, int y, int up, rgb_t c) {
    for (int r = 0; r < 3; ++r)
        for (int k = r; k < 5 - r; ++k) fill(x + k * 3, y + (up ? 4 - r : 2 + r) * 3, 2, 2, c);
}

static int holding;   /* HOLD is on: every header says so */
static int hd_set = -1, hd_open;   /* the window being drawn: its setting's list (MR_MENU_, 0 none; -1 no marks), the one open */
/* one quiet header per window: 40 px margins, small grey dots (concept 2) */
static void head(int x, int w, const char* l, const char* r) {
    const int on = hd_open == MR_MENU_NAME, R = x + w - 40;
    text(x + 40, 40, l, 3, on ? C_WHITE : C_GREY, AL_LEFT);
    if (hd_set >= 0) tri(x + 40 + text_width(l, 3) + 9, 40, on, on ? C_WHITE : C_GREY);
    if (holding || hd_set <= 0) {
        text(R, 40, holding ? "HOLD" : r, 3, holding ? C_ORANGE : C_GREY, AL_RIGHT);
        return;
    }
    const char* z = hd_set == MR_MENU_SPAN ? strstr(r, "   ") : NULL;   /* the scope: "10 MS   AUTO", two targets */
    const int zo = hd_open == (z ? MR_MENU_ZOOM : hd_set);
    text(R, 40, z ? z + 3 : r, 3, zo ? C_WHITE : C_GREY, AL_RIGHT);
    tri(R + 9, 40, zo, zo ? C_WHITE : C_GREY);
    if (z) {
        char s[12];
        snprintf(s, sizeof s, "%.*s", (int)(z - r), r);
        const int so = hd_open == MR_MENU_SPAN, sx = R - text_width(z + 3, 3) - 57;   /* 3 spaces back */
        text(sx, 40, s, 3, so ? C_WHITE : C_GREY, AL_RIGHT);
        tri(sx + 9, 40, so, so ? C_WHITE : C_GREY);
    }
}

/* ------------------------------------------------------------------ screens */
/* the short-term history over x0..x1, y0..y1: `span` values across, newest at the right; the target line on top */
static void history(const mr_ui_t* ui, int x0, int x1, int y0, int y1, float lo, float hi, int span, float fade) {
    const float tgt = mr_target_lufs(ui->target);
    const int count = ui->hist_fill < span ? ui->hist_fill : span;
    float vals[MR_HIST];
    for (int k = 0; k < count; ++k) vals[k] = ui->hist[(ui->hist_pos - count + k + MR_HIST) % MR_HIST];
    const float step = (float)(x1 - x0) / (float)(span - 1);
    /* one line per stretch of sound: silence (no reading) is a gap, not a plunge to the floor that the
       smooth curve would also overshoot upward on the way in */
    for (int s = 0; s < count;) {
        if (vals[s] <= -69.95f) { ++s; continue; }
        int e = s;
        while (e + 1 < count && vals[e + 1] > -69.95f) ++e;
        if (e > s) graph(vals + s, e - s + 1, x1 - (int)((float)(count - 1 - s) * step), x1 - (int)((float)(count - 1 - e) * step),
                         y0, y1, lo, hi, 1.5f, 0.85f, fade, C_WHITE, 0);
        s = e + 1;
    }
    fill(x0, y1 - (int)((tgt - lo) / (hi - lo) * (float)(y1 - y0)), x1 - x0, 1, C_ORANGE);
}

static void scr_loud(const mr_ui_t* ui, int x, int w) {
    const mr_frame_t* f = &ui->n;   /* held numbers */
    const float tgt = mr_target_lufs(ui->target);
    const int x0 = x + 40, x1 = x + w - 40;
    char buf[48], v[16];
    fmt_db(v, sizeof v, tgt, 0);
    snprintf(buf, sizeof buf, "%s %s", mr_target_name(ui->target), v);   /* STREAMING -14 */
    head(x, w, "LOUDNESS", buf);

    /* the big number is integrated: the average since RESET, the one delivery targets mean.
       Orange is kept for true peak over and the selected window, so it stays white. */
    const int have_i = f->lufs_i > -69.95f;
    if (w > 800) {   /* full screen: the number fills the left, S M LRA TP a 2x2 grid on the right, history full width */
        fmt_db(v, sizeof v, f->lufs_i, 1);
        text(x0, 74, v, 18, C_WHITE, AL_LEFT);
        text(x0 + text_width(v, 18) + 18, 179, "LUFS I", 3, C_GREY, AL_LEFT);   /* bottoms line up at 200 */
        if (have_i) {
            const float d = f->lufs_i - tgt;
            if (fabsf(d) < 0.05f) snprintf(buf, sizeof buf, "ON TARGET");
            else snprintf(buf, sizeof buf, "%.1f LU %s TARGET", (double)fabsf(d), d > 0 ? "OVER" : "UNDER");
            text(x0, 224, buf, 3, C_GREY, AL_LEFT);
        }
        struct { const char* l; float v; int hot; } cell[4] = {
            {"S", f->lufs_s, 0}, {"M", f->lufs_m, 0}, {"LRA", f->lra, 0}, {"TP", f->tp_max, f->tp_max > -1.0f},
        };
        const int gx = x + 740, gw = (x1 - gx) / 2;
        for (int i = 0; i < 4; ++i) {
            const int cx_ = gx + (i % 2) * gw, cy = 74 + (i / 2) * 96;
            text(cx_, cy, cell[i].l, 3, C_GREY, AL_LEFT);
            if (i == 2) snprintf(v, sizeof v, "%.1f", (double)cell[i].v);
            else fmt_db(v, sizeof v, cell[i].v, 1);
            text(cx_, cy + 26, v, 7, cell[i].hot ? C_ORANGE : C_WHITE, AL_LEFT);
        }
        history(ui, x0, x1, 282, 370, tgt - 12.0f, tgt + 6.0f, MR_HIST, 0.16f);   /* 62 s */
        return;
    }
    fmt_db(v, sizeof v, f->lufs_i, 1);
    text(x0, 82, v, 14, C_WHITE, AL_LEFT);
    text(x0 + text_width(v, 14) + 16, 159, "LUFS I", 3, C_GREY, AL_LEFT);   /* bottoms line up at 180 */
    if (have_i) {   /* how far off the target: one plain line */
        const float d = f->lufs_i - tgt;
        if (fabsf(d) < 0.05f) snprintf(buf, sizeof buf, "ON TARGET");
        else snprintf(buf, sizeof buf, "%.1f LU %s TARGET", (double)fabsf(d), d > 0 ? "OVER" : "UNDER");
        text(x0, 200, buf, 3, C_GREY, AL_LEFT);
    }

    /* the secondary numbers, smaller, so the integrated value stands alone */
    struct { const char* l; float v; int hot; } col[4] = {
        {"S", f->lufs_s, 0}, {"M", f->lufs_m, 0}, {"LRA", f->lra, 0}, {"TP", f->tp_max, f->tp_max > -1.0f},
    };
    const int cw = w > 800 ? 200 : 150;
    for (int i = 0; i < 4; ++i) {
        text(x0 + i * cw, 244, col[i].l, 3, C_GREY, AL_LEFT);
        if (i == 2) snprintf(v, sizeof v, "%.1f", (double)col[i].v);
        else fmt_db(v, sizeof v, col[i].v, 1);
        text(x0 + i * cw, 268, v, 4, col[i].hot ? C_ORANGE : C_WHITE, AL_LEFT);
    }

    /* short-term history: a thin smooth line over a faint fade, the target a 1 px orange line */
    history(ui, x0, x1, 324, 370, tgt - 12.0f, tgt + 6.0f, w > 800 ? MR_HIST : MR_HIST / 2, 0.16f);   /* 62 s wide, 31 s in a half window */
}

/* HISTORY: only the short-term line, big, with a quiet scale every 6 LU around the target */
static void scr_hist(const mr_ui_t* ui, int x, int w) {
    const float tgt = mr_target_lufs(ui->target);
    char buf[24], v[16];
    fmt_db(v, sizeof v, tgt, 0);
    snprintf(buf, sizeof buf, "%s %s", mr_target_name(ui->target), v);   /* STREAMING -14 */
    head(x, w, "HISTORY * 62 S", buf);
    const int x0 = x + 80, x1 = x + w - 40, y0 = 90, y1 = 350;   /* 40 px more on the left for the scale */
    const float lo = tgt - 18.0f, hi = tgt + 6.0f;
    for (int d = -18; d <= 6; d += 6) {   /* faint guides with their LUFS value, the target itself in orange */
        const int y = y1 - (int)(((float)d + 18.0f) / 24.0f * (float)(y1 - y0));
        snprintf(v, sizeof v, "%.0f", (double)(tgt + (float)d));
        text(x + 40, y - 7, v, 2, d == 0 ? C_ORANGE : C_GREY, AL_LEFT);
        if (d != 0 && d != -18) faint(x0, y, x1 - x0, 1, C_WHITE, 0.12f);
    }
    history(ui, x0, x1, y0, y1, lo, hi, MR_HIST, 0.08f);   /* all 62 s, in a half window too; a lighter fade at this size */
}

/* RTA: the spectrum as one smooth curve over a filled fade (an analyser), with a faint
   falling peak curve above it; frequency runs in octaves, so the 31 bands are evenly spaced across */
static void scr_rta(const mr_ui_t* ui, int x, int w) {
    head(x, w, "RTA", "1/3 OCT");
    const int x0 = x + 40, x1 = x + w - 40, top = 84, bot = 330, n = MR_RTA_BANDS;
    const float lo = -60.0f, hi = 0.0f, step = (float)(x1 - x0) / (float)(n - 1);
    static float tilts[MR_RTA_BANDS];   /* 3 dB/oct, worked out once */
    if (tilts[0] == 0.0f) for (int q = 0; q < n; ++q) tilts[q] = 3.0f * log2f(mr_rta_centres[q] / 1000.0f);
    float lv[MR_RTA_BANDS], pk[MR_RTA_BANDS];
    for (int b = 0; b < n; ++b) { lv[b] = ui->f.rta[b] + tilts[b]; pk[b] = ui->rta[b] + tilts[b]; }
    static const int gb[3] = {7, 17, 27};   /* 100 Hz, 1 kHz, 10 kHz */
    static const char* const gl[3] = {"100", "1K", "10K"};
    for (int i = 0; i < 3; ++i) {
        const float gx = floorf((float)x0 + (float)gb[i] * step) + 0.5f;
        faint((int)gx, top, 1, bot - top, C_WHITE, 0.10f);
        text((int)gx, bot + 10, gl[i], 2, C_GREY, AL_CENTER);
    }
    for (int d = -12; d > -60; d -= 12) {   /* faint level guides every 12 dB */
        faint(x0, (int)((float)bot - ((float)d - lo) / (hi - lo) * (float)(bot - top)), x1 - x0, 1, C_WHITE, 0.06f);
    }
    faint(x0, bot, x1 - x0, 1, C_WHITE, 0.25f);   /* the floor */
    graph(lv, n, x0, x1, top, bot, lo, hi, 2.0f, 0.95f, 0.20f, C_WHITE, 0);
    graph(pk, n, x0, x1, top, bot, lo, hi, 1.0f, 0.35f, 0.0f, C_WHITE, 0);   /* peaks, falling 24 dB/s */
}

static void scr_phase(const mr_ui_t* ui, int x, int w) {
    const mr_frame_t* f = &ui->f;
    char v[24];
    snprintf(v, sizeof v, "CORR %+.2f", (double)ui->n.corr);
    head(x, w, "PHASE", v);
    const float cx = (float)(w > 800 ? x + w / 3 : x + w / 2), cy = 200, r = 118, d = r * 0.7071f;
    /* no grid: only the L, M and R guides */
    seg(cx, cy - r, cx, cy + r, 1.0f, 0.18f, C_WHITE);
    seg(cx - d, cy - d, cx + d, cy + d, 1.0f, 0.18f, C_WHITE);
    seg(cx + d, cy - d, cx - d, cy + d, 1.0f, 0.18f, C_WHITE);
    text((int)cx, (int)(cy - r) - 20, "M", 2, C_GREY, AL_CENTER);
    text((int)(cx - d) - 12, (int)(cy - d) - 16, "L", 2, C_GREY, AL_CENTER);
    text((int)(cx + d) + 12, (int)(cy - d) - 16, "R", 2, C_GREY, AL_CENTER);
    /* the scope: last frame faint, this one bright. Side is mirrored so L leans left, as on a goniometer. */
    if (cy + r >= (float)clip_y0 && cy - r < (float)clip_y1) {
        const float g = ui->gonio_gain;
        for (int pass = 0; pass < 2; ++pass) {
            const int8_t(*pt)[2] = pass ? f->gonio : ui->gonio_prev;
            const int cnt = pass ? f->gonio_count : ui->gonio_prev_count;
            const float op = pass ? 0.75f : 0.25f;
            for (int i = 0; i < cnt && i < MR_GONIO_POINTS; ++i) {
                float my = pt[i][1] / 127.0f * g;
                my = my > 1 ? 1 : my < -1 ? -1 : my;
                const int py = (int)(cy - my * r);
                if (py + 1 < clip_y0 || py >= clip_y1) continue;   /* not in this strip: most points, most strips */
                float sx = -pt[i][0] / 127.0f * g;
                sx = sx > 1 ? 1 : sx < -1 ? -1 : sx;
                const int px = (int)(cx + sx * r);
                blend(px, py, C_WHITE, op);
                blend(px + 1, py, C_WHITE, op * 0.5f);
                blend(px, py + 1, C_WHITE, op * 0.5f);
            }
        }
    }
    /* correlation: one thin bar from 0 */
    const float bx0 = (float)(w > 800 ? x + (int)(w * 0.62f) : x + 40) + 30, bx1 = (float)(x + w - 40) - 30;
    const float by = w > 800 ? 200.0f : 344.0f, mid = 0.5f * (bx0 + bx1);
    float c = f->corr > 1 ? 1 : f->corr < -1 ? -1 : f->corr;
    seg(bx0, by, bx1, by, 1.0f, 0.2f, C_WHITE);
    seg(mid, by - 6, mid, by + 6, 1.0f, 0.4f, C_WHITE);
    seg(mid, by, mid + c * (bx1 - mid), by, 4.0f, 1.0f, C_WHITE);
    text((int)bx0 - 30, (int)by - 7, "-1", 2, C_GREY, AL_LEFT);
    text((int)bx1 + 30, (int)by - 7, "+1", 2, C_GREY, AL_RIGHT);
}

static void scr_ppm(const mr_ui_t* ui, int x, int w) {
    const mr_frame_t* f = &ui->f;
    head(x, w, "PEAK", "DBFS");
    const float lvl[2] = {f->ppm_l, f->ppm_r};
    static const char* const nm[2] = {"L", "R"};
    const float bx0 = (float)x + 90, bx1 = (float)(x + w - 40) - 140;
    for (int c = 0; c < 2; ++c) {
        const float y = 140.0f + 80.0f * (float)c;
        char v[16];
        text(x + 40, (int)y - 14, nm[c], 4, C_GREY, AL_LEFT);
        seg(bx0, y, bx1, y, 2.0f, 0.18f, C_WHITE);   /* the track */
        float t = (lvl[c] + 48.0f) / 48.0f;
        if (t > 0) seg(bx0, y, bx0 + (t > 1 ? 1 : t) * (bx1 - bx0), y, 8.0f, 1.0f, C_WHITE);   /* thin smooth bar */
        const float th = (ui->pk_hold[c] + 48.0f) / 48.0f, hot = ui->pk_hold[c] > -1.0f;
        if (th > 0) {   /* 2 px peak-hold line */
            const float hx = bx0 + (th > 1 ? 1 : th) * (bx1 - bx0);
            seg(hx, y - 12, hx, y + 12, 2.0f, 1.0f, hot ? C_ORANGE : C_WHITE);
        }
        fmt_db(v, sizeof v, ui->pk_hold[c], 1);   /* already held 2 s */
        text(x + w - 40, (int)y - 14, v, 4, hot ? C_ORANGE : C_WHITE, AL_RIGHT);
    }
    static const float ticks[5] = {-48, -24, -12, -6, 0};
    static const char* const tl[5] = {"-48", "-24", "-12", "-6", "0"};
    for (int i = 0; i < 5; ++i)
        if (w > 800 || i != 3)   /* -6 crowds -12 and 0 in a half window */
            text((int)(bx0 + (ticks[i] + 48.0f) / 48.0f * (bx1 - bx0)), 290, tl[i], 2, C_GREY, AL_CENTER);
}

/* VU needle angle for d VU: radians from straight up, -46 deg at -20 VU to +46 deg at +3 VU, linear in voltage */
static float vu_angle(float d) {
    float v = powf(10.0f, d / 20.0f);
    if (v > 1.5f) v = 1.5f;   /* pinned just past +3 */
    return (-46.0f + 92.0f * (v - 0.1f) / (1.4125f - 0.1f)) * 3.14159265f / 180.0f;
}

static void scr_vu(const mr_ui_t* ui, int x, int w) {
    const mr_frame_t* f = &ui->f;
    head(x, w, "VU", "-18 DBFS = 0");
    const float vu[2] = {f->vu_l + 18.0f, f->vu_r + 18.0f};   /* 0 VU = -18 dBFS */
    static const char* const nm[2] = {"L", "R"};
    const float R = w > 800 ? 170.0f : 132.0f;
    /* centred between the header (61) and the bottom margin (360): the block runs from the scale
       numbers (R + 31 above the pivot) to the L / R label (43 below it) */
    const float cy = 210.5f + (R - 12.0f) / 2.0f;
    for (int c = 0; c < 2; ++c) {
        const float cx = (float)x + (float)w * (c ? 0.719f : 0.281f);   /* 180 and 460 px into a half window */
        arc(cx, cy, R, vu_angle(-20), vu_angle(0), 1.5f, 0.22f, C_WHITE);   /* thin and quiet */
        arc(cx, cy, R, vu_angle(0), vu_angle(3), 3.0f, 1.0f, C_ORANGE);    /* the red zone */
        for (int e = 0; e < 2; ++e) {   /* its round ends */
            const float a = vu_angle(e ? 3.0f : 0.0f);
            seg(cx + sinf(a) * R, cy - cosf(a) * R, cx + sinf(a) * R, cy - cosf(a) * R, 3.0f, 1.0f, C_ORANGE);
        }
        static const float tk[5] = {-20, -10, -5, 0, 3};
        for (int k = 0; k < 5; ++k) {   /* five ticks */
            const float a = vu_angle(tk[k]);
            seg(cx + sinf(a) * R, cy - cosf(a) * R, cx + sinf(a) * (R - 12), cy - cosf(a) * (R - 12), 2.0f,
                tk[k] > 0 ? 1.0f : 0.7f, tk[k] > 0 ? C_ORANGE : C_WHITE);
        }
        static const float sv[3] = {-20, 0, 3};
        static const char* const sl[3] = {"-20", "0", "+3"};
        for (int k = 0; k < 3; ++k) {   /* three scale numbers */
            const float a = vu_angle(sv[k]);
            text((int)(cx + sinf(a) * (R + 24)), (int)(cy - cosf(a) * (R + 24)) - 7, sl[k], 2,
                 sv[k] > 0 ? C_ORANGE : C_GREY, AL_CENTER);
        }
        const float a = vu_angle(vu[c] < -40.0f ? -40.0f : vu[c]);
        seg(cx + sinf(a) * 18, cy - cosf(a) * 18, cx + sinf(a) * (R - 4), cy - cosf(a) * (R - 4), 2.0f, 1.0f, C_WHITE);
        seg(cx, cy, cx, cy, 8.0f, 1.0f, C_WHITE);   /* the pivot */
        text((int)cx, (int)cy + 22, nm[c], 3, C_GREY, AL_CENTER);
    }
}

/* NODES: one upright bar per track, a quiet scale on the left, the target in orange, names small and diagonal */
static void scr_nodes(const mr_ui_t* ui, int x, int w) {
    const mr_frame_t* f = &ui->f;
    char buf[32], v[16];
    snprintf(buf, sizeof buf, "NODES %d", f->node_count);
    head(x, w, buf, "LUFS S");
    if (f->node_count == 0) {
        text(x + w / 2, 160, "NO NODES YET", 5, C_WHITE, AL_CENTER);
        text(x + w / 2, 220, "PUT MR NODE ON A TRACK", 3, C_GREY, AL_CENTER);
        return;
    }
    const int n = f->node_count > MR_MAX_NODES ? MR_MAX_NODES : f->node_count;
    const float x0 = (float)x + 80, x1 = (float)(x + w - 40), top = 96, bot = 262, lo = -40, hi = 0;
    const float tgt = mr_target_lufs(ui->target);
    for (int d = -40; d <= 0; d += 10) {   /* the scale */
        const float y = bot - ((float)d - lo) / (hi - lo) * (bot - top);
        snprintf(v, sizeof v, "%d", d);
        text(x + 40, (int)y - 7, v, 2, C_GREY, AL_LEFT);
        if (d > -40) faint((int)x0, (int)y, (int)(x1 - x0), 1, C_WHITE, 0.10f);
    }
    faint((int)x0, (int)bot, (int)(x1 - x0), 1, C_WHITE, 0.25f);   /* the floor */
    const float slot = (x1 - x0) / (float)n, bw = slot >= 40 ? 10.0f : 6.0f;
    for (int i = 0; i < n; ++i) {
        const mr_node_t* nd = &f->nodes[i];
        const float cx = floorf(x0 + ((float)i + 0.5f) * slot);   /* on a pixel edge, even width: crisp sides */
        float t = (nd->lufs_s - lo) / (hi - lo);
        if (t > 0.02f) {
            const float y = bot - (t > 1 ? 1 : t) * (bot - top);
            seg(cx, bot - bw / 2, cx, fminf(y + bw / 2, bot - bw / 2), bw, 1.0f, nd->lufs_s > tgt ? C_WHITE : C_BAR);
        }
        if (slot >= 64) {   /* room for the held value above the bar */
            fmt_db(v, sizeof v, ui->n.nodes[i].lufs_s, 1);
            text((int)cx, (int)top - 24, v, 2, C_WHITE, AL_CENTER);
        }
        char name[MR_NODE_NAME_LEN + 1];
        memcpy(name, nd->name, MR_NODE_NAME_LEN);
        name[MR_NODE_NAME_LEN] = 0;
        for (int k = (int)strlen(name) - 1; k >= 0 && name[k] == ' '; --k) name[k] = 0;   /* no trailing gap before the bar */
        text_diag(cx + 4, bot + 10, name, 1.8f, C_GREY);
    }
    const float ty = bot - (tgt - lo) / (hi - lo) * (bot - top);
    fill((int)x0 - 6, (int)ty, (int)(x1 - x0) + 6, 1, C_ORANGE);   /* the target, over the bars */
}

/* rows ya .. yb (inclusive) of column x in k, with fill()'s dot texture (d on every 4th row and column);
   colours packed by the caller, so a screen of upright 1 px spans costs no colour maths */
static void vspan(int x, int ya, int yb, px_t k, px_t d) {
    if (ya < clip_y0) ya = clip_y0;
    if (yb > clip_y1 - 1) yb = clip_y1 - 1;
    const int col = (x & 3) == 0;
    for (int j = ya; j <= yb; ++j) put_px(x, j, col || (j & 3) == 0 ? d : k);
}

/* SCOPE. WAVE: the newest samples as one smooth line, standing still on a rising zero crossing 10 % in.
   STREAM: the slices' lowest and highest samples scrolling, newest at the right, R grey under L.
   AUTO zoom: WAVE takes the plugin's own scaling (scope_shift), STREAM the loudest slice in view. */
static void scr_scope(const mr_ui_t* ui, int x, int w) {
    const mr_frame_t* f = &ui->f;
    const int span = ui->scope_span % MR_SCOPE_SPANS, wave = span < SCOPE_WAVE_SPANS, side = x > 0;
    const float secs = k_span_s[span];
    const int fives = span == 1 || span == 4;   /* 5 ms, 0.5 s: ticks in fifths keep the labels round */
    const int x0 = x + 40, x1 = x + w - 40, yc = 210, amp = 110, top = yc - amp, bot = yc + amp;
    const int nt = (w > 800 ? 2 : 1) * (fives ? 5 : 4);
    const int zoom = ui->scope_zoom % MR_SCOPE_ZOOMS;
    char r[24], v[16];

    /* guides first: the middle line, dashed full scale, the time ticks */
    faint(x0, yc, x1 - x0, 1, C_WHITE, 0.18f);
    for (int i = x0; i < x1; i += 8) {
        faint(i, top, 2, 1, C_WHITE, 0.22f);
        faint(i, bot, 2, 1, C_WHITE, 0.22f);
    }
    for (int i = 0; i <= nt; ++i) {
        const int gx = x0 + (x1 - x0) * i / nt;
        faint(gx, bot + 14, 1, 6, C_WHITE, 0.22f);
        if (wave) {
            const float t = secs * 1000.0f * (float)i / (float)nt;
            snprintf(v, sizeof v, "%g", (double)t);   /* 0, 2.5, 5, 7.5, 10 */
        } else if (i == nt) snprintf(v, sizeof v, "NOW");
        else snprintf(v, sizeof v, "-%g", (double)(secs * (float)(nt - i) / (float)nt));
        text(gx, bot + 28, v, 2, C_GREY, i == 0 ? AL_LEFT : i == nt ? AL_RIGHT : AL_CENTER);
    }

    if (wave) {
        const float hz = f->scope_hz > 0 ? f->scope_hz : 24000.0f;
        int n = (int)(secs * hz + 0.5f);
        if (n < 8) n = 8;
        if (n > MR_SCOPE_POINTS / 2) n = MR_SCOPE_POINTS / 2;   /* the older half is room to find the trigger */
        const int pre = n / 10, sh = f->scope_shift > 4 ? 4 : f->scope_shift;
        /* the trigger, once per picture: of the rising zero crossings (after a real swing below zero, not noise),
           the one whose trace looks most like the last picture's. Overtones cross zero several times a cycle, so
           "the newest crossing" hops between them and the trace jitters sideways. */
        static struct { unsigned frame; int x0, n, start, locked, have; float frac, prev[MR_SCOPE_POINTS / 2 + 1]; } tg[2];
        if (tg[side].frame != frame_no || tg[side].x0 != x0 || tg[side].n != n) {
            const int have = tg[side].have && tg[side].n == n;
            const float k = 1.0f / (float)(1 << sh);   /* compare as sound level: the stored scale changes with shift */
            float best = 1e30f;
            int st = MR_SCOPE_POINTS - 2 - n, lk = 0;
            float fr = 0;
            for (int i = MR_SCOPE_POINTS - 1 - (n - pre); i > pre && i >= 16; --i) {
                if (f->scope[i - 1] >= 0 || f->scope[i] < 0) continue;
                int swing = 0;
                for (int j = i - 16; j < i && !swing; ++j) swing = f->scope[j] <= -8;
                if (!swing) continue;
                /* between samples: where the line crosses zero, so the trace doesn't step a whole sample (~5 px) */
                const float c = (float)-f->scope[i - 1] / (float)(f->scope[i] - f->scope[i - 1]);
                if (!have) { st = i - 1 - pre; fr = c; lk = 1; break; }   /* nothing to match yet: the newest */
                float d = 0;
                for (int j = 0; j <= n && d < best; ++j) { const float e = (float)f->scope[i - pre + j] * k - tg[side].prev[j]; d += e * e; }
                if (d < best) { best = d; st = i - 1 - pre; fr = c; lk = 1; }   /* ties keep the newer */
            }
            for (int j = 0; j <= n; ++j) tg[side].prev[j] = ((float)f->scope[st + j] + fr * (float)(f->scope[st + j + 1] - f->scope[st + j])) * k;
            tg[side].frame = frame_no; tg[side].x0 = x0; tg[side].n = n; tg[side].have = 1;
            tg[side].start = st; tg[side].locked = lk; tg[side].frac = fr;
        }
        const int start = tg[side].start, locked = tg[side].locked;
        const float gain = (zoom ? (float)(1 << (zoom - 1)) : fmaxf(1.0f, ui->scope_z)) / (float)(1 << sh);   /* times stored / 127 */
        static float vals[2][MR_SCOPE_POINTS / 2 + 1];   /* per window, steady through the strips: graph() caches on it */
        for (int i = 0; i <= n; ++i) vals[side][i] = tg[side].prev[i] * (float)(1 << sh) / 127.0f * gain;
        graph(vals[side], n + 1, x0, x1, top, bot, -1.0f, 1.0f, 2.0f, 1.0f, 0.0f, C_WHITE, 1);   /* zoomed past full scale: cut off, not flattened */
        if (sh == 0)   /* at full scale: the sound reached 0 dBFS */
            for (int i = 0; i <= n; ++i)
                if (f->scope[start + i] >= 127 || f->scope[start + i] <= -127) {
                    const int px = x0 + (x1 - x0) * i / n;
                    fill(px - 1, top - 7, 3, 3, C_ORANGE);
                    fill(px - 1, bot + 5, 3, 3, C_ORANGE);
                }
        /* the trigger: an arrow at the zero line, orange while locked, and a dotted line where it sits */
        for (int k = -5; k <= 5; ++k) fill(x0 - 16, yc + k, 9 - (k < 0 ? -k : k) * 8 / 5, 1, locked ? C_ORANGE : C_GREY);
        if (locked)
            for (int y = top; y < bot; y += 8) faint(x0 + (x1 - x0) * pre / n, y, 1, 3, C_ORANGE, 0.35f);
        text(x0, 374, "L+R", 2, C_WHITE, AL_LEFT);
    } else {
        const int cols = x1 - x0, cnt = (int)(secs * 60.0f * MR_WAVE_SLICES);
        const int have = ui->wave_fill < cnt ? ui->wave_fill : cnt;
        /* each column's lowest and highest point per channel, worked out once per frame, not per strip */
        typedef struct { unsigned frame; int span, zoom, x0, g; int16_t lh[MR_W][2][2]; uint8_t clip[MR_W]; } cols_t;
        static cols_t cache[2];
        cols_t* cc = &cache[side];
        if (cc->frame != frame_no || cc->span != span || cc->zoom != zoom || cc->x0 != x0) {
            int pk = 1;
            for (int a = 0; a < have; ++a) {
                const int16_t(*s)[2] = ui->wave_hist[(ui->wave_pos - 1 - a + MR_WAVE_HIST) % MR_WAVE_HIST];
                for (int c = 0; c < 2; ++c) {
                    if (-s[c][0] > pk) pk = -s[c][0];
                    if (s[c][1] > pk) pk = s[c][1];
                }
            }
            int g = 1;
            if (zoom) g = 1 << (zoom - 1);
            else while (g < 16 && pk * (g * 2) <= 32767) g *= 2;
            for (int c = 0; c < cols; ++c) {
                int a0 = (int)((long)(cols - 1 - c) * cnt / cols), a1 = (int)((long)(cols - c) * cnt / cols);
                if (a1 <= a0) a1 = a0 + 1;
                int lo[2] = {0, 0}, hi[2] = {0, 0}, clip = 0;
                for (int a = a0; a < a1 && a < have; ++a) {
                    const int16_t(*s)[2] = ui->wave_hist[(ui->wave_pos - 1 - a + MR_WAVE_HIST) % MR_WAVE_HIST];
                    for (int ch = 0; ch < 2; ++ch) {
                        if (s[ch][0] < lo[ch]) lo[ch] = s[ch][0];
                        if (s[ch][1] > hi[ch]) hi[ch] = s[ch][1];
                        if (s[ch][0] <= -32767 || s[ch][1] >= 32767) clip = 1;
                    }
                }
                for (int ch = 0; ch < 2; ++ch) {   /* to rows, clamped to full scale */
                    const int yh = yc - (int)((long)hi[ch] * g * amp / 32767), yl = yc - (int)((long)lo[ch] * g * amp / 32767);
                    cc->lh[c][ch][0] = (int16_t)(yh < top ? top : yh);
                    cc->lh[c][ch][1] = (int16_t)(yl > bot ? bot : yl);
                }
                cc->clip[c] = (uint8_t)clip;
            }
            cc->frame = frame_no; cc->span = span; cc->zoom = zoom; cc->x0 = x0; cc->g = g;
        }
        if (bot >= clip_y0 && top < clip_y1) {   /* L in front; R only where it reaches past L */
            const px_t lk = pack(C_BAR), ld = pack((rgb_t){(uint8_t)(C_BAR.r * 0.62f), (uint8_t)(C_BAR.g * 0.62f), (uint8_t)(C_BAR.b * 0.62f)});
            const px_t rk = pack(C_GREY), rd = pack((rgb_t){(uint8_t)(C_GREY.r * 0.62f), (uint8_t)(C_GREY.g * 0.62f), (uint8_t)(C_GREY.b * 0.62f)});
            for (int c = 0; c < cols; ++c) {
                const int lt = cc->lh[c][0][0], lb = cc->lh[c][0][1], rt = cc->lh[c][1][0], rb = cc->lh[c][1][1];
                vspan(x0 + c, lt, lb, lk, ld);
                if (rt < lt) vspan(x0 + c, rt, lt - 1, rk, rd);
                if (rb > lb) vspan(x0 + c, lb + 1, rb, rk, rd);
            }
        }
        for (int c = 0; c < cols; ++c)
            if (cc->clip[c]) {
                fill(x0 + c - 1, top - 7, 3, 3, C_ORANGE);
                fill(x0 + c - 1, bot + 5, 3, 3, C_ORANGE);
            }
        text(x0, 374, "L", 2, C_WHITE, AL_LEFT);
        text(x0 + 22, 374, "R", 2, C_GREY, AL_LEFT);
        text(x1, 374, "PEAKS", 2, C_GREY, AL_RIGHT);
    }
    const char* name = k_span_names[span];
    snprintf(r, sizeof r, "%s   %s", strchr(name, ' ') + 1, k_zoom_names[zoom]);   /* "10 MS   AUTO": two tap targets */
    head(x, w, wave ? "SCOPE  WAVE" : "SCOPE  STREAM", r);
}

/* ------------------------------------------------------------------ TUNE */

static const rgb_t C_GREEN = {0x2F, 0xD4, 0x6F};
static rgb_t mixc(rgb_t a, rgb_t b, float k) {
    return (rgb_t){(uint8_t)(a.r + (b.r - a.r) * k), (uint8_t)(a.g + (b.g - a.g) * k), (uint8_t)(a.b + (b.b - a.b) * k)};
}
/* dot text centred on cx, squeezed sideways by k (a drum turning away), at brightness a */
static void text_sq(float cx, int y, const char* s, int p, rgb_t c, float k, float a) {
    const float adv = 6.0f * (float)p * k, x0 = cx - ((float)strlen(s) * 6.0f * (float)p - (float)p) * k / 2.0f;
    const int d = p <= 2 ? p : p - 1, dw = (int)((float)d * k + 0.5f) > 1 ? (int)((float)d * k + 0.5f) : 1;
    for (int n = 0; s[n]; ++n) {
        int ch = (unsigned char)s[n];
        if (ch < 32 || ch > 95) ch = '?';
        const uint8_t* g = mr_font5x7[ch - 32];
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 5; ++col)
                if (g[row] & (0x10 >> col)) faint((int)(x0 + (float)n * adv + (float)(col * p) * k), y + row * p, dw, d, c, a);
    }
}
/* motion blur: a smear from xa (faded out) to xb (full a) */
static void smear(float xa, float xb, int y, int h, rgb_t c, float a) {
    const int i0 = (int)fminf(xa, xb), i1 = (int)fmaxf(xa, xb);
    for (int i = i0; i <= i1; ++i) {
        const float t = (float)(xb > xa ? i - i0 : i1 - i) / (float)(i1 - i0 + 1);
        faint(i, y, 1, h, c, a * t);
    }
}

/* the vernier on a drum: cents on top slide with the pitch; under them fixed ticks 0.9 cent apart, and the one that
   lines up with a cent is lit: that number is the tenths. X0 = the pointer, S = px per cent (flat), y = where the
   scales meet, half = how far it reaches each side; labels at pitch lp, every `every` cents */
typedef struct { float x, k; } drum_t;
static int drum(float X0, float R, float xf, drum_t* o) {
    const float A = 1.25f, a = xf / R;
    if (fabsf(a) > A) return 0;
    o->x = X0 + R * sinf(a), o->k = cosf(a);
    return 1;
}
static void vernier(const mr_ui_t* ui, float X0, float S, int y, float half, int lp, int every, int note) {
    const float A = 1.25f, R = half / sinf(A), T = 0.06f;   /* T: the shutter, for the blur */
    const float d = note ? ui->tune_d : 0.0f, v = note ? ui->tune_v : 0.0f;
    const rgb_t acc = ui->tune_lock ? C_GREEN : C_ORANGE;
    #define LUM(k) powf(k, 1.3f)   /* darker as it turns away */
    if (y - 44 - 7 * lp - 12 < clip_y1 && y - 44 >= clip_y0 - 60) {   /* cents: slide with the pitch, blurred by their speed */
        const float back = v * T * S, reach = R * A / S + 2.0f;
        char buf[16];
        for (int i = (int)floorf(d - reach); i <= (int)ceilf(d + reach); ++i) {
            drum_t p, q;
            const float xf = ((float)i - d) * S;
            if (!drum(X0, R, xf, &p)) continue;
            const float L = drum(X0, R, xf + back, &q) ? fabsf(q.x - p.x) : 0.0f, sharp = fminf(1.0f, 3.0f / fmaxf(L, 3.0f));
            const rgb_t col = i == 0 ? C_WHITE : C_GREY;
            if (L > 2) smear(q.x, p.x, y - 44, 40, col, LUM(p.k) * fminf(1.0f, 6.0f / L));
            const int w = (int)fmaxf(1.0f, 2.0f * p.k + 0.5f);
            faint((int)(p.x - (float)w / 2.0f + 0.5f), y - 44, w, 40, col, LUM(p.k) * (0.35f + 0.65f * sharp));
            if (i == 0) snprintf(buf, sizeof buf, "0");
            else snprintf(buf, sizeof buf, "%c%d", i > 0 ? '+' : '-', abs(i));
            char nb[16];   /* the next one out is at least as long */
            snprintf(nb, sizeof nb, "+%d", abs(i) + every);
            const float room = (float)text_width(nb, lp) + 10.0f / fmaxf(p.k, 0.05f);   /* squeezed, it needs this much flat */
            const int fits = room < S * (float)every ? i % every == 0 : room < 2.0f * S * (float)every && i % (2 * every) == 0;
            if (fits && p.k > 0.5f) {   /* a label that won't fit: every other one */
                text_sq(p.x, y - 56 - 7 * lp + lp, buf, lp, col, p.k, LUM(p.k) * (0.25f + 0.75f * sharp));
            }
        }
    }
    /* tenths: every tick that lines up is lit, so the lights flow on as the pitch moves; the one to read sits
       between the pointer and 10, on the pitch's side, the others dimmer */
    const int side = d < 0 ? -1 : 1, span = (int)floorf(R * A / (0.9f * S));
    const float lb = 10.0f * v * T * 0.9f * S;   /* how far a light moves during the shutter (10x the cents) */
    for (int pass = 0; pass < 2; ++pass)   /* the lights' blur first, then the ticks over it */
        for (int j = -span; j <= span; ++j) {
            drum_t p;
            if (!drum(X0, R, (float)j * 0.9f * S, &p)) continue;
            const float vv = (float)j * 0.9f + d, dd = fabsf(vv - roundf(vv)), near = fmaxf(0.0f, 1.0f - dd / 0.1f);
            const int main_ = j * side >= 0 && abs(j) < 10;
            const float k = j == 0 || !note ? 0.0f : near * (main_ ? 1.0f : 0.4f);
            if (pass == 0) {
                drum_t q;
                if (k > 0.02f && drum(X0, R, (float)j * 0.9f * S - lb, &q) && fabsf(q.x - p.x) >= 3)
                    smear(q.x, p.x, y + 4, 40, acc, 0.8f * k * fminf(1.0f, 16.0f / fabsf(q.x - p.x)) * LUM(p.k));
                continue;
            }
            const rgb_t col = j == 0 ? (ui->tune_lock ? C_GREEN : C_WHITE) : k > 0 ? mixc(C_GREY, acc, k) : C_GREY;
            const int w = (int)fmaxf(1.0f, (j == 0 ? 4.0f : 2.0f + 2.0f * k) * p.k + 0.5f), ht = j == 0 ? 58 : 40;
            faint((int)(p.x - (float)w / 2.0f + 0.5f), y + 4, w, ht, col, j == 0 ? 1.0f : fmaxf(LUM(p.k), k));
            if (k > 0.05f && main_) faint((int)p.x - 1, y - 6, 2, 12, acc, k);
            if ((j % 5 == 0 && abs(j) <= 10) || (main_ && k > 0.5f)) {
                char buf[16];
                snprintf(buf, sizeof buf, "%d", abs(j));
                const rgb_t lc = main_ && k > 0.5f ? acc : j == 0 && ui->tune_lock ? C_GREEN : C_GREY;
                text_sq(p.x, y + 88 - 7 * lp + lp, buf, lp, lc, p.k, j == 0 ? 1.0f : fmaxf(LUM(p.k), k));
            }
        }
    #undef LUM
}

/* TUNE: the note on the left, and the vernier: a ruler of cents that slides with the pitch over fixed ticks 0.9 cent
   apart; where they line up is the tenth. Green when in tune. */
static void scr_tune(const mr_ui_t* ui, int x, int w) {
    static const char* const names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const mr_frame_t* f = &ui->f;
    const int wide = w > 800, x0 = x + 40, x1 = x + w - 40, st = f->tune_state, note = st == 1;
    char buf[24];
    snprintf(buf, sizeof buf, "A = %d", (int)mr_tune_ref_hz(ui->tune_ref));
    head(x, w, "TUNE", buf);
    if (wide) vernier(ui, (float)(x + 790), 49.0f, 232, 455.0f, 3, 1, note);
    else vernier(ui, (float)(x + 320), 27.0f, 290, 280.0f, 2, 2, note);

    if (!note) {   /* no guess, and the scale stands at 0 */
        const int p = wide ? 4 : 3, y = wide ? 100 : 110;
        text(x0, y, st == 2 ? "NOT A" : "PLAY", p, C_GREY, AL_LEFT);
        text(x0, y + p * 10, st == 2 ? "SINGLE NOTE" : "A NOTE", p, C_GREY, AL_LEFT);
        if (st == 2) text(x0, y + p * 20 + 6, "SOLO ONE TRACK", 2, C_GREY, AL_LEFT);
        return;
    }
    const mr_frame_t* hn = ui->n.tune_state == 1 ? &ui->n : f;   /* Hz held, so it can be read */
    const char* nm = names[f->tune_midi % 12];
    char oct[8], c[16];
    snprintf(oct, sizeof oct, "%d", f->tune_midi / 12 - 1);
    snprintf(c, sizeof c, "%+.1f", (double)(fabsf(ui->tune_shown) < 0.05f ? 0.0f : ui->tune_shown));
    const rgb_t nc = ui->tune_lock ? C_GREEN : C_WHITE;
    const int P = wide ? 21 : 12, Q = wide ? 7 : 5, ny = wide ? 84 : 112, gap = wide ? 14 : 10;
    text(x0, ny, nm, P, nc, AL_LEFT);
    text(x0 + text_width(nm, P) + gap, ny + P * 7 - Q * 7, oct, Q, nc, AL_LEFT);
    snprintf(buf, sizeof buf, wide ? "%.2f HZ" : "%.1f HZ", (double)hn->tune_hz);
    if (wide) {
        if (ui->tune_lock) text(x0, 284, "IN TUNE", 4, C_GREEN, AL_LEFT);
        else text(x0, 274, c, 6, C_WHITE, AL_LEFT);
        text(x0, 354, buf, 3, C_GREY, AL_LEFT);
    } else {
        if (ui->tune_lock) text(x1, 162, "IN TUNE", 4, C_GREEN, AL_RIGHT);
        else text(x1, 157, c, 5, C_WHITE, AL_RIGHT);
        text(x1, 106, buf, 2, C_GREY, AL_RIGHT);
    }
}

/* ------------------------------------------------------------------ PIP, the hidden bear (see mr/pet.h) */
/* drawn the way the box draws: dots on the same 40 px margins, the same header, white, grey and orange */
static const rgb_t C_DG = {0x3C, 0x3C, 0x39}, C_DD = {0x1E, 0x1E, 0x1C}, C_RED = {0xFF, 0x2A, 0x1A},
                   C_RED_DIM = {0x7A, 0x1A, 0x12}, C_OR_DIM = {0x7A, 0x2A, 0x08};

/* a round dot centred at (cx, cy) */
static void disc(float cx, float cy, float r, rgb_t c) {
    if (cy + r < (float)clip_y0 || cy - r >= (float)clip_y1) return;
    for (int j = (int)(cy - r); j <= (int)(cy + r); ++j) {
        const float dy = (float)j + 0.5f - cy, h = r * r - dy * dy;
        if (h < 0) continue;
        const float hw = sqrtf(h);
        const int a = (int)lroundf(cx - hw), b = (int)lroundf(cx + hw);
        if (b > a) fill(a, j, b - a, 1, c);
    }
}

/* a little picture: '#' in c, 'o' in o, one dot every p px from its top left */
static void bits(const char* const* rows, int n, float ox, float oy, float p, rgb_t c, rgb_t o) {
    for (int j = 0; j < n; ++j)
        for (int i = 0; rows[j][i]; ++i)
            if (rows[j][i] == '#' || rows[j][i] == 'o') disc(ox + (float)i * p, oy + (float)j * p, p * 0.42f, rows[j][i] == '#' ? c : o);
}

#define ROWS(a) a, (int)(sizeof a / sizeof a[0])
static const char* const k_head[] = {"..###..........###..", ".#...#........#...#.", ".#.oo.########.oo.#.", "..#..#........#..#..",
    "...#............#...", "..#..............#..", ".#................#.", ".#................#.", "#..................#",
    "#..................#", "#..................#", ".#................#.", "..#..............#..", "...##..........##...",
    ".....##########.....", "......##....##......"};
static const char* const k_honey[] = {".oooooo.", "o######o", ".######.", "##oooo##", "#oo##oo#", "#o#oo#o#", "##oooo##", ".######."};
static const char* const k_berry[] = {"..##.", ".#o#.", "#ooo#", "#ooo#", ".###."};
static const char* const k_note[] = {"..##", "..#.", "..#.", "###.", "###."};
static const char* const k_cross[] = {".o.", "ooo", ".o."};
static const char* const k_zz[] = {"####", "..#.", ".#..", "####"};
static const char* const k_heart[] = {".#.#.", "#####", "#####", ".###.", "..#.."};
static const char* const k_tear[] = {".#", "##"};
static const char* const k_broken[] = {".#.#.", "##.##", "#.###", ".#.#.", "..#.."};
static const char* const k_bottle[] = {".##.", "oooo", "####", "#oo#", "#oo#", "####"};
static const char* const k_stone[] = {".######.", "#......#", "#..##..#", "#.####.#", "#..##..#", "#..##..#", "#......#", "#......#", "########"};
static const char* const k_flower[] = {".o.", "o#o", ".o.", ".#."};
/* a small great wave, curling the way it rolls (left to right): '#' its white edge, '+' the grey water, 'o' foam */
static const char* const k_wave[] = {"...........####....", "........###++++##..", "......##++####++#..", ".....#++##....#+#o.",
    "....#++#.......#oo.", "...#+++#........o..", "..#++++#...........", ".#+++++##..........", "#++++++++#.........",
    "#+++++++++##.......", "##############....."};

enum { EY_OPEN, EY_HAPPY, EY_CLOSED, EY_SAD, EY_BIG, EY_X, EY_SIDE };
enum { MO_SMILE, MO_OPEN, MO_FLAT, MO_FROWN, MO_O };
typedef struct { int n; int8_t d[13][2]; } pts_t;
static const pts_t k_eyes[] = {
    {4, {{0, 0}, {1, 0}, {0, 1}, {1, 1}}}, {4, {{-1, 1}, {0, 0}, {1, 0}, {2, 1}}}, {4, {{-1, 1}, {0, 1}, {1, 1}, {2, 1}}},
    {4, {{-1, 0}, {0, 1}, {1, 1}, {2, 1}}},
    {13, {{-1, -1}, {0, -1}, {1, -1}, {2, -1}, {-1, 0}, {2, 0}, {-1, 1}, {2, 1}, {-1, 2}, {0, 2}, {1, 2}, {2, 2}, {0, 0}}},
    {8, {{-1, -1}, {2, -1}, {0, 0}, {1, 1}, {-1, 2}, {2, 2}, {1, 0}, {0, 1}}}, {4, {{0, 0}, {1, 0}, {0, 1}, {1, 1}}}};
static const pts_t k_mouths[] = {{4, {{8, 10}, {11, 10}, {9, 11}, {10, 11}}}, {6, {{8, 10}, {11, 10}, {8, 11}, {11, 11}, {9, 12}, {10, 12}}},
    {4, {{8, 11}, {9, 11}, {10, 11}, {11, 11}}}, {4, {{9, 10}, {10, 10}, {8, 11}, {11, 11}}},
    {6, {{9, 10}, {10, 10}, {8, 11}, {11, 11}, {9, 12}, {10, 12}}}};

/* Pip itself: 20 x 16 dots of pitch p, standing on `base`, centred on cx */
static float girth(float fat, int row) {   /* how far the outline goes out (fat > 0) or in: the cheeks most, the ears least */
    static const float g[16] = {0.3f, 0.3f, 0.35f, 0.45f, 0.6f, 0.75f, 0.9f, 1, 1, 1, 1, 1, 1, 1, 0.95f, 0.6f};
    return 1 + fat * (fat > 0 ? 0.26f : 0.27f) * g[row];
}

/* fat: -1 skin and bones .. 1 a ball */
static void bear(float cx, float base, float p, int eyes, int mouth, float dy, int look, rgb_t c, rgb_t ear, int phones, float fat) {
    const float ox = cx - 9.5f * p, oy = base - 15.6f * p + dy, r = p * 0.42f;
    for (int j = 0; j < 16; ++j)
        for (int i = 0; i < 20; ++i)
            if (k_head[j][i] != '.') disc(cx + ((float)i - 9.5f) * p * girth(fat, j), oy + (float)j * p, r, k_head[j][i] == '#' ? c : ear);
    for (int e = 0; e < 2; ++e)
        for (int k = 0; k < k_eyes[eyes].n; ++k)
            disc(ox + (float)((e ? 13 : 5) + k_eyes[eyes].d[k][0] + (eyes == EY_SIDE ? look : 0)) * p, oy + (float)(6 + k_eyes[eyes].d[k][1]) * p, r, c);
    static const int8_t nose[6][2] = {{9, 8}, {10, 8}, {8, 9}, {9, 9}, {10, 9}, {11, 9}};
    for (int k = 0; k < 6; ++k) disc(ox + nose[k][0] * p, oy + nose[k][1] * p, r, c);
    for (int k = 0; k < k_mouths[mouth].n; ++k) disc(ox + k_mouths[mouth].d[k][0] * p, oy + k_mouths[mouth].d[k][1] * p, r, c);
    static const int8_t cheek[4] = {2, 3, 16, 17};
    for (int k = 0; k < 4; ++k) disc(cx + (cheek[k] - 9.5f) * p * girth(fat, 9), oy + 9 * p, r, C_ORANGE);
    if (phones) {   /* the adult's headphones */
        for (int i = 4; i < 16; ++i) disc(ox + i * p, oy - p, r, C_GREY);
        static const int8_t side[4] = {-1, 0, 19, 20};
        for (int y = 6; y < 11; ++y) for (int k = 0; k < 4; ++k) disc(cx + (side[k] - 9.5f) * p + (side[k] < 9 ? -1 : 1) * 9.5f * p * (girth(fat, y) - 1), oy + y * p, r, C_ORANGE);
    }
}

static void ground(int a, int b, int y, int red) {
    for (int i = a; i < b; i += 14) disc((float)i, (float)y, red ? 3.0f : 2.5f, red ? C_RED : C_DG);
}

static int pet_clip(const mr_pet_t* p) { return p->t - p->clip_t < 2.0f && p->s.alive && p->s.light; }
static int blink8(const mr_pet_t* p) { return (int)(p->t * 8.0f) & 1; }

/* the box's header, with Pip's status on the right: CLIP (red) when the sound clips, as HOLD shows in orange */
static void pet_head(const mr_pet_t* p, int x, int w, const char* l, const char* r, rgb_t rc) {
    text(x + 40, 40, l, 3, C_GREY, AL_LEFT);
    if (p->s.alive && p->s.stage != MR_PET_EGG && (p->s.bond > 0.6f || p->s.bond < -0.3f)) {   /* how it feels about you */
        const float hx = (float)(x + 40 + text_width(l, 3) + 14);
        if (p->s.bond > 0.6f) bits(ROWS(k_heart), hx, 41, 4, C_ORANGE, C_ORANGE);
        else bits(ROWS(k_broken), hx, 41, 4, C_GREY, C_GREY);
    }
    if (pet_clip(p)) text(x + w - 40, 40, "CLIP", 3, blink8(p) ? C_RED : C_RED_DIM, AL_RIGHT);
    else if (r) text(x + w - 40, 40, r, 3, rc, AL_RIGHT);
}

static const float k_wave_s = 2.2f;
static float wave_x(const mr_pet_t* p, float cx, float pp) {   /* the wave's left edge */
    float k = (p->t - p->clean_t) / k_wave_s;
    k = k > 1 ? 1 : k;
    return cx - 30 * pp + k * k * (3 - 2 * k) * 48 * pp;
}

static void pet_draw(const mr_pet_t* P, float cx, float base, float p, int m, int left, int right) {
    const float t = P->t;
    const int wave = t - P->clean_t < k_wave_s;
    /* FULL is its body: it fills out as it eats, over the meal */
    const float meal = (t - P->eat_t) / 1.6f, full = P->s.full - P->ate * (meal < 1 ? 1 - meal : 0);
    const float fat = full < 0.6f ? full / 0.6f - 1 : (full - 0.6f) / 0.4f;
    int eyes = EY_HAPPY, mouth = MO_SMILE;
    switch (m) {
    case MR_MOOD_DANCE: case MR_MOOD_EAT: mouth = MO_OPEN; break;
    case MR_MOOD_HUNGRY: eyes = EY_SAD; mouth = MO_FROWN; break;
    case MR_MOOD_SICK: eyes = EY_X; mouth = MO_FROWN; break;
    case MR_MOOD_MESS: eyes = EY_SIDE; mouth = MO_FLAT; break;
    case MR_MOOD_SULK: eyes = EY_SIDE; mouth = MO_FROWN; break;
    case MR_MOOD_SCARED: eyes = EY_BIG; mouth = MO_O; break;
    case MR_MOOD_SLEEP: eyes = EY_CLOSED; mouth = MO_FLAT; break;
    case MR_MOOD_PURR: eyes = EY_HAPPY; mouth = MO_SMILE; break;
    case MR_MOOD_HURT: eyes = t - P->hit_t < 0.5f ? EY_BIG : EY_SAD; mouth = t - P->hit_t < 0.5f ? MO_O : MO_FROWN; break;
    case MR_MOOD_OK: if (P->s.bond < -0.3f) { eyes = EY_SIDE; mouth = MO_FLAT; } break;   /* wary of you */
    }
    const int grumble = m == MR_MOOD_DANCE && (P->s.stage == MR_PET_TEEN || P->s.bond < -0.3f);   /* the teen, or a Pip that's off you, won't dance to your music */
    if (grumble) { eyes = EY_SIDE; mouth = MO_FROWN; }
    float dy = 0, dx = 0;
    if (grumble) dy = -fabsf(sinf(t * 5)) * p * 0.3f;
    else if (m == MR_MOOD_DANCE) { dy = -fabsf(sinf(t * 5)) * p * 1.6f; dx = sinf(t * 2.5f) * p * 1.2f; }
    else if (m != MR_MOOD_SLEEP && m != MR_MOOD_SICK) dy = -fabsf(sinf(t * 1.6f)) * p * 0.4f;
    if (m == MR_MOOD_SCARED) dy = sinf(t * 40) * 3;
    if (m == MR_MOOD_PURR) { dx = sinf(t * 50) * p * 0.3f; dy = 0; }   /* a shiver of pleasure */
    if (m == MR_MOOD_HURT) { const float k = t - P->hit_t; dx = P->hit_dir * p * 4 * expf(-k * 3.5f) + (k < 0.6f ? sinf(t * 45) * 3 : 0); dy = 0; }   /* recoils */
    if ((m == MR_MOOD_OK || m == MR_MOOD_HUNGRY || m == MR_MOOD_MESS || m == MR_MOOD_SULK || m == MR_MOOD_DANCE) && fmodf(t, 3.2f) < 0.14f) eyes = EY_CLOSED;
    if ((m == MR_MOOD_OK || m == MR_MOOD_DANCE) && mr_pet_step(P->s.energy) < 2) {   /* tired: heavy eyelids, a yawn */
        if (fmodf(t, 2.4f) < 1.1f) eyes = EY_CLOSED;
        if (fmodf(t, 7.0f) < 1.3f) { eyes = EY_CLOSED; mouth = MO_O; }
    }
    if (m == MR_MOOD_EAT && ((int)(t * 7) & 1)) mouth = MO_SMILE;
    const float q = p * 0.62f, wv = wave ? wave_x(P, cx, p) : 1e9f;
    if (P->press > 0.05f && m != MR_MOOD_HURT && m != MR_MOOD_SLEEP) {   /* a hand on it: it answers in this very frame */
        dx += P->lean * p * 1.6f;
        dy += P->press * p * 0.7f;
        if (P->s.bond >= -0.3f) { eyes = EY_CLOSED; mouth = MO_SMILE; } else { eyes = EY_SIDE; mouth = MO_FLAT; }
    }
    if (wave && fabsf(cx - (wv + 6 * q)) < 12 * q * 0.8f) { eyes = EY_HAPPY; mouth = MO_OPEN; }   /* a splash */
    const rgb_t col = m == MR_MOOD_SLEEP ? C_DG : m == MR_MOOD_HURT && t - P->hit_t < 0.18f ? C_RED : m == MR_MOOD_SCARED && pet_clip(P) && blink8(P) ? (rgb_t){0xFF, 0x5A, 0x46}
                    : m == MR_MOOD_SICK ? (rgb_t){0xC8, 0xC8, 0xBE} : C_WHITE;
    bear(cx + dx, base, p, eyes, mouth, dy, sinf(t * 0.7f) > 0 ? 1 : 0, col, m == MR_MOOD_SLEEP ? (rgb_t){0x5A, 0x2A, 0x14} : C_ORANGE,
         P->s.stage == MR_PET_ADULT, fat);

    if (mr_pet_step(P->s.clean) < 2 && !wave) {   /* smudges on its face */
        static const int8_t sm[7][2] = {{4, 11}, {5, 12}, {4, 12}, {14, 4}, {15, 5}, {14, 12}, {6, 3}};
        for (int i = 0; i < (mr_pet_step(P->s.clean) ? 4 : 7); ++i)
            disc(cx + dx + ((float)sm[i][0] - 9.5f) * p, base + dy + ((float)sm[i][1] - 15.6f) * p, p * 0.42f, m == MR_MOOD_SLEEP ? C_DD : C_GREY);
    }
    const float tp = base - 15.6f * p;
    if (m == MR_MOOD_DANCE && !grumble) {
        bits(ROWS(k_note), cx - 14 * p, tp - fmodf(t * 60, 80) + 40, 7, C_ORANGE, C_ORANGE);
        bits(ROWS(k_note), cx + 12 * p, tp - fmodf(t * 60 + 40, 80) + 30, 7, C_WHITE, C_WHITE);
    }
    if (m == MR_MOOD_SLEEP) { const float k = fmodf(t * 0.6f, 1); bits(ROWS(k_zz), cx + 11 * p, tp + 30 - k * 60, 8, C_GREY, C_GREY); }
    if (m == MR_MOOD_SCARED) { text((int)(cx + 12 * p), (int)tp + 10, "!", 5, C_ORANGE, AL_LEFT); text((int)(cx + 15 * p), (int)tp + 50, "!", 3, C_ORANGE, AL_LEFT); }
    if (m == MR_MOOD_SICK) { bits(ROWS(k_tear), cx - 11 * p, tp + 5 * p + fmodf(t * 30, 30), 7, C_WHITE, C_WHITE); bits(ROWS(k_cross), cx + 11 * p, tp, 10, C_ORANGE, C_ORANGE); }
    if (m == MR_MOOD_PURR) {
        const float k = fmodf(t * 0.8f, 1);
        text((int)(cx + (12 + (fat > 0 ? 3 * fat : 0)) * p), (int)(tp + 8 * p - k * 30), "PRRR", 3, k < 0.8f ? C_GREY : C_DG, AL_LEFT);
        if (P->f_down) for (int i = 0; i < 3; ++i) {   /* hearts come up from under the finger */
            const float u = fmodf(t * 1.4f + i / 3.0f, 1);
            bits(ROWS(k_heart), P->f_x - 10 + (i - 1) * 34 + sinf(t * 4 + i * 2) * 6, P->f_y - 40 - u * 70, 5 * (1 - u * 0.6f), C_ORANGE, C_ORANGE);
        } else bits(ROWS(k_heart), cx - 14 * p, tp + 20 - fmodf(t * 25 + 10, 40), 6, C_ORANGE, C_ORANGE);
    }
    if (m == MR_MOOD_HURT) {
        const float e = (t - P->hit_t) / 0.35f;
        if (e < 1) for (int i = 0; i < 10; ++i) {   /* sparks from where it was hit */
            const float a = i * 0.628f, R = (2 + 7 * e) * p;
            disc(P->f_x + cosf(a) * R, P->f_y + sinf(a) * R, p * 0.5f * (1 - e), i & 1 ? C_RED : C_ORANGE);
        }
        if (t - P->hit_t < 1.2f) text((int)(cx + 12 * p), (int)tp + 10, "OW!", 4, C_ORANGE, AL_LEFT);
        bits(ROWS(k_tear), cx - 9 * p, tp + 7 * p + fmodf((t - P->hit_t) * 30, 30), 6, C_WHITE, C_WHITE);
    }
    if ((m == MR_MOOD_OK && P->s.bond >= -0.3f && sinf(t * 1.3f) > 0.6f) || t - P->pat_t < 1.0f) bits(ROWS(k_heart), cx + 11 * p, tp - 5 - fmodf(t * 20, 20), 7, C_ORANGE, C_ORANGE);
    if (m == MR_MOOD_SULK) text((int)(cx + 11 * p), (int)tp + 20, "...", 4, C_GREY, AL_LEFT);
    if (m == MR_MOOD_EAT) {
        const float e = t - P->eat_t, k = e / 0.45f > 1 ? 1 : e / 0.45f, mx = cx + 9.5f * p, my = base - 5.6f * p;
        if (!P->eat_kind) {   /* honey: the pot slides up, a dipper scoops from it to Pip's mouth */
            const float px = cx + 22 * p - k * 10 * p, py = base - 80;
            bits(ROWS(k_honey), px, py, 10, C_WHITE, C_ORANGE);
            if (k >= 1) {
                const float u = fmodf((e - 0.45f) * 1.6f, 1), sx = px + 35, sy = py - 4;
                const float hx = sx + (mx - sx) * u, hy = sy + (my - sy) * u - 90 * sinf(u * 3.14159f);
                seg(hx + 18, hy - 14, hx + 42, hy - 34, 4, 1, C_GREY);
                disc(hx, hy, 5, C_ORANGE); disc(hx + 8, hy, 5, C_ORANGE); disc(hx + 4, hy - 6, 5, C_ORANGE); disc(hx + 4, hy + 6, 5, C_ORANGE);
            }
        } else if (e < 0.6f) {   /* a berry, tossed into Pip's mouth */
            const float k2 = e / 0.6f;
            bits(ROWS(k_berry), cx + 20 * p - k2 * (20 * p - (mx - cx)), my - 90 * sinf(k2 * 3.14159f), 7, C_WHITE, C_RED);
        }
    }
    if (wave) {   /* washes the piles away (pet_props) */
        const float top = base - 11 * q + q / 2 - 2, bob = sinf(t * 9) * q * 0.15f;
        for (int j = 0; j < 11; ++j)
            for (int i = 0; k_wave[j][i]; ++i) {
                const char ch = k_wave[j][i];
                const float X = wv + i * q;
                if (ch == '.' || X < (float)left || X > (float)right) continue;
                const float Y = top + j * q + (ch == 'o' ? sinf(t * 12 + i) * 2 : bob * (1 - j / 11.0f));
                if (ch != 'o') fill((int)(X - q / 2 - 1), (int)(Y - q / 2 - 1), (int)q + 3, (int)q + 3, C_BG);
                disc(X, Y, ch == '+' ? q * 0.34f : q * 0.42f, ch == '+' ? ((i + j) % 3 ? C_GREY : C_DG) : C_WHITE);
            }
        for (int i = 0; i < 4; ++i) {   /* spray off the crest */
            const float b = fmodf(t * 1.5f + i * 0.25f, 1), X = wv + (11 + i * 1.2f) * q;
            if (X >= (float)left && X <= (float)right) disc(X, top - q * (0.5f + b * 2.5f), q * 0.3f * (1 - b), C_WHITE);
        }
    }
    if (t - P->care_t < 2.0f) {   /* medicine: a bottle drops in, then sparkles */
        const float k = (t - P->care_t) / 0.6f;
        if (k < 1) bits(ROWS(k_bottle), cx + 12 * p, tp - 60 + k * 70, 8, C_WHITE, C_ORANGE);
        else for (int i = 0; i < 7; ++i) {
            const float a = t * 3 + i * 0.9f, r = 8 * p + sinf(t * 5 + i) * 10;
            bits(ROWS(k_cross), cx + cosf(a) * r - 10, base - 8 * p + sinf(a) * r * 0.6f, 6, C_ORANGE, C_ORANGE);
        }
    }
}

/* around Pip, one thing per need, different at every dot of its meter (mr_pet_step):
   FULL is Pip's own body (pet_draw), HAPPY a garden, ENERGY the sun going down, CLEAN the floor */
static void pet_props(const mr_pet_t* P, int half, float base, int night) {
    static const char* const moon[] = {"..##.", ".##..", "##...", "##...", ".##.#", "..##."};
    const mr_pet_save_t* s = &P->s;
    const float t = P->t, p = half ? 7.0f : 10.0f, r = p * 0.42f, g = base - 6, k = night ? 0.3f : 1.0f;
    const rgb_t wh = mixc(C_BG, C_WHITE, k), gy = mixc(C_BG, C_GREY, k), og = mixc(C_BG, C_ORANGE, k),
                gn = mixc(C_BG, (rgb_t){0x5A, 0x96, 0x4B}, k), wilt = mixc(C_BG, (rgb_t){0x7A, 0x6A, 0x4A}, k);

    float cx, b, pp;
    mr_pet_where(P, &cx, &b, &pp);
    {   /* HAPPY: a garden along the ground, small: in full bloom, a few flowers, buds, sad little ones, nothing left */
        const int n = mr_pet_step(s->happy), l0 = half ? 50 : 296, gap = half ? 17 : 23, r0 = half ? 486 : 854, rgap = half ? 50 : 64;
        const int left = ((int)(cx - 13.5f * pp) - l0) / gap + 1;   /* as many as fit before Pip */
        const int open = mr_pet_step(s->clean) >= 3 && t - P->clean_t > k_wave_s, r1 = (int)(cx + 14 * pp);   /* after it: all along a clean floor, else three between the messes */
        const int right = open ? ((half ? 592 : 980) - r1) / gap + 1 : 3;
        const float u = half ? 4 : 5.5f, d = u * 0.44f, f = base + 4;
        for (int i = 0; i < left + right; ++i) {
            const int h = (i * 7 + 3) % 5, kind = (i * 5) % 3;   /* all different, always the same */
            const float x = (float)(i < left ? l0 + i * gap : open ? r1 + (i - left) * gap : r0 + (i - left) * rgap);
            const rgb_t pet = kind == 1 ? wh : og, eye = kind == 1 ? og : wh;
            if (n >= 3) {
                if (n == 3 && i % 2) { disc(x, f, d, gn); disc(x + u, f - u, d, gn); continue; }   /* grass */
                const int st = n == 4 ? 2 + h : 2 + h / 2;
                const float sw = sinf(t * 1.6f + i * 0.9f) * u * 0.5f, hx = x + sw, hy = f - (st + 1) * u;
                for (int j = 0; j < st; ++j) disc(x + sw * j / st, f - j * u, d, gn);
                disc(x + (i & 1 ? u : -u), f - u, d, gn);
                if (kind == 2) { disc(hx - u, hy - u, d, pet); disc(hx + u, hy - u, d, pet); for (int j = -1; j < 2; ++j) disc(hx + j * u, hy, d, pet); }   /* a tulip */
                else { disc(hx, hy, d, eye); disc(hx - u, hy, d, pet); disc(hx + u, hy, d, pet); disc(hx, hy - u, d, pet); disc(hx, hy + u, d, pet); }
            } else if (n == 2) {
                if (i % 2) continue;
                disc(x, f, d, gn); disc(x, f - u, d, gn); disc(x, f - 2 * u, d, pet);
            } else if (i == 1 || (n == 1 && i < left && i % 2)) {   /* hanging their heads; at 0 one bare stalk */
                const rgb_t c = n ? mixc(C_BG, C_ORANGE, 0.6f * k) : wilt;
                disc(x, f, d, wilt); disc(x, f - u, d, wilt); disc(x + u * 0.4f, f - 2 * u, d, wilt); disc(x + u * 1.4f, f - 2.5f * u, d, wilt);
                if (n) { disc(x + 2.3f * u, f - 1.8f * u, d, c); disc(x + 1.6f * u, f - 1.2f * u, d, c); disc(x + 2.6f * u, f - 0.9f * u, d, c); }
                else { disc(x + 3 * u, f, d * 0.8f, c); disc(x - 2 * u, f, d * 0.8f, c); }
            }
        }
        if (n == 4) for (int i = 0; i < 2; ++i) {   /* butterflies */
            const float bx = (i ? (float)r0 + rgap : (float)l0 + 2 * gap) + cosf(t * (1.1f + i * 0.3f) + i) * 7 * u, by = f - (13 + i * 2) * u + sinf(t * 2.3f + i * 2) * 2 * u;
            const float w = (0.4f + 0.8f * fabsf(sinf(t * 11 + i))) * u;
            disc(bx - w, by - u * 0.5f, d * 1.2f, i ? og : wh); disc(bx + w, by - u * 0.5f, d * 1.2f, i ? og : wh);
            disc(bx - w * 0.7f, by + u * 0.4f, d, i ? og : wh); disc(bx + w * 0.7f, by + u * 0.4f, d, i ? og : wh);
        }
    }
    {   /* ENERGY: high sun, fewer rays, setting, the moon, the moon and stars. Asleep it runs backwards: a sunrise */
        const int n = mr_pet_step(s->energy);
        const float x = half ? 550 : 900, y = half ? 116 : 150;
        if (n >= 2) {
            for (int j = -2; j <= (n == 2 ? 0 : 2); ++j)
                for (int i = -2; i <= 2; ++i) if (i * i + j * j < 7) disc(x + i * p, y + j * p, r, og);
            if (n == 2) for (int i = -4; i <= 4; ++i) disc(x + i * p, y + p, r, gy);
            else for (int i = 0; i < 8; i += n == 4 ? 1 : 2) {
                const float a = i * 0.7854f, R = (3.6f + (n == 4 ? 0.5f * sinf(t * 3) : 0)) * p;
                disc(x + cosf(a) * R, y + sinf(a) * R, r, og);
            }
        } else {
            bits(ROWS(moon), x - 2 * p, y - 2.5f * p, p, wh, wh);
            static const float st[3][2] = {{3.2f, -2.4f}, {4.6f, 1.2f}, {-4.2f, -1.4f}};
            for (int i = 0; i < (n ? 1 : 3); ++i) disc(x + st[i][0] * p, y + st[i][1] * p, r * (0.55f + 0.45f * sinf(t * 2.5f + i * 2)), wh);
        }
    }
    {   /* CLEAN: sparkling, crumbs, then a pile a dot; at 0 with flies and a smell */
        const int wave = t - P->clean_t < k_wave_s, n = wave ? 3 - P->wash_mess : mr_pet_step(s->clean);
        const float x = half ? 445 : 800, gap = half ? 50 : 64, q = half ? 7 : 9;
        const float washed = wave ? wave_x(P, cx, pp) + 11 * 0.62f * pp : -1e9f;   /* the wave has been this far */
        if (n >= 4) {
            static const float at[3][2] = {{0.3f, 3.6f}, {1.5f, 1.4f}, {2.5f, 4.4f}};
            for (int i = 0; i < 3; ++i) {
                const float k2 = sinf(t * 2.2f + i * 2.1f);
                if (k2 <= 0) continue;
                const float X = x + at[i][0] * gap, Y = g - at[i][1] * q, a = q * k2;
                disc(X, Y, r * k2, wh); disc(X - a, Y, r * 0.5f * k2, wh); disc(X + a, Y, r * 0.5f * k2, wh); disc(X, Y - a, r * 0.5f * k2, wh); disc(X, Y + a, r * 0.5f * k2, wh);
            }
        } else if (n == 3) {
            static const float at[5] = {0.1f, 0.7f, 1.2f, 1.9f, 2.6f};
            for (int i = 0; i < 5; ++i) if (x + at[i] * gap > washed) disc(x + at[i] * gap, g + 2, i & 1 ? r * 0.6f : r * 0.9f, gy);
        } else if (t - P->eat_t > 2.2f || P->eat_kind) {   /* the honey comes in over this spot */
            static const char* const poo[] = {"...#..", "..##..", ".####.", ".o##o.", "######"};
            static const char* const paper[] = {".##.", "#.##", "##.#", ".##."};
            static const char* const fish[] = {"#.#.##.", ".####o#", "#.#.##."};
            static const char* const bin[] = {".oo.o.", "######", ".#.#.#", ".#.#.#", ".#####"};
            const rgb_t br = mixc(C_BG, (rgb_t){0xA8, 0x62, 0x2C}, k);
            for (int i = 0; i < 3; ++i) {   /* 2: a poo and litter. 1: two, and a fish bone. 0: a bin spilling over, flies, a smell */
                const float X = x + i * gap;
                if (X <= washed) continue;
                if (i == 1) {
                    if (n == 2) bits(ROWS(paper), X + q, g - 3 * q, q, gy, gy);
                    else if (n == 1) bits(ROWS(fish), X, g - 2 * q, q * 0.9f, wh, og);
                    else bits(ROWS(bin), X, g - 4 * q, q, gy, og);
                } else if (i == 0 || n < 2) bits(ROWS(poo), X, g - 4 * q, q, br, wh);
                if (n == 0) {
                    for (int j = 0; i != 1 && j < 4; ++j) disc(X + 2.5f * q + sinf(t * 3 + j * 1.3f + i) * 4, g - (5.4f + j * 0.9f) * q, 2, mixc(C_BG, gy, 1 - j * 0.2f));
                    disc(X + 2.5f * q + cosf(t * 5 + i * 2) * 2.8f * q, g - 5 * q + sinf(t * 7 + i) * 1.2f * q, 2.5f, wh);
                }
            }
            if (n == 0) bits(ROWS(paper), cx - 14.5f * pp, g - 2.4f * q, q * 0.8f, gy, gy);   /* and litter at Pip's other side */
        }
    }
}

static const char* const k_alert[] = {[MR_MOOD_HUNGRY] = "HUNGRY", [MR_MOOD_MESS] = "A MESS", [MR_MOOD_SICK] = "SICK", [MR_MOOD_SULK] = "BORED"};
static const char* alert_of(int m) { return m == MR_MOOD_HUNGRY || m == MR_MOOD_MESS || m == MR_MOOD_SICK || m == MR_MOOD_SULK ? k_alert[m] : 0; }
static void say_of(int m, const char** s, rgb_t* c) {
    switch (m) {
    case MR_MOOD_DANCE: *s = "MUSIC!"; *c = C_ORANGE; break;
    case MR_MOOD_EAT: *s = "NOM NOM"; *c = C_WHITE; break;
    case MR_MOOD_HUNGRY: *s = "I'M HUNGRY"; *c = C_ORANGE; break;
    case MR_MOOD_SICK: *s = "I'M SICK"; *c = C_ORANGE; break;
    case MR_MOOD_PURR: *s = "PRRRRR..."; *c = C_WHITE; break;
    case MR_MOOD_HURT: *s = "OW!"; *c = C_ORANGE; break;
    case MR_MOOD_MESS: *s = "ICK"; *c = C_ORANGE; break;
    case MR_MOOD_SULK: *s = "BORED. PLAY WITH ME"; *c = C_GREY; break;
    case MR_MOOD_SCARED: *s = "EEK! CLIPPING"; *c = C_ORANGE; break;
    case MR_MOOD_SLEEP: *s = "SLEEPING * TOUCH TO WAKE"; *c = C_DG; break;
    default: *s = "ALL GOOD"; *c = C_GREY; break;
    }
}
static rgb_t say_col(int k) { return k == 1 ? C_ORANGE : k == 2 ? C_RED : k == 3 ? C_GREY : C_WHITE; }

/* the need bars: a label and a row of dots, orange when low */
static void need_dots(int x, int y, float v, int n) {
    const int lit = (int)lroundf(v * (float)n);
    for (int k = 0; k < n; ++k) disc((float)(x + 5 + k * (n > 4 ? 22 : 20)), (float)y, 5, k < lit ? (v < 0.35f ? C_ORANGE : C_WHITE) : C_DD);
}
static const char* const k_needs[4] = {"FULL", "HAPPY", "ENERGY", "CLEAN"};
static float need_v(const mr_pet_save_t* s, int i) { return i == 0 ? s->full : i == 1 ? s->happy : i == 2 ? s->energy : s->clean; }

static void scr_pet(const mr_ui_t* ui, int x, int w) {
    const mr_pet_t* P = &ui->pet;
    const mr_pet_save_t* s = &P->s;
    const float t = P->t;
    const int m = mr_pet_mood(P);
    char buf[40];
    static const char* const stages[] = {"EGG", "BABY", "KID", "TEEN", "ADULT"};
    const int day = (int)(s->age_h / 24.0f);

    if (P->scene == MR_PET_WAKING) {
        bear(640, 290, 12, EY_CLOSED, MO_FLAT, 0, 0, C_GREY, C_ORANGE, 0, 0);
        ground(480, 800, 302, 0);
        bits(ROWS(k_zz), 790, 90 - fmodf(t * 0.6f, 1) * 40, 8, C_GREY, C_GREY);
        snprintf(buf, sizeof buf, "%s IS WAKING UP", mr_pet_name(P));
        text(640, 318, buf, 3, C_WHITE, AL_CENTER);
        text(640, 348, "OPEN MR-1 SO PIP KNOWS WHAT TIME IT IS", 3, C_GREY, AL_CENTER);
        return;
    }
    if (s->stage == MR_PET_EGG || P->scene == MR_PET_WARM || P->scene == MR_PET_HATCH) {
        const int hatch = P->scene == MR_PET_HATCH;
        const float cx = 640, cy = 180 + (hatch ? sinf(t * 30) * 3 : sinf(t * 3) * 3);
        if (hatch) bear(cx, cy + 20, 9, EY_BIG, MO_O, 0, 0, C_WHITE, C_ORANGE, 0, 0);
        for (int j = -8; j < 9; ++j)
            for (int i = -7; i < 8; ++i) {
                const float r = (float)(i * i) / 49 + (j < 0 ? (float)(j * j) / 64 : (float)(j * j) / 49);
                const int top = hatch ? (i & 1 ? -2 : -1) : -99;
                if (r > 1 || j < top) continue;
                if (r >= 0.72f || j == top) disc(cx + i * 14, cy + j * 14, 5.5f, C_WHITE);
                else if (hatch) disc(cx + i * 14, cy + j * 14, 5.5f, C_BG);
                else if (j == (i & 1 ? 1 : 2)) disc(cx + i * 14, cy + j * 14, 5.5f, C_ORANGE);
            }
        ground(520, 760, 312, 0);
        if (P->scene == MR_PET_WARM) {
            const int left = (int)ceilf(5 - (t - P->scene_t));
            snprintf(buf, sizeof buf, "WARMING... %d", left > 0 ? left : 0);
            text(640, 326, buf, 3, C_WHITE, AL_CENTER);
        } else text(640, 326, hatch ? "IT'S HATCHING" : "A NEW EGG", 3, C_WHITE, AL_CENTER);
        if (P->scene == MR_PET_HOME) text(640, 356, "TOUCH TO WARM IT", 3, C_GREY, AL_CENTER);
        return;
    }
    if (P->scene == MR_PET_AWAY) {
        pet_head(P, 0, MR_W, "WHILE YOU WERE AWAY", P->away, C_GREY);
        pet_draw(P, 260, 290, 12, s->alive ? m : MR_MOOD_SICK, 0, MR_W);
        ground(110, 410, 302, 0);
        for (int i = 0; i < P->log_n; ++i) {
            const rgb_t c = P->log_bad[i] ? C_ORANGE : C_WHITE;
            text(520, 90 + i * 50, "*", 3, c, AL_LEFT);
            text(560, 90 + i * 50, P->log[i], 3, c, AL_LEFT);
        }
        text(1240, 340, "TOUCH TO GO ON", 3, C_ORANGE, AL_RIGHT);
        return;
    }
    if (P->scene == MR_PET_GRAVE || !s->alive) {
        bits(ROWS(k_stone), 640 - 3.5f * 16, 70, 16, C_GREY, C_GREY);
        bits(ROWS(k_flower), 560, 190, 7, (rgb_t){0x46, 0x6E, 0x3C}, C_ORANGE);
        bits(ROWS(k_flower), 720, 190, 7, (rgb_t){0x46, 0x6E, 0x3C}, C_ORANGE);
        ground(520, 760, 232, 0);
        snprintf(buf, sizeof buf, "%s * %d DAY%s", mr_pet_name(P), day, day == 1 ? "" : "S");
        text(640, 262, buf, 3, C_WHITE, AL_CENTER);
        text(640, 296, "A GOOD BEAR", 3, C_GREY, AL_CENTER);
        text(640, 348, "TOUCH FOR A NEW EGG", 3, C_GREY, AL_CENTER);
        return;
    }
    if (P->scene == MR_PET_NAME) {   /* just hatched: name it */
        pet_head(P, 0, MR_W, "NAME YOUR BEAR", "UP TO 8 LETTERS", C_GREY);
        bear(150, 150, 4, EY_HAPPY, MO_SMILE, -fabsf(sinf(t * 1.6f)) * 2, 0, C_WHITE, C_ORANGE, 0, 0);
        const int n = (int)strlen(s->name);
        snprintf(buf, sizeof buf, "%s%s", s->name, n < MR_PET_NAME_MAX && ((int)(t * 2) & 1) ? "_" : n < MR_PET_NAME_MAX ? " " : "");
        text(640, 96, n ? buf : (((int)(t * 2) & 1) ? "_" : " "), 6, C_WHITE, AL_CENTER);
        if (!n) text(1240, 110, "OK = PIP", 2, C_DG, AL_RIGHT);
        int kx, ky;
        const char* l;
        for (int i = 0; mr_pet_key(i, &kx, &ky, &l); ++i)
            text(kx, ky - 14, l, i >= 26 ? 3 : 4, i == 27 ? C_ORANGE : i == 26 ? C_GREY : C_WHITE, AL_CENTER);
        return;
    }
    if (P->scene == MR_PET_PLAY) {
        const mr_pet_game_t* g = &P->game;
        snprintf(buf, sizeof buf, "BEST %d", (int)s->best);
        char who[24];
        snprintf(who, sizeof who, "%s * PLAY", mr_pet_name(P));
        pet_head(P, 0, MR_W, who, buf, C_GREY);
        snprintf(buf, sizeof buf, "LEVEL %d", g->level);
        text(420, 84, buf, 3, C_ORANGE, AL_LEFT);
        for (int i = 0; i < 3; ++i) bits(ROWS(k_heart), 600 + i * 40, 86, 5, i < g->lives ? C_ORANGE : C_DG, i < g->lives ? C_ORANGE : C_DG);
        snprintf(buf, sizeof buf, "SCORE %d", g->score);
        text(1240, 84, buf, 3, C_WHITE, AL_RIGHT);
        const int recent = t - g->msg_t < 0.6f;
        pet_draw(P, 220, 290, 10, g->over ? (g->record ? MR_MOOD_DANCE : MR_MOOD_SULK) : recent ? (g->good ? MR_MOOD_DANCE : MR_MOOD_SCARED) : MR_MOOD_OK, 0, MR_W);
        ground(100, 340, 302, 0);
        seg(420, 200, 1240, 200, 2, 1, C_DG);
        fill((int)(g->line_x - g->win), 186, (int)(2 * g->win), 28, (rgb_t){0x2A, 0x14, 0x08});
        seg(g->line_x, 150, g->line_x, 250, 2, 1, C_WHITE);
        for (int i = 1; i < 6; ++i) disc(g->pos - g->dir * i * 14, 200, 12 - i * 2, C_DG);
        disc(g->pos, 200, 12, C_ORANGE);
        if (g->over) {
            text(830, 250, g->record ? "NEW BEST!" : "GAME OVER", 5, g->record ? C_ORANGE : C_WHITE, AL_CENTER);
            snprintf(buf, sizeof buf, "SCORE %d   BEST %d", g->score, (int)s->best);
            text(830, 306, buf, 3, C_WHITE, AL_CENTER);
            text(830, 340, "TOUCH TO GO HOME", 3, C_GREY, AL_CENTER);
        } else {
            if (recent) text(830, 270, g->msg, 4, g->good ? C_ORANGE : C_RED, AL_CENTER);
            else if (g->combo > 1) { snprintf(buf, sizeof buf, "COMBO X%d", g->combo < 5 ? g->combo : 5); text(830, 270, buf, 3, C_WHITE, AL_CENTER); }
            else text(830, 270, "TAP WHEN THE DOT HITS THE LINE", 3, C_WHITE, AL_CENTER);
            text(40, 340, "BACK", 3, C_WHITE, AL_LEFT);
            text(830, 340, "IT GETS FASTER. A NEW LEVEL GIVES A HEART BACK", 3, C_GREY, AL_CENTER);
        }
        return;
    }
    const char *a, *b;
    if (w < 800) {   /* half: Pip on the left, beside a meter; FULL HAPPY ENERGY CLEAN like LOUD's S M LRA TP */
        const char* al = P->dimmed ? 0 : alert_of(m);
        pet_head(P, x, w, mr_pet_name(P), al ? al : stages[s->stage], al ? (((int)(t * 2) & 1) ? C_ORANGE : C_OR_DIM) : C_GREY);
        int mm = m;
        if (P->in_tune && m == MR_MOOD_OK) mm = MR_MOOD_DANCE;
        if (P->dimmed) mm = MR_MOOD_SLEEP;
        float pcx, pbase, pp;
        mr_pet_where(P, &pcx, &pbase, &pp);
        pet_props(P, 1, pbase, mm == MR_MOOD_SLEEP);   /* Pip's half is always the left one: x = 0 */
        pet_draw(P, (float)x + pcx, pbase, pp, mm, x + 40, x + 600);
        ground(x + 44, x + 600, 238, pet_clip(P) && blink8(P));
        const int k = P->dimmed ? -1 : mr_pet_speech(P, mm, P->in_tune && m == MR_MOOD_OK, &a, &b);
        if (k >= 0) {
            text(x + 320, 252, a, 3, say_col(k), AL_CENTER);
            if (*b) text(x + 320, 280, b, 3, say_col(k), AL_CENTER);
        } else if (P->dimmed) text(x + 320, 262, "QUIET... NAP TIME", 3, C_WHITE, AL_CENTER);
        else if (al) { snprintf(buf, sizeof buf, "%s. DOUBLE-TAP", al); text(x + 320, 262, buf, 3, C_ORANGE, AL_CENTER); }
        else { rgb_t c; say_of(mm, &a, &c); text(x + 320, 262, a, 3, c, AL_CENTER); }
        for (int i = 0; i < 4; ++i) {
            text(x + 40 + i * 150, 314, k_needs[i], 3, C_GREY, AL_LEFT);
            need_dots(x + 40 + i * 150, 352, need_v(s, i), 4);
        }
        return;
    }
    /* wide: needs on the left, Pip in the middle, the menu on the right */
    snprintf(buf, sizeof buf, "DAY %d * %s", day, stages[s->stage]);
    char who[24];
    snprintf(who, sizeof who, "%s%s", mr_pet_name(P), P->sub ? " * FEED" : "");
    pet_head(P, 0, MR_W, who, buf, C_GREY);
    if (s->light)
        for (int i = 0; i < 4; ++i) {
            text(40, 84 + i * 72, k_needs[i], 3, C_GREY, AL_LEFT);
            need_dots(40, 124 + i * 72, need_v(s, i), 8);
        }
    float pcx, pbase, pp;
    mr_pet_where(P, &pcx, &pbase, &pp);
    pet_props(P, 0, pbase, m == MR_MOOD_SLEEP);
    pet_draw(P, pcx, pbase, pp, m, 240, 1000);
    ground(282, 990, 302, pet_clip(P) && blink8(P));
    const int k = mr_pet_speech(P, m, 0, &a, &b);
    if (k >= 0) {
        text(620, 316, a, 3, say_col(k), AL_CENTER);
        if (*b) text(620, 344, b, 3, say_col(k), AL_CENTER);
    } else {
        rgb_t c;
        const char* al = alert_of(m);
        say_of(m, &a, &c);
        text(620, 326, al ? al : a, 3, al ? C_ORANGE : c, AL_CENTER);
    }
    static const char* const menu[] = {"FEED", "PLAY", "CLEAN", "LIGHT", "MEDS"}, *const feed[] = {"HONEY", "BERRY", "BACK"};
    const int n = P->sub ? 3 : 5;
    const int need = P->sub ? -1 : m == MR_MOOD_HUNGRY ? 0 : m == MR_MOOD_MESS ? 2 : m == MR_MOOD_SICK ? 4 : m == MR_MOOD_SULK ? 1 : -1;
    for (int i = 0; i < n; ++i) {   /* plain words, right aligned; the one Pip needs in orange with a dot */
        const char* l = P->sub ? feed[i] : menu[i];
        text(1240, 84 + i * 60, l, 3, i == need ? C_ORANGE : C_WHITE, AL_RIGHT);
        if (i == need) disc((float)(1240 - text_width(l, 3) - 16), (float)(84 + i * 60 + 10), 5, C_ORANGE);
    }
    if (P->sub) { text(1240, 290, "HONEY = MEAL", 2, C_GREY, AL_RIGHT); text(1240, 316, "BERRY = SNACK", 2, C_GREY, AL_RIGHT); }
}

typedef void (*screen_fn)(const mr_ui_t*, int, int);
static const screen_fn k_screens[MR_MODE_COUNT] = {scr_loud, scr_rta, scr_phase, scr_ppm, scr_vu, scr_nodes, scr_hist, scr_scope, scr_tune};

/* ------------------------------------------------------------------ tap controls */
enum { HEAD_H = 80, BAR_Y = 326 };
static const char* const k_titles[MR_MODE_COUNT] = {"LOUDNESS", "RTA", "PHASE", "PEAK", "VU", "NODES", "HISTORY", "SCOPE", "TUNE"};
static const char* const k_target_full[MR_TARGET_COUNT] = {"STREAMING -14", "APPLE -16", "CLUB -8", "BROADCAST -23"};
static const char* const k_ref_names[MR_TUNE_REFS] = {"440 HZ", "441 HZ", "442 HZ", "432 HZ"};

static int setting_of(int m) {
    return m == MR_MODE_LOUD || m == MR_MODE_HIST ? MR_MENU_TARGET : m == MR_MODE_TUNE ? MR_MENU_REF : m == MR_MODE_SCOPE ? MR_MENU_SPAN : 0;
}
static int resets(int m) { return m == MR_MODE_LOUD || m == MR_MODE_HIST || m == MR_MODE_PPM; }

/* where window w is on screen (0: not shown) */
static int win_box(const mr_ui_t* ui, int w, int* ox, int* W) {
    if (ui->pet.on) {   /* Pip's half is Pip's; beside it, the selected window */
        if (mr_pet_full(&ui->pet) || w != ui->sel) return 0;
        *ox = MR_W / 2, *W = MR_W / 2;
    } else if (ui->wide) {
        if (w != ui->sel) return 0;
        *ox = 0, *W = MR_W;
    } else *ox = w * (MR_W / 2), *W = MR_W / 2;
    return 1;
}

typedef struct { const char* l; int v, x, y, p; } opt_t;
/* the open list's choices, laid out over window (ox, W) */
static int menu_opts(const mr_ui_t* ui, int kind, int ox, int W, opt_t o[MR_MODE_COUNT]) {
    const int half = W < 1000, X = ox + 40;
    int n = 0;
#define OPT(label, val, col, colw, y, p) (o[n] = (opt_t){label, val, X + (col) * (colw), y, p}, ++n)
    if (kind == MR_MENU_NAME)
        for (int i = 0; i < MR_MODE_COUNT; ++i)
            OPT(k_titles[i], i, i % (half ? 3 : 5), half ? 195 : 240, (half ? 112 : 130) + i / (half ? 3 : 5) * (half ? 78 : 104), half ? 3 : 4);
    if (kind == MR_MENU_TARGET)
        for (int i = 0; i < MR_TARGET_COUNT; ++i) OPT(k_target_full[i], i, i % (half ? 2 : 4), half ? 290 : 300, (half ? 130 : 180) + i / (half ? 2 : 4) * 90, 3);
    if (kind == MR_MENU_REF)
        for (int i = 0; i < MR_TUNE_REFS; ++i) OPT(k_ref_names[i], i, i, half ? 140 : 300, 180, 3);
    if (kind == MR_MENU_SPAN)   /* WAVE above, STREAM below */
        for (int i = 0; i < MR_SCOPE_SPANS; ++i)
            OPT(strchr(k_span_names[i], ' ') + 1, i, i < 4 ? i : i - 4, i < 4 ? (half ? 140 : 240) : (half ? 118 : 240), i < 4 ? 140 : 250, 3),
                o[n - 1].x += i > 4 && half ? 20 : 0;   /* 0.5 S is wider */
    if (kind == MR_MENU_ZOOM)
        for (int i = 0; i < MR_SCOPE_ZOOMS; ++i) OPT(k_zoom_names[i], i, i, half ? 90 : 200, 180, 3), o[n - 1].x += i && half ? 20 : 0;   /* AUTO is wider */
#undef OPT
    return n;
}
static int menu_cur(const mr_ui_t* ui, int kind) {
    return kind == MR_MENU_NAME ? ui->mode[ui->menu_win] : kind == MR_MENU_TARGET ? ui->target : kind == MR_MENU_REF ? ui->tune_ref
         : kind == MR_MENU_SPAN ? ui->scope_span : ui->scope_zoom;
}

/* the row under a window: HOLD at the left, RESET (where it clears something), WIDE / SPLIT at the right */
enum { BTN_HOLD, BTN_RESET, BTN_WIDE };
static int bar_btn(const mr_ui_t* ui, int b, int ox, int W, const char** l) {   /* its left edge; -1 not shown */
    *l = b == BTN_HOLD ? "HOLD" : b == BTN_RESET ? "RESET" : ui->wide ? "SPLIT" : "WIDE";
    if (b == BTN_RESET && !resets(ui->mode[ui->bar_win])) return -1;
    return b == BTN_HOLD ? ox + 40 : b == BTN_RESET ? ox + (W < 1000 ? 210 : 260) : ox + W - 40 - text_width(*l, 3);
}
static int bar_hit(const mr_ui_t* ui, int x, int ox, int W) {
    for (int b = 0; b < 3; ++b) {
        const char* l;
        const int bx = bar_btn(ui, b, ox, W, &l);
        if (bx >= 0 && x >= bx - 24 && x < bx + text_width(l, 3) + 24) return b;
    }
    return -1;
}

static int ev_out(mr_touch_ev_t* out, int k, int ev, int arg) { out[k].ev = ev, out[k].arg = arg; return k + 1; }

int mr_ui_touch(mr_ui_t* ui, int ev, int arg, mr_touch_ev_t out[3]) {
    const int x = arg & 0xFFFF, y = arg >> 16;
    int w = -1, ox = 0, W = 0, k = 0;
    for (int i = 0; i < 2 && (ev == MR_EV_TAP || (ev == MR_EV_PRESS && arg >= 0)); ++i)
        if (win_box(ui, i, &ox, &W) && x >= ox && x < ox + W) { w = i; break; }
    ui->quiet_s = 0;
    if (ev == MR_EV_PRESS) {   /* only the RESET button cares */
        ui->press_s = w >= 0 && ui->bar_s > 0 && w == ui->bar_win && y >= BAR_Y && bar_hit(ui, x, ox, W) == BTN_RESET ? 0.0f : -1.0f;
        return 0;
    }
    if (ev == MR_EV_KEY_DOWN && arg == MR_KEY_HOLD && ui->press_s >= 0) return 0;   /* a finger kept on RESET: not HOLD */
    if (ev != MR_EV_TAP) {   /* a gesture: lists close, and it goes through as it is */
        ui->menu = MR_MENU_NONE;
        if (ev == MR_EV_KEY_DOWN && arg == MR_KEY_WIDE) ui->bar_s = 0;
        return ev_out(out, k, ev, arg);
    }
    if (w < 0) return 0;
    if (ui->menu) {   /* a list is open: a choice, or anywhere else closes it */
        const int kind = ui->menu;
        ui->menu = MR_MENU_NONE;
        if (w != ui->menu_win) return 0;
        opt_t o[MR_MODE_COUNT];
        for (int i = 0, n = menu_opts(ui, kind, ox, W, o); i < n; ++i)
            if (x >= o[i].x - 12 && x < o[i].x + text_width(o[i].l, o[i].p) + 24 && y >= o[i].y - 22 && y < o[i].y + 7 * o[i].p + 26) {
                const int what = kind == MR_MENU_NAME ? MR_SET_MODE_A + w : kind == MR_MENU_TARGET ? MR_SET_TARGET
                               : kind == MR_MENU_REF ? MR_SET_REF : kind == MR_MENU_SPAN ? MR_SET_SPAN : MR_SET_ZOOM;
                return ev_out(out, k, MR_EV_SET, what << 8 | o[i].v);
            }
        return 0;
    }
    if (ui->bar_s > 0 && w == ui->bar_win && y >= BAR_Y) {   /* the button row */
        const int b = bar_hit(ui, x, ox, W);
        if (b == BTN_HOLD) k = ev_out(out, k, MR_EV_KEY_DOWN, MR_KEY_HOLD);
        if (b == BTN_WIDE) k = ev_out(out, k, MR_EV_KEY_DOWN, MR_KEY_WIDE);
        ui->bar_s = b == BTN_WIDE || b < 0 ? 0.0f : 4.0f;   /* between the buttons: closes it; RESET goes by being held (mr_ui_tick) */
        return k;
    }
    if (!ui->wide && !ui->pet.on) k = ev_out(out, k, MR_EV_KEY_DOWN, w ? MR_KEY_B : MR_KEY_A);   /* select it, as before */
    if (y >= HEAD_H) {   /* the body: the buttons, or a second tap puts them away */
        ui->bar_s = ui->bar_s > 0 && ui->bar_win == w ? 0.0f : 4.0f;
        ui->bar_win = (uint8_t)w;
        return k;
    }
    ui->bar_s = 0;
    int kind = x < ox + W / 2 ? MR_MENU_NAME : setting_of(ui->mode[w]);
    if (kind != MR_MENU_NAME && ui->hold) return ev_out(out, k, MR_EV_KEY_DOWN, MR_KEY_HOLD);   /* HOLD in the header: tap to let go */
    if (kind == MR_MENU_SPAN && x >= ox + W - 40 - text_width(k_zoom_names[ui->scope_zoom % MR_SCOPE_ZOOMS], 3) - 27) kind = MR_MENU_ZOOM;
    if (kind) {
        ui->menu = (uint8_t)kind;
        ui->menu_win = (uint8_t)w;
        ui->menu_s = 8.0f;
    }
    return k;
}

/* the open list, or the button row, over window w */
static void taps_draw(const mr_ui_t* ui, int w) {
    int ox, W;
    if (!win_box(ui, w, &ox, &W)) return;
    if (ui->menu && ui->menu_win == w) {
        fill(ox, 74, W, MR_H - 74, C_BG);
        if (ui->menu == MR_MENU_SPAN) {
            text(ox + 40, 112, "WAVE", 2, C_GREY, AL_LEFT);
            text(ox + 40, 222, "STREAM", 2, C_GREY, AL_LEFT);
        }
        opt_t o[MR_MODE_COUNT];
        const int cur = menu_cur(ui, ui->menu);
        for (int i = 0, n = menu_opts(ui, ui->menu, ox, W, o); i < n; ++i) {
            text(o[i].x, o[i].y, o[i].l, o[i].p, o[i].v == cur ? C_WHITE : C_GREY, AL_LEFT);
            if (o[i].v == cur) fill(o[i].x, o[i].y + 7 * o[i].p + 7, text_width(o[i].l, o[i].p), 3, C_ORANGE);
        }
    } else if (ui->bar_s > 0 && ui->bar_win == w) {
        fill(ox, BAR_Y, W, MR_H - BAR_Y, C_BG);
        fill(ox + 40, BAR_Y, W - 80, 1, (rgb_t){0x2A, 0x2A, 0x28});
        for (int b = 0; b < 3; ++b) {
            const char* l;
            const int bx = bar_btn(ui, b, ox, W, &l);
            if (bx < 0) continue;
            const int hot = (b == BTN_HOLD && ui->hold) || (b == BTN_RESET && ui->reset_flash_s > 0);
            text(bx, 352, l, 3, hot ? C_ORANGE : C_WHITE, AL_LEFT);
            if (b == BTN_RESET) {   /* dots under it fill while it is held */
                const float f = ui->reset_flash_s > 0 ? 1.0f : ui->press_s >= 0 ? ui->press_s / 0.5f : 0.0f;
                for (int i = 0; i < 9; ++i) fill(bx + i * (text_width(l, 3) - 3) / 8, 384, 3, 3, i < f * 9 ? C_ORANGE : (rgb_t){0x2A, 0x2A, 0x28});
            }
        }
    }
}

/* mix every pixel of columns x .. x+w-1 in the rows being drawn toward c by a */
static void wash(int x, int w, rgb_t c, float a) {
    if (a <= 0.0f) return;
    const int m = a >= 1.0f ? 256 : (int)(a * 256.0f);
    c = dimmed(c);
    for (int j = clip_y0; j < clip_y1; ++j) {
#ifdef MR_RGB565
        uint16_t* p = (uint16_t*)fb + (size_t)(j - clip_y0) * MR_W + x;
        for (int i = 0; i < w; ++i, ++p) {
            const int r = (*p >> 8) & 0xF8, g = (*p >> 3) & 0xFC, b = (*p << 3) & 0xF8;
            *p = pack_raw((rgb_t){(uint8_t)(r + (c.r - r) * m / 256), (uint8_t)(g + (c.g - g) * m / 256), (uint8_t)(b + (c.b - b) * m / 256)});
        }
#else
        uint8_t* p = fb + ((size_t)(j - clip_y0) * MR_W + x) * 3;
        for (int i = 0; i < w; ++i, p += 3) {
            p[0] = (uint8_t)(p[0] + (c.r - p[0]) * m / 256);
            p[1] = (uint8_t)(p[1] + (c.g - p[1]) * m / 256);
            p[2] = (uint8_t)(p[2] + (c.b - p[2]) * m / 256);
        }
#endif
    }
}

/* calling Pip, over the picture: its place dims, a glow builds there, the dots, then the flash */
static void summon_draw(const mr_ui_t* ui) {
    const float e = ui->sum_p * ui->sum_p;
    const int w = ui->sum_full ? MR_W : MR_W / 2;
    float tx, ty, sx;
    sum_where(ui, &tx, &ty, &sx);
    if (e > 0) {
        wash(0, w, C_BG, 0.55f * e);
        const float R = 40.0f + 120.0f * e;
        for (int j = (int)(ty - R); j <= (int)(ty + R); ++j) {
            if (j < clip_y0 || j >= clip_y1) continue;
            for (int i = (int)(tx - R); i <= (int)(tx + R); ++i) {
                const float dx = (float)i - tx, dy = (float)j - ty, d2 = dx * dx + dy * dy;
                if (d2 < R * R) blend(i, j, C_ORANGE, 0.55f * e * (1.0f - sqrtf(d2) / R));
            }
        }
    }
    for (int i = 0; i < MR_SUM_DOTS; ++i) {
        const __typeof__(ui->sum_dot[0])* d = &ui->sum_dot[i];
        if (d->life >= d->max) continue;
        const float k = d->life / d->max, a = d->out ? 1.0f - k : fminf(1.0f, k * 4.0f) * (1.0f - k * k);
        if (a > 0.15f) disc(d->x, d->y, d->sz * (0.4f + 0.6f * a), d->white ? C_WHITE : C_ORANGE);   /* fades by shrinking: a dark dot would spot the glow */
    }
    if (ui->sum_flash < 0.35f) wash(0, w, C_WHITE, 0.85f * (1.0f - ui->sum_flash / 0.35f));
}

/* one window: its screen, with the header's tap marks, then its open list or buttons */
static void win(const mr_ui_t* ui, int w, int x, int W) {
    const int m = ui->mode[w] % MR_MODE_COUNT;
    hd_set = setting_of(m);
    hd_open = ui->menu && ui->menu_win == w ? ui->menu : 0;
    k_screens[m](ui, x, W);
    hd_set = -1, hd_open = 0;
    taps_draw(ui, w);
}

void mr_render(const mr_ui_t* ui, uint8_t* rgb) { mr_render_rows(ui, rgb, 0, MR_H); }

void mr_render_rows(const mr_ui_t* ui, uint8_t* rgb, int y0, int y1) {
    fb = rgb;
    if (y0 == 0) ++frame_no;
    clip_y0 = y0 - ui->sum_dy;   /* the shake, up and down: these rows hold the picture drawn sum_dy higher */
    clip_y1 = y1 - ui->sum_dy;
    holding = ui->hold;
    dim_sh = ui->dim_on && ui->have_frame && ui->stale_s <= 0.2f && ui->quiet_s > MR_DIM_S ? 2 : 0;   /* quiet: a quarter as bright */
    fill(0, clip_y0, MR_W, clip_y1 - clip_y0, C_BG);

    const int live = ui->have_frame && ui->stale_s <= 0.2f;
    if (ui->pet.on) {   /* Pip: the whole screen, or the left half beside the selected meter */
        const mr_pet_t* p = &ui->pet;
        if (mr_pet_full(p)) scr_pet(ui, 0, MR_W);
        else {
            scr_pet(ui, 0, MR_W / 2);
            win(ui, ui->sel, MR_W / 2, MR_W / 2);
        }
    } else if (!live) {   /* nothing from the plugin: the wordmark, and what to do */
        const int lx = (MR_W - mr_logo_w) / 2, ly = 128;
        if (ly + mr_logo_h > clip_y0 && ly < clip_y1)
            for (int j = 0; j < mr_logo_h; ++j)
                for (int i = 0; i < mr_logo_w; ++i)
                    blend(lx + i, ly + j, C_WHITE, (float)mr_logo[j * mr_logo_w + i] / 255.0f);
        text(MR_W / 2, 250, "PUT MR-1 ON THE MASTER TRACK", 3, C_GREY, AL_CENTER);
    } else if (ui->wide) {
        win(ui, ui->sel, 0, MR_W);
        fill(40, 0, 40, 3, C_ORANGE);
    } else {   /* two windows; the 80 px gap between their margins does the divider's job */
        win(ui, 0, 0, MR_W / 2);
        win(ui, 1, MR_W / 2, MR_W / 2);
        fill(ui->sel == 0 ? 40 : MR_W / 2 + 40, 0, 40, 3, C_ORANGE);   /* the selected window */
    }
    clip_y0 = y0, clip_y1 = y1;
    if (ui->sum_dx) {   /* and sideways: each row slides, black comes in behind */
        const int dx = ui->sum_dx, n = MR_W - abs(dx);
        for (int j = 0; j < y1 - y0; ++j) {
            uint8_t* row = rgb + (size_t)j * MR_W * MR_BPP;
            if (dx > 0) memmove(row + (size_t)dx * MR_BPP, row, (size_t)n * MR_BPP), memset(row, 0, (size_t)dx * MR_BPP);
            else memmove(row, row - (size_t)dx * MR_BPP, (size_t)n * MR_BPP), memset(row + (size_t)n * MR_BPP, 0, (size_t)-dx * MR_BPP);
        }
    }
    summon_draw(ui);
}
