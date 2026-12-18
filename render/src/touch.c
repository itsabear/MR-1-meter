/* MR-1 touch gestures -> the same events as the keys and knob. See mr/render.h. Plain C99. */
#include "mr/render.h"

#include <stdlib.h>

enum {
    MOVE_PX = 30,        /* further than this and it is no longer a tap or a press */
    SWIPE_PX = 80,
    HOLD_MS = 600,       /* one finger kept still: HOLD */
    RESET_MS = 1000,     /* two fingers kept down: RESET */
    PET_MS = 2000,       /* three: Pip */
    DOUBLE_MS = 350,     /* second tap this soon after the first, near it: WIDE */
};

static int emit(mr_touch_ev_t* out, int k, int ev, int arg) {
    out[k].ev = ev;
    out[k].arg = arg;
    return k + 1;
}

/* the window under x selects it; in WIDE there is only the selected one */
static int pick(mr_touch_ev_t* out, int k, int x, int wide) {
    return wide ? k : emit(out, k, MR_EV_KEY_DOWN, x < MR_W / 2 ? MR_KEY_A : MR_KEY_B);
}

static int xy(int x, int y) { return x | y << 16; }

int mr_touch_feed(mr_touch_t* g, uint32_t ms, int n, int x, int y, int wide, mr_touch_ev_t out[3]) {
    int k = 0;
    g->n = n;
    if (n > 0 && !g->down) {   /* finger lands */
        g->down = 1;
        g->fired = 0;
        g->fingers = n;
        g->x0 = g->x = x;
        g->y0 = g->y = y;
        g->t0 = ms;
        g->pressed = n == 1;   /* a button held (RESET) needs to know when the finger lands */
        return g->pressed ? emit(out, k, MR_EV_PRESS, xy(x, y)) : 0;
    }
    if (n > 0) {               /* still down */
        if (n > g->fingers) g->fingers = n;
        g->x = x;
        g->y = y;
        const int still = abs(x - g->x0) < MOVE_PX && abs(y - g->y0) < MOVE_PX;
        if (g->pressed && (n > 1 || !still)) {   /* no longer a press on one spot */
            g->pressed = 0;
            k = emit(out, k, MR_EV_PRESS, -1);
        }
        if (!g->fired && g->fingers >= 3 && n >= 3 && still && ms - g->t0 >= PET_MS) {
            g->fired = 1;
            return emit(out, k, MR_EV_PET, 0);
        }
        if (!g->fired && g->fingers == 2 && n == 2 && still && ms - g->t0 >= RESET_MS) {   /* still: a slow swipe is not RESET */
            g->fired = 1;
            return emit(out, k, MR_EV_KEY_DOWN, MR_KEY_RESET);
        }
        if (!g->fired && g->fingers == 1 && still && ms - g->t0 >= HOLD_MS) {
            g->fired = 1;
            return emit(out, k, MR_EV_KEY_DOWN, MR_KEY_HOLD);
        }
        return k;
    }
    if (!g->down) return 0;    /* nothing touching, nothing was */
    g->down = 0;               /* finger lifts */
    if (g->pressed) k = emit(out, k, MR_EV_PRESS, -1);
    g->pressed = 0;
    if (g->fired) return k;
    const int dx = g->x - g->x0, dy = g->y - g->y0, ax = abs(dx), ay = abs(dy);
    if (g->fingers > 1) {   /* two-finger swipe: the scope's duration (sideways) or zoom (up, down) */
        if (ax >= SWIPE_PX && ax > 2 * ay) {
            k = pick(out, k, g->x0, wide);
            return emit(out, k, MR_EV_SPAN, dx > 0 ? 1 : -1);
        }
        if (ay >= SWIPE_PX && ay > 2 * ax) {
            k = pick(out, k, g->x0, wide);
            return emit(out, k, MR_EV_ZOOM, dy < 0 ? 1 : -1);   /* up: bigger */
        }
        return k;   /* a two-finger tap */
    }
    if (ax >= SWIPE_PX && ax > 2 * ay) {   /* sideways swipe: the knob, on that window */
        k = pick(out, k, g->x0, wide);
        return emit(out, k, MR_EV_TURN, dx < 0 ? 1 : -1);   /* swipe left: next screen */
    }
    if (ay >= SWIPE_PX && ay > 2 * ax) return emit(out, k, MR_EV_PUSH, 0);   /* up or down: next target */
    if (ax >= MOVE_PX || ay >= MOVE_PX) return k;   /* a drag that was neither */
    const int dbl = g->have_tap && ms - g->tap_t <= DOUBLE_MS &&
                    abs(g->x0 - g->tap_x) < SWIPE_PX && abs(g->y0 - g->tap_y) < SWIPE_PX;
    g->have_tap = !dbl;   /* a third tap starts over */
    g->tap_t = ms;
    g->tap_x = g->x0;
    g->tap_y = g->y0;
    if (dbl) return emit(out, k, MR_EV_KEY_DOWN, MR_KEY_WIDE);   /* the first tap already picked the window */
    return emit(out, k, MR_EV_TAP, xy(g->x0, g->y0));
}

float mr_touch_charge(const mr_touch_t* g, uint32_t ms) {
    if (!g->down || g->fired || g->n < 3 || abs(g->x - g->x0) >= MOVE_PX || abs(g->y - g->y0) >= MOVE_PX) return 0.0f;
    const float c = (float)(ms - g->t0) / PET_MS;
    return c > 1.0f ? 1.0f : c;
}
