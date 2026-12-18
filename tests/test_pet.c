/* Pip: the rules over time, the catch-up, death, touches. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mr/pet.h"
#include "mr/render.h"

#define T0 1800000000u   /* a real-looking UTC time */

/* tap a key of the naming keyboard: a letter, or 26 DEL, 27 OK */
static void press(mr_pet_t* p, int key) {
    int x, y;
    const char* l;
    for (int i = 0; mr_pet_key(i, &x, &y, &l); ++i)
        if (i == key || (key >= 'A' && l[0] == key && !l[1])) { mr_pet_touch(p, MR_PET_TAP, x + 10, y - 8); return; }
    assert(0);
}

/* a finger on Pip: lands at (x, y), moves by (dx, dy) every 20 ms for n samples, lifts */
static uint32_t now_ms = 1000;
static void finger(mr_pet_t* p, int x, int y, int dx, int dy, int n, int size) {
    mr_pet_finger(p, 1, x, y, size, now_ms);
    for (int i = 0; i < n; ++i) {
        now_ms += 20;
        const int back = (i / 15) & 1;   /* to and fro */
        x += back ? -dx : dx; y += back ? -dy : dy;
        mr_pet_finger(p, 1, x, y, size, now_ms);
        mr_pet_tick(p, 0.02f, 0, 0, 0, 0);
    }
    now_ms += 20;
    mr_pet_finger(p, 0, x, y, 0, now_ms);
    now_ms += 300;
}

static void hatch(mr_pet_t* p) {
    mr_pet_init(p);
    mr_pet_clock(p, T0);
    mr_pet_toggle(p);
    assert(p->on && p->scene == MR_PET_HOME && p->s.stage == MR_PET_EGG);
    mr_pet_touch(p, MR_PET_TAP, 640, 200);          /* warm the egg */
    assert(p->scene == MR_PET_WARM);
    for (int i = 0; i < 80; ++i) mr_pet_tick(p, 0.1f, 0, 0, 0, 0);   /* 5 s warming, 2.2 s hatching */
    assert(p->scene == MR_PET_NAME && p->s.stage == MR_PET_BABY && p->s.alive && !p->s.name[0]);
    press(p, 'B'); press(p, 'E'); press(p, 'X'); press(p, 26); press(p, 'A'); press(p, 'R');   /* BEX, DEL, AR */
    press(p, 27);                                                                               /* OK */
    assert(p->scene == MR_PET_HOME && !strcmp(mr_pet_name(p), "BEAR") && strstr(p->note, "BEAR"));
    for (int i = 0; i < 30; ++i) mr_pet_tick(p, 0.1f, 0, 0, 0, 0);   /* the hello fades */
}

