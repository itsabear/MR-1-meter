/* Pip, the bear on the box: needs, growth, time, touches, what it says. See mr/pet.h. Plain C99. */
#include "mr/pet.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void game_step(mr_pet_t* p, float dt);
static void wake(mr_pet_t* p);
static void game_tap(mr_pet_t* p, int x, int y);
static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static float off_body(const mr_pet_t* p, int x, int y);
static float clampb(float v) { return v < -1 ? -1 : v > 1 ? 1 : v; }
static void note(mr_pet_t* p, const char* line, int col) {
    snprintf(p->note, sizeof p->note, "%s", line);
    p->note_col = (uint8_t)col;
    p->note_t = p->t;
}
static int wary(const mr_pet_save_t* s) { return s->bond < -0.3f; }
static int sulky(const mr_pet_save_t* s) { return s->bond < -0.5f; }   /* won't take a berry from you, won't play */
static int fond(const mr_pet_save_t* s) { return s->bond > 0.6f; }

static int stage_of(float age_h) {
    return age_h < 48 ? MR_PET_BABY : age_h < 168 ? MR_PET_KID : age_h < 336 ? MR_PET_TEEN : MR_PET_ADULT;
}

static void egg(mr_pet_save_t* s) {
    const int32_t best = s->best;
    memset(s, 0, sizeof *s);
    s->magic = MR_PET_MAGIC;
    s->stage = MR_PET_EGG;
    s->light = 1;
    s->best = best;   /* the high score outlives a pet */
}

void mr_pet_init(mr_pet_t* p) {
    memset(p, 0, sizeof *p);
    egg(&p->s);
    p->eat_t = p->clean_t = p->care_t = p->pat_t = p->light_t = p->clip_t = -99;
    p->purr_t = p->hit_t = p->note_t = p->wake_t = -99;
}

void mr_pet_load(mr_pet_t* p, const mr_pet_save_t* s) {
    if (s->magic != MR_PET_MAGIC || s->stage > MR_PET_ADULT || !(s->age_h >= 0 && s->age_h < 1e6f)) return;
    p->s = *s;
    p->s.full = clamp01(s->full); p->s.happy = clamp01(s->happy); p->s.energy = clamp01(s->energy);
    p->s.clean = clamp01(s->clean); p->s.sick = clamp01(s->sick);
    p->s.bond = s->bond >= -1 && s->bond <= 1 ? s->bond : 0;   /* also NaN */
    int ok = 1, n = 0;
    while (n < (int)sizeof s->name && s->name[n]) ok &= s->name[n] >= 'A' && s->name[n] <= 'Z', ++n;
    if (!ok || n > MR_PET_NAME_MAX) memset(p->s.name, 0, sizeof p->s.name);
}

int mr_pet_full(const mr_pet_t* p) {
    return p->wide || !p->link || p->scene != MR_PET_HOME || p->s.stage == MR_PET_EGG || !p->s.alive;
}

const char* mr_pet_name(const mr_pet_t* p) { return p->s.name[0] ? p->s.name : "PIP"; }

void mr_pet_where(const mr_pet_t* p, float* cx, float* base, float* pitch) {
    static const float half_p[] = {6, 6, 8, 9, 9}, wide_p[] = {8, 8, 10, 13, 13};
    const int st = p->s.stage > MR_PET_ADULT ? MR_PET_ADULT : p->s.stage;
    if (mr_pet_full(p)) { *cx = 620; *base = 290; *pitch = wide_p[st]; }
    else { *cx = 320; *base = 226; *pitch = half_p[st]; }
}

/* the naming keyboard: three rows of letters a key every 100 px, DEL and OK at the end of the last */
int mr_pet_key(int i, int* x, int* y, const char** label) {
    static const char* const rows[3] = {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};
    static const char letters[] = "QWERTYUIOPASDFGHJKLZXCVBNM";
    static char one[26][2];
    if (i < 0 || i > 27) return 0;
    if (i >= 26) { *x = i == 26 ? 1010 : 1140; *y = 310; *label = i == 26 ? "DEL" : "OK"; return 1; }
    int r = 0, k = i;
    while (k >= (int)strlen(rows[r])) k -= (int)strlen(rows[r++]);
    *x = (r == 0 ? 190 : r == 1 ? 240 : 290) + k * 100;
    *y = 178 + r * 66;
    one[i][0] = letters[i];
    *label = one[i];
    return 1;
}

int mr_pet_mess(const mr_pet_save_t* s) { return s->clean < 0.1f ? 3 : s->clean < 0.25f ? 2 : s->clean < 0.5f ? 1 : 0; }

int mr_pet_step(float v) { return (int)(clamp01(v) * 4.0f + 0.5f); }

/* the rules, per hour. Deterministic, so the catch-up and the tests agree with the live pet. */
void mr_pet_advance(mr_pet_save_t* s, float h) {
    if (s->stage == MR_PET_EGG || !s->alive || h <= 0) return;
    for (; h > 1 && s->alive; h -= 1) mr_pet_advance(s, 1);   /* an hour at a time: a long jump is not all spent sick */
    if (!s->alive) return;
    const int asleep = !s->light, ill = s->full <= 0 || s->clean < 0.1f, was_sick = s->sick >= 1;   /* as the hour began */
    s->full = clamp01(s->full - h / 16.0f);
    s->energy = clamp01(s->energy + (asleep ? h / 6.0f : -h / 20.0f));
    s->happy = clamp01(s->happy - h / 30.0f - (s->full < 0.2f ? h / 30.0f : 0));
    s->clean = clamp01(s->clean - h / 24.0f);
    if (ill) s->sick = clamp01(s->sick + h / 32.0f);
    if (s->happy < 0.2f) s->bond = clampb(s->bond - h / 100.0f);   /* neglect: it goes off you, slowly */
    if (was_sick) s->sick_h += h;
    if (s->sick_h >= 96) s->alive = 0;
    if (!s->light && s->energy >= 0.98f) { s->light = 1; s->slept = 0; }   /* rested: wakes up */
    if (s->light && s->energy < 0.1f) { s->light = 0; s->slept = 1; }                 /* worn out: falls asleep */
    s->age_h += h;
    s->stage = (uint8_t)stage_of(s->age_h);
}

