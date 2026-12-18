/*
 * MR-1 screen renderer and UI state. Plain C99, no allocation, no OS calls:
 * the same file builds into the plugin's simulator and the ESP32-P4 firmware.
 *
 * Use:
 *   mr_ui_t ui;  mr_ui_init(&ui);
 *   every frame:  act = mr_ui_tick(&ui, frame_or_NULL, dt_seconds);
 *                 mr_render(&ui, rgb);              // MR_W * MR_H * 3 bytes, RGB888
 *                                                   // (or * 2, RGB565, when built with MR_RGB565)
 *   input:        act = mr_ui_event(&ui, MR_EV_KEY_DOWN, MR_KEY_HOLD); ...
 *   leds:         mr_ui_leds(&ui, on);              // one byte per key, 0 or 1
 *   touch:        k = mr_touch_feed(&t, ms, fingers, x, y, ui.wide, ev);   // every poll; 0..3 events
 *                 for each: n = mr_ui_touch(&ui, ev[i].ev, ev[i].arg, set);
 *                 for those: act = mr_ui_event(&ui, set[j].ev, set[j].arg)  (RESET: fires at once)
 * An action (MR_ACT_RESET_INTEGRATED) must be passed back to the measuring side.
 */
#ifndef MR_RENDER_H
#define MR_RENDER_H

#include <stdint.h>
#include "mr/frame.h"
#include "mr/pet.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MR_W 1280
#define MR_H 400
#define MR_HIST 310
#define MR_NUM_HZ 3   /* numeric readouts change this often, so they can be read */
#define MR_SCOPE_SPANS 9     /* the scope's durations: WAVE 2, 5, 10, 20 ms, then STREAM 0.5, 1, 2, 4, 8 s */
#define MR_SCOPE_ZOOMS 6     /* AUTO, X1, X2, X4, X8, X16 */
#define MR_WAVE_HIST (8 * 60 * MR_WAVE_SLICES)   /* STREAM history: 8 s of slices */
#define MR_TUNE_REFS 4       /* the tuner's A: 440, 441, 442, 432 Hz */

/* new screens go at the end: saved projects store these numbers */
enum { MR_MODE_LOUD, MR_MODE_RTA, MR_MODE_PHASE, MR_MODE_PPM, MR_MODE_VU, MR_MODE_NODES, MR_MODE_HIST, MR_MODE_SCOPE, MR_MODE_TUNE, MR_MODE_COUNT };
enum { MR_KEY_A, MR_KEY_B, MR_KEY_WIDE, MR_KEY_HOLD, MR_KEY_RESET, MR_KEY_COUNT };
/* SPAN: the scope's duration one step longer (+1) or shorter (-1); ZOOM: one step bigger (+1) or smaller (-1),
   AUTO is the step below X1 */
/* PET: three fingers held still 2 s, Pip shown or hidden (the box does this itself; never sent to the plugin) */
/* TAP, PRESS: from mr_touch_feed, for mr_ui_touch only (arg: x | y << 16; PRESS -1: the finger lifted or moved) */
/* SET: a setting picked from a list, arg = MR_SET_ << 8 | value */
enum { MR_EV_KEY_DOWN, MR_EV_KEY_UP, MR_EV_TURN, MR_EV_PUSH, MR_EV_SPAN, MR_EV_ZOOM, MR_EV_PET, MR_EV_TAP, MR_EV_PRESS, MR_EV_SET };
enum { MR_SET_MODE_A, MR_SET_MODE_B, MR_SET_TARGET, MR_SET_REF, MR_SET_SPAN, MR_SET_ZOOM };
enum { MR_MENU_NONE, MR_MENU_NAME, MR_MENU_TARGET, MR_MENU_REF, MR_MENU_SPAN, MR_MENU_ZOOM };
enum { MR_ACT_NONE = 0, MR_ACT_RESET_INTEGRATED = 1 };
enum { MR_TARGET_COUNT = 4 };

