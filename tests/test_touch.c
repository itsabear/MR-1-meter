/* touch gestures -> key and knob events */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "mr/render.h"

const float mr_rta_centres[MR_RTA_BANDS];   /* the renderer wants it (RTA labels); the DSP that defines it isn't linked here */
static mr_touch_t g;
static mr_touch_ev_t ev[8];
static int nev;

/* one finger (or n) from (x0,y0) to (x1,y1) over ms, polled every 20 ms, starting at t */
static void stroke(uint32_t t, int n, int x0, int y0, int x1, int y1, int ms, int wide) {
    nev = 0;
    for (int s = 0; s <= ms; s += 20) {
        int x = x0 + (x1 - x0) * s / (ms ? ms : 1), y = y0 + (y1 - y0) * s / (ms ? ms : 1);
        nev += mr_touch_feed(&g, t + (uint32_t)s, n, x, y, wide, ev + nev);
    }
    nev += mr_touch_feed(&g, t + (uint32_t)ms + 20, 0, 0, 0, wide, ev + nev);
    int k = 0;   /* PRESS (finger down / up) checked on its own below; the rest compared here */
    for (int i = 0; i < nev; ++i)
        if (ev[i].ev != MR_EV_PRESS) ev[k++] = ev[i];
    nev = k;
}
static mr_touch_ev_t out[3];
static int tap(mr_ui_t* ui, int x, int y) { return mr_ui_touch(ui, MR_EV_TAP, x | y << 16, out); }
static int was(int i, int e, int a) { return out[i].ev == e && out[i].arg == a; }
static int is(int i, int e, int a) { return ev[i].ev == e && ev[i].arg == a; }