static const char* const k_stage_names[] = {"EGG", "BABY", "KID", "TEEN", "ADULT"};

static void log_add(mr_pet_t* p, const char* line, int bad) {
    if (p->log_n >= MR_PET_LOG) return;
    snprintf(p->log[p->log_n], sizeof p->log[0], "%s", line);
    p->log_bad[p->log_n++] = (uint8_t)bad;
}

/* away for `secs`: an hour at a time, noting what happened */
static void catch_up(mr_pet_t* p, uint32_t secs) {
    mr_pet_save_t* s = &p->s;
    float hours = (float)secs / 3600.0f;
    if (hours > 24 * 60) hours = 24 * 60;   /* two months is as long as it matters */
    const int was_stage = s->stage, was_alive = s->alive;
    int hungry = 0, messy = 0, sick = 0;
    float slept = 0;
    p->log_n = 0;
    for (float done = 0; done < hours && s->alive;) {
        const float h = hours - done < 1 ? hours - done : 1;
        if (!s->light) slept += h;
        mr_pet_advance(s, h);
        done += h;
        hungry |= s->full < 0.3f;
        messy |= mr_pet_mess(s) > 0;
        sick |= s->sick > 0.4f;
    }
    const int days = (int)(hours / 24), hrs = (int)hours % 24;
    if (days) snprintf(p->away, sizeof p->away, "AWAY %d D %d H", days, hrs);
    else snprintf(p->away, sizeof p->away, "AWAY %d H", hrs);
    char b[24];
    if (slept >= 1) { snprintf(b, sizeof b, "SLEPT %d HOURS", (int)slept); log_add(p, b, 0); }
    if (s->stage != was_stage) { snprintf(b, sizeof b, "GREW INTO A %s", k_stage_names[s->stage]); log_add(p, b, 0); }
    if (hungry) log_add(p, "GOT HUNGRY", 1);
    if (messy) log_add(p, "MADE A MESS", 1);
    if (sick) log_add(p, "GOT SICK", 1);
    if (was_alive && !s->alive) log_add(p, "DIDN'T MAKE IT", 1);
    else log_add(p, "MISSED YOU", 0);
}

static int home_scene(const mr_pet_t* p) {
    const mr_pet_save_t* s = &p->s;
    return s->stage == MR_PET_EGG ? MR_PET_HOME : !s->alive ? MR_PET_GRAVE : !s->name[0] ? MR_PET_NAME : MR_PET_HOME;
}

void mr_pet_clock(mr_pet_t* p, uint32_t unix_s) {
    if (unix_s < 1700000000u) return;   /* not a real time */
    if (!p->now_s) {   /* first time since power-on */
        p->now_s = unix_s;
        p->now_frac = 0;
        if (p->s.unix_s && unix_s > p->s.unix_s + 3600 && p->s.stage != MR_PET_EGG && p->s.alive) {
            catch_up(p, unix_s - p->s.unix_s);
            p->scene = MR_PET_AWAY;
        } else if (p->s.unix_s && unix_s > p->s.unix_s) {
            mr_pet_advance(&p->s, (float)(unix_s - p->s.unix_s) / 3600.0f);
        }
        p->s.unix_s = unix_s;
        p->dirty = 1;
        if (p->scene == MR_PET_WAKING) p->scene = home_scene(p);
        return;
    }
    /* already running: the box's own count is good; a big jump (the computer's clock moved) is lived through quietly */
    if (unix_s > p->now_s + 120) {
        mr_pet_advance(&p->s, (float)(unix_s - p->now_s) / 3600.0f);
        p->now_s = p->s.unix_s = unix_s;
        p->dirty = 1;
    }
}

int mr_pet_mood(const mr_pet_t* p) {
    const mr_pet_save_t* s = &p->s;
    if (!s->alive) return MR_MOOD_DEAD;
    if (!s->light) return MR_MOOD_SLEEP;
    if (p->t - p->hit_t < 2.5f) return MR_MOOD_HURT;
    if (p->t - p->purr_t < 1.2f) return MR_MOOD_PURR;   /* before the clipping: a hot mix must not hide it (CLIP still blinks) */
    if (p->t - p->clip_t < 2.0f) return MR_MOOD_SCARED;
    if (p->t - p->eat_t < (p->eat_kind ? 1.6f : 2.2f)) return MR_MOOD_EAT;
    if (s->sick > 0.4f) return MR_MOOD_SICK;
    if (s->full < 0.3f) return MR_MOOD_HUNGRY;
    if (mr_pet_mess(s)) return MR_MOOD_MESS;
    if (p->music) return MR_MOOD_DANCE;
    if (s->happy < 0.3f) return MR_MOOD_SULK;
    return MR_MOOD_OK;
}