#define MR_SUM_DOTS 96   /* calling Pip: dots in the air at once */
typedef struct {
    /* persistent settings (save these) */
    uint8_t mode[2];      /* window A, window B */
    uint8_t sel;          /* 0 = A, 1 = B */
    uint8_t wide;
    uint8_t target;       /* index into the delivery targets */
    uint8_t scope_span;   /* index into the scope's durations; it picks WAVE or STREAM */
    uint8_t scope_zoom;   /* 0 = AUTO, else X 2^(zoom - 1) */
    uint8_t tune_ref;     /* index into the tuner's A (440 first) */

    /* live state */
    uint8_t hold;
    uint8_t have_frame;
    float   stale_s;      /* seconds since the last new frame */
    float   reset_held_s; /* < 0 when RESET is up */
    uint8_t reset_fired;
    float   reset_flash_s;
    float   clock_s;
    mr_frame_t f;         /* latest frame: bars, needles, scope */
    mr_frame_t n;         /* held copy for the numbers, refreshed MR_NUM_HZ times a second */
    float      num_t;

    float hist[MR_HIST];
    int   hist_pos, hist_fill;
    float hist_t;
    float rta[MR_RTA_BANDS];
    float pk_hold[2], pk_hold_t[2];
    float gonio_gain;
    int8_t   gonio_prev[MR_GONIO_POINTS][2];   /* the scope one frame back, drawn fainter (persistence) */
    uint16_t gonio_prev_count;
    int16_t  wave_hist[MR_WAVE_HIST][2][2];    /* STREAM: the frames' slices, oldest overwritten */
    int      wave_pos, wave_fill;
    float    scope_z, scope_pk;                /* WAVE AUTO: the zoom (1 .. 16, gliding), and the loudest point in view, held */
    float    tune_meas, tune_d, tune_v;        /* TUNE's vernier: the cents smoothed, where the scale is and its speed */
    float    tune_in_s, tune_shown, tune_shown_t;   /* seconds within 0.1 cent; the cents as written, and its clock */
    uint8_t  tune_lock;                        /* in tune (green): within 1 cent for 0.5 s, off past 1.5 */
    uint8_t  dim_on;                           /* set by the box: dim the picture when quiet (not in the plugin) */
    float    quiet_s;                          /* seconds of silence with no touch or setting change */
    mr_pet_t pet;                              /* Pip, the box's hidden bear (the plugin leaves it off) */
    uint8_t  menu, menu_win;                   /* tap controls: a list open over a window (MR_MENU_), */
    uint8_t  bar_win;                          /* the HOLD / RESET / WIDE row under a window while bar_s > 0, */
    float    menu_s, bar_s, press_s;           /* seconds left of each; the RESET button held (< 0: not) */
    float    summon;                           /* set by the box: how far the three-finger hold is (0..1; 0 when not held) */
    float    sum_x, sum_y;                     /* set by the box with it: the middle of the fingers, picture pixels */
    float    sum_p, sum_kick, sum_flash;       /* calling Pip: the build-up, the kick, seconds since the burst */
    uint8_t  sum_full;                         /* where Pip comes: the whole screen, or the left half */
    int8_t   sum_dx, sum_dy;                   /* this frame's shake */
    uint32_t sum_rng;
    struct { float x, y, a, r, spin, vx, vy, life, max, sz; uint8_t white, out; } sum_dot[MR_SUM_DOTS];
} mr_ui_t;

/* Pip shown or hidden, with the burst at the end of the three-finger hold. Shown, Pip takes the screen if one
   meter had it, else the left half. Use this, not mr_pet_toggle, on the box. */
void        mr_ui_pet_toggle(mr_ui_t* ui);

#define MR_DIM_S 60.0f   /* this long quiet with the plugin there: the picture at a quarter brightness */

void        mr_ui_init(mr_ui_t* ui);
int         mr_ui_event(mr_ui_t* ui, int ev, int arg);
int         mr_ui_tick(mr_ui_t* ui, const mr_frame_t* fresh, float dt);
void        mr_ui_leds(const mr_ui_t* ui, uint8_t on[MR_KEY_COUNT]);
void        mr_render(const mr_ui_t* ui, uint8_t* rgb);
/* draw only rows y0 .. y1-1 into a strip buffer of (y1 - y0) rows (for devices short of fast RAM) */
void        mr_render_rows(const mr_ui_t* ui, uint8_t* rgb, int y0, int y1);

/* Touch, in picture pixels (0..MR_W-1, 0..MR_H-1). Turns gestures into the events above:
   tap: TAP (mr_ui_touch makes it a choice)   finger down: PRESS     double-tap: WIDE     one finger held still 0.6 s: HOLD
   swipe sideways on a window: select it, then TURN (left = next screen)
   swipe up or down: PUSH (next target; on TUNE, next A)   two fingers held still 1 s: RESET (KEY_DOWN, meant at once)
   two fingers swiped sideways: select the window, SPAN (right = longer); up or down: ZOOM (up = bigger)
   three fingers held still 2 s: PET */
typedef struct { int ev, arg; } mr_touch_ev_t;
typedef struct {
    int down, fired, fingers, x0, y0, x, y;
    uint32_t t0;
    int have_tap, tap_x, tap_y;
    uint32_t tap_t;
    int pressed, n;
} mr_touch_t;   /* zero it to start */
/* how far a three-finger hold is toward PET (0..1): 0 when fewer fingers, moved, or already fired */
float       mr_touch_charge(const mr_touch_t* t, uint32_t ms);
int         mr_touch_feed(mr_touch_t* t, uint32_t ms, int fingers, int x, int y, int wide, mr_touch_ev_t out[3]);
/* Tap controls, where the picture is drawn: every event from mr_touch_feed goes through here. Tap a screen's name:
   a list of all screens; its setting (target, A, scope span, zoom): a list of those; anywhere else: select the window
   and show HOLD, RESET (held 0.5 s) and WIDE for 4 s. Returns the events to apply to the settings (0..3);
   mr_ui_tick then returns MR_ACT_RESET_INTEGRATED when RESET was held long enough. */
int         mr_ui_touch(mr_ui_t* ui, int ev, int arg, mr_touch_ev_t out[3]);

const char* mr_mode_name(int mode);
const char* mr_target_name(int target);
const char* mr_scope_span_name(int span);   /* "WAVE 10 MS", "STREAM 4 S" */
const char* mr_scope_zoom_name(int zoom);   /* "AUTO", "X4" */
float       mr_target_lufs(int target);
float       mr_tune_ref_hz(int ref);        /* 440, 441, 442, 432 */

/* dot-matrix font, 5 x 7, ASCII 32..95 (lower case maps to upper) */
extern const uint8_t mr_font5x7[64][7];

#ifdef __cplusplus
}
#endif

#endif
