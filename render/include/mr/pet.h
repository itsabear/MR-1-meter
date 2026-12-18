/*
 * Pip: a small bear that lives on the MR-1 box. Hidden: three fingers held still for 2 s show it or hide it.
 * It lives on the box alone (the plugin only tells it the time). Plain C99, no allocation, no OS calls.
 *
 * Time: the box has no clock. The plugin sends the computer's time (UTC seconds) in every packet; the first
 * one after power-on fast-forwards Pip over the hours it was away (mr_pet_clock). Until then Pip is
 * "waking up" and nothing changes. The box saves mr_pet_save_t to flash.
 *
 * Needs (0..1): FULL falls to 0 in 16 h, then SICK grows; at full sickness for 4 days Pip dies.
 * HAPPY falls slowly (faster when hungry), ENERGY falls awake and comes back asleep (light off),
 * CLEAN falls and messes appear. It grows: baby, kid (day 2), teen (day 7), adult (day 14).
 *
 * Music cheers it up, to a point. Light off: it sleeps if it is tired; rested, it wakes by itself.
 *
 * Touch: rubbing or stroking Pip is petting (it purrs and shivers); a quick slap or a hard press is a hit.
 * BOND (-1..1) is how much Pip likes you: petting and care raise it, hits and neglect lower it. A wary
 * Pip flinches from pats, won't take a berry from you or play; a fond one greets you. Named on hatching.
 */
#ifndef MR_PET_H
#define MR_PET_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { MR_PET_EGG, MR_PET_BABY, MR_PET_KID, MR_PET_TEEN, MR_PET_ADULT };
enum { MR_PET_HOME, MR_PET_PLAY, MR_PET_WARM, MR_PET_HATCH, MR_PET_WAKING, MR_PET_AWAY, MR_PET_GRAVE, MR_PET_NAME };
/* what a touch on Pip's part of the screen did (the box's gestures, turned into these) */
enum { MR_PET_TAP, MR_PET_DOUBLE, MR_PET_SWIPE_UP, MR_PET_SWIPE_DOWN };

#define MR_PET_MAGIC 0x50   /* 'P': a saved state is there */
#define MR_PET_LOG 5

typedef struct {   /* the game: tap when the dot crosses the line */
    float pos, dir, speed, win, line_x, msg_t, over_t;
    int   score, combo, hits, level, lives, over, good, record;
    char  msg[40];
} mr_pet_game_t;

typedef struct {   /* saved to flash; fixed layout */
    uint8_t  magic, stage, alive, light;
    uint8_t  slept;           /* Pip fell asleep by itself (it wakes by itself too) */
    uint8_t  pad[3];
    float    full, happy, energy, clean, sick;
    float    sick_h;          /* hours at full sickness: 96 and Pip dies */
    float    age_h;
    uint32_t unix_s;          /* the time this state is up to (UTC); 0 = never had the time */
    int32_t  best;            /* the game's best score */
    /* added later: an older, shorter save loads with these zero */
    float    bond;            /* -1 hates you .. 1 loves you */
    char     name[12];        /* A-Z, up to MR_PET_NAME_MAX; "" = not named yet */
} mr_pet_save_t;

#define MR_PET_NAME_MAX 8