void mr_pet_tick(mr_pet_t* p, float dt, int music, int clip, int in_tune, int dimmed) {
    p->t += dt;
    p->music = (uint8_t)music;
    p->in_tune = (uint8_t)in_tune;
    p->dimmed = (uint8_t)dimmed;
    if (clip && p->s.alive && p->s.light) p->clip_t = p->t;
    if (!p->now_s) {   /* no time yet: Pip waits, nothing changes */
        if (p->on && p->scene != MR_PET_WAKING) p->scene = MR_PET_WAKING;
        return;
    }
    game_step(p, dt);
    if (p->wake_t >= 0 && p->t - p->wake_t > 0.4f) { p->wake_t = -99; if (p->s.alive && !p->s.light) wake(p); }
    {   /* leans into a hand on it (away from one it doesn't trust), squashes a little, springs back */
        float cx, base, pp;
        mr_pet_where(p, &cx, &base, &pp);
        const int held = p->f_down && p->f_body && !p->f_hurt && off_body(p, (int)p->f_x, (int)p->f_y) <= 1.6f;
        float to = held ? (p->f_x - cx) / (10 * pp) : 0, k = dt * 25;
        if (wary(&p->s)) to = to > 0 ? -1.0f : to < 0 ? 1.0f : 0;
        k = k > 1 ? 1 : k;
        p->lean += (to - p->lean) * k;
        p->press += ((float)held - p->press) * k;
    }
    p->now_frac += dt;
    const uint32_t whole = (uint32_t)p->now_frac;
    p->now_frac -= (float)whole;
    p->now_s += whole;
    if (p->scene == MR_PET_WARM && p->t - p->scene_t > 5.0f) { p->scene = MR_PET_HATCH; p->scene_t = p->t; }
    if (p->scene == MR_PET_HATCH && p->t - p->scene_t > 2.2f) {
        mr_pet_save_t* s = &p->s;
        s->stage = MR_PET_BABY; s->alive = 1; s->light = 1; s->slept = 0;
        s->full = 0.7f; s->happy = 0.8f; s->energy = 0.8f; s->clean = 1; s->sick = 0; s->sick_h = 0; s->age_h = 0;
        s->unix_s = p->now_s;
        s->bond = 0.3f;
        memset(s->name, 0, sizeof s->name);
        p->scene = MR_PET_NAME;   /* first: a name */
        p->dirty = 1;
    }
    if (p->s.stage == MR_PET_EGG || !p->s.alive) { p->s.unix_s = p->now_s; return; }
    const int was_alive = p->s.alive;
    mr_pet_advance(&p->s, dt / 3600.0f);
    if (music && p->s.light && p->s.happy < 0.6f) p->s.happy = clamp01(p->s.happy + dt / 600.0f);   /* music cheers it up, to a point: a dot in 2.5 minutes */
    p->s.unix_s = p->now_s;
    if (was_alive && !p->s.alive) { p->scene = MR_PET_GRAVE; p->dirty = 1; }
}

void mr_pet_toggle(mr_pet_t* p) {
    p->on = !p->on;
    p->wake_t = -99;
    p->sub = 0;
    if (!p->on) return;
    p->wide = 0;
    if (!p->now_s) p->scene = MR_PET_WAKING;
    else if (p->scene != MR_PET_AWAY) p->scene = (uint8_t)home_scene(p);
    if (p->scene == MR_PET_HOME && p->s.alive && p->s.stage != MR_PET_EGG && fond(&p->s))
        note(p, p->s.stage == MR_PET_BABY ? "YAY! YOU!" : "YOU'RE BACK!", 1);
}

/* ---------------------------------------------------------------- petting and hitting */
static const char* const k_hurt[][4] = {   /* by stage (baby .. adult), a few each */
    {"WAAAH!", "OWIE!", "WAAH! WAAH!", "SNIFF..."}, {"OW! THAT HURT!", "I'M TELLING!", "WHY'D YOU DO THAT?", "OW OW OW!"},
    {"NOT COOL.", "SERIOUSLY?", "WOW. OK.", "TOUCH ME AGAIN. I DARE YOU."},
    {"HITTING IS NOT A MIX MOVE.", "THAT SAYS MORE ABOUT YOU.", "BREATHE. THEN TRY AGAIN.", "OUCH. NOTED."}};

static void hit(mr_pet_t* p) {
    mr_pet_save_t* s = &p->s;
    const int again = p->t - p->hit_t < 10.0f, st = s->stage < MR_PET_BABY ? 0 : s->stage - 1;
    s->bond = clampb(s->bond - (again ? 0.3f : 0.2f));
    s->happy = clamp01(s->happy - 0.15f);
    p->purr_t = -99;
    p->hit_t = p->t;
    float cx, base, pp;
    mr_pet_where(p, &cx, &base, &pp);
    p->hit_dir = p->f_x > cx ? -1.0f : 1.0f;   /* thrown away from the hand */
    note(p, fond(s) ? "WHY?" : k_hurt[st][(int)(p->t * 7.0f) & 3], 1);
    p->dirty = 1;
}

/* woken by a touch: groggy, but awake for about an hour even when worn out (else the next tick puts it straight back) */
static void wake(mr_pet_t* p) {
    mr_pet_save_t* s = &p->s;
    s->light = 1;
    s->slept = 0;
    if (s->energy < 0.15f) s->energy = 0.15f;
    p->light_t = p->t;
    p->dirty = 1;
}

static void petting(mr_pet_t* p, float dt) {
    mr_pet_save_t* s = &p->s;
    dt = dt > 0.1f ? 0.1f : dt;
    p->stroke_s += dt;
    if (wary(s)) {   /* puts up with it, doesn't enjoy it: trust comes back slowly */
        s->bond = clampb(s->bond + dt * 0.03f);
        if (p->t - p->note_t > 3.0f) note(p, s->stage == MR_PET_BABY ? "HMPH." : "...FINE. GENTLY.", 3);
        return;
    }
    if (p->t - p->hit_t > 0.6f) p->hit_t = -99;   /* comforted */
    p->purr_t = p->t;
    s->happy = clamp01(s->happy + dt * 0.02f);
    s->bond = clampb(s->bond + dt * 0.01f);
}