int main(void) {
    memset(&g, 0, sizeof g);
    stroke(0, 1, 200, 200, 202, 201, 100, 0);           /* tap left: where it landed */
    assert(nev == 1 && is(0, MR_EV_TAP, 200 | 200 << 16));
    stroke(1000, 1, 900, 200, 900, 200, 100, 0);        /* tap right */
    assert(nev == 1 && is(0, MR_EV_TAP, 900 | 200 << 16));
    stroke(1200, 1, 905, 205, 905, 205, 60, 0);         /* ...again, quickly: WIDE */
    assert(nev == 1 && is(0, MR_EV_KEY_DOWN, MR_KEY_WIDE));
    stroke(3000, 1, 900, 200, 900, 200, 60, 1);         /* tap in WIDE: still a tap (the header's lists) */
    assert(nev == 1 && is(0, MR_EV_TAP, 900 | 200 << 16));
    {   /* PRESS: down where it landed, up when it lifts or moves */
        mr_touch_ev_t e[3];
        memset(&g, 0, sizeof g);
        assert(mr_touch_feed(&g, 4000, 1, 210, 350, 0, e) == 1 && e[0].ev == MR_EV_PRESS && e[0].arg == (210 | 350 << 16));
        assert(mr_touch_feed(&g, 4020, 1, 260, 350, 0, e) == 1 && e[0].ev == MR_EV_PRESS && e[0].arg == -1);
        assert(mr_touch_feed(&g, 4040, 0, 0, 0, 0, e) == 0);   /* a drag that was neither: nothing more */
    }
    stroke(5000, 1, 1000, 200, 800, 210, 200, 0);       /* swipe left on B: select B, next screen */
    assert(nev == 2 && is(0, MR_EV_KEY_DOWN, MR_KEY_B) && is(1, MR_EV_TURN, 1));
    stroke(7000, 1, 100, 200, 400, 190, 200, 1);        /* swipe right in WIDE: previous screen only */
    assert(nev == 1 && is(0, MR_EV_TURN, -1));
    stroke(9000, 1, 300, 100, 310, 300, 200, 0);        /* swipe down: next target */
    assert(nev == 1 && is(0, MR_EV_PUSH, 0));
    stroke(11000, 1, 300, 200, 300, 200, 800, 0);       /* held still: HOLD, once, no tap after */
    assert(nev == 1 && is(0, MR_EV_KEY_DOWN, MR_KEY_HOLD));
    stroke(13000, 2, 300, 200, 300, 200, 1200, 0);      /* two fingers held: RESET, once */
    assert(nev == 1 && is(0, MR_EV_KEY_DOWN, MR_KEY_RESET));
    stroke(15000, 2, 300, 200, 300, 200, 300, 0);       /* two-finger tap: nothing */
    assert(nev == 0);
    stroke(17000, 1, 300, 200, 360, 240, 200, 0);       /* a short diagonal drag: nothing */
    assert(nev == 0);
    stroke(19000, 2, 200, 200, 400, 210, 200, 0);       /* two fingers right on A: select A, longer scope */
    assert(nev == 2 && is(0, MR_EV_KEY_DOWN, MR_KEY_A) && is(1, MR_EV_SPAN, 1));
    stroke(21000, 2, 900, 300, 905, 100, 200, 1);       /* two fingers up in WIDE: zoom in only */
    assert(nev == 1 && is(0, MR_EV_ZOOM, 1));
    stroke(23000, 2, 900, 100, 900, 300, 1400, 0);      /* a slow two-finger swipe down: zoom out, never RESET */
    assert(nev == 2 && is(0, MR_EV_KEY_DOWN, MR_KEY_B) && is(1, MR_EV_ZOOM, -1));
    stroke(25000, 3, 300, 200, 300, 200, 2200, 0);     /* three fingers held 2 s: Pip, and no RESET on the way */
    assert(nev == 1 && is(0, MR_EV_PET, 0));
    {   /* the hold toward Pip: grows with three still fingers, nothing for two or once fired */
        mr_touch_t t; memset(&t, 0, sizeof t); mr_touch_ev_t o[3];
        mr_touch_feed(&t, 1000, 3, 300, 200, 0, o);
        mr_touch_feed(&t, 2000, 3, 300, 200, 0, o);
        assert(mr_touch_charge(&t, 2000) > 0.49f && mr_touch_charge(&t, 2000) < 0.51f);
        mr_touch_feed(&t, 3100, 3, 300, 200, 0, o);
        assert(t.fired && mr_touch_charge(&t, 3100) == 0.0f);
        memset(&t, 0, sizeof t);
        mr_touch_feed(&t, 1000, 2, 300, 200, 0, o);
        mr_touch_feed(&t, 2000, 2, 300, 200, 0, o);
        assert(mr_touch_charge(&t, 2000) == 0.0f);
    }
    {   /* Pip comes in at the size of what was there: one wide meter, the whole screen; two, the left half */
        mr_ui_t ui;
        mr_ui_init(&ui);
        mr_pet_clock(&ui.pet, 1797000000u);
        ui.pet.s.stage = MR_PET_ADULT; ui.pet.s.alive = 1; ui.pet.s.age_h = 400; ui.pet.s.name[0] = 'A';
        ui.pet.link = 1;
        mr_ui_pet_toggle(&ui);
        assert(ui.pet.on && !mr_pet_full(&ui.pet) && !ui.sum_full && ui.sum_kick == 1.0f);
        mr_ui_pet_toggle(&ui);
        assert(!ui.pet.on);
        ui.wide = 1;
        mr_ui_pet_toggle(&ui);
        assert(ui.pet.on && mr_pet_full(&ui.pet) && ui.sum_full);
        ui.summon = 0.9f, ui.sum_x = 1000, ui.sum_y = 250;   /* held: it builds and shakes, dots circling the fingers; let go: it settles */
        for (int i = 0; i < 30; ++i) mr_ui_tick(&ui, NULL, 1.0f / 60);
        assert(ui.sum_p > 0.7f);
        {
            float mx = 0; int n = 0;
            for (int i = 0; i < MR_SUM_DOTS; ++i) if (ui.sum_dot[i].life < ui.sum_dot[i].max && !ui.sum_dot[i].out) mx += ui.sum_dot[i].x, ++n;
            assert(n > 10 && fabsf(mx / (float)n - 1000) < 150);
        }
        ui.summon = 0;
        for (int i = 0; i < 60; ++i) mr_ui_tick(&ui, NULL, 1.0f / 60);
        assert(ui.sum_p == 0.0f && ui.sum_kick == 0.0f && ui.sum_dx == 0 && ui.sum_dy == 0);
    }
    {   /* the up/down swipe: next target, but on TUNE the tuner's A, and the target stays */
        mr_ui_t ui;
        mr_ui_init(&ui);
        mr_ui_event(&ui, MR_EV_PUSH, 0);
        assert(ui.target == 1 && ui.tune_ref == 0);
        ui.mode[ui.sel] = MR_MODE_TUNE;
        mr_ui_event(&ui, MR_EV_PUSH, 0);
        assert(ui.target == 1 && ui.tune_ref == 1 && mr_tune_ref_hz(ui.tune_ref) == 441.0f);
        for (int i = 0; i < 3; ++i) mr_ui_event(&ui, MR_EV_PUSH, 0);
        assert(ui.tune_ref == 0);   /* 442, 432, back to 440 */
        mr_ui_event(&ui, MR_EV_TURN, 1);   /* TUNE is the last screen: one more is LOUD again */
        assert(ui.mode[ui.sel] == MR_MODE_LOUD);
    }
    {   /* the dimming clock: silence counts, sound and touches clear it */
        mr_ui_t ui;
        mr_ui_init(&ui);
        mr_frame_t f;
        memset(&f, 0, sizeof f);
        f.peak_l = f.peak_r = -90.0f;
        for (int i = 0; i < 70 * 50; ++i) mr_ui_tick(&ui, &f, 0.02f);   /* 70 s of silence */
        assert(ui.quiet_s > MR_DIM_S);
        f.peak_l = -20.0f;
        mr_ui_tick(&ui, &f, 0.02f);
        assert(ui.quiet_s == 0.0f);   /* sound: awake */
        f.peak_l = -90.0f;
        for (int i = 0; i < 70 * 50; ++i) mr_ui_tick(&ui, &f, 0.02f);
        mr_ui_event(&ui, MR_EV_KEY_DOWN, MR_KEY_A);
        assert(ui.quiet_s == 0.0f);   /* a touch: awake */
    }
    {   /* tap controls: the header's lists, and the buttons under a window */
        mr_ui_t ui;
        mr_ui_init(&ui);
        assert(tap(&ui, 100, 40) == 1 && was(0, MR_EV_KEY_DOWN, MR_KEY_A) && ui.menu == MR_MENU_NAME && ui.menu_win == 0);
        assert(tap(&ui, 240, 275) == 1 && was(0, MR_EV_SET, MR_SET_MODE_A << 8 | MR_MODE_SCOPE) && !ui.menu);   /* SCOPE */
        mr_ui_event(&ui, out[0].ev, out[0].arg);
        assert(ui.mode[0] == MR_MODE_SCOPE);
        assert(tap(&ui, 1100, 40) == 1 && was(0, MR_EV_KEY_DOWN, MR_KEY_B) && !ui.menu);   /* RTA: nothing to set */
        assert(tap(&ui, 600, 40) == 1 && ui.menu == MR_MENU_ZOOM);   /* the scope's zoom, at the right */
        assert(tap(&ui, 1000, 300) == 0 && !ui.menu);                /* the other window: just closes it */
        assert(tap(&ui, 470, 40) == 1 && ui.menu == MR_MENU_SPAN);   /* the scope's span */
        assert(tap(&ui, 45, 255) == 1 && was(0, MR_EV_SET, MR_SET_SPAN << 8 | 4));   /* STREAM 0.5 S */
        ui.mode[0] = MR_MODE_LOUD;
        assert(tap(&ui, 500, 40) == 1 && ui.menu == MR_MENU_TARGET);
        assert(tap(&ui, 45, 225) == 1 && was(0, MR_EV_SET, MR_SET_TARGET << 8 | 2));   /* CLUB */
        mr_ui_event(&ui, out[0].ev, out[0].arg);
        assert(ui.target == 2);
        assert(tap(&ui, 300, 200) == 1 && ui.bar_s > 0 && ui.bar_win == 0);   /* the body: the buttons */
        assert(tap(&ui, 50, 360) == 1 && was(0, MR_EV_KEY_DOWN, MR_KEY_HOLD));
        ui.hold = 1;
        assert(tap(&ui, 500, 40) == 2 && was(1, MR_EV_KEY_DOWN, MR_KEY_HOLD) && !ui.menu);   /* HOLD in the header lets go */
        ui.hold = 0;
        assert(tap(&ui, 300, 200) == 1);
        mr_ui_touch(&ui, MR_EV_PRESS, 220 | 360 << 16, out);   /* RESET, held */
        assert(ui.press_s == 0.0f);
        int act = 0;
        for (int i = 0; i < 30; ++i) act |= mr_ui_tick(&ui, NULL, 0.02f);   /* 0.6 s */
        assert(act == MR_ACT_RESET_INTEGRATED);
        assert(mr_ui_touch(&ui, MR_EV_KEY_DOWN, MR_KEY_HOLD, out) == 0);   /* the long press on it is not HOLD */
        mr_ui_touch(&ui, MR_EV_PRESS, -1, out);
        assert(ui.press_s < 0);
        mr_ui_touch(&ui, MR_EV_PRESS, 220 | 360 << 16, out);   /* let go early: no RESET */
        mr_ui_touch(&ui, MR_EV_PRESS, -1, out);
        act = 0;
        for (int i = 0; i < 30; ++i) act |= mr_ui_tick(&ui, NULL, 0.02f);
        assert(act == 0);
        assert(tap(&ui, 300, 200) == 1 && ui.bar_s <= 0);   /* a second tap on the body puts the buttons away */
        assert(tap(&ui, 300, 200) == 1 && ui.bar_s > 0);
        ui.mode[0] = MR_MODE_RTA;
        assert(tap(&ui, 220, 360) == 0 && ui.bar_s <= 0);   /* no RESET on RTA: nothing there, so it closes */
        assert(tap(&ui, 300, 200) == 1 && ui.bar_s > 0);
        assert(mr_ui_touch(&ui, MR_EV_TURN, 1, out) == 1 && was(0, MR_EV_TURN, 1));   /* gestures go through */
        for (int i = 0; i < 300; ++i) mr_ui_tick(&ui, NULL, 0.02f);
        assert(ui.bar_s <= 0);   /* the buttons go after 4 s */
        mr_ui_event(&ui, MR_EV_SET, MR_SET_ZOOM << 8 | 99);   /* out of range: ignored */
        assert(ui.scope_zoom == 0);
    }
    {   /* scope AUTO zoom glides: a quiet sine fills the height; one loud hit zooms out fast, then back in slowly */
        static mr_ui_t ui;
        static mr_frame_t f;
        mr_ui_init(&ui);
        ui.mode[0] = MR_MODE_SCOPE;
        f.scope_hz = 24000.0f;
        f.scope_shift = 3;   /* the plugin's x8: a sine at 1/10 full scale stored at 0.8 */
        for (int i = 0; i < MR_SCOPE_POINTS; ++i) f.scope[i] = (int8_t)(i % 40 < 20 ? 100 : -100);
        for (int i = 0; i < 120; ++i) mr_ui_tick(&ui, &f, 1.0f / 60);
        assert(ui.scope_z > 7.0f && ui.scope_z < 9.0f);   /* 0.8 / (100 / 127 / 8) = 8.1 */
        f.scope_shift = 0;
        f.scope[MR_SCOPE_POINTS - 5] = 127;   /* a hit at full scale */
        for (int i = 0; i < 6; ++i) mr_ui_tick(&ui, &f, 1.0f / 60);
        assert(ui.scope_z < 2.0f);
        f.scope_shift = 3;
        f.scope[MR_SCOPE_POINTS - 5] = 100;
        mr_ui_tick(&ui, &f, 1.0f / 60);
        const float z = ui.scope_z;
        for (int i = 0; i < 6; ++i) mr_ui_tick(&ui, &f, 1.0f / 60);
        assert(ui.scope_z < z * 1.3f);   /* no jump back in */
        for (int i = 0; i < 400; ++i) mr_ui_tick(&ui, &f, 1.0f / 60);
        assert(ui.scope_z > 7.0f);       /* but back in the end */
    }
    puts("touch: all passed");
    return 0;
}