typedef struct {
    mr_pet_save_t s;
    uint8_t  on, wide;        /* shown; full screen (else the left half, the plugin's screen on the right) */
    uint8_t  scene, sub;      /* sub: the FEED menu is open */
    uint8_t  dirty;           /* something worth saving now */
    uint8_t  eat_kind;        /* 0 honey, 1 berry */
    uint8_t  wash_mess;       /* the piles the wave is washing away */
    uint32_t now_s;           /* UTC seconds now; 0 = not known yet since power-on */
    float    now_frac;
    float    ate;             /* what the last meal added: the body fills out over the meal */
    float    t;               /* animation clock, seconds */
    float    eat_t, clean_t, care_t, pat_t, light_t, clip_t, scene_t;   /* when each began (t); < 0 = not */
    uint8_t  music, in_tune, dimmed;   /* the studio, this tick */
    uint8_t  link;            /* the plugin's frames are coming (else Pip takes the whole screen) */
    char     log[MR_PET_LOG][24];
    uint8_t  log_bad[MR_PET_LOG], log_n;
    char     away[20];
    mr_pet_game_t game;
    /* the finger on Pip (mr_pet_finger): petting or hitting */
    uint8_t  f_down, f_body, f_stroke, swallow;   /* f_body: landed on or near Pip; swallow: the gesture this touch makes is used up */
    uint8_t  f_land, f_in;    /* landed right on Pip; went over Pip at some point */
    uint32_t f_t0, f_ms;
    float    f_x, f_y, f_y0, f_path, f_peak, soft, soft_n, stroke_s;
    float    f_speed;         /* px a second, over the last 25 ms or so */
    uint8_t  f_hurt;          /* this touch already hurt */
    float    lean, press;     /* towards the hand -1..1; a hand on it 0..1 */
    float    hit_dir;         /* the way a hit throws it */
    float    purr_t, hit_t, note_t;
    float    wake_t;          /* asleep, and tapped then: wakes in a moment; < 0 = not */
    char     note[28];        /* a line Pip says right now (a refusal, a greeting), over the usual ones */
    uint8_t  note_col;
} mr_pet_t;

void mr_pet_init(mr_pet_t* p);                 /* a fresh pet: an egg */
void mr_pet_load(mr_pet_t* p, const mr_pet_save_t* s);   /* from flash; ignored unless it looks right */
void mr_pet_clock(mr_pet_t* p, uint32_t unix_s);         /* the time, from the plugin; any number of times */
void mr_pet_advance(mr_pet_save_t* s, float hours);      /* needs, growth and death over some hours */
void mr_pet_toggle(mr_pet_t* p);
void mr_pet_touch(mr_pet_t* p, int what, int x, int y);  /* x, y in picture pixels */
/* a sideways swipe on Pip's part, not a stroke: full screen, the meter comes back beside it; else 1: turn that meter */
int  mr_pet_side(mr_pet_t* p);
/* every touch sample on Pip's part of the screen: down, where, the contact's size (the GT911's), when */
void mr_pet_finger(mr_pet_t* p, int down, int x, int y, int size, uint32_t ms);
const char* mr_pet_name(const mr_pet_t* p);   /* its name, or PIP */
int  mr_pet_full(const mr_pet_t* p);          /* Pip has the whole screen (else the left half, a meter on the right) */
/* where Pip stands: centre x, the ground y, dot pitch (half: the left half) */
void mr_pet_where(const mr_pet_t* p, float* cx, float* base, float* pitch);
/* the naming keyboard: key i (0..) -> its centre and label; 0 past the last */
int  mr_pet_key(int i, int* x, int* y, const char** label);
int  mr_pet_mood(const mr_pet_t* p);
/* the studio, once a frame: music playing, a clip just now, in tune, the box dimmed; and seconds passed */
void mr_pet_tick(mr_pet_t* p, float dt, int music, int clip, int in_tune, int dimmed);

enum { MR_MOOD_OK, MR_MOOD_DANCE, MR_MOOD_EAT, MR_MOOD_HUNGRY, MR_MOOD_SICK, MR_MOOD_MESS, MR_MOOD_SULK,
       MR_MOOD_SCARED, MR_MOOD_SLEEP, MR_MOOD_DEAD, MR_MOOD_PURR, MR_MOOD_HURT };

/* speech: two lines (the second may be ""); returns the colour (0 white, 1 orange, 2 red, 3 grey), or -1 for none */
int  mr_pet_speech(const mr_pet_t* p, int mood, int in_tune, const char** a, const char** b);
int  mr_pet_mess(const mr_pet_save_t* s);       /* 0..3: how messy, for the mood */
int  mr_pet_step(float need);                   /* 0..4: a need in meter dots; every step looks different on screen */

#ifdef __cplusplus
}
#endif
#endif