enum { STROKE_PX = 30, ROUGH_PX_S = 2200, JUMP_PX = 150 };   /* about 7 px a mm */

/* 0 at Pip's middle, 1 at the edge of its body, more outside */
static float off_body(const mr_pet_t* p, int x, int y) {
    float cx, base, pp;
    mr_pet_where(p, &cx, &base, &pp);
    const float ex = ((float)x - cx) / (10.5f * pp), ey = ((float)y - (base - 8 * pp)) / (9 * pp);
    return ex * ex + ey * ey;
}

void mr_pet_finger(mr_pet_t* p, int down, int x, int y, int size, uint32_t ms) {
    const mr_pet_save_t* s = &p->s;
    if (down && !p->f_down) {   /* lands: on Pip, or near enough to slap it? */
        const float e = off_body(p, x, y);
        p->f_down = 1;
        p->f_stroke = p->f_hurt = 0;
        p->f_speed = 0;
        p->swallow = 0;
        if (p->on && p->scene == MR_PET_PLAY) { game_tap(p, x, y); p->swallow = 1; }   /* the game counts the touch as it lands; the tap comes when it lifts, too late */
        p->f_body = p->on && p->scene == MR_PET_HOME && s->stage != MR_PET_EGG && s->alive && e <= 4;   /* twice its size */
        p->f_land = p->f_in = e <= 1;
        p->f_t0 = p->f_ms = ms;
        p->f_x = (float)x; p->f_y = p->f_y0 = (float)y;
        p->f_path = 0;
        p->f_peak = (float)size;
        return;
    }
    if (!p->f_down) return;
    const float held = (float)(ms - p->f_t0) / 1000.0f;
    if (down) {   /* every sample answers at once: nothing waits for the finger to lift */
        const float mx = (float)x - p->f_x, my = (float)y - p->f_y, dt = (float)(ms - p->f_ms) / 1000.0f;
        float step = sqrtf(mx * mx + my * my);
        if (step > JUMP_PX) step = 0;   /* another finger took over, not a move */
        if (dt > 0) p->f_speed += (step / dt - p->f_speed) * dt / (dt + 0.025f);
        p->f_path += step;
        p->f_x = (float)x; p->f_y = (float)y; p->f_ms = ms;
        if ((float)size > p->f_peak) p->f_peak = (float)size;
        if (!p->f_body || p->f_hurt) return;
        const int on = off_body(p, x, y) <= 1.6f;
        p->f_in |= on;
        if (!s->light) {   /* asleep: swipes and holds let it sleep, a proper rub wakes it */
            if (!on || held < 0.7f || p->f_path < 60 || p->f_speed < 80) return;
            wake(p);
        }
        /* the GT911 gives the contact's size, not force: a press much bigger than your usual gentle ones is a hit */
        const float k = p->f_stroke ? 2.5f : 1.8f;
        const int hard = p->f_land && p->soft_n >= 4 && p->f_peak > p->soft * k && p->f_peak > p->soft + 10;
        if (hard || (p->f_in && p->f_path >= 100 && p->f_speed > ROUGH_PX_S)) { hit(p); p->f_hurt = p->swallow = 1; return; }
        if (!p->f_in) return;
        if (p->f_path >= STROKE_PX && held >= 0.3f) p->f_stroke = 1;   /* sure now: not a tap or a berry */
        if (on && (p->f_stroke || (p->f_path >= 12 && (p->f_speed < 1200 || held >= 0.12f)))) petting(p, dt);
        return;
    }
    p->f_down = 0;   /* lifts */
    if (!p->f_body || p->f_hurt || !s->light) return;
    if (p->f_land && p->f_peak > 0) {   /* learn what a gentle touch is */
        const float n = p->soft_n < 8 ? ++p->soft_n : 8;
        p->soft += (p->f_peak - p->soft) / n;
    }
    /* a short stroke, lifted between one and the next; upwards is a berry */
    if (p->f_in && p->f_path >= STROKE_PX && p->f_y0 - p->f_y < 40) { p->f_stroke = 1; petting(p, held); }
    if (p->f_stroke) { p->swallow = 1; p->dirty = 1; }   /* a stroke is not a swipe for a berry */
}

static const char* const k_not_tired[] = {"NO SLEEPY!", "I'M NOT TIRED!", "IT'S, LIKE, EARLY.", "REST COMES WHEN IT COMES."};   /* baby .. adult */

static void pat(mr_pet_t* p) {
    mr_pet_save_t* s = &p->s;
    if (wary(s)) { p->hit_t = p->t - 1.5f; note(p, s->stage == MR_PET_BABY ? "NO!" : "DON'T.", 3); return; }   /* a flinch, no harm */
    p->pat_t = p->t;
    s->happy = clamp01(s->happy + 0.03f);
    s->bond = clampb(s->bond + 0.01f);
}