int main(void) {
    mr_pet_t p;

    /* no time yet: Pip waits and nothing changes */
    mr_pet_init(&p);
    mr_pet_toggle(&p);
    assert(p.scene == MR_PET_WAKING);
    mr_pet_tick(&p, 100, 0, 0, 0, 0);
    assert(p.scene == MR_PET_WAKING && p.s.unix_s == 0);

    /* the rules: unfed 16 h is empty, sick after about 2 days, dead 4 days later */
    hatch(&p);
    mr_pet_save_t s = p.s;
    s.full = 1; s.clean = 1; s.sick = 0;
    mr_pet_advance(&s, 16);
    assert(s.full == 0 && s.alive);
    mr_pet_advance(&s, 32);
    assert(s.sick >= 1 && s.alive);
    mr_pet_advance(&s, 95);
    assert(s.alive);
    mr_pet_advance(&s, 2);
    assert(!s.alive);

    /* growth: kid on day 2, teen day 7, adult day 14 */
    s = p.s;
    for (int h = 0; h < 50; ++h) { s.full = 1; s.clean = 1; mr_pet_advance(&s, 1); }
    assert(s.stage == MR_PET_KID);
    for (int h = 0; h < 300; ++h) { s.full = 1; s.clean = 1; mr_pet_advance(&s, 1); }
    assert(s.stage == MR_PET_ADULT && s.alive);

    /* worn out: sleeps by itself, wakes rested */
    s = p.s;
    s.energy = 0.11f; s.full = 1;
    mr_pet_advance(&s, 0.5f);
    assert(!s.light && s.slept);
    mr_pet_advance(&s, 6);
    assert(s.light && !s.slept);

    /* the catch-up: saved, the box off 30 hours, the time arrives */
    hatch(&p);
    const mr_pet_save_t saved = p.s;
    mr_pet_t q;
    mr_pet_init(&q);
    mr_pet_load(&q, &saved);
    mr_pet_toggle(&q);
    assert(q.scene == MR_PET_WAKING);
    mr_pet_clock(&q, saved.unix_s + 30 * 3600);
    assert(q.scene == MR_PET_AWAY && q.log_n > 0 && q.s.alive);
    assert(q.s.full == 0 && q.s.age_h > 29.9f);
    assert(strstr(q.away, "1 D 6 H"));
    int hungry = 0;
    for (int i = 0; i < q.log_n; ++i) hungry |= strcmp(q.log[i], "GOT HUNGRY") == 0;
    assert(hungry);
    mr_pet_touch(&q, MR_PET_TAP, 600, 200);
    assert(q.scene == MR_PET_HOME);

    /* away for 10 days: Pip is gone; a touch on the grave starts an egg */
    mr_pet_init(&q);
    mr_pet_load(&q, &saved);
    mr_pet_toggle(&q);
    mr_pet_clock(&q, saved.unix_s + 10 * 86400);
    assert(!q.s.alive);
    mr_pet_touch(&q, MR_PET_TAP, 600, 200);   /* past the log */
    assert(q.scene == MR_PET_GRAVE);
    mr_pet_touch(&q, MR_PET_TAP, 600, 200);
    assert(q.s.stage == MR_PET_EGG && q.scene == MR_PET_HOME);

    /* care in wide: FEED -> HONEY fills, CLEAN, MEDS cure */
    hatch(&p);
    p.wide = 1;
    p.s.full = 0.1f; p.s.clean = 0.05f; p.s.sick = 0.8f;
    assert(mr_pet_mood(&p) == MR_MOOD_SICK);
    mr_pet_touch(&p, MR_PET_TAP, 1200, 90);    /* FEED */
    assert(p.sub);
    mr_pet_touch(&p, MR_PET_TAP, 1200, 90);    /* HONEY */
    assert(!p.sub && fabsf(p.s.full - 0.6f) < 1e-4f && mr_pet_mood(&p) == MR_MOOD_EAT);
    mr_pet_touch(&p, MR_PET_TAP, 1200, 210);   /* CLEAN */
    assert(p.s.clean == 1 && mr_pet_mess(&p.s) == 0 && p.wash_mess == 3);
    mr_pet_touch(&p, MR_PET_TAP, 1200, 330);   /* MEDS */
    assert(p.s.sick == 0);
    p.s.energy = 0.9f;
    mr_pet_touch(&p, MR_PET_TAP, 1200, 270);   /* LIGHT, but it's not tired: it says so and stays up */
    assert(p.s.light && !strcmp(p.note, "NO SLEEPY!"));
    p.s.energy = 0.4f;
    mr_pet_touch(&p, MR_PET_TAP, 1200, 270);   /* tired: light off, asleep */
    assert(!p.s.light && mr_pet_mood(&p) == MR_MOOD_SLEEP);
    {   /* double-tap, swipes, a still hold: it sleeps on, and the meters come back */
        mr_pet_t q = p;
        q.link = 1;
        mr_pet_touch(&q, MR_PET_TAP, 600, 200);
        for (int i = 0; i < 10; ++i) mr_pet_tick(&q, 0.03f, 0, 0, 0, 0);
        mr_pet_touch(&q, MR_PET_DOUBLE, 600, 200);
        for (int i = 0; i < 60; ++i) mr_pet_tick(&q, 0.03f, 0, 0, 0, 0);
        assert(!q.s.light && !q.wide && !mr_pet_full(&q));
        assert(mr_pet_side(&q) == 1 && !q.s.light);   /* beside a meter: the swipe turns it */
        q.wide = 1;
        finger(&q, 560, 200, 20, 0, 10, 20);          /* a quick swipe, right across it */
        assert(mr_pet_side(&q) == 0 && !q.wide && !q.s.light);
        q.wide = 1;
        finger(&q, 600, 200, 0, 0, 100, 20);          /* held still */
        assert(!q.s.light);
        mr_pet_toggle(&q);
        assert(!q.on && !q.s.light);
    }
    mr_pet_touch(&p, MR_PET_TAP, 600, 200);    /* one tap wakes it, once it can't be a double */
    assert(!p.s.light);
    for (int i = 0; i < 15; ++i) mr_pet_tick(&p, 0.03f, 0, 0, 0, 0);
    assert(p.s.light);
    {   /* worn out and asleep: a tap wakes it, and it stays awake (it used to fall straight back asleep) */
        p.s.light = 0; p.s.slept = 1; p.s.energy = 0.02f;
        mr_pet_finger(&p, 1, 600, 200, 30, 0);
        mr_pet_finger(&p, 0, 600, 200, 30, 60);
        mr_pet_touch(&p, MR_PET_TAP, 600, 200);   /* the tap from that touch */
        for (int i = 0; i < 600; ++i) mr_pet_tick(&p, 1.0f, 0, 0, 0, 0);   /* ten minutes */
        assert(p.s.light && mr_pet_mood(&p) != MR_MOOD_SLEEP);
    }

    /* the game: a perfect hit scores, misses cost lives, three and it's over */
    mr_pet_touch(&p, MR_PET_TAP, 1200, 150);   /* PLAY */
    assert(p.scene == MR_PET_PLAY && p.game.lives == 3);
    p.game.pos = p.game.line_x;
    mr_pet_touch(&p, MR_PET_TAP, 600, 200);
    assert(p.game.score == 100 && p.game.combo == 1);
    {   /* BACK: home at once, the score kept, and the same tap does nothing at home */
        mr_pet_t q = p;
        const float pat = q.pat_t;
        mr_pet_finger(&q, 1, 70, 350, 20, 500);
        mr_pet_finger(&q, 0, 70, 350, 0, 560);
        mr_pet_touch(&q, MR_PET_TAP, 70, 350);
        assert(q.scene == MR_PET_HOME && q.s.best == 100 && q.pat_t == pat);
    }
    {   /* counted when the finger lands, once, wherever the dot is by the time it lifts; a level gives a life back */
        mr_pet_t q = p;
        q.game.lives = 2;
        for (int i = 0; i < 3; ++i) {
            q.game.pos = q.game.line_x;
            mr_pet_finger(&q, 1, 600, 200, 20, 1000 + i * 500);
            assert(q.game.hits == 2 + i);
            q.game.pos = q.game.line_x + 200;
            mr_pet_finger(&q, 0, 600, 200, 0, 1100 + i * 500);
            mr_pet_touch(&q, MR_PET_TAP, 600, 200);
            assert(q.game.hits == 2 + i && q.game.lives == (i < 2 ? 2 : 3));
        }
        assert(q.game.level == 2);
    }
    for (int i = 0; i < 3; ++i) { p.game.pos = p.game.line_x + 200; mr_pet_touch(&p, MR_PET_TAP, 600, 200); }
    assert(p.game.over && p.s.best == 100);

    /* studio: a clip scares it, music makes a teen grumble out loud */
    hatch(&p);
    mr_pet_tick(&p, 0.02f, 0, 1, 0, 0);
    assert(mr_pet_mood(&p) == MR_MOOD_SCARED);
    const char *a, *b;
    assert(mr_pet_speech(&p, MR_MOOD_SCARED, 0, &a, &b) == 2 && *a);
    for (int i = 0; i < 150; ++i) mr_pet_tick(&p, 0.02f, 1, 0, 0, 0);
    p.s.stage = MR_PET_TEEN;
    assert(mr_pet_mood(&p) == MR_MOOD_DANCE && mr_pet_speech(&p, MR_MOOD_DANCE, 0, &a, &b) == 1);

    /* half screen: swipe up is a berry, double-tap goes full screen */
    p.wide = 0;
    const float f0 = p.s.full;
    mr_pet_touch(&p, MR_PET_SWIPE_UP, 300, 200);
    assert(p.s.full > f0);
    mr_pet_touch(&p, MR_PET_DOUBLE, 300, 200);
    assert(p.wide);

    /* petting: a slow stroke over Pip makes it purr, and it likes you more; the stroke is no berry swipe */
    hatch(&p);
    float cx, base, pp;
    mr_pet_where(&p, &cx, &base, &pp);
    const int bx = (int)cx - 40, by = (int)(base - 8 * pp);
    float bond0 = p.s.bond, full0;
    p.s.light = 0; p.s.slept = 1;   /* stroked while asleep: it wakes, and purrs */
    finger(&p, bx, by, 3, 0, 60, 20);
    assert(p.s.light);
    assert(p.s.bond > bond0 && p.stroke_s > 0.5f);
    mr_pet_tick(&p, 0.1f, 0, 0, 0, 0);
    assert(mr_pet_mood(&p) == MR_MOOD_PURR);
    full0 = p.s.full;
    mr_pet_touch(&p, MR_PET_SWIPE_UP, bx, by);
    assert(p.s.full == full0);
    for (int i = 0; i < 30; ++i) mr_pet_tick(&p, 0.1f, 0, 0, 0, 0);
    assert(mr_pet_mood(&p) != MR_MOOD_PURR);

    {   /* it answers while the finger is still down: a touch within a frame, a purr within 60 ms, a slap before it lifts */
        mr_pet_t q = p;
        q.purr_t = -99;
        q.press = 0;
        mr_pet_finger(&q, 1, bx, by, 20, now_ms);
        mr_pet_tick(&q, 0.017f, 0, 0, 0, 0);
        assert(q.press > 0.3f);
        for (int i = 1; i <= 6; ++i) mr_pet_finger(&q, 1, bx + i * 5, by, 20, now_ms + (uint32_t)i * 10);
        assert(mr_pet_mood(&q) == MR_MOOD_PURR);
        q.f_down = 0; q.purr_t = -99;
        mr_pet_finger(&q, 1, (int)cx + 60, by, 20, now_ms + 500);
        for (int i = 1; i <= 8; ++i) mr_pet_finger(&q, 1, (int)cx + 60 - i * 35, by, 20, now_ms + 500 + (uint32_t)i * 10);
        assert(q.f_down && mr_pet_mood(&q) == MR_MOOD_HURT && q.hit_t == q.t);
        const float b1 = q.s.bond;   /* one slap is one hit, however long the hand stays */
        for (int i = 1; i <= 8; ++i) mr_pet_finger(&q, 1, (int)cx - 200 + i * 35, by, 20, now_ms + 600 + (uint32_t)i * 10);
        assert(q.s.bond == b1);
        /* a second finger landing makes the point jump: not a slap */
        q = p; q.hit_t = q.purr_t = -99; q.f_down = 0;
        for (int i = 0; i < 20; ++i) mr_pet_finger(&q, 1, bx + (i & 1) * 160, by, 20, now_ms + 1000 + (uint32_t)i * 10);
        assert(mr_pet_mood(&q) != MR_MOOD_HURT);
    }
    {   /* the ways people really pet: each makes it purr, even while the mix clips */
        static const struct { int dx, n, turn, times; } how[] = {
            {1, 60, 0, 1},      /* very slowly: 50 px a second */
            {30, 40, 4, 1},     /* a brisk rub back and forth: 1500 */
            {40, 40, 3, 1},     /* a fast one: 2000 */
            {12, 9, 0, 3}};     /* short strokes, lifted between */
        for (int k = 0; k < 4; ++k) {
            for (int i = 0; i < 40; ++i) mr_pet_tick(&p, 0.1f, 0, 0, 0, 0);
            assert(mr_pet_mood(&p) != MR_MOOD_PURR);
            bond0 = p.s.bond;
            for (int j = 0; j < how[k].times; ++j) {
                int x = bx;
                mr_pet_finger(&p, 1, x, by, 20, now_ms);
                for (int i = 0; i < how[k].n; ++i) {
                    x += how[k].turn && (i / how[k].turn) % 2 ? -how[k].dx : how[k].dx;
                    mr_pet_finger(&p, 1, x, by, 20, now_ms += 20);
                }
                mr_pet_finger(&p, 0, x, by, 0, now_ms += 20);
                now_ms += 200;
            }
            mr_pet_tick(&p, 0.02f, 1, 1, 0, 0);
            assert(mr_pet_mood(&p) == MR_MOOD_PURR && p.s.bond > bond0);
        }
        /* a quick flick up is still a berry */
        mr_pet_finger(&p, 1, bx, by, 20, now_ms);
        for (int i = 1; i < 6; ++i) mr_pet_finger(&p, 1, bx, by - i * 15, 20, now_ms += 20);
        mr_pet_finger(&p, 0, bx, by - 75, 0, now_ms += 20);
        p.s.full = 0.3f;
        mr_pet_touch(&p, MR_PET_SWIPE_UP, bx, by);
        assert(p.s.full > 0.3f);
        for (int i = 0; i < 40; ++i) mr_pet_tick(&p, 0.1f, 0, 0, 0, 0);
    }
    {   /* music cheers a miserable Pip up in minutes, to a point; silence doesn't */
        mr_pet_t q = p;
        q.s.full = q.s.clean = q.s.energy = 0.9f; q.s.happy = 0.1f;
        for (int i = 0; i < 600; ++i) mr_pet_tick(&q, 1, 0, 0, 0, 0);
        assert(q.s.happy < 0.1f && mr_pet_mood(&q) == MR_MOOD_SULK);
        for (int i = 0; i < 600; ++i) mr_pet_tick(&q, 1, 1, 0, 0, 0);
        assert(q.s.happy > 0.55f && q.s.happy < 0.61f && mr_pet_mood(&q) == MR_MOOD_DANCE);
    }

    /* a fast slap through Pip is a hit: it hurts, it likes you less */
    bond0 = p.s.bond;
    finger(&p, (int)(cx - 15 * pp), by, 60, 0, 3, 20);   /* starts beside Pip, swipes through it */
    assert(mr_pet_mood(&p) == MR_MOOD_HURT && p.s.bond < bond0 - 0.15f);
    assert(mr_pet_speech(&p, MR_MOOD_HURT, 0, &a, &b) == 1 && !strcmp(a, p.note));

    /* a press much bigger than the usual gentle taps is a hit too */
    for (int i = 0; i < 40; ++i) mr_pet_tick(&p, 0.1f, 0, 0, 0, 0);
    for (int i = 0; i < 5; ++i) { finger(&p, bx, by, 0, 0, 3, 20); mr_pet_touch(&p, MR_PET_TAP, bx, by); }
    assert(mr_pet_mood(&p) != MR_MOOD_HURT);
    bond0 = p.s.bond;
    finger(&p, bx, by, 0, 0, 3, 60);
    assert(mr_pet_mood(&p) == MR_MOOD_HURT && p.s.bond < bond0);
    /* touches off Pip's body are neither */
    for (int i = 0; i < 40; ++i) mr_pet_tick(&p, 0.1f, 0, 0, 0, 0);
    finger(&p, bx + 600, 20, 60, 0, 3, 60);
    assert(mr_pet_mood(&p) != MR_MOOD_HURT);

    /* hit it enough and it won't take a berry from you, play, or enjoy a pat; gentle petting wins it back slowly */
    p.s.bond = -0.6f;
    full0 = p.s.full;
    mr_pet_touch(&p, MR_PET_SWIPE_UP, bx, by);
    assert(p.s.full == full0 && !strcmp(p.note, "NO!"));   /* a baby says no */
    p.wide = 1;
    mr_pet_touch(&p, MR_PET_TAP, 1200, 150);   /* PLAY */
    assert(p.scene == MR_PET_HOME);
    const float pat0 = p.pat_t;
    mr_pet_touch(&p, MR_PET_TAP, 600, 200);
    assert(p.pat_t == pat0);
    mr_pet_where(&p, &cx, &base, &pp);
    bond0 = p.s.bond;
    for (int i = 0; i < 40; ++i) mr_pet_tick(&p, 0.1f, 0, 0, 0, 0);
    finger(&p, (int)cx - 40, (int)(base - 8 * pp), 3, 0, 60, 20);
    assert(p.s.bond > bond0 && mr_pet_mood(&p) != MR_MOOD_PURR);
    assert(mr_pet_speech(&p, MR_MOOD_OK, 0, &a, &b) == 3 && mr_pet_speech(&p, MR_MOOD_DANCE, 0, &a, &b) == 3);   /* wary, music or not */

    /* an older save (no name, no bond) loads, and the pet gets named first */
    mr_pet_save_t old = p.s;
    old.bond = 0;
    memset(old.name, 0, sizeof old.name);
    mr_pet_t q2;
    mr_pet_init(&q2);
    mr_pet_load(&q2, &old);
    mr_pet_clock(&q2, old.unix_s + 60);
    mr_pet_toggle(&q2);
    assert(q2.scene == MR_PET_NAME && !strcmp(mr_pet_name(&q2), "PIP"));
    press(&q2, 27);   /* OK with nothing typed: PIP */
    assert(q2.scene == MR_PET_HOME && !strcmp(q2.s.name, "PIP"));
    old.name[0] = 'x';   /* not a name */
    mr_pet_load(&q2, &old);
    assert(!q2.s.name[0]);

    {   /* each need has its own thing on screen, and it looks different at every dot of the meter */
        static const int box[2][4][4] = {{{195, 60, 445, 235}, {50, 110, 200, 235}, {500, 70, 600, 160}, {440, 160, 600, 235}},
                                         {{440, 60, 800, 300}, {296, 160, 462, 300}, {830, 90, 970, 210}, {795, 210, 1000, 300}}};
        static uint8_t now[MR_W * MR_H * 3], was[MR_W * MR_H * 3];
        for (int wide = 0; wide < 2; ++wide)
            for (int need = 0; need < 4; ++need)
                for (int n = 0; n <= 4; ++n) {
                    static mr_ui_t ui;
                    mr_ui_init(&ui);
                    mr_pet_t* p2 = &ui.pet;
                    p2->s.stage = MR_PET_ADULT; p2->s.alive = 1; p2->s.age_h = 400; p2->s.name[0] = 'A';
                    p2->s.full = p2->s.happy = p2->s.energy = p2->s.clean = 0.7f;
                    *(need == 0 ? &p2->s.full : need == 1 ? &p2->s.happy : need == 2 ? &p2->s.energy : &p2->s.clean) = (float)n / 4;
                    p2->on = p2->link = 1; p2->wide = (uint8_t)wide; p2->scene = MR_PET_HOME; p2->t = 10;
                    mr_render(&ui, now);
                    int diff = 0;
                    const int* b = box[wide][need];
                    for (int y = b[1]; y < b[3]; ++y) diff += memcmp(now + (y * MR_W + b[0]) * 3, was + (y * MR_W + b[0]) * 3, (size_t)(b[2] - b[0]) * 3) != 0;
                    assert(n == 0 || diff > 2);
                    if (need == 0) {   /* Pip itself is wider at every dot of FULL */
                        static int wide_was;
                        int lo = MR_W, hi = 0;
                        const int y = wide ? 190 : 157, c0 = wide ? 440 : 195, c1 = wide ? 800 : 445;   /* a row through the cheeks */
                        for (int yy = y; yy < y + 14; ++yy)
                            for (int x = c0; x < c1; ++x)
                                if (now[(yy * MR_W + x) * 3] > 60) lo = x < lo ? x : lo, hi = x > hi ? x : hi;
                        assert(n == 0 || hi - lo > wide_was);
                        wide_was = hi - lo;
                    }
                    memcpy(was, now, sizeof was);
                }
    }
    puts("pet: ok");
    return 0;
}