static void name_key(mr_pet_t* p, int x, int y) {
    mr_pet_save_t* s = &p->s;
    int kx, ky;
    const char* l;
    for (int i = 0; mr_pet_key(i, &kx, &ky, &l); ++i) {
        if (abs(x - kx) > (i >= 26 ? 58 : 50) || abs(y - ky) > 33) continue;
        const size_t n = strlen(s->name);
        if (i < 26) { if (n < MR_PET_NAME_MAX) s->name[n] = l[0]; }
        else if (i == 26) { if (n) s->name[n - 1] = 0; }
        else {
            if (!n) strcpy(s->name, "PIP");
            char b[28];
            snprintf(b, sizeof b, "HELLO! I'M %s.", s->name);
            p->scene = MR_PET_HOME;
            p->dirty = 1;
            note(p, b, 1);
        }
        return;
    }
}

/* ---------------------------------------------------------------- the game: tap when the dot crosses the line */
static void game_start(mr_pet_t* p) {
    memset(&p->game, 0, sizeof p->game);
    p->game.pos = 420; p->game.dir = 1; p->game.speed = 260; p->game.win = 70; p->game.line_x = 830;
    p->game.level = 1; p->game.lives = 3; p->game.msg_t = -99;
    p->scene = MR_PET_PLAY;
    p->wide = 1;
}

static void game_end(mr_pet_t* p) {
    mr_pet_game_t* g = &p->game;
    g->over = 1;
    g->over_t = p->t;
    if (g->score > p->s.best) { p->s.best = g->score; g->record = 1; }
    p->s.happy = clamp01(p->s.happy + (g->score > 3000 ? 0.5f : (float)g->score / 6000.0f + 0.1f));
    p->s.energy = clamp01(p->s.energy - 0.12f);
    p->dirty = 1;
}

static void game_tap(mr_pet_t* p, int x, int y) {
    mr_pet_game_t* g = &p->game;
    if (!g->over && x < 200 && y >= 310) {   /* BACK: what you scored still counts */
        if (g->score) game_end(p);
        p->scene = MR_PET_HOME;
        return;
    }
    if (g->over) { if (p->t - g->over_t > 0.8f) p->scene = MR_PET_HOME; return; }
    const float d = fabsf(g->pos - g->line_x);
    g->msg_t = p->t;
    if (d <= g->win) {
        const int pts = d < g->win * 0.3f ? 100 : d < g->win * 0.65f ? 50 : 20, mul = ++g->combo < 5 ? g->combo : 5;
        g->score += pts * mul;
        g->hits++;
        g->good = 1;
        if (mul > 1) snprintf(g->msg, sizeof g->msg, "%s +%d  X%d", pts == 100 ? "PERFECT" : pts == 50 ? "GOOD" : "OK", pts * mul, mul);
        else snprintf(g->msg, sizeof g->msg, "%s +%d", pts == 100 ? "PERFECT" : pts == 50 ? "GOOD" : "OK", pts);
        if (g->hits % 4 == 0) {   /* every 4 hits: a little faster, a little narrower, and a life back */
            g->level++;
            g->speed = fminf(g->speed * 1.1f, 700);
            g->win = fmaxf(g->win * 0.92f, 30);
            if (g->lives < 3) g->lives++;
            snprintf(g->msg, sizeof g->msg, "LEVEL %d!", g->level);
        }
        if (g->level >= 5) g->line_x = 520 + (float)((g->score * 7919u + (unsigned)g->hits * 104729u) % 620u);   /* the line moves */
    } else {
        g->combo = 0;
        g->good = 0;
        snprintf(g->msg, sizeof g->msg, "MISS");
        if (--g->lives <= 0) {
            game_end(p);
        }
    }
}

/* the dot moves with the clock, once a tick */
static void game_step(mr_pet_t* p, float dt) {
    if (p->scene != MR_PET_PLAY || p->game.over) return;
    mr_pet_game_t* g = &p->game;
    g->pos += g->dir * g->speed * dt;
    if (g->pos > 1240) { g->pos = 1240; g->dir = -1; }
    if (g->pos < 420) { g->pos = 420; g->dir = 1; }
}

/* ---------------------------------------------------------------- care */
static void feed(mr_pet_t* p, int berry) {
    p->sub = 0;
    p->eat_kind = (uint8_t)berry;
    p->eat_t = p->t;
    p->ate = -p->s.full;
    p->s.full = clamp01(p->s.full + (berry ? 0.15f : 0.5f));
    p->ate += p->s.full;
    if (berry) p->s.happy = clamp01(p->s.happy + 0.1f);
    p->dirty = 1;
}

static void berry(mr_pet_t* p) {
    if (sulky(&p->s)) { p->sub = 0; note(p, p->s.stage == MR_PET_BABY ? "NO!" : "NOT FROM YOU.", 3); return; }
    feed(p, 1);
    p->s.bond = clampb(p->s.bond + 0.02f);
}

int mr_pet_side(mr_pet_t* p) {
    if (p->swallow) { p->swallow = 0; return 0; }   /* it was petting */
    if (!p->on || p->scene != MR_PET_HOME) return 0;
    if (!p->wide) return !mr_pet_full(p);
    p->wide = p->sub = 0;
    return 0;
}

void mr_pet_touch(mr_pet_t* p, int what, int x, int y) {
    mr_pet_save_t* s = &p->s;
    if (!p->on) return;
    switch (p->scene) {
    case MR_PET_WAKING: case MR_PET_HATCH: return;
    case MR_PET_WARM: return;
    case MR_PET_AWAY: p->scene = (uint8_t)home_scene(p); return;
    case MR_PET_NAME: if (what == MR_PET_TAP || what == MR_PET_DOUBLE) name_key(p, x, y); return;
    case MR_PET_GRAVE: egg(s); s->unix_s = p->now_s; p->scene = MR_PET_HOME; p->dirty = 1; return;
    case MR_PET_PLAY: if (p->swallow) p->swallow = 0; else if (what == MR_PET_TAP || what == MR_PET_DOUBLE) game_tap(p, x, y); return;
    }
    if (s->stage == MR_PET_EGG) {   /* touch the egg: it warms, then hatches */
        if (what == MR_PET_TAP) { p->scene = MR_PET_WARM; p->scene_t = p->t; }
        return;
    }
    if (p->swallow) { p->swallow = 0; return; }   /* the touch was a stroke or a hit, not a tap or a swipe */
    if (what == MR_PET_DOUBLE) { p->wake_t = -99; p->wide = !p->wide; p->sub = 0; return; }
    if (!s->light) {   /* asleep: it stirs, and wakes unless a second tap makes it a double (mr_pet_tick) */
        if (what == MR_PET_TAP) p->wake_t = p->t;
        return;
    }
    if (!p->wide) {   /* half: tap = a pat, swipe up = a berry */
        if (what == MR_PET_SWIPE_UP) berry(p);
        else if (what == MR_PET_TAP && x < 640) pat(p);
        return;
    }
    if (what == MR_PET_SWIPE_UP) { berry(p); return; }
    if (what != MR_PET_TAP) return;
    if (x > 1000 && y >= 74) {   /* the menu, right aligned, a row every 60 px from 84 */
        const int i = (y - 74) / 60;
        if (p->sub) {
            if (i == 0) { feed(p, 0); s->bond = clampb(s->bond + 0.03f); } else if (i == 1) berry(p); else if (i == 2) p->sub = 0;
            return;
        }
        switch (i) {
        case 0: p->sub = 1; break;
        case 1: if (sulky(s)) note(p, s->stage == MR_PET_BABY ? "NO!" : "NOT WITH YOU.", 3); else game_start(p); break;
        case 2: p->clean_t = p->t; p->wash_mess = (uint8_t)(mr_pet_step(s->clean) < 3 ? 3 - mr_pet_step(s->clean) : 0); s->clean = 1; s->bond = clampb(s->bond + 0.02f); p->dirty = 1; break;   /* the wave draws the messes away */
        case 3:   /* light off: it sleeps if it is tired, else it wants the light back on */
            if (s->energy >= 0.6f) { note(p, k_not_tired[s->stage - 1], 3); break; }
            s->light = 0; s->slept = 0; p->light_t = p->t; p->dirty = 1; break;
        case 4: p->care_t = p->t; if (s->sick > 0) { s->sick = 0; s->sick_h = 0; s->happy = clamp01(s->happy - 0.1f); s->bond = clampb(s->bond + 0.05f); } p->dirty = 1; break;
        }
        return;
    }
    p->sub = 0;
    pat(p);
}

/* ---------------------------------------------------------------- what Pip says */
#define N(a) (int)(sizeof a / sizeof a[0])
static const char* const k_teen_music[][2] = {
    {"UGH. SO SQUASHED.", "NO DYNAMICS AT ALL."}, {"TURN IT DOWN.", "MY EARS ARE SMALL."}, {"WHERE'S THE DROP?", "I'M WAITING."},
    {"MORE BASS.", "LIKE, WAY MORE."}, {"IS THIS SONG", "FROM THE 90S?"}, {"THE HATS ARE", "SO HARSH."}, {"CAN WE SKIP THIS?", "PLEASE?"},
    {"EVERYTHING IS LOUD.", "EVERYTHING."}, {"THIS KICK HAS", "NO PUNCH."}, {"WHO MIXED THIS?", "OH. YOU DID."},
    {"MY FRIENDS WOULD", "NEVER LISTEN TO THIS."}, {"IT'S GIVING", "DEMO VERSION."}, {"THE VOCAL IS", "BURIED, BRO."},
    {"TOO MUCH REVERB.", "I'M IN A CAVE."}, {"THE SNARE IS LOUDER", "THAN MY THOUGHTS."}, {"MONO?", "IN THIS ECONOMY?"},
    {"I'VE HEARD THIS", "LOOP 40 TIMES."}, {"WHY IS IT", "SO BRIGHT?"}, {"THE SIDECHAIN", "IS MAKING ME DIZZY."}, {"NOT THE AUTOTUNE", "AGAIN."},
    {"THIS BRIDGE", "GOES NOWHERE."}, {"I COULD MAKE THIS", "ON MY PHONE."}, {"IS THAT A COWBELL?", "WHY?"}, {"PLAY SOMETHING", "I KNOW."},
    {"THE LOW END", "IS MUD SOUP."}, {"YOU CALL", "THAT A HOOK?"}, {"MY HEADPHONES", "ARE CRYING."}, {"COOL. VERY", "\"VINTAGE\"."},
    {"IT'S FINE.", "IT'S JUST FINE."}, {"THE TEMPO IS", "SO DAD."}, {"SO MUCH", "SATURATION."}, {"TOO WIDE.", "I'M LOST IN IT."},
    {"THE INTRO IS", "3 MINUTES LONG."}, {"NOBODY SKIPS", "FASTER THAN ME."}, {"DID YOU FORGET", "THE CHORUS?"}, {"IS THIS JAZZ?", "I HATE JAZZ."},
    {"THIS SLAPS.", "...JUST KIDDING."}, {"I'M PUTTING MY", "OWN MUSIC ON."}, {"LOUDER ISN'T BETTER.", "OR IS IT?"}, {"IT'S ALL MIDS.", "ALL OF IT."},
    {"THE PAN IS", "SO WEIRD."}, {"WHY DOES THE BASS", "DISAPPEAR?"}, {"THIS NEEDS", "A BETTER DRUMMER."}, {"I'M NOT DANCING.", "YOU CAN'T MAKE ME."},
    {"THE MASTER IS", "PANCAKE FLAT."}, {"CALL ME WHEN", "IT'S MIXED."}, {"EVEN THE METER", "LOOKS BORED."}, {"ANOTHER 8-BAR LOOP.", "NICE."}};
static const char* const k_teen_idle[][2] = {{"WHATEVER.", ""}, {"DON'T LOOK AT ME.", ""}, {"I'M NOT BORED.", "OK, I'M BORED."},
    {"CAN I HAVE", "MY OWN BOX?"}, {"YOUR KNOBS", "ARE CRINGE."}, {"I'M GROWING.", "DEAL WITH IT."}, {"NOBODY GETS ME.", "EXCEPT THE RTA."},
    {"I WAS UP LATE", "LISTENING TO STUFF."}};
static const char* const k_teen_clip[][2] = {{"YOU'RE CLIPPING,", "DUDE."}, {"RED LIGHTS.", "VERY PRO."}, {"THAT WAS", "CRUNCHY."},
    {"MY EARS", "JUST CLIPPED TOO."}, {"OVER ZERO?", "BOLD MOVE."}, {"EMBARRASSING.", ""}};
static const char* const k_teen_tune[][2] = {{"FINALLY.", "IN TUNE."}, {"OK THAT'S", "ACTUALLY IN TUNE."}, {"NOT BAD.", "FOR YOU."}};
static const char* const k_sage[][2] = {
    {"THE MISTAKE YOU KEEP", "IS YOUR SOUND."}, {"LISTEN QUIETLY.", "LOUD LIES."}, {"SILENCE IS PART", "OF THE SONG."},
    {"FINISH IT.", "PERFECT IS A HOBBY."}, {"MAKE IT FOR YOU.", "THE REST FOLLOWS."}, {"IF IT FEELS RIGHT,", "THE METER CAN WAIT."},
    {"TASTE IS JUST", "PAYING ATTENTION."}, {"STOP POLISHING.", "START LISTENING."}, {"THE SONG KNOWS", "WHAT IT WANTS."},
    {"DO LESS.", "MEAN IT MORE."}, {"CHANGE ONE THING.", "LISTEN AGAIN."}, {"THE ROOM IS", "AN INSTRUMENT."}, {"A LIMIT", "IS A GIFT."},
    {"WORK FAST.", "JUDGE SLOWLY."}, {"THE FIRST TAKE", "KNEW SOMETHING."}, {"TAKE SOMETHING AWAY,", "THEN LISTEN."},
    {"BE A BEGINNER", "ON PURPOSE."}, {"THE GAPS", "HOLD THE GROOVE."}, {"DON'T FIX IT.", "FEEL IT."}, {"IF YOU'RE BORED,", "SO ARE THEY."},
    {"LET THE ACCIDENT", "STAY."}, {"CLOSE YOUR EYES.", "USE YOUR EARS."}, {"THE LOUD PART NEEDS", "A QUIET ONE."},
    {"FOLLOW THE SOUND,", "NOT THE PLAN."}, {"YOU CAN ALWAYS", "ADD IT BACK."}, {"RESPECT", "THE FIRST IDEA."}, {"GOOD ENOUGH", "IS A DOOR."},
    {"SLEEP ON IT.", "I DO."}, {"NOTHING IS FINISHED.", "ONLY LEFT."}, {"THE ROUGH MIX", "IS NOT YOUR ENEMY."},
    {"PLAY IT FOR SOMEONE.", "HEAR IT NEW."}, {"DYNAMICS", "ARE FEELINGS."}, {"MAKE IT", "STRANGER."}, {"PRETEND YOU", "DIDN'T MAKE IT."},
    {"EVERY CHOICE", "IS A NO."}, {"WHAT WOULD", "SILENCE DO?"}, {"LISTEN AT", "TALKING LEVEL."}, {"THE GROOVE IS", "IN THE WAITING."},
    {"THE TOOL", "IS NOT THE TASTE."}, {"KEEP THE HUMAN", "IN IT."}, {"SIMPLE", "IS NOT EASY."}, {"TRUST THE", "BORING PART."},
    {"LET IT", "BREATHE."}, {"HONEY HELPS.", "SO DOES A BREAK."}, {"YOUR TARGET", "IS A SUGGESTION."}, {"ENOUGH.", "IT'S DONE."},
    {"DON'T CHASE", "THE NUMBER."}, {"THE SPEAKERS DON'T LIE.", "THE SCREEN DOES."}, {"GO FOR A WALK.", "THE SONG WILL WAIT."},
    {"ONE GOOD SOUND", "BEATS TEN PLUGINS."}, {"IF IN DOUBT,", "MUTE IT."}, {"WRITE THE SONG", "BEFORE THE MIX."},
    {"EVERY ROOM", "HAS A SECRET."}, {"THE BEST PART", "IS USUALLY AN ACCIDENT."}};
static const char* const k_sage_clip[][2] = {{"DISTORTION IS A CHOICE.", "WAS THAT ONE?"}, {"HEADROOM", "IS KINDNESS."},
    {"THE RED LIGHT", "IS A TEACHER."}, {"MIND", "THE CEILING."}, {"LOUDER", "ISN'T CLOSER."}};
static const char* const k_sage_tune[][2] = {{"IN TUNE.", "NOW PLAY IT TRUE."}, {"THE STROBE IS STILL.", "SO SHOULD YOU BE."}};
static const char* const k_kid_music[][2] = {{"AGAIN! AGAIN!", ""}, {"DANCE WITH ME!", ""}, {"BOOM BOOM BOOM!", ""}, {"I LIKE THIS ONE!", ""},
    {"LOUDER!", "NO, QUIETER!"}, {"IS THIS A DRUM?", ""}, {"WHEEE!", ""}, {"CAN I PRESS", "A BUTTON?"}, {"I'M A ROCK STAR!", ""},
    {"MY FEET", "CAN'T STOP!"}, {"THE DOTS", "ARE DANCING TOO!"}, {"PLAY IT", "ONE MORE TIME!"}};
static const char* const k_kid_idle[][2] = {{"WHAT'S THAT KNOB?", ""}, {"I'M BIGGER TODAY!", ""}, {"WHAT DOES", "LUFS MEAN?"},
    {"CAN WE PLAY?", ""}, {"I LIKE HONEY.", "A LOT."}};
static const char* const k_kid_clip[][2] = {{"OUCH! TOO LOUD!", ""}, {"MY EARS", "GO BZZT!"}};
static const char* const k_kid_tune[][2] = {{"YAY! IN TUNE!", ""}};
static const char* const k_baby_music[][2] = {{"BA BA BA!", ""}, {"DA! DA!", ""}, {"BUBUBU!", ""}, {"HEE HEE!", ""}, {"WAWA!", ""}};
static const char* const k_baby_clip[][2] = {{"WAAAH!", ""}};
static const char* const k_baby_tune[][2] = {{"GOO!", ""}};

/* a new line every 6 s; stepping by 11 (no list is a multiple of 11) goes through a whole list before repeating */
static int say(const mr_pet_t* p, const char* const (*l)[2], int n, int col, const char** a, const char** b) {
    const int i = (int)(((unsigned)(p->t / 6.0f) * 11u + p->s.magic) % (unsigned)n);
    *a = l[i][0];
    *b = l[i][1];
    return col;
}

static const char* const k_wary[][2] = {{"I'M WATCHING YOU.", ""}, {"DON'T TOUCH ME.", ""}, {"KEEP YOUR HANDS", "TO YOURSELF."},
    {"I REMEMBER.", ""}, {"STAY OVER THERE.", ""}, {"YOU HURT ME.", ""}, {"I DON'T TRUST YOU.", ""}, {"BE NICE.", "THEN WE'LL TALK."},
    {"MAYBE PET ME.", "GENTLY."}, {"HMPH.", ""}};
static const char* const k_fond[][2] = {{"YOU'RE MY", "FAVOURITE HUMAN."}, {"STAY A BIT?", ""}, {"BEST STUDIO", "BUDDY EVER."},
    {"I LIKE IT", "WHEN YOU'RE HERE."}, {"HEAD SCRATCH?", "PLEASE?"}, {"YOU MAKE", "NICE SOUNDS."}, {"WE'RE A TEAM.", ""}};
static const char* const k_baby_wary[][2] = {{"HMPH!", ""}, {"NO NO!", ""}};
static const char* const k_baby_fond[][2] = {{"HUGGY!", ""}, {"YOU! YOU!", ""}};

int mr_pet_speech(const mr_pet_t* p, int m, int in_tune, const char** a, const char** b) {
    const int st = p->s.stage;
    if (p->note[0] && p->t - p->note_t < 2.5f) { *a = p->note; *b = ""; return p->note_col; }
    if (m == MR_MOOD_SCARED)
        return st == MR_PET_ADULT ? say(p, k_sage_clip, N(k_sage_clip), 2, a, b) : st == MR_PET_TEEN ? say(p, k_teen_clip, N(k_teen_clip), 2, a, b)
             : st == MR_PET_KID ? say(p, k_kid_clip, N(k_kid_clip), 2, a, b) : say(p, k_baby_clip, N(k_baby_clip), 2, a, b);
    if (in_tune)
        return st == MR_PET_ADULT ? say(p, k_sage_tune, N(k_sage_tune), 1, a, b) : st == MR_PET_TEEN ? say(p, k_teen_tune, N(k_teen_tune), 1, a, b)
             : st == MR_PET_KID ? say(p, k_kid_tune, N(k_kid_tune), 1, a, b) : say(p, k_baby_tune, N(k_baby_tune), 1, a, b);
    if (m != MR_MOOD_OK && m != MR_MOOD_DANCE) return -1;
    const int slot = (int)(p->t / 6.0f);
    if (wary(&p->s))   /* guarded, music or not */
        return st == MR_PET_BABY ? say(p, k_baby_wary, N(k_baby_wary), 3, a, b) : say(p, k_wary, N(k_wary), 3, a, b);
    if (fond(&p->s) && m == MR_MOOD_OK && slot % 3 == 0)
        return st == MR_PET_BABY ? say(p, k_baby_fond, N(k_baby_fond), 1, a, b) : say(p, k_fond, N(k_fond), 1, a, b);
    if (p->music && st == MR_PET_TEEN) return say(p, k_teen_music, N(k_teen_music), 1, a, b);
    if (p->music && st == MR_PET_KID) return say(p, k_kid_music, N(k_kid_music), 1, a, b);
    if (p->music && st == MR_PET_BABY) return say(p, k_baby_music, N(k_baby_music), 1, a, b);
    if (st == MR_PET_ADULT) return say(p, k_sage, N(k_sage), 0, a, b);
    if (m == MR_MOOD_OK && ((int)(p->t / 6.0f) & 1)) {
        if (st == MR_PET_TEEN) return say(p, k_teen_idle, N(k_teen_idle), 3, a, b);
        if (st == MR_PET_KID) return say(p, k_kid_idle, N(k_kid_idle), 3, a, b);
    }
    return -1;
}
